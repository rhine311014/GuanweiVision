# 20261119 ZJH gw_app：主程序（界面层），只通过 gw_core 接口访问引擎
add_executable(gw_app WIN32 src/main.cpp)
gw_set_target_defaults(gw_app)
target_link_libraries(gw_app PRIVATE gw_widgets gw_core Qt6::Widgets)
# 20261119 ZJH 构建后把缺省翻译表和品牌包拷到程序旁边；贴牌时替换 brand/ 目录即可
add_custom_command(TARGET gw_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/resources" "$<TARGET_FILE_DIR:gw_app>")
