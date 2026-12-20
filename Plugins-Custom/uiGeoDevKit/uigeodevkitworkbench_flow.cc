/*+
________________________________________________________________________

 地震解释工作台 —— 流程子模块、参数检查器与算法执行
________________________________________________________________________
-*/

#include "uigeodevkitworkbench.h"

#include "uigeodevkitmod.h"

#include "geodevkitmodwt.h"
#include "geodevkitonnx.h"
#include "geodevkitmatlab.h"
#include "geodevkitpython.h"
#include "geodevkittrain.h"

#include "filepath.h"
#include "oddirs.h"
#include "seisread.h"
#include "seistrc.h"
#include "seistrctr.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMap>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QColor>
#include <QImage>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>


QString uiGeoDevKitWorkbenchDlg::flowCardStyle( const QString& accent,
	bool selected, const QString& status )
{
    QString border = selected ? QStringLiteral("#2f62bb")
				    : QStringLiteral("#d7e2ee");
    QString bg = selected ? QStringLiteral("#f2f7ff")
			  : QStringLiteral("#ffffff");
    QString hover = selected ? QStringLiteral("#e8f1ff")
			      : QStringLiteral("#f6f9fd");
    QString left = accent;
    if ( status==QStringLiteral("计算中") )
    {
	border = QStringLiteral("#79cdb6");
	bg = QStringLiteral("#f3fbf8");
	hover = QStringLiteral("#eaf8f2");
	left = QStringLiteral("#2aa17f");
    }
    else if ( status==QStringLiteral("执行完成") )
    {
	border = selected ? QStringLiteral("#2f62bb")
			  : QStringLiteral("#bdd3e9");
	bg = selected ? QStringLiteral("#f2f7ff")
		      : QStringLiteral("#fbfdff");
	hover = QStringLiteral("#f2f7ff");
    }
    return QStringLiteral(
	"QPushButton{text-align:left;padding:7px 74px 7px 13px;"
	"border:1px solid %1;border-left:4px solid %2;border-radius:8px;"
	"background:%3;color:#334c6b;font-size:12px;}"
	"QPushButton:hover{background:%4;}"
	"QPushButton:checked{border:2px solid %5;border-left:4px solid %2;"
	"background:%3;}" )
	.arg(border).arg(left).arg(bg).arg(hover)
	.arg(selected ? QStringLiteral("#2f62bb") : border);
}


QString uiGeoDevKitWorkbenchDlg::nodeName( const QString& type ) const
{
    if ( type==QStringLiteral("source") ) return QStringLiteral("数据体导入");
    if ( type==QStringLiteral("wavelet") ) return QStringLiteral("小波分解与重构");
    if ( type==QStringLiteral("horizon") ) return QStringLiteral("层位导入与校核");
    if ( type==QStringLiteral("attributes") ) return QStringLiteral("沿层属性计算");
    if ( type==QStringLiteral("unet") ) return QStringLiteral("U-Net 模型");
    if ( type==QStringLiteral("posterior") ) return QStringLiteral("后验概率");
    if ( type==QStringLiteral("confusion") ) return QStringLiteral("混淆矩阵");
    if ( type==QStringLiteral("output") ) return QStringLiteral("结果展示");
    return type;
}


