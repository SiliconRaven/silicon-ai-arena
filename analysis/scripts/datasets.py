"""Versioned JSON format shared by the per-game offline analyses."""
import json
import math
import re

from analysis import GAMES, HERE


VERSION = 1
DATASETS = {
    "practice": {
        "chain": ("practice_run",),
        "element": ("practice_run",),
        "mech": ("game_summary", "task_summary"),
        "knockback": ("game_summary", "task_summary"),
        "escort": ("practice_summary", "run_snapshots", "suite"),
        "dungeon": ("coding_run", "seat_swap"),
        "smash": ("coding_end", "excluded_attempts"),
    },
    "faults": {
        "chain": ("deduplicated_stage",),
        "element": ("replay_group",),
        "mech": ("stage_summary", "player_summary"),
        "knockback": ("stage_summary", "player_summary"),
        "smash": ("stage_summary", "player_summary"),
        "escort": ("team_totals", "player_totals", "match_signal"),
        "dungeon": ("player_timing", "rerun_difference"),
    },
    "sensitivity": dict.fromkeys(GAMES, ("exclusion",)),
    "revisions": dict.fromkeys(("chain", "element", "mech", "knockback"), ("revision",)),
    "tools": dict.fromkeys(("chain", "element", "mech", "knockback", "escort"), ("tool_audit",)),
    "archive": {
        "chain": ("archive_run", "sample_pair", "historical_coverage"),
        "element": ("archive_run", "sample_pair"),
        "dungeon": ("archive_run", "version_overlap"),
    },
}
KEY = re.compile(r"[a-z][a-z0-9]*(?:_[a-z0-9]+)*")


def data_path(game, dataset):
    if game not in DATASETS.get(dataset, ()):
        raise ValueError(f"Unknown analysis dataset: {game}/{dataset}")
    return HERE / "game" / game / "data" / f"{dataset}.json"


def _object(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        raise ValueError("Duplicate JSON field")
    return obj


def _check_value(value, path):
    if isinstance(value, dict):
        for key, child in value.items():
            if not isinstance(key, str) or not KEY.fullmatch(key):
                raise ValueError(f"{path}: invalid field {key!r}")
            if key.endswith("_count") and (type(child) is not int or child < 0):
                raise ValueError(f"{path}.{key}: expected a nonnegative integer")
            _check_value(child, f"{path}.{key}")
    elif isinstance(value, list):
        for i, child in enumerate(value):
            if isinstance(child, list):
                raise ValueError(f"{path}: nested positional rows need named fields")
            _check_value(child, f"{path}[{i}]")
    elif isinstance(value, float):
        if not math.isfinite(value):
            raise ValueError(f"{path}: non-finite value")
    elif value is not None and not isinstance(value, (str, bool, int)):
        raise ValueError(f"{path}: invalid JSON value")


def validate(game, dataset, document):
    path = data_path(game, dataset)
    if (not isinstance(document, dict) or set(document) != {"schema_version", "game", "dataset", "records"}
            or type(document["schema_version"]) is not int or document["schema_version"] != VERSION
            or document["game"] != game or document["dataset"] != dataset):
        raise ValueError(f"{path}: header does not match the dataset")
    records = document["records"]
    if not isinstance(records, list) or not records:
        raise ValueError(f"{path}: expected a nonempty record list")
    for i, row in enumerate(records):
        if not isinstance(row, dict) or row.get("record_type") not in DATASETS[dataset][game]:
            raise ValueError(f"{path}: invalid record_type at record {i}")
        _check_value(row, f"{game}/{dataset}[{i}]")
    return records


def encode(game, dataset, records):
    doc = {"schema_version": VERSION, "game": game, "dataset": dataset, "records": records}
    validate(game, dataset, doc)
    return json.dumps(doc, ensure_ascii=False, indent=2, allow_nan=False) + "\n"


# Coding rounds published after the practice and tool datasets were extracted.
LATER_ROUNDS = {"ep1-opus56"}


def coding_records(game):
    """The coding records that the practice and tool datasets cover."""
    rows = json.loads((HERE.parent / "coding/records" / f"{game}.json").read_bytes())
    return [row for row in rows if row["round_id"] not in LATER_ROUNDS]


def load_records(game, dataset):
    doc = json.loads(data_path(game, dataset).read_bytes(), object_pairs_hook=_object)
    return validate(game, dataset, doc)


def main():
    total = 0
    for game, title in GAMES.items():
        counts = []
        for dataset, games in DATASETS.items():
            if game in games:
                rows = load_records(game, dataset)
                counts.append(f"{dataset} {len(rows)}")
        print(title, " · ".join(counts))
        total += len(counts)
    print(f"{total} 份 JSON 通过格式检查。数字为各文件的顶层记录数。")


if __name__ == "__main__":
    main()
