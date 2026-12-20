#________________________________________________________________________
#
# uiGeoDevKit —— 地质解释定制开发工具包（P0 插件骨架）
#
# 关键点：
#  1. OD_IS_PLUGIN yes  -> 生成动态库而不是静态内核模块。
#  2. 不设置 OD_NO_ALO_ENTRY -> 让 OD_ADD_ALO_ENTRIES 生成 .alo 条目，
#     否则 DLL 编得出来但 od_main 启动时不会加载它。
#  3. OD_PLUGIN_ALO_EXEC 指定允许加载该插件的可执行程序。
#  4. 源码/头文件显式枚举（OpendTect 从不用 glob）。
#  5. 翻译单独使用 "geodevkit" 包名，避免改动官方 od_zh_CN.qm。
#________________________________________________________________________

set( OD_MODULE_DEPS uiODMain uiEarthModel EarthModel Geometry uiIo
                    uiBase uiFlatView uiSeis uiTools Well Algo Seis
                    AttributeEngine uiAttributes )
set( OD_FOLDER "OD Custom Plugins" )
set( OD_IS_PLUGIN yes )

set( OD_MODULE_SOURCES
    geodevkitpi.cc
    uigeodevkitinfo.cc
    uigeodevkitintersect.cc
    geodevkitdxf.cc
    uigeodevkitexport.cc
    uigeodevkitt2d.cc
    uigeodevkitcontour.cc
    uigeodevkitbuildfault.cc
    uigeodevkitsectiondxf.cc
    geodevkitdwt.cc
    geodevkitmodwt.cc
    uigeodevkitmodwt.cc
    geodevkitpca.cc
    uigeodevkitpca.cc
    geodevkitattrib.cc
    uigeodevkitattrib.cc
    geodevkitonnx.cc
    uigeodevkitonnx.cc
    geodevkittrain.cc
    geodevkitmatlab.cc
    geodevkitpython.cc
    geodevkitjulia.cc
    geodevkitlelmodel.cc
    uigeodevkitlelmodel.cc
    geodevkitlelmodel3d.cc
    uigeodevkitlelmodel3d.cc
    uigeodevkitfomo.cc
    geodevkitfwi.cc
    uigeodevkitfwi.cc
    geodevkitinv.cc
    geodevkitavo.cc
    geodevkitprestackinv.cc
    uigeodevkitinv.cc
    uigeodevkitprestackinv.cc
    uigeodevkitinvhub.cc
    geodevkitradar.cc
    geodevkitradarsurvey.cc
    uigeodevkitradar.cc
    uigeodevkitdwt.cc
    uigeodevkitml.cc
    uigeodevkitmdi.cc
    uigeodevkitworkbench.cc
    uigeodevkitworkbench_flow.cc
    uigeodevkitworkbench_io.cc
)

set( OD_MODULE_INCFILES
    uigeodevkitinfo.h
    uigeodevkitintersect.h
    geodevkitdxf.h
    uigeodevkitexport.h
    uigeodevkitt2d.h
    uigeodevkitcontour.h
    uigeodevkitbuildfault.h
    uigeodevkitsectiondxf.h
    geodevkitdwt.h
    geodevkitmodwt.h
    uigeodevkitmodwt.h
    geodevkitpca.h
    uigeodevkitpca.h
    geodevkitattrib.h
    uigeodevkitattrib.h
    geodevkitonnx.h
    uigeodevkitonnx.h
    geodevkittrain.h
    geodevkitmatlab.h
    geodevkitpython.h
    geodevkitjulia.h
    geodevkitlelmodel.h
    uigeodevkitlelmodel.h
    geodevkitlelmodel3d.h
    uigeodevkitlelmodel3d.h
    uigeodevkitfomo.h
    geodevkitfwi.h
    uigeodevkitfwi.h
    geodevkitinv.h
    geodevkitavo.h
    geodevkitprestackinv.h
    uigeodevkitinv.h
    uigeodevkitprestackinv.h
    uigeodevkitinvhub.h
    geodevkitradar.h
    geodevkitradarsurvey.h
    uigeodevkitradar.h
    uigeodevkitdwt.h
    uigeodevkitml.h
    uigeodevkitmdi.h
    uigeodevkitworkbench.h
)

