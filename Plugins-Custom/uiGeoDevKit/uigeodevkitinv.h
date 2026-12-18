#ifndef uigeodevkitinv_h
#define uigeodevkitinv_h
/*+
________________________________________________________________________

 叠后地震反演向导（按《OpendTect 软件反演部分》流程）

 四个分区（与文档流程一一对应）：
   ① 井震标定与子波提取：选井 + 选三维时间域地震体，设置子波长度、
      时移搜索范围、正则化阻尼，提取复合子波并输出时深关系 / 合成
      记录 / 相关系数 / 主频；
   ② 井控低频模型：井剖面 ln(AI)、Vp/Vs 平滑 + 反距离加权插值；
   ③ 反演计算：稀疏脉冲 FISTA（或频域 Wiener），输出 P 波阻抗与
      Vp/Vs 比值体，并给出井点相关系数与相对 RMSE；
   ④ 成果输出：写入当前工区 CBVS 时间域体（AI / VpVs 两个数据集）、
      导出 f32 / 剖面 PNG / 标定图 / 文本报告。

 自动验收：OD_GEODEVKIT_INV=1 启动自动弹窗；
  OD_GEODEVKIT_INV_AUTO=<目录> 自动跑完整流程并写 inv_result.txt。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"
#include "geodevkitinv.h"

#include <QDialog>
#include <QImage>
#include <QString>
#include <QStringList>

#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGraphicsPixmapItem;
class QGraphicsScene;
class QGraphicsView;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;


class uiGeoDevKitInvDlg : public QDialog
{
public:
			uiGeoDevKitInvDlg( QWidget* parent=nullptr );
			~uiGeoDevKitInvDlg();

    static void		showDlg();

private:
    void		buildUI();
    void		refreshLists();
    void		onSeismicChanged();
    void		updateAlgVisibility();
    void		logMsg( const QString& );
    void		runTie();
    void		runLowFreq();
    void		runInversion();
    void		writeToSurvey();
    void		exportResults( bool interactive );
    void		updatePreview();
    void		runAuto( const QString& dir );
    void		runDemoSteps( const QString& dir );

    QString		currentSeisKey() const;
    QString		currentWellName() const;
    bool		gridFromFields( GeoDevInv::Grid3D& grid, QString& err ) const;

    QImage		renderSection( const GeoDevInv::Grid3D& grid,
				       const std::vector<float>& data ) const;
    QImage		renderTie() const;

    // left panel widgets
    QComboBox*		wellcombo_	= nullptr;
    QComboBox*		seicombo_	= nullptr;
    QSpinBox*		wlenfld_	= nullptr;
    QSpinBox*		maxlagfld_	= nullptr;
    QDoubleSpinBox*	dampfld_	= nullptr;
    QDoubleSpinBox*	smoothfld_	= nullptr;
    QDoubleSpinBox*	idwfld_		= nullptr;
    QDoubleSpinBox*	noisefld_	= nullptr;
    QSpinBox*		niterfld_	= nullptr;
    QLineEdit*		inlrngfld_	= nullptr;
    QLineEdit*		crlrngfld_	= nullptr;
    QLineEdit*		trngfld_	= nullptr;
    QLineEdit*		prefixfld_	= nullptr;
    QLabel*		tielbl_		= nullptr;
    QLabel*		lflbl_		= nullptr;
    QLabel*		invlbl_		= nullptr;
    QLabel*		writelbl_	= nullptr;

    // 反演算法选择与 BLI（LTrace Acoustic 复刻）参数
    QComboBox*		algcombo_	= nullptr;
    QComboBox*		trendcombo_	= nullptr;
    QComboBox*		trendcubecombo_	= nullptr;
    QComboBox*		wavcombo_	= nullptr;
    QDoubleSpinBox*	aistdfld_	= nullptr;
    QDoubleSpinBox*	corrdistfld_	= nullptr;
    QDoubleSpinBox*	noisepctfld_	= nullptr;
    QDoubleSpinBox*	cutofffld_	= nullptr;
    QCheckBox*		filterchk_	= nullptr;
    QCheckBox*		preservechk_	= nullptr;
    QCheckBox*		outipchk_	= nullptr;
    QCheckBox*		outreschk_	= nullptr;
    QCheckBox*		outsynchk_	= nullptr;
    QCheckBox*		outrelchk_	= nullptr;

    // 地质统计学反演（StatMod 风格）参数
    QDoubleSpinBox*	gs_vrange_	= nullptr;
    QDoubleSpinBox*	gs_ilrange_	= nullptr;
    QDoubleSpinBox*	gs_crlrange_	= nullptr;
    QDoubleSpinBox*	gs_expf_	= nullptr;
    QDoubleSpinBox*	gs_nugget_	= nullptr;
    QSpinBox*		gs_nreal_	= nullptr;
    QSpinBox*		gs_seed_	= nullptr;
    QDoubleSpinBox*	gs_cutoff_	= nullptr;
    QDoubleSpinBox*	gs_top_		= nullptr;
    QDoubleSpinBox*	gs_base_	= nullptr;
    QDoubleSpinBox*	gs_aimin_	= nullptr;
    QDoubleSpinBox*	gs_aimax_	= nullptr;
    QCheckBox*		gs_pdfchk_	= nullptr;
    QCheckBox*		gs_condchk_	= nullptr;
    QCheckBox*		gs_phasechk_	= nullptr;
    QCheckBox*		gs_outpadchk_	= nullptr;
    QDoubleSpinBox*	gs_padtop_	= nullptr;
    QDoubleSpinBox*	gs_padbase_	= nullptr;
    QSpinBox*		gs_pdfiters_	= nullptr;
    QComboBox*		gs_prop_	= nullptr;
    QCheckBox*		gs_mcmcchk_	= nullptr;
    QSpinBox*		gs_mciters_	= nullptr;
    QSpinBox*		gs_mcprop_	= nullptr;
    QDoubleSpinBox*	gs_mct0_	= nullptr;
    QDoubleSpinBox*	gs_mct1_	= nullptr;
    QDoubleSpinBox*	gs_mcstep_	= nullptr;
    QDoubleSpinBox*	gs_mcprior_	= nullptr;
    QDoubleSpinBox*	gs_mcfacies_	= nullptr;
    std::vector<GeoDevInv::GeoStatLayer>	gs_layersOverride_;

    // right panel widgets
    QComboBox*		figcombo_	= nullptr;
    QGraphicsView*	view_		= nullptr;
    QGraphicsScene*	scene_		= nullptr;
    QGraphicsPixmapItem*	pixitem_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QProgressBar*	prog_		= nullptr;
    QPushButton*	runbtn_		= nullptr;

    // 分步截图：左侧各分组与滚动区，用于滚动到对应步骤再抓图
    QScrollArea*	leftscroll_	= nullptr;
    QGroupBox*		grpTie_		= nullptr;
    QGroupBox*		grpLowFreq_	= nullptr;
    QGroupBox*		grpInv_		= nullptr;
    QGroupBox*		grpBLI_		= nullptr;
    QGroupBox*		grpGeoStat_	= nullptr;
    QGroupBox*		grpOut_		= nullptr;

    // state
    std::vector<std::pair<QString,QString>>	seislist_;
    GeoDevInv::WellProfile		tie_;
    GeoDevInv::LowFreqModel		lf_;
    GeoDevInv::InversionResult		res_;
    GeoDevInv::GeoStatResult		geo_;
    GeoDevInv::Grid3D			grid_;
    QString				lastTieReport_;
    QString				lastLfReport_;
    QString				lastInvReport_;
    QString				lastWriteReport_;
    QString				lastExportReport_;
    QString				autoDir_;
    bool				autoMode_	= false;
    bool				busy_		= false;
};

#endif
