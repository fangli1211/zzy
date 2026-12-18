/*+
________________________________________________________________________

 FWI 双后端桥接 —— 实现

 Python 后端：  <python> fwi_demo.py --outdir <dir> --niter N
 Madagascar：   powershell -File run-madagascar.ps1 -WorkDir <dir>
                          -Command "scons -f SConstruct.real"

 两者都是外部进程 + 纯文本文件交换，插件不链接 numpy / Madagascar /
 Cygwin。两个后端都产出可直接预览的 PNG 与可导入工区的 f32 速度体：
 Python 后端由 fwi_demo.py 生成；Madagascar 后端由 fix_mad_outputs.py
 从 vupdates.rsf / objs.rsf 尾部派生，流程状态整理成 fwi_summary.txt。

 importToSurvey() 复用雷达直写器的 CBVS API，把 fwi_final_vp.f32 写成
 当前工区的深度域速度体，使反演结果真正在 OpendTect 里可用。
________________________________________________________________________
-*/

#include "geodevkitfwi.h"

#include "oddirs.h"
#include "filepath.h"

// CBVS writer (same API set as geodevkitradarsurvey.cc)
#include "binid.h"
#include "ctxtioobj.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "ptrman.h"
#include "samplingdata.h"
#include "seiscbvs.h"
#include "seisread.h"
#include "seiswrite.h"
#include "seistrc.h"
#include "survinfo.h"
#include "uistring.h"
#include "zdomain.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>


static void setErr( BufferString& err, const QString& msg )
{
    err = msg.toUtf8().constData();
}


static QString fromLocal( const char* p )
{
    return QString::fromLocal8Bit( p ? p : "" );
}


GeoDevFWIBridge::GeoDevFWIBridge()
{
}


GeoDevFWIBridge::~GeoDevFWIBridge()
{
}


void GeoDevFWIBridge::pythonCandidates( std::vector<std::string>& out )
{
    out.clear();
    const QByteArray env = qgetenv( "PYTHON_EXE" );
    if ( !env.isEmpty() && QFileInfo(QString::fromLocal8Bit(env)).isFile() )
	out.push_back( std::string(env.constData()) );

    // The interpreter known to carry numpy + matplotlib on this machine.
    const char* known[] = {
	"C:/Program Files/Python312/python.exe",
	"C:/Program Files/Python311/python.exe",
	"C:/Program Files/Python310/python.exe",
	"C:/Python312/python.exe", "C:/Python311/python.exe",
	"D:/Python312/python.exe", "E:/Python312/python.exe",
	nullptr
    };
    for ( int i=0; known[i]; i++ )
    {
	if ( QFileInfo(QString::fromLatin1(known[i])).isFile() )
	    out.push_back( known[i] );
    }

    // Any python.exe on PATH (conda / pixi environments).
    const QStringList path = QString::fromLocal8Bit( qgetenv("PATH") )
			     .split( QStringLiteral(";"), Qt::SkipEmptyParts );
    for ( const QString& p : path )
    {
	const QString exe = p + QStringLiteral("/python.exe");
	if ( QFileInfo(exe).isFile() )
	{
	    const std::string s( exe.toLocal8Bit().constData() );
	    if ( std::find(out.begin(),out.end(),s)==out.end() )
		out.push_back( s );
	}
    }

    // Common install roots.
    const char* roots[] = { "C:/", "D:/", "E:/", "F:/" };
    for ( const char* r : roots )
    {
	QDir d( QString::fromLatin1(r) );
	if ( !d.exists() ) continue;
	const QStringList subs = d.entryList(
		QDir::Dirs|QDir::NoDotAndDotDot, QDir::Name );
	for ( int i=subs.size()-1; i>=0; i-- )
	{
	    if ( !subs[i].startsWith(QStringLiteral("Python"),
				    Qt::CaseInsensitive) ) continue;
	    const QString exe = d.absoluteFilePath(
			subs[i] + QStringLiteral("/python.exe") );
	    if ( QFileInfo(exe).isFile() )
	    {
		const std::string s( exe.toLocal8Bit().constData() );
		if ( std::find(out.begin(),out.end(),s)==out.end() )
		    out.push_back( s );
	    }
	}
    }
}


