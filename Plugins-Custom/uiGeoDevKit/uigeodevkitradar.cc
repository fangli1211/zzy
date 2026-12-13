/*+
________________________________________________________________________

 地质雷达数据导入向导 —— 实现
________________________________________________________________________
-*/

#include "uigeodevkitradar.h"

#include "uigeodevkitmod.h"
#include "geodevkitradarsurvey.h"

#include "filepath.h"
#include "oddirs.h"
#include "ioman.h"
#include "ioobj.h"
#include "multiid.h"
#include "odcommonenums.h"
#include "survinfo.h"
#include "uiodapplmgr.h"
#include "uiodmain.h"
#include "uiodplanedatatreeitem.h"
#include "uiodscenemgr.h"
#include "uiattribpartserv.h"
#include "attribdescid.h"
#include "uitreeview.h"

#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <vector>


void uiGeoDevKitRadarDlg::showDlg()
{
    static QPointer<uiGeoDevKitRadarDlg> dlg;
    if ( !dlg || !dlg->isVisible() )
    {
	dlg = new uiGeoDevKitRadarDlg;
	dlg->setAttribute( Qt::WA_DeleteOnClose, false );
    }
    dlg->show();
    dlg->raise();
    dlg->activateWindow();
}


uiGeoDevKitRadarDlg::uiGeoDevKitRadarDlg( QWidget* parent )
    : QDialog(parent)
{
    setWindowTitle( QStringLiteral("地质雷达数据导入 · OpendTect") );
    resize( 1080, 720 );
    buildUI();
    connectSignals();

    // 自动验收：OD_GEODEVKIT_RADAR_AUTO=<目录> 时，启动后原生解析该目录
    // 下全部 .dat 并导出 SEG-Y 到 <目录>/_segy_cpp，写一份文本报告。
    // 用于证明 C++ 链路与独立 Python 工具结果一致，不依赖任何点击。
    const QByteArray autod = qgetenv( "OD_GEODEVKIT_RADAR_AUTO" );
    if ( !autod.isEmpty() )
    {
	// Windows 的 qgetenv 返回本地代码页(GBK)字节，中文路径必须用
	// fromLocal8Bit，fromUtf8 会把目录名解错导致找不到任何 .dat。
	rootdir_ = QString::fromLocal8Bit( autod.constData() );
	QDirIterator it( rootdir_,
	    QStringList() << QStringLiteral("*.dat"),
	    QDir::Files, QDirIterator::Subdirectories );
	while ( it.hasNext() ) files_ << it.next();
	std::sort( files_.begin(), files_.end() );
	log( QStringLiteral("自动验收：目录 %1 找到 %2 个 .dat")
	     .arg(rootdir_).arg(files_.size()) );
	refreshList();
	outdir_->setText( rootdir_ + QStringLiteral("/_segy_cpp") );
	silent_ = true;
	exportAll();
	silent_ = false;

	QFile rep( outdir_->text() + QStringLiteral("/cpp_report.txt") );
	if ( rep.open(QIODevice::WriteOnly|QIODevice::Text) )
	{
	    QTextStream ts( &rep );
	    ts << "root\t" << rootdir_ << "\n";
	    ts << "files\t" << files_.size() << "\n";
	    for ( int i=0; i<files_.size(); i++ )
	    {
		const GeoDevRadarInfo& n = infos_[i];
		const QString rel = QDir(rootdir_).relativeFilePath(files_[i]);
		ts << rel << "\t" << n.ntr << "\t" << n.ns << "\t"
		   << n.timewindow_ns << "\t" << n.dt_ns << "\t"
		   << n.trailing << "\t" << (n.hdrvalid?1:0) << "\t"
		   << n.ampmin << "\t" << n.ampmax << "\n";
	    }
	    rep.close();
	}
	log( QStringLiteral("自动验收完成，报告：%1/cpp_report.txt")
	     .arg(outdir_->text()) );
    }

    // 自动验收（直写工区）：OD_GEODEVKIT_RADAR_WRITESURVEY=<目录>
    // 两种 Z 域各写一个合并体，并用 OpendTect 自身的读取器读回核对。
    const QByteArray surd = qgetenv( "OD_GEODEVKIT_RADAR_WRITESURVEY" );
    if ( !surd.isEmpty() )
	writeSurveyAuto( QString::fromLocal8Bit(surd.constData()) );

    // 默认演示目录：若存在则自动载入文件列表（只扫描，不导出、不写入），
    // 向导一打开就能看到 75 个文件、B-scan 预览与参数，无需手工选目录。
    if ( files_.isEmpty() )
    {
	const QString def = QStringLiteral("E:/矿大项目/雷达数据");
	if ( QDir(def).exists() )
	{
	    rootdir_ = def;
	    QDirIterator it( def, QStringList() << QStringLiteral("*.dat"),
			     QDir::Files, QDirIterator::Subdirectories );
	    while ( it.hasNext() ) files_ << it.next();
	    std::sort( files_.begin(), files_.end() );
	    refreshList();
	    log( QStringLiteral("已自动载入默认目录 %1：%2 个 .dat"
				"（未执行任何导出或写入）")
		 .arg(def).arg(files_.size()) );
	}
    }
}


