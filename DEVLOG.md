# 开发记录

## [2026-11-19]

### 11:58 - 格式规则和提交前检查（1.3）
- **修改文件**: `.clang-format`, `.gitattributes`, `00工程底座/githooks/pre-commit`, `00工程底座/tools/format.sh`, `00工程底座/cmake/GwGitHooks.cmake`
- **修改类型**: 新增
- **修改内容**: 统一 clang-format 规则；pre-commit 钩子检查暂存区 C++ 文件格式，不合规拦下提交（已验证）；CMake 配置时自动设置 core.hooksPath；仓库统一 LF
- **关联功能**: 任务包 1

### 11:50 - 目录按层编号分开存放
- **修改文件**: 全部模块目录、`CMakeLists.txt`, `CLAUDE.md`, `docs/BUILD.md`
- **修改类型**: 重构
- **修改内容**: 按用户要求把模块放入 00工程底座、01视觉内核、02授权、03相机、04通信、05存储、06检测工具、09界面、10应用
- **关联功能**: 工程结构

### 11:45 - 工程骨架与CMake预设（1.1/1.2）
- **修改文件**: `CMakeLists.txt`, `CMakePresets.json`, `00工程底座/cmake/*.cmake`, `0x层目录/gw_*/`, `tests/`, `.gitignore`, `docs/BUILD.md`
- **修改类型**: 新增
- **修改内容**: 9 个 gw_ 模块与 tests 骨架；gw_core 为 DLL，两个单元模块为插件；presets 用 VS2026 生成器，`cmake --workflow --preset default` 一条命令配置编译测试；Qt 6.10.1、HALCON 26.05 版本在 GwOptions 固定并在配置时校验
- **关联功能**: 任务包 1

### 11:25 - 导入交接文档并检查环境
- **修改文件**: `CLAUDE.md`, `docs/01~05-*.md`, `docs/START-PROMPT.md`, `docs/ENVIRONMENT.md`
- **修改类型**: 新增
- **修改内容**: 从 Guanwei-handoff.zip 导入项目说明和五份规格文档；检查本机 MSVC / CMake / Ninja / git / Qt / HALCON / 海康 SDK，结果写入 ENVIRONMENT.md
- **关联功能**: 阶段 0 开工准备
