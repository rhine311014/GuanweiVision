# 20261119 ZJH C 接口草案的编译检查：示例插件按纯 C、/W4 /WX 编译（C++ 编译已手工验证）
add_library(gw_c_api_example MODULE c_api_example_plugin.c)
target_link_libraries(gw_c_api_example PRIVATE gw_sdk)
if(MSVC)
    target_compile_options(gw_c_api_example PRIVATE /W4 /WX /utf-8)
endif()
set_target_properties(gw_c_api_example PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/testplugins_c")
