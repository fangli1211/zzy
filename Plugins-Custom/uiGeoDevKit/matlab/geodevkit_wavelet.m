function info = geodevkit_wavelet(inFile,outFile,ns,ntr,basis,level,bandMask)
%GEODEVKIT_WAVELET MODWT multi-level reconstruction for the Sihe workbench.
%
%   Equivalent to the legacy helperWavelet4Data.m:
%       wt  = modwt(data,wavelet,level)
%       mra = modwtmra(wt,wavelet)
%       redata = sum(mra(bandMask,:),1)
%
%   Traces are passed as a column-major single matrix [ns x ntr]; the result
%   is written back in the same layout so the caller can read it unchanged.
%
%   bandMask is a logical vector of length level+1:
%       index 1 = D1 ... index level = D_level, index level+1 = A_level
%
%   See also modwt, modwtmra, geodevkit_unet.

if nargin < 7
    error('geodevkit:Args','geodevkit_wavelet needs 7 arguments');
end
ns  = double(ns);
ntr = double(ntr);
level = double(level);
bandMask = logical(reshape(bandMask,1,[]));
if numel(bandMask) ~= level+1
    error('geodevkit:Mask','bandMask must have level+1 = %d entries',level+1);
end
if ~any(bandMask)
    error('geodevkit:Mask','at least one band must be selected');
end

fid = fopen(inFile,'r','ieee-le');
if fid < 0
    error('geodevkit:IO','cannot open input file %s',inFile);
end
A = fread(fid,[ns ntr],'single=>double');
fclose(fid);
if numel(A) ~= ns*ntr
    error('geodevkit:IO','input holds %d samples, expected %d',numel(A),ns*ntr);
end

R = zeros(ns,ntr,'single');
chunk = min(ntr,1024);
for first = 1:chunk:ntr
    last = min(first+chunk-1,ntr);
    X = A(:,first:last);
    wt  = modwt(X,basis,level);
    mra = modwtmra(wt,basis);
    S   = sum(mra(bandMask,:,:),1);
    R(:,first:last) = single(reshape(S,ns,last-first+1));
    fprintf('[geodevkit] modwt %d/%d traces\n',last,ntr);
end

fid = fopen(outFile,'w','ieee-le');
if fid < 0
    error('geodevkit:IO','cannot write %s',outFile);
end
fwrite(fid,R,'single');
fclose(fid);

info = struct('rows',ns,'cols',ntr,'basis',basis,'level',level);
fprintf('[geodevkit] modwt done: %dx%d %s level %d\n',ns,ntr,basis,level);
end
