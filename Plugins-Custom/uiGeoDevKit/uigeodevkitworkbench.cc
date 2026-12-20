/*+
________________________________________________________________________

 地震解释工作台 —— 主界面、数据装载与视图
________________________________________________________________________
-*/

#include "uigeodevkitworkbench.h"
#include "uigeodevkitfomo.h"
#include "uigeodevkitfwi.h"

#include "uigeodevkitmod.h"

#include "iodir.h"
#include "ioman.h"
#include "ioobj.h"
#include "ctxtioobj.h"
#include "filepath.h"
#include "oddirs.h"
#include "ptrman.h"
#include "seisioobjinfo.h"
#include "seisread.h"
#include "seistrc.h"
#include "seistrctr.h"
#include "survinfo.h"
#include "trckeyzsampling.h"

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QCheckBox>
#include <QComboBox>
#include <QDirIterator>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFileInfo>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QFrame>
#include <QPaintEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QColor>
#include <QGraphicsItem>
#include <QGraphicsLineItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QGroupBox>
#include <QGridLayout>
#include <QFormLayout>
#include <QDialog>
#include <QIcon>
#include <QLinearGradient>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLineF>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSizePolicy>
#include <QEvent>
#include <QMouseEvent>
#include <QPoint>
#include <QPainter>
#include <QTransform>
#include <QWheelEvent>
#include <QPointer>
#include <QPolygonF>
#include <QRectF>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPen>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QRect>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>


namespace {

// 流程图画布：浅色点阵底纹，与原软件「流程图」视图一致。
class GeoDevFlowCanvas : public QWidget
{
public:
    explicit GeoDevFlowCanvas( QWidget* p=nullptr ) : QWidget(p) {}

protected:
    void paintEvent( QPaintEvent* ev ) override
    {
	QWidget::paintEvent( ev );
	QPainter p( this );
	p.fillRect( rect(), QColor(0xfb,0xfd,0xff) );
	p.setPen( QColor(0xdf,0xe7,0xf0) );
	for ( int y=8; y<height(); y+=16 )
	    for ( int x=8; x<width(); x+=16 )
		p.drawPoint( x, y );
    }
};

} // namespace
#include <memory>
#include <utility>


static QString qtr( const char* s ) { return QString::fromUtf8( s ); }


static QVector<WBVolume> collectSeismicVolumes()
{
    QVector<WBVolume> ret;
    const QString root = QString::fromUtf8( GetDataDir() );
    QDirIterator it( root, QStringList() << QStringLiteral("*.omf"),
		     QDir::Files, QDirIterator::Subdirectories );
    while ( it.hasNext() )
    {
	const QByteArray dirpath = it.next().toUtf8();
	const QByteArray dirstr = QFileInfo( QString::fromUtf8(dirpath) )
				    .absolutePath().toUtf8();
	IODir dir( dirstr.constData() );
	for ( int idx=0; idx<dir.size(); idx++ )
	{
	    const IOObj* obj = dir.getObjs()[idx];
	    if ( !obj ) continue;
	    SeisIOObjInfo sii( *obj );
	    if ( !sii.isOK() || sii.is2D() ) continue;
	    WBVolume v;
	    v.name = QString::fromUtf8( obj->name().buf() );
	    v.mid = obj->key();
	    bool exists = false;
	    for ( int k=0; k<ret.size(); k++ )
		if ( ret[k].mid==v.mid ) { exists=true; break; }
	    if ( !exists ) ret += v;
	}
    }
    return ret;
}


uiGeoDevKitWorkbenchDlg::uiGeoDevKitWorkbenchDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("地震解释工作台 · OpendTect") );
    // 窗口固定大小：与原软件一致，避免拉伸导致图片比例/留白变化。
    setFixedSize( 1480, 980 );
    buildMainUI();
    connectSignals();
    refreshVolumeList();
    restoreBackend();
    setStatus( QStringLiteral("就绪") );
    logMsg( QStringLiteral("工作台已启动。模块：DWT-U-Net 属性识别 / 数据体浏览。") );

    // 验收/回归用：OD_GEODEVKIT_WORKBENCH=demo 时自动跑一遍完整链路，
    // 所有计算都真实执行（MODWT / 属性 / ONNX / 混淆矩阵），只是免点击。
    if ( qgetenv("OD_GEODEVKIT_WORKBENCH")=="demo" )
    {
	loadDemo();
	runWavelet();
	runAttributes();
	runUnet();
	loadEvaluationDemo();
	runConfusion();
	viewtabs_->setCurrentIndex( TabEval );
	renderGrid();
	setStatus( QStringLiteral("演示流程执行完毕") );
    }
    // 真实数据验收：OD_GEODEVKIT_WORKBENCH=real 时直接吃 E:\矿大项目\软件test
    // 的 SEG-Y / 属性图 / 标签，跑一遍完整流程并把指标落盘，便于与老版对比。
    else if ( qgetenv("OD_GEODEVKIT_WORKBENCH")=="real" )
    {
	loadRealSiheData();
	// 真实数据验收可同时指定层位文件；导入后再跑完整流程，右侧
	// 「层位导入与校核」面板会显示匹配统计与「查看层位剖面」。
	const QByteArray hzreal = qgetenv("OD_GEODEVKIT_IMPORT_HORIZON");
	if ( !hzreal.isEmpty() )
	    importHorizonFile( QString::fromLocal8Bit(hzreal.constData()) );
	runAll();
	viewtabs_->setCurrentIndex( TabEval );
	renderGrid();
	setStatus( QStringLiteral("真实数据完整流程执行完毕") );
	writeRealReport();
    }
    else
    {
	// 兼容原软件：OD_GEODEVKIT_WORKBENCH_SWDATA=<文件> 时自动打开 .swdata。
	const QByteArray sw = qgetenv("OD_GEODEVKIT_WORKBENCH_SWDATA");
	if ( !sw.isEmpty() )
	{
	    openSwdataFile( QString::fromLocal8Bit(sw.constData()) );
	    setStatus( QStringLiteral(".swdata 已自动打开") );
	}
	// 验收/回归用：OD_GEODEVKIT_IMPORT_SEGY=<文件> 时静默导入 SEG-Y、
	// 落工区并刷新主窗口数据树，等价于点「数据体导入」的导入按钮。
	const QByteArray isgy = qgetenv("OD_GEODEVKIT_IMPORT_SEGY");
	if ( !isgy.isEmpty() )
	{
	    // 0/0 = 让 importSegyFile 内部自动识别道头字节，等价于界面默认
	    importSegyFile( QString::fromLocal8Bit(isgy.constData()), 0, 0 );
	}
	// 验收钩子：自动叠加原软件提供的 h3_copy UDF 层位。
	const QByteArray hz = qgetenv("OD_GEODEVKIT_IMPORT_HORIZON");
	if ( !hz.isEmpty() )
	    importHorizonFile( QString::fromLocal8Bit(hz.constData()) );
	// 验收钩子：等价于点小波节点面板的「查看重构体」按钮——
	// 执行 MODWT 选层重构，切到「小波重构体」数据源并显示时间剖面。
	if ( qgetenv("OD_GEODEVKIT_WAVELET_VIEW")=="1" )
	{
	    if ( !orig_.empty() )
	    {
		runWavelet();
		viewtabs_->setCurrentIndex( TabSection );
		renderView();
		setStatus( QStringLiteral("小波重构体 · 剖面视图（自动验收）") );
	    }
	}
	// 平面视图验收：自动重构后停在平面页，核对工具栏挂在页签栏下方。
	else if ( qgetenv("OD_GEODEVKIT_PLAN_VIEW")=="1" )
	{
	    if ( !orig_.empty() )
	    {
		if ( palettecombo_ ) palettecombo_->setCurrentIndex( 1 );
		runWavelet();
		viewtabs_->setCurrentIndex( TabPlan );
		renderView();
		setStatus( QStringLiteral("小波重构体 · 平面视图（自动验收）") );
	    }
	}
	// 三维正交切片验收：自动重构后直接停在三维页。
	else if ( qgetenv("OD_GEODEVKIT_VIEW3D")=="1" )
	{
	    if ( !orig_.empty() )
	    {
		// 与原软件截图完全一致：db4 / 4 层 / 单层 D1 / 红白蓝色标。
		for ( WBNode& nd : nodes_ )
		    if ( nd.type==QStringLiteral("wavelet") )
		    {
			nd.params.insert( QStringLiteral("basis"), QStringLiteral("db4") );
			nd.params.insert( QStringLiteral("level"), QStringLiteral("4") );
			nd.params.insert( QStringLiteral("mode"), QStringLiteral("single") );
			nd.params.insert( QStringLiteral("band"), QStringLiteral("D1") );
		    }
		if ( palettecombo_ ) palettecombo_->setCurrentText( QStringLiteral("红白蓝") );
		runWavelet();
		viewtabs_->setCurrentIndex( TabThree );
		renderView();
		setStatus( QStringLiteral("小波重构体 · 三维正交切片（自动验收）") );
	    }
	}
	// U-Net 训练链路自动验收：OD_GEODEVKIT_TRAIN_AUTO=1 时按环境变量
	// 读取样本/标签目录与输出权重，真实跑一遍 trainNetwork，再自动
	// 执行预测 + 后验概率 + 混淆矩阵，停在 U-Net 页展示训练状态。
	const QByteArray timg = qgetenv("OD_GEODEVKIT_TRAIN_IMG");
	const QByteArray tlab = qgetenv("OD_GEODEVKIT_TRAIN_LAB");
	const bool setuponly = qgetenv("OD_GEODEVKIT_TRAIN_SETUP_ONLY")=="1";
	if ( (qgetenv("OD_GEODEVKIT_TRAIN_AUTO")=="1" || setuponly)
	     && !timg.isEmpty() && !tlab.isEmpty() )
	{
	    QDir idir( QString::fromLocal8Bit(timg.constData()) );
	    QDir ldir( QString::fromLocal8Bit(tlab.constData()) );
	    unetimdir_ = idir.absolutePath();
	    unetlabdir_ = ldir.absolutePath();
	    unetimages_ = idir.entryList( QStringList()<<QStringLiteral("*.png"),
					  QDir::Files, QDir::Name );
	    unetlabels_ = ldir.entryList( QStringList()<<QStringLiteral("*.png"),
					  QDir::Files, QDir::Name );
	    refreshUnetPairs();
	    // 训练引擎：默认 C++ 原生；OD_GEODEVKIT_TRAIN_ENGINE=matlab/python 可切换。
	    if ( trainenginecombo_ )
	    {
		const QByteArray teng = qgetenv("OD_GEODEVKIT_TRAIN_ENGINE");
		trainenginecombo_->setCurrentIndex(
		    teng=="matlab" ? 1 : (teng=="python" ? 2 : 0) );
	    }
	    viewtabs_->setCurrentIndex( TabUnet );
	    const QByteArray delayms = qgetenv("OD_GEODEVKIT_TRAIN_DELAY_MS");
	    if ( !setuponly && !delayms.isEmpty() )
	    {
		// 延迟触发：窗口先显示，再启动训练，便于观察训练中的按钮/状态显示。
		QTimer::singleShot( delayms.toInt(), this, [this](){ runTraining( true ); } );
	    }
	    else if ( !setuponly )
	    {
		runTraining( true );
		// 可选：训练后立刻用新权重跑一遍预测+评价，验证端到端闭环。
		const QByteArray outchk = qgetenv("OD_GEODEVKIT_TRAIN_OUT");
		if ( qgetenv("OD_GEODEVKIT_TRAIN_PREDICT")=="1"
		     && !outchk.isEmpty() && QFileInfo(QString::fromLocal8Bit(outchk.constData())).isFile() )
		{
		    runUnet();
		    runPosterior();
		    runConfusion();
		}
	    }
	    setStatus( QStringLiteral("U-Net 训练链路自动验收完成") );
	}
	// 内置预测样例自动验收：等价于依次点「项目数据 → 内置预测样例 →
	// 计算后验概率 → 混淆矩阵」，真实跑 U-Net 并用样例标签评价。
	if ( qgetenv("OD_GEODEVKIT_SAMPLE_AUTO")=="1" )
	{
	    loadBuiltinSample();
	    runPosterior();   // 无 prob 时会自动先跑 U-Net，对齐原软件
	    runConfusion();
	    viewtabs_->setCurrentIndex( TabEval );
	    // 验收钩子：OD_GEODEVKIT_EVAL_MODE=posterior 时停在「后验概率」模式，
	    // 用于核对概率网格图 + 可靠性占比图；默认停在混淆矩阵模式。
	    setEvalMode( qgetenv("OD_GEODEVKIT_EVAL_MODE")=="posterior" ? 0 : 1 );
	    setStatus( QStringLiteral("内置预测样例完整链路执行完毕") );
	}
    }

    // 逐页布局验收：OD_GEODEVKIT_TAB=<0..8> 在所有数据钩子执行完之后
    // 再切页并延迟渲染，避免被上面的 WAVELET_VIEW/PLAN_VIEW 钩子覆盖，
    // 也确保 currentChanged 信号已连好、attachGraphicsView 已挂载。
    // 0流程图 1剖面 2平面 3三维 4属性 5U-Net 6预测 7评价 8日志。
    const QByteArray tabq = qgetenv("OD_GEODEVKIT_TAB");
    if ( !tabq.isEmpty() )
    {
	bool tabok = false;
	const int ti = tabq.toInt( &tabok );
	if ( tabok && ti>=0 && ti<viewtabs_->count() )
	{
	    viewtabs_->setCurrentIndex( ti );
	    QTimer::singleShot( 300, this, [this](){ renderView(); } );
	}
    }

    // 自动验收钩子：选中「小波分解」节点并展开小波基下拉框，
    // 用于核对 24 种内核基是否全部出现在界面上。正常用户不设置该变量。
    if ( qgetenv("OD_GEODEVKIT_PROBE_BASIS")=="1" )
    {
	QTimer::singleShot( 600, this, [this](){
	    viewtabs_->setCurrentIndex( TabFlow );
	    selectNode( 1 );
	    QTimer::singleShot( 300, this, [this](){
		if ( !inspector_ ) return;
		const auto combos = inspector_->findChildren<QComboBox*>();
		for ( QComboBox* cb : combos )
		{
		    if ( cb->count()>=20 )
		    {
			// 把全部项写到验收文件，便于逐项核对 24 种基。
			QStringList lines;
			lines << QStringLiteral("count=%1").arg(cb->count());
			for ( int i=0; i<cb->count(); i++ )
			    lines << QStringLiteral("%1: %2").arg(i).arg(cb->itemText(i));
			QFile probe( QStringLiteral("E:/VSTemp/wb_basis_probe.txt") );
			if ( probe.open(QIODevice::WriteOnly|QIODevice::Text) )
			{
			    for ( const QString& ln : lines )
				probe.write( (ln+QStringLiteral("\n")).toLocal8Bit() );
			    probe.close();
			}
			cb->showPopup();
			break;
		    }
		}
	    } );
	} );
    }
}


uiGeoDevKitWorkbenchDlg::~uiGeoDevKitWorkbenchDlg()
{
}


void uiGeoDevKitWorkbenchDlg::showWorkbench()
{
    static QPointer<uiGeoDevKitWorkbenchDlg> dlg;
    if ( !dlg || !dlg->isVisible() )
    {
	dlg = new uiGeoDevKitWorkbenchDlg;
	dlg->setAttribute( Qt::WA_DeleteOnClose, false );
    }
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}


