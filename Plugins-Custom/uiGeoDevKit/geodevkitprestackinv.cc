/*+
 GeoDevKit 叠前 AVO 同时反演 —— OD 集成层实现（M2）
 见 geodevkitprestackinv.h。逐道对齐多角体 -> 装配低频 -> 内核反演 -> 写体。
-*/

#include "geodevkitprestackinv.h"
#include "geodevkitavo.h"

#include "binid.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "ptrman.h"
#include "seisread.h"
#include "seistrc.h"
#include "seisselectionimpl.h"
#include "trckeysampling.h"
#include "samplingdata.h"

#include <QElapsedTimer>
#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <tuple>

#include <QRegularExpression>

namespace GeoDevPrestack
{

using namespace GeoDevInv;

static double clampD( double v, double lo, double hi )
{ return v<lo?lo:(v>hi?hi:v); }

// 无人值守性能诊断：OD_GEODEVKIT_PRESTACK_MARKDIR 指定时写阶段标记
static void psMarkStage( const char* stage )
{
    const QByteArray d = qgetenv("OD_GEODEVKIT_PRESTACK_MARKDIR");
    if ( d.isEmpty() ) return;
    QFile f( QString::fromLocal8Bit(d.constData()) + QStringLiteral("/") +
             QString::fromUtf8(stage) + QStringLiteral(".txt") );
    if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
        QTextStream(&f) << QStringLiteral("ok\n");
}

static bool midFromKey( const QString& key, MultiID& mid )
{
    if ( key.isEmpty() ) return false;
    mid.fromString( key.toUtf8().constData() );
    return !mid.isUdf();
}

//---- SEG-Y 直读模式（用于 Alba 真数据在 UI 现场跑，绕过 ODT 体数据库）----
// 由环境变量 OD_GEODEVKIT_SEGY_MODE=1 触发；此时角度体 key = SEG-Y 文件路径。
// 只读固定 3600 字节头 + 每道 240 字节头 + ns 个 IEEE-BE float32。
// 道按文件顺序映射为规整伪网格：inline = 道序号, xline = 1。
static bool segyMode()
{
    const QByteArray v = qgetenv("OD_GEODEVKIT_SEGY_MODE");
    return !v.isEmpty() && v.toInt()!=0;
}

static int segyNS()
{
    const QByteArray v = qgetenv("OD_GEODEVKIT_SEGY_NS");
    bool ok=false; const int n=v.toInt(&ok);
    return ok && n>0 ? n : 151;
}

static double segyDt()
{
    const QByteArray v = qgetenv("OD_GEODEVKIT_SEGY_DT");
    bool ok=false; const double d=v.toDouble(&ok);
    return ok && d>0 ? d : 0.004;
}

static double segyT0()
{
    const QByteArray v = qgetenv("OD_GEODEVKIT_SEGY_T0");
    bool ok=false; const double t=v.toDouble(&ok);
    return ok ? t : 1.6;
}

// 读一个 SEG-Y 文件的全部道数据，返回 [ntr][ns]（IEEE-BE -> native）。
static bool readSegyFile( const QString& path, int ns,
                          std::vector<std::vector<float> >& out,
                          int& ntr, QString& err )
{
    QFile f( path );
    if ( !f.open(QIODevice::ReadOnly) )
    { err = QStringLiteral("无法打开 SEG-Y: %1").arg(path); return false; }
    const qint64 sz = f.size();
    const qint64 trbytes = 240 + (qint64)ns*4;
    if ( sz < 3600 || (sz-3600)%trbytes!=0 )
    { err = QStringLiteral("SEG-Y 大小与 ns 不符: %1").arg(path); return false; }
    ntr = (int)((sz-3600)/trbytes);
    out.assign( ntr, std::vector<float>(ns, 0.f) );
    f.seek(3600);
    std::vector<unsigned char> buf( (size_t)trbytes );
    for ( int i=0; i<ntr; i++ )
    {
        if ( f.read((char*)buf.data(), trbytes)!=trbytes )
        { err = QStringLiteral("SEG-Y 读取截断: %1").arg(path); return false; }
        const unsigned char* p = buf.data()+240;
        float* dst = out[i].data();
        for ( int k=0; k<ns; k++, p+=4 )
        {
            // IEEE-BE: p[0] 是最高字节。大端组装成 uint32，再用 memcpy
            // 把位模式解释为 float（x86 为小端，数值 u 的位模式即 IEEE754 值）。
            const unsigned int u = ((unsigned int)p[0]<<24)|((unsigned int)p[1]<<16)
                                 | ((unsigned int)p[2]<<8)|(unsigned int)p[3];
            float val; std::memcpy(&val, &u, 4);
            dst[k] = val;
        }
    }
    return true;
}

// 读低频文件: 3×ns float32（行序 lp/ls/lr，native little-endian）→ 逐样点曲线
static bool readLFFile( const QString& path, int ns,
                        std::vector<float>& lp, std::vector<float>& ls,
                        std::vector<float>& lr, QString& err )
{
    QFile f( path );
    if ( !f.open(QIODevice::ReadOnly) )
    { err = QStringLiteral("无法打开低频文件: %1").arg(path); return false; }
    const QByteArray all = f.readAll();
    if ( all.size() < (qint64)3*ns*4 )
    { err = QStringLiteral("低频文件大小不足: %1").arg(path); return false; }
    lp.assign(ns,0.f); ls.assign(ns,0.f); lr.assign(ns,0.f);
    const float* p = reinterpret_cast<const float*>(all.constData());
    for ( int k=0; k<ns; k++ ) { lp[k]=p[k]; ls[k]=p[ns+k]; lr[k]=p[2*ns+k]; }
    return true;
}

//---- 空间变化低频文件（逐道 3×ns）---------------------------------------
// 布局 [ntr][3][ns]：第 t 道 offset = (t*3+p)*ns。文件大小 >= ntr*3*ns*4。
// 用于井控 IDW 低频（P0 实测 Zp corr +0.01），由 OD_GEODEVKIT_LF_FILE 指定，
// 按文件大小自动区分恒定(3×ns)与逐道(ntr×3×ns)两种格式，兼容旧 alba_lf.bin。
static bool readSpatialLFFile( const QString& path, int ntr, int ns,
                        std::vector<float>& lnp, std::vector<float>& lns,
                        std::vector<float>& lnr, QString& err )
{
    QFile f( path );
    if ( !f.open(QIODevice::ReadOnly) )
    { err = QStringLiteral("无法打开空间低频文件: %1").arg(path); return false; }
    const QByteArray all = f.readAll();
    const qint64 need = (qint64)ntr*3*ns*4;
    if ( all.size() < need )
    { err = QStringLiteral("空间低频文件大小不足: %1 (需 %2 B)").arg(path).arg(need); return false; }
    const float* p = reinterpret_cast<const float*>(all.constData());
    const size_t total = (size_t)ntr*ns;
    lnp.assign(total,0.f); lns.assign(total,0.f); lnr.assign(total,0.f);
    for ( int t=0; t<ntr; t++ )
    {
        const size_t base=(size_t)t*ns;
        const float* tp = p + (size_t)t*3*ns;
        for ( int k=0; k<ns; k++ )
        { lnp[base+k]=tp[k]; lns[base+k]=tp[ns+k]; lnr[base+k]=tp[2*ns+k]; }
    }
    return true;
}

//---- P1 层位文件读取 ----------------------------------------------------
// 支持两种格式（空白分隔，# 开头为注释）：
//   A) 四列 "inl crl top_sec bot_sec" —— 按 (inl,crl) 网格坐标映射到道；
//   B) 两列 "top_sec bot_sec"        —— 按文件行序 = 道序（Alba 52693 道逐道对应）。
// 读到 top/bot 数组（长度 ntr，无效道填 0），返回解析出的记录数。
static int readHorizonFile( const QString& path, const Grid3D& grid,
                            std::vector<double>& top, std::vector<double>& bot,
                            QString& err )
{
    top.assign( grid.ntr(), 0.0 );
    bot.assign( grid.ntr(), 0.0 );
    if ( path.isEmpty() ) { err=QStringLiteral("层位文件名为空"); return 0; }
    QFile f( path );
    if ( !f.open(QIODevice::ReadOnly|QIODevice::Text) )
    { err=QStringLiteral("无法打开层位文件: %1").arg(path); return 0; }

    struct Rec { int inl, crl; double tp, bt; };
    std::vector<Rec> recs;
    bool fourcol = false;
    QTextStream ts(&f);
    while ( !ts.atEnd() )
    {
	QString line = ts.readLine().trimmed();
	if ( line.isEmpty() || line.startsWith(QLatin1Char('#')) ) continue;
	const QStringList t = line.split( QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts );
	if ( t.size()<2 ) continue;
	bool ok1=false, ok2=false;
	if ( t.size()>=4 )
	{
	    const int inl=t[0].toInt(&ok1), crl=t[1].toInt(&ok2);
	    const double tp=t[2].toDouble(&ok1), bt=t[3].toDouble(&ok2);
	    if ( ok1 && ok2 ) { recs.push_back({inl,crl,tp,bt}); fourcol=true; }
	}
	else
	{
	    const double tp=t[0].toDouble(&ok1), bt=t[1].toDouble(&ok2);
	    if ( ok1 && ok2 ) recs.push_back({0,0,tp,bt});
	}
    }
    if ( recs.empty() ) { err=QStringLiteral("层位文件无有效记录"); return 0; }

    if ( fourcol )
    {
	std::map<std::pair<int,int>,std::pair<double,double> > lut;
	for ( const Rec& r : recs ) lut[{r.inl,r.crl}]={r.tp,r.bt};
	int nhit=0;
	for ( int il=0; il<grid.ninl(); il++ )
	{
	    const int inl=grid.inl0+il*grid.inlstep;
	    for ( int ic=0; ic<grid.ncrl(); ic++ )
	    {
		const int crl=grid.crl0+ic*grid.crlstep;
		auto it=lut.find({inl,crl});
		if ( it==lut.end() ) continue;
		const size_t t=(size_t)il*grid.ncrl()+ic;
		top[t]=it->second.first; bot[t]=it->second.second; nhit++;
	    }
	}
	if ( nhit<2 ) { err=QStringLiteral("层位 (inl,crl) 与网格无交集"); return 0; }
	return nhit;
    }
    else
    {
	const size_t n=std::min( recs.size(), grid.ntr() );
	for ( size_t i=0; i<n; i++ ) { top[i]=recs[i].tp; bot[i]=recs[i].bt; }
	return (int)n;
    }
}

static float sampleTrc( const SeisTrc& trc, double t, double st, double sdt )
{
    const int n = trc.size();
    if ( n<1 || sdt<=0.0 ) return 0.f;
    const double rel = ( t - st )/sdt;
    const double pc = clampD( rel, 0.0, (double)(n-1) );
    const int i0 = std::min( n-1, (int)std::floor(pc+1e-9) );
    const int i1 = std::min( n-1, i0+1 );
    const float f = (float)( pc-(double)i0 );
    const float v0 = trc.get( i0, 0 );
    const float v1 = trc.get( i1, 0 );
    return v0 + (v1-v0)*f;
}

bool getPrestackGrid( const PrestackParams& prm, Grid3D& grid, QString& err )
{
    if ( prm.angles.size()<2 )
    {
	err = QStringLiteral("叠前反演需要至少 2 个角度体");
	return false;
    }
    if ( segyMode() )
    {
        // 伪网格：inline = 道序号(0..N-1), xline = 1
        QFile f( prm.angles[0].key );
        if ( !f.open(QIODevice::ReadOnly) )
        { err = QStringLiteral("SEG-Y 模式无法打开: %1").arg(prm.angles[0].key); return false; }
        const int ns = segyNS();
        const qint64 trbytes = 240 + (qint64)ns*4;
        const int ntr = (int)((f.size()-3600)/trbytes);
        if ( ntr<2 )
        { err = QStringLiteral("SEG-Y 道数不足"); return false; }
        grid.inl0=0; grid.inl1=ntr-1; grid.inlstep=1;
        grid.crl0=1; grid.crl1=1; grid.crlstep=1;
        grid.t0=(float)segyT0(); grid.dt=(float)segyDt(); grid.nz=ns;
        if ( prm.limit_grid )
        {
            grid.inl0=std::max(0,prm.lim_inl0);
            grid.inl1=std::min(ntr-1,prm.lim_inl1);
            grid.inlstep=std::max(1,prm.lim_inlstep);
            if ( grid.inl1<grid.inl0 ) grid.inl1=grid.inl0;
        }
        return true;
    }
    double z0=0, z1=0, dz=0;
    int i0=0,i1=0,is=1,c0=0,c1=0,cs=1;
    if ( !getSeismicInfo( prm.angles[0].key, z0,z1,dz, i0,i1,is, c0,c1,cs, err ) )
	return false;
    grid.inl0=i0; grid.inl1=i1; grid.inlstep=is;
    grid.crl0=c0; grid.crl1=c1; grid.crlstep=cs;
    grid.t0=(float)z0; grid.dt=(float)dz;
    grid.nz = dz>0 ? (int)std::floor((z1-z0)/dz)+1 : 0;
    if ( grid.nz<4 )
    {
	err = QStringLiteral("角度体 Z 样点不足");
	return false;
    }
    // 可选：限制到子范围（客户演示只跑一小块，秒级出结果）
    if ( prm.limit_grid )
    {
	auto clampRange = []( int a0,int a1,int as,int L0,int L1 ) {
	    a0 = std::max(a0, L0); a1 = std::min(a1, L1);
	    if ( a1<a0 ) { a1=a0; }
	    // 对齐到原 step 网格
	    a0 = L0 + ((a0-L0)/as)*as;
	    return std::make_tuple(a0, a1, as);
	};
	std::tie(grid.inl0,grid.inl1,grid.inlstep) =
	    clampRange( prm.lim_inl0, prm.lim_inl1, std::max(1,prm.lim_inlstep), i0, i1 );
	std::tie(grid.crl0,grid.crl1,grid.crlstep) =
	    clampRange( prm.lim_crl0, prm.lim_crl1, std::max(1,prm.lim_crlstep), c0, c1 );
	if ( grid.ninl()<1 || grid.ncrl()<1 )
	{
	    err = QStringLiteral("限制网格范围与角度体不重叠");
	    return false;
	}
    }
    return true;
}

//---- 井控低频模型：三属性 IDW 插值到网格 --------------------------------
static bool buildLF( const PrestackParams& prm, const Grid3D& grid,
		     std::vector<float>& lnp, std::vector<float>& lns,
		     std::vector<float>& lnr, QString& err )
{
    const size_t total = grid.total();
    std::vector<double> num_zp(total,0.0), num_zs(total,0.0), num_rho(total,0.0), den(total,0.0);
    bool any = false;
    // SEG-Y 模式：从文件读空间恒定的 3×ns 低频曲线（与 Python 原型同源）
    if ( segyMode() )
    {
        const QByteArray lf = qgetenv("OD_GEODEVKIT_LF_FILE");
        if ( !lf.isEmpty() )
        {
            const QString lfpath = QString::fromLocal8Bit(lf.constData());
            // 按文件大小自动区分：>= ntr*3*nz*4 为逐道空间低频；否则视为恒定 3×nz。
            QFileInfo lfi( lfpath );
            const bool spatial = lfi.size() >= (qint64)grid.ntr()*3*grid.nz*4;
            if ( spatial )
                return readSpatialLFFile( lfpath, (int)grid.ntr(), grid.nz, lnp,lns,lnr, err );
            std::vector<float> lp,ls,lr;
            if ( !readLFFile(lfpath, grid.nz, lp,ls,lr, err) )
                return false;
            if ( (int)lp.size()!=grid.nz )
            { err = QStringLiteral("低频文件样点数与网格不符"); return false; }
            lnp.assign(total,0.f); lns.assign(total,0.f); lnr.assign(total,0.f);
            for ( size_t t=0; t<grid.ntr(); t++ )
            {
                const size_t base=t*(size_t)grid.nz;
                for ( int k=0; k<grid.nz; k++ )
                { lnp[base+k]=lp[k]; lns[base+k]=ls[k]; lnr[base+k]=lr[k]; }
            }
            return true;
        }
    }
    if ( prm.use_well_lf )
    {
	for ( const QString& wn : prm.wells )
	{
	    WellProfile prof;
	    QString we;
	    if ( !loadWellLogs( wn, grid, prof, we ) || !prof.ok )
		continue;
	    // 低频平滑每条曲线
	    const int sm = std::max( 3, (int)( prm.lf_smooth_ms/1000.0/grid.dt ) );
	    std::vector<float> zp( grid.nz ), zs( grid.nz ), rho( grid.nz );
	    // ai 即 Zp；Vs 由 ratio 得到；rho 直接取
	    for ( int k=0; k<grid.nz; k++ )
	    {
		zp[k] = prof.ai[k];
		const double vp = prof.vp[k]>0 ? (double)prof.vp[k] : (double)prof.ai[k]/std::max(prof.rho[k],1.0f);
		const double vs = prof.vs[k]>0 ? (double)prof.vs[k] : vp/std::max(prof.ratio[k],1.5f);
		zs[k] = (float)( vs*prof.rho[k] );
		rho[k] = prof.rho[k];
	    }
	    // 高斯平滑（边界钳制）
	    auto smooth = [&]( const std::vector<float>& in ) {
		std::vector<float> out( in );
		const int h = sm/2;
		for ( int k=0; k<grid.nz; k++ )
		{
		    const int a=std::max(0,k-h), b=std::min(grid.nz,k+h+1);
		    double s=0; for ( int i=a; i<b; i++ ) s+=in[i];
		    out[k]=(float)(s/(double)(b-a));
		}
		return out;
	    };
	    zp = smooth(zp); zs = smooth(zs); rho = smooth(rho);
	    any = true;
	    for ( int il=0; il<grid.ninl(); il++ )
	    {
		const int inl = grid.inl0 + il*grid.inlstep;
		for ( int ic=0; ic<grid.ncrl(); ic++ )
		{
		    const int crl = grid.crl0 + ic*grid.crlstep;
		    const double dx=(double)(inl-prof.inl), dy=(double)(crl-prof.crl);
		    const double dist=std::sqrt(dx*dx+dy*dy);
		    const double w = dist<1e-6 ? 1e6 : 1.0/std::pow(dist, prm.idw_power);
		    const size_t base=(size_t)(il*grid.ncrl()+ic)*(size_t)grid.nz;
		    for ( int k=0; k<grid.nz; k++ )
		    {
			num_zp[base+k]+=w*zp[k];
			num_zs[base+k]+=w*zs[k];
			num_rho[base+k]+=w*rho[k];
			den[base+k]+=w;
		    }
		}
	    }
	}
    }
    lnp.assign( total, 0.f ); lns.assign( total, 0.f ); lnr.assign( total, 0.f );
    for ( size_t i=0; i<total; i++ )
    {
	double zp, zs, rho;
	if ( any && den[i]>0.0 )
	{
	    zp=num_zp[i]/den[i]; zs=num_zs[i]/den[i]; rho=num_rho[i]/den[i];
	}
	else
	{
	    zp=prm.default_zp; zs=prm.default_zs; rho=prm.default_rho;
	}
	lnp[i]=(float)std::log( std::max(zp,1.0) );
	lns[i]=(float)std::log( std::max(zs,1.0) );
	lnr[i]=(float)std::log( std::max(rho,1.0) );
    }
    if ( !any )
	err = QStringLiteral("无有效井低频，使用常量背景");
    return true;
}

bool runPrestackInversion( const PrestackParams& prm, const Grid3D& grid,
			   PrestackResult& res, QString& report,
			   const std::function<void(int,int)>& progress )
{
    res = PrestackResult();
    res.grid = grid;
    QElapsedTimer tm; tm.start();
    const int nang = (int)prm.angles.size();
    const int nz = grid.nz;
    const size_t total = grid.total();
    if ( nang<2 || nz<4 )
    {
	report = QStringLiteral("叠前反演：参数无效（角度体<2 或样点<4）");
	return false;
    }

    // 子波（M3：每角可独立子波，空则回退全局 wavelet_file，再回退内置 Ricker）
    // 内置 Ricker 频率/极性可与 Jason Alba 独立验证结果对齐：35Hz 反相、零时移。
    // 若从文件加载，则完全尊重文件内容（文件自带极性），不再额外翻转。
    std::vector<float> wave_global;
    int wshift=0;
    QString waveSrc;
    if ( !prm.wavelet_file.isEmpty() )
    {
	QString we;
	if ( !loadWaveletFile( prm.wavelet_file, grid.dt, wave_global, wshift, we ) || wave_global.empty() )
	{
	    report = QStringLiteral("叠前反演：全局子波读取失败 - %1").arg(we);
	    return false;
	}
	waveSrc = QStringLiteral("文件:%1(shift=%2)").arg(prm.wavelet_file).arg(wshift);
    }
    else
    {
	wave_global = GeoDevAVO::ricker( prm.wavelet_freq_hz, grid.dt, 61 );
	if ( prm.wavelet_polarity < 0.0 )
	    for ( float& x : wave_global ) x = -x;
	waveSrc = QStringLiteral("内置Ricker %1Hz %2, shift=%3")
		    .arg(prm.wavelet_freq_hz,0,'f',0)
		    .arg(prm.wavelet_polarity<0.0?QStringLiteral("反相"):QStringLiteral("正相"))
		    .arg(wshift);
    }
    std::vector<std::vector<float> > wave_per_angle( nang );
    int n_wave_loaded = 0;
    int n_wave_freq = 0;
    for ( int a=0; a<nang; a++ )
    {
	wave_per_angle[a] = wave_global;	// 默认继承全局
	// P2：每角内置 Ricker 独立主频（无子波文件时生效）。
	if ( prm.wavelet_file.isEmpty() && prm.angles[a].wavelet_freq_hz>0.0 )
	{
	    wave_per_angle[a] = GeoDevAVO::ricker( prm.angles[a].wavelet_freq_hz, grid.dt, 61 );
	    if ( prm.wavelet_polarity<0.0 )
		for ( float& x : wave_per_angle[a] ) x = -x;
	    n_wave_freq++;
	}
	const QString& wf = prm.angles[a].wavelet_file;
	if ( !wf.isEmpty() )
	{
	    QString we;
	    std::vector<float> wa;
	    int sh=0;
	    if ( loadWaveletFile( wf, grid.dt, wa, sh, we ) && !wa.empty() )
	    {
		wave_per_angle[a] = wa;
		n_wave_loaded++;
	    }
	    else
	    {
		report = QStringLiteral("叠前反演：角度 %1 子波读取失败(%2)，回退全局子波")
			    .arg(a).arg(we);
		// 不致命，回退全局
	    }
	}
    }

    // 低频模型
    QString lfErr;
    std::vector<float> lnp_lf, lns_lf, lnr_lf;
    if ( !buildLF( prm, grid, lnp_lf, lns_lf, lnr_lf, lfErr ) )
    {
	report = QStringLiteral("叠前反演：低频模型失败 - %1").arg(lfErr);
	return false;
    }

    const size_t ntr = grid.ntr();
    std::vector<std::vector<float> > seis( nang );
    for ( int a=0; a<nang; a++ ) seis[a].assign( total, 0.f );
    std::vector<unsigned char> have( ntr, 0 );

    if ( segyMode() )
    {
        // SEG-Y 直读：每角一个文件，道序 → inline；只把网格范围内道装入 seis。
        for ( int a=0; a<nang; a++ )
        {
            std::vector<std::vector<float> > raw;
            int nraw=0; QString se;
            if ( !readSegyFile(prm.angles[a].key, nz, raw, nraw, se) )
            { report = se; return false; }
            for ( size_t t=0; t<grid.ntr(); t++ )
            {
                const int src = grid.inl0 + (int)t*grid.inlstep; // 道序号
                if ( src<0 || src>=nraw ) continue;
                const size_t base = t*(size_t)nz;
                const float* s = raw[src].data();
                // SEG-Y 起点即 grid.t0，逐样点直接拷贝
                for ( int k=0; k<nz; k++ ) seis[a][base+k] = s[k];
                if ( a==0 ) have[t]=1;
            }
        }
    }
    else
    {
        // 打开所有角度体读取器（ODT 原生路径）
        std::vector<MultiID> mids( nang );
        std::vector<SeisTrcReader*> rdrs( nang, nullptr );
        for ( int a=0; a<nang; a++ )
        {
            if ( !midFromKey( prm.angles[a].key, mids[a] ) )
            {
                report = QStringLiteral("叠前反演：角度体 %1 MultiID 无效").arg(a);
                return false;
            }
            rdrs[a] = new SeisTrcReader( mids[a], Seis::Vol );
            rdrs[a]->forceFloatData();
            if ( prm.limit_grid )
            {
                TrcKeySampling tks;
                tks.start_ = BinID(grid.inl0,grid.crl0);
                tks.stop_  = BinID(grid.inl1,grid.crl1);
                tks.step_  = BinID(grid.inlstep,grid.crlstep);
                rdrs[a]->setSelData( new Seis::RangeSelData(tks) );
            }
            if ( !rdrs[a]->prepareWork() )
            {
                report = QStringLiteral("叠前反演：角度体 %1 无法打开").arg(a);
                for ( auto* r : rdrs ) delete r;
                return false;
            }
        }

        psMarkStage("stage_opened");

        // 预读每角全部道到按 (il,ic) 索引的缓冲
        for ( int a=0; a<nang; a++ )
        {
            if ( prm.limit_grid )
            {
                SeisTrcInfo ti; SeisTrc trc;
                while ( true )
                {
                    const int res = rdrs[a]->get( ti );
                    if ( res==0 ) break;
                    if ( res!=1 ) continue;
                    const BinID bid = ti.binID();
                    const int di = bid.inl()-grid.inl0, dc = bid.crl()-grid.crl0;
                    if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 ) continue;
                    const int il=di/grid.inlstep, ic=dc/grid.crlstep;
                    if ( il>=grid.ninl() || ic>=grid.ncrl() ) continue;
                    trc.info() = ti;
                    if ( !rdrs[a]->getData( trc.data() ) ) continue;
                    const double st=ti.sampling_.start_, sdt=ti.sampling_.step_;
                    const size_t base=(size_t)(il*grid.ncrl()+ic)*(size_t)nz;
                    for ( int k=0; k<nz; k++ )
                        seis[a][base+k] = sampleTrc( trc, (double)grid.t0+k*grid.dt, st, sdt );
                    if ( a==0 ) have[(size_t)il*grid.ncrl()+ic]=1;
                }
            }
            else
            {
                SeisTrc trc;
                while ( rdrs[a]->get(trc) )
                {
                    const BinID bid = trc.info().binID();
                    const int di = bid.inl()-grid.inl0, dc = bid.crl()-grid.crl0;
                    if ( di<0 || dc<0 || di%grid.inlstep!=0 || dc%grid.crlstep!=0 ) continue;
                    const int il=di/grid.inlstep, ic=dc/grid.crlstep;
                    if ( il>=grid.ninl() || ic>=grid.ncrl() ) continue;
                    const double st=trc.info().sampling_.start_, sdt=trc.info().sampling_.step_;
                    const size_t base=(size_t)(il*grid.ncrl()+ic)*(size_t)nz;
                    for ( int k=0; k<nz; k++ )
                        seis[a][base+k] = sampleTrc( trc, (double)grid.t0+k*grid.dt, st, sdt );
                    if ( a==0 ) have[(size_t)il*grid.ncrl()+ic]=1;
                }
            }
        }
        for ( auto* r : rdrs ) delete r;
    }
    psMarkStage("stage_read");

