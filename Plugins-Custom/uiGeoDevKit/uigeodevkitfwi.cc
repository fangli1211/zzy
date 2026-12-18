/*+
________________________________________________________________________

 全波形反演（FWI）向导 —— 实现

 左侧参数 / 环境，右侧成果图预览 + 摘要 + 实时日志。计算全部由
 GeoDevFWIBridge 在外部进程完成，本文件只负责 Qt 交互与结果呈现。
________________________________________________________________________
-*/

#include "uigeodevkitfwi.h"
#include "geodevkitfwi.h"

#include "oddirs.h"
#include "filepath.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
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
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QTextStream>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>


static uiGeoDevKitFWIDlg* thedlg = nullptr;


static QString defaultPython()
{
    const QByteArray env = qgetenv( "PYTHON_EXE" );
    if ( !env.isEmpty() &&
	 QFileInfo(QString::fromLocal8Bit(env)).isFile() )
	return QString::fromLocal8Bit( env );

    std::vector<std::string> cands;
    GeoDevFWIBridge::pythonCandidates( cands );
    return cands.empty() ? QString()
	 : QString::fromLocal8Bit( cands[0].c_str() );
}


static QString defaultScriptDir()
{
    return QString::fromUtf8( GeoDevFWIBridge::defaultScriptDir().c_str() );
}


static QString defaultWrapper()
{
    return QString::fromUtf8( GeoDevFWIBridge::defaultWrapper().c_str() );
}


static QString defaultMadWorkDir()
{
    return QString::fromUtf8( GeoDevFWIBridge::defaultMadWorkDir().c_str() );
}


static QString defaultOutDir()
{
    return QDir::tempPath() + QStringLiteral("/geodevkit_fwi_results");
}


uiGeoDevKitFWIDlg::uiGeoDevKitFWIDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("全波形反演 FWI · 速度建模") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    resize( 1180, 760 );
    buildUI();
    restoreSettings();
    backendChanged();
}


uiGeoDevKitFWIDlg::~uiGeoDevKitFWIDlg()
{
}


