#ifndef uigeodevkitmodwt_h
#define uigeodevkitmodwt_h
/*+
________________________________________________________________________

 三维地震体 MODWT 选层重构向导（寺河工作台 C++ 原生版）

 对应寺河工作台 helperWavelet4Data.m：modwt + modwtmra + 选层求和。
 流程：
   选输入 3D 体 -> 选小波基(db2/db4/sym4/coif1) -> 选分解级数 ->
   勾选参与重构的 MRA 层(D1..DJ, AJ) -> 逐道 MODWT ->
   输出一组同网格 CBVS 重构体 + 各层能量占比报告。

 与现有 DWT 向导的区别：
   - MODWT 不降采样、平移不变、全层求和精确还原输入（无振幅增益）。
   - 输出不是单一 cA/cD，而是"选定频带的重构体"（可多选）。
   - 无需 2 的幂长度，边界循环。
________________________________________________________________________
-*/

#include "uidialog.h"
#include "geodevkitmodwt.h"

class uiComboBox;
class uiGenInput;
class uiIOObjSel;
class uiLabel;
class uiPushButton;
class uiTextEdit;
class IOObj;
class MultiID;


class uiGeoDevKitMODWTDlg : public uiDialog
{ mTextTranslationClass(uiGeoDevKitMODWTDlg,"geodevkit")
public:
			uiGeoDevKitMODWTDlg(uiParent*);
			~uiGeoDevKitMODWTDlg();

protected:
    uiIOObjSel*		inpsel_		= nullptr;
    uiComboBox*		basefld_	= nullptr;
    uiGenInput*		levelfld_	= nullptr;
    uiGenInput*		bandflds_[8]	= { nullptr };  // D1..DJ
    uiGenInput*		approxfld_	= nullptr;	// AJ
    uiGenInput*		outpfx_		= nullptr;
    uiTextEdit*		logfld_		= nullptr;
    uiPushButton*	runbut_		= nullptr;
    uiLabel*		infolbl_	= nullptr;

    void		levelCB(CallBacker*);
    void		runCB(CallBacker*);

    void		log(const uiString&);
};

#endif