    // 输出缓冲（M3：增加 rho 密度体）
    res.zp.assign( total, 0.f ); res.zs.assign( total, 0.f );
    res.rho.assign( total, 0.f );
    res.vpvs.assign( total, 1.73f );
    res.residual.assign( nang, std::vector<float>(total,0.f) );
    res.synthetic.assign( nang, std::vector<float>(total,0.f) );

    GeoDevAVO::AVOParams apar;
    apar.nparams = prm.rho_fixed ? 2 : 3;
    apar.cg_iters = prm.cg_iters;
    apar.lambda = prm.lambda;
    apar.dt = grid.dt;
    apar.output_lp_hz = prm.output_lp_hz;
    apar.use_const_gamma = true;
    apar.lambda_rho_factor = prm.lambda_rho_factor;
    apar.rho_lp_hz = prm.rho_lp_hz;
     apar.rho_min = prm.rho_min;
    apar.rho_max = prm.rho_max;

    // P4-A：扰动钳制上限可配置。默认 prm.maxdev=ln0.4（Alba 全量实测 std 36x->8.4x，
    // corr_hp 几乎无损），env OD_GEODEVKIT_PRESTACK_MAXDEV 覆盖（兼容无人值守扫描）。
    double maxdev = prm.maxdev;
    if ( maxdev<=0.0 ) maxdev = std::log( 6.0 );   // 兼容未设字段的旧调用方
    {
	const QByteArray md = qgetenv("OD_GEODEVKIT_PRESTACK_MAXDEV");
	if ( !md.isEmpty() )
	{
	    bool ok=false; const double v=md.toDouble(&ok);
	    if ( ok && v>0.0 && v<6.0 ) maxdev=v;
	}
    }

