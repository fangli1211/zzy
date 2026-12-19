/*+
 M2 独立自测：不依赖 OpendTect/Qt，直接编译 geodevkitavo.cc + 本文件运行。
 合成楔状模型 -> Aki-Richards 多角度正演（加噪）-> 固定 ρ 的 Zp/Zs 反演。
 输出恢复相关、残差下降，与 M1 Python 原型对照。
 编译：cl /EHsc /O2 /utf-8 m2_avo_selftest.cc geodevkitavo.cc /Fe:m2_avo_selftest.exe
-*/
#include "geodevkitavo.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace GeoDevAVO;

static const int N = 401;
static const double DT = 0.004;
static const double ANGLES[] = { 5.0, 15.0, 25.0, 35.0 };
static const int NANG = 4;
static const double WAVE_HZ = 30.0;
static const double NOISE = 0.10;
static unsigned rng_state = 20261219u;
static double urand()
{
    rng_state = rng_state*1664525u + 1013904223u;
    return (double)(rng_state & 0x00ffffff)/(double)0x01000000;
}
static double grand()
{
    double u1 = std::max(urand(),1e-12), u2 = urand();
    return std::sqrt(-2.0*std::log(u1))*std::cos(2.0*3.14159265358979323846*u2);
}

static double corr( const std::vector<float>& a, const std::vector<float>& b )
{
    double ma=0.0, mb=0.0;
    for ( int i=0; i<N; i++ ) { ma+=a[i]; mb+=b[i]; }
    ma/=N; mb/=N;
    double sa=0.0, sb=0.0, cv=0.0;
    for ( int i=0; i<N; i++ )
    {
	double da=a[i]-ma, db=b[i]-mb;
	sa+=da*da; sb+=db*db; cv+=da*db;
    }
    return ( sa>0.0 && sb>0.0 ) ? cv/std::sqrt(sa*sb) : 0.0;
}

static double energy( const std::vector<float>& v )
{
    double s=0.0; for ( float x : v ) s+=(double)x*x; return s;
}

static void runCase( const char* label, double noise, int np, double lambda,
		     double output_lp_hz, bool noise_free,
		     double lambda_rho_factor, double rho_lp_hz,
		     double rho_min, double rho_max,
		     double& zp_corr, double& zs_corr, double& rho_corr,
		     double& vpvs_mean, double& rms_drop )
{
    rng_state = 20261219u;
    // 真值 ln 曲线
    std::vector<float> zt( N, 8.0e6f ), zst( N, 4.5e6f ), rt( N, 2300.f );
    const int ifc[4] = { 80, 160, 240, 320 };
    const double cz[4] = { 1.15, 0.90, 1.20, 0.88 };
    const double cs[4] = { 1.10, 0.92, 1.15, 0.90 };
    const double cr[4] = { 1.03, 0.98, 1.04, 0.97 };
    for ( int i=0; i<4; i++ )
	for ( int k=ifc[i]; k<N; k++ )
	{
	    zt[k]=(float)(zt[k]*cz[i]);
	    zst[k]=(float)(zst[k]*cs[i]);
	    rt[k]=(float)(rt[k]*cr[i]);
	}
    std::vector<float> lnp(N), lns(N), lnr(N);
    for ( int k=0; k<N; k++ )
    { lnp[k]=(float)std::log(zt[k]); lns[k]=(float)std::log(zst[k]); lnr[k]=(float)std::log(rt[k]); }

    // 低频背景（窗口 81 样点，与 M1 一致）
    std::vector<float> lf_zp = smoothLF( zt, 81 ), lf_zs = smoothLF( zst, 81 ),
		       lf_rho = smoothLF( rt, 81 );
    std::vector<float> lp(N), ls(N), lr(N);
    for ( int k=0; k<N; k++ )
    { lp[k]=(float)std::log(lf_zp[k]); ls[k]=(float)std::log(lf_zs[k]); lr[k]=(float)std::log(lf_rho[k]); }

    std::vector<float> wave = ricker( WAVE_HZ, DT, 61 );

    // 合成各角道（真值正演）+ 噪声
    std::vector<AngleTrace> angles;
    for ( int a=0; a<NANG; a++ )
    {
	AngleTrace tr;
	tr.angle_deg = ANGLES[a];
	tr.wavelet = wave;
	tr.weight = 1.0;
	tr.data = forwardTrace( lnp, lns, lnr, ANGLES[a], wave );
	if ( !noise_free && noise>0.0 )
	{
	    const double rms = std::sqrt( energy(tr.data)/N );
	    for ( int k=0; k<N; k++ )
		tr.data[k] = (float)( tr.data[k] + noise*rms*grand() );
	}
	angles.push_back( tr );
    }

    AVOParams prm;
    prm.nparams = np;
    prm.cg_iters = 150;
    prm.lambda = lambda;
    prm.dt = DT;
    prm.output_lp_hz = output_lp_hz;
    prm.use_const_gamma = true;
    prm.lambda_rho_factor = lambda_rho_factor;
    prm.rho_lp_hz = rho_lp_hz;
    prm.rho_min = rho_min;
    prm.rho_max = rho_max;
    AVOResult res;
    bool ok = invert( angles, lp, ls, lr, prm, res );

    // 恢复相关（线性域相关，与 M1 metrics 口径一致：exp 后比）
    std::vector<float> rz(N), rzs(N), rr(N);
    for ( int k=0; k<N; k++ )
    {
	rz[k]=(float)std::exp(res.lnp[k]);
	rzs[k]=(float)std::exp(res.lns[k]);
	rr[k]=(float)std::exp(res.lnr[k]);
    }
    zp_corr = corr( zt, rz );
    zs_corr = corr( zst, rzs );
    rho_corr = corr( rt, rr );
    // Vp/Vs = (Zp/ρ)/(Zs/ρ) = Zp/Zs（密度约掉），量级与均值稳定性指标
    double vvsum = 0.0;
    for ( int k=0; k<N; k++ ) vvsum += ( rz[k]>0 && rzs[k]>0 ) ? rz[k]/rzs[k] : 0.0;
    vpvs_mean = vvsum/(double)N;
    rms_drop = res.resid_drop_pct;

    printf( "[%s] ok=%d  Zp=%.4f  Zs=%.4f  Rho=%.4f  Vp/Vs=%.3f  resid drop %.1f%%\n",
	    label, ok?1:0, zp_corr, zs_corr, rho_corr, vpvs_mean, rms_drop );
}

