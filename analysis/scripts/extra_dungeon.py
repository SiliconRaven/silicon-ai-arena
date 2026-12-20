"""Check additional dungeon runs independently of the tournament."""
from analysis.datasets import load_records
from analysis.early import ENDS, check, check_version, count, records


def load():
    rows = records("dungeon", "archive", {"archive_run", "version_overlap"})
    runs = [r for r in rows if r["record_type"] == "archive_run"]
    overlaps = [r for r in rows if r["record_type"] == "version_overlap"]
    check(len(overlaps) == 1, "overlap")
    return dict(runs=runs, overlap=overlaps[0])


def totals(versions):
    return [sum(v[key] for v in versions) for key in
            ("lines_added", "lines_removed", "service_appearances", "local_appearances",
             "first_places", "last_places")]


def validate(data):
    main = {t["player_id"]: t for t in load_records("dungeon", "practice")
            if t["record_type"] == "coding_run"}
    runs = data["runs"]
    overlap = data["overlap"]
    check(overlap["player_id"] == "minimax" and
          overlap["versions_matched"] == len(main["minimax"]["versions"]) == 19, "overlap")
    check(sum(len(t["versions"]) for t in main.values()) == 133, "main")
    check(len(runs) == len({t["archive_id"] for t in runs}) ==
          len({(t["player_id"], t["package"]) for t in runs}) == 15, "runs")
    for t in runs:
        vs = t["versions"]
        check(t["package"] in {"A", "B", "C", "D"} and t["end_reason"] in ENDS, "run")
        check((type(t["final_version"]) is int and 1 <= t["final_version"] <= len(vs)
               and not t["baseline_only"]) if vs else
              t["final_version"] is None and t["end_reason"] == "harness_failed", "seal")
        for i, v in enumerate(vs, 1):
            check_version(v, i)
            check(i > 1 or not (v["lines_added"] or v["lines_removed"]), "first")
    for source, expected in [(True, [6, 130, 5160, 2963, 367, 839, 561, 469]),
                             (False, [9, 104, 4470, 2910, 212, 356, 229, 126])]:
        group = [t for t in runs if t["in_summary"] is source]
        versions = [v for t in group for v in t["versions"]]
        check([len(group), len(versions), *totals(versions)] == expected, "source")


def render(data):
    validate(data)
    runs = data["runs"]
    lines = ["## 额外编程记录", "",
             "跨游戏索引的 149 条版本摘要中，19 条与首期的 MiniMax v1–v19 重合。"
             "其余 130 条来自 6 次编程。再查原始归档，另有 7 次编程留下 104 个版本，还有 2 次未留下自编版本。"
             "以下只列这 15 次额外记录，不计入首期正式成绩。", "",
             "提取时按运行和版本定位，核对索引中的程序散列、交卷标记与练习数，"
             "并对清单所列文件逐一计算 SHA-256。用程序散列和用文件名及文件内容散列分别求交，结果一致。"
             "首期和补充合计 24 次运行、367 条版本记录、366 种文件内容组合。"
             "A 包 Opus v13 与 Gemini Flash v1 内容相同，保留各自的出场记录，不据此判断来源。", "",
             "### 版本与练习", "",
             "A 至 D 按任务包散列分组。D 包标注规则 v0.13，其他补充记录未据此推定规则版本。"
             "C 与首期同包。相同任务包不保证相同的时限、对手、种子或座次。", "",
             "|来源|运行|版本|服务 / 本地出场|第一 / 末位|无练习版本|每次均末位的版本|",
             "|---|---:|---:|---:|---:|---:|---:|"]
    for source, label in [(True, "摘要去重后"), (False, "归档另见")]:
        group = [t for t in runs if t["in_summary"] is source]
        vs = [v for t in group for v in t["versions"]]
        _, _, service, local, first, last = totals(vs)
        empty = sum(count(v) == 0 for v in vs)
        bottom = sum(count(v) == v["last_places"] > 0 for v in vs)
        lines.append(f"|{label}|{len(group)}|{len(vs)}|{service} / {local}|{first} / {last}|"
                     f"{empty}|{bottom}|")
    lines += ["", "合计 1,774 次版本出场，同场多个版本可重复计入。缺少练习记录的版本不算失败。"
              "增删行数按相邻版本同名文件逐行比较，包含配置，首版不计。交卷栏为封存版本。", "",
              "|包|选手|来源|分钟|结束记录|交卷 / 版本数|累计增 / 删行|出场 / 第一 / 末位|交卷出场 / 第一 / 末位|",
              "|---|---|---|---:|---|---:|---:|---:|---:|"]
    for t in runs:
        vs = t["versions"]
        plus, minus, service, local, first, last = totals(vs)
        source = "摘要" if t["in_summary"] else "归档"
        prefix = (f"|{t['package']}|{t['player_name']}|{source}|{t['duration_minutes']:.2f}|"
                  f"{ENDS[t['end_reason']]}|")
        if not vs:
            seal = "仅基准" if t["baseline_only"] else "无交卷"
            lines.append(prefix + f"{seal} / 0|—|—|—|")
            continue
        v = vs[t["final_version"] - 1]
        lines.append(prefix + f"v{t['final_version']} / {len(vs)}|{plus} / {minus}|"
                     f"{service+local} / {first} / {last}|{count(v)} / {v['first_places']} / {v['last_places']}|")
    lines += ["", "### 如何解释失败", "",
              "- 三次运行器失败的结果不同。C 包 Opus 未交卷，Argon 封存了任务包基准，"
              "B 包 Gemini Flash 仍封存了 v13。不能把这三次都算作选手程序运行错误。",
              "- D 包 Opus 的 68 次出场中有 44 次末位，封存的 v9 在 12 次出场中有 4 次末位。"
              "后者已包含在前者中，不能当作修改前后的独立样本。",
              "- D 包 Terra 的 740 次出场中有 612 次来自本地。"
              "这些汇总缺少完整的逐局对照，未找到能对应到额外各轮的正式榜，无法判定迭代带来的净收益。", "",
              "### 复核", "",
              "统一命令核对[补充数据](data/archive.json)、"
              "首期版本数及本报告。原始源码和摘要未公开，无法仅凭公开数据重算散列交集。", "",
              "archive_id 仅标识本补充档内的一次运行。in_summary 表示该轮在跨游戏摘要中出现。", ""]
    return "\n".join(lines)


if __name__ == "__main__":
    from .practice import main
    main()
