// Simulation-based bot for the Element Arena.
// Each decision: enumerate candidate actions, copy the engine, roll forward a few decisions under a few opponent
// scenarios (idle / the targeted enemy walks away in each direction), score the outcome, pick the best.
#include <time.h>

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdio>
#include <cstdlib>

#include "player.hpp"

using namespace elem;

namespace {

double cpu_ms() {
    timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

struct Cand {
    Value act;
    int target = -1;  // enemy seat this action aims at (for dodge scenarios), -1: none
    double prior = 0; // small bias
};

struct Ctx {
    const Engine* e = nullptr;
    int me = 0, team = 0, n = 0;
    int H = 5;  // horizon in decisions
    std::vector<int> dcenter;
    std::vector<int> dcore;   // walking distance to the core of the map, soon-lava cells cost more
    std::vector<int> denemy;  // walking distance to the nearest enemy
    std::vector<int> dsafe;   // steps to a cell outside the next ring layer
    std::vector<int> dsafe2;  // steps to a cell outside the ring layer after that
    std::vector<int> dsrc[EL_COUNT];
    int cx = 0, cy = 0;
    bool duel = false;
    int alive_enemies = 0;
};

// Weighted shortest walking distance (lava and fire cost extra but can be crossed).
std::vector<int> bfs_from(const Engine& e, const std::vector<int>& seeds, int soon_layer = -1) {
    const int INF = 999;
    std::vector<int> d(e.cells.size(), INF);
    std::vector<std::vector<int>> buckets(1);
    for (int s : seeds)
        if (d[static_cast<size_t>(s)] != 0) {
            d[static_cast<size_t>(s)] = 0;
            buckets[0].push_back(s);
        }
    for (size_t b = 0; b < buckets.size(); ++b) {
        for (size_t qi = 0; qi < buckets[b].size(); ++qi) {
            int i = buckets[b][qi];
            if (d[static_cast<size_t>(i)] != static_cast<int>(b)) continue;
            int x = i % e.w, y = i / e.w;
            for (int k = 0; k < 4; ++k) {
                int nx = x + DX[k], ny = y + DY[k];
                if (!e.passable(nx, ny)) continue;
                const Cell& c = e.cell(nx, ny);
                int w = c.t == MAGMA ? 5 : (c.burn > 0 ? 2 : 1);
                if (c.t != MAGMA && e.layer_of(nx, ny) <= soon_layer) w += 1;
                int j = e.idx(nx, ny);
                int nd = static_cast<int>(b) + w;
                if (nd >= INF || nd >= d[static_cast<size_t>(j)]) continue;
                d[static_cast<size_t>(j)] = nd;
                if (buckets.size() <= static_cast<size_t>(nd)) buckets.resize(static_cast<size_t>(nd) + 1);
                buckets[static_cast<size_t>(nd)].push_back(j);
            }
        }
    }
    return d;
}

bool enemy_of(const Engine& e, int me, int s) { return e.players[static_cast<size_t>(s)].team != e.players[static_cast<size_t>(me)].team; }

// First player hit on a straight line from (x,y) in direction d within range, or -1.
int line_victim(const Engine& e, int x, int y, int d, int range) {
    for (int k = 1; k <= range; ++k) {
        int cx = x + DX[d] * k, cy = y + DY[d] * k;
        if (!e.inside(cx, cy)) return -1;
        if (e.stops_beam(cx, cy)) return -1;
        int p = e.player_at(cx, cy);
        if (p >= 0) return p;
    }
    return -1;
}

// An enemy lined up with us, with a wall, a player, a pit or magma right behind us, jets us into it
// (the jet also cancels our action, so it can keep us pinned there).
std::vector<int> g_prev_water, g_last_jet;  // per seat: water energy last turn, tick of the last jet we inferred
int g_prev_tick = -1;
bool pin_jet(const Engine& s, int i, int me, Value& out) {
    if (static_cast<size_t>(i) >= g_last_jet.size() || g_last_jet[static_cast<size_t>(i)] < 0 ||
        s.tick - g_last_jet[static_cast<size_t>(i)] > 150) return false;  // only opponents that actually jet
    const Player& p = s.players[static_cast<size_t>(i)];
    const Player& m = s.players[static_cast<size_t>(me)];
    if (!p.alive || !m.alive || p.team == m.team || p.energy(WATER) < s.R.jet_cost || p.cd > 1 || p.stun > 0) return false;
    if (p.x != m.x && p.y != m.y) return false;
    const int dir = p.x == m.x ? (m.y > p.y ? 2 : 0) : (m.x > p.x ? 1 : 3);
    if (line_victim(s, p.x, p.y, dir, s.R.jet_range) != me) return false;
    for (int k = 1; k <= s.R.jet_push; ++k) {
        const int nx = m.x + DX[dir] * k, ny = m.y + DY[dir] * k;
        if (!s.inside(nx, ny) || !s.passable(nx, ny) || s.player_at(nx, ny) >= 0 || s.cell(nx, ny).t == PIT ||
            s.cell(nx, ny).t == MAGMA) {
            out = player::jet(dir);
            return true;
        }
    }
    return false;
}

bool g_debug = false;  // set by the local replay harness only

const double EL_VAL[EL_COUNT] = {1.0, 0.7, 1.3, 0.6, 0.7};

double evaluate(const Engine& s, const Ctx& c) {
    const Engine& e0 = *c.e;
    const Player& m0 = e0.players[static_cast<size_t>(c.me)];
    const Player& m = s.players[static_cast<size_t>(c.me)];
    double sc = 0;
    if (!m.alive) sc -= 3000;
    // concave HP utility: losing HP hurts more when low; pending burn counts as already lost
    auto U = [&](int h) { h = std::max(0, h); return (c.duel ? 1.5 : 1.3) * h + 1.8 * std::min(h, 45); };
    int h_end = m.alive ? m.hp - m.burning * s.R.burning_dpt : 0;
    int h_start = m0.hp - m0.burning * s.R.burning_dpt;
    sc -= U(h_start) - U(h_end);
    sc += (m.kills - m0.kills) * 200.0;
    bool have_bolt = m.energy(BOLT) >= 4, have_ice = m.energy(ICE) >= 1;
    for (size_t i = 0; i < s.players.size(); ++i) {
        const Player& p = s.players[i];
        const Player& p0 = e0.players[i];
        if (p.team == m.team || !p0.alive) continue;
        int d = p0.hp - std::max(0, p.hp);
        double w = 1.0 + std::max(0, 100 - p0.hp) / 120.0;
        sc += w * d;
        if (!p.alive) {
            sc += 60;
            continue;
        }
        bool can_follow = m.energy(BOLT) >= 4 || m.energy(FIRE) >= 4;
        sc += (can_follow ? 1.2 : 0.6) * p.stun + (can_follow ? 1.0 : 0.4) * p.root;
        if (s.is_water(p.x, p.y) && m.energy(BOLT) >= 4) sc += 4;
        if (p.burning > 0 && p.burn_owner == c.me) sc += 0.6 * p.burning;
        if (p.wet > 0 && (have_bolt || have_ice)) sc += 0.15 * p.wet;
    }
    if (!m.alive) return sc;
    sc -= 1.0 * m.stun + 0.3 * m.root;
    for (int i = 0; i < m.nslots; ++i) sc += EL_VAL[m.slot_el[i]] * std::min(12, m.slot_en[i]);
    if (m.charging) sc += 1.0 * m.charge;
    const int pi = s.idx(m.x, m.y);
    const Cell& cell = s.cell(m.x, m.y);
    // ring danger: real walking distance to cells the next ring layers will not reach
    {
        int L = s.layer_of(m.x, m.y);
        int RL = e0.ring_layer;
        (void)L;
        if (RL <= s.last_ring_layer()) {
            int tl = s.ring_tick(RL) - s.tick;
            int steps = std::min(60, c.dsafe[static_cast<size_t>(pi)]);
            if (steps > 0 && tl < 3 * steps + 30) sc -= 30 + 12 * steps;
        }
        if (RL + 1 <= s.last_ring_layer()) {
            int tl = s.ring_tick(RL + 1) - s.tick;
            int steps = std::min(60, c.dsafe2[static_cast<size_t>(pi)]);
            if (steps > 0 && tl < 3 * steps + 30) sc -= 20 + 8 * steps;
        }
        if (cell.t == MAGMA) sc -= 40;
        int dk = c.dcore[static_cast<size_t>(pi)];
        if (dk < 999) sc -= 1.0 * dk;
        else sc -= 60;
    }
    if (cell.burn > 0) sc -= 8;
    for (const Tornado& t : s.tornadoes) {
        if (t.owner == c.me) {
            int dt = cheb(m.x, m.y, t.x, t.y);
            if (dt <= 1) sc -= 4;
            continue;
        }
        int dt = cheb(m.x, m.y, t.x, t.y);
        double k = (t.kind == TK_FIRE || t.kind == TK_STORM) ? 10.0 : 6.0;
        if (dt <= 3) sc -= k * (4 - dt) * 0.6;
    }
    // orb
    {
        int dc = c.dcenter[static_cast<size_t>(pi)];
        bool soon = s.orb_here || (s.orb_next - s.tick) < 3 * dc + 20;
        if (soon && dc < 999) sc += 35.0 * std::max(0.0, 1.0 - dc / 16.0);
    }
    // danger: standing in water while enemies have bolt
    int nearest = 999;
    for (const Player& p : s.players) {
        if (!p.alive || p.team == m.team) continue;
        int d = cheb(m.x, m.y, p.x, p.y);
        nearest = std::min(nearest, d);
        if (s.is_water(cell) && p.energy(BOLT) >= 4 && d <= 8) sc -= (p.cd <= 2 ? 24 : 18);
    }
    if (m.burning > 8) {
        int dw = c.dsrc[WATER][static_cast<size_t>(pi)];
        if (dw < 999) sc -= 1.5 * std::min(dw, 12);
    }
    // crowd: in free-for-alls, being close to several enemies at once is dangerous
    if (c.alive_enemies >= 2) {
        int close = 0;
        for (const Player& p : s.players)
            if (p.alive && p.team != m.team && cheb(m.x, m.y, p.x, p.y) <= 5) ++close;
        if (close >= 2) sc -= 4.0 * (close - 1);
    }
    // pit edge danger: pits one or two cells away in a straight line, when a pusher is around
    if (m.pit_safe <= 2) {
        bool pusher = false;
        for (const Player& p : s.players)
            if (p.alive && p.team != m.team && cheb(m.x, m.y, p.x, p.y) <= 6 &&
                (p.energy(WATER) >= 2 || p.energy(WIND) >= 1))
                pusher = true;
        for (const Tornado& t : s.tornadoes)
            if (t.owner != c.me && cheb(m.x, m.y, t.x, t.y) <= 3) pusher = true;
        if (pusher || nearest <= 3) {
            double worst = 0;
            for (int k = 0; k < 4; ++k) {
                int x1 = m.x + DX[k], y1 = m.y + DY[k];
                if (!s.inside(x1, y1)) continue;
                if (s.cell(x1, y1).t == PIT || s.cell(x1, y1).t == MAGMA) { worst = std::max(worst, 9.0); continue; }
                if (!s.passable(x1, y1)) continue;
                int x2 = x1 + DX[k], y2 = y1 + DY[k];
                if (s.inside(x2, y2) && (s.cell(x2, y2).t == PIT || s.cell(x2, y2).t == MAGMA)) worst = std::max(worst, 4.0);
            }
            sc -= worst;
        }
    }
    // attack energy & positioning
    int atk = 0;
    atk += m.energy(FIRE) >= 4 ? 1 : 0;
    atk += m.energy(BOLT) >= 4 ? 1 : 0;
    atk += m.energy(WATER) >= 2 ? 1 : 0;
    atk += m.energy(WIND) >= 3 ? 1 : 0;
    int strongest_enemy_hp = 0;
    for (const Player& p : s.players)
        if (p.alive && p.team != m.team) strongest_enemy_hp = std::max(strongest_enemy_hp, p.hp);
    const bool retreat = m.hp < 50 && (c.alive_enemies >= 2 || strongest_enemy_hp > m.hp + 20);
    if (retreat) {
        if (nearest < 6) sc -= 3.0 * (6 - nearest);
    } else if (atk > 0) {
        if (nearest < 999) {
            int pd = c.denemy[static_cast<size_t>(pi)];
            if (pd < 999) sc -= 0.5 * std::max(0, pd - 4);
            if (nearest < 3) sc -= 1.0 * (3 - nearest);
        }
    } else {
        // go towards a source of an element we hold or a free slot
        int best = 999;
        for (int el = 0; el < EL_COUNT; ++el) {
            bool ok = m.find_slot(el) >= 0 || m.nslots < 3;
            if (!ok) {
                // replacing the last slot is fine when it is nearly empty
                if (m.nslots > 0 && m.slot_en[m.nslots - 1] <= 1) ok = true;
            }
            if (!ok || el == ICE) continue;
            best = std::min(best, c.dsrc[el][static_cast<size_t>(pi)]);
        }
        if (best < 999) sc -= 1.2 * best;
    }
    return sc;
}

Value idle_v() { return Value::make_object(); }

// Is (x, y) about to be hit by a pending enemy strike / fireball / iceball?
bool threatened(const Engine& s, int me, int x, int y) {
    const int team = s.players[static_cast<size_t>(me)].team;
    for (const Shot& sh : s.shots) {
        if (sh.owner >= 0 && sh.owner < static_cast<int>(s.players.size()) && s.players[static_cast<size_t>(sh.owner)].team == team && sh.owner != me)
            continue;
        if (sh.skill == SK_STRIKE) {
            if (sh.x == x && sh.y == y) return true;
            if (s.is_water(sh.x, sh.y) && s.is_water(x, y)) return true;  // rough: same water body likely
            // rain / waterball poured over the strike cell and us just before it lands connects both
            if (sh.owner != me && sh.owner >= 0 && cheb(sh.x, sh.y, x, y) <= 2 &&
                s.players[static_cast<size_t>(sh.owner)].alive &&
                s.players[static_cast<size_t>(sh.owner)].energy(WATER) >= s.R.cost[WATER])
                return true;
        } else if (sh.skill == SK_FIREBALL || sh.skill == SK_ICEBALL) {
            if (std::abs(sh.x - x) + std::abs(sh.y - y) <= (sh.skill == SK_ICEBALL ? 2 : 0)) return true;
        }
    }
    return false;
}

// My follow-up action inside a rollout: step out of a pending hit, else stay.
Value follow_up(const Engine& s, int me) {
    const Player& p = s.players[static_cast<size_t>(me)];
    if (!p.alive || p.stun > 1 || p.root > 1) return idle_v();
    if (!threatened(s, me, p.x, p.y)) {
        // step away from enemy tornadoes, then off burning ground
        const Tornado* near_t = nullptr;
        for (const Tornado& t : s.tornadoes)
            if (t.owner != me && cheb(p.x, p.y, t.x, t.y) <= 2 && (!near_t || cheb(p.x, p.y, t.x, t.y) < cheb(p.x, p.y, near_t->x, near_t->y)))
                near_t = &t;
        const bool on_fire = s.cell(p.x, p.y).burn > 0 || s.cell(p.x, p.y).t == MAGMA;
        if (!near_t && !on_fire) return idle_v();
        int best_d = -1, best_v = -1000;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0) continue;
            const Cell& c = s.cell(nx, ny);
            int v = 0;
            if (c.t == MAGMA) v -= 20;
            if (c.burn > 0) v -= 6;
            for (int k2 = 0; k2 < 4; ++k2) {
                int ax = nx + DX[k2], ay = ny + DY[k2];
                if (s.inside(ax, ay) && (s.cell(ax, ay).t == MAGMA || s.cell(ax, ay).t == PIT)) { v -= 5; break; }
            }
            if (near_t) v += 4 * (cheb(nx, ny, near_t->x, near_t->y) - cheb(p.x, p.y, near_t->x, near_t->y));
            if (v > best_v) best_v = v, best_d = d;
        }
        if (best_d >= 0 && best_v > 0) return player::move(best_d);
        return idle_v();
    }
    for (int d = 0; d < 4; ++d) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0) continue;
        const Cell& c = s.cell(nx, ny);
        if (c.t == MAGMA || c.burn > 0) continue;
        if (threatened(s, me, nx, ny)) continue;
        return player::move(d);
    }
    // no safe neighbour: walk towards the nearest safe cell (out of a soaked area / away from a strike)
    std::vector<int> first(s.cells.size(), -2);
    std::vector<int> q{s.idx(p.x, p.y)};
    first[static_cast<size_t>(q[0])] = -1;
    for (size_t h = 0; h < q.size() && h < 200; ++h) {
        int i = q[h], x = i % s.w, y = i / s.w;
        if (h > 0 && !threatened(s, me, x, y) && s.cell(x, y).t != MAGMA) return player::move(first[static_cast<size_t>(i)]);
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0 || s.cell(nx, ny).t == MAGMA) continue;
            int j = s.idx(nx, ny);
            if (first[static_cast<size_t>(j)] != -2) continue;
            first[static_cast<size_t>(j)] = h == 0 ? d : first[static_cast<size_t>(i)];
            q.push_back(j);
        }
    }
    return idle_v();
}

