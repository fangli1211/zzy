/*+
________________________________________________________________________

 Fomo 波场正演向导 —— 实现

 布局：左侧参数（网格/震源/接收器/边界/速度模型），
       右侧炮记录灰度预览 + 运行日志；底部进度条与按钮。
 计算：GeoDevJuliaBridge 启动外部 Julia 跑 Fomo.acoustic2d /
       Fomo.elastic2d，结果 f32 回读后渲染为 QImage 灰度图。
________________________________________________________________________
-*/

#include "uigeodevkitfomo.h"
#include "uigeodevkitlelmodel.h"
#include "geodevkitlelmodel.h"
#include "geodevkitjulia.h"

#include "oddirs.h"
#include "filepath.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGraphicsItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QAction>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QTextStream>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <QApplication>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>


static uiGeoDevKitFomoDlg* thedlg = nullptr;


static QString defaultScriptDir()
{
    FilePath fp( GetSoftwareDir(false) );
    fp.add( "share" ).add( "GeoDevKit" ).add( "julia" );
    return QString::fromUtf8( fp.fullPath().buf() );
}


static QString defaultJuliaExe()
{
    const QByteArray env = qgetenv( "JULIA_EXE" );
    if ( !env.isEmpty() ) return QString::fromLocal8Bit( env.constData() );
    const QString d = QStringLiteral("E:/julia-1.11.7/bin/julia.exe");
    if ( QFileInfo(d).isFile() ) return d;
    std::vector<std::string> cands;
    GeoDevJuliaBridge::candidates( cands );
    return cands.empty() ? QString() : QString::fromLocal8Bit(cands[0].c_str());
}


static QString defaultDepot()
{
    const QByteArray env = qgetenv( "JULIA_DEPOT_PATH" );
    if ( !env.isEmpty() ) return QString::fromLocal8Bit( env.constData() );
    return QFileInfo(QStringLiteral("E:/JuliaDepot")).isDir()
	 ? QStringLiteral("E:/JuliaDepot") : QString();
}


uiGeoDevKitFomoDlg::uiGeoDevKitFomoDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("Fomo 波场正演 · 声波 / 弹性波（Julia / CUDA）") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    buildUI();
    connectSignals();
    restoreSettings();
    sourcecols_ = QVector<int>{ sx_->value() };
    sourcerows_ = QVector<int>{ sz_->value() };
    waveModeChanged();
    vsSourceChanged();
    modelChanged();
    buildModel();
    buildVSModel();
}


uiGeoDevKitFomoDlg::~uiGeoDevKitFomoDlg()
{
}


void uiGeoDevKitFomoDlg::showDlg()
{
    if ( !thedlg )
    {
	thedlg = new uiGeoDevKitFomoDlg;
	thedlg->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( thedlg, &QObject::destroyed,
			  [](QObject*){ thedlg = nullptr; } );
    }
    thedlg->show();
    thedlg->raise();
    thedlg->activateWindow();

    // 自动验收：OD_GEODEVKIT_FOMO_AUTO=<截图目录> 时延迟跑一遍默认正演，
    // 完成后把整个对话框截图写到该目录，便于无人值守复核。
    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_FOMO_AUTO" );
    if ( !autoenv.isEmpty() )
	QTimer::singleShot( 1500, thedlg, [autoenv](){
	    if ( !thedlg ) return;
	    if ( qgetenv("OD_GEODEVKIT_FOMO_ELASTIC")=="1" )
	    {
		thedlg->wavecombo_->setCurrentIndex( 1 );
		thedlg->buildModel();
	    }
	    if ( qgetenv("OD_GEODEVKIT_FOMO_COMP")=="1" )
		thedlg->compcombo_->setCurrentIndex( 1 );
	    thedlg->runForward();
	    const QString dir = QString::fromLocal8Bit( autoenv.constData() );
	    QDir().mkpath( dir );
	    const QString png = dir + QStringLiteral("/fomo_result.png");
	    thedlg->grab().save( png );
	    QFile f( dir + QStringLiteral("/fomo_result.txt") );
	    if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
	    {
		QTextStream ts( &f );
		ts << QStringLiteral("wave=%1\ncomponent=%2\nnrec=%3\nnt=%4\nsamples=%5\n")
		      .arg(thedlg->isElastic()?QStringLiteral("elastic"):QStringLiteral("acoustic"))
		      .arg(thedlg->isElastic()
			   ? (thedlg->compcombo_->currentIndex()==1
			      ? QStringLiteral("vx") : QStringLiteral("vz"))
			   : QStringLiteral("p"))
		      .arg(thedlg->nrec_).arg(thedlg->ntout_)
		      .arg((int)thedlg->seis_.size());
		if ( !thedlg->seis_.empty() )
		{
		    float mx=0.f;
		    for ( float v : thedlg->seis_ ) mx = std::max(mx,std::fabs(v));
		    ts << QStringLiteral("maxabs=%1\n").arg(mx,0,'g',8);
		}
	    }
	} );
}


