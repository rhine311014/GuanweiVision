# 20261119 ZJH gw_core：模型、文件、撤销、执行、日志（docs/02）
# 只依赖 Qt Core，不依赖界面，能无界面跑；静态库，主程序、命令行、用例各自链接
add_library(gw_core STATIC
    src/Align.cpp
    src/AtomicFile.cpp
    src/BlueFilm.cpp
    src/BoardCalib.cpp
    src/Burst.cpp
    src/Cpk.cpp
    src/CrashHandler.cpp
    src/Executor.cpp
    src/FakePlc.cpp
    src/Follow.cpp
    src/Geometry.cpp
    src/GluePath.cpp
    src/Image.cpp
    src/ImageOrient.cpp
    src/Log.cpp
    src/Model.cpp
    src/ModelEdit.cpp
    src/ModelJson.cpp
    src/OrderedJson.cpp
    src/Paths.cpp
    src/PlcMap.cpp
    src/PlcPort.cpp
    src/PlcSettings.cpp
    src/ProcessStats.cpp
    src/ProjectStore.cpp
    src/RecordWriter.cpp
    src/Robot.cpp
    src/Region.cpp
    src/Session.cpp
    src/ShotResult.cpp
    src/StationRunner.cpp
    src/Tool.cpp
    src/ToolRegistry.cpp
    src/Uvw.cpp
    include/gw/core/Session.h  # 20261119 ZJH 含 Q_OBJECT，列出来让 AUTOMOC 处理
)
gw_set_target_defaults(gw_core)
target_include_directories(gw_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")  # 20261119 ZJH 公共头文件
target_link_libraries(gw_core PUBLIC Qt6::Core)  # 20261119 ZJH 依赖方向约束：只允许 Qt Core
# 20261119 ZJH Windows 上写 minidump 需要 dbghelp
if(WIN32)
    target_link_libraries(gw_core PRIVATE dbghelp psapi)
endif()
