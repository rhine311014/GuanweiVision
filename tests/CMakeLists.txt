# 20261119 ZJH 全工程单元测试（Qt Test）；每个子目录对应一个被测模块
add_subdirectory(plugins)  # 20261119 ZJH 测试用插件
add_subdirectory(core)
add_subdirectory(widgets)
add_subdirectory(sdk)  # 20261119 ZJH C 接口编译检查
