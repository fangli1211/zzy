#pragma once
/*+
________________________________________________________________________

 (C) GeoDevKit custom plugin — PCA dimensionality-reduction engine
 Wraps Algo::PCA to rank multi-volume component contributions.
________________________________________________________________________
-*/

#include "bufstring.h"

class PCA;
class BufferStringSet;

/*!
\brief PCA over N co-registered component volumes.

Each sample is an N-dimensional vector formed by taking one sample from
each component at the same (trace, sample-index) location. Samples are
added with addSample(); calculate() computes eigenvalues and eigenvectors.
The engine keeps only up to maxsamples_ samples (reservoir sampling after
the limit is reached) so a full 3D survey cannot exhaust memory.
*/
class GeoDevPCA
{
public:
                        GeoDevPCA( int nrvars, int maxsamples=20000 );
                        ~GeoDevPCA();

    void                reset();
    bool                addSample( const float* vals );
                        //!< vals has nrvars() entries; returns false after budget
    bool                calculate();
    bool                isReady() const { return ready_; }

    int                 nrVars() const { return nrvars_; }
    int                 nrSamples() const;
    int                 maxSamples() const { return maxsamples_; }

    int                 nrComponents() const { return nrvars_; }
    double              eigenValue( int comp ) const;
    double              varianceShare( int comp ) const;
                        //!< eigenvalue / sum(eigenvalues), guaranteed >=0
    double              cumulativeShare( int comp ) const;
                        //!< sum of shares up to and including comp

    void                getEigenVector( int comp, float* vec ) const;
                        //!< vec has nrvars() entries
    void                getComponentLoadings( int var, float* vec ) const;
                        //!< loadings of each PC on variable var (rows = PC)

    static void         explain( BufferString& );
                        //!< one-paragraph method note for the report

private:
    int                 nrvars_;
    int                 maxsamples_;
    int                 added_;
    bool                ready_;
    PCA*                pca_ = nullptr;
    double              eigsum_ = 0;
};