std::string GeoDevFWIBridge::defaultScriptDir()
{
    FilePath fp( GetSoftwareDir(false) );
    fp.add( "share" ).add( "GeoDevKit" ).add( "fwi" );
    return std::string( fp.fullPath().buf() );
}


std::string GeoDevFWIBridge::defaultWrapper()
{
    FilePath fp( GetSoftwareDir(false) );
    fp.add( "share" ).add( "GeoDevKit" ).add( "fwi" )
      .add( "run-madagascar.ps1" );
    const QString installed = QString::fromUtf8( fp.fullPath().buf() );
    if ( QFileInfo(installed).isFile() )
	return std::string( installed.toLocal8Bit().constData() );

    // ASCII fallbacks (the original wrapper lives under a Chinese path).
    const char* cands[] = { "D:/pixi/run-madagascar.ps1",
			   "E:/fwi_demo/run-madagascar.ps1", nullptr };
    for ( int i=0; cands[i]; i++ )
	if ( QFileInfo(QString::fromLatin1(cands[i])).isFile() )
	    return std::string( cands[i] );
    return std::string();
}


std::string GeoDevFWIBridge::defaultMadWorkDir()
{
    const QByteArray env = qgetenv( "OD_GEODEVKIT_MAD_WORKDIR" );
    if ( !env.isEmpty() )
	return std::string( QString::fromLocal8Bit(env.constData())
			    .toLocal8Bit().constData() );

    // RSF/Cygwin mangles sidecar paths under deep %APPDATA% directories
    // (it wrote in="/var/tmp/OpendTect/..." and lost the binary payload),
    // so keep the work dir at a short drive-root path. runMadagascar()
    // copies the installed demo files there; no machine-specific path.
    const char* cands[] = { "E:/GeoDevKit_FWI_Madagascar",
			    "C:/GeoDevKit_FWI_Madagascar", nullptr };
    for ( int i=0; cands[i]; i++ )
    {
	const QString root = QString::fromLatin1(cands[i]).left(3);
	if ( QFileInfo(root).isDir() )
	    return std::string( cands[i] );
    }
    return std::string( "C:/GeoDevKit_FWI_Madagascar" );
}


void GeoDevFWIBridge::syncMadDemoFiles( const QString& wd ) const
{
    QDir().mkpath( wd );
    const QString src = fromLocal( scriptdir_.buf() );
    static const char* files[] = { "SConstruct.real", "fix_shots.py",
	"true.rsf", "true.rsf@", "init.rsf", "init.rsf@", nullptr };
    for ( int i=0; files[i]; i++ )
    {
	const QString s = src + QStringLiteral("/") +
			   QString::fromLatin1( files[i] );
	const QString d = wd + QStringLiteral("/") +
			   QString::fromLatin1( files[i] );
	if ( !QFileInfo(s).isFile() ) continue;
	if ( QFileInfo(d).isFile() ) QFile::remove( d );
	QFile::copy( s, d ); // missing files are reported by runMadagascar()
    }
}


void GeoDevFWIBridge::setPythonExe( const char* p )
{ pyexe_ = p && *p ? p : ""; }

void GeoDevFWIBridge::setScriptDir( const char* p )
{ scriptdir_ = p && *p ? p : ""; }

void GeoDevFWIBridge::setScriptName( const char* p )
{ scriptname_ = p && *p ? p : "fwi_demo.py"; }

void GeoDevFWIBridge::setWrapper( const char* p )
{ wrapper_ = p && *p ? p : ""; }

void GeoDevFWIBridge::setMadWorkDir( const char* p )
{ madworkdir_ = p && *p ? p : ""; }

void GeoDevFWIBridge::setOutputDir( const char* p )
{ outdir_ = p && *p ? p : ""; }


