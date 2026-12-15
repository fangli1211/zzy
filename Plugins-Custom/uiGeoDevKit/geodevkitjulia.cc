/*+
________________________________________________________________________

 Fomo.jl 波场正演桥接 —— 外部 Julia 进程 + f32 文件交换

 1. 不链接 Julia C API：启动 "julia --startup-file=no geodevkit_fwd.jl
    <workdir>"，避免对具体 Julia 版本的编译期依赖。
 2. Julia 侧全部是明文 .jl（share/GeoDevKit/julia/），客户可逐行审计。
 3. 计算期间每收到一行输出就回调一次，界面日志可显示实时进度。
 4. 子进程显式注入 JULIA_DEPOT_PATH，保证找到 CUDA.jl / Fomo.jl。
________________________________________________________________________
-*/

#include "geodevkitjulia.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QProcessEnvironment>

#include <algorithm>
#include <cstdio>
#include <cstdlib>


static void setErr( BufferString& err,const QString& msg )
{
    err = msg.toUtf8().constData();
}


GeoDevJuliaBridge::GeoDevJuliaBridge()
{
}


GeoDevJuliaBridge::~GeoDevJuliaBridge()
{
}


void GeoDevJuliaBridge::candidates( std::vector<std::string>& out )
{
    out.clear();
    const QByteArray env = qEnvironmentVariable( "JULIA_EXE" ).toLocal8Bit();
    if ( !env.isEmpty() )
	out.push_back( std::string(env.constData()) );

    // Explicit depot/bin from the current user PATH first.
    const QStringList path = QString::fromLocal8Bit(qgetenv("PATH"))
			     .split(QStringLiteral(";"),Qt::SkipEmptyParts);
    for ( const QString& p : path )
    {
	if ( !p.contains(QStringLiteral("julia"),Qt::CaseInsensitive) )
	    continue;
	const QString exe = p + QStringLiteral("/julia.exe");
	if ( QFileInfo(exe).isFile() )
	{
	    const std::string s( exe.toLocal8Bit().constData() );
	    if ( std::find(out.begin(),out.end(),s)==out.end() )
		out.push_back( s );
	}
    }

    // Common install roots: E:/julia-<ver>/bin/julia.exe, sorted descending.
    const char* roots[] = { "E:/", "D:/", "C:/", "F:/" };
    for ( const char* r : roots )
    {
	QDir d( QString::fromLocal8Bit(r) );
	if ( !d.exists() ) continue;
	const QStringList subs = d.entryList(
		QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name );
	for ( int i=subs.size()-1; i>=0; i-- )
	{
	    if ( !subs[i].startsWith(QStringLiteral("julia"),
				     Qt::CaseInsensitive) ) continue;
	    const QString exe = d.absoluteFilePath( subs[i] +
			QStringLiteral("/bin/julia.exe") );
	    if ( QFileInfo(exe).isFile() )
	    {
		const std::string s( exe.toLocal8Bit().constData() );
		if ( std::find(out.begin(),out.end(),s)==out.end() )
		    out.push_back( s );
	    }
	}
    }
}


void GeoDevJuliaBridge::setExecutable( const char* p )
{
    exe_ = p && *p ? p : "";
}


bool GeoDevJuliaBridge::hasExecutable() const
{
    return !exe_.isEmpty() &&
	   QFileInfo(QString::fromLocal8Bit(exe_.buf())).isFile();
}


void GeoDevJuliaBridge::setScriptDir( const char* p )
{
    scriptdir_ = p && *p ? p : "";
}


void GeoDevJuliaBridge::setDepot( const char* p )
{
    depot_ = p && *p ? p : "";
}


bool GeoDevJuliaBridge::prepare( BufferString& err ) const
{
    if ( !hasExecutable() )
    {
	setErr( err, QStringLiteral("未找到 Julia 可执行文件（julia.exe）。"
		"请设置环境变量 JULIA_EXE，或在计算环境中指定路径。") );
	return false;
    }
    const QString sd = QString::fromLocal8Bit( scriptdir_.buf() );
    if ( sd.isEmpty() ||
	 !QFileInfo(sd + QStringLiteral("/geodevkit_fwd.jl")).isFile() )
    {
	setErr( err, QStringLiteral("Julia 脚本目录缺失：%1（应包含 "
		"geodevkit_fwd.jl）。").arg(sd) );
	return false;
    }
    return true;
}


