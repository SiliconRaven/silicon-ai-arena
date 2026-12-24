import unittest

from analysis import element_faults as audit


class ElementFaultsTests(unittest.TestCase):
    def setUp(self):
        self.summary = audit.by_group(audit.load_records("element", "faults"))

    def test_misplaced_or_duplicate_group(self):
        rows = audit.load_records("element", "faults")
        with self.assertRaises(ValueError):
            audit.by_group(rows + [rows[0]])
        with self.assertRaises(ValueError):
            audit.by_group([dict(rows[0], stage_id="helium"), *rows[1:]])

    def test_requires_full_coverage(self):
        self.summary["r2-1004-m"]["match_count"] -= 1
        with self.assertRaises(ValueError):
            audit.validate(self.summary)
        del self.summary["r2-1004-m"]
        with self.assertRaises(ValueError):
            audit.validate(self.summary)

    def test_cannot_infer_zero_per_player_if_incidents_exist(self):
        for field in ("fault_count", "affected_match_count", "quarantined_match_count"):
            with self.subTest(field=field):
                row = self.summary["r1-m"]
                row[field] = 1
                with self.assertRaises(ValueError):
                    audit.validate(self.summary)
                row[field] = 0

    def test_ledger_denominators(self):
        audit.validate(self.summary)
        self.assertEqual(audit.exposures("r1"), dict.fromkeys(range(12), 21120))
        self.assertEqual(audit.exposures("r2"), dict.fromkeys(range(12), 60720))
        supplement = audit.exposures("helium")
        self.assertEqual(supplement[12], 44736)
        self.assertEqual(supplement.total(), 1440 * 2 + 5280 * 4 + 38016 * 8)
        supplement = audit.exposures("opus56")
        self.assertEqual(supplement[13], 29016)
        self.assertEqual(supplement.total(), 1560 * 2 + 6864 * 4 + 20592 * 8)
