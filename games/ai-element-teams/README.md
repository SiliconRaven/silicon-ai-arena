# 元素反应乱斗 · 团队赛（ai-element-teams）

[单人赛](../ai-element/README.md)的第二季，改成三人一队，两队或四队同场。每个角色由一份独立的程序控制，队友之间只能用消息板发一个 24 位整数。招式会误伤队友，一队的三个人全部倒下才出局。内置淘汰赛四支队伍的程序、决赛两支队伍改过的程序、各队自己交的开局阵型和 4 种陪练，附带 3D 回放台。

[返回主页](../../README.md) · [直接用现有队伍打一局](../../REPRODUCE.md#七款游戏的单局命令) · [淘汰赛和决赛比分](../../results/element-teams.md) · [测评工作区 workspace.zip](workspace.zip) · [决赛工作区 workspace-final.zip](workspace-final.zip) · [完整规则](workspace/RULES.md) · [队伍名单](entrants/roster.json) · [回放与许可](assets/CREDITS.md)

**和单人赛相比**：多了一张地图「双生神殿」，生命从 100 点改成 120 点，雷系、冰系、水系和风系的数值都有调整，队伍可以自己定开局站位。逐项改动见 `workspace.zip` 里的 `BALANCE.md`，选手拿到的也是这一份。两季的程序接口不同，程序不能互换。

四支队伍先打**淘汰赛**，两队局和四队局全部组合打一遍，发给选手的材料里叫循环赛。前两名黄队和绿队各有 60 分钟改程序，再打**决赛**。两个版本的程序分开放，淘汰赛版在 [`entrants/league/`](entrants/league/)，决赛版在 [`entrants/final/`](entrants/final/)。命令里的队伍 ID 带 `-final` 的是决赛版。

## 快速跑一局

在含 `arena/` 和 `server.py` 的仓库根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

- **网页点选视频队伍并看 3D 回放**：运行 `python server.py`，打开 <http://127.0.0.1:8786/?game=element-teams>。
- **命令行秒跑一局**（示例对阵陪练，3D 回放需保持 `python server.py` 运行后按终端地址打开）：
  ```sh
  python -m arena.play element-teams
  ```
- **先认招式**：控制台运行时打开 <http://127.0.0.1:8786/element-teams-replay/skills.html>，里面有每个招式和元素反应的 3D 演示、数值总表和七张地图。

---

## 1. 让你的 AI 写一支队伍

从头写一支队伍用**原版测评工作区 [`workspace.zip`](workspace.zip)**，内容取自淘汰赛发给选手的工作区。`BRIEF.md` 开头的选手名和队名换成了「本地选手」「本地队」，号位以 0 号为例。没有收入 `previous/` 目录，那里面是每位选手各自的单人赛程序、笔记、抽样回放、交接信和本队选秀记录。其余文件没有改动。

想还原决赛前那 60 分钟，用 [`workspace-final.zip`](workspace-final.zip)。它在上面那份的基础上，多了当时发给选手的话 `NEXT_ROUND.md` 和淘汰赛成绩单 `inputs/`，没有附 1,120 局回放。用法见包内 `README.md`。

比赛时三位选手各写一份程序，靠会议、邮件和合练配合。本地练习有两种做法，都**无需 Docker**：让一个 AI 写完整支队伍（方式 A），或者开三个 AI 组队（方式 B）。如需还原节目倒计时或批量循环赛，再按需看下面的第 2、3 节；如需复刻当时选手用的编程 CLI 版本，见 [coding/README.md](../../coding/README.md)。

### 方式 A：一个 AI 写整支队伍

1. **将工作区解压到仓库外**（二选一，不要把包含 `entrants/` 其他选手源码的整个仓库交给 AI）：
   - 在仓库根目录一键解压：`python -m arena.play element-teams --prepare ../my-element-team`
   - 或手动下载并解压 [`workspace.zip`](workspace.zip) 到仓库外。
   - *注：包内的 `play.py` 能让 AI 自己跑本地对局，但它附带的裁判 `bin/referee` 是 Linux 程序，请在 Linux 或 WSL 里使用。Windows 和 macOS 可以等写完后到本仓库试打，下面第 3 步的命令三个系统都能用。*
2. **让编程 AI 只打开解压后的 `workspace/` 目录，发送下面这段话**：

   > 先完整阅读 `PROMPT.md`、`RULES.md` 和 `BALANCE.md`，由你一个人写完整支三人队：`bot.cpp` 打 1 号位，另外两个号位要用不同程序时写成 `bot2.cpp` 和 `bot3.cpp`（不写就三个号位都用 `bot.cpp`），开局阵型写在 `formation.json`；本次是本地离线运行，跳过依赖主办方服务的开场白、会议、邮件、共享池、官方练习、评价队友、计时、线上交卷和 Docker 步骤，但请确认每份程序都能单独编译，能运行 `play.py` 时用 `python3 play.py --us you+bot2.cpp+bot3.cpp --formation formation.json` 在七张地图和 `3v3`、`3v3v3v3` 两种对局上测试，完成后告诉我最终目录是当前工作区根目录。

   - **想按节目一样限时倒计时？** 先按第 2 节初始化本地 `clock.py`，再把上面那句话末尾改成：「**请按 `python clock.py` 的倒计时推进，在最早交卷时间前不要停，持续测试和迭代优化，接近硬截止前确保每份程序都可编译并处于最强版本。**」
3. **拿 AI 写好的队伍上场**：交卷目录是 **`解压目录/workspace`**（程序和 `formation.json` 都在 `workspace/` 根目录）。每份程序只编译自己的那个 `.cpp`，写在别处的头文件不会带上。
   - 先和陪练打一局验货：`python -m arena.play element-teams --bot "../my-element-team/workspace"`
   - 挑战视频里的正式队伍：在仓库根目录运行 `python server.py` 填入该目录，或用下面第 3、4 节命令开打。

### 方式 B：三个 AI 组队（还原节目里的会议、邮件、共享池与合练）

1. **在仓库根目录准备三个工作区并启动组队枢纽**：

   ```powershell
   py -3 -m arena.team_hub --game element-teams --prepare output/element-team --names "甲,乙,丙"
   ```

   - 目录下会生成 `slot-0/`、`slot-1/`、`slot-2/`，任务书已换成对应的名字和号位。计时从启动这一刻开始。
   - 默认和节目一样：共 80 分钟，前 10 分钟讨论，40 分钟后可以交卷。用 `--hard-minutes`、`--discussion-minutes`、`--earliest-minutes` 修改。
   - 打开 <http://127.0.0.1:8790/> 可以实时看三个 AI 的会议、邮件、上传的版本和练习成绩。
2. **开三个编程 AI 窗口**，各自只打开自己的 `slot-*` 文件夹，把终端打印的那句话发过去。
3. **拿整支队伍上场**：全队交卷、时间到或按 Ctrl+C 停止服务时，三份程序和共享阵型会放进 `output/element-team/final-team/`。没标定也没交卷的号位，取工作区里当时的 `bot.cpp`。

   ```powershell
   py -3 -m arena.play element-teams --bot output/element-team/final-team
   py -3 -m arena.public_match --game element-teams --bot output/element-team/final-team --team0 self --team1 yellow --map all --games 7 --seed 42
   ```

和节目的差别：讨论期不会锁住文件，要靠 AI 自觉。官方练习在本机直接运行程序，不限 CPU 时间，也没有容器隔离。练习同时打 2 局，机器核数多可以加大 `--workers`。第一次练习要先编译裁判和陪练，会多等一分钟左右。`practice_experiment.py` 里写了 `--baseline` 时，只列出两次的数值，不替你判断好坏。中途停掉服务后不能接着原来的进度，再次启动要换一个 `--prepare` 目录。

### 工作区里的工具

下表说的是方式 A。用方式 B 时这些工具都能用，`play.py` 仍然只能在 Linux 或 WSL 里运行。

| 工具 | 本地能否使用 |
| --- | --- |
| `play.py`、`team_formation.py check`、`team_formation.py preview --file formation.json` | 能，不需要任何服务 |
| `clock.py` | 只提示没有读到本轮计时，要倒计时见第 2 节 |
| `opening_statement.py`、`team_meeting.py`、`team_mail.py`、`team_practice.py`、`team_review.py`、`team_submit.py`、`practice_experiment.py`、`report_issue.py`、`team_formation.py` 的 `read`、`update`、`history` | 不能，要连队伍服务，想用就走方式 B |

---

## 2. 怎么计时，以及怎么改时长

节目里一轮共 80 分钟，前 10 分钟只能读规则和商量，后 70 分钟写代码，开局 40 分钟后可以交卷。

- **注意（原件差异）**：`workspace.zip` 保留了节目原版 `workspace/clock.py`，它读取 Linux 容器路径 `/home/agent/.mech-lab/clock.json`。在普通本机运行会显示「没有读到本轮计时（本地运行时正常）」。
- **本机一键启用计时 & 自定义时长**（跨平台通用）：解压后在 **`workspace/`** 目录运行下面这行命令，就会把 `clock.py` 替换为从**此刻开始**的本地倒计时。示例为 **80 分钟**硬截止、**40 分钟**最早交卷，想改时长就改 `80` 和 `40`：

```bash
python -c "import pathlib, time; hard, earliest = 80, 40; pathlib.Path('clock.py').write_text('\n'.join(['import json, time', f'START, HARD, EARLIEST = {time.time():.3f}, {hard*60.0}, {earliest*60.0}', 'el = max(0.0, time.time() - START); rem = max(0.0, HARD - el)', f'out = dict(elapsed_minutes=round(el/60,2), remaining_minutes=round(rem/60,2), hard_minutes={hard}, earliest_minutes={earliest}, earliest_reached=el>=EARLIEST, hard_stop_reached=el>=HARD)', 'print(json.dumps(out, ensure_ascii=False))']) + '\n', encoding='utf-8')"
```

> 运行后执行 `python clock.py` 会输出包含已用和剩余分钟数的 JSON。重新运行一次上面的命令即可重置起点或修改分钟数。

---

## 3. 批量跑循环赛 & 覆盖所有组合

正式淘汰赛有两队和四队两种对局，打遍全部组合、七张地图和各种出生角安排，共 1,120 局。决赛是黄队和绿队的 140 局两队对局。`arena.tournament` 会重新排座位和出生角、按场次轮换地图和递增种子，单改局数无法还原原赛程。核对正式榜请用 `python -m arena.verify_results element-teams`。下面的新比赛命令在仓库根目录执行，Linux / WSL 将 `py -3` 换成 `python3`。`--players` 在这里指同场几支队伍。

### 四支队伍，两种对局各跑七张地图

4 选 2 有 6 种组合，4 队同场有 1 种，一轮 7 局，七轮共 `49` 局：

```powershell
py -3 -m arena.tournament --game element-teams --players 2,4 --rounds 7 --workers 2
```

榜单的「场均分」沿用正式赛算法：先算每种对局的场均分，再取平均，所以局数多的一种不会占更大比重。不写 `--players` 时只打四队。

不写 `--entrants` 时，参赛的是淘汰赛四支队伍。写 `--entrants final` 换成决赛的两支，写 `--entrants all` 六支都上：

```powershell
# 决赛两队，七张地图各打 4 局，共 28 局
py -3 -m arena.tournament --game element-teams --entrants final --players 2 --games 28 --map all --workers 2
```

### 加入自己的队伍，只跑包含自己的所有组合

```powershell
# 两队 4 种、四队 4 种组合，一轮 8 局，七轮共 56 局
py -3 -m arena.tournament --game element-teams --bot "解压目录/workspace" --focus --players 2,4 --rounds 7 --workers 2
```

### 自己搭配队员

`--team 名字=1号位,2号位,3号位` 可以重复写，加入任意多支混编队。`self` 是 `--bot` 指定的程序：

```powershell
py -3 -m arena.tournament --game element-teams --bot "解压目录/workspace" --team "我的混编队=self,sol,sage" --team "大师队=sage" --players 2 --rounds 7 --workers 2
```

### 实用参数与断点续跑

- `--dry-run`：先看总组合数和每支队伍场数，不实际开跑。
- `--entrants yellow green-final`：只让点名的队伍参赛。
- `--workers N`：并行局数。四队同场时一局就有 12 个程序在思考，部分选手按已用时间决定想多深，并行太多会让它们变弱。
- `--replays 20`：默认 `0`（不写 3D 回放，避免占满硬盘）；设为 `20` 会把前 20 局 JSON 存到 `replays/`，可用 [3D 回放台](http://127.0.0.1:8786/element-teams-replay/viewer.html) 打开。
- `--resume output/tournament-element-teams-xxx`：中断后直接续跑未完成局。
- 完成后在输出目录生成 **`leaderboard.md`**、**`summary.json`** 与 **`ledger.jsonl`**。

### 计分

沿用正式赛的 `fair-share@1.0`，按队计算：一局有 `n` 支队伍，每队 3 人，某队名次为 `p`、全队击倒数为 `k` 时，得分为 `(100 × (n − p) + 35 × n × k ÷ 3) / (n − 1)`，保留四位小数。打倒自己或队友不算击倒。

---

## 4. 网页控制台 & 单阵容快速试打

启动控制台后打开 <http://127.0.0.1:8786/?game=element-teams>：

- 默认是决赛的黄队对绿队，直接点「开始对战」即可看 3D 回放。一局可选 2–4 支队伍。
- 每队先选一支原队、一种陪练或「我的程序」，也可以逐个号位换成别的选手、陪练或自己的程序。
- 「你的程序文件夹」填入 `解压目录/workspace` 绝对路径，再把某一队选成「我的程序 ×3」，就能让自己的队伍上场。
- 回放里每位选手是一个小人，用队伍颜色和名字区分。程序在源码里写了信号译文的，头顶会显示它发给队友的话。右上角的「队聊」可以按队伍翻看，没有译文的信号显示原码。

固定阵容试打并保存逐局 3D JSON 回放（仓库根目录执行）：

```powershell
# 自己的队伍 vs 三支陪练队，7 张图各打 1 局
py -3 -m arena.public_match --game element-teams --bot "解压目录/workspace" --team0 self --team1 pyro --team2 storm --team3 sage --map all --games 7 --seed 42

# 自己的队伍挑战黄队
py -3 -m arena.public_match --game element-teams --bot "解压目录/workspace" --team0 self --team1 yellow --map all --games 7 --seed 42

# 决赛对阵
py -3 -m arena.public_match --game element-teams --team0 yellow-final --team1 green-final --map twin --games 1 --seed 42

# 四队同场
py -3 -m arena.public_match --game element-teams --team0 red --team1 blue --team2 yellow --team3 green --map spire --games 1 --seed 7

# 混编：自己的程序、Sol 和元素大师一队，对三个 Step
py -3 -m arena.public_match --game element-teams --bot "解压目录/workspace" --team0 self,sol,sage --team1 step --map astral --games 1 --seed 3

# 打包单游戏离线包（仅含陪练）或观众版（含全部队伍）
py -3 -m arena.package --game element-teams --out output/element-teams-player-package.zip
py -3 -m arena.package --game element-teams --with-entrants --out output/element-teams-audience.zip
```

一队的写法有三种：队伍 ID；一个席位 ID，三个号位都用它；用逗号分开的三个席位 ID，按 1、2、3 号位排列。席位 ID 可以是陪练、选手、`self`，或者程序所在文件夹的路径。

开局阵型只在两队或四队同场时起作用。上场的是原班人马、号位也没换时，用这支队伍自己交的阵型。三个号位都来自同一个程序文件夹时，用文件夹里的 `formation.json`。其余情况用引擎默认站位。

> **只运行你信任的源码。** 本地模式直接运行 C++ 进程，无 Docker 隔离。手写策略可直接编辑 [workspace/my-bot/](workspace/my-bot/bot.cpp)（[baseline](workspace/baseline/bot.cpp) 保留初始模板）。

### 和正式赛的差别

规则、地图、阵型、计分和收发协议都与正式赛相同，差别只在时限。正式赛按 CPU 时间计费（启动准备和首次决策各 1000 毫秒，之后每次 30 毫秒，累计 3 次超时或一次用到预算的 3 倍就停用程序）。本地只有防卡死的墙钟上限：启动和首次决策各 5 秒，之后每次 2 秒，超时、崩溃或输出格式有误就停用该程序。写程序时仍请按正式赛的预算来算。

正式赛只打两队和四队，三队同场是引擎自带的玩法，没有正式成绩可比。

同一局重打，比分可能与正式记录不同。用 91 局淘汰赛（两种对局、七张地图）的动作记录喂给本仓库的裁判，每一帧、每个事件和最终结算都与原记录一致。决赛抽 21 局同样核对，也全部一致。再让选手程序把其中 14 局各重打三遍，42 场里有 33 场从头到尾的动作都与正式记录相同（两队 20/21，四队 13/21）。先出现分歧的都是 Fable、Astra 或 Opus，这三份程序会看自己已经用掉多少 CPU 时间，电脑快慢会改变它们的选择。

---

## 5. 内置陪练、队伍与地图 ID

### 本地陪练（4 种，由弱到强）

| 陪练 ID | 名称 | 组队打法 |
| --- | --- | --- |
| `starter` | 新手 | 各自追最近的敌人，不看队友信号 |
| `pyro` | 纵火犯 | 选定集火目标，分工封路、放火和风推 |
| `storm` | 雷雨 | 分工铺水、雷击和控制 |
| `sage` | 元素大师 | 把候选动作往前推演 2 秒再选，协调补给和集火，少误伤 |

`starter` 也是工作区里起手程序的打法，两者代码不同。

### 队伍

| 队伍 | 队伍 ID | 目录 | 1 号位 | 2 号位 | 3 号位 | 阵型 |
| --- | --- | --- | --- | --- | --- | --- |
| 黄队 | `yellow` | [`league/yellow`](entrants/league/yellow/) | GPT-6.2 Sol `sol` | Step 5 `step` | Claude Opus 5.5 `opus` | 自己定 |
| 绿队 | `green` | [`league/green`](entrants/league/green/) | GPT-6.3 Astra `astra` | Qwen 4 Max `qwen` | 豆包 Seed Evolving `doubao` | 自己定 |
| 蓝队 | `blue` | [`league/blue`](entrants/league/blue/) | Gemini 4 Neon `neon` | MiniMax M4 `minimax` | GLM 5.4 `glm` | 自己定 |
| 红队 | `red` | [`league/red`](entrants/league/red/) | Claude Fable 5.2 `fable` | Kimi K3.1 Pro `kimi` | DeepSeek V4.1 Flash `deepseek` | 引擎默认 |
| 黄队决赛版 | `yellow-final` | [`final/yellow`](entrants/final/yellow/) | `yellow-final/sol`，同淘汰赛版 | `yellow-final/step` | `yellow-final/opus`，同淘汰赛版 | 同淘汰赛版 |
| 绿队决赛版 | `green-final` | [`final/green`](entrants/final/green/) | `green-final/astra` | `green-final/qwen` | `green-final/doubao` | 重新定过 |

选手的席位 ID 也可以写成 `yellow/sol` 这样的全称，只写 `sol` 指淘汰赛版。程序逐字节保留出战的版本，名单里附有每份 `bot.cpp` 和每份阵型内容的 SHA-256。阵型文件只重新排了版，坐标没有改动。

### 7 张地图（`--map all` 按顺序轮换）

| 顺序 | 地图 | ID | 顺序 | 地图 | ID |
| --- | --- | --- | --- | --- | --- |
| 1 | 草原湖 | `meadow` | 5 | 熔火祭坛 | `ember` |
| 2 | 浮空群岛 | `skyisles` | 6 | 雷鸣尖塔 | `spire` |
| 3 | 星界裂环 | `astral` | 7 | 双生神殿 | `twin` |
| 4 | 冰晶圣殿 | `frost` | | | |

开局的三种元素由种子决定，同一局所有人一样。连续 10 个种子正好打遍 10 种开局。

---

## 6. 目录说明

- `workspace.zip`：原版测评工作区。`workspace-final.zip`：决赛前改程序那一轮的工作区。`workspace/` 是仓内练习用的规则、模板和自己的程序目录。
- `entrants/league/`：淘汰赛四支队伍的程序和阵型。`entrants/final/`：黄队和绿队决赛版的程序和阵型。两版的名单都在 `entrants/roster.json`。
- `rules.json`、`game/maps.json`、`game/modes.json`：规则数值、地图和对局模式。
- `native/`：裁判、引擎、陪练和选手接口的 C++ 源码。
- `replay/`：3D 回放台和招式图鉴。Three.js 与链球大战共用一份，放在 `games/ai-chain/replay/three/`。音效与单人赛共用一份，放在 `games/ai-element/replay/sfx/`。
- `prompts/PROMPT.md`：仓内快捷练习提示词。

代码采用仓库的 [MIT 许可证](../../LICENSE)，音效和 Three.js 的来源见 [回放与许可](assets/CREDITS.md)。
