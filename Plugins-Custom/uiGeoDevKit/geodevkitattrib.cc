/*+
________________________________________________________________________

 GeoDevKit — MODWT-based seismic attribute implementation
________________________________________________________________________
-*/

#include "geodevkitattrib.h"

#include "uigeodevkitmod.h"

#include "geodevkitmodwt.h"

#include "attribdataholder.h"
#include "attribdesc.h"
#include "attribfactory.h"
#include "attribparam.h"
#include "bufstringset.h"


namespace Attrib
{

mAttrDefCreateInstance(GeoDevWaveletAttrib)


const char* GeoDevWaveletAttrib::basisNamesStr()
{
    // Kept for API compatibility; the authoritative list is basisName(i),
    // which now exposes all 24 kernel bases via the legacy-order mapping.
    return "db2,db4,sym4,coif1,...(24 bases; see basisName)";
}


const char* GeoDevWaveletAttrib::basisName( int idx )
{
    // MATLAB-style name for the attribute-engine index. Indices 0..3 keep
    // the historical order (db2,db4,sym4,coif1); 4..23 are the remaining
    // kernel bases. Strings are stable for existing project files.
    return GeoDevMODWT1D::basisName( GeoDevMODWT1D::legacyIdxToBasis(idx) );
}


int GeoDevWaveletAttrib::nrBases()
{
    return GeoDevMODWT1D::NRBASES; // 24
}


void GeoDevWaveletAttrib::initClass()
{
    mAttrStartInitClass

    EnumParam* basis = new EnumParam( basisStr() );
    for ( int i=0; i<nrBases(); i++ )
	basis->addEnum( basisName(i) );
    basis->setDefaultValue( 1 ); // db4
    desc->addParam( basis );

    IntParam* level = new IntParam( levelStr() );
    level->setDefaultValue( 3 );
    level->setLimits( Interval<int>(1,8) );
    desc->addParam( level );

    IntParam* comp = new IntParam( componentStr() );
    comp->setDefaultValue( 1 );
    comp->setLimits( Interval<int>(0,8) );
    desc->addParam( comp );

    desc->addInput( InputSpec("Data",true) );
    desc->addOutputDataType( Seis::UnknowData );
    desc->setNrOutputs( Seis::UnknowData, 1 );
    desc->setLocality( Desc::SingleTrace );

    mAttrEndInitClass
}


void GeoDevWaveletAttrib::updateDesc( Desc& desc )
{
    // 分量上限在 initClass 的 IntParam 已限制为 0..8；
    // 运行时在构造函数里再按 level 收敛，此处无需改 Desc 参数。
    mUsedVar( desc );
}


GeoDevWaveletAttrib::GeoDevWaveletAttrib( Desc& desc )
    : Provider( desc )
{
    if ( !isOK() ) return;

    mGetEnum( basis_, basisStr() );
    mGetInt( level_, levelStr() );
    mGetInt( component_, componentStr() );
    if ( basis_<0 || basis_>=nrBases() ) basis_ = 1;
    if ( level_<1 ) level_ = 1;
    if ( level_>8 ) level_ = 8;
    if ( component_<0 ) component_ = 0;
    if ( component_>level_ ) component_ = level_;
}


GeoDevWaveletAttrib::~GeoDevWaveletAttrib()
{
}


void GeoDevWaveletAttrib::getCompNames( BufferStringSet& nms ) const
{
    nms.erase();
    BufferString nm( "MODWT " );
    if ( component_==0 ) nm.add( "cA" ).add( level_ );
    else nm.add( "cD" ).add( component_ );
    nms.add( nm.buf() );
}


bool GeoDevWaveletAttrib::getInputData( const BinID& relpos, int zintv )
{
    inputdata_ = inputs_[0]->getData( relpos, zintv );
    dataidx_ = getDataIndex( 0 );
    return inputdata_;
}


bool GeoDevWaveletAttrib::computeData( const DataHolder& output,
				       const BinID&, int z0, int nrsamples,
				       int ) const
{
    if ( !inputdata_ || inputdata_->isEmpty() || output.isEmpty() ) return false;

    GeoDevMODWT1D engine( GeoDevMODWT1D::legacyIdxToBasis(basis_) );
    TypeSet<float> sig; sig.setSize( nrsamples );
    for ( int idx=0; idx<nrsamples; idx++ )
	sig[idx] = getInputValue( *inputdata_, dataidx_, idx, z0 );

    if ( !engine.decompose( sig.arr(), nrsamples, level_ ) ) return false;

    bool mask[20];
    for ( int i=0; i<20; i++ ) mask[i] = false;
    mask[component_] = true;

    TypeSet<float> out; out.setSize( nrsamples );
    if ( !engine.reconstruct( mask, out.arr(), nrsamples ) ) return false;

    for ( int idx=0; idx<nrsamples; idx++ )
	setOutputValue( output, 0, idx, z0, out[idx] );
    return true;
}

} // namespace Attrib
