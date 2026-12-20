import unittest

from analysis.rotation import GroupTable, chain_ends, strict_ends


class RotationTests(unittest.TestCase):
    def test_require_exact_rotations_per_seed(self):
        table = GroupTable("test")
        for seed, order in [(1, "ab"), (2, "ba"), (3, "ab"), (3, "ab")]:
            table.add({"map": 0, "seed": seed}, order, (0, 1))
        totals, counts = table.tally()
        self.assertEqual(totals["incomplete"], 3)
        self.assertEqual(counts["a"]["groups"], 0)

    def test_follow_player_after_swap(self):
        table = GroupTable("test")
        for seed, second in [(1, (0, 1)), (2, (1, 0)), (3, None)]:
            row = {"map": 0, "seed": seed}
            table.add(row, "ab", (0, 1))
            table.add(row, "ba", second)
        totals, counts = table.tally()
        self.assertEqual(totals["ambiguous"], 1)
        self.assertEqual(counts["a"]["first"], 1)
        self.assertEqual(counts["b"]["last"], 1)
        self.assertEqual(counts["a"]["both"], 1)

    def test_tied_ends(self):
        self.assertEqual(strict_ends([2, 1, 2]), (1, None))
        self.assertEqual(chain_ends({"ranks": [1, 0, 2, 3], "scores": [5/6, 5/6, 2/6, 0]}),
                         (None, 3))

    def test_draw_breaks_sweep(self):
        table = GroupTable("test", "mech")
        for order in ["ab", "ba"]:
            for lane in ["parallel", "crossed"]:
                table.add({"map": 0, "seed": 1, "lanes": lane}, order,
                          (None, None) if lane == "crossed" else (0, 1))
        _, counts = table.tally()
        self.assertEqual(counts["a"]["draw"], 1)
        self.assertEqual(counts["b"]["both"], 1)
        self.assertEqual(counts["b"]["last"], 0)
