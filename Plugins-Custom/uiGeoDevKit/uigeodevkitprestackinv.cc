/*+
 GeoDevKit 叠前 AVO 同时反演向导 —— 实现（Qt 原生对话框 + GeoDevPrestack 引擎）
 见 uigeodevkitprestackinv.h。
-*/

#include "uigeodevkitprestackinv.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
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
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

static uiGeoDevKitPrestackDlg* theprestackdlg = nullptr;

static QRgb psvRainbow( double t )
{
    t = t<0.0 ? 0.0 : ( t>1.0 ? 1.0 : t );
    double r=0., g=0., b=0.;
    if ( t<0.25 )       { r=0.;          g=t/0.25;      b=1.; }
    else if ( t<0.5 )   { r=0.;          g=1.;          b=1.-(t-0.25)/0.25; }
    else if ( t<0.75 )  { r=(t-0.5)/0.25;g=1.;          b=0.; }
    else                { r=1.;          g=1.-(t-0.75)/0.25; b=0.; }
    return qRgb( (int)(r*255.0), (int)(g*255.0), (int)(b*255.0) );
}

uiGeoDevKitPrestackDlg::uiGeoDevKitPrestackDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("GeoDevKit · 叠前 AVO 同时反演（Zp / Zs / ρ）") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    resize( 1400, 920 );
    buildUI();
    refreshLists();
}


uiGeoDevKitPrestackDlg::~uiGeoDevKitPrestackDlg()
{
}


void uiGeoDevKitPrestackDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* brand = new QLabel( QStringLiteral("∂") );
    brand->setStyleSheet( QStringLiteral(
        "font-size:22px;color:#0b7a5a;background:#e2f5ee;border-radius:9px;padding:3px 11px;" ) );
    QLabel* title = new QLabel( QStringLiteral("叠前 AVO 同时反演 · RockTrace 风格") );
    title->setStyleSheet( QStringLiteral("font-size:18px;font-weight:600;color:#1f2d3d;") );
    hdr->addWidget( brand ); hdr->addWidget( title ); hdr->addStretch( 1 );
    QLabel* sub = new QLabel( QStringLiteral("Aki-Richards 三项近似 · 多角联合最小二乘 · Zp/Zs/ρ/VpVs 四体") );
    sub->setStyleSheet( QStringLiteral("color:#5a6d84;font-size:12px;") );
    hdr->addWidget( sub );
    root->addLayout( hdr );

    QHBoxLayout* body = new QHBoxLayout;

    //-------------------- left: parameters -------------------------------
    QWidget* leftw = new QWidget;
    QVBoxLayout* left = new QVBoxLayout( leftw );
    QScrollArea* scroll = new QScrollArea;
    scroll->setWidgetResizable( true );
    scroll->setWidget( leftw );
    scroll->setMinimumWidth( 530 );
    scroll->setStyleSheet( QStringLiteral("QScrollArea{border:1px solid #dbe6f2;border-radius:6px;background:#fbfdff;}") );

    // ① angle volumes
    QGroupBox* g1 = new QGroupBox( QStringLiteral("① 角度叠加体（勾选 ≥2 个，指定角度与权重）") );
    QVBoxLayout* l1 = new QVBoxLayout( g1 );
    angleTable_ = new QTableWidget( 0, 4 );
    angleTable_->setHorizontalHeaderLabels( QStringList()
        << QStringLiteral("选") << QStringLiteral("地震体") << QStringLiteral("角度(°)") << QStringLiteral("权重") );
    angleTable_->horizontalHeader()->setSectionResizeMode( 1, QHeaderView::Stretch );
    angleTable_->horizontalHeader()->setSectionResizeMode( 0, QHeaderView::ResizeToContents );
    angleTable_->horizontalHeader()->setSectionResizeMode( 2, QHeaderView::ResizeToContents );
    angleTable_->horizontalHeader()->setSectionResizeMode( 3, QHeaderView::ResizeToContents );
    angleTable_->setSelectionBehavior( QAbstractItemView::SelectRows );
    angleTable_->setEditTriggers( QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked );
    angleTable_->setMaximumHeight( 190 );
    l1->addWidget( angleTable_ );
    QHBoxLayout* anglebtns = new QHBoxLayout;
    addAngleBtn_ = new QPushButton( QStringLiteral("刷新工区体列表") );
    delAngleBtn_ = new QPushButton( QStringLiteral("移除选中行") );
    anglebtns->addWidget( addAngleBtn_ ); anglebtns->addWidget( delAngleBtn_ ); anglebtns->addStretch( 1 );
    l1->addLayout( anglebtns );
    gridLbl_ = new QLabel( QStringLiteral("网格：尚未选择角度体") );
    gridLbl_->setStyleSheet( QStringLiteral("color:#6b7c8f;font-size:11px;") );
    gridLbl_->setWordWrap( true );
    l1->addWidget( gridLbl_ );
    left->addWidget( g1 );

    // ② wavelet
    QGroupBox* g2 = new QGroupBox( QStringLiteral("② 子波（内置 35Hz 反相 = Jason Alba 独立验证结果）") );
    QFormLayout* l2 = new QFormLayout( g2 );
    waveModeCombo_ = new QComboBox;
    waveModeCombo_->addItems( QStringList()
        << QStringLiteral("内置 Ricker（推荐 35Hz 反相）")
        << QStringLiteral("加载 ODT 子波文件 (.wvlt)") );
    l2->addRow( QStringLiteral("子波来源"), waveModeCombo_ );
    waveFreqFld_ = new QDoubleSpinBox;
    waveFreqFld_->setRange( 5.0, 120.0 ); waveFreqFld_->setSingleStep( 5.0 );
    // P2 标定：Alba 正向标定 near/far 均 30Hz 反相最优（forward_check_fast.json）
    waveFreqFld_->setValue( 30.0 ); waveFreqFld_->setSuffix( QStringLiteral(" Hz") );
    l2->addRow( QStringLiteral("内置主频"), waveFreqFld_ );
    wavePolarityCombo_ = new QComboBox;
    wavePolarityCombo_->addItems( QStringList()
        << QStringLiteral("反相 (-1) ← 已验证")
        << QStringLiteral("正相 (+1)") );
    wavePolarityCombo_->setCurrentIndex( 0 );
    l2->addRow( QStringLiteral("极性"), wavePolarityCombo_ );
    QHBoxLayout* wrow = new QHBoxLayout;
    waveFileFld_ = new QLineEdit;
    waveBrowseBtn_ = new QPushButton( QStringLiteral("浏览…") );
    wrow->addWidget( waveFileFld_, 1 ); wrow->addWidget( waveBrowseBtn_ );
    l2->addRow( QStringLiteral("子波文件"), wrow );
    perAngleWaveChk_ = new QCheckBox( QStringLiteral("每角单独子波（文件名含 near/far 自动匹配）") );
    l2->addRow( QStringLiteral(""), perAngleWaveChk_ );
    left->addWidget( g2 );

    // ③ low-frequency model
    QGroupBox* g3 = new QGroupBox( QStringLiteral("③ 低频模型（井控 IDW / 常量背景）") );
    QFormLayout* l3 = new QFormLayout( g3 );
    wellCombo_ = new QComboBox;
    l3->addRow( QStringLiteral("井（低频）"), wellCombo_ );
    smoothFld_ = new QDoubleSpinBox;
    smoothFld_->setRange( 0.0, 1000.0 ); smoothFld_->setSingleStep( 20.0 );
    smoothFld_->setValue( 120.0 ); smoothFld_->setSuffix( QStringLiteral(" ms") );
    l3->addRow( QStringLiteral("低频平滑"), smoothFld_ );
    idwFld_ = new QDoubleSpinBox;
    idwFld_->setRange( 0.5, 6.0 ); idwFld_->setSingleStep( 0.5 );
    idwFld_->setValue( 2.0 );
    l3->addRow( QStringLiteral("IDW 幂"), idwFld_ );
    left->addWidget( g3 );

    // ④ inversion params
    QGroupBox* g4 = new QGroupBox( QStringLiteral("④ 反演参数（Aki-Richards + CG）") );
    QFormLayout* l4 = new QFormLayout( g4 );
    lambdaFld_ = new QDoubleSpinBox;
    lambdaFld_->setRange( 0.0, 100.0 ); lambdaFld_->setSingleStep( 0.1 );
    // P2' 全量稳健值 0.12（子集可用 0.05，但全量含远端噪声道需更强约束）
    lambdaFld_->setDecimals( 3 ); lambdaFld_->setValue( 0.12 );
    l4->addRow( QStringLiteral("正则 λ"), lambdaFld_ );
    iterFld_ = new QSpinBox;
    iterFld_->setRange( 20, 1000 ); iterFld_->setValue( 150 );
    l4->addRow( QStringLiteral("CG 迭代"), iterFld_ );
    invRhoChk_ = new QCheckBox( QStringLiteral("反演密度 ρ（关闭=固定 ρ，更稳定）") );
    invRhoChk_->setChecked( false );
    l4->addRow( QStringLiteral(""), invRhoChk_ );
    rhoFacFld_ = new QDoubleSpinBox;
    rhoFacFld_->setRange( 1.0, 20.0 ); rhoFacFld_->setValue( 3.0 );
    l4->addRow( QStringLiteral("ρ 正则倍数"), rhoFacFld_ );
    rhoLpFld_ = new QDoubleSpinBox;
    rhoLpFld_->setRange( 0.0, 20.0 ); rhoLpFld_->setValue( 3.0 );
    rhoLpFld_->setSuffix( QStringLiteral(" Hz") );
    l4->addRow( QStringLiteral("ρ 低通"), rhoLpFld_ );
    outLpFld_ = new QDoubleSpinBox;
    outLpFld_->setRange( 0.0, 100.0 ); outLpFld_->setValue( 0.0 );
    outLpFld_->setSuffix( QStringLiteral(" Hz") );
    l4->addRow( QStringLiteral("输出低通"), outLpFld_ );
    prefixFld_ = new QLineEdit( QStringLiteral("GeoDevAVO") );
    l4->addRow( QStringLiteral("输出体前缀"), prefixFld_ );
    gridRangeFld_ = new QLineEdit;
    gridRangeFld_->setPlaceholderText( QStringLiteral("留空=全网格；演示填 inl0:inl1:step,crl0:crl1:step 如 100:140:2,300:340:2") );
    l4->addRow( QStringLiteral("网格范围(可选)"), gridRangeFld_ );
    left->addWidget( g4 );

    // ⑤ P1 层位对齐后处理（Alba 实测 +0.0217，默认关闭）
    QGroupBox* g5 = new QGroupBox( QStringLiteral("⑤ 层位对齐后处理（P1 · 可选，默认关闭）") );
    QFormLayout* l5 = new QFormLayout( g5 );
    horizonChk_ = new QCheckBox( QStringLiteral("启用层位引导的扰动对齐（需层位文件）") );
    horizonChk_->setChecked( false );
    l5->addRow( QStringLiteral(""), horizonChk_ );
    QHBoxLayout* hrow = new QHBoxLayout;
    horizonFileFld_ = new QLineEdit;
    horizonFileFld_->setPlaceholderText( QStringLiteral("层位文件: inl crl top_sec bot_sec 或 top_sec bot_sec") );
    horizonBrowseBtn_ = new QPushButton( QStringLiteral("浏览…") );
    hrow->addWidget( horizonFileFld_, 1 ); hrow->addWidget( horizonBrowseBtn_ );
    l5->addRow( QStringLiteral("层位文件"), hrow );
    horizonAlphaFld_ = new QDoubleSpinBox;
    horizonAlphaFld_->setRange( 0.0, 1.0 ); horizonAlphaFld_->setSingleStep( 0.1 );
    horizonAlphaFld_->setDecimals( 2 ); horizonAlphaFld_->setValue( 0.5 );
    l5->addRow( QStringLiteral("混合 α"), horizonAlphaFld_ );
    QLabel* hint = new QLabel( QStringLiteral("提示：Alba 实测 α=0.5 最优；打乱层位对照证明提升来自构造信息。") );
    hint->setWordWrap( true );
    hint->setStyleSheet( QStringLiteral("color:#6b7c8f;font-size:11px;") );
    l5->addRow( QStringLiteral(""), hint );
    left->addWidget( g5 );

    // ⑥ P2 道序空间正则（默认开启，Alba 实测 corr_hp +0.11）
    QGroupBox* g6 = new QGroupBox( QStringLiteral("⑥ 空间正则（P2 · 默认开启，压高频尖峰）") );
    QFormLayout* l6 = new QFormLayout( g6 );
    spatialChk_ = new QCheckBox( QStringLiteral("启用道序空间正则（邻接平滑扰动）") );
    spatialChk_->setChecked( true );
    l6->addRow( QStringLiteral(""), spatialChk_ );
    spatialAlphaFld_ = new QDoubleSpinBox;
    spatialAlphaFld_->setRange( 0.0, 1.0 ); spatialAlphaFld_->setSingleStep( 0.1 );
    spatialAlphaFld_->setDecimals( 2 ); spatialAlphaFld_->setValue( 0.5 );
    l6->addRow( QStringLiteral("混合 α"), spatialAlphaFld_ );
    spatialWinFld_ = new QSpinBox;
    spatialWinFld_->setRange( 1, 51 ); spatialWinFld_->setSingleStep( 2 );
    spatialWinFld_->setValue( 5 );
    l6->addRow( QStringLiteral("道序窗口"), spatialWinFld_ );
    maxdevFld_ = new QDoubleSpinBox;
    maxdevFld_->setRange( 0.1, 6.0 ); maxdevFld_->setSingleStep( 0.1 );
    maxdevFld_->setDecimals( 2 ); maxdevFld_->setValue( 0.4 );
    l6->addRow( QStringLiteral("扰动上限 ln"), maxdevFld_ );
    QLabel* hint6 = new QLabel( QStringLiteral(
        "提示：P4-A 扰动上限 ln0.4 最优（Alba 全量 std 36x->8.4x，形态相关基本无损）；过大发散、过小压细节。 env OD_GEODEVKIT_SPATIAL_ALPHA/_WIN、OD_GEODEVKIT_PRESTACK_MAXDEV 可覆盖。") );
    hint6->setWordWrap( true );
    hint6->setStyleSheet( QStringLiteral("color:#6b7c8f;font-size:11px;") );
    l6->addRow( QStringLiteral(""), hint6 );
    left->addWidget( g6 );

    left->addStretch( 1 );

    body->addWidget( scroll, 3 );

    //-------------------- right: results ---------------------------------
    QWidget* rightw = new QWidget;
    QVBoxLayout* right = new QVBoxLayout( rightw );

    figCombo_ = new QComboBox;
    figCombo_->addItems( QStringList()
        << QStringLiteral("Zp 波阻抗") << QStringLiteral("Zs 横波阻抗")
        << QStringLiteral("ρ 密度") << QStringLiteral("Vp/Vs 比值")
        << QStringLiteral("近角残差") << QStringLiteral("远角残差") );
    right->addWidget( figCombo_ );

    view_ = new QGraphicsView;
    scene_ = new QGraphicsScene( view_ );
    view_->setScene( scene_ );
    view_->setMinimumHeight( 360 );
    view_->setStyleSheet( QStringLiteral("background:#0e1620;border:1px solid #dbe6f2;border-radius:6px;") );
    pixitem_ = new QGraphicsPixmapItem;
    scene_->addItem( pixitem_ );
    right->addWidget( view_, 1 );

    summaryLbl_ = new QLabel( QStringLiteral("运行后在左侧设置参数，点击「运行叠前同时反演」。") );
    summaryLbl_->setWordWrap( true );
    summaryLbl_->setStyleSheet( QStringLiteral(
        "background:#f2f7fd;border:1px solid #d7e3f5;border-radius:6px;padding:8px;color:#243b53;font-size:12px;" ) );
    right->addWidget( summaryLbl_ );

    logFld_ = new QPlainTextEdit;
    logFld_->setReadOnly( true );
    logFld_->setMaximumHeight( 190 );
    logFld_->setStyleSheet( QStringLiteral("font-family:Consolas,monospace;font-size:11px;") );
    right->addWidget( logFld_ );

    prog_ = new QProgressBar;
    prog_->setRange( 0, 100 );
    right->addWidget( prog_ );

    QHBoxLayout* rbtns = new QHBoxLayout;
    runBtn_ = new QPushButton( QStringLiteral("▶ 运行叠前同时反演") );
    runBtn_->setStyleSheet( QStringLiteral(
        "background:#0b7a5a;color:white;border-color:#0b7a5a;font-weight:600;padding:9px;" ) );
    writeBtn_ = new QPushButton( QStringLiteral("写回工区四体") );
    writeBtn_->setEnabled( false );
    QPushButton* closeBtn = new QPushButton( QStringLiteral("关闭") );
    rbtns->addWidget( runBtn_ ); rbtns->addWidget( writeBtn_ );
    rbtns->addStretch( 1 ); rbtns->addWidget( closeBtn );
    right->addLayout( rbtns );

    body->addWidget( rightw, 4 );
    root->addLayout( body, 1 );

    //---- signals --------------------------------------------------------
    QObject::connect( addAngleBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::refreshLists );
    QObject::connect( delAngleBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::removeSelectedAngleRow );
    QObject::connect( waveModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                      this, &uiGeoDevKitPrestackDlg::waveModeChanged );
    QObject::connect( waveBrowseBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::pickWaveletFile );
    QObject::connect( horizonBrowseBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::pickHorizonFile );
    QObject::connect( horizonChk_, &QCheckBox::toggled, this, &uiGeoDevKitPrestackDlg::horizonToggled );
    QObject::connect( runBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::runInversion );
    QObject::connect( writeBtn_, &QPushButton::clicked, this, &uiGeoDevKitPrestackDlg::writeToSurvey );
    QObject::connect( figCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
                      this, &uiGeoDevKitPrestackDlg::showFigure );
    QObject::connect( closeBtn, &QPushButton::clicked, this, &QDialog::close );
    waveModeChanged();
    horizonToggled();
}


