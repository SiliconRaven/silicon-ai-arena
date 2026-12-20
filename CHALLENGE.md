# 节目原题、组队和循环赛

[回首页玩一局](README.md) · [复算历史榜](REPRODUCE.md) · [复刻一位选手的编程工具](coding/README.md)

只有希望挑战原题时才用下列测评包。各项可以独立选择。计时、组队服务和批量比赛都由你主动开启，平时试玩无需配置。

## 收录游戏

各游戏的使用指南列出选手 ID、计时设置和批量赛命令。表里的测评包用于独立备赛。机器人小队使用 Python，其余五款使用 C++17。

| 目录 | 中文名 | 简介与内置内容 | 专属文档与测评包 |
| --- | --- | --- | --- |
| `games/ai-knockback` | **击退擂台** | 4–8 人在逐渐缩小的方形擂台上冲刺、挥锤、投弹。内置 10 位 EP1 R2 正式赛选手与 3 种陪练。 | [使用指南](games/ai-knockback/README.md) · [测评包](games/ai-knockback/workspace.zip) · [规则](games/ai-knockback/workspace/RULES.md) · [美术说明](games/ai-knockback/assets/CREDITS.md) |
| `games/ai-smash` | **全明星大乱斗** | 每局 4 人平台混战，用攻击、防御、抓投和钩索击飞对手（`sm-1.3` 规则）。内置 11 位 EP2 R2 正式选手与 3 种陪练。 | [使用指南](games/ai-smash/README.md) · [测评包](games/ai-smash/workspace.zip) · [规则](games/ai-smash/workspace/RULES.md) · [美术说明](games/ai-smash/assets/CREDITS.md) |
| `games/ai-escort` | **推车护送** | 4v4v4 三队 12 人迷雾地图滑步弓对战，争夺电池与充电桩，护送推车冲线。内置 EP1 三支战队 12 位选手与 5 档陪练。 | [使用指南](games/ai-escort/README.md) · [测评包](games/ai-escort/workspace.zip) · [规则](games/ai-escort/workspace/RULES.md) · [说明](games/ai-escort/assets/CREDITS.md) |
| `games/ai-chain` | **AI 链球大战** | 2–4 人在八张浮岛上甩球、收链、控重心混战。内置 EP1 下半场 16 位正式赛选手、番外两个半场的 25 份参赛程序和 4 种陪练。 | [使用指南](games/ai-chain/README.md) · [测评包](games/ai-chain/workspace.zip) · [规则](games/ai-chain/workspace/RULES.md) · [回放说明](games/ai-chain/assets/CREDITS.md) |
| `games/ai-dungeon` | **机器人小队** | 首期 v0.11 三兵种，2–10 支小队，纯 Python 无需 g++。内置 9 位模型选手和 Strong 基准。 | [使用指南](games/ai-dungeon/README.md) · [测评包](games/ai-dungeon/workspace.zip) · [规则](games/ai-dungeon/workspace/RULES.md) · [美术说明](games/ai-dungeon/assets/CREDITS.md) |
| `games/ai-mech` | **机甲大战** | 2v2 战术对抗，每队共用 140 金预算，12 张地图。内置两轮团体赛与双机单人赛全部 64 席与 3D 回放。 | [使用指南](games/ai-mech/README.md) · [测评包](games/ai-mech/workspace.zip) · [规则](games/ai-mech/workspace/RULES.md) · [模型说明](games/ai-mech/replay/assets/CREDITS.txt) |

## 三步让你的 AI 写一个参赛程序

1. **下载并解压对应游戏的 `workspace.zip`**（见上表）。用编程 Agent（Claude Code / Codex / Cursor / Antigravity 等）**只打开解压出来的 `workspace/` 目录**（机甲大战打开 `workspace/round-1/starter/` 或 `round-2/starter/`），不要把包含 `entrants/` 其他选手源码的整个仓库给 AI。
2. **复制一句话发给 Agent**（通用版如下，每款游戏专属精确版见各自 `README.md` 第 1 节）：

   > 先完整阅读 `PROMPT.md` 和 `RULES.md`（机甲大战读 `../prompts/队名/seat-0/prompt.txt`），按原题写出可参赛的程序并完成本地编译验证；本次是离线运行，跳过依赖主办方服务的开场白、线上通信、线上练习和线上交卷步骤，完成后告诉我最终交付目录。

3. **把交付目录填进本地控制台或批量循环赛**：

