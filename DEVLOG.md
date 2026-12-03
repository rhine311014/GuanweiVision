# 开发记录

## [2026-12-03]

### 20:20 - 标定页两处、对位仿真重做
- **修改文件**: `10应用/app/src/AppController.h`、`AppControllerCalib.cpp`、`SetupViewCalib.cpp`，`tests/app/tst_ui_align.cpp`、`tst_ui_fit.cpp`，`docs/17-对位.md`（第 10 节重写）、`docs/待确认.md`（W15、W16）、`docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 待确认 W15 两处：标定页右栏的下拉框不再按最长选项要宽度、右栏窄窗口时能让窄（原来开过一次系统设置后右边被切）；训练标定 Mark 后定位点自动放到模板轮廓外接框的正中，人单独拖过的不动。用户指出对位仿真第一遍没抓目标：重配成拍照位 1 抓目标、拍照位 2 抓对象、目标每次现拍，真相机拍屏 20 轮全部到位，对象离目标真值最大差 0.0118 mm、0.0087°。之前写的“第一次标定没过是因为定位点远”没有根据，文档里改掉了
- **关联功能**: 对位、标定

### 19:15 - 真相机拍屏对位仿真
- **修改文件**: `docs/17-对位.md`（加第 10 节）、`docs/待确认.md`（W15）、`docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户接好相机后，在真软件里和 AlignSim 做对位仿真：海康 MV-CU120-10GM 拍副屏上的相机视图，对位标定 13 点、示教、随机来料偏差对位 10 轮和 50 轮，全部到位（2 ~ 3 次拍到位），到位后真值最大差 0.0165 mm、0.0185°。代码没动；发现两处记在 W15（训练标定 Mark 的定位点缺省离 Mark 远会放大旋转残差、标定页右栏超出屏幕）
- **关联功能**: 对位

### 16:15 - 合入 PLC 第二批协议
- **修改文件**: `04通信/comm/include/gw/comm/PlcCodec.h`、`04通信/comm/src/PlcCodec.cpp`、`PlcLink.cpp`，`01视觉内核/core/include/gw/core/PlcSettings.h`、`01视觉内核/core/src/PlcSettings.cpp`，`10应用/app/src/SystemSettings.h`、`SystemSettings.cpp`、`SetupView.cpp`，`tests/comm/PlcTestServer.h`、`PlcTestServer.cpp`、`tst_plc_codec.cpp`、`tst_plc_agent.cpp`，`tests/app/tst_ui_p2.cpp`、`tst_alignsim.cpp`，`tests/core/tst_model.cpp`，`docs/P2b-PLC第二批协议.md`（新增）、`docs/待确认.md`（B1 ~ B9）、`docs/进度.md`、`docs/现场试点清单.md`、`docs/00-开发计划.md`、`docs/05-P2-通讯与相机.md`
- **修改类型**: 新增
- **修改内容**: 把云端 2026-11-26 写的、从没编译过的 `origin/claude/project-thread-2op6nr`（5fec387：三菱 MC 3E ASCII、Modbus TCP）合进来。冲突六处：地址范围检查两边各做了一份，统一成主线那一套；站号那一格搬到系统设置的通信页；待确认撞号改成 B1 ~ B7；三份文档两边都留。本地编译、新老用例都过；和用户的 AlignSim 联调四种协议各 200 次全对。独立评审 1 条必须改（ASCII 收到 C050 报的原因写反）和 10 条建议改都改了
- **关联功能**: PLC 通讯

### 15:25 - 操作卡 11 重写、对位不标判定
- **修改文件**: `docs/操作卡/11-对位.md`、`docs/操作卡/README.md`、`docs/操作卡/img/c11_*.png`（8 张，新增），`10应用/app/src/ProductionView.cpp`、`SetupView.cpp`、`SetupViewAlign.cpp`、`SystemSettings.cpp`，`tests/app/tst_ui_align.cpp`、`tst_ui_align_two.cpp`、`tst_ui_align_moving.cpp`、`tst_ui_calib.cpp`，`docs/17-对位.md`、`docs/待确认.md`（W14）、`docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 操作卡 11 还是对位挂在拍照位下面时写的，按“对位按工位配”整份重写（对号入座的三种配法、对位标定、示教、两个拍照位二对二、相机映射、相机移动、UVW、常见问题），8 张图由对位几组界面用例截。截图时发现对位的拍在界面上被没用的「判定」标红：生产画面检查项改列各对位点找到没有，按相机分块的标题写找到 / 没找到，调机工具列表里判定那一行灰字“对位不判好坏”；点一览的写法对齐；系统设置里“相机随轴走”统一叫“相机移动”。用例截图前收起提示条、映射栏先滚到看得见。独立评审 3 条必须改（生产中做标定的拍只取图却被列成一排“没找到”、操作卡对号入座表漏节、走位完成漏参数 1）和建议改的都改了
- **关联功能**: 对位、操作卡

## [2026-12-02]

### 16:45 - 相机映射支持全部标定片
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`，`01视觉内核/core/src/ModelJson.cpp`，`06检测工具/tools/include/gw/tools/BoardFinder.h`，`06检测工具/tools/src/BoardFinder.cpp`，`10应用/app/src/AppController.h`、`AppControllerCalib.cpp`、`SetupViewAlign.cpp`，`tests/core/tst_align_model.cpp`，`tests/tools/tst_board_calib.cpp`，`tests/app/tst_ui_calib.cpp`，`docs/17-对位.md`、`docs/待确认.md`（W12、W13）、`docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户 2026-12-02：“只认 HALCON 六角圆点板，这个要扩展全部支持”，棋盘格、圆点片选“两台都拍到整块片，自动配”。相机里多存做映射用哪种片（棋盘格 / 圆点片 / HALCON 的板）、两台相机的图怎么对应；`solveCameraMap` 六角板照旧，方阵板照对应关系挑带不带镜像的配法，棋盘格、圆点片整块片排成格子按行列配（查整块在视野里、列行数相同、片摆正）；标定页映射栏加两个下拉、黄圈“核对点”、改了没重做的提醒。独立评审 3 条必须改（正方片斜放行列对调、方阵板只剩一种配法时不看对应关系、下拉退到第 0 项后清空片）、5 条建议改都改了（W13）。Release 全量 91 组全过（不含现场图基准）；映射栏用真字体截图看过
- **关联功能**: 对位、标定

### 14:50 - 相机映射、W6 定下
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`、`Align.h`、`BoardCalib.h`、`ImageOrient.h`，`01视觉内核/core/src/Align.cpp`、`BoardCalib.cpp`、`ModelJson.cpp`、`ImageOrient.cpp`，`06检测工具/tools/include/gw/tools/BoardFinder.h`、`AlignSolver.h`，`06检测工具/tools/src/BoardFinder.cpp`、`AlignSolver.cpp`，`10应用/app/src/AppController.h`、`AppControllerCalib.cpp`、`AppControllerAlign.cpp`、`AppControllerLens.cpp`、`SetupViewAlign.cpp`、`SetupViewCalib.cpp`，`tests/core/tst_align_model.cpp`，`tests/tools/tst_board_calib.cpp`、`tst_align.cpp`，`tests/app/tst_ui_calib.cpp`、`tst_ui_align_two.cpp`，`docs/17-对位.md`、`docs/待确认.md`（W6、W7、W10、W11）、`docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 用户 2026-12-02：W6“不做完当前件数不用做下一件”（分次拍不加件号，文档记下）；W7“抓目标的相机拍的机构可能动不了，需要从拍对象的相机映射过去”，问清是一上一下对拍、一块标定片两台都拍。相机里多存一份映射（这台相机的像素 → 来源相机的像素），两台各拍同一块 HALCON 六角圆点板、按点的编号配对拟合仿射，背面看的那张自动按镜像找；对位时和来源相机的对位标定合成一份用；标定页加映射一栏；改图像方向、开关去畸变时相关映射作废。独立评审 2 条必须改、6 条建议改都改了（W11）。Release 全量见进度
- **关联功能**: 对位、标定

### 13:12 - 对位改成按工位配
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`、`Align.h`、`ModelJson.h`、`PlcMap.h`，`01视觉内核/core/src/Align.cpp`、`Model.cpp`、`ModelJson.cpp`、`ModelEdit.cpp`、`ImageOrient.cpp`、`ProjectStore.cpp`、`PlcMap.cpp`、`PlcSettings.cpp`，`06检测工具/tools/include/gw/tools/AlignSolver.h`、`src/AlignSolver.cpp`，`10应用/app/src/AppController.h`、`AppController.cpp`、`AppControllerAlign.cpp`、`AppControllerFilm.cpp`、`SetupView.h`、`SetupView.cpp`、`SetupViewAlign.cpp`、`SystemSettings.h`、`SystemSettings.cpp`、`ProductionView.cpp`，`tests/core/tst_align_model.cpp`、`tst_uvw.cpp`、`tst_bluefilm.cpp`，`tests/tools/tst_align.cpp`，`tests/comm/tst_plc_agent.cpp`，`tests/app/tst_ui_align.cpp`、`tst_ui_align_two.cpp`、`tst_ui_align_moving.cpp`、`tst_ui_p2.cpp`、`tst_ui_p6a.cpp`、`tst_ui_setup.cpp`，`docs/17-对位.md`（重写）、`docs/20-UVW与机器人取料.md`、`docs/待确认.md`（W1 ~ W9）、`docs/进度.md`
- **修改类型**: 重构
- **修改内容**: 用户 2026-12-02：“对位怎么放在拍照位下面？应该是按照工位分”，要 2V2 ~ 5V5、目标现拍和示教都要、一条指令全拍和分次拍都要、4 点对角线交点对中心、不要 1V1。对位方式、算法、目标、机构、平台挪到工位（`Station::align`），拍照位只留“对位抓点”和抓对象 / 抓目标；品种里按工位存，老方案打开时自动搬；算法统一成 `align::solveStation`（对象点 → 目标点刚体变换，最小二乘或对角线交点）；「对位」42 按拍照号分次拍（没拍全回 102，发第 k 个留着前 k − 1 个），新加「对位（全拍）」43；相机移动的机构改成一个位置一个拍照位；系统设置平台类型页加按工位的表，调机里对位栏上半截是工位的设置。独立评审 3 条必须改、6 条建议改都改了（待确认 W9）。Release 全量 91 组全过（不含现场图基准）；系统设置、调机对位栏用真字体截图看过
- **关联功能**: 对位、PLC 指令、系统设置

## [2026-12-01]

### 16:25 - 合入 11-29 评审修正分支
- **修改文件**: 合入 `origin/fix/review-20261129`（635cbb7，13 个提交，48 个文件）；`docs/进度.md`、`docs/待确认.md` 解冲突；`tests/app/tst_ui_calib.cpp`
- **修改类型**: 合并
- **修改内容**: 方案目录进程间独占、观微和上位机接口同开一个方案、开机进生产画面、PLC 地址超范围明确失败、IP 只认 IPv4、海康 Bayer / 丢包残帧 / 晚到帧、连拍掉线收尾、方案编号整数校验等（待确认 R1 ~ R6）。两份文档的冲突是两边各加了几行，都留下，评审的按时间排在找圆前面。tst_ui_calib 重开方案后停在生产画面（开机进生产画面之前写的用例），补切到调机。Release 全量 91 组全过（不含现场图基准）
- **关联功能**: 方案存储、上位机接口、PLC、相机

### 14:40 - 合入找圆卡尺扇形分支
- **修改文件**: 合入 `claude/circle-consensus`（69c701c，5 个提交），涉及 `06检测工具/tools/src/MeasureTools.cpp`、`01视觉内核/core/src/Tool.cpp`、`10应用/app/src/ImageCanvas.cpp`、`10应用/app/src/SetupView.cpp` 及用例
- **修改类型**: 合并
- **修改内容**: 找圆画成卡尺扇形、“最成圆的”取边和〔自动调〕、圆弧大小在图上拖、圆环随手摆也找对、拿掉“最强”（待确认 Y1 ~ Y14）。分支基于 f57d611，无冲突；Release 编译、全量 89 组用例全过（不含现场图基准 tst_shape_real、tst_gap_real）
- **关联功能**: 找圆

## [2026-11-30]

### 16:50 - 找圆取哪条边拿掉最强
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/Tool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户定：“把‘最强’这个选项拿掉”。找圆「取哪条边」只剩最成圆的（缺省）、第一条、最后一条；上一条加的“最强不像样时自动换成最成圆的”跟着去掉。老方案里存着“最强”的：参数声明加“不再提供的选项值 → 现在按哪个值算”（ParamDecl::mapRetired），ParamSet 取值时换成“最成圆的”，工具照它算、界面下拉也显示它、「成圆容差」那一行照样露着；品种里存的不动，用户再选一次才改写。只动了找圆，卡尺、找线、找椭圆的“最强”还在
- **关联功能**: 找圆、参数声明

### 16:18 - 找圆存着最强、平滑大也抓对
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户试第三轮：“抓错了”，放大看边点有的在圆弧的边上、有的在条纹上（残差 16.7、边点 88）。他那份方案的找圆存的是「取哪条边」= 最强（没走新缺省的最成圆的）、平滑 7、卡尺宽 13、极性由暗变亮。沿半径量过：平滑 1 时圆弧的边是 397（转暗，−100 ~ −150）、400.5（转亮，+110 ~ +145）一对，后面的条纹每 2.2 像素一条边、强度 ±60 ~ ±130，和真边差不多；平滑 3 时条纹没了，只剩 397 / 403 一对；平滑 7 时真边只剩 +20 ~ +40、有的角度不到边强度，而且往外偏 3 ~ 5 像素。① 每把取最强定出来的圆残差比「成圆容差」还大时，自动按“最成圆的”再找一遍，找得到就用它；② “最成圆的”找到以后往细里收：平滑一次次减半（不小于 1）在刚拟合的圆上重量，点没少、残差没变大才认。用户那份参数原样跑：圆心 (534.2, 213.7)、半径 403.2、残差 1.0、100 把卡尺对上 94 把，25 ms
- **关联功能**: 找圆

### 15:25 - 找圆圆环随手摆也找对
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户试用：扇形拖到圆弧上、100 把卡尺、平滑 7，结果还是偏（残差 8.8）；又发别家“最强找圆算法”的图：很长的卡尺铺一大片照样找对，“这种怎么也能找出来别人的不会找错”。对图看：用户的扇形底部没套住圆弧的边（差 20 多像素），取边又是每把取最强。改成不用套准：① 找圆「取哪条边」缺省改成“最成圆的”；② “最成圆的”运行时先直接量（八成以上卡尺对得上就用，1 ms 上下），量不成就在整片圆环里粗找（测量模型，平滑从设的起自动加倍到 8 倍，极性“都行”时两种分开试）、圆环一轮轮收到边上、再把关（对得上的卡尺得连成一段），最后在找到的圆上精量（离圆「成圆容差」以内最强的边）；③ 最少边点自动时最成圆的按卡尺数的五分之一（至少 5）；④ 测量模型前先用卡尺数候选边，太密不进 RANSAC。粗找、收紧和〔自动调〕共用一段（searchCircle）。现场图上缺省参数、8 种随手摆的圆环（最宽内 120 外 520）：7 种落在同一个圆（圆心 534.3, 214.1，半径 403.2，残差 1.0），1 种差 3 ~ 4 px；一拍 33 ~ 74 ms（调好以后 1 ~ 2 ms）。纯麻点、圆弧的边不在环里时明确报没找到
- **关联功能**: 找圆

### 15:10 - 找圆两端能调圆弧大小、四个数只在图上拖
- **修改文件**: `10应用/app/src/ImageCanvas.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户试了卡尺扇形：“没办法拖动两端调整圆弧大小”“是不是可以删除掉不用，按用户自己拖动的大小”。原来两端圆点只能顺着圆改弧的长短，圆弧的大小要分别拖圆心、内圈、外圈三处。① 两端圆点往里、往外拖开（离外圈超过 6 个窗口像素）时过三点定圆：拖着的这一端跟着鼠标，另一端和弧正中那个点不动，圆心、半径、起始角、弧长一起变，卡尺长度不变；顺着圆弧拖还是只改长短；弧翻面、短于 10°、圆太小太大的那一下不动。两端圆点画大一圈（半径 7）、命中范围 12 像素。② 内半径、外半径、起始角、弧长改成只在图上拖（ParamKind::Geometry），右栏不出数字框
- **关联功能**: 找圆、调机画面

### 15:00 - 找圆画成卡尺扇形、加最成圆的和自动调
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `06检测工具/tools/src/MeasureTools.h`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/ImageCanvas.h`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/03-P1-单拍单件.md`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户调机：工位2 找圆在麻点底的半圈圆弧件上定歪（残差 49.9、边点 27），说“找圆不是修改成卡尺吗”，又发别家软件的图：“人家的卡尺找圆是这样的你都没卡尺”。查下来找圆从第一版就是一圈卡尺，但图上只画内外两个圈、卡尺一把不画、不能拖出一段弧；11-26 加的测量模型取边（最成线的）也只加在了找线上。定歪的原因：缺省卡尺 2 像素宽、平滑 1，每把取到的最强边多半是麻点；件只有下半圈，上半圈卡尺全落在麻点上，错点离得远、稳健拟合剔不掉。① 图上画成卡尺扇形：每把卡尺画出框（数量、宽度、长度和运行时一样），弧的起点（青）、终点（红）各一个圆点能拖，写进起始角、弧长；结果里每把卡尺取到的边点画成小十字。② 「取哪条边」加“最成圆的”（HALCON `add_metrology_object_circle_measure` / `apply_metrology_model`，RANSAC 封顶 1000 轮），加「成圆容差」；候选边太密时明确报杂边太多。③ 加〔自动调〕按钮：环上 72 把宽卡尺粗找、圆环一轮轮收紧、看圆弧占哪一段，把圆环、起始角、弧长、极性、卡尺宽度、平滑一起调好。④ 独立评审提的改了：起始角跟着定位工具转、最成圆的至少对上 5 把、自动调收紧后不到 8 把在圆上不写参数、整圈时出图按测量矩形实际位置判、圆环太窄时原因说对。现场那张图上六种随手摆的圆环（含用户截图里那个）自动调后都落在同一个圆上（圆心 534, 214，半径 396 ~ 403，残差 0.5 ~ 1.1），照常运行一次 0.6 ~ 1.7 ms
- **关联功能**: 找圆、调机画面

## [2026-11-28]

### 18:00 - 字符识别核对判 NG、矩形里弯字拉直
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `06检测工具/tools/src/JudgeSendTools.cpp`, `06检测工具/tools/src/OcrTool.cpp`, `06检测工具/tools/src/OcrTool.h`, `06检测工具/tools/src/CodeTool.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/cli/src/RunCommand.cpp`, `tests/tools/tst_ocr_tool.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户试新版：矩形框住弧形字读成 1710380502LS-200815，填了应有内容、核对等于，“内容对不对 0”却没看到 NG。① 输出项可带缺省上下限（ItemValue::optDefaultLo / optDefaultHi）和判不过时补的一句（strNote）；字符识别、读码的“内容对不对”缺省 1 ~ 1，不用到判定里定，判不过写明读到的和应有的；判定里有真超限时原因用超限那条，不被“还没定上下限”盖住；判定表显示缺省上下限。② Deep OCR 转正读时顺便从找词打分图取各字中心，拟合圆，点贴圆、弯得明显就顺着字那一段展开，两个朝向再读，取平均置信度最高的。③ Deep OCR 转正读、展开读各用一个模型（各自的找词尺寸不来回改）；加预热（载模型、按区域大小空读一遍），gw-cli run 也先预热。用户方案副本（矩形框弯字）10 拍全读对，CPU 每拍 90 ~ 250 ms；现场图圆环 10 张仍全对（待确认 Z7 ~ Z11）
- **关联功能**: 字符识别、读码、判定

### 15:40 - 字符识别加上就能读、读圆环一圈字
- **修改文件**: `06检测工具/tools/src/OcrTool.cpp`, `06检测工具/tools/src/OcrTool.h`, `tests/tools/tst_ocr_tool.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户在工位 2 加字符识别读圆形件边上一圈激光字，认字器选“自己训的字库”没训直接 NG。① 缺省认字器改成 Deep OCR（不用训），下拉里排第一；② 圆环区域先展开成一条再读：整圈粗展开按列量边缘强弱，在最空处下刀（字串不被切开），按字头朝外 / 朝圆心展开成字头在上，字框按极坐标画回原图；新参数「字头朝向」（圆环才显示，缺省自动：两个方向都读、取平均置信度高的；圆环上加样本必须选定）；③ Deep OCR 找词图尺寸跟工作图走（不再固定 1024 × 1024 补边），按区域带宽把小字放大（约 1.5 倍）；平均置信度不到 0.5 的“词”（环上的标记）不拼进内容、画黄框。现场图 10 张全读对，CPU 每张 150 ~ 180 ms，GPU 30 ~ 37 ms（待确认 Z1 ~ Z6）
- **关联功能**: 字符识别

### 15:20 - 自动触发等上一轮做完
- **修改文件**: `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `01视觉内核/core/src/StationRunner.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `tests/app/tst_ui_alarms.cpp`, `tests/core/tst_runner.cpp`, `docs/11-四相机AA边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户在工控机上看到“触发太快，检测跟不上（已排队 64 拍）”。工控机记录库查清：没接 PLC 时软件固定每 400 ms 触发，不等上一轮；四个拍照位一起拍一轮约 440 ms，十分钟排满报警。productionTick 改成 5 ms 看一次，够一个间隔、工位空了（StationRunner::idle）才触发，慢了日志记一次。量了一起拍按活分线程，不如平分稳，没改
- **关联功能**: 生产（没接 PLC 的自动触发）、一起拍

