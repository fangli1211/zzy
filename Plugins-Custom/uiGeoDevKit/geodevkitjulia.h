#ifndef geodevkitjulia_h
#define geodevkitjulia_h
/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

 Fomo.jl wave-field forward modelling backend (external Julia process).

如 MATLAB 后端一样，本类不链接任何 Julia C API：它启动
"julia --startup-file=no geodevkit_fwd.jl <workdir>"，用临时目录里的
f32 文件交换速度/密度模型与炮记录。所有 Julia 代码是明文 .jl，
可在 share/GeoDevKit/julia 下逐行审计或独立复算。

数据布局：
  vp/rho : [nx*nz] float32，x 变化最快（与 Julia reshape(nx,nz) 一致）
  seis   : 输出 [nrec*nt]，调用方按道优先读取（第 r 道 = &out[r*nt]）
________________________________________________________________________
-*/

#include "bufstring.h"

#include <functional>
#include <string>
#include <vector>

class GeoDevJuliaBridge
{
public:
    typedef std::function<void(const char*)> Progress;

			GeoDevJuliaBridge();
			~GeoDevJuliaBridge();

    /*! Julia executable candidates, newest first. Honours JULIA_EXE. */
    static void		candidates( std::vector<std::string>& );

    void		setExecutable( const char* );
    const char*		executable() const	{ return exe_.buf(); }
    bool		hasExecutable() const;

    /*! Directory holding geodevkit_fwd.jl (normally
	<software>/share/GeoDevKit/julia). */
    void		setScriptDir( const char* );
    const char*		scriptDir() const	{ return scriptdir_.buf(); }

    /*! Julia package depot (JULIA_DEPOT_PATH). Passed to the child process. */
    void		setDepot( const char* );
    const char*		depot() const	{ return depot_.buf(); }

    /*! "julia --version"; ver receives e.g. "julia version 1.11.7". */
    bool		version( BufferString& ver,BufferString& err ) const;

    /*! Checks CUDA + Fomo.jl are loadable; report receives GPU name etc. */
    bool		environment( BufferString& report,BufferString& err ) const;

    /*! 2D acoustic forward modelling.
	vp/rho: nx*nz floats (x fastest); geometry are grid indices.
	seis receives nrec*nt floats, trace-major (trace r = &seis[r*nt]).
	report receives key=value statistics from the Julia side. */
    bool		forward( const float* vp,const float* rho,int nx,int nz,
			float dh,float dt,int nt,float f0,int nbc,int fdorder,
			const char* boundary,bool freesurface,
			int sx,int sz,int rx0,int rx1,int rxstep,int rz,
			std::vector<float>& seis,BufferString& report,
			BufferString& err,const Progress& =Progress() );

    /*! Temp directory of the last call; kept on failure for inspection. */
    const char*		lastWorkDir() const	{ return workdir_.buf(); }

private:
    bool		prepare( BufferString& err ) const;
    bool		exec( const char* const* args,int nargs,BufferString& out,
			      int timeoutms,const Progress& ) const;

    BufferString	exe_;
    BufferString	scriptdir_;
    BufferString	depot_;
    mutable BufferString workdir_;
};

#endif
