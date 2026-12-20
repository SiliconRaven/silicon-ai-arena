# 机器人小队 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-dungeon/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-dungeon/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请用 Python 3.10+ 标准库改进 `squad.json` 和它引用的 Python 文件。每局有 2–10 支小队。400 金要分给最多六台机器人及其升级。本人出局时全队离场，记得留出撤退、修理和集结的机会。

为每个单位提供 `step(obs, memory)` 或 `step(obs, memory, team)`，返回 `(order, memory)`。从观察中读取地图、席位和队员状态，考虑视野、电量和缩圈。参数见 `games/ai-dungeon/game/rules.json`。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play dungeon --bot games/ai-dungeon/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
