# AI Arena · 本地对战、自测与赛事档案

这里收录节目里 **8 款可在本地运行的 AI 编程对战游戏**（含正式赛选手源码、陪练、裁判与回放台）和它们的**完整正式成绩档案**。

我的 [B 站空间](https://space.bilibili.com/3691002512541717)

**想知道改完程序有没有进步？** [按游戏查报告](analysis/README.md#按游戏查报告)，每款都有代码迭代与练习、赛中故障、赛程与成绩三页。也可以直接看[同条件改版对比和读表说明](analysis/README.md#改代码有多少次提分)。在线阅读即可。

## 先选一条路线

| 路线 | 你想做什么 | 入口 | 需要什么 |
|---|---|---|---|
| **路线 1 · 轻松玩与本地对打**（推荐） | 看视频里的 AI 互殴，或让自己的编程 AI 写个程序和视频选手对打试试 | [往下看](#自己玩让-ai-写程序和视频选手对打) | 本机 Python 3.10+（除机器人小队外还需 C++17 `g++`）；**无需 Docker、无需额外配账号** |
| **路线 2 · 查榜与复算** | 查成绩、逐局比分、选手写代码的用量和费用，或离线复算 337,258 局正式成绩 | [八款游戏成绩总览](results/README.md) · [Token 用量与 API 折合费用](results/effort.md) · [复算与重跑指南](REPRODUCE.md) | 在线查表无需下载，离线核对只需 Python 3.10+ |
| **路线 3 · 限时、组队与批量赛** | 在路线 1 的同一个工作区上，按节目方式加开倒计时、多模型组队通信或万局循环赛 | [限时、组队与批量赛](CHALLENGE.md) | 仍使用同一个 `workspace.zip`，**无需 Docker** |
| **路线 4 · 硬核复刻**（可选） | 还原当时选手写代码用的历史编程 CLI 版本，或在 Docker 容器里隔离跑对局 | [按轮次复刻编程工具](coding/README.md) · [Docker 隔离陪练](selftest/README.md) | 需要 Docker（重跑编程 Agent 时还需自备对应模型账号与额度） |

**节目里的做题规则**要求选手独立完成自己席位的程序，禁止上网查资料或调用子代理。组队赛允许和指定队友沟通。从推车护送起，部分编程工具调大了上下文窗口或自动压缩阈值。想比较各期结果，可以查[正式做题时的限制和例外](coding/README.md#正式做题时的限制)。在本地随手玩一局可以直接跳过这些设置。

---

## 自己玩：让 AI 写程序和视频选手对打

### 1. 先跑一局看看（看 AI 互殴 / 熟悉界面）

[下载完整仓库 ZIP](https://github.com/SiliconRaven/silicon-ai-arena/archive/refs/heads/main.zip) 并解压，或[用 Git 克隆仓库](REPRODUCE.md#下载完整仓库)。在能看到 `server.py` 的仓库根目录打开终端。

- **网页点选（最直观，推荐）**：运行下面一行，浏览器打开 <http://127.0.0.1:8786>，直接选择游戏、勾选视频里的选手或陪练，点「开始对战」即可观看回放。
  ```sh
  python server.py
  ```
- **命令行秒跑一局**（机器人小队纯 Python，无需 C++ 编译器）：
  ```sh
  python -m arena.play dungeon
  ```
  结束后按终端提示打开 `0001.html` 看回放。Windows 如无 `python` 可用 `py -3`，Linux / macOS 可用 `python3`。

| 游戏与专属指南 | 命令 ID | 原版测评工作区（唯一工作区包） | 本地运行需要 | 回放方式 |
|---|---|---|---|---|
| [机器人小队](games/ai-dungeon/README.md) | `dungeon` | [workspace.zip](games/ai-dungeon/workspace.zip) | 仅 Python 3.10+ | 离线 HTML（双击 `0001.html`） |
| [链球大战](games/ai-chain/README.md) | `chain` | [workspace.zip](games/ai-chain/workspace.zip) | Python 3.10+ 与 C++17 `g++` | 3D 回放（开 `server.py` 观看） |
| [击退擂台](games/ai-knockback/README.md) | `knockback` | [workspace.zip](games/ai-knockback/workspace.zip) | 同上 | 离线 HTML（双击 `0001.html`） |
| [全明星大乱斗](games/ai-smash/README.md) | `smash` | [workspace.zip](games/ai-smash/workspace.zip) | 同上 | 离线 HTML（双击 `0001.html`） |
| [推车护送](games/ai-escort/README.md) | `escort` | [workspace.zip](games/ai-escort/workspace.zip) | 同上 | 3D 回放（开 `server.py` 观看） |
| [机甲大战](games/ai-mech/README.md) | `mech` | [workspace.zip](games/ai-mech/workspace.zip) | 同上 | 3D 回放（开 `server.py` 观看） |
| [元素反应乱斗](games/ai-element/README.md) | `element` | [workspace.zip](games/ai-element/workspace.zip) | 同上 | 3D 回放（开 `server.py` 观看） |
| [元素反应乱斗 · 团队赛](games/ai-element-teams/README.md) | `element-teams` | [workspace.zip](games/ai-element-teams/workspace.zip) | 同上 | 3D 回放（开 `server.py` 观看） |
| [基地攻防](games/ai-siege/README.md) | `siege` | [workspace.zip](games/ai-siege/workspace.zip) | 同上 | 3D 回放（开 `server.py` 观看） |

> 表格里的 `workspace.zip` 在 GitHub 上点开后请点击页面右上角的 **Download / Raw** 下载；已有完整仓库时，直接用下面的 `--prepare` 命令一键解压更方便。

### 2. 让自己的 AI 写程序，直接挑战视频里的选手（无需 Docker）

**每款游戏只保留一份原版测评工作区 `workspace.zip`**（元素反应乱斗团队赛另有一份决赛前改程序用的 `workspace-final.zip`），与节目测评时发给各模型 Agent 的工作区内容完全一致（原版 `PROMPT.md`、`RULES.md`、起步程序与本地校验工具）。基地攻防换过对局运行器，改动见它的[指南](games/ai-siege/README.md#1-让你的-ai-写参赛程序)。平时只想在本地让自己的 AI 写个程序和视频选手打着玩，**直接在本机跑就行，不用装 Docker、不用配倒计时、也不用启动线上赛务服务**。

1. **把工作区解压到仓库外面**（以机器人小队 `dungeon` 为例，其他游戏替换为上表 ID；目标目录须为新路径）：
   ```sh
   python -m arena.play dungeon --prepare ../my-dungeon
   ```
   终端会打印「要交给 AI 的目录」和「写完后的交卷目录」。如果还没有下载完整仓库，也可以先单独下载上表的 `workspace.zip` 解压交给 AI，写完代码再下完整仓库来对打。
2. **只把解压出的 `workspace/` 目录交给你的编程 AI**（机甲大战打开 `workspace/round-1/`，以便同时读取 `starter/` 与 `prompts/`；**不要把包含 `entrants/` 其他选手源码的整个仓库交给 AI**），把下面这段话发给它：

   > 请先读这个目录里的 `PROMPT.md` 和 `RULES.md`（机甲大战请读 `starter/README.md`、`starter/RULES.md` 和 `prompts/队名/seat-0/prompt.txt`，并在 `starter/` 内开发；基地攻防除了程序还要写基地和派兵方案），在本机直接写出可参赛的程序并放到对应交卷目录。本次是本地试打，跳过需要主办方服务的开场白、队内邮箱、线上会议、线上练习、线上交卷以及倒计时和 Docker 步骤。完成后告诉我改了什么、本地检查结果和最终交卷目录。

3. **拿 AI 写好的交卷目录上场对打**：
   - **先跟内置陪练跑一局验货**：
     ```sh
     python -m arena.play dungeon --bot ../my-dungeon/workspace/submission
     ```
   - **和视频里的正式选手对打**：在仓库根目录运行 `python server.py`，打开 <http://127.0.0.1:8786>，勾选「加入自己的程序」，填入下面的交卷目录，再勾选想挑战的视频选手点击「开始对战」即可。组队游戏按队伍或席位选人（或使用 [八款游戏的单局命令行](REPRODUCE.md#八款游戏的单局命令)）。

| 游戏 | 只交给 AI 打开的目录 | 写完后填给 `--bot` / 网页控制台的交卷目录 |
|---|---|---|
| 机器人小队 (`dungeon`) | `解压目录/workspace/` | `解压目录/workspace/submission/`（含 `squad.json` 和 `.py`） |
| 链球大战 (`chain`) | `解压目录/workspace/` | `解压目录/workspace/submission/`（含 `bot.cpp`） |
| 击退擂台 (`knockback`) | `解压目录/workspace/` | `解压目录/workspace/submission/`（含 `bot.cpp`） |
| 全明星大乱斗 (`smash`) | `解压目录/workspace/` | `解压目录/workspace/submission/`（含 `bot.cpp`） |
| 推车护送 (`escort`) | `解压目录/workspace/` | `解压目录/workspace/`（根目录含 `bot.cpp`） |
| 机甲大战 (`mech`) | `解压目录/workspace/round-1/`（代码在 `starter/` 内） | `解压目录/workspace/round-1/starter/submission/`（含 `bot.cpp` 与 `loadout.json`） |
| 元素反应乱斗 (`element`) | `解压目录/workspace/` | `解压目录/workspace/`（根目录含 `bot.cpp`） |
| 元素反应乱斗 · 团队赛 (`element-teams`) | `解压目录/workspace/` | `解压目录/workspace/`（根目录含 `bot.cpp`，可另加 `bot2.cpp`、`bot3.cpp` 和阵型 `formation.json`） |
| 基地攻防 (`siege`) | `解压目录/workspace/` | `解压目录/workspace/submission/`（含 `bot.cpp`、`bases/<地图>.json` 和 `deploys/`） |

---

## 只想本地写程序对打 vs 硬核复刻整个做题过程

两边**用的是同一份 `workspace.zip`**，差别只在于要不要开启后面的附加条件：

| 项目 | 只想让 AI 写程序和视频选手对打试试 | 硬核复刻节目里的整个做题过程 |
|---|---|---|
| 测评工作区 (`workspace.zip`) | **需要**（本地解压，只给 AI 看 `workspace/`） | **需要**（同一份 `workspace.zip`） |
| 本机 Python 3.10+（+ C++ 游戏需 `g++`） | **需要**（用于编译、跑比赛与看回放） | **需要** |
| 跳过线上开场白 / 赛务邮箱 / 线上交卷 | 直接跳过即可 | 推车、机甲和元素团队赛如需还原队内沟通，改用本地 `arena.team_hub` |
| 限时倒计时（`clock.py`） | **不需要**（随写随测） | 按需开启，详见 [CHALLENGE.md](CHALLENGE.md#怎么像节目一样限时倒计时--修改时长) |
| 多模型组队沟通联调（机甲 2 人 / 元素团队赛 3 人 / 推车 4 人） | **不需要**（一个 AI 也能写完） | 按需开启 `arena.team_hub`，详见 [CHALLENGE.md](CHALLENGE.md#多模型组队沟通与联调机甲-2-人--元素团队赛-3-人--推车-4-人组队) |
| 万局全组合循环赛（`arena.tournament`） | **不需要**（单局或几局就够看） | 按需运行，详见 [CHALLENGE.md](CHALLENGE.md#自己安排批量赛arenatournament) |
| 外网、子代理和上下文设置 | 按自己的习惯即可 | 对照[当期运行条件](coding/README.md#正式做题时的限制)单独配置，构建镜像不会自动启用限制 |
| 还原当时选手的编程 CLI 版本与模型配置 | **不需要**（直接用你手头常用的编程 AI） | 需要 Docker + 自己的对应模型账号，详见 [coding/README.md](coding/README.md) |
| Docker 容器隔离运行对局 | **不需要**（本机直接跑即可） | 可选，详见 [selftest/README.md](selftest/README.md) |

---

## 本地环境准备与网页控制台

### Windows x64

仅运行机器人小队时，只需 Python 3.10+。运行其他七款 C++17 游戏还需要 MinGW-w64 的 `g++`（GCC 11 或更新版本；本版用 [w64devkit 2.11.0](https://github.com/skeeto/w64devkit/releases/tag/v2.11.0) 随附的 GCC 16.2 验证）。建议把工具链和仓库都放在英文路径下（例如 `C:\w64devkit` 和 `C:\arena`）；你自己的交卷目录内源码与头文件请使用 ASCII 文件名。

在仓库根目录打开 PowerShell，将编译器加入当前终端 PATH 并启动控制台：

```powershell
$env:Path = "C:\w64devkit\bin;$env:Path"
.\start.cmd
```

如果 `g++` 已加入系统 `PATH`，直接双击 `start.cmd` 即可。保留启动窗口以查看运行状态。

### Linux / WSL

安装 Python 3.10+，运行其他七款游戏另需支持 C++17 的 `g++`（GCC 11 或更新版本）。在仓库根目录运行：

```bash
python3 server.py
```

### 网页控制台使用说明

打开 <http://127.0.0.1:8786>（可用 `--port 端口号` 更换端口），选择游戏、选手与场数（1–100000）及起始种子，点击「开始对战」：

- **回放查看**：击退擂台、全明星大乱斗、机器人小队生成可离线打开的 HTML；链球大战、推车护送、机甲大战、元素反应乱斗、基地攻防生成 JSON，保持控制台运行即可直接点开 3D 回放。
- **单游戏离线包**：控制台里的「下载单游戏离线包」（对应 `python -m arena.package`）只打包当前这一款游戏的本地裁判、陪练、回放台和 `workspace.zip`，不含其他游戏和正式选手源码，适合单独发给朋友试玩这一款。
- **运行与安全**：本地模式直接在你的系统权限下编译和运行选手程序，无容器隔离，请只运行可信源码；服务仅监听 `127.0.0.1`。对局回放、`summary.json`、批量赛榜单与编译缓存都落在 `output/`，可随时删除，不纳入 Git。

---

## 目录结构

- [REPRODUCE.md](REPRODUCE.md)：查榜、离线复算 8 款游戏正式成绩、重跑链球历史局与单局命令
- [CHALLENGE.md](CHALLENGE.md)：限时倒计时、多模型组队枢纽（`team_hub`）与万局循环赛（`tournament`）
- [results/](results/README.md)：八款游戏正式成绩、逐局 `.jsonl.gz` 数据与统计口径
- [analysis/](analysis/README.md) 按游戏收录练习、故障和赛程分析。查数据或复算时，从[文件清单与字段说明](analysis/DATA_SCHEMA.md)进入。
- [coding/](coding/README.md)：按轮次查选手历史编程工具、模型版本与 Docker 构建配方（含 [豆包版本记录](selftest/SEED_EVOLVING.md)）
- [selftest/](selftest/README.md)：可选的 Docker 隔离陪练与公开自测包导出
- `games/ai-dungeon/`：机器人小队（首期三兵种裁判、Python 交卷、测评工作区与离线回放）
- `games/ai-chain/`：链球大战（八张地图、正片与番外选手、陪练、裁判、测评工作区与 3D 回放）
- `games/ai-knockback/`：击退擂台（规则、陪练、正式选手、裁判、测评工作区与离线回放）
- `games/ai-smash/`：全明星大乱斗（规则、陪练、正式选手、裁判、测评工作区与离线回放）
- `games/ai-escort/`：推车护送（规则、压测器、正式战队、陪练、引擎、测评工作区与 3D 回放）
- `games/ai-mech/`：机甲大战（机甲裁判、64 席配装、测评工作区与 3D 回放）
- `games/ai-element/`：元素反应乱斗单人赛（六张地图、两轮正式选手、陪练、裁判、测评工作区、3D 回放与招式图鉴）
- `games/ai-element-teams/`：元素反应乱斗团队赛（七张地图、淘汰赛四支队伍和决赛两支队伍的程序与阵型、陪练、裁判、测评工作区、3D 回放与招式图鉴）
- `arena/`：八款游戏共用的编译、试玩（`play.py`）、单阵容对战（`public_match.py`）、批量循环赛（`tournament.py`）、本地组队枢纽（`team_hub.py`）、成绩复算（`verify_results.py`）与单游戏离线包打包（`package.py`）
- `server.py`、`index.html`、`start.cmd`：本地网页控制台入口
- `output/`：运行结果、回放与编译缓存（不纳入 Git）

## 许可证与美术署名

- **仓库源代码**：采用 [MIT 许可证](LICENSE)。
- **自制角色立绘和表情**：[Fable、Sonnet、Sol、Helium、Step、Muse 的 6 张立绘和 90 张表情](arts/README.md)采用[美术目录的 MIT 许可证](arts/LICENSE.md)。使用时请署名「硅鸦」并附上[本仓库链接](https://github.com/SiliconRaven/silicon-ai-arena)。
- **场景与特效**：全明星大乱斗的场景和特效图采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/deed.zh-hans)，不含任何角色。
- **游戏内的头像和 Q 版小人（全部不可商用）**：`games/` 下的同名角色也适用本条。角色原画大多来自 B 站 UP 主 **ZipZipPipe**，头像裁自立绘，小人由仓库作者参考原画用 AI 重新生成或改作，使用时须署名 ZipZipPipe，仅限非商业用途。豆包参考官方形象生成，同样不可商用。清单见 [击退擂台](games/ai-knockback/assets/CREDITS.md)、[全明星大乱斗](games/ai-smash/assets/CREDITS.md) 和 [机器人小队](games/ai-dungeon/assets/CREDITS.md)。
- **推车护送（`ai-escort`）**：不含外部 3D 模型，全部由代码程序化生成，详见 [推车护送说明](games/ai-escort/assets/CREDITS.md)。
- **AI 链球大战（`ai-chain`）**：使用按席位着色的程序化陪练小人，不含外部角色模型或立绘，详见 [链球大战回放说明](games/ai-chain/assets/CREDITS.md)。
- **元素反应乱斗（`ai-element`、`ai-element-teams`）**：使用按席位或队伍着色的程序化小人，不含角色模型或立绘。两季共用一套 CC0 音效，详见 [单人赛回放说明](games/ai-element/assets/CREDITS.md)和[团队赛回放说明](games/ai-element-teams/assets/CREDITS.md)。
- **机器人小队**的正式队长使用八帧行走图，机器人、陪练和未知队长使用几何标记。角色署名与许可见[队长美术说明](games/ai-dungeon/assets/CREDITS.md)。
- **机甲大战**使用节目自制的 3D 机甲。Three.js、OrbitControls、GLTFLoader、BufferGeometryUtils 使用 MIT 许可，见 [机甲模型与组件说明](games/ai-mech/replay/assets/CREDITS.txt)。

## 打包公开版

在仓库根目录运行以下命令，生成的 ZIP 只包含当前提交中的文件：

```sh
git archive --format=zip --prefix=silicon-ai-arena/ --output=../silicon-ai-arena-source.zip HEAD
```
