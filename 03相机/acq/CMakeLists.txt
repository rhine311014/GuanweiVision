# 20261119 ZJH gw_acq：相机抽象、模拟相机（图片文件夹回放、合成图发生器）
# 不依赖 Qt Widgets；P0-4 起填入实现，现在只是接口库
add_library(gw_acq INTERFACE)
target_include_directories(gw_acq INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_acq INTERFACE gw_core)