uiGeoDevKitRadarDlg::~uiGeoDevKitRadarDlg()
{}


void uiGeoDevKitRadarDlg::buildUI()
{
    QVBoxLayout* root = new QVBoxLayout( this );
    root->setContentsMargins( 10, 10, 10, 10 );

    //---- 顶部：数据来源 -------------------------------------------------
    QHBoxLayout* top = new QHBoxLayout;
    QPushButton* dirbtn = new QPushButton( QStringLiteral("扫描目录...") );
    QPushButton* filebtn = new QPushButton( QStringLiteral("添加文件...") );
    QLabel* hint = new QLabel( QStringLiteral(
	"格式：240 字节头 + int16 小端道数据（一行一道）。"
	"已支持坏头 head[4]=0 与尾部噪声自动裁剪。") );
    hint->setWordWrap( true );
    top->addWidget( dirbtn ); top->addWidget( filebtn );
    top->addWidget( hint, 1 );
    root->addLayout( top );

    //---- 中部：左列表 / 右预览 -----------------------------------------
    QSplitter* split = new QSplitter( Qt::Horizontal );
    list_ = new QListWidget;
    list_->setSelectionMode( QAbstractItemView::SingleSelection );
    list_->setMinimumWidth( 300 );
    split->addWidget( list_ );

    QWidget* right = new QWidget;
    QVBoxLayout* rv = new QVBoxLayout( right );
    rv->setContentsMargins( 6, 0, 0, 0 );

    imglbl_ = new QLabel( QStringLiteral("选择左侧文件以预览 B-scan") );
    imglbl_->setAlignment( Qt::AlignCenter );
    imglbl_->setMinimumHeight( 300 );
    imglbl_->setStyleSheet( QStringLiteral(
	"background:#20242b;color:#9aa4b2;border:1px solid #3a4150;" ) );
    rv->addWidget( imglbl_, 1 );

    infolbl_ = new QLabel( QStringLiteral("—") );
    infolbl_->setWordWrap( true );
    rv->addWidget( infolbl_ );

    // 参数面板
    QGroupBox* parbox = new QGroupBox( QStringLiteral("SEG-Y 导出参数") );
    QFormLayout* form = new QFormLayout( parbox );
    auto mkspin = []( double v, double lo, double hi, int dec, double step )
    {
	QDoubleSpinBox* s = new QDoubleSpinBox;
	s->setRange( lo, hi );
	s->setDecimals( dec );
	s->setSingleStep( step );
	s->setValue( v );
	return s;
    };
    dxfld_  = mkspin( 0.1, 0.001, 100., 3, 0.05 );
    velfld_ = mkspin( 0.1, 0.01, 0.3, 4, 0.01 );
    x0fld_  = mkspin( 0., -1.e6, 1.e6, 2, 10. );
    y0fld_  = mkspin( 0., -1.e6, 1.e6, 2, 10. );
    azfld_  = mkspin( 0., -360., 360., 2, 5. );
    zmodefld_ = new QComboBox;
    zmodefld_->addItems( { QStringLiteral("深度域（米，推荐）"),
			   QStringLiteral("伪时间域（微秒）") } );
    outdir_ = new QLineEdit(
	QStringLiteral("E:/矿大项目/雷达数据/_segy") );
    form->addRow( QStringLiteral("道间距 (m)"), dxfld_ );
    form->addRow( QStringLiteral("雷达波速 (m/ns)"), velfld_ );
    form->addRow( QStringLiteral("起点 X (m)"), x0fld_ );
    form->addRow( QStringLiteral("起点 Y (m)"), y0fld_ );
    form->addRow( QStringLiteral("测线方位角 (°)"), azfld_ );
    form->addRow( QStringLiteral("Z 域"), zmodefld_ );
    form->addRow( QStringLiteral("输出目录"), outdir_ );
    rv->addWidget( parbox );

    // 免导入向导：直接把解析出的道写进当前工区的 CBVS 数据集
    QGroupBox* svbox = new QGroupBox(
	QStringLiteral("直接写入工区数据集（免 SEG-Y 导入向导）") );
    QFormLayout* sf = new QFormLayout( svbox );
    volname_ = new QLineEdit( QStringLiteral("Radar_All_Lines") );
    volmodefld_ = new QComboBox;
    volmodefld_->addItems( {
	QStringLiteral("合并为一个 3D 体（推荐）"),
	QStringLiteral("每条测线一个独立数据集") } );
    volzfld_ = new QComboBox;
    volzfld_->addItems( {
	QStringLiteral("深度域（米，语义准确）"),
	QStringLiteral("工区 Z 轴（兼容时间域工区）") } );
    sf->addRow( QStringLiteral("数据集名称"), volname_ );
    sf->addRow( QStringLiteral("写入模式"), volmodefld_ );
    sf->addRow( QStringLiteral("Z 域"), volzfld_ );
    rv->addWidget( svbox );

    QHBoxLayout* btns = new QHBoxLayout;
    onebtn_ = new QPushButton( QStringLiteral("导出选中文件") );
    allbtn_ = new QPushButton( QStringLiteral("导出全部 0 个文件") );
    writebtn_ = new QPushButton( QStringLiteral("直接写入工区数据集") );
    writebtn_->setStyleSheet( QStringLiteral(
	"background:#1f8a54;color:white;border-color:#1f8a54;" ) );
    allbtn_->setStyleSheet( QStringLiteral(
	"background:#2f62bb;color:white;border-color:#2f62bb;" ) );
    QPushButton* openbtn = new QPushButton( QStringLiteral("打开输出目录") );
    QPushButton* chkbtn = new QPushButton(
			QStringLiteral("用 OpendTect 检查 SEG-Y") );
    btns->addWidget( onebtn_ ); btns->addWidget( allbtn_ );
    btns->addWidget( writebtn_ );
    btns->addStretch( 1 ); btns->addWidget( chkbtn );
    btns->addWidget( openbtn );
    rv->addLayout( btns );
    split->addWidget( right );
    split->setStretchFactor( 0, 1 );
    split->setStretchFactor( 1, 2 );
    root->addWidget( split, 1 );

    prog_ = new QProgressBar;
    prog_->setRange( 0, 100 );
    prog_->setValue( 0 );
    root->addWidget( prog_ );

    logfld_ = new QPlainTextEdit;
    logfld_->setReadOnly( true );
    logfld_->setMaximumBlockCount( 500 );
    logfld_->setFixedHeight( 110 );
    root->addWidget( logfld_ );
    root->addWidget( new QLabel( QStringLiteral(
	"SEG-Y 路径：实用工具 → 导入 → SEG-Y（Z 域选 Depth）。"
	"直写路径：点「直接写入工区数据集」，数据会立刻出现在当前工区地震数据树中，"
	"沿 crossline 剖面打开即为原始 B-scan。") ) );

    QObject::connect( dirbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::scanDir );
    QObject::connect( filebtn, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::pickFiles );
    QObject::connect( openbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::openOutDir );
    QObject::connect( chkbtn, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::inspectSEGY );
    log( QStringLiteral("就绪。请扫描目录或添加 .dat 文件。") );
}


