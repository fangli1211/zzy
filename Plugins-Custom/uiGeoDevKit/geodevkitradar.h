#ifndef geodevkitradar_h
#define geodevkitradar_h
/*+
________________________________________________________________________

 矿井地质雷达 (*.dat) 原生解析器与 SEG-Y 写出器。

 格式（由甲方 read_radar.py 反推，75 个文件全部核对通过）：
   240 字节头 = 120 x int16 小端
     head[0]=26233 魔数；head[2]=时窗(ns)；head[4]=道数+1；
     head[6]=每道采样点数；head[34]=仪器分组；head[36]=522
   数据区 = int16 小端，行主序 (ntr, ns)，一行一道。
   少数文件 head[4]=0（坏头）或尾部有多余噪声，按文件大小推断并裁剪。

 SEG-Y 输出为 rev1 / IEEE float32 / 大端，Z 默认深度域：
   SEG-Y 的采样间隔只能是整数微秒(时间)或毫米(深度)，而雷达 dt 是
   0.2~0.8 ns；换算成双程深度 v*t/2 后可精确写成毫米。
   OpendTect SEGY::BinHeader::sampleRate(isdepth) 在深度域按
   hdt*0.001 m 解释，故 Z 轴单位就是米。
________________________________________________________________________
-*/

#include <string>
#include <vector>


struct GeoDevRadarInfo
{
    int			ntr		= 0;
    int			ns		= 0;
    int			timewindow_ns	= 0;
    int			instgroup	= 0;
    int			head36		= 0;
    int			header_ntr	= 0;
    int			trailing	= 0;
    bool		hdrvalid	= true;
    double		dt_ns		= 0.;
    double		depthstep_m	= 0.;
    float		ampmin		= 0.f;
    float		ampmax		= 0.f;
    std::string		filename;
    std::string		errmsg;
};


struct GeoDevRadarSegyPar
{
    double		dx		= 0.1;   // 道间距 (m)
    double		x0		= 0.;
    double		y0		= 0.;
    double		azimuth		= 0.;    // 度
    double		velocity	= 0.1;   // m/ns
    bool		depthmode	= true;  // false = 伪时间域
    int			lineno		= 1;
    std::string		linename;
};


class GeoDevRadarReader
{
public:
    bool		read( const char* fn, GeoDevRadarInfo&,
			      std::vector<float>& out );
    bool		writeSEGY( const char* fn, const GeoDevRadarInfo&,
				   const std::vector<float>& data,
				   const GeoDevRadarSegyPar&,
				   std::string& errmsg );
    // 返回采样间隔字段值 (mm 或 us)，供界面显示
    static int		hdtValue( const GeoDevRadarInfo&,
				  const GeoDevRadarSegyPar& );
    static double	depthStep( const GeoDevRadarInfo&,
				   const GeoDevRadarSegyPar& );
};

#endif
