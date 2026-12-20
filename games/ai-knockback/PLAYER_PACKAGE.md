# 击退擂台（ai-knockback）· 本地选手包

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端。需要 Python 3.10+ 和支持 C++17 的 g++。示例直接和陪练打一局，无需 Docker 或模型账号。

```sh
python -m arena.play knockback
```

## 交给 AI

想让自己的 AI 写策略？下面这行只在上一级创建游戏材料。若 `../my-bot` 已存在，请在这行和最后一行换用同一个新目录名。

```sh
python -m arena.play knockback --prepare ../my-bot
```

让编程 AI 只打开新生成的 `my-bot/`，发给它这句话。

> 读当前目录的 README.md 和 RULES.md，改进这名选手的 C++17 策略，尽量把对手撞下擂台。保留 `bot.cpp` 入口和 `include/`。只改这个目录，写好就停。我来试打，请勿安装软件、计时、跑比赛或交卷。

代码会以你的权限在本机运行。检查后回到原终端，只需这一行就能试打。

```sh
python -m arena.play knockback --bot ../my-bot
```

Windows 可用 `py -3`，Linux 可用 `python3` 代替 `python`。

## 进阶练习（可选）

下面的网页和命令默认使用包内的 `games/ai-knockback/workspace/my-bot/`。要用刚写的程序，请改填 `../my-bot` 的完整路径。若让 AI 直接在包内开发，可用 `games/ai-knockback/prompts/PROMPT.md`。单局试玩无需解压原题 `workspace.zip`。

## 环境与启动

Windows 需要 Python 3.10+ 和 MinGW-w64 g++（GCC 11 或更新版本），把编译器的 `bin` 加入 PATH。项目和编译缓存放在英文路径下。双击 `start.cmd` 启动网页，或在此目录的 PowerShell 中运行：

```powershell
.\start.cmd
```

Linux / WSL 需要 Python 3.10+ 和 g++（GCC 11 或更新版本），在此目录运行：

```bash
python3 server.py
```

打开 <http://127.0.0.1:8786>，默认使用 `games/ai-knockback/workspace/my-bot` 并选中三种陪练，可设置场数和种子。可以在启动命令后加 `--port 端口号`。

## 和陪练打两局

Windows：

```powershell
py -3 -m arena.public_match --bot games/ai-knockback/workspace/my-bot --opponents striker warden roamer --games 2 --seed 1
```

Linux / WSL：

```bash
python3 -m arena.public_match --bot games/ai-knockback/workspace/my-bot --opponents striker warden roamer --games 2 --seed 1
```

裁判会自动编译，在 `output/` 中保存逐局 JSON、可离线打开的 HTML 回放及 `summary.json`。每批开始时编译一次，编辑并保存程序后，在下一批对战中生效。

## 包含的文件

- `games/ai-knockback/workspace/my-bot/` 是你的工作文件夹。
- `games/ai-knockback/` 包含提示词、规则、基准示例、C++ 裁判和回放模板。
- `games/ai-knockback/native/include/` 包含 SDK 和可用于模拟的引擎头文件。
- `games/ai-knockback/workspace/practice/` 包含三种陪练。突击手 `striker` 主动近身，守卫 `warden` 防守内圈，游击手 `roamer` 游走投弹。

在控制台的「你的小人」里可以选择自己程序的回放形象。完成程序后，把整个 `games/ai-knockback/workspace/my-bot/` 文件夹放回完整的公开版项目，就可以挑战视频里的十位选手。

程序在本机以当前用户权限运行。仅运行你信任的代码。源码采用随包附带的 MIT 许可证。
