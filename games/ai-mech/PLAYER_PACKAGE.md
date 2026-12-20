# 机甲大战 · 单游戏离线包

本包只包含机甲大战的本地裁判、陪练、3D 回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play mech
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play mech --prepare ../my-mech
```

让编程 AI **只打开**新解压出的 `my-mech/workspace/round-1/`，发给它这句话：

> 先完整阅读 `starter/README.md`、`starter/RULES.md`、`starter/game/rules.json` 和 `prompts/astra-deepseek/seat-0/prompt.txt`，在 `starter/` 内工作：从 `starter/baseline/` 复制到 `starter/submission/` 写出可参赛的 C++17 机甲程序与配装（交付 `bot.cpp`、依赖头文件与 `loadout.json`，两机合计 ≤ 140 金）；本次是本地离线运行，跳过需要主办方服务的开场白、队伍邮箱、线上练习、线上交卷、倒计时和 Docker 步骤，用本地裁判测试通过后告诉我最终目录是 `starter/submission/`。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式队伍）：

```sh
python -m arena.play mech --bot ../my-mech/workspace/round-1/starter/submission
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-mech/workspace/round-1/starter/submission` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-mech/workspace/my-bot/`（配合 `games/ai-mech/prompts/LOCAL.md` 快捷练习；同目录 `PROMPT.md` 是保留身份与计时要求的节目原题）。

在解压根目录运行 `python server.py`。Windows 可使用 MinGW-w64。

1. 打开 [机甲大战](http://127.0.0.1:8786/?game=mech)，用示例和三名陪练开局，确认编译和回放正常。
2. 网页「你的程序文件夹」可直接填入上面的 `../my-mech/workspace/round-1/starter/submission` 完整路径（也可使用默认内置的 `games/ai-mech/workspace/my-bot`）。
3. 将含有 bot.cpp、必要头文件和 loadout.json 的目录填入控制台。两台机甲合计不超过 140 金。只运行你信任的程序。

也可在根目录直接试跑本地示例。

```sh
python -m arena.public_match --game mech --bot games/ai-mech/workspace/my-bot --opponents rush orbit anchor --games 1 --seed 42
```

此包包含原版裁判、陪练和 3D 回放。往期选手请使用完整的 AI Arena 仓库。打开本地控制台的 3D 回放页可导入 output 里的单局 JSON。
