import json
import unittest

from analysis import element_faults as audit


class ElementFaultsTests(unittest.TestCase):
    def setUp(self):
        self.summary = json.loads(audit.SUMMARY.read_bytes())

    def test_requires_full_coverage(self):
        self.summary["r2-1004"]["games"] -= 1
        with self.assertRaises(ValueError):
            audit.validate(self.summary)
        del self.summary["r2-1004"]
        with self.assertRaises(ValueError):
            audit.validate(self.summary)

    def test_cannot_infer_zero_per_player_if_incidents_exist(self):
        for field in ("events", "affected", "quarantined"):
            with self.subTest(field=field):
                row = self.summary["r1"]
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
