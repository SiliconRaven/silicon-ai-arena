// Simulation-driven bot: every decision it lists candidate actions, plays each one forward on a copy of the
// referee's engine and keeps the best by a hand-made score (own hp, damage/kills dealt, statuses, energy, route).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <queue>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

const int INF = 1000000000;

double cpu_ms() {
    timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) / 1e6;
}

inline int sgn(int v) { return (v > 0) - (v < 0); }

bool hot(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

struct Cand {
    Value act;
    double hitp;
    double bonus;
};

struct Ctx {
    const Engine* e = nullptr;
    int me = 0, n = 0, team = 0, H = 4;
    std::vector<int> G;
    double wpos = 0.5;
    bool hasGoal = false;
    double wE[EL_COUNT] = {1.0, 0.5, 0.9, 0.25, 0.5};
    bool chargeUseful = false;
    int safeL = 0;
    bool deep = true;
    std::vector<int> mdir;  // last step direction of every seat, -1 when it stood still
    double whp = 1.4, thrMul = 1.0;
    bool crowd = false;
};

// Travel cost (ticks) from every cell to the nearest goal cell.
std::vector<int> dist_map(const Engine& e, int me, const std::vector<char>& goal, int safeL, const std::vector<int>& lay) {
    const size_t N = e.cells.size();
    std::vector<int> cost(N, 3), d(N, INF);
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            size_t i = static_cast<size_t>(e.idx(x, y));
            const Cell& c = e.cells[i];
            int k = e.is_water(c) ? 9 : 3;
            if (c.t == MAGMA) k += 40;
            else if (c.burn > 0) k += 25;
            else if (lay[i] < safeL) k += 4;
            cost[i] = k;
        }
    for (const Player& p : e.players)
        if (p.alive && p.seat != me) cost[static_cast<size_t>(e.idx(p.x, p.y))] += 9;
    typedef std::pair<int, int> PI;
    std::priority_queue<PI, std::vector<PI>, std::greater<PI>> pq;
    for (size_t i = 0; i < N; ++i)
        if (goal[i]) {
            d[i] = 0;
            pq.push(PI(0, static_cast<int>(i)));
        }
    while (!pq.empty()) {
        PI top = pq.top();
        pq.pop();
        int c = top.first, i = top.second;
        if (c > d[static_cast<size_t>(i)]) continue;
        int x = i % e.w, y = i / e.w;
        int nc = c + cost[static_cast<size_t>(i)];
        for (int k = 0; k < 4; ++k) {
            int nx = x + DX[k], ny = y + DY[k];
            if (!e.passable(nx, ny)) continue;
            size_t ni = static_cast<size_t>(e.idx(nx, ny));
            if (nc < d[ni]) {
                d[ni] = nc;
                pq.push(PI(nc, static_cast<int>(ni)));
            }
        }
    }
    return d;
}

// Rough danger of standing at (x, y) from what enemies could do right away.
double threat(const Engine& e, int me, int x, int y, bool crowd) {
    const Player& m = e.players[static_cast<size_t>(me)];
    double t = 0;
    bool inW = e.is_water(x, y);
    if (inW) t += 3.0;
    {
        // keep some room between me and the magma ring: tornadoes, jets and gusts herd people into it
        int gap = e.layer_of(x, y) - e.ring_layer;
        if (e.ring_layer <= e.last_ring_layer()) {
            if (gap <= 0) t += 5.0;
            else if (gap == 1) t += 2.5;
        }
    }
    for (int k = 0; k < 4; ++k) {
        int nx = x + DX[k], ny = y + DY[k];
        if (e.inside(nx, ny) && e.cell(nx, ny).t == MAGMA) {
            t += 1.5;
            break;
        }
    }
    for (const Player& p : e.players) {
        if (!p.alive || p.team == m.team) continue;
        if (p.stun > 3) continue;
        int dx = x - p.x, dy = y - p.y, d = std::max(std::abs(dx), std::abs(dy));
        int fire = p.energy(FIRE), water = p.energy(WATER), bolt = p.energy(BOLT), wind = p.energy(WIND);
        int sx = sgn(dx), sy = sgn(dy);
        const double rdy = p.cd <= 2 ? 1.0 : 0.4;
        if ((dx == 0 || dy == 0) && d >= 1 && d <= 5) {
            bool clear = true;
            for (int k = 1; k < d; ++k) {
                int cx = p.x + sx * k, cy = p.y + sy * k;
                if (e.stops_beam(cx, cy) || e.player_at(cx, cy) >= 0) {
                    clear = false;
                    break;
                }
            }
            if (clear) {
                if (water >= 2 && m.root <= 2) {
                    double v = 1.5;
                    for (int k = 1; k <= 2; ++k) {
                        int cx = x + sx * k, cy = y + sy * k;
                        if (e.inside(cx, cy) && e.cell(cx, cy).t == PIT) {
                            if (m.pit_safe <= 4) v += 30;
                            else v += 4 * (3 - k) * 0.6;
                            break;
                        }
                        if (!e.passable(cx, cy) || e.player_at(cx, cy) >= 0) {
                            v += 4 * (3 - k) * 0.6;
                            break;
                        }
                        if (hot(e, cx, cy)) v += (e.cell(cx, cy).t == MAGMA ? 9 : 3);
                    }
                    t += v;
                }
                if (fire >= 1 && d <= 3) t += (m.wet > 2 ? 2.0 : (crowd ? 18.0 : 10.0)) * rdy;
            }
        }
        if (fire >= 4 && d <= 1) t += (crowd ? 18.0 : 12.0) * rdy;
        else if (fire >= 4 && d == 2) t += (crowd ? 9.0 : 6.0) * rdy;
        if (wind >= 1 && m.root <= 2 && d >= 1) {
            int P = std::min(6, wind);
            int r = 1 + P / 3;
            if (d <= r) {
                int push = r + 1 - d;
                double v = 0.5;
                int cx = x, cy = y;
                for (int k = 1; k <= push; ++k) {
                    int nx = cx + sx, ny = cy + sy;
                    if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) {
                        if (m.pit_safe <= 4) v += 30;
                        else v += 4 * (push - k + 1) * 0.6;
                        break;
                    }
                    if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) {
                        v += 4 * (push - k + 1) * 0.6;
                        break;
                    }
                    if (hot(e, nx, ny)) v += (e.cell(nx, ny).t == MAGMA ? 9 : 3);
                    cx = nx;
                    cy = ny;
                }
                t += v;
            }
        }
        if (inW && bolt >= 4 && d <= 10) t += 14.0;
        if (bolt >= 6 && d <= 5) t += 1.0;
        // loaded for strike + rain and I am inside the strike's reach: in a crowd let it pick somebody else
        if (crowd && bolt >= e.R.cost[BOLT] && water >= e.R.rain_cost && d <= e.R.range[BOLT])
            t += m.energy(ICE) >= 1 ? 3.0 : 6.0;
        // a real duel (two players from the start): not inside the reach of a loaded opponent while I have no
        // strike + rain of my own to answer; the last two of a brawl fight it out as before
        if (!crowd && e.players.size() == 2 && bolt >= e.R.cost[BOLT] && water >= e.R.rain_cost && d <= e.R.range[BOLT] &&
            !(m.energy(BOLT) >= e.R.cost[BOLT] && m.energy(WATER) >= e.R.rain_cost))
            t += m.energy(ICE) >= 1 ? 2.5 : 5.0;
        // an enemy holding a tornado's worth of wind can drop one beside me: it throws me one cell away from it
        if (wind >= e.R.cost[WIND] && m.pit_safe <= 4 && d <= e.R.range[WIND] + 1) {
            static const int EX[8] = {1, -1, 0, 0, 1, 1, -1, -1}, EY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
            for (int k = 0; k < 8; ++k) {
                int px = x + EX[k], py = y + EY[k];
                if (!e.inside(px, py) || e.cell(px, py).t != PIT) continue;
                int tx = x - EX[k], ty = y - EY[k];
                if (!e.inside(tx, ty) || !e.passable(tx, ty)) continue;
                if (cheb(p.x, p.y, tx, ty) > e.R.range[WIND]) continue;
                t += 10.0 * rdy;
                break;
            }
        }
    }
    if (crowd) {
        int cnt = 0;
        for (const Player& p : e.players)
            if (p.alive && p.team != m.team && cheb(x, y, p.x, p.y) <= 6) ++cnt;
        if (cnt >= 2) t += 7.0 * (cnt - 1);
    }
    for (const Tornado& tr : e.tornadoes) {
        if (tr.owner == me) continue;
        // steps it needs before I am inside its 3 x 3 (it walks one axis at a time)
        int d = std::max(0, std::abs(x - tr.x) - 1) + std::max(0, std::abs(y - tr.y) - 1);
        double k = tr.kind == TK_PLAIN || tr.kind == TK_WATER ? 1.0 : 1.8;
        if (tr.end - e.tick < 3) continue;
        if (d <= 0) t += 13.0 * k;
        else if (d == 1) t += 9.0 * k;
        else if (d == 2) t += 6.0 * k;
        else if (d == 3) t += 3.5 * k;
        else if (d == 4) t += 1.5 * k;
    }
    return t;
}

