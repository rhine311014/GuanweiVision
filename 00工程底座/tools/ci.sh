#!/bin/sh
# 20261119 ZJH 本地自动构建和测试（任务 1.4）
# 把 HEAD 对应的提交检出到独立工作树 <CI 目录>/src，跑 cmake --workflow --preset default，
# 结果追加到 <CI 目录>/history.tsv，完整日志在 <CI 目录>/logs/。post-commit 钩子在后台调用本脚本，也可手动运行。
# CI 目录缺省是仓库同级的 <仓库名>-build/ci（见 ci-dir.sh）
# 以后接入服务器 CI 时直接调用同一个工作流预设即可。

# 20261119 ZJH 从 git 钩子启动时会继承 GIT_INDEX_FILE 等变量（相对路径），对独立工作树执行 git 会出错，先清掉
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_EDITOR GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_AUTHOR_DATE

ROOT=$(git rev-parse --show-toplevel) || exit 1  # 20261119 ZJH 主仓库根目录
. "$ROOT/00工程底座/tools/ci-dir.sh"              # 20261119 ZJH CI_DIR：CI 工作目录（仓库外）
LOCK="$CI_DIR/lock"                              # 20261119 ZJH 互斥锁目录，同一时刻只跑一个
PENDING="$CI_DIR/pending"                        # 20261119 ZJH 运行期间又有新提交时的排队标记
mkdir -p "$CI_DIR/logs"

# 20261119 ZJH 超过 2 小时的锁视为上次异常退出遗留，清掉
find "$CI_DIR" -maxdepth 1 -name lock -type d -mmin +120 -exec rmdir {} \; 2>/dev/null
# 20261119 ZJH 抢锁失败说明正在跑，记个排队标记让正在跑的那次结束后再跑一轮最新提交
if ! mkdir "$LOCK" 2>/dev/null; then
    touch "$PENDING"
    echo "ci: already running, queued"
    exit 0
fi
trap 'rmdir "$LOCK" 2>/dev/null' EXIT  # 20261119 ZJH 无论怎样退出都释放锁

# 20261119 ZJH 循环：跑完一轮后若有排队标记，再跑一轮最新 HEAD
while :; do
    rm -f "$PENDING"
    SHA=$(git -C "$ROOT" rev-parse HEAD)            # 20261119 ZJH 要验证的提交
    SHORT=$(git -C "$ROOT" rev-parse --short HEAD)  # 20261119 ZJH 短哈希，用于文件名
    SRC="$CI_DIR/src"                               # 20261119 ZJH 独立工作树，不碰开发者的工作区
    # 20261119 ZJH 首次创建工作树，之后只切换到新提交（增量编译）
    if [ ! -d "$SRC/.git" ] && [ ! -f "$SRC/.git" ]; then
        git -C "$ROOT" worktree add -q --detach "$SRC" "$SHA" || exit 1
    else
        git -C "$SRC" checkout -q --detach "$SHA" || exit 1
    fi

    LOG="$CI_DIR/logs/$(date +%Y%m%d_%H%M%S)_$SHORT.log"  # 20261119 ZJH 本轮完整日志
    START=$(date +%s)                                      # 20261119 ZJH 计时起点
    # 20261119 ZJH 日志开头记下关键环境，排查“钩子环境和交互环境不一致”类问题
    {
        echo "commit: $SHA"
        echo "cmake: $(command -v cmake)"
        echo "Qt6_DIR: $Qt6_DIR"
        echo "HALCONROOT: $HALCONROOT"
        echo "----"
    } >"$LOG"
    (cd "$SRC" && cmake --workflow --preset default) >>"$LOG" 2>&1
    RC=$?                                                  # 20261119 ZJH 工作流退出码，0 为通过
    DUR=$(($(date +%s) - START))                           # 20261119 ZJH 耗时秒数

    # 20261119 ZJH 取 ctest 的汇总行，例如 "100% tests passed, 0 tests failed out of 3"
    SUMMARY=$(grep -E "tests passed|tests failed" "$LOG" | tail -1)
    [ -z "$SUMMARY" ] && SUMMARY="(no test summary: configure or build failed)"
    # 20261119 ZJH 结论
    if [ "$RC" -eq 0 ]; then RESULT=PASS; else RESULT=FAIL; fi
    # 20261119 ZJH 追加一行历史：时间 提交 结论 耗时 测试汇总 日志文件
    printf '%s\t%s\t%s\t%ss\t%s\t%s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$SHORT" "$RESULT" "$DUR" "$SUMMARY" \
        "$(basename "$LOG")" >>"$CI_DIR/history.tsv"

    # 20261119 ZJH 没有排队的新提交就结束
    [ -f "$PENDING" ] || break
done
