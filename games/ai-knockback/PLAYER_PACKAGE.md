# 击退擂台（ai-knockback）· 单游戏离线包

本包只包含击退擂台的本地裁判、陪练、离线回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play knockback
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play knockback --prepare ../my-knockback
```

让编程 AI **只打开**新解压出的 `my-knockback/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，从 `baseline/` 复制到 `submission/` 写出可参赛的 C++17 程序（保留 `bot.cpp` 和 `include/` 头文件）；本次是本地离线运行，跳过需要主办方服务的开场白、线上练习、线上交卷、倒计时和 Docker 步骤，完成本地编译测试后告诉我最终目录是 `submission/`。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式选手）：

```sh
python -m arena.play knockback --bot ../my-knockback/workspace/submission
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-knockback/workspace/submission` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-knockback/workspace/my-bot/`（配合 `games/ai-knockback/prompts/PROMPT.md` 快捷练习）。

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
py -3 -m arena.public_match --game knockback --bot games/ai-knockback/workspace/my-bot --opponents striker warden roamer --games 2 --seed 1
```

Linux / WSL：

```bash
python3 -m arena.public_match --game knockback --bot games/ai-knockback/workspace/my-bot --opponents striker warden roamer --games 2 --seed 1
```

裁判会自动编译，在 `output/` 中保存逐局 JSON、可离线打开的 HTML 回放及 `summary.json`。每批开始时编译一次，编辑并保存程序后，在下一批对战中生效。

## 包含的文件

- `games/ai-knockback/workspace/my-bot/` 是你的工作文件夹。
- `games/ai-knockback/` 包含提示词、规则、基准示例、C++ 裁判和回放模板。
- `games/ai-knockback/native/include/` 包含 SDK 和可用于模拟的引擎头文件。
- `games/ai-knockback/workspace/practice/` 包含三种陪练。突击手 `striker` 主动近身，守卫 `warden` 防守内圈，游击手 `roamer` 游走投弹。

在控制台的「你的小人」里可以选择自己程序的回放形象。完成程序后，把写好的交卷目录（如 `../my-knockback/workspace/submission` 或包内的 `games/ai-knockback/workspace/my-bot/`）带回完整的 AI Arena 仓库，就可以挑战视频里的十位选手。

程序在本机以当前用户权限运行。仅运行你信任的代码。源码采用随包附带的 MIT 许可证。
