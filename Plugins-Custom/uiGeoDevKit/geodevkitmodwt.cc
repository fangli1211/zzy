/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

-*/

#include "geodevkitmodwt.h"

#include <cmath>
#include <vector>

// All 24 filter basis taps, copied verbatim from the OpendTect kernel
// src/Algo/wavelettrans.cc (WaveletTransform::* arrays, leading 0 placeholder
// removed). Enum order below matches WaveletTransform::WaveletType 0..23.
static const double T_HAAR[2] =
{
    0.70710678, 0.70710678
};

static const double T_DAUB4[4] =
{
    0.482962913145, 0.836516303738, 0.224143868042, -0.129409522551
};

static const double T_DAUB6[6] =
{
    0.33267055295, 0.806891509311, 0.459877502118, -0.13501102001,
    -0.085441273882, 0.035226291882
};

static const double T_DAUB8[8] =
{
    0.230377813309, 0.714846570553, 0.63088076793, -0.02798376941,
    -0.187034811719, 0.030841381836, 0.032883011667, -0.010597401785
};

static const double T_DAUB10[10] =
{
    0.160102397974, 0.603829269797, 0.724308528438, 0.138428145901,
    -0.242294887066, -0.032244869585, 0.07757149384, -0.006241490213,
    -0.012580751999, 0.003335725285
};

static const double T_DAUB12[12] =
{
    0.11154074335, 0.494623890398, 0.751133908021, 0.315250351709,
    -0.226264693965, -0.129766867567, 0.097501605587, 0.02752286553,
    -0.031582039317, 0.000553842201, 0.004777257511, -0.001077301085
};

static const double T_DAUB14[14] =
{
    0.077852054085, 0.396539319482, 0.729132090846, 0.469782287405,
    -0.143906003929, -0.224036184994, 0.071309219267, 0.080612609151,
    -0.038029936935, -0.016574541631, 0.012550998556, 0.000429577973,
    -0.001801640704, 0.0003537138
};

static const double T_DAUB16[16] =
{
    0.054415842243, 0.312871590914, 0.675630736297, 0.585354683654,
    -0.015829105256, -0.284015542962, 0.000472484574, 0.12874742662,
    -0.017369301002, -0.044088253931, 0.013981027917, 0.008746094047,
    -0.004870352993, -0.000391740373, 0.000675449406, -0.000117476784
};

static const double T_DAUB18[18] =
{
    0.038077947364, 0.243834674613, 0.60482312369, 0.657288078051,
    0.133197385825, -0.293273783279, -0.096840783223, 0.148540749338,
    0.030725681479, -0.067632829061, 0.000250947115, 0.022361662124,
    -0.004723204758, -0.004281503682, 0.001847646883, 0.000230385764,
    -0.000251963189, 3.934732e-05
};

static const double T_DAUB20[20] =
{
    0.026670057901, 0.188176800078, 0.527201188932, 0.688459039454,
    0.281172343661, -0.249846424327, -0.195946274377, 0.127369340336,
    0.093057364604, -0.071394147166, -0.029457536822, 0.033212674059,
    0.003606553567, -0.010733175483, 0.001395351747, 0.001992405295,
    -0.000685856695, -0.000116466855, 9.358867e-05, -1.3264203e-05
};

static const double T_BEYLKIN[18] =
{
    0.099305765374, 0.424215360813, 0.699825214057, 0.449718251149,
    -0.110927598348, -0.264497231446, 0.026900308804, 0.155538731877,
    -0.017520746267, -0.088543630623, 0.019679866044, 0.042916387274,
    -0.017460408696, -0.014365807969, 0.010040411845, 0.001484234782,
    -0.002736031626, 0.000640485329
};

static const double T_COIFLET1[6] =
{
    0.038580777748, -0.126969125396, -0.077161555496, 0.607491641386,
    0.745687558934, 0.226584265197
};

static const double T_COIFLET2[12] =
{
    0.016387336463, -0.041464936782, -0.067372554722, 0.386110066823,
    0.81272363545, 0.417005184424, -0.076488599078, -0.059434418646,
    0.023680171947, 0.005611434819, -0.001823208871, -0.000720549445
};

static const double T_COIFLET3[18] =
{
    -0.003793512864, 0.007782596426, 0.023452696142, -0.065771911281,
    -0.061123390003, 0.40517690241, 0.793777222626, 0.428483476378,
    -0.071799821619, -0.082301927106, 0.034555027573, 0.015880544864,
    -0.009007976137, -0.002574517688, 0.001117518771, 0.00046621696,
    -7.0983303e-05, -3.4599773e-05
};

