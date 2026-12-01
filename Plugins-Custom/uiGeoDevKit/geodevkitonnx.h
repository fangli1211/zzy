#ifndef geodevkitonnx_h
#define geodevkitonnx_h
/*+
________________________________________________________________________

 ONNX Runtime thin wrapper for the Sihe U-Net inference pipeline.
________________________________________________________________________
-*/

#include <memory>
#include <string>

#include "bufstring.h"

namespace Ort { class Env; class Session; }

class GeoDevONNXSession
{
public:
			GeoDevONNXSession();
			~GeoDevONNXSession();

    bool		load( const char* modelfnm, BufferString& errmsg );
    bool		infer( const float* input,int height,int width,
			       float* prob2,int outsz,BufferString& errmsg ) const;
    bool		isReady() const { return session_.get(); }

private:
    std::unique_ptr<Ort::Env>	env_;
    std::unique_ptr<Ort::Session> session_;
};

#endif
