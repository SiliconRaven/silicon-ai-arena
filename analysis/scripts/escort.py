"""Validate public Escort aggregates against the ledger and render the report."""
import argparse
import gzip
import json
import subprocess
import sys

from analysis import HERE

ROOT = HERE.parent


def load():
    return json.loads((HERE / "data" / "escort.json").read_bytes())


def check(ok, label):
    if not ok:
        raise ValueError(label)


def counts(row, n):
    return len(row) == n and all(type(v) is int and v >= 0 for v in row)


def validate(d):
    records = json.loads((ROOT / "coding/records/escort.json").read_bytes())
    players = d["players"]
    check(set(d) == {"teams", "players", "signals", "suites"} and
          set(d["teams"]) == {"Claude", "Gemini", "GPT"}, "schema")
    check(list(players) == [r["player"] for r in records] and len(players) == 12, "players")
    check(len({i for r in records for i in r["coding_round_ids"]}) == 16, "starts")
    with gzip.open(ROOT / "results/ledgers/escort/matches.jsonl.gz") as stream:
        games = [json.loads(line) for line in stream]
    check({m["id"] for m in games} == {f"M{i:02}" for i in range(1, 361)}
          and len(games) == len(d["signals"]) == 360, "games")
    for team, totals in d["teams"].items():
        rows = [m["teams"][team] for m in games]
        check(totals == [sum(row["points"] for row in rows)] +
              [sum(row["rank"] == k for row in rows) for k in (1, 2, 3)], team)
        for seat, p in enumerate(rows[0]["players"]):
            name = p["player"]
            check(all(row["players"][seat]["player"] == name for row in rows), "seat")
            check(sum(row["players"][seat]["deaths"] for row in rows) ==
                  players[name]["match"][4], name)
    for record, p in zip(records, players.values()):
        check(set(p) == {"snapshots", "pool", "final", "practice", "results",
                         "communication", "match"}, "player schema")
        snaps, pool = p["snapshots"], p["pool"]
        check(len(snaps) == len(record["coding_round_ids"]) and
              all(row and all(type(x) is int and x > 0 for x in row) for row in [pool, *snaps])
              and 1 <= p["final"] <= len(pool), "versions")
        a, b, c, e, *_ = practice = p["practice"]
        games_played, wins, fallback, violations = p["results"]
        check(counts(practice, 8) and counts(p["results"], 4) and
              games_played == a + c + 18 * (b + e) and wins <= games_played
              and fallback <= sum(practice[:4]) and violations == 0, "practice")
        check(counts(p["communication"], 3) and counts(p["match"], 5)
              and p["match"][0] >= p["match"][1], "communication")
    for row in d["signals"]:
        check(counts(row, 4) and row[1] <= row[0] and row[3] <= row[2], "signals")
    check(d["signals"][0][:2] == [15, 12], "M01")
    check([sum(col) for col in zip(*d["signals"])] == [7789, 6534, 459, 459], "signal totals")
    check([sum(col) for col in zip(*(p["practice"] for p in players.values()))]
          == [8, 5, 66, 24, 2, 2, 1, 1], "practice totals")
    check(sum(row[1] > 0 for row in d["signals"]) == 327, "affected games")
    check([sum(col) for col in zip(*(p["results"] for p in players.values()))]
          == [596, 217, 1, 0], "practice results")
    check(set(d["suites"]) == {"22", "28", "39", "43", "46"}, "suite IDs")
    for lineup, wins, points, progress in d["suites"].values():
        check(counts(lineup, 4) and type(wins) is int and 0 <= wins <= 18
              and 0 <= points <= 30 and 0 <= progress <= 100, "suite result")
    for i, j, slot in [("22", "28", 3), ("39", "43", 1), ("39", "46", 0)]:
        x, y = d["suites"][i][0], d["suites"][j][0]
        check(len(x) == len(y) == 4 and [k for k in range(4) if x[k] != y[k]] == [slot],
              "suite pairing")


def join(row):
    return "/".join(map(str, row))


def fault_section() -> str:
    d = load()
    validate(d)
    players = d["players"]
    q = d["signals"]
    n, wrong, steal, shown = map(sum, zip(*q))
    lines = [
        f"360 局里有 **{sum(row[1] > 0 for row in q)} 局**出现 Qwen 回放误报。"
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
    for team, row in d["teams"].items():
        lines.append(f"|{team}|" + "|".join(map(str, row)) + "|")
    lines += [
        "",
        "正式赛统计带译文的信号变化数和全部变化数。没有译文仍可能传递有效数字。"
        "信号条数无法测量队友是否采纳。",
        "",
        "|席位|有译文／全部|友军击杀|自杀|",
        "|---|---:|---:|---:|",
    ]
    for name, p in players.items():
        total, translated, ff, suicide, _ = p["match"]
        lines.append(f"|{name}|{translated}/{total}|{ff}|{suicide}|")
    lines += [
        "",
        "[公开汇总](../data/escort.json)中 signals 按 M01 至 M360 排列，每行为状态 3 总数、其中偷电译文数、"
        "状态 1 总数、其中偷电译文数。match 末项为死亡数。"
        "[正式账本](../../results/ledgers/escort/matches.jsonl.gz)可核对席位、死亡数与队伍成绩。"
        "回放译文只在内部存档中核验，公开材料无法独立重提取。",
    ]
    return "\n".join(lines)


def practice_section() -> str:
    d = load()
    validate(d)
    players = d["players"]
    lines = [
        "### 同一套对手，升级后两次降分",
        "",
        "GPT 队以下五次合练均为 18 局套测，对手固定为 Astra v1 全队和同一官方强档全队。"
        "阵容按 Astra、Sol、Step、GLM 列共享版本，0 为官方强档替补。",
        "",
        "|练习|阵容|获第一的局数|场均分|平均进度|",
        "|---|---|---:|---:|---:|",
    ]
    for key in sorted(d["suites"], key=int):
        lineup, wins, score, progress = d["suites"][key]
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
        changes = " + ".join(f"{len(s)}/{sum(a != b for a,b in zip(s,s[1:]))}" for s in p["snapshots"])
        lines.append(f"|{name}|{changes}|{join(p['pool'])}|v{p['final']}|")
    lines += [
        "",
        "12 席选定内容均与冻结程序及[编程记录](../../coding/records/escort.json)一致。"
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
        a = p["practice"]
        lines.append(f"|{name}|{join(a[:2])}|{join(a[2:4])}|{join(a[4:7])}|{join(p['results'][1::-1])}|")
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
        lines.append(f"|{name}|" + "|".join(map(str, p["communication"])) + "|")
    lines += [
        "",
        "[公开汇总](../data/escort.json)中 practice 末项为缺结论数，results 依次为局数、第一、"
        "含替补标记次数和单局约束违规数。编程记录可核对启动数。"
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
