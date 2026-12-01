/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

-*/

#include "geodevkitmodwt.h"

#include <cmath>
#include <vector>

// Standard unit-energy wavelet taps. OpendTect kernel coefficients from
// src/Algo/wavelettrans.cc (index 0 placeholder omitted here).
static const double sTapsDB2[4] =
    { 0.482962913145, 0.836516303738, 0.224143868042, -0.129409522551 };
static const double sTapsDB4[8] =
    { 0.230377813309, 0.714846570553, 0.630880767930, -0.027983769410,
      -0.187034811719, 0.030841381836, 0.032883011667, -0.010597401785 };
static const double sTapsSYM4[8] =
    { -0.107148901418, -0.041910965125, 0.703739068656, 1.136658243408,
       0.421234534204, -0.140317624179, -0.017824701442, 0.045570345896 };
static const double sTapsCOIF1[6] =
    { 0.038580777748, -0.126969125396, -0.077161555496,
       0.607491641386, 0.745687558934, 0.226584265197 };

static const double* tapsFor( GeoDevMODWT1D::Basis b, int& len )
{
    switch ( b )
    {
	case GeoDevMODWT1D::DB2:   len = 4; return sTapsDB2;
	case GeoDevMODWT1D::DB4:   len = 8; return sTapsDB4;
	case GeoDevMODWT1D::SYM4:  len = 8; return sTapsSYM4;
	case GeoDevMODWT1D::COIF1: len = 6; return sTapsCOIF1;
    }
    len = 0; return nullptr;
}

void GeoDevMODWT1D::getBasisNames( BufferStringSet& names )
{
    names.add( "db2 (Daubechies4)" );
    names.add( "db4 (Daubechies8)" );
    names.add( "sym4 (Symmlet4)" );
    names.add( "coif1 (Coiflet1)" );
}

GeoDevMODWT1D::Basis GeoDevMODWT1D::basisFromIdx( int idx )
{
    if ( idx<=0 ) return DB2;
    if ( idx==1 ) return DB4;
    if ( idx==2 ) return SYM4;
    return COIF1;
}

int GeoDevMODWT1D::idxFromBasis( Basis b )
{
    switch ( b )
    {
	case DB2: return 0;
	case DB4: return 1;
	case SYM4: return 2;
	case COIF1: return 3;
    }
    return 1;
}

const char* GeoDevMODWT1D::basisName( Basis b )
{
    switch ( b )
    {
	case DB2: return "db2";
	case DB4: return "db4";
	case SYM4: return "sym4";
	case COIF1: return "coif1";
    }
    return "db4";
}

int GeoDevMODWT1D::maxLevel( int signalsz )
{
    if ( signalsz<2 ) return 0;
    int j = 1;
    while ( (1<<(j-1))<=signalsz && j<20 ) ++j;
    return j-1;
}

struct GeoDevMODWT1D::Impl
{
    std::vector<double>	ht_;
    std::vector<double>	gt_;
    std::vector< std::vector<double> > mra_;  // D1..DJ, AJ at original scale
};

static std::vector<double> convAtrous( const std::vector<double>& x,
	const std::vector<double>& f, int step )
{
    const int n = (int)x.size(), L = (int)f.size();
    std::vector<double> y( n, 0.0 );
    for ( int t=0; t<n; ++t )
    {
	double acc = 0.0;
	for ( int k=0; k<L; ++k )
	{
	    int idx = (t - k*step) % n;
	    if ( idx<0 ) idx += n;
	    acc += f[k] * x[idx];
	}
	y[t] = acc;
    }
    return y;
}

static std::vector<double> convAtrousAdj( const std::vector<double>& x,
	const std::vector<double>& f, int step )
{
    const int n = (int)x.size(), L = (int)f.size();
    std::vector<double> y( n, 0.0 );
    for ( int t=0; t<n; ++t )
    {
	double acc = 0.0;
	for ( int k=0; k<L; ++k )
	{
	    int idx = (t + k*step) % n;
	    acc += f[k] * x[idx];
	}
	y[t] = acc;
    }
    return y;
}

