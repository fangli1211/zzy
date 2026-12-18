/*+
________________________________________________________________________

 层状速度模型“画图建模”对话框 —— 实现。

 画布左/上留坐标轴，右侧是速度色标；鼠标按下后在选中的层界面上
 逐列写入深度（行号），拖动即可画出阶梯状界面。断层按倾角绘制为
 斜线，拖动断层线可改位置/断距；顶部三角仅表示 Fomo 震源。
________________________________________________________________________
-*/

#include "uigeodevkitlelmodel.h"
#include "geodevkitlelmodel.h"

#include <QApplication>
#include <QBrush>
#include <QCheckBox>
#include <QColor>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineF>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPlainTextEdit>
#include <QPolygonF>
#include <QPushButton>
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

using namespace GeoDevLel;


//-----------------------------------------------------------------------
// 画布：绘制层状模型 + 断层线 + 鼠标画界面 / 拖断层
//-----------------------------------------------------------------------
class VelCanvas : public QWidget
{
public:
    explicit VelCanvas( uiGeoDevKitVelModelDlg* dlg )
	: QWidget(dlg), dlg_(dlg), active_(0), drawing_(false),
	  dragfault_(-1), faultmode_(false)
    {
	setMouseTracking( true );
	setMinimumSize( 560, 430 );
	setAutoFillBackground( true );
	QPalette pal;
	pal.setColor( QPalette::Window, QColor(0x0e,0x17,0x21) );
	setPalette( pal );
	setCursor( Qt::CrossCursor );
    }

