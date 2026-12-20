#ifndef uigeodevkitworkbench_h
#define uigeodevkitworkbench_h
/*+
________________________________________________________________________

 地震解释工作台（OpendTect 原生实现）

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
#include <QStringList>
#include <QVector>

#include <cstddef>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSlider;
class QGraphicsScene;
class QGraphicsView;
class QJsonObject;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QResizeEvent;
class QScrollArea;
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
    // 视图页签顺序：对齐参考软件九页签
    // 流程图 / 剖面 / 平面 / 三维 / 属性 / U-Net / 预测 / 评价 / 日志。
    // 保留 TabUnet=5 与历史一致；TabEval 由 4 变为 7，调用处均用符号常量。
    enum ViewTab {
	TabFlow=0, TabSection=1, TabPlan=2, TabThree=3,
	TabAttr=4, TabUnet=5, TabPred=6, TabEval=7, TabLog=8
    };

    //---- UI construction -------------------------------------------------
    void		buildMainUI();
    static QString	flowCardStyle( const QString& accent, bool selected,
				       const QString& status );
    QWidget*	buildFlowPage();
    void		refreshFlowPage();
    QWidget*	buildBrowserPage();
    QWidget*	buildNodeInspector();
    QWidget*	buildUnetPage();
    QWidget*	buildAttrPage();	// 属性页：对齐原软件 attribute-panel
    QWidget*	buildPredPage();	// 预测页：对齐原软件 prediction-panel
    QWidget*	buildLogPage();		// 日志页：对齐原软件 log-panel
    void		refreshAttrPage();
    void		refreshPredPage();
    void		exportPredPNG();
    void		evaluateExistingProbability(); // 评价已有概率（不重跑 U-Net）
    QWidget*	buildEvalPage();	// 评价页：对齐原软件 evaluation-panel
    void		refreshEvaluationPage();
    void		drawEvalProbability();
    void		drawEvalHistogram();
    void		drawEvalReliability();
    void		drawEvalConfusion();
    void		exportEvalCSV();
    void		exportEvalPNG();
    float		evalThreshold() const;
    void		setEvalMode( int mode );
    void		connectSignals();
    void		refreshVolumeList();

    //---- data ------------------------------------------------------------
    void		pickVolume();
    void		importSegy();
    void		importSegyFile( const QString& fn,
					int inlbyte=189, int crlbyte=193 );
    void		openSwdata();
    void		openSwdataFile( const QString& fn );
    void		restoreReferenceFlow( const QJsonObject& flow );
    void		loadVolume();
    void		loadDemo();
    void		loadBuiltinSample();	// 内置预测样例：属性 PNG + 标签 PNG
    void		loadRealSiheData();
    void		loadSegyHint();
    void		importHorizon();
    void		importHorizonFile( const QString& fn );
    void		previewHorizonSection();
    void		viewAttribute();
    void		viewPrediction();
    void		viewEvaluation();
    void		updateSlicesFromFull();
    void		applyTimeSample( int idx );
    void		updateDataMeta();

    //---- flow ------------------------------------------------------------
    void		addNode( const QString& type );
    void		removeNode();
    void		pushFlowUndo();		// 参数/节点变更前保存快照
    void		undoFlowEdit();
    void		refreshFlowList();
    void		setNodeRunStatus( int row, const QString& status );
    void		clearNodeRunStatuses();
    QString		nodeName( const QString& type ) const;
    QString		nodeSummary( const WBNode& n ) const;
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
    void		runTrainingCpp();
    void		runTrainingPython();
    void		importProbability();
    void		importTruth();
    void		importAttributeImage();
    void		chooseUnetFolder( bool images );
    void		refreshUnetPairs();
    void		importUnetModel();
    void		clearTruth();
    void		loadEvaluationDemo();
    void		makeDemoTruth();	// 只补标签，不覆盖概率图

    //---- view ------------------------------------------------------------
    bool		eventFilter( QObject*, QEvent* ) override;
    void		resizeEvent( QResizeEvent* ) override;
    void		fitGraphicsArea();
    void		attachGraphicsView();
    void		renderView();
    void		setAmplitudePanelOpen( bool open );
    void		refreshAmplitudePanel();
    void		drawAmplitudeHistogram();
    void		currentAmplitudeRange( float& lo, float& hi ) const;
    const std::vector<float>* amplitudeSource() const;
    void		refreshSourceButtons();
    void		renderSection( bool inlineview );
    void		renderSectionInline();
    void		renderSectionXline();
    void		renderPlan();
    void		renderOrtho3D();
    void		renderGrid();
    void		resetView();
    QImage		currentImage() const;
    static QImage	gridImage( const std::vector<float>& grid,int w,int h,
				   float mn,float mx,const QString& palette,
				   bool clip );
    static QRgb		amplitudeColor( float v, const QString& palette,
					bool reverse=false );
    static float	amplitudeClip( const std::vector<float>& data,
				       double percentile );

    //---- compute backend (C++ native vs MATLAB engine) -------------------
    void		restoreBackend();
    void		setBackend( int idx );
    void		saveBackend();
    QString		matlabExe() const;
    QString		matlabModel() const;
    QString		matlabScriptDir() const;
    QString		pythonExe() const;
    QString		pythonScriptDir() const;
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
    void		saveSwdata();
    void		saveImage();
    void		export3DImage();	// 三维页「导出 PNG」：导出正交切片画布
    void		saveModel();
    void		saveMetrics();
    void		writeRealReport();
    void		showEnvironment();
    void		logMsg( const QString& msg );
    void		setStatus( const QString& msg );
    // 训练进行中的按钮状态与状态行（对齐参考软件：顶部「正在计算...」，
    // 按钮行禁用开始训练/启用停止训练，状态行绿色「运行中 启动 <引擎>」）
    void		setTrainBusyUI( bool busy );
    QString		trainRunningText( const QString& detail ) const;

    //---- state -----------------------------------------------------------
    QTabBar*		modtab_		= nullptr;
    QStackedWidget*	pages_		= nullptr;
    QWidget*		flowpage_	= nullptr;
    QWidget*		flowcards_	= nullptr;
    QLabel*		flowcountlbl_	= nullptr;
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
    // 三维正交切片：轨道视角（拖动旋转 / 滚轮缩放）与纹理缓存。
    double		viewyaw_	= -20.;
    double		viewpitch_	= 25.;
    double		viewzoom_	= 1.;
    bool		viewdrag_	= false;
    QPoint		viewlast_;
    QImage		texinline_, texcross_, textime_;
    int			texversion_	= 0;
    int			texsi_		= -1;
    int			texsx_		= -1;
    int			texst_		= -1;
    QString		texdatasource_;
    QString		lastwaveletbasis_;
    QString		lastwaveletlabel_;
    QComboBox*		srccombo_	= nullptr;
    QWidget*		src3drow_	= nullptr;   // 三维页旧源按钮行：改用共用工具栏后隐藏
    QWidget*		hdr3_		= nullptr;   // 三维页深色标题条（导出 PNG）
    QLabel*		hdr3name_	= nullptr;   // 三维页深色标题条的数据体名
    QWidget*		sectoolbar_	= nullptr;   // 剖面/平面/三维页共用的四行工具栏容器，随页签挂载
    // 剖面页顶部：原软件式「原始体 / 小波重构体」切换与元信息标签。
    QPushButton*	srcsecoriginal_	= nullptr;
    QPushButton*	srcsecprocessed_= nullptr;
    QLabel*		srcnamedisplay_	= nullptr;   // 源按钮行右侧：当前数据体名
    QLabel*		horizonnamelbl_	= nullptr;   // 「显示层位 — 尚未导入层位」
    QLabel*		gridinfolbl_	= nullptr;   // 「241 × 215 × 101 · 1 ms」
    QLabel*		ampreadoutlbl_	= nullptr;   // 「振幅 … · 归一化 …」
    // 原软件右侧 amplitudePanel：图形区旁边内嵌，不是独立对话框。
    QWidget*		visualarea_	= nullptr;   // gview_ + amppanel_ 的横向容器
    QWidget*		amppanel_	= nullptr;
    QScrollArea*	ampscroll_	= nullptr;   // 等高滚动容器：面板内容超出时内部拖动
    QPushButton*	ampbtn_		= nullptr;   // 工具栏可切换按钮
    QComboBox*		amppercentile_	= nullptr; // 95 / 98 / 99 / 100
    QComboBox*		ampunits_	= nullptr;      // 归一化 ±1 / 原始振幅
    QDoubleSpinBox*	ampmin_		= nullptr;
    QDoubleSpinBox*	ampmax_		= nullptr;
    QSlider*		ampgainslider_	= nullptr;
    QLabel*		ampgainlbl_	= nullptr;
    QCheckBox*		reversepal_	= nullptr;
    QLabel*		amppanelswatch_	= nullptr;
    QLabel*		amphistlbl_	= nullptr;
    QLabel*		ampstatslbl_	= nullptr;
    QLabel*		amperrorlbl_	= nullptr;
    const std::vector<float>* ampsrc_ = nullptr;
    std::size_t		ampstatscount_	= 0;
    std::vector<float>	ampsample_;
    double		ampminval_	= 0.;
    double		ampmaxval_	= 1.;
    double		amprms_		= 0.;
    double		ampabs_		= 1.;
    double		ampmanuallo_	= -1.;
    double		ampmanualhi_	= 1.;
    QPushButton*	src3doriginal_	= nullptr;
    QPushButton*	src3dprocessed_	= nullptr;
    QLabel*		src3dtitle_	= nullptr;
    QComboBox*		secdir_		= nullptr;   // 剖面方向：Inline / Crossline
    QComboBox*		palettecombo_	= nullptr;
    QComboBox*		rangecombo_	= nullptr;
    QSlider*		ilslider_	= nullptr;
    QSlider*		xlslider_	= nullptr;
    QSlider*		timeslider_	= nullptr;
    QLabel*		illabel_	= nullptr;
    QLabel*		xllabel_	= nullptr;
    QLabel*		timelabel_	= nullptr;
    QCheckBox*		showhorizon_	= nullptr;
    QLabel*		ampstatus_	= nullptr;
    QSpinBox*		samplespin_	= nullptr;
    int			slicei_		= 0;        // Inline 索引
    int			slicex_		= 0;        // Crossline 索引
    double		ampgain_	= 1.0;
    QDoubleSpinBox*	thrspin_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QLabel*		statuslbl_	= nullptr;
    QLabel*		srcinfo_	= nullptr;   // 数据体导入面板底部道头匹配说明
    QString		srcinfoText_;
    QLabel*		evalinfo_	= nullptr;   // 评价页指标摘要（兼容旧调用）
    // 评价页（对齐原软件 evaluation-panel）
    QWidget*	evalpage_	= nullptr;
    QPushButton*	evalmodepost_	= nullptr;   // 后验概率模式
    QPushButton*	evalmodeconf_	= nullptr;   // 混淆矩阵模式
    QPushButton*	evalexportcsv_	= nullptr;
    QPushButton*	evalexportpng_	= nullptr;
    QComboBox*	evalsrccombo_	= nullptr;   // U-Net 模型 / 导入概率矩阵 / 合成演示数据
    QComboBox*	evaldisplay_	= nullptr;   // 可靠性分级 / 连续概率
    QSlider*	evalthrslider_	= nullptr;
    QLabel*		evalthrval_	= nullptr;
    QLabel*		evalthrlbl_	= nullptr;
    QLabel*		evalstatus_	= nullptr;   // 待计算 / 已计算 · 时间
    QLabel*		evalsummary_	= nullptr;   // 属性 / 概率 / 标签 三行摘要
    QLabel*		evaldataset_	= nullptr;
    QLabel*		evalmethod_	= nullptr;
    QLabel*		evalcounts_	= nullptr;
    QLabel*		evalchartprob_	= nullptr;   // 概率网格 / 分级图
    QLabel*		evalcharthist_	= nullptr;   // 直方图 / 可靠性占比
    QLabel*		evalchartconf_	= nullptr;   // 混淆矩阵图
    QWidget*	evalcontent_	= nullptr;
    QWidget*	evalempty_	= nullptr;
    QWidget*	evalpostcharts_	= nullptr;
    QWidget*	evalconfchart_	= nullptr;
    int			evalmode_	= 0;	    // 0=后验概率 1=混淆矩阵
    QMap<QString,double> evalstats_;	    // 原软件口径的统计量
    QVector<QLabel*>	evalmetricvals_;    // 6 个指标卡片数值
    QVector<QLabel*>	evalcountvals_;	    // 4 个 TP/FN/FP/TN 卡片数值
    QPushButton*	inspdelete_	= nullptr;   // 参数面板顶部「删除此模块」
    QPushButton*	inspundo_	= nullptr;   // 参数面板顶部「撤销编辑」
    QLabel*		unetstatus_	= nullptr;   // U-Net 训练与预测页状态
    // U-Net 训练页按钮（保存指针，按训练状态切换可用性）
    QPushButton*	unettrainbtn_	= nullptr;
    QPushButton*	unetstopbtn_	= nullptr;
    QPushButton*	unetpredbtn_	= nullptr;
    QPushButton*	unetlookbtn_	= nullptr;
    QPushButton*	unetevalpbtn_	= nullptr;
    QPushButton*	unetsavebtn_	= nullptr;
    QPushButton*	unetimpbtn_	= nullptr;
    QLabel*		unetpairinfo_	= nullptr;
    QLabel*		unetdatainfo_	= nullptr;
    QLabel*		unetlabelinfo_	= nullptr;
    QLabel*		unetpredinfo_	= nullptr;
    QListWidget*	unetpairlist_	= nullptr;
    // 训练完成统计卡（对齐原软件 training-stats）
    QLabel*		traintotalval_	= nullptr;   // 训练样本
    QLabel*		trainvalval_	= nullptr;   // 验证样本
    QLabel*		trainlossval_	= nullptr;   // 最终训练损失
    QLabel*		trainvallossval_= nullptr;   // 验证损失
    QString		trainstatstext_;             // 训练统计文本（供报告/导出）

    // 属性页（对齐原软件 attribute-panel）
    QLabel*		attrview_	= nullptr;   // 属性图显示
    QLabel*		attrviewinfo_	= nullptr;   // 属性页元信息
    QComboBox*	attrpalcombo_	= nullptr;   // 属性页色标
    // 预测页（对齐原软件 prediction-panel）
    QLabel*		predview_	= nullptr;   // 断层概率图显示
    QLabel*		predviewinfo_	= nullptr;   // 预测页元信息
    QLabel*		predviewstatus_	= nullptr;   // 预测页状态
    QSlider*	predthrslider_	= nullptr;   // 预测页阈值滑块
    QLabel*		predthrval_	= nullptr;   // 阈值数值
    QComboBox*	predpalcombo_	= nullptr;   // 断层概率色标
    // 日志页（对齐原软件 log-panel）
    QPlainTextEdit* logpagefld_	= nullptr;   // 日志页独立文本视图
    QString		unetimdir_;
    QString		unetlabdir_;
    QStringList		unetimages_;
    QStringList		unetlabels_;
    QString		usermodel_;		    // 用户导入的 ONNX / MATLAB 权重
    QLineEdit*		matlabpath_	= nullptr;
    QPushButton*	runbtn_		= nullptr;

    // 计算后端：0 = C++ 原生（MODWT + ONNX），1 = MATLAB 引擎（modwt +
    // semanticseg）。选择持久化在 %APPDATA%/OpendTect/GeoDevKit.ini。
    QComboBox*		backendcombo_	= nullptr;
    int			backend_	= 0;
    QString		matlabexe_;
    QString		matlabmodel_;
    bool		busy_		= false;
    bool		training_	= false;   // 训练正在进行（MATLAB 或 C++）
    bool		trainabort_	= false;   // 「停止训练」请求
    QComboBox*		trainenginecombo_	= nullptr;  // 0 = C++ 原生, 1 = MATLAB
    bool		traincppabort_	= false;   // C++ 训练的中断请求

    std::vector<float>	orig_;
    std::vector<float>	proc_;
    std::vector<float>	attr_;
    bool		attrfromfile_	= false;  // attr_ came from an imported PNG
    int			attrimgw_	= 0;      // 导入属性图的原始尺寸
    int			attrimgh_	= 0;
    std::vector<float>	prob_;
    int			probw_		= 0;      // 预测图尺寸（可独立于地震网格）
    int			probh_		= 0;
    std::vector<float>	truth_;
    std::vector<float>	realtraces_;   // 真实 SEG-Y 道：每点一条完整道
    std::vector<float>	volumefull_;   // .swdata 完整原始体（道主序：道×采样）
    std::vector<float>	processedfull_; // .swdata 完整重构体
    std::vector<double>	horizon_;      // .swdata 层位时间，nx×ni（索引 i*nx+x）
    QString		horizonname_;
    QVector<double>	il_,xl_;       // .swdata inline / crossline 号
    double		dt_		= 1.0;
    double		t0_		= 0.0;
    int			gridw_		= 240;
    int			gridh_		= 208;
    int			nsamp_		= 0;
    int			sampleidx_	= 0;
    float		datamin_	= 0.f;
    float		datamax_	= 1.f;

    QVector<WBNode>	nodes_;
    QVector<QString>	nodestatus_;	// 流程图卡片右侧状态：计算中 / 执行完成
    int			selnode_	= -1;
    bool		node_running_	= false; // 防止计算中重复触发同一节点
    QVector<QVector<WBNode> > flowundo_;   // 「撤销编辑」快照栈
    QVector<int>	flowundosel_;
    QString		horizoninfo_;	    // 层位导入统计，显示在参数面板
    QString		viewkind_	= QStringLiteral("section");
    QString		datasource_	= QStringLiteral("original");
    bool		hasprob_	= false;
    bool		hastruth_	= false;
    bool		truthisdemo_	= false;  // 指标口径：演示标签不可当真实精度
    QMap<QString,QString> metrics_;
};

#endif