    // P1：层位对齐需要保留 ln 域扰动矩阵 [nparams][ntr*nz]。
    // 仅在开启层位对齐时分配，避免常规运行额外内存开销。
    const int np = apar.nparams;
    std::vector<std::vector<float> > pert;
    const bool doHorizon = prm.horizon_align && !prm.horizon_file.isEmpty();
    // P2：空间正则与层位对齐共用 pert 扰动矩阵，任一开启即分配
    const bool doSpatial = prm.spatial_align && prm.spatial_alpha>0.0;
    // P2'：目标函数内耦合（块 Jacobi）。与事后平滑互斥，优先于 doSpatial。
    const bool doCoupled = prm.spatial_coupled && prm.spatial_mu>0.0;
    if ( doHorizon || doSpatial || doCoupled )
	for ( int p=0; p<np; p++ ) pert.push_back( std::vector<float>(total,0.f) );

    // P2'：耦合求解需要把每道数据收集成二维结构（[ntr][nang] angles）
    std::vector<std::vector<GeoDevAVO::AngleTrace> > angles_all;
    std::vector<std::vector<float> > lp_all, ls_all, lr_all;
    if ( doCoupled )
    {
	angles_all.resize( ntr );
	lp_all.resize( ntr ); ls_all.resize( ntr ); lr_all.resize( ntr );
    }

