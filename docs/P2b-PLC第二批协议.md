# P2b PLC 第二批协议：三菱 MC 3E ASCII、Modbus TCP

> 2026-11-26 用户在 guanweivision 频道说“加仓库，开始做”，云端挑了这一项：开发计划待定 1 和 docs/05 第 1 节把 Modbus TCP、MC ASCII 列为“不进首批”，
> 用户的 AlignSim 两种都能当 PLC，本地能直接联调；改动只在通讯层、PLC 设置和 PLC 页一格，不碰检测工具、读码、上位机接口。
> 云端写、本地编译验收（云端没有 MSVC、Qt 6.12、HALCON）。小的取舍记在待确认 B1 ~ B7（云端写的时候是 400 ~ 406，合进主线时和主线撞号，改成 B 开头）。
> **2026-12-03 本地合入、编译验收**（第 5 节）。合入时跟着主线改了三处，下面的正文已照改：地址范围检查并进主线那一套
> （`checkRange` 纯虚、读写前查一次整段、上限统一在 `plc_kind::maxAddress`）；连接设置的界面主线已挪到〔系统设置〕→ 通信页，
> 站号那一格加在那里；三菱 ASCII 一次最多 480 点（照 FX5 的上限取小的）。

## 1. 做什么、不做什么

| 做 | 不做 |
|---|---|
| 三菱 MC 3E 帧 ASCII（以太网 TCP）：批量读 0401、批量写 1401，字单位，D / W / R / ZR | MC 1E / 4E 帧、位软元件、随机读写 |
| Modbus TCP：读保持寄存器 03、写多个寄存器 16，带站号 | 线圈、输入寄存器、Modbus RTU / 串口、Modbus ASCII |
| PLC 页协议下拉加两项；Modbus 时多一格“站号”，端口缺省 502 | 别的协议（欧姆龙 FINS、西门子 S7 等） |
| 地址写不进请求的不发（原来 MC 二进制超 3 字节会截断，一起修） | — |

握手、寄存器表、指令码、字序、结果区这些都在协议之上，**一律不变**：PLC 页、寄存器表导出、AlignSim 脚本照旧用。

## 2. 帧格式

### MC 3E ASCII（kind = `mc3eascii`）

- 请求：`5000` `00` `FF` `03FF` `00` + 长度（4 位十六进制，定时器起到帧尾的字符数）+ 定时器 `0004` + 指令 `0401`/`1401` + 子指令 `0000` + 软元件 2 字符 + 首地址 6 位 + 点数 4 位十六进制 + （写）每字 4 位十六进制。
- 软元件：`D*`、`W*`、`R*`、`ZR`；地址 D、R 写十进制，W、ZR 写十六进制（待确认 B1）。
- 回复：`D000` `00FF03FF00` + 长度 + 结束码 4 位 + 数据；结束码不是 0 时后面是错误信息，整帧收齐、连接不断，原因带码。
- 对方回二进制（第一个字节 0xD0）：直接判错，说“PLC 设成了二进制，要改成 ASCII 或改选二进制协议”。
  结束码 C050 在 ASCII 下的意思是“请求里有 PLC 转不成数的字符”（不是 PLC 设成了二进制——那样它回不出 ASCII 帧）。
- 回复的长度字段比一次最多能读的还长：当场判错，不等。
- 一次最多 480 点，超了自动拆（Q / L / iQ-R 的 ASCII 字单位是 960，FX5 的 SLMP ASCII 是 480，取小的）。

### Modbus TCP（kind = `modbus`）

- 请求：事务号（每次加 1）+ 协议号 0 + 长度 + 站号 + PDU；读 `03 地址 个数`，写 `10 地址 个数 字节数 数据`；全部高字节在前。
- 地址是协议地址，从 0 起（PLC 手册写 40001 的是 0）；寄存器名 `HR`，寄存器表导出写成 HR100（待确认 B2）。
- 32 位数照全局约定低字在前；PLC 要高字在前时用工位握手区的“字序”设置（docs/11 D2b，原来就有）。
- 回复的事务号、站号、功能码、协议号对不上算错（断开重连，流可能错位）；异常回复（功能码 | 0x80）整帧收齐、连接不断，原因带异常码和中文说明。
- 一次最多 123 个（写的上限，读也按这个拆）；地址只能 0 ~ 65535，一段跨过 65535 的不发、原因说清、连接照用。
- 站号 0 ~ 255，缺省 1（待确认 B3）。

## 3. 改了哪些文件

| 文件 | 改动 |
|---|---|
| `04通信/comm/include/gw/comm/PlcCodec.h`、`src/PlcCodec.cpp` | 新 `McAsciiCodec`、`ModbusTcpCodec`，各自实现 `checkRange`（上限从 `plc_kind::maxAddress` 取）；`makeCodec` 多一个站号参数（有缺省值，原调用不用改） |
| `04通信/comm/src/PlcLink.cpp` | 建编解码时传站号（读写前查整段是主线原有的）；发请求前清残留字节加了时限 |
| `01视觉内核/core/…/PlcSettings.h`、`src/PlcSettings.cpp` | kind 多两种；Modbus 软元件只有 HR；`nUnitId`（json 键 `unitId`，只在 Modbus 时写，别的协议读到也不留）；`maxAddress` 加两种协议的上限 |
| `10应用/app/src/SystemSettings.cpp` | 〔系统设置〕→ 通信页多一格“站号”（只在 Modbus 时能填）；换成 Modbus 且端口没填（或还是上一种协议的缺省端口）时填 502；端口、软元件悬停说明补一句 |
| `10应用/app/src/SetupView.cpp` | 寄存器表导出：Modbus 时连接那一行带上站号、注明地址从 0 起 |
| `tests/comm/PlcTestServer.*` | 假 PLC 加 MC ASCII、Modbus 两种；`setRegisterLimit` 造“小 PLC” |
| `tests/comm/tst_plc_codec.cpp` | 6 条新用例；原来拿 `modbus` 当“不认识的协议”的那句改成 `s7` |
| `tests/comm/tst_plc_agent.cpp` | `detect` 多两行（mc3eascii、modbus）；新 `secondBatchLink` 两行 |
| `tests/app/tst_ui_p2.cpp` | PLC 页选 Modbus：端口 502、HR、站号能改、撤销 |
| `tests/app/tst_alignsim.cpp` | 多两行，要本地设环境变量才跑（第 4 节） |

