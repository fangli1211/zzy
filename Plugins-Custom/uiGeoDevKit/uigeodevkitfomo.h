#ifndef uigeodevkitfomo_h
#define uigeodevkitfomo_h
/*+
________________________________________________________________________

 Fomo 波场正演向导（OpendTect 原生 Qt 对话框）

 - 通过 GeoDevJuliaBridge 调用本机 Julia + Fomo.jl 做 2D 声波 / 弹性波正演；
 - 内置两层 / 均匀 / 线性梯度速度模型生成器，也可载入自定义 f32 模型；
 - 弹性波支持每层 Vs、Vp/Vs 比、常数 Vs 或独立 vs.f32，输出 Vx/Vz 双分量；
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
    void		waveModeChanged();
    void		vsSourceChanged();
    void		modelChanged();
    void		buildModel();
    void		buildVSModel();
    void		loadVSFile();
    void		loadModelFile();
    void		openModelPainter();
    void		envCheck();
    void		runForward();
    void		renderSeis();
    void		saveSeis();
    void		saveImage();
    bool		writeCustomModel( const QString& vpf,
					  const QString& rhof ) const;

    QComboBox*		wavecombo_	= nullptr;
    QComboBox*		compcombo_	= nullptr;
    QComboBox*		vscombo_	= nullptr;
    QDoubleSpinBox*	vpratio_	= nullptr;
    QDoubleSpinBox*	vsconst_	= nullptr;
    QLineEdit*		vsfile_		= nullptr;
    QComboBox*		modelcombo_	= nullptr;
    QSpinBox*		nx_		= nullptr;
    QSpinBox*		nz_		= nullptr;
    QDoubleSpinBox*	dx_		= nullptr;
    QDoubleSpinBox*	dt_		= nullptr;
    QSpinBox*		nt_		= nullptr;
    QDoubleSpinBox*	f0_		= nullptr;
    QSpinBox*		sx_		= nullptr;
    QSpinBox*		sz_		= nullptr;
    QSpinBox*		rx0_		= nullptr;
    QSpinBox*		rx1_		= nullptr;
    QSpinBox*		rxstep_		= nullptr;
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
    std::vector<float>	seisvz_;
    QVector<int>	sourcecols_;
    QVector<int>	sourcerows_;
    int			nrec_		= 0;
    int			ntout_		= 0;
    bool		busy_		= false;
};

#endif