void uiGeoDevKitFomoDlg::log( const QString& msg )
{
    logfld_->appendPlainText( msg );
}


void uiGeoDevKitFomoDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* brand = new QLabel( QStringLiteral("∿") );
    brand->setStyleSheet( QStringLiteral(
	"font-size:24px;color:#2f62bb;background:#eaf1fc;border-radius:9px;"
	"padding:4px 12px;" ) );
    QLabel* title = new QLabel( QStringLiteral("Fomo 波场正演 · 2D 声波 / 弹性波有限差分") );
    title->setStyleSheet( QStringLiteral("font-size:18px;font-weight:600;") );
    hdr->addWidget( brand ); hdr->addWidget( title ); hdr->addStretch( 1 );
    QPushButton* envbtn = new QPushButton( QStringLiteral("环境自检") );
    hdr->addWidget( envbtn );
    root->addLayout( hdr );

    QSplitter* split = new QSplitter( Qt::Horizontal );

    //---- left: parameters ------------------------------------------------
    QWidget* left = new QWidget;
    QVBoxLayout* ll = new QVBoxLayout( left );

    QGroupBox* envgrp = new QGroupBox( QStringLiteral("计算环境") );
    QFormLayout* el = new QFormLayout( envgrp );
    juliaexe_ = new QLineEdit;
    depot_ = new QLineEdit;
    scriptdir_ = new QLineEdit;
    el->addRow( QStringLiteral("Julia:"), juliaexe_ );
    el->addRow( QStringLiteral("Depot:"), depot_ );
    el->addRow( QStringLiteral("脚本目录:"), scriptdir_ );
    ll->addWidget( envgrp );

    QGroupBox* gridgrp = new QGroupBox( QStringLiteral("波型 / 网格与震源") );
    QFormLayout* gl = new QFormLayout( gridgrp );
    wavecombo_ = new QComboBox;
    wavecombo_->addItems( { QStringLiteral("声波 (P)"),
			     QStringLiteral("弹性波 (P-S)") } );
    vpratio_ = new QDoubleSpinBox; vpratio_->setRange(1.01,3.0);
    vpratio_->setDecimals(2); vpratio_->setValue(1.73);
    vsconst_ = new QDoubleSpinBox; vsconst_->setRange(50,8000);
    vsconst_->setDecimals(0); vsconst_->setValue(1100);
    gl->addRow( QStringLiteral("波型:"), wavecombo_ );
    nx_ = new QSpinBox; nx_->setRange(16,1024); nx_->setValue(120);
    nz_ = new QSpinBox; nz_->setRange(16,1024); nz_->setValue(100);
    dx_ = new QDoubleSpinBox; dx_->setRange(0.1,1000); dx_->setValue(10); dx_->setDecimals(2);
    dt_ = new QDoubleSpinBox; dt_->setDecimals(6); dt_->setRange(0.00001,0.1); dt_->setValue(0.001);
    nt_ = new QSpinBox; nt_->setRange(10,20000); nt_->setValue(300);
    f0_ = new QDoubleSpinBox; f0_->setRange(1,200); f0_->setValue(15); f0_->setDecimals(1);
    sx_ = new QSpinBox; sx_->setRange(0,1024); sx_->setValue(60);
    sz_ = new QSpinBox; sz_->setRange(0,1024); sz_->setValue(10);
    gl->addRow( QStringLiteral("nx（横向）:"), nx_ );
    gl->addRow( QStringLiteral("nz（纵向）:"), nz_ );
    gl->addRow( QStringLiteral("dx (m):"), dx_ );
    gl->addRow( QStringLiteral("dt (s):"), dt_ );
    gl->addRow( QStringLiteral("nt:"), nt_ );
    gl->addRow( QStringLiteral("主频 f0 (Hz):"), f0_ );
    gl->addRow( QStringLiteral("震源 sx:"), sx_ );
    gl->addRow( QStringLiteral("震源 sz:"), sz_ );
    ll->addWidget( gridgrp );

    QGroupBox* rcvgrp = new QGroupBox( QStringLiteral("接收器排列") );
    QFormLayout* rl = new QFormLayout( rcvgrp );
    rx0_ = new QSpinBox; rx0_->setRange(0,1024); rx0_->setValue(1);
    rx1_ = new QSpinBox; rx1_->setRange(0,1024); rx1_->setValue(119);
    rxstep_ = new QSpinBox; rxstep_->setRange(1,1024); rxstep_->setValue(4);
    rz_ = new QSpinBox; rz_->setRange(0,1024); rz_->setValue(10);
    nbc_ = new QSpinBox; nbc_->setRange(0,200); nbc_->setValue(20);
    fdorder_ = new QSpinBox; fdorder_->setRange(2,16); fdorder_->setValue(4);
    boundary_ = new QComboBox;
    boundary_->addItems( { QStringLiteral("habc"), QStringLiteral("sponge") } );
    rl->addRow( QStringLiteral("rx 起点:"), rx0_ );
    rl->addRow( QStringLiteral("rx 终点:"), rx1_ );
    rl->addRow( QStringLiteral("rx 步长:"), rxstep_ );
    rl->addRow( QStringLiteral("rz:"), rz_ );
    rl->addRow( QStringLiteral("吸收边界 nbc:"), nbc_ );
    rl->addRow( QStringLiteral("差分阶数:"), fdorder_ );
    rl->addRow( QStringLiteral("边界类型:"), boundary_ );
    ll->addWidget( rcvgrp );

    QGroupBox* velgrp = new QGroupBox( QStringLiteral("速度模型") );
    QFormLayout* vl = new QFormLayout( velgrp );
    modelcombo_ = new QComboBox;
    modelcombo_->addItems( { QStringLiteral("两层模型"),
			     QStringLiteral("均匀模型"),
			     QStringLiteral("线性梯度"),
			     QStringLiteral("自定义 f32 文件"),
			     QStringLiteral("画图建模（层状）") } );
    vtop_ = new QDoubleSpinBox; vtop_->setRange(100,15000); vtop_->setValue(2000);
    vbot_ = new QDoubleSpinBox; vbot_->setRange(100,15000); vbot_->setValue(3000);
    vlayer_ = new QSpinBox; vlayer_->setRange(1,1024); vlayer_->setValue(50);
    freesurf_ = new QCheckBox( QStringLiteral("顶层设为自由表面 (vp=0)") );
    freesurf_->setChecked( true );
    modelfile_ = new QLineEdit;
    QPushButton* pickmodel = new QPushButton( QStringLiteral("选择…") );
    QHBoxLayout* mfl = new QHBoxLayout;
    mfl->addWidget( modelfile_,1 ); mfl->addWidget( pickmodel );
    QPushButton* paintbtn = new QPushButton( QStringLiteral("打开画图建模器…") );
    paintbtn->setStyleSheet( QStringLiteral(
	"background:#e8f1e4;color:#27603a;border-color:#9cc6a5;" ) );
    vl->addRow( QStringLiteral("模型类型:"), modelcombo_ );
    vl->addRow( QStringLiteral("上层速度 (m/s):"), vtop_ );
    vl->addRow( QStringLiteral("下层速度 (m/s):"), vbot_ );
    vl->addRow( QStringLiteral("界面深度 (格):"), vlayer_ );
    vl->addRow( freesurf_ );
    vl->addRow( QStringLiteral("f32 文件:"), mfl );
    vl->addRow( paintbtn );
    ll->addWidget( velgrp );

    // S 波速度：弹性波模式才启用
    QGroupBox* elastgrp = new QGroupBox( QStringLiteral("弹性波参数 · Vs 模型") );
    QFormLayout* el2 = new QFormLayout( elastgrp );
    vscombo_ = new QComboBox;
    vscombo_->addItems( { QStringLiteral("Vp/Vs 比生成"),
			  QStringLiteral("常数 Vs"),
			  QStringLiteral("读取 vs.f32"),
			  QStringLiteral("画图建模器每层 Vs") } );
    vsfile_ = new QLineEdit;
    QPushButton* pickvs = new QPushButton( QStringLiteral("选择…") );
    pickvs->setObjectName( QStringLiteral("pickvsbtn") );
    QHBoxLayout* vfl = new QHBoxLayout;
    vfl->addWidget( vsfile_,1 ); vfl->addWidget( pickvs );
    el2->addRow( QStringLiteral("Vs 来源:"), vscombo_ );
    el2->addRow( QStringLiteral("Vp/Vs:"), vpratio_ );
    el2->addRow( QStringLiteral("常数 Vs (m/s):"), vsconst_ );
    el2->addRow( QStringLiteral("vs.f32 文件:"), vfl );
    ll->addWidget( elastgrp );

    ll->addStretch( 1 );
    QPushButton* buildbtn = new QPushButton( QStringLiteral("生成速度模型") );
    ll->addWidget( buildbtn );
    split->addWidget( left );

    //---- right: preview + log --------------------------------------------
    QWidget* right = new QWidget;
    QVBoxLayout* rl2 = new QVBoxLayout( right );
    QHBoxLayout* vhdr = new QHBoxLayout;
    QLabel* vtitle = new QLabel( QStringLiteral("炮记录预览（横轴：道号，纵轴：时间）") );
    vtitle->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    compcombo_ = new QComboBox;
    compcombo_->addItems( { QStringLiteral("Vz（垂直分量）"),
			       QStringLiteral("Vx（水平分量）") } );
    vhdr->addWidget( vtitle ); vhdr->addStretch(1); vhdr->addWidget( compcombo_ );
    rl2->addLayout( vhdr );
    scene_ = new QGraphicsScene( this );
    view_ = new QGraphicsView( scene_ );
    view_->setRenderHint( QPainter::Antialiasing, false );
    view_->setMinimumHeight( 380 );
    view_->setStyleSheet( QStringLiteral("background:#101418;") );
    rl2->addWidget( view_, 1 );
    infolbl_ = new QLabel( QStringLiteral("尚未运行正演") );
    infolbl_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    rl2->addWidget( infolbl_ );
    QLabel* ltitle = new QLabel( QStringLiteral("运行日志") );
    ltitle->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    rl2->addWidget( ltitle );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 150 );
    rl2->addWidget( logfld_ );
    split->addWidget( right );
    split->setStretchFactor( 0, 0 );
    split->setStretchFactor( 1, 1 );
    root->addWidget( split, 1 );

    //---- bottom ----------------------------------------------------------
    QHBoxLayout* bot = new QHBoxLayout;
    prog_ = new QProgressBar;
    prog_->setRange( 0, 100 ); prog_->setValue( 0 );
    runbtn_ = new QPushButton( QStringLiteral("▶ 运行正演") );
    runbtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;font-weight:600;" ) );
    QPushButton* savebtn = new QPushButton( QStringLiteral("保存炮记录 ▾") );
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    bot->addWidget( prog_,1 ); bot->addWidget( runbtn_ );
    bot->addWidget( savebtn ); bot->addWidget( closebtn );
    root->addLayout( bot );

    QObject::connect( closebtn, &QPushButton::clicked, this, &QDialog::close );
    QObject::connect( envbtn, &QPushButton::clicked, this, [this](){ envCheck(); } );
    QObject::connect( buildbtn, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::buildModel );
    QObject::connect( modelcombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ modelChanged(); buildModel(); } );
    QObject::connect( wavecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ waveModeChanged(); buildModel(); } );
    QObject::connect( compcombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ renderSeis(); } );
    QObject::connect( vscombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ vsSourceChanged(); buildVSModel(); } );
    QObject::connect( vpratio_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ if (vscombo_->currentIndex()==0) buildVSModel(); } );
    QObject::connect( vsconst_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ if (vscombo_->currentIndex()==1) buildVSModel(); } );
    QObject::connect( pickvs, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::loadVSFile );
    QObject::connect( pickmodel, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::loadModelFile );
    QObject::connect( paintbtn, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::openModelPainter );
    QObject::connect( runbtn_, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::runForward );
    QObject::connect( sx_, QOverload<int>::of(&QSpinBox::valueChanged), this,
		      [this](int v){
			  if ( sourcecols_.isEmpty() ) sourcecols_ += v;
			  else sourcecols_[0] = v; } );
    QObject::connect( sz_, QOverload<int>::of(&QSpinBox::valueChanged), this,
		      [this](int v){
			  if ( sourcerows_.isEmpty() ) sourcerows_ += v;
			  else sourcerows_[0] = v; } );

    QMenu* savemenu = new QMenu( savebtn );
    QAction* a1 = savemenu->addAction( QStringLiteral("导出炮记录 f32…") );
    QAction* a2 = savemenu->addAction( QStringLiteral("导出炮记录 PNG…") );
    savebtn->setMenu( savemenu );
    QObject::connect( a1, &QAction::triggered, this, &uiGeoDevKitFomoDlg::saveSeis );
    QObject::connect( a2, &QAction::triggered, this, &uiGeoDevKitFomoDlg::saveImage );
}


