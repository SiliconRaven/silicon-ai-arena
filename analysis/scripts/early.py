"""Audit anonymized version and practice counts without running entrants."""
import argparse
import json
import subprocess
import sys

from analysis import HERE

ROOT = HERE.parent
ENDS = {"explicit_finish": "主动结束", "harness_exited": "运行器退出",
        "harness_failed": "运行器失败", "hard_limit": "达到硬限",
        "resume_failed": "恢复失败", "organizer_fallback_handoff": "主办方兜底交接"}


def load():
    return json.loads((HERE / "data" / "early.json").read_bytes())


def check(ok, label):
    if not ok:
        raise ValueError(label)


def count(v):
    return v["online"] + v["local"]


def validate(data):
    roster = json.loads((ROOT / "games/ai-dungeon/entrants/roster.json").read_bytes())
    teams = data["dungeon"]
    check({x["id"]: x["version"] for x in roster} ==
          {k: "v" + str(t["final"]) for k, t in teams.items()}, "交卷")
    for k, t in teams.items():
        vs = t["versions"]
        check(1 <= t["final"] <= len(vs), k)
        prev = 0
        for v in vs:
            check(v["at"] >= prev and all(type(v[f]) is int and v[f] >= 0
                  for f in ("online", "local", "first", "last", "added", "removed")), k)
            check(v["first"] + v["last"] <= count(v) == sum(v["sizes"].values()), k)
            prev = v["at"]
        for at, size, results in t["batches"]:
            check(at >= 0 and size >= 2 and all(1 <= r <= size for _, r, _ in results), k)
    versions = [v for t in teams.values() for v in t["versions"]]
    batches = [b for t in teams.values() for b in t["batches"]]
    check((len(versions), len(batches), sum(len(b[2]) for b in batches)) ==
          (133, 128, 338), "时间线")
    check([sum(v[f] for v in versions) for f in ("online", "local", "first", "last")]
          == [452, 415, 366, 237], "版本统计")
    pairs = data["sol_pairs"]
    check([s for s, _, _ in pairs] == list(range(111, 123)) and
          all(a in (6, 9) and b in (6, 9) for _, a, b in pairs), "换座")
    check(data["smash_excluded"] == 1076, "旧赛")
    effort = json.loads((ROOT / "results/effort.json").read_bytes())["smash"]
    board = json.loads((ROOT / "results/ledgers/smash/standings.json").read_bytes())
    second = board["rounds"]["r2"]
    check(set(effort["r1"]) == set(effort["r2"]) == set(data["smash_end"]) ==
          {x["player"] for x in second["standings"]} and second["matches"] == 2640, "全明星名单")
    return {x["id"]: x["name"] for x in roster}, effort, board


