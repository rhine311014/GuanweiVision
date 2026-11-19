# 20261119 ZJH guanwei：主程序（界面）。只通过 gw_core / gw_acq / gw_tools 的接口访问引擎
add_executable(guanwei WIN32
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
)
gw_set_target_defaults(guanwei)
target_link_libraries(guanwei PRIVATE gw_core gw_acq gw_tools Qt6::Widgets)