void uiGeoDevKitPrestackDlg::logMsg( const QString& msg )
{
    logFld_->appendPlainText( msg );
    QApplication::processEvents();
}


void uiGeoDevKitPrestackDlg::waveModeChanged()
{
    const bool isfile = waveModeCombo_->currentIndex()==1;
    waveFreqFld_->setEnabled( !isfile );
    wavePolarityCombo_->setEnabled( !isfile );
    waveFileFld_->setEnabled( isfile );
    waveBrowseBtn_->setEnabled( isfile );
}


void uiGeoDevKitPrestackDlg::pickWaveletFile()
{
    const QString fn = QFileDialog::getOpenFileName( this,
        QStringLiteral("选择 ODT 子波文件"), QString(),
        QStringLiteral("子波文件 (*.wvlt *.txt);;所有文件 (*)") );
    if ( !fn.isEmpty() ) waveFileFld_->setText( fn );
}


void uiGeoDevKitPrestackDlg::pickHorizonFile()
{
    const QString fn = QFileDialog::getOpenFileName( this,
        QStringLiteral("选择层位文件"), QString(),
        QStringLiteral("层位文件 (*.txt *.dat *.hor);;所有文件 (*)") );
    if ( !fn.isEmpty() ) horizonFileFld_->setText( fn );
}


