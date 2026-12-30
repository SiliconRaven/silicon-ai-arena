# 基地攻防 · 单游戏离线包

本包只包含基地攻防的本地裁判、陪练、3D 回放台和测评工作区 `workspace.zip`（不含其他游戏与节目正式选手，正式选手需在完整的 AI Arena 仓库中加载）。

## 先打一组

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play siege
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（无需 Docker）

运行下面一行，把包内附带的工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play siege --prepare ../my-siege
```

让编程 AI **只打开**新解压出的 `my-siege/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md`、`README.md` 和 `RULES.md`，按原题写出可参赛的程序库和三张图的基地，放进 `submission/`。这是离线练习，跳过需要主办方服务的计时、官方练习（`practice.py`）、问题报告和交卷步骤。用 `play.py` 试打，用 `check.py` 检查。然后照 `examples/deploys/` 的格式，给每张图写一份派兵方案 `submission/deploys/<地图>.json`。

写好后在解压根目录试打陪练：

```sh
python -m arena.play siege --bot ../my-siege/workspace/submission
```

缺基地或派兵方案时，会用起步方案补上并打印提示。

## 网页控制台与命令行试打

如果不想另开目录，也可以直接改包内 `games/ai-siege/workspace/my-bot/`（配合 `games/ai-siege/prompts/PROMPT.md` 快捷练习）。

建议使用 GCC 11 或更高版本。Windows 使用 MinGW-w64，把编译器的 bin 目录加入 PATH，项目所在目录建议使用英文路径。

1. Windows 双击 `start.cmd` 或运行 `py -3 server.py`。Linux / macOS / WSL 运行 `python3 server.py`。
2. 打开 <http://127.0.0.1:8786/?game=siege>，点击「用自己的程序和陪练打」，再点「开始对战」。首次编译需要一点时间。完成后可点「观看 3D 回放」。
3. 阅读 `games/ai-siege/workspace/RULES.md`，修改 `games/ai-siege/workspace/my-bot/` 里的 `bot.cpp`、`bases/` 和 `deploys/`。原始模板保存在 `workspace/baseline/`。示例对局和模型展柜见 <http://127.0.0.1:8786/siege-replay/viewer.html>。

也可以在解压根目录直接试打。Linux / macOS / WSL 将 `py -3` 换为 `python3`。

```powershell
py -3 -m arena.public_match --game siege --bot games/ai-siege/workspace/my-bot --opponents marshal --map all --games 6
```

陪练可选 `starter`、`skyhammer`、`marshal`、`bulwark`，每次选一位。每张图连打两局，第二局换边。把 `all` 换为 `outpost`、`fork` 或 `summits` 可以专练一张图。回放和批次汇总保存在 `output/`。

选手包只带模板和陪练。计算和 3D 回放均在本地完成，不需要账号、密钥或联网。请只运行信任的源码，本地模式没有沙箱。软件许可见根目录 `LICENSE` 和游戏目录 `assets/CREDITS.md`。
