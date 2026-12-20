"""Rebuild or check all seven game reports and the shared sensitivity CSV."""
import argparse

from analysis import GAMES, HERE, report_header
from analysis import rotation, rounds, stability


def render():
    sensitivity, csv = stability.sections()
    comparisons = rounds.sections()
    rotations = rotation.sections()
    if not (GAMES.keys() == sensitivity.keys() == comparisons.keys() == rotations.keys()):
        raise ValueError("赛程与成绩章节覆盖的游戏不符")
    reports = {"data/sensitivity.csv": csv}
    for game in GAMES:
        reports[f"{game}/RESULTS.md"] = f"""{report_header(game, 'RESULTS')}

[正式赛跨轮比较](#正式赛跨轮比较) · [地图与对手敏感性](#地图与对手敏感性) · [同组换位成绩](#同组换位成绩) · [复核方法](#复核方法)

## 正式赛跨轮比较

{comparisons[game].strip()}

## 地图与对手敏感性

{sensitivity[game]}

## 同组换位成绩

{rotations[game].strip()}

## 复核方法

[七款游戏逐次结果 CSV](../data/sensitivity.csv) 每行是一张榜的一次有效剔除。map 表示地图单元，opponent 表示对手。分数为链球原始场均（网页分除以 100）、推车总积分、机甲得分率（0 到 1），其余为各档场均的加权分。CSV 最多保留十位小数，排名在导出前确定。末两列是发生换位的人或队数及最大位移。

在仓库根目录执行 `python -m analysis.outcomes` 只读核对七页和 CSV，追加 `--write` 重建。完整账本校验另见 `python -m arena.verify_results`。复算只使用既有赛果和记录，不重新比赛或调用模型。
"""
    return reports


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true", help="重建全部游戏页和 CSV")
    args = parser.parse_args(argv)
    for name, body in render().items():
        path = HERE / name
        if args.write:
            path.parent.mkdir(exist_ok=True)
            if not path.exists() or path.read_text(encoding="utf-8") != body:
                path.write_text(body, encoding="utf-8", newline="\n")
        elif not path.exists() or path.read_text(encoding="utf-8") != body:
            parser.exit(1, f"{name} 与账本复算结果不一致。\n")
        print(f"{name} OK")


if __name__ == "__main__":
    main()