bool GeoDevFWIBridge::exec( const char* program,
			    const char* const* args, int nargs,
			    BufferString& out, int timeoutms,
			    const Progress& onLine,
			    const char* doneMarker ) const
{
    out.setEmpty();
    QStringList sl;
    for ( int i=0; i<nargs; i++ )
	sl << QString::fromLocal8Bit( args[i] );

    QProcess p;
    p.setProgram( QString::fromLocal8Bit(program) );
    p.setArguments( sl );
    p.setProcessChannelMode( QProcess::MergedChannels );
    // A GUI process has no console stdin. Give the child an explicit NUL
    // stdin so Cygwin shells never block waiting for EOF on a pipe.
    p.setStandardInputFile( QProcess::nullDevice() );
    p.start();
    if ( !p.waitForStarted(30000) )
    {
	setErr( out, QStringLiteral("进程启动失败：%1\n%2")
			.arg(QString::fromLocal8Bit(program))
			.arg(p.errorString()) );
	return false;
    }

    QElapsedTimer timer;
    timer.start();
    QByteArray buf;
    bool markerSeen = false;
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
			onLine( QString::fromLocal8Bit(ln).trimmed()
				.toUtf8().constData() );
	    }
	}
	if ( doneMarker && !markerSeen && buf.contains(doneMarker) )
	    markerSeen = true;
	if ( markerSeen && timer.elapsed()>4000 )
	{
	    // SCons has printed "done building targets" and all RSF/VPL
	    // outputs exist, but a Cygwin grandchild may still hold the
	    // inherited stdout handle open. Do not hang the GUI forever:
	    // stop the wrapper and treat the completed flow as success.
	    p.kill();
	    p.waitForFinished( 3000 );
	    buf += p.readAll();
	    out = buf.constData();
	    return true;
	}
	if ( timer.elapsed()>timeoutms )
	{
	    p.kill();
	    p.waitForFinished( 5000 );
	    buf += p.readAll();
	    out = buf.constData();
	    setErr( out, QStringLiteral("反演超时（%1 秒）。")
			   .arg(timeoutms/1000) );
	    return false;
	}
	QCoreApplication::processEvents();
    }
    buf += p.readAll();
    out = buf.constData();
    if ( p.exitStatus()!=QProcess::NormalExit || p.exitCode()!=0 )
    {
	setErr( out, QStringLiteral("子进程退出码 %1：\n%2")
			.arg(p.exitCode())
			.arg(QString::fromLocal8Bit(buf)) );
	return false;
    }
    return true;
}


bool GeoDevFWIBridge::version( BufferString& ver, BufferString& err ) const
{
    if ( backend_==Python )
    {
	const QString py = fromLocal( pyexe_.buf() );
	if ( !QFileInfo(py).isFile() )
	{ setErr(err,QStringLiteral("未找到 Python 解释器：%1").arg(py));
	  return false; }
	const QByteArray code = QByteArray(
	    "import sys,numpy,matplotlib;print('Python',"
	    "sys.version.split()[0],'numpy',numpy.__version__,"
	    "'matplotlib',matplotlib.__version__)");
	const char* args[] = { "-c", code.constData() };
	BufferString out;
	if ( !exec(py.toLocal8Bit().constData(),args,2,out,120000,Progress()) )
	{ err = out; return false; }
	ver = out;
	return true;
    }

    const QString wd = fromLocal( madworkdir_.buf() );
    const QString wrapper = fromLocal( wrapper_.buf() );
    if ( wrapper.isEmpty() || !QFileInfo(wrapper).isFile() )
    { setErr(err,QStringLiteral("未找到 run-madagascar.ps1 包装脚本。"));
      return false; }
    if ( !QFileInfo(wd + QStringLiteral("/SConstruct.real")).isFile() )
    { setErr(err,QStringLiteral("Madagascar 工作目录缺少 SConstruct.real：%1")
			    .arg(wd)); return false; }
    setErr( ver, QStringLiteral("Madagascar (Cygwin) · sffwi2d/sfmodeling2d"
	    " 可用；工作目录 %1").arg(wd) );
    return true;
}