bool targeted(const Engine& s, int x, int y) {
    for (const Shot& sh : s.shots) {
        if (sh.skill == SK_SPEAR || sh.skill == SK_WATERBALL) continue;
        if (sh.t1 - s.tick > 4) continue;
        if (sh.x == x && sh.y == y) return true;
    }
    return false;
}

// A rain cloud (3x3) for a strike that lands now: it has to contain the strike's cell and should cover as many of
// the cells the victim can be on as possible, so the whole puddle conducts.
bool rain_spot(const Engine& s, const Player& caster, int tx, int ty, int victim, int& bx, int& by) {
    const Player& v = s.players[static_cast<size_t>(victim)];
    int bestv = 1;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            int cx = tx + dx, cy = ty + dy;
            if (!s.inside(cx, cy) || cheb(caster.x, caster.y, cx, cy) > s.R.rain_range) continue;
            if (cheb(cx, cy, caster.x, caster.y) <= 1) continue;  // not over the caster
            int val = 0;
            if (cheb(cx, cy, v.x, v.y) <= 1) val += 4;
            for (int k = 0; k < 4; ++k) {
                int nx = v.x + DX[k], ny = v.y + DY[k];
                if (s.passable(nx, ny) && cheb(cx, cy, nx, ny) <= 1) ++val;
            }
            if (val > 0 && dx == 0 && dy == 0) ++val;
            if (val > bestv) {
                bestv = val;
                bx = cx;
                by = cy;
            }
        }
    return bestv > 1;
}

// Assumed enemy behaviour inside the simulation: model 0 steps out of fire and away from incoming shots,
// model 1 only steps out of fire. Both pour rain under their own strike the moment it lands.
void enemy_acts(const Engine& s, int me, int myTeam, int model, std::vector<Value>& acts, const std::vector<int>& mdir) {
    for (const Player& p : s.players) {
        if (p.seat == me) continue;
        Value a = ej::obj();
        bool steered = false;
        if (p.alive && p.team != myTeam && p.stun <= 1 && p.cd <= 1 && p.energy(WATER) >= s.R.rain_cost) {
            const Player& m = s.players[static_cast<size_t>(me)];
            for (const Shot& sh : s.shots) {
                if (sh.owner != p.seat || sh.skill != SK_STRIKE || (sh.t1 != s.tick && sh.t1 != s.tick + 1)) continue;
                if (cheb(sh.x, sh.y, m.x, m.y) > 3) continue;
                int bx = 0, by = 0;
                if (rain_spot(s, p, sh.x, sh.y, me, bx, by)) {
                    a = player::rain(bx, by);
                    steered = true;
                }
                break;
            }
        }
        if (!steered && model == 0 && p.alive && p.team != myTeam && p.stun <= 1 && p.cd <= 1 && !p.charging) {
            // lined up with me and loaded: the instant line attacks (jet with a pit or a wall behind me, else flame)
            const Player& m = s.players[static_cast<size_t>(me)];
            int dx = m.x - p.x, dy = m.y - p.y;
            // only somebody whose nearest opponent I am is assumed to be shooting at me
            bool mineToFear = true;
            {
                int dm = std::max(std::abs(dx), std::abs(dy));
                for (const Player& o : s.players)
                    if (o.alive && o.seat != p.seat && o.seat != me && o.team != p.team && cheb(o.x, o.y, p.x, p.y) < dm) {
                        mineToFear = false;
                        break;
                    }
            }
            if (m.alive && mineToFear && ((dx == 0) != (dy == 0))) {
                int d = std::abs(dx) + std::abs(dy), sx = sgn(dx), sy = sgn(dy);
                int dir = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
                bool clear = d <= s.R.jet_range;
                for (int k = 1; k < d && clear; ++k)
                    if (s.stops_beam(p.x + sx * k, p.y + sy * k) || s.player_at(p.x + sx * k, p.y + sy * k) >= 0) clear = false;
                if (clear) {
                    bool canJet = p.energy(WATER) >= s.R.jet_cost && m.root <= 1;
                    bool canFlame = p.energy(FIRE) >= s.R.flame_cost && d <= s.R.flame_range;
                    bool nasty = false;  // a pit, a wall or something hot within the push
                    for (int k = 1; k <= s.R.jet_push && !nasty; ++k) {
                        int cx = m.x + sx * k, cy = m.y + sy * k;
                        if (!s.inside(cx, cy) || !s.passable(cx, cy) || s.cell(cx, cy).t == PIT || hot(s, cx, cy) ||
                            s.player_at(cx, cy) >= 0)
                            nasty = true;
                    }
                    if (canJet && (nasty || !canFlame)) {
                        a = player::jet(dir);
                        steered = true;
                    } else if (canFlame) {
                        a = player::flame(dir);
                        steered = true;
                    }
                }
            }
        }
        if (!steered && p.alive && p.team != myTeam && p.stun <= 1 && p.energy(WIND) >= s.R.steer_cost) {
            // whoever owns a tornado keeps steering it at me
            const Player& m = s.players[static_cast<size_t>(me)];
            for (const Tornado& t : s.tornadoes) {
                if (t.owner != p.seat) continue;
                int dx = m.x - t.x, dy = m.y - t.y;
                if ((dx == 0 && dy == 0) || std::max(std::abs(dx), std::abs(dy)) > 6) break;
                int d1 = std::abs(dx) >= std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
                if (t.heading != d1) {
                    a = player::steer(d1);
                    steered = true;
                }
                break;
            }
        }
        if (!steered && p.alive && p.team != myTeam && p.stun <= 1 && std::max(p.move_cd, p.root) <= 2) {
            bool danger = hot(s, p.x, p.y);
            if (!danger && model == 0) danger = targeted(s, p.x, p.y);
            if (danger) {
                for (int d = 0; d < 4; ++d) {
                    int nx = p.x + DX[d], ny = p.y + DY[d];
                    if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0 || hot(s, nx, ny)) continue;
                    if (model == 0 && targeted(s, nx, ny)) continue;
                    a = player::move(d);
                    break;
                }
            } else if (model == 1 && p.chan_el < 0 && !p.charging) {
                int d = mdir[static_cast<size_t>(p.seat)];
                if (d >= 0) {
                    int nx = p.x + DX[d], ny = p.y + DY[d];
                    if (s.passable(nx, ny) && s.player_at(nx, ny) < 0 && !hot(s, nx, ny)) a = player::move(d);
                }
            }
        }
        acts[static_cast<size_t>(p.seat)] = a;
    }
}