QString uiGeoDevKitWorkbenchDlg::nodeSummary( const WBNode& n ) const
{
    if ( n.type==QStringLiteral("horizon") )
    {
	const QString m = n.params.value(QStringLiteral("mode"),
					  QStringLiteral("导入层位时间"));
	if ( m==QStringLiteral("固定时间切片") || m==QStringLiteral("constant") )
	    return QStringLiteral("固定时间切片 · %1 ms")
		   .arg(n.params.value(QStringLiteral("time"),QStringLiteral("350")));
	return QStringLiteral("导入层位约束");
    }
    if ( n.type==QStringLiteral("attributes") )
	return QStringLiteral("%1 · %2").arg(
	    n.params.value(QStringLiteral("attribute"),QStringLiteral("沿层振幅")),
	    n.params.value(QStringLiteral("source"),QStringLiteral("小波重构体")) );
    if ( n.type==QStringLiteral("unet") )
	return QStringLiteral("%1 · 单通道 · 断层类概率")
	    .arg(n.params.value(QStringLiteral("model"),
				QStringLiteral("内置 U-Net")));
    if ( n.type==QStringLiteral("wavelet") )
	return QStringLiteral("%1 · 分解 %2 层 · %3").arg(
	    n.params.value(QStringLiteral("basis"),QStringLiteral("db4")),
	    n.params.value(QStringLiteral("level"),QStringLiteral("4")),
	    n.params.value(QStringLiteral("mode"),QStringLiteral("single")) );
    if ( n.type==QStringLiteral("confusion") )
	return QStringLiteral("阈值 %1").arg(
	    n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")) );
    if ( n.type==QStringLiteral("posterior") )
	return QStringLiteral("分级 0.5 / 0.7 / 0.9 · %1").arg(
	    hasprob_ ? QStringLiteral("已有模型预测")
		     : QStringLiteral("等待模型预测") );
    if ( n.type==QStringLiteral("source") )
    {
	const QString fn = n.params.value(QStringLiteral("file"));
	const QString src = n.params.value(QStringLiteral("source"),
					   QStringLiteral("当前三维体"));
	if ( !fn.isEmpty() )
	{
	    if ( gridw_>0 && gridh_>0 && nsamp_>0 )
		return QStringLiteral("%1 · %2 × %3 × %4")
		    .arg( QFileInfo(fn).fileName() )
		    .arg(gridh_).arg(gridw_).arg(nsamp_);
	    return QStringLiteral("%1 · 道头 %2/%3").arg(
		QFileInfo(fn).fileName(),
		n.params.value(QStringLiteral("inlbyte"),QStringLiteral("189")),
		n.params.value(QStringLiteral("crlbyte"),QStringLiteral("193")) );
	}
	return src;
    }
    return QString();
}


void uiGeoDevKitWorkbenchDlg::refreshFlowList()
{
    if ( !flowlist_ ) return;
    flowlist_->clear();
    for ( int i=0; i<nodes_.size(); i++ )
    {
	QString txt = QStringLiteral("%1. %2").arg(i+1).arg(nodeName(nodes_[i].type));
	const QString sm = nodeSummary( nodes_[i] );
	if ( !sm.isEmpty() ) txt += QStringLiteral(" — ") + sm;
	flowlist_->addItem( txt );
    }
    if ( selnode_>=nodes_.size() ) selnode_ = nodes_.size()-1;
    if ( selnode_>=0 ) flowlist_->setCurrentRow( selnode_ );
    if ( flowhint_ )
    {
	if ( nodes_.isEmpty() )
	    flowhint_->setText( QStringLiteral("流程为空：用左侧「＋」添加子模块。") );
	else
	{
	    QStringList names;
	    for ( int i=0; i<nodes_.size(); i++ ) names << nodeName(nodes_[i].type);
	    flowhint_->setText( QStringLiteral("流程：") + names.join(QStringLiteral(" → ")) );
	}
    }
    // 流程节点变化后同步中间「流程图」页。延迟到事件循环再重建，
    // 避免点击卡片时在其 clicked 信号里销毁发出者。
    QTimer::singleShot( 0, this, [this](){ refreshFlowPage(); } );
}


void uiGeoDevKitWorkbenchDlg::setNodeRunStatus( int row, const QString& status )
{
    if ( row<0 || row>=nodes_.size() ) return;
    nodestatus_.resize( nodes_.size() );
    nodestatus_[row] = status;
    if ( !flowcards_ ) return;
    const QList<QPushButton*> cards = flowcards_->findChildren<QPushButton*>(
	QStringLiteral("flowNodeCard") );
    for ( QPushButton* card : cards )
    {
	if ( card->property("flowRow").toInt()!=row ) continue;
	QLabel* stlbl = card->findChild<QLabel*>( QStringLiteral("flowStatus") );
	if ( stlbl )
	{
	    stlbl->setText( status );
	    stlbl->setVisible( !status.isEmpty() );
	    stlbl->setStyleSheet( QStringLiteral(
		"color:%1;font-size:11px;background:transparent;" )
		.arg( status==QStringLiteral("计算中")
		    ? QStringLiteral("#2aa17f") : QStringLiteral("#2f62bb") ) );
	}
	card->setStyleSheet( flowCardStyle(
	    card->property("flowAccent").toString(),
	    card->isChecked(), status ) );
    }
}


void uiGeoDevKitWorkbenchDlg::clearNodeRunStatuses()
{
    nodestatus_.resize( nodes_.size() );
    for ( int i=0; i<nodestatus_.size(); i++ ) nodestatus_[i].clear();
}


void uiGeoDevKitWorkbenchDlg::addNode( const QString& type )
{
    pushFlowUndo();
    WBNode n; n.type = type;
    if ( type==QStringLiteral("wavelet") )
    {
	n.params.insert( QStringLiteral("basis"), QStringLiteral("db4") );
	n.params.insert( QStringLiteral("level"), QStringLiteral("4") );
	n.params.insert( QStringLiteral("mode"), QStringLiteral("single") );
	n.params.insert( QStringLiteral("band"), QStringLiteral("D1") );
	n.params.insert( QStringLiteral("bands"), QStringLiteral("D1,D2,A5") );
    }
    else if ( type==QStringLiteral("attributes") )
    {
	n.params.insert( QStringLiteral("source"), QStringLiteral("小波重构体") );
	n.params.insert( QStringLiteral("attribute"), QStringLiteral("振幅") );
	n.params.insert( QStringLiteral("halfwindow"), QStringLiteral("3") );
    }
    else if ( type==QStringLiteral("unet") )
    {
	n.params.insert( QStringLiteral("model"), QStringLiteral("内置 U-Net (ONNX 占位)") );
	n.params.insert( QStringLiteral("threshold"), QStringLiteral("0.5") );
	n.params.insert( QStringLiteral("input"), QStringLiteral("使用上游沿层属性") );
	n.params.insert( QStringLiteral("scale"), QStringLiteral("自动映射") );
	n.params.insert( QStringLiteral("validation"), QStringLiteral("20") );
    }
    else if ( type==QStringLiteral("posterior") )
	n.params.insert( QStringLiteral("source"), QStringLiteral("U-Net 模型") );
    else if ( type==QStringLiteral("confusion") )
	n.params.insert( QStringLiteral("threshold"), QStringLiteral("0.5") );
    else if ( type==QStringLiteral("horizon") )
    {
	n.params.insert( QStringLiteral("mode"), QStringLiteral("导入层位时间") );
	n.params.insert( QStringLiteral("time"),
	    QString::number(t0_+nsamp_*dt_/2.,'f',1) );
    }
    else if ( type==QStringLiteral("source") )
    {
	n.params.insert( QStringLiteral("source"), QStringLiteral("当前三维体") );
	n.params.insert( QStringLiteral("hdrread"), QStringLiteral("自动识别") );
	n.params.insert( QStringLiteral("inlbyte"), QStringLiteral("189") );
	n.params.insert( QStringLiteral("crlbyte"), QStringLiteral("193") );
    }

    nodes_ += n;
    selnode_ = nodes_.size()-1;
    clearNodeRunStatuses();
    refreshFlowList(); renderInspector();
    logMsg( QStringLiteral("已添加子模块：%1").arg(nodeName(type)) );
}


void uiGeoDevKitWorkbenchDlg::removeNode()
{
    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
    pushFlowUndo();
    nodes_.remove( selnode_ );
    selnode_ = nodes_.size()-1;
    clearNodeRunStatuses();
    refreshFlowList();
    QTimer::singleShot( 0, this, [this](){ renderInspector(); } );
}


void uiGeoDevKitWorkbenchDlg::pushFlowUndo()
{
    if ( flowundo_.size()>=40 )
    {
	flowundo_.remove( 0 );
	flowundosel_.remove( 0 );
    }
    flowundo_ += nodes_;
    flowundosel_ += selnode_;
    if ( inspundo_ ) inspundo_->setEnabled( true );
}


void uiGeoDevKitWorkbenchDlg::undoFlowEdit()
{
    if ( flowundo_.isEmpty() )
    {
	logMsg( QStringLiteral("没有可撤销的流程编辑。") );
	return;
    }
    nodes_ = flowundo_.takeLast();
    selnode_ = flowundosel_.takeLast();
    clearNodeRunStatuses();
    refreshFlowList();
    QTimer::singleShot( 0, this, [this](){ renderInspector(); } );
    setStatus( QStringLiteral("已撤销上一步流程编辑") );
    logMsg( QStringLiteral("流程编辑已撤销：当前 %1 个节点").arg(nodes_.size()) );
}


void uiGeoDevKitWorkbenchDlg::moveNode( int delta )
{
    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
    const int from = selnode_;
    const int to   = from + delta;
    if ( to<0 || to>=nodes_.size() )
    {
	logMsg( delta<0 ? QStringLiteral("已在第一个模块，无法再上移。")
			: QStringLiteral("已在最后一个模块，无法再下移。") );
	return;
    }

    pushFlowUndo();

    // 节点与运行状态一起交换，避免排序后状态错位。
    if ( nodestatus_.size()!=nodes_.size() )
	nodestatus_.resize( nodes_.size() );

    WBNode tmpn = nodes_[from];
    nodes_[from] = nodes_[to];
    nodes_[to]   = tmpn;

    QString tmps = nodestatus_[from];
    nodestatus_[from] = nodestatus_[to];
    nodestatus_[to]   = tmps;

    selnode_ = to;
    refreshFlowList();
    renderInspector();
    setStatus( QStringLiteral("已调整模块顺序") );
    logMsg( QStringLiteral("模块「%1」移至第 %2 位")
	.arg( nodeName(nodes_[to].type) ).arg(to+1) );
}


void uiGeoDevKitWorkbenchDlg::selectNode( int row )
{
    if ( row<0 || row>=nodes_.size() ) return;
    selnode_ = row;
    renderInspector();
    refreshFlowList();
}


void uiGeoDevKitWorkbenchDlg::renderInspector()
{
    if ( !inspector_ ) return;
    // renderInspector 会删除 inspector_ 的所有子控件；srcinfo_ 指向其中
    // 一个 QLabel，删除后必须清空，否则后续导入再setText就是野指针崩溃。
    srcinfo_ = nullptr;
    inspdelete_ = nullptr;
    inspundo_ = nullptr;
    // QLayout 析构不会删除其中的 widget，必须显式清掉，否则切换节点时
    // 新旧参数控件会叠在一起。
    delete inspector_->layout();
    const QObjectList kids = inspector_->children();
    for ( int i=0; i<kids.size(); i++ )
    {
	QWidget* w = qobject_cast<QWidget*>(kids[i]);
	if ( w ) delete w;
    }
    QVBoxLayout* l = new QVBoxLayout( inspector_ );
    l->setContentsMargins( 4, 4, 4, 4 );
    if ( selnode_<0 || selnode_>=nodes_.size() )
    {
	l->addWidget( new QLabel(QStringLiteral(
	    "选择左侧流程节点以查看参数。")) );
	return;
    }
    WBNode& n = nodes_[selnode_];
    QLabel* t = new QLabel( nodeName(n.type) );
    t->setStyleSheet( QStringLiteral("font-size:16px;font-weight:600;") );
    l->addWidget( t );
    l->addWidget( new QLabel( QStringLiteral("模块类型：%1").arg(n.type) ) );

    QWidget* actrow = new QWidget;
    QHBoxLayout* al = new QHBoxLayout( actrow );
    al->setContentsMargins( 0,0,0,0 );
    inspdelete_ = new QPushButton( QStringLiteral("删除此模块") );
    inspdelete_->setEnabled( true );
    inspundo_ = new QPushButton( QStringLiteral("撤销编辑") );
    inspundo_->setEnabled( !flowundo_.isEmpty() );
    al->addWidget( inspdelete_ ); al->addWidget( inspundo_ );
    l->addWidget( actrow );
    QObject::connect( inspdelete_, &QPushButton::clicked, this, [this](){
	removeNode();
    } );
    QObject::connect( inspundo_, &QPushButton::clicked, this, [this](){
	undoFlowEdit();
    } );

    auto bindCombo = [this,l]( QComboBox* c,const QString& key ){
	l->addWidget( c );
	QObject::connect( c, QOverload<int>::of(&QComboBox::currentIndexChanged),
	    this, [this,c,key](int){
	    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
	    const QString v = c->currentText();
	    if ( nodes_[selnode_].params.value(key)==v ) return;
	    pushFlowUndo();
	    nodes_[selnode_].params[key] = v;
	    refreshFlowList();
	    // 层位约束 / U-Net 数据来源会改变下面的控件集合，延后一拍重建，
	    // 避免在当前 combo 的信号栈里删除发送者。
	    if ( key==QStringLiteral("mode") || key==QStringLiteral("input")
	      || key==QStringLiteral("scale") )
		QTimer::singleShot( 0, this, [this](){ renderInspector(); } );
	} );
    };
    auto bindSpin = [this,l]( QSpinBox* s,const QString& key ){
	l->addWidget( s );
	QObject::connect( s, QOverload<int>::of(&QSpinBox::valueChanged),
	    this, [this,s,key](int){
	    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
	    const QString v = QString::number(s->value());
	    if ( nodes_[selnode_].params.value(key)==v ) return;
	    pushFlowUndo();
	    nodes_[selnode_].params[key] = v;
	} );
    };
    auto bindDouble = [this,l]( QDoubleSpinBox* s,const QString& key ){
	l->addWidget( s );
	QObject::connect( s, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
	    this, [this,s,key](double){
	    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
	    const QString v = QString::number(s->value(),'g',6);
	    if ( nodes_[selnode_].params.value(key)==v ) return;
	    pushFlowUndo();
	    nodes_[selnode_].params[key] = v;
	} );
    };

    if ( n.type==QStringLiteral("wavelet") )
    {
	QComboBox* b = new QComboBox;
	// 全部 24 种内核小波基（MATLAB 风格名），与 C++ 引擎一一对应。
	for ( int bi=0; bi<GeoDevMODWT1D::NRBASES; bi++ )
	{
	    const GeoDevMODWT1D::Basis bs = GeoDevMODWT1D::basisFromIdx(bi);
	    b->addItem( QString::fromLatin1(GeoDevMODWT1D::basisName(bs)) );
	}
	b->setCurrentText( n.params.value(QStringLiteral("basis"),QStringLiteral("db4")) );
	l->addWidget( new QLabel(QStringLiteral("小波基")) ); bindCombo(b,QStringLiteral("basis"));

	QSpinBox* lev = new QSpinBox; lev->setRange(1,8);
	lev->setValue( n.params.value(QStringLiteral("level"),QStringLiteral("4")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("分解层数")) ); bindSpin(lev,QStringLiteral("level"));

	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("single"),QStringLiteral("selected"),QStringLiteral("all") } );
	m->setCurrentText( n.params.value(QStringLiteral("mode"),QStringLiteral("single")) );
	l->addWidget( new QLabel(QStringLiteral("重构方式：single / selected / all")) );
	bindCombo(m,QStringLiteral("mode"));

	QLineEdit* band = new QLineEdit(
	    n.params.value(QStringLiteral("band"),QStringLiteral("D1")) );
	l->addWidget( new QLabel(QStringLiteral("单层重构层（D1..D8 / A{level}）")) );
	l->addWidget( band );
	QObject::connect( band, &QLineEdit::textChanged, this, [this,band](const QString&){
	    if ( selnode_>=0 && selnode_<nodes_.size() )
		nodes_[selnode_].params[QStringLiteral("band")] = band->text(); } );
	QLineEdit* bands = new QLineEdit(
	    n.params.value(QStringLiteral("bands"),QStringLiteral("D1,D2,A5")) );
	l->addWidget( new QLabel(QStringLiteral("多层组合（逗号分隔，如 D1,D2,A5）")) );
	l->addWidget( bands );
	QObject::connect( bands, &QLineEdit::textChanged, this, [this,bands](const QString&){
	    if ( selnode_>=0 && selnode_<nodes_.size() )
		nodes_[selnode_].params[QStringLiteral("bands")] = bands->text(); } );
	QWidget* wvbtnrow = new QWidget;
	QHBoxLayout* wbl = new QHBoxLayout( wvbtnrow );
	wbl->setContentsMargins( 0,0,0,0 );
	QPushButton* runstep = new QPushButton( QStringLiteral("执行本步骤") );
	QPushButton* lookrec = new QPushButton( QStringLiteral("查看重构体") );
	wbl->addWidget( runstep ); wbl->addWidget( lookrec );
	l->addWidget( wvbtnrow );
	QObject::connect( runstep, &QPushButton::clicked, this, [this](){
	    runWavelet();
	} );
	QObject::connect( lookrec, &QPushButton::clicked, this, [this](){
	    if ( proc_.empty() && orig_.empty() )
	    {
		QMessageBox::information( this, QStringLiteral("查看重构体"),
		    QStringLiteral("请先导入地震体，再执行小波重构。") );
		return;
	    }
	    if ( proc_.empty() ) runWavelet();
	    datasource_ = QStringLiteral("processed");
	    if ( srccombo_ ) srccombo_->setCurrentIndex(1);
	    viewtabs_->setCurrentIndex( TabSection );
	    renderView();
	    setStatus( QStringLiteral("小波重构体 · 剖面视图") );
	} );

	l->addWidget( new QLabel(QStringLiteral(
	    "输出：MODWT 选层重构，先分解到设定层数，再仅叠加选中的分量。\n"
	    "D1..D{level} 为各层细节，A{level} 为最低层近似；\n"
	    "采样位置与尺寸保持不变。")) );
    }
    else if ( n.type==QStringLiteral("attributes") )
    {
	QComboBox* s = new QComboBox;
	s->addItems( { QStringLiteral("小波重构体"),QStringLiteral("原始地震体") } );
	s->setCurrentText( n.params.value(QStringLiteral("source"),QStringLiteral("小波重构体")) );
	l->addWidget( new QLabel(QStringLiteral("输入数据体")) ); bindCombo(s,QStringLiteral("source"));
	QComboBox* a = new QComboBox;
	a->addItems( { QStringLiteral("沿层振幅"),QStringLiteral("均方根振幅"),
		       QStringLiteral("平均绝对振幅"),QStringLiteral("窗内能量"),
		       QStringLiteral("窗内振幅方差") } );
	QString kind = n.params.value(QStringLiteral("attribute"),QStringLiteral("沿层振幅"));
	if ( kind==QStringLiteral("振幅") ) kind = QStringLiteral("沿层振幅");
	else if ( kind==QStringLiteral("绝对振幅") ) kind = QStringLiteral("平均绝对振幅");
	else if ( kind==QStringLiteral("能量") ) kind = QStringLiteral("窗内能量");
	a->setCurrentText( kind );
	l->addWidget( new QLabel(QStringLiteral("沿层属性")) ); bindCombo(a,QStringLiteral("attribute"));
	QSpinBox* hw = new QSpinBox; hw->setRange(0,64);
	hw->setValue( n.params.value(QStringLiteral("halfwindow"),QStringLiteral("3")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("时窗半宽 / 采样点")) );
	bindSpin(hw,QStringLiteral("halfwindow"));
	QWidget* btnrow = new QWidget;
	QHBoxLayout* bl = new QHBoxLayout( btnrow );
	bl->setContentsMargins( 0,0,0,0 );
	QPushButton* run = new QPushButton( QStringLiteral("计算本步骤") );
	QPushButton* look = new QPushButton( QStringLiteral("查看属性") );
	bl->addWidget( run ); bl->addWidget( look );
	l->addWidget( btnrow );
	QObject::connect( run, &QPushButton::clicked, this, [this](){ runAttributes(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){ viewAttribute(); } );
	l->addWidget( new QLabel(QStringLiteral(
	    "沿层振幅按层位时间线性插值；其他属性在层位两侧等宽时窗内计算。"
	    "窗内振幅方差是时间窗统计量，未作相干或倾角校正。")) );
    }
    else if ( n.type==QStringLiteral("unet") )
    {
	QComboBox* src = new QComboBox;
	src->addItems( { QStringLiteral("使用上游沿层属性"),
			 QStringLiteral("自行导入 PNG 数据") } );
	src->setCurrentText( n.params.value(QStringLiteral("input"),
					    QStringLiteral("使用上游沿层属性")) );
	l->addWidget( new QLabel(QStringLiteral("数据来源")) );
	bindCombo( src, QStringLiteral("input") );
	if ( src->currentText()==QStringLiteral("自行导入 PNG 数据") )
	{
	    QPushButton* pick = new QPushButton( QStringLiteral("选择训练与预测数据") );
	    l->addWidget( pick );
	    QObject::connect( pick, &QPushButton::clicked, this, [this](){
		importAttributeImage(); } );
	    // 与原软件 inspector 对齐：数据标签配对方式与训练初始化策略。
	    QComboBox* pairing = new QComboBox;
	    pairing->addItems( { QStringLiteral("同名匹配"),
				 QStringLiteral("按文件名排序配对"),
				 QStringLiteral("共用单张标签") } );
	    const QString pairv = n.params.value(QStringLiteral("unetPairing"),
						 QStringLiteral("同名匹配"));
	    pairing->setCurrentText( pairv==QStringLiteral("name")
		? QStringLiteral("同名匹配")
		: pairv==QStringLiteral("sorted")
		    ? QStringLiteral("按文件名排序配对")
		    : pairv==QStringLiteral("shared")
			? QStringLiteral("共用单张标签")
			: (pairv==QStringLiteral("同名匹配")
			    || pairv==QStringLiteral("按文件名排序配对")
			    || pairv==QStringLiteral("共用单张标签")
			    ? pairv : QStringLiteral("同名匹配")) );
	    l->addWidget( new QLabel(QStringLiteral("数据标签配对")) );
	    l->addWidget( pairing );
	    QObject::connect( pairing, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this,pairing](int){
		if ( selnode_<0 || selnode_>=nodes_.size() ) return;
		const QString t = pairing->currentText();
		const QString v = t==QStringLiteral("同名匹配") ? QStringLiteral("name")
		    : t==QStringLiteral("按文件名排序配对") ? QStringLiteral("sorted")
		    : QStringLiteral("shared");
		pushFlowUndo();
		nodes_[selnode_].params[QStringLiteral("unetPairing")] = v;
	    } );

	    QComboBox* init = new QComboBox;
	    init->addItems( { QStringLiteral("在当前模型上继续训练"),
			      QStringLiteral("同结构从头训练") } );
	    const QString initv = n.params.value(QStringLiteral("unetInitialization"),
						 QStringLiteral("finetune"));
	    init->setCurrentIndex( initv==QStringLiteral("scratch")
		|| initv==QStringLiteral("同结构从头训练") ? 1 : 0 );
	    l->addWidget( new QLabel(QStringLiteral("训练初始化")) );
	    l->addWidget( init );
	    QObject::connect( init, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this,init](int){
		if ( selnode_<0 || selnode_>=nodes_.size() ) return;
		pushFlowUndo();
		nodes_[selnode_].params[QStringLiteral("unetInitialization")] =
		    init->currentIndex()==1 ? QStringLiteral("scratch")
					    : QStringLiteral("finetune");
	    } );
	}

	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("内置 U-Net（真实权重）"),
		       QStringLiteral("自训练 / 导入模型") } );
	m->setCurrentText( n.params.value(QStringLiteral("model")) );
	l->addWidget( new QLabel(QStringLiteral("当前模型")) );
	bindCombo( m, QStringLiteral("model") );
	if ( !usermodel_.isEmpty() )
	    l->addWidget( new QLabel( QStringLiteral("已导入权重：%1")
				      .arg(QFileInfo(usermodel_).fileName()) ) );

	QComboBox* sc = new QComboBox;
	sc->addItems( { QStringLiteral("自动映射"),QStringLiteral("固定范围") } );
	sc->setCurrentText( n.params.value(QStringLiteral("scale"),
					   QStringLiteral("自动映射")) );
	l->addWidget( new QLabel(QStringLiteral("灰度映射")) );
	bindCombo( sc, QStringLiteral("scale") );
	if ( sc->currentText()==QStringLiteral("固定范围") )
	{
	    QDoubleSpinBox* lo = new QDoubleSpinBox; lo->setRange(-1e9,1e9);
	    lo->setValue( n.params.value(QStringLiteral("scaleMin"),QStringLiteral("0")).toDouble() );
	    l->addWidget( new QLabel(QStringLiteral("映射下限")) );
	    bindDouble( lo, QStringLiteral("scaleMin") );
	    QDoubleSpinBox* hi = new QDoubleSpinBox; hi->setRange(-1e9,1e9);
	    hi->setValue( n.params.value(QStringLiteral("scaleMax"),QStringLiteral("1")).toDouble() );
	    l->addWidget( new QLabel(QStringLiteral("映射上限")) );
	    bindDouble( hi, QStringLiteral("scaleMax") );
	}
	QDoubleSpinBox* thr = new QDoubleSpinBox;
	thr->setRange(0.,1.); thr->setSingleStep(0.01);
	thr->setValue( n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("显示阈值")) );
	bindDouble( thr, QStringLiteral("threshold") );

	QWidget* btnrow = new QWidget;
	QHBoxLayout* bl = new QHBoxLayout( btnrow );
	bl->setContentsMargins( 0,0,0,0 );
	QPushButton* train = new QPushButton( QStringLiteral("开始训练") );
	QPushButton* stop = new QPushButton( QStringLiteral("停止训练") );
	QPushButton* pred = new QPushButton( QStringLiteral("执行推理") );
	QPushButton* look = new QPushButton( QStringLiteral("查看预测") );
	bl->addWidget( train ); bl->addWidget( stop );
	bl->addWidget( pred ); bl->addWidget( look );
	l->addWidget( btnrow );
	QObject::connect( train, &QPushButton::clicked, this, [this](){ runTraining(true); } );
	QObject::connect( stop, &QPushButton::clicked, this, [this](){ runTraining(false); } );
	QObject::connect( pred, &QPushButton::clicked, this, [this](){ runUnet(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){ viewPrediction(); } );

	QSpinBox* ep = new QSpinBox; ep->setRange(1,200);
	ep->setValue( n.params.value(QStringLiteral("epochs"),QStringLiteral("10")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("训练轮数")) );
	bindSpin( ep, QStringLiteral("epochs") );
	QSpinBox* bs = new QSpinBox; bs->setRange(1,8);
	bs->setValue( n.params.value(QStringLiteral("batch"),QStringLiteral("1")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("批大小")) );
	bindSpin( bs, QStringLiteral("batch") );
	QDoubleSpinBox* lr = new QDoubleSpinBox; lr->setDecimals(6);
	lr->setRange(0.000001,0.01); lr->setSingleStep(0.00001);
	lr->setValue( n.params.value(QStringLiteral("lr"),QStringLiteral("0.0001")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("学习率")) );
	bindDouble( lr, QStringLiteral("lr") );
	QSpinBox* va = new QSpinBox; va->setRange(0,50);
	va->setValue( n.params.value(QStringLiteral("validation"),QStringLiteral("20")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("验证集比例 / %")) );
	bindSpin( va, QStringLiteral("validation") );
	l->addWidget( new QLabel(QStringLiteral(
	    "输入：%1。训练数据只用于训练；预测评价请在评价节点单独导入真实标签。")
	    .arg( attr_.empty() ? QStringLiteral("等待上游沿层属性")
				  : QStringLiteral("已就绪（%1×%2）").arg(gridw_).arg(gridh_) ) ) );
    }
    else if ( n.type==QStringLiteral("posterior") )
    {
	QComboBox* s = new QComboBox;
	s->addItems( { QStringLiteral("U-Net 模型"),QStringLiteral("导入概率矩阵"),QStringLiteral("合成演示数据") } );
	s->setCurrentText( n.params.value(QStringLiteral("source"),QStringLiteral("U-Net 模型")) );
	l->addWidget( new QLabel(QStringLiteral("评价数据")) ); bindCombo(s,QStringLiteral("source"));
	l->addWidget( new QLabel(QStringLiteral(
	    "可靠：0.9≤p≤1  较可靠：0.7≤p<0.9\n"
	    "不可靠：0.5≤p<0.7  非断层：p<0.5") ) );
	QPushButton* run = new QPushButton( QStringLiteral("计算后验概率") );
	QPushButton* imp = new QPushButton( QStringLiteral("导入属性 PNG") );
	QPushButton* imp2 = new QPushButton( QStringLiteral("导入概率") );
	QPushButton* imp3 = new QPushButton( QStringLiteral("导入真实标签") );
	QPushButton* look = new QPushButton( QStringLiteral("查看评价结果") );
	QPushButton* demo = new QPushButton( QStringLiteral("载入演示数据") );
	l->addWidget( run ); l->addWidget( imp ); l->addWidget( imp2 );
	l->addWidget( imp3 ); l->addWidget( look ); l->addWidget( demo );
	QObject::connect( run, &QPushButton::clicked, this, [this](){ runPosterior(); } );
	QObject::connect( imp, &QPushButton::clicked, this, [this](){ importAttributeImage(); } );
	QObject::connect( imp2, &QPushButton::clicked, this, [this](){ importProbability(); } );
	QObject::connect( imp3, &QPushButton::clicked, this, [this](){ importTruth(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){ viewEvaluation(); } );
	QObject::connect( demo, &QPushButton::clicked, this, [this](){ loadEvaluationDemo(); } );
    }
    else if ( n.type==QStringLiteral("confusion") )
    {
	QDoubleSpinBox* thr = new QDoubleSpinBox; thr->setRange(0.,1.); thr->setSingleStep(0.01);
	thr->setValue( thrspin_ ? thrspin_->value()
			 : n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("判为断层的阈值")) );
	bindDouble(thr,QStringLiteral("threshold"));
	QPushButton* run = new QPushButton( QStringLiteral("计算混淆矩阵") );
	QPushButton* impa = new QPushButton( QStringLiteral("导入属性 PNG") );
	QPushButton* imp = new QPushButton( QStringLiteral("导入真实标签") );
	QPushButton* imp2 = new QPushButton( QStringLiteral("导入概率") );
	QPushButton* look = new QPushButton( QStringLiteral("查看评价结果") );
	QPushButton* clr = new QPushButton( QStringLiteral("清除标签") );
	QPushButton* demo = new QPushButton( QStringLiteral("载入演示数据") );
	l->addWidget( run ); l->addWidget( impa ); l->addWidget( imp );
	l->addWidget( imp2 ); l->addWidget( look ); l->addWidget( clr );
	l->addWidget( demo );
	QObject::connect( run, &QPushButton::clicked, this, [this](){ runConfusion(); } );
	QObject::connect( impa, &QPushButton::clicked, this, [this](){ importAttributeImage(); } );
	QObject::connect( imp, &QPushButton::clicked, this, [this](){ importTruth(); } );
	QObject::connect( imp2, &QPushButton::clicked, this, [this](){ importProbability(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){ viewEvaluation(); } );
	QObject::connect( clr, &QPushButton::clicked, this, [this](){ clearTruth(); } );
	QObject::connect( demo, &QPushButton::clicked, this, [this](){ loadEvaluationDemo(); } );
    }
    else if ( n.type==QStringLiteral("horizon") )
    {
	const QString mode = n.params.value(QStringLiteral("mode"),
					   QStringLiteral("导入层位时间"));
	const bool isconst = mode==QStringLiteral("固定时间切片")
			  || mode==QStringLiteral("constant");
	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("导入层位时间"),
		       QStringLiteral("固定时间切片") } );
	m->setCurrentText( isconst ? QStringLiteral("固定时间切片")
				   : QStringLiteral("导入层位时间") );
	l->addWidget( new QLabel(QStringLiteral("层位约束")) );
	bindCombo( m, QStringLiteral("mode") );

	if ( isconst )
	{
	    QDoubleSpinBox* tm = new QDoubleSpinBox;
	    tm->setRange( 0., 100000. ); tm->setDecimals( 1 );
	    tm->setValue( n.params.value(QStringLiteral("time"),
		QString::number(t0_+nsamp_*dt_/2.,'f',1)).toDouble() );
	    l->addWidget( new QLabel(QStringLiteral("时间 / ms")) );
	    bindDouble( tm, QStringLiteral("time") );
	}
	else
	{
	    QPushButton* imp = new QPushButton(
		QStringLiteral("导入层位 UDF / CSV / TXT") );
	    l->addWidget( imp );
	    QObject::connect( imp, &QPushButton::clicked, this, [this](){
		importHorizon();
	    } );
	    if ( !horizon_.empty() )
	    {
		QPushButton* look = new QPushButton( QStringLiteral("查看层位剖面") );
		l->addWidget( look );
		QObject::connect( look, &QPushButton::clicked, this, [this](){
		    previewHorizonSection();
		} );
	    }
	}
	QLabel* info = new QLabel( horizoninfo_.isEmpty()
	    ? QStringLiteral("可直接导入带 PROFILE 文件头的三维 UDF 时间层位，"
		"自动读取测线号、道坐标和时间。CSV / TXT 使用 Inline、Crossline、"
		"时间（ms）三列。未覆盖的网格保持为空。")
	    : horizoninfo_ );
	info->setWordWrap( true );
	info->setStyleSheet( QStringLiteral("color:#60758c;font-size:11px;") );
	l->addWidget( info );
    }
    else if ( n.type==QStringLiteral("source") )
    {
	// 与原软件「数据体导入」参数面板对齐：道头读取方式、Inline/Crossline
	// 起始字节、导入 SEG-Y / 查看剖面按钮、底部道头匹配说明。
	QComboBox* hm = new QComboBox;
	hm->addItems( { QStringLiteral("自动识别"), QStringLiteral("手动指定") } );
	hm->setCurrentText( n.params.value(QStringLiteral("hdrread"),
					   QStringLiteral("自动识别")) );
	l->addWidget( new QLabel(QStringLiteral("道头读取")) );
	bindCombo( hm, QStringLiteral("hdrread") );

	QSpinBox* ib = new QSpinBox; ib->setRange(1,240);
	ib->setValue( n.params.value(QStringLiteral("inlbyte"),
				      QStringLiteral("189")).toInt() );
	ib->setEnabled( hm->currentText()!=QStringLiteral("自动识别") );
	l->addWidget( new QLabel(QStringLiteral("Inline 起始字节")) );
	bindSpin( ib, QStringLiteral("inlbyte") );

	QSpinBox* cb = new QSpinBox; cb->setRange(1,240);
	cb->setValue( n.params.value(QStringLiteral("crlbyte"),
				      QStringLiteral("193")).toInt() );
	cb->setEnabled( hm->currentText()!=QStringLiteral("自动识别") );
	l->addWidget( new QLabel(QStringLiteral("Crossline 起始字节")) );
	bindSpin( cb, QStringLiteral("crlbyte") );
	QObject::connect( hm, QOverload<int>::of(&QComboBox::currentIndexChanged),
	    this, [hm,ib,cb](int){
		const bool manual = hm->currentText()==QStringLiteral("手动指定");
		ib->setEnabled( manual ); cb->setEnabled( manual );
	    } );

	QWidget* btnrow = new QWidget;
	QHBoxLayout* bl = new QHBoxLayout( btnrow );
	bl->setContentsMargins( 0,0,0,0 );
	QPushButton* b = new QPushButton( QStringLiteral("导入 SEG-Y") );
	QPushButton* look = new QPushButton( QStringLiteral("查看剖面") );
	bl->addWidget( b ); bl->addWidget( look );
	l->addWidget( btnrow );
	QObject::connect( b, &QPushButton::clicked, this, [this](){ importSegy(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){
	    datasource_ = QStringLiteral("original");
	    if ( srccombo_ ) srccombo_->setCurrentIndex(0);
	    viewtabs_->setCurrentIndex( TabSection ); renderSectionInline();
	} );

	srcinfo_ = new QLabel( srcinfoText_.isEmpty()
	    ? QStringLiteral("道头读取：自动识别 189 / 193。")
	    : srcinfoText_ );
	srcinfo_->setWordWrap( true );
	srcinfo_->setStyleSheet( QStringLiteral("color:#606060;font-size:11px;") );
	l->addWidget( srcinfo_ );
    }
    else if ( n.type==QStringLiteral("output") )
    {
	QWidget* btnrow = new QWidget;
	QHBoxLayout* bl = new QHBoxLayout( btnrow );
	bl->setContentsMargins( 0,0,0,0 );
	QPushButton* bsec = new QPushButton( QStringLiteral("剖面") );
	QPushButton* bplan = new QPushButton( QStringLiteral("平面") );
	QPushButton* b3d = new QPushButton( QStringLiteral("三维") );
	QPushButton* batt = new QPushButton( QStringLiteral("沿层属性") );
	QPushButton* bpred = new QPushButton( QStringLiteral("预测结果") );
	bl->addWidget( bsec ); bl->addWidget( bplan ); bl->addWidget( b3d );
	bl->addWidget( batt ); bl->addWidget( bpred );
	l->addWidget( btnrow );
	QObject::connect( bsec, &QPushButton::clicked, this, [this](){
	    datasource_ = QStringLiteral("original");
	    if ( srccombo_ ) srccombo_->setCurrentIndex(0);
	    viewtabs_->setCurrentIndex( TabSection ); renderView(); } );
	QObject::connect( bplan, &QPushButton::clicked, this, [this](){
	    viewtabs_->setCurrentIndex( TabPlan ); renderView(); } );
	QObject::connect( b3d, &QPushButton::clicked, this, [this](){
	    viewtabs_->setCurrentIndex( TabThree ); renderView(); } );
	QObject::connect( batt, &QPushButton::clicked, this, [this](){ viewAttribute(); } );
	QObject::connect( bpred, &QPushButton::clicked, this, [this](){ viewPrediction(); } );
	l->addWidget( new QLabel(QStringLiteral(
	    "视图在当前模块内切换。原始体与重构体共享切片位置；"
	    "沿层属性和预测结果沿用地震体的 Inline / Crossline 坐标。")) );
    }
    else
	l->addWidget( new QLabel(QStringLiteral("剖面 / 平面 / 三维结果展示。")) );

    l->addStretch( 1 );
    QPushButton* exec = new QPushButton( QStringLiteral("执行本步骤") );
    exec->setStyleSheet( QStringLiteral("background:#2f62bb;color:white;") );
    l->addWidget( exec );
    QObject::connect( exec, &QPushButton::clicked, this, [this](){ runNode(selnode_); } );
}


