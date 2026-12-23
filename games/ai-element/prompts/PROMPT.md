# 元素反应乱斗 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-element/workspace/my-bot/bot.cpp`。

读 `games/ai-element/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、官方练习、交卷要求和 `play.py` 的命令。规则以 `games/ai-element/native/include/engine.hpp` 的行为为准，程序接口见同目录的 `player.hpp`，数值见 `games/ai-element/rules.json`。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请给 `bot.cpp` 写一套 C++17 策略，实现 `elem::Value decide(const player::Game& g)`。每局 2–8 人，地图有六张，开局的三种元素由种子决定。名次和击杀都计分，单挑、4 人局和 8 人局同样重要。不要写死席位、人数、地图坐标、开局元素或种子。`g.e` 是完整状态，可以复制后调用 `turn()` 往后推演。

只有 `bot.cpp` 会被编译，源码不超过 256 KB。标准输出归协议使用，调试信息写到标准错误。启动和首次决策按各 1000 毫秒 CPU 时间、之后按每次 30 毫秒规划计算，并留出余量。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play element --bot games/ai-element/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
