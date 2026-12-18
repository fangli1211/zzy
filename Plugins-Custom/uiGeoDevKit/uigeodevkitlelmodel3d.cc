/*+
________________________________________________________________________

 三维层状速度模型“画图建模”对话框 —— 实现。

 画布按切片（X-Z 固定 Y 或 Y-Z 固定 X）显示三维模型；鼠标拖动可
 逐列画当前选中层的界面，修改的是该切片对应的三维界面网格。
________________________________________________________________________
-*/

#include "uigeodevkitlelmodel3d.h"
#include "geodevkitlelmodel3d.h"

#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineF>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPlainTextEdit>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <QMessageBox>

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace GeoDevLel3D;
using GeoDevLel::speedColor;


//-----------------------------------------------------------------------
// 画布：三维模型切片 + 折断线 + 画界面
//-----------------------------------------------------------------------
class Vel3DCanvas : public QWidget
{
public:
    explicit Vel3DCanvas( uiGeoDevKitVelModel3DDlg* dlg )
	: QWidget(dlg), dlg_(dlg)
    {
	setMouseTracking( true );
	setMinimumSize( 560, 460 );
	setAutoFillBackground( true );
	QPalette pal;
	pal.setColor( QPalette::Window, QColor(0x0e,0x17,0x21) );
	setPalette( pal );
	setCursor( Qt::CrossCursor );
    }

    void	setActive( int a ) { active_=a; update(); }
    int		active() const { return active_; }

protected:
    void paintEvent( QPaintEvent* ) override
    {
	QPainter p( this );
	p.setRenderHint( QPainter::Antialiasing, false );
	const Model3D* m = dlg_->model_;
	if ( !m || m->layers_.isEmpty() )
	{
	    p.setPen( QColor(0x9c,0xac,0xc0) );
	    p.drawText( rect(), Qt::AlignCenter, QStringLiteral("模型为空") );
	    return;
	}
	const bool xz = dlg_->slicecombo_->currentIndex()==0;
	const int idx = xz
	    ? std::clamp( dlg_->slices_->value(), 0, m->ny_-1 )
	    : std::clamp( dlg_->slices_->value(), 0, m->nx_-1 );
	const int ncol = xz ? m->nx_ : m->ny_;
	const int nz = m->nz_;
	const std::vector<int> lm = xz ? m->sliceXZ( idx ) : m->sliceYZ( idx );
	const int nl = m->layers_.size();

	const QRectF plot = plotRect();
	const double cw = plot.width() / ncol;
	const double ch = plot.height() / nz;

	// 色块（按该切片层号着色）
	for ( int j=0; j<nz; j++ )
	{
	    const double y = plot.top() + j*ch;
	    for ( int t=0; t<ncol; t++ )
	    {
		const int k = lm[(size_t)j*ncol+t];
		const QColor c = k<m->layers_.size()
		    ? m->layers_[k].color_ : QColor(0x80,0x80,0x80);
		p.fillRect( QRectF(plot.left()+t*cw, y, cw+0.6, ch+0.6), c );
	    }
	}

	// 网格虚线
	p.setPen( QPen(QColor(0x33,0x3a,0x44),1,Qt::DashLine) );
	for ( int gx=0; gx<=ncol; gx+=10 )
	{
	    const double x = plot.left()+gx*cw;
	    p.drawLine( QLineF(x,plot.top(),x,plot.bottom()) );
	}
	for ( int gy=0; gy<=nz; gy+=10 )
	{
	    const double y = plot.top()+gy*ch;
	    p.drawLine( QLineF(plot.left(),y,plot.right(),y) );
	}

	// 层界面折线
	for ( int k=0; k<nl-1; k++ )
	{
	    QPolygonF poly;
	    for ( int t=0; t<ncol; t++ )
	    {
		const float br = xz ? m->boundaryRow( k, t, idx )
				    : m->boundaryRow( k, idx, t );
		poly << QPointF( plot.left()+(t+0.5)*cw,
				 plot.top()+std::clamp((double)br,0.0,(double)nz)*ch );
	    }
	    const bool act = (k==active_);
	    p.setPen( QPen( act?QColor(0xff,0x5a,0x5a):QColor(0x20,0x20,0x24),
			    act?2.2:1.2, Qt::SolidLine) );
	    p.drawPolyline( poly );
	}

	// 断层与切片交线
	QFontMetrics fm( font() );
	for ( int fi=0; fi<m->faults_.size(); fi++ )
	{
	    const Fault3D& f = m->faults_[fi];
	    if ( !f.enabled_ ) continue;
	    QPolygonF line;
	    for ( int d=0; d<=nz; d+=std::max(1,nz/40) )
	    {
		double col;
		if ( xz )
		    col = m->faultPlaneCol( fi, (float)idx, (float)d );
		else
		{
		    col = m->faultPlaneY( fi, (float)idx, (float)d );
		    if ( col < -1e8 || col < -2.0 || col > (double)m->ny_+2.0 )
			continue;
		}
		line << QPointF( plot.left()+std::clamp(col,0.0,(double)ncol)*cw,
				 plot.top()+d*ch );
	    }
	    if ( line.size()<2 ) continue;
	    const bool sel = (fi==dlg_->faults_->currentRow());
	    const QColor fc = sel ? QColor(0xff,0xd1,0x40) : QColor(0xe0,0x8a,0x30);
	    p.setPen( QPen(fc, sel?2.2:1.4, Qt::DashLine) );
	    p.drawPolyline( line );
	    if ( sel )
	    {
		p.setBrush( QBrush(fc) );
		p.setPen( Qt::NoPen );
		p.drawRect( QRectF(line.value(0).x()-4, line.value(0).y(), 8, 8) );
		p.setBrush( Qt::NoBrush );
	    }
	    const QString lbl = QStringLiteral("F%1 %2%3行 %4°/%5°")
		.arg(fi+1).arg(f.throw_>=0?QStringLiteral("+"):QString())
		.arg(qRound(f.throw_)).arg(f.dip_,0,'f',0).arg(f.strike_,0,'f',0);
	    const int tw = fm.horizontalAdvance(lbl);
	    const double lx = std::clamp( line.value(0).x()+3, plot.left(),
					  plot.right()-tw-8 );
	    p.setPen( QColor(0x1a,0x1a,0x1e) );
	    p.fillRect( QRectF(lx,plot.top()+4,tw+6,fm.height()+4),
			QColor(0xff,0xe9,0xb0) );
	    p.drawText( QRectF(lx+3,plot.top()+4,tw,fm.height()+4),
			Qt::AlignLeft, lbl );
	}

	// 当前切片上的震源（红色倒三角）
	p.setPen( QPen(QColor(0xd8,0x30,0x30),1) );
	p.setBrush( QBrush(QColor(0xd8,0x30,0x30)) );
	int nsrc_slice = 0;
	for ( const Source3D& s : m->sources_ )
	{
	    if ( !s.enabled_ ) continue;
	    bool onslice = xz ? (s.inl_==idx) : (s.col_==idx);
	    if ( !onslice ) continue;
	    nsrc_slice++;
	    const double c = xz ? s.col_ : s.inl_;
	    const double x = plot.left()+(std::clamp(c,0.0,(double)ncol-1)+0.5)*cw;
	    const double y = plot.top()-5;
	    QPolygonF tri;
	    tri << QPointF(x,y+6) << QPointF(x-4,y) << QPointF(x+4,y);
	    p.drawPolygon( tri );
	    const double sy = plot.top()+std::clamp((double)s.row_,0.0,(double)nz)*ch;
	    p.drawLine( QLineF(x,y+6,x,sy) );
	}
	p.setBrush( Qt::NoBrush );
	p.setPen( QColor(0xff,0x9a,0x9a) );
	p.drawText( QRectF(plot.left()+4,plot.top()+4,360,16),
		    QStringLiteral("切片震源 %1 / 共 %2 个 · %3 切片 %4")
		      .arg(nsrc_slice).arg(m->sources_.size())
		      .arg(xz?QStringLiteral("X-Z"):QStringLiteral("Y-Z"))
		      .arg(idx) );

	// 坐标轴刻度
	p.setPen( QColor(0xc9,0xd8,0xeb) );
	for ( int gx=0; gx<=ncol; gx+=10 )
	{
	    const double x = plot.left()+gx*cw;
	    const QString s = QString::number( qRound(gx*m->dx_) );
	    p.drawText( QRectF(x-fm.horizontalAdvance(s)/2.0,plot.bottom()+3,
			       fm.horizontalAdvance(s)+2,16), s );
	}
	const double xmax = (ncol-1)*m->dx_;
	const double ymax = (nz-1)*m->dz_;
	p.drawText( QRectF(plot.right()-70,plot.bottom()+22,70,16),
		    QStringLiteral("距离 m · %1").arg(qRound(xmax)) );
	for ( int gy=0; gy<=nz; gy+=10 )
	{
	    const double y = plot.top()+gy*ch;
	    const QString s = QString::number( qRound(gy*m->dz_) );
	    p.drawText( QRectF(plot.left()-fm.horizontalAdvance(s)-6,
			       y-fm.height()/2.0,
			       fm.horizontalAdvance(s),fm.height()),
			Qt::AlignRight|Qt::AlignVCenter, s );
	}
	p.save();
	p.translate( plot.left()-fm.height()-2, plot.top()+plot.height()/2 );
	p.rotate( -90 );
	p.drawText( QRectF(-plot.height()/2,-fm.height(),plot.height(),fm.height()),
		    Qt::AlignCenter,
		    QStringLiteral("深度 m · 0–%1").arg(qRound(ymax)) );
	p.restore();

	// 色标
	const QRectF cb( plot.right()+18, plot.top(), 16, plot.height() );
	{
	    QLinearGradient grad( cb.left(), cb.top(), cb.left(), cb.bottom() );
	    grad.setColorAt( 0.0, speedColor(3500.f) );
	    grad.setColorAt( 1.0, speedColor(2000.f) );
	    p.fillRect( cb, QBrush(grad) );
	}
	p.setPen( QPen(QColor(0x60,0x73,0x8e),1) );
	p.drawRect( cb );
	p.setPen( QColor(0xc9,0xd8,0xeb) );
	const int vticks[] = { 3500, 3000, 2500, 2000 };
	for ( int v : vticks )
	{
	    const double y = cb.top() + (3500-v)/1500.0*cb.height();
	    p.drawText( QRectF(cb.right()+4,y-fm.height()/2.0,40,fm.height()),
			Qt::AlignLeft|Qt::AlignVCenter, QString::number(v) );
	}
    }