void uiGeoDevKitWorkbenchDlg::runNode( int row )
{
    if ( row<0 || row>=nodes_.size() ) return;
    if ( node_running_ )
    {
	logMsg( QStringLiteral("当前节点正在计算，请等待完成后再执行。") );
	return;
    }
    const QString t = nodes_[row].type;
    const QString nm = nodeName( t );
    const int oldtab = viewtabs_ ? viewtabs_->currentIndex() : TabFlow;
    const bool hadprob = hasprob_;

    node_running_ = true;
    setNodeRunStatus( row, QStringLiteral("计算中") );
    setStatus( QStringLiteral("%1 · 计算中…").arg(nm) );
    logMsg( QStringLiteral("[%1] %2：开始计算（%3）")
	    .arg(row+1).arg(nm).arg(backendName()) );
    // 同步计算会占住主线程，先处理一次事件队列，让卡片上的「计算中」
    // 真正绘制出来；否则用户只会看到计算结束后的「执行完成」。
    QApplication::setOverrideCursor( Qt::WaitCursor );
    QApplication::processEvents( QEventLoop::ExcludeUserInputEvents );

    bool ok = true;
    if ( t==QStringLiteral("wavelet") ) runWavelet();
    else if ( t==QStringLiteral("attributes") ) runAttributes();
    else if ( t==QStringLiteral("unet") ) runUnet();
    else if ( t==QStringLiteral("posterior") ) runPosterior();
    else if ( t==QStringLiteral("confusion") ) runConfusion();
    else if ( t==QStringLiteral("source") )
    {
	// 运行完整流程时不打断用户：已有数据直接复用，否则载入合成体。
	if ( orig_.empty() ) loadDemo();
	else logMsg( QStringLiteral("数据体已就绪，跳过导入步骤。") );
    }
    else if ( t==QStringLiteral("horizon") )
    {
	const WBNode& n = nodes_[row];
	const QString mode = n.params.value(QStringLiteral("mode"),
					   QStringLiteral("导入层位时间"));
	const bool isconst = mode==QStringLiteral("固定时间切片")
			  || mode==QStringLiteral("constant");
	const size_t ngrid = (size_t)gridw_*gridh_;
	if ( !ngrid )
	{
	    logMsg( QStringLiteral("层位校核：请先载入数据体。") );
	    ok = false;
	}
	else if ( isconst )
	{
	    const double tm = n.params.value(QStringLiteral("time"),
		QString::number(t0_+nsamp_*dt_/2.,'f',1)).toDouble();
	    horizon_.assign( ngrid, tm );
	    horizonname_ = QStringLiteral("固定时间切片");
	    horizoninfo_ = QStringLiteral("固定时间切片：%1 ms，%2 个网格。")
			   .arg(tm,0,'f',1).arg(ngrid);
	    // 原软件布局：checkbox 固定「显示层位」，层位名交给右侧独立标签。
	    if ( showhorizon_ ) showhorizon_->setChecked(true);
	    updateDataMeta();
	    logMsg( QStringLiteral("层位校核：固定时间 %1 ms 已生成 %2 个网格点。")
		    .arg(tm,0,'f',1).arg(ngrid) );
	}
	else if ( horizon_.size()!=ngrid )
	{
	    logMsg( QStringLiteral("层位校核：尚未导入匹配的层位，请先在右侧点"
				   "「导入层位 UDF / CSV / TXT」。") );
	    ok = false;
	}
	else
	    logMsg( QStringLiteral("层位校核：%1 已就绪（%2 个网格点）。")
		    .arg(horizonname_).arg(ngrid) );
	QTimer::singleShot( 0, this, [this](){ renderInspector(); } );
    }
    else if ( t==QStringLiteral("output") )
    {
	viewtabs_->setCurrentIndex( TabSection ); renderView();
    }
    else logMsg( QStringLiteral("模块 %1 的参数已就绪。").arg(nodeName(t)) );

    // 这些节点依赖已载入的地震体；计算函数自身只会弹提示并返回，
    // 这里据此把卡片状态标成「未执行」，避免误报成功。
    if ( (t==QStringLiteral("source") || t==QStringLiteral("wavelet")
	 || t==QStringLiteral("attributes") || t==QStringLiteral("unet"))
	 && orig_.empty() ) ok = false;
    if ( t==QStringLiteral("confusion") && !hadprob && !hasprob_ ) ok = false;

    QApplication::restoreOverrideCursor();
    const QString endstatus = ok ? QStringLiteral("执行完成")
				  : QStringLiteral("未执行");
    setNodeRunStatus( row, endstatus );
    setStatus( QStringLiteral("%1 · %2").arg(nm).arg(endstatus) );
    logMsg( QStringLiteral("[%1] %2：%3")
	    .arg(row+1).arg(nm).arg(endstatus) );
    // 从流程图页发起的执行（含「运行完整流程」）保持停留在流程图，
    // 让用户看到卡片状态；从剖面/评价页发起的则保留结果视图。
    if ( oldtab==TabFlow && viewtabs_ && viewtabs_->currentIndex()!=TabFlow )
	viewtabs_->setCurrentIndex( TabFlow );
    node_running_ = false;
    QApplication::processEvents();
}


void uiGeoDevKitWorkbenchDlg::runAll()
{
    if ( busy_ )
    {
	logMsg( QStringLiteral("正在计算中，请等待当前步骤结束。") );
	return;
    }
    logMsg( QStringLiteral("===== 运行完整流程（后端：%1）=====").arg(backendName()) );
    for ( int i=0; i<nodes_.size(); i++ )
    {
	const QString t = nodes_[i].type;
	logMsg( QStringLiteral("[%1/%2] %3").arg(i+1).arg(nodes_.size()).arg(nodeName(t)) );
	runNode( i );
	QApplication::processEvents();
    }
    setStatus( QStringLiteral("流程执行完毕") );
}


void uiGeoDevKitWorkbenchDlg::previewHorizonSection()
{
    if ( horizon_.empty() )
    {
	QMessageBox::information( this, QStringLiteral("查看层位剖面"),
	    QStringLiteral("请先导入层位时间，或把层位约束改为固定时间切片并点「执行本步骤」。") );
	return;
    }
    datasource_ = QStringLiteral("original");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 0 );
    if ( showhorizon_ ) showhorizon_->setChecked( true );
    viewtabs_->setCurrentIndex( TabSection );
    renderSectionInline();
    setStatus( QStringLiteral("层位剖面 · %1").arg(horizonname_) );
    logMsg( QStringLiteral("查看层位剖面：%1（绿色曲线为层位时间）")
	    .arg(horizonname_) );
}


void uiGeoDevKitWorkbenchDlg::viewAttribute()
{
    if ( attr_.empty() )
    {
	QMessageBox::information( this, QStringLiteral("查看属性"),
	    QStringLiteral("请先执行「沿层属性计算」或导入属性 PNG。") );
	return;
    }
    datasource_ = QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 2 );
    viewtabs_->setCurrentIndex( TabAttr );
    refreshAttrPage();
    setStatus( QStringLiteral("沿层属性视图") );
}


void uiGeoDevKitWorkbenchDlg::viewPrediction()
{
    if ( !hasprob_ || prob_.empty() )
    {
	QMessageBox::information( this, QStringLiteral("查看预测"),
	    QStringLiteral("请先执行 U-Net 推理或导入概率矩阵。") );
	return;
    }
    datasource_ = QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex( 3 );
    viewtabs_->setCurrentIndex( TabPred );
    refreshPredPage();
    setStatus( QStringLiteral("U-Net 预测结果视图") );
}