void uiGeoDevKitFomoDlg::connectSignals()
{
    // Placeholder: signal wiring done in buildUI to keep Qt parent ownership.
}


void uiGeoDevKitFomoDlg::restoreSettings()
{
    QSettings s( QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    juliaexe_->setText( s.value(QStringLiteral("fomoJulia"),
			defaultJuliaExe()).toString() );
    depot_->setText( s.value(QStringLiteral("fomoDepot"),
			defaultDepot()).toString() );
    scriptdir_->setText( s.value(QStringLiteral("fomoScriptDir"),
			defaultScriptDir()).toString() );
}


void uiGeoDevKitFomoDlg::saveSettings()
{
    QSettings s( QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    s.setValue( QStringLiteral("fomoJulia"), juliaexe_->text() );
    s.setValue( QStringLiteral("fomoDepot"), depot_->text() );
    s.setValue( QStringLiteral("fomoScriptDir"), scriptdir_->text() );
}


bool uiGeoDevKitFomoDlg::isElastic() const
{
    return wavecombo_ && wavecombo_->currentIndex()==1;
}


void uiGeoDevKitFomoDlg::waveModeChanged()
{
    const bool el = isElastic();
    compcombo_->setEnabled( el );
    vscombo_->setEnabled( el );
    vsSourceChanged();
    if ( el )
	log( QStringLiteral("已切换为弹性波：Fomo.elastic2d，输出 Vx/Vz 双分量，"
			    "Vs 由下方参数决定。") );
    else
	log( QStringLiteral("已切换为声波：Fomo.acoustic2d，输出压力记录。") );
}


void uiGeoDevKitFomoDlg::vsSourceChanged()
{
    const bool el = isElastic();
    const int src = vscombo_ ? vscombo_->currentIndex() : 0;
    vpratio_->setEnabled( el && src==0 );
    vsconst_->setEnabled( el && src==1 );
    vsfile_->setEnabled( el && src==2 );
    if ( auto* btn = findChild<QPushButton*>( QStringLiteral("pickvsbtn") ) )
	btn->setEnabled( el && src==2 );
}


void uiGeoDevKitFomoDlg::loadVSFile()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("选择 S 波速度模型 f32"), QString(),
	QStringLiteral("Float32 模型 (*.f32 *.bin);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;
    vsfile_->setText( fn );
    buildVSModel();
}


void uiGeoDevKitFomoDlg::buildVSModel()
{
    const int nx = nx_->value(), nz = nz_->value();
    if ( !isElastic() )
    {
	vs_.clear();
	return;
    }
    if ( (int)vs_.size()==nx*nz && vscombo_->currentIndex()==3 )
	return;  // 画图建模器已逐层给出 Vs

    const int src = vscombo_->currentIndex();
    if ( src==2 )
    {
	const QString fn = vsfile_->text();
	QFile f( fn );
	if ( fn.isEmpty() || !f.open(QIODevice::ReadOnly) )
	{
	    log( QStringLiteral("未选择有效的 vs.f32，暂用 Vp/Vs 比生成。") );
	}
	else
	{
	    const QByteArray d = f.readAll();
	    if ( (size_t)d.size()>=(size_t)nx*nz*sizeof(float) )
	    {
		vs_.resize( (size_t)nx*nz );
		std::memcpy( vs_.data(), d.constData(), nx*nz*sizeof(float) );
		for ( float& v : vs_ ) v = std::max( 1.f, v );
		return;
	    }
	    log( QStringLiteral("vs.f32 文件偏小，暂用 Vp/Vs 比生成。") );
	}
    }

    vs_.resize( (size_t)nx*nz );
    if ( src==1 )
    {
	const float c = (float)vsconst_->value();
	std::fill( vs_.begin(), vs_.end(), c );
	log( QStringLiteral("Vs 模型：常数 %1 m/s").arg((int)c) );
    }
    else
    {
	const float r = std::max( 1.01f, (float)vpratio_->value() );
	for ( size_t i=0; i<vs_.size(); i++ )
	    vs_[i] = std::max( 1.f, vp_[i]/r );
	log( QStringLiteral("Vs 模型：由 Vp/%1 生成，范围 %2–%3 m/s")
	     .arg(r,0,'f',2)
	     .arg((int)*std::min_element(vs_.begin(),vs_.end()))
	     .arg((int)*std::max_element(vs_.begin(),vs_.end())) );
    }
}


void uiGeoDevKitFomoDlg::modelChanged()
{
    const int m = modelcombo_->currentIndex();
    const bool custom = (m==3);
    const bool painted = (m==4);
    const bool layered = (m==0);
    vbot_->setEnabled( layered );
    vlayer_->setEnabled( layered );
    modelfile_->setEnabled( custom );
    freesurf_->setEnabled( !custom && !painted );
}


void uiGeoDevKitFomoDlg::loadModelFile()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("选择速度模型 f32"), QString(),
	QStringLiteral("Float32 模型 (*.f32 *.bin);;所有文件 (*)") );
    if ( !fn.isEmpty() ) modelfile_->setText( fn );
}


