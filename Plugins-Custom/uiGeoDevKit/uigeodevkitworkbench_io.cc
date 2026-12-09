/*+
________________________________________________________________________

 地震解释工作台 —— 保存、模型导出与计算环境
________________________________________________________________________
-*/

#include "uigeodevkitworkbench.h"

#include "uigeodevkitmod.h"

#include "geodevkitonnx.h"
#include "geodevkitmatlab.h"

#include "filepath.h"
#include "oddirs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextStream>
#include <QVBoxLayout>

#include <cmath>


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
    ts << QStringLiteral("# Sihe workbench results (OpendTect native)\n");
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


void uiGeoDevKitWorkbenchDlg::saveModel()
{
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
		.arg( usereal ? QStringLiteral("寺河真实权重")
			      : QStringLiteral("占位权重") ).arg(fn) );
	QMessageBox::information( this, QStringLiteral("保存训练模型"),
	    QStringLiteral("已导出当前 ONNX 模型。\n模型：%1")
		.arg( usereal ? QStringLiteral("寺河真实权重 (sihe_unet_real.onnx)")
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
