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
#include "uigeodevkitlelmodel3d.h"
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
#include <QPair>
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
    setWindowTitle( QStringLiteral("Fomo 波场正演 · 2D / 3D 声波 / 弹性波（Julia / CUDA）") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    buildUI();
    connectSignals();
    restoreSettings();
    sourcecols_ = QVector<int>{ sx_->value() };
    sourcerows_ = QVector<int>{ sz_->value() };
    dimChanged();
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

    // 分步截图演示：OD_GEODEVKIT_FOMO_STEPS=<目录> 时按操作步骤逐步抓图，
    // 每步输出 steps_NN_<名称>.png 与 steps_report.txt，供操作手册逐步骤配图。
    // 与 *_AUTO 验收互不干扰（两者可同时设置，各自独立输出）。
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_FOMO_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	QTimer::singleShot( 1200, thedlg, [stepsenv](){
	    if ( !thedlg ) return;
	    const QString dir = QString::fromLocal8Bit( stepsenv.constData() );
	    QDir().mkpath( dir );
	    thedlg->runDemoSteps( dir );
	} );
    }

    // 自动验收：OD_GEODEVKIT_FOMO_AUTO=<截图目录> 时延迟跑一遍默认正演，
    // 完成后把整个对话框截图写到该目录，便于无人值守复核。
    // OD_GEODEVKIT_FOMO_PAINTER_APPLY=1 时先打开三维建模器，修改密度/断距后
    // 自动点击“应用到 Fomo 3D 正演”，再运行正演并输出模型指纹。
    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_FOMO_AUTO" );
    if ( !autoenv.isEmpty() )
    {
	const bool painterApply =
	    qgetenv( "OD_GEODEVKIT_FOMO_PAINTER_APPLY" )=="1";
	QTimer::singleShot( 1500, thedlg, [autoenv, painterApply](){
	    if ( !thedlg ) return;
	    const QString dir = QString::fromLocal8Bit( autoenv.constData() );
	    QDir().mkpath( dir );
	    auto writeResult = [dir, painterApply]()
	    {
		if ( !thedlg ) return;
		thedlg->grab().save( dir + QStringLiteral("/fomo_result.png") );
		QString compname;
		if ( !thedlg->isElastic() && !thedlg->is3D() )
		    compname = QStringLiteral("p");
		else if ( thedlg->is3D() )
		{
		    const int ci = thedlg->compcombo_->currentIndex();
		    compname = ci==0 ? QStringLiteral("vz")
			     : ci==1 ? QStringLiteral("vx")
				     : QStringLiteral("vy");
		}
		else
		    compname = thedlg->compcombo_->currentIndex()==1
			       ? QStringLiteral("vx") : QStringLiteral("vz");
		QFile f( dir + QStringLiteral("/fomo_result.txt") );
		if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
		{
		    QTextStream ts( &f );
		    ts << QStringLiteral("dim=%1\nwave=%2\ncomponent=%3\nnrec=%4\nnt=%5\nsamples=%6\n")
			  .arg(thedlg->is3D()?QStringLiteral("3d"):QStringLiteral("2d"))
			  .arg(thedlg->isElastic()?QStringLiteral("elastic"):QStringLiteral("acoustic"))
			  .arg(compname)
			  .arg(thedlg->nrec_).arg(thedlg->ntout_)
			  .arg((int)thedlg->seis_.size());
		    if ( !thedlg->seis_.empty() )
		    {
			float mx=0.f;
			for ( float v : thedlg->seis_ )
			    mx = std::max(mx,std::fabs(v));
			ts << QStringLiteral("maxabs=%1\n").arg(mx,0,'g',8);
		    }
		    if ( painterApply )
		    {
			auto mm = []( const std::vector<float>& a )
			{
			    if ( a.empty() ) return QPair<float,float>(0.f,0.f);
			    float lo=a[0], hi=a[0];
			    for ( float v : a )
			    {
				lo = std::min(lo,v);
				hi = std::max(hi,v);
			    }
			    return QPair<float,float>(lo,hi);
			};
			const QPair<float,float> rv = mm(thedlg->vp_);
			const QPair<float,float> sv = mm(thedlg->vs_);
			const QPair<float,float> dv = mm(thedlg->rho_);
			ts << QStringLiteral("painter_apply=1\n")
			   << QStringLiteral("model_grid=%1x%2x%3\n")
			      .arg(thedlg->nx_->value()).arg(thedlg->ny_->value())
			      .arg(thedlg->nz_->value())
			   << QStringLiteral("model_vp=%1..%2\n").arg(rv.first,0,'f',0).arg(rv.second,0,'f',0)
			   << QStringLiteral("model_vs=%1..%2\n").arg(sv.first,0,'f',0).arg(sv.second,0,'f',0)
			   << QStringLiteral("model_rho=%1..%2\n").arg(dv.first,0,'f',0).arg(dv.second,0,'f',0);
			QStringList sx, sy, sz;
			for ( int v : thedlg->sourcecols_ ) sx << QString::number(v);
			for ( int v : thedlg->sourceinlines_ ) sy << QString::number(v);
			for ( int v : thedlg->sourcerows_ ) sz << QString::number(v);
			ts << QStringLiteral("model_sources=%1\n").arg(thedlg->sourcecols_.size())
			   << QStringLiteral("model_sx=[%1]\n").arg(sx.join(QStringLiteral(",")))
			   << QStringLiteral("model_sy=[%1]\n").arg(sy.join(QStringLiteral(",")))
			   << QStringLiteral("model_sz=[%1]\n").arg(sz.join(QStringLiteral(",")));
			const int nx = thedlg->nx_->value();
			const int ny = thedlg->ny_->value();
			const int nz = thedlg->nz_->value();
			const size_t total = (size_t)nx*ny*nz;
			if ( thedlg->vp_.size()==total && thedlg->vs_.size()==total &&
			     thedlg->rho_.size()==total && nx>10 && ny>30 && nz>2 )
			{
			    const size_t k = ((size_t)2*ny + 5)*nx + 5;
			    ts << QStringLiteral("probe_voxel_5_5_2=vp%1 vs%2 rho%3\n")
				  .arg(thedlg->vp_[k],0,'f',0).arg(thedlg->vs_[k],0,'f',0)
				  .arg(thedlg->rho_[k],0,'f',0);
			}
		    }
		}
	    };
	    if ( painterApply )
	    {
		if ( !thedlg->is3D() )
		    thedlg->dimcombo_->setCurrentIndex( 1 );
		if ( qgetenv("OD_GEODEVKIT_FOMO_ELASTIC")=="1" )
		{
		    thedlg->wavecombo_->setCurrentIndex( 1 );
		    thedlg->buildModel();
		}
		thedlg->openModelPainter3D();
		QTimer::singleShot( 1200, thedlg, [](){
		    if ( thedlg && thedlg->painter3d_ )
			thedlg->painter3d_->autoApplyProbe( 2600.f, 8.f );
		} );
		QTimer::singleShot( 3200, thedlg, [writeResult](){
		    if ( !thedlg ) return;
		    thedlg->runForward();
		    writeResult();
		} );
		return;
	    }
	    if ( qgetenv("OD_GEODEVKIT_FOMO_3D")=="1" )
		thedlg->dimcombo_->setCurrentIndex( 1 );
	    if ( qgetenv("OD_GEODEVKIT_FOMO_ELASTIC")=="1" )
	    {
		thedlg->wavecombo_->setCurrentIndex( 1 );
		thedlg->buildModel();
	    }
	    if ( qgetenv("OD_GEODEVKIT_FOMO_COMP")=="1" )
		thedlg->compcombo_->setCurrentIndex( 1 );
	    if ( qgetenv("OD_GEODEVKIT_FOMO_COMP2")=="1" )
		thedlg->compcombo_->setCurrentIndex( 2 );
	    thedlg->runForward();
	    writeResult();
	} );
    }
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
    QLabel* title = new QLabel( QStringLiteral("Fomo 波场正演 · 2D / 3D 声波 / 弹性波有限差分") );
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

    QGroupBox* gridgrp = new QGroupBox( QStringLiteral("维度 / 波型 / 网格与震源") );
    QFormLayout* gl = new QFormLayout( gridgrp );
    gridform_ = gl;
    dimcombo_ = new QComboBox;
    dimcombo_->addItems( { QStringLiteral("2D（剖面）"),
			   QStringLiteral("3D（三维体）") } );
    gl->addRow( QStringLiteral("维度:"), dimcombo_ );
    wavecombo_ = new QComboBox;
    wavecombo_->addItems( { QStringLiteral("声波 (P)"),
			     QStringLiteral("弹性波 (P-S)") } );
    vpratio_ = new QDoubleSpinBox; vpratio_->setRange(1.01,3.0);
    vpratio_->setDecimals(2); vpratio_->setValue(1.73);
    vsconst_ = new QDoubleSpinBox; vsconst_->setRange(50,8000);
    vsconst_->setDecimals(0); vsconst_->setValue(1100);
    gl->addRow( QStringLiteral("波型:"), wavecombo_ );
    nx_ = new QSpinBox; nx_->setRange(16,1024); nx_->setValue(120);
    ny_ = new QSpinBox; ny_->setRange(8,256); ny_->setValue(61);
    nz_ = new QSpinBox; nz_->setRange(16,1024); nz_->setValue(100);
    dx_ = new QDoubleSpinBox; dx_->setRange(0.1,1000); dx_->setValue(10); dx_->setDecimals(2);
    dt_ = new QDoubleSpinBox; dt_->setDecimals(6); dt_->setRange(0.00001,0.1); dt_->setValue(0.001);
    nt_ = new QSpinBox; nt_->setRange(10,20000); nt_->setValue(300);
    f0_ = new QDoubleSpinBox; f0_->setRange(1,200); f0_->setValue(15); f0_->setDecimals(1);
    sx_ = new QSpinBox; sx_->setRange(0,1024); sx_->setValue(60);
    sy_ = new QSpinBox; sy_->setRange(0,256); sy_->setValue(30);
    sz_ = new QSpinBox; sz_->setRange(0,1024); sz_->setValue(10);
    gl->addRow( QStringLiteral("nx（横向）:"), nx_ );
    gl->addRow( QStringLiteral("ny（3D 测线间）:"), ny_ );
    gl->addRow( QStringLiteral("nz（纵向）:"), nz_ );
    gl->addRow( QStringLiteral("dx (m):"), dx_ );
    gl->addRow( QStringLiteral("dt (s):"), dt_ );
    gl->addRow( QStringLiteral("nt:"), nt_ );
    gl->addRow( QStringLiteral("主频 f0 (Hz):"), f0_ );
    gl->addRow( QStringLiteral("震源 sx:"), sx_ );
    gl->addRow( QStringLiteral("震源 sy（3D）:"), sy_ );
    gl->addRow( QStringLiteral("震源 sz:"), sz_ );
    ll->addWidget( gridgrp );

    QGroupBox* rcvgrp = new QGroupBox( QStringLiteral("接收器排列") );
    QFormLayout* rl = new QFormLayout( rcvgrp );
    rcvform_ = rl;
    rx0_ = new QSpinBox; rx0_->setRange(0,1024); rx0_->setValue(1);
    rx1_ = new QSpinBox; rx1_->setRange(0,1024); rx1_->setValue(119);
    rxstep_ = new QSpinBox; rxstep_->setRange(1,1024); rxstep_->setValue(4);
    ry_ = new QSpinBox; ry_->setRange(0,256); ry_->setValue(30);
    rz_ = new QSpinBox; rz_->setRange(0,1024); rz_->setValue(10);
    nbc_ = new QSpinBox; nbc_->setRange(0,200); nbc_->setValue(20);
    fdorder_ = new QSpinBox; fdorder_->setRange(2,16); fdorder_->setValue(4);
    boundary_ = new QComboBox;
    boundary_->addItems( { QStringLiteral("habc"), QStringLiteral("sponge") } );
    rl->addRow( QStringLiteral("rx 起点:"), rx0_ );
    rl->addRow( QStringLiteral("rx 终点:"), rx1_ );
    rl->addRow( QStringLiteral("rx 步长:"), rxstep_ );
    rl->addRow( QStringLiteral("ry（3D 固定 Y）:"), ry_ );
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
    paintbtn_ = new QPushButton( QStringLiteral("打开画图建模器…") );
    paintbtn_->setStyleSheet( QStringLiteral(
	"background:#e8f1e4;color:#27603a;border-color:#9cc6a5;" ) );
    paint3dbtn_ = new QPushButton( QStringLiteral("打开三维画图建模器…") );
    paint3dbtn_->setStyleSheet( QStringLiteral(
	"background:#e8f1e4;color:#27603a;border-color:#9cc6a5;" ) );
    vl->addRow( QStringLiteral("模型类型:"), modelcombo_ );
    vl->addRow( QStringLiteral("上层速度 (m/s):"), vtop_ );
    vl->addRow( QStringLiteral("下层速度 (m/s):"), vbot_ );
    vl->addRow( QStringLiteral("界面深度 (格):"), vlayer_ );
    vl->addRow( freesurf_ );
    vl->addRow( QStringLiteral("f32 文件:"), mfl );
    vl->addRow( paintbtn_ );
    vl->addRow( paint3dbtn_ );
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
    QObject::connect( paintbtn_, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::openModelPainter );
    QObject::connect( paint3dbtn_, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::openModelPainter3D );
    QObject::connect( dimcombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ dimChanged(); } );
    QObject::connect( runbtn_, &QPushButton::clicked, this, &uiGeoDevKitFomoDlg::runForward );
    QObject::connect( sx_, QOverload<int>::of(&QSpinBox::valueChanged), this,
		      [this](int v){
			  if ( sourcecols_.isEmpty() ) sourcecols_ += v;
			  else sourcecols_[0] = v; } );
    QObject::connect( sy_, QOverload<int>::of(&QSpinBox::valueChanged), this,
		      [this](int v){
			  if ( sourceinlines_.isEmpty() ) sourceinlines_ += v;
			  else sourceinlines_[0] = v; } );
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


