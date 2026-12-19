#ifndef uigeodevkitprestackinv_h
#define uigeodevkitprestackinv_h
/*+
________________________________________________________________________

 GeoDevKit 叠前 AVO 同时反演向导（RockTrace 风格 · Zp/Zs/ρ 三参数）

 与统一反演工作台一致，原生 Qt 对话框，可直接嵌入作为页签：
   ① 角度体：从当前工区多选 ≥2 个地震体并指定角度 / 权重；
   ② 子波：内置 Ricker（默认 35Hz 反相，与 Jason Alba 独立验证对齐）
      或加载 ODT .wvlt 文件，支持每角独立子波；
   ③ 低频模型：井控 IDW 三属性（Zp/Zs/ρ）或常量背景；
   ④ 反演：Aki-Richards 三项近似 + CG 最小二乘，λ/迭代/ρ 稳定化可调；
   ⑤ 成果：Zp / Zs / ρ / Vp/Vs 剖面预览 + 每角残差，写回工区四体。

 无人值守演示钩子：
   OD_GEODEVKIT_PRESTACK_AUTO=<目录>   自动运行并写 prestack_result.txt + 截图
   OD_GEODEVKIT_PRESTACK_STEPS=<目录>  分步截图（参数/运行/成果）
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"
#include "geodevkitprestackinv.h"

#include <QDialog>
#include <QImage>
#include <QString>
#include <QStringList>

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
class QSpinBox;
class QTableWidget;


class uiGeoDevKitPrestackDlg : public QDialog
{
public:
                    uiGeoDevKitPrestackDlg( QWidget* parent=nullptr );
                    ~uiGeoDevKitPrestackDlg();

    static void         showDlg();

private:
    void            buildUI();
    void            logMsg( const QString& );
    void            refreshLists();
    void            addAngleRow( const QString& name, const QString& key, double angle, double weight );
    void            removeSelectedAngleRow();
    void            waveModeChanged();
    void            pickWaveletFile();
    void            pickHorizonFile();
    void            horizonToggled();
    void            runInversion();
    void            writeToSurvey();
    void            updatePreview();
    void            showFigure( int idx );
    void            collectParams( GeoDevPrestack::PrestackParams& prm, QString& err );
    void            runAuto( const QString& dir );
    void            runDemoSteps( const QString& dir );

    QImage          renderSection( const GeoDevPrestack::PrestackResult& res, int prop ) const;

    // left panel
    QTableWidget*       angleTable_ = nullptr;
    QPushButton*        addAngleBtn_ = nullptr;
    QPushButton*        delAngleBtn_ = nullptr;
    QComboBox*          waveModeCombo_ = nullptr;
    QDoubleSpinBox*     waveFreqFld_ = nullptr;
    QComboBox*          wavePolarityCombo_ = nullptr;
    QLineEdit*          waveFileFld_ = nullptr;
    QPushButton*        waveBrowseBtn_ = nullptr;
    QCheckBox*          perAngleWaveChk_ = nullptr;
    QComboBox*          wellCombo_ = nullptr;
    QDoubleSpinBox*     smoothFld_ = nullptr;
    QDoubleSpinBox*     idwFld_ = nullptr;
    QDoubleSpinBox*     lambdaFld_ = nullptr;
    QSpinBox*           iterFld_ = nullptr;
    QCheckBox*          invRhoChk_ = nullptr;
    QDoubleSpinBox*     rhoFacFld_ = nullptr;
    QDoubleSpinBox*     rhoLpFld_ = nullptr;
    QDoubleSpinBox*     outLpFld_ = nullptr;
    QLineEdit*          prefixFld_ = nullptr;
    QLineEdit*          gridRangeFld_ = nullptr;
    QLabel*             gridLbl_ = nullptr;
    // P1 层位对齐
    QCheckBox*          horizonChk_ = nullptr;
    QLineEdit*          horizonFileFld_ = nullptr;
    QPushButton*        horizonBrowseBtn_ = nullptr;
    QDoubleSpinBox*     horizonAlphaFld_ = nullptr;
    // P2 道序空间正则（α/win 做成 UI 控件，env 仍可覆盖）
    QCheckBox*          spatialChk_ = nullptr;
    QDoubleSpinBox*     spatialAlphaFld_ = nullptr;
    QSpinBox*           spatialWinFld_ = nullptr;
    // P4-A 扰动钳制上限（ln 域），env OD_GEODEVKIT_PRESTACK_MAXDEV 可覆盖
    QDoubleSpinBox*     maxdevFld_ = nullptr;

    // right panel
    QComboBox*          figCombo_ = nullptr;
    QGraphicsView*      view_ = nullptr;
    QGraphicsScene*     scene_ = nullptr;
    QGraphicsPixmapItem* pixitem_ = nullptr;
    QLabel*             summaryLbl_ = nullptr;
    QPlainTextEdit*     logFld_ = nullptr;
    QProgressBar*       prog_ = nullptr;
    QPushButton*        runBtn_ = nullptr;
    QPushButton*        writeBtn_ = nullptr;

    // state
    std::vector<std::pair<QString,QString>> seislist_;
    GeoDevPrestack::PrestackResult   res_;
    QString             lastReport_;
    QString             autoDir_;
    bool                autoMode_ = false;
    bool                busy_ = false;
};

#endif
