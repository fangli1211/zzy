#ifndef uigeodevkitradar_h
#define uigeodevkitradar_h
/*+
________________________________________________________________________

 地质雷达数据导入向导（OpendTect 原生 Qt 对话框）

  - 扫描目录 / 多选 .dat，原生 C++ 解析 240 字节头与 int16 道数据；
  - 左侧文件列表，右侧 B-scan 灰度预览与参数；
  - 设置道间距、起点坐标、方位角、雷达波速、Z 域（深度/伪时间）；
  - 一键导出标准 SEG-Y（rev1 / IEEE float32 / 大端），OpendTect 的
    SEG-Y 导入向导可直接加载；
  - 附带独立 Python 工具 tools/radar_dat.py 供批处理与复核。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include "geodevkitradar.h"

#include <QDialog>
#include <QPointer>
#include <QStringList>
#include <QVector>

#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;


class uiGeoDevKitRadarDlg : public QDialog
{
public:
			uiGeoDevKitRadarDlg( QWidget* parent=nullptr );
			~uiGeoDevKitRadarDlg();

    static void		showDlg();

private:
    void		buildUI();
    void		connectSignals();
    void		scanDir();
    void		pickFiles();
    void		refreshList();
    void		showSelected();
    void		makePreview( const GeoDevRadarInfo&,
				     const std::vector<float>& );
    void		exportOne();
    void		exportAll();
    void		openOutDir();
    void		inspectSEGY();
    void		writeSurvey();
    void		writeSurveyAuto( const QString& root );
    bool		runWriteSurvey( int mode, int zmode,
					const QString& prefix,
					bool silent, const QString& reportdir );
    void		log( const QString& );
    bool		exportFile( int idx, const QString& outdir,
				    GeoDevRadarSegyPar& );
    QString		safeName( const QString& relpath ) const;
    QString		asciiLabel( const QString& relpath, int idx ) const;

    QListWidget*	list_		= nullptr;
    QLabel*		infolbl_	= nullptr;
    QLabel*		imglbl_		= nullptr;
    QLineEdit*		outdir_		= nullptr;
    QDoubleSpinBox*	dxfld_		= nullptr;
    QDoubleSpinBox*	velfld_		= nullptr;
    QDoubleSpinBox*	x0fld_		= nullptr;
    QDoubleSpinBox*	y0fld_		= nullptr;
    QDoubleSpinBox*	azfld_		= nullptr;
    QComboBox*		zmodefld_	= nullptr;
    QComboBox*		volmodefld_	= nullptr;
    QComboBox*		volzfld_	= nullptr;
    QLineEdit*		volname_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QProgressBar*	prog_		= nullptr;
    QPushButton*	allbtn_		= nullptr;
    QPushButton*	onebtn_		= nullptr;
    QPushButton*	writebtn_	= nullptr;

    QString		rootdir_;
    QStringList		files_;
    QVector<GeoDevRadarInfo> infos_;
    GeoDevRadarReader	reader_;
    bool		silent_		= false;  // 自动验收时不弹消息框
};

#endif
