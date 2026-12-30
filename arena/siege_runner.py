"""One AI Siege match on this machine: the referee and one unit host per side, talking aae-step-1 over pipes.

Standard library only. The contestant workspace carries this same file, so a match plays the same way in both places.
Only run trusted programs; this is not a sandbox.
"""
from __future__ import annotations

import asyncio
from contextlib import AsyncExitStack, asynccontextmanager
import ctypes
import hashlib
import json
import os
import signal

PROTO = 'aae-step-1'
START_SECONDS = 60  # Starting a pool of unit processes can be slow on a busy machine. Their CPU time has its own limit.
PLANNER_SECONDS = 50  # The planner starts after that pool. Past this time its side plays without a plan.
REFEREE_SECONDS = 60
END_SECONDS = 5
REFEREE_LINE = 2**27


def encode(packet):
    return json.dumps(packet, ensure_ascii=False, separators=(',', ':'), allow_nan=False).encode() + b'\n'


def digest(value):
    raw = json.dumps(value, ensure_ascii=False, separators=(',', ':'), sort_keys=True).encode()
    return hashlib.sha256(raw).hexdigest()


def host_command(host, units, *, plan=None, planner=None, rules):
    """The unit host stands for one side. It answers the two plan turns from a plan file or a planner program, then
    runs one `units` process per unit and turret and meters their CPU time together."""
    match = rules['match']
    command = [str(host), '--units', str(units), '--init-wait-ms', '1500', '--unit-wait-ms', '1500']
    if planner:
        # A practice bot. Its CPU time stays unmetered: on a busy machine, starting the unit processes alone could use
        # the budget up, and the bot would then play without its plan.
        command += ['--plan-wait-ms', str(PLANNER_SECONDS * 1000), '--planner', str(planner[0])]
        for arg in planner[1:]:
            command += ['--planner-arg', arg]
        return command
    return [*command, '--plan', str(plan), '--cpu-budget-ms', f"{match['first_cpu_ms']},{match['step_cpu_ms']}",
            '--meter-processes']


