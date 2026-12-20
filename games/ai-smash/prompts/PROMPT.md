# 全明星大乱斗 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-smash/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-smash/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请给四人平台混战写一份 C++17 策略。每人三条命，伤害越高越容易被击飞。根据台边距离、无敌时间和招式阶段选择追击、抓投或防御，留好二段跳和上勾拳回场。

保留 `bot.cpp` 和 `include/`，可从 `include/baseline_policy.hpp` 的 `step` 改起。沿用 `sm_step_worker::run_policy`，标准输出专供 `sm-step-json-1`。移动用标量 `move`，招式方向用向量 `dir`。从观察中的 `rules` 读取参数，静态规则见 `games/ai-smash/rules.json`。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play smash --bot games/ai-smash/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
