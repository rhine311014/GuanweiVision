# 20261119 ZJH 测试用插件（任务 2.6），输出到 bin/<配置>/testplugins，与产品插件目录分开
set(GW_TEST_PLUGIN_OUT "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/testplugins")

# 20261119 ZJH 加法、延时、必失败三个假单元
add_library(gw_test_units MODULE gw_test_units/TestUnitsPlugin.cpp)
gw_set_target_defaults(gw_test_units)
target_link_libraries(gw_test_units PRIVATE gw_core)
set_target_properties(gw_test_units PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GW_TEST_PLUGIN_OUT}")

# 20261119 ZJH 接口版本不符的插件，用来验证被拒绝装载
add_library(gw_bad_version_units MODULE gw_bad_version_units/BadVersionPlugin.cpp)
gw_set_target_defaults(gw_bad_version_units)
target_link_libraries(gw_bad_version_units PRIVATE gw_core)
set_target_properties(gw_bad_version_units PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GW_TEST_PLUGIN_OUT}")
