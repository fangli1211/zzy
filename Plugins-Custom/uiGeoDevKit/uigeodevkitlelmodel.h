#ifndef uigeodevkitlelmodel_h
#define uigeodevkitlelmodel_h
/*+
________________________________________________________________________

 层状速度模型“画图建模”对话框（OpendTect 原生 Qt）。

 用户在画布上选层、逐列拖动画层界面（可阶梯），编辑每层速度/密度，
 增删断层并调整断距（错断距离），撤销/重做，导出 vp/rho f32 与 PNG，
 或一键应用到 Fomo 正演。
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

    /*! 打开时使用的网格；画图后由 apply 回调回传 */
    void		setGrid( int nx, int nz, double dx, double dz );
    /*! 从外部 f32 网格初始化分层 */
    bool		loadGrid( const std::vector<float>& vp, int nx, int nz );
    /*! 仅当设置了回调才显示“应用到正演”按钮 */
    void		setApplyCallback(
			std::function<void(const std::vector<float>&,
					   const std::vector<float>&,
					   int,int,double)> cb );

private:
    void		buildUI();
    void		log( const QString& );
    void		refreshLayers();
    void		refreshFaults();
    void		refreshFaultsLabelOnly();
    void		refreshInfo();
    void		onLayerSelected();
    void		onVelocityChanged();
    void		onDensityChanged();
    void		recalcDensity();
    void		addLayer();
    void		removeLayer();
    void		moveLayer( int dir );
    void		flattenBoundary();
    void		smoothBoundary();
    void		addFault();
    void		removeFault();
    void		onFaultSelected();
    void		onFaultChanged();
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
    QSpinBox*		nxsp_		= nullptr;
    QSpinBox*		nzsp_		= nullptr;
    QDoubleSpinBox*	dxsp_		= nullptr;
    QDoubleSpinBox*	dzsp_		= nullptr;
    QDoubleSpinBox*	velsp_		= nullptr;
    QDoubleSpinBox*	rhosp_		= nullptr;
    QSpinBox*		flatsp_		= nullptr;
    QSpinBox*		nlaysp_		= nullptr;
    QSpinBox*		faultcolsp_	= nullptr;
    QDoubleSpinBox*	faultthrowsp_	= nullptr;
    QCheckBox*		faultmode_	= nullptr;
    QLabel*		infolbl_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QPushButton*	applybtn_	= nullptr;

    std::function<void(const std::vector<float>&,const std::vector<float>&,
		       int,int,double)> applycb_;

    friend class	VelCanvas;
};

#endif
