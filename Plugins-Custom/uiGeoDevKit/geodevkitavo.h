#ifndef geodevkitavo_h
#define geodevkitavo_h
/*+
________________________________________________________________________

 GeoDevKit 叠前 AVO 同时反演内核（Aki-Richards 线性化）

 阶段 M2：固定密度 ρ，只反演 ln(Zp) / ln(Zs) 两个参数块；
 多角道联合最小二乘 + 高斯先验正则，共轭梯度求解。

 设计要点：
   * 纯 STL 实现，不依赖 OpendTect / Qt，可被独立 selftest 编译运行，
     也可被 geodevkitprestackinv 的 OD 集成层调用。
   * 正演与算子严格对应（G 与 GT 互为转置），便于 CG 收敛。
   * ρ 固定时仍参与 Aki-Richards 反射系数（用低频 ρ），只是不作为未知量。

 数学（标准 Aki-Richards 阻抗形式，2026-12-19 修正）：
   R(θ) = 0.5(1+tan²θ)·ΔlnZp - 2γ²sin²θ·ΔlnZs - 0.5tan²θ·Δlnρ
   其中 γ=Vs/Vp；实现中使用 rp=0.5·ΔlnZp 等半幅变量，
   对应系数为 (1+tan²θ), -4γ²sin²θ, -tan²θ。
   dθ = Wθ * R(θ)
   未知扰动 m = [lnZp−lnZp_lf, lnZs−lnZs_lf(, lnρ−lnρ_lf)]
   min Σθ wθ‖Gθ m − (dθ−dθ_lf)‖² + λ‖m‖²
________________________________________________________________________
-*/

#include <string>
#include <vector>

namespace GeoDevAVO
{

struct AVOParams
{
    int		nparams = 2;		// 2 = Zp/Zs（ρ 固定）；3 = Zp/Zs/ρ（M3）
    int		cg_iters = 150;		// 共轭梯度迭代数
    double	lambda = 0.12;		// 高斯先验正则（P2' 全量稳健值；子集可用 0.05）
    double	dt = 0.004;		// 采样间隔（秒），用于低通窗口换算
    double	output_lp_hz = 0.f;	// >0 时对扰动做输出低通（沿用 P5 思想）
    bool	use_const_gamma = true;	// 系数用背景中点 γ（true）或逐样点 γ（false）