void uiGeoDevKitPrestackDlg::horizonToggled()
{
    const bool on = horizonChk_->isChecked();
    horizonFileFld_->setEnabled( on );
    horizonBrowseBtn_->setEnabled( on );
    horizonAlphaFld_->setEnabled( on );
}


void uiGeoDevKitPrestackDlg::refreshLists()
{
    wellCombo_->blockSignals( true );
    wellCombo_->clear();
    QStringList wells;
    GeoDevInv::listWellNames( wells );
    wellCombo_->addItems( wells );
    wellCombo_->blockSignals( false );

    seislist_.clear();
    GeoDevInv::listSeismicVolumes( seislist_ );

    const int prevrows = angleTable_->rowCount();
    angleTable_->setRowCount( 0 );

    // SEG-Y 直读模式：角度体行来自文件路径（Alba 真数据 UI 现场跑）
    const QByteArray segyenv = qgetenv("OD_GEODEVKIT_SEGY_MODE");
    if ( !segyenv.isEmpty() && segyenv.toInt()!=0 )
    {
        const QString files = QString::fromLocal8Bit(
            qgetenv("OD_GEODEVKIT_SEGY_FILES").constData() );
        const QStringList fl = files.split(',', Qt::SkipEmptyParts);
        const double defang[2] = { 8.5, 30.0 };
        for ( int i=0; i<fl.size(); i++ )
        {
            QString nm = QFileInfo(fl[i].trimmed()).fileName();
            addAngleRow( nm, fl[i].trimmed(),
                         i<2 ? defang[i] : 15.0, 1.0 );
        }
        if ( fl.size()>=2 )
            for ( int r=0; r<fl.size() && r<2; r++ )
                angleTable_->item(r,0)->setCheckState( Qt::Checked );
        gridLbl_->setText( QStringLiteral("SEG-Y 直读模式：%1 个角度道集文件").arg(fl.size()) );
        return;
    }

    // 默认角度猜测：含 near/angle1/far 名字的体分配 8°/30°，其余 15°/25°
    int added = 0;
    for ( const auto& p : seislist_ )
    {
        const QString& nm = p.first;
        double ang = 15.0;
        if ( nm.contains(QStringLiteral("near"), Qt::CaseInsensitive) ||
             nm.contains(QStringLiteral("angle1"), Qt::CaseInsensitive) ||
             nm.contains(QStringLiteral("0-"), Qt::CaseInsensitive) )
            ang = 8.0;
        else if ( nm.contains(QStringLiteral("far"), Qt::CaseInsensitive) ||
                  nm.contains(QStringLiteral("angle2"), Qt::CaseInsensitive) )
            ang = 30.0;
        addAngleRow( p.first, p.second, ang, 1.0 );
        added++;
    }
    // 环境变量过滤：OD_GEODEVKIT_PRESTACK_VOLUMES="near,far"（按名字包含匹配，需 ≥2）
    const QString envvols = QString::fromLocal8Bit( qgetenv("OD_GEODEVKIT_PRESTACK_VOLUMES") );
    if ( !envvols.isEmpty() )
    {
        const QStringList pats = envvols.split( ',', Qt::SkipEmptyParts );
        for ( int r=0; r<angleTable_->rowCount(); r++ )
        {
            bool keep = false;
            QTableWidgetItem* ni = angleTable_->item( r, 1 );
            const QString label = ni ? ni->text() : QString();
            for ( const QString& pat : pats )
                if ( label.contains(pat.trimmed(), Qt::CaseInsensitive) ) keep = true;
            angleTable_->item(r,0)->setCheckState( keep ? Qt::Checked : Qt::Unchecked );
        }
    }
    else
    {
        // 默认勾选前两个（常见 near/far 排列）
        for ( int r=0; r<angleTable_->rowCount() && r<2; r++ )
            angleTable_->item(r,0)->setCheckState( Qt::Checked );
    }
    gridLbl_->setText( QStringLiteral("工区共 %1 个体，默认勾选前 2 个；请按实际角度修改。")
                        .arg(added) );
    if ( prevrows!=added )
        logMsg( QStringLiteral("已刷新体列表：%1 个，井 %2 口").arg(added).arg(wells.size()) );
}


void uiGeoDevKitPrestackDlg::addAngleRow( const QString& name, const QString& key, double angle, double weight )
{
    const int r = angleTable_->rowCount();
    angleTable_->insertRow( r );
    QTableWidgetItem* chk = new QTableWidgetItem;
    chk->setFlags( Qt::ItemIsEnabled | Qt::ItemIsUserCheckable );
    chk->setCheckState( Qt::Unchecked );
    angleTable_->setItem( r, 0, chk );

    // 显示友好名称（name），MultiID key 存入 UserRole
    QString label = name.isEmpty() ? key : name;
    const int slash = label.lastIndexOf('/');
    if ( slash>=0 ) label = label.mid( slash+1 );
    QTableWidgetItem* nameIt = new QTableWidgetItem( label );
    nameIt->setData( Qt::UserRole, key );
    nameIt->setFlags( nameIt->flags() & ~Qt::ItemIsEditable );
    angleTable_->setItem( r, 1, nameIt );

    QTableWidgetItem* angIt = new QTableWidgetItem( QString::number(angle,'f',1) );
    angleTable_->setItem( r, 2, angIt );
    QTableWidgetItem* wIt = new QTableWidgetItem( QString::number(weight,'f',2) );
    angleTable_->setItem( r, 3, wIt );
}