void uiGeoDevKitWorkbenchDlg::buildMainUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );
    root->setContentsMargins( 12, 12, 12, 12 );
    root->setSpacing( 8 );

    //---- header ----------------------------------------------------------
    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* brand = new QLabel( QStringLiteral("▧") );
    brand->setStyleSheet( QStringLiteral(
	"font-size:26px;color:#2f62bb;background:#eaf1fc;border-radius:9px;"
	"padding:4px 12px;" ) );
    QLabel* title = new QLabel( QStringLiteral("地震解释工作台") );
    title->setStyleSheet( QStringLiteral("font-size:21px;font-weight:600;") );
    QLabel* proj = new QLabel( QStringLiteral("OpendTect 模块工作区") );
    proj->setStyleSheet( QStringLiteral("color:#687b92;") );
    statuslbl_ = new QLabel( QStringLiteral("本地原生模式") );
    statuslbl_->setAlignment( Qt::AlignRight );
    QPushButton* envbtn = new QPushButton( QStringLiteral("计算环境") );
    hdr->addWidget( brand ); hdr->addWidget( title ); hdr->addWidget( proj );
    hdr->addStretch( 1 ); hdr->addWidget( statuslbl_ ); hdr->addWidget( envbtn );
    root->addLayout( hdr );
    QObject::connect( envbtn, &QPushButton::clicked,
		      this, [this](){ showEnvironment(); } );

    //---- module tabs -----------------------------------------------------
    QHBoxLayout* modrow = new QHBoxLayout;
    modtab_ = new QTabBar;
    modtab_->setShape( QTabBar::RoundedNorth );
    modtab_->addTab( QStringLiteral("DWT-U-Net 属性识别") );
    modtab_->addTab( QStringLiteral("数据体浏览") );
    modtab_->setCurrentIndex( 0 );
    QPushButton* openmod = new QPushButton( QStringLiteral("＋ 打开模块") );
    modrow->addWidget( modtab_ ); modrow->addStretch( 1 );
    modrow->addWidget( openmod );
    root->addLayout( modrow );
    QObject::connect( openmod, &QPushButton::clicked, this, [this](){
	modtab_->setCurrentIndex( (modtab_->currentIndex()+1)%modtab_->count() );
    } );

    //---- main splitter ---------------------------------------------------
    QSplitter* split = new QSplitter( Qt::Horizontal );

    // left panel ----------------------------------------------------------
    QWidget* left = new QWidget;
    QVBoxLayout* ll = new QVBoxLayout( left );
    QLabel* dl = new QLabel( QStringLiteral("项目数据") );
    dl->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    ll->addWidget( dl );
    dataList_ = new QListWidget;
    dataList_->addItem( QStringLiteral("▧ 导入 SEG-Y") );
    dataList_->addItem( QStringLiteral("▦ 内置预测样例") );
    dataList_->addItem( QStringLiteral("∿ 合成体演示") );
    dataList_->item(1)->setToolTip( QStringLiteral(
	"载入随软件提供的寺河属性图与对应标签（240×208），直接进入评价视图，"
	"点「计算后验概率」即可用内置 U-Net 推理。") );
    dataList_->setMaximumHeight( 110 );
    ll->addWidget( dataList_ );
    datameta_ = new QLabel( QStringLiteral("尚未载入数据体") );
    datameta_->setWordWrap( true );
    datameta_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    ll->addWidget( datameta_ );
    ll->addWidget( new QLabel( QStringLiteral("────────────") ) );
    QLabel* sl = new QLabel( QStringLiteral("流程子模块") );
    sl->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    ll->addWidget( sl );
    flowlist_ = new QListWidget;
    ll->addWidget( flowlist_ );
    QHBoxLayout* noderow = new QHBoxLayout;
    QPushButton* addnode = new QPushButton( QStringLiteral("＋ 添加子模块") );
    QMenu* nodemenu = new QMenu( addnode );
    const QStringList nodetypes = {
	QStringLiteral("source"), QStringLiteral("wavelet"),
	QStringLiteral("horizon"), QStringLiteral("attributes"),
	QStringLiteral("unet"), QStringLiteral("posterior"),
	QStringLiteral("confusion"), QStringLiteral("output") };
    const QStringList nodelabels = {
	QStringLiteral("数据体导入"), QStringLiteral("小波分解与重构"),
	QStringLiteral("层位导入与校核"), QStringLiteral("沿层属性计算"),
	QStringLiteral("U-Net 模型"), QStringLiteral("后验概率"),
	QStringLiteral("混淆矩阵"), QStringLiteral("结果展示") };
    for ( int i=0; i<nodetypes.size(); i++ )
    {
	QAction* a = nodemenu->addAction( nodelabels[i] );
	a->setData( nodetypes[i] );
	QObject::connect( a, &QAction::triggered, this, [this,a](){
	    addNode( a->data().toString() ); } );
    }
    addnode->setMenu( nodemenu );
    noderow->addWidget( addnode );
    noderow->addStretch( 1 );
    ll->addLayout( noderow );
    QHBoxLayout* orderrow = new QHBoxLayout;
    QPushButton* upbtn = new QPushButton( QStringLiteral("↑ 上移") );
    QPushButton* downbtn = new QPushButton( QStringLiteral("↓ 下移") );
    upbtn->setToolTip( QStringLiteral("将选中的流程子模块上移一位（可撤销）") );
    downbtn->setToolTip( QStringLiteral("将选中的流程子模块下移一位（可撤销）") );
    orderrow->addWidget( upbtn ); orderrow->addWidget( downbtn );
    ll->addLayout( orderrow );
    QHBoxLayout* actrow = new QHBoxLayout;
    QPushButton* delb = new QPushButton( QStringLiteral("删除此模块") );
    QPushButton* undob = new QPushButton( QStringLiteral("撤销编辑") );
    actrow->addWidget( delb ); actrow->addWidget( undob );
    ll->addLayout( actrow );
    QObject::connect( upbtn, &QPushButton::clicked, this, [this](){ moveNode(-1); } );
    QObject::connect( downbtn, &QPushButton::clicked, this, [this](){ moveNode(1); } );
    QObject::connect( delb, &QPushButton::clicked, this, [this](){ removeNode(); } );
    QObject::connect( undob, &QPushButton::clicked, this, [this](){
	undoFlowEdit();
    } );
    projmeta_ = new QLabel( QStringLiteral(
	"项目：当前工区\n数据体 · 沿层属性 · 小波重构 · U-Net\n"
	"引擎：MODWT(4基) + ONNX Runtime") );
    projmeta_->setWordWrap( true );
    projmeta_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    ll->addStretch( 1 ); ll->addWidget( projmeta_ );
    // 三栏宽度固定：左侧项目/流程树不随模块内容变化。
    left->setFixedWidth( 210 );
    left->setSizePolicy( QSizePolicy::Fixed, QSizePolicy::Expanding );
    split->addWidget( left );

    // center --------------------------------------------------------------
    QWidget* center = new QWidget;
    center->setMinimumWidth( 700 );
    QVBoxLayout* cl = new QVBoxLayout( center );
    QHBoxLayout* toolbar = new QHBoxLayout;
    QPushButton* openflow = new QPushButton( QStringLiteral("打开流程") );
    QPushButton* opendata = new QPushButton( QStringLiteral("打开数据 ▾") );
    QMenu* openmenu = new QMenu( opendata );
    QAction* oa1 = openmenu->addAction(
	QStringLiteral("打开 .swdata（兼容原软件）…") );
    QAction* oa2 = openmenu->addAction(
	QStringLiteral("打开工区三维地震体…") );
    opendata->setMenu( openmenu );
    QPushButton* savebtn = new QPushButton( QStringLiteral("保存 ▾") );
    QPushButton* viewbtn = new QPushButton( QStringLiteral("查看数据") );
    QPushButton* fwdbtn = new QPushButton( QStringLiteral("波场正演") );
    fwdbtn->setToolTip( QStringLiteral(
	"Fomo.jl 2D 声波正演（Julia + CUDA），独立于本工作台的 DWT-U-Net 流程。" ) );
    QPushButton* invbtn = new QPushButton( QStringLiteral("全波形反演") );
    invbtn->setToolTip( QStringLiteral(
	"FWI 速度建模：Python/numpy 伴随状态反演（默认）或 Madagascar sffwi2d。\n"
	"产出速度模型对比图、收敛曲线与残差，可把速度体导入当前工区。" ) );
    runbtn_ = new QPushButton( QStringLiteral("运行完整流程") );
    runbtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;" ) );
    // 计算后端：同一套流程可以走内置 C++ 引擎，也可以外接本机 MATLAB，
    // 便于与既有 MATLAB 生产脚本对齐、或做交叉验证。
    backendcombo_ = new QComboBox;
    backendcombo_->addItems( { QStringLiteral("C++ 原生引擎"),
			       QStringLiteral("MATLAB 引擎") } );
    backendcombo_->setToolTip( QStringLiteral(
	"C++ 原生：MODWT + ONNX Runtime，进程内计算，无外部依赖。\n"
	"MATLAB 引擎：调用本机 MATLAB（Wavelet / Deep Learning Toolbox）\n"
	"执行 modwt / semanticseg，脚本在 share/GeoDevKit/matlab 下。") );
    toolbar->addWidget( openflow ); toolbar->addWidget( opendata );
    toolbar->addWidget( savebtn ); toolbar->addWidget( viewbtn );
    toolbar->addWidget( fwdbtn ); toolbar->addWidget( invbtn );
    toolbar->addStretch( 1 );
    toolbar->addWidget( new QLabel(QStringLiteral("计算后端")) );
    toolbar->addWidget( backendcombo_ );
    toolbar->addWidget( runbtn_ );
    cl->addLayout( toolbar );

    QObject::connect( openflow, &QPushButton::clicked, this, [this](){ openFlow(); } );
    QObject::connect( oa1, &QAction::triggered, this, [this](){ openSwdata(); } );
    QObject::connect( oa2, &QAction::triggered, this, [this](){ pickVolume(); } );
    QObject::connect( runbtn_, &QPushButton::clicked, this, [this](){ runAll(); } );
    QObject::connect( viewbtn, &QPushButton::clicked, this, [this](){
	viewtabs_->setCurrentIndex( TabSection ); renderView(); } );
    QObject::connect( fwdbtn, &QPushButton::clicked, this, [](){
	uiGeoDevKitFomoDlg::showDlg(); } );
    QObject::connect( invbtn, &QPushButton::clicked, this, [](){
	uiGeoDevKitFWIDlg::showDlg(); } );

    QMenu* savemenu = new QMenu( savebtn );
    QAction* a1 = savemenu->addAction( QStringLiteral("保存流程配置…") );
    QAction* a2 = savemenu->addAction( QStringLiteral("保存数据与结果…") );
    QAction* a3 = savemenu->addAction( QStringLiteral("保存当前图像…") );
    QAction* a4 = savemenu->addAction( QStringLiteral("保存训练模型…") );
    QAction* a5 = savemenu->addAction( QStringLiteral("保存评价指标…") );
    QAction* a6 = savemenu->addAction(
	QStringLiteral("保存 .swdata（兼容原软件）…") );
    savebtn->setMenu( savemenu );
    QObject::connect( a1, &QAction::triggered, this, [this](){ saveFlow(); } );
    QObject::connect( a2, &QAction::triggered, this, [this](){ saveData(); } );
    QObject::connect( a3, &QAction::triggered, this, [this](){ saveImage(); } );
    QObject::connect( a4, &QAction::triggered, this, [this](){ saveModel(); } );
    QObject::connect( a5, &QAction::triggered, this, [this](){ saveMetrics(); } );
    QObject::connect( a6, &QAction::triggered, this, [this](){ saveSwdata(); } );

    flowhint_ = new QLabel( QStringLiteral(
	"流程：数据体导入 → 小波分解重构 → 沿层属性 → U-Net → 后验概率 → 混淆矩阵 → 结果展示") );
    flowhint_->setWordWrap( true );
    flowhint_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    cl->addWidget( flowhint_ );

    viewtabs_ = new QTabWidget;
    // 第一个页签是纵向流程图（参考软件同款），其后才是三个图像页签。
    viewtabs_->addTab( buildFlowPage(), QStringLiteral("流程图") );
    // 三个图像页签各自带布局，剖面视图 gview_ 会挂到当前页签的内容区，
    // 不再停留在下方滑块之后（此前那里是空白，图在下面，二者脱节）。
    for ( int i=0; i<3; i++ )
    {
	QWidget* vp = new QWidget;
	new QVBoxLayout( vp );
	viewtabs_->addTab( vp, i==0 ? QStringLiteral("剖面")
			 : i==1 ? QStringLiteral("平面")
				: QStringLiteral("三维") );
    }
    // 三维页：源按钮行保留对象供状态同步，但界面改用 sectoolbar_ 的同款行；
    // 深色标题条 + 「导出 PNG」按原软件三维页补齐。
    {
	QVBoxLayout* v3 = qobject_cast<QVBoxLayout*>( viewtabs_->widget(TabThree)->layout() );
	src3drow_ = new QWidget;
	QVBoxLayout* src3drowlay = new QVBoxLayout( src3drow_ );
	src3drowlay->setContentsMargins( 0, 0, 0, 0 );
	QHBoxLayout* h3 = new QHBoxLayout;
	src3doriginal_ = new QPushButton( QStringLiteral("原始体") );
	src3dprocessed_ = new QPushButton( QStringLiteral("小波重构体") );
	src3doriginal_->setCheckable( true );
	src3dprocessed_->setCheckable( true );
	src3doriginal_->setCursor( Qt::PointingHandCursor );
	src3dprocessed_->setCursor( Qt::PointingHandCursor );
	h3->addWidget( src3doriginal_ );
	h3->addWidget( src3dprocessed_ );
	src3dtitle_ = new QLabel;
	h3->addWidget( src3dtitle_, 1 );
	src3drowlay->addLayout( h3 );
	v3->addWidget( src3drow_ );
	src3drow_->hide();   // sectoolbar_ 挂载后由它的源按钮行代替

	QWidget* hdr3 = new QWidget;
	hdr3_ = hdr3;
	hdr3->setObjectName( QStringLiteral("view3dHeader") );
	hdr3->setStyleSheet( QStringLiteral(
	    "QWidget#view3dHeader{background:#101923;border:1px solid #2a3b50;border-radius:4px;}"
	    "QLabel{color:#c9d8eb;font-size:12px;}"
	    "QPushButton{background:#1d2d40;color:#c9d8eb;border:1px solid #3c4f67;"
	    "border-radius:5px;padding:4px 10px;}"
	    "QPushButton:hover{background:#273b53;}") );
	QHBoxLayout* h3hdr = new QHBoxLayout( hdr3 );
	h3hdr->setContentsMargins( 8, 4, 8, 4 );
	hdr3name_ = new QLabel( QStringLiteral("—") );
	h3hdr->addWidget( hdr3name_, 1 );
	QPushButton* png3 = new QPushButton( QStringLiteral("导出 PNG") );
	png3->setCursor( Qt::PointingHandCursor );
	h3hdr->addWidget( png3 );
	v3->addWidget( hdr3 );
	QObject::connect( png3, &QPushButton::clicked, this,
			  [this](){ export3DImage(); } );

	// 旧按钮仍然保持状态一致（隐藏不影响 srccombo_ 的联动）。
	QObject::connect( src3doriginal_, &QPushButton::clicked, this, [this](){
	    srccombo_->setCurrentIndex( 0 );
	    setStatus( QStringLiteral("三维 · 原始体") );
	} );
	QObject::connect( src3dprocessed_, &QPushButton::clicked, this, [this](){
	    srccombo_->setCurrentIndex( 1 );
	    setStatus( QStringLiteral("三维 · 小波重构体") );
	} );
    }
    // 参考软件九页签：属性(4) / U-Net(5) / 预测(6) / 评价(7) / 日志(8)。
    // 属性页插在三维之后、U-Net 之前；预测页插在 U-Net 之后、评价之前。
    viewtabs_->addTab( buildAttrPage(), QStringLiteral("属性") );
    viewtabs_->addTab( buildUnetPage(), QStringLiteral("U-Net") );
    viewtabs_->addTab( buildPredPage(), QStringLiteral("预测") );
    evalpage_ = buildEvalPage();
    viewtabs_->addTab( evalpage_, QStringLiteral("评价") );
    viewtabs_->addTab( buildLogPage(), QStringLiteral("日志") );

    // 剖面/平面工具栏：完全按原软件 DWT-U-Net 属性识别 · 剖面/平面页布局。
    // 四行工具栏装进独立容器 sectoolbar_，由 attachGraphicsView() 随当前
    // 图像页签挂载：剖面 / 平面页挂在页签栏正下方、图上方；切到流程图 /
    // 评价 / U-Net 页时随页签隐藏，与原软件一致。
    sectoolbar_ = new QWidget;
    QVBoxLayout* secpagelay = new QVBoxLayout( sectoolbar_ );
    secpagelay->setContentsMargins( 2, 2, 2, 2 );
    secpagelay->setSpacing( 1 );
    // ① 数据源切换行：原始体 / 小波重构体（与原软件两个 tab 按钮一致）
    QHBoxLayout* srcctl = new QHBoxLayout;
    srccombo_ = new QComboBox;
    srccombo_->addItems( { QStringLiteral("原始体"), QStringLiteral("小波重构体"),
			   QStringLiteral("沿层属性"), QStringLiteral("U-Net 预测") } );
    srccombo_->setEnabled( false );
    srccombo_->setVisible( false );   // 保留内部状态，界面用下面两个按钮呈现
    srcsecoriginal_ = new QPushButton( QStringLiteral("原始体") );
    srcsecprocessed_ = new QPushButton( QStringLiteral("小波重构体") );
    srcsecoriginal_->setCheckable( true );
    srcsecprocessed_->setCheckable( true );
    srcsecoriginal_->setChecked( true );
    for ( QPushButton* b : { srcsecoriginal_, srcsecprocessed_ } )
    {
	b->setFlat( true );
	b->setStyleSheet( QStringLiteral(
	    "QPushButton{padding:3px 10px;color:#42566d;border:1px solid transparent;border-radius:4px;}"
	    "QPushButton:checked{background:#e8f1fc;color:#2f62bb;border-color:#b9d2f3;}") );
	srcctl->addWidget( b );
    }
    srcnamedisplay_ = new QLabel( QStringLiteral("—") );
    srcnamedisplay_->setAlignment( Qt::AlignRight | Qt::AlignVCenter );
    srcnamedisplay_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
    srcctl->addStretch( 1 );
    srcctl->addWidget( srcnamedisplay_ );
    secpagelay->addLayout( srcctl );

    // ② 操作行：Inline 剖面 ▾ | 地震振幅色标 ▾ | 振幅显示 | 显示层位 — 名称 | 复位视角 | 网格信息
    QHBoxLayout* viewctl = new QHBoxLayout;
    secdir_ = new QComboBox;
    secdir_->addItems( { QStringLiteral("Inline 剖面"),
			 QStringLiteral("Crossline 剖面") } );
    palettecombo_ = new QComboBox;
    palettecombo_->addItems( { QStringLiteral("地震振幅色标"),
			       QStringLiteral("红白蓝"), QStringLiteral("灰度"),
			       QStringLiteral("断层概率") } );
    ampbtn_ = new QPushButton( QStringLiteral("振幅显示") );
    ampbtn_->setCheckable( true );
    ampbtn_->setCursor( Qt::PointingHandCursor );
    // 原软件「振幅显示」按钮左侧的红白蓝渐变色块图标。
    {
	QPixmap sw( 42, 14 );
	sw.fill( Qt::transparent );
	QPainter pp( &sw );
	QLinearGradient g( 0, 0, 42, 0 );
	g.setColorAt( 0.0, QColor(245,70,65) );
	g.setColorAt( 0.5, QColor(245,245,245) );
	g.setColorAt( 1.0, QColor(50,110,245) );
	pp.fillRect( sw.rect(), g );
	pp.end();
	ampbtn_->setIcon( QIcon(sw) );
    }
    ampbtn_->setStyleSheet( QStringLiteral(
	"QPushButton{padding:3px 9px;border:1px solid #d0d8e2;border-radius:4px;background:white;}"
	"QPushButton:hover{background:#f4f7fd;border-color:#83a1cc;}") );
    showhorizon_ = new QCheckBox( QStringLiteral("显示层位") );
    horizonnamelbl_ = new QLabel( QStringLiteral("— 尚未导入层位") );
    horizonnamelbl_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
    QPushButton* resetbtn = new QPushButton( QStringLiteral("复位视角") );
    gridinfolbl_ = new QLabel( QStringLiteral("—") );
    gridinfolbl_->setAlignment( Qt::AlignRight | Qt::AlignVCenter );
    gridinfolbl_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );

    // 采样点与导入层位按钮保留内部状态；工具栏按原软件只留可见控件。
    samplespin_ = new QSpinBox; samplespin_->setRange( 0, 100000 );
    samplespin_->setPrefix( QStringLiteral("采样点 ") );
    samplespin_->setVisible( false );
    QPushButton* horbtn = new QPushButton( QStringLiteral("导入层位…") );
    horbtn->setVisible( false );
    QPushButton* defbtn = new QPushButton( QStringLiteral("恢复默认显示") );

    viewctl->addWidget( secdir_ );
    viewctl->addWidget( palettecombo_ );
    viewctl->addWidget( ampbtn_ );
    viewctl->addWidget( showhorizon_ );
    viewctl->addWidget( horizonnamelbl_ );
    viewctl->addWidget( resetbtn );
    viewctl->addStretch( 1 );
    viewctl->addWidget( gridinfolbl_ );
    secpagelay->addLayout( viewctl );

    // 原软件：色块按钮切换图形区右侧 amplitudePanel，不是独立对话框。
    visualarea_ = new QWidget;
    visualarea_->setObjectName( QStringLiteral("ampVisualArea") );
    QHBoxLayout* visualay = new QHBoxLayout( visualarea_ );
    visualay->setContentsMargins( 0, 0, 0, 0 );
    visualay->setSpacing( 6 );

    amppanel_ = new QWidget;
    amppanel_->setObjectName( QStringLiteral("ampPanel") );
    amppanel_->setFixedWidth( 240 );   // 滚动条占 18px，整体仍为 258px
    amppanel_->setStyleSheet( QStringLiteral(
	"QWidget#ampPanel{background:transparent;}"
	"QLabel{color:#adc1d8;font-size:12px;background:transparent;}"
	"QPushButton{background:#1d2d40;color:#c9d8eb;border:1px solid #3c4f67;"
	"border-radius:5px;padding:6px;}"
	"QPushButton:hover{background:#273b53;}"
	"QComboBox,QDoubleSpinBox{background:#101b29;color:#e0eaf6;"
	"border:1px solid #3c4f67;border-radius:5px;padding:5px;}"
	"QCheckBox{color:#adc1d8;font-size:12px;}"
	"QSlider::groove:horizontal{height:4px;background:#34475d;border-radius:2px;}"
	"QSlider::handle:horizontal{width:11px;background:#7cb3ff;border-radius:5px;}"
	"QToolButton{background:transparent;color:#c9d8eb;border:0;font-size:22px;}") );
    QVBoxLayout* ampv = new QVBoxLayout( amppanel_ );
    ampv->setContentsMargins( 12, 12, 8, 12 );
    ampv->setSpacing( 7 );

    QHBoxLayout* amphead = new QHBoxLayout;
    QLabel* amptitle = new QLabel( QStringLiteral("振幅显示") );
    amptitle->setStyleSheet( QStringLiteral("color:#e0eaf6;font-size:14px;font-weight:bold;") );
    QPushButton* ampclose = new QPushButton( QStringLiteral("×") );
    ampclose->setFlat( true );
    ampclose->setFixedWidth( 24 );
    ampclose->setToolTip( QStringLiteral("关闭振幅显示") );
    amphead->addWidget( amptitle ); amphead->addStretch( 1 );
    amphead->addWidget( ampclose );
    ampv->addLayout( amphead );

    amppanelswatch_ = new QLabel;
    amppanelswatch_->setFixedHeight( 18 );
    amppanelswatch_->setScaledContents( true );
    amppanelswatch_->setStyleSheet( QStringLiteral("border:1px solid #536983;border-radius:3px;") );
    ampv->addWidget( amppanelswatch_ );
    QHBoxLayout* swlbl = new QHBoxLayout;
    for ( const QString& s : { QStringLiteral("负振幅"), QStringLiteral("0"),
			       QStringLiteral("正振幅") } )
    {
	QLabel* l = new QLabel( s );
	l->setStyleSheet( QStringLiteral("color:#a6bbd2;font-size:11px;") );
	swlbl->addWidget( l );
    }
    ampv->addLayout( swlbl );

    QLabel* histhead = new QLabel( QStringLiteral("振幅分布    抽样") );
    histhead->setStyleSheet( QStringLiteral("color:#c9dbef;font-size:12px;") );
    ampv->addWidget( histhead );
    amphistlbl_ = new QLabel;
    amphistlbl_->setFixedHeight( 85 );
    amphistlbl_->setScaledContents( true );
    amphistlbl_->setStyleSheet( QStringLiteral("background:#101b29;border:1px solid #3c4f67;border-radius:4px;") );
    ampv->addWidget( amphistlbl_ );

    rangecombo_ = new QComboBox;
    rangecombo_->addItems( { QStringLiteral("自动归一化 · 当前体"),
			     QStringLiteral("统一色标 · 原始体"),
			     QStringLiteral("手动振幅范围") } );
    ampv->addWidget( new QLabel( QStringLiteral("范围设置") ) );
    ampv->addWidget( rangecombo_ );

    amppercentile_ = new QComboBox;
    amppercentile_->addItems( { QStringLiteral("95%"), QStringLiteral("98%"),
				 QStringLiteral("99%"), QStringLiteral("100%") } );
    amppercentile_->setCurrentIndex( 1 );
    ampunits_ = new QComboBox;
    ampunits_->addItems( { QStringLiteral("归一化 ±1"), QStringLiteral("原始振幅") } );
    QHBoxLayout* amprow1 = new QHBoxLayout;
    auto mkfield = []( const QString& text, QWidget* w ) -> QVBoxLayout* {
	QVBoxLayout* b = new QVBoxLayout;
	b->setContentsMargins( 0, 0, 0, 0 ); b->setSpacing( 4 );
	QLabel* l = new QLabel( text );
	l->setStyleSheet( QStringLiteral("color:#a6bbd2;font-size:11px;") );
	b->addWidget( l ); b->addWidget( w );
	return b;
    };
    amprow1->addLayout( mkfield( QStringLiteral("截幅百分位"), amppercentile_ ) );
    amprow1->addLayout( mkfield( QStringLiteral("色标单位"), ampunits_ ) );
    ampv->addLayout( amprow1 );

    ampmin_ = new QDoubleSpinBox; ampmin_->setDecimals( 4 );
    ampmin_->setRange( -1e12, -1e-9 ); ampmin_->setEnabled( false );
    ampmax_ = new QDoubleSpinBox; ampmax_->setDecimals( 4 );
    ampmax_->setRange( 1e-9, 1e12 ); ampmax_->setEnabled( false );
    QHBoxLayout* amprow2 = new QHBoxLayout;
    amprow2->addLayout( mkfield( QStringLiteral("基准下限"), ampmin_ ) );
    amprow2->addLayout( mkfield( QStringLiteral("基准上限"), ampmax_ ) );
    ampv->addLayout( amprow2 );

    QHBoxLayout* gainhead = new QHBoxLayout;
    gainhead->addWidget( new QLabel( QStringLiteral("显示增益") ) );
    gainhead->addStretch( 1 );
    ampgainlbl_ = new QLabel( QStringLiteral("1.00×") );
    ampgainlbl_->setAlignment( Qt::AlignRight );
    gainhead->addWidget( ampgainlbl_ );
    ampv->addLayout( gainhead );
    ampgainslider_ = new QSlider( Qt::Horizontal );
    ampgainslider_->setRange( 25, 800 );
    ampgainslider_->setSingleStep( 25 );
    ampgainslider_->setValue( 100 );
    ampv->addWidget( ampgainslider_ );

    reversepal_ = new QCheckBox( QStringLiteral("反转色带") );
    ampv->addWidget( reversepal_ );

    ampstatslbl_ = new QLabel;
    ampstatslbl_->setWordWrap( true );
    ampstatslbl_->setStyleSheet( QStringLiteral("color:#91abc5;font-size:11px;line-height:1.9;") );
    ampv->addWidget( new QLabel( QStringLiteral("振幅统计") ) );
    ampv->addWidget( ampstatslbl_ );

    amperrorlbl_ = new QLabel;
    amperrorlbl_->setWordWrap( true );
    amperrorlbl_->setStyleSheet( QStringLiteral("color:#ffb8a5;font-size:11px;") );
    ampv->addWidget( amperrorlbl_ );

    ampv->addWidget( defbtn );
    QLabel* ampnote = new QLabel( QStringLiteral("仅调整显示，计算使用原始数值。") );
    ampnote->setStyleSheet( QStringLiteral("color:#91a8c0;font-size:11px;") );
    ampv->addWidget( ampnote );
    ampv->addStretch( 1 );

    // 原软件口径：右侧面板与左侧图形区严格等高，内容超出时在面板内部
    // 上下拖动（QScrollArea），而不是把整个面板拉得比图形还高。
    ampscroll_ = new QScrollArea;
    ampscroll_->setObjectName( QStringLiteral("ampScroll") );
    ampscroll_->setWidget( amppanel_ );
    ampscroll_->setWidgetResizable( false );
    ampscroll_->setFixedWidth( 258 );
    // 两侧都用固定高度：行高 = max(gview, ampscroll) 的 sizeHint，
    // 这里在 fitGraphicsArea 里把两者设为同一个 vh，布局就不会被内容撑高，
    // 左图下方也不会再留白；面板内部仍靠 QScrollArea 上下拖动。
    ampscroll_->setSizePolicy( QSizePolicy::Fixed, QSizePolicy::Fixed );
    ampscroll_->setFrameShape( QFrame::NoFrame );
    ampscroll_->setHorizontalScrollBarPolicy( Qt::ScrollBarAlwaysOff );
    ampscroll_->setVerticalScrollBarPolicy( Qt::ScrollBarAsNeeded );
    ampscroll_->setStyleSheet( QStringLiteral(
	"QScrollArea#ampScroll{background:#172333;border:1px solid #34475d;border-radius:8px;}"
	"QScrollBar:vertical{background:#101b29;width:10px;margin:0px;}"
	"QScrollBar::handle:vertical{background:#405978;border-radius:5px;min-height:28px;}"
	"QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0px;}"
	"QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{background:transparent;}") );
    ampscroll_->hide();
    visualay->addWidget( ampscroll_ );

    QObject::connect( ampbtn_, &QPushButton::toggled, this,
		      [this]( bool on ){ setAmplitudePanelOpen( on ); } );
    QObject::connect( ampclose, &QPushButton::clicked, this,
		      [this](){ setAmplitudePanelOpen( false ); } );

    // ③ 滑块行：Inline / Crossline / 时间（原软件的第二行）
    QHBoxLayout* slicectl = new QHBoxLayout;
    ilslider_ = new QSlider( Qt::Horizontal );
    xlslider_ = new QSlider( Qt::Horizontal );
    timeslider_ = new QSlider( Qt::Horizontal );
    ilslider_->setRange( 0, 0 ); xlslider_->setRange( 0, 0 );
    timeslider_->setRange( 0, 0 );
    ilslider_->setFixedWidth( 130 ); xlslider_->setFixedWidth( 130 );
    timeslider_->setFixedWidth( 130 );
    illabel_ = new QLabel( QStringLiteral("—") );
    xllabel_ = new QLabel( QStringLiteral("—") );
    timelabel_ = new QLabel( QStringLiteral("—") );
    illabel_->setMinimumWidth( 42 );
    xllabel_->setMinimumWidth( 42 );
    timelabel_->setMinimumWidth( 72 );
    slicectl->addWidget( new QLabel(QStringLiteral("Inline")) );
    slicectl->addWidget( ilslider_ );
    slicectl->addWidget( illabel_ );
    slicectl->addWidget( new QLabel(QStringLiteral("Crossline")) );
    slicectl->addWidget( xlslider_ );
    slicectl->addWidget( xllabel_ );
    slicectl->addWidget( new QLabel(QStringLiteral("时间")) );
    slicectl->addWidget( timeslider_ );
    slicectl->addWidget( timelabel_ );
    secpagelay->addLayout( slicectl );

    ampstatus_ = new QLabel( QStringLiteral("当前体自动归一化 · 归一化 ±1 · 1.00×") );
    ampstatus_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
    ampreadoutlbl_ = new QLabel( QStringLiteral("振幅 — · 归一化 —") );
    ampreadoutlbl_->setAlignment( Qt::AlignRight );
    ampreadoutlbl_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
    QHBoxLayout* ampctl = new QHBoxLayout;
    ampctl->addWidget( ampstatus_ );
    ampctl->addStretch( 1 );
    ampctl->addWidget( ampreadoutlbl_ );
    secpagelay->addLayout( ampctl );

    // 工具栏已移入剖面页内部；主布局只保留页签控件。
    cl->addWidget( viewtabs_ );

    QObject::connect( resetbtn, &QPushButton::clicked, this,
		      [this](){ resetView(); } );
    QObject::connect( defbtn, &QPushButton::clicked, this, [this](){
	if ( secdir_ ) secdir_->setCurrentIndex( 0 );
	if ( palettecombo_ ) palettecombo_->setCurrentIndex( 0 );
	if ( rangecombo_ ) rangecombo_->setCurrentIndex( 0 );
	if ( amppercentile_ ) amppercentile_->setCurrentIndex( 1 );
	if ( ampunits_ ) ampunits_->setCurrentIndex( 0 );
	if ( ampgainslider_ ) ampgainslider_->setValue( 100 );
	if ( reversepal_ ) reversepal_->setChecked( false );
	ampgain_ = 1.0;
	showhorizon_->setChecked( true );
	applyTimeSample( nsamp_>0 ? nsamp_/2 : 0 );
	refreshAmplitudePanel();
	renderView();
    } );
    QObject::connect( horbtn, &QPushButton::clicked, this,
		      [this](){ importHorizon(); } );

    gscene_ = new QGraphicsScene( this );
    gview_ = new QGraphicsView( gscene_ );
    gview_->setRenderHint( QPainter::Antialiasing, false );
    gview_->setMinimumHeight( 260 );
    // 三维页需要拖拽旋转 / 滚轮缩放。Qt 的鼠标/滚轮事件实际发给
    // QGraphicsView 内部的 viewport，过滤器必须装在 viewport 上；同时
    // 关掉视图自带的拖拽与滚动条，否则拖动只会平移画面。
    gview_->setDragMode( QGraphicsView::NoDrag );
    gview_->setHorizontalScrollBarPolicy( Qt::ScrollBarAlwaysOff );
    gview_->setVerticalScrollBarPolicy( Qt::ScrollBarAlwaysOff );
    gview_->viewport()->installEventFilter( this );
    gview_->setMouseTracking( true );
    // 图形视图与右侧振幅面板放在同一横向容器，随页签整体挂载。
    if ( visualarea_ && visualarea_->layout() )
    {
	QHBoxLayout* hbl = static_cast<QHBoxLayout*>( visualarea_->layout() );
	hbl->insertWidget( 0, gview_ );
	hbl->setStretchFactor( gview_, 1 );
    }
    attachGraphicsView();
    // 验收/演示钩子：直接停在展开振幅面板的状态。
    if ( qgetenv("OD_GEODEVKIT_AMP_PANEL")=="1" )
	setAmplitudePanelOpen( true );
    // 压力验收：导入数据后自动多次切换面板/色标，验证左右高度不再分叉。
    if ( qgetenv("OD_GEODEVKIT_AMP_STRESS")=="1" )
    {
	setAmplitudePanelOpen( true );
	QTimer::singleShot( 36000, this, [this](){ setAmplitudePanelOpen(false); } );
	QTimer::singleShot( 37000, this, [this](){
	    setAmplitudePanelOpen(true);
	    if ( palettecombo_ ) palettecombo_->setCurrentIndex(1);
	} );
	QTimer::singleShot( 38000, this, [this](){ setAmplitudePanelOpen(false); } );
	QTimer::singleShot( 39000, this, [this](){
	    setAmplitudePanelOpen(true);
	    if ( palettecombo_ ) palettecombo_->setCurrentIndex(0);
	} );
    }

    QHBoxLayout* loghdr = new QHBoxLayout;
    loghdr->addWidget( new QLabel(QStringLiteral("计算日志")) );
    QPushButton* refreshlog = new QPushButton( QStringLiteral("刷新日志") );
    loghdr->addStretch( 1 ); loghdr->addWidget( refreshlog );
    cl->addLayout( loghdr );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 130 );
    cl->addWidget( logfld_ );
    QObject::connect( refreshlog, &QPushButton::clicked, this, [this](){
	logMsg( QStringLiteral("日志已刷新（当前会话共 %1 行）")
		.arg(logfld_->document()->lineCount()) ); } );
    split->addWidget( center );

    // right panel ---------------------------------------------------------
    QWidget* right = new QWidget;
    inspectorlay_ = new QVBoxLayout( right );
    QLabel* il = new QLabel( QStringLiteral("模块参数") );
    il->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    inspectorlay_->addWidget( il );
    inspector_ = new QWidget;
    inspectorlay_->addWidget( inspector_ );
    inspectorlay_->addStretch( 1 );
    // 三栏宽度固定：右侧参数面板收窄以让出中间剖面区，切换模块不跳动。
    right->setFixedWidth( 350 );
    right->setSizePolicy( QSizePolicy::Fixed, QSizePolicy::Expanding );
    split->addWidget( right );

    split->setChildrenCollapsible( false );
    split->setStretchFactor( 0, 0 );
    split->setStretchFactor( 1, 1 );
    split->setStretchFactor( 2, 0 );
    split->setSizes( QList<int>() << 210 << 850 << 350 );
    if ( split->handle( 1 ) ) split->handle( 1 )->setDisabled( true );
    if ( split->handle( 2 ) ) split->handle( 2 )->setDisabled( true );
    root->addWidget( split, 1 );

    QHBoxLayout* footer = new QHBoxLayout;
    footer->addWidget( new QLabel(QStringLiteral("项目：当前工区")) );
    footer->addWidget( new QLabel(QStringLiteral("执行：C++ 原生 / MATLAB 引擎 可切换")) );
    footer->addStretch( 1 );
    footer->addWidget( new QLabel(QStringLiteral("数据体 · 沿层属性 · U-Net")) );
    root->addLayout( footer );

    // 默认流程：与原软件一致，共 8 个节点，包含「层位导入与校核」。
    addNode( QStringLiteral("source") );
    addNode( QStringLiteral("wavelet") );
    addNode( QStringLiteral("horizon") );
    addNode( QStringLiteral("attributes") );
    addNode( QStringLiteral("unet") );
    addNode( QStringLiteral("posterior") );
    addNode( QStringLiteral("confusion") );
    addNode( QStringLiteral("output") );
    // 默认流程不算用户编辑，清空撤销栈。
    flowundo_.clear(); flowundosel_.clear();
    refreshFlowList();
}


