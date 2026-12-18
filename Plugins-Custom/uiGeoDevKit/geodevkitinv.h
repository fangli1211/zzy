#ifndef geodevkitinv_h
#define geodevkitinv_h
/*+
________________________________________________________________________

 地震反演引擎（叠后，按《OpendTect 软件反演部分》流程）

 流程图：
   ① 井震标定与子波提取：读 OpendTect 井测井曲线（P-Impedance /
      Density / Sonic / Vp / Vs）与时间-深度模型，把测井采样到地震
      时间网格；从井旁地震道与测井反射系数用最小二乘提取复合子波，
      合成记录与井旁道相关标定，输出时深关系、子波与相关系数。
   ② 低频模型：把各井平滑后的 ln(AI) 与 Vp/Vs 剖面按井距反距离
      加权（IDW）插值到三维工区，形成低频背景模型。
   ③ 反演计算：对工区三维地震体逐道做井约束稀疏脉冲（L1 + FISTA）
      反演，叠合低频模型得到 P 波阻抗；Vp/Vs 由井控低频比值模型给出。
   ④ 成果：写入当前工区 CBVS 地震体（时间域），可导出 f32/PNG/报告。

 仅依赖 OpendTect 核心库与 Qt，不链接 Python/Julia。
________________________________________________________________________
-*/

#include <QString>
#include <QStringList>

#include <functional>
#include <utility>
#include <vector>

namespace GeoDevInv
{

struct Grid3D
{
    int		inl0 = 0, inl1 = 0, inlstep = 1;
    int		crl0 = 0, crl1 = 0, crlstep = 1;
    int		nz = 0;
    float	t0 = 0.f;	// seconds TWT (same unit as seismic z)
    float	dt = 0.004f;	// seconds
    int		ninl() const { return inlstep>0 ? (inl1-inl0)/inlstep+1 : 0; }
    int		ncrl() const { return crlstep>0 ? (crl1-crl0)/crlstep+1 : 0; }
    size_t	ntr() const { return (size_t)ninl()*(size_t)ncrl(); }
    size_t	total() const { return ntr()*(size_t)nz; }
};

struct WellProfile
{
    QString		name;
    double		x = 0, y = 0;
    int			inl = 0, crl = 0;
    std::vector<float>	time;	// seconds, sampled on seismic grid
    std::vector<float>	ai;	// P-impedance
    std::vector<float>	vp, vs, rho;
    std::vector<float>	ratio;	// Vp/Vs (dimensionless, 1.73 where undefined)
    std::vector<float>	refl;	// reflectivity at sample i (i -> i+1)
    std::vector<float>	seis;	// seismic trace at well location
    std::vector<float>	syn;	// synthetic trace (convolved)
    std::vector<float>	wavelet;// extracted wavelet samples
    float		corr = 0.f;
    float		shift_ms = 0.f;
    float		peak_freq = 0.f;
    float		dt = 0.004f;
    bool		ok = false;
    QStringList		logsFound;
};

struct LowFreqModel
{
    Grid3D		grid;
    std::vector<float>	ln_ai;	// ln(AI) background [ntr*nz]
    std::vector<float>	vpvs;	// Vp/Vs background [ntr*nz]
    std::vector<unsigned char> valid;	// 每样点趋势有效掩膜；空=全部有效
    bool		ok = false;
};

struct InversionResult
{
    Grid3D		grid;
    std::vector<float>	ai;	// P-impedance [ntr*nz]
    std::vector<float>	vpvs;	// Vp/Vs [ntr*nz]
    bool		ok = false;
    double		well_corr = 0.0;
    double		well_rmse = 0.0;
    int			well_n = 0;
    float		ai_min = 0.f, ai_max = 0.f, ai_mean = 0.f;
    float		ratio_min = 0.f, ratio_max = 0.f;
    double		elapsed_s = 0.0;
    QString		alg;

