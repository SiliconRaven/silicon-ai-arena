# 元素反应乱斗 · 单游戏离线包

本包只包含元素反应乱斗的本地裁判、陪练、3D 回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play element
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play element --prepare ../my-element
```

让编程 AI **只打开**新解压出的 `my-element/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，按原题修改工作区根目录的 `bot.cpp`，写出可参赛的 C++17 程序；本次是本地离线运行，跳过需要主办方服务的计时、官方练习（`practice.py`）、线上交卷和 Docker 步骤，完成本地编译检查后告诉我最终目录是当前工作区根目录。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式选手）：

```sh
python -m arena.play element --bot ../my-element/workspace
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-element/workspace` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-element/workspace/my-bot/`（配合 `games/ai-element/prompts/PROMPT.md` 快捷练习）。

建议使用 GCC 11 或更高版本。Windows 使用 MinGW-w64，把编译器的 bin 目录加入 PATH，项目所在目录建议使用英文路径。

1. Windows 双击 `start.cmd` 或运行 `py -3 server.py`。Linux / macOS / WSL 运行 `python3 server.py`。
2. 打开 <http://127.0.0.1:8786/?game=element>，点击「用自己的程序和陪练打」，再点「开始对战」。首次编译需要一点时间。完成后可点「观看 3D 回放」。
3. 阅读 `games/ai-element/workspace/RULES.md`，修改 `games/ai-element/workspace/my-bot/bot.cpp` 里的 `decide`。原始模板保存在 `workspace/baseline/`。招式演示见 <http://127.0.0.1:8786/element-replay/skills.html>。
4. 将写好的交卷目录带回完整仓库，在网页的「你的程序文件夹」填入其路径即可挑战两轮正式选手。

也可以在解压根目录直接试打。Linux / macOS / WSL 将 `py -3` 换为 `python3`。

```powershell
py -3 -m arena.public_match --game element --bot games/ai-element/workspace/my-bot --opponents pyro storm sage --map all --games 6 --seed 42
```

可选 `starter`、`pyro`、`storm`、`sage`。包含自己的程序时再选 1–4 个不同的陪练。把 `all` 换为 `meadow`、`skyisles`、`astral`、`frost`、`ember` 或 `spire` 可以专练一张图。回放和批次汇总保存在 `output/`。

选手包只带模板和陪练。计算和 3D 回放均在本地完成，不需要账号、密钥或联网。请只运行信任的源码，本地模式没有沙箱。软件许可见根目录 `LICENSE` 和游戏目录 `assets/CREDITS.md`。