set( OD_PLUGIN_ALO_EXEC ${OD_MAIN_EXEC} )

OD_INIT_MODULE()

#-----------------------------------------------------------------------
# 中文翻译：geodevkit_zh_CN.ts -> geodevkit_zh_CN.qm -> inst/share/localizations
#
# OpendTect 的 TextTranslatorLanguage::load() 会为当前语言加载
# "*_<locale>.qm"，并以文件名第一个下划线之前的部分作为 application 名；
# uiString 通过 mTextTranslationClass(..., "geodevkit") 指定同一个包名，
# 因此插件可以拥有独立的 .qm，无需合并进官方 580 KB 的 od_zh_CN.qm。
# 英文界面下找不到 geodevkit_en_US.qm，自然回退为源码里的英文原文。
#-----------------------------------------------------------------------
find_program( GEODEVKIT_LRELEASE
    NAMES lrelease lrelease.exe
    HINTS "${QT_INSTALL_BINS}"
    NO_DEFAULT_PATH )

if ( GEODEVKIT_LRELEASE )
    set( GEODEVKIT_TS "${CMAKE_CURRENT_SOURCE_DIR}/geodevkit_zh_CN.ts" )
    set( GEODEVKIT_QM "${CMAKE_CURRENT_BINARY_DIR}/geodevkit_zh_CN.qm" )
    # conda 的 Qt 把 DLL 放在 Library/bin，而 lrelease.exe 在 lib/qt6/bin；
    # 直接执行会因找不到 Qt6Core.dll 而退出 127，故显式补 PATH。
    add_custom_command(
        OUTPUT "${GEODEVKIT_QM}"
        COMMAND "${CMAKE_COMMAND}" -E env
                "PATH=${QT_INSTALL_BINS};$ENV{PATH}"
                "${GEODEVKIT_LRELEASE}" "${GEODEVKIT_TS}"
                -qm "${GEODEVKIT_QM}"
        DEPENDS "${GEODEVKIT_TS}"
        COMMENT "Compiling uiGeoDevKit Chinese translation"
        VERBATIM )
    add_custom_target( uiGeoDevKitTranslation ALL
                       DEPENDS "${GEODEVKIT_QM}" )
    install( FILES "${GEODEVKIT_QM}"
             DESTINATION "${OD_DATA_INSTALL_RELPATH}/localizations" )
else()
    message( WARNING
        "lrelease not found: uiGeoDevKit Chinese translation will be missing. "
        "Set QT_INSTALL_BINS to the Qt bin directory and reconfigure." )
endif()

# MSVC 默认按本地代码页解释无 BOM 源文件，会把 UTF-8 中文注释与字符串
# 读成乱码。仅对本插件打开 /utf-8，不影响官方内核源码。
if ( MSVC )
    target_compile_options( uiGeoDevKit PRIVATE /utf-8 )
endif()

