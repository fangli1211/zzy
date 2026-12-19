// P2' 目标函数内耦合（块 Jacobi）独立自测：纯 STL，MSVC 可直接编译。
#include "geodevkitavo.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <numeric>

using namespace GeoDevAVO;

static int failures=0;
static void chk( bool ok, const char* msg )
{
    std::printf( "  [%s] %s\n", ok?"PASS":"FAIL", msg );
    if ( !ok ) failures++;
}

int main()
{
    const int ntr=7, nz=40, nang=2, np=2;
    std::vector<float> wav_n = ricker( 30.0, 0.004, 41 );
    std::vector<float> wav_f = ricker( 30.0, 0.004, 41 );

    // 低频模型：常数背景
    std::vector<std::vector<float> > lp(ntr,std::vector<float>(nz,1.6e6f));
    std::vector<std::vector<float> > ls(ntr,std::vector<float>(nz,8.0e5f));
    std::vector<std::vector<float> > lr(ntr,std::vector<float>(nz,2200.f));
    // 把常数 lnp 转成 ln 域（上述是阻抗值，需取 log）
    for ( int t=0; t<ntr; t++ )
	for ( int k=0; k<nz; k++ )
	{
	    lp[t][k]=std::log(1.6e6f); ls[t][k]=std::log(8.0e5f); lr[t][k]=std::log(2200.f);
	}

    // 构造"真实"扰动：道序平滑 + 小噪声，使空间耦合应改善邻道相似性
    std::vector<std::vector<float> > dtrue((size_t)np,std::vector<float>((size_t)ntr*nz,0.f));
    for ( int t=0; t<ntr; t++ )
	for ( int k=0; k<nz; k++ )
	{
	    // 反射系数型稀疏尖峰（用 sin 制造层状），道序缓慢漂移
	    float r = (k%11==0)? 0.06f*std::sin((float)k*0.3f) : 0.f;
	    float drift = 0.01f*t;
	    dtrue[0][(size_t)t*nz+k]=r+drift;
	    dtrue[1][(size_t)t*nz+k]=0.6f*r+0.5f*drift;
	}
    // 合成观测：d = forwardTrace(ln_lf + dtrue)（近似线性）
    std::vector<std::vector<std::vector<float> > > obs(ntr,std::vector<std::vector<float> >(nang));
    for ( int t=0; t<ntr; t++ )
    {
	std::vector<float> lnpo(nz), lnso(nz), lnro(nz);
	for ( int k=0; k<nz; k++ )
	{
	    lnpo[k]=lp[t][k]+dtrue[0][(size_t)t*nz+k];
	    lnso[k]=ls[t][k]+dtrue[1][(size_t)t*nz+k];
	    lnro[k]=lr[t][k];
	}
	obs[t][0]=forwardTrace(lnpo,lnso,lnro,8.5,wav_n);
	obs[t][1]=forwardTrace(lnpo,lnso,lnro,30.0,wav_f);
    }

    std::vector<std::vector<AngleTrace> > angles(ntr,std::vector<AngleTrace>(nang));
    for ( int t=0; t<ntr; t++ )
    {
	angles[t][0].angle_deg=8.5; angles[t][0].weight=1.0;
	angles[t][0].wavelet=wav_n; angles[t][0].data=obs[t][0];
	angles[t][1].angle_deg=30.0; angles[t][1].weight=1.0;
	angles[t][1].wavelet=wav_f; angles[t][1].data=obs[t][1];
    }
    std::vector<unsigned char> valid(ntr,1);
    valid[3]=0; // 无效道，测隔离

    AVOParams ap; ap.nparams=np; ap.cg_iters=80; ap.lambda=0.12; ap.use_const_gamma=true;

    std::printf("\n=== TEST 1: 无耦合退化为独立反演 ===\n");
    CoupledInvertParams c0; c0.use_jacobi=false;
    std::vector<std::vector<float> > p0;
    int n0=invertCoupled(angles,lp,ls,lr,valid,ap,c0,p0);
    chk(n0==ntr-1,"有效道数=ntr-1");
    // 与逐道 invert 对比
    float maxdiff=0.f;
    for ( int t=0; t<ntr; t++ )
    {
	if ( !valid[t] ) continue;
	AVOResult ar;
	invert(angles[t],lp[t],ls[t],lr[t],ap,ar);
	for ( int k=0; k<nz; k++ )
	{
	    maxdiff=std::max(maxdiff,std::fabs(p0[0][(size_t)t*nz+k]-(float)(ar.lnp[k]-lp[t][k])));
	    maxdiff=std::max(maxdiff,std::fabs(p0[1][(size_t)t*nz+k]-(float)(ar.lns[k]-ls[t][k])));
	}
    }
    std::printf("     max|Δ| vs invert = %.3e\n",maxdiff);
    chk(maxdiff<3e-3f,"无耦合路径与 invert 一致(<3e-3)");

    std::printf("\n=== TEST 2: 耦合提升道序相似性（真实信号被强化）===\n");
    CoupledInvertParams c1; c1.use_jacobi=true; c1.mu=0.4; c1.deg=2.0;
    c1.niter=8; c1.win=5;
    std::vector<std::vector<float> > p1;
    int n1=invertCoupled(angles,lp,ls,lr,valid,ap,c1,p1);
    chk(n1==ntr-1,"耦合路径有效道数=ntr-1");

    // 计算邻道扰动差（越小越平滑）。真实扰动本身平滑，耦合应降低邻道差。
    auto neighdiff=[&](const std::vector<std::vector<float> >& p)->double{
	double s=0; int c=0;
	for ( int t=0; t+1<ntr; t++ )
	{
	    if ( !valid[t] || !valid[t+1] ) continue;
	    for ( int k=0; k<nz; k++ )
	    {
		s+=std::pow((double)p[0][(size_t)t*nz+k]-(double)p[0][(size_t)(t+1)*nz+k],2);
		c++;
	    }
	}
	return c>0?s/c:0;
    };
    double d0=neighdiff(p0), d1=neighdiff(p1);
    std::printf("     邻道差: 无耦合 %.6e -> 耦合 %.6e (降 %.1f%%)\n",
		d0,d1,d0>0?100.0*(1-d1/d0):0.0);
    chk(d1<d0,"耦合降低邻道扰动差");

    std::printf("\n=== TEST 3: 无效道隔离 + 数值有限 ===\n");
    bool finite=true;
    for ( int p=0; p<np; p++ )
	for ( size_t i=0; i<p1[p].size(); i++ )
	    if ( !std::isfinite(p1[p][i]) ) finite=false;
    chk(finite,"所有扰动有限");
    bool zero3=true;
    for ( int p=0; p<np; p++ )
	for ( int k=0; k<nz; k++ )
	    if ( p1[p][(size_t)3*nz+k]!=0.f ) zero3=false;
    chk(zero3,"无效道(3)扰动保持0");

    std::printf("\n=== %s (%d failures) ===\n",failures?"FAILED":"ALL PASS",failures);
    return failures?1:0;
}
