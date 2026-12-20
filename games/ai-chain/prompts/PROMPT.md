# AI 链球大战 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-chain/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-chain/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请给 `bot.cpp` 里的选手写一套 C++17 策略。八张浮岛地图上有 1–3 名对手。根据当前观测判断安全落脚点和球的速度，协调移动、重心、甩球和收链，兼顾存活与击杀。不要写死席位、地图朝向或种子。

保留 `aae-step-1` 收发循环，每次只向标准输出写一行协议 JSON 并刷新。握手和首回合按各 1000 毫秒、之后按每回合 40 毫秒规划计算。需要时查 `games/ai-chain/native/include/engine.hpp` 和同目录的 `json.hpp`。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play chain --bot games/ai-chain/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
