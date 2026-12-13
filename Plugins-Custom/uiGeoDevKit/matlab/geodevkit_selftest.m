function info = geodevkit_selftest(modelFile)
%GEODEVKIT_SELFTEST Report the MATLAB side capabilities needed by the plugin.
%
%   Prints one informative line per capability so the C++ bridge can show the
%   result inside the OpendTect workbench "compute environment" dialog.

info = struct();
info.release = version;
info.computer = computer;
fprintf('[geodevkit] MATLAB %s (%s)\n',info.release,info.computer);

v = ver;
names = {v.Name};
info.wavelet = any(strcmp(names,'Wavelet Toolbox'));
info.deeplearning = any(strcmp(names,'Deep Learning Toolbox'));
fprintf('[geodevkit] Wavelet Toolbox: %s\n',ternary(info.wavelet));
fprintf('[geodevkit] Deep Learning Toolbox: %s\n',ternary(info.deeplearning));

info.model = false;
info.modelMessage = 'model file not supplied';
if nargin >= 1 && ~isempty(modelFile)
    if exist(modelFile,'file') ~= 2
        info.modelMessage = sprintf('not found: %s',modelFile);
    else
        try
            net = geodevkit_build_sihe_net(modelFile);
            info.model = true;
            sz = net.Layers(1).InputSize;
            info.modelMessage = sprintf('ok, input %dx%dx%d, %d layers', ...
                sz(1),sz(2),sz(3),numel(net.Layers));
        catch err
            info.modelMessage = err.message;
        end
    end
end
fprintf('[geodevkit] U-Net network: %s (%s)\n',ternary(info.model),info.modelMessage);
end

function s = ternary(ok)
if ok
    s = 'available';
else
    s = 'MISSING';
end
end