static const double T_COIFLET4[24] =
{
    0.000892313668, -0.001629492013, -0.007346166328, 0.016068943964,
    0.026682300156, -0.08126669968, -0.056077313316, 0.41530840703,
    0.78223893092, 0.434386056491, -0.066627474263, -0.096220442034,
    0.039334427123, 0.025082261845, -0.015211731527, -0.005658286686,
    0.003751436157, 0.001266561929, -0.000589020757, -0.000259974552,
    6.2339034e-05, 3.1229876e-05, -3.25968e-06, -1.784985e-06
};

static const double T_COIFLET5[30] =
{
    -0.000212080863, 0.000358589677, 0.002178236305, -0.004159358782,
    -0.010131117538, 0.023408156762, 0.028168029062, -0.091920010549,
    -0.052043163216, 0.421566206729, 0.77428960374, 0.437991626228,
    -0.062035963906, -0.105574208706, 0.041289208741, 0.032683574283,
    -0.019761779012, -0.009164231153, 0.006764185419, 0.002433373209,
    -0.001662863769, -0.000638131296, 0.00030225952, 0.000140541149,
    -4.1340484e-05, -2.1315014e-05, 3.734597e-06, 2.063806e-06,
    -1.67408e-07, -9.5158e-08
};

static const double T_SYMMLET4[8] =
{
    -0.107148901418, -0.041910965125, 0.703739068656, 1.13665824341,
    0.421234534204, -0.140317624179, -0.017824701442, 0.045570345896
};

static const double T_SYMMLET5[10] =
{
    0.038654795955, 0.041746864422, -0.055344186117, 0.281990696854,
    1.02305296689, 0.89658164838, 0.023478923136, -0.247951362613,
    -0.029842499869, 0.027632152958
};

static const double T_SYMMLET6[12] =
{
    0.021784700327, 0.004936612372, -0.166863215412, -0.068323121587,
    0.694457972958, 1.11389278393, 0.477904371333, -0.102724969862,
    -0.029783751299, 0.06325056266, 0.002499922093, -0.011031867509
};

static const double T_SYMMLET7[14] =
{
    0.003792658534, -0.001481225915, -0.017870431651, 0.043155452582,
    0.096014767936, -0.070078291222, 0.024665659489, 0.758162601964,
    1.08578270981, 0.408183939725, -0.198056706807, -0.152463871896,
    0.005671342686, 0.014521394762
};

static const double T_SYMMLET8[16] =
{
    0.002672793393, -0.0004283943, -0.021145686528, 0.005386388754,
    0.069490465911, -0.038493521263, -0.073462508761, 0.515398670374,
    1.09910663054, 0.68074534719, -0.086653615406, -0.202648655286,
    0.010758611751, 0.044823623042, -0.000766690896, -0.004783458512
};

static const double T_SYMMLET9[18] =
{
    0.001512487309, -0.000669141509, -0.014515578553, 0.012528896242,
    0.087791251554, -0.02578644593, -0.270893783503, 0.049882830959,
    0.873048407349, 1.01525979083, 0.337658923602, -0.077172161097,
    0.000825140929, 0.042744433602, -0.016303351226, -0.018769396836,
    0.000876502539, 0.001981193736
};

static const double T_SYMMLET10[20] =
{
    0.001089170447, 0.00013524502, -0.01222064263, -0.002072363923,
    0.064950924579, 0.016418869426, -0.225558972234, -0.100240215031,
    0.667071338154, 1.0882515305, 0.542813011213, -0.050256540092,
    -0.045240772218, 0.07070356755, 0.008152816799, -0.028786231926,
    -0.001137535314, 0.006495728375, 8.0661204e-05, -0.000649589896
};

static const double T_VAIDYANATHAN[24] =
{
    -6.2906118e-05, 0.000343631905, -0.00045395662, -0.000944897136,
    0.002843834547, 0.000708137504, -0.008839103409, 0.003153847056,
    0.01968721501, -0.014853448005, -0.035470398607, 0.038742619293,
    0.055892523691, -0.077709750902, -0.083928884366, 0.131971661417,
    0.135084227129, -0.194450471766, -0.263494802488, 0.201612161775,
    0.635601059872, 0.572797793211, 0.250184129505, 0.045799334111
};

struct BasisInfo
{
    const double*	taps;
    int			len;
    const char*		kernelname; //!< kernel display name
    const char*		matname;    //!< MATLAB wavedec/modwt name
};

