"""Verify the published results and the derived numeric reports without running a game."""
import argparse
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
CHECKS = (
    ('各游戏数据格式', '-m', 'analysis.datasets'),
    ('正式榜、复用对局和补测', '-m', 'arena.verify_results'),
    ('编程记录与用量', 'selftest/render_effort.py'),
    ('各游戏的跨轮变化、换位成绩和排名稳定性', '-m', 'analysis.outcomes'),
    ('基地攻防的赛程与成绩', '-m', 'analysis.siege'),
    ('各游戏的正式赛故障与回放', '-m', 'analysis.faults'),
    ('编程工具与启动结果', '-m', 'analysis.tool_failures'),
    ('各游戏的编程、练习和旧版存档', '-m', 'analysis.practice'),
    ('四款游戏的改版与任务权重', '-m', 'analysis.overview'),
)


def main(argv=None):
    parser = argparse.ArgumentParser(description='只读复核公开榜单与量化分析，不运行对局或调用模型。')
    parser.parse_args(argv)
    for label, *args in CHECKS:
        print(f'\n核对{label}', flush=True)
        status = subprocess.run([sys.executable, '-B', '-X', 'utf8', *args], cwd=ROOT)
        if status.returncode:
            parser.exit(1, f'{label}核对失败。\n')
    print('\n公开数据与量化报告一致。存档提取需原始文件，源码案例见各游戏的练习或故障报告。')


if __name__ == '__main__':
    main()
