# 20261119 ZJH gw_sdk：对外 C 接口开发包（任务 2.7 只出头文件草案，开发包在阶段 2 交付）
add_library(gw_sdk INTERFACE)
target_include_directories(gw_sdk INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
