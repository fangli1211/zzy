function net = geodevkit_build_sihe_net(modelFile)
%GEODEVKIT_BUILD_SIHE_NET Rebuild the Sihe U-Net from a portable weight file.
%
%   The customer asset Net-portable.mat does not contain a serialised network
%   object; it contains plain arrays (format 'sihe-unet-weights-v1') that are
%   assembled here with local layer constructors. This is the same procedure
%   the legacy workbench used (load_sihe_model.m), kept in the plugin so that
%   the MATLAB path needs no external application installed.
%
%   See also assembleNetwork, layerGraph, geodevkit_unet.

data = load(modelFile,'model');
if ~isfield(data,'model')
    error('geodevkit:Model','%s does not contain the variable "model"',modelFile);
end
model = data.model;
if ~strcmp(model.format,'sihe-unet-weights-v1')
    error('geodevkit:Model','unsupported model format: %s',model.format);
end

graph = layerGraph();
for i = 1:numel(model.layers)
    s = model.layers{i};
    p = s.parameters;
    name = s.name;
    switch s.kind
        case 'ImageInputLayer'
            layer = imageInputLayer(p.InputSize,'Name',name, ...
                'Normalization',p.Normalization, ...
                'NormalizationDimension',p.NormalizationDimension);
            layer.Mean = p.Mean;
        case 'Convolution2DLayer'
            padding = p.PaddingSize;
            if strcmp(p.PaddingMode,'same'), padding = 'same'; end
            layer = convolution2dLayer(p.FilterSize,p.NumFilters,'Name',name, ...
                'NumChannels',p.NumChannels,'Stride',p.Stride, ...
                'DilationFactor',p.DilationFactor,'Padding',padding);
            layer.Weights = p.Weights;
            layer.Bias = p.Bias;
        case 'TransposedConvolution2DLayer'
            cropping = p.CroppingSize;
            if strcmp(p.CroppingMode,'same'), cropping = 'same'; end
            layer = transposedConv2dLayer(p.FilterSize,p.NumFilters,'Name',name, ...
                'NumChannels',p.NumChannels,'Stride',p.Stride, ...
                'Cropping',cropping);
            layer.Weights = p.Weights;
            layer.Bias = p.Bias;
        case 'BatchNormalizationLayer'
            layer = batchNormalizationLayer('Name',name,'Epsilon',p.Epsilon);
            layer.Offset = p.Offset;
            layer.Scale = p.Scale;
            layer.TrainedMean = p.TrainedMean;
            layer.TrainedVariance = p.TrainedVariance;
        case 'ReLULayer'
            layer = reluLayer('Name',name);
        case 'DropoutLayer'
            layer = dropoutLayer(p.Probability,'Name',name);
        case 'MaxPooling2DLayer'
            padding = p.PaddingSize;
            if strcmp(p.PaddingMode,'same'), padding = 'same'; end
            layer = maxPooling2dLayer(p.PoolSize,'Name',name, ...
                'Stride',p.Stride,'Padding',padding);
        case 'ConcatenationLayer'
            layer = concatenationLayer(p.Dim,p.NumInputs,'Name',name);
        case 'SoftmaxLayer'
            layer = softmaxLayer('Name',name);
        case 'PixelClassificationLayer'
            layer = pixelClassificationLayer('Name',name, ...
                'Classes',p.Classes,'ClassWeights',p.ClassWeights);
        otherwise
            error('geodevkit:Model','unsupported layer: %s',s.kind);
    end
    graph = addLayers(graph,layer);
end

for i = 1:numel(model.sources)
    graph = connectLayers(graph,model.sources{i},model.destinations{i});
end

net = assembleNetwork(graph);
end
