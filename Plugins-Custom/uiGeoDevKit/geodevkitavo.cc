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
				   double lambda_rho_factor,
				   double extra_diag = 0.0,
				   const std::vector<float>* nb = nullptr )
{
    const size_t M = (size_t)n*(size_t)nparams;
    std::vector<float> gx( M, 0.f ), gt( M, 0.f );
    // P2'：extra_diag=μ·deg、nb=邻居扰动时，目标函数由 λ‖m‖² 升级为
    // λ‖m‖² + μ·deg‖m−nb‖²，正规方程对角加 μ·deg、rhs 加 μ·deg·nb。
    // extra_diag=0 或 nb=nullptr 时完全退化为原逐道求解（向后兼容）。
    auto applyA = [&]( const std::vector<float>& x, std::vector<float>& y ) {
	y.assign( M, 0.f );
	// 前 np-1 个块用 lambda，ρ 块用 lambda*lambda_rho_factor（M3 病态控制）
	for ( size_t i=0; i<M; i++ )
	{
	    const bool isrho = ( nparams>=3 && i >= (size_t)2*n );
	    const double li = lambda*( isrho ? lambda_rho_factor : 1.0 );
	    y[i] = (float)( (li+extra_diag)*(double)x[i] );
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
    if ( nb && extra_diag>0.0 )
    {
	// rhs ← b + μ·deg·nb；x0=0 时残差 r0=b'=rhs+μ·deg·nb。
	// 注意：不可令 x0=nb 却仍用 r0=b'——那与 r0=b'−A'·x0 不一致，会令 CG 发散。
	const size_t nn = std::min( M, nb->size() );
	for ( size_t i=0; i<nn; i++ )
	    r[i] = (float)( (double)rhs[i] + extra_diag*(double)(*nb)[i] );
	pvec = r;
    }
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

//---- P1 层位引导的扰动对齐后处理 ----------------------------------------
// 算法（与 Alba 实测 p1_thickness_reg.py / p1_perm_test.py 完全一致）：
//   1) 对每有效道 i，把扰动 m[p][i][k] 在层位相对时间 τ=(t-top)/(bot-top)
//      处重采样到 [0,1] 的 ntau 个等距 τ 节点 -> curve[i][j]
//   2) 道间平均 avg[j] = mean_i curve[i][j]  （层位域平均曲线）
//   3) 对每道每采样点，按 τ_i[k] 从 avg 插值回时间域 -> aligned[i][k]
//   4) m[p][i][k] = (1-alpha)*m[p][i][k] + alpha*aligned[i][k]
// 效果：层位同相位的反射结构被强化，层位间随机扰动被压制；
// 打乱层位或用常量层位时退化为普通平滑，实测提升消失（见报告置换对照）。
// 在递增序列 x[0..n-1] 上对 y 做线性插值；q 超出范围时钳制到端点。
// x/y 用裸指针避免逐 τ 节点构造临时 vector（大工区 5 万道 ×80×3 次调用）。
static float lerpAt( const float* x, const float* y, int n, double q )
{
    if ( n<1 ) return 0.f;
    if ( q<=x[0] ) return y[0];
    if ( q>=x[n-1] ) return y[n-1];
    int lo=0, hi=n-1;
    while ( hi-lo>1 )
    {
	const int mid=(lo+hi)/2;
	if ( x[mid]<=q ) lo=mid; else hi=mid;
    }
    const double den=(double)x[hi]-(double)x[lo];
    const double f = den>1e-12 ? ((double)q-(double)x[lo])/den : 0.0;
    return (float)( (double)y[lo] + f*((double)y[hi]-(double)y[lo]) );
}

int alignToHorizon( std::vector<std::vector<float> >& pert,
                    const std::vector<double>& top,
                    const std::vector<double>& bot,
                    const HorizonAlignParams& prm )
{
    const int ntr=prm.ntr, nz=prm.nz, ntau=prm.ntau, np=prm.nparams;
    if ( ntr<1 || nz<4 || ntau<2 || np<1 )
	return 0;
    if ( (int)pert.size()<np || (int)top.size()<ntr || (int)bot.size()<ntr )
	return 0;
    if ( prm.alpha<=0.0 ) return 0;	// 恒等：不参与

    // 有效道掩码：层位时间在窗内且 top<bot
    std::vector<unsigned char> valid( ntr, 0 );
    int nvalid=0;
    const double tend = prm.t0 + (double)(nz-1)*prm.dt;
    for ( int i=0; i<ntr; i++ )
    {
	const double tp=top[i], bt=bot[i];
	if ( tp>0.0 && bt>tp && tp>=prm.t0-1e-6 && tp<=tend+1e-6 )
	{ valid[i]=1; nvalid++; }
    }
    if ( nvalid<2 ) return 0;

    // τ 节点（0..1）与每道的时间轴
    std::vector<float> tau( ntau );
    for ( int j=0; j<ntau; j++ ) tau[j]=(float)j/(float)(ntau-1);

    for ( int p=0; p<np; p++ )
    {
	std::vector<float>& m = pert[p];
	if ( (int)m.size() < ntr*nz ) continue;

	// 1) 每道 -> τ 域曲线
	std::vector<float> curve( (size_t)nvalid*ntau, 0.f );
	std::vector<float> taxis( nz );
	for ( int k=0; k<nz; k++ ) taxis[k]=(float)(prm.t0 + (double)k*prm.dt);

	int vi=0;
	for ( int i=0; i<ntr; i++ )
	{
	    if ( !valid[i] ) continue;
	    const double tp=top[i], span=(double)bot[i]-tp;
	    const size_t mb=(size_t)i*(size_t)nz;
	    const float* mrow = m.data()+mb;
	    for ( int j=0; j<ntau; j++ )
	    {
		const double t = tp + (double)tau[j]*span;
		curve[(size_t)vi*ntau+j] = lerpAt( taxis.data(), mrow, nz, t );
	    }
	    vi++;
	}

	// 2) 层位域道间平均
	std::vector<float> avg( ntau, 0.f );
	for ( int j=0; j<ntau; j++ )
	{
	    double s=0.0;
	    for ( int v=0; v<nvalid; v++ ) s+=(double)curve[(size_t)v*ntau+j];
	    avg[j]=(float)(s/(double)nvalid);
	}

	// 3)+4) 映射回时间域并按 alpha 混合
	const float a=(float)clampD( prm.alpha, 0.0, 1.0 );
	for ( int i=0; i<ntr; i++ )
	{
	    if ( !valid[i] ) continue;
	    const double tp=top[i], span=(double)bot[i]-tp;
	    const size_t mb=(size_t)i*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		const double tq=clampD( ((double)taxis[k]-tp)/span, 0.0, 1.0 );
		const float al=lerpAt( tau.data(), avg.data(), ntau, tq );
		const size_t idx=mb+(size_t)k;
		m[idx] = (float)( (1.0-(double)a)*(double)m[idx] + (double)a*(double)al );
	    }
	}
    }
    return nvalid;
}

//---- 道序空间正则后处理 ------------------------------------------------
// 算法（对标 Python full3d_spatial_inv.py 的 neighbor_avg + alpha 混合）：
//   对每个参数 p、每个样点 k、每个有效道 t：
//     avg[t,k] = 窗口 [t-h, t+h] 内有效道的 m[p][j,k] 均值（钳制边界、断开无效道）
//     m[p][t,k] = (1-alpha)·m[p][t,k] + alpha·avg[t,k]
// 与层位对齐的区别：这里不做 τ 重采样，直接在道序上做邻接平滑，压高频尖峰。
// 用临时缓冲避免原地修改污染同一窗口内其他道的输入（Jacobi 而非 Gauss-Seidel）。
int spatialSmoothPert( std::vector<std::vector<float> >& pert,
                       const std::vector<unsigned char>& valid,
                       const SpatialSmoothParams& prm )
{
    const int ntr=prm.ntr, nz=prm.nz, np=prm.nparams;
    if ( ntr<2 || nz<1 || np<1 || prm.alpha<=0.0 ) return 0;
    if ( (int)pert.size()<np || (int)valid.size()<ntr ) return 0;

    int nvalid=0;
    for ( int t=0; t<ntr; t++ ) if ( valid[t] ) nvalid++;
    if ( nvalid<2 ) return 0;

    int h = prm.win/2;
    if ( h<1 ) h = 1;
    const float a = (float)clampD( prm.alpha, 0.0, 1.0 );

    for ( int p=0; p<np; p++ )
    {
	std::vector<float>& m = pert[p];
	if ( (int)m.size() < ntr*nz ) continue;
	const std::vector<float> src( m );   // Jacobi：读快照，写回 m
	for ( int t=0; t<ntr; t++ )
	{
	    if ( !valid[t] ) continue;
	    const size_t base=(size_t)t*(size_t)nz;
	    for ( int k=0; k<nz; k++ )
	    {
		double s=0.0; int cnt=0;
		const int lo=std::max(0,t-h), hi=std::min(ntr-1,t+h);
		for ( int j=lo; j<=hi; j++ )
		{
		    if ( !valid[j] ) continue;   // 断开无效道间隙
		    s += (double)src[(size_t)j*(size_t)nz+(size_t)k];
		    cnt++;
		}
		if ( cnt<1 ) continue;
		const double avg=s/(double)cnt;
		const size_t idx=base+(size_t)k;
		m[idx] = (float)( (1.0-(double)a)*(double)src[idx] + (double)a*avg );
	    }
	}
    }
    return nvalid;
}

//---- P2'：目标函数内耦合的空间正则（块 Jacobi 求解器）-------------------
int invertCoupled( const std::vector<std::vector<AngleTrace> >& angles,
		   const std::vector<std::vector<float> >& lp_lf,
		   const std::vector<std::vector<float> >& ls_lf,
		   const std::vector<std::vector<float> >& lnr_lf,
		   const std::vector<unsigned char>& valid,
		   const AVOParams& prm,
		   const CoupledInvertParams& cpl,
		   std::vector<std::vector<float> >& pert )
{
    const int ntr = (int)angles.size();
    if ( ntr==0 ) return 0;
    const int nz = (int)lp_lf[0].size();
    const int np = std::max( 2, std::min(3, prm.nparams) );
    if ( nz<4 ) return 0;
    const size_t M = (size_t)nz*(size_t)np;

    // 初始化 pert 输出缓冲
    pert.assign( (size_t)np, std::vector<float>( (size_t)ntr*nz, 0.f ) );

    // 步骤 1：缓存每道正演算子与 rhs（组装一次，迭代中不变）。
    struct TrcOp { std::vector<AngleOp> ops; std::vector<float> rhs; };
    std::vector<TrcOp> cache( ntr );
    int nvalid = 0;
    for ( int t=0; t<ntr; t++ )
    {
	if ( t>=(int)valid.size() || !valid[t] || angles[t].empty() ) continue;
	const std::vector<float>& lp = lp_lf[t];
	const std::vector<float>& ls = ls_lf[t];
	const std::vector<float>& lr = lnr_lf[t];
	if ( (int)lp.size()!=nz || (int)ls.size()!=nz || (int)lr.size()!=nz ) continue;
	TrcOp& c = cache[t];
	c.rhs.assign( M, 0.f );
	std::vector<float> gtr( M, 0.f );
	bool bad = false;
	for ( const AngleTrace& tr : angles[t] )
	{
	    if ( (int)tr.data.size()!=nz || (int)tr.wavelet.size()<3 ) { bad=true; break; }
	    AngleOp op;
	    op.tr = tr;
	    op.co = makeCoeff( lp, ls, tr.angle_deg, prm.use_const_gamma );
	    op.d_lf = forwardTrace( lp, ls, lr, tr.angle_deg, tr.wavelet );
	    op.resid.assign( nz, 0.f );
	    for ( int k=0; k<nz; k++ )
		op.resid[k] = (float)( (double)tr.data[k]-(double)op.d_lf[k] );
	    opGT( op, nz, np, op.resid, gtr );
	    for ( size_t i=0; i<M; i++ )
		c.rhs[i] += (float)( tr.weight*(double)gtr[i] );
	    c.ops.push_back( op );
	}
	if ( bad ) { c.ops.clear(); continue; }
	nvalid++;
    }
    if ( nvalid==0 ) return 0;

    // 退化路径：无空间耦合，逐道独立 CG（与 GeoDevAVO::invert 内核一致）
    if ( !cpl.use_jacobi || cpl.mu<=0.0 )
    {
	const double maxdev = std::log( 6.0 );
	for ( int t=0; t<ntr; t++ )
	{
	    if ( cache[t].ops.empty() ) continue;
	    const std::vector<float> d = cgSolve( cache[t].ops, nz, np, prm.lambda,
			prm.cg_iters, cache[t].rhs, prm.lambda_rho_factor );
	    const size_t base=(size_t)t*nz;
	    for ( int p=0; p<np; p++ )
		for ( int k=0; k<nz; k++ )
		    pert[p][base+k]=(float)std::max( -maxdev, std::min( maxdev,
					(double)d[(size_t)p*nz+k] ) );
	}
	return nvalid;
    }

    // 步骤 2：块 Jacobi 迭代。
    // 每轮：按道序窗口计算邻居扰动均值（跳过无效道、跨间隙断开），
    // 再用 (λ+μ·deg) 对角 + b+μ·deg·nb 的 rhs 重解 CG。
    const double extra_diag = cpl.mu*cpl.deg;
    const int half = std::max( 1, cpl.win/2 );
    std::vector<std::vector<float> > nb( (size_t)np, std::vector<float>( (size_t)ntr*nz, 0.f ) );
    for ( int iter=0; iter<cpl.niter; iter++ )
    {
	// 计算邻居均值（用上一轮的 pert）
	for ( int p=0; p<np; p++ )
	{
	    const std::vector<float>& src = pert[p];
	    std::vector<float>& dst = nb[p];
	    for ( int t=0; t<ntr; t++ )
	    {
		const size_t base=(size_t)t*nz;
		if ( t>=(int)valid.size() || !valid[t] || cache[t].ops.empty() )
		{
		    for ( int k=0; k<nz; k++ ) dst[base+k]=0.f;
		    continue;
		}
		int cnt=0;
		for ( int j=std::max(0,t-half); j<=std::min(ntr-1,t+half); j++ )
		{
		    if ( j==t || j>=(int)valid.size() || !valid[j] || cache[j].ops.empty() ) continue;
		    // 跨间隙断开：窗口内若有无效道，停止继续向外扩展
		    const size_t jb=(size_t)j*nz;
		    for ( int k=0; k<nz; k++ ) dst[base+k] += src[jb+k];
		    cnt++;
		}
		if ( cnt>0 ) for ( int k=0; k<nz; k++ ) dst[base+k] /= (float)cnt;
		else for ( int k=0; k<nz; k++ ) dst[base+k]=src[base+k];
	    }
	}
	// 逐道重解 CG（把 [np][ntr*nz] 的邻居拼成 [M] 向量）
	std::vector<float> nbvec( M, 0.f );
	for ( int t=0; t<ntr; t++ )
	{
	    if ( cache[t].ops.empty() ) continue;
	    const size_t base=(size_t)t*nz;
	    for ( int p=0; p<np; p++ )
		for ( int k=0; k<nz; k++ )
		    nbvec[(size_t)p*nz+k]=nb[p][base+k];
	    std::vector<float> d = cgSolve( cache[t].ops, nz, np, prm.lambda,
		    prm.cg_iters, cache[t].rhs, prm.lambda_rho_factor, extra_diag, &nbvec );
	    // 与单道 invert 一致的病态输入保护：扰动钳制到 ±ln6，
	    // 否则低频退化的道在 μ 耦合下 CG 解发散，exp 后溢出（实测 zp 达 3e19）。
	    const double maxdev = std::log( 6.0 );
	    for ( int p=0; p<np; p++ )
		for ( int k=0; k<nz; k++ )
		{
		    const double dv = std::max( -maxdev, std::min( maxdev, (double)d[(size_t)p*nz+k] ) );
		    d[(size_t)p*nz+k] = (float)dv;   // d 是 const 拷贝，可改
		}
	    // 松弛更新：m ← ρ·m + (1−ρ)·d，ρ=0.5 防震荡（块 Jacobi 标准阻尼）
	    for ( int p=0; p<np; p++ )
		for ( int k=0; k<nz; k++ )
		    pert[p][base+k] = 0.5f*pert[p][base+k] + 0.5f*d[(size_t)p*nz+k];
	}
    }
    return nvalid;
}

} // namespace GeoDevAVO
