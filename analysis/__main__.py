"""Verify the published results and the derived numeric reports without running a game."""
import argparse
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
CHECKS = (
    ('正式榜、复用对局和补测', '-m', 'arena.verify_results'),
    ('编程记录与用量', 'selftest/render_effort.py'),
    ('地图和对手敏感性', '-m', 'analysis.stability'),
    ('程序故障分布', '-m', 'analysis.faults'),
    ('练习修改前后对比', '-m', 'analysis.revisions'),
)


def main(argv=None):
    parser = argparse.ArgumentParser(description='只读复核公开榜单与量化分析，不运行对局或调用模型。')
    parser.parse_args(argv)
    for label, *args in CHECKS:
        print(f'\n核对{label}', flush=True)
        status = subprocess.run([sys.executable, '-B', '-X', 'utf8', *args], cwd=ROOT)
        if status.returncode:
            parser.exit(1, f'{label}核对失败。\n')
    print('\n公开数据与量化报告一致。历史操作与代码案例请按 analysis/FAILURES.md 逐项核阅。')


if __name__ == '__main__':
    main()
