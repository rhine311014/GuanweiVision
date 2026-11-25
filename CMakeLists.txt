# 20261119 ZJH 观微（Guanwei）机器视觉软件 根工程
# 新机器上一条命令完成配置、编译、测试：cmake --workflow --preset default
# 目录按层编号分开存放：00工程底座 01视觉内核/core 03相机/acq 04通信/comm 05存储/store 06检测工具/tools 08上位机接口/host 10应用/app 10应用/cli tests testdata
cmake_minimum_required(VERSION 3.25)  # 20261119 ZJH presets v6 与 workflow 预设需要 3.25+

project(Guanwei VERSION 2026.11.1 LANGUAGES CXX)  # 20261124 ZJH 版本号：年.月.序号（docs/08 第 2 节）

# 20261119 ZJH 工程底座的 cmake 脚本目录加入模块搜索路径，供 include() 和 find_package(HALCON) 使用
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/00工程底座/cmake")

include(GwOptions)       # 20261119 ZJH 工程开关和固定的第三方版本
include(GwDependencies)  # 20261119 ZJH 查找并校验 Qt、HALCON 版本
include(GwHelpers)       # 20261119 ZJH 目标默认编译选项、测试注册函数
include(GwGitHooks)      # 20261119 ZJH 安装提交前格式检查等 git 钩子

# 20261119 ZJH 所有可执行文件、DLL 统一输出到 build/<preset>/bin/<配置>，测试运行时不用拷 DLL
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set(CMAKE_AUTOMOC ON)  # 20261119 ZJH 自动运行 moc 处理 Q_OBJECT

enable_testing()  # 20261119 ZJH 打开 CTest，tests/ 下的用例经 add_test 注册

# 20261119 ZJH 模块按依赖自下而上加入：core 最底层，只依赖 Qt Core；acq、tools 不依赖界面
add_subdirectory(01视觉内核/core)
add_subdirectory(03相机/acq)
add_subdirectory(04通信/comm)
add_subdirectory(05存储/store)
add_subdirectory(06检测工具/tools)
add_subdirectory(08上位机接口/host)  # 20261126 ZJH 上位机接口库（P6）
add_subdirectory(10应用/app)
add_subdirectory(10应用/cli)

# 20261119 ZJH 测试目录受开关控制，默认打开
if(GW_BUILD_TESTS)
    add_subdirectory(tests)
endif()