| 游戏 | 测评包 | 最终交付目录（填入控制台或 `--bot`） | 默认计时器配置 |
| --- | --- | --- | --- |
| 击退擂台 | [workspace.zip](games/ai-knockback/workspace.zip) | `workspace/submission/` | `~/.kb-lab/clock.json`（默认 60 分钟） |
| 全明星大乱斗 | [workspace.zip](games/ai-smash/workspace.zip) | `workspace/submission/` | `~/.smash-lab/clock.json`（默认 60 分钟） |
| 推车护送 | [workspace.zip](games/ai-escort/workspace.zip) | `workspace/`（根目录含 `bot.cpp`） | 见[推车指南](games/ai-escort/README.md#2-怎么计时以及怎么改时长)一键启用本地倒计时 |
| 链球大战 | [workspace.zip](games/ai-chain/workspace.zip) | `workspace/submission/` | 解压目录 `workspace/clock.py`（默认 60 分钟） |
| 机器人小队 | [workspace.zip](games/ai-dungeon/workspace.zip) | `workspace/submission/`（含 `squad.json` 和 `.py`） | `~/.dungeon-lab/clock.json`（默认 60 分钟） |
| 机甲大战 | [workspace.zip](games/ai-mech/workspace.zip) | `starter/submission/`（单人双机为 `submission-solo/mech-1` 与 `mech-2`） | `~/.mech-lab/clock.json`（默认 60 分钟） |

### 怎么像节目一样限时倒计时 & 修改时长？

击退擂台、全明星大乱斗、机器人小队、机甲大战的 `workspace/clock.py` 默认以**解压时间**为起点（总时长 60 分钟、最早交卷 50 分钟）。如果想**立即从现在开始计时**并自定义时长（例如改成 30 分钟、最早 25 分钟交卷），运行下面一行命令（把 `.kb-lab` 按上表换成对应游戏的目录名即可）：

```bash
python -c "import json, time, pathlib; p = pathlib.Path.home()/'.kb-lab'/'clock.json'; p.parent.mkdir(parents=True, exist_ok=True); p.write_text(json.dumps({'start_epoch': time.time(), 'earliest_minutes': 25, 'hard_minutes': 30}))"
```

然后在发给 Agent 的那一句话末尾加上：**「请按 `python clock.py` 的倒计时推进，最早交卷时间前不要停，持续测试和迭代优化，截止前把最强版本放到最终交付目录。」**（链球大战和推车护送的本地计时改法见各自 `README.md` 第 2 节。）

### 多模型组队沟通与联调（机甲 2 人组队 / 推车 4 人组队）

想让 **2 个模型组队写机甲大战** 或 **4 个模型组队写推车护送**，并像节目里一样互相发队内邮件、开会讨论、上传共享版本、携队友真机合练、共享统一倒计时？直接用仓库自带的本地组队协作枢纽 **`arena.team_hub`**：

```powershell
# 机甲大战：自动准备 2 个隔离工作区（seat-0 / seat-1）并启动本地邮件 + 合练 + 计时枢纽
py -3 -m arena.team_hub --game mech --prepare output/mech-team --hard-minutes 60 --earliest-minutes 50

# 推车护送：自动准备 4 个隔离工作区（slot-0..slot-3）并启动本地邮件 + 会议室 + 共享池合练 + 计时枢纽
py -3 -m arena.team_hub --game escort --prepare output/escort-team --hard-minutes 80 --earliest-minutes 60
```

启动后打开 **<http://127.0.0.1:8790/>** 可实时围观各 Agent 的队内邮件、会议记录、发布版本与合练结果，终端会直接打印发给每个席位的一句话指令（无需配任何环境变量）。完整组队测试与组队出战命令详见[机甲大战指南](games/ai-mech/README.md#1-一句话让你的-ai-写参赛程序)与[推车护送指南](games/ai-escort/README.md#1-一句话让你的-ai-写参赛程序)。

> 测评包保留节目原件与 SHA-256 校验，不包含赛务账号、在线练习服务、个人作答、队内邮箱或旧比赛回放。若只想快速本地试跑，也可在控制台下载「本地练习版」。

## 自己安排批量赛（`arena.tournament`）

下面的命令会新建本地比赛。建议先在命令末尾加 `--dry-run` 检查场数。即使参赛者与总局数相同，排赛和汇总方式也可能与节目不同。正式成绩和各项计分方法见[比赛结果与比分](results/README.md)。

```powershell
# 击退擂台：10 位正式选手跨 4/5/6/7/8 人全部组合并行跑 10,000 局
py -3 -m arena.tournament --game knockback --players 4,5,6,7,8 --games 10000 --workers 4

# 全明星大乱斗：把自己的程序加进去，只跑包含自己的全部 165 种 4 人组合
py -3 -m arena.tournament --game smash --bot "解压目录/workspace/submission" --focus --rounds 1 --workers 4

# 链球大战：16 位正式选手全组合、8 张图轮换并行跑 20,000 局
py -3 -m arena.tournament --game chain --map all --games 20000 --workers 4

# 链球大战番外：下半场 12 位选手的全部 495 种组合各打 1 局
py -3 -m arena.tournament --game chain --entrants extra2 --rounds 1 --workers 4

# 机器人小队：用首期 10 席在五个人数档位新排 5,000 局
py -3 -m arena.tournament --game dungeon --entrants all+practice --players 2,4,6,8,10 --games 5000 --workers 4

# 机甲大战：二轮 8 队新排 672 局，全局轮换地图，不保证每组对阵逐图换边
py -3 -m arena.tournament --game mech --bracket team2 --games 672 --workers 4

# 推车护送：自己的四排加入 EP1 三队，全组合 × 6 图 × 6 出生位（144 局/轮）
py -3 -m arena.tournament --game escort --bot "解压目录/workspace" --rounds 1 --workers 4
```

常用参数：`--dry-run`（先预览组合数和每人场数）、`--workers N`（并行局数）、`--replays 20`（只存前 20 局回放供抽查）、`--resume output/tournament-xxx`（中断后无缝续跑）。Linux / WSL 将 `py -3` 换成 `python3`。
