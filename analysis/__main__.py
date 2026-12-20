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
    ('正式赛跨轮变化', '-m', 'analysis.rounds'),
    ('同组换位成绩', '-m', 'analysis.rotation'),
    ('公开账本故障计数', '-m', 'analysis.faults'),
    ('链球超时', '-m', 'analysis.chain_faults'),
    ('机甲、击退与全明星回放', '-m', 'analysis.replay_faults'),
    ('元素正式赛和补测回放', '-m', 'analysis.element_faults'),
    ('编程工具与启动结果', '-m', 'analysis.tool_failures'),
    ('机甲与击退练习', '-m', 'analysis.practice_legacy'),
    ('链球与元素练习', '-m', 'analysis.practice_modern'),
    ('链球首届练习子集', '-m', 'analysis.revisions'),
    ('推车护送存档', '-m', 'analysis.escort'),
    ('机器人小队与全明星存档', '-m', 'analysis.early'),
    ('机器人小队旧版练习和重复版本', '-m', 'analysis.extra_dungeon'),
    ('链球、元素旧练习与正赛档案的重合', '-m', 'analysis.extra_practice'),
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
    print('\n公开数据与量化报告一致。存档提取步骤需原始文件，个案请按 analysis/FAILURES.md 逐项核阅。')


if __name__ == '__main__':
    main()
