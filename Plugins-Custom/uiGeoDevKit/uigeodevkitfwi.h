#ifndef uigeodevkitfwi_h
#define uigeodevkitfwi_h
/*+
________________________________________________________________________

 全波形反演（FWI）向导 —— OpendTect 原生 Qt 对话框

 - 双后端：Python/numpy 伴随状态 FWI（已验证收敛）与
   Madagascar sffwi2d（Cygwin，验证调用链）；
 - 参数：迭代次数、Python 解释器、脚本目录、Madagascar 包装脚本/工作目录、
   结果输出目录；
 - 运行：外部进程 + 实时日志；完成后预览成果 PNG、显示 misfit/RMSE 摘要；
 - 结果可用：把反演速度体 f32 直接写入当前工区的 CBVS 数据集（深度域）；
 - OD_GEODEVKIT_FWI_AUTO=<目录> 时自动运行并截图，便于无人值守验收。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>
#include <QString>

class QComboBox;
class QGraphicsPixmapItem;
class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;


class uiGeoDevKitFWIDlg : public QDialog
{
public:
			uiGeoDevKitFWIDlg( QWidget* parent=nullptr );
			~uiGeoDevKitFWIDlg();

    static void		showDlg();

private:
    void		buildUI();
    void		log( const QString& );
    void		restoreSettings();
    void		saveSettings();
    void		backendChanged();
    void		waveModeChanged();
    void		pickOutputDir();
    void		pickRealData();
    void		loadRealData();
    void		envCheck();
    void		runInversion();
    void		loadResults();
    void		showFigure( int idx );
    void		importToSurvey();

    QComboBox*		backendfld_	= nullptr;
    QComboBox*		wavemodefld_	= nullptr;
    QSpinBox*		niterfld_	= nullptr;
    QLineEdit*		outdirfld_	= nullptr;
    QLineEdit*		pyexefld_	= nullptr;
    QLineEdit*		scriptdirfld_	= nullptr;
    QLineEdit*		wrapperfld_	= nullptr;
    QLineEdit*		madworkdirfld_	= nullptr;
    QLineEdit*		realdatafld_	= nullptr;
    QLabel*		realinfolbl_	= nullptr;
    QLabel*		hintlbl_	= nullptr;

    QGraphicsView*		view_	= nullptr;
    QGraphicsScene*		scene_	= nullptr;
    QGraphicsPixmapItem*	pixitem_= nullptr;
    QComboBox*		figcombo_	= nullptr;
    QLabel*		summarylbl_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QProgressBar*	prog_		= nullptr;
    QPushButton*	runbtn_		= nullptr;
    QPushButton*	importbtn_	= nullptr;

    QString		resultdir_;
    QString		importreport_;
    bool		silentimport_	= false;
    bool		autoMode_	= false;
    bool		busy_		= false;
};

#endif