void uiGeoDevKitPrestackDlg::removeSelectedAngleRow()
{
    const int r = angleTable_->currentRow();
    if ( r>=0 ) angleTable_->removeRow( r );
}


void uiGeoDevKitPrestackDlg::collectParams( GeoDevPrestack::PrestackParams& prm, QString& err )
{
    prm = GeoDevPrestack::PrestackParams();
    for ( int r=0; r<angleTable_->rowCount(); r++ )
    {
        QTableWidgetItem* c = angleTable_->item( r, 0 );
        if ( !c || c->checkState()!=Qt::Checked ) continue;
        GeoDevPrestack::AngleVolume av;
        QTableWidgetItem* ni = angleTable_->item( r, 1 );
        av.key = ni ? ni->data(Qt::UserRole).toString() : QString();
        QTableWidgetItem* ai = angleTable_->item( r, 2 );
        av.angle_deg = ai ? ai->text().toDouble() : 15.0;
        QTableWidgetItem* wi = angleTable_->item( r, 3 );
        av.weight = wi ? wi->text().toDouble() : 1.0;
        if ( av.weight<=0.0 ) av.weight = 1.0;
        prm.angles.push_back( av );
    }
    if ( prm.angles.size()<2 )
    {
        err = QStringLiteral("请至少勾选 2 个角度体");
        return;
    }
    // 无人值守演示：按角度列表覆盖（如 "8,30"），确保两个角真正不同，AVO 方程非奇异
    const QByteArray aenv = qgetenv("OD_GEODEVKIT_PRESTACK_ANGLES");
    if ( !aenv.isEmpty() )
    {
        const QStringList angs = QString::fromLocal8Bit(aenv.constData()).split(',', Qt::SkipEmptyParts);
        for ( int i=0; i<(int)prm.angles.size() && i<angs.size(); i++ )
        {
            bool ok=false; const double v=angs[i].trimmed().toDouble(&ok);
            if ( ok ) prm.angles[i].angle_deg = v;
        }
    }
    // P2：每角独立内置子波频率（无人值守扫描），first angle=near, second=far。
    const QByteArray wfenv = qgetenv("OD_GEODEVKIT_WAVELET_FREQ_NEAR");
    const QByteArray wfenv2 = qgetenv("OD_GEODEVKIT_WAVELET_FREQ_FAR");
    if ( !wfenv.isEmpty() && prm.angles.size()>=1 )
    {
        bool ok=false; const double v=wfenv.toDouble(&ok);
        if ( ok && v>0.0 ) prm.angles[0].wavelet_freq_hz=v;
    }
    if ( !wfenv2.isEmpty() && prm.angles.size()>=2 )
    {
        bool ok=false; const double v=wfenv2.toDouble(&ok);
        if ( ok && v>0.0 ) prm.angles[1].wavelet_freq_hz=v;
    }
    if ( waveModeCombo_->currentIndex()==0 )
    {
        prm.wavelet_file.clear();
        prm.wavelet_freq_hz = waveFreqFld_->value();
        prm.wavelet_polarity = wavePolarityCombo_->currentIndex()==0 ? -1.0 : 1.0;
    }
    else
    {
        prm.wavelet_file = waveFileFld_->text().trimmed();
        if ( prm.wavelet_file.isEmpty() )
        {
            err = QStringLiteral("已选择文件子波但未指定 .wvlt 文件");
            return;
        }
    }
    if ( perAngleWaveChk_->isChecked() && !prm.wavelet_file.isEmpty() )
    {
        // 同目录 near/far 子波自动匹配（若存在）
        const QFileInfo fi( prm.wavelet_file );
        for ( auto& av : prm.angles )
        {
            const QString nm = av.key.toLower();
            QString suffix = nm.contains(QStringLiteral("far")) ? QStringLiteral("far")
                                                                : QStringLiteral("near");
            const QString cand = fi.absolutePath() + QLatin1Char('/')
                               + QStringLiteral("wavelet_") + suffix + QStringLiteral(".wvlt");
            if ( QFile::exists(cand) ) av.wavelet_file = cand;
        }
    }
    if ( wellCombo_->currentIndex()>=0 )
        prm.wells << wellCombo_->currentText();
    prm.use_well_lf = !prm.wells.isEmpty();
    prm.lf_smooth_ms = (float)smoothFld_->value();
    prm.idw_power = idwFld_->value();
    prm.lambda = lambdaFld_->value();
    // 无人值守演示：λ 可由环境变量覆盖（扫描找最优正则强度）
    const QByteArray lenv = qgetenv("OD_GEODEVKIT_PRESTACK_LAMBDA");
    if ( !lenv.isEmpty() )
    {
        bool ok=false; const double lv=lenv.toDouble(&ok);
        if ( ok && lv>0.0 ) prm.lambda=lv;
    }
    prm.cg_iters = iterFld_->value();
    // 无人值守演示：环境变量覆盖迭代数，小网格下秒级出结果
    const QByteArray itenv = qgetenv("OD_GEODEVKIT_PRESTACK_ITERS");
    if ( !itenv.isEmpty() )
    {
        bool ok = false;
        const int v = itenv.toInt(&ok);
        if ( ok && v>0 ) prm.cg_iters = v;
    }
    prm.rho_fixed = !invRhoChk_->isChecked();
    prm.lambda_rho_factor = rhoFacFld_->value();
    prm.rho_lp_hz = rhoLpFld_->value();
    prm.output_lp_hz = outLpFld_->value();
    prm.out_prefix = prefixFld_->text().trimmed();
    if ( prm.out_prefix.isEmpty() ) prm.out_prefix = QStringLiteral("GeoDevAVO");
    prm.write_volumes = false;

    // 网格范围：环境变量优先（无人值守演示），否则用输入框
    QString grng = QString::fromLocal8Bit( qgetenv("OD_GEODEVKIT_PRESTACK_GRID") );
    if ( grng.isEmpty() ) grng = gridRangeFld_->text().trimmed();
    if ( !grng.isEmpty() )
    {
        // 格式 inl0:inl1:step,crl0:crl1:step
        const QStringList parts = grng.split( ',', Qt::SkipEmptyParts );
        bool ok = parts.size()==2;
        if ( ok )
        {
            const QStringList a = parts[0].split(':', Qt::SkipEmptyParts);
            const QStringList c = parts[1].split(':', Qt::SkipEmptyParts);
            ok = a.size()==3 && c.size()==3;
            if ( ok )
            {
                prm.lim_inl0=a[0].toInt(); prm.lim_inl1=a[1].toInt(); prm.lim_inlstep=a[2].toInt();
                prm.lim_crl0=c[0].toInt(); prm.lim_crl1=c[1].toInt(); prm.lim_crlstep=c[2].toInt();
                prm.limit_grid = true;
            }
        }
        if ( !prm.limit_grid )
            err = QStringLiteral("网格范围格式应为 inl0:inl1:step,crl0:crl1:step");
    }

    // P1 层位对齐：环境变量优先（无人值守演示），否则用界面控件
    const QByteArray henv = qgetenv("OD_GEODEVKIT_HORIZON_ALIGN");
    const QByteArray fenv = qgetenv("OD_GEODEVKIT_HORIZON_FILE");
    const QByteArray haenv = qgetenv("OD_GEODEVKIT_HORIZON_ALPHA");
    prm.horizon_align = henv.isEmpty() ? horizonChk_->isChecked() : (henv.toInt()!=0);
    prm.horizon_file = fenv.isEmpty() ? horizonFileFld_->text().trimmed()
                                      : QString::fromLocal8Bit(fenv.constData());
    if ( !haenv.isEmpty() )
    {
        bool ok=false; const double av=haenv.toDouble(&ok);
        if ( ok ) prm.horizon_alpha=av;
    }
    else prm.horizon_alpha = horizonAlphaFld_->value();

    // P2 道序空间正则：优先级 env > UI 控件 > 结构体默认。
    // env（无人值守扫描）非空时覆盖；否则用界面复选框/输入控件。
    const QByteArray senv = qgetenv("OD_GEODEVKIT_SPATIAL_ALPHA");
    const QByteArray swenv = qgetenv("OD_GEODEVKIT_SPATIAL_WIN");
    if ( !senv.isEmpty() )
    {
        bool ok=false; const double sv=senv.toDouble(&ok);
        if ( ok && sv>=0.0 ) { prm.spatial_alpha=sv; prm.spatial_align=(sv>0.0); }
    }
    else
    {
        prm.spatial_align = spatialChk_->isChecked();
        prm.spatial_alpha = spatialAlphaFld_->value();
    }
    if ( !swenv.isEmpty() )
    {
        bool ok=false; const int wv=swenv.toInt(&ok);
        if ( ok && wv>0 ) prm.spatial_win=wv;
    }
    else prm.spatial_win = spatialWinFld_->value();

    // P4-A 扰动钳制上限：env > UI 控件 > 结构体默认(ln0.4)
    const QByteArray mdenv = qgetenv("OD_GEODEVKIT_PRESTACK_MAXDEV");
    if ( !mdenv.isEmpty() )
    {
        bool ok=false; const double mv=mdenv.toDouble(&ok);
        if ( ok && mv>0.0 ) prm.maxdev=mv;
    }
    else if ( maxdevFld_ ) prm.maxdev = maxdevFld_->value();

    // P2' 目标函数内耦合（块 Jacobi）：env 覆盖，优先于事后平滑。
    const QByteArray cenv = qgetenv("OD_GEODEVKIT_SPATIAL_COUPLED");
    if ( !cenv.isEmpty() ) prm.spatial_coupled = (cenv.toInt()!=0);
    const QByteArray cmuenv = qgetenv("OD_GEODEVKIT_SPATIAL_MU");
    if ( !cmuenv.isEmpty() )
    {
        bool ok=false; const double mv=cmuenv.toDouble(&ok);
        if ( ok && mv>0.0 ) prm.spatial_mu=mv;
    }
    const QByteArray citerenv = qgetenv("OD_GEODEVKIT_SPATIAL_ITER");
    if ( !citerenv.isEmpty() )
    {
        bool ok=false; const int iv=citerenv.toInt(&ok);
        if ( ok && iv>0 ) prm.spatial_coupled_iter=iv;
    }
}