    // M3：ρ 三参数病态控制。M1 已证 ρ 在噪声下相关仅 0.792，须约束。
    double	lambda_rho_factor = 1.0;	// ρ 块正则倍数（>1 抑制 ρ 高频震荡）
    double	rho_lp_hz = 0.f;		// >0 时对 ρ 扰动额外强低通（Hz）
    double	rho_min = 0.0;			// 密度硬下限（kg/m3，0=不约束）
    double	rho_max = 0.0;			// 密度硬上限（kg/m3，0=不约束）
};

struct AngleTrace
{
    double		angle_deg = 0.0;	// 该角道代表角度
    std::vector<float>	data;		// 观测角叠加道（时间采样）
    std::vector<float>	wavelet;	// 该角子波（零相位、居中、L2 归一化）
    double		weight = 1.0;		// 相对数据权重（1/σ² 归一化后的相对值）
};

struct AVOResult
{
    bool		ok = false;
    int			n = 0;			// 每道样点数
    int			nparams = 2;
    std::vector<float>	lnp, lns, lnr;		// 反演后 ln(Zp/Zs/ρ)
    std::vector<float>	lnp_lf, lns_lf, lnr_lf;	// 背景低频模型
    std::vector<std::vector<float> > synthetic;	// 每角合成道（反演后）
    std::vector<std::vector<float> > residual;	// 每角残差 d−syn（反演后）
    double		resid_rms_before = 0.0;	// 低频模型正演的残差 RMS
    double		resid_rms_after = 0.0;	// 反演后残差 RMS
    double		resid_drop_pct = 0.0;	// 残差下降百分比
    double		elapsed_s = 0.0;
    std::string	report;
};

/*! 零相位 Ricker 子波，居中，L2 归一化。 */
std::vector<float> ricker( double freq_hz, double dt, int npts );

/*! 边界钳制高斯平滑（样点数窗口），用于构造低频背景与可选输出低通。 */
std::vector<float> smoothLF( const std::vector<float>& v, int win );

/*! 由三条 ln 曲线与角度做 Aki-Richards 正演（逐样点 γ）。 */
std::vector<float> forwardTrace( const std::vector<float>& lnp,
				 const std::vector<float>& lns,
				 const std::vector<float>& lnr,
				 double angle_deg,
				 const std::vector<float>& wavelet );

/*! 多角同时反演主入口。angles/lnp_lf/lns_lf/lnr_lf 长度必须一致。 */
bool	invert( const std::vector<AngleTrace>& angles,
		const std::vector<float>& lnp_lf,
		const std::vector<float>& lns_lf,
		const std::vector<float>& lnr_lf,
		const AVOParams& prm,
		AVOResult& res );

//---- P1 层位引导的扰动对齐后处理 ----------------------------------------
// 来源：Alba 实测经四重验证（打乱层位对照/频率稳健/空间分块/倒U曲线）的
// 层位对齐正则：把每道扰动沿层位相对时间 τ 重采样 -> 道间平均 -> 映射回
// 时间域 -> 按 alpha 混合。仅用层位时间(top/bot)构造，不依赖 Jason 成果体。
struct HorizonAlignParams
{
    double	alpha = 0.5;	// 混合权重（Alba 实测倒U最优点 0.5）
    int		ntau = 80;	// τ 域采样数
    double	t0 = 0.0;	// 时间窗起点（秒）
    double	dt = 0.004;	// 采样间隔（秒）
    int		nz = 0;		// 每道样点数
    int		ntr = 0;	// 道数
    int		nparams = 3;	// 扰动参数个数（Zp/Zs/ρ）
};

/*! 层位对齐后处理，原地修改 pert[p][t*nz+k]（ln 域扰动）。
    top/bot 长度须为 ntr（秒）；top<=0 或 top>=bot 或 bot<=top 的道跳过。
    返回实际参与对齐的道数。alpha=0 时为恒等。纯 STL，可独立 selftest。 */
int	alignToHorizon( std::vector<std::vector<float> >& pert,
			const std::vector<double>& top,
			const std::vector<double>& bot,
			const HorizonAlignParams& prm );

//---- 道序空间正则后处理（对标 Python full3d_spatial_inv 的邻接平滑）------
// 来源：Alba 全 3D 实测——空间邻接平滑把 Zp 去低频相关 0.487→0.623；
// μ 扫描 corr_hp 随邻接强度单调 0.487→0.580。C++ 内核原逐道 CG 无跨道耦合，
// 噪声道产生高频尖峰；本函数复用 P1 已建立的 ln 域扰动矩阵，做道序邻接
// 加权平均后按 alpha 混合，压掉尖峰而不动低频背景。
struct SpatialSmoothParams
{
    double	alpha = 0.3;	// 混合权重（0=恒等，1=完全邻接平均）
    int		win = 9;		// 道序窗口半宽（奇数，实际取 ±win/2 道）
    int		ntr = 0;		// 道数
    int		nz = 0;		// 每道样点数
    int		nparams = 3;	// 扰动参数个数
};

/*! 道序空间正则后处理，原地修改 pert[p][t*nz+k]（ln 域扰动）。
    valid[t]!=0 的道参与邻接平均；无效道跳过并在窗口内断开（不跨间隙平均）。
    返回实际参与平滑的道数。alpha<=0 或 win<1 时为恒等。纯 STL，可独立 selftest。 */
int	spatialSmoothPert( std::vector<std::vector<float> >& pert,
			   const std::vector<unsigned char>& valid,
			   const SpatialSmoothParams& prm );

//---- P2'：目标函数内耦合的空间正则（块 Jacobi 求解器）-------------------
// 与后处理不同，把空间先验写进每道的最小二乘目标函数：
//   min_m Σθ wθ‖Gθm−dθ‖² + λ‖m‖² + μ·deg‖m−m_neighbor‖²
// 正规方程： (λ+μ·deg)I + ΣθwθGᵀG) m = b + μ·deg·m_neighbor
// 用块 Jacobi 迭代：固定邻居 → 逐道 CG 解 → 更新 → 再迭代。
struct CoupledInvertParams
{
    double	mu = 0.0;		// 空间耦合强度（对角线增量 μ·deg）
    double	deg = 2.0;		// 平均邻接度（道序窗口内有效邻居数的中位数）
    int		niter = 6;		// 块 Jacobi 外迭代数
    int		win = 9;		// 道序窗口半宽
    bool		use_jacobi = false;	// false=退化为原逐道独立反演
};

/*! 多道联合反演：每道一组 angles/lp/ls/lr，输出每道扰动到 pert[p][t*nz+k]。
    angles[t][a]、lp[t] 等长度须为 ntr；valid[t]!=0 的道参与。
    返回参与反演的道数；prm.mu<=0 或 use_jacobi=false 时退化为独立反演。
    纯 STL，可独立 selftest。 */
int	invertCoupled(
		const std::vector<std::vector<AngleTrace> >& angles,	// [ntr][nang]
		const std::vector<std::vector<float> >& lp_lf,		// [ntr][nz]
		const std::vector<std::vector<float> >& ls_lf,
		const std::vector<std::vector<float> >& lnr_lf,
		const std::vector<unsigned char>& valid,
		const AVOParams& prm,
		const CoupledInvertParams& cpl,
		std::vector<std::vector<float> >& pert );	// [nparams][ntr*nz] out

} // namespace GeoDevAVO

#endif
