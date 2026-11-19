# 20261119 ZJH gw_widgets：深色主题控件库和图像视图（任务包 7），骨架占位
add_library(gw_widgets STATIC src/BrandTheme.cpp src/ModuleInfo.cpp)
gw_set_target_defaults(gw_widgets)
target_include_directories(gw_widgets PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_widgets PUBLIC gw_core Qt6::Widgets)
