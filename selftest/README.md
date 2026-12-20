# 可选的 Docker 陪练

**只想试一下？** 在仓库根目录按[首页](../README.md#只想玩一局)运行 `python -m arena.play dungeon`，不需要 Docker。要用当时选手的编程 Agent，去[按轮次选一个工具](../coding/README.md)。

本页供希望在容器里跑选手程序的人使用。要复算正式榜、重跑指定场次或查看回放，请先读仓库根目录的[复现教程](../REPRODUCE.md)。

对局离线执行，不调用模型，不需要 API 密钥。这里的镜像只提供 Python 3.12、g++ 和 make，不会安装编程 Agent。

## 准备一次

1. 安装 Docker，使用 Linux 容器。全新克隆公开仓库，或把完整自测 ZIP 解压到空目录。进入 `selftest` 文件夹。脚本优先使用上级目录的源码，也兼容旧包的 `../arena-src`，缺少 `output` 时会自动创建。
2. 在本文件所在目录打开 PowerShell 或 Bash（Linux、macOS 或 WSL），执行以下命令。首次构建需要联网，运行脚本不会下载文件。请保留 `.dockerignore`，它把构建内容限制为 Dockerfile。

```sh
docker build -t ai-arena-selftest:707a004 .
```

## 跑一局

| 操作 | PowerShell | Bash |
|---|---|---|
| 链球示例对三位陪练 | `./run.ps1 chain` | `bash run.sh chain` |
| 只预览排赛 | `./run.ps1 chain --dry-run` | `bash run.sh chain --dry-run` |
| 换自己的程序 | `./run.ps1 chain "../../prep/workspace/submission"` | `bash run.sh chain "../../prep/workspace/submission"` |

默认用对应游戏的 `workspace/my-bot`，种子 1，并发 1。可在命令末尾加 `> result.txt` 保存终端总榜。脚本返回 Docker 的退出码。**还要看总榜确认完成 1 / 1、失败 0**，再核对得分和故障数。容器退出后，临时盘里的缓存、对局明细和回放都会消失。

只运行可信源码。容器禁用网络，以普通用户运行，限 2 个 CPU、3 GiB 内存。公开仓库与交卷目录只读挂载，裁判和选手都能读取。请使用干净的公开副本，勿放入私有文件、凭据或其他工作内容。不要挂载用户主目录或 Docker 套接字。路径可含空格，请用引号包住，避免使用逗号。

## 自行备赛

将源码中的 `games/ai-chain/workspace.zip` 解压到仓库外的独立目录。其他游戏换用相应 ID。可以自己写程序，也可自行承担模型用量，让编程 Agent 只在备赛目录中按题目和规则限时编写，跳过依赖主办方的线上步骤。提示词和计时方法见对应游戏的 `README.md`。对局脚本不会启动 Agent 或备赛计时器。

把示例中的 `chain` 和交卷路径换成下表对应值，末尾可选 `--dry-run`。

| 游戏 | ID | 解压后的交卷目录 |
|---|---|---|
| 链球大战 | `chain` | `workspace/submission`，含 `bot.cpp` |
| 击退擂台 | `knockback` | `workspace/submission`，含 `bot.cpp` |
| 全明星大乱斗 | `smash` | `workspace/submission`，含 `bot.cpp` |
| 机器人小队 | `dungeon` | `workspace/submission`，含 `squad.json` 和 Python 源码 |
| 推车护送 | `escort` | `workspace`，四席共用 `bot.cpp` |
| 机甲大战 | `mech` | `workspace/round-1/starter/submission`，含 `bot.cpp` 和 `loadout.json`，搭档 baseline |

## 结果范围

使用所选源码版本的裁判和计分，许可见源码根目录的 `LICENSE` 及各游戏的素材说明。[707a004 版](https://github.com/SiliconRaven/ai-arena/tree/707a004695e3b2785cb2650d900db891ca6b9c84) 的六款示例均在 Linux x86-64、Python 3.12.15、g++ 14.2.0 下各完成一局。镜像标签标记这次工具链验证，游戏源码在运行时挂载。Dockerfile 固定了 Python 基础镜像摘要，构建时 Debian 软件包版本可能更新。单局自测用于确认交卷能运行，无法据此复刻历史赛事。

- 推车并列时，批量赛按共享名次直接给分。例如两队并列第一各得 30 分，规则文档写的是各得 22.5 分。
- 机甲的 `--map all` 按全局场次轮换地图，无法保证每组对阵在每张图都打过双边。

## 导出自测 ZIP

只给编程 AI 准备一款游戏的材料时，直接用[首页的小包](../README.md#只想玩一局)。维护者可在完整仓库根目录运行 `python selftest/export_starters.py ../arena-starters`，生成六份独立的 `<游戏 ID>/play.zip`。目标目录必须是新目录，命令不会调用 Docker 或修改原题包。

仅用于已复核可公开的提交。安装 Git 和 Python 3.10+ 后，在 **Git 仓库根目录** 运行（Linux、macOS 可用 `python3`）。

```sh
python selftest/export_selftest.py ../AI-Arena-selftest.zip
```

默认导出 `HEAD`，可在末尾加 `--commit 提交号`。只读取指定提交中的公开源码、自测工具、编程环境配方和[正式成绩及逐局数据](../results/README.md)，不读取本地改动、未跟踪文件或比赛输出。ZIP 内附空 `output/`，不含 Git 历史或 Docker 镜像。指定提交缺少自测文件、成绩表或输出文件已存在时会报错。脚本无法替你审查已提交文件的内容，分享前请确认源码和素材许可范围。
