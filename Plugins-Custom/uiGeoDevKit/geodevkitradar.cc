/*+
________________________________________________________________________

 矿井地质雷达 (*.dat) 原生解析器与 SEG-Y 写出器 —— 实现
________________________________________________________________________
-*/

#include "geodevkitradar.h"

#include "uigeodevkitmod.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>


static const double cPi = 3.14159265358979323846;


static const int cMagic = 26233;
static const int cHdrSize = 240;
static const int cTxtSize = 3200;
static const int cBinSize = 400;
static const int cTrcHdrSize = 240;


static short le16( const unsigned char* p )
{
    return (short)( (unsigned short)p[0] | ((unsigned short)p[1] << 8) );
}

static void be16( unsigned char* p, unsigned short v )
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)(v & 0xff);
}

static void be32( unsigned char* p, int v )
{
    const unsigned int u = (unsigned int)v;
    p[0] = (unsigned char)((u >> 24) & 0xff);
    p[1] = (unsigned char)((u >> 16) & 0xff);
    p[2] = (unsigned char)((u >> 8) & 0xff);
    p[3] = (unsigned char)(u & 0xff);
}

static void bef32( unsigned char* p, float v )
{
    unsigned int u = 0;
    std::memcpy( &u, &v, 4 );
    be32( p, (int)u );
}


double GeoDevRadarReader::depthStep( const GeoDevRadarInfo& info,
				     const GeoDevRadarSegyPar& par )
{
    return par.velocity * info.dt_ns / 2.0;
}


int GeoDevRadarReader::hdtValue( const GeoDevRadarInfo& info,
				 const GeoDevRadarSegyPar& par )
{
    if ( !par.depthmode )
	return 1;
    const int mm = (int)std::lround( depthStep(info,par) * 1000.0 );
    return std::max( 1, mm );
}


bool GeoDevRadarReader::read( const char* fn, GeoDevRadarInfo& info,
			      std::vector<float>& out )
{
    out.clear();
    info = GeoDevRadarInfo();
    info.filename = fn ? fn : "";

    QFile file( QString::fromUtf8(fn) );
    if ( !file.open(QIODevice::ReadOnly) )
    {
	info.errmsg = "无法打开文件";
	return false;
    }
    const qint64 filesz = file.size();
    const QByteArray hdr = file.read( cHdrSize );
    if ( hdr.size() < cHdrSize )
    {
	info.errmsg = "文件头不足 240 字节";
	return false;
    }
    const unsigned char* hp = (const unsigned char*)hdr.constData();
    short head[120];
    for ( int i=0; i<120; i++ )
	head[i] = le16( hp + 2*i );

    if ( head[0] != cMagic )
    {
	info.errmsg = "魔数不符（不是雷达 .dat 文件）";
	return false;
    }
    info.ns = (int)head[6];
    info.timewindow_ns = (int)head[2];
    info.instgroup = (int)head[34];
    info.head36 = (int)head[36];
    info.header_ntr = (int)head[4] - 1;
    if ( info.ns<=0 || info.timewindow_ns<=0 || filesz<=cHdrSize )
    {
	info.errmsg = "采样点数或时窗非法";
	return false;
    }
    const qint64 avail = (filesz - cHdrSize) / 2;
    info.hdrvalid = info.header_ntr > 0;
    info.ntr = info.hdrvalid
	     ? (int)std::min<qint64>( info.header_ntr, avail/info.ns )
	     : (int)(avail / info.ns);
    if ( info.ntr < 1 )
    {
	info.errmsg = "数据区不足一道";
	return false;
    }
    info.trailing = (int)(avail - (qint64)info.ntr*info.ns);
    info.dt_ns = (double)info.timewindow_ns / (double)info.ns;

    const qint64 need = (qint64)info.ntr * info.ns * 2;
    const QByteArray raw = file.read( need );
    if ( raw.size() < need )
    {
	info.errmsg = "数据区被截断";
	return false;
    }
    const unsigned char* dp = (const unsigned char*)raw.constData();
    out.resize( (size_t)info.ntr * info.ns );
    float mn = 0.f, mx = 0.f;
    for ( size_t i=0; i<out.size(); i++ )
    {
	const float v = (float)le16( dp + 2*i );
	out[i] = v;
	if ( i==0 ) { mn = mx = v; }
	else { if ( v<mn ) mn=v; if ( v>mx ) mx=v; }
    }
    info.ampmin = mn;
    info.ampmax = mx;
    return true;
}