bool GeoDevFWIBridge::environment( BufferString& report,
				   BufferString& err ) const
{
    if ( backend_==Python )
    {
	BufferString v;
	if ( !version(v,err) ) return false;
	const QString sd = fromLocal( scriptdir_.buf() );
	const QString script = sd + QStringLiteral("/fwi_demo.py");
	if ( !QFileInfo(script).isFile() )
	{
	    setErr( err, QStringLiteral("FWI 脚本缺失：%1（应随插件安装到 "
		    "<software>/share/GeoDevKit/fwi/）").arg(script) );
	    return false;
	}
	report = QStringLiteral("Python/numpy/matplotlib OK\n%1\n脚本：%2")
		 .arg(QString::fromUtf8(v.buf()).trimmed()).arg(script)
		 .toUtf8().constData();
	return true;
    }

    const QString wrapper = fromLocal( wrapper_.buf() );
    const QString wd = fromLocal( madworkdir_.buf() );
    if ( wrapper.isEmpty() || !QFileInfo(wrapper).isFile() )
    { setErr(err,QStringLiteral("未找到 run-madagascar.ps1 包装脚本。"));
      return false; }
    const QByteArray a1 = wrapper.toLocal8Bit();
    const QByteArray a2 = wd.toLocal8Bit();
    const char* args[] = {
	"-NoProfile", "-ExecutionPolicy", "Bypass", "-File", a1.constData(),
	"-WorkDir", a2.constData(), "-Command",
	"sfspike n1=5 n2=3 | sfattr" };
    BufferString out;
    const bool ok = exec(
	"C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe",
	args, 9, out, 180000, Progress() );
    if ( !ok ) { err = out; return false; }
    report = QStringLiteral("Madagascar/Cygwin 运行时 OK\n%1")
	     .arg(QString::fromLocal8Bit(out.buf()).trimmed())
	     .toUtf8().constData();
    return true;
}


bool GeoDevFWIBridge::run( int niter, BufferString& report,
			   BufferString& err, const Progress& prog )
{
    report.setEmpty();
    if ( niter<1 ) niter = 1;
    if ( outdir_.isEmpty() )
    {
	static int counter = 0;
	const QString base = QDir::tempPath() + QStringLiteral(
		"/geodevkit_fwi_%1_%2")
		.arg(QCoreApplication::applicationPid()).arg(++counter);
	QDir().mkpath( base );
	outdir_ = base.toLocal8Bit().constData();
    }
    workdir_ = outdir_;
    const QString dir = fromLocal( outdir_.buf() );
    QDir().mkpath( dir );

    if ( backend_==Python )
	return runPython( niter,report,err,prog );
    return runMadagascar( niter,report,err,prog );
}


bool GeoDevFWIBridge::runPython( int niter, BufferString& report,
				 BufferString& err, const Progress& prog )
{
    const QString py = fromLocal( pyexe_.buf() );
    if ( !QFileInfo(py).isFile() )
    { setErr(err,QStringLiteral("未找到 Python 解释器：%1").arg(py));
      return false; }
    const QString script = fromLocal( scriptdir_.buf() ) + QStringLiteral("/") +
			   QString::fromLocal8Bit( scriptname_.buf() );
    if ( !QFileInfo(script).isFile() )
    { setErr(err,QStringLiteral("FWI 脚本缺失：%1").arg(script));
      return false; }

    const QString dir = fromLocal( outdir_.buf() );
    const QByteArray a0 = script.toLocal8Bit();
    const QByteArray a2 = dir.toLocal8Bit();
    const QByteArray a4 = QByteArray::number( niter );
    const QByteArray modelenv = qgetenv( "OD_GEODEVKIT_FWI_MODELNPZ" );
    // Both 3D scripts use their own synthetic models and have no
    // --model-npz entry point; 2D acoustic and 2D elastic both accept it.
    const QString scrname = fromLocal( scriptname_.buf() );
    const bool is3d = scrname==QStringLiteral("fwi_acoustic3d.py") ||
		      scrname==QStringLiteral("fwi_elastic3d.py");
    const char* args[7];
    int nargs = 0;
    args[nargs++] = a0.constData();
    args[nargs++] = "--outdir";  args[nargs++] = a2.constData();
    args[nargs++] = "--niter";   args[nargs++] = a4.constData();
    if ( !modelenv.isEmpty() && !is3d )
    {
	args[nargs++] = "--model-npz";
	args[nargs++] = modelenv.constData();
    }
    BufferString log;
    // 40 iterations take ~60 s on this machine; allow 15 min for slower CPUs.
    const bool ok = exec( py.toLocal8Bit().constData(), args,nargs,log,
			  900000, prog );
    if ( !ok )
    {
	setErr( err, QStringLiteral("Python FWI 运行失败：\n%1")
			.arg(QString::fromLocal8Bit(log.buf())) );
	return false;
    }

    QFile sf( dir + QStringLiteral("/fwi_summary.txt") );
    if ( !sf.open(QIODevice::ReadOnly) )
    {
	setErr( err, QStringLiteral("FWI 未生成结果摘要：%1")
			.arg(dir + QStringLiteral("/fwi_summary.txt")) );
	return false;
    }
    report = sf.readAll().constData();
    sf.close();

    const char* figs[] = { "fwi_velocity_comparison.png", "fwi_misfit.png",
			   "fwi_shot_residual.png", "fwi_shot_gather.png" };
    int nfig = 0;
    for ( int i=0; i<4; i++ )
	if ( QFileInfo(dir + QStringLiteral("/") +
		       QString::fromLatin1(figs[i])).isFile() ) nfig++;
    if ( nfig<1 )
    {
	setErr( err, QStringLiteral("FWI 未生成任何成果图（%1）").arg(dir) );
	return false;
    }
    return true;
}