class Family:
    """A process and everything it starts. A host that is cut short leaves its paused unit processes behind, so the
    whole family is ended with it."""

    def __init__(self, proc):
        self.proc = proc
        if os.name != 'nt':
            return
        # A job object with JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE. The host starts nothing before its first message.
        self.kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        self.kernel.CreateJobObjectW.restype = ctypes.c_void_p
        self.job = ctypes.c_void_p(self.kernel.CreateJobObjectW(None, None))
        limits = (ctypes.c_uint64 * (18 if ctypes.sizeof(ctypes.c_void_p) == 8 else 14))()  # JOBOBJECT_EXTENDED_LIMIT_INFORMATION
        limits[2] = 0x2000  # LimitFlags
        handle = ctypes.c_void_p(int(proc._transport.get_extra_info('subprocess')._handle))
        if not (self.kernel.SetInformationJobObject(self.job, 9, limits, ctypes.sizeof(limits))
                and self.kernel.AssignProcessToJobObject(self.job, handle)):
            raise ctypes.WinError(ctypes.get_last_error())

    def end(self):
        if os.name == 'nt':
            self.kernel.CloseHandle(self.job)
        else:
            try:
                os.killpg(self.proc.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                pass


@asynccontextmanager
async def process(command, limit, stderr=asyncio.subprocess.DEVNULL):
    proc = await asyncio.create_subprocess_exec(
        *command, stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=stderr, limit=limit,
        start_new_session=os.name != 'nt')
    family = Family(proc)
    try:
        yield proc
    finally:
        try:
            proc.stdin.close()  # The host now ends its unit processes and itself.
            await asyncio.wait_for(proc.wait(), END_SECONDS)
        except (OSError, asyncio.TimeoutError):
            pass
        finally:
            family.end()
        await proc.wait()
        proc._transport.close()


async def exchange(proc, line):
    proc.stdin.write(line)
    await proc.stdin.drain()
    return await proc.stdout.readline()


class Seat:
    def __init__(self, proc, index, budgets):
        self.proc = proc
        self.index = index
        self.budgets = budgets
        self.fault = None
        self.used = 0

    async def ask(self, packet, seconds):
        """The side's action, or nothing once it has failed. The referee judges what is in an action."""
        if self.fault:
            return {}
        turn = packet.get('turn', -1)
        try:
            line = await asyncio.wait_for(exchange(self.proc, encode(packet)), seconds)
            if not line.endswith(b'\n'):
                raise ValueError('进程提前退出')
            self.used += len(line)
            if self.used > self.budgets['maxTotalBytes']:
                raise ValueError('输出超限')
            reply = json.loads(line)
            if not isinstance(reply, dict) or reply.get('proto') != PROTO:
                raise ValueError('协议标记有误')
            if turn < 0:
                if reply.get('t') != 'ready':
                    raise ValueError('未就绪')
                return {}
            if reply.get('t') != 'act' or reply.get('turn') != turn or not isinstance(reply.get('act'), dict):
                raise ValueError('动作格式或回合号有误')
            return reply['act']
        except asyncio.TimeoutError:
            reason = '响应超时'
        except OSError:
            reason = '进程提前退出'
        except (ValueError, RecursionError) as err:
            # asyncio reports a line over the limit as a ValueError too.
            reason = str(err) if str(err) in ('进程提前退出', '输出超限', '协议标记有误', '未就绪', '动作格式或回合号有误') else '输出无效'
        self.fault = {'seat': self.index, 'turn': turn, 'code': 'seat', 'message': reason, 'reason': reason}
        if self.proc.returncode is None:
            try:
                self.proc.kill()
            except ProcessLookupError:
                pass
        return {}


async def referee_turn(referee, packet):
    line = await asyncio.wait_for(exchange(referee, encode(packet)), REFEREE_SECONDS)
    if not line.endswith(b'\n'):
        raise RuntimeError('裁判意外退出')
    return json.loads(line)


async def run_match(referee, commands, *, seats, rules, seed, match_id=''):
    """Play one match and return its aae.replay/1 document. `commands` are in seat order, `rules` include the map."""
    match = rules['match']
    budgets = dict(firstCpuMs=match['first_cpu_ms'], stepCpuMs=match['step_cpu_ms'],
                   stepWallMs=max(3000, match['step_cpu_ms'] * 30),
                   maxLineBytes=match['max_line_bytes'], maxTotalBytes=match['max_total_bytes'])
    init = dict(t='init', rules=rules, seed=seed)
    async with AsyncExitStack() as stack:
        judge = await stack.enter_async_context(process([str(referee)], REFEREE_LINE, stderr=None))
        sides = [Seat(await stack.enter_async_context(process(command, budgets['maxLineBytes'])), i, budgets)
                 for i, command in enumerate(commands)]
        state = await referee_turn(judge, {**init, 'seats': seats})
        await asyncio.gather(*(s.ask(dict(**init, proto=PROTO, seat=s.index, team=seats[s.index]['team'],
                                          seatCount=len(seats), budgets=budgets), START_SECONDS) for s in sides))
        frames, events, actions = [state['frame']], state['events'], []
        while not state['done']:
            turn = len(actions)
            if turn > match['battle_ticks'] // match['decision_ticks'] + 10:
                raise RuntimeError('裁判在回合上限后未返回结果')
            seconds = START_SECONDS if turn < 2 else budgets['stepWallMs'] / 1000
            views = state['obsBySeat']
            replies = await asyncio.gather(*(s.ask(dict(t='obs', proto=PROTO, turn=turn, obs=views[str(s.index)]),
                                                   seconds) for s in sides))
            state = await referee_turn(judge, dict(t='step', turn=turn, actions={str(i): r for i, r in enumerate(replies)}))
            frames.append(state['frame'])
            events.extend(state['events'])
            actions.append({'turn': turn, 'seats': {k: {'effectiveAction': v} for k, v in state['effectiveActions'].items()}})
        for s in sides:
            if not s.fault:
                try:
                    s.proc.stdin.write(encode(dict(t='end', proto=PROTO, reason='finished', turn=len(actions))))
                    await s.proc.stdin.drain()
                except OSError:
                    pass
    faults = [s.fault for s in sides if s.fault]
    meta = dict(schema='aae.replay/1', proto=PROTO, gameId='ai-siege', matchId=match_id, seed=seed,
                rulesSha256=digest(rules), seats=seats, budgets=budgets, faultCount=len(faults),
                faultsByParty={'seat': len(faults), 'infrastructure': 0})
    result = {**state['result'], 'faults': faults, 'quarantined': False, 'turns': len(actions)}
    return dict(schema='aae.replay/1', META=meta, ACTN=actions, FRAM=frames, EVNT=events, RSLT=result)
