# 20261119 ZJH 观微（Guanwei）机器视觉软件 根工程
# 新机器上一条命令完成配置、编译、测试：cmake --workflow --preset default
# 目录按层编号分开存放：00工程底座 01视觉内核 02授权 03相机 04通信 05存储 06检测工具 09界面 10应用 tests
cmake_minimum_required(VERSION 3.25)  # 20261119 ZJH presets v6 与 workflow 预设需要 3.25+

project(Guanwei VERSION 0.1.0 LANGUAGES C CXX)  # 20261119 ZJH 阶段 0 版本号；C 用于对外 C 接口的编译检查

# 20261119 ZJH 工程底座的 cmake 脚本目录加入模块搜索路径，供 include() 和 find_package(HALCON) 使用
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/00工程底座/cmake")

include(GwOptions)       # 20261119 ZJH 工程开关和固定的第三方版本
include(GwDependencies)  # 20261119 ZJH 查找并校验 Qt、HALCON 版本
include(GwHelpers)       # 20261119 ZJH 目标默认编译选项、测试注册函数
include(GwGitHooks)      # 20261119 ZJH 安装提交前格式检查等 git 钩子

# 20261119 ZJH 所有可执行文件、DLL、插件统一输出到 build/<preset>/bin/<配置>，测试运行时不用拷 DLL
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

set(CMAKE_AUTOMOC ON)  # 20261119 ZJH 自动运行 moc 处理 Q_OBJECT / Q_PLUGIN_METADATA

enable_testing()  # 20261119 ZJH 打开 CTest，tests/ 下的用例经 add_test 注册

# 20261119 ZJH 模块按依赖自下而上加入：gw_core 最底层，只依赖 Qt Core
add_subdirectory(01视觉内核/gw_core)
add_subdirectory(01视觉内核/gw_sdk)
add_subdirectory(02授权/gw_license)
add_subdirectory(05存储/gw_store)
add_subdirectory(04通信/gw_comm)
add_subdirectory(03相机/gw_devices)
add_subdirectory(06检测工具/gw_units_logic)
add_subdirectory(06检测工具/gw_units_halcon)  # 20261119 ZJH 内部按 GW_WITH_HALCON 决定是否真正构建
add_subdirectory(09界面/gw_widgets)
add_subdirectory(10应用/gw_app)

# 20261119 ZJH 测试目录受开关控制，默认打开
if(GW_BUILD_TESTS)
    add_subdirectory(tests)
endif()
