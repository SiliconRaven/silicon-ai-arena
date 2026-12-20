import re
import unittest

from analysis import practice


class PracticeTests(unittest.TestCase):
    def test_published_reports(self):
        pages = practice.render()
        self.assertEqual(list(pages), ["chain", "element", "mech", "knockback",
                                       "escort", "dungeon", "smash"])
        for slug, body in pages.items():
            with self.subTest(game=slug):
                path = practice.HERE / "game" / slug / "PRACTICE.md"
                self.assertEqual(path.read_text(encoding="utf8"), body)
                self.assertEqual(re.findall(r"^# (.+)$", body, re.M),
                                 [f"{practice.GAMES[slug]} · 代码迭代与练习"])
                self.assertNotRegex(body, r"(?m)^####")
                self.assertEqual(body.splitlines()[2],
                                 "[分析首页](../../README.md) · [赛中故障](FAULTS.md) · "
                                 f"[赛程与成绩](RESULTS.md) · [正式比分](../../../results/{slug}.md) · "
                                 "[本游戏数据](data/) · [字段说明](../../DATA_SCHEMA.md)")
                for anchor in re.findall(r"\]\(#([^)]+)\)", body):
                    self.assertIn(f"## {anchor}\n", body)

    def test_supplements_stay_with_their_games(self):
        pages = practice.render()
        for slug, phrase in [("chain", "链球番外旧样本"), ("element", "元素早期样本"),
                             ("dungeon", "额外编程记录")]:
            self.assertEqual([key for key, text in pages.items() if phrase in text], [slug])