void uiGeoDevKitFWIDlg::showDlg()
{
    if ( !thedlg )
    {
	thedlg = new uiGeoDevKitFWIDlg;
	thedlg->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( thedlg, &QObject::destroyed,
			  [](QObject*){ thedlg = nullptr; } );
    }
    thedlg->show();
    thedlg->raise();
    thedlg->activateWindow();

    // 分步截图（操作手册）：运行前 → 运行后 → 各成果图切换。
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_FWI_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	thedlg->autoMode_ = true;
	const QByteArray nitenv = qgetenv("OD_GEODEVKIT_FWI_NITER");
	if ( !nitenv.isEmpty() ) thedlg->niterfld_->setValue( nitenv.toInt() );
	const QByteArray benv = qgetenv("OD_GEODEVKIT_FWI_BACKEND");
	if ( !benv.isEmpty() ) thedlg->backendfld_->setCurrentIndex( benv.toInt() );
	QTimer::singleShot( 1200, thedlg, [stepsenv](){
	    if ( !thedlg ) return;
	    const QString dir = QString::fromLocal8Bit( stepsenv.constData() );
	    QDir().mkpath( dir );
	    QApplication::processEvents();

	    // If a real-data NPZ is provided, capture the load step explicitly.
	    const QByteArray rdenv = qgetenv("OD_GEODEVKIT_FWI_MODELNPZ");
	    const bool hasreal = !rdenv.isEmpty() &&
		 QFileInfo(QString::fromLocal8Bit(rdenv.constData())).isFile();
	    if ( hasreal )
	    {
		thedlg->grab().save( dir + QStringLiteral("/steps_00_入口与参数.png") );
		thedlg->loadRealData();
		QApplication::processEvents();
		thedlg->grab().save( dir + QStringLiteral("/steps_01_加载真实数据.png") );
		thedlg->runInversion();
		QApplication::processEvents();
		thedlg->grab().save( dir + QStringLiteral("/steps_02_运行完成与摘要.png") );
	    }
	    else
	    {
		thedlg->grab().save( dir + QStringLiteral("/steps_01_运行前.png") );
		thedlg->runInversion();
		QApplication::processEvents();
		thedlg->grab().save( dir + QStringLiteral("/steps_02_运行后.png") );
	    }
	    const int nfig = thedlg->figcombo_->count();
	    for ( int i=0; i<nfig; i++ )
	    {
		thedlg->figcombo_->setCurrentIndex( i );
		thedlg->showFigure( i );
		QApplication::processEvents();
		thedlg->grab().save( dir + QStringLiteral("/steps_1%1_成果图%2.png")
				 .arg(i).arg(i+1) );
	    }
	    // Optional import step (silent, no modal dialog during capture).
	    if ( qgetenv("OD_GEODEVKIT_FWI_AUTOIMPORT")=="1" )
	    {
		thedlg->silentimport_ = true;
		thedlg->importToSurvey();
		thedlg->silentimport_ = false;
		QApplication::processEvents();
		thedlg->grab().save( dir + QStringLiteral("/steps_20_导入工区.png") );
	    }
	    QFile done( dir + QStringLiteral("/steps_done.txt") );
	    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
		QTextStream(&done) << QStringLiteral("ok=1\nfigures=%1\nreal=%2\n")
				      .arg(nfig).arg(hasreal?1:0);
	} );
	return;
    }

    // 无人值守验收：OD_GEODEVKIT_FWI_AUTO=<截图目录> 时自动跑一遍默认反演，
    // 完成后把整个对话框截图与结果摘要写到该目录。
    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_FWI_AUTO" );
    if ( autoenv.isEmpty() ) return;
    thedlg->autoMode_ = true;

    const QByteArray nitenv = qgetenv( "OD_GEODEVKIT_FWI_NITER" );
    if ( !nitenv.isEmpty() )
	thedlg->niterfld_->setValue( nitenv.toInt() );
    const QByteArray benv = qgetenv( "OD_GEODEVKIT_FWI_BACKEND" );
    if ( !benv.isEmpty() )
	thedlg->backendfld_->setCurrentIndex( benv.toInt() );

    QTimer::singleShot( 1500, thedlg, [autoenv](){
	if ( !thedlg ) return;
	thedlg->runInversion();

	// Optional end-to-end check: write the inverted velocity cube into
	// the current survey without a modal dialog blocking the capture.
	if ( qgetenv("OD_GEODEVKIT_FWI_AUTOIMPORT")=="1" )
	{
	    thedlg->silentimport_ = true;
	    thedlg->importToSurvey();
	    thedlg->silentimport_ = false;
	}

	const QString dir = QString::fromLocal8Bit( autoenv.constData() );
	QDir().mkpath( dir );
	thedlg->grab().save( dir + QStringLiteral("/fwi_result.png") );

	QByteArray txt;
	txt += "backend=" + QByteArray::number(
			thedlg->backendfld_->currentIndex() ) + "\n";
	txt += "wavemode=" + QByteArray::number(
			thedlg->wavemodefld_->currentIndex() ) + "\n";
	txt += "niter=" + QByteArray::number(
			thedlg->niterfld_->value() ) + "\n";
	txt += "resultdir=" + thedlg->outdirfld_->text().toUtf8() + "\n";
	txt += "summarylbl=" + thedlg->summarylbl_->text().toUtf8() + "\n";
	txt += "import=" + thedlg->importreport_.toUtf8() + "\n";
	for ( int i=0; i<thedlg->figcombo_->count(); i++ )
	    txt += QByteArray("figure=") +
		   thedlg->figcombo_->itemData(i).toString().toUtf8() + "\n";
	QFile sf( thedlg->outdirfld_->text() +
		  QStringLiteral("/fwi_summary.txt") );
	if ( sf.open(QIODevice::ReadOnly) )
	{
	    txt += "--- fwi_summary.txt ---\n";
	    txt += sf.readAll();
	    sf.close();
	}
	QFile f( dir + QStringLiteral("/fwi_result.txt") );
	if ( f.open(QIODevice::WriteOnly) )
	{
	    f.write( txt );
	    f.close();
	}
    } );
}


void uiGeoDevKitFWIDlg::log( const QString& msg )
{
    logfld_->appendPlainText( msg );
    logfld_->verticalScrollBar()->setValue(
		    logfld_->verticalScrollBar()->maximum() );
}


void uiGeoDevKitFWIDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    //---- header ----------------------------------------------------------
    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* brand = new QLabel( QStringLiteral("∫") );
    brand->setStyleSheet( QStringLiteral(
	"font-size:24px;color:#2f62bb;background:#eaf1fc;border-radius:9px;"
	"padding:4px 12px;" ) );
    QLabel* title = new QLabel(
	QStringLiteral("全波形反演 FWI · 2D 声波速度建模") );
    title->setStyleSheet( QStringLiteral("font-size:18px;font-weight:600;") );
    hdr->addWidget( brand ); hdr->addWidget( title ); hdr->addStretch( 1 );
    QPushButton* envbtn = new QPushButton( QStringLiteral("环境自检") );
    hdr->addWidget( envbtn );
    root->addLayout( hdr );

    QSplitter* split = new QSplitter( Qt::Horizontal );

    //---- left: parameters ------------------------------------------------
    QWidget* left = new QWidget;
    QVBoxLayout* ll = new QVBoxLayout( left );

    QGroupBox* bgrp = new QGroupBox( QStringLiteral("计算后端") );
    QFormLayout* bl = new QFormLayout( bgrp );
    backendfld_ = new QComboBox;
    backendfld_->addItem( QStringLiteral(
	"Python / numpy 伴随状态 FWI（已验证收敛）") );
    backendfld_->addItem( QStringLiteral(
	"Madagascar sffwi2d（Cygwin，收敛可用）") );
    bl->addRow( QStringLiteral("后端:"), backendfld_ );
    wavemodefld_ = new QComboBox;
    wavemodefld_->addItem( QStringLiteral(
	"2D 声波 · 单参数 Vp（fwi_demo.py，最快）") );
    wavemodefld_->addItem( QStringLiteral(
	"2D 弹性波 · 双参数 Vp/Vs（fwi_elastic2d.py）") );
    wavemodefld_->addItem( QStringLiteral(
	"3D 声波 · 单参数 Vp（fwi_acoustic3d.py）") );
    wavemodefld_->addItem( QStringLiteral(
	"3D 弹性波 · 双参数 Vp/Vs（fwi_elastic3d.py）") );
    bl->addRow( QStringLiteral("波型/维度:"), wavemodefld_ );
    hintlbl_ = new QLabel;
    hintlbl_->setWordWrap( true );
    hintlbl_->setStyleSheet( QStringLiteral(
	"color:#42566f;background:#f4f8fe;border:1px solid #d7e3f5;"
	"border-radius:6px;padding:8px;font-size:12px;" ) );
    QVBoxLayout* bv = new QVBoxLayout;
    bv->addLayout( bl );
    bv->addWidget( hintlbl_ );
    bgrp->setLayout( bv );
    ll->addWidget( bgrp );

    QGroupBox* pgrp = new QGroupBox( QStringLiteral("反演参数") );
    QFormLayout* pl = new QFormLayout( pgrp );
    niterfld_ = new QSpinBox;
    niterfld_->setRange( 1, 200 ); niterfld_->setValue( 40 );
    outdirfld_ = new QLineEdit;
    QPushButton* pickout = new QPushButton( QStringLiteral("选择…") );
    QHBoxLayout* ol = new QHBoxLayout;
    ol->addWidget( outdirfld_,1 ); ol->addWidget( pickout );
    pl->addRow( QStringLiteral("迭代次数:"), niterfld_ );
    pl->addRow( QStringLiteral("结果目录:"), ol );
    ll->addWidget( pgrp );

    //---- optional real-data section --------------------------------------
    QGroupBox* rdgrp = new QGroupBox( QStringLiteral("真实数据（可选）") );
    QFormLayout* rdl = new QFormLayout( rdgrp );
    realdatafld_ = new QLineEdit;
    realdatafld_->setPlaceholderText( QStringLiteral(
	"留空 = 合成演示；选真实数据 NPZ 后点「加载」") );
    QPushButton* pickrd = new QPushButton( QStringLiteral("选择…") );
    QPushButton* loadrd = new QPushButton( QStringLiteral("加载真实数据") );
    QHBoxLayout* rdlh = new QHBoxLayout;
    rdlh->addWidget( realdatafld_,1 ); rdlh->addWidget( pickrd );
    realinfolbl_ = new QLabel( QStringLiteral(
	"当前：合成演示（内置两层+低速异常模型）。" ) );
    realinfolbl_->setWordWrap( true );
    realinfolbl_->setStyleSheet( QStringLiteral(
	"color:#334c6b;background:#f7f9fc;border:1px solid #d7e3f5;"
	"border-radius:6px;padding:6px;font-size:12px;" ) );
    rdl->addRow( QStringLiteral("数据文件:"), rdlh );
    rdl->addRow( loadrd );
    rdl->addRow( realinfolbl_ );
    ll->addWidget( rdgrp );

    QObject::connect( pickrd, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::pickRealData );
    QObject::connect( loadrd, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::loadRealData );

    QGroupBox* pygrp = new QGroupBox( QStringLiteral("Python 计算环境") );
    QFormLayout* pyl = new QFormLayout( pygrp );
    pyexefld_ = new QLineEdit;
    scriptdirfld_ = new QLineEdit;
    pyl->addRow( QStringLiteral("python.exe:"), pyexefld_ );
    pyl->addRow( QStringLiteral("脚本目录:"), scriptdirfld_ );
    ll->addWidget( pygrp );

    QGroupBox* mgrp = new QGroupBox( QStringLiteral("Madagascar 环境") );
    QFormLayout* ml = new QFormLayout( mgrp );
    wrapperfld_ = new QLineEdit;
    madworkdirfld_ = new QLineEdit;
    ml->addRow( QStringLiteral("包装脚本:"), wrapperfld_ );
    ml->addRow( QStringLiteral("工作目录:"), madworkdirfld_ );
    ll->addWidget( mgrp );

    ll->addStretch( 1 );
    split->addWidget( left );

    //---- right: preview --------------------------------------------------
    QWidget* right = new QWidget;
    QVBoxLayout* rl = new QVBoxLayout( right );
    QHBoxLayout* fhl = new QHBoxLayout;
    QLabel* ft = new QLabel( QStringLiteral("成果图预览") );
    ft->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    figcombo_ = new QComboBox;
    fhl->addWidget( ft ); fhl->addWidget( figcombo_,1 );
    rl->addLayout( fhl );

    scene_ = new QGraphicsScene( this );
    view_ = new QGraphicsView( scene_ );
    view_->setRenderHint( QPainter::Antialiasing, false );
    view_->setMinimumHeight( 330 );
    view_->setStyleSheet( QStringLiteral("background:#101418;") );
    rl->addWidget( view_, 1 );

    summarylbl_ = new QLabel( QStringLiteral("尚未运行反演") );
    summarylbl_->setWordWrap( true );
    summarylbl_->setTextFormat( Qt::RichText );
    summarylbl_->setStyleSheet( QStringLiteral(
	"color:#26384f;background:#f7f9fc;border:1px solid #dde5ef;"
	"border-radius:6px;padding:8px;font-size:12px;" ) );
    // QLabel with wordWrap has a tiny minimumSizeHint; without an explicit
    // minimum the splitter squeezes it to a single line and hides the report.
    summarylbl_->setMinimumHeight( 160 );
    rl->addWidget( summarylbl_ );

    QLabel* lt = new QLabel( QStringLiteral("运行日志") );
    lt->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    rl->addWidget( lt );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 148 );
    rl->addWidget( logfld_ );
    split->addWidget( right );
    split->setStretchFactor( 0, 0 );
    split->setStretchFactor( 1, 1 );
    root->addWidget( split, 1 );

    //---- bottom ----------------------------------------------------------
    QHBoxLayout* bot = new QHBoxLayout;
    prog_ = new QProgressBar;
    prog_->setRange( 0, 100 ); prog_->setValue( 0 );
    runbtn_ = new QPushButton( QStringLiteral("▶ 运行反演") );
    runbtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;font-weight:600;" ) );
    importbtn_ = new QPushButton( QStringLiteral("导入当前工区 ▾") );
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    bot->addWidget( prog_,1 ); bot->addWidget( runbtn_ );
    bot->addWidget( importbtn_ ); bot->addWidget( closebtn );
    root->addLayout( bot );

    QObject::connect( closebtn, &QPushButton::clicked,
		      this, &QDialog::close );
    QObject::connect( envbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::envCheck );
    QObject::connect( pickout, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::pickOutputDir );
    QObject::connect( backendfld_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, &uiGeoDevKitFWIDlg::backendChanged );
    QObject::connect( wavemodefld_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, &uiGeoDevKitFWIDlg::waveModeChanged );
    QObject::connect( figcombo_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, &uiGeoDevKitFWIDlg::showFigure );
    QObject::connect( runbtn_, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::runInversion );
    QObject::connect( importbtn_, &QPushButton::clicked,
		      this, &uiGeoDevKitFWIDlg::importToSurvey );
}