// The zap combo of strong opponents: an enemy whose own strike lands during this decision (or whose waterball
// would arrive in time) pours water over the strike cell and us, so the strike electrifies us.
bool combo_action(const Engine& s, int i, int me, Value& out) {
    const Player& p = s.players[static_cast<size_t>(i)];
    const Player& m = s.players[static_cast<size_t>(me)];
    if (!p.alive || !m.alive || p.stun > 1 || p.team == m.team) return false;
    for (const Shot& sh : s.shots) {
        if (sh.owner != i || sh.skill != SK_STRIKE) continue;
        if (cheb(sh.x, sh.y, m.x, m.y) > 2) continue;
        // the water patch must cover the strike cell and us: pick such a centre closest to the caster
        int cx = -1, cy = -1, dist = 1 << 20;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                int x = sh.x + dx, y = sh.y + dy;
                if (!s.inside(x, y) || cheb(x, y, m.x, m.y) > 1) continue;
                int d = cheb(p.x, p.y, x, y);
                if (d < dist) dist = d, cx = x, cy = y;
            }
        if (cx < 0) continue;
        int left = sh.t1 - s.tick;
        if (left >= 0 && left <= 1 && p.cd <= 1 && p.energy(WATER) >= s.R.rain_cost && dist <= s.R.rain_range) {
            out = player::rain(cx, cy);
            return true;
        }
        int fly = std::max(1, dist);
        if (p.cd <= 1 && p.energy(WATER) >= s.R.cost[WATER] && dist <= s.R.range[WATER] && left >= fly && left <= fly + 1) {
            out = player::waterball(cx, cy);
            return true;
        }
        // out of reach for the rain yet: walk towards the spot while the strike is on its way
        if (left >= 2 && p.energy(WATER) >= s.R.rain_cost && dist > s.R.rain_range && p.move_cd <= 2 && p.root <= 1) {
            auto score = [&](int x, int y) { return cheb(x, y, cx, cy) * 100 + std::abs(x - cx) + std::abs(y - cy); };
            int best_d = -1, best_v = score(p.x, p.y);
            for (int d = 0; d < 4; ++d) {
                int nx = p.x + DX[d], ny = p.y + DY[d];
                if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0) continue;
                int v = score(nx, ny);
                if (v < best_v) best_v = v, best_d = d;
            }
            if (best_d >= 0) {
                out = player::move(best_d);
                return true;
            }
        }
    }
    return false;
}

}  // namespace

