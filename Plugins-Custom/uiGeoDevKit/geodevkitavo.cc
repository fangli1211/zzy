#include "geodevkitavo.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace GeoDevAVO
{

static double clampD( double v, double lo, double hi )
{ return v<lo?lo:(v>hi?hi:v); }

static const double PI = 3.14159265358979323846;

std::vector<float> ricker( double freq_hz, double dt, int npts )
{
    std::vector<float> w( npts, 0.f );
    if ( npts<1 || freq_hz<=0.0 || dt<=0.0 )
	return w;
    for ( int i=0; i<npts; i++ )
    {
	const double t = ( (double)i - (double)(npts-1)/2.0 ) * dt;
	const double a = ( PI*freq_hz*t ) * ( PI*freq_hz*t );
	w[i] = (float)( (1.0 - 2.0*a) * std::exp(-a) );
    }
    double s = 0.0;
    for ( float x : w ) s += (double)x*(double)x;
    s = std::sqrt( s );
    if ( s>0.0 )
	for ( float& x : w ) x = (float)( (double)x/s );
    return w;
}

std::vector<float> smoothLF( const std::vector<float>& v, int win )
{
    const int n = (int)v.size();
    std::vector<float> out( v );
    if ( win<=1 || n<1 ) return out;
    const int h = win/2;
    for ( int k=0; k<n; k++ )
    {
	const int a = std::max( 0, k-h );
	const int b = std::min( n, k+h+1 );
	double s = 0.0;
	for ( int i=a; i<b; i++ ) s += (double)v[i];
	out[k] = (float)( s/(double)(b-a) );
    }
    return out;
}

//---- 边界钳制卷积：y[k] = Σ_j w[j]·x[k+j-half] ---------------------------
static void convF( const std::vector<float>& x, const std::vector<float>& w,
		   std::vector<float>& y )
{
    const int n = (int)x.size(), m = (int)w.size(), half = m/2;
    y.assign( n, 0.f );
    if ( m<1 ) return;
    for ( int k=0; k<n; k++ )
    {
	double s = 0.0;
	for ( int j=0; j<m; j++ )
	{
	    const int idx = k + j - half;
	    if ( idx>=0 && idx<n ) s += (double)x[idx]*(double)w[j];
	}
	y[k] = (float)s;
    }
}

//---- 卷积转置：GT 算子里 Wᵀ 的作用，与 convF 严格互转 --------------------
static void convT( const std::vector<float>& y, const std::vector<float>& w,
		   std::vector<float>& x )
{
    const int n = (int)y.size(), m = (int)w.size(), half = m/2;
    x.assign( n, 0.f );
    if ( m<1 ) return;
    for ( int k=0; k<n; k++ )
    {
	double s = 0.0;
	for ( int j=0; j<m; j++ )
	{
	    const int idx = k - j + half;
	    if ( idx>=0 && idx<n ) s += (double)y[idx]*(double)w[j];
	}
	x[k] = (float)s;
    }
}

//---- 后向差分反射系数 r[k] = m[k] − m[k−1]，m[−1]=0 ---------------------
static void reflect( const std::vector<float>& m, std::vector<float>& r )
{
    const int n = (int)m.size();
    r.assign( n, 0.f );
    for ( int k=0; k<n; k++ )
	r[k] = (float)( (double)m[k] - (k>0 ? (double)m[k-1] : 0.0) );
}

//---- 后向差分算子的转置：Dᵀr[k] = r[k] − r[k+1] --------------------------
static void reflectT( const std::vector<float>& r, std::vector<float>& m )
{
    const int n = (int)r.size();
    m.assign( n, 0.f );
    for ( int k=0; k<n; k++ )
	m[k] = (float)( (double)r[k] - (k<n-1 ? (double)r[k+1] : 0.0) );
}

//---- Aki-Richards 三项系数 ------------------------------------------------
struct ARCoeff
{
    std::vector<float> ap, as_, ad;	// lnZp / lnZs / lnρ 的系数
};

static ARCoeff makeCoeff( const std::vector<float>& lnp_lf,
			  const std::vector<float>& lns_lf,
			  double angle_deg, bool const_gamma )
{
    const int n = (int)lnp_lf.size();
    ARCoeff c;
    c.ap.assign( n, 0.f );
    c.as_.assign( n, 0.f );
    c.ad.assign( n, 0.f );
    const double s = std::sin( angle_deg*PI/180.0 );
    const double s2 = s*s;
    const double tan2 = ( s2<0.999999 ) ? s2/(1.0-s2) : 0.0;
    const double gamma = std::exp( (double)lns_lf[n/2] - (double)lnp_lf[n/2] );
    const double g2 = gamma*gamma;	// (Vs/Vp)²
    for ( int k=0; k<n; k++ )
    {
	double gg = g2;
	if ( !const_gamma )
	{
	    const double gk = std::exp( (double)lns_lf[k]-(double)lnp_lf[k] );
	    gg = gk*gk;
	}
	// 半幅变量 rp/rs/rd = 0.5·ΔlnZ；标准系数需乘 2
	c.ap[k] = (float)( 1.0 + tan2 );
	c.as_[k] = (float)( -4.0*gg*s2 );
	c.ad[k] = (float)( -tan2 );
    }
    return c;
}

std::vector<float> forwardTrace( const std::vector<float>& lnp,
				 const std::vector<float>& lns,
				 const std::vector<float>& lnr,
				 double angle_deg,
				 const std::vector<float>& wavelet )
{
    const int n = (int)lnp.size();
    std::vector<float> rp, rs, rd, refl, out;
    reflect( lnp, rp ); reflect( lns, rs ); reflect( lnr, rd );
    refl.assign( n, 0.f );
    const double s = std::sin( angle_deg*PI/180.0 );
    const double s2 = s*s;
    const double tan2 = ( s2<0.999999 ) ? s2/(1.0-s2) : 0.0;
    for ( int k=0; k<n; k++ )
    {
	const double gk = std::exp( (double)lns[k]-(double)lnp[k] );
	const double g2 = gk*gk;	// (Vs/Vp)²
	refl[k] = (float)( (1.0+tan2)*(double)rp[k]
			   - 4.0*g2*s2*(double)rs[k]
			   - tan2*(double)rd[k] );
    }
    convF( refl, wavelet, out );
    return out;
}

//---- 单角线性算子 G(δm) 与 Gᵀ(y)。δm 为 [δlnZp, δlnZs(, δlnρ)] 分块 ------
struct AngleOp
{
    AngleTrace		tr;
    ARCoeff		co;
    std::vector<float>	d_lf;	// 低频模型正演道
    std::vector<float>	resid;	// 观测 − 低频正演
};

static void opG( const AngleOp& op, int n, int nparams,
		 const std::vector<float>& delta, std::vector<float>& out )
{
    const int p = std::max( 0, std::min(nparams,3) );
    std::vector<float> rp, rs, rd, dr;
    reflect( std::vector<float>( delta.begin(), delta.begin()+n ), rp );
    reflect( std::vector<float>( delta.begin()+n, delta.begin()+2*n ), rs );
    dr.assign( n, 0.f );
    for ( int k=0; k<n; k++ )
    {
	double v = (double)op.co.ap[k]*(double)rp[k]
		 + (double)op.co.as_[k]*(double)rs[k];
	if ( p>=3 )
	{
	    reflect( std::vector<float>( delta.begin()+2*n, delta.begin()+3*n ), rd );
	    v += (double)op.co.ad[k]*(double)rd[k];
	}
	dr[k] = (float)v;
    }
    convF( dr, op.tr.wavelet, out );
}

static void opGT( const AngleOp& op, int n, int nparams,
		  const std::vector<float>& y, std::vector<float>& out )
{
    const int p = std::max( 0, std::min(nparams,3) );
    std::vector<float> q, dp, ds, dd, mp;
    convT( y, op.tr.wavelet, q );
    dp.assign( n, 0.f ); ds.assign( n, 0.f );
    for ( int k=0; k<n; k++ )
    {
	dp[k] = op.co.ap[k]*q[k];
	ds[k] = op.co.as_[k]*q[k];
    }
    if ( p>=3 )
    {
	dd.assign( n, 0.f );
	for ( int k=0; k<n; k++ ) dd[k] = op.co.ad[k]*q[k];
    }
    out.assign( (size_t)n*(size_t)p, 0.f );
    reflectT( dp, mp );
    for ( int k=0; k<n; k++ ) out[k] = mp[k];
    reflectT( ds, mp );
    for ( int k=0; k<n; k++ ) out[n+k] = mp[k];
    if ( p>=3 )
    {
	reflectT( dd, mp );
	for ( int k=0; k<n; k++ ) out[2*n+k] = mp[k];
    }
}

static double dotP( const std::vector<float>& a, const std::vector<float>& b )
{
    double s = 0.0;
    const size_t n = std::min( a.size(), b.size() );
    for ( size_t i=0; i<n; i++ ) s += (double)a[i]*(double)b[i];
    return s;
}

static std::vector<float> cgSolve( const std::vector<AngleOp>& ops, int n,
				   int nparams, double lambda, int iters,
				   const std::vector<float>& rhs,
				   double lambda_rho_factor )
{
    const size_t M = (size_t)n*(size_t)nparams;
    std::vector<float> gx( M, 0.f ), gt( M, 0.f );
    // A(x) = Λ·x + Σθ wθ·Gᵀ(G(x))，Λ 为分块对角先验（ρ 块可放大）
    // 用局部 lambda 实现 A 算子
    auto applyA = [&]( const std::vector<float>& x, std::vector<float>& y ) {
	y.assign( M, 0.f );
	// 前 np-1 个块用 lambda，ρ 块用 lambda*lambda_rho_factor（M3 病态控制）
	for ( size_t i=0; i<M; i++ )
	{
	    const bool isrho = ( nparams>=3 && i >= (size_t)2*n );
	    const double li = lambda*( isrho ? lambda_rho_factor : 1.0 );
	    y[i] = (float)( li*(double)x[i] );
	}
	for ( const AngleOp& op : ops )
	{
	    opG( op, n, nparams, x, gx );
	    opGT( op, n, nparams, gx, gt );
	    const double w = op.tr.weight;
	    for ( size_t i=0; i<M; i++ ) y[i] += (float)( w*(double)gt[i] );
	}
    };

    std::vector<float> x( M, 0.f ), r( rhs ), pvec( rhs ), Ap( M, 0.f );
    double rs = dotP( r, r );
    for ( int it=0; it<iters; it++ )
    {
	applyA( pvec, Ap );
	const double den = dotP( pvec, Ap );
	if ( std::abs(den)<1e-30 ) break;
	const double alpha = rs/den;
	for ( size_t i=0; i<M; i++ )
	{
	    x[i] = (float)( (double)x[i] + alpha*(double)pvec[i] );
	    r[i] = (float)( (double)r[i] - alpha*(double)Ap[i] );
	}
	const double rsnew = dotP( r, r );
	if ( rsnew<1e-14 ) break;
	const double beta = rsnew/rs;
	for ( size_t i=0; i<M; i++ )
	    pvec[i] = (float)( (double)r[i] + beta*(double)pvec[i] );
	rs = rsnew;
    }
    return x;
}

bool invert( const std::vector<AngleTrace>& angles,
	     const std::vector<float>& lnp_lf,
	     const std::vector<float>& lns_lf,
	     const std::vector<float>& lnr_lf,
	     const AVOParams& prm,
	     AVOResult& res )
{
    res = AVOResult();
    const int n = (int)lnp_lf.size();
    const int np = std::max( 2, std::min(3, prm.nparams) );
    res.n = n; res.nparams = np;
    res.lnp_lf = lnp_lf; res.lns_lf = lns_lf; res.lnr_lf = lnr_lf;
    if ( n<4 || angles.empty() )
    {
	res.report = "AVO: 空输入或样点不足";
	return false;
    }
    if ( (int)lns_lf.size()!=n || (int)lnr_lf.size()!=n )
    {
	res.report = "AVO: 三条低频曲线长度不一致";
	return false;
    }

    // 组装每角算子与残差
    std::vector<AngleOp> ops;
    ops.reserve( angles.size() );
    const size_t M = (size_t)n*(size_t)np;
    std::vector<float> rhs( M, 0.f ), gtr( M, 0.f );
    double before2 = 0.0; long beforeN = 0;
    for ( const AngleTrace& tr : angles )
    {
	if ( (int)tr.data.size()!=n || (int)tr.wavelet.size()<3 )
	{
	    res.report = "AVO: 角道或子波长度无效";
	    return false;
	}
	AngleOp op;
	op.tr = tr;
	op.co = makeCoeff( lnp_lf, lns_lf, tr.angle_deg, prm.use_const_gamma );
	op.d_lf = forwardTrace( lnp_lf, lns_lf, lnr_lf, tr.angle_deg, tr.wavelet );
	op.resid.assign( n, 0.f );
	for ( int k=0; k<n; k++ )
	{
	    const double d = (double)tr.data[k] - (double)op.d_lf[k];
	    op.resid[k] = (float)d;
	    before2 += d*d; beforeN++;
	}
	// rhs += wθ·Gᵀ(resid)
	opGT( op, n, np, op.resid, gtr );
	for ( size_t i=0; i<M; i++ )
	    rhs[i] += (float)( tr.weight*(double)gtr[i] );
	ops.push_back( op );
    }
    res.resid_rms_before = beforeN>0 ? std::sqrt( before2/(double)beforeN ) : 0.0;

    // 共轭梯度求解扰动（M3：ρ 块可放大正则抑制震荡）
    std::vector<float> delta = cgSolve( ops, n, np, prm.lambda, prm.cg_iters, rhs,
					prm.lambda_rho_factor );

    // 可选输出低通：只平滑扰动，不动低频（沿用 P5，避免 DC 漂移）
    std::vector<float> dLp = delta;
    if ( prm.output_lp_hz>0.0 && prm.dt>0.0 )
    {
	const double sigma_s = 1.0/( 2.0*PI*prm.output_lp_hz );
	const int win = std::max( 3, (int)( 2.0*sigma_s/prm.dt )|1 );
	for ( int b=0; b<np; b++ )
	{
	    std::vector<float> seg( delta.begin()+(size_t)b*n,
				    delta.begin()+(size_t)(b+1)*n );
	    seg = smoothLF( seg, win );
	    for ( int k=0; k<n; k++ ) dLp[(size_t)b*n+k] = seg[k];
	}
    }

    // M3：ρ 扰动额外强低通（比通用输出低通更狠），抑制密度震荡
    if ( np>=3 && prm.rho_lp_hz>0.0 && prm.dt>0.0 )
    {
	const double sigma_s = 1.0/( 2.0*PI*prm.rho_lp_hz );
	const int win = std::max( 3, (int)( 2.0*sigma_s/prm.dt )|1 );
	std::vector<float> seg( dLp.begin()+(size_t)2*n,
				dLp.begin()+(size_t)3*n );
	seg = smoothLF( seg, win );
	for ( int k=0; k<n; k++ ) dLp[(size_t)2*n+k] = seg[k];
    }

    // 反演后曲线
    res.lnp.assign( n, 0.f ); res.lns.assign( n, 0.f ); res.lnr.assign( n, 0.f );
    for ( int k=0; k<n; k++ )
    {
	res.lnp[k] = lnp_lf[k] + dLp[k];
	res.lns[k] = lns_lf[k] + dLp[n+k];
	if ( np>=3 )
	{
	    double rho = std::exp( (double)( lnr_lf[k] + dLp[(size_t)2*n+k] ) );
	    // M3：密度硬范围钳制（防 Vp/Vs 尾部异常）
	    if ( prm.rho_min>0.0 ) rho = std::max( rho, prm.rho_min );
	    if ( prm.rho_max>0.0 ) rho = std::min( rho, prm.rho_max );
	    res.lnr[k] = (float)std::log( std::max(rho,1.0) );
	}
	else
	    res.lnr[k] = lnr_lf[k];
    }

    // 反演后合成道与残差
    res.synthetic.assign( angles.size(), std::vector<float>() );
    res.residual.assign( angles.size(), std::vector<float>() );
    double after2 = 0.0; long afterN = 0;
    for ( size_t a=0; a<angles.size(); a++ )
    {
	res.synthetic[a] = forwardTrace( res.lnp, res.lns, res.lnr,
					 angles[a].angle_deg, angles[a].wavelet );
	res.residual[a].assign( n, 0.f );
	for ( int k=0; k<n; k++ )
	{
	    const double d = (double)angles[a].data[k] - (double)res.synthetic[a][k];
	    res.residual[a][k] = (float)d;
	    after2 += d*d; afterN++;
	}
    }
    res.resid_rms_after = afterN>0 ? std::sqrt( after2/(double)afterN ) : 0.0;
    res.resid_drop_pct = res.resid_rms_before>1e-12
	? 100.0*( 1.0 - res.resid_rms_after/res.resid_rms_before ) : 0.0;
    res.ok = true;
    char buf[256];
    std::snprintf( buf, sizeof(buf),
	"AVO OK: n=%d np=%d angles=%zu lambda=%.6g iters=%d | resid %.5g -> %.5g (drop %.1f%%)",
	n, np, angles.size(), prm.lambda, prm.cg_iters,
	res.resid_rms_before, res.resid_rms_after, res.resid_drop_pct );
    res.report = buf;
    return true;
}

} // namespace GeoDevAVO
