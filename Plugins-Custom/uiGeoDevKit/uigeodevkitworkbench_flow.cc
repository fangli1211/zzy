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

#include "filepath.h"
#include "oddirs.h"
#include "seisread.h"
#include "seistrc.h"
#include "seistrctr.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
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
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <vector>


static QString nodeName( const QString& type )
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


static QString nodeSummary( const WBNode& n )
{
    if ( n.type==QStringLiteral("wavelet") )
	return QStringLiteral("%1 · 分解 %2 层 · %3").arg(
	    n.params.value(QStringLiteral("basis"),QStringLiteral("db4")),
	    n.params.value(QStringLiteral("level"),QStringLiteral("5")),
	    n.params.value(QStringLiteral("mode"),QStringLiteral("single")) );
    if ( n.type==QStringLiteral("attributes") )
	return QStringLiteral("%1 · %2").arg(
	    n.params.value(QStringLiteral("attribute"),QStringLiteral("振幅")),
	    n.params.value(QStringLiteral("source"),QStringLiteral("小波重构体")) );
    if ( n.type==QStringLiteral("unet") )
	return QStringLiteral("阈值 %1").arg(
	    n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")) );
    if ( n.type==QStringLiteral("confusion") )
	return QStringLiteral("阈值 %1").arg(
	    n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")) );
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
}


void uiGeoDevKitWorkbenchDlg::addNode( const QString& type )
{
    WBNode n; n.type = type;
    if ( type==QStringLiteral("wavelet") )
    {
	n.params.insert( QStringLiteral("basis"), QStringLiteral("db4") );
	n.params.insert( QStringLiteral("level"), QStringLiteral("5") );
	n.params.insert( QStringLiteral("mode"), QStringLiteral("single") );
	n.params.insert( QStringLiteral("band"), QStringLiteral("D3") );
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
	n.params.insert( QStringLiteral("model"), QStringLiteral("内置寺河 U-Net (ONNX 占位)") );
	n.params.insert( QStringLiteral("threshold"), QStringLiteral("0.5") );
    }
    else if ( type==QStringLiteral("posterior") )
	n.params.insert( QStringLiteral("source"), QStringLiteral("U-Net 模型") );
    else if ( type==QStringLiteral("confusion") )
	n.params.insert( QStringLiteral("threshold"), QStringLiteral("0.5") );
    else if ( type==QStringLiteral("horizon") )
	n.params.insert( QStringLiteral("mode"), QStringLiteral("固定时间切片") );
    else if ( type==QStringLiteral("source") )
	n.params.insert( QStringLiteral("source"), QStringLiteral("当前三维体") );

    nodes_ += n;
    selnode_ = nodes_.size()-1;
    refreshFlowList(); renderInspector();
    logMsg( QStringLiteral("已添加子模块：%1").arg(nodeName(type)) );
}


void uiGeoDevKitWorkbenchDlg::removeNode()
{
    if ( selnode_<0 || selnode_>=nodes_.size() ) return;
    nodes_.remove( selnode_ );
    selnode_ = nodes_.size()-1;
    refreshFlowList(); renderInspector();
}


void uiGeoDevKitWorkbenchDlg::moveNode( int )
{
    // 预留：节点顺序目前由添加顺序决定，界面保留上移/下移入口。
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

    auto bindCombo = [this,l]( QComboBox* c,const QString& key ){
	l->addWidget( c );
	QObject::connect( c, QOverload<int>::of(&QComboBox::currentIndexChanged),
	    this, [this,c,key](int){
	    if ( selnode_>=0 && selnode_<nodes_.size() )
	    {
		nodes_[selnode_].params[key] = c->currentText();
		refreshFlowList();
	    }
	} );
    };
    auto bindSpin = [this,l]( QSpinBox* s,const QString& key ){
	l->addWidget( s );
	QObject::connect( s, QOverload<int>::of(&QSpinBox::valueChanged),
	    this, [this,s,key](int){
	    if ( selnode_>=0 && selnode_<nodes_.size() )
		nodes_[selnode_].params[key] = QString::number(s->value());
	} );
    };
    auto bindDouble = [this,l]( QDoubleSpinBox* s,const QString& key ){
	l->addWidget( s );
	QObject::connect( s, QOverload<double>::of(&QDoubleSpinBox::valueChanged),
	    this, [this,s,key](double){
	    if ( selnode_>=0 && selnode_<nodes_.size() )
		nodes_[selnode_].params[key] = QString::number(s->value(),'f',3);
	} );
    };

    if ( n.type==QStringLiteral("wavelet") )
    {
	QComboBox* b = new QComboBox;
	b->addItems( { QStringLiteral("db2"),QStringLiteral("db4"),
		       QStringLiteral("sym4"),QStringLiteral("coif1") } );
	b->setCurrentText( n.params.value(QStringLiteral("basis"),QStringLiteral("db4")) );
	l->addWidget( new QLabel(QStringLiteral("小波基")) ); bindCombo(b,QStringLiteral("basis"));

	QSpinBox* lev = new QSpinBox; lev->setRange(1,8);
	lev->setValue( n.params.value(QStringLiteral("level"),QStringLiteral("5")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("分解层数")) ); bindSpin(lev,QStringLiteral("level"));

	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("single"),QStringLiteral("selected"),QStringLiteral("all") } );
	m->setCurrentText( n.params.value(QStringLiteral("mode"),QStringLiteral("single")) );
	l->addWidget( new QLabel(QStringLiteral("重构方式：single / selected / all")) );
	bindCombo(m,QStringLiteral("mode"));

	QLineEdit* band = new QLineEdit(
	    n.params.value(QStringLiteral("band"),QStringLiteral("D3")) );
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
	l->addWidget( new QLabel(QStringLiteral(
	    "输出：MODWT 选层重构，采样位置与尺寸保持不变。")) );
    }
    else if ( n.type==QStringLiteral("attributes") )
    {
	QComboBox* s = new QComboBox;
	s->addItems( { QStringLiteral("小波重构体"),QStringLiteral("原始地震体") } );
	s->setCurrentText( n.params.value(QStringLiteral("source"),QStringLiteral("小波重构体")) );
	l->addWidget( new QLabel(QStringLiteral("输入数据体")) ); bindCombo(s,QStringLiteral("source"));
	QComboBox* a = new QComboBox;
	a->addItems( { QStringLiteral("振幅"),QStringLiteral("绝对振幅"),QStringLiteral("能量") } );
	a->setCurrentText( n.params.value(QStringLiteral("attribute"),QStringLiteral("振幅")) );
	l->addWidget( new QLabel(QStringLiteral("沿层属性")) ); bindCombo(a,QStringLiteral("attribute"));
	QSpinBox* hw = new QSpinBox; hw->setRange(0,64);
	hw->setValue( n.params.value(QStringLiteral("halfwindow"),QStringLiteral("3")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("时窗半宽 / 采样点")) );
	bindSpin(hw,QStringLiteral("halfwindow"));
    }
    else if ( n.type==QStringLiteral("unet") )
    {
	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("内置寺河 U-Net (ONNX 占位)"),
		       QStringLiteral("自训练 / 导入模型") } );
	m->setCurrentText( n.params.value(QStringLiteral("model")) );
	l->addWidget( new QLabel(QStringLiteral("模型来源")) ); bindCombo(m,QStringLiteral("model"));
	QDoubleSpinBox* thr = new QDoubleSpinBox; thr->setRange(0.,1.); thr->setSingleStep(0.01);
	thr->setValue( n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("判为断层的阈值")) );
	bindDouble(thr,QStringLiteral("threshold"));

	QPushButton* train = new QPushButton( QStringLiteral("开始训练") );
	QPushButton* stop = new QPushButton( QStringLiteral("停止训练") );
	QPushButton* pred = new QPushButton( QStringLiteral("执行预测") );
	QPushButton* look = new QPushButton( QStringLiteral("查看预测结果") );
	l->addWidget( train ); l->addWidget( stop ); l->addWidget( pred );
	l->addWidget( look );
	QObject::connect( train, &QPushButton::clicked, this, [this](){ runTraining(true); } );
	QObject::connect( stop, &QPushButton::clicked, this, [this](){ runTraining(false); } );
	QObject::connect( pred, &QPushButton::clicked, this, [this](){ runUnet(); } );
	QObject::connect( look, &QPushButton::clicked, this, [this](){
	    datasource_ = QStringLiteral("result");
	    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
	    viewtabs_->setCurrentIndex(3); renderGrid();
	} );

	QSpinBox* ep = new QSpinBox; ep->setRange(1,1000);
	ep->setValue( n.params.value(QStringLiteral("epochs"),QStringLiteral("30")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("训练参数：Epochs")) );
	bindSpin(ep,QStringLiteral("epochs"));
	QSpinBox* bs = new QSpinBox; bs->setRange(1,256);
	bs->setValue( n.params.value(QStringLiteral("batch"),QStringLiteral("8")).toInt() );
	l->addWidget( new QLabel(QStringLiteral("Batch size")) ); bindSpin(bs,QStringLiteral("batch"));
	QDoubleSpinBox* lr = new QDoubleSpinBox; lr->setDecimals(5);
	lr->setRange(0.00001,0.1); lr->setValue(
	    n.params.value(QStringLiteral("lr"),QStringLiteral("0.001")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("Learning rate")) );
	bindDouble(lr,QStringLiteral("lr"));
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
	QPushButton* imp2 = new QPushButton( QStringLiteral("导入概率 CSV") );
	l->addWidget( run ); l->addWidget( imp ); l->addWidget( imp2 );
	QObject::connect( run, &QPushButton::clicked, this, [this](){ runPosterior(); } );
	QObject::connect( imp, &QPushButton::clicked, this, [this](){ importAttributeImage(); } );
	QObject::connect( imp2, &QPushButton::clicked, this, [this](){ importProbability(); } );
    }
    else if ( n.type==QStringLiteral("confusion") )
    {
	QDoubleSpinBox* thr = new QDoubleSpinBox; thr->setRange(0.,1.); thr->setSingleStep(0.01);
	thr->setValue( thrspin_ ? thrspin_->value()
			 : n.params.value(QStringLiteral("threshold"),QStringLiteral("0.5")).toDouble() );
	l->addWidget( new QLabel(QStringLiteral("判为断层的阈值")) );
	bindDouble(thr,QStringLiteral("threshold"));
	QPushButton* run = new QPushButton( QStringLiteral("计算混淆矩阵") );
	QPushButton* imp = new QPushButton( QStringLiteral("导入真实标签") );
	QPushButton* clr = new QPushButton( QStringLiteral("清除标签") );
	QPushButton* demo = new QPushButton( QStringLiteral("载入演示数据") );
	l->addWidget( run ); l->addWidget( imp ); l->addWidget( clr ); l->addWidget( demo );
	QObject::connect( run, &QPushButton::clicked, this, [this](){ runConfusion(); } );
	QObject::connect( imp, &QPushButton::clicked, this, [this](){ importTruth(); } );
	QObject::connect( clr, &QPushButton::clicked, this, [this](){ clearTruth(); } );
	QObject::connect( demo, &QPushButton::clicked, this, [this](){ loadEvaluationDemo(); } );
    }
    else if ( n.type==QStringLiteral("horizon") )
    {
	QComboBox* m = new QComboBox;
	m->addItems( { QStringLiteral("固定时间切片"),QStringLiteral("导入层位") } );
	m->setCurrentText( n.params.value(QStringLiteral("mode"),QStringLiteral("固定时间切片")) );
	l->addWidget( new QLabel(QStringLiteral("空间约束方式")) ); bindCombo(m,QStringLiteral("mode"));
	l->addWidget( new QLabel(QStringLiteral("层位导入使用 OpendTect 工区中的三维层位；\n"
	    "当前实现按采样点固定切片提取沿层属性。")) );
    }
    else if ( n.type==QStringLiteral("source") )
    {
	l->addWidget( new QLabel( QStringLiteral("输入源：%1\n采样点：%2")
	    .arg(n.params.value(QStringLiteral("source"),QStringLiteral("当前三维体")))
	    .arg(sampleidx_) ) );
	QPushButton* b = new QPushButton( QStringLiteral("打开数据") );
	l->addWidget( b );
	QObject::connect( b, &QPushButton::clicked, this, [this](){ pickVolume(); } );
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
    const QString t = nodes_[row].type;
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
    else if ( t==QStringLiteral("output") ) { viewtabs_->setCurrentIndex(0); renderView(); }
    else logMsg( QStringLiteral("模块 %1 的参数已就绪。").arg(nodeName(t)) );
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


static GeoDevMODWT1D::Basis basisOf( const QString& s )
{
    if ( s==QStringLiteral("db2") ) return GeoDevMODWT1D::DB2;
    if ( s==QStringLiteral("sym4") ) return GeoDevMODWT1D::SYM4;
    if ( s==QStringLiteral("coif1") ) return GeoDevMODWT1D::COIF1;
    return GeoDevMODWT1D::DB4;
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
    for ( int k=0; k<ntraces && k<want; k++ )
	proc_[k] = out[(size_t)k*ns+sidx];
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
		n.params.value(QStringLiteral("level"),QStringLiteral("5")).toInt()));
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
	const QString s = n.params.value(QStringLiteral("band"),QStringLiteral("D3")).trimmed();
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

    const int want = gridw_*gridh_;
    proc_.assign( want, 0.f );
    const int ns = std::max( 8, std::min( nsamp_>0?nsamp_:512, 2048 ) );
    const int sidx = std::min( sampleidx_, ns-1 );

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
		proc_[k] = out[sidx];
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
    if ( attrfromfile_ && attr_.size()==(size_t)gridw_*gridh_ )
    {
	datasource_ = QStringLiteral("attribute");
	if ( srccombo_ ) srccombo_->setCurrentIndex(2);
	viewtabs_->setCurrentIndex(3); renderGrid();
	logMsg( QStringLiteral("沿层属性：沿用已导入的属性图（%1×%2），不再用重构体重算。")
		.arg(gridw_).arg(gridh_) );
	setStatus( QStringLiteral("沿层属性（导入图）") );
	return;
    }
    int nodeidx=-1;
    for ( int i=0; i<nodes_.size(); i++ )
	if ( nodes_[i].type==QStringLiteral("attributes") ) { nodeidx=i; break; }
    if ( nodeidx<0 ) { addNode(QStringLiteral("attributes")); nodeidx=nodes_.size()-1; }
    const WBNode& n = nodes_[nodeidx];
    const bool useproc = n.params.value(QStringLiteral("source"))==QStringLiteral("小波重构体")
		      && !proc_.empty();
    const std::vector<float>& src = useproc ? proc_ : orig_;
    const QString kind = n.params.value(QStringLiteral("attribute"),QStringLiteral("振幅"));
    const int hw = std::max(0,std::min(64,
		n.params.value(QStringLiteral("halfwindow"),QStringLiteral("3")).toInt()));
    attr_.assign( src.size(), 0.f );
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    double sum=0., sq=0.; int cnt=0;
	    for ( int dy=-hw; dy<=hw; dy++ )
		for ( int dx=-hw; dx<=hw; dx++ )
		{
		    const int yy=y+dy, xx=x+dx;
		    if ( yy<0||yy>=gridh_||xx<0||xx>=gridw_ ) continue;
		    const float v = src[(size_t)yy*gridw_+xx];
		    if ( kind==QStringLiteral("绝对振幅") ) sum += std::fabs(v);
		    else if ( kind==QStringLiteral("能量") ) { sum += v*v; sq += 1.; }
		    else sum += v;
		    cnt++;
		}
	    attr_[(size_t)y*gridw_+x] = float( cnt ? (kind==QStringLiteral("能量") ? sum : sum/cnt) : 0. );
	}
    datasource_ = QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex(2);
    viewtabs_->setCurrentIndex(3); renderGrid();
    attrfromfile_ = false;
    logMsg( QStringLiteral("沿层属性完成：%1 · 输入=%2 · 时窗半宽=%3")
	    .arg(kind).arg(useproc?QStringLiteral("重构体"):QStringLiteral("原始体")).arg(hw) );
    setStatus( QStringLiteral("沿层属性完成") );
}