    double dropSum=0.0; int dropN=0;
    int done=0;
    for ( size_t t=0; t<ntr; t++ )
    {
	const size_t base=t*(size_t)nz;
	if ( !have[t] ) continue;
	std::vector<GeoDevAVO::AngleTrace> angles( nang );
	for ( int a=0; a<nang; a++ )
	{
	    angles[a].angle_deg = prm.angles[a].angle_deg;
	    angles[a].weight = prm.angles[a].weight;
	    angles[a].wavelet = wave_per_angle[a];	// M3：每角独立子波
	    angles[a].data.assign( seis[a].begin()+base, seis[a].begin()+base+nz );
	}
	std::vector<float> lp( lnp_lf.begin()+base, lnp_lf.begin()+base+nz );
	std::vector<float> ls( lns_lf.begin()+base, lns_lf.begin()+base+nz );
	std::vector<float> lr( lnr_lf.begin()+base, lnr_lf.begin()+base+nz );
	if ( doCoupled )
	{
	    angles_all[t] = angles;
	    lp_all[t] = lp; ls_all[t] = ls; lr_all[t] = lr;
	}
	GeoDevAVO::AVOResult ar;
	if ( !GeoDevAVO::invert( angles, lp, ls, lr, apar, ar ) )
	    continue;
	// 相对低频模型的扰动上限（默认 ±ln6，即 Zp/Zs 在低频 1/6–6 倍内；
	// P4-A 可由 OD_GEODEVKIT_PRESTACK_MAXDEV 收紧）。
	// 病态输入（角道过于相似/低频异常）会令 CG 解发散，指数后溢出；
	// 这是反演标准做法，保证任意输入下输出量级物理合理。
	for ( int k=0; k<nz; k++ )
	{
	const double dp = clampD( (double)ar.lnp[k]-(double)lp[k], -maxdev, maxdev );
	const double ds = clampD( (double)ar.lns[k]-(double)ls[k], -maxdev, maxdev );
	const double dr = clampD( (double)ar.lnr[k]-(double)lr[k], -maxdev, maxdev );
	if ( doHorizon || doSpatial )
	{
	    pert[0][base+k]=(float)dp;
	    pert[1][base+k]=(float)ds;
	    if ( np>=3 ) pert[2][base+k]=(float)dr;
	}
	const double zp=std::exp( (double)lp[k]+dp );
	    const double zs=std::exp( (double)ls[k]+ds );
	    const double rho=std::exp( (double)lr[k]+dr );
	    res.zp[base+k]=(float)zp;
	    res.zs[base+k]=(float)zs;
	    res.rho[base+k]=(float)rho;		// M3：密度体
	    // Vp/Vs = (Zp/ρ)/(Zs/ρ) = Zp/Zs
	    res.vpvs[base+k]=(float)( zs>0 ? zp/zs : 1.73 );
	    for ( int a=0; a<nang; a++ )
	    {
		res.residual[a][base+k]=ar.residual[a][k];
		res.synthetic[a][base+k]=ar.synthetic[a][k];
	    }
	}
	if ( ar.resid_drop_pct>-100.0 ) { dropSum+=ar.resid_drop_pct; dropN++; }
	done++;
	if ( progress && (done%8)==0 ) progress( done, (int)ntr );
    }