bool GeoDevJuliaBridge::exec( const char* const* args,int nargs,
			       BufferString& out,int timeoutms,
			       const Progress& onLine ) const
{
    out.setEmpty();
    QStringList sl;
    for ( int i=0; i<nargs; i++ )
	sl << QString::fromLocal8Bit( args[i] );

    QProcess p;
    p.setProgram( QString::fromLocal8Bit(exe_.buf()) );
    p.setArguments( sl );
    p.setProcessChannelMode( QProcess::MergedChannels );

    // Julia 包仓库必须在子进程里显式指定：用户级环境变量不会回灌到
    // 已经运行的 od_main 进程。默认回退到本机 E:/JuliaDepot。
    QProcessEnvironment pe = QProcessEnvironment::systemEnvironment();
    QString depot = QString::fromLocal8Bit( depot_.buf() );
    if ( depot.isEmpty() )
	depot = QString::fromLocal8Bit( qgetenv("JULIA_DEPOT_PATH") );
    if ( depot.isEmpty() && QFileInfo(QStringLiteral("E:/JuliaDepot")).isDir() )
	depot = QStringLiteral("E:/JuliaDepot");
    if ( !depot.isEmpty() )
	pe.insert( QStringLiteral("JULIA_DEPOT_PATH"),depot );
    p.setProcessEnvironment( pe );

    p.start();
    if ( !p.waitForStarted(30000) )
    {
	setErr( out, QStringLiteral("Julia 进程启动失败：%1")
			.arg(p.errorString()) );
	return false;
    }

    QElapsedTimer timer;
    timer.start();
    QByteArray buf;
    while ( p.state()!=QProcess::NotRunning )
    {
	p.waitForReadyRead( 200 );
	const QByteArray chunk = p.readAllStandardOutput();
	if ( !chunk.isEmpty() )
	{
	    buf += chunk;
	    if ( onLine )
	    {
		const QList<QByteArray> lines = chunk.split( '\n' );
		for ( const QByteArray& ln : lines )
		    if ( !ln.trimmed().isEmpty() )
			onLine( QString::fromLocal8Bit(ln).trimmed().toUtf8()
				.constData() );
	    }
	}
	if ( timer.elapsed()>timeoutms )
	{
	    p.kill();
	    p.waitForFinished( 5000 );
	    buf += p.readAll();
	    out = buf.constData();
	    setErr( out, QStringLiteral("Fomo 正演超时（%1 秒）。")
			   .arg(timeoutms/1000) );
	    return false;
	}
	QCoreApplication::processEvents();
    }
    buf += p.readAll();
    out = buf.constData();
    if ( p.exitStatus()!=QProcess::NormalExit || p.exitCode()!=0 )
	return false;
    return true;
}


bool GeoDevJuliaBridge::version( BufferString& ver,BufferString& err ) const
{
    ver.setEmpty();
    if ( !hasExecutable() ) { prepare(err); return false; }
    const char* args[] = { "--version" };
    BufferString out;
    if ( !exec(args,1,out,60000,Progress()) ) { err = out; return false; }
    QStringList lines = QString::fromLocal8Bit( out.buf() )
			.split( QLatin1Char('\n'), Qt::SkipEmptyParts );
    for ( const QString& ln : lines )
    {
	const QString t = ln.trimmed();
	if ( !t.isEmpty() ) { ver = t.toUtf8().constData(); return true; }
    }
    setErr( err, QStringLiteral("Julia 未返回版本号。") );
    return false;
}


// Environment check uses a tiny inline Julia program (no work dir needed).
bool GeoDevJuliaBridge::environment( BufferString& report,BufferString& err ) const
{
    report.setEmpty();
    if ( !hasExecutable() ) { prepare(err); return false; }
    const QString code = QStringLiteral(
	"using CUDA; using Fomo; "
	"println(\"GPU: \", CUDA.name(CUDA.device())); "
	"println(\"devices: \", length(CUDA.devices())); "
	"println(\"Fomo: OK\")" );
    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "--startup-file=no", "-e", c.constData() };
    BufferString out;
    const bool ok = exec( args,3,out,300000,Progress() );
    report = out;
    if ( !ok )
	setErr( err, QStringLiteral("Julia/Fomo 环境自检失败：%1")
			.arg(QString::fromLocal8Bit(out.buf())) );
    return ok;
}


