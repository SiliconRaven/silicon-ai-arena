"""Audit Chain Arena public outcomes against published timeout aggregates."""
from collections import Counter, defaultdict
from dataclasses import dataclass

from analysis.datasets import load_records
from analysis.faults import LEDGERS, RESULTS, read, reused, rows
from arena.ledger_chain import STAGES

TURNS = ("timeouts_turn_zero", "timeouts_turn_1_to_99", "timeouts_turn_100_to_499", "timeouts_turn_500_or_later")
CPU = ("timeouts_below_80_ms", "timeouts_80_to_under_140_ms", "timeouts_at_least_140_ms")


@dataclass
class Seats:
    total: int = 0
    hits: int = 0
    wins: int = 0
    clean_wins: int = 0

    def add(self, faults, won):
        if type(faults) is not int or faults not in (0, 1):
            raise ValueError("本批数据要求每席最多一次异常")
        self.total += 1
        self.hits += faults
        if faults:
            self.wins += won
        else:
            self.clean_wins += won

    @property
    def clean(self):
        return self.total - self.hits

    def cells(self):
        return (f"{self.hits:,}/{self.total:,} | {self.hits/self.total:.3%} | "
                f"{rate(self.wins, self.hits)} | {rate(self.clean_wins, self.clean)}")


def rate(wins, total):
    return f"{wins:,}/{total:,}（{wins/total:.1%}）" if total else "—"


def validate(stats, games, hits, affected):
    fields = {"match_count", "cpu_timeout_count", "verified_replay_count", *TURNS, *CPU}
    if set(stats) != fields or any(type(n) is not int or n < 0 for n in stats.values()):
        raise ValueError("异常汇总格式错误")
    if (stats["match_count"] != games or stats["cpu_timeout_count"] != hits
            or stats["verified_replay_count"] > affected
            or any(sum(stats[k] for k in group) != hits for group in (TURNS, CPU))):
        raise ValueError("异常分箱与去重账本不一致")


def matched(groups):
    hits = wins = expected = 0
    for s in groups:
        if s.hits and s.clean:
            hits += s.hits
            wins += s.wins
            expected += s.hits * s.clean_wins / s.clean
    if not hits:
        raise ValueError("无可比席位")
    return hits, wins, expected / hits


def bins(stats):
    return " | ".join(f"{stats[key]:,}" for key in ("match_count", "cpu_timeout_count", *TURNS, *CPU, "verified_replay_count"))


def by_stage(records):
    data = {}
    for record in records:
        counts = record.copy()
        stage = counts.pop("stage_id", None)
        if (counts.pop("record_type", None) != "deduplicated_stage"
                or stage not in STAGES or stage in data):
            raise ValueError("链球去重赛段不符")
        data[stage] = counts
    return data


