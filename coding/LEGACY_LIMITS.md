# 四款游戏的编程条件

**正式做题时禁止上网查资料和调用子代理。** 先找本场的游戏和选手，再按编程工具（`harness`）查当时能核实的限制。数值单位均为 Token。**窗口**采用工具当时报告的上下文大小。单次输出上限、压缩前的用量和启动器设置的压缩阈值分别列明。没有记录的值留作未知，不能从今天的客户端默认值推算。

| 游戏 | 核对范围 | 证据能说明什么 |
| --- | --- | --- |
| 机器人小队 `dungeon` | 9 位正式选手 | 交卷、工具版本与赛时源码提交可对应。只能还原启动器的设计，缺少逐席生效参数。 |
| 击退擂台 `knockback` | 两轮各 10 位，含续跑共 25 条启动记录 | 可核对启动参数、生成的工具配置或原生事件，以及容器出网记录。 |
| 全明星大乱斗 `smash` | 第二轮 11 份正式交卷 | 可核对工具、请求模型、强度和交卷摘要。缺少原始启动记录。 |
| 机甲大战 `mech` | 团体两轮各 16 位，含补时共 34 条启动记录 | 证据范围同击退。第二轮的 Opus、Hydrogen 各有一条补时记录。单人双机沿用第二轮编程过程。 |

## 击退擂台与机甲大战的上下文和压缩

**两款游戏都未查到赛方统一指定的自动压缩阈值。** 下表默认覆盖两轮，限定为某轮或某次运行的数字只适用于那条记录。续跑会带入旧事件，压缩事件按发生时间归属，不重复计数。

| 工具与选手 | 窗口及输入输出限制 | 压缩记录和取值依据 |
| --- | --- | --- |
| `codex` · 击退、机甲 Astra | 258,400 | `model_context_window`。击退第一轮与机甲第二轮各见一次 `compacted`。 |
| `codex` · 击退、机甲 Terra 和机甲 Sol | 475,000 | 同一窗口字段。击退 Terra 第二轮有压缩事件。启动命令未指定 `model_context_window` 或 `model_auto_compact_token_limit`。 |
| `claude-code` · 击退 Opus 第一轮及第二轮续跑、机甲 Opus 第一轮 | 1,000,000，最大输出 128,000 | 终态 `modelUsage` 同时给出两者。自动压缩阈值未知。 |
| `claude-code` · 击退 Sonnet、机甲 Fable 及机甲 Opus 第二轮 | 窗口未知。请求中见 `max_tokens=128000` | 该值约束单次输出，不能用作窗口。 |
| `kimi-code` · 两款的 Kimi | 1,048,576 | `model_metadata.model.context` 写入 `max_context_size`。 |
| `opencode` · 两款的豆包 | 1,024,000，输出 65,536 | 工具的 `model.limit`。 |
| `opencode` · 机甲混元 | 1,048,576，输入 983,010，输出 65,536 | 三项均按 `model.limit` 原值列出。 |
| `opencode` · 机甲 MiMo、MiniMax | MiMo 为 1,048,576，输出 131,072。MiniMax 为 1,000,000，输出 512,000 | 两轮的模型元数据一致。 |
| `zcode` · 击退 GLM 5.3 | 配置与会话更新为 1,024,000，配置输出上限 65,536 | 两轮 `features.compact=true`。终态 `projection.contextWindow` 另报 200,000，与 `session.updated` 不一致，实际截断位置未知。 |
| `zcode` · 机甲 GLM 5.3 Flash | 会话更新为 1,000,000，请求 `max_tokens=131072` | 两轮 `features.compact=true`。换了模型和接入方式，窗口由该轮会话报告。 |
| `grok` · 机甲 Grok | 第一轮 256,000，第二轮未单独核实 | 第一轮 `auto_compact_started` 报告已用 204,977、占 80%。第二轮保存的是同一事件，不能据此认定两轮都固定在 80% 触发。 |
| `qoder` · 两款的 Qwen | 窗口未知 | `compact_metadata.trigger=auto`。压缩前用量在击退第一轮为 167,841，机甲第一、二轮为 167,252、195,768。 |
| `dsh` · 两款的 DeepSeek | 窗口未知 | 配置禁用了手动命令 `command-compact`，自动压缩状态和阈值未知。 |
| `agy` · 击退 Argon、机甲 Carbon 和 Hydrogen | 窗口未知 | 未核实自动压缩开关或阈值。 |

