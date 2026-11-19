# 20261119 ZJH gw_tools：各检测工具（图像源、假工具、HALCON 工具）
# 不依赖 Qt Widgets；HALCON 类型只在本模块内部使用。P0-5 起填入实现，现在只是接口库
add_library(gw_tools INTERFACE)
target_include_directories(gw_tools INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_tools INTERFACE gw_core)
