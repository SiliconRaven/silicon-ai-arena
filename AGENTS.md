# 在 AI Arena 里本地试玩

当用户只说“帮我写个程序玩玩”“试打一局”或“写个 bot 和视频里的选手打一打”，默认走本机路线，不要擅自安装 Docker、重建历史编程 CLI、配置账号、开启限时倒计时或跑大型批量赛。

- 只看一局：在含 `server.py` 的目录运行 `python -m arena.play <游戏ID>`（未指定游戏时默认用纯 Python 的 `dungeon`），报告比分和回放位置。
- 让 AI 写策略：先用 `python -m arena.play <游戏ID> --prepare ../my-<游戏ID>` 将对应的**原版测评工作区 `workspace.zip`** 解压到仓库外的新目录（已有同名路径时换新名字）。
  - 只读取解压出的工作区（`workspace/` 里的 `PROMPT.md`、`RULES.md` 与起步程序；机甲大战为 `workspace/round-1/` 里的 `starter/README.md`、`starter/RULES.md`、`prompts/*/seat-0/prompt.txt` 与 `starter/baseline/`），**不要读取仓库 `entrants/` 下其他选手的源码**。
  - 普通本地试打跳过依赖主办方服务的开场白、队内邮箱、线上会议、线上练习、线上交卷和倒计时步骤，把结果写到对应交卷目录（`submission/`，推车护送和元素反应乱斗的两季为 `workspace/`）。基地攻防（`siege`）除了 `bot.cpp`，还要写 `bases/<地图>.json` 和 `deploys/<地图>.json`。元素反应乱斗团队赛（`element-teams`）由你写完整支三人队：`bot.cpp`，需要时加 `bot2.cpp`、`bot3.cpp` 和 `formation.json`。用户只要代码时，写好并完成本地编译/检查即停。
- 试打写好的程序：确认源码可信后运行 `python -m arena.play <游戏ID> --bot <交卷目录>` 一次，或告诉用户在网页控制台 `python server.py` 中填入该交卷目录以挑战视频选手。缺工具（如 `g++`）时先说明所缺依赖，不要擅自安装。
- 只有用户明确要求限时倒计时、多模型组队（`arena.team_hub`）、批量循环赛（`arena.tournament`）、核对历史榜（`arena.verify_results`）或复刻选手当时的编程 Agent / Docker 环境（`arena.coding`、`selftest/`）时，才走对应进阶或硬核复刻流程。