static QString makeWorkDir()
{
    static int counter = 0;
    const QString base = QDir::tempPath() + QStringLiteral(
	"/geodevkit_julia_%1_%2" )
	.arg( QCoreApplication::applicationPid() ).arg( ++counter );
    QDir().mkpath( base );
    return QDir::fromNativeSeparators( base );
}


static bool writeF32( const QString& fn,const float* d,size_t n,QString& why )
{
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly) )
    {
	why = f.errorString();
	return false;
    }
    const qint64 bytes = (qint64)( n*sizeof(float) );
    if ( f.write( (const char*)d,bytes )!=bytes )
    {
	why = f.errorString();
	return false;
    }
    f.close();
    return true;
}


static bool readF32( const QString& fn,std::vector<float>& d,size_t expect,
		     QString& why )
{
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
    {
	why = QStringLiteral("输出文件未生成：%1").arg(fn);
	return false;
    }
    const qint64 sz = f.size();
    if ( sz < (qint64)(expect*sizeof(float)) )
    {
	why = QStringLiteral("输出尺寸不符：%1 字节，至少需要 %2 字节")
		.arg(sz).arg((qint64)(expect*sizeof(float)));
	return false;
    }
    d.resize( expect );
    if ( f.read( (char*)d.data(),(qint64)(expect*sizeof(float)) )!=
	 (qint64)(expect*sizeof(float)) )
    {
	why = QStringLiteral("输出读取失败：%1").arg(fn);
	return false;
    }
    return true;
}


bool GeoDevJuliaBridge::forward( const float* vp,const float* rho,
	int nx,int nz,float dh,float dt,int nt,float f0,int nbc,int fdorder,
	const char* boundary,bool freesurface,
	const std::vector<int>& sxs,const std::vector<int>& szs,
	int rx0,int rx1,int rxstep,int rz,
	std::vector<float>& seis,BufferString& report,BufferString& err,
	const Progress& prog )
{
    seis.clear();
    return run( false,vp,nullptr,rho,nx,nz,dh,dt,nt,f0,nbc,fdorder,
		boundary,freesurface,sxs,szs,rx0,rx1,rxstep,rz,
		&seis,nullptr,nullptr,report,err,prog );
}


bool GeoDevJuliaBridge::forwardElastic( const float* vp,const float* vs,
	const float* rho,int nx,int nz,float dh,float dt,int nt,float f0,
	int nbc,int fdorder,const char* boundary,bool freesurface,
	const std::vector<int>& sxs,const std::vector<int>& szs,
	int rx0,int rx1,int rxstep,int rz,
	std::vector<float>& seisvx,std::vector<float>& seisvz,
	BufferString& report,BufferString& err,const Progress& prog )
{
    seisvx.clear(); seisvz.clear();
    return run( true,vp,vs,rho,nx,nz,dh,dt,nt,f0,nbc,fdorder,
		boundary,freesurface,sxs,szs,rx0,rx1,rxstep,rz,
		nullptr,&seisvx,&seisvz,report,err,prog );
}