void uiGeoDevKitFWIDlg::restoreSettings()
{
    QSettings s( QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    backendfld_->setCurrentIndex( s.value(
		QStringLiteral("fwiBackend"),0 ).toInt() );
    const QByteArray modeenv = qgetenv( "OD_GEODEVKIT_FWI_MODE" );
    int wavemode = modeenv.isEmpty()
	? s.value(QStringLiteral("fwiWaveMode"),0).toInt()
	: modeenv.toInt();
    wavemodefld_->setCurrentIndex( std::max(0,std::min(3,wavemode)) );
    niterfld_->setValue( s.value(QStringLiteral("fwiNiter"),40).toInt() );
    // The acceptance harness must be able to override the persisted folder,
    // otherwise a second backend would reuse the first backend's PNGs.
    const QByteArray outenv = qgetenv( "OD_GEODEVKIT_FWI_OUTDIR" );
    if ( !outenv.isEmpty() )
	outdirfld_->setText( QString::fromLocal8Bit(outenv.constData()) );
    else
	outdirfld_->setText( s.value(QStringLiteral("fwiOutDir"),
				      defaultOutDir()).toString() );
    pyexefld_->setText( s.value(QStringLiteral("fwiPython"),
				 defaultPython()).toString() );
    scriptdirfld_->setText( s.value(QStringLiteral("fwiScriptDir"),
				     defaultScriptDir()).toString() );
    wrapperfld_->setText( s.value(QStringLiteral("fwiWrapper"),
				   defaultWrapper()).toString() );
    const QByteArray madenv = qgetenv( "OD_GEODEVKIT_MAD_WORKDIR" );
    if ( !madenv.isEmpty() )
	madworkdirfld_->setText( QString::fromLocal8Bit(madenv.constData()) );
    else
	madworkdirfld_->setText( s.value(QStringLiteral("fwiMadWorkDir"),
					  defaultMadWorkDir()).toString() );
    const QByteArray rd = qgetenv( "OD_GEODEVKIT_FWI_MODELNPZ" );
    const QString rdp = rd.isEmpty()
	? s.value(QStringLiteral("fwiRealData"),QString()).toString()
	: QString::fromLocal8Bit(rd.constData());
    if ( !rdp.isEmpty() )
    {
	realdatafld_->setText( rdp );
	// Only the 2D acoustic grid (80x100) consumes the bundled real NPZ.
	const bool realok = wavemodefld_->currentIndex()==0;
	if ( realok && !rd.isEmpty() )
	    qputenv( "OD_GEODEVKIT_FWI_MODELNPZ", rdp.toLocal8Bit() );
	else if ( !rd.isEmpty() )
	    qunsetenv( "OD_GEODEVKIT_FWI_MODELNPZ" );
	realinfolbl_->setText( QStringLiteral(
	    "<b>%1</b> · %2<br>%3")
	    .arg(realok ? QStringLiteral("已设置真实数据")
			: QStringLiteral("已记录真实数据（当前波型用合成模型）") )
	    .arg(QFileInfo(rdp).fileName().toHtmlEscaped())
	    .arg(realok ? QStringLiteral("点「加载真实数据」读取并校验模型信息。")
			: QStringLiteral("切换到 2D 声波模式才生效。")) );
    }
}


void uiGeoDevKitFWIDlg::saveSettings()
{
    QSettings s( QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    s.setValue( QStringLiteral("fwiBackend"), backendfld_->currentIndex() );
    s.setValue( QStringLiteral("fwiWaveMode"), wavemodefld_->currentIndex() );
    s.setValue( QStringLiteral("fwiNiter"), niterfld_->value() );
    s.setValue( QStringLiteral("fwiOutDir"), outdirfld_->text() );
    s.setValue( QStringLiteral("fwiPython"), pyexefld_->text() );
    s.setValue( QStringLiteral("fwiScriptDir"), scriptdirfld_->text() );
    s.setValue( QStringLiteral("fwiWrapper"), wrapperfld_->text() );
    s.setValue( QStringLiteral("fwiMadWorkDir"), madworkdirfld_->text() );
    s.setValue( QStringLiteral("fwiRealData"), realdatafld_->text() );
}


void uiGeoDevKitFWIDlg::backendChanged()
{
    const bool py = (backendfld_->currentIndex()==0);
    pyexefld_->setEnabled( py );
    scriptdirfld_->setEnabled( py );
    wrapperfld_->setEnabled( !py );
    madworkdirfld_->setEnabled( !py );
    if ( py )
	hintlbl_->setText( QStringLiteral(
	    "已验证后端：时间域伴随状态法，梯度有限差分校验 cosine = +1.0000；"
	    "40 次迭代 misfit 下降 98.55%。产出 4 张 PNG、misfit 曲线与"
	    "可导入工区的 f32 速度体。") );
    else
	hintlbl_->setText( QStringLiteral(
	    "Cygwin / Madagascar 调用链已修复，演示数据随插件安装并自动同步到"
	    "工作目录，不再写死 E:\\fwi_demo。sffwi2d 收敛后由 fix_mad_outputs.py "
	    "派生速度对比/Misfit 两张 PNG 与 fwi_final_vp.f32，"
	    "和 Python 后端一样可预览、可导入工区。") );
    if ( py ) waveModeChanged();
}


void uiGeoDevKitFWIDlg::waveModeChanged()
{
    if ( backendfld_->currentIndex()!=0 )
	return;   // Madagascar backend is 2D acoustic only
    const int m = wavemodefld_->currentIndex();
    if ( m==0 )
	hintlbl_->setText( QStringLiteral(
	    "2D 声波：单参数 Vp，梯度 cosine=+1.0000，40 次迭代 misfit 降约 98%。"
	    "最快，适合演示与速度建模。") );
    else if ( m==1 )
	hintlbl_->setText( QStringLiteral(
	    "2D 弹性波：P-SV 方程同时反演 Vp 与 Vs 双参数，梯度 cosine(Vp/Vs) 均"
	    "=+1.0000，30 次迭代 misfit 降约 93%。存在经典 Vp/Vs 串扰，模型 RMSE "
	    "降幅小于波形拟合。") );
    else if ( m==2 )
	hintlbl_->setText( QStringLiteral(
	    "3D 声波：三维网格 (34×34×44) 单参数 Vp，梯度 cosine=0.999，"
	    "25 次迭代 misfit 降约 47%。计算量大，需数分钟；合成数据验证版。") );
    else
	hintlbl_->setText( QStringLiteral(
	    "3D 弹性波：三维网格 (26×26×32) 三分量记录，同时反演 Vp/Vs 双参数，"
	    "含 P/SV/SH 波与经典 Vp/Vs 串扰。梯度 cosine(Vp/Vs)=+1.0000；"
	    "合成数据验证版，需数分钟。") );
    // The bundled real-data NPZ is built for the 2D acoustic grid (80x100).
    // Elastic (60x80) and 3D grids cannot consume it, so drop the env on
    // switch to avoid a shape mismatch; the field stays visible in the box.
    if ( m>0 && !qgetenv("OD_GEODEVKIT_FWI_MODELNPZ").isEmpty() )
    {
	qunsetenv( "OD_GEODEVKIT_FWI_MODELNPZ" );
	log( QStringLiteral("已切换波型：清除仅适配 2D 声波的真实数据路径，本次用合成模型。") );
    }
}


void uiGeoDevKitFWIDlg::pickOutputDir()
{
    const QString d = QFileDialog::getExistingDirectory( this,
	QStringLiteral("选择结果输出目录"), outdirfld_->text() );
    if ( !d.isEmpty() ) outdirfld_->setText( d );
}


void uiGeoDevKitFWIDlg::pickRealData()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("选择真实数据 NPZ"), realdatafld_->text(),
	QStringLiteral("FWI 真实数据 (*.npz);;所有文件 (*)") );
    if ( !fn.isEmpty() ) realdatafld_->setText( fn );
}