def practice_sections() -> dict[str, str]:
    data = load()
    names, effort, board = validate(data)
    teams = data["dungeon"]
    rows = [
            "9 人共 133 个版本。按相邻版本的文件逐行比较，首次出现的版本不计增删。"
            "改动含配置和最终未选用的尝试，同一行反复修改会反复计数。"
            "提取时核验了所有版本清单内的文件散列，9 份交卷均与[公开名单](../../games/ai-dungeon/entrants/roster.json)一致。", "",
            "|选手|交卷 / 版本数|累计增 / 删行|服务 / 本地出场|第一 / 末位|时间线批 / 局|结束记录|[综合分](../../results/dungeon.md)|",
            "|---|---:|---:|---:|---:|---:|---|---:|"]
    for k, t in teams.items():
        vs, bs = t["versions"], t["batches"]
        totals = [sum(v[f] for v in vs) for f in ("added", "removed", "online", "local", "first", "last")]
        a, b, c, d, e, f = totals
        rows.append(f"|{names[k]}|v{t['final']} / {len(vs)}|{a} / {b}|{c} / {d}|{e} / {f}|"
                    f"{len(bs)} / {sum(len(x[2]) for x in bs)}|{ENDS[t['end']]}|{t['score']:.2f}|")
    vs = [v for t in teams.values() for v in t["versions"]]
    last = [v for v in vs if count(v) and v["last"] == count(v)]
    rows += ["", "版本档案共 867 次出场（服务 452、本地 415），其中 366 次第一、237 次末位。"
             "19 个版本曾作为自己的对手，其中 4 个只以对手身份参与服务练习，合计记了 31 次服务出场。节目时间线另有 128 批、338 局服务练习，与用量表逐人相符。"
             "时间线按比赛计，版本表可把同场多席分别计入。缺少完整逐局关联，不能把差额全解释为自我对战。例如 Argon 时间线多出一次早期练习。不能相加或按时间强配版本。", "",
             f"{len(last)} 个版本在所记练习中每次都垫底，其中 {sum(count(v)==1 for v in last)} 个只观察到一场。"
             "人数、对手和出场次数不同，不能按胜率变化判定修改有效。Opus、DeepSeek 和 GLM 都选用了较早版本，"
             "后续版本可能只是实验。Argon 曾中断并续跑，运行器失败记录与成功交卷可以同时成立。", "",
             "### 首版到交卷", "",
             "每格依次列出场、第一、末位次数。交卷首次出现的时间不代表停止开发的时间。", "",
             "|选手|首版|交卷|交卷首次出现（分钟）|之后出现的新版本数|",
             "|---|---:|---:|---:|---:|"]
    for k, t in teams.items():
        first, final = t["versions"][0], t["versions"][t["final"] - 1]
        cells = [f"{count(v)} / {v['first']} / {v['last']}" for v in (first, final)]
        rows.append(f"|{names[k]}|{cells[0]}|{cells[1]}|{final['at']:.2f}|{len(t['versions'])-t['final']}|")
    rows += ["", "### 哪些变化有对照", ""]
    pairs = data["sol_pairs"]
    a = sum(x == 9 for _, x, _ in pairs)
    b = sum(y == 9 for _, _, y in pairs)
    rows += [f"- Sol 的 v9 与 v6 用 12 个种子各打两次并交换座位。v9 坐第一席胜 {a} 场，坐第二席胜 {b} 场，"
             f"合计 {a+b}/24。{sum(x!=y for _,x,y in pairs)} 组换座后胜方改变。只看一种座次会得出相反判断。",
             "- Argon 在八人局种子 4 上，v3 到 v6 的名次依次为 " +
             "、".join(str(rank) for v in teams["argon"]["versions"]
                      for n, seed, rank, _ in v["detail"] if n == 8 and seed == 4) +
             "。未核实阵容和座次固定，只能描述这四次结果。", "",
             "[脱敏数据](../data/early.json)的 versions 按 v1 起顺序排列，at 为分钟，"
             "sizes 按人数统计出场，own_opponent 为 1 表示兼作对手、2 表示仅作对手，"
             "detail 每行依次为人数、种子、名次、分数。"
             "batches 每批依次为分钟、人数和各局的种子、名次、分数。sol_pairs 记录种子和 v9 先坐第一席再坐第二席时的胜方版本。",
             "公开名单可复核交卷版本，未公开的原始档案无法据此重新提取。"]
    dungeon = "\n".join(rows)
    second = board["rounds"]["r2"]
    rows = [
             "已查两轮用量、控制器的旧赛及正式赛交卷与赛程记录、历史文件索引中的开发工作区、Linux 运行存档及公开版。设备测试与演示历史无法对应到两轮选手，已排除。两轮各 11 席。[用量表](../../results/effort.md#全明星大乱斗)按第一轮 60 分钟、第二轮 40 分钟记录。"
             "金额为 API 折合美元估值，≥ 表示下限。第一轮只找到用量与总行数，未找到能核实的交卷、练习或赛果。"
             "第二轮有最终交卷及结束状态，缺少连续的中间版本。", "",
             "|选手|行数 1 → 2|净变化|分钟 1 → 2|美元 1 → 2|第二轮结束记录|[第二轮名次](../../results/smash.md)|",
             "|---|---:|---:|---:|---:|---|---:|"]
    for row in second["standings"]:
        k = row["player"]
        x, y = effort["r1"][k], effort["r2"][k]
        cost = " → ".join(("≥" if item.get("usdFloor") else "") + f"{item['usd']:.2f}" for item in (x, y))
        rows.append(f"|{board['players'][k]}|{x['lines']} → {y['lines']}|{y['lines']-x['lines']:+}|"
                    f"{x['minutes']} → {y['minutes']}|{cost}|{ENDS[data['smash_end'][k]]}|{row['rank']}|")
    rows += ["", "9 人行数增加，混元持平，豆包减少 138 行。净变化不能反映重写量，也无法推断成绩提高。"
             "Astra、Argon 的记录均超过 40 分钟，只有 Astra 标为硬限。GLM 恢复失败和 Sol 兜底交接后均有正式成绩。", "",
             "两轮用量、第二轮榜单与[脱敏结束记录](../data/early.json)按名单核对。"]
    return {"机器人小队": dungeon, "全明星大乱斗": "\n".join(rows)}


def fault_sections() -> dict[str, str]:
    data = load()
    names, _, _ = validate(data)
    teams = data["dungeon"]
    rows = [
             "按单位耗时超过预算份额的计时表统计。整进程故障另取工程汇总，二者可能重合。其余五人两项均为零。", "",
             "|选手|超份额步数|涉及场次 / 2,988|整进程故障|", "|---|---:|---:|---:|"]
    for k, t in teams.items():
        if t["over"] or t["faults"]:
            rows.append(f"|{names[k]}|{t['over']}|{t['over_games']}|{t['faults']}|")
    rr = data["rerun"]
    rows += ["", f"Kimi 的工程汇总记 {teams['kimi']['engineering_over']} 次，"
             "与计时表相差 1 次，涉及场次相同。未找到本届完整原始逐回合记录来消解差异。"
             f"重跑差异表的 {len(rr)} 局中，{sum(x[1] for x in rr)} 局冠军改变，"
             f"其中 {sum(x[1] and x[2] for x in rr)} 局原赛标注了故障席位。"
             "差异表只收有变化的场次，无法据此估算全部重跑的变化率或归因给某位选手。", "",
             "[脱敏数据](../data/early.json)中 rerun 记录人数、冠军是否改变、原赛是否标注故障。"]
    smash = (
             "旧赛尝试的 1,076 条失败记录均因加载器拒绝版本元数据文件。逐人剔除该文件后，"
             "11 份旧赛交卷均与正式赛及公开文件逐字节相同。旧赛单列，不计入选手故障或第二轮 2,640 局。"
             "可核对[剔除条数](../data/early.json)和第二轮榜单。旧赛文件未公开，无法据此重做字节比对。")
    return {"机器人小队": "\n".join(rows), "全明星大乱斗": smash}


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
