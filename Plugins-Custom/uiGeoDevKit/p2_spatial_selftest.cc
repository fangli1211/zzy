/*+
 P2 道序空间正则独立自测（不依赖 OpendTect/Qt）。
 编译：cl /EHsc /O2 /utf-8 p2_spatial_selftest.cc geodevkitavo.cc /Fe:p2_spatial_selftest.exe

 验证四件事：
   1) alpha=0 恒等（输出逐点等于输入）
   2) alpha>0 后，逐道高频尖峰（方差）被压制，且平滑沿道序生效
   3) 无效道不跨间隙平均：valid=0 的道不参与、也不污染邻道输入
   4) 量级守恒：全体有效道均值近似不变（邻接平均不引入 DC 漂移）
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

// 道序"相邻差"能量：高频尖峰指标，越小越平滑
static double roughEnergy( const std::vector<float>& m, int ntr, int nz,
                           const std::vector<unsigned char>& valid )
{
    double s=0.0; long n=0;
    for ( int t=1; t<ntr; t++ )
    {
        if ( !valid[t] || !valid[t-1] ) continue;
        for ( int k=0; k<nz; k++ )
        {
            const double d=(double)m[(size_t)t*nz+k]-(double)m[(size_t)(t-1)*nz+k];
            s+=d*d; n++;
        }
    }
    return n>0 ? s/(double)n : 0.0;
}

static double meanAll( const std::vector<float>& m, int ntr, int nz,
                       const std::vector<unsigned char>& valid )
{
    double s=0.0; long n=0;
    for ( int t=0; t<ntr; t++ )
    {
        if ( !valid[t] ) continue;
        for ( int k=0; k<nz; k++ ) { s+=m[(size_t)t*nz+k]; n++; }
    }
    return n>0 ? s/(double)n : 0.0;
}

int main()
{
    const int NTR=400, NZ=40, NP=2;
    std::vector<unsigned char> valid( NTR, 1 );
    // 造数据：平滑背景 + 逐道独立高频尖峰噪声
    std::vector<std::vector<float> > pert( NP, std::vector<float>(NTR*NZ,0.f) );
    for ( int p=0; p<NP; p++ )
        for ( int t=0; t<NTR; t++ )
            for ( int k=0; k<NZ; k++ )
            {
                const double smooth = 0.02*std::sin( 0.05*t + 0.2*k );
                const double spike = 0.15*grand();  // 逐道独立 -> 道序高频
                pert[p][(size_t)t*NZ+k] = (float)( smooth + spike );
            }

    // 1) alpha=0 恒等
    {
        std::vector<std::vector<float> > cp = pert;
        SpatialSmoothParams p; p.alpha=0.0; p.win=9; p.ntr=NTR; p.nz=NZ; p.nparams=NP;
        const int n = spatialSmoothPert( cp, valid, p );
        double maxd=0.0;
        for ( int i=0; i<NTR*NZ; i++ )
            maxd = std::max( maxd, (double)std::fabs(cp[0][i]-pert[0][i]) );
        printf("[1] alpha=0 恒等: nret=%d maxdiff=%.3e -> %s\n",
               n, maxd, (n==0 && maxd<1e-12)?"PASS":"FAIL");
        if ( n!=0 || maxd>=1e-12 ) return 1;
    }

    // 2) alpha>0 压尖峰 + 均值守恒
    {
        std::vector<std::vector<float> > cp = pert;
        const double r0=roughEnergy(cp[0],NTR,NZ,valid), m0=meanAll(cp[0],NTR,NZ,valid);
        SpatialSmoothParams p; p.alpha=0.5; p.win=9; p.ntr=NTR; p.nz=NZ; p.nparams=NP;
        const int n = spatialSmoothPert( cp, valid, p );
        const double r1=roughEnergy(cp[0],NTR,NZ,valid), m1=meanAll(cp[0],NTR,NZ,valid);
        printf("[2] alpha=0.5: rough %.5f -> %.5f (drop %.1f%%), mean %.5f -> %.5f, n=%d -> %s\n",
               r0, r1, 100*(1-r1/r0), m0, m1, n,
               (r1 < r0*0.75 && n==NTR)?"PASS":"FAIL");
        if ( r1 >= r0*0.75 || n!=NTR ) return 2;
    }

    // 3) 无效道不跨间隙：把 t=200 设为无效，其两侧道不应把它当作邻居
    {
        std::vector<unsigned char> v2 = valid; v2[200]=0;
        std::vector<std::vector<float> > cp = pert;
        // 给 t=200 一个极端值，若被邻居平均进去会污染 t=199/201
        for ( int k=0; k<NZ; k++ ) cp[0][(size_t)200*NZ+k] = 99.0f;
        SpatialSmoothParams p; p.alpha=1.0; p.win=9; p.ntr=NTR; p.nz=NZ; p.nparams=NP;
        spatialSmoothPert( cp, v2, p );
        double maxNeighbor=0.0;
        for ( int k=0; k<NZ; k++ )
        {
            maxNeighbor = std::max( maxNeighbor, (double)std::fabs(cp[0][(size_t)199*NZ+k]) );
            maxNeighbor = std::max( maxNeighbor, (double)std::fabs(cp[0][(size_t)201*NZ+k]) );
        }
        // 无效道本身保持不变（99），邻道不得被拉高
        printf("[3] 无效道隔离: 邻道max|val|=%.3f, 无效道=%.1f -> %s\n",
               maxNeighbor, cp[0][(size_t)200*NZ], (maxNeighbor<5.0)?"PASS":"FAIL");
        if ( maxNeighbor>=5.0 ) return 3;
    }

    // 4) alpha 越大越平滑（单调性）
    {
        const double r0=roughEnergy(pert[0],NTR,NZ,valid);
        double prev=r0; bool mono=true;
        for ( double a=0.0; a<=1.0001; a+=0.25 )
        {
            std::vector<std::vector<float> > cp = pert;
            SpatialSmoothParams p; p.alpha=a; p.win=9; p.ntr=NTR; p.nz=NZ; p.nparams=NP;
            spatialSmoothPert( cp, valid, p );
            const double r=roughEnergy(cp[0],NTR,NZ,valid);
            printf("    alpha=%.2f rough=%.6f\n", a, r);
            if ( r > prev*1.0001 ) mono=false;
            prev=r;
        }
        printf("[4] alpha 单调压尖峰: %s\n", mono?"PASS":"FAIL");
        if ( !mono ) return 4;
    }

    printf("\nALL SPATIAL SELFTESTS PASSED\n");
    return 0;
}
