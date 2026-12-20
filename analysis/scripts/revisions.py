"""Audit paired practice results by competition run. All score deltas use 1/10000 units."""
from collections import Counter

from .extra_practice import archive, pair_key, sample_pairs
from .practice_modern import differences, kind, load as load_practice


def sign(delta, tolerance=0):
    return int(delta > tolerance) - int(delta < -tolerance)


def load():
    runs = load_practice("chain")
    _, refs, coverage = archive("chain")
    pairs = sample_pairs(runs, refs["chain_first"])
    expected = {
        pair_key(i, a, b) for i, run in runs.items() if run["stage"] == "第一期下半场"
        for a, b in zip(run["practices"], run["practices"][1:])
        if a["status"] == b["status"] == "ok" and kind(a, b) == "S"
    }
    players = {runs[key[0]]["player_id"] for key in pairs}
    practices = {(i, p) for i, a, b in pairs for p in (a, b)}
    meta = coverage[0]
    if (pairs.keys() != expected or len(pairs) != 98 or len(players) != meta["player_count"]
            or len(practices) != meta["practice_count"] or meta["replay_count"] != 1417):
        raise ValueError("invalid historical coverage")
    changes = []
    bins = Counter()
    for a, b in pairs.values():
        diffs = differences(a["games"], b["games"])
        kills = 0
        for delta, x, y in zip(diffs, a["games"], b["games"], strict=True):
            change = y["kills"] - x["kills"]
            kills += change
            bins[delta, change, sign(x["rank"] - y["rank"])] += 1
        changes.append(dict(up=sum(d > 0 for d in diffs), flat=diffs.count(0),
                            down=sum(d < 0 for d in diffs), score_units=sum(diffs), kills=kills))
    games = [dict(score_units=d, kills=k, place_direction=p, frequency=n)
             for (d, k, p), n in bins.items()]
    return dict(player_count=len(players), practice_count=len(practices), replay_count=meta["replay_count"],
                revisions=changes, games=games)


def summarize(data):
    revisions, games = data["revisions"], data["games"]
    counts = Counter()
    for row in revisions:
        up, same, down = row["up"], row["flat"], row["down"]
        score, kills = row["score_units"], row["kills"]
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
    for row in games:
        score, kills = row["score_units"], row["kills"]
        place, freq = row["place_direction"], row["frequency"]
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
    m = sum(row["frequency"] for row in data["games"])
    mixed = sum(c["mixed", i] for i in (1, 0, -1))

    def triple(key):
        return " / ".join(str(c[key, i]) for i in (1, 0, -1))

    return f"""## 首届历史清单

本节沿用首届下半场的历史练习清单，专门检查局部提分、名次、击杀与舍入误差。上方参赛档分析从编程轮次重新清点，包含这批练习。两种口径的修改数和配对局数不能相加。

首届练习的 {n} 次相邻修改中，**{c["revision",-1]} 次平均原生分下降，其中 {c["mixed",-1]} 次也有局部提分**。反过来，{c["revision",1]} 次提分里有 {c["mixed",1]} 次至少一局退步。Agent 只挑一局成功回放验收，可能把整体退步当成进步。这批练习不并入正式榜。

| 比较单位 | 原生分升 / 平 / 降 |
|---|---:|
| 每次修改等权，比较各自相同赛程的均分 | {triple("revision")} |
| 其中既有升分局又有降分局的 {mixed} 次修改 | {triple("mixed")} |
| 每组同条件对局等权，共 {m} 组 | {triple("game")} |

每次修改覆盖 3、4、8 或 12 组。多打几局的修改在逐局统计里权重更高。均分还受变化幅度影响。例如两次修改都是 6 升、1 平、5 降，一次累计增加 2.9999 分，另一次累计减少 0.6667 分。

### 击杀奖励能改变结论

按[计分规则](../../../games/ai-chain/workspace/RULES.md)，原生分等于名次分加每次击杀 0.5 分。这里用引擎分值，未乘 100。完赛名次还可能用生命等打破平局，和计分时按并列折算的名次分要分开看。

- 逐局有 {c["place",1,-1]} 组原生分升、完赛名次变差，{c["place",-1,1]} 组相反。换成名次分比较，两类分别有 {c["rank",1,-1]} 和 {c["rank",-1,1]} 组。例如多一次击杀，名次分降 0.3334，原生分仍升 0.1666。
- 按修改看，排除任一分差落在下述容差内的情况，{c["opposite",1]} 次原生均分升而名次均分降，{c["opposite",-1]} 次相反。例如一次 8 局修改多杀 3 人，名次分合计少 0.6668，原生分合计仍多 0.8332。

**精度检查**。若每局分数四舍五入至小数点后四位，两版作差的误差上界为 0.0001。将绝对均分差不超过该值的修改归为难区分，升 / 难区分 / 降为 {triple("robust")}。这是舍入敏感性检查，不能代表换种子后的波动。

### 怎样复查一次修改

先写清目标是原生分、名次还是胜负。冻结旧版、对手和赛程，保留每局的名次分与击杀变化。对照查看损失最大和收益最大的回放，再用未参与改代码的新种子验证。这里没有新种子复测，也无法从分差判定是哪行改动或哪个模型造成了退步。

历史清单中有 219 次成功练习，201 对相邻成功版本中排除源码相同的 63 对和赛程或程序指纹等不匹配的 40 对。保留的修改来自 {data["player_count"]} 名选手，按地图、种子、己方座位、对手座位与程序、引擎和规则配对。相邻修改可共享中间版本，{2*m} 个前后回放引用仅涉及 {data["practice_count"]} 次练习、{data["replay_count"]} 份不同内容的回放。选手自主选择修改和练习，未成功的提交不在样本里。不能将配对视为独立试验，也不能用下降占比估计所有 Agent 的失败率。

### 离线复算

[历史样本引用](data/archive.json)中 `chain_first` 的 98 对对应[逐轮练习](data/practice.json)的启动和前后练习编号。脚本从原生分、击杀及名次重算每次修改与逐局分差频数，交叉核对升平降局数、总分差和击杀差。差值均为新版减旧版，以万分之一分换算成整数计算。主表已包含这些修改，回放文件去重仍依赖原始档案。
"""


if __name__ == "__main__":
    from .practice import main
    main()