double score_state(const Ctx& c, const Engine& s, double hitp, double early) {
    const Engine& b = *c.e;
    const int me = c.me, n = c.n;
    const Player& m0 = b.players[static_cast<size_t>(me)];
    const Player& m1 = s.players[static_cast<size_t>(me)];
    double sc = 0;
    if (!m1.alive) sc -= 3000;
    double whp = m0.hp < 45 ? c.whp * 1.5 : c.whp;
    sc += whp * (m1.hp - m0.hp) - 0.2 * early;
    sc -= 0.8 * m1.burning;
    sc -= 2.0 * m1.stun + 0.3 * m1.root;
    if (m1.alive && hot(s, m1.x, m1.y)) sc -= 12;
    for (int v = 0; v < n; ++v) {
        if (v == me) continue;
        const Player& p0 = b.players[static_cast<size_t>(v)];
        const Player& p1 = s.players[static_cast<size_t>(v)];
        if (!p0.alive) continue;
        int dd = s.dmg_to[static_cast<size_t>(v * n + me)] - b.dmg_to[static_cast<size_t>(v * n + me)];
        if (p0.team == c.team) {
            sc -= 1.5 * dd;
            continue;
        }
        double wd = 1.0 + (p0.hp <= 45 ? 0.5 : 0.0);
        double val = wd * std::min(dd, p0.hp);
        if (p1.alive) {
            if (p1.burning > 0 && p1.burn_owner == me) {
                int prev = (p0.burn_owner == me) ? std::max(0, p0.burning - 2 * c.H) : 0;
                val += 0.6 * std::max(0, p1.burning - prev);
            }
            val += 1.5 * p1.stun + 0.3 * std::max(0, p1.root - std::max(0, p0.root - 2 * c.H));
            if (dd > 0 || (p1.last_enemy == me && p0.last_enemy != me)) val += 1.0;  // tagged for kill credit
        }
        // what magma or others do to somebody I tagged last (pushed into magma: the kill would be mine)
        if (p1.last_enemy == me) {
            int other = (p0.hp - (p1.alive ? p1.hp : 0)) - dd;
            if (other > 0) val += 0.5 * std::min(other, p0.hp);
        }
        sc += hitp * val;
    }
    sc += 60.0 * hitp * (m1.kills - m0.kills);
    for (int el = 0; el < EL_COUNT; ++el) sc += c.wE[el] * (m1.energy(el) - m0.energy(el));
    {
        double c1 = m1.charging ? m1.charge : 0, c0 = m0.charging ? m0.charge : 0;
        if (c.chargeUseful) sc += c.wE[BOLT] * (c1 - c0);
    }
    if (c.hasGoal && m1.alive) {
        int g1 = c.G[static_cast<size_t>(b.idx(m1.x, m1.y))], g0 = c.G[static_cast<size_t>(b.idx(m0.x, m0.y))];
        if (g1 < INF && g0 < INF) sc -= c.wpos * (g1 - g0) / 3.0;
        else if (g1 >= INF && g0 < INF) sc -= 20;
    }
    if (m1.alive) sc -= threat(s, me, m1.x, m1.y, c.crowd) * (m0.hp < 45 ? (c.crowd ? 1.5 : 1.2) : 1.0) * c.thrMul;
    return sc;
}