void uiGeoDevKitWorkbenchDlg::runUnet()
{
    if ( orig_.empty() ) { QMessageBox::warning(this,QStringLiteral("U-Net"),QStringLiteral("请先载入数据体。")); return; }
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
    // The real Sihe network was trained on uint8-scale images (0..255): the
    // ONNX graph bakes zerocenter normalization, and MATLAB semanticseg eats a
    // uint8 image directly. attr_ is stored as 0..1, so restore that scale.
    // Placeholder/demo data keeps the legacy min-max normalization into 0..1.
    const bool uint8scale = hasattr && ( usereal || backend_==1 );
    const std::vector<float>& src = !attr_.empty() ? attr_
				  : (!proc_.empty() ? proc_ : orig_);
    std::vector<float> img( npix, 0.f );
    for ( int y=0; y<ph; y++ )
	for ( int x=0; x<pw; x++ )
	{
	    const int sy = std::min(gridh_-1, y*gridh_/ph);
	    const int sx = std::min(gridw_-1, x*gridw_/pw);
	    const float v = src[(size_t)sy*gridw_+sx];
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
	const FilePath& mdl = usereal ? realmdl : phmdl;
	const QByteArray mfn = QString::fromUtf8(mdl.fullPath().buf()).toUtf8();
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
	used = usereal ? QStringLiteral("C++ 原生（ONNX 真实权重）")
		       : QStringLiteral("C++ 原生（ONNX 占位权重）");
    }

    // 输出映射回当前网格（可能与 208×240 不同），避免后续视图越界。
    prob_.assign( (size_t)gridw_*gridh_, 0.f );
    for ( int y=0; y<gridh_; y++ )
	for ( int x=0; x<gridw_; x++ )
	{
	    const int sy = std::min(ph-1, y*ph/std::max(1,gridh_-1));
	    const int sx = std::min(pw-1, x*pw/std::max(1,gridw_-1));
	    prob_[(size_t)y*gridw_+x] = prob2[npix + sy*pw+sx];
	}
    hasprob_ = true;
    datasource_ = QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
    viewtabs_->setCurrentIndex(3); renderGrid();
    logMsg( QStringLiteral("U-Net 推理完成：208×240 → 2 类概率；输入源=%1；后端=%2。")
	    .arg( !attr_.empty() ? QStringLiteral("导入的沿层属性图")
				: QStringLiteral("小波重构体网格") )
	    .arg(used) );
    setStatus( QStringLiteral("U-Net 推理完成") );
}


