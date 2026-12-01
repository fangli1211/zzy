function build_sihe_unet_onnx(outfile)
% Build a standard 208x240x1, 2-class U-Net and export it to ONNX.
% NOTE: this is an ARCHITECTURE PLACEHOLDER with random weights. The real Sihe
% weights (Net-portable.mat) are not present in the unpacked workbench.
rng(42,'twister');

inSize = [208 240 1];
g = layerGraph(imageInputLayer(inSize,'Name','input', ...
    'Normalization','zerocenter','NormalizationDimension','element', ...
    'Mean',zeros(inSize,'single')));

% Encoder
[g, e1] = addBlock(g,'enc1','input',16);
g = addLayers(g,maxPooling2dLayer(2,'Stride',2,'Padding','same','Name','pool1'));
g = connectLayers(g,e1,'pool1');

[g, e2] = addBlock(g,'enc2','pool1',32);
g = addLayers(g,maxPooling2dLayer(2,'Stride',2,'Padding','same','Name','pool2'));
g = connectLayers(g,e2,'pool2');

[g, e3] = addBlock(g,'enc3','pool2',64);
g = addLayers(g,maxPooling2dLayer(2,'Stride',2,'Padding','same','Name','pool3'));
g = connectLayers(g,e3,'pool3');

[g, e4] = addBlock(g,'enc4','pool3',128);
g = addLayers(g,maxPooling2dLayer(2,'Stride',2,'Padding','same','Name','pool4'));
g = connectLayers(g,e4,'pool4');

% Bottleneck
[g,bottleneck] = addBlock(g,'bneck','pool4',256);

% Decoder: tconv -> concat with matching encoder skip -> two convs
[g,d4] = addUp(g,'up4',bottleneck,e4,128,128,'cat4','dec4');
[g,d3] = addUp(g,'up3',d4,e3,64,64,'cat3','dec3');
[g,d2] = addUp(g,'up2',d3,e2,32,32,'cat2','dec2');
[g,d1] = addUp(g,'up1',d2,e1,16,16,'cat1','dec1');

g = addLayers(g,convolution2dLayer(1,2,'Padding','same','Name','output_conv'));
g = connectLayers(g,'dec1_relu2','output_conv');
g = addLayers(g,softmaxLayer('Name','softmax'));
g = connectLayers(g,'output_conv','softmax');

x = dlarray(zeros(208,240,1,'single'),'SSCB');
net = dlnetwork(g,x);
y = predict(net,x);
fprintf('network output size = %d x %d x %d\n',size(y,1),size(y,2),size(y,3));
exportONNXNetwork(net,outfile);
fprintf('ONNX exported: %s\n',outfile);
end

function [g,last] = addBlock(g,prefix,inName,nf)
c1 = [prefix '_conv1']; b1 = [prefix '_bn1']; r1 = [prefix '_relu1'];
c2 = [prefix '_conv2']; b2 = [prefix '_bn2']; r2 = [prefix '_relu2'];
g = addLayers(g,convolution2dLayer(3,nf,'Padding','same','Name',c1));
g = addLayers(g,batchNormalizationLayer('Name',b1));
g = addLayers(g,reluLayer('Name',r1));
g = connectLayers(g,inName,c1); g = connectLayers(g,c1,b1); g = connectLayers(g,b1,r1);
g = addLayers(g,convolution2dLayer(3,nf,'Padding','same','Name',c2));
g = addLayers(g,batchNormalizationLayer('Name',b2));
g = addLayers(g,reluLayer('Name',r2));
g = connectLayers(g,r1,c2); g = connectLayers(g,c2,b2); g = connectLayers(g,b2,r2);
last = r2;
end

function [g,last] = addUp(g,prefix,inName,skipName,nfOut,nfConv,catName,convPrefix)
up = [prefix '_tconv'];
g = addLayers(g,transposedConv2dLayer(2,nfOut,'Stride',2,'Cropping','same','Name',up));
g = connectLayers(g,inName,up);
g = addLayers(g,concatenationLayer(3,2,'Name',catName));
g = connectLayers(g,up,[catName '/in1']); g = connectLayers(g,skipName,[catName '/in2']);
[g,last] = addBlock(g,convPrefix,catName,nfConv);
end
