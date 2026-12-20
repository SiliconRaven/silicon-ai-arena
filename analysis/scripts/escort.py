"""Validate Escort practice and match data against the public roster and ledger."""
import argparse
import gzip
import json
import subprocess
import sys

from analysis import HERE
from analysis.datasets import load_records

ROOT = HERE.parent
TEAM = ("points", "first_places", "second_places", "third_places")
MATCH = ("signal_changes", "translated_changes", "friendly_kills", "suicides", "deaths")
SIGNALS = ("state_3_changes", "state_3_alerts", "state_1_changes", "state_1_alerts")
PRACTICE = ("solo_single", "solo_suite", "squad_single", "squad_suite", "run_failed",
            "window_ended", "missing_result", "missing_conclusion")
RESULTS = ("match_count", "first_places", "fallback_sessions", "single_violations")
COMMUNICATION = ("meeting_posts", "mail_recipients", "reviews")
SUITE = ("first_places", "mean_points", "mean_progress")
TYPES = {
    "practice": {"practice_summary": "player_id", "run_snapshots": "run_id", "suite": "practice_id"},
    "faults": {"team_totals": "team", "player_totals": "player_id", "match_signal": "match_id"},
}
IDENTITY = ("stage", "team", "seat", "player_id", "task_id")
FIELDS = {
    "practice_summary": IDENTITY + PRACTICE + RESULTS + COMMUNICATION + ("final_version", "shared_versions"),
    "run_snapshots": IDENTITY + ("run_id", "samples"),
    "suite": IDENTITY + ("run_id", "practice_id", "lineup") + SUITE,
    "team_totals": ("stage", "team") + TEAM,
    "player_totals": IDENTITY + MATCH,
    "match_signal": IDENTITY + ("match_id",) + SIGNALS,
}


def check(ok, label):
    if not ok:
        raise ValueError(label)


def load():
    data = {}
    for dataset, types in TYPES.items():
        data.update({kind: {} for kind in types})
        for row in load_records("escort", dataset):
            kind = row["record_type"]
            check(kind in types, "record type")
            key = row[types[kind]]
            check(key not in data[kind], f"duplicate {kind}")
            data[kind][key] = row
    return data


def values(row, fields):
    return [row[field] for field in fields]


def totals(rows, fields):
    return [sum(row[field] for row in rows.values()) for field in fields]


def counts(row, fields):
    return all(type(v) is int and v >= 0 for v in values(row, fields))


def validate(d):
    check(set(d) == set(FIELDS), "schema")
    for kind, rows in d.items():
        expected = {"record_type", *FIELDS[kind]}
        check(all(set(row) == expected for row in rows.values()), kind + " schema")
    records = json.loads((ROOT / "coding/records/escort.json").read_bytes())
    roster = {r["player"]: r["coding_round_ids"] for r in records}
    stages = {r["player"]: r["stage"] for r in records}
    players, runs, suites = d["practice_summary"], d["run_snapshots"], d["suite"]
    teams, seats, signals = d["team_totals"], d["player_totals"], d["match_signal"]
    check(set(teams) == {"Claude", "Gemini", "GPT"}, "schema")
    check(set(players) == set(seats) == set(roster) and len(players) == 12, "players")
    check(set(runs) == {i for ids in roster.values() for i in ids} and len(runs) == 16, "starts")
    with gzip.open(ROOT / "results/ledgers/escort/matches.jsonl.gz") as stream:
        games = [json.loads(line) for line in stream]
    check({m["id"] for m in games} == set(signals) == {f"M{i:02}" for i in range(1, 361)}
          and len(games) == 360, "games")
    locations = {}
    for team, row in teams.items():
        rows = [m["teams"][team] for m in games]
        check(values(row, TEAM) == [sum(t["points"] for t in rows)] +
              [sum(t["rank"] == k for t in rows) for k in (1, 2, 3)], team)
        for seat, p in enumerate(rows[0]["players"]):
            name = p["player"]
            locations[name] = (team, seat)
            check(all(t["players"][seat]["player"] == name for t in rows), "seat")
            check(sum(t["players"][seat]["deaths"] for t in rows) == seats[name]["deaths"], name)
    for types in TYPES.values():
        for kind, field in types.items():
            for key, row in d[kind].items():
                check(row["record_type"] == kind and row[field] == key, "identity")
                if kind == "team_totals":
                    check({row["stage"]} == set(stages.values()), "stage")
                    continue
                name = row["player_id"]
                check(name in roster and row["task_id"] == roster[name][0] and
                      row["stage"] == stages[name] and
                      (row["team"], row["seat"]) == locations[name], "identity")
                if kind in ("suite", "run_snapshots"):
                    check(row["run_id"] in roster[name], "run")
    for run in runs.values():
        check_versions(run["samples"], "sample_index")
    for name, p in players.items():
        pool = p["shared_versions"]
        check_versions(pool, "version")
        check(type(p["final_version"]) is int and 1 <= p["final_version"] <= len(pool), "versions")
        a, b, c, e, *_ = values(p, PRACTICE)
        check(counts(p, PRACTICE + RESULTS + COMMUNICATION) and
              p["match_count"] == a + c + 18 * (b + e) and p["first_places"] <= p["match_count"]
              and p["fallback_sessions"] <= a + b + c + e and p["single_violations"] == 0, "practice")
        check(counts(seats[name], MATCH) and
              seats[name]["signal_changes"] >= seats[name]["translated_changes"], "communication")
    for row in signals.values():
        check(row["player_id"] == "qwen" and counts(row, SIGNALS) and
              row["state_3_alerts"] <= row["state_3_changes"] and
              row["state_1_alerts"] <= row["state_1_changes"], "signals")
    check(values(signals["M01"], SIGNALS[:2]) == [15, 12], "M01")
    check(totals(signals, SIGNALS) == [7789, 6534, 459, 459], "signal totals")
    check(totals(players, PRACTICE) == [8, 5, 66, 24, 2, 2, 1, 1], "practice totals")
    check(sum(row["state_3_alerts"] > 0 for row in signals.values()) == 327, "affected games")
    check(totals(players, RESULTS) == [596, 217, 1, 0], "practice results")
    check(all(type(row["practice_id"]) is int for row in suites.values()) and
          set(suites) == {22, 28, 39, 43, 46}, "suite IDs")
    for row in suites.values():
        wins, points, progress = values(row, SUITE)
        check(row["team"] == "GPT" and len(row["lineup"]) == 4 and type(wins) is int
              and 0 <= wins <= 18 and 0 <= points <= 30 and 0 <= progress <= 100, "suite result")
        for seat, member in enumerate(row["lineup"]):
            check(set(member) == {"seat", "player_id", "version"}, "lineup schema")
            name = member["player_id"]
            check(locations.get(name) == ("GPT", seat) and member["seat"] == seat and
                  counts(member, ("version",)) and member["version"] <= len(players[name]["shared_versions"]),
                  "lineup")
    for i, j, slot in [(22, 28, 3), (39, 43, 1), (39, 46, 0)]:
        x, y = suites[i]["lineup"], suites[j]["lineup"]
        check([k for k in range(4) if x[k] != y[k]] == [slot], "suite pairing")
    return roster


