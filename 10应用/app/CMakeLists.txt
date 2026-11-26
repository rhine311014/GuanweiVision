# 20261119 ZJH guanwei：主程序（界面）。界面代码放在静态库 gw_app_ui 里，验收用例（Qt Test 驱动界面）也链接它
add_library(gw_app_ui STATIC
    src/AppController.cpp
    src/AppController.h
    src/AppControllerAlign.cpp
    src/AppControllerFilm.cpp
    src/AppControllerCalib.cpp
    src/ArrayMapView.cpp
    src/ArrayMapView.h
    src/Dialogs.cpp
    src/Dialogs.h
    src/ImageCanvas.cpp
    src/ImageCanvas.h
    src/MainWindow.cpp
    src/MainWindow.h
    src/ProductionView.cpp
    src/ProductionView.h
    src/SetupView.cpp
    src/SetupView.h
    src/SetupViewAlign.cpp
    src/SetupViewFilm.cpp
    src/SetupViewCalib.cpp
    src/Theme.cpp
    src/Theme.h
    src/ToolLibrary.cpp
    src/ToolLibrary.h
)
gw_set_target_defaults(gw_app_ui)
target_include_directories(gw_app_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(gw_app_ui PUBLIC gw_core gw_acq gw_comm gw_store gw_tools Qt6::Widgets)

add_executable(guanwei WIN32 src/main.cpp)
gw_set_target_defaults(guanwei)
target_link_libraries(guanwei PRIVATE gw_app_ui)
gw_deploy_qt(guanwei)  # 20261119 ZJH bin 下双击就能开
# 20261124 ZJH 操作卡拷到程序旁边（〔帮助〕从 <程序目录>/操作卡 读；安装包也从这里带）
add_custom_command(TARGET gw_app_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PROJECT_SOURCE_DIR}/docs/操作卡"
            "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/操作卡"
    COMMENT "Copying operation cards"
    VERBATIM)