void uiGeoDevKitPrestackDlg::runInversion()
{
    if ( busy_ ) return;
    GeoDevPrestack::PrestackParams prm;
    QString err;
    collectParams( prm, err );
    if ( !err.isEmpty() )
    {
        QMessageBox::warning( this, QStringLiteral("参数错误"), err );
        return;
    }
    GeoDevInv::Grid3D grid;
    if ( !GeoDevPrestack::getPrestackGrid(prm, grid, err) )
    {
        QMessageBox::warning( this, QStringLiteral("网格错误"), err );
        return;
    }
    gridLbl_->setText( QStringLiteral("网格：inline %1–%2 / xline %3–%4 · %5 样点 · dt=%6 ms")
        .arg(grid.inl0).arg(grid.inl1).arg(grid.crl0).arg(grid.crl1)
        .arg(grid.nz).arg(grid.dt*1000.0,0,'f',1) );

    busy_ = true;
    runBtn_->setEnabled( false ); writeBtn_->setEnabled( false );
    prog_->setValue( 0 );
    logFld_->clear();
    logMsg( QStringLiteral("开始叠前反演：%1 角，%2 道，λ=%3，CG=%4 ...")
        .arg(prm.angles.size()).arg(grid.ntr()).arg(prm.lambda).arg(prm.cg_iters) );
    QApplication::processEvents();

    GeoDevPrestack::PrestackResult res;
    QString report;
    const bool ok = GeoDevPrestack::runPrestackInversion( prm, grid, res, report,
        [this](int done, int total){
            prog_->setValue( total>0 ? (int)(100.0*done/total) : 0 );
            QApplication::processEvents();
        } );
    prog_->setValue( 100 );
    busy_ = false;
    runBtn_->setEnabled( true );

    lastReport_ = report;
    logMsg( report );
    if ( !ok )
    {
        summaryLbl_->setText( QStringLiteral("反演失败：%1").arg(report) );
        return;
    }
    res_ = res;
    writeBtn_->setEnabled( true );
    updatePreview();
    const int na = (int)prm.angles.size();
    // 有效样点均值（跳过空道/非有限值），避免中间道为空时显示 inf
    auto finiteMean = []( const std::vector<float>& v ) -> double {
        // 增量均值：边加边除，避免巨大有限值累加溢出成 inf
        double m=0.0; long n=0;
        for ( float x : v )
            if ( std::isfinite(x) && x>0.0 )
            { n++; m += ( (double)x - m )/(double)n; }
        return m;
    };
    const double mzp=finiteMean(res.zp), mzs=finiteMean(res.zs);
    const double mrho=finiteMean(res.rho), mvv=finiteMean(res.vpvs);
    summaryLbl_->setText( QStringLiteral(
        "完成：%1 道 / %2 角 · 残差下降 %3% · 耗时 %4 s\n"
        "量级 Zp=%5  Zs=%6  ρ=%7  Vp/Vs=%8（Jason Alba 参照 5.25e6 / 2.17e6 / 2214 / 2.46）")
        .arg(res.ntr_done).arg(na).arg(res.resid_drop_pct,0,'f',1)
        .arg(res.elapsed_s,0,'f',1)
        .arg(mzp,0,'e',3).arg(mzs,0,'e',3).arg(mrho,0,'f',1).arg(mvv,0,'f',3) );

    // 无人值守对比钩子：把结果体导出为 float32 二进制 + 元数据，
    // 供"层位对齐关/开"两版在同一数据上做严格数值对比。
    const QByteArray dumpenv = qgetenv( "OD_GEODEVKIT_PRESTACK_DUMP" );
    if ( !dumpenv.isEmpty() )
    {
        const QString ddir = QString::fromLocal8Bit( dumpenv.constData() );
        QDir().mkpath( ddir );
        auto dumpVec = [&ddir]( const char* nm, const std::vector<float>& v ){
            QFile f( ddir + QStringLiteral("/") + QString::fromUtf8(nm) );
            if ( f.open(QIODevice::WriteOnly) )
                f.write( reinterpret_cast<const char*>(v.data()),
                         (qint64)v.size()*(qint64)sizeof(float) );
        };
        dumpVec("zp.bin", res.zp);
        dumpVec("zs.bin", res.zs);
        dumpVec("rho.bin", res.rho);
        dumpVec("vpvs.bin", res.vpvs);
        QFile mf( ddir + QStringLiteral("/meta.txt") );
        if ( mf.open(QIODevice::WriteOnly|QIODevice::Text) )
        {
            QTextStream ts(&mf);
            ts << QStringLiteral("inl0=%1\ninl1=%2\ninlstep=%3\n")
                  .arg(res.grid.inl0).arg(res.grid.inl1).arg(res.grid.inlstep);
            ts << QStringLiteral("crl0=%1\ncrl1=%2\ncrlstep=%3\n")
                  .arg(res.grid.crl0).arg(res.grid.crl1).arg(res.grid.crlstep);
            ts << QStringLiteral("nz=%1\nt0=%2\ndt=%3\nntr=%4\ntotal=%5\n")
                  .arg(res.grid.nz).arg(res.grid.t0,0,'f',6)
                  .arg(res.grid.dt,0,'f',6).arg((qint64)res.grid.ntr())
                  .arg((qint64)res.grid.total());
            ts << QStringLiteral("horizon_align=%1\nhorizon_alpha=%2\nhorizon_ntr=%3\n")
                  .arg(prm.horizon_align?1:0).arg(prm.horizon_alpha,0,'f',3)
                  .arg(res.horizon_ntr);
            ts << QStringLiteral("lambda=%1\nspatial_align=%2\nspatial_alpha=%3\nspatial_win=%4\n")
                  .arg(prm.lambda,0,'f',4).arg(prm.spatial_align?1:0)
                  .arg(prm.spatial_alpha,0,'f',3).arg(prm.spatial_win);
            ts << QStringLiteral("spatial_coupled=%1\nspatial_mu=%2\nspatial_coupled_iter=%3\n")
                  .arg(prm.spatial_coupled?1:0).arg(prm.spatial_mu,0,'f',4)
                  .arg(prm.spatial_coupled_iter);
            const double wnear = prm.angles.size()>0 ? prm.angles[0].wavelet_freq_hz : prm.wavelet_freq_hz;
            const double wfar  = prm.angles.size()>1 ? prm.angles[1].wavelet_freq_hz : prm.wavelet_freq_hz;
            ts << QStringLiteral("maxdev=%1\nwavelet_near_hz=%2\nwavelet_far_hz=%3\n")
                  .arg(prm.maxdev,0,'f',4)
                  .arg(wnear,0,'f',2).arg(wfar,0,'f',2);
            ts << QStringLiteral("ntr_done=%1\nresid_drop_pct=%2\nelapsed_s=%3\n")
                  .arg(res.ntr_done).arg(res.resid_drop_pct,0,'f',3)
                  .arg(res.elapsed_s,0,'f',3);
            ts << QStringLiteral("---REPORT---\n") << report << QStringLiteral("\n");
        }
        logMsg( QStringLiteral("结果体已导出：%1").arg(ddir) );
    }
}


