# ═══════════════════════════════════════════════════════════════════════════════
# geodevkit_fwd.jl —— Fomo.jl 声波 / 弹性波正演驱动（OpendTect GeoDevKit 插件）
#
# 由 GeoDevJuliaBridge 通过 `julia --startup-file=no geodevkit_fwd.jl <workdir>`
# 调用；也可在命令行独立运行，便于客户复核。数据交换全部是明文 + f32：
#
#   输入  <workdir>/params.txt   key=value 参数表（mode=acoustic|elastic）
#         <workdir>/vp.f32       nx*nz P 波速度模型 (float32, x 变化最快)
#         <workdir>/vs.f32       nx*nz S 波速度模型（仅 elastic 模式）
#         <workdir>/rho.f32      nx*nz 密度模型 (float32, 同上布局)
#   输出  <workdir>/seis.f32     声波 nrec*nt 炮记录 (float32, 道变化最快)
#         <workdir>/seis_vx.f32  弹性波水平分量记录 (道变化最快)
#         <workdir>/seis_vz.f32  弹性波垂直分量记录 (道变化最快)
#         <workdir>/report.txt   统计信息 key=value
#         <workdir>/error.txt    出错时的诊断文本
#
# 依赖：Julia 1.10+、Fomo.jl (develop 注册)、CUDA.jl + 可用 NVIDIA GPU。
# 独立运行前请设置 JULIA_DEPOT_PATH（本机为 E:/JuliaDepot），否则找不到包。
# ═══════════════════════════════════════════════════════════════════════════════

using CUDA
using Fomo
using Statistics

function fail(dir, msg)
    try
        open(joinpath(dir, "error.txt"), "w") do io
            write(io, String(msg))
        end
    catch
    end
    println(stderr, "FOMO_ERROR: ", msg)
    exit(2)
end

function readparams(path)
    d = Dict{String,String}()
    for ln in readlines(path)
        s = strip(ln)
        if isempty(s) || startswith(s, "#") || startswith(s, ";")
            continue
        end
        i = findfirst(==('='), s)
        isnothing(i) && continue
        d[strip(s[1:i-1])] = strip(s[i+1:end])
    end
    return d
end

getval(d, key, default) = haskey(d, key) ? d[key] : default
geti(d, key, default) = parse(Int, getval(d, key, string(default)))
getf(d, key, default) = parse(Float64, getval(d, key, string(default)))
getb(d, key, default) = lowercase(getval(d, key, string(default))) in ("1","true","yes","on")

function getivec(d, key, default::Vector{Int})
    s = strip(getval(d, key, ""))
    isempty(s) && return default
    s = replace(s, "[" => "", "]" => "")
    parts = [strip(x) for x in split(s, ',') if !isempty(strip(x))]
    isempty(parts) && return default
    return [parse(Int, x) for x in parts]
end

function readf32(path, n::Int)
    d = Vector{Float32}(undef, n)
    open(path, "r") do io
        read!(io, d)
    end
    return d
end

function writef32(path, d::AbstractVector{<:Real})
    open(path, "w") do io
        write(io, Float32.(d))
    end
end

