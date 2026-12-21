function report = geodevkit_train(imgDir, labDir, baseModel, outModel, ...
    epochs, batchSize, learnRate, validationPct, initMode, pairing, reportFile)
%GEODEVKIT_TRAIN Train the Sihe U-Net on pairs of grayscale PNG images.
%
%   report = geodevkit_train(imgDir, labDir, baseModel, outModel, ...
%       epochs, batchSize, learnRate, validationPct, initMode, pairing, reportFile)
%
%   imgDir      folder holding training images (PNG, uint8 grayscale).
%   labDir      folder holding matching binary label PNG (0 = background,
%               255 = line).  Pairing is controlled by `pairing`.
%   baseModel   sihe-unet-weights-v1 .mat used as the architecture template
%               and (for initMode='finetune') as the initial weights.
%   outModel    destination .mat, written in the SAME weights-v1 format so
%               geodevkit_unet.m / geodevkit_build_sihe_net.m can load it
%               without any change.
%   epochs      max training epochs (positive integer).
%   batchSize   mini-batch size (positive integer).
%   learnRate   initial Adam learning rate (positive scalar).
%   validationPct  percentage of pairs held out for validation (0..50).
%   initMode    'finetune' (continue from baseModel) or 'scratch'
%               (same architecture, He-initialised weights).
%   pairing     'name' (same base file name), 'sorted' (sort both lists and
%               pair by index), 'shared' (one label reused for all images).
%   reportFile  optional path; a JSON report is written there.
%
%   Progress lines start with "[gdk-train]" so the C++ bridge can show them.

report = struct('ok', false, 'message', '', 'pairs', 0, 'epochs', epochs, ...
    'trainLoss', [], 'trainAcc', [], 'valLoss', [], 'valAcc', [], ...
    'finalTrainLoss', [], 'finalTrainAcc', [], 'finalValLoss', [], ...
    'finalValAcc', [], 'outModel', outModel);

if nargin < 11
    reportFile = '';
end