void uiGeoDevKitRadarDlg::connectSignals()
{
    QObject::connect( list_, &QListWidget::currentRowChanged,
		      this, [this](int){ showSelected(); } );
    QObject::connect( onebtn_, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::exportOne );
    QObject::connect( allbtn_, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::exportAll );
    QObject::connect( writebtn_, &QPushButton::clicked,
		      this, &uiGeoDevKitRadarDlg::writeSurvey );
}


void uiGeoDevKitRadarDlg::log( const QString& s )
{
    logfld_->appendPlainText( s );
}


void uiGeoDevKitRadarDlg::scanDir()
{
    const QString d = QFileDialog::getExistingDirectory( this,
	QStringLiteral("选择雷达数据目录"), rootdir_.isEmpty()
	? QStringLiteral("E:/矿大项目/雷达数据") : rootdir_ );
    if ( d.isEmpty() ) return;
    rootdir_ = d;
    files_.clear();
    QDirIterator it( d, QStringList() << QStringLiteral("*.dat"),
		     QDir::Files, QDirIterator::Subdirectories );
    while ( it.hasNext() )
	files_ << it.next();
    std::sort( files_.begin(), files_.end() );
    refreshList();
    log( QStringLiteral("扫描 %1：找到 %2 个 .dat 文件")
	 .arg(d).arg(files_.size()) );
}


void uiGeoDevKitRadarDlg::pickFiles()
{
    const QStringList fs = QFileDialog::getOpenFileNames( this,
	QStringLiteral("选择雷达 .dat 文件"),
	rootdir_.isEmpty() ? QStringLiteral("E:/矿大项目/雷达数据") : rootdir_,
	QStringLiteral("雷达数据 (*.dat)") );
    if ( fs.isEmpty() ) return;
    if ( rootdir_.isEmpty() )
	rootdir_ = QFileInfo(fs.first()).absolutePath();
    for ( const QString& f : fs )
	if ( !files_.contains(f) ) files_ << f;
    std::sort( files_.begin(), files_.end() );
    refreshList();
    log( QStringLiteral("添加了 %1 个文件，当前共 %2 个")
	 .arg(fs.size()).arg(files_.size()) );
}