void uiGeoDevKitFomoDlg::openModelPainter()
{
    if ( !painter_ )
    {
	painter_ = new uiGeoDevKitVelModelDlg( this );
	painter_->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( painter_, &QObject::destroyed,
			  this, [this](){ painter_ = nullptr; } );
	painter_->setApplyCallback(
	    [this]( const std::vector<float>& vp, const std::vector<float>& vs,
		    const std::vector<float>& rho,
		    int nx, int nz, double dx,
		    const QVector<int>& scols, const QVector<int>& srows )
	    {
		vp_ = vp;
		vs_ = vs;
		rho_ = rho;
		nx_->setValue( nx );
		nz_->setValue( nz );
		dx_->setValue( dx );
		sourcecols_ = scols;
		sourcerows_ = srows;
		if ( !scols.isEmpty() ) sx_->setValue( scols.value(0) );
		if ( !srows.isEmpty() ) sz_->setValue( srows.value(0) );
		QSignalBlocker bvs( vscombo_ );
		vscombo_->setCurrentIndex( 3 );  // 每层 Vs 来自画图建模器
		modelcombo_->setCurrentIndex( 4 );  // 触发 buildModel：保留已填 vp_/vs_/rho_
		buildVSModel();
		log( QStringLiteral("已采用画图模型：%1×%2，速度 %3–%4 m/s，震源 %5 个")
		     .arg(nx).arg(nz)
		     .arg(*std::min_element(vp.begin(),vp.end()),0,'f',0)
		     .arg(*std::max_element(vp.begin(),vp.end()),0,'f',0)
		     .arg(scols.size()) );
		log( QStringLiteral("提示：Fomo 正演为等间距网格，纵向步长同 dx；"
		     "画图器的 dz 只用于截面坐标标注。") );
	    } );
    }
    painter_->setGrid( nx_->value(), nz_->value(),
		       dx_->value(), dx_->value() );
    painter_->show();
    painter_->raise();
    painter_->activateWindow();
}


