/*+
________________________________________________________________________

 地震解释工作台 —— MATLAB 计算后端桥接

 设计要点：
  1. 不链接 MATLAB Engine（libeng/libmx），避免插件对具体 MATLAB 版本的
     编译期依赖；改为 "matlab -batch" 子进程 + 临时目录交换 f32 数据。
  2. 所有 MATLAB 代码都在 matlab/ 下以明文 .m 发布，客户可逐行审计，
     也可单独在 MATLAB 里复算（geodevkit_wavelet / geodevkit_unet）。
  3. 计算期间每收到一行输出就回调一次，界面日志可以看到
     "modwt 1024/49920 traces" 之类的实时进度。
________________________________________________________________________
-*/

#include "geodevkitmatlab.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>


static void setErr( BufferString& err,const QString& msg )
{
    err = msg.toUtf8().constData();
}


static QString matlabQuote( const QString& s )
{
    // MATLAB single-quoted strings escape ' by doubling it.
    QString t( s );
    t.replace( QStringLiteral("'"), QStringLiteral("''") );
    return t;
}


GeoDevMatlabBridge::GeoDevMatlabBridge()
{
}


GeoDevMatlabBridge::~GeoDevMatlabBridge()
{
}


void GeoDevMatlabBridge::candidates( std::vector<std::string>& out )
{
    out.clear();
    // 显式配置优先：环境变量 MATLAB_EXE（部署脚本/验收常用）。
    const QByteArray env = qEnvironmentVariable( "MATLAB_EXE" ).toLocal8Bit();
    if ( !env.isEmpty() )
	out.push_back( std::string(env.constData()) );

    const char* roots[] = {
	"C:/Program Files/MATLAB",
	"C:/Program Files (x86)/MATLAB",
	"D:/Program Files/MATLAB",
	"E:/Program Files/MATLAB",
	"F:/Program Files/MATLAB" };
    for ( const char* r : roots )
    {
	QDir d( QString::fromLocal8Bit(r) );
	if ( !d.exists() ) continue;
	const QStringList subs = d.entryList( QDir::Dirs|QDir::NoDotAndDotDot,
					      QDir::Name );
	// descending: newest release first
	for ( int i=subs.size()-1; i>=0; i-- )
	{
	    const QString exe = d.absoluteFilePath( subs[i] +
					QStringLiteral("/bin/matlab.exe") );
	    if ( QFileInfo(exe).isFile() )
		out.push_back( std::string(exe.toLocal8Bit().constData()) );
	}
    }
}


void GeoDevMatlabBridge::setExecutable( const char* p )
{
    exe_ = p && *p ? p : "";
}


bool GeoDevMatlabBridge::hasExecutable() const
{
    return !exe_.isEmpty() &&
	   QFileInfo(QString::fromLocal8Bit(exe_.buf())).isFile();
}


void GeoDevMatlabBridge::setScriptDir( const char* p )
{
    scriptdir_ = p && *p ? p : "";
}


bool GeoDevMatlabBridge::prepare( BufferString& err ) const
{
    if ( !hasExecutable() )
    {
	setErr( err, QStringLiteral("未找到 MATLAB 可执行文件（matlab.exe）。"
		"请在「计算环境」里指定路径，或设置环境变量 MATLAB_EXE。") );
	return false;
    }
    const QString sd = QString::fromLocal8Bit( scriptdir_.buf() );
    if ( sd.isEmpty() ||
	 !QFileInfo(sd + QStringLiteral("/geodevkit_wavelet.m")).isFile() )
    {
	setErr( err, QStringLiteral("MATLAB 脚本目录缺失：%1（应包含 "
		"geodevkit_wavelet.m / geodevkit_unet.m）。").arg(sd) );
	return false;
    }
    return true;
}