double eval_model(const Ctx& c, const Value& act, double hitp, int model, int follow, int follow2) {
    const Engine& b = *c.e;
    const int me = c.me, n = c.n;
    Engine s1 = b;
    std::vector<Value> acts(static_cast<size_t>(n), ej::obj());
    enemy_acts(s1, me, c.team, model, acts, c.mdir);
    acts[static_cast<size_t>(me)] = act;
    s1.turn(acts);
    const Player& a1 = s1.players[static_cast<size_t>(me)];
    double early = b.players[static_cast<size_t>(me)].hp - a1.hp;  // hp lost in the first window is certain
    if (s1.finished || !a1.alive || c.H <= 1) return score_state(c, s1, hitp, early);
    Engine s = s1;
    for (int k = 1; k < c.H && !s.finished; ++k) {
        enemy_acts(s, me, c.team, model, acts, c.mdir);
        Value mine = follow >= 0 ? player::move(follow2 >= 0 && (k % 2 == 1) ? follow2 : follow) : ej::obj();
        {
            // my strike lands now: rain on it
            const Player& mm = s.players[static_cast<size_t>(me)];
            if (mm.alive && mm.stun <= 1 && mm.cd <= 1 && mm.energy(WATER) >= s.R.rain_cost)
                for (const Shot& sh : s.shots) {
                    if (sh.owner != me || sh.skill != SK_STRIKE || (sh.t1 != s.tick && sh.t1 != s.tick + 1)) continue;
                    int bv = -1, bd = 99;
                    for (const Player& p : s.players)
                        if (p.alive && p.team != c.team) {
                            int d = cheb(p.x, p.y, sh.x, sh.y);
                            if (d < bd) {
                                bd = d;
                                bv = p.seat;
                            }
                        }
                    int bx = 0, by = 0;
                    if (bv >= 0 && bd <= 3 && rain_spot(s, mm, sh.x, sh.y, bv, bx, by)) mine = player::rain(bx, by);
                    break;
                }
        }
        acts[static_cast<size_t>(me)] = mine;
        s.turn(acts);
    }
    double sc = score_state(c, s, hitp, early);
    if (follow >= 0) return sc;
    const Player& mE = s.players[static_cast<size_t>(me)];
    // Trouble after the first window (hp lost, stunned, standing in fire): see whether a step right after helps.
    if (c.deep && (mE.hp < a1.hp || !mE.alive || mE.stun > 0) && a1.stun <= 1 && std::max(a1.move_cd, a1.root) <= 2) {
        for (int d = 0; d < 4; ++d) {
            int nx = a1.x + DX[d], ny = a1.y + DY[d];
            if (!s1.passable(nx, ny) || s1.player_at(nx, ny) >= 0) continue;
            Engine s2 = s1;
            for (int k = 1; k < c.H && !s2.finished; ++k) {
                enemy_acts(s2, me, c.team, model, acts, c.mdir);
                acts[static_cast<size_t>(me)] = k == 1 ? player::move(d) : ej::obj();
                s2.turn(acts);
            }
            double sc2 = score_state(c, s2, hitp, early) - 0.7;
            if (sc2 > sc) sc = sc2;
        }
    }
    return sc;
}

double evaluate(const Ctx& c, const Value& act, double hitp, int follow = -1, int follow2 = -1) {
    double a = eval_model(c, act, std::max(hitp, 0.9), 0, follow, follow2);
    double b = eval_model(c, act, hitp, 1, follow, follow2);
    return 0.65 * a + 0.35 * b;
}

double p_delay(int eff) {
    if (eff <= 0) return 1.0;
    if (eff == 1) return 0.8;
    if (eff == 2) return 0.6;
    if (eff == 3) return 0.48;
    if (eff == 4) return 0.4;
    return 0.3;
}

}  // namespace