void uiGeoDevKitFomoDlg::buildModel()
{
    const int nx = nx_->value(), nz = nz_->value();

    const int m = modelcombo_->currentIndex();
    if ( m==4 )
    {
	// 画图层状模型：vp_ / rho_ 已由画图对话框填入（含自定义密度与断层错断）。
	// 注意：不能在这里重置 rho_，否则会冲掉用户自定义的每层密度。
	if ( (int)vp_.size()!=nx*nz || (int)rho_.size()!=nx*nz )
	{
	    vp_.assign( (size_t)nx*nz, 2000.f );
	    rho_.assign( (size_t)nx*nz, 2000.f );
	    log( QStringLiteral("画图模型尺寸与当前网格不符，已用均匀模型占位。") );
	}
	buildVSModel();
	return;
    }

    vp_.assign( (size_t)nx*nz, 2000.f );
    rho_.assign( (size_t)nx*nz, 2000.f );

    if ( m==3 )
    {
	const QString fn = modelfile_->text();
	if ( fn.isEmpty() || !QFileInfo(fn).isFile() )
	{
	    log( QStringLiteral("未选择有效的自定义 f32 文件，使用默认均匀模型。") );
	    return;
	}
	QFile f( fn );
	if ( f.open(QIODevice::ReadOnly) )
	{
	    const QByteArray d = f.readAll();
	    if ( (size_t)d.size() >= (size_t)nx*nz*sizeof(float) )
		std::memcpy( vp_.data(), d.constData(), nx*nz*sizeof(float) );
	    else
		log( QStringLiteral("自定义模型文件偏小，使用默认均匀模型。") );
	}
	buildVSModel();
	return;
    }

    const float vtop = (float)vtop_->value();
    const float vbot = (float)vbot_->value();
    const int layer = std::max(1,std::min(nz-1,vlayer_->value()));
    for ( int j=0; j<nz; j++ )
    {
	float v;
	if ( m==0 ) v = (j<layer) ? vtop : vbot;
	else if ( m==1 ) v = vtop;
	else v = vtop + (vbot-vtop)*(float)j/(float)std::max(1,nz-1);
	for ( int i=0; i<nx; i++ )
	{
	    vp_[(size_t)j*nx+i] = v;
	    rho_[(size_t)j*nx+i] = 1000.f + 0.32f*v;  // Gardner 近似
	}
    }
    log( QStringLiteral("已生成 %1×%2 速度模型（%3，v=%4→%5 m/s）")
	 .arg(nx).arg(nz)
	 .arg(modelcombo_->currentText())
	 .arg(vtop_->value()).arg(vbot_->value()) );
    buildVSModel();
}


