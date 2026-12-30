"""Rebuild or check the public coding-usage report offline. Python 3.10+, standard library."""
from __future__ import annotations

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RESULTS = ROOT / "results"
SOURCE = RESULTS / "effort.json"
REPORT = RESULTS / "effort.md"
TITLES = {
    "chain": "链球大战", "chain-10p": "番外十人", "chain-12p": "番外十二人", "chain-rematch": "跨届挑战",
    "escort": "推车护送", "mech": "机甲大战", "smash": "全明星大乱斗", "knockback": "击退擂台",
    "dungeon": "机器人小队", "element": "元素反应乱斗", "element-teams": "元素反应乱斗团队赛",
    "siege": "基地攻防",
}
STAGES = {"h1": "上半场", "h2": "下半场", "team1": "团体第一轮", "team2": "团体第二轮",
          "r1": "第一轮", "r2": "第二轮", "overall": "正式赛", "league": "淘汰赛", "final": "决赛",
          "coding": "写程序", "deploy": "派兵"}
EXTRA_IDS = {"sol56": "sol-5.6", "sol61": "sol-6.1", "fable5": "fable-5",
             "gemini38": "gemini-3.8-flash", "deepseek1017": "deepseek", "deepseek1214": "deepseek-1214"}
PARTS = ("input", "cacheRead", "cacheWrite", "output")
FLAGS = {"estimated", "tokenFloor", "usdFloor", "rounded", "billed", "proxy", "unranked"}


def require(ok, label):
    if not ok:
        raise ValueError(f"数据不一致或字段无效，检查 {label}")


def decode(raw):
    def unique(pairs):
        items = dict(pairs)
        require(len(items) == len(pairs), "JSON 重复字段")
        return items
    return json.loads(raw, parse_float=Decimal, object_pairs_hook=unique)


def read(path):
    return decode(path.read_bytes())


# Late Element entries. Listed on their own, never added to the totals.
SUPPLEMENTS = {"helium": "Helium", "opus56": "Claude Opus 5.6"}


# The tool was stopped at the time limit before it reported any usage. Null in the data, never zero.
UNKNOWN = {"siege/deploy/astra"}

TEAMS_NOTE = (
    "淘汰赛前，四队 12 人各有最多 80 分钟，开头 10 分钟开会讨论也算在内。决赛前，黄队和绿队 6 人各有最多 60 分钟。"
    "选秀、赛前预测和作废重来的轮次不计入，单价与单人赛相同。\n\n"
    "红队在淘汰赛前、绿队在决赛前各中断过一次，接着写的用量并入同一轮。"
    "Sol 和 Opus 决赛前也各写了一轮，最后交回淘汰赛的程序，用量照算。"
    "Astra、Sol 和豆包在同一段对话里写完两轮，工具报告的是累计数，决赛一行已减去淘汰赛一行。"
    "Fable 中断前的一段没有输出 Token 记录，按中断后平均每次请求的输出量估算。"
    "Neon 缺少生成会话标题的用量记录，只列下限。")


SIEGE_NOTE = (
    "每位选手先用最多 60 分钟写程序、修三座基地，再用最多 105 分钟给九个对手各写三张图的派兵方案。"
    "两轮在同一段对话里做，分开列。\n\n"
    "Astra 派兵时用满了时间，工具被停止前没有报告用量，留空，不推断为零。交卷不受影响。"
    "Kimi 派兵时重启过一次，两段合并，其中一次请求没有用量记录，只列下限。"
    "Sol 和豆包的工具报告累计数，派兵一行已减去写程序一行。\n\n"
    "费用按 API 标价折算。Astra 和 Sol 单次输入超过 272,000 Token 时单价更高，这里没有逐次请求的长度，"
    "区间两端分别按全部短输入和全部长输入计算。Opus 和 Sonnet 取自 Claude Code 按标价给出的估算。"
    "Kimi K3.2 Flash 经 OpenRouter 调用，按 [OpenRouter 标价](https://openrouter.ai/moonshotai/kimi-k3.2-flash)"
    "（2026-12-30 核对），每百万 Token 的未缓存输入、缓存读取、输出分别为 0.30、0.006、1.20 美元，实扣金额没有记录。"
    "DeepSeek 两轮都在低谷时段。其余选手的单价与元素反应乱斗相同，Helium 与它的补测相同。"
    "Neon 和 Helium 缺少生成会话标题的用量记录，只列下限。")


