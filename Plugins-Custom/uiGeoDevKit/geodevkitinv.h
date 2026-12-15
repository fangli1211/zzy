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

/*! ④ 写入当前工区（时间域 CBVS）。data 为 [ntr*nz]，道序 inline 外层、
    crossline 内层，每道 z 连续。返回新条目的 MultiID 字符串。 */
bool	writeVolume( const QString& name, const Grid3D& grid,
		     const std::vector<float>& data, const char* type,
		     QString& key, QString& err );
bool	writeF32( const QString& fn, const std::vector<float>& data,
		  QString& err );

} // namespace GeoDevInv

#endif
