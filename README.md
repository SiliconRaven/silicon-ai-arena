# AI Arena · 写个程序，玩一局

选一款游戏，自己写策略，或让你正在用的编程 AI 写。**本地试玩无需 Docker、API 密钥或新的编程 Agent**。想按节目当时的版本重新开题，另看[编程 Agent 与轮次](coding/README.md)。

## 只想玩一局

[下载完整 ZIP](https://github.com/SiliconRaven/ai-arena/archive/refs/heads/main.zip) 并解压，在能看到 `server.py` 的文件夹打开终端。已装 Python 3.10+ 就可以让机器人小队对战陪练。

```sh
python -m arena.play dungeon
```

结束后双击终端提示的 `0001.html` 看回放。Windows 也可用 `py -3`，Linux 或 macOS 可用 `python3`。本机直接运行源码，请只运行你信任的程序。

| 游戏和说明 | 命令里的游戏 ID | 只给 AI 写代码的小包 | 本地对战额外需要 |
|---|---|---|---|
| [机器人小队](games/ai-dungeon/README.md) | `dungeon` | [下载 my-dungeon](games/ai-dungeon/play.zip) | 无 |
| [链球大战](games/ai-chain/README.md) | `chain` | [下载 my-chain](games/ai-chain/play.zip) | C++17 编译器 g++ |
| [击退擂台](games/ai-knockback/README.md) | `knockback` | [下载 my-knockback](games/ai-knockback/play.zip) | 同上 |
| [全明星大乱斗](games/ai-smash/README.md) | `smash` | [下载 my-smash](games/ai-smash/play.zip) | 同上 |
| [推车护送](games/ai-escort/README.md) | `escort` | [下载 my-escort](games/ai-escort/play.zip) | 同上 |
| [机甲大战](games/ai-mech/README.md) | `mech` | [下载 my-mech](games/ai-mech/play.zip) | 同上 |

## 想让自己的 AI 写一个

**只想先写代码**，从上表下载一个小包，解压后直接把里面的文件夹给 AI。以机器人小队为例，解压出 `my-dungeon`。这一步不需要 Python。小包只含玩法、接口、起步程序和许可，打比赛时再下载完整仓库。

**已有完整仓库**，也可以直接生成一份相同的材料。下面这行只在仓库旁边创建新文件夹，已有同名目录时请换个名字。

```sh
python -m arena.play dungeon --prepare ../my-dungeon
```

自己改 `my-dungeon/bot.py`，或只把 **`my-dungeon` 文件夹**交给常用的编程 AI。以下文字可以直接发给它。

> 请先读这个文件夹里的 README.md 和 RULES.md，只在这里改起步程序，设计一个好玩的策略。保留文件名和输入输出接口。不安装工具，不联网，不计时，不启动比赛。写完告诉我改了什么，我自己来玩一局。

把 `my-dungeon` 与完整仓库文件夹并排放好，在完整仓库根目录运行下面一行。也可以把最后的路径替换成自己的程序目录。

```sh
python -m arena.play dungeon --bot ../my-dungeon
```

如果你把整个仓库交给 AI，可以直接说 “只帮我玩一局机器人小队。按首页的 `--prepare` 生成独立目录并改策略，然后用 `--bot` 运行一次，告诉我比分和回放位置。只用本机已有工具，缺依赖时先告诉我，别安装、登录、限时或排赛。”

## 想看节目里的对局

| 要做的事 | 入口 |
|---|---|
| 看原始排名、逐局比分、胜率、击杀 | [七款游戏成绩总览](results/README.md)，元素反应乱斗只收录赛事档案 |
| 选节目里的选手打场新比赛 | [网页控制台](#快速开始) · [六款游戏的单局命令](REPRODUCE.md#六款游戏的单局命令) |
| 从逐局结算复算所有正式榜 | [详细复现指南](REPRODUCE.md#复算各款游戏的正式榜)，只用 Python 运行 `python -m arena.verify_results` |
| 按历史地图、席位和种子重跑链球 | [对照原赛果和重跑结果](REPRODUCE.md#重跑一场正式比赛) |
| 按当时的 Agent 版本和模型重新写代码 | [查选手及轮次，只构建所选工具](coding/README.md) · [豆包的版本记录](selftest/SEED_EVOLVING.md) |
| 体验节目原题、倒计时、组队或循环赛 | [进阶玩法](CHALLENGE.md) · [可选的 Docker 陪练](selftest/README.md) |

我的 [B 站空间](https://space.bilibili.com/3691002512541717)

## 快速开始

喜欢点选对手，可以在仓库根目录运行 `python server.py`，打开 <http://127.0.0.1:8786/?game=dungeon>。只运行机器人小队时，Python 3.10+ 即可。想给朋友单独一款游戏，选择该游戏后点「下载单款游戏练习包」。

### Windows x64

运行其他五款游戏时，准备 Python 3.10+ 和 MinGW-w64 的 `g++`（GCC 11 或更新版本）。本版用 [w64devkit 2.11.0](https://github.com/skeeto/w64devkit/releases/tag/v2.11.0) 随附的 GCC 16.2 验证。将工具链解压到英文路径（例如 `C:\w64devkit`），项目也放在英文路径下（例如 `C:\arena`）。你自己的程序文件夹可以叫“我的程序”，其中的源码和头文件请使用 ASCII 文件名。

在项目根目录打开 PowerShell，按实际解压位置设置编译器路径并启动：

```powershell
$env:Path = "C:\w64devkit\bin;$env:Path"
.\start.cmd
```

如果 `g++` 已在 `PATH` 中，可以直接双击 `start.cmd`。保留启动窗口以查看运行状态。

### Linux / WSL

使用 Python 3.10+，运行其他五款游戏还要支持 C++17 的 `g++`（GCC 11 或更新版本）。在项目根目录运行：

```bash
python3 server.py
```

### 使用网页控制台

打开 <http://127.0.0.1:8786>，选择游戏和参赛选手，设置场数（1–100000）和起始种子，点击「开始对战」。可在启动命令末尾加 `--port 端口号` 更改端口。

- 每场的种子递增 1，结束后可查看累计得分、胜场/第一名次数、击杀和每局回放。
- **回放方式**：击退擂台、全明星大乱斗与机器人小队的 HTML 回放可离线播放；推车护送、链球大战和机甲大战保存 JSON 回放，启动本地控制台即可观看 3D 对局。
- **运行与安全**：程序在本机直接编译运行，没有 Docker 的网络、内存或 CPU 隔离，只运行你信任的源码；本地服务仅监听 `127.0.0.1`。逐局回放、`summary.json`、批量赛总榜与编译缓存均保存在 `output/`，可随时删除，不纳入 Git。

## 目录结构

- [REPRODUCE.md](REPRODUCE.md) 从下载、验证正式榜到自己打比赛的完整步骤
- [results/](results/README.md) 七款游戏正式成绩、逐局数据和统计口径
- [coding/](coding/README.md) 历史编程工具、版本和按轮次构建方法
- [selftest/](selftest/README.md) 可选的 Docker 陪练和公开 ZIP 导出

- `games/ai-knockback/`：击退擂台（规则、基准、陪练、正式选手、裁判、测评包与回放）
- `games/ai-smash/`：全明星大乱斗（规则、基准、陪练、正式选手、裁判、测评包与回放）
- `games/ai-escort/`：推车护送（规则、压测器、基准、正式选手、引擎、测评包与 3D 回放）
- `games/ai-chain/`：链球大战（规则、八张地图、陪练、正式选手、裁判、测评包与 3D 回放）
- `games/ai-dungeon/`：机器人小队（首期三兵种裁判、Python 交卷、测评包与离线回放）
- `games/ai-mech/`：机甲大战（机甲裁判、64 席配装、测评包与 3D 回放）
- `arena/`：六款游戏共用的编译、单阵容对战、批量循环赛（`tournament.py`）、本地组队枢纽（`team_hub.py`）与打包模块
- `server.py`、`index.html`、`start.cmd`：本地网页控制台入口
- `output/`：运行结果、回放与编译缓存（不纳入 Git）

## 许可证与美术署名

- **仓库源代码**：采用 [MIT 许可证](LICENSE)。
- **Helium 立绘**：[原图](arts/helium/) 采用 [CC BY 4.0](arts/helium/LICENSE.md)。
- **场景与特效**：全明星大乱斗的场景和特效图采用 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/deed.zh-hans)，不含任何角色。
- **角色头像和 Q 版小人（全部不可商用）**：角色原画大多来自 B 站 UP 主 **ZipZipPipe**，头像裁自立绘，小人由仓库作者参考原画用 AI 重新生成或改作，使用时须署名 ZipZipPipe，仅限非商业用途。豆包参考官方形象生成，同样不可商用。仓库不再提供这些角色的完整立绘。清单见 [击退擂台](games/ai-knockback/assets/CREDITS.md)、[全明星大乱斗](games/ai-smash/assets/CREDITS.md) 和 [机器人小队](games/ai-dungeon/assets/CREDITS.md)。
- **推车护送（`ai-escort`）**：不含外部 3D 模型，全部由代码程序化生成，详见 [推车护送说明](games/ai-escort/assets/CREDITS.md)。
- **AI 链球大战（`ai-chain`）**：使用按席位着色的程序化陪练小人，不含外部角色模型或立绘，详见 [链球大战回放说明](games/ai-chain/assets/CREDITS.md)。
- **机器人小队**的正式队长使用八帧行走图，机器人、陪练和未知队长使用几何标记。角色署名与许可见[队长美术说明](games/ai-dungeon/assets/CREDITS.md)。
- **机甲大战**使用节目自制的 3D 机甲。Three.js、OrbitControls、GLTFLoader、BufferGeometryUtils 使用 MIT 许可，见 [机甲模型与组件说明](games/ai-mech/replay/assets/CREDITS.txt)。

## 打包公开版

在仓库根目录运行以下命令，生成的 ZIP 只包含当前提交中的文件：

```sh
git archive --format=zip --prefix=ai-arena/ --output=../ai-arena-source.zip HEAD
```