    void	setActive( int a ) { active_=a; update(); }
    int		active() const { return active_; }
    void	setFaultMode( bool on ) { faultmode_=on; update(); }

protected:
    void paintEvent( QPaintEvent* ) override
    {
	QPainter p( this );
	p.setRenderHint( QPainter::Antialiasing, false );
	const Model* m = dlg_->model_;
	if ( !m || m->nx_<=0 || m->nz_<=0 || m->layers_.isEmpty() )
	{
	    p.setPen( QColor(0x9c,0xac,0xc0) );
	    p.drawText( rect(), Qt::AlignCenter, QStringLiteral("模型为空") );
	    return;
	}

	const QRectF plot = plotRect();
	const double cw = plot.width() / m->nx_;
	const double ch = plot.height() / m->nz_;
	const std::vector<float> vp = m->grid();

	// 色块：逐格填充（grid() 已含断层错断）
	for ( int j=0; j<m->nz_; j++ )
	{
	    const double y = plot.top() + j*ch;
	    for ( int i=0; i<m->nx_; i++ )
		p.fillRect( QRectF(plot.left()+i*cw, y, cw+0.6, ch+0.6),
			    speedColor(vp[(size_t)j*m->nx_+i]) );
	}

	// 网格虚线
	p.setPen( QPen(QColor(0x33,0x3a,0x44),1,Qt::DashLine) );
	for ( int gx=0; gx<=m->nx_; gx+=10 )
	{
	    const double x = plot.left()+gx*cw;
	    p.drawLine( QLineF(x,plot.top(),x,plot.bottom()) );
	}
	for ( int gy=0; gy<=m->nz_; gy+=10 )
	{
	    const double y = plot.top()+gy*ch;
	    p.drawLine( QLineF(plot.left(),y,plot.right(),y) );
	}

	// 层界面折线（boundaryRow 已按倾斜断面叠加断距）
	const int nl = m->layers_.size();
	for ( int k=0; k<nl-1; k++ )
	{
	    QPolygonF poly;
	    for ( int i=0; i<m->nx_; i++ )
	    {
		const float br = m->boundaryRow( k, i );
		poly << QPointF( plot.left()+(i+0.5)*cw,
				 plot.top()+std::clamp((double)br,0.0,(double)m->nz_)*ch );
	    }
	    const bool act = (k==active_ && !faultmode_);
	    p.setPen( QPen( act?QColor(0xff,0x5a,0x5a):QColor(0x20,0x20,0x24),
			    act?2.2:1.2, Qt::SolidLine) );
	    p.drawPolyline( poly );
	}

	// 断层：按倾角绘制斜虚线；顶部三角形留给震源使用
	QFontMetrics fm( font() );
	for ( int fi=0; fi<m->faults_.size(); fi++ )
	{
	    const Fault& f = m->faults_[fi];
	    if ( !f.enabled_ ) continue;
	    QPolygonF line;
	    for ( int j=0; j<=m->nz_; j+=std::max(1,m->nz_/40) )
	    {
		const double x = plot.left()+
			std::clamp((double)m->faultPlaneCol(fi,(float)j),0.0,(double)m->nx_)*cw;
		line << QPointF( x, plot.top()+j*ch );
	    }
	    const bool sel = (fi==dlg_->faults_->currentRow());
	    const QColor fc = sel ? QColor(0xff,0xd1,0x40) : QColor(0xe0,0x8a,0x30);
	    p.setPen( QPen(fc, sel?2.2:1.4, Qt::DashLine) );
	    p.drawPolyline( line );
	    // 选中断层在线段上加一个小方块手柄（不是顶部三角）
	    if ( sel )
	    {
		const double hx = line.value(0).x();
		p.setBrush( QBrush(fc) );
		p.setPen( Qt::NoPen );
		p.drawRect( QRectF(hx-4,plot.top()+ch*2,8,8) );
		p.setBrush( Qt::NoBrush );
	    }
	    // 断距标注（含倾角）
	    const QString lbl = QStringLiteral("F%1 %2%3行 / %4°")
		.arg(fi+1).arg(f.throw_>=0?QStringLiteral("+"):QString())
		.arg(qRound(f.throw_)).arg(f.dip_,0,'f',0);
	    p.setPen( QColor(0x1a,0x1a,0x1e) );
	    const int tw = fm.horizontalAdvance(lbl);
	    p.fillRect( QRectF(line.value(0).x()+3,plot.top()+4,tw+6,fm.height()+4),
			QColor(0xff,0xe9,0xb0) );
	    p.drawText( QRectF(line.value(0).x()+6,plot.top()+4,tw,fm.height()+4),
			Qt::AlignLeft, lbl );
	}

	// 顶部红色倒三角 = 震源（位置由 Model::sources_ 定义）
	p.setPen( QPen(QColor(0xd8,0x30,0x30),1) );
	p.setBrush( QBrush(QColor(0xd8,0x30,0x30)) );
	for ( const Source& s : m->sources_ )
	{
	    if ( !s.enabled_ ) continue;
	    const double x = plot.left()+(std::clamp(s.col_,0,m->nx_-1)+0.5)*cw;
	    const double y = plot.top()-5;
	    QPolygonF tri;
	    tri << QPointF(x,y+6) << QPointF(x-4,y) << QPointF(x+4,y);
	    p.drawPolygon( tri );
	    const double sy = plot.top()+std::clamp((double)s.row_,0.0,(double)m->nz_)*ch;
	    p.drawLine( QLineF(x,y+6,x,sy) );
	}
	p.setBrush( Qt::NoBrush );

	// 坐标轴刻度
	p.setPen( QColor(0xc9,0xd8,0xeb) );
	for ( int gx=0; gx<=m->nx_; gx+=10 )
	{
	    const double x = plot.left()+gx*cw;
	    const QString s = QString::number( qRound(gx*m->dx_) );
	    p.drawText( QRectF(x-fm.horizontalAdvance(s)/2.0,plot.bottom()+3,
			       fm.horizontalAdvance(s)+2,16), s );
	}
	const double xmax = (m->nx_-1)*m->dx_;
	const double ymax = (m->nz_-1)*m->dz_;
	p.drawText( QRectF(plot.right()-70,plot.bottom()+22,70,16),
		    QStringLiteral("距离 m · %1").arg(qRound(xmax)) );
	for ( int gy=0; gy<=m->nz_; gy+=10 )
	{
	    const double y = plot.top()+gy*ch;
	    const QString s = QString::number( qRound(gy*m->dz_) );
	    p.drawText( QRectF(plot.left()-fm.horizontalAdvance(s)-6,y-fm.height()/2.0,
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

	// 右侧速度色标
	const QRectF cb( plot.right()+18, plot.top(), 16, plot.height() );
	p.setBrush( Qt::NoBrush );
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
	Model* m = dlg_->model_;
	if ( !m ) return;
	if ( e->button()!=Qt::LeftButton ) return;
	const QRectF plot = plotRect();
	if ( !plot.contains(e->pos()) && e->pos().y()>plot.top()-24 ) return;

	if ( faultmode_ )
	{
	    // 找最近的倾斜断层线（到折线段的像素距离 12 px 内）
	    const double cw = plot.width()/m->nx_;
	    const double ch = plot.height()/m->nz_;
	    int best=-1; double bd=1e9;
	    for ( int fi=0; fi<m->faults_.size(); fi++ )
	    {
		if ( !m->faults_[fi].enabled_ ) continue;
		QPointF prev;
		bool haveprev = false;
		for ( int j=0; j<=m->nz_; j+=std::max(1,m->nz_/40) )
		{
		    const QPointF cur(
			plot.left()+std::clamp((double)m->faultPlaneCol(fi,(float)j),
					       0.0,(double)m->nx_)*cw,
			plot.top()+j*ch );
		    if ( haveprev )
		    {
			const double vx = cur.x()-prev.x();
			const double vy = cur.y()-prev.y();
			const double len2 = vx*vx+vy*vy;
			double t = len2>0.0
			    ? ((e->pos().x()-prev.x())*vx+
			       (e->pos().y()-prev.y())*vy)/len2
			    : 0.0;
			t = std::clamp( t, 0.0, 1.0 );
			const double dx = e->pos().x()-(prev.x()+t*vx);
			const double dy = e->pos().y()-(prev.y()+t*vy);
			const double d = std::sqrt( dx*dx+dy*dy );
			if ( d<bd ) { bd=d; best=fi; }
		    }
		    prev=cur; haveprev=true;
		}
	    }
	    if ( best>=0 && bd<12.0 )
	    {
		m->pushUndo();
		dragfault_ = best;
		dragstartcol_ = m->faults_[best].col_;
		dragstartthrow_ = m->faults_[best].throw_;
		dragstartdip_ = m->faults_[best].dip_;
		dragstartx_ = e->pos().x();
		dragstarty_ = e->pos().y();
		dlg_->faults_->setCurrentRow( best );
		dlg_->onFaultSelected();
		return;
	    }
	    dlg_->log( QStringLiteral("断层模式：请拖动橙色/黄色斜断层线（12 像素内）；倾角请用左侧输入框调整。") );
	    return;
	}

	if ( active_<0 || active_>=m->layers_.size()-1 )
	{
	    dlg_->log( QStringLiteral("请先在左侧选择一个可编辑的层界面（最后一层没有底界面）。") );
	    return;
	}
	m->pushUndo();
	drawing_ = true;
	lastcol_ = -1;
	applyAt( e->pos() );
    }

    void mouseMoveEvent( QMouseEvent* e ) override
    {
	if ( dragfault_>=0 )
	{
	    Model* m = dlg_->model_;
	    const QRectF plot = plotRect();
	    const double cw = plot.width()/m->nx_;
	    const double ch = plot.height()/m->nz_;
	    // 水平拖动改位置（列），垂直拖动改断距（行）
	    const int dcol = qRound((e->pos().x()-dragstartx_)/cw);
	    const int drow = qRound((e->pos().y()-dragstarty_)/ch);
	    const int newcol = std::clamp(dragstartcol_+dcol, 1, m->nx_-1);
	    const float newthrow = dragstartthrow_ + (float)drow;
	    const float newdip = dragstartdip_;
	    m->setFault( dragfault_, newcol, newthrow, newdip );
	    {
		QSignalBlocker b1(dlg_->faultcolsp_), b2(dlg_->faultthrowsp_),
			       b3(dlg_->faultdipsp_);
		dlg_->faultcolsp_->setValue(newcol);
		dlg_->faultthrowsp_->setValue((double)newthrow);
		dlg_->faultdipsp_->setValue((double)newdip);
	    }
	    dlg_->refreshFaultsLabelOnly();
	    update();
	    return;
	}
	if ( drawing_ ) applyAt( e->pos() );
    }

    void mouseReleaseEvent( QMouseEvent* ) override
    {
	if ( dragfault_>=0 )
	{
	    const Fault& f = dlg_->model_->faults_[dragfault_];
	    dlg_->log( QStringLiteral("断层 F%1：位置列 %2，断距 %3 行，倾角 %4°")
		      .arg(dragfault_+1).arg(f.col_).arg(f.throw_)
		      .arg(f.dip_,0,'f',0) );
	    dragfault_ = -1;
	    dlg_->refreshInfo();
	    return;
	}
	if ( !drawing_ ) return;
	drawing_ = false;
	dlg_->refreshLayers();
	dlg_->refreshInfo();
    }

private:
    QRectF plotRect() const
    {
	return QRectF( 56, 30, width()-56-74, height()-30-48 );
    }

    void applyAt( const QPoint& pos )
    {
	Model* m = dlg_->model_;
	if ( !m || m->nx_<=0 || m->nz_<=0 ) return;
	const QRectF plot = plotRect();
	if ( !plot.contains(pos) ) return;

	const double cw = plot.width()/m->nx_;
	const double ch = plot.height()/m->nz_;
	int col = (int)std::floor((pos.x()-plot.left())/cw);
	int row = (int)std::lround((pos.y()-plot.top())/ch);
	col = std::clamp(col,0,m->nx_-1);
	row = std::clamp(row,0,m->nz_);

	// 层界面折线画的是“基础界面 + 累计断距”，写回时减去该深度的断距
	const float o = m->offsetAt( col, (float)row );
	int baserow = qRound((float)row - o);
	baserow = std::clamp(baserow, 0, m->nz_);

	const int k = active_;
	if ( k>0 && !m->layers_[k-1].bottom_.isEmpty() )
	    baserow = std::max( baserow, qRound(m->layers_[k-1].bottom_.value(col)) );
	if ( k+1 < m->layers_.size()-1 && !m->layers_[k+1].bottom_.isEmpty() )
	    baserow = std::min( baserow, qRound(m->layers_[k+1].bottom_.value(col)) );

	QVector<float>& b = m->layers_[k].bottom_;
	if ( b.size()!=m->nx_ ) b.fill( (float)m->nz_/2, m->nx_ );

	if ( lastcol_>=0 && std::abs(col-lastcol_)>1 )
	{
	    const int a = std::min(lastcol_,col), z = std::max(lastcol_,col);
	    for ( int i=a; i<=z; i++ ) b[i] = (float)baserow;
	}
	b[col] = (float)baserow;
	lastcol_ = col;
	update();
    }

    uiGeoDevKitVelModelDlg*	dlg_;
    int				active_;
    bool			drawing_;
    bool			faultmode_;
    int				lastcol_ = -1;
    int				dragfault_ = -1;
    int				dragstartcol_ = 0;
    float			dragstartthrow_ = 0.f;
    float			dragstartdip_ = 0.f;
    int				dragstartx_ = 0;
    int				dragstarty_ = 0;
};


//-----------------------------------------------------------------------
// 对话框
//-----------------------------------------------------------------------
static uiGeoDevKitVelModelDlg* theveldlg = nullptr;

uiGeoDevKitVelModelDlg::uiGeoDevKitVelModelDlg( QWidget* p )
    : QDialog(p)
{
    setWindowTitle( QStringLiteral("速度模型画图建模") );
    setWindowFlags( windowFlags() | Qt::WindowMaximizeButtonHint );
    model_ = new Model;
    model_->makeExample();
    buildUI();
    refreshLayers();
    refreshFaults();
    refreshSources();
    refreshInfo();
}


uiGeoDevKitVelModelDlg::~uiGeoDevKitVelModelDlg()
{
    delete model_;
    if ( theveldlg==this ) theveldlg = nullptr;
}


void uiGeoDevKitVelModelDlg::showDlg()
{
    if ( !theveldlg )
    {
	theveldlg = new uiGeoDevKitVelModelDlg;
	theveldlg->setAttribute( Qt::WA_DeleteOnClose );
    }
    theveldlg->show();
    theveldlg->raise();
    theveldlg->activateWindow();

    // 分步截图（操作手册）：先抓示例模型，再抓改密度/断距后的状态。
    const QByteArray stepsenv = qgetenv( "OD_GEODEVKIT_VELMODEL_STEPS" );
    if ( !stepsenv.isEmpty() )
    {
	QTimer::singleShot( 1200, theveldlg, [stepsenv](){
	    if ( !theveldlg ) return;
	    const QString dir = QString::fromLocal8Bit( stepsenv.constData() );
	    QDir().mkpath( dir );
	    QApplication::processEvents();
	    theveldlg->grab().save( dir + QStringLiteral("/steps_01_示例模型.png") );
	    if ( !theveldlg->model_->layers_.isEmpty() )
		theveldlg->model_->layers_[0].rho_ = 2600.f;
	    if ( !theveldlg->model_->faults_.isEmpty() )
		theveldlg->model_->faults_[0].throw_ = 15.f;
	    theveldlg->refreshLayers();
	    theveldlg->refreshFaults();
	    theveldlg->refreshSources();
	    theveldlg->refreshInfo();
	    QApplication::processEvents();
	    theveldlg->grab().save( dir + QStringLiteral("/steps_02_改密度断距.png") );
	    theveldlg->canvas_->grab().save( dir + QStringLiteral("/steps_03_画布.png") );
	    QFile done( dir + QStringLiteral("/steps_done.txt") );
	    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
		QTextStream(&done) << QStringLiteral("ok=1\nsteps=3\n");
	} );
    }

    // 操作手册 §5 分步操作 demo（选层/画界面/断层/震源/应用导出）。
    const QByteArray demoenv = qgetenv( "OD_GEODEVKIT_VELMODEL_DEMO" );
    if ( !demoenv.isEmpty() )
    {
	QTimer::singleShot( 1200, theveldlg, [demoenv](){
	    if ( !theveldlg ) return;
	    theveldlg->runDemoSteps(
		QString::fromLocal8Bit( demoenv.constData() ) );
	} );
    }

    // 自动验收：OD_GEODEVKIT_VELMODEL_AUTO=<目录> 时延迟截图并导出模型。
    const QByteArray autoenv = qgetenv( "OD_GEODEVKIT_VELMODEL_AUTO" );
    if ( !autoenv.isEmpty() )
	QTimer::singleShot( 1200, theveldlg, [autoenv](){
	    if ( !theveldlg ) return;
	    const QString dir = QString::fromLocal8Bit( autoenv.constData() );
	    QDir().mkpath( dir );
	    // 可选数值验收钩子：只在 OD_GEODEVKIT_VELMODEL_PROBE=1 时注入，
	    // 给首层一个不同于 Gardner 的密度、把 F1 断距改成 15 行，
	    // 用于证明“自定义密度 / 可调断距”确实写进了导出的 f32。
	    if ( qgetenv("OD_GEODEVKIT_VELMODEL_PROBE")=="1" )
	    {
		if ( !theveldlg->model_->layers_.isEmpty() )
		    theveldlg->model_->layers_[0].rho_ = 2600.f;
		if ( !theveldlg->model_->faults_.isEmpty() )
		    theveldlg->model_->faults_[0].throw_ = 15.f;
		theveldlg->refreshLayers();
		theveldlg->refreshFaults();
		theveldlg->refreshSources();
		theveldlg->refreshInfo();
	    }
	    theveldlg->grab().save( dir + QStringLiteral("/velmodel.png") );
	    QString err;
	    theveldlg->model_->writeF32(
		dir + QStringLiteral("/vel_model.f32"),
		dir + QStringLiteral("/rho_model.f32"), &err );
	    QFile rep( dir + QStringLiteral("/velmodel_report.txt") );
	    if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
	    {
		QTextStream ts( &rep );
		ts << QStringLiteral("nx=%1\nnz=%2\nlayers=%3\nfaults=%4\nsources=%5\n")
		      .arg(theveldlg->model_->nx_)
		      .arg(theveldlg->model_->nz_)
		      .arg(theveldlg->model_->layers_.size())
		      .arg(theveldlg->model_->faults_.size())
		      .arg(theveldlg->model_->sources_.size());
		for ( int k=0; k<theveldlg->model_->layers_.size(); k++ )
		ts << QStringLiteral("layer%1=vp%2 vs%3 rho%4\n")
			  .arg(k+1)
			  .arg(theveldlg->model_->layers_[k].vel_)
			  .arg(theveldlg->model_->layers_[k].vs_)
			  .arg(theveldlg->model_->layers_[k].rho_);
		for ( int fi=0; fi<theveldlg->model_->faults_.size(); fi++ )
		{
		    const Fault& f = theveldlg->model_->faults_[fi];
		    ts << QStringLiteral("fault%1=topcol%2 throw%3 dip%4\n")
			      .arg(fi+1).arg(f.col_).arg(f.throw_).arg(f.dip_);
		}
		QStringList sxlist, szlist;
		for ( int s : theveldlg->model_->sourceCols() )
		    sxlist << QString::number(s);
		for ( int s : theveldlg->model_->sourceRows() )
		    szlist << QString::number(s);
		ts << QStringLiteral("sx=[%1]\nsz=[%2]\n")
		      .arg(sxlist.join(QStringLiteral(",")))
		      .arg(szlist.join(QStringLiteral(",")));
		theveldlg->model_->writeFomoSources(
		    dir + QStringLiteral("/fomo_sources.jl") );
		ts << QStringLiteral("error=%1\n").arg(err);
	    }
	} );
}


void uiGeoDevKitVelModelDlg::log( const QString& msg )
{
    if ( logfld_ ) logfld_->appendPlainText( msg );
}


void uiGeoDevKitVelModelDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );

    QHBoxLayout* hdr = new QHBoxLayout;
    QLabel* title = new QLabel( QStringLiteral("层状速度 · 密度 · 断层模型 · 画界面建模") );
    title->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;color:#334c6b;") );
    hdr->addWidget( title ); hdr->addStretch(1);
    QLabel* hint = new QLabel( QStringLiteral(
	"选层→拖动画界面；斜线=断层，顶部红三角=震源") );
    hint->setStyleSheet( QStringLiteral("color:#687b92;font-size:11px;") );
    hdr->addWidget( hint );
    root->addLayout( hdr );

    QHBoxLayout* mid = new QHBoxLayout;
    QVBoxLayout* left = new QVBoxLayout;

    // 网格
    QGroupBox* gridgrp = new QGroupBox( QStringLiteral("网格") );
    QFormLayout* gl = new QFormLayout( gridgrp );
    nxsp_ = new QSpinBox; nxsp_->setRange(16,1024); nxsp_->setValue(model_->nx_);
    nzsp_ = new QSpinBox; nzsp_->setRange(16,1024); nzsp_->setValue(model_->nz_);
    dxsp_ = new QDoubleSpinBox; dxsp_->setRange(0.1,1000); dxsp_->setDecimals(2);
    dxsp_->setValue(model_->dx_); dxsp_->setSuffix( QStringLiteral(" m") );
    dzsp_ = new QDoubleSpinBox; dzsp_->setRange(0.1,1000); dzsp_->setDecimals(2);
    dzsp_->setValue(model_->dz_); dzsp_->setSuffix( QStringLiteral(" m") );
    gl->addRow( QStringLiteral("nx（列）:"), nxsp_ );
    gl->addRow( QStringLiteral("nz（行）:"), nzsp_ );
    gl->addRow( QStringLiteral("dx:"), dxsp_ );
    gl->addRow( QStringLiteral("dz:"), dzsp_ );
    left->addWidget( gridgrp );

    // 层：速度 + 密度
    QGroupBox* laygrp = new QGroupBox( QStringLiteral("层（自上而下）· Vp / Vs / 密度") );
    QVBoxLayout* ll = new QVBoxLayout( laygrp );
    layers_ = new QListWidget;
    layers_->setMinimumHeight( 150 );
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

    flatsp_ = new QSpinBox; flatsp_->setRange(0,1024); flatsp_->setValue(35);
    QHBoxLayout* fml = new QHBoxLayout;
    QPushButton* flatbtn = new QPushButton( QStringLiteral("界面拉平到行") );
    QPushButton* smbtn = new QPushButton( QStringLiteral("平滑界面") );
    fml->addWidget(flatbtn); fml->addWidget(flatsp_,1); fml->addWidget(smbtn);
    ll->addLayout( fml );
    left->addWidget( laygrp );

    // 断层（可倾斜）
    QGroupBox* fltgrp = new QGroupBox( QStringLiteral("断层 / 错断 / 倾角") );
    QVBoxLayout* fl = new QVBoxLayout( fltgrp );
    faults_ = new QListWidget;
    faults_->setMinimumHeight( 60 );
    faults_->setMaximumHeight( 88 );
    fl->addWidget( faults_ );
    faultmode_ = new QCheckBox( QStringLiteral("调整断层模式（勾选后拖画布斜线改位置/断距）") );
    fl->addWidget( faultmode_ );
    faultcolsp_ = new QSpinBox; faultcolsp_->setRange(1,1023);
    faultthrowsp_ = new QDoubleSpinBox; faultthrowsp_->setRange(-200,200);
    faultthrowsp_->setDecimals(1); faultthrowsp_->setSuffix( QStringLiteral(" 行") );
    faultdipsp_ = new QDoubleSpinBox; faultdipsp_->setRange(-85,85);
    faultdipsp_->setDecimals(1); faultdipsp_->setSuffix( QStringLiteral("°") );
    QFormLayout* ff = new QFormLayout;
    ff->addRow( QStringLiteral("顶部位置(列):"), faultcolsp_ );
    ff->addRow( QStringLiteral("断距(+下降):"), faultthrowsp_ );
    ff->addRow( QStringLiteral("倾角(0直立):"), faultdipsp_ );
    fl->addLayout( ff );
    QHBoxLayout* fb = new QHBoxLayout;
    QPushButton* addfbtn = new QPushButton( QStringLiteral("＋ 加断层") );
    QPushButton* delfbtn = new QPushButton( QStringLiteral("－ 删断层") );
    fb->addWidget(addfbtn); fb->addWidget(delfbtn);
    fl->addLayout( fb );
    left->addWidget( fltgrp );

    // 震源位置与排布（Fomo sx/sz）
    QGroupBox* srcgrp = new QGroupBox( QStringLiteral("震源位置 / 排布（Fomo sx,sz）") );
    QVBoxLayout* sl = new QVBoxLayout( srcgrp );
    sources_ = new QListWidget;
    sources_->setMinimumHeight( 54 );
    sources_->setMaximumHeight( 76 );
    sl->addWidget( sources_ );
    sourcecolsp_ = new QSpinBox; sourcecolsp_->setRange(0,1023);
    sourcerowsp_ = new QSpinBox; sourcerowsp_->setRange(0,1023);
    QFormLayout* sf = new QFormLayout;
    sf->addRow( QStringLiteral("震源列 sx:"), sourcecolsp_ );
    sf->addRow( QStringLiteral("震源行 sz:"), sourcerowsp_ );
    sl->addLayout( sf );
    nsrcsp_ = new QSpinBox; nsrcsp_->setRange(1,64); nsrcsp_->setValue(5);
    srcstartsp_ = new QSpinBox; srcstartsp_->setRange(0,1023); srcstartsp_->setValue(10);
    srcendsp_ = new QSpinBox; srcendsp_->setRange(0,1023); srcendsp_->setValue(110);
    QFormLayout* saf = new QFormLayout;
    saf->addRow( QStringLiteral("等间距炮数:"), nsrcsp_ );
    saf->addRow( QStringLiteral("起始列:"), srcstartsp_ );
    saf->addRow( QStringLiteral("结束列:"), srcendsp_ );
    sl->addLayout( saf );
    QHBoxLayout* sb = new QHBoxLayout;
    QPushButton* addsbtn = new QPushButton( QStringLiteral("＋ 加震源") );
    QPushButton* delbtn2 = new QPushButton( QStringLiteral("－ 删震源") );
    QPushButton* arraybtn = new QPushButton( QStringLiteral("生成等间距") );
    sb->addWidget(addsbtn); sb->addWidget(delbtn2); sb->addWidget(arraybtn);
    sl->addLayout( sb );
    QPushButton* expsrcbtn = new QPushButton( QStringLiteral("导出 Fomo sx/sz…") );
    sl->addWidget( expsrcbtn );
    left->addWidget( srcgrp );

    QGroupBox* hisgrp = new QGroupBox( QStringLiteral("撤销 / 重置") );
    QHBoxLayout* hl = new QHBoxLayout( hisgrp );
    QPushButton* undobtn = new QPushButton( QStringLiteral("↶ 撤销") );
    QPushButton* redobtn = new QPushButton( QStringLiteral("↷ 重做") );
    QPushButton* exbtn = new QPushButton( QStringLiteral("示例模型") );
    hl->addWidget(undobtn); hl->addWidget(redobtn); hl->addWidget(exbtn);
    left->addWidget( hisgrp );

    QGroupBox* iogrp = new QGroupBox( QStringLiteral("导入 / 导出") );
    QVBoxLayout* il = new QVBoxLayout( iogrp );
    nlaysp_ = new QSpinBox; nlaysp_->setRange(1,20); nlaysp_->setValue(9);
    QFormLayout* nf = new QFormLayout;
    nf->addRow( QStringLiteral("导入时分层数:"), nlaysp_ );
    il->addLayout( nf );
    QPushButton* impbtn = new QPushButton( QStringLiteral("从 f32 网格导入…") );
    QPushButton* expbtn = new QPushButton( QStringLiteral("导出 vp/rho f32…") );
    QPushButton* pngbtn = new QPushButton( QStringLiteral("导出模型 PNG…") );
    il->addWidget(impbtn); il->addWidget(expbtn); il->addWidget(pngbtn);
    left->addWidget( iogrp );

    left->addStretch(1);
    mid->addLayout( left );

    QVBoxLayout* right = new QVBoxLayout;
    canvas_ = new VelCanvas( this );
    right->addWidget( canvas_, 1 );
    infolbl_ = new QLabel( QStringLiteral("就绪") );
    infolbl_->setStyleSheet( QStringLiteral("color:#9cacc0;font-size:12px;") );
    right->addWidget( infolbl_ );
    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumHeight( 92 );
    right->addWidget( logfld_ );
    mid->addLayout( right );
    root->addLayout( mid, 1 );

    QHBoxLayout* bot = new QHBoxLayout;
    QPushButton* closebtn = new QPushButton( QStringLiteral("关闭") );
    bot->addStretch(1);
    applybtn_ = new QPushButton( QStringLiteral("应用到 Fomo 正演") );
    applybtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;font-weight:600;") );
    applybtn_->setVisible( false );
    bot->addWidget( applybtn_ );
    bot->addWidget( closebtn );
    root->addLayout( bot );

    // 信号
    QObject::connect( closebtn, &QPushButton::clicked, this, &QDialog::close );
    QObject::connect( layers_, &QListWidget::currentRowChanged, this,
		      [this](int){ onLayerSelected(); } );
    QObject::connect( velsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onVelocityChanged(); } );
    QObject::connect( vsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onShearChanged(); } );
    QObject::connect( rhosp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onDensityChanged(); } );
    QObject::connect( recalcbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModelDlg::recalcDensity );
    QObject::connect( recalcvsbtn, &QPushButton::clicked, this,
		      &uiGeoDevKitVelModelDlg::recalcShear );
    QObject::connect( addbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::addLayer );
    QObject::connect( delbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::removeLayer );
    QObject::connect( upbtn, &QPushButton::clicked, this, [this](){ moveLayer(-1); } );
    QObject::connect( dnbtn, &QPushButton::clicked, this, [this](){ moveLayer(1); } );
    QObject::connect( flatbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::flattenBoundary );
    QObject::connect( smbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::smoothBoundary );
    QObject::connect( faults_, &QListWidget::currentRowChanged, this,
		      [this](int){ onFaultSelected(); } );
    QObject::connect( faultcolsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( faultthrowsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( faultdipsp_, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
		      this, [this](){ onFaultChanged(); } );
    QObject::connect( addfbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::addFault );
    QObject::connect( delfbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::removeFault );
    QObject::connect( faultmode_, &QCheckBox::toggled, this,
		      [this](bool on){ static_cast<VelCanvas*>(canvas_)->setFaultMode(on);
				       refreshLayers(); } );
    QObject::connect( sources_, &QListWidget::currentRowChanged, this,
		      [this](int){ onSourceSelected(); } );
    QObject::connect( sourcecolsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onSourceChanged(); } );
    QObject::connect( sourcerowsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){ onSourceChanged(); } );
    QObject::connect( addsbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::addSource );
    QObject::connect( delbtn2, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::removeSource );
    QObject::connect( arraybtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::makeSourceArray );
    QObject::connect( expsrcbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::exportSources );
    QObject::connect( undobtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::undo );
    QObject::connect( redobtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::redo );
    QObject::connect( exbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::resetExample );
    QObject::connect( impbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::importF32 );
    QObject::connect( expbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::exportF32 );
    QObject::connect( pngbtn, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::exportPNG );
    QObject::connect( applybtn_, &QPushButton::clicked, this, &uiGeoDevKitVelModelDlg::applyToForward );
    QObject::connect( nxsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){
			  faultcolsp_->setMaximum(nxsp_->value()-1);
			  sourcecolsp_->setMaximum(nxsp_->value()-1);
			  srcendsp_->setMaximum(nxsp_->value()-1);
			  refreshInfo(); canvas_->update(); } );
    QObject::connect( nzsp_, QOverload<int>::of(&QSpinBox::valueChanged),
		      this, [this](){
			  sourcerowsp_->setMaximum(nzsp_->value()-1);
			  refreshInfo(); canvas_->update(); } );
}


