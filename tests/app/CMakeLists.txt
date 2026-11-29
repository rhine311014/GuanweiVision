# 20261119 ZJH 界面验收（Qt Test 驱动界面）：docs/04 A 表主线 1
gw_add_test(NAME tst_ui_mainline SOURCES tst_ui_mainline.cpp LIBS gw_app_ui)
set_tests_properties(tst_ui_mainline PROPERTIES TIMEOUT 900)
gw_add_test(NAME tst_ui_alarms SOURCES tst_ui_alarms.cpp LIBS gw_app_ui)
gw_add_test(NAME tst_ui_setup SOURCES tst_ui_setup.cpp LIBS gw_app_ui)
# 20261123 ZJH 软件接 PLC：用例里的 TCP 假 PLC（tests/comm/PlcTestServer）扮演机台
gw_add_test(NAME tst_ui_plc SOURCES tst_ui_plc.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_plc PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
# 20261123 ZJH P2 界面：PLC 指令清单页、存图存储、图像源、生产画面记录页签
gw_add_test(NAME tst_ui_p2 SOURCES tst_ui_p2.cpp LIBS gw_app_ui)
# 20261128 ZJH 生产画面记录页签：记录多、生产一直在出记录时不卡，点的那一条不跟着刷新跑掉
gw_add_test(NAME tst_ui_records SOURCES tst_ui_records.cpp LIBS gw_app_ui)
# 20261128 ZJH 生产画面：统计切表格 / 折线图 / 柱状图、收起，右栏收起后顶栏显示全线判定，收没收起记在 ui.json，图块按图的比例排
gw_add_test(NAME tst_ui_prodpanels SOURCES tst_ui_prodpanels.cpp LIBS gw_app_ui)
# 20261124 ZJH P3 一图多件界面：拍照位设置、钉图选件、PLC 多件结果区（TCP 假 PLC 扮演机台）、生产画面
gw_add_test(NAME tst_ui_p3 SOURCES tst_ui_p3.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_p3 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
# 20261126 ZJH P5 蓝膜（docs/09）：九点标定、拍角定阵列、取料、断电续取、阵列图（TCP 假 PLC 扮演机台，相机用蓝膜模拟）
gw_add_test(NAME tst_ui_p5 SOURCES tst_ui_p5.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_p5 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
set_tests_properties(tst_ui_p5 PROPERTIES TIMEOUT 900)
# 20261126 ZJH 对位（docs/17）：对位标定、示教、对位算补偿（TCP 假 PLC 扮演机台和平台，相机用对位模拟）
gw_add_test(NAME tst_ui_align SOURCES tst_ui_align.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_align PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
set_tests_properties(tst_ui_align PROPERTIES TIMEOUT 900)
# 20261127 ZJH 相机设了图像方向（docs/18）：同一套对位用例在摆过的图上各走一遍（标定、示教、对位、重开都要对得上）
get_test_property(tst_ui_align ENVIRONMENT_MODIFICATION listAlignEnvMods)
foreach(strOrient leftright updown rot180)
    add_test(NAME tst_ui_align_${strOrient}
             COMMAND tst_ui_align -o "${CMAKE_CURRENT_BINARY_DIR}/tst_ui_align_${strOrient}-$<CONFIG>.txt,txt" -o "-,txt")
    set_tests_properties(tst_ui_align_${strOrient} PROPERTIES
        ENVIRONMENT_MODIFICATION "${listAlignEnvMods};GW_TEST_ORIENT=set:${strOrient}"
        TIMEOUT 900)
endforeach()
# 20261127 ZJH 对位的第二种机构（docs/17 第 11 节）：相机移动、产品不动，九点标定、分位置示教、分位置拍
gw_add_test(NAME tst_ui_align_moving SOURCES tst_ui_align_moving.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_align_moving PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
set_tests_properties(tst_ui_align_moving PROPERTIES TIMEOUT 900)
# 20261127 ZJH 对位：两台相机各看一个 Mark（按相机分段），调机状态逐台做对位标定（评审发现第二台标不了）
gw_add_test(NAME tst_ui_align_two SOURCES tst_ui_align_two.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_align_two PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
set_tests_properties(tst_ui_align_two PROPERTIES TIMEOUT 900)
# 20261126 ZJH 标定页的标定板手动标定（棋盘格、圆点）：相机读一张画出来的标定板，页面上点〔抓一帧〕〔标定〕
gw_add_test(NAME tst_ui_calib SOURCES tst_ui_calib.cpp LIBS gw_app_ui)
# 20261126 ZJH HALCON 标定板那一条要直接用 HALCON 的 sim_caltab 造图
if(GW_HAVE_HALCON)
    target_link_libraries(tst_ui_calib PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_ui_calib PRIVATE GW_HAVE_HALCON)
endif()
# 20261124 ZJH P4 连拍与线扫界面：拍照位设置、抓一串选张、线扫拼图、模拟生产连拍、记录
gw_add_test(NAME tst_ui_p4 SOURCES tst_ui_p4.cpp LIBS gw_app_ui)
# 20261124 ZJH P6a 权限界面
gw_add_test(NAME tst_ui_p6a SOURCES tst_ui_p6a.cpp LIBS gw_app_ui)
# 20261125 ZJH 没有方案时的欢迎页：列出 projects 下的方案、点了打开、打不开说原因
gw_add_test(NAME tst_ui_welcome SOURCES tst_ui_welcome.cpp LIBS gw_app_ui)
# 20261125 ZJH 一个拍照位多台相机按相机分段的界面（docs/11 Q23）
gw_add_test(NAME tst_ui_segments SOURCES tst_ui_segments.cpp LIBS gw_app_ui)
# 20261125 ZJH 开着方案时换方案、新建方案（顶栏方案下拉）
gw_add_test(NAME tst_ui_project_switch SOURCES tst_ui_project_switch.cpp LIBS gw_app_ui)
# 20261129 ZJH 和上位机接口同时开着一个方案：调机时挡住上位机改参数，生产时上位机改了自动重新加载，加载失败停线
gw_add_test(NAME tst_ui_host_sync SOURCES tst_ui_host_sync.cpp LIBS gw_app_ui)
# 20261126 ZJH P6b 检测工具的调机画面（docs/12）：区域、掩模、参数（设 GW_UI_SHOTS 时截图）
gw_add_test(NAME tst_ui_inspect SOURCES tst_ui_inspect.cpp LIBS gw_app_ui)
# 20261126 ZJH 调机画面的工具库：按分类的一整栏、图标、栏底说明、收起（设 GW_UI_SHOTS 时截图）
gw_add_test(NAME tst_ui_toolbox SOURCES tst_ui_toolbox.cpp LIBS gw_app_ui)
# 20261126 ZJH 对照原型补的界面：新建方案的工位表、钉图条、步骤条悬停说明、参数归方案还是品种、生产画面没启动时的提示
gw_add_test(NAME tst_ui_proto SOURCES tst_ui_proto.cpp LIBS gw_app_ui)
# 20261126 ZJH 深度学习预热（待确认 320）：开始生产、PLC 换品种先预热
gw_add_test(NAME tst_ui_warmup SOURCES tst_ui_warmup.cpp ../comm/PlcTestServer.cpp ../comm/PlcTestServer.h LIBS gw_app_ui Qt6::Network)
target_include_directories(tst_ui_warmup PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../comm")
# 20261124 ZJH 操作卡：照卡上的步骤在界面上点一遍（设 GW_CARDS_DIR 时截图）
gw_add_test(NAME tst_ui_cards SOURCES tst_ui_cards.cpp LIBS gw_app_ui)
# 20261123 ZJH 和 AlignSim 联调：设了 GW_ALIGNSIM_DIR 才跑，没设跳过
gw_add_test(NAME tst_alignsim SOURCES tst_alignsim.cpp LIBS gw_app_ui)
set_tests_properties(tst_alignsim PROPERTIES TIMEOUT 1800)
# 20261126 ZJH 蓝膜和 AlignSim 联调（docs/09 第 9 节）：设了 GW_ALIGNSIM_DIR 才跑，没设跳过
gw_add_test(NAME tst_alignsim_film SOURCES tst_alignsim_film.cpp LIBS gw_app_ui)
set_tests_properties(tst_alignsim_film PROPERTIES TIMEOUT 900)
# 20261123 ZJH 真相机连跑 1 小时：设了 GW_HIK_SERIAL 和 GW_ALIGNSIM_DIR 才跑，没设跳过
gw_add_test(NAME tst_hik_longrun SOURCES tst_hik_longrun.cpp LIBS gw_app_ui)
set_tests_properties(tst_hik_longrun PROPERTIES TIMEOUT 5400)
# 20261123 ZJH 真相机拔网线：设了 GW_HIK_SERIAL 才跑，要人拔插
gw_add_test(NAME tst_hik_unplug SOURCES tst_hik_unplug.cpp LIBS gw_app_ui)
set_tests_properties(tst_hik_unplug PROPERTIES TIMEOUT 900)
# 20261124 ZJH 真相机一图多件：设了 GW_HIK_SERIAL 才跑（相机对着显示器上 AlignSim 的大视野拾取画面）
gw_add_test(NAME tst_hik_multi SOURCES tst_hik_multi.cpp LIBS gw_app_ui)
set_tests_properties(tst_hik_multi PROPERTIES TIMEOUT 600)
# 20261127 ZJH 品牌图标和启动画面；最后一条看 guanwei.exe 自己带没带图标和版本信息（要先编出 guanwei）
gw_add_test(NAME tst_ui_brand SOURCES tst_ui_brand.cpp LIBS gw_app_ui)
add_dependencies(tst_ui_brand guanwei)
if(WIN32)
    target_link_libraries(tst_ui_brand PRIVATE version shell32)
endif()
# 20261127 ZJH 真相机上的图像方向（docs/18）：设了 GW_HIK_SERIAL 才跑；相机要对着不动、不对称的画面
gw_add_test(NAME tst_hik_orient SOURCES tst_hik_orient.cpp LIBS gw_app_ui)
set_tests_properties(tst_hik_orient PROPERTIES TIMEOUT 600)
# 20261127 ZJH 窗口放得进屏幕：主窗口最少要多大不超过小屏幕（超了全屏时顶栏被挤到屏幕外面）
gw_add_test(NAME tst_ui_fit SOURCES tst_ui_fit.cpp LIBS gw_app_ui)
