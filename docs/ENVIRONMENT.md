# 本机开发环境

> 检查时间：2026-11-19 11:25，Windows 11 Pro 10.0.22631 x64

## 结论

| 项 | 状态 | 版本 / 位置 | 备注 |
|---|---|---|---|
| Visual Studio | ✅ | Visual Studio Enterprise 2026（18.x），`C:\Program Files\Microsoft Visual Studio\18\Enterprise` | |
| MSVC 工具集 | ✅ | 默认 14.51.36231；另装 14.52 / 14.44 / 14.29 / 14.16 | C++20 可用 |
| CMake | ✅ | PATH 上 4.2.3（`E:\DevelopmentTools\cmake-4.2.2\bin`）；VS 自带 4.3.1-msvc1 | 支持 presets |
| Ninja | ⚠️ 不在 PATH | VS 自带 1.13.2：`...\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe` | 在 VS 开发者命令行里可用；presets 按此配置 |
| clang-format | ⚠️ 不在 PATH | VS 自带 22.1.3：`...\VC\Tools\Llvm\x64\bin\clang-format.exe` | 提交前检查脚本直接引用此路径 |
| git | ✅ | 2.52.0.windows.1，全局用户 `AgentZJH` | 项目目录尚未 `git init` |
| Qt | ⚠️ 版本与规格不符 | 6.10.1 msvc2022_64：`E:\DevelopmentTools\QT\6.10.1\msvc2022_64`（另有 6.8.3）；环境变量 `Qt6_DIR` 指向 6.10.1 | 规格要求 Qt 6.12 LTS，本机没有。Core / Gui / Widgets / Test / Concurrent / Svg / LinguistTools 模块齐全 |
| HALCON | ✅ | 26.05.0.0 Progress：`E:\DevelopmentTools\halcon\MvTec26\HALCON-26.05-Progress`；`HALCONROOT`、`HALCONARCH=x64-win64` 已设 | C++ 头文件和 `halconcpp.lib` 都在；用 `hrun` 跑 `read_image` 成功，说明有可用的开发许可（`license` 目录里没有 `license_*.dat`，许可来自别处，例如加密狗或浮动许可） |
| 海康相机 SDK | ✅ | MVS SDK V4.7.0：`E:\DevelopmentTools\HIKMV\MVS\Development`（`Includes\MvCameraControl.h`，`Libraries\win64\MvCameraControl.lib`）；x64 运行时 `C:\Program Files (x86)\Common Files\MVS\Runtime\Win64_x64` | 注意 PATH 上 32 位运行时排在 64 位前面，加载 DLL 时要先把 x64 目录置前 |
| 用户主目录下的 MVS 目录 | ℹ️ | `~\MVS`、`~\MvToolkit` 只有 Data / Log（运行数据，不是 SDK）；`~\MVSDK` 里是 VisionASM10，不是海康相机 SDK | |
| GenTL 生产者 | ✅ | `GENICAM_GENTL64_PATH` 已含海康 MVS、大恒 Galaxy、OPT、BSL | 走 GenICam / GenTL 路线时可直接用 |
| 测试框架 | ✅ | Qt Test（随 Qt 6.10.1） | vcpkg 里没有 GoogleTest，只有 doctest |
| Python | ℹ️ | 3.14.3 | 写辅助脚本用，不是产品依赖 |

## 缺少或需要确认的

1. **Qt 6.12 LTS 没装。** 本机是 6.10.1。是否先用 6.10.1 开发，版本固定在 presets 里，等 6.12 LTS 装好后再切换？
2. **Ninja、clang-format 不在 PATH。** 可以用 VS 自带的版本（presets 里写明路径或要求从 VS 开发者命令行启动），无需另装。
3. **目标硬件**（任务 9.5）不在本机检查范围：目标相机、无独显工控机、PLC。