def render():
    data = by_stage(load_records("chain", "faults"))
    if set(data) != set(STAGES):
        raise ValueError("赛段不全")
    boards = read(LEDGERS / "chain/index.json")["standings"]
    shared = {}
    maps = defaultdict(Seats)
    strata = defaultdict(Seats)
    totals = Counter()
    people, stages = [], []
    affected = 0
    for stage, name in STAGES.items():
        if stage == "ep1-h2":
            folder = RESULTS / "chain-h2"
            board = read(folder / "standings.json")
            programs = {p["team_idx"]: p["id"] for p in read(folder / "players.json")}
            path = folder / "matches.jsonl.gz"
        else:
            board = boards[stage]
            programs = {p["team_idx"]: p["program_id"] for p in board["table"]}
            path = LEDGERS / "chain" / f"{stage}.jsonl.gz"
        players = defaultdict(Seats)
        fresh = defaultdict(Seats)
        games = affected_games = repeats = 0
        seen = set()
        for row in rows(path):
            if row["id"] in seen or len(set(row["seats"])) != 4 or len(row["seats"]) != 4:
                raise ValueError(stage)
            seen.add(row["id"])
            repeat = reused(stage, row, programs, shared)
            repeats += repeat
            if not repeat:
                games += 1
                affected_games += any(row["faults"])
            for seat, (i, faults) in enumerate(zip(row["seats"], row["faults"], strict=True)):
                won = seat == row["winner"]
                players[i].add(faults, won)
                if not repeat:
                    fresh[i].add(faults, won)
                    maps[row["map"]].add(faults, won)
                    strata[stage, i, row["map"]].add(faults, won)
        if repeats != {"extra12-h1": 6720, "extra12-h2": 4032}.get(stage, 0):
            raise ValueError(stage)
        if len(seen) != board["matches_completed"] or players.keys() != programs.keys():
            raise ValueError(stage)
        validate(data[stage], games, sum(s.hits for s in fresh.values()), affected_games)
        totals.update(data[stage])
        affected += affected_games
        stages.append(f"| {name} | {bins(data[stage])} |")
        for p in sorted(board["table"], key=lambda p: -players[p["team_idx"]].hits):
            i = p["team_idx"]
            s, new = players[i], fresh[i]
            if (s.total, s.hits, s.wins + s.clean_wins) != (p["games"], p["faults"], p["wins"]):
                raise ValueError((stage, i))
            label = programs[i] or p["name"]
            people.append(f"| {name} | {label} | {s.cells()} | {new.hits:,}/{new.total:,} |")

    hits, wins, baseline = matched(strata.values())
    map_rows = [f"| {m} | {s.cells()} |" for m, s in sorted(maps.items(), key=lambda x: -x[1].hits/x[1].total)]
    return "\n".join([f"""## CPU 超时与胜负

去重后 {totals['match_count']:,} 局、{4*totals['match_count']:,} 席，{affected:,} 局涉及 {totals['cpu_timeout_count']:,} 席异常。每个异常席只记一次。原始赛果中这些事件全部标为 `cpu_timeout`，上限均为 70 ms。记录耗时低于 80 ms 的有 {totals['timeouts_below_80_ms']:,} 次，达到两倍上限的有 {totals['timeouts_at_least_140_ms']} 次。

在同一赛段、同一选手、同一地图内，能找到无异常席对照的异常席胜率为 **{rate(wins, hits)}**。按各组异常席数加权，无异常席胜率为 **{baseline:.1%}**。胜负按 `winner` 字段统计。对手、出生位、存活时长和运行负载未控制，胜率差不能解释成超时造成的损失。最终获胜也不能证明程序恢复。

## 发生时间与耗时（去重）

番外按半场、局号及有序程序 ID 查重，并核对整行及原始事件一致。十二人上、下半场分别扣除十人榜已有的 6,720 和 4,032 局。下半场更换 MiniMax 程序的同号局保留。回合取原始 `turn`，耗时取 `usedMs`。各回合段没有存活席次分母，表内只比较次数。

| 赛段 | 新增局 | 超时 | 回合 0 | 1–99 | 100–499 | ≥500 | <80 ms | 80 至 <140 ms | ≥140 ms | 回放核对局 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|""", *stages,
        f"| 合计 | {bins(totals)} |", """
## 地图（去重）

| 地图 | 异常席/总席 | 异常率 | 异常席胜局/席 | 无异常席胜局/席 |
|---|---:|---:|---:|---:|""", *map_rows, """
## 七榜全员

前四项指标保留各榜原局，末列只计去重后新增部分。按每榜异常席数降序排列。第一期上半场使用榜上名称，其余使用公开程序 ID。不同赛段的同名选手可能使用不同程序。破折号表示分母为零。

| 赛段 | 选手 | 异常席/总席 | 异常率 | 异常席胜局/席 | 无异常席胜局/席 | 新增异常席/新增席 |
|---|---|---:|---:|---:|---:|---:|""", *people, f"""
## 证据范围

- 提取时逐局比对[公开账本](../../../results/chain.md)的所有字段，将原始事件按座位计数。类型和分箱来自七榜全部原始赛果。另核对其中 {totals['verified_replay_count']} 局保存的异常回放，种子与结算事件一致。回放样本仅覆盖第一期和跨届挑战。
- 公开账本能复算异常次数、席位、地图和胜负。[脱敏汇总](data/faults.json)保留类型、回合和耗时分箱及回放核对数。公开文件只能检查分箱合计与账本的一致性，无法独立复核原始事件、回放、计时精度或源码根因。
"""])


if __name__ == "__main__":
    from analysis.faults import main
    main()
