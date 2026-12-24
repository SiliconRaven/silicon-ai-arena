"""Export an already reviewed public commit without reading files from the checkout."""
import argparse
import io
import json
import os
from pathlib import Path
import re
import subprocess
import zipfile

ROOT = Path(__file__).resolve().parents[1]
GAMES = ('chain', 'knockback', 'smash', 'dungeon', 'escort', 'mech', 'element', 'element-teams')
TOOLS = ('Dockerfile', '.dockerignore', 'README.md', 'SEED_EVOLVING.md', 'run.ps1', 'run.sh',
         'export_selftest.py', 'render_effort.py')
# The reviewed analysis inputs retain public competition IDs for offline checks.
ANALYSIS_GAMES = tuple(game for game in GAMES if game != 'element-teams')
ANALYSIS_DATA = {
    'practice': ANALYSIS_GAMES,
    'faults': ANALYSIS_GAMES,
    'sensitivity': ANALYSIS_GAMES,
    'revisions': ('chain', 'element', 'mech', 'knockback'),
    'tools': ('chain', 'element', 'mech', 'knockback', 'escort'),
    'archive': ('chain', 'element', 'dungeon'),
}
ANALYSIS_SCRIPTS = ('chain_faults', 'replay_faults', 'element_faults', 'tool_failures',
                    'practice_legacy', 'practice_modern', 'revisions', 'early', 'escort',
                    'extra_dungeon', 'extra_practice', 'overview', 'cases', 'faults', 'practice',
                    'outcomes', 'rotation', 'rounds', 'stability', 'datasets')
ANALYSIS = (
    'README.md', 'METHODOLOGY.md', 'DATA_SCHEMA.md', '__init__.py', '__main__.py',
    *(f'game/{game}/data/{name}.json' for name, games in ANALYSIS_DATA.items() for game in games),
    *(f'scripts/{name}.py' for name in ANALYSIS_SCRIPTS),
    *(f'game/{game}/{page}.md' for game in ANALYSIS_GAMES for page in ('PRACTICE', 'FAULTS', 'RESULTS')),
)


def git(*args, data=None):
    return subprocess.check_output(
        ['git', '--no-replace-objects', *args], cwd=ROOT, input=data,
        env={**os.environ, 'GIT_NO_LAZY_FETCH': '1'},
    )


def export(revision, output):
    if output.suffix.lower() != '.zip' or os.path.lexists(output):
        raise ValueError('Choose a new .zip file. Existing paths will not be overwritten.')
    commit = git('rev-parse', '--verify', '--end-of-options', revision + '^{commit}').decode().strip()
    required = {'LICENSE', 'README.md', 'arena/tournament.py', 'games/ai-mech/workspace/my-bot/loadout.json'}
    required.update('selftest/' + name for name in TOOLS)
    required.update('analysis/' + name for name in ANALYSIS)
    required.update({'AGENTS.md', 'CHALLENGE.md', 'REPRODUCE.md', 'arena/verify_chain.py', 'results/README.md',
                     'arena/verify_results.py', 'arena/play.py', 'arena/coding.py', 'coding/README.md',
                     'coding/VERSIONS.md', 'coding/LEGACY_LIMITS.md', 'coding/MODERN_LIMITS.md',
                     'games/ai-mech/prompts/LOCAL.md',
                     'results/effort.md', 'results/effort.json',
                     'results/chain-h2/matches.jsonl.gz', 'results/chain-h2/players.json',
                     'results/chain-h2/standings.json'})
    recipes = set()
    for game, stages in {
        'chain': ('ep1-h1', 'extra10-h1', 'extra10-h2', 'extra12-h1', 'extra12-h2', 'challenge'),
        'element': ('r1', 'r2', 'helium'), 'knockback': ('r1', 'r2'), 'smash': ('r2',),
        'mech': ('team1', 'team2', 'solo'), 'dungeon': ('matches',), 'escort': ('matches',),
        'element-teams': ('league', 'final'),
    }.items():
        base = f'results/ledgers/{game}/'
        required.update({f"arena/ledger_{game.replace('-', '_')}.py", f'results/{game}.md',
                         base + ('index.json' if game == 'chain' else 'standings.json')})
        required.update(base + stage + '.jsonl.gz' for stage in stages)
        if game not in ANALYSIS_GAMES:  # Its coding records are not published yet.
            continue
        record = f'coding/records/{game}.json'
        required.add(record)
        for row in json.loads(git('cat-file', 'blob', f'{commit}:{record}')):
            if row.get('recipe'):
                recipes.add(row['recipe'])
                recipes.update(row.get('build_context', {}).values())
    for name in recipes:
        if not re.fullmatch(r'recipes/(legacy|modern)/[0-9a-f]{64}\.(Dockerfile|py)', name):
            raise ValueError(f'Unexpected recipe path: {name}')
        required.add('coding/' + name)
    roots = ['arena/', 'arts/', 'tests/', 'index.html', 'server.py', 'start.cmd']
    for game in GAMES:
        base = f'games/ai-{game}/'
        roots.append(base)
        required.add(base + 'workspace.zip')
        required.add(base + 'workspace/my-bot/' + ('squad.json' if game == 'dungeon' else 'bot.cpp'))

    files = {}
    tree = git('ls-tree', '-rz', commit, '--', *roots, *sorted(required))
    for entry in tree.rstrip(b'\0').split(b'\0') if tree else ():
        header, raw = entry.split(b'\t', 1)
        mode, _, oid = header.split()
        name = raw.decode('utf-8')
        parts = name.lower().split('/')
        if (mode not in (b'100644', b'100755') or '\\' in name or ':' in name
                or any(p in {'output', 'history', 'history-tools', 'private', '__pycache__'} for p in parts)
                or (name != 'selftest/.dockerignore' and any(p.startswith('.') for p in parts))):
            raise ValueError(f'Unexpected file in public tree: {name}')
        files[name] = (int(mode, 8), oid)
    if missing := required - files.keys():
        raise ValueError('Commit lacks the complete selftest or games: ' + ', '.join(sorted(missing)))

    # Read the immutable blobs directly. Fixed ZIP metadata and stored bytes are platform-independent.
    blobs = io.BytesIO(git('cat-file', '--batch', data=b''.join(oid + b'\n' for _, oid in files.values())))
    with output.open('xb') as target, zipfile.ZipFile(target, 'w') as archive:
        archive.comment = commit.encode('ascii')
        for name, (mode, oid) in files.items():
            actual, kind, size = blobs.readline().split()
            content = blobs.read(int(size))
            if actual != oid or kind != b'blob' or blobs.read(1) != b'\n':
                raise ValueError(f'Invalid Git object: {name}')
            item = zipfile.ZipInfo(name)
            item.create_system = 3
            item.external_attr = mode << 16
            archive.writestr(item, content)
        empty = zipfile.ZipInfo('output/')
        empty.create_system = 3
        empty.external_attr = (0o40755 << 16) | 0x10
        archive.writestr(empty, b'')
    print(f'{commit} -> {output}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--commit', default='HEAD')
    args = parser.parse_args()
    try:
        export(args.commit, args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))