### 15:00 - 平台类型直接设、加标定页
- **修改文件**: `10应用/app/src/SystemSettings.cpp`, `10应用/app/src/SystemSettings.h`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupViewCalib.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `tests/app/tst_ui_p2.cpp`, `tests/app/tst_ui_fit.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 待确认 F6。平台类型页每个拍照位改用途、平台类型，选中一行下面填 UVW 排法、三根轴、回什么，相机随轴拍几个位置；系统设置加「标定」页（借调机〔标定〕那一页，关框放回，SetupView 加 lendCalibPage / takeBackCalibPage）；AppController 加 setShotPieces 按拍照位 id 的重载；框底下显示软件的提示；表重建时旧控件去名字
- **关联功能**: 系统设置、对位平台、标定

### 14:00 - 系统设置加平台类型页
- **修改文件**: `10应用/app/src/SystemSettings.cpp`, `10应用/app/src/SystemSettings.h`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppControllerAlign.cpp`, `10应用/app/src/AppControllerRobot.cpp`, `tests/app/tst_ui_p2.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 待确认 F5。系统设置第三页「平台类型」：按拍照位列，对位拍照位选 XYθ / UVW / 相机随轴走，UVW 选 XXY / XYY 排法（认不出显示自定义）；一图多件拍照位选机器人取料。AppController 加 setShotAlign、setShotRobot 按拍照位 id 的重载
- **关联功能**: 系统设置、对位平台、机器人取料

### 13:55 - 标定板描述文件带进发布文件夹
- **修改文件**: `06检测工具/tools/src/BoardFinder.cpp`, `06检测工具/tools/src/LensCalib.cpp`, `10应用/cli/src/main.cpp`, `00工程底座/installer/build_installer.sh`, `00工程底座/installer/build_portable.sh`, `tests/tools/tst_board_calib.cpp`, `tests/cli/tst_cli_check.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 合 UVW 线（6435cf3）后实走镜头畸变标定时查出两处，现场没装 HALCON 时「HALCON 标定板」和镜头畸变标定都会用不了：① 发布文件夹没带 HALCON 的标定板描述文件（calib 目录，22 个 .cpd / .descr，不到 1 MB），现在带到 `<程序目录>/halcon/calib`；② 找 calib 目录、把描述文件路径交给 HALCON 时按本机代码页转字符串，HALCON C++ 接口是 UTF-8，路径里有中文（发布文件夹叫“观微_…”）就找不到——改成按宽字符转。`gw-cli check` 多一行“标定板描述文件：在（N 个）”，打包时带了 HALCON 就要有这一行。`build_portable.sh` 搬回数据时原来只逐项合 projects，日志目录两边都有时旧日志被一起删了（这次删掉了发布文件夹里 11-27 的日志，约 1 MB）：改成 projects、images、records、logs、calib、wafers 两边都有时都逐项搬，数据没搬完就不删原来的文件夹
- **关联功能**: HALCON 标定板、镜头畸变标定、发布文件夹（待确认 M11）

### 12:20 - 记录页签不再卡
- **修改文件**: `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ProductionView.h`, `tests/app/tst_ui_records.cpp`, `tests/app/CMakeLists.txt`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户现场（工控机四相机自动生产）看记录很卡。根因：记录表时间、结果两列设了“按内容自动定宽”，每放一个格子 Qt 把整列重量一遍，200 行一刷新 1.86 s，生产中每秒刷新把界面线程卡死，连生产都被拖慢（6 秒 96 拍 → 9 拍）。改成填完表量一次列宽；说明只给选中那条拼；按记录号跟住人点的那条（原来按行号，新记录进来高亮跑到别的记录上、说明还是旧的）；操作页签同样改。刷新 1.86 s → 10 ms，生产中界面最长卡 1.95 s → 31 ms、6 秒 95 拍
- **关联功能**: 生产画面记录页签、操作页签

### 12:15 - 顶栏加系统设置
- **修改文件**: `10应用/app/src/SystemSettings.cpp`, `10应用/app/src/SystemSettings.h`, `10应用/app/CMakeLists.txt`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/MainWindow.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `tests/app/tst_ui_p2.cpp`, `tests/app/tst_ui_p4.cpp`, `tests/app/tst_ui_p6a.cpp`, `tests/app/tst_ui_fit.cpp`, `docs/待确认.md`, `docs/进度.md`, `docs/05-P2-通讯与相机.md`, `docs/现场试点清单.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 待确认 F4。顶栏加〔系统设置〕小框：存图和记录页（开机自动开始、存图目录、盘满删图、图和记录留几天，加一张按拍照位列的存图表）、通信页（PLC 协议、IP、端口、软元件、小数位、三项时间、连接状态）。拍照位设置里整个方案的存储挪走只留本拍照位存图；PLC 指令清单的连接设置挪走，留状态和〔连接设置…〕，F3 那套一排 4 个 / 2 个的重排删了。AppController 加按拍照位 id 改存图。顶栏撤销、重做去掉箭头、间距 6→4，1024 宽放得下
- **关联功能**: 系统设置、存图、PLC 通讯

### 04:51 - PLC 指令清单窄屏不横滚
- **修改文件**: `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `tests/app/tst_ui_fit.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 待确认 F3。PLC 指令清单页的下拉框、文字框最少宽度压到 64（数字框不压，免得数字被截）；连接设置八项放不下一排 4 个时换成一排 2 个（滚动区视口变宽变窄时重排）。1024×700 上这一页不再出横向滚动条；新用例 plcPageNoHScrollAt1024
- **关联功能**: PLC 指令清单、窗口放得进屏幕

### 04:40 - 一起拍提速
- **修改文件**: `01视觉内核/core/include/gw/core/ToolRegistry.h`, `01视觉内核/core/include/gw/core/Image.h`, `01视觉内核/core/src/StationRunner.cpp`, `01视觉内核/core/src/Executor.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/HalconSupport.cpp`, `06检测工具/tools/src/HalconSupport.h`, `tests/core/tst_runner.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/tools/tst_gap_real.cpp`, `docs/11-四相机AA边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 一起拍时位置 1 轮廓匹配的去噪被别的拍照位挤成单线程（50 → 240 ms）。工具注册表加“预留并行线程”钩子，登记 HALCON 工具时挂上 tsp_thread_num；一起拍、分段同时算时每条线程按核数平分预留。toHImage 同一张图只转一次（最多 8 张、256 MB）。现场图一起拍每轮 191 ~ 215 → 145 ms，结果不变；真软件 1468 拍全 OK。试过自己切条开线程平滑，真软件里会卡住 6 ~ 10 秒，撤了
- **关联功能**: 一起拍；docs/11 第 12 节；待确认 S11、S12

## [2026-11-27]

### 23:55 - PLC 一次触发几个拍照位一起拍
- **修改文件**: `01视觉内核/core/`（StationRunner、PlcMap、PlcSettings）, `04通信/comm/src/PlcAgent.cpp`, `10应用/app/src/`（AppController、SetupView）, `tests/core/tst_runner.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/tools/tst_gap_real.cpp` 等, `docs/11-四相机AA边距.md`, `docs/00-开发计划.md`, `docs/操作卡/4-四相机边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户定现场是 PLC 触发一次、选中的拍照位一起拍，结果合起来回一次。运行器加 triggerGroup（相机一次取齐、各拍照位同时算）；PLC 加指令「一起拍」（码 13，参数 1 按位选拍照号）；模拟生产能一起拍的工位一次触发全部。现场图 100 轮：一个一个触发每轮 329 ms，一起拍 215 ms
- **关联功能**: PLC 握手、工位运行器；docs/11 第 11 节；待确认 S7 ~ S9

### 22:40 - 卡尺加亮到几成取边
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/11-四相机AA边距.md`, `docs/操作卡/4-四相机边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 卡尺单边的「取哪条边」加“亮到几成”和「亮到几成」一格（沿箭头方向灰度第一次亮到几成的地方，复用找线两条边模式的 profileLevels / firstCrossing）；两头亮暗差不够、极性反了、边太靠卡尺终点、卡尺太短都明确报原因；独立评审 3 条必须改（曲线位置换图上坐标按 HALCON 的排法算、边太靠终点不再报成功、原因文字）都改了。四相机示例方案 8 条边换成这种取法（配置在仓库外 gap4.json），现场 400 张 800 处全量出来、775 处和原来差不到 1 像素
- **关联功能**: 卡尺；四相机 AA 边距示例方案；docs/11 第 10 节；待确认 S4 ~ S6

### 22:05 - 重打发布文件夹不删现场数据
- **修改文件**: `00工程底座/installer/build_portable.sh`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 发布文件夹已经有人在用（数据根缺省就是程序目录，里面有 projects 两个方案、images 存图、records、app-state.json），打包脚本原来是 `rm -rf` 整个文件夹再重拷，照打会全删；程序开着时还会删一半（数据没了、程序删不掉）。改成：里面的 guanwei.exe / gw-cli.exe 开着就停、什么都不动；原来的文件夹先整个挪到旁边（`.原来的_<文件夹名>`），新包拷好、查依赖、自检都过了，再把新包里没有的顶层项原样搬回来（projects 里的方案逐个搬，同名的留原来那份；新包里已经没有的旧 exe / dll 不留）；中途停了原来的文件夹还在旁边，下次打会先提醒。用假文件夹试过三种：正常搬回、同名方案、程序开着
- **关联功能**: 发布文件夹（待确认 M5、M10）

### 21:40 - 四相机示例方案改四个拍照位
- **修改文件**: `tests/tools/tst_gap_real.cpp`, `docs/11-四相机AA边距.md`, `docs/操作卡/4-四相机边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户在 Release 版里反映四相机示例方案结构不对（一个拍照位四幅图、工具名在工具库里找不到、位置 1 没轮廓匹配）。查清方案是 11-25 用验证程序生成的，名字是找线、轮廓匹配被改了名。`tst_gap_real` 加 fourShots：生成 4 个拍照位的方案（各 图像源 → 轮廓匹配 → 卡尺 1~4 → 测距 1、2 → 判定），逐张和原来两条边模式比。现场 400 张全量到，比原来小 2 ~ 4 像素，灰带窄的 9 处卡尺把两条边找成一条。发布文件夹里的方案换成新的，Release 版打开自动生产跑通。产品代码没动
- **关联功能**: 四相机 AA 边距示例方案；docs/11 第 9 节；待确认 S1 ~ S3

### 21:13 - 主窗口不再比屏幕大
- **修改文件**: `10应用/app/src/MainWindow.cpp`, `10应用/app/src/MainWindow.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupViewCalib.cpp`, `10应用/app/src/ProductionView.cpp`, `tests/app/tst_ui_fit.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 用户反映 Release 版有功能键出了窗口。在用户电脑上开 Release 版复现：1920×1080 的屏幕上窗口是 1920×1132、顶在 y = −52，顶栏整条在屏幕外。原因是没显示的 PLC 指令清单页最少要九百来高，Qt 按一叠页里最高的那页定整个窗口最少多高。改：主窗口不让布局撑大（只留 800×500 下限）；PLC 指令清单整页放进滚动区；生产画面相机图块、标定页的图的最小尺寸放小；调机画面窄过 1270 时工具库自己收成窄边；窗口变了大小时提示条、进度框跟着重新摆。新用例 tst_ui_fit：四相机八项的方案在 6 种屏幕大小上生产、调机各页都不比屏幕大、控件都露全
- **关联功能**: 主窗口、调机画面、生产画面布局；待确认 F1 ~ F3

### 19:55 - 记用户定的 M9 ②
- **修改文件**: `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 待确认 M9 ②（轮廓匹配运行时也把本进程优先级提到“高”）用户定了保持，从“先定了、可改”改成已定
- **关联功能**: 轮廓匹配运行时限

### 19:45 - 轮廓匹配量用时不怕机器忙
- **修改文件**: `06检测工具/tools/src/TimingPriority.h`, `06检测工具/tools/src/TimingPriority.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/CMakeLists.txt`, `tests/tools/tst_timing_priority.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/CMakeLists.txt`, `00工程底座/tools/realbench.sh`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户定了待确认 M8 ②：改提速那一步的计时办法。实测三种（2000 × 1500 的图、16 核、另起 32 个空转进程占满）：照常并行、几次取最小——不行，闲时 1.5 ms 的忙时中位 443 ms、三次取最小最坏还有 425 ms；只让一条线程找——稳（3.3 → 3.7 ms），但和并行的用时不是一个数（差 1.1 ~ 6.3 倍，随模板变），那一套阈值全得重调；把本进程优先级临时提到“高”——忙时 2.0 ms（闲时的 1.0 ~ 1.7 倍）。选了第三种：新加 `TimingPriority`（活着时本进程是“高”优先级，可嵌套、可多线程同时用，最后一个走了改回原来的；本来就高的不动），轮廓匹配训练和运行各套一个，量法、阈值都不动。运行也套是因为只提训练时试出了新毛病：训练量的是没人抢的用时，运行时限照它定（3 倍、最少 200 ms），机器忙时运行全超时（现场图 工mark 5 张 0 张找到）。`realbench.sh` 的编译目录原来写死主目录那份，改成跟着仓库目录名走，加 `GW_BENCH_BIN` 指定用哪份程序（拿改之前的程序跑基准用）
- **关联功能**: 轮廓匹配训练（自动挑层数、提速）、运行时限；待确认 M9

### 18:30 - 记标注软件窗口里那一遍
- **修改文件**: `docs/19-AI匹配与AI找线.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 标注软件窗口里用线形笔标 19 张、训练页选边缘模型训练、部署页导出，包导进 AI 找线在留着的 24 张上全对；过程、数和没做到的记进 docs/19 第 7 节
- **关联功能**: AI 找线、与标注软件对接

### 18:05 - 环境说明里的 Qt 改对
- **修改文件**: `docs/环境.md`, `docs/19-AI匹配与AI找线.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 环境变量 Qt6_DIR 早已指到 6.12.0，环境说明里“仍指向已删除的 6.10.1”那句改掉；记用户装了 HTTP Server、WebSockets（标注软件要）。docs/19 第 7 节记标注软件已升到 Qt 6.12.0 重新编过
- **关联功能**: 构建环境

### 17:50 - 轮廓匹配测对称不跟着层数走
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: tst_halcon_tools::shapeSymmetricHead 机器忙时偶发“对称周期 0，应为 180”。根因在产品代码：训练时测旋转对称是按模板现在用的金字塔层数找的，层数多（横条模板 6 层起）时转 180° 的那个候选在顶层被淘汰，测不出对称，也不报；而层数是提速那一步按“找一次要多久”挑的，机器忙时用时虚高、会多挑好几层。改成测对称不看提速加的层：自动层数的用加层之前的层数，手填层数的往下减到顶层至少 30 个模板点；测对称出错时分清超时还是别的。加用例 shapeSymmetricManyLevels（手填 4 ~ 8 层都要测得出，改之前 6 层起不过，机器闲时也稳定不过）（待确认 M8）
- **关联功能**: 轮廓匹配训练

### 17:20 - 训练的边缘包在现场图上实测
- **修改文件**: `tests/tools/tst_ai_line.cpp`, `docs/19-AI匹配与AI找线.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 加两条设环境变量才跑的用例：exportEdgeDataset（现场图存框图、量出两条边的位置给标注用）、packageOnReal（训练的包和自带模型、找线在留着的图上逐张比）。标注软件里用自带的边缘模型接着训、导出的包导进 AI 找线，24 张留着的图上只认标的那条边、全对；数和没做到的记在 docs/19 第 7 节
- **关联功能**: AI 找线、与标注软件对接

### 16:45 - 记标注软件那边的实测
- **修改文件**: `docs/19-AI匹配与AI找线.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 标注软件里实测 HALCON 自带的边缘模型能接着训、能导出 hdl 包，训练页的模型下拉已加（它的分支 claude/edge-model-option，45ffe7a）；docs/19 第 6、7 节改成实测过的说法
- **关联功能**: AI 找线、与标注软件对接

### 16:40 - AI 找线、AI 匹配合入 main，模型带进发布文件夹
- **修改文件**: `00工程底座/installer/build_installer.sh`, `00工程底座/installer/build_portable.sh`, `00工程底座/installer/portable/先看我.txt`, `06检测工具/tools/src/HalconRuntime.cpp`, `06检测工具/tools/include/gw/tools/Builtin.h`, `10应用/cli/src/main.cpp`, `tests/cli/tst_cli_check.cpp`, `docs/现场试点清单.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: claude/project-thread-d5zldf 的 79eb562（AI 找线、AI 匹配）快进合进来，没有冲突。这两个工具各要一个 HALCON 自带的模型（边缘模型 42 MB、resnet50 91 MB），带 HALCON 打包时一起放进 halcon/dl；自检多两行写这两个模型在不在，打包脚本要求都在才出包（待确认 M7，A9 就此定了）
- **关联功能**: 分支合并、发布

### 16:05 - 加 AI 找线、AI 匹配
- **修改文件**: `06检测工具/tools/src/AiLineTool.h`, `06检测工具/tools/src/AiLineTool.cpp`, `06检测工具/tools/src/AiMatchTool.h`, `06检测工具/tools/src/AiMatchTool.cpp`, `06检测工具/tools/src/DlModel.h`, `06检测工具/tools/src/DlModel.cpp`, `06检测工具/tools/src/DlTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/src/FitTool.cpp`, `06检测工具/tools/CMakeLists.txt`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ToolLibrary.cpp`, `tests/tools/tst_ai_line.cpp`, `tests/tools/tst_ai_match.cpp`, `tests/tools/tst_geometry_tool.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_toolbox.cpp`, `docs/19-AI匹配与AI找线.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改 / 重构
- **修改内容**: 两个新工具，都用 HALCON 自带的深度学习算子、不用训练。AI 找线：边缘模型认边，原图上卡尺取点，只留 AI 认的边附近的，可导入“背景 + 边”分割包。AI 匹配：Deep Counting 认出件大概在哪，再按轮廓匹配的找法在原地精定位（从轮廓匹配派生）。深度学习工具里的模型缓存搬到 DlModel 共用，加了载 HALCON 自带模型、挑设备。界面上按轮廓匹配办的地方改用 isMatchToolType 判。现场图上的对比、耗时、没做的记在 docs/19
- **关联功能**: 检测工具、深度学习

### 14:35 - 左上角只留图标
- **修改文件**: `10应用/app/src/MainWindow.cpp`, `10应用/app/src/Theme.cpp`, `tests/app/tst_ui_brand.cpp`, `tests/app/tst_ui_p6a.cpp`, `docs/现场试点清单.md`, `docs/操作卡/README.md`, `00工程底座/installer/portable/先看我.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 用户指示“界面左上角除了图标不用显示中文”。顶栏左上角那个按钮（appName）去掉“观微”两个字，只留图标：图标 18 像素放到 24 像素，透明底、不带框，留白 2px 6px，鼠标移上去给一个淡底；点开还是关于框，悬停说明不变，加了读屏软件认的名字“观微”。用例 logoInTheWindow 加两条检查（按钮上没有字、图标 24 × 24）。文档里教人点「观微」的地方改成点顶栏左上角的图标（现场试点清单两处、操作卡说明一处、发布文件夹的“先看我.txt”一处）。待确认 453
- **关联功能**: 品牌、顶栏

### 13:00 - 图像方向真相机验证合入 main
- **修改文件**: `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/project-thread-5hn94k 的 5f8bc90（加 tst_hik_orient、真相机抓到图后图像源面板那一行的字）合进来；用例清单两边都留；待确认 O6 用它改写过的、加 O8；开发记录、进度两边都留
- **关联功能**: 分支合并

### 12:55 - 字库和深度学习库放进发布文件夹
- **修改文件**: `06检测工具/tools/src/HalconRoot.h`, `06检测工具/tools/src/HalconRoot.cpp`, `06检测工具/tools/src/HalconRuntime.cpp`, `06检测工具/tools/src/OcrTool.cpp`, `06检测工具/tools/include/gw/tools/Builtin.h`, `06检测工具/tools/CMakeLists.txt`, `10应用/cli/src/main.cpp`, `00工程底座/installer/build_installer.sh`, `00工程底座/installer/build_portable.sh`, `00工程底座/installer/portable/先看我.txt`, `tests/tools/tst_halcon_root.cpp`, `tests/tools/CMakeLists.txt`, `tests/cli/tst_cli_check.cpp`, `docs/现场试点清单.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户定“HALCON 的字库和深度学习库也放进发布文件夹”。打包时多带 halcondl.dll 和它要的 libiomp5md.dll（放程序旁边）、自带字库 71 个文件和 Deep OCR 的四个预训练模型（放 halcon 文件夹）；没装 HALCON 的机器上，程序在加载 halcon.dll 之前把 HALCONROOT 指到程序旁边的 halcon 文件夹，机器上装了 HALCON 的不动。自检多一行“Deep OCR 预训练模型”，打包脚本要求这三样在干净环境里都能用才出包。顺带修了 Deep OCR：机器上有 NVIDIA 显卡却没有 HALCON 显卡用的库时原来直接报错 7717，现在自己挑设备、退到 CPU（待确认 M6）
- **关联功能**: 发布、字符识别、深度学习

### 12:52 - 图像方向真相机验证
- **修改文件**: `tests/app/tst_hik_orient.cpp`, `tests/app/CMakeLists.txt`, `10应用/app/src/SetupView.cpp`, `docs/18-相机图像方向.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户接好海康 MV-CU120-10GM 后在真相机上验图像方向：新加 tst_hik_orient（三种方向抓图和照着摆过的比有多像、实时不丢帧、连拍、真窗口里下拉选和撤销），5 条全过，数记在 docs/18 第 5、7 节。顺手改：真相机抓到图以后图像源面板写“当前图：相机第几帧”，不再写“还没抓图”。Release 全量 77 组全过
- **关联功能**: 相机采集、图像方向

### 11:40 - 连续采集的用例不看机器快慢
- **修改文件**: `tests/acq/tst_sim_camera.cpp`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: tst_sim_camera::continuousInterval 原来固定等 400 ms 要数到 5 ~ 30 帧，Debug 下机器一忙只出 1 ~ 4 帧就不过（几条线都报过）。查实和镜像那次改动无关：它没碰模拟相机、合成图和这条用例；合入前后的版本上，机器闲时 20 次全过，16 核全占满时 20 次都有 11 ~ 12 次不过。用例改成等到出够 5 帧（最多 10 秒）、再核对没有比设的间隔更快，被测代码没动
- **关联功能**: 用例、模拟相机

### 10:30 - 相机图像方向合入 main
- **修改文件**: `DEVLOG.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: claude/project-thread-5hn94k（68b8da5：相机加左右镜像、上下镜像、转 180°，取到图就摆正）合进来；只有开发记录、进度两处冲突，两边都留；代码自动合上（实时取图的接口改了，用到的只有调机控制器一处，它自己已经改好）
- **关联功能**: 分支合并

