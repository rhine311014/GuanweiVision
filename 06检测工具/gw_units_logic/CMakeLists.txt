# 20261119 ZJH gw_units_logic：逻辑类工具单元插件（Qt 插件，运行时装载），骨架占位
add_library(gw_units_logic MODULE src/ModuleInfo.cpp)
gw_set_target_defaults(gw_units_logic)
target_include_directories(gw_units_logic PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_units_logic PRIVATE gw_core)
# 20261119 ZJH 插件输出到 bin/<配置>/plugins/units，供注册表扫描
set_target_properties(gw_units_logic PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/plugins/units")
