#ifndef uigeodevkitonnx_h
#define uigeodevkitonnx_h
/*+
________________________________________________________________________

 Sihe U-Net ONNX inference wizard (C++ native runtime).
________________________________________________________________________
-*/

#include "uidialog.h"

class uiComboBox;
class uiGenInput;
class uiIOObjSel;
class uiPushButton;
class uiTextEdit;


class uiGeoDevKitONNXDlg : public uiDialog
{ mTextTranslationClass(uiGeoDevKitONNXDlg,"geodevkit")
public:
			uiGeoDevKitONNXDlg(uiParent*);
			~uiGeoDevKitONNXDlg();

protected:
    void		runCB(CallBacker*);
    void		log(const uiString&);

    uiIOObjSel*		inpsel_		= nullptr;
    uiComboBox*		dirfld_		= nullptr;
    uiGenInput*		slicefld_	= nullptr;
    uiGenInput*		modelfld_	= nullptr;
    uiGenInput*		thrfld_		= nullptr;
    uiGenInput*		outfld_		= nullptr;
    uiTextEdit*		logfld_		= nullptr;
    uiPushButton*	runbut_		= nullptr;
};

#endif
