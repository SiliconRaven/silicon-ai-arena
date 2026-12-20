"""Export the six offline starter ZIPs into a new directory for review."""
import argparse
from hashlib import sha256
from pathlib import Path
import sys
import zipfile

if __name__ == '__main__':
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from arena import play, public_match


def export(output: Path):
    games = ('chain', 'dungeon', 'escort', 'knockback', 'mech', 'smash')
    if not set(games).issubset(public_match.GAMES):
        raise ValueError('Run from a complete checkout containing all six games.')
    output.mkdir(parents=True)
    for key in games:
        files = play.starter_files(public_match.GAMES[key])
        target = output / key / 'play.zip'
        target.parent.mkdir()
        with zipfile.ZipFile(target, 'x') as archive:
            for name, data in sorted(files.items()):
                entry = zipfile.ZipInfo(f'my-{key}/{name}', (2026, 1, 1, 0, 0, 0))
                entry.create_system = 3
                entry.external_attr = 0o100644 << 16
                archive.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
        print(f'{sha256(target.read_bytes()).hexdigest()}  {target}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path, help='New directory for <game>/play.zip')
    args = parser.parse_args()
    try:
        export(args.output)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