QWidget* uiGeoDevKitWorkbenchDlg::buildFlowPage()
{
    // 与原软件「流程图」视图一致：点阵画布 + 居中纵向节点卡片，
    // 卡片之间用连接线串起来；点击卡片即选中对应流程模块。
    flowpage_ = new QWidget;
    QVBoxLayout* l = new QVBoxLayout( flowpage_ );
    l->setContentsMargins( 12, 10, 12, 10 );
    l->setSpacing( 6 );

    QHBoxLayout* head = new QHBoxLayout;
    head->addWidget( new QLabel( QStringLiteral(
	"左侧点击添加 · 画布点击选中 · 右侧删除") ) );
    head->addStretch( 1 );
    flowcountlbl_ = new QLabel( QStringLiteral("0 个节点") );
    flowcountlbl_->setStyleSheet(
	QStringLiteral("color:#687b92;font-size:12px;") );
    head->addWidget( flowcountlbl_ );
    l->addLayout( head );

    GeoDevFlowCanvas* canvas = new GeoDevFlowCanvas;
    canvas->setObjectName( QStringLiteral("flowCanvas") );
    QVBoxLayout* cv = new QVBoxLayout( canvas );
    cv->setContentsMargins( 8, 8, 8, 8 );
    cv->setSpacing( 0 );
    cv->setAlignment( Qt::AlignHCenter | Qt::AlignTop );
    flowcards_ = new QWidget;
    flowcards_->setFixedWidth( 430 );
    flowcards_->setSizePolicy( QSizePolicy::Fixed, QSizePolicy::Expanding );
    QVBoxLayout* cardslay = new QVBoxLayout( flowcards_ );
    cardslay->setContentsMargins( 0, 0, 0, 0 );
    cardslay->setSpacing( 0 );
    cardslay->setAlignment( Qt::AlignHCenter | Qt::AlignTop );
    cv->addWidget( flowcards_ );
    l->addWidget( canvas, 1 );

    refreshFlowPage();
    return flowpage_;
}


void uiGeoDevKitWorkbenchDlg::refreshFlowPage()
{
    if ( !flowcards_ ) return;
    QVBoxLayout* cardslay = qobject_cast<QVBoxLayout*>( flowcards_->layout() );
    if ( !cardslay ) return;
    while ( QLayoutItem* it = cardslay->takeAt(0) )
    {
	if ( it->widget() ) it->widget()->deleteLater();
	delete it;
    }
    if ( flowcountlbl_ )
	flowcountlbl_->setText( QStringLiteral("%1 个节点").arg(nodes_.size()) );
    nodestatus_.resize( nodes_.size() );

    const QString glyphs[] = { QStringLiteral("▧"), QStringLiteral("∿"),
	QStringLiteral("⌁"), QStringLiteral("▦"), QStringLiteral("◇"),
	QStringLiteral("◐"), QStringLiteral("▦"), QStringLiteral("▤") };
    const QString accents[] = { QStringLiteral("#2f62bb"),
	QStringLiteral("#7b61c9"), QStringLiteral("#2e8b78"),
	QStringLiteral("#8a5ccf"), QStringLiteral("#5f6fc9"),
	QStringLiteral("#9a67c7"), QStringLiteral("#b06a9e"),
	QStringLiteral("#3f7fb5") };

    for ( int i=0; i<nodes_.size(); i++ )
    {
	const WBNode& n = nodes_[i];
	const QString type = n.type;
	int gi = 0;
	if ( type==QStringLiteral("wavelet") ) gi = 1;
	else if ( type==QStringLiteral("horizon") ) gi = 2;
	else if ( type==QStringLiteral("attributes") ) gi = 3;
	else if ( type==QStringLiteral("unet") ) gi = 4;
	else if ( type==QStringLiteral("posterior") ) gi = 5;
	else if ( type==QStringLiteral("confusion") ) gi = 6;
	else if ( type==QStringLiteral("output") ) gi = 7;

	const QString sm = nodeSummary( n );
	const QString status = i<nodestatus_.size() ? nodestatus_[i] : QString();
	QPushButton* card = new QPushButton;
	card->setCheckable( true );
	card->setChecked( i==selnode_ );
	card->setFixedWidth( 420 );
	card->setMinimumHeight( 58 );
	card->setCursor( Qt::PointingHandCursor );
	card->setObjectName( QStringLiteral("flowNodeCard") );
	card->setProperty( "flowRow", i );
	card->setProperty( "flowAccent", accents[gi] );
	card->setStyleSheet( flowCardStyle( accents[gi], i==selnode_, status ) );
	card->setText( QStringLiteral("%1  %2\n%3").arg(
	    glyphs[gi], nodeName(type), sm.isEmpty()?QStringLiteral("—"):sm ) );
	// 状态文字浮在卡片右上角，与原软件「计算中 / 执行完成」位置一致；
	// 透明于鼠标事件，不挡住卡片点击选中。
	QLabel* stlbl = new QLabel( card );
	stlbl->setObjectName( QStringLiteral("flowStatus") );
	stlbl->setAlignment( Qt::AlignRight | Qt::AlignVCenter );
	stlbl->setAttribute( Qt::WA_TransparentForMouseEvents );
	stlbl->setGeometry( card->width()-78, 10, 68, 18 );
	stlbl->setText( status );
	stlbl->setVisible( !status.isEmpty() );
	stlbl->setStyleSheet( QStringLiteral(
	    "color:%1;font-size:11px;background:transparent;" )
	    .arg( status==QStringLiteral("计算中")
		? QStringLiteral("#2aa17f") : QStringLiteral("#2f62bb") ) );
	stlbl->raise();
	QObject::connect( card, &QPushButton::clicked, this, [this,i](){
	    selectNode( i );
	    setStatus( QStringLiteral("流程图 · 已选中 %1").arg(i+1) );
	} );
	cardslay->addWidget( card );

	if ( i+1<nodes_.size() )
	{
	    QHBoxLayout* conn = new QHBoxLayout;
	    conn->setContentsMargins( 0, 0, 0, 0 );
	    conn->setSpacing( 0 );
	    conn->addStretch( 1 );
	    QFrame* line = new QFrame;
	    line->setFrameShape( QFrame::VLine );
	    line->setFrameShadow( QFrame::Plain );
	    line->setFixedHeight( 18 );
	    line->setLineWidth( 2 );
	    line->setStyleSheet( QStringLiteral("color:#b8c6d6;") );
	    conn->addWidget( line );
	    conn->addStretch( 1 );
	    cardslay->addLayout( conn );
	}
    }
    cardslay->addStretch( 1 );
}


QWidget* uiGeoDevKitWorkbenchDlg::buildUnetPage()
{
    // 与原软件的「U-Net 训练与预测」卡片对齐：训练数据 / 训练标签 /
    // 待预测数据三个入口，配对核对，训练与推理动作，状态与帮助。
    QWidget* page = new QWidget;
    QVBoxLayout* l = new QVBoxLayout( page );
    l->setContentsMargins( 8, 8, 8, 8 );

    QHBoxLayout* head = new QHBoxLayout;
    QLabel* h = new QLabel( QStringLiteral("U-Net 训练与预测") );
    h->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;") );
    head->addWidget( h );
    head->addWidget( new QLabel( QStringLiteral(
	"当前模型：内置 U-Net · 单通道 · 背景 / 断层" ) ) );
    head->addStretch( 1 );
    QPushButton* parambtn = new QPushButton( QStringLiteral("训练参数") );
    head->addWidget( parambtn );
    QObject::connect( parambtn, &QPushButton::clicked, this, [this](){
	for ( int i=0; i<nodes_.size(); i++ )
	    if ( nodes_[i].type==QStringLiteral("unet") )
	    { selectNode( i ); break; }
    } );
    l->addLayout( head );

    QHBoxLayout* cards = new QHBoxLayout;
    auto card = [this,cards]( const QString& title,const QString& btntext,
	    QLabel*& info,bool images ) {
	QGroupBox* g = new QGroupBox( title );
	QVBoxLayout* gl = new QVBoxLayout( g );
	info = new QLabel( QStringLiteral("未选择文件夹") );
	info->setWordWrap( true );
	info->setMinimumHeight( 42 );
	gl->addWidget( info, 1 );
	QPushButton* b = new QPushButton( btntext );
	gl->addWidget( b );
	cards->addWidget( g );
	QObject::connect( b, &QPushButton::clicked, this, [this,images](){
	    chooseUnetFolder( images );
	} );
    };
    card( QStringLiteral("01 训练数据"), QStringLiteral("选择数据文件夹"),
	  unetdatainfo_, true );
    card( QStringLiteral("02 训练标签"), QStringLiteral("选择标签文件夹"),
	  unetlabelinfo_, false );
    QGroupBox* g3 = new QGroupBox( QStringLiteral("03 待预测数据") );
    QVBoxLayout* gl3 = new QVBoxLayout( g3 );
    unetpredinfo_ = new QLabel( QStringLiteral("尚未选择预测图") );
    unetpredinfo_->setWordWrap( true );
    unetpredinfo_->setMinimumHeight( 42 );
    gl3->addWidget( unetpredinfo_, 1 );
    QPushButton* pickpred = new QPushButton( QStringLiteral("选择预测 PNG") );
    gl3->addWidget( pickpred );
    cards->addWidget( g3 );
    QObject::connect( pickpred, &QPushButton::clicked, this,
		      [this](){ importAttributeImage(); } );
    l->addLayout( cards );

    QHBoxLayout* pairhdr = new QHBoxLayout;
    pairhdr->addWidget( new QLabel( QStringLiteral("数据与标签配对") ) );
    unetpairinfo_ = new QLabel( QStringLiteral("尚未选择文件夹") );
    pairhdr->addWidget( unetpairinfo_, 1 );
    QPushButton* refreshpairs = new QPushButton( QStringLiteral("刷新配对") );
    pairhdr->addWidget( refreshpairs );
    QObject::connect( refreshpairs, &QPushButton::clicked, this,
		      [this](){ refreshUnetPairs(); } );
    l->addLayout( pairhdr );
    unetpairlist_ = new QListWidget;
    unetpairlist_->setMaximumHeight( 96 );
    l->addWidget( unetpairlist_ );

    QHBoxLayout* engrow = new QHBoxLayout;
    engrow->addWidget( new QLabel( QStringLiteral("训练引擎") ) );
    trainenginecombo_ = new QComboBox;
    trainenginecombo_->addItems( { QStringLiteral("C++ 原生（无需 MATLAB）"),
				   QStringLiteral("MATLAB trainNetwork"),
				   QStringLiteral("Python 引擎（NumPy/ONNX）") } );
    trainenginecombo_->setToolTip( QStringLiteral(
	"C++ 原生：自研前向/反向训练，直接读写 ONNX 权重，无需 MATLAB；\n"
	"MATLAB trainNetwork：沿用现有 .mat 权重脚本；\n"
	"Python 引擎：纯 NumPy + onnx 明文训练脚本，产出 ONNX，无需 torch/MATLAB。") );
    engrow->addWidget( trainenginecombo_ );
    engrow->addStretch( 1 );
    l->addLayout( engrow );

    QHBoxLayout* acts = new QHBoxLayout;
    unettrainbtn_ = new QPushButton( QStringLiteral("开始训练") );
    unetstopbtn_ = new QPushButton( QStringLiteral("停止训练") );
    unetpredbtn_ = new QPushButton( QStringLiteral("执行预测") );
    unetlookbtn_ = new QPushButton( QStringLiteral("查看预测结果") );
    unetevalpbtn_ = new QPushButton( QStringLiteral("评价当前预测") );
    unetsavebtn_ = new QPushButton( QStringLiteral("保存模型") );
    unetimpbtn_ = new QPushButton( QStringLiteral("导入模型") );
    // 开始训练是主按钮（蓝色），与参考软件一致；停止训练初始不可用。
    unettrainbtn_->setStyleSheet( QStringLiteral(
	"background:#5b7fc7;color:white;border-color:#5b7fc7;" ) );
    unetstopbtn_->setEnabled( false );
    acts->addWidget( unettrainbtn_ ); acts->addWidget( unetstopbtn_ );
    acts->addWidget( unetpredbtn_ );
    acts->addWidget( unetlookbtn_ ); acts->addWidget( unetevalpbtn_ );
    acts->addWidget( unetsavebtn_ ); acts->addWidget( unetimpbtn_ );
    l->addLayout( acts );

    // 训练完成统计卡（对齐原软件 training-stats）：训练样本 / 验证样本 /
    // 最终训练损失 / 验证损失。训练完成后由 runTrainingCpp/runTraining 填充。
    QHBoxLayout* tstats = new QHBoxLayout;
    auto statcard = [this,tstats]( const QString& title,QLabel*& val ){
	QFrame* card = new QFrame;
	card->setStyleSheet( QStringLiteral(
	    "QFrame{background:#fff;border:1px solid #dce4ef;border-radius:6px;}" ) );
	QVBoxLayout* cv = new QVBoxLayout( card );
	cv->setContentsMargins( 6,6,6,6 );
	QLabel* t = new QLabel( title );
	t->setAlignment( Qt::AlignCenter );
	t->setStyleSheet( QStringLiteral("color:#64748b;font-size:11px;") );
	val = new QLabel( QStringLiteral("—") );
	val->setAlignment( Qt::AlignCenter );
	val->setMinimumHeight( 24 );
	val->setStyleSheet( QStringLiteral(
	    "color:#253d5d;font-size:15px;font-weight:bold;" ) );
	cv->addWidget( t ); cv->addWidget( val );
	tstats->addWidget( card, 1 );
    };
    statcard( QStringLiteral("训练样本"), traintotalval_ );
    statcard( QStringLiteral("验证样本"), trainvalval_ );
    statcard( QStringLiteral("最终训练损失"), trainlossval_ );
    statcard( QStringLiteral("验证损失"), trainvallossval_ );
    l->addLayout( tstats );

    QObject::connect( unettrainbtn_, &QPushButton::clicked, this, [this](){
	runTraining( true ); } );
    QObject::connect( unetstopbtn_, &QPushButton::clicked, this, [this](){
	runTraining( false ); } );
    QObject::connect( unetpredbtn_, &QPushButton::clicked, this, [this](){ runUnet(); } );
    QObject::connect( unetlookbtn_, &QPushButton::clicked, this, [this](){
	viewPrediction(); } );
    QObject::connect( unetevalpbtn_, &QPushButton::clicked, this, [this](){
	for ( int i=0; i<nodes_.size(); i++ )
	    if ( nodes_[i].type==QStringLiteral("posterior")
	      || nodes_[i].type==QStringLiteral("confusion") )
		nodes_[i].params.insert( QStringLiteral("source"),
					 QStringLiteral("U-Net 模型") );
	refreshFlowList(); viewEvaluation(); } );
    QObject::connect( unetsavebtn_, &QPushButton::clicked, this, [this](){ saveModel(); } );
    QObject::connect( unetimpbtn_, &QPushButton::clicked, this, [this](){
	importUnetModel(); } );

    unetstatus_ = new QLabel( QStringLiteral("就绪：选择数据后可执行预测；训练需要配套 PNG 样本与标签。") );
    unetstatus_->setWordWrap( true );
    l->addWidget( unetstatus_ );
    l->addWidget( new QLabel( QStringLiteral(
	"训练标签只用于训练；预测评价使用「后验概率 / 混淆矩阵」中单独导入的真实标签。\n"
	"训练完成后请用「保存模型」保留权重，并可在「计算环境」中切换推理后端。") ) );
    l->addStretch( 1 );

    QObject::connect( viewtabs_, &QTabWidget::currentChanged, page, [this](int idx){
	if ( idx==TabUnet ) refreshUnetPairs();
    } );
    refreshUnetPairs();
    return page;
}


// ====================================================================
// 属性页（对齐参考软件 attribute-panel）：展示沿层属性图 + 色标 + 元信息。
// ====================================================================
QWidget* uiGeoDevKitWorkbenchDlg::buildAttrPage()
{
    QWidget* page = new QWidget;
    QVBoxLayout* l = new QVBoxLayout( page );
    l->setContentsMargins( 10,8,10,8 );
    l->setSpacing( 6 );

    QHBoxLayout* head = new QHBoxLayout;
    QLabel* h = new QLabel( QStringLiteral("沿层属性") );
    h->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;") );
    head->addWidget( h );
    head->addStretch( 1 );
    head->addWidget( new QLabel( QStringLiteral(
	"数据源：沿层属性计算 / 导入属性 PNG") ) );
    l->addLayout( head );

    QHBoxLayout* ctl = new QHBoxLayout;
    ctl->addWidget( new QLabel( QStringLiteral("色标") ) );
    attrpalcombo_ = new QComboBox;
    attrpalcombo_->addItems( { QStringLiteral("地震振幅色标"),
	QStringLiteral("红白蓝"), QStringLiteral("灰度"),
	QStringLiteral("断层概率") } );
    ctl->addWidget( attrpalcombo_ );
    ctl->addStretch( 1 );
    attrviewinfo_ = new QLabel( QStringLiteral("尚未计算属性") );
    attrviewinfo_->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
    ctl->addWidget( attrviewinfo_ );
    l->addLayout( ctl );

    attrview_ = new QLabel;
    attrview_->setAlignment( Qt::AlignCenter );
    attrview_->setMinimumHeight( 360 );
    attrview_->setStyleSheet( QStringLiteral(
	"background:#111c2b;border:1px solid #2a3b50;border-radius:6px;" ) );
    l->addWidget( attrview_, 1 );

    QObject::connect( attrpalcombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ refreshAttrPage(); } );
    refreshAttrPage();
    return page;
}


void uiGeoDevKitWorkbenchDlg::refreshAttrPage()
{
    if ( !attrview_ ) return;
    if ( attr_.empty() )
    {
	attrview_->setText( QStringLiteral(
	    "请先执行「沿层属性计算」或导入属性 PNG。") );
	attrview_->setStyleSheet( QStringLiteral(
	    "background:#111c2b;color:#8aa0bb;border:1px solid #2a3b50;"
	    "border-radius:6px;font-size:13px;" ) );
	if ( attrviewinfo_ )
	    attrviewinfo_->setText( QStringLiteral("尚未计算属性") );
	return;
    }
    attrview_->setStyleSheet( QStringLiteral(
	"background:#111c2b;border:1px solid #2a3b50;border-radius:6px;" ) );
    const int w = attrfromfile_ && attrimgw_>0 ? attrimgw_ : gridw_;
    const int h = attrfromfile_ && attrimgh_>0 ? attrimgh_ : gridh_;
    if ( w<=0 || h<=0 ) return;
    const float mn = *std::min_element( attr_.begin(), attr_.end() );
    const float mx = *std::max_element( attr_.begin(), attr_.end() );
    const QString pal = attrpalcombo_ ? attrpalcombo_->currentText()
				      : QStringLiteral("地震振幅色标");
    QImage img = gridImage( attr_, w, h, mn, mx, pal, false );
    if ( img.isNull() ) return;
    const QPixmap pm = QPixmap::fromImage( img );
    attrview_->setPixmap( pm.scaledToWidth(
	std::max( 200, attrview_->width()-16 ), Qt::SmoothTransformation ) );
    if ( attrviewinfo_ )
	attrviewinfo_->setText( QStringLiteral("%1 · %2×%3 · 范围 %4 ~ %5")
	    .arg( attrfromfile_ ? QStringLiteral("导入属性图") : QStringLiteral("沿层属性") )
	    .arg(w).arg(h).arg(mn,0,'g',4).arg(mx,0,'g',4) );
}


// ====================================================================
// 预测页（对齐参考软件 prediction-panel）：断层概率图 + 阈值滑块 +
// 概率色标 + Inline 剖面 / 复位视角 + 导出 PNG + 评价当前预测。
// ====================================================================
QWidget* uiGeoDevKitWorkbenchDlg::buildPredPage()
{
    QWidget* page = new QWidget;
    QVBoxLayout* l = new QVBoxLayout( page );
    l->setContentsMargins( 10,8,10,8 );
    l->setSpacing( 6 );

    QHBoxLayout* head = new QHBoxLayout;
    QLabel* h = new QLabel( QStringLiteral("U-Net 预测") );
    h->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;") );
    head->addWidget( h );
    predviewinfo_ = new QLabel( QStringLiteral("—") );
    predviewinfo_->setStyleSheet( QStringLiteral("color:#60758c;font-size:12px;") );
    head->addWidget( predviewinfo_ );
    head->addStretch( 1 );
    QPushButton* evcur = new QPushButton( QStringLiteral("评价当前预测") );
    evcur->setCursor( Qt::PointingHandCursor );
    head->addWidget( evcur );
    l->addLayout( head );

    QHBoxLayout* ctl = new QHBoxLayout;
    QComboBox* dircombo = new QComboBox;
    dircombo->addItems( { QStringLiteral("Inline 剖面"),
			  QStringLiteral("Crossline 剖面") } );
    predpalcombo_ = new QComboBox;
    predpalcombo_->addItems( { QStringLiteral("断层概率"),
	QStringLiteral("地震振幅色标"), QStringLiteral("红白蓝"),
	QStringLiteral("灰度") } );
    QPushButton* reset = new QPushButton( QStringLiteral("复位视角") );
    ctl->addWidget( dircombo ); ctl->addWidget( predpalcombo_ );
    ctl->addWidget( reset );
    ctl->addStretch( 1 );
    QLabel* dim = new QLabel( QStringLiteral("240 × 208 · Inline 概率") );
    dim->setStyleSheet( QStringLiteral("color:#8aa0bb;font-size:11px;") );
    ctl->addWidget( dim );
    l->addLayout( ctl );

    QHBoxLayout* thr = new QHBoxLayout;
    thr->addWidget( new QLabel( QStringLiteral("阈值") ) );
    predthrslider_ = new QSlider( Qt::Horizontal );
    predthrslider_->setRange( 0, 100 );
    predthrslider_->setValue( 50 );
    thr->addWidget( predthrslider_, 1 );
    predthrval_ = new QLabel( QStringLiteral("0.50") );
    predthrval_->setMinimumWidth( 40 );
    thr->addWidget( predthrval_ );
    // 断层概率色标（蓝→绿→红），与评价页一致。
    {
	QLabel* swatch = new QLabel;
	QPixmap sp( 160, 12 );
	QPainter pp( &sp );
	QLinearGradient g( 0,0,160,0 );
	g.setColorAt( 0.0, QColor(35,80,190) );
	g.setColorAt( 0.5, QColor(120,180,130) );
	g.setColorAt( 1.0, QColor(245,62,62) );
	pp.fillRect( sp.rect(), g ); pp.end();
	swatch->setPixmap( sp );
	thr->addWidget( swatch );
    }
    l->addLayout( thr );

    predview_ = new QLabel;
    predview_->setAlignment( Qt::AlignCenter );
    predview_->setMinimumHeight( 380 );
    predview_->setStyleSheet( QStringLiteral(
	"background:#111c2b;border:1px solid #2a3b50;border-radius:6px;" ) );
    l->addWidget( predview_, 1 );

    QHBoxLayout* foot = new QHBoxLayout;
    predviewstatus_ = new QLabel( QStringLiteral("尚未执行 U-Net 推理") );
    predviewstatus_->setStyleSheet( QStringLiteral("color:#8aa0bb;font-size:12px;") );
    foot->addWidget( predviewstatus_ );
    foot->addStretch( 1 );
    QPushButton* exppng = new QPushButton( QStringLiteral("导出 PNG") );
    exppng->setCursor( Qt::PointingHandCursor );
    foot->addWidget( exppng );
    l->addLayout( foot );

    QObject::connect( evcur, &QPushButton::clicked, this, [this](){
	for ( int i=0; i<nodes_.size(); i++ )
	    if ( nodes_[i].type==QStringLiteral("posterior")
	      || nodes_[i].type==QStringLiteral("confusion") )
		nodes_[i].params.insert( QStringLiteral("source"),
					 QStringLiteral("U-Net 模型") );
	refreshFlowList(); viewEvaluation(); } );
    QObject::connect( exppng, &QPushButton::clicked, this, [this](){ exportPredPNG(); } );
    QObject::connect( predthrslider_, &QSlider::valueChanged, this, [this](int v){
	if ( predthrval_ ) predthrval_->setText( QString::number(v/100.,'f',2) );
	refreshPredPage();
    } );
    QObject::connect( predpalcombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ refreshPredPage(); } );
    QObject::connect( reset, &QPushButton::clicked, this, [this](){
	if ( predthrslider_ ) predthrslider_->setValue(50);
	if ( predpalcombo_ ) predpalcombo_->setCurrentIndex(0);
	refreshPredPage();
    } );
    refreshPredPage();
    return page;
}