    void mousePressEvent( QMouseEvent* e ) override
    {
	Model3D* m = dlg_->model_;
	if ( !m || e->button()!=Qt::LeftButton ) return;
	const QRectF plot = plotRect();
	if ( !plot.contains(e->pos()) ) return;
	if ( active_<0 || active_>=m->layers_.size()-1 )
	{
	    dlg_->log( QStringLiteral("请先在左侧选择一个可编辑的层界面（最后一层没有底界面）。") );
	    return;
	}
	m->pushUndo();
	drawing_ = true;
	lastt_ = -1;
	applyAt( e->pos() );
    }

    void mouseMoveEvent( QMouseEvent* e ) override
    {
	if ( drawing_ ) applyAt( e->pos() );
    }

    void mouseReleaseEvent( QMouseEvent* ) override
    {
	if ( !drawing_ ) return;
	drawing_ = false;
	dlg_->refreshLayers();
	dlg_->refreshInfo();
    }

private:
    QRectF plotRect() const
    {
	return QRectF( 56, 34, width()-56-78, height()-34-52 );
    }

    void applyAt( const QPoint& pos )
    {
	Model3D* m = dlg_->model_;
	if ( !m || m->layers_.isEmpty() ) return;
	const bool xz = dlg_->slicecombo_->currentIndex()==0;
	const int idx = std::clamp( dlg_->slices_->value(), 0,
				    xz ? m->ny_-1 : m->nx_-1 );
	const int ncol = xz ? m->nx_ : m->ny_;
	const QRectF plot = plotRect();
	if ( !plot.contains(pos) ) return;

	const double cw = plot.width()/ncol;
	const double ch = plot.height()/m->nz_;
	const int t = std::clamp( (int)std::floor((pos.x()-plot.left())/cw),
				  0, ncol-1 );
	int row = (int)std::lround( (pos.y()-plot.top())/ch );
	row = std::clamp( row, 0, m->nz_ );

	auto columnIJ = [&]( int tt, int& i, int& j )
	{
	    if ( xz ) { i=tt; j=idx; } else { i=idx; j=tt; }
	};
	int i, j;
	columnIJ( t, i, j );
	const float o = m->offsetAt( i, j, (float)row );
	int baserow = std::clamp( qRound((float)row - o), 0, m->nz_ );
	const int k = active_;
	if ( k>0 && m->layers_[k-1].bottom_.size()==m->nx_*m->ny_ )
	    baserow = std::max( baserow,
		qRound(m->layers_[k-1].bottom_.value(j*m->nx_+i)) );
	if ( k+1<m->layers_.size()-1 &&
	     m->layers_[k+1].bottom_.size()==m->nx_*m->ny_ )
	    baserow = std::min( baserow,
		qRound(m->layers_[k+1].bottom_.value(j*m->nx_+i)) );

	QVector<float>& b = m->layers_[k].bottom_;
	if ( b.size()!=m->nx_*m->ny_ )
	    b.fill( (float)m->nz_/2.f, m->nx_*m->ny_ );

	auto writeCol = [&]( int tt )
	{
	    int ii, jj;
	    columnIJ( tt, ii, jj );
	    b[jj*m->nx_+ii] = (float)baserow;
	};
	if ( lastt_>=0 && std::abs(t-lastt_)>1 )
	{
	    const int a = std::min(lastt_,t), z = std::max(lastt_,t);
	    for ( int tt=a; tt<=z; tt++ ) writeCol( tt );
	}
	writeCol( t );
	lastt_ = t;
	update();
    }

    uiGeoDevKitVelModel3DDlg*	dlg_;
    int				active_ = 0;
    bool			drawing_ = false;
    int				lastt_ = -1;
};


//-----------------------------------------------------------------------
// 对话框
//-----------------------------------------------------------------------
static uiGeoDevKitVelModel3DDlg* thevel3ddlg = nullptr;

uiGeoDevKitVelModel3DDlg::uiGeoDevKitVelModel3DDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("三维速度模型画图建模") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    model_ = new Model3D;
    model_->makeExample();
    buildUI();
    sliceChanged();
    refreshLayers();
    refreshFaults();
    refreshSources();
    refreshInfo();
}


uiGeoDevKitVelModel3DDlg::~uiGeoDevKitVelModel3DDlg()
{
    delete model_;
    if ( thevel3ddlg==this ) thevel3ddlg = nullptr;
}


