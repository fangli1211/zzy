/*+
________________________________________________________________________

 叠后地震反演向导 —— 实现（Qt 原生对话框 + GeoDevInv 引擎）

 界面按《OpendTect 软件反演部分》的流程分成四段：
   ① 井震标定与子波提取 → ② 井控低频模型 → ③ 叠后反演 →
   ④ 写入工区 / 导出成果。
 左侧参数，右侧剖面/井震标定预览 + 运行日志 + 进度条。
________________________________________________________________________
-*/

#include "uigeodevkitinv.h"

#include "oddirs.h"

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
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QScrollBar>
#include <QFont>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QTextStream>
#include <QVBoxLayout>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <vector>


static uiGeoDevKitInvDlg* theinvdlg = nullptr;


static bool parseNums( const QString& s, QVector<double>& out )
{
    out.clear();
    static const QRegularExpression re(
	QStringLiteral("[+-]?[0-9]*\\.?[0-9]+") );
    auto it = re.globalMatch( s );
    while ( it.hasNext() )
    {
	const auto m = it.next();
	out.push_back( m.captured().toDouble() );
    }
    return !out.isEmpty();
}

static bool sameGrid( const GeoDevInv::Grid3D& a, const GeoDevInv::Grid3D& b )
{
    return a.inl0==b.inl0 && a.inl1==b.inl1 && a.inlstep==b.inlstep &&
	   a.crl0==b.crl0 && a.crl1==b.crl1 && a.crlstep==b.crlstep &&
	   a.nz==b.nz && std::fabs(a.t0-b.t0)<1e-4f &&
	   std::fabs(a.dt-b.dt)<1e-7f;
}


// ② 井控低频模型的参与井筛选（供盲井验证使用）：
//   OD_GEODEVKIT_INV_LF_WELLS    白名单（逗号分隔，空=全部）
//   OD_GEODEVKIT_INV_LF_EXCLUDE  黑名单（逗号分隔）
static QStringList lfFilterWells( const QStringList& all )
{
    QStringList out = all;
    const QString reSplit = QStringLiteral("[,;\\s]+");
    const QString lfIn = QString::fromLocal8Bit(
				qgetenv("OD_GEODEVKIT_INV_LF_WELLS") ).trimmed();
    if ( !lfIn.isEmpty() )
    {
	const QStringList inc = lfIn.split(
	    QRegularExpression( reSplit ), Qt::SkipEmptyParts );
	for ( int i=out.size()-1; i>=0; i-- )
	{
	    bool keep = false;
	    for ( const QString& s : inc )
	    {
		if ( out[i].compare( s.trimmed(), Qt::CaseInsensitive )==0 )
		{
		    keep = true;
		    break;
		}
	    }
	    if ( !keep )
		out.removeAt( i );
	}
    }
    const QString lfEx = QString::fromLocal8Bit(
				qgetenv("OD_GEODEVKIT_INV_LF_EXCLUDE") ).trimmed();
    if ( !lfEx.isEmpty() )
    {
	const QStringList exc = lfEx.split(
	    QRegularExpression( reSplit ), Qt::SkipEmptyParts );
	for ( int i=out.size()-1; i>=0; i-- )
	{
	    for ( const QString& s : exc )
	    {
		if ( out[i].compare( s.trimmed(), Qt::CaseInsensitive )==0 )
		{
		    out.removeAt( i );
		    break;
		}
	    }
	}
    }
    return out;
}

static QRgb rainbowColor( double t )
{
    t = t<0.0 ? 0.0 : ( t>1.0 ? 1.0 : t );
    double r = 0., g = 0., b = 0.;
    if ( t<0.25 )		{ r = 0.;          g = t/0.25;      b = 1.; }
    else if ( t<0.5 )		{ r = 0.;          g = 1.;          b = 1.-(t-0.25)/0.25; }
    else if ( t<0.75 )	{ r = (t-0.5)/0.25; g = 1.;         b = 0.; }
    else			{ r = 1.;          g = 1.-(t-0.75)/0.25; b = 0.; }
    return qRgb( (int)(r*255.0), (int)(g*255.0), (int)(b*255.0) );
}


uiGeoDevKitInvDlg::uiGeoDevKitInvDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral(
	"叠后地震反演 · 井震标定 / 子波提取 / 低频模型 / FISTA·Wiener·BLI 贝叶斯线性反演" ) );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    resize( 1320, 860 );
    buildUI();
    refreshLists();
}


uiGeoDevKitInvDlg::~uiGeoDevKitInvDlg()
{
}


void uiGeoDevKitInvDlg::showDlg()
{
    if ( !theinvdlg )
    {
	theinvdlg = new uiGeoDevKitInvDlg;
	theinvdlg->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( theinvdlg, &QObject::destroyed,
			  [](QObject*){ theinvdlg = nullptr; } );
    }
    theinvdlg->show();
    theinvdlg->raise();
    theinvdlg->activateWindow();

    // 分步截图演示：OD_GEODEVKIT_INV_STEPS=<目录> 时按手册步骤逐步抓图，
    // 每步输出 steps_NN_<名称>.png 与 steps_report.txt / steps_done.txt。
    // 与 *_AUTO 验收互不干扰（两者可同时设置，各自独立输出）。
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_INV_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	theinvdlg->autoMode_ = true;
	QTimer::singleShot( 1200, theinvdlg, [stepsenv](){
	    if ( !theinvdlg ) return;
	    const QString d = QString::fromLocal8Bit( stepsenv.constData() );
	    QDir().mkpath( d );
	    theinvdlg->runDemoSteps( d );
	} );
    }

    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_INV_AUTO" );
    if ( autoenv.isEmpty() )
	return;
    theinvdlg->autoMode_ = true;
    const QString dir = QString::fromLocal8Bit( autoenv.constData() );
    QTimer::singleShot( 1200, theinvdlg, [dir](){
	if ( theinvdlg )
	    theinvdlg->runAuto( dir );
    } );
}


void uiGeoDevKitInvDlg::logMsg( const QString& msg )
{
    if ( !logfld_ )
	return;
    logfld_->appendPlainText( msg );
    logfld_->verticalScrollBar()->setValue(
			logfld_->verticalScrollBar()->maximum() );
}


QString uiGeoDevKitInvDlg::currentSeisKey() const
{
    if ( !seicombo_ || seicombo_->count()<1 )
	return QString();
    return seicombo_->currentData().toString();
}


QString uiGeoDevKitInvDlg::currentWellName() const
{
    if ( !wellcombo_ || wellcombo_->count()<1 )
	return QString();
    return wellcombo_->currentText();
}


void uiGeoDevKitInvDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    //---- header ----------------------------------------------------------
    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* badge = new QLabel( QStringLiteral("AI") );
    badge->setStyleSheet( QStringLiteral(
	"font-size:16px;font-weight:700;color:#1c4f9c;background:#e6f0fd;"
	"border-radius:8px;padding:4px 10px;" ) );
    QLabel* title = new QLabel( QStringLiteral(
	"叠后地震反演 · 井震标定与子波提取 → 低频模型 → 反演计算 → 成果输出" ) );
    title->setStyleSheet( QStringLiteral(
	"font-size:16px;font-weight:600;color:#1f2d3d;" ) );
    QLabel* hint = new QLabel( QStringLiteral(
	"按《OpendTect 软件反演部分》流程：Tie Well to Seismic / "
	"Low-Frequency Model / P-Impedance & Vp/Vs" ) );
    hint->setStyleSheet( QStringLiteral( "color:#5a6d84;font-size:12px;" ) );
    hdr->addWidget( badge );
    hdr->addWidget( title );
    hdr->addStretch( 1 );
    hdr->addWidget( hint );
    root->addLayout( hdr );

    QSplitter* split = new QSplitter( Qt::Horizontal );

    //---- left: parameters ------------------------------------------------
    QScrollArea* scroll = new QScrollArea;
    leftscroll_ = scroll;
    scroll->setWidgetResizable( true );
    scroll->setMinimumWidth( 390 );
    scroll->setMaximumWidth( 450 );
    QWidget* left = new QWidget;
    QVBoxLayout* ll = new QVBoxLayout( left );
    ll->setSpacing( 8 );

    // ① well tie & wavelet
    QGroupBox* g1 = new QGroupBox( QStringLiteral(
	"① 井震标定与子波提取（Tie Well to Seismic）" ) );
    grpTie_ = g1;
    QFormLayout* f1 = new QFormLayout( g1 );
    wellcombo_ = new QComboBox;
    seicombo_ = new QComboBox;
    QPushButton* refreshbtn = new QPushButton( QStringLiteral("刷新列表") );
    QHBoxLayout* whl = new QHBoxLayout;
    whl->addWidget( wellcombo_, 1 );
    whl->addWidget( refreshbtn );
    f1->addRow( QStringLiteral("井:"), whl );
    f1->addRow( QStringLiteral("地震体 (3D TWT):"), seicombo_ );
    wlenfld_ = new QSpinBox;
    wlenfld_->setRange( 7, 151 );
    wlenfld_->setSingleStep( 2 );
    wlenfld_->setValue( 41 );
    maxlagfld_ = new QSpinBox;
    maxlagfld_->setRange( 0, 80 );
    maxlagfld_->setValue( 20 );
    dampfld_ = new QDoubleSpinBox;
    dampfld_->setRange( 0.0001, 1.0 );
    dampfld_->setDecimals( 4 );
    dampfld_->setSingleStep( 0.005 );
    dampfld_->setValue( 0.02 );
    f1->addRow( QStringLiteral("子波长度 (样点):"), wlenfld_ );
    f1->addRow( QStringLiteral("时移搜索 (±样点):"), maxlagfld_ );
    f1->addRow( QStringLiteral("正则化阻尼:"), dampfld_ );
    QPushButton* tiebtn = new QPushButton( QStringLiteral("标定并提取子波") );
    tielbl_ = new QLabel( QStringLiteral("未标定") );
    tielbl_->setWordWrap( true );
    tielbl_->setStyleSheet( QStringLiteral(
	"color:#2f4258;background:#f4f8fd;border:1px solid #d7e2f0;"
	"border-radius:5px;padding:5px;font-size:12px;" ) );
    f1->addRow( tiebtn );
    f1->addRow( tielbl_ );
    ll->addWidget( g1 );

    // ② low-frequency model
    QGroupBox* g2 = new QGroupBox( QStringLiteral(
	"② 井控低频模型（Low-Frequency Model）" ) );
    grpLowFreq_ = g2;
    QFormLayout* f2 = new QFormLayout( g2 );
    smoothfld_ = new QDoubleSpinBox;
    smoothfld_->setRange( 0.0, 500.0 );
    smoothfld_->setDecimals( 1 );
    smoothfld_->setSingleStep( 5.0 );
    smoothfld_->setValue( 30.0 );
    smoothfld_->setSuffix( QStringLiteral(" ms") );
    idwfld_ = new QDoubleSpinBox;
    idwfld_->setRange( 0.5, 6.0 );
    idwfld_->setDecimals( 2 );
    idwfld_->setSingleStep( 0.25 );
    idwfld_->setValue( 2.0 );
    f2->addRow( QStringLiteral("井曲线平滑 (高斯):"), smoothfld_ );
    f2->addRow( QStringLiteral("IDW 距离幂次:"), idwfld_ );
    QPushButton* lfbtn = new QPushButton( QStringLiteral("构建井控低频模型") );
    lflbl_ = new QLabel( QStringLiteral("未构建（使用列表中全部井）") );
    lflbl_->setWordWrap( true );
    lflbl_->setStyleSheet( QStringLiteral(
	"color:#2f4258;background:#f4f8fd;border:1px solid #d7e2f0;"
	"border-radius:5px;padding:5px;font-size:12px;" ) );
    f2->addRow( lfbtn );
    f2->addRow( lflbl_ );
    ll->addWidget( g2 );

    // ③ inversion
    QGroupBox* g3 = new QGroupBox( QStringLiteral(
	"③ 反演计算（P-Impedance & Vp/Vs）" ) );
    grpInv_ = g3;
    QFormLayout* f3 = new QFormLayout( g3 );
    algcombo_ = new QComboBox;
    algcombo_->addItem( QStringLiteral("FISTA 稀疏脉冲（自研 L1）") );
    algcombo_->addItem( QStringLiteral("频域 Wiener 正则化（自研）") );
    algcombo_->addItem( QStringLiteral(
	"贝叶斯线性反演 BLI（复刻 LTrace Acoustic）") );
    algcombo_->addItem( QStringLiteral(
	"地质统计学反演 GeoStat（StatMod 风格：变差函数+多实现+概率体）") );
    algcombo_->setToolTip( QStringLiteral(
	"BLI：以趋势体为先验均值、AI 标准差与垂向相关距离构造高斯先验协方差，"
	"按噪声水平线性反演 ln(AI) 扰动，输出 Ip / 残差 / 合成地震 / 相对 AI。" ) );
    f3->addRow( QStringLiteral("反演算法:"), algcombo_ );
    noisefld_ = new QDoubleSpinBox;
    noisefld_->setRange( 0.0, 1.0 );
    noisefld_->setDecimals( 3 );
    noisefld_->setSingleStep( 0.01 );
    noisefld_->setValue( 0.06 );
    niterfld_ = new QSpinBox;
    niterfld_->setRange( 0, 500 );
    niterfld_->setValue( 60 );
    niterfld_->setSpecialValueText( QStringLiteral("0 (Wiener)") );
    inlrngfld_ = new QLineEdit;
    crlrngfld_ = new QLineEdit;
    trngfld_ = new QLineEdit;
    inlrngfld_->setToolTip( QStringLiteral(
	"格式 inline起点:inline终点:道距步长（可用空格或逗号分隔）") );
    crlrngfld_->setToolTip( QStringLiteral(
	"格式 xline起点:xline终点:道距步长") );
    trngfld_->setToolTip( QStringLiteral(
	"反演时间窗（秒 TWT），格式 t0:t1，自动对齐地震采样") );
    f3->addRow( QStringLiteral("噪声因子 noise_factor:"), noisefld_ );
    f3->addRow( QStringLiteral("FISTA 迭代次数:"), niterfld_ );
    f3->addRow( QStringLiteral("Inline 范围 (起:止:步):"), inlrngfld_ );
    f3->addRow( QStringLiteral("Xline 范围 (起:止:步):"), crlrngfld_ );
    f3->addRow( QStringLiteral("时间窗 (秒 TWT 起:止):"), trngfld_ );
    QPushButton* invbtn = new QPushButton( QStringLiteral("运行叠后反演") );
    invbtn->setStyleSheet( QStringLiteral(
	"background:#1f5fae;color:white;border-color:#1f5fae;"
	"font-weight:600;padding:5px;" ) );
    invlbl_ = new QLabel( QStringLiteral("未运行") );
    invlbl_->setWordWrap( true );
    invlbl_->setStyleSheet( QStringLiteral(
	"color:#2f4258;background:#f4f8fd;border:1px solid #d7e2f0;"
	"border-radius:5px;padding:5px;font-size:12px;" ) );
    f3->addRow( invbtn );
    f3->addRow( invlbl_ );
    ll->addWidget( g3 );

    // ③B BLI 参数（复刻 LTrace Acoustic Bayesian Linear Inversion）
    QGroupBox* gb = new QGroupBox( QStringLiteral(
	"③B 贝叶斯线性反演参数（LTrace Acoustic 风格）" ) );
    grpBLI_ = gb;
    QFormLayout* fb = new QFormLayout( gb );
    trendcombo_ = new QComboBox;
    trendcombo_->addItem( QStringLiteral("井控低频模型（②构建）"), QStringLiteral("well") );
    trendcombo_->addItem( QStringLiteral("工区趋势体（3D 时间域 CBVS）"), QStringLiteral("cube") );
    trendcubecombo_ = new QComboBox;
    wavcombo_ = new QComboBox;
    wavcombo_->addItem( QStringLiteral("标定提取的子波（①）"), QString() );
    fb->addRow( QStringLiteral("输入趋势来源:"), trendcombo_ );
    fb->addRow( QStringLiteral("工区趋势体:"), trendcubecombo_ );
    fb->addRow( QStringLiteral("子波来源:"), wavcombo_ );
    aistdfld_ = new QDoubleSpinBox;
    aistdfld_->setRange( 0.1, 1.0e10 );
    aistdfld_->setDecimals( 1 );
    aistdfld_->setSingleStep( 1000.0 );
    aistdfld_->setValue( 150000.0 );
    aistdfld_->setToolTip( QStringLiteral(
	"AI 先验标准差（与趋势体同量纲）。例如 LTrace 在 F3 趋势体"
	"（数值约 4.8e6，即 m/s×g/cc 按 ×1000 存储）上取 150 对应 150000。" ) );
    corrdistfld_ = new QDoubleSpinBox;
    corrdistfld_->setRange( 0.0, 1000.0 );
    corrdistfld_->setDecimals( 2 );
    corrdistfld_->setSingleStep( 1.0 );
    corrdistfld_->setValue( 6.0 );
    corrdistfld_->setSuffix( QStringLiteral(" ms") );
    noisepctfld_ = new QDoubleSpinBox;
    noisepctfld_->setRange( 0.0, 100.0 );
    noisepctfld_->setDecimals( 2 );
    noisepctfld_->setSingleStep( 1.0 );
    noisepctfld_->setValue( 20.0 );
    noisepctfld_->setSuffix( QStringLiteral(" %") );
    cutofffld_ = new QDoubleSpinBox;
    cutofffld_->setRange( 0.1, 500.0 );
    cutofffld_->setDecimals( 2 );
    cutofffld_->setSingleStep( 0.5 );
    cutofffld_->setValue( 8.0 );
    cutofffld_->setSuffix( QStringLiteral(" Hz") );
    filterchk_ = new QCheckBox( QStringLiteral("反演前低通滤波趋势 (Filter Trends)") );
    preservechk_ = new QCheckBox( QStringLiteral(
	"保留输入低频 (Preserve Input Low Frequencies)") );
    fb->addRow( QStringLiteral("AI 标准差:"), aistdfld_ );
    fb->addRow( QStringLiteral("垂向相关距离:"), corrdistfld_ );
    fb->addRow( QStringLiteral("地震噪声水平:"), noisepctfld_ );
    QHBoxLayout* fcutl = new QHBoxLayout;
    fcutl->addWidget( filterchk_ );
    fcutl->addWidget( cutofffld_, 1 );
    fb->addRow( fcutl );
    fb->addRow( preservechk_ );
    outipchk_ = new QCheckBox( QStringLiteral("Ip") );
    outreschk_ = new QCheckBox( QStringLiteral("Residual") );
    outsynchk_ = new QCheckBox( QStringLiteral("Synthetic") );
    outrelchk_ = new QCheckBox( QStringLiteral("相对AI") );
    outipchk_->setChecked( true );
    outreschk_->setChecked( true );
    outsynchk_->setChecked( true );
    outrelchk_->setChecked( false );
    QHBoxLayout* foutl = new QHBoxLayout;
    foutl->addWidget( outipchk_ );
    foutl->addWidget( outreschk_ );
    foutl->addWidget( outsynchk_ );
    foutl->addWidget( outrelchk_ );
    fb->addRow( QStringLiteral("输出体:"), foutl );
    ll->addWidget( gb );

    // ③C 地质统计学反演参数（StatMod MC 风格）
    QGroupBox* gg = new QGroupBox( QStringLiteral(
	"③C 地质统计学反演（StatMod 风格：PDF/变差函数/分层镶边/多实现/协模拟）" ) );
    grpGeoStat_ = gg;
    QFormLayout* fg = new QFormLayout( gg );
    gs_vrange_ = new QDoubleSpinBox;
    gs_vrange_->setRange( 1.0, 2000.0 );
    gs_vrange_->setDecimals( 1 );
    gs_vrange_->setSingleStep( 2.0 );
    gs_vrange_->setValue( 6.0 );
    gs_vrange_->setSuffix( QStringLiteral(" ms") );
    gs_ilrange_ = new QDoubleSpinBox;
    gs_ilrange_->setRange( 0.5, 500.0 );
    gs_ilrange_->setDecimals( 1 );
    gs_ilrange_->setSingleStep( 2.0 );
    gs_ilrange_->setValue( 8.0 );
    gs_ilrange_->setSuffix( QStringLiteral(" 道") );
    gs_crlrange_ = new QDoubleSpinBox;
    gs_crlrange_->setRange( 0.5, 500.0 );
    gs_crlrange_->setDecimals( 1 );
    gs_crlrange_->setSingleStep( 2.0 );
    gs_crlrange_->setValue( 8.0 );
    gs_crlrange_->setSuffix( QStringLiteral(" 道") );
    gs_expf_ = new QDoubleSpinBox;
    gs_expf_->setRange( 0.0, 1.0 );
    gs_expf_->setDecimals( 2 );
    gs_expf_->setSingleStep( 0.05 );
    gs_expf_->setValue( 0.0 );
    gs_expf_->setToolTip( QStringLiteral(
	"变差函数组合：0=Gaussian，1=Exponential，中间为两者加权占比") );
    gs_nugget_ = new QDoubleSpinBox;
    gs_nugget_->setRange( 0.0, 0.95 );
    gs_nugget_->setDecimals( 2 );
    gs_nugget_->setSingleStep( 0.01 );
    gs_nugget_->setValue( 0.05 );
    gs_nugget_->setToolTip( QStringLiteral("块金占比（占先验方差的比例）") );
    gs_nreal_ = new QSpinBox;
    gs_nreal_->setRange( 1, 32 );
    gs_nreal_->setValue( 8 );
    gs_seed_ = new QSpinBox;
    gs_seed_->setRange( 1, 2000000000 );
    gs_seed_->setValue( 20261215 );
    gs_cutoff_ = new QDoubleSpinBox;
    gs_cutoff_->setRange( 0.0, 1.0e9 );
    gs_cutoff_->setDecimals( 0 );
    gs_cutoff_->setSingleStep( 100000.0 );
    gs_cutoff_->setValue( 0.0 );
    gs_cutoff_->setToolTip( QStringLiteral(
	"砂体阻抗阈值（AI，与趋势同量纲）；0 = 自动取井点 AI 中位数") );
    gs_top_ = new QDoubleSpinBox;
    gs_top_->setRange( 0.0, 10000.0 );
    gs_top_->setDecimals( 1 );
    gs_top_->setSingleStep( 10.0 );
    gs_top_->setValue( 0.0 );
    gs_top_->setSuffix( QStringLiteral(" ms") );
    gs_top_->setToolTip( QStringLiteral("目的层顶时间（ms TWT）；0=网格起点") );
    gs_base_ = new QDoubleSpinBox;
    gs_base_->setRange( 0.0, 10000.0 );
    gs_base_->setDecimals( 1 );
    gs_base_->setSingleStep( 10.0 );
    gs_base_->setValue( 0.0 );
    gs_base_->setSuffix( QStringLiteral(" ms") );
    gs_base_->setToolTip( QStringLiteral("目的层底时间（ms TWT）；0=网格终点") );
    gs_aimin_ = new QDoubleSpinBox;
    gs_aimin_->setRange( 0.0, 1.0e9 );
    gs_aimin_->setDecimals( 0 );
    gs_aimin_->setSingleStep( 100000.0 );
    gs_aimin_->setValue( 0.0 );
    gs_aimin_->setToolTip( QStringLiteral("硬约束 AI 下限；0=关闭") );
    gs_aimax_ = new QDoubleSpinBox;
    gs_aimax_->setRange( 0.0, 1.0e9 );
    gs_aimax_->setDecimals( 0 );
    gs_aimax_->setSingleStep( 100000.0 );
    gs_aimax_->setValue( 0.0 );
    gs_aimax_->setToolTip( QStringLiteral("硬约束 AI 上限；0=关闭") );
    gs_pdfchk_ = new QCheckBox( QStringLiteral(
	"PDF 分位数映射（把实现边际分布对齐井点 PDF）") );
    gs_phasechk_ = new QCheckBox( QStringLiteral(
	"相控 PDF（砂/泥两相分别映射）") );
    gs_phasechk_->setChecked( true );
    gs_pdfiters_ = new QSpinBox;
    gs_pdfiters_->setRange( 1, 5 );
    gs_pdfiters_->setValue( 1 );
    gs_pdfiters_->setToolTip( QStringLiteral(
	"PDF 映射与地震再条件化交替次数（Gibbs 式交替）") );
    gs_condchk_ = new QCheckBox( QStringLiteral(
	"井点克里金条件化（多井约束）") );
    gs_condchk_->setChecked( true );
    gs_padtop_ = new QDoubleSpinBox;
    gs_padtop_->setRange( 0.0, 2000.0 );
    gs_padtop_->setDecimals( 1 );
    gs_padtop_->setSingleStep( 10.0 );
    gs_padtop_->setValue( 0.0 );
    gs_padtop_->setSuffix( QStringLiteral(" ms") );
    gs_padtop_->setToolTip( QStringLiteral(
	"上镶边层厚度：目的层顶向上扩展参与模拟/条件化（窗外不输出）") );
    gs_padbase_ = new QDoubleSpinBox;
    gs_padbase_->setRange( 0.0, 2000.0 );
    gs_padbase_->setDecimals( 1 );
    gs_padbase_->setSingleStep( 10.0 );
    gs_padbase_->setValue( 0.0 );
    gs_padbase_->setSuffix( QStringLiteral(" ms") );
    gs_padbase_->setToolTip( QStringLiteral(
	"下镶边层厚度：目的层底向下扩展参与模拟/条件化（窗外不输出）") );
    gs_outpadchk_ = new QCheckBox( QStringLiteral(
	"镶边层也输出（默认仅输出目的层）") );
    gs_prop_ = new QComboBox;
    gs_prop_->addItem( QStringLiteral("关闭"), QString() );
    gs_prop_->addItem( QStringLiteral("Vp"), QStringLiteral("Vp") );
    gs_prop_->addItem( QStringLiteral("密度 Density"), QStringLiteral("Density") );
    gs_prop_->addItem( QStringLiteral("Vs"), QStringLiteral("Vs") );
    gs_prop_->addItem( QStringLiteral("Vp/Vs"), QStringLiteral("VpVs") );
    gs_prop_->setToolTip( QStringLiteral(
	"云变换协模拟属性：井点 AI→属性 分箱条件分布 + 辅助随机场") );
    gs_mcmcchk_ = new QCheckBox( QStringLiteral(
	"非线性 MCMC（相翻转 + Metropolis 接受 + 退火；关=v2 线性高斯）") );
    gs_mciters_ = new QSpinBox;
    gs_mciters_->setRange( 1, 64 );
    gs_mciters_->setValue( 12 );
    gs_mciters_->setToolTip( QStringLiteral("几何退火迭代数") );
    gs_mcprop_ = new QSpinBox;
    gs_mcprop_->setRange( 0, 1000000 );
    gs_mcprop_->setValue( 0 );
    gs_mcprop_->setToolTip( QStringLiteral("每次迭代建议数；0=自动（有效样点/20，上限 20 万）") );
    gs_mct0_ = new QDoubleSpinBox;
    gs_mct0_->setRange( 0.01, 100.0 );
    gs_mct0_->setDecimals( 3 );
    gs_mct0_->setSingleStep( 0.5 );
    gs_mct0_->setValue( 0.08 );
    gs_mct1_ = new QDoubleSpinBox;
    gs_mct1_->setRange( 0.001, 10.0 );
    gs_mct1_->setDecimals( 3 );
    gs_mct1_->setSingleStep( 0.01 );
    gs_mct1_->setValue( 0.002 );
    gs_mcstep_ = new QDoubleSpinBox;
    gs_mcstep_->setRange( 0.01, 5.0 );
    gs_mcstep_->setDecimals( 2 );
    gs_mcstep_->setSingleStep( 0.1 );
    gs_mcstep_->setValue( 0.25 );
    gs_mcstep_->setSuffix( QStringLiteral(" σm") );
    gs_mcprior_ = new QDoubleSpinBox;
    gs_mcprior_->setRange( 0.0, 10.0 );
    gs_mcprior_->setDecimals( 2 );
    gs_mcprior_->setSingleStep( 0.05 );
    gs_mcprior_->setValue( 0.02 );
    gs_mcfacies_ = new QDoubleSpinBox;
    gs_mcfacies_->setRange( 0.0, 10.0 );
    gs_mcfacies_->setDecimals( 2 );
    gs_mcfacies_->setSingleStep( 0.05 );
    gs_mcfacies_->setValue( 0.10 );
    fg->addRow( QStringLiteral("垂向变程:"), gs_vrange_ );
    fg->addRow( QStringLiteral("Inline 变程:"), gs_ilrange_ );
    fg->addRow( QStringLiteral("Xline 变程:"), gs_crlrange_ );
    fg->addRow( QStringLiteral("指数占比:"), gs_expf_ );
    fg->addRow( QStringLiteral("块金占比:"), gs_nugget_ );
    fg->addRow( QStringLiteral("实现数:"), gs_nreal_ );
    fg->addRow( QStringLiteral("随机种子:"), gs_seed_ );
    fg->addRow( QStringLiteral("砂体 AI 阈值:"), gs_cutoff_ );
    fg->addRow( QStringLiteral("目的层顶:"), gs_top_ );
    fg->addRow( QStringLiteral("目的层底:"), gs_base_ );
    fg->addRow( QStringLiteral("上镶边层:"), gs_padtop_ );
    fg->addRow( QStringLiteral("下镶边层:"), gs_padbase_ );
    fg->addRow( gs_outpadchk_ );
    fg->addRow( QStringLiteral("硬约束 AI 下限:"), gs_aimin_ );
    fg->addRow( QStringLiteral("硬约束 AI 上限:"), gs_aimax_ );
    fg->addRow( gs_pdfchk_ );
    fg->addRow( gs_phasechk_ );
    fg->addRow( QStringLiteral("PDF 交替次数:"), gs_pdfiters_ );
    fg->addRow( gs_condchk_ );
    fg->addRow( QStringLiteral("协模拟属性:"), gs_prop_ );
    fg->addRow( gs_mcmcchk_ );
    fg->addRow( QStringLiteral("MCMC 迭代数:"), gs_mciters_ );
    fg->addRow( QStringLiteral("每次建议数:"), gs_mcprop_ );
    fg->addRow( QStringLiteral("MCMC 初温:"), gs_mct0_ );
    fg->addRow( QStringLiteral("MCMC 末温:"), gs_mct1_ );
    fg->addRow( QStringLiteral("建议步长:"), gs_mcstep_ );
    fg->addRow( QStringLiteral("先验/邻域权重:"), gs_mcprior_ );
    fg->addRow( QStringLiteral("相先验权重:"), gs_mcfacies_ );
    ll->addWidget( gg );

    // ④ output
    QGroupBox* g4 = new QGroupBox( QStringLiteral("④ 成果输出") );
    grpOut_ = g4;
    QFormLayout* f4 = new QFormLayout( g4 );
    prefixfld_ = new QLineEdit( QStringLiteral("GeoDevInv") );
    f4->addRow( QStringLiteral("输出体名称前缀:"), prefixfld_ );
    QPushButton* writebtn = new QPushButton( QStringLiteral(
	"写入当前工区（AI + VpVs 两个时间域体）") );
    QPushButton* exportbtn = new QPushButton( QStringLiteral(
	"导出 f32 / 剖面 PNG / 标定图 / 报告…") );
    QHBoxLayout* obl = new QHBoxLayout;
    obl->addWidget( writebtn );
    obl->addWidget( exportbtn );
    writelbl_ = new QLabel( QStringLiteral("尚未输出") );
    writelbl_->setWordWrap( true );
    writelbl_->setStyleSheet( QStringLiteral(
	"color:#2f4258;background:#f4f8fd;border:1px solid #d7e2f0;"
	"border-radius:5px;padding:5px;font-size:12px;" ) );
    f4->addRow( obl );
    f4->addRow( writelbl_ );
    ll->addWidget( g4 );

    ll->addStretch( 1 );
    scroll->setWidget( left );
    split->addWidget( scroll );

    //---- right: preview + log --------------------------------------------
    QWidget* right = new QWidget;
    QVBoxLayout* rl = new QVBoxLayout( right );
    QHBoxLayout* fhl = new QHBoxLayout;
    QLabel* ft = new QLabel( QStringLiteral("成果预览") );
    ft->setStyleSheet( QStringLiteral(
	"font-weight:600;color:#2f4258;font-size:13px;" ) );
    figcombo_ = new QComboBox;
    figcombo_->addItem( QStringLiteral("P 波阻抗 AI 剖面") );
    figcombo_->addItem( QStringLiteral("Vp/Vs 比值剖面") );
    figcombo_->addItem( QStringLiteral("井震标定：测井 / 合成记录 / 子波") );
    figcombo_->addItem( QStringLiteral("残差剖面（地震 − 合成，BLI）") );
    figcombo_->addItem( QStringLiteral("合成地震剖面（BLI）") );
    figcombo_->addItem( QStringLiteral("相对 AI 扰动剖面（BLI）") );
    figcombo_->addItem( QStringLiteral("GeoStat 平均 AI 剖面") );
    figcombo_->addItem( QStringLiteral("GeoStat AI 标准差剖面") );
    figcombo_->addItem( QStringLiteral("GeoStat 砂体概率剖面") );
    figcombo_->addItem( QStringLiteral("GeoStat 协模拟属性均值剖面") );
    figcombo_->addItem( QStringLiteral("GeoStat 协模拟属性标准差剖面") );
    fhl->addWidget( ft );
    fhl->addWidget( figcombo_, 1 );
    rl->addLayout( fhl );

    scene_ = new QGraphicsScene( this );
    view_ = new QGraphicsView( scene_ );
    view_->setRenderHint( QPainter::Antialiasing, false );
    view_->setMinimumHeight( 360 );
    view_->setStyleSheet( QStringLiteral( "background:#10151b;" ) );
    rl->addWidget( view_, 1 );

    QLabel* lt = new QLabel( QStringLiteral("流程日志 / 质量报告") );
    lt->setStyleSheet( QStringLiteral(
	"font-weight:600;color:#2f4258;font-size:13px;" ) );
    rl->addWidget( lt );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 190 );
    rl->addWidget( logfld_ );
    split->addWidget( right );
    split->setStretchFactor( 0, 0 );
    split->setStretchFactor( 1, 1 );
    root->addWidget( split, 1 );

    //---- bottom ----------------------------------------------------------
    QHBoxLayout* bot = new QHBoxLayout;
    prog_ = new QProgressBar;
    prog_->setRange( 0, 100 );
    prog_->setValue( 0 );
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    bot->addWidget( prog_, 1 );
    bot->addWidget( closebtn );
    root->addLayout( bot );

    QObject::connect( closebtn, &QPushButton::clicked, this, &QDialog::close );
    QObject::connect( refreshbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitInvDlg::refreshLists );
    QObject::connect( tiebtn, &QPushButton::clicked,
		      this, &uiGeoDevKitInvDlg::runTie );
    QObject::connect( lfbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitInvDlg::runLowFreq );
    QObject::connect( invbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitInvDlg::runInversion );
    QObject::connect( writebtn, &QPushButton::clicked,
		      this, &uiGeoDevKitInvDlg::writeToSurvey );
    QObject::connect( exportbtn, &QPushButton::clicked, this,
		      [this](){ exportResults( true ); } );
    QObject::connect( seicombo_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ onSeismicChanged(); } );
    QObject::connect( figcombo_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ updatePreview(); } );
    QObject::connect( algcombo_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ updateAlgVisibility(); } );
    QObject::connect( trendcombo_,
		      QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ updateAlgVisibility(); } );
    updateAlgVisibility();
}