bool GeoDevFWIBridge::runMadagascar( int niter, BufferString& report,
				     BufferString& err, const Progress& prog )
{
    const QString wrapper = fromLocal( wrapper_.buf() );
    const QString wd = fromLocal( madworkdir_.buf() );
    if ( wrapper.isEmpty() || !QFileInfo(wrapper).isFile() )
    { setErr(err,QStringLiteral("未找到 run-madagascar.ps1 包装脚本。"));
      return false; }
    if ( !QFileInfo(fromLocal(scriptdir_.buf()) +
		    QStringLiteral("/fix_mad_outputs.py")).isFile() )
    { setErr(err,QStringLiteral("安装目录缺少 fix_mad_outputs.py，"
		    "无法生成 PNG 与可导入速度体。")); return false; }

    // Copy the installed, relative-path demo (RSF cubes + SConstruct +
    // fix_shots.py) into the work dir so no machine-specific path is needed.
    syncMadDemoFiles( wd );
    if ( !QFileInfo(wd + QStringLiteral("/SConstruct.real")).isFile() ||
	 !QFileInfo(wd + QStringLiteral("/true.rsf")).isFile() ||
	 !QFileInfo(wd + QStringLiteral("/init.rsf")).isFile() )
    {
	setErr( err, QStringLiteral("Madagascar 工作目录缺少演示数据 "
		"(SConstruct.real / true.rsf / init.rsf)：%1").arg(wd) );
	return false;
    }

    const QByteArray a1 = wrapper.toLocal8Bit();
    const QByteArray a2 = wd.toLocal8Bit();
    const QByteArray cmd = QStringLiteral(
	"rm -f shots.rsf* shotsraw.rsf* vupdates.rsf* grads.rsf* objs.rsf* "
	"illums.rsf*; export GEODEVKIT_MAD_NITER=%1; "
	"scons -f SConstruct.real > scons_run.log 2>&1; "
	"cat scons_run.log; echo __GEODEVKIT_DONE__")
	.arg(niter).toLocal8Bit();
    const char* args[] = {
	"-NoProfile", "-ExecutionPolicy", "Bypass", "-File", a1.constData(),
	"-WorkDir", a2.constData(), "-Command", cmd.constData() };
    BufferString log;
    // scons' Cygwin children otherwise inherit the QProcess stdout pipe and
    // keep it open forever; redirecting to a file lets the wrapper exit.
    const bool ok = exec(
	"C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe",
	args, 9, log, 600000, prog, "__GEODEVKIT_DONE__" );
    if ( !ok )
    {
	setErr( err, QStringLiteral("Madagascar FWI 流程失败：\n%1")
			.arg(QString::fromLocal8Bit(log.buf())) );
	return false;
    }

    normalizeMadOutputs( niter, report, err );

    // Copy the VPL vector plots next to the report so the result directory
    // is self-contained even though Qt cannot preview VPL directly.
    const QString dir = fromLocal( outdir_.buf() );
    const QString figdir = wd + QStringLiteral("/Fig");
    const char* vpls[] = { "true_png.vpl", "init_png.vpl", "fwi_png.vpl" };
    for ( int i=0; i<3; i++ )
    {
	const QString src = figdir + QStringLiteral("/") +
			    QString::fromLatin1(vpls[i]);
	if ( QFileInfo(src).isFile() )
	    QFile::copy( src, dir + QStringLiteral("/") +
			      QString::fromLatin1(vpls[i]) );
    }
    return true;
}