bool GeoDevRadarReader::writeSEGY( const char* fn,
				   const GeoDevRadarInfo& info,
				   const std::vector<float>& data,
				   const GeoDevRadarSegyPar& par,
				   std::string& errmsg )
{
    if ( (int)data.size() < info.ntr*info.ns || info.ntr<1 || info.ns<1 )
    {
	errmsg = "数据缓冲区与头信息不匹配";
	return false;
    }
    const int hdt = hdtValue( info, par );
    const double dz = depthStep( info, par );

    //---- 3200 字节文本卷头 ----------------------------------------------
    // SEG-Y 文本头为 40 行 x 80 字符；这里用 ASCII（OpendTect 可识别），
    // 并把真实时窗 / 速度 / Z 域写进去便于导入后复核。
    std::vector<char> txt( cTxtSize, ' ' );
    int lnr = 0;
    auto addline = [&]( const QString& s )
    {
	QString buf = QStringLiteral("C%1 %2")
		    .arg( lnr+1, 2 ).arg(s);
	QByteArray ba = buf.left(80).toUtf8();
	QByteArray row( 80, ' ' );
	std::memcpy( row.data(), ba.constData(),
		     std::min<int>( 80, ba.size() ) );
	std::memcpy( &txt[lnr*80], row.constData(), 80 );
	lnr++;
    };
    const QString srcnm = QFileInfo(
		QString::fromUtf8(info.filename.c_str()) ).fileName();
    addline( QStringLiteral("GEODEVKIT MINE-GPR SEG-Y REV 1 IEEE FLOAT32") );
    addline( QStringLiteral("SOURCE: %1").arg(srcnm) );
    addline( QStringLiteral("LINE: %1")
	     .arg(QString::fromUtf8(par.linename.c_str())) );
    addline( QStringLiteral("TRACES: %1  SAMPLES: %2")
	     .arg(info.ntr).arg(info.ns) );
    addline( QStringLiteral("TIME WINDOW: %1 ns  DT: %2 ns")
	     .arg(info.timewindow_ns).arg(info.dt_ns,0,'f',6) );
    if ( par.depthmode )
	addline( QStringLiteral("DEPTH DOMAIN dz=%1 m (hdt=%2 mm) v=%3 m/ns")
		 .arg(hdt/1000.0,0,'f',6).arg(hdt)
		 .arg(par.velocity,0,'f',4) );
    else
	addline( QStringLiteral("PSEUDO-TIME 1 us/sample; real dt=%1 ns scale x%2")
		 .arg(info.dt_ns,0,'f',6).arg(1000.0/info.dt_ns,0,'f',1) );
    addline( QStringLiteral("TRACE SPACING %1 m START (%2,%3) m AZ %4 deg")
	     .arg(par.dx,0,'f',4).arg(par.x0,0,'f',2)
	     .arg(par.y0,0,'f',2).arg(par.azimuth,0,'f',2) );
    addline( QStringLiteral("COORD SCALER -100 (centimetres) UNITS m") );
    addline( QStringLiteral("HEADER GROUP %1 head36=%2 trailing=%3 hdrvalid=%4")
	     .arg(info.instgroup).arg(info.head36).arg(info.trailing)
	     .arg(info.hdrvalid?1:0) );
    addline( QStringLiteral("IMPORT: OpendTect SEG-Y, Z domain = %1")
	     .arg(par.depthmode?QStringLiteral("DEPTH (m)")
			       :QStringLiteral("TIME")) );
    addline( QStringLiteral("GENERATED BY uiGeoDevKit native radar reader") );
    while ( lnr < 40 )
	addline( QString() );

    //---- 400 字节二进制卷头 --------------------------------------------
    std::vector<unsigned char> binh( cBinSize, 0 );
    be32( &binh[0], 1 );
    be32( &binh[4], par.lineno );
    be32( &binh[8], 1 );
    be16( &binh[12], 1 );		// ntr per record
    be16( &binh[14], 0 );
    be16( &binh[16], (unsigned short)hdt );
    be16( &binh[18], (unsigned short)hdt );
    be16( &binh[20], (unsigned short)info.ns );
    be16( &binh[22], (unsigned short)info.ns );
    be16( &binh[24], 5 );		// IEEE float32
    be16( &binh[26], 1 );		// fold
    be16( &binh[28], 4 );		// 2D profile sorting
    be16( &binh[30], 1 );
    be16( &binh[54], 1 );		// metres
    be16( &binh[300], 0x0100 );	// SEG-Y rev 1.0
    be16( &binh[302], 1 );		// fixed length traces
    be16( &binh[304], 0 );		// no extended headers

    QFile out( QString::fromUtf8(fn) );
    if ( !out.open(QIODevice::WriteOnly|QIODevice::Truncate) )
    {
	errmsg = "无法创建 SEG-Y 文件";
	return false;
    }
    out.write( (const char*)txt.data(), cTxtSize );
    out.write( (const char*)binh.data(), cBinSize );

    const double ang = par.azimuth * cPi / 180.0;
    const double ca = std::cos(ang), sa = std::sin(ang);
    std::vector<unsigned char> th( cTrcHdrSize, 0 );
    std::vector<unsigned char> smp( (size_t)info.ns*4 );
    for ( int t=0; t<info.ntr; t++ )
    {
	const int n = t+1;
	const double x = par.x0 + t*par.dx*ca;
	const double y = par.y0 + t*par.dx*sa;
	const int cx = (int)std::lround( x*100. );
	const int cy = (int)std::lround( y*100. );
	std::fill( th.begin(), th.end(), 0 );
	be32( &th[0], n );		// tracl
	be32( &th[4], n );		// tracr
	be32( &th[8], par.lineno );
	be32( &th[12], n );		// tracf
	be32( &th[16], n );		// ep
	be32( &th[20], n );		// cdp
	be32( &th[24], 1 );		// cdpt
	be16( &th[28], 1 );		// trid
	be16( &th[30], 1 );
	be16( &th[32], 1 );
	be16( &th[34], 1 );		// duse
	be16( &th[70], (unsigned short)(-100) ); // scalco
	be32( &th[72], cx );
	be32( &th[76], cy );
	be32( &th[80], cx );
	be32( &th[84], cy );
	be16( &th[88], 1 );		// coordinate units = m
	be16( &th[108], 0 );		// delrt
	be16( &th[114], (unsigned short)info.ns );
	be16( &th[116], (unsigned short)hdt );
	be32( &th[180], cx );		// Xcdp
	be32( &th[184], cy );		// Ycdp
	be32( &th[188], par.lineno );	// inline = line number
	be32( &th[192], n );		// crossline = trace
	be32( &th[196], n );		// shotpoint
	out.write( (const char*)th.data(), cTrcHdrSize );

	const float* src = &data[(size_t)t*info.ns];
	for ( int s=0; s<info.ns; s++ )
	    bef32( &smp[(size_t)s*4], src[s] );
	out.write( (const char*)smp.data(), (qint64)info.ns*4 );
    }
    out.close();
    errmsg.clear();
    return true;
}
