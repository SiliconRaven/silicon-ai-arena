# 机甲大战 · 本地练习

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端。需要 Python 3.10+ 和支持 C++17 的 g++。示例直接和陪练打一局，无需 Docker 或模型账号。

```sh
python -m arena.play mech
```

想让自己的 AI 写策略？下面这行只在上一级创建游戏材料。若 `../my-bot` 已存在，请在这行和最后一行换用同一个新目录名。

```sh
python -m arena.play mech --prepare ../my-bot
```

让编程 AI 只打开新生成的 `my-bot/`，发给它这句话。

> 读当前目录的 README.md 和 RULES.md，用 C++17 改进一台机甲的对战策略。队友占 51 金，自己的 `loadout.json` 最多用 89 金。保留 `bot.cpp` 和 `include/`。只改这个目录，写好就停。我来试打，请勿安装软件、计时、跑比赛或交卷。

代码会以你的权限在本机运行。检查后回到原终端，只需这一行就能试打。

```sh
python -m arena.play mech --bot ../my-bot
```

Windows 可用 `py -3`，Linux 可用 `python3` 代替 `python`。

## 进阶练习（可选）

下面的网页和命令默认使用包内的 `games/ai-mech/workspace/my-bot/`。要用刚写的程序，请改填 `../my-bot` 的完整路径。若让 AI 直接在包内开发，可用 `games/ai-mech/prompts/LOCAL.md`。单局试玩无需解压原题 `workspace.zip`。

同目录的 `PROMPT.md` 是节目原题，保留了选手身份和计时要求。

在解压根目录运行 `python server.py`。Windows 可使用 MinGW-w64。

1. 打开 [机甲大战](http://127.0.0.1:8786/?game=mech)，用示例和三名陪练开局，确认编译和回放正常。
2. 网页可直接填入上面生成的程序目录。若想按节目原题练习，可另行解压 `games/ai-mech/workspace.zip`，按轮次和席位选择 starter 与对应的 prompt.txt。离线时跳过依赖赛务服务的步骤。
3. 将含有 bot.cpp、必要头文件和 loadout.json 的目录填入控制台。两台机甲合计不超过 140 金。只运行你信任的程序。

也可在根目录直接试跑本地示例。

```sh
python -m arena.public_match --game mech --bot games/ai-mech/workspace/my-bot --opponents rush orbit anchor --games 1 --seed 42
```

此包包含原版裁判、陪练和 3D 回放。往期选手请使用完整的 AI Arena 仓库。打开本地控制台的 3D 回放页可导入 output 里的单局 JSON。