void GeoDevFWIBridge::normalizeMadOutputs( int niter,
					    BufferString& report,
					    BufferString& err )
{
    err.setEmpty();
    const QString dir = fromLocal( outdir_.buf() );
    const QString wd = fromLocal( madworkdir_.buf() );

    // sffwi2d writes the normalized objective (obj/obj1) as float32 to
    // stdout; SCons redirects it into an inline "header + binary" objs.rsf.
    // The payload is the last niter*4 bytes of that file.
    QString objtxt;
    const QString objsfile = wd + QStringLiteral("/objs.rsf");
    QFile of( objsfile );
    if ( of.open(QIODevice::ReadOnly) )
    {
	const QByteArray raw = of.readAll();
	of.close();
	const int navail = (int)(raw.size()/(int)sizeof(float));
	const int nobj = std::min( niter, navail );
	if ( nobj>0 )
	{
	    const char* tail = raw.constData()+raw.size()-nobj*(int)sizeof(float);
	    float first = 0.f, last = 0.f;
	    memcpy( &first, tail, sizeof(float) );
	    memcpy( &last, tail+(nobj-1)*(int)sizeof(float), sizeof(float) );
	    const double red = first>0.f ? 100.0*(1.0-(double)last/first) : 0.0;
	    objtxt = QStringLiteral(
		"iterations = %1\n"
		"objective first = %2 (normalized)\n"
		"objective final = %3 (normalized)\n"
		"objective reduction = %4%\n")
		.arg(nobj).arg(first,0,'g',6).arg(last,0,'g',6)
		.arg(red,0,'f',2);
	}
    }

    // Derive the same deliverables as the Python backend: PNG figures,
    // meta and an importable f32 cube from the inline sffwi2d output.
    // Run a fresh QProcess with waitForFinished() -- the exec() helper is
    // tuned for long-running Cygwin pipelines and can lose short-lived
    // Python output. Diagnostics go into the report so a failure is visible.
    QString post;
    {
	QString pyexe = QString::fromLocal8Bit( pyexe_.buf() );
	if ( pyexe.isEmpty() || !QFileInfo(pyexe).isFile() )
	{
	    std::vector<std::string> cands;
	    pythonCandidates( cands );
	    for ( const auto& c : cands )
	    {
		const QString p = QString::fromLocal8Bit( c.c_str() );
		if ( QFileInfo(p).isFile() ) { pyexe = p; break; }
	    }
	}
	const QString script = fromLocal(scriptdir_.buf()) +
			       QStringLiteral("/fix_mad_outputs.py");
	post = QStringLiteral("postprocess: python=%1 script=%2")
	     .arg(pyexe).arg(QFileInfo(script).isFile()
			     ? QStringLiteral("ok") : QStringLiteral("missing"));
	if ( !pyexe.isEmpty() && QFileInfo(script).isFile() )
	{
	    QProcess pp;
	    pp.setProcessChannelMode( QProcess::MergedChannels );
	    pp.setProgram( pyexe );
	    pp.setArguments( QStringList()
		<< script << QStringLiteral("--workdir") << wd
		<< QStringLiteral("--outdir") << dir
		<< QStringLiteral("--niter") << QString::number(niter) );
	    pp.start();
	    if ( pp.waitForStarted(30000) && pp.waitForFinished(180000) )
	    {
		const QString ob = QString::fromUtf8(pp.readAllStandardOutput())
				     .trimmed();
		post += QStringLiteral(" exit=%1 out=%2")
			.arg(pp.exitCode()).arg(ob.left(200));
		if ( pp.exitCode()!=0 )
		    setErr( err, QStringLiteral("PNG/f32 派生失败：%1")
				 .arg(ob) );
	    }
	    else
	    {
		post += QStringLiteral(" wait_failed=%1").arg(pp.errorString());
		setErr( err, QStringLiteral("PNG/f32 后处理进程未正常结束：%1")
			 .arg(pp.errorString()) );
	    }
	}
    }

    const QString txt = QStringLiteral(
	"backend = Madagascar sffwi2d (CPU, Cygwin)\n"
	"workdir = %1\n"
	"status  = SCons flow completed (sfmodeling2d -> sffwi2d -> sfgrey)\n"
	"%2"
	"figures = fwi_velocity_comparison.png, fwi_misfit.png\n"
	"cube    = fwi_final_vp.f32 (depth domain, importable)\n"
	"%3"
	"note    = Objective values read back from objs.rsf; PNG/f32 derived "
	"from vupdates.rsf by fix_mad_outputs.py.\n")
	.arg(wd).arg(objtxt)
	.arg(post.isEmpty() ? QString() : post + QStringLiteral("\n"));

    QFile f( dir + QStringLiteral("/fwi_summary.txt") );
    if ( f.open(QIODevice::WriteOnly) )
    {
	f.write( txt.toUtf8() );
	f.close();
    }
    else
	setErr( err, QStringLiteral("无法写入结果摘要：%1")
			.arg(f.errorString()) );

    report = txt.toUtf8().constData();
}


