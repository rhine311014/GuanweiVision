# 20261126 ZJH 上位机接口库 gw_host（docs/00 第 4 节、docs/13）：动态库，纯 C 接口，C# 封装和示例在 csharp/（不进 CMake）
add_library(gw_host SHARED
    include/gw_host.h
    src/GwHost.cpp
    src/HostUtil.h
    src/ResultQueue.h
)
gw_set_target_defaults(gw_host)
target_compile_definitions(gw_host PRIVATE GW_HOST_BUILD)  # 20261126 ZJH 导出接口函数
target_include_directories(gw_host PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
# 20261126 ZJH 内核、相机、工具静态链进来；上位机只要 gw_host.dll 加 Qt、HALCON 运行库
target_link_libraries(gw_host PRIVATE gw_core gw_acq gw_tools)
# 20261126 ZJH 非 Windows 下静态库要能链进动态库（Windows 下没有影响）
set_target_properties(gw_core gw_acq gw_tools PROPERTIES POSITION_INDEPENDENT_CODE ON)
gw_deploy_qt(gw_host)  # 20261126 ZJH Qt 运行库和读图插件拷到 gw_host.dll 旁边