void uiGeoDevKitInvDlg::updateAlgVisibility()
{
    if ( !algcombo_ )
	return;
    const int ai = algcombo_->currentIndex();
    const bool bli = ai==2;
    const bool gs = ai==3;
    const bool modelMode = bli || gs;
    const bool cube = trendcombo_ &&
	trendcombo_->currentData().toString()==QStringLiteral("cube");
    if ( trendcombo_ )	trendcombo_->setEnabled( modelMode );
    if ( trendcubecombo_ ) trendcubecombo_->setEnabled( modelMode && cube );
    if ( wavcombo_ )	wavcombo_->setEnabled( modelMode );
    if ( aistdfld_ )	aistdfld_->setEnabled( modelMode );
    if ( corrdistfld_ )	corrdistfld_->setEnabled( bli );
    if ( noisepctfld_ )	noisepctfld_->setEnabled( modelMode );
    if ( filterchk_ )	filterchk_->setEnabled( modelMode );
    if ( cutofffld_ )	cutofffld_->setEnabled( modelMode );
    if ( preservechk_ )	preservechk_->setEnabled( modelMode );
    if ( outipchk_ )	outipchk_->setEnabled( bli );
    if ( outreschk_ )	outreschk_->setEnabled( bli );
    if ( outsynchk_ )	outsynchk_->setEnabled( bli );
    if ( outrelchk_ )	outrelchk_->setEnabled( bli );
    if ( noisefld_ )	noisefld_->setEnabled( !modelMode );
    if ( niterfld_ )	niterfld_->setEnabled( ai==0 );
    // 地质统计学参数控件仅在 GeoStat 算法下可用
    QList<QWidget*> gsw;
    if ( gs_vrange_ ) gsw << gs_vrange_;
    if ( gs_ilrange_ ) gsw << gs_ilrange_;
    if ( gs_crlrange_ ) gsw << gs_crlrange_;
    if ( gs_expf_ ) gsw << gs_expf_;
    if ( gs_nugget_ ) gsw << gs_nugget_;
    if ( gs_nreal_ ) gsw << gs_nreal_;
    if ( gs_seed_ ) gsw << gs_seed_;
    if ( gs_cutoff_ ) gsw << gs_cutoff_;
    if ( gs_top_ ) gsw << gs_top_;
    if ( gs_base_ ) gsw << gs_base_;
    if ( gs_aimin_ ) gsw << gs_aimin_;
    if ( gs_aimax_ ) gsw << gs_aimax_;
    if ( gs_pdfchk_ ) gsw << gs_pdfchk_;
    if ( gs_phasechk_ ) gsw << gs_phasechk_;
    if ( gs_pdfiters_ ) gsw << gs_pdfiters_;
    if ( gs_condchk_ ) gsw << gs_condchk_;
    if ( gs_padtop_ ) gsw << gs_padtop_;
    if ( gs_padbase_ ) gsw << gs_padbase_;
    if ( gs_outpadchk_ ) gsw << gs_outpadchk_;
    if ( gs_prop_ ) gsw << gs_prop_;
    if ( gs_mcmcchk_ ) gsw << gs_mcmcchk_;
    if ( gs_mciters_ ) gsw << gs_mciters_;
    if ( gs_mcprop_ ) gsw << gs_mcprop_;
    if ( gs_mct0_ ) gsw << gs_mct0_;
    if ( gs_mct1_ ) gsw << gs_mct1_;
    if ( gs_mcstep_ ) gsw << gs_mcstep_;
    if ( gs_mcprior_ ) gsw << gs_mcprior_;
    if ( gs_mcfacies_ ) gsw << gs_mcfacies_;
    for ( QWidget* w : gsw )
	w->setEnabled( gs );
}


void uiGeoDevKitInvDlg::refreshLists()
{
    const QString prevWell = currentWellName();

    wellcombo_->blockSignals( true );
    wellcombo_->clear();
    QStringList wells;
    GeoDevInv::listWellNames( wells );
    for ( const QString& w : wells )
	wellcombo_->addItem( w, w );
    int widx = 0;
    const QString envwell = QString::fromLocal8Bit( qgetenv("OD_GEODEVKIT_INV_WELL") );
    if ( !envwell.isEmpty() )
    {
	const int i = wellcombo_->findText( envwell, Qt::MatchContains );
	if ( i>=0 ) widx = i;
    }
    else if ( wellcombo_->count()>0 )
    {
	const int i = wellcombo_->findText( prevWell, Qt::MatchExactly );
	if ( i>=0 ) widx = i;
    }
    if ( wellcombo_->count()>0 )
	wellcombo_->setCurrentIndex( widx );
    wellcombo_->blockSignals( false );

    seicombo_->blockSignals( true );
    seicombo_->clear();
    seislist_.clear();
    GeoDevInv::listSeismicVolumes( seislist_ );
    for ( const auto& p : seislist_ )
	seicombo_->addItem( p.first, p.second );
    int sidx = -1;
    const QString envseis = QString::fromLocal8Bit( qgetenv("OD_GEODEVKIT_INV_SEIS") );
    if ( !envseis.isEmpty() )
    {
	for ( int i=0; i<seicombo_->count(); i++ )
	{
	    if ( seicombo_->itemText(i).contains(envseis, Qt::CaseInsensitive) )
	    {
		sidx = i;
		break;
	    }
	}
    }
    if ( sidx<0 )
    {
	for ( int i=0; i<seicombo_->count(); i++ )
	{
	    const QString t = seicombo_->itemText(i);
	    if ( t.contains(QStringLiteral("Original"), Qt::CaseInsensitive) ||
		 t.contains(QStringLiteral("Seismics"), Qt::CaseInsensitive) )
	    {
		sidx = i;
		break;
	    }
	}
    }
    if ( sidx<0 && seicombo_->count()>0 )
	sidx = 0;
    if ( sidx>=0 )
	seicombo_->setCurrentIndex( sidx );
    seicombo_->blockSignals( false );

    // BLI：工区趋势体下拉与子波文件下拉
    if ( trendcubecombo_ )
    {
	trendcubecombo_->blockSignals( true );
	trendcubecombo_->clear();
	for ( const auto& p : seislist_ )
	    trendcubecombo_->addItem( p.first, p.second );
	int tidx = -1;
	const QString envtr = QString::fromLocal8Bit(
					qgetenv("OD_GEODEVKIT_INV_TREND") );
	if ( !envtr.isEmpty() )
	{
	    for ( int i=0; i<trendcubecombo_->count(); i++ )
	    {
		if ( trendcubecombo_->itemText(i).contains(envtr,Qt::CaseInsensitive) ||
		     trendcubecombo_->itemData(i).toString()==envtr )
		{
		    tidx = i;
		    break;
		}
	    }
	}
	if ( tidx<0 )
	{
	    const char* prefs[] = { "7b AI Cube", "7a AI Cube", "AI Cube" };
	    for ( const char* pref : prefs )
	    {
		for ( int i=0; i<trendcubecombo_->count(); i++ )
		{
		    if ( trendcubecombo_->itemText(i).contains(
				QString::fromLatin1(pref), Qt::CaseInsensitive) )
		    {
			tidx = i;
			break;
		    }
		}
		if ( tidx>=0 )
		    break;
	    }
	}
	if ( tidx<0 && trendcubecombo_->count()>0 )
	    tidx = 0;
	if ( tidx>=0 )
	    trendcubecombo_->setCurrentIndex( tidx );
	trendcubecombo_->blockSignals( false );
    }
    if ( wavcombo_ )
    {
	wavcombo_->blockSignals( true );
	wavcombo_->clear();
	wavcombo_->addItem( QStringLiteral("标定提取的子波（①）"), QString() );
	const QString wdir = QString::fromLocal8Bit( GetDataDir() ) +
			     QStringLiteral("/Seismics");
	const QFileInfoList wfiles = QDir( wdir ).entryInfoList(
		QStringList() << QStringLiteral("*.wvlt"),
		QDir::Files, QDir::Name );
	for ( const QFileInfo& fi : wfiles )
	    wavcombo_->addItem( fi.fileName(), fi.absoluteFilePath() );
	const QString envwv = QString::fromLocal8Bit(
					qgetenv("OD_GEODEVKIT_INV_WVLT") );
	if ( !envwv.isEmpty() )
	{
	    int wi = -1;
	    for ( int i=1; i<wavcombo_->count(); i++ )
	    {
		if ( wavcombo_->itemText(i).contains(envwv,Qt::CaseInsensitive) ||
		     wavcombo_->itemData(i).toString()==envwv )
		{
		    wi = i;
		    break;
		}
	    }
	    if ( wi<0 && QFileInfo::exists(envwv) )
	    {
		wavcombo_->addItem( QFileInfo(envwv).fileName(), envwv );
		wi = wavcombo_->count()-1;
	    }
	    if ( wi>=0 )
		wavcombo_->setCurrentIndex( wi );
	}
	wavcombo_->blockSignals( false );
    }

    if ( wells.isEmpty() )
	logMsg( QStringLiteral("提示：当前工区没有找到任何井（Well），无法做井震标定与低频模型。") );
    if ( seislist_.empty() )
	logMsg( QStringLiteral("提示：当前工区没有找到三维时间域地震体。") );
    onSeismicChanged();
}


void uiGeoDevKitInvDlg::onSeismicChanged()
{
    if ( !inlrngfld_ )
	return;
    const QString key = currentSeisKey();
    if ( key.isEmpty() )
    {
	inlrngfld_->clear();
	crlrngfld_->clear();
	trngfld_->clear();
	return;
    }
    double z0=0., z1=0., dz=0.;
    int a=0, b=0, c=1, d=0, e=0, f=1;
    QString err;
    if ( !GeoDevInv::getSeismicInfo(key, z0, z1, dz, a, b, c, d, e, f, err) )
    {
	logMsg( QStringLiteral("读取地震体信息失败：%1").arg(err) );
	return;
    }
    // 默认只取约 1/24 的测线以便快速预览，步长必须是地震体真实线距的整数倍
    const int nlinesInl = (b-a)/std::max(1,c) + 1;
    const int nlinesCrl = (e-d)/std::max(1,f) + 1;
    const int mulInl = std::max( 1, (int)std::ceil( nlinesInl/24.0 ) );
    const int mulCrl = std::max( 1, (int)std::ceil( nlinesCrl/24.0 ) );
    const int inlstep = std::max(1,c)*mulInl;
    const int crlstep = std::max(1,f)*mulCrl;
    int i0 = a, i1 = b, c0 = d, c1 = e;
    // 尽量让默认网格包含当前井所在 inline/xline，便于井点质控与剖面预览
    double wx=0., wy=0.;
    int wi=0, wc=0;
    QString werr;
    const QString wn = currentWellName();
    if ( !wn.isEmpty() &&
	 GeoDevInv::getWellLocation(wn, wx, wy, wi, wc, werr) )
    {
	if ( wi>=a && wi<=b && (wi-a)%inlstep!=0 )
	{
	    i0 = a + (wi-a)%inlstep;
	    const int nl = (b-i0)/inlstep + 1;
	    if ( nl>=2 ) i1 = i0 + (nl-1)*inlstep;
	    else { i0 = a; i1 = b - (b-a)%inlstep; }
	}
	else
	    i1 = a + ((b-a)/inlstep)*inlstep;
	if ( wc>=d && wc<=e && (wc-d)%crlstep!=0 )
	{
	    c0 = d + (wc-d)%crlstep;
	    const int nl = (e-c0)/crlstep + 1;
	    if ( nl>=2 ) c1 = c0 + (nl-1)*crlstep;
	    else { c0 = d; c1 = e - (e-d)%crlstep; }
	}
	else
	    c1 = d + ((e-d)/crlstep)*crlstep;
    }
    else
    {
	i1 = a + ((b-a)/inlstep)*inlstep;
	c1 = d + ((e-d)/crlstep)*crlstep;
    }
    inlrngfld_->setText( QStringLiteral("%1:%2:%3").arg(i0).arg(i1).arg(inlstep) );
    crlrngfld_->setText( QStringLiteral("%1:%2:%3").arg(c0).arg(c1).arg(crlstep) );
    trngfld_->setText( QStringLiteral("%1:%2")
			.arg( (double)z0, 0, 'f', 3 )
			.arg( (double)z1, 0, 'f', 3 ) );
    // 地震体或范围变化后旧的反演成果不再对应
    tie_ = GeoDevInv::WellProfile();
    lf_ = GeoDevInv::LowFreqModel();
    res_ = GeoDevInv::InversionResult();
    geo_ = GeoDevInv::GeoStatResult();
    if ( tielbl_ )
    {
	tielbl_->setText( QStringLiteral("未标定") );
	lflbl_->setText( QStringLiteral("未构建（使用列表中全部井）") );
	invlbl_->setText( QStringLiteral("未运行") );
	writelbl_->setText( QStringLiteral("尚未输出") );
	scene_->clear();
    }
}


bool uiGeoDevKitInvDlg::gridFromFields( GeoDevInv::Grid3D& grid,
					QString& err ) const
{
    const QString key = currentSeisKey();
    if ( key.isEmpty() )
    {
	err = QStringLiteral("未选择地震体");
	return false;
    }
    double z0=0., z1=0., dz=0.;
    int vinl0=0, vinl1=0, vinls=1, vcrl0=0, vcrl1=0, vcrls=1;
    QString serr;
    if ( !GeoDevInv::getSeismicInfo(key, z0, z1, dz,
				    vinl0, vinl1, vinls,
				    vcrl0, vcrl1, vcrls, serr) )
    {
	err = serr;
	return false;
    }
    QVector<double> a, b, t;
    if ( !parseNums(inlrngfld_->text(), a) || a.size()<2 )
    {
	err = QStringLiteral("Inline 范围格式错误（应为 起:止:步）");
	return false;
    }
    if ( !parseNums(crlrngfld_->text(), b) || b.size()<2 )
    {
	err = QStringLiteral("Xline 范围格式错误（应为 起:止:步）");
	return false;
    }
    if ( !parseNums(trngfld_->text(), t) || t.size()<2 )
    {
	err = QStringLiteral("时间窗格式错误（应为 起:止，单位秒）");
	return false;
    }
    int i0 = (int)std::llround( a[0] );
    int i1 = (int)std::llround( a[1] );
    int is = a.size()>=3 ? (int)std::llround(a[2]) : vinls;
    // 对齐到地震体真实测线网格（线距 vinls/vcrls 的整数倍）
    if ( vinls<1 ) vinls = 1;
    if ( vcrls<1 ) vcrls = 1;
    if ( is<1 ) is = vinls;
    const int isMul = std::max( 1, (int)std::llround( (double)is/(double)vinls ) );
    is = vinls*isMul;
    if ( i0>i1 ) std::swap( i0, i1 );
    i0 = vinl0 + (int)std::llround( (double)(i0-vinl0)/(double)vinls )*vinls;
    i1 = vinl0 + (int)std::llround( (double)(i1-vinl0)/(double)vinls )*vinls;
    i0 = std::max( vinl0, std::min( vinl1, i0 ) );
    i1 = std::max( vinl0, std::min( vinl1, i1 ) );
    if ( i0>i1 ) std::swap( i0, i1 );
    i1 = i0 + ((i1-i0)/is)*is;
    int c0 = (int)std::llround( b[0] );
    int c1 = (int)std::llround( b[1] );
    int cs = b.size()>=3 ? (int)std::llround(b[2]) : vcrls;
    if ( cs<1 ) cs = vcrls;
    const int csMul = std::max( 1, (int)std::llround( (double)cs/(double)vcrls ) );
    cs = vcrls*csMul;
    if ( c0>c1 ) std::swap( c0, c1 );
    c0 = vcrl0 + (int)std::llround( (double)(c0-vcrl0)/(double)vcrls )*vcrls;
    c1 = vcrl0 + (int)std::llround( (double)(c1-vcrl0)/(double)vcrls )*vcrls;
    c0 = std::max( vcrl0, std::min( vcrl1, c0 ) );
    c1 = std::max( vcrl0, std::min( vcrl1, c1 ) );
    if ( c0>c1 ) std::swap( c0, c1 );
    c1 = c0 + ((c1-c0)/cs)*cs;

    double tt0 = t[0], tt1 = t[1];
    if ( tt0>tt1 ) std::swap( tt0, tt1 );
    // 若用户填的是毫秒（数值远大于 z 范围），按 ms 换算
    if ( tt1>z1*10.0 && tt1>100.0 )
    {
	tt0 /= 1000.0;
	tt1 /= 1000.0;
    }
    const int kzmax = (int)std::floor( (z1 - z0)/dz + 0.5 );
    int k0 = (int)std::llround( (tt0 - z0)/dz );
    int k1 = (int)std::llround( (tt1 - z0)/dz );
    if ( k0>k1 ) std::swap( k0, k1 );
    k0 = std::max( 0, k0 );
    k1 = std::min( kzmax, k1 );
    if ( k1-k0<2 )
    {
	err = QStringLiteral("时间窗太窄或超出地震体范围 (%1 ~ %2 s)")
		.arg( z0, 0, 'f', 3 ).arg( z1, 0, 'f', 3 );
	return false;
    }
    grid = GeoDevInv::Grid3D();
    grid.inl0 = i0;
    grid.inl1 = i1;
    grid.inlstep = is;
    grid.crl0 = c0;
    grid.crl1 = c1;
    grid.crlstep = cs;
    grid.t0 = (float)( z0 + k0*dz );
    grid.dt = (float)dz;
    grid.nz = k1-k0+1;
    return true;
}