### 10:23 - 相机图像方向镜像转180
- **修改文件**: `01视觉内核/core/include/gw/core/ImageOrient.h`, `01视觉内核/core/src/ImageOrient.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/CMakeLists.txt`, `03相机/acq/include/gw/acq/CameraImageSource.h`, `03相机/acq/src/CameraImageSource.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppControllerCalib.cpp`, `10应用/app/src/SetupView.cpp`, `tests/core/tst_image_orient.cpp`, `tests/tools/tst_orient_halcon.cpp`, `tests/acq/tst_camera_source.cpp`, `tests/app/tst_ui_p2.cpp`, `tests/app/tst_ui_align.cpp`, `tests/*/CMakeLists.txt`, `docs/18-相机图像方向.md`, `docs/操作卡/1-单拍单件.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 每台相机加「图像方向」（不变 / 左右镜像 / 上下镜像 / 转 180°），放在取图那一层：图从 CameraImageSource 出去之前摆正（单拍、分段、连拍、实时、线扫拼好的整张），后面的工具、存图、标定、对位都按摆正的图算。方案文件相机里多一项 orient（不是不变才写）。改方向和“九点标定、对位标定换到新图像坐标、用到这台相机的对位目标清掉、训练过的模板标成没训练”是同一步、一起撤销；实时改成界面来取时才摆（startLive / takeLiveFrame）；走到一半的标定、标定页的图、抓的一串连拍图跟着作废；独立评审的意见改了（待确认 O7）；钉图作废、相机重开、提示模板和框要重做。自己搬像素不走 HALCON（取图层不依赖 HALCON），用例里和 HALCON 的 mirror_image、rotate_image 逐像素对过；对位整套流程在三种方向下各跑一遍都对得上。Release 全量 76 组全过（并行 3 路时 tst_halcon_tools、tst_ui_mainline、tst_ui_p5 各有一次没过，单跑和并行 2 路全量都过，看着是机器忙时限时找没找完，没再往下查）
- **关联功能**: 相机采集、标定、对位

### 10:20 - 品牌图标和启动画面
- **修改文件**: `10应用/app/res/brand/*`, `10应用/app/res/guanwei.rc`, `10应用/app/src/Brand.h`, `10应用/app/src/Brand.cpp`, `10应用/app/src/SplashScreen.h`, `10应用/app/src/SplashScreen.cpp`, `10应用/app/src/main.cpp`, `10应用/app/src/Theme.cpp`, `10应用/app/src/Theme.h`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/Dialogs.cpp`, `10应用/app/CMakeLists.txt`, `06检测工具/tools/include/gw/tools/Builtin.h`, `06检测工具/tools/src/HalconRuntime.cpp`, `tests/app/tst_ui_brand.cpp`, `tests/app/CMakeLists.txt`, `.gitattributes`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 软件原来没有图标、没有启动画面。图标出了四版，先按建议的 A 版接入（镜头圈写成 G，中间一个绿色像素）：图稿 SVG、9 个尺寸 PNG（编进程序做窗口图标；运行时只带读 png 的插件，所以不用 ico、svg）、`guanwei.ico`（`make_ico.py` 由 PNG 拼成）和 exe 的资源脚本（图标加版本信息，版本号跟 CMake 走）。顶栏「观微」前面、欢迎页正中、关于框最上面放图标（顶栏开着方案时加了图标会到 1044、超过 1024：「观微」按钮自己的底色、边框、左右留白去掉，让出图标占的宽度，鼠标移上去字变蓝）。启动画面是居中小卡片：图标一笔一笔画出来，写版本号、现在在干哪一步、进度；主窗口显示出来就淡出，不等（鼠标键盘穿过去）。开机查 HALCON 原来在界面线程上等（许可查不到要等 30 秒），挪到另一条线程，界面线程接着转，画面上写已等几秒、最多等几秒；HALCON 自检多一个读时限的口 `halconProbeTimeoutMs()`。每一步用了多久记一行日志
- **关联功能**: 品牌、开机

### 09:10 - 改成拷文件夹发布
- **修改文件**: `00工程底座/installer/build_portable.sh`, `00工程底座/installer/portable/自检.bat`, `00工程底座/installer/portable/设成开机自动打开.bat`, `00工程底座/installer/portable/取消开机自动打开.bat`, `00工程底座/installer/portable/先看我.txt`, `docs/现场试点清单.md`, `docs/08-P6a-交付必需.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户定以后不编安装包、现场直接拷文件夹。编译目录的 bin/Release 里混着 73 个用例程序不能直接拷，新加打包脚本只挑现场要的：主程序、命令行、上位机接口库、Qt、ONNX Runtime、VC 运行库的 DLL（放在程序旁边，不用管理员权限装）、操作卡、按需带 HALCON 的两个文件，加自检和开机自启的小脚本、一份“先看我”。脚本最后逐个文件查依赖，并在只有系统目录的环境里跑自检，查不过就停（待确认 M5）
- **关联功能**: 发布、现场部署

### 01:40 - 工具库第三批合入 main
- **修改文件**: `DEVLOG.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: claude/toolbox-layout（8856fe1：第三批的极值点、找椭圆、图像预处理取颜色）合进来；只有开发记录一处冲突，两边都留，代码自动合上
- **关联功能**: 分支合并

### 01:25 - 对位分支合入 main
- **修改文件**: `10应用/app/src/AppController.cpp`, `tests/tools/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/alignment（b6e15b0：对位标定、示教目标、给 PLC 出 ΔX、ΔY、Δθ，操作卡 11）合进来。换方案时清东西的那一段两边都改过：原型补齐第三轮收成了 forgetPerProjectState()，对位在老的那一段里加了 resetAlign()——留前者，把 resetAlign() 加进去；用例清单两边都留；待确认里 M2 那一行留原型补齐改过的；三份文档两边都留
- **关联功能**: 分支合并

### 01:15 - 安装包按新 main 重打、自检多查两样
- **修改文件**: `00工程底座/installer/build_installer.sh`, `CMakeLists.txt`, `06检测工具/tools/src/HalconRuntime.cpp`, `06检测工具/tools/include/gw/tools/Builtin.h`, `10应用/cli/src/main.cpp`, `tests/cli/tst_cli_check.cpp`, `docs/现场试点清单.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 上线差距清单的“重编安装包”。打包脚本的编译目录原来写死 GuanweiVision-build，在工作区、克隆里打包会拿主目录那份旧程序，改成跟着仓库目录名走；版本号升到 2026.11.2（和 11 月 25 日那批旧包分开）；`gw-cli check` 在 HALCON 能用时多查两样：字符识别的自带字库读不读得到、HALCON 深度学习认不认得到设备。暂存目录实测：只带 halcon.dll、halconcpp.dll 的包在没装 HALCON 的环境里这两样都没有（错误 5200、7990），现在安装最后一页会写出来（待确认 M4）
- **关联功能**: 安装包、自检

### 01:10 - 对位：改独立评审的意见
- **修改文件**: `10应用/app/src/AppControllerAlign.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/AppControllerCalib.cpp`, `10应用/app/src/SetupViewAlign.cpp`, `10应用/app/src/SetupView.cpp`, `01视觉内核/core/include/gw/core/Align.h`, `01视觉内核/core/src/Align.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `06检测工具/tools/src/AlignSolver.cpp`, `tests/app/tst_ui_align_two.cpp`, `tests/app/tst_ui_align.cpp`, `tests/app/tst_ui_align_moving.cpp`, `tests/tools/tst_align.cpp`, `tests/core/tst_align_model.cpp`, `tests/app/CMakeLists.txt`, `docs/17-对位.md`, `docs/待确认.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 独立评审 3 条必须改、13 条建议改（待确认 446）。必须改：分位置拍到一半的点在停止 / 开始生产、没拍成、排不进、位置号不对、PLC 等超时时都作废；示教用的轴位改成图真的钉上了才配给钉图；调机状态做对位标定只取要标的那台相机（按相机分段时第二台原来标不了）。建议改里改了：示教以后对位点的工具重新训练要重新示教（目标里记工具指纹）、生产中做标定只取图不跑工具、θ 方向判定加防护、到位容差不能比发给 PLC 的最小量小、参数 2 的几处拒绝、记录文件名带工位。界面上对位那一栏挤的几处重排。新加两台相机的整条路用例 tst_ui_align_two
- **关联功能**: 对位（docs/17，待确认 446）

### 01:07 - 第三批：极值点、找椭圆、取颜色
- **修改文件**: `06检测工具/tools/src/ExtremeTool.h/.cpp`（新）, `06检测工具/tools/src/EllipseTool.h/.cpp`（新）, `06检测工具/tools/src/PreprocessTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/src/FitTool.cpp`, `06检测工具/tools/CMakeLists.txt`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ToolLibrary.cpp`, `tests/tools/tst_batch3_tools.cpp`（新）, `tests/tools/CMakeLists.txt`, `tests/tools/tst_geometry_tool.cpp`, `tests/app/tst_ui_toolbox.cpp`, `tests/app/tst_ui_cards.cpp`, `docs/16-补工具第三批.md`, `docs/操作卡/7-量尺寸.md`, `docs/操作卡/8-先处理图再量.md`, `docs/操作卡/img/`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 补工具第三批后三项：新工具极值点、找椭圆（工具库「测量」），图像预处理加「取哪个颜色」；镜像、转 180° 没做（待确认 427）。独立评审后改了 8 条（极值点框怎么摆的说明和位置缺省不判、找椭圆偏差按最近距离算、色相在灰处给 0 并改整数算等）。操作卡加三步，截图全部重截。Release 全量 66 组全过（01:06）；打底那遍（刚合完 main、没动代码）66 组过 65 组，没过的 tst_halcon_tools::shapeMultiModel 是轮廓匹配限时找的用例，机器忙时偶发，后两遍全量都过
- **关联功能**: 检测工具、工具库、操作卡（docs/16）

### 00:55 - HALCON 自检加时限、缺函数不崩
- **修改文件**: `01视觉内核/core/include/gw/core/Bounded.h`, `06检测工具/tools/src/DelayLoadGuard.h`, `06检测工具/tools/src/DelayLoadGuard.cpp`, `06检测工具/tools/src/HalconRuntime.cpp`, `06检测工具/tools/include/gw/tools/Builtin.h`, `06检测工具/tools/CMakeLists.txt`, `10应用/cli/src/main.cpp`, `10应用/app/src/main.cpp`, `tests/core/tst_bounded.cpp`, `tests/tools/tst_delayload_guard.cpp`, `tests/cli/tst_cli_check.cpp`, `tests/core/CMakeLists.txt`, `tests/tools/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 上线差距清单的“上线必须”一项（待确认 260 ②④）。HALCON 自检放到另一条线程里限时等（缺省 30 秒，`gw-cli check --timeout-ms N` 可改），到时没回话当用不了并说清原因，不再卡住安装包最后一页和开机；自检卡住时进程退出改成直接结束，免得卸载 DLL 时被卡住的线程拖住。装的 HALCON 缺函数时延迟加载报的系统异常接住说清，不崩。`gw-cli check` 不认识的参数明确报用法错误。独立评审 6 条建议改了 4 条，没改的记在待确认 M3
- **关联功能**: 安装包自检、开机自检

### 00:40 - 对位加第二种机构
- **修改文件**: `01视觉内核/core/include/gw/core/Align.h`, `01视觉内核/core/src/Align.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/PlcMap.h`, `06检测工具/tools/include/gw/tools/AlignSolver.h`, `06检测工具/tools/src/AlignSolver.cpp`, `03相机/acq/include/gw/acq/AlignSimCam.h`, `03相机/acq/src/AlignSimCam.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppControllerAlign.cpp`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/SetupViewAlign.cpp`, `tests/app/tst_ui_align_moving.cpp`, `tests/tools/tst_align.cpp`, `tests/core/tst_align_model.cpp`, `tests/app/CMakeLists.txt`, `docs/17-对位.md`, `docs/操作卡/11-对位.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 用户 2026-11-27 定两种机构都要。加“相机移动、产品不动”：拍照位对位栏里选机构、填拍几个位置；用九点平移标定（标定开始 / 走位完成在这种对位拍照位上也受理）；示教按位置记（像素 + 位置号 + 抓图时 PLC 写的轴位）；PLC 逐个位置发「对位」（参数 2 = 第几个位置），没拍全回 102，拍全了用 vector_to_rigid（示教 → 现在）算出产品挪了多少、转了多少；对位模拟相机加相机移动的场景。Release：tst_align 28 条、tst_align_model 6 条、tst_ui_align 8 条、tst_ui_align_moving 6 条都过
- **关联功能**: 对位（docs/17 第 11 节，待确认 440 ~ 443）

### 00:20 - 对位分支合入最新 main
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_setup.cpp`, `tests/app/tst_ui_p6a.cpp`, `tests/app/tst_ui_align.cpp`, `docs/操作卡/11-对位.md`, `docs/操作卡/README.md`
- **修改类型**: 修改
- **修改内容**: main（61a6dac：工具库、原型补齐、大图分块、HALCON 标定板）合进 claude/alignment，冲突两处（相机下面两边都加了字段、工具用例的 CMake 两边都在末尾加）都留。指令码表多了对位三条，两处数行数的断言 11 改 14；示教按钮在右栏靠下，用例改成直接 click；加操作卡 11（文字）。合完 Release 全量 68 组全过
- **关联功能**: 分支合并

## [2026-11-26]

### 23:15 - 改曝光的图按内容重出
- **修改文件**: `01视觉内核/core/include/gw/core/Frame.h`, `01视觉内核/core/include/gw/core/Session.h`, `01视觉内核/core/src/Session.cpp`, `03相机/acq/include/gw/acq/SimCameras.h`, `03相机/acq/src/SimCameras.cpp`, `03相机/acq/src/CameraImageSource.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `tests/acq/tst_sim_camera.cpp`, `tests/core/tst_session.cpp`, `tests/app/tst_ui_proto.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 模拟相机出的帧带记号，改曝光自动再抓一帧时凭钉着的帧的记号按内容重出（撤销过、共用相机抓过、补拍过以后也能跟着变，不再只提示去点〔抓一帧〕）；撤销、重做改回曝光时图也跟着变；曝光拖动条按住拖一次在撤销里算一步、操作记录记一条（撤销栈加 `hold:` 合并键）；换方案清掉上一个方案的生产计数、最后一拍的图、连拍那一串，新建方案没建成时不清；独立评审第三轮 1 条必须改改了。tst_ui_proto 11 条，Release 全量 54 组全过；补记上一轮提交后自动跑的 Debug 全量 54 组过 51 组（没过的是和用时有关的用例）
- **关联功能**: 调机画面图像源、模拟相机、撤销栈、换方案（待确认 418、423 ~ 426）

### 23:00 - 对位：标定、示教、算补偿
- **修改文件**: `01视觉内核/core/include/gw/core/Align.h`, `01视觉内核/core/src/Align.cpp`, `06检测工具/tools/include/gw/tools/AlignSolver.h`, `06检测工具/tools/src/AlignSolver.cpp`, `03相机/acq/include/gw/acq/AlignSimCam.h`, `03相机/acq/src/AlignSimCam.cpp`, `10应用/app/src/AppControllerAlign.cpp`, `10应用/app/src/SetupViewAlign.cpp`, `01视觉内核/core`（Model、ModelJson、ModelEdit、PlcMap、PlcSettings、Executor、ShotResult）, `04通信/comm`（PlcAgent）, `05存储/store/src/ImageSaver.cpp`, `10应用/app/src`（AppController、AppControllerFilm、AppControllerCalib、SetupView、SetupViewCalib、ProductionView）, `tests/tools/tst_align.cpp`, `tests/core/tst_align_model.cpp`, `tests/app/tst_ui_align.cpp`, `tests/comm/tst_plc_agent.cpp`, `docs/17-对位.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 给 PLC 出 ΔX、ΔY、Δθ（机构：相机固定、产品跟着对位平台动）。PLC 触发对位标定（九点平移用 HALCON vector_to_hom_mat2d 拟合仿射 + 四点旋转解旋转中心和 θ 方向），示教目标存进品种，「对位」用 vector_to_rigid 求转角和平移，回 ΔX、ΔY、Δθ、到位；补偿超限、形状对不上不给。握手区加「当前角度」，指令 40 / 41 / 42。拍照位对位栏、标定页对位标定一块、生产画面标题、对位模拟相机。对位的拍不判好坏
- **关联功能**: 对位（docs/17，待确认 430 ~ 439）

### 22:55 - 合完后重截操作卡、对上一条用例
- **修改文件**: `tests/app/tst_ui_proto.cpp`, `docs/操作卡/img/`（c1 ~ c9 共 64 张、p5_*、calib_* 共 8 张）, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 四条分支合完后 Release 全量 65 组里 tst_ui_proto::exposureRegrab 不过：原型补齐那边按“撤销会重开相机”写的（撤销后改曝光不自动再抓、提示去点〔抓一帧〕），main 上标定页评审修正以后撤销不重开相机了，这时照样自动再抓。用例改成现在的行为，另加一段“改了取图超时、相机真重开以后改曝光不自动抓”（待确认 M2）。操作卡截图照合完的界面（工具库一整栏、钉图条）全部重截
- **关联功能**: 分支合并、操作卡

### 22:50 - HALCON 标定板合入 main
- **修改文件**: `docs/09-P5-蓝膜.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/project-thread-nq93ot 的 cf93ade（标定页加 HALCON 标定板：六角圆点板、方阵圆点板）合进来；代码自动合上，操作卡的改动跟到了改名后的卡 10，冲突只在三份文档。待确认 397 撞号，标定板那一条改成 397b（待确认 M1）
- **关联功能**: 分支合并

### 22:45 - 大图分块分支合入 main
- **修改文件**: `06检测工具/tools/src/DlTool.cpp`, `06检测工具/tools/src/DlTool.h`, `tests/tools/tst_dl_tool.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/dl-tiling（a3e8d41：分割包带 tiling 时照包里的切法推理）合进来；代码自动合上，冲突只在三份文档。待确认 404 撞号，大图分块那一条改成 404b，代码注释里引用的 5 处一起改（待确认 M1）
- **关联功能**: 分支合并

### 22:40 - 原型补齐分支合入 main
- **修改文件**: `10应用/app/src/Dialogs.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/SetupView.cpp`, `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/proto-gaps（5e7e7aa：原型有而软件缺的 7 处）合进来。生产画面：阵列拍照位那一段留着，后面“等件”换成对面的停线 / 等件 / 未启动三种；调机画面：图照旧用当前工具看到的那张（图像预处理后的），后面接对面的钉图条文字；用例清单两边都留。操作卡截图两边都重截过，先用对面的，全部合完再统一重截。待确认 410 ~ 414 撞号，原型补齐那 5 条加 b（待确认 M1）
- **关联功能**: 分支合并

### 22:30 - 工具库分支合入 main
- **修改文件**: `10应用/app/src/Dialogs.cpp`, `tests/app/tst_ui_p6a.cpp`, `docs/操作卡/README.md`, `docs/操作卡/10-蓝膜取料.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: claude/toolbox-layout（e255105：工具库重排、三批新工具、操作卡 7 ~ 9）合进来；代码自动合上，冲突只在三份文档、操作卡目录和帮助框卡数的用例。操作卡 7 撞号：蓝膜取料改成卡 10，帮助框按卡号排（原来按文件名排，“10-”会跑到“2-”前面）；待确认撞号的 390 ~ 396 工具库那几条后面加 b（待确认 M1）
- **关联功能**: 分支合并

### 20:45 - 标定页加 HALCON 标定板
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/BoardCalib.h`, `01视觉内核/core/src/BoardCalib.cpp`, `06检测工具/tools/include/gw/tools/BoardFinder.h`, `06检测工具/tools/src/BoardFinder.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppControllerCalib.cpp`, `10应用/app/src/SetupViewCalib.cpp`, `tests/tools/tst_board_calib.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_calib.cpp`, `tests/app/CMakeLists.txt`, `tests/core/tst_bluefilm.cpp`, `docs/待确认.md`, `docs/09-P5-蓝膜.md`, `docs/操作卡/7-蓝膜取料.md`, `docs/操作卡/img/calib_plate.png`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 标定页的方式加“HALCON 标定板”（六角圆点板、方阵圆点板）：选描述文件，认出板上的点直接拟合像素当量和残差
- **关联功能**: 标定

### 20:41 - 蓝膜现场试点清单
- **修改文件**: `docs/现场试点清单-蓝膜.md`, `docs/现场试点清单.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: 上线差距清单里“上线必须”的一项：蓝膜取料去现场前备什么、机构核对、PLC 寄存器和指令、标定、拍角取料、标准件校验坐标、带回来的数；普通检测线那份清单开头改成指过来。只动文档
- **关联功能**: 蓝膜取料、现场试点

### 20:39 - 中线在直角处不来回跳
- **修改文件**: `06检测工具/tools/src/GeometryTool.cpp`, `tests/tools/tst_geometry_tool.cpp`, `docs/16-补工具第三批.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 几何运算“两线的中线”：第二条线方向差 95° 以上才翻过来平均；差不多垂直（85° ~ 95°）时不翻，免得中线在 45° 和 −45° 之间跳。Release 全量 59 组过 58 组（20:39）：没过的是 tst_halcon_tools 的 shapeSymmetricHead（轮廓匹配训练时没测出横条 180° 对称，symDeg 得 0），这次没碰轮廓匹配；这一组单独重跑两次都 56 条全过，10 分钟前同一份轮廓匹配代码的全量也是 59 组全过——偶发，原因没查
- **关联功能**: 几何运算

### 20:35 - 深度学习按大图分块推理
- **修改文件**: `06检测工具/tools/src/DlTool.h`, `06检测工具/tools/src/DlTool.cpp`, `tests/tools/tst_dl_tool.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 标注软件导出的分割包带 tiling（包格式版本 2）时照包里的切法推理：缩放、补边、切块、逐块推理（hdl / ONNX）、每块取自己那一段拼回、映回原图；清单里分块参数不对拒收；块多跑不完报整拍超时。原先认版本 2 却不切块，整个区域缩到一块的大小推理，答案不对而不报错。用例加 3 条（清单、切法、现场图上和不分块的包比对），Release 下 `tst_dl_tool` 16 条、`tst_dl_nogpu` 3 条全过。分支 claude/dl-tiling，没合进 main
- **关联功能**: 检测工具 深度学习（待确认 404b）

### 20:31 - 卡 7 加几何运算垂足一步
- **修改文件**: `docs/操作卡/7-量尺寸.md`, `docs/操作卡/img/c7_11.png`, `tests/app/tst_ui_cards.cpp`, `docs/16-补工具第三批.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 卡 7 加第 11 步：几何运算选“点到线的垂足”，带截图；用例照着点。tst_ui_cards 11 条全过。
- **关联功能**: 操作卡、几何运算

### 20:30 - 几何运算加垂足中点中线
- **修改文件**: `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/src/GeometryTool.h`, `tests/tools/tst_geometry_tool.cpp`, `tests/app/tst_ui_toolbox.cpp`, `docs/16-补工具第三批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 第三批第一项：几何运算「算什么」加点到线的垂足、两点的中点、两线的中线（平行时正中间、不平行时角平分线）；结果的点、线后面能接着用；几何运算自己进了“给得出线的工具”。Release 全量 59 组全过（20:29）
- **关联功能**: 几何运算（待确认 414）

### 20:30 - 改曝光图跟着变、曝光拖动条
- **修改文件**: `03相机/acq/include/gw/acq/SimCameras.h`, `03相机/acq/src/SimCameras.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/Dialogs.h`, `10应用/app/src/Dialogs.cpp`, `tests/acq/tst_sim_camera.cpp`, `tests/app/tst_ui_proto.cpp`, `docs/操作卡/img/`（重截）, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: 调机时改了图像源的曝光、增益，隔 100 毫秒自动再抓一帧（模拟相机重出上一帧的内容、只重算亮度，钉着的还是那一件；认不出钉着的是相机最近出的那一帧时不抓、提示去点〔抓一帧〕）；曝光数字框下面加对数刻度的拖动条；生产画面停止后再启动清掉图块上上一轮的图；新建方案小框工位名框里回车跳到下一格。独立评审第二轮 3 条必须改都改了，没改的记在待确认 422。tst_ui_proto 10 条，tst_sim_camera 加 repeatNext，Release 全量 54 组全过
- **关联功能**: 调机画面图像源、生产画面、模拟相机（待确认 418 ~ 422）

### 20:25 - 找线评审修复合入最新 main
- **修改文件**: `DEVLOG.md`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: main（f756e38：蓝膜、标定页）合进 claude/line-consensus-merge；代码自动合上（SetupView.cpp、tst_ui_setup.cpp 两边改的不是同一处），开发记录、进度、待确认三个文档两边都在末尾加，按时间排好都留（待确认 356 和蓝膜的 360 起不重号）；Release 重新编译跑用例后把 main 快进过来
- **关联功能**: 分支合并

### 20:16 - 操作卡补七个工具的截图
- **修改文件**: `docs/操作卡/7-量尺寸.md`, `docs/操作卡/9-查外观.md`, `docs/操作卡/img/`（c7_08 ~ c7_10、c9_08 ~ c9_12）, `tests/app/tst_ui_cards.cpp`, `docs/15-补工具第二批.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 卡 7 的找角点、多边间距、多点拟合和卡 9 的边缘缺陷、颜色、字符核对、划痕从一段文字改成带截图的步骤；用例照着点并截图（颜色等三个用自己画的彩色图）。tst_ui_cards 11 条全过。
- **关联功能**: 操作卡

### 20:15 - 合入最新 main
- **修改文件**: `01视觉内核/core/include/gw/core/Geometry.h`, `10应用/app/src/ImageCanvas.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 蓝膜、标定页的分支合入 main（读码、字符识别、方案跟着软件目录走）；冲突 5 处两边都留，Graphic::bWarn 留一个
- **关联功能**: 分支合并

### 20:13 - 颜色等三个工具的界面用例
- **修改文件**: `tests/app/tst_ui_toolbox.cpp`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: 加 colorPrintScratchOnOwnImage：自己画一张彩色图当图像源，从界面验颜色（记下颜色、占比、撤销）、字符核对（记下好件、相似度、偏位）、划痕（条数、长度）。tst_ui_toolbox 12 条全过。
- **关联功能**: 检测工具的界面用例

### 20:10 - 新工具的操作卡和界面用例
- **修改文件**: `docs/操作卡/7-量尺寸.md`, `docs/操作卡/8-先处理图再量.md`, `docs/操作卡/9-查外观.md`, `docs/操作卡/README.md`, `docs/操作卡/img/`（c7、c8、c9 新截，c1 ~ c3、c5、c6 重截）, `tests/app/tst_ui_cards.cpp`, `tests/app/tst_ui_p6a.cpp`, `06检测工具/tools/src/FlawTools.cpp`, `docs/14-补工具第一批.md`, `docs/15-补工具第二批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 三张新操作卡覆盖两批 13 个工具（卡 7 量尺寸、卡 8 先处理图再量、卡 9 查外观），用例照卡一步步点并截图；旧卡的截图按新的工具库重截；帮助框用例的卡数改成 10；边缘缺陷缺省角度改成 0°。Release 全部编译、全量 59 组全过；之后卡 8 的用例加了缩区域那一步，操作卡、帮助框、工具库、第二批工具四组又单跑全过
- **关联功能**: 操作卡、检测工具（待确认 413）

### 19:50 - 原型补界面评审修改
- **修改文件**: `10应用/app/src/Dialogs.h`, `10应用/app/src/Dialogs.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ImageCanvas.cpp`, `tests/app/tst_ui_proto.cpp`, `tests/app/tst_ui_p3.cpp`, `tests/core/tst_model.cpp`, `docs/操作卡/1-单拍单件.md`, `docs/操作卡/img/`（38 张重截）, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 独立评审 2 条必须改、13 条建议改，2 条必须改都改了，建议改的改了 10 条（其中 2 条只改了一部分）、3 条没改：停线后没出过结果的图块写先复位（原来叫人点启动，会被拦）；「工位数」敲完才算数（原来敲到一半就删行）；取图失败的图块写没检成和原因、字长了折行；工位名空着说是第几个；删掉被共用的行时共用关系接着跟；工位表 Tab 顺序、滚动区、排队的〔删〕按记号找行；钉图条认〔实时〕；几处文字。改滚动区时小框开着加的行不显示，查出来改掉并加了断言。操作卡截图照新界面重截。tst_ui_proto 9 条，Release 全量 54 组全过
- **关联功能**: 调机画面、生产画面、新建方案（待确认 415 ~ 417）

### 19:45 - 找线两种取法干扰图对照；评审修三处
- **修改文件**: `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `10应用/app/src/SetupView.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: Release 全部目标编过；用例加 lineConsensusNoisy：散斑、磨砂纹理、划痕、平行反光带、低对比共 9 组干扰图（每组 40 张，固定种子），“最强”和“最成线的”的偏差、偏超 1 px 的张数、耗时都打出来，“最成线的”按界限判；MeasureTools.cpp 改三处：最低得分去掉 0.05 的下限（100 把卡尺、最少边点 3 时原来被抬成 5 把，别的取法够数它却报没找到）；线长不是正的明确报（方案文件被手改时测量线会倒过来、极性反）；注释和「取哪条边」的悬停说明更正“找对得上最多的线”的说法（HALCON 是对得上够最低得分就采用），悬停说明加一句知道极性就设上；待确认加 356（有划痕的图上还有 0 ~ 4% 定歪，要不要再加一层挑线）；SetupView 的“按条件显示”改成连着判断：条件里看的那个参数自己的行藏着时这一行也藏（找线两条边模式下「成线容差」不再露着，一条线模式下内边的「亮到几成」不再露着），tst_ui_setup 的 lineConsensusTolRow 加这两处检查（先看到不过再改），撤销合并窗口放宽到 3 秒（原来 300 ms，机器忙时会偶发不过）；lineConsensus 加：一把卡尺上两条边都在容差内只出一个点、卡尺互相叠着位置不变、最少边点设得小、线长是负的
- **关联功能**: 检测工具 找线（待确认 353、356）

### 19:38 - 第二批补的工具评审后改
- **修改文件**: `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `06检测工具/tools/src/CompareTools.cpp`, `06检测工具/tools/src/FlawTools.cpp`, `06检测工具/tools/src/FitTool.cpp`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/src/DistanceTool.cpp`, `06检测工具/tools/src/ImageTools.h`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_batch2_tools.cpp`, `tests/tools/tst_fit_tool.cpp`, `docs/15-补工具第二批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 独立评审 12 条里改了 10 条：圆环展开的起始角算进跟随的角度；一图多件时圆环展开排在定位前面明确报；展开图上的定位位姿不当成件的位姿；隔着圆环展开取别的工具的点线位姿明确报（`sameImageSpace`）；摆正裁图补半个像素；字符核对的几处保护；边缘缺陷出图的卡尺不断开缺陷；划痕平滑下限；没跑过的新工具画哪张图上的东西。改完 Release 全部编译、全量 59 组全过（Debug 没跑）
- **关联功能**: 检测工具 第二批补的工具（待确认 412）

### 19:35 - 对照原型补界面
- **修改文件**: `01视觉内核/core/include/gw/core/ModelEdit.h`, `01视觉内核/core/src/ModelEdit.cpp`, `10应用/app/src/Dialogs.h`, `10应用/app/src/Dialogs.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.h`, `10应用/app/src/ProductionView.cpp`, `tests/core/tst_model.cpp`, `tests/app/tst_ui_proto.cpp`（新）, `tests/app/tst_ui_p3.cpp`, `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: 把 `prototype/guanwei-prototype.html` 和软件逐项对了一遍，原型有而软件缺或弱的 7 处补了 6 处：新建方案小框加工位表（工位名每行能改，相机选自己的或和前面的工位共用，能加行删行；内核 `NewStationSpec::nShareWith`）；调机图上方那条写“调机图（钉住）”、一图多件在第几件上调、右边“工位 › 拍照位 · 品种”；步骤条每一步的悬停说明写自己的状态和提示；右栏写参数归「方案」还是「品种」；新建品种小框写出品种号；生产画面没启动时图块写“未启动：点右上〔启动〕”、右栏底下一句谁来触发。曝光拖动条没补。新用例 tst_ui_proto 7 条全过；Release 全量 54 组 53 组过，tst_halcon_tools 和用时有关的用例时过时不过（这个分支没动检测工具）
- **关联功能**: 调机画面、生产画面、新建方案（待确认 410b ~ 414b）

### 19:22 - 加第二批七个工具
- **修改文件**: `06检测工具/tools/src/FlawTools.h`, `06检测工具/tools/src/FlawTools.cpp`, `06检测工具/tools/src/CompareTools.h`, `06检测工具/tools/src/CompareTools.cpp`, `06检测工具/tools/src/FitTool.h`, `06检测工具/tools/src/FitTool.cpp`, `06检测工具/tools/src/ImageTools.h`, `06检测工具/tools/src/ImageTools.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/src/Follow.cpp`, `01视觉内核/core/src/ShotResult.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ToolLibrary.cpp`, `tests/tools/tst_batch2_tools.cpp`, `tests/tools/tst_fit_tool.cpp`, `tests/tools/tst_geometry_tool.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_toolbox.cpp`, `docs/15-补工具第二批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 第二批补的工具：边缘缺陷、划痕（FlawTools）、模板比对、字符核对（CompareTools）、多点拟合（FitTool，不要 HALCON）、清晰度、圆环展开（ImageTools）。圆环展开后面的工具在展开后的图上做：内核加 `ToolRun::nSpaceId`、`toolProducesImage` / `toolReshapesImage` / `imageSpaceAfter`，跟随规则到圆环展开就清掉，结果图形只画原图里量的；调机画面按显示的图画、新工具摆在它看到的图中间；工具列表显示第一个算出来了的项；工具库加七个图标。Release 全部编译、全量 59 组全过（Debug 没跑）
- **关联功能**: 检测工具 第二批补的工具（待确认 404 ~ 411）

### 19:20 - 标定页评审修正
- **修改文件**: `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppControllerCalib.cpp`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupViewCalib.cpp`, `01视觉内核/core/include/gw/core/BlueFilm.h`, `01视觉内核/core/src/BlueFilm.cpp`, `01视觉内核/core/include/gw/core/BoardCalib.h`, `01视觉内核/core/src/BoardCalib.cpp`, `01视觉内核/core/src/Executor.cpp`, `06检测工具/tools/include/gw/tools/BoardFinder.h`, `06检测工具/tools/src/BoardFinder.cpp`, `tests/core/tst_executor.cpp`, `tests/core/tst_bluefilm.cpp`, `tests/tools/tst_board_calib.cpp`, `tests/app/tst_ui_calib.cpp`, `tests/app/tst_ui_p5.cpp`, `docs/待确认.md`, `docs/09-P5-蓝膜.md`, `docs/操作卡/7-蓝膜取料.md`, `docs/进度.md`
- **修改类型**: 修复
- **修改内容**: 标定页的改动不再重开相机；相机的像素当量对单相机拍照位生效；标定板结果加四道把关（交错排的板不再标出错的数）；Mark 模板过期状态和回码
- **关联功能**: 标定

### 18:45 - 标定单独一页
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/Model.cpp`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/src/ModelEdit.cpp`, `01视觉内核/core/src/ProjectStore.cpp`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/include/gw/core/BoardCalib.h`, `01视觉内核/core/src/BoardCalib.cpp`, `06检测工具/tools/include/gw/tools/BoardFinder.h`, `06检测工具/tools/src/BoardFinder.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppControllerCalib.cpp`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupViewCalib.cpp`, `10应用/app/src/SetupViewFilm.cpp`, `tests/tools/tst_board_calib.cpp`, `tests/app/tst_ui_calib.cpp`, `tests/app/tst_ui_p5.cpp`, `tests/app/tst_alignsim_film.cpp`, `tests/core/tst_bluefilm.cpp`, `tests/core/tst_executor.cpp`, `docs/09-P5-蓝膜.md`, `docs/01-结构与数据.md`, `docs/待确认.md`, `docs/进度.md`, `docs/操作卡/7-蓝膜取料.md`, `docs/操作卡/img/*.png`
- **修改类型**: 新增
- **修改内容**: 调机左栏加〔标定〕页：标定 Mark 的模板在页上训练、存在相机下面，不进拍照位的工具列表；标定板（棋盘格、圆点）手动标定出 X、Y 像素当量和残差
- **关联功能**: 标定、P5 蓝膜

### 17:27 - 第一批补的工具评审后改
- **修改文件**: `06检测工具/tools/src/ColorTool.cpp`, `06检测工具/tools/src/CalcTool.cpp`, `06检测工具/tools/src/FindTools.cpp`, `06检测工具/tools/src/Builtin.cpp`, `01视觉内核/core/src/Executor.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/ToolLibrary.cpp`, `tests/tools/tst_calc_tool.cpp`, `tests/tools/tst_find_tools.cpp`, `tests/tools/tst_image_tools.cpp`, `tests/app/tst_ui_toolbox.cpp`, `docs/14-补工具第一批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修改
- **修改内容**: 独立评审 16 条里改了 12 条：训练图存原图、色相范围绕回去时夹界、算式限长限深、除以 0 和负数开方当场报、分段时变量计算最后跑、一图多件时图像预处理排在定位后面明确报、历史不留处理后的图、找矩形对边同一条边报没找到、平滑太大用本工具的叫法报、步骤条“相机”跟着图像预处理变红、选中图像源显示原图、栏底说明按最长的定高；各条补用例。改完 Release 全部编译、全量 57 组全过（Debug 没跑）
- **关联功能**: 检测工具 第一批补的工具（待确认 403）

### 17:05 - 加图像预处理、颜色工具
- **修改文件**: `06检测工具/tools/src/PreprocessTool.h`, `06检测工具/tools/src/PreprocessTool.cpp`, `06检测工具/tools/src/ColorTool.h`, `06检测工具/tools/src/ColorTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ToolLibrary.cpp`, `10应用/app/src/Theme.cpp`, `tests/tools/tst_image_tools.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_toolbox.cpp`, `docs/14-补工具第一批.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 第一批补的工具后两个。图像预处理最多叠三步，排在它后面的工具用处理后的图直到下一个图像源（内核加 `ToolResult::optImage`、`ToolContext::pOriginalImages`、`imagesAfter`），调机画面的显示和按钮跟着用处理后的图；颜色工具在彩色图上量区域颜色、记颜色、出颜色占比和颜色差；工具库多一类“图像处理”、行距收紧；docs/14 写六个工具的用法
- **关联功能**: 检测工具 第一批补的工具（待确认 398 ~ 402）

### 16:50 - 加找角点、找矩形、多边间距、变量计算
- **修改文件**: `06检测工具/tools/src/FindTools.h`, `06检测工具/tools/src/FindTools.cpp`, `06检测工具/tools/src/PitchTool.h`, `06检测工具/tools/src/PitchTool.cpp`, `06检测工具/tools/src/CalcTool.h`, `06检测工具/tools/src/CalcTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/Tool.cpp`, `01视觉内核/core/src/ModelEdit.cpp`, `08上位机接口/host/src/GwHost.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/ToolLibrary.cpp`, `tests/tools/tst_find_tools.cpp`, `tests/tools/tst_calc_tool.cpp`, `tests/tools/tst_geometry_tool.cpp`, `tests/tools/CMakeLists.txt`, `tests/core/tst_model.cpp`, `tests/app/tst_ui_toolbox.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 第一批补的工具前四个。找角点、找矩形在一个斜框里用找线找边再求交点；多边间距一把卡尺量整排亮条 / 暗条的个数、宽度、间距；变量计算选前面工具的输出项做加减乘除、平均、最大最小、自己写算式（新参数种类“选输出项”）；工具库图标、步骤条分类、几何运算可选类型跟着加。新用例 tst_find_tools、tst_calc_tool，相关 6 组 Release 单跑全过，其余用例没跑
- **关联功能**: 检测工具 第一批补的工具（待确认 392b ~ 396b、397）

### 15:55 - 工具库按分类重排
- **修改文件**: `10应用/app/src/ToolLibrary.h`, `10应用/app/src/ToolLibrary.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/Theme.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/CMakeLists.txt`, `01视觉内核/core/include/gw/core/ToolRegistry.h`, `06检测工具/tools/src/Builtin.cpp`, `tests/app/tst_ui_toolbox.cpp`, `tests/app/CMakeLists.txt`, `docs/03-P1-单拍单件.md`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 工具库从左栏底下两列挤在一起的按钮，改成左栏和图之间单独一栏：按分类分块（七类）、一个工具一行（代码画的图标 + 名字）、分类和整栏都能收起、栏底说明跟着鼠标换；工具登记加分类；新用例 tst_ui_toolbox（Release 真窗口单跑 6 条全过，截图核对）；其余用例没跑
- **关联功能**: 调机画面 工具库（待确认 390b、391b）

### 13:10 - 找线“最成线的”合进 main
- **修改文件**: `tests/app/tst_ui_setup.cpp`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: claude/line-consensus 的两个提交压成一个（4352d2d）合进本地 main（快进，没推送）；编译全部目标，Debug 全量 53 组全过；界面用例加 lineConsensusTolRow：「成线容差」只在「取哪条边」选了“最成线的”时出现（无界面、真窗口各跑一遍都过）；进度那一行改成实际情况
- **关联功能**: 检测工具 找线（待确认 353）

### 12:35 - P5 蓝膜评审修正
- **修改文件**: `01视觉内核/core/include/gw/core/BlueFilm.h`, `01视觉内核/core/src/BlueFilm.cpp`, `04通信/comm/src/PlcAgent.cpp`, `08上位机接口/host/src/GwHost.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ArrayMapView.cpp`, `tests/core/tst_bluefilm.cpp`, `tests/app/tst_ui_p5.cpp`, `docs/09-P5-蓝膜.md`, `docs/待确认.md`, `docs/进度.md`, `docs/操作卡/7-蓝膜取料.md`, `docs/操作卡/img/p5_*.png`
- **修改类型**: 修复
- **修改内容**: 按独立评审改：片记指纹，标定、吸嘴偏移、阵列尺寸改过就不接着给旧坐标；贴边留一个半间距；落盘文件恢复后重写、缺行不接、写不进作废；蓝膜回复区总写满 4 个双字；列多了不数行列；结果文件和阵列图提速；存标定看 PLC 时限
- **关联功能**: P5 蓝膜

### 12:10 - P5 蓝膜
- **修改文件**: `01视觉内核/core/include/gw/core/BlueFilm.h`, `01视觉内核/core/src/BlueFilm.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/Model.cpp`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/src/ModelEdit.cpp`, `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/src/PlcSettings.cpp`, `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/src/ShotResult.cpp`, `01视觉内核/core/include/gw/core/Geometry.h`, `03相机/acq/include/gw/acq/FilmSim.h`, `03相机/acq/src/FilmSim.cpp`, `03相机/acq/src/SimCameras.cpp`, `03相机/acq/src/Synth.cpp`, `04通信/comm/include/gw/comm/PlcAgent.h`, `04通信/comm/src/PlcAgent.cpp`, `08上位机接口/host/include/gw_host.h`, `08上位机接口/host/src/GwHost.cpp`, `08上位机接口/host/csharp/GuanweiHost.cs`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppControllerFilm.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupViewFilm.cpp`, `10应用/app/src/ArrayMapView.h`, `10应用/app/src/ArrayMapView.cpp`, `10应用/app/src/ProductionView.h`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ImageCanvas.cpp`, `tests/core/tst_bluefilm.cpp`, `tests/core/tst_executor.cpp`, `tests/comm/tst_plc_agent.cpp`, `tests/acq/tst_sim_camera.cpp`, `tests/acq/tst_synth.cpp`, `tests/app/tst_ui_p5.cpp`, `tests/app/tst_alignsim_film.cpp`, 各 `CMakeLists.txt`, `docs/00-开发计划.md`, `docs/09-P5-蓝膜.md`, `docs/13-P6-上位机接口.md`, `docs/操作卡/7-蓝膜取料.md`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 新增
- **修改内容**: 蓝膜对位取料：PLC 触发九点平移标定（调机、生产都能做）、吸嘴偏移手填；拍阵列三个角（可选第四个角核对）定整个阵列，推每颗吸嘴轴位；取下一颗 / 取失败、断电续取、整片结果文件；生产画面阵列图、钉图选角、标定页；上位机接口拍角和取整片阵列表；蓝膜模拟相机；AlignSim 联调脚本 `观微_蓝膜.lua`（在 AlignSim 仓库）
- **关联功能**: P5 蓝膜、PLC 握手、上位机接口

### 12:00 - 找线“最成线的”取边
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 新增
- **修改内容**: 找线「取哪条边」加“最成线的”（HALCON 二维测量模型取边点，再走原来的拟合），加「成线容差」；云端写的补丁在本机编译、跑用例：一次编过，三处照文档写的假设都对；测量模型的线两头各多伸一个卡尺半宽，测量矩形中心和卡尺中心对齐；用例加边点位置、卡尺宽度 1、两把卡尺、耗时对照；tst_halcon_tools 54 条、tst_inspect_tools 16 条全过（Debug）
- **关联功能**: 检测工具 找线（待确认 353 ~ 355）

### 11:45 - 提交前钩子认工作区
- **修改文件**: `00工程底座/githooks/pre-commit`, `docs/进度.md`, `DEVLOG.md`
- **修改类型**: 修复
- **修改内容**: 暂存清单不再写死 `.git/gw_staged_list`，改放 `git rev-parse --git-dir` 给的目录（工作区的 `.git` 是文件）；清单写不出来就拦下提交，不再没检查就放行
- **关联功能**: 提交前格式检查

### 11:40 - 读码、字符识别合回 main
- **修改文件**: `06检测工具/tools/src/Builtin.cpp`, `tests/app/CMakeLists.txt`, `tests/core/tst_executor.cpp`, `docs/待确认.md`, `docs/进度.md`, `DEVLOG.md`；排版：`01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/ShotResult.cpp`, `05存储/store/src/ImageSaver.cpp`, `05存储/store/src/RecordDb.cpp`, `06检测工具/tools/src/CodeTool.cpp`, `06检测工具/tools/src/OcrTool.cpp`, `10应用/app/src/SetupView.cpp`
- **修改类型**: 修改
- **修改内容**: claude/p6b-code 合上 main（先 101ef89、再 1102b13），冲突两边都留；读码、字符识别的待确认 321~329 和 main 的 321、322 重号，main 又用了 342、343，改成 344~352；Debug 全量 53 组全过
- **关联功能**: P6b 检测工具 G5、G8

### 11:10 - 数据根跟着软件目录走
- **修改文件**: `01视觉内核/core/include/gw/core/Paths.h`, `01视觉内核/core/src/Paths.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/main.cpp`, `10应用/cli/src/RunCommand.cpp`, `08上位机接口/host/include/gw_host.h`, `08上位机接口/host/src/GwHost.cpp`, `08上位机接口/host/csharp/GuanweiHost.cs`, `00工程底座/installer/guanwei.iss`, `00工程底座/installer/build_installer.sh`, `tests/app/tst_ui_welcome.cpp`, docs
- **修改类型**: 修改
- **修改内容**: 数据根缺省改成程序目录（记录、日志、存图、用户、方案都在它下面），去掉 `--projects`；上位机接口库缺省 gw_host.dll 所在目录；老 `%ProgramData%\Guanwei` 的方案、用户、records 开机复制过来（只搬一次、不盖同名、老的不删，日志和存图不搬）；安装包不再用 ProgramData
- **关联功能**: 数据存放、免安装拷贝

### 10:40 - 方案跟着软件目录走
- **修改文件**: `01视觉内核/core/include/gw/core/Paths.h`, `01视觉内核/core/src/Paths.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/main.cpp`, `00工程底座/installer/guanwei.iss`, `tests/app/tst_ui_welcome.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/app/tst_ui_project_switch.cpp`, docs
- **修改类型**: 修改
- **修改内容**: 方案根改为 `<程序目录>/projects`（`--projects` 可改），app-state.json 放程序目录、上次方案记相对路径；老 `<数据根>/projects` 的方案开机复制过来（只搬一次、不盖同名、老的不删）；安装包改装 C:\Guanwei、程序目录可写
- **关联功能**: 方案存放、免安装拷贝

### 10:10 - 深度学习收 ONNX 包
- **修改文件**: `00工程底座/cmake/GwDependencies.cmake`, `00工程底座/cmake/GwHelpers.cmake`, `00工程底座/installer/build_installer.sh`, `06检测工具/tools/CMakeLists.txt`, `06检测工具/tools/src/OrtRunner.h`, `06检测工具/tools/src/OrtRunner.cpp`, `06检测工具/tools/src/DlTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_dl_tool.cpp`, `tests/tools/tst_dl_nogpu.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_inspect.cpp`, `docs/环境.md`, docs
- **修改类型**: 新增
- **修改内容**: 加 ONNX Runtime（可选、延迟加载、版本核对）；深度学习工具收 ONNX 分类、目标检测（YOLO）、缺陷分割，CUDA 不行自动退 CPU；安装包带 ORT 的 DLL
- **关联功能**: 深度学习

### 04:50 - 深度学习预热
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `06检测工具/tools/src/DlTool.h`, `06检测工具/tools/src/DlTool.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `tests/core/TestTools.h`, `tests/core/tst_runner.cpp`, `tests/tools/tst_dl_tool.cpp`, `tests/app/tst_ui_warmup.cpp`, `tests/app/CMakeLists.txt`, docs
- **修改类型**: 新增
- **修改内容**: 工具预热接口；开始生产、生产中 PLC 换品种先在工位工作线程里预热（深度学习载模型、空跑一次），失败或超时报警、拦开始或不换品种
- **关联功能**: 深度学习、生产、PLC 换品种

### 03:50 - 合入 p6b、读码和字符识别能拖区域
- **修改文件**: `06检测工具/tools/src/Builtin.cpp`, `10应用/app/src/AppController.cpp`, `tests/app/tst_ui_inspect.cpp`, `tests/app/CMakeLists.txt`, `tests/tools/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 合入 claude/p6b（dba83cb），工具登记和 CMake 两边都留；读码、字符识别的待确认改成 321~329；两个工具进步骤条“测量”，界面用例补拖区域
- **关联功能**: P6b 检测工具 G5、G8

### 03:20 - P6b 评审修正
- **修改文件**: `06检测工具/tools/src/DlTool.cpp`, `06检测工具/tools/src/InspectTools.cpp`, `06检测工具/tools/src/GlueTool.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/Dialogs.cpp`, `tests/tools/tst_dl_tool.cpp`, `tests/tools/tst_inspect_tools.cpp`, `tests/app/tst_ui_inspect.cpp`, docs
- **修改类型**: 修复
- **修改内容**: 按独立评审改 13 条：模型按权重哈希认、拖角掩模不动、定位没找到时按钮报失败、补洞限在区域里、圆形能拖小、定灰度查灰度差、宽高按游程端点量、临时文件并发、异常分数缺失报错、闭合胶路断胶长度、量已知尺寸按段相机、画胶路能平移、悬停说明
- **关联功能**: P6b 检测工具

### 02:45 - P6b G10 操作卡和验收
- **修改文件**: `docs/操作卡/5-斑点查孔.md`, `docs/操作卡/6-点胶.md`, `docs/操作卡/README.md`, `docs/操作卡/img/c5_*.png`, `docs/操作卡/img/c6_*.png`, `tests/app/tst_ui_cards.cpp`, `tests/app/tst_ui_p6a.cpp`, `tests/tools/tst_inspect_tools.cpp`, docs
- **修改类型**: 新增
- **修改内容**: 操作卡 5 斑点查孔、卡 6 点胶（照卡点一遍的用例和截图）；一图多件逐件跑的验收用例
- **关联功能**: P6b 检测工具、操作卡

### 02:30 - P6b G8 字符识别
- **修改文件**: `06检测工具/tools/src/OcrTool.h`, `06检测工具/tools/src/OcrTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Geometry.h`, `10应用/app/src/ImageCanvas.cpp`, `05存储/store/src/ImageSaver.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `tests/tools/tst_ocr_tool.cpp`, `tests/tools/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 字符识别工具（自带字库、Deep OCR、自己训字库，转正再认、核对等于 / 格式）；结果图形加“要提醒”画黄；读到的字进 PLC 码内容下拉和检查项表
- **关联功能**: P6b 检测工具 G8

### 02:20 - P6b G9 深度学习
- **修改文件**: `06检测工具/tools/src/DlTool.h`, `06检测工具/tools/src/DlTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/CMakeLists.txt`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_dl_tool.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_inspect.cpp`, docs
- **修改类型**: 新增
- **修改内容**: 深度学习工具（读模型包、选设备、TensorRT 包限制、预处理推理、分类 / 异常检测 / 缺陷分割出项、存图给标注）；调机里导入模型包、存图选目录
- **关联功能**: P6b 检测工具

### 01:45 - P6b G7 点胶检测
- **修改文件**: `01视觉内核/core/include/gw/core/GluePath.h`, `01视觉内核/core/src/GluePath.cpp`, `06检测工具/tools/src/GlueTool.h`, `06检测工具/tools/src/GlueTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/ImageCanvas.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_inspect_tools.cpp`, `tests/app/tst_ui_inspect.cpp`, CMake, docs
- **修改类型**: 新增
- **修改内容**: 点胶检测工具（胶路折线加圆弧、等间距卡尺量胶宽、偏位、断胶、超限，沿胶自动描）；画布画胶路、拖点
- **关联功能**: P6b 检测工具

### 01:40 - P6b G5 读码
- **修改文件**: `06检测工具/tools/src/CodeTool.h`, `06检测工具/tools/src/CodeTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/BasicTools.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/src/ShotResult.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/src/ModelEdit.cpp`, `05存储/store/include/gw/store/RecordDb.h`, `05存储/store/src/RecordDb.cpp`, `05存储/store/src/ImageSaver.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, CMake, `tests/tools/CodeSynth.*`, `tests/tools/tst_code_tool.cpp`, `tests/store/tst_store.cpp`, `tests/comm/tst_plc_codec.cpp`, `tests/core/tst_model.cpp`, `tests/core/tst_executor.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/app/tst_hik_multi.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 读码工具（六种码、跟随定位、核对内容、按这张学、反色一维码）；工具结果加读到的文字，进检查项表、记录库码列、CSV、存图名、PLC 结果区码内容（ASCII）；用例的合成 QR / DM / Code 128 编码器；修两个老用例取临时副本指针的问题
- **关联功能**: P6b 检测工具 G5

### 01:15 - P6b G6 量已知尺寸算比例
- **修改文件**: `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/Dialogs.cpp`, `10应用/app/src/Dialogs.h`, `10应用/app/src/SetupView.cpp`, `06检测工具/tools/src/Builtin.cpp`, `tests/app/tst_ui_inspect.cpp`, docs
- **修改类型**: 新增
- **修改内容**: 品种标定、相机像素当量旁加〔量已知尺寸算〕小框；工具库去掉像素转物理
- **关联功能**: P6b 检测工具、标定

### 01:00 - P6b G4 几何运算
- **修改文件**: `06检测工具/tools/src/GeometryTool.h`, `06检测工具/tools/src/GeometryTool.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/CMakeLists.txt`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_geometry_tool.cpp`, `tests/tools/tst_inspect_tools.cpp`, `tests/tools/CMakeLists.txt`, `tests/app/tst_ui_inspect.cpp`, docs
- **修改类型**: 新增
- **修改内容**: 几何运算工具（点点距、点线距、夹角、交点、两线距离、圆心距，标定按毫米算准，可接几何运算）
- **关联功能**: P6b 检测工具

### 00:50 - P6b G3 浓淡检测
- **修改文件**: `06检测工具/tools/src/InspectTools.h`, `06检测工具/tools/src/InspectTools.cpp`, `06检测工具/tools/src/Builtin.cpp`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_inspect_tools.cpp`, `tests/app/tst_ui_inspect.cpp`, `docs/12-P6b-检测工具.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 浓淡检测工具（平均灰度、标准差、最低最高、亮暗占比、记下好件和好件差）；规格问题 14 记下用户答复
- **关联功能**: P6b 检测工具

### 00:45 - P6b G2 斑点
- **修改文件**: `06检测工具/tools/src/InspectTools.h`, `06检测工具/tools/src/InspectTools.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/src/JudgeSendTools.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/ImageCanvas.h`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_inspect_tools.cpp`, `tests/app/tst_ui_inspect.cpp`, `tests/core/TestTools.h`, `tests/core/tst_executor.cpp`, CMake, docs
- **修改类型**: 新增
- **修改内容**: 斑点工具（三种分法、筛选、按这张定灰度）；面积单位 px² 有标定换 mm²；调机画面区域（矩形可转、圆、圆环）在图上拖、掩模页画笔，画笔一行抽成共用
- **关联功能**: P6b 检测工具

### 00:20 - P6b G1 区域和几何结果
- **修改文件**: `01视觉内核/core/include/gw/core/Region.h`, `01视觉内核/core/src/Region.cpp`, `01视觉内核/core/include/gw/core/Geometry.h`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/Executor.cpp`, `06检测工具/tools/src/RegionSupport.h`, `06检测工具/tools/src/RegionSupport.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, CMake, `tests/core/tst_region.cpp`, `tests/tools/tst_inspect_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 检测区域（矩形可转、圆、圆环、掩模跟着区域走）和转 HALCON 区域；工具结果加点、线、圆几何结果，已有四个工具填上
- **关联功能**: P6b 检测工具

### 00:05 - P6b 检测工具规格
- **修改文件**: `docs/12-P6b-检测工具.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 斑点、浓淡、几何运算、读码、量已知尺寸算、点胶、字符识别、深度学习的规格，用户照倾向定，分 G1~G10
- **关联功能**: P6b 检测工具
### 01:20 - 上位机接口库本机编过
- **修改文件**: `08上位机接口/host/src/GwHost.cpp`, `08上位机接口/host/include/gw_host.h`, `tests/host/tst_host.cpp`, `tests/core/tst_executor.cpp`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: C 接口补 using gw::host::guarded 修编译错；tst_host 相机 id 以结构 JSON 为准；tst_executor runOf 不再返回副本里的指针；clang-format
- **关联功能**: P6 上位机接口

## [2026-11-25]

### 23:55 - 生产画面实机显示修正
- **修改文件**: `10应用/app/src/Theme.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/ImageCanvas.h`, `tests/app/tst_ui_segments.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修复
- **修改内容**: 表头、行名、页签、滚动条、悬停说明给深色样式（Windows 自带样式画浅底配浅色字看不清）；测量表每行行名自己的悬停说明；检查项表不要行号、项名列占剩余宽度、不出横向滚动条；图上字块后写的避开先写的（相机图左上角 OK 和测距标注叠在一起）
- **关联功能**: 生产画面、四相机 AA 边距现场

### 23:37 - 欢迎页能打开已有方案
- **修改文件**: `10应用/app/src/MainWindow.cpp`, `10应用/app/src/MainWindow.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/main.cpp`, `tests/app/tst_ui_welcome.cpp`, `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 没有方案时欢迎页列出 projects 下的方案，一个方案一个按钮点了打开；打不开、上次的方案找不到时原因红字一直写在欢迎页上；新加用例 tst_ui_welcome
- **关联功能**: 主窗口、现场试点

### 23:24 - 安装包带上方案，打开就是它
- **修改文件**: `00工程底座/installer/build_installer.sh`, `00工程底座/installer/guanwei.iss`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 加可选 GW_BUNDLE_PROJECT，方案装进 %ProgramData%\Guanwei\projects（已有同名不装、卸载不删），没记上次方案时写 app-state.json 记成它；带 HALCON 自检的数据根改到暂存外，不再把 GuanweiData 打进包；编出 观微安装_2026.11.1_带HALCON_带方案.exe
- **关联功能**: P6a 安装包、现场试点

### 23:14 - 现场测试包带上 HALCON
- **修改文件**: `00工程底座/installer/build_installer.sh`, `00工程底座/installer/guanwei.iss`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 打包脚本加可选 GW_BUNDLE_HALCON，只拷 halcon.dll、halconcpp.dll 进暂存并在干净环境自检；给了时安装包名加“_带HALCON”、最后一页提示改写；许可文件、海康的东西仍拦住不进包；编出 观微安装_2026.11.1_带HALCON.exe 换进现场测试包
- **关联功能**: P6a 安装包、现场试点

### 23:04 - 编出安装包、现场测试包
- **修改文件**: `00工程底座/installer/build_installer.sh`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 调 ISCC 时关掉 Git Bash 的参数改写（原来报“只能给一个脚本文件名”）；用课程文件夹的 ISCC 6.7.3 编出 观微安装_2026.11.1.exe，连同四相机方案、现场测试说明放到仓库外的现场测试包
- **关联功能**: P6a 安装包、现场试点

### 23:02 - 测量表转过来、位置 OK/NG、图上标距离
- **修改文件**: `10应用/app/src/ProductionView.*`, `10应用/app/src/ImageCanvas.cpp`, `01视觉内核/core/src/ShotResult.cpp`, `tests/app/tst_ui_segments.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 测量值和 CPK 表每项一列；分段拍照位每块图上方写相机名和 OK/NG；结果图形给测量工具标出量的值（字带深色底）
- **关联功能**: 生产画面

### 18:58 - 生产画面加测量值和 CPK 表
- **修改文件**: `10应用/app/src/ProductionView.cpp`, `10应用/app/src/ProductionView.h`, `tests/app/tst_ui_segments.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 生产画面相机图下方加一张表，每项本件值、上下限、结论和最近 N 件的件数、均值、标准差、CPK，每拍刷新
- **关联功能**: 四相机 AA 边距（用户要生产时同时看 CPK 和实测值）

### 18:00 - 本机搭四相机方案跑起来
- **修改文件**: `tests/tools/tst_gap_real.cpp`
- **修改类型**: 修改
- **修改内容**: fourCameras 加 GW_GAP_AUTOSTART（方案勾上开机自动开始生产）；用它在本机数据根建“四相机AA边距”方案并用真软件打开，模拟生产全 OK（取图 29 ms、检测约 70 ms）
- **关联功能**: 四相机 AA 边距

### 16:08 - 结果区逐行定评审修正
- **修改文件**: `01视觉内核/core/`（PlcMap）, `04通信/comm/`（PlcAgent）, `10应用/app/src/`（AppController、SetupView）, `tests/`（tst_plc_codec、tst_ui_plc）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 按独立评审改：没检成时逐行定的行清 0；+53 冲突；开始生产核对数据项；浮点默认不乘倍率；表格按签名重建、合并撤销、删对行；区重叠点名到行
- **关联功能**: 四相机 AA 边距 D2c

### 15:54 - 结果区逐行定（AA 边距 D2c）
- **修改文件**: `01视觉内核/core/`（Model、ModelJson、ModelEdit、PlcMap）, `04通信/comm/`（PlcAgent）, `10应用/app/src/`（AppController、SetupView）, `tests/`（tst_plc_codec、tst_model、tst_ui_plc、tst_ui_setup、tst_ui_p6a）, `docs/待确认.md`, `docs/进度.md`, `docs/11-四相机AA边距.md`
- **修改类型**: 新增
- **修改内容**: 拍照位可勾结果区逐行自己定：每行数据项、地址、类型、倍率、有无符号、字序；按行打包写 PLC；冲突标红、开始生产拦；PLC 页表格编辑
- **关联功能**: 四相机 AA 边距（docs/11 Q5a / Q5d）

### 14:51 - 操作卡和现场图走一遍（AA 边距 F 段）
- **修改文件**: `docs/操作卡/`（1~3 改步骤、重截图，新加 4-四相机边距.md、README）, `10应用/app/src/ProductionView.cpp`, `tests/app/tst_ui_segments.cpp`, `docs/11-四相机AA边距.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 操作卡按自带判定和发送结果改写、重截；新加四相机卡；现场图在真窗口里走一遍（截图在仓库外）；统计页签 CPK 列挪到项名后面
- **关联功能**: 四相机 AA 边距 F 段

### 14:44 - C/D/E 段评审修正
- **修改文件**: `01视觉内核/core/`（Cpk、PlcMap）, `05存储/store/`（RecordDb）, `10应用/app/src/`（AppController、ProductionView、SetupView）, `tests/`（tst_store、tst_ui_plc、tst_ui_p2）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 按独立评审改：CPK 补窗口不重复、按方案筛、跳过连拍、失败报警；记录库加方案名；手动发指令用现场码；已就绪、腔体号范围、超限几项开始前检查
- **关联功能**: 四相机 AA 边距 C/D/E

### 14:37 - PLC 握手区地址字序可改（AA 边距 D2b）
- **修改文件**: `01视觉内核/core/`（Model、ModelJson、PlcMap）, `04通信/comm/`（PlcAgent）, `10应用/app/src/`（AppController、SetupView）, `tests/`（tst_plc_codec、tst_plc_agent、tst_model、tst_ui_setup）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 工位握手区布局（偏移、序列号字数、字序）可改、校验；通讯和界面全部按布局；PLC 页可改地址、字序、恢复默认
- **关联功能**: 四相机 AA 边距（docs/11 Q5b / Q5d）

### 14:20 - CPK 统计和统计页签（AA 边距 E 段）
- **修改文件**: `01视觉内核/core/`（新加 Cpk.h/.cpp，Model、ModelJson、PlcMap）, `05存储/store/src/RecordDb.cpp`, `06检测工具/tools/src/BasicTools.cpp`, `10应用/app/src/`（AppController、ProductionView、SetupView）, `tests/`（新加 tst_cpk，tst_model、tst_ui_plc、tst_ui_segments、tst_gap_real）, `docs/11-四相机AA边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 按拍照位 / 品种 / 腔体号的最近 N 件算 CPK；拍照位设置 CPK 窗口、按腔体分开、发 PLC；发 PLC 时测量值后接 CPK 和已就绪；重开从记录库补窗口；生产画面统计页签、导出 CSV；现场 93 件核对一致
- **关联功能**: 四相机 AA 边距（docs/11 Q18 / Q22）

### 14:04 - 指令码现场可改（AA 边距 D2a）
- **修改文件**: `01视觉内核/core/`（PlcSettings）, `04通信/comm/`（PlcAgent）, `10应用/app/src/`（AppController、SetupView）, `tests/`（tst_plc_codec、tst_plc_agent、tst_ui_setup）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: PLC 设置记改过的指令码，校验不重号不为 0；通讯线程现场码翻内部码、回显现场码；PLC 页指令码表可改、恢复默认
- **关联功能**: 四相机 AA 边距（docs/11 Q5c）

### 13:55 - PLC 给腔体号和序列号（AA 边距 D1）
- **修改文件**: `01视觉内核/core/`（PlcMap、ShotResult、StationRunner）, `04通信/comm/`（PlcAgent）, `05存储/store/`（RecordDb、ImageSaver）, `10应用/app/src/`（AppController、ProductionView）, `tests/`（comm、core、store、app 各用例）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 检测指令参数 2 当腔体号、+8~+17 读 ASCII 序列号，跟着一拍进结果、记录库、CSV、存图文件名；记录页签加序列号、腔体号筛选
- **关联功能**: 四相机 AA 边距（docs/11 Q19）

### 13:39 - 多相机分段评审修正
- **修改文件**: `01视觉内核/core/src/`（Executor、StationRunner、ModelJson、Model）, `03相机/acq/src/CameraImageSource.cpp`, `06检测工具/tools/src/BasicTools.*`, `10应用/app/src/`（AppController、ProductionView、ImageCanvas.h）, `tests/`（tst_executor、tst_model、tst_ui_segments）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 按独立评审改：分段工具的按钮只用本段相机的图和像素当量、本段前面的工具；补拍各台一起取；生产画面没检成时不留上一拍的图；同一台相机两段明确报错；跨段跟随说清原因；像素当量单方向拒绝；分段异常兜底；补注释
- **关联功能**: 四相机 AA 边距 B 段

### 13:30 - 超限几项判 NG、新拍照位自带判定发送（AA 边距 C 段）
- **修改文件**: `01视觉内核/core/`（Model、ModelJson、Tool、Executor）, `06检测工具/tools/src/`（JudgeSendTools、MeasureTools）, `10应用/app/src/`（AppController、SetupView）, `tests/`（tools、core、app 各用例）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 拍照位加“超限几项及以上判 NG”；判定只数真超限的项；两条边模式测量失败回 −7；新建方案、加工位的拍照位自带判定和发送结果，从工具库加工具插到它们前面；老界面用例改用自带的判定、发送结果
- **关联功能**: 四相机 AA 边距（docs/11 Q1a / Q20 / Q21）

### 13:06 - 多相机按相机分段（AA 边距 B 段）
- **修改文件**: `01视觉内核/core/`（Model、ModelJson、Tool、ShotResult、Executor、StationRunner、Follow）, `03相机/acq/`（CameraImageSource）, `05存储/store/`（ImageSaver）, `06检测工具/tools/src/BasicTools.cpp`, `10应用/app/src/`（AppController、SetupView、ProductionView）, `tests/`（core、acq、store、tools、app 各用例，新加 tst_ui_segments）, `docs/11-四相机AA边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 一个拍照位多个图像源各指定相机时按相机分段并行检测（只用本段图、只跟本段定位、按相机像素当量换毫米，判定发送最后），各台同时取图；相机加像素当量；调机画面、工具列表、图像源面板、生产画面、存图按段分开；现场图 4 台回放每拍平均 115 ms
- **关联功能**: 四相机 AA 边距（docs/11 Q8 / Q14 / Q23 / Q24 / Q25）

### 12:24 - 找线两条边模式（AA 边距 A 段）
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_gap_real.cpp`, `tests/tools/CMakeLists.txt`, `docs/11-四相机AA边距.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 找线加“两条边的距离”模式（外边、内边各拟合一条线，出垂直距离；按亮度几成或按边强度取边），现场图验证程序；用现场 400 张图调出 4 个位置 8 条边的参数，全部量到、核对全对
- **关联功能**: 四相机 AA 边距（docs/11）

### 11:51 - 四相机 AA 边距规格
- **修改文件**: `docs/11-四相机AA边距.md`, `docs/10-开箱即用梳理.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 和用户逐题讨论（Q1~Q26）定下：不写变量只配参数、检测项不预设、引用自动默认、寄存器表和指令码开放；第一个案例四相机量 AA 边到黑框内边的距离（8 个），找线两条边模式、多相机一个拍照位按相机分段并行、像素当量跟相机、超限几项才判 NG、CPK 统计并发 PLC、腔体号序列号由 PLC 给；分 A~F 六段，等用户确认开工
- **关联功能**: 现场案例

### 11:01 - 开箱即用梳理草稿
- **修改文件**: `docs/10-开箱即用梳理.md`
- **修改类型**: 新增
- **修改内容**: 用户定位“无代码、无脚本、开箱即用，像 BetterVision 只配平台、通信、模板”，并问没有节点流程怎么让人看懂运行逻辑。梳理：每个拍照位的逻辑本来就是固定五段，要做成只读的逻辑条亮出来；差距在现场要自己选工具。建议用途预设、逻辑条、平台页、通信一次配好（卡 1 从 14 下降到约 6 下）；6 个问题等用户定
- **关联功能**: 产品方向

### 10:55 - NExtVison 研读笔记
- **修改文件**: `docs/参考/NExtVison研读.md`
- **修改类型**: 新增
- **修改内容**: 用户让读网盘下载的 NExtVison（C# WPF + HALCON 流程框架，约 14.5 万行）；分 4 块读（插件运行逻辑约 95%、核心约 70%）。结论：流程图 / 脚本路线、实现质量差，坑多（失败报成功、无超时、数据错位、标定错误）；可记的只有单个工具屏蔽开关、钉图下显示坐标和灰度
- **关联功能**: 参考

### 01:55 - BetterVision 研读笔记
- **修改文件**: `docs/参考/BetterVision研读.md`
- **修改类型**: 新增
- **修改内容**: 用户让完整读参考软件 BetterVision（约 75 万行 MFC）；分 7 块读主线（每块精读约 10%~20%），记下可借鉴的（两层标定、12 点走位、标定诊断做门槛、二维码标定板、清晰度门槛、卡尺边缘灰度判定、PLC 翻译日志）和要避开的坑（假成功、无超时、后门、写死结构）
- **关联功能**: P5 蓝膜规格、以后的工具

### 00:10 - P6a 操作卡、试点清单、安装包脚本
- **修改文件**: `00工程底座/installer/guanwei.iss`, `00工程底座/installer/build_installer.sh`, `docs/操作卡/README.md`, `docs/操作卡/1-单拍单件.md`, `docs/操作卡/2-一图多件.md`, `docs/操作卡/3-连拍.md`, `docs/操作卡/img/*.png`, `docs/现场试点清单.md`, `10应用/app/src/Dialogs.h`, `10应用/app/src/Dialogs.cpp`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/CMakeLists.txt`, `10应用/cli/src/main.cpp`, `01视觉内核/core/src/PlcMap.cpp`, `tests/app/tst_ui_cards.cpp`, `tests/app/tst_ui_p6a.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/app/CMakeLists.txt`, `tests/cli/tst_cli_check.cpp`
- **修改类型**: 新增
- **修改内容**: Inno Setup 安装脚本和打包命令（暂存跑过，exe 等装 Inno Setup）；三张操作卡（用例在真窗口里截图）和顶栏〔帮助〕；现场试点清单；PLC 寄存器表导出、指令码表补连拍；一图多件训练提示改说「最多几件」
- **关联功能**: P6a-4、P6a-5（docs/08 第 2、6、7 节）

## [2026-11-24]

### 23:50 - P6a 开机自检、版本号、崩了重开
- **修改文件**: `06检测工具/tools/src/HalconRuntime.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/include/gw/tools/Builtin.h`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/ToolRegistry.h`, `01视觉内核/core/src/ToolRegistry.cpp`, `01视觉内核/core/include/gw/core/CrashHandler.h`, `01视觉内核/core/src/CrashHandler.cpp`, `10应用/app/src/main.cpp`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/Dialogs.cpp`, `10应用/cli/src/main.cpp`, `CMakeLists.txt`, `tests/cli/tst_cli_check.cpp`, `tests/core/crash_helper.cpp`, `tests/core/tst_crash.cpp`
- **修改类型**: 新增
- **修改内容**: HALCON 延迟加载、启动查 DLL / 版本 / 许可，用不了时工具标灰、顶栏红字；gw-cli check；版本 2026.11.1、关于框；崩了自己重开（一开就崩的不重开）
- **关联功能**: P6a-3（docs/08 第 1、2 节）

### 23:50 - P6a 权限、方案口令锁、操作记录
- **修改文件**: `05存储/store/include/gw/store/UserStore.h`, `05存储/store/src/UserStore.cpp`, `05存储/store/include/gw/store/RecordDb.h`, `05存储/store/src/RecordDb.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/Dialogs.h`, `10应用/app/src/Dialogs.cpp`, `10应用/app/src/MainWindow.h`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/ProductionView.h`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/SetupView.cpp`, `tests/store/tst_users.cpp`, `tests/store/tst_store.cpp`, `tests/app/tst_ui_p6a.cpp`
- **修改类型**: 新增
- **修改内容**: 三级权限（操作员 / 工程师 / 管理员）、口令 PBKDF2、连错锁、不动退回操作员；方案口令锁（改结构要口令、品种参数不要）；操作记录进 ops 表、「操作」页签和导出；登录、建管理员、用户、解锁小框
- **关联功能**: P6a-1、P6a-2（docs/08 第 3~5 节）

### 22:41 - PLC 生产指令不经界面线程、开机自动进生产
- **修改文件**: `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/main.cpp`, `10应用/app/src/SetupView.cpp`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/app/tst_ui_p4.cpp`, `tests/core/tst_model.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 检测、连拍开始 / 结束由通讯线程直接派给运行器（生产派活表，停止时先撤再拆）；方案加开机自动开始生产，打开时有报警、开始失败都不开并报警
- **关联功能**: 现场前先修（用户 2026-11-24 定）

### 21:01 - P6a 交付必需、P5 蓝膜规格草稿
- **修改文件**: `docs/08-P6a-交付必需.md`, `docs/09-P5-蓝膜.md`
- **修改类型**: 新增
- **修改内容**: 用户定第一个现场“普通检测线和蓝膜两种都有”：把 P6 里试点必需的（安装包、权限、方案口令锁、操作记录、操作卡、现场试点清单）拆成 P6a 排在前面；P5 蓝膜（两层标定、九点加旋转走位、分视野、散布晶粒、合并、取下一颗、整片晶粒图）起草。两份各有问题待用户定
- **关联功能**: P6a、P5

### 19:18 - P4 验收、真相机连拍
- **修改文件**: `03相机/acq/src/CameraImageSource.cpp`, `01视觉内核/core/src/StationRunner.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/app/tst_hik_multi.cpp`, `docs/07-P4-连拍与线扫.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 软触发现拍至少等 2 秒（真相机按 50 ms 切片等会白跳帧号）；连拍取图用时记整串、检测用时各张相加；加 100 串 × 两种回法的验收用例和真相机连拍用例；规格、待确认 234~239
- **关联功能**: P4 连拍与线扫验收

### 19:13 - P4 界面：图怎么来、抓一串、按张列
- **修改文件**: `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `05存储/store/include/gw/store/ImageSaver.h`, `05存储/store/src/ImageSaver.cpp`, `05存储/store/src/RecordDb.cpp`, `tests/app/CMakeLists.txt`, `tests/app/tst_ui_p4.cpp`, `tests/store/tst_store.cpp`
- **修改类型**: 新增
- **修改内容**: 拍照位设置「① 图怎么来」单拍 / 连拍 / 线扫和各自的设置（换方式单独一步撤销）；连拍〔抓一串〕钉住一串、「第几张」下拉换张调；生产画面标题写连拍收几张、漏几、多几，检查项按张列；连拍存图每张加“_张k”、多的加“_多k”；记录一串一条，件数 / 每件两列放张数、每张
- **关联功能**: P4 连拍与线扫（docs/07 第 6、7 节）

### 19:04 - P4 PLC 连拍开始、结束
- **修改文件**: `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `04通信/comm/include/gw/comm/PlcAgent.h`, `04通信/comm/src/PlcAgent.cpp`, `03相机/acq/include/gw/acq/CameraImageSource.h`, `03相机/acq/src/CameraImageSource.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/core/tst_runner.cpp`, `tests/acq/tst_camera_source.cpp`
- **修改类型**: 新增
- **修改内容**: 指令 11 连拍开始、12 连拍结束；逐张结果区（和多件结果区同一块，按张号写码和前三个判定项）；逐张回每张检完不等握手直接写结果区和已写张数；连拍拍照号发检测回 −2；没接 PLC 的模拟生产也能连拍；软触发模拟连拍只拍张数那么多张；改「图怎么来」的控制器接口
- **关联功能**: P4 连拍（docs/07 第 3 节）

### 18:48 - P4 内核：连拍收图、线扫拼图
- **修改文件**: `01视觉内核/core/include/gw/core/Burst.h`, `01视觉内核/core/src/Burst.cpp`, `01视觉内核/core/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/src/ShotResult.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `01视觉内核/core/src/Executor.cpp`, `03相机/acq/include/gw/acq/LineScan.h`, `03相机/acq/src/LineScan.cpp`, `03相机/acq/CMakeLists.txt`, `03相机/acq/include/gw/acq/SimCameras.h`, `03相机/acq/src/SimCameras.cpp`, `03相机/acq/src/Synth.cpp`, `03相机/acq/include/gw/acq/CameraImageSource.h`, `03相机/acq/src/CameraImageSource.cpp`, `tests/core/tst_model.cpp`, `tests/core/tst_runner.cpp`, `tests/core/tst_executor.cpp`, `tests/acq/tst_camera_source.cpp`, `tests/acq/tst_synth.cpp`
- **修改类型**: 新增
- **修改内容**: 方案加连拍（张数、怎么回、张间超时）、线扫（每趟行数、趟数、拼法、重叠）；张号对应（跳号记漏、后面不挪、多张、收尾）；运行器连拍开始 / 结束、逐张检、整串汇总；取图连拍按顺序不丢帧、线扫收块拼图；模拟相机丢帧、线扫模拟
- **关联功能**: P4 连拍与线扫（docs/07 第 2~5 节）

### 18:20 - P4 连拍与线扫规格草稿
- **修改文件**: `docs/07-P4-连拍与线扫.md`
- **修改类型**: 新增
- **修改内容**: 按开发计划写 P4 规格草稿：连拍开始 / 结束指令、张号对应和漏张多张、逐张回与合并回、线扫收行拼图、调机选张；8 个问题待用户定（主线 3 没有原型）
- **关联功能**: P4 连拍与线扫

### 13:52 - P3 真相机拍多件
- **修改文件**: `tests/app/tst_hik_multi.cpp`, `tests/app/CMakeLists.txt`, `05存储/store/include/gw/store/ImageSaver.h`
- **修改类型**: 新增
- **修改内容**: 真相机一图多件用例（抓一帧看画面；在一件上训练、连抓 N 帧逐件跑、存原图和结果图，可设曝光、训练框）；ImageSaver::writeResultJpg 公开给用例用
- **关联功能**: P3 一图多件真相机验收

### 11:49 - P3 验收用例、训练找回自己
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`
- **修改类型**: 修改
- **修改内容**: 训练时在训练图上找自己，4 个候选里没有训练框那件时再要 100 个（一图多件一样的件多时原来报“找不回自己”）；加一图多件验收用例（6/8/20 件真工具逐件、不良、反面、空盘、少件）和速度用例（4024×3036 上 8 件 28 ms）
- **关联功能**: P3 一图多件验收 2、5

### 09:56 - P3 过一遍、记取舍
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 真窗口里驱动主窗口看一图多件的调机、生产画面；待确认加 228~233（multi 取值、找几个、合并撤销、件号位置、记录库两列、选件规则）
- **关联功能**: P3 一图多件

### 09:55 - P3 界面、PLC、记录接上
- **修改文件**: `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/src/ShotResult.cpp`, `01视觉内核/core/src/Executor.cpp`, `04通信/comm/include/gw/comm/PlcAgent.h`, `04通信/comm/src/PlcAgent.cpp`, `05存储/store/include/gw/store/RecordDb.h`, `05存储/store/src/RecordDb.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/ImageCanvas.h`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `tests/app/CMakeLists.txt`, `tests/app/tst_ui_p3.cpp`, `tests/comm/tst_plc_agent.cpp`, `tests/core/tst_executor.cpp`, `tests/store/tst_store.cpp`
- **修改类型**: 新增
- **修改内容**: PLC 检测回复先写满多件结果区（没检成清 0）；调机拍照位设置加一张图几件、最多几件、应有件数、发送顺序，PLC 指令清单页加多件结果区基址和寄存器行、重叠提示说清哪两块；钉图点件选件、白色虚线框、件号和 NG 红框；生产画面按件列；记录库加件数、每件两列
- **关联功能**: P3 一图多件（docs/06 第 7~9 节）

### 09:17 - P3 内核：一图多件逐件跑
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/include/gw/core/Executor.h`, `01视觉内核/core/src/Executor.cpp`, `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `03相机/acq/include/gw/acq/Synth.h`, `03相机/acq/src/Synth.cpp`, `03相机/acq/include/gw/acq/SimCameras.h`, `03相机/acq/src/SimCameras.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, `tests/core/TestTools.h`, `tests/core/tst_executor.cpp`, `tests/core/tst_model.cpp`, `tests/acq/tst_synth.cpp`, `tests/tools/tst_halcon_tools.cpp`
- **修改类型**: 新增
- **修改内容**: 拍照位加一图多件（最多几件、应有件数、发送顺序）、工位加多件结果区基址；执行器第一个定位工具找全部、后面的工具逐件跟随、按顺序编号、毫米坐标、件数不对 NG；轮廓匹配报每一件；多件结果区打包和重叠检查；合成图一张画几件（可翻面）
- **关联功能**: P3 一图多件（docs/06 第 2~7 节）

### 08:43 - P3 改成一图多件
- **修改文件**: `docs/06-P3-一图多件.md`（由 `docs/06-P3-料盘.md` 改名）
- **修改类型**: 修改
- **修改内容**: 按用户意见改写 P3 草稿：不示教穴位，找到几件发几件、每件带毫米坐标；发送顺序按 X、Y 升降序选；另开多件结果区；正反用判定工具；空盘 NG；剩 5 个问题待用户定
- **关联功能**: P3 一图多件

### 08:31 - P3 料盘规格草稿
- **修改文件**: `docs/06-P3-料盘.md`
- **修改类型**: 新增
- **修改内容**: 按开发计划和原型主线 2 写 P3 料盘规格草稿：示教穴位、逐穴位跑、空穴判定、整盘汇总、+70 起逐穴位回 PLC、调机切件、生产穴位图；9 个问题待用户定
- **关联功能**: P3 料盘

### 08:18 - 定下待确认 225~227
- **修改文件**: `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 用户定 225（打开时相机不在线报警、不等）、226（PLC 复位只清停线、不自动开始）、227（重连时拿锁）都照现在的做法，不改代码
- **关联功能**: P2 通讯与相机

## [2026-11-23]

### 20:39 - 存画了结果的 jpg
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/ShotResult.h`, `01视觉内核/core/src/ShotResult.cpp`, `03相机/acq/include/gw/acq/ImageFile.h`, `03相机/acq/src/ImageFile.cpp`, `05存储/store/include/gw/store/ImageSaver.h`, `05存储/store/src/ImageSaver.cpp`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/SetupView.cpp`, `tests/core/tst_model.cpp`, `tests/core/tst_executor.cpp`, `tests/store/tst_store.cpp`, `tests/app/tst_ui_p2.cpp`
- **修改类型**: 新增
- **修改内容**: 存图可选再存一张画了结果的 jpg；结果图形收集挪进内核，生产画面和存图共用
- **关联功能**: P2 规格第 7 节（待确认 218）

### 20:28 - 记录里写受理到写回
- **修改文件**: `04通信/comm/include/gw/comm/PlcAgent.h`, `04通信/comm/src/PlcAgent.cpp`, `05存储/store/include/gw/store/RecordDb.h`, `05存储/store/src/RecordDb.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/ProductionView.cpp`, `tests/comm/tst_plc_agent.cpp`, `tests/store/tst_store.cpp`, `tests/app/tst_ui_plc.cpp`
- **修改类型**: 新增
- **修改内容**: PLC 回复写完报用时，记录库补“回写”“受理到写回”两列，CSV 和看一条都有；老库自动加列
- **关联功能**: P2 规格第 9 节（待确认 224）

### 20:21 - 取图超时按相机设
- **修改文件**: `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/Model.cpp`, `01视觉内核/core/src/ModelJson.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/cli/src/RunCommand.cpp`, `tests/core/tst_model.cpp`, `tests/core/tst_runner.cpp`, `tests/app/tst_ui_p2.cpp`
- **修改类型**: 新增
- **修改内容**: 相机加 grabTimeoutMs，取图、PLC 等回复、命令行都按它；图像源触发行加〔超时〕
- **关联功能**: P2 规格第 6 节（待确认 223）

### 19:34 - 拔网线验收跑通
- **修改文件**: `tests/app/tst_hik_unplug.cpp`, `docs/进度.md`, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 复位后按开始生产后的拍数判断接着跑（统计开始时从 0 记）；真相机拔插一遍各步都对
- **关联功能**: P2 验收 5

### 18:44 - 真海康相机验收用例
- **修改文件**: `tests/app/tst_hik_longrun.cpp`（新增）, `tests/app/tst_hik_unplug.cpp`（新增）, `tests/app/CMakeLists.txt`, `docs/进度.md`, `docs/待确认.md`；AlignSim 仓库 `scripts/观微_握手.lua`
- **修改类型**: 新增
- **修改内容**: 真相机连跑 1 小时（17887/17887 全对、内存不涨）、拔网线停线和重连；复位后接着跑一段待用户再拔一次
- **关联功能**: P2 验收 4、5

### 16:05 - P2 评审后修改
- **修改文件**: `04通信/comm/`, `03相机/acq/`, `05存储/store/`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `tests/comm/`, `tests/acq/tst_camera_source.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 修相机锁互锁、掉线不停线、受理中断丢指令、回复留旧数、超 20 项截断、丢帧不报、手动指令线程、报警回调竞争、被拒请求断连等
- **关联功能**: P2

### 15:43 - P2-6 和 AlignSim 联调
- **修改文件**: `tests/app/tst_alignsim.cpp`（新增）, `tests/app/CMakeLists.txt`, `docs/进度.md`；AlignSim 仓库 `scripts/观微_握手.lua`（新增，本地提交 c64ef81）
- **修改类型**: 新增
- **修改内容**: AlignSim 当 PLC 按观微握手发指令核对，观微生产中受理；MC 3E、上位链路各 1000 次检测全对，停掉再开自动重连
- **关联功能**: P2 验收

### 15:31 - P2-5 界面
- **修改文件**: `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.h`, `10应用/app/src/ProductionView.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `03相机/acq/include/gw/acq/CameraImageSource.h`, `03相机/acq/src/CameraImageSource.cpp`, `tests/app/tst_ui_p2.cpp`, `tests/app/CMakeLists.txt`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: PLC 指令清单页（连接设置、实时值、手动发指令、寄存器读写）；存图和存储设置；图像源选海康相机、触发方式、实时；生产画面 PLC 状态、相机掉线、记录页签
- **关联功能**: P2 界面

### 15:16 - P2-4 海康相机、硬触发
- **修改文件**: `03相机/acq/include/gw/acq/HikCamera.h`, `03相机/acq/src/HikCamera.cpp`（新增）, `03相机/acq/include/gw/acq/CameraImageSource.h`, `03相机/acq/src/CameraImageSource.cpp`, `03相机/acq/include/gw/acq/Camera.h`, `03相机/acq/src/Camera.cpp`, `03相机/acq/src/SimCameras.cpp`, `03相机/acq/CMakeLists.txt`, `00工程底座/cmake/GwOptions.cmake`, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `10应用/app/src/AppController.cpp`, `tests/acq/`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 海康相机运行时加载、按序列号绑定、软硬触发、掉线重连、丢帧；取图来源支持硬触发帧和指令配对，调机切软触发
- **关联功能**: P2 相机

### 15:05 - P2-3 存图和记录库
- **修改文件**: `05存储/store/`（新增 ImageSaver、RecordDb）, `01视觉内核/core/include/gw/core/Model.h`, `01视觉内核/core/src/ModelJson.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/CMakeLists.txt`, `tests/store/`（新增）, `tests/core/tst_model.cpp`, `tests/app/tst_ui_plc.cpp`, CMake, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 按拍照位设置存图（独立线程、过期和盘满清理），SQLite 记录库（筛选、导出 CSV、保留天数、库坏了另起）；方案加存图、存储设置；生产时接上
- **关联功能**: P2 存储

### 14:51 - P2-2 PLC 接进软件
- **修改文件**: `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/CMakeLists.txt`, `01视觉内核/core/include/gw/core/PlcPort.h`, `01视觉内核/core/src/PlcPort.cpp`, `01视觉内核/core/include/gw/core/StationRunner.h`, `01视觉内核/core/src/StationRunner.cpp`, `01视觉内核/core/src/ProjectStore.cpp`, `01视觉内核/core/CMakeLists.txt`, `06检测工具/tools/src/JudgeSendTools.cpp`, `04通信/comm/include/gw/comm/PlcAgent.h`, `04通信/comm/src/PlcAgent.cpp`, `tests/app/tst_ui_plc.cpp`, `tests/app/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 软件按方案 PLC 设置建通讯线程，指令排进界面线程做，检测做完由握手写回；发送结果工具经 PlcPort 看 PLC；修生产中换品种重开相机导致的崩溃、新建方案后换品种记不住
- **关联功能**: P2 通讯

### 14:33 - P2-1 PLC 通讯和握手
- **修改文件**: `04通信/comm/`（新增 PlcCodec、PlcLink、PlcAgent）, `01视觉内核/core/include/gw/core/PlcSettings.h`, `01视觉内核/core/src/PlcSettings.cpp`, `01视觉内核/core/include/gw/core/PlcMap.h`, `01视觉内核/core/src/PlcMap.cpp`, `01视觉内核/core/src/ModelJson.cpp`, `tests/comm/`（新增）, `tests/core/tst_model.cpp`, `tests/tools/tst_halcon_tools.cpp`, CMake, `docs/05-P2-通讯与相机.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: MC 3E 二进制、基恩士上位链路客户端，握手状态机、心跳、断开重连；PLC 设置读写校验；寄存器表加 P2 的几行；用例里的 TCP 假 PLC
- **关联功能**: P2 通讯

### 12:48 - P2 规格草稿
- **修改文件**: `docs/05-P2-通讯与相机.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 按开发计划第 3、4 节和 P1 留的口子写 P2 规格草稿（通讯、指令、指令清单页、海康相机、存图、记录库、验收、用例），列 10 个待用户定的问题；联调对象参考 AlignSim
- **关联功能**: P2 通讯与相机

### 12:31 - 多模板最慢一张提速
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 分数偏低时少两层再找的那一步只在候选角度两边各 10° 以内找（s_dRecheckHalfDeg），丝印两模板最慢 103 → 61 ms；全量表位置 0 变化
- **关联功能**: 轮廓匹配（待确认 207）

### 10:18 - 轮廓匹配多模板
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/ShapeTool.h`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/Tool.cpp`, `01视觉内核/core/src/ModelEdit.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/core/tst_model.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 「模板几个」多个依次试放开（最多 4 个）：最外层放在改的模板、别的存 otherModels、模板文件加 m<号> 前缀；加一个 / 换到 / 删掉三个动作可撤销；运行时依次试（够像直接用，不够像比分数、后面的在附近找），找几个 > 1 合并；输出模板号；ITool::isTrained 让多模板有一个训练过就算训练过；复制品种时数组里的模板也标没训练；多模板两个以上时位姿变了不换算后面的框（ITool::rebaseFollowersOnPoseChange）；训练里找回自己只用正在训练的模板；界面加「模板」一行；真图基准支持 models 配置
- **关联功能**: 轮廓匹配（待确认 204~207）

### 00:20 - P1 收尾：匹配遗留查清
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 查清 test 角带槽漏 2 张（槽被图边切掉，要允许伸出图边 + 最低分数 0.3 才找得回）、丝印圆孔另一面（要多模板），都不改，记待确认 203、204；实验代码已撤
- **关联功能**: 轮廓匹配

## [2026-11-22]

### 23:55 - P1 收尾：两个用例毛病
- **修改文件**: `10应用/app/src/SetupView.cpp`, `01视觉内核/core/include/gw/core/Image.h`, `01视觉内核/core/src/Image.cpp`, `01视觉内核/core/include/gw/core/ProcessStats.h`, `01视觉内核/core/src/ProcessStats.cpp`, `10应用/cli/src/RunCommand.cpp`, `tests/core/tst_image.cpp`, `tests/acceptance/tst_p0_acceptance.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 右栏两行长说明改折行（真字体下撑宽右栏）；Image 加 liveCount / liveBytes；ProcessStats 加 processHeapInUseBytes（HeapWalk 数占用块）；gw-cli run 内存改量堆上在用 − 在途图像并输出在途图像张数；P0 验收打出内存行、查在途图像 ≤ 10 张（待确认 202）
- **关联功能**: 界面右栏、P0 验收

### 23:00 - 卡尺剔离群点、忽略点数
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `10应用/app/src/ImageCanvas.h`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/ProductionView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 卡尺加 ignoreCount（忽略点数）；medianOutliers 按中位数自动剔离群点，fitEdgeIgnoring 忽略最远几个再拟合；剔掉的点 bOk=false 画红，界面上色改成图形自己的 bOk 与工具成败相与；卡尺 width 改 Geometry（只拖）；ImageCanvas::sideHandleWidget 宽度圆点一直可用（待确认 201）
- **关联功能**: 卡尺、画布

### 22:35 - 卡尺图上拉宽
- **修改文件**: `10应用/app/src/ImageCanvas.h`, `10应用/app/src/ImageCanvas.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 画布斜矩形（卡尺、找线）加 Grip::Side 宽度圆点，屏幕上够宽才出；ImageCanvas::editShape() 给用例看；卡尺取点数每段不到 3 像素报 −107 并说怎么改；新用例 caliperWidthHandle（待确认 200）
- **关联功能**: 卡尺、找线、画布

### 22:15 - 卡尺取点数
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 卡尺加参数 pointCount（取点数，缺省 1）：大于 1 时宽度分段各取边点（边对取一对），fitEdge 用 Tukey 拟合、求和卡尺中线的交点出位置 / 宽度 / measured；边点画小十字；fittedEdgeMark 画线段或直线；输出加「边点数」（缺省不判）；新用例 caliperMultiPoint（待确认 199）
- **关联功能**: 卡尺

### 21:50 - 卡尺找到的边画直线
- **修改文件**: `01视觉内核/core/include/gw/core/Geometry.h`, `01视觉内核/core/src/Geometry.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `06检测工具/tools/src/DistanceTool.h`, `06检测工具/tools/src/DistanceTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 卡尺加参数 edgeDisplay（找到的边画成：segment 线段 / line 直线），直线沿卡尺法向裁到整张图；clipLineToImage 挪进内核 Geometry；撤掉测距的 display（用户说要的是卡尺的边画直线）；新用例 caliperEdgeAsLine（待确认 198）
- **关联功能**: 卡尺、测距

### 21:15 - 测距画直线 / 线段
- **修改文件**: `06检测工具/tools/src/DistanceTool.h`, `06检测工具/tools/src/DistanceTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 测距加参数 display（图上画成：segment 线段 / line 直线），直线按测量方向裁到整张图（clipToImage）；两个边点各画十字；不认识的画法报 −107（待确认 197）
- **关联功能**: 测距

### 21:05 - 测距工具
- **修改文件**: `06检测工具/tools/src/DistanceTool.h`, `06检测工具/tools/src/DistanceTool.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `06检测工具/tools/src/Builtin.cpp`, `06检测工具/tools/CMakeLists.txt`, `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/src/ModelEdit.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/core/tst_model.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/03-P1-单拍单件.md`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 新工具「测距」（DistanceTool，不依赖 HALCON）：选前面两把卡尺，距离 = 两个边点连线投到第一把卡尺方向上的长度，标定横竖不同时在毫米里投影；ToolResult 加 measured（卡尺采用的边点和方向，边对取中点）；ParamKind 加 ToolRef（存 "tool:<id>"，界面下拉列前面的同类工具，remapToolRefs 照抄拍照位时一并换 id）；步骤条归“测量”（待确认 196）
- **关联功能**: 测量工具、判定

### 20:35 - 删工位
- **修改文件**: `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: AppController::removeStation（调内核 removeStation，一步撤销，删完选剩下第一个工位的第一个拍照位）；左边树点工位那一行选中它的第一个拍照位；拍照位设置加〔删除这个工位〕，只剩一个工位时灰掉、悬停说原因；新用例 removeStationButton（待确认 195）
- **关联功能**: 工位与拍照位

### 20:15 - 快模板没找够不带缩放找
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 自动量大小的“带缩放整图再找一遍”只在原模板那一遍做（加 !bFast）；快模板按原大小没找够就报没找到、交给原模板。修全量表里工mark 3-4.bmp 训练时按计时挑了快模板后，带缩放找到别处 1.31 倍的东西报成找到（待确认 194）
- **关联功能**: 轮廓匹配运行

### 19:45 - 第二个匹配跟随第一个
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `01视觉内核/core/include/gw/core/Follow.h`, `01视觉内核/core/src/Follow.cpp`, `06检测工具/tools/src/ShapeTool.h`, `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/AppController.cpp`, `10应用/app/src/SetupView.cpp`, `tests/core/tst_follow.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: FrameKeys 加 strGroup（框放在子对象里、可选）；rebaseGeometry 支持子对象，新增 hasPlacedFrameBox、followedRect（局部矩形放回图上的外接正框）；轮廓匹配 frameKeys = search 里的 x、y、a，加 frame 参数，运行时搜索范围按定位位姿放回图上，跟随却没位姿时报 −104；重挂跟随时全图找的轮廓匹配改回图像坐标；界面画搜索范围、〔全图找〕写图像坐标并把 frame 改成图像坐标交给重挂换算，拖动时按位姿换回局部，定位没找到时训练框照画（待确认 193）
- **关联功能**: 定位跟随、轮廓匹配

### 14:55 - 重训不重算对比度
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: HALCON 自动定的对比度按建模那块图（像素 + 区域形状 + 角度范围 + 黑白关系）的 SHA-1 摘要跨训练记住（contrastKeyOf、s_deqContrastMemo，最多 32 块、加锁），同图同框重训不再问 HALCON；圆弧 1 的 1300 框重训 11.0 → 6.6 秒；新用例 shapeRetrainReusesContrast（待确认 192）
- **关联功能**: 轮廓匹配训练

### 13:30 - 训练提示怎么框
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/MainWindow.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 去碎边因“会滑”保留花纹时，训练完提示把框往哪边扩到孔、槽、拐角（filteredEdges 交出留下的主要边，EdgeCache::hoSliding）；新用例 shapeSlideTextureHint；弹框停留时间按字数算
- **关联功能**: 轮廓匹配训练、界面提示

### 12:20 - 试自动预处理（不采用）
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 23、24 槽跨通道试平滑 / 拉伸 / 直方图均衡，都不改善或位置跑偏；起作用的是最低对比度（待确认 190）
- **关联功能**: 轮廓匹配

### 12:00 - 去噪先分清噪声还是纹理
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 去噪（自动）时训练框缩小一半再估一次噪声，缩小后 ÷ 原尺寸不到 0.9 才算随机噪声去平滑（s_dNoiseScaleRatio），网纹、字符不再被当成噪声
- **关联功能**: 轮廓匹配训练

### 11:50 - 试自动去纹理（不采用）
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 只留主要边会滑（test 角偏 50~260 像素、圆弧 1 训练失败），主要边粗找 + 原模板精找不提速，代码撤回（待确认 188）
- **关联功能**: 轮廓匹配训练

### 11:00 - 试对比度快速扫描（不采用）
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 大框按「边连成几段」快速扫描定对比度，训练快 3 秒但圆弧 1 找图 83 → 114 ms、test 角少 6 张，用户定撤掉（待确认 187）
- **关联功能**: 轮廓匹配训练

### 07:55 - 试自己估对比度（不采用）
- **修改文件**: `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 梯度分布、灰度直方图两种估法各跑全量表，都省 3.6 秒但多组找不到，不采用，实验代码已撤（待确认 186）
- **关联功能**: 轮廓匹配训练

### 01:00 - 自动对比度一次训练只算一次
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 对比度自动时先用 determine_shape_model_params 问出低、高、最短边长，记进 EdgeCache，本次训练后面的重建直接给定（模板不变，大框每次重建 3.7 → 0.4 秒）
- **关联功能**: 轮廓匹配训练

### 00:00 - 训练里试层数不重建模板
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: ShapeMatcher 的形状模板改成共享、加 nLevelsUse / withLevels / builtLevels；训练里 tallModel（只建一次多层模板）、levelVariant（带缩放时照原来重建）；参数 levelsUse、fastLevelsUse；附近找自己只找 0° 附近
- **关联功能**: 轮廓匹配

## [2026-11-21]

### 23:06 - 快速第一遍和一次找的时限
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: attempt 里先走快速第一遍（quickPass，训练时实测开不开）；run 里完整找法受时限（runMs×3、至少 200 ms），超了按没找到报；ShapeMatcher::find 找全部超时退回只给剩下的时间
- **关联功能**: 轮廓匹配

### 21:29 - 大框训练提速
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 头一次整图试找只等 1 秒对大框也生效；自动优化时限改为前面训练用时的一半、1.5~5 秒（s_nTuneBudgetMs 20000 → 5000）
- **关联功能**: 轮廓匹配

### 21:04 - 局部会反时也按灰度分头尾
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 近似对称件选了局部会反时也比整框灰度分头尾，门槛高出 0.05 且到 0.5
- **关联功能**: 轮廓匹配

### 20:39 - 快模板分数偏低时原模板再找
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 快模板结果分数不到训练时九成，原模板在它报的位置周围再找一遍，高出 0.05 就换
- **关联功能**: 轮廓匹配

### 20:17 - 分数偏低时少两层再找
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 5 层以上的模板找到的分数不到训练时九成，在候选周围用少两层再找一次（FindSettings::nLevelsUse 传给 HALCON 的 NumLevels）
- **关联功能**: 轮廓匹配

### 19:59 - 小框普通模板自动量大小
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增用例
- **修改内容**: 小框拿原图的边建的模板也建 0.65~1.54 倍量大小模板，按原大小没找够时整图带缩放再找一遍（门槛、用不用训练时在训练图上实测定，参考点换算回原模板）；训练头一次整图试找只等 1 秒；用例 shapeAutoScaleSmallBox
- **关联功能**: 轮廓匹配

### 19:17 - 12mm 字条手画框提速
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 抬最低对比度头一档见效后接着抬（nRaisedContrast 带到层数复核新建的模板）；s_dFastFindMs 40 → 20；FindSettings::nFallback（找全部退回有限个时的个数）；运行时慢的那次找记日志
- **关联功能**: 轮廓匹配

### 15:15 - 碎边太稀也去碎边
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: filteredEdges：留下的边会滑时，碎边每百万像素不到 s_dFilterAnchorPerMp（1000）条的也去；灰度救回门槛的日志只在局部会反时打
- **关联功能**: 轮廓匹配

### 15:01 - 局部会反按灰度救回
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 训练存 grayRescue（局部会反时的灰度救回门槛，像它的东西灰度也像时为 0）；运行时过门槛的不够数就按整框灰度救回并找回位置、精修；finish() 里灰度不到 0.9 时先按灰度在周围找位置
- **关联功能**: 轮廓匹配

### 13:52 - 训练决定不看冷热
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 层数复核按找全部比、减层前看找全部还找不找得动；trial 用时量两次；测对称和 turnScores 交给 HALCON 的最低分数不超过 0.5、找完再筛；没找到时提示角度范围
- **关联功能**: 轮廓匹配

### 10:50 - 没过门槛的件也量大小
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `00工程底座/tools/realbench.sh`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 自动量大小挪到分数门槛之前；能量大小时 HALCON 最低分数 0.35（s_dProbeFindScore）；没过门槛的缺几个量几个、最多 3 个，量完到 0.7（s_dProbeAcceptScore）才留；量大小用贪婪度 0.9；全量表脚本容忍没有上一轮的表、GW_TABLE_ONLY 只出表
- **关联功能**: 轮廓匹配

### 09:38 - 找一次不超过 100 ms
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/HalconSupport.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `00工程底座/tools/realbench.sh`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 训练里层数从高往低挑（s_dFastFindMs）；快模板只有缩小找的才必须灰度精修；自动优化基准量两次、跳过和原模板一样的候选、s_dTuneGain 0.85；训练完量一次运行用时并提示（s_dRunLimitMs）；RGB 转灰度整数运算；真图基准记最慢一张、maxMs；全量表脚本
- **关联功能**: 轮廓匹配、工程底座

## [2026-11-20]

### 23:48 - 大小自动量、模板取自
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/ShapeTool.h`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 参数 modelFrom（ModelSettings::strModelFrom，cleanContours 加不噪的分支，ShapeMatcher::bOutline）；scaleMode 加 auto 并设为缺省（ModelSettings::bAutoScale、probeSettings、scaleMatcher、模板文件 shz、trainScore），运行时对不够像的件在原地用带缩放的模板量大小；训练指纹里旧的 none 和缺省 auto 视为没改；真图基准 overlay
- **关联功能**: 轮廓匹配

### 23:22 - 低对比噪声图找全
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: ModelSettings::dGain、denoised()（拉开明暗再平滑，训练存 gainTrained）；createFromCleanContours（不缩放 / 同比 / 横竖各自都按件外形建模）；噪声重时不建灰度模板、不按框外灰度分头尾；缩放范围上限 80、最小 0.4 倍；拉伸后的最低分数底 0.5；真图基准 expect 逐张核对个数
- **关联功能**: 轮廓匹配

### 22:46 - 自动调参管全部、缩放形变分开
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/Theme.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: filteredEdges 加 s_nFilterTooManyEdges（边到 6 万条会滑也去）；tunedKeys 加 minScore / refine / subpixel，minScoreOf / refineOn / subPixelOf / deformPixelsRun；训练存 minScoreBase、允许形变把关（deformAutoPx）、训练完核对落点；scaleMode 改名去掉 deformable，scalePct 一直显示，deformPct 挪到基本页；右栏自动的行名后加“（自动）”、禁用控件标灰；真图基准 trainEach
- **关联功能**: 轮廓匹配、调机界面

### 21:36 - 训练进度框
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `10应用/app/src/MainWindow.h`, `10应用/app/src/MainWindow.cpp`, `10应用/app/src/Theme.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: ToolContext::fnProgress；轮廓匹配训练每步报一句；AppController 训练放后台线程（QThread + 不收输入的事件循环），发 busyStarted / busyStage / busyFinished；主窗口进度框（busyBox）
- **关联功能**: 调机界面、轮廓匹配训练

### 21:22 - 修大框整拍超时
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: SlideCheck 加 dWeakPoints，去碎边按比值或顶着的点数判（s_dFilterSlidePoints）；灰度精修做不了时不试缩小找；训练实测找全部只试一种；找模板超时提示形变
- **关联功能**: 轮廓匹配

### 20:35 - 修找全部导致训练超时
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: ShapeMatcher::find 拆成 find / findRaw，找全部由 FindSettings::bAll 决定并带预算、超时退回有限个；训练实测决定 findAll；层数复核加条件；方向核对（turnScores、orientGap）；找几个 > 1 时头一个不过关换下一个；真图基准逐件打印分数
- **关联功能**: 轮廓匹配

### 19:50 - 多件门槛、分头尾、滑动找回
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 找几个 > 1 时按分数断层定门槛、不用快模板；层数复核（少两层当参照）；近似对称按整框灰度分头尾；像它的东西优先靠灰度拦；粗尺度长边仍多时只留强边；大框不测对称；顺着直边滑的按灰度找回位置；去碎边主要边缓存、训练各步用时日志；真图基准加 instances（逐件打印位置角度）
- **关联功能**: 轮廓匹配

### 17:30 - 找全部再取前几个、门槛自动定
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: ShapeMatcher::find 让 HALCON 找全部再按分数取前几个；交给 HALCON 的最低分数不超过 0.5，门槛按最终分数筛；训练时按训练图里像它的东西自动定分数门槛、灰度门槛（minScoreAuto / minCorrAuto），minCorr 归自动调参；真图基准加核对裁图、wholeOnly、first、布尔参数；两条用例改成新提示和手动路径
- **关联功能**: 轮廓匹配

### 16:54 - 修右栏被长提示挤出屏幕
- **修改文件**: `10应用/app/src/SetupView.cpp`, `10应用/app/src/MainWindow.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 步骤条提示用截短标签（ElidedLabel，最小宽度 0，整句放悬停），工具报的长原因不再把窗口撑得比屏幕宽；浮动提示按窗口宽度折行
- **关联功能**: 调机界面

### 16:24 - 找几个、噪声图建模、自动调参
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 搜索范围挪到基本页；找几个（多实例，各自精修查灰度）；噪声重时干净轮廓 XLD 建模（极性按找到的位姿补）；灰度相似度被拒、找模板超时的提示说清怎么调；层数手填太少提醒；自动调参（ParamDecl::strEnableWhen 整行标灰）
- **关联功能**: 轮廓匹配

### 15:44 - 去碎边不再认错位置
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 碎边多时用 canny σ=3 取外形边；留下的边会滑且没掩模时不去碎边；窄带按折线画（gen_region_polygon，不闭合）；slideCheck 挪到 filteredEdges 前
- **关联功能**: 轮廓匹配

### 15:09 - 匹配参数改问题与去噪
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`, `06检测工具/tools/src/HalconSupport.h`, `06检测工具/tools/src/HalconSupport.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/MeasureTools.cpp`, `10应用/app/src/SetupView.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 轮廓匹配参数改成四问，后做选项标灰（ParamDecl::listOptionsLater）；明暗图案下缩放、局部会反标灰；去噪（训练估噪声定平滑）；低分提示换明暗图案；找线找圆加在哪找、边怎么认、取到点的比例；真图基准打印训练提示
- **关联功能**: 轮廓匹配、找线、找圆

### 14:06 - 模板特征图一直画轮廓
- **修改文件**: `06检测工具/tools/include/gw/tools/ModelContours.h`, `06检测工具/tools/src/ModelContours.cpp`, `06检测工具/tools/CMakeLists.txt`, `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/ShapeTool.h`, `10应用/app/src/SetupView.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 训练时存模板轮廓（.tcf，训练图坐标）；模板特征图画存下的轮廓
- **关联功能**: 轮廓匹配右栏

### 13:59 - 训练区域旋转与训练图
- **修改文件**: `10应用/app/src/ImageCanvas.h`, `10应用/app/src/ImageCanvas.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/AppController.h`, `10应用/app/src/AppController.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, `03相机/acq/include/gw/acq/ImageFile.h`, `03相机/acq/src/ImageFile.cpp`, `tests/app/tst_ui_setup.cpp`, `tests/app/tst_ui_mainline.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 画布训练区域旋转矩形（四角、旋转圆点）、搜索区域（四角、拖边）、拖出新框；轮廓匹配支持旋转训练区域；训练时存训练图（PNG），获取训练图像；找成功时不画编辑框；基本页模板特征图；全部涂掉；图编解码字节函数
- **关联功能**: 轮廓匹配调机

### 13:11 - 去碎边与训练提速
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/GrayRefine.h`, `06检测工具/tools/src/GrayRefine.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 参数「碎边」（自动 / 去掉 / 不去）：提亚像素边、筛短边弱边、窄带里原图建模；灰度精修采样可限定区域；快模板精修不收敛交给原模板；训练后找一次另给时限
- **关联功能**: 轮廓匹配

### 13:11 - 右栏分页
- **修改文件**: `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 右栏标题、状态留在上方，其余按基本 / 掩模 / 更多参数 / 搜索范围分页（QTabWidget），每类工具记住停在哪页
- **关联功能**: 调机右栏

### 11:15 - 轮廓匹配自动优化提速
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/ShapeTool.h`, `06检测工具/tools/src/GrayRefine.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 训练时自动优化（缩小找、模板点精简、多建层，验证样本把关）存快模板 .shf；运行时先快后稳；缩小找换回原图后交给灰度精修；灰度精修平滑多线程；结果图只画够长的轮廓；真图基准加快模板和原模板逐张对照
- **关联功能**: 轮廓匹配速度

### 10:17 - 轮廓匹配参数口径
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 亚像素选项改名；缩放最小最大六格改 ±% 三格并按缩放方式显示（ParamDecl::strShowWhen）；允许形变改按训练框长边 %；旧指纹缺的键不比；真图基准可按组覆盖工具参数
- **关联功能**: 轮廓匹配、调机右栏

### 10:00 - 1mark反馈：对称测法和右栏
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/SetupView.cpp`, `10应用/app/src/SetupView.h`, `10应用/app/src/AppController.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/app/tst_ui_setup.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 角度范围不到一整圈时另建整圈临时模板测对称，对称中心在框里且分数不掉才算；分头尾挪到灰度相似度之后；没找到原因写清角度范围；右栏宽度跟窗口走、输入框最小宽度压小；工具列表省略号；openLastProject 读完关文件
- **关联功能**: 轮廓匹配、调机界面、启动打开上次方案

### 08:04 - 对称标记按框外分头尾
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/GrayRefine.h`, `06检测工具/tools/src/GrayRefine.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 新增 buildDiscTemplate（圆盘网格灰度）；训练时对称的标记取框外一圈存 .hdg，运行时绕对称中心挑最像的头尾，分不出 / 出角度范围报没找到；真图基准加每张真实角度核对
- **关联功能**: 轮廓匹配（手表 1mark 角度差 180°）

### 02:12 - 轮廓匹配训练提醒会滑
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `00工程底座/cmake/GwHelpers.cmake`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 训练时按轮廓法向算平移、转角三种动法的约束（3×3 特征值），最弱的太弱且会带着定位点挪时提醒扩框；用例结果另写到编译目录 `<用例>-<配置>.txt`
- **关联功能**: 轮廓匹配、用例

### 01:51 - 卡尺找圆找线补齐
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`, `06检测工具/tools/src/HalconSupport.h`, `06检测工具/tools/src/HalconSupport.cpp`, `06检测工具/tools/src/ShapeTool.cpp`, `06检测工具/tools/src/JudgeSendTools.cpp`, `01视觉内核/core/include/gw/core/Tool.h`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 取边 / 取对规则、搜索方向、找圆弧段、剔除离群点和最少边点、出图卡尺跳过、找线角度连续、新输出缺省不判（ItemValue::bJudgeByDefault）、没量到边说原因、选项值校验挪到公共处
- **关联功能**: 卡尺、找圆、找线、判定

### 01:32 - 轮廓匹配评审问题修复
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `10应用/app/src/SetupView.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 独立评审报的 10 条全修（挪定位点后灰度步骤、训练取框里的件、对称绕中心转、训练框进指纹、最低对比度恢复、训练时限、选项校验、角度范围封顶、画笔关闭、失败不再藏）
- **关联功能**: 轮廓匹配

### 01:14 - 卡尺找圆找线选项中文名
- **修改文件**: `06检测工具/tools/src/MeasureTools.cpp`
- **修改类型**: 修改
- **修改内容**: 卡尺的找什么、极性，找圆、找线的极性，下拉框显示现场叫法（边对 / 单边、亮带 / 暗带、由暗变亮 / 由亮变暗、都行），存的值不变
- **关联功能**: 卡尺、找圆、找线

### 01:11 - 形变匹配和验收内存取样
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `10应用/cli/src/RunCommand.cpp`, `tests/tools/tst_halcon_tools.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 轮廓匹配加「允许形变」（找的时候允许轮廓局部偏 N 像素，不用重训；灰度匹配不支持时明确报）；gw-cli run 内存首尾差改成两头各取 100 拍最低值，修 P0 验收在机器忙时偶发不过
- **关联功能**: 轮廓匹配、P0 验收

### 00:57 - 训练框去掉数字框
- **修改文件**: `10应用/app/src/SetupView.cpp`, `tests/app/tst_ui_setup.cpp`
- **修改类型**: 修改
- **修改内容**: 用户定：训练框只在图上拖，右栏不再给四个数字框；定位点的数字和〔放到中心〕不变
- **关联功能**: 轮廓匹配

### 00:35 - 轮廓匹配补齐参数和画笔掩模
- **修改文件**: `01视觉内核/core/include/gw/core/Tool.h`、`src/Tool.cpp`（参数声明加选项显示名、更多参数标记；ParamSet::value 禁止临时对象）, `06检测工具/tools/src/ShapeTool.h/.cpp`（模板抽象：形状 / 同比 / 横纵 / 灰度；掩模；训练指纹；角度中心）, `06检测工具/tools/src/GrayRefine.h/.cpp`（掩模、缩放）, `10应用/app/src/ImageCanvas.h/.cpp`（画笔）, `10应用/app/src/SetupView.h/.cpp`（选项显示名、更多参数折叠、框和定位点数字、放到中心、训练状态、画笔掩模）, `tests/`（tst_halcon_tools、tst_ui_setup、tst_shape_real）, `docs/`
- **修改类型**: 新增 / 修改
- **修改内容**: 按用户勾选补齐轮廓匹配：原型右栏缺的、画笔掩模、更多参数、匹配方式形状 / 灰度；改了训练参数明确报要重新训练；修了两处右栏里取临时参数的悬空指针，并在编译期禁掉这种写法
- **关联功能**: 轮廓匹配

## [2026-11-19]

### 23:25 - 轮廓匹配灰度不像报没找到
- **修改文件**: `06检测工具/tools/src/ShapeTool.cpp`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改
- **修改内容**: 新参数「最低灰度相似度」（缺省 0.8）：找到后整框灰度和训练图相关系数低于它就报没找到，防止件转出角度范围时认到形状相近的别处还报 OK；角度范围说明补充
- **关联功能**: 轮廓匹配

### 23:02 - 轮廓匹配第二轮优化
- **修改文件**: `06检测工具/tools/src/GrayRefine.h/.cpp`（新增）, `06检测工具/tools/src/ShapeTool.h/.cpp`, `06检测工具/tools/CMakeLists.txt`, `tests/tools/tst_halcon_tools.cpp`, `tests/tools/tst_shape_real.cpp`（新增）, `tests/tools/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 借鉴 Quartz 形状匹配的思路（代码自写）：灰度精修、整框灰度认候选、层数和最低对比度自动调（复核错位副本）、旋转对称、干扰物提醒、搜索范围出图裁剪；现场 mark 精度从 1/8~1/32 像素提到 1/95~1/100 像素
- **关联功能**: 轮廓匹配

### 22:20 - 模板匹配改名轮廓匹配
- **修改文件**: `06检测工具/tools/src/`（Builtin、ShapeTool）, `10应用/app/src/`（AppController、SetupView、ImageCanvas.h）, `01视觉内核/core/include/gw/core/`（注释）, `tests/`（各用例里的工具名）, `docs/待确认.md`
- **修改类型**: 修改
- **修改内容**: 定位工具在界面、提示、报错里改叫「轮廓匹配」；方案文件里的类型 shape 不变，旧方案照常打开
- **关联功能**: 轮廓匹配

### 22:19 - 图像源加载本地图片和文件夹
- **修改文件**: `03相机/acq/`（SimCameras 新增 FileCamera，工厂按路径选单张或文件夹）, `10应用/app/src/`（AppController 换来源前查路径；SetupView 图像源下拉框加选本地图片、选图片文件夹，选好就抓一帧，显示当前图文件名）, `tests/acq/tst_sim_camera.cpp`, `tests/app/tst_ui_setup.cpp`
- **修改类型**: 新增 / 修改
- **修改内容**: 图像源可选一张本地图片（每次都给这张）或一个图片文件夹（按文件名顺序回放、循环）；路径不在或不是图片时不改并说原因
- **关联功能**: 图像源

### 21:50 - 编译输出挪出仓库并自动部署
- **修改文件**: `CMakePresets.json`, `00工程底座/cmake/GwHelpers.cmake`, `10应用/app/CMakeLists.txt`, `10应用/cli/CMakeLists.txt`, `00工程底座/tools/ci.sh`, `00工程底座/tools/ci-status.sh`, `00工程底座/tools/ci-dir.sh`（新增）, `00工程底座/githooks/post-commit`, `00工程底座/tools/format.sh`, `docs/BUILD.md`, `docs/待确认.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 编译输出和提交后自动构建的工作树挪到仓库同级的 GuanweiVision-build/（msvc、ci），仓库里只留源码和文档；guanwei、gw-cli 编译后用 windeployqt 拷 Qt 运行库（只拷 Core、Gui、Widgets 和用得到的插件），bin 下双击就能开
- **关联功能**: 工程底座

### 21:12 - 评审缺陷修复与界面补齐
- **修改文件**: `01视觉内核/core/`（Executor、ModelEdit、RecordWriter、StationRunner、Tool.h；新增 PlcMap）, `06检测工具/tools/src/`（Builtin、JudgeSendTools）, `10应用/app/src/`（AppController、SetupView、Dialogs）, `tests/`（新增 tst_ui_setup；TestTools 加测试定位 / 探针工具；tst_executor、tst_model、tst_halcon_tools、tst_ui_alarms）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 修改 / 新增
- **修改内容**: 修跟随位姿取错定位工具、生产统计取自会丢帧的显示槽、记录线程计数竞争与写失败不报警、改参数后历史不清；补加工位、加删拍照位、换相机、标定、PLC 指令清单页、搜索范围界面；假工具只在用例里登记
- **关联功能**: P1 单拍单件（评审后修复）

### 22:10 - P1-8~10 调机、生产画面与P1验收
- **修改文件**: `10应用/app/`（新增 AppController、ImageCanvas、SetupView、ProductionView、Dialogs、Theme；MainWindow、main 重写；CMake 拆出 gw_app_ui 静态库）, `tests/app/`（tst_ui_mainline、tst_ui_alarms）, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 界面控制器与调机 / 生产两个画面；Qt Test 驱动界面走通主线 1 的 14 步；调试中修了跟随框在定位没找到时被错当图像坐标、右栏重建时找到旧控件两个问题
- **关联功能**: P1 单拍单件

### 21:05 - P1-7 HALCON工具与定位跟随
- **修改文件**: `01视觉内核/core/`（Tool 加按钮、框键、卡尺曲线、判定不合格码；新增 FakePlc、Follow；执行器传 PLC 基址和拍照号）, `06检测工具/tools/src/`（新增 HalconSupport、ShapeTool、MeasureTools、JudgeSendTools；Builtin 登记）, `tests/tools/`, `tests/core/tst_follow.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 模板匹配、卡尺、找圆、找线、判定、发送结果；定位跟随换算；精度调试中发现并修正 HALCON 模板匹配的半像素转心偏差、找圆宽卡尺的曲率偏差
- **关联功能**: P1 单拍单件

### 20:15 - P0-6 P0验收与保存日志
- **修改文件**: `01视觉内核/core/`（AtomicFile 拆成写临时文件 / 提交两步；ProjectStore 加保存日志与恢复）, `10应用/cli/src/RunCommand.cpp`, `tests/acceptance/`（新增）, `tests/core/tst_project_store.cpp`, `tests/CMakeLists.txt`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: P0 五条验收写成自动用例；修复一次保存跨多个文件不原子的问题（临时文件 + save.journal，打开时往前滚或往回滚）；内存验收热身改为 100 拍（实测不是泄漏，是堆稳定前的增长）
- **关联功能**: P0 底座

### 19:40 - P0-5 执行与线程
- **修改文件**: `01视觉内核/core/`（新增 Geometry、Tool、ToolRegistry、ShotResult、Executor、Queues、StationRunner、RecordWriter、ProcessStats）, `03相机/acq/`（CameraImageSource）, `06检测工具/tools/`（Builtin、BasicTools、HalconGuard）, `10应用/cli/src/RunCommand.cpp`, `tests/core/`（TestTools、tst_executor、tst_runner）, `tests/cli/tst_cli_run.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 工具接口与注册表、执行器、工位运行器与记录写盘线程、gw-cli run；触发排满改为当场回失败（不悄悄丢）
- **关联功能**: P0 底座

### 18:55 - P0-4 合成图与回放
- **修改文件**: `01视觉内核/core/include/gw/core/Frame.h`, `03相机/acq/`（Synth、ImageFile、Camera、SimCameras）, `10应用/cli/src/`（CliCommon、GenCommand、main）, `tests/acq/`, `tests/cli/`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 合成图发生器与真值、gw-cli gen、相机抽象与模拟相机（文件夹回放、合成图）；超采样从 16 提到 32，直边位置误差 ≤ 1/64 像素
- **关联功能**: P0 底座

### 18:25 - P0-3 撤销与自动落盘
- **修改文件**: `01视觉内核/core/`（新增 Session；ProjectStore 加 removeAll；Model.cpp 查找函数重写）, `tests/core/tst_session.cpp`, `tests/core/tst_model.cpp`, `docs/进度.md`
- **修改类型**: 新增 / 修改
- **修改内容**: 快照撤销重做、合并窗口、延时落盘、撤销新建方案回到无方案、撤销栈内存上限、当前品种不进撤销；修复：查找函数用 const_cast 互相转调，经 const 遍历拿到的指针指向 Qt 隐式共享数据，修改不分离，撤销快照被一起改掉
- **关联功能**: P0 底座

### 17:45 - P0-2 模型与文件
- **修改文件**: `01视觉内核/core/`（新增 Model、ModelJson、ModelEdit、AtomicFile、ProjectStore）, `tests/core/tst_model.cpp`, `tests/core/tst_project_store.cpp`, `docs/待确认.md`, `docs/进度.md`
- **修改类型**: 新增
- **修改内容**: 方案 / 品种模型和 JSON 读写（保序规范写法、完整校验）；原子写入（临时文件、刷盘、旧文件改 .bak、改名）与备份读取；方案目录增量落盘；工位、拍照位、工具、品种的增删改；断电两阶段、截断、两份都坏、更高版本的用例
- **关联功能**: P0 底座

### 17:20 - P0-1 工程骨架
- **修改文件**: `CMakeLists.txt`, `00工程底座/cmake/*`, `01视觉内核/core/`（Log、Image、OrderedJson 移植，新增 CrashHandler、Paths）, `03相机/acq/`, `06检测工具/tools/`, `10应用/app/`, `10应用/cli/`, `tests/core/`, `docs/BUILD.md`, `docs/进度.md`
- **修改类型**: 重构
- **修改内容**: 按新开发包重建骨架，旧模块（02授权、04通信、05存储、09界面、v2.1 流程模型等）删除；gw_core 改静态库；日志级别中文、保留天数；未处理异常和 terminate 写 minidump；主程序全屏无边框；gw-cli 骨架
- **关联功能**: P0 底座

### 17:12 - 导入新计划P0/P1开发包
- **修改文件**: `CLAUDE.md`, `docs/00~04`, `docs/环境.md`, `docs/进度.md`, `docs/待确认.md`, `prototype/`
- **修改类型**: 修改
- **修改内容**: 用户发来《观微开发计划（首版）》和 P0/P1 开发包，v2.1 规格作废；main 打标签 legacy-v2.1，未提交的 1.6/2.7 存到 legacy 分支；CLAUDE.md 换新约定（C++20、Qt 6.12、按层编号目录）；GitHub 旧 66 个 issue 以不计划关闭，按 10 块新建 issue
- **关联功能**: 规格

### 11:55 - 修复提交后自动构建不触发
- **修改文件**: `00工程底座/githooks/post-commit`, `00工程底座/tools/ci.sh`, `00工程底座/cmake/GwDependencies.cmake`
- **修改类型**: 修改
- **修改内容**: Windows 下 git 退出会结束钩子的后台进程，改用 PowerShell Start-Process 独立启动（中文脚本路径经环境变量传递）；ci.sh 清掉钩子继承的 GIT_INDEX_FILE 等变量；Qt6_DIR 缓存为 NOTFOUND 时重新取环境变量；CI 日志开头记录环境
- **关联功能**: 任务 1.4

### 11:51 - 基础值类型（2.1）
- **修改文件**: `01视觉内核/gw_core/include/gw/core/{ValueType,Value}.h`, `src/Value.cpp`, `tests/core/tst_value.cpp`
- **修改类型**: 新增
- **修改内容**: ValueType 11 种（与规格一致）；Value 不可变、可复制，空值表示“没有值”；列表/记录经共享指针不复制内容；普通 JSON 按期望类型构造，带类型标签 JSON 无损往返
- **关联功能**: 任务包 2

### 11:48 - 本地自动构建和测试（1.4）
- **修改文件**: `00工程底座/tools/ci.sh`, `00工程底座/tools/ci-status.sh`, `00工程底座/githooks/post-commit`, `docs/BUILD.md`
- **修改类型**: 新增
- **修改内容**: 每次提交后 post-commit 钩子在后台把该提交检出到独立工作树 build/ci/src，跑完整工作流；结果记入 build/ci/history.tsv，日志在 build/ci/logs/，用 ci-status.sh 查看；运行中再提交会排队
- **关联功能**: 任务包 1

### 11:46 - 统一日志和Status（1.5）
- **修改文件**: `01视觉内核/gw_core/include/gw/core/{Log,Status}.h`, `src/{Log,Status}.cpp`, 各模块 `ModuleInfo`, `tests/core/tst_{log,status}.cpp`, `.clang-format`
- **修改类型**: 新增
- **修改内容**: Status = 状态码（含新增 InvalidInput）+ 原因翻译键 + 命名参数 + 出错单元/引脚，可转 JSON；日志基于 QLoggingCategory，每模块一个 gw.xxx 分类，统一处理器写控制台和按日分文件，可挂接收器
- **关联功能**: 任务包 1

### 11:42 - 格式规则和提交前检查（1.3）
- **修改文件**: `.clang-format`, `.gitattributes`, `00工程底座/githooks/pre-commit`, `00工程底座/tools/format.sh`, `00工程底座/cmake/GwGitHooks.cmake`
- **修改类型**: 新增
- **修改内容**: 统一 clang-format 规则；pre-commit 钩子检查暂存区 C++ 文件格式，不合规拦下提交（已验证）；CMake 配置时自动设置 core.hooksPath；仓库统一 LF
- **关联功能**: 任务包 1

### 11:40 - 目录按层编号分开存放
- **修改文件**: 全部模块目录、`CMakeLists.txt`, `CLAUDE.md`, `docs/BUILD.md`
- **修改类型**: 重构
- **修改内容**: 按用户要求把模块放入 00工程底座、01视觉内核、02授权、03相机、04通信、05存储、06检测工具、09界面、10应用
- **关联功能**: 工程结构

### 11:37 - 工程骨架与CMake预设（1.1/1.2）
- **修改文件**: `CMakeLists.txt`, `CMakePresets.json`, `00工程底座/cmake/*.cmake`, `0x层目录/gw_*/`, `tests/`, `.gitignore`, `docs/BUILD.md`
- **修改类型**: 新增
- **修改内容**: 9 个 gw_ 模块与 tests 骨架；gw_core 为 DLL，两个单元模块为插件；presets 用 VS2026 生成器，`cmake --workflow --preset default` 一条命令配置编译测试；Qt 6.10.1、HALCON 26.05 版本在 GwOptions 固定并在配置时校验
- **关联功能**: 任务包 1

### 11:25 - 导入交接文档并检查环境
- **修改文件**: `CLAUDE.md`, `docs/01~05-*.md`, `docs/START-PROMPT.md`, `docs/ENVIRONMENT.md`
- **修改类型**: 新增
- **修改内容**: 从 Guanwei-handoff.zip 导入项目说明和五份规格文档；检查本机 MSVC / CMake / Ninja / git / Qt / HALCON / 海康 SDK，结果写入 ENVIRONMENT.md
- **关联功能**: 阶段 0 开工准备
