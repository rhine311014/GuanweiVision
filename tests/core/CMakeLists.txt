# 20261119 ZJH gw_core 用例
gw_add_test(NAME tst_log SOURCES tst_log.cpp LIBS gw_core)
# 20261125 ZJH CPK 统计（docs/11 Q18）
gw_add_test(NAME tst_cpk SOURCES tst_cpk.cpp LIBS gw_core)
# 20261127 ZJH 限时等一件事（gw/core/Bounded.h）：按时做完拿结果、到时没做完不再等
gw_add_test(NAME tst_bounded SOURCES tst_bounded.cpp LIBS gw_core)
gw_add_test(NAME tst_image SOURCES tst_image.cpp LIBS gw_core)
# 20261127 ZJH 相机的图像方向（docs/18）：镜像、转 180° 逐像素对，标定跟着换，方案文件读写
gw_add_test(NAME tst_image_orient SOURCES tst_image_orient.cpp LIBS gw_core)
gw_add_test(NAME tst_ordered_json SOURCES tst_ordered_json.cpp LIBS gw_core)
gw_add_test(NAME tst_model SOURCES tst_model.cpp LIBS gw_core)
gw_add_test(NAME tst_project_store SOURCES tst_project_store.cpp LIBS gw_core)
gw_add_test(NAME tst_session SOURCES tst_session.cpp LIBS gw_core)
gw_add_test(NAME tst_follow SOURCES tst_follow.cpp LIBS gw_core)
# 20261126 ZJH 检测区域（docs/12 G1）
gw_add_test(NAME tst_region SOURCES tst_region.cpp LIBS gw_core)
target_compile_definitions(tst_region PRIVATE _USE_MATH_DEFINES)
# 20261126 ZJH 蓝膜内核（docs/09 第 11 节）：标定换算、找角、三点定阵列、取料、断电续取、结果文件
gw_add_test(NAME tst_bluefilm SOURCES tst_bluefilm.cpp LIBS gw_core)
# 20261126 ZJH 对位的数据（docs/17 第 3、4 节）：方案 / 品种读写、握手区的当前角度、指令码
gw_add_test(NAME tst_align_model SOURCES tst_align_model.cpp LIBS gw_core)
# 20261128 ZJH UVW 平台解算（docs/20 第 2 节）：往返、奇异排法、补偿换轴值、方案读写
gw_add_test(NAME tst_uvw SOURCES tst_uvw.cpp LIBS gw_core)
# 20261128 ZJH 机器人取料（docs/20 第 3 节）：手眼标定、抓取位、整拍拒绝、文件读写
gw_add_test(NAME tst_robot SOURCES tst_robot.cpp LIBS gw_core)
gw_add_test(NAME tst_executor SOURCES tst_executor.cpp TestTools.h LIBS gw_core gw_tools)
gw_add_test(NAME tst_runner SOURCES tst_runner.cpp TestTools.h LIBS gw_core gw_tools)

# 20261119 ZJH 崩溃记录：辅助程序故意崩溃，用例检查写出了 dump
add_executable(gw_crash_helper crash_helper.cpp)
gw_set_target_defaults(gw_crash_helper)
target_link_libraries(gw_crash_helper PRIVATE gw_core)
gw_add_test(NAME tst_crash SOURCES tst_crash.cpp LIBS gw_core)
add_dependencies(tst_crash gw_crash_helper)
