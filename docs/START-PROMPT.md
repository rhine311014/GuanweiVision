# 第一次启动时粘贴给 Claude Code 的指令

在这个文件夹里启动 Claude Code 后，把下面这段粘贴进去：

---

请先读 `CLAUDE.md` 和 `docs/` 下的全部文档，然后按顺序做三件事：

1. 检查本机开发环境（MSVC、CMake、Ninja、git、Qt、HALCON、相机 SDK），把结果写进 `docs/ENVIRONMENT.md`。缺什么列出来告诉我，不要自行下载安装 Qt、HALCON、Visual Studio 这类大型软件。
2. 告诉我你对项目的理解，以及规格里你认为没写清楚或有矛盾的地方。
3. 等我确认环境没问题后，从 `docs/05-phase0-tasks.md` 的任务 1.1 开始，按依赖顺序做任务包 1、2、3。每完成一条任务就跑测试、更新任务状态、提交一次 git，并告诉我做了什么。

单元接口和流程文件格式已经冻结，要改先问我。

---
