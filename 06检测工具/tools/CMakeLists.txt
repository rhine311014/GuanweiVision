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
    src/GeometryTool.cpp
    src/GeometryTool.h
    src/HalconGuard.cpp
    src/HalconGuard.h
    src/JudgeSendTools.cpp
    src/JudgeSendTools.h
    src/ModelContours.cpp
    include/gw/tools/ModelContours.h
    src/HalconRuntime.cpp
)
gw_set_target_defaults(gw_tools)
target_include_directories(gw_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_tools PUBLIC gw_core)
# 20261119 ZJH 有 HALCON 才编 HALCON 工具；没有时这些工具保持不可用
if(GW_HAVE_HALCON)
    target_sources(gw_tools PRIVATE
        src/CodeTool.cpp
        src/CodeTool.h
        src/OcrTool.cpp
        src/OcrTool.h
        src/HalconSupport.cpp
        src/HalconSupport.h
        src/DlTool.cpp
        src/DlTool.h
        src/GlueTool.cpp
        src/GlueTool.h
        src/InspectTools.cpp
        src/InspectTools.h
        src/MeasureTools.cpp
        src/MeasureTools.h
        src/RegionSupport.cpp
        src/RegionSupport.h
        src/ShapeTool.cpp
        src/ShapeTool.h
    )
    target_link_libraries(gw_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(gw_tools PRIVATE GW_HAVE_HALCON)
    # 20261124 ZJH HALCON 延迟加载：没装 HALCON 的机器上程序照样能开；启动自检查出来后 HALCON 工具标灰、顶上红字说清，
    # 自检不过就再也不碰 HALCON（docs/08 第 2 节）
    # 20261124 ZJH 只直接用 halconcpp.dll（它再去加载 halcon.dll）
    target_link_options(gw_tools INTERFACE "/DELAYLOAD:halconcpp.dll")
    target_link_libraries(gw_tools PUBLIC delayimp)
endif()
