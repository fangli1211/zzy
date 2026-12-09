# ═══════════════════════════════════════════════════════════════════════════════
# geodevkit_fwd.jl —— Fomo.jl 声波正演驱动（OpendTect GeoDevKit 插件）
#
# 由 GeoDevJuliaBridge 通过 `julia --startup-file=no geodevkit_fwd.jl <workdir>`
# 调用；也可在命令行独立运行，便于客户复核。数据交换全部是明文 + f32：
#
#   输入  <workdir>/params.txt   key=value 参数表
#         <workdir>/vp.f32       nx*nz 速度模型 (float32, x 变化最快)
#         <workdir>/rho.f32      nx*nz 密度模型 (float32, 同上布局)
#   输出  <workdir>/seis.f32     nrec*nt 炮记录 (float32, 道变化最快)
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

function main()
    isempty(ARGS) && error("用法: julia geodevkit_fwd.jl <workdir>")
    dir = ARGS[1]
    isdir(dir) || error("工作目录不存在: $dir")

    p = readparams(joinpath(dir, "params.txt"))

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

    sx = [geti(p, "sx", nx ÷ 2)]
    sz = [geti(p, "sz", 10)]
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
    if free_surface
        vp[:, 1] .= 0.0f0
        rho[:, 1] .= 0.0f0
    end

    # 显式传 v_ref，避免 Fomo 在 vp 含 0（自由表面）时自动取最小值 0。
    vpos = [v for v in vp if v > 0.0f0]
    isempty(vpos) && error("速度模型没有正速度值")
    v_ref = Float32(minimum(vpos))

    println("Fomo 正演: nx=$nx nz=$nz nt=$nt f0=$f0 nrec=$(length(rx)) boundary=$boundary")
    res = acoustic2d(vp, rho, dh, dt, nt, f0;
                     sx=sx, sz=sz, rx=rx, rz=rz,
                     nbc=nbc, fd_order=fd_order, boundary=boundary,
                     v_ref=v_ref, verbose=false)

    seis = Array(res.seis_p)  # [nrec × nt], Julia 列主序
    writef32(joinpath(dir, "seis.f32"), vec(seis))

    mx = maximum(abs.(seis))
    rms = sqrt(mean(seis .^ 2))
    ktime = haskey(res, :stats) ? get(res.stats, :kernel_time_s, 0.0) : 0.0
    open(joinpath(dir, "report.txt"), "w") do io
        write(io, "nrec=$(size(seis,1))\n")
        write(io, "nt=$(size(seis,2))\n")
        write(io, "maxabs=$mx\n")
        write(io, "rms=$rms\n")
        write(io, "kernel_time_s=$ktime\n")
        write(io, "gpu=$(CUDA.name(CUDA.device()))\n")
    end
    println("FOMO_OK nrec=$(size(seis,1)) nt=$(size(seis,2)) maxabs=$mx")
end

try
    main()
catch err
    fail(isempty(ARGS) ? "." : ARGS[1],
         sprint(showerror, err) * "\n" * (isempty(stacktrace(catch_backtrace())) ? "" :
             join([string(x) for x in stacktrace(catch_backtrace())], "\n")))
end