    //---- 贝叶斯线性反演（BLI / LTrace Acoustic 复刻）附加成果 ----
    bool		is_bli = false;
    std::vector<float>	residual;	// 地震 − 合成 [ntr*nz]
    std::vector<float>	synthetic;	// 正演合成地震 [ntr*nz]
    std::vector<float>	rel_ai;		// 相对扰动 AI/趋势 − 1 [ntr*nz]
    double		rms_seis = 0.0;
    double		rms_resid = 0.0;
    double		rms_syn = 0.0;
    double		trace_corr_mean = 0.0;
    double		pert_rms = 0.0;	// AI 扰动均方根（与趋势同量纲）
    double		pert_pct = 0.0;	// 扰动均方根相对趋势均值 (%)
    double		noise_sigma = 0.0;	// 噪声标准差 σ_d
};

/*! LTrace Acoustic Bayesian Linear Inversion 风格参数。 */
struct BLIParams
{
    float		ai_std = 150000.f;	// AI 标准差（与趋势体同量纲）
    float		corr_dist_ms = 6.f;	// 垂向相关距离 (ms，高斯变差函数)
    float		noise_pct = 20.f;	// 地震噪声水平（占地震标准差 %）
    float		cutoff_hz = 8.f;	// 趋势低通截止频率 (Hz)
    bool		filter_trends = false;	// 反演前低通滤波趋势
    bool		preserve_low_freq = false; // 低频取趋势、高频取反演
    float		output_lp_hz = 0.f;	// 输出 AI 低通截止 (Hz; 0=不滤波)。
				// P5 诊断：反演高频过冲有害，低通到 ~8Hz 可显著提升井控吻合
};

/*! 当前工区可用的三维地震体（name, MultiID字符串） */
void	listSeismicVolumes( std::vector<std::pair<QString,QString>>& out );
void	listWellNames( QStringList& out );

bool	getWellLocation( const QString& wellname, double& x, double& y,
			  int& inl, int& crl, QString& err );
bool	getSeismicInfo( const QString& seikey,
			double& z0, double& z1, double& dz,
			int& inl0, int& inl1, int& inlstep,
			int& crl0, int& crl1, int& crlstep, QString& err );

/*! ① 井震标定与子波提取。
    wlen 为子波样点数，maxlag 为时移搜索半窗（样点数），
    damping 为最小二乘阻尼（相对矩阵迹）。 */
bool	buildWellTie( const QString& wellname, const QString& seikey,
		      float tmin, float tmax, int wlen, int maxlag,
		      double damping, WellProfile& prof, QString& report );
/*! 仅加载井测井曲线（不读地震道、不提取子波），供低频模型使用。 */
bool	loadWellLogs( const QString& wellname,
		      const Grid3D& grid, WellProfile& prof, QString& err );

/*! ② 井控低频模型（AI 与 Vp/Vs）。 */
bool	buildLowFreqModel( const Grid3D& grid, const QStringList& wellnames,
			   float smooth_ms, double idw_power,
			   LowFreqModel& model, QString& report );

/*! ③ 叠后反演。niter<=0 时用频域 Wiener 正则化反演，niter>0 时用
    FISTA 稀疏脉冲反演（soft-threshold 系数 = noise_factor * |C^T d|max）。 */
bool	runInversion( const QString& seikey, const Grid3D& grid,
		      const std::vector<float>& wavelet, int wavelet_shift,
		      float noise_factor, int niter, const LowFreqModel& lf,
		      const WellProfile* tie, InversionResult& res,
		      QString& report,
		      const std::function<void(int,int)>& progress = {} );

/*! 从工区三维时间域 CBVS 体读取趋势（如 AI 趋势体），重采样到网格并取
    ln(AI) 作为先验趋势 / 低频模型（vpvs 置 1.73）。 */
bool	buildTrendCubeModel( const QString& cubekey, const Grid3D& grid,
			     LowFreqModel& model, QString& report );

/*! 贝叶斯线性反演（复刻 LTrace Acoustic BLI）：
      d = G m + e,  G = W·D,  D 为 0.5·Δ(ln AI) 反射系数算子；
      m = ln(AI) − ln(趋势) ~ N(0, σ_m² K)，K 为高斯垂向相关核；
      e ~ N(0, σ_d² I)，σ_d = noise_pct% × 地震标准差；
      后验均值 m̂ = σ_m² K Gᵀ (σ_m² G K Gᵀ + σ_d² I)⁻¹ d；
      AI = 趋势 · exp(m̂)（可选取低频来自趋势），同时给出残差 / 合成 / 相对 AI。 */
bool	runBayesianInversion( const QString& seikey, const Grid3D& grid,
		      const std::vector<float>& wavelet, int wavelet_shift,
		      const LowFreqModel& trend, const BLIParams& prm,
		      const WellProfile* tie, InversionResult& res,
		      QString& report,
		      const std::function<void(int,int)>& progress = {} );

/*! 读取 OpendTect 文本 .wvlt 子波文件，必要时重采样到网格 dt；
    shift 为子波首样点相对零时刻的样点数（供 WaveletOp 对齐使用）。 */
bool	loadWaveletFile( const QString& fn, float grid_dt,
			 std::vector<float>& wavelet, int& shift,
			 QString& report );

/*================ 地质统计学反演（StatMod MC 风格） ====================

  线性高斯近似的最小可用实现（v2）：
    - PDF：从井点 ln(AI) 残差（相对趋势）拟合分布直方图/统计量，
      按阻抗阈值划分砂/泥两相并做相控分位数映射（可多分层独立统计）；
    - 变差函数：空间可分离的 Gaussian + Exponential + Nugget 组合，
      支持垂向变程(ms)、Inline/Xline 横向变程(道)、各向异性与块金；
    - 分层/镶边：支持分层（各层顶底 + TopPad/BasePad 镶边层，层内独立阈值），
      镶边层参与模拟与井点条件化，概率体默认只输出目的层样点；
    - 多实现：3D 谱模拟生成先验实现 → 逐道贝叶斯线性地震条件化
      （与 BLI 同一 G/K/A 算子）→ 井点克里金条件化 → 相控 PDF 映射与
      地震再条件化交替（pdf_iters 次，Gibbs 式交替，不是非线性 MCMC）；
    - 云变换协模拟：井点 AI→属性（Vp/密度/Vs/VpVs）分箱条件分布 +
      辅助空间随机场，输出属性均值/标准差体；
    - 统计体：平均 AI、AI 标准差、P10/P50/P90、砂体概率、最佳实现；
    - Ranking：按合成-地震逐道相关对实现排序并给出选取结果。
    - v3 非线性 MCMC（可选 enable）：在每个实现上做 Metropolis-Hastings
      抽样，离散相（砂/泥）翻转 + 相内连续扰动，能量 = 地震残差 χ² +
      高斯先验 + 相先验 + 马尔可夫邻域平滑；几何退火降温；接受率、
      能量下降与相翻转次数写入报告；
  说明：v3 已具备“相-弹性联合随机更新 + 接受准则”的非线性 MCMC 要素，
  但仍非 Jason StatMod 的成熟实现（无多层相序、岩石物理云变换约束、
  网格退火调度与多种 PDF 编辑）；输出统计用于不确定性表达与薄层概率识别。 */
struct GeoStatVariogram
{
    float	range_v_ms = 20.f;	// 垂向相关距离（变程，ms）
    float	range_inl_tr = 8.f;	// Inline 方向横向变程（网格道数）
    float	range_crl_tr = 8.f;	// Xline 方向横向变程（网格道数）
    float	exp_frac = 0.f;		// 0=Gaussian，1=Exponential（组合占比）
    float	nugget_frac = 0.05f;	// 块金占比 (0..1)
};

struct GeoStatLayer
{
    float	top_ms = 0.f;		// 目的层顶（ms）；0=网格起点
    float	base_ms = 0.f;		// 目的层底（ms）；0=网格终点
    float	pad_top_ms = 0.f;	// 上镶边厚度（ms，向上扩）
    float	pad_base_ms = 0.f;	// 下镶边厚度（ms，向下扩）
    float	sand_ai_cutoff = 0.f;	// 该层砂体 AI 阈值；<=0 用全局/自动
};

struct GeoStatMcmcParams
{
    bool	enable = false;		// 开启非线性 MCMC（默认关，保持 v2 行为）
    int		n_iters = 12;		// 退火迭代数（1..64）
    int		proposals_per_iter = 0;	// 每次迭代建议数；0=自动（有效样点/20，上限 20 万）
    float	temp_begin = 0.08f;	// 起始温度（归一化 Δχ²/样点）
    float	temp_end = 0.002f;	// 末温
    float	step_scale = 0.25f;	// 相内连续扰动步长（×σ_m）
    float	prior_weight = 0.02f;	// 高斯先验 + 邻域平滑权重
    float	facies_weight = 0.10f;	// 相先验权重
    unsigned	seed = 0u;		// 0=从主 seed 派生
};

struct GeoStatParams
{
    GeoStatVariogram vario;
    GeoStatMcmcParams mcmc;		// v3 非线性 MCMC 参数
    float	ai_std = 150000.f;	// 先验 AI 标准差（与趋势同量纲）
    float	noise_pct = 20.f;	// 地震噪声水平（% 地震标准差）
    float	cutoff_hz = 8.f;		// 趋势低通截止（filter_trends 时）
    bool	filter_trends = false;
    bool	preserve_low_freq = false;
    int		n_realizations = 8;	// 实现数（建议 4~16）
    unsigned	seed = 20261215u;	// 随机种子
    float	sand_ai_cutoff = 0.f;	// 砂体 AI 阈值；<=0 自动取井点 AI 中位数
    float	target_top_ms = 0.f;	// 目的层顶（0=网格起点）
    float	target_base_ms = 0.f;	// 目的层底（0=网格终点）
    float	pad_top_ms = 0.f;	// 单层上镶边（ms，向上扩，参与模拟与条件化）
    float	pad_base_ms = 0.f;	// 单层下镶边（ms，向下扩）
    bool	output_pads = false;	// 镶边层是否也输出（默认只输出目的层）
    std::vector<GeoStatLayer> layers; // 非空时多分层，覆盖单层 top/base/pad
    bool	multi_phase_pdf = true;	// 相控（砂/泥两相）分位数映射
    int		pdf_iters = 1;		// PDF 映射与地震再条件化交替次数（1..5）
    QString	prop_name;		// 云变换协模拟属性：空=关；Vp/Density/Vs/VpVs
    int		prop_bins = 16;		// 云变换 AI 分箱数
    float	ai_min_limit = 0.f;	// 硬约束 AI 下限（<=0 关闭）
    float	ai_max_limit = 0.f;	// 硬约束 AI 上限（<=0 关闭）
    bool	use_pdf_transform = false; // 分位数映射到井点 PDF
    bool	condition_wells = true;	// 井点克里金条件化
    QStringList cond_wells;		// 条件化井名；空=全部井
};

struct GeoStatResult
{
    bool	ok = false;
    Grid3D	grid;
    int		n_realizations = 0;
    std::vector<float>	mean_ai, std_ai, p10, p50, p90, sand_prob;
    std::vector<float>	best_ai, best_residual, best_synthetic;
    float	sand_cutoff = 0.f;
    float	sand_prob_mean = 0.f;
    float	pdf_mean = 0.f, pdf_std = 0.f;
    int		pdf_n = 0;
    int		n_layers = 1;
    int		pad_n = 0;		// 镶边层有效样点数（输出窗外）
    int		sand_n = 0, mud_n = 0;	// 相控 PDF 井点样本数（砂/泥）
    int		pdf_iters = 1;
    // v3 非线性 MCMC 诊断
    bool	mcmc_on = false;
    int		mcmc_iters = 0;
    qint64	mcmc_proposals = 0, mcmc_accepted = 0, mcmc_flips = 0;
    double	mcmc_accept_rate = 0.0, mcmc_energy0 = 0.0, mcmc_energy1 = 0.0;
    double	mcmc_temp0 = 0.0, mcmc_temp1 = 0.0;
    int		wells_used = 0, well_obs = 0;
    double	well_corr = 0.0, well_rmse = 0.0;
    int		well_n = 0;
    double	syn_pct = 0.0, resid_pct = 0.0, trace_corr = 0.0;
    double	elapsed_s = 0.0;
    // 云变换协模拟属性（prop_name 非空且井点有该曲线时有效）
    QString	prop_name;
    int		prop_bins = 0, prop_n = 0;
    float	prop_corr = 0.f;
    float	prop_mean_all = 0.f, prop_std_all = 0.f;
    std::vector<float>	prop_mean, prop_std;
    std::vector<int>	ranking;		// best -> worst realization index
    std::vector<float>	rank_scores;		// trace corr per realization
    std::vector<float>	rank_resid_pct;		// residual % per realization
    std::vector<float>	rank_sand_frac;		// mean sand prob per realization
};

/*! 地质统计学反演（StatMod 风格多实现 + 概率体）。 */
bool	runGeoStatInversion( const QString& seikey, const Grid3D& grid,
		      const std::vector<float>& wavelet, int wavelet_shift,
		      const LowFreqModel& trend, const GeoStatParams& prm,
		      const WellProfile* tie,
	      GeoStatResult& res, QString& report,
	      const std::function<void(int,int)>& progress = {} );

/*! 外部数据快速导入（Jason North Sea 实例验收用）：把已解译/已转为
    float32 的地震道集与井轨迹/时深/测井写入当前工区（CBVS + Well）。 */
bool	importJasonSeismic( const QString& dir, const QString& cubename,
			    QString& report );
bool	importJasonWells( const QString& dir, QString& report );

/*! ④ 写入当前工区（时间域 CBVS）。data 为 [ntr*nz]，道序 inline 外层、
    crossline 内层，每道 z 连续。返回新条目的 MultiID 字符串。 */
bool	writeVolume( const QString& name, const Grid3D& grid,
		     const std::vector<float>& data, const char* type,
		     QString& key, QString& err );
bool	writeF32( const QString& fn, const std::vector<float>& data,
		  QString& err );

} // namespace GeoDevInv

#endif
