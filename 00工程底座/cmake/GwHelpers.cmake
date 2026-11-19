# 20261119 ZJH 目标默认编译选项和测试注册函数

# 20261119 ZJH 给目标统一设置 C++20、MSVC 警告级别和 UTF-8 源码编码
function(gw_set_target_defaults target)
    target_compile_features(${target} PUBLIC cxx_std_20)  # 20261119 ZJH 全工程 C++20
    # 20261119 ZJH MSVC 专用选项
    if(MSVC)
        # 20261119 ZJH /utf-8 源码和执行字符集都按 UTF-8（中文注释和字面量不乱码）
        # /permissive- 严格标准；/Zc:__cplusplus 让 __cplusplus 报真实值（Qt 要求）
        target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive- /Zc:__cplusplus /EHsc)
        # 20261119 ZJH 避免 windows.h 的 min/max 宏和冗余头
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    # 20261119 ZJH 关闭 Qt 的 slots/signals/emit 关键字宏，统一写 Q_SLOTS/Q_SIGNALS/Q_EMIT，避免与变量名冲突
    target_compile_definitions(${target} PRIVATE QT_NO_KEYWORDS)
    # 20261119 ZJH 版本号给命令行和界面显示
    target_compile_definitions(${target} PRIVATE GW_VERSION_STRING="${PROJECT_VERSION}")
endfunction()

# 20261119 ZJH 注册一个 Qt Test 用例
# 用法：gw_add_test(NAME tst_xxx SOURCES a.cpp LIBS gw_core)
function(gw_add_test)
    cmake_parse_arguments(ARG "" "NAME" "SOURCES;LIBS" ${ARGN})
    add_executable(${ARG_NAME} ${ARG_SOURCES})
    gw_set_target_defaults(${ARG_NAME})
    target_link_libraries(${ARG_NAME} PRIVATE Qt6::Test ${ARG_LIBS})
    # 20261119 ZJH 测试数据目录写成编译期宏，用例里用 GW_TEST_DATA_DIR 拼路径
    target_compile_definitions(${ARG_NAME} PRIVATE
        GW_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/testdata"
        GW_BIN_DIR="${CMAKE_BINARY_DIR}/bin/$<CONFIG>")
    add_test(NAME ${ARG_NAME} COMMAND ${ARG_NAME})
    # 20261119 ZJH 运行时把 Qt bin 和 HALCON bin 加到 PATH 前面，无界面平台跑 offscreen
    set(listEnvMods
        "PATH=path_list_prepend:${GW_QT_BIN_DIR}"
        "QT_PLUGIN_PATH=set:${GW_QT_PLUGIN_DIR}"
        "QT_QPA_PLATFORM=set:offscreen")
    # 20261119 ZJH 有 HALCON 时把它的 DLL 目录也加进去
    if(HALCON_BIN_DIR)
        list(APPEND listEnvMods "PATH=path_list_prepend:${HALCON_BIN_DIR}")
    endif()
    set_tests_properties(${ARG_NAME} PROPERTIES ENVIRONMENT_MODIFICATION "${listEnvMods}")
endfunction()