GeoDevMODWT1D::GeoDevMODWT1D( Basis b )
    : impl_( new Impl )
    , basis_( b )
{
    int len = 0;
    const double* taps = tapsFor( basis_, len );
    double e = 0.0;
    for ( int k=0; k<len; ++k ) e += taps[k]*taps[k];
    e = std::sqrt( e );
    const double invsqrt2 = 1.0 / std::sqrt( 2.0 );
    impl_->ht_.resize( len );
    impl_->gt_.resize( len );
    for ( int k=0; k<len; ++k )
    {
	const double hk = taps[k] / e;
	impl_->ht_[k] = hk * invsqrt2;
	const double gk = ((k&1) ? -1.0 : 1.0) * taps[len-1-k] / e;
	impl_->gt_[k] = gk * invsqrt2;
    }
}

GeoDevMODWT1D::~GeoDevMODWT1D()
{
    delete impl_;
}

bool GeoDevMODWT1D::decompose( const float* sig, int n, int level )
{
    if ( !sig || n<2 || level<1 || level>maxLevel(n) )
	return false;

    const int J = level;
    std::vector<double> x( n );
    for ( int i=0; i<n; ++i ) x[i] = sig[i];

    std::vector< std::vector<double> > w( J );
    std::vector<int> steps( J );
    std::vector<double> v = x;
    for ( int j=1; j<=J; ++j )
    {
	const int step = 1<<(j-1);
	steps[j-1] = step;
	w[j-1] = convAtrous( v, impl_->gt_, step );
	v = convAtrous( v, impl_->ht_, step );
    }
    std::vector<double> vJ = v;

    auto bringToV0 = [&]( std::vector<double> comp, int upto )
    {
	for ( int jj=upto-1; jj>=1; --jj )
	    comp = convAtrousAdj( comp, impl_->ht_, 1<<(jj-1) );
	return comp;
    };

    impl_->mra_.clear();
    impl_->mra_.reserve( J+1 );
    for ( int j=1; j<=J; ++j )
    {
	std::vector<double> comp = convAtrousAdj( w[j-1], impl_->gt_, steps[j-1] );
	impl_->mra_.push_back( bringToV0( comp, j ) );
    }
    std::vector<double> aJ = convAtrousAdj( vJ, impl_->ht_, 1<<(J-1) );
    impl_->mra_.push_back( bringToV0( aJ, J ) );

    size_ = n;
    level_ = J;
    ready_ = true;
    return true;
}

bool GeoDevMODWT1D::reconstruct( const bool* mask, float* out, int n ) const
{
    if ( !ready_ || !mask || !out || n!=size_ )
	return false;
    bool any = false;
    for ( int b=0; b<=level_; ++b )
	if ( mask[b] ) { any = true; break; }
    if ( !any ) return false;

    for ( int t=0; t<n; ++t ) out[t] = 0.0f;
    for ( int b=0; b<=level_; ++b )
    {
	if ( !mask[b] ) continue;
	const std::vector<double>& comp = impl_->mra_[b];
	for ( int t=0; t<n; ++t )
	    out[t] += (float)comp[t];
    }
    return true;
}

bool GeoDevMODWT1D::reconstructAll( float* out, int n ) const
{
    if ( !ready_ || !out || n!=size_ ) return false;
    for ( int t=0; t<n; ++t ) out[t] = 0.0f;
    for ( int b=0; b<=level_; ++b )
    {
	const std::vector<double>& comp = impl_->mra_[b];
	for ( int t=0; t<n; ++t )
	    out[t] += (float)comp[t];
    }
    return true;
}

double GeoDevMODWT1D::bandEnergyShare( int band ) const
{
    if ( !ready_ || band<0 || band>level_ ) return 0.0;
    double total = 0.0, part = 0.0;
    for ( int t=0; t<size_; ++t )
    {
	double s = 0.0;
	for ( int b=0; b<=level_; ++b ) s += impl_->mra_[b][t];
	total += s*s;
	part += impl_->mra_[band][t]*impl_->mra_[band][t];
    }
    return total>0.0 ? part/total : 0.0;
}