bool GeoDevJuliaBridge::run( bool elastic,const float* vp,const float* vs,
	const float* rho,int nx,int nz,float dh,float dt,int nt,float f0,
	int nbc,int fdorder,const char* boundary,bool freesurface,
	const std::vector<int>& sxs,const std::vector<int>& szs,
	int rx0,int rx1,int rxstep,int rz,
	std::vector<float>* seis,std::vector<float>* seisvx,
	std::vector<float>* seisvz,BufferString& report,BufferString& err,
	const Progress& prog )
{
    report.setEmpty();
    if ( !prepare(err) ) return false;
    if ( nx<=0 || nz<=0 || nt<=0 || !vp || !rho )
    {
	setErr( err, QStringLiteral("网格尺寸或模型数组无效。") );
	return false;
    }
    if ( elastic && (!vs || !seisvx || !seisvz) )
    {
	setErr( err, QStringLiteral("弹性波模式缺少 Vs 模型或双分量输出。") );
	return false;
    }
    if ( !elastic && !seis )
    {
	setErr( err, QStringLiteral("声波模式缺少炮记录输出。") );
	return false;
    }
    if ( rx1<rx0 || rxstep<1 )
    {
	setErr( err, QStringLiteral("接收器范围无效。") );
	return false;
    }
    if ( sxs.size()!=szs.size() )
    {
	setErr( err, QStringLiteral("震源 sx/sz 数量不一致。") );
	return false;
    }

    QStringList sxparts, szparts;
    if ( sxs.empty() )
    {
	sxparts << QString::number( nx/2 + 1 );
	szparts << QString::number( 11 );
    }
    else
    {
	for ( size_t i=0; i<sxs.size(); i++ )
	{
	    // Fomo.jl 使用 Julia 1 基索引；调用方传入的 sx/sz 已是 1 基。
	    sxparts << QString::number( std::clamp(sxs[i],1,nx) );
	    szparts << QString::number( std::clamp(szs[i],1,nz) );
	}
    }

    const int nrec = (rx1-rx0)/rxstep + 1;
    const QString dir = makeWorkDir();
    workdir_ = dir.toLocal8Bit().constData();
    const QString vpf = dir + QStringLiteral("/vp.f32");
    const QString vsf = dir + QStringLiteral("/vs.f32");
    const QString rhof = dir + QStringLiteral("/rho.f32");
    const QString pf = dir + QStringLiteral("/params.txt");
    const QString outf = dir + QStringLiteral("/seis.f32");
    const QString outvxf = dir + QStringLiteral("/seis_vx.f32");
    const QString outvzf = dir + QStringLiteral("/seis_vz.f32");
    const QString repf = dir + QStringLiteral("/report.txt");

    QString why;
    if ( !writeF32(vpf,vp,(size_t)nx*nz,why) ||
	 !writeF32(rhof,rho,(size_t)nx*nz,why) ||
	 (elastic && !writeF32(vsf,vs,(size_t)nx*nz,why)) )
    {
	setErr( err, QStringLiteral("写入速度/密度临时文件失败：%1").arg(why) );
	return false;
    }

    const QString params = QStringLiteral(
	"mode=%1\nnx=%2\nnz=%3\ndh=%4\ndt=%5\nnt=%6\nf0=%7\n"
	"nbc=%8\nfd_order=%9\nboundary=%10\nfree_surface=%11\n"
	"sx=[%12]\nsz=[%13]\nnsrc=%14\nrx0=%15\nrx1=%16\nrxstep=%17\nrz=%18\n" )
	.arg(elastic ? QStringLiteral("elastic") : QStringLiteral("acoustic"))
	.arg(nx).arg(nz)
	.arg(dh,0,'g',8).arg(dt,0,'g',10)
	.arg(nt).arg(f0,0,'g',8)
	.arg(nbc).arg(fdorder)
	.arg(QString::fromLatin1(boundary ? boundary : "habc"))
	.arg(freesurface ? 1 : 0)
	.arg(sxparts.join(QStringLiteral(",")))
	.arg(szparts.join(QStringLiteral(",")))
	.arg(sxparts.size())
	.arg(rx0).arg(rx1).arg(rxstep).arg(rz);
    const QByteArray paramsbytes = params.toLocal8Bit();
    QFile pfile( pf );
    if ( !pfile.open(QIODevice::WriteOnly) ||
	 pfile.write(paramsbytes)!=paramsbytes.size() )
    {
	setErr( err, QStringLiteral("写入正演参数文件失败。") );
	return false;
    }
    pfile.close();

    const QString script = QString::fromLocal8Bit( scriptdir_.buf() ) +
			   QStringLiteral("/geodevkit_fwd.jl");
    const QByteArray a1 = script.toLocal8Bit();
    const QByteArray a2 = dir.toLocal8Bit();
    const char* args[] = { "--startup-file=no", a1.constData(),
			   a2.constData() };
    BufferString log;
    // Julia 首次 using CUDA/Fomo 可能需要预编译；留 20 分钟。
    const bool ok = exec( args,3,log,1200000,prog );
    if ( !ok )
    {
	QFile ef( dir + QStringLiteral("/error.txt") );
	QString detail;
	if ( ef.open(QIODevice::ReadOnly) )
	    detail = QString::fromLocal8Bit( ef.readAll() );
	if ( detail.isEmpty() ) detail = QString::fromLocal8Bit( log.buf() );
	setErr( err, QStringLiteral("Fomo 正演失败：%1").arg(detail) );
	return false;
    }

    if ( elastic )
    {
	if ( !readF32(outvxf,*seisvx,(size_t)nrec*nt,why) ||
	     !readF32(outvzf,*seisvz,(size_t)nrec*nt,why) )
	{
	    setErr( err, QStringLiteral("Fomo 弹性波双分量记录无效：%1").arg(why) );
	    return false;
	}
    }
    else if ( !readF32(outf,*seis,(size_t)nrec*nt,why) )
    {
	setErr( err, QStringLiteral("Fomo 炮记录无效：%1").arg(why) );
	return false;
    }

    QFile rf( repf );
    if ( rf.open(QIODevice::ReadOnly) )
	report = rf.readAll().constData();

    return true;
}