void uiGeoDevKitInvDlg::runTie()
{
    if ( busy_ )
	return;
    const QString well = currentWellName();
    const QString key = currentSeisKey();
    if ( well.isEmpty() || key.isEmpty() )
    {
	logMsg( QStringLiteral("请先选择井和三维时间域地震体。") );
	return;
    }
    double z0=0., z1=0., dz=0.;
    int a=0, b=0, c=1, d=0, e=0, f=1;
    QString err;
    if ( !GeoDevInv::getSeismicInfo(key, z0, z1, dz, a, b, c, d, e, f, err) )
    {
	logMsg( QStringLiteral("地震体检查失败：%1").arg(err) );
	return;
    }
    busy_ = true;
    QApplication::setOverrideCursor( Qt::WaitCursor );
    QApplication::processEvents();
    // P1: 限制标定上限到高信噪比段（环境变量 OD_GEODEVKIT_INV_TIETMAX，秒）
    {
	const QByteArray te = qgetenv( "OD_GEODEVKIT_INV_TIETMAX" );
	if ( !te.isEmpty() )
	{
	    bool okv = false;
	    const double tv = te.toDouble( &okv );
	    if ( okv && tv>z0 && tv<z1 ) z1 = tv;
	}
    }
    QString rep;
    const bool ok = GeoDevInv::buildWellTie( well, key,
			(float)z0, (float)z1,
			wlenfld_->value(), maxlagfld_->value(),
			dampfld_->value(), tie_, rep );
    QApplication::restoreOverrideCursor();
    busy_ = false;
    lastTieReport_ = rep;
    logMsg( rep );
    if ( !ok )
    {
	tielbl_->setText( QStringLiteral("标定失败：见日志") );
	return;
    }
    tielbl_->setText( QStringLiteral(
	"已标定：%1\n相关系数 %2 · 时移 %3 ms · 主频 %4 Hz · 子波 %5 点" )
	.arg( tie_.name )
	.arg( tie_.corr, 0, 'f', 3 )
	.arg( tie_.shift_ms, 0, 'f', 2 )
	.arg( tie_.peak_freq, 0, 'f', 1 )
	.arg( (int)tie_.wavelet.size() ) );
    prog_->setValue( 20 );
    figcombo_->setCurrentIndex( 2 );
    updatePreview();
}


void uiGeoDevKitInvDlg::runLowFreq()
{
    if ( busy_ )
	return;
    GeoDevInv::Grid3D grid;
    QString err;
    if ( !gridFromFields(grid, err) )
    {
	logMsg( QStringLiteral("低频模型：%1").arg(err) );
	lflbl_->setText( QStringLiteral("构建失败：%1").arg(err) );
	return;
    }
    QStringList wells;
    for ( int i=0; i<wellcombo_->count(); i++ )
	wells.append( wellcombo_->itemText(i) );
    wells = lfFilterWells( wells );
    if ( wells.isEmpty() )
    {
	logMsg( QStringLiteral("低频模型：工区没有可用井（或被 LF_WELLS/LF_EXCLUDE 全部排除）") );
	lflbl_->setText( QStringLiteral("构建失败：没有可用井") );
	return;
    }
    busy_ = true;
    QApplication::setOverrideCursor( Qt::WaitCursor );
    QApplication::processEvents();
    QString rep;
    const bool ok = GeoDevInv::buildLowFreqModel( grid, wells,
			(float)smoothfld_->value(), idwfld_->value(),
			lf_, rep );
    QApplication::restoreOverrideCursor();
    busy_ = false;
    lastLfReport_ = rep;
    logMsg( rep );
    if ( !ok )
    {
	lflbl_->setText( QStringLiteral("构建失败：见日志") );
	return;
    }
    grid_ = grid;
    lflbl_->setText( QStringLiteral(
	"已构建：%1 井参与 · 网格 %2×%3×%4 · 平滑 %5 ms · IDW^%6" )
	.arg( wells.size() )
	.arg( grid.ninl() ).arg( grid.ncrl() ).arg( grid.nz )
	.arg( smoothfld_->value(), 0, 'f', 1 )
	.arg( idwfld_->value(), 0, 'f', 2 ) );
    prog_->setValue( 35 );
}


void uiGeoDevKitInvDlg::runInversion()
{
    if ( busy_ )
	return;
    const int alg = algcombo_ ? algcombo_->currentIndex() : 0;
    const bool bli = alg==2;
    const bool gs = alg==3;
    const bool modelInv = bli || gs;
    if ( !tie_.ok || tie_.wavelet.empty() )
    {
	logMsg( QStringLiteral("请先完成 ① 井震标定与子波提取。") );
	if ( !autoMode_ )
	    QMessageBox::information( this, QStringLiteral("反演计算"),
		QStringLiteral("请先点击「标定并提取子波」。") );
	return;
    }
    GeoDevInv::Grid3D grid;
    QString err;
    if ( !gridFromFields(grid, err) )
    {
	logMsg( QStringLiteral("反演：%1").arg(err) );
	invlbl_->setText( QStringLiteral("失败：%1").arg(err) );
	return;
    }
    const QString key = currentSeisKey();

    //---- 子波：标定提取子波，或 BLI 时可选工区 .wvlt 子波文件 -------
    std::vector<float> wav = tie_.wavelet;
    int wshift = (int)std::llround(
	tie_.shift_ms / (1000.0*(double)grid.dt) );
    if ( modelInv && wavcombo_ )
    {
	const QString wpath = wavcombo_->currentData().toString();
	if ( !wpath.isEmpty() )
	{
	    QString wrep;
	    std::vector<float> fw;
	    int fs = 0;
	    if ( GeoDevInv::loadWaveletFile( wpath, grid.dt, fw, fs, wrep ) )
	    {
		wav = fw;
		wshift = fs;
		logMsg( wrep );
	    }
	    else
		logMsg( QStringLiteral("读取子波文件失败，改用标定提取子波：%1")
							.arg(wrep) );
	}
    }

    if ( modelInv )
    {
	GeoDevInv::LowFreqModel trend;
	const bool useCube = trendcombo_ &&
	    trendcombo_->currentData().toString()==QStringLiteral("cube");
	bool trendOk = false;
	QString trep;
	if ( useCube )
	{
	    const QString tkey = trendcubecombo_ ?
		trendcubecombo_->currentData().toString() : QString();
	    busy_ = true;
	    prog_->setValue( 0 );
	    QApplication::setOverrideCursor( Qt::WaitCursor );
	    QApplication::processEvents();
	    if ( tkey.isEmpty() )
		trep = QStringLiteral("%1：未选择工区趋势体（3D 时间域 CBVS）")
		       .arg( gs ? QStringLiteral("GeoStat") : QStringLiteral("BLI") );
	    else
		trendOk = GeoDevInv::buildTrendCubeModel( tkey, grid, trend, trep );
	    QApplication::restoreOverrideCursor();
	    busy_ = false;
	    lastLfReport_ = trep;
	    logMsg( trep );
	}
	else
	{
	    if ( !lf_.ok || !sameGrid( grid, lf_.grid ) )
		runLowFreq();
	    if ( lf_.ok && sameGrid( grid, lf_.grid ) )
	    {
		trend = lf_;
		trendOk = true;
		QStringList lfw;
		for ( int i=0; i<wellcombo_->count(); i++ )
		    lfw.append( wellcombo_->itemText(i) );
		lfw = lfFilterWells( lfw );
		trep = QStringLiteral(
		    "%1 趋势：采用 ② 井控低频模型（%2 口井参与）\n" )
		    .arg( gs ? QStringLiteral("GeoStat") : QStringLiteral("BLI") )
		    .arg( lfw.size() );
		lastLfReport_ = trep;
		logMsg( trep );
	    }
	    else
		trep = QStringLiteral("%1：井控低频模型不可用")
		       .arg( gs ? QStringLiteral("GeoStat") : QStringLiteral("BLI") );
	}
	if ( !trendOk )
	{
	    invlbl_->setText( QStringLiteral("%1 失败：%2")
		.arg( gs ? QStringLiteral("GeoStat") : QStringLiteral("BLI") )
		.arg( trep ) );
	    return;
	}

	if ( gs )
	{
	    GeoDevInv::GeoStatParams prm;
	    prm.vario.range_v_ms = (float)gs_vrange_->value();
	    prm.vario.range_inl_tr = (float)gs_ilrange_->value();
	    prm.vario.range_crl_tr = (float)gs_crlrange_->value();
	    prm.vario.exp_frac = (float)gs_expf_->value();
	    prm.vario.nugget_frac = (float)gs_nugget_->value();
	    prm.n_realizations = gs_nreal_->value();
	    prm.seed = (unsigned)std::max(1, gs_seed_->value());
	    prm.ai_std = (float)aistdfld_->value();
	    prm.noise_pct = (float)noisepctfld_->value();
	    prm.cutoff_hz = (float)cutofffld_->value();
	    prm.filter_trends = filterchk_->isChecked();
	    prm.preserve_low_freq = preservechk_->isChecked();
	    prm.sand_ai_cutoff = (float)gs_cutoff_->value();
	    prm.target_top_ms = (float)gs_top_->value();
	    prm.target_base_ms = (float)gs_base_->value();
	    prm.ai_min_limit = (float)gs_aimin_->value();
	    prm.ai_max_limit = (float)gs_aimax_->value();
	    prm.use_pdf_transform = gs_pdfchk_ && gs_pdfchk_->isChecked();
	    prm.condition_wells = gs_condchk_ && gs_condchk_->isChecked();
	    prm.pad_top_ms = gs_padtop_ ? (float)gs_padtop_->value() : 0.f;
	    prm.pad_base_ms = gs_padbase_ ? (float)gs_padbase_->value() : 0.f;
	    prm.output_pads = gs_outpadchk_ && gs_outpadchk_->isChecked();
	    prm.layers = gs_layersOverride_;
	    prm.multi_phase_pdf = !gs_phasechk_ || gs_phasechk_->isChecked();
	    prm.pdf_iters = gs_pdfiters_ ? gs_pdfiters_->value() : 1;
	    prm.prop_name = gs_prop_ ? gs_prop_->currentData().toString()
				     : QString();
	    prm.mcmc.enable = gs_mcmcchk_ && gs_mcmcchk_->isChecked();
	    prm.mcmc.n_iters = gs_mciters_ ? gs_mciters_->value() : 12;
	    prm.mcmc.proposals_per_iter = gs_mcprop_ ? gs_mcprop_->value() : 0;
	    prm.mcmc.temp_begin = gs_mct0_ ? (float)gs_mct0_->value() : 2.f;
	    prm.mcmc.temp_end = gs_mct1_ ? (float)gs_mct1_->value() : 0.05f;
	    prm.mcmc.step_scale = gs_mcstep_ ? (float)gs_mcstep_->value() : 0.5f;
	    prm.mcmc.prior_weight = gs_mcprior_ ? (float)gs_mcprior_->value() : 0.1f;
	    prm.mcmc.facies_weight = gs_mcfacies_ ? (float)gs_mcfacies_->value() : 0.3f;
	    {
		QStringList allw;
		GeoDevInv::listWellNames( allw );
		allw = lfFilterWells( allw );
		prm.cond_wells = allw;
	    }
	    if ( prm.preserve_low_freq )
		logMsg( QStringLiteral("GeoStat：Preserve Low Frequencies 仅 BLI 路径生效，"
				       "本路径直接使用趋势/滤波后趋势") );
	    busy_ = true;
	    prog_->setValue( 0 );
	    QApplication::setOverrideCursor( Qt::WaitCursor );
	    QApplication::processEvents();
	    QString grepp;
	    auto gcb = [this]( int done, int total )
	    {
		if ( total>0 )
		    prog_->setValue( std::min( 99,
			(int)(100.0*(double)done/(double)total) ) );
		QApplication::processEvents();
	    };
	    const bool gok = GeoDevInv::runGeoStatInversion( key, grid, wav,
				wshift, trend, prm, &tie_, geo_, grepp, gcb );
	    QApplication::restoreOverrideCursor();
	    busy_ = false;
	    lastInvReport_ = grepp;
	    logMsg( grepp );
	    res_ = GeoDevInv::InversionResult();
	    if ( !gok )
	    {
		invlbl_->setText( QStringLiteral("GeoStat 反演失败：见日志") );
		prog_->setValue( 0 );
		return;
	    }
	    grid_ = grid;
	    prog_->setValue( 100 );
	    invlbl_->setText( QStringLiteral(
		"完成：GeoStat · %1 实现 · 平均合成/地震 %2% · 残差/地震 %3% · "
		"砂体概率均值 %4% · 耗时 %5 s" )
		.arg( geo_.n_realizations )
		.arg( geo_.syn_pct, 0, 'f', 1 )
		.arg( geo_.resid_pct, 0, 'f', 1 )
		.arg( geo_.sand_prob_mean*100.0, 0, 'f', 1 )
		.arg( geo_.elapsed_s, 0, 'f', 1 ) );
	    if ( geo_.mcmc_on )
		invlbl_->setText( invlbl_->text() + QStringLiteral(
		    " · MCMC 接受率 %1% · 相翻转 %2" )
		    .arg( geo_.mcmc_accept_rate*100.0, 0, 'f', 1 )
		    .arg( geo_.mcmc_flips ) );
	    figcombo_->setCurrentIndex( 6 );
	    updatePreview();
	    return;
	}

	GeoDevInv::BLIParams prm;
	prm.ai_std = (float)aistdfld_->value();
	prm.corr_dist_ms = (float)corrdistfld_->value();
	prm.noise_pct = (float)noisepctfld_->value();
	prm.cutoff_hz = (float)cutofffld_->value();
	prm.filter_trends = filterchk_->isChecked();
	prm.preserve_low_freq = preservechk_->isChecked();
	{
	    const QByteArray olp = qgetenv("OD_GEODEVKIT_INV_OUTPUT_LP");
	    if ( !olp.isEmpty() ) prm.output_lp_hz = olp.toFloat();
	}

	busy_ = true;
	prog_->setValue( 0 );
	QApplication::setOverrideCursor( Qt::WaitCursor );
	QApplication::processEvents();
	QString rep;
	auto cbp = [this]( int done, int total )
	{
	    if ( total>0 )
		prog_->setValue( std::min( 99,
		    (int)(100.0*(double)done/(double)total) ) );
	    QApplication::processEvents();
	};
	const bool ok = GeoDevInv::runBayesianInversion( key, grid, wav,
			wshift, trend, prm, &tie_, res_, rep, cbp );
	QApplication::restoreOverrideCursor();
	busy_ = false;
	lastInvReport_ = rep;
	logMsg( rep );
	if ( !ok )
	{
	    invlbl_->setText( QStringLiteral("BLI 反演失败：见日志") );
	    prog_->setValue( 0 );
	    return;
	}
	grid_ = grid;
	prog_->setValue( 100 );
	const double synPct = 100.0*res_.rms_syn/std::max(1e-9,res_.rms_seis);
	const double resPct = 100.0*res_.rms_resid/std::max(1e-9,res_.rms_seis);
	invlbl_->setText( QStringLiteral(
	    "完成：BLI · AI %1~%2 (×10⁶) · 合成/地震 %3% · 残差/地震 %4% · 耗时 %5 s" )
	    .arg( res_.ai_min/1e6, 0, 'f', 2 )
	    .arg( res_.ai_max/1e6, 0, 'f', 2 )
	    .arg( synPct, 0, 'f', 1 )
	    .arg( resPct, 0, 'f', 1 )
	    .arg( res_.elapsed_s, 0, 'f', 1 ) );
	figcombo_->setCurrentIndex( 0 );
	updatePreview();
	return;
    }

    //---- 自研 FISTA / Wiener 流程 -------------------------------------
    if ( !lf_.ok || !sameGrid( grid, lf_.grid ) )
    {
	logMsg( QStringLiteral("低频模型缺失或网格已变化，自动重建低频模型…") );
	runLowFreq();
	if ( !lf_.ok || !sameGrid( grid, lf_.grid ) )
	{
	    invlbl_->setText( QStringLiteral("失败：低频模型不可用") );
	    return;
	}
    }
    busy_ = true;
    prog_->setValue( 0 );
    QApplication::setOverrideCursor( Qt::WaitCursor );
    QApplication::processEvents();
    QString rep;
    const int niter = alg==1 ? 0 : niterfld_->value();
    auto cbp = [this]( int done, int total )
    {
	if ( total>0 )
	    prog_->setValue( std::min( 99, (int)(100.0*(double)done/(double)total) ) );
	QApplication::processEvents();
    };
    const bool ok = GeoDevInv::runInversion( key, grid, wav, wshift,
			(float)noisefld_->value(), niter, lf_, &tie_,
			res_, rep, cbp );
    QApplication::restoreOverrideCursor();
    busy_ = false;
    lastInvReport_ = rep;
    logMsg( rep );
    if ( !ok )
    {
	invlbl_->setText( QStringLiteral("反演失败：见日志") );
	prog_->setValue( 0 );
	return;
    }
    grid_ = grid;
    prog_->setValue( 100 );
    invlbl_->setText( QStringLiteral(
	"完成：%1 · AI %2~%3 (×10⁶) · Vp/Vs %4~%5 · 耗时 %6 s" )
	.arg( niter>0 ? QStringLiteral("FISTA 稀疏脉冲") : QStringLiteral("Wiener") )
	.arg( res_.ai_min/1e6, 0, 'f', 2 )
	.arg( res_.ai_max/1e6, 0, 'f', 2 )
	.arg( res_.ratio_min, 0, 'f', 2 )
	.arg( res_.ratio_max, 0, 'f', 2 )
	.arg( res_.elapsed_s, 0, 'f', 1 ) );
    figcombo_->setCurrentIndex( 0 );
    updatePreview();
}


