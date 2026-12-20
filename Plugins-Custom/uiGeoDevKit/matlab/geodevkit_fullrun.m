function report = geodevkit_fullrun(cfg)
%GEODEVKIT_FULLRUN MATLAB 后端端到端复跑：训练 -> 预测 -> 评价 -> 与历史结果对比。
%
%   默认配置复现 D:/OpendTect-Docs/_req/train_e2e 的历史条件：
%     - 6 对训练样本（train_tiny/img + train_tiny/lab）
%     - 从原始客户权重 Net-portable.mat 微调 1 epoch
%     - 对 s1.png 对应的 in.f32 做推理
%     - 用 s1.png 标签按工作台 runConfusion() 同口径评价
%
%   所有中间产物写到 cfg.outDir，最终报告 fullrun_report.json。

if nargin < 1
    cfg = struct();
end

base = 'D:/OpendTect-Docs/_req/train_e2e/trained.mat';
imgdir = 'D:/OpendTect-Docs/_req/train_tiny/img';
labdir = 'D:/OpendTect-Docs/_req/train_tiny/lab';
inF = 'D:/OpendTect-Docs/_req/train_e2e/in.f32';
truth = 'D:/OpendTect-Docs/_req/train_tiny/lab/s1.png';
refProb = 'D:/OpendTect-Docs/_req/train_e2e/prob.f32';
outdir = 'D:/pixi/matlab_run';
rawModel = 'D:/OpendTect/inst/share/GeoDevKit/models/sihe_unet_real.mat';
epochs = 1;
batch = 3;
lr = 1e-4;
validation = 20;
thr = 0.5;

names = {'baseModel','imgDir','labDir','inF32','truthPng','refProb', ...
         'outDir','rawModel','epochs','batch','learnRate','validation','threshold'};
vals  = {base,imgdir,labdir,inF,truth,refProb,outdir,rawModel, ...
         epochs,batch,lr,validation,thr};
for i = 1:numel(names)
    if isfield(cfg, names{i})
        vals{i} = cfg.(names{i});
    end
end
[base,imgdir,labdir,inF,truth,refProb,outdir,rawModel, ...
 epochs,batch,lr,validation,thr] = vals{:};

if ~exist(outdir, 'dir')
    mkdir(outdir);
end
diaryFile = fullfile(outdir, 'run.log');
if exist(diaryFile, 'file')
    delete(diaryFile);
end
diary(diaryFile);
diary on;

fprintf('[fullrun] MATLAB %s\n', version);
fprintf('[fullrun] base=%s\n         raw=%s\n         data=%s / %s\n', base, rawModel, imgdir, labdir);

% 固定随机种子，使验证集划分可复现（geodevkit_train 内部 randperm）
rng(0);

% ---------- 1. 训练 ------------------------------------------------------
trainOut = fullfile(outdir, 'trained_matlab.mat');
trainReport = fullfile(outdir, 'train_report.json');
fprintf('\n===== STEP 1 / TRAIN =====\n');
tr = geodevkit_train(imgdir, labdir, rawModel, trainOut, ...
    epochs, batch, lr, validation, 'finetune', 'name', trainReport);
fprintf('[fullrun] train ok=%d pairs=%d finalTrainLoss=%.6f finalTrainAcc=%.4f finalValLoss=%.6f finalValAcc=%.4f\n', ...
    tr.ok, tr.pairs, tr.finalTrainLoss, tr.finalTrainAcc, tr.finalValLoss, tr.finalValAcc);

% ---------- 2. 预测 ------------------------------------------------------
% 2a. 历史权重 trained.mat：用于验证后端可复现（应与 prob.f32 逐点一致）
% 2b. 本次训练出的权重：用于观察训练效果
fprintf('\n===== STEP 2 / PREDICT =====\n');
probBase = fullfile(outdir, 'prob_base.f32');
probNew  = fullfile(outdir, 'prob_trained.f32');
infoBase = geodevkit_unet(inF, probBase, base, 240, 208);
infoNew  = geodevkit_unet(inF, probNew, trainOut, 240, 208);

% ---------- 3. 评价 ------------------------------------------------------
fprintf('\n===== STEP 3 / EVALUATE =====\n');
evBase = geodevkit_evaluate(probBase, truth, thr);
evNew  = geodevkit_evaluate(probNew, truth, thr);

