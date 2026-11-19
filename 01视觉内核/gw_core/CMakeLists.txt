# 20261119 ZJH gw_core：流程引擎核心（数据类型、单元接口、流程模型、执行）
# 只依赖 Qt Core，不依赖任何界面模块；做成 DLL，主程序和各插件共享同一份注册表
include(GenerateExportHeader)

add_library(gw_core SHARED
    src/AttachmentStore.cpp
    src/Branding.cpp
    src/BuiltinUnits.cpp
    src/FlowEditor.cpp
    src/FlowIo.cpp
    src/FlowMigration.cpp
    src/FlowModel.cpp
    src/FlowValidator.cpp
    src/Geometry.cpp
    src/Graphics.cpp
    src/Image.cpp
    src/Log.cpp
    src/ModuleInfo.cpp
    src/OrderedJson.cpp
    src/PinResolver.cpp
    src/Status.cpp
    src/UnitInterface.cpp
    src/UnitRegistry.cpp
    src/Value.cpp
    src/VisibleWhen.cpp
)
gw_set_target_defaults(gw_core)

# 20261119 ZJH 生成导出宏头文件 gw/core/GwCoreExport.h（GW_CORE_EXPORT）
generate_export_header(gw_core
    BASE_NAME GW_CORE
    EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/include/gw/core/GwCoreExport.h")

target_include_directories(gw_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"           # 20261119 ZJH 公共头文件
    "${CMAKE_CURRENT_BINARY_DIR}/include")          # 20261119 ZJH 生成的导出宏头
target_link_libraries(gw_core PUBLIC Qt6::Core)     # 20261119 ZJH 依赖方向约束：只允许 Qt Core
