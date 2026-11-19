# 20261119 ZJH gw_units_halcon：HALCON 工具单元插件；没有 HALCON 时跳过
# HALCON 类型（HObject、HTuple）只在本插件内部出现，不出插件
if(NOT GW_HAVE_HALCON)
    return()  # 20261119 ZJH 未找到 HALCON 或被关闭，不构建本插件
endif()
add_library(gw_units_halcon MODULE src/ModuleInfo.cpp)
gw_set_target_defaults(gw_units_halcon)
target_include_directories(gw_units_halcon PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_units_halcon PRIVATE gw_core HALCON::HALCONCpp)
set_target_properties(gw_units_halcon PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/plugins/units")