void uiGeoDevKitFWIDlg::loadRealData()
{
    const QString fn = realdatafld_->text().trimmed();
    if ( fn.isEmpty() || !QFileInfo(fn).isFile() )
    {
	if ( !autoMode_ )
	    QMessageBox::warning( this, QStringLiteral("加载真实数据"),
		QStringLiteral("请先选择有效的 .npz 数据文件。\n\n"
		"可用 prepare_fwi_realdata.py 从工区速度函数+子波生成。") );
	return;
    }
    // The bridge already forwards this env to fwi_demo.py --model-npz.
    qputenv( "OD_GEODEVKIT_FWI_MODELNPZ", fn.toLocal8Bit() );

    // Read model metadata with the same Python that runs the inversion.
    QString info;
    const QString py = pyexefld_->text();
    if ( !py.isEmpty() && QFileInfo(py).isFile() )
    {
	QString code = QStringLiteral(
	    "import numpy as np,sys;"
	    "d=np.load(sys.argv[1]);"
	    "v=d['v_true'];w=d['wlt'];"
	    "print('Vp %.0f-%.0f m/s, grid %dx%d, wavelet %d samples' "
	    "% (v.min(),v.max(),v.shape[1],v.shape[0],len(w)))" );
	QProcess pp;
	pp.setProcessChannelMode( QProcess::SeparateChannels );
	pp.start( py, QStringList() << QStringLiteral("-c") << code << fn );
	if ( pp.waitForStarted(10000) && pp.waitForFinished(15000) )
	    info = QString::fromLocal8Bit(pp.readAllStandardOutput()).trimmed();
    }
    if ( info.isEmpty() )
	info = QStringLiteral("已设置数据文件：%1").arg(QFileInfo(fn).fileName());
    realinfolbl_->setText( QStringLiteral(
	"<b>已加载真实数据</b> · %1<br>%2<br>"
	"运行时将用真实速度场/子波；观测炮集由该模型正演生成。")
	.arg(QFileInfo(fn).fileName()).arg(info.toHtmlEscaped()) );
    log( QStringLiteral("已加载真实数据：%1；%2").arg(fn).arg(info) );
}