void uiGeoDevKitWorkbenchDlg::viewEvaluation()
{
    viewtabs_->setCurrentIndex( TabEval );
    renderView();
    setStatus( QStringLiteral("评价结果") );
}


static GeoDevMODWT1D::Basis basisOf( const QString& s )
{
    const QByteArray key = s.toLatin1();
    for ( int bi=0; bi<GeoDevMODWT1D::NRBASES; bi++ )
    {
	const GeoDevMODWT1D::Basis bs = GeoDevMODWT1D::basisFromIdx(bi);
	if ( key==GeoDevMODWT1D::basisName(bs) ) return bs;
    }
    // 兼容旧名/未知名：db4
    return GeoDevMODWT1D::DB4;
}

// MATLAB 内置 wavedec/modwt 只支持 haar/db/sym/coif；beylkin 与
// vaidyanathan 来自 Stanford WaveLab，MATLAB 无内置同名小波，
// 这些基在 MATLAB 后端直接回退到 C++ 引擎（结果更可靠）。
static bool matlabSupportsBasis( const QString& s )
{
    return s!=QStringLiteral("beylkin") && s!=QStringLiteral("vaidyanathan");
}


//------------------------------------------------------------------------
// 计算后端：C++ 原生 / MATLAB 引擎
//
// 两者跑同一套参数、同一份输入，输出落在同一组缓冲区里，只有 "谁在算"
// 不同。选择保存在 %APPDATA%/OpendTect/GeoDevKit.ini，下次启动沿用；
// 也可用环境变量 OD_GEODEVKIT_BACKEND=matlab|cpp 临时覆盖（验收用）。
//------------------------------------------------------------------------

void uiGeoDevKitWorkbenchDlg::restoreBackend()
{
    QSettings st( QSettings::IniFormat, QSettings::UserScope,
		  QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    matlabexe_ = st.value( QStringLiteral("matlabExe") ).toString();
    matlabmodel_ = st.value( QStringLiteral("matlabModel") ).toString();
    int idx = st.value( QStringLiteral("backend"), 0 ).toInt();
    const QByteArray env = qgetenv( "OD_GEODEVKIT_BACKEND" );
    if ( env.compare("matlab",Qt::CaseInsensitive)==0 ) idx = 1;
    else if ( env.compare("cpp",Qt::CaseInsensitive)==0 ) idx = 0;
    if ( idx<0 || idx>1 ) idx = 0;
    if ( backendcombo_ )
    {
	const bool blocked = backendcombo_->blockSignals( true );
	backendcombo_->setCurrentIndex( idx );
	backendcombo_->blockSignals( blocked );
    }
    backend_ = idx;
    if ( backend_==1 )
	logMsg( QStringLiteral("计算后端：MATLAB 引擎（%1）")
		.arg( matlabExe().isEmpty() ? QStringLiteral("未找到 matlab.exe")
					    : matlabExe() ) );
}


void uiGeoDevKitWorkbenchDlg::setBackend( int idx )
{
    if ( idx<0 ) idx = 0;
    if ( idx>1 ) idx = 1;
    if ( idx==backend_ && backendcombo_ &&
	 backendcombo_->currentIndex()==idx ) return;
    backend_ = idx;
    saveBackend();
    if ( backend_==1 )
    {
	const QString exe = matlabExe();
	logMsg( QStringLiteral("计算后端切换为 MATLAB 引擎；MATLAB=%1")
		.arg( exe.isEmpty()
		    ? QStringLiteral("未找到，请到「计算环境」指定 matlab.exe")
		    : exe ) );
	setStatus( exe.isEmpty() ? QStringLiteral("MATLAB 引擎（未配置）")
				 : QStringLiteral("MATLAB 引擎") );
    }
    else
    {
	logMsg( QStringLiteral("计算后端切换为 C++ 原生引擎"
			       "（GeoDevMODWT1D + ONNX Runtime）。") );
	setStatus( QStringLiteral("C++ 原生引擎") );
    }
}


void uiGeoDevKitWorkbenchDlg::saveBackend()
{
    QSettings st( QSettings::IniFormat, QSettings::UserScope,
		  QStringLiteral("OpendTect"), QStringLiteral("GeoDevKit") );
    st.setValue( QStringLiteral("backend"), backend_ );
    if ( !matlabexe_.isEmpty() )
	st.setValue( QStringLiteral("matlabExe"), matlabexe_ );
    if ( !matlabmodel_.isEmpty() )
	st.setValue( QStringLiteral("matlabModel"), matlabmodel_ );
    st.sync();
}


QString uiGeoDevKitWorkbenchDlg::backendName() const
{
    return backend_ ? QStringLiteral("MATLAB 引擎（matlab -batch）")
		    : QStringLiteral("C++ 原生（MODWT + ONNX Runtime）");
}


QString uiGeoDevKitWorkbenchDlg::matlabExe() const
{
    if ( !matlabexe_.isEmpty() && QFileInfo(matlabexe_).isFile() )
	return matlabexe_;
    std::vector<std::string> cands;
    GeoDevMatlabBridge::candidates( cands );
    for ( const std::string& c : cands )
    {
	const QString p = QString::fromLocal8Bit( c.c_str() );
	if ( QFileInfo(p).isFile() ) return p;
    }
    return QString();
}


QString uiGeoDevKitWorkbenchDlg::matlabScriptDir() const
{
    FilePath p( GetSoftwareDir(false) );
    p.add( "share" ).add( "GeoDevKit" ).add( "matlab" );
    return QString::fromUtf8( p.fullPath().buf() );
}


QString uiGeoDevKitWorkbenchDlg::matlabModel() const
{
    if ( !matlabmodel_.isEmpty() && QFileInfo(matlabmodel_).isFile() )
	return matlabmodel_;
    FilePath p( GetSoftwareDir(false) );
    p.add( "share" ).add( "GeoDevKit" ).add( "models" );
    p.add( "sihe_unet_real.mat" );
    const QString inst = QString::fromUtf8( p.fullPath().buf() );
    if ( QFileInfo(inst).isFile() ) return inst;
    // 开发机兜底：老版工作台解包目录里的原始权重。
    const QString dev = QStringLiteral(
	"E:/矿大项目/软件test/unpacked/resources/backend/models/Net-portable.mat" );
    if ( QFileInfo(dev).isFile() ) return dev;
    return QString();
}


QString uiGeoDevKitWorkbenchDlg::pythonExe() const
{
    const QByteArray env = qgetenv( "PYTHON_EXE" );
    if ( !env.isEmpty() && QFileInfo(QString::fromLocal8Bit(env.constData())).isFile() )
	return QString::fromLocal8Bit( env.constData() );
    std::vector<std::string> cands;
    GeoDevPythonBridge::candidates( cands );
    for ( const std::string& c : cands )
    {
	// 优先选用带 numpy+onnx 的解释器：逐个探测脚本可 import。
	const QString p = QString::fromLocal8Bit( c.c_str() );
	if ( !QFileInfo(p).isFile() ) continue;
	QProcess probe;
	probe.setProgram( p );
	probe.setArguments( QStringList() << QStringLiteral("-c")
	    << QStringLiteral("import numpy,onnx") );
	probe.setProcessChannelMode( QProcess::MergedChannels );
	probe.setStandardInputFile( QProcess::nullDevice() );
	probe.start();
	if ( probe.waitForFinished(15000) && probe.exitCode()==0 )
	    return p;
    }
    return QString();
}


QString uiGeoDevKitWorkbenchDlg::pythonScriptDir() const
{
    FilePath p( GetSoftwareDir(false) );
    p.add( "share" ).add( "GeoDevKit" ).add( "python" );
    const QString inst = QString::fromUtf8( p.fullPath().buf() );
    if ( QFileInfo(inst + QStringLiteral("/geodevkit_train.py")).isFile() )
	return inst;
    // 开发机兜底：源码树里的 python 目录。
    const QString dev = QStringLiteral(
	"D:/OpendTect/Plugins-Custom/uiGeoDevKit/python" );
    if ( QFileInfo(dev + QStringLiteral("/geodevkit_train.py")).isFile() )
	return dev;
    return inst;
}


void uiGeoDevKitWorkbenchDlg::gatherTraces( std::vector<float>& tr,int ns ) const
{
    const int want = gridw_*gridh_;
    tr.assign( (size_t)want*ns, 0.f );
    if ( (int)realtraces_.size() >= want*ns && ns>0 )
    {
	std::copy( realtraces_.begin(), realtraces_.begin()+(size_t)want*ns,
		   tr.begin() );
	return;
    }
    if ( !curmid_.isUdf() )
    {
	SeisTrcReader rdr( curmid_, Seis::Vol );
	if ( rdr.prepareWork() )
	{
	    SeisTrc trc;
	    int cnt = 0;
	    while ( cnt<want && rdr.get(trc) )
	    {
		const int avail = std::min( ns, trc.size() );
		for ( int i=0; i<avail; i++ )
		    tr[(size_t)cnt*ns+i] = trc.get(i,0);
		for ( int i=avail; i<ns; i++ )
		    tr[(size_t)cnt*ns+i] = tr[(size_t)cnt*ns+(avail?avail-1:0)];
		cnt++;
	    }
	    if ( cnt>0 ) return;
	}
    }
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    const int k = y*gridw_+x;
	    for ( int s=0; s<ns; s++ )
		tr[(size_t)k*ns+s] = float(
		    100.*std::sin(s*0.05+x*0.11)*std::cos(y*0.07)
		    + 30.*std::sin((x+y+s)*0.03) + (x*13+y*7)%17 );
	}
}


bool uiGeoDevKitWorkbenchDlg::runWaveletMatlab( const std::vector<float>& traces,
	int ns,const QString& basis,int level,const bool* mask,QString& used )
{
    const QString exe = matlabExe();
    if ( exe.isEmpty() )
    {
	logMsg( QStringLiteral("MATLAB 引擎不可用：未找到 matlab.exe，"
			       "请在「计算环境」中指定路径。") );
	return false;
    }
    if ( ns<=0 || traces.empty() ) return false;
    if ( !matlabSupportsBasis(basis) )
    {
	logMsg( QStringLiteral("小波基 %1 在 MATLAB 无内置实现，"
			       "自动使用 C++ 原生引擎。").arg(basis) );
	return false;
    }
    const int ntraces = (int)traces.size()/ns;

    busy_ = true;
    GeoDevMatlabBridge mb;
    mb.setExecutable( exe.toLocal8Bit().constData() );
    mb.setScriptDir( matlabScriptDir().toLocal8Bit().constData() );
    BufferString err;
    std::vector<float> out;
    logMsg( QStringLiteral("MATLAB 引擎：modwt/modwtmra，%1 道 × %2 采样 × %3 层"
			   "（首次调用需等待 MATLAB 启动，约 10-20 秒）…")
	    .arg(ntraces).arg(ns).arg(level) );
    setStatus( QStringLiteral("MATLAB 计算中…") );
    QApplication::setOverrideCursor( Qt::WaitCursor );
    const bool ok = mb.waveletReconstruct( traces.data(), ntraces, ns,
	basis.toLatin1().constData(), level, mask, out, err,
	[this](const char* ln){ logMsg( QString::fromUtf8(ln) ); } );
    QApplication::restoreOverrideCursor();
    busy_ = false;
    if ( !ok )
    {
	logMsg( QStringLiteral("MATLAB 小波重构失败：%1")
		.arg(QString::fromUtf8(QByteArray(err.buf()))) );
	return false;
    }
    const int sidx = std::min( sampleidx_, ns-1 );
    const int want = gridw_*gridh_;
    const bool fullok = ns==nsamp_;
    if ( fullok && (int)processedfull_.size()!=want*ns )
	processedfull_.assign( (size_t)want*ns, 0.f );
    for ( int k=0; k<ntraces && k<want; k++ )
    {
	proc_[k] = out[(size_t)k*ns+sidx];
	if ( fullok && out.size()>=(size_t)(k+1)*ns )
	    std::copy( out.begin()+(size_t)k*ns, out.begin()+(size_t)(k+1)*ns,
		       processedfull_.begin()+(size_t)k*ns );
    }
    ++texversion_;   // 三维正交切片纹理缓存失效
    used = QStringLiteral("MATLAB 引擎（modwt + modwtmra）");
    return true;
}


bool uiGeoDevKitWorkbenchDlg::runUnetMatlab( const std::vector<float>& img,
	int w,int h,std::vector<float>& faultprob )
{
    const QString exe = matlabExe();
    if ( exe.isEmpty() )
    {
	logMsg( QStringLiteral("MATLAB 引擎不可用：未找到 matlab.exe。") );
	return false;
    }
    const QString mdl = matlabModel();
    if ( mdl.isEmpty() )
    {
	logMsg( QStringLiteral("MATLAB 推理缺少权重：未找到 Net-portable.mat"
			       "（可在「计算环境」中指定）。") );
	return false;
    }

    busy_ = true;
    GeoDevMatlabBridge mb;
    mb.setExecutable( exe.toLocal8Bit().constData() );
    mb.setScriptDir( matlabScriptDir().toLocal8Bit().constData() );
    BufferString err;
    logMsg( QStringLiteral("MATLAB 引擎：semanticseg，%1×%2，权重=%3…")
	    .arg(h).arg(w).arg(mdl) );
    setStatus( QStringLiteral("MATLAB 推理中…") );
    QApplication::setOverrideCursor( Qt::WaitCursor );
    const bool ok = mb.unetProbability( img.data(), w, h,
	mdl.toLocal8Bit().constData(), faultprob, err,
	[this](const char* ln){ logMsg( QString::fromUtf8(ln) ); } );
    QApplication::restoreOverrideCursor();
    busy_ = false;
    if ( !ok )
    {
	logMsg( QStringLiteral("MATLAB U-Net 推理失败：%1")
		.arg(QString::fromUtf8(QByteArray(err.buf()))) );
	return false;
    }
    return true;
}


void uiGeoDevKitWorkbenchDlg::runWavelet()
{
    if ( orig_.empty() ) { QMessageBox::warning(this,QStringLiteral("小波重构"),QStringLiteral("请先载入数据体。")); return; }
    int nodeidx = -1;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("wavelet") ) { nodeidx=i; break; }
    if ( nodeidx<0 ) { addNode(QStringLiteral("wavelet")); nodeidx=nodes_.size()-1; }
    const WBNode& n = nodes_[nodeidx];
    const QString basisnm = n.params.value(QStringLiteral("basis"),QStringLiteral("db4"));
    const int level = std::max(1,std::min(8,
		n.params.value(QStringLiteral("level"),QStringLiteral("4")).toInt()));
    const QString mode = n.params.value(QStringLiteral("mode"),QStringLiteral("single"));
    bool mask[20]; for ( int i=0; i<20; i++ ) mask[i]=false;
    if ( mode==QStringLiteral("all") )
	for ( int i=0; i<=level; i++ ) mask[i]=true;
    else if ( mode==QStringLiteral("selected") )
    {
	const QStringList bs = n.params.value(QStringLiteral("bands"),QStringLiteral("D1,D2,A5"))
				.split(',',Qt::SkipEmptyParts);
	for ( const QString& b : bs )
	{
	    const QString s = b.trimmed();
	    if ( s==QStringLiteral("A")+QString::number(level) || s.startsWith(QStringLiteral("A")) )
		mask[level]=true;
	    else if ( s.startsWith(QStringLiteral("D")) )
	    {
		int j = s.mid(1).toInt()-1;
		if ( j>=0 && j<level ) mask[j]=true;
	    }
	}
    }
    else
    {
	const QString s = n.params.value(QStringLiteral("band"),QStringLiteral("D1")).trimmed();
	if ( s.startsWith(QStringLiteral("A")) ) mask[level]=true;
	else
	{
	    int j = s.mid(1).toInt()-1;
	    if ( j>=0 && j<level ) mask[j]=true;
	    else mask[0]=true;
	}
    }
    QStringList label;
    for ( int i=0; i<level; i++ ) if ( mask[i] ) label << QStringLiteral("D%1").arg(i+1);
    if ( mask[level] ) label << QStringLiteral("A%1").arg(level);
    lastwaveletbasis_ = basisnm;
    lastwaveletlabel_ = label.join(QStringLiteral(" + "));

    const int want = gridw_*gridh_;
    proc_.assign( want, 0.f );
    const int ns = std::max( 8, std::min( nsamp_>0?nsamp_:512, 2048 ) );
    const int sidx = std::min( sampleidx_, ns-1 );
    // 只有采样数与体一致时才生成完整重构体，剖面视图才能显示真正的
    // 小波重构剖面；否则（超长道被截断）退化为仅单切片的 proc_。
    const bool fullok = ns==nsamp_;
    if ( fullok ) processedfull_.assign( (size_t)want*ns, 0.f );
    else processedfull_.clear();
    ++texversion_;   // 三维正交切片纹理缓存失效

    std::vector<float> traces;
    gatherTraces( traces, ns );

    QString used = QStringLiteral("C++ 原生（GeoDevMODWT1D）");
    bool done = false;
    if ( backend_==1 )
	done = runWaveletMatlab( traces, ns, basisnm, level, mask, used );
    if ( backend_==1 && !done )
    {
	logMsg( QStringLiteral("已回退到 C++ 原生引擎继续计算。") );
	used = QStringLiteral("C++ 原生（MATLAB 失败回退）");
    }

    if ( !done )
    {
	GeoDevMODWT1D eng( basisOf(basisnm) );
	std::vector<float> sig( ns ), out( ns );
	for ( int k=0; k<want; k++ )
	{
	    const float* row = &traces[(size_t)k*ns];
	    for ( int s=0; s<ns; s++ ) sig[s] = row[s];
	    if ( eng.decompose(sig.data(),ns,level) &&
		 eng.reconstruct(mask,out.data(),ns) )
	    {
		proc_[k] = out[sidx];
		if ( fullok )
		    std::copy( out.begin(), out.end(),
			       processedfull_.begin()+(size_t)k*ns );
	    }
	    if ( k%4000==0 ) QApplication::processEvents();
	}
    }

    datasource_ = QStringLiteral("processed");
    if ( srccombo_ ) srccombo_->setCurrentIndex(1);
    renderView();
    logMsg( QStringLiteral("MODWT 重构完成：基=%1 层数=%2 分量=%3（%4）；后端=%5")
	    .arg(basisnm).arg(level).arg(label.join(QStringLiteral(" + ")))
	    .arg(mode).arg(used) );
    setStatus( QStringLiteral("小波重构完成") );
}


