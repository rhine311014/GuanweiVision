# 20261119 ZJH gw_tools 用例；HALCON 工具的用例要直接用工具类（头文件在 tools/src 里）
gw_add_test(NAME tst_halcon_tools SOURCES tst_halcon_tools.cpp LIBS gw_tools gw_acq)
# 20261119 ZJH 有 HALCON 时用例也要能包含 HALCON 头文件（工具类的头文件里只有前向声明，这里保险起见加上）
if(GW_HAVE_HALCON)
    target_link_libraries(tst_halcon_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_halcon_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
endif()
set_tests_properties(tst_halcon_tools PROPERTIES TIMEOUT 900)
# 20261126 ZJH 几何运算（docs/12 G4）：只用前面工具的几何结果，不要 HALCON
gw_add_test(NAME tst_geometry_tool SOURCES tst_geometry_tool.cpp LIBS gw_tools)
target_compile_definitions(tst_geometry_tool PRIVATE _USE_MATH_DEFINES)
# 20261126 ZJH 变量计算：只用前面工具的输出项，不要 HALCON
gw_add_test(NAME tst_calc_tool SOURCES tst_calc_tool.cpp LIBS gw_tools)
# 20261126 ZJH 找角点、找矩形、多边间距：自己画的已知尺寸的图
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_find_tools SOURCES tst_find_tools.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_find_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_find_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_find_tools PROPERTIES TIMEOUT 600)
endif()
# 20261126 ZJH 图像预处理（后面的工具用处理后的图）、颜色工具：自己画的已知灰度、颜色的图
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_image_tools SOURCES tst_image_tools.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_image_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_image_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_image_tools PROPERTIES TIMEOUT 600)
endif()
# 20261126 ZJH 多点拟合：只用前面工具的几何结果，不要 HALCON
gw_add_test(NAME tst_fit_tool SOURCES tst_fit_tool.cpp LIBS gw_tools)
target_compile_definitions(tst_fit_tool PRIVATE _USE_MATH_DEFINES)
# 20261126 ZJH 第二批补的工具：边缘缺陷、划痕、模板比对、字符核对、清晰度、圆环展开
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_batch2_tools SOURCES tst_batch2_tools.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_batch2_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_batch2_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_batch2_tools PROPERTIES TIMEOUT 600)
endif()
# 20261127 ZJH 第三批补的工具：极值点、找椭圆、图像预处理取颜色通道
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_batch3_tools SOURCES tst_batch3_tools.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_batch3_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_batch3_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_batch3_tools PROPERTIES TIMEOUT 600)
endif()
# 20261127 ZJH AI 找线（docs/19）：要 HALCON 的深度学习授权和自带的边缘模型，没有就跳过
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_ai_line SOURCES tst_ai_line.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_ai_line PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_ai_line PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_ai_line PROPERTIES TIMEOUT 600)
endif()
# 20261127 ZJH AI 匹配（docs/19）：要 HALCON 的深度学习授权和自带的 resnet50，没有就跳过
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_ai_match SOURCES tst_ai_match.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_ai_match PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_ai_match PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_ai_match PROPERTIES TIMEOUT 900)
endif()
# 20261127 ZJH 相机的图像方向（docs/18）：镜像、转 180° 和 HALCON 的 mirror_image、rotate_image 逐像素对，坐标也对
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_orient_halcon SOURCES tst_orient_halcon.cpp LIBS gw_tools)
    target_link_libraries(tst_orient_halcon PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_orient_halcon PRIVATE GW_HAVE_HALCON)