## 4. 给本地的测试计划

### 拿改动

```bash
git fetch origin claude/project-thread-2op6nr
git switch -c plc-second-batch FETCH_HEAD   # 或在本地 main 上：git merge FETCH_HEAD
```

基于 GitHub 上的 main（1a238e5）。和本地 main 可能冲突的只有 `docs/待确认.md`、`docs/进度.md` 末尾各追加的几行（两边都往表尾加，保留两边即可）；`SetupView.cpp` 只动了 PLC 连接那几十行。

### 编译、跑用例

```bash
cmake --preset msvc
cmake --build --preset release
ctest --preset release -R "tst_plc_codec|tst_plc_agent|tst_ui_p2|tst_model|tst_ui_plc|tst_alignsim"
ctest --preset release          # 全部
```

预期：

| 用例 | 预期 |
|---|---|
| `tst_plc_codec` | 全过；新的 `mcAsciiRequestText`、`mcAsciiParseReply`、`modbusRequestBytes`、`modbusParseReply`、`addressRange`、`settingsJsonSecondBatch` 都过 |
| `tst_plc_agent` | 全过；`detect` 四行（mc3e、kvlink、mc3eascii、modbus），`secondBatchLink` 两行 |
| `tst_ui_p2` | `plcPage` 过（多了 Modbus 那段） |
| 其余 | 和合并前一样全过（PLC 设置原有的 kind 读写、寄存器表导出不变） |
| `tst_alignsim` | 没设变量时新两行 SKIP |

### AlignSim 联调（可选）

1. 打开 AlignSim 的 `config/app_config.json`，在界面上分别切到 MC ASCII、Modbus TCP，看 `comm.protocol` 存成几号。
2. 设环境变量后跑：

```bash
set GW_ALIGNSIM_DIR=<AlignSim.exe 所在目录>
set GW_ALIGNSIM_PROTO_MCASCII=<上一步看到的号>
set GW_ALIGNSIM_PROTO_MODBUS=<上一步看到的号>
set GW_ALIGNSIM_COUNT=200
ctest --preset release -R tst_alignsim -V
```

预期：四行都过，每行 200 次检测回显、结果码、拍照号逐条对上。Modbus 端口缺省 502，ASCII 缺省 7111，可用 `GW_ALIGNSIM_PORT_MODBUS`、`GW_ALIGNSIM_PORT_MCASCII` 改。
注意：AlignSim 的观微握手脚本按 D100 写；Modbus 下同一个数就是 HR100（协议地址 100）。如果 AlignSim 的 Modbus 把 40001 当 1 号，回显会错位，带回来定（待确认 B2）。

### 在软件里过一遍

顶栏〔系统设置〕→ 通信页：协议选“Modbus TCP” → 端口变 502、软元件 HR、站号 1 能改 → 填 AlignSim 的 IP → 状态变“已连接” → 到调机〔PLC 指令清单〕手动发“查当前品种”看到回显、结果码 1 → Ctrl+Z 回到原来的协议。三菱 MC 3E ASCII 同样走一遍（端口照 AlignSim 填）。

### 出错带回什么

- 失败用例的完整输出（`ctest -V -R <用例名>`），尤其 `QCOMPARE` 的实际值和期望值。
- 编译错误：第一条 error 的完整文字和文件行号（云端没编译过，MSVC 下可能有小毛病）。
- 格式钩子拦下时：`sh 00工程底座/tools/format.sh` 改了哪些行（云端用的 clang-format 18，和 VS 带的 22 对齐方式可能差一点）。
- AlignSim 联调错位时：AlignSim 日志里观微发来的头几帧原始字节。

## 5. 本地合入和验收（2026-12-03）

- MSVC Release 第一次就编过；`tst_plc_codec`、`tst_plc_agent`、`tst_ui_p2`、`tst_ui_plc` 都过。主线里原来拿 `modbus` 当“不认识的协议”的
  `tst_model::jsonValidation` 改用 `s7`。
- **AlignSim 联调**（用户自己写的假 PLC，独立实现）：三菱 MC 3E 二进制（7110）、基恩士上位链路（8501）、三菱 MC 3E ASCII（7111）、
  Modbus TCP（502）各 200 次检测，回显、结果码、拍照号逐条对，四种都是 200 / 200、回复不对或超时 0、平均 28 ~ 29 ms、最慢 38 ~ 45 ms。
  AlignSim 的协议号：MC ASCII = 1、Modbus TCP = 5。Modbus 下 AlignSim 把 HR100 当协议地址 100（和观微一样从 0 起），握手脚本不用改。
- 独立评审：必须改 1 条（ASCII 收到结束码 C050 时报的原因写反了），建议改的改了 10 条（待确认 B8）。
- 还没验的：真 PLC（ZR 在 ASCII 里写十六进制、FX5 走 ASCII、PLC 设成二进制时观微发 ASCII 的表现）；
  假 PLC 的 MC ASCII 只认 D，W / ZR / R 只有编解码的逐字符断言，没过线；W 软元件的地址在界面和导出表里按十进制显示（待确认 B9）。