void uiGeoDevKitVelModel3DDlg::showDlg()
{
    if ( !thevel3ddlg )
    {
	thevel3ddlg = new uiGeoDevKitVelModel3DDlg;
	thevel3ddlg->setAttribute( Qt::WA_DeleteOnClose );
    }
    thevel3ddlg->show();
    thevel3ddlg->raise();
    thevel3ddlg->activateWindow();

    // 分步截图（操作手册）：示例模型 → 改密度/断距 → 切片画布。
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_VELMODEL3D_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	QTimer::singleShot( 1200, thevel3ddlg, [stepsenv](){
	    if ( !thevel3ddlg ) return;
	    const QString dir = QString::fromLocal8Bit( stepsenv.constData() );
	    QDir().mkpath( dir );
	    QApplication::processEvents();
	    thevel3ddlg->grab().save( dir + QStringLiteral("/steps_01_示例模型.png") );
	    if ( !thevel3ddlg->model_->layers_.isEmpty() )
		thevel3ddlg->model_->layers_[0].rho_ = 2600.f;
	    if ( !thevel3ddlg->model_->faults_.isEmpty() )
		thevel3ddlg->model_->faults_[0].throw_ = 8.f;
	    thevel3ddlg->refreshLayers();
	    thevel3ddlg->refreshFaults();
	    thevel3ddlg->refreshSources();
	    thevel3ddlg->refreshInfo();
	    QApplication::processEvents();
	    thevel3ddlg->grab().save( dir + QStringLiteral("/steps_02_改密度断距.png") );
	    thevel3ddlg->canvas_->grab().save( dir + QStringLiteral("/steps_03_切片画布.png") );
	    QFile done( dir + QStringLiteral("/steps_done.txt") );
	    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
		QTextStream(&done) << QStringLiteral("ok=1\nsteps=3\n");
	} );
    }

    // 操作手册 §5 三维分步操作 demo。
    const QByteArray demoenv = qgetenv( "OD_GEODEVKIT_VELMODEL3D_DEMO" );
    if ( !demoenv.isEmpty() )
    {
	QTimer::singleShot( 1200, thevel3ddlg, [demoenv](){
	    if ( !thevel3ddlg ) return;
	    thevel3ddlg->runDemoSteps(
		QString::fromLocal8Bit( demoenv.constData() ) );
	} );
    }

    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_VELMODEL3D_AUTO" );
    if ( !autoenv.isEmpty() )
	QTimer::singleShot( 1200, thevel3ddlg, [autoenv](){
	    if ( !thevel3ddlg ) return;
	    const QString dir = QString::fromLocal8Bit( autoenv.constData() );
	    QDir().mkpath( dir );
	    if ( qgetenv("OD_GEODEVKIT_VELMODEL3D_PROBE")=="1" )
	    {
		if ( !thevel3ddlg->model_->layers_.isEmpty() )
		    thevel3ddlg->model_->layers_[0].rho_ = 2600.f;
		if ( !thevel3ddlg->model_->faults_.isEmpty() )
		    thevel3ddlg->model_->faults_[0].throw_ = 8.f;
		thevel3ddlg->refreshLayers();
		thevel3ddlg->refreshFaults();
		thevel3ddlg->refreshSources();
		thevel3ddlg->refreshInfo();
	    }
	    thevel3ddlg->grab().save( dir + QStringLiteral("/velmodel3d.png") );
	    QString err;
	    thevel3ddlg->model_->writeF32(
		dir + QStringLiteral("/vp_model.f32"),
		dir + QStringLiteral("/vs_model.f32"),
		dir + QStringLiteral("/rho_model.f32"), &err );
	    thevel3ddlg->model_->writeFomoSources(
		dir + QStringLiteral("/fomo_sources_3d.jl") );
	    QFile rep( dir + QStringLiteral("/velmodel3d_report.txt") );
	    if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
	    {
		QTextStream ts( &rep );
		const Model3D* m = thevel3ddlg->model_;
		ts << QStringLiteral("nx=%1\nny=%2\nnz=%3\nlayers=%4\nfaults=%5\nsources=%6\n")
		      .arg(m->nx_).arg(m->ny_).arg(m->nz_)
		      .arg(m->layers_.size()).arg(m->faults_.size())
		      .arg(m->sources_.size());
		for ( int k=0; k<m->layers_.size(); k++ )
		    ts << QStringLiteral("layer%1=vp%2 vs%3 rho%4\n")
			  .arg(k+1).arg(m->layers_[k].vel_)
			  .arg(m->layers_[k].vs_).arg(m->layers_[k].rho_);
		for ( int fi=0; fi<m->faults_.size(); fi++ )
		{
		    const Fault3D& f = m->faults_[fi];
		    ts << QStringLiteral("fault%1=col%2 throw%3 dip%4 strike%5\n")
			  .arg(fi+1).arg(f.col_).arg(f.throw_)
			  .arg(f.dip_).arg(f.strike_);
		}
		QStringList sx, sy, sz;
		for ( int v : m->sourceCols() ) sx << QString::number(v);
		for ( int v : m->sourceInlines() ) sy << QString::number(v);
		for ( int v : m->sourceRows() ) sz << QString::number(v);
		ts << QStringLiteral("sx=[%1]\nsy=[%2]\nsz=[%3]\n")
		      .arg(sx.join(QStringLiteral(",")))
		      .arg(sy.join(QStringLiteral(",")))
		      .arg(sz.join(QStringLiteral(",")));
		ts << QStringLiteral("error=%1\n").arg(err);
	    }
	} );
}


void uiGeoDevKitVelModel3DDlg::log( const QString& msg )
{
    if ( logfld_ ) logfld_->appendPlainText( msg );
}


