# 20261119 ZJH 查找 HALCON（C++ 接口）
# 输入：环境变量 HALCONROOT、HALCONARCH（缺省 x64-win64），或 CMake 变量 HALCON_ROOT
# 输出：HALCON_FOUND、HALCON_VERSION、HALCON_ROOT，导入目标 HALCON::HALCONCpp

# 20261119 ZJH 没有显式给 HALCON_ROOT 时取环境变量
if(NOT HALCON_ROOT AND DEFINED ENV{HALCONROOT})
    file(TO_CMAKE_PATH "$ENV{HALCONROOT}" HALCON_ROOT)
endif()
# 20261119 ZJH 体系结构子目录名，缺省 64 位 Windows
set(strHalconArch "x64-win64")
if(DEFINED ENV{HALCONARCH})
    set(strHalconArch "$ENV{HALCONARCH}")
endif()

# 20261119 ZJH 头文件：HalconCpp.h 位于 include/halconcpp/ 下，HALCON_INCLUDE_DIR 取 include/
find_path(HALCON_INCLUDE_DIR NAMES halconcpp/HalconCpp.h PATHS "${HALCON_ROOT}/include" NO_DEFAULT_PATH)
# 20261119 ZJH C++ 接口库和底层库
find_library(HALCON_CPP_LIBRARY NAMES halconcpp PATHS "${HALCON_ROOT}/lib/${strHalconArch}" NO_DEFAULT_PATH)
find_library(HALCON_C_LIBRARY NAMES halcon PATHS "${HALCON_ROOT}/lib/${strHalconArch}" NO_DEFAULT_PATH)

# 20261119 ZJH 版本号从安装目录下的 version.txt 读取，例如 26.05.0.0
if(EXISTS "${HALCON_ROOT}/version.txt")
    file(STRINGS "${HALCON_ROOT}/version.txt" HALCON_VERSION LIMIT_COUNT 1)
    string(STRIP "${HALCON_VERSION}" HALCON_VERSION)
endif()

include(FindPackageHandleStandardArgs)
# 20261119 ZJH 头文件、两个库、版本号都齐才算找到
find_package_handle_standard_args(HALCON
    REQUIRED_VARS HALCON_INCLUDE_DIR HALCON_CPP_LIBRARY HALCON_C_LIBRARY
    VERSION_VAR HALCON_VERSION)

# 20261119 ZJH 找到后建一个导入目标，插件只链接这个目标
if(HALCON_FOUND AND NOT TARGET HALCON::HALCONCpp)
    add_library(HALCON::HALCONCpp INTERFACE IMPORTED)
    target_include_directories(HALCON::HALCONCpp INTERFACE
        "${HALCON_INCLUDE_DIR}" "${HALCON_INCLUDE_DIR}/halconcpp")
    target_link_libraries(HALCON::HALCONCpp INTERFACE "${HALCON_CPP_LIBRARY}" "${HALCON_C_LIBRARY}")
    # 20261119 ZJH HALCON DLL 所在目录，测试运行时加入 PATH
    set(HALCON_BIN_DIR "${HALCON_ROOT}/bin/${strHalconArch}" CACHE INTERNAL "")
endif()
mark_as_advanced(HALCON_INCLUDE_DIR HALCON_CPP_LIBRARY HALCON_C_LIBRARY)