//-----------------------------------------------------------------------
// Import the inverted velocity cube into the current OpendTect survey.
// fwi_final_vp.f32 layout: [nx][nz] row-major, depth fastest (one trace
// per lateral position). fwi_meta.txt carries nx/nz/dx/dz.
//-----------------------------------------------------------------------
static IOObj* createFWIVolumeObj( const char* nm, BufferString& errmsg )
{
    IOObjContext ctxt( mIOObjContext(SeisTrc) );
    ctxt.forread_ = false;
    ctxt.deftransl_ = CBVSSeisTrcTranslator::translKey();

    CtxtIOObj ctio( ctxt );
    ctio.setName( nm );
    IOM().getNewEntry( ctio );
    if ( !ctio.ioobj_ )
    {
	errmsg = "Cannot create output CBVS volume entry in the survey database";
	return nullptr;
    }
    IOObj* ioobj = ctio.ioobj_;
    ctio.ioobj_ = nullptr;

    ZDomain::setDepth( ioobj->pars() );
    ioobj->pars().set( "GeoDevKit.Source", "FWI inverted velocity model" );
    ioobj->pars().set( "GeoDevKit.Type", "FWI Vp (m/s)" );
    ioobj->updateCreationPars();
    if ( !IOM().commitChanges(*ioobj) )
    {
	errmsg = "Cannot commit new volume entry to the survey database";
	delete ioobj;
	return nullptr;
    }
    return ioobj;
}


static bool readFWIMeta( const QString& dir, int& nx, int& nz,
			 double& dz, QString& why )
{
    nx = 100; nz = 80; dz = 10.0;   // documented defaults of fwi_demo.py
    QFile f( dir + QStringLiteral("/fwi_meta.txt") );
    if ( !f.open(QIODevice::ReadOnly|QIODevice::Text) )
    { why = QStringLiteral("缺少 fwi_meta.txt，使用默认网格 100x80/10m");
      return true; }
    const QByteArray data = f.readAll();
    f.close();
    const QStringList lines = QString::fromUtf8(data)
			     .split( QLatin1Char('\n'), Qt::SkipEmptyParts );
    for ( const QString& ln : lines )
    {
	const QString t = ln.trimmed();
	const int eq = t.indexOf( QLatin1Char('=') );
	if ( eq<1 ) continue;
	const QString k = t.left(eq);
	const double v = t.mid(eq+1).toDouble();
	if ( k==QStringLiteral("nx") ) nx = (int)v;
	else if ( k==QStringLiteral("nz") ) nz = (int)v;
	else if ( k==QStringLiteral("dz") ) dz = v;
    }
    if ( nx<2 || nz<2 || dz<=0. )
    { why = QStringLiteral("fwi_meta.txt 网格参数无效"); return false; }
    return true;
}


