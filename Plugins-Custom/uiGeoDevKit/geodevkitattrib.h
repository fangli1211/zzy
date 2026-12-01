#pragma once
/*+
________________________________________________________________________

 GeoDevKit — MODWT-based seismic attribute registered in AttributeEngine
________________________________________________________________________
-*/

#include "attribprovider.h"

namespace Attrib
{

/*!
\brief Single-trace MODWT band attribute.

Exposes the GeoDevKit a-trous MODWT engine as a standard OpendTect
attribute, so it can be selected in the Attribute Engine, chained with
other attributes and used in batch processing (when the DLL is loaded).

Inputs:  0 = Data
Outputs: 1 = selected MRA component (cA_J or cD_j)
Params:  basis, level, component (0=cA_J, 1..level=cD_1..cD_level)
*/
class GeoDevWaveletAttrib : public Provider
{
public:
    static void		initClass();
                        GeoDevWaveletAttrib( Desc& );

    static const char*	attribName()		{ return "GeoDevMODWT"; }
    static const char*	basisStr()		{ return "basis"; }
    static const char*	levelStr()		{ return "level"; }
    static const char*	componentStr()		{ return "component"; }
    static const char*	basisNamesStr();
    static const char*	basisName(int);
    static int		nrBases();

    void		getCompNames( BufferStringSet& ) const override;

protected:
                        ~GeoDevWaveletAttrib();

    static Provider*	createInstance( Desc& );
    static void		updateDefaults( Desc& )	{}
    static void		updateDesc( Desc& );

    bool		allowParallelComputation() const override { return false; }
    bool		getInputData( const BinID&, int zintv ) override;
    bool		computeData( const DataHolder&, const BinID&,
				     int z0, int nrsamples, int threadid ) const override;

    int			basis_ = 0;
    int			level_ = 3;
    int			component_ = 1;
    int			dataidx_ = -1;
    const DataHolder*	inputdata_ = nullptr;
};

} // namespace Attrib