void uiGeoDevKitVelModelDlg::refreshLayers()
{
    if ( !layers_ ) return;
    const int keep = layers_->currentRow();
    layers_->clear();
    for ( int k=0; k<model_->layers_.size(); k++ )
    {
	const Layer& lyr = model_->layers_[k];
	QString dep = QStringLiteral("全局");
	if ( !lyr.bottom_.isEmpty() )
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
    if ( auto* cv = static_cast<VelCanvas*>(canvas_) )
	cv->setActive( layers_->currentRow() );
}


void uiGeoDevKitVelModelDlg::refreshFaults()
{
    if ( !faults_ ) return;
    const int keep = faults_->currentRow();
    faults_->clear();
    for ( int fi=0; fi<model_->faults_.size(); fi++ )
    {
	const Fault& f = model_->faults_[fi];
	QListWidgetItem* it = new QListWidgetItem(
	    QStringLiteral("F%1  顶列 %2  断距 %3 行  倾角 %4°")
	      .arg(fi+1).arg(f.col_)
	      .arg(QStringLiteral("%1%2").arg(f.throw_>=0?QStringLiteral("+"):QString())
		   .arg(qRound(f.throw_)))
	      .arg(f.dip_,0,'f',0) );
	it->setBackground( QColor(0xff,0xf3,0xd8) );
	it->setForeground( QColor(0x40,0x34,0x18) );
	faults_->addItem( it );
    }
    if ( faults_->count()>0 )
	faults_->setCurrentRow( std::clamp(keep,0,faults_->count()-1) );
    canvas_->update();
}


void uiGeoDevKitVelModelDlg::refreshFaultsLabelOnly()
{
    if ( !faults_ ) return;
    const int keep = faults_->currentRow();
    const bool blocked = faults_->blockSignals( true );
    for ( int fi=0; fi<model_->faults_.size() && fi<faults_->count(); fi++ )
    {
	const Fault& f = model_->faults_[fi];
	faults_->item(fi)->setText(
	    QStringLiteral("F%1  顶列 %2  断距 %3 行  倾角 %4°")
	      .arg(fi+1).arg(f.col_)
	      .arg(QStringLiteral("%1%2").arg(f.throw_>=0?QStringLiteral("+"):QString())
		   .arg(qRound(f.throw_)))
	      .arg(f.dip_,0,'f',0) );
    }
    faults_->blockSignals( blocked );
    if ( keep>=0 && keep<faults_->count() ) faults_->setCurrentRow( keep );
}


void uiGeoDevKitVelModelDlg::refreshSources()
{
    if ( !sources_ ) return;
    const int keep = sources_->currentRow();
    const bool blocked = sources_->blockSignals( true );
    sources_->clear();
    for ( int si=0; si<model_->sources_.size(); si++ )
    {
	const Source& s = model_->sources_[si];
	QListWidgetItem* it = new QListWidgetItem(
	    QStringLiteral("S%1  sx=%2  sz=%3")
	      .arg(si+1).arg(s.col_+1).arg(s.row_+1) );
	it->setBackground( QColor(0xfd,0xe8,0xe8) );
	it->setForeground( QColor(0x5a,0x24,0x24) );
	sources_->addItem( it );
    }
    sources_->blockSignals( blocked );
    if ( sources_->count()>0 )
	sources_->setCurrentRow( std::clamp(keep,0,sources_->count()-1) );
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModelDlg::refreshInfo()
{
    if ( !infolbl_ ) return;
    model_->nx_ = nxsp_->value();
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
	"网格 %1×%2 · 层 %3 · 断层 %4 · 震源 %5 · Vp %6–%7 · Vs %8–%9 m/s · 密度 %10–%11 kg/m³ · 撤销 %12 / 重做 %13")
	.arg(model_->nx_).arg(model_->nz_)
	.arg(model_->layers_.size()).arg(model_->faults_.size())
	.arg(model_->sources_.size())
	.arg(qRound(vmin)).arg(qRound(vmax))
	.arg(qRound(smin)).arg(qRound(smax))
	.arg(qRound(rmin)).arg(qRound(rmax))
	.arg(model_->canUndo()).arg(model_->canRedo()) );
}


