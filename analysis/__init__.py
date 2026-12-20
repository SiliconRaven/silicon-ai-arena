"""Read-only, offline analysis of archived AI Arena results."""
from pathlib import Path

HERE = Path(__file__).resolve().parent
# Keep python -m analysis.<name> and package imports stable after grouping scripts.
__path__.append(str(HERE / "scripts"))

GAMES = {
    "chain": "链球大战", "element": "元素反应乱斗", "mech": "机甲大战", "knockback": "击退擂台",
    "escort": "推车护送", "dungeon": "机器人小队", "smash": "全明星大乱斗",
}
PAGES = {"PRACTICE": "代码迭代与练习", "FAULTS": "赛中故障", "RESULTS": "赛程与成绩"}


def report_header(game, page):
    links = ["[分析首页](../../README.md)"]
    links.extend(f"[{label}]({name}.md)" for name, label in PAGES.items() if name != page)
    links.append(f"[正式比分](../../../results/{game}.md)")
    links.extend(("[本游戏数据](data/)", "[字段说明](../../DATA_SCHEMA.md)"))
    return f"# {GAMES[game]} · {PAGES[page]}\n\n" + " · ".join(links)
