#ifndef geodevkitmodwt_h
#define geodevkitmodwt_h

/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

-*/

#include "bufstringset.h"

/*!
\brief Self-contained MODWT (maximal overlap / a-trous) reconstruction engine.

C++ counterpart of the Sihe workbench MATLAB function helperWavelet4Data.m,
which calls modwt + modwtmra and sums the selected MRA components:

    wt  = modwt( data, wavelet, level )
    mra = modwtmra( wt, wavelet )
    redata = sum( mra( levelForReconstruction, :, : ) )

Unlike the kernel ::DWT (dyadic, decimating), MODWT does NOT decimate: every
level keeps the full sample count. This gives translation-invariant MRA
components on the ORIGINAL grid and perfect reconstruction when all levels
are summed. Boundary handling is circular, matching MATLAB's modwt.

All 24 wavelet bases defined by the OpendTect kernel
(WaveletTransform::WaveletType) are supported. The filter taps are copied
verbatim from src/Algo/wavelettrans.cc (the leading 0 placeholder removed)
so the numeric results match the kernel and MATLAB's modwt exactly.
Basis enum values 0..23 are identical to the kernel enum order.

Filter normalisation: taps are made unit-energy (h/sqrt(sum h^2)) then
scaled as h/sqrt(2) (low-pass) and g[k]=(-1)^k h[L-1-k]/sqrt(2) (high-pass),
exactly as MATLAB modwt does.

Reconstruction of a component at level j requires pushing its level-j
synthesis back down through the adjoint low-pass chain of all coarser levels,
otherwise multi-level reconstruction does not sum to the input. This engine
implements that chain.

No OpendTect dependency beyond Basic containers: unit-testable in batch.
*/

class GeoDevMODWT1D
{
public:
    /*! Same order as WaveletTransform::WaveletType (0..23). */
    enum Basis
    {
	Haar=0, Daubechies4, Daubechies6, Daubechies8, Daubechies10,
	Daubechies12, Daubechies14, Daubechies16, Daubechies18, Daubechies20,
	Beylkin, Coiflet1, Coiflet2, Coiflet3, Coiflet4, Coiflet5,
	Symmlet4, Symmlet5, Symmlet6, Symmlet7, Symmlet8, Symmlet9,
	Symmlet10, Vaidyanathan,
	NRBASES = 24,
	// legacy aliases (old 4-basis code) -> keep source compatibility
	DB2=Daubechies4, DB4=Daubechies8, SYM4=Symmlet4, COIF1=Coiflet1
    };

    static void		getBasisNames(BufferStringSet&);
			//!< kernel display names, e.g. "Daubechies8"
    static Basis	basisFromIdx(int);
			//!< kernel-order index (0..23) -> Basis
    static int		idxFromBasis(Basis);
    static Basis	legacyIdxToBasis(int);
			//!< attribute-engine stored index: 0=db2,1=db4,2=sym4,3=coif1,
			//!< 4..23 = remaining kernel bases. Keeps old project files valid.
    static int		basisToLegacyIdx(Basis);
    static const char*	basisName(Basis);
			//!< MATLAB-style name (db2/db4/sym4/coif1/...) for the MATLAB backend
    static const char*	kernelName(Basis);
			//!< kernel display name (Daubechies4/... )
    static int		basisLen(Basis);
			//!< number of filter taps

    static int		maxLevel(int signalsz);
			//!< largest J with 2^(J-1) <= signalsz

    explicit		GeoDevMODWT1D(Basis =Daubechies8);
    ~GeoDevMODWT1D();

    /*! Decompose a trace and store the MRA components (D1..DJ, AJ).
        All components have the same length as the input. */
    bool		decompose(const float* sig,int n,int level);
    bool		isReady() const		{ return ready_; }
    int			size() const		{ return size_; }
    int			level() const		{ return level_; }
    Basis		basis() const		{ return basis_; }

    /*! Sum selected MRA components into out (length n).
        mask[0] = D1 ... mask[J-1] = DJ, mask[J] = AJ.
        At least one entry must be true. */
    bool		reconstruct(const bool* mask,float* out,int n) const;

    /*! Convenience: reconstruct all components (perfect reconstruction). */
    bool		reconstructAll(float* out,int n) const;

    /*! Component energy share of a single MRA band, 0..1 of total signal
        energy. band=0..J-1 -> D(band+1); band=J -> AJ. */
    double		bandEnergyShare(int band) const;

private:
    struct Impl;
    Impl*		impl_;

    Basis		basis_;
    bool		ready_	= false;
    int			size_	= 0;
    int			level_	= 0;
};

#endif
