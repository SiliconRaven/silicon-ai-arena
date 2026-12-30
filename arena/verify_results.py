"""只用标准库和已结算的逐局数据核对各游戏榜单。"""
import argparse
from importlib import import_module
import sys


# The Chain verifier verifies the identity and outcome of the reused rows.
# Late Element entries play their own series, which never count towards the rankings.
GAMES = {
    'chain': ('链球大战', 154880),
    'escort': ('推车护送', 360),
    'mech': ('机甲大战', 8448),
    'smash': ('全明星大乱斗', 2640),
    'knockback': ('击退擂台', 6000),
    'dungeon': ('机器人小队', 5000),
    'element': ('元素反应乱斗', 158400),
    'element-teams': ('元素反应乱斗团队赛', 1260),
    'siege': ('基地攻防', 270),
}
REUSED = 6720 + 4032
SUPPLEMENTS = {'Helium': 44736, 'Claude Opus 5.6': 29016}


def verify_game(game):
    title, expected = GAMES[game]
    counts = import_module(f"arena.ledger_{game.replace('-', '_')}").verify()
    reused = REUSED if game == 'chain' else 0
    extra = SUPPLEMENTS if game == 'element' else {}
    total = sum(counts.values()) - reused - sum(extra.values())
    if total != expected or any(counts.get(f'元素 {name} 补充（不排名）') != n for name, n in extra.items()):
        raise ValueError(f'{title} 的分组局数与赛事档案不符。')
    print(f'{title} · 核对通过，计入排名 {total:,} 局')
    for stage, count in counts.items():
        print(f'  {stage}  {count:,}')
    if reused:
        print(f'  番外十人赛与十二人赛共用 {reused:,} 局，合计时只算一次。')
    return total, extra


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', nargs='?', choices=GAMES, help='只核对这一项，默认核对全部')
    args = parser.parse_args(argv)
    total, extra = 0, {}
    for game in [args.game] if args.game else GAMES:
        try:
            ranked, other = verify_game(game)
        except (OSError, EOFError, ValueError, KeyError, IndexError, TypeError, ImportError) as exc:
            parser.exit(1, f'{game} 核验失败，{exc}\n')
        total += ranked
        extra |= other
    print(f'逐局复算通过。去重后计入排名 {total:,} 局。')
    if extra:
        print('另核对 ' + '、'.join(f'{name} 增补 {n:,} 局' for name, n in extra.items()) + '，不计入正式排名。')


if __name__ == '__main__':
    if not sys.stdout.isatty():
        sys.stdout.reconfigure(encoding='utf-8')
    main()