void uiGeoDevKitWorkbenchDlg::refreshPredPage()
{
    if ( !predview_ ) return;
    if ( !hasprob_ || prob_.empty() )
    {
	predview_->setText( QStringLiteral(
	    "请先执行 U-Net 推理或导入概率矩阵。") );
	predview_->setStyleSheet( QStringLiteral(
	    "background:#111c2b;color:#8aa0bb;border:1px solid #2a3b50;"
	    "border-radius:6px;font-size:13px;" ) );
	if ( predviewstatus_ )
	    predviewstatus_->setText( QStringLiteral("尚未执行 U-Net 推理") );
	if ( predviewinfo_ ) predviewinfo_->setText( QStringLiteral("—") );
	return;
    }
    predview_->setStyleSheet( QStringLiteral(
	"background:#111c2b;border:1px solid #2a3b50;border-radius:6px;" ) );
    const int w = probw_>0?probw_:gridw_, h = probh_>0?probh_:gridh_;
    if ( w<=0 || h<=0 ) return;
    const QString pal = predpalcombo_ ? predpalcombo_->currentText()
				      : QStringLiteral("断层概率");
    const float thr = predthrslider_ ? predthrslider_->value()/100.f : 0.5f;
    QImage grid( w, h, QImage::Format_RGB32 );
    for ( int y=0; y<h; y++ )
	for ( int x=0; x<w; x++ )
	{
	    const float v = prob_[(size_t)y*w+x];
	    if ( pal==QStringLiteral("断层概率") )
	    {
		// 阈值以下为背景（深蓝），以上按 蓝→绿→红 渐变。
		QColor c;
		if ( v<thr ) c = QColor(18,34,58);
		else
		{
		    const float t = std::max(0.f,std::min(1.f,(v-thr)/(1.f-thr+1e-6f)));
		    c = QColor( (int)(35+210*t), (int)(80+100*t), (int)(190-130*t) );
		}
		grid.setPixel( x, y, c.rgb() );
	    }
	    else
	    {
		grid.setPixel( x, y, amplitudeColor(2.f*v-1.f, pal) );
	    }
	}
    const QPixmap pm = QPixmap::fromImage( grid );
    predview_->setPixmap( pm.scaledToWidth(
	std::max( 200, predview_->width()-16 ), Qt::SmoothTransformation ) );
    if ( predviewstatus_ )
	predviewstatus_->setText( QStringLiteral("已完成 U-Net 推理 · 阈值 %1")
	    .arg(thr,0,'f',2) );
    if ( predviewinfo_ )
	predviewinfo_->setText( QStringLiteral("自训练 U-Net · %1 · %2×%3")
	    .arg( attrfromfile_ ? QStringLiteral("导入属性图") : QStringLiteral("沿层属性") )
	    .arg(w).arg(h) );
}


void uiGeoDevKitWorkbenchDlg::exportPredPNG()
{
    const QPixmap pm = predview_ ? predview_->pixmap() : QPixmap();
    if ( pm.isNull() )
    {
	QMessageBox::information( this, QStringLiteral("导出 PNG"),
	    QStringLiteral("请先执行 U-Net 推理，生成断层概率图。") );
	return;
    }
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出断层概率图"),
	QDir::homePath() + QStringLiteral("/unet_prediction.png"),
	QStringLiteral("PNG 图像 (*.png)") );
    if ( fn.isEmpty() ) return;
    if ( pm.save(fn) )
    {
	logMsg( QStringLiteral("预测页已导出 PNG：%1").arg(fn) );
	setStatus( QStringLiteral("已导出断层概率图：%1").arg(QFileInfo(fn).fileName()) );
    }
    else
	QMessageBox::warning( this, QStringLiteral("导出 PNG"),
	    QStringLiteral("保存失败，请检查路径权限。") );
}


// ====================================================================
// 日志页（对齐参考软件 log-panel）：完整展示计算日志，可清空。
// ====================================================================
QWidget* uiGeoDevKitWorkbenchDlg::buildLogPage()
{
    QWidget* page = new QWidget;
    QVBoxLayout* l = new QVBoxLayout( page );
    l->setContentsMargins( 10,8,10,8 );
    l->setSpacing( 6 );

    QHBoxLayout* head = new QHBoxLayout;
    QLabel* h = new QLabel( QStringLiteral("计算日志") );
    h->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;") );
    head->addWidget( h );
    head->addStretch( 1 );
    QPushButton* clear = new QPushButton( QStringLiteral("清空日志") );
    head->addWidget( clear );
    l->addLayout( head );

    logpagefld_ = new QPlainTextEdit;
    logpagefld_->setReadOnly( true );
    logpagefld_->setStyleSheet( QStringLiteral(
	"QPlainTextEdit{background:#0e1622;color:#b9cee6;font-family:Consolas,"
	"monospace;font-size:12px;border:1px solid #2a3b50;border-radius:6px;}" ) );
    l->addWidget( logpagefld_, 1 );

    // 把已有日志镜像过来。
    if ( logfld_ ) logpagefld_->setPlainText( logfld_->toPlainText() );
    QObject::connect( clear, &QPushButton::clicked, this, [this](){
	if ( logpagefld_ ) logpagefld_->clear();
	if ( logfld_ ) logfld_->clear();
	logMsg( QStringLiteral("日志已清空") );
    } );
    return page;
}


void uiGeoDevKitWorkbenchDlg::evaluateExistingProbability()
{
    if ( !hasprob_ || prob_.empty() )
    {
	QMessageBox::information( this, QStringLiteral("评价已有概率"),
	    QStringLiteral("当前没有概率图。请先执行 U-Net 推理或导入概率矩阵。") );
	return;
    }
    if ( evalmode_==1 ) runConfusion(); else runPosterior();
}


void uiGeoDevKitWorkbenchDlg::chooseUnetFolder( bool images )
{
    const QString dir = QFileDialog::getExistingDirectory( this,
	images ? QStringLiteral("选择训练数据文件夹")
	       : QStringLiteral("选择训练标签文件夹") );
    if ( dir.isEmpty() ) return;
    const QStringList pngs = QDir(dir).entryList( QStringList() << QStringLiteral("*.png"),
				      QDir::Files, QDir::Name );
    if ( images ) { unetimdir_ = dir; unetimages_ = pngs; }
    else { unetlabdir_ = dir; unetlabels_ = pngs; }
    logMsg( QStringLiteral("%1：%2 · 找到 %3 张 PNG")
	    .arg( images ? QStringLiteral("训练数据") : QStringLiteral("训练标签") )
	    .arg(dir).arg(pngs.size()) );
    refreshUnetPairs();
}


void uiGeoDevKitWorkbenchDlg::refreshUnetPairs()
{
    if ( unetdatainfo_ )
	unetdatainfo_->setText( unetimdir_.isEmpty()
	    ? QStringLiteral("未选择文件夹")
	    : QStringLiteral("%1\n%2 张 PNG")
		.arg(unetimdir_).arg(unetimages_.size()) );
    if ( unetlabelinfo_ )
	unetlabelinfo_->setText( unetlabdir_.isEmpty()
	    ? QStringLiteral("未选择文件夹")
	    : QStringLiteral("%1\n%2 张 PNG")
		.arg(unetlabdir_).arg(unetlabels_.size()) );
    if ( unetpredinfo_ )
	unetpredinfo_->setText( attr_.empty()
	    ? QStringLiteral("尚未选择预测图")
	    : QStringLiteral("当前沿层属性 / 导入图\n%1 × %2")
		.arg(gridw_).arg(gridh_) );

    QMap<QString,QString> labels;
    for ( const QString& f : unetlabels_ )
	labels.insert( QFileInfo(f).completeBaseName(), f );
    int npair = 0;
    QStringList pairs;
    for ( const QString& f : unetimages_ )
    {
	const QString key = QFileInfo(f).completeBaseName();
	if ( !labels.contains(key) ) continue;
	npair++;
	if ( pairs.size()<20 ) pairs << key + QStringLiteral(" → ") + labels.value(key);
    }
    int validation = 20;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    validation = nodes_[i].params.value(QStringLiteral("validation"),QStringLiteral("20")).toInt();
	    break;
	}
    const int nval = npair*std::max(0,std::min(50,validation))/100;
    if ( unetpairinfo_ )
	unetpairinfo_->setText( npair
	    ? QStringLiteral("%1 对 · 训练 %2 对 / 验证 %3 对（同名匹配）")
		.arg(npair).arg(npair-nval).arg(nval)
	    : QStringLiteral("选择数据与标签文件夹后，在这里核对配对关系。") );
    if ( unetpairlist_ )
    {
	unetpairlist_->clear();
	unetpairlist_->addItems( pairs );
	if ( npair>(int)pairs.size() )
	    unetpairlist_->addItem( QStringLiteral("… 其余 %1 对").arg(npair-pairs.size()) );
    }
    if ( unetstatus_ && !usermodel_.isEmpty() )
	unetstatus_->setText( QStringLiteral("当前权重：%1").arg(usermodel_) );
}


void uiGeoDevKitWorkbenchDlg::importUnetModel()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入 U-Net 模型"), QString(),
	QStringLiteral("模型文件 (*.onnx *.mat);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;
    usermodel_ = fn;
    if ( fn.endsWith(QStringLiteral(".mat"),Qt::CaseInsensitive) )
    {
	matlabmodel_ = fn;
	saveBackend();
    }
    if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("当前权重：%1").arg(fn) );
    logMsg( QStringLiteral("已导入 U-Net 权重：%1").arg(fn) );
    setStatus( QStringLiteral("U-Net 权重已导入") );
}


void uiGeoDevKitWorkbenchDlg::connectSignals()
{
    if ( backendcombo_ )
	QObject::connect( backendcombo_,
	    QOverload<int>::of(&QComboBox::currentIndexChanged),
	    this, [this](int idx){ setBackend(idx); } );
    QObject::connect( modtab_, &QTabBar::currentChanged, this, [this](int idx){
	flowhint_->setText( idx==0
	    ? QStringLiteral("流程：数据体导入 → 小波分解重构 → 层位导入与校核 → 沿层属性 → U-Net → 后验概率 → 混淆矩阵 → 结果展示")
	    : QStringLiteral("数据体浏览：原始体 / 小波重构体共享切片位置；剖面 · 平面 · 三维") );
	setStatus( idx==0 ? QStringLiteral("DWT-U-Net 属性识别")
			  : QStringLiteral("数据体浏览") );
	renderView();
    } );
    QObject::connect( dataList_, &QListWidget::itemClicked, this,
		      [this](QListWidgetItem* it){
	const int r = dataList_->row( it );
	if ( r==0 ) importSegy();
	else if ( r==1 ) loadBuiltinSample();
	else if ( r==2 ) loadDemo();
    } );
    QObject::connect( flowlist_, &QListWidget::itemClicked, this,
		      [this](QListWidgetItem* it){ selectNode( flowlist_->row(it) ); } );
    QObject::connect( viewtabs_, &QTabWidget::currentChanged, this,
		      [this](int idx){
			  attachGraphicsView();
			  if ( idx==TabAttr ) { refreshAttrPage(); return; }
			  if ( idx==TabPred ) { refreshPredPage(); return; }
			  if ( idx==TabLog )
			  {
			      // 进入日志页时同步一次底部日志，补齐构建期消息。
			      if ( logpagefld_ && logfld_ &&
				   logpagefld_->toPlainText()!=logfld_->toPlainText() )
				  logpagefld_->setPlainText( logfld_->toPlainText() );
			      return;
			  }
			  if ( idx!=TabFlow && idx!=TabUnet ) renderView();
		      } );
    QObject::connect( srccombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int idx){
	switch ( idx )
	{
	    case 0: datasource_ = QStringLiteral("original"); break;
	    case 1: datasource_ = QStringLiteral("processed"); break;
	    case 2: datasource_ = QStringLiteral("attribute"); break;
	    case 3: datasource_ = QStringLiteral("result"); break;
	    default: return;
	}
	++texversion_;   // 切换显示源后三维纹理必须重建
	renderView();
	if ( src3doriginal_ && src3dprocessed_ )
	{
	    src3doriginal_->setChecked( datasource_==QStringLiteral("original") );
	    src3dprocessed_->setChecked( datasource_==QStringLiteral("processed") );
	}
	if ( srcsecoriginal_ && srcsecprocessed_ )
	{
	    srcsecoriginal_->setChecked( idx==0 );
	    srcsecprocessed_->setChecked( idx==1 );
	}
    } );
    QObject::connect( srcsecoriginal_, &QPushButton::clicked, this, [this](){
	if ( srccombo_ ) srccombo_->setCurrentIndex( 0 );
    } );
    QObject::connect( srcsecprocessed_, &QPushButton::clicked, this, [this](){
	if ( srccombo_ ) srccombo_->setCurrentIndex( 1 );
    } );
    QObject::connect( palettecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ refreshAmplitudePanel(); renderView(); } );
    QObject::connect( rangecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ refreshAmplitudePanel(); renderView(); } );
    QObject::connect( amppercentile_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ refreshAmplitudePanel(); renderView(); } );
    QObject::connect( ampunits_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ refreshAmplitudePanel(); renderView(); } );
    QObject::connect( ampgainslider_, &QSlider::valueChanged, this, [this](int v){
	ampgain_ = v/100.0;
	if ( ampgainlbl_ )
	    ampgainlbl_->setText( QStringLiteral("%1×")
		.arg(QString::number(ampgain_,'f',2)) );
	refreshAmplitudePanel(); renderView();
    } );
    QObject::connect( reversepal_, &QCheckBox::toggled, this,
		      [this](){ refreshAmplitudePanel(); renderView(); } );
    auto applymanualrange = [this](){
	if ( !ampmin_ || !ampmax_ ) return;
	const double lo = ampmin_->value(), hi = ampmax_->value();
	if ( lo>=0. || hi<=0. )
	{
	    if ( amperrorlbl_ )
		amperrorlbl_->setText( QStringLiteral("手动下限需小于 0，上限需大于 0。") );
	    return;
	}
	ampmanuallo_ = lo; ampmanualhi_ = hi;
	if ( amperrorlbl_ ) amperrorlbl_->clear();
	refreshAmplitudePanel(); renderView();
    };
    QObject::connect( ampmin_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [applymanualrange](double){ applymanualrange(); } );
    QObject::connect( ampmax_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [applymanualrange](double){ applymanualrange(); } );
    QObject::connect( samplespin_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](int v){ applyTimeSample( v ); } );
    QObject::connect( secdir_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ renderView(); } );
    QObject::connect( ilslider_, &QSlider::valueChanged, this, [this](int v){
	slicei_ = v;
	if ( illabel_ && slicei_>=0 && slicei_<il_.size() )
	    illabel_->setText( QString::number((int)il_[slicei_]) );
	renderView();
    } );
    QObject::connect( xlslider_, &QSlider::valueChanged, this, [this](int v){
	slicex_ = v;
	if ( xllabel_ && slicex_>=0 && slicex_<xl_.size() )
	    xllabel_->setText( QString::number((int)xl_[slicex_]) );
	renderView();
    } );
    QObject::connect( timeslider_, &QSlider::valueChanged, this,
		      [this](int v){ applyTimeSample( v ); } );
    QObject::connect( showhorizon_, &QCheckBox::toggled, this,
		      [this](){ renderView(); } );
}


void uiGeoDevKitWorkbenchDlg::refreshVolumeList()
{
    vols_ = collectSeismicVolumes();
    if ( volcombo_ ) volcombo_->clear();
    for ( int i=0; i<vols_.size(); i++ )
	if ( volcombo_ ) volcombo_->addItem( vols_[i].name );
    updateDataMeta();
}


void uiGeoDevKitWorkbenchDlg::pickVolume()
{
    refreshVolumeList();
    if ( vols_.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("打开数据"),
	    QStringLiteral("当前工区没有可用的三维地震体。请先用 OpendTect 导入 SEG-Y，或使用「合成体演示」。" ) );
	return;
    }
    QStringList names;
    for ( int i=0; i<vols_.size(); i++ )
	names << QStringLiteral("%1  %2").arg(i+1).arg(vols_[i].name);
    bool ok = false;
    const QString choice = QInputDialog::getItem( this, QStringLiteral("打开数据体"),
	QStringLiteral("选择三维地震体"), names, 0, false, &ok );
    if ( !ok || choice.isEmpty() ) return;
    const int idx = choice.section( ' ', 0, 0 ).toInt() - 1;
    if ( idx<0 || idx>=vols_.size() ) return;
    curmid_ = vols_[idx].mid;
    loadVolume();
}


void uiGeoDevKitWorkbenchDlg::updateSlicesFromFull()
{
    const size_t ngrid = (size_t)gridw_*gridh_;
    if ( ngrid<=0 || nsamp_<=0 ) return;
    if ( volumefull_.size()==ngrid*(size_t)nsamp_ )
    {
	orig_.resize( ngrid );
	for ( size_t k=0; k<ngrid; k++ )
	    orig_[k] = volumefull_[k*(size_t)nsamp_+(size_t)sampleidx_];
    }
    if ( !processedfull_.empty()
	 && processedfull_.size()==ngrid*(size_t)nsamp_ )
    {
	proc_.resize( ngrid );
	for ( size_t k=0; k<ngrid; k++ )
	    proc_[k] = processedfull_[k*(size_t)nsamp_+(size_t)sampleidx_];
    }
}


void uiGeoDevKitWorkbenchDlg::applyTimeSample( int idx )
{
    if ( nsamp_<=0 ) return;
    sampleidx_ = std::max( 0, std::min(nsamp_-1, idx) );
    if ( samplespin_ )
    {
	const QSignalBlocker blk( samplespin_ );
	samplespin_->setValue( sampleidx_ );
    }
    if ( timeslider_ )
    {
	const QSignalBlocker blk( timeslider_ );
	timeslider_->setValue( sampleidx_ );
    }
    if ( timelabel_ )
	timelabel_->setText( QStringLiteral("%1 ms")
	    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
    updateSlicesFromFull();
    updateDataMeta();
    renderView();
}


void uiGeoDevKitWorkbenchDlg::loadVolume()
{
    SeisTrcReader rdr( curmid_, Seis::Vol );
    if ( !rdr.prepareWork() )
    {
	QMessageBox::warning( this, QStringLiteral("打开数据"),
	    QStringLiteral("无法打开选中的三维地震体。") );
	return;
    }

    // 用工区真实测线号建立 [inline][crossline][time] 网格，
    // 与参考软件的 241×215×101 / Inline 1090–1330 / Crossline 1358–1572 对齐。
    // 必须用数据集自身的范围，而不是 Survey 全局范围：把 241×215 的
    // 外部 SEG-Y 导入 F3 Demo 工区时，SI() 仍是 100–750 / 300–1250。
    TrcKeyZSampling tkzs;
    const bool hasranges = SeisIOObjInfo(curmid_).getRanges( tkzs );
    const StepInterval<int> inlrg = hasranges ? tkzs.hsamp_.inlRange()
					      : SI().inlRange();
    const StepInterval<int> crlrg = hasranges ? tkzs.hsamp_.crlRange()
					      : SI().crlRange();
    const int ninl = inlrg.nrSteps()+1;
    const int nxline = crlrg.nrSteps()+1;
    if ( ninl>0 && nxline>0 && ninl*nxline<=2000000 )
    {
	gridh_ = ninl;   // Inline 数（Y 轴 / 剖面方向索引）
	gridw_ = nxline; // Crossline 数（X 轴）
    }
    const int want = gridw_*gridh_;
    il_.resize( gridh_ ); xl_.resize( gridw_ );
    for ( int i=0; i<gridh_; i++ )
	il_[i] = i<inlrg.nrSteps()+1 ? double(inlrg.atIndex(i)) : double(i);
    for ( int i=0; i<gridw_; i++ )
	xl_[i] = i<crlrg.nrSteps()+1 ? double(crlrg.atIndex(i)) : double(i);

    nsamp_ = 0; sampleidx_ = 0;
    realtraces_.clear(); volumefull_.clear();
    processedfull_.clear(); horizon_.clear(); horizonname_.clear();
    horizoninfo_.clear();
    ++texversion_;   // 三维正交切片纹理缓存失效
    orig_.assign( (size_t)want, 0.f );
    SeisTrc trc;
    int cnt = 0;
    std::vector<float> full;
    while ( rdr.get(trc) )
    {
	if ( !nsamp_ )
	{
	    nsamp_ = trc.size();
	    full.assign( (size_t)want*(size_t)nsamp_, 0.f );
	}
	const BinID bid = trc.info().binID();
	int ii = ( bid.inl()>=inlrg.start_ && bid.inl()<=inlrg.stop_ )
	       ? inlrg.nearestIndex( bid.inl() ) : cnt/gridw_;
	int jj = ( bid.crl()>=crlrg.start_ && bid.crl()<=crlrg.stop_ )
	       ? crlrg.nearestIndex( bid.crl() ) : cnt%gridw_;
	if ( ii<0 || ii>=gridh_ ) ii = cnt/gridw_;
	if ( jj<0 || jj>=gridw_ ) jj = cnt%gridw_;
	if ( ii>=gridh_ || jj>=gridw_ ) break;
	const size_t base = ((size_t)ii*gridw_+jj)*(size_t)nsamp_;
	for ( int s=0; s<nsamp_ && s<trc.size(); s++ )
	    full[base+(size_t)s] = trc.get( s, 0 );
	cnt++;
	if ( cnt>=want ) break;
    }
    if ( !cnt || nsamp_<=0 )
    {
	QMessageBox::warning( this, QStringLiteral("打开数据"),
	    QStringLiteral("选中体的道数为 0，无法读取。") );
	return;
    }

    volumefull_ = full;
    const StepInterval<float> zrg = hasranges ? tkzs.zsamp_ : SI().zRange(false);
    dt_ = ( zrg.step_>0.f ? zrg.step_ : 0.001f )*1000.0; // 秒 -> 毫秒
    t0_ = double(zrg.start_)*1000.0;
    sampleidx_ = nsamp_/2;
    slicei_ = gridh_/2;
    slicex_ = gridw_/2;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("horizon") )
	    nodes_[i].params.insert( QStringLiteral("time"),
		QString::number(t0_+sampleidx_*dt_,'f',1) );
    updateSlicesFromFull();

    const std::pair<std::vector<float>::const_iterator,
		    std::vector<float>::const_iterator> mm =
	std::minmax_element( volumefull_.begin(), volumefull_.end() );
    datamin_ = mm.first!=volumefull_.end() ? *mm.first : 0.f;
    datamax_ = mm.second!=volumefull_.end() ? *mm.second : 1.f;
    proc_ = orig_; attr_ = prob_ = std::vector<float>( (size_t)want, 0.f );
    attrimgw_ = attrimgh_ = 0; attrfromfile_ = false;
    probw_ = probh_ = 0;
    truth_.clear(); hasprob_=false; hastruth_=false; truthisdemo_=false;

    {
	const QSignalBlocker b1( samplespin_ ), b2( ilslider_ ),
			       b3( xlslider_ ), b4( timeslider_ );
	samplespin_->setRange( 0, nsamp_-1 );
	samplespin_->setValue( sampleidx_ );
	ilslider_->setRange( 0, gridh_-1 );
	ilslider_->setValue( slicei_ );
	xlslider_->setRange( 0, gridw_-1 );
	xlslider_->setValue( slicex_ );
	timeslider_->setRange( 0, nsamp_-1 );
	timeslider_->setValue( sampleidx_ );
	illabel_->setText( QString::number((int)il_[slicei_]) );
	xllabel_->setText( QString::number((int)xl_[slicex_]) );
    }
    if ( timelabel_ )
	timelabel_->setText( QStringLiteral("%1 ms")
	    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
    if ( ampstatus_ ) ampstatus_->setText( QStringLiteral(
	"当前体自动归一化 · 归一化 ±1 · %1×")
	.arg( QString::number(ampgain_,'f',2) ) );
    if ( showhorizon_ ) showhorizon_->setChecked( true );

    srccombo_->setEnabled( true );
    srccombo_->setCurrentIndex( 0 );
    datasource_ = QStringLiteral("original");
    updateDataMeta();
    renderView();
    logMsg( QStringLiteral("已载入数据体 %1：%2 道 × %3 采样（Inline %4–%5 / "
			   "Crossline %6–%7，%8 ms 起，%9 ms），振幅 %10 .. %11")
	    .arg(QString::fromUtf8(IOM().nameOf(curmid_)))
	    .arg(cnt).arg(nsamp_)
	    .arg((int)il_.first()).arg((int)il_.last())
	    .arg((int)xl_.first()).arg((int)xl_.last())
	    .arg(t0_,0,'f',1).arg(dt_,0,'f',1)
	    .arg(datamin_).arg(datamax_) );
    setStatus( QStringLiteral("数据体已载入") );
}


void uiGeoDevKitWorkbenchDlg::loadDemo()
{
    gridw_ = 240; gridh_ = 208;
    nsamp_ = 128; sampleidx_ = 100;
    const int want = gridw_*gridh_;
    orig_.resize( want );
    realtraces_.clear(); processedfull_.clear(); horizon_.clear();
    horizoninfo_.clear();
    // 与原软件一致：合成演示体没有外部层位文件，使用固定时间切片。
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("horizon") )
	{
	    nodes_[i].params.insert( QStringLiteral("mode"),
				     QStringLiteral("固定时间切片") );
	    nodes_[i].params.insert( QStringLiteral("time"), QStringLiteral("100.0") );
	}
    volumefull_.assign( (size_t)want*nsamp_, 0.f );
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    const int k = y*gridw_+x;
	    for ( int s=0; s<nsamp_; s++ )
	    {
		const double f = std::sin(x*0.11+s*0.013)*std::cos(y*0.07)
			   + 0.35*std::sin((x+y)*0.23+s*0.007);
		volumefull_[(size_t)k*nsamp_+s] =
			float( f*100. + (x*13+y*7+s)%17 );
	    }
	    orig_[k] = volumefull_[(size_t)k*nsamp_+sampleidx_];
	}
    il_.resize(gridh_); xl_.resize(gridw_);
    for ( int i=0; i<gridh_; i++ ) il_[i] = double(i);
    for ( int i=0; i<gridw_; i++ ) xl_[i] = double(i);
    dt_ = 1.0; t0_ = 0.0;
    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    proc_ = orig_; attr_ = prob_ = std::vector<float>(want,0.f);
    attrimgw_ = attrimgh_ = 0; attrfromfile_ = false;
    probw_ = probh_ = 0;
    truth_.clear(); hasprob_=false; hastruth_=false; truthisdemo_=false;
    curmid_.setUdf();
    slicei_ = gridh_/2; slicex_ = gridw_/2;
    {
	const QSignalBlocker b1( samplespin_ ), b2( ilslider_ ),
			       b3( xlslider_ ), b4( timeslider_ );
	samplespin_->setRange( 0, nsamp_-1 );
	samplespin_->setValue( sampleidx_ );
	ilslider_->setRange( 0, gridh_-1 ); ilslider_->setValue( slicei_ );
	xlslider_->setRange( 0, gridw_-1 ); xlslider_->setValue( slicex_ );
	timeslider_->setRange( 0, nsamp_-1 ); timeslider_->setValue( sampleidx_ );
	illabel_->setText( QString::number((int)il_[slicei_]) );
	xllabel_->setText( QString::number((int)xl_[slicex_]) );
    }
    if ( timelabel_ )
	timelabel_->setText( QStringLiteral("%1 ms")
	    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
    srccombo_->setEnabled( true );
    srccombo_->setCurrentIndex( 0 );
    updateDataMeta();
    renderView();
    logMsg( QStringLiteral("已生成合成体演示数据：%1×%2 网格，%3 采样。")
	    .arg(gridw_).arg(gridh_).arg(nsamp_) );
    setStatus( QStringLiteral("合成体已载入") );
}


