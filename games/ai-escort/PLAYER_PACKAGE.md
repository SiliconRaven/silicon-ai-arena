# 推车护送（ai-escort）· 本地选手包

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端。需要 Python 3.10+ 和支持 C++17 的 g++。示例直接和陪练打一局，无需 Docker 或模型账号。

```sh
python -m arena.play escort
```

## 交给 AI

想让自己的 AI 写策略？下面这行只在上一级创建游戏材料。若 `../my-bot` 已存在，请在这行和最后一行换用同一个新目录名。

```sh
python -m arena.play escort --prepare ../my-bot
```

让编程 AI 只打开新生成的 `my-bot/`，发给它这句话。

> 读当前目录的 README.md 和 RULES.md，用 C++17 改进 `bot.cpp` 的 `decide_self`。四名弓手共用这个程序，请按席位分工护送和抢电池。只改这个目录，写好就停。我来试打，请勿安装软件、计时、跑比赛或交卷。

代码会以你的权限在本机运行。检查后回到原终端，只需这一行就能试打。

```sh
python -m arena.play escort --bot ../my-bot
```

Windows 可用 `py -3`，Linux 可用 `python3` 代替 `python`。

## 进阶练习（可选）

下面的网页和命令默认使用包内的 `games/ai-escort/workspace/my-bot/`。要用刚写的程序，请改填 `../my-bot` 的完整路径。若让 AI 直接在包内开发，可用 `games/ai-escort/prompts/PROMPT.md`。单局试玩无需解压原题 `workspace.zip`。原始队长和队员提示词见 `games/ai-escort/prompts/` 下的 `EP1_ORIGINAL_CAPTAIN.md` 和 `EP1_ORIGINAL_MEMBER.md`。

## 启动

Windows 需要 Python 3.10+ 和加入 PATH 的 MinGW-w64 g++（GCC 11 或更新版本）。把项目放在英文路径下，双击 `start.cmd`。

Linux / WSL 需要 Python 3.10+ 和 g++（GCC 11 或更新版本）。在解压目录运行 `python3 server.py`。

打开 <http://127.0.0.1:8786>，选择 **AI Escort · 4v4v4 滑步弓**，即可自由搭配三支队伍共 12 个席位（任意放入你的程序和 5 档内置陪练）、选择地图并在线观看 3D 回放。

也可以直接在终端试打：

```powershell
# 用你的程序打 1 号位队长 + 3 名二档陪练，对阵 3 档队与 4 档队
py -3 -m arena.public_match --game escort --bot games/ai-escort/workspace/my-bot --team0 self,tier2_mid,tier2_mid,tier2_mid --team1 tier3_strong --team2 tier4_master --map vortex --games 2 --seed 42

# 4 个席位全用你的程序，6 图轮换对阵双 4 档大师队
py -3 -m arena.public_match --game escort --bot games/ai-escort/workspace/my-bot --team0 self,self,self,self --team1 tier4_master --team2 tier4_master --map all --games 6 --seed 1
```

Linux / WSL 将 `py -3` 换成 `python3`。对局汇总与回放 JSON 保存在 `output/`。

也可以用和正式赛选手完全一样的 `bench.cpp` 做高速本地压测（在 `games/ai-escort/` 目录执行，Linux / WSL 去掉 `-static` 与 `.exe`）：

```powershell
cd games/ai-escort
g++ -O2 -std=c++17 -fno-fast-math -ffp-contract=off -static -I. -Iworkspace/my-bot workspace/bench.cpp -o ../../output/escort-bench.exe
..\..\output\escort-bench.exe --slot 0 --teammates tier2_mid --suite --vs tier2_mid,tier3_strong --seed 42
```

## 目录说明

- `games/ai-escort/workspace/my-bot/bot.cpp`：你的工作文件。编辑保存后，下批对战自动重新编译。
- `games/ai-escort/workspace/RULES.md`：与正式赛一致的完整规则与字段说明。
- `games/ai-escort/workspace/bench.cpp`：与正式赛一致的 C++ 本地压测器。
- `games/ai-escort/workspace/baseline/bot.cpp`：初始起手模板备份。
- `games/ai-escort/game/`：全部数值表 `rules.json` 与 6 张地图 `maps.json`。
- `games/ai-escort/native/`：C++17 引擎、裁判、席位进程壳以及 5 档内置陪练（`starter`、`tier1_weak`、`tier2_mid`、`tier3_strong`、`tier4_master`）。
- `games/ai-escort/prompts/`：本地开发提示词与 EP1 原版比赛提示词。
- `games/ai-escort/replay/`：纯程序化建模的 3D 回放器。

写好后可把整个 `games/ai-escort/workspace/my-bot/` 文件夹带回完整仓库，在 AI Escort 里任意安排到 12 个席位中，与视频里的 12 位正式选手自由组队或对战。

程序在本机以当前用户权限运行。仅运行你信任的代码。
