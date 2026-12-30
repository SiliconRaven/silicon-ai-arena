# 可选的 Docker 隔离陪练（路线 4 · 硬核复刻）

[返回首页](../README.md) · [限时与组队进阶](../CHALLENGE.md) · [复算与重跑](../REPRODUCE.md) · [复刻编程 Agent](../coding/README.md)

- **只想在本地试玩或让自己的 AI 写程序和视频选手对打**：不需要 Docker，直接按 [首页路线 1](../README.md#自己玩让-ai-写程序和视频选手对打) 运行即可。
- **想还原当时选手用的编程 CLI 版本**：去 [按轮次复刻编程工具](../coding/README.md)。
- **本页用途**：如果你希望在无网络、限资源的 Linux Docker 容器里隔离编译并运行选手程序（或导出干净的公开自测包），再使用本页。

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

默认用对应游戏的 `workspace/my-bot`，种子 1，并发 1。可在命令末尾加 `> result.txt` 保存终端总榜。脚本返回 Docker 的退出码。**还要看总榜确认完成 1 / 1（基地攻防是 2 / 2）、失败 0**，再核对得分和故障数。容器退出后，临时盘里的缓存、对局明细和回放都会消失。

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
| 元素反应乱斗 | `element` | `workspace`，含 `bot.cpp` |
| 元素反应乱斗 · 团队赛 | `element-teams` | `workspace`，三席共用 `bot.cpp`，可另加 `bot2.cpp`、`bot3.cpp` 和 `formation.json` |
| 基地攻防 | `siege` | `workspace/submission`，含 `bot.cpp`，可另加 `bases/` 和 `deploys/` |

## 结果范围

使用所选源码版本的裁判和计分，许可见源码根目录的 `LICENSE` 及各游戏的素材说明。[707a004 版](https://github.com/SiliconRaven/silicon-ai-arena/tree/707a004695e3b2785cb2650d900db891ca6b9c84) 的六款示例均在 Linux x86-64、Python 3.12.15、g++ 14.2.0 下各完成一局。后来加入的元素反应乱斗和它的团队赛也用同一镜像各跑通过一局，基地攻防跑通过一组（两局换边）。镜像标签标记这次工具链验证，游戏源码在运行时挂载。Dockerfile 固定了 Python 基础镜像摘要，构建时 Debian 软件包版本可能更新。单局自测用于确认交卷能运行，无法据此复刻历史赛事。

- 推车并列时，批量赛按共享名次直接给分。例如两队并列第一各得 30 分，规则文档写的是各得 22.5 分。
- 机甲的 `--map all` 按全局场次轮换地图，无法保证每组对阵在每张图都打过双边。

## 导出公开自测 ZIP

完整包附带[各轮 Token 用量与 API 折合费用](../results/effort.md)和公开汇总数据。在解压后的根目录运行 `python selftest/render_effort.py`，可离线核对表格，无需模型账号。

[七款游戏的评测与分析](../analysis/README.md)也随完整包提供。每款游戏的三份报告和 `data/` 目录都在 [analysis/game/](../analysis/game/) 下，见[文件清单与字段说明](../analysis/DATA_SCHEMA.md)。在根目录执行 `python -m analysis` 可核对数据格式、正式榜、用量、故障和改版统计，只需 Python 标准库。公开包保留赛事中的选手和启动编号，详见[脱敏范围](../analysis/DATA_SCHEMA.md#脱敏范围)。

仅用于已复核可公开的提交。安装 Git 和 Python 3.10+ 后，在 **Git 仓库根目录** 运行（Linux、macOS 可用 `python3`）。

```sh
python selftest/export_selftest.py ../AI-Arena-selftest.zip
```

默认导出 `HEAD`，可在末尾加 `--commit 提交号`。只读取指定提交中的公开源码、自测工具、编程环境配方和[正式成绩及逐局数据](../results/README.md)，不读取本地改动、未跟踪文件或比赛输出。ZIP 内附空 `output/`，不含 Git 历史或 Docker 镜像。指定提交缺少自测文件、成绩表或输出文件已存在时会报错。脚本无法替你审查已提交文件的内容，分享前请确认源码和素材许可范围。