void uiGeoDevKitVelModelDlg::onLayerSelected()
{
    const int k = layers_->currentRow();
    if ( k>=0 && k<model_->layers_.size() )
    {
	QSignalBlocker b1( velsp_ ), b2( vsp_ ), b3( rhosp_ );
	velsp_->setValue( model_->layers_[k].vel_ );
	vsp_->setValue( model_->layers_[k].vs_ );
	rhosp_->setValue( model_->layers_[k].rho_ );
    }
    if ( auto* cv = static_cast<VelCanvas*>(canvas_) )
	cv->setActive( k );
}


void uiGeoDevKitVelModelDlg::onVelocityChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer& lyr = model_->layers_[k];
    if ( qAbs(lyr.vel_-(float)velsp_->value())<0.5f ) return;
    model_->pushUndo();
    lyr.vel_ = (float)velsp_->value();
    lyr.color_ = speedColor( lyr.vel_ );
    refreshLayers();
    canvas_->update();
    refreshInfo();
    log( QStringLiteral("层 %1 速度改为 %2 m/s").arg(k+1).arg((int)lyr.vel_) );
}


void uiGeoDevKitVelModelDlg::onShearChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer& lyr = model_->layers_[k];
    if ( qAbs(lyr.vs_-(float)vsp_->value())<0.5f ) return;
    model_->pushUndo();
    lyr.vs_ = (float)vsp_->value();
    refreshLayers();
    refreshInfo();
    log( QStringLiteral("层 %1 Vs 改为 %2 m/s").arg(k+1).arg((int)lyr.vs_) );
}


