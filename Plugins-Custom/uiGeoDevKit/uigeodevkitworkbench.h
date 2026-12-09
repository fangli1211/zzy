#ifndef uigeodevkitworkbench_h
#define uigeodevkitworkbench_h
/*+
________________________________________________________________________

 地震解释工作台（寺河工作台界面的 OpendTect 原生实现）

 参考界面：E:\AI\workbuddy\2026-11-30-19-44-29\unpacked
   - 顶部模块标签：DWT-U-Net 属性识别 / 数据体浏览
   - 工具栏：打开流程、打开数据、保存（流程/数据/图像/模型/指标）、
             查看数据、运行完整流程
   - 左侧：项目数据（导入 SEG-Y / 载入本地示例 / 合成体演示）、
           流程子模块（8 类节点）、项目信息
   - 中间：视图（原始体 / 小波重构体 / 属性 / 预测）、流程画布、
           评价面板、U-Net 训练预测面板、计算日志
   - 右侧：模块参数检查器
   - 对话框：计算环境（MATLAB 路径、组件状态、环境检查）

 实现边界：
   - 界面与数据流在 C++/Qt 中原生实现，不依赖 Electron / Python 后端；
   - 计算后端二选一（工具栏「计算后端」）：
       * C++ 原生：GeoDevMODWT1D 做小波重构，GeoDevONNXSession 做 U-Net；
       * MATLAB 引擎：GeoDevMatlabBridge 调本机 matlab -batch，
         执行 share/GeoDevKit/matlab 下的 modwt / semanticseg 脚本。
     两者同参数、同输入、同输出缓冲区，MATLAB 不可用时自动回退 C++；
   - 真实权重为甲方资产：ONNX 版 sihe_unet_real.onnx、MATLAB 版
     sihe_unet_real.mat，均不入库，随部署手工放置。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include "multiid.h"

#include <QDialog>
#include <QMap>
#include <QString>
#include <QVector>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTabWidget;
class QVBoxLayout;
class QWidget;
class QImage;
class QListWidgetItem;


struct WBVolume
{
    QString	name;
    MultiID	mid;
};


struct WBNode
{
    QString			type;
    QMap<QString,QString>	params;
};


class uiGeoDevKitWorkbenchDlg : public QDialog
{
public:
			uiGeoDevKitWorkbenchDlg( QWidget* parent=nullptr );
			~uiGeoDevKitWorkbenchDlg();

    static void		showWorkbench();

private:
    //---- UI construction -------------------------------------------------
    void		buildMainUI();
    QWidget*	buildFlowPage();
    QWidget*	buildBrowserPage();
    QWidget*	buildNodeInspector();
    void		connectSignals();
    void		refreshVolumeList();

    //---- data ------------------------------------------------------------
    void		pickVolume();
    void		loadVolume();
    void		loadDemo();
    void		loadRealSiheData();
    void		loadSegyHint();
    void		updateDataMeta();

    //---- flow ------------------------------------------------------------
    void		addNode( const QString& type );
    void		removeNode();
    void		refreshFlowList();
    void		moveNode( int delta );
    void		selectNode( int row );
    void		renderInspector();
    void		runNode( int row );
    void		runAll();
    void		runWavelet();
    void		runAttributes();
    void		runUnet();
    void		runPosterior();
    void		runConfusion();
    void		runTraining( bool start );
    void		importProbability();
    void		importTruth();
    void		importAttributeImage();
    void		clearTruth();
    void		loadEvaluationDemo();
    void		makeDemoTruth();	// 只补标签，不覆盖概率图

    //---- view ------------------------------------------------------------
    void		renderView();
    void		renderSectionInline();
    void		renderSectionXline();
    void		renderPlan();
    void		renderPseudo3D();
    void		renderGrid();
    void		resetView();
    QImage		currentImage() const;
    static QImage	gridImage( const std::vector<float>& grid,int w,int h,
				   float mn,float mx,const QString& palette,
				   bool clip );

    //---- compute backend (C++ native vs MATLAB engine) -------------------
    void		restoreBackend();
    void		setBackend( int idx );
    void		saveBackend();
    QString		matlabExe() const;
    QString		matlabModel() const;
    QString		matlabScriptDir() const;
    QString		backendName() const;
    void		gatherTraces( std::vector<float>& tr,int ns ) const;
    bool		runWaveletMatlab( const std::vector<float>& traces,int ns,
				const QString& basis,int level,const bool* mask,
				QString& used );
    bool		runUnetMatlab( const std::vector<float>& img,int w,int h,
			       std::vector<float>& faultprob );

    //---- output ----------------------------------------------------------
    void		openFlow();
    void		saveFlow();
    void		saveData();
    void		saveImage();
    void		saveModel();
    void		saveMetrics();
    void		writeRealReport();
    void		showEnvironment();
    void		logMsg( const QString& msg );
    void		setStatus( const QString& msg );

    //---- state -----------------------------------------------------------
    QTabBar*		modtab_		= nullptr;
    QStackedWidget*	pages_		= nullptr;
    QWidget*		flowpage_	= nullptr;
    QWidget*		browserpage_	= nullptr;

    QComboBox*		volcombo_	= nullptr;
    QVector<WBVolume>	vols_;
    MultiID		curmid_;
    QListWidget*	dataList_	= nullptr;
    QLabel*		datameta_	= nullptr;
    QLabel*		projmeta_	= nullptr;
    QLabel*		flowhint_	= nullptr;
    QListWidget*	flowlist_	= nullptr;
    QWidget*		inspector_	= nullptr;
    QVBoxLayout*	inspectorlay_	= nullptr;
    QTabWidget*		viewtabs_	= nullptr;
    QGraphicsView*	gview_		= nullptr;
    QGraphicsScene*	gscene_		= nullptr;
    QComboBox*		srccombo_	= nullptr;
    QComboBox*		palettecombo_	= nullptr;
    QComboBox*		rangecombo_	= nullptr;
    QSpinBox*		samplespin_	= nullptr;
    QDoubleSpinBox*	thrspin_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QLabel*		statuslbl_	= nullptr;
    QLineEdit*		matlabpath_	= nullptr;
    QPushButton*	runbtn_		= nullptr;

    // 计算后端：0 = C++ 原生（MODWT + ONNX），1 = MATLAB 引擎（modwt +
    // semanticseg）。选择持久化在 %APPDATA%/OpendTect/GeoDevKit.ini。
    QComboBox*		backendcombo_	= nullptr;
    int			backend_	= 0;
    QString		matlabexe_;
    QString		matlabmodel_;
    bool		busy_		= false;

    std::vector<float>	orig_;
    std::vector<float>	proc_;
    std::vector<float>	attr_;
    bool		attrfromfile_	= false;  // attr_ came from an imported PNG
    std::vector<float>	prob_;
    std::vector<float>	truth_;
    std::vector<float>	realtraces_;   // 真实 SEG-Y 道：每点一条完整道
    int			gridw_		= 240;
    int			gridh_		= 208;
    int			nsamp_		= 0;
    int			sampleidx_	= 0;
    float		datamin_	= 0.f;
    float		datamax_	= 1.f;

    QVector<WBNode>	nodes_;
    int			selnode_	= -1;
    QString		viewkind_	= QStringLiteral("section");
    QString		datasource_	= QStringLiteral("original");
    bool		hasprob_	= false;
    bool		hastruth_	= false;
    bool		truthisdemo_	= false;  // 指标口径：演示标签不可当真实精度
    QMap<QString,QString> metrics_;
};

#endif
