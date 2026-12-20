# 推车护送 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-escort/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-escort/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请为三队各四人的滑步弓对战写一份 C++17 策略。我方四席共用同一个程序，每次调用只操控当前弓手。推车有电就前进，扛电池时不能攻击或滑步。考虑充电桩、偷电、蓄力与体力消耗。先推满的队获胜，180 秒内无人推满则按进度排名。

只改 `bot.cpp` 的 `namespace contestant`。沿用 `decide_self(eng, nav, my_pid)`，也可用带 `TeamBoard&` 的四参数版本。按 `eng.players[my_pid].slot` 判断分工，仅队长（0 号位）控制无人机。只使用本队迷雾视野。保留官方头文件接口，不定义 `main`，不用头文件保护宏。可查 `games/ai-escort/native/bots/starter.hpp`、`games/ai-escort/game/rules.json` 和同目录的 `maps.json`。

EP1 的原始队长和队员提示词单独存放在 `games/ai-escort/prompts/EP1_ORIGINAL_CAPTAIN.md` 和 `EP1_ORIGINAL_MEMBER.md`，本次不用。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play escort --bot games/ai-escort/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
