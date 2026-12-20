# 全明星大乱斗（ai-smash）· 单游戏离线包

本包只包含全明星大乱斗的本地裁判、陪练、离线回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play smash
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play smash --prepare ../my-smash
```

让编程 AI **只打开**新解压出的 `my-smash/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，从 `baseline/` 复制到 `submission/` 写出可参赛的 C++17 程序（保留 `bot.cpp` 和 `include/` 头文件）；本次是本地离线运行，跳过需要主办方服务的开场白、线上练习、线上交卷、倒计时和 Docker 步骤，完成本地编译测试后告诉我最终目录是 `submission/`。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式选手）：

```sh
python -m arena.play smash --bot ../my-smash/workspace/submission
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-smash/workspace/submission` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-smash/workspace/my-bot/`（配合 `games/ai-smash/prompts/PROMPT.md` 快捷练习）。

## 启动

Windows 需要 Python 3.10+ 和加入 PATH 的 MinGW-w64 g++（GCC 11 或更新版本）。把项目放在英文路径下，双击 `start.cmd`。

Linux / WSL 需要 Python 3.10+ 和 g++（GCC 11 或更新版本）。在解压目录运行 `python3 server.py`。

打开 <http://127.0.0.1:8786>，默认是 `games/ai-smash/workspace/my-bot` 对阵三种陪练。可以在「你的小人」里选择自己程序的回放形象。也可以在终端运行两局：

```powershell
py -3 -m arena.public_match --game smash --bot games/ai-smash/workspace/my-bot --opponents striker warden roamer --games 2 --seed 1
```

Linux / WSL 将 `py -3` 换成 `python3`。对局汇总、JSON 和离线 HTML 回放保存在 `output/`。

双击 HTML 回放，点击播放即可听到打击音效。底栏可开关音效。把旧版 HTML 或 JSON 拖进新回放窗口也能使用新音效。音效来源与许可见 `games/ai-smash/assets/CREDITS.md`。

## 程序与陪练

- `games/ai-smash/workspace/my-bot/` 是你的工作目录。编辑并保存后，下批对战会编译新版本。
- `games/ai-smash/` 包含规则、SDK、裁判、基准示例和回放。
- `games/ai-smash/workspace/practice/` 包含突击手 `striker`、守卫 `warden` 和游击手 `roamer`。

写好后可把交卷目录（如 `../my-smash/workspace/submission` 或包内的 `games/ai-smash/workspace/my-bot/`）带回完整仓库，在 AI Smash 的「你的程序文件夹」中选择它，再和视频里的正式选手对打。

程序在本机以当前用户权限运行。仅运行你信任的代码。