#-----------------------------------------------------------------------
# ONNX Runtime (native C++ inference). Only the win-x64 slice of the NuGet
# package is vendored (headers + import lib + 2 DLLs, ~21 MB); other
# platforms and the 176 MB archives are excluded by third_party/.gitignore.
# If any of these files is missing, run third_party/download_ort.py and
# re-extract to third_party/ort/ before configuring.
#-----------------------------------------------------------------------
set( GEODEVKIT_ORT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ort" )
set( GEODEVKIT_ORT_REQUIRED
    "${GEODEVKIT_ORT_ROOT}/build/native/include/onnxruntime_cxx_api.h"
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.lib"
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.dll"
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime_providers_shared.dll" )
foreach( ort_file IN LISTS GEODEVKIT_ORT_REQUIRED )
    if ( NOT EXISTS "${ort_file}" )
        message( FATAL_ERROR
            "ONNX Runtime file missing: ${ort_file}\n"
            "Run third_party/download_ort.py to fetch the NuGet package and "
            "extract it into third_party/ort/, then reconfigure." )
    endif()
endforeach()

target_include_directories( uiGeoDevKit PRIVATE
    "${GEODEVKIT_ORT_ROOT}/build/native/include" )
target_link_libraries( uiGeoDevKit
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.lib" )

install( FILES
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime.dll"
    "${GEODEVKIT_ORT_ROOT}/runtimes/win-x64/native/onnxruntime_providers_shared.dll"
    DESTINATION "bin/win64/Release" )

install( FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/models/sihe_unet_placeholder.onnx"
    DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/models" )

# Built-in prediction sample (attribute PNG + matching label PNG), mirroring
# the reference workbench's "内置预测样例" button. The workbench loads these
# from <software>/share/GeoDevKit/samples on demand.
install( DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/samples/"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/samples"
         FILES_MATCHING PATTERN "*.png" )

# The real Sihe weights are customer assets and are intentionally NOT
# committed to the repository. If present locally, install them as well;
# OPTIONAL keeps a clean checkout buildable.
install( FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/models/sihe_unet_real.onnx"
    DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/models"
    OPTIONAL )

#-----------------------------------------------------------------------
# MATLAB backend. The plugin never links the MATLAB Engine: it runs
# "matlab -batch" and exchanges float32 files, so these plain-text .m
# helpers are the whole MATLAB-side implementation and can be audited or
# run standalone. They are installed next to the models so the workbench
# finds them under <software>/share/GeoDevKit/matlab.
#
# Net-portable.mat is the customer's trained network container; ship it
# locally (it is git-ignored) and the MATLAB backend needs nothing else.
#-----------------------------------------------------------------------
install( DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/matlab/"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/matlab"
         FILES_MATCHING PATTERN "*.m" )

#-----------------------------------------------------------------------
# Python training engine. Pure NumPy + onnx plain-text helper, launched by
# "python.exe geodevkit_train.py" through QProcess; nothing is linked at build
# time. Installed under <software>/share/GeoDevKit/python next to the models.
#-----------------------------------------------------------------------
install( DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/python/"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/python"
         FILES_MATCHING PATTERN "*.py" )

install( FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/models/sihe_unet_real.mat"
    DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/models"
    OPTIONAL )

#-----------------------------------------------------------------------
# Mine GPR (*.dat) support: the standalone stdlib-only converter is shipped
# next to the plugin so it can be audited or run in batch without OpendTect.
#-----------------------------------------------------------------------
install( FILES "${CMAKE_CURRENT_SOURCE_DIR}/tools/radar_dat.py"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/tools" )

#-----------------------------------------------------------------------
# Fomo.jl wave-field forward modelling backend. The plugin never links
# Julia: it runs "julia --startup-file=no geodevkit_fwd.jl <workdir>" and
# exchanges float32 files, so this plain-text .jl is the whole Julia-side
# implementation and can be audited or run standalone.
#-----------------------------------------------------------------------
install( DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/julia/"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/julia"
         FILES_MATCHING PATTERN "*.jl" )

#-----------------------------------------------------------------------
# FWI backends. The Python/numpy adjoint-state script and the Madagascar
# wrapper are plain-text helpers installed under share/GeoDevKit/fwi.
# The plugin launches them with QProcess; nothing is linked at build time.
#-----------------------------------------------------------------------
install( DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/fwi/"
         DESTINATION "${OD_DATA_INSTALL_RELPATH}/GeoDevKit/fwi"
         FILES_MATCHING PATTERN "*.py" PATTERN "*.ps1"
                        PATTERN "*.rsf*" PATTERN "SConstruct.real" )
