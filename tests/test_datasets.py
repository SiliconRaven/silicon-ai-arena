"""Keep the data files, reader, public dictionary and export list in sync."""
from collections import Counter, defaultdict
import json
import re
import unittest
from unittest.mock import patch

from analysis import GAMES, HERE, datasets, overview
from selftest.export_selftest import ANALYSIS


# A new text field needs review before publication, including strings inside lists.
PUBLIC_TEXT_FIELDS = set("""
    game dataset record_type stage stage_id team player_id player_name task_id run_id run_ids
    archive_id match_id match_id_prefix harness end_reason status reason sample score_field
    package opponent_role direction down_causes board dimension excluded first second
    positive_after_candidate positive_after_last_candidate zero_exit_after_candidate
""".split())


def text_fields(value, field=None):
    if isinstance(value, dict):
        for key, child in value.items():
            yield from text_fields(child, key)
    elif isinstance(value, list):
        for child in value:
            yield from text_fields(child, field)
    elif isinstance(value, str):
        yield field, value


def collect_types(value, types):
    if isinstance(value, dict):
        for key, child in value.items():
            if child is not None:
                kind = type(child)
                types[key].add("number" if kind in (float, int) else kind.__name__)
            collect_types(child, types)
    elif isinstance(value, list):
        for child in value:
            collect_types(child, types)


class DatasetTests(unittest.TestCase):
    def setUp(self):
        self.document = {"schema_version": 1, "game": "chain", "dataset": "practice",
                         "records": [{"record_type": "practice_run"}]}

    def test_require_the_correct_header_and_record_type(self):
        for edit in ({"schema_version": True}, {"schema_version": 2}, {"game": "element"},
                     {"dataset": "tools"}, {"extra": 0}, {"records": {}}, {"records": []},
                     {"records": [[1, 2]]}, {"records": [{}]}, {"records": [{"record_type": "suite"}]}):
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                datasets.validate("chain", "practice", {**self.document, **edit})
        with self.assertRaises(ValueError):
            datasets.data_path("smash", "revisions")

    def test_reject_ambiguous_values_at_any_depth(self):
        for obj in ({"runId": "id"}, {"x": float("inf")}, {"score": float("nan")},
                    {"rows": [[1, 2]]}, {"fault_count": -1}, {"fault_count": True}):
            with self.subTest(obj=obj), self.assertRaises(ValueError):
                datasets.encode("chain", "practice", [{"record_type": "practice_run", "practices": [obj]}])
        with patch.object(datasets, "data_path") as path:
            path.return_value.read_bytes.return_value = b'{"a": {"b": 1, "b": 2}}'
            with self.assertRaisesRegex(ValueError, "Duplicate"):
                datasets.load_records("chain", "practice")

    def test_public_inventory_fields_and_types(self):
        dictionary = (HERE / "DATA_SCHEMA.md").read_text(encoding="utf-8")
        names = set(re.findall(r"`([a-z0-9_]+)`", dictionary))
        links = re.findall(r"\[(\d+)\]\((game/\w+/data/\w+\.json)\)", dictionary)
        inventory, types = {}, defaultdict(set)
        for dataset, games in datasets.DATASETS.items():
            for game, expected_types in games.items():
                path = datasets.data_path(game, dataset)
                records = datasets.load_records(game, dataset)
                inventory[path.relative_to(HERE).as_posix()] = len(records)
                self.assertEqual(set(expected_types), {r["record_type"] for r in records})
                self.assertFalse(set(expected_types) - names)
                text = datasets.encode(game, dataset, records)
                self.assertEqual(path.read_bytes(), text.encode("utf-8"))
                collect_types(json.loads(text), types)
        self.assertFalse(set(types) - names)
        self.assertFalse({key: kinds for key, kinds in types.items() if len(kinds) > 1})
        self.assertCountEqual(links, [(str(size), path) for path, size in inventory.items()])
        self.assertEqual(set(inventory), {name for name in ANALYSIS if name.endswith(".json")})
        self.assertFalse(any(name.startswith("data/") for name in ANALYSIS))

    def test_public_text_and_run_identifiers(self):
        for game in GAMES:
            index = json.loads((HERE.parent / "coding" / "records" / f"{game}.json").read_bytes())
            tasks = {r["coding_round_ids"][0] for r in index}
            runs = {run for r in index for run in r["coding_round_ids"]}
            for name, games in datasets.DATASETS.items():
                if game not in games:
                    continue
                for i, row in enumerate(datasets.load_records(game, name)):
                    for field, value in text_fields(row):
                        # Do not echo a potentially private value in a failed test.
                        context = f"Review {game}/{name} record {i}, field {field}"
                        self.assertTrue(field in PUBLIC_TEXT_FIELDS, context)
                        self.assertFalse(re.search(r"[\\/:@\r\n]", value), context)
                        if field == "task_id":
                            self.assertTrue(value in tasks, context)
                        elif field == "archive_id":
                            self.assertTrue(game == "dungeon" and name == "archive" and
                                            re.fullmatch(r"dungeon-archive-\d{2}", value), context)
                        elif field in ("run_id", "run_ids"):
                            alias = (name == "archive" and game in ("chain", "element")
                                     and re.fullmatch(rf"archive-{game}-\d{{2}}", value))
                            self.assertTrue(value in runs or alias, context)

    def test_example_and_revision_filters(self):
        dictionary = (HERE / "DATA_SCHEMA.md").read_text(encoding="utf-8")
        example = json.loads(dictionary.split("```json\n", 1)[1].split("```", 1)[0])
        rows = datasets.load_records("chain", "revisions")
        self.assertEqual(datasets.validate("chain", "revisions", example), rows[:1])
        edits = [r for r in rows if r["source_changed"] and r["matched_games"] > 0]
        self.assertEqual((len({r["task_id"] for r in edits}), len(edits)), (28, 213))
        self.assertEqual(Counter(r["direction"] for r in edits), {"up": 121, "flat": 11, "down": 81})
        self.assertIn("`28 213`", dictionary)
        self.assertIn("`121 11 81`", dictionary)

    def test_documented_revision_counts(self):
        dictionary = (HERE / "DATA_SCHEMA.md").read_text(encoding="utf-8")
        for game in datasets.DATASETS["revisions"]:
            rows = datasets.load_records(game, "revisions")
            matched = sum(r["matched_games"] > 0 for r in rows)
            counted = sum(map(len, overview.by_task(game, rows)))
            self.assertIn(f"| {GAMES[game]} | {len(rows)} | {matched} | {counted} |", dictionary)

    def test_bad_revision_links_and_missing_results(self):
        rows = datasets.load_records("mech", "revisions")
        self.assertEqual(overview.describe(overview.by_task("mech", rows)),
                         overview.describe(overview.by_task("mech", rows[::-1])))
        for field, value in (("revision_index", 0), ("source_changed", 1), ("matched_games", True),
                             ("run_id", "unrelated"), ("task_id", "unknown"), ("player_id", "unknown")):
            with self.subTest(field=field), self.assertRaises(ValueError):
                overview.by_task("mech", [{**rows[0], field: value}, *rows[1:]])
        with self.assertRaises(ValueError):
            overview.by_task("mech", rows + [rows[0]])
        missing = next(r for r in rows if r["matched_games"] == 0)
        missing.update(score_delta_sum=0, score_delta_mean=0, direction="flat")
        with self.assertRaises(ValueError):
            overview.by_task("mech", rows)
