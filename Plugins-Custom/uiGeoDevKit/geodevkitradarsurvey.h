#ifndef geodevkitradarsurvey_h
#define geodevkitradarsurvey_h
/*+
________________________________________________________________________

 矿井地质雷达 (*.dat) -> OpendTect 工区数据集（CBVS）直写器。

 与 SEG-Y 导入向导的区别：这里不产生中间文件、不需要用户手工走
 "实用工具 -> 导入 -> SEG-Y"，而是直接在当前工区的 IOM 里新建一个
 CBVS 数据集条目，把解析出的 int16 道按 inline/crossline 网格写入，
 写完后 OpendTect 的地震数据树立刻可见、可直接打开显示。

 网格映射（3D 体）：
   一条 .dat 测线 -> 一个 inline（从工区 inlRange().start_ 起，步长 1）
   一道           -> 一个 crossline（从工区 crlRange().start_ 起，步长 1）
   一个采样       -> 一个 Z 采样（深度米，或映射到工区 Z 轴）
 因此沿 "crossline 剖面" 打开就是原始 B-scan。

 Z 域：
   zmode=0 深度域：zstart=0, zstep=v*dt/2 (m)，数据集标 ZDomain::Depth；
   zmode=1 兼容模式：把 ns 个采样等距铺满当前工区 zRange()，仍标 SI 域。
   当前工区若已是时间域（如 F3 Demo），用兼容模式可保证 Z 值落在
   工区范围内、视图无需改范围；深度模式语义最准，但视图 Z 范围要调。
________________________________________________________________________
-*/

#include <functional>
#include <string>
#include <vector>


struct GeoDevRadarVolumePar
{
    int		mode		= 0;   // 0=全部合并为一个 3D 体 1=每线一个数据集
    int		zmode		= 0;   // 0=深度域(米) 1=映射到工区 Z 轴
    double	velocity	= 0.1; // m/ns
    double	dx		= 0.1; // m，仅写进日志/报告
    double	x0		= 0.;
    double	y0		= 0.;
    double	azimuth		= 0.;
    std::string	prefix		= "Radar_All_Lines";
};


struct GeoDevRadarVolumeResult
{
    std::vector<std::string> names;   // 实际创建的数据集名
    std::vector<std::string> keys;    // MultiID 字符串
    std::vector<std::string> sources; // 对应的源 .dat（相对名/标签）
    std::vector<int>	trcspervol;   // 每个数据集写入的道数

    int		nrlines		= 0;
    int		ntrcs		= 0;
    int		ns		= 0;
    double	zstart		= 0.;
    double	zstep		= 0.;
    double	zstop		= 0.;
    int		inlstart	= 0;
    int		inlstop		= 0;
    int		crlstart	= 0;
    int		crlstop		= 0;
    bool	crloutside		= false; // 有 crossline 超出工区范围

    // OpendTect 自带 SeisTrcReader 读回验证（汇总）
    int		verify_volumes		= 0;
    int		verify_ok		= 0;
    int		verify_ntrcs		= 0;
    int		verify_ns		= 0;
    double	verify_zstart		= 0.;
    double	verify_zstep		= 0.;
    float	verify_first[8]		= {0.f,0.f,0.f,0.f,0.f,0.f,0.f,0.f};
    std::string	verify_errmsg;

    std::string	errmsg;
};


class GeoDevRadarSurveyWriter
{
public:
    using ProgressCB = std::function<bool(int,int,const std::string&)>;

    // files / labels 等长；labels 为用于数据集命名的 ASCII 安全标签。
    // 所有字符串均为 UTF-8（Windows 中文路径）。
    bool		write( const std::vector<std::string>& files,
			       const std::vector<std::string>& labels,
			       const GeoDevRadarVolumePar&,
			       GeoDevRadarVolumeResult&,
			       std::string& errmsg,
			       ProgressCB cb = ProgressCB() );

    // 用 OpendTect 自己的读取器读回一个数据集，证明可被加载。
    bool		verify( const char* key, GeoDevRadarVolumeResult&,
				std::string& errmsg );
};

#endif