void uiGeoDevKitVelModel3DDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* title = new QLabel( QStringLiteral("三维层状速度模型 · Vp/Vs/密度 · 断层 · 震源 · 切片画界面") );
    title->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;color:#334c6b;") );
    hdr->addWidget( title ); hdr->addStretch(1);
    QLabel* hint = new QLabel( QStringLiteral(
	"选层→切片上拖动画面；虚线=断层与切片交线，红三角=震源") );
    hint->setStyleSheet( QStringLiteral("color:#687b92;font-size:11px;") );
    hdr->addWidget( hint );
    root->addLayout( hdr );

    QHBoxLayout* mid = new QHBoxLayout;
    QWidget* leftw = new QWidget;
    QVBoxLayout* left = new QVBoxLayout( leftw );
    left->setContentsMargins( 2,2,2,2 );

    // 网格
    QGroupBox* gridgrp = new QGroupBox( QStringLiteral("三维网格") );
    QFormLayout* gl = new QFormLayout( gridgrp );
    nxsp_ = new QSpinBox; nxsp_->setRange(8,256); nxsp_->setValue(model_->nx_);
    nysp_ = new QSpinBox; nysp_->setRange(8,256); nysp_->setValue(model_->ny_);
    nzsp_ = new QSpinBox; nzsp_->setRange(8,256); nzsp_->setValue(model_->nz_);
    dxsp_ = new QDoubleSpinBox; dxsp_->setRange(1,100); dxsp_->setDecimals(2);
    dxsp_->setValue(model_->dx_); dxsp_->setSuffix( QStringLiteral(" m") );
    dzsp_ = new QDoubleSpinBox; dzsp_->setRange(1,100); dzsp_->setDecimals(2);
    dzsp_->setValue(model_->dz_); dzsp_->setSuffix( QStringLiteral(" m") );
    gl->addRow( QStringLiteral("nx（X 列）:"), nxsp_ );
    gl->addRow( QStringLiteral("ny（Y 行）:"), nysp_ );
    gl->addRow( QStringLiteral("nz（Z 深）:"), nzsp_ );
    gl->addRow( QStringLiteral("dx:"), dxsp_ );
    gl->addRow( QStringLiteral("dz:"), dzsp_ );
    left->addWidget( gridgrp );

    // 层
    QGroupBox* laygrp = new QGroupBox( QStringLiteral("层（自上而下）· Vp / Vs / 密度") );
    QVBoxLayout* ll = new QVBoxLayout( laygrp );
    layers_ = new QListWidget;
    layers_->setMinimumHeight( 132 );
    ll->addWidget( layers_ );
    velsp_ = new QDoubleSpinBox;
    velsp_->setRange( 100, 15000 ); velsp_->setDecimals( 0 );
    velsp_->setSuffix( QStringLiteral(" m/s") );
    vsp_ = new QDoubleSpinBox;
    vsp_->setRange( 50, 8000 ); vsp_->setDecimals( 0 );
    vsp_->setSuffix( QStringLiteral(" m/s") );
    rhosp_ = new QDoubleSpinBox;
    rhosp_->setRange( 1000, 5000 ); rhosp_->setDecimals( 1 );
    rhosp_->setSuffix( QStringLiteral(" kg/m³") );
    QFormLayout* vl = new QFormLayout;
    vl->addRow( QStringLiteral("选中层 Vp:"), velsp_ );
    vl->addRow( QStringLiteral("选中层 Vs:"), vsp_ );
    vl->addRow( QStringLiteral("选中层密度:"), rhosp_ );
    ll->addLayout( vl );
    QHBoxLayout* recalcl = new QHBoxLayout;
    QPushButton* recalcbtn = new QPushButton( QStringLiteral("Gardner→密度") );
    QPushButton* recalcvsbtn = new QPushButton( QStringLiteral("Vp/1.73→Vs") );
    recalcl->addWidget( recalcbtn ); recalcl->addWidget( recalcvsbtn );
    ll->addLayout( recalcl );
    QHBoxLayout* lb = new QHBoxLayout;
    QPushButton* addbtn = new QPushButton( QStringLiteral("＋ 加层") );
    QPushButton* delbtn = new QPushButton( QStringLiteral("－ 删除") );
    QPushButton* upbtn = new QPushButton( QStringLiteral("↑") );
    QPushButton* dnbtn = new QPushButton( QStringLiteral("↓") );
    lb->addWidget(addbtn); lb->addWidget(delbtn);
    lb->addWidget(upbtn); lb->addWidget(dnbtn);
    ll->addLayout( lb );
    flatsp_ = new QSpinBox; flatsp_->setRange(0,255); flatsp_->setValue(20);
    QHBoxLayout* fml = new QHBoxLayout;
    QPushButton* flatbtn = new QPushButton( QStringLiteral("界面拉平到行") );
    QPushButton* smbtn = new QPushButton( QStringLiteral("平滑界面") );
    fml->addWidget(flatbtn); fml->addWidget(flatsp_,1); fml->addWidget(smbtn);
    ll->addLayout( fml );
    left->addWidget( laygrp );

    // 断层（三维平面）
    QGroupBox* fltgrp = new QGroupBox( QStringLiteral("三维断层（平面断层）") );
    QVBoxLayout* fl = new QVBoxLayout( fltgrp );
    faults_ = new QListWidget;
    faults_->setMinimumHeight( 54 );
    faults_->setMaximumHeight( 84 );
    fl->addWidget( faults_ );
    faultcolsp_ = new QSpinBox; faultcolsp_->setRange(1,255);
    faultstrikesp_ = new QDoubleSpinBox; faultstrikesp_->setRange(-60,60);
    faultstrikesp_->setDecimals(1); faultstrikesp_->setSuffix( QStringLiteral("°") );
    faultdipsp_ = new QDoubleSpinBox; faultdipsp_->setRange(-85,85);
    faultdipsp_->setDecimals(1); faultdipsp_->setSuffix( QStringLiteral("°") );
    faultthrowsp_ = new QDoubleSpinBox; faultthrowsp_->setRange(-50,50);
    faultthrowsp_->setDecimals(1); faultthrowsp_->setSuffix( QStringLiteral(" 行") );
    QFormLayout* ff = new QFormLayout;
    ff->addRow( QStringLiteral("顶列 col（中Y）:"), faultcolsp_ );
    ff->addRow( QStringLiteral("走向角 strike:"), faultstrikesp_ );
    ff->addRow( QStringLiteral("倾角 dip:"), faultdipsp_ );
    ff->addRow( QStringLiteral("断距（+下降）:"), faultthrowsp_ );
    fl->addLayout( ff );
    QHBoxLayout* fb = new QHBoxLayout;
    QPushButton* addfbtn = new QPushButton( QStringLiteral("＋ 加断层") );
    QPushButton* delfbtn = new QPushButton( QStringLiteral("－ 删断层") );
    fb->addWidget(addfbtn); fb->addWidget(delfbtn);
    fl->addLayout( fb );
    left->addWidget( fltgrp );

    // 震源
    QGroupBox* srcgrp = new QGroupBox( QStringLiteral("震源位置 / 排布（Fomo sx,sy,sz）") );
    QVBoxLayout* sl = new QVBoxLayout( srcgrp );
    sources_ = new QListWidget;
    sources_->setMinimumHeight( 48 );
    sources_->setMaximumHeight( 72 );
    sl->addWidget( sources_ );
    sourcecolsp_ = new QSpinBox; sourcecolsp_->setRange(0,255);
    sourceinlsp_ = new QSpinBox; sourceinlsp_->setRange(0,255);
    sourcerowsp_ = new QSpinBox; sourcerowsp_->setRange(0,255);
    QFormLayout* sf = new QFormLayout;
    sf->addRow( QStringLiteral("震源列 sx:"), sourcecolsp_ );
    sf->addRow( QStringLiteral("震源行 sy:"), sourceinlsp_ );
    sf->addRow( QStringLiteral("震源深 sz:"), sourcerowsp_ );
    sl->addLayout( sf );
    srcaxisp_ = new QComboBox;
    srcaxisp_->addItems( { QStringLiteral("沿 X 线（变化 sx）"),
			    QStringLiteral("沿 Y 线（变化 sy）") } );
    nsrcsp_ = new QSpinBox; nsrcsp_->setRange(1,64); nsrcsp_->setValue(3);
    srcstartsp_ = new QSpinBox; srcstartsp_->setRange(0,255); srcstartsp_->setValue(16);
    srcendsp_ = new QSpinBox; srcendsp_->setRange(0,255); srcendsp_->setValue(44);
    srcfixedsp_ = new QSpinBox; srcfixedsp_->setRange(0,255); srcfixedsp_->setValue(30);
    fixedlbl_ = new QLabel( QStringLiteral("固定 Y 列:") );
    QFormLayout* saf = new QFormLayout;
    saf->addRow( QStringLiteral("排列方向:"), srcaxisp_ );
    saf->addRow( QStringLiteral("等间距源数:"), nsrcsp_ );
    saf->addRow( QStringLiteral("起始列:"), srcstartsp_ );
    saf->addRow( QStringLiteral("结束列:"), srcendsp_ );
    saf->addRow( fixedlbl_, srcfixedsp_ );
    sl->addLayout( saf );
    QHBoxLayout* sb = new QHBoxLayout;
    QPushButton* addsbtn = new QPushButton( QStringLiteral("＋ 加震源") );
    QPushButton* delbtn2 = new QPushButton( QStringLiteral("－ 删震源") );
    QPushButton* arraybtn = new QPushButton( QStringLiteral("生成等间距") );
    sb->addWidget(addsbtn); sb->addWidget(delbtn2); sb->addWidget(arraybtn);
    sl->addLayout( sb );
    QPushButton* expsrcbtn = new QPushButton( QStringLiteral("导出 Fomo sx/sy/sz…") );
    sl->addWidget( expsrcbtn );
    left->addWidget( srcgrp );

    QGroupBox* hisgrp = new QGroupBox( QStringLiteral("撤销 / 重置") );
    QHBoxLayout* hl = new QHBoxLayout( hisgrp );
    QPushButton* undobtn = new QPushButton( QStringLiteral("↶ 撤销") );
    QPushButton* redobtn = new QPushButton( QStringLiteral("↷ 重做") );
    QPushButton* exbtn = new QPushButton( QStringLiteral("示例模型") );
    hl->addWidget(undobtn); hl->addWidget(redobtn); hl->addWidget(exbtn);
    left->addWidget( hisgrp );

    QGroupBox* iogrp = new QGroupBox( QStringLiteral("导出") );
    QHBoxLayout* il = new QHBoxLayout( iogrp );
    QPushButton* expbtn = new QPushButton( QStringLiteral("导出 vp/vs/rho f32…") );
    QPushButton* pngbtn = new QPushButton( QStringLiteral("导出切片 PNG…") );
    il->addWidget(expbtn); il->addWidget(pngbtn);
    left->addWidget( iogrp );

    left->addStretch(1);

    QScrollArea* scroll = new QScrollArea;
    scroll->setWidgetResizable( true );
    scroll->setWidget( leftw );
    scroll->setHorizontalScrollBarPolicy( Qt::ScrollBarAlwaysOff );
    scroll->setMinimumWidth( 352 );
    scroll->setMaximumWidth( 382 );
    mid->addWidget( scroll );

    // 右侧：切片控制 + 画布
    QVBoxLayout* right = new QVBoxLayout;
    QHBoxLayout* shdr = new QHBoxLayout;
    QLabel* stitle = new QLabel( QStringLiteral("当前切片") );
    stitle->setStyleSheet( QStringLiteral("font-weight:600;color:#334c6b;") );
    slicecombo_ = new QComboBox;
    slicecombo_->addItems( { QStringLiteral("X-Z 切片（固定 Y）"),
			     QStringLiteral("Y-Z 切片（固定 X）") } );
    slicelbl_ = new QLabel( QStringLiteral("Y 切片列:") );
    slices_ = new QSpinBox; slices_->setRange(0,255);
    slices_->setValue( model_->ny_/2 );
    shdr->addWidget( stitle );
    shdr->addWidget( slicecombo_ );
    shdr->addSpacing( 12 );
    shdr->addWidget( slicelbl_ );
    shdr->addWidget( slices_ );
    shdr->addStretch(1);
    right->addLayout( shdr );
    canvas_ = new Vel3DCanvas( this );
    right->addWidget( canvas_, 1 );
    infolbl_ = new QLabel( QStringLiteral("就绪") );
    infolbl_->setStyleSheet( QStringLiteral("color:#9cacc0;font-size:12px;") );
    right->addWidget( infolbl_ );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 84 );
    right->addWidget( logfld_ );
    mid->addLayout( right, 1 );
    root->addLayout( mid, 1 );

    QHBoxLayout* bot = new QHBoxLayout;
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    bot->addStretch(1);
    applybtn_ = new QPushButton( QStringLiteral("应用到 Fomo 3D 正演") );
    applybtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;font-weight:600;" ) );
    applybtn_->setVisible( false );
    bot->addWidget( applybtn_ );
    bot->addWidget( closebtn );
    root->addLayout( bot );

    // 信号
    QObject::connect( closebtn, &QPushButton::clicked, this, &QDialog::close );
    QObject::connect( slicecombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int){ sliceChanged(); } );
    QObject::connect( slices_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](int){ sliceChanged(); } );
    QObject::connect( layers_, &QListWidget::currentRowChanged, this,
		      [this](int){ onLayerSelected(); } );
    QObject::connect( velsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onVelocityChanged(); } );
    QObject::connect( vsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onShearChanged(); } );
    QObject::connect( rhosp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onDensityChanged(); } );
    QObject::connect( recalcbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::recalcDensity );
    QObject::connect( recalcvsbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::recalcShear );
    QObject::connect( addbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::addLayer );
    QObject::connect( delbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::removeLayer );
    QObject::connect( upbtn, &QPushButton::clicked, this,
		      [this](){ moveLayer(-1); } );
    QObject::connect( dnbtn, &QPushButton::clicked, this,
		      [this](){ moveLayer(1); } );
    QObject::connect( flatbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::flattenBoundary );
    QObject::connect( smbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::smoothBoundary );
    QObject::connect( faults_, &QListWidget::currentRowChanged, this,
		      [this](int){ onFaultSelected(); } );
    QObject::connect( faultcolsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( faultthrowsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( faultdipsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( faultstrikesp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( addfbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::addFault );
    QObject::connect( delfbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::removeFault );
    QObject::connect( sources_, &QListWidget::currentRowChanged, this,
		      [this](int){ onSourceSelected(); } );
    QObject::connect( sourcecolsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onSourceChanged(); } );
    QObject::connect( sourceinlsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onSourceChanged(); } );
    QObject::connect( sourcerowsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onSourceChanged(); } );
    QObject::connect( addsbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::addSource );
    QObject::connect( delbtn2, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::removeSource );
    QObject::connect( arraybtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::makeSourceLine );
    QObject::connect( expsrcbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::exportSources );
    QObject::connect( srcaxisp_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		      this, [this](int v){
			  fixedlbl_->setText( v==0 ? QStringLiteral("固定 Y 列:")
						   : QStringLiteral("固定 X 列:") ); } );
    QObject::connect( undobtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::undo );
    QObject::connect( redobtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::redo );
    QObject::connect( exbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::resetExample );
    QObject::connect( expbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::exportF32 );
    QObject::connect( pngbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::exportPNG );
    QObject::connect( applybtn_, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModel3DDlg::applyToForward );

    auto gridChanged = [this]()
    {
	model_->nx_ = nxsp_->value();
	model_->ny_ = nysp_->value();
	model_->nz_ = nzsp_->value();
	model_->dx_ = dxsp_->value();
	model_->dz_ = dzsp_->value();
	faultcolsp_->setMaximum( model_->nx_-1 );
	faultthrowsp_->setMaximum( model_->nz_ );
	flatsp_->setMaximum( model_->nz_ );
	sourcecolsp_->setMaximum( model_->nx_-1 );
	sourceinlsp_->setMaximum( model_->ny_-1 );
	sourcerowsp_->setMaximum( model_->nz_-1 );
	srcstartsp_->setMaximum( std::max(model_->nx_,model_->ny_)-1 );
	srcendsp_->setMaximum( std::max(model_->nx_,model_->ny_)-1 );
	srcfixedsp_->setMaximum( std::max(model_->nx_,model_->ny_)-1 );
	sliceChanged();
	refreshInfo();
    };
    QObject::connect( nxsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [gridChanged](int){ gridChanged(); } );
    QObject::connect( nysp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [gridChanged](int){ gridChanged(); } );
    QObject::connect( nzsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [gridChanged](int){ gridChanged(); } );
    QObject::connect( dxsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [gridChanged](double){ gridChanged(); } );
    QObject::connect( dzsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [gridChanged](double){ gridChanged(); } );
}


