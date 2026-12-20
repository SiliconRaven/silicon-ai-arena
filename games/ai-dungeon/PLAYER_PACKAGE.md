# 机器人小队 · 本地练习

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端。只需 Python 3.10+。示例直接和陪练打一局，无需 Docker 或模型账号。

```sh
python -m arena.play dungeon
```

想让自己的 AI 写策略？下面这行只在上一级创建游戏材料。若 `../my-bot` 已存在，请在这行和最后一行换用同一个新目录名。

```sh
python -m arena.play dungeon --prepare ../my-bot
```

让编程 AI 只打开新生成的 `my-bot/`，发给它这句话。

> 读当前目录的 README.md 和 RULES.md，只用 Python 标准库改进小队的配兵和行动策略，保留 `squad.json` 和它引用的 Python 文件。只改这个目录，写好就停。我来试打，请勿安装软件、计时、跑比赛或交卷。

代码会以你的权限在本机运行。检查后回到原终端，只需这一行就能试打。

```sh
python -m arena.play dungeon --bot ../my-bot
```

Windows 可用 `py -3`，Linux 可用 `python3` 代替 `python`。

## 进阶练习（可选）

下面的网页和命令默认使用包内的 `games/ai-dungeon/workspace/my-bot/`。要用刚写的程序，请改填 `../my-bot` 的完整路径。若让 AI 直接在包内开发，可用 `games/ai-dungeon/prompts/PROMPT.md`。单局试玩无需解压原题 `workspace.zip`。

1. 运行 `python server.py`，打开 [本地控制台](http://127.0.0.1:8786/?game=dungeon)。点「用自己的程序和陪练打」试跑示例。
2. 网页可直接填入上面生成的程序目录。若想按节目原题练习，可另行解压 `games/ai-dungeon/workspace.zip`，完成后改填其中的 `workspace/submission/`。
3. 在根目录运行下列命令，或在控制台开始对战。只运行可信的 Python 代码。

```sh
python -m arena.public_match --game dungeon --bot games/ai-dungeon/workspace/my-bot --opponents baseline --games 1 --seed 42
```

选手包内置首期 v0.11 三兵种裁判、Strong 基准和离线回放。正式选手需从完整的 AI Arena 仓库加载。本地结果保存在 output 下。
