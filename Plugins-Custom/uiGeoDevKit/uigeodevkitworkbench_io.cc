/*+
________________________________________________________________________

 地震解释工作台 —— 保存、模型导出与计算环境
________________________________________________________________________
-*/

#include "uigeodevkitworkbench.h"

#include "uigeodevkitmod.h"

#include "geodevkitonnx.h"
#include "geodevkitmatlab.h"
#include "geodevkitmodwt.h"

#include "filepath.h"
#include "oddirs.h"

#include "ctxtioobj.h"
#include "ioman.h"
#include "ioobj.h"
#include "ptrman.h"
#include "seiscbvs.h"
#include "seisioobjinfo.h"
#include "seissingtrcproc.h"
#include "seisstor.h"
#include "seistrc.h"
#include "segydirectdef.h"
#include "segyfiledef.h"
#include "segythdef.h"
#include "segyscanner.h"
#include "keystrs.h"
#include "survinfo.h"
#include "odcommonenums.h"
#include "uiodmain.h"
#include "uiodscenemgr.h"
#include "uitreeview.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGraphicsScene>
#include <QHBoxLayout>
#include <QImage>
#include <QPainter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVector>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>


namespace
{

bool wbReadFloats( const QByteArray& raw,int datastart,const QJsonObject& arrays,
		   const QString& name,std::vector<float>& out,int expected )
{
    const QJsonObject a = arrays.value( name ).toObject();
    if ( a.value(QStringLiteral("type")).toString()!=QStringLiteral("Float32Array") )
	return false;
    const int off = a.value(QStringLiteral("offset")).toInt(-1);
    const int len = a.value(QStringLiteral("length")).toInt(-1);
    if ( off<0 || len<0 || (expected>=0 && len!=expected) ) return false;
    const qint64 start = qint64(datastart)+off;
    if ( start<0 || start+qint64(len)*4>qint64(raw.size()) ) return false;
    out.assign( (size_t)len, 0.f );
    if ( len ) std::memcpy( out.data(), raw.constData()+start, (size_t)len*4 );
    return true;
}


bool wbReadDoubles( const QByteArray& raw,int datastart,const QJsonObject& arrays,
		    const QString& name,std::vector<double>& out,int expected )
{
    const QJsonObject a = arrays.value( name ).toObject();
    if ( a.value(QStringLiteral("type")).toString()!=QStringLiteral("Float64Array") )
	return false;
    const int off = a.value(QStringLiteral("offset")).toInt(-1);
    const int len = a.value(QStringLiteral("length")).toInt(-1);
    if ( off<0 || len<0 || (expected>=0 && len!=expected) ) return false;
    const qint64 start = qint64(datastart)+off;
    if ( start<0 || start+qint64(len)*8>qint64(raw.size()) ) return false;
    out.assign( (size_t)len, 0.0 );
    if ( len ) std::memcpy( out.data(), raw.constData()+start, (size_t)len*8 );
    return true;
}


void wbAddFloats( QJsonObject& arrays,QList<QByteArray>& chunks,int& offset,
		  const QString& name,const std::vector<float>& v )
{
    QByteArray b;
    b.resize( (int)(v.size()*4) );
    if ( !v.empty() ) std::memcpy( b.data(), v.data(), v.size()*4 );
    QJsonObject a;
    a.insert( QStringLiteral("type"), QStringLiteral("Float32Array") );
    a.insert( QStringLiteral("offset"), offset );
    a.insert( QStringLiteral("length"), (int)v.size() );
    arrays.insert( name, a );
    chunks.append( b );
    offset += b.size();
}


void wbAddDoubles( QJsonObject& arrays,QList<QByteArray>& chunks,int& offset,
		   const QString& name,const std::vector<double>& v )
{
    QByteArray b;
    b.resize( (int)(v.size()*8) );
    if ( !v.empty() ) std::memcpy( b.data(), v.data(), v.size()*8 );
    QJsonObject a;
    a.insert( QStringLiteral("type"), QStringLiteral("Float64Array") );
    a.insert( QStringLiteral("offset"), offset );
    a.insert( QStringLiteral("length"), (int)v.size() );
    arrays.insert( name, a );
    chunks.append( b );
    offset += b.size();
}


QJsonArray wbNumbers( const QVector<double>& v )
{
    QJsonArray arr;
    for ( int i=0; i<v.size(); i++ ) arr.append( v[i] );
    return arr;
}


// 原软件 .swdata 的 flow.parameters / node.parameters 使用英文枚举和数值。
// 工作台内部则用中文显示名和字符串参数；下面几个小工具负责两边互转。
double wbRefNumber( const QJsonObject& o,const QString& key,double def )
{
    const QJsonValue v = o.value( key );
    if ( !v.isString() && !v.isDouble() ) return def;
    bool ok = false;
    const double x = v.isString() ? v.toString().toDouble(&ok) : v.toDouble();
    return ( v.isString() && !ok ) || !std::isfinite(x) ? def : x;
}


int wbRefInt( const QJsonObject& o,const QString& key,int def )
{
    return (int)wbRefNumber( o, key, (double)def );
}


QString wbRefString( const QJsonObject& o,const QString& key,
		     const QString& def )
{
    const QJsonValue v = o.value( key );
    if ( v.isString() ) return v.toString();
    if ( v.isDouble() ) return QString::number( v.toDouble(), 'g', 15 );
    if ( v.isBool() ) return v.toBool() ? QStringLiteral("1") : QStringLiteral("0");
    return def;
}


// 校验工作台保存/加载的小波基名是否为 24 种内核基之一。
static QString validWaveletBasis( const QString& candidate )
{
    const QByteArray key = candidate.toLatin1();
    for ( int i=0; i<GeoDevMODWT1D::NRBASES; i++ )
    {
	const GeoDevMODWT1D::Basis bs = GeoDevMODWT1D::basisFromIdx(i);
	if ( key==GeoDevMODWT1D::basisName(bs) ) return candidate;
    }
    return QStringLiteral("db4");
}


} // namespace


