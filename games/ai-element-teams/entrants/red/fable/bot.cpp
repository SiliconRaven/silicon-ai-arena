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
    int bx = -1, by = -1;  // where an area spell lands (for the team board)
    int intent = 0;
    double w0 = 0.65;      // weight of the "stands / dodges" enemy model against the "keeps walking" one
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
    std::vector<int> mates;    // seats of my team (me included)
    int focus = -1;            // seat the team is focusing, -1 none
    std::vector<int> danger;   // cells (idx) teammates flagged as dangerous (centre of a 5x5)
    bool followUp = false;     // the team can punish a rooted enemy (bolt / fire ready)
    int avoid = -1;            // cell to stay off (a teammate is taking the orb)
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
double threat(const Engine& e, int me, int x, int y, bool crowd, const std::vector<int>* danger = nullptr) {
    const Player& m = e.players[static_cast<size_t>(me)];
    double t = 0;
    bool inW = e.is_water(x, y);
    if (inW) t += 3.0;
    {
        // keep some room between me and the magma ring: tornadoes, jets and gusts herd people into it
        int gap = e.layer_of(x, y) - e.ring_layer;
        // before the first layer burns there is no magma to be herded into: only mind the clock
        // (otherwise sources on the map edge are off limits for the whole opening)
        const bool live = e.ring_layer > 0 || e.ring_tick(0) - e.tick <= 40;
        if (live && e.ring_layer <= e.last_ring_layer()) {
            if (gap <= 0) t += 9.0;
            else if (gap == 1) t += 4.0;
        }
    }
    for (int k = 0; k < 4; ++k) {
        int nx = x + DX[k], ny = y + DY[k];
        if (e.inside(nx, ny) && e.cell(nx, ny).t == MAGMA) {
            t += 1.5;
            break;
        }
    }
    bool boltW = false;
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
        if (inW && bolt >= e.R.cost[BOLT] && d <= 10) boltW = true;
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
    {
        // outnumbered locally: enemies within reach minus teammates standing with me
        int cnt = 0, mt = 0, nearE = 99, m1 = 0, m2 = 0;
        for (const Player& p : e.players) {
            if (!p.alive || p.seat == me) continue;
            int d = cheb(x, y, p.x, p.y);
            if (p.team != m.team) {
                if (d <= 6) ++cnt;
                nearE = std::min(nearE, d);
            } else {
                if (d <= 6) ++mt;
                if (d <= 1) ++m1;
                else if (d == 2) ++m2;
            }
        }
        // keep apart from teammates while enemies are in reach: area spells hit both, and we block each other;
        // with nobody near (queueing at a source) only a mild nudge
        if (nearE <= 9) t += 5.0 * m1 + 2.0 * m2;
        else t += 1.0 * m1;
        int out = cnt - 1 - mt;
        if (crowd && out > 0) t += 7.0 * out;
    }
    if (danger)
        for (int ci : *danger) {
            int cx = ci % e.w, cy = ci / e.w;
            int d = cheb(x, y, cx, cy);
            if (d <= 1) t += 6.0;
            else if (d == 2) t += 3.0;
        }
    if (boltW) t += 8.0;
    bool pitNear = false;
    if (m.pit_safe <= 4)
        for (int dy = -1; dy <= 1 && !pitNear; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if (e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) {
                    pitNear = true;
                    break;
                }
    if (pitNear) {
        // a water ball landing on my far side, a gust or a tornado throws me in
        t += 1.5;
        for (const Player& p : e.players) {
            if (!p.alive || p.team == m.team) continue;
            int d = cheb(x, y, p.x, p.y);
            if (p.energy(WATER) >= e.R.cost[WATER] && d <= e.R.range[WATER] + 1) {
                t += 5.0;
                break;
            }
        }
    }
    if (m.wet > 3 || inW)
        for (const Player& p : e.players) {
            if (!p.alive || p.team == m.team) continue;
            if (p.energy(ICE) >= 1 && cheb(x, y, p.x, p.y) <= e.R.range[ICE] + 1) {
                t += 3.0;  // wet: a freeze anywhere next to me roots me
                break;
            }
        }
    for (const Tornado& tr : e.tornadoes) {
        if (tr.owner == me) continue;
        // steps it needs before I am inside its 3 x 3 (it walks one axis at a time)
        int d = std::max(0, std::abs(x - tr.x) - 1) + std::max(0, std::abs(y - tr.y) - 1);
        double k = tr.kind == TK_PLAIN || tr.kind == TK_WATER ? 1.0 : 1.8;
        if (tr.end - e.tick < 3) continue;
        if (pitNear) k *= 2.2;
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


// Assumed enemy behaviour inside the simulation: model 0 steps out of fire and away from incoming shots,
// model 1 only steps out of fire. Both pour rain under their own strike the moment it lands.
void enemy_acts(const Engine& s, int me, int myTeam, int model, std::vector<Value>& acts, const std::vector<int>& mdir) {
    for (const Player& p : s.players) {
        if (p.seat == me) continue;
        Value a = ej::obj();
        bool steered = false;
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
                if (cheb(p.x, p.y, t.x, t.y) > s.R.steer_range) break;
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
    sc -= 2.0 * m1.stun + 1.2 * m1.root;
    if (m1.root > std::max(0, m0.root - 2 * c.H) || m1.root_safe > m0.root_safe + 1) sc -= 20.0;  // newly frozen: shatter bait
    if (m1.alive && hot(s, m1.x, m1.y)) sc -= 12;
    int dk = 0;
    for (int a : c.mates) dk += s.players[static_cast<size_t>(a)].kills - b.players[static_cast<size_t>(a)].kills;
    for (int v = 0; v < n; ++v) {
        if (v == me) continue;
        const Player& p0 = b.players[static_cast<size_t>(v)];
        const Player& p1 = s.players[static_cast<size_t>(v)];
        if (!p0.alive) continue;
        int ddMe = s.dmg_to[static_cast<size_t>(v * n + me)] - b.dmg_to[static_cast<size_t>(v * n + me)];
        if (p0.team == c.team) {
            // a teammate: whatever it loses costs the team, what I do to it costs double
            int lost = p0.hp - (p1.alive ? p1.hp : 0);
            sc -= 1.0 * lost + 2.5 * ddMe;
            if (!p1.alive) sc -= 300;
            if (ddMe > 0 || p1.last_enemy == me) sc -= 6.0;
            sc -= 1.0 * std::max(0, p1.stun - std::max(0, p0.stun - 2 * c.H));
            sc -= 0.8 * std::max(0, p1.root - std::max(0, p0.root - 2 * c.H));
            continue;
        }
        int dd = 0;
        for (int a : c.mates) dd += s.dmg_to[static_cast<size_t>(v * n + a)] - b.dmg_to[static_cast<size_t>(v * n + a)];
        double wd = 1.0 + (p0.hp <= 45 ? 0.5 : 0.0) + (v == c.focus ? 0.25 : 0.0);
        double val = wd * std::min(dd, p0.hp);
        if (p1.alive) {
            if (p1.burning > 0 && p1.burn_owner == me) {
                int prev = (p0.burn_owner == me) ? std::max(0, p0.burning - 2 * c.H) : 0;
                val += 0.6 * std::max(0, p1.burning - prev);
            }
            val += 1.5 * p1.stun + (c.followUp ? 1.1 : 0.4) * std::max(0, p1.root - std::max(0, p0.root - 2 * c.H));
            if (ddMe > 0 || (p1.last_enemy == me && p0.last_enemy != me)) val += 1.0;  // tagged for kill credit
        }
        // what magma or others do to somebody I tagged last (pushed into magma: the kill would be mine)
        if (p1.last_enemy == me) {
            int other = (p0.hp - (p1.alive ? p1.hp : 0)) - dd;
            if (other > 0) val += 0.5 * std::min(other, p0.hp);
        }
        sc += hitp * val;
    }
    sc += 60.0 * hitp * dk;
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
    if (c.avoid >= 0 && m1.alive && b.idx(m1.x, m1.y) == c.avoid) sc -= 15;
    if (m1.alive) sc -= threat(s, me, m1.x, m1.y, c.crowd, &c.danger) * (m0.hp < 45 ? (c.crowd ? 1.5 : 1.2) : 1.0) * c.thrMul;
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

double evaluate(const Ctx& c, const Value& act, double hitp, int follow = -1, int follow2 = -1, double w0 = 0.65) {
    double a = eval_model(c, act, std::max(hitp, 0.9), 0, follow, follow2);
    double b = eval_model(c, act, hitp, 1, follow, follow2);
    return w0 * a + (1.0 - w0) * b;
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

    std::vector<int> en, mates, others;  // enemies alive, my team (me included, alive), teammates alive (not me)
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        if (p.team != me.team) en.push_back(p.seat);
        else {
            mates.push_back(p.seat);
            if (p.seat != me.seat) others.push_back(p.seat);
        }
    }
    const int tsz = std::max(1, R.team_size), mySlot = me.seat % tsz, teamBase = me.seat - mySlot;
    // ---- team board: bit0-3 focus seat+1, bit4-8 X, bit9-13 Y, bit14-15 K (1 danger 5x5, 2 going there), bit16-18 intent
    int boardFocus = -1;
    std::vector<int> dangerCells;
    std::vector<int> mateGoing(static_cast<size_t>(tsz), -1);  // cell a teammate says it walks to
    std::vector<int> mateIntent(static_cast<size_t>(tsz), 0);
    if (tsz > 1) {
        static const int ORDER[3] = {1, 0, 2};
        for (int oi = 0; oi < 3 && boardFocus < 0; ++oi) {
            int sl = ORDER[oi];
            if (sl == mySlot) break;  // my own pick comes before the slots after me in the agreed order
            if (sl >= tsz) continue;
            const Player& q = e.players[static_cast<size_t>(teamBase + sl)];
            if (!q.alive) continue;
            int w = g.board.get(sl), t = (w & 15) - 1;
            if (t >= 0 && t < n && e.players[static_cast<size_t>(t)].alive && e.players[static_cast<size_t>(t)].team != me.team) boardFocus = t;
        }
        for (int sl = 0; sl < tsz; ++sl) {
            if (sl == mySlot) continue;
            const Player& q = e.players[static_cast<size_t>(teamBase + sl)];
            if (!q.alive) continue;
            int w = g.board.get(sl), bx = (w >> 4) & 31, by = (w >> 9) & 31, k = (w >> 14) & 3;
            mateIntent[static_cast<size_t>(sl)] = (w >> 16) & 7;
            if (!e.inside(bx, by)) continue;
            if (k == 1) dangerCells.push_back(e.idx(bx, by));
            if (k == 2) mateGoing[static_cast<size_t>(sl)] = e.idx(bx, by);
        }
    }
    auto mateNear = [&](int x, int y, int r) {
        for (int s : others) {
            const Player& q = e.players[static_cast<size_t>(s)];
            if (cheb(q.x, q.y, x, y) <= r) return true;
        }
        return false;
    };
    // water connected to (x, y) that carries a teammate or me (a strike / chain / spear there would zap us)
    auto waterHasMate = [&](int x, int y) {
        if (!e.is_water(x, y)) return false;
        std::vector<int> comp;
        e.water_distances(x, y, &comp);
        for (int i : comp) {
            int cx = i % e.w, cy = i / e.w;
            for (int s : mates) {
                const Player& q = e.players[static_cast<size_t>(s)];
                if (cheb(q.x, q.y, cx, cy) <= (s == me.seat ? 0 : 1)) return true;
            }
        }
        return false;
    };
    // a freeze at (x, y) turns flying water balls next to it into ice balls: not when one would land on us
    auto freezeBallRisk = [&](int x, int y) {
        const int due = now + R.freeze_delay;
        for (const Shot& sh : e.shots) {
            if (sh.skill != SK_WATERBALL) continue;
            bool near = false;
            for (int t = due - 1; t <= due + 1 && !near; ++t) {
                int k = std::min(sh.len(), std::max(0, (t - sh.t0) * std::max(1, R.speed[WATER])));
                std::pair<int, int> cc = sh.at(k);
                if (cheb(cc.first, cc.second, x, y) <= 1) near = true;
            }
            if (!near) continue;
            if (cheb(sh.x, sh.y, me.x, me.y) <= 2) return true;
            for (int o : others) {
                const Player& q = e.players[static_cast<size_t>(o)];
                if (cheb(sh.x, sh.y, q.x, q.y) <= 2) return true;
            }
        }
        return false;
    };
    bool anyMateInWater = false;
    for (int s : mates) {
        const Player& q = e.players[static_cast<size_t>(s)];
        if (e.is_water(q.x, q.y)) anyMateInWater = true;
    }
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
        int kk = std::min(k, 4);
        c.whp = std::min(2.6, 1.4 + 0.2 * (kk - 1));
        c.thrMul = 1.0 + 0.15 * (kk - 1);
        c.crowd = k >= 2;
        c.mates = mates;
        c.danger = dangerCells;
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
        // my layer burns soon: nothing else matters
        const int burnTick = R.ring_start + myL * R.ring_every;
        if (burnTick - now <= 50) {
            c.wpos = 8.0;
            c.thrMul *= 0.4;
        }
    }
    // 1b. out of the water when somebody could electrify it
    if (!ngoal && e.is_water(me.x, me.y)) {
        bool boltNear = false;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (p.energy(BOLT) >= R.cost[BOLT] && cheb(me.x, me.y, p.x, p.y) <= 12) boltNear = true;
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
    // 0. who to fight, and whether to fight at all (needed by the modes below)
    int target = -1;
    if (!en.empty()) {
        double best = 1e18;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            int f = F[static_cast<size_t>(e.idx(p.x, p.y))];
            double v = (f < INF ? f : cheb(me.x, me.y, p.x, p.y) * 3 + 200) + 0.5 * p.hp;
            for (int o : others) {
                const Player& q = e.players[static_cast<size_t>(o)];
                v += 1.0 * cheb(q.x, q.y, p.x, p.y);  // somebody the whole team can reach
            }
            if (s == boardFocus) v -= 36;
            if (p.root > 3 || p.stun > 3) v -= 15;
            if (v < best) {
                best = v;
                target = s;
            }
        }
    }
    c.focus = boardFocus >= 0 ? boardFocus : target;
    {
        bool fu = bolt >= R.cost[BOLT] || fire >= R.cost[FIRE] || me.charging;
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            if (q.energy(BOLT) >= R.cost[BOLT] || q.energy(FIRE) >= R.cost[FIRE]) fu = true;
        }
        c.followUp = fu;
    }
    bool engage = true;
    bool regroup = false;
    int teamsAlive = 0;
    {
        std::vector<char> seen(static_cast<size_t>(std::max(1, R.team_count)), 0);
        for (const Player& p : e.players)
            if (p.alive && p.team >= 0 && p.team < R.team_count && !seen[static_cast<size_t>(p.team)]) {
                seen[static_cast<size_t>(p.team)] = 1;
                ++teamsAlive;
            }
    }
    // two teams left: nobody else will do the fighting for us, sitting back only loses to the ring
    const bool duelPhase = teamsAlive <= 2;
    // standing on one cell for long without drawing or charging: whatever goal held me there is not working
    const bool stalled = still[static_cast<size_t>(me.seat)] >= 12 && me.chan_el < 0 && !me.charging;
    if (target >= 0 && en.size() >= 3) {
        const Player& tp = e.players[static_cast<size_t>(target)];
        if (duelPhase) engage = !(me.hp < 40 && tp.hp > me.hp + 30);
        else engage = tp.hp <= 60 || me.hp >= tp.hp + 15 || tp.stun > 2 || tp.root > 4 || me.hp >= 90;
    }
    if (target >= 0 && !others.empty() && !duelPhase) {
        const Player& tp = e.players[static_cast<size_t>(target)];
        int foes = 0, friends = 1;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (p.team == tp.team && cheb(p.x, p.y, tp.x, tp.y) <= 5) ++foes;
        }
        int nearMate = INF;
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            if (cheb(q.x, q.y, tp.x, tp.y) <= 8) ++friends;
            nearMate = std::min(nearMate, cheb(q.x, q.y, me.x, me.y));
        }
        bool weak = tp.hp <= 35 || tp.stun > 3 || tp.root > 5;
        if (foes > friends && !weak && cheb(me.x, me.y, tp.x, tp.y) <= 12) {
            engage = false;
            regroup = nearMate > 4;
        }
    }
    auto mateDist = [&](int x, int y) {
        int best = INF;
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            best = std::min(best, cheb(q.x, q.y, x, y));
        }
        return best;
    };
    // a source far from every teammate: going there splits the team
    auto farSource = [&](int x, int y) { return !others.empty() && mateDist(x, y) > 9; };
    bool alone = false;
    {
        int nearFoes = 0, nearMates = 0;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (cheb(p.x, p.y, me.x, me.y) <= 7) ++nearFoes;
        }
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            if (cheb(q.x, q.y, me.x, me.y) <= 5) ++nearMates;
        }
        alone = nearMates == 0 && nearFoes >= 2;
        if (alone && !others.empty() && (!duelPhase || me.hp < 60)) regroup = true;
        if (duelPhase && !(alone && me.hp < 60)) regroup = false;
        if (duelPhase && !others.empty() && nearFoes == 0 && mateDist(me.x, me.y) > 8) {
            regroup = true;
            alone = true;
        }
        if (stalled) {
            engage = true;
            regroup = false;
        }
    }
    if (duelPhase) c.thrMul *= 0.75;
    if (still[static_cast<size_t>(me.seat)] >= 25 && me.chan_el < 0 && !me.charging) c.thrMul *= 0.5;
    auto contested = [&](int x, int y) {
        int nE = 0, nM = 1;
        for (int s : en) {
            const Player& p = e.players[static_cast<size_t>(s)];
            if (cheb(p.x, p.y, x, y) <= 4) ++nE;
        }
        if (nE < 2) return false;
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            if (cheb(q.x, q.y, x, y) <= 4) ++nM;
        }
        return nM < nE;
    };
    auto regroupGoal = [&]() {
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!okCell(x, y) || e.is_water(x, y)) continue;
                int o = e.player_at(x, y);
                if (o >= 0 && o != me.seat) continue;
                int best = INF;
                for (int q : others) best = std::min(best, cheb(e.players[static_cast<size_t>(q)].x, e.players[static_cast<size_t>(q)].y, x, y));
                if (best < 2 || best > 3) continue;
                goal[static_cast<size_t>(e.idx(x, y))] = 1;
                ++ngoal;
            }
        if (ngoal) {
            c.wpos = 1.4;
            mode = 9;
        }
        };
    if (!ngoal && regroup && alone) {
        regroupGoal();
        if (mode == 9) c.wpos = 2.2;
    }
    // 1c. complete the bolt + water pair (strike + rain) while the swap only costs a spare element
    const bool hasB = me.find_slot(BOLT) >= 0, hasW = me.find_slot(WATER) >= 0;
    const bool slotsFull = me.nslots >= R.slot_cap;
    const int lastEl = me.nslots > 0 ? me.slot_el[me.nslots - 1] : -1;
    const bool kit = hasB && hasW;
    if (kit) c.wE[WATER] = 0.9;
    if (!ngoal && !hasB && !stalled) {
        const int missing = BOLT;
        int bestF = INF;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!okCell(x, y) || e.is_water(x, y) || !e.source_near(missing, x, y) || contested(x, y) || farSource(x, y)) continue;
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
    // 2. the orb: the closest of us takes it and says so on the board; the others stay off the cell
    bool goingOrb = false, yieldOrb = false;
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
            if (!others.empty() && !mine) {
                std::vector<char> og(N, 0);
                og[ci] = 1;
                std::vector<int> OD = dist_map(e, me.seat, og, safeL, lay);
                const int myD = OD[static_cast<size_t>(e.idx(me.x, me.y))];
                for (int s : others) {
                    const Player& q = e.players[static_cast<size_t>(s)];
                    int sl = q.seat % tsz;
                    int dq = OD[static_cast<size_t>(e.idx(q.x, q.y))];
                    if (q.x == ox && q.y == oy) yieldOrb = true;
                    bool declared = mateGoing[static_cast<size_t>(sl)] == static_cast<int>(ci);
                    if (declared && (dq < myD || (dq == myD && sl < mySlot))) yieldOrb = true;
                    if (dq + 18 < myD) yieldOrb = true;  // far closer anyway
                }
            }
            if (!yieldOrb && (mine || en.size() <= 1 || F[ci] <= bestEn + 6)) {
                goal[ci] = 1;
                ++ngoal;
                bool needy = me.hp < 60 || !(fire >= 3 || bolt >= R.cost[BOLT]);
                c.wpos = e.orb_here ? (needy ? 4.5 : 3.0) : 1.6;
                mode = 2;
                goingOrb = true;
            }
        }
    }
    if (yieldOrb) c.avoid = static_cast<int>(ci);
    // 3. put out own fire
    bool boltAround = false;
    for (int s : en) {
        const Player& p = e.players[static_cast<size_t>(s)];
        if (p.energy(BOLT) >= R.cost[BOLT] && cheb(me.x, me.y, p.x, p.y) <= 11) boltAround = true;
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
    bool power = fire >= 3 || bolt >= R.cost[BOLT] || me.charging || (pitMap && (water >= 4 || wind >= 5));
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
    // two teams left: a top-up must not pull me away from the team or from a fight my teammates are in
    bool tightTop = false;
    if (topup && duelPhase && !others.empty()) {
        tightTop = true;
        for (int o : others) {
            const Player& q = e.players[static_cast<size_t>(o)];
            for (int s : en) {
                const Player& p = e.players[static_cast<size_t>(s)];
                if (cheb(q.x, q.y, p.x, p.y) <= 6) topup = false;
            }
        }
    }
    if (!ngoal && (!power || topup) && !stalled) {
        bool want[EL_COUNT];
        const bool freeSlot = !slotsFull;
        const bool needDmg = !hasB && me.find_slot(FIRE) < 0;
        want[FIRE] = fire < 10 && (me.find_slot(FIRE) >= 0 || freeSlot || needDmg);
        want[BOLT] = bolt < 10;
        want[WATER] = (me.find_slot(WATER) >= 0 && water < 6);
        want[WIND] = me.find_slot(WIND) >= 0 && wind < 6 && pitMap;
        want[ICE] = me.find_slot(ICE) >= 0 && ice < 3;
        if (topup) {
            want[FIRE] = me.find_slot(FIRE) >= 0 && fire < 10;
            want[BOLT] = me.find_slot(BOLT) >= 0 && bolt < 10;
            want[WATER] = kit && water < 11;
        }
        for (int pass = 0; pass < 2 && !ngoal; ++pass)
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x) {
                    if (!okCell(x, y)) continue;
                    int o = e.player_at(x, y);
                    if (o >= 0 && o != me.seat) continue;
                    if (e.is_water(x, y) || contested(x, y)) continue;
                    if (pass == 0 && farSource(x, y)) continue;
                    if (tightTop && topup && mateDist(x, y) > 5) continue;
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
    // 5. attack (target, engage and regroup were decided above)
    if (!ngoal && regroup) regroupGoal();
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
            c.wpos = duelPhase ? 1.0 : 0.6;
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
    auto add = [&](const Value& a, double hp, double bonus) { cands.push_back(Cand{a, hp, bonus, -1, -1, 0, 0.65}); };
    auto addAt = [&](const Value& a, double hp, double bonus, int x, int y, int intent) {
        cands.push_back(Cand{a, hp, bonus, x, y, intent, 0.65});
    };
    // fast shots at somebody who is walking: trust the "keeps walking" model more
    auto addW = [&](const Value& a, double hp, double bonus, int x, int y, int intent, double w0) {
        cands.push_back(Cand{a, hp, bonus, x, y, intent, w0});
    };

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
            // stepping from safe ground into magma to dodge something costs more than it saves
            add(player::move(d), 0.5, (e.cell(nx, ny).t == MAGMA && !hot(e, me.x, me.y) && mode != 1) ? -25.0 : 0.0);
        }
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.chan_el == el) continue;
        if (me.energy(el) >= R.energy_cap) continue;
        if (!e.source_near(el, me.x, me.y)) continue;
        double bonus = 0;
        if (me.find_slot(el) < 0 && slotsFull) {
            // a new element replaces the last slot: only bolt is worth it, or fire when I hold neither
            const bool fireOK = el == FIRE && !hasB && lastEl != BOLT;
            if ((el != BOLT || lastEl == BOLT) && !fireOK) continue;
            bonus = el == BOLT ? 9.0 : 5.0;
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
            if (!fl && !jt) continue;
            // the first player on the line must not be one of us, and no teammate right beside the near part of it
            bool mateLine = false;
            for (int k = 1; k <= R.jet_range; ++k) {
                int x = me.x + DX[d] * k, y = me.y + DY[d] * k;
                if (e.stops_beam(x, y)) break;
                int o = e.player_at(x, y);
                if (o >= 0) {
                    if (e.players[static_cast<size_t>(o)].team == me.team) mateLine = true;
                    break;
                }
                if (mateNear(x, y, 1) && k <= 2) mateLine = true;
            }
            if (mateLine) continue;
            if (fl && fire >= R.flame_cost) {
                add(player::flame(d), 0.9, 0);
                // spray while backing off / side-stepping
                if (std::max(me.move_cd, me.root) <= 2)
                    for (int md = 0; md < 4; ++md) {
                        if (md == d) continue;
                        int nx = me.x + DX[md], ny = me.y + DY[md];
                        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) continue;
                        if (md != (d + 2) % 4) continue;  // only straight back keeps the line
                        add(player::flame(d, md), 0.9, 0);
                    }
            }
            if (jt && water >= R.jet_cost) add(player::jet(d), 0.9, 0);
        }
        for (size_t i = 0; i < maxEn; ++i) {
            const Player& p = e.players[static_cast<size_t>(en[i])];
            int dist = cheb(me.x, me.y, p.x, p.y);
            if (fire >= R.cost[FIRE] && dist <= R.range[FIRE] && !mateNear(p.x, p.y, 1))
                addAt(player::fireball(p.x, p.y), hitp_for(p, std::max(1, dist), false), 0, p.x, p.y, 1);
            if (bolt >= R.cost[BOLT] && dist <= R.range[BOLT] && !me.charging && !mateNear(p.x, p.y, 1) && !waterHasMate(p.x, p.y)) {
                double q = hitp_for(p, R.bolt_delay, true);
                if (e.is_water(p.x, p.y)) q = std::max(q, 0.85);
                addAt(player::strike(p.x, p.y), q, 0, p.x, p.y, 3);
            }
            if (bolt >= R.chain_cost && dist <= R.chain_range && !me.charging && !anyMateInWater) add(player::chain(p.seat), 0.95, 0);
            if (me.charging && me.charge >= R.spear_min && dist <= R.spear_range(me.charge) && dist >= 1) {
                bool clear = !waterHasMate(p.x, p.y);
                Shot ln;
                ln.x0 = me.x;
                ln.y0 = me.y;
                ln.x = p.x;
                ln.y = p.y;
                for (int k = 1; k <= dist && clear; ++k) {
                    std::pair<int, int> cc = ln.at(k);
                    if (mateNear(cc.first, cc.second, 1)) clear = false;
                }
                if (clear) {
                    int sp = std::max(1, R.spear_speed(me.charge));
                    int fl = (dist + sp - 1) / sp;
                    double q = hitp_for(p, fl, false);
                    if (fl <= 2) q = std::max(q, 0.85);
                    int md = mdir[static_cast<size_t>(p.seat)];
                    const bool walking = md >= 0 && p.root <= 1 && p.stun <= 1;
                    addW(player::spear(p.x, p.y), q, 0, p.x, p.y, 3, walking ? 0.3 : 0.65);
                    if (walking) {
                        int lx = p.x + DX[md], ly = p.y + DY[md];
                        if (e.passable(lx, ly) && !mateNear(lx, ly, 1) && !waterHasMate(lx, ly) && (lx != me.x || ly != me.y) &&
                            cheb(me.x, me.y, lx, ly) <= R.spear_range(me.charge))
                            addW(player::spear(lx, ly), 0.8, 0, lx, ly, 3, 0.3);
                    }
                }
            }
            if (ice >= 1 && dist <= R.range[ICE] && p.root <= 1 && p.root_safe <= 4 && !mateNear(p.x, p.y, 1) && !waterHasMate(p.x, p.y) &&
                !freezeBallRisk(p.x, p.y)) {
                bool inW = e.is_water(p.x, p.y);
                bool wet = p.wet > R.freeze_delay + 1 || inW;
                double q = (wet || p.stun >= 4) ? 0.95 : ((still[static_cast<size_t>(p.seat)] >= 3 || p.chan_el >= 0 || p.charging) ? 0.75 : 0.4);
                double bonus = q >= 0.75 ? (c.followUp ? 8.0 : 2.0) : (c.followUp ? 2.0 : -1.0);
                // a water ball it throws right after my cast is still beside it when the freeze resolves: it would
                // turn into my ice ball and land on whoever it was aimed at (me or a teammate)
                if (p.energy(WATER) >= R.cost[WATER] && p.cd <= 3 && p.stun <= 2 &&
                    (dist <= R.range[WATER] + 1 || mateNear(p.x, p.y, R.range[WATER] + 1)))
                    bonus -= 5.0;
                addW(player::freeze(p.x, p.y, inW ? std::min(ice, 2) : 1), q, bonus, p.x, p.y, 4,
                     (!wet && mdir[static_cast<size_t>(p.seat)] >= 0) ? 0.3 : 0.65);
            }
            if (wind >= R.cost[WIND] && i < 2) {
                // on the enemy, or better on a burning cell next to them (it becomes a fire tornado)
                int nt = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int x = p.x + dx, y = p.y + dy;
                        if (!e.passable(x, y) || cheb(me.x, me.y, x, y) > R.range[WIND]) continue;
                        if (cheb(me.x, me.y, x, y) <= 2) continue;  // not on top of myself
                        if (mateNear(x, y, 3)) continue;
                        bool h = hot(e, x, y);
                        if (!h && (dx != 0 || dy != 0)) continue;
                        if (h && nt >= 2) continue;
                        if (h) ++nt;
                        addAt(player::tornado(x, y), 0.8, h ? 13.0 : 6.0, x, y, 1);
                    }
            }
        }
        // rain: under a friendly strike that lands once the cloud has gathered, or on enemies the team can strike next
        if (water >= R.rain_cost) {
            bool teamBolt = false;
            for (int o : others)
                if (e.players[static_cast<size_t>(o)].energy(BOLT) >= R.cost[BOLT]) teamBolt = true;
            auto rainOK = [&](int cx, int cy) {
                if (!e.inside(cx, cy)) return false;
                int d = cheb(me.x, me.y, cx, cy);
                return d <= R.rain_range && d >= R.rain_radius + 1 && !mateNear(cx, cy, R.rain_radius + 1);
            };
            auto cover = [&](int cx, int cy) {
                int cv = 0;
                for (int s : en) {
                    const Player& p = e.players[static_cast<size_t>(s)];
                    int d = cheb(p.x, p.y, cx, cy);
                    if (d <= 1) cv += 2;
                    else if (d <= R.rain_radius) cv += 1;
                }
                return cv;
            };
            int nr = 0;
            for (const Shot& sh : e.shots) {
                if (sh.skill != SK_STRIKE || e.players[static_cast<size_t>(sh.owner)].team != me.team) continue;
                if (sh.t1 - now < R.rain_delay || nr >= 6) continue;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int cx = sh.x + dx, cy = sh.y + dy;
                        if (!rainOK(cx, cy)) continue;
                        int cv = cover(cx, cy);
                        if (cv <= 0 || (cv <= 1 && (dx != 0 || dy != 0))) continue;
                        addAt(player::rain(cx, cy), 0.9, 1.0 * cv, cx, cy, 2);
                        ++nr;
                    }
            }
            bool haveCloud = false;
            for (const Rain& r : e.rains)
                if (r.owner == me.seat && r.end - now > 14) haveCloud = true;
            if (!haveCloud && (bolt >= R.cost[BOLT] || teamBolt))
                for (size_t i = 0; i < std::min<size_t>(maxEn, 2); ++i) {
                    const Player& p = e.players[static_cast<size_t>(en[i])];
                    if (!rainOK(p.x, p.y) || e.is_water(p.x, p.y)) continue;
                    int cv = cover(p.x, p.y);
                    addAt(player::rain(p.x, p.y), 0.6, (bolt >= R.cost[BOLT] ? 2.0 : 0.5) + 1.5 * cv, p.x, p.y, 2);
                }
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
                if (mateNear(x, y, 1)) continue;
                if (fire >= R.cost[FIRE] && dist <= R.range[FIRE] && dist >= 1) addAt(player::fireball(x, y), 0.6, 0, x, y, 1);
                if (k == 2 && bolt >= R.cost[BOLT] && dist <= R.range[BOLT] && !me.charging && !waterHasMate(x, y))
                    addAt(player::strike(x, y), 0.5, 0, x, y, 3);
                if (k == 1 && ice >= 1 && dist <= R.range[ICE] && p.root_safe <= 4 && c.followUp && !e.is_water(x, y) && !freezeBallRisk(x, y))
                    addW(player::freeze(x, y, 1), 0.7, 3.0, x, y, 4, 0.3);
            }
        }
        // an ice wall in the way of a tornado that comes for me
        if (ice >= R.cost[ICE])
            for (const Tornado& t : e.tornadoes) {
                if (t.owner == me.seat || e.players[static_cast<size_t>(t.owner)].team == me.team) continue;
                int dx = t.x - me.x, dy = t.y - me.y, dd = std::max(std::abs(dx), std::abs(dy));
                if (dd < 2 || dd > 4 || t.end - now < 8) continue;
                int d1 = std::abs(dx) >= std::abs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
                {
                    // never wall myself into a pocket: two free ways out must remain
                    std::vector<int> sc = e.shield_cells(me.x, me.y, d1);
                    int ways = 0;
                    for (int k = 0; k < 4; ++k) {
                        int nx = me.x + DX[k], ny = me.y + DY[k];
                        if (!e.passable(nx, ny) || hot(e, nx, ny) || e.player_at(nx, ny) >= 0) continue;
                        if (std::find(sc.begin(), sc.end(), e.idx(nx, ny)) != sc.end()) continue;
                        ++ways;
                    }
                    if (!sc.empty() && ways >= 2) add(player::shield(d1), 0.9, 2.0);
                }
                break;
            }
        // blow away a ball or spear that is about to hit me when stepping aside is not enough
        auto gustOK = [&](int P) { return !mateNear(me.x, me.y, R.gust_radius(P)); };
        if (wind >= R.gust_block_fireball) {
            bool inc = false;
            int need = R.gust_block_fireball;
            for (const Shot& sh : e.shots) {
                if (sh.owner == me.seat || sh.skill == SK_STRIKE) continue;
                if (e.players[static_cast<size_t>(sh.owner)].team == me.team) continue;
                if (sh.skill == SK_SPEAR ? cheb(sh.x, sh.y, me.x, me.y) <= 1 : (sh.x == me.x && sh.y == me.y)) {
                    inc = true;
                    if (sh.skill != SK_FIREBALL) need = std::max(need, R.gust_block_waterball);
                }
            }
            if (inc && wind >= need && gustOK(std::min(wind, R.gust_max))) add(player::gust(std::min(wind, R.gust_max)), 0.9, 0);
        }
        if (nearEn <= 3) {
            if (wind >= 1 && nearEn <= 1 && gustOK(std::min(wind, 2))) add(player::gust(std::min(wind, 2)), 0.9, 0);
            if (wind >= 3 && nearEn <= 2 && gustOK(std::min(wind, 5))) add(player::gust(std::min(wind, 5)), 0.9, 0);
            if (wind >= 6 && gustOK(6)) add(player::gust(6), 0.9, 0);
        }
        if (me.burning > 6 && water >= R.cost[WATER] && !boltAround && !mateNear(me.x, me.y, 2)) add(player::waterball(me.x, me.y), 0.5, 0);
        if (wind >= 2)
            for (const Tornado& t : e.tornadoes) {
                if (t.owner == me.seat || e.players[static_cast<size_t>(t.owner)].team == me.team) continue;
                int d = cheb(me.x, me.y, t.x, t.y);
                int P = std::min(wind, R.gust_max);
                if (d > R.gust_radius(P) || !gustOK(P)) continue;
                int left = t.end - now;
                add(player::gust(P), 0.9, left <= P * R.gust_cut ? 9.0 : 5.0);
                break;
            }
        if (water >= R.cost[WATER])
            for (size_t i = 0; i < std::min<size_t>(maxEn, 2); ++i) {
                const Player& p = e.players[static_cast<size_t>(en[i])];
                int dist = cheb(me.x, me.y, p.x, p.y);
                if (dist < 3 || dist > R.range[WATER]) continue;
                // soak for a strike / freeze that follows
                if (!e.is_water(p.x, p.y) && p.wet <= 8 && !mateNear(p.x, p.y, 3) && (bolt >= R.cost[BOLT] || ice >= 1))
                    addAt(player::waterball(p.x, p.y), 0.5, 2.5, p.x, p.y, 2);
                // knock into a pit: land it on the far side so the splash pushes towards the hole
                if (pitMap && p.pit_safe <= 6 && p.root <= 3)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (!dx && !dy) continue;
                            int hx = p.x + dx, hy = p.y + dy;
                            if (!e.inside(hx, hy) || e.cell(hx, hy).t != PIT) continue;
                            int cx = p.x - dx, cy = p.y - dy;
                            if (!e.inside(cx, cy) || cheb(me.x, me.y, cx, cy) > R.range[WATER] || cheb(me.x, me.y, cx, cy) <= 1) continue;
                            if (mateNear(cx, cy, 3)) continue;
                            addAt(player::waterball(cx, cy), 0.6, 0, cx, cy, 2);
                        }
            }
        if (!me.charging && bolt >= 4 && nearEn <= 8 && !heldNear) {
            int cg = std::min(6, bolt);
            add(player::charge(), 0.5, 0.42 * R.spear_damage(cg));
        }
    }
    if (!me.charging && bolt >= 3 && heldNear && me.cd <= 6) add(player::charge(), 0.5, 0.8 * R.spear_damage(4));
    // steer own tornado towards the nearest enemy of it
    if (wind >= R.steer_cost) {
        for (const Tornado& t : e.tornadoes) {
            if (t.owner != me.seat || t.end - now < 6) continue;
            if (cheb(me.x, me.y, t.x, t.y) > R.steer_range) continue;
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
        double sc = evaluate(c, cands[i].act, cands[i].hitp, -1, -1, cands[i].w0) + cands[i].bonus;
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
    if (tsz > 1) {
        // what I tell the team: focus, where my area spell lands (K=1) or where I am heading (K=2), intent
        const Cand& ch = cands[bi];
        int word = 0, f = c.focus;
        if (f >= 0 && f < 15) word |= (f + 1);
        int bx = -1, by = -1, k = 0, intent = 1;
        if (ch.bx >= 0) {
            bx = ch.bx;
            by = ch.by;
            k = 1;
            intent = ch.intent > 0 ? ch.intent : 1;
        } else if (goingOrb) {
            bx = ox;
            by = oy;
            k = 2;
            intent = 6;
        } else if (mode == 1 || mode == 6) {
            intent = 5;
        }
        if (bx < 0 && f >= 0) {
            bx = e.players[static_cast<size_t>(f)].x;
            by = e.players[static_cast<size_t>(f)].y;
        }
        if (bx >= 0 && bx < 32 && by >= 0 && by < 32) word |= (bx << 4) | (by << 9) | (k << 14);
        word |= intent << 16;
        g.board.set(word);
    }
    return cands[bi].act;
}