void uiGeoDevKitVelModel3DDlg::sliceChanged()
{
    if ( !model_ || !slicecombo_ || !slices_ ) return;
    const bool xz = slicecombo_->currentIndex()==0;
    model_->nx_ = nxsp_->value();
    model_->ny_ = nysp_->value();
    model_->nz_ = nzsp_->value();
    const int maxidx = xz ? model_->ny_-1 : model_->nx_-1;
    QSignalBlocker b( slices_ );
    const int keep = std::clamp( slices_->value(), 0, maxidx );
    slices_->setRange( 0, maxidx );
    slices_->setValue( keep );
    slicelbl_->setText( xz ? QStringLiteral("Y 切片列:")
			   : QStringLiteral("X 切片列:") );
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::refreshLayers()
{
    if ( !layers_ ) return;
    const int keep = layers_->currentRow();
    layers_->clear();
    for ( int k=0; k<model_->layers_.size(); k++ )
    {
	const Layer3D& lyr = model_->layers_[k];
	QString dep = QStringLiteral("全局");
	if ( lyr.bottom_.size()==model_->nx_*model_->ny_ &&
	     !lyr.bottom_.isEmpty() )
	{
	    double sum=0.0;
	    for ( float d : lyr.bottom_ ) sum+=d;
	    dep = QStringLiteral("界面均深 %1 行")
		  .arg( sum/lyr.bottom_.size(), 0, 'f', 1 );
	}
	QListWidgetItem* it = new QListWidgetItem(
	    QStringLiteral("%1  Vp %2  Vs %3  ρ %4  ·  %5")
	      .arg(k+1).arg((int)lyr.vel_).arg((int)lyr.vs_)
	      .arg(qRound(lyr.rho_)).arg(dep) );
	it->setBackground( lyr.color_.lighter(185) );
	it->setForeground( QColor(0x20,0x28,0x34) );
	layers_->addItem( it );
    }
    layers_->setCurrentRow( std::clamp(keep,0,layers_->count()-1) );
    if ( auto* cv = static_cast<Vel3DCanvas*>(canvas_) )
	cv->setActive( layers_->currentRow() );
}


void uiGeoDevKitVelModel3DDlg::refreshFaults()
{
    if ( !faults_ ) return;
    const int keep = faults_->currentRow();
    faults_->clear();
    for ( int fi=0; fi<model_->faults_.size(); fi++ )
    {
	const Fault3D& f = model_->faults_[fi];
	QListWidgetItem* it = new QListWidgetItem(
	    QStringLiteral("F%1  顶列 %2  断距 %3%4 行  倾角 %5°  走向 %6°")
	      .arg(fi+1).arg(f.col_)
	      .arg(f.throw_>=0?QStringLiteral("+"):QString())
	      .arg(qRound(f.throw_))
	      .arg(f.dip_,0,'f',0).arg(f.strike_,0,'f',0) );
	it->setBackground( QColor(0xff,0xf3,0xd8) );
	it->setForeground( QColor(0x40,0x34,0x18) );
	faults_->addItem( it );
    }
    if ( faults_->count()>0 )
	faults_->setCurrentRow( std::clamp(keep,0,faults_->count()-1) );
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::refreshFaultsLabelOnly()
{
    if ( !faults_ ) return;
    const int keep = faults_->currentRow();
    const bool blocked = faults_->blockSignals( true );
    for ( int fi=0; fi<model_->faults_.size() && fi<faults_->count(); fi++ )
    {
	const Fault3D& f = model_->faults_[fi];
	faults_->item(fi)->setText(
	    QStringLiteral("F%1  顶列 %2  断距 %3%4 行  倾角 %5°  走向 %6°")
	      .arg(fi+1).arg(f.col_)
	      .arg(f.throw_>=0?QStringLiteral("+"):QString())
	      .arg(qRound(f.throw_))
	      .arg(f.dip_,0,'f',0).arg(f.strike_,0,'f',0) );
    }
    faults_->blockSignals( blocked );
    if ( keep>=0 && keep<faults_->count() ) faults_->setCurrentRow( keep );
}


void uiGeoDevKitVelModel3DDlg::refreshSources()
{
    if ( !sources_ ) return;
    const int keep = sources_->currentRow();
    const bool blocked = sources_->blockSignals( true );
    sources_->clear();
    for ( int si=0; si<model_->sources_.size(); si++ )
    {
	const Source3D& s = model_->sources_[si];
	QListWidgetItem* it = new QListWidgetItem(
	    QStringLiteral("S%1  sx=%2  sy=%3  sz=%4")
	      .arg(si+1).arg(s.col_+1).arg(s.inl_+1).arg(s.row_+1) );
	it->setBackground( QColor(0xfd,0xe8,0xe8) );
	it->setForeground( QColor(0x5a,0x24,0x24) );
	sources_->addItem( it );
    }
    sources_->blockSignals( blocked );
    if ( sources_->count()>0 )
	sources_->setCurrentRow( std::clamp(keep,0,sources_->count()-1) );
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::refreshInfo()
{
    if ( !infolbl_ ) return;
    model_->nx_ = nxsp_->value();
    model_->ny_ = nysp_->value();
    model_->nz_ = nzsp_->value();
    model_->dx_ = dxsp_->value();
    model_->dz_ = dzsp_->value();
    const std::vector<float> vp = model_->grid();
    const std::vector<float> vs = model_->shear();
    const std::vector<float> rho = model_->density();
    float vmin=1e9f, vmax=-1e9f, smin=1e9f, smax=-1e9f,
	  rmin=1e9f, rmax=-1e9f;
    for ( size_t i=0; i<vp.size(); i++ )
    {
	vmin=std::min(vmin,vp[i]); vmax=std::max(vmax,vp[i]);
	smin=std::min(smin,vs[i]); smax=std::max(smax,vs[i]);
	rmin=std::min(rmin,rho[i]); rmax=std::max(rmax,rho[i]);
    }
    infolbl_->setText( QStringLiteral(
	"三维 %1×%2×%3 · 层 %4 · 断层 %5 · 震源 %6 · Vp %7–%8 · Vs %9–%10 m/s · 密度 %11–%12 kg/m³ · 撤销 %13/重做 %14")
	.arg(model_->nx_).arg(model_->ny_).arg(model_->nz_)
	.arg(model_->layers_.size()).arg(model_->faults_.size())
	.arg(model_->sources_.size())
	.arg(qRound(vmin)).arg(qRound(vmax))
	.arg(qRound(smin)).arg(qRound(smax))
	.arg(qRound(rmin)).arg(qRound(rmax))
	.arg(model_->canUndo()).arg(model_->canRedo()) );
}


void uiGeoDevKitVelModel3DDlg::onLayerSelected()
{
    const int k = layers_->currentRow();
    if ( k>=0 && k<model_->layers_.size() )
    {
	QSignalBlocker b1( velsp_ ), b2( vsp_ ), b3( rhosp_ );
	velsp_->setValue( model_->layers_[k].vel_ );
	vsp_->setValue( model_->layers_[k].vs_ );
	rhosp_->setValue( model_->layers_[k].rho_ );
    }
    if ( auto* cv = static_cast<Vel3DCanvas*>(canvas_) )
	cv->setActive( k );
}


void uiGeoDevKitVelModel3DDlg::onVelocityChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer3D& lyr = model_->layers_[k];
    if ( qAbs(lyr.vel_-(float)velsp_->value())<0.5f ) return;
    model_->pushUndo();
    lyr.vel_ = (float)velsp_->value();
    lyr.color_ = speedColor( lyr.vel_ );
    refreshLayers();
    if ( canvas_ ) canvas_->update();
    refreshInfo();
    log( QStringLiteral("层 %1 Vp 改为 %2 m/s").arg(k+1).arg((int)lyr.vel_) );
}


void uiGeoDevKitVelModel3DDlg::onShearChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer3D& lyr = model_->layers_[k];
    if ( qAbs(lyr.vs_-(float)vsp_->value())<0.5f ) return;
    model_->pushUndo();
    lyr.vs_ = (float)vsp_->value();
    refreshLayers();
    refreshInfo();
    log( QStringLiteral("层 %1 Vs 改为 %2 m/s").arg(k+1).arg((int)lyr.vs_) );
}


void uiGeoDevKitVelModel3DDlg::onDensityChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer3D& lyr = model_->layers_[k];
    if ( qAbs(lyr.rho_-(float)rhosp_->value())<0.05f ) return;
    model_->pushUndo();
    lyr.rho_ = (float)rhosp_->value();
    refreshInfo();
    log( QStringLiteral("层 %1 密度改为 %2 kg/m³")
	 .arg(k+1).arg(lyr.rho_,0,'f',1) );
}


