# 七款游戏的数据清单与字段说明

[分析首页](README.md) · [评测方法](METHODOLOGY.md) · [数据清单](#数据清单) · [脱敏范围](#脱敏范围) · [公共字段](#公共字段) · [复算示例](#复算示例) · [改版记录](#改版记录) · [按游戏查字段](#按游戏查字段) · [赛中故障](#赛中故障) · [工具与续跑](#工具与续跑) · [排名敏感性](#排名敏感性)

## 数据清单

每款游戏的文件在 `analysis/game/<游戏目录名>/data/`，例如 `analysis/game/chain/data/`。点击数字打开 JSON。**数字是 `records` 里的记录数**，一条可能是一次启动、一个任务、一个赛段或一次剔除。横线表示没有单独发布这类数据。不能把不同列相加，也不能把缺档算作零次失败。

| 游戏 | 编程与练习 | 代码改版 | 赛中故障 | 工具与续跑 | 排名敏感性 | 旧档与引用 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [链球大战](game/chain/data/) | [62](game/chain/data/practice.json) | [213](game/chain/data/revisions.json) | [7](game/chain/data/faults.json) | [62](game/chain/data/tools.json) | [134](game/chain/data/sensitivity.json) | [118](game/chain/data/archive.json) |
| [元素反应乱斗](game/element/data/) | [42](game/element/data/practice.json) | [198](game/element/data/revisions.json) | [6](game/element/data/faults.json) | [42](game/element/data/tools.json) | [34](game/element/data/sensitivity.json) | [132](game/element/data/archive.json) |
| [机甲大战](game/mech/data/) | [33](game/mech/data/practice.json) | [269](game/mech/data/revisions.json) | [67](game/mech/data/faults.json) | [34](game/mech/data/tools.json) | [84](game/mech/data/sensitivity.json) | — |
| [击退擂台](game/knockback/data/) | [21](game/knockback/data/practice.json) | [156](game/knockback/data/revisions.json) | [22](game/knockback/data/faults.json) | [25](game/knockback/data/tools.json) | [967](game/knockback/data/sensitivity.json) | — |
| [推车护送](game/escort/data/) | [33](game/escort/data/practice.json) | — | [375](game/escort/data/faults.json) | [16](game/escort/data/tools.json) | [6](game/escort/data/sensitivity.json) | — |
| [机器人小队](game/dungeon/data/) | [21](game/dungeon/data/practice.json) | — | [26](game/dungeon/data/faults.json) | — | [896](game/dungeon/data/sensitivity.json) | [16](game/dungeon/data/archive.json) |
| [全明星大乱斗](game/smash/data/) | [12](game/smash/data/practice.json) | — | [12](game/smash/data/faults.json) | — | [230](game/smash/data/sensitivity.json) | — |

| 文件名 | 要查的问题 | 复核命令 |
| --- | --- | --- |
| `practice.json` | 编程怎样结束，做了哪些练习，有哪些版本或汇总？ | `python -m analysis.practice` |
| `revisions.json` | 哪些相邻版本有同条件对照，分数变了多少？ | `python -m analysis.overview` 核对首页，`python -m analysis.practice` 核对明细 |
| `faults.json` | 正式赛的异常发生在哪个阶段、哪一席，回放能核对什么？ | `python -m analysis.faults` |
| `tools.json` | 编程客户端记录了哪些工具异常，后面是否出现同类成功？ | `python -m analysis.tool_failures` |
| `sensitivity.json` | 去掉一个地图单元或对手，前两名和其余名次怎么变？ | `python -m analysis.outcomes` |
| `archive.json` | 早期独立练习与参赛档重叠多少，有哪些历史样本？ | `python -m analysis.practice` |

所有命令都从完整仓库或公开包根目录执行，使用 Python 3.10+ 标准库。运行 `python -m analysis.datasets` 可检查文件格式、记录类型和计数并打印上表的记录数，运行 `python -m analysis` 可依次核对数据、正式榜单、用量和报告。两者都只读，不需要 Docker、编程客户端或 API 密钥。

## 脱敏范围

**公开资料仍能关联到参赛模型。** 为了核对同一名选手的练习、改版和成绩，数据保留了比赛中的选手代号、编程任务和启动编号。正式参赛记录可以对照[编程索引](../coding/records/)和[正式赛逐局账本](../results/ledgers/)。`run_id` 表示赛事启动编号，不能用来恢复编程客户端的私人会话。

独立旧档使用本次整理时分配的 `archive-chain-*`、`archive-element-*` 和 `dungeon-archive-*` 编号。它们只在各自游戏的补充档中有效。旧档中的选手代号和模型简称沿用当时的记录，无法据此确认具体后端版本或推断正式参赛身份。

分析数据不收录账号凭据、私人会话标识、本机路径、原始对话、工具命令或完整回放。推车护送的会议、邮件和互评只保留计数。工具异常保留分类和后续结果，个案报告会概述核查到的操作。

七份 `sensitivity.json` 可从账本重建。其他文件保存经筛选的存档数据或汇总，公开脚本可以核对归属、计数和表格。只用公开包无法重新提取程序指纹、检查每次工具调用或重做所有历史配对。

## 公共字段

文件采用 UTF-8 JSON，字段名用小写字母和下划线。下面是[链球改版文件](game/chain/data/revisions.json)中第一条记录的完整示例，文件中其余记录省略。

```json
{
  "schema_version": 1,
  "game": "chain",
  "dataset": "revisions",
  "records": [
    {
      "record_type": "revision",
      "run_id": "cup1-astra-h2",
      "task_id": "cup1-astra-h2",
      "stage": "第一期下半场",
      "player_id": "astra",
      "revision_index": 1,
      "before_practice_id": 2,
      "after_practice_id": 3,
      "before_version_id": 1,
      "after_version_id": 8,
      "source_changed": true,
      "loadout_changed": false,
      "matched_games": 12,
      "score_delta_sum": 8.1667,
      "score_delta_mean": 0.68055833,
      "direction": "up"
    }
  ]
}
```

这次改版把同一启动的 P2 和 P3 放在一起比较。12 对同条件练习里，新版一共多得 8.1667 分，平均每局多得约 0.6806 分。首页把它计为**一次提分**。

| 字段 | 类型和读法 |
| --- | --- |
| `schema_version` | 整数。当前公开格式为 1，和选手程序的版本号无关。 |
| `game`、`dataset` | 字符串，分别等于游戏目录名和去掉 `.json` 的文件名。 |
| `records`、`record_type` | 前者为对象数组，后者为每条记录的类型字符串。一份文件可以混合多种类型，先按类型筛选，再统计。 |
| `task_id`、`run_id`、`run_ids` | 编程任务、单次启动的字符串标识和有序启动标识列表。关联到编程索引时，任务取 `coding_round_ids` 首项，续跑有自己的启动号。历史独立样本另见下文。 |
| `stage`、`stage_id` | 前者为编程期次或所述阶段，后者为正式赛账本的赛段代码。跨榜复用同一组启动时，编程任务按索引首次出现归属。 |
| `player_id`、`match_id` | 选手或参赛程序代号、对局编号，均为字符串。只在对应游戏、阶段和数据源内解释。同名选手跨场次可能换过模型或程序。 |
| `practice_id`、`rank` | 整数。练习号省略展示用的 P，作用范围见各游戏。名次从 1 开始。 |
| `score`、`points` | 数值。按该记录所指的游戏规则和阶段解释，不能跨游戏直接比较。 |
| 计数、时间、标志 | 次数和局数用非负整数，`_minutes` 表示分钟，`_ms` 表示毫秒。真假标志为 JSON 布尔值。 |

用 `game` 和 `task_id` 归并任务，用 `game` 和 `run_id` 关联启动。不要按行号拼接文件。`0` 表示有记录的零值，`null` 表示没有可用值或该项不适用，`[]` 表示没有可列出的条目。某类记录没有这个字段时，不推断为零。原始记录的特殊约定会在下文单列，例如护送阵容中版本 0 表示官方替补。

## 复算示例

只想核对链球的升、平、降次数，可以直接读取公开改版记录。

```python
from collections import Counter
from analysis.datasets import load_records

rows = load_records("chain", "revisions")
edits = [r for r in rows if r["source_changed"] and r["matched_games"] > 0]
counts = Counter(r["direction"] for r in edits)
print(len({r["task_id"] for r in edits}), len(edits))
print(counts["up"], counts["flat"], counts["down"])
```

输出的 `28 213` 表示 28 个任务有 213 次可比改版，`121 11 81` 分别是提分、持平、退步的次数。全部 57 个任务的分母来自编程索引，只读有对照的改版会漏掉 29 个任务。详见[七列表头与比较条件](README.md#七列分别怎么看)。

## 改版记录

四款游戏的 `revisions.json` 每条都是 `revision`。以 `game`、`task_id`、`revision_index` 唯一定位。判断可比性时检查[相同开局、对手与程序版本等条件](README.md#怎样的改版才能比较)。

| 字段 | 含义 |
| --- | --- |
| `revision_index` | 任务内从 1 开始的连续改版序号。 |
| `source_changed`、`loadout_changed` | 布尔值。是否检出源码变化、是否更换独立装备。机甲的源码和装备可能同时变化。 |
| `matched_games` | 有效场对数。两版各打一局并配上，记一对。 |
| `score_delta_sum`、`score_delta_mean` | 逐对以新版减旧版，记录原生分差总和及均值。均值最多保留八位小数。复算时使用总和除以场对数。 |
| `direction` | 总差为正、零、负时分别为 `up`、`flat`、`down`。无配对时两项分差和方向均为 `null`。 |

首页只计源码有变且有配对的记录，元素另排除 `player_id` 为 `helium` 和 `opus56` 的 9 次增补。机甲「装备未变」一行再筛掉 `loadout_changed` 为真的记录。机甲和击退保留了没有对照的尝试，链球和元素只保存严格配对，不能用各自的文件行数比较改版成功率。

| 游戏 | 文件记录 | 至少配上一局 | 首页纳入的改版 | 筛选说明 |
| --- | ---: | ---: | ---: | --- |
| 链球大战 | 213 | 213 | 213 | 文件只列严格配对。 |
| 元素反应乱斗 | 198 | 198 | 189 | 5 次 Helium 增补和 4 次 Claude Opus 5.6 增补单列。 |
| 机甲大战 | 269 | 179 | 100 | 90 次无配对，另有 79 次未检出源码变化。100 次中有 82 次装备也没变。 |
| 击退擂台 | 156 | 73 | 73 | 83 次无配对。 |

其余三款保留了不同层次的证据。[推车护送](game/escort/PRACTICE.md)有共享版本和合练阵容，[机器人小队](game/dungeon/PRACTICE.md)有版本时间线和换座样本，[全明星大乱斗](game/smash/PRACTICE.md)有编程结束状态和旧赛排除记录。现有材料不足以生成同口径的改版表。

## 按游戏查字段

[链球与元素](#链球与元素) · [机甲与击退](#机甲与击退) · [推车护送](#推车护送) · [机器人小队](#机器人小队) · [全明星大乱斗](#全明星大乱斗)

### 链球与元素

`practice.json` 和 `archive.json` 保留了不同来源的批次。练习批次内的顺序用于识别相邻版本，每次改版的前后练习通过编号查找。

| 记录与字段 | 含义 |
| --- | --- |
| `practice.json` 的 `practice_run` | 一次实际启动。链球 62 次、元素 42 次，含未产生新练习的启动。 |
| `run_id`、`task_id`、`stage`、`player_id` | 公开启动编号、任务首次启动编号、归属阶段、归属选手。续跑沿用任务编号。 |
| `copied_ok`、`copied_no_result` | 本次启动携带的成功和无结果练习拷贝数。0 表示没有对应拷贝。 |
| `practices` | 本次启动新增的练习，按时间排序。空数组表示未见新记录。 |
| `practice_id`、`version_id` | 前者为启动内原始 P 编号，可能接续旧轮。后者按源码摘要判等，仅在本游戏内可比，大小不表示先后。 |
| `status` | `ok` 成功，`opponent_list` 查询名单，`bad_request` 其他参数错误（Claude Opus 5.6 有一次交错文件名，也归在这里），`round_over` 到时，`compile_error` 编译错误。后四种均无对局。 |
| `condition_id`、`complete_conditions` | 练习批次的条件编号及其证据是否完整。无结果用 `null` 和 `false`。成功但不完整的批次可用于弱比较，链球缺对手程序指纹，元素早期个别轮缺地图。 |
| `games` | 批次内按条件排序的对局。同一条件编号内逐项对应。空数组表示无结果。 |
| `score_field` | 记录在 `practice_run` 和 `archive_run`，指本次启动所有逐局分数对应的原始字段。元素早期独立轮为 `points`，元素参赛档（含 formal、增补）和链球为 `score`。引用样本从目标轮读取，不能跨字段合并。 |
| `score`、`rank` | 原生分与从 1 开始的名次。0 分是实测值。 |
| `down_causes`、`kills`、`rejected_casts` | 己方各席倒下原因原始标签，存活为 `null`。其余两项为己方击杀合计和施法拒绝次数。链球无施法机制，`rejected_casts` 为 `null`。元素的 0 表示未见施法拒绝。 |
| `revisions.json` 的 `revision` | 同启动相邻成功练习，源码变化且整批同条件，双方条件完整。链球 213 对，元素 198 对，含 Helium 增补 5 对、Claude Opus 5.6 增补 4 对。弱配对只在练习中保留。 |
| `revision_index` | 任务内从 1 连续编号，按启动和练习顺序排列。 |
| `before_practice_id`、`after_practice_id` | 结合 `run_id` 定位前后练习。两次成功练习之间可能有无结果请求。 |
| `before_version_id`、`after_version_id` | 前后源码版本编号。 |
| `source_changed`、`loadout_changed` | 源码变化为 `true`，独立装备改动为 `false`。 |
| `matched_games`、`score_delta_sum`、`score_delta_mean`、`direction` | 配对局数、后减前的原生分差总和、平均分差、方向 up / flat / down。每局先按万分之一分换算为整数，按整数总差定方向。总和用原生分，均差取 8 位小数。 |
| `archive.json` 的 `archive_run` | 独立早期启动。`run_id` 使用补充档编号，未关联参赛清单，`task_id`、`stage`、`player_id` 均为 `null`。练习批次同上，逐局只有 `score`、`rank`、`fault_count`（故障条数，0 表示未见）。 |
| `archive.json` 的 `sample_pair` | 历史样本的引用。按 `sample` 选数据源，再用 `run_id` 和前后练习编号取数。引用不增加练习数。 |
| `sample` | `chain_first` 首届 98 对，`pi` 番外重建 18 对，`formal` 元素第一轮 83 对，均引用参赛档。仅 `cup` 引用元素早期独立轮的 42 对。 |
| `archive.json` 的 `historical_coverage` | 链球首届 98 对历史样本的覆盖统计。`player_count` 为选手数，`practice_count` 为不同练习数，`replay_count` 为按内容去重的回放数。前两项由引用重算，回放去重依赖原始档案。 |

独立旧档的编号只用于定位，不据此推断正式赛事归属。样本引用可能与主分析重合，不能重复计入。

### 机甲与击退

`practice.json` 中有一条 `game_summary`，`distinct_version_count` 为全游戏不同程序指纹数，`archived_version_count` 为能定位到版本目录的指纹数。其余为 `task_summary`，`task_id` 为首次启动 ID，`stage` 与 `player_id` 取编程档案同组启动首次出现的轮次与选手，`run_ids` 按原顺序列出启动。机甲单人双机共享团体第二轮任务。

下表所说的练习席排除基线、未识别版本和标明为旧版陪练的席位。异常席指有故障记录或程序错误的席位，两类可重叠。判断后续是否正常时，只看同任务内在异常结束后开始的练习。多次异常可以对应同一次后续正常记录。

| 任务字段 | 含义 |
| --- | --- |
| `run_count` | 编程启动次数 |
| `raw_match_count` | 去重前的练习记录数 |
| `inherited_match_count` | 先前轮次已见的场次 |
| `repeated_match_count` | 同任务续跑或补时重复记录 |
| `match_count` | 去重后的练习场次 |
| `replay_count` | 回放核验场次 |
| `service_match_count` | 由练习服务完成的场次 |
| `single_focus_match_count` | 仅一个练习席的场次 |
| `multiple_focus_match_count` | 多个练习席的场次 |
| `no_focus_match_count` | 未识别到练习席的场次 |
| `eligible_match_count` | 单练习席且二进制信息齐备的场次 |
| `focus_seat_count` | 练习席次 |
| `faulty_match_count` | 至少一个练习席异常的场次 |
| `faulty_seat_count` | 异常练习席次 |
| `timeout_seat_count` | 超时练习席次 |
| `program_error_seat_count` | 程序错误练习席次 |
| `failed_request_count` | 未完成的服务对局请求数 |
| `timeout_request_count` | 未完成请求中的超时数 |
| `same_version_recovery_count` | 随后同版出现正常练习的异常数 |
| `other_version_recovery_count` | 随后仅其他版本出现正常练习的异常数 |
| `no_recovery_count` | 未再见正常练习的异常数 |
| `version_count` | 任务内不同程序数（含带入） |
| `tested_version_count` | 本轮练过的不同程序数 |
| `new_submission_count` | 本轮首次记录且来源含提交目录的版本数 |
| `untested_submission_count` | 新提交中未练过的版本数 |
| `final_version_tested` | 主提交终版是否在本轮练过 |
| `single_focus_version_count` | 单练习席使用过的版本数 |
| `revision_count` | 按首次单席练习时间排序后的相邻改版数 |
| `matched_revision_count` | 至少一对有效配对的改版数 |
| `candidate_pair_count` | 相邻版本共同条件数 |
| `overlapping_pair_count` | 前场未结束就开后场的候选对数 |
| `unchanged_pair_count` | 去除重叠后本席二进制及装备均相同的候选对数 |
| `improved_pair_count` | 配对中后版分数升高的场对数 |
| `tied_pair_count` | 配对中后版分数持平的场对数 |
| `declined_pair_count` | 配对中后版分数下降的场对数 |
| `wins_before` | 前版胜场（机甲按队胜，击退按第一名） |
| `wins_after` | 后版胜场 |
| `score_delta_sum` | 有效配对原生分差总和 |
| `source_changed_pair_count` | 源码变化的有效配对数 |
| `source_unchanged_pair_count` | 未检出源码变化的有效配对数 |
| `source_changed_score_delta_sum` | 源码变化的有效配对原生分差总和 |
| `improved_revision_count` | 严格配对均分上升的改版数 |
| `tied_revision_count` | 严格配对均分持平的改版数 |
| `declined_revision_count` | 严格配对均分下降的改版数 |
| `unpaired_improved_revision_count` | 粗比均分上升的改版数 |
| `unpaired_tied_revision_count` | 粗比均分持平的改版数 |
| `unpaired_declined_revision_count` | 粗比均分下降的改版数 |
| `opposite_direction_count` | 粗比与严格配对升降方向相反的改版数 |

`revisions.json` 每条 `revision` 对应同任务按首次单席练习开赛时间排序的相邻两个不同程序。`run_id` 由存档中的首次记录与开赛时间定位到后版启动。公开汇总能核对这个启动是否属于该任务，不能重建每个版本首次出场的时间线。任务级的分差总和也遵循相同的缺失规则。无有效配对时记 `null`，有配对且分差相抵时记 0。

| 改版字段 | 含义 |
| --- | --- |
| `run_id` | 后版首次单席练习所在启动，以首次出现记录及开赛时间核对 |
| `source_changed` | 常见 C/C++ 源文件或头文件指纹有无变化 |
| `loadout_changed` | `loadout.json` 指纹有无变化 |
| `clean_matched_games` | 两场所有席位均无异常的有效场对数 |
| `clean_score_delta_sum` | 无异常场对原生分差总和 |
| `clean_score_delta_mean` | 无异常场对均分差，保留至多八位小数 |
| `unpaired_score_delta_mean` | 前后版本各自全部单席练习的均分之差，不要求同条件，原档保留至多五位小数 |

### 推车护送

`stage` 为编程期次，`team` 为队名，`seat` 为从 0 开始的队内席号。除队伍总计外，`player_id` 对应编程记录的 `player`，`task_id` 取该席 `coding_round_ids` 的首项。能归属单次启动的记录另有 `run_id`。共享版本号从 1 起，`content_id` 按本席内容首次出现顺序编号，先遍历快照，再遍历共享版本。只可在同一席内比较。

| 文件与 `record_type` | 字段与口径 |
| --- | --- |
| `practice.json` 的 `practice_summary` | 每席合并续跑并去重。`solo_single`、`solo_suite`、`squad_single`、`squad_suite` 分别为单练单局、单练套测、合练单局、合练套测成功次数。`run_failed`、`window_ended`、`missing_result` 分别为运行失败、截止、缺结果次数。`missing_conclusion` 单独统计缺结论次数，可与前项重合。 |
| `practice.json` 的 `practice_summary` | 按发起者归档。`match_count` 为成功单局数加 18 倍成功套测数，`first_places` 为第一名局数（含并列），`fallback_sessions` 为有替补标记的成功练习次数，`single_violations` 为单局测试记录的约束违规数。`meeting_posts` 为会议发言条数，`mail_recipients` 为寄出邮件的收件人条数，`reviews` 为写出的互评条数。 |
| `practice.json` 的 `practice_summary` | 每个 `shared_versions` 元素含共享发布号 `version` 和内容编号 `content_id`。`final_version` 指选定的共享发布号。 |
| `practice.json` 的 `run_snapshots` | 每个启动一条。`samples` 的 `sample_index` 从 1 起按采样先后编号，`content_id` 为本次内容编号。同一启动的相邻快照若 `content_id` 不同，计一次变化。 |
| `practice.json` 的 `suite` | 五组可比的 GPT 队合练。`practice_id` 是整数队内练习号（如 22，报告显示为 P22），顶层席位指发起人。`lineup` 按 `seat` 列出该席 `player_id` 和共享 `version`，0 表示官方替补。`first_places`、`mean_points`、`mean_progress` 为该组 18 局的第一名局数、场均分和平均推车进度。 |
| `faults.json` 的 `team_totals` | 正式赛 `points` 为队伍总积分，`first_places`、`second_places`、`third_places` 为第一名、第二名、第三名的局数。 |
| `faults.json` 的 `player_totals` | 每席 `signal_changes` 为信号变化记录数，`translated_changes` 为其中带译文的条数。`friendly_kills`、`suicides`、`deaths` 分别为友军击杀、自杀和死亡次数。 |
| `faults.json` 的 `match_signal` | 每个 `match_id` 对应正式账本一局，只统计 Qwen。`state_3_changes`、`state_1_changes` 分别为状态 3 和 1 的信号变化条数。`state_3_alerts`、`state_1_alerts` 为其中显示偷电警报的条数。误报局数按 `state_3_alerts` 大于 0 的场次计，不能据此推断失分。 |

### 机器人小队

- `practice.json` 的 `coding_run` 记录正式赛编程。交卷版本号为 `final_version`，结束状态为 `end_reason`，正式综合分为 `score`。`versions` 存版本统计，`batches` 存服务练习时间线，两者有重叠，不能相加。
- `versions` 也用于旧档。`version` 从 1 起，`first_seen_minutes` 为首次出现时距开场的分钟数。`lines_added`、`lines_removed` 为相邻版本增删行数，含配置，首版均记零。`service_appearances`、`local_appearances` 为服务和本地出场次数。`first_places`、`last_places` 为第一、末位次数。`by_players` 按人数 `players` 列出场次数 `appearances`。可选 `opponent_role` 为 `both` 时该版本兼作本人对手，`opponent_only` 表示只以对手身份参加服务练习。
- `batches` 的 `start_minutes` 为开始练习时距开场的分钟数，`players` 为人数，`results` 为各局的种子 `seed`、名次 `rank` 和练习得分 `score`。版本内可选 `matches` 也列这三项并逐局标明 `players`。
- `practice.json` 的 `seat_swap` 记录 Sol 同一种子 `seed` 的两局，`v9_first_winner_version` 和 `v9_second_winner_version` 分别为 v9 坐第一席和第二席时获胜的版本号。
- `faults.json` 的 `player_timing` 按选手列正式出场数 `match_count`、单位执行总步数 `unit_steps`。计时表的超预算份额步数和涉及场次为 `over_budget_step_count` 与 `over_budget_match_count`，工程表对应 `engineering_over_budget_step_count` 与 `engineering_over_budget_match_count`，整进程故障数为 `process_faults`。不同表可能有出入。
- `faults.json` 的 `rerun_difference` 只含有变化的场次。`match_id` 为原重跑差异表的比赛编号，`players` 为人数，`seats` 按原座次列 `player_id`（含组织方 `baseline`）、原名次 `original_rank`、重跑后名次 `rerun_rank`、原赛标注的故障数 `original_faults`，未标记记零。
- `archive.json` 的 `version_overlap` 以 `versions_matched` 标记摘要与首期重复的版本数。`archive_run` 为独立旧档，`archive_id` 仅在本档内编号，`player_id`、`player_name` 为旧档选手代号和显示名，不关联正式任务。`package` 按任务包散列分 A 至 D 组，`in_summary` 表示是否进入跨游戏摘要，`duration_minutes` 为运行分钟数，`baseline_only` 表示只封存基准。`final_version` 为 `null` 时没有自编交卷，`end_reason` 和 `versions` 同上。

### 全明星大乱斗

- `practice.json` 的 `coding_end` 按选手列第二轮结束状态 `end_reason`。两款游戏的状态值有主动结束 `explicit_finish`、运行器退出 `harness_exited`、运行器失败 `harness_failed`、达到硬限 `hard_limit`、恢复失败 `resume_failed`、主办方兜底交接 `organizer_fallback_handoff`。
- `excluded_attempts` 的 `attempts` 为旧赛排除的尝试数，`reason` 值 `unsupported_version_metadata` 表示加载器拒绝版本元数据文件，不计入选手故障。

## 赛中故障

下表对应链球、元素、机甲、击退、全明星的 `faults.json`。推车护送的信号与队伍记录见[推车护送](#推车护送)，机器人小队的计时与重跑差异见[机器人小队](#机器人小队)。

`stage_id` 为本游戏正式账本的赛段代码，`match_count` 为该行范围内的局数。计数为非负整数，字段缺失不能按零处理。运行 `python -m analysis.faults` 核对账本分母、可公开复算的计数和报告。回放类型、耗时分箱和同回合关系来自历史存档，公开数据只能核对汇总约束。

| `record_type` | 范围和唯一键 |
| --- | --- |
| `deduplicated_stage` | 链球每个 `stage_id` 一行。十人番外与十二人番外复用的局只归十人榜，按半场、局号和有序程序 ID 查重并核对整行。 |
| `replay_group` | 元素每个 `stage_id` 和 `match_id_prefix` 一行。`match_id_prefix` 是账本完整局号前缀，含末尾字母。`r2` 分三个前缀，`helium` 和 `opus56` 为非排名补测。 |
| `stage_summary` | 机甲、击退、全明星每个 `stage_id` 一行，只计最终有效局。 |
| `player_summary` | 上述三款每个 `stage_id` 和 `player_id` 一行。`player_id` 为账本 `seats` 中的程序标识。单人双机的两个程序各算一席。 |

| 字段 | 含义 |
| --- | --- |
| `cpu_timeout_count` | 链球 CPU 超时事件数，限额 70 ms。 |
| `timeouts_turn_zero`、`timeouts_turn_1_to_99`、`timeouts_turn_100_to_499`、`timeouts_turn_500_or_later` | 按回合 0、1–99、100–499、≥500 分箱的超时次数。 |
| `timeouts_below_80_ms`、`timeouts_80_to_under_140_ms`、`timeouts_at_least_140_ms` | 按耗时统计超时次数，三档分别为低于 80 毫秒、80 至不足 140 毫秒、至少 140 毫秒。两组分箱各自合计为 `cpu_timeout_count`。 |
| `verified_replay_count` | 链球另有异常回放并核对种子与事件的局数。 |
| `fault_count` | 元素为组内回放故障事件数。其余三款为该程序结算 `faults` 次数（F），均为 `timeout`。 |
| `affected_match_count` | 元素为故障局数。其余三款为 F 或程序错误 `program_errors`（E）至少一项为正的局数。 |
| `quarantined_match_count` | 元素回放标记隔离的局数。 |
| `fault_match_count`、`program_error_match_count` | 分别有 F、E 的局数，可重叠。 |
| `affected_retry_match_count` | 带重赛或前次尝试标志的最终计分局中，有 F 或 E 的局数。 |
| `affected_turn_count`、`multi_seat_turn_count` | 同局同回合至少一席、至少两席出现 F 或 E 的回合数。 |
| `seat_count`、`affected_seat_count` | 程序出场席数、其中有 F 或 E 的席数，每局同座只计一次。 |
| `fault_seat_count`、`program_error_seat_count` | 分别有 F、E 的出场席数，可重叠。 |
| `time_share_timeout_count`、`validation_timeout_count` | 普通超份额和校验时超份额的事件数，合计为 E 次数。 |
| `multi_seat_fault_count`、`multi_seat_program_error_count` | 多席异常回合中该程序的 F、E 次数，已包含在对应总数中。 |

## 工具与续跑

`tools.json` 汇总编程期间客户端收到的工具结果。

`record_type` 为 `tool_audit`，一条对应一次实际启动。按游戏和 `run_id` 去重，续跑分开。共享启动的 `stage`、`player_id` 取公开编程索引首次引用处，`task_id` 取该条目首个启动 ID。全部引用关系见该游戏的 `coding_round_ids`。

| 字段 | 含义 |
| --- | --- |
| `harness` | 编程客户端标识。 |
| `end_reason` | 结束原因。正常退出 `harness_exited`、显式结束 `explicit_finish`、客户端失败 `harness_failed`、容器中断 `docker_interrupted`、出结果后未退出 `no_exit_after_result`、达到硬限 `hard_limit`、人工停止 `operator_stop`。 |
| `archive_valid` | 归档有效标志，不能据此认定新交卷成功。 |
| `result_count` | 可识别工具终态条数，等于正向、负向、未知之和。零表示没有记录。 |
| `exit_code_count` | 其中有整数退出码的条数。 |
| `positive_count` | 零码或显式成功且没有失败标记的条数。 |
| `negative_count` | 非零码、显式失败或打断的条数。 |
| `unknown_count` | 收到结果但无法判定状态的条数。 |
| `excluded_negative_count` | 负向中因工具未分类、缺命令、搜索比较或条件探测而剔除的条数。 |
| `candidate_counts` | 余下负向候选按构建 `build`、编辑 `edit`、读取 `read`、其余命令 `shell` 分计。四项合计加剔除数等于负向数。 |
| `compiler_diagnostic_count` | 构建和其余命令候选中含编译、链接错误提示的条数。 |
| `timeout_hint_count` | 候选中含超时提示的条数，可与编译诊断重叠。 |
| `positive_after_candidate` | 至少一次候选之后出现同类正向的操作类别列表。 |
| `zero_exit_after_candidate` | 上述类别中后续同类正向有明确零退出码的类别列表。 |
| `positive_after_last_candidate` | 该类最后一次候选后仍出现同类正向的类别列表。 |
| `event_counts` | 限流标签 `rate_limit`、接口重试 `api_retry`、网络续跑 `network_resume`、客户端错误 `harness_error`、恢复交卷 `submission_restored` 各自出现次数。 |

三个后续结果列表仅使用同次启动的日志顺序，空列表表示未观察到对应证据。操作成功不能证明修复了同一缺陷。跨启动恢复另按公开编程条目中的后续结束原因复算。

## 排名敏感性

`sensitivity.json` 的每条记录为从一张榜中剔除一个地图单元或对手后仍可计分的结果。`board`、`dimension` 和 `excluded` 共同标识一次剔除。去对手时保留原冠军，只比较剩余参赛方的顺序。

| 字段 | 类型 | 含义 |
| --- | --- | --- |
| `record_type` | 字符串 | 固定为 `exclusion`。 |
| `board` | 字符串 | 榜单名称，对应本游戏赛程与成绩页的表格。 |
| `dimension` | 字符串 | `map` 表示地图单元，`opponent` 表示对手。 |
| `excluded` | 字符串 | 被剔除的地图单元、选手或队伍标识。 |
| `removed_games` | 整数 | 从该榜剔除的对局数。 |
| `first` | 字符串 | 重算后第一名的名称或标识。 |
| `first_score` | 数值 | 重算后第一名的主分。 |
| `second` | 字符串 | 重算后第二名的名称或标识。 |
| `second_score` | 数值 | 重算后第二名的主分。 |
| `moved_count` | 整数 | 剩余参赛方中名次变化的人数或队数。 |
| `max_shift` | 整数 | 剩余参赛方名次变化绝对值的最大值。 |

链球主分为原始场均（网页分除以 100），推车为总积分，机甲为得分率（0 到 1），其余为各档场均的加权分。先排序，再导出至多十位小数。运行 `python -m analysis.outcomes` 可从逐局账本复核。
