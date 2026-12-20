"""Render and verify the seven games' practice and revision records."""
import argparse
import json

from analysis import GAMES, HERE, report_header
from . import early, escort, extra_dungeon, extra_practice, practice_legacy, practice_modern, revisions


def join_sections(*parts):
    return "\n\n".join(part.strip() for part in parts if part.strip())


def sections():
    bodies = practice_modern.sections()
    historical = revisions.report(json.loads((HERE / "data" / "revisions.json").read_bytes()))
    bodies["链球大战"] = join_sections(bodies["链球大战"], historical)
    for game, extra in extra_practice.sections().items():
        bodies[game] = join_sections(bodies[game], extra)
    bodies.update(practice_legacy.sections(json.loads(practice_legacy.DATA.read_bytes())))
    bodies["推车护送"] = escort.practice_section()
    bodies.update(early.practice_sections())
    bodies["机器人小队"] = join_sections(bodies["机器人小队"], extra_dungeon.render(extra_dungeon.load()))
    for game in ("推车护送", "机器人小队", "全明星大乱斗"):
        bodies[game] = join_sections("## 编程与练习记录", bodies[game])
    if set(bodies) != set(GAMES.values()):
        raise ValueError("practice game coverage changed")
    for game, body in bodies.items():
        if not body.strip() or any(line.startswith(("# ", "####")) for line in body.splitlines()):
            raise ValueError(f"invalid practice section for {game}")
    return bodies


def render():
    from .cases import practice_notes
    from .tool_failures import game_section

    bodies = sections()
    return {
        slug: join_sections(
            report_header(slug, "PRACTICE"),
            bodies[game],
            game_section(slug),
            practice_notes(slug),
            "## 离线核对",
            "在仓库根目录运行 `python -m analysis.practice`，用公开数据只读核对七款游戏的练习报告。"
            "加 `--write` 重建七份报告。",
        ) + "\n"
        for slug, game in GAMES.items()
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write", action="store_true")
    args = parser.parse_args()
    for slug, text in render().items():
        report = HERE / slug / "PRACTICE.md"
        if args.write:
            report.parent.mkdir(exist_ok=True)
            report.write_text(text, encoding="utf8", newline="\n")
        if report.read_text(encoding="utf8") != text:
            raise SystemExit(f"{slug}/PRACTICE.md differs from recomputed results")
        print(f"{slug}/PRACTICE.md OK")


if __name__ == "__main__":
    main()
