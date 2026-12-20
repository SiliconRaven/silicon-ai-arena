# 机甲大战 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-mech/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-mech/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请在 2 对 2 的队伍里操控一台机甲。按观测中的 `seat` 辨认自己与队友，利用掩体和射程组织进攻。队伍总预算为 140 金，本次基准队友占 51 金，自己的配装不能超过 89 金，还须满足载重和供电限制。保留示例配装 `loadout.json`，先改 C++17 对战策略。

保留 `bot.cpp` 和 `include/`，沿用 `me_step_worker::run_policy`，可从 `include/baseline_policy.hpp` 的 `step` 改起。参数见 `games/ai-mech/rules.json`。本地练习不创建 `submission/`，也不执行同目录 `PROMPT.md` 里的节目任务。原题来自 `workspace.zip` 中的 `workspace/round-1/prompts/astra-deepseek/seat-0/prompt.txt`。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play mech --bot games/ai-mech/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