bool uiGeoDevKitFomoDlg::is3D() const
{
    return dimcombo_ && dimcombo_->currentIndex()==1;
}


void uiGeoDevKitFomoDlg::dimChanged()
{
    if ( !dimcombo_ ) return;
    const bool d3 = is3D();
    const int cur = dimcombo_->currentIndex();
    if ( gridform_ )
    {
	gridform_->setRowVisible( ny_, d3 );
	gridform_->setRowVisible( sy_, d3 );
    }
    if ( rcvform_ )
	rcvform_->setRowVisible( ry_, d3 );
    if ( boundary_ ) boundary_->setEnabled( !d3 );
    if ( paintbtn_ ) paintbtn_->setVisible( !d3 );
    if ( paint3dbtn_ ) paint3dbtn_->setVisible( d3 );
    {
	QSignalBlocker bc( compcombo_ );
	compcombo_->clear();
	if ( d3 )
	    compcombo_->addItems( { QStringLiteral("Vz（垂直分量）"),
				    QStringLiteral("Vx（水平分量 X）"),
				    QStringLiteral("Vy（水平分量 Y）") } );
	else
	    compcombo_->addItems( { QStringLiteral("Vz（垂直分量）"),
				    QStringLiteral("Vx（水平分量）") } );
    }
    if ( cur!=lastdim_ )
    {
	lastdim_ = cur;
	QSignalBlocker b1(nx_), b2(ny_), b3(nz_), b4(dx_), b5(dt_), b6(nt_),
		      b7(vlayer_), b8(sx_), b9(sy_), b10(sz_), b11(rx0_),
		      b12(rx1_), b13(rxstep_), b14(ry_), b15(rz_), b16(nbc_),
		      b17(fdorder_), b18(modelcombo_), b19(vscombo_);
	if ( d3 )
	{
	    nx_->setValue(61); ny_->setValue(61); nz_->setValue(51);
	    dx_->setValue(10); dt_->setValue(0.0008); nt_->setValue(400);
	    vlayer_->setValue(18);
	    sx_->setValue(30); sy_->setValue(30); sz_->setValue(15);
	    rx0_->setValue(11); rx1_->setValue(49); rxstep_->setValue(2);
	    ry_->setValue(30); rz_->setValue(15);
	    nbc_->setValue(10); fdorder_->setValue(4);
	}
	else
	{
	    nx_->setValue(120); nz_->setValue(100);
	    dx_->setValue(10); dt_->setValue(0.001); nt_->setValue(300);
	    vlayer_->setValue(50);
	    sx_->setValue(60); sz_->setValue(10);
	    rx0_->setValue(1); rx1_->setValue(119); rxstep_->setValue(4);
	    rz_->setValue(10);
	    nbc_->setValue(20); fdorder_->setValue(4);
	}
	modelcombo_->setCurrentIndex(0);
	vscombo_->setCurrentIndex(0);
	sourcecols_ = QVector<int>{ sx_->value() };
	sourcerows_ = QVector<int>{ sz_->value() };
	sourceinlines_ = d3 ? QVector<int>{ sy_->value() } : QVector<int>{};
    }
    if ( vscombo_ ) vscombo_->setEnabled( isElastic() );
    if ( compcombo_ ) compcombo_->setEnabled( isElastic() || d3 );
    vsSourceChanged();
    if ( freesurf_ ) freesurf_->setEnabled( !d3 );
    vp_.clear(); vs_.clear(); rho_.clear();
    seis_.clear(); seisvx_.clear(); seisvy_.clear(); seisvz_.clear();
    nrec_ = 0; ntout_ = 0;
    if ( scene_ ) scene_->clear();
    if ( infolbl_ ) infolbl_->setText( QStringLiteral("尚未运行正演") );
    modelChanged();
    buildModel();
    buildVSModel();
    log( d3
	? QStringLiteral("已切换到三维模式：Fomo acoustic3d / elastic3d，"
			 "输入 Vp/Vs/密度三维模型，输出 Vx/Vy/Vz 三分量。")
	: QStringLiteral("已切换到二维模式：Fomo acoustic2d / elastic2d。") );
}


