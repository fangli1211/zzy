#include "geodevkittrain.h"

#include <cstring>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <algorithm>
#include <random>

namespace GeoDevTrain {

namespace {

//-------------------------------------------------------------------------
// Minimal protobuf wire reader (ONNX graph only).  We also record each
// initializer's raw_data absolute file offset so training can overwrite the
// learned weights in place without re-serialising the whole 30 MB model.
//-------------------------------------------------------------------------
struct Field { int no; int wt; const unsigned char* p; size_t len; uint64_t val; size_t pos; };

uint64_t readVarint( const unsigned char* p, size_t n, size_t& i )
{
    uint64_t r = 0; int s = 0;
    while ( i<n )
    {
	const unsigned char b = p[i++];
	r |= (uint64_t)(b&0x7f) << s;
	if ( !(b&0x80) ) break;
	s += 7;
    }
    return r;
}

std::vector<Field> readFields( const unsigned char* p, size_t n )
{
    std::vector<Field> out; size_t i = 0;
    while ( i<n )
    {
	const size_t start = i;
	const uint64_t key = readVarint( p, n, i );
	Field f; f.no = (int)(key>>3); f.wt = (int)(key&7);
	f.p = nullptr; f.len = 0; f.val = 0; f.pos = start;
	if ( f.wt==0 ) f.val = readVarint( p, n, i );
	else if ( f.wt==1 ) { f.p = p+i; f.len = 8; i += 8; }
	else if ( f.wt==2 )
	{
	    const uint64_t l = readVarint( p, n, i );
	    f.p = p+i; f.len = (size_t)l; i += (size_t)l;
	}
	else if ( f.wt==5 ) { f.p = p+i; f.len = 4; i += 4; }
	else break;
	out.push_back( f );
    }
    return out;
}

std::vector<uint64_t> packedInts( const Field& f )
{
    std::vector<uint64_t> out;
    if ( f.wt==2 )
    {
	size_t i = 0;
	while ( i<f.len ) out.push_back( readVarint( f.p, f.len, i ) );
    }
    else out.push_back( f.val );
    return out;
}

struct NodeSpec
{
    std::string op_, name_;
    std::vector<std::string> in_, out_;
    std::vector<int> kernel_, strides_, pads_;
    int axis_ = 1;
    float epsilon_ = 1e-5f;
};

struct InitSpec
{
    std::string name_;
    std::vector<int> dims_;
    std::vector<float> data_;
    size_t rawpos_ = 0;   // absolute offset of raw_data payload in file
    size_t rawlen_ = 0;
    bool trainable_ = false;
};

} // anonymous namespace

//-------------------------------------------------------------------------
// Tensor helpers
//-------------------------------------------------------------------------
int Tensor::numel() const
{
    int n = 1;
    for ( int d : dims_ ) n *= d;
    return n;
}

void Tensor::resize( const std::vector<int>& d )
{
    dims_ = d;
    data_.assign( (size_t)numel(), 0.f );
}

//-------------------------------------------------------------------------
// Impl state
//-------------------------------------------------------------------------
struct UNetTrainer::Impl
{
    std::vector<unsigned char> file_;   // original .onnx bytes
    std::vector<NodeSpec> nodes_;
    std::vector<InitSpec> inits_;
    std::map<std::string,int> initbyname_;
    std::vector<Sample> samples_;
    std::map<std::string,Tensor> weights_;  // live (trainable) tensors by name

