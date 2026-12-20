function m = geodevkit_evaluate(probFile, truthFile, threshold)
%GEODEVKIT_EVALUATE 与工作台「混淆矩阵 / 后验概率」同口径的 MATLAB 评价。
%
%   m = geodevkit_evaluate(probFile, truthFile, threshold)
%
%   probFile   geodevkit_unet 写出的行优先 single f32 概率图
%   truthFile  二值标签 PNG（255=断层，0=背景），尺寸与概率图一致
%   threshold  二值化阈值，默认 0.5（与工作台 evalThreshold 一致）
%
%  返回的 m 与工作台 runConfusion()/runPosterior() 使用完全相同的公式：
%    TP/FP/TN/FN、Accuracy、Precision、Recall、F1、IoU
%    可靠(p>=0.9)/较可靠(0.7<=p<0.9)/不可靠(thr<=p<0.7)/非断层
%    alpha=sum|y-p|, MAE=alpha/n

if nargin < 3 || isempty(threshold)
    threshold = 0.5;
end

fid = fopen(probFile, 'r', 'ieee-le');
if fid < 0
    error('geodevkit:Eval', 'cannot open probability file: %s', probFile);
end
v = fread(fid, inf, 'single=>double');
fclose(fid);

% 与 geodevkit_unet.m 的写出方向一致：行优先 w×h，转置回 h×w
n = numel(v);
w = 240; h = 208;
if n ~= w*h
    error('geodevkit:Eval', 'expected 208x240 (%d) values, got %d', w*h, n);
end
p = reshape(v, [w h])';

t = imread(truthFile);
if size(t, 3) == 3
    t = rgb2gray(t);
end
if ~isequal(size(t), [h w])
    t = imresize(t, [h w], 'nearest');
end
y = double(t) > 127;

if any(~isfinite(p(:)))
    error('geodevkit:Eval', 'probability contains non-finite values');
end

pred = p >= threshold;
tp = sum(sum(pred & y));
fp = sum(sum(pred & ~y));
fn = sum(sum(~pred & y));
tn = sum(sum(~pred & ~y));
N = numel(p);

acc = (tp + tn) / N;
if tp + fp > 0, prec = tp / (tp + fp); else, prec = 0; end
if tp + fn > 0, rec  = tp / (tp + fn); else, rec  = 0; end
if prec + rec > 0, f1 = 2*prec*rec/(prec+rec); else, f1 = 0; end
if tp + fp + fn > 0, iou = tp / (tp + fp + fn); else, iou = 0; end

reliable = sum(sum(p >= 0.9));
fairly   = sum(sum(p >= 0.7 & p < 0.9));
weak     = sum(sum(p >= threshold & p < 0.7));
nonfault = sum(sum(p < threshold));
faultpts = reliable + fairly + weak;
alpha = sum(sum(abs(y - p)));
mae = alpha / N;

m = struct();
m.threshold = threshold;
m.size = sprintf('%dx%d', h, w);
m.TP = tp; m.FP = fp; m.TN = tn; m.FN = fn;
m.Accuracy = acc; m.Precision = prec; m.Recall = rec;
m.F1 = f1; m.IoU = iou;
m.p_min = min(p(:)); m.p_max = max(p(:)); m.p_mean = mean(p(:));
m.reliable = reliable; m.fairly = fairly; m.weak = weak;
m.nonfault = nonfault;
if faultpts > 0
    m.reliable_share = reliable/faultpts;
    m.fairly_share   = fairly/faultpts;
    m.weak_share     = weak/faultpts;
else
    m.reliable_share = 0;
    m.fairly_share   = 0;
    m.weak_share     = 0;
end
m.alpha = alpha; m.MAE = mae;
m.pairs = N;

fprintf('[gdk-eval] thr=%.2f TP=%d FP=%d TN=%d FN=%d Acc=%.4f Prec=%.4f Rec=%.4f F1=%.4f IoU=%.4f\n', ...
    threshold, tp, fp, tn, fn, acc, prec, rec, f1, iou);
fprintf('[gdk-eval] p[%.6g,%.6g] mean=%.6g reliable=%d fairly=%d weak=%d alpha=%.4f MAE=%.6f\n', ...
    m.p_min, m.p_max, m.p_mean, reliable, fairly, weak, alpha, mae);
end
