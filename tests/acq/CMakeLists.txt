# 20261119 ZJH gw_acq 用例
gw_add_test(NAME tst_synth SOURCES tst_synth.cpp LIBS gw_acq)
gw_add_test(NAME tst_sim_camera SOURCES tst_sim_camera.cpp LIBS gw_acq)
gw_add_test(NAME tst_camera_source SOURCES tst_camera_source.cpp LIBS gw_acq)
# 20261123 ZJH 海康真相机：没装运行库或没接相机时跳过
gw_add_test(NAME tst_hik_camera SOURCES tst_hik_camera.cpp LIBS gw_acq)