Value decide(const player::Game& g) {
    const double t0 = cpu_ms();
    const Engine& e = g.e;
    {
        const size_t np = e.players.size();
        if (g_last_jet.size() != np || e.tick < g_prev_tick) {  // first call, or a new match in the same process
            g_last_jet.assign(np, -1);
            g_prev_water.clear();
        }
        if (g_prev_water.size() == np && e.tick > g_prev_tick) {
            for (size_t i = 0; i < np; ++i) {
                const int drop = g_prev_water[i] - e.players[i].energy(WATER);
                if (drop >= e.R.jet_cost && drop < e.R.cost[WATER]) g_last_jet[i] = e.tick;
            }
        }
        g_prev_water.assign(np, 0);
        for (size_t i = 0; i < np; ++i) g_prev_water[i] = e.players[i].energy(WATER);
        g_prev_tick = e.tick;
    }
    const Player& me = g.self();
    const double budget = g.turn == 0 ? 300.0 : 11.0;

    Ctx c;
    c.e = &e;
    c.me = g.me;
    c.team = me.team;
    c.n = static_cast<int>(e.players.size());
    c.cx = e.w / 2;
    c.cy = e.h / 2;
    c.duel = e.R.team_count == 2;
    c.dcenter = bfs_from(e, {e.idx(c.cx, c.cy)});
    {
        // safe set k: cells outside ring layers <= RL+k-1 that stay connected to the centre through such cells
        auto safe_set = [&](int maxlayer) {
            std::vector<char> seen(e.cells.size(), 0);
            std::vector<int> q{e.idx(c.cx, c.cy)};
            seen[static_cast<size_t>(q[0])] = 1;
            for (size_t h = 0; h < q.size(); ++h) {
                int i = q[h], x = i % e.w, y = i / e.w;
                for (int k = 0; k < 4; ++k) {
                    int nx = x + DX[k], ny = y + DY[k];
                    if (!e.passable(nx, ny) || e.cell(nx, ny).t == MAGMA || e.layer_of(nx, ny) <= maxlayer) continue;
                    int j = e.idx(nx, ny);
                    if (seen[static_cast<size_t>(j)]) continue;
                    seen[static_cast<size_t>(j)] = 1;
                    q.push_back(j);
                }
            }
            return q;
        };
        std::vector<int> s1 = safe_set(e.ring_layer), s2 = safe_set(e.ring_layer + 1);
        c.dsafe = bfs_from(e, s1);
        c.dsafe2 = bfs_from(e, s2);
        std::vector<int> s3;
        int core = std::min(e.ring_layer + 3, (std::min(e.w, e.h) - 1) / 2);
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.passable(x, y) && e.cell(x, y).t != MAGMA && e.layer_of(x, y) >= core) s3.push_back(e.idx(x, y));
        if (s3.empty()) s3.push_back(e.idx(c.cx, c.cy));
        c.dcore = bfs_from(e, s3, e.ring_layer);
        c.dsafe2 = bfs_from(e, s2);
    }
    for (int el = 0; el < EL_COUNT; ++el) {
        std::vector<int> seeds;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.passable(x, y) && e.cell(x, y).t != MAGMA && e.source_near(el, x, y)) seeds.push_back(e.idx(x, y));
        c.dsrc[el] = bfs_from(e, seeds);
    }

    // ---- movement memory: last step direction of every player (-1: none / unknown)
    static std::vector<int> last_x, last_y, last_dir;
    static int last_tick = -100;
    if (last_x.size() != e.players.size() || e.tick - last_tick > 2) {
        last_x.assign(e.players.size(), -1);
        last_y.assign(e.players.size(), -1);
        last_dir.assign(e.players.size(), -1);
    }
    for (size_t i = 0; i < e.players.size(); ++i) {
        const Player& p = e.players[i];
        if (last_x[i] >= 0) {
            int dx = p.x - last_x[i], dy = p.y - last_y[i];
            if (std::abs(dx) + std::abs(dy) == 1) {
                for (int d = 0; d < 4; ++d)
                    if (DX[d] == dx && DY[d] == dy) last_dir[i] = d;
            } else if (dx != 0 || dy != 0) {
                last_dir[i] = -1;
            } else if (p.move_cd == 0) {
                last_dir[i] = -1;  // standing still
            }
        }
        last_x[i] = p.x;
        last_y[i] = p.y;
    }
    last_tick = e.tick;

    // ---- candidates
    std::vector<Cand> cands;
    auto add = [&](Value v, int target, double prior) {
        Cand cd;
        cd.act = std::move(v);
        cd.target = target;
        cd.prior = prior;
        cands.push_back(std::move(cd));
    };
    add(idle_v(), -1, 0);
    for (int d = 0; d < 4; ++d) {
        int nx = me.x + DX[d], ny = me.y + DY[d];
        if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) add(player::move(d), -1, 0);
    }
    for (int el = 0; el < EL_COUNT; ++el) {
        if (!e.source_near(el, me.x, me.y)) continue;
        if (me.energy(el) >= 12) continue;
        if (me.chan_el == el) continue;  // idle continues
        bool ok = me.find_slot(el) >= 0 || me.nslots < 3 || (me.nslots > 0 && me.slot_en[me.nslots - 1] <= 1);
        if (!ok) continue;
        add(player::draw(el), -1, 0);
    }
    std::vector<int> enemies;
    for (const Player& p : e.players)
        if (p.alive && p.team != me.team) enemies.push_back(p.seat);
    c.alive_enemies = static_cast<int>(enemies.size());
    {
        std::vector<int> seeds;
        for (int sx : enemies) seeds.push_back(e.idx(e.players[static_cast<size_t>(sx)].x, e.players[static_cast<size_t>(sx)].y));
        c.denemy = bfs_from(e, seeds);
    }
    std::sort(enemies.begin(), enemies.end(), [&](int a, int b) {
        const Player& pa = e.players[static_cast<size_t>(a)];
        const Player& pb = e.players[static_cast<size_t>(b)];
        return cheb(me.x, me.y, pa.x, pa.y) < cheb(me.x, me.y, pb.x, pb.y);
    });
    if (enemies.size() > 4) enemies.resize(4);

    // steering an own tornado (no cooldown)
    for (const Tornado& t : e.tornadoes)
        if (t.owner == g.me && me.energy(WIND) >= 1 && !enemies.empty()) {
            const Player& tp = e.players[static_cast<size_t>(enemies[0])];
            int dx = tp.x - t.x, dy = tp.y - t.y;
            int d = std::abs(dx) >= std::abs(dy) ? (dx >= 0 ? 1 : 3) : (dy >= 0 ? 2 : 0);
            if (t.heading != d && (dx != 0 || dy != 0)) add(player::steer(d), enemies[0], 0);
        }

    if (me.cd <= 1) {
        for (int s : enemies) {
            const Player& p = e.players[static_cast<size_t>(s)];
            int dist = cheb(me.x, me.y, p.x, p.y);
            if (me.energy(FIRE) >= e.R.cost[FIRE] && dist <= e.R.range[FIRE] && p.burning == 0) add(player::fireball(p.x, p.y), s, 0);
            if (me.energy(BOLT) >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) add(player::strike(p.x, p.y), s, 0);
            if (me.energy(BOLT) >= e.R.chain_cost && dist <= e.R.chain_range) add(player::chain(s), s, 0);
            if (last_dir[static_cast<size_t>(s)] >= 0 && p.stun <= 2 && p.root <= 2) {
                int ld = last_dir[static_cast<size_t>(s)];
                for (int k = 1; k <= 2; ++k) {
                    int px = p.x + DX[ld] * k, py = p.y + DY[ld] * k;
                    if (!e.inside(px, py) || !e.passable(px, py)) break;
                    int dd = cheb(me.x, me.y, px, py);
                    if (k == 2 && me.energy(BOLT) >= e.R.cost[BOLT] && dd <= e.R.range[BOLT]) add(player::strike(px, py), s, 0);
                    if (me.energy(FIRE) >= e.R.cost[FIRE] && dd <= e.R.range[FIRE] && dd >= 3 * k) add(player::fireball(px, py), s, 0);
                }
            }
            if (me.energy(ICE) >= 1 && dist <= e.R.range[ICE] && p.root <= 2) {
                int pw = e.is_water(p.x, p.y) ? std::min(me.energy(ICE), 4) : 1;
                add(player::freeze(p.x, p.y, pw), s, 0);
            }
            if (me.energy(WIND) >= e.R.cost[WIND] && dist <= e.R.range[WIND] && e.passable(p.x, p.y)) {
                bool mine = false;
                for (const Tornado& t : e.tornadoes) mine |= t.owner == g.me;
                if (!mine) add(player::tornado(p.x, p.y), s, 0);
            }
            if (me.energy(WATER) >= e.R.cost[WATER] && dist <= e.R.range[WATER] && p.wet == 0 &&
                (me.energy(BOLT) >= 4 || me.energy(ICE) >= 1))
                add(player::waterball(p.x, p.y), s, 0);
        }
        if (me.burning >= 10 && !e.is_water(me.x, me.y)) {
            if (me.energy(WATER) >= e.R.cost[WATER]) add(player::waterball(me.x, me.y), -1, 0);
            else if (me.energy(WATER) >= e.R.rain_cost) add(player::rain(me.x, me.y), -1, 0);
        }
        for (int d = 0; d < 4; ++d) {
            if (me.energy(FIRE) >= 1) {
                int v = line_victim(e, me.x, me.y, d, e.R.flame_range);
                if (v >= 0 && enemy_of(e, g.me, v)) add(player::flame(d), v, 0);
            }
            if (me.energy(WATER) >= e.R.jet_cost) {
                int v = line_victim(e, me.x, me.y, d, e.R.jet_range);
                if (v >= 0 && enemy_of(e, g.me, v)) add(player::jet(d), v, 0);
            }
        }
        if (me.energy(WIND) >= 1) {
            int nearest = 999, ns = -1;
            for (int s : enemies) {
                const Player& p = e.players[static_cast<size_t>(s)];
                int d = cheb(me.x, me.y, p.x, p.y);
                if (d < nearest) nearest = d, ns = s;
            }
            for (int pw : {1, 3, 6}) {
                int P = std::min(pw, me.energy(WIND));
                if (pw > 1 && P < pw && P < 3) continue;
                bool torn = false;
                for (const Tornado& t : e.tornadoes)
                    if (t.owner != g.me && cheb(me.x, me.y, t.x, t.y) <= e.R.gust_radius(P)) torn = true;
                if (nearest <= e.R.gust_radius(P) || torn) add(player::gust(P), torn ? -1 : ns, 0);
                if (P < pw) break;
            }
        }
    }

    // ---- simulate
    const int n = c.n;
    std::vector<Value> idle_acts(static_cast<size_t>(n), Value::make_object());
    double best = -1e18;
    size_t best_i = 0;
    int sims = 0;

    for (size_t ci = 0; ci < cands.size(); ++ci) {
        if (ci > 0 && cpu_ms() - t0 > budget) break;
        const Cand& cd = cands[ci];
        // scenarios: everyone idle; plus the target walks in each open direction
        std::vector<int> scen{-1};
        if (cd.target >= 0) {
            const Player& tp = e.players[static_cast<size_t>(cd.target)];
            for (int d = 0; d < 4; ++d) {
                int nx = tp.x + DX[d], ny = tp.y + DY[d];
                if (e.passable(nx, ny) && e.player_at(nx, ny) < 0 && tp.stun <= 2 && tp.root <= 2) scen.push_back(d);
            }
        }
        double total = 0, wsum = 0;
        const int pref = cd.target >= 0 ? last_dir[static_cast<size_t>(cd.target)] : -1;
        for (int sd : scen) {
            const double wgt = (pref >= 0 && sd == pref) ? 1.5 : 1.0;
            Engine sim = e;
            double risk = 0;
            for (int k = 0; k < c.H && !sim.finished; ++k) {
                // risk: standing next to an enemy strike as it lands (a rain or waterball can still connect us)
                {
                    const Player& mp = sim.players[static_cast<size_t>(g.me)];
                    for (const Shot& sh : sim.shots) {
                        if (sh.skill != SK_STRIKE || sh.owner < 0 || sh.owner == g.me) continue;
                        const Player& op = sim.players[static_cast<size_t>(sh.owner)];
                        if (op.team == mp.team || op.energy(WATER) < e.R.jet_cost) continue;
                        const int left = sh.t1 - sim.tick;
                        if (left < 0 || left > 5) continue;
                        const double soon = left <= 1 ? 1.0 : left <= 3 ? 0.5 : 0.25;  // leave early, not at the last moment
                        int dd = cheb(sh.x, sh.y, mp.x, mp.y);
                        if (dd <= 2 && mp.alive) risk += soon * (dd <= 1 ? 28.0 : 16.0);
                    }
                }
                std::vector<Value> acts = idle_acts;
                if (k == 0) acts[static_cast<size_t>(g.me)] = cd.act;
                else acts[static_cast<size_t>(g.me)] = follow_up(sim, g.me);
                if (sd >= 0) acts[static_cast<size_t>(cd.target)] = player::move(sd);
                for (int i = 0; i < n; ++i) {
                    if (i == g.me || (sd >= 0 && i == cd.target)) continue;
                    Value cv;
                    if (combo_action(sim, i, g.me, cv)) acts[static_cast<size_t>(i)] = cv;
                    else if (pin_jet(sim, i, g.me, cv)) acts[static_cast<size_t>(i)] = cv;
                }
                sim.turn(acts);
                ++sims;
            }
            if (g_debug && sd == -1) {
                const Player& mp = sim.players[static_cast<size_t>(g.me)];
                std::cerr << "    end tick " << sim.tick << " me (" << mp.x << "," << mp.y << ") hp " << mp.hp << " stun " << mp.stun;
                for (const Player& op : sim.players) if (op.seat != g.me) std::cerr << " | p" << op.seat << " (" << op.x << "," << op.y << ") hp " << op.hp;
                std::cerr << " rains " << sim.rains.size() << "\n";
            }
            total += wgt * (evaluate(sim, c) - risk);
            wsum += wgt;
        }
        double v = total / wsum + cd.prior;
        if (g_debug) std::cerr << "  cand " << ej::dump(cd.act) << " -> " << v << "\n";
        if (v > best) {
            best = v;
            best_i = ci;
        }
    }
    (void)sims;
    return cands[best_i].act;
}