void uiGeoDevKitPrestackDlg::writeToSurvey()
{
    if ( res_.zp.empty() )
    {
        QMessageBox::information( this, QStringLiteral("无可写结果"), QStringLiteral("请先运行反演。") );
        return;
    }
    QString prefix = prefixFld_->text().trimmed();
    if ( prefix.isEmpty() ) prefix = QStringLiteral("GeoDevAVO");
    GeoDevInv::Grid3D grid = res_.grid;
    QStringList written;
    QString err;
    struct Out { const char* suf; const char* type; const std::vector<float>* data; };
    const Out defs[4] = {
        { "Zp", "Impedance", &res_.zp },
        { "Zs", "Impedance", &res_.zs },
        { "Rho", "Density", &res_.rho },
        { "VpVs", "Ratio", &res_.vpvs }
    };
    for ( const Out& d : defs )
    {
        const QString name = prefix + QStringLiteral("_") + QString::fromUtf8(d.suf);
        QString key;
        if ( GeoDevInv::writeVolume( name, grid, *d.data, d.type, key, err ) )
            written << name + QStringLiteral(" (") + key + QStringLiteral(")");
        else
            logMsg( QStringLiteral("写回 %1 失败: %2").arg(name).arg(err) );
    }
    logMsg( QStringLiteral("写回完成：%1").arg(written.join(QStringLiteral(", "))) );
    QMessageBox::information( this, QStringLiteral("写回工区"),
        QStringLiteral("已写入 %1 个体：\n%2").arg(written.size()).arg(written.join(QStringLiteral("\n"))) );
}


