#ifndef uigeodevkitlelmodel3d_h
#define uigeodevkitlelmodel3d_h
/*+
________________________________________________________________________

 三维层状速度模型“画图建模”对话框（OpendTect 原生 Qt）。

 左侧编辑网格、层（Vp/Vs/密度）、三维断层（顶列/走向/倾角/断距）、
 震源位置与排列；右侧按 X-Z 或 Y-Z 切片显示模型，选层后在切片上
 拖动即可画层界面（同时作用于该切片对应的三维界面网格）。
 支持撤销/重做、导出 vp/vs/rho f32、震源 .jl、PNG，
 可一键应用到 Fomo 3D 正演。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>
#include <QString>
#include <QVector>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QWidget;

namespace GeoDevLel3D { class Model3D; }


class uiGeoDevKitVelModel3DDlg : public QDialog
{
public:
			uiGeoDevKitVelModel3DDlg( QWidget* parent=nullptr );
			~uiGeoDevKitVelModel3DDlg();

    static void		showDlg();

    /*! 操作手册分步 demo：选层画切片界面→调断层→布震源→应用/导出，逐步抓图 */
    void		runDemoSteps( const QString& dir );
    /*! §4 正演 demo：程序化画一个三维分层模型并同步应用回 Fomo（不抓图） */
    void		applyDemoModel();

    /*! 打开时使用的三维网格 */
    void		setGrid( int nx, int ny, int nz, double dx, double dz );
    /*! 自动验收：修改首层密度与首条断层断距后点击“应用到 Fomo 3D 正演” */
    void		autoApplyProbe( float rho, float thr );
    /*! 仅当设置了回调才显示“应用到正演”按钮 */
    void		setApplyCallback(
			std::function<void(const std::vector<float>&,
					   const std::vector<float>&,
					   const std::vector<float>&,
					   int,int,int,double,
					   const QVector<int>&,
					   const QVector<int>&,
					   const QVector<int>&)> cb );

private:
    void		buildUI();
    void		log( const QString& );
    void		refreshLayers();
    void		refreshFaults();
    void		refreshFaultsLabelOnly();
    void		refreshSources();
    void		refreshInfo();
    void		sliceChanged();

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

    void		onFaultSelected();
    void		onFaultChanged();
    void		addFault();
    void		removeFault();

    void		onSourceSelected();
    void		onSourceChanged();
    void		addSource();
    void		removeSource();
    void		makeSourceLine();
    void		exportSources();

    void		undo();
    void		redo();
    void		resetExample();
    void		exportF32();
    void		exportPNG();
    void		applyToForward();

    GeoDevLel3D::Model3D*	model_		= nullptr;
    QWidget*			canvas_		= nullptr;

    QListWidget*		layers_		= nullptr;
    QListWidget*		faults_		= nullptr;
    QListWidget*		sources_	= nullptr;

    QSpinBox*			nxsp_		= nullptr;
    QSpinBox*			nysp_		= nullptr;
    QSpinBox*			nzsp_		= nullptr;
    QDoubleSpinBox*		dxsp_		= nullptr;
    QDoubleSpinBox*		dzsp_		= nullptr;

    QComboBox*			slicecombo_	= nullptr;
    QSpinBox*			slices_		= nullptr;
    QLabel*			slicelbl_	= nullptr;

    QDoubleSpinBox*		velsp_		= nullptr;
    QDoubleSpinBox*		vsp_		= nullptr;
    QDoubleSpinBox*		rhosp_		= nullptr;
    QSpinBox*			flatsp_		= nullptr;

    QSpinBox*			faultcolsp_	= nullptr;
    QDoubleSpinBox*		faultthrowsp_	= nullptr;
    QDoubleSpinBox*		faultdipsp_	= nullptr;
    QDoubleSpinBox*		faultstrikesp_	= nullptr;

    QSpinBox*			sourcecolsp_	= nullptr;
    QSpinBox*			sourceinlsp_	= nullptr;
    QSpinBox*			sourcerowsp_	= nullptr;
    QComboBox*			srcaxisp_	= nullptr;
    QSpinBox*			nsrcsp_		= nullptr;
    QSpinBox*			srcstartsp_	= nullptr;
    QSpinBox*			srcendsp_	= nullptr;
    QSpinBox*			srcfixedsp_	= nullptr;
    QLabel*			fixedlbl_	= nullptr;

    QLabel*			infolbl_	= nullptr;
    QPlainTextEdit*		logfld_		= nullptr;
    QPushButton*		applybtn_	= nullptr;

    std::function<void(const std::vector<float>&,const std::vector<float>&,
		       const std::vector<float>&,int,int,int,double,
		       const QVector<int>&,const QVector<int>&,
		       const QVector<int>&)> applycb_;

    friend class		Vel3DCanvas;
};

#endif
