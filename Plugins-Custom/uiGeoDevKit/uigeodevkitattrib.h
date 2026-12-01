#pragma once
/*+
________________________________________________________________________

 GeoDevKit — UI editor for the MODWT seismic attribute
________________________________________________________________________
-*/

#include "uiattrdesced.h"

namespace Attrib { class Desc; }
class uiAttrSel;
class uiComboBox;
class uiGenInput;

mClass(uiGeoDevKit) uiGeoDevWaveletAttrib : public uiAttrDescEd
{ mODTextTranslationClass(uiGeoDevWaveletAttrib)
public:
                uiGeoDevWaveletAttrib( uiParent*, bool );
                ~uiGeoDevWaveletAttrib();

protected:
    uiAttrSel*      inpfld_ = nullptr;
    uiComboBox*     basisfld_ = nullptr;
    uiGenInput*     levelfld_ = nullptr;
    uiGenInput*     compfld_ = nullptr;

    bool            setParameters( const Attrib::Desc& ) override;
    bool            setInput( const Attrib::Desc& ) override;
    bool            getParameters( Attrib::Desc& ) override;
    bool            getInput( Attrib::Desc& ) override;
    bool            getOutput( Attrib::Desc& ) override;

    mDeclReqAttribUIFns
};