def roster():
    """Link public names and coding rounds by IDs, never by row number or standings rank."""
    names, rounds = {}, {}
    chain = read(ROOT / "coding/records/chain.json")
    for game, prefix in (("chain", "第一期"), ("chain-10p", "番外 10 人"),
                         ("chain-12p", "番外 12 人"), ("chain-rematch", "番外跨届挑战")):
        names[game] = {}
        for stage in (("h2",) if game == "chain-rematch" else ("h1", "h2")):
            label = prefix if game == "chain-rematch" else prefix + STAGES[stage]
            group = names[game][stage] = {}
            for row in chain:
                if row["stage"] != label:
                    continue
                key = row["player"].split("-extra")[0]
                if game == "chain-rematch" and row["player"] == "minimax-extra2":
                    key = "minimax-side"
                if game not in ("chain", "chain-rematch"):
                    key = EXTRA_IDS.get(key, key)
                require(key not in group, label)
                group[key] = row["player_name"]
                rounds[game, stage, key] = row["round_id"]

    for game in ("escort", "mech", "smash", "knockback", "dungeon", "element", "element-teams", "siege"):
        ledger = read(RESULTS / "ledgers" / game / "standings.json")
        if game == "element-teams":
            # Four squads in the first stage, then the two finalists with their new versions.
            names[game] = {"league": {}, "final": {}}
            for squad in ledger["teams"]:
                stage = "final" if squad["id"].endswith("-final") else "league"
                names[game][stage].update({m["id"]: f"{squad['name'][:2]} · {m['name']}" for m in squad["members"]})
            continue
        players = ledger["players"]
        if game == "mech":
            # The effort file uses the requested model ID, the scoreboard uses the entrant ID.
            seats = {r["player"]: r for r in read(ROOT / "coding/records/mech.json")}
            labels = {}
            for player, name in players.items():
                first = seats[player + "-team1"]
                second = seats[player + "-team2"]
                for slot in ("solo1", "solo2"):
                    require(seats[f"{player}-{slot}"]["round_id"] == second["round_id"], "单人双机")
                labels[first["model"]] = name
            require(len(labels) == len(players), "机甲选手")
            names[game] = {"team1": labels, "team2": labels}
        elif game == "escort":
            team = {key: squad for squad, keys in ledger["teams"].items() for key in keys}
            names[game] = {"overall": {key: f"{team[key]} 队 · {name}" for key, name in players.items()}}
        elif game == "dungeon":
            names[game] = {"overall": {k: v for k, v in players.items() if k != "baseline"}}
        elif game == "element":
            labels = {row["id"]: row["name"] for row in players}
            names[game] = {"r1": labels, "r2": {k: v for k, v in labels.items() if k not in SUPPLEMENTS}}
        elif game == "siege":
            labels = {row["id"]: row["name"] for row in players}
            labels = {row["id"]: labels[row["id"]] for row in ledger["table"]}
            names[game] = {"coding": labels, "deploy": labels}
        else:
            names[game] = {"r1": players, "r2": players}
    return names, rounds