void uiGeoDevKitWorkbenchDlg::loadBuiltinSample()
{
    // 与原软件「内置预测样例」一致：随软件附带一张寺河沿层属性图和同尺寸
    // 的二值标签，加载后停在评价视图，用户点「计算后验概率」即跑内置 U-Net。
    const FilePath sd( GetSoftwareDir(false) );
    const QString dir = QStringLiteral("%1/share/GeoDevKit/samples")
		      .arg( QString(sd.fullPath().buf()) );
    const QString attrfn = dir + QStringLiteral("/attribute.png");
    const QString labfn  = dir + QStringLiteral("/label.png");
    QImage attrim( attrfn ), labim( labfn );
    if ( attrim.isNull() || labim.isNull() )
    {
	QMessageBox::warning( this, QStringLiteral("内置预测样例"),
	    QStringLiteral("未找到内置样例图片：\n%1\n%2\n\n"
			   "请确认插件已完整安装 samples 目录。")
		.arg(attrfn).arg(labfn) );
	return;
    }
    if ( attrim.format()!=QImage::Format_Grayscale8 )
	attrim = attrim.convertToFormat( QImage::Format_Grayscale8 );
    if ( labim.format()!=QImage::Format_Grayscale8 )
	labim = labim.convertToFormat( QImage::Format_Grayscale8 );

    // 属性图：0..255 灰度存成 0..1 浮点，按原图像素尺寸保存（不是地震网格）。
    const int w = attrim.width(), h = attrim.height();
    attr_.assign( (size_t)w*h, 0.f );
    for ( int y=0; y<h; y++ )
	for ( int x=0; x<w; x++ )
	    attr_[(size_t)y*w+x] = qGray( attrim.pixel(x,y) )/255.f;
    attrimgw_ = w; attrimgh_ = h; attrfromfile_ = true;

    // 标签：原软件是 0/255 二值图，转成 0/1；大小要与属性图一致。
    truth_.assign( (size_t)labim.width()*labim.height(), 0.f );
    for ( int y=0; y<labim.height(); y++ )
	for ( int x=0; x<labim.width(); x++ )
	    truth_[(size_t)y*labim.width()+x] =
		qGray( labim.pixel(x,y) )>=128 ? 1.f : 0.f;
    hastruth_ = true; truthisdemo_ = false;

    // 概率尚未计算，不让上一次的结果冒充本次样例。
    prob_.clear(); probw_ = probh_ = 0; hasprob_ = false;
    datasource_ = QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 2 );
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    nodes_[i].params.insert( QStringLiteral("unetInputSource"),
				     QStringLiteral("files") );
	}
    if ( datameta_ )
	datameta_->setText( QStringLiteral("内置预测样例\n寺河属性图 %1×%2 + 对应二值标签\n"
					   "可直接点「计算后验概率」运行 U-Net")
	    .arg(w).arg(h) );
    viewtabs_->setCurrentIndex( TabEval );
    attachGraphicsView();
    renderGrid();
    refreshFlowList();
    logMsg( QStringLiteral("已载入内置预测样例：属性图 + 标签 %1×%2；"
			   "灰度图按 0..255 尺度送入 U-Net。").arg(w).arg(h) );
    setStatus( QStringLiteral("内置预测样例已载入，请点「计算后验概率」") );
}


void uiGeoDevKitWorkbenchDlg::loadRealSiheData()
{
    const QString segy = QStringLiteral(
	"E:/矿大项目/软件test/segy_SH_cyw9.10v2.segy" );
    const QString attrfn = QStringLiteral(
	"E:/矿大项目/软件test/属性9.19test/var.png" );
    const QString truthfn = QStringLiteral(
	"E:/矿大项目/软件test/标签9.12v2小区域实心/XL.png" );

    gridw_ = 215; gridh_ = 241;   // reference: 215 Crossline × 241 Inline
    const int want = gridw_*gridh_;
    const int ns = 101;
    nsamp_ = ns; sampleidx_ = 50;
    ++texversion_;   // 三维正交切片纹理缓存失效
    orig_.assign( want, 0.f );
    proc_.assign( want, 0.f );
    attr_.assign( want, 0.f );
    prob_.assign( want, 0.f );
    realtraces_.assign( (size_t)want*ns, 0.f );
    processedfull_.clear(); horizon_.clear();

    QFile sf( segy );
    if ( sf.open(QIODevice::ReadOnly) )
    {
	sf.seek( 3600 );
	QByteArray hdr( 240, Qt::Uninitialized );
	QByteArray trc( ns*4, Qt::Uninitialized );
	int nread = 0;
	for ( int k=0; k<want; k++ )
	{
	    if ( sf.read(hdr.data(),240)!=240 ||
		 sf.read(trc.data(),ns*4)!=ns*4 ) break;
	    const uchar* raw = (const uchar*)trc.constData();
	    for ( int s=0; s<ns; s++ )
	    {
		const uchar* b = raw + 4*s;
		const quint32 u = (quint32(b[0])<<24)
				| (quint32(b[1])<<16)
				| (quint32(b[2])<<8) | quint32(b[3]);
		float v; std::memcpy( &v, &u, 4 );
		realtraces_[(size_t)k*ns+s] = v;
	    }
	    orig_[k] = realtraces_[(size_t)k*ns+sampleidx_];
	    nread++;
	}
	sf.close();
	volumefull_ = realtraces_;
	il_.resize(gridh_); xl_.resize(gridw_);
	for ( int i=0; i<gridh_; i++ ) il_[i] = 1090.0+i;
	for ( int i=0; i<gridw_; i++ ) xl_[i] = 1358.0+i;
	dt_ = 1.0; t0_ = 290.0;
	logMsg( QStringLiteral("真实 SEG-Y 已载入：%1 道 × %2 采样（IEEE float32 大端）。")
		.arg(nread).arg(ns) );
    }
    else
	logMsg( QStringLiteral("真实 SEG-Y 打开失败：%1").arg(segy) );

    auto readgrid = []( const QString& fn, std::vector<float>& out ) -> bool
    {
	const QImage im( fn );
	if ( im.isNull() ) return false;
	const int w = im.width(), h = im.height();
	out.assign( (size_t)w*h, 0.f );
	for ( int y=0; y<h; y++ )
	    for ( int x=0; x<w; x++ )
		out[(size_t)y*w+x] = (float)qGray(im.pixel(x,y))/255.f;
	return true;
    };
    if ( readgrid(attrfn,attr_) )
    {
	const QImage ai( attrfn );
	attrimgw_ = ai.width(); attrimgh_ = ai.height();
	attrfromfile_ = true;
	logMsg( QStringLiteral("真实沿层属性图已载入：%1×%2（var）。")
		.arg(attrimgw_).arg(attrimgh_) );
    }
    hastruth_ = readgrid( truthfn, truth_ );
    if ( hastruth_ )
	logMsg( QStringLiteral("真实断层标签已载入：%1 个点。")
		.arg((int)truth_.size()) );

    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    probw_ = probh_ = 0;
    hasprob_ = false;
    curmid_.setUdf();
    datasource_ = QStringLiteral("original");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 0 );
    slicei_ = gridh_/2; slicex_ = gridw_/2;
    {
	const QSignalBlocker b1( samplespin_ ), b2( ilslider_ ),
			       b3( xlslider_ ), b4( timeslider_ );
	samplespin_->setRange( 0, ns-1 ); samplespin_->setValue( sampleidx_ );
	ilslider_->setRange( 0, gridh_-1 ); ilslider_->setValue( slicei_ );
	xlslider_->setRange( 0, gridw_-1 ); xlslider_->setValue( slicex_ );
	timeslider_->setRange( 0, ns-1 ); timeslider_->setValue( sampleidx_ );
	illabel_->setText( QString::number((int)il_[slicei_]) );
	xllabel_->setText( QString::number((int)xl_[slicex_]) );
    }
    if ( timelabel_ )
	timelabel_->setText( QStringLiteral("%1 ms")
	    .arg( QString::number(t0_+sampleidx_*dt_,'f',1) ) );
    updateDataMeta();
    renderView();
    setStatus( QStringLiteral("真实数据已载入") );
}


void uiGeoDevKitWorkbenchDlg::writeRealReport()
{
    QJsonObject root;
    root.insert( QStringLiteral("source"),
	QStringLiteral("OpendTect uiGeoDevKit · 真实数据完整流程") );
    root.insert( QStringLiteral("backend"), backendName() );
    root.insert( QStringLiteral("grid"),
	QStringLiteral("%1x%2").arg(gridw_).arg(gridh_) );
    root.insert( QStringLiteral("samples"), nsamp_ );
    root.insert( QStringLiteral("sample_index"), sampleidx_ );
    root.insert( QStringLiteral("truth_points"), (int)truth_.size() );
    QJsonObject m;
    for ( auto it=metrics_.constBegin(); it!=metrics_.constEnd(); ++it )
	m.insert( it.key(), it.value() );
    root.insert( QStringLiteral("metrics"), m );
    root.insert( QStringLiteral("log"),
	logfld_ ? logfld_->toPlainText() : QString() );
    const QString fn = QStringLiteral("E:/矿大项目/软件test/_benchmark/%1")
	.arg( backend_ ? QStringLiteral("new_workbench_matlab.json")
		       : QStringLiteral("new_workbench.json") );
    QFile f( fn );
    if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	f.write( QJsonDocument(root).toJson(QJsonDocument::Indented) );
	f.close();
	logMsg( QStringLiteral("真实流程指标已写出：%1").arg(fn) );
    }
    else
	logMsg( QStringLiteral("指标写出失败：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::loadSegyHint()
{
    QMessageBox::information( this, QStringLiteral("导入 SEG-Y"),
	QStringLiteral("请先在 OpendTect 中通过「导入 SEG-Y」把数据加入工区，\n"
		       "然后回到本工作台点「打开数据」选择该三维体。\n"
		       "这样可直接复用平台的几何、坐标与 Z 域定义。") );
}


void uiGeoDevKitWorkbenchDlg::updateDataMeta()
{
    // 右侧数据体名（原软件源按钮行右端）。
    if ( srcnamedisplay_ )
    {
	QString nm = curmid_.isUdf() ? QString() : QString::fromUtf8(IOM().nameOf(curmid_));
	if ( nm.isEmpty() ) nm = QStringLiteral("—");
	srcnamedisplay_->setText( nm );
    }
    // 操作行右端网格信息：Inline × Crossline × 采样 · dt。
    if ( gridinfolbl_ )
	gridinfolbl_->setText( orig_.empty() ? QStringLiteral("—") :
	    QStringLiteral("%1 × %2 × %3 · %4 ms")
		.arg(gridh_).arg(gridw_).arg(nsamp_)
		.arg(dt_,0,'g',3) );
    // 显示层位名称。
    if ( horizonnamelbl_ )
	horizonnamelbl_->setText( horizonname_.isEmpty()
	    ? QStringLiteral("— 尚未导入层位")
	    : QStringLiteral("— %1").arg(horizonname_) );
    if ( !datameta_ ) return;
    if ( orig_.empty() )
	datameta_->setText( QStringLiteral("尚未载入数据体\n可用体：%1 个")
			    .arg(vols_.size()) );
    else
	datameta_->setText( QStringLiteral("Inline %1 · Crossline %2\n"
					   "采样点：%3 / %4 · %5 ms\n"
					   "振幅：%6 .. %7")
	    .arg(gridh_).arg(gridw_).arg(sampleidx_).arg(nsamp_)
	    .arg(t0_+sampleidx_*dt_,0,'f',1)
	    .arg(datamin_,0,'g',3).arg(datamax_,0,'g',3) );
    // 原软件状态行右端：当前点振幅与归一化值。
    if ( ampreadoutlbl_ && !orig_.empty() )
    {
	const size_t idx = (size_t)sampleidx_;
	float val = idx<orig_.size() ? orig_[idx] : 0.f;
	const float span = std::max( 1e-6f, std::max(std::abs(datamin_),std::abs(datamax_)) );
	ampreadoutlbl_->setText( QStringLiteral("振幅 %1 · 归一化 %2")
	    .arg(val,0,'g',6).arg(val/span,0,'f',3) );
    }
}


QRgb uiGeoDevKitWorkbenchDlg::amplitudeColor( float v,
	const QString& palette, bool reverse )
{
    if ( !std::isfinite(v) ) return qRgb(28,39,53);
    v = std::max( -1.f, std::min(1.f, reverse ? -v : v ) );
    struct Stop { float v; unsigned char r,g,b; };
    // 与原软件 resources/backend 中的 AmplitudeDisplay.palettes 一致。
    static const Stop petrel[] = {
	{ -1.f, 35,220,225 }, { -0.65f, 40, 78,210 }, { 0.f,245,245,242 },
	{ 0.65f,218, 48, 42 }, { 1.f,255,218, 65 }
    };
    static const Stop seismic[] = {
	{ -1.f, 50,110,245 }, { 0.f,245,245,245 }, { 1.f,245,70,65 }
    };
    static const Stop gray[] = { { -1.f,0,0,0 }, { 1.f,255,255,255 } };
    const Stop* stops = petrel;
    int nstop = 5;
    if ( palette==QStringLiteral("红白蓝") ) { stops=seismic; nstop=3; }
    else if ( palette==QStringLiteral("灰度") ) { stops=gray; nstop=2; }
    for ( int i=1; i<nstop; i++ )
    {
	if ( v>stops[i].v ) continue;
	const Stop& a = stops[i-1];
	const Stop& b = stops[i];
	const float f = (v-a.v)/(b.v-a.v);
	return qRgb( int(a.r+(b.r-a.r)*f+0.5f),
		     int(a.g+(b.g-a.g)*f+0.5f),
		     int(a.b+(b.b-a.b)*f+0.5f) );
    }
    const Stop& s = stops[nstop-1];
    return qRgb( s.r, s.g, s.b );
}


float uiGeoDevKitWorkbenchDlg::amplitudeClip( const std::vector<float>& data,
	double percentile )
{
    if ( data.empty() ) return 1.f;
    const size_t maxn = 65536;
    const size_t step = std::max( (size_t)1, data.size()/maxn );
    std::vector<float> absv;
    absv.reserve( std::min(data.size(),maxn)+1 );
    for ( size_t k=0; k<data.size(); k+=step )
	if ( std::isfinite(data[k]) ) absv.push_back( std::fabs(data[k]) );
    if ( absv.empty() ) return 1.f;
    std::sort( absv.begin(), absv.end() );
    const double x = (absv.size()-1)*std::max(0.,std::min(100.,percentile))/100.;
    const size_t lo = (size_t)std::floor(x);
    const size_t hi = std::min( absv.size()-1, lo+1 );
    const float clip = absv[lo]+(absv[hi]-absv[lo])*float(x-std::floor(x));
    return std::max( clip, 1e-6f );
}


static QString evalPct( double v )
{
    return QString::number(v*100.,'f',2) + QStringLiteral("%");
}


float uiGeoDevKitWorkbenchDlg::evalThreshold() const
{
    if ( evalthrslider_ ) return (float)evalthrslider_->value()/100.f;
    return thrspin_ ? (float)thrspin_->value() : 0.5f;
}


QWidget* uiGeoDevKitWorkbenchDlg::buildEvalPage()
{
    QWidget* page = new QWidget;
    QVBoxLayout* vl = new QVBoxLayout( page );
    vl->setContentsMargins( 10,8,10,8 );
    vl->setSpacing( 6 );

    // 模式切换 + 导出（原软件 eval-toolbar）
    QHBoxLayout* toolbar = new QHBoxLayout;
    evalmodepost_ = new QPushButton( QStringLiteral("后验概率") );
    evalmodeconf_ = new QPushButton( QStringLiteral("混淆矩阵与指标") );
    evalmodepost_->setCheckable( true ); evalmodeconf_->setCheckable( true );
    evalmodepost_->setChecked( true );
    evalmodepost_->setStyleSheet( QStringLiteral(
	"QPushButton:checked{background:#e7effc;color:#2f5fa8;border-color:#8da9d4;}") );
    evalmodeconf_->setStyleSheet( evalmodepost_->styleSheet() );
    toolbar->addWidget( evalmodepost_ ); toolbar->addWidget( evalmodeconf_ );
    toolbar->addStretch( 1 );
    evalexportcsv_ = new QPushButton( QStringLiteral("导出指标 CSV") );
    evalexportpng_ = new QPushButton( QStringLiteral("导出 PNG") );
    toolbar->addWidget( evalexportcsv_ ); toolbar->addWidget( evalexportpng_ );
    vl->addLayout( toolbar );

    // 控制行（原软件 eval-controls）
    QHBoxLayout* ctl = new QHBoxLayout;
    ctl->addWidget( new QLabel(QStringLiteral("评价数据")) );
    evalsrccombo_ = new QComboBox;
    evalsrccombo_->addItems( { QStringLiteral("U-Net 模型"),
	QStringLiteral("导入概率矩阵"), QStringLiteral("合成演示数据") } );
    ctl->addWidget( evalsrccombo_ );
    evaldisplay_ = new QComboBox;
    evaldisplay_->addItems( { QStringLiteral("可靠性分级"),
	QStringLiteral("连续概率") } );
    ctl->addWidget( new QLabel(QStringLiteral("显示")) );
    ctl->addWidget( evaldisplay_ );
    evalthrlbl_ = new QLabel( QStringLiteral("分类阈值") );
    evalthrslider_ = new QSlider( Qt::Horizontal );
    evalthrslider_->setRange( 0,100 ); evalthrslider_->setValue(50);
    evalthrval_ = new QLabel( QStringLiteral("0.50") );
    evalthrlbl_->hide(); evalthrslider_->hide(); evalthrval_->hide();
    ctl->addWidget( evalthrlbl_ ); ctl->addWidget( evalthrslider_ );
    ctl->addWidget( evalthrval_ );
    ctl->addStretch( 1 );
    vl->addLayout( ctl );

    // 导入行（原软件 eval-import）
    QHBoxLayout* imp = new QHBoxLayout;
    QPushButton* ia = new QPushButton( QStringLiteral("导入属性 PNG") );
    QPushButton* ip = new QPushButton( QStringLiteral("导入概率 CSV") );
    QPushButton* it = new QPushButton( QStringLiteral("导入真实标签") );
    QPushButton* ct = new QPushButton( QStringLiteral("清除标签") );
    QPushButton* dm = new QPushButton( QStringLiteral("载入演示数据") );
    imp->addWidget(ia); imp->addWidget(ip); imp->addWidget(it);
    imp->addWidget(ct); imp->addWidget(dm); imp->addStretch( 1 );
    vl->addLayout( imp );

    // 计算行（原软件 evaluation-run）
    QHBoxLayout* run = new QHBoxLayout;
    QPushButton* calc = new QPushButton( QStringLiteral("计算后验概率") );
    calc->setStyleSheet( QStringLiteral(
	"QPushButton{background:#3568be;color:#fff;border:1px solid #2a559c;padding:6px 14px;}") );
    QPushButton* evalexist = new QPushButton( QStringLiteral("评价已有概率") );
    evalexist->setToolTip( QStringLiteral(
	"对当前已导入/已生成的概率图重新计算指标，不重新执行 U-Net 推理。") );
    evalstatus_ = new QLabel( QStringLiteral("待计算") );
    evalstatus_->setStyleSheet( QStringLiteral("color:#8aa0bb;font-size:12px;") );
    run->addWidget( calc ); run->addWidget( evalexist );
    run->addWidget( evalstatus_ ); run->addStretch( 1 );
    vl->addLayout( run );

    // 输入摘要（原软件 evaluation-input-summary）
    evalsummary_ = new QLabel( QStringLiteral("属性：未载入\n概率：未载入\n标签：未载入") );
    evalsummary_->setWordWrap( true );
    evalsummary_->setStyleSheet( QStringLiteral(
	"background:#fff;border:1px solid #dce4ef;border-radius:6px;padding:8px;"
	"color:#33465e;font-size:12px;" ) );
    vl->addWidget( evalsummary_ );

    // 计算口径与参考（原 software details）
    QGroupBox* methodbox = new QGroupBox( QStringLiteral("计算口径与参考") );
    methodbox->setCheckable( true ); methodbox->setChecked( false );
    QVBoxLayout* mbl = new QVBoxLayout( methodbox );
    evalmethod_ = new QLabel;
    evalmethod_->setWordWrap( true );
    evalmethod_->setStyleSheet( QStringLiteral("color:#5c6f87;font-size:11px;") );
    mbl->addWidget( evalmethod_ );
    vl->addWidget( methodbox );

    evaldataset_ = new QLabel( QStringLiteral("U-Net 模型") );
    evaldataset_->setStyleSheet( QStringLiteral("color:#8aa0bb;font-size:11px;") );
    vl->addWidget( evaldataset_ );

    // 结果内容：指标卡片 + 混淆计数 + 图表
    evalcontent_ = new QWidget;
    QVBoxLayout* cl = new QVBoxLayout( evalcontent_ );
    cl->setContentsMargins( 0,0,0,0 );
    QGridLayout* metrics = new QGridLayout;
    const char* cardstyle =
	"QFrame{background:#fff;border:1px solid #dce4ef;border-radius:6px;}";
    for ( int i=0; i<6; i++ )
    {
	QFrame* card = new QFrame;
	card->setStyleSheet( QString::fromLatin1(cardstyle) );
	QVBoxLayout* cv = new QVBoxLayout( card );
	cv->setContentsMargins( 6,8,6,8 );
	QLabel* val = new QLabel( QStringLiteral("待计算") );
	val->setAlignment( Qt::AlignCenter );
	val->setMinimumHeight( 30 );
	val->setSizePolicy( QSizePolicy::Preferred, QSizePolicy::Preferred );
	val->setStyleSheet( QStringLiteral(
	    "background:#fff;color:#253d5d;font-size:15px;font-weight:bold;") );
	evalmetricvals_ += val;
	cv->addWidget( val );
	metrics->addWidget( card, i/3, i%3 );
    }
    cl->addLayout( metrics );

    QGridLayout* counts = new QGridLayout;
    for ( int i=0; i<4; i++ )
    {
	QFrame* card = new QFrame;
	card->setStyleSheet( QString::fromLatin1(cardstyle) );
	QVBoxLayout* cv = new QVBoxLayout( card );
	cv->setContentsMargins( 6,6,6,6 );
	QLabel* title = new QLabel( QStringList({ QStringLiteral("TP · 正确检出"),
	    QStringLiteral("FN · 漏检"), QStringLiteral("FP · 误报"),
	    QStringLiteral("TN · 正确排除") })[i] );
	title->setAlignment( Qt::AlignCenter );
	title->setStyleSheet( QStringLiteral("background:#fff;color:#64748b;font-size:11px;") );
	QLabel* val = new QLabel( QStringLiteral("—") );
	val->setAlignment( Qt::AlignCenter );
	val->setMinimumHeight( 24 );
	val->setStyleSheet( QStringLiteral(
	    "background:#fff;color:#253d5d;font-size:16px;font-weight:bold;") );
	evalcountvals_ += val;
	cv->addWidget( title ); cv->addWidget( val );
	counts->addWidget( card, 0, i );
    }
    cl->addLayout( counts );

    evalcounts_ = new QLabel;
    evalcounts_->setStyleSheet( QStringLiteral("color:#64748b;font-size:11px;") );
    cl->addWidget( evalcounts_ );

    // 后验模式：概率网格 + 直方图/可靠性占比
    evalpostcharts_ = new QWidget;
    QHBoxLayout* pch = new QHBoxLayout( evalpostcharts_ );
    pch->setContentsMargins( 0,0,0,0 );
    evalchartprob_ = new QLabel;
    evalcharthist_ = new QLabel;
    evalchartprob_->setAlignment( Qt::AlignCenter );
    evalcharthist_->setAlignment( Qt::AlignCenter );
    evalchartprob_->setStyleSheet( QStringLiteral("background:#111c2b;border-radius:6px;") );
    evalcharthist_->setStyleSheet( QStringLiteral("background:#111c2b;border-radius:6px;") );
    pch->addWidget( evalchartprob_, 1 ); pch->addWidget( evalcharthist_, 1 );
    cl->addWidget( evalpostcharts_ );

    // 混淆模式：混淆矩阵图
    evalconfchart_ = new QWidget;
    QHBoxLayout* cch = new QHBoxLayout( evalconfchart_ );
    cch->setContentsMargins( 0,0,0,0 );
    evalchartconf_ = new QLabel;
    evalchartconf_->setAlignment( Qt::AlignCenter );
    evalchartconf_->setStyleSheet( QStringLiteral("background:#111c2b;border-radius:6px;") );
    cch->addStretch( 1 ); cch->addWidget( evalchartconf_, 2 ); cch->addStretch( 1 );
    evalconfchart_->hide();
    cl->addWidget( evalconfchart_ );

    // 空状态
    evalempty_ = new QWidget;
    QVBoxLayout* el = new QVBoxLayout( evalempty_ );
    QLabel* empty = new QLabel( QStringLiteral(
	"当前属性已就绪。点击「计算后验概率」调用 U-Net，获得断层概率。") );
    empty->setAlignment( Qt::AlignCenter );
    empty->setWordWrap( true );
    empty->setStyleSheet( QStringLiteral("color:#64748b;font-size:13px;min-height:160px;") );
    el->addStretch( 1 ); el->addWidget( empty ); el->addStretch( 1 );
    vl->addWidget( evalempty_, 1 );
    vl->addWidget( evalcontent_, 1 );
    evalcontent_->hide();

    // 连接
    QObject::connect( evalmodepost_, &QPushButton::clicked, this, [this](){ setEvalMode(0); } );
    QObject::connect( evalmodeconf_, &QPushButton::clicked, this, [this](){ setEvalMode(1); } );
    QObject::connect( evalexportcsv_, &QPushButton::clicked, this, [this](){ exportEvalCSV(); } );
    QObject::connect( evalexportpng_, &QPushButton::clicked, this, [this](){ exportEvalPNG(); } );
    QObject::connect( calc, &QPushButton::clicked, this, [this](){
	if ( evalsrccombo_ && evalsrccombo_->currentIndex()==2 )
	    loadEvaluationDemo();
	if ( evalmode_==0 ) runPosterior(); else runConfusion();
    } );
    QObject::connect( evalexist, &QPushButton::clicked, this, [this](){
	evaluateExistingProbability(); } );
    QObject::connect( ia, &QPushButton::clicked, this, [this](){ importAttributeImage(); } );
    QObject::connect( ip, &QPushButton::clicked, this, [this](){ importProbability(); } );
    QObject::connect( it, &QPushButton::clicked, this, [this](){ importTruth(); } );
    QObject::connect( ct, &QPushButton::clicked, this, [this](){ clearTruth(); refreshEvaluationPage(); } );
    QObject::connect( dm, &QPushButton::clicked, this, [this](){ loadEvaluationDemo(); } );
    QObject::connect( evaldisplay_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](){ drawEvalProbability(); drawEvalHistogram(); } );
    QObject::connect( evalthrslider_, &QSlider::valueChanged, this, [this](int v){
	if ( evalthrval_ ) evalthrval_->setText( QString::number(v/100.,'f',2) );
    } );
    QObject::connect( evalsrccombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int idx){
	if ( evaldataset_ )
	    evaldataset_->setText( QStringList({QStringLiteral("U-Net 模型"),
		QStringLiteral("导入数据"),QStringLiteral("合成演示")})[idx] );
    } );
    refreshEvaluationPage();
    return page;
}


