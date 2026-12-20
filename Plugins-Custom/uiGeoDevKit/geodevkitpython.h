#ifndef geodevkitpython_h
#define geodevkitpython_h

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
\brief Python computing backend for the Sihe workbench U-Net training.

Mirrors GeoDevMatlabBridge: the plugin never embeds Python — it launches
"python.exe geodevkit_train.py" as a child process, passes training arguments
on the command line, and reads a JSON report written by the script.  The
Python side is pure NumPy + onnx (no PyTorch/MATLAB), so the trained model is
a normal ONNX that the existing ONNX Runtime inference chain loads unchanged.

The .py helper lives in <software>/share/GeoDevKit/python as plain text and
can be audited or run standalone.  All calls are blocking (GUI thread) with a
per-output-line progress callback and a pollable abort callback.
*/
class GeoDevPythonBridge
{
public:
    typedef std::function<void(const char*)>	Progress;
    typedef std::function<bool()>		Abort;

			GeoDevPythonBridge();
			~GeoDevPythonBridge();

    /*! Common interpreter locations; honours PYTHON_EXE env var. */
    static void		candidates( std::vector<std::string>& );

    void		setExecutable( const char* );
    const char*		executable() const	{ return exe_.buf(); }
    bool		hasExecutable() const;

    /*! Directory holding geodevkit_train.py (normally
	<software>/share/GeoDevKit/python). */
    void		setScriptDir( const char* );
    const char*		scriptDir() const	{ return scriptdir_.buf(); }

    /*! "python -c import numpy,onnx" version probe; ver receives the result. */
    bool		version( BufferString& ver,BufferString& err ) const;

    /*! Train via geodevkit_train.py on pairs of PNG images.  Writes a trained
	ONNX to outmodel and a JSON report to reportfile. */
    bool		trainUnet( const char* imgdir,const char* labdir,
			const char* basemodel,const char* outmodel,
			int epochs,int batch,double lr,int validation,
			const char* initmode,const char* pairing,
			const char* reportfile,BufferString& err,
			const Progress& =Progress(),const Abort& =Abort() );

private:
    bool		exec( const char* const* args,int nargs,BufferString& out,
			      int timeoutms,const Progress&,
			      const Abort& =Abort() ) const;
    bool		prepare( BufferString& err ) const;

    BufferString	exe_;
    BufferString	scriptdir_;
};

#endif