void uiGeoDevKitInvDlg::writeToSurvey()
{
    if ( busy_ )
	return;
    if ( (!res_.ok || res_.ai.empty()) && !geo_.ok )
    {
	logMsg( QStringLiteral("写入工区：还没有反演成果，请先运行反演。") );
	if ( !autoMode_ )
	    QMessageBox::information( this, QStringLiteral("写入工区"),
		QStringLiteral("请先运行一次叠后反演。") );
	return;
    }
    QString base = prefixfld_->text().trimmed();
    if ( base.isEmpty() )
	base = QStringLiteral("GeoDevInv");
    QString clean;
    for ( QChar ch : base )
	clean += ( ch.isLetterOrNumber() || ch==QLatin1Char('_') ||
		   ch==QLatin1Char('-') ) ? ch : QLatin1Char('_');

    busy_ = true;
    QApplication::setOverrideCursor( Qt::WaitCursor );
    QApplication::processEvents();

    QString rep;
    bool anyOk = false;
    if ( geo_.ok )
    {
	struct GsOut
	{
	    const char* suffix;
	    const std::vector<float>* data;
	    const char* type;
	};
	const GsOut outs[] = {
	    { "_GeoStat_MeanAI",   &geo_.mean_ai,   "AI" },
	    { "_GeoStat_StdAI",    &geo_.std_ai,    "AI_Std" },
	    { "_GeoStat_P10",      &geo_.p10,       "AI_P10" },
	    { "_GeoStat_P50",      &geo_.p50,       "AI_P50" },
	    { "_GeoStat_P90",      &geo_.p90,       "AI_P90" },
	    { "_GeoStat_SandProb", &geo_.sand_prob, "Probability" },
	    { "_GeoStat_BestAI",   &geo_.best_ai,   "AI_Best" }
	};
	for ( const GsOut& o : outs )
	{
	    const QString name = clean + QString::fromLatin1( o.suffix );
	    if ( o.data->size()!=geo_.grid.total() )
	    {
		rep += QStringLiteral("输出体 %1 数据长度不一致，跳过\n").arg( name );
		continue;
	    }
	    QString key, err;
	    if ( GeoDevInv::writeVolume( name, geo_.grid, *o.data, o.type,
					 key, err ) )
	    {
		anyOk = true;
		rep += QStringLiteral("已写入 %1 体：%2  (%3)\n")
		       .arg( QString::fromLatin1(o.type) ).arg( name ).arg( key );
		logMsg( QStringLiteral("已写入 %1 体：%2 (%3)")
			.arg( QString::fromLatin1(o.type) ).arg( name ).arg( key ) );
	    }
	    else
	    {
		rep += QStringLiteral("%1 体写入失败：%2\n").arg( name ).arg( err );
		logMsg( QStringLiteral("%1 体写入失败：%2").arg( name ).arg( err ) );
	    }
	}
	if ( geo_.prop_mean.size()==geo_.grid.total() )
	{
	    struct GsPropOut
	    {
		const char* suffix;
		const std::vector<float>* data;
		const char* type;
	    };
	    const GsPropOut pouts[] = {
		{ "_GeoStat_PropMean", &geo_.prop_mean, "PropMean" },
		{ "_GeoStat_PropStd",  &geo_.prop_std,  "PropStd" }
	    };
	    for ( const GsPropOut& o : pouts )
	    {
		const QString name = clean + QString::fromLatin1( o.suffix );
		if ( o.data->size()!=geo_.grid.total() )
		    continue;
		QString key, err;
		if ( GeoDevInv::writeVolume( name, geo_.grid, *o.data,
					     o.type, key, err ) )
		{
		    anyOk = true;
		    rep += QStringLiteral("已写入 %1 体：%2  (%3)\n")
			   .arg( QString::fromLatin1(o.type) )
			   .arg( name ).arg( key );
		    logMsg( QStringLiteral("已写入 %1 体：%2 (%3)")
			    .arg( QString::fromLatin1(o.type) )
			    .arg( name ).arg( key ) );
		}
		else
		{
		    rep += QStringLiteral("%1 体写入失败：%2\n")
			   .arg( name ).arg( err );
		}
	    }
	}
	QApplication::restoreOverrideCursor();
	busy_ = false;
	lastWriteReport_ = rep;
	writelbl_->setText( anyOk
	    ? QStringLiteral("已写入工区：%1").arg( rep.simplified() )
	    : QStringLiteral("写入工区失败（见日志）") );
	return;
    }
    if ( res_.is_bli )
    {
	auto wr = [&]( bool selected, const QString& suffix,
		       const std::vector<float>& data, const char* type )
	{
	    if ( !selected )
		return;
	    if ( data.size()!=res_.grid.total() )
	    {
		rep += QStringLiteral("输出体 %1%2 数据长度不一致，跳过\n")
			.arg( clean ).arg( suffix );
		return;
	    }
	    const QString name = clean + suffix;
	    QString key, err;
	    if ( GeoDevInv::writeVolume( name, res_.grid, data, type,
					 key, err ) )
	    {
		anyOk = true;
		rep += QStringLiteral("已写入 %1 体：%2  (%3)\n")
			.arg( type ).arg( name ).arg( key );
		logMsg( QStringLiteral("已写入 %1 体：%2 (%3)")
			.arg( type ).arg( name ).arg( key ) );
	    }
	    else
	    {
		rep += QStringLiteral("%1 体写入失败：%2\n").arg( name ).arg( err );
		logMsg( QStringLiteral("%1 体写入失败：%2").arg( name ).arg( err ) );
	    }
	};
	wr( !outipchk_ || outipchk_->isChecked(), QStringLiteral("_Ip"),
	    res_.ai, "Ip" );
	wr( outreschk_ && outreschk_->isChecked(),
	    QStringLiteral("_Residual"), res_.residual, "Residual" );
	wr( outsynchk_ && outsynchk_->isChecked(),
	    QStringLiteral("_Synthetic"), res_.synthetic, "Synthetic" );
	wr( outrelchk_ && outrelchk_->isChecked(),
	    QStringLiteral("_RelativeAI"), res_.rel_ai, "RelativeAI" );
	if ( rep.isEmpty() )
	    rep = QStringLiteral("BLI：未勾选任何输出体\n");
    }
    else
    {
	const QString nameAI = clean + QStringLiteral("_AI");
	const QString nameRatio = clean + QStringLiteral("_VpVs");
	QString keyAI, keyRatio, errAI, errRatio;
	const bool okAI = GeoDevInv::writeVolume( nameAI, res_.grid, res_.ai,
						  "AI", keyAI, errAI );
	const bool okRatio = GeoDevInv::writeVolume( nameRatio, res_.grid,
						  res_.vpvs, "VpVs",
						  keyRatio, errRatio );
	if ( okAI )
	{
	    anyOk = true;
	    rep += QStringLiteral("已写入 AI 体：%1  (%2)\n")
			.arg( nameAI ).arg( keyAI );
	    logMsg( QStringLiteral("已写入 AI 体：%1 (%2)")
		    .arg(nameAI).arg(keyAI) );
	}
	else
	{
	    rep += QStringLiteral("AI 体写入失败：%1\n").arg( errAI );
	    logMsg( QStringLiteral("AI 体写入失败：%1").arg(errAI) );
	}
	if ( okRatio )
	{
	    anyOk = true;
	    rep += QStringLiteral("已写入 Vp/Vs 体：%1  (%2)\n")
			.arg( nameRatio ).arg( keyRatio );
	    logMsg( QStringLiteral("已写入 Vp/Vs 体：%1 (%2)")
		    .arg(nameRatio).arg(keyRatio) );
	}
	else
	{
	    rep += QStringLiteral("Vp/Vs 体写入失败：%1\n").arg( errRatio );
	    logMsg( QStringLiteral("Vp/Vs 体写入失败：%1").arg(errRatio) );
	}
    }
    QApplication::restoreOverrideCursor();
    busy_ = false;
    lastWriteReport_ = rep;
    writelbl_->setText( anyOk
	? QStringLiteral("已写入工区：%1").arg( rep.simplified() )
	: QStringLiteral("写入工区失败或未选择输出体（见日志）") );
    if ( !autoMode_ && anyOk )
	QMessageBox::information( this, QStringLiteral("写入工区"),
	    QStringLiteral("反演成果已写入当前工区数据库：\n\n%1\n"
			   "提示：数据树若未立即刷新，可重启 OpendTect "
			   "或在「管理 3D 地震数据」中查看。").arg( rep ) );
}


void uiGeoDevKitInvDlg::exportResults( bool interactive )
{
    if ( (!res_.ok || res_.ai.empty()) && !geo_.ok )
    {
	logMsg( QStringLiteral("导出：还没有反演成果。") );
	if ( interactive )
	    QMessageBox::information( this, QStringLiteral("导出成果"),
		QStringLiteral("请先运行一次叠后反演。") );
	return;
    }
    QString dir;
    if ( interactive )
    {
	dir = QFileDialog::getExistingDirectory( this,
		QStringLiteral("选择成果导出目录"),
		QDir::homePath() + QStringLiteral("/geodevkit_inversion") );
	if ( dir.isEmpty() )
	    return;
    }
    else
	dir = autoDir_;
    if ( dir.isEmpty() )
	return;
    QDir().mkpath( dir );

    if ( geo_.ok )
    {
	QString gerr;
	QStringList glines;
	bool gok = true;
	struct GsExp { const char* fn; const std::vector<float>* d; };
	const GsExp exps[] = {
	    { "/geostat_mean_ai.f32",   &geo_.mean_ai },
	    { "/geostat_std_ai.f32",    &geo_.std_ai },
	    { "/geostat_p10.f32",       &geo_.p10 },
	    { "/geostat_p50.f32",       &geo_.p50 },
	    { "/geostat_p90.f32",       &geo_.p90 },
	    { "/geostat_sandprob.f32",  &geo_.sand_prob },
	    { "/geostat_best_ai.f32",   &geo_.best_ai },
	    { "/geostat_best_residual.f32", &geo_.best_residual },
	    { "/geostat_best_synthetic.f32", &geo_.best_synthetic }
	};
	for ( const GsExp& e : exps )
	{
	    const QString fn = dir + QString::fromLatin1( e.fn );
	    if ( GeoDevInv::writeF32( fn, *e.d, gerr ) )
		glines << QStringLiteral("f32: %1 (%2 floats)").arg(fn).arg(e.d->size());
	    else
	    {
		gok = false;
		glines << QStringLiteral("f32 写出失败: %1").arg(gerr);
	    }
	}
	const QString gp1 = dir + QStringLiteral("/geostat_mean_section.png");
	const QString gp2 = dir + QStringLiteral("/geostat_std_section.png");
	const QString gp3 = dir + QStringLiteral("/geostat_sandprob_section.png");
	const QString gp4 = dir + QStringLiteral("/geostat_p50_section.png");
	if ( renderSection( geo_.grid, geo_.mean_ai ).save(gp1) )
	    glines << QStringLiteral("png: %1").arg(gp1);
	if ( renderSection( geo_.grid, geo_.std_ai ).save(gp2) )
	    glines << QStringLiteral("png: %1").arg(gp2);
	if ( renderSection( geo_.grid, geo_.sand_prob ).save(gp3) )
	    glines << QStringLiteral("png: %1").arg(gp3);
	if ( renderSection( geo_.grid, geo_.p50 ).save(gp4) )
	    glines << QStringLiteral("png: %1").arg(gp4);
	if ( geo_.prop_mean.size()==geo_.grid.total() &&
	     geo_.prop_std.size()==geo_.grid.total() )
	{
	    const QString ppm = dir + QStringLiteral("/geostat_prop_mean.f32");
	    const QString pps = dir + QStringLiteral("/geostat_prop_std.f32");
	    if ( GeoDevInv::writeF32( ppm, geo_.prop_mean, gerr ) )
		glines << QStringLiteral("f32: %1 (%2 floats)")
			  .arg(ppm).arg(geo_.prop_mean.size());
	    else
	    {
		gok = false;
		glines << QStringLiteral("f32 写出失败: %1").arg(gerr);
	    }
	    if ( GeoDevInv::writeF32( pps, geo_.prop_std, gerr ) )
		glines << QStringLiteral("f32: %1 (%2 floats)")
			  .arg(pps).arg(geo_.prop_std.size());
	    else
	    {
		gok = false;
		glines << QStringLiteral("f32 写出失败: %1").arg(gerr);
	    }
	    const QString pp1 = dir +
		QStringLiteral("/geostat_prop_mean_section.png");
	    const QString pp2 = dir +
		QStringLiteral("/geostat_prop_std_section.png");
	    if ( renderSection( geo_.grid, geo_.prop_mean ).save(pp1) )
		glines << QStringLiteral("png: %1").arg(pp1);
	    if ( renderSection( geo_.grid, geo_.prop_std ).save(pp2) )
		glines << QStringLiteral("png: %1").arg(pp2);
	}
	QString report;
	report += QStringLiteral("GeoDevInv 地质统计学反演成果报告\n");
	report += QStringLiteral("====================================\n\n");
	if ( !lastTieReport_.isEmpty() )
	    report += lastTieReport_ + QStringLiteral("\n");
	if ( !lastLfReport_.isEmpty() )
	    report += lastLfReport_ + QStringLiteral("\n");
	if ( !lastInvReport_.isEmpty() )
	    report += lastInvReport_ + QStringLiteral("\n");
	if ( !lastWriteReport_.isEmpty() )
	    report += QStringLiteral("写入工区：\n") + lastWriteReport_ + QStringLiteral("\n");
	report += QStringLiteral("\n数据布局：geostat_mean_ai/std_ai/p10/p50/p90/sandprob/best_ai 等为 float32，"
				 "道序 inline 外层、crossline 内层，每道 z 连续；目的层外为 NaN。\n");
	report += QStringLiteral("网格：inline %1..%2 step %3 (%4)，"
				 "xline %5..%6 step %7 (%8)，t0=%9 s，dt=%10 s，nz=%11\n")
		    .arg( geo_.grid.inl0 ).arg( geo_.grid.inl1 )
		    .arg( geo_.grid.inlstep ).arg( geo_.grid.ninl() )
		    .arg( geo_.grid.crl0 ).arg( geo_.grid.crl1 )
		    .arg( geo_.grid.crlstep ).arg( geo_.grid.ncrl() )
		    .arg( geo_.grid.t0, 0, 'f', 3 )
		    .arg( geo_.grid.dt, 0, 'f', 5 )
		    .arg( geo_.grid.nz );
	const QString grfn = dir + QStringLiteral("/geostat_report.txt");
	QFile grf( grfn );
	if ( grf.open(QIODevice::WriteOnly) )
	{
	    grf.write( report.toUtf8() );
	    grf.close();
	    glines << QStringLiteral("report: %1").arg(grfn);
	}
	lastExportReport_ = glines.join( QStringLiteral("\n") );
	logMsg( QStringLiteral("导出成果：\n") + lastExportReport_ );
	if ( interactive )
	    QMessageBox::information( this, QStringLiteral("导出成果"),
		gok ? QStringLiteral("地质统计学反演成果已导出到：\n%1\n\n%2")
		       .arg( dir ).arg( lastExportReport_ )
		    : QStringLiteral("导出部分失败：\n%1").arg( lastExportReport_ ) );
	return;
    }

    QString err;
    QStringList lines;
    bool ok = true;
    const QString aiFn = dir + QStringLiteral("/inv_ai.f32");
    const QString rFn = dir + QStringLiteral("/inv_vpvs.f32");
    if ( GeoDevInv::writeF32( aiFn, res_.ai, err ) )
	lines << QStringLiteral("f32: %1 (%2 floats)").arg(aiFn).arg(res_.ai.size());
    else
    {
	ok = false;
	lines << QStringLiteral("f32 写出失败: %1").arg(err);
    }
    if ( !res_.is_bli )
    {
	if ( GeoDevInv::writeF32( rFn, res_.vpvs, err ) )
	    lines << QStringLiteral("f32: %1 (%2 floats)").arg(rFn).arg(res_.vpvs.size());
	else
	{
	    ok = false;
	    lines << QStringLiteral("f32 写出失败: %1").arg(err);
	}
    }
    else
    {
	const QString rsfn = dir + QStringLiteral("/inv_residual.f32");
	const QString syfn = dir + QStringLiteral("/inv_synthetic.f32");
	const QString rlfn = dir + QStringLiteral("/inv_relai.f32");
	if ( GeoDevInv::writeF32( rsfn, res_.residual, err ) )
	    lines << QStringLiteral("f32: %1 (%2 floats)").arg(rsfn).arg(res_.residual.size());
	else
	{
	    ok = false;
	    lines << QStringLiteral("f32 写出失败: %1").arg(err);
	}
	if ( GeoDevInv::writeF32( syfn, res_.synthetic, err ) )
	    lines << QStringLiteral("f32: %1 (%2 floats)").arg(syfn).arg(res_.synthetic.size());
	else
	{
	    ok = false;
	    lines << QStringLiteral("f32 写出失败: %1").arg(err);
	}
	if ( GeoDevInv::writeF32( rlfn, res_.rel_ai, err ) )
	    lines << QStringLiteral("f32: %1 (%2 floats)").arg(rlfn).arg(res_.rel_ai.size());
	else
	{
	    ok = false;
	    lines << QStringLiteral("f32 写出失败: %1").arg(err);
	}
    }

    const QString pngAI = dir + QStringLiteral("/inv_ai_section.png");
    const QString pngR = dir + QStringLiteral("/inv_vpvs_section.png");
    const QString pngT = dir + QStringLiteral("/inv_welltie.png");
    if ( renderSection( res_.grid, res_.ai ).save(pngAI) )
	lines << QStringLiteral("png: %1").arg(pngAI);
    if ( !res_.is_bli )
    {
	if ( renderSection( res_.grid, res_.vpvs ).save(pngR) )
	    lines << QStringLiteral("png: %1").arg(pngR);
    }
    else
    {
	const QString pngRes = dir + QStringLiteral("/inv_residual_section.png");
	const QString pngSyn = dir + QStringLiteral("/inv_synthetic_section.png");
	const QString pngRel = dir + QStringLiteral("/inv_relai_section.png");
	if ( renderSection( res_.grid, res_.residual ).save(pngRes) )
	    lines << QStringLiteral("png: %1").arg(pngRes);
	if ( renderSection( res_.grid, res_.synthetic ).save(pngSyn) )
	    lines << QStringLiteral("png: %1").arg(pngSyn);
	if ( renderSection( res_.grid, res_.rel_ai ).save(pngRel) )
	    lines << QStringLiteral("png: %1").arg(pngRel);
    }
    if ( tie_.ok && renderTie().save(pngT) )
	lines << QStringLiteral("png: %1").arg(pngT);

    QString report;
    report += QStringLiteral("GeoDevInv 反演成果报告\n");
    report += QStringLiteral("====================================\n\n");
    if ( !lastTieReport_.isEmpty() )
	report += lastTieReport_ + QStringLiteral("\n");
    if ( !lastLfReport_.isEmpty() )
	report += lastLfReport_ + QStringLiteral("\n");
    if ( !lastInvReport_.isEmpty() )
	report += lastInvReport_ + QStringLiteral("\n");
    if ( !lastWriteReport_.isEmpty() )
	report += QStringLiteral("写入工区：\n") + lastWriteReport_ + QStringLiteral("\n");
    report += res_.is_bli
	? QStringLiteral("\n数据布局：inv_ai.f32 / inv_residual.f32 / inv_synthetic.f32 / "
			 "inv_relai.f32 为 float32，道序 inline 外层、crossline 内层，"
			 "每道 z 连续；\n")
	: QStringLiteral("\n数据布局：inv_ai.f32 / inv_vpvs.f32 为 float32，"
			 "道序 inline 外层、crossline 内层，每道 z 连续；\n");
    report += QStringLiteral("网格：inline %1..%2 step %3 (%4)，"
			     "xline %5..%6 step %7 (%8)，t0=%9 s，dt=%10 s，nz=%11\n")
		.arg( res_.grid.inl0 ).arg( res_.grid.inl1 )
		.arg( res_.grid.inlstep ).arg( res_.grid.ninl() )
		.arg( res_.grid.crl0 ).arg( res_.grid.crl1 )
		.arg( res_.grid.crlstep ).arg( res_.grid.ncrl() )
		.arg( res_.grid.t0, 0, 'f', 3 )
		.arg( res_.grid.dt, 0, 'f', 5 )
		.arg( res_.grid.nz );
    const QString rfn = dir + QStringLiteral("/inv_report.txt");
    QFile rf( rfn );
    if ( rf.open(QIODevice::WriteOnly) )
    {
	rf.write( report.toUtf8() );
	rf.close();
	lines << QStringLiteral("report: %1").arg(rfn);
    }
    lastExportReport_ = lines.join( QStringLiteral("\n") );
    logMsg( QStringLiteral("导出成果：\n") + lastExportReport_ );
    if ( interactive )
	QMessageBox::information( this, QStringLiteral("导出成果"),
	    ok ? QStringLiteral("反演成果已导出到：\n%1\n\n%2")
			.arg( dir ).arg( lastExportReport_ )
	       : QStringLiteral("导出部分失败：\n%1").arg( lastExportReport_ ) );
}


