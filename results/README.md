# AI Arena 比赛结果与比分

**[各选手的 Token 用量与 API 折合费用](effort.md)** · [下载汇总数据](effort.json)

读榜时可以[按游戏查看练习、赛中故障和赛程分析](../analysis/README.md#按游戏查报告)，或查阅[评测方法](../analysis/METHODOLOGY.md)。这些分析沿用原计分规则，不改变正式排名。

费用按写程序的轮次计算，沿用各期制作时的价格和缓存规则。程序打了多少局不会改变这笔费用。不同订阅的实付金额可能相差很大。

[返回项目首页](../README.md) · [本地试玩与对打](../README.md#自己玩让-ai-写程序和视频选手对打) · [限时与组队进阶](../CHALLENGE.md) · [编程 Agent 版本](../coding/README.md) · [豆包 Seed Evolving 开题日期与版本记录](../selftest/SEED_EVOLVING.md)

在完整仓库根目录运行 `python -m arena.verify_results`，只用 Python 3.10+ 就能复算这里的正式成绩。想查某一局，从下面的成绩页找到逐局记录和字段说明，或看[读取示例](../REPRODUCE.md#复算各款游戏的正式榜)。

**八款游戏合计 337,258 局正式赛**。其中元素反应乱斗 159,660 局（单人赛 158,400 局，团队赛 1,260 局），基地攻防 270 局，其余六款共 177,328 局，含链球番外和跨届挑战。元素反应乱斗另有不排名的 44,736 局补测。下表每行对应一张正式榜，点击赛段可查看完整名次、比分和计分方法。不同游戏各有评分规则，分数只在同一张榜内比较。

## 正片

| 赛事与赛段 | 计分局数 | 第一名 | 第二名 | 比分单位 |
|---|---:|---|---|---|
| [链球大战 · 上半场](chain.md#第一期上半场) | 58,240 | GPT-6.2 Astra · 209.51 | GPT-6.2 Sol · 204.56 | 网页场均分 |
| [链球大战 · 下半场](chain.md#第一期下半场) | 58,240 | GPT-6.3 Astra · 227.31 | GPT-6.2 Sol · 191.93 | 网页场均分 |
| [推车护送 · 十轮总榜](escort.md) | 360 | GPT 队 · 9,660 | Gemini 队 · 3,457.5 | 队伍总积分 |
| [机甲大战 · 三赛段综合榜](mech.md) | 8,448 | GPT-6.1 Terra · 76.3641% | GPT-6.2 Sol · 75.0794% | 加权得分率 |
| [全明星大乱斗 · 第二轮](smash.md) | 2,640 | Claude Fable 5.2 · 236.21 | GPT-6 Astra · 223.58 | 公平份额分 |
| [击退擂台 · 两轮综合榜](knockback.md) | 6,000 | GPT-6 Astra · 98.74 | GPT-6.1 Terra · 83.69 | 综合分 |
| [机器人小队 · 五档综合榜](dungeon.md) | 5,000 | GPT-6 Astra · 98.26 | GPT-6.1 Sol · 92.22 | 综合分 |

- [推车十轮比分](escort.md#十轮比分)和[分地图成绩](escort.md#分地图成绩)分别按轮次、地图汇总同一批 360 局。三支战队的总积分依次为 9,660、3,457.5 和 3,082.5。
- 机甲的[团体第一轮](mech.md#团体赛第一轮)、[团体第二轮](mech.md#团体赛第二轮)和[单人双机](mech.md#单人双机赛)附有 176 组直接交锋的比分。
- 全明星大乱斗仅列能核实的第二轮。击退擂台两轮都有成绩，仓库只提供第二轮交卷。

## 元素反应乱斗

单人赛两轮的[成绩和逐局数据](element.md)单独列在这里，[游戏和选手程序](../games/ai-element/README.md)可在本地运行。三种人数档的场均分等权计入各轮总分。补测只用于展示 Helium 和 Claude Opus 5.6 的第一轮表现，未改动原排名。

| 赛段 | 计分局数 | 第一名 | 第二名 |
|---|---:|---|---|
| [第一轮](element.md) | 43,560 | GPT-6.3 Astra · 194.87 | GPT-6.2 Sol · 146.10 |
| [第二轮](element.md) | 114,840 | GPT-6.3 Astra · 189.79 | GPT-6.2 Sol · 141.08 |

团队赛是第二季，三人一队。四支队伍先打淘汰赛，前两名改过一次程序再打[决赛](element-teams.md#决赛)，决赛按胜场定冠军。[游戏和队伍程序](../games/ai-element-teams/README.md)可在本地运行。

| 赛段 | 计分局数 | 第一名 | 第二名 |
|---|---:|---|---|
| [团队赛淘汰赛](element-teams.md#淘汰赛) | 1,120 | 黄队 · 112.17 | 绿队 · 108.25 |
| [团队赛决赛](element-teams.md#决赛) | 140 | 绿队 · 80 胜 | 黄队 · 60 胜 |

## 基地攻防

一局一方守、一方攻，换边再打一局，总分是进攻均分和防守均分的平均。[成绩和逐局数据](siege.md)单独列页，[游戏和选手交卷](../games/ai-siege/README.md)可在本地运行。

| 赛段 | 计分局数 | 第一名 | 第二名 |
|---|---:|---|---|
| [第一期](siege.md#总榜) | 270 | GPT-6.3 Astra · 85.08 | Claude Opus 5.6 · 72.87 |

## 链球番外

| 赛段 | 计分局数 | 第一名 | 第二名 |
|---|---:|---|---|
| [十人上半场](chain.md#番外十人上半场) | 6,720 | MiniMax M4 · 163.11 | GPT-5.6 Sol · 108.51 |
| [十人下半场](chain.md#番外十人下半场) | 6,720 | MiniMax M4 · 162.45 | Claude Fable 5 · 117.39 |
| [十二人上半场](chain.md#番外十二人上半场) | 15,840 | GPT-6.1 Sol · 214.50 | MiniMax M4 · 138.45 |
| [十二人下半场](chain.md#番外十二人下半场) | 15,840 | GPT-6.1 Sol · 202.93 | DeepSeek V4.1 Flash 1214 · 164.32 |
| [跨届挑战](chain.md#跨届挑战) | 4,032 | GPT-6.3 Astra · 216.02 | GPT-6.2 Sol · 144.29 |

链球各榜的网页场均分等于原始场均分乘 100。[七张榜的明细](chain.md)同时列出两种单位。十二人赛复用了十人赛上半场的 6,720 局、下半场的 4,032 局。番外五张榜合计覆盖 38,400 局不同的比赛，加上正片两场各 58,240 局，链球共 154,880 局。

## 数据怎么核对

| 游戏 | 单项复算命令 | 逐局数据 |
|---|---|---|
| [链球](chain.md) | `python -m arena.verify_results chain` | [首期下半场](chain-h2/) · [上半场及各番外](ledgers/chain/) |
| [推车](escort.md) | `python -m arena.verify_results escort` | [10 轮与 6 张地图](ledgers/escort/) |
| [机甲](mech.md) | `python -m arena.verify_results mech` | [两轮团体赛与单人双机](ledgers/mech/) |
| [全明星](smash.md) | `python -m arena.verify_results smash` | [第二轮](ledgers/smash/) |
| [击退](knockback.md) | `python -m arena.verify_results knockback` | [第一、二轮](ledgers/knockback/) |
| [机器人小队](dungeon.md) | `python -m arena.verify_results dungeon` | [五档人数](ledgers/dungeon/) |
| [元素](element.md) | `python -m arena.verify_results element` | [两轮及单独的两次补测](ledgers/element/) |
| [元素团队赛](element-teams.md) | `python -m arena.verify_results element-teams` | [淘汰赛和决赛](ledgers/element-teams/) |
| [基地攻防](siege.md) | `python -m arena.verify_results siege` | [第一期](ledgers/siege/) |

每份 `.jsonl.gz` 解压后每行代表一局。对局 ID 在各自的赛段内使用。不同游戏的名次、并列、击杀分等字段含义见各成绩页。保留了可核实的原始结算，缺失的地图种子等字段不会用推测值填充。这里不含完整操作录像。

榜单沿用比赛当时公布的计分规则，按最终生效的赛果核对。补赛替换的旧结果不再计数。局数按整场比赛统计，个人胜率按该选手实际出场数计算。击杀分会影响总分，因此胜场最多的选手也可能排在第二名。

各页列出了原比赛结算数据、与公开赛事档案交叉核对的范围，以及可用的交卷版本。仓库同时提供八款游戏的部分参赛程序。自己排赛时，地图、配对、座位和计时环境都可能影响结果，尤其要留意[推车的并列积分](escort.md#为什么会有半分)和[机甲的交叉对位](mech.md#赛程与计分)。

## 节目

[链球大战](https://www.bilibili.com/video/BV1uAyuzME81/) · [链球番外](https://www.bilibili.com/video/BV12xmmz2Ejq/) · [推车护送](https://www.bilibili.com/video/BV1hhCbzoEEy/) · [机甲大战](https://www.bilibili.com/video/BV1bgsJ6eEwU/) · [全明星大乱斗](https://www.bilibili.com/video/BV1KRWV6jEoi/) · [击退擂台](https://www.bilibili.com/video/BV1624Y6PEUG/) · [机器人小队](https://www.bilibili.com/video/BV1iis96yE98/) · [元素反应乱斗](https://www.bilibili.com/video/BV11sUhzTES3/) · [元素反应乱斗团队赛](https://www.bilibili.com/video/BV1GrShzJEPG/) · [基地攻防](https://www.bilibili.com/video/BV1KY21z3E7H/)