void uiGeoDevKitWorkbenchDlg::setEvalMode( int mode )
{
    evalmode_ = mode;
    if ( evalmodepost_ ) evalmodepost_->setChecked( mode==0 );
    if ( evalmodeconf_ ) evalmodeconf_->setChecked( mode==1 );
    const bool posterior = mode==0;
    if ( evalthrlbl_ ) evalthrlbl_->setVisible( !posterior );
    if ( evalthrslider_ ) evalthrslider_->setVisible( !posterior );
    if ( evalthrval_ ) evalthrval_->setVisible( !posterior );
    if ( evaldisplay_ ) evaldisplay_->setVisible( posterior );
    if ( evalpostcharts_ ) evalpostcharts_->setVisible( posterior );
    if ( evalconfchart_ ) evalconfchart_->setVisible( !posterior );
    refreshEvaluationPage();
}


void uiGeoDevKitWorkbenchDlg::refreshEvaluationPage()
{
    if ( !evalsummary_ ) return;
    // 输入摘要：属性 / 概率 / 标签，口径与原软件 evaluationInputSummary 一致
    const QString attr = attr_.empty() ? QStringLiteral("未载入")
	: QStringLiteral("%1 · %2×%3").arg(
	    attrfromfile_ ? QStringLiteral("导入属性图") : QStringLiteral("沿层属性"),
	    QString::number(attrfromfile_ ? attrimgw_ : gridw_),
	    QString::number(attrfromfile_ ? attrimgh_ : gridh_) );
    const QString prob = hasprob_ ? QStringLiteral("U-Net 模型 · %1×%2")
	    .arg(probw_>0?probw_:gridw_).arg(probh_>0?probh_:gridh_)
	: QStringLiteral("未载入");
    const QString lab = hastruth_
	? QStringLiteral("%1 · %2 点").arg(
	    truthisdemo_ ? QStringLiteral("演示标签") : QStringLiteral("真实标签"),
	    QString::number((int)truth_.size()) )
	: QStringLiteral("未载入");
    evalsummary_->setText( QStringLiteral("属性：%1\n概率：%2\n标签：%3")
	    .arg(attr).arg(prob).arg(lab) );

    // 计算口径说明（原软件 evaluationMethod，取自论文第 4 章）
    if ( evalmethod_ )
	evalmethod_->setText( evalmode_==0
	    ? QStringLiteral("参考任珂博士论文第 4 章：按 0.5、0.7、0.9 分界评价断层点可靠性，"
		"三级占比以 p ≥ 0.5 的预测断层点为分母。α = Σ|y − p|，仅统计有真实标签"
		"且概率有效的点；MAE = α / 有效对照点数。")
	    : QStringLiteral("参考任珂博士论文表 4.4 与式（4.7）—（4.10），以断层为正类。"
		"TP 正确检出；FN 漏检；FP 误报；TN 正确排除。准确率=(TP+TN)/N；"
		"查准率=TP/(TP+FP)；查全率=TP/(TP+FN)；F1=2TP/(2TP+FP+FN)。") );

    // 统计：按原软件 calculateEvaluation 口径重算，支持导入概率 / 演示数据
    int reliable=0,fairly=0,weak=0,nonfault=0;
    double alpha=0.; int npair=0, tp=0,fp=0,tn=0,fn=0;
    const float thr = evalThreshold();
    if ( hasprob_ && !prob_.empty() )
    {
	const int w = probw_>0?probw_:gridw_, h = probh_>0?probh_:gridh_;
	const int total = w*h;
	const bool havetruth = hastruth_ && (int)truth_.size()>=total;
	for ( int k=0; k<total; k++ )
	{
	    const float p = prob_[k];
	    if ( p>=0.9f ) reliable++;
	    else if ( p>=0.7f ) fairly++;
	    else if ( p>=0.5f ) weak++;
	    else nonfault++;
	    if ( havetruth )
	    {
		const bool yy = p>=thr, tt = truth_[k]>=0.5f;
		alpha += std::fabs((double)truth_[k]-(double)p); npair++;
		if ( tt && yy ) tp++; else if ( tt ) fn++; else if ( yy ) fp++; else tn++;
	    }
	}
    }
    const int faultpts = reliable+fairly+weak;
    evalstats_.insert( QStringLiteral("reliable"), reliable );
    evalstats_.insert( QStringLiteral("fairly"), fairly );
    evalstats_.insert( QStringLiteral("weak"), weak );
    evalstats_.insert( QStringLiteral("nonfault"), nonfault );
    evalstats_.insert( QStringLiteral("faultPoints"), faultpts );
    evalstats_.insert( QStringLiteral("alpha"), alpha );
    evalstats_.insert( QStringLiteral("mae"), npair?alpha/npair:0. );
    evalstats_.insert( QStringLiteral("n"), tp+fp+tn+fn );
    evalstats_.insert( QStringLiteral("tp"), tp );
    evalstats_.insert( QStringLiteral("fp"), fp );
    evalstats_.insert( QStringLiteral("tn"), tn );
    evalstats_.insert( QStringLiteral("fn"), fn );
    const double acc=(tp+fp+tn+fn)?double(tp+tn)/(tp+fp+tn+fn):0.;
    const double pre=(tp+fp)?double(tp)/(tp+fp):0.;
    const double rec=(tp+fn)?double(tp)/(tp+fn):0.;
    const double f1=(pre+rec)?2*pre*rec/(pre+rec):0.;
    const double iou=(tp+fp+fn)?double(tp)/(tp+fp+fn):0.;
    evalstats_.insert( QStringLiteral("accuracy"), acc );
    evalstats_.insert( QStringLiteral("precision"), pre );
    evalstats_.insert( QStringLiteral("recall"), rec );
    evalstats_.insert( QStringLiteral("f1"), f1 );
    evalstats_.insert( QStringLiteral("iou"), iou );

    // 指标卡片：后验模式 6 项；混淆模式 6 项
    const bool posterior = evalmode_==0;
    QStringList vals;
    if ( posterior )
    {
	vals << evalPct(faultpts?(double)reliable/faultpts:0.)
	     << evalPct(faultpts?(double)fairly/faultpts:0.)
	     << evalPct(faultpts?(double)weak/faultpts:0.)
	     << QString::number(faultpts)
	     << QString::number(alpha,'f',3)
	     << QString::number(npair?alpha/npair:0.,'f',4);
    }
    else
    {
	vals << evalPct(acc) << evalPct(pre) << evalPct(rec)
	     << evalPct(f1) << evalPct(iou)
	     << QString::number(tp+fp+tn+fn);
    }
    const QStringList mtitles = posterior
	? QStringList({QStringLiteral("可靠断层占比"),QStringLiteral("较可靠断层占比"),
	    QStringLiteral("不可靠断层占比"),QStringLiteral("预测断层点"),
	    QStringLiteral("概率误差 α"),QStringLiteral("平均绝对误差 MAE")})
	: QStringList({QStringLiteral("准确率 Accuracy"),QStringLiteral("查准率 Precision"),
	    QStringLiteral("召回率 Recall"),QStringLiteral("F1-score"),
	    QStringLiteral("交并比 IoU"),QStringLiteral("有效对照点")});
    for ( int i=0; i<evalmetricvals_.size() && i<vals.size(); i++ )
    {
	QLabel* val = evalmetricvals_[i];
	val->setText( QStringLiteral("%1\n%2")
	    .arg(i<mtitles.size()?mtitles[i]:QString()).arg(vals[i]) );
    }
    QStringList cnts = QStringList() << QString::number(tp)
	<< QString::number(fn) << QString::number(fp) << QString::number(tn);
    for ( int i=0; i<evalcountvals_.size() && i<cnts.size(); i++ )
	evalcountvals_[i]->setText( cnts[i] );
    if ( evalcounts_ )
	evalcounts_->setText( posterior
	    ? QStringLiteral("有效概率 %1 点 · 非断层 %2 点 · 预测断层 %3 点 · α 对照 %4 对")
		.arg(prob_.size()).arg(nonfault).arg(faultpts).arg(npair)
	    : QStringLiteral("正类：断层（1） · p ≥ %1 · 有效对照 %2 点")
		.arg(thr,0,'f',2).arg(tp+fp+tn+fn) );

    // 状态与空/结果切换
    if ( evalstatus_ )
	evalstatus_->setText( hasprob_
	    ? QStringLiteral("已计算 · %1 · 使用当前概率数据")
		.arg(evalsrccombo_ ? evalsrccombo_->currentText() : QStringLiteral("U-Net 模型"))
	    : QStringLiteral("待计算") );
    const bool showresult = hasprob_ && !prob_.empty();
    if ( evalempty_ ) evalempty_->setVisible( !showresult );
    if ( evalcontent_ ) evalcontent_->setVisible( showresult );
    if ( !showresult ) return;
    drawEvalProbability();
    drawEvalHistogram();
    drawEvalConfusion();
}


QImage uiGeoDevKitWorkbenchDlg::gridImage( const std::vector<float>& grid,
	int w,int h,float mn,float mx,const QString& palette,bool clip )
{
    if ( grid.empty() || w<=0 || h<=0 ) return QImage();
    float lo=mn, hi=mx;
    if ( clip )
    {
	std::vector<float> s = grid;
	std::sort( s.begin(), s.end() );
	const int n = (int)s.size();
	lo = s[ std::max(0,(int)(n*0.025)) ];
	hi = s[ std::min(n-1,(int)(n*0.975)) ];
	if ( hi-lo<1e-6f ) hi = lo+1e-6f;
    }
    QImage img( w, h, QImage::Format_RGB32 );
    for ( int y=0; y<h; y++ )
	for ( int x=0; x<w; x++ )
	{
	    const float v = grid[(size_t)y*w+x];
	    float t = (v-lo)/(hi-lo);
	    t = std::max(0.f, std::min(1.f, t));
	    if ( palette==QStringLiteral("断层概率") )
	    {
		const int r = (int)(255*t);
		const int g = (int)(255*(1-t));
		img.setPixel( x, y, qRgb(r,g,80) );
	    }
	    else
		img.setPixel( x, y,
		    amplitudeColor(2.f*t-1.f, palette) );
	}
    return img;
}


QImage uiGeoDevKitWorkbenchDlg::currentImage() const
{
    const std::vector<float>* g = &orig_;
    float mn=datamin_, mx=datamax_;
    if ( datasource_==QStringLiteral("processed") && !proc_.empty() ) g=&proc_;
    else if ( datasource_==QStringLiteral("attribute") && !attr_.empty() ) g=&attr_;
    else if ( datasource_==QStringLiteral("result") && !prob_.empty() ) g=&prob_;
    if ( g==&proc_ || g==&attr_ )
    {
	mn = *std::min_element( g->begin(), g->end() );
	mx = *std::max_element( g->begin(), g->end() );
    }
    if ( g==&prob_ ) { mn=0.f; mx=1.f; }
    int w = gridw_, h = gridh_;
    if ( g==&attr_ && attrfromfile_ && attrimgw_>0 && attrimgh_>0 )
    { w = attrimgw_; h = attrimgh_; }
    if ( g==&prob_ && probw_>0 && probh_>0 )
    { w = probw_; h = probh_; }
    const bool clip = rangecombo_ && rangecombo_->currentIndex()==0;
    return gridImage( *g, w, h, mn, mx,
		      palettecombo_ ? palettecombo_->currentText()
				    : QStringLiteral("地震振幅色标"), clip );
}


const std::vector<float>* uiGeoDevKitWorkbenchDlg::amplitudeSource() const
{
    const size_t ngrid = (size_t)gridw_ * (size_t)gridh_;
    if ( datasource_==QStringLiteral("processed")
	 && processedfull_.size()==ngrid*(size_t)nsamp_ )
	return &processedfull_;
    if ( volumefull_.size()==ngrid*(size_t)nsamp_ && !volumefull_.empty() )
	return &volumefull_;
    if ( !realtraces_.empty() ) return &realtraces_;
    if ( datasource_==QStringLiteral("processed") && !proc_.empty() ) return &proc_;
    return &orig_;
}


void uiGeoDevKitWorkbenchDlg::currentAmplitudeRange( float& lo, float& hi ) const
{
    const int mode = rangecombo_ ? rangecombo_->currentIndex() : 0;
    double lower=-1., upper=1.;
    if ( mode==2 )
    {
	lower = ampmanuallo_; upper = ampmanualhi_;
    }
    else
    {
	const int pidx = amppercentile_ ? amppercentile_->currentIndex() : 1;
	const double pct = pidx==0 ? 95. : pidx==2 ? 99. : pidx==3 ? 100. : 98.;
	const std::vector<float>* src = amplitudeSource();
	const double clip = mode==1
	    ? std::max( 1e-6f, std::max( std::fabs(datamin_), std::fabs(datamax_) ) )
	    : (double)amplitudeClip( *src, pct );
	lower = -clip; upper = clip;
    }
    const double g = std::max( ampgain_, 0.01 );
    lo = (float)(lower/g); hi = (float)(upper/g);
    if ( lo>=0.f ) lo = -1.f;
    if ( hi<=0.f ) hi =  1.f;
}


void uiGeoDevKitWorkbenchDlg::setAmplitudePanelOpen( bool open )
{
    if ( !amppanel_ || !ampbtn_ ) return;
    if ( ampbtn_->isChecked()!=open )
    {
	const QSignalBlocker blk( ampbtn_ );
	ampbtn_->setChecked( open );
    }
    if ( ampscroll_ ) ampscroll_->setVisible( open );
    amppanel_->setVisible( open );
    ampbtn_->setStyleSheet( open
	? QStringLiteral("QPushButton{padding:3px 9px;border:1px solid #6f9bd4;"
			 "border-radius:4px;background:#dceaff;color:#24509b;}"
			 "QPushButton:hover{background:#cfe1fb;}")
	: QStringLiteral("QPushButton{padding:3px 9px;border:1px solid #d0d8e2;"
			 "border-radius:4px;background:white;color:#334c6b;}"
			 "QPushButton:hover{background:#f4f7fd;}") );
    if ( open )
    {
	refreshAmplitudePanel();
	QApplication::processEvents();
	fitGraphicsArea();
    }
    else
    {
	QApplication::processEvents();
	fitGraphicsArea();
    }
}


void uiGeoDevKitWorkbenchDlg::drawAmplitudeHistogram()
{
    if ( !amphistlbl_ ) return;
    const int W=480, H=150, left=30, right=20, top=14, bottom=34;
    QImage img( W, H, QImage::Format_RGB32 );
    img.fill( QColor(QStringLiteral("#101b29")) );
    QPainter p( &img );
    const int pw=W-left-right, ph=H-top-bottom;
    if ( !ampsample_.empty() )
    {
	const float limit = std::max( (float)ampabs_, 1e-6f );
	int bins[48] = { 0 };
	for ( float v : ampsample_ )
	{
	    const int k = qBound( 0, (int)std::floor((v/limit+1.f)*24.f), 47 );
	    bins[k]++;
	}
	int peak = 1;
	for ( int k=0; k<48; k++ ) peak = std::max( peak, bins[k] );
	const QString palette = palettecombo_ ? palettecombo_->currentText()
			     : QStringLiteral("地震振幅色标");
	const bool rev = reversepal_ && reversepal_->isChecked();
	float lo=-1.f, hi=1.f;
	currentAmplitudeRange( lo, hi );
	for ( int k=0; k<48; k++ )
	{
	    const float value = -limit + (k+0.5f)*2.f*limit/48.f;
	    // lo<0、hi>0：正侧除以 hi，负侧除以 -lo（正幅值）。
	    // 旧写法 value/lo（lo 为负）会把负值翻成正值，导致波形全变红。
	    const float nv = std::max( -1.f, std::min( 1.f,
		value>=0.f ? value/hi : value/(-lo) ) );
	    p.fillRect( left+k*pw/48, top+ph-(int)(bins[k]*ph/peak),
			pw/48-1, (int)(bins[k]*ph/peak),
			amplitudeColor( nv, palette, rev ) );
	}
	p.setPen( QPen(QColor(QStringLiteral("#f0c86a")),1,Qt::DashLine) );
	for ( float v : { lo, hi } )
	{
	    const int x = left + (int)qRound(
		qBound( 0.f, (v/limit+1.f)/2.f, 1.f )*pw );
	    p.drawLine( QLineF(x,top,x,top+ph) );
	}
    }
    p.setPen( QColor(QStringLiteral("#a7bdd5")) );
    p.setFont( QFont(QStringLiteral("Microsoft YaHei"),9) );
    const QString labels[3] = { QString::number(-ampabs_,'g',4),
				QStringLiteral("0"),
				QString::number(ampabs_,'g',4) };
    for ( int k=0; k<3; k++ )
    {
	const int x = left + k*pw/2;
	const Qt::Alignment al = k==0 ? Qt::AlignLeft
			       : k==2 ? Qt::AlignRight : Qt::AlignCenter;
	p.drawText( QRectF(x-(k==0?0:k==2?pw/2:pw/4),top+ph+5,
			   k==2?pw/2:pw/2,18), al, labels[k] );
    }
    p.end();
    amphistlbl_->setPixmap( QPixmap::fromImage(img) );
}