void uiGeoDevKitVelModelDlg::onDensityChanged()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size() ) return;
    Layer& lyr = model_->layers_[k];
    if ( qAbs(lyr.rho_-(float)rhosp_->value())<0.05f ) return;
    model_->pushUndo();
    lyr.rho_ = (float)rhosp_->value();
    refreshInfo();
    log( QStringLiteral("层 %1 密度改为 %2 kg/m³")
	 .arg(k+1).arg(lyr.rho_,0,'f',1) );
}


void uiGeoDevKitVelModelDlg::recalcDensity()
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


void uiGeoDevKitVelModelDlg::recalcShear()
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


void uiGeoDevKitVelModelDlg::addLayer()
{
    model_->pushUndo();
    const float v = model_->layers_.isEmpty()?2000.f:model_->layers_.back().vel_+200.f;
    Layer lyr( QStringLiteral("层 %1").arg(model_->layers_.size()+1), v, speedColor(v) );
    const int nl = model_->layers_.size();
    if ( nl>0 && model_->layers_[nl-1].bottom_.isEmpty() )
	model_->layers_[nl-1].bottom_.fill( (float)model_->nz_*0.75f, model_->nx_ );
    model_->layers_ += lyr;
    refreshLayers(); refreshInfo(); canvas_->update();
    log( QStringLiteral("已加层：共 %1 层").arg(model_->layers_.size()) );
}


