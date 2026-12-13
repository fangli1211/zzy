#ifndef geodevkittrain_h
#define geodevkittrain_h

/* Full C++ training engine for the Sihe 4-level U-Net.
 *
 * The network is the fixed 62-layer / 54-node architecture stored in
 * sihe_unet_real.onnx (opset 13): Sub, Conv, BatchNormalization, Relu,
 * MaxPool, ConvTranspose, Concat, Softmax.  Weight tensors live in the
 * ONNX GraphProto as 93 initializers (float32 raw_data).
 *
 * Design goals:
 *  - No MATLAB / Python / ONNX-Runtime-training dependency.  Only the C++
 *    standard library is used for the math.
 *  - Read weights straight from the .onnx protobuf (minimal wire reader),
 *    train with plain SGD/Adam + cross entropy, and write the learned
 *    weights back into a new .onnx that the existing ORT inference chain
 *    can load unchanged.
 *  - Forward is numerically aligned with ONNX Runtime (same op semantics:
 *    "same" padding, zerocenter Sub, per-channel BN with epsilon 1e-5).
 *
 * This is intentionally a fixed-topology trainer (not a generic autograd
 * framework): the layer graph is hard-coded to mirror the ONNX node order,
 * which keeps the code compact and the numerics auditable.
 */

#include <vector>
#include <string>
#include <functional>

namespace GeoDevTrain
{

class Tensor
{
public:
    std::vector<int>    dims_;   // N,C,H,W (4-D) or 1-D (bias/scale)
    std::vector<float>  data_;

    int     numel() const;
    int     n() const { return dims_.size()>=1 ? dims_[0] : 0; }
    int     c() const { return dims_.size()>=2 ? dims_[1] : 0; }
    int     h() const { return dims_.size()>=3 ? dims_[2] : 0; }
    int     w() const { return dims_.size()>=4 ? dims_[3] : 0; }
    void    resize( const std::vector<int>& d );
    float*  ptr() { return data_.data(); }
    const float* ptr() const { return data_.data(); }
};

struct TrainParams
{
    int     epochs_     = 5;
    int     batch_      = 1;
    float   lr_         = 1e-4f;
    int     validation_ = 0;      // percent of samples held out
    bool    finetune_   = true;   // false = reinit learnables (He/normal)
    float   dropout_    = 0.3f;
    int     seed_       = 42;
};

struct EpochInfo
{
    int     epoch_   = 0;
    float   loss_    = 0.f;
    float   acc_     = 0.f;
    float   valloss_ = 0.f;
    float   valacc_  = 0.f;
};

typedef std::function<bool(const EpochInfo&)> Progress; // return false => abort
typedef std::function<void(const std::string&)> Log;

/* One loaded sample: 208x240 float image (0..255 scale) + uint8 label map. */
struct Sample
{
    Tensor  img_;   // [1,1,208,240]
    Tensor  lab_;   // [1,1,208,240] values 0 or 1
};

class UNetTrainer
{
public:
    UNetTrainer();
    ~UNetTrainer();

    /* Load the fixed U-Net topology + weights from an opset-13 .onnx.
       Returns false with errmsg_ on parse/validation failure. */
    bool loadModel( const std::string& onnxfile );

    /* Provide training samples.  PNG decoding is done by the caller
       (the workbench uses Qt/QImage); the engine itself stays free of Qt so
       it can be compiled and numerically tested stand-alone. */
    void setSamples( const std::vector<Sample>& samples );

    /* Train.  Progress called once per epoch; return false to abort early. */
    bool train( const TrainParams& p, const Progress& progress = Progress(),
	        const Log& log = Log() );

    /* Write learned weights into a new .onnx (all non-initializer bytes are
       copied verbatim from the source file). */
    bool saveModel( const std::string& outonnx );

    /* Forward one image -> 2-channel probability [1,2,H,W] (softmax axis 1). */
    bool infer( const Tensor& img, Tensor& prob );

    const std::string&  errMsg() const { return errmsg_; }
    const std::vector<EpochInfo>& history() const { return history_; }

private:
    struct Impl;
    Impl* impl_;
    std::string errmsg_;
    std::vector<EpochInfo> history_;
};

} // namespace GeoDevTrain

#endif
