# 20261119 ZJH guanwei：主程序（界面）。界面代码放在静态库 gw_app_ui 里，验收用例（Qt Test 驱动界面）也链接它
add_library(gw_app_ui STATIC
    src/AppController.cpp
    src/AppController.h
    src/AppControllerAlign.cpp
    src/AppControllerFilm.cpp
    src/AppControllerRobot.cpp
    src/AppControllerLens.cpp
    src/AppControllerCalib.cpp
    src/ArrayMapView.cpp
    src/ArrayMapView.h
    src/Brand.cpp
    src/Brand.h
    src/Dialogs.cpp
    src/Dialogs.h
    src/ImageCanvas.cpp
    src/ImageCanvas.h
    src/MainWindow.cpp
    src/MainWindow.h
    src/MeasureChart.cpp
    src/MeasureChart.h
    src/ProductionView.cpp
    src/ProductionView.h
    src/SetupView.cpp
    src/SetupView.h
    src/SetupViewAlign.cpp
    src/SetupViewRobot.cpp
    src/SetupViewFilm.cpp
    src/SetupViewCalib.cpp
    src/SplashScreen.cpp
    src/SystemSettings.cpp
    src/SystemSettings.h
    src/SplashScreen.h
    src/Theme.cpp
    src/Theme.h
    src/ToolLibrary.cpp
    src/ToolLibrary.h
)
gw_set_target_defaults(gw_app_ui)
target_include_directories(gw_app_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(gw_app_ui PUBLIC gw_core gw_acq gw_comm gw_store gw_tools Qt6::Widgets)
# 20261127 ZJH 品牌图标：各尺寸 PNG 编进程序（:/brand/guanwei_<尺寸>.png），窗口图标、关于框用。
# 运行时只带了读 png 的插件，所以这里不用 ico、svg；换图标见 res/brand/说明.md
set(GW_BRAND_PNGS)
foreach(nSize IN ITEMS 16 20 24 32 40 48 64 128 256)
    list(APPEND GW_BRAND_PNGS "res/brand/guanwei_${nSize}.png")
endforeach()
qt_add_resources(gw_app_ui "gw_brand" PREFIX "/brand" BASE "res/brand" FILES ${GW_BRAND_PNGS})

add_executable(guanwei WIN32 src/main.cpp)
gw_set_target_defaults(guanwei)
target_link_libraries(guanwei PRIVATE gw_app_ui)
# 20261127 ZJH exe 自己的图标和版本信息（资源管理器、桌面快捷方式、文件属性里看到的）
if(WIN32)
    target_sources(guanwei PRIVATE res/guanwei.rc)
    target_include_directories(guanwei PRIVATE res)  # 20261127 ZJH 资源编译器按这个目录找 brand/guanwei.ico
    target_compile_definitions(guanwei PRIVATE
        GW_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        GW_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        GW_VERSION_PATCH=${PROJECT_VERSION_PATCH})
    # 20261127 ZJH 换了图标要重新编资源
    set_source_files_properties(res/guanwei.rc PROPERTIES OBJECT_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/res/brand/guanwei.ico")
endif()
gw_deploy_qt(guanwei)  # 20261119 ZJH bin 下双击就能开
# 20261124 ZJH 操作卡拷到程序旁边（〔帮助〕从 <程序目录>/操作卡 读；安装包也从这里带）
add_custom_command(TARGET gw_app_ui POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PROJECT_SOURCE_DIR}/docs/操作卡"
            "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/操作卡"
    COMMENT "Copying operation cards"
    VERBATIM)