// Order MUST match GeoDevMODWT1D::Basis (and kernel WaveletType) 0..23.
static const BasisInfo sBases[] = {
    { T_HAAR,        2,  "Haar",          "haar"        },
    { T_DAUB4,       4,  "Daubechies4",   "db2"         },
    { T_DAUB6,       6,  "Daubechies6",   "db3"         },
    { T_DAUB8,       8,  "Daubechies8",   "db4"         },
    { T_DAUB10,     10,  "Daubechies10",  "db5"         },
    { T_DAUB12,     12,  "Daubechies12",  "db6"         },
    { T_DAUB14,     14,  "Daubechies14",  "db7"         },
    { T_DAUB16,     16,  "Daubechies16",  "db8"         },
    { T_DAUB18,     18,  "Daubechies18",  "db9"         },
    { T_DAUB20,     20,  "Daubechies20",  "db10"        },
    { T_BEYLKIN,    18,  "Beylkin",       "beylkin"     },
    { T_COIFLET1,    6,  "Coiflet1",      "coif1"       },
    { T_COIFLET2,   12,  "Coiflet2",      "coif2"       },
    { T_COIFLET3,   18,  "Coiflet3",      "coif3"       },
    { T_COIFLET4,   24,  "Coiflet4",      "coif4"       },
    { T_COIFLET5,   30,  "Coiflet5",      "coif5"       },
    { T_SYMMLET4,    8,  "Symmlet4",      "sym4"        },
    { T_SYMMLET5,   10,  "Symmlet5",      "sym5"        },
    { T_SYMMLET6,   12,  "Symmlet6",      "sym6"        },
    { T_SYMMLET7,   14,  "Symmlet7",      "sym7"        },
    { T_SYMMLET8,   16,  "Symmlet8",      "sym8"        },
    { T_SYMMLET9,   18,  "Symmlet9",      "sym9"        },
    { T_SYMMLET10,  20,  "Symmlet10",     "sym10"       },
    { T_VAIDYANATHAN,24, "Vaidyanathan",  "vaidyanathan"}
};

static const BasisInfo& infoFor( GeoDevMODWT1D::Basis b )
{
    int idx = (int)b;
    if ( idx<0 || idx>=GeoDevMODWT1D::NRBASES ) idx = GeoDevMODWT1D::Daubechies8;
    return sBases[ idx ];
}

void GeoDevMODWT1D::getBasisNames( BufferStringSet& names )
{
    names.erase();
    for ( int i=0; i<NRBASES; i++ )
	names.add( sBases[i].kernelname );
}

GeoDevMODWT1D::Basis GeoDevMODWT1D::basisFromIdx( int idx )
{
    if ( idx<0 || idx>=NRBASES ) return Daubechies8;
    return (Basis)idx;
}

int GeoDevMODWT1D::idxFromBasis( Basis b )
{
    const int idx = (int)b;
    return ( idx<0 || idx>=NRBASES ) ? (int)Daubechies8 : idx;
}

// Attribute-engine storage index -> Basis.
// 0..3 keep the historical order (db2,db4,sym4,coif1) so existing project
// files that stored an integer index remain valid. 4..23 append the rest of
// the kernel bases in kernel order, skipping the four already present.
static const GeoDevMODWT1D::Basis sLegacyOrder[] = {
    GeoDevMODWT1D::Daubechies4,  // 0 db2
    GeoDevMODWT1D::Daubechies8,  // 1 db4 (default)
    GeoDevMODWT1D::Symmlet4,     // 2 sym4
    GeoDevMODWT1D::Coiflet1,     // 3 coif1
    GeoDevMODWT1D::Haar,             GeoDevMODWT1D::Daubechies6,
    GeoDevMODWT1D::Daubechies10,     GeoDevMODWT1D::Daubechies12,
    GeoDevMODWT1D::Daubechies14,     GeoDevMODWT1D::Daubechies16,
    GeoDevMODWT1D::Daubechies18,     GeoDevMODWT1D::Daubechies20,
    GeoDevMODWT1D::Beylkin,
    GeoDevMODWT1D::Coiflet2,         GeoDevMODWT1D::Coiflet3,
    GeoDevMODWT1D::Coiflet4,         GeoDevMODWT1D::Coiflet5,
    GeoDevMODWT1D::Symmlet5,         GeoDevMODWT1D::Symmlet6,
    GeoDevMODWT1D::Symmlet7,         GeoDevMODWT1D::Symmlet8,
    GeoDevMODWT1D::Symmlet9,         GeoDevMODWT1D::Symmlet10,
    GeoDevMODWT1D::Vaidyanathan
};

GeoDevMODWT1D::Basis GeoDevMODWT1D::legacyIdxToBasis( int idx )
{
    if ( idx<0 || idx>=NRBASES ) return Daubechies8;
    return sLegacyOrder[ idx ];
}

int GeoDevMODWT1D::basisToLegacyIdx( Basis b )
{
    for ( int i=0; i<NRBASES; i++ )
	if ( sLegacyOrder[i]==b ) return i;
    return 1; // db4
}

const char* GeoDevMODWT1D::basisName( Basis b )
{
    return infoFor(b).matname;
}

const char* GeoDevMODWT1D::kernelName( Basis b )
{
    return infoFor(b).kernelname;
}

int GeoDevMODWT1D::basisLen( Basis b )
{
    return infoFor(b).len;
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
    const BasisInfo& bi = infoFor( b );
    const double* taps = bi.taps;
    const int len = bi.len;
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
