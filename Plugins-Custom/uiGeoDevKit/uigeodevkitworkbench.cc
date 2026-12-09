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

#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFile>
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
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QLineF>
#include <QPainter>
#include <QPointer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPen>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>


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
    setWindowTitle( QStringLiteral("地震解释工作台 · 寺河项目 · OpendTect") );
    resize( 1480, 980 );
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
	viewtabs_->setCurrentIndex( 3 );
	renderGrid();
	setStatus( QStringLiteral("演示流程执行完毕") );
    }
    // 真实数据验收：OD_GEODEVKIT_WORKBENCH=real 时直接吃 E:\矿大项目\软件test
    // 的 SEG-Y / 属性图 / 标签，跑一遍完整流程并把指标落盘，便于与老版对比。
    else if ( qgetenv("OD_GEODEVKIT_WORKBENCH")=="real" )
    {
	loadRealSiheData();
	runAll();
	viewtabs_->setCurrentIndex( 3 );
	renderGrid();
	setStatus( QStringLiteral("真实数据完整流程执行完毕") );
	writeRealReport();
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
    QLabel* proj = new QLabel( QStringLiteral("寺河项目 · OpendTect 模块工作区") );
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
    dataList_->addItem( QStringLiteral("▦ 载入本地示例体") );
    dataList_->addItem( QStringLiteral("∿ 合成体演示") );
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
    QHBoxLayout* actrow = new QHBoxLayout;
    QPushButton* delb = new QPushButton( QStringLiteral("删除此模块") );
    QPushButton* undob = new QPushButton( QStringLiteral("撤销编辑") );
    actrow->addWidget( delb ); actrow->addWidget( undob );
    ll->addLayout( actrow );
    QObject::connect( delb, &QPushButton::clicked, this, [this](){ removeNode(); } );
    QObject::connect( undob, &QPushButton::clicked, this, [this](){
	if ( !nodes_.isEmpty() ) { nodes_.remove( nodes_.size()-1 ); refreshVolumeList(); }
	refreshFlowList(); setStatus( QStringLiteral("已撤销最后一步") );
    } );
    projmeta_ = new QLabel( QStringLiteral(
	"项目：寺河项目\n数据体 · 沿层属性 · 小波重构 · U-Net\n"
	"引擎：MODWT(4基) + ONNX Runtime") );
    projmeta_->setWordWrap( true );
    projmeta_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    ll->addStretch( 1 ); ll->addWidget( projmeta_ );
    split->addWidget( left );

    // center --------------------------------------------------------------
    QWidget* center = new QWidget;
    QVBoxLayout* cl = new QVBoxLayout( center );
    QHBoxLayout* toolbar = new QHBoxLayout;
    QPushButton* openflow = new QPushButton( QStringLiteral("打开流程") );
    QPushButton* opendata = new QPushButton( QStringLiteral("打开数据") );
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
    QObject::connect( opendata, &QPushButton::clicked, this, [this](){ pickVolume(); } );
    QObject::connect( runbtn_, &QPushButton::clicked, this, [this](){ runAll(); } );
    QObject::connect( viewbtn, &QPushButton::clicked, this, [this](){
	viewtabs_->setCurrentIndex( 0 ); renderView(); } );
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
    savebtn->setMenu( savemenu );
    QObject::connect( a1, &QAction::triggered, this, [this](){ saveFlow(); } );
    QObject::connect( a2, &QAction::triggered, this, [this](){ saveData(); } );
    QObject::connect( a3, &QAction::triggered, this, [this](){ saveImage(); } );
    QObject::connect( a4, &QAction::triggered, this, [this](){ saveModel(); } );
    QObject::connect( a5, &QAction::triggered, this, [this](){ saveMetrics(); } );

    flowhint_ = new QLabel( QStringLiteral(
	"流程：数据体导入 → 小波分解重构 → 沿层属性 → U-Net → 后验概率 → 混淆矩阵 → 结果展示") );
    flowhint_->setWordWrap( true );
    flowhint_->setStyleSheet( QStringLiteral("color:#687b92;font-size:12px;") );
    cl->addWidget( flowhint_ );

    viewtabs_ = new QTabWidget;
    viewtabs_->addTab( new QWidget, QStringLiteral("剖面") );
    viewtabs_->addTab( new QWidget, QStringLiteral("平面") );
    viewtabs_->addTab( new QWidget, QStringLiteral("三维") );
    viewtabs_->addTab( new QWidget, QStringLiteral("评价") );
    viewtabs_->addTab( new QWidget, QStringLiteral("U-Net 训练与预测") );
    cl->addWidget( viewtabs_, 1 );

    QHBoxLayout* viewctl = new QHBoxLayout;
    srccombo_ = new QComboBox;
    srccombo_->addItems( { QStringLiteral("原始体"), QStringLiteral("小波重构体"),
			   QStringLiteral("沿层属性"), QStringLiteral("U-Net 预测") } );
    srccombo_->setEnabled( false );
    palettecombo_ = new QComboBox;
    palettecombo_->addItems( { QStringLiteral("红白蓝"), QStringLiteral("灰度"),
			       QStringLiteral("断层概率") } );
    rangecombo_ = new QComboBox;
    rangecombo_->addItems( { QStringLiteral("自动归一化 · 当前体"),
			     QStringLiteral("统一色标 · 原始体"),
			     QStringLiteral("手动振幅范围") } );
    samplespin_ = new QSpinBox; samplespin_->setRange( 0, 100000 );
    samplespin_->setPrefix( QStringLiteral("采样点 ") );
    viewctl->addWidget( new QLabel(QStringLiteral("显示源")) );
    viewctl->addWidget( srccombo_ );
    viewctl->addWidget( new QLabel(QStringLiteral("色标")) );
    viewctl->addWidget( palettecombo_ );
    viewctl->addWidget( rangecombo_ );
    viewctl->addWidget( samplespin_ );
    QPushButton* resetbtn = new QPushButton( QStringLiteral("复位视角") );
    QPushButton* defbtn = new QPushButton( QStringLiteral("恢复默认显示") );
    viewctl->addStretch( 1 ); viewctl->addWidget( resetbtn );
    viewctl->addWidget( defbtn );
    cl->addLayout( viewctl );

    gscene_ = new QGraphicsScene( this );
    gview_ = new QGraphicsView( gscene_ );
    gview_->setRenderHint( QPainter::Antialiasing, false );
    gview_->setMinimumHeight( 260 );
    cl->addWidget( gview_, 2 );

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
    split->addWidget( right );

    split->setStretchFactor( 0, 1 );
    split->setStretchFactor( 1, 4 );
    split->setStretchFactor( 2, 1 );
    root->addWidget( split, 1 );

    QHBoxLayout* footer = new QHBoxLayout;
    footer->addWidget( new QLabel(QStringLiteral("项目：寺河项目")) );
    footer->addWidget( new QLabel(QStringLiteral("执行：C++ 原生 / MATLAB 引擎 可切换")) );
    footer->addStretch( 1 );
    footer->addWidget( new QLabel(QStringLiteral("数据体 · 沿层属性 · U-Net")) );
    root->addLayout( footer );

    // 默认流程：数据体导入 → 小波重构 → 沿层属性 → U-Net → 后验概率 → 混淆矩阵 → 结果展示
    addNode( QStringLiteral("source") );
    addNode( QStringLiteral("wavelet") );
    addNode( QStringLiteral("attributes") );
    addNode( QStringLiteral("unet") );
    addNode( QStringLiteral("posterior") );
    addNode( QStringLiteral("confusion") );
    addNode( QStringLiteral("output") );
    refreshFlowList();
}


