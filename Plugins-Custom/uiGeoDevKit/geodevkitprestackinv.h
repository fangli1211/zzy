#ifndef geodevkitprestackinv_h
#define geodevkitprestackinv_h
/*+
________________________________________________________________________

 GeoDevKit 叠前 AVO 同时反演 —— OD 集成层（阶段 M2）

 职责：把 OpendTect 工区中的多个“角度叠加体”（仍为 Seis::Vol）读成
 多角度道集，装配 Zp/Zs/ρ 低频模型与角子波，逐道调用纯 C++ 内核
 geodevkitavo::invert，输出 Zp / Zs / VpVs 体与每角残差。

 M2 范围：ρ 固定（不作未知量），只反演 Zp/Zs；单一子波可用于所有角。
 M3 再打开 ρ 反演、每角子波、三属性低频模型。

 依赖 geodevkitinv.h 的 Grid3D / WellProfile 与 public IO API，
 不修改现有 geodevkitinv.cc/.h 的叠后 BLI 基线。
________________________________________________________________________
-*/

#include "geodevkitinv.h"

#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace GeoDevPrestack
{

struct AngleVolume
{
    QString	key;		// ODT 中角度体 MultiID
    double	angle_deg = 0.0;
    double	weight = 1.0;	// 相对数据权重
    QString	wavelet_file;	// M3：该角独立子波（.wvlt），空=用全局 wavelet_file
    // P2：该角内置 Ricker 主频（Hz），0=用全局 wavelet_freq_hz。
    // Alba 正向标定：near/far 均 30Hz 反相最优（forward_check_fast.json）。
    double	wavelet_freq_hz = 0.0;
};

struct PrestackParams
{
    std::vector<AngleVolume>	angles;	// >=2 个角度体
    QString		wavelet_file;	// ODT 文本 .wvlt 子波（所有角共用，M2）
    float		wavelet_shift = 0.f;
    // 无子波文件时的内置 Ricker：与 Jason Alba 全 3D 独立验证结果对齐
    // （jason_wavelet_parse.json：14 道全反相，32–37Hz，中位 35Hz，零时移）
    double		wavelet_freq_hz = 30.0;	// 内置 Ricker 主频（Hz），Alba 标定 30Hz 最优
    double		wavelet_polarity = -1.0;	// +1 正相 / -1 反相（已验证为 -1）
    QStringList		wells;		// 用于低频模型的井
    bool		use_well_lf = true;	// true=井控 IDW 低频；false=常量背景
    float		lf_smooth_ms = 120.f;	// 低频平滑 (ms)
    double		idw_power = 2.0;		// IDW 幂
    int			cg_iters = 150;
    // P2' 低λ扫描：0.05 在 5001 道子集最优，但全量 52693 道上 0.12 三项指标全面更优
    // （子集能承受弱正则，全量含远端噪声道需更强约束）。默认取全量稳健值 0.12。
    double		lambda = 0.12;
    double		output_lp_hz = 0.f;	// >0 输出低通（P5 思想）
    bool		rho_fixed = true;	// M2 固定 ρ；M3=false 反演三参数

    // M3：ρ 病态控制（selftest 实测噪声下 Rho 相关 0.767→0.928）
    double		lambda_rho_factor = 3.0;	// ρ 块正则倍数
    double		rho_lp_hz = 3.0;		// ρ 扰动强低通（Hz）
    double		rho_min = 1800.0;		// 密度硬下限（kg/m3）
    double		rho_max = 2900.0;		// 密度硬上限（kg/m3）

    // 演示/大工区：可选网格子范围限制（inl0:inl1:step,crl0:crl1:step）
    bool		limit_grid = false;
    int			lim_inl0 = 0, lim_inl1 = 0, lim_inlstep = 1;
    int			lim_crl0 = 0, lim_crl1 = 0, lim_crlstep = 1;

    bool		write_volumes = false;	// true=写回四体到当前工区
    QString		out_prefix = "GeoDevAVO";	// 输出体名前缀
    double		default_zp = 8.0e6;	// 无井时的常量背景
    double		default_zs = 4.5e6;
    double		default_rho = 2300.0;

    // P1 层位引导的扰动对齐后处理（Alba 实测 Zp corr 0.4913->0.5130，四重验证）
    // 默认关闭。开启需提供层位文件（每行 "inl crl top_sec bot_sec"）。
    // 开关与路径也可由环境变量 OD_GEODEVKIT_HORIZON_ALIGN / _FILE / _ALPHA 覆盖。
    bool		horizon_align = false;
    QString		horizon_file;
    double		horizon_alpha = 0.5;
    int			horizon_ntau = 80;

    // P2 道序空间正则（对标 Python full3d_spatial_inv 邻接平滑，压高频尖峰）
    // P2' 标定后默认开启强化版（Alba Zp corr 0.423→0.550）。
    // env: OD_GEODEVKIT_SPATIAL_ALPHA / _WIN 覆盖。
    bool		spatial_align = true;
    double		spatial_alpha = 0.5;
    int			spatial_win = 5;

    // P4-A 扰动钳制上限（ln 域，相对低频模型）。默认 ln0.4：Alba 全量真跑
    // Zp std 比 36.1x->8.4x、Zs 14.0x->3.3x，corr_hp 几乎无损。
    // env: OD_GEODEVKIT_PRESTACK_MAXDEV 覆盖。
    double		maxdev = 0.4;

    // P2' 目标函数内耦合的块 Jacobi（vs 上面的事后平滑）。
    // 开启时走 invertCoupled 多道联合求解，与 spatial_align 事后平滑互斥。
    // env: OD_GEODEVKIT_SPATIAL_COUPLED / _MU / _ITER / _WIN 覆盖。
    bool		spatial_coupled = false;
    double		spatial_mu = 0.10;
    int			spatial_coupled_iter = 6;
};

struct PrestackResult
{
    bool		ok = false;
    GeoDevInv::Grid3D	grid;
    std::vector<float>	zp, zs, rho, vpvs;	// [ntr*nz]，M3 增加 rho 密度体
    std::vector<std::vector<float> > residual;	// 每角残差 [nang][ntr*nz]
    std::vector<std::vector<float> > synthetic;	// 每角合成 [nang][ntr*nz]
    double		resid_drop_pct = 0.0;	// 平均残差下降
    double		elapsed_s = 0.0;
    int			ntr_done = 0;
    int			horizon_ntr = 0;	// P1：实际参与层位对齐的道数（0=未启用/无有效层位）
    QString		report;
    // M3：写回的四体 MultiID（未写回时为空）
    QString		key_zp, key_zs, key_rho, key_vpvs;
};

/*! 角度体范围校验：读第一个角度体的网格范围填入 grid。 */
bool	getPrestackGrid( const PrestackParams& prm, GeoDevInv::Grid3D& grid,
			 QString& err );

/*! 叠前两参数同时反演主入口。 */
bool	runPrestackInversion( const PrestackParams& prm,
			      const GeoDevInv::Grid3D& grid,
			      PrestackResult& res, QString& report,
			      const std::function<void(int,int)>& progress = {} );

} // namespace GeoDevPrestack

#endif
