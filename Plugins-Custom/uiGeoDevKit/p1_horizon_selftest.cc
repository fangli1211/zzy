/*+
 P1 层位对齐后处理独立自测（不依赖 OpendTect/Qt）。
 编译：cl /EHsc /O2 /utf-8 p1_horizon_selftest.cc geodevkitavo.cc /Fe:p1_horizon_selftest.exe

 验证三件事（复现 Alba 实测 p1_perm_test.py 的逻辑）：
   1) alpha=0 恒等（输出逐点等于输入）
   2) 合成"层位同相"信号 + 随机扰动：真层位对齐后，道间层位域一致性提升
   3) 打乱层位后，提升显著小于真层位（证明提升来自层位构造信息，非平滑伪影）
-*/
#include "geodevkitavo.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace GeoDevAVO;

static unsigned rng = 20261219u;
static double urand()
{
    rng = rng*1664525u + 1013904223u;
    return (double)(rng & 0x00ffffff)/(double)0x01000000;
}
static double grand()
{
    double u1=std::max(urand(),1e-12), u2=urand();
    return std::sqrt(-2.0*std::log(u1))*std::cos(2.0*3.14159265358979323846*u2);
}

// 层位域道间一致性：1 - 平均绝对偏离 / 信号RMS。越大越一致。
static double horizCoherence( const std::vector<float>& pert, int ntr, int nz,
                              const std::vector<double>& top,
                              const std::vector<double>& bot, double t0, double dt )
{
    const int NT=60;
    std::vector<double> sum(NT,0.0), cnt(NT,0.0);
    for ( int i=0; i<ntr; i++ )
    {
        if ( top[i]<=0 || bot[i]<=top[i] ) continue;
        for ( int k=0; k<nz; k++ )
        {
            double t=t0+k*dt;
            if ( t<top[i] || t>bot[i] ) continue;
            int j=(int)( (t-top[i])/(bot[i]-top[i])*(NT-1) );
            j = j<0?0:(j>=NT?NT-1:j);
            sum[j]+=pert[(size_t)i*nz+k]; cnt[j]++;
        }
    }
    double dev=0.0, sig=0.0, n=0;
    for ( int i=0; i<ntr; i++ )
        for ( int k=0; k<nz; k++ )
        {
            double t=t0+k*dt;
            if ( top[i]<=0 || bot[i]<=top[i] || t<top[i] || t>bot[i] ) continue;
            int j=(int)( (t-top[i])/(bot[i]-top[i])*(NT-1) );
            j = j<0?0:(j>=NT?NT-1:j);
            double avg=cnt[j]>0?sum[j]/cnt[j]:0.0;
            dev+=std::fabs((double)pert[(size_t)i*nz+k]-avg);
            sig+=(double)pert[(size_t)i*nz+k]*(double)pert[(size_t)i*nz+k];
            n++;
        }
    if ( n<1 || sig<1e-12 ) return 0.0;
    return 1.0 - (dev/n)/(std::sqrt(sig/n));
}

int main()
{
    printf( "=== P1 层位对齐后处理 selftest ===\n" );

    const int NTR=400, NZ=151;
    const double T0=1.612, DT=0.004;
    const double SIG=0.08, NOISE=0.30;
    const int NPAR=3;

    // 构造真层位：构造起伏 + 缓变（约 Alba 的 180ms 起伏量级）
    std::vector<double> top(NTR), bot(NTR);
    for ( int i=0; i<NTR; i++ )
    {
        double x=(double)i/NTR;
        top[i] = 1.712 + 0.09*std::sin(2.0*3.1415926*x);
        bot[i] = top[i] + 0.389;   // BaseOlig-100 -> Bluemarker+100 约 389ms
    }

    // 构造扰动：层位同相结构(f(τ)) + 30% 随机噪声。
    // 真值扰动只依赖 τ，因此层位对齐应能压制噪声、提升一致性。
    std::vector<std::vector<float> > p0( NPAR, std::vector<float>((size_t)NTR*NZ,0.f) );
    rng=20261219u;
    for ( int p=0; p<NPAR; p++ )
        for ( int i=0; i<NTR; i++ )
            for ( int k=0; k<NZ; k++ )
            {
                double t=T0+k*DT;
                double tau=(t-top[i])/(bot[i]-top[i]);
                double coherent = 0.35*std::sin(2.0*3.1415926*tau) + 0.20*std::cos(4.0*3.1415926*tau);
                coherent *= (p==0?1.0:(p==1?0.7:0.3));
                double noise = NOISE*grand();
                p0[p][(size_t)i*NZ+k] = (float)(SIG*(coherent+noise));
            }

    // --- 测试 1：alpha=0 恒等 ---
    {
        std::vector<std::vector<float> > pp=p0;
        HorizonAlignParams hp; hp.alpha=0.0; hp.t0=T0; hp.dt=DT; hp.nz=NZ; hp.ntr=NTR; hp.nparams=NPAR;
        int nv=alignToHorizon(pp,top,bot,hp);
        double maxdiff=0.0;
        for ( size_t i=0; i<pp[0].size(); i++ )
            maxdiff=std::max(maxdiff, std::fabs((double)pp[0][i]-(double)p0[0][i]));
        printf( "[1] alpha=0 恒等: 参与道=%d  maxdiff=%.3e  %s\n",
                nv, maxdiff, maxdiff<1e-9?"PASS":"FAIL" );
    }

    // --- 测试 2：真层位对齐提升一致性 ---
    double c0 = horizCoherence(p0[0],NTR,NZ,top,bot,T0,DT);
    std::vector<std::vector<float> > ptrue=p0;
    {
        HorizonAlignParams hp; hp.alpha=0.5; hp.t0=T0; hp.dt=DT; hp.nz=NZ; hp.ntr=NTR; hp.nparams=NPAR;
        alignToHorizon(ptrue,top,bot,hp);
    }
    double ctrue = horizCoherence(ptrue[0],NTR,NZ,top,bot,T0,DT);

    // --- 测试 3：打乱层位对齐，提升应显著变小 ---
    std::vector<double> shuf=top;
    rng=777u;
    for ( int i=NTR-1; i>0; i-- )
    {
        int j=(int)(urand()*(i+1));
        std::swap(shuf[i],shuf[j]);
    }
    std::vector<double> shufbot(NTR);
    for ( int i=0; i<NTR; i++ ) shufbot[i]=shuf[i]+0.389;
    std::vector<std::vector<float> > pshuf=p0;
    {
        HorizonAlignParams hp; hp.alpha=0.5; hp.t0=T0; hp.dt=DT; hp.nz=NZ; hp.ntr=NTR; hp.nparams=NPAR;
        alignToHorizon(pshuf,shuf,shufbot,hp);
    }
    double cshuf = horizCoherence(pshuf[0],NTR,NZ,top,bot,T0,DT); // 用真层位评估一致性

    printf( "[2] 层位域一致性: 基线=%.4f  真层位对齐=%.4f  打乱层位对齐=%.4f\n",
            c0, ctrue, cshuf );
    printf( "    真层位提升=%+.4f  打乱提升=%+.4f  %s\n",
            ctrue-c0, cshuf-c0,
            (ctrue-c0)>(cshuf-c0)+0.01 ? "PASS(真层位)>打乱" : "FAIL" );

    const bool ok = (ctrue-c0)>(cshuf-c0)+0.01;
    printf( "\n结果: %s\n", ok?"ALL PASS":"CHECK FAILED" );
    return ok?0:1;
}