void uiGeoDevKitVelModelDlg::removeLayer()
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
    refreshLayers(); refreshInfo(); canvas_->update();
    log( QStringLiteral("已删除层，剩 %1 层").arg(model_->layers_.size()) );
}


void uiGeoDevKitVelModelDlg::moveLayer( int dir )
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
    refreshLayers(); layers_->setCurrentRow( t ); canvas_->update();
}


void uiGeoDevKitVelModelDlg::flattenBoundary()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size()-1 ) return;
    model_->pushUndo();
    model_->flatten( k, (float)flatsp_->value() );
    refreshLayers(); refreshInfo(); canvas_->update();
    log( QStringLiteral("层 %1 界面拉平到第 %2 行").arg(k+1).arg(flatsp_->value()) );
}


void uiGeoDevKitVelModelDlg::smoothBoundary()
{
    const int k = layers_->currentRow();
    if ( k<0 || k>=model_->layers_.size()-1 ) return;
    QVector<float>& b = model_->layers_[k].bottom_;
    if ( b.size()<3 ) return;
    model_->pushUndo();
    QVector<float> s = b;
    for ( int i=1; i<b.size()-1; i++ )
	s[i] = (b[i-1]+2.f*b[i]+b[i+1])/4.f;
    b = s;
    refreshLayers(); canvas_->update();
    log( QStringLiteral("层 %1 界面已平滑").arg(k+1) );
}


void uiGeoDevKitVelModelDlg::addFault()
{
    model_->pushUndo();
    const int col = std::clamp( model_->nx_/2, 1, model_->nx_-1 );
    const int idx = model_->addFaultAt( col, 6.f, 0.f );
    refreshFaults(); refreshInfo();
    log( QStringLiteral("已加断层 F%1（顶列 %2，断距 6 行，倾角 0°）。可用倾角框改成斜断层。")
	 .arg(idx+1).arg(col) );
}


void uiGeoDevKitVelModelDlg::removeFault()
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
    log( QStringLiteral("已删除断层，剩 %1 条。").arg(model_->faults_.size()) );
}


void uiGeoDevKitVelModelDlg::onFaultSelected()
{
    const int k = faults_->currentRow();
    if ( k>=0 && k<model_->faults_.size() )
    {
	QSignalBlocker b1( faultcolsp_ ), b2( faultthrowsp_ ), b3( faultdipsp_ );
	faultcolsp_->setValue( model_->faults_[k].col_ );
	faultthrowsp_->setValue( model_->faults_[k].throw_ );
	faultdipsp_->setValue( model_->faults_[k].dip_ );
    }
    canvas_->update();
}


