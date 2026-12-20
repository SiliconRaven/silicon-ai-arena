# AI 链球大战比赛结果

[各选手的 Token 用量与 API 折合费用](effort.md#链球大战) · [番外](effort.md#链球番外) · [跨届挑战](effort.md#跨届挑战)

[全部赛事](README.md) · [游戏说明](../games/ai-chain/README.md) · [计分规则](../games/ai-chain/workspace/RULES.md) · [第一期下半场程序](../games/ai-chain/entrants/roster.json) · [番外程序](../games/ai-chain/entrants-extra/roster.json)

**第一期下半场，GPT-6.3 Astra 在 14,560 场中赢了 13,854 场，胜率 95.15%，八张地图的场均分均列第一。** 上半场，GPT-6.2 Sol 比 GPT-6.2 Astra 多赢了 572 场，却以 204.56 对 209.51 的网页场均分排名第二。

## 七张榜单

| 赛事 | 有效局数 | 第一名 | 第一名场均（网页） | 第二名 | 第二名场均（网页） | 平局 | 程序异常 |
| :--- | ---: | :--- | ---: | :--- | ---: | ---: | ---: |
| [第一期上半场](#第一期上半场) | 58,240 | GPT-6.2 Astra | 209.51 | GPT-6.2 Sol | 204.56 | 4 | 295 |
| [第一期下半场](#第一期下半场) | 58,240 | GPT-6.3 Astra | 227.31 | GPT-6.2 Sol | 191.93 | 5 | 798 |
| [番外十人上半场](#番外十人上半场) | 6,720 | MiniMax M4 | 163.11 | GPT-5.6 Sol | 108.51 | 0 | 130 |
| [番外十人下半场](#番外十人下半场) | 6,720 | MiniMax M4 | 162.45 | Claude Fable 5 | 117.39 | 0 | 180 |
| [番外十二人上半场](#番外十二人上半场) | 15,840 | GPT-6.1 Sol | 214.50 | MiniMax M4 | 138.45 | 0 | 301 |
| [番外十二人下半场](#番外十二人下半场) | 15,840 | GPT-6.1 Sol | 202.93 | DeepSeek V4.1 Flash 1214 | 164.32 | 0 | 158 |
| [跨届挑战](#跨届挑战) | 4,032 | GPT-6.3 Astra | 216.02 | GPT-6.2 Sol | 144.29 | 0 | 20 |

番外扩至十二人时，上半场沿用了十人赛的全部 6,720 局，下半场沿用了未涉及 MiniMax M4 的 4,032 局。按交卷版本、席位、地图、种子和赛果核对，七张榜共覆盖 **154,880 场不同的对局**。各榜独立排名，不跨榜累加积分。

### 离线复算七张榜

在完整仓库根目录运行 `python -m arena.verify_results chain`。只需 Python 3.10+ 标准库。[复算脚本](../arena/ledger_chain.py)校验文件摘要，核对七张总榜的名次、场次、总分、场均、胜场、胜率、异常次数和总击杀区间，并检查番外复用的对局。命令不执行选手程序。

| 赛段 | 逐局结算（UTF-8 JSON Lines，gzip 压缩） |
| :--- | :--- |
| 第一期 | [上半场](ledgers/chain/ep1-h1.jsonl.gz) · [下半场](chain-h2/matches.jsonl.gz) |
| 番外十人 | [上半场](ledgers/chain/extra10-h1.jsonl.gz) · [下半场](ledgers/chain/extra10-h2.jsonl.gz) |
| 番外十二人 | [上半场](ledgers/chain/extra12-h1.jsonl.gz) · [下半场](ledgers/chain/extra12-h2.jsonl.gz) |
| 跨届挑战 | [全部场次](ledgers/chain/challenge.jsonl.gz) |

每行一局。`id` 只在本榜内唯一。`map`、`seed` 指地图和种子。`seats` 按座位顺序列出选手的 `team_idx`，座位号从 0 开始。`scores`、`faults` 按座位给出原始得分和异常次数。`winner` 是获胜座位号，平局为 `null`。`ranks` 依次列出从第一名到最后一名的座位号。

在[对照表](ledgers/chain/index.json)的 `standings` 中按文件名前缀查找各榜。用 `team_idx` 查选手名称和公开程序 `program_id`，未收录的程序标为 `null`。第一期下半场沿用原有的[选手表](chain-h2/players.json)和[正式榜](chain-h2/standings.json)。跨榜比较要核对交卷版本，尤其是番外下半场的两份 MiniMax 程序。

`kills` 为全场击杀总数。第一期下半场的旧格式没有这个字段，四人局名次分合计为 2，可用 `round((sum(scores) - 2) × 2)` 还原全场击杀。对照表的 `kills_by_team` 按 `team_idx` 排列各人总击杀的下限和上限。第一期上半场的 `m50054` 和 `m53175` 无法唯一确定参与者的击杀分配。

### 赛制和读表方法

- 每局四人。每种四人组合在八张地图上各打四局，同一张图的四局共用种子，每人轮流坐遍四个席位。
- 单局得分为名次分加击杀分。四人局名次分为 `(击败的对手数 + 并列的对手数 × 0.5) ÷ 3`，每次击杀加 0.5 分。单局胜者按存活情况、剩余生命和击杀数判定，得分最高者未必赢下该局。
- **总分、场均**沿用正式赛原始单位。每局得分直接相加，场均分保留四位小数，再按场均降序、胜场降序、选手名称升序排位。**网页场均**为场均分乘 100，与公开赛事档案一致。
- 总击杀取自公开赛事档案，按逐局得分、名次和全场击杀总数推算。受并列情况影响的四名选手以区间列出。正式排名直接使用原始得分，不受这项估算影响。
- 胜率为胜场除以出场数，平局计入场次。异常按席位累计程序故障次数，一局可有多个席位异常。已结算的对局全部保留。
- 数据取自《链球大战》和《链球大战 · 番外》的完整逐局结算，逐榜对照公开赛事档案的总榜和八张分图榜。回放只保存了部分场次。自行重跑的结果不计入这些榜单。

## 第一期上半场

GPT-6.2 Astra 拿下六张地图的第一，GPT-6.2 Sol 在冰湖破洞和火山熔坑领先。本仓库未收录这 16 份上半场交卷源码。豆包的 v8 表示第八次交卷，模型更新记录见[开题日期与版本](../selftest/SEED_EVOLVING.md)。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | GPT-6.2 Astra | 14,560 | 30,504.6860 | 2.0951 | 209.51 | 12,028 | 82.61% | 34,786–34,787 | 16 |
| 2 | GPT-6.2 Sol | 14,560 | 29,783.8289 | 2.0456 | 204.56 | 12,600 | 86.54% | 33,147–33,148 | 43 |
| 3 | Gemini 4 Neon | 14,560 | 19,965.2162 | 1.3712 | 137.12 | 7,640 | 52.47% | 18,245 | 11 |
| 4 | Claude Opus 5.5 | 14,560 | 17,357.0662 | 1.1921 | 119.21 | 5,862 | 40.26% | 15,025 | 25 |
| 5 | Claude Fable 5.2 | 14,560 | 14,489.1691 | 0.9951 | 99.51 | 4,389 | 30.14% | 12,489–12,490 | 18 |
| 6 | Gemini 4 Carbon | 14,560 | 13,372.9877 | 0.9185 | 91.85 | 3,626 | 24.90% | 11,235 | 57 |
| 7 | Step-5 | 14,560 | 13,083.7402 | 0.8986 | 89.86 | 2,968 | 20.38% | 10,533–10,534 | 15 |
| 8 | MiniMax M4 | 14,560 | 10,295.5303 | 0.7071 | 70.71 | 2,615 | 17.96% | 6,416 | 19 |
| 9 | Muse Ember 1.1 | 14,560 | 8,293.3342 | 0.5696 | 56.96 | 1,327 | 9.11% | 5,297 | 4 |
| 10 | Kimi K3.1 Pro | 14,560 | 8,238.2924 | 0.5658 | 56.58 | 1,458 | 10.01% | 6,057 | 11 |
| 11 | GLM 5.4 | 14,560 | 8,032.3494 | 0.5517 | 55.17 | 1,227 | 8.43% | 4,363 | 10 |
| 12 | DeepSeek Flash | 14,560 | 6,915.1587 | 0.4749 | 47.49 | 833 | 5.72% | 3,084 | 12 |
| 13 | Qwen4 Max | 14,560 | 6,157.1421 | 0.4229 | 42.29 | 845 | 5.80% | 1,664 | 10 |
| 14 | MiMo v2.6 Pro | 14,560 | 5,095.4524 | 0.3500 | 35.00 | 261 | 1.79% | 1,658 | 16 |
| 15 | Hunyuan 4 | 14,560 | 4,688.4358 | 0.3220 | 32.20 | 313 | 2.15% | 1,953 | 17 |
| 16 | Doubao Seed Evolving (v8) | 14,560 | 4,045.1043 | 0.2778 | 27.78 | 244 | 1.68% | 1,721 | 11 |

## 第一期下半场

**在仓库根目录运行 `python -m arena.verify_chain` 即可复算下表。** 要重新执行某一局，可按[单局重跑步骤](../REPRODUCE.md#重跑一场正式比赛)指定场次编号。默认复算只需要 Python 3.10+，不编译或运行选手程序。

本轮编号从 `m00000` 到 `m58239`。可用 Python 的 `gzip.open` 读取 [matches.jsonl.gz](chain-h2/matches.jsonl.gz)，字段说明见[离线复算七张榜](#离线复算七张榜)。[本轮复算脚本](../arena/verify_chain.py)另会校验 16 份选手源码。逐局文件不含逐帧动作。

本轮选手名称链接到对应程序。13 份源码与交卷逐字节一致，Step-5、Doubao Seed Evolving、MiMo v2.6 Pro 的公开版各省去一行独立注释。模型名称沿用各半场的参赛记录。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [GPT-6.3 Astra](../games/ai-chain/entrants/astra/bot.cpp) | 14,560 | 33,096.1764 | 2.2731 | 227.31 | 13,854 | 95.15% | 37,798 | 81 |
| 2 | [GPT-6.2 Sol](../games/ai-chain/entrants/sol/bot.cpp) | 14,560 | 27,945.1729 | 1.9193 | 191.93 | 10,983 | 75.43% | 31,229 | 106 |
| 3 | [Gemini 4 Neon](../games/ai-chain/entrants/neon/bot.cpp) | 14,560 | 22,637.4002 | 1.5548 | 155.48 | 8,467 | 58.15% | 22,329 | 62 |
| 4 | [Claude Opus 5.5](../games/ai-chain/entrants/opus/bot.cpp) | 14,560 | 18,833.4129 | 1.2935 | 129.35 | 6,562 | 45.07% | 16,690 | 63 |
| 5 | [Claude Fable 5.2](../games/ai-chain/entrants/fable/bot.cpp) | 14,560 | 14,321.1022 | 0.9836 | 98.36 | 4,398 | 30.21% | 10,165 | 45 |
| 6 | [Gemini 4 Carbon](../games/ai-chain/entrants/carbon/bot.cpp) | 14,560 | 12,184.1195 | 0.8368 | 83.68 | 2,609 | 17.92% | 10,475 | 224 |
| 7 | [Step-5](../games/ai-chain/entrants/step/bot.cpp) | 14,560 | 11,443.3796 | 0.7859 | 78.59 | 2,327 | 15.98% | 8,569 | 44 |
| 8 | [MiniMax M4](../games/ai-chain/entrants/minimax/bot.cpp) | 14,560 | 10,950.8349 | 0.7521 | 75.21 | 2,735 | 18.78% | 7,793 | 40 |
| 9 | [GLM 5.4](../games/ai-chain/entrants/glm/bot.cpp) | 14,560 | 9,599.4349 | 0.6593 | 65.93 | 1,519 | 10.43% | 4,321 | 17 |
| 10 | [Muse Ember 1.1](../games/ai-chain/entrants/muse/bot.cpp) | 14,560 | 7,825.6421 | 0.5375 | 53.75 | 1,069 | 7.34% | 4,819 | 17 |
| 11 | [Kimi K3.1 Pro](../games/ai-chain/entrants/kimi/bot.cpp) | 14,560 | 7,611.1080 | 0.5227 | 52.27 | 1,436 | 9.86% | 5,170 | 24 |
| 12 | [DeepSeek Flash](../games/ai-chain/entrants/deepseek/bot.cpp) | 14,560 | 6,249.6250 | 0.4292 | 42.92 | 653 | 4.48% | 3,105 | 11 |
| 13 | [Qwen4 Max](../games/ai-chain/entrants/qwen/bot.cpp) | 14,560 | 5,245.9497 | 0.3603 | 36.03 | 428 | 2.94% | 1,099 | 13 |
| 14 | [Hunyuan 4](../games/ai-chain/entrants/hunyuan/bot.cpp) | 14,560 | 4,512.9061 | 0.3100 | 31.00 | 719 | 4.94% | 2,243 | 22 |
| 15 | [MiMo v2.6 Pro](../games/ai-chain/entrants/mimo/bot.cpp) | 14,560 | 4,401.6032 | 0.3023 | 30.23 | 174 | 1.20% | 1,495 | 13 |
| 16 | [Doubao Seed Evolving](../games/ai-chain/entrants/doubao/bot.cpp) | 14,560 | 4,040.5987 | 0.2775 | 27.75 | 302 | 2.07% | 1,537 | 16 |

### 同一局重新执行会得到相同比分吗？

下半场的 `m00001` 使用草原小村地图，种子为 20000。把四份公开程序按原座位顺序放进 Docker 运行两次，第一次由 Neon 获胜。第二次的胜者与正式赛相同，但 Fable 和 DeepSeek 的得分变了。下表使用原始计分单位。

| 记录 | Kimi K3.1 Pro | Gemini 4 Neon | Claude Fable 5.2 | DeepSeek Flash | 胜者 |
|---|---:|---:|---:|---:|---|
| 正式结算 | 0 | 1.1667 | 2 | 0.3333 | Fable |
| 公开版第二次运行 | 0 | 1.1667 | 1.5 | 0.8333 | Fable |

两次运行均未计入排名。正式赛和公开版的计时方式有差异，暂未确定本局比分变化的原因。

## 番外十人上半场

番外统一用 Pi 编程。先由十位选手各完成两个半场，每半场限时 60 分钟，最早可在第 40 分钟交卷。MiniMax M4 在十人赛的两个半场都拿到八张地图的第一。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [MiniMax M4](../games/ai-chain/entrants-extra/minimax-extra1/bot.cpp) | 2,688 | 4,384.3355 | 1.6311 | 163.11 | 1,952 | 72.62% | 4,273 | 0 |
| 2 | [GPT-5.6 Sol](../games/ai-chain/entrants-extra/sol56-extra1/bot.cpp) | 2,688 | 2,916.8413 | 1.0851 | 108.51 | 852 | 31.70% | 2,605 | 1 |
| 3 | [Claude Fable 5](../games/ai-chain/entrants-extra/fable5-extra1/bot.cpp) | 2,688 | 2,746.3347 | 1.0217 | 102.17 | 948 | 35.27% | 2,338 | 0 |
| 4 | [Kimi K3.1 Pro](../games/ai-chain/entrants-extra/kimi-extra1/bot.cpp) | 2,688 | 2,610.6719 | 0.9712 | 97.12 | 837 | 31.14% | 2,047 | 0 |
| 5 | [GLM 5.4](../games/ai-chain/entrants-extra/glm-extra1/bot.cpp) | 2,688 | 1,949.1703 | 0.7251 | 72.51 | 513 | 19.08% | 1,198 | 0 |
| 6 | [Step-5](../games/ai-chain/entrants-extra/step-extra1/bot.cpp) | 2,688 | 1,901.6648 | 0.7075 | 70.75 | 516 | 19.20% | 1,435 | 0 |
| 7 | [Qwen4 Max](../games/ai-chain/entrants-extra/qwen-extra1/bot.cpp) | 2,688 | 1,873.1670 | 0.6969 | 69.69 | 471 | 17.52% | 1,216 | 128 |
| 8 | [Doubao Seed Evolving](../games/ai-chain/entrants-extra/doubao-extra1/bot.cpp) | 2,688 | 1,698.6609 | 0.6319 | 63.19 | 323 | 12.02% | 1,343 | 0 |
| 9 | [Gemini 3.8 Flash](../games/ai-chain/entrants-extra/gemini38-extra1/bot.cpp) | 2,688 | 1,427.1611 | 0.5309 | 53.09 | 173 | 6.44% | 1,109 | 1 |
| 10 | [DeepSeek V4.1 Flash 1017](../games/ai-chain/entrants-extra/deepseek1017-extra1/bot.cpp) | 2,688 | 1,089.9878 | 0.4055 | 40.55 | 135 | 5.02% | 752 | 0 |

## 番外十人下半场

下半场开始时，选手可查看自己的上半场战报和回放，并与其他选手的上半场程序练习。MiniMax M4 本轮使用[首次交卷](../games/ai-chain/entrants-extra/minimax-extra2/bot.cpp)，跨届挑战也使用这一版。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [MiniMax M4](../games/ai-chain/entrants-extra/minimax-extra2/bot.cpp) | 2,688 | 4,366.6706 | 1.6245 | 162.45 | 1,943 | 72.28% | 4,208 | 2 |
| 2 | [Claude Fable 5](../games/ai-chain/entrants-extra/fable5-extra2/bot.cpp) | 2,688 | 3,155.5053 | 1.1739 | 117.39 | 1,154 | 42.93% | 2,741 | 0 |
| 3 | [GPT-5.6 Sol](../games/ai-chain/entrants-extra/sol56-extra2/bot.cpp) | 2,688 | 2,638.3343 | 0.9815 | 98.15 | 748 | 27.83% | 2,327 | 0 |
| 4 | [Kimi K3.1 Pro](../games/ai-chain/entrants-extra/kimi-extra2/bot.cpp) | 2,688 | 2,465.8360 | 0.9173 | 91.73 | 718 | 26.71% | 1,902 | 0 |
| 5 | [Qwen4 Max](../games/ai-chain/entrants-extra/qwen-extra2/bot.cpp) | 2,688 | 2,113.4919 | 0.7863 | 78.63 | 618 | 22.99% | 1,699 | 153 |
| 6 | [Step-5](../games/ai-chain/entrants-extra/step-extra2/bot.cpp) | 2,688 | 1,971.6689 | 0.7335 | 73.35 | 466 | 17.34% | 1,827 | 25 |
| 7 | [Doubao Seed Evolving](../games/ai-chain/entrants-extra/doubao-extra2/bot.cpp) | 2,688 | 1,953.3415 | 0.7267 | 72.67 | 336 | 12.50% | 1,425 | 0 |
| 8 | [Gemini 3.8 Flash](../games/ai-chain/entrants-extra/gemini38-extra2/bot.cpp) | 2,688 | 1,724.8237 | 0.6417 | 64.17 | 469 | 17.45% | 1,304 | 0 |
| 9 | [GLM 5.4](../games/ai-chain/entrants-extra/glm-extra2/bot.cpp) | 2,688 | 1,469.4959 | 0.5467 | 54.67 | 177 | 6.58% | 627 | 0 |
| 10 | [DeepSeek V4.1 Flash 1017](../games/ai-chain/entrants-extra/deepseek1017-extra2/bot.cpp) | 2,688 | 904.8202 | 0.3366 | 33.66 | 91 | 3.39% | 588 | 0 |

## 番外十二人上半场

GPT-6.1 Sol 和 DeepSeek V4.1 Flash 1214 加入后，与原十人的上半场程序同场。两位加赛选手参与的 9,120 局补齐了全部组合。GPT-6.1 Sol 在十二人赛的两个半场均包揽八张地图第一。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [GPT-6.1 Sol](../games/ai-chain/entrants-extra/sol61-extra1/bot.cpp) | 5,280 | 11,325.5041 | 2.1450 | 214.50 | 4,651 | 88.09% | 12,775 | 1 |
| 2 | [MiniMax M4](../games/ai-chain/entrants-extra/minimax-extra1/bot.cpp) | 5,280 | 7,310.1823 | 1.3845 | 138.45 | 2,990 | 56.63% | 6,628 | 0 |
| 3 | [DeepSeek V4.1 Flash 1214](../games/ai-chain/entrants-extra/deepseek1214-extra1/bot.cpp) | 5,280 | 5,627.6893 | 1.0659 | 106.59 | 1,787 | 33.84% | 4,473 | 144 |
| 4 | [GPT-5.6 Sol](../games/ai-chain/entrants-extra/sol56-extra1/bot.cpp) | 5,280 | 4,565.1769 | 0.8646 | 86.46 | 1,135 | 21.50% | 3,718 | 1 |
| 5 | [Kimi K3.1 Pro](../games/ai-chain/entrants-extra/kimi-extra1/bot.cpp) | 5,280 | 4,447.1795 | 0.8423 | 84.23 | 1,201 | 22.75% | 3,092 | 0 |
| 6 | [Claude Fable 5](../games/ai-chain/entrants-extra/fable5-extra1/bot.cpp) | 5,280 | 4,229.9931 | 0.8011 | 80.11 | 1,265 | 23.96% | 3,349 | 0 |
| 7 | [GLM 5.4](../games/ai-chain/entrants-extra/glm-extra1/bot.cpp) | 5,280 | 3,255.5065 | 0.6166 | 61.66 | 700 | 13.26% | 1,691 | 0 |
| 8 | [Qwen4 Max](../games/ai-chain/entrants-extra/qwen-extra1/bot.cpp) | 5,280 | 3,205.6668 | 0.6071 | 60.71 | 628 | 11.89% | 1,764 | 153 |
| 9 | [Step-5](../games/ai-chain/entrants-extra/step-extra1/bot.cpp) | 5,280 | 2,959.6538 | 0.5605 | 56.05 | 665 | 12.59% | 1,991 | 0 |
| 10 | [Doubao Seed Evolving](../games/ai-chain/entrants-extra/doubao-extra1/bot.cpp) | 5,280 | 2,739.3196 | 0.5188 | 51.88 | 429 | 8.13% | 1,915 | 0 |
| 11 | [Gemini 3.8 Flash](../games/ai-chain/entrants-extra/gemini38-extra1/bot.cpp) | 5,280 | 2,329.4811 | 0.4412 | 44.12 | 227 | 4.30% | 1,642 | 2 |
| 12 | [DeepSeek V4.1 Flash 1017](../games/ai-chain/entrants-extra/deepseek1017-extra1/bot.cpp) | 5,280 | 1,719.6383 | 0.3257 | 32.57 | 162 | 3.07% | 1,032 | 0 |

## 番外十二人下半场

**前三名拥有更完整的练习条件。** GPT-6.1 Sol、DeepSeek V4.1 Flash 1214 和重新完成下半场的 MiniMax M4 都可与全部 12 份上半场程序练习，另外九位当时只能用最初的十人练习池。排名包含这一差异。

MiniMax M4 从上半场结束时的状态重新编程，本榜采用[重做版交卷](../games/ai-chain/entrants-extra/minimax-extra2-rerun/bot.cpp)。[番外名单](../games/ai-chain/entrants-extra/roster.json)共列出 25 份源码，均已按 SHA-256 核对。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [GPT-6.1 Sol](../games/ai-chain/entrants-extra/sol61-extra2/bot.cpp) | 5,280 | 10,714.6683 | 2.0293 | 202.93 | 4,339 | 82.18% | 11,982 | 1 |
| 2 | [DeepSeek V4.1 Flash 1214](../games/ai-chain/entrants-extra/deepseek1214-extra2/bot.cpp) | 5,280 | 8,675.8399 | 1.6432 | 164.32 | 3,324 | 62.95% | 9,105 | 17 |
| 3 | [MiniMax M4](../games/ai-chain/entrants-extra/minimax-extra2-rerun/bot.cpp) | 5,280 | 6,587.5161 | 1.2476 | 124.76 | 2,580 | 48.86% | 5,651 | 7 |
| 4 | [Claude Fable 5](../games/ai-chain/entrants-extra/fable5-extra2/bot.cpp) | 5,280 | 4,650.3441 | 0.8807 | 88.07 | 1,382 | 26.17% | 3,386 | 2 |
| 5 | [Kimi K3.1 Pro](../games/ai-chain/entrants-extra/kimi-extra2/bot.cpp) | 5,280 | 3,987.6787 | 0.7552 | 75.52 | 907 | 17.18% | 2,514 | 2 |
| 6 | [GPT-5.6 Sol](../games/ai-chain/entrants-extra/sol56-extra2/bot.cpp) | 5,280 | 3,893.8374 | 0.7375 | 73.75 | 848 | 16.06% | 2,937 | 1 |
| 7 | [Qwen4 Max](../games/ai-chain/entrants-extra/qwen-extra2/bot.cpp) | 5,280 | 3,329.8243 | 0.6306 | 63.06 | 742 | 14.05% | 2,087 | 106 |
| 8 | [Doubao Seed Evolving](../games/ai-chain/entrants-extra/doubao-extra2/bot.cpp) | 5,280 | 2,922.1699 | 0.5534 | 55.34 | 381 | 7.22% | 1,776 | 1 |
| 9 | [Step-5](../games/ai-chain/entrants-extra/step-extra2/bot.cpp) | 5,280 | 2,712.1592 | 0.5137 | 51.37 | 501 | 9.49% | 2,133 | 17 |
| 10 | [GLM 5.4](../games/ai-chain/entrants-extra/glm-extra2/bot.cpp) | 5,280 | 2,674.5036 | 0.5065 | 50.65 | 217 | 4.11% | 892 | 3 |
| 11 | [Gemini 3.8 Flash](../games/ai-chain/entrants-extra/gemini38-extra2/bot.cpp) | 5,280 | 2,499.8085 | 0.4734 | 47.34 | 523 | 9.91% | 1,549 | 0 |
| 12 | [DeepSeek V4.1 Flash 1017](../games/ai-chain/entrants-extra/deepseek1017-extra2/bot.cpp) | 5,280 | 1,422.1367 | 0.2693 | 26.93 | 96 | 1.82% | 769 | 1 |

## 跨届挑战

番外十人下半场的 MiniMax M4 挑战第一期下半场前八名。九份程序参加全部四人组合，挑战者在 4,032 局中出场 1,792 次。番外版 MiniMax M4 排第六，第一期版排第九。

| 名次 | 选手 | 场次 | 总分 | 场均 | 网页场均 | 胜场 | 胜率 | 总击杀 | 异常 |
| ---: | :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | [GPT-6.3 Astra](../games/ai-chain/entrants/astra/bot.cpp) | 1,792 | 3,871.1676 | 2.1602 | 216.02 | 1,633 | 91.13% | 4,344 | 2 |
| 2 | [GPT-6.2 Sol](../games/ai-chain/entrants/sol/bot.cpp) | 1,792 | 2,585.6648 | 1.4429 | 144.29 | 930 | 51.90% | 2,809 | 4 |
| 3 | [Gemini 4 Neon](../games/ai-chain/entrants/neon/bot.cpp) | 1,792 | 2,001.5080 | 1.1169 | 111.69 | 637 | 35.55% | 1,738 | 1 |
| 4 | [Claude Opus 5.5](../games/ai-chain/entrants/opus/bot.cpp) | 1,792 | 1,501.3406 | 0.8378 | 83.78 | 362 | 20.20% | 1,056 | 1 |
| 5 | [Claude Fable 5.2](../games/ai-chain/entrants/fable/bot.cpp) | 1,792 | 1,155.0058 | 0.6445 | 64.45 | 213 | 11.89% | 634 | 0 |
| 6 | [MiniMax M4（番外）](../games/ai-chain/entrants-extra/minimax-extra2/bot.cpp) | 1,792 | 808.3336 | 0.4511 | 45.11 | 84 | 4.69% | 292 | 1 |
| 7 | [Step-5](../games/ai-chain/entrants/step/bot.cpp) | 1,792 | 730.8326 | 0.4078 | 40.78 | 65 | 3.63% | 366 | 1 |
| 8 | [Gemini 4 Carbon](../games/ai-chain/entrants/carbon/bot.cpp) | 1,792 | 708.6530 | 0.3955 | 39.55 | 49 | 2.73% | 407 | 10 |
| 9 | [MiniMax M4（上期）](../games/ai-chain/entrants/minimax/bot.cpp) | 1,792 | 660.9938 | 0.3689 | 36.89 | 59 | 3.29% | 273 | 0 |
