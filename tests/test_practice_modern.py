import unittest
from unittest.mock import patch

from analysis import practice as unified
from analysis import practice_modern as pm


class PracticeModernTests(unittest.TestCase):
    def test_public_archive(self):
        sections = pm.sections()
        for slug in ("chain", "element"):
            page = (unified.HERE / "game" / slug / "PRACTICE.md").read_text(encoding="utf8")
            self.assertIn(sections[unified.GAMES[slug]].strip(), page)
        report = "\n".join(sections.values())
        for expected in ("811/174 | 637/599", "1220/673 | 547/542",
                         "121/11/81 | 31/7/24", "101/21/67 | 0/0/0",
                         "60/3/35，逐局升/平/降 375/270/293",
                         "119/14/80", "59/5/34", "4/1/0，逐局升/平/降 14/16/6"):
            self.assertIn(expected, report)

    def test_filter_and_precision(self):
        def batch(v, condition, units, strong=True):
            games = [dict(score=units/10000, rank=1, down_causes=[None], kills=0, rejected_casts=None)]
            return dict(version_id=v, status="ok", condition_id=condition,
                        complete_conditions=strong, games=games)

        rows = [batch(1, 1, 0), dict(version_id=2, status="bad_request", games=[]),
                batch(2, 1, 1), batch(2, 1, 1), batch(3, 2, 3, False), batch(4, 2, 2, False)]
        c = pm.measure(dict(practices=rows, copied_ok=1, copied_no_result=0), "chain")
        self.assertEqual((c["edges"], c["same"], c["changed"]), (4, 1, 1))
        self.assertEqual((c["S+"], c["W-"], c["raw"]), (1, 1, 7))
        self.assertIn("0/1/0", pm.effect(c))

    def test_mismatched_game_counts(self):
        with self.assertRaises(ValueError):
            pm.compare({}, [{"score": 1}], [{"score": 2}, {"score": 3}], "S")
        with self.assertRaises(ValueError):
            pm.units(1.00001)

    def test_run_identity_and_order(self):
        runs = pm.load("chain")
        rows = list(reversed(runs.values()))
        with patch.object(pm, "load_records", return_value=rows):
            self.assertEqual(pm.load("chain"), runs)
            rows[0]["task_id"] = "missing"
            with self.assertRaises(ValueError):
                pm.load("chain")

    def test_revision_values_and_supplements(self):
        runs = pm.load("element")
        rows = pm.load_records("element", "revisions")
        self.assertEqual([sum(r["player_id"] == p for r in rows) for p in ("helium", "opus56")], [5, 4])
        self.assertEqual(len(rows), 198)
        pm.verify_revisions("element", runs, rows[::-1])
        for field, value in (("after_practice_id", -1), ("source_changed", 1),
                             ("direction", "unknown"), ("score_delta_mean", 999)):
            with self.subTest(field=field), self.assertRaises(ValueError):
                pm.verify_revisions("element", runs, [dict(rows[0], **{field: value}), *rows[1:]])

    def test_score_source_and_cast_applicability(self):
        for game, invalid in (("chain", 0), ("element", None)):
            rows = pm.load_records(game, "practice")
            with patch.object(pm, "load_records", return_value=rows):
                rows[0]["score_field"] = "points"
                with self.assertRaises(ValueError):
                    pm.load(game)
                rows[0]["score_field"] = "score"
                match = next(m for r in rows for p in r["practices"] for m in p["games"])
                match["rejected_casts"] = invalid
                with self.assertRaises(ValueError):
                    pm.load(game)

    def test_rank_is_one_based(self):
        for archived in (False, True):
            batch = dict(practice_id=1, version_id=1, status="ok", condition_id=1,
                         complete_conditions=True, games=[dict(score=0, rank=0)])
            with self.assertRaisesRegex(ValueError, "invalid rank"):
                pm.validate_batches([batch], "chain", archived=archived)