void uiGeoDevKitVelModelDlg::onFaultChanged()
{
    const int k = faults_->currentRow();
    if ( k<0 || k>=model_->faults_.size() ) return;
    Fault& f = model_->faults_[k];
    const int nc = std::clamp( faultcolsp_->value(), 1, model_->nx_-1 );
    const float nt = (float)faultthrowsp_->value();
    const float nd = (float)faultdipsp_->value();
    if ( nc==f.col_ && qAbs(nt-f.throw_)<0.05f && qAbs(nd-f.dip_)<0.05f ) return;
    model_->pushUndo();
    f.col_ = nc; f.throw_ = nt; f.dip_ = nd;
    refreshFaultsLabelOnly(); refreshInfo(); canvas_->update();
    log( QStringLiteral("断层 F%1：顶列 %2，断距 %3 行，倾角 %4°")
	 .arg(k+1).arg(nc).arg(nt,0,'f',1).arg(nd,0,'f',1) );
}


void uiGeoDevKitVelModelDlg::onSourceSelected()
{
    const int k = sources_->currentRow();
    if ( k>=0 && k<model_->sources_.size() )
    {
	QSignalBlocker b1( sourcecolsp_ ), b2( sourcerowsp_ );
	sourcecolsp_->setValue( model_->sources_[k].col_ );
	sourcerowsp_->setValue( model_->sources_[k].row_ );
    }
    if ( canvas_ ) canvas_->update();
}


void uiGeoDevKitVelModelDlg::onSourceChanged()
{
    const int k = sources_->currentRow();
    if ( k<0 || k>=model_->sources_.size() ) return;
    const int nc = std::clamp( sourcecolsp_->value(), 0, model_->nx_-1 );
    const int nr = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    Source& s = model_->sources_[k];
    if ( nc==s.col_ && nr==s.row_ ) return;
    model_->pushUndo();
    s.col_ = nc; s.row_ = nr;
    refreshSources(); refreshInfo();
    log( QStringLiteral("震源 S%1：sx=%2，sz=%3（Fomo 1 基索引）")
	 .arg(k+1).arg(nc+1).arg(nr+1) );
}


void uiGeoDevKitVelModelDlg::addSource()
{
    model_->pushUndo();
    const int col = std::clamp( sourcecolsp_->value(), 0, model_->nx_-1 );
    const int row = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    const int idx = model_->addSource( col, row );
    refreshSources(); refreshInfo();
    log( QStringLiteral("已加震源 S%1：sx=%2，sz=%3。")
	 .arg(idx+1).arg(col+1).arg(row+1) );
}


void uiGeoDevKitVelModelDlg::removeSource()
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


void uiGeoDevKitVelModelDlg::makeSourceArray()
{
    model_->pushUndo();
    const int n = nsrcsp_->value();
    const int a = srcstartsp_->value();
    const int b = srcendsp_->value();
    const int row = std::clamp( sourcerowsp_->value(), 0, model_->nz_-1 );
    model_->setSourcesUniform( n, a, b, row );
    refreshSources(); refreshInfo();
    log( QStringLiteral("已生成 %1 个震源：sx %2…%3，sz=%4（画面向上三角为震源）")
	 .arg(n).arg(std::min(a,b)+1).arg(std::max(a,b)+1).arg(row+1) );
}


void uiGeoDevKitVelModelDlg::exportSources()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出 Fomo 震源参数"), QStringLiteral("fomo_sources.jl"),
	QStringLiteral("Julia / 文本 (*.jl *.txt);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;
    QString err;
    if ( !model_->writeFomoSources( fn, &err ) )
    {
	QMessageBox::warning( this, QStringLiteral("导出失败"), err );
	return;
    }
    log( QStringLiteral("已导出 Fomo 震源参数：%1").arg(fn) );
}


void uiGeoDevKitVelModelDlg::undo()
{
    if ( model_->undo() )
    {
	refreshLayers(); refreshFaults(); refreshSources(); refreshInfo(); canvas_->update();
	log( QStringLiteral("已撤销") );
    }
}


void uiGeoDevKitVelModelDlg::redo()
{
    if ( model_->redo() )
    {
	refreshLayers(); refreshFaults(); refreshSources(); refreshInfo(); canvas_->update();
	log( QStringLiteral("已重做") );
    }
}


void uiGeoDevKitVelModelDlg::resetExample()
{
    model_->pushUndo();
    model_->makeExample();
    nxsp_->setValue( model_->nx_ );
    nzsp_->setValue( model_->nz_ );
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo(); canvas_->update();
    log( QStringLiteral("已重置为 9 层 + 2 条斜断层 + 5 个震源示例模型") );
}


void uiGeoDevKitVelModelDlg::setGrid( int nx, int nz, double dx, double dz )
{
    nxsp_->setValue( nx ); nzsp_->setValue( nz );
    dxsp_->setValue( dx ); dzsp_->setValue( dz );
    model_->nx_ = nx; model_->nz_ = nz;
    model_->dx_ = dx; model_->dz_ = dz;
    for ( Layer& lyr : model_->layers_ )
	if ( lyr.bottom_.size()!=nx )
	    lyr.bottom_.fill( (float)nz/2, nx );
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo(); canvas_->update();
}


bool uiGeoDevKitVelModelDlg::loadGrid( const std::vector<float>& vp, int nx, int nz )
{
    QString err;
    if ( !model_->fromGrid(vp, nx, nz, nlaysp_->value(), &err) )
    {
	log( QStringLiteral("导入失败：%1").arg(err) );
	return false;
    }
    nxsp_->setValue(nx); nzsp_->setValue(nz);
    model_->dx_ = dxsp_->value(); model_->dz_ = dzsp_->value();
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo(); canvas_->update();
    log( QStringLiteral("已从 %1×%2 网格导入，分为 %3 层（密度按 Gardner 初始化）")
	 .arg(nx).arg(nz).arg(nlaysp_->value()) );
    return true;
}


void uiGeoDevKitVelModelDlg::importF32()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("选择 f32 速度网格"), QString(),
	QStringLiteral("Float32 (*.f32 *.bin);;所有文件 (*)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly) )
    {
	log( QStringLiteral("无法打开：%1").arg(f.errorString()) );
	return;
    }
    const QByteArray d = f.readAll();
    const int nx = nxsp_->value(), nz = nzsp_->value();
    if ( d.size()<(qint64)nx*nz*(qint64)sizeof(float) )
    {
	QMessageBox::warning( this, QStringLiteral("导入失败"),
	    QStringLiteral("文件太小，至少需要 nx×nz×4 = %1 字节。")
	      .arg((qint64)nx*nz*4) );
	return;
    }
    std::vector<float> vp( (size_t)nx*nz );
    std::memcpy( vp.data(), d.constData(), nx*nz*(int)sizeof(float) );
    loadGrid( vp, nx, nz );
}


void uiGeoDevKitVelModelDlg::exportF32()
{
    const QString dir = QFileDialog::getExistingDirectory( this,
	QStringLiteral("选择导出目录") );
    if ( dir.isEmpty() ) return;
    QString err;
    const QString vpf = dir + QStringLiteral("/vel_model.f32");
    const QString rhof = dir + QStringLiteral("/rho_model.f32");
    if ( !model_->writeF32( vpf, rhof, &err ) )
    {
	QMessageBox::warning( this, QStringLiteral("导出失败"), err );
	return;
    }
    log( QStringLiteral("已导出：%1 / %2").arg(vpf).arg(rhof) );
}


