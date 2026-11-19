# 20261119 ZJH gw_acq：相机抽象、模拟相机（图片文件夹回放、合成图发生器）
# 不依赖 Qt Widgets；读写图片用 Qt Gui 的 QImage（不需要显示设备）
add_library(gw_acq STATIC
    src/Camera.cpp
    src/CameraImageSource.cpp
    src/ImageFile.cpp
    src/SimCameras.cpp
    src/Synth.cpp
)
gw_set_target_defaults(gw_acq)
target_include_directories(gw_acq PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_acq PUBLIC gw_core Qt6::Gui)
