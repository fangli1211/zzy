@echo off
setlocal
set "VC=E:/VS2022/VC/Tools/MSVC/14.44.35207"
set "KIT=C:/Program Files (x86)/Windows Kits/10"
set "SDKVER=10.0.22621.0"
set "COND=D:/OpendTect/.pixi/envs/default/Library"
set "PATH=%VC%\bin\Hostx64\x64;%KIT%\bin\%SDKVER%\x64;%COND%\bin;%PATH%"
set "QT_QPA_PLATFORM_PLUGIN_PATH=%COND%\lib\qt6\plugins\platforms"
set "QT_PLUGIN_PATH=%COND%\lib\qt6\plugins"
set "DTECT_DATA=E:/OpendTectData"

rem ---- P4 leave-one-out: per-well time-domain AI in LF model; W5 held out ----
rem Bug fixed: AI_TWT_DIR matches <wellname>_ai.txt so each well uses its own AI.
rem LF excludes W5 -> W5 is a true blind well for QC.
set "OD_GEODEVKIT_INV=1"
set "OD_GEODEVKIT_INV_AUTO=E:/AI/workbuddy/2026-12-16-10-31-36/inversion_compare/amberjack_W1_P5lp8b_W5"
set "OD_GEODEVKIT_INV_WELL=W1"
set "OD_GEODEVKIT_INV_SEIS=Amberjack_Seismic"
set "OD_GEODEVKIT_INV_ALG=bli"
set "OD_GEODEVKIT_INV_GRID=2171:2336:1,6005:6269:1,0.5:2.5"
set "OD_GEODEVKIT_INV_NITER=60"
set "OD_GEODEVKIT_INV_AISTD=200000"
set "OD_GEODEVKIT_INV_CORRDIST=6"
set "OD_GEODEVKIT_INV_NOISEPCT=20"
set "OD_GEODEVKIT_INV_TIE_NTR=7"
rem ---- per-well time-domain AI (FIX) + W5 held out from low-freq model ----
set "OD_GEODEVKIT_INV_AI_TWT_DIR=E:/AI/workbuddy/2026-12-16-10-31-36/amberjack_prepared/time_ai_dir"
set "OD_GEODEVKIT_INV_LF_EXCLUDE=W5"
rem ---- P5: output low-pass at 8Hz to suppress high-frequency AI overshoot ----
set "OD_GEODEVKIT_INV_OUTPUT_LP=8"
set "OD_GEODEVKIT_INV_PREFIX=ODT_AJ_W1_P5lp8b_W5"
set "OD_GEODEVKIT_INV_OUT=ip,res,syn,rel"
set "OD_GEODEVKIT_INV_WRITE=1"

cd /d "D:/OpendTect"
echo === launching od_main BLI inversion P4 leave-one-out (W5 held out, OUTPUT LP 8Hz) ===
"D:/OpendTect/inst/bin/win64/Release/od_main.exe" --dataroot "E:/OpendTectData" --survey Amberjack_Jason