void uiGeoDevKitFWIDlg::envCheck()
{
    GeoDevFWIBridge br;
    br.setBackend( backendfld_->currentIndex()==0
		   ? GeoDevFWIBridge::Python
		   : GeoDevFWIBridge::Madagascar );
    br.setPythonExe( pyexefld_->text().toLocal8Bit().constData() );
    br.setScriptDir( scriptdirfld_->text().toLocal8Bit().constData() );
    br.setWrapper( wrapperfld_->text().toLocal8Bit().constData() );
    br.setMadWorkDir( madworkdirfld_->text().toLocal8Bit().constData() );

    BufferString ver, rep, err;
    if ( !br.version(ver,err) )
    {
	log( QStringLiteral("环境自检失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	QMessageBox::warning( this, QStringLiteral("环境自检"),
	    QString::fromUtf8(err.buf()) );
	return;
    }
    if ( !br.environment(rep,err) )
    {
	log( QStringLiteral("环境自检失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	QMessageBox::warning( this, QStringLiteral("环境自检"),
	    QString::fromUtf8(err.buf()) );
	return;
    }
    log( QStringLiteral("环境自检通过：\n%1\n%2")
	 .arg(QString::fromUtf8(ver.buf()).trimmed())
	 .arg(QString::fromUtf8(rep.buf()).trimmed()) );
    QMessageBox::information( this, QStringLiteral("环境自检"),
	QStringLiteral("计算环境正常。\n\n%1\n%2")
	    .arg(QString::fromUtf8(ver.buf()).trimmed())
	    .arg(QString::fromUtf8(rep.buf()).trimmed()) );
}


void uiGeoDevKitFWIDlg::runInversion()
{
    if ( busy_ ) return;
    saveSettings();

    GeoDevFWIBridge br;
    br.setBackend( backendfld_->currentIndex()==0
		   ? GeoDevFWIBridge::Python
		   : GeoDevFWIBridge::Madagascar );
    br.setPythonExe( pyexefld_->text().toLocal8Bit().constData() );
    br.setScriptDir( scriptdirfld_->text().toLocal8Bit().constData() );
    br.setWrapper( wrapperfld_->text().toLocal8Bit().constData() );
    br.setMadWorkDir( madworkdirfld_->text().toLocal8Bit().constData() );
    br.setOutputDir( outdirfld_->text().toLocal8Bit().constData() );
    const int wm = wavemodefld_->currentIndex();
    br.setScriptName( wm==1 ? "fwi_elastic2d.py"
		    : wm==2 ? "fwi_acoustic3d.py"
		    : wm==3 ? "fwi_elastic3d.py" : "fwi_demo.py" );

    busy_ = true;
    runbtn_->setEnabled( false );
    runbtn_->setText( QStringLiteral("计算中…") );
    prog_->setValue( 5 );
    log( QStringLiteral("启动反演：后端=%1，迭代=%2，输出=%3")
	 .arg(backendfld_->currentText())
	 .arg(niterfld_->value())
	 .arg(outdirfld_->text()) );

    BufferString report, err;
    const bool ok = br.run( niterfld_->value(), report, err,
	[this](const char* line){
	    log( QString::fromUtf8(line) );
	    prog_->setValue( std::min( 95, prog_->value()+2 ) );
	} );

    busy_ = false;
    runbtn_->setEnabled( true );
    runbtn_->setText( QStringLiteral("▶ 运行反演") );
    prog_->setValue( ok ? 100 : 0 );
    QApplication::processEvents();

    if ( !ok )
    {
	log( QStringLiteral("反演失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	if ( !autoMode_ )
	    QMessageBox::warning( this, QStringLiteral("反演失败"),
		QStringLiteral("%1\n\n工作目录：%2")
		    .arg(QString::fromUtf8(err.buf()))
		    .arg(QString::fromLocal8Bit(br.workDir())) );
	return;
    }

    log( QStringLiteral("反演完成，结果目录：%1")
	 .arg(QString::fromLocal8Bit(br.outputDir())) );
    log( QStringLiteral("摘要：\n%1")
	 .arg(QString::fromUtf8(report.buf()).trimmed()) );
    loadResults();
}


void uiGeoDevKitFWIDlg::loadResults()
{
    resultdir_ = outdirfld_->text();
    figcombo_->blockSignals( true );
    figcombo_->clear();

    struct FigDef { const char* fn; const char* label; };
    static const FigDef figs[] = {
	{ "fwi_velocity_comparison.png", "速度模型对比（真值/初始/迭代/最终）" },
	{ "fwi_vp_vs_comparison.png", "弹性波 Vp/Vs 双参数对比（仅弹性波模式）" },
	{ "fwi_misfit.png", "Misfit 收敛曲线" },
	{ "fwi_shot_residual.png", "炮记录残差（初始 vs 最终）" },
	{ "fwi_shot_gather.png", "观测炮记录" }
    };
    int nfig = 0;
    for ( const FigDef& d : figs )
    {
	const QString fn = resultdir_ + QStringLiteral("/") +
			   QString::fromLatin1(d.fn);
	if ( QFileInfo(fn).isFile() )
	{
	    figcombo_->addItem( QString::fromUtf8(d.label), fn );
	    nfig++;
	}
    }
    figcombo_->blockSignals( false );

    QFile sf( resultdir_ + QStringLiteral("/fwi_summary.txt") );
    QString summary;
    if ( sf.open(QIODevice::ReadOnly) )
    {
	summary = QString::fromUtf8( sf.readAll() ).trimmed();
	sf.close();
    }
    if ( summary.isEmpty() )
	summary = QStringLiteral("（无结果摘要）");

    summarylbl_->setText( QStringLiteral(
	"<b>反演摘要</b> · %1<br>%2")
	.arg(nfig>0 ? QStringLiteral("%1 张成果图").arg(nfig)
		     : QStringLiteral("PNG 成果图（VPL 见结果目录）"))
	.arg(summary.toHtmlEscaped().replace(
			QStringLiteral("\n"),QStringLiteral("<br>"))) );

    if ( nfig>0 ) showFigure( 0 );
    else
    {
	scene_->clear();
	pixitem_ = nullptr;
	summarylbl_->setText( summarylbl_->text() +
	    QStringLiteral("<br><i>结果目录没有 PNG 成果图，"
			   "请查看运行日志中的 postprocess 诊断。</i>") );
    }
}


void uiGeoDevKitFWIDlg::showFigure( int idx )
{
    if ( idx<0 || idx>=figcombo_->count() ) return;
    const QString fn = figcombo_->itemData(idx).toString();
    if ( fn.isEmpty() || !QFileInfo(fn).isFile() ) return;
    QPixmap pm( fn );
    if ( pm.isNull() ) return;
    scene_->clear();
    pixitem_ = scene_->addPixmap( pm );
    view_->fitInView( pixitem_, Qt::KeepAspectRatio );
}


void uiGeoDevKitFWIDlg::importToSurvey()
{
    importreport_.clear();
    if ( resultdir_.isEmpty() )
    {
	importreport_ = QStringLiteral("skipped: no result directory");
	if ( !silentimport_ )
	    QMessageBox::information( this, QStringLiteral("导入工区"),
		QStringLiteral("请先运行一次 Python 后端反演，生成速度体后再导入。") );
	return;
    }
    const QString fn = resultdir_ + QStringLiteral("/fwi_final_vp.f32");
    if ( !QFileInfo(fn).isFile() )
    {
	importreport_ = QStringLiteral("skipped: no fwi_final_vp.f32");
	if ( !silentimport_ )
	    QMessageBox::information( this, QStringLiteral("导入工区"),
		QStringLiteral("当前结果目录没有 fwi_final_vp.f32。\n"
		"Madagascar 后端不产出可导入的速度体，请改用 Python 后端。") );
	return;
    }

    BufferString name, key, err;
    const bool ok = GeoDevFWIBridge::importToSurvey(
			resultdir_.toLocal8Bit().constData(), name, key, err );
    if ( !ok )
    {
	importreport_ = QStringLiteral("FAILED: ") +
			QString::fromUtf8(err.buf());
	log( QStringLiteral("导入工区失败：%1")
	     .arg(QString::fromUtf8(err.buf())) );
	if ( !silentimport_ )
	    QMessageBox::warning( this, QStringLiteral("导入工区"),
		QString::fromUtf8(err.buf()) );
	return;
    }
    importreport_ = QStringLiteral("OK name=%1 key=%2 ; %3")
	.arg(QString::fromUtf8(name.buf()))
	.arg(QString::fromUtf8(key.buf()))
	.arg(QString::fromUtf8(err.buf()));
    log( QStringLiteral("已写入工区数据集：%1 (%2) · %3")
	 .arg(QString::fromUtf8(name.buf()))
	 .arg(QString::fromUtf8(key.buf()))
	 .arg(QString::fromUtf8(err.buf())) );
    if ( !silentimport_ )
	QMessageBox::information( this, QStringLiteral("导入工区"),
	    QStringLiteral("反演速度体已写入当前工区。\n\n数据集：%1\nID：%2\n\n%3")
		.arg(QString::fromUtf8(name.buf()))
		.arg(QString::fromUtf8(key.buf()))
		.arg(QString::fromUtf8(err.buf())) );
}
