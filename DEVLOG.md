# 开发记录

## [2026-11-19]

### 15:15 - 任务清单建成GitHub issue
- **修改文件**: 无（GitHub 仓库 issue 与项目看板）
- **修改类型**: 配置变更
- **修改内容**: docs/05 的 66 条阶段 0 任务建成 issue #1~#66，按任务包加标签（任务包 9 另加“用户负责”），全部加入项目看板 users/rhine311014/projects/1；状态：已完成 18 条（issue 已关闭）、进行中 2 条（1.6、2.7）、未开始 46 条
- **关联功能**: 进度跟踪

### 15:04 - 创建GitHub私有仓库
- **修改文件**: 无（git 远程配置）
- **修改类型**: 配置变更
- **修改内容**: 创建私有仓库 rhine311014/GuanweiVision，origin 指向它，main 推送到 eef8273；1.6、2.7 和本 DEVLOG 仍未提交，等评审
- **关联功能**: 版本管理

### 14:52 - 切到Qt 6.12编译并分批提交
- **修改文件**: `00工程底座/cmake/GwOptions.cmake`, `docs/ENVIRONMENT.md`, `docs/BUILD.md`, `docs/05-phase0-tasks.md`, `tests/core/tst_ordered_json.cpp`, `tests/core/tst_flow_io.cpp`, `tests/core/tst_attachment_store.cpp`
- **修改类型**: 修改
- **修改内容**: GW_QT_VERSION 改为 6.12.0；首次编译只有一处错误（moc 解析不了含 `\"` 的原始字符串，tst_ordered_json 改用普通字符串）；修两个写错的测试期望（样例循环体是 8 个直接子单元；带 64 位哈希的引脚超 100 字符会换行）。Debug/Release 17 个测试全过。按“每个提交可独立编译”分批提交：规格+Qt 版本（2a426b9）、2.2+2.3（d787325）、2.4~2.6（8eb6205）、3.1~3.6（d51f842）、3.7（eef8273），每个提交在干净工作树和本地 CI 都通过。1.6、2.7 未提交，等用户评审
- **关联功能**: 任务包 2、3

### 13:36 - 按第2.1版返工（未编译）
- **修改文件**: `gw_core` 的 Image、UnitInterface、UnitRegistry、VisibleWhen（新）、AttachmentStore（新）、FlowModel、FlowIo、PinResolver、FlowValidator；`gw_sdk/include/gw_unit_c_api.h`；`tests/`（tst_image、tst_registry、tst_pin_resolver、tst_flow_validator 更新，新增 tst_visible_when、tst_attachment_store，样例流程补 sha256，C 示例插件）
- **修改类型**: 修改
- **修改内容**: 2.2 Image 多平面 + 行跨度、平面彩图、wrapPlanes；2.4 command 带 ExecContext、hasSideEffect、RunMode（缺省试运行）、进度上报、visibleWhen 解析器且注册时校验、接口标识 /2.1；2.7 C 接口改为按路径的扁平读写函数，不用嵌套结构体（MSVC 按 C/C++ /W4 /WX 编译通过）；3.3 file 引脚带 sha256、按哈希存放的只读仓库、发布清单与加载校验、配方覆盖写哈希；3.6 样例补 sha256。除 C 头文件外均未编译
- **关联功能**: 第 2.1 版规格

### 13:27 - 导入第2.1版规格文档
- **修改文件**: `CLAUDE.md`, `docs/02~05`, `docs/06-v2.1-changes.md`
- **修改类型**: 修改
- **修改内容**: 按用户发来的 Guanwei-handoff-v2.1.zip 更新规格到第 2.1 版、任务清单到 66 条；保留本地任务状态和目录分层约定
- **关联功能**: 规格

### 13:14 - 任务包2/3与1.6、2.7代码（未编译）
- **修改文件**: `01视觉内核/gw_core/`（Image、Geometry、Graphics、UnitInterface、UnitRegistry、OrderedJson、FlowModel、FlowIo、PinResolver、BuiltinUnits、FlowValidator、FlowMigration、FlowEditor、Branding）、`01视觉内核/gw_sdk/include/gw_unit_c_api.h`、`09界面/gw_widgets/BrandTheme`、`10应用/gw_app`（翻译表/品牌包资源）、`tests/`（12 个新测试、测试插件、桩单元、样例流程 tests/data/flows/*.json）
- **修改类型**: 新增
- **修改内容**: Qt 被维护工具移除，按用户要求先写代码。2.2 只读引用计数 Image；2.3 游程 Region、Pose2D、四种图元；2.4 冻结接口头文件；2.5 注册表 + Qt 插件装载（元数据版本检查）；2.6 add/delay/fail 测试插件；3.1~3.7 保序 JSON 规范写法、方案读写、配方覆盖、作用域四规则校验、版本升级、两份样例、编辑撤销；1.6 翻译表与品牌包；2.7 C 接口草案（已用 MSVC 按 C/C++ 编译通过）。除 C 头文件外均未编译，任务状态标为“进行中”
- **关联功能**: 任务包 1/2/3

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