    // P2'：目标函数内耦合（块 Jacobi）——替代逐道独立 CG + 事后平滑。
    // 把空间先验写进正规方程： (λ+μ·deg)I m = b + μ·deg·m_neighbor，
    // 每轮固定邻居重解 CG，多轮迭代收敛到全局耦合解。
    int coupled_ntr = 0;
    if ( doCoupled )
    {
	GeoDevAVO::CoupledInvertParams cpl;
	cpl.mu = prm.spatial_mu; cpl.deg = 2.0;
	cpl.niter = prm.spatial_coupled_iter;
	cpl.win = prm.spatial_win; cpl.use_jacobi = true;
	coupled_ntr = GeoDevAVO::invertCoupled( angles_all, lp_all, ls_all, lr_all,
					       have, apar, cpl, pert );
    }

    // P1：层位引导的扰动对齐后处理（默认关闭）。
    // 用层位时间把每道扰动沿构造 τ 域对齐、道间平均、映射回，再按 alpha 混合。
    if ( doHorizon )
    {
	QString hErr;
	std::vector<double> htop, hbot;
	const int nh = readHorizonFile( prm.horizon_file, grid, htop, hbot, hErr );
	if ( nh<2 )
	{
	    report = QStringLiteral("叠前反演：层位文件无效(%1)，跳过层位对齐").arg(hErr);
	}
	else
	{
	    GeoDevAVO::HorizonAlignParams hp;
	    hp.alpha=prm.horizon_alpha; hp.ntau=prm.horizon_ntau;
	    hp.t0=grid.t0; hp.dt=grid.dt; hp.nz=nz; hp.ntr=(int)ntr; hp.nparams=np;
	    res.horizon_ntr = GeoDevAVO::alignToHorizon( pert, htop, hbot, hp );
	}
    }