void uiGeoDevKitWorkbenchDlg::connectSignals()
{
    if ( backendcombo_ )
	QObject::connect( backendcombo_,
	    QOverload<int>::of(&QComboBox::currentIndexChanged),
	    this, [this](int idx){ setBackend(idx); } );
    QObject::connect( modtab_, &QTabBar::currentChanged, this, [this](int idx){
	flowhint_->setText( idx==0
	    ? QStringLiteral("流程：数据体导入 → 小波分解重构 → 沿层属性 → U-Net → 后验概率 → 混淆矩阵 → 结果展示")
	    : QStringLiteral("数据体浏览：原始体 / 小波重构体共享切片位置；剖面 · 平面 · 三维") );
	setStatus( idx==0 ? QStringLiteral("DWT-U-Net 属性识别")
			  : QStringLiteral("数据体浏览") );
	renderView();
    } );
    QObject::connect( dataList_, &QListWidget::itemClicked, this,
		      [this](QListWidgetItem* it){
	const int r = dataList_->row( it );
	if ( r==0 ) loadSegyHint();
	else if ( r==1 ) pickVolume();
	else if ( r==2 ) loadDemo();
    } );
    QObject::connect( flowlist_, &QListWidget::itemClicked, this,
		      [this](QListWidgetItem* it){ selectNode( flowlist_->row(it) ); } );
    QObject::connect( viewtabs_, &QTabWidget::currentChanged, this,
		      [this](){ renderView(); } );
    QObject::connect( srccombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ renderView(); } );
    QObject::connect( palettecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ renderView(); } );
    QObject::connect( rangecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ renderView(); } );
    QObject::connect( samplespin_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](int v){ sampleidx_=v; renderView(); } );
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


