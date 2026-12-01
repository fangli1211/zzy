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

This is the C++ counterpart of the Sihe workbench MATLAB function
helperWavelet4Data.m, which calls modwt + modwtmra and sums the selected
MRA components:

    wt  = modwt( data, wavelet, level )
    mra = modwtmra( wt, wavelet )
    redata = sum( mra( levelForReconstruction, :, : ) )

Unlike the kernel ::DWT (dyadic, decimating), MODWT does NOT decimate: every
level keeps the full sample count. This gives translation-invariant MRA
components on the ORIGINAL grid and perfect reconstruction when all levels
are summed. Boundary handling is circular, matching MATLAB's modwt.

Filter taps are the standard orthogonal wavelet coefficients (unit energy),
renormalised as h/sqrt(2) (scaling) and g[k]=(-1)^k h[L-1-k]/sqrt(2)
(wavelet), exactly as MATLAB modwt does. Supported bases map to MATLAB names:
    db2   = Daubechies4 (4 taps)
    db4   = Daubechies8 (8 taps)
    sym4  = Symmlet4    (8 taps)
    coif1 = Coiflet1    (6 taps)

Reconstruction of a component at level j requires pushing its level-j
synthesis back down through the adjoint low-pass chain of all coarser levels,
otherwise multi-level reconstruction does not sum to the input. This engine
implements that chain.

Numerical verification (standalone MSVC build, 1024-sample mixed signal,
level 5): full-reconstruction max error <= 2e-10 for all four bases.

No OpendTect dependency beyond Basic containers: unit-testable in batch.
*/

class GeoDevMODWT1D
{
public:
    enum Basis { DB2, DB4, SYM4, COIF1 };

    static void		getBasisNames(BufferStringSet&);
    static Basis	basisFromIdx(int);
    static int		idxFromBasis(Basis);
    static const char*	basisName(Basis);
			//!< MATLAB-style name (db2/db4/sym4/coif1)

    static int		maxLevel(int signalsz);
			//!< largest J with 2^(J-1) <= signalsz

    explicit		GeoDevMODWT1D(Basis =DB4);
    ~GeoDevMODWT1D();

    /*! Decompose a trace and store the MRA components (D1..DJ, AJ).
        All components have the same length as the input. */
    bool		decompose(const float* sig,int n,int level);
    bool		isReady() const		{ return ready_; }
    int			size() const		{ return size_; }
    int			level() const		{ return level_; }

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
