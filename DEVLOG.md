# 开发记录

## [2026-11-19]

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
