"""Audit anonymous paired practice results. All score deltas use 1/10000 units."""
import argparse
import json
from collections import Counter
from pathlib import Path

HERE = Path(__file__).parent
REPORT = HERE / "REVISIONS.md"


def sign(delta, tolerance=0):
    return int(delta > tolerance) - int(delta < -tolerance)


def summarize(data):
    revisions, games = data["revisions"], data["games"]
    counts = Counter()
    for up, same, down, score, kills in revisions:
        n = up + same + down
        if n <= 0 or min(up, same, down) < 0:
            raise ValueError("invalid revision")
        direction = sign(score)
        counts["revision", direction] += 1
        counts["mixed", direction] += int(up > 0 and down > 0)
        counts["robust", sign(score, n)] += 1
        counts["opposite", sign(score, n)] += int(sign(score, n) * sign(score - 5000 * kills, n) < 0)
        for key, value in zip((1, 0, -1, "score", "kills"), (up, same, down, score, kills)):
            counts["expected", key] += value
    for score, kills, place, freq in games:
        if freq <= 0 or place not in (-1, 0, 1):
            raise ValueError("invalid game bin")
        direction = sign(score)
        counts["game", direction] += freq
        counts["game", "score"] += freq * score
        counts["game", "kills"] += freq * kills
        counts["place", direction, place] += freq
        counts["rank", direction, sign(score - 5000 * kills)] += freq
    for key in (1, 0, -1, "score", "kills"):
        if counts["expected", key] != counts["game", key]:
            raise ValueError(f"inconsistent practice totals for {key}")
    return counts


def report(data):
    c = summarize(data)
    n = len(data["revisions"])
    m = sum(row[-1] for row in data["games"])
    mixed = sum(c["mixed", i] for i in (1, 0, -1))

    def triple(key):
        return " / ".join(str(c[key, i]) for i in (1, 0, -1))

    return f"""# 链球大战练习复盘 · 改完代码，哪些局退步了？

本页沿用首届下半场的历史练习清单，专门检查局部提分、名次、击杀与舍入误差。[扩展练习分析](PRACTICE_MODERN.md)从编程轮次重新清点，包含这批练习。两页的修改数和配对局数不能相加。

首届练习的 {n} 次相邻修改中，**{c["revision",-1]} 次平均原生分下降，其中 {c["mixed",-1]} 次也有局部提分**。反过来，{c["revision",1]} 次提分里有 {c["mixed",1]} 次至少一局退步。Agent 只挑一局成功回放验收，可能把整体退步当成进步。这批练习不并入正式榜。

| 比较单位 | 原生分升 / 平 / 降 |
|---|---:|
| 每次修改等权，比较各自相同赛程的均分 | {triple("revision")} |
| 其中既有升分局又有降分局的 {mixed} 次修改 | {triple("mixed")} |
| 每组同条件对局等权，共 {m} 组 | {triple("game")} |

每次修改覆盖 3、4、8 或 12 组。多打几局的修改在逐局统计里权重更高。均分还受变化幅度影响。例如两次修改都是 6 升、1 平、5 降，一次累计增加 2.9999 分，另一次累计减少 0.6667 分。

## 击杀奖励能改变结论

按[计分规则](../games/ai-chain/workspace/RULES.md)，原生分等于名次分加每次击杀 0.5 分。这里用引擎分值，未乘 100。完赛名次还可能用生命等打破平局，和计分时按并列折算的名次分要分开看。

- 逐局有 {c["place",1,-1]} 组原生分升、完赛名次变差，{c["place",-1,1]} 组相反。换成名次分比较，两类分别有 {c["rank",1,-1]} 和 {c["rank",-1,1]} 组。例如多一次击杀，名次分降 0.3334，原生分仍升 0.1666。
- 按修改看，排除任一分差落在下述容差内的情况，{c["opposite",1]} 次原生均分升而名次均分降，{c["opposite",-1]} 次相反。例如一次 8 局修改多杀 3 人，名次分合计少 0.6668，原生分合计仍多 0.8332。

**精度检查**。若每局分数四舍五入至小数点后四位，两版作差的误差上界为 0.0001。将绝对均分差不超过该值的修改归为难区分，升 / 难区分 / 降为 {triple("robust")}。这是舍入敏感性检查，不能代表换种子后的波动。

## 怎样复查一次修改

先写清目标是原生分、名次还是胜负。冻结旧版、对手和赛程，保留每局的名次分与击杀变化。对照查看损失最大和收益最大的回放，再用未参与改代码的新种子验证。这里没有新种子复测，也无法从分差判定是哪行改动或哪个模型造成了退步。

历史清单中有 219 次成功练习，201 对相邻成功版本中排除源码相同的 63 对和赛程或程序指纹等不匹配的 40 对。保留的修改来自 {data["players"]} 名选手，按地图、种子、己方座位、对手座位与程序、引擎和规则配对。相邻修改可共享中间版本，{2*m} 个前后回放引用仅涉及 {data["practices"]} 次练习、{data["replays"]} 份不同内容的回放。选手自主选择修改和练习，未成功的提交不在样本里。不能将配对视为独立试验，也不能用下降占比估计所有 Agent 的失败率。

## 离线复算

在仓库根目录运行 `python -m analysis.revisions` 核对报告，加 `--write` 重写。匿名表 [revisions.json](revisions.json) 中的差值均为新版减旧版，分差单位为万分之一分。

- `revisions` 每行依次为升、平、降的局数，累计原生分差，累计击杀差。
- `games` 每行依次为原生分差，击杀差，完赛名次变化方向（变好为 1），频数。

两表独立排序，脚本交叉核对升平降局数、总分差和击杀差。筛选过程、去重计数和逐局归属需要原始档案，公开表无法重建。
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    content = report(json.loads((HERE / "revisions.json").read_text(encoding="utf-8")))
    if args.write:
        REPORT.write_text(content, encoding="utf-8", newline="\n")
    elif REPORT.read_text(encoding="utf-8") != content:
        raise SystemExit("REVISIONS.md differs from recomputed results")
    print("REVISIONS.md OK")


if __name__ == "__main__":
    main()