void uiGeoDevKitVelModel3DDlg::recalcDensity()
{
    model_->pushUndo();
    model_->recalcDensityGardner();
    const int k = layers_->currentRow();
    if ( k>=0 && k<model_->layers_.size() )
    {
	QSignalBlocker b( rhosp_ );
	rhosp_->setValue( model_->layers_[k].rho_ );
    }
    refreshLayers(); refreshInfo();
    log( QStringLiteral("已按 Gardner 公式 rho=1000+0.32v 重算所有层密度。") );
}


void uiGeoDevKitVelModel3DDlg::recalcShear()
{
    model_->pushUndo();
    model_->recalcShear( 1.73f );
    const int k = layers_->currentRow();
    if ( k>=0 && k<model_->layers_.size() )
    {
	QSignalBlocker b( vsp_ );
	vsp_->setValue( model_->layers_[k].vs_ );
    }
    refreshLayers(); refreshInfo();
    log( QStringLiteral("已按 Vp/1.73 重算所有层 Vs。") );
}


void uiGeoDevKitVelModel3DDlg::addLayer()
{
    model_->pushUndo();
    const float v = model_->layers_.isEmpty()?2000.f:model_->layers_.back().vel_+200.f;
    Layer3D lyr( QStringLiteral("层 %1").arg(model_->layers_.size()+1),
		 v, speedColor(v) );
    const int nl = model_->layers_.size();
    if ( nl>0 && model_->layers_[nl-1].bottom_.isEmpty() )
	model_->layers_[nl-1].bottom_.fill(
	    (float)model_->nz_*0.75f, model_->nx_*model_->ny_ );
    model_->layers_ += lyr;
    refreshLayers(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("已加层：共 %1 层").arg(model_->layers_.size()) );
}


void uiGeoDevKitVelModel3DDlg::removeLayer()
{
    if ( model_->layers_.size()<=1 )
    {
	log( QStringLiteral("至少保留一层。") );
	return;
    }
    const int k = layers_->currentRow();
    if ( k<0 ) return;
    model_->pushUndo();
    if ( k>0 && k<model_->layers_.size()-1 )
	model_->layers_[k-1].bottom_ = model_->layers_[k].bottom_;
    model_->layers_.remove( k );
    if ( !model_->layers_.isEmpty() )
	model_->layers_.back().bottom_.clear();
    refreshLayers(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("已删除层，剩 %1 层").arg(model_->layers_.size()) );
}


void uiGeoDevKitVelModel3DDlg::moveLayer( int dir )
{
    const int k = layers_->currentRow();
    const int t = k+dir;
    if ( k<0 || t<0 || t>=model_->layers_.size() ) return;
    model_->pushUndo();
    std::swap( model_->layers_[k].vel_, model_->layers_[t].vel_ );
    std::swap( model_->layers_[k].vs_, model_->layers_[t].vs_ );
    std::swap( model_->layers_[k].rho_, model_->layers_[t].rho_ );
    std::swap( model_->layers_[k].color_, model_->layers_[t].color_ );
    std::swap( model_->layers_[k].name_, model_->layers_[t].name_ );
    refreshLayers(); layers_->setCurrentRow( t );
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::flattenBoundary()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size()-1 ) return;
    model_->pushUndo();
    model_->flatten( k, (float)flatsp_->value() );
    refreshLayers(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("层 %1 界面拉平到第 %2 行").arg(k+1).arg(flatsp_->value()) );
}


void uiGeoDevKitVelModel3DDlg::smoothBoundary()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size()-1 ) return;
    QVector<float>& b = model_->layers_[k].bottom_;
    const int nx = model_->nx_, ny = model_->ny_;
    if ( b.size()!=nx*ny ) return;
    model_->pushUndo();
    const QVector<float> s = b;
    for ( int j=0; j<ny; j++ )
	for ( int i=0; i<nx; i++ )
	{
	    float sum=0.f; int cnt=0;
	    for ( int dj=-1; dj<=1; dj++ )
		for ( int di=-1; di<=1; di++ )
		{
		    const int ii=std::clamp(i+di,0,nx-1);
		    const int jj=std::clamp(j+dj,0,ny-1);
		    sum += s[jj*nx+ii]; cnt++;
		}
	    b[j*nx+i] = sum/cnt;
	}
    refreshLayers();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("层 %1 三维界面已平滑").arg(k+1) );
}