void uiGeoDevKitRadarDlg::refreshList()
{
    list_->clear();
    infos_.clear();
    infos_.resize( files_.size() );
    for ( int i=0; i<files_.size(); i++ )
    {
	GeoDevRadarInfo info;
	std::vector<float> dummy;
	reader_.read( files_[i].toUtf8().constData(), info, dummy );
	infos_[i] = info;
	QString rel = rootdir_.isEmpty()
		    ? QFileInfo(files_[i]).fileName()
		    : QDir(rootdir_).relativeFilePath( files_[i] );
	const QString tag = info.errmsg.empty()
	    ? QStringLiteral("%1 × %2").arg(info.ntr).arg(info.ns)
	    : QString::fromUtf8( info.errmsg.c_str() );
	list_->addItem( QStringLiteral("%1   [%2]").arg(rel,tag) );
    }
    allbtn_->setText( QStringLiteral("导出全部 %1 个文件").arg(files_.size()) );
    if ( !files_.isEmpty() ) list_->setCurrentRow( 0 );
}


void uiGeoDevKitRadarDlg::showSelected()
{
    const int row = list_->currentRow();
    if ( row<0 || row>=files_.size() ) return;
    const QString fn = files_[row];
    GeoDevRadarInfo info;
    std::vector<float> data;
    if ( !reader_.read(fn.toUtf8().constData(), info, data) )
    {
	infolbl_->setText( QStringLiteral("解析失败：%1")
	    .arg( QString::fromUtf8(info.errmsg.c_str()) ) );
	return;
    }
    infos_[row] = info;
    GeoDevRadarSegyPar par;
    par.velocity = velfld_->value();
    par.depthmode = (zmodefld_->currentIndex()==0);
    const double dz = GeoDevRadarReader::depthStep( info, par );
    const int hdt = GeoDevRadarReader::hdtValue( info, par );
    QString warn;
    if ( !info.hdrvalid )
	warn += QStringLiteral("；<b>头部道数为 0，已按文件大小推断</b>");
    if ( info.trailing>0 )
	warn += QStringLiteral("；尾部 %1 个噪声采样已裁剪").arg(info.trailing);
    infolbl_->setText( QStringLiteral(
	"<b>%1</b><br>"
	"道数 %2 × 每道 %3 采样　时窗 %4 ns　dt %5 ns<br>"
	"换算深度步长 %6 m/采样 → SEG-Y hdt=%7 %8<br>"
	"振幅 [%9, %10]　仪器分组 %11%12")
	.arg( QFileInfo(fn).fileName() )
	.arg(info.ntr).arg(info.ns).arg(info.timewindow_ns)
	.arg(info.dt_ns,0,'f',4)
	.arg(dz,0,'f',5).arg(hdt)
	.arg(par.depthmode?QStringLiteral("mm（深度域）")
			  :QStringLiteral("us（伪时间域）"))
	.arg(info.ampmin,0,'f',0).arg(info.ampmax,0,'f',0)
	.arg(info.instgroup).arg(warn) );
    makePreview( info, data );
}


void uiGeoDevKitRadarDlg::makePreview( const GeoDevRadarInfo& info,
				       const std::vector<float>& data )
{
    if ( data.empty() || info.ntr<1 || info.ns<1 ) return;
    const int w = info.ntr, h = info.ns;
    // 抽样估计 2% / 98% 分位，避免对千万级像素全排序
    std::vector<float> s;
    const size_t step = std::max<size_t>( 1, data.size()/200000 );
    s.reserve( data.size()/step + 1 );
    for ( size_t i=0; i<data.size(); i+=step ) s.push_back( data[i] );
    std::sort( s.begin(), s.end() );
    const float lo = s.empty() ? info.ampmin : s[(size_t)(0.02*(s.size()-1))];
    const float hi = s.empty() ? info.ampmax : s[(size_t)(0.98*(s.size()-1))];
    const float scale = hi>lo ? 255.f/(hi-lo) : 0.f;

    QImage img( w, h, QImage::Format_Grayscale8 );
    for ( int y=0; y<h; y++ )
    {
	unsigned char* ln = img.scanLine( y );
	for ( int x=0; x<w; x++ )
	{
	    const float v = (data[(size_t)x*info.ns + y] - lo) * scale;
	    ln[x] = v<0.f ? 0 : (v>255.f ? 255 : (unsigned char)v);
	}
    }
    QPixmap pm = QPixmap::fromImage( img );
    const QSize sz = imglbl_->size().boundedTo( QSize(2000,2000) );
    imglbl_->setPixmap( pm.scaled( std::max(200,sz.width()-12),
				   std::max(200,sz.height()-12),
				   Qt::KeepAspectRatio, Qt::SmoothTransformation ) );
}


QString uiGeoDevKitRadarDlg::safeName( const QString& relpath ) const
{
    QString s = relpath;
    s.replace( QLatin1Char('/'), QStringLiteral("__") );
    s.replace( QLatin1Char('\\'), QStringLiteral("__") );
    const QString bad = QStringLiteral(" :*?\"<>|");
    for ( QChar c : bad ) s.replace( c, QLatin1Char('_') );
    if ( s.endsWith(QStringLiteral(".dat"), Qt::CaseInsensitive) )
	s.chop( 4 );
    return s;
}


