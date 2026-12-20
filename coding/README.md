# 复刻一位选手的编程环境（路线 4 · 硬核复刻）

[返回首页](../README.md) · [各轮 Token 用量与 API 折合费用](../results/effort.md) · [限时与组队进阶](../CHALLENGE.md) · [查榜与复算](../results/README.md) · [Docker 隔离陪练](../selftest/README.md)

- **只想让自己的 AI 写程序和视频里的选手对打试试**：不用装 Docker，也不用看本页。直接按 [首页路线 1](../README.md#自己玩让-ai-写程序和视频选手对打) 解压同一个 `workspace.zip`，用你手头常用的编程 AI 在本地写完开打即可。
- **只想核对节目里的分数**：直接用 [逐局复算](../results/README.md)，只需 Python。
- **本页用途**：硬核复刻某位选手**当时做题所用的编程 CLI 工具与版本**（例如当时的 Codex / Claude Code / Kimi Code / ZCode 等）。

这里记录**选手写代码时用的工具**。从单个游戏和轮次开始，核对当时的工具版本、模型名和推理强度，再决定是否构建。运行时只处理所选配方，不安装其他选手的工具。以下命令从完整仓库根目录执行。

## 先查，不安装

需要 Python 3.10+，不需要 Docker。以链球的 Astra 为例。

```sh
python -m arena.coding chain --player astra
```

| 赛段 | 开题时间 UTC | 编程轮次 | 编程工具 | 请求模型 | 推理强度 |
|---|---|---|---|---|---|
| 首期上半场 | 2026-12-10 22:09:51 | `cup1-astra` | Codex CLI 0.172.0 | `gpt-6.2-astra` | xhigh |
| 首期下半场 | 2026-12-11 19:49:53 | `cup1-astra-h2` | Codex CLI 0.177.1 | `gpt-6.3-astra` | xhigh |

同一选手上下半场可能换过工具或模型。跨届挑战沿用下半场程序，因此也会看到相同的轮次编号。若只知道游戏名，省略 `--player astra` 查看该游戏的选手和轮次。想直接在浏览器查找，请在[选手版本表](VERSIONS.md)里搜索名字。

## 只构建选定的 Agent

**先检查配方**。下面这行把一个轮次的 Dockerfile、必要的构建辅助文件和版本参数放到新目录，不联网，不执行安装。目录已存在时换个新名字。

```sh
python -m arena.coding chain --round cup1-astra --prepare ../astra-recipe
```

查看 `../astra-recipe/context/Dockerfile` 和 `../astra-recipe/build-args.json`。这个例子的参数应为 `CODEX_VERSION=0.172.0`。也可在导出目录直接使用终端打印的构建命令。

**如果要安装当时的 CLI**，需要已运行的 Docker 和可联网的 Linux 容器构建环境，建议 Linux x86-64。先确认当前 Docker 上下文指向预期的机器。以下命令直接用本仓库的归档构建一次，和在导出目录手动构建二选一。

```sh
python -m arena.coding chain --round cup1-astra --build
```

这一轮只安装 Codex 和它的运行环境。构建脚本只发送选中配方所需的文件，不会挂载主目录，不会替你登录、请求模型或提交作业。历史依赖可能已下架，配方齐全只表示本仓库包含所需构建输入。

构建后用打印的镜像名核对版本。以下为 `cup1-astra` 的示例，预期输出含 `0.172.0`。

```sh
docker run --rm --network=none --entrypoint codex ai-arena-coding:chain-cup1-astra-0c9f1c9a5c26 --version
```

## 拿原题重新写一次

仍以链球首期上半场为例。确认仓库旁没有同名目录，在仓库根目录解压[这轮的开题包](../games/ai-chain/workspace.zip)。下列第二行切换到只有题目和起步程序的目录。

```sh
python -m zipfile -e games/ai-chain/workspace.zip ../chain-practice
cd ../chain-practice/workspace
```

在 PowerShell 或 Bash 里，从这个目录挂载题目。只挂载新解压的副本，容器会写入其中。镜像默认用户是普通用户，若没有写权限，请只给该用户授予此工作目录所需的权限。

```sh
docker run --rm -it --mount "type=bind,src=$PWD,dst=/work" --workdir /work --entrypoint /bin/bash ai-arena-coding:chain-cup1-astra-0c9f1c9a5c26
```

1. 在容器里用 `codex --version` 核对版本。若只想验证工具，到此退出即可。
2. 要实际重新写代码，使用自己的账号和额度，通过该 CLI 的正常登录方式授权。不要把凭据写进 Dockerfile 或题目目录。模型调用可能收费。选择记录里的请求模型与推理强度，确认账号仍有对应权限。若只能用其他模型，记录替代项。写入题目目录的文件会保留，退出后容器内的临时登录状态会清除。
3. 按解压包顶层的 README 和 `workspace/PROMPT.md`、`workspace/RULES.md` 开题，离线练习时跳过主办方服务。原先限时、队内通信、工具配置和中场反馈没有随镜像自动启动。想模拟这些条件可参考[进阶说明](../CHALLENGE.md)。
4. 在另一个终端回到仓库根目录，检查新生成的源码后，直接试打陪练或在网页控制台挑战视频选手：

```sh
python -m arena.play chain --bot ../chain-practice/workspace/submission
```

## 哪些信息可以核实

- 编程轮次对应交卷来源。赛段复用交卷时会重复列出同一轮次。记录中的 `coding_round_ids` 按顺序列出能追溯的开题和续跑，`started_utc` 采用本段开始时间，`round_id` 用于选择交卷对应的配方。留空表示缺乏证据。
- 链球、推车和元素可对照[轮次配方](recipes/modern/)与赛档。机甲、击退还原时核对了原镜像内容标签。机器人小队依照开题记录中的代码提交恢复配方，缺少独立的原镜像核验，部分基础镜像使用浮动标签。[早期配方](recipes/legacy/)与新配方如有相同文件会共用一份。
- 全明星第二轮能查到 11 份交卷的工具，10 份有版本，Sol 的 Codex Desktop 版本未知。没有可核验的原构建文件，因此只列信息，不提供自动构建。
- 工具版本与模型快照是两件事。例见[豆包 Seed Evolving](../selftest/SEED_EVOLVING.md)。即使同一工具和同名模型还能使用，后端、生成结果与对局分数仍可能变化。开题包也有版本范围，例如仓库内的链球包对应上半场，不能完整还原下半场续跑的上下文。元素只收录档案。
- [对战环境](../selftest/README.md)只包含 Python、g++ 和 make。这里构建的是编程工具环境，两者互相独立。

## 全明星的同版本工具

全明星的[交卷记录](records/smash.json)可用于核对下列版本。若只希望使用相同版本的 CLI，其他赛事有以下配方可供参考。它们对应各自比赛的工具链，无法作为全明星原始镜像的证据。先查询，确实需要时再加 `--prepare 新目录` 或 `--build`。

| 全明星选手 | 工具版本 | 查同版本工具 |
|---|---|---|
| Argon | agy 1.4.12 | `python -m arena.coding knockback --round ep1-argon` |
| Astra | Codex 0.167.0 | `python -m arena.coding mech --round astra-deepseek-3-seat-0` |
| DeepSeek | dsh 0.2.1-rc.5 | `python -m arena.coding knockback --round ep1-ds-flash` |
| GLM | ZCode 0.17.1 | `python -m arena.coding knockback --round ep1-glm5.3` |
| Kimi | Kimi Code 2.4.1 | `python -m arena.coding knockback --round ep1-kimi-k3.1-pro` |