void uiGeoDevKitWorkbenchDlg::saveFlow()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存流程配置"), QStringLiteral("DWT-U-Net流程.json"),
	QStringLiteral("JSON (*.json)") );
    if ( fn.isEmpty() ) return;
    QJsonArray arr;
    for ( int i=0; i<nodes_.size(); i++ )
    {
	QJsonObject o;
	o.insert( QStringLiteral("type"), nodes_[i].type );
	QJsonObject p;
	for ( int k=0; k<nodes_[i].params.keys().size(); k++ )
	{
	    const QString key = nodes_[i].params.keys()[k];
	    p.insert( key, nodes_[i].params.value(key) );
	}
	o.insert( QStringLiteral("params"), p );
	arr.append( o );
    }
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly|QIODevice::Text) ) return;
    f.write( QJsonDocument(arr).toJson(QJsonDocument::Indented) );
    logMsg( QStringLiteral("流程配置已保存：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::saveData()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存数据与结果"), QStringLiteral("sihe_workbench_results.txt"),
	QStringLiteral("ASCII (*.txt *.asc *.csv)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QMessageBox::warning( this, QStringLiteral("保存失败"),
			      QStringLiteral("无法写入：%1").arg(fn) );
	return;
    }
    QTextStream ts( &f );
    ts << QStringLiteral("# Workbench results (OpendTect native)\n");
    ts << QStringLiteral("# grid=%1x%2 sample=%3\n")
	  .arg(gridw_).arg(gridh_).arg(sampleidx_);
    auto dump = [&ts,this]( const QString& name,const std::vector<float>& v ){
	ts << QStringLiteral("BEGIN %1\n").arg(name);
	if ( v.empty() ) { ts << QStringLiteral("# empty\n"); return; }
	const int w = std::min( gridw_, (int)v.size() );
	for ( size_t i=0; i<v.size(); i+=w )
	{
	    for ( int x=0; x<w && i+x<v.size(); x++ )
		ts << QString::number(v[i+x],'g',8)
		   << (x==w-1 ? QStringLiteral("\n") : QStringLiteral(" "));
	}
	ts << QStringLiteral("END %1\n").arg(name);
    };
    dump( QStringLiteral("original"), orig_ );
    dump( QStringLiteral("wavelet_reconstructed"), proc_ );
    dump( QStringLiteral("attributes"), attr_ );
    dump( QStringLiteral("probability"), prob_ );
    dump( QStringLiteral("truth"), truth_ );
    f.close();
    logMsg( QStringLiteral("数据与结果已保存：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::saveImage()
{
    const QImage img = currentImage();
    if ( img.isNull() )
    {
	QMessageBox::warning( this, QStringLiteral("保存图像"),
			      QStringLiteral("当前没有可保存的图像，请先载入数据体。") );
	return;
    }
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存当前图像"), QStringLiteral("sihe_view.png"),
	QStringLiteral("PNG (*.png)") );
    if ( fn.isEmpty() ) return;
    if ( !img.save(fn) )
	QMessageBox::warning( this, QStringLiteral("保存图像"),
			      QStringLiteral("无法写入：%1").arg(fn) );
    else
	logMsg( QStringLiteral("当前图像已保存：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::export3DImage()
{
    logMsg( QStringLiteral("导出三维切片：正在生成 PNG…") );
    if ( !gscene_ )
    {
	QMessageBox::warning( this, QStringLiteral("导出三维切片"),
	    QStringLiteral("三维视图尚未初始化。") );
	return;
    }
    const QRectF sr = gscene_->itemsBoundingRect();
    if ( sr.isEmpty() || sr.width()<=0 || sr.height()<=0 )
    {
	QMessageBox::warning( this, QStringLiteral("导出三维切片"),
	    QStringLiteral("当前没有可导出的三维正交切片，请先载入数据体。") );
	return;
    }
    QImage img( (int)sr.width(), (int)sr.height(), QImage::Format_RGB32 );
    img.fill( QColor(QStringLiteral("#101923")) );
    QPainter p( &img );
    gscene_->render( &p, QRectF(0,0,img.width(),img.height()), sr,
		     Qt::IgnoreAspectRatio );
    p.end();
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出三维正交切片 PNG"), QStringLiteral("sihe_3d.png"),
	QStringLiteral("PNG (*.png)"), nullptr, QFileDialog::DontUseNativeDialog );
    if ( fn.isEmpty() ) return;
    if ( !img.save(fn) )
	QMessageBox::warning( this, QStringLiteral("导出三维切片"),
			      QStringLiteral("无法写入：%1").arg(fn) );
    else
	logMsg( QStringLiteral("三维正交切片已导出：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::saveModel()
{
    // 优先导出当前训练/导入的权重（.mat / .onnx），没有时才导出内置模型。
    if ( !usermodel_.isEmpty() && QFileInfo(usermodel_).isFile() )
    {
	const bool ismat = usermodel_.endsWith(QStringLiteral(".mat"),Qt::CaseInsensitive);
	const QString fn = QFileDialog::getSaveFileName( this,
	    QStringLiteral("保存训练模型"),
	    QFileInfo(usermodel_).fileName(),
	    ismat ? QStringLiteral("MATLAB 权重 (*.mat)")
		  : QStringLiteral("ONNX 模型 (*.onnx)") );
	if ( fn.isEmpty() ) return;
	if ( QFile::copy( usermodel_, fn ) )
	{
	    logMsg( QStringLiteral("当前模型已保存：%1 → %2").arg(usermodel_).arg(fn) );
	    QMessageBox::information( this, QStringLiteral("保存训练模型"),
		QStringLiteral("已导出当前%1模型。\n%2")
		    .arg(ismat?QStringLiteral("训练权重"):QStringLiteral("ONNX"))
		    .arg(fn) );
	}
	else
	    QMessageBox::warning( this, QStringLiteral("保存训练模型"),
		QStringLiteral("无法写入：%1").arg(fn) );
	return;
    }

    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存训练模型"), QStringLiteral("sihe_unet_model.onnx"),
	QStringLiteral("ONNX (*.onnx)") );
    if ( fn.isEmpty() ) return;
    FilePath base( GetSoftwareDir(false) );
    base.add( "share" ).add( "GeoDevKit" ).add( "models" );
    FilePath real( base ), ph( base );
    real.add( "sihe_unet_real.onnx" );
    ph.add( "sihe_unet_placeholder.onnx" );
    const bool usereal = QFileInfo(QString::fromUtf8(real.fullPath().buf())).exists();
    const FilePath& src = usereal ? real : ph;
    if ( QFile::copy( QString::fromUtf8(src.fullPath().buf()), fn ) )
    {
	logMsg( QStringLiteral("模型已保存（%1）：%2")
		.arg( usereal ? QStringLiteral("真实权重")
			      : QStringLiteral("占位权重") ).arg(fn) );
	QMessageBox::information( this, QStringLiteral("保存训练模型"),
	    QStringLiteral("已导出当前 ONNX 模型。\n模型：%1")
		.arg( usereal ? QStringLiteral("真实权重 (sihe_unet_real.onnx)")
			      : QStringLiteral("占位权重 (sihe_unet_placeholder.onnx)") ) );
    }
    else
	QMessageBox::warning( this, QStringLiteral("保存训练模型"),
			      QStringLiteral("无法写入：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::saveMetrics()
{
    if ( metrics_.isEmpty() ) runPosterior();
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存评价指标"), QStringLiteral("sihe_metrics.csv"),
	QStringLiteral("CSV (*.csv)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly|QIODevice::Text) ) return;
    QTextStream ts( &f );
    ts << QStringLiteral("metric,value\n");
    const QStringList keys = metrics_.keys();
    for ( int i=0; i<keys.size(); i++ )
	ts << keys[i] << ',' << metrics_.value(keys[i]) << '\n';
    f.close();
    logMsg( QStringLiteral("评价指标已保存：%1").arg(fn) );
}


/* 按原软件交互：点「导入 SEG-Y」直接弹文件对话框，选文件后用
   OpendTect 原生 SEG-Y 读取链把数据落到当前工区成为 3D 体，随后
   刷新主窗口数据树并把该体载入工作台。
   道头映射默认 Inline=189 / Crossline=193（与参考软件一致）。 */
/* 自动识别道头字节：扫描前若干道的道头，在候选 Inline/Crossline
   字节位置里选出能产生最多不同编号的一组（标准位 189/193 优先）。
   失败时回退到 189/193。SEG-Y 道头 240 字节，整数大端。 */
static void detectSegyHeaderBytes( const QString& fn, int& inlbyte,
				   int& crlbyte )
{
    inlbyte = 189; crlbyte = 193;
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) ) return;
    if ( f.size() < 3600+240 ) { f.close(); return; }

    f.seek( 3200 );
    const QByteArray bh = f.read( 400 );
    if ( bh.size()<400 ) { f.close(); return; }
    auto be16 = [](const char* p)->int {
	return (int((unsigned char)p[0])<<8) | int((unsigned char)p[1]); };
    int ns = be16( bh.constData()+20 );   // bytes 3221-3222
    if ( ns<=0 || ns>65535 ) ns = 0;
    const int fmt = be16( bh.constData()+24 ); // bytes 3225-3226
    int bpf = 4;
    if ( fmt==3 ) bpf = 2; else if ( fmt==8 ) bpf = 1;
    const int samplesbytes = ns*bpf;
    const int maxtrcs = 600;
    const int cands[] = { 189, 9, 21, 181, 185, 187, 193, 195,
			  29, 33, 11, 13, 17, 25 };
    const int ncand = int(sizeof(cands)/sizeof(cands[0]));
    // 每个道头位置的取值集合，以及每个 (byte_i,byte_j) 组合的唯一点对集合。
    QVector<QSet<int> > valsets( ncand );
    QVector<QSet<qint64> > pairsets( ncand*ncand );
    int ntr = 0;
    f.seek( 3600 );
    for ( int t=0; t<maxtrcs; t++ )
    {
	QByteArray hdr = f.read( 240 );
	if ( hdr.size()<240 ) break;
	auto be32 = [](const char* p)->qint64 {
	    return (qint64(int((unsigned char)p[0])<<24)
		 | (int((unsigned char)p[1])<<16)
		 | (int((unsigned char)p[2])<<8)
		 | int((unsigned char)p[3])); };
	for ( int i=0; i<ncand; i++ )
	    valsets[i].insert( int(be32(hdr.constData()+cands[i]-1)) );
	for ( int i=0; i<ncand; i++ )
	    for ( int j=0; j<ncand; j++ )
	    {
		if ( i==j ) continue;
		const qint64 vi = be32(hdr.constData()+cands[i]-1);
		const qint64 vj = be32(hdr.constData()+cands[j]-1);
		// 组合键：两个 32 位值拼成一个 64 位键
		pairsets[i*ncand+j].insert( (vi<<32) | (vj & 0xffffffffLL) );
	    }
	ntr++;
	if ( samplesbytes>0 ) f.seek( f.pos()+samplesbytes );
    }
    f.close();
    if ( ntr<2 ) return;

    // 评分原则：正确道头组合下，每道有唯一 (inl,crl) 点对，覆盖率≈1；
    // 随机字节组合会大量重复，覆盖率低。取覆盖率最高者。
    // 同分时保持先出现者（cands 顺序 189,9,21,...）：标准位 189/193 与
    // 常见 9/21 会先于 11/21 等被选中，与原软件「自动匹配道头 9/21」一致。
    int besti=-1, bestj=-1;
    double bestcover=-1.0;
    for ( int i=0; i<ncand; i++ )
	for ( int j=0; j<ncand; j++ )
	{
	    if ( i==j ) continue;
	    const int ni = valsets[i].size(), nj = valsets[j].size();
	    if ( ni<2 || nj<2 ) continue;
	    const double cover = double(pairsets[i*ncand+j].size())/double(ntr);
	    if ( cover>bestcover+1e-6 )
	    {
		bestcover=cover; besti=i; bestj=j;
	    }
	}
    // 标准位 189/193 若有效（覆盖率高）优先用标准位
    for ( int i=0; i<ncand; i++ )
	for ( int j=0; j<ncand; j++ )
	{
	    if ( cands[i]!=189 || cands[j]!=193 ) continue;
	    const double cover = double(pairsets[i*ncand+j].size())/double(ntr);
	    if ( cover>0.9 ) { besti=i; bestj=j; bestcover=cover; }
	}
    if ( besti>=0 && bestj>=0 && bestcover>0.5 )
    {
	inlbyte = cands[besti];
	crlbyte = cands[bestj];
    }
}


/* 从 SEG-Y 二进制头读取真实采样间隔（字节 3217–3218，µs），
   从第一道头读取延迟记录时间（字节 109–110，ms）。参考软件用这两个值
   还原 290–390 ms / 1 ms 时间轴；OpendTect 工区 Z 范围可能仍是模板
   Survey 的 0–400 ms / 4 ms，不能直接拿来显示。 */
static bool readSegyZRange( const QString& fn, double& t0ms, double& dtms )
{
    t0ms = 0.0; dtms = 1.0;
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) || f.size()<3600+240 ) return false;
    f.seek( 3200 );
    const QByteArray bh = f.read( 400 );
    if ( bh.size()<400 ) return false;
    const uchar* b = (const uchar*)bh.constData();
    const int dtus = (int(b[16])<<8) | int(b[17]);
    f.seek( 3600 );
    const QByteArray th = f.read( 240 );
    if ( th.size()<240 ) return false;
    const uchar* h = (const uchar*)th.constData();
    int delay = (int(h[108])<<8) | int(h[109]);
    if ( delay>=32768 ) delay -= 65536;
    if ( dtus<=0 ) return false;
    t0ms = double(delay); dtms = double(dtus)/1000.0;
    return true;
}


void uiGeoDevKitWorkbenchDlg::importSegy()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入 SEG-Y"), QString(),
	QStringLiteral("SEG-Y 文件 (*.sgy *.segy);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;

    int inlbyte = 189, crlbyte = 193;
    bool autodetect = true;
    if ( selnode_>=0 && selnode_<nodes_.size() )
    {
	const QMap<QString,QString>& pa = nodes_[selnode_].params;
	autodetect = pa.value(QStringLiteral("hdrread"),
			      QStringLiteral("自动识别"))!=QStringLiteral("手动指定");
	inlbyte = pa.value(QStringLiteral("inlbyte"),QStringLiteral("189")).toInt();
	crlbyte = pa.value(QStringLiteral("crlbyte"),QStringLiteral("193")).toInt();
    }
    if ( autodetect )
    {
	detectSegyHeaderBytes( fn, inlbyte, crlbyte );
	logMsg( QStringLiteral("自动识别道头字节：Inline=%1 Crossline=%2")
		.arg(inlbyte).arg(crlbyte) );
    }
    importSegyFile( fn, inlbyte, crlbyte );
}


void uiGeoDevKitWorkbenchDlg::importSegyFile( const QString& fn,
					      int inlbyte, int crlbyte )
{
    // Windows 下 qgetenv / QString::toLocal8Bit 走 GBK，而 OpendTect 内部
    // 的 FileSpec/IOStream/IOPar 一律按 UTF-8 保存路径字节。中文路径必须
    // 转成 UTF-8，否则底层 fopen 收到的字节序列是错的，报 "Cannot open
    // data files for E:/????/..."（雷达导入桥接也是用 toUtf8 传路径）。
    const QByteArray fnba = fn.toUtf8();
    const char* fnm = fnba.constData();

    // 字节参数为 0 时内部自动识别（供环境变量验收钩子使用）
    if ( inlbyte<=0 || crlbyte<=0 )
	detectSegyHeaderBytes( fn, inlbyte, crlbyte );

    // 1) 扫描 SEG-Y，取得格式/采样/道头映射等读取参数
    SEGY::FileSpec fs( fnm );
    IOPar readpar;
    // OpendTect 的 HdrEntry::bytepos_ 是 0-based；界面/原软件道头字节是
    // 1-based。必须减 1，否则 9/21 会读成 10/22，得到错误的测线号。
    readpar.set( SEGY::TrcHeaderDef::sInlByte(), inlbyte-1 );
    readpar.set( SEGY::TrcHeaderDef::sCrlByte(), crlbyte-1 );
    readpar.set( sKey::FileName(), fnm );

    PtrMan<IOObj> inioobj = fs.getIOObj( true );
    if ( !inioobj )
    {
	QMessageBox::warning( this, QStringLiteral("导入 SEG-Y"),
	    QStringLiteral("无法为 SEG-Y 文件创建输入对象：\n%1").arg(fn) );
	return;
    }
    // 直接 set 覆盖 FileSpec 预置的默认道头；merge 可能保留原键。
    inioobj->pars().set( SEGY::TrcHeaderDef::sInlByte(), inlbyte-1 );
    inioobj->pars().set( SEGY::TrcHeaderDef::sCrlByte(), crlbyte-1 );
    inioobj->pars().set( sKey::FileName(), fnm );

    // 2) 在工区 Seismics 下建立输出 CBVS 体
    IOObjContext ctxt( mIOObjContext(SeisTrc) );
    ctxt.forread_ = false;
    ctxt.deftransl_ = CBVSSeisTrcTranslator::translKey();
    CtxtIOObj ctio( ctxt );
    const QFileInfo fi( fn );
    ctio.setName( fi.completeBaseName().toUtf8().constData() );
    IOM().getNewEntry( ctio );
    if ( !ctio.ioobj_ )
    {
	QMessageBox::warning( this, QStringLiteral("导入 SEG-Y"),
	    QStringLiteral("无法在工区中创建输出数据集。") );
	return;
    }
    PtrMan<IOObj> outioobj = ctio.ioobj_;
    ctio.ioobj_ = nullptr;

    // 3) 静默拷贝道数据：SEG-Y -> CBVS
    const Seis::GeomType gt = Seis::Vol;
    const Pos::GeomID gid = Survey::default3DGeomID();
    SeisStoreAccess::Setup inpsu( *inioobj, gid, &gt );
    inpsu.usePar( inioobj->pars() );
    inpsu.usePar( readpar );
    SeisStoreAccess::Setup outsu( *outioobj, gid, &gt );
    PtrMan<SeisSingleTraceProc> stp =
	new SeisSingleTraceProc( inpsu, outsu, "SEG-Y importer",
				 toUiString("Importing traces") );
    if ( !stp->isOK() )
    {
	IOM().permRemove( outioobj->key() );
	QMessageBox::warning( this, QStringLiteral("导入 SEG-Y"),
	    QStringLiteral("SEG-Y 读取失败：\n%1")
		.arg( QString::fromUtf8(stp->errMsg().getFullString().buf()) ) );
	return;
    }
    stp->setProcPars( inioobj->pars(), false );
    const bool ok = stp->go();
    if ( !ok )
    {
	IOM().permRemove( outioobj->key() );
	QMessageBox::warning( this, QStringLiteral("导入 SEG-Y"),
	    QStringLiteral("道数据导入失败：\n%1")
		.arg( QString::fromUtf8(stp->errMsg().getFullString().buf()) ) );
	return;
    }

    outioobj->updateCreationPars();
    IOM().commitChanges( *outioobj );
    const MultiID outmid = outioobj->key();

    // 4) 通知数据内容已更新，并刷新主窗口数据树：加入一个 Inline 显示项
    IOM().implUpdated.trigger( outmid );
    QString refreshmsg;
    if ( ODMainWin() && ODMainWin()->sceneMgrAvailable() )
    {
	uiODSceneMgr& sm = ODMainWin()->sceneMgr();
	const SceneID sid = sm.getActiveSceneID();
	if ( !sid.isUdf() )
	{
	    const int startinl = SI().inlRange(true).start_;
	    const VisID vid = sm.addInlCrlItem( OD::SliceType::Inline,
					       startinl, sid );
	    sm.updateTrees();
	    if ( uiTreeView* tv = sm.getTree(sid) ) tv->triggerUpdate();
	    refreshmsg = vid.isUdf()
		? QStringLiteral("（主窗口切片显示项未创建）")
		: QStringLiteral("；主窗口数据树已刷新");
	}
    }

    // 5) 把新体载入工作台自身视图
    curmid_ = outmid;
    refreshVolumeList();
    loadVolume();

    // 真实时间轴：loadVolume() 只能拿到 Survey 的 Z 范围，SEG-Y 文件自带
    // 的 1 ms / 290 ms 必须以文件头为准，否则剖面时间轴会被画成 4 ms。
    {
	double segyt0=0.0, segydt=1.0;
	if ( readSegyZRange(fn, segyt0, segydt) && segydt>0.0 )
	{
	    t0_ = segyt0; dt_ = segydt;
	    if ( timelabel_ )
		timelabel_->setText( QStringLiteral("%1 ms")
		    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
	    renderView();
	}
    }

    // 6) 统计道头匹配信息，回填到「数据体导入」面板底部说明。
    //    loadVolume() 已读回实际体：gridw_×gridh_ 道、SI() 给出域范围与采样间隔。
    {
	const int nrtrcs = gridw_>0 && gridh_>0 ? gridw_*gridh_ : 0;
	const int ninl = il_.size(), ncrl = xl_.size();
	const int expected = ninl*ncrl;
	const int missing = expected>nrtrcs ? expected-nrtrcs : 0;
	const double dtms = dt_>0.0 ? dt_ : double(SI().zStep())*1000.0;
	srcinfoText_ = QStringLiteral(
	    "自动匹配道头 %1 / %2 · %3 道 · Inl %4–%5 / Crl %6–%7"
	    " · 空缺 %8 道，采样间隔 %9 ms")
	    .arg(inlbyte).arg(crlbyte).arg(nrtrcs)
	    .arg(il_.isEmpty()?0:(int)il_.first())
	    .arg(il_.isEmpty()?0:(int)il_.last())
	    .arg(xl_.isEmpty()?0:(int)xl_.first())
	    .arg(xl_.isEmpty()?0:(int)xl_.last())
	    .arg(missing).arg(QString::number(dtms,'f',1));
	if ( srcinfo_ ) srcinfo_->setText( srcinfoText_ );
	logMsg( srcinfoText_ );
	if ( selnode_>=0 && selnode_<nodes_.size() &&
	     nodes_[selnode_].type==QStringLiteral("source") )
	{
	    nodes_[selnode_].params[QStringLiteral("file")] = fn;
	    nodes_[selnode_].params[QStringLiteral("inlbyte")] = QString::number(inlbyte);
	    nodes_[selnode_].params[QStringLiteral("crlbyte")] = QString::number(crlbyte);
	    refreshFlowList();
	}
    }

    logMsg( QStringLiteral("已导入 SEG-Y：%1 -> 工区数据集 %2%3")
	    .arg(fn).arg( QString::fromUtf8(outioobj->name().buf()) ).arg(refreshmsg) );
    setStatus( QStringLiteral("SEG-Y 已导入并刷新主窗口") );
}


void uiGeoDevKitWorkbenchDlg::importHorizon()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入层位"), QString(),
	QStringLiteral("层位文件 (*.udf *.csv *.txt *.dat);;所有文件 (*)") );
    if ( !fn.isEmpty() ) importHorizonFile( fn );
}


void uiGeoDevKitWorkbenchDlg::importHorizonFile( const QString& fn )
{
    const size_t ngrid = (size_t)gridw_*gridh_;
    if ( !ngrid || nsamp_<=0 )
    {
	QMessageBox::information( this, QStringLiteral("导入层位"),
	    QStringLiteral("请先导入或打开地震数据体，再导入层位时间。") );
	return;
    }
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly|QIODevice::Text) )
    {
	QMessageBox::warning( this, QStringLiteral("导入层位"),
	    QStringLiteral("无法打开文件：\n%1").arg(fn) );
	return;
    }

    const QByteArray headprobe = f.peek( 4096 );
    const QString headtext = QString::fromUtf8( headprobe );
    const bool isudf = headtext.contains( QStringLiteral("PROFILE"),
					  Qt::CaseInsensitive );
    double unitfactor = 1.0;
    QString profilename = QFileInfo(fn).completeBaseName();
    if ( isudf )
    {
	const QRegularExpression rx( QStringLiteral(
	    "^PROFILE\\s+(.+?)\\s+TYPE\\s+1.*?([ ](ms|s)[ ]*)$"),
	    QRegularExpression::CaseInsensitiveOption
	  | QRegularExpression::MultilineOption );
	const QRegularExpressionMatch mm = rx.match( headtext );
	if ( mm.hasMatch() )
	{
	    profilename = mm.captured(1).trimmed();
	    const QString unit = mm.captured(3).toLower();
	    if ( unit==QStringLiteral("s") ) unitfactor = 1000.0;
	}
    }

    std::vector<double> times( ngrid,
	std::numeric_limits<double>::quiet_NaN() );
    int matched=0, outside=0, invalid=0, timeoutside=0, duplicates=0;
    // 参考软件统计口径：超出采样时段的时间点、同网格重复赋值点数。
    const double tend = t0_ + (double)(nsamp_-1)*dt_;
    const double tbeg = t0_;
    auto nearest = []( const QVector<double>& vals, double v,
		       double& dist )->int {
	int idx=-1; dist = std::numeric_limits<double>::max();
	for ( int k=0; k<vals.size(); k++ )
	{
	    const double d = std::fabs( vals[k]-v );
	    if ( d<dist ) { dist=d; idx=k; }
	}
	return idx;
    };
    const double ilstep = il_.size()>1
	? std::fabs(il_[1]-il_[0]) : 1.0;
    const double xlstep = xl_.size()>1
	? std::fabs(xl_[1]-xl_[0]) : 1.0;

    QTextStream ts( &f );
    while ( !ts.atEnd() )
    {
	const QString raw = ts.readLine();
	const QString trimmed = raw.trimmed();
	if ( trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#')) ) continue;
	if ( isudf )
	{
	    if ( trimmed.startsWith(QStringLiteral("PROFILE"),
				    Qt::CaseInsensitive) ) continue;
	    if ( trimmed.startsWith(QStringLiteral("SNAPPING PARAMETERS"),
				    Qt::CaseInsensitive) ) continue;
	    if ( trimmed.startsWith(QStringLiteral("EOD"),
				    Qt::CaseInsensitive) ) break;
	    if ( raw.size()<95 ) { invalid++; continue; }
	    bool okt=false, okline=false, oktrc=false;
	    const double tm = raw.mid(38,9).trimmed().toDouble(&okt);
	    const double trc = raw.mid(48,9).trimmed().toDouble(&oktrc);
	    const double lno = raw.mid(88,7).trimmed().toDouble(&okline);
	    const QString dir = raw.mid(87,1).trimmed().toUpper();
	    if ( !okt || !okline || !oktrc || !std::isfinite(tm)
	      || std::fabs(tm)>=1e30 || (dir!=QStringLiteral("I")
				      && dir!=QStringLiteral("X")) )
	    { invalid++; continue; }
	    const double inl = dir==QStringLiteral("I") ? lno : trc;
	    const double crl = dir==QStringLiteral("I") ? trc : lno;
	    double di=0., dj=0.;
	    const int i = nearest( il_, inl, di );
	    const int j = nearest( xl_, crl, dj );
	    if ( i<0 || j<0 || di>ilstep*0.6 || dj>xlstep*0.6 )
	    { outside++; continue; }
	    const double tval = tm*unitfactor;
	    if ( tval<tbeg || tval>tend ) timeoutside++;
	    const size_t at = (size_t)i*gridw_+j;
	    if ( std::isfinite(times[at]) ) duplicates++;
	    times[at] = tval;
	    matched++;
	}
	else
	{
	    QString line = trimmed;
	    line.replace( QLatin1Char(','), QLatin1Char(' ') );
	    line.replace( QLatin1Char(';'), QLatin1Char(' ') );
	    const QStringList cols = line.split(
		QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts );
	    if ( cols.size()<3 ) { invalid++; continue; }
	    bool oki=false, okj=false, okt=false;
	    const double inl = cols[0].toDouble(&oki);
	    const double crl = cols[1].toDouble(&okj);
	    const double tm  = cols[2].toDouble(&okt);
	    if ( !oki || !okj || !okt || !std::isfinite(tm)
	      || std::fabs(tm)>=1e30 ) { invalid++; continue; }
	    double di=0., dj=0.;
	    const int i = nearest( il_, inl, di );
	    const int j = nearest( xl_, crl, dj );
	    if ( i<0 || j<0 || di>ilstep*0.6 || dj>xlstep*0.6 )
	    { outside++; continue; }
	    const double tval = tm*unitfactor;
	    if ( tval<tbeg || tval>tend ) timeoutside++;
	    const size_t at = (size_t)i*gridw_+j;
	    if ( std::isfinite(times[at]) ) duplicates++;
	    times[at] = tval;
	    matched++;
	}
    }
    f.close();
    if ( !matched )
    {
	QMessageBox::warning( this, QStringLiteral("导入层位"),
	    QStringLiteral("没有找到与当前 Inline / Crossline 匹配的层位数据。") );
	return;
    }
    horizon_ = times;
    horizonname_ = profilename;
    double mint=std::numeric_limits<double>::max();
    double maxt=-std::numeric_limits<double>::max();
    for ( double t : times )
	if ( std::isfinite(t) ) { mint=std::min(mint,t); maxt=std::max(maxt,t); }
    horizoninfo_ = QStringLiteral(
	"%1 · %2 · 匹配 %3 / %4 网格（%5%）· 坐标外 %6 · 无效 %7 行")
	.arg(horizonname_)
	.arg(isudf ? QStringLiteral("三维 UDF") : QStringLiteral("CSV / TXT"))
	.arg(matched).arg((int)ngrid)
	.arg(100.*matched/(double)ngrid,0,'f',1)
	.arg(outside).arg(invalid);
    if ( matched && std::isfinite(mint) )
	horizoninfo_ += QStringLiteral("\n时间 %1–%2 ms；未覆盖网格保持为空。")
			.arg(mint,0,'f',2).arg(maxt,0,'f',2);
    if ( timeoutside || duplicates )
	horizoninfo_ += QStringLiteral("\n超出采样时段 %1 个 · 合并同值重复点 %2 条")
			.arg(timeoutside).arg(duplicates);
    if ( showhorizon_ )
	showhorizon_->setChecked( true );
    // 原软件布局：checkbox 固定「显示层位」，层位名由右侧独立标签显示。
    updateDataMeta();
    renderView();
    if ( selnode_>=0 && selnode_<nodes_.size()
      && nodes_[selnode_].type==QStringLiteral("horizon") )
	QTimer::singleShot( 0, this, [this](){ renderInspector(); } );
    logMsg( QStringLiteral("层位已导入：%1 · 匹配 %2 / %3 网格 · 坐标外 %4 · "
			   "无法解析 %5 行")
	    .arg(horizonname_).arg(matched).arg(ngrid).arg(outside).arg(invalid) );
    setStatus( QStringLiteral("层位已导入并在剖面叠加") );
}


void uiGeoDevKitWorkbenchDlg::openSwdata()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("打开数据"), QString(),
	QStringLiteral("工作台数据 (*.swdata);;所有文件 (*)") );
    if ( !fn.isEmpty() ) openSwdataFile( fn );
}


void uiGeoDevKitWorkbenchDlg::restoreReferenceFlow( const QJsonObject& flow )
{
    // 原软件打开 .swdata 时会先 restoreDocument(flow)，再恢复 volume / horizon /
    // attribute / prediction。这里按同一顺序把流程节点和参数回填到工作台。
    if ( flow.isEmpty() ) return;

    const QJsonObject global = flow.value( QStringLiteral("parameters") ).toObject();
    if ( thrspin_ && global.contains( QStringLiteral("threshold") ) )
    {
	const double t = wbRefNumber( global, QStringLiteral("threshold"), 0.5 );
	if ( t>=0.0 && t<=1.0 ) thrspin_->setValue( t );
    }

    const QJsonArray jnodes = flow.value( QStringLiteral("nodes") ).toArray();
    if ( jnodes.isEmpty() ) return;

    QVector<WBNode> restored;
    for ( const QJsonValue& jn : jnodes )
    {
	const QJsonObject no = jn.toObject();
	const QString type = wbRefString( no, QStringLiteral("type"), QString() );
	if ( type!=QStringLiteral("source") && type!=QStringLiteral("wavelet")
	  && type!=QStringLiteral("horizon") && type!=QStringLiteral("attributes")
	  && type!=QStringLiteral("unet") && type!=QStringLiteral("posterior")
	  && type!=QStringLiteral("confusion") && type!=QStringLiteral("output") )
	    continue;

	// 节点参数覆盖全局参数；原软件 newNode() 也会从 cfg 拷贝一份默认值。
	QJsonObject p = global;
	const QJsonObject np = no.value( QStringLiteral("parameters") ).toObject();
	for ( const QString& k : np.keys() ) p.insert( k, np.value(k) );

	WBNode n; n.type = type;
	if ( type==QStringLiteral("source") )
	{
	    const QString mapping = wbRefString( p, QStringLiteral("mapping"),
		    QStringLiteral("auto") );
	    n.params.insert( QStringLiteral("mapping"), mapping );
	    n.params.insert( QStringLiteral("hdrread"),
		mapping==QStringLiteral("custom") ? QStringLiteral("手动指定")
						  : QStringLiteral("自动识别") );
	    n.params.insert( QStringLiteral("inlbyte"), QString::number(
		qBound(1,wbRefInt(p,QStringLiteral("inlineByte"),189),240) ) );
	    n.params.insert( QStringLiteral("crlbyte"), QString::number(
		qBound(1,wbRefInt(p,QStringLiteral("crosslineByte"),193),240) ) );
	}
	else if ( type==QStringLiteral("wavelet") )
	{
	    QString basis = validWaveletBasis( wbRefString( p,
		    QStringLiteral("basis"), QStringLiteral("db4") ) );
	    n.params.insert( QStringLiteral("basis"), basis );
	    n.params.insert( QStringLiteral("level"), QString::number(
		qBound(1,wbRefInt(p,QStringLiteral("level"),4),8)) );
	    QString mode = wbRefString( p, QStringLiteral("waveletMode"),
		    QStringLiteral("single") );
	    if ( mode!=QStringLiteral("single") && mode!=QStringLiteral("selected")
	      && mode!=QStringLiteral("all") )
	    {
		if ( wbRefNumber(p,QStringLiteral("removeDetail1"),-1.)==1. )
		    mode = QStringLiteral("selected");
		else
		    mode = QStringLiteral("single");
	    }
	    n.params.insert( QStringLiteral("mode"), mode );
	    n.params.insert( QStringLiteral("band"),
		wbRefString(p,QStringLiteral("waveletBand"),QStringLiteral("D1")) );
	    n.params.insert( QStringLiteral("bands"),
		wbRefString(p,QStringLiteral("waveletBands"),QStringLiteral("D1")) );
	}
	else if ( type==QStringLiteral("horizon") )
	{
	    const QString hm = wbRefString( p, QStringLiteral("horizonMode"),
		    QStringLiteral("file") );
	    n.params.insert( QStringLiteral("mode"),
		hm==QStringLiteral("constant") ? QStringLiteral("固定时间切片")
					       : QStringLiteral("导入层位时间") );
	    n.params.insert( QStringLiteral("time"), QString::number(
		wbRefNumber(p,QStringLiteral("horizonTime"),350.0), 'f', 1 ) );
	}
	else if ( type==QStringLiteral("attributes") )
	{
	    const QString src = wbRefString( p, QStringLiteral("attributeSource"),
		    QStringLiteral("processed") );
	    n.params.insert( QStringLiteral("source"),
		src==QStringLiteral("original") ? QStringLiteral("原始地震体")
						: QStringLiteral("小波重构体") );
	    const QString kind = wbRefString( p, QStringLiteral("attributeKind"),
		    QStringLiteral("amplitude") );
	    QString cn = QStringLiteral("沿层振幅");
	    if ( kind==QStringLiteral("meanAbs") ) cn = QStringLiteral("平均绝对振幅");
	    else if ( kind==QStringLiteral("rms") ) cn = QStringLiteral("均方根振幅");
	    else if ( kind==QStringLiteral("energy") ) cn = QStringLiteral("窗内能量");
	    else if ( kind==QStringLiteral("variance") ) cn = QStringLiteral("窗内振幅方差");
	    n.params.insert( QStringLiteral("attribute"), cn );
	    n.params.insert( QStringLiteral("halfwindow"), QString::number(
		qBound(0,wbRefInt(p,QStringLiteral("halfWindow"),2),64)) );
	}
	else if ( type==QStringLiteral("unet") )
	{
	    n.params.insert( QStringLiteral("model"),
		QStringLiteral("内置 U-Net (ONNX 占位)") );
	    n.params.insert( QStringLiteral("threshold"), QString::number(
		qBound(0.0,wbRefNumber(p,QStringLiteral("threshold"),0.5),1.0),'f',3) );
	    n.params.insert( QStringLiteral("epochs"), QString::number(
		qBound(1,wbRefInt(p,QStringLiteral("unetEpochs"),30),1000) ) );
	    n.params.insert( QStringLiteral("batch"), QString::number(
		qBound(1,wbRefInt(p,QStringLiteral("unetBatch"),8),256) ) );
	    n.params.insert( QStringLiteral("lr"), QString::number(
		qBound(0.000001,wbRefNumber(p,QStringLiteral("unetLearningRate"),0.0001),0.01),
		'g',6) );
	    n.params.insert( QStringLiteral("input"),
		wbRefString(p,QStringLiteral("unetInputSource"),QStringLiteral("workflow"))
		    ==QStringLiteral("files") ? QStringLiteral("自行导入 PNG 数据")
					      : QStringLiteral("使用上游沿层属性") );
	    n.params.insert( QStringLiteral("scale"),
		wbRefString(p,QStringLiteral("inputScale"),QStringLiteral("auto"))
		    ==QStringLiteral("fixed") ? QStringLiteral("固定范围")
					      : QStringLiteral("自动映射") );
	    n.params.insert( QStringLiteral("scaleMin"), QString::number(
		wbRefNumber(p,QStringLiteral("scaleMin"),0.),'g',6) );
	    n.params.insert( QStringLiteral("scaleMax"), QString::number(
		wbRefNumber(p,QStringLiteral("scaleMax"),1.),'g',6) );
	    n.params.insert( QStringLiteral("validation"), QString::number(
		qBound(0,wbRefInt(p,QStringLiteral("unetValidation"),20),50) ) );
	}
	else if ( type==QStringLiteral("posterior") || type==QStringLiteral("confusion") )
	{
	    const QString src = wbRefString( p, QStringLiteral("evaluationSource"),
		    QStringLiteral("model") );
	    const QString cn = src==QStringLiteral("import")
		? QStringLiteral("导入概率矩阵")
		: src==QStringLiteral("demo") ? QStringLiteral("合成演示数据")
					      : QStringLiteral("U-Net 模型");
	    n.params.insert( QStringLiteral("source"), cn );
	    n.params.insert( QStringLiteral("threshold"), QString::number(
		wbRefNumber( p, QStringLiteral("threshold"), 0.5 ), 'f', 3 ) );
	}

	restored += n;
    }

    if ( !restored.isEmpty() )
    {
	nodes_ = restored;
	selnode_ = 0;
    }
    clearNodeRunStatuses();
    refreshFlowList();
    renderInspector();
    logMsg( QStringLiteral("已按 .swdata 恢复流程：%1 个节点。")
	    .arg(nodes_.size()) );
}


void uiGeoDevKitWorkbenchDlg::openSwdataFile( const QString& fn )
{
    auto fail = [this,fn]( const QString& why ) {
	QMessageBox::warning( this, QStringLiteral("打开 .swdata 失败"),
	    QStringLiteral("%1\n%2").arg(fn,why) );
    };

    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
    {
	fail( QStringLiteral("无法读取文件。") );
	return;
    }
    const QByteArray raw = f.readAll();
    f.close();
    if ( raw.size()<8 || raw.size()>1000000000 )
    {
	fail( QStringLiteral("文件大小无效。") );
	return;
    }
    const auto le32 = [&raw]( int pos )->quint32 {
	const uchar* p = (const uchar*)raw.constData()+pos;
	return quint32(p[0]) | (quint32(p[1])<<8)
	     | (quint32(p[2])<<16) | (quint32(p[3])<<24);
    };
    const quint32 hlen = le32(0);
    if ( hlen>8000000 || qint64(hlen)+4>qint64(raw.size()) )
    {
	fail( QStringLiteral("文件头长度无效。") );
	return;
    }
    QJsonParseError perr;
    const QJsonDocument jd = QJsonDocument::fromJson( raw.mid(4,(int)hlen), &perr );
    if ( perr.error!=QJsonParseError::NoError || !jd.isObject() )
    {
	fail( QStringLiteral("文件头不是有效的 JSON。") );
	return;
    }
    const QJsonObject root = jd.object();
    if ( root.value(QStringLiteral("magic")).toString()
	 != QStringLiteral("SIHE-DATA-1") )
    {
	fail( QStringLiteral("不是本工具包识别的 .swdata 文件。") );
	return;
    }
    const QJsonObject flowhdr = root.value(QStringLiteral("flow")).toObject();
    const int fileversion = flowhdr.value(QStringLiteral("version")).toInt(5);
    // 原软件 v5 的网格元数据同样是 width=Crossline 数、height=Inline 数；
    // 早先本插件个别版本写反过，所以这里按 volume 的真实网格尺寸纠正，
    // 而不再靠 flow.version 猜。原软件 horizon 记录根本没有 width/height，
    // 层位时间长度直接按 volume.ni * volume.nx 校验。
    const QJsonArray recs = root.value(QStringLiteral("records")).toArray();
    if ( recs.isEmpty() || recs.size()>8 )
    {
	fail( QStringLiteral("数据条目无效。") );
	return;
    }
    const int datastart = 4+(int)hlen;
    QStringList loaded;
    bool gotvolume = false, gotproc = false;

    for ( const QJsonValue& rv : recs )
    {
	const QJsonObject r = rv.toObject();
	const QString key = r.value(QStringLiteral("key")).toString();
	const QJsonObject meta = r.value(QStringLiteral("meta")).toObject();
	const QJsonObject arrays = r.value(QStringLiteral("arrays")).toObject();

	if ( key==QStringLiteral("volume") || key==QStringLiteral("processed") )
	{
	    const int ni = meta.value(QStringLiteral("ni")).toInt(0);
	    const int nx = meta.value(QStringLiteral("nx")).toInt(0);
	    const int nt = meta.value(QStringLiteral("nt")).toInt(0);
	    if ( ni<=0 || nx<=0 || nt<=0 || ni*nx>1000000 || nt>10000 )
	    {
		fail( QStringLiteral("地震体尺寸无效。") );
		return;
	    }
	    std::vector<float> vals;
	    if ( !wbReadFloats(raw,datastart,arrays,
			QStringLiteral("values"),vals,ni*nx*nt) )
	    {
		fail( QStringLiteral("地震体采样数据缺失或不完整。") );
		return;
	    }
	    if ( gotvolume && (gridh_!=ni || gridw_!=nx || nsamp_!=nt) )
	    {
		fail( QStringLiteral("原始体与重构体尺寸不一致。") );
		return;
	    }
	    gridh_=ni; gridw_=nx; nsamp_=nt;
	    sampleidx_ = nt/2;
	    il_.clear(); xl_.clear();
	    const QJsonArray ila = meta.value(QStringLiteral("il")).toArray();
	    const QJsonArray xla = meta.value(QStringLiteral("xl")).toArray();
	    for ( const QJsonValue& v : ila ) il_ << v.toDouble();
	    for ( const QJsonValue& v : xla ) xl_ << v.toDouble();
	    if ( il_.size()!=ni ) { il_.resize(ni); for (int i=0;i<ni;i++) il_[i]=double(i); }
	    if ( xl_.size()!=nx ) { xl_.resize(nx); for (int i=0;i<nx;i++) xl_[i]=double(i); }
	    dt_ = meta.value(QStringLiteral("dt")).toDouble(1.0);
	    t0_ = meta.value(QStringLiteral("t0")).toDouble(0.0);
	    if ( !(dt_>0.0) || !std::isfinite(dt_) ) dt_=1.0;
	    if ( !std::isfinite(t0_) ) t0_=0.0;

	    std::vector<float> slice( (size_t)ni*nx, 0.f );
	    for ( int k=0; k<ni*nx; k++ )
		slice[k] = vals[(size_t)k*nt+sampleidx_];
	    if ( key==QStringLiteral("volume") )
	    {
		volumefull_ = vals; realtraces_ = vals;
		orig_ = slice; proc_ = slice;
		if ( !gotproc ) processedfull_.clear();
		++texversion_;   // 三维正交切片纹理缓存失效
		gotvolume = true;
		loaded << QStringLiteral("原始体");
	    }
	    else
	    {
		processedfull_ = vals; proc_ = slice;
		++texversion_;   // 三维正交切片纹理缓存失效
		gotproc = true;
		loaded << QStringLiteral("重构体");
	    }
	    if ( !gotvolume )
	    {
		orig_ = proc_;
		attr_.assign( (size_t)ni*nx, 0.f );
		prob_.assign( (size_t)ni*nx, 0.f );
	    }
	    continue;
	}

	if ( key==QStringLiteral("horizon") )
	{
	    int w = meta.value(QStringLiteral("width")).toInt(0);
	    int h = meta.value(QStringLiteral("height")).toInt(0);
	    // 原软件 parseHorizon() 只写 times，不写 width/height；有 volume 时
	    // 直接用 ni/nx，兼容原软件文件以及本插件 v5/v6 两种写法。
	    if ( gridw_>0 && gridh_>0 )
	    {
		if ( w==gridh_ && h==gridw_ ) std::swap( w, h );
		else if ( w!=gridw_ || h!=gridh_ ) { w = gridw_; h = gridh_; }
	    }
	    if ( w<=0 || h<=0 || w*h>1000000 )
	    {
		fail( QStringLiteral("层位尺寸无效。") );
		return;
	    }
	    std::vector<double> times;
	    if ( !wbReadDoubles(raw,datastart,arrays,
		    QStringLiteral("times"),times,w*h) )
	    {
		fail( QStringLiteral("层位时间数据缺失。") );
		return;
	    }
	    horizon_ = times;
	    loaded << QStringLiteral("层位");
	    continue;
	}

	if ( key==QStringLiteral("attribute") || key==QStringLiteral("result")
	  || key==QStringLiteral("prediction") || key==QStringLiteral("truth") )
	{
	    int w = meta.value(QStringLiteral("width")).toInt(0);
	    int h = meta.value(QStringLiteral("height")).toInt(0);
	    if ( gridw_>0 && gridh_>0 )
	    {
		if ( w==gridh_ && h==gridw_ ) std::swap( w, h );
		else if ( w!=gridw_ || h!=gridh_ ) { w = gridw_; h = gridh_; }
	    }
	    if ( w<=0 || h<=0 || w*h>1000000 )
	    {
		fail( QStringLiteral("网格尺寸无效。") );
		return;
	    }
	    std::vector<float> g;
	    if ( !wbReadFloats(raw,datastart,arrays,QStringLiteral("values"),g,w*h)
	      && !wbReadFloats(raw,datastart,arrays,
			 QStringLiteral("probability"),g,w*h) )
	    {
		fail( QStringLiteral("网格数据缺失或不完整。") );
		return;
	    }
	    if ( !gotvolume )
	    {
		gridw_=w; gridh_=h;
		if ( nsamp_<1 ) nsamp_=1;
		++texversion_;   // 三维正交切片纹理缓存失效
		orig_.assign( (size_t)w*h, 0.f );
		proc_ = orig_;
	    }
	    if ( (int)g.size()!=gridw_*gridh_ )
	    {
		fail( QStringLiteral("网格尺寸与数据体不一致。") );
		return;
	    }
	    if ( key==QStringLiteral("attribute") )
	    {
		attr_ = g; attrfromfile_ = true;
		loaded << QStringLiteral("属性图");
	    }
	    else if ( key==QStringLiteral("result") )
	    {
		if ( attr_.size()!=g.size() ) attr_ = g;
		loaded << QStringLiteral("属性结果");
	    }
	    else if ( key==QStringLiteral("prediction") )
	    {
		prob_ = g; hasprob_ = true;
		loaded << QStringLiteral("断层概率");
	    }
	    else if ( key==QStringLiteral("truth") )
	    {
		truth_ = g; hastruth_ = true; truthisdemo_ = false;
		loaded << QStringLiteral("真实标签");
	    }
	}
    }

    if ( orig_.size()!=(size_t)gridw_*gridh_ || gridw_<=0 || gridh_<=0 )
    {
	fail( QStringLiteral("没有可用的数据体或网格。") );
	return;
    }
    if ( nsamp_<1 ) nsamp_=1;
    if ( sampleidx_<0 || sampleidx_>=nsamp_ ) sampleidx_ = nsamp_/2;
    if ( proc_.size()!=orig_.size() ) proc_ = orig_;
    if ( attr_.size()!=orig_.size() ) attr_.assign( orig_.size(), 0.f );
    if ( prob_.size()!=orig_.size() ) prob_.assign( orig_.size(), 0.f );
    if ( gotvolume && volumefull_.empty() ) volumefull_ = realtraces_;

    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    // 原软件打开 .swdata 时会 restoreDocument(flow)：流程节点/参数与数据一起回来。
    restoreReferenceFlow( flowhdr );
    curmid_.setUdf();
    datasource_ = gotproc ? QStringLiteral("processed")
			  : QStringLiteral("original");
    slicei_ = gridh_/2; slicex_ = gridw_/2;
    {
	const QSignalBlocker b1( samplespin_ ), b2( ilslider_ ),
			       b3( xlslider_ ), b4( timeslider_ );
	samplespin_->setRange( 0, nsamp_-1 );
	samplespin_->setValue( sampleidx_ );
	ilslider_->setRange( 0, gridh_-1 ); ilslider_->setValue( slicei_ );
	xlslider_->setRange( 0, gridw_-1 ); xlslider_->setValue( slicex_ );
	timeslider_->setRange( 0, nsamp_-1 ); timeslider_->setValue( sampleidx_ );
	illabel_->setText( il_.isEmpty() ? QString::number(slicei_)
			 : QString::number((int)il_[slicei_]) );
	xllabel_->setText( xl_.isEmpty() ? QString::number(slicex_)
			 : QString::number((int)xl_[slicex_]) );
    }
    if ( timelabel_ )
	timelabel_->setText( QStringLiteral("%1 ms")
	    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
    if ( srccombo_ )
    {
	srccombo_->setEnabled( true );
	srccombo_->setCurrentIndex( gotproc ? 1 : 0 );
    }
    if ( viewtabs_ ) viewtabs_->setCurrentIndex( TabSection );
    updateDataMeta();
    renderView();
    logMsg( QStringLiteral("已打开 .swdata：%1；网格 %2×%3，采样 %4。")
	    .arg(loaded.join(QStringLiteral("、")))
	    .arg(gridw_).arg(gridh_).arg(nsamp_) );
    setStatus( QStringLiteral("已打开 .swdata 数据") );
}


void uiGeoDevKitWorkbenchDlg::saveSwdata()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("保存 .swdata 数据"),
	QStringLiteral("地震工作台数据.swdata"),
	QStringLiteral("SWDATA (*.swdata)") );
    if ( fn.isEmpty() ) return;

    QJsonArray records;
    QList<QByteArray> chunks;
    int offset = 0;
    auto addRecord = [&records]( const QString& key,const QJsonObject& meta,
				 const QJsonObject& arrays ) {
	QJsonObject r;
	r.insert( QStringLiteral("key"), key );
	r.insert( QStringLiteral("meta"), meta );
	r.insert( QStringLiteral("arrays"), arrays );
	records.append( r );
    };

    const int ni = gridh_, nx = gridw_; // ni=Inline 数, nx=Crossline 数
    int nt = nsamp_>0 ? nsamp_ : 1;
    std::vector<float> vf;
    if ( (int)volumefull_.size()==ni*nx*nt )
	vf = volumefull_;
    else
    {
	nt = 1;
	vf = orig_;
	if ( (int)vf.size()!=ni*nx ) vf.assign( (size_t)ni*nx, 0.f );
    }
    QVector<double> il = il_, xl = xl_;
    if ( il.size()!=ni ) { il.clear(); for(int i=0;i<ni;i++) il << double(i); }
    if ( xl.size()!=nx ) { xl.clear(); for(int i=0;i<nx;i++) xl << double(i); }
    QJsonObject vm;
    vm.insert( QStringLiteral("kind"), QStringLiteral("seismic") );
    vm.insert( QStringLiteral("ni"), ni );
    vm.insert( QStringLiteral("nx"), nx );
    vm.insert( QStringLiteral("nt"), nt );
    vm.insert( QStringLiteral("il"), wbNumbers(il) );
    vm.insert( QStringLiteral("xl"), wbNumbers(xl) );
    vm.insert( QStringLiteral("dt"), dt_>0.0 ? dt_ : 1.0 );
    vm.insert( QStringLiteral("t0"), t0_ );
    QJsonObject va;
    wbAddFloats( va, chunks, offset, QStringLiteral("values"), vf );
    addRecord( QStringLiteral("volume"), vm, va );

    std::vector<float> pf;
    int pnt = nt;
    if ( (int)processedfull_.size()==ni*nx*pnt ) pf = processedfull_;
    else
    {
	pnt = nt;
	pf = proc_;
	if ( (int)pf.size()!=ni*nx ) pf.assign( (size_t)ni*nx, 0.f );
    }
    QJsonObject pm;
    pm.insert( QStringLiteral("kind"), QStringLiteral("seismic") );
    pm.insert( QStringLiteral("ni"), ni );
    pm.insert( QStringLiteral("nx"), nx );
    pm.insert( QStringLiteral("nt"), pnt );
    pm.insert( QStringLiteral("il"), wbNumbers(il) );
    pm.insert( QStringLiteral("xl"), wbNumbers(xl) );
    pm.insert( QStringLiteral("dt"), dt_>0.0 ? dt_ : 1.0 );
    pm.insert( QStringLiteral("t0"), t0_ );
    QJsonObject pa;
    wbAddFloats( pa, chunks, offset, QStringLiteral("values"), pf );
    addRecord( QStringLiteral("processed"), pm, pa );

    const size_t ngrid = (size_t)gridw_*gridh_;
    auto addGrid = [&]( const QString& key,const std::vector<float>& g,
			const QString& arrname ) {
	if ( g.size()!=ngrid ) return;
	QJsonObject m;
	m.insert( QStringLiteral("width"), gridw_ );
	m.insert( QStringLiteral("height"), gridh_ );
	QJsonObject a;
	wbAddFloats( a, chunks, offset, arrname, g );
	addRecord( key, m, a );
    };
    addGrid( QStringLiteral("attribute"), attr_, QStringLiteral("values") );
    addGrid( QStringLiteral("result"), attr_, QStringLiteral("values") );
    if ( hasprob_ ) addGrid( QStringLiteral("prediction"), prob_,
			     QStringLiteral("probability") );
    if ( hastruth_ ) addGrid( QStringLiteral("truth"), truth_,
			     QStringLiteral("values") );

    if ( horizon_.size()==ngrid )
    {
	QJsonObject hm;
	hm.insert( QStringLiteral("width"), gridw_ );
	hm.insert( QStringLiteral("height"), gridh_ );
	QJsonObject ha;
	wbAddDoubles( ha, chunks, offset, QStringLiteral("times"), horizon_ );
	addRecord( QStringLiteral("horizon"), hm, ha );
    }

    // 原软件 restoreDocument() 只接受 version 5，并按英文参数名恢复流程。
    // 因此这里写出一份「原软件可直接打开」的 flow，同时保留工作台自己的
    // 中文参数键，便于本插件读回时无损恢复界面。
    auto nodeParam = [this]( const QString& type,const QString& key,
			     const QString& def )->QString
    {
	for ( int i=0; i<nodes_.size(); i++ )
	    if ( nodes_[i].type==type )
		return nodes_[i].params.value( key, def );
	return def;
    };
    auto numOf = []( const QString& s,double def )->double
    {
	bool ok = false;
	const double v = s.toDouble(&ok);
	return ok && std::isfinite(v) ? v : def;
    };
    auto clampedNum = [&numOf]( const QString& s,double lo,double hi,double def )
    {
	return qBound( lo, numOf(s,def), hi );
    };

    QJsonObject rp;
    rp.insert( QStringLiteral("threshold"), 0.5 );
    rp.insert( QStringLiteral("basis"), QStringLiteral("db4") );
    rp.insert( QStringLiteral("level"), 4 );
    rp.insert( QStringLiteral("waveletMode"), QStringLiteral("single") );
    rp.insert( QStringLiteral("waveletBand"), QStringLiteral("D1") );
    rp.insert( QStringLiteral("waveletBands"), QStringLiteral("D1") );
    rp.insert( QStringLiteral("mapping"), QStringLiteral("auto") );
    rp.insert( QStringLiteral("inlineByte"), 189 );
    rp.insert( QStringLiteral("crosslineByte"), 193 );
    rp.insert( QStringLiteral("horizonMode"), QStringLiteral("file") );
    rp.insert( QStringLiteral("horizonTime"), 350.0 );
    rp.insert( QStringLiteral("halfWindow"), 2 );
    rp.insert( QStringLiteral("attributeKind"), QStringLiteral("amplitude") );
    rp.insert( QStringLiteral("attributeSource"), QStringLiteral("processed") );
    rp.insert( QStringLiteral("inputScale"), QStringLiteral("auto") );
    rp.insert( QStringLiteral("scaleMin"), 0.0 );
    rp.insert( QStringLiteral("scaleMax"), 1.0 );
    rp.insert( QStringLiteral("evaluationSource"), QStringLiteral("model") );
    rp.insert( QStringLiteral("unetInputSource"), QStringLiteral("workflow") );
    rp.insert( QStringLiteral("unetEpochs"), 10 );
    rp.insert( QStringLiteral("unetBatch"), 1 );
    rp.insert( QStringLiteral("unetLearningRate"), 0.0001 );
    rp.insert( QStringLiteral("unetValidation"), 20 );
    rp.insert( QStringLiteral("unetInitialization"), QStringLiteral("finetune") );
    rp.insert( QStringLiteral("unetPairing"), QStringLiteral("name") );

    const QString wmode = nodeParam( QStringLiteral("wavelet"),
	QStringLiteral("mode"), QStringLiteral("single") );
    if ( wmode==QStringLiteral("selected") || wmode==QStringLiteral("all") )
	rp.insert( QStringLiteral("waveletMode"), wmode );
    const QString wbasis = nodeParam( QStringLiteral("wavelet"),
	QStringLiteral("basis"), QStringLiteral("db4") );
    if ( wbasis!=QStringLiteral("db4") &&
	 validWaveletBasis(wbasis)==wbasis )
	rp.insert( QStringLiteral("basis"), wbasis );
    rp.insert( QStringLiteral("level"), (int)clampedNum(
	nodeParam(QStringLiteral("wavelet"),QStringLiteral("level"),QStringLiteral("4")),
	1.,8.,4.) );
    rp.insert( QStringLiteral("waveletBand"),
	nodeParam(QStringLiteral("wavelet"),QStringLiteral("band"),QStringLiteral("D1")) );
    rp.insert( QStringLiteral("waveletBands"),
	nodeParam(QStringLiteral("wavelet"),QStringLiteral("bands"),QStringLiteral("D1")) );

    const QString hdrread = nodeParam( QStringLiteral("source"),
	QStringLiteral("hdrread"), QStringLiteral("自动识别") );
    rp.insert( QStringLiteral("mapping"), hdrread==QStringLiteral("手动指定")
	? QStringLiteral("custom") : QStringLiteral("auto") );
    rp.insert( QStringLiteral("inlineByte"), (int)clampedNum(
	nodeParam(QStringLiteral("source"),QStringLiteral("inlbyte"),QStringLiteral("189")),
	1.,237.,189.) );
    rp.insert( QStringLiteral("crosslineByte"), (int)clampedNum(
	nodeParam(QStringLiteral("source"),QStringLiteral("crlbyte"),QStringLiteral("193")),
	1.,237.,193.) );

    const QString hmode = nodeParam( QStringLiteral("horizon"),
	QStringLiteral("mode"), QStringLiteral("导入层位时间") );
    rp.insert( QStringLiteral("horizonMode"), hmode==QStringLiteral("固定时间切片")
	? QStringLiteral("constant") : QStringLiteral("file") );
    rp.insert( QStringLiteral("horizonTime"), clampedNum(
	nodeParam(QStringLiteral("horizon"),QStringLiteral("time"),
	    QString::number(t0_+sampleidx_*dt_,'f',3)), 0.,100000.,350.) );

    const QString asrc = nodeParam( QStringLiteral("attributes"),
	QStringLiteral("source"), QStringLiteral("小波重构体") );
    rp.insert( QStringLiteral("attributeSource"), asrc==QStringLiteral("原始地震体")
	? QStringLiteral("original") : QStringLiteral("processed") );
    const QString akind = nodeParam( QStringLiteral("attributes"),
	QStringLiteral("attribute"), QStringLiteral("沿层振幅") );
    if ( akind==QStringLiteral("绝对振幅") || akind==QStringLiteral("平均绝对振幅") )
	rp.insert( QStringLiteral("attributeKind"), QStringLiteral("meanAbs") );
    else if ( akind==QStringLiteral("均方根振幅") )
	rp.insert( QStringLiteral("attributeKind"), QStringLiteral("rms") );
    else if ( akind==QStringLiteral("能量") || akind==QStringLiteral("窗内能量") )
	rp.insert( QStringLiteral("attributeKind"), QStringLiteral("energy") );
    else if ( akind==QStringLiteral("窗内振幅方差") )
	rp.insert( QStringLiteral("attributeKind"), QStringLiteral("variance") );
    rp.insert( QStringLiteral("halfWindow"), (int)clampedNum(
	nodeParam(QStringLiteral("attributes"),QStringLiteral("halfwindow"),QStringLiteral("2")),
	0.,64.,2.) );

    const QString unetinput = nodeParam( QStringLiteral("unet"),
	QStringLiteral("input"), QStringLiteral("使用上游沿层属性") );
    rp.insert( QStringLiteral("unetInputSource"),
	attrfromfile_ || unetinput==QStringLiteral("自行导入 PNG 数据")
	    ? QStringLiteral("files") : QStringLiteral("workflow") );
    const QString unetscale = nodeParam( QStringLiteral("unet"),
	QStringLiteral("scale"), QStringLiteral("自动映射") );
    rp.insert( QStringLiteral("inputScale"),
	unetscale==QStringLiteral("固定范围") ? QStringLiteral("fixed")
					      : QStringLiteral("auto") );
    rp.insert( QStringLiteral("scaleMin"), clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("scaleMin"),QStringLiteral("0")),
	-1e15,1e15,0.) );
    rp.insert( QStringLiteral("scaleMax"), clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("scaleMax"),QStringLiteral("1")),
	-1e15,1e15,1.) );
    rp.insert( QStringLiteral("unetEpochs"), (int)clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("epochs"),QStringLiteral("10")),
	1.,200.,10.) );
    rp.insert( QStringLiteral("unetBatch"), (int)clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("batch"),QStringLiteral("1")),
	1.,8.,1.) );
    rp.insert( QStringLiteral("unetLearningRate"), clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("lr"),QStringLiteral("0.0001")),
	0.000001,0.01,0.0001) );
    rp.insert( QStringLiteral("unetValidation"), (int)clampedNum(
	nodeParam(QStringLiteral("unet"),QStringLiteral("validation"),QStringLiteral("20")),
	0.,50.,20.) );

    const QString evalSrc = nodeParam( QStringLiteral("posterior"),
	QStringLiteral("source"), QStringLiteral("U-Net 模型") );
    if ( evalSrc==QStringLiteral("导入概率矩阵") )
	rp.insert( QStringLiteral("evaluationSource"), QStringLiteral("import") );
    else if ( evalSrc==QStringLiteral("合成演示数据") )
	rp.insert( QStringLiteral("evaluationSource"), QStringLiteral("demo") );
    const QString threshold = !nodeParam(QStringLiteral("unet"),
	    QStringLiteral("threshold"),QString()).isEmpty()
	? nodeParam(QStringLiteral("unet"),QStringLiteral("threshold"),QStringLiteral("0.5"))
	: nodeParam(QStringLiteral("confusion"),QStringLiteral("threshold"),
	    QStringLiteral("0.5"));
    rp.insert( QStringLiteral("threshold"),
	clampedNum(threshold,0.,1.,0.5) );

    QJsonArray jnodes;
    for ( int i=0; i<nodes_.size(); i++ )
    {
	QJsonObject p;
	for ( const QString& key : nodes_[i].params.keys() )
	    p.insert( key, nodes_[i].params.value(key) );

	// 原软件 nodeFields 白名单中的键（数值必须是 JSON number）。
	if ( nodes_[i].type==QStringLiteral("source") )
	{
	    p.insert( QStringLiteral("mapping"), rp.value(QStringLiteral("mapping")) );
	    p.insert( QStringLiteral("inlineByte"),
		      rp.value(QStringLiteral("inlineByte")) );
	    p.insert( QStringLiteral("crosslineByte"),
		      rp.value(QStringLiteral("crosslineByte")) );
	}
	else if ( nodes_[i].type==QStringLiteral("wavelet") )
	{
	    p.insert( QStringLiteral("level"), rp.value(QStringLiteral("level")) );
	    p.insert( QStringLiteral("waveletMode"),
		      rp.value(QStringLiteral("waveletMode")) );
	    p.insert( QStringLiteral("waveletBand"),
		      rp.value(QStringLiteral("waveletBand")) );
	    p.insert( QStringLiteral("waveletBands"),
		      rp.value(QStringLiteral("waveletBands")) );
	}
	else if ( nodes_[i].type==QStringLiteral("horizon") )
	{
	    p.insert( QStringLiteral("horizonMode"),
		      rp.value(QStringLiteral("horizonMode")) );
	    p.insert( QStringLiteral("horizonTime"),
		      rp.value(QStringLiteral("horizonTime")) );
	}
	else if ( nodes_[i].type==QStringLiteral("attributes") )
	{
	    p.insert( QStringLiteral("attributeSource"),
		      rp.value(QStringLiteral("attributeSource")) );
	    p.insert( QStringLiteral("attributeKind"),
		      rp.value(QStringLiteral("attributeKind")) );
	    p.insert( QStringLiteral("halfWindow"),
		      rp.value(QStringLiteral("halfWindow")) );
	}
	else if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    p.insert( QStringLiteral("threshold"), rp.value(QStringLiteral("threshold")) );
	    p.insert( QStringLiteral("unetInputSource"),
		      rp.value(QStringLiteral("unetInputSource")) );
	    p.insert( QStringLiteral("unetEpochs"),
		      rp.value(QStringLiteral("unetEpochs")) );
	    p.insert( QStringLiteral("unetBatch"),
		      rp.value(QStringLiteral("unetBatch")) );
	    p.insert( QStringLiteral("unetLearningRate"),
		      rp.value(QStringLiteral("unetLearningRate")) );
	    p.insert( QStringLiteral("unetValidation"),
		      rp.value(QStringLiteral("unetValidation")) );
	    p.insert( QStringLiteral("unetInitialization"),
		      rp.value(QStringLiteral("unetInitialization")) );
	    p.insert( QStringLiteral("unetPairing"),
		      rp.value(QStringLiteral("unetPairing")) );
	    p.insert( QStringLiteral("inputScale"), rp.value(QStringLiteral("inputScale")) );
	    p.insert( QStringLiteral("scaleMin"), rp.value(QStringLiteral("scaleMin")) );
	    p.insert( QStringLiteral("scaleMax"), rp.value(QStringLiteral("scaleMax")) );
	}
	else if ( nodes_[i].type==QStringLiteral("posterior")
	       || nodes_[i].type==QStringLiteral("confusion") )
	{
	    p.insert( QStringLiteral("evaluationSource"),
		      rp.value(QStringLiteral("evaluationSource")) );
	    p.insert( QStringLiteral("threshold"), rp.value(QStringLiteral("threshold")) );
	}

	QJsonObject n;
	n.insert( QStringLiteral("id"), QStringLiteral("n%1").arg(i+1) );
	n.insert( QStringLiteral("type"), nodes_[i].type );
	n.insert( QStringLiteral("parameters"), p );
	jnodes.append( n );
    }
    QJsonObject flow;
    flow.insert( QStringLiteral("format"), QStringLiteral("sihe-workflow") );
    flow.insert( QStringLiteral("version"), 5 );
    flow.insert( QStringLiteral("parameters"), rp );
    flow.insert( QStringLiteral("nodes"), jnodes );

    QJsonObject root;
    root.insert( QStringLiteral("magic"), QStringLiteral("SIHE-DATA-1") );
    root.insert( QStringLiteral("flow"), flow );
    root.insert( QStringLiteral("records"), records );
    const QByteArray header = QJsonDocument(root).toJson(QJsonDocument::Compact);

    QByteArray out;
    out.resize(4);
    const quint32 hlen = (quint32)header.size();
    uchar* p = (uchar*)out.data();
    p[0] = uchar(hlen & 0xff);
    p[1] = uchar((hlen>>8) & 0xff);
    p[2] = uchar((hlen>>16) & 0xff);
    p[3] = uchar((hlen>>24) & 0xff);
    out.append( header );
    for ( int i=0; i<chunks.size(); i++ ) out.append( chunks[i] );

    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly) )
    {
	QMessageBox::warning( this, QStringLiteral("保存失败"),
	    QStringLiteral("无法写入：%1").arg(fn) );
	return;
    }
    f.write( out );
    f.close();
    logMsg( QStringLiteral("已保存 .swdata：%1（%2 条记录，%3 字节）。")
	    .arg(fn).arg(records.size()).arg(out.size()) );
    setStatus( QStringLiteral(".swdata 已保存") );
}


