# 观微（Guanwei）机器视觉软件

这个文件是给 Claude Code 的项目说明。开始任何工作前先读完它，再读 `docs/` 下的全部文档。

## 项目是什么

一款随设备销售的机器视觉软件，客户主要是设备厂。能力覆盖 2D 对位、2D 检测、3D 检测、深度学习推理，行业面向 3C、半导体、新能源。
产品定位是无代码：工程师从工具库拖工具搭流程图、调参数，不写代码；操作员只看生产画面。

当前处于**阶段 0（技术验证）**，仓库是空的，从工程骨架开始。

## 已经定下、不要改的事

| 项 | 决定 |
|---|---|
| 语言与构建 | C++20，CMake（用 presets），MSVC，Windows x64 |
| 界面 | Qt 6.12 LTS，**Qt Widgets**，不用 QML（多数工控机没有独立显卡） |
| 算法 | HALCON，经 C++ 接口调用；HALCON 类型（HObject、HTuple）不出插件 |
| 深度学习 | 只做模型加载和推理，首版只支持 HALCON 深度学习训练的模型 |
| 命名 | 模块和命名空间统一 `gw` 前缀：gw_core、gw_units_halcon、gw_units_logic、gw_devices、gw_comm、gw_store、gw_widgets、gw_app、gw_license、tests |
| 目录 | 按层编号分开存放（2026-11-19 用户定）：`00工程底座`（cmake 脚本、钩子、工具脚本）、`01视觉内核`/gw_core、`02授权`/gw_license、`03相机`/gw_devices、`04通信`/gw_comm、`05存储`/gw_store、`06检测工具`/gw_units_halcon 与 gw_units_logic、`09界面`/gw_widgets、`10应用`/gw_app、`tests`；新模块放进对应编号目录，不混放 |
| 依赖方向 | gw_core 只依赖 Qt Core，不依赖界面；界面只通过 gw_core 的接口访问引擎 |
| 流程模型 | 结构化嵌套块（顺序、循环、分支、并行），不做自由连线，流程图自动排版 |
| 引脚 | 输入和参数统一成引脚：常数、关联上游、附属文件三选一 |
| 插件 | 自己的单元用 C++ 接口加 Qt 插件机制；对外另做一层 C 接口开发包（阶段 0 只出头文件草案） |
| 分支画法 | 首版做 A 侧向支路和 B 左右两列再汇合，按结构自动选 |

单元接口和流程文件格式的第 2.1 版已于 2026-11-19 冻结，见 `docs/02-unit-interface.md`、`docs/03-flow-file-format.md` 和 `docs/06-v2.1-changes.md`（有出入时以 06 为准）。
要改这两份规格，先停下来说明原因并征得同意，不要自行改动。

## 开工前先做的事

1. 检查本机开发环境并把结果写进 `docs/ENVIRONMENT.md`：
   - Visual Studio / MSVC 版本、CMake 版本、Ninja 是否可用
   - Qt 是否已安装、版本、安装路径（常见位置 `C:\Qt`）
   - HALCON 是否已安装、版本、`HALCONROOT` 环境变量、是否有可用许可
   - 相机 SDK：用户主目录下有 `MVS`、`MVSDK`、`MvToolkit` 目录，可能是海康相机 SDK，确认版本和头文件、库的位置
   - git 是否可用
2. 缺什么就列出来问用户，**不要自行下载安装大型软件**（Qt、HALCON、Visual Studio），也不要伪造或绕过任何许可。
3. HALCON 或 Qt 暂时没有时，先做不依赖它们的部分（gw_core 的数据类型、流程模型、读写、引擎和测试只需要 Qt Core；连 Qt 都没有时停下来问）。

## 怎么推进

- 按 `docs/05-phase0-tasks.md` 的编号和依赖顺序做，先做任务包 1、2、3。
- 每完成一条任务：代码、测试、在任务清单里把状态改成已完成，并提交一次 git。
- 每条任务以清单里的“完成标准”为准，达不到就不算完成。
- 遇到规格没写清楚的地方，先提出问题和你的建议，不要猜。

## 工程规范

- C++20；头文件用 `#pragma once`；命名空间 `gw`。
- 第三方库固定版本；测试框架用 Qt Test 或 GoogleTest，选一个后全项目统一。
- gw_core 和每个单元必须有单元测试；每个工具单元配一组仿真图像和期望结果，放在 `tests/data/`。
- 统一代码格式（仓库根目录放 `.clang-format`），提交前检查。
- 界面文字全部走翻译表，代码里不写死品牌名和颜色（产品要支持贴牌）。
- 注释和提交信息用中文或英文都可以，同一个文件内保持一致。
- 不要把许可文件、密钥、客户图像提交进仓库。

## 文档索引

- `docs/01-decisions.md`：产品和技术决定、总体架构、分阶段路线
- `docs/02-unit-interface.md`：单元插件接口（第 2 版，已冻结）
- `docs/03-flow-file-format.md`：流程文件格式（第 2 版，已冻结）
- `docs/04-flow-editor.md`：流程编辑器的界面和调试能力、配方与通信规则
- `docs/05-phase0-tasks.md`：阶段 0 的 66 条任务
- `docs/06-v2.1-changes.md`：第 2 轮评审的结论和第 2.1 版新增的约定
- `docs/START-PROMPT.md`：第一次启动时可以直接粘贴的指令