void uiGeoDevKitWorkbenchDlg::runAttributes()
{
    if ( orig_.empty() ) { QMessageBox::warning(this,QStringLiteral("沿层属性"),QStringLiteral("请先载入数据体。")); return; }
    // An explicitly imported attribute map wins over a recomputation from the
    // seismic volume; this keeps the pipeline aligned with the legacy app,
    // which feeds the imported map straight into U-Net.
    if ( attrfromfile_ && !attr_.empty() )
    {
	datasource_ = QStringLiteral("attribute");
	if ( srccombo_ ) srccombo_->setCurrentIndex(2);
	viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
	logMsg( QStringLiteral("沿层属性：沿用已导入的属性图（%1×%2），不再用重构体重算。")
		.arg( attrimgw_>0 ? attrimgw_ : gridw_ )
		.arg( attrimgh_>0 ? attrimgh_ : gridh_ ) );
	setStatus( QStringLiteral("沿层属性（导入图）") );
	return;
    }
    int nodeidx=-1;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("attributes") ) { nodeidx=i; break; }
    if ( nodeidx<0 ) { addNode(QStringLiteral("attributes")); nodeidx=nodes_.size()-1; }
    const WBNode& n = nodes_[nodeidx];
    const QString srcname = n.params.value(QStringLiteral("source"),
					   QStringLiteral("小波重构体"));
    const bool useproc = srcname==QStringLiteral("小波重构体");
    const size_t ngrid = (size_t)gridw_*gridh_;
    const std::vector<float>* vol = nullptr;
    if ( useproc && processedfull_.size()==ngrid*(size_t)nsamp_ )
	vol = &processedfull_;
    else if ( volumefull_.size()==ngrid*(size_t)nsamp_ )
	vol = &volumefull_;
    if ( !vol || nsamp_<=0 )
    {
	QMessageBox::warning( this, QStringLiteral("沿层属性"),
	    QStringLiteral("当前数据体没有完整采样，无法按层位时间插值。") );
	return;
    }

    QString kind = n.params.value(QStringLiteral("attribute"),QStringLiteral("沿层振幅"));
    if ( kind==QStringLiteral("振幅") ) kind = QStringLiteral("沿层振幅");
    else if ( kind==QStringLiteral("绝对振幅") ) kind = QStringLiteral("平均绝对振幅");
    else if ( kind==QStringLiteral("能量") ) kind = QStringLiteral("窗内能量");
    const int hw = std::max(0,std::min(64,
		n.params.value(QStringLiteral("halfwindow"),QStringLiteral("3")).toInt()));
    const bool centeronly = kind==QStringLiteral("沿层振幅");
    const int half = centeronly ? 0 : hw;

    // 层位时间：文件模式用导入/校核后的层位；固定模式用节点参数时间。
    std::vector<double> times( ngrid,
	std::numeric_limits<double>::quiet_NaN() );
    bool isconst = false;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("horizon") )
	{
	    const QString hm = nodes_[i].params.value(QStringLiteral("mode"),
						QStringLiteral("导入层位时间"));
	    isconst = hm==QStringLiteral("固定时间切片") || hm==QStringLiteral("constant");
	    break;
	}
    if ( isconst )
    {
	 WBNode horizonnode;
	 for ( int i=0; i<nodes_.size(); i++ )
	     if ( nodes_[i].type==QStringLiteral("horizon") ) { horizonnode=nodes_[i]; break; }
	 const double tm = horizonnode.params.value(QStringLiteral("time"),
	     QString::number(t0_+nsamp_*dt_/2.,'f',1)).toDouble();
	 std::fill( times.begin(), times.end(), tm );
    }
    else if ( horizon_.size()==ngrid )
	times = std::vector<double>( horizon_.begin(), horizon_.end() );
    else
    {
	logMsg( QStringLiteral("沿层属性跳过：未导入匹配的层位，请把层位约束改为"
			       "固定时间切片，或先在「层位导入与校核」节点导入层位。") );
	setStatus( QStringLiteral("沿层属性：缺少层位约束") );
	return;
    }

    auto sample = [this,vol]( size_t base,double z )->float {
	if ( z<0. || z>nsamp_-1 ) return std::numeric_limits<float>::quiet_NaN();
	const int a = (int)std::floor(z);
	const int b = std::min( a+1, nsamp_-1 );
	const double f = z-a;
	if ( f<1e-8 ) return (*vol)[base+(size_t)a];
	const float va = (*vol)[base+(size_t)a];
	const float vb = (*vol)[base+(size_t)b];
	if ( !std::isfinite(va) || !std::isfinite(vb) )
	    return std::numeric_limits<float>::quiet_NaN();
	return float( va*(1.-f) + vb*f );
    };

    attr_.assign( ngrid, std::numeric_limits<float>::quiet_NaN() );
    int valid=0; float mn=std::numeric_limits<float>::max();
    float mx=-std::numeric_limits<float>::max();
    for ( size_t k=0; k<ngrid; k++ )
    {
	const double z = (times[k]-t0_)/dt_;
	double sum=0., squares=0., absSum=0.;
	bool ok = true;
	for ( int j=-half; j<=half && ok; j++ )
	{
	    const float v = sample( k*(size_t)nsamp_, z+j );
	    if ( !std::isfinite(v) ) { ok=false; break; }
	    sum += v; squares += double(v)*v; absSum += std::fabs(v);
	}
	if ( !ok ) continue;
	const int cnt = 2*half+1;
	double val = 0.;
	if ( kind==QStringLiteral("均方根振幅") ) val = std::sqrt(squares/cnt);
	else if ( kind==QStringLiteral("平均绝对振幅") ) val = absSum/cnt;
	else if ( kind==QStringLiteral("窗内能量") ) val = squares;
	else if ( kind==QStringLiteral("窗内振幅方差") )
	    val = std::max( 0., squares/cnt - (sum/cnt)*(sum/cnt) );
	else val = sample( k*(size_t)nsamp_, z );
	attr_[k] = float(val);
	valid++;
	mn = std::min( mn, float(val) ); mx = std::max( mx, float(val) );
    }
    if ( !valid )
    {
	logMsg( QStringLiteral("沿层属性跳过：当前层位时间或属性时窗不在地震体"
			       "有效采样范围内。") );
	attr_.assign( ngrid, 0.f );
	setStatus( QStringLiteral("沿层属性：层位时间超出采样范围") );
	return;
    }
    for ( float& v : attr_ )
	if ( !std::isfinite(v) ) v = 0.f;   // 层位空缺处显示为中性色
    datasource_ = QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex(2);
    viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
    attrfromfile_ = false;
    attrimgw_ = attrimgh_ = 0;
    logMsg( QStringLiteral("沿层属性完成：%1 · 输入=%2 · 层位=%3 · "
			   "时窗=%4 点 · 有效 %5 点 · 范围 %6..%7")
	    .arg(kind)
	    .arg( useproc ? QStringLiteral("小波重构体") : QStringLiteral("原始体") )
	    .arg( isconst ? QStringLiteral("固定时间切片") : horizonname_ )
	    .arg(2*half+1).arg(valid)
	    .arg(mn,0,'g',4).arg(mx,0,'g',4) );
    setStatus( QStringLiteral("沿层属性完成") );
}


void uiGeoDevKitWorkbenchDlg::runUnet()
{
    // 内置预测样例只有属性图、没有地震体，仍允许推理（对齐原软件
    // 「内置预测样例 → 计算后验概率」路径）。
    if ( orig_.empty() && attr_.empty() ) { QMessageBox::warning(this,QStringLiteral("U-Net"),QStringLiteral("请先载入数据体。")); return; }
    FilePath mdlbase( GetSoftwareDir(false) );
    mdlbase.add( "share" ).add( "GeoDevKit" ).add( "models" );
    FilePath realmdl( mdlbase ), phmdl( mdlbase );
    realmdl.add( "sihe_unet_real.onnx" );
    phmdl.add( "sihe_unet_placeholder.onnx" );
    const bool usereal = realmdl.exists();

    const int ph=208, pw=240, npix=ph*pw;
    // 优先用导入的沿层属性图，与老版 /api/infer 的输入语义一致；
    // 未导入时退回小波重构体 / 原始体网格。
    const bool hasattr = !attr_.empty();
    // The provided real network was trained on uint8-scale images (0..255): the
    // ONNX graph bakes zerocenter normalization, and MATLAB semanticseg eats a
    // uint8 image directly. attr_ is stored as 0..1, so restore that scale.
    // Placeholder/demo data keeps the legacy min-max normalization into 0..1.
    const bool uint8scale = hasattr && ( usereal || backend_==1 );
    const std::vector<float>& src = !attr_.empty() ? attr_
				  : (!proc_.empty() ? proc_ : orig_);
    const int srcw = attrfromfile_ && attrimgw_>0 ? attrimgw_ : gridw_;
    const int srch = attrfromfile_ && attrimgh_>0 ? attrimgh_ : gridh_;
    QString scalemode = QStringLiteral("自动映射");
    double scaleLo = 0., scaleHi = 1.;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    scalemode = nodes_[i].params.value(QStringLiteral("scale"),
					      QStringLiteral("自动映射"));
	    scaleLo = nodes_[i].params.value(QStringLiteral("scaleMin"),QStringLiteral("0")).toDouble();
	    scaleHi = nodes_[i].params.value(QStringLiteral("scaleMax"),QStringLiteral("1")).toDouble();
	    break;
	}
    const bool fixedscale = scalemode==QStringLiteral("固定范围") && scaleHi>scaleLo;
    if ( fixedscale )
	logMsg( QStringLiteral("灰度映射：固定范围 [%1, %2]")
		.arg(scaleLo).arg(scaleHi) );

    std::vector<float> img( npix, 0.f );
    for ( int y=0; y<ph; y++ )
	for ( int x=0; x<pw; x++ )
	{
	    const int sy = std::min(srch-1, y*srch/ph);
	    const int sx = std::min(srcw-1, x*srcw/pw);
	    // 源行跨度必须用 srcw（导入属性图=240，地震体=gridw_），不能用
	    // gridw_：昨晚把 gridw_ 从 240 改成 215 后，属性图仍按 240 存，
	    // 用 215 索引会让每行错位，导致 U-Net 输入图错乱、F1 崩塌。
	    float v = src[(size_t)sy*srcw+sx];
	    if ( fixedscale )
		v = float( (v-scaleLo)/(scaleHi-scaleLo) );
	    img[(size_t)y*pw+x] = uint8scale ? v*255.f : v;
	}
    if ( !uint8scale )
    {
	float mn=img[0],mx=img[0];
	for ( float v : img ) { mn=std::min(mn,v); mx=std::max(mx,v); }
	const float sc = (mx-mn)>1e-6f ? 1.f/(mx-mn) : 0.f;
	for ( float& v : img ) v = (v-mn)*sc;
    }

    std::vector<float> prob2( 2*npix, 0.f );
    bool got = false;
    QString used;

    if ( backend_==1 )
    {
	// MATLAB 侧只认 uint8 属性图，这里把准备好的输入量化成 0..255。
	std::vector<float> u8( npix, 0.f );
	for ( int i=0; i<npix; i++ )
	{
	    float v = std::round( img[i] * ( uint8scale ? 1.f : 255.f ) );
	    u8[i] = std::max( 0.f, std::min( 255.f, v ) );
	}
	std::vector<float> fault;
	if ( runUnetMatlab( u8, pw, ph, fault ) && (int)fault.size()==npix )
	{
	    for ( int i=0; i<npix; i++ )
	    {
		prob2[i] = 1.f - fault[i];
		prob2[npix+i] = fault[i];
	    }
	    got = true;
	    used = QStringLiteral("MATLAB 引擎（semanticseg）");
	}
	else
	    logMsg( QStringLiteral("已回退到 ONNX Runtime 推理。") );
    }

    if ( !got )
    {
	const bool useuser = !usermodel_.isEmpty()
	    && usermodel_.endsWith(QStringLiteral(".onnx"),Qt::CaseInsensitive)
	    && QFileInfo(usermodel_).isFile();
	QString mdlpath = useuser ? usermodel_
			: QString::fromUtf8((usereal?realmdl:phmdl).fullPath().buf());
	const QByteArray mfn = mdlpath.toUtf8();
	GeoDevONNXSession sess;
	BufferString err;
	if ( !sess.load(mfn.constData(),err) )
	{
	    QMessageBox::warning( this, QStringLiteral("U-Net 推理"),
		QStringLiteral("ONNX 模型加载失败：%1").arg(QString::fromUtf8(QByteArray(err.buf()))) );
	    return;
	}
	if ( !sess.infer(img.data(),ph,pw,prob2.data(),(int)prob2.size(),err) )
	{
	    QMessageBox::warning( this, QStringLiteral("U-Net 推理"),
		QStringLiteral("ONNX 推理失败：%1").arg(QString::fromUtf8(QByteArray(err.buf()))) );
	    return;
	}
	used = useuser ? QStringLiteral("C++ 原生（ONNX 导入权重）")
	     : usereal ? QStringLiteral("C++ 原生（ONNX 真实权重）")
		       : QStringLiteral("C++ 原生（ONNX 占位权重）");
    }

    // 输出映射：导入属性图时概率图保持原图像素尺寸，便于与同尺寸真实
    // 标签逐点对照；否则映射回地震网格。
    const int outw = attrfromfile_ && attrimgw_>0 ? attrimgw_ : gridw_;
    const int outh = attrfromfile_ && attrimgh_>0 ? attrimgh_ : gridh_;
    probw_ = outw; probh_ = outh;
    prob_.assign( (size_t)outw*outh, 0.f );
    for ( int y=0; y<outh; y++ )
	for ( int x=0; x<outw; x++ )
	{
	    const int sy = std::min(ph-1, y*ph/std::max(1,outh-1));
	    const int sx = std::min(pw-1, x*pw/std::max(1,outw-1));
	    prob_[(size_t)y*outw+x] = prob2[npix + sy*pw+sx];
	}
    hasprob_ = true;
    datasource_ = QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
    viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
    refreshPredPage();   // 预测页同步刷新（切到「预测」页即可看断层概率图）
    logMsg( QStringLiteral("U-Net 推理完成：208×240 → 2 类概率；输入源=%1；后端=%2。")
	    .arg( !attr_.empty() ? QStringLiteral("导入的沿层属性图")
				: QStringLiteral("小波重构体网格") )
	    .arg(used) );
    setStatus( QStringLiteral("U-Net 推理完成") );
}


