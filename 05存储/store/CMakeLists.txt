# 20261123 ZJH gw_store：存图、记录库（docs/05 第 7、8 节）
# 不依赖界面；写图经 gw_acq（Qt Gui 的 QImage），记录库用 Qt Sql 的 qsqlite 驱动
add_library(gw_store STATIC
    src/HeatmapPaint.cpp
    include/gw/store/HeatmapPaint.h
    src/ImageSaver.cpp
    src/RecordDb.cpp
    src/UserStore.cpp
)
gw_set_target_defaults(gw_store)
target_include_directories(gw_store PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(gw_store PUBLIC gw_core gw_acq Qt6::Sql)