void uiGeoDevKitWorkbenchDlg::loadVolume()
{
    SeisTrcReader rdr( curmid_, Seis::Vol );
    if ( !rdr.prepareWork() )
    {
	QMessageBox::warning( this, QStringLiteral("打开数据"),
	    QStringLiteral("无法打开选中的三维地震体。") );
	return;
    }
    const int want = gridw_*gridh_;
    orig_.assign( want, 0.f );
    SeisTrc trc;
    int cnt = 0;
    while ( cnt<want && rdr.get(trc) )
    {
	if ( !nsamp_ ) nsamp_ = trc.size();
	orig_[cnt] = ( sampleidx_>=0 && sampleidx_<trc.size() )
		   ? trc.get( sampleidx_, 0 ) : 0.f;
	cnt++;
    }
    if ( !cnt )
    {
	QMessageBox::warning( this, QStringLiteral("打开数据"),
	    QStringLiteral("选中体的道数为 0，无法读取。") );
	return;
    }
    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    proc_ = orig_; attr_ = prob_ = std::vector<float>( want, 0.f );
    truth_.clear(); hasprob_=false; hastruth_=false; truthisdemo_=false;
    samplespin_->setRange( 0, std::max(nsamp_-1,0) );
    samplespin_->setValue( sampleidx_ );
    srccombo_->setEnabled( true );
    srccombo_->setCurrentIndex( 0 );
    datasource_ = QStringLiteral("original");
    updateDataMeta();
    renderView();
    logMsg( QStringLiteral("已载入数据体 %1：%2 道 × %3 采样，振幅 %4 .. %5")
	    .arg(QString::fromUtf8(IOM().nameOf(curmid_)))
	    .arg(cnt).arg(nsamp_).arg(datamin_).arg(datamax_) );
    setStatus( QStringLiteral("数据体已载入") );
}


void uiGeoDevKitWorkbenchDlg::loadDemo()
{
    gridw_ = 240; gridh_ = 208;
    nsamp_ = 128; sampleidx_ = 100;
    const int want = gridw_*gridh_;
    orig_.resize( want );
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    const double f = std::sin(x*0.11)*std::cos(y*0.07)
			   + 0.35*std::sin((x+y)*0.23);
	    orig_[y*gridw_+x] = float( f*100. + (x*13+y*7)%17 );
	}
    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    proc_ = orig_; attr_ = prob_ = std::vector<float>(want,0.f);
    truth_.clear(); hasprob_=false; hastruth_=false; truthisdemo_=false;
    curmid_.setUdf();
    samplespin_->setRange( 0, nsamp_-1 );
    samplespin_->setValue( sampleidx_ );
    srccombo_->setEnabled( true );
    srccombo_->setCurrentIndex( 0 );
    updateDataMeta();
    renderView();
    logMsg( QStringLiteral("已生成合成体演示数据：%1×%2 网格，%3 采样。")
	    .arg(gridw_).arg(gridh_).arg(nsamp_) );
    setStatus( QStringLiteral("合成体已载入") );
}


