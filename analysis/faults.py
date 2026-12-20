"""Audit seat-level incident counters in public match ledgers, offline."""
import argparse
from collections import Counter
import gzip
import json
from pathlib import Path

from arena.ledger_chain import STAGES

ROOT = Path(__file__).resolve().parents[1]
RESULTS = ROOT / "results"
LEDGERS = RESULTS / "ledgers"
REPORT = Path(__file__).with_name("FAULTS.md")


def read(path):
    return json.loads(path.read_bytes())


def rows(path):
    with gzip.open(path) as stream:
        yield from map(json.loads, stream)


def roster(game, suffix=""):
    folder = ROOT / "games" / f"ai-{game}" / ("entrants" + suffix)
    return {p["id"]: p["version"] for p in read(folder / "roster.json")
            if (folder / p["id"] / "bot.cpp").is_file()}


class Metric:
    def __init__(self):
        self.events = Counter()
        self.affected = Counter()
        self.exposure = Counter()
        self.games = self.hit = self.peak = 0
        self.example = "—"

    def add(self, mid, players, values):
        self.games += 1
        self.hit += any(values)
        for i, (player, n) in enumerate(zip(players, values, strict=True)):
            if type(n) is not int or n < 0:
                raise ValueError(f"{mid}: invalid count {n!r}")
            self.exposure[player] += 1
            if n:
                self.events[player] += n
                self.affected[player] += 1
                if n > self.peak:
                    self.peak = n
                    self.example = f"`{mid}` 座{i} ×{n}"

    def line(self, label, linked):
        seats = self.affected.total()
        total = self.exposure.total()
        top = "—"
        if self.events:
            player, count = self.events.most_common(1)[0]
            top = f"{player} {count} 次（{self.affected[player]}/{self.exposure[player]} 席）"
        covered = sum(n for p, n in self.affected.items() if p in linked)
        return (f"| {label} | {self.events.total():,} | {seats:,}/{total:,}（{seats/total:.2%}）"
                f" | {self.hit:,}/{self.games:,} | {len(self.events)}/{len(self.exposure)}"
                f" | {covered:,} | {top} | {self.example} |")


def reused(stage, row, programs, cache):
    if not stage.startswith("extra"):
        return False
    key = (stage[-2:], row["id"], tuple(programs[i] for i in row["seats"]))
    if stage.startswith("extra10"):
        cache[key] = row
    elif key in cache:
        if cache[key] != row:
            raise ValueError(f"inconsistent shared game {key}")
        return True
    return False


def chain_lines():
    boards = read(LEDGERS / "chain/index.json")["standings"]
    public = roster("chain") | roster("chain", "-extra")
    unique = Metric()
    shared = {}
    repeats = Counter()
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
        labels = {p["team_idx"]: programs[p["team_idx"]] or p["name"] for p in board["table"]}
        metric = Metric()
        for row in rows(path):
            players = [labels[i] for i in row["seats"]]
            metric.add(row["id"], players, row["faults"])
            if reused(stage, row, programs, shared):
                repeats[stage] += 1
            else:
                unique.add(row["id"], players, row["faults"])
        if metric.games != board["matches_completed"] or any(
                metric.events[labels[p["team_idx"]]] != p["faults"] for p in board["table"]):
            raise ValueError(stage)
        yield metric.line(name, {pid for pid in programs.values() if pid in public})
    if repeats != {"extra12-h1": 6720, "extra12-h2": 4032}:
        raise ValueError(repeats)
    yield (f"\n按榜展示时保留各榜原局。按[正式复算规则](../arena/ledger_chain.py)核对番外的半场、"
           "局号和按座位排列的程序 ID，再比对整行。十二人上、下半场分别复用十人赛 6,720、4,032 局。"
           "下半场更换了 MiniMax 程序，只看局号会误删。"
           f"**去重后共 {unique.games:,} 局，{unique.hit:,} 局有异常，"
           f"{unique.affected.total():,}/{unique.exposure.total():,} 席受影响，共 {unique.events.total():,} 次。**")


