#ifndef geodevkitmatlab_h
#define geodevkitmatlab_h

/*+
________________________________________________________________________

 Copyright: (C) 2026 GeoDevKit (custom plugin for OpendTect)
 License:   GPLv3+ (same as OpendTect core)
________________________________________________________________________

-*/

#include "bufstring.h"

#include <functional>
#include <string>
#include <vector>

/*!
\brief MATLAB computing backend for the Sihe workbench.

The workbench can run its two heavy algorithms in two interchangeable ways:

  - C++ native: GeoDevMODWT1D (MODWT/MRA) + GeoDevONNXSession (U-Net);
  - MATLAB engine: modwt/modwtmra + semanticseg, i.e. exactly what the legacy
    Electron workbench did through its Python service.

This class is the bridge for the second option. It never links against the
MATLAB Engine API: it starts "matlab -batch", hands over a work directory with
plain float32 files, and reads the results back. That keeps the plugin free of
MATLAB headers/import libraries, works with any installed release (R2020a+),
and lets the customer inspect every line of MATLAB code — the .m helpers live
in <software>/share/GeoDevKit/matlab and are plain text.

Data layout is column-major float32 in both directions:

  waveletReconstruct: in [ns x ntraces] (trace n = column n, samples in order)
  unetProbability:    in [w x h] row-major uint8-scale values (0..255)

All methods are blocking and meant to be called from the GUI thread; the
progress callback is invoked per output line so the workbench log can show
"modwt 1024/49920 traces" while MATLAB is still running.
*/

class GeoDevMatlabBridge
{
public:
    typedef std::function<void(const char*)>	Progress;
    /*! Return true to abort a running command (used by "stop training"). */
    typedef std::function<bool()>		Abort;

			GeoDevMatlabBridge();
			~GeoDevMatlabBridge();

    /*! Common install locations, newest release first. Also honours the
	MATLAB_EXE environment variable. */
    static void		candidates( std::vector<std::string>& );

    void		setExecutable( const char* );
    const char*		executable() const	{ return exe_.buf(); }
    bool		hasExecutable() const;

    /*! Directory holding geodevkit_*.m (normally
	<software>/share/GeoDevKit/matlab). */
    void		setScriptDir( const char* );
    const char*		scriptDir() const	{ return scriptdir_.buf(); }

    /*! "matlab -batch disp(version)"; ver receives the release string. */
    bool		version( BufferString& ver,BufferString& err ) const;

    /*! Runs geodevkit_selftest.m and returns its report. */
    bool		selfTest( const char* modelfile,BufferString& report,
				  BufferString& err ) const;

    /*! MODWT + MRA reconstruction of the selected bands.
	mask[0]=D1 ... mask[level-1]=D_level, mask[level]=A_level. */
    bool		waveletReconstruct( const float* traces,int ntraces,int ns,
			const char* basis,int level,const bool* mask,
			std::vector<float>& out,BufferString& err,
			const Progress& =Progress() );

    /*! U-Net fault probability for one w x h attribute image. Input values
	are 0..255 (uint8 scale), output is the "line" class probability in
	0..1, row-major, size w*h. */
    bool		unetProbability( const float* img,int w,int h,
			const char* modelfile,std::vector<float>& prob,
			BufferString& err,const Progress& =Progress() );

    /*! Train the U-Net via geodevkit_train.m on pairs of PNG images.
	Writes a weights-v1 .mat to outmodel and a JSON report to reportfile.
	initmode: "finetune" | "scratch"; pairing: "name" | "sorted" | "shared".
	The abort callback is polled while MATLAB runs; returning true kills the
	process and makes this call return false with an "aborted" error. */
    bool		trainUnet( const char* imgdir,const char* labdir,
			const char* basemodel,const char* outmodel,
			int epochs,int batch,double lr,int validation,
			const char* initmode,const char* pairing,
			const char* reportfile,BufferString& err,
			const Progress& =Progress(),const Abort& =Abort() );

    /*! Temp directory of the last call; kept on failure for inspection. */
    const char*		lastWorkDir() const	{ return workdir_.buf(); }

private:
    bool		exec( const char* const* args,int nargs,BufferString& out,
			      int timeoutms,const Progress&,
			      const Abort& =Abort() ) const;
    bool		prepare( BufferString& err ) const;

    BufferString	exe_;
    BufferString	scriptdir_;
    mutable BufferString workdir_;
};

#endif
