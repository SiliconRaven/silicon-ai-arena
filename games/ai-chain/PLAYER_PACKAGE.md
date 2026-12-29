# AI 链球大战 · 单游戏离线包

本包只包含链球大战的本地裁判、陪练、3D 回放台和原版测评工作区 `workspace.zip`（不含其他游戏与节目正式选手；正式选手需在完整的 AI Arena 仓库中加载）。

## 先玩一局

在含 `arena/` 和 `server.py` 的解压根目录打开终端（需要 Python 3.10+ 与 C++17 `g++`，无需 Docker）：

```sh
python -m arena.play chain
```

Windows 可用 `py -3`，Linux / macOS 可用 `python3` 代替 `python`。

需要逐回合核验时，用 `python -m arena.play chain --audit` 运行，复制终端打印的命令即可只启动本地裁判重模拟。还可在核验命令末尾加 `--compare 第二局的JSON路径` 对比两份审计回放。请只核验可信文件。重新运行选手程序可能得到不同结果。

## 让你的 AI 写程序（使用原版测评工作区，无需 Docker）

运行下面一行，把包内附带的节目同款原版工作区 `workspace.zip` 解压到包外的新目录（已有同名路径请换名字）：

```sh
python -m arena.play chain --prepare ../my-chain
```

让编程 AI **只打开**新解压出的 `my-chain/workspace/`，发给它这句话：

> 先完整阅读 `PROMPT.md` 和 `RULES.md`，从 `starter/bot.cpp` 起步写出 C++17 参赛程序并交付到 `submission/bot.cpp`；本次是本地离线运行，跳过需要主办方服务的开场白、通信、线上交卷、倒计时和 Docker 步骤，完成本地编译检查后告诉我最终目录是 `submission/`。

写好后在解压根目录试打陪练（带回完整 AI Arena 仓库即可挑战视频里的正式选手）：

```sh
python -m arena.play chain --bot ../my-chain/workspace/submission
```

## 网页控制台与命令行试打

在网页控制台或命令行里填入上面的 `../my-chain/workspace/submission` 即可试打；如果不想另开目录，也可以直接改包内 `games/ai-chain/workspace/my-bot/`（配合 `games/ai-chain/prompts/PROMPT.md` 快捷练习）。

建议使用 GCC 11 或更高版本。Windows 使用 MinGW-w64，把编译器的 bin 目录加入 PATH，项目所在目录建议使用英文路径。

1. Windows 双击 `start.cmd` 或运行 `py -3 server.py`。Linux / WSL 运行 `python3 server.py`。
2. 打开 <http://127.0.0.1:8786/?game=chain>，点击「用自己的程序和陪练打」，再点「开始对战」。首次编译需要一点时间。完成后可点「观看 3D 回放」。
3. 阅读 `games/ai-chain/workspace/RULES.md`，修改 `games/ai-chain/workspace/my-bot/bot.cpp` 里的 `decide`。想让 AI 代写时，把 `games/ai-chain/prompts/PROMPT.md` 交给编程工具。原始模板保存在 `workspace/baseline/`。
4. 将写好的交卷目录（如 `../my-chain/workspace/submission` 或包内的 `games/ai-chain/workspace/my-bot/`）带回完整仓库，在网页的「你的程序文件夹」填入其路径即可挑战第一期与番外正式选手。

也可以在解压根目录直接试打。Linux / WSL 将 `py -3` 换为 `python3`。

```powershell
py -3 -m arena.public_match --game chain --bot games/ai-chain/workspace/my-bot --opponents brawler anchor whipmaster --map all --games 8 --seed 42
```

可选 `starter`、`brawler`、`anchor`、`whipmaster`。包含自己的程序时再选 1–3 个不同的陪练。把 `all` 换为 `lake_isles` 可以专练湖心群岛，全部地图见规则第 3.1 节。回放和批次汇总保存在 `output/`。

选手包只带模板和陪练。计算和 3D 回放均在本地完成，不需要账号、密钥或联网。请只运行信任的源码，本地模式没有沙箱。软件许可见根目录 `LICENSE` 和游戏目录 `assets/CREDITS.md`。