def paired_lines():
    notes = []
    for game, name in (("knockback", "击退"), ("smash", "全明星")):
        folder = LEDGERS / game
        public = roster(game)
        for stage, ref in read(folder / "standings.json")["rounds"].items():
            label = f"{name} {stage.upper()}"
            linked = {p["player"] for p in ref["standings"] if public.get(p["player"]) == p["version"]}
            faults, errors = Metric(), Metric()
            overlap = union = 0
            samples = {}
            retries = Counter()
            clean = Counter()
            for row in rows(folder / f"{stage}.jsonl.gz"):
                mid = row["id"]
                faults.add(mid, row["seats"], row["faults"])
                errors.add(mid, row["seats"], row["program_errors"])
                hit = any(row["faults"]) or any(row["program_errors"])
                union += hit
                if "previous_attempt" in row:
                    status = row["previous_attempt"]
                    retries[status] += 1
                    if not hit:
                        clean[status] += 1
                        samples.setdefault(status, mid)
                for i, (f, e) in enumerate(zip(row["faults"], row["program_errors"], strict=True)):
                    overlap += bool(f and e)
                    if e:
                        samples.setdefault(bool(f), f"`{mid}` 座{i}（{f}，{e}）")
            if (faults.games != ref["matches"] or retries != Counter(ref["previous_attempts"]) or any(
                    faults.affected[p["player"]] != p["fault_games"] or
                    errors.affected[p["player"]] != p["error_games"] for p in ref["standings"])):
                raise ValueError(label)
            yield faults.line(label + " · F", linked)
            yield errors.line(label + " · E", linked)
            seats = faults.affected.total() + errors.affected.total() - overlap
            notes.append(f"- {label} 两项同时为正的有 {overlap} 席，至少一项为正的有 {seats} 席、{union} 局。"
                         f"仅 E 为正的例子是 {samples[False]}。" +
                         (f"两项均为正的例子是 {samples[True]}。" if overlap else ""))
            for status, n in retries.items():
                notes.append(f"- {label} 上次尝试为 `{status}` 的有 {n} 局，其中 {clean[status]} 局"
                             f"最终所有席位 F 和 E 都是零，如 `{samples[status]}`。")
    yield "\n以下括号按（F，E）列出同一席位的次数。\n"
    yield from notes


HEADER = """| 赛段 | 次数 | 受影响席 / 总席 | 涉及局 / 总局 | 涉及选手 / 出场选手 | 可关联的受影响席 | 次数最多的选手及其受影响席占出场数 | 单席最大样本 |
|---|---:|---:|---:|---:|---:|---|---|"""


def render():
    return "\n".join(["""# 逐局账本中直接记录的程序异常

本页只用公开逐局表，便于读者从原始计数重算。另有历史存档可以查到[链球超时发生的回合和耗时](CHAIN_FAULTS.md)，以及[机甲、击退、全明星的错误类型和同回合多席异常](REPLAY_FAULTS.md)。

链球番外十人上半场的 130 次异常中，128 次来自同一份交卷。击退 R2 比 R1 多记了 59 次故障，程序错误却少了 17 次。两项指标要分开看，不能据此判定模型能力变化。

每个选手在一局出场一次记一席。次数是字段原值之和，受影响席只计正值，涉及局只计至少一席为正的有效局。人数按本榜选手统计。并列最大时展示最先遇到的一例。样本按赛段和局号查找，座位从 0 开始，× 后为次数。

## 链球的 `faults`

[七榜与逐局文件](../results/chain.md)只给出了异常次数，没有按席位提供程序错误分类。
""", HEADER, *chain_lines(), """
## 击退与全明星的两个字段

[击退](../results/knockback.md)和[全明星](../results/smash.md)同时记录 F（`faults`，故障）和 E（`program_errors`，程序错误）。两项可以出现在同一席位，缺少逐事件标识，无法求不重复的事件总数。
""", HEADER, *paired_lines(), """
`previous_attempt` 仅描述补赛前一次尝试的状态。上次尝试没有逐座位结算，无法分配到选手。表中只计最终有效局，补赛标志单列。

## 交卷关联与限制

- 关联栏只统计能通过公开名册找到对应 `bot.cpp` 的受影响席。链球用 `team_idx` 查 `program_id`，第一期下半场查 [players.json](../results/chain-h2/players.json) 的 `id`，再核对正式与番外名册。第一期上半场没有公开程序 ID。
- 击退与全明星按本轮 `standings.json` 的选手 ID 和版本同时匹配 `games/ai-*/entrants/roster.json`。击退 R1 与公开 R2 版本不同。关联仅核对元数据与文件存在性，不能证明赛时二进制一致，也不能由次数定位代码、超时或运行环境等根因。
- 机器人小队与机甲的重赛标志、元素的结束原因和护送队员统计均不提供同口径的逐席程序异常计数。可以分别查阅[机器人小队存档](EARLY.md)、[机甲回放](REPLAY_FAULTS.md)、[元素回放](ELEMENT_FAULTS.md)和[护送信号与团队记录](ESCORT.md)。缺失字段不按零处理，跨游戏不合并故障率。

在仓库根目录运行 `python -m analysis.faults` 只读复算并核对本页，追加 `--write` 更新。逐榜核对链球选手异常次数、击退与全明星选手涉及局数和补赛状态计数。完整赛果校验见 `python -m arena.verify_results`。
"""])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    report = render()
    if args.write:
        REPORT.write_text(report, encoding="utf-8", newline="\n")
    elif not REPORT.exists() or REPORT.read_text(encoding="utf-8") != report:
        raise SystemExit("FAULTS.md differs. Run python -m analysis.faults --write")
    print("FAULTS.md OK")


if __name__ == "__main__":
    main()
