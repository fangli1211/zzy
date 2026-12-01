#ifndef geodevkitonnx_h
#define geodevkitonnx_h
/*+
________________________________________________________________________

 ONNX Runtime thin wrapper for the Sihe U-Net inference pipeline.
________________________________________________________________________
-*/

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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
    const std::string&	modelInputName() const { return inputname_; }
    const std::string&	modelOutputName() const { return outputname_; }

private:
    std::unique_ptr<Ort::Env>	env_;
    std::unique_ptr<Ort::Session> session_;
    std::string		inputname_;
    std::string		outputname_;
    std::vector<int64_t>	outshape_;
};

#endif