void uiGeoDevKitInvDlg::updatePreview()
{
    if ( !scene_ || !figcombo_ )
	return;
    const int idx = figcombo_->currentIndex();
    QImage img;
    if ( geo_.ok && idx==6 && !geo_.mean_ai.empty() )
	img = renderSection( geo_.grid, geo_.mean_ai );
    else if ( geo_.ok && idx==7 && !geo_.std_ai.empty() )
	img = renderSection( geo_.grid, geo_.std_ai );
    else if ( geo_.ok && idx==8 && !geo_.sand_prob.empty() )
	img = renderSection( geo_.grid, geo_.sand_prob );
    else if ( geo_.ok && idx==9 && !geo_.prop_mean.empty() )
	img = renderSection( geo_.grid, geo_.prop_mean );
    else if ( geo_.ok && idx==10 && !geo_.prop_std.empty() )
	img = renderSection( geo_.grid, geo_.prop_std );
    else if ( idx==2 && tie_.ok )
	img = renderTie();
    else if ( res_.ok && res_.is_bli && idx==3 && !res_.residual.empty() )
	img = renderSection( res_.grid, res_.residual );
    else if ( res_.ok && res_.is_bli && idx==4 && !res_.synthetic.empty() )
	img = renderSection( res_.grid, res_.synthetic );
    else if ( res_.ok && res_.is_bli && idx==5 && !res_.rel_ai.empty() )
	img = renderSection( res_.grid, res_.rel_ai );
    else if ( res_.ok && idx==1 )
	img = renderSection( res_.grid, res_.vpvs );
    else if ( res_.ok )
	img = renderSection( res_.grid, res_.ai );
    else if ( tie_.ok )
	img = renderTie();
    if ( img.isNull() )
	return;
    scene_->clear();
    pixitem_ = scene_->addPixmap( QPixmap::fromImage(img) );
    view_->fitInView( pixitem_, Qt::KeepAspectRatio );
}


QImage uiGeoDevKitInvDlg::renderSection( const GeoDevInv::Grid3D& grid,
					 const std::vector<float>& data ) const
{
    if ( grid.ninl()<1 || grid.ncrl()<1 || grid.nz<1 ||
	 data.size()!=grid.total() )
	return QImage();
    const int ninl = grid.ninl();
    const int ncrl = grid.ncrl();
    const int nz = grid.nz;
    int il = ninl/2;
    if ( tie_.ok && tie_.inl>=grid.inl0 && tie_.inl<=grid.inl1 )
    {
	const int di = tie_.inl - grid.inl0;
	if ( di%grid.inlstep==0 )
	{
	    const int candidate = di/grid.inlstep;
	    if ( candidate>=0 && candidate<ninl )
		il = candidate;
	}
    }
    const size_t base = (size_t)il*(size_t)ncrl*(size_t)nz;
    std::vector<float> slice( (size_t)ncrl*nz );
    for ( int ic=0; ic<ncrl; ic++ )
    {
	const float* src = &data[ base + (size_t)ic*(size_t)nz ];
	for ( int k=0; k<nz; k++ )
	    slice[(size_t)ic*nz + k] = src[k];
    }
    std::vector<float> sorted;
    sorted.reserve( slice.size() );
    for ( float v : slice )
	if ( std::isfinite(v) )
	    sorted.push_back( v );
    if ( sorted.empty() )
	return QImage();
    std::sort( sorted.begin(), sorted.end() );
    const size_t ns = sorted.size();
    double lo = sorted[ (size_t)(0.02*(double)(ns-1)) ];
    double hi = sorted[ (size_t)(0.98*(double)(ns-1)) ];
    if ( hi<=lo )
	hi = lo + 1.0;

    // 剖面道数/样点数较少时按块放大，导出的 PNG 才便于查看
    const int sx = std::max( 1, 720/ncrl );
    const int sy = std::max( 1, 420/nz );
    QImage img( ncrl*sx, nz*sy, QImage::Format_RGB32 );
    for ( int ic=0; ic<ncrl; ic++ )
    {
	for ( int k=0; k<nz; k++ )
	{
	    const float fv = slice[(size_t)ic*nz + k];
	    QRgb col;
	    if ( std::isfinite(fv) )
	    {
		const double v = ( (double)fv - lo )/(hi-lo);
		col = rainbowColor( v );
	    }
	    else
		col = qRgb( 18, 22, 28 );	// 无数据置空
	    for ( int dy=0; dy<sy; dy++ )
	    {
		QRgb* line = (QRgb*)img.scanLine( k*sy + dy );
		for ( int dx=0; dx<sx; dx++ )
		    line[ ic*sx + dx ] = col;
	    }
	}
    }
    return img;
}


QImage uiGeoDevKitInvDlg::renderTie() const
{
    if ( !tie_.ok || tie_.ai.empty() )
	return QImage();
    const int W = 1040, H = 660;
    QImage img( W, H, QImage::Format_RGB32 );
    img.fill( QColor(250,251,253) );
    QPainter p( &img );
    p.setRenderHint( QPainter::Antialiasing, true );
    p.setPen( QColor(30,45,65) );
    QFont f = p.font();
    f.setPointSize( 11 );
    f.setBold( true );
    p.setFont( f );
    p.drawText( 20, 26, QStringLiteral(
	"井震标定  %1   |   相关系数 %2   时移 %3 ms   主频 %4 Hz   子波 %5 点" )
	.arg( tie_.name )
	.arg( tie_.corr, 0, 'f', 3 )
	.arg( tie_.shift_ms, 0, 'f', 2 )
	.arg( tie_.peak_freq, 0, 'f', 1 )
	.arg( (int)tie_.wavelet.size() ) );
    f.setBold( false );
    f.setPointSize( 9 );
    p.setFont( f );

    const int nz = (int)tie_.ai.size();
    const int top = 44, bot = 620;
    const double plotH = (double)(bot-top);

    auto yOf = [&]( int k ) { return (double)top + plotH*(double)k/std::max(1,nz-1); };
    auto drawFrame = [&]( int x, int w, const QString& title )
    {
	p.setPen( QPen(QColor(120,135,150),1) );
	p.drawRect( x, top, w, bot-top );
	p.setPen( QColor(30,45,65) );
	p.drawText( x, top-8, title );
    };

    //---- panel 1: AI log ------------------------------------------------
    {
	const int x = 24, w = 260;
	drawFrame( x, w, QStringLiteral("测井 P 波阻抗 AI") );
	double lo = 1e30, hi = -1e30;
	for ( float v : tie_.ai ) { lo = std::min(lo,(double)v); hi = std::max(hi,(double)v); }
	if ( hi<=lo ) hi = lo+1.0;
	p.setPen( QPen(QColor(25,95,190),2) );
	QPolygonF poly;
	for ( int k=0; k<nz; k++ )
	{
	    const double xx = x + ( (double)tie_.ai[k]-lo )/(hi-lo)*w;
	    poly << QPointF( xx, yOf(k) );
	}
	p.drawPolyline( poly );
	p.setPen( QColor(60,75,95) );
	p.drawText( x+4, bot+16, QStringLiteral("%1e6").arg(lo/1e6,0,'f',2) );
	p.drawText( x+w-48, bot+16, QStringLiteral("%1e6").arg(hi/1e6,0,'f',2) );
    }

    //---- panel 2: seismic vs synthetic ----------------------------------
    {
	const int x = 320, w = 380;
	drawFrame( x, w, QStringLiteral("井旁地震道 (黑) / 合成记录 (红)") );
	double mx = 1e-12;
	for ( int k=0; k<nz; k++ )
	{
	    mx = std::max( mx, (double)std::fabs(tie_.seis[k]) );
	    mx = std::max( mx, (double)std::fabs(tie_.syn[k]) );
	}
	const double xm = x + w/2.0, half = w/2.0 - 12.0;
	auto drawTrace = [&]( const std::vector<float>& v, const QColor& col )
	{
	    p.setPen( QPen(col,1.4) );
	    QPolygonF poly;
	    for ( int k=0; k<nz; k++ )
		poly << QPointF( xm + (double)v[k]/mx*half, yOf(k) );
	    p.drawPolyline( poly );
	};
	drawTrace( tie_.seis, QColor(20,25,30) );
	drawTrace( tie_.syn, QColor(205,45,45) );
	p.setPen( QPen(QColor(190,200,210),1,Qt::DashLine) );
	p.drawLine( (int)xm, top, (int)xm, bot );
    }

    //---- panel 3: wavelet -----------------------------------------------
    {
	const int x = 740, w = 270;
	drawFrame( x, w, QStringLiteral("提取的复合子波") );
	const int L = (int)tie_.wavelet.size();
	double mx = 1e-12;
	for ( float v : tie_.wavelet ) mx = std::max( mx, (double)std::fabs(v) );
	const double xm = x + w/2.0, half = w/2.0 - 12.0;
	p.setPen( QPen(QColor(190,200,210),1) );
	p.drawLine( (int)xm, top, (int)xm, bot );
	p.setPen( QPen(QColor(20,120,95),2) );
	QPolygonF poly;
	for ( int j=0; j<L; j++ )
	{
	    const double yy = top + plotH*(double)j/std::max(1,L-1);
	    poly << QPointF( xm + (double)tie_.wavelet[j]/mx*half, yy );
	}
	p.drawPolyline( poly );
    }

    //---- bottom info ----------------------------------------------------
    p.setPen( QColor(60,75,95) );
    p.drawText( 24, H-14, QStringLiteral(
	"标定窗 %1 ~ %2 s  dt=%3 ms  %4 样点   测井曲线：%5" )
	.arg( tie_.time.empty() ? 0.f : tie_.time.front(), 0, 'f', 3 )
	.arg( tie_.time.empty() ? 0.f : tie_.time.back(), 0, 'f', 3 )
	.arg( tie_.dt*1000.f, 0, 'f', 2 )
	.arg( nz )
	.arg( tie_.logsFound.join(QStringLiteral(", ")) ) );
    p.end();
    return img;
}


