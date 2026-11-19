# 20261119 ZJH 界面验收（Qt Test 驱动界面）：docs/04 A 表主线 1
gw_add_test(NAME tst_ui_mainline SOURCES tst_ui_mainline.cpp LIBS gw_app_ui)
set_tests_properties(tst_ui_mainline PROPERTIES TIMEOUT 900)
gw_add_test(NAME tst_ui_alarms SOURCES tst_ui_alarms.cpp LIBS gw_app_ui)
gw_add_test(NAME tst_ui_setup SOURCES tst_ui_setup.cpp LIBS gw_app_ui)