try
    % ---- align with the reference software (train_sihe_model.m) --------
    % The reference seeds the global RNG with rng(42,'twister') at the very
    % beginning, so the validation split is reproducible. Mirror that here
    % so that same-parameter runs pick the SAME train/validation pairs.
    rng(42, 'twister');
    fprintf('[gdk-train] start: img=%s lab=%s base=%s\n', imgDir, labDir, baseModel);

    % ---- verify inputs -------------------------------------------------
    assert(ischar(imgDir) && exist(imgDir, 'dir') == 7, '训练数据文件夹不存在: %s', imgDir);
    assert(ischar(labDir) && exist(labDir, 'dir') == 7, '训练标签文件夹不存在: %s', labDir);
    assert(exist(baseModel, 'file') == 2, '基础权重文件不存在: %s', baseModel);
    assert(epochs >= 1 && batchSize >= 1 && learnRate > 0, '训练参数无效');
    assert(validationPct >= 0 && validationPct <= 50, '验证集比例须在 0..50');

    imgs = sort(namesOfPng(imgDir));
    labs = sort(namesOfPng(labDir));
    assert(~isempty(imgs), '训练数据文件夹内没有 PNG');
    assert(~isempty(labs), '训练标签文件夹内没有 PNG');

    pairs = makePairs(imgs, labs, pairing, imgDir, labDir);
    npairs = numel(pairs);
    report.pairs = npairs;
    fprintf('[gdk-train] paired %d samples (mode=%s)\n', npairs, pairing);

    % ---- stage matching filenames for the datastores -------------------
    stage = tempname();
    mkdir(stage);
    cleanup = onCleanup(@() rmdir(stage, 's'));
    for i = 1:npairs
        copyfile(pairs(i).img, fullfile(stage, sprintf('im_%04d.png', i)));
        copyfile(pairs(i).lab, fullfile(stage, sprintf('lb_%04d.png', i)));
    end
    imDirS = fullfile(stage, 'im');
    lbDirS = fullfile(stage, 'lb');
    mkdir(imDirS); mkdir(lbDirS);
    movefile(fullfile(stage, 'im_*.png'), imDirS);
    movefile(fullfile(stage, 'lb_*.png'), lbDirS);

    readImg = @(f) readGrayPng(f);
    imds = imageDatastore(imDirS, 'FileExtensions', '.png', 'ReadFcn', readImg);
    classes = {'background', 'line'};
    labelIDs = [0 1];
    readLab = @(f) readLabelPng(f);
    pxds = pixelLabelDatastore(lbDirS, classes, labelIDs, ...
        'FileExtensions', '.png', 'ReadFcn', readLab);

    % ---- split validation ----------------------------------------------
    % Mirror train_sihe_model.m exactly: floor(), unsorted order slices.
    % With rng(42,'twister') and 10 pairs @ 20% this yields val=[7,6],
    % train=[5 1 4 9 10 3 8 2] -- the same split as the reference tool.
    order = randperm(npairs);
    nval = floor(npairs * validationPct / 100);
    ntrain = npairs - nval;
    if nval > 0
        valIdx = order(1:nval);
        trainIdx = order(nval+1:end);
    else
        valIdx = [];
        trainIdx = order;
    end
    imdsTrain = subset(imds, trainIdx);
    pxdsTrain = subset(pxds, trainIdx);
    if nval > 0
        imdsVal = subset(imds, valIdx);
        pxdsVal = subset(pxds, valIdx);
    end

    % ---- class weights from the TRAINING subset -------------------------
    % Reference: positive = sum([pairs(trainIndices).foreground]);
    %            pixels   = numel(trainIndices)*208*240;
    %            classWeights = [positive, pixels-positive]/pixels;
    % This heavily up-weights the rare 'line' class (~0.96 vs 0.04) and is
    % the main reason the reference has much higher recall than our old
    % fixed [0.3, 0.7] weights.
    positive = 0;
    for i = 1:numel(trainIdx)
        lab = readLabelPng(pairs(trainIdx(i)).lab);
        positive = positive + double(sum(lab(:)));
    end
    pixels = numel(trainIdx) * 208 * 240;
    classWeights = [positive, pixels - positive] / pixels;
    fprintf('[gdk-train] classWeights=[%.6f %.6f] (positive=%d/%d)\n', ...
        classWeights(1), classWeights(2), positive, pixels);

    % ---- build a layerGraph from the v1 weight file --------------------
    % trainNetwork with datastores needs a LayerGraph (not an assembled
    % DAGNetwork). buildGraphFromModel fills the weights for fine-tuning.
    graph = buildGraphFromModel(baseModel, ~strcmpi(initMode, 'scratch'), classWeights);
    if strcmpi(initMode, 'scratch')
        fprintf('[gdk-train] initialising weights from scratch (He)\n');
    else
        fprintf('[gdk-train] fine-tuning from %s\n', baseModel);
    end

    % ---- training options ----------------------------------------------
    args = {'MaxEpochs', epochs, ...
            'MiniBatchSize', batchSize, ...
            'InitialLearnRate', learnRate, ...
            'L2Regularization', 0.0005, ...   % match train_sihe_model.m
            'Verbose', true, ...
            'VerboseFrequency', 1, ...
            'Plots', 'none', ...
            'Shuffle', 'every-epoch', ...
            'ExecutionEnvironment', 'cpu'};
    dsTrain = combine(imdsTrain, pxdsTrain);
    if nval > 0
        dsVal = combine(imdsVal, pxdsVal);
        args = [args, {'ValidationData', dsVal, ...
                       'ValidationFrequency', max(1, ceil(ntrain/batchSize))}];
    end
    opts = trainingOptions('adam', args{:});

    fprintf('[gdk-train] training: %d train / %d val, %d epochs, batch=%d, lr=%g\n', ...
        ntrain, nval, epochs, batchSize, learnRate);

    [net, info] = trainNetwork(dsTrain, graph, opts);

    % ---- collect history -----------------------------------------------
    if isfield(info, 'TrainingLoss')
        report.trainLoss = double(info.TrainingLoss(:))';
    end
    if isfield(info, 'TrainingAccuracy')
        report.trainAcc = double(info.TrainingAccuracy(:))';
    end
    if isfield(info, 'ValidationLoss')
        report.valLoss = double(info.ValidationLoss(:))';
    end
    if isfield(info, 'ValidationAccuracy')
        report.valAcc = double(info.ValidationAccuracy(:))';
    end
    if ~isempty(report.trainLoss)
        report.finalTrainLoss = report.trainLoss(end);
    end
    if ~isempty(report.trainAcc)
        report.finalTrainAcc = report.trainAcc(end);
    end
    if ~isempty(report.valLoss)
        report.finalValLoss = report.valLoss(end);
    end
    if ~isempty(report.valAcc)
        report.finalValAcc = report.valAcc(end);
    end

    % ---- write weights back in the v1 format ---------------------------
    data = load(baseModel, 'model');
    model = data.model;
    assert(strcmp(model.format, 'sihe-unet-weights-v1'), 'unsupported base model');
    lnames = {model.layers{1}.name};
    % some layers may share a name; build a map on first occurrence
    for i = 1:numel(model.layers)
        name = model.layers{i}.name;
        src = findLayerByName(net.Layers, name);
        if isempty(src)
            continue;
        end
        p = model.layers{i}.parameters;
        switch model.layers{i}.kind
            case {'Convolution2DLayer', 'TransposedConvolution2DLayer'}
                if isprop(src, 'Weights') && ~isempty(src.Weights)
                    p.Weights = single(src.Weights);
                end
                if isprop(src, 'Bias') && ~isempty(src.Bias)
                    p.Bias = single(src.Bias);
                end
            case 'BatchNormalizationLayer'
                if isprop(src, 'Offset')
                    p.Offset = single(src.Offset);
                    p.Scale = single(src.Scale);
                    p.TrainedMean = single(src.TrainedMean);
                    p.TrainedVariance = single(src.TrainedVariance);
                end
            otherwise
                % no learnable parameters to sync
        end
        model.layers{i}.parameters = p;
    end
    model.reference = 'geodevkit_train.m';
    save(outModel, 'model');
    report.outModel = outModel;
    report.ok = true;
    report.message = sprintf('trained %d pairs, %d epochs', npairs, epochs);
    fprintf('[gdk-train] done: %s (trainAcc=%.4f)\n', outModel, report.finalTrainAcc);

