#ifndef uigeodevkitinvhub_h
#define uigeodevkitinvhub_h
/*+
________________________________________________________________________

 统一反演工作台（Unified Inversion Workbench）

 把两类反演能力整合到同一个对话框，用页签切换：

   - 页签 1「叠后地震反演」：井震标定/子波 -> 井控低频 ->
     FISTA/Wiener/BLI/GeoStat v1-v3 -> 波阻抗/砂体概率/属性体。
     复用 uiGeoDevKitInvDlg，全部功能零改动。

   - 页签 2「全波形反演 FWI」：2D 声波 / 2D 弹性波(Vp/Vs) / 3D 声波，
     Python 伴随状态与 Madagascar 双后端，产出速度体写回工区。
     复用 uiGeoDevKitFWIDlg，全部功能零改动。

 这样客户只需从菜单打开一个入口，即可完成「叠后属性反演」与
 「叠前速度反演」两条技术路线，无需在多个对话框之间切换。

 OD_GEODEVKIT_INVHUB=<tab> 时可指定默认页签（0=叠后, 1=FWI），便于
 无人值守截图与演示。底层两个对话框的 *_AUTO / *_STEPS 钩子照常工作。
________________________________________________________________________
-*/

#include "uigeodevkitmod.h"

#include <QDialog>

class QTabWidget;
class QLabel;

class uiGeoDevKitInvDlg;
class uiGeoDevKitFWIDlg;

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
};

#endif
