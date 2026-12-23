#!/usr/bin/env bash
set -euo pipefail
unset CDPATH
fail() { printf '%s\n' "$1" >&2; exit 2; }
usage='Usage: bash run.sh {chain|knockback|smash|dungeon|escort|mech|element|element-teams} [bot-directory] [--dry-run]'
game=${1:-}
files=(bot.cpp)
case "$game" in
    chain) pool=(--entrants brawler anchor whipmaster --players 4) ;;
    knockback|smash) pool=(--entrants practice --players 4) ;;
    dungeon) pool=(--entrants practice --players 2); files=(squad.json) ;;
    escort) pool=(--bracket practice --focus) ;;
    mech) pool=(--bracket practice --focus); files+=(loadout.json) ;;
    element|element-teams) pool=(--entrants pyro storm sage --players 4) ;;
    *) fail "$usage" ;;
esac
shift
repo=$(cd -P -- "$(dirname -- "$0")/.." && pwd)
[[ -f "$repo/arena/tournament.py" ]] || repo="$repo/arena-src"
[[ -f "$repo/arena/tournament.py" ]] || fail 'Missing arena/tournament.py in .. or ../arena-src. See README.md.'
bot="$repo/games/ai-$game/workspace/my-bot"
if (( $# )) && [[ "$1" != -* ]]; then
    [[ -d "$1" ]] || fail "Missing directory: $1"
    bot=$(cd -P -- "$1" && pwd)
    shift
fi
if [[ ${1:-} == --dry-run ]]; then pool+=(--dry-run); shift; fi
(( $# == 0 )) || fail "$usage"
for file in "${files[@]}"; do
    [[ -f "$bot/$file" ]] || fail "Missing file: $bot/$file"
done
[[ "$repo$bot" != *,* ]] || fail 'Use paths without commas for Docker mounts.'
[[ ! -L "$repo/output" ]] || fail 'Use a real output directory.'
mkdir -p -- "$repo/output"
exec docker run --rm --pull=never --network=none --cap-drop=ALL --security-opt=no-new-privileges --read-only \
    --tmpfs /tmp:rw,nosuid,nodev,size=512m --tmpfs /arena/output:rw,exec,nosuid,nodev,uid=10001,gid=10001,size=1g \
    --mount "type=bind,src=$repo,dst=/arena,readonly" --mount "type=bind,src=$bot,dst=/bot,readonly" \
    --cpus=2 --memory=3g --pids-limit=256 ai-arena-selftest:707a004 python -m arena.tournament \
    --workers 1 --games 1 --seed 1 --game "$game" --bot /bot "${pool[@]}"
