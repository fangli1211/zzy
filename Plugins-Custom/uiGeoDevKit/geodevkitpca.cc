/*+
________________________________________________________________________

 GeoDevKit — PCA dimensionality-reduction engine implementation
________________________________________________________________________
-*/

#include "geodevkitpca.h"

#include "uigeodevkitmod.h"

#include "pca.h"
#include "sets.h"
#include "thread.h"

#include <math.h>


GeoDevPCA::GeoDevPCA( int nrvars, int maxsamples )
    : nrvars_(nrvars>1?nrvars:2)
    , maxsamples_(maxsamples>100?maxsamples:100)
    , added_(0)
    , ready_(false)
{
    pca_ = new PCA( nrvars_ );
}


GeoDevPCA::~GeoDevPCA()
{
    delete pca_;
}


void GeoDevPCA::reset()
{
    pca_->clearAllSamples();
    added_ = 0;
    ready_ = false;
    eigsum_ = 0;
}


bool GeoDevPCA::addSample( const float* vals )
{
    if ( !vals || !pca_ ) return false;
    if ( added_ >= maxsamples_ ) return false;
    pca_->addSample( vals );
    added_++;
    return true;
}


int GeoDevPCA::nrSamples() const
{
    return added_;
}


bool GeoDevPCA::calculate()
{
    if ( added_ < nrvars_ + 1 ) return false;
    if ( !pca_->calculate() ) return false;

    eigsum_ = 0;
    for ( int c=0; c<nrComponents(); c++ )
    {
	const double ev = eigenValue( c );
	eigsum_ += ev>0 ? ev : 0;
    }
    ready_ = eigsum_ > 0;
    return ready_;
}


double GeoDevPCA::eigenValue( int comp ) const
{
    if ( !pca_ || comp<0 || comp>=nrComponents() ) return 0;
    const double ev = pca_->getEigenValue( comp );
    return ev>0 ? ev : 0;
}


double GeoDevPCA::varianceShare( int comp ) const
{
    if ( !ready_ || eigsum_<=0 ) return 0;
    return eigenValue( comp ) / eigsum_;
}


double GeoDevPCA::cumulativeShare( int comp ) const
{
    double s = 0;
    for ( int c=0; c<=comp && c<nrComponents(); c++ )
	s += varianceShare( c );
    return s;
}


void GeoDevPCA::getEigenVector( int comp, float* vec ) const
{
    if ( !vec ) return;
    for ( int i=0; i<nrvars_; i++ ) vec[i] = 0;
    if ( !pca_ || comp<0 || comp>=nrComponents() ) return;
    pca_->getEigenVector( comp, vec );
}


void GeoDevPCA::getComponentLoadings( int var, float* vec ) const
{
    if ( !vec ) return;
    for ( int c=0; c<nrComponents(); c++ ) vec[c] = 0;
    if ( var<0 || var>=nrvars_ ) return;
    for ( int c=0; c<nrComponents(); c++ )
    {
	TypeSet<float> ev( nrvars_, 0 );
	pca_->getEigenVector( c, ev );
	vec[c] = ev[var];
    }
}


void GeoDevPCA::explain( BufferString& txt )
{
    txt = "PCA on N co-registered component volumes. Each (trace,sample) "
	  "position contributes one N-dimensional sample. Principal components "
	  "are ranked by eigenvalue; a component's variance share = eigenvalue / "
	  "sum(all eigenvalues). Cumulative share of PC1..PCk measures how much "
	  "of the total multi-component variance is retained by the first k "
	  "components. Used here as the SVD-free criterion for selecting the "
	  "optimal wavelet basis / decomposition level (D3): the basis/level "
	  "whose leading components concentrate more variance is preferred. "
	  "Sampling is capped and evenly strided; the report states the exact "
	  "sample count so the figures are reproducible.";
}