void uiGeoDevKitWorkbenchDlg::runPosterior()
{
    // 与原软件评价口径一致：evaluationSource=model 且尚未推理时，
    // 「计算后验概率」先自动跑一遍 U-Net，而不是拿合成演示概率顶替。
    if ( !hasprob_ && !attr_.empty() )
    {
	runUnet();
	if ( !hasprob_ ) return;
    }
    if ( !hasprob_ ) { loadEvaluationDemo(); }
    if ( prob_.empty() ) return;
    const float thr = thrspin_ ? (float)thrspin_->value() : 0.5f;
    int reliable=0, fairly=0, weak=0, nonfault=0;
    float mn=prob_[0], mx=prob_[0], sum=0.f;
    for ( float p : prob_ )
    {
	mn=std::min(mn,p); mx=std::max(mx,p); sum+=p;
	if ( p>=0.9f ) reliable++;
	else if ( p>=0.7f ) fairly++;
	else if ( p>=thr ) weak++;
	else nonfault++;
    }
    const int n=(int)prob_.size();
    logMsg( QStringLiteral("后验概率：min=%1 max=%2 mean=%3；可靠=%4 较可靠=%5 不可靠=%6 非断层=%7")
	    .arg(mn).arg(mx).arg(sum/n).arg(reliable).arg(fairly).arg(weak).arg(nonfault) );
    metrics_.insert( QStringLiteral("p_min"), QString::number(mn) );
    metrics_.insert( QStringLiteral("p_max"), QString::number(mx) );
    metrics_.insert( QStringLiteral("p_mean"), QString::number(sum/n) );
    metrics_.insert( QStringLiteral("reliable"), QString::number(reliable) );
    const int faultpts = reliable+fairly+weak;
    // 论文口径：三级占比以 p>=0.5 的预测断层点为分母；alpha=Σ|y-p|。
    double alpha=0.; int npair=0;
    if ( hastruth_ && truth_.size()==prob_.size() )
	for ( size_t i=0; i<prob_.size(); i++ )
	{
	    if ( !std::isfinite(prob_[i]) || !std::isfinite(truth_[i]) ) continue;
	    alpha += std::fabs(double(truth_[i])-double(prob_[i]));
	    npair++;
	}
    metrics_.insert( QStringLiteral("fault_points"), QString::number(faultpts) );
    metrics_.insert( QStringLiteral("reliable_share"),
	QString::number(faultpts ? double(reliable)/faultpts : 0.,'f',4) );
    metrics_.insert( QStringLiteral("fairly_share"),
	QString::number(faultpts ? double(fairly)/faultpts : 0.,'f',4) );
    metrics_.insert( QStringLiteral("weak_share"),
	QString::number(faultpts ? double(weak)/faultpts : 0.,'f',4) );
    metrics_.insert( QStringLiteral("alpha"), QString::number(alpha,'f',3) );
    metrics_.insert( QStringLiteral("mae"),
	QString::number(npair ? alpha/npair : 0.,'f',4) );
    if ( evalinfo_ )
	evalinfo_->setText( QStringLiteral(
	    "后验概率 · 可靠 %1 / 较可靠 %2 / 不可靠 %3 / 非断层 %4\n"
	    "可靠占比 %5 · 较可靠占比 %6 · 不可靠占比 %7\n"
	    "概率误差 α=%8 · MAE=%9（%10 对标签）")
	    .arg(reliable).arg(fairly).arg(weak).arg(nonfault)
	    .arg(faultpts ? double(reliable)/faultpts : 0.,0,'f',4)
	    .arg(faultpts ? double(fairly)/faultpts : 0.,0,'f',4)
	    .arg(faultpts ? double(weak)/faultpts : 0.,0,'f',4)
	    .arg(alpha,0,'f',3).arg(npair ? alpha/npair : 0.,0,'f',4).arg(npair) );
    logMsg( QStringLiteral("可靠性分级占比：可靠 %1 / 较可靠 %2 / 不可靠 %3；"
			   "α=%4，MAE=%5（%6 对标签）")
	    .arg(faultpts ? double(reliable)/faultpts : 0.,0,'f',4)
	    .arg(faultpts ? double(fairly)/faultpts : 0.,0,'f',4)
	    .arg(faultpts ? double(weak)/faultpts : 0.,0,'f',4)
	    .arg(alpha,0,'f',3).arg(npair ? alpha/npair : 0.,0,'f',4).arg(npair) );
    datasource_ = QStringLiteral("result");
    viewtabs_->setCurrentIndex( TabEval );
    setEvalMode( 0 );
    setStatus( QStringLiteral("后验概率已计算") );
}


void uiGeoDevKitWorkbenchDlg::runConfusion()
{
    if ( !hasprob_ || prob_.empty() )
    { QMessageBox::warning(this,QStringLiteral("混淆矩阵"),QStringLiteral("请先计算后验概率或导入概率矩阵。")); return; }
    // 没有真实标签时不再弹窗打断流程，自动补一份同尺寸演示标签，
    // 并在日志/指标里明确标注口径，避免把演示数字当成模型精度。
    if ( !hastruth_ || truth_.size()!=prob_.size() )
	makeDemoTruth();
    if ( !hastruth_ || truth_.size()!=prob_.size() )
    { QMessageBox::warning(this,QStringLiteral("混淆矩阵"),
	QStringLiteral("无法生成与概率图同行列的标签，请检查网格尺寸设置。")); return; }
    const float thr = evalThreshold();
    int tp=0,fp=0,tn=0,fn=0;
    for ( size_t i=0; i<prob_.size(); i++ )
    {
	const bool pred = prob_[i]>=thr;
	const bool real = truth_[i]>=0.5f;
	if ( pred && real ) tp++;
	else if ( pred && !real ) fp++;
	else if ( !pred && real ) fn++;
	else tn++;
    }
    const double n = (double)prob_.size();
    const double acc=(tp+tn)/n;
    const double prec=(tp+fp)?(double)tp/(tp+fp):0.;
    const double rec=(tp+fn)?(double)tp/(tp+fn):0.;
    const double f1=(prec+rec)?2*prec*rec/(prec+rec):0.;
    const double iou=(tp+fp+fn)?(double)tp/(tp+fp+fn):0.;
    metrics_.insert(QStringLiteral("TP"),QString::number(tp));
    metrics_.insert(QStringLiteral("FP"),QString::number(fp));
    metrics_.insert(QStringLiteral("TN"),QString::number(tn));
    metrics_.insert(QStringLiteral("FN"),QString::number(fn));
    metrics_.insert(QStringLiteral("Accuracy"),QString::number(acc,'f',4));
    metrics_.insert(QStringLiteral("Precision"),QString::number(prec,'f',4));
    metrics_.insert(QStringLiteral("Recall"),QString::number(rec,'f',4));
    metrics_.insert(QStringLiteral("F1"),QString::number(f1,'f',4));
    metrics_.insert(QStringLiteral("IoU"),QString::number(iou,'f',4));
    metrics_.insert(QStringLiteral("label_source"),
		    truthisdemo_ ? QStringLiteral("demo") : QStringLiteral("real"));
    logMsg( QStringLiteral("混淆矩阵：TP=%1 FP=%2 TN=%3 FN=%4；Accuracy=%5 Precision=%6 Recall=%7 F1=%8 IoU=%9")
	    .arg(tp).arg(fp).arg(tn).arg(fn)
	    .arg(acc,0,'f',4).arg(prec,0,'f',4).arg(rec,0,'f',4)
	    .arg(f1,0,'f',4).arg(iou,0,'f',4) );
    if ( evalinfo_ )
	evalinfo_->setText( QStringLiteral(
	    "混淆矩阵 · 阈值 %1 · 标签 %2\n"
	    "TP=%3  FN=%4  FP=%5  TN=%6\n"
	    "Accuracy=%7  Precision=%8  Recall=%9  F1=%10  IoU=%11")
	    .arg(thr,0,'f',2)
	    .arg( truthisdemo_ ? QStringLiteral("演示标签（不作精度结论）")
			       : QStringLiteral("真实标签") )
	    .arg(tp).arg(fn).arg(fp).arg(tn)
	    .arg(acc,0,'f',4).arg(prec,0,'f',4).arg(rec,0,'f',4)
	    .arg(f1,0,'f',4).arg(iou,0,'f',4) );
    viewtabs_->setCurrentIndex( TabEval );
    setEvalMode( 1 );
    setStatus( truthisdemo_ ? QStringLiteral("混淆矩阵已计算（演示标签）")
			    : QStringLiteral("混淆矩阵已计算") );
}


void uiGeoDevKitWorkbenchDlg::runTrainingCpp()
{
    // ---- 样本配对核对 ----------------------------------------------------
    QMap<QString,QString> labels;
    for ( const QString& f : unetlabels_ )
	labels.insert( QFileInfo(f).completeBaseName(), f );
    QVector<QPair<QString,QString> > pairs;
    for ( const QString& f : unetimages_ )
    {
	const QString key = QFileInfo(f).completeBaseName();
	if ( labels.contains(key) ) pairs << qMakePair(f,labels.value(key));
    }
    if ( pairs.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("请先在「01 训练数据」「02 训练标签」各选一个文件夹，"
			   "并保证至少有一对同名 PNG。") );
	return;
    }

    // ---- 基础权重（ONNX）；C++ 引擎直接读写 ONNX，不依赖 MATLAB / .mat --
    QString base = usermodel_;
    if ( base.isEmpty() || !base.endsWith(QStringLiteral(".onnx"),Qt::CaseInsensitive)
	 || !QFileInfo(base).isFile() )
    {
	FilePath sd( GetSoftwareDir(false) );
	base = QStringLiteral("%1/share/GeoDevKit/models/sihe_unet_real.onnx")
	     .arg( QString(sd.fullPath().buf()) );
    }
    if ( !QFileInfo(base).isFile() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("未找到基础 ONNX 权重 sihe_unet_real.onnx。"
			   "C++ 训练引擎需要一个可加载的 ONNX 作为网络结构与初始化。") );
	return;
    }

    // ---- 训练参数 --------------------------------------------------------
    int epochs=5, batch=1, validation=20; double lr=0.0001;
    QString initmode=QStringLiteral("finetune");
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    const QMap<QString,QString>& prm=nodes_[i].params;
	    epochs = prm.value(QStringLiteral("epochs"),QStringLiteral("5")).toInt();
	    batch  = prm.value(QStringLiteral("batch"),QStringLiteral("1")).toInt();
	    lr     = prm.value(QStringLiteral("lr"),QStringLiteral("0.0001")).toDouble();
	    validation = prm.value(QStringLiteral("validation"),QStringLiteral("20")).toInt();
	    const QString iv=prm.value(QStringLiteral("unetInitialization"),
				       QStringLiteral("finetune"));
	    initmode = (iv==QStringLiteral("scratch")
		     || iv==QStringLiteral("同结构从头训练")) ? QStringLiteral("scratch")
							   : QStringLiteral("finetune");
	    break;
	}
    validation=qBound(0,validation,50);
    const QByteArray ephenv=qgetenv("OD_GEODEVKIT_TRAIN_EPOCHS");
    if ( !ephenv.isEmpty() ) epochs=ephenv.toInt();
    const QByteArray batchenv=qgetenv("OD_GEODEVKIT_TRAIN_BATCH");
    if ( !batchenv.isEmpty() ) batch=batchenv.toInt();
    epochs=qBound(1,epochs,1000); batch=qBound(1,batch,64); lr=qBound(1e-6,lr,0.1);

    // ---- 输出 ONNX -------------------------------------------------------
    const bool autotrain = qgetenv("OD_GEODEVKIT_TRAIN_AUTO")=="1";
    const QByteArray outenv = qgetenv("OD_GEODEVKIT_TRAIN_OUT");
    QString outmodel;
    if ( autotrain && !outenv.isEmpty() )
	outmodel = QString::fromLocal8Bit( outenv.constData() );
    else
	outmodel = QFileDialog::getSaveFileName( this,
	    QStringLiteral("保存 C++ 训练权重"),
	    QDir(QFileInfo(unetimdir_).absolutePath()).filePath(
		QStringLiteral("sihe_unet_trained_cpp.onnx")),
	    QStringLiteral("ONNX 权重 (*.onnx)") );
    if ( outmodel.isEmpty() ) return;
    if ( !outmodel.endsWith(QStringLiteral(".onnx"),Qt::CaseInsensitive) )
	outmodel += QStringLiteral(".onnx");

    // ---- 读样本 PNG（QImage → 208×240 灰度）------------------------------
    std::vector<GeoDevTrain::Sample> samples;
    samples.reserve( pairs.size() );
    for ( const auto& pr : pairs )
    {
	// unetimages_/unetlabels_ 存的是目录内的文件名，需拼成绝对路径。
	const QString imgpath = QFileInfo(pr.first).isAbsolute()
	    ? pr.first : QDir(unetimdir_).filePath(pr.first);
	const QString labpath = QFileInfo(pr.second).isAbsolute()
	    ? pr.second : QDir(unetlabdir_).filePath(pr.second);
	QImage im( imgpath ), lb( labpath );
	if ( im.isNull() || lb.isNull() )
	{
	    logMsg( QStringLiteral("跳过无法读取的配对：%1 / %2").arg(imgpath).arg(labpath) );
	    continue;
	}
	im = im.convertToFormat( QImage::Format_Grayscale8 )
	       .scaled( 240,208, Qt::IgnoreAspectRatio, Qt::SmoothTransformation );
	lb = lb.convertToFormat( QImage::Format_Grayscale8 )
	       .scaled( 240,208, Qt::IgnoreAspectRatio, Qt::FastTransformation );
	GeoDevTrain::Sample s;
	s.img_.resize({1,1,208,240}); s.lab_.resize({1,1,208,240});
	for ( int y=0; y<208; y++ ) for ( int x=0; x<240; x++ )
	{
	    const int i=y*240+x;
	    s.img_.data_[i] = (float)qGray(im.pixel(x,y));
	    s.lab_.data_[i] = qGray(lb.pixel(x,y))>127 ? 1.f : 0.f;
	}
	samples.push_back( s );
    }
    if ( samples.empty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("所有配对 PNG 都无法读取，请检查图像格式。") );
	return;
    }

    // ---- 训练（同步，逐轮回调刷新 UI；可中止）-----------------------------
    training_ = true; traincppabort_ = false;
    setTrainBusyUI( true );
    if ( unetstatus_ )
	unetstatus_->setText( trainRunningText(
	    QStringLiteral("C++ 训练中… 0/%1 轮").arg(epochs) ) );
    logMsg( QStringLiteral("U-Net C++ 原生训练开始：%1 对，%2 轮，batch=%3，lr=%4，初始化=%5")
	.arg(samples.size()).arg(epochs).arg(batch)
	.arg(QString::number(lr,'g',6)).arg(initmode) );
    logMsg( QStringLiteral("基础权重：%1 → 输出：%2").arg(base).arg(outmodel) );

    GeoDevTrain::UNetTrainer trainer;
    bool ok = trainer.loadModel( QFile::encodeName(base).constData() );
    if ( ok )
    {
	trainer.setSamples( samples );
	GeoDevTrain::TrainParams p;
	p.epochs_=epochs; p.batch_=batch; p.lr_=(float)lr;
	p.validation_ = validation;
	p.finetune_ = initmode!=QStringLiteral("scratch");
	// 迭代数 = 轮次 × 每轮步数（每轮步数 = ceil(训练样本 / batch)）。
	const int ntraineff = samples.size() - (validation>0
	    ? qBound(0,(int)(samples.size()*validation/100.0),(int)samples.size()-1) : 0);
	const int stepsPerEpoch = std::max(1,(ntraineff + batch - 1)/batch);
    GeoDevTrain::Progress prog = [this,epochs,stepsPerEpoch](const GeoDevTrain::EpochInfo& e){
	    QCoreApplication::processEvents();
	    const int iter = e.epoch_ * stepsPerEpoch;
	    if ( unetstatus_ )
		unetstatus_->setText( trainRunningText(
		    QStringLiteral("训练轮次 %1/%2 · 迭代 %3 · 损失 %4")
			.arg(e.epoch_).arg(epochs).arg(iter).arg(e.loss_,0,'f',5) ) );
	    setStatus( QStringLiteral("C++ 训练 第 %1/%2 轮，迭代 %3，loss=%4，acc=%5，val=%6")
		.arg(e.epoch_).arg(epochs).arg(iter)
		.arg(e.loss_,0,'f',4).arg(e.acc_,0,'f',3).arg(e.valloss_,0,'f',4) );
	    return !traincppabort_;
	};
	ok = trainer.train( p, prog,
	    [this](const std::string& m){ logMsg( QString::fromStdString(m) ); } );
	if ( ok ) ok = trainer.saveModel( QFile::encodeName(outmodel).constData() );
    }
    training_ = false;
    setTrainBusyUI( false );
    if ( !ok )
    {
	const QString err = QString::fromStdString( trainer.errMsg() );
	if ( traincppabort_ )
	    logMsg( QStringLiteral("C++ 训练已按用户请求中止。") );
	else
	{
	    logMsg( QStringLiteral("C++ 训练失败：%1").arg(err) );
	    QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
		QStringLiteral("C++ 训练失败：%1").arg(err) );
	}
	if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("C++ 训练未成功。") );
	return;
    }

    // 训练产物设为当前模型，切回 C++ 后端，可直接预测。
    usermodel_ = outmodel;
    matlabmodel_.clear();
    if ( backendcombo_ ) backendcombo_->setCurrentIndex(0);
    setBackend( 0 );

    // 训练完成统计卡：训练样本 / 验证样本 / 最终训练损失 / 验证损失。
    const int nval = (validation>0
	? qBound(0,(int)(samples.size()*validation/100.0),(int)samples.size()-1) : 0);
    const int ntrain = (int)samples.size() - nval;
    float finalLoss=0.f, finalValLoss=0.f;
    const auto& hist = trainer.history();
    if ( !hist.empty() ) { finalLoss=hist.back().loss_; finalValLoss=hist.back().valloss_; }
    if ( traintotalval_ ) traintotalval_->setText( QString::number(ntrain) );
    if ( trainvalval_ )   trainvalval_->setText( QString::number(nval) );
    if ( trainlossval_ )  trainlossval_->setText( QString::number(finalLoss,'f',5) );
    if ( trainvallossval_ ) trainvallossval_->setText(
	nval>0 ? QString::number(finalValLoss,'f',5) : QStringLiteral("—") );
    trainstatstext_ = QStringLiteral("训练样本 %1 · 验证样本 %2 · 最终训练损失 %3 · 验证损失 %4")
	.arg(ntrain).arg(nval)
	.arg(finalLoss,0,'f',5).arg(nval>0?QString::number(finalValLoss,'f',5):QStringLiteral("—"));

    const QString msg = QStringLiteral(
	"C++ 训练完成：训练样本 %1，验证样本 %2，%3 轮。\n"
	"最终训练损失 %4，验证损失 %5。\n"
	"权重已保存为 %6，并设为当前模型（C++ 原生后端）。\n"
	"现在点「执行预测」即可用新权重推理。")
	.arg(ntrain).arg(nval).arg(epochs)
	.arg(finalLoss,0,'f',5)
	.arg(nval>0?QString::number(finalValLoss,'f',5):QStringLiteral("—"))
	.arg(outmodel);
    if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("训练轮次 %1/%1 · 训练完成").arg(epochs) );
    logMsg( msg );
    QMessageBox::information( this, QStringLiteral("U-Net 训练"), msg );
}


