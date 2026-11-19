# 构建

## 一条命令：配置、编译 Debug、跑全部测试

```bash
cmake --workflow --preset default
```

`release` 工作流同理：`cmake --workflow --preset release`。默认预设用 Visual Studio 2026 生成器，不需要开发者命令行。

## 依赖从哪里找

| 依赖 | 固定版本 | 查找方式 |
|---|---|---|
| Qt | 6.10.1（`cmake/GwOptions.cmake` 的 `GW_QT_VERSION`） | `-DQt6_DIR=...`、`CMakeUserPresets.json`，或环境变量 `Qt6_DIR` |
| HALCON | 26.05（`GW_HALCON_VERSION`） | 环境变量 `HALCONROOT`；`GW_WITH_HALCON=AUTO/ON/OFF` |
| 测试框架 | Qt Test（随 Qt） | — |

版本不符时配置直接失败；临时放行加 `-DGW_ALLOW_VERSION_MISMATCH=ON`。

## 本机路径

不要把本机路径写进 `CMakePresets.json`。需要时在仓库根目录建 `CMakeUserPresets.json`（已在 `.gitignore`），继承 `msvc` 预设并设置 `Qt6_DIR`。

## 输出

`build/<预设>/bin/<配置>/`：程序、`gw_core.dll`、测试；插件在 `plugins/units/`。

## 目录

源码按层编号分开存放，见 `CLAUDE.md` 的“目录”一行。cmake 脚本在 `00工程底座/cmake/`。