void uiGeoDevKitWorkbenchDlg::refreshAmplitudePanel()
{
    if ( !amppanel_ ) return;
    const std::vector<float>* src = amplitudeSource();
    if ( !ampsrc_ || ampsrc_!=src || ampstatscount_!=src->size()
	 || ampsample_.empty() )
    {
	ampsrc_ = src;
	ampstatscount_ = src->size();
	ampsample_.clear();
	ampminval_ = std::numeric_limits<double>::max();
	ampmaxval_ = -std::numeric_limits<double>::max();
	double sumsq = 0.;
	size_t count = 0;
	const size_t n = src->size();
	const size_t want = std::min( n, (size_t)6000 );
	const size_t stride = std::max( (size_t)1, n/std::max(want,(size_t)1) );
	for ( size_t k=0; k<n; k++ )
	{
	    const float v = (*src)[k];
	    if ( !std::isfinite(v) ) continue;
	    count++;
	    ampminval_ = std::min( ampminval_, (double)v );
	    ampmaxval_ = std::max( ampmaxval_, (double)v );
	    sumsq += (double)v*v;
	    if ( k%stride==0 && ampsample_.size()<want ) ampsample_.push_back( v );
	}
	if ( !count ) { ampminval_=0.; ampmaxval_=0.; }
	amprms_ = count ? std::sqrt( sumsq/(double)count ) : 0.;
	ampabs_ = std::max( std::fabs(ampminval_), std::fabs(ampmaxval_) );
	if ( ampabs_<1e-9 ) ampabs_ = 1e-9;
    }

    const int pidx = amppercentile_ ? amppercentile_->currentIndex() : 1;
    const double pct = pidx==0 ? 95. : pidx==2 ? 99. : pidx==3 ? 100. : 98.;
    const int mode = rangecombo_ ? rangecombo_->currentIndex() : 0;
    const bool manual = mode==2;
    const double clip = mode==1
	? std::max( 1e-6f, std::max( std::fabs(datamin_), std::fabs(datamax_) ) )
	: (double)amplitudeClip( ampsample_, pct );

    if ( rangecombo_ ) { const QSignalBlocker b(rangecombo_); rangecombo_->setCurrentIndex(mode); }
    if ( amppercentile_ ) { const QSignalBlocker b(amppercentile_); amppercentile_->setCurrentIndex(pidx); }
    if ( ampmin_ )
    {
	const QSignalBlocker b(ampmin_);
	ampmin_->setEnabled( manual );
	ampmin_->setValue( manual ? ampmanuallo_ : -clip );
    }
    if ( ampmax_ )
    {
	const QSignalBlocker b(ampmax_);
	ampmax_->setEnabled( manual );
	ampmax_->setValue( manual ? ampmanualhi_ : clip );
    }
    if ( ampgainslider_ )
    {
	const QSignalBlocker b(ampgainslider_);
	ampgainslider_->setValue( qBound(25,(int)qRound(ampgain_*100),800) );
    }
    if ( ampgainlbl_ )
	ampgainlbl_->setText( QStringLiteral("%1×")
	    .arg(QString::number(ampgain_,'f',2)) );
    if ( amperrorlbl_ )
    {
	const bool bad = manual && (ampmanuallo_>=0. || ampmanualhi_<=0.);
	amperrorlbl_->setText( bad ? QStringLiteral("手动下限需小于 0，上限需大于 0。")
				   : QString() );
    }

    float lo=-1.f, hi=1.f;
    currentAmplitudeRange( lo, hi );
    const QString palette = palettecombo_ ? palettecombo_->currentText()
			 : QStringLiteral("地震振幅色标");
    const bool rev = reversepal_ && reversepal_->isChecked();
    if ( amppanelswatch_ )
    {
	QImage sw( 168, 18, QImage::Format_RGB32 );
	for ( int x=0; x<sw.width(); x++ )
	{
	    const float v = -1.f + 2.f*x/float(sw.width()-1);
	    const QRgb c = amplitudeColor( v, palette, rev );
	    for ( int y=0; y<sw.height(); y++ ) sw.setPixel( x, y, c );
	}
	amppanelswatch_->setPixmap( QPixmap::fromImage(sw) );
    }
    if ( ampstatslbl_ )
    {
	const auto num = []( double v ){ return QString::number(v,'g',6); };
	ampstatslbl_->setText( QStringLiteral(
	    "最小 / 最大：%1 / %2\n均方根振幅：%3\n色标下限 / 上限：%4 / %5")
	    .arg(num(ampminval_)).arg(num(ampmaxval_)).arg(num(amprms_))
	    .arg(num(lo)).arg(num(hi)) );
    }
    if ( ampstatus_ )
    {
	const QString modetxt = mode==0 ? QStringLiteral("当前体自动归一化")
			       : mode==1 ? QStringLiteral("原始体统一色标")
					 : QStringLiteral("手动振幅范围");
	const QString unittxt = ampunits_ && ampunits_->currentIndex()==1
			      ? QStringLiteral("原始振幅")
			      : QStringLiteral("归一化 ±1");
	ampstatus_->setText( QStringLiteral("%1 · %2 · %3×")
	    .arg(modetxt,unittxt).arg(QString::number(ampgain_,'f',2)) );
    }
    drawAmplitudeHistogram();
}


void uiGeoDevKitWorkbenchDlg::attachGraphicsView()
{
    if ( !gview_ || !viewtabs_ ) return;
    const int tab = viewtabs_->currentIndex();
    // 流程图 / 属性 / U-Net / 预测 / 评价 / 日志页都有自己的完整控件，
    // 继续沿用共享图形视图会把它挤掉或盖住这些页面的图表。
    if ( tab==TabFlow || tab==TabAttr || tab==TabUnet
      || tab==TabPred || tab==TabEval || tab==TabLog ) return;
    QWidget* page = viewtabs_->widget( tab );
    if ( !page ) return;
    QLayout* lay = page->layout();
    if ( !lay ) lay = new QVBoxLayout( page );

    // 剖面 / 平面 / 三维页共用同一套工具栏容器：挂到该页最前面（页签栏正下方）。
    // 原软件三维页也有 Inline 剖面 / 色标 / 振幅显示 / 复位视角 / 三滑块这一整套。
    // 一个 widget 不能同时属于两个布局，切页时 Qt 会自动从旧页摘下、挂到新页。
    if ( sectoolbar_ && (tab==TabSection || tab==TabPlan || tab==TabThree) )
    {
	QVBoxLayout* vl = qobject_cast<QVBoxLayout*>( lay );
	if ( sectoolbar_->parent()!=page )
	{
	    if ( vl ) vl->insertWidget( 0, sectoolbar_ );
	    else lay->addWidget( sectoolbar_ );
	    sectoolbar_->show();
	}
	// 原软件三维页工具栏没有「显示层位」及层位名，剖面/平面页保留。
	if ( showhorizon_ ) showhorizon_->setVisible( tab!=TabThree );
	if ( horizonnamelbl_ ) horizonnamelbl_->setVisible( tab!=TabThree );
	// 三维页：深色标题条紧跟源按钮行（即 sectoolbar_ 之后），状态行右侧显示「三维正交切片」。
	if ( tab==TabThree )
	{
	    if ( hdr3_ && vl )
	    {
		const int hi = vl->indexOf( hdr3_ );
		if ( hi>1 ) { vl->removeWidget( hdr3_ ); vl->insertWidget( 1, hdr3_ ); }
	    }
	    if ( ampreadoutlbl_ )
		ampreadoutlbl_->setText( QStringLiteral("三维正交切片") );
	}
    }
    if ( visualarea_ && visualarea_->parent()!=page )
    {
	// 图形区（图 + 右侧振幅面板）追加在该页现有控件之后。
	lay->addWidget( visualarea_ );
	visualarea_->show();
    }
}


void uiGeoDevKitWorkbenchDlg::resizeEvent( QResizeEvent* ev )
{
    QDialog::resizeEvent( ev );
    fitGraphicsArea();
}


void uiGeoDevKitWorkbenchDlg::fitGraphicsArea()
{
    if ( !gview_ || !gscene_ ) return;
    // 以当前实际内容的边界为准，而不是可能已被其它页签撑大的 sceneRect。
    // renderGrid() 等旁路入口不经过 renderView()，这里同步兜底。
    QRectF sr = gscene_->itemsBoundingRect();
    if ( sr.isEmpty() ) sr = gscene_->sceneRect();
    if ( sr.isEmpty() || sr.width()<=0 || sr.height()<=0 ) return;
    if ( gscene_->sceneRect()!=sr ) gscene_->setSceneRect( sr );
    // 高度维持原样：按「未加右侧面板时的全宽」计算，面板展开后只压缩左图宽度，
    // 不把图形区高度降下来。左右两侧共用这个高度，右侧超出内容内部滚动。
    int basevw = gview_->viewport()->width();
    const bool ampon = ampscroll_ && ampbtn_ && ampbtn_->isChecked();
    if ( ampon )
    {
	int sp = visualarea_ && visualarea_->layout()
	       ? visualarea_->layout()->spacing() : 0;
	if ( sp<0 ) sp = 0;
	basevw += ampscroll_->width() + sp;
    }
    if ( basevw>200 )
    {
	const int vh = qMax( 200,
	    qMin( 900, (int)(basevw*sr.height()/sr.width())+2 ) );
	gview_->setFixedHeight( vh );
	// 右侧面板与左图共用同一个固定高度；setFixedHeight 会改写 sizeHint，
	// 布局行高由 vh 决定而不是面板内容，因此左图下方不再留白。
	if ( ampon && ampscroll_->height()!=vh )
	    ampscroll_->setFixedHeight( vh );
    }
    // 横向压缩、高度不缩：铺满固定高度，左图只被压窄，不与右侧面板产生高度差。
    gview_->fitInView( sr, Qt::IgnoreAspectRatio );
}


void uiGeoDevKitWorkbenchDlg::refreshSourceButtons()
{
    if ( !src3doriginal_ || !src3dprocessed_ ) return;
    const bool isorig = datasource_==QStringLiteral("original");
    const bool isproc = datasource_==QStringLiteral("processed");
    src3doriginal_->setChecked( isorig );
    src3dprocessed_->setChecked( isproc );
    auto sty = []( bool on ) {
	return on
	    ? QStringLiteral("QPushButton{background:#eaf2ff;border:1px solid #2f62bb;"
			     "color:#24509b;border-radius:4px;padding:4px 12px;}")
	    : QStringLiteral("QPushButton{background:#ffffff;border:1px solid #d7e2ee;"
			     "color:#4a6078;border-radius:4px;padding:4px 12px;}");
    };
    src3doriginal_->setStyleSheet( sty(isorig) );
    src3dprocessed_->setStyleSheet( sty(isproc) );
    if ( src3dtitle_ )
    {
	const QString vname = volcombo_ && volcombo_->currentIndex()>=0
			    ? volcombo_->currentText() : QStringLiteral("当前三维体");
	const QString wt = isproc && !lastwaveletlabel_.isEmpty()
	    ? QStringLiteral(" · %1 · %2 重构").arg(lastwaveletbasis_,lastwaveletlabel_)
	    : QString();
	src3dtitle_->setText( QStringLiteral("%1%2 · %3×%4×%5")
	    .arg(vname).arg(wt).arg(gridh_).arg(gridw_).arg(nsamp_) );
	src3dtitle_->setStyleSheet( QStringLiteral("color:#60758c;font-size:12px;") );
    }
    if ( hdr3name_ )
    {
	// 与源按钮行右端口径一致：优先用 IOObj 名（导入 SEG-Y 后写入工区）。
	QString vname = curmid_.isUdf() ? QString() : QString::fromUtf8(IOM().nameOf(curmid_));
	if ( vname.isEmpty() && volcombo_ && volcombo_->currentIndex()>=0 )
	    vname = volcombo_->currentText();
	if ( vname.isEmpty() ) vname = QStringLiteral("当前三维体");
	hdr3name_->setText( vname );   // 原软件深色标题条只显示数据体名
    }
}


void uiGeoDevKitWorkbenchDlg::renderView()
{
    refreshSourceButtons();
    if ( !gscene_ ) return;
    gscene_->clear();
    // Qt 的 QGraphicsScene::sceneRect() 在「未显式设置」时随内容只增不减：
    // 三维页画布 1000x600、平面图 1000x520，切回剖面 1000x480 后旧矩形仍生效，
    // 图像就被按 600 高缩放，下方出现白条。每次清空后必须复位为未设置状态。
    gscene_->setSceneRect( QRectF() );
    if ( orig_.empty() )
    {
	gscene_->addSimpleText( QStringLiteral("请先打开数据体或载入合成体演示") );
	const QRectF ibr = gscene_->itemsBoundingRect();
	if ( !ibr.isEmpty() ) gscene_->setSceneRect( ibr );
	return;
    }
    const int tab = viewtabs_ ? viewtabs_->currentIndex() : TabSection;
    if ( tab==TabFlow ) return;
    if ( tab==TabAttr ) { refreshAttrPage(); return; }
    if ( tab==TabPred ) { refreshPredPage(); return; }
    if ( tab==TabLog ) return;
    if ( tab==TabSection ) renderSectionInline();
    else if ( tab==TabPlan ) renderPlan();
    else if ( tab==TabThree ) renderOrtho3D();
    else if ( tab==TabEval ) refreshEvaluationPage();
    else
    {
	gscene_->addSimpleText( QStringLiteral(
	    "U-Net 训练与预测：请在流程中添加「U-Net 模型」节点，\n"
	    "并在右侧设置训练参数 / 阈值；也可切换到「评价」查看结果。") );
    }
    // 关键：把场景矩形收敛到「本次」实际绘制的内容，不能沿用之前页签留下的大矩形。
    const QRectF ibr = gscene_->itemsBoundingRect();
    if ( !ibr.isEmpty() ) gscene_->setSceneRect( ibr );
    // 与原软件一致：按比例完整显示，标题栏、坐标轴、色标都保留，
    // 图形区高度按图片比例自适应，不留大片空白。
    // 用按钮展开状态判断，而不是 isVisible()：构造期窗口尚未 show 时
    // 子控件 isVisible() 仍为 false，会导致剖面页统计/直方图停在空值。
    if ( amppanel_ && ampbtn_ && ampbtn_->isChecked() ) refreshAmplitudePanel();
    fitGraphicsArea();
}


void uiGeoDevKitWorkbenchDlg::renderPlan()
{
    const QImage img = currentImage();
    if ( img.isNull() ) return;
    const int W=1000, H=520, left=75, top=35, right=95, bottom=58;
    const double availw=W-left-right, availh=H-top-bottom;
    const double scale = std::min( availw/img.width(), availh/img.height() );
    const double dw = img.width()*scale, dh = img.height()*scale;
    const double ox = left+(availw-dw)/2., oy = top+(availh-dh)/2.;

    QImage canvas(W,H,QImage::Format_RGB32);
    canvas.fill( QColor(QStringLiteral("#101923")) );
    QPainter p(&canvas);
    p.setRenderHint( QPainter::Antialiasing, true );
    p.drawImage( QRectF(ox,oy,dw,dh), img );
    p.setPen( QPen(QColor(QStringLiteral("#60738e")),1.0) );
    p.drawRect( QRectF(ox,oy,dw,dh) );

    p.setFont( QFont(QStringLiteral("Microsoft YaHei"),9) );
    p.setPen( QColor(QStringLiteral("#becce0")) );
    for ( int k=0; k<=4; k++ )
    {
	const double f=k/4.0;
	const int ix = std::max(0,std::min(gridw_-1,(int)qRound(f*(gridw_-1))));
	const int iy = std::max(0,std::min(gridh_-1,(int)qRound(f*(gridh_-1))));
	p.drawText( QRectF(ox+f*dw-32,oy+dh+5,64,18), Qt::AlignCenter,
		    xl_.isEmpty() ? QString::number(ix)
				  : QString::number((int)xl_[ix]) );
	p.drawText( QRectF(ox-62,oy+f*dh-9,54,18), Qt::AlignRight,
		    il_.isEmpty() ? QString::number(iy)
				  : QString::number((int)il_[iy]) );
    }
    p.drawText( QRectF(ox,oy+dh+27,dw,18), Qt::AlignCenter,
		QStringLiteral("Crossline") );
    p.save();
    p.translate( 18, oy+dh/2 );
    p.rotate( -90 );
    p.drawText( QRectF(-dh/2,-12,dh,24), Qt::AlignCenter,
		QStringLiteral("Inline") );
    p.restore();

    if ( gridw_>1 && gridh_>1 )
    {
	const double xf = double(slicex_)/(gridw_-1);
	const double yf = double(slicei_)/(gridh_-1);
	p.setPen( QPen(QColor(QStringLiteral("#e6ba60")),1.0,Qt::DashLine) );
	p.drawLine( QLineF(ox+xf*dw,oy,ox+xf*dw,oy+dh) );
	p.drawLine( QLineF(ox,oy+yf*dh,ox+dw,oy+yf*dh) );
    }
    p.setPen( QColor(QStringLiteral("#9cacc0")) );
    p.drawText( QRectF(12,8,600,18), Qt::AlignLeft,
	QStringLiteral("时间切片 %1 ms · Inline %2 · Crossline %3")
	    .arg(t0_+sampleidx_*dt_,0,'f',1)
	    .arg(il_.isEmpty()?0:(int)il_[slicei_])
	    .arg(xl_.isEmpty()?0:(int)xl_[slicex_]) );
    p.end();
    gscene_->addPixmap( QPixmap::fromImage(canvas) );
}


void uiGeoDevKitWorkbenchDlg::renderSection( bool inlineview )
{
    const size_t ngrid = (size_t)gridw_*gridh_;
    if ( !gscene_ || nsamp_<=0 || ngrid==0 ) return;
    const std::vector<float>* vol = &volumefull_;
    if ( datasource_==QStringLiteral("processed")
	 && processedfull_.size()==ngrid*(size_t)nsamp_ ) vol=&processedfull_;
    if ( vol->empty() )
    {
	gscene_->addSimpleText( QStringLiteral("请先导入地震体或载入合成体演示") );
	return;
    }
    const int ntrace = inlineview ? gridw_ : gridh_;
    if ( ntrace<=1 ) return;

    QString palette = palettecombo_ ? palettecombo_->currentText()
			     : QStringLiteral("地震振幅色标");
    if ( palette==QStringLiteral("断层概率") )
	palette = QStringLiteral("地震振幅色标");
    const bool rev = reversepal_ && reversepal_->isChecked();

    float lo=-1.f, hi=1.f;
    currentAmplitudeRange( lo, hi );

    QImage tex( ntrace, nsamp_, QImage::Format_RGB32 );
    for ( int t=0; t<nsamp_; t++ )
    {
	const size_t tz = (size_t)t;
	for ( int j=0; j<ntrace; j++ )
	{
	    const int i = inlineview ? slicei_ : j;
	    const int x = inlineview ? j : slicex_;
	    if ( i<0 || i>=gridh_ || x<0 || x>=gridw_ ) continue;
	    const float v = (*vol)[((size_t)i*gridw_+x)*(size_t)nsamp_+tz];
	    // lo<0、hi>0：正侧除以 hi，负侧除以 -lo（正幅值），保留正负号。
	    // 旧写法 v/lo 因 lo<0 会把所有负振幅翻成正值，剖面缺失全部负相位。
	    const float nv = v>=0.f ? v/hi : v/(-lo);
	    tex.setPixel( j, t, amplitudeColor(
		std::max(-1.f,std::min(1.f,nv)), palette, rev) );
	}
    }

    const int W=1000, H=480, left=75, top=32, right=115, bottom=58;
    const double pw=W-left-right, ph=H-top-bottom;
    QImage canvas( W, H, QImage::Format_RGB32 );
    canvas.fill( QColor(QStringLiteral("#101923")) );
    QPainter p( &canvas );
    p.setRenderHint( QPainter::Antialiasing, true );
    p.drawImage( QRectF(left,top,pw,ph), tex );
    p.setPen( QPen(QColor(QStringLiteral("#60738e")),1.0) );
    p.drawRect( QRectF(left,top,pw,ph) );

    p.setFont( QFont(QStringLiteral("Microsoft YaHei"),9) );
    p.setPen( QColor(QStringLiteral("#becce0")) );
    const QVector<double>& axisv = inlineview ? xl_ : il_;
    for ( int k=0; k<=4; k++ )
    {
	const double f = k/4.0;
	const int idx = std::max(0,std::min(ntrace-1,(int)qRound(f*(ntrace-1))));
	p.drawText( QRectF(left+f*pw-32,top+ph+5,64,18), Qt::AlignCenter,
		    QString::number((int)axisv[idx]) );
	const double tm = t0_+qRound(f*(nsamp_-1))*dt_;
	p.drawText( QRectF(left-62,top+f*ph-9,54,18), Qt::AlignRight,
		    QString::number((int)qRound(tm)) );
    }
    p.drawText( QRectF(left,top+ph+27,pw,18), Qt::AlignCenter,
		inlineview ? QStringLiteral("Crossline") : QStringLiteral("Inline") );
    p.save();
    p.translate( 18, top+ph/2 );
    p.rotate( -90 );
    p.drawText( QRectF(-ph/2,-12,ph,24), Qt::AlignCenter,
		SI().zIsTime() ? QStringLiteral("双程时间 / ms")
			       : QStringLiteral("深度 / m") );
    p.restore();

    // 当前另一方向切片与当前时间采样，原软件用黄色虚线十字标出。
    const double xfrac = inlineview
	? double(slicex_)/std::max(1,gridw_-1)
	: double(slicei_)/std::max(1,gridh_-1);
    const double yfrac = double(sampleidx_)/std::max(1,nsamp_-1);
    p.setPen( QPen(QColor(QStringLiteral("#e6ba60")),1.0,Qt::DashLine) );
    p.drawLine( QLineF(left+xfrac*pw,top,left+xfrac*pw,top+ph) );
    p.drawLine( QLineF(left,top+yfrac*ph,left+pw,top+yfrac*ph) );
    p.setPen( Qt::SolidLine );

    // 层位叠加（.swdata 或 UDF/CSV/TXT 导入），画法与原软件一致：
    // 深色描边 + 绿色主线，保证在暖色同相轴上仍清晰可见。
    if ( showhorizon_ && showhorizon_->isChecked()
	 && horizon_.size()==ngrid && nsamp_>1 )
    {
	p.save();
	p.setClipRect( QRectF(left,top,pw,ph) );
	for ( int pass=0; pass<2; pass++ )
	{
	    p.setPen( QPen(pass==0 ? QColor(QStringLiteral("#10251d"))
				   : QColor(QStringLiteral("#51e3a4")),
			    pass==0 ? 4.5 : 2.5) );
	    QPolygonF poly;
	    bool drawing = false;
	    for ( int j=0; j<ntrace; j++ )
	    {
		const int i = inlineview ? slicei_ : j;
		const int x = inlineview ? j : slicex_;
		const double tm = horizon_[(size_t)i*gridw_+x];
		const double sf = (tm-t0_)/dt_;
		if ( !std::isfinite(tm) || sf<0. || sf>nsamp_-1 )
		{
		    if ( drawing ) { p.drawPolyline(poly); poly.clear(); drawing=false; }
		    continue;
		}
		poly << QPointF( left+(j+0.5)*pw/ntrace,
				 top+(sf+0.5)*ph/nsamp_ );
		drawing = true;
	    }
	    if ( drawing ) p.drawPolyline( poly );
	}
	p.restore();
    }

    // 振幅色标：1 / 0.5 / 0 / -0.5 / -1，与参考截图一致。
    const int bx = left+(int)pw+24, bw=11;
    for ( int y=0; y<(int)ph; y++ )
    {
	const float nv = 1.f-2.f*y/float(ph);
	p.fillRect( bx, top+y, bw, 1, amplitudeColor(nv,palette,rev) );
    }
    p.setPen( QColor(QStringLiteral("#c9d8eb")) );
    p.drawText( QRectF(bx-24,top-22,bw+58,18), Qt::AlignCenter,
		QStringLiteral("归一化振幅") );
    for ( int v=-2; v<=2; v++ )
    {
	const float nv = v/2.f;
	const int yy = top+(int)qRound((1.f-nv)*ph/2.f);
	p.setPen( QPen(QColor(QStringLiteral("#7890ab")),1) );
	p.drawLine( QLineF(bx+bw,yy,bx+bw+4,yy) );
	p.setPen( QColor(QStringLiteral("#c9d8eb")) );
	p.drawText( QRectF(bx+bw+6,yy-9,44,18), Qt::AlignLeft,
		QString::number(nv,'g',3) );
    }

    p.setPen( QColor(QStringLiteral("#9cacc0")) );
    p.drawText( QRectF(12,8,600,18), Qt::AlignLeft,
	QStringLiteral("%1 %2 · %3×%4×%5 · %6 ms · %7")
	    .arg( inlineview ? QStringLiteral("Inline") : QStringLiteral("Crossline") )
	    .arg( inlineview ? (int)il_[slicei_] : (int)xl_[slicex_] )
	    .arg(gridh_).arg(gridw_).arg(nsamp_)
	    .arg(dt_,0,'f',1)
	    .arg( datasource_==QStringLiteral("processed")
		  ? QStringLiteral("小波重构体") : QStringLiteral("原始体") ) );
    p.end();

    gscene_->addPixmap( QPixmap::fromImage(canvas) );
}


void uiGeoDevKitWorkbenchDlg::renderSectionInline()
{
    renderSection( true );
}


void uiGeoDevKitWorkbenchDlg::renderSectionXline()
{
    renderSection( false );
}


