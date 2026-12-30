# 基地攻防 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-siege/workspace/my-bot/` 里的文件。

读 `games/ai-siege/workspace/RULES.md` 中的玩法、程序接口（§9）和方案格式（§8），忽略赛务流程、官方练习和交卷要求。单局战斗以 `games/ai-siege/native/include/engine.hpp` 的行为为准，数值见 `games/ai-siege/rules.json`，地图见 `games/ai-siege/game/maps.json`。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

要写三样东西：

- `bot.cpp`：C++17 程序库。每个兵、每座炮塔都用 `bot --unit` 启动一个独立进程，按方案给它的程序名和 `params` 行动。要自己索敌、瞄准、开火，也要自己绕开高山。
- `bases/<地图>.json`：`outpost`、`fork`、`summits` 各一座基地。这张图上所有对手面对的都是它。
- `deploys/<地图>.json`：每张图一份派兵方案。

模板里的 `bot.cpp` 是起手程序，两种方案是能直接打的示例，从它们改起。方案里写的程序名要和 `bot.cpp` 认得的一致。标准输出归协议使用，调试信息写到标准错误。全队每回合合计 200 毫秒 CPU 时间，请留出余量。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一组两局，换边。最多运行一次，不跑批赛。

```sh
python -m arena.play siege --bot games/ai-siege/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