void uiGeoDevKitWorkbenchDlg::runTrainingPython()
{
    // ---- 样本配对核对（同名 PNG）-----------------------------------------
    QMap<QString,QString> labels;
    for ( const QString& f : unetlabels_ )
	labels.insert( QFileInfo(f).completeBaseName(), f );
    int npair = 0;
    for ( const QString& f : unetimages_ )
	if ( labels.contains(QFileInfo(f).completeBaseName()) ) npair++;
    if ( npair<1 || unetimdir_.isEmpty() || unetlabdir_.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("请先在「01 训练数据」「02 训练标签」选择两个文件夹，"
			   "并保证至少有一对同名 PNG。") );
	return;
    }

    // ---- Python 解释器 + 基础 ONNX 权重 ----------------------------------
    const QString pyexe = pythonExe();
    if ( pyexe.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("未找到装有 numpy+onnx 的 Python 解释器。请设置环境变量 "
			   "PYTHON_EXE 指向该 python.exe。") );
	return;
    }
    QString base = usermodel_;
    if ( base.isEmpty() || !base.endsWith(QStringLiteral(".onnx"),Qt::CaseInsensitive)
	 || !QFileInfo(base).isFile() )
    {
	FilePath sd( GetSoftwareDir(false) );
	base = QStringLiteral("%1/share/GeoDevKit/models/sihe_unet_real.onnx")
	     .arg( QString(sd.fullPath().buf()) );
    }
    if ( !QFileInfo(base).isFile() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("未找到基础 ONNX 权重 sihe_unet_real.onnx。") );
	return;
    }

    // ---- 训练参数 --------------------------------------------------------
    int epochs=5, batch=1, validation=20; double lr=0.0001;
    QString initmode=QStringLiteral("finetune");
    QString pairing=QStringLiteral("name");
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    const QMap<QString,QString>& prm=nodes_[i].params;
	    epochs = prm.value(QStringLiteral("epochs"),QStringLiteral("5")).toInt();
	    batch  = prm.value(QStringLiteral("batch"),QStringLiteral("1")).toInt();
	    lr     = prm.value(QStringLiteral("lr"),QStringLiteral("0.0001")).toDouble();
	    validation = prm.value(QStringLiteral("validation"),QStringLiteral("20")).toInt();
	    const QString iv=prm.value(QStringLiteral("unetInitialization"),
				       QStringLiteral("finetune"));
	    initmode = (iv==QStringLiteral("scratch")
		     || iv==QStringLiteral("同结构从头训练")) ? QStringLiteral("scratch")
							   : QStringLiteral("finetune");
	    const QString pv=prm.value(QStringLiteral("unetPairing"),QStringLiteral("name"));
	    pairing = pv==QStringLiteral("sorted") || pv==QStringLiteral("按文件名排序配对")
		? QStringLiteral("sorted")
		: pv==QStringLiteral("shared") || pv==QStringLiteral("共用单张标签")
		    ? QStringLiteral("shared") : QStringLiteral("name");
	    break;
	}
    const QByteArray ephenv=qgetenv("OD_GEODEVKIT_TRAIN_EPOCHS");
    if ( !ephenv.isEmpty() ) epochs=ephenv.toInt();
    const QByteArray batchenv=qgetenv("OD_GEODEVKIT_TRAIN_BATCH");
    if ( !batchenv.isEmpty() ) batch=batchenv.toInt();
    const QByteArray valenv=qgetenv("OD_GEODEVKIT_TRAIN_VALIDATION");
    if ( !valenv.isEmpty() ) validation=valenv.toInt();
    epochs=qBound(1,epochs,1000); batch=qBound(1,batch,64);
    lr=qBound(1e-6,lr,0.1); validation=qBound(0,validation,50);

    // ---- 输出 ONNX -------------------------------------------------------
    const bool autotrain = qgetenv("OD_GEODEVKIT_TRAIN_AUTO")=="1";
    const QByteArray outenv = qgetenv("OD_GEODEVKIT_TRAIN_OUT");
    QString outmodel;
    if ( autotrain && !outenv.isEmpty() )
	outmodel = QString::fromLocal8Bit( outenv.constData() );
    else
	outmodel = QFileDialog::getSaveFileName( this,
	    QStringLiteral("保存 Python 训练权重"),
	    QDir(QFileInfo(unetimdir_).absolutePath()).filePath(
		QStringLiteral("sihe_unet_trained_python.onnx")),
	    QStringLiteral("ONNX 权重 (*.onnx)") );
    if ( outmodel.isEmpty() ) return;
    if ( !outmodel.endsWith(QStringLiteral(".onnx"),Qt::CaseInsensitive) )
	outmodel += QStringLiteral(".onnx");
    const QString reportfile = QDir(QFileInfo(outmodel).absolutePath())
	.filePath( QFileInfo(outmodel).completeBaseName()+QStringLiteral("_report.json") );

    logMsg( QStringLiteral("U-Net Python 训练开始：%1 对，%2 轮，batch=%3，lr=%4，"
			   "验证=%5%，初始化=%6，配对=%7")
	.arg(npair).arg(epochs).arg(batch)
	.arg(QString::number(lr,'g',6)).arg(validation)
	.arg(initmode).arg(pairing) );
    logMsg( QStringLiteral("Python：%1 　→　基础权重：%2 　→　输出：%3")
	.arg(pyexe).arg(base).arg(outmodel) );

    training_ = true; trainabort_ = false;
    setTrainBusyUI( true );
    if ( unetstatus_ )
	unetstatus_->setText( trainRunningText(
	    QStringLiteral("Python 训练中… 0/%1 轮").arg(epochs) ) );
    setStatus( QStringLiteral("U-Net Python 训练中…") );
    QApplication::setOverrideCursor( Qt::WaitCursor );

    GeoDevPythonBridge pb;
    pb.setExecutable( pyexe.toLocal8Bit().constData() );
    pb.setScriptDir( pythonScriptDir().toLocal8Bit().constData() );
    BufferString err;
    const bool ok = pb.trainUnet(
	unetimdir_.toLocal8Bit().constData(),
	unetlabdir_.toLocal8Bit().constData(),
	base.toLocal8Bit().constData(),
	outmodel.toLocal8Bit().constData(),
	epochs, batch, lr, validation,
	initmode.toLatin1().constData(), pairing.toLatin1().constData(),
	reportfile.toLocal8Bit().constData(), err,
	[this](const char* ln){
	    const QString s = QString::fromUtf8(ln);
	    if ( s.startsWith(QStringLiteral("[gdk-train]"))
	      || s.contains(QStringLiteral("轮")) || s.contains(QStringLiteral("epoch"))
	      || s.contains(QStringLiteral("Epoch"))
	      || s.contains(QStringLiteral("准确度")) || s.contains(QStringLiteral("acc"))
	      || s.contains(QStringLiteral("损失")) || s.contains(QStringLiteral("loss")) )
		logMsg( s );
	},
	[this](){ return trainabort_; } );

    QApplication::restoreOverrideCursor();
    training_ = false;
    setTrainBusyUI( false );

    if ( !ok )
    {
	const bool aborted = QString::fromUtf8(QByteArray(err.buf()))
			     .contains(QStringLiteral("中止"));
	logMsg( QStringLiteral("U-Net Python 训练%1：%2")
	    .arg(aborted?QStringLiteral("已停止"):QStringLiteral("失败"))
	    .arg(QString::fromUtf8(QByteArray(err.buf()))) );
	if ( unetstatus_ )
	    unetstatus_->setText( aborted ? QStringLiteral("训练已停止。")
					  : QStringLiteral("训练失败，详见计算日志。") );
	setStatus( aborted ? QStringLiteral("训练已停止") : QStringLiteral("训练失败") );
	return;
    }

    // 读 JSON 报告，填充统计卡。
    double trainacc=0., valacc=0., trainloss=0., valloss=0.;
    int npairsdone=0, ntrain=0, nval=0;
    bool reportok=false;
    QFile rf( reportfile );
    if ( rf.open(QIODevice::ReadOnly) )
    {
	const QJsonObject jo = QJsonDocument::fromJson(rf.readAll()).object();
	reportok = jo.value(QStringLiteral("ok")).toBool(false);
	npairsdone = jo.value(QStringLiteral("pairs")).toInt(0);
	ntrain = jo.value(QStringLiteral("ntrain")).toInt(0);
	nval = jo.value(QStringLiteral("nval")).toInt(0);
	trainacc = jo.value(QStringLiteral("finalTrainAcc")).toDouble(0.);
	valacc = jo.value(QStringLiteral("finalValAcc")).toDouble(0.);
	trainloss = jo.value(QStringLiteral("finalTrainLoss")).toDouble(0.);
	valloss = jo.value(QStringLiteral("finalValLoss")).toDouble(0.);
	rf.close();
    }

    if ( reportok && QFileInfo(outmodel).isFile() )
    {
	// Python 训练产出标准 ONNX → 切回 C++ 原生后端，可直接预测。
	usermodel_ = outmodel;
	matlabmodel_.clear();
	if ( backendcombo_ ) backendcombo_->setCurrentIndex(0);
	setBackend( 0 );
	if ( ntrain<=0 )
	    ntrain = qMax(0,npairsdone -
		(npairsdone*validation/100>0?npairsdone*validation/100:(npairsdone>1?1:0)));
	if ( traintotalval_ ) traintotalval_->setText( QString::number(ntrain) );
	if ( trainvalval_ )   trainvalval_->setText( QString::number(nval) );
	if ( trainlossval_ )  trainlossval_->setText( QString::number(trainloss,'f',5) );
	if ( trainvallossval_ ) trainvallossval_->setText(
	    nval>0 ? QString::number(valloss,'f',5) : QStringLiteral("—") );
	trainstatstext_ = QStringLiteral("训练样本 %1 · 验证样本 %2 · 最终训练损失 %3 · 验证损失 %4")
	    .arg(ntrain).arg(nval)
	    .arg(trainloss,0,'f',5).arg(nval>0?QString::number(valloss,'f',5):QStringLiteral("—"));

	const QString msg = QStringLiteral(
	    "Python 训练完成：训练样本 %1，验证样本 %2，%3 轮。\n"
	    "最终训练损失 %4，验证损失 %5。\n"
	    "权重已保存为 %6，并设为当前模型（C++ ONNX 后端，可直接点执行预测）。")
	    .arg(ntrain).arg(nval).arg(epochs)
	    .arg(trainloss,0,'f',5)
	    .arg(nval>0?QString::number(valloss,'f',5):QStringLiteral("—"))
	    .arg(QFileInfo(outmodel).fileName());
	if ( unetstatus_ )
	    unetstatus_->setText( QStringLiteral("Python 训练完成：%1 对 · 损失 %2").arg(npairsdone).arg(trainloss,0,'f',5) );
	logMsg( msg );
	setStatus( QStringLiteral("U-Net Python 训练完成") );
	QMessageBox::information( this, QStringLiteral("U-Net 训练"), msg );
    }
    else
    {
	logMsg( QStringLiteral("Python 训练完成但报告/权重校验失败：报告=%1 权重=%2")
	    .arg(reportok?QStringLiteral("OK"):QStringLiteral("无效"))
	    .arg(QFileInfo(outmodel).isFile()?QStringLiteral("OK"):QStringLiteral("缺失")) );
	if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("训练产物校验失败，详见日志。") );
	setStatus( QStringLiteral("训练产物校验失败") );
    }
}