def validate(data):
    names, rounds = roster()
    require(data.keys() == names.keys(), "游戏")
    for game, stages in names.items():
        require(data[game].keys() == stages.keys(), game)
        for stage, players in stages.items():
            group = data[game][stage]
            require(players.keys() == group.keys(), f"{game}/{stage}")
            for key, row in group.items():
                label = f"{game}/{stage}/{key}"
                require(not (row.keys() - FLAGS - set(PARTS) -
                             {"minutes", "limit", "tokens", "usd", "usdMax", "lines"}), label)
                require(all(type(row[f]) is bool for f in FLAGS & row.keys()), label)
                require(bool(row.get("unranked")) == (label in {f"element/r1/{key}" for key in SUPPLEMENTS}), label)
                if label in UNKNOWN:
                    require(all(row[field] is None for field in ("tokens", "usd", *PARTS)), label + " 用量未知")
                for field in ("tokens", "usd", "limit", "minutes"):
                    n = row[field]
                    if label in UNKNOWN and field in ("tokens", "usd"):
                        continue
                    if n is None and game == "element" and field in ("minutes", "limit"):
                        continue
                    require(type(n) in (Decimal, int) and n > 0, label + "/" + field)
                require(label in UNKNOWN or type(row["tokens"]) is int, label)
                if "lines" in row:
                    require(type(row["lines"]) is int and row["lines"] > 0, label)
                if "usdMax" in row:
                    require(not row.get("billed") and row["usdMax"] >= row["usd"], label)
                if game.startswith("element") or game == "siege" and label not in UNKNOWN:
                    parts = [row[f] for f in PARTS]
                    require(all(n is None or type(n) is int and n >= 0 for n in parts), label)
                    require(sum(n for n in parts if n is not None) == row["tokens"], label + " Token 分项")
    # Check every overlap against both the programming records and the reported measurements.
    def same(a, b, skip_lines=False):
        left, right = (dict(data[g][s][k]) for g, s, k in (a, b))
        if skip_lines:
            right.pop("lines", None)
        require(rounds[a] == rounds[b] and left == right, f"{a} 复用 {b}")

    for stage, group in data["chain-10p"].items():
        for key in group:
            ids = ("chain-10p", stage, key), ("chain-12p", stage, key)
            if (stage, key) == ("h2", "minimax"):
                require(rounds[ids[0]] != rounds[ids[1]], "MiniMax 重做")
            else:
                same(*ids)
    for key in data["chain-rematch"]["h2"]:
        source = ("chain-10p", "h2", "minimax") if key == "minimax-side" else ("chain", "h2", key)
        same(("chain-rematch", "h2", key), source, skip_lines=True)
    return names


def total(rows, field):
    values = [r[field] for r in rows]
    return None if None in values else sum(values)


def reported(rows):
    """Rows with usage. A sum over fewer rows than asked for is a lower bound."""
    return [r for r in rows if r["tokens"] is not None]


def price(value):
    # Element records retain sub-cent precision for summation before display.
    return f"{value:.2f}" if value == round(value, 2) or value != round(value, 4) else f"{value:f}"


def money(rows, billed=False):
    missing = len(reported(rows)) < len(rows) and not billed
    items = [r for r in reported(rows) if bool(r.get("billed")) == billed]
    if not items or (low := total(items, "usd")) is None:
        return "—"
    high = sum(r.get("usdMax", r["usd"]) for r in items)
    text = price(low) if high == low else f"{price(low)}–{price(high)}"
    if missing or any(r.get("usdFloor") for r in items):
        return ("≥ " if len(items) == 1 and not missing else "† ") + text
    return text if billed else "≈ " + text


def tokens(rows):
    missing = len(reported(rows)) < len(rows)
    rows = reported(rows)
    if not rows:
        return "—"
    value = total(rows, "tokens")
    text = f"{value // 10000:,} 万" if all(r.get("rounded") for r in rows) else f"{value:,}"
    if missing or any(r.get("tokenFloor") for r in rows):
        return ("≥ " if len(rows) == 1 and not missing else "† ") + text
    return ("≈ " if any(r.get("estimated") or r.get("rounded") for r in rows) else "") + text


def line(title, stage, rows):
    used = total(rows, "minutes")
    clock = f"{used:,.1f}" if used is not None else "—"
    limit = total(rows, "limit")
    flags = []
    if any(r.get("proxy") for r in rows):
        flags.append("参考型号")
    if any(r.get("estimated") for r in rows):
        flags.append("估算")
    if any(r.get("rounded") for r in rows):
        flags.append("万位精度")
    if any(r["minutes"] and r["limit"] and r["minutes"] > r["limit"] for r in rows):
        flags.append("含超时")
    if missing := len(rows) - len(reported(rows)):
        flags.append("用量未知" if len(rows) == 1 else f"缺 {missing} 份用量")
    return (title, stage, f"{clock} / {limit if limit else '—'}", tokens(rows), money(rows),
            money(rows, billed=True), "、".join(flags) or "—")


