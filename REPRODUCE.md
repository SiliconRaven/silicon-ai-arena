# 成绩复算、重跑与命令行对战指南

[返回首页](README.md) · [七款游戏正式成绩](results/README.md) · [限时、组队与批量赛](CHALLENGE.md) · [按轮次复刻编程工具](coding/README.md)

本页用于**查榜、离线复算节目里的 336,988 局正式成绩、重跑链球历史对局，以及用命令行指定视频选手跑单局或批量赛**。

- 想让自己的 AI 写个程序和视频选手打一局（免 Docker），直接看 [首页路线 1](README.md#自己玩让-ai-写程序和视频选手对打)。
- 想复刻节目的限时倒计时、多模型组队沟通或大样本循环赛，看 [CHALLENGE.md](CHALLENGE.md)。
- 想还原选手当时写程序的环境，先查[联网、子代理和上下文设置](coding/README.md#正式做题时的限制)，再按轮次[构建对应的编程 CLI](coding/README.md#只构建选定的-agent)。这些限制只涉及写代码的阶段，复算成绩不需要配置。

| 本页可以做什么 | 跳转 | 需要什么 |
|---|---|---|
| 查节目里的名次、逐局比分与计分口径 | [七款游戏正式成绩](results/README.md) | 无需下载，直接在 GitHub 查看 |
| 看七款游戏的失败模式、代码改版效果与排名变化 | [评测与分析](analysis/README.md) | 在线读报告，或在根目录用 Python 3.10+ 运行 `python -m analysis` |
| 查每位选手写代码用了多少 Token、折合多少美元 | [分轮用量和 API 折合费用](results/effort.md) · [公开数据](results/effort.json) | 在线查表或用 Python 离线核对 |
| 离线核对全部 7 款游戏的正式榜 | [复算各款游戏的正式榜](#复算各款游戏的正式榜) | 仅需 Python 3.10+ |
| 校验链球下半场数据与 16 份公开源码 | [复算链球正式榜](#复算链球正式榜) | 仅需 Python 3.10+ |
| 用原地图、席位和种子重新执行链球某一场 | [重跑一场正式比赛](#重跑一场正式比赛) | Python 3.10+ 与 C++17 `g++`（或 Docker） |
| 指定视频选手新打一局并看回放 | [跑一局看回放](#跑一局看回放) · [七款游戏的单局命令](#七款游戏的单局命令) | Python 3.10+（除机器人小队外还需 `g++`） |
| 用命令行批量排赛并读榜 | [批量排赛和读榜](#批量排赛和读榜) | 同上 |

查榜、复算和运行已有选手都**不调用在线模型，不需要 API 密钥**。

成绩按对局统计，模型用量按编程轮次统计。同一份程序参加补赛或多张榜，不会再次产生写代码的费用。在仓库根目录运行 `python selftest/render_effort.py` 可以核对用量表和公开数据是否一致。原始对话和个人账单不在公开包内。

## 下载完整仓库

在空文件夹中用以下任一方式取得代码。看成绩、复算榜单或运行现成选手都不用解压 `workspace.zip`。

- 在 [GitHub 仓库首页](https://github.com/SiliconRaven/silicon-ai-arena) 点 **Code → Download ZIP**，或[直接下载 main 分支](https://github.com/SiliconRaven/silicon-ai-arena/archive/refs/heads/main.zip)。解压全部文件并进入 `silicon-ai-arena-main` 文件夹。
- 用 Git 克隆仓库并进入目录。
  ```sh
  git clone https://github.com/SiliconRaven/silicon-ai-arena.git
  cd silicon-ai-arena
  ```

同时看见 `README.md`、`server.py`、`arena/`、`games/`、`results/` 和 `selftest/` 的那一层就是**仓库根目录**。下文命令都从这里执行。先检查 Python 3.10+ 环境（第二行应打印 `True`）：

```sh
python --version
python -c "from pathlib import Path; print(Path('server.py').is_file() and Path('arena/public_match.py').is_file())"
```

Windows 如只有 `py -3`，或 Linux / WSL 如只有 `python3`，请把后续本机命令开头的 `python` 换成相应命令。Docker 命令里的 `python` 保持原样。

## 复算各款游戏的正式榜

在根目录运行第一行核对全部七款游戏；只想核对某一款时用第二行，把 `escort` 换成 `chain`、`mech`、`knockback`、`smash`、`dungeon`、`element` 或 `element-teams` 都可以：

```sh
python -m arena.verify_results
python -m arena.verify_results escort
```

脚本离线读取[逐局数据](results/README.md#数据怎么核对)，校验文件并按当时计分规则复算，不会编译或运行选手代码，不需要第三方 Python 包。全量运行结束时应看到：

```text
逐局复算通过。去重后计入排名 336,988 局。
另核对 Helium 增补 44,736 局、Claude Opus 5.6 增补 29,016 局，不计入正式排名。
```

想查单局详情，可直接读取各成绩页对应的 `.jsonl.gz`。以推车护送为例，打印第一局并对照 [推车字段说明](results/escort.md)：

```sh
python -c "import gzip,json; f=gzip.open('results/ledgers/escort/matches.jsonl.gz','rt',encoding='utf-8'); print(json.dumps(json.loads(next(f)),ensure_ascii=False,indent=2)); f.close()"
```

复算验证的是已有逐局结算如何汇总成正式榜。想重新执行选手代码，继续往下看链球重跑示例；想按当时编程 Agent 版本重新做题，看 [coding/README.md](coding/README.md)。

## 复算链球正式榜

```sh
python -m arena.verify_chain
```

这条链球专用命令会在本地校验 [下半场数据](results/chain-h2/) 和 16 份公开选手源码，再从逐局结算复算榜单，无需网络、Docker 或 C++ 编译器。

1. 检查终端是否报告 **58,240 场、16 人的复算结果与正式榜一致**。
2. 打开 [链球第一期下半场正式榜](results/chain.md#第一期下半场)，对照第一名 GPT-6.3 Astra：出场 14,560 局，胜 13,854 局，原始总分 33,096.1764，场均 2.2731；网页场均乘 100 显示为 **227.31**。
3. 本命令只核对链球第一期下半场（第一期上半场的 16 份交卷源码未收录）。其他赛事见 [总索引](results/README.md)。

## 重跑一场正式比赛

接下来会编译并执行选手代码。**本机命令和网页控制台没有容器隔离，请只运行可信程序。** 链球、推车、机甲、击退、全明星和元素需要支持 C++17 的 `g++`（建议 GCC 11 或更新版本）。Windows 可使用 [w64devkit](https://github.com/skeeto/w64devkit/releases) 并把 `bin` 加入 PATH（例如 PowerShell 运行 `$env:Path = "C:\w64devkit\bin;$env:Path"`）；Ubuntu / Debian 可运行 `sudo apt install g++`。

**本机已有编译器**：

```sh
g++ --version
python -m arena.verify_chain --match m00001
```

<details>
<summary>可选：已装 Docker 时在 Linux 容器里跑同一场</summary>

在干净的公开仓库根目录运行下面两行。第一行首次构建需要联网，第二行禁用容器网络并只读挂载仓库。容器内程序可读取仓库文件，请勿放入密钥或私人资料。

```sh
docker build -t ai-arena-selftest:707a004 ./selftest
docker run --rm --pull=never --network=none --cap-drop=ALL --security-opt=no-new-privileges --read-only --tmpfs /tmp:rw,exec,nosuid,nodev,size=1g --cpus=2 --memory=3g --pids-limit=256 --mount "type=bind,src=$PWD,dst=/arena,readonly" ai-arena-selftest:707a004 python -m arena.verify_chain --match m00001
```

</details>

`--match` 先复算，再编译并重跑指定场次（编号 `m00000` 到 `m58239`）。以 `m00001` 为例，地图为「草原小村」(`meadow_village`)、种子 `20000`，下表是验证本页时的一次实测：

| 结算 | 0 · Kimi | 1 · Neon | 2 · Fable | 3 · DeepSeek | 胜者 |
|---|---:|---:|---:|---:|---|
| 正式 | 0 | 1.1667 | 2 | 0.3333 | Claude Fable 5.2 |
| 本次 Docker 重跑 | 0 | 2.5 | 0.6667 | 0.3333 | Gemini 4 Neon |

终端里的「名次顺序」按排名列出席位号（如 `[2, 1, 3, 0]` 表示 Fable 第一、Neon 第二、DeepSeek 第三、Kimi 第四），「异常」按席位号 0 到 3 列出异常次数。

**复算通过，重跑仍可能改变比分。** 公开版曾在同样条件下两次跑出不同结果，具体原因尚未确定，详见 [原分与重跑对照](results/chain.md#同一局重新执行会得到相同比分吗)。此命令用于对比结算，不提供原节目录像。

### 只重模拟链球裁判，定位首个差异

用 `python -m arena.play chain --audit` 跑一局，结束后直接复制终端打印的核验命令。要指定地图、种子和陪练，可用下面这条命令。第一次编译需要 C++17 编译器。

```sh
python -m arena.public_match --game chain --opponents brawler anchor --map meadow_village --seed 20000 --games 1 --audit
```

把下方的 A、B 换成两次对局各自的输出目录名。第一条命令只启动本地原生裁判，按记录的输入重模拟。第二条先分别核验两份回放，再对比两次运行。核验通过返回 0，发现差异返回 1。

```sh
python -m arena.audit_chain output/A/0001.json
python -m arena.audit_chain output/A/0001.json --compare output/B/0001.json
```

- 核验协议、种子、席位和本地地图规则，再按回合检查初始化与观测包摘要、裁判输入、生效动作、物理帧、事件、终局时机、排名和得分。链球没有独立的逐步奖励流。回合与席位从 0 开始，`FRAM[0]` 是初始帧。例如 `turn=2 inputs[0].move_x` 指第 3 回合第一席送给裁判的横向移动量。比对两局要求 META 相同，包括席位名。
- 默认要求裁判二进制 SHA-256 一致。不同系统或重新编译后，可显式加 `--allow-different-referee` 比对行为。只放宽二进制身份检查，数值不加误差容限。核验范围限于回放，另存的 `summary.json` 和历史榜不在其中。
- 只有启用时才在 `aae.replay/1` 增加 `AUDIT`（`aae.chain.audit/2`）。原 ACTN 已限幅、量化，需另存各席送给裁判的七个数值或故障占位 `{}`。初始化和观测摘要来自尝试写入的协议行，故障后的跳过请求记作 `null`。核验故障记录与默认动作的一致性，无法证明选手收到了观测或确实超时。
- 旧回放仍可观看，无法补齐这些输入。核验不执行选手，也不保证重新执行选手的结果相同。摘要没有签名，请只核验可信本地文件。记录含动作、种子和规则，勿将隐藏测评记录放进选手工作区或对外开放的回放目录。

## 跑一局看回放

### 只装了 Python（机器人小队）

```sh
python -m arena.public_match --game dungeon --opponents astra sol argon opus --games 1 --seed 42
```

看到 `已完成 1/1` 后，找到终端末尾 JSON 里的 `"output"` 目录名，进入 `output/<目录名>/`，双击 **`0001.html`** 看离线回放。同目录的 `summary.json` 记录汇总和逐局信息，`0001.json` 保存本局数据。

### 看 3D 回放（以链球为例）

准备好本机 `g++` 后，在仓库根目录启动网页控制台并保留终端窗口：

```sh
python server.py
```

1. 浏览器打开 <http://127.0.0.1:8786/>，选择「AI 链球大战 · 锁链大乱斗」，地图选「火山熔坑」。
2. 取消勾选「加入自己的程序」，在「EP1 正式选手」中只勾选 **Astra、Sol、Neon、Opus**。
3. 「对战场数」填 `1`，「起始种子」填 `42`，点「开始对战」。首次需要编译，等待出现比赛结果。
4. 在「比赛结果」第 1 局旁点「观看 3D 回放」。看完后回终端按 `Ctrl+C` 停止服务。

## 七款游戏的单局命令

在仓库根目录执行对应命令。各游戏的正式选手 ID 可在对应游戏目录的 `entrants/roster.json` 中查到；要把自己写好的程序加进阵容，直接附加 `--bot "<交卷目录>"`（具体交卷目录见[首页交卷目录表](README.md#2-让自己的-ai-写程序直接挑战视频里的选手无需-docker)）。

**链球大战**
```sh
python -m arena.public_match --game chain --opponents astra sol neon opus --map volcano_crater --games 1 --seed 42
```

**机器人小队**
```sh
python -m arena.public_match --game dungeon --opponents astra sol argon opus --games 1 --seed 42
```

**击退擂台**
```sh
python -m arena.public_match --game knockback --opponents astra terra opus sonnet --games 1 --seed 42
```

**全明星大乱斗**
```sh
python -m arena.public_match --game smash --opponents argon-r2 astra-r2 claude-fable-r2 doubao-r2 --games 1 --seed 42
```

**推车护送**（每组四个席位）
```sh
python -m arena.public_match --game escort --team0 astra,sol,stepfun,glm --team1 neon,carbon,kimi,deepseek --team2 fable,opus,qwen,minimax --games 1 --seed 42
```

**机甲大战**（前两席青方，后两席橙方）
```sh
python -m arena.public_match --game mech --opponents astra-team2 deepseek-team2 hydrogen-team2 grok-team2 --games 1 --seed 42
```

**元素反应乱斗**（每局 2–8 人）
```sh
python -m arena.public_match --game element --opponents astra-r2 sol-r2 fable-r2 neon-r2 --map skyisles --games 1 --seed 42
```

**元素反应乱斗 · 团队赛**（每队三人，写两到四队。一队可以写队伍 ID，也可以用逗号分开写三个席位）
```sh
python -m arena.public_match --game element-teams --team0 yellow-final --team1 green-final --map twin --games 1 --seed 42
```

**命令行打完后怎么回看？** 根据终端输出的 `output` 目录名打开 `output/<目录名>/summary.json`：
- 击退、全明星、机器人小队：直接双击同目录的 `0001.html`。
- 链球、推车、机甲、元素：让 `python server.py` 保持运行，在另一个终端运行下面一行，粘贴 `output` 目录名（不带引号），把打印出的链接复制到浏览器即可观看（无需重打）：

```sh
python -c "import json; from pathlib import Path; p=Path('output')/input('output ID > ').strip()/'summary.json'; print('http://127.0.0.1:8786'+json.loads(p.read_text(encoding='utf-8'))['matches'][0]['replay'])"
```

## 批量排赛和读榜

先用四名链球选手试排八局。`--dry-run` 只预览，预期看到 4 名选手、1 种组合、计划 8 局：

```sh
python -m arena.tournament --game chain --entrants astra sol neon opus --players 4 --games 8 --map all --seed 42 --workers 1 --replays 1 --out output/chain-demo --dry-run
```

确认 `output/chain-demo` 还不存在后，去掉 `--dry-run` 正式执行（每次新实验请换新目录名）：

```sh
python -m arena.tournament --game chain --entrants astra sol neon opus --players 4 --games 8 --map all --seed 42 --workers 1 --replays 1 --out output/chain-demo
```

打开 `output/chain-demo/` 查看产出：

| 文件 | 怎么读 |
|---|---|
| `leaderboard.md` | 先确认完成 8 / 8、失败 0，再看场均分、胜率和故障数。 |
| `summary.json` | `completed` 为成功局数，`failed` 为失败局数，`leaderboard` 为汇总榜（链球采用网页单位）。 |
| `schedule.json` | 每局座位、地图与种子（此例八张图各一局，种子 42–49）。 |
| `ledger.jsonl` | 每行一条执行记录，按 `index` 对应赛程；失败时查看 `status` 与 `error`。 |
| `replays/00001.json` | `--replays 1` 只存第 1 局；启动控制台后可[观看这局回放](http://127.0.0.1:8786/chain-replay/viewer.html?replay=/output/chain-demo/replays/00001.json)。 |

中断后保持源码和路径不变，用 `python -m arena.tournament --resume output/chain-demo --workers 1 --replays 1` 续跑。更多批量赛示例见 [CHALLENGE.md](CHALLENGE.md#自己安排批量赛arenatournament)。

**把局数改成 58,240 也不能还原原赛程。** 正式赛对每种四人组合在每张地图上用同一种子轮换四个席位；批量工具会重新排座、按场次轮图和递增种子。核对正式榜请用[复算命令](#复算链球正式榜)。

## 自己写程序参赛或复刻做题过程

- **只想让自己的 AI 写程序和视频选手对打试试（免 Docker）**：直接按 [首页路线 1](README.md#2-让自己的-ai-写程序直接挑战视频里的选手无需-docker) 用 `workspace.zip` 开写并上场。
- **想加开限时倒计时、多模型组队沟通或大样本循环赛**：见 [CHALLENGE.md](CHALLENGE.md)。
- **想还原当时选手的编程 CLI 版本或用 Docker 隔离跑局**：见 [coding/README.md](coding/README.md) 与 [selftest/README.md](selftest/README.md)。

## 常见问题

| 现象 | 先检查什么 |
|---|---|
| `No module named arena` 或找不到 `server.py` | 回到同时能看到 `arena/` 和 `server.py` 的仓库根目录。不要在 ZIP 预览窗口或解压出的 `workspace/` 里启动比赛。 |
| 找不到 `arena.verify_chain` 或缺少下半场数据 | 确认已下载新版完整仓库，存在 `arena/verify_chain.py` 和 `results/chain-h2/`。 |
| 找不到 `g++` 或 Windows 编译失败 | 在同一终端运行 `g++ --version` 检查 PATH，尽量把工具链和仓库放在英文路径。注意测评工作区里部分原版 `bin/` 陪练是 Linux 可执行文件，Windows 请在仓库根目录直接用控制台或 `arena.play` 对打。 |
| 浏览器只显示 JSON，或首页没有刚才的比赛 | 命令行创建的比赛不会自动出现在控制台首页；用 `summary.json` 中的 `replay` 地址在浏览器打开即可。 |
| 8786 端口被占用 | 运行 `python server.py --port 8787`，并把回放地址中的端口也改成 `8787`。 |
| 同一批人，分数却和节目不同 | 先核对轮次、源码、席位、地图、种子和成绩单位。推车与机甲还有[并列计分和多图覆盖限制](selftest/README.md#结果范围)。正式排名以[原始成绩页](results/README.md)为准。 |