bool uiGeoDevKitRadarDlg::exportFile( int idx, const QString& outdir,
				      GeoDevRadarSegyPar& par )
{
    const QString fn = files_[idx];
    GeoDevRadarInfo info;
    std::vector<float> data;
    if ( !reader_.read(fn.toUtf8().constData(), info, data) )
    {
	log( QStringLiteral("  失败 %1：%2")
	     .arg(QFileInfo(fn).fileName())
	     .arg(QString::fromUtf8(info.errmsg.c_str())) );
	return false;
    }
    par.lineno = idx+1;
    par.linename = safeName( rootdir_.isEmpty()
	    ? QFileInfo(fn).fileName()
	    : QDir(rootdir_).relativeFilePath(fn) ).toUtf8().constData();
    const QString rel = rootdir_.isEmpty()
	? QFileInfo(fn).fileName()
	: QDir(rootdir_).relativeFilePath(fn);
    QDir().mkpath( outdir );
    const QString outfn = outdir + QLatin1Char('/') + safeName(rel)
			+ QStringLiteral(".sgy");
    std::string err;
    if ( !reader_.writeSEGY(outfn.toUtf8().constData(), info, data, par, err) )
    {
	log( QStringLiteral("  失败 %1：%2")
	     .arg(QFileInfo(fn).fileName())
	     .arg(QString::fromUtf8(err.c_str())) );
	return false;
    }
    log( QStringLiteral("  [%1/%2] %3  %4×%5 → %6")
	 .arg(idx+1).arg(files_.size())
	 .arg(rel).arg(info.ntr).arg(info.ns)
	 .arg(QFileInfo(outfn).fileName()) );
    return true;
}


void uiGeoDevKitRadarDlg::exportOne()
{
    const int row = list_->currentRow();
    if ( row<0 ) { QMessageBox::information(this,
	QStringLiteral("地质雷达"),QStringLiteral("请先选择文件。")); return; }
    GeoDevRadarSegyPar par;
    par.dx = dxfld_->value(); par.velocity = velfld_->value();
    par.x0 = x0fld_->value(); par.y0 = y0fld_->value();
    par.azimuth = azfld_->value();
    par.depthmode = (zmodefld_->currentIndex()==0);
    exportFile( row, outdir_->text(), par );
}


void uiGeoDevKitRadarDlg::exportAll()
{
    if ( files_.isEmpty() ) return;
    GeoDevRadarSegyPar par;
    par.dx = dxfld_->value(); par.velocity = velfld_->value();
    par.x0 = x0fld_->value(); par.y0 = y0fld_->value();
    par.azimuth = azfld_->value();
    par.depthmode = (zmodefld_->currentIndex()==0);
    log( QStringLiteral("开始导出 %1 个文件 → %2")
	 .arg(files_.size()).arg(outdir_->text()) );
    int ok=0;
    for ( int i=0; i<files_.size(); i++ )
    {
	if ( exportFile(i,outdir_->text(),par) ) ok++;
	prog_->setValue( (i+1)*100/files_.size() );
	QApplication::processEvents();
    }
    log( QStringLiteral("导出完成：成功 %1 / 共 %2。可用 OpendTect 的 SEG-Y "
			 "导入向导加载（Z 域选 Depth）。").arg(ok).arg(files_.size()) );
    if ( !silent_ )
	QMessageBox::information( this, QStringLiteral("地质雷达数据导入"),
	    QStringLiteral("已导出 %1 / %2 个 SEG-Y 文件到：\n%3")
	    .arg(ok).arg(files_.size()).arg(outdir_->text()) );
}


void uiGeoDevKitRadarDlg::openOutDir()
{
    QDir().mkpath( outdir_->text() );
    QDesktopServices::openUrl( QUrl::fromLocalFile(outdir_->text()) );
}


void uiGeoDevKitRadarDlg::inspectSEGY()
{
    const int row = list_->currentRow();
    if ( row<0 )
    {
	QMessageBox::information( this, QStringLiteral("地质雷达"),
		QStringLiteral("请先在左侧选择要检查的 .dat 文件。") );
	return;
    }
    GeoDevRadarSegyPar par;
    par.dx = dxfld_->value(); par.velocity = velfld_->value();
    par.x0 = x0fld_->value(); par.y0 = y0fld_->value();
    par.azimuth = azfld_->value();
    par.depthmode = (zmodefld_->currentIndex()==0);
    if ( !exportFile(row,outdir_->text(),par) )
	return;

    const QString rel = rootdir_.isEmpty()
	? QFileInfo(files_[row]).fileName()
	: QDir(rootdir_).relativeFilePath( files_[row] );
    const QString sgy = outdir_->text() + QLatin1Char('/')
		      + safeName(rel) + QStringLiteral(".sgy");
    FilePath exe( GetSoftwareDir(false) );
    exe.add( "bin" ).add( "win64" ).add( "Release" )
       .add( "od_SEGYExaminer.exe" );
    const QString exestr = QString::fromUtf8( exe.fullPath().buf() );
    if ( !QFileInfo::exists(exestr) )
    {
	log( QStringLiteral("未找到 OpendTect SEG-Y 检查器：%1").arg(exestr) );
	return;
    }
    QProcess::startDetached( exestr, QStringList() << sgy );
    log( QStringLiteral("已启动 OpendTect SEG-Y 检查器：%1")
	 .arg(QFileInfo(sgy).fileName()) );
    log( QStringLiteral("在检查器里可核对卷头 hdt / 道头 ns·dt·CDP 坐标，"
			"确认 OpendTect 已正确识别该雷达剖面。") );
}


