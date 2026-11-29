# 20261126 ZJH 上位机接口库用例
# 结果队列、缓冲区小工具（只用标准库，不起相机）
gw_add_test(NAME tst_host_queue SOURCES tst_host_queue.cpp LIBS gw_host)
target_include_directories(tst_host_queue PRIVATE "${PROJECT_SOURCE_DIR}/08上位机接口/host/src")
# 20261126 ZJH 经 C 接口走一遍：打开方案、触发、取结果、取图、换品种、改参数（合成图用 gw-cli gen 生成）
gw_add_test(NAME tst_host SOURCES tst_host.cpp LIBS gw_host gw_core)
add_dependencies(tst_host gw-cli)
# 20261129 ZJH 用例要用内部头 HostUtil.h 里的 activeCallsForTest
target_include_directories(tst_host PRIVATE "${PROJECT_SOURCE_DIR}/08上位机接口/host/src")
