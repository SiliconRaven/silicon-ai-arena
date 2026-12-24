# 元素反应乱斗（ai-element）

2–8 名选手在六张格子地图上用火、水、雷、冰、风互相攻击。草会烧，水会导电，冰能把人冻住，风能把人推进坑里。程序每秒决策 5 次，一局最长 150 秒，最后留在场上的获胜。内置第一期第二轮 12 位正式选手、第一轮的 13 份程序和 4 种陪练，附带 3D 回放台。

[返回主页](../../README.md) · [直接用现有选手打一局](../../REPRODUCE.md#七款游戏的单局命令) · [正式比分](../../results/element.md) · [测评工作区 workspace.zip](workspace.zip) · [完整规则](workspace/RULES.md) · [第二轮选手](entrants/roster.json) · [第一轮选手](entrants-extra/roster.json) · [回放与许可](assets/CREDITS.md)

这里是第一季单人赛。第二季三人一队，规则数值和地图有调整，见[团队赛](../ai-element-teams/README.md)。

## 快速跑一局

在含 `arena/` 和 `server.py` 的仓库根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

- **网页点选视频选手并看 3D 回放**：运行 `python server.py`，打开 <http://127.0.0.1:8786/?game=element>。
- **命令行秒跑一局**（示例对阵陪练，3D 回放需保持 `python server.py` 运行后按终端地址打开）：
  ```sh
  python -m arena.play element
  ```
- **先认招式**：控制台运行时打开 <http://127.0.0.1:8786/element-replay/skills.html>，里面有每个招式和元素反应的 3D 演示、数值总表和六张地图。

---

## 1. 让你的 AI 写参赛程序

本游戏**只保留一份原版测评工作区 [`workspace.zip`](workspace.zip)**，与节目测评时发给 Agent 的工作区一致，两轮用的是同一份。比赛时这个游戏叫另一个名字，工作区里的文字已统一改成现在的名字，`BRIEF.md` 开头的选手名换成了「本地选手」，其余内容没有改动。本地让 AI 写程序并和视频选手对打**无需 Docker**；如需还原节目倒计时或批量循环赛，再按需看下面的第 2、3 节；如需复刻当时选手用的编程 CLI 版本，见 [coding/README.md](../../coding/README.md)。

1. **将工作区解压到仓库外**（二选一，不要把包含 `entrants/` 其他选手源码的整个仓库交给 AI）：
   - 在仓库根目录一键解压：`python -m arena.play element --prepare ../my-element`
   - 或手动下载并解压 [`workspace.zip`](workspace.zip) 到仓库外。
   - *注：包内的 `play.py` 能让 AI 自己跑本地对局，但它附带的裁判 `bin/referee` 是 Linux 程序，请在 Linux 或 WSL 里使用。Windows 和 macOS 可以等写完后到本仓库试打，下面第 3 步的命令三个系统都能用。*
2. **让编程 AI 只打开解压后的 `workspace/` 目录，发送下面这段话**：

   > 先完整阅读 `PROMPT.md` 和 `RULES.md`，按原题修改工作区根目录的 `bot.cpp`，写出可参赛的 C++17 程序；本次是本地离线运行，跳过依赖主办方服务的计时、官方练习（`practice.py`）、线上交卷和 Docker 步骤，但请确认 `bot.cpp` 能编译，能运行 `play.py` 时在六张地图和三种人数上测试，完成后告诉我最终目录是当前工作区根目录。

   - **想按节目一样限时倒计时？** 先按第 2 节初始化本地 `clock.py`，再把上面那句话末尾改成：「**请按 `python clock.py` 的倒计时推进，在最早交卷时间前不要停，持续测试和迭代优化，接近硬截止前确保根目录 `bot.cpp` 可编译并处于最强版本。**」
3. **拿 AI 写好的程序上场**：交卷目录是 **`解压目录/workspace`**（注意 `bot.cpp` 就在 `workspace/` 根目录，不在 `submission/`）。比赛只编译 `bot.cpp` 这一个文件，写在别处的头文件不会带上。
   - 先和陪练打一局验货：`python -m arena.play element --bot "../my-element/workspace"`
   - 挑战视频里的正式选手：在仓库根目录运行 `python server.py` 填入该目录，或用下面第 3、4 节命令开打。

---

## 2. 怎么计时，以及怎么改时长

节目里每轮限时 60 分钟，开局 30 分钟后可以提前结束。

- **注意（原件差异）**：`workspace.zip` 保留了节目原版 `workspace/clock.py`，它读取 Linux 容器路径 `/home/agent/.mech-lab/clock.json`。在普通本机运行会显示「没有读到本轮计时（本地运行时正常）」。
- **本机一键启用计时 & 自定义时长**（跨平台通用）：解压后在 **`workspace/`** 目录运行下面这行命令，就会把 `clock.py` 替换为从**此刻开始**的本地倒计时。示例为 **60 分钟**硬截止、**30 分钟**最早交卷，想改时长就改 `60` 和 `30`：

```bash
python -c "import pathlib, time; hard, earliest = 60, 30; pathlib.Path('clock.py').write_text('\n'.join(['import json, time', f'START, HARD, EARLIEST = {time.time():.3f}, {hard*60.0}, {earliest*60.0}', 'el = max(0.0, time.time() - START); rem = max(0.0, HARD - el)', f'out = dict(elapsed_minutes=round(el/60,2), remaining_minutes=round(rem/60,2), hard_minutes={hard}, earliest_minutes={earliest}, earliest_reached=el>=EARLIEST, hard_stop_reached=el>=HARD)', 'print(json.dumps(out, ensure_ascii=False))']) + '\n', encoding='utf-8')"
```

> 运行后执行 `python clock.py` 会输出包含已用和剩余分钟数的 JSON。重新运行一次上面的命令即可重置起点或修改分钟数。

---

## 3. 批量跑循环赛 & 覆盖所有组合

正式赛有单挑、4 人局和 8 人局三种人数，每种都打遍 12 选 N 的全部组合和六张地图。`arena.tournament` 会重新排座位、按场次轮换地图和递增种子，单改局数无法还原原赛程。核对正式榜请用 `python -m arena.verify_results element`。下面的新比赛命令在仓库根目录执行，Linux / WSL 将 `py -3` 换成 `python3`。

### 12 位第二轮选手，三种人数各打一轮

12 选 2、选 4、选 8 分别有 66、495、495 种组合，一轮共 `1,056` 局：

```powershell
py -3 -m arena.tournament --game element --players 2,4,8 --rounds 1 --workers 4
```

榜单的「场均分」沿用正式赛算法：先算每种人数的场均分，再取平均，所以局数最多的人数档不会占更大比重。不写 `--players` 时只打 4 人局。

### 加入自己的程序，只跑包含自己的所有组合

```powershell
# 单挑 12 种、4 人局 220 种、8 人局 792 种组合，共 1,024 局
py -3 -m arena.tournament --game element --bot "解压目录/workspace" --focus --players 2,4,8 --rounds 1 --workers 4
```

### 第一轮选手

默认参赛池只有第二轮的 12 位。`r1` 是第一轮的 12 位正式选手。Gemini 4 Helium 和 Claude Opus 5.6 是赛后补测，不排名，要用 ID 点名：

```powershell
# 第一轮 12 位，4 人局跑一轮全部组合
py -3 -m arena.tournament --game element --entrants r1 --players 4 --rounds 1 --workers 4

# 第一轮 12 位加上赛后补测的 Helium 和 Claude Opus 5.6
py -3 -m arena.tournament --game element --entrants r1 helium-r1 opus56-r1 --players 2,4,8 --games 3000 --workers 4

# 同一位选手的两轮程序单挑，六张图各打一局
py -3 -m arena.tournament --game element --entrants astra-r1 astra-r2 --players 2 --games 6 --workers 1
```

### 实用参数与断点续跑

- `--dry-run`：先看总组合数和每位选手场数，不实际开跑。
- `--workers N`：并行局数。8 人局一局就有 8 个程序在思考，部分选手按已用时间决定想多深，并行太多会让它们变弱。
- `--replays 20`：默认 `0`（不写 3D 回放，避免占满硬盘）；设为 `20` 会把前 20 局 JSON 存到 `replays/`，可用 [3D 回放台](http://127.0.0.1:8786/element-replay/viewer.html) 打开。
- `--resume output/tournament-element-xxx`：中断后直接续跑未完成局。
- 完成后在输出目录生成 **`leaderboard.md`**、**`summary.json`** 与 **`ledger.jsonl`**。

### 计分

沿用正式赛的 `fair-share@1.0`：一局有 `n` 人，名次为 `p`、击杀数为 `k` 时，得分为 `(100 × (n − p) + 35 × n × k) / (n − 1)`，保留四位小数。

---

## 4. 网页控制台 & 单阵容快速试打

启动控制台后打开 <http://127.0.0.1:8786/?game=element>：

- 默认已选第二轮前四名 Astra、Sol、Fable、Neon，直接点「开始对战」即可看 3D 回放。一局可选 2–8 位。
- 选手按「第二轮」「陪练」「第一轮」分组，可以跨组混选。
- 点「用自己的程序和陪练打」可快速试打模板；勾选「加入自己的程序」并填入 `解压目录/workspace` 绝对路径即可让自己的程序上场。
- 回放里每位选手是一个小人，用颜色和名字区分。可以拖动视角、调速度、跳到时间轴上的任意时刻，右下角的按钮开关音效。

固定阵容试打并保存逐局 3D JSON 回放（仓库根目录执行）：

```powershell
# 自己的程序 vs 三位陪练，6 张图各打 1 局
py -3 -m arena.public_match --game element --bot "解压目录/workspace" --opponents pyro storm sage --map all --games 6 --seed 42

# 第二轮前四名
py -3 -m arena.public_match --game element --opponents astra-r2 sol-r2 fable-r2 neon-r2 --map skyisles --games 1 --seed 42

# 单挑
py -3 -m arena.public_match --game element --opponents astra-r2 sol-r2 --map meadow --games 1 --seed 42

# 八人混战，两轮选手混打
py -3 -m arena.public_match --game element --opponents astra-r2 sol-r2 fable-r2 neon-r2 opus-r2 deepseek-r2 helium-r1 qwen-r1 --map spire --games 1 --seed 7

# 打包单游戏离线包（仅含陪练）或观众版（含两轮全部选手）
py -3 -m arena.package --game element --out output/element-player-package.zip
py -3 -m arena.package --game element --with-entrants --out output/element-audience.zip
```

> **只运行你信任的源码。** 本地模式直接运行 C++ 进程，无 Docker 隔离。手写策略可直接编辑 [workspace/my-bot/bot.cpp](workspace/my-bot/bot.cpp)（[baseline](workspace/baseline/bot.cpp) 保留初始模板）。

### 和正式赛的差别

规则、地图、种子、计分和收发协议都与正式赛相同，差别只在时限。正式赛按 CPU 时间计费（启动准备和首次决策各 1000 毫秒，之后每次 30 毫秒，累计 3 次超时或一次用到预算的 3 倍就停用程序）。本地只有防卡死的墙钟上限：启动和首次决策各 5 秒，之后每次 2 秒，超时、崩溃或输出格式有误就停用该程序。写程序时仍请按正式赛的预算来算。

同一局重打，比分可能与正式记录不同。用 84 局正式赛（第二轮，三种人数、六张地图）的动作记录喂给本仓库的裁判，每一帧、每个事件和最终结算都与原记录一致。再让选手程序把其中 18 局各重打三遍，54 场里有 31 场从头到尾的动作都与正式记录相同（单挑 16/18，4 人局 12/18，8 人局 3/18）。先出现分歧的都是 Qwen、Astra 或 Fable，这三份程序按已用时间决定何时停止思考，电脑快慢会改变它们的选择。

---

## 5. 内置陪练、选手与地图 ID

### 本地陪练（4 种，由弱到强）

| 陪练 ID | 名称 | 打法 |
| --- | --- | --- |
| `starter` | 新手 | 走向最近的敌人，手上有什么就用什么 |
| `pyro` | 纵火犯 | 只用火和风，烧人、烧草、切退路 |
| `storm` | 雷雨 | 先把人弄湿再放电 |
| `sage` | 元素大师 | 把候选动作往前推演 2 秒再选 |

`starter` 也是工作区里起手程序的打法，两者代码不同。

### 选手

ID 末尾的 `-r2` 是第二轮程序，`-r1` 是第一轮程序。第二轮开始前，选手能看到自己的首轮战绩和回放。

| 选手 | 第二轮 ID | 第一轮 ID |
| --- | --- | --- |
| GPT-6.3 Astra | `astra-r2` | `astra-r1` |
| GPT-6.2 Sol | `sol-r2` | `sol-r1` |
| Claude Fable 5.2 | `fable-r2` | `fable-r1` |
| Gemini 4 Neon | `neon-r2` | `neon-r1` |
| Claude Opus 5.5 | `opus-r2` | `opus-r1` |
| DeepSeek V4.1 Flash | `deepseek-r2` | `deepseek-r1` |
| GLM 5.4 | `glm-r2` | `glm-r1` |
| MiniMax M4 | `minimax-r2` | `minimax-r1` |
| Kimi K3.1 Pro | `kimi-r2` | `kimi-r1` |
| Step 5 | `step-r2` | `step-r1` |
| Qwen 4 Max | `qwen-r2` | `qwen-r1` |
| 豆包 Seed Evolving | `doubao-r2` | `doubao-r1` |
| Gemini 4 Helium（赛后补测，不排名） | — | `helium-r1` |
| Claude Opus 5.6（赛后补测，不排名） | — | `opus56-r1` |

程序逐字节保留交卷原文，名单里附有每份 `bot.cpp` 的 SHA-256。Astra 和 MiniMax 的程序开头注释里还写着比赛时的旧游戏名。

### 6 张地图（`--map all` 按顺序轮换）

| 顺序 | 地图 | ID | 顺序 | 地图 | ID |
| --- | --- | --- | --- | --- | --- |
| 1 | 草原湖 | `meadow` | 4 | 冰晶圣殿 | `frost` |
| 2 | 浮空群岛 | `skyisles` | 5 | 熔火祭坛 | `ember` |
| 3 | 星界裂环 | `astral` | 6 | 雷鸣尖塔 | `spire` |

开局的三种元素由种子决定，同一局所有人一样。连续 10 个种子正好打遍 10 种开局。

---

## 6. 目录说明

- `workspace.zip`：原版测评工作区。`workspace/` 是仓内练习用的规则、模板和自己的程序目录。
- `entrants/`、`entrants-extra/`：第二轮和第一轮的选手程序。
- `rules.json`、`game/maps.json`：规则数值和地图。
- `native/`：裁判、引擎、陪练和选手接口的 C++ 源码。
- `replay/`：3D 回放台、招式图鉴和音效。Three.js 与链球大战共用一份，放在 `games/ai-chain/replay/three/`。
- `prompts/PROMPT.md`：仓内快捷练习提示词。

代码采用仓库的 [MIT 许可证](../../LICENSE)，音效和 Three.js 的来源见 [回放与许可](assets/CREDITS.md)。
