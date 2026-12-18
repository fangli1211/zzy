#ifndef uigeodevkitlelmodel_h
#define uigeodevkitlelmodel_h
/*+
________________________________________________________________________

 层状速度模型“画图建模”对话框（OpendTect 原生 Qt）。

 用户在画布上选层、逐列拖动画层界面（可阶梯），编辑每层速度/密度，
 增删倾斜断层并调整断距/倾角，定义震源位置与等间距排布，撤销/重做，
 导出 vp/rho f32、Fomo sx/sz 与 PNG，或一键应用到 Fomo 正演。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>

#include <functional>
#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QWidget;

namespace GeoDevLel { class Model; }


class uiGeoDevKitVelModelDlg : public QDialog
{
public:
			uiGeoDevKitVelModelDlg( QWidget* parent=nullptr );
			~uiGeoDevKitVelModelDlg();

    static void		showDlg();

    /*! 操作手册分步 demo：选层画阶梯界面→调断层→布震源→应用/导出，逐步抓图 */
    void		runDemoSteps( const QString& dir );
    /*! §4 正演 demo：程序化画一个分层模型并同步应用回 Fomo（不抓图） */
    void		applyDemoModel();

    /*! 打开时使用的网格；画图后由 apply 回调回传 */
    void		setGrid( int nx, int nz, double dx, double dz );
    /*! 从外部 f32 网格初始化分层 */
    bool		loadGrid( const std::vector<float>& vp, int nx, int nz );
    /*! 仅当设置了回调才显示“应用到正演”按钮 */
    void		setApplyCallback(
			std::function<void(const std::vector<float>&,
					   const std::vector<float>&,
					   const std::vector<float>&,
					   int,int,double,
					   const QVector<int>&,const QVector<int>&)> cb );

private:
    void		buildUI();
    void		log( const QString& );
    void		refreshLayers();
    void		refreshFaults();
    void		refreshFaultsLabelOnly();
    void		refreshSources();
    void		refreshInfo();
    void		onLayerSelected();
    void		onVelocityChanged();
    void		onShearChanged();
    void		onDensityChanged();
    void		recalcDensity();
    void		recalcShear();
    void		addLayer();
    void		removeLayer();
    void		moveLayer( int dir );
    void		flattenBoundary();
    void		smoothBoundary();
    void		addFault();
    void		removeFault();
    void		onFaultSelected();
    void		onFaultChanged();
    void		onSourceSelected();
    void		onSourceChanged();
    void		addSource();
    void		removeSource();
    void		makeSourceArray();
    void		exportSources();
    void		undo();
    void		redo();
    void		resetExample();
    void		importF32();
    void		exportF32();
    void		exportPNG();
    void		applyToForward();

    GeoDevLel::Model*	model_		= nullptr;
    QWidget*		canvas_		= nullptr;
    QListWidget*	layers_		= nullptr;
    QListWidget*	faults_		= nullptr;
    QListWidget*	sources_	= nullptr;
    QSpinBox*		nxsp_		= nullptr;
    QSpinBox*		nzsp_		= nullptr;
    QDoubleSpinBox*	dxsp_		= nullptr;
    QDoubleSpinBox*	dzsp_		= nullptr;
    QDoubleSpinBox*	velsp_		= nullptr;
    QDoubleSpinBox*	vsp_		= nullptr;
    QDoubleSpinBox*	rhosp_		= nullptr;
    QSpinBox*		flatsp_		= nullptr;
    QSpinBox*		nlaysp_		= nullptr;
    QSpinBox*		faultcolsp_	= nullptr;
    QDoubleSpinBox*	faultthrowsp_	= nullptr;
    QDoubleSpinBox*	faultdipsp_	= nullptr;
    QCheckBox*		faultmode_	= nullptr;
    QSpinBox*		sourcecolsp_	= nullptr;
    QSpinBox*		sourcerowsp_	= nullptr;
    QSpinBox*		nsrcsp_		= nullptr;
    QSpinBox*		srcstartsp_	= nullptr;
    QSpinBox*		srcendsp_	= nullptr;
    QLabel*		infolbl_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QPushButton*	applybtn_	= nullptr;

    std::function<void(const std::vector<float>&,const std::vector<float>&,
		       const std::vector<float>&,int,int,double,
		       const QVector<int>&,const QVector<int>&)> applycb_;

    friend class	VelCanvas;
};

#endif