void uiGeoDevKitFomoDlg::waveModeChanged()
{
    const bool el = isElastic();
    const bool d3 = is3D();
    compcombo_->setEnabled( el || d3 );
    vscombo_->setEnabled( el );
    vsSourceChanged();
    if ( el )
	log( d3
	    ? QStringLiteral("已切换为三维弹性波：Fomo.elastic3d，输出 Vx/Vy/Vz 三分量，Vs 由下方参数决定。")
	    : QStringLiteral("已切换为弹性波：Fomo.elastic2d，输出 Vx/Vz 双分量，Vs 由下方参数决定。") );
    else
	log( d3
	    ? QStringLiteral("已切换为三维声波：Fomo.acoustic3d，输出 Vx/Vy/Vz 三分量。")
	    : QStringLiteral("已切换为声波：Fomo.acoustic2d，输出压力记录。") );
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
    const int ny = is3D() ? ny_->value() : 1;
    const size_t total = (size_t)nx*ny*nz;
    if ( !isElastic() )
    {
	vs_.clear();
	return;
    }
    if ( vs_.size()==total && vscombo_->currentIndex()==3 )
	return;  // 画图建模器已逐层给出 Vs

    const int src = vscombo_->currentIndex();
    if ( src==2 )
    {
	const QString fn = vsfile_->text();
	QFile f( fn );
	bool okfile = false;
	if ( !fn.isEmpty() && f.open(QIODevice::ReadOnly) )
	{
	    const QByteArray d = f.readAll();
	    if ( (size_t)d.size()>=total*sizeof(float) )
	    {
		vs_.resize( total );
		std::memcpy( vs_.data(), d.constData(), total*sizeof(float) );
		for ( float& v : vs_ ) v = std::max( 1.f, v );
		okfile = true;
	    }
	}
	if ( okfile ) return;
	log( QStringLiteral("未找到有效的 vs.f32，暂用 Vp/Vs 比生成。") );
    }

    vs_.resize( total );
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
    freesurf_->setEnabled( !custom && !painted && !is3D() );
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
		sourceinlines_.clear();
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


void uiGeoDevKitFomoDlg::openModelPainter3D()
{
    if ( !painter3d_ )
    {
	painter3d_ = new uiGeoDevKitVelModel3DDlg( this );
	painter3d_->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( painter3d_, &QObject::destroyed,
			  this, [this](){ painter3d_ = nullptr; } );
	painter3d_->setApplyCallback(
	    [this]( const std::vector<float>& vp, const std::vector<float>& vs,
		    const std::vector<float>& rho,
		    int nx, int ny, int nz, double dx,
		    const QVector<int>& scols, const QVector<int>& sinls,
		    const QVector<int>& srows )
	    {
		{
		    QSignalBlocker b( dimcombo_ );
		    dimcombo_->setCurrentIndex( 1 );
		}
		dimChanged();
		{
		    QSignalBlocker b1(nx_), b2(ny_), b3(nz_), b4(dx_);
		    nx_->setValue( nx );
		    ny_->setValue( ny );
		    nz_->setValue( nz );
		    dx_->setValue( dx );
		}
		vp_ = vp;
		vs_ = vs;
		rho_ = rho;
		sourcecols_ = scols;
		sourceinlines_ = sinls;
		sourcerows_ = srows;
		if ( !scols.isEmpty() )
		{
		    QSignalBlocker b( sx_ );
		    sx_->setValue( scols.value(0) );
		}
		if ( !sinls.isEmpty() )
		{
		    QSignalBlocker b( sy_ );
		    sy_->setValue( sinls.value(0) );
		}
		if ( !srows.isEmpty() )
		{
		    QSignalBlocker b( sz_ );
		    sz_->setValue( srows.value(0) );
		}
		{
		    QSignalBlocker b( vscombo_ );
		    vscombo_->setCurrentIndex( 3 );
		}
		{
		    QSignalBlocker b( modelcombo_ );
		    modelcombo_->setCurrentIndex( 4 );
		}
		modelChanged();
		buildModel();
		buildVSModel();
		log( QStringLiteral("已采用三维画图模型：%1×%2×%3，Vp %4–%5 m/s，震源 %6 个")
		     .arg(nx).arg(ny).arg(nz)
		     .arg(*std::min_element(vp.begin(),vp.end()),0,'f',0)
		     .arg(*std::max_element(vp.begin(),vp.end()),0,'f',0)
		     .arg(scols.size()) );
	    } );
    }
    painter3d_->setGrid( nx_->value(), ny_->value(), nz_->value(),
			 dx_->value(), dx_->value() );
    painter3d_->show();
    painter3d_->raise();
    painter3d_->activateWindow();
}


void uiGeoDevKitFomoDlg::buildModel()
{
    const bool d3 = is3D();
    const int nx = nx_->value(), nz = nz_->value();
    const int ny = d3 ? ny_->value() : 1;
    const size_t total = (size_t)nx*ny*nz;

    const int m = modelcombo_->currentIndex();
    if ( m==4 )
    {
	// 画图模型：vp_ / vs_ / rho_ 已由画图对话框填入（含自定义密度与断层）。
	// 注意：不能在这里重置 rho_，否则会冲掉用户自定义的每层密度。
	if ( vp_.size()!=total || rho_.size()!=total )
	{
	    vp_.assign( total, 2000.f );
	    rho_.assign( total, 2000.f );
	    log( d3
		? QStringLiteral("三维画图模型尺寸与当前网格不符，已用均匀模型占位。")
		: QStringLiteral("画图模型尺寸与当前网格不符，已用均匀模型占位。") );
	}
	buildVSModel();
	return;
    }

    vp_.assign( total, 2000.f );
    rho_.assign( total, 2000.f );

    if ( m==3 )
    {
	const QString fn = modelfile_->text();
	if ( fn.isEmpty() || !QFileInfo(fn).isFile() )
	{
	    log( QStringLiteral("未选择有效的自定义 f32 文件，使用默认均匀模型。") );
	    buildVSModel();
	    return;
	}
	QFile f( fn );
	if ( f.open(QIODevice::ReadOnly) )
	{
	    const QByteArray d = f.readAll();
	    if ( (size_t)d.size() >= total*sizeof(float) )
		std::memcpy( vp_.data(), d.constData(), total*sizeof(float) );
	    else
		log( QStringLiteral("自定义模型文件偏小，使用默认均匀模型。") );
	}
	buildVSModel();
	return;
    }

    const float vtop = (float)vtop_->value();
    const float vbot = (float)vbot_->value();
    const int layer = std::max(1,std::min(nz-1,vlayer_->value()));
    for ( int k=0; k<nz; k++ )
    {
	float v;
	if ( m==0 ) v = (k<layer) ? vtop : vbot;
	else if ( m==1 ) v = vtop;
	else v = vtop + (vbot-vtop)*(float)k/(float)std::max(1,nz-1);
	const float rho = 1000.f + 0.32f*v;  // Gardner 近似
	for ( int j=0; j<ny; j++ )
	    for ( int i=0; i<nx; i++ )
	    {
		const size_t idx = ((size_t)k*ny + j)*nx + i;
		vp_[idx] = v;
		rho_[idx] = rho;
	    }
    }
    log( QStringLiteral("已生成 %1%2 速度模型（%3，v=%4→%5 m/s）")
	 .arg(d3 ? QStringLiteral("%1×%2×%3").arg(nx).arg(ny).arg(nz)
		 : QStringLiteral("%1×%2").arg(nx).arg(nz))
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
    const bool d3 = is3D();
    const int nx = nx_->value(), nz = nz_->value();
    const int ny = d3 ? ny_->value() : 1;
    const size_t total = (size_t)nx*ny*nz;
    if ( vp_.size()!=total || rho_.size()!=total ) buildModel();
    const bool elastic = isElastic();
    if ( elastic && vs_.size()!=total ) buildVSModel();

    GeoDevJuliaBridge br;
    br.setExecutable( juliaexe_->text().toLocal8Bit().constData() );
    br.setScriptDir( scriptdir_->text().toLocal8Bit().constData() );
    br.setDepot( depot_->text().toLocal8Bit().constData() );

    busy_ = true;
    runbtn_->setEnabled( false );
    runbtn_->setText( QStringLiteral("计算中…") );
    prog_->setValue( 5 );
    saveSettings();

    std::vector<int> scols( sourcecols_.begin(), sourcecols_.end() );
    std::vector<int> sinls( sourceinlines_.begin(), sourceinlines_.end() );
    std::vector<int> srows( sourcerows_.begin(), sourcerows_.end() );
    if ( scols.empty() ) scols.push_back( sx_->value() );
    if ( srows.empty() ) srows.push_back( sz_->value() );
    if ( d3 && sinls.empty() ) sinls.push_back( sy_->value() );

    BufferString rep, err;
    const GeoDevJuliaBridge::Progress progress =
	[this](const char* line){ log( QString::fromUtf8(line) ); };
    bool ok = false;

    if ( d3 )
    {
	std::vector<int> rxs, rys, rzs;
	const int r0 = rx0_->value(), r1 = rx1_->value();
	const int rs = std::max( 1, rxstep_->value() );
	for ( int r=r0; r<=r1; r+=rs )
	{
	    rxs.push_back( r );
	    rys.push_back( ry_->value() );
	    rzs.push_back( rz_->value() );
	}
	if ( rxs.empty() )
	{
	    rxs.push_back( std::max(1,r0) );
	    rys.push_back( ry_->value() );
	    rzs.push_back( rz_->value() );
	}
	log( QStringLiteral("启动 Fomo 三维%1正演：%2×%3×%4, nt=%5, f0=%6 Hz, 震源 %7 个, 接收 %8 道, GPU 计算")
	     .arg(elastic?QStringLiteral("弹性波"):QStringLiteral("声波"))
	     .arg(nx).arg(ny).arg(nz).arg(nt_->value()).arg(f0_->value())
	     .arg(scols.size()).arg(rxs.size()) );
	if ( elastic )
	    ok = br.forwardElastic3D(
		vp_.data(), vs_.data(), rho_.data(), nx, ny, nz,
		(float)dx_->value(), (float)dt_->value(), nt_->value(),
		(float)f0_->value(), nbc_->value(), fdorder_->value(),
		scols, sinls, srows, rxs, rys, rzs,
		seisvx_, seisvy_, seisvz_, rep, err, progress );
	else
	    ok = br.forward3D(
		vp_.data(), rho_.data(), nx, ny, nz,
		(float)dx_->value(), (float)dt_->value(), nt_->value(),
		(float)f0_->value(), nbc_->value(), fdorder_->value(),
		scols, sinls, srows, rxs, rys, rzs,
		seisvx_, seisvy_, seisvz_, rep, err, progress );
	if ( ok )
	{
	    const int ci = compcombo_->currentIndex();
	    seis_ = ci==0 ? seisvz_ : (ci==1 ? seisvx_ : seisvy_);
	    nrec_ = (int)rxs.size();
	}
    }
    else
    {
	log( QStringLiteral("启动 Fomo %1 正演：%2×%3, nt=%4, f0=%5 Hz, 震源 %6 个, GPU 计算")
	     .arg(elastic?QStringLiteral("弹性波"):QStringLiteral("声波"))
	     .arg(nx).arg(nz).arg(nt_->value()).arg(f0_->value())
	     .arg(std::max(1,(int)scols.size())) );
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
	if ( ok )
	    nrec_ = (rx1_->value()-rx0_->value())/std::max(1,rxstep_->value()) + 1;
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

void uiGeoDevKitFomoDlg::runDemoSteps( const QString& dir )
{
    // 分步截图用于操作手册：逐步改变界面状态并抓图，跳过会弹出模态对话框的
    // envCheck()/saveImage()/saveSeis()，改为直接写文件 + 在日志留痕。
    QDir().mkpath( dir );
    int istep = 0;
    auto shot = [&]( const QString& name )
    {
	++istep;
	log( QStringLiteral("【步骤 %1】%2").arg(istep).arg(name) );
	QApplication::processEvents();
	QApplication::sendPostedEvents();
	const QString fn = dir + QStringLiteral("/steps_%1_%2.png")
			 .arg(istep,2,10,QLatin1Char('0')).arg(name);
	grab().save( fn );
	log( QStringLiteral("        已保存截图：%1").arg(fn) );
    };

    log( QStringLiteral("===== 操作手册分步截图开始 =====") );
    shot( QStringLiteral("01_打开对话框") );
    shot( QStringLiteral("02_计算环境") );

    // 维度/波型按环境切换，真实复现手册里的选择步骤
    const bool d3 = qgetenv("OD_GEODEVKIT_FOMO_3D")=="1";
    const bool elast = qgetenv("OD_GEODEVKIT_FOMO_ELASTIC")=="1";
    if ( d3 )
    {
	dimcombo_->setCurrentIndex( 1 );
	QApplication::processEvents();
	shot( QStringLiteral("03_切换3D") );
    }
    if ( elast )
    {
	wavecombo_->setCurrentIndex( 1 );
	buildVSModel();
	QApplication::processEvents();
	shot( QStringLiteral("04_切换弹性波") );
    }

    // 环境自检（无模态框版本：只把信息写进日志区）
    {
	GeoDevJuliaBridge br;
	br.setExecutable( juliaexe_->text().toLocal8Bit().constData() );
	br.setScriptDir( scriptdir_->text().toLocal8Bit().constData() );
	br.setDepot( depot_->text().toLocal8Bit().constData() );
	BufferString ver, err;
	if ( br.version(ver,err) )
	    log( QStringLiteral("环境自检 - Julia: %1")
		 .arg(QString::fromUtf8(ver.buf()).trimmed()) );
	BufferString rep;
	if ( br.environment(rep,err) )
	    log( QStringLiteral("环境自检 - Fomo/CUDA OK: %1")
		 .arg(QString::fromUtf8(rep.buf()).trimmed()) );
	else
	    log( QStringLiteral("环境自检 - 失败: %1")
		 .arg(QString::fromUtf8(err.buf()).trimmed()) );
    }
    shot( QStringLiteral("05_环境自检") );

    // 操作手册 §4：速度模型改用「画图建模」生成——打开建模器画分层/断层/震源，
    // 应用回 Fomo，再抓图。OD_GEODEVKIT_FOMO_PAINTER_DEMO=1 启用。
    const bool painterdemo = qgetenv("OD_GEODEVKIT_FOMO_PAINTER_DEMO")=="1";
    if ( painterdemo )
    {
	shot( QStringLiteral("06a_打开画图建模器") );
	if ( d3 ) openModelPainter3D();
	else      openModelPainter();
	QApplication::processEvents();
	if ( d3 && painter3d_ )
	{
	    painter3d_->applyDemoModel();
	    painter3d_->grab().save( dir + QStringLiteral("/steps_06b_建模器画好的模型.png") );
	    painter3d_->close();
	}
	else if ( !d3 && painter_ )
	{
	    painter_->applyDemoModel();
	    painter_->grab().save( dir + QStringLiteral("/steps_06b_建模器画好的模型.png") );
	    painter_->close();
	}
	QApplication::processEvents();
	log( QStringLiteral("【步骤 06c】画图模型已应用到 Fomo 正演") );
	shot( QStringLiteral("06c_画图模型应用到正演") );
    }
    else
    {
	buildModel();
	if ( elast ) buildVSModel();
	QApplication::processEvents();
	shot( QStringLiteral("06_生成速度模型") );
    }

    // 运行正演（同步执行，完成后界面已有炮记录预览与统计日志）
    runForward();
    QApplication::processEvents();
    shot( QStringLiteral("07_运行正演结果") );

    // 导出炮记录 f32 / PNG（直接写文件，不弹保存对话框）
    if ( !seis_.empty() && pixitem_ )
    {
	QFile f( dir + QStringLiteral("/steps_shot.f32") );
	if ( f.open(QIODevice::WriteOnly) )
	    f.write( (const char*)seis_.data(), (qint64)(seis_.size()*sizeof(float)) );
	pixitem_->pixmap().save( dir + QStringLiteral("/steps_shot_preview.png") );
	log( QStringLiteral("炮记录已导出（%1 采样）").arg((qlonglong)seis_.size()) );
    }
    shot( QStringLiteral("08_导出炮记录") );

    // 分量切换（若多分量可用）
    if ( compcombo_ && compcombo_->count()>1 )
    {
	compcombo_->setCurrentIndex( 1 );
	renderSeis();
	QApplication::processEvents();
	shot( QStringLiteral("09_切换分量") );
    }

    // 步骤清单
    QFile rep( dir + QStringLiteral("/steps_report.txt") );
    if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QTextStream ts( &rep );
	ts << QStringLiteral("dim=%1\nwave=%2\ncomponent=%3\nnrec=%4\nnt=%5\nsamples=%6\n")
	      .arg(d3?QStringLiteral("3d"):QStringLiteral("2d"))
	      .arg(elast?QStringLiteral("elastic"):QStringLiteral("acoustic"))
	      .arg(compcombo_?compcombo_->currentText():QStringLiteral("-"))
	      .arg(nrec_).arg(ntout_).arg((qlonglong)seis_.size());
	if ( !seis_.empty() )
	{
	    float mx=0.f;
	    for ( float v : seis_ ) mx = std::max(mx,std::fabs(v));
	    ts << QStringLiteral("maxabs=%1\n").arg(mx,0,'g',8);
	}
	ts << QStringLiteral("steps=%1\n").arg(istep);
    }
    log( QStringLiteral("===== 分步截图完成：%1 张 =====").arg(istep) );

    QFile done( dir + QStringLiteral("/steps_done.txt") );
    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QTextStream ts( &done );
	ts << QStringLiteral("ok=1\nsteps=%1\n").arg(istep);
    }
}


void uiGeoDevKitFomoDlg::renderSeis()
{
    if ( is3D() && !seisvx_.empty() && !seisvy_.empty() && !seisvz_.empty() )
    {
	const int ci = compcombo_->currentIndex();
	seis_ = ci==0 ? seisvz_ : (ci==1 ? seisvx_ : seisvy_);
    }
    else if ( isElastic() && !seisvx_.empty() && !seisvz_.empty() )
	seis_ = compcombo_->currentIndex()==1 ? seisvx_ : seisvz_;
    if ( seis_.empty() || nrec_<1 || ntout_<1 ) return;

    // 逐道归一化：三维几何扩散使远道振幅比近道小几个数量级，
    // 用全记录统一标定会导致只有近源道可见。
    std::vector<float> gains( nrec_, 0.f );
    for ( int r=0; r<nrec_; r++ )
    {
	float mx = 0.f;
	for ( int t=0; t<ntout_; t++ )
	    mx = std::max( mx, std::fabs(seis_[(size_t)r*ntout_ + t]) );
	gains[r] = mx>0.f ? 1.f/mx : 0.f;
    }
    const int xscale = 4;
    QImage img( nrec_*xscale, ntout_, QImage::Format_Grayscale8 );
    for ( int t=0; t<ntout_; t++ )
    {
	unsigned char* ln = img.scanLine( t );
	for ( int r=0; r<nrec_; r++ )
	{
	    const float v = 0.5f + 0.5f*seis_[(size_t)r*ntout_ + t]*gains[r];
	    const unsigned char g =
		(unsigned char)(255.f*(v<0.f?0.f:(v>1.f?1.f:v)));
	    for ( int k=0; k<xscale; k++ ) ln[r*xscale+k] = g;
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
