# 20261119 ZJH gw_tools：各检测工具（图像源、假工具、HALCON 工具）
# 不依赖 Qt Widgets；HALCON 类型只在本模块内部使用，不出现在公共头文件里
add_library(gw_tools STATIC
    src/BasicTools.cpp
    src/BasicTools.h
    src/GrayRefine.cpp
    src/GrayRefine.h
    src/Builtin.cpp
    src/DistanceTool.cpp
    src/DistanceTool.h
    src/HalconGuard.cpp
    src/HalconGuard.h
    src/JudgeSendTools.cpp
    src/JudgeSendTools.h
    src/ModelContours.cpp
    include/gw/tools/ModelContours.h
)
gw_set_target_defaults(gw_tools)
target_include_directories(gw_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_tools PUBLIC gw_core)
# 20261119 ZJH 有 HALCON 才编 HALCON 工具；没有时这些工具保持不可用
if(GW_HAVE_HALCON)
    target_sources(gw_tools PRIVATE
        src/HalconSupport.cpp
        src/HalconSupport.h
        src/MeasureTools.cpp
        src/MeasureTools.h
        src/ShapeTool.cpp
        src/ShapeTool.h
    )
    target_link_libraries(gw_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(gw_tools PRIVATE GW_HAVE_HALCON)
endif()