void uiGeoDevKitVelModel3DDlg::addFault()
{
    model_->pushUndo();
    const int col = std::clamp( model_->nx_/2, 1, model_->nx_-1 );
    const int idx = model_->addFaultAt( col, 4.f, 0.f, 0.f );
    refreshFaults(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("已加断层 F%1（顶列 %2，断距 4 行）。可设置走向角/倾角成为斜交平面断层。")
	 .arg(idx+1).arg(col) );
}


void uiGeoDevKitVelModel3DDlg::removeFault()
{
    const int k = faults_->currentRow();
    if ( k<0 || k>=model_->faults_.size() )
    {
	log( QStringLiteral("请先选中一条断层。") );
	return;
    }
    model_->pushUndo();
    model_->removeFault( k );
    refreshFaults(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("已删除断层，剩 %1 条。").arg(model_->faults_.size()) );
}


void uiGeoDevKitVelModel3DDlg::onFaultSelected()
{
    const int k = faults_->currentRow();
    if ( k>=0 && k<model_->faults_.size() )
    {
	QSignalBlocker b1(faultcolsp_), b2(faultthrowsp_),
		       b3(faultdipsp_), b4(faultstrikesp_);
	faultcolsp_->setValue( model_->faults_[k].col_ );
	faultthrowsp_->setValue( model_->faults_[k].throw_ );
	faultdipsp_->setValue( model_->faults_[k].dip_ );
	faultstrikesp_->setValue( model_->faults_[k].strike_ );
    }
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::onFaultChanged()
{
    const int k = faults_->currentRow();
    if ( k<0 || k>=model_->faults_.size() ) return;
    Fault3D& f = model_->faults_[k];
    const int nc = std::clamp( faultcolsp_->value(), 1, model_->nx_-1 );
    const float nt = (float)faultthrowsp_->value();
    const float nd = (float)faultdipsp_->value();
    const float ns = (float)faultstrikesp_->value();
    if ( nc==f.col_ && qAbs(nt-f.throw_)<0.05f &&
	 qAbs(nd-f.dip_)<0.05f && qAbs(ns-f.strike_)<0.05f ) return;
    model_->pushUndo();
    f.col_ = nc; f.throw_ = nt; f.dip_ = nd; f.strike_ = ns;
    refreshFaultsLabelOnly(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("断层 F%1：顶列 %2，断距 %3 行，倾角 %4°，走向 %5°")
	 .arg(k+1).arg(nc).arg(nt,0,'f',1).arg(nd,0,'f',1).arg(ns,0,'f',1) );
}


void uiGeoDevKitVelModel3DDlg::onSourceSelected()
{
    const int k = sources_->currentRow();
    if ( k>=0 && k<model_->sources_.size() )
    {
	QSignalBlocker b1(sourcecolsp_), b2(sourceinlsp_), b3(sourcerowsp_);
	sourcecolsp_->setValue( model_->sources_[k].col_ );
	sourceinlsp_->setValue( model_->sources_[k].inl_ );
	sourcerowsp_->setValue( model_->sources_[k].row_ );
    }
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::onSourceChanged()
{
    const int k = sources_->currentRow();
    if ( k<0 || k>=model_->sources_.size() ) return;
    const int nc = std::clamp( sourcecolsp_->value(), 0, model_->nx_-1 );
    const int ni = std::clamp( sourceinlsp_->value(), 0, model_->ny_-1 );
    const int nr = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    Source3D& s = model_->sources_[k];
    if ( nc==s.col_ && ni==s.inl_ && nr==s.row_ ) return;
    model_->pushUndo();
    s.col_ = nc; s.inl_ = ni; s.row_ = nr;
    refreshSources(); refreshInfo();
    log( QStringLiteral("震源 S%1：sx=%2，sy=%3，sz=%4（Fomo 1 基索引）")
	 .arg(k+1).arg(nc+1).arg(ni+1).arg(nr+1) );
}


void uiGeoDevKitVelModel3DDlg::addSource()
{
    model_->pushUndo();
    const int col = std::clamp( sourcecolsp_->value(), 0, model_->nx_-1 );
    const int inl = std::clamp( sourceinlsp_->value(), 0, model_->ny_-1 );
    const int row = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    const int idx = model_->addSource( col, inl, row );
    refreshSources(); refreshInfo();
    log( QStringLiteral("已加震源 S%1：sx=%2，sy=%3，sz=%4。")
	 .arg(idx+1).arg(col+1).arg(inl+1).arg(row+1) );
}


void uiGeoDevKitVelModel3DDlg::removeSource()
{
    const int k = sources_->currentRow();
    if ( k<0 || k>=model_->sources_.size() )
    {
	log( QStringLiteral("请先选中一个震源。") );
	return;
    }
    model_->pushUndo();
    model_->removeSource( k );
    refreshSources(); refreshInfo();
    log( QStringLiteral("已删除震源，剩 %1 个。").arg(model_->sources_.size()) );
}


void uiGeoDevKitVelModel3DDlg::makeSourceLine()
{
    model_->pushUndo();
    const int axis = srcaxisp_->currentIndex()==0 ? 0 : 1;
    const int n = nsrcsp_->value();
    const int a = srcstartsp_->value();
    const int b = srcendsp_->value();
    const int fixed = srcfixedsp_->value();
    const int z = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    model_->setSourcesLine( axis, n, a, b, fixed, fixed, z );
    refreshSources(); refreshInfo();
    log( QStringLiteral("已生成 %1 个震源：%2 %3…%4，固定 %5=%6，sz=%7")
	 .arg(n).arg(axis==0?QStringLiteral("sx"):QStringLiteral("sy"))
	 .arg(std::min(a,b)+1).arg(std::max(a,b)+1)
	 .arg(axis==0?QStringLiteral("sy"):QStringLiteral("sx"))
	 .arg(fixed+1).arg(z+1) );
}


void uiGeoDevKitVelModel3DDlg::exportSources()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出 Fomo 3D 震源参数"), QStringLiteral("fomo_sources_3d.jl"),
	QStringLiteral("Julia / 文本 (*.jl *.txt);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;
    QString err;
    if ( !model_->writeFomoSources( fn, &err ) )
    {
	QMessageBox::warning( this, QStringLiteral("导出失败"), err );
	return;
    }
    log( QStringLiteral("已导出 Fomo 3D 震源参数：%1").arg(fn) );
}


void uiGeoDevKitVelModel3DDlg::undo()
{
    if ( model_->undo() )
    {
	refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
	if ( canvas_ ) canvas_->update();
	log( QStringLiteral("已撤销") );
    }
}


void uiGeoDevKitVelModel3DDlg::redo()
{
    if ( model_->redo() )
    {
	refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
	if ( canvas_ ) canvas_->update();
	log( QStringLiteral("已重做") );
    }
}


void uiGeoDevKitVelModel3DDlg::resetExample()
{
    model_->pushUndo();
    model_->makeExample();
    nxsp_->setValue( model_->nx_ );
    nysp_->setValue( model_->ny_ );
    nzsp_->setValue( model_->nz_ );
    dxsp_->setValue( model_->dx_ );
    dzsp_->setValue( model_->dz_ );
    sliceChanged();
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    log( QStringLiteral("已重置为三维示例：6 层 + 1 条斜交平面断层 + 3 个震源") );
}


void uiGeoDevKitVelModel3DDlg::setGrid( int nx, int ny, int nz, double dx, double dz )
{
    nxsp_->setValue( nx );
    nysp_->setValue( ny );
    nzsp_->setValue( nz );
    dxsp_->setValue( dx );
    dzsp_->setValue( dz );
    model_->nx_ = nx; model_->ny_ = ny; model_->nz_ = nz;
    model_->dx_ = dx; model_->dz_ = dz;
    for ( Layer3D& lyr : model_->layers_ )
	if ( lyr.bottom_.size()!=nx*ny )
	    lyr.bottom_.fill( (float)nz/2, nx*ny );
    sliceChanged();
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModel3DDlg::exportF32()
{
    const QString dir = QFileDialog::getExistingDirectory( this,
	QStringLiteral("选择导出目录") );
    if ( dir.isEmpty() ) return;
    QString err;
    const QString vpf = dir + QStringLiteral("/vp_model.f32");
    const QString vsf = dir + QStringLiteral("/vs_model.f32");
    const QString rhof = dir + QStringLiteral("/rho_model.f32");
    if ( !model_->writeF32( vpf, vsf, rhof, &err ) )
    {
	QMessageBox::warning( this, QStringLiteral("导出失败"), err );
	return;
    }
    log( QStringLiteral("已导出：%1 / %2 / %3").arg(vpf).arg(vsf).arg(rhof) );
}


void uiGeoDevKitVelModel3DDlg::exportPNG()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出切片 PNG"), QStringLiteral("vel_model3d.png"),
	QStringLiteral("PNG (*.png)") );
    if ( fn.isEmpty() ) return;
    canvas_->grab().save( fn );
    log( QStringLiteral("切片图片已导出：%1").arg(fn) );
}


void uiGeoDevKitVelModel3DDlg::setApplyCallback(
    std::function<void(const std::vector<float>&,const std::vector<float>&,
		       const std::vector<float>&,int,int,int,double,
		       const QVector<int>&,const QVector<int>&,
		       const QVector<int>&)> cb )
{
    applycb_ = cb;
    if ( applybtn_ ) applybtn_->setVisible( (bool)cb );
}


void uiGeoDevKitVelModel3DDlg::autoApplyProbe( float rho, float thr )
{
    if ( !model_ ) return;
    if ( !model_->layers_.isEmpty() )
	model_->layers_[0].rho_ = rho;
    if ( !model_->faults_.isEmpty() )
	model_->faults_[0].throw_ = thr;
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
    if ( canvas_ ) canvas_->update();
    if ( applycb_ && applybtn_ )
    {
	log( QStringLiteral("自动验收：已改首层密度=%1、首条断层断距=%2，点击“应用到 Fomo 3D 正演”")
	     .arg(rho,0,'f',0).arg(thr,0,'f',0) );
	applybtn_->click();
    }
    else
	log( QStringLiteral("自动应用跳过：未绑定正演回调或应用按钮不存在") );
}


void uiGeoDevKitVelModel3DDlg::applyToForward()
{
    if ( !applycb_ ) return;
    model_->nx_ = nxsp_->value();
    model_->ny_ = nysp_->value();
    model_->nz_ = nzsp_->value();
    model_->dx_ = dxsp_->value();
    model_->dz_ = dzsp_->value();
    applycb_( model_->grid(), model_->shear(), model_->density(),
	      model_->nx_, model_->ny_, model_->nz_, model_->dx_,
	      model_->sourceCols(), model_->sourceInlines(),
	      model_->sourceRows() );
    log( QStringLiteral("已应用到 Fomo 3D 正演（%1×%2×%3，Vp/Vs/密度，震源 %4 个）。")
	 .arg(model_->nx_).arg(model_->ny_).arg(model_->nz_)
	 .arg(model_->sourceCols().size()) );
}


void uiGeoDevKitVelModel3DDlg::runDemoSteps( const QString& dir )
{
    QDir().mkpath( dir );
    int istep = 0;
    auto shot = [&]( const QString& name )
    {
	++istep;
	log( QStringLiteral("【步骤 %1】%2").arg(istep).arg(name) );
	QApplication::processEvents();
	QApplication::sendPostedEvents();
	grab().save( dir + QStringLiteral("/steps_%1_%2.png")
		     .arg(istep,2,10,QLatin1Char('0')).arg(name) );
    };
    auto refreshAll = [&](){
	refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
	canvas_->update();
	QApplication::processEvents();
    };

    log( QStringLiteral("===== 三维画图建模操作 demo 开始 =====") );
    shot( QStringLiteral("01_打开建模器示例") );

    // 步骤2：选中中间层改 Vp
    if ( model_->layers_.size()>3 )
    {
	layers_->setCurrentRow( 2 );
	onLayerSelected();
	velsp_->setValue( 2800.f );
	onVelocityChanged();
	refreshAll();
    }
    shot( QStringLiteral("02_选层改速度") );

    // 步骤3：在 X-Z 切片把该层底界面画成起伏（y 中部 ±）
    if ( model_->layers_.size()>3 )
    {
	QVector<float>& bot = model_->layers_[2].bottom_;
	for ( int y=0; y<model_->ny_; ++y )
	    for ( int x=0; x<model_->nx_; ++x )
	    {
		const int idx = y*model_->nx_ + x;
		if ( idx<bot.size() )
		    bot[idx] += ( (x/8)%2==0 ? 3.f : -2.f );
	    }
	refreshAll();
    }
    shot( QStringLiteral("03_切片画界面") );

    // 步骤4：改三维断层断距/倾角/走向
    if ( !model_->faults_.isEmpty() )
    {
	faults_->setCurrentRow( 0 );
	onFaultSelected();
	if ( faultthrowsp_ )  faultthrowsp_->setValue( 10.f );
	if ( faultdipsp_ )    faultdipsp_->setValue( 18.f );
	if ( faultstrikesp_ ) faultstrikesp_->setValue( 15.f );
	onFaultChanged();
	refreshAll();
    }
    shot( QStringLiteral("04_调三维断层") );

    // 步骤5：布设沿 X 的等间距震源线
    if ( nsrcsp_ && srcstartsp_ && srcendsp_ )
    {
	nsrcsp_->setValue( 5 );
	srcstartsp_->setValue( 8 );
	srcendsp_->setValue( 52 );
	makeSourceLine();
	refreshAll();
    }
    shot( QStringLiteral("05_布置震源线") );

    // 步骤6：导出 f32 / PNG / 震源，并在有回调时应用回 Fomo
    QString err;
    const bool ok = model_->writeF32(
	dir + QStringLiteral("/painter3d_vp.f32"),
	dir + QStringLiteral("/painter3d_vs.f32"),
	dir + QStringLiteral("/painter3d_rho.f32"), &err );
    model_->writeFomoSources( dir + QStringLiteral("/painter3d_sources.jl"), &err );
    canvas_->grab().save( dir + QStringLiteral("/painter3d_canvas.png") );
    if ( applycb_ ) applyToForward();
    refreshAll();
    shot( QStringLiteral("06_导出并应用回正演") );

    QFile rep( dir + QStringLiteral("/steps_report.txt") );
    if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QTextStream ts( &rep );
	ts << QStringLiteral("grid=%1x%2x%3\nlayers=%4\nfaults=%5\nsources=%6\n")
	      .arg(model_->nx_).arg(model_->ny_).arg(model_->nz_)
	      .arg(model_->layers_.size()).arg(model_->faults_.size())
	      .arg(model_->sources_.size());
	ts << QStringLiteral("has_apply_cb=%1\nwrite_ok=%2\nsteps=%3\n")
	      .arg(applycb_?1:0).arg(ok?1:0).arg(istep);
    }
    log( QStringLiteral("===== 三维画图建模 demo 完成：%1 张 =====").arg(istep) );
    QFile done( dir + QStringLiteral("/steps_done.txt") );
    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
	QTextStream(&done) << QStringLiteral("ok=1\nsteps=%1\n").arg(istep);
}