% 历史 prob.f32 也评价一次，验证「同一概率图 -> 同一指标」
evRef = geodevkit_evaluate(refProb, truth, thr);

% ---------- 4. 逐点对比 --------------------------------------------------
fprintf('\n===== STEP 4 / COMPARE =====\n');
pb = readF32(probBase);
pn = readF32(probNew);
pr = readF32(refProb);
cmp = struct();
cmp.baseVsRef.maxAbsDiff = max(abs(pb - pr));
cmp.baseVsRef.meanAbsDiff = mean(abs(pb - pr));
cmp.baseVsRef.rmse = sqrt(mean((pb - pr).^2));
R = corrcoef(pb, pr);
cmp.baseVsRef.corr = R(1,2);
cmp.baseVsRef.thresholdAgreement = mean((pb >= thr) == (pr >= thr));
cmp.trainedVsRef.maxAbsDiff = max(abs(pn - pr));
cmp.trainedVsRef.meanAbsDiff = mean(abs(pn - pr));
cmp.trainedVsRef.rmse = sqrt(mean((pn - pr).^2));
R2 = corrcoef(pn, pr);
cmp.trainedVsRef.corr = R2(1,2);
cmp.trainedVsRef.thresholdAgreement = mean((pn >= thr) == (pr >= thr));
fprintf('[fullrun] base vs ref: maxdiff=%.6g meandiff=%.6g corr=%.8f binAgree=%.6f\n', ...
    cmp.baseVsRef.maxAbsDiff, cmp.baseVsRef.meanAbsDiff, ...
    cmp.baseVsRef.corr, cmp.baseVsRef.thresholdAgreement);
fprintf('[fullrun] trained vs ref: maxdiff=%.6g meandiff=%.6g corr=%.8f binAgree=%.6f\n', ...
    cmp.trainedVsRef.maxAbsDiff, cmp.trainedVsRef.meanAbsDiff, ...
    cmp.trainedVsRef.corr, cmp.trainedVsRef.thresholdAgreement);

% 历史 MATLAB 训练报告（若存在）作为同一脚本的复现参考
hist = struct('available', false);
histFile = 'D:/OpendTect-Docs/_req/train_e2e/trained_report.json';
if exist(histFile, 'file')
    fid = fopen(histFile, 'r');
    raw = fread(fid, Inf, 'char=>char')';
    fclose(fid);
    try
        h = jsondecode(raw);
        hist.available = true;
        hist.pairs = h.pairs;
        hist.epochs = h.epochs;
        hist.finalTrainLoss = h.finalTrainLoss;
        hist.finalTrainAcc = h.finalTrainAcc;
        hist.finalValLoss = h.finalValLoss;
        hist.finalValAcc = h.finalValAcc;
        fprintf('[fullrun] history: trainLoss=%.6f trainAcc=%.4f valLoss=%.6f valAcc=%.4f\n', ...
            hist.finalTrainLoss, hist.finalTrainAcc, hist.finalValLoss, hist.finalValAcc);
    catch
        fprintf('[fullrun] history report unreadable\n');
    end
end

report = struct();
report.timestamp = datestr(now, 'yyyy-mm-dd HH:MM:SS');
report.backend = 'MATLAB R2022a (matlab -batch)';
report.config = struct('epochs', epochs, 'batch', batch, 'learnRate', lr, ...
    'validationPct', validation, 'threshold', thr, 'seed', 0);
report.train = tr;
report.history = hist;
report.predictBase = infoBase;
report.predictTrained = infoNew;
report.evalBase = evBase;
report.evalTrained = evNew;
report.evalRef = evRef;
report.compare = cmp;
report.files = struct('trainedModel', trainOut, 'probBase', probBase, ...
    'probTrained', probNew, 'reportFile', trainReport);

fid = fopen(fullfile(outdir, 'fullrun_report.json'), 'w', 'ieee-le');
fwrite(fid, jsonencode(report));
fclose(fid);
fprintf('\n[fullrun] ALL DONE -> %s\n', outdir);
diary off;
end

function v = readF32(fn)
fid = fopen(fn, 'r', 'ieee-le');
if fid < 0
    error('geodevkit:FullRun', 'cannot open %s', fn);
end
v = fread(fid, Inf, 'single=>double');
fclose(fid);
v = v(:);
end
