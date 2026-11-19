# 20261119 ZJH 配置时自动安装仓库的 git 钩子（提交前格式检查、提交后自动构建测试）
# 做法：把 core.hooksPath 指向 00工程底座/githooks，钩子脚本随仓库版本管理

find_package(Git QUIET)  # 20261119 ZJH 没有 git 时静默跳过
# 20261119 ZJH 只有源码目录是 git 仓库时才安装
if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" config core.hooksPath "00工程底座/githooks"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        RESULT_VARIABLE nGitResult)
    # 20261119 ZJH 安装失败只告警，不影响编译
    if(NOT nGitResult EQUAL 0)
        message(WARNING "Guanwei: failed to set git core.hooksPath")
    endif()
endif()
