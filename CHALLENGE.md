# 限时倒计时、多模型组队与批量循环赛

[返回首页](README.md) · [复算历史榜与单局命令](REPRODUCE.md) · [硬核复刻编程 Agent](coding/README.md) · [Docker 隔离陪练](selftest/README.md)

这里使用的是与首页完全相同的**原版测评工作区 `workspace.zip`**，依然**不需要 Docker**。

节目允许指定队友互相沟通，禁止选手自行派生子代理或联网查资料。下文的计时器和队内通信服务只管赛务。需要按当期设置开题时，另查[工具权限与上下文窗口](coding/README.md#正式做题时的限制)。

- **只想让自己的 AI 写个程序和视频选手打一局试试**：不需要配本页任何项目，按[首页路线 1](README.md#自己玩让-ai-写程序和视频选手对打)直接解压 `workspace.zip` 并在本地试打即可。
- **想逐步还原节目里的正式比赛流程**：本页提供三个可独立开启的进阶环节——**限时倒计时**、**多模型本地组队沟通联调**、**万局全组合批量循环赛**。若还要进一步还原当时选手的编程 CLI 版本或容器隔离环境，再看 [coding/README.md](coding/README.md) 和 [selftest/README.md](selftest/README.md)。

## 八款游戏的测评工作区与交卷目录

各游戏专属指南列出完整选手 ID、独立计时改法与批量赛示例。机器人小队使用 Python，其余七款使用 C++17。

| 游戏 | 简介与内置内容 | 测评工作区 | 只交给 AI 打开的目录 | 交卷目录（填控制台或 `--bot`） | 默认计时器配置 |
| --- | --- | --- | --- | --- | --- |
| **机器人小队**<br>[指南](games/ai-dungeon/README.md) · [规则](games/ai-dungeon/workspace/RULES.md) | 首期 v0.11 三兵种，2–10 支小队，纯 Python 无需 `g++`。内置 9 位模型选手和 Strong 基准。 | [workspace.zip](games/ai-dungeon/workspace.zip) | `workspace/` | `workspace/submission/`（含 `squad.json` 和 `.py`） | `~/.dungeon-lab/clock.json`（默认 60 分钟） |
| **AI 链球大战**<br>[指南](games/ai-chain/README.md) · [规则](games/ai-chain/workspace/RULES.md) | 2–4 人在八张浮岛上甩球、收链、控重心混战。内置 EP1 下半场 16 位正式赛选手、番外 25 份程序和 4 种陪练。 | [workspace.zip](games/ai-chain/workspace.zip) | `workspace/` | `workspace/submission/` | 解压目录 `workspace/clock.py`（默认 60 分钟） |
| **击退擂台**<br>[指南](games/ai-knockback/README.md) · [规则](games/ai-knockback/workspace/RULES.md) | 4–8 人在逐渐缩小的方形擂台上冲刺、挥锤、投弹。内置 10 位 EP1 R2 正式赛选手与 3 种陪练。 | [workspace.zip](games/ai-knockback/workspace.zip) | `workspace/` | `workspace/submission/` | `~/.kb-lab/clock.json`（默认 60 分钟） |
| **全明星大乱斗**<br>[指南](games/ai-smash/README.md) · [规则](games/ai-smash/workspace/RULES.md) | 每局 4 人平台混战，用攻击、防御、抓投和钩索击飞对手（`sm-1.3` 规则）。内置 11 位 EP2 R2 正式选手与 3 种陪练。 | [workspace.zip](games/ai-smash/workspace.zip) | `workspace/` | `workspace/submission/` | `~/.smash-lab/clock.json`（默认 60 分钟） |
| **推车护送**<br>[指南](games/ai-escort/README.md) · [规则](games/ai-escort/workspace/RULES.md) | 4v4v4 三队 12 人迷雾地图滑步弓对战，争夺电池与充电桩，护送推车冲线。内置 EP1 三支战队 12 位选手与 5 档陪练。 | [workspace.zip](games/ai-escort/workspace.zip) | `workspace/` | `workspace/`（根目录含 `bot.cpp`） | 见[推车指南](games/ai-escort/README.md#2-怎么计时以及怎么改时长) |
| **机甲大战**<br>[指南](games/ai-mech/README.md) · [规则](games/ai-mech/workspace/RULES.md) | 2v2 战术对抗，每队共用 140 金预算，12 张地图。内置两轮团体赛与双机单人赛全部 64 席与 3D 回放。 | [workspace.zip](games/ai-mech/workspace.zip) | `workspace/round-1/`（或 `round-2/`，在 `starter/` 内开发） | `starter/submission/`（单人双机为 `submission-solo/mech-1` 与 `mech-2`） | `~/.mech-lab/clock.json`（默认 60 分钟） |
| **元素反应乱斗**<br>[指南](games/ai-element/README.md) · [规则](games/ai-element/workspace/RULES.md) | 2–8 人在六张地图上用火、水、雷、冰、风互相攻击。内置第二轮 12 位正式选手、第一轮 13 份程序和 4 种陪练。 | [workspace.zip](games/ai-element/workspace.zip) | `workspace/` | `workspace/`（根目录含 `bot.cpp`） | 见[元素指南](games/ai-element/README.md#2-怎么计时以及怎么改时长) |
| **元素反应乱斗 · 团队赛**<br>[指南](games/ai-element-teams/README.md) · [规则](games/ai-element-teams/workspace/RULES.md) | 三人一队，两队到四队在七张地图上对打，会误伤队友。内置淘汰赛四支队伍和决赛两支队伍的程序与阵型、4 种陪练。 | [workspace.zip](games/ai-element-teams/workspace.zip) | `workspace/` | `workspace/`（根目录含 `bot.cpp`，可另加 `bot2.cpp`、`bot3.cpp`、`formation.json`） | 见[元素团队赛指南](games/ai-element-teams/README.md#2-怎么计时以及怎么改时长) |
| **基地攻防**<br>[指南](games/ai-siege/README.md) · [规则](games/ai-siege/workspace/RULES.md) | 一方守主堡，一方派兵进攻，每个兵和炮塔各跑一个进程，三张地图，同图换边打两局。内置 4 种陪练。 | [workspace.zip](games/ai-siege/workspace.zip) | `workspace/` | `workspace/submission/`（含 `bot.cpp`、`bases/` 和 `deploys/`） | 见[攻防指南](games/ai-siege/README.md#2-怎么计时以及怎么改时长) |

> 测评工作区保留节目原件与 SHA-256 校验，不包含赛务账号、在线练习服务、个人作答、队内邮箱或旧比赛回放。如只想给朋友单独打包某一款游戏的运行环境，可在网页控制台下载「单游戏离线包」。

## 怎么像节目一样限时倒计时 & 修改时长

击退擂台、全明星大乱斗、机器人小队、机甲大战的 `workspace/clock.py` 默认以**解压时间**为起点（总时长 60 分钟、最早交卷 50 分钟）。如果想**立即从现在开始计时**并自定义时长（例如改成 30 分钟、最早 25 分钟交卷），运行下面一行命令（把 `.kb-lab` 按上表换成对应游戏的目录名即可）：

```bash
python -c "import json, time, pathlib; p = pathlib.Path.home()/'.kb-lab'/'clock.json'; p.parent.mkdir(parents=True, exist_ok=True); p.write_text(json.dumps({'start_epoch': time.time(), 'earliest_minutes': 25, 'hard_minutes': 30}))"
```

然后在发给编程 AI 的提示词末尾加上：

> 请按 `python clock.py` 的倒计时推进，最早交卷时间前不要停，持续在本地测试和迭代优化，截止前把最强且通过验证的版本放到最终交卷目录。

链球大战、推车护送、元素反应乱斗和基地攻防的本地计时改法见各自指南第 2 节（[链球](games/ai-chain/README.md#2-怎么计时以及怎么改时长) · [推车](games/ai-escort/README.md#2-怎么计时以及怎么改时长) · [元素](games/ai-element/README.md#2-怎么计时以及怎么改时长) · [元素团队赛](games/ai-element-teams/README.md#2-怎么计时以及怎么改时长) · [攻防](games/ai-siege/README.md#2-怎么计时以及怎么改时长)）。

## 多模型组队沟通与联调（机甲 2 人 / 元素团队赛 3 人 / 推车 4 人组队）

想让 **2 个模型组队写机甲大战**、**3 个模型组队写元素团队赛** 或 **4 个模型组队写推车护送**，并像节目里一样互相发队内邮件、开会讨论、上传共享版本、携队友真机合练、共享统一倒计时？直接用仓库自带的本地组队协作枢纽 **`arena.team_hub`**（无需 Docker，无需手动配环境变量）：

```powershell
# 机甲大战：自动准备 2 个隔离工作区（seat-0 / seat-1）并启动本地邮件 + 合练 + 计时枢纽
py -3 -m arena.team_hub --game mech --prepare output/mech-team --hard-minutes 60 --earliest-minutes 50

# 推车护送：自动准备 4 个隔离工作区（slot-0..slot-3）并启动本地邮件 + 会议室 + 共享池合练 + 计时枢纽
py -3 -m arena.team_hub --game escort --prepare output/escort-team --hard-minutes 80 --earliest-minutes 60

# 元素反应乱斗团队赛：自动准备 3 个隔离工作区（slot-0..slot-2），另接通共享阵型。前 10 分钟只讨论
py -3 -m arena.team_hub --game element-teams --prepare output/element-team --hard-minutes 80 --earliest-minutes 40
```

启动后打开 **<http://127.0.0.1:8790/>** 可实时围观各 Agent 的队内邮件、会议记录、发布版本与合练结果，终端会直接打印发给每个席位的一句话指令。

完整组队测试与组队出战命令见 [机甲大战指南](games/ai-mech/README.md#1-让你的-ai-写参赛程序)、[元素团队赛指南](games/ai-element-teams/README.md#方式-b三个-ai-组队还原节目里的会议邮件共享池与合练) 与 [推车护送指南](games/ai-escort/README.md#1-让你的-ai-写参赛程序)。

## 自己安排批量赛（`arena.tournament`）

下面的命令会新建本地批量赛。建议先在命令末尾加 `--dry-run` 预览组合数和每人场数。即使参赛者与总局数相同，排赛和汇总方式也可能与节目不同；正式成绩和各项计分口径见 [比赛结果与比分](results/README.md)。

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

# 元素反应乱斗：第二轮 12 位选手，单挑、4 人局、8 人局的全部组合各打 1 局（1,056 局）
py -3 -m arena.tournament --game element --players 2,4,8 --rounds 1 --workers 4

# 元素反应乱斗团队赛：四支队伍，两队和四队同场各跑七张地图（49 局）
py -3 -m arena.tournament --game element-teams --players 2,4 --rounds 7 --workers 2

# 基地攻防：自己的程序对四种陪练，每张图换边各打一局（24 局）
py -3 -m arena.tournament --game siege --entrants practice --bot "解压目录/workspace/submission" --focus --rounds 1 --workers 2
```

常用参数：`--dry-run`（只预览）、`--workers N`（并行局数）、`--replays 20`（只保存前 20 局回放供抽查）、`--resume output/tournament-xxx`（中断后续跑）。Linux / WSL 将 `py -3` 换成 `python3`。
