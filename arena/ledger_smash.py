"""全明星大乱斗 EP2 第二轮，使用正式赛的双倍击杀权重。"""
from arena import ROOT
from arena.ledger_knockback import verify_game

DATA = ROOT / "results/ledgers/smash"
STANDINGS_SHA256 = "68e41cd7e010a6ec1e797db7a36086c042fd50a0b48a4cfee3284e370d5d57e8"


def verify() -> dict[str, int]:
    return verify_game(DATA, STANDINGS_SHA256, {"r2": "全明星大乱斗第二轮"})
