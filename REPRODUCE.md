# 比赛复现指南

只想玩一局，直接看[首页试玩](README.md#只想玩一局)。想让自己的 AI 写策略，只给它[起步程序目录](README.md#想让自己的-ai-写一个)就够了。这两种玩法都不用 Docker、赛务工具或模型 API。

| 我想做什么 | 从哪里开始 | 能得到什么 |
|---|---|---|
| 查节目里的名次和分数 | [七款游戏正式成绩](results/README.md) | 直接在 GitHub 查榜，无需下载 |
| 核对逐局得分与排名 | [复算各款游戏的正式榜](#复算各款游戏的正式榜) | 按已记录的逐局结算重新求和、排名、核对 |
| 看同一场比赛再打一次会怎样 | [重跑一场正式比赛](#重跑一场正式比赛) | 用公开程序、原席位、地图和种子重新执行，比较两次比分 |
| 指定选手，自己安排一场新比赛 | [看回放](#跑一局看回放) · [六款单局命令](#六款游戏的单局命令) · [批量排赛](#批量排赛和读榜) | 本机新赛果，不计入正式榜 |
| 用当时的编程 Agent 重新开题 | [选一位选手和一轮](coding/README.md) | 查看编程工具、版本、请求的模型和可用的构建材料 |
| 按节目原题挑战 | [从测评包开始](#自己写一份参赛程序) · [常见问题](#常见问题) | 自己的交卷目录和练习赛结果 |

查榜、复算和运行已有选手都**不调用模型，不需要 API 密钥**。只有自行使用付费编程 Agent 时才可能产生模型费用。

## 下载完整仓库

在空文件夹中用以下任一方式取得代码。看成绩、核对比赛或跑现成选手都不用解压游戏里的 `workspace.zip`。

- **下载 ZIP**。在 [GitHub 首页](https://github.com/SiliconRaven/ai-arena) 点 **Code → Download ZIP**，或[直接下载 main 分支](https://github.com/SiliconRaven/ai-arena/archive/refs/heads/main.zip)。解压全部文件，打开里面的 `ai-arena-main` 文件夹。在 Windows 资源管理器地址栏输入 `powershell` 并回车，或在 Linux 文件管理器中选择「在终端打开」。
- **用 Git**。在空文件夹打开终端，依次执行下面两行。

```sh
git clone https://github.com/SiliconRaven/ai-arena.git
cd ai-arena
```

同时看见 `README.md`、`server.py`、`arena/`、`games/`、`results/` 和 `selftest/` 的那一层就是**仓库根目录**。下文命令都从这里执行，另开终端时也要回到这里。

安装 [Python 3.10 或更新版本](https://www.python.org/downloads/)。先检查环境，第二行应打印 `True`。

```sh
python --version
python -c "from pathlib import Path; print(Path('server.py').is_file() and Path('arena/public_match.py').is_file())"
```

Windows 如只有 `py -3`，或 Linux、WSL 如只有 `python3`，请把后续本机命令开头的 `python` 换成相应命令。Docker 命令里的 `python` 保持原样。

## 复算各款游戏的正式榜

在根目录运行第一行核对全部七款游戏。只想核对一项，用第二行，把 `escort` 换成 `chain`、`mech`、`knockback`、`smash`、`dungeon` 或 `element` 都可以。

```sh
python -m arena.verify_results
python -m arena.verify_results escort
```

脚本离线读取[逐局数据](results/README.md#数据怎么核对)，校验文件，按当时的计分规则复算。它不会编译或运行选手程序，也不需要第三方 Python 包。全量运行结束时应看到以下两行。

```text
逐局复算通过。去重后计入排名 335,728 局。
另核对 Helium 增补 44,736 局，不计入正式排名。
```

想查单局，可从各成绩页下载 `.jsonl.gz`。解压后每行都是一局的 JSON。以推车为例，用下面的命令读取第一场，再按[推车字段说明](results/escort.md)查各队分数。

```sh
python -c "import gzip,json; f=gzip.open('results/ledgers/escort/matches.jsonl.gz','rt',encoding='utf-8'); print(json.dumps(json.loads(next(f)),ensure_ascii=False,indent=2)); f.close()"
```

这些文件只保留结算和能核实的赛程字段。复算验证的是已有对局如何汇总成榜单。想重新执行程序，往下看链球示例。想重新生成策略，请看[按轮次复刻编程环境](coding/README.md)。

## 复算链球正式榜

```sh
python -m arena.verify_chain
```

这条链球专用命令还会在本地校验 [下半场数据](results/chain-h2/) 和 16 份公开选手源码，再从逐局结算复算榜单。无需网络、Docker、C++ 编译器，也不会执行选手代码。

1. 检查终端是否报告 **58,240 场、16 人的复算结果与正式榜一致**。
2. 打开 [链球第一期下半场正式榜](results/chain.md#第一期下半场)，对照第一名 GPT-6.3 Astra。它出场 14,560 局，胜 13,854 局，原始总分 33,096.1764，场均 2.2731。网页场均用原始场均乘 100，显示为 **227.31**。
3. 要看其他赛事，回到[总索引](results/README.md)。这条命令只核对链球第一期下半场。第一期上半场的 16 份交卷源码未收录。

## 重跑一场正式比赛

接下来会编译并执行选手代码。**本机命令和网页控制台没有隔离，只运行可信程序。** 链球、推车、机甲、击退和全明星需要 C++17 编译器，建议 GCC 11 或更新版本。Windows 可安装 [w64devkit](https://github.com/skeeto/w64devkit/releases)，把 `bin` 加入当前终端的 PATH。例如解压在 `C:\w64devkit` 时，在 PowerShell 运行 `$env:Path = "C:\w64devkit\bin;$env:Path"`。Ubuntu 或 Debian 可运行 `sudo apt install g++`。

**本机已有编译器**，运行下面两行。

```sh
g++ --version
python -m arena.verify_chain --match m00001
```

<details>
<summary>可选，已装 Docker 时在 Linux 容器里跑同一场</summary>

在干净的公开仓库根目录运行下面两行。第一行首次构建需要联网，第二行禁用容器网络，只读挂载仓库。容器内的程序可以读取仓库里的所有文件，请勿放入密钥或私人资料。

```sh
docker build -t ai-arena-selftest:707a004 ./selftest
docker run --rm --pull=never --network=none --cap-drop=ALL --security-opt=no-new-privileges --read-only --tmpfs /tmp:rw,exec,nosuid,nodev,size=1g --cpus=2 --memory=3g --pids-limit=256 --mount "type=bind,src=$PWD,dst=/arena,readonly" ai-arena-selftest:707a004 python -m arena.verify_chain --match m00001
```

</details>

`--match` 先复算，再编译并重跑指定场次。可用编号从 `m00000` 到 `m58239`。以 `m00001` 为例，先核对地图「草原小村」(`meadow_village`) 和种子 `20000`，再按席位读分。下表是验证本教程时的一次实测。

| 结算 | 0 · Kimi | 1 · Neon | 2 · Fable | 3 · DeepSeek | 胜者 |
|---|---:|---:|---:|---:|---|
| 正式 | 0 | 1.1667 | 2 | 0.3333 | Claude Fable 5.2 |
| 本次 Docker 重跑 | 0 | 2.5 | 0.6667 | 0.3333 | Gemini 4 Neon |

终端里的「名次顺序」按排名列出席位号。例如正式成绩的 `[2, 1, 3, 0]` 表示 Fable 第一、Neon 第二、DeepSeek 第三、Kimi 第四。「异常」按席位号从 0 到 3 列出程序异常次数，两次都是 `[0, 0, 0, 0]`。

**复算通过，重跑仍可能改变比分。** 公开版曾在同样条件下两次跑出不同结果，具体原因尚未确定。详见[原分与重跑对照](results/chain.md#同一局重新执行会得到相同比分吗)。此命令用于比较结算，不提供原比赛录像。想观看一场新比赛，请继续往下。

## 跑一局看回放

### 只装了 Python

用机器人小队的四份正式选手程序新打一局。命令会在本机执行这些程序，请只运行你信任的源码。

```sh
python -m arena.public_match --game dungeon --opponents astra sol argon opus --games 1 --seed 42
```

看到 `已完成 1/1` 后，找到终端末尾 JSON 里的 `"output"`，复制它对应的那串目录名。打开仓库里的 `output` 文件夹，进入同名子目录，双击 **`0001.html`** 看离线回放。旁边的 `summary.json` 记录汇总和逐局信息，`0001.json` 保存本局数据。

### 想看链球的 3D 回放

先按[编译器说明](#重跑一场正式比赛)准备好本机的 g++。在仓库根目录启动控制台并保留终端窗口。

```sh
python server.py
```

1. 浏览器打开 <http://127.0.0.1:8786/>。在「设置对战」中选择「AI 链球大战 · 锁链大乱斗」，地图选「火山熔坑」。
2. 取消勾选「加入自己的程序」，在「EP1 正式选手」中只勾选 **Astra、Sol、Neon、Opus**。
3. 「对战场数」填 `1`，「起始种子」填 `42`，点「开始对战」。首次需要编译，请等到出现比赛结果。
4. 在「比赛结果」的第 1 局旁点「观看 3D 回放」。看完后回终端按 `Ctrl+C` 停止服务。

## 六款游戏的单局命令

选一款，在仓库根目录复制执行对应命令。已有控制台在运行时，请另开一个终端。机器人小队只需 Python，其他五款还需要 [g++](#重跑一场正式比赛)。下列命令会在本机直接运行选手程序。各游戏的正式选手 ID 可在对应目录的 `entrants/roster.json` 查到。

**链球大战**，阵容和地图与上面的网页示例相同。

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

**推车护送**，每组四个席位。

```sh
python -m arena.public_match --game escort --team0 astra,sol,stepfun,glm --team1 neon,carbon,kimi,deepseek --team2 fable,opus,qwen,minimax --games 1 --seed 42
```

**机甲大战**，前两席一队，后两席一队。

```sh
python -m arena.public_match --game mech --opponents astra-team2 deepseek-team2 hydrogen-team2 grok-team2 --games 1 --seed 42
```

**命令行打完后怎么回看？** 根据终端的 `output` 找到 `output/目录名/summary.json`。其中 `totals` 是各选手或队伍的累计结果，`matches` 是逐局记录。

- 击退、全明星、机器人小队可以直接打开同目录的 `0001.html`。
- 链球、推车、机甲需要让 `python server.py` 保持运行。在第二个终端运行下面一行，按提示粘贴 `output` 的值（不带引号），复制打印出来的地址到浏览器。它会读取 `matches[0].replay`，无需再打一局。

```sh
python -c "import json; from pathlib import Path; p=Path('output')/input('output ID > ').strip()/'summary.json'; print('http://127.0.0.1:8786'+json.loads(p.read_text(encoding='utf-8'))['matches'][0]['replay'])"
```

## 批量排赛和读榜

先用四名链球选手试排八局。末尾的 `--dry-run` 只预览，预期看到 4 名选手、1 种组合、计划 8 局，每人出场 8 局。

```sh
python -m arena.tournament --game chain --entrants astra sol neon opus --players 4 --games 8 --map all --seed 42 --workers 1 --replays 1 --out output/chain-demo --dry-run
```

确认 `output/chain-demo` 还不存在，再执行下面这行。每次新实验都换一个空目录名，以免读入上次的对局记录。

```sh
python -m arena.tournament --game chain --entrants astra sol neon opus --players 4 --games 8 --map all --seed 42 --workers 1 --replays 1 --out output/chain-demo
```

打开 `output/chain-demo/`，依次检查以下内容。

| 文件 | 怎么读 |
|---|---|
| `leaderboard.md` | 先确认完成 8 / 8、失败 0。再看场均分、胜率和故障数。选手出现故障的场次仍可能完成结算。 |
| `summary.json` | `completed` 是成功结算局数，`failed` 是失败局数，`leaderboard` 是汇总榜。链球的分数采用网页单位。 |
| `schedule.json` | 每局的座位、地图、种子。此例八张图各一局，种子从 42 到 49。 |
| `ledger.jsonl` | 每行一次执行记录，用 `index` 对应赛程。失败时检查 `status` 和 `error`。 |
| `replays/00001.json` | `--replays 1` 只保存第 1 局。启动控制台后可[观看这局回放](http://127.0.0.1:8786/chain-replay/viewer.html?replay=/output/chain-demo/replays/00001.json)。 |

中断后保持源码和路径不变，用 `python -m arena.tournament --resume output/chain-demo --workers 1 --replays 1` 续跑。想看 16 位正式选手全部四人组合的规模，可用 `python -m arena.tournament --game chain --rounds 1 --map all --dry-run`，共 1,820 局，每人 455 局。

**把局数改成 58,240 也不能还原原赛程。** 正式赛对每种四人组合，在每张地图上用同一种子轮换四个席位。批量工具会重新排座、按场次轮图和递增种子。核对正式榜请用[复算命令](#复算链球正式榜)。

## 自己写一份参赛程序

日常玩一局，按[首页的三步](README.md#想让自己的-ai-写一个)操作即可。以下是体验**节目原题**的进阶流程。想指定当时的 Agent，可先[查清选手版本](coding/README.md)。

以链球为例。仓库里的 `games/ai-chain/workspace/` 是控制台自带的示例和规则目录，**请不要在这里交卷**。备赛要用旁边的 [workspace.zip](games/ai-chain/workspace.zip)。这是首期上半场的开题包，和下半场的正式参赛源码用途不同。

### 第一步，解压到仓库外

从仓库根目录执行下面一行，先确保旁边没有同名的 `chain-practice` 目录，避免覆盖已有作答。

```sh
python -m zipfile -e games/ai-chain/workspace.zip ../chain-practice
```

解压后，两边应该像这样摆放。

```text
ai-arena/                       仓库根目录，运行比赛用
  server.py
  games/ai-chain/entrants/      正式选手的源码
chain-practice/
  README.md                     先看这份测评包说明
  workspace/                    只把这个目录交给编程 Agent
    PROMPT.md                   题目与交卷要求
    RULES.md                    规则与输入输出协议
    starter/bot.cpp             起步程序
    submission/                 最终交卷
```

### 第二步，自己开发或交给 Agent

**自己写**。先将起步程序复制到空的交卷目录。这条命令只需执行一次，已有 `bot.cpp` 时会停止。打开复制后的文件修改策略，也可以先不改，跑通第三步再迭代。

```sh
python -c "from pathlib import Path; w=Path('../chain-practice/workspace'); (w/'submission/bot.cpp').open('xb').write((w/'starter/bot.cpp').read_bytes())"
```

**让 Agent 写**。在编程工具中新开独立项目，只打开解压后的 `chain-practice/workspace/`。不要把整个仓库、上级目录或 `entrants/` 交给它。可以直接发送以下任务。

> 请先读完 PROMPT.md 和 RULES.md，从 starter/bot.cpp 开始写 C++17 链球程序。只使用这个工作区的材料，跳过需要主办方服务的开场白、通信和线上交卷。请将最终程序和自写头文件放进 submission/，入口为 submission/bot.cpp。完成后告诉我编译和本地测试结果，并指出没有验证的部分。

要限时练习，可在解压出的 `workspace/` 里运行 `python clock.py` 检查剩余时间，并明确告诉 Agent 截止时间。[链球指南](games/ai-chain/README.md) 有自定义时长的做法。比赛命令不会替你启动 Agent 或约束它的开发时长。

### 第三步，拿自己的交卷上场

回到仓库根目录，确认 `../chain-practice/workspace/submission/bot.cpp` 存在。先对三位陪练打一局，再用同一份交卷对三位正式选手。传给 `--bot` 的是**目录**，程序会自动编译。

```sh
python -m arena.public_match --game chain --bot "../chain-practice/workspace/submission" --opponents brawler anchor whipmaster --games 1 --seed 42
python -m arena.public_match --game chain --bot "../chain-practice/workspace/submission" --opponents astra sol neon --games 1 --seed 42
```

看[单局输出和回放](#六款游戏的单局命令)检查自己的得分、故障和出局过程。只想用 Docker 测交卷，构建过上面的镜像后，可在仓库根目录用 PowerShell 运行 `./selftest/run.ps1 chain "../chain-practice/workspace/submission"`，或用 Bash 运行 `bash selftest/run.sh chain "../chain-practice/workspace/submission"`。自测脚本只在终端打印榜单，容器退出后不会保留回放。

其他游戏也从各自的 `workspace.zip` 开始，先看解压包顶层的 `README.md`。击退和全明星交 `workspace/submission/`，机器人小队在同一目录交 `squad.json` 和 Python 源码。推车直接交含 `bot.cpp` 的 `workspace/`。机甲按轮次打开 `starter/`，还要交配装。具体路径见[六款游戏交卷目录表](selftest/README.md#自行备赛)。

## 常见问题

| 现象 | 先检查什么 |
|---|---|
| `No module named arena` 或找不到 `server.py` | 回到能同时看到 `arena/` 和 `server.py` 的根目录。不要在 ZIP 预览窗口或测评工作区启动比赛。 |
| 找不到 `arena.verify_chain` 或缺少下半场数据 | 检查是否下载了完整新版仓库，确认存在 `arena/verify_chain.py` 和 `results/chain-h2/`。校验不通过时，先保留自己的修改，再下载干净副本对照。 |
| 找不到 g++ 或 Windows 编译失败 | 在同一终端运行 `g++ --version`。检查 PATH，尽量把工具链和仓库放在英文路径。测评包内的 Linux 陪练程序不能直接在 Windows 运行。 |
| 浏览器只显示 JSON，或首页没有刚才的比赛 | 用 `summary.json` 中的 `replay` 地址打开回放。网页不会自动列出命令行创建的历史比赛。 |
| 8786 端口被占用 | 运行 `python server.py --port 8787`，把本页示例回放地址中的端口也改成 `8787`。 |
| 同一批人，分数却和节目不同 | 先核对轮次、源码、席位、地图、种子和成绩单位。推车与机甲还有[并列计分和多图覆盖限制](selftest/README.md#结果范围)。正式排名以[原始成绩页](results/README.md)为准。 |