void uiGeoDevKitFomoDlg::envCheck()
{
    GeoDevJuliaBridge br;
    br.setExecutable( juliaexe_->text().toLocal8Bit().constData() );
    br.setScriptDir( scriptdir_->text().toLocal8Bit().constData() );
    br.setDepot( depot_->text().toLocal8Bit().constData() );

    BufferString ver, err;
    if ( !br.version(ver,err) )
    {
	QMessageBox::warning( this, QStringLiteral("环境自检"),
		QString::fromUtf8(err.buf()) );
	log( QStringLiteral("Julia 版本检查失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	return;
    }
    log( QStringLiteral("Julia: %1").arg(QString::fromUtf8(ver.buf())) );
    BufferString rep;
    if ( br.environment(rep,err) )
    {
	log( QStringLiteral("Fomo/CUDA OK：%1")
	     .arg(QString::fromUtf8(rep.buf()).trimmed()) );
	QMessageBox::information( this, QStringLiteral("环境自检"),
	    QStringLiteral("Julia / CUDA / Fomo 环境正常。\n\n%1")
	    .arg(QString::fromUtf8(rep.buf()).trimmed()) );
    }
    else
    {
	log( QStringLiteral("Fomo/CUDA 自检失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	QMessageBox::warning( this, QStringLiteral("环境自检"),
	    QStringLiteral("环境自检失败：\n%1")
	    .arg(QString::fromUtf8(err.buf())) );
    }
}


void uiGeoDevKitFomoDlg::runForward()
{
    if ( busy_ ) return;
    const int nx = nx_->value(), nz = nz_->value();
    if ( (int)vp_.size()!=nx*nz ) buildModel();
    if ( isElastic() && (int)vs_.size()!=nx*nz ) buildVSModel();
    const bool elastic = isElastic();

    GeoDevJuliaBridge br;
    br.setExecutable( juliaexe_->text().toLocal8Bit().constData() );
    br.setScriptDir( scriptdir_->text().toLocal8Bit().constData() );
    br.setDepot( depot_->text().toLocal8Bit().constData() );

    busy_ = true;
    runbtn_->setEnabled( false );
    runbtn_->setText( QStringLiteral("计算中…") );
    prog_->setValue( 5 );
    saveSettings();
    log( QStringLiteral("启动 Fomo %1 正演：%2×%3, nt=%4, f0=%5 Hz, 震源 %6 个, GPU 计算")
	 .arg(elastic?QStringLiteral("弹性波"):QStringLiteral("声波"))
	 .arg(nx).arg(nz).arg(nt_->value()).arg(f0_->value())
	 .arg(std::max(1,(int)sourcecols_.size())) );

    std::vector<int> scols( sourcecols_.begin(), sourcecols_.end() );
    std::vector<int> srows( sourcerows_.begin(), sourcerows_.end() );
    BufferString rep, err;
    const GeoDevJuliaBridge::Progress progress =
	[this](const char* line){ log( QString::fromUtf8(line) ); };
    bool ok = false;
    if ( elastic )
    {
	ok = br.forwardElastic(
	    vp_.data(), vs_.data(), rho_.data(), nx, nz,
	    (float)dx_->value(), (float)dt_->value(), nt_->value(),
	    (float)f0_->value(), nbc_->value(), fdorder_->value(),
	    boundary_->currentText().toLocal8Bit().constData(),
	    freesurf_->isChecked(),
	    scols, srows,
	    rx0_->value(), rx1_->value(), rxstep_->value(), rz_->value(),
	    seisvx_, seisvz_, rep, err, progress );
	seis_ = compcombo_->currentIndex()==1 ? seisvx_ : seisvz_;
    }
    else
    {
	ok = br.forward(
	    vp_.data(), rho_.data(), nx, nz,
	    (float)dx_->value(), (float)dt_->value(), nt_->value(),
	    (float)f0_->value(), nbc_->value(), fdorder_->value(),
	    boundary_->currentText().toLocal8Bit().constData(),
	    freesurf_->isChecked(),
	    scols, srows,
	    rx0_->value(), rx1_->value(), rxstep_->value(), rz_->value(),
	    seis_, rep, err, progress );
    }

    busy_ = false;
    runbtn_->setEnabled( true );
    runbtn_->setText( QStringLiteral("▶ 运行正演") );
    prog_->setValue( ok ? 100 : 0 );
    QApplication::processEvents();

    if ( !ok )
    {
	log( QStringLiteral("正演失败：%1").arg(QString::fromUtf8(err.buf())) );
	QMessageBox::warning( this, QStringLiteral("正演失败"),
	    QStringLiteral("Fomo 正演失败：\n%1\n\n工作目录：%2")
	    .arg(QString::fromUtf8(err.buf()))
	    .arg(QString::fromLocal8Bit(br.lastWorkDir())) );
	return;
    }

    nrec_ = (rx1_->value()-rx0_->value())/std::max(1,rxstep_->value()) + 1;
    ntout_ = nt_->value();
    log( QStringLiteral("正演完成：%1 道 × %2 采样")
	 .arg(nrec_).arg(ntout_) );
    log( QStringLiteral("统计：\n%1")
	 .arg(QString::fromUtf8(rep.buf()).trimmed()) );
    infolbl_->setText( QStringLiteral("炮记录：%1 道 × %2 采样 · %3")
	 .arg(nrec_).arg(ntout_)
	 .arg(QString::fromUtf8(rep.buf()).trimmed()) );
    renderSeis();
}


void uiGeoDevKitFomoDlg::renderSeis()
{
    if ( isElastic() && !seisvx_.empty() && !seisvz_.empty() )
	seis_ = compcombo_->currentIndex()==1 ? seisvx_ : seisvz_;
    if ( seis_.empty() || nrec_<1 || ntout_<1 ) return;

    // 抽样估计 2%/98% 分位，避免对大数组全排序
    std::vector<float> s;
    const size_t step = std::max<size_t>( 1, seis_.size()/200000 );
    for ( size_t i=0; i<seis_.size(); i+=step ) s.push_back( seis_[i] );
    std::sort( s.begin(), s.end() );
    const float lo = s.empty()?0.f:s[(size_t)(0.02*(s.size()-1))];
    const float hi = s.empty()?1.f:s[(size_t)(0.98*(s.size()-1))];
    const float scale = hi>lo ? 255.f/(hi-lo) : 0.f;

    QImage img( nrec_, ntout_, QImage::Format_Grayscale8 );
    for ( int t=0; t<ntout_; t++ )
    {
	unsigned char* ln = img.scanLine( t );
	for ( int r=0; r<nrec_; r++ )
	{
	    const float v = (seis_[(size_t)r*ntout_ + t] - lo)*scale;
	    ln[r] = v<0.f?0:(v>255.f?255:(unsigned char)v);
	}
    }
    scene_->clear();
    pixitem_ = scene_->addPixmap( QPixmap::fromImage(img) );
    view_->fitInView( pixitem_, Qt::KeepAspectRatio );
}


void uiGeoDevKitFomoDlg::saveSeis()
{
    if ( seis_.empty() ) return;
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出炮记录 f32"), QStringLiteral("fomo_shot.f32"),
	QStringLiteral("Float32 (*.f32 *.bin)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly) ||
	 f.write((const char*)seis_.data(),(qint64)(seis_.size()*sizeof(float))) < 0 )
	QMessageBox::warning( this, QStringLiteral("导出失败"), f.errorString() );
    else
	log( QStringLiteral("炮记录已导出：%1").arg(fn) );
}


void uiGeoDevKitFomoDlg::saveImage()
{
    if ( !pixitem_ ) return;
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出炮记录 PNG"), QStringLiteral("fomo_shot.png"),
	QStringLiteral("PNG (*.png)") );
    if ( fn.isEmpty() ) return;
    pixitem_->pixmap().save( fn );
    log( QStringLiteral("炮记录图片已导出：%1").arg(fn) );
}