# ── 3D 声波 / 弹性波正演（Fomo.acoustic3d / Fomo.elastic3d）──────────────
# 模型数组 [nx, ny, nz]；震源 sx/sy/sz 与接收器 rx/ry/rz 均为 1 基索引。
# 输出三分量 seis_vx.f32 / seis_vy.f32 / seis_vz.f32，
# 每个文件 nrec*nt 浮点，道优先（第 r 道 = 文件偏移 r*nt）。
function run3d(dir, p)
    mode = lowercase(getval(p, "mode", "acoustic"))
    mode in ("acoustic", "elastic") || error("未知的波型 mode=$mode")

    nx = geti(p, "nx", 61)
    ny = geti(p, "ny", 61)
    nz = geti(p, "nz", 51)
    dh = Float32(getf(p, "dh", 10.0))
    dt = Float32(getf(p, "dt", 0.0008))
    nt = geti(p, "nt", 300)
    f0 = Float32(getf(p, "f0", 15.0))
    nbc = geti(p, "nbc", 20)
    fd_order = geti(p, "fd_order", 4)

    sx = getivec(p, "sx", [nx ÷ 2 + 1])
    sy = getivec(p, "sy", [ny ÷ 2 + 1])
    sz = getivec(p, "sz", [3])
    (length(sx) == length(sy) && length(sx) == length(sz)) ||
        error("震源 sx/sy/sz 数量必须一致")
    rx = getivec(p, "rx", Int[])
    ry = getivec(p, "ry", Int[])
    rz = getivec(p, "rz", Int[])
    isempty(rx) && error("接收器列表为空")
    (length(rx) == length(ry) && length(rx) == length(rz)) ||
        error("接收器 rx/ry/rz 数量必须一致")

    vp = reshape(readf32(joinpath(dir, "vp.f32"), nx * ny * nz), nx, ny, nz)
    rho = reshape(readf32(joinpath(dir, "rho.f32"), nx * ny * nz), nx, ny, nz)
    if mode == "elastic"
        vs = reshape(readf32(joinpath(dir, "vs.f32"), nx * ny * nz), nx, ny, nz)
        vs[vs .<= 0.0f0] .= 1.0f0
    else
        vs = similar(vp)
    end

    vpos = [v for v in vp if v > 0.0f0]
    isempty(vpos) && error("速度模型没有正速度值")
    v_ref = Float32(minimum(vpos))

    println("Fomo 3D 正演: mode=$mode nx=$nx ny=$ny nz=$nz nt=$nt f0=$f0 nsrc=$(length(sx)) nrec=$(length(rx))")
    ktime = 0.0
    open(joinpath(dir, "report.txt"), "w") do io
        write(io, "dim=3\n")
        write(io, "mode=$mode\n")
        write(io, "nx=$nx\n")
        write(io, "ny=$ny\n")
        write(io, "nz=$nz\n")
        write(io, "nrec=$(length(rx))\n")
        write(io, "nt=$nt\n")
        write(io, "gpu=$(CUDA.name(CUDA.device()))\n")

        if mode == "elastic"
            svx, svy, svz, _ = elastic3d(vp, vs, rho, dh, dt, nt, f0;
                sx=sx, sy=sy, sz=sz, rx=rx, ry=ry, rz=rz,
                nbc=nbc, fd_order=fd_order, v_ref=v_ref)
        else
            # 3D 声波求解器同样记录 vx/vy/vz 三个速度分量
            svx, svy, svz, _ = acoustic3d(vp, rho, dh, dt, nt, f0;
                sx=sx, sy=sy, sz=sz, rx=rx, ry=ry, rz=rz,
                nbc=nbc, fd_order=fd_order, v_ref=v_ref)
        end

        writef32(joinpath(dir, "seis_vx.f32"), vec(permutedims(Array(svx))))
        writef32(joinpath(dir, "seis_vy.f32"), vec(permutedims(Array(svy))))
        writef32(joinpath(dir, "seis_vz.f32"), vec(permutedims(Array(svz))))
        mxvx = maximum(abs.(svx))
        mxvy = maximum(abs.(svy))
        mxvz = maximum(abs.(svz))
        write(io, "maxabs_vx=$mxvx\n")
        write(io, "maxabs_vy=$mxvy\n")
        write(io, "maxabs_vz=$mxvz\n")
        write(io, "rms_vx=$(sqrt(mean(Array(svx) .^ 2)))\n")
        write(io, "rms_vy=$(sqrt(mean(Array(svy) .^ 2)))\n")
        write(io, "rms_vz=$(sqrt(mean(Array(svz) .^ 2)))\n")
        println("FOMO_OK 3d $mode nrec=$(size(svz,1)) nt=$(size(svz,2)) maxabs_vx=$mxvx maxabs_vy=$mxvy maxabs_vz=$mxvz")
    end
end