// ASCII 安全标签：数据集名与 .cbvs 文件名不能依赖中文，非 ASCII 折叠成
// 下划线，并加三位序号保证唯一、可与报告里的源文件清单对应。
QString uiGeoDevKitRadarDlg::asciiLabel( const QString& relpath,
					 int idx ) const
{
    QString s = relpath;
    s.replace( QLatin1Char('/'), QStringLiteral("__") );
    s.replace( QLatin1Char('\\'), QStringLiteral("__") );
    if ( s.endsWith(QStringLiteral(".dat"),Qt::CaseInsensitive) )
	s.chop( 4 );
    QString a;
    for ( QChar c : s )
    {
	const ushort u = c.unicode();
	if ( (u>='A'&&u<='Z') || (u>='a'&&u<='z') ||
	     (u>='0'&&u<='9') || u=='_' || u=='-' )
	    a += c;
	else
	    a += QLatin1Char('_');
    }
    while ( a.contains(QStringLiteral("__")) )
	a.replace( QStringLiteral("__"), QStringLiteral("_") );
    if ( a.startsWith(QLatin1Char('_')) ) a.remove( 0, 1 );
    if ( a.length()>36 ) a = a.left( 36 );
    if ( a.isEmpty() ) a = QStringLiteral("line");
    return QStringLiteral("L%1_%2")
	.arg(idx+1,3,10,QLatin1Char('0')).arg(a);
}


