# 20261119 ZJH gw_acq：相机抽象、模拟相机（图片文件夹回放、合成图发生器）
# 不依赖 Qt Widgets；读写图片用 Qt Gui 的 QImage（不需要显示设备）
add_library(gw_acq STATIC
    src/AlignSimCam.cpp
    src/Camera.cpp
    src/CameraImageSource.cpp
    src/FilmSim.cpp
    src/HikCamera.cpp
    src/HikFrameRules.cpp  # 20261129 ZJH 海康出帧的判断（不要 SDK，能单独测）
    src/HikFrameRules.h
    src/ImageFile.cpp
    src/LineScan.cpp
    src/SimCameras.cpp
    src/Synth.cpp
)
gw_set_target_defaults(gw_acq)
target_include_directories(gw_acq PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_acq PUBLIC gw_core Qt6::Gui)

# 20261123 ZJH 海康相机：MVS 安装时设的 MVCAM_COMMON_RUNENV 指向开发包目录（Includes 下有头文件）；只用头文件，不链接 .lib
if(NOT GW_WITH_HIK STREQUAL "OFF")
    find_path(GW_MVS_INCLUDE_DIR MvCameraControl.h HINTS "$ENV{MVCAM_COMMON_RUNENV}/Includes")
    # 20261123 ZJH 找到了：带上海康相机
    if(GW_MVS_INCLUDE_DIR)
        target_include_directories(gw_acq PRIVATE "${GW_MVS_INCLUDE_DIR}")
        target_compile_definitions(gw_acq PRIVATE GW_HAVE_HIK=1)
        message(STATUS "Guanwei: Hikvision MVS headers at ${GW_MVS_INCLUDE_DIR}")
    elseif(GW_WITH_HIK STREQUAL "ON")
        message(FATAL_ERROR "Guanwei: GW_WITH_HIK=ON but MvCameraControl.h not found (set MVCAM_COMMON_RUNENV)")
    else()
        message(STATUS "Guanwei: Hikvision MVS headers not found, Hik camera disabled")
    endif()
endif()