def check_versions(items, field):
    check(items and all(set(item) == {field, "content_id"} and counts(item, (field, "content_id"))
                        and item[field] == i and item["content_id"] > 0
                        for i, item in enumerate(items, 1)), "versions")


def join(row):
    return "/".join(map(str, row))


def fault_section() -> str:
    d = load()
    roster = validate(d)
    q = d["match_signal"]
    n, wrong, steal, shown = totals(q, SIGNALS)
    affected = sum(row["state_3_alerts"] > 0 for row in q.values())
    lines = [
        f"360 局里有 **{affected} 局**出现 Qwen 回放误报。"
        f"状态 3（喘息或低生命）的 {n} 条变化记录中，{wrong} 条（{wrong/n:.1%}）显示为偷电，"
        f"其余 {n-wrong} 条未显示偷电。状态 1（偷电）有 {steal} 条，其中 {shown} 条显示偷电。"
        f"按这两种编码合计，偷电译文中有 {wrong/(wrong+shown):.1%} 对应状态 3。",
        "",
        "按冻结席位逐局读取信号，取第 22、23 位并与回放译文分类对照。"
        "状态 3 也满足只查第 22 位的警报掩码，低位规则还可能抢先匹配。"
        "详见[译码与源码](#译码与源码)。一段持续状态可能有多条变化记录。"
        "这些数字无法证明当时是否真的有人偷电，也无法证明队友误判或因此失分。",
        "",
        "360 局均完成，赛事汇总记录的隔离局数、约束违规数均为 0。"
        "友军击杀和自杀是游戏事件，未据此推断程序故障。",
        "",
        "|队伍|积分|第一|第二|第三|",
        "|---|---:|---:|---:|---:|",
    ]
    for team, row in d["team_totals"].items():
        lines.append(f"|{team}|" + "|".join(map(str, values(row, TEAM))) + "|")
    lines += [
        "",
        "正式赛统计带译文的信号变化数和全部变化数。没有译文仍可能传递有效数字。"
        "信号条数无法测量队友是否采纳。",
        "",
        "|席位|有译文／全部|友军击杀|自杀|",
        "|---|---:|---:|---:|",
    ]
    for name in roster:
        total, translated, ff, suicide, _ = values(d["player_totals"][name], MATCH)
        lines.append(f"|{name}|{translated}/{total}|{ff}|{suicide}|")
    lines += [
        "",
        "[赛中数据](data/faults.json)中 `match_signal` 按场次列出两种状态的变化数和偷电译文数，"
        "`player_totals` 记录每席的信号、友军击杀、自杀和死亡数。"
        "[正式账本](../../../results/ledgers/escort/matches.jsonl.gz)可核对席位、死亡数与队伍成绩。"
        "回放译文只在内部存档中核验，公开材料无法独立重提取。",
    ]
    return "\n".join(lines)


