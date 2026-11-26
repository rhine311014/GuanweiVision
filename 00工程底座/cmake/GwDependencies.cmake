# 20261119 ZJH 第三方依赖查找与版本校验

# 20261119 ZJH 版本不符时的统一处理：默认报错，打开 GW_ALLOW_VERSION_MISMATCH 时只告警
function(gw_version_mismatch strMessage)
    if(GW_ALLOW_VERSION_MISMATCH)
        message(WARNING "${strMessage}")  # 20261119 ZJH 临时放行
    else()
        message(FATAL_ERROR "${strMessage}\n(set -DGW_ALLOW_VERSION_MISMATCH=ON to override)")
    endif()
endfunction()

# ---------------------------------------------------------------- Qt
# 20261119 ZJH 没有通过 -D 或 CMakeUserPresets 指定 Qt6_DIR（或上次没找到、缓存成 NOTFOUND）时，
# 退回到同名环境变量（本机已设置），并强制写回缓存
if((NOT Qt6_DIR OR Qt6_DIR MATCHES "NOTFOUND") AND DEFINED ENV{Qt6_DIR})
    file(TO_CMAKE_PATH "$ENV{Qt6_DIR}" strQtDirFromEnv)  # 20261119 ZJH 反斜杠转正斜杠
    set(Qt6_DIR "${strQtDirFromEnv}" CACHE PATH "Qt6 cmake config dir" FORCE)
endif()

# 20261119 ZJH 一次找齐全工程用到的 Qt 模块；core/acq/tools 只链接 Core，界面才链接 Widgets
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test Network Sql)  # 20261123 ZJH Network 只给用例里的假 PLC 服务端用；Sql 记录库

# 20261119 ZJH 校验 Qt 版本与固定版本一致
if(NOT Qt6_VERSION VERSION_EQUAL GW_QT_VERSION)
    gw_version_mismatch("Qt version ${Qt6_VERSION} != pinned ${GW_QT_VERSION}")
endif()
message(STATUS "Guanwei: Qt ${Qt6_VERSION} at ${QT6_INSTALL_PREFIX}")

# 20261119 ZJH Qt 的 bin 目录，测试运行时要加到 PATH 才能找到 Qt DLL
set(GW_QT_BIN_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" CACHE INTERNAL "")
# 20261119 ZJH Qt 插件目录（platforms 等），测试运行时给 QT_PLUGIN_PATH
set(GW_QT_PLUGIN_DIR "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}" CACHE INTERNAL "")

# ---------------------------------------------------------------- HALCON
set(GW_HAVE_HALCON OFF)  # 20261119 ZJH 默认认为没有 HALCON，下面找到后再置 ON
# 20261119 ZJH OFF 时完全不找
if(NOT GW_WITH_HALCON STREQUAL "OFF")
    find_package(HALCON QUIET)  # 20261119 ZJH cmake/FindHALCON.cmake
    # 20261119 ZJH 找到了：校验版本
    if(HALCON_FOUND)
        # 20261119 ZJH 只比较前两段（年.月）
        string(REGEX MATCH "^[0-9]+\\.[0-9]+" strHalconYm "${HALCON_VERSION}")
        if(NOT strHalconYm VERSION_EQUAL GW_HALCON_VERSION)
            gw_version_mismatch("HALCON version ${HALCON_VERSION} != pinned ${GW_HALCON_VERSION}")
        endif()
        set(GW_HAVE_HALCON ON)  # 20261119 ZJH 可构建 HALCON 工具
        message(STATUS "Guanwei: HALCON ${HALCON_VERSION} at ${HALCON_ROOT}")
    # 20261119 ZJH 要求必须有但没找到：报错
    elseif(GW_WITH_HALCON STREQUAL "ON")
        message(FATAL_ERROR "GW_WITH_HALCON=ON but HALCON not found (set HALCONROOT)")
    # 20261119 ZJH AUTO 且没找到：只提示，HALCON 工具跳过
    else()
        message(STATUS "Guanwei: HALCON not found, HALCON tools skipped")
    endif()
endif()

# ---------------------------------------------------------------- ONNX Runtime（docs/12 待确认 317：深度学习收 ONNX 包）
# 20261126 ZJH 可选：找不到时 ONNX 模型包导入时说清“本机没有 ONNX Runtime”，编译不失败。
# 位置：CMake 变量 GW_ORT_ROOT，或环境变量 ORT_ROOT / ONNXRUNTIME_ROOT（解压的 onnxruntime-win-x64-gpu-<版本> 目录）
set(GW_ORT_VERSION "1.22.0" CACHE STRING "Pinned ONNX Runtime version")
set(GW_HAVE_ORT OFF)
if(NOT GW_ORT_ROOT)
    if(DEFINED ENV{ORT_ROOT})
        file(TO_CMAKE_PATH "$ENV{ORT_ROOT}" GW_ORT_ROOT)
    elseif(DEFINED ENV{ONNXRUNTIME_ROOT})
        file(TO_CMAKE_PATH "$ENV{ONNXRUNTIME_ROOT}" GW_ORT_ROOT)
    endif()
endif()
if(GW_ORT_ROOT AND EXISTS "${GW_ORT_ROOT}/include/onnxruntime_cxx_api.h" AND EXISTS "${GW_ORT_ROOT}/lib/onnxruntime.lib")
    file(STRINGS "${GW_ORT_ROOT}/VERSION_NUMBER" strOrtVersion LIMIT_COUNT 1)
    string(STRIP "${strOrtVersion}" strOrtVersion)
    # 20261126 ZJH 版本对不上：和 Qt、HALCON 一样按固定版本来
    if(NOT strOrtVersion VERSION_EQUAL GW_ORT_VERSION)
        gw_version_mismatch("ONNX Runtime version ${strOrtVersion} != pinned ${GW_ORT_VERSION}")
    endif()
    set(GW_HAVE_ORT ON)
    set(GW_ORT_LIB_DIR "${GW_ORT_ROOT}/lib" CACHE INTERNAL "")
    if(NOT TARGET ONNXRuntime::ONNXRuntime)
        add_library(ONNXRuntime::ONNXRuntime INTERFACE IMPORTED)
        target_include_directories(ONNXRuntime::ONNXRuntime INTERFACE "${GW_ORT_ROOT}/include")
        target_link_libraries(ONNXRuntime::ONNXRuntime INTERFACE "${GW_ORT_ROOT}/lib/onnxruntime.lib")
    endif()
    message(STATUS "Guanwei: ONNX Runtime ${strOrtVersion} at ${GW_ORT_ROOT}")
else()
    message(STATUS "Guanwei: ONNX Runtime not found (set ORT_ROOT), ONNX model packages disabled")
endif()