Value decide(const player::Game& g) {
    static std::vector<int> px, py, still;
    const double t0 = cpu_ms();
    const Engine& e = g.e;
    const Player& me = g.self();
    const int n = static_cast<int>(e.players.size()), now = e.tick;
    const size_t N = e.cells.size();
    const Rules& R = e.R;
    if (static_cast<int>(px.size()) != n) {
        px.assign(static_cast<size_t>(n), -1);
        py.assign(static_cast<size_t>(n), -1);
        still.assign(static_cast<size_t>(n), 0);
    }
    std::vector<int> mdir(static_cast<size_t>(n), -1);
    for (const Player& p : e.players) {
        size_t s = static_cast<size_t>(p.seat);
        if (p.x == px[s] && p.y == py[s]) still[s]++;
        else {
            if (still[s] <= 1 || true)
                for (int d = 0; d < 4; ++d)
                    if (px[s] + DX[d] == p.x && py[s] + DY[d] == p.y) mdir[s] = d;
            still[s] = 0;
        }
        px[s] = p.x;
        py[s] = p.y;
    }
    static std::vector<int> lastDirOf;
    if (static_cast<int>(lastDirOf.size()) != n) lastDirOf.assign(static_cast<size_t>(n), -1);
    for (size_t s = 0; s < static_cast<size_t>(n); ++s) {
        // a walker shows a new cell only every other decision: keep its direction for one quiet decision
        if (mdir[s] >= 0) lastDirOf[s] = mdir[s];
        else if (still[s] == 1) mdir[s] = lastDirOf[s];
        else lastDirOf[s] = -1;
    }
    if (me.stun > 1) return player::idle();

    std::vector<int> en;
    for (const Player& p : e.players)
        if (p.alive && p.team != me.team) en.push_back(p.seat);
    std::sort(en.begin(), en.end(), [&](int a, int b) {
        const Player& pa = e.players[static_cast<size_t>(a)];
        const Player& pb = e.players[static_cast<size_t>(b)];
        return cheb(me.x, me.y, pa.x, pa.y) < cheb(me.x, me.y, pb.x, pb.y);
    });

    const int fire = me.energy(FIRE), water = me.energy(WATER), bolt = me.energy(BOLT), ice = me.energy(ICE),
              wind = me.energy(WIND);
    bool pitMap = false;
    for (const Cell& c : e.cells)
        if (c.t == PIT) {
            pitMap = true;
            break;
        }

    // ---- where to go ---------------------------------------------------------------------------------------
    int safeL = 0;
    {
        int t = now + 90;
        if (t >= R.ring_start) safeL = (t - R.ring_start) / R.ring_every + 1;
        safeL = std::min(safeL, e.last_ring_layer() + 1);
    }
    const int ox = e.orb_x(), oy = e.orb_y();
    const size_t ci = static_cast<size_t>(e.idx(ox, oy));
    // Effective layer: a cell that loses its way to the middle once layer L-1 is magma counts as layer L-1.
    std::vector<int> lay(N, 0);
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) lay[static_cast<size_t>(e.idx(x, y))] = e.layer_of(x, y);
    {
        const int top = e.last_ring_layer() + 1;
        std::vector<int> seen(N, -1), q;
        for (int L = 1; L <= top; ++L) {
            q.clear();
            q.push_back(static_cast<int>(ci));
            seen[ci] = L;
            for (size_t hd = 0; hd < q.size(); ++hd) {
                int i = q[hd], x = i % e.w, y = i / e.w;
                for (int k = 0; k < 4; ++k) {
                    int nx = x + DX[k], ny = y + DY[k];
                    if (!e.passable(nx, ny) || e.layer_of(nx, ny) < L) continue;
                    size_t ni = static_cast<size_t>(e.idx(nx, ny));
                    if (seen[ni] == L) continue;
                    seen[ni] = L;
                    q.push_back(static_cast<int>(ni));
                }
            }
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x) {
                    size_t i = static_cast<size_t>(e.idx(x, y));
                    if (e.layer_of(x, y) >= L && seen[i] != L && lay[i] > L - 1) lay[i] = L - 1;
                }
        }
    }
    std::vector<char> goal(N, 0);
    goal[static_cast<size_t>(e.idx(me.x, me.y))] = 1;
    std::vector<int> F = dist_map(e, me.seat, goal, safeL, lay);  // travel cost from me (approx.)
    std::fill(goal.begin(), goal.end(), 0);
    auto okCell = [&](int x, int y) {
        return e.passable(x, y) && !hot(e, x, y) && lay[static_cast<size_t>(e.idx(x, y))] >= safeL;
    };
    const int myL = lay[static_cast<size_t>(e.idx(me.x, me.y))];

    Ctx c;
    c.e = &e;
    c.me = me.seat;
    c.n = n;
    c.team = me.team;
    c.safeL = safeL;
    c.mdir = mdir;
    {
        int k = static_cast<int>(en.size());
        c.whp = std::min(2.6, 1.4 + 0.2 * (k - 1));
        c.thrMul = 1.0 + 0.15 * (k - 1);
        c.crowd = k >= 2;
    }
    if (pitMap) {
        c.wE[WATER] = 0.7;
        c.wE[WIND] = 0.7;
    }
    int ngoal = 0;
    int mode = 0;
    // 1. escape the ring
    if (myL < safeL) {
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (okCell(x, y) || (safeL > e.last_ring_layer() && x == ox && y == oy)) {
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
        c.wpos = 3.5;
        mode = 1;
    }
    // 1b. out of the water when somebody could electrify it
    if (!ngoal && e.is_water(me.x, me.y)) {
        bool boltNear = false;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (p.energy(BOLT) >= 4 && cheb(me.x, me.y, p.x, p.y) <= 12) boltNear = true;
        }
        for (const Shot& sh : e.shots)
            if (sh.skill == SK_STRIKE || sh.skill == SK_SPEAR) boltNear = true;
        if (boltNear) {
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x)
                    if (okCell(x, y) && !e.is_water(x, y) && e.player_at(x, y) < 0) {
                        goal[static_cast<size_t>(e.idx(x, y))] = 1;
                        ++ngoal;
                    }
            if (ngoal) {
                c.wpos = 6.0;
                mode = 6;
            }
        }
    }
    // 1c. complete the bolt + water pair (strike + rain) while the swap only costs a spare element
    const bool hasB = me.find_slot(BOLT) >= 0, hasW = me.find_slot(WATER) >= 0;
    const bool slotsFull = me.nslots >= R.slot_cap;
    const int lastEl = me.nslots > 0 ? me.slot_el[me.nslots - 1] : -1;
    const bool kit = hasB && hasW;
    if (kit) c.wE[WATER] = 0.9;
    if (!ngoal && hasB != hasW && (!slotsFull || (lastEl != BOLT && lastEl != WATER))) {
        const int missing = hasB ? WATER : BOLT;
        int bestF = INF;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!okCell(x, y) || e.is_water(x, y) || !e.source_near(missing, x, y)) continue;
                int o = e.player_at(x, y);
                if (o >= 0 && o != me.seat) continue;
                goal[static_cast<size_t>(e.idx(x, y))] = 1;
                ++ngoal;
                bestF = std::min(bestF, F[static_cast<size_t>(e.idx(x, y))]);
            }
        if (ngoal && bestF <= 66) {
            c.wpos = 2.2;
            mode = 8;
        } else {
            std::fill(goal.begin(), goal.end(), 0);
            ngoal = 0;
        }
    }
    // 2. the orb
    if (!ngoal && F[ci] < INF) {
        bool soon = e.orb_here || (e.orb_next - now <= F[ci] + 24);
        if (soon && (me.x != ox || me.y != oy || !e.orb_here)) {
            int holder = e.player_at(ox, oy);
            bool mine = holder == me.seat;
            int bestEn = INF;
            for (int s : en) {
                const Player& p = e.players[static_cast<size_t>(s)];
                bestEn = std::min(bestEn, cheb(p.x, p.y, ox, oy) * 3);
            }
            if (mine || en.size() <= 1 || F[ci] <= bestEn + 6) {
                goal[ci] = 1;
                ++ngoal;
                bool needy = me.hp < 60 || !(fire >= 3 || bolt >= 4);
                c.wpos = e.orb_here ? (needy ? 4.5 : 3.0) : 1.6;
                mode = 2;
            }
        }
    }
    // 3. put out own fire
    bool boltAround = false;
    for (int s : en) {
        const Player& p = e.players[static_cast<size_t>(s)];
        if (p.energy(BOLT) >= 4 && cheb(me.x, me.y, p.x, p.y) <= 11) boltAround = true;
    }
    if (!ngoal && me.burning > 8 && !boltAround) {
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (okCell(x, y) && e.is_water(x, y) && F[static_cast<size_t>(e.idx(x, y))] <= 13 && e.player_at(x, y) < 0) {
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
        if (ngoal) {
            c.wpos = 2.5;
            mode = 3;
        }
    }
    // 4. refill
    bool power = fire >= 3 || bolt >= 4 || me.charging || (pitMap && (water >= 4 || wind >= 5));
    int nearEn = INF;
    for (int s : en) {
        const Player& p = e.players[static_cast<size_t>(s)];
        nearEn = std::min(nearEn, cheb(me.x, me.y, p.x, p.y));
    }
    bool topup = false;
    if (!ngoal && power && nearEn >= 7) {
        // nobody close: top up when clearly below full
        if ((me.find_slot(FIRE) >= 0 && fire < 8) || (me.find_slot(BOLT) >= 0 && bolt < 8)) topup = true;
        if (kit && water < 10) topup = true;
    }
    if (!ngoal && (!power || topup)) {
        bool want[EL_COUNT];
        want[FIRE] = fire < 10;
        want[BOLT] = bolt < 10;
        want[WATER] = (me.find_slot(WATER) >= 0 && water < 6 && pitMap) || (kit && water < 10);
        want[WIND] = me.find_slot(WIND) >= 0 && wind < 6 && pitMap;
        want[ICE] = false;
        if (topup) {
            want[FIRE] = me.find_slot(FIRE) >= 0 && fire < 10;
            want[BOLT] = me.find_slot(BOLT) >= 0 && bolt < 10;
            want[WATER] = kit && water < 11;
        }
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!okCell(x, y)) continue;
                int o = e.player_at(x, y);
                if (o >= 0 && o != me.seat) continue;
                if (e.is_water(x, y)) continue;
                bool ok = false;
                for (int el = 0; el < EL_COUNT && !ok; ++el)
                    if (want[el] && e.source_near(el, x, y)) ok = true;
                if (ok) {
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
            }
        if (ngoal) {
            c.wpos = power ? 1.0 : 1.6;
            mode = 4;
        }
    }
    // 5. attack
    int target = -1;
    if (!en.empty()) {
        double best = 1e18;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            int f = F[static_cast<size_t>(e.idx(p.x, p.y))];
            double v = (f < INF ? f : cheb(me.x, me.y, p.x, p.y) * 3 + 200) + 0.5 * p.hp;
            if (v < best) {
                best = v;
                target = s;
            }
        }
    }
    bool engage = true;
    if (target >= 0 && en.size() >= 3) {
        const Player& tp = e.players[static_cast<size_t>(target)];
        engage = tp.hp <= 60 || me.hp >= tp.hp + 15 || tp.stun > 2 || tp.root > 4 || me.hp >= 90;
    }
    if (!ngoal && target >= 0 && !engage) {
        // crowded and no good fight: stock up instead (any held element below full), away from others
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!okCell(x, y) || e.is_water(x, y)) continue;
                int o = e.player_at(x, y);
                if (o >= 0 && o != me.seat) continue;
                bool ok = false;
                for (int i = 0; i < me.nslots && !ok; ++i)
                    if (me.slot_en[i] < R.energy_cap && e.source_near(me.slot_el[i], x, y)) ok = true;
                if (ok) {
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
            }
        if (ngoal) {
            c.wpos = 0.8;
            mode = 7;
        }
    }
    if (!ngoal && target >= 0 && engage) {
        const Player& tp = e.players[static_cast<size_t>(target)];
        // a jet line that ends in a pit behind the target beats everything else
        if (pitMap && water >= R.jet_cost && tp.pit_safe <= 6 && tp.root <= 4) {
            for (int d = 0; d < 4; ++d) {
                // I would stand on the side opposite to d and push along d
                bool pit = false;
                for (int k = 1; k <= R.jet_push; ++k) {
                    int x = tp.x + DX[d] * k, y = tp.y + DY[d] * k;
                    if (!e.inside(x, y)) break;
                    if (e.cell(x, y).t == PIT) {
                        pit = true;
                        break;
                    }
                    if (!e.passable(x, y) || e.player_at(x, y) >= 0) break;
                }
                if (!pit) continue;
                for (int k = 1; k <= R.jet_range; ++k) {
                    int x = tp.x - DX[d] * k, y = tp.y - DY[d] * k;
                    if (e.stops_beam(x, y)) break;
                    int o = e.inside(x, y) ? e.player_at(x, y) : -1;
                    if (o >= 0 && o != me.seat) break;
                    if (!okCell(x, y)) continue;
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
            }
        }
        if (!ngoal && (fire >= 1 || water >= 2)) {
            int rr = fire >= 1 ? R.flame_range : std::min(4, R.jet_range);
            for (int d = 0; d < 4; ++d)
                for (int k = 1; k <= rr; ++k) {
                    int x = tp.x + DX[d] * k, y = tp.y + DY[d] * k;
                    if (e.stops_beam(x, y)) break;
                    if (!okCell(x, y)) continue;
                    int o = e.player_at(x, y);
                    if (o >= 0 && o != me.seat) continue;
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
        }
        if (!ngoal) {
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x) {
                    int d = cheb(x, y, tp.x, tp.y);
                    if (d < 2 || d > 3 || !okCell(x, y)) continue;
                    goal[static_cast<size_t>(e.idx(x, y))] = 1;
                    ++ngoal;
                }
        }
        if (ngoal) {
            c.wpos = 0.6;
            mode = 5;
        }
    }
    if (ngoal) {
        c.G = dist_map(e, me.seat, goal, safeL, lay);
        c.hasGoal = c.G[static_cast<size_t>(e.idx(me.x, me.y))] < INF;
    }

    // ---- candidates ----------------------------------------------------------------------------------------
    auto hitp_for = [&](const Player& p, int delay, bool strike) {
        int imm = std::max(p.stun, p.root) - 1;
        double q = p_delay(delay - std::max(0, imm));
        if (p.chan_el >= 0 || p.charging) q = std::max(q, 0.6);
        if (still[static_cast<size_t>(p.seat)] >= 3) q = std::max(q, 0.6);
        if (strike && e.is_water(p.x, p.y)) q = std::max(q, 0.55);
        return q;
    };
    std::vector<Cand> cands;
    auto add = [&](const Value& a, double hp, double bonus) { cands.push_back(Cand{a, hp, bonus}); };

    // spear bookkeeping
    double idleBonus = 0;
    int cgoal = 0;
    if (me.charging) {
        cgoal = std::min(6, me.charge + bolt);
        if (cgoal < 4) cgoal = std::min(R.spear_max, me.charge + bolt);
        bool inr = false;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (cheb(me.x, me.y, p.x, p.y) <= R.spear_range(cgoal) + 1) inr = true;
        }
        c.chargeUseful = inr;
        if (inr && me.charge < cgoal) idleBonus = 0.7 * R.spear_damage(cgoal);
    } else {
        c.chargeUseful = true;
    }

    // A move that should have happened but did not (two players wanting one cell): stop insisting for a while.
    static int lastDir = -1, lastX = -1, lastY = -1, lastTick = -100, banDir = -1, banUntil = -1;
    if (lastDir >= 0 && lastTick == now - R.decision_ticks && lastX == me.x && lastY == me.y) {
        int nx = me.x + DX[lastDir], ny = me.y + DY[lastDir];
        if (e.passable(nx, ny) && e.player_at(nx, ny) < 0 && me.root <= 1 && me.stun <= 1) {
            banDir = lastDir;
            banUntil = now + R.decision_ticks * (1 + (me.seat % 3));
        }
    }
    lastDir = -1;
    // somebody rooted or stunned long enough within spear reach: charge for them, and throw as soon as possible
    bool heldNear = false;
    for (int s : en) {
        const Player& p = e.players[static_cast<size_t>(s)];
        int d = cheb(me.x, me.y, p.x, p.y);
        if (std::max(p.root, p.stun) >= 5 && d <= 5 && d >= 1) heldNear = true;
        if (me.charging && me.charge >= R.spear_min && std::max(p.root, p.stun) >= 2 && d <= R.spear_range(me.charge) && me.cd <= 1)
            idleBonus = 0;
    }
    add(player::idle(), 0.5, idleBonus);
    std::vector<int> moveIdx(4, -1);
    if (std::max(me.move_cd, me.root) <= 2)
        for (int d = 0; d < 4; ++d) {
            int nx = me.x + DX[d], ny = me.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            if (d == banDir && now < banUntil) continue;
            moveIdx[static_cast<size_t>(d)] = static_cast<int>(cands.size());
            add(player::move(d), 0.5, 0);
        }
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.chan_el == el) continue;
        if (me.energy(el) >= R.energy_cap) continue;
        if (!e.source_near(el, me.x, me.y)) continue;
        double bonus = 0;
        if (me.find_slot(el) < 0 && slotsFull) {
            if (lastEl == BOLT || lastEl == WATER) continue;  // a new element replaces the last slot: keep the pair
            if (el == BOLT || el == WATER) bonus = (el == BOLT ? hasW : hasB) ? 9.0 : 2.0;
            else bonus = -4.0;
        }
        add(player::draw(el), 0.5, bonus);
    }
    bool tornadoNear = false;
    for (const Tornado& t : e.tornadoes)
        if (t.owner != me.seat && cheb(me.x, me.y, t.x, t.y) <= 5 && t.end - now >= 3) tornadoNear = true;
    const bool canCast = me.cd <= 1;
    const size_t firstCast = cands.size();
    size_t maxEn = std::min<size_t>(en.size(), 5);
    if (canCast) {
        // flame / jet along the four lines
        for (int d = 0; d < 4; ++d) {
            bool fl = false, jt = false;
            for (size_t i = 0; i < maxEn; ++i) {
                const Player& p = e.players[static_cast<size_t>(en[i])];
                int dx = p.x - me.x, dy = p.y - me.y;
                if (sgn(dx) != DX[d] || sgn(dy) != DY[d]) continue;
                int dist = std::abs(dx) + std::abs(dy);
                if (dx != 0 && dy != 0) continue;
                if (dist <= R.flame_range) fl = true;
                if (dist <= R.jet_range) jt = true;
            }
            if (fl && fire >= R.flame_cost) add(player::flame(d), 0.9, 0);
            if (jt && water >= R.jet_cost) add(player::jet(d), 0.9, 0);
        }
        for (size_t i = 0; i < maxEn; ++i) {
            const Player& p = e.players[static_cast<size_t>(en[i])];
            int dist = cheb(me.x, me.y, p.x, p.y);
            if (fire >= R.cost[FIRE] && dist <= R.range[FIRE]) add(player::fireball(p.x, p.y), hitp_for(p, std::max(1, dist), false), 0);
            if (bolt >= R.cost[BOLT] && dist <= R.range[BOLT] && !me.charging) {
                double q = hitp_for(p, R.bolt_delay, true);
                if (water >= R.rain_cost && dist >= 2) q = std::max(q, 0.8);  // rain follows when it lands
                add(player::strike(p.x, p.y), q, 0);
            }
            if (bolt >= R.chain_cost && dist <= R.chain_range && !me.charging) add(player::chain(p.seat), 0.95, 0);
            if (me.charging && me.charge >= R.spear_min && dist <= R.spear_range(me.charge) && dist >= 1) {
                int sp = std::max(1, R.spear_speed(me.charge));
                int fl = (dist + sp - 1) / sp;
                double q = hitp_for(p, fl, false);
                if (fl <= 1) q = std::max(q, 0.85);
                add(player::spear(p.x, p.y), q, 0);
            }
            if (ice >= 1 && dist <= R.range[ICE] && p.root <= 1) {
                double bonus = -1.0;
                if (fire >= R.cost[FIRE] && dist <= 3) bonus = 9.0;
                else if (bolt >= 4 && dist <= 5 && !me.charging) bonus = 8.0;  // root, charge, spear
                if (bonus > 0) add(player::freeze(p.x, p.y, 1), 0.9, bonus);
            }
            if (wind >= R.cost[WIND] && i < 2) {
                // on the enemy, or better on a burning cell next to them (it becomes a fire tornado)
                int nt = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int x = p.x + dx, y = p.y + dy;
                        if (!e.passable(x, y) || cheb(me.x, me.y, x, y) > R.range[WIND]) continue;
                        if (cheb(me.x, me.y, x, y) <= 2) continue;  // not on top of myself
                        bool h = hot(e, x, y);
                        if (!h && (dx != 0 || dy != 0)) continue;
                        if (h && nt >= 2) continue;
                        if (h) ++nt;
                        add(player::tornado(x, y), 0.8, h ? 13.0 : 6.0);
                    }
            }
        }
        // my strike lands in this window: rain on it so the puddle conducts
        if (water >= R.rain_cost)
            for (const Shot& sh : e.shots) {
                if (sh.owner != me.seat || sh.skill != SK_STRIKE || (sh.t1 != now && sh.t1 != now + 1)) continue;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int cx = sh.x + dx, cy = sh.y + dy;
                        if (!e.inside(cx, cy) || cheb(me.x, me.y, cx, cy) > R.rain_range) continue;
                        if (cheb(me.x, me.y, cx, cy) <= 1) continue;
                        bool near = false;
                        int cover = 0;  // cells the enemies can be on after their move that the cloud covers
                        for (int s : en) {
                            const Player& p = e.players[static_cast<size_t>(s)];
                            if (cheb(p.x, p.y, cx, cy) > 2) continue;
                            near = true;
                            if (cheb(p.x, p.y, cx, cy) <= 1) cover += 2;
                            for (int k = 0; k < 4; ++k) {
                                int nx = p.x + DX[k], ny = p.y + DY[k];
                                if (e.passable(nx, ny) && cheb(nx, ny, cx, cy) <= 1) ++cover;
                            }
                        }
                        if (near) add(player::rain(cx, cy), 0.9, 0.7 * cover);
                    }
            }
        // an enemy strike about to land near me: ice on its cell does not conduct, whatever rain comes with it
        if (ice >= 1)
            for (const Shot& sh : e.shots) {
                if (sh.skill != SK_STRIKE || sh.owner == me.seat) continue;
                if (e.players[static_cast<size_t>(sh.owner)].team == me.team) continue;
                if (sh.t1 - now > 3 || (sh.x == me.x && sh.y == me.y)) continue;
                int d = cheb(sh.x, sh.y, me.x, me.y);
                if (d > 3 || d > R.range[ICE] || e.cell(sh.x, sh.y).ice > 0) continue;
                add(player::freeze(sh.x, sh.y, 1), 0.9, 0);
            }
        // lead shots at walkers
        for (size_t i = 0; i < std::min<size_t>(maxEn, 3); ++i) {
            const Player& p = e.players[static_cast<size_t>(en[i])];
            int d = mdir[static_cast<size_t>(p.seat)];
            if (d < 0 || p.stun > 1 || p.root > 1) continue;
            for (int k = 1; k <= 2; ++k) {
                int x = p.x + DX[d] * k, y = p.y + DY[d] * k;
                if (!e.passable(x, y)) break;
                int dist = cheb(me.x, me.y, x, y);
                if (fire >= R.cost[FIRE] && dist <= R.range[FIRE] && dist >= 1) add(player::fireball(x, y), 0.6, 0);
                if (k == 2 && bolt >= R.cost[BOLT] && dist <= R.range[BOLT] && !me.charging) add(player::strike(x, y), 0.5, 0);
            }
        }
        // an ice wall in the way of a tornado that comes for me
        if (ice >= R.cost[ICE])
            for (const Tornado& t : e.tornadoes) {
                if (t.owner == me.seat || e.players[static_cast<size_t>(t.owner)].team == me.team) continue;
                int dx = t.x - me.x, dy = t.y - me.y, dd = std::max(std::abs(dx), std::abs(dy));
                if (dd < 2 || dd > 4 || t.end - now < 8) continue;
                int d1 = std::abs(dx) >= std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
                if (!e.shield_cells(me.x, me.y, d1).empty()) add(player::shield(d1), 0.9, 2.0);
                break;
            }
        // blow away a ball or spear that is about to hit me when stepping aside is not enough
        if (wind >= 4) {
            bool inc = false;
            for (const Shot& sh : e.shots) {
                if (sh.owner == me.seat || sh.skill == SK_STRIKE) continue;
                if (sh.skill == SK_SPEAR ? cheb(sh.x, sh.y, me.x, me.y) <= 1 : (sh.x == me.x && sh.y == me.y)) inc = true;
            }
            if (inc) add(player::gust(std::min(wind, R.gust_max)), 0.9, 0);
        }
        if (nearEn <= 3) {
            if (wind >= 1 && nearEn <= 1) add(player::gust(std::min(wind, 2)), 0.9, 0);
            if (wind >= 3 && nearEn <= 2) add(player::gust(std::min(wind, 5)), 0.9, 0);
            if (wind >= 6) add(player::gust(6), 0.9, 0);
        }
        if (me.burning > 6 && water >= R.cost[WATER] && !boltAround) add(player::waterball(me.x, me.y), 0.5, 0);
        if (wind >= 2)
            for (const Tornado& t : e.tornadoes) {
                if (t.owner == me.seat || e.players[static_cast<size_t>(t.owner)].team == me.team) continue;
                int d = cheb(me.x, me.y, t.x, t.y);
                int P = std::min(wind, R.gust_max);
                if (d > R.gust_radius(P)) continue;
                int left = t.end - now;
                add(player::gust(P), 0.9, left <= P * R.gust_cut ? 9.0 : 5.0);
                break;
            }
        if (bolt >= R.cost[BOLT] && water >= R.cost[WATER])
            for (size_t i = 0; i < std::min<size_t>(maxEn, 2); ++i) {
                const Player& p = e.players[static_cast<size_t>(en[i])];
                int dist = cheb(me.x, me.y, p.x, p.y);
                if (dist < 3 || dist > R.range[WATER] || e.is_water(p.x, p.y)) continue;
                add(player::waterball(p.x, p.y), 0.5, 5.0);
            }
        if (!me.charging && bolt >= 4 && nearEn <= 5 && !heldNear) {
            int cg = std::min(6, bolt);
            add(player::charge(), 0.5, 0.42 * R.spear_damage(cg));
        }
    }
    if (!me.charging && bolt >= 3 && heldNear && me.cd <= 6) add(player::charge(), 0.5, 0.8 * R.spear_damage(4));
    // steer own tornado towards the nearest enemy of it
    if (wind >= R.steer_cost) {
        for (const Tornado& t : e.tornadoes) {
            if (t.owner != me.seat || t.end - now < 6) continue;
            int bd = INF, bs = -1;
            for (int s : en) {
                const Player& p = e.players[static_cast<size_t>(s)];
                int d = cheb(t.x, t.y, p.x, p.y);
                if (d < bd) {
                    bd = d;
                    bs = s;
                }
            }
            if (bs < 0 || bd > 7) continue;
            const Player& p = e.players[static_cast<size_t>(bs)];
            int dx = p.x - t.x, dy = p.y - t.y;
            if (dx == 0 && dy == 0) continue;
            int d1 = std::abs(dx) >= std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
            if (t.heading != d1) add(player::steer(d1), 0.9, bd <= 3 ? 4.0 : 2.5);
            else if (t.end - now <= 14 && bd <= 3) add(player::steer(d1), 0.9, 3.0);
        }
    }

    // ---- evaluate ------------------------------------------------------------------------------------------
    static std::FILE* dbg = std::getenv("ELEM_DEBUG") && g.me == 0 ? std::fopen(std::getenv("ELEM_DEBUG"), "w") : nullptr;
    const double budget = (g.turn == 0) ? 200.0 : 9.0;
    double best = -1e18;
    size_t bi = 0;
    c.H = 4;
    for (size_t i = 0; i < cands.size(); ++i) {
        double el = cpu_ms() - t0;
        if (i > 0 && el > budget) break;
        if (el > budget * 0.5) c.deep = false;
        if (el > budget * 0.75) c.H = 3;
        double sc = evaluate(c, cands[i].act, cands[i].hitp) + cands[i].bonus;
        if (mode == 6 && i >= firstCast) sc -= 8.0;
        for (int d = 0; d < 4; ++d)
            if (moveIdx[static_cast<size_t>(d)] == static_cast<int>(i)) {
                double sc2 = evaluate(c, cands[i].act, cands[i].hitp, d) - 0.3;
                if (sc2 > sc) sc = sc2;
                if (tornadoNear)
                    for (int q = 1; q <= 3; q += 2) {
                        // zigzag: a tornado walks one axis at a time and cannot keep up with a diagonal runner
                        double sc3 = evaluate(c, cands[i].act, cands[i].hitp, d, (d + q) % 4) - 0.3;
                        if (sc3 > sc) sc = sc3;
                    }
            }
        if (dbg) std::fprintf(dbg, "t=%d pos=(%d,%d) hp=%d mode=%d cand=%s sc=%.2f\n", now, me.x, me.y, me.hp, mode, ej::dump(cands[i].act).c_str(), sc);
        if (sc > best) {
            best = sc;
            bi = i;
        }
    }
    for (int d = 0; d < 4; ++d)
        if (moveIdx[static_cast<size_t>(d)] == static_cast<int>(bi) && std::max(me.move_cd, me.root) <= 1) {
            lastDir = d;
            lastX = me.x;
            lastY = me.y;
            lastTick = now;
        }
    return cands[bi].act;
}
