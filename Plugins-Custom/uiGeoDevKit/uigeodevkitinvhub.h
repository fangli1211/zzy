#ifndef uigeodevkitinvhub_h
#define uigeodevkitinvhub_h
/*+
________________________________________________________________________

 统一反演工作台（Unified Inversion Workbench）

 把三条反演能力整合到同一个对话框，按地震处理链由上游到下游用页签切换：

   - 页签 1「全波形反演 FWI」：2D 声波 / 2D 弹性波(Vp/Vs) / 3D 声波 /
     3D 弹性波，Python 伴随状态与 Madagascar 双后端，产出高精度速度体
     写回工区，为下游叠前/叠后反演提供初始模型。
     复用 uiGeoDevKitFWIDlg，全部功能零改动。

   - 页签 2「叠前 AVO 同时反演」：RockTrace 风格多角联合反演，
     Aki-Richards 三项近似 + CG，产出 Zp/Zs/ρ/VpVs 四体写回工区。
     复用 uiGeoDevKitPrestackDlg，内置 35Hz 反相子波（Jason Alba 验证）。

   - 页签 3「叠后地震反演」：井震标定/子波 -> 井控低频 ->
     FISTA/Wiener/BLI/GeoStat v1-v3 -> 波阻抗/砂体概率/属性体。
     复用 uiGeoDevKitInvDlg，全部功能零改动。

 这样客户只需从菜单打开一个入口，即可按 FWI 速度建模 -> 叠前 AVO 三参数
 同时反演 -> 叠后波阻抗/概率体的顺序逐级细化，无需在多个对话框之间切换。

 OD_GEODEVKIT_INVHUB=<tab> 时可指定默认页签（0=FWI, 1=叠前AVO, 2=叠后），
 便于无人值守截图与演示。底层各对话框的 *_AUTO / *_STEPS 钩子照常工作。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>

class QTabWidget;
class QLabel;

class uiGeoDevKitInvDlg;
class uiGeoDevKitFWIDlg;
class uiGeoDevKitPrestackDlg;

class uiGeoDevKitInvHubDlg : public QDialog
{
public:
                    uiGeoDevKitInvHubDlg( QWidget* parent=nullptr );
                    ~uiGeoDevKitInvHubDlg();

    static void     showDlg();

private:
    void            buildUI();

    QTabWidget*     tabs_   = nullptr;
    QLabel*         desc_   = nullptr;
    uiGeoDevKitInvDlg*  invdlg_ = nullptr;
    uiGeoDevKitFWIDlg*  fwidlg_ = nullptr;
    uiGeoDevKitPrestackDlg* prestackdlg_ = nullptr;
};

#endif