    // P2：道序空间正则后处理（默认关闭）。层位对齐之后再平滑，二者可叠加。
    // 耦合模式(doCoupled)已把空间先验写进目标函数，跳过此处的事后平滑。
    int spatial_ntr = 0;
    if ( doSpatial && !doCoupled )
    {
	GeoDevAVO::SpatialSmoothParams sp;
	sp.alpha=prm.spatial_alpha; sp.win=prm.spatial_win;
	sp.ntr=(int)ntr; sp.nz=nz; sp.nparams=np;
	spatial_ntr = GeoDevAVO::spatialSmoothPert( pert, have, sp );
    }

    // 统一重建：只要启用了层位对齐/空间正则/耦合，就用后处理后的 pert 重建四体。
    if ( doHorizon || doSpatial || doCoupled )
    {
	for ( size_t t2=0; t2<ntr; t2++ )
	{
	    if ( !have[t2] ) continue;
	    const size_t base2=t2*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		const double zp=std::exp( (double)lnp_lf[base2+k]+(double)pert[0][base2+k] );
		const double zs=std::exp( (double)lns_lf[base2+k]+(double)pert[1][base2+k] );
		const double rho=np>=3
		    ? std::exp( (double)lnr_lf[base2+k]+(double)pert[2][base2+k] )
		    : (double)res.rho[base2+k];
		res.zp[base2+k]=(float)zp;
		res.zs[base2+k]=(float)zs;
		if ( np>=3 ) res.rho[base2+k]=(float)rho;
		res.vpvs[base2+k]=(float)( zs>0 ? zp/zs : 1.73 );
	    }
	}
    }

    psMarkStage("stage_inverted");
    res.ntr_done = done;
    res.resid_drop_pct = dropN>0 ? dropSum/dropN : 0.0;
    res.elapsed_s = (double)tm.elapsed()/1000.0;
    if ( done<1 )
    {
	report = QStringLiteral("叠前反演：0 道被处理（角度体与网格不重叠）");
	return false;
    }

    // M3：均值量级统计（仅统计有效道，供 QC 报告）
    // 增量均值（边加边除）：避免巨大有限值累加溢出成 inf。
    double mzp=0.0, mzs=0.0, mrho=0.0, mvv=0.0;
    long nsum=0, nrho=0, nvv=0;
    for ( size_t t=0; t<ntr; t++ )
    {
	if ( !have[t] ) continue;
	const size_t base=t*(size_t)nz;
	for ( int k=0; k<nz; k++ )
	{
	    const float zp=res.zp[base+k], zs=res.zs[base+k];
	    const float rho=res.rho[base+k], vv=res.vpvs[base+k];
	    // 跳过溢出/非有限值，避免单道发散污染整体量级
	    if ( std::isfinite(zp) && zp>0.0 && std::isfinite(zs) && zs>0.0 )
	    {
		nsum++;
		mzp += ( (double)zp - mzp )/(double)nsum;
		mzs += ( (double)zs - mzs )/(double)nsum;
	    }
	    if ( std::isfinite(rho) && rho>0.0 )
	    { nrho++; mrho += ( (double)rho - mrho )/(double)nrho; }
	    if ( std::isfinite(vv) && vv>0.0 )
	    { nvv++; mvv += ( (double)vv - mvv )/(double)nvv; }
	}
    }

    // M3：写回四体到当前工区（可选）
    QStringList written;
    if ( prm.write_volumes )
    {
	QString we;
	struct OutDef { const char* suffix; const char* type; std::vector<float>* data; QString* key; };
	OutDef defs[4] = {
	    { "Zp",   "Impedance", &res.zp,   &res.key_zp },
	    { "Zs",   "Impedance", &res.zs,   &res.key_zs },
	    { "Rho",  "Density",   &res.rho,  &res.key_rho },
	    { "VpVs", "Ratio",     &res.vpvs, &res.key_vpvs }
	};
	for ( const OutDef& d : defs )
	{
	    const QString name = prm.out_prefix + "_" + QString::fromUtf8(d.suffix);
	    QString key;
	    if ( writeVolume( name, grid, *d.data, d.type, key, we ) )
	    {
		*d.key = key;
		written << name;
	    }
	}
    }

    res.ok = true;
    const QString halignTxt = res.horizon_ntr>0
	? QStringLiteral("层位对齐: 启用, %1 道, α=%2").arg(res.horizon_ntr).arg(prm.horizon_alpha,0,'f',2)
	: (doHorizon ? QStringLiteral("层位对齐: 未生效(层位无效)")
		     : QStringLiteral("层位对齐: 关闭"));
    const QString spatialTxt = doCoupled
	? QStringLiteral("空间正则: 目标函数内耦合(块Jacobi), %1 道, μ=%2, %3轮, win=%4")
	    .arg(coupled_ntr).arg(prm.spatial_mu,0,'f',3)
	    .arg(prm.spatial_coupled_iter).arg(prm.spatial_win)
	: (spatial_ntr>0
	    ? QStringLiteral("空间正则: 事后平滑, %1 道, α=%2, win=%3")
	        .arg(spatial_ntr).arg(prm.spatial_alpha,0,'f',2).arg(prm.spatial_win)
	    : QStringLiteral("空间正则: 关闭"));
    const QString waveCntTxt = QStringLiteral("文件%1/频率%2")
	.arg(n_wave_loaded).arg(n_wave_freq);
    report = QStringLiteral( "叠前反演 OK：%1 道，%2 角，ρ%3，每角子波 %4 条，残差平均下降 %5% ，耗时 %6 s\n"
		     "全局子波: %7\n"
		     "量级: Zp=%8 Zs=%9 Rho=%10 Vp/Vs=%11 (Jason Alba 参照 5.25e6/2.17e6/2214/2.46)\n"
		     "%12\n"
		     "%13\n"
		     "写回体: %14" )
		.arg(done).arg(nang)
		.arg(prm.rho_fixed?QStringLiteral("固定"):QStringLiteral("反演"))
		.arg(waveCntTxt)
		.arg(res.resid_drop_pct,0,'f',1)
		.arg(res.elapsed_s,0,'f',1)
		.arg(waveSrc)
		.arg(mzp,0,'e',3).arg(mzs,0,'e',3).arg(mrho,0,'f',1).arg(mvv,0,'f',3)
		.arg(halignTxt)
		.arg(spatialTxt)
		.arg(written.isEmpty()?QStringLiteral("无"):written.join(QStringLiteral(", ")));
    res.report = report;
    return true;
}

} // namespace GeoDevPrestack