bool GeoDevMatlabBridge::exec( const char* const* args,int nargs,
			       BufferString& out,int timeoutms,
			       const Progress& onLine,const Abort& abort ) const
{
    out.setEmpty();
    QStringList sl;
    for ( int i=0; i<nargs; i++ )
	sl << QString::fromLocal8Bit( args[i] );

    QProcess p;
    p.setProgram( QString::fromLocal8Bit(exe_.buf()) );
    p.setArguments( sl );
    p.setProcessChannelMode( QProcess::MergedChannels );
    p.start();
    if ( !p.waitForStarted(30000) )
    {
	setErr( out, QStringLiteral("MATLAB 进程启动失败：%1")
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
	if ( abort && abort() )
	{
	    p.kill();
	    p.waitForFinished( 5000 );
	    buf += p.readAll();
	    out = buf.constData();
	    setErr( out, QStringLiteral("用户中止了 MATLAB 计算。") );
	    return false;
	}
	if ( timer.elapsed()>timeoutms )
	{
	    p.kill();
	    p.waitForFinished( 5000 );
	    buf += p.readAll();
	    out = buf.constData();
	    setErr( out, QStringLiteral("MATLAB 计算超时（%1 秒）。")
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


bool GeoDevMatlabBridge::version( BufferString& ver,BufferString& err ) const
{
    ver.setEmpty();
    if ( !hasExecutable() ) { prepare(err); return false; }
    const char* args[] = { "-batch", "disp(version)" };
    BufferString out;
    if ( !exec(args,2,out,120000,Progress()) ) { err = out; return false; }
    // MATLAB prints the release on its own line; take the first non-empty one.
    QStringList lines = QString::fromLocal8Bit( out.buf() )
			.split( QLatin1Char('\n'), Qt::SkipEmptyParts );
    for ( const QString& ln : lines )
    {
	const QString t = ln.trimmed();
	if ( !t.isEmpty() ) { ver = t.toUtf8().constData(); return true; }
    }
    setErr( err, QStringLiteral("MATLAB 未返回版本号。") );
    return false;
}


bool GeoDevMatlabBridge::selfTest( const char* modelfile,BufferString& report,
				   BufferString& err ) const
{
    report.setEmpty();
    if ( !prepare(err) ) return false;
    const QString code = QStringLiteral(
	"addpath('%1'); geodevkit_selftest('%2');" )
	.arg( matlabQuote(QString::fromLocal8Bit(scriptdir_.buf())),
	      matlabQuote(QString::fromLocal8Bit(modelfile?modelfile:"")) );
    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "-batch", c.constData() };
    BufferString out;
    const bool ok = exec( args,2,out,300000,Progress() );
    report = out;
    if ( !ok && err.isEmpty() )
	setErr( err, QStringLiteral("MATLAB 自检脚本返回非零退出码，"
				   "详见输出。") );
    return ok;
}


static QString makeWorkDir()
{
    static int counter = 0;
    const QString base = QDir::tempPath() + QStringLiteral(
	"/geodevkit_matlab_%1_%2" )
	.arg( QCoreApplication::applicationPid() ).arg( ++counter );
    QDir().mkpath( base );
    return QDir::fromNativeSeparators( base );
}


static bool writeF32( const QString& fn,const float* d,size_t n,
		      QString& why )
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
    if ( sz != (qint64)(expect*sizeof(float)) )
    {
	why = QStringLiteral("输出尺寸不符：%1 字节，应为 %2 字节")
		.arg(sz).arg((qint64)(expect*sizeof(float)));
	return false;
    }
    d.resize( expect );
    if ( f.read( (char*)d.data(),sz )!=sz )
    {
	why = QStringLiteral("输出读取失败：%1").arg(fn);
	return false;
    }
    return true;
}


bool GeoDevMatlabBridge::waveletReconstruct( const float* traces,int ntraces,
	int ns,const char* basis,int level,const bool* mask,
	std::vector<float>& out,BufferString& err,const Progress& prog )
{
    out.clear();
    if ( !prepare(err) ) return false;
    if ( ntraces<=0 || ns<=0 )
    {
	setErr( err, QStringLiteral("小波重构输入为空。") );
	return false;
    }

    const QString dir = makeWorkDir();
    workdir_ = dir.toLocal8Bit().constData();
    const QString inf = dir + QStringLiteral("/gdk_wavelet_in.f32");
    const QString outf = dir + QStringLiteral("/gdk_wavelet_out.f32");

    QString why;
    if ( !writeF32(inf,traces,(size_t)ntraces*ns,why) )
    {
	setErr( err, QStringLiteral("写入临时输入失败：%1").arg(why) );
	return false;
    }

    QString maskstr = QStringLiteral("[");
    for ( int i=0; i<=level; i++ )
	maskstr += ( mask && mask[i] ) ? QStringLiteral("1 ")
				       : QStringLiteral("0 ");
    maskstr += QStringLiteral("]");

    const QString code = QStringLiteral(
	"addpath('%1'); geodevkit_wavelet('%2','%3',%4,%5,'%6',%7,%8);" )
	.arg( matlabQuote(QString::fromLocal8Bit(scriptdir_.buf())),
	      matlabQuote(inf), matlabQuote(outf) )
	.arg( ns ).arg( ntraces )
	.arg( QString::fromLatin1(basis?basis:"db4") )
	.arg( level ).arg( maskstr );

    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "-batch", c.constData() };
    BufferString log;
    // 49920 道在 R2022a 上约 1-2 分钟，留 20 分钟余量给慢机器。
    const bool ok = exec( args,2,log,1200000,prog );
    if ( !ok )
    {
	setErr( err, QStringLiteral("MATLAB 小波重构失败。输出：\n%1")
			.arg(QString::fromLocal8Bit(log.buf())) );
	return false;
    }

    if ( !readF32(outf,out,(size_t)ntraces*ns,why) )
    {
	setErr( err, QStringLiteral("MATLAB 小波重构结果无效：%1").arg(why) );
	return false;
    }
    return true;
}


bool GeoDevMatlabBridge::unetProbability( const float* img,int w,int h,
	const char* modelfile,std::vector<float>& prob,BufferString& err,
	const Progress& prog )
{
    prob.clear();
    if ( !prepare(err) ) return false;
    if ( !modelfile || !*modelfile )
    {
	setErr( err, QStringLiteral("未指定 U-Net 权重文件（Net-portable.mat）。") );
	return false;
    }
    if ( !QFileInfo(QString::fromLocal8Bit(modelfile)).isFile() )
    {
	setErr( err, QStringLiteral("U-Net 权重文件不存在：%1")
			.arg(QString::fromLocal8Bit(modelfile)) );
	return false;
    }
    if ( w<=0 || h<=0 )
    {
	setErr( err, QStringLiteral("属性图尺寸无效。") );
	return false;
    }

    const QString dir = makeWorkDir();
    workdir_ = dir.toLocal8Bit().constData();
    const QString inf = dir + QStringLiteral("/gdk_unet_in.f32");
    const QString outf = dir + QStringLiteral("/gdk_unet_out.f32");

    QString why;
    if ( !writeF32(inf,img,(size_t)w*h,why) )
    {
	setErr( err, QStringLiteral("写入临时属性图失败：%1").arg(why) );
	return false;
    }

    const QString code = QStringLiteral(
	"addpath('%1'); geodevkit_unet('%2','%3','%4',%5,%6);" )
	.arg( matlabQuote(QString::fromLocal8Bit(scriptdir_.buf())),
	      matlabQuote(inf), matlabQuote(outf),
	      matlabQuote(QString::fromLocal8Bit(modelfile)) )
	.arg( w ).arg( h );

    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "-batch", c.constData() };
    BufferString log;
    const bool ok = exec( args,2,log,1800000,prog );
    if ( !ok )
    {
	setErr( err, QStringLiteral("MATLAB U-Net 推理失败。输出：\n%1")
			.arg(QString::fromLocal8Bit(log.buf())) );
	return false;
    }

    if ( !readF32(outf,prob,(size_t)w*h,why) )
    {
	setErr( err, QStringLiteral("MATLAB 推理结果无效：%1").arg(why) );
	return false;
    }
    for ( size_t i=0; i<prob.size(); i++ )
	if ( !std::isfinite(prob[i]) )
	{
	    setErr( err, QStringLiteral("MATLAB 输出含无效概率（第 %1 个）。")
			    .arg((int)i) );
	    return false;
	}
    return true;
}


bool GeoDevMatlabBridge::trainUnet( const char* imgdir,const char* labdir,
	const char* basemodel,const char* outmodel,
	int epochs,int batch,double lr,int validation,
	const char* initmode,const char* pairing,const char* reportfile,
	BufferString& err,const Progress& prog,const Abort& abort )
{
    if ( !prepare(err) ) return false;
    const QString dir = makeWorkDir();
    workdir_ = dir.toLocal8Bit().constData();

    const QString report = reportfile && *reportfile
	? QString::fromLocal8Bit(reportfile)
	: dir + QStringLiteral("/gdk_train_report.json");

    const QString code = QStringLiteral(
	"addpath('%1'); geodevkit_train('%2','%3','%4','%5',"
	"%6,%7,%8,%9,'%10','%11','%12');" )
	.arg( matlabQuote(QString::fromLocal8Bit(scriptdir_.buf())),
	      matlabQuote(QString::fromLocal8Bit(imgdir?imgdir:"")),
	      matlabQuote(QString::fromLocal8Bit(labdir?labdir:"")),
	      matlabQuote(QString::fromLocal8Bit(basemodel?basemodel:"")),
	      matlabQuote(QString::fromLocal8Bit(outmodel?outmodel:"")) )
	.arg( epochs ).arg( batch )
	.arg( QString::number(lr,'g',8) ).arg( validation )
	.arg( QString::fromLatin1(initmode?initmode:"finetune") )
	.arg( QString::fromLatin1(pairing?pairing:"name") )
	.arg( matlabQuote(report) );

    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "-batch", c.constData() };
    BufferString log;
    // 训练可长可短；留 4 小时上限，实际由 abort 回调控制"停止训练"。
    const bool ok = exec( args,2,log,14400000,prog,abort );
    if ( !ok )
    {
	setErr( err, QStringLiteral("MATLAB 训练失败或中止。输出：\n%1")
			.arg(QString::fromLocal8Bit(log.buf())) );
	return false;
    }
    if ( !QFileInfo(report).isFile() )
    {
	setErr( err, QStringLiteral("训练未写出报告：%1").arg(report) );
	return false;
    }
    return true;
}
