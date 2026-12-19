/*+
 P1 层位对齐 C++/Python 数值一致性桥接测试（不依赖 OpendTect/Qt）。
 读二进制输入 -> 调 alignToHorizon -> 写二进制输出，供 Python 对比。

 输入 bridge_in.bin (小端):
   int32 ntr, nz, nparams
   float64 t0, dt, alpha
   int32 ntau
   float64 top[ntr], bot[ntr]
   float32 pert[nparams*ntr*nz]
 输出 bridge_out.bin:
   float32 pert[nparams*ntr*nz] (对齐后)
-*/
#include "geodevkitavo.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace GeoDevAVO;

template<typename T> static bool rd( FILE* f, T& v )
{ return fread(&v,sizeof(T),1,f)==1; }
template<typename T> static bool rdv( FILE* f, std::vector<T>& v, size_t n )
{ v.resize(n); return n==0 || fread(v.data(),sizeof(T),n,f)==n; }
template<typename T> static bool wr( FILE* f, const std::vector<T>& v )
{ return v.empty() || fwrite(v.data(),sizeof(T),v.size(),f)==v.size(); }

int main(int argc, char** argv)
{
    const char* fin = argc>1 ? argv[1] : "bridge_in.bin";
    const char* fout = argc>2 ? argv[2] : "bridge_out.bin";
    FILE* f=fopen(fin,"rb");
    if (!f) { printf("cannot open %s\n",fin); return 1; }
    int ntr=0,nz=0,np=0,ntau=0; double t0=0,dt=0,alpha=0;
    if (!rd(f,ntr)||!rd(f,nz)||!rd(f,np)||!rd(f,t0)||!rd(f,dt)||!rd(f,alpha)||!rd(f,ntau))
    { printf("bad header\n"); fclose(f); return 1; }
    std::vector<double> top,bot;
    std::vector<float> flat;
    rdv(f,top,ntr); rdv(f,bot,ntr); rdv(f,flat,(size_t)np*ntr*nz);
    fclose(f);

    std::vector<std::vector<float> > pert(np);
    for (int p=0;p<np;p++)
        pert[p].assign(flat.begin()+(size_t)p*ntr*nz, flat.begin()+(size_t)(p+1)*ntr*nz);

    HorizonAlignParams hp;
    hp.alpha=alpha; hp.ntau=ntau; hp.t0=t0; hp.dt=dt; hp.nz=nz; hp.ntr=ntr; hp.nparams=np;
    int nv=alignToHorizon(pert,top,bot,hp);
    printf("aligned %d traces (of %d)\n",nv,ntr);

    std::vector<float> out;
    out.reserve((size_t)np*ntr*nz);
    for (int p=0;p<np;p++) out.insert(out.end(),pert[p].begin(),pert[p].end());
    FILE* g=fopen(fout,"wb");
    if (!g) { printf("cannot open %s for write\n",fout); return 1; }
    wr(g,out); fclose(g);
    printf("wrote %s (%zu floats)\n",fout,out.size());
    return 0;
}
