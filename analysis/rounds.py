"""Compare published rounds and coding record digests, without replay."""
import argparse
import json
from pathlib import Path
import re

from analysis.stability import reference
from arena import ledger_chain as chain, ledger_element as element
from arena import ledger_knockback as knockback, ledger_mech as mech

REPORT = Path(__file__).with_name("ROUNDS.md")
RECORDS = REPORT.parents[1] / "coding/records"


def groups():
    index = json.loads((chain.DATA / "index.json").read_bytes())
    for key, title in (("ep1", "第一期"), ("extra10", "番外 10 人"), ("extra12", "番外 12 人")):
        pair = []
        for n, half in enumerate(("上半场", "下半场"), 1):
            table = chain._load(f"{key}-h{n}", index)[0]["table"]
            pair.append((title + half, table))
        yield "chain", "链球" + title, "avg_score", 4, pair
    for module, game, title, prefix, score, precision in (
        (mech, "mech", "机甲固定队", "团体", "rate", 6),
        (knockback, "knockback", "击退", "", "score", 4),
        (element, "element", "元素", "", "score", 2),
    ):
        ref = reference(module)
        pair = []
        for n, label in enumerate(("第一轮", "第二轮"), 1):
            if game == "knockback":
                table = ref["rounds"][f"r{n}"]["standings"]
            else:
                stage = "team" if game == "mech" else "r"
                table = ref["stages"][stage + str(n)]["table"]
            pair.append((prefix + label, table))
        yield game, title, score, precision, pair


def join(game, stage, table):
    records = [r for r in json.loads((RECORDS / f"{game}.json").read_bytes()) if r["stage"] == stage]
    field = "player_name" if game == "chain" else "player"
    by_key = {r[field]: r for r in records}
    if len(records) != len(by_key):
        raise ValueError(f"{stage} 交卷记录重复")
    matched = {}
    for row in sorted(table, key=lambda x: x["rank"]):
        keys = row["seats"] if game == "mech" else [row[{"chain": "name", "element": "id", "knockback": "player"}[game]]]
        team = [by_key.pop(k) for k in sorted(keys)]
        if game == "knockback" and team[0]["submission_version"] != row["version"]:
            raise ValueError("击退版本错配")
        if game == "chain" and row.get("program_id") and row["program_id"] != team[0]["player"]:
            raise ValueError("链球程序错配")
        names = tuple(re.sub(r"-(?:team[12]|extra[12](?:-rerun)?)$", "", r["player"]) for r in team)
        if names in matched or row["rank"] != len(matched) + 1:
            raise ValueError(stage)
        matched[names] = row, team
    if by_key or not matched:
        raise ValueError(stage)
    return matched


def digest(a, b):
    x, y = a.get("submission_sha256"), b.get("submission_sha256")
    if not x or not y:
        return "缺"
    if a.get("hash_scope") != b.get("hash_scope"):
        return "范围不同"
    return "同" if x == y else "异"


def section(game, title, score, precision, pair):
    first, last = (join(game, *part) for part in pair)
    if first.keys() != last.keys():
        raise ValueError(f"{title} 两轮阵容不一致")
    sizes = ["、".join(f"{n:,}" for n in sorted({r["games"] for r, _ in board.values()}))
             for board in (first, last)]
    changes = []
    result = []
    for names, (a, before) in first.items():
        b, after = last[names]
        digests = []
        for name, old, new in zip(names, before, after, strict=True):
            digests.append(digest(old, new))
            if old["model"] != new["model"]:
                changes.append(f"{name}（{old['model']} → {new['model']}）")
        delta = b[score] - a[score]
        rise = a["rank"] - b["rank"]
        result.append(f"| {' + '.join(names)} | {a[score]:.{precision}f} | {b[score]:.{precision}f} | "
                      f"{delta:+.{precision}f} | {a['rank']} | {b['rank']} | {rise:+d} | {' / '.join(digests)} |")
    note = "请求型号字段发生变化的有 " + "、".join(changes) + "。" if changes else ""
    return f"""
## [{title}](../results/{game}.md)

每位选手或每队前后分别出场 {sizes[0]} 和 {sizes[1]} 局。{note}

| 选手或固定队 | 前分 | 后分 | 分差 | 前名次 | 后名次 | 名次提升 | 交卷摘要 |
|---|---:|---:|---:|---:|---:|---:|---|
""" + "\n".join(result) + "\n"


def render():
    return """# 正式赛的六组跨轮比较

机甲的 grok 和 hydrogen 从第 7 升到第 1，hydrogen 的交卷摘要相同，grok 的不同。另一队 astra 和 deepseek 得分率下降，名次却从第 6 升到第 5。元素前九名的顺序完全没变，其中 neon 增加了 16.01 分。

按前一轮名次列出全部参赛者。链球比较上下半场，另三项比较第一、二轮。分差为后分减前分，名次提升为前名次减后名次。正数均表示改善。链球用场均分，机甲用得分率（0 到 1），击退和元素用各轮榜分。击退按原值计算分差后分别四舍五入到四位小数。

[交卷记录](../coding/records/)按赛段和选手关联。链球先核对榜上名称及可用程序 ID，再去掉番外轮次后缀。机甲按固定搭档配对，摘要按表中队员顺序分别列出。比较 `submission_sha256`，同表示记录摘要相同，异表示不同，缺表示至少一侧无摘要。即使注释变化也可能改变摘要，不能据此判断策略变化幅度。

两轮的赛程、对手程序和编程请求型号都可能变化，滚动型号也可能指向不同快照。元素 step 第二轮末次续跑增加了供应商前缀，仅凭字段无法判断底层模型是否更换。分差描述赛果变化，无法单独归因于修改代码。链球两档番外共享部分场次，十二人下半场 MiniMax 使用重写版，[复用局另有核对](CHAIN_FAULTS.md)。六组不合计。跨届挑战、机甲单人双机及元素不排名的增补赛均没有相同形式的第二轮。
""" + "".join(section(*g) for g in groups()) + """
在仓库根目录运行 `python -m analysis.rounds` 核对本页，追加 `--write` 重建。
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    output = render()
    if args.write:
        REPORT.write_text(output, encoding="utf-8", newline="\n")
    elif REPORT.read_text(encoding="utf-8") != output:
        raise SystemExit("ROUNDS.md 与复算结果不符")


if __name__ == "__main__":
    main()
