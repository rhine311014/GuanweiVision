# 20261119 ZJH gw-cli 用例（起子进程跑命令行）
gw_add_test(NAME tst_cli_gen SOURCES tst_cli_gen.cpp LIBS gw_acq)
add_dependencies(tst_cli_gen gw-cli)  # 20261119 ZJH 先构建命令行
gw_add_test(NAME tst_cli_run SOURCES tst_cli_run.cpp LIBS gw_core)
add_dependencies(tst_cli_run gw-cli)
# 20261124 ZJH gw-cli check 自检：没有 HALCON 时照样能开、说清
gw_add_test(NAME tst_cli_check SOURCES tst_cli_check.cpp LIBS gw_tools)
add_dependencies(tst_cli_check gw-cli)
