# 从本地回放核验一局

想核对一次判分，可以先用内置示例和陪练打带审计记录的比赛，再把终端打印的核验命令复制出来。在仓库根目录或单游戏离线包根目录运行。需要 Python 3.10+，除机器人小队外还需要支持 C++17 的 g++。Windows 可将 `python` 换成 `py -3`。

```sh
python -m arena.play dungeon --audit
python -m arena.audit output/A/0001.json
python -m arena.audit output/A/0001.json --compare output/B/0001.json
```

把 A、B 换成各自输出目录名。第一行会运行程序，请只使用可信源码。`--bot` 可指定自己的交卷。批量对战也可录制，例如下面的命令会得到两份不同种子的 JSON。

```sh
python -m arena.public_match --game chain --opponents brawler anchor --map meadow_village --seed 20000 --games 2 --audit
```

**单局核验**从本地规则、初始条件和记录的动作重模拟裁判。不会读取交卷代码，不会重新运行选手，也不复测执行时限。**两局比对**先分别核验，再对比初始条件和逐回合数据，适合找相同设置的两次运行从何处分歧。退出码 0 表示核验或比对通过，1 表示失败。错误前缀区分第一份核验、第二份核验和两局比对。回合、席位从 0 开始，初始帧索引为 0。`turn=214 inputs[3]` 指第 215 次决策的第四席输入。原生裁判自身的故障历史可能从 1 开始。

默认校验录制裁判二进制的 SHA-256，纯 Python 游戏校验裁判源码集合。重编译或更换平台后可显式加 `--allow-different-referee`，仅放宽裁判指纹检查。协议、规则、帧和数值仍按原标准核对，不加浮点容差。相同种子不保证再次启动选手会产生相同动作。规则变更时请在匹配的项目版本核验。原版练习包可能落后于当前裁判，例如 Smash 的 `sm-1.1` 和 `sm-1.3` 不可互换。

## 八个本地入口

| 命令 ID | 适配器与输入 | 额外核对与边界 |
|---|---|---|
| `chain` | `audit_step`，七个数值控制量或故障占位 | 初始化、写入尝试、限幅前输入、实际动作、事件、终局与百分制显示分 |
| `element` | 同一锁步循环，使用元素自己的 UTF-8 编码和动作字典 | 裁判判定的有效动作与公平份额计分 |
| `element-teams` | 同上，按席位记录、按队结算 | 出生顺序、阵型格、队伍信号。忽略从程序注释翻译的信号字幕 |
| `knockback` | `audit_native`，保留成功回应中归一化前的 order | Python 风格观测编码、解码后动作摘要、状态摘要、连续失误和退出 |
| `smash` | 同一 C++ 驱动，已解码输入 | 复用原生 Engine 检查物理帧、状态、失误与排名 |
| `mech` | 同上，保留机甲配装与双方席位 | 原生引擎复算配装、战局和队伍结果 |
| `dungeon` | `audit_dungeon`，按小队记录已解码指令 | 复建机器人、视野、累计失误、单元程序错误、状态与击杀归属 |
| `escort` | `audit_escort`，12 席 A1 动作，外部席 Q1 观测 | 原生验证器、队内消息、帧、推进和名次积分。内置陪练在裁判内决策，无 Q1 包，观测摘要为 null |

每条记录对应一次决策，内含多个物理 tick 的游戏按裁判输出的帧、事件及可用状态摘要核对。没有额外虚构逐 tick 奖励。锁步故障从当回合起使用空动作，后续不再请求。受监督原生协议区分程序错误、超时、坏回答和退出。机器人小队沿用原 runner 的合并故障类别。护送的无效响应或超时会中止原局，不能产生一份通过核验的完整记录。故障分类来自录制，重模拟只能检查该分类下的处理结果。不会用摘要推断进程是否真的收到包、何时退出或是否超时。

## 文件与信任边界

- 仅显式加 `--audit` 才写入 JSON 的 `AUDIT` 字段，沿用原有 `aae.replay/1`、原生或护送回放外壳。击退擂台和 Smash 的审计版 JSON 用该字段替代包含原始回应的 `records`。离线 HTML 不内嵌 `AUDIT`。普通旧回放仍能观看，缺审计输入的文件会报错。原链球 `aae.chain.audit/2` 与 `python -m arena.audit_chain` 继续可用。
- 核验范围是单局 JSON 中的裁判行为与结算。另存的 `summary.json`、榜单、进程计时、皮肤、字幕和调试信息不在核验范围内。无签名的摘要不能证明来源，也不能防止同时改写数据和摘要。只核验可信本地文件。
- 记录含种子、规则、动作和队内信息。部分 3D 查看器直接读取 JSON，`server.py` 可以提供 `output/` 下的文件。**不要将隐藏测评或私密对局放入此公开练习流程、选手工作区或可访问的回放目录。** 无需修改练习包、线上目录或历史成绩。

## 新游戏怎么接入

1. 在 `arena/audit.py` 的 `ADAPTERS` 用本地游戏 ID 注册协议和受信任模块，沿用同类协议的适配器。文件中的字符串不能指定可执行程序或导入路径。若游戏有新的外壳，在核心的帧访问和格式校验中明确注册。裁判协议或动作语义不兼容时更新版本。
2. 从实际 runner 取值。用 `audit.begin(game_id, seed, fingerprint, meta)` 创建 `aae.audit/1`，用 `audit.record(trace, observations, inputs)` 按席位追加每次决策。观测摘要取自协议实际字节，未请求填 null。输入是裁判可重放的最小值，需保留会影响结果的故障和动作精度。结束时写 `trace['settlement']`，包含和对局入口相同的 `scores`、`kills`、`ranks`，再将 trace 放进 JSON。
3. 适配器实现 `async verify(game, doc, seed, allow_different)`。从可信本地配置重建初始状态，用 `audit.identity` 校验裁判，逐步调用 `audit.inputs_at`、实际引擎和 `audit.transition`，用 `audit.check` 比较观测、事件、故障及结果，返回复算的结算。共用入口检查记录版本、帧数、结算，负责差异定位和两局比对。不要从回放加载代码或启动选手。
4. 新增源文件需加入 `arena/package.py` 的 `SHARED_FILES`。以下测试在完整仓库运行。第二条遍历所有已安装游戏，编译并运行内置示例，检验输出、结算、篡改和截断。新协议再增加自己的故障样例。

```sh
python -m unittest discover -s tests -p "test_audit*.py" -v
python -m unittest discover -s tests -p "audit_games.py" -v
```
