# 20261119 ZJH gw_core 单元测试
gw_add_test(NAME tst_skeleton SOURCES tst_skeleton.cpp
    LIBS gw_core gw_license gw_store gw_comm gw_devices gw_widgets)
gw_add_test(NAME tst_status SOURCES tst_status.cpp LIBS gw_core)
gw_add_test(NAME tst_log SOURCES tst_log.cpp LIBS gw_core gw_devices)
gw_add_test(NAME tst_value SOURCES tst_value.cpp LIBS gw_core)
gw_add_test(NAME tst_image SOURCES tst_image.cpp LIBS gw_core)
gw_add_test(NAME tst_graphics SOURCES tst_graphics.cpp LIBS gw_core)