void uiGeoDevKitWorkbenchDlg::showEnvironment()
{
    QDialog dlg( this );
    dlg.setWindowTitle( QStringLiteral("计算环境") );
    dlg.resize( 760, 620 );
    QVBoxLayout* l = new QVBoxLayout( &dlg );
    QLabel* intro = new QLabel( QStringLiteral(
	"两套计算后端二选一：内置 C++ 引擎（无外部依赖），或调用本机 MATLAB"
	"（需 Wavelet Toolbox 与 Deep Learning Toolbox）。"
	"两条链路吃同一份数据、输出同一套结果，可交叉验证。") );
    intro->setWordWrap( true );
    l->addWidget( intro );

    FilePath mdlbase( GetSoftwareDir(false) );
    mdlbase.add( "share" ).add( "GeoDevKit" ).add( "models" );
    FilePath realmdl( mdlbase ), phmdl( mdlbase );
    realmdl.add( "sihe_unet_real.onnx" );
    phmdl.add( "sihe_unet_placeholder.onnx" );
    const bool hasreal =
	QFileInfo(QString::fromUtf8(realmdl.fullPath().buf())).exists();
    const bool modelok = hasreal ||
	QFileInfo(QString::fromUtf8(phmdl.fullPath().buf())).exists();

    QPlainTextEdit* status = new QPlainTextEdit;
    status->setReadOnly( true );
    l->addWidget( new QLabel(QStringLiteral("环境组件")) );
    l->addWidget( status );

    QFormLayout* form = new QFormLayout;
    QComboBox* be = new QComboBox;
    be->addItems( { QStringLiteral("C++ 原生引擎"),
		    QStringLiteral("MATLAB 引擎") } );
    be->setCurrentIndex( backend_ );
    form->addRow( QStringLiteral("当前计算后端"), be );

    QLineEdit* mp = new QLineEdit( matlabExe() );
    QPushButton* mbrowse = new QPushButton( QStringLiteral("浏览…") );
    QHBoxLayout* mrow = new QHBoxLayout;
    mrow->addWidget( mp, 1 ); mrow->addWidget( mbrowse );
    form->addRow( QStringLiteral("MATLAB 程序路径"), mrow );

    QLineEdit* mm = new QLineEdit( matlabModel() );
    QPushButton* mmbrowse = new QPushButton( QStringLiteral("浏览…") );
    QHBoxLayout* mmrow = new QHBoxLayout;
    mmrow->addWidget( mm, 1 ); mmrow->addWidget( mmbrowse );
    form->addRow( QStringLiteral("U-Net 权重 (Net-portable.mat)"), mmrow );

    QLabel* scripts = new QLabel( matlabScriptDir() );
    scripts->setWordWrap( true );
    scripts->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    form->addRow( QStringLiteral("MATLAB 脚本目录"), scripts );
    l->addLayout( form );

    auto refresh = [&](){
	const QString exe = mp->text().trimmed();
	QStringList ls;
	ls << QStringLiteral("计算后端                          ").append(
	    backend_ ? QStringLiteral("MATLAB 引擎")
		     : QStringLiteral("C++ 原生（MODWT + ONNX）"));
	ls << QStringLiteral("小波核心（MODWT 4 基 / 选层重构）  ").append(
	    QStringLiteral("已内置"));
	ls << QStringLiteral("U-Net 模型（ONNX）                ").append(
	    hasreal ? QStringLiteral("真实权重已就绪")
		    : (modelok ? QStringLiteral("占位权重") : QStringLiteral("缺失")));
	ls << QStringLiteral("ONNX Runtime C++ 推理             ").append(
	    QStringLiteral("已链接"));
	ls << QStringLiteral("MATLAB 可执行文件                 ").append(
	    QFileInfo(exe).isFile() ? QStringLiteral("已找到")
				    : QStringLiteral("未找到"));
	ls << QStringLiteral("U-Net 权重（MATLAB 用）           ").append(
	    QFileInfo(mm->text().trimmed()).isFile()
		? QStringLiteral("已找到") : QStringLiteral("未找到"));
	ls << QStringLiteral("MATLAB 脚本目录                   ").append(
	    QFileInfo( matlabScriptDir() +
		       QStringLiteral("/geodevkit_wavelet.m") ).isFile()
		? QStringLiteral("已就绪") : QStringLiteral("缺失"));
	status->setPlainText( ls.join(QStringLiteral("\n")) );
    };
    refresh();

    QHBoxLayout* btns = new QHBoxLayout;
    QPushButton* apply = new QPushButton( QStringLiteral("应用并保存") );
    QPushButton* check = new QPushButton( QStringLiteral("检查计算环境") );
    check->setStyleSheet( QStringLiteral("background:#2f62bb;color:white;") );
    btns->addWidget( apply ); btns->addWidget( check );
    l->addLayout( btns );

    QObject::connect( mbrowse, &QPushButton::clicked, &dlg, [&](){
	const QString fn = QFileDialog::getOpenFileName( &dlg,
	    QStringLiteral("选择 MATLAB 可执行文件"), mp->text(),
	    QStringLiteral("matlab.exe (matlab.exe)") );
	if ( !fn.isEmpty() ) { mp->setText( fn ); refresh(); }
    } );
    QObject::connect( mmbrowse, &QPushButton::clicked, &dlg, [&](){
	const QString fn = QFileDialog::getOpenFileName( &dlg,
	    QStringLiteral("选择 Net-portable.mat"), mm->text(),
	    QStringLiteral("MATLAB 数据 (*.mat)") );
	if ( !fn.isEmpty() ) { mm->setText( fn ); refresh(); }
    } );
    QObject::connect( be, QOverload<int>::of(&QComboBox::currentIndexChanged),
	&dlg, [&](int){ refresh(); } );
    QObject::connect( apply, &QPushButton::clicked, &dlg, [&](){
	matlabexe_ = mp->text().trimmed();
	matlabmodel_ = mm->text().trimmed();
	backend_ = be->currentIndex();
	if ( backendcombo_ )
	{
	    const bool blocked = backendcombo_->blockSignals( true );
	    backendcombo_->setCurrentIndex( backend_ );
	    backendcombo_->blockSignals( blocked );
	}
	saveBackend();
	logMsg( QStringLiteral("计算环境已保存：后端=%1；MATLAB=%2；权重=%3")
	    .arg( backend_ ? QStringLiteral("MATLAB 引擎")
			   : QStringLiteral("C++ 原生") )
	    .arg( matlabexe_.isEmpty() ? QStringLiteral("(未设置)") : matlabexe_ )
	    .arg( matlabmodel_.isEmpty() ? QStringLiteral("(默认查找)") : matlabmodel_ ) );
	setStatus( backend_ ? QStringLiteral("MATLAB 引擎")
			    : QStringLiteral("C++ 原生引擎") );
	refresh();
    } );
    QObject::connect( check, &QPushButton::clicked, &dlg, [&](){
	QStringList r;
	GeoDevONNXSession sess;
	BufferString err;
	const QByteArray mf = QString::fromUtf8(
		(hasreal ? realmdl : phmdl).fullPath().buf() ).toUtf8();
	const bool unet = sess.load( mf.constData(), err ) && sess.isReady();
	r << QStringLiteral("【C++ 引擎】");
	r << QStringLiteral("  小波 MODWT · 已内置（数值验证误差 ≤ 4.8e-7）");
	r << QStringLiteral("  U-Net 推理 · %1").arg(
		unet ? QStringLiteral("通过（ONNX Runtime 会话创建成功）")
		     : QString::fromUtf8(QByteArray(err.buf())) );
	r << QStringLiteral("【MATLAB 引擎】");
	const QString exe = mp->text().trimmed();
	if ( !QFileInfo(exe).isFile() )
	    r << QStringLiteral("  未找到 matlab.exe，请先指定路径。");
	else
	{
	    status->setPlainText( r.join(QStringLiteral("\n")) +
		QStringLiteral("\n  正在自检 MATLAB（首次启动约 10-20 秒）…") );
	    GeoDevMatlabBridge mb;
	    mb.setExecutable( exe.toLocal8Bit().constData() );
	    mb.setScriptDir( matlabScriptDir().toLocal8Bit().constData() );
	    BufferString rep, merr;
	    QApplication::setOverrideCursor( Qt::WaitCursor );
	    const bool ok = mb.selfTest(
		mm->text().trimmed().toLocal8Bit().constData(), rep, merr );
	    QApplication::restoreOverrideCursor();
	    r << QStringLiteral("  自检%1").arg(
		ok ? QStringLiteral("通过") : QStringLiteral("未通过") );
	    const QString txt = QString::fromLocal8Bit( rep.buf() ).trimmed();
	    if ( !txt.isEmpty() ) r << txt;
	    if ( !ok && !merr.isEmpty() )
		r << QString::fromUtf8(merr.buf());
	    logMsg( QStringLiteral("MATLAB 自检%1").arg(
		ok ? QStringLiteral("通过") : QStringLiteral("未通过")) );
	}
	status->setPlainText( r.join(QStringLiteral("\n")) );
    } );

    QPushButton* close = new QPushButton( QStringLiteral("关闭") );
    l->addWidget( close );
    QObject::connect( close, &QPushButton::clicked, &dlg, [&](){ dlg.accept(); } );

    dlg.exec();
    matlabpath_ = nullptr;
}
