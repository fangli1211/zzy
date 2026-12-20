/*+
________________________________________________________________________

 统一反演工作台 —— 实现

 内嵌三个既有对话框作为页签页面。各对话框的构造函数只做 buildUI
 和列表刷新，不弹模态框，也不启动自动流程（自动流程在各自的
 showDlg() 静态入口里，这里不调用），因此可以安全地作为子部件复用。
________________________________________________________________________
-*/

#include "uigeodevkitinvhub.h"

#include "uigeodevkitinv.h"
#include "uigeodevkitfwi.h"
#include "uigeodevkitprestackinv.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

static uiGeoDevKitInvHubDlg* thehub = nullptr;

uiGeoDevKitInvHubDlg::uiGeoDevKitInvHubDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("统一反演工作台 · FWI 速度 + 叠前 AVO + 叠后属性（按处理链顺序）") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    resize( 1360, 900 );
    buildUI();
}


uiGeoDevKitInvHubDlg::~uiGeoDevKitInvHubDlg()
{
}


void uiGeoDevKitInvHubDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* brand = new QLabel( QStringLiteral("∫") );
    brand->setStyleSheet( QStringLiteral(
	"font-size:22px;color:#1c4f9c;background:#e6f0fd;border-radius:9px;"
	"padding:3px 11px;" ) );
    QLabel* title = new QLabel( QStringLiteral("统一反演工作台") );
    title->setStyleSheet( QStringLiteral("font-size:18px;font-weight:600;color:#1f2d3d;") );
    hdr->addWidget( brand ); hdr->addWidget( title ); hdr->addStretch( 1 );
    desc_ = new QLabel( QStringLiteral(
	"按地震处理链由上游到下游：①FWI 速度建模 → ②叠前 AVO 三参数同时反演 → ③叠后波阻抗/砂体概率。" ) );
    desc_->setStyleSheet( QStringLiteral("color:#5a6d84;font-size:12px;") );
    hdr->addWidget( desc_ );
    root->addLayout( hdr );

    tabs_ = new QTabWidget;
    tabs_->setStyleSheet( QStringLiteral(
	"QTabWidget::pane{border:1px solid #d7e3f5;border-radius:6px;}"
	"QTabBar::tab{padding:7px 16px;font-size:13px;}"
	"QTabBar::tab:selected{color:#1c4f9c;font-weight:600;}" ) );

    //---- page 1: full waveform inversion (upstream: velocity model) -----
    fwidlg_ = new uiGeoDevKitFWIDlg( tabs_ );
    fwidlg_->setWindowFlags( Qt::Widget );
    fwidlg_->setAttribute( Qt::WA_DeleteOnClose, false );
    tabs_->addTab( fwidlg_, QStringLiteral(
	"① 全波形反演 FWI（2D/3D 声波·弹性波 · 速度建模）") );

    //---- page 2: pre-stack AVO simultaneous inversion -------------------
    prestackdlg_ = new uiGeoDevKitPrestackDlg( tabs_ );
    prestackdlg_->setWindowFlags( Qt::Widget );
    prestackdlg_->setAttribute( Qt::WA_DeleteOnClose, false );
    tabs_->addTab( prestackdlg_, QStringLiteral(
	"② 叠前 AVO 同时反演（Zp/Zs/ρ · RockTrace 风格）") );

    //---- page 3: post-stack inversion (downstream: impedance/PDF) -------
    invdlg_ = new uiGeoDevKitInvDlg( tabs_ );
    invdlg_->setWindowFlags( Qt::Widget );   // embed as a plain widget
    invdlg_->setAttribute( Qt::WA_DeleteOnClose, false );
    tabs_->addTab( invdlg_, QStringLiteral(
	"③ 叠后地震反演（AI / VpVs / GeoStat 概率体）") );

    root->addWidget( tabs_, 1 );

    QHBoxLayout* foot = new QHBoxLayout;
    QLabel* hint = new QLabel( QStringLiteral(
	"提示：页签内保留各自的完整参数、运行按钮与「导入当前工区」；"
	"原菜单入口仍然有效，便于脚本无人值守调用。" ) );
    hint->setWordWrap( true );
    hint->setStyleSheet( QStringLiteral("color:#7a8898;font-size:11px;") );
    foot->addWidget( hint, 1 );
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    foot->addWidget( closebtn );
    root->addLayout( foot );
    QObject::connect( closebtn, &QPushButton::clicked, this, &QDialog::close );

    // Optional default tab via environment (for unattended capture/demo).
    const QByteArray tenv = qgetenv( "OD_GEODEVKIT_INVHUB" );
    if ( !tenv.isEmpty() )
    {
	QTimer::singleShot( 400, this, [this,tenv](){
	    const int t = std::max(0, std::min(2, tenv.toInt()));
	    tabs_->setCurrentIndex( t );
	    QApplication::processEvents();
	} );
    }
}


void uiGeoDevKitInvHubDlg::showDlg()
{
    if ( !thehub )
    {
	thehub = new uiGeoDevKitInvHubDlg;
	thehub->setAttribute( Qt::WA_DeleteOnClose );
	QObject::connect( thehub, &QObject::destroyed,
			  [](QObject*){ thehub = nullptr; } );
    }
    thehub->show();
    thehub->raise();
    thehub->activateWindow();

    // Screenshot hook: capture both tabs with an indicator of the active page.
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_INVHUB_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	const QString dir = QString::fromLocal8Bit( stepsenv.constData() );
	QDir().mkpath( dir );
	QTimer::singleShot( 1200, thehub, [dir](){
	    if ( !thehub ) return;
	    for ( int i=0; i<thehub->tabs_->count(); i++ )
	    {
		thehub->tabs_->setCurrentIndex( i );
		QApplication::processEvents();
		thehub->grab().save( dir + QStringLiteral("/invhub_tab%1.png").arg(i) );
	    }
	    QFile done( dir + QStringLiteral("/invhub_done.txt") );
	    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
		QTextStream(&done) << QStringLiteral("ok=1\ntabs=%1\n")
				      .arg(thehub->tabs_->count());
	} );
    }
}
