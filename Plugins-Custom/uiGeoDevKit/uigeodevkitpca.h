#pragma once
/*+
________________________________________________________________________

 GeoDevKit — multi-volume PCA dimensionality-reduction wizard
________________________________________________________________________
-*/

#include "uidialog.h"

class uiGenInput;
class uiIOObjSel;
class uiLabel;
class uiPushButton;
class uiTextEdit;

mClass(uiGeoDevKit) uiGeoDevKitPCADlg : public uiDialog
{ mTextTranslationClass(uiGeoDevKitPCADlg,"geodevkit")
public:
            uiGeoDevKitPCADlg(uiParent*);
            ~uiGeoDevKitPCADlg();

protected:
    static const int sMaxInputs = 8;

    uiIOObjSel* inp_[sMaxInputs] = { nullptr };
    uiGenInput* maxsamplesfld_ = nullptr;
    uiGenInput* stridefld_ = nullptr;
    uiGenInput* outfld_ = nullptr;
    uiTextEdit* logfld_ = nullptr;
    uiPushButton* runbut_ = nullptr;
    uiLabel* infolbl_ = nullptr;

    void        runCB(CallBacker*);
    void        log(const uiString&);
};