catch ME
    report.ok = false;
    report.message = ME.message;
    fprintf('[gdk-train] ERROR: %s\n', ME.message);
end

if ~isempty(reportFile)
    fid = fopen(reportFile, 'w', 'ieee-le');
    if fid > 0
        fwrite(fid, jsonencode(report));
        fclose(fid);
    end
end
end

% ---------- helpers ------------------------------------------------------

function names = namesOfPng(dirPath)
    d = dir(fullfile(dirPath, '*.png'));
    names = {d(~[d.isdir]).name};
    if isempty(names)
        d = dir(fullfile(dirPath, '*.PNG'));
        names = {d(~[d.isdir]).name};
    end
    names = names(:);
end

function pairs = makePairs(imgs, labs, mode, imgDir, labDir)
    switch lower(mode)
        case 'shared'
            assert(numel(labs) == 1, '共用标签模式要求标签文件夹只有一张 PNG');
            labPath = fullfile(labDir, labs{1});
            pairs = struct('img', {}, 'lab', {});
            for i = 1:numel(imgs)
                pairs(i).img = fullfile(imgDir, imgs{i});
                pairs(i).lab = labPath;
            end
        case 'sorted'
            assert(numel(imgs) == numel(labs), '排序配对要求图像与标签数量相同');
            pairs = struct('img', {}, 'lab', {});
            for i = 1:numel(imgs)
                pairs(i).img = fullfile(imgDir, imgs{i});
                pairs(i).lab = fullfile(labDir, labs{i});
            end
        otherwise  % name
            [~, imgBase] = cellfun(@fileparts, imgs, 'UniformOutput', false);
            [~, labBase] = cellfun(@fileparts, labs, 'UniformOutput', false);
            pairs = struct('img', {}, 'lab', {});
            k = 0;
            for i = 1:numel(imgBase)
                hit = find(strcmpi(imgBase{i}, labBase), 1);
                if isempty(hit)
                    error('geodevkit:Pair', '没有同名标签: %s', imgs{i});
                end
                k = k + 1;
                pairs(k).img = fullfile(imgDir, imgs{i});
                pairs(k).lab = fullfile(labDir, labs{hit});
            end
            assert(k == numel(labs), '标签文件夹含未匹配的 PNG');
    end
end

function img = readGrayPng(f)
    img = imread(f);
    if size(img, 3) == 3
        img = rgb2gray(img);
    end
    if size(img, 1) ~= 208 || size(img, 2) ~= 240
        img = imresize(img, [208 240]);
    end
end

function lab = readLabelPng(f)
    lab = imread(f);
    if size(lab, 3) == 3
        lab = rgb2gray(lab);
    end
    if size(lab, 1) ~= 208 || size(lab, 2) ~= 240
        lab = imresize(lab, [208 240], 'nearest');
    end
    lab = uint8(double(lab) > 127);
end

function layer = findLayerByName(layers, name)
    layer = [];
    for i = 1:numel(layers)
        if strcmp(layers(i).Name, name)
            layer = layers(i);
            return;
        end
    end
