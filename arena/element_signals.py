"""Optional replay captions from the exact program compiled for each seat."""
from __future__ import annotations

from dataclasses import dataclass
from functools import lru_cache
import io
import json
import re

PREFIX = b"// @element-signal "
TEAM_PREFIX = b"// @element-team-signal "
BITS = 24
FULL = (1 << BITS) - 1
FIELD = re.compile(r"{([A-Za-z_][A-Za-z_0-9]*)}")


@dataclass(frozen=True)
class Rule:
    mask: int
    word: int
    text: str
    fields: dict[str, list]
    shared: bool


def _parse(line: bytes, shared: bool) -> Rule:
    obj = json.loads(line.decode("utf-8"))
    if not isinstance(obj, dict) or obj.keys() - {"word", "mask", "text", "fields"}:
        raise ValueError
    mask, word = obj.get("mask", FULL), obj.get("word")
    if type(mask) is not int or type(word) is not int or not 0 <= mask <= FULL or word & ~mask:
        raise ValueError
    text, fields = obj.get("text"), obj.get("fields", {})
    if not isinstance(text, str) or not text.strip() or len(text) > 160 or not text.isprintable():
        raise ValueError
    if not isinstance(fields, dict) or set(FIELD.findall(text)) != fields.keys():
        raise ValueError
    if re.search(r"[{}]", FIELD.sub("", text)):
        raise ValueError
    for spec in fields.values():
        if not isinstance(spec, list) or len(spec) not in (2, 3):
            raise ValueError
        shift, width = spec[:2]
        if type(shift) is not int or type(width) is not int or shift < 0 or width <= 0 or shift + width > BITS:
            raise ValueError
        if len(spec) == 3 and spec[2] not in ("player", "slot"):
            raise ValueError
    return Rule(mask, word, text, fields, shared)


def codebook(source: bytes | str) -> list[Rule]:
    """Bound even invalid declarations. Never parse an incomplete final line."""
    limit = 1 << 20
    if isinstance(source, str):
        source = source[:limit + 1].encode("utf-8", "surrogatepass")
    rules = []
    remaining = 128
    stream = io.BytesIO(source[:limit])
    for i, raw in enumerate(stream):
        if stream.tell() == limit and len(source) > limit and not raw.endswith(b"\n"):
            break
        if i == 0:
            raw = raw.removeprefix(b"\xef\xbb\xbf")
        line = raw.lstrip()
        prefix = TEAM_PREFIX if line.startswith(TEAM_PREFIX) else PREFIX
        if not line.startswith(prefix):
            continue
        if len(raw.rstrip(b"\r\n")) <= 4096:
            try:
                rules.append(_parse(line[len(prefix):], prefix == TEAM_PREFIX))
            except (ValueError, RecursionError):
                pass
        remaining -= 1
        if not remaining:
            break
    return sorted(rules, key=lambda rule: rule.mask != FULL)


def translate_signals(bundle: dict, books: dict[int, list[Rule]]) -> bool:
    """Only add a plain text caption. Invalid target references leave the whole word raw."""
    seats = {row["seat"]: row for row in bundle["META"]["seats"]}
    teams: dict[int, list[int]] = {}
    personal = {}
    shared: dict[int, list[Rule]] = {}
    legacy: dict[int, list[Rule]] = {}
    sparring = {i for i, row in seats.items() if row.get("entrant", "").startswith("bot:")}
    for seat in sorted(seats):
        team = seats[seat]["team"]
        teams.setdefault(team, []).append(seat)
        rules = books.get(seat, ())
        personal[seat] = [r for r in rules if not r.shared]
        if seat not in sparring:
            shared.setdefault(team, []).extend(r for r in rules if r.shared)
            legacy.setdefault(team, []).extend(personal[seat])
    for group in (shared, legacy):
        for rules in group.values():
            rules.sort(key=lambda r: r.mask != FULL)

    def caption(rule: Rule, word: int, team: int) -> str:
        def substitute(match: re.Match) -> str:
            shift, width, *kind = rule.fields[match[1]]
            n = (word >> shift) & ((1 << width) - 1)
            if not kind:
                return str(n)
            target = n if kind[0] == "player" else teams[team][n]
            return seats[target]["label"]

        return FIELD.sub(substitute, rule.text)

    @lru_cache(maxsize=4096)
    def decode(seat: int, word: int) -> tuple[str, str] | None:
        team = seats[seat]["team"]
        try:
            for rule in personal[seat]:
                # Zero clears a slot. Only the sender's explicit zero can label it.
                if (word or rule.mask == FULL) and word & rule.mask == rule.word:
                    return caption(rule, word, team), ""
            if not word or seat in sparring:
                return None
            for source, pool in (("team", shared[team]), ("teammate", legacy[team])):
                if source == "teammate" and personal[seat]:
                    return None
                text = None
                exact = False
                for rule in pool:
                    if exact and rule.mask != FULL:
                        break
                    if word & rule.mask != rule.word:
                        continue
                    exact = rule.mask == FULL
                    candidate = caption(rule, word, team)
                    if text is not None and candidate != text:
                        return None
                    text = candidate
                if text is not None:
                    return text, source
        except (KeyError, IndexError):
            return None
        return None

    changed = False
    for event in bundle["EVNT"]:
        if event.get("type") != "team_signal":
            continue
        if "text" not in event and (decoded := decode(event["seat"], event["word"])):
            event["text"], source = decoded
            if source:
                event["textSource"] = source
            changed = True
    return changed