def table(head, rows):
    def row(cells):
        return "| " + " | ".join(cells) + " |"
    return "\n".join([row(head), row(["---", "---", "---:", "---:", "---:", "---:", "---"]),
                      *(row(r) for r in rows)])


HEADER = ("选手", "做题阶段", "用时 / 限时（分）", "Token", "API 折合美元", "实扣美元", "备注")


def grouped(data):
    groups = {game: [r for stage in data[game].values() for r in stage.values() if not r.get("unranked")]
              for game in TITLES if not game.startswith("chain-")}
    groups["extra"] = [r for stage in data["chain-12p"].values() for r in stage.values()]
    groups["extra"].append(data["chain-10p"]["h2"]["minimax"])
    return groups


def details(game, data, names):
    stages = names[game]
    rows = []
    for key in next(iter(stages.values())):
        records = []
        for stage, players in stages.items():
            if key not in players:
                continue
            entry = data[game][stage][key]
            if entry.get("unranked"):
                continue
            label = STAGES[stage]
            if game == "chain-rematch":
                label = "番外十人下半场" if key == "minimax-side" else "首期下半场"
            rows.append(line(players[key], label, [entry]))
            records.append(entry)
        if len(records) > 1:
            rows.append(line("", "**个人合计**", records))
    if game != "chain-rematch":
        for stage in stages:
            entries = [r for r in data[game][stage].values() if not r.get("unranked")]
            rows.append(line("**合计**", STAGES[stage], entries))
    return table(HEADER, rows)


def breakdown(data, names, game):
    rows = []
    everyone = []
    for key, player in names[game][{"element": "r2", "siege": "coding"}.get(game, "league")].items():
        records = reported([stage[key] for stage in data[game].values() if key in stage])
        rows.append((player, records))
        everyone.extend(records)
    rows.append(("**正式赛合计**", everyone))
    if game == "element":
        rows += ((f"{name} 补测", [data[game]["r1"][key]]) for key, name in SUPPLEMENTS.items())
    lines = ["| 选手 | 未缓存输入 | 读缓存 | 写缓存 | 输出 | 读缓存占总量 |", "|---|---:|---:|---:|---:|---:|"]
    for title, items in rows:
        values = [total(items, f) for f in PARTS]
        cells = [f"{n:,}" if n is not None else "—" for n in values]
        size = total(items, "tokens")
        share = f"{values[1] / size:.1%}" if size and values[1] is not None else "—"
        lines.append("| " + " | ".join([title, *cells, share]) + " |")
    return "\n".join(lines)


