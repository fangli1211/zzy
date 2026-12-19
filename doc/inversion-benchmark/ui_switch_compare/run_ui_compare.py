#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""同一数据 / 同一网格 / 同一参数，在真实 OpendTect UI 上跑两版：
   版A 层位对齐关 (horizon_align=0)
   版B 层位对齐开 (horizon_align=1, alpha=0.5)
   唯一差别 = 层位对齐开关。各自导出结果体 + 报告 + 截图。
"""
import os, subprocess, time, sys

ODDIR = r'D:/OpendTect/inst'
EXE   = ODDIR + r'/bin/win64/Release/od_main.exe'
CWD   = r'E:/OpendTectData/Amberjack_Jason'
HZ    = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/amberjack_demo_horizons.txt'
ROOT  = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/ui_compare'

GRID  = '2171:2175:1,6005:6020:1'   # 5x16 = 80 道
ANGLES= '8,30'
ITERS = '40'


def run_one(tag, align):
    run   = ROOT + '/' + tag
    dump  = run + '/dump'
    marks = run + '/marks'
    os.makedirs(dump, exist_ok=True)
    os.makedirs(marks, exist_ok=True)

    env = os.environ.copy()
    for k in list(env):
        if k.lower() in ('https_proxy','http_proxy','all_proxy','no_proxy'):
            env.pop(k, None)
    env['PATH'] = (ODDIR + r'/bin/win64/Release;'
                   + r'D:/OpendTect/.pixi/envs/default/Library/bin;'
                   + env.get('PATH',''))
    env['QT_QPA_PLATFORM_PLUGIN_PATH'] = ODDIR + r'/bin/win64/plugins/platforms'

    # --- 公共钩子（两版完全一致）---
    env['OD_GEODEVKIT_PRESTACK_AUTO']   = run
    env['OD_GEODEVKIT_PRESTACK_ANGLES'] = ANGLES
    env['OD_GEODEVKIT_PRESTACK_GRID']   = GRID
    env['OD_GEODEVKIT_PRESTACK_ITERS']  = ITERS
    env['OD_GEODEVKIT_PRESTACK_MARKDIR']= marks
    env['OD_GEODEVKIT_PRESTACK_DUMP']   = dump
    # --- 唯一差别：层位对齐开关 ---
    env['OD_GEODEVKIT_HORIZON_ALIGN']   = '1' if align else '0'
    env['OD_GEODEVKIT_HORIZON_FILE']    = HZ
    env['OD_GEODEVKIT_HORIZON_ALPHA']   = '0.5'

    done = run + '/prestack_done.txt'
    if os.path.exists(done): os.remove(done)
    lock = CWD + r'/.od_survey.lock'
    if os.path.exists(lock): os.remove(lock)

    logf = open(run + '/odt_stdout.log','w',encoding='utf-8',errors='replace')
    p = subprocess.Popen([EXE], cwd=CWD, env=env,
                         stdout=logf, stderr=subprocess.STDOUT)
    print('[%s] pid=%d align=%d' % (tag, p.pid, align), flush=True)
    deadline = time.time() + 90
    ok = False
    while time.time() < deadline:
        if os.path.exists(done):
            ok = True; break
        if p.poll() is not None:
            print('[%s] od_main exited %s' % (tag, p.returncode), flush=True)
            break
        time.sleep(1)
    time.sleep(1)
    # 让结果体导出完成（dump 在 runInversion 末尾同步执行，done 在之后）
    try:
        p.terminate(); p.wait(timeout=8)
    except Exception:
        p.kill()
    logf.flush(); logf.close()

    rp = run + '/prestack_result.txt'
    print('[%s] %s' % (tag, 'OK' if ok else 'TIMEOUT'), flush=True)
    if os.path.exists(rp):
        print('--- %s report ---' % tag, flush=True)
        print(open(rp,encoding='utf-8',errors='replace').read(), flush=True)
    meta = dump + '/meta.txt'
    print('[%s] dump files: %s' % (tag,
          sorted(os.listdir(dump)) if os.path.isdir(dump) else 'NONE'), flush=True)
    return ok


if __name__ == '__main__':
    print('=== 版A: 层位对齐关 ===', flush=True)
    oka = run_one('A_off', 0)
    time.sleep(2)
    print('=== 版B: 层位对齐开 ===', flush=True)
    okb = run_one('B_on', 1)
    print('=== RESULT: A_off=%s B_on=%s ===' % (oka, okb), flush=True)