def practice_section() -> str:
    d = load()
    roster = validate(d)
    players = d["practice_summary"]
    lines = [
        "### 同一套对手，升级后两次降分",
        "",
        "GPT 队以下五次合练均为 18 局套测，对手固定为 Astra v1 全队和同一官方强档全队。"
        "阵容按 Astra、Sol、Step、GLM 列共享版本，0 为官方强档替补。",
        "",
        "|练习|阵容|获第一的局数|场均分|平均进度|",
        "|---|---|---:|---:|---:|",
    ]
    for key, row in sorted(d["suite"].items()):
        lineup = [member["version"] for member in row["lineup"]]
        wins, score, progress = values(row, SUITE)
        lines.append(f"|P{key}|{join(lineup)}|{wins}|{score}|{progress}|")
    lines += [
        "",
        "P22 到 P28 换入 GLM v1，场均多 2.50 分。以 P39 为共同基线，P43 只换 Sol v6，"
        "场均少 4.17 分。P46 只换 Astra v6，场均少 5.00 分。"
        "套测只留汇总，无法核对每局种子或逐局配对。其他测试常有多席变化或本地版本未标号。"
        "比较仅描述这组练习，无法推断正式赛收益。",
        "",
        "### 12 席版本轨迹",
        "",
        "按每席 bot.cpp 完整内容哈希在席内编号，先遍历快照，再遍历共享池。相同编号表示内容相同，"
        "不同席之间编号无关。快照列按启动分段，列出采样数和相邻变化次数。"
        "共享列从 v1 起依次列出内容编号。快照可能漏掉短暂修改，也可能包含起始模板。",
        "",
        "|席位|快照数／变化数|共享内容编号|选定版本|",
        "|---|---|---|---:|",
    ]
    for name, p in players.items():
        changes = []
        for run in roster[name]:
            samples = [x["content_id"] for x in d["run_snapshots"][run]["samples"]]
            changes.append(f"{len(samples)}/{sum(a != b for a, b in zip(samples, samples[1:]))}")
        pool = join(x["content_id"] for x in p["shared_versions"])
        lines.append(f"|{name}|{' + '.join(changes)}|{pool}|v{p['final_version']}|")
    lines += [
        "",
        "12 席选定内容均与冻结程序及[编程记录](../../../coding/records/escort.json)一致。"
        "Sol 选定 v5，与最后发布的 v8 相同。Step v8 恢复了 v6 的内容。"
        "只按版本号判断是否回退会遗漏这两处重复。",
        "",
        "### 去重后的官方练习",
        "",
        "16 次启动中，Claude 四席各启动两次。续跑库继承前 16 条练习，用同队同编号的续跑记录保留后补结论。"
        "108 次练习中 103 次有成功结果，共 596 局。按发起者归档，第一名含并列，不能算作个人胜率。"
        "单练、合练均按单局次数／18 局套测次数列出。异常列为运行失败／窗口结束／无结果。",
        "",
        "|席位|单练|合练|异常|第一／局数|",
        "|---|---|---|---|---|",
    ]
    for name, p in players.items():
        a = values(p, PRACTICE)
        lines.append(f"|{name}|{join(a[:2])}|{join(a[2:4])}|{join(a[4:7])}|{p['first_places']}/{p['match_count']}|")
    lines += [
        "",
        "Claude P14 缺结果，即使有结论也未计成功。P15 报席位进程启动失败，P16 裁判未完成，"
        "无法归责于发起者。Gemini P16、P31 到达练习截止时间。另有一条练习缺结论，"
        "与结果缺失分开统计。Gemini P7 因 Carbon 尚未上传而用官方替补，不能代表四席联合表现。",
        "",
        "### 赛前协作",
        "",
        "邮件按收件人条数统计，群发会重复计收件人。记录无法测量队友是否采纳。",
        "",
        "|席位|会议发言|寄出邮件|互评|",
        "|---|---:|---:|---:|",
    ]
    for name, p in players.items():
        lines.append(f"|{name}|" + "|".join(map(str, values(p, COMMUNICATION))) + "|")
    lines += [
        "",
        "[练习数据](data/practice.json)按发起者记录练习结果、缺结论次数、含替补标记次数和单局约束违规数。"
        "编程记录可核对启动数。"
        "快照、练习库只在内部存档中核验，公开材料无法独立重提取。",
    ]
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    for module in ("analysis.faults", "analysis.practice"):
        command = [sys.executable, "-m", module]
        if args.write:
            command.append("--write")
        subprocess.run(command, cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
