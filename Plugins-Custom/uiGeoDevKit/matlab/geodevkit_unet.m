function info = geodevkit_unet(inFile,outFile,modelFile,w,h)
%GEODEVKIT_UNET Fault probability map for one attribute image (MATLAB backend).
%
%   The attribute image is passed as a row-major single matrix of uint8-scale
%   values (0..255), exactly what the legacy workbench fed to semanticseg.
%   The fault-class probability is written back row-major as single [h x w].
%
%   See also semanticseg, geodevkit_build_sihe_net.

if nargin < 5
    error('geodevkit:Args','geodevkit_unet needs 5 arguments');
end
w = double(w);
h = double(h);

fid = fopen(inFile,'r','ieee-le');
if fid < 0
    error('geodevkit:IO','cannot open %s',inFile);
end
v = fread(fid,w*h,'single=>single');
fclose(fid);
if numel(v) ~= w*h
    error('geodevkit:IO','attribute map holds %d values, expected %d',numel(v),w*h);
end
img = uint8(reshape(v,[w h])');

fprintf('[geodevkit] building network from %s\n',modelFile);
net = geodevkit_build_sihe_net(modelFile);

expected = net.Layers(1).InputSize;
if numel(expected) ~= 3 || expected(1) ~= h || expected(2) ~= w || expected(3) ~= 1
    error('geodevkit:Size','model expects %dx%dx%d, got %dx%dx1', ...
        expected(1),expected(2),expected(3),h,w);
end

classes = cellstr(net.Layers(end).Classes);
classIndex = find(strcmp(classes,'line'),1);
if isempty(classIndex)
    error('geodevkit:Class','class "line" not found in %s',strjoin(classes,','));
end

fprintf('[geodevkit] semanticseg %dx%d (CPU)\n',h,w);
[~,~,allScores] = semanticseg(img,net,'ExecutionEnvironment','cpu');
p = single(allScores(:,:,classIndex));
if any(~isfinite(p(:)))
    error('geodevkit:Prob','network produced non-finite probabilities');
end

fid = fopen(outFile,'w','ieee-le');
if fid < 0
    error('geodevkit:IO','cannot write %s',outFile);
end
fwrite(fid,p','single');
fclose(fid);

info = struct('min',double(min(p(:))),'max',double(max(p(:))), ...
              'mean',double(mean(p(:))),'classIndex',classIndex);
fprintf('[geodevkit] unet done: min=%.6g max=%.6g mean=%.6g class=%d\n', ...
    info.min,info.max,info.mean,classIndex);
end
