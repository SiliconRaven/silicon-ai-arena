"""Check replay aggregates against public ledgers without opening private archives."""
from collections import Counter, defaultdict

from analysis.datasets import load_records
from analysis.faults import LEDGERS, rows

STAGES = {
    "mech/team1": ("机甲团体 R1", 1344), "mech/team2": ("机甲团体 R2", 1344),
    "mech/solo": ("机甲单人双机", 5760), "knockback/r1": ("击退 R1", 3000),
    "knockback/r2": ("击退 R2", 3000), "smash/r2": ("全明星 R2", 2640),
}
GAME_KEYS = {
    "match_count", "affected_match_count", "fault_match_count", "program_error_match_count",
    "affected_retry_match_count", "affected_turn_count", "multi_seat_turn_count",
}
SEAT_KEYS = {
    "seat_count", "affected_seat_count", "fault_seat_count", "program_error_seat_count",
    "fault_count", "time_share_timeout_count", "validation_timeout_count",
    "multi_seat_fault_count", "multi_seat_program_error_count",
}


def require(ok, label):
    if not ok:
        raise ValueError(f"回放汇总与账本或计数约束不符 {label}")


def counts(obj, fields, label):
    require(set(obj) == fields and all(type(n) is int and n >= 0 for n in obj.values()), label)


def check(stage, data):
    games = STAGES[stage][1]
    mech = stage.startswith("mech/")
    counts({k: v for k, v in data.items() if k != "players"}, GAME_KEYS, stage)
    require(data["match_count"] == games, stage)
    people = data["players"]
    ledger = defaultdict(Counter)
    expected = Counter()
    seen = set()
    retries = width = 0
    for row in rows(LEDGERS / (stage + ".jsonl.gz")):
        require(row["id"] not in seen, stage)
        seen.add(row["id"])
        width = max(width, len(row["seats"]))
        retry = bool(row.get("rerun") or "previous_attempt" in row)
        retries += retry
        for j, p in enumerate(row["seats"]):
            c = ledger[p]
            c["seat_count"] += 1
            if not mech:
                f, e = row["faults"][j], row["program_errors"][j]
                c.update(fault_count=f, program_error_count=e, fault_seat_count=int(bool(f)),
                         program_error_seat_count=int(bool(e)), affected_seat_count=int(bool(f or e)))
        if not mech:
            f, e = any(row["faults"]), any(row["program_errors"])
            expected.update(fault_match_count=int(f), program_error_match_count=int(e),
                            affected_match_count=int(f or e), affected_retry_match_count=int(retry and (f or e)))
    require(len(seen) == games and people.keys() == ledger.keys(), stage)
    require(all(data[k] == n for k, n in expected.items()), stage)
    total = Counter()
    for p, c in people.items():
        counts(c, SEAT_KEYS, p)
        e = c["time_share_timeout_count"] + c["validation_timeout_count"]
        require(all(dict(c, program_error_count=e)[k] == n for k, n in ledger[p].items()), p)
        require(c["multi_seat_fault_count"] <= c["fault_count"] and c["multi_seat_program_error_count"] <= e, p)
        f_seats, e_seats = c["fault_seat_count"], c["program_error_seat_count"]
        require(max(f_seats, e_seats) <= c["affected_seat_count"] <= min(c["seat_count"], f_seats + e_seats), p)
        for hits, events in [(c["fault_seat_count"], c["fault_count"]), (c["program_error_seat_count"], e)]:
            require(hits <= events and bool(hits) == bool(events), p)
        total.update(c)
    for field, seat in [("affected_match_count", "affected_seat_count"), ("fault_match_count", "fault_seat_count"), ("program_error_match_count", "program_error_seat_count")]:
        require(data[field] <= total[seat] <= width * data[field] and data[field] <= games, stage)
    hit = data["affected_match_count"]
    faults, errors = data["fault_match_count"], data["program_error_match_count"]
    require(max(faults, errors) <= hit <= faults + errors, stage)
    require(data["affected_retry_match_count"] <= min(retries, hit) and hit - data["affected_retry_match_count"] <= games - retries, stage)
    multi = total["multi_seat_fault_count"] + total["multi_seat_program_error_count"]
    turns = data["multi_seat_turn_count"]
    require(2 * turns <= multi <= width * turns, stage)
    events = total["fault_count"] + total["time_share_timeout_count"] + total["validation_timeout_count"]
    require(hit <= data["affected_turn_count"] == events - multi + turns, stage)
    return total, retries


NOTES = {
    "mech": "机甲团体 R1 有十份程序全程未记异常。R2 有 123/167 次 E 落在多席回合，单人双机为 180/213 次。"
            "单人赛的两个程序各算一席。三段共有 29 个重赛局最终出现异常，前一次为何作废不能靠最终结果推断。",
    "knockback": """击退 R2 比 R1 多了 59 次 F，少了 17 次 E。152 个补赛局最终均无异常。

Kimi 两轮各出场 1,668 席，F 从 47 次升至 57 次。只有它一席出现异常的 F 两轮都是 40 次，有其他席同回合异常的从 7 次增至 17 次。同期 E 从 20 次降到 6 次，其中校验阶段从 2 次降到 0 次。

下方案例列出了内外层时限、校验阶段和源码证据。""",
    "smash": "正式 R2 的 81 次 E 中有 62 次落在多席回合。11 份程序均有 E，其中 5 份还出现过 F。",
}