end

function graph = buildGraphFromModel(modelFile, useWeights, classWeights)
    if nargin < 3
        classWeights = [];   % fall back to the weights stored in the model
    end
    data = load(modelFile, 'model');
    if ~isfield(data, 'model')
        error('geodevkit:Model', '%s has no model variable', modelFile);
    end
    model = data.model;
    assert(strcmp(model.format, 'sihe-unet-weights-v1'), 'unsupported model format');
    graph = layerGraph();
    for i = 1:numel(model.layers)
        s = model.layers{i};
        p = s.parameters;
        name = s.name;
        switch s.kind
            case 'ImageInputLayer'
                layer = imageInputLayer(p.InputSize, 'Name', name, ...
                    'Normalization', p.Normalization, ...
                    'NormalizationDimension', p.NormalizationDimension);
                if isfield(p, 'Mean') && useWeights
                    layer.Mean = p.Mean;
                end
            case 'Convolution2DLayer'
                pad = p.PaddingSize;
                if strcmp(p.PaddingMode, 'same'), pad = 'same'; end
                layer = convolution2dLayer(p.FilterSize, p.NumFilters, 'Name', name, ...
                    'NumChannels', p.NumChannels, 'Stride', p.Stride, ...
                    'DilationFactor', p.DilationFactor, 'Padding', pad);
                if useWeights
                    layer.Weights = p.Weights; layer.Bias = p.Bias;
                end
            case 'TransposedConvolution2DLayer'
                crop = p.CroppingSize;
                if strcmp(p.CroppingMode, 'same'), crop = 'same'; end
                layer = transposedConv2dLayer(p.FilterSize, p.NumFilters, 'Name', name, ...
                    'NumChannels', p.NumChannels, 'Stride', p.Stride, 'Cropping', crop);
                if useWeights
                    layer.Weights = p.Weights; layer.Bias = p.Bias;
                end
            case 'BatchNormalizationLayer'
                layer = batchNormalizationLayer('Name', name, 'Epsilon', p.Epsilon);
                if useWeights
                    layer.Offset = p.Offset; layer.Scale = p.Scale;
                    layer.TrainedMean = p.TrainedMean;
                    layer.TrainedVariance = p.TrainedVariance;
                end
            case 'ReLULayer'
                layer = reluLayer('Name', name);
            case 'DropoutLayer'
                layer = dropoutLayer(p.Probability, 'Name', name);
            case 'MaxPooling2DLayer'
                pad = p.PaddingSize;
                if strcmp(p.PaddingMode, 'same'), pad = 'same'; end
                layer = maxPooling2dLayer(p.PoolSize, 'Name', name, ...
                    'Stride', p.Stride, 'Padding', pad);
            case 'ConcatenationLayer'
                layer = concatenationLayer(p.Dim, p.NumInputs, 'Name', name);
            case 'SoftmaxLayer'
                layer = softmaxLayer('Name', name);
            case 'PixelClassificationLayer'
                cw = p.ClassWeights;
                if ~isempty(classWeights)
                    cw = classWeights;   % use dynamically computed weights
                end
                layer = pixelClassificationLayer('Name', name, ...
                    'Classes', p.Classes, 'ClassWeights', cw);
            otherwise
                error('geodevkit:Model', 'unsupported layer: %s', s.kind);
        end
        graph = addLayers(graph, layer);
    end
    for i = 1:numel(model.sources)
        graph = connectLayers(graph, model.sources{i}, model.destinations{i});
    end
end

function net = reinitLearnables(net)
    for i = 1:numel(net.Layers)
        lyr = net.Layers(i);
        if isa(lyr, 'Convolution2DLayer') || isa(lyr, 'TransposedConvolution2DLayer')
            sz = size(lyr.Weights);
            fanIn = prod(sz(1:end-1));
            scale = sqrt(2 / fanIn);  % He normal
            net.Layers(i).Weights = single(randn(sz) * scale);
            net.Layers(i).Bias = single(zeros(size(lyr.Bias)));
        elseif isa(lyr, 'BatchNormalizationLayer')
            net.Layers(i).Offset = single(zeros(size(lyr.Offset)));
            net.Layers(i).Scale = single(ones(size(lyr.Scale)));
            net.Layers(i).TrainedMean = single(zeros(size(lyr.TrainedMean)));
            net.Layers(i).TrainedVariance = single(ones(size(lyr.TrainedVariance)));
        end
    end
end
