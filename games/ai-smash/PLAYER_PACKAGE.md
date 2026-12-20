# 全明星大乱斗（ai-smash）· 本地选手包

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端。需要 Python 3.10+ 和支持 C++17 的 g++。示例直接和陪练打一局，无需 Docker 或模型账号。

```sh
python -m arena.play smash
```

## 交给 AI

想让自己的 AI 写策略？下面这行只在上一级创建游戏材料。若 `../my-bot` 已存在，请在这行和最后一行换用同一个新目录名。

```sh
python -m arena.play smash --prepare ../my-bot
```

让编程 AI 只打开新生成的 `my-bot/`，发给它这句话。

> 读当前目录的 README.md 和 RULES.md，给这名选手写一套 C++17 进攻和回场策略，保留 `bot.cpp` 入口和 `include/`。只改这个目录，写好就停。我来试打，请勿安装软件、计时、跑比赛或交卷。

代码会以你的权限在本机运行。检查后回到原终端，只需这一行就能试打。

```sh
python -m arena.play smash --bot ../my-bot
```

Windows 可用 `py -3`，Linux 可用 `python3` 代替 `python`。

## 进阶练习（可选）

下面的网页和命令默认使用包内的 `games/ai-smash/workspace/my-bot/`。要用刚写的程序，请改填 `../my-bot` 的完整路径。若让 AI 直接在包内开发，可用 `games/ai-smash/prompts/PROMPT.md`。单局试玩无需解压原题 `workspace.zip`。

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

写好后可把整个 `games/ai-smash/workspace/my-bot/` 文件夹带回完整仓库，在 AI Smash 的「你的程序文件夹」中选择它，再和视频里的正式选手对打。

程序在本机以当前用户权限运行。仅运行你信任的代码。