bool uiGeoDevKitRadarDlg::runWriteSurvey( int mode, int zmode,
	const QString& prefix, bool silent, const QString& reportdir )
{
    if ( files_.isEmpty() )
    {
	if ( !silent )
	    QMessageBox::information( this, QStringLiteral("地质雷达"),
		QStringLiteral("请先扫描目录或添加 .dat 文件。") );
	return false;
    }

    std::vector<std::string> files, labels;
    QStringList rels;
    for ( int i=0; i<files_.size(); i++ )
    {
	const QString rel = rootdir_.isEmpty()
	    ? QFileInfo(files_[i]).fileName()
	    : QDir(rootdir_).relativeFilePath( files_[i] );
	rels << rel;
	files.push_back( files_[i].toUtf8().constData() );
	labels.push_back( asciiLabel(rel,i).toUtf8().constData() );
    }

    GeoDevRadarVolumePar par;
    par.mode = mode;
    par.zmode = zmode;
    par.velocity = velfld_->value();
    par.dx = dxfld_->value();
    par.x0 = x0fld_->value();
    par.y0 = y0fld_->value();
    par.azimuth = azfld_->value();
    par.prefix = prefix.toUtf8().constData();

    log( QStringLiteral("===== 直接写入工区数据集 =====") );
    log( QStringLiteral("模式：%1　Z 域：%2　名称：%3　文件 %4 个")
	.arg(mode==0 ? QStringLiteral("合并为一个 3D 体")
		     : QStringLiteral("每条测线一个数据集"))
	.arg(zmode==0 ? QStringLiteral("深度域(米)")
		      : QStringLiteral("工区 Z 轴兼容"))
	.arg(prefix).arg(files_.size()) );

    GeoDevRadarSurveyWriter writer;
    GeoDevRadarVolumeResult res;
    std::string err;
    GeoDevRadarSurveyWriter::ProgressCB cb =
	[this](int done,int total,const std::string& msg)->bool
    {
	prog_->setValue( total>0 ? done*100/total : 0 );
	log( QStringLiteral("[%1/%2] %3").arg(done).arg(total)
	     .arg(QString::fromUtf8(msg.c_str())) );
	QApplication::processEvents();
	return true;
    };

    if ( !writer.write(files,labels,par,res,err,cb) )
    {
	log( QStringLiteral("写入失败：%1")
	     .arg(QString::fromUtf8(err.c_str())) );
	if ( !silent )
	    QMessageBox::critical( this,
		QStringLiteral("直接写入工区数据集"),
		QString::fromUtf8(err.c_str()) );
	return false;
    }

    log( QStringLiteral("已写入 %1 个数据集，共 %2 道，统一 ns=%3")
	 .arg(res.names.size()).arg(res.ntrcs).arg(res.ns) );
    log( QStringLiteral("Z=[%1, %2] step=%3　网格 inline %4..%5 / "
			"crossline %6..%7%8")
	 .arg(res.zstart,0,'f',6).arg(res.zstop,0,'f',6)
	 .arg(res.zstep,0,'f',8)
	 .arg(res.inlstart).arg(res.inlstop)
	 .arg(res.crlstart).arg(res.crlstop)
	 .arg(res.crloutside
	    ? QStringLiteral("（部分 crl 超出工区范围，数据集仍可读）")
	    : QString()) );

    // 用 OpendTect 自带的 SeisTrcReader 逐个读回，证明可被加载。
    res.verify_volumes = (int)res.keys.size();
    for ( size_t i=0; i<res.keys.size(); i++ )
    {
	std::string verr;
	GeoDevRadarVolumeResult one;
	if ( writer.verify(res.keys[i].c_str(),one,verr) )
	{
	    res.verify_ok++;
	    if ( res.verify_ok==1 )
	    {
		res.verify_ntrcs = one.verify_ntrcs;
		res.verify_ns = one.verify_ns;
		res.verify_zstart = one.verify_zstart;
		res.verify_zstep = one.verify_zstep;
		for ( int k=0; k<8; k++ )
		    res.verify_first[k] = one.verify_first[k];
	    }
	    log( QStringLiteral("  读回 OK：%1  key=%2  写入 %3 道")
		 .arg(QString::fromUtf8(res.names[i].c_str()))
		 .arg(QString::fromUtf8(res.keys[i].c_str()))
		 .arg(res.trcspervol[i]) );
	}
	else
	{
	    res.verify_errmsg += res.names[i] + ": " + verr + "; ";
	    log( QStringLiteral("  读回失败 %1：%2")
		 .arg(QString::fromUtf8(res.names[i].c_str()))
		 .arg(QString::fromUtf8(verr.c_str())) );
	}
	QApplication::processEvents();
    }

    // 与原始 .dat 首道前 8 个值逐点对照（CBVS 读回值应完全相同）
    float maxdiff = -1.f;
    GeoDevRadarInfo fi;
    std::vector<float> fdata;
    if ( reader_.read(files[0].c_str(),fi,fdata) && fdata.size()>=8 )
    {
	maxdiff = 0.f;
	for ( int k=0; k<8; k++ )
	    maxdiff = std::max( maxdiff,
				std::fabs(fdata[k]-res.verify_first[k]) );
    }
    log( QStringLiteral("读回验证：%1/%2 个数据集通过；首个数据集 "
			"读回 %3 道 × %4 采样，Z start=%5 step=%6")
	 .arg(res.verify_ok).arg(res.verify_volumes)
	 .arg(res.verify_ntrcs).arg(res.verify_ns)
	 .arg(res.verify_zstart,0,'f',6)
	 .arg(res.verify_zstep,0,'f',8) );
    if ( maxdiff>=0.f )
	log( QStringLiteral("首道前 8 值与原始 .dat 最大误差 = %1")
	     .arg(maxdiff,0,'g',3) );

    // 主窗口左侧数据树只订阅 surveyChanged，不会因 getNewEntry/commitChanges
    // 自动重建；必须显式把新数据集作为显示项加入当前场景并刷新树。
    // 关键：不能用 addInlCrlItem()——它内部 displayDefaultData() 会绑定到
    // 老的「默认数据体」（F3），而不是刚写的雷达体。这里按 MultiID 取 stored
    // DescID，建空 Inline 项后显式 displayDataFromDesc()，确保剖面是雷达数据。
    int refreshed = 0;
    if ( ODMainWin() && ODMainWin()->sceneMgrAvailable() )
    {
	uiODMain* mw = ODMainWin();
	uiODSceneMgr& sm = mw->sceneMgr();
	const SceneID sid = sm.getActiveSceneID();
	if ( !sid.isUdf() && mw->applMgr().attrServer() )
	{
	    const int startinl = SI().inlRange(true).start_;
	    for ( size_t i=0; i<res.keys.size(); i++ )
	    {
		const MultiID mid( res.keys[i].c_str() );
		IOM().implUpdated.trigger( mid );

		const Attrib::DescID descid =
		    mw->applMgr().attrServer()->getStoredID(mid,false,-1);
		if ( !descid.isValid() ) continue;

		auto* itm = new uiODInlineTreeItem(
			VisID::udf(), uiODPlaneDataTreeItem::Empty );
		const VisID vid = sm.addDisplayTreeItem( itm, sid );
		if ( vid.isUdf() ) continue;

		TrcKeyZSampling tkzs = SI().sampling( true );
		tkzs.hsamp_.setInlRange( Interval<int>(startinl,startinl) );
		itm->setTrcKeyZSampling( tkzs );
		itm->displayDataFromDesc( descid, true );
		refreshed++;
	    }
	    sm.updateTrees();
	    if ( uiTreeView* tv = sm.getTree(sid) ) tv->triggerUpdate();
	}
    }
    if ( refreshed>0 )
	log( QStringLiteral("主窗口数据树已刷新：新增 %1 个 Inline 显示项"
			    "（已绑定雷达数据集），可直接在左侧「视窗 1」"
			    "中打开剖面。").arg(refreshed) );
    else
	log( QStringLiteral("主窗口数据树未自动刷新；若左侧未出现，"
			    "请重启 OpendTect 或打开一次「管理 3D 地震数据」。") );

    if ( !reportdir.isEmpty() )
    {
	QDir().mkpath( reportdir );
	QFile rep( reportdir + QStringLiteral("/radar_survey_report.txt") );
	if ( rep.open(QIODevice::Append|QIODevice::Text) )
	{
	    QTextStream ts( &rep );
	    ts << "=== mode=" << mode << " zmode=" << zmode
	       << " prefix=" << prefix << " ===\n";
	    ts << "root\t" << rootdir_ << "\n";
	    ts << "files\t" << files_.size() << "\n";
	    ts << "volumes\t" << res.names.size() << "\n";
	    ts << "ntrcs\t" << res.ntrcs << "\tns\t" << res.ns << "\n";
	    ts << "zstart\t" << res.zstart << "\tzstep\t" << res.zstep
	       << "\tzstop\t" << res.zstop << "\n";
	    ts << "inl\t" << res.inlstart << "\t" << res.inlstop
	       << "\tcrl\t" << res.crlstart << "\t" << res.crlstop
	       << "\toutside\t" << (res.crloutside?1:0) << "\n";
	    ts << "verify_ok\t" << res.verify_ok << "\t"
	       << res.verify_volumes << "\n";
	    ts << "verify_ntrcs\t" << res.verify_ntrcs
	       << "\tverify_ns\t" << res.verify_ns
	       << "\tverify_zstart\t" << res.verify_zstart
	       << "\tverify_zstep\t" << res.verify_zstep << "\n";
	    ts << "first8";
	    for ( int k=0; k<8; k++ ) ts << "\t" << res.verify_first[k];
	    ts << "\nfirst8_maxdiff\t" << maxdiff << "\n";
	    if ( !res.verify_errmsg.empty() )
		ts << "verify_err\t"
		   << QString::fromUtf8(res.verify_errmsg.c_str()) << "\n";
	    ts << "name\tkey\tsource\tntrcs\n";
	    for ( size_t i=0; i<res.names.size(); i++ )
		ts << QString::fromUtf8(res.names[i].c_str()) << "\t"
		   << QString::fromUtf8(res.keys[i].c_str()) << "\t"
		   << QString::fromUtf8(res.sources[i].c_str()) << "\t"
		   << res.trcspervol[i] << "\n";
	    ts << "label\tsource\n";
	    for ( int i=0; i<rels.size(); i++ )
		ts << QString::fromUtf8(labels[i].c_str()) << "\t"
		   << rels[i] << "\n";
	    rep.close();
	}
    }

    log( QStringLiteral("数据集写入完成；沿 inline/crossline 剖面打开"
			"即为雷达 B-scan。") );
    return res.verify_ok==res.verify_volumes;
}