void uiGeoDevKitWorkbenchDlg::renderOrtho3D()
{
    const size_t ngrid = (size_t)gridw_*gridh_;
    if ( nsamp_<=0 || ngrid==0 ) return;

    const std::vector<float>* vol = &volumefull_;
    if ( datasource_==QStringLiteral("processed")
	 && processedfull_.size()==ngrid*(size_t)nsamp_ ) vol=&processedfull_;
    if ( vol->empty() )
    {
	gscene_->addSimpleText( QStringLiteral("请先导入地震体或载入合成体演示") );
	return;
    }

    // 与剖面视图共用色标范围，保证原始体 / 小波重构体切换后量纲一致。
    float lo=-1.f, hi=1.f;
    currentAmplitudeRange( lo, hi );
    if ( lo>=0.f ) lo = -1.f;
    if ( hi<=0.f ) hi =  1.f;

    const QString palette = palettecombo_ ? palettecombo_->currentText()
			     : QStringLiteral("地震振幅色标");
    const bool rev = reversepal_ && reversepal_->isChecked();
    auto colorFor = [&]( float v ) -> QRgb {
	// 与剖面视图一致：正侧除以 hi、负侧除以 -lo，保留振幅正负号。
	const float nv = v>=0.f ? v/hi : v/(-lo);
	return amplitudeColor( qBound(-1.f,nv,1.f), palette, rev );
    };
    auto valueAt = [&]( int i, int x, int t ) -> float {
	const size_t idx = ((size_t)i*gridw_+x)*(size_t)nsamp_+t;
	return idx<vol->size() ? (*vol)[idx] : 0.f;
    };

    const int si = qBound( 0, slicei_, gridh_-1 );
    const int sx = qBound( 0, slicex_, gridw_-1 );
    const int st = qBound( 0, sampleidx_, nsamp_-1 );

    // 三张正交切片纹理：Inline 面(x,t)、Crossline 面(i,t)、时间面(x,i)。
    // 拖动旋转只改变投影，不重算纹理；切片位置或数据源变化时才重建。
    const QString texkey = QStringLiteral("%1|%2|%3|%4")
	.arg(datasource_)
	.arg((quint64)(size_t)vol,0,16)
	.arg((quint64)vol->size())
	.arg(texversion_);
    if ( texsi_!=si || texsx_!=sx || texst_!=st || texdatasource_!=texkey
	 || texinline_.isNull() || texcross_.isNull() || textime_.isNull() )
    {
	texinline_ = QImage( gridw_, nsamp_, QImage::Format_RGB32 );
	for ( int t=0; t<nsamp_; t++ )
	    for ( int x=0; x<gridw_; x++ )
		texinline_.setPixel( x, t, colorFor(valueAt(si,x,t)) );

	texcross_ = QImage( gridh_, nsamp_, QImage::Format_RGB32 );
	for ( int t=0; t<nsamp_; t++ )
	    for ( int i=0; i<gridh_; i++ )
		texcross_.setPixel( i, t, colorFor(valueAt(i,sx,t)) );

	textime_ = QImage( gridw_, gridh_, QImage::Format_RGB32 );
	for ( int i=0; i<gridh_; i++ )
	    for ( int x=0; x<gridw_; x++ )
		textime_.setPixel( x, i, colorFor(valueAt(i,x,st)) );

	texdatasource_ = texkey;
	texsi_ = si; texsx_ = sx; texst_ = st;
    }

    const int W=1000, H=600;
    QImage canvas( W, H, QImage::Format_RGB32 );
    canvas.fill( QColor(QStringLiteral("#0e1721")) );
    QPainter p( &canvas );
    p.setRenderHint( QPainter::Antialiasing, true );

    // 轨道视角正交投影：yaw 绕时间轴，pitch 控制俯仰；拖动时实时重投影。
    const double rad = 3.14159265358979323846/180.;
    const double yaw = viewyaw_*rad;
    const double pitch = viewpitch_*rad;
    const double cy = std::cos(yaw), sny = std::sin(yaw);
    const double cp = std::cos(pitch), snp = std::sin(pitch);
    auto raw = [&]( double u, double v, double w ) -> QPointF {
	return QPointF( cy*u + sny*v,
			sny*snp*u - cy*snp*v + cp*w );
    };
    double minx=1e30, maxx=-1e30, miny=1e30, maxy=-1e30;
    for ( int k=0; k<8; k++ )
    {
	const QPointF r = raw( k&1 ? 1.:0., k&2 ? 1.:0., k&4 ? 1.:0. );
	minx = std::min(minx,r.x()); maxx = std::max(maxx,r.x());
	miny = std::min(miny,r.y()); maxy = std::max(maxy,r.y());
    }
    const QRectF area( 40., 70., 700., 500. );
    const double scale = std::min( area.width()/std::max(1e-6,maxx-minx),
				   area.height()/std::max(1e-6,maxy-miny) )
			 * viewzoom_;
    const QPointF mid( (minx+maxx)/2., (miny+maxy)/2. );
    const QPointF ctr = area.center();
    auto P = [&]( double u, double v, double w ) -> QPointF {
	const QPointF r = raw(u,v,w);
	return QPointF( ctr.x()+(r.x()-mid.x())*scale,
			ctr.y()+(r.y()-mid.y())*scale );
    };
    // 视点方向：深度越大越远，planes 按远→近绘制。
    auto depth = [&]( double u, double v, double w ) -> double {
	return -sny*cp*u + cy*cp*v + snp*w;
    };
    const double uf = gridw_>1 ? double(sx)/(gridw_-1) : 0.5;
    const double vf = gridh_>1 ? double(si)/(gridh_-1) : 0.5;
    const double wf = nsamp_>1 ? double(st)/(nsamp_-1) : 0.5;

    auto drawQuad = [&]( const QImage& tex, const QPointF& a,
			 const QPointF& b, const QPointF& c, qreal alpha ) {
	if ( tex.isNull() || tex.width()<1 || tex.height()<1 ) return;
	p.save();
	p.setOpacity( alpha );
	const double m11 = (b.x()-a.x())/tex.width();
	const double m21 = (b.y()-a.y())/tex.width();
	const double m12 = (c.x()-a.x())/tex.height();
	const double m22 = (c.y()-a.y())/tex.height();
	p.setTransform( QTransform(m11,m12,m21,m22,a.x(),a.y()), true );
	p.drawImage( 0, 0, tex );
	p.restore();
	QPolygonF poly;
	poly << a << b << (b+c-a) << c;
	p.setPen( QPen(QColor(QStringLiteral("#6f88a6")),1.0) );
	p.drawPolygon( poly );
    };

    struct Plane { QImage* tex; QPointF a,b,c; double dep; };
    QVector<Plane> planes;
    Plane pl;
    pl.tex=&texinline_; pl.a=P(0.,vf,0.); pl.b=P(1.,vf,0.);
    pl.c=P(0.,vf,1.); pl.dep=depth(0.5,vf,0.5); planes.push_back(pl);
    pl.tex=&texcross_; pl.a=P(uf,0.,0.); pl.b=P(uf,1.,0.);
    pl.c=P(uf,0.,1.); pl.dep=depth(uf,0.5,0.5); planes.push_back(pl);
    pl.tex=&textime_; pl.a=P(0.,0.,wf); pl.b=P(1.,0.,wf);
    pl.c=P(0.,1.,wf); pl.dep=depth(0.5,0.5,wf); planes.push_back(pl);
    std::sort( planes.begin(), planes.end(),
	       []( const Plane& a, const Plane& b ){ return a.dep>b.dep; } );
    for ( const Plane& one : planes )
	drawQuad( *one.tex, one.a, one.b, one.c, 0.94 );

    // 立方体线框（12 条棱）。
    p.setPen( QPen(QColor(QStringLiteral("#7ba0c8")),1.2) );
    for ( int v=0; v<=1; v++ )
	for ( int w=0; w<=1; w++ )
	    p.drawLine( P(0.,v,w), P(1.,v,w) );
    for ( int u=0; u<=1; u++ )
	for ( int w=0; w<=1; w++ )
	    p.drawLine( P(u,0.,w), P(u,1.,w) );
    for ( int u=0; u<=1; u++ )
	for ( int v=0; v<=1; v++ )
	    p.drawLine( P(u,v,0.), P(u,v,1.) );

    // 原软件三维画布内不放标题/提示：数据体名与切片位置已在深色标题条、
    // 状态行显示，这里只保留立方体、切片与坐标轴文字，避免重复占画面。

    // 坐标轴文字。
    p.setFont( QFont(QStringLiteral("Microsoft YaHei"),10) );
    p.setPen( QColor(QStringLiteral("#c9d8eb")) );
    const QPointF li = P(0.,1.14,0.);
    const QPointF lc = P(1.14,0.,0.);
    const QPointF lt = P(1.,1.,1.14);
    p.drawText( QRectF(li.x()-92,li.y()-30,110,20), Qt::AlignCenter,
		QStringLiteral("Inline") );
    p.drawText( QRectF(lc.x()-24,lc.y()-32,110,20), Qt::AlignCenter,
		QStringLiteral("Crossline") );
    p.drawText( QRectF(lt.x()+16,lt.y()+54,110,20), Qt::AlignLeft,
		QStringLiteral("时间 / ms") );

    // 归一化振幅色标，与原软件一致：+1 → -1。
    const int bx=790, by=95, bw=12, bh=310;
    for ( int y=0; y<bh; y++ )
    {
	const float nv = 1.f-2.f*y/float(bh);
	p.fillRect( bx, by+y, bw, 1, amplitudeColor(nv,palette,rev) );
    }
    p.setPen( QColor(QStringLiteral("#c9d8eb")) );
    p.drawText( QRectF(bx-28,by-24,bw+66,18), Qt::AlignCenter,
		QStringLiteral("归一化振幅") );
    for ( int k=-2; k<=2; k++ )
    {
	const float nv = k/2.f;
	const int yy = by+(int)qRound((1.f-nv)*bh/2.f);
	p.setPen( QPen(QColor(QStringLiteral("#7890ab")),1) );
	p.drawLine( QLineF(bx+bw,yy,bx+bw+4,yy) );
	p.setPen( QColor(QStringLiteral("#c9d8eb")) );
	p.drawText( QRectF(bx+bw+6,yy-9,44,18), Qt::AlignLeft,
		QString::number(nv,'g',3) );
    }
    p.end();

    gscene_->addPixmap( QPixmap::fromImage(canvas) );
}


void uiGeoDevKitWorkbenchDlg::renderGrid()
{
    const QImage img = currentImage();
    if ( img.isNull() ) return;
    // 与其它 render* 入口一致：先清空，避免旧页签图像残留撑大场景矩形。
    gscene_->clear();
    const QPixmap pm = QPixmap::fromImage(
	img.scaledToHeight( 420, Qt::FastTransformation ) );
    gscene_->addPixmap( pm );
    gscene_->addSimpleText( QStringLiteral("属性 / 后验概率 / 标签视图") )
	   ->setPos( 0, -24 );
    // 与 renderView() 口径一致：清空后的场景矩形只反映本次内容。
    gscene_->setSceneRect( QRectF() );
    const QRectF ibr = gscene_->itemsBoundingRect();
    if ( !ibr.isEmpty() ) gscene_->setSceneRect( ibr );
}


static QImage makeEvalCanvas( int w, int h, const QString& title )
{
    QImage img( w, h, QImage::Format_RGB32 );
    img.fill( QColor(QStringLiteral("#111c2b")) );
    QPainter p( &img );
    p.setRenderHint( QPainter::Antialiasing, false );
    p.setPen( QColor(QStringLiteral("#d8e7fa")) );
    QFont f; f.setPointSize( 11 ); p.setFont( f );
    p.drawText( QRect(12,6,w-24,24), Qt::AlignLeft|Qt::AlignVCenter, title );
    p.end();
    return img;
}


void uiGeoDevKitWorkbenchDlg::drawEvalProbability()
{
    if ( !evalchartprob_ || prob_.empty() ) return;
    const int w = probw_>0?probw_:gridw_, h = probh_>0?probh_:gridh_;
    if ( w<=0 || h<=0 ) return;
    const bool graded = evalmode_==0 && evaldisplay_
	&& evaldisplay_->currentIndex()==0;   // 0=可靠性分级 1=连续概率
    const int cw=520, ch=380;
    QImage canvas = makeEvalCanvas( cw, ch,
	graded ? QStringLiteral("断层可靠性分级") : QStringLiteral("断层概率") );
    QPainter p( &canvas );
    // 把概率网格缩放进画布中部
    const int maxw=460, maxh=290;
    const double sc = std::min(double(maxw)/w, double(maxh)/h);
    const int dw = std::max(1,(int)(w*sc)), dh = std::max(1,(int)(h*sc));
    const int ox = (cw-dw)/2, oy = 50;
    QImage grid( w, h, QImage::Format_RGB32 );
    const QColor cols[4] = { QColor(QStringLiteral("#ffffff")),
	QColor(QStringLiteral("#20b34b")), QColor(QStringLiteral("#2865cf")),
	QColor(QStringLiteral("#e13e3e")) };
    for ( int y=0; y<h; y++ )
	for ( int x=0; x<w; x++ )
	{
	    const float v = prob_[(size_t)y*w+x];
	    QColor c;
	    if ( graded )
	    {
		const int lv = v>=0.9f?3:(v>=0.7f?2:(v>=0.5f?1:0));
		c = cols[lv];
	    }
	    else
	    {
		const int t = (int)(std::max(0.f,std::min(1.f,v))*255);
		c = QColor( 35+210*t/255, 80+100*t/255, 190-130*t/255 );
	    }
	    grid.setPixel( x, y, c.rgb() );
	}
    p.drawImage( QRect(ox,oy,dw,dh), grid );
    if ( graded )
    {
	const QString names[4] = { QStringLiteral("非断层"),
	    QStringLiteral("不可靠"), QStringLiteral("较可靠"), QStringLiteral("可靠") };
	for ( int i=0; i<4; i++ )
	{
	    const int x=12+i*128;
	    p.fillRect( QRect(x,344,10,10), cols[i] );
	    p.setPen( QColor(QStringLiteral("#d8e7fa")) );
	    p.drawText( QRect(x+14,340,110,18), Qt::AlignLeft, names[i] );
	}
    }
    p.end();
    const QPixmap pm = QPixmap::fromImage( canvas );
    evalchartprob_->setPixmap( pm.scaledToWidth(
	std::max(200,evalchartprob_->width()-8), Qt::FastTransformation ) );
}


void uiGeoDevKitWorkbenchDlg::drawEvalHistogram()
{
    if ( !evalcharthist_ || prob_.empty() ) return;
    const bool graded = evalmode_==0 && evaldisplay_
	&& evaldisplay_->currentIndex()==0;
    if ( graded ) { drawEvalReliability(); return; }
    const int cw=520, ch=380;
    QImage canvas = makeEvalCanvas( cw, ch, QStringLiteral("概率分布") );
    QPainter p( &canvas );
    int bins[20] = {0};
    for ( float v : prob_ )
    {
	int k = (int)(v*20); if ( k<0 ) k=0; if ( k>19 ) k=19;
	bins[k]++;
    }
    int mx=1; for ( int k=0; k<20; k++ ) mx=std::max(mx,bins[k]);
    const int l=65,t=65,w=420,h=245;
    p.setPen( QColor(QStringLiteral("#53657c")) );
    p.drawLine( l,t,l,t+h ); p.drawLine( l,t+h,l+w,t+h );
    for ( int k=0; k<20; k++ )
    {
	const int bh=(int)((double)bins[k]/mx*h);
	p.fillRect( QRect(l+k*w/20+2,t+h-bh,w/20-4,bh),
		    QColor(QStringLiteral("#659ded")) );
    }
    p.setPen( QColor(QStringLiteral("#ffd18a")) );
    const int tx = l+(int)(evalThreshold()*w);
    p.drawLine( tx,t,tx,t+h );
    p.setPen( QColor(QStringLiteral("#b5c7de")) );
    QFont f; f.setPointSize(9); p.setFont(f);
    p.drawText( QRect(tx-70,32,140,20), Qt::AlignRight,
	QStringLiteral("阈值 %1").arg(evalThreshold(),0,'f',2) );
    p.end();
    evalcharthist_->setPixmap( QPixmap::fromImage(canvas).scaledToWidth(
	std::max(200,evalcharthist_->width()-8), Qt::FastTransformation ) );
}


void uiGeoDevKitWorkbenchDlg::drawEvalReliability()
{
    if ( !evalcharthist_ ) return;
    const int cw=520, ch=380;
    QImage canvas = makeEvalCanvas( cw, ch, QStringLiteral("断层点可靠性占比") );
    QPainter p( &canvas );
    const int fp = (int)evalstats_.value(QStringLiteral("faultPoints"),0.);
    const int counts[3] = { (int)evalstats_.value(QStringLiteral("reliable"),0.),
	(int)evalstats_.value(QStringLiteral("fairly"),0.),
	(int)evalstats_.value(QStringLiteral("weak"),0.) };
    const QColor cols[3] = { QColor(QStringLiteral("#e13e3e")),
	QColor(QStringLiteral("#2865cf")), QColor(QStringLiteral("#20b34b")) };
    const QString names[3] = { QStringLiteral("可靠断层"),
	QStringLiteral("较可靠断层"), QStringLiteral("不可靠断层") };
    const int l=160,t=75,w=320;
    for ( int i=0; i<3; i++ )
    {
	const int y=t+i*80;
	p.setPen( QColor(QStringLiteral("#d8e7fa")) );
	p.drawText( QRect(12,y,140,30), Qt::AlignRight|Qt::AlignVCenter, names[i] );
	const double share = fp ? (double)counts[i]/fp : 0.;
	p.fillRect( QRect(l,y,(int)(share*w),32), cols[i] );
	p.setPen( QColor(QStringLiteral("#e1edff")) );
	p.drawText( QRect(l+(int)(share*w)-5,y,70,30), Qt::AlignRight|Qt::AlignVCenter,
	    QStringLiteral("%1 · %2").arg(evalPct(share)).arg(counts[i]) );
    }
    p.end();
    evalcharthist_->setPixmap( QPixmap::fromImage(canvas).scaledToWidth(
	std::max(200,evalcharthist_->width()-8), Qt::FastTransformation ) );
}


void uiGeoDevKitWorkbenchDlg::drawEvalConfusion()
{
    if ( !evalchartconf_ ) return;
    const int cw=520, ch=380;
    QImage canvas = makeEvalCanvas( cw, ch, QStringLiteral("混淆矩阵") );
    QPainter p( &canvas );
    const int tp=(int)evalstats_.value(QStringLiteral("tp"),0.),
	      fn=(int)evalstats_.value(QStringLiteral("fn"),0.),
	      fp=(int)evalstats_.value(QStringLiteral("fp"),0.),
	      tn=(int)evalstats_.value(QStringLiteral("tn"),0.);
    const int vals[4]={tp,fn,fp,tn};
    const QString names[4]={QStringLiteral("TP · 正确检出"),QStringLiteral("FN · 漏检"),
	QStringLiteral("FP · 误报"),QStringLiteral("TN · 正确排除")};
    int mx=1; for ( int i=0;i<4;i++ ) mx=std::max(mx,vals[i]);
    const int l=140,t=95,w=120,h=105;
    QFont f; f.setPointSize(10); p.setFont(f);
    p.setPen( QColor(QStringLiteral("#bdcfe5")) );
    p.drawText( QRect(l,60,2*w,24), Qt::AlignCenter, QStringLiteral("预测类别") );
    p.drawText( QRect(l,82,w,20), Qt::AlignCenter, QStringLiteral("断层（1）") );
    p.drawText( QRect(l+w,82,w,20), Qt::AlignCenter, QStringLiteral("非断层（0）") );
    for ( int k=0; k<4; k++ )
    {
	const int x=l+(k%2)*w, y=t+(k/2)*h;
	const double v=(double)vals[k]/mx;
	p.fillRect( QRect(x+2,y+2,w-4,h-4),
	    QColor(35+(int)(v*28),57+(int)(v*73),85+(int)(v*120)) );
	p.setPen( QColor(QStringLiteral("#e1edff")) );
	p.drawText( QRect(x,y+18,w,24), Qt::AlignCenter, names[k] );
	QFont b; b.setPointSize(17); b.setBold(true); p.setFont(b);
	p.drawText( QRect(x,y+55,w,32), Qt::AlignCenter, QString::number(vals[k]) );
	p.setFont(f);
    }
    p.end();
    evalchartconf_->setPixmap( QPixmap::fromImage(canvas).scaledToWidth(
	std::max(200,evalchartconf_->width()-4), Qt::FastTransformation ) );
}


void uiGeoDevKitWorkbenchDlg::exportEvalCSV()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出评价指标 CSV"), QStringLiteral("evaluation_metrics.csv"),
	QStringLiteral("CSV (*.csv)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::WriteOnly|QIODevice::Text) ) return;
    QTextStream ts( &f );
    ts << QStringLiteral("指标,值\n");
    const QStringList keys = evalmode_==0
	? QStringList({QStringLiteral("可靠断层占比"),QStringLiteral("较可靠占比"),
	    QStringLiteral("不可靠占比"),QStringLiteral("预测断层点"),
	    QStringLiteral("概率误差 alpha"),QStringLiteral("MAE")})
	: QStringList({QStringLiteral("准确率"),QStringLiteral("查准率"),
	    QStringLiteral("召回率"),QStringLiteral("F1"),QStringLiteral("IoU"),
	    QStringLiteral("有效对照点")});
    for ( int i=0; i<evalmetricvals_.size() && i<keys.size(); i++ )
	ts << keys[i] << ',' << evalmetricvals_[i]->text() << '\n';
    f.close();
    logMsg( QStringLiteral("评价指标已导出：%1").arg(fn) );
}


void uiGeoDevKitWorkbenchDlg::exportEvalPNG()
{
    QWidget* w = evalmode_==0 ? (QWidget*)evalpostcharts_ : (QWidget*)evalconfchart_;
    if ( !w ) return;
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出评价图 PNG"), QStringLiteral("evaluation.png"),
	QStringLiteral("PNG (*.png)") );
    if ( fn.isEmpty() ) return;
    w->grab().save( fn );
    logMsg( QStringLiteral("评价图已导出：%1").arg(fn) );
}


bool uiGeoDevKitWorkbenchDlg::eventFilter( QObject* obj, QEvent* ev )
{
    const bool from3dview = gview_ &&
	( obj==gview_ || obj==gview_->viewport() );
    if ( from3dview && viewtabs_ && viewtabs_->currentIndex()==TabThree )
    {
	if ( ev->type()==QEvent::MouseButtonPress )
	{
	    QMouseEvent* me = static_cast<QMouseEvent*>( ev );
	    if ( me->button()==Qt::LeftButton )
	    {
		viewdrag_ = true;
		viewlast_ = me->pos();
		return true;
	    }
	}
	else if ( ev->type()==QEvent::MouseMove && viewdrag_ )
	{
	    QMouseEvent* me = static_cast<QMouseEvent*>( ev );
	    const QPoint d = me->pos()-viewlast_;
	    viewlast_ = me->pos();
	    if ( !d.isNull() )
	    {
		viewyaw_ += d.x()*0.6;
		while ( viewyaw_>180. ) viewyaw_ -= 360.;
		while ( viewyaw_<-180. ) viewyaw_ += 360.;
		viewpitch_ = qBound( -80., viewpitch_+d.y()*0.4, 80. );
		renderView();
		setStatus( QStringLiteral("三维视角 · 方位 %1° / 俯仰 %2°")
		    .arg(viewyaw_,0,'f',0).arg(viewpitch_,0,'f',0) );
	    }
	    return true;
	}
	else if ( ev->type()==QEvent::MouseButtonRelease )
	{
	    viewdrag_ = false;
	    return true;
	}
	else if ( ev->type()==QEvent::Wheel )
	{
	    QWheelEvent* we = static_cast<QWheelEvent*>( ev );
	    viewzoom_ = qBound( 0.5,
		viewzoom_*(we->angleDelta().y()>0 ? 1.1 : 0.9), 3.0 );
	    renderView();
	    return true;
	}
    }
    return QDialog::eventFilter( obj, ev );
}


void uiGeoDevKitWorkbenchDlg::resetView()
{
    if ( !gview_ || !gscene_ ) return;
    if ( viewtabs_ && viewtabs_->currentIndex()==TabThree )
    {
	viewyaw_ = -20.;
	viewpitch_ = 25.;
	viewzoom_ = 1.;
	renderView();
	setStatus( QStringLiteral("三维视角已复位") );
	return;
    }
    // 剖面/平面复位=完整显示：恢复坐标轴与标题全部可见。
    gview_->fitInView( gscene_->sceneRect(), Qt::IgnoreAspectRatio );
}


void uiGeoDevKitWorkbenchDlg::logMsg( const QString& msg )
{
    if ( logfld_ ) logfld_->appendPlainText( msg );
    // 日志页：镜像所有日志，保持与底部日志区一致。
    if ( logpagefld_ )
    {
	logpagefld_->appendPlainText( msg );
	logpagefld_->verticalScrollBar()->setValue(
	    logpagefld_->verticalScrollBar()->maximum() );
    }
}


void uiGeoDevKitWorkbenchDlg::setStatus( const QString& msg )
{
    if ( statuslbl_ ) statuslbl_->setText( msg );
}


QString uiGeoDevKitWorkbenchDlg::trainRunningText( const QString& detail ) const
{
    // 参考软件训练中状态行：绿色「运行中」+ 引擎名 + 可选进度细节。
    const int eng = trainenginecombo_ ? trainenginecombo_->currentIndex() : 0;
    const QString engine = eng==0 ? QStringLiteral("启动 C++ 原生引擎")
			 : eng==1 ? QStringLiteral("启动 MATLAB")
				  : QStringLiteral("启动 Python 引擎");
    QString s = QStringLiteral(
	"<span style=\"color:#1a9c5b;font-weight:600;\">运行中</span>"
	"　<span style=\"color:#33445c;\">%1</span>" ).arg( engine );
    if ( !detail.isEmpty() )
	s += QStringLiteral( "　<span style=\"color:#64748b;\">%1</span>" ).arg( detail );
    return s;
}


void uiGeoDevKitWorkbenchDlg::setTrainBusyUI( bool busy )
{
    // 顶部工具栏主按钮：训练中显示「正在计算...」并禁用（对齐参考软件）。
    if ( runbtn_ )
    {
	runbtn_->setEnabled( !busy );
	if ( busy )
	{
	    runbtn_->setText( QStringLiteral("正在计算...") );
	    runbtn_->setStyleSheet( QStringLiteral(
		"background:#9aa9bd;color:white;border-color:#9aa9bd;" ) );
	}
	else
	{
	    runbtn_->setText( QStringLiteral("运行完整流程") );
	    runbtn_->setStyleSheet( QStringLiteral(
		"background:#2f62bb;color:white;border-color:#2f62bb;" ) );
	}
    }

    // 按钮行：开始训练禁用、停止训练可用、其余禁用。
    if ( unettrainbtn_ ) unettrainbtn_->setEnabled( !busy );
    if ( unetstopbtn_ )  unetstopbtn_->setEnabled( busy );
    if ( unetpredbtn_ )  unetpredbtn_->setEnabled( !busy );
    if ( unetlookbtn_ )  unetlookbtn_->setEnabled( !busy );
    if ( unetevalpbtn_ ) unetevalpbtn_->setEnabled( !busy );
    if ( unetsavebtn_ )  unetsavebtn_->setEnabled( !busy );
    if ( unetimpbtn_ )   unetimpbtn_->setEnabled( !busy );

    if ( busy && unetstatus_ )
	unetstatus_->setText( trainRunningText( QString() ) );
}
