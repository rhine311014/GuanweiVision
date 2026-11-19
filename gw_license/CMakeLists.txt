# 20261119 ZJH gw_license：阶段 0 骨架占位，后续任务填充
add_library(gw_license STATIC src/ModuleInfo.cpp)
gw_set_target_defaults(gw_license)
target_include_directories(gw_license PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_license PUBLIC gw_core)  # 20261119 ZJH 只经 gw_core 的接口访问引擎
