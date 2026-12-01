/*+
________________________________________________________________________

 GeoDevKit — UI editor implementation for the MODWT seismic attribute
________________________________________________________________________
-*/

#include "uigeodevkitattrib.h"

#include "uigeodevkitmod.h"

#include "geodevkitattrib.h"

#include "attribdesc.h"
#include "attribparam.h"
#include "attribparambase.h"
#include "paramsetget.h"
#include "uiattribfactory.h"
#include "uiattrsel.h"
#include "uicombobox.h"
#include "uigeninput.h"

using namespace Attrib;

mInitAttribUI(uiGeoDevWaveletAttrib,GeoDevWaveletAttrib,
	      "MODWT Band (GeoDevKit)",sKeyFreqGrp())


uiGeoDevWaveletAttrib::uiGeoDevWaveletAttrib( uiParent* p, bool is2d )
    : uiAttrDescEd( p, is2d, mNoHelpKey )
{
    inpfld_ = createInpFld( is2d );

    basisfld_ = new uiComboBox( this, "Wavelet basis" );
    for ( int i=0; i<GeoDevWaveletAttrib::nrBases(); i++ )
	basisfld_->addItem( GeoDevWaveletAttrib::basisName(i) );
    basisfld_->setCurrentItem( 1 ); // db4
    basisfld_->attach( alignedBelow, inpfld_ );

    levelfld_ = new uiGenInput( this, tr("Decomposition levels"),
				IntInpSpec(3) );
    levelfld_->attach( alignedBelow, basisfld_ );

    compfld_ = new uiGenInput( this, tr("Component (0=cA, 1..L=cD)"),
			       IntInpSpec(1) );
    compfld_->attach( alignedBelow, levelfld_ );

    setHAlignObj( inpfld_ );
}


uiGeoDevWaveletAttrib::~uiGeoDevWaveletAttrib()
{
}


bool uiGeoDevWaveletAttrib::setParameters( const Desc& desc )
{
    if ( desc.attribName()!=GeoDevWaveletAttrib::attribName() ) return false;

    int basis = 1;
    mIfGetEnum( GeoDevWaveletAttrib::basisStr(), b, basis=b; )
    basisfld_->setCurrentItem( basis );

    mIfGetInt( GeoDevWaveletAttrib::levelStr(), l, levelfld_->setValue(l) )
    mIfGetInt( GeoDevWaveletAttrib::componentStr(), c, compfld_->setValue(c) )
    return true;
}


bool uiGeoDevWaveletAttrib::setInput( const Desc& desc )
{
    putInp( inpfld_, desc, 0 );
    return true;
}


bool uiGeoDevWaveletAttrib::getParameters( Desc& desc )
{
    if ( desc.attribName()!=GeoDevWaveletAttrib::attribName() ) return false;

    const int basis = basisfld_->currentItem();
    mSetEnum( GeoDevWaveletAttrib::basisStr(), basis );
    const int level = levelfld_->getIntValue();
    mSetInt( GeoDevWaveletAttrib::levelStr(), level );
    const int comp = compfld_->getIntValue();
    mSetInt( GeoDevWaveletAttrib::componentStr(), comp );
    return true;
}


bool uiGeoDevWaveletAttrib::getInput( Desc& desc )
{
    inpfld_->processInput();
    fillInp( inpfld_, desc, 0 );
    return true;
}


bool uiGeoDevWaveletAttrib::getOutput( Desc& desc )
{
    desc.selectOutput( 0 );
    return true;
}
