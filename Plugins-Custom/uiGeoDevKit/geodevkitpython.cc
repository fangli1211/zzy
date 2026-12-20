/*+
________________________________________________________________________

 地震解释工作台 —— Python 计算后端桥接（U-Net 训练引擎）

 设计要点：
  1. 不嵌入 Python 解释器：以 "python.exe geodevkit_train.py" 子进程运行，
     命令行传参数，脚本写 JSON 报告，插件读回。无需 Python.h / 链接库，
     与具体 Python 版本解耦。
  2. Python 侧是纯 NumPy + onnx 的明文脚本（客户可逐行审计），训练产出
     标准 ONNX，现有 ONNX Runtime 推理链可直接加载。
  3. 每收到一行输出就回调一次，界面日志可实时看到逐轮 loss/acc。
________________________________________________________________________
-*/

#include "geodevkitpython.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <algorithm>


static void setErr( BufferString& err,const QString& msg )
{
    err = msg.toUtf8().constData();
}


GeoDevPythonBridge::GeoDevPythonBridge()
{
}


GeoDevPythonBridge::~GeoDevPythonBridge()
{
}


void GeoDevPythonBridge::candidates( std::vector<std::string>& out )
{
    out.clear();
    const QByteArray env = qgetenv( "PYTHON_EXE" );
    if ( !env.isEmpty() && QFileInfo(QString::fromLocal8Bit(env)).isFile() )
	out.push_back( std::string(env.constData()) );

    const char* known[] = {
	"C:/Program Files/Python312/python.exe",
	"C:/Program Files/Python311/python.exe",
	"C:/Program Files/Python310/python.exe",
	"C:/Python312/python.exe", "C:/Python311/python.exe",
	"D:/Python312/python.exe", "E:/Python312/python.exe",
	nullptr
    };
    for ( int i=0; known[i]; i++ )
	if ( QFileInfo(QString::fromLatin1(known[i])).isFile() )
	    out.push_back( known[i] );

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
}


void GeoDevPythonBridge::setExecutable( const char* p )
{
    exe_ = p && *p ? p : "";
}


bool GeoDevPythonBridge::hasExecutable() const
{
    return !exe_.isEmpty() &&
	   QFileInfo(QString::fromLocal8Bit(exe_.buf())).isFile();
}


void GeoDevPythonBridge::setScriptDir( const char* p )
{
    scriptdir_ = p && *p ? p : "";
}


bool GeoDevPythonBridge::prepare( BufferString& err ) const
{
    if ( !hasExecutable() )
    {
	setErr( err, QStringLiteral("未找到 Python 解释器（python.exe）。"
		"请设置环境变量 PYTHON_EXE 指向装有 numpy+onnx 的 Python。") );
	return false;
    }
    const QString sd = QString::fromLocal8Bit( scriptdir_.buf() );
    if ( sd.isEmpty() ||
	 !QFileInfo(sd + QStringLiteral("/geodevkit_train.py")).isFile() )
    {
	setErr( err, QStringLiteral("Python 脚本目录缺失：%1（应包含 "
		"geodevkit_train.py）。").arg(sd) );
	return false;
    }
    return true;
}


bool GeoDevPythonBridge::exec( const char* const* args,int nargs,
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
    p.setStandardInputFile( QProcess::nullDevice() );
    p.start();
    if ( !p.waitForStarted(30000) )
    {
	setErr( out, QStringLiteral("Python 进程启动失败：%1")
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
	    setErr( out, QStringLiteral("用户中止了 Python 计算。") );
	    return false;
	}
	if ( timer.elapsed()>timeoutms )
	{
	    p.kill();
	    p.waitForFinished( 5000 );
	    buf += p.readAll();
	    out = buf.constData();
	    setErr( out, QStringLiteral("Python 计算超时（%1 秒）。")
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


bool GeoDevPythonBridge::version( BufferString& ver,BufferString& err ) const
{
    ver.setEmpty();
    if ( !hasExecutable() )
    {
	setErr( err, QStringLiteral("未找到 Python 解释器。") );
	return false;
    }
    const QString code = QStringLiteral(
	"import sys,numpy,onnx;print('Python',sys.version.split()[0],"
	"'numpy',numpy.__version__,'onnx',onnx.__version__)" );
    const QByteArray c = code.toLocal8Bit();
    const char* args[] = { "-c", c.constData() };
    BufferString log;
    const bool ok = exec( args,2,log,60000,Progress(),Abort() );
    if ( !ok )
    {
	setErr( err, QStringLiteral("Python 环境检查失败：%1").arg(
		QString::fromLocal8Bit(log.buf())) );
	return false;
    }
    ver = log.buf();
    return true;
}


bool GeoDevPythonBridge::trainUnet( const char* imgdir,const char* labdir,
	const char* basemodel,const char* outmodel,
	int epochs,int batch,double lr,int validation,
	const char* initmode,const char* pairing,
	const char* reportfile,BufferString& err,
	const Progress& prog,const Abort& abort )
{
    if ( !prepare(err) ) return false;
    const QString script = QString::fromLocal8Bit( scriptdir_.buf() ) +
			   QStringLiteral("/geodevkit_train.py");
    const QString img = QString::fromLocal8Bit( imgdir?imgdir:"" );
    const QString lab = QString::fromLocal8Bit( labdir?labdir:"" );
    const QString base = QString::fromLocal8Bit( basemodel?basemodel:"" );
    const QString out = QString::fromLocal8Bit( outmodel?outmodel:"" );
    const QString report = QString::fromLocal8Bit( reportfile?reportfile:"" );
    const QString lrstr = QString::number( lr,'g',8 );

    // argv: script --imgdir .. --labdir .. --base .. --out .. --epochs ..
    //       --batch .. --lr .. --validation .. --init .. --pairing .. --report ..
    // NOTE: keep every QByteArray alive for the whole exec() call — args[]
    // stores raw constData() pointers, so temporaries would dangle.
    const QByteArray qscript = QFile::encodeName(script);
    const QByteArray qimg = QFile::encodeName(img);
    const QByteArray qlab = QFile::encodeName(lab);
    const QByteArray qbase = QFile::encodeName(base);
    const QByteArray qout = QFile::encodeName(out);
    const QByteArray qreport = QFile::encodeName(report);
    const QByteArray qes = QString::number(epochs).toLocal8Bit();
    const QByteArray qbs = QString::number(batch).toLocal8Bit();
    const QByteArray qlr = lrstr.toLocal8Bit();
    const QByteArray qvs = QString::number(validation).toLocal8Bit();
    const QByteArray qinit = QString::fromLatin1(initmode?initmode:"finetune").toLocal8Bit();
    const QByteArray qpair = QString::fromLatin1(pairing?pairing:"name").toLocal8Bit();

    const char* args[] = {
	qscript.constData(),
	"--imgdir", qimg.constData(),
	"--labdir", qlab.constData(),
	"--base", qbase.constData(),
	"--out", qout.constData(),
	"--epochs", qes.constData(),
	"--batch", qbs.constData(),
	"--lr", qlr.constData(),
	"--validation", qvs.constData(),
	"--init", qinit.constData(),
	"--pairing", qpair.constData(),
	"--report", qreport.constData()
    };

    BufferString log;
    // 训练可长可短，留 4 小时上限；实际由 abort 回调控制"停止训练"。
    const bool ok = exec( args,23,log,14400000,prog,abort );
    if ( !ok )
    {
	setErr( err, QStringLiteral("Python 训练失败或中止。输出：\n%1")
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
