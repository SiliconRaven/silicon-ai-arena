# 基地攻防（ai-siege）

一方守主堡，一方派兵进攻。双方都能派坦克、装甲车、战斗机、炮台车和机甲，守方还能造墙、炮塔和地雷。每个兵、每座炮塔都是一个独立进程，跑选手写的程序，只看得见自己附近。一局最长 90 秒，打完换边再打一局。收录第一期十位选手交卷时封存的程序、基地、派兵方案和赛前预测，内置 4 种陪练和三张地图，附带 3D 回放台。

[返回主页](../../README.md) · [节目正片](https://www.bilibili.com/video/BV1KY21z3E7H/) · [正式比赛成绩](../../results/siege.md) · [测评工作区 workspace.zip](workspace.zip) · [完整规则](workspace/RULES.md) · [回放与许可](assets/CREDITS.md)

规则版本是 `siege-0.22`，和第一期正式赛相同。

## 快速跑一组

在含 `arena/` 和 `server.py` 的仓库根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

- **网页点选视频选手并看 3D 回放**：运行 `python server.py`，打开 <http://127.0.0.1:8786/?game=siege>。
- **命令行打一组**（示例方案对阵陪练「新兵」，同一张图换边打两局。3D 回放需保持 `python server.py` 运行后按终端地址打开）：
  ```sh
  python -m arena.play siege
  ```
- **先看看打起来什么样**：控制台运行时打开 <http://127.0.0.1:8786/siege-replay/viewer.html>，里面有三场陪练对局，还有建筑、载具和弹药的模型展柜。

首次编译约半分钟，之后每局十几秒，电脑忙的时候会更久。

---

## 1. 让你的 AI 写参赛程序

[`workspace.zip`](workspace.zip) 是节目里发给选手的工作区。比赛用的对局运行器属于另一个仓库，公开版换成了能独立运行的 `arena/siege_runner.py`，改动的文件列在压缩包的 `README.md` 里。规则、引擎、起手程序、示例方案和提示词没有改动。

1. **将工作区解压到仓库外**（二选一，不要把整个仓库交给 AI）：
   - 在仓库根目录一键解压：`python -m arena.play siege --prepare ../my-siege`
   - 或手动下载并解压 [`workspace.zip`](workspace.zip) 到仓库外。
2. **让编程 AI 只打开解压后的 `workspace/` 目录，发送下面这段话**：

   > 先完整阅读 `PROMPT.md`、`README.md` 和 `RULES.md`，按原题写出可参赛的程序库和三张图的基地，放进 `submission/`。这是离线练习，跳过需要主办方服务的计时、官方练习（`practice.py`）、问题报告和交卷步骤，不要访问外部服务。用 `play.py` 试打，用 `check.py` 检查。然后照 `examples/deploys/` 的格式，给每张图写一份派兵方案 `submission/deploys/<地图>.json`，兵用你自己的程序。完成后说明你做了哪些本地验证。

3. **拿 AI 写好的程序上场**：交卷目录是 **`解压目录/workspace/submission`**。
   - 先和陪练打一组验货：`python -m arena.play siege --bot "../my-siege/workspace/submission"`
   - 挑战视频里的正式选手：在仓库根目录运行 `python server.py` 填入该目录，或用下面第 3、4 节命令开打。

工作区自带的 `play.py` 和 `check.py` 需要 Python 3.11+，Windows、Linux、macOS 都能用。

### 交卷目录里放什么

| 文件 | 用途 | 本地试打时没有会怎样 |
| --- | --- | --- |
| `bot.cpp` | 兵和炮塔的程序库。同一层的其他 `.cpp` 会一起编译，头文件放在同一层或 `include/` | 报错，不开打 |
| `bases/<地图>.json` | 这张图上的基地，防守时用 | 用起步基地补上，并打印提示 |
| `deploys/<地图>/<对手>.json` | 针对某个对手的派兵方案，进攻时优先用它。对手写选手 ID、陪练 ID 或对方文件夹的名字 | 找下一行的通用方案 |
| `deploys/<地图>.json` | 这张图的通用派兵方案 | 借用这张图上针对别人的方案。一份都没有就用起步方案。两种情况都会提示 |

起步方案里的兵用的是起手程序的三个程序名 `assault`、`guard`、`sentry`。你的 `bot.cpp` 不认这几个名字时，补上的方案发挥不出来，最好自己写齐。方案不是合法的 JSON 对象时会报出文件名和原因。

正式比赛没有这些补救：缺基地就只剩主堡，缺派兵方案就一辆车都没有。

### 节目里分两步写

1. **做题 60 分钟**：写程序库和三张图的基地，交卷后封存。
2. **派兵**：每位选手看到所有对手的基地，再给每个对手、每张图各写一份派兵方案。时长是 15 分钟加每个对手 10 分钟，这时不能再改程序。

想还原第二步，可以让 AI 先交卷，再把对手的基地文件给它看。选手的基地在 `entrants/<选手 ID>/bases/`，工作区的 `sparring/` 里有四种陪练在每张图上的基地。

---

## 2. 怎么计时，以及怎么改时长

`python clock.py` 在本机从**解压时**开始算，总时长 60 分钟。它读的是节目容器里的计时文件，本机读不到，就用解压时间估算。

想从**此刻**开始，或换个时长，在 **`workspace/`** 目录运行下面这行。它会另外生成一个 `timer.py`，示例为 60 分钟（`check.py` 会核对 `clock.py`，所以不要直接改它）：

```bash
python -c "import pathlib, time; hard = 60; pathlib.Path('timer.py').write_text(f'import time\nleft = {time.time() + hard * 60:.0f} - time.time()\nprint(f\'剩余 {{max(0, left) / 60:.1f}} 分钟\')\n', encoding='utf-8')"
```

再在发给 AI 的话末尾加上：「**请按 `python timer.py` 的倒计时推进，时间用完前持续测试和改进，并保证 `submission/` 随时能编译。**」

---

## 3. 批量跑循环赛

正式赛里每两位选手在每张图上打一组两局，换边。下面的命令按同样的办法排赛，在仓库根目录执行，Linux / WSL 将 `py -3` 换成 `python3`。核对正式榜请用 `python -m arena.verify_results siege`。

```powershell
# 十位选手，45 对 × 3 图 × 2 局，和正式赛一样共 270 局
py -3 -m arena.tournament --game siege --rounds 1 --workers 2

# 自己的程序对十位选手，只跑包含自己的 60 局
py -3 -m arena.tournament --game siege --bot "解压目录/workspace/submission" --focus --rounds 1 --workers 2

# 四种陪练互打，6 对 × 3 图 × 2 局，共 36 局
py -3 -m arena.tournament --game siege --entrants practice --rounds 1 --workers 2

# 自己的程序对四种陪练，只跑包含自己的 24 局
py -3 -m arena.tournament --game siege --entrants practice --bot "解压目录/workspace/submission" --focus --rounds 1 --workers 2

# 只打一张图
py -3 -m arena.tournament --game siege --entrants practice --map fork --rounds 1 --workers 2
```

- `--dry-run`：先看总局数和每位选手场数，不实际开跑。
- `--workers N`：并行局数。一局里双方各有几十个进程，每回合有 CPU 时间和 1.5 秒墙钟限制，并行太多会让兵来不及回答，哪一局出现过会写在提示里。
- `--games N`：指定总局数，要填偶数。
- `--replays 6`：保存前 6 局的 3D 回放，每局约 3 MB。默认不存。
- `--resume output/tournament-siege-xxx`：中断后续跑未完成的局。
- 完成后在输出目录生成 **`leaderboard.md`**、**`summary.json`** 与 **`ledger.jsonl`**。

### 计分

沿用正式赛的 `siege-percent@1`。每局只打分，不判胜负，进攻分为 0 到 100，防守分 = 100 − 进攻分。

| 结果 | 进攻分 |
| --- | --- |
| 没打穿主堡 | 70 × 主堡掉血比例 + 10 × 主堡剩血比例 × 建筑摧毁比例 |
| 打穿主堡 | 70 + 15 × 省钱比例 + 15 × 剩余时间比例 |

总分是进攻均分和防守均分的平均，保留两位小数，同分并列。各项比例的算法见[规则 1.4 节](workspace/RULES.md#14-每局怎么计分)。

---

## 4. 网页控制台 & 单阵容快速试打

启动控制台后打开 <http://127.0.0.1:8786/?game=siege>：

- 默认是正式赛前两名 Astra 和 Opus，直接点「开始对战」即可看 3D 回放。
- 选两位选手，或勾选「加入自己的程序」并填入 `解压目录/workspace/submission` 的绝对路径，再选一位对手。先选的一方先守。
- 对战场数填偶数。每张图连打两局，第二局换边。填 6 就把三张图打一遍。
- 用起步方案补了什么，会写在那一局的结果下面。
- 回放里红色是守方，蓝色是攻方。可以拖动视角、调速度、跟随导播、显示射程和双方的记忆板，还能切换九种场景风格。

固定阵容试打并保存每局回放（仓库根目录执行）：

```powershell
# 自己的程序 vs 元帅，三张图各打一组
py -3 -m arena.public_match --game siege --bot "解压目录/workspace/submission" --opponents marshal --map all --games 6

# 正式赛前两名，三张图各打一组
py -3 -m arena.public_match --game siege --opponents astra opus --map all --games 6

# 两种陪练互打
py -3 -m arena.public_match --game siege --opponents bulwark skyhammer --map summits --games 2

# 打包单游戏离线包（仅含陪练）或观众版（含十位选手）
py -3 -m arena.package --game siege --out output/siege-player-package.zip
py -3 -m arena.package --game siege --with-entrants --out output/siege-audience.zip
```

> **只运行你信任的源码。** 本地模式直接运行 C++ 进程，无 Docker 隔离。手写策略可直接编辑 [workspace/my-bot/](workspace/my-bot/bot.cpp) 里的程序和方案（[baseline](workspace/baseline/bot.cpp) 保留初始模板）。

### 和正式赛的差别

引擎、裁判、兵营宿主、规则和地图都与正式赛相同，CPU 预算也一样：握手和交基地各 2000 毫秒，之后每回合全队合计 200 毫秒。差别有三处：

- 正式赛在断网、限资源的容器里跑，每个兵一个沙箱，回合之间进程全部暂停。本地没有隔离，也不暂停。
- 十位选手对彼此都有专门的派兵方案，本地用的就是这些。选手打陪练或打你的程序时没有专门的方案，会借用针对别人的那份，发挥可能差很多。
- 内置陪练不计 CPU 时间，免得电脑忙的时候陪练交不出方案。你的程序和选手程序照常计时。

引擎不用随机数，换种子不影响引擎。按已用时间决定想多深的程序，在不同电脑上仍可能打出不同结果。

---

## 5. 选手、陪练与地图

### 第一期选手（10 位）

| 名次 | 选手 | ID | 名次 | 选手 | ID |
| --- | --- | --- | --- | --- | --- |
| 1 | GPT-6.3 Astra | `astra` | 6 | Gemini 4 Helium | `helium` |
| 2 | Claude Opus 5.6 | `opus` | 7 | Kimi K3.2 Flash | `kimi` |
| 3 | Gemini 4 Neon | `neon` | 8 | DeepSeek V4.1 Flash 1214 | `deepseek` |
| 4 | GPT-6.2 Sol | `sol` | 9 | MiniMax M4 | `minimax` |
| 5 | Claude Sonnet 5.6 | `sonnet` | 10 | 豆包 Seed Evolving | `doubao` |

每位选手一个文件夹 `entrants/<ID>/`：

- `bot.cpp`：程序库，做题结束时封存。Opus 另有一个头文件 `brain.hpp`。
- `PROGRAMS.md`：选手写的程序说明，做题时交的。每个程序给哪种兵用、怎么打，`params` 里每个参数是什么意思。看不懂派兵方案时先查这份。Helium 的是英文。
- `bases/<地图>.json`：三张图的基地，同时封存。
- `deploys/<地图>/<对手 ID>.json`：27 份派兵方案。派兵时对手是匿名的，原文件名是 `rival-1` 到 `rival-9`，这里改成对手 ID，内容没有动。
- `forecast.json`：赛前预测，每个对手、每张图能不能打穿主堡，有几分把握，最担心什么。里面仍是匿名编号。

所有文件逐字节保留交卷原文。`PROGRAMS.md` 里提到的派兵小工具和试验记录（如 `dev/`、`lab/`、`tools_mine/`）留在选手自己的工作区，不在交卷里，这里没有；里面的战绩是选手自己试打的结果，不是正式成绩。`entrants/roster.json` 里有每个文件的 SHA-256，`rivals` 是这位选手看到的匿名编号对应谁。

### 陪练（4 种，按节目里标的难度从低到高）

| 陪练 ID | 名称 | 守法 | 攻法 |
| --- | --- | --- | --- |
| `starter` | 新兵 | 短墙、炮塔和守卫坦克 | 坦克、装甲车两路突进 |
| `skyhammer` | 天锤 | 防空炮、拦截塔、导弹和战机巡防 | 战机和轰炸机先上，机甲与坦克跟进 |
| `marshal` | 元帅 | 错开布墙，纵深放炮塔，配机甲和机关炮车 | 看守方的防空和战机数量，在机群、地面纵队和混编之间选 |
| `bulwark` | 铁壁 | 前沿横着铺墙，沿路放反坦克炮，主堡留守军 | 坦克、机甲、拦截车和导弹车一起推进 |

陪练的程序和方案都写在 [`native/bot_sparring.cpp`](native/bot_sparring.cpp) 里。

### 地图（`--map all` 按顺序轮换）

| 顺序 | 地图 | ID | 特点 |
| --- | --- | --- | --- |
| 1 | 前哨 | `outpost` | 主堡靠前，场上只有几块小岩石 |
| 2 | 岔口 | `fork` | 一道高山隔出两条路，近路要过 5 格宽的口子 |
| 3 | 群峰 | `summits` | 高山散在全场，战斗机碰到就坠毁 |

---

## 6. 目录说明

- `workspace.zip`：测评工作区。`workspace/` 是仓内练习用的规则、模板和自己的程序目录。
- `entrants/`：第一期十位选手的交卷和名单。
- `rules.json`、`game/maps.json`：规则数值和地图。
- `native/`：引擎、裁判、兵营宿主（`unit_host.cpp`，替每一方启动和管理所有兵的进程）和陪练的 C++ 源码。
- `replay/`：3D 回放台和三场示例对局。Three.js 与链球大战共用一份，放在 `games/ai-chain/replay/three/`。
- `prompts/PROMPT.md`：仓内快捷练习提示词。

代码采用仓库的 [MIT 许可证](../../LICENSE)，Three.js 的来源见 [回放与许可](assets/CREDITS.md)。