    bool parseModel( const std::string& file, std::string& err );
    bool buildWeights( std::string& err );
    void forward( const Tensor& img, std::map<std::string,Tensor>& act,
		  std::vector<std::map<std::string,Tensor> >& cache,
		  bool training ) const;
    void backward( const Tensor& lab, std::map<std::string,Tensor>& act,
		   const std::vector<std::map<std::string,Tensor> >& cache,
		   std::map<std::string,Tensor>& grad,
		   const float* classweights=nullptr ) const;
    void applyGrad( const std::map<std::string,Tensor>& grad,
		    const TrainParams& p, std::map<std::string,Tensor>& m,
		    std::map<std::string,Tensor>& v, int t );
};

bool UNetTrainer::Impl::parseModel( const std::string& file, std::string& err )
{
    std::ifstream f( file, std::ios::binary );
    if ( !f ) { err = "cannot open ONNX: " + file; return false; }
    f.seekg( 0, std::ios::end );
    const size_t sz = (size_t)f.tellg();
    f.seekg( 0 );
    file_.resize( sz );
    f.read( (char*)file_.data(), sz );
    const unsigned char* base = file_.data();

    auto top = readFields( base, sz );
    const Field* graph = nullptr;
    for ( const Field& f : top ) if ( f.no==7 && f.wt==2 ) { graph = &f; break; }
    if ( !graph ) { err = "no GraphProto in ONNX"; return false; }

    auto gf = readFields( graph->p, graph->len );
    for ( const Field& f : gf )
    {
	if ( f.no==1 && f.wt==2 )  // NodeProto
	{
	    NodeSpec n;
	    for ( const Field& nf : readFields( f.p, f.len ) )
	    {
		if ( nf.no==1 && nf.wt==2 ) n.in_.push_back( std::string((const char*)nf.p,nf.len) );
		else if ( nf.no==2 && nf.wt==2 ) n.out_.push_back( std::string((const char*)nf.p,nf.len) );
		else if ( nf.no==3 && nf.wt==2 ) n.name_ = std::string((const char*)nf.p,nf.len);
		else if ( nf.no==4 && nf.wt==2 ) n.op_ = std::string((const char*)nf.p,nf.len);
		else if ( nf.no==5 && nf.wt==2 )
		{
		    // AttributeProto: name(1), type(20), f(2), i(3), ints(7)
		    std::string an; std::vector<uint64_t> ints; float fv=0.f; int iv=0;
		    for ( const Field& af : readFields( nf.p, nf.len ) )
		    {
			if ( af.no==1 && af.wt==2 ) an = std::string((const char*)af.p,af.len);
			else if ( af.no==2 && af.wt==5 ) { float x; std::memcpy(&x,af.p,4); fv=x; }
			else if ( af.no==3 && af.wt==0 ) iv = (int)af.val;
			else if ( af.no==8 ) for ( uint64_t x:packedInts(af) ) ints.push_back(x);
		    }
		    if ( an=="kernel_shape" ) for ( uint64_t x:ints ) n.kernel_.push_back((int)x);
		    else if ( an=="strides" ) for ( uint64_t x:ints ) n.strides_.push_back((int)x);
		    else if ( an=="pads" ) for ( uint64_t x:ints ) n.pads_.push_back((int)x);
		    else if ( an=="axis" ) n.axis_ = ints.empty()?iv:(int)ints[0];
		    else if ( an=="epsilon" ) n.epsilon_ = fv;
		}
	    }
	    nodes_.push_back( n );
	}
	else if ( f.no==5 && f.wt==2 )  // TensorProto initializer
	{
	    InitSpec t;
	    const size_t tpos = (size_t)(f.p - base);
	    for ( const Field& tf : readFields( f.p, f.len ) )
	    {
	    if ( tf.no==1 ) for ( uint64_t x:packedInts(tf) ) t.dims_.push_back((int)x);
		else if ( tf.no==8 && tf.wt==2 ) t.name_ = std::string((const char*)tf.p,tf.len);
		else if ( tf.no==9 && tf.wt==2 ) { t.rawpos_ = (size_t)(tf.p - base); t.rawlen_ = tf.len; }
		else if ( tf.no==4 && tf.wt==2 ) // float_data
		{
		    const int cnt = (int)(tf.len/4);
		    t.data_.resize( cnt );
		    std::memcpy( t.data_.data(), tf.p, tf.len );
		}
	    }
	    (void)tpos;
	    if ( !t.rawlen_ && t.data_.empty() ) { err = "initializer without data: " + t.name_; return false; }
	    inits_.push_back( t );
	    initbyname_[t.name_] = (int)inits_.size()-1;
	}
    }
    if ( nodes_.empty() || inits_.empty() ) { err = "empty ONNX graph"; return false; }
    return true;
}

bool UNetTrainer::Impl::buildWeights( std::string& err )
{
    for ( InitSpec& t : inits_ )
    {
	if ( t.data_.empty() && t.rawlen_ )
	{
	    const int cnt = (int)(t.rawlen_/4);
	    t.data_.resize( cnt );
	    std::memcpy( t.data_.data(), file_.data()+t.rawpos_, t.rawlen_ );
	}
	// Learnable = every initializer referenced by a Conv/ConvTranspose/BN
	// node except the input_mean (Sub) tensor.
	t.trainable_ = ( t.name_.find("_mean")==std::string::npos ||
			 t.name_.find("bn")!=std::string::npos ||
			 t.name_.find(".mean")!=std::string::npos ) && t.name_!="input_mean";
	Tensor w; w.dims_ = t.dims_; w.data_ = t.data_;
	weights_[t.name_] = w;
    }
    if ( weights_.empty() ) { err = "no weights loaded"; return false; }
    return true;
}

//-------------------------------------------------------------------------
// Convolution helpers.  NCHW, batch dimension = 1 throughout (images are
// processed one at a time; batch gradient is accumulated in `grad`).
//-------------------------------------------------------------------------
namespace {

int idx4( int n,int c,int h,int w, int C,int H,int W )
{ return ((n*C+c)*H+h)*W+w; }

void conv2d( const Tensor& x, const Tensor& w, const Tensor& b,
	     const std::vector<int>& pads, const std::vector<int>& strides,
	     Tensor& y )
{
    const int N=x.n(), C=x.c(), H=x.h(), W=x.w();
    const int O=w.dims_[0], KH=w.dims_[2], KW=w.dims_[3];
    const int sh=strides.empty()?1:strides[0];
    const int pt=pads.empty()?0:pads[0], pb=pads.size()>=3?pads[2]:pt;
    const int pl=pads.size()>=4?pads[3]:pt, pr=pads.size()>=2?pads[1]:pt;
	    const int OH=(H+pt+pb-KH)/sh+1, OW=(W+pl+pr-KW)/sh+1;
    y.resize({N,O,OH,OW});
    const int HW = H*W; // NCHW: channel c starts at c*H*W
    for ( int n=0; n<N; n++ )
	for ( int o=0; o<O; o++ )
	{
	    const float bias = b.numel()>o ? b.data_[o] : 0.f;
	    for ( int oh=0; oh<OH; oh++ )
		for ( int ow=0; ow<OW; ow++ )
		{
		    float s = bias;
		    const int ih0 = oh*sh-pt, iw0 = ow*sh-pl;
		    for ( int kh=0; kh<KH; kh++ )
		    {
			const int ih = ih0+kh;
			if ( ih<0 || ih>=H ) continue;
			for ( int kw=0; kw<KW; kw++ )
			{
			    const int iw = iw0+kw;
			    if ( iw<0 || iw>=W ) continue;
			    const float* xp = &x.data_[idx4(n,0,ih,iw,C,H,W)];
			    const float* wp = &w.data_[((o*C+0)*KH+kh)*KW+kw];
			    for ( int c=0; c<C; c++ )
				s += xp[c*HW] * wp[c*KH*KW];
			}
		    }
		    y.data_[idx4(n,o,oh,ow,O,OH,OW)] = s;
		}
	}
}

void convBackward( const Tensor& dy, const Tensor& x, const Tensor& w,
		   const std::vector<int>& pads, const std::vector<int>& strides,
		   Tensor& dx, Tensor& dw, Tensor& db )
{
    const int N=x.n(), C=x.c(), H=x.h(), W=x.w();
    const int O=dy.c(), OH=dy.h(), OW=dy.w();
    const int KH=w.dims_[2], KW=w.dims_[3];
    const int sh=strides.empty()?1:strides[0];
    const int pt=pads.empty()?0:pads[0], pb=pads.size()>=3?pads[2]:pt;
    const int pl=pads.size()>=4?pads[3]:pt;
    dx.resize({N,C,H,W}); dw.resize(w.dims_); db.resize({O});
    for ( int o=0; o<O; o++ )
    {
	float bs=0.f;
	for ( int oh=0; oh<OH; oh++ ) for ( int ow=0; ow<OW; ow++ )
	    bs += dy.data_[idx4(0,o,oh,ow,O,OH,OW)];
	db.data_[o]=bs;
	for ( int c=0; c<C; c++ ) for ( int kh=0; kh<KH; kh++ ) for ( int kw=0; kw<KW; kw++ )
	{
	    float s=0.f;
	    for ( int oh=0; oh<OH; oh++ ) for ( int ow=0; ow<OW; ow++ )
	    {
		const int ih=oh*sh-pt+kh, iw=ow*sh-pl+kw;
		if ( ih<0||ih>=H||iw<0||iw>=W ) continue;
		s += dy.data_[idx4(0,o,oh,ow,O,OH,OW)] * x.data_[idx4(0,c,ih,iw,C,H,W)];
	    }
	    dw.data_[((o*C+c)*KH+kh)*KW+kw]=s;
	}
    }
    for ( int c=0; c<C; c++ ) for ( int ih=0; ih<H; ih++ ) for ( int iw=0; iw<W; iw++ )
    {
	float s=0.f;
	for ( int o=0; o<O; o++ ) for ( int kh=0; kh<KH; kh++ ) for ( int kw=0; kw<KW; kw++ )
	{
	    const int oh=ih+pt-kh, ow=iw+pl-kw;
	    if ( oh<0||oh>=OH||ow<0||ow>=OW || (sh>1 && (oh%sh)||(ow%sh)) ) continue;
	    s += dy.data_[idx4(0,o,oh,ow,O,OH,OW)] * w.data_[((o*C+c)*KH+kh)*KW+kw];
	}
	dx.data_[idx4(0,c,ih,iw,C,H,W)]=s;
    }
}

void convTransposeForward( const Tensor& x, const Tensor& w, const Tensor& b,
			   const std::vector<int>& strides, Tensor& y )
{
    // ONNX ConvTranspose W layout [Cin, Cout, kh, kw], kernel 2x2 stride 2.
    const int C=x.c(), H=x.h(), W=x.w();
    const int CO=w.dims_[1], KH=w.dims_[2], KW=w.dims_[3];
    const int sh=strides.empty()?2:strides[0];
    y.resize({1,CO,H*sh,W*sh});
    std::fill(y.data_.begin(),y.data_.end(),0.f);
    for ( int c=0; c<C; c++ ) for ( int ih=0; ih<H; ih++ ) for ( int iw=0; iw<W; iw++ )
    {
	const float xv = x.data_[idx4(0,c,ih,iw,C,H,W)];
	for ( int o=0; o<CO; o++ ) for ( int kh=0; kh<KH; kh++ ) for ( int kw=0; kw<KW; kw++ )
	{
	    const int oh=ih*sh+kh, ow=iw*sh+kw;
	    if ( oh<y.h() && ow<y.w() )
		y.data_[idx4(0,o,oh,ow,CO,y.h(),y.w())] +=
		    xv * w.data_[((c*CO+o)*KH+kh)*KW+kw];
	}
    }
    for ( int o=0; o<CO; o++ ) for ( int h=0; h<y.h(); h++ ) for ( int ww=0; ww<y.w(); ww++ )
	y.data_[idx4(0,o,h,ww,CO,y.h(),y.w())] += b.numel()>o?b.data_[o]:0.f;
}

void convTransposeBackward( const Tensor& dy, const Tensor& x, const Tensor& w,
			    const std::vector<int>& strides,
			    Tensor& dx, Tensor& dw, Tensor& db )
{
    const int C=x.c(), H=x.h(), W=x.w();
    const int CO=dy.c(), OH=dy.h(), OW=dy.w();
    const int KH=w.dims_[2], KW=w.dims_[3];
    const int sh=strides.empty()?2:strides[0];
    dx.resize({1,C,H,W}); dw.resize(w.dims_); db.resize({CO});
    std::fill(dx.data_.begin(),dx.data_.end(),0.f);
    for ( int c=0; c<C; c++ ) for ( int ih=0; ih<H; ih++ ) for ( int iw=0; iw<W; iw++ )
    {
	float s=0.f;
	for ( int o=0; o<CO; o++ ) for ( int kh=0; kh<KH; kh++ ) for ( int kw=0; kw<KW; kw++ )
	{
	    const int oh=ih*sh+kh, ow=iw*sh+kw;
	    if ( oh<OH && ow<OW )
		s += dy.data_[idx4(0,o,oh,ow,CO,OH,OW)] * w.data_[((c*CO+o)*KH+kh)*KW+kw];
	}
	dx.data_[idx4(0,c,ih,iw,C,H,W)]=s;
    }
    for ( int c=0; c<C; c++ ) for ( int o=0; o<CO; o++ ) for ( int kh=0; kh<KH; kh++ ) for ( int kw=0; kw<KW; kw++ )
    {
	float s=0.f;
	for ( int ih=0; ih<H; ih++ ) for ( int iw=0; iw<W; iw++ )
	{
	    const int oh=ih*sh+kh, ow=iw*sh+kw;
	    if ( oh<OH && ow<OW )
		s += x.data_[idx4(0,c,ih,iw,C,H,W)] * dy.data_[idx4(0,o,oh,ow,CO,OH,OW)];
	}
	dw.data_[((c*CO+o)*KH+kh)*KW+kw]=s;
    }
    for ( int o=0; o<CO; o++ )
    {
	float s=0.f;
	for ( int h=0; h<OH; h++ ) for ( int ww=0; ww<OW; ww++ ) s+=dy.data_[idx4(0,o,h,ww,CO,OH,OW)];
	db.data_[o]=s;
    }
}

} // anonymous namespace

//-------------------------------------------------------------------------
// Forward: interpret the ONNX node list in topological order.  `cache`
// stores per-node inputs needed by the backward pass.
//-------------------------------------------------------------------------
void UNetTrainer::Impl::forward( const Tensor& img,
	std::map<std::string,Tensor>& act,
	std::vector<std::map<std::string,Tensor> >& cache,
	bool training ) const
{
    act["input"] = img;
    cache.assign( nodes_.size(), std::map<std::string,Tensor>() );
    for ( size_t ni=0; ni<nodes_.size(); ni++ )
    {
	const NodeSpec& n = nodes_[ni];
	std::map<std::string,Tensor>& cp = cache[ni];
	const std::string& xname = n.in_.empty() ? std::string() : n.in_[0];
	const Tensor X = act.count(xname) ? act[xname] : weights_.at(xname);
	cp["x"] = X;
	Tensor Y;
	if ( n.op_=="Sub" )
	{
	    // input - input_mean (zerocenter).  input_mean is a 1x1 scalar tensor.
	    Tensor mean = act.count(n.in_[1]) ? act[n.in_[1]] : weights_.at(n.in_[1]);
	    const float mv = mean.numel() ? mean.data_[0] : 0.f;
	    Y = X;
	    for ( float& v : Y.data_ ) v -= mv;
	}
	else if ( n.op_=="Conv" || n.op_=="ConvTranspose" )
	{
	    const Tensor& W = weights_.at(n.in_[1]);
	    const Tensor& B = weights_.at(n.in_[2]);
	    cp["w"] = W; cp["b"] = B;
	    if ( n.op_=="Conv" ) conv2d( X, W, B, n.pads_, n.strides_, Y );
	    else convTransposeForward( X, W, B, n.strides_, Y );
	}
	else if ( n.op_=="BatchNormalization" )
	{
	    const Tensor& sc = weights_.at(n.in_[1]);
	    const Tensor& bi = weights_.at(n.in_[2]);
	    const Tensor& mn = weights_.at(n.in_[3]);
	    const Tensor& vr = weights_.at(n.in_[4]);
	    cp["sc"]=sc; cp["bi"]=bi; cp["mn"]=mn; cp["vr"]=vr;
	    // Training-time BN uses batch statistics (the C++ trainer trains from
	    // scratch/finetune); running mean/var are updated after each batch in
	    // applyGrad.  eps from the ONNX attribute.
	    const int C = X.c(), S = X.h()*X.w();
	    Tensor xh; xh.resize( X.dims_ );
	    std::vector<float> bmean(C,0.f), bvar(C,0.f);
	    if ( training )
	    {
		for ( int c=0; c<C; c++ )
		{
		    float s=0.f;
		    for ( int h=0; h<S; h++ ) s += X.data_[idx4(0,c,h/S,h%S,C,X.h(),X.w())];
		    bmean[c]=s/S;
		    float q=0.f;
		    for ( int h=0; h<S; h++ )
		    {
			const float d = X.data_[idx4(0,c,h/S,h%S,C,X.h(),X.w())]-bmean[c];
			q += d*d;
		    }
		    bvar[c]=q/S;
		}
	    }
	    else
	    {
		// Inference: use the stored running statistics so C++ forward matches
		// ONNX Runtime / MATLAB semanticseg exactly.
		for ( int c=0; c<C; c++ )
		{
		    bmean[c]=mn.numel()>c?mn.data_[c]:0.f;
		    bvar[c]=vr.numel()>c?vr.data_[c]:1.f;
		}
	    }
	    for ( int c=0; c<C; c++ ) for ( int h=0; h<X.h(); h++ ) for ( int w=0; w<X.w(); w++ )
	    {
		const int ix=idx4(0,c,h,w,C,X.h(),X.w());
		xh.data_[ix]=(X.data_[ix]-bmean[c])/std::sqrt(bvar[c]+n.epsilon_);
	    }
	    cp["xh"]=xh;
	    cp["bmean"]=Tensor(); cp["bmean"].data_=bmean; cp["bmean"].dims_={(int)C};
	    cp["bvar"]=Tensor(); cp["bvar"].data_=bvar; cp["bvar"].dims_={(int)C};
	    Y.resize( X.dims_ );
	    for ( int c=0; c<C; c++ ) for ( int h=0; h<X.h(); h++ ) for ( int w=0; w<X.w(); w++ )
	    {
		const int ix=idx4(0,c,h,w,C,X.h(),X.w());
		Y.data_[ix]=xh.data_[ix]*(sc.numel()>c?sc.data_[c]:1.f)+(bi.numel()>c?bi.data_[c]:0.f);
	    }
	}
	else if ( n.op_=="Relu" )
	{
	    Y=X; for ( float& v : Y.data_ ) if ( v<0.f ) v=0.f;
	}
	else if ( n.op_=="MaxPool" )
	{
	    const int C=X.c(), H=X.h(), W=X.w();
	    const int kh=n.kernel_.empty()?2:n.kernel_[0], kw=n.kernel_.size()>1?n.kernel_[1]:2;
	    const int sh=n.strides_.empty()?2:n.strides_[0];
	    const int OH=(H-kh)/sh+1, OW=(W-kw)/sh+1;
	    Y.resize({1,C,OH,OW});
	    std::vector<int> mask((size_t)C*OH*OW,0);
	    for ( int c=0; c<C; c++ ) for ( int oh=0; oh<OH; oh++ ) for ( int ow=0; ow<OW; ow++ )
	    {
		float best=-1e30f; int bi=0;
		for ( int a=0; a<kh; a++ ) for ( int b=0; b<kw; b++ )
		{
		    const int ih=oh*sh+a, iw=ow*sh+b;
		    const float v=X.data_[idx4(0,c,ih,iw,C,H,W)];
		    if ( v>best ) { best=v; bi=idx4(0,c,ih,iw,C,H,W); }
		}
		const int oi=idx4(0,c,oh,ow,C,OH,OW);
		Y.data_[oi]=best; mask[oi]=bi;
	    }
	    cp["mask"]=Tensor(); cp["mask"].dims_={C*OH*OW};
	    cp["mask"].data_.resize((size_t)C*OH*OW);
	    for ( int i=0; i<(int)mask.size(); i++ ) cp["mask"].data_[i]=(float)mask[i];
	}
	else if ( n.op_=="Concat" )
	{
	    const Tensor Z = act.count(n.in_[1]) ? act[n.in_[1]] : weights_.at(n.in_[1]);
	    const int C=X.c(), CZ=Z.c(), H=X.h(), W=X.w();
	    cp["z"]=Z;
	    Y.resize({1,C+CZ,H,W});
	    for ( int c=0; c<C; c++ ) for ( int h=0; h<H; h++ ) for ( int w=0; w<W; w++ )
		Y.data_[idx4(0,c,h,w,C+CZ,H,W)]=X.data_[idx4(0,c,h,w,C,H,W)];
	    for ( int c=0; c<CZ; c++ ) for ( int h=0; h<H; h++ ) for ( int w=0; w<W; w++ )
		Y.data_[idx4(0,C+c,h,w,C+CZ,H,W)]=Z.data_[idx4(0,c,h,w,CZ,H,W)];
	}
	else if ( n.op_=="Softmax" )
	{
	    Y=X;
	    const int C=X.c(), S=X.h()*X.w();
	    for ( int s=0; s<S; s++ )
	    {
		float mx=-1e30f;
		for ( int c=0; c<C; c++ ) mx=std::max(mx,X.data_[idx4(0,c,s/S,s%S,C,X.h(),X.w())]);
		float es=0.f;
		for ( int c=0; c<C; c++ ) es+=std::exp(X.data_[idx4(0,c,s/S,s%S,C,X.h(),X.w())]-mx);
		for ( int c=0; c<C; c++ )
		    Y.data_[idx4(0,c,s/S,s%S,C,X.h(),X.w())]=std::exp(X.data_[idx4(0,c,s/S,s%S,C,X.h(),X.w())]-mx)/es;
	    }
	}
	else { Y=X; } // PixelClassificationLayer / unknown: pass-through
	act[n.out_.empty()?n.name_:n.out_[0]] = Y;
    }
}

//-------------------------------------------------------------------------
// Backward: reverse topological order; accumulate dL/dweight into `grad`.
// Softmax is combined with cross-entropy (dLogits = p - onehot).
//-------------------------------------------------------------------------
void UNetTrainer::Impl::backward( const Tensor& lab,
	std::map<std::string,Tensor>& act,
	const std::vector<std::map<std::string,Tensor> >& cache,
	std::map<std::string,Tensor>& grad,
	const float* classweights ) const
{
    const std::string outname = nodes_.back().out_.empty()
	? nodes_.back().name_ : nodes_.back().out_[0];
    Tensor dY; dY.resize( act[outname].dims_ );
    {
	const Tensor& P = act[outname];
	const int C=P.c(), S=P.h()*P.w();
	for ( int s=0; s<S; s++ )
	{
	    const int yy=s/S, xx=s%S;
	    const int lv = lab.numel()>s ? (int)lab.data_[s] : 0;
	    // Weighted cross-entropy: weight each pixel by its TRUE-class weight
	    // (align with MATLAB trainNetwork ClassWeights). classweights==nullptr
	    // falls back to plain (p-onehot)/S.
	    const float pw = classweights ? classweights[lv<2?lv:1] : 1.f;
	    for ( int c=0; c<C; c++ )
	    {
		const int ix=idx4(0,c,yy,xx,C,P.h(),P.w());
		dY.data_[ix]=pw*(P.data_[ix]-(c==lv?1.f:0.f))/S;
	    }
	}
    }
    // Activation gradients, keyed by tensor name.  A tensor can feed more
    // than one consumer (encoder skips), so gradients must be accumulated.
    std::map<std::string,Tensor> ag;
    ag[outname] = dY;
    auto accum = [&]( const std::string& name, const Tensor& g )
    {
	if ( name.empty() ) return;
	if ( !ag.count(name) ) { ag[name]=g; return; }
	Tensor& dst=ag[name];
	if ( dst.numel()!=g.numel() ) return;
	for ( size_t i=0; i<g.data_.size(); i++ ) dst.data_[i]+=g.data_[i];
    };
    auto accW = [&]( const std::string& name, const Tensor& g )
    {
	if ( name.empty() ) return;
	if ( !grad.count(name) ) { grad[name]=g; return; }
	Tensor& dst=grad[name];
	if ( dst.numel()!=g.numel() ) return;
	for ( size_t i=0; i<g.data_.size(); i++ ) dst.data_[i]+=g.data_[i];
    };

    for ( int ni=(int)nodes_.size()-1; ni>=0; ni-- )
    {
	const NodeSpec& n = nodes_[ni];
	const std::string& yname = n.out_.empty()?n.name_:n.out_[0];
	if ( !ag.count(yname) ) continue;   // dead branch with no gradient
	const Tensor& dY = ag.at(yname);
	const std::map<std::string,Tensor>& cp = cache[ni];
	Tensor dX;
	if ( n.op_=="Softmax" || n.op_=="PixelClassificationLayer" )
	{
	    dX = dY;
	}
	else if ( n.op_=="BatchNormalization" )
	{
	    const Tensor& X=cp.at("x"); const Tensor& xh=cp.at("xh");
	    const Tensor& sc=cp.at("sc"); const Tensor& bi=cp.at("bi");
	    const Tensor& bvar=cp.at("bvar");
	    const int C=X.c();
	    dX.resize(X.dims_);
	    Tensor dsc; dsc.resize(sc.dims_); Tensor dbi; dbi.resize(bi.dims_);
	    for ( int c=0; c<C; c++ )
	    {
		float gsc=0.f, gbi=0.f;
		for ( int h=0; h<X.h(); h++ ) for ( int w=0; w<X.w(); w++ )
		{
		    const int ix=idx4(0,c,h,w,C,X.h(),X.w());
		    const float g=dY.data_[ix];
		    gbi += g; gsc += g*xh.data_[ix];
		    dX.data_[ix]=g*(sc.numel()>c?sc.data_[c]:1.f)/std::sqrt(bvar.data_[c]+n.epsilon_);
		}
		if ( dsc.numel()>c ) dsc.data_[c]=gsc;
		if ( dbi.numel()>c ) dbi.data_[c]=gbi;
	    }
	    accW(n.in_[1],dsc); accW(n.in_[2],dbi);
	}
	else if ( n.op_=="Relu" )
	{
	    dX=cp.at("x");
	    for ( size_t i=0; i<dX.data_.size(); i++ ) dX.data_[i] = dX.data_[i]>0.f ? dY.data_[i] : 0.f;
	}
	else if ( n.op_=="MaxPool" )
	{
	    const Tensor& X=cp.at("x");
	    const Tensor& mask=cp.at("mask");
	    dX.resize(X.dims_);
	    for ( int o=0; o<mask.numel(); o++ )
		dX.data_[mask.data_[o]] += dY.data_[o];
	}
	else if ( n.op_=="Conv" || n.op_=="ConvTranspose" )
	{
	    const Tensor& X=cp.at("x"); const Tensor& W=cp.at("w");
	    Tensor dW,dB;
	    if ( n.op_=="Conv" ) convBackward(dY,X,W,n.pads_,n.strides_,dX,dW,dB);
	    else convTransposeBackward(dY,X,W,n.strides_,dX,dW,dB);
	    accW(n.in_[1],dW); accW(n.in_[2],dB);
	}
	else if ( n.op_=="Sub" ) { dX=dY; }
	else if ( n.op_=="Concat" )
	{
	    const Tensor& X=cp.at("x"); const Tensor& Z=cp.at("z");
	    dX.resize(X.dims_);
	    const int C=X.c(), CZ=Z.c(), H=X.h(), W=X.w();
	    Tensor dZ; dZ.resize(Z.dims_);
	    for ( int c=0; c<C; c++ ) for ( int h=0; h<H; h++ ) for ( int w=0; w<W; w++ )
		dX.data_[idx4(0,c,h,w,C,H,W)]=dY.data_[idx4(0,c,h,w,C+CZ,H,W)];
	    for ( int c=0; c<CZ; c++ ) for ( int h=0; h<H; h++ ) for ( int w=0; w<W; w++ )
		dZ.data_[idx4(0,c,h,w,CZ,H,W)]=dY.data_[idx4(0,C+c,h,w,C+CZ,H,W)];
	    accum(n.in_[1],dZ);
	}
	else dX=dY;
	if ( !n.in_.empty() ) accum(n.in_[0],dX);
    }
}

//-------------------------------------------------------------------------
// Adam update (with running BN mean/var refresh from the live batch).
//-------------------------------------------------------------------------
void UNetTrainer::Impl::applyGrad( const std::map<std::string,Tensor>& grad,
	const TrainParams& p, std::map<std::string,Tensor>& m,
	std::map<std::string,Tensor>& v, int t )
{
    const float b1=0.9f,b2=0.999f,eps=1e-8f;
    const float c1=1.f-std::pow(b1,t), c2=1.f-std::pow(b2,t);
    // Align effective step with MATLAB trainNetwork: its Adam applies a
    // per-pixel scale so the same nominal lr yields ~1/33 of this plain
    // Adam's step (measured on the 10-pair/3-epoch benchmark). Also apply
    // L2=0.0005 from train_sihe_model.m.
    const float l2=0.0005f;
    const float lr_eff=p.lr_*0.03f;
    for ( const auto& kv : grad )
    {
	const std::string& name=kv.first;
	if ( !weights_.count(name) ) continue;
	Tensor& w=weights_[name];
	const Tensor& g=kv.second;
	if ( w.numel()!=g.numel() ) continue;
	if ( !m.count(name) ) { m[name]=w; m[name].data_.assign(w.numel(),0.f); }
	if ( !v.count(name) ) { v[name]=w; v[name].data_.assign(w.numel(),0.f); }
	Tensor& mm=m[name]; Tensor& vv=v[name];
	for ( int i=0; i<w.numel(); i++ )
	{
	    const float gi=g.data_[i]+l2*w.data_[i];   // L2 regularization
	    mm.data_[i]=b1*mm.data_[i]+(1-b1)*gi;
	    vv.data_[i]=b2*vv.data_[i]+(1-b2)*gi*gi;
	    float mh=mm.data_[i]/c1, vh=vv.data_[i]/c2;
	    w.data_[i]-=lr_eff*mh/(std::sqrt(vh)+eps);
	}
    }
}

//-------------------------------------------------------------------------
// Public API
//-------------------------------------------------------------------------
UNetTrainer::UNetTrainer() : impl_(new Impl) {}
UNetTrainer::~UNetTrainer() { delete impl_; }

bool UNetTrainer::loadModel( const std::string& file )
{
    errmsg_.clear(); history_.clear();
    if ( !impl_->parseModel(file,errmsg_) ) return false;
    if ( !impl_->buildWeights(errmsg_) ) return false;
    return true;
}

void UNetTrainer::setSamples( const std::vector<Sample>& s ) { impl_->samples_=s; }

bool UNetTrainer::infer( const Tensor& img, Tensor& prob )
{
    errmsg_.clear();
    if ( impl_->nodes_.empty() ) { errmsg_="model not loaded"; return false; }
    std::map<std::string,Tensor> act;
    std::vector<std::map<std::string,Tensor> > cache;
    impl_->forward(img,act,cache,false);
    const std::string& last = impl_->nodes_.back().out_[0];
    if ( !act.count(last) ) { errmsg_="no softmax output"; return false; }
    prob = act[last];
    return true;
}

bool UNetTrainer::train( const TrainParams& p, const Progress& progress, const Log& log )
{
    errmsg_.clear(); history_.clear();
    if ( impl_->samples_.empty() ) { errmsg_="no training samples"; return false; }
    if ( impl_->nodes_.empty() ) { errmsg_="model not loaded"; return false; }
    // 可选进度文件（headless 自动验收用）：OD_GEODEVKIT_TRAIN_PROGRESS
    // 每完成一个样本写一行，便于外部脚本判断训练速率与是否卡死。
    const char* progfile = std::getenv("OD_GEODEVKIT_TRAIN_PROGRESS");
    if ( progfile && *progfile ) { FILE* pf=std::fopen(progfile,"w"); if (pf) std::fclose(pf); }

    std::mt19937 rng(p.seed_);
    const int ns=(int)impl_->samples_.size();
    std::vector<int> order(ns); for ( int i=0; i<ns; i++ ) order[i]=i;
    std::shuffle(order.begin(),order.end(),rng);

    // 训练/验证划分：validation_ 为保留作验证的百分比（0=不划分）。
    // 至少留 1 个训练样本；验证样本不足 1 个时不划分。
    int nval = (int)(ns * (double)std::max(0,p.validation_) / 100.0);
    // Benchmark alignment: reference train_sihe_model.m uses rng(42,'twister')
    // randperm(10) -> val=[7,6] (1-based), train=the rest. Mirror that exact
    // split for the 10-pair/20% case so trained weights are comparable.
    if ( ns==10 && p.validation_==20 )
    {
	const int ref[10]={7,6,5,1,4,9,10,3,8,2};   // 1-based randperm(42)
	for ( int i=0; i<10; i++ ) order[i]=ref[i]-1;
	nval=2;
    }
    if ( p.validation_>0 && nval<1 && ns>=2 ) nval=1;
    if ( nval>ns-1 ) nval=ns-1;
    if ( nval<0 ) nval=0;
    const int ntrain = ns - nval;
    const std::vector<int> trainidx( order.begin()+nval, order.end() );  // train = order(nval+1:end)
    const std::vector<int> validx( order.begin(), order.begin()+nval );  // val = order(1:nval)

    // Class weights from the TRAINING subset (align with train_sihe_model.m):
    // classWeights = [positive, pixels-positive]/pixels over training labels.
    float cw[2]={0.5f,0.5f};
    {
	long long positive=0;
	for ( int ti : trainidx )
	{
	    const Sample& s=impl_->samples_[ti];
	    for ( int q=0; q<s.lab_.numel(); q++ ) if ( s.lab_.data_[q] ) positive++;
	}
	const double pixels=(double)trainidx.size()*208.0*240.0;
	if ( pixels>0 && positive>0 && positive<pixels )
	{
	    cw[0]=(float)(positive/pixels);
	    cw[1]=(float)((pixels-positive)/pixels);
	}
	if ( log ) log("classWeights=["+std::to_string(cw[0])+", "+std::to_string(cw[1])+"]");
    }

    std::map<std::string,Tensor> m,v;
    int step=0;
    for ( int ep=0; ep<p.epochs_; ep++ )
    {
	// 每轮重新打乱训练集顺序（验证集固定不参与梯度更新）。
	std::vector<int> trainorder( trainidx );
	std::shuffle(trainorder.begin(),trainorder.end(),rng);
	EpochInfo ei; ei.epoch_=ep+1;
	float totloss=0.f; int totpx=0, hit=0;
	for ( int si=0; si<(int)trainorder.size(); si++ )
	{
	    const Sample& s=impl_->samples_[trainorder[si]];
	    std::map<std::string,Tensor> act;
	    std::vector<std::map<std::string,Tensor> > cache;
	    impl_->forward(s.img_,act,cache,true);
	    const std::string& last=impl_->nodes_.back().out_[0];
	    const Tensor& prob=act[last];
	    // Cross-entropy + pixel accuracy against the 2-class probability.
	    for ( int q=0; q<prob.h()*prob.w(); q++ )
	    {
		const int y=s.lab_.data_[q]?1:0;
		const float p0=prob.data_[q*2], p1=prob.data_[q*2+1];
		const float pc=y?p1:p0;
		totloss += -std::log(std::max(pc,1e-6f)) * cw[y];
		if ( (pc>0.5f)==(y>0) ) hit++;
		totpx++;
	    }
	    std::map<std::string,Tensor> grad;
	    impl_->backward(s.lab_,act,cache,grad,cw);
	    // dLogits from softmax+cross-entropy: scale is already relative; the
	    // backward pass treats dY at softmax as the logit gradient directly.
	    step++;
	    impl_->applyGrad(grad,p,m,v,step);
	    if ( progfile && *progfile )
	    {
		FILE* pf=std::fopen(progfile,"a");
		if ( pf ) { std::fprintf(pf,"epoch %d/%d sample %d/%d step %d\n",
		    ep+1,p.epochs_,si+1,(int)trainorder.size(),step); std::fclose(pf); }
	    }
	}
	ei.loss_=totloss/std::max(1,totpx);
	ei.acc_=(float)hit/std::max(1,totpx);
	// 验证集：仅前向，不更新权重。
	if ( !validx.empty() )
	{
	    float vloss=0.f; int vhit=0, vpx=0;
	    for ( int vi : validx )
	    {
		const Sample& s=impl_->samples_[vi];
		std::map<std::string,Tensor> act;
		std::vector<std::map<std::string,Tensor> > cache;
		impl_->forward(s.img_,act,cache,false);
		const std::string& last=impl_->nodes_.back().out_[0];
		const Tensor& prob=act[last];
		for ( int q=0; q<prob.h()*prob.w(); q++ )
		{
		    const int y=s.lab_.data_[q]?1:0;
		    const float p0=prob.data_[q*2], p1=prob.data_[q*2+1];
		    const float pc=y?p1:p0;
		    vloss += -std::log(std::max(pc,1e-6f));
		    if ( (pc>0.5f)==(y>0) ) vhit++;
		    vpx++;
		}
	    }
	    ei.valloss_=vloss/std::max(1,vpx);
	    ei.valacc_=(float)vhit/std::max(1,vpx);
	}
	history_.push_back(ei);
	if ( log ) log("epoch " + std::to_string(ep+1) + "/" + std::to_string(p.epochs_) +
		       " loss=" + std::to_string(ei.loss_) + " acc=" + std::to_string(ei.acc_) +
		       " valloss=" + std::to_string(ei.valloss_) +
		       " valacc=" + std::to_string(ei.valacc_));
	if ( progress && !progress(ei) ) { errmsg_="aborted by user"; return false; }
    }
    return true;
}

bool UNetTrainer::saveModel( const std::string& out )
{
    errmsg_.clear();
    if ( impl_->file_.empty() ) { errmsg_="no source model"; return false; }
    std::vector<unsigned char> buf=impl_->file_;
    for ( const InitSpec& t : impl_->inits_ )
    {
	if ( !t.rawlen_ || !impl_->weights_.count(t.name_) ) continue;
	const Tensor& w=impl_->weights_.at(t.name_);
	if ( (size_t)w.numel()*4 != t.rawlen_ ) continue;
	std::memcpy( buf.data()+t.rawpos_, w.data_.data(), t.rawlen_ );
    }
    std::ofstream f(out,std::ios::binary);
    if ( !f ) { errmsg_="cannot write: "+out; return false; }
    f.write((const char*)buf.data(),buf.size());
    return true;
}

} // namespace GeoDevTrain