bool GeoDevJuliaBridge::forward3D( const float* vp,const float* rho,
	int nx,int ny,int nz,float dh,float dt,int nt,float f0,
	int nbc,int fdorder,
	const std::vector<int>& sxs,const std::vector<int>& sys,
	const std::vector<int>& szs,
	const std::vector<int>& rxs,const std::vector<int>& rys,
	const std::vector<int>& rzs,
	std::vector<float>& seisvx,std::vector<float>& seisvy,
	std::vector<float>& seisvz,
	BufferString& report,BufferString& err,const Progress& prog )
{
    seisvx.clear(); seisvy.clear(); seisvz.clear();
    return run3D( false,vp,nullptr,rho,nx,ny,nz,dh,dt,nt,f0,nbc,fdorder,
		  sxs,sys,szs,rxs,rys,rzs,seisvx,seisvy,seisvz,
		  report,err,prog );
}


bool GeoDevJuliaBridge::forwardElastic3D( const float* vp,const float* vs,
	const float* rho,int nx,int ny,int nz,float dh,float dt,int nt,
	float f0,int nbc,int fdorder,
	const std::vector<int>& sxs,const std::vector<int>& sys,
	const std::vector<int>& szs,
	const std::vector<int>& rxs,const std::vector<int>& rys,
	const std::vector<int>& rzs,
	std::vector<float>& seisvx,std::vector<float>& seisvy,
	std::vector<float>& seisvz,
	BufferString& report,BufferString& err,const Progress& prog )
{
    seisvx.clear(); seisvy.clear(); seisvz.clear();
    return run3D( true,vp,vs,rho,nx,ny,nz,dh,dt,nt,f0,nbc,fdorder,
		  sxs,sys,szs,rxs,rys,rzs,seisvx,seisvy,seisvz,
		  report,err,prog );
}