void uiGeoDevKitWorkbenchDlg::runPosterior()
{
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
    datasource_ = QStringLiteral("result");
    viewtabs_->setCurrentIndex(3); renderGrid();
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
    const float thr = thrspin_ ? (float)thrspin_->value() : 0.5f;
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
    viewtabs_->setCurrentIndex(3); renderGrid();
    setStatus( truthisdemo_ ? QStringLiteral("混淆矩阵已计算（演示标签）")
			    : QStringLiteral("混淆矩阵已计算") );
}


void uiGeoDevKitWorkbenchDlg::runTraining( bool start )
{
    if ( !start ) { logMsg( QStringLiteral("训练已停止（无运行中任务）。") ); return; }
    const QString mf = QStringLiteral("E:/Program Files/MATLAB/R2022a/bin/matlab.exe");
    QMessageBox::information( this, QStringLiteral("U-Net 训练"),
	QStringLiteral("训练界面参数已就绪（Epochs / Batch / Learning rate 见右侧）。\n"
		       "当前发布包未包含 Net.mat 权重与寺河训练样本，无法执行真实训练。\n"
		       "请提供训练数据与 MATLAB R2022a 脚本后，再在此调用本地计算服务。\n"
		       "MATLAB 检测：%1").arg(QFileInfo(mf).exists()?QStringLiteral("已找到"):QStringLiteral("未找到")) );
    logMsg( QStringLiteral("训练请求：等待真实样本与权重（Net.mat / Net-portable.mat）。") );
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
    datasource_=QStringLiteral("result");
    if ( srccombo_ ) srccombo_->setCurrentIndex(3);
    viewtabs_->setCurrentIndex(3); renderGrid();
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
    gridw_=im.width(); gridh_=im.height();
    attrfromfile_ = true;
    datasource_=QStringLiteral("attribute");
    if ( srccombo_ ) srccombo_->setCurrentIndex(2);
    viewtabs_->setCurrentIndex(3); renderGrid();
    logMsg( QStringLiteral("已导入属性图：%1×%2").arg(gridw_).arg(gridh_) );
}


void uiGeoDevKitWorkbenchDlg::clearTruth()
{
    truth_.clear(); hastruth_=false; truthisdemo_=false;
    logMsg( QStringLiteral("真实标签已清除。") );
}


void uiGeoDevKitWorkbenchDlg::loadEvaluationDemo()
{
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
    viewtabs_->setCurrentIndex(3); renderGrid();
    logMsg( QStringLiteral("评价演示数据已载入：概率与真实标签 208×240（演示口径）。") );
}


void uiGeoDevKitWorkbenchDlg::makeDemoTruth()
{
    // 与 loadEvaluationDemo 相同的确定性标签场，但只补标签、不改概率图，
    // 这样「运行完整流程」到混淆矩阵这一步不会被缺标签弹窗打断。
    const size_t n = prob_.size();
    if ( !n ) return;
    truth_.assign( n, 0.f );
    const int w = std::max( 1, gridw_ );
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
    refreshFlowList(); renderInspector();
    logMsg( QStringLiteral("已打开流程：%1 个节点").arg(nodes_.size()) );
}
