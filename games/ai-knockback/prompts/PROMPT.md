# 击退擂台 · 本地练习

从包含 `arena/` 和 `server.py` 的项目根目录开始。只修改 `games/ai-knockback/workspace/my-bot/` 中的程序。若只有单独的游戏材料目录，请按其中的 README.md 写代码，跳过本页的命令。

读 `games/ai-knockback/workspace/RULES.md` 中的玩法和接口，忽略赛务流程、交卷路径及其他试打命令。不要安装依赖、联网、调用外部服务、启动计时或读取其他选手源码。

请为 4–8 人缩圈擂台写一份 C++17 策略。根据边界、墙体、其他玩家和炸弹位置选择走位，结合冲刺蓄力、挥锤和投弹把对手撞出场。留意攻击前后摇、冷却和过蓄风险。

保留 `bot.cpp` 和 `include/`，可从 `include/baseline_policy.hpp` 的 `step` 改起。沿用 `kb_step_worker::run_policy`，或用 `kb_step_worker::run` 显式保存 memory。标准输出专供 `kb-step-json-1`。超时可能导致进程重启，初始化也占决策时间。参数见 `games/ai-knockback/rules.json`。

## 可选试打

如果本机已具备运行条件且允许执行代码，可在项目根目录用下面的命令与陪练打一局。最多运行一次，不跑批赛。

```sh
python -m arena.play knockback --bot games/ai-knockback/workspace/my-bot
```

简要说明改了什么。若试打过，报告实际结果或报错。若未运行，直接说明即可。