int main()
{
    printf( "=== M3 Aki-Richards 三参数(Zp/Zs/Rho) + ρ 稳定性 selftest ===\n" );
    printf( "N=%d dt=%.3f angles=%d wavelet=%.0fHz noise=%.0f%%\n\n",
	    N, DT, NANG, WAVE_HZ, NOISE*100.0 );

    double zc, sc, rc, vv, rd;
    // 基线：M2 两参数（ρ 固定）
    printf( "-- M2 基线（ρ 固定）--\n" );
    runCase( "clean np=2",     0.0,  2, 1.0, 0.0, true,  1.0,0.0,0,0, zc,sc,rc,vv,rd );
    runCase( "noisy np=2",     NOISE,2, 1.0, 0.0, false, 1.0,0.0,0,0, zc,sc,rc,vv,rd );
    runCase( "noisy np=2 lp8", NOISE,2, 1.0, 8.0, false, 1.0,0.0,0,0, zc,sc,rc,vv,rd );

    // M3：三参数裸反演（预期 ρ 震荡）
    printf( "\n-- M3 三参数裸反演（无 ρ 约束）--\n" );
    runCase( "clean np=3",     0.0,  3, 1.0, 0.0, true,  1.0,0.0,0,0, zc,sc,rc,vv,rd );
    runCase( "noisy np=3 raw", NOISE,3, 1.0, 0.0, false, 1.0,0.0,0,0, zc,sc,rc,vv,rd );

    // M3：ρ 稳定性控制（放大正则 ×3 + ρ 强低通 3Hz + 硬范围 1800..2900）
    printf( "\n-- M3 三参数 + ρ 稳定控制（lambda_rho×3, rho_lp=3Hz, 1800..2900）--\n" );
    runCase( "noisy np=3 stab", NOISE,3, 1.0, 0.0, false, 3.0,3.0,1800.0,2900.0, zc,sc,rc,vv,rd );

    printf( "\nM1 参照: clean Zp≈0.958 Zs≈0.900; noisy(10%%) Zp≈0.948 Zs≈0.877 Rho≈0.792\n" );
    printf( "Alba Jason 量级参照: Zp 5.25e6 / Zs 2.17e6 / Rho 2214 / Vp/Vs 2.46\n" );
    return 0;
}
