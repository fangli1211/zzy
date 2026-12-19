#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""在真实 OpendTect UI 上用 SEG-Y 直读模式真跑 Alba 数据，
   导出结果体 + 报告 + 截图，供与 Jason 成果体对比。
"""
import os, subprocess, time, sys

ODDIR = r'D:/OpendTect/inst'
EXE   = ODDIR + r'/bin/win64/Release/od_main.exe'
CWD   = r'E:/OpendTectData/Amberjack_Jason'   # 任意有效 survey 即可（SEG-Y 模式不依赖体）
BASE  = r'E:/AI/workbuddy/2026-12-16-10-31-36/m0_alba_mods/'
RUN   = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/ui_alba'
NTR   = int(sys.argv[1]) if len(sys.argv)>1 else 2001   # 道数（inline 0..NTR-1）

NEAR = BASE + 'seismic_near.sgy'
FAR  = BASE + 'seismic_far.sgy'
LF   = r'E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/alba_lf.bin'

def main():
    run  = RUN
    dump = run + '/dump'
    marks= run + '/marks'
    os.makedirs(dump, exist_ok=True); os.makedirs(marks, exist_ok=True)

    env = os.environ.copy()
    for k in list(env):
        if k.lower() in ('https_proxy','http_proxy','all_proxy','no_proxy'):
            env.pop(k, None)
    env['PATH'] = (ODDIR + r'/bin/win64/Release;'
                   + r'D:/OpendTect/.pixi/envs/default/Library/bin;'
                   + env.get('PATH',''))
    env['QT_QPA_PLATFORM_PLUGIN_PATH'] = ODDIR + r'/bin/win64/plugins/platforms'

    # SEG-Y 直读模式
    env['OD_GEODEVKIT_SEGY_MODE']  = '1'
    env['OD_GEODEVKIT_SEGY_FILES'] = NEAR + ',' + FAR
    env['OD_GEODEVKIT_SEGY_NS']    = '151'
    env['OD_GEODEVKIT_SEGY_DT']    = '0.004'
    env['OD_GEODEVKIT_SEGY_T0']    = '1.6'
    env['OD_GEODEVKIT_LF_FILE']    = LF
    # 公共反演参数
    env['OD_GEODEVKIT_PRESTACK_AUTO']    = run
    env['OD_GEODEVKIT_PRESTACK_ANGLES']  = '8.5,30'
    env['OD_GEODEVKIT_PRESTACK_GRID']    = '0:%d:1,1:1:1' % (NTR-1)
    env['OD_GEODEVKIT_PRESTACK_ITERS']   = '40'
    env['OD_GEODEVKIT_PRESTACK_MARKDIR'] = marks
    env['OD_GEODEVKIT_PRESTACK_DUMP']    = dump
    # 层位对齐关（本轮纯反演对比）
    env['OD_GEODEVKIT_HORIZON_ALIGN']    = '0'

    done = run + '/prestack_done.txt'
    if os.path.exists(done): os.remove(done)
    lock = CWD + r'/.od_survey.lock'
    if os.path.exists(lock): os.remove(lock)

    logf = open(run + '/odt_stdout.log','w',encoding='utf-8',errors='replace')
    p = subprocess.Popen([EXE], cwd=CWD, env=env,
                         stdout=logf, stderr=subprocess.STDOUT)
    print('pid=%d NTR=%d' % (p.pid, NTR), flush=True)
    deadline = time.time() + 180
    ok=False
    while time.time() < deadline:
        if os.path.exists(done): ok=True; break
        if p.poll() is not None:
            print('exited',p.returncode); break
        time.sleep(1)
    time.sleep(1)
    try: p.terminate(); p.wait(timeout=8)
    except: p.kill()
    logf.flush(); logf.close()
    print('OK' if ok else 'TIMEOUT', flush=True)
    rp = run + '/prestack_result.txt'
    if os.path.exists(rp): print(open(rp,encoding='utf-8',errors='replace').read(), flush=True)
    print('marks:', os.listdir(marks) if os.path.isdir(marks) else 'none', flush=True)
    print('dump:', sorted(os.listdir(dump)) if os.path.isdir(dump) else 'none', flush=True)

if __name__=='__main__':
    main()
