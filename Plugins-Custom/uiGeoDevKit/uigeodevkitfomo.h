#ifndef uigeodevkitfomo_h
#define uigeodevkitfomo_h
/*+
________________________________________________________________________

 Fomo 波场正演向导（OpendTect 原生 Qt 对话框）

 - 通过 GeoDevJuliaBridge 调用本机 Julia + Fomo.jl 做 2D/3D 声波 / 弹性波正演；
 - 内置两层 / 均匀 / 线性梯度速度模型生成器，也可载入自定义 f32 模型；
 - 2D 输出 P 或 Vx/Vz 双分量；3D 输出 Vx/Vy/Vz 三分量；
 - 三维模式可打开三维层状速度建模器（Vp/Vs/密度、平面断层、震源）；
 - 炮记录以灰度 B-scan 显示（横轴道号、纵轴时间采样）；
 - 支持导出炮记录 f32 / PNG、保存速度模型、环境自检；
 - 全部 Julia 代码是明文 .jl，可独立复核。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>
#include <QString>
#include <QVector>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGraphicsPixmapItem;
class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class uiGeoDevKitVelModelDlg;
class uiGeoDevKitVelModel3DDlg;


class uiGeoDevKitFomoDlg : public QDialog
{
public:
			uiGeoDevKitFomoDlg( QWidget* parent=nullptr );
			~uiGeoDevKitFomoDlg();

    static void		showDlg();

private:
    void		buildUI();
    void		connectSignals();
    void		log( const QString& );
    void		restoreSettings();
    void		saveSettings();

    bool		isElastic() const;
    bool		is3D() const;
    void		dimChanged();
    void		waveModeChanged();
    void		vsSourceChanged();
    void		modelChanged();
    void		buildModel();
    void		buildVSModel();
    void		loadVSFile();
    void		loadModelFile();
    void		openModelPainter();
    void		openModelPainter3D();
    void		envCheck();
    void		runForward();
    void		runDemoSteps( const QString& dir );
    void		renderSeis();
    void		saveSeis();
    void		saveImage();
    bool		writeCustomModel( const QString& vpf,
					  const QString& rhof ) const;

    QComboBox*		dimcombo_	= nullptr;
    QComboBox*		wavecombo_	= nullptr;
    QComboBox*		compcombo_	= nullptr;
    QComboBox*		vscombo_	= nullptr;
    QDoubleSpinBox*	vpratio_	= nullptr;
    QDoubleSpinBox*	vsconst_	= nullptr;
    QLineEdit*		vsfile_		= nullptr;
    QComboBox*		modelcombo_	= nullptr;
    QSpinBox*		nx_		= nullptr;
    QSpinBox*		ny_		= nullptr;
    QSpinBox*		nz_		= nullptr;
    QDoubleSpinBox*	dx_		= nullptr;
    QDoubleSpinBox*	dt_		= nullptr;
    QSpinBox*		nt_		= nullptr;
    QDoubleSpinBox*	f0_		= nullptr;
    QSpinBox*		sx_		= nullptr;
    QSpinBox*		sy_		= nullptr;
    QSpinBox*		sz_		= nullptr;
    QSpinBox*		rx0_		= nullptr;
    QSpinBox*		rx1_		= nullptr;
    QSpinBox*		rxstep_		= nullptr;
    QSpinBox*		ry_		= nullptr;
    QSpinBox*		rz_		= nullptr;
    QSpinBox*		nbc_		= nullptr;
    QSpinBox*		fdorder_	= nullptr;
    QComboBox*		boundary_	= nullptr;
    QDoubleSpinBox*	vtop_		= nullptr;
    QDoubleSpinBox*	vbot_		= nullptr;
    QSpinBox*		vlayer_		= nullptr;
    QCheckBox*		freesurf_	= nullptr;
    QLineEdit*		modelfile_	= nullptr;
    uiGeoDevKitVelModelDlg* painter_	= nullptr;
    uiGeoDevKitVelModel3DDlg* painter3d_	= nullptr;
    QFormLayout*	gridform_	= nullptr;
    QFormLayout*	rcvform_	= nullptr;
    QPushButton*	paintbtn_	= nullptr;
    QPushButton*	paint3dbtn_	= nullptr;
    int			lastdim_	= -1;

    QLineEdit*		juliaexe_	= nullptr;
    QLineEdit*		depot_		= nullptr;
    QLineEdit*		scriptdir_	= nullptr;

    QGraphicsView*		view_		= nullptr;
    QGraphicsScene*		scene_		= nullptr;
    QGraphicsPixmapItem*	pixitem_	= nullptr;
    QLabel*		infolbl_	= nullptr;
    QPlainTextEdit*	logfld_		= nullptr;
    QProgressBar*	prog_		= nullptr;
    QPushButton*	runbtn_		= nullptr;

    std::vector<float>	vp_;
    std::vector<float>	vs_;
    std::vector<float>	rho_;
    std::vector<float>	seis_;
    std::vector<float>	seisvx_;
    std::vector<float>	seisvy_;
    std::vector<float>	seisvz_;
    QVector<int>	sourcecols_;
    QVector<int>	sourceinlines_;
    QVector<int>	sourcerows_;
    int			nrec_		= 0;
    int			ntout_		= 0;
    bool		busy_		= false;
};

#endif