void uiGeoDevKitWorkbenchDlg::loadRealSiheData()
{
    const QString segy = QStringLiteral(
	"E:/矿大项目/软件test/segy_SH_cyw9.10v2.segy" );
    const QString attrfn = QStringLiteral(
	"E:/矿大项目/软件test/属性9.19test/var.png" );
    const QString truthfn = QStringLiteral(
	"E:/矿大项目/软件test/标签9.12v2小区域实心/XL.png" );

    gridw_ = 240; gridh_ = 208;
    const int want = gridw_*gridh_;
    const int ns = 101;
    nsamp_ = ns; sampleidx_ = 50;
    orig_.assign( want, 0.f );
    proc_.assign( want, 0.f );
    attr_.assign( want, 0.f );
    prob_.assign( want, 0.f );
    realtraces_.assign( (size_t)want*ns, 0.f );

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
	attrfromfile_ = true;
	logMsg( QStringLiteral("真实沿层属性图已载入：%1×%2（var）。")
		.arg(gridw_).arg(gridh_) );
    }
    hastruth_ = readgrid( truthfn, truth_ );
    if ( hastruth_ )
	logMsg( QStringLiteral("真实断层标签已载入：%1 个点。")
		.arg((int)truth_.size()) );

    datamin_ = *std::min_element( orig_.begin(), orig_.end() );
    datamax_ = *std::max_element( orig_.begin(), orig_.end() );
    hasprob_ = false;
    curmid_.setUdf();
    datasource_ = QStringLiteral("original");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 0 );
    if ( samplespin_ )
    { samplespin_->setRange( 0, ns-1 ); samplespin_->setValue( sampleidx_ ); }
    updateDataMeta();
    renderView();
    setStatus( QStringLiteral("寺河真实数据已载入") );
}


void uiGeoDevKitWorkbenchDlg::writeRealReport()
{
    QJsonObject root;
    root.insert( QStringLiteral("source"),
	QStringLiteral("OpendTect uiGeoDevKit · 寺河真实数据完整流程") );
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
    if ( !datameta_ ) return;
    if ( orig_.empty() )
	datameta_->setText( QStringLiteral("尚未载入数据体\n可用体：%1 个")
			    .arg(vols_.size()) );
    else
	datameta_->setText( QStringLiteral("网格：%1 × %2\n采样点：%3 / %4\n"
					   "振幅：%5 .. %6")
	    .arg(gridw_).arg(gridh_).arg(sampleidx_).arg(nsamp_)
	    .arg(datamin_,0,'g',3).arg(datamax_,0,'g',3) );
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
	    int r=0,g=0,b=0;
	    if ( palette==QStringLiteral("灰度") )
		r=g=b=(int)(t*255);
	    else if ( palette==QStringLiteral("断层概率") )
	    {
		r = (int)(255*t); g = (int)(255*(1-t)); b = 80;
	    }
	    else // 红白蓝（地震常用）
	    {
		if ( t>=0.5f )
		{
		    const float u = (t-0.5f)*2.f;
		    r=255; g=(int)(255*(1-u)); b=(int)(255*(1-u));
		}
		else
		{
		    const float u = t*2.f;
		    r=(int)(255*u); g=(int)(255*u); b=255;
		}
	    }
	    img.setPixel( x, y, qRgb(r,g,b) );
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
    const bool clip = rangecombo_ && rangecombo_->currentIndex()==0;
    return gridImage( *g, gridw_, gridh_, mn, mx,
		      palettecombo_ ? palettecombo_->currentText()
				    : QStringLiteral("红白蓝"), clip );
}


void uiGeoDevKitWorkbenchDlg::renderView()
{
    if ( !gscene_ ) return;
    gscene_->clear();
    if ( orig_.empty() )
    {
	gscene_->addSimpleText( QStringLiteral("请先打开数据体或载入合成体演示") );
	return;
    }
    const int tab = viewtabs_ ? viewtabs_->currentIndex() : 0;
    if ( tab==0 ) renderSectionInline();
    else if ( tab==1 ) renderPlan();
    else if ( tab==2 ) renderPseudo3D();
    else if ( tab==3 ) renderGrid();
    else
    {
	gscene_->addSimpleText( QStringLiteral(
	    "U-Net 训练与预测：请在流程中添加「U-Net 模型」节点，\n"
	    "并在右侧设置训练参数 / 阈值；也可切换到「评价」查看结果。") );
    }
    gview_->fitInView( gscene_->sceneRect(), Qt::KeepAspectRatio );
}


void uiGeoDevKitWorkbenchDlg::renderPlan()
{
    const QImage img = currentImage();
    if ( img.isNull() ) return;
    const QPixmap pm = QPixmap::fromImage(
	img.scaledToHeight( 420, Qt::FastTransformation ) );
    gscene_->addPixmap( pm )->setPos( 0, 0 );
    gscene_->addSimpleText( QStringLiteral("平面视图 · Inline × Crossline") )
	   ->setPos( 0, -24 );
}


