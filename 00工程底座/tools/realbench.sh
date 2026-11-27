#!/bin/bash
# 20261121 ZJH 真图基准全量跑一遍并出一张表（每组一行：找到几张、个数对不对、最慢一张多少毫秒、精度、训练用时）。
# 改了轮廓匹配的查找 / 训练之后都跑它，和上一轮的表逐组比——只盯着正在改的那一组，别的组坏了看不见。
# 用法: bash 00工程底座/tools/realbench.sh [配置.json] [输出目录] [上一轮的表]
#   配置缺省 ../GuanweiVision-build/realbench/bench.json（现场图不进仓库，配置跟着编译目录走）
#   配置最外层写 "maxMs": 100 时，哪一组最慢的一张超了就在表里标“超”
#   环境变量 GW_TABLE_ONLY=1：不重跑，只拿上次的输出重新出表
#   环境变量 GW_BENCH_BIN：用哪个目录里的 tst_shape_real.exe（缺省是这个仓库自己的编译目录）；要拿改之前的程序
#   跑一遍当基准时，先把 exe 拷到别处再指过去——编译会把原来那个换掉
# 一组一个进程：一组训练失败不连累后面的；每组最多 6 分钟
# 跑的时候机器要闲：训练里有按“找一次要多久”做决定的地方，同时有别的编译、用例在跑，结果会不一样
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
# 20261127 ZJH 编译目录跟着仓库目录名走（和 CMakePresets 的 ${sourceDirName}-build 一致；原来写死 GuanweiVision-build，
# 在别的目录名的工作区、克隆里跑的是主目录那份程序）；现场图的配置还在主目录的编译目录里，没有再去那边找
BUILD="$ROOT/../$(basename "$ROOT")-build"
[ -f "$BUILD/realbench/bench.json" ] || [ -n "${1:-}" ] || set -- "$ROOT/../GuanweiVision-build/realbench/bench.json" "${2:-$BUILD/realbench/out}" "${3:-}"
CFG="${1:-$BUILD/realbench/bench.json}"
OUT="${2:-$BUILD/realbench/out}"
PREV="${3:-}"
CONFIG="${GW_CONFIG:-Release}"
mkdir -p "$OUT"
# Qt、HALCON 的 DLL 目录放进 PATH（要换成 /e/... 这种写法：E:/... 里的冒号会被当成 PATH 的分隔符，exe 起不来、返回 127）
QT_BIN="$(cygpath -u "${Qt6_DIR:-E:/DevelopmentTools/QT/6.12.0/msvc2022_64/lib/cmake/Qt6}/../../../bin")"
HALCON_BIN="$(cygpath -u "$HALCONROOT/bin/x64-win64")"
export PATH="$QT_BIN:$HALCON_BIN:$PATH"
cd "${GW_BENCH_BIN:-$BUILD/msvc/bin/$CONFIG}" || exit 1
if [ -z "${GW_TABLE_ONLY:-}" ]; then
: > "$OUT/all.txt"
python -I -c "
import json, io, sys
for s in json.load(io.open(sys.argv[1], encoding='utf-8'))['sets']:
    sys.stdout.buffer.write((s['name'] + '\n').encode('utf-8'))
" "$CFG" > "$OUT/names.txt"
while IFS= read -r name; do
  name="${name%$'\r'}"
  rm -f "$OUT/one.raw"
  GW_REAL_BENCH="$CFG" GW_REAL_SET="$name" GW_REAL_VERBOSE=1 QTEST_FUNCTION_TIMEOUT=7200000 \
    timeout 360 ./tst_shape_real.exe -maxwarnings 0 -o "$OUT/one.raw,txt" >/dev/null 2>&1
  echo "#### $name rc=$?" >> "$OUT/all.txt"
  iconv -c -f gbk -t utf-8 "$OUT/one.raw" 2>/dev/null | sed 's/^QINFO  : TstShapeReal::realImages() //' >> "$OUT/all.txt"
done < "$OUT/names.txt"
fi
python -I - "$OUT/all.txt" "$OUT/table.txt" "$PREV" <<'EOF'
import io, re, sys
d = {}; order = []
for l in io.open(sys.argv[1], encoding="utf-8", errors="ignore"):
    if l.startswith("#### "):
        n = l[5:].rsplit(" rc=", 1)[0]
        if n not in d:
            d[n] = {}; order.append(n)
        continue
    m = re.match(r"\[(.+?)\] (.*)", l)
    if not m or m.group(1) not in d:
        continue
    v, t = d[m.group(1)], m.group(2)
    if (x := re.match(r"全图找到 (\d+)/(\d+) 张", t)): v["found"] = "%s/%s" % x.groups()
    if (x := re.match(r"最慢一张 (\d+) ms", t)): v["slow"] = int(x.group(1)); v["over"] = "超过" in t
    if (x := re.match(r"个数全对 (\d+)/(\d+)", t)): v["cnt"] = "%s/%s" % x.groups()
    if (x := re.match(r"训练 (\d+) ms", t)): v["train"] = int(x.group(1))
    if (x := re.match(r"干净：找到 (\d+)，没找到 (\d+)；位置 rms ([\d.na]+) px", t)) and int(x.group(1)) > 0: v["rms"] = x.group(3)
rows = []
for n in order:
    v = d[n]
    rows.append("%s | 找到 %s | 个数 %s | rms %s | 最慢 %s ms%s | 训练 %s ms" % (
        n, v.get("found", "训练失败"), v.get("cnt", "-"), v.get("rms", "-"), v.get("slow", "-"),
        " 超" if v.get("over") else "", v.get("train", "-")))
prev = {}
import os
if len(sys.argv) > 3 and sys.argv[3] and os.path.exists(sys.argv[3]):
    for l in io.open(sys.argv[3], encoding="utf-8", errors="ignore"):
        f = l.strip().split(" | ")
        if len(f) >= 4:
            prev[f[0]] = f[1:4]
out = []
for r in rows:
    f = r.split(" | ")
    # 和上一轮比：找到张数、个数、精度变了的标出来（用时会抖，不比）
    out.append(r + ("  <<< 变了，上一轮 " + " | ".join(prev[f[0]]) if f[0] in prev and prev[f[0]] != f[1:4] else ""))
io.open(sys.argv[2], "w", encoding="utf-8").write("\n".join(out) + "\n")
sys.stdout.buffer.write(("\n".join(out) + "\n").encode("utf-8"))
EOF