void uiGeoDevKitVelModelDlg::exportPNG()
{
    const QString fn = QFileDialog::getSaveFileName( this,
	QStringLiteral("导出模型 PNG"), QStringLiteral("vel_model.png"),
	QStringLiteral("PNG (*.png)") );
    if ( fn.isEmpty() ) return;
    canvas_->grab().save( fn );
    log( QStringLiteral("模型图片已导出：%1").arg(fn) );
}


void uiGeoDevKitVelModelDlg::setApplyCallback(
    std::function<void(const std::vector<float>&,const std::vector<float>&,
		       const std::vector<float>&,int,int,double,
		       const QVector<int>&,const QVector<int>&)> cb )
{
    applycb_ = cb;
    if ( applybtn_ ) applybtn_->setVisible( (bool)cb );
}


void uiGeoDevKitVelModelDlg::applyToForward()
{
    if ( !applycb_ ) return;
    model_->nx_ = nxsp_->value();
    model_->nz_ = nzsp_->value();
    model_->dx_ = dxsp_->value();
    model_->dz_ = dzsp_->value();
    applycb_( model_->grid(), model_->shear(), model_->density(),
	      model_->nx_, model_->nz_, model_->dx_,
	      model_->sourceCols(), model_->sourceRows() );
    log( QStringLiteral("已应用到 Fomo 正演（Vp/Vs/密度含斜断层，震源 %1 个）。")
	 .arg(model_->sourceCols().size()) );
}


void uiGeoDevKitVelModelDlg::runDemoSteps( const QString& dir )
{
    // 操作手册「速度模型用画图建模来做」分步 demo：
    // 真实地驱动本对话框的层/断层/震源数据与控件，逐步抓图。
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

    log( QStringLiteral("===== 画图建模操作 demo 开始 =====") );

    // 步骤1：打开建模器（载入默认 9 层 + 2 断层 + 3 震源示例）
    shot( QStringLiteral("01_打开建模器示例") );

    // 步骤2：选中一个中间层，改 Vp（演示逐层设速度）
    if ( model_->layers_.size()>3 )
    {
	layers_->setCurrentRow( 2 );
	onLayerSelected();
	velsp_->setValue( 2800.f );
	onVelocityChanged();
	refreshAll();
    }
    shot( QStringLiteral("02_选层改速度") );

    // 步骤3：把该层底界面画成阶梯（演示画布上逐列拖界面）
    if ( model_->layers_.size()>3 )
    {
	QVector<float>& bot = model_->layers_[2].bottom_;
	for ( int i=0; i<bot.size(); ++i )
	{
	    const float base = bot.isEmpty()? 0.f : bot.value( i );
	    bot[i] = base + ( i%12<6 ? 4.f : -2.f );   // 阶梯状起伏
	}
	refreshAll();
    }
    shot( QStringLiteral("03_画布画阶梯界面") );

    // 步骤4：改断层断距/倾角（演示调节斜断层）
    if ( !model_->faults_.isEmpty() )
    {
	faults_->setCurrentRow( 0 );
	onFaultSelected();
	if ( faultthrowsp_ ) { faultthrowsp_->setValue( 18 ); }
	if ( faultdipsp_ )   { faultdipsp_->setValue( 12.f ); }
	onFaultChanged();
	refreshAll();
    }
    shot( QStringLiteral("04_调断层断距倾角") );

    // 步骤5：生成等间距震源排布（演示布设多炮）
    if ( nsrcsp_ && srcstartsp_ && srcendsp_ )
    {
	nsrcsp_->setValue( 6 );
	srcstartsp_->setValue( 8 );
	srcendsp_->setValue( 112 );
	makeSourceArray();
	refreshAll();
    }
    shot( QStringLiteral("05_布置等间距震源") );

    // 步骤6：导出模型 f32 / PNG / 震源，并在有回调时应用回 Fomo
    QString err;
    // 2D 的 writeF32 写 vp/rho；vs 用 shear() 单独落盘，便于手册说明
    const bool ok = model_->writeF32(
	dir + QStringLiteral("/painter_vp.f32"),
	dir + QStringLiteral("/painter_rho.f32"), &err );
    {
	QFile vf( dir + QStringLiteral("/painter_vs.f32") );
	if ( vf.open(QIODevice::WriteOnly) )
	{
	    const std::vector<float> vs = model_->shear();
	    vf.write( (const char*)vs.data(), (qint64)(vs.size()*sizeof(float)) );
	}
    }
    model_->writeFomoSources( dir + QStringLiteral("/painter_sources.jl"), &err );
    canvas_->grab().save( dir + QStringLiteral("/painter_canvas.png") );
    if ( applycb_ ) applyToForward();
    refreshAll();
    shot( QStringLiteral("06_导出并应用回正演") );

    // 报告与完成标记
    QFile rep( dir + QStringLiteral("/steps_report.txt") );
    if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
    {
	QTextStream ts( &rep );
	ts << QStringLiteral("grid=%1x%2\nlayers=%3\nfaults=%4\nsources=%5\n")
	      .arg(model_->nx_).arg(model_->nz_)
	      .arg(model_->layers_.size()).arg(model_->faults_.size())
	      .arg(model_->sources_.size());
	ts << QStringLiteral("has_apply_cb=%1\nwrite_ok=%2\nsteps=%3\n")
	      .arg(applycb_?1:0).arg(ok?1:0).arg(istep);
    }
    log( QStringLiteral("===== 画图建模 demo 完成：%1 张 =====").arg(istep) );
    QFile done( dir + QStringLiteral("/steps_done.txt") );
    if ( done.open(QIODevice::WriteOnly|QIODevice::Text) )
	QTextStream(&done) << QStringLiteral("ok=1\nsteps=%1\n").arg(istep);
}


void uiGeoDevKitVelModelDlg::applyDemoModel()
{
    // 供 §4 Fomo demo 同步调用：在默认示例上画几笔，再应用回 Fomo。
    if ( model_->layers_.size()>3 )
    {
	layers_->setCurrentRow( 2 );
	onLayerSelected();
	velsp_->setValue( 2800.f );
	onVelocityChanged();
	QVector<float>& bot = model_->layers_[2].bottom_;
	for ( int i=0; i<bot.size(); ++i )
	    bot[i] += ( i%12<6 ? 4.f : -2.f );
    }
    if ( !model_->faults_.isEmpty() )
    {
	faults_->setCurrentRow( 0 );
	onFaultSelected();
	if ( faultthrowsp_ ) faultthrowsp_->setValue( 18 );
	if ( faultdipsp_ )   faultdipsp_->setValue( 12.f );
	onFaultChanged();
    }
    if ( nsrcsp_ && srcstartsp_ && srcendsp_ )
    {
	nsrcsp_->setValue( 6 );
	srcstartsp_->setValue( 8 );
	srcendsp_->setValue( 112 );
	makeSourceArray();
    }
    refreshLayers(); refreshFaults(); refreshSources(); refreshInfo();
    canvas_->update();
    QApplication::processEvents();
    if ( applycb_ ) applyToForward();
}
