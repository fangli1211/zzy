/*+
________________________________________________________________________

 ONNX Runtime thin wrapper implementation.
________________________________________________________________________
-*/

#include "geodevkitonnx.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#include "onnxruntime_cxx_api.h"


GeoDevONNXSession::GeoDevONNXSession()
{
}


GeoDevONNXSession::~GeoDevONNXSession()
{
    session_.reset();
    env_.reset();
}


bool GeoDevONNXSession::load( const char* modelfnm, BufferString& errmsg )
{
    if ( !modelfnm || !*modelfnm )
    {
	errmsg = "Empty ONNX model path";
	return false;
    }

    try
    {
	env_.reset( new Ort::Env( ORT_LOGGING_LEVEL_WARNING, "GeoDevKit" ) );
	Ort::SessionOptions opts;
	opts.SetIntraOpNumThreads( 1 );
#ifdef _WIN32
	std::wstring wide;
	const char* p = modelfnm;
	while ( *p ) { wide.push_back( (wchar_t)*p ); ++p; }
	session_.reset( new Ort::Session( *env_, wide.c_str(), opts ) );
#else
	session_.reset( new Ort::Session( *env_, modelfnm, opts ) );
#endif
	return true;
    }
    catch ( const Ort::Exception& e )
    {
	errmsg = e.what();
	session_.reset();
	env_.reset();
	return false;
    }
}


bool GeoDevONNXSession::infer( const float* input,int height,int width,
			       float* prob2,int outsz,BufferString& errmsg ) const
{
    if ( !session_ || !input || !prob2 || height!=208 || width!=240 || outsz!=2*208*240 )
    {
	errmsg = "Invalid ONNX inference arguments (expected 208x240 -> 2x208x240)";
	return false;
    }

    try
    {
	const std::array<int64_t,4> ishape = { 1, 1, (int64_t)height, (int64_t)width };
	Ort::MemoryInfo meminfo( "Cpu", OrtDeviceAllocator, 0, OrtMemTypeDefault );
	Ort::Value intensor = Ort::Value::CreateTensor<float>( meminfo,
		const_cast<float*>(input), (size_t)(height*width),
		ishape.data(), ishape.size() );

	const char* innms[] = { "input" };
	const char* outnms[] = { "softmax.out" };
	Ort::RunOptions runopts;
	std::vector<Ort::Value> outs = session_->Run( runopts, innms, &intensor, 1,
						       outnms, 1 );
	if ( outs.empty() || !outs[0].IsTensor() )
	{
	    errmsg = "ONNX session returned no tensor";
	    return false;
	}
	const float* src = outs[0].GetTensorData<float>();
	std::memcpy( prob2, src, (size_t)outsz*sizeof(float) );
	return true;
    }
    catch ( const Ort::Exception& e )
    {
	errmsg = e.what();
	return false;
    }
}