void uiGeoDevKitInvDlg::runDemoSteps( const QString& dir )
{
    // 操作手册分步截图：按 ①→②→③→④ 真实跑一遍（稀疏网格加速），
    // 每一步滚动左侧分组到可见位置并抓整窗，供手册逐步骤配图。
    // 与 *_AUTO 验收互不干扰；不弹任何模态对话框。
    QDir().mkpath( dir );
    int istep = 0;
    auto shot = [&]( const QString& name )
    {
	++istep;
	logMsg( QStringLiteral("【步骤 %1】%2").arg(istep).arg(name) );
	QApplication::processEvents();
	QApplication::sendPostedEvents();
	if ( leftscroll_ )
	    QApplication::processEvents();
	const QString fn = dir + QStringLiteral("/steps_%1_%2.png")
			 .arg(istep,2,10,QLatin1Char('0')).arg(name);
	grab().save( fn );
	logMsg( QStringLiteral("        已保存截图：%1").arg(fn) );
    };
    auto scrollTo = [&]( QWidget* w )
    {
	if ( leftscroll_ && w )
	{
	    leftscroll_->ensureWidgetVisible( w, 0, 0 );
	    QApplication::processEvents();
	}
    };

    logMsg( QStringLiteral("===== 操作手册分步截图开始 =====") );

    // 01 打开对话框（顶部：流程标题 + ① 参数区）
    scrollTo( grpTie_ );
    shot( QStringLiteral("01_打开对话框") );

    // 环境覆盖：与 runAuto 相同的参数注入，便于脚本复现
    {
	const QByteArray we = qgetenv("OD_GEODEVKIT_INV_WELL");
	if ( !we.isEmpty() )
	{
	    const QString w = QString::fromLocal8Bit(we.constData());
	    for ( int i=0; i<wellcombo_->count(); i++ )
		if ( wellcombo_->itemText(i)==w )
		{ wellcombo_->setCurrentIndex(i); break; }
	}
	const QByteArray se = qgetenv("OD_GEODEVKIT_INV_SEIS");
	if ( !se.isEmpty() )
	{
	    const QString s = QString::fromLocal8Bit(se.constData());
	    for ( int i=0; i<seicombo_->count(); i++ )
		if ( seicombo_->itemText(i)==s || seicombo_->itemData(i).toString()==s )
		{ seicombo_->setCurrentIndex(i); break; }
	}
	const QByteArray gridenv = qgetenv("OD_GEODEVKIT_INV_GRID");
	if ( !gridenv.isEmpty() )
	{
	    QVector<double> g;
	    if ( parseNums(QString::fromLocal8Bit(gridenv.constData()),g) && g.size()>=8 )
	    {
		inlrngfld_->setText( QStringLiteral("%1:%2:%3")
		    .arg((int)g[0]).arg((int)g[1]).arg((int)g[2]) );
		crlrngfld_->setText( QStringLiteral("%1:%2:%3")
		    .arg((int)g[3]).arg((int)g[4]).arg((int)g[5]) );
		trngfld_->setText( QStringLiteral("%1:%2")
		    .arg(g[6],0,'f',3).arg(g[7],0,'f',3) );
	    }
	}
	const QByteArray algenv = qgetenv("OD_GEODEVKIT_INV_ALG");
	if ( !algenv.isEmpty() )
	{
	    const QString a = QString::fromLatin1(algenv).trimmed().toLower();
	    if ( a==QStringLiteral("bli")||a==QStringLiteral("bayes")||a==QStringLiteral("bayesian") )
		algcombo_->setCurrentIndex(2);
	    else if ( a==QStringLiteral("geostat")||a==QStringLiteral("statmod")||
		      a==QStringLiteral("gs")||a==QStringLiteral("gstat") )
		algcombo_->setCurrentIndex(3);
	    else if ( a==QStringLiteral("wiener") ) algcombo_->setCurrentIndex(1);
	    else algcombo_->setCurrentIndex(0);
	}
	const QByteArray pr = qgetenv("OD_GEODEVKIT_INV_PREFIX");
	if ( !pr.isEmpty() ) prefixfld_->setText( QString::fromLocal8Bit(pr.constData()) );
	const QByteArray ai = qgetenv("OD_GEODEVKIT_INV_AISTD");
	if ( !ai.isEmpty() ) aistdfld_->setValue( ai.toDouble() );
	const QByteArray np = qgetenv("OD_GEODEVKIT_INV_NOISEPCT");
	if ( !np.isEmpty() ) noisepctfld_->setValue( np.toDouble() );
	const QByteArray cd = qgetenv("OD_GEODEVKIT_INV_CORRDIST");
	if ( !cd.isEmpty() ) corrdistfld_->setValue( cd.toDouble() );
	if ( qgetenv("OD_GEODEVKIT_INV_GS_MCMC")=="1" ) gs_mcmcchk_->setChecked(true);
	const QByteArray mi = qgetenv("OD_GEODEVKIT_INV_GS_MC_ITERS");
	if ( !mi.isEmpty() ) gs_mciters_->setValue( mi.toInt() );
	const QByteArray mp = qgetenv("OD_GEODEVKIT_INV_GS_MC_PROPS");
	if ( !mp.isEmpty() ) gs_mcprop_->setValue( mp.toInt() );
	const QByteArray nr = qgetenv("OD_GEODEVKIT_INV_GS_NREAL");
	if ( !nr.isEmpty() ) gs_nreal_->setValue( nr.toInt() );
	const QByteArray pd = qgetenv("OD_GEODEVKIT_INV_GS_PDF");
	if ( !pd.isEmpty() ) gs_pdfchk_->setChecked( pd=="1" );
	const QByteArray ph = qgetenv("OD_GEODEVKIT_INV_GS_PHASE");
	if ( !ph.isEmpty() ) gs_phasechk_->setChecked( ph!="0" );
	const QByteArray pi = qgetenv("OD_GEODEVKIT_INV_GS_PDFITERS");
	if ( !pi.isEmpty() ) gs_pdfiters_->setValue( pi.toInt() );
	const QByteArray pv = qgetenv("OD_GEODEVKIT_INV_GS_PROP");
	if ( !pv.isEmpty() )
	{
	    const QString p = QString::fromLatin1(pv).trimmed().toLower();
	    if ( p==QStringLiteral("vp") ) gs_prop_->setCurrentIndex(1);
	    else if ( p==QStringLiteral("density")||p==QStringLiteral("rho") ) gs_prop_->setCurrentIndex(2);
	    else if ( p==QStringLiteral("vs") ) gs_prop_->setCurrentIndex(3);
	    else if ( p==QStringLiteral("vpvs") ) gs_prop_->setCurrentIndex(4);
	}
	const QByteArray wv = qgetenv("OD_GEODEVKIT_INV_WVLT");
	if ( !wv.isEmpty() && wavcombo_ )
	{
	    const QString ws = QString::fromLocal8Bit(wv.constData()).trimmed();
	    for ( int i=1; i<wavcombo_->count(); i++ )
		if ( wavcombo_->itemText(i).contains(ws,Qt::CaseInsensitive) )
		{ wavcombo_->setCurrentIndex(i); break; }
	}
	updateAlgVisibility();
    }

    // 02 ① 井震标定与子波提取参数
    scrollTo( grpTie_ );
    shot( QStringLiteral("02_井震标定参数") );

    // 03 运行标定后（日志 + 标定曲线预览 idx=2）
    runTie();
    if ( tie_.ok )
    {
	figcombo_->setCurrentIndex( 2 );
	updatePreview();
    }
    scrollTo( grpTie_ );
    shot( QStringLiteral("03_井震标定结果") );

    // 04 ② 井控低频模型参数
    scrollTo( grpLowFreq_ );
    shot( QStringLiteral("04_低频模型参数") );

    // 05 运行低频模型后
    runLowFreq();
    scrollTo( grpLowFreq_ );
    shot( QStringLiteral("05_低频模型结果") );

    // 06 ③ 反演计算参数（算法下拉）
    scrollTo( grpInv_ );
    shot( QStringLiteral("06_反演算法选择") );

    // 07 ③B BLI 参数
    scrollTo( grpBLI_ );
    shot( QStringLiteral("07_BLI参数") );

    // 08 ③C GeoStat 参数
    scrollTo( grpGeoStat_ );
    shot( QStringLiteral("08_GeoStat参数") );

    // 09 运行反演后（成果预览 idx=0 AI）
    runInversion();
    figcombo_->setCurrentIndex(0);
    updatePreview();
    scrollTo( grpInv_ );
    shot( QStringLiteral("09_反演完成AI剖面") );

    // 10-12 GeoStat 多图预览（若有）
    if ( geo_.ok )
    {
	figcombo_->setCurrentIndex(6); updatePreview();
	shot( QStringLiteral("10_GeoStat平均AI") );
	figcombo_->setCurrentIndex(8); updatePreview();
	shot( QStringLiteral("11_GeoStat砂体概率") );
	if ( !geo_.prop_mean.empty() )
	{
	    figcombo_->setCurrentIndex(9); updatePreview();
	    shot( QStringLiteral("12_GeoStat协模拟属性") );
	}
    }

    // 13 导出成果（非交互，不弹保存框）
    if ( res_.ok || geo_.ok )
    {
	lastExportReport_.clear();
	exportResults( false );
    }
    scrollTo( grpOut_ );
    shot( QStringLiteral("13_成果输出") );

    // 写回（可选，脚本 env=1 时）
    if ( (res_.ok||geo_.ok) && qgetenv("OD_GEODEVKIT_INV_WRITE")=="1" )
	writeToSurvey();
    shot( QStringLiteral("14_写入工区") );

    // 步骤清单
    QByteArray txt;
    txt += "well=" + currentWellName().toUtf8() + "\n";
    txt += "seis=" + seicombo_->currentText().toUtf8() + "\n";
    txt += "tie_ok=" + QByteArray::number(tie_.ok?1:0) + "\n";
    txt += "lf_ok=" + QByteArray::number(lf_.ok?1:0) + "\n";
    txt += "inv_ok=" + QByteArray::number((res_.ok||geo_.ok)?1:0) + "\n";
    txt += "geostat_ok=" + QByteArray::number(geo_.ok?1:0) + "\n";
    txt += "steps=" + QByteArray::number(istep) + "\n";
    QFile rep( dir + QStringLiteral("/steps_report.txt") );
    if ( rep.open(QIODevice::WriteOnly) ) { rep.write(txt); rep.close(); }
    QFile done( dir + QStringLiteral("/steps_done.txt") );
    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QTextStream ts( &done );
	ts << QStringLiteral("ok=1\nsteps=%1\n").arg(istep);
    }
    logMsg( QStringLiteral("===== 分步截图完成：%1 张 =====").arg(istep) );
}


