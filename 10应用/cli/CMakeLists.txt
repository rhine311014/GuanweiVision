# 20261119 ZJH gw-cli：无界面命令行（docs/02）。run 跑拍照位，gen 生成合成图（P0-4、P0-5 填入）
add_executable(gw-cli
    src/main.cpp
    src/CliCommon.h
    src/GenCommand.cpp
    src/RunCommand.cpp
)
gw_set_target_defaults(gw-cli)
target_link_libraries(gw-cli PRIVATE gw_core gw_acq gw_tools)
gw_deploy_qt(gw-cli)  # 20261119 ZJH 不加 PATH 也能直接跑