void uiGeoDevKitRadarDlg::writeSurvey()
{
    if ( files_.isEmpty() )
    {
	QMessageBox::information( this, QStringLiteral("地质雷达"),
		QStringLiteral("请先扫描目录或添加 .dat 文件。") );
	return;
    }
    QString prefix = volname_->text().trimmed();
    if ( prefix.isEmpty() ) prefix = QStringLiteral("Radar_All_Lines");
    const bool ok = runWriteSurvey( volmodefld_->currentIndex(),
				    volzfld_->currentIndex(),
				    prefix, false, QString() );
    if ( ok )
	QMessageBox::information( this,
	    QStringLiteral("直接写入工区数据集"),
	QStringLiteral("数据集已写入当前工区，并通过 OpendTect 自带"
		       "读取器读回验证。\n主窗口数据树已尝试刷新；"
		       "若左侧仍未出现，重启 OpendTect 后即可看到。"
		       "沿 inline/crossline 剖面打开即为雷达 B-scan。") );
}


void uiGeoDevKitRadarDlg::writeSurveyAuto( const QString& root )
{
    rootdir_ = root;
    files_.clear();
    QDirIterator it( root, QStringList() << QStringLiteral("*.dat"),
		     QDir::Files, QDirIterator::Subdirectories );
    while ( it.hasNext() ) files_ << it.next();
    std::sort( files_.begin(), files_.end() );
    refreshList();

    const QString reportdir = root + QStringLiteral("/_survey");
    log( QStringLiteral("直写自动验收：%1 找到 %2 个 .dat")
	 .arg(root).arg(files_.size()) );

    // 两种 Z 域各写一个合并体，便于在 OpendTect 里对比哪种显示正常。
    silent_ = true;
    runWriteSurvey( 0, 0, QStringLiteral("Radar_Depth_m"), true, reportdir );
    runWriteSurvey( 0, 1, QStringLiteral("Radar_SurveyZ"), true, reportdir );
    silent_ = false;
    log( QStringLiteral("直写自动验收完成，报告：%1/radar_survey_report.txt")
	 .arg(reportdir) );
}