void uiGeoDevKitInvDlg::runAuto( const QString& dir )
{
    autoDir_ = dir;
    QDir().mkpath( dir );
    logMsg( QStringLiteral("[自动验收] 输出目录：%1").arg(dir) );

    // numeric overrides
    struct EnvSpin { const char* env; QSpinBox* w; };
    const EnvSpin spins[] = {
	{ "OD_GEODEVKIT_INV_WLEN",	wlenfld_ },
	{ "OD_GEODEVKIT_INV_MAXLAG",	maxlagfld_ },
	{ "OD_GEODEVKIT_INV_NITER",	niterfld_ }
    };
    for ( const EnvSpin& e : spins )
    {
	const QByteArray v = qgetenv( e.env );
	if ( !v.isEmpty() ) e.w->setValue( v.toInt() );
    }
    struct EnvDSpin { const char* env; QDoubleSpinBox* w; };
    const EnvDSpin dspins[] = {
	{ "OD_GEODEVKIT_INV_DAMP",	dampfld_ },
	{ "OD_GEODEVKIT_INV_SMOOTH",	smoothfld_ },
	{ "OD_GEODEVKIT_INV_IDW",	idwfld_ },
	{ "OD_GEODEVKIT_INV_NOISE",	noisefld_ }
    };
    for ( const EnvDSpin& e : dspins )
    {
	const QByteArray v = qgetenv( e.env );
	if ( !v.isEmpty() ) e.w->setValue( v.toDouble() );
    }
    const QByteArray gridenv = qgetenv( "OD_GEODEVKIT_INV_GRID" );
    if ( !gridenv.isEmpty() )
    {
	QVector<double> g;
	if ( parseNums( QString::fromLocal8Bit(gridenv.constData()), g ) &&
	     g.size()>=8 )
	{
	    inlrngfld_->setText( QStringLiteral("%1:%2:%3")
		.arg((int)g[0]).arg((int)g[1]).arg((int)g[2]) );
	    crlrngfld_->setText( QStringLiteral("%1:%2:%3")
		.arg((int)g[3]).arg((int)g[4]).arg((int)g[5]) );
	    trngfld_->setText( QStringLiteral("%1:%2")
		.arg(g[6], 0, 'f', 3).arg(g[7], 0, 'f', 3) );
	}
    }

    // 反演算法 / BLI 参数 / 前缀 / 输出选择
    const QByteArray algenv = qgetenv( "OD_GEODEVKIT_INV_ALG" );
    if ( !algenv.isEmpty() )
    {
	const QString a = QString::fromLatin1( algenv ).trimmed().toLower();
	if ( a=="bli" || a=="bayes" || a=="bayesian" )
	    algcombo_->setCurrentIndex( 2 );
	else if ( a=="geostat" || a=="statmod" || a=="gs" || a=="gstat" )
	    algcombo_->setCurrentIndex( 3 );
	else if ( a=="wiener" )
	    algcombo_->setCurrentIndex( 1 );
	else
	    algcombo_->setCurrentIndex( 0 );
    }
    const QByteArray prefenv = qgetenv( "OD_GEODEVKIT_INV_PREFIX" );
    if ( !prefenv.isEmpty() )
	prefixfld_->setText( QString::fromLocal8Bit( prefenv.constData() ) );
    const QByteArray trendenv = qgetenv( "OD_GEODEVKIT_INV_TREND" );
    if ( !trendenv.isEmpty() )
    {
	const QString ts = QString::fromLocal8Bit(
				trendenv.constData() ).trimmed();
	if ( ts.compare(QStringLiteral("well"),Qt::CaseInsensitive)==0 )
	    trendcombo_->setCurrentIndex( 0 );
	else
	{
	    for ( int i=0; i<trendcubecombo_->count(); i++ )
	    {
		if ( trendcubecombo_->itemText(i).contains(ts,Qt::CaseInsensitive) ||
		     trendcubecombo_->itemData(i).toString()==ts )
		{
		    trendcubecombo_->setCurrentIndex( i );
		    trendcombo_->setCurrentIndex( 1 );
		    break;
		}
	    }
	}
    }
    struct EnvBLI { const char* env; QDoubleSpinBox* w; };
    const EnvBLI blispins[] = {
	{ "OD_GEODEVKIT_INV_AISTD",	aistdfld_ },
	{ "OD_GEODEVKIT_INV_CORRDIST",	corrdistfld_ },
	{ "OD_GEODEVKIT_INV_NOISEPCT",	noisepctfld_ },
	{ "OD_GEODEVKIT_INV_CUTOFF",	cutofffld_ }
    };
    for ( const EnvBLI& e : blispins )
    {
	const QByteArray v = qgetenv( e.env );
	if ( !v.isEmpty() ) e.w->setValue( v.toDouble() );
    }
    if ( filterchk_ )
	filterchk_->setChecked( qgetenv("OD_GEODEVKIT_INV_FILTER")=="1" );
    if ( preservechk_ )
	preservechk_->setChecked( qgetenv("OD_GEODEVKIT_INV_PRESERVE")=="1" );
    {
	// 地质统计学参数
	auto envd = []( const char* e, double& out )
	{
	    const QByteArray v = qgetenv( e );
	    if ( !v.isEmpty() ) out = v.toDouble();
	};
	double dv = 0.0;
	dv = gs_vrange_->value(); envd( "OD_GEODEVKIT_INV_GS_VRANGE", dv );
	gs_vrange_->setValue( dv );
	dv = gs_ilrange_->value(); envd( "OD_GEODEVKIT_INV_GS_INLRANGE", dv );
	gs_ilrange_->setValue( dv );
	dv = gs_crlrange_->value(); envd( "OD_GEODEVKIT_INV_GS_CRLRANGE", dv );
	gs_crlrange_->setValue( dv );
	dv = gs_expf_->value(); envd( "OD_GEODEVKIT_INV_GS_EXPF", dv );
	gs_expf_->setValue( dv );
	dv = gs_nugget_->value(); envd( "OD_GEODEVKIT_INV_GS_NUGGET", dv );
	gs_nugget_->setValue( dv );
	dv = gs_cutoff_->value(); envd( "OD_GEODEVKIT_INV_GS_SANDCUT", dv );
	gs_cutoff_->setValue( dv );
	dv = gs_top_->value(); envd( "OD_GEODEVKIT_INV_GS_TOP", dv );
	gs_top_->setValue( dv );
	dv = gs_base_->value(); envd( "OD_GEODEVKIT_INV_GS_BASE", dv );
	gs_base_->setValue( dv );
	dv = gs_aimin_->value(); envd( "OD_GEODEVKIT_INV_GS_AIMIN", dv );
	gs_aimin_->setValue( dv );
	dv = gs_aimax_->value(); envd( "OD_GEODEVKIT_INV_GS_AIMAX", dv );
	gs_aimax_->setValue( dv );
	const QByteArray nrenv = qgetenv( "OD_GEODEVKIT_INV_GS_NREAL" );
	if ( !nrenv.isEmpty() ) gs_nreal_->setValue( nrenv.toInt() );
	const QByteArray seedenv = qgetenv( "OD_GEODEVKIT_INV_GS_SEED" );
	if ( !seedenv.isEmpty() ) gs_seed_->setValue( seedenv.toInt() );
	const QByteArray pdfenv = qgetenv( "OD_GEODEVKIT_INV_GS_PDF" );
	if ( !pdfenv.isEmpty() ) gs_pdfchk_->setChecked( pdfenv=="1" );
	if ( qgetenv("OD_GEODEVKIT_INV_GS_COND")=="0" )
	    gs_condchk_->setChecked( false );
	dv = gs_padtop_->value();
	envd( "OD_GEODEVKIT_INV_GS_PADTOP", dv );
	gs_padtop_->setValue( dv );
	dv = gs_padbase_->value();
	envd( "OD_GEODEVKIT_INV_GS_PADBASE", dv );
	gs_padbase_->setValue( dv );
	const QByteArray phaseenv = qgetenv( "OD_GEODEVKIT_INV_GS_PHASE" );
	if ( !phaseenv.isEmpty() )
	    gs_phasechk_->setChecked( phaseenv!="0" );
	if ( qgetenv("OD_GEODEVKIT_INV_GS_OUTPADS")=="1" )
	    gs_outpadchk_->setChecked( true );
	const QByteArray pdfitenv = qgetenv( "OD_GEODEVKIT_INV_GS_PDFITERS" );
	if ( !pdfitenv.isEmpty() )
	    gs_pdfiters_->setValue( pdfitenv.toInt() );
	const QByteArray propenv = qgetenv( "OD_GEODEVKIT_INV_GS_PROP" );
	if ( !propenv.isEmpty() )
	{
	    const QString pv = QString::fromLatin1( propenv ).trimmed().toLower();
	    int pidx = 0;
	    if ( pv==QStringLiteral("vp") ) pidx = 1;
	    else if ( pv==QStringLiteral("rho") || pv==QStringLiteral("density")
		      || pv==QStringLiteral("dens") ) pidx = 2;
	    else if ( pv==QStringLiteral("vs") ) pidx = 3;
	    else if ( pv==QStringLiteral("vpvs") || pv==QStringLiteral("vp/vs") )
		pidx = 4;
	    gs_prop_->setCurrentIndex( pidx );
	}
	// v3 非线性 MCMC 环境变量
	if ( qgetenv("OD_GEODEVKIT_INV_GS_MCMC")=="1" )
	    gs_mcmcchk_->setChecked( true );
	const QByteArray mcit = qgetenv( "OD_GEODEVKIT_INV_GS_MC_ITERS" );
	if ( !mcit.isEmpty() ) gs_mciters_->setValue( mcit.toInt() );
	const QByteArray mcpr = qgetenv( "OD_GEODEVKIT_INV_GS_MC_PROPS" );
	if ( !mcpr.isEmpty() ) gs_mcprop_->setValue( mcpr.toInt() );
	const QByteArray mct0 = qgetenv( "OD_GEODEVKIT_INV_GS_MC_T0" );
	if ( !mct0.isEmpty() ) gs_mct0_->setValue( mct0.toDouble() );
	const QByteArray mct1 = qgetenv( "OD_GEODEVKIT_INV_GS_MC_T1" );
	if ( !mct1.isEmpty() ) gs_mct1_->setValue( mct1.toDouble() );
	const QByteArray mcst = qgetenv( "OD_GEODEVKIT_INV_GS_MC_STEP" );
	if ( !mcst.isEmpty() ) gs_mcstep_->setValue( mcst.toDouble() );
	const QByteArray mcprw = qgetenv( "OD_GEODEVKIT_INV_GS_MC_PRIOR" );
	if ( !mcprw.isEmpty() ) gs_mcprior_->setValue( mcprw.toDouble() );
	const QByteArray mcfc = qgetenv( "OD_GEODEVKIT_INV_GS_MC_FACIES" );
	if ( !mcfc.isEmpty() ) gs_mcfacies_->setValue( mcfc.toDouble() );
	const QByteArray layersenv = qgetenv( "OD_GEODEVKIT_INV_GS_LAYERS" );
	gs_layersOverride_.clear();
	if ( !layersenv.isEmpty() )
	{
	    const QStringList lparts = QString::fromLatin1( layersenv )
		.split( QLatin1Char(';'), Qt::SkipEmptyParts );
	    for ( const QString& lp : lparts )
	    {
		const QStringList ff = lp.split( QLatin1Char(',') );
		if ( ff.size()<2 )
		    continue;
		GeoDevInv::GeoStatLayer gl;
		gl.top_ms = ff[0].trimmed().toFloat();
		gl.base_ms = ff[1].trimmed().toFloat();
		if ( ff.size()>2 ) gl.pad_top_ms = ff[2].trimmed().toFloat();
		if ( ff.size()>3 ) gl.pad_base_ms = ff[3].trimmed().toFloat();
		if ( ff.size()>4 ) gl.sand_ai_cutoff = ff[4].trimmed().toFloat();
		gs_layersOverride_.push_back( gl );
	    }
	}
    }
    {
	const QByteArray outenv = qgetenv( "OD_GEODEVKIT_INV_OUT" );
	if ( !outenv.isEmpty() )
	{
	    const QString outs = QString::fromLatin1( outenv ).toLower();
	    outipchk_->setChecked( outs.contains("ip") || outs.contains("ai") );
	    outreschk_->setChecked( outs.contains("res") );
	    outsynchk_->setChecked( outs.contains("syn") );
	    outrelchk_->setChecked( outs.contains("rel") );
	}
    }
    const QByteArray wvenv = qgetenv( "OD_GEODEVKIT_INV_WVLT" );
    if ( !wvenv.isEmpty() && wavcombo_ )
    {
	const QString ws = QString::fromLocal8Bit(
				wvenv.constData() ).trimmed();
	int wi = -1;
	for ( int i=1; i<wavcombo_->count(); i++ )
	{
	    if ( wavcombo_->itemText(i).contains(ws,Qt::CaseInsensitive) ||
		 wavcombo_->itemData(i).toString()==ws )
	    {
		wi = i;
		break;
	    }
	}
	if ( wi<0 && QFileInfo::exists(ws) )
	{
	    wavcombo_->addItem( QFileInfo(ws).fileName(), ws );
	    wi = wavcombo_->count()-1;
	}
	if ( wi>=0 )
	    wavcombo_->setCurrentIndex( wi );
	logMsg( QStringLiteral("[自动验收] 子波选择：%1").arg(wavcombo_->currentText()) );
    }
    updateAlgVisibility();

    runTie();
    if ( !tie_.ok )
	logMsg( QStringLiteral("[自动验收] 井震标定失败，终止后续步骤") );
    else
    {
	const int algIdx = algcombo_->currentIndex();
	const bool modelMode = algIdx==2 || algIdx==3;
	const bool cubeTrend = trendcombo_->currentData().toString()==
			       QStringLiteral("cube");
	if ( modelMode && cubeTrend )
	{
	    runInversion();	// 趋势来自工区趋势体，无需②低频模型
	}
	else
	{
	    runLowFreq();
	    if ( modelMode || lf_.ok )
		runInversion();
	    else
		logMsg( QStringLiteral("[自动验收] 低频模型失败，跳过反演") );
	}
    }
    if ( (res_.ok || geo_.ok) && qgetenv("OD_GEODEVKIT_INV_WRITE")=="1" )
	writeToSurvey();
    if ( res_.ok || geo_.ok )
	exportResults( false );

    QApplication::processEvents();
    grab().save( dir + QStringLiteral("/inv_dialog.png") );

    //---- machine-readable summary --------------------------------------
    QByteArray txt;
    txt += "well=" + currentWellName().toUtf8() + "\n";
    txt += "seis=" + seicombo_->currentText().toUtf8() + "\n";
    txt += "seis_key=" + currentSeisKey().toUtf8() + "\n";
    txt += "tie_ok=" + QByteArray::number( tie_.ok ? 1 : 0 ) + "\n";
    if ( tie_.ok )
    {
	txt += "tie_corr=" + QByteArray::number( tie_.corr, 'g', 8 ) + "\n";
	txt += "tie_shift_ms=" + QByteArray::number( tie_.shift_ms, 'g', 8 ) + "\n";
	txt += "tie_peak_freq=" + QByteArray::number( tie_.peak_freq, 'g', 8 ) + "\n";
	txt += "tie_wavelet_len=" + QByteArray::number( (int)tie_.wavelet.size() ) + "\n";
	txt += "tie_nz=" + QByteArray::number( (int)tie_.time.size() ) + "\n";
	txt += "tie_dt=" + QByteArray::number( tie_.dt, 'g', 8 ) + "\n";
	txt += "tie_logs=" + tie_.logsFound.join(QStringLiteral("; ")).toUtf8() + "\n";
	txt += "tie_wavelet=";
	for ( size_t i=0; i<tie_.wavelet.size(); i++ )
	{
	    if ( i>0 ) txt += ",";
	    txt += QByteArray::number( tie_.wavelet[i], 'g', 7 );
	}
	txt += "\n";
    }
    txt += "lf_ok=" + QByteArray::number( lf_.ok ? 1 : 0 ) + "\n";
    if ( lf_.ok )
    {
	float lmin=1e30f, lmax=-1e30f, rmin=1e30f, rmax=-1e30f;
	for ( float v : lf_.ln_ai ) { lmin = std::min(lmin,v); lmax = std::max(lmax,v); }
	for ( float v : lf_.vpvs ) { rmin = std::min(rmin,v); rmax = std::max(rmax,v); }
	txt += "lf_lnai_min=" + QByteArray::number( lmin, 'g', 8 ) + "\n";
	txt += "lf_lnai_max=" + QByteArray::number( lmax, 'g', 8 ) + "\n";
	txt += "lf_vpvs_min=" + QByteArray::number( rmin, 'g', 8 ) + "\n";
	txt += "lf_vpvs_max=" + QByteArray::number( rmax, 'g', 8 ) + "\n";
    }
    txt += "inv_ok=" + QByteArray::number(
		(res_.ok || geo_.ok) ? 1 : 0 ) + "\n";
    txt += "geostat_ok=" + QByteArray::number( geo_.ok ? 1 : 0 ) + "\n";
    if ( geo_.ok )
    {
	txt += "gs_alg=GeoStat\n";
	txt += "gs_nreal=" + QByteArray::number( geo_.n_realizations ) + "\n";
	txt += "gs_sand_cutoff=" + QByteArray::number( geo_.sand_cutoff, 'g', 8 ) + "\n";
	txt += "gs_sand_prob_mean=" + QByteArray::number( geo_.sand_prob_mean, 'g', 8 ) + "\n";
	txt += "gs_pdf_n=" + QByteArray::number( geo_.pdf_n ) + "\n";
	txt += "gs_pdf_mean=" + QByteArray::number( geo_.pdf_mean, 'g', 8 ) + "\n";
	txt += "gs_pdf_std=" + QByteArray::number( geo_.pdf_std, 'g', 8 ) + "\n";
	txt += "gs_layers=" + QByteArray::number( geo_.n_layers ) + "\n";
	txt += "gs_pad_n=" + QByteArray::number( geo_.pad_n ) + "\n";
	txt += "gs_sand_n=" + QByteArray::number( geo_.sand_n ) + "\n";
	txt += "gs_mud_n=" + QByteArray::number( geo_.mud_n ) + "\n";
	txt += "gs_pdf_iters=" + QByteArray::number( geo_.pdf_iters ) + "\n";
	if ( !geo_.prop_name.isEmpty() )
	{
	    txt += "gs_prop_name=" + geo_.prop_name.toUtf8() + "\n";
	    txt += "gs_prop_bins=" + QByteArray::number( geo_.prop_bins ) + "\n";
	    txt += "gs_prop_n=" + QByteArray::number( geo_.prop_n ) + "\n";
	    txt += "gs_prop_corr=" + QByteArray::number( geo_.prop_corr, 'g', 8 ) + "\n";
	    txt += "gs_prop_mean=" + QByteArray::number( geo_.prop_mean_all, 'g', 8 ) + "\n";
	    txt += "gs_prop_std=" + QByteArray::number( geo_.prop_std_all, 'g', 8 ) + "\n";
	}
	txt += "gs_syn_pct=" + QByteArray::number( geo_.syn_pct, 'g', 8 ) + "\n";
	txt += "gs_resid_pct=" + QByteArray::number( geo_.resid_pct, 'g', 8 ) + "\n";
	txt += "gs_trace_corr=" + QByteArray::number( geo_.trace_corr, 'g', 8 ) + "\n";
	txt += "gs_well_corr=" + QByteArray::number( geo_.well_corr, 'g', 8 ) + "\n";
	txt += "gs_well_rmse=" + QByteArray::number( geo_.well_rmse, 'g', 8 ) + "\n";
	txt += "gs_well_n=" + QByteArray::number( geo_.well_n ) + "\n";
	txt += "gs_wells_used=" + QByteArray::number( geo_.wells_used ) + "\n";
	txt += "gs_well_obs=" + QByteArray::number( geo_.well_obs ) + "\n";
	txt += "gs_elapsed_s=" + QByteArray::number( geo_.elapsed_s, 'g', 8 ) + "\n";
	txt += "gs_mcmc_on=" + QByteArray::number( geo_.mcmc_on ? 1 : 0 ) + "\n";
	if ( geo_.mcmc_on )
	{
	    txt += "gs_mcmc_iters=" + QByteArray::number( geo_.mcmc_iters ) + "\n";
	    txt += "gs_mcmc_proposals=" + QByteArray::number( geo_.mcmc_proposals ) + "\n";
	    txt += "gs_mcmc_accepted=" + QByteArray::number( geo_.mcmc_accepted ) + "\n";
	    txt += "gs_mcmc_flips=" + QByteArray::number( geo_.mcmc_flips ) + "\n";
	    txt += "gs_mcmc_accept_rate=" + QByteArray::number( geo_.mcmc_accept_rate, 'g', 8 ) + "\n";
	    txt += "gs_mcmc_energy0=" + QByteArray::number( geo_.mcmc_energy0, 'g', 8 ) + "\n";
	    txt += "gs_mcmc_energy1=" + QByteArray::number( geo_.mcmc_energy1, 'g', 8 ) + "\n";
	    txt += "gs_mcmc_temp0=" + QByteArray::number( geo_.mcmc_temp0, 'g', 8 ) + "\n";
	    txt += "gs_mcmc_temp1=" + QByteArray::number( geo_.mcmc_temp1, 'g', 8 ) + "\n";
	}
	if ( !geo_.ranking.empty() )
	{
	    txt += "gs_best_realization=" + QByteArray::number( geo_.ranking[0] ) + "\n";
	    txt += "gs_ranking=";
	    for ( size_t i=0; i<geo_.ranking.size(); i++ )
	    {
		if ( i>0 ) txt += ",";
		txt += QByteArray::number( geo_.ranking[i] );
	    }
	    txt += "\n";
	}
    }
    if ( res_.ok )
    {
	txt += "inv_alg=" + res_.alg.toUtf8() + "\n";
	txt += "inv_is_bli=" + QByteArray::number( res_.is_bli ? 1 : 0 ) + "\n";
	if ( res_.is_bli )
	{
	    txt += "inv_rms_seis=" + QByteArray::number( res_.rms_seis, 'g', 8 ) + "\n";
	    txt += "inv_rms_syn=" + QByteArray::number( res_.rms_syn, 'g', 8 ) + "\n";
	    txt += "inv_rms_resid=" + QByteArray::number( res_.rms_resid, 'g', 8 ) + "\n";
	    txt += "inv_syn_pct=" + QByteArray::number(
		100.0*res_.rms_syn/std::max(1e-9,res_.rms_seis), 'g', 8 ) + "\n";
	    txt += "inv_resid_pct=" + QByteArray::number(
		100.0*res_.rms_resid/std::max(1e-9,res_.rms_seis), 'g', 8 ) + "\n";
	    txt += "inv_trace_corr=" + QByteArray::number( res_.trace_corr_mean, 'g', 8 ) + "\n";
	    txt += "inv_pert_rms=" + QByteArray::number( res_.pert_rms, 'g', 8 ) + "\n";
	    txt += "inv_pert_pct=" + QByteArray::number( res_.pert_pct, 'g', 8 ) + "\n";
	    txt += "inv_noise_sigma=" + QByteArray::number( res_.noise_sigma, 'g', 8 ) + "\n";
	    txt += "bli_trend=" + ( trendcombo_->currentData().toString()=="cube"
		    ? trendcubecombo_->currentText() : QStringLiteral("well-model") ).toUtf8() + "\n";
	    txt += "bli_aistd=" + QByteArray::number( aistdfld_->value(), 'g', 8 ) + "\n";
	    txt += "bli_corrdist=" + QByteArray::number( corrdistfld_->value(), 'g', 8 ) + "\n";
	    txt += "bli_noisepct=" + QByteArray::number( noisepctfld_->value(), 'g', 8 ) + "\n";
	    txt += "bli_cutoff=" + QByteArray::number( cutofffld_->value(), 'g', 8 ) + "\n";
	    txt += "bli_filter=" + QByteArray::number( filterchk_->isChecked() ? 1 : 0 ) + "\n";
	    txt += "bli_output_lp=" + QByteArray::number(
		    qgetenv("OD_GEODEVKIT_INV_OUTPUT_LP").toFloat(), 'g', 8 ) + "\n";
	    txt += "bli_preserve=" + QByteArray::number( preservechk_->isChecked() ? 1 : 0 ) + "\n";
	    txt += "bli_wavelet=" + wavcombo_->currentText().toUtf8() + "\n";
	}
	txt += "inv_ninl=" + QByteArray::number( res_.grid.ninl() ) + "\n";
	txt += "inv_ncrl=" + QByteArray::number( res_.grid.ncrl() ) + "\n";
	txt += "inv_ntr=" + QByteArray::number( (qulonglong)res_.grid.ntr() ) + "\n";
	txt += "inv_nz=" + QByteArray::number( res_.grid.nz ) + "\n";
	txt += "inv_t0=" + QByteArray::number( res_.grid.t0, 'g', 8 ) + "\n";
	txt += "inv_dt=" + QByteArray::number( res_.grid.dt, 'g', 8 ) + "\n";
	txt += "inv_ai_min=" + QByteArray::number( res_.ai_min, 'g', 8 ) + "\n";
	txt += "inv_ai_max=" + QByteArray::number( res_.ai_max, 'g', 8 ) + "\n";
	txt += "inv_ai_mean=" + QByteArray::number( res_.ai_mean, 'g', 8 ) + "\n";
	txt += "inv_ratio_min=" + QByteArray::number( res_.ratio_min, 'g', 8 ) + "\n";
	txt += "inv_ratio_max=" + QByteArray::number( res_.ratio_max, 'g', 8 ) + "\n";
	txt += "inv_well_corr=" + QByteArray::number( res_.well_corr, 'g', 8 ) + "\n";
	txt += "inv_well_rmse=" + QByteArray::number( res_.well_rmse, 'g', 8 ) + "\n";
	txt += "inv_well_n=" + QByteArray::number( res_.well_n ) + "\n";
	txt += "inv_elapsed_s=" + QByteArray::number( res_.elapsed_s, 'g', 8 ) + "\n";
    }
    txt += "write_report=" + lastWriteReport_.toUtf8().replace('\n', QByteArray(" | ")) + "\n";
    txt += "export_report=" + lastExportReport_.toUtf8().replace('\n', QByteArray(" | ")) + "\n";
    txt += "--- tie report ---\n" + lastTieReport_.toUtf8() + "\n";
    txt += "--- low-frequency report ---\n" + lastLfReport_.toUtf8() + "\n";
    txt += "--- inversion report ---\n" + lastInvReport_.toUtf8() + "\n";
    QFile f( dir + QStringLiteral("/inv_result.txt") );
    if ( f.open(QIODevice::WriteOnly) )
    {
	f.write( txt );
	f.close();
    }
    logMsg( QStringLiteral("[自动验收] 完成，报告：%1/inv_result.txt").arg(dir) );
}
