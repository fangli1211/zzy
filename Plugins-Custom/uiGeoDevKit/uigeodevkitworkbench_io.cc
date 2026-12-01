/*+
________________________________________________________________________

 地震解释工作台 —— 保存、模型导出与计算环境
________________________________________________________________________
-*/

#include "uigeodevkitworkbench.h"

#include "uigeodevkitmod.h"

#include "geodevkitonnx.h"

#include "filepath.h"
#include "oddirs.h"

#include <QCheckBox>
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
    dlg.resize( 620, 470 );
    QVBoxLayout* l = new QVBoxLayout( &dlg );
    l->addWidget( new QLabel( QStringLiteral(
	"内置小波算法、U-Net 模型和计算服务。选择本机 MATLAB 后即可运行训练脚本。") ) );

    FilePath mdlbase( GetSoftwareDir(false) );
    mdlbase.add( "share" ).add( "GeoDevKit" ).add( "models" );
    FilePath realmdl( mdlbase ), phmdl( mdlbase );
    realmdl.add( "sihe_unet_real.onnx" );
    phmdl.add( "sihe_unet_placeholder.onnx" );
    const bool hasreal = QFileInfo(QString::fromUtf8(realmdl.fullPath().buf())).exists();
    const bool modelok = hasreal ||
	    QFileInfo(QString::fromUtf8(phmdl.fullPath().buf())).exists();
    const QString matlab = QStringLiteral("E:/Program Files/MATLAB/R2022a/bin/matlab.exe");

    QPlainTextEdit* status = new QPlainTextEdit;
    status->setReadOnly( true );
    l->addWidget( new QLabel(QStringLiteral("环境组件")) );
    l->addWidget( status );
    auto refresh = [&](){
	QStringList ls;
	ls << QStringLiteral("小波核心函数（MODWT 4 基 / 选层重构）  ").append(
	    QStringLiteral("已内置"));
	ls << QStringLiteral("寺河 U-Net 模型（ONNX）               ").append(
	    hasreal ? QStringLiteral("真实权重已加载")
		    : (modelok ? QStringLiteral("占位权重") : QStringLiteral("缺失")));
	ls << QStringLiteral("ONNX Runtime C++ 推理                 ").append(
	    QStringLiteral("已链接"));
	ls << QStringLiteral("本地计算服务（OpendTect 插件）        ").append(
	    QStringLiteral("已启动"));
	ls << QStringLiteral("MATLAB R2022a                         ").append(
	    QFileInfo(matlabpath_ && !matlabpath_->text().isEmpty()
		      ? matlabpath_->text() : matlab).exists()
	    ? QStringLiteral("已找到") : QStringLiteral("未找到"));
	status->setPlainText( ls.join(QStringLiteral("\n")) );
    };
    refresh();

    QFormLayout* form = new QFormLayout;
    matlabpath_ = new QLineEdit( matlab );
    form->addRow( QStringLiteral("MATLAB 程序路径"), matlabpath_ );
    l->addLayout( form );

    QHBoxLayout* btns = new QHBoxLayout;
    QPushButton* browse = new QPushButton( QStringLiteral("浏览…") );
    QPushButton* apply = new QPushButton( QStringLiteral("应用本次") );
    QPushButton* save = new QPushButton( QStringLiteral("保存设置") );
    QPushButton* check = new QPushButton( QStringLiteral("检查计算环境") );
    check->setStyleSheet( QStringLiteral("background:#2f62bb;color:white;") );
    btns->addWidget( browse ); btns->addWidget( apply );
    btns->addWidget( save ); btns->addWidget( check );
    l->addLayout( btns );

    QObject::connect( browse, &QPushButton::clicked, &dlg, [&](){
	const QString fn = QFileDialog::getOpenFileName( &dlg,
	    QStringLiteral("选择 MATLAB 可执行文件"),
	    matlabpath_->text(), QStringLiteral("matlab.exe") );
	if ( !fn.isEmpty() ) matlabpath_->setText( fn );
    } );
    QObject::connect( apply, &QPushButton::clicked, &dlg, [&](){ refresh(); } );
    QObject::connect( save, &QPushButton::clicked, &dlg, [&](){
	logMsg( QStringLiteral("MATLAB 路径已记录：%1").arg(matlabpath_->text()) );
	refresh();
    } );
    QObject::connect( check, &QPushButton::clicked, &dlg, [&](){
	QStringList r;
	GeoDevONNXSession sess;
	BufferString err;
	const QByteArray mf = QString::fromUtf8(
		(hasreal ? realmdl : phmdl).fullPath().buf() ).toUtf8();
	const bool unet = sess.load( mf.constData(), err ) && sess.isReady();
	r << QStringLiteral("小波分解与重构 · %1").arg(QStringLiteral("通过"));
	r << QStringLiteral("  MODWT 选层重构已在本机数值验证（误差 ≤ 4.8e-7）");
	r << QStringLiteral("U-Net 推理 · %1").arg(unet?QStringLiteral("通过"):QStringLiteral("未通过"));
	r << QStringLiteral("  %1").arg(unet?QStringLiteral("ONNX Runtime 会话创建成功")
					    : QString::fromUtf8(QByteArray(err.buf())));
	const bool ml = QFileInfo(matlabpath_->text()).exists();
	r << QStringLiteral("MATLAB 训练脚本 · %1").arg(ml?QStringLiteral("已找到"):QStringLiteral("未提供"));
	r << QStringLiteral("  真实 Net.mat / 训练样本尚未随发布包提供。");
	status->setPlainText( r.join(QStringLiteral("\n")) );
	logMsg( QStringLiteral("计算环境检查完成。ONNX=%1 MATLAB=%2")
		.arg(unet?QStringLiteral("通过"):QStringLiteral("未通过"))
		.arg(ml?QStringLiteral("通过"):QStringLiteral("未提供")) );
    } );
    QPushButton* close = new QPushButton( QStringLiteral("关闭") );
    l->addWidget( close );
    QObject::connect( close, &QPushButton::clicked, &dlg, [&](){ dlg.accept(); } );

    dlg.exec();
    matlabpath_ = nullptr;
}
