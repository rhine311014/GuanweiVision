# 构建

## 一条命令：配置、编译 Debug、跑全部测试

```bash
cmake --workflow --preset default
```

`release` 工作流同理：`cmake --workflow --preset release`。默认预设用 Visual Studio 2026 生成器，不需要开发者命令行。

## 依赖从哪里找

| 依赖 | 固定版本 | 查找方式 |
|---|---|---|
| Qt | 6.12.0（`cmake/GwOptions.cmake` 的 `GW_QT_VERSION`） | `-DQt6_DIR=...`、`CMakeUserPresets.json`，或环境变量 `Qt6_DIR` |
| HALCON | 26.05（`GW_HALCON_VERSION`） | 环境变量 `HALCONROOT`；`GW_WITH_HALCON=AUTO/ON/OFF` |
| 测试框架 | Qt Test（随 Qt） | — |

版本不符时配置直接失败；临时放行加 `-DGW_ALLOW_VERSION_MISMATCH=ON`。

## 本机路径

不要把本机路径写进 `CMakePresets.json`。需要时在仓库根目录建 `CMakeUserPresets.json`（已在 `.gitignore`），继承 `msvc` 预设并设置 `Qt6_DIR`。

## 输出

编译输出不放在仓库里，放在和仓库同级的 `<仓库名>-build/` 下（本机是 `E:\DevelopmentTools\GuanweiVision-build\`），仓库里只有源码和文档：

| 位置 | 内容 |
|---|---|
| `<仓库名>-build/msvc/bin/Release/` | 主程序 `guanwei.exe`、命令行 `gw-cli.exe`（双击就能开）、用例 |
| `<仓库名>-build/msvc/bin/Debug/` | 同上，调试版 |
| `<仓库名>-build/ci/` | 提交后自动构建用的工作树、历史和日志 |

整个 `<仓库名>-build/` 随时可以删，重新配置编译就回来。核心库都是静态库，不单独出 DLL。

编译后会用 windeployqt 把 Qt 运行库拷到程序旁边，所以 bin 下的程序双击就能开；HALCON 的 bin 目录要在 PATH 上（装 HALCON 时已加），VC++ 运行库不拷（装了 VS 或 VC++ 运行库的机器都有）。用例的 PATH 由 CTest 自动加。主程序和命令行用 `--data <目录>` 指定数据根，缺省程序所在目录（方案、记录、图、日志、用户都在它下面），所以 bin 下自己编的程序和装好的程序各用各的数据；主程序第一次开机会把 `%ProgramData%/Guanwei` 里老版本的方案、用户、记录复制过来。

## 目录

源码按层编号分开存放，见 `CLAUDE.md` 的“目录”一节。cmake 脚本在 `00工程底座/cmake/`。

## 提交前检查和自动构建

CMake 配置时会把 git 钩子目录设为 `00工程底座/githooks`：

- **pre-commit**：暂存区里的 C++ 文件不符合 `.clang-format` 就拦下提交。修复：`sh 00工程底座/tools/format.sh`。
- **post-commit**：在后台把刚提交的版本检出到仓库外的 `<仓库名>-build/ci/src`（环境变量 `GW_CI_DIR` 可改），跑 `cmake --workflow --preset default`。设置 `GW_SKIP_CI=1` 可跳过。

查看结果（最近一次失败时退出码为 1）：

```bash
sh 00工程底座/tools/ci-status.sh
```

完整日志在 `<仓库名>-build/ci/logs/`。

## 夜间用例

`tst_runner` 里的“连续 10 万拍无泄漏”平时跳过，设环境变量后才跑：

```bash
GW_NIGHTLY=1 ctest --preset release -R tst_runner
```