QImage uiGeoDevKitPrestackDlg::renderSection( const GeoDevPrestack::PrestackResult& res, int prop ) const
{
    const GeoDevInv::Grid3D& grid = res.grid;
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<1 ) return QImage();
    const std::vector<float>* src = nullptr;
    if ( prop==0 ) src = &res.zp;
    else if ( prop==1 ) src = &res.zs;
    else if ( prop==2 ) src = &res.rho;
    else if ( prop==3 ) src = &res.vpvs;
    else if ( prop==4 || prop==5 )
    {
        const int a = prop-4;
        if ( a < (int)res.residual.size() ) src = &res.residual[a];
    }
    if ( !src || src->size()!=grid.total() ) return QImage();
    const int ninl=grid.ninl(), ncrl=grid.ncrl(), nz=grid.nz;
    const int il = ninl/2;
    const size_t base = (size_t)il*(size_t)ncrl*(size_t)nz;
    std::vector<float> slice( (size_t)ncrl*nz );
    for ( int ic=0; ic<ncrl; ic++ )
    {
        const float* s = &(*src)[ base + (size_t)ic*(size_t)nz ];
        for ( int k=0; k<nz; k++ ) slice[(size_t)ic*nz+k] = s[k];
    }
    std::vector<float> sorted;
    for ( float v : slice ) if ( std::isfinite(v) ) sorted.push_back(v);
    if ( sorted.empty() ) return QImage();
    std::sort( sorted.begin(), sorted.end() );
    const size_t ns = sorted.size();
    double lo = sorted[(size_t)(0.02*(double)(ns-1))];
    double hi = sorted[(size_t)(0.98*(double)(ns-1))];
    if ( hi<=lo ) hi = lo+1.0;
    const int sx = std::max(1, 760/ncrl);
    const int sy = std::max(1, 380/nz);
    QImage img( ncrl*sx, nz*sy, QImage::Format_RGB32 );
    for ( int ic=0; ic<ncrl; ic++ )
        for ( int k=0; k<nz; k++ )
        {
            const float fv = slice[(size_t)ic*nz+k];
            const QRgb col = std::isfinite(fv) ? psvRainbow(((double)fv-lo)/(hi-lo)) : qRgb(14,22,32);
            for ( int dy=0; dy<sy; dy++ )
            {
                QRgb* line = (QRgb*)img.scanLine( k*sy+dy );
                for ( int dx=0; dx<sx; dx++ ) line[ic*sx+dx] = col;
            }
        }
    return img;
}


void uiGeoDevKitPrestackDlg::updatePreview()
{
    showFigure( figCombo_->currentIndex() );
}


void uiGeoDevKitPrestackDlg::showFigure( int idx )
{
    if ( res_.zp.empty() ) return;
    const QImage img = renderSection( res_, idx );
    if ( img.isNull() ) return;
    pixitem_->setPixmap( QPixmap::fromImage(img) );
    scene_->setSceneRect( pixitem_->boundingRect() );
    view_->fitInView( pixitem_->boundingRect(), Qt::KeepAspectRatio );
}


static void psMarker( const QString& dir, const char* name )
{
    QFile f( dir + QStringLiteral("/") + QString::fromUtf8(name) );
    if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
        QTextStream(&f) << QStringLiteral("ok\n");
}

void uiGeoDevKitPrestackDlg::runAuto( const QString& dir )
{
    QDir().mkpath( dir );
    psMarker( dir, "prestack_started.txt" );
    logMsg( QStringLiteral("无人值守演示：%1").arg(dir) );
    const QString steps = QString::fromLocal8Bit( qgetenv("OD_GEODEVKIT_PRESTACK_STEPS") );
    if ( !steps.isEmpty() )
    {
        QDir().mkpath( steps );
        grab().save( steps + QStringLiteral("/prestack_params.png") );
    }
    runInversion();
    psMarker( dir, "prestack_inv_done.txt" );
    QTimer::singleShot( 600, this, [this,dir](){
        grab().save( dir + QStringLiteral("/prestack_result.png") );
        QFile f( dir + QStringLiteral("/prestack_result.txt") );
        if ( f.open(QIODevice::WriteOnly|QIODevice::Text) )
        {
            QTextStream ts(&f);
            ts << lastReport_;
        }
        QFile done( dir + QStringLiteral("/prestack_done.txt") );
        if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
            QTextStream(&done) << QStringLiteral("ok=%1\n").arg(res_.ok?1:0);
    } );
}


void uiGeoDevKitPrestackDlg::runDemoSteps( const QString& dir )
{
    QDir().mkpath( dir );
    grab().save( dir + QStringLiteral("/prestack_params.png") );
}


void uiGeoDevKitPrestackDlg::showDlg()
{
    if ( !theprestackdlg )
    {
        theprestackdlg = new uiGeoDevKitPrestackDlg;
        theprestackdlg->setAttribute( Qt::WA_DeleteOnClose );
        QObject::connect( theprestackdlg, &QObject::destroyed,
                          [](QObject*){ theprestackdlg = nullptr; } );
    }
    theprestackdlg->show();
    theprestackdlg->raise();
    theprestackdlg->activateWindow();

    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_PRESTACK_AUTO" );
    if ( !autoenv.isEmpty() )
    {
        const QString dir = QString::fromLocal8Bit( autoenv.constData() );
        QTimer::singleShot( 1500, theprestackdlg, [dir](){
            if ( theprestackdlg ) theprestackdlg->runAuto( dir );
        } );
    }
}
