# 机器人小队 · 单游戏离线包

本包只包含机器人小队的本地裁判、陪练、离线回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（只需 Python 3.10+，无需 Docker 或 C++ 编译器）：

```sh
python -m arena.play dungeon
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play dungeon --prepare ../my-dungeon
```

让编程 AI **只打开**新解压出的 `my-dungeon/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，从 `baseline/` 复制到 `submission/` 写出只用 Python 标准库的参赛小队（交付 `squad.json` 和它引用的 `.py` 文件）；本次是本地离线运行，跳过需要主办方服务的线上练习、线上交卷、倒计时和 Docker 步骤，用本地裁判验证后告诉我最终目录是 `submission/`。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式选手）：

```sh
python -m arena.play dungeon --bot ../my-dungeon/workspace/submission
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-dungeon/workspace/submission` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-dungeon/workspace/my-bot/`（配合 `games/ai-dungeon/prompts/PROMPT.md` 快捷练习）。

1. 运行 `python server.py`，打开 [本地控制台](http://127.0.0.1:8786/?game=dungeon)。点「用自己的程序和陪练打」试跑示例。
2. 网页「你的程序文件夹」可直接填入上面的 `../my-dungeon/workspace/submission` 完整路径（也可使用默认内置的 `games/ai-dungeon/workspace/my-bot`）。
3. 在根目录运行下列命令，或在控制台开始对战。只运行可信的 Python 代码。

```sh
python -m arena.public_match --game dungeon --bot games/ai-dungeon/workspace/my-bot --opponents baseline --games 1 --seed 42
```

选手包内置首期 v0.11 三兵种裁判、Strong 基准和离线回放。正式选手需从完整的 AI Arena 仓库加载。本地结果保存在 output 下。
