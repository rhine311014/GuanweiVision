# 20261119 ZJH gw_app：主程序（界面层），只通过 gw_core 接口访问引擎
add_executable(gw_app WIN32 src/main.cpp)
gw_set_target_defaults(gw_app)
target_link_libraries(gw_app PRIVATE gw_widgets gw_core Qt6::Widgets)