def section(game, data):
    stages = {k: v for k, v in STAGES.items() if k.startswith(game + "/")}
    budget = 80 if game == "knockback" else 60
    lines = ["## 计分回放", "", NOTES[game], "",
             f"回放中 F（`faults`）均为 `timeout`，E（`program_errors`）均为内部超时，份额为 {budget} ms。"
             "「份额」对应 `over its time share`，「校验」另带 `during validation` 后缀，合计为 E。F 没有同样的耗时证据。", "",
             "每份程序每局出场记一席。受影响席、局、回合各自去重。重赛栏只看带标志的最终计分局。"
             "同局同回合至少两席有异常就计作多席，允许 F、E 混合。"
             "多席事件已包含在总数中。无法由同时发生区分调度、共享资源或共同面对的复杂局面，单席异常也不能排除调度影响。", "",
             """| 赛段 | F 次 | 份额次 | 校验次 | F 局 | E 局 | 异常局 / 总局 | 异常席 / 出场席 | 多席回合 / 异常回合 | 重赛中异常局 / 重赛局 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"""]
    events = 0
    for stage, (name, games) in stages.items():
        a = data[stage]
        c, retries = check(stage, a)
        events += c["fault_count"] + c["time_share_timeout_count"] + c["validation_timeout_count"]
        retry = f"{a['affected_retry_match_count']}/{retries}" if retries else "—"
        lines.append(f"| {name} | {c['fault_count']} | {c['time_share_timeout_count']} | {c['validation_timeout_count']} | {a['fault_match_count']} | {a['program_error_match_count']} | "
                     f"{a['affected_match_count']}/{games} | {c['affected_seat_count']}/{c['seat_count']} | {a['multi_seat_turn_count']}/{a['affected_turn_count']} | {retry} |")
    lines.extend(["", "标识沿用账本。F 席、E 席可重叠。零只表示计分回放未记这两类异常。"])
    for stage, (name, _) in stages.items():
        lines.extend(["", "### " + name, "",
                      "| 程序 | 异常席 / 出场席 | F 席 | E 席 | F 次 | 份额次 | 校验次 | 多席 F 次 | 多席 E 次 |",
                      "|---|---:|---:|---:|---:|---:|---:|---:|---:|"])
        for p, c in sorted(data[stage]["players"].items()):
            lines.append(f"| {p} | {c['affected_seat_count']}/{c['seat_count']} | {c['fault_seat_count']} | {c['program_error_seat_count']} | {c['fault_count']} | "
                         f"{c['time_share_timeout_count']} | {c['validation_timeout_count']} | {c['multi_seat_fault_count']} | {c['multi_seat_program_error_count']} |")
    result = ("机甲先去掉赛段前缀，核对胜队与双方剩余血量。账本只提供重赛标志，无法从中复算异常。"
              if game == "mech" else "逐局核对名次、击杀、得分及逐席 F/E。公开账本可复算两类次数和涉及局数。")
    games = sum(n for _, n in stages.values())
    lines.extend(["", "## 回放核验范围", "",
                  f"按赛段和局号匹配 {games:,} 份最终回放，均未标记截断。逐局核对局号末段、种子、座序和同赛段程序身份及提交摘要的一致性。"
                  + result, "",
                  f"只对结算有异常的局再读 `records`，按席核对 F 的回合和类型以及 E 的条数。{events} 条异常按局、回合和座位区分，无重复，"
                  "`orders` 均为空。没有搜索结算为零的局是否存在漏记。错误原文和同回合关系来自私有回放，公开[汇总](data/faults.json)只保留赛段、账本程序标识及计数。"])
    return "\n".join(lines)


def by_stage(game, records):
    stages = {}
    players = defaultdict(dict)
    for record in records:
        row = record.copy()
        stage_id = row.pop("stage_id", None)
        key = f"{game}/{stage_id}"
        require(isinstance(stage_id, str) and key in STAGES, key)
        kind = row.pop("record_type", None)
        if kind == "stage_summary":
            require(key not in stages, key)
            counts(row, GAME_KEYS, key)
            stages[key] = row
        else:
            player = row.pop("player_id", None)
            require(kind == "player_summary" and isinstance(player, str) and player
                    and player not in players[key], key)
            counts(row, SEAT_KEYS, key)
            players[key][player] = row
    expected = {key for key in STAGES if key.startswith(game + "/")}
    require(stages.keys() == players.keys() == expected, game)
    return {key: dict(row, players=players[key]) for key, row in stages.items()}


def load():
    return {stage: row for game in NOTES
            for stage, row in by_stage(game, load_records(game, "faults")).items()}


def fault_sections():
    data = load()
    return {game: section(game, data) for game in NOTES}


if __name__ == "__main__":
    from analysis.faults import main
    main()
