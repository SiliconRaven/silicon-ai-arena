# 推车护送（ai-escort）· 单游戏离线包

本包只包含推车护送的本地裁判、陪练、3D 回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play escort
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play escort --prepare ../my-escort
```

让编程 AI **只打开**新解压出的 `my-escort/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，按原题修改工作区根目录的 `bot.cpp` 写出可参赛的 C++17 程序；本次是本地离线运行，跳过需要主办方服务的开场白、队伍邮箱、线上会议、线上交卷、倒计时和 Docker 步骤，用 `bench.cpp` 完成本地编译和压测后告诉我最终目录是当前工作区根目录。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式战队）：

```sh
python -m arena.play escort --bot ../my-escort/workspace
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-escort/workspace` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-escort/workspace/my-bot/`（配合 `games/ai-escort/prompts/PROMPT.md` 快捷练习；原始队长和队员提示词见同目录 `EP1_ORIGINAL_CAPTAIN.md` 与 `EP1_ORIGINAL_MEMBER.md`）。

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

写好后可把交卷目录（如 `../my-escort/workspace` 或包内的 `games/ai-escort/workspace/my-bot/`）带回完整仓库，在 AI Escort 里任意安排到 12 个席位中，与视频里的 12 位正式选手自由组队或对战。

程序在本机以当前用户权限运行。仅运行你信任的代码。