void uiGeoDevKitWorkbenchDlg::renderSectionInline()
{
    const std::vector<float>* g = &orig_;
    if ( datasource_==QStringLiteral("processed") && !proc_.empty() ) g=&proc_;
    if ( (*g).empty() ) return;
    const int y = gridh_/2;
    const qreal w = 900., h = 320.;
    gscene_->addLine( QLineF(0,h,w,h), QPen(Qt::gray) );
    gscene_->addLine( QLineF(0,0,0,h), QPen(Qt::gray) );
    QPen pen( QColor("#2f62bb") ); pen.setWidthF(1.2);
    qreal prevx=0, prevy=h/2;
    float mn=*std::min_element(g->begin(),g->end());
    float mx=*std::max_element(g->begin(),g->end());
    const float span = (mx-mn)>1e-6f ? mx-mn : 1.f;
    for ( int x=0; x<gridw_; x++ )
    {
	const float v = (*g)[y*gridw_+x];
	const qreal px = (qreal)x/(gridw_-1)*w;
	const qreal py = h - (v-mn)/span*h;
	if ( x ) gscene_->addLine( QLineF(prevx,prevy,px,py), pen );
	prevx=px; prevy=py;
    }
    gscene_->addSimpleText( QStringLiteral("Inline 剖面 · Crossline → 振幅") )
	   ->setPos( 0, -24 );
}


void uiGeoDevKitWorkbenchDlg::renderSectionXline()
{
    const std::vector<float>* g = &orig_;
    if ( datasource_==QStringLiteral("processed") && !proc_.empty() ) g=&proc_;
    if ( (*g).empty() ) return;
    const int x = gridw_/2;
    const qreal w = 900., h = 320.;
    gscene_->addLine( QLineF(0,h,w,h), QPen(Qt::gray) );
    QPen pen( QColor("#c0392b") ); pen.setWidthF(1.2);
    qreal prevx=0, prevy=h/2;
    float mn=*std::min_element(g->begin(),g->end());
    float mx=*std::max_element(g->begin(),g->end());
    const float span = (mx-mn)>1e-6f ? mx-mn : 1.f;
    for ( int y=0; y<gridh_; y++ )
    {
	const float v = (*g)[y*gridw_+x];
	const qreal px = (qreal)y/(gridh_-1)*w;
	const qreal py = h - (v-mn)/span*h;
	if ( y ) gscene_->addLine( QLineF(prevx,prevy,px,py), pen );
	prevx=px; prevy=py;
    }
    gscene_->addSimpleText( QStringLiteral("Crossline 剖面 · Inline → 振幅") )
	   ->setPos( 0, -24 );
}


void uiGeoDevKitWorkbenchDlg::renderPseudo3D()
{
    const QImage img = currentImage();
    if ( img.isNull() ) return;
    const QPixmap pm = QPixmap::fromImage( img.scaled( 640, 340,
					Qt::IgnoreAspectRatio ) );
    const int strips = 12;
    for ( int i=0; i<strips; i++ )
    {
	qreal dx = (strips-1-i)*22., dy = i*13.;
	QGraphicsPixmapItem* item = gscene_->addPixmap( pm );
	item->setPos( dx, dy );
	item->setOpacity( 0.55 + 0.4*(qreal)i/strips );
    }
    gscene_->addSimpleText( QStringLiteral("三维透视（伪 3D 层叠显示）· 切至平面可查看完整网格") )
	   ->setPos( 0, -24 );
}


void uiGeoDevKitWorkbenchDlg::renderGrid()
{
    const QImage img = currentImage();
    if ( img.isNull() ) return;
    const QPixmap pm = QPixmap::fromImage(
	img.scaledToHeight( 420, Qt::FastTransformation ) );
    gscene_->addPixmap( pm );
    gscene_->addSimpleText( QStringLiteral("属性 / 后验概率 / 标签视图") )
	   ->setPos( 0, -24 );
}


void uiGeoDevKitWorkbenchDlg::resetView()
{
    if ( gview_ && gscene_ )
	gview_->fitInView( gscene_->sceneRect(), Qt::KeepAspectRatio );
}


void uiGeoDevKitWorkbenchDlg::logMsg( const QString& msg )
{
    if ( !logfld_ ) return;
    logfld_->appendPlainText( msg );
}


void uiGeoDevKitWorkbenchDlg::setStatus( const QString& msg )
{
    if ( statuslbl_ ) statuslbl_->setText( msg );
}