endif()
# 20261126 ZJH P6b 检测工具（docs/12）：区域、斑点、浓淡、几何运算……
gw_add_test(NAME tst_inspect_tools SOURCES tst_inspect_tools.cpp LIBS gw_tools gw_acq)
if(GW_HAVE_HALCON)
    target_link_libraries(tst_inspect_tools PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_inspect_tools PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
endif()
set_tests_properties(tst_inspect_tools PROPERTIES TIMEOUT 600)
# 20261126 ZJH 读码（docs/12 第 6 节）：合成码图（CodeSynth 只给用例用）
gw_add_test(NAME tst_code_tool SOURCES tst_code_tool.cpp CodeSynth.cpp CodeSynth.h LIBS gw_tools gw_acq)
if(GW_HAVE_HALCON)
    target_link_libraries(tst_code_tool PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_code_tool PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
endif()
set_tests_properties(tst_code_tool PROPERTIES TIMEOUT 600)
# 20261126 ZJH 字符识别（docs/12 第 9 节）：合成印字要字体，用例自己起 QGuiApplication
gw_add_test(NAME tst_ocr_tool SOURCES tst_ocr_tool.cpp LIBS gw_tools gw_acq)
if(GW_HAVE_HALCON)
    target_link_libraries(tst_ocr_tool PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_ocr_tool PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
endif()
set_tests_properties(tst_ocr_tool PROPERTIES TIMEOUT 900)
# 20261126 ZJH 深度学习（docs/12 G9）：用标注软件导出的模型包（GW_DL_PACKAGES，没有就跳过）
gw_add_test(NAME tst_dl_tool SOURCES tst_dl_tool.cpp LIBS gw_tools)
if(GW_HAVE_HALCON)
    target_link_libraries(tst_dl_tool PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_dl_tool PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
endif()
set_tests_properties(tst_dl_tool PROPERTIES TIMEOUT 900)
# 20261129 ZJH 异常检测（docs/21）：后处理逐条（纯计算，不要 HALCON）；工具（用例里现训一个普通异常检测模型）
gw_add_test(NAME tst_anomaly_post SOURCES tst_anomaly_post.cpp LIBS gw_tools)
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_anomaly_tool SOURCES tst_anomaly_tool.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_anomaly_tool PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_anomaly_tool PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_anomaly_tool PROPERTIES TIMEOUT 900)
endif()
# 20261126 ZJH ONNX 包在没有 CUDA 的机器上退 CPU（进程里把 PATH 上的 CUDA 去掉；单独一个进程，不影响别的用例）
gw_add_test(NAME tst_dl_nogpu SOURCES tst_dl_nogpu.cpp LIBS gw_tools)
if(GW_HAVE_HALCON)
    target_link_libraries(tst_dl_nogpu PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_dl_nogpu PRIVATE GW_HAVE_HALCON)
endif()
# 20261119 ZJH 轮廓匹配真图精度基准：环境变量 GW_REAL_BENCH 指向配置才跑，否则跳过（现场图片不进仓库）
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_shape_real SOURCES tst_shape_real.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_shape_real PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_shape_real PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_shape_real PROPERTIES TIMEOUT 3600)
endif()
# 20261125 ZJH 两条边距离现场图验证（docs/11 A 段）：环境变量 GW_GAP_BENCH 指向配置才跑，否则跳过
if(GW_HAVE_HALCON)
    gw_add_test(NAME tst_gap_real SOURCES tst_gap_real.cpp LIBS gw_tools gw_acq)
    target_link_libraries(tst_gap_real PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_gap_real PRIVATE GW_HAVE_HALCON _USE_MATH_DEFINES)
    set_tests_properties(tst_gap_real PROPERTIES TIMEOUT 3600)
endif()
# 20261126 ZJH 标定板手动标定（棋盘格、圆点）：画一张已知比例的板，找点、排格子、拟合，和真值比
gw_add_test(NAME tst_board_calib SOURCES tst_board_calib.cpp LIBS gw_tools Qt6::Gui)
# 20261126 ZJH HALCON 标定板那一条要直接用 HALCON 的 sim_caltab 造图
if(GW_HAVE_HALCON)
    target_link_libraries(tst_board_calib PRIVATE HALCON::HALCONCpp)
    target_compile_definitions(tst_board_calib PRIVATE GW_HAVE_HALCON)
endif()
# 20261127 ZJH 延迟加载失败的守卫（待确认 260 ④）：HALCON 是别的版本、缺函数时报的系统异常接得住，别的系统异常不接
gw_add_test(NAME tst_delayload_guard SOURCES tst_delayload_guard.cpp LIBS gw_tools)
# 20261126 ZJH 对位的算法（docs/17 第 2 节）：已知相机和平台造数，标定拟合、对位求解和真值比
gw_add_test(NAME tst_align SOURCES tst_align.cpp LIBS gw_tools)
# 20261127 ZJH 发布文件夹里带了 HALCON 字库和模型时把 HALCONROOT 指过去：什么时候该设、什么时候不动（不要 HALCON 就能测）
gw_add_test(NAME tst_halcon_root SOURCES tst_halcon_root.cpp LIBS gw_tools)
# 20261127 ZJH 轮廓匹配训练、运行期间把本进程优先级提到“高”（机器忙时量的用时才稳，待确认 M9）：提、改回、嵌套、多线程
# （不要 HALCON 就能测）
gw_add_test(NAME tst_timing_priority SOURCES tst_timing_priority.cpp LIBS gw_tools)