function main()
    isempty(ARGS) && error("用法: julia geodevkit_fwd.jl <workdir>")
    dir = ARGS[1]
    isdir(dir) || error("工作目录不存在: $dir")

    p = readparams(joinpath(dir, "params.txt"))

    dim = geti(p, "dim", 2)
    if dim == 3
        run3d(dir, p)
        return
    end

    mode = lowercase(getval(p, "mode", "acoustic"))
    mode in ("acoustic", "elastic") || error("未知的波型 mode=$mode")

    nx = geti(p, "nx", 120)
    nz = geti(p, "nz", 100)
    dh = Float32(getf(p, "dh", 10.0))
    dt = Float32(getf(p, "dt", 0.001))
    nt = geti(p, "nt", 300)
    f0 = Float32(getf(p, "f0", 15.0))
    nbc = geti(p, "nbc", 20)
    fd_order = geti(p, "fd_order", 4)
    boundary = Symbol(getval(p, "boundary", "habc"))
    free_surface = getb(p, "free_surface", true)

    sx = getivec(p, "sx", [nx ÷ 2])
    sz = getivec(p, "sz", [10])
    length(sx) == length(sz) || error("震源 sx/sz 数量必须一致")
    rx0 = geti(p, "rx0", 1)
    rx1 = geti(p, "rx1", nx - 1)
    rxstep = max(1, geti(p, "rxstep", 4))
    rz = fill(geti(p, "rz", 10), length(rx0:rxstep:rx1))
    rx = collect(rx0:rxstep:rx1)

    (nx > 0 && nz > 0 && nt > 0) || error("nx/nz/nt 必须为正数")
    isempty(rx) && error("接收器列表为空")

    # Fomo 期望 [nx × nz] 的 Float32 矩阵；文件按 x 变化最快写入，
    # reshape(nx, nz) 后 vp[i,j] 即第 i 个 x、第 j 个 z，与 C++ 端一致。
    vp = reshape(readf32(joinpath(dir, "vp.f32"), nx * nz), nx, nz)
    rho = reshape(readf32(joinpath(dir, "rho.f32"), nx * nz), nx, nz)
    vs = mode == "elastic" ?
         reshape(readf32(joinpath(dir, "vs.f32"), nx * nz), nx, nz) :
         similar(vp)
    if free_surface
        vp[:, 1] .= 0.0f0
        rho[:, 1] .= 0.0f0
        if mode == "elastic"
            vs[:, 1] .= 0.0f0
        end
    end
    if mode == "elastic"
        vs[vs .<= 0.0f0] .= 1.0f0
        vs[:, 1] .= 0.0f0
    end

    # 显式传 v_ref，避免 Fomo 在 vp 含 0（自由表面）时自动取最小值 0。
    vpos = [v for v in vp if v > 0.0f0]
    isempty(vpos) && error("速度模型没有正速度值")
    v_ref = Float32(minimum(vpos))

    println("Fomo 正演: mode=$mode nx=$nx nz=$nz nt=$nt f0=$f0 nsrc=$(length(sx)) nrec=$(length(rx)) boundary=$boundary")
    ktime = 0.0
    open(joinpath(dir, "report.txt"), "w") do io
        write(io, "mode=$mode\n")
        write(io, "nx=$nx\n")
        write(io, "nz=$nz\n")
        write(io, "nrec=$(length(rx))\n")
        write(io, "nt=$nt\n")
        write(io, "gpu=$(CUDA.name(CUDA.device()))\n")

        if mode == "elastic"
            res = elastic2d(vp, vs, rho, dh, dt, nt, f0;
                            sx=sx, sz=sz, rx=rx, rz=rz,
                            nbc=nbc, fd_order=fd_order, boundary=boundary,
                            v_ref=v_ref, verbose=false)
            svx = Array(res.seis_vx)
            svz = Array(res.seis_vz)
            writef32(joinpath(dir, "seis_vx.f32"), vec(permutedims(svx)))
            writef32(joinpath(dir, "seis_vz.f32"), vec(permutedims(svz)))
            ktime = get(res.stats, :kernel_time_s, 0.0)
            mxvx = maximum(abs.(svx))
            mxvz = maximum(abs.(svz))
            write(io, "maxabs_vx=$mxvx\n")
            write(io, "maxabs_vz=$mxvz\n")
            write(io, "rms_vx=$(sqrt(mean(svx .^ 2)))\n")
            write(io, "rms_vz=$(sqrt(mean(svz .^ 2)))\n")
            write(io, "kernel_time_s=$ktime\n")
            println("FOMO_OK elastic nrec=$(size(svz,1)) nt=$(size(svz,2)) maxabs_vx=$mxvx maxabs_vz=$mxvz")
        else
            res = acoustic2d(vp, rho, dh, dt, nt, f0;
                             sx=sx, sz=sz, rx=rx, rz=rz,
                             nbc=nbc, fd_order=fd_order, boundary=boundary,
                             v_ref=v_ref, verbose=false)
            seis = Array(res.seis_p)  # [nrec × nt], Julia 列主序
            writef32(joinpath(dir, "seis.f32"), vec(permutedims(seis)))
            ktime = haskey(res, :stats) ? get(res.stats, :kernel_time_s, 0.0) : 0.0
            mx = maximum(abs.(seis))
            write(io, "maxabs=$mx\n")
            write(io, "rms=$(sqrt(mean(seis .^ 2)))\n")
            write(io, "kernel_time_s=$ktime\n")
            println("FOMO_OK acoustic nrec=$(size(seis,1)) nt=$(size(seis,2)) maxabs=$mx")
        end
    end
end

try
    main()
catch err
    fail(isempty(ARGS) ? "." : ARGS[1],
         sprint(showerror, err) * "\n" * (isempty(stacktrace(catch_backtrace())) ? "" :
             join([string(x) for x in stacktrace(catch_backtrace())], "\n")))
end