void uiGeoDevKitVelModel3DDlg::applyDemoModel()
{
    if ( model_->layers_.size()>3 )
    {
	layers_->setCurrentRow( 2 );
	onLayerSelected();
	velsp_->setValue( 2800.f );
	onVelocityChanged();
	QVector<float>& bot = model_->layers_[2].bottom_;
	for ( int y=0; y<model_->ny_; ++y )
	    for ( int x=0; x<model_->nx_; ++x )
	    {
		const int idx = y*model_->nx_ + x;
		if ( idx<bot.size() )
		    bot[idx] += ( (x/8)%2==0 ? 3.f : -2.f );
	    }
    }
    if ( !model_->faults_.isEmpty() )
    {
	faults_->setCurrentRow( 0 );
	onFaultSelected();
	if ( faultthrowsp_ )  faultthrowsp_->setValue( 10.f );
	if ( faultdipsp_ )    faultdipsp_->setValue( 18.f );
	if ( faultstrikesp_ ) faultstrikesp_->setValue( 15.f );
	onFaultChanged();
    }
    if ( nsrcsp_ && srcstartsp_ && srcendsp_ )
    {
	nsrcsp_->setValue( 5 );
	srcstartsp_->setValue( 8 );
	srcendsp_->setValue( 52 );
	makeSourceLine();
    }
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
    canvas_->update();
    QApplication::processEvents();
    if ( applycb_ ) applyToForward();
}