void uiGeoDevKitWorkbenchDlg::runTraining( bool start )
{
    if ( !start )
    {
	if ( !training_ )
	{
	    logMsg( QStringLiteral("当前没有运行中的训练任务。") );
	    if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("当前没有运行中的训练任务。") );
	    return;
	}
	trainabort_ = true;     // MATLAB exec() 轮询该标志并 kill 进程
	traincppabort_ = true;  // C++ 训练 progress 回调轮询该标志
	logMsg( QStringLiteral("已请求停止训练…") );
	if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("正在停止训练…") );
	return;
    }

    if ( training_ )
    {
	QMessageBox::information( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("已有训练任务在运行，请先点「停止训练」或等待完成。") );
	return;
    }

    // 训练引擎选择：0 = C++ 原生，1 = MATLAB trainNetwork，2 = Python NumPy/ONNX。
    const int traineng = trainenginecombo_ ? trainenginecombo_->currentIndex() : 0;
    if ( traineng==0 )
    {
	runTrainingCpp();
	return;
    }
    if ( traineng==2 )
    {
	runTrainingPython();
	return;
    }

    // 样本配对核对（与参考软件一致：同名 PNG 才配成一对）。
    QMap<QString,QString> labels;
    for ( const QString& f : unetlabels_ )
	labels.insert( QFileInfo(f).completeBaseName(), f );
    int npair = 0;
    for ( const QString& f : unetimages_ )
	if ( labels.contains(QFileInfo(f).completeBaseName()) ) npair++;
    if ( npair<1 || unetimdir_.isEmpty() || unetlabdir_.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("请先在「01 训练数据」「02 训练标签」选择两个文件夹，"
			   "并保证至少有一对同名 PNG（如 s1.png / s1.png）。") );
	return;
    }

    const QString exe = matlabExe();
    const QString base = matlabModel();
    if ( exe.isEmpty() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("未找到 matlab.exe。请在「计算环境」指定 MATLAB 路径，"
			   "或设置环境变量 MATLAB_EXE。") );
	return;
    }
    if ( base.isEmpty() || !QFileInfo(base).isFile() )
    {
	QMessageBox::warning( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("未找到基础权重 sihe_unet_real.mat（Net-portable.mat）。"
			   "训练需要它作为网络结构与初始化。") );
	return;
    }

    // 读取训练参数（来自流程中 U-Net 节点）。
    int epochs=10, batch=1, validation=20;
    double lr=0.0001;
    QString initmode=QStringLiteral("finetune");
    QString pairing=QStringLiteral("name");
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("unet") )
	{
	    const QMap<QString,QString>& prm = nodes_[i].params;
	    epochs = prm.value(QStringLiteral("epochs"),QStringLiteral("10")).toInt();
	    batch = prm.value(QStringLiteral("batch"),QStringLiteral("1")).toInt();
	    lr = prm.value(QStringLiteral("lr"),QStringLiteral("0.0001")).toDouble();
	    validation = prm.value(QStringLiteral("validation"),QStringLiteral("20")).toInt();
	    const QString iv = prm.value(QStringLiteral("unetInitialization"),
					 QStringLiteral("finetune"));
	    initmode = ( iv==QStringLiteral("scratch")
		      || iv==QStringLiteral("同结构从头训练") )
		? QStringLiteral("scratch") : QStringLiteral("finetune");
	    const QString pv = prm.value(QStringLiteral("unetPairing"),QStringLiteral("name"));
	    pairing = pv==QStringLiteral("sorted") || pv==QStringLiteral("按文件名排序配对")
		? QStringLiteral("sorted")
		: pv==QStringLiteral("shared") || pv==QStringLiteral("共用单张标签")
		    ? QStringLiteral("shared") : QStringLiteral("name");
	    break;
	}
    // 自动验收可用环境变量覆盖训练超参，便于用小样本快速跑通链路。
    const QByteArray ephenv = qgetenv("OD_GEODEVKIT_TRAIN_EPOCHS");
    if ( !ephenv.isEmpty() ) epochs = ephenv.toInt();
    const QByteArray batchenv = qgetenv("OD_GEODEVKIT_TRAIN_BATCH");
    if ( !batchenv.isEmpty() ) batch = batchenv.toInt();
    const QByteArray valenv = qgetenv("OD_GEODEVKIT_TRAIN_VALIDATION");
    if ( !valenv.isEmpty() ) validation = valenv.toInt();
    epochs = qBound( 1, epochs, 1000 );
    batch = qBound( 1, batch, 64 );
    lr = qBound( 1e-6, lr, 0.1 );
    validation = qBound( 0, validation, 50 );

    // 输出权重：让用户选择保存位置，默认放在数据与标签的同级目录。
    // 自动验收：OD_GEODEVKIT_TRAIN_AUTO=1 时从环境变量读输出路径，免对话框。
    const bool autotrain = qgetenv("OD_GEODEVKIT_TRAIN_AUTO")=="1";
    const QByteArray outenv = qgetenv("OD_GEODEVKIT_TRAIN_OUT");
    const QString defdir = QFileInfo(unetimdir_).absolutePath();
    QString outmodel;
    if ( autotrain && !outenv.isEmpty() )
	outmodel = QString::fromLocal8Bit( outenv.constData() );
    else
	outmodel = QFileDialog::getSaveFileName( this,
	    QStringLiteral("保存训练权重"),
	    QDir(defdir).filePath( QStringLiteral("sihe_unet_trained.mat") ),
	    QStringLiteral("MATLAB 权重 (*.mat)") );
    if ( outmodel.isEmpty() ) return;
    const QString reportfile = QDir(QFileInfo(outmodel).absolutePath())
	.filePath( QFileInfo(outmodel).completeBaseName()+QStringLiteral("_report.json") );

    logMsg( QStringLiteral("U-Net 训练开始：%1 对，%2 轮，batch=%3，lr=%4，验证=%5%，"
			   "初始化=%6，配对=%7")
	    .arg(npair).arg(epochs).arg(batch)
	    .arg(QString::number(lr,'g',6)).arg(validation)
	    .arg(initmode).arg(pairing) );
    logMsg( QStringLiteral("基础权重：%1 → 输出：%2").arg(base).arg(outmodel) );

    training_ = true;
    trainabort_ = false;
    setTrainBusyUI( true );
    if ( unetstatus_ )
	unetstatus_->setText( trainRunningText(
	    QStringLiteral("训练中… 0/%1 轮（日志中查看逐轮进度）").arg(epochs) ) );
    setStatus( QStringLiteral("U-Net 训练中…") );
    QApplication::setOverrideCursor( Qt::WaitCursor );

    GeoDevMatlabBridge mb;
    mb.setExecutable( exe.toLocal8Bit().constData() );
    mb.setScriptDir( matlabScriptDir().toLocal8Bit().constData() );
    BufferString err;
    const bool ok = mb.trainUnet(
	unetimdir_.toLocal8Bit().constData(),
	unetlabdir_.toLocal8Bit().constData(),
	base.toLocal8Bit().constData(),
	outmodel.toLocal8Bit().constData(),
	epochs, batch, lr, validation,
	initmode.toLatin1().constData(), pairing.toLatin1().constData(),
	reportfile.toLocal8Bit().constData(), err,
	[this](const char* ln){
	    const QString s = QString::fromUtf8(ln);
	    if ( s.startsWith(QStringLiteral("[gdk-train]"))
	      || s.contains(QStringLiteral("轮")) || s.contains(QStringLiteral("Epoch"))
	      || s.contains(QStringLiteral("准确度")) || s.contains(QStringLiteral("Accuracy"))
	      || s.contains(QStringLiteral("损失")) || s.contains(QStringLiteral("Loss")) )
		logMsg( s );
	},
	[this](){ return trainabort_; } );

    QApplication::restoreOverrideCursor();
    training_ = false;
    setTrainBusyUI( false );

    if ( !ok )
    {
	const bool aborted = QString::fromUtf8(QByteArray(err.buf()))
			     .contains(QStringLiteral("中止"));
	logMsg( QStringLiteral("U-Net 训练%1：%2")
	    .arg(aborted?QStringLiteral("已停止"):QStringLiteral("失败"))
	    .arg(QString::fromUtf8(QByteArray(err.buf()))) );
	if ( unetstatus_ )
	    unetstatus_->setText( aborted ? QStringLiteral("训练已停止。")
					  : QStringLiteral("训练失败，详见计算日志。") );
	setStatus( aborted ? QStringLiteral("训练已停止")
			   : QStringLiteral("训练失败") );
	return;
    }

    // 读 JSON 报告，显示最终指标，并把训练权重设为当前 MATLAB 权重。
    double trainacc=0., valacc=0., trainloss=0., valloss=0.;
    int npairsdone=0;
    bool reportok=false;
    QFile rf( reportfile );
    if ( rf.open(QIODevice::ReadOnly) )
    {
	const QJsonObject jo = QJsonDocument::fromJson(rf.readAll()).object();
	reportok = jo.value(QStringLiteral("ok")).toBool(false);
	npairsdone = jo.value(QStringLiteral("pairs")).toInt(0);
	trainacc = jo.value(QStringLiteral("finalTrainAcc")).toDouble(0.);
	valacc = jo.value(QStringLiteral("finalValAcc")).toDouble(0.);
	trainloss = jo.value(QStringLiteral("finalTrainLoss")).toDouble(0.);
	valloss = jo.value(QStringLiteral("finalValLoss")).toDouble(0.);
	rf.close();
    }

    if ( reportok && QFileInfo(outmodel).isFile() )
    {
	usermodel_ = outmodel;
	matlabmodel_ = outmodel;
	saveBackend();
	if ( backendcombo_ ) backendcombo_->setCurrentIndex( 1 );
	setBackend( 1 );   // 训练权重是 MATLAB .mat，切到 MATLAB 后端推理
	// 训练完成统计卡（MATLAB 路径）：从 JSON 报告取最终损失。
	{
	    const int nv = qMax(0,npairsdone);
	    if ( traintotalval_ ) traintotalval_->setText( QString::number(nv) );
	    if ( trainvalval_ )   trainvalval_->setText( qgetenv("OD_GEODEVKIT_TRAIN_VALIDATION").isEmpty()
		? QStringLiteral("—") : QString::fromLocal8Bit(qgetenv("OD_GEODEVKIT_TRAIN_VALIDATION").constData()) );
	    if ( trainlossval_ )  trainlossval_->setText( QString::number(trainloss,'f',5) );
	    if ( trainvallossval_ ) trainvallossval_->setText(
		valloss>0. ? QString::number(valloss,'f',5) : QStringLiteral("—") );
	    trainstatstext_ = QStringLiteral("训练样本 %1 · 训练损失 %2 · 验证损失 %3")
		.arg(nv).arg(trainloss,0,'f',5).arg(valloss,0,'f',4);
	}
	if ( unetstatus_ )
	    unetstatus_->setText( QStringLiteral("训练完成：%1 对，训练准确度 %2%"
				 "%3，权重 %4（已切换 MATLAB 后端，可直接点执行预测）")
		.arg(npairsdone).arg(trainacc,0,'f',2)
		.arg(valacc>0. ? QStringLiteral(" / 验证准确度 %1%").arg(valacc,0,'f',2)
			       : QString())
		.arg(QFileInfo(outmodel).fileName()) );
	logMsg( QStringLiteral("训练完成：%1 对，训练损失=%2 准确度=%3%，"
			       "验证损失=%4 准确度=%5%；权重已设为当前模型：%6")
	    .arg(npairsdone).arg(trainloss,0,'f',4).arg(trainacc,0,'f',2)
	    .arg(valloss,0,'f',4).arg(valacc,0,'f',2).arg(outmodel) );
	setStatus( QStringLiteral("U-Net 训练完成") );
	QMessageBox::information( this, QStringLiteral("U-Net 训练"),
	    QStringLiteral("训练完成：%1 对样本，训练准确度 %2%。\n"
			   "权重已保存为 %3，并设为当前模型（MATLAB 后端）。\n"
			   "现在点「执行预测」即可用新权重推理。")
	    .arg(npairsdone).arg(trainacc,0,'f',2)
	    .arg(QFileInfo(outmodel).fileName()) );
    }
    else
    {
	logMsg( QStringLiteral("训练完成但报告/权重校验失败：报告=%1 权重=%2")
	    .arg(reportok?QStringLiteral("OK"):QStringLiteral("无效"))
	    .arg(QFileInfo(outmodel).isFile()?QStringLiteral("OK"):QStringLiteral("缺失")) );
	if ( unetstatus_ ) unetstatus_->setText( QStringLiteral("训练产物校验失败，详见日志。") );
	setStatus( QStringLiteral("训练产物校验失败") );
    }
}


void uiGeoDevKitWorkbenchDlg::importProbability()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入概率矩阵"), QString(), QStringLiteral("CSV/TXT (*.csv *.txt *.asc)") );
    if ( fn.isEmpty() ) return;
    QFile f( fn );
    if ( !f.open(QIODevice::ReadOnly|QIODevice::Text) ) return;
    const QStringList lines = QString::fromUtf8(f.readAll()).split('\n',Qt::SkipEmptyParts);
    prob_.clear();
    for ( const QString& ln : lines )
    {
	if ( ln.trimmed().startsWith('#') ) continue;
	const QStringList xs = ln.split( QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts );
	for ( const QString& x : xs )
	{
	    bool ok=false;
	    const double v = x.toDouble(&ok);
	    if ( ok ) prob_.push_back((float)v);
	}
    }
    if ( prob_.empty() ) { QMessageBox::warning(this,QStringLiteral("导入概率"),QStringLiteral("文件没有可解析的数值。")); return; }
    hasprob_=true;
    gridw_ = std::min(gridw_, (int)prob_.size());
    gridh_ = std::max(1,(int)prob_.size()/gridw_);
    gridw_ = std::max(1,(int)prob_.size()/gridh_);
    probw_ = gridw_; probh_ = gridh_;
    datasource_=QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
    viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
    refreshPredPage();
    logMsg( QStringLiteral("已导入概率矩阵：%1 个值").arg(prob_.size()) );
}


void uiGeoDevKitWorkbenchDlg::importTruth()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入真实标签"), QString(),
	QStringLiteral("CSV/TXT/PNG (*.csv *.txt *.asc *.png *.jpg)") );
    if ( fn.isEmpty() ) return;
    if ( fn.endsWith(QStringLiteral(".png"),Qt::CaseInsensitive)
      || fn.endsWith(QStringLiteral(".jpg"),Qt::CaseInsensitive) )
    {
	const QImage im( fn );
	truth_.assign( (size_t)im.width()*im.height(), 0.f );
	for ( int y=0; y<im.height(); y++ )
	    for ( int x=0; x<im.width(); x++ )
		truth_[(size_t)y*im.width()+x] = qGray(im.pixel(x,y))/255.f;
    }
    else
    {
	QFile f(fn);
	if ( !f.open(QIODevice::ReadOnly|QIODevice::Text) ) return;
	truth_.clear();
	for ( const QString& ln : QString::fromUtf8(f.readAll()).split('\n',Qt::SkipEmptyParts) )
	{
	    if ( ln.trimmed().startsWith('#') ) continue;
	    for ( const QString& x : ln.split(QRegularExpression(QStringLiteral("[\\s,]+")),Qt::SkipEmptyParts) )
	    {
		bool ok=false; const double v=x.toDouble(&ok);
		if ( ok ) truth_.push_back((float)v);
	    }
	}
    }
    hastruth_ = !truth_.empty();
    truthisdemo_ = false;
    logMsg( QStringLiteral("已导入真实标签：%1 个值").arg(truth_.size()) );
}


void uiGeoDevKitWorkbenchDlg::importAttributeImage()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("导入属性 PNG"), QString(), QStringLiteral("PNG (*.png *.jpg *.bmp)") );
    if ( fn.isEmpty() ) return;
    const QImage im( fn );
    if ( im.isNull() ) return;
    attr_.assign( (size_t)im.width()*im.height(), 0.f );
    for ( int y=0; y<im.height(); y++ )
	for ( int x=0; x<im.width(); x++ )
	    attr_[(size_t)y*im.width()+x] = qGray(im.pixel(x,y))/255.f;
    attrimgw_=im.width(); attrimgh_=im.height();
    attrfromfile_ = true;
    datasource_=QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex(2);
    viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
    refreshUnetPairs();
    logMsg( QStringLiteral("已导入属性图：%1×%2")
	    .arg(attrimgw_).arg(attrimgh_) );
}


void uiGeoDevKitWorkbenchDlg::clearTruth()
{
    truth_.clear(); hastruth_=false; truthisdemo_=false;
    logMsg( QStringLiteral("真实标签已清除。") );
}


void uiGeoDevKitWorkbenchDlg::loadEvaluationDemo()
{
    probw_ = gridw_; probh_ = gridh_;
    const int n = gridw_*gridh_;
    prob_.assign( n, 0.f ); truth_.assign( n, 0.f );
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    const float v = float(0.5+0.45*std::sin(x*0.09)*std::cos(y*0.06));
	    prob_[(size_t)y*gridw_+x] = v;
	    truth_[(size_t)y*gridw_+x] = v>=0.5f ? 1.f : 0.f;
	}
    hasprob_=true; hastruth_=true; truthisdemo_=true;
    datasource_=QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
    viewtabs_->setCurrentIndex( TabEval ); refreshEvaluationPage();
    logMsg( QStringLiteral("评价演示数据已载入：概率与真实标签 208×240（演示口径）。") );
}


void uiGeoDevKitWorkbenchDlg::makeDemoTruth()
{
    // 与 loadEvaluationDemo 相同的确定性标签场，但只补标签、不改概率图，
    // 这样「运行完整流程」到混淆矩阵这一步不会被缺标签弹窗打断。
    const size_t n = prob_.size();
    if ( !n ) return;
    truth_.assign( n, 0.f );
    const int w = std::max( 1, probw_>0 ? probw_ : gridw_ );
    for ( size_t k=0; k<n; k++ )
    {
	const int x = (int)(k % (size_t)w);
	const int y = (int)(k / (size_t)w);
	const float v = float(0.5+0.45*std::sin(x*0.09)*std::cos(y*0.06));
	truth_[k] = v>=0.5f ? 1.f : 0.f;
    }
    hastruth_ = true;
    truthisdemo_ = true;
    logMsg( QStringLiteral(
	"注意：当前未导入真实标签，混淆矩阵自动使用【演示标签】（%1 点）。"
	"该 F1/IoU 仅用于界面演示，不能作为模型精度结论；"
	"请点「导入真实标签」载入甲方标签 PNG/CSV 后重新计算。").arg((int)n) );
}


void uiGeoDevKitWorkbenchDlg::openFlow()
{
    const QString fn = QFileDialog::getOpenFileName( this,
	QStringLiteral("打开流程配置"), QString(), QStringLiteral("JSON (*.json)") );
    if ( fn.isEmpty() ) return;
    QFile f(fn);
    if ( !f.open(QIODevice::ReadOnly) ) return;
    const QJsonDocument doc = QJsonDocument::fromJson( f.readAll() );
    if ( !doc.isArray() ) return;
    nodes_.clear();
    const QJsonArray arr = doc.array();
    for ( int i=0; i<arr.size(); i++ )
    {
	const QJsonObject o = arr[i].toObject();
	WBNode n; n.type = o.value(QStringLiteral("type")).toString();
	const QJsonObject p = o.value(QStringLiteral("params")).toObject();
	for ( int k=0; k<p.size(); k++ )
	{
	    const QString key = p.keys()[k];
	    n.params.insert( key, p.value(key).toVariant().toString() );
	}
	if ( !n.type.isEmpty() ) nodes_ += n;
    }
    selnode_ = nodes_.isEmpty() ? -1 : 0;
    clearNodeRunStatuses();
    refreshFlowList(); renderInspector();
    logMsg( QStringLiteral("已打开流程：%1 个节点").arg(nodes_.size()) );
}
