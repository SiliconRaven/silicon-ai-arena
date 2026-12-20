import unittest
from unittest.mock import patch

from analysis import practice as unified
from analysis import extra_practice as ep


class ExtraPracticeTests(unittest.TestCase):
    def test_public_reconciliation(self):
        sections = ep.sections()
        for slug in ("chain", "element"):
            page = (unified.HERE / "game" / slug / "PRACTICE.md").read_text(encoding="utf8")
            self.assertIn(sections[unified.GAMES[slug]].strip(), page)
        text = "\n".join(sections.values())
        for token in ("47/8/28", "25/2/15", "27/2/17", "2/5/1", "7/0/4",
                      "10 对（100 组", "8 对（76 组", "318 组"):
            self.assertIn(token, text)

    def test_duplicate_or_nonadjacent_reference(self):
        runs, samples, _ = ep.archive("element")
        ref = samples["cup"][0]
        with self.assertRaises(ValueError):
            ep.sample_pairs(runs, [ref, ref])
        with self.assertRaises(ValueError):
            ep.sample_pairs(runs, [dict(ref, after_practice_id=ref["after_practice_id"] + 1)])
        with self.assertRaises(ValueError):
            ep.sample_pairs(runs, [dict(ref, run_id="missing")])

    def test_same_version_and_schedule_change(self):
        seq = [dict(practice_id=i, status="ok", version_id=v, condition_id=i)
               for i, v in enumerate([1, 1, 2], 1)]
        result = ep.summarize(ep.all_refs({"demo": dict(practices=seq)}))
        self.assertEqual((result["same"], result["changed"], result["S"]), (1, 1, 0))

    def test_archive_score_field(self):
        rows = ep.load_records("element", "archive")
        run = next(r for r in rows if r["record_type"] == "archive_run")
        self.assertEqual(run["score_field"], "points")
        run["score_field"] = "score"
        with patch.object(ep, "load_records", return_value=rows), self.assertRaises(ValueError):
            ep.archive("element")
