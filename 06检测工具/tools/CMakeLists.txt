# 20261119 ZJH gw_tools：各检测工具（图像源、假工具、HALCON 工具）
# 不依赖 Qt Widgets；HALCON 类型只在本模块内部使用，不出现在公共头文件里
add_library(gw_tools STATIC
    src/AlignSolver.cpp
    include/gw/tools/AlignSolver.h
    src/AnomalyPost.cpp
    src/AnomalyPost.h
    src/BasicTools.cpp
    src/BoardFinder.cpp
    include/gw/tools/BoardFinder.h
    src/LensCalib.cpp
    include/gw/tools/LensCalib.h
    src/BasicTools.h
    src/GrayRefine.cpp
    src/GrayRefine.h
    src/Builtin.cpp
    src/CalcTool.cpp
    src/CalcTool.h
    src/DistanceTool.cpp
    src/DistanceTool.h
    src/FitTool.cpp
    src/FitTool.h
    src/GeometryTool.cpp
    src/GeometryTool.h
    src/HalconGuard.cpp
    src/HalconGuard.h
    src/JudgeSendTools.cpp
    src/JudgeSendTools.h
    src/ModelContours.cpp
    include/gw/tools/ModelContours.h
    src/HalconRuntime.cpp
    src/DelayLoadGuard.cpp
    src/DelayLoadGuard.h
    src/HalconRoot.cpp
    src/HalconRoot.h
    src/TimingPriority.cpp
    src/TimingPriority.h
)
gw_set_target_defaults(gw_tools)
target_include_directories(gw_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_tools PUBLIC gw_core)
# 20261119 ZJH 有 HALCON 才编 HALCON 工具；没有时这些工具保持不可用
if(GW_HAVE_HALCON)
    target_sources(gw_tools PRIVATE
        src/CodeTool.cpp
        src/CodeTool.h
        src/ColorTool.cpp
        src/ColorTool.h
        src/CompareTools.cpp
        src/CompareTools.h
        src/OcrTool.cpp
        src/OcrTool.h
        src/HalconSupport.cpp
        src/HalconSupport.h
        src/AiLineTool.cpp
        src/AiLineTool.h
        src/AiMatchTool.cpp
        src/AiMatchTool.h
        src/AnomalyTool.cpp
        src/AnomalyTool.h
        src/DlModel.cpp
        src/DlModel.h
        src/DlTool.cpp
        src/DlTool.h
        src/EllipseTool.cpp
        src/EllipseTool.h
        src/ExtremeTool.cpp
        src/ExtremeTool.h
        src/FindTools.cpp
        src/FindTools.h
        src/FlawTools.cpp
        src/FlawTools.h
        src/ImageTools.cpp
        src/ImageTools.h
        src/GlueTool.cpp
        src/GlueTool.h
        src/InspectTools.cpp
        src/InspectTools.h
        src/MeasureTools.cpp
        src/MeasureTools.h
        src/PitchTool.cpp
        src/PitchTool.h
        src/PreprocessTool.cpp
        src/PreprocessTool.h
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
# 20261126 ZJH ONNX Runtime（可选）：深度学习工具收 ONNX 模型包。onnxruntime.dll 延迟加载（没有它的机器程序照样能开）；
# DLL 拷到程序旁边——Windows 的 System32 里有个旧版同名 DLL，程序目录比它先找到
if(GW_HAVE_HALCON AND GW_HAVE_ORT)
    target_sources(gw_tools PRIVATE src/OrtRunner.cpp src/OrtRunner.h)
    target_link_libraries(gw_tools PRIVATE ONNXRuntime::ONNXRuntime)
    target_compile_definitions(gw_tools PRIVATE GW_HAVE_ORT)
    target_link_options(gw_tools INTERFACE "/DELAYLOAD:onnxruntime.dll")
    foreach(strOrtDll onnxruntime.dll onnxruntime_providers_shared.dll onnxruntime_providers_cuda.dll)
        if(EXISTS "${GW_ORT_LIB_DIR}/${strOrtDll}")
            add_custom_command(TARGET gw_tools POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/bin/$<CONFIG>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${GW_ORT_LIB_DIR}/${strOrtDll}"
                        "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/${strOrtDll}"
                VERBATIM)
        endif()
    endforeach()
endif()