## 网页工具、子代理与网络

### 击退擂台与机甲大战

**编程容器能连接指定服务。** 59 条记录均显示容器只接入内部网络，出口代理按目标主机和端口放行。每次启动的允许列表有 2 至 7 项，含一个赛务练习入口。7 条 `agy` 记录先经过保活中继，再使用同一类出口代理。逐轮比对代理启动列表和放行记录，未见列表外的放行目标。代理只核对连接目标，无法由此判断获准连接中每次请求的用途。

下表列出启动命令或配置对工具本身的限制。选手仍可在容器内使用本地编程工具。机甲的组队通信由赛务提供，与工具创建子代理是两种功能。

| 工具 | 网页搜索与读取 | 子代理和协作工具 |
| --- | --- | --- |
| `codex` | `web_search="disabled"`，关闭浏览器与电脑操作 | `multi_agent`、`multi_agent_v2`、`subagent_thread_environments` 等开关关闭。 |
| `claude-code` | `--disallowedTools` 禁用 `WebFetch`、`WebSearch` | 同时禁用 `Agent`、`Task`、`Workflow`、组队和远程触发工具。 |
| `agy` | 调用前的工具白名单仅允许本地命令、文件和任务管理 | 未列出的工具默认拒绝，包括子代理。 |
| `kimi-code`、`qoder` | 仅列出本地编程和任务管理工具 | 白名单无委派工具。Qoder 另设 `QODER_AGENT_TEAMS=0`、`QODER_DISABLE_EXPLORE_PLAN_AGENTS=1`。 |
| `opencode` | `websearch=false`，工具默认拒绝，仅放行读写、查找和 shell 等 | `general`、`explore`、`plan`、`title` 均停用，未放行委派工具。 |
| `dsh` | 配置禁用 Web、搜索、读取和通过模型服务访问网页的入口 | 禁用 `subagent` 及派生、控制工具。 |
| `zcode` | 两款均禁用 `WebFetch`、`WebSearch` | `subagent=false`，禁用 `Agent`。机甲还显式禁用 `CreateSession`、`ForkSession` 和 `SendToSession`。 |
| `grok` | 机甲使用 `--disable-web-search` 和 `GROK_WEB_FETCH=0` | `--no-subagents`，只开放指定本地工具。 |

### 机器人小队

9 份交卷对应三个历史提交。各提交的启动器采用内部网络和按目标放行的代理，也支持单独覆盖出网列表。**未核实各席实际列表、窗口数值和自动压缩阈值。** 下面仅列对应代码生成的限制。

| 选手与工具 | 赛时源码中的限制 |
| --- | --- |
| Astra、Sol · `codex` | 关闭网页搜索、浏览器、`multi_agent` 和 `multi_agent_v2`。较晚启动的 Sol 所用版本还关闭 `runtime_agent_instances`、`subagent_thread_environments` 和 `wake_on_agent_messages`。 |
| Opus · `claude-code` | 禁用网页搜索和读取、`Agent`、`Task`、工作流和组队工具。 |
| Argon · `agy` | 工具白名单仅含本地编程与任务管理。 |
| Kimi · `kimi-code` | 只开放本地编程与任务管理。启动时从模型目录读取窗口，写入 `max_context_size`。 |
| Qwen、GLM、MiniMax · `qoder` | 本地工具白名单，关闭团队和探索、计划代理。 |
| DeepSeek · `dsh` | 禁用网页和子代理相关入口、手动压缩命令。 |

### 全明星大乱斗

第二轮 11 份交卷均缺少可对应的启动参数、容器出口配置和原生窗口事件。包括使用 `codex-desktop` 的 Sol 在内，各席的窗口、压缩、网络与子代理条件均未知。其他赛事相同 CLI 版本的设置不能补足这些信息。

## 复核依据

公开的 `coding/records/<游戏>.json` 按 `coding_round_ids` 对应启动与续跑，工具版本见 `coding/VERSIONS.md`。上表核对过赛务的 `round.json` 中的 `harness.argv`、`container.harness_network`、`container.egress_allow`，以及工具原生事件和配置。机器人小队只使用 `ROUND.json` 的提交记录及对应的 `models/round.py`、`box.py`、`egress.py` 和各工具适配器。全明星依据交卷 `VERSION.json`。公开包不含私人运行日志，单靠镜像配方无法独立核验全部运行值。
