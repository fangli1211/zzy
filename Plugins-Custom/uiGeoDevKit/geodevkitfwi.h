#ifndef geodevkitfwi_h
#define geodevkitfwi_h
/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

 Full Waveform Inversion (FWI) backends for the OpendTect plugin.

 Both backends are external processes; the plugin never links numpy,
 matplotlib, Madagascar or Cygwin:

   Backend 0  Python / numpy adjoint-state FWI
              <python> <scriptdir>/fwi_demo.py --outdir <dir> --niter N
              produces 4 PNGs + fwi_summary.txt + fwi_meta.txt + f32 model.

   Backend 1  Madagascar sffwi2d (CPU, Cygwin)
              powershell -File run-madagascar.ps1 -WorkDir <madworkdir>
                         -Command "scons -f SConstruct.real"
              produces RSF cubes + Fig/*.vpl; this bridge additionally
              derives fwi_misfit.png / fwi_velocity_comparison.png from
              the RSF data and writes the same fwi_final_vp.f32 + meta so
              the result can be imported into the current survey.

 Result exchange is plain files in a temp directory, so every step stays
 auditable and can be replayed without OpendTect.
________________________________________________________________________
-*/

#include "bufstring.h"

#include <functional>
#include <string>
#include <vector>


class GeoDevFWIBridge
{
public:
    typedef std::function<void(const char*)> Progress;

    enum Backend { Python = 0, Madagascar = 1 };

				GeoDevFWIBridge();
				~GeoDevFWIBridge();

    /*! Python interpreters with numpy/matplotlib, best candidate first. */
    static void		pythonCandidates( std::vector<std::string>& );

    /*! <software>/share/GeoDevKit/fwi, holding fwi_demo.py. */
    static std::string	defaultScriptDir();
    static std::string	defaultWrapper();
    static std::string	defaultMadWorkDir();

    void		setBackend( Backend b )		{ backend_ = b; }
    Backend		backend() const			{ return backend_; }

    void		setPythonExe( const char* );
    void		setScriptDir( const char* );
    void		setWrapper( const char* );
    void		setMadWorkDir( const char* );
    void		setOutputDir( const char* );

    const char*		pythonExe() const	{ return pyexe_.buf(); }
    const char*		scriptDir() const	{ return scriptdir_.buf(); }
    const char*		wrapper() const	{ return wrapper_.buf(); }
    const char*		madWorkDir() const	{ return madworkdir_.buf(); }
    const char*		outputDir() const	{ return outdir_.buf(); }

    /*! "<python> -V" or "sffwi2d" self-doc, for the environment check. */
    bool		version( BufferString& ver, BufferString& err ) const;

    /*! Verify numpy/matplotlib or the Madagascar/Cygwin runtime. */
    bool		environment( BufferString& report,
				     BufferString& err ) const;

    /*! Run the inversion. report receives fwi_summary.txt content. */
    bool		run( int niter, BufferString& report,
			     BufferString& err,
			     const Progress& = Progress() );

    /*! Import <outdir>/fwi_final_vp.f32 as a CBVS volume in the current
        survey (Depth domain). Returns the created dataset name/ID. */
    static bool		importToSurvey( const char* outdir,
					 BufferString& name,
					 BufferString& key,
					 BufferString& err );

    /*! Temp/result directory of the last run; kept on failure. */
    const char*		workDir() const		{ return workdir_.buf(); }

private:
    bool		exec( const char* program,
			      const char* const* args, int nargs,
			      BufferString& out, int timeoutms,
			      const Progress&,
			      const char* doneMarker = nullptr ) const;
    bool		runPython( int niter, BufferString& report,
				   BufferString& err, const Progress& );
    bool		runMadagascar( int niter, BufferString& report,
				       BufferString& err, const Progress& );
    void		normalizeMadOutputs( int niter, BufferString& report,
					     BufferString& err );

    Backend		backend_	= Python;
    BufferString	pyexe_;
    BufferString	scriptdir_;
    BufferString	wrapper_;
    BufferString	madworkdir_;
    BufferString	outdir_;
    mutable BufferString workdir_;
};

#endif