def render(data, digest):
    names = validate(data)
    groups = grouped(data)
    combined = [r for group in groups.values() for r in group]
    element = data["element"]
    episode_sum = sum(round(element["r1"][key]["usd"] + row["usd"], 2)
                      for key, row in element["r2"].items())
    sections = []
    summary = []
    for key in ("chain", "extra", "escort", "mech", "smash", "knockback", "dungeon", "element", "element-teams", "siege"):
        title = "链球番外" if key == "extra" else TITLES[key]
        summary.append(line(f"[{title}](#{title})", str(len(groups[key])), groups[key]))
    sections.append(f"""# 选手编程用量与费用

[赛事成绩](README.md) · [逐轮数据](effort.json) · [编程工具与版本](../coding/VERSIONS.md) · [离线核对](#离线核对)

八款游戏共 **{len(combined)} 份编程记录**，合计约 **{total(reported(combined), 'tokens') / 1e8:.2f} 亿 Token**，按记录汇总，含估算及下限，缺 {len(combined) - len(reported(combined))} 份用量。每位选手每轮算一份，续跑合在原轮，拿同一份程序打几万局也只算一次。下表已扣除重复记录，另列的 [Helium 补测](#helium-补测)和 [Claude Opus 5.6 补测](#claude-opus-56-补测)不计入合计。

{table(("游戏", "记录数", *HEADER[2:]), summary)}

## 怎么读

- **上下文窗口**约束一次请求能带多少内容。表里的 Token 是多次请求的累计用量，同一段内容可能被反复读取。从推车护送起，部分工具的窗口或自动压缩阈值调大了。跨期比较前可核对[当时的工具权限与上下文设置](../coding/README.md#正式做题时的限制)。
- **API 折合**按节目当时采用的模型、缓存和上下文费率估算。**实扣**只列明确记录的 OpenRouter 扣费。订阅支出、API 标价和实际扣费口径不同，分开看。编译、跑裁判和制作视频的费用均未计入。
- **用时 / 限时**是做题分钟数和最初分配的时限。合计为多人或多轮分钟数之和，并行做题时不能当作节目经过的时间。按公开值相加，不截掉超出时限的部分。
- **≈** 表示折算、估计或取整，**≥** 表示原记录给出的下限，**†** 表示合计含下限项或缺用量的记录，仅把已列数值相加。若同时含估计或取整，合计也有误差。**—** 表示未提供或不适用。金额相加后再显示，不补算缺失用量。
- Token 含已记录的输入、缓存和输出。不同工具的计数和缓存方式不同。估算标记沿用原资料，可能涉及用量或费率。表中按节目使用的名称列人，同名选手跨游戏或轮次可能换过模型，详见[版本记录](../coding/VERSIONS.md)。""")

    sections.append("""## 链球大战

[第一期成绩](chain.md#第一期上半场) · [回到总表](#选手编程用量与费用)

Astra 上半场用 GPT-6.2，下半场用 GPT-6.3，个人合计包含两个版本。时长取编程窗口，费用计入续跑，并区分缓存和长上下文。Kimi 上半场只有部分记录。""" + "\n\n" + details("chain", data, names))
    sections.append("""## 链球番外

[十人榜](chain.md#番外十人上半场) · [十二人榜](chain.md#番外十二人上半场) · [跨届挑战](#跨届挑战)

十人榜有 20 份编程记录。十二人榜沿用其中 19 份，新增 GPT-6.1 Sol 和 DeepSeek V4.1 Flash 1214 各两轮，MiniMax M4 另做一次下半场。合计 25 份。下面两表各自展示该榜采用的记录，**两表的合计不能直接相加**。Gemini 下半场的中断与续跑已合并。MiniMax 和 Qwen 采用实扣金额。

### 番外十人""" + "\n\n" + details("chain-10p", data, names))
    sections.append("### 番外十二人\n\n" + details("chain-12p", data, names))
    sections.append("""### 跨届挑战

[挑战成绩](chain.md#跨届挑战)中的九份程序全部复用，新增做题量为零。下表追溯对应的下半场用量。番外 MiniMax 用的是十人赛版本。""" + "\n\n" + details("chain-rematch", data, names))

    notes = {
        "escort": "三支队伍各四席，每席写一次程序。十轮比分、六张地图都来自同一批程序。用时含续跑，时限取首次开题。",
        "mech": "团体第二轮和单人双机共用一次做题时间，64 个出赛席位对应 32 份编程记录。中断后续跑的时间合并，时限只计一次。Qwen 用参考型号价格。Sol 对应的请求标识为 `gpt-6.1-sol`，表内沿用成绩页名称。",
        "smash": "节目用量表给出了两轮数据，第一轮没有可核实的成绩榜。两轮共用第二轮选手 ID。Token 以万为单位，部分只有下限。Astra 和 Argon 第二轮用时超过 40 分钟，按原记录列出。",
        "knockback": "两轮各打三种人数档，每轮每人只算一份创作。Gemini 的两轮均为下限，Qwen 为估计值。公开交卷只含第二轮。",
        "dungeon": "五档人数共用同一轮程序。Strong 是组织方基准，无模型用量。Argon 原记录限时 90 分钟。Qoder 的缓存拆分未知，Qwen、GLM、MiniMax 分别按缓存复用和输入全价计算区间，两端对应两种情景。",
        "element": "两轮各 12 名正式选手，单挑、四人局、八人局共用同一轮程序。"
                   f"按节目当时的 API 价折算，先加总再保留两位小数为 **{total(groups['element'], 'usd'):.2f} 美元**。"
                   f"节目先把每名选手的两轮合计保留两位小数，再相加得到 **{episode_sum:.2f} 美元**。"
                   "两种算法的差额来自舍入。\n\n"
                   "例如 Fable 两轮累计 33.0570982 美元，扣掉第一轮 20.2728902 美元，"
                   "第二轮为 12.784208 美元，本页显示 12.78。节目表列 12.79，相差 1 美分，具体原因未确认。两轮合计均为 33.06 美元。\n\n"
                   "Astra 和 Sol 按单次输入是否超过 272,000 Token 区分长上下文价格，DeepSeek 按当时的低谷时段计价。"
                   "千问的缓存读取价按输入价的 5% 估算。累计计数器在第二轮只取增量。"
                   "Step 沿用节目终表的输出列，未额外加上草表另列的 95,254 个推理 Token。豆包单列的推理量计入输出。"
                   "Neon 两轮和 Kimi、GLM 第二轮的部分请求没有用量记录。",
    }
    for key, note in notes.items():
        sections.append(f"## {TITLES[key]}\n\n[赛事成绩]({key}.md) · "
                        f"[回到总表](#选手编程用量与费用)\n\n{note}\n\n" + details(key, data, names))
    helium = data["element"]["r1"]["helium"]
    sections.append("""### Helium 补测

[赛后补测](element.md#helium-补测)只有第一轮，不排名。费用另按 [Gemini Helium 官方标准价](https://aistudio.google.com/docs/pricing#gemini-helium)补算（2026-12-20 UTC 核对）。每百万 Token 的未缓存输入、隐式缓存读取、含推理的输出分别为 1.50、0.075、7.50 美元。由于缺少生成会话标题的用量记录，Token 和费用都只列下限。

""" + table(HEADER, [line("Gemini 4 Helium", "补测", [helium])]))
    sections.append("""### Claude Opus 5.6 补测

[赛后补测](element.md#claude-opus-56-补测)只有第一轮，不排名。费用取自 Claude Code 按 API 标价给出的估算，与 Opus 5.5、Fable 的口径相同。

""" + table(HEADER, [line("Claude Opus 5.6", "补测", [data["element"]["r1"]["opus56"]])]))
    sections.append("""### 元素两轮的缓存构成

各列以 Token 为单位，读缓存占比按读缓存除以总 Token 计算。某轮没有单报写缓存时，两轮合计的该项也留空，不推断为零。漏报和估算标记见上表。

""" + breakdown(data, names, "element"))
    sections.append(f"## {TITLES['element-teams']}\n\n[赛事成绩](element-teams.md) · [回到总表](#选手编程用量与费用)\n\n"
                    + TEAMS_NOTE + "\n\n" + details("element-teams", data, names))
    sections.append("""### 团队赛的缓存构成

黄队和绿队的队员合并两轮，红队和蓝队只有淘汰赛一轮。

""" + breakdown(data, names, "element-teams"))
    sections.append(f"## {TITLES['siege']}\n\n[赛事成绩](siege.md) · [回到总表](#选手编程用量与费用)\n\n"
                    + SIEGE_NOTE + "\n\n" + details("siege", data, names))
    sections.append("""### 基地攻防的缓存构成

各行合并写程序和派兵两轮。Astra 只有写程序一轮。

""" + breakdown(data, names, "siege"))
    sections.append(f"""## 离线核对

在完整仓库根目录运行 `python selftest/render_effort.py`。只需 Python 3.10+ 标准库。脚本读取[公开用量](effort.json)、[编程轮次](../coding/records/)及[选手对照表](ledgers/)，检查选手、复用和分项，重新计算各表，与本页逐字节比对。更新数据后运行 `python selftest/render_effort.py --write` 生成此页。

这些公开数据可用于复算加总和核对归属。原始请求、订阅账单和完整对话不在这里，无法独立重算每次请求的单价或核实所有扣款。

effort.json 的 SHA-256 为 `{digest}`。""")
    return ("\n\n".join(sections) + "\n").encode("utf-8")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="从公开数据重新生成 results/effort.md")
    args = parser.parse_args(argv)
    raw = SOURCE.read_bytes()
    output = render(decode(raw), hashlib.sha256(raw).hexdigest())
    if args.write:
        REPORT.write_bytes(output)
    elif not REPORT.is_file() or REPORT.read_bytes() != output:
        parser.exit(1, "results/effort.md 与数据不一致。核对数据后可用 --write 重新生成。\n")
    print("OK: results/effort.md")


if __name__ == "__main__":
    main()