bool GeoDevJuliaBridge::run3D( bool elastic,const float* vp,const float* vs,
	const float* rho,int nx,int ny,int nz,float dh,float dt,int nt,
	float f0,int nbc,int fdorder,
	const std::vector<int>& sxs,const std::vector<int>& sys,
	const std::vector<int>& szs,
	const std::vector<int>& rxs,const std::vector<int>& rys,
	const std::vector<int>& rzs,
	std::vector<float>& seisvx,std::vector<float>& seisvy,
	std::vector<float>& seisvz,BufferString& report,BufferString& err,
	const Progress& prog )
{
    report.setEmpty();
    if ( !prepare(err) ) return false;
    if ( nx<=0 || ny<=0 || nz<=0 || nt<=0 || !vp || !rho )
    {
	setErr( err, QStringLiteral("三维网格尺寸或模型数组无效。") );
	return false;
    }
    if ( elastic && !vs )
    {
	setErr( err, QStringLiteral("弹性波模式缺少 Vs 模型。") );
	return false;
    }
    if ( sxs.size()!=sys.size() || sxs.size()!=szs.size() )
    {
	setErr( err, QStringLiteral("震源 sx/sy/sz 数量不一致。") );
	return false;
    }
    if ( rxs.empty() || rxs.size()!=rys.size() || rxs.size()!=rzs.size() )
    {
	setErr( err, QStringLiteral("接收器 rx/ry/rz 不能为空且数量需一致。") );
	return false;
    }

    QStringList sxparts, syparts, szparts, rxparts, ryparts, rzparts;
    if ( sxs.empty() )
    {
	sxparts << QString::number( nx/2 + 1 );
	syparts << QString::number( ny/2 + 1 );
	szparts << QString::number( 3 );
    }
    else
    {
	for ( size_t i=0; i<sxs.size(); i++ )
	{
	    sxparts << QString::number( std::clamp(sxs[i],1,nx) );
	    syparts << QString::number( std::clamp(sys[i],1,ny) );
	    szparts << QString::number( std::clamp(szs[i],1,nz) );
	}
    }
    for ( size_t i=0; i<rxs.size(); i++ )
    {
	rxparts << QString::number( std::clamp(rxs[i],1,nx) );
	ryparts << QString::number( std::clamp(rys[i],1,ny) );
	rzparts << QString::number( std::clamp(rzs[i],1,nz) );
    }

    const int nrec = (int)rxs.size();
    const size_t total = (size_t)nx*ny*nz;
    const QString dir = makeWorkDir();
    workdir_ = dir.toLocal8Bit().constData();
    const QString vpf = dir + QStringLiteral("/vp.f32");
    const QString vsf = dir + QStringLiteral("/vs.f32");
    const QString rhof = dir + QStringLiteral("/rho.f32");
    const QString pf = dir + QStringLiteral("/params.txt");
    const QString repf = dir + QStringLiteral("/report.txt");

    QString why;
    if ( !writeF32(vpf,vp,total,why) ||
	 !writeF32(rhof,rho,total,why) ||
	 (elastic && !writeF32(vsf,vs,total,why)) )
    {
	setErr( err, QStringLiteral("写入三维速度/密度临时文件失败：%1").arg(why) );
	return false;
    }

    const QString params = QStringLiteral(
	"dim=3\nmode=%1\nnx=%2\nny=%3\nnz=%4\n"
	"dh=%5\ndt=%6\nnt=%7\nf0=%8\nnbc=%9\nfd_order=%10\n"
	"sx=[%11]\nsy=[%12]\nsz=[%13]\nnsrc=%14\n"
	"rx=[%15]\nry=[%16]\nrz=[%17]\n" )
	.arg(elastic ? QStringLiteral("elastic") : QStringLiteral("acoustic"))
	.arg(nx).arg(ny).arg(nz)
	.arg(dh,0,'g',8).arg(dt,0,'g',10)
	.arg(nt).arg(f0,0,'g',8)
	.arg(std::max(1,nbc)).arg(fdorder)
	.arg(sxparts.join(QStringLiteral(",")))
	.arg(syparts.join(QStringLiteral(",")))
	.arg(szparts.join(QStringLiteral(",")))
	.arg(sxparts.size())
	.arg(rxparts.join(QStringLiteral(",")))
	.arg(ryparts.join(QStringLiteral(",")))
	.arg(rzparts.join(QStringLiteral(",")));
    const QByteArray paramsbytes = params.toLocal8Bit();
    QFile pfile( pf );
    if ( !pfile.open(QIODevice::WriteOnly) ||
	 pfile.write(paramsbytes)!=paramsbytes.size() )
    {
	setErr( err, QStringLiteral("写入三维正演参数文件失败。") );
	return false;
    }
    pfile.close();

    const QString script = QString::fromLocal8Bit( scriptdir_.buf() ) +
			   QStringLiteral("/geodevkit_fwd.jl");
    const QByteArray a1 = script.toLocal8Bit();
    const QByteArray a2 = dir.toLocal8Bit();
    const char* args[] = { "--startup-file=no", a1.constData(),
			   a2.constData() };
    BufferString log;
    const bool ok = exec( args,3,log,1800000,prog );
    if ( !ok )
    {
	QFile ef( dir + QStringLiteral("/error.txt") );
	QString detail;
	if ( ef.open(QIODevice::ReadOnly) )
	    detail = QString::fromLocal8Bit( ef.readAll() );
	if ( detail.isEmpty() ) detail = QString::fromLocal8Bit( log.buf() );
	setErr( err, QStringLiteral("Fomo 3D 正演失败：%1").arg(detail) );
	return false;
    }

    const size_t expect = (size_t)nrec*(size_t)nt;
    if ( !readF32(dir + QStringLiteral("/seis_vx.f32"),seisvx,expect,why) ||
	 !readF32(dir + QStringLiteral("/seis_vy.f32"),seisvy,expect,why) ||
	 !readF32(dir + QStringLiteral("/seis_vz.f32"),seisvz,expect,why) )
    {
	setErr( err, QStringLiteral("Fomo 3D 三分量记录无效：%1").arg(why) );
	return false;
    }

    QFile rf( repf );
    if ( rf.open(QIODevice::ReadOnly) )
	report = rf.readAll().constData();
    return true;
}