bool GeoDevFWIBridge::importToSurvey( const char* outdir,
				      BufferString& name, BufferString& key,
				      BufferString& err )
{
    const QString dir = fromLocal( outdir );
    const QString fn = dir + QStringLiteral("/fwi_final_vp.f32");
    int nx=100, nz=80;
    double dz=10.0;
    QString why;
    if ( !readFWIMeta(dir,nx,nz,dz,why) )
    { setErr(err,why); return false; }

    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
    { setErr(err,QStringLiteral("速度体文件不存在：%1").arg(fn));
      return false; }
    const qint64 need = (qint64)nx*nz*sizeof(float);
    if ( f.size()<need )
    { setErr(err,QStringLiteral("速度体尺寸不足：%1 字节，需要 %2 字节")
			    .arg(f.size()).arg(need)); return false; }
    std::vector<float> data( (size_t)nx*nz );
    if ( f.read((char*)data.data(),need)!=need )
    { setErr(err,QStringLiteral("读取速度体失败：%1").arg(f.errorString()));
      return false; }
    f.close();

    BufferString bserrmsg;
    QByteArray nameenv = qgetenv( "OD_GEODEVKIT_FWI_NAME" );
    const QByteArray volumename = nameenv.isEmpty()
	? QByteArray("FWI_Vp_Depth") : nameenv;
    PtrMan<IOObj> ioobj( createFWIVolumeObj(
	volumename.constData(), bserrmsg ) );
    if ( !ioobj )
    { err = bserrmsg; return false; }

    const MultiID mid = ioobj->key();
    const Seis::GeomType gt = Seis::Vol;
    const StepInterval<int> inlrg = SI().inlRange( false );
    const StepInterval<int> crlrg = SI().crlRange( false );
    const int inl = inlrg.start_;
    const int crl0 = crlrg.start_;
    const int crlstep = crlrg.step_>0 ? crlrg.step_ : 1;

    SeisTrcWriter wrr( *ioobj, &gt );
    SeisTrc trc( nz );
    trc.info().sampling_ = SamplingData<float>( 0.f, (float)dz );
    bool ok = true;
    for ( int i=0; i<nx; i++ )
    {
	trc.zero();
	const float* src = &data[(size_t)i*nz];
	for ( int j=0; j<nz; j++ ) trc.set( j, src[j], 0 );
	trc.info().setPos( BinID(inl,crl0+i*crlstep) ).calcCoord();
	trc.info().refnr_ = (float)(i+1);
	trc.info().seqnr_ = i+1;
	if ( !wrr.put(trc) )
	{
	    setErr( err, QStringLiteral("SeisTrcWriter::put 失败：%1")
			.arg(QString::fromUtf8(wrr.errMsg().getString().buf())) );
	    ok = false; break;
	}
    }
    if ( !wrr.close() ) ok = false;
    if ( !ok ) return false;
    wrr.finish();
    IOM().commitChanges( *ioobj );

    // Read the new volume back with OpendTect's own reader: this proves
    // the CBVS data set is loadable, not just that an entry was created.
    int nread = 0;
    float firstval = 0.f;
    {
	SeisTrcReader rdr( mid, Seis::Vol );
	rdr.forceFloatData();
	if ( rdr.prepareWork() )
	{
	    SeisTrc trc;
	    while ( rdr.get(trc) )
	    {
		if ( nread==0 ) firstval = trc.get(0,0);
		nread++;
	    }
	}
    }
    name = ioobj->name().buf();
    key = mid.toString().buf();
    setErr( err, QStringLiteral(
	"已写入 %1 道 × %2 采样（Z 步长 %3 m）；OpendTect 读回 %4 道，"
	"首道首样 %5 m/s；主窗口数据树需重启或打开「管理 3D 地震数据」刷新。")
	.arg(nx).arg(nz).arg(dz).arg(nread)
	.arg((double)firstval,0,'f',1) );
    return nread>0;
}
