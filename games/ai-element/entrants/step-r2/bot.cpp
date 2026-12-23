// Element Arena bot: tactical search with exact Engine rollouts.
#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>
#include <iostream>
#include <limits>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

struct Candidate {
    Value act;
    double hint = 0;
    bool reserved = false;
    bool simulated = false;
    double primary = -1e100;
    double final = -1e100;
    int horizon = 5;
};

int signi(int x) { return x > 0 ? 1 : x < 0 ? -1 : 0; }

int nearest_enemy(const Engine& e, int me, int* out_dist = nullptr) {
    const Player& p = e.players[me];
    int best = -1, bd = 1000000;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        int d = cheb(p.x, p.y, q.x, q.y);
        if (d < bd) { bd = d; best = q.seat; }
    }
    if (out_dist) *out_dist = bd;
    return best;
}

bool enemy_bolt_threat(const Engine& e, int me) {
    const Player& p = e.players[me];
    for (const Player& q : e.players)
        if (q.alive && q.team != p.team && q.energy(BOLT) >= 1 && q.cd <= 3 &&
            cheb(p.x, p.y, q.x, q.y) <= e.R.range[BOLT] + 1) return true;
    return false;
}

bool enemy_ice_threat(const Engine& e, int me) {
    const Player& p = e.players[me];
    for (const Player& q : e.players)
        if (q.alive && q.team != p.team && q.energy(ICE) >= 1 && q.cd <= 3 &&
            cheb(p.x, p.y, q.x, q.y) <= e.R.range[ICE] + 1) return true;
    return false;
}

bool hot(const Engine& e, int x, int y) {
    if (!e.inside(x, y)) return true;
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

// A cheap danger field used by navigation and by the strategic bonus.
int cell_risk(const Engine& e, int me, int x, int y) {
    if (!e.inside(x, y)) return 100000;
    const Cell& c = e.cell(x, y);
    int r = 0;
    if (c.t == MAGMA) r += 180;
    else if (c.burn > 0) r += 45;
    if (e.is_water(c) && enemy_bolt_threat(e, me)) r += 60;
    if (e.is_water(c) && enemy_ice_threat(e, me)) r += 45;
    // Do not loiter on a pit lip near an enemy who can shove us into it.
    bool push_threat = false;
    const Player& mp0 = e.players[me];
    for (const Player& q : e.players) {
        if (!q.alive || q.team == mp0.team) continue;
        if ((q.energy(WATER) >= e.R.jet_cost || q.energy(WIND) >= 3) && cheb(mp0.x, mp0.y, q.x, q.y) <= 7) {
            push_threat = true; break;
        }
    }
    for (const Tornado& t : e.tornadoes)
        if (e.players[t.owner].team != mp0.team && cheb(mp0.x, mp0.y, t.x, t.y) <= 5) push_threat = true;
    if (push_threat) {
        bool pit_near = false;
        for (int dy = -1; dy <= 1 && !pit_near; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx || dy) && e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) {
                    r += 26; pit_near = true; break;
                }
    }
    if (e.players[me].wet > 0 && enemy_ice_threat(e, me)) r += 8;
    bool grass_risk = c.t == GRASS && c.burn == 0;
    if (grass_risk) {
        const Player& mp = e.players[me];
        for (const Player& q : e.players)
            if (q.alive && q.team != mp.team && q.energy(FIRE) >= e.R.cost[FIRE] && q.cd <= 1 &&
                cheb(mp.x, mp.y, q.x, q.y) <= e.R.range[FIRE]) { r += 3; break; }
    }
    if (e.ring_layer <= e.last_ring_layer()) {
        int nt = e.ring_tick(e.ring_layer);
        if (e.tick >= nt - 18 && e.layer_of(x, y) == e.ring_layer) r += 28;
    }
    const Player& mep = e.players[me];
    for (const Player& q : e.players) {
        if (!q.alive || q.team == mep.team) continue;
        int d = cheb(x, y, q.x, q.y);
        if (d == 1) r += mep.hp < 45 ? 15 : 5;
        else if (d == 2) r += 2;
        if (q.charging && d <= e.R.spear_range(std::min(q.charge + 2, e.R.spear_max))) r += 2;
    }
    for (const Tornado& t : e.tornadoes) {
        if (e.players[t.owner].team != mep.team && cheb(x, y, t.x, t.y) <= 3) r += 12;
    }
    for (const Shot& s : e.shots) {
        if (e.players[s.owner].team == mep.team) continue;
        if (s.skill == SK_FIREBALL && s.t1 - e.tick <= 5 && cheb(x, y, s.x, s.y) <= 1) r += 35;
        if (s.skill == SK_STRIKE && s.t1 - e.tick <= 3 && cheb(x, y, s.x, s.y) <= 1) r += 55;
    }
    return r;
}

int greedy_step(const Engine& e, int seat, int tx, int ty, bool avoid_hot = true) {
    const Player& p = e.players[seat];
    int bx = p.x, by = p.y, br = 1000000, bd = -1;
    for (int d = 0; d < 4; ++d) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
        if (avoid_hot && hot(e, nx, ny)) continue;
        int nd = cheb(nx, ny, tx, ty);
        int rr = cell_risk(e, seat, nx, ny);
        if (nd * 20 + rr < br) { br = nd * 20 + rr; bx = nx; by = ny; bd = d; }
    }
    (void)bx; (void)by;
    return bd;
}

// Dijkstra over the small grid.  Returns the first move toward any goal cell.
template <class Goal, class Risk>
int navigate(const Engine& e, int me, Goal goal, Risk risk) {
    const int n = static_cast<int>(e.cells.size());
    const int inf = 100000000;
    std::vector<int> dist(n, inf), first(n, -1);
    using Item = std::pair<int, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
    int start = e.idx(e.players[me].x, e.players[me].y);
    if (goal(e.players[me].x, e.players[me].y)) return -1;
    dist[start] = 0;
    pq.push({0, start});
    while (!pq.empty()) {
        auto [du, u] = pq.top(); pq.pop();
        if (du != dist[u]) continue;
        int x = u % e.w, y = u / e.w;
        if (u != start && goal(x, y)) return first[u];
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || e.cell(nx, ny).t == MAGMA) continue;
            if (e.R.team_count == 2 && e.ring_layer <= e.last_ring_layer() &&
                e.ring_tick(e.ring_layer) - e.tick <= 60 && e.layer_of(nx, ny) <= e.ring_layer) continue;
            int v = e.idx(nx, ny);
            int nd = du + 10 + risk(nx, ny);
            if (nd < dist[v]) {
                dist[v] = nd;
                first[v] = u == start ? d : first[u];
                pq.push({nd, v});
            }
        }
    }
    return -1;
}

int safe_move(const Engine& e, int me) {
    const Player& p = e.players[me];
    auto risk = [&](int x, int y) { return cell_risk(e, me, x, y); };
    int d = navigate(e, me, [&](int x, int y) { return !hot(e, x, y) && cell_risk(e, me, x, y) < 25; }, risk);
    if (d >= 0) return d;
    int best = -1, br = 1000000;
    for (int k = 0; k < 4; ++k) {
        int nx = p.x + DX[k], ny = p.y + DY[k];
        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
        int r = cell_risk(e, me, nx, ny);
        if (r < br) { br = r; best = k; }
    }
    return best;
}

int water_move(const Engine& e, int me) {
    auto risk = [&](int x, int y) { return cell_risk(e, me, x, y); };
    return navigate(e, me, [&](int x, int y) { return e.is_water(x, y); }, risk);
}

int source_move(const Engine& e, int me, int el) {
    auto risk = [&](int x, int y) { return cell_risk(e, me, x, y); };
    return navigate(e, me, [&](int x, int y) { return e.source_near(el, x, y); }, risk);
}

struct SeatMemory {
    int tick = -100;
    int x = 0, y = 0;
    int vx = 0, vy = 0;
};

std::vector<SeatMemory> seat_memory;

void update_seat_memory(const Engine& e) {
    if (seat_memory.size() != e.players.size() || e.tick == 0 || e.tick < (seat_memory.empty() ? 0 : seat_memory[0].tick))
        seat_memory.assign(e.players.size(), SeatMemory{});
    for (const Player& p : e.players) {
        SeatMemory& m = seat_memory[p.seat];
        if (m.tick == e.tick - e.R.decision_ticks) {
            m.vx = signi(p.x - m.x);
            m.vy = signi(p.y - m.y);
        } else {
            m.vx = m.vy = 0;
        }
        m.x = p.x; m.y = p.y; m.tick = e.tick;
    }
}

std::pair<int, int> forecast_pos(const Engine& e, const Player& p, int steps) {
    if (e.R.team_count == 2 && p.seat >= 0 && p.seat < static_cast<int>(seat_memory.size())) {
        const SeatMemory& m = seat_memory[p.seat];
        if (m.vx != 0 || m.vy != 0) {
            int x = p.x, y = p.y;
            for (int k = 0; k < steps; ++k) {
                int nx = x + m.vx, ny = y + m.vy;
                if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) break;
                x = nx; y = ny;
            }
            return {x, y};
        }
    }
    int x = p.x, y = p.y;
    for (int k = 0; k < steps; ++k) {
        int d = -1;
        int nr = 1000000;
        for (int j = 0; j < 4; ++j) {
            int nx = x + DX[j], ny = y + DY[j];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) continue;
            // Head for the observer when far, retreat when close, otherwise circle.
            int observer = nearest_enemy(e, p.seat);
            if (observer < 0) observer = 0;
            const Player& o = e.players[observer];
            int curd = cheb(x, y, o.x, o.y);
            int val = cheb(nx, ny, o.x, o.y) * 10 + cell_risk(e, p.seat, nx, ny);
            if (curd <= 3) val = -cheb(nx, ny, o.x, o.y) * 10 + cell_risk(e, p.seat, nx, ny);
            if (val < nr) { nr = val; d = j; }
        }
        if (d < 0) break;
        x += DX[d]; y += DY[d];
    }
    return {x, y};
}

int element_priority(const Engine& e, int me, int el) {
    const Player& p = e.players[me];
    bool b = p.energy(BOLT) > 0, w = p.energy(WATER) > 0, f = p.energy(FIRE) > 0;
    if (el == BOLT) return b ? 45 : 110;
    if (el == WATER) return w ? 50 : (b ? 95 : 80);
    if (el == FIRE) return f ? 35 : (b || w ? 48 : 85);
    if (el == ICE) return (b && w) ? 55 : 28;
    return 20;
}

int desired_element(const Engine& e, int me) {
    const Player& p = e.players[me];
    if (p.find_slot(BOLT) < 0 || p.energy(BOLT) < 2) return BOLT;
    int last = p.nslots ? p.slot_el[p.nslots - 1] : -1;
    if (e.R.team_count != 2) {
        if (p.find_slot(WATER) < 0 && last != BOLT) return WATER;
        if (p.find_slot(FIRE) < 0 && last != BOLT && last != WATER) return FIRE;
        if (p.find_slot(ICE) < 0 && p.energy(BOLT) >= 4 && p.energy(WATER) >= 4 && last != BOLT && last != WATER)
            return ICE;
        int best = BOLT, bv = -1000;
        for (int i = 0; i < p.nslots; ++i) {
            int el = p.slot_el[i];
            int v = element_priority(e, me, el) - p.slot_en[i] * 3;
            if (el == p.chan_el) v += 80;
            if (v > bv) { bv = v; best = el; }
        }
        return best;
    }
    if (p.find_slot(WATER) < 0) {
        if (last == BOLT && p.nslots >= e.R.slot_cap) {
            if (p.find_slot(FIRE) >= 0 && p.energy(FIRE) < e.R.energy_cap) return FIRE;
            if (p.find_slot(ICE) >= 0 && p.energy(ICE) < e.R.energy_cap) return ICE;
            if (p.find_slot(WIND) >= 0 && p.energy(WIND) < e.R.energy_cap) return WIND;
        }
        return WATER;
    }
    if (p.find_slot(ICE) < 0) {
        if ((last == BOLT || last == WATER) && p.nslots >= e.R.slot_cap) {
            if (p.find_slot(FIRE) >= 0 && p.energy(FIRE) < e.R.energy_cap) return FIRE;
            return p.energy(BOLT) >= 4 ? BOLT : WATER;
        }
        return ICE;
    }
    if (p.find_slot(FIRE) < 0 && last != BOLT && last != WATER && last != ICE) return FIRE;
    int best = BOLT, bv = -1000;
    for (int i = 0; i < p.nslots; ++i) {
        int el = p.slot_el[i];
        int v = element_priority(e, me, el) - p.slot_en[i] * 3;
        if (el == p.chan_el) v += 80;
        if (v > bv) { bv = v; best = el; }
    }
    return best;
}

int goal_move(const player::Game& g) {
    const Engine& e = g.e;
    const Player& p = g.self();
    auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
    if (hot(e, p.x, p.y) || (p.burning > 0 && p.hp < 32)) {
        int d = water_move(e, g.me);
        if (d >= 0) return d;
        return safe_move(e, g.me);
    }
    int ed = 0, enemy = nearest_enemy(e, g.me, &ed);
    if (p.wet > 0 && e.is_water(p.x, p.y) && (enemy_bolt_threat(e, g.me) || enemy_ice_threat(e, g.me))) {
        int d = navigate(e, g.me, [&](int x, int y) { return !e.is_water(x, y) && !hot(e, x, y); }, risk);
        if (d >= 0) return d;
    }
    if (p.wet > 0 && enemy_ice_threat(e, g.me) && ed <= 5) {
        int d = navigate(e, g.me, [&](int x, int y) {
            return cheb(x, y, e.players[enemy].x, e.players[enemy].y) >= 6 && !hot(e, x, y);
        }, risk);
        if (d >= 0) return d;
        if (e.brazier_near(p.x, p.y)) return -1;
    }
    bool orb_soon = (e.R.team_count != 4 && e.tick < e.R.orb_first) || e.orb_here ||
                    (e.orb_next - e.tick <= 24 && e.orb_next >= e.tick);
    if (orb_soon && !(p.hp < 30 && ed <= 2)) {
        int d = navigate(e, g.me, [&](int x, int y) { return x == e.orb_x() && y == e.orb_y(); }, risk);
        if (d >= 0) return d;
        // If the orb is occupied, stand next to it and fight for it.
        d = navigate(e, g.me, [&](int x, int y) { return cheb(x, y, e.orb_x(), e.orb_y()) <= 1; }, risk);
        if (d >= 0) return d;
    }
    int want = desired_element(e, g.me);
    if (want >= 0 && p.energy(want) < 5 && e.source_near(want, p.x, p.y)) return -1;
    if (want >= 0 && p.energy(want) < 3 && ed > 3) {
        int d = source_move(e, g.me, want);
        if (d >= 0) return d;
    }
    if (enemy >= 0) {
        enemy = nearest_enemy(e, g.me, &ed);
    }
    if (enemy >= 0) {
        const Player& q = e.players[enemy];
        // In a duel, do not walk into an ice mage's freeze radius.  Strike has
        // one extra tile of range, so a careful seven-tile orbit is enough.
        if (e.R.team_count == 2 && q.energy(ICE) >= 1 && p.energy(BOLT) >= e.R.cost[BOLT]) {
            if (ed < 7) {
                int d = navigate(e, g.me, [&](int x, int y) {
                    return cheb(x, y, q.x, q.y) >= 7 && !hot(e, x, y);
                }, risk);
                if (d >= 0) return d;
                return -1;
            } else if (ed > 7) {
                int d = navigate(e, g.me, [&](int x, int y) {
                    return cheb(x, y, q.x, q.y) == 7 && !hot(e, x, y);
                }, risk);
                if (d >= 0) return d;
            }
        }
        bool close_kit = p.energy(FIRE) >= e.R.flame_cost * 2 || p.energy(WATER) >= e.R.jet_cost ||
                         p.energy(WIND) >= 3;
        int lo = close_kit ? 2 : 3, hi = close_kit ? 3 : 5;
        if (ed > hi) {
            int d = navigate(e, g.me, [&](int x, int y) {
                int dd = cheb(x, y, q.x, q.y);
                return dd >= lo && dd <= hi;
            }, risk);
            if (d >= 0) return d;
        } else if (ed <= 2 && p.hp < 38) {
            int d = navigate(e, g.me, [&](int x, int y) {
                return cheb(x, y, q.x, q.y) >= 4 && !hot(e, x, y);
            }, risk);
            if (d >= 0) return d;
        } else if (close_kit && ed >= lo && ed <= hi && p.x != q.x && p.y != q.y) {
            int d = navigate(e, g.me, [&](int x, int y) {
                int dd = cheb(x, y, q.x, q.y);
                return dd >= lo && dd <= hi && (x == q.x || y == q.y);
            }, risk);
            if (d >= 0) return d;
        } else if (ed > hi) {
            int d = navigate(e, g.me, [&](int x, int y) {
                int dd = cheb(x, y, q.x, q.y);
                return dd >= 3 && dd <= 5;
            }, risk);
            if (d >= 0) return d;
        }
    }
    // Late game: keep inside the unburned rings and drift toward the safe middle.
    if (e.tick > 60) {
        int need = std::min(e.last_ring_layer(), std::max(0, e.ring_layer));
        if (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 40)
            need = std::min(e.last_ring_layer(), need + 1);
        int d = navigate(e, g.me, [&](int x, int y) {
            return e.layer_of(x, y) >= need && !hot(e, x, y);
        }, risk);
        if (d >= 0) return d;
    }
    return -1;
}

int line_dir(const Engine& e, int x, int y, int tx, int ty, int range) {
    for (int d = 0; d < 4; ++d) {
        for (int k = 1; k <= range; ++k) {
            int cx = x + DX[d] * k, cy = y + DY[d] * k;
            if (e.stops_beam(cx, cy)) break;
            if (cx == tx && cy == ty) return d;
        }
    }
    return -1;
}

int jet_victim(const Engine& e, int me, int d) {
    const Player& p = e.players[me];
    for (int k = 1; k <= e.R.jet_range; ++k) {
        int x = p.x + DX[d] * k, y = p.y + DY[d] * k;
        if (e.stops_beam(x, y)) return -1;
        int q = e.player_at(x, y);
        if (q >= 0) return q;
    }
    return -1;
}

bool jet_setup_useful(const Engine& e, int me, int d) {
    const Player& p = e.players[me];
    for (int k = 1; k <= e.R.jet_range; ++k) {
        int x = p.x + DX[d] * k, y = p.y + DY[d] * k;
        if (e.stops_beam(x, y)) break;
        for (const Player& q : e.players)
            if (q.alive && q.team != p.team && cheb(x, y, q.x, q.y) <= 1) return true;
    }
    return false;
}

int flame_victim(const Engine& e, int me, int d) {
    const Player& p = e.players[me];
    for (int k = 1; k <= e.R.flame_range; ++k) {
        int x = p.x + DX[d] * k, y = p.y + DY[d] * k;
        if (!e.inside(x, y)) break;
        const Cell& c = e.cell(x, y);
        if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT) break;
        int q = e.player_at(x, y);
        if (q >= 0) return q;
        if (c.t == WOOD || c.t == TOWER || c.wall > 0) break;
    }
    return -1;
}

Value followup(const Engine& e, int me, const Value& first) {
    const Player& p = e.players[me];
    if (!p.alive || p.stun > 0) return player::idle();
    if (hot(e, p.x, p.y) || (p.burning > 0 && p.hp < 35)) {
        int d = water_move(e, me);
        if (d < 0) d = safe_move(e, me);
        if (d >= 0) return player::move(d);
    }
    if (p.chan_el >= 0) return player::idle();
    int ed = 0, enemy = nearest_enemy(e, me, &ed);
    const Player* q = enemy >= 0 ? &e.players[enemy] : nullptr;

    std::string first_skill;
    if (const Value* fc = first.find("cast")) first_skill = fc->str_val;
    if (first_skill == "waterball" && p.cd <= 1 && p.energy(ICE) >= 1) {
        return player::freeze(static_cast<int>(first.get_number("x")), static_cast<int>(first.get_number("y")), 1);
    }
    // Freeze -> charge while the global cooldown runs -> release a fast spear
    // while the target is still rooted.  Charge is legal during cooldown.
    if (q && q->root > 0 && p.energy(BOLT) >= e.R.spear_cost &&
        (first_skill == "freeze" || first_skill == "jet" || first_skill == "waterball")) {
        if (p.charging) {
            if (p.cd <= 1 && p.charge >= 4 && cheb(p.x, p.y, q->x, q->y) <= e.R.spear_range(p.charge))
                return player::spear(q->x, q->y);
            return player::charge();
        }
        if (p.cd > 1) return player::charge();
    }

    // Keep a tornado useful, but do not blindly steer it through allies.
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != me || !q || p.energy(WIND) < e.R.steer_cost) continue;
        if (cheb(t.x, t.y, q->x, q->y) > 8) continue;
        int bd = -1, bv = 1000000;
        for (int d = 0; d < 4; ++d) {
            int nx = t.x + DX[d], ny = t.y + DY[d];
            if (!e.passable(nx, ny)) continue;
            int val = cheb(nx, ny, q->x, q->y) * 10;
            for (const Player& a : e.players)
                if (a.alive && a.team == p.team && a.seat != me && cheb(nx, ny, a.x, a.y) <= 1) val += 25;
            if (cheb(nx, ny, p.x, p.y) <= 1) val += 18;
            if (val < bv) { bv = val; bd = d; }
        }
        if (bd >= 0 && (t.heading != bd || t.end - e.tick < 25)) return player::steer(bd);
    }

    if (p.charging) {
        if (p.cd <= 1 && p.charge >= 4 && q && cheb(p.x, p.y, q->x, q->y) <= e.R.spear_range(p.charge))
            return player::spear(q->x, q->y);
        return player::charge();
    }

    if (const Value* mv = first.find("move")) {
        int d = dir_from(mv->str_val);
        if (d >= 0) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (e.passable(nx, ny) && e.player_at(nx, ny) < 0 && !hot(e, nx, ny)) return player::move(d);
        }
    }

    if (p.cd <= 1 && q) {
        int d = cheb(p.x, p.y, q->x, q->y);
        // Finish setup combos first.
        if (e.is_water(q->x, q->y) && p.energy(BOLT) >= e.R.cost[BOLT] && d <= e.R.range[BOLT])
            return player::strike(q->x, q->y);
        if ((q->root > 0 || q->wet > 0) && p.energy(BOLT) >= e.R.cost[BOLT] && d <= e.R.range[BOLT])
            return player::strike(q->x, q->y);
        if (p.energy(ICE) >= 1 && q->wet > 0 && d <= e.R.range[ICE])
            return player::freeze(q->x, q->y, 1);
        if (p.energy(FIRE) >= e.R.cost[FIRE] && d <= e.R.range[FIRE])
            return player::fireball(q->x, q->y);
        if (p.energy(BOLT) >= e.R.cost[BOLT] && d <= e.R.range[BOLT])
            return player::strike(q->x, q->y);
        if (p.energy(BOLT) >= e.R.chain_cost && d <= e.R.chain_range)
            return player::chain(q->seat);
        int jd = line_dir(e, p.x, p.y, q->x, q->y, e.R.jet_range);
        if (p.energy(WATER) >= e.R.jet_cost && jd >= 0) return player::jet(jd);
        int fd = line_dir(e, p.x, p.y, q->x, q->y, e.R.flame_range);
        if (p.energy(FIRE) >= e.R.flame_cost && fd >= 0) return player::flame(fd);
        if (p.energy(WIND) >= 3 && d <= 1) return player::gust(3);
    }

    if (q) {
        if (ed < 2) {
            int d = greedy_step(e, me, p.x * 2 - q->x, p.y * 2 - q->y);
            if (d >= 0) return player::move(d);
        } else if (ed > 5) {
            int d = greedy_step(e, me, q->x, q->y);
            if (d >= 0) return player::move(d);
        }
    }
    return player::idle();
}

Value predict_enemy(const Engine& e, int seat) {
    const Player& p = e.players[seat];
    if (!p.alive || p.stun > 0 || p.root > 0) return player::idle();
    if (hot(e, p.x, p.y)) {
        int d = safe_move(e, seat);
        return d < 0 ? player::idle() : player::move(d);
    }
    int ed = 0, target = nearest_enemy(e, seat, &ed);
    if (target < 0) return player::idle();
    const Player& q = e.players[target];
    if (p.chan_el >= 0 && ed > 4) return player::idle();

    if (p.charging && p.cd <= 1 && p.charge >= e.R.spear_min &&
        cheb(p.x, p.y, q.x, q.y) <= e.R.spear_range(p.charge)) {
        if (p.charge < std::min(6, e.R.spear_max) && p.energy(BOLT) > 0) return player::charge();
        return player::spear(q.x, q.y);
    }

    // Sparring sages use a tornado as a persistent area-denial tool.
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != seat || p.energy(WIND) < e.R.steer_cost || ed > 8) continue;
        int bd = -1, bv = 1000000;
        for (int d = 0; d < 4; ++d) {
            int nx = t.x + DX[d], ny = t.y + DY[d];
            if (!e.passable(nx, ny)) continue;
            int v = cheb(nx, ny, q.x, q.y) * 10;
            if (cheb(nx, ny, p.x, p.y) <= 1) v += 12;
            if (v < bv) { bv = v; bd = d; }
        }
        if (bd >= 0 && (t.heading != bd || t.end - e.tick < 30)) return player::steer(bd);
    }

    if (p.cd <= 1) {
        bool raining_here = false;
        for (const Rain& r : e.rains)
            if (r.owner == seat && cheb(r.x, r.y, q.x, q.y) <= e.R.rain_radius) raining_here = true;
        if (!raining_here && p.energy(WATER) >= e.R.rain_cost && p.energy(BOLT) >= e.R.cost[BOLT] &&
            ed <= e.R.rain_range) return player::rain(q.x, q.y);
        if (p.energy(WIND) >= e.R.cost[WIND] && ed <= e.R.range[WIND] && e.passable(q.x, q.y))
            return player::tornado(q.x, q.y);
        if (e.is_water(q.x, q.y) && p.energy(BOLT) >= e.R.cost[BOLT] && ed <= e.R.range[BOLT])
            return player::strike(q.x, q.y);
        if (p.energy(FIRE) >= e.R.cost[FIRE] && ed <= e.R.range[FIRE])
            return player::fireball(q.x, q.y);
        if (p.energy(ICE) >= 1 && ed <= e.R.range[ICE])
            return player::freeze(q.x, q.y, 1);
        if (p.energy(BOLT) >= e.R.chain_cost && ed <= e.R.chain_range)
            return player::chain(q.seat);
        int jd = line_dir(e, p.x, p.y, q.x, q.y, e.R.jet_range);
        if (p.energy(WATER) >= e.R.jet_cost && jd >= 0) return player::jet(jd);
        int fd = line_dir(e, p.x, p.y, q.x, q.y, e.R.flame_range);
        if (p.energy(FIRE) >= e.R.flame_cost && fd >= 0) return player::flame(fd);
        if (p.energy(WIND) >= 3 && ed <= 1) return player::gust(3);
        if (p.energy(BOLT) >= e.R.cost[BOLT] && ed <= e.R.range[BOLT])
            return player::strike(q.x, q.y);
    }

    int tx = q.x, ty = q.y;
    if (ed < 2 && p.hp < 55) { tx = p.x * 2 - q.x; ty = p.y * 2 - q.y; }
    int d = greedy_step(e, seat, tx, ty);
    if (d >= 0) return player::move(d);
    return player::idle();
}

struct Rollout {
    double value = -1e100;
    bool rejected = false;
};

Rollout rollout(const player::Game& g, const Candidate& c, bool moving_enemies) {
    Engine e = g.e;
    const int me = g.me, n = static_cast<int>(e.players.size());
    Player before_self = e.players[me];
    bool orb_before = e.orb_here;
    int before_team_hp = 0;
    for (const Player& q : e.players) if (q.alive && q.team == g.team) before_team_hp += q.hp;
    std::vector<int> before_dmg(n * n, 0);
    for (int v = 0; v < n; ++v)
        for (int a = 0; a < n; ++a) before_dmg[v * n + a] = e.dmg_to[v * n + a];
    std::vector<Value> acts(n, player::idle());
    bool rejected = false;
    for (int h = 0; h < c.horizon && !e.finished; ++h) {
        acts.assign(n, player::idle());
        acts[me] = h == 0 ? c.act : followup(e, me, c.act);
        if (moving_enemies) {
            for (int s = 0; s < n; ++s)
                if (s != me && e.players[s].alive && e.players[s].team != g.team)
                    acts[s] = predict_enemy(e, s);
        }
        auto eff = e.turn(acts);
        if (h == 0 && static_cast<int>(eff.size()) > me && eff[me].find("rejected")) rejected = true;
    }
    const Player& now = e.players[me];
    double val = 0;
    if (!now.alive) val -= e.R.team_count == 2 ? 2000 : 700;
    int hp_lost = before_self.hp - now.hp;
    if (hp_lost > 0) val -= (e.R.team_count == 2 ? 3.0 : 2.2) * hp_lost;
    else val += 0.35 * hp_lost;  // healing is worth a little, not a reason to farm damage
    val += 0.06 * (now.dealt - before_self.dealt);
    val += 155.0 * (now.kills - before_self.kills);
    if (now.root > 0) val -= 3.5 * now.root;
    if (now.stun > 0) val -= 3.0 * now.stun;
    if (now.burning > 0) val -= 0.8 * now.burning;
    if (now.wet > 0) {
        if (enemy_ice_threat(e, me)) val -= 0.65 * now.wet;
        else if (enemy_bolt_threat(e, me)) val -= 0.18 * now.wet;
    }
    int after_team_hp = 0;
    for (const Player& q : e.players) if (q.alive && q.team == g.team) after_team_hp += q.hp;
    if (after_team_hp < before_team_hp) val -= 1.4 * (before_team_hp - after_team_hp);
    for (const Player& q : e.players) {
        if (q.team == g.team) {
            if (!q.alive && q.seat != me) val -= 180;
            if (q.seat != me) {
                if (q.root > 0) val -= 1.2 * q.root;
                if (q.stun > 0) val -= 1.8 * q.stun;
                if (q.wet > 0 && q.hp < 60) val -= 0.03 * q.wet;
            }
            continue;
        }
        int dmg = e.dmg_to[q.seat * n + me] - before_dmg[q.seat * n + me];
        val += 2.3 * dmg;
        if (q.root > 0) val += 1.8 * q.root;
        if (q.stun > 0) val += 2.4 * q.stun;
        if (q.burning > 0) val += 0.9 * q.burning;
        if (q.wet > 0 && now.energy(BOLT) >= e.R.cost[BOLT]) val += 0.10 * q.wet;
    }
    // Reward map setup that our remaining elements can exploit.
    if (now.energy(BOLT) >= e.R.cost[BOLT] || now.energy(ICE) > 0) {
        for (const Player& q : e.players) {
            if (!q.alive || q.team == g.team) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int x = q.x + dx, y = q.y + dy;
                    if (e.inside(x, y) && e.is_water(x, y)) val += 0.20;
                }
        }
    }
    int energy = 0;
    for (int i = 0; i < now.nslots; ++i) energy += now.slot_en[i];
    int old_energy = 0;
    for (int i = 0; i < before_self.nslots; ++i) old_energy += before_self.slot_en[i];
    val += 0.10 * (energy - old_energy);
    if (orb_before && !e.orb_here && (now.hp > before_self.hp || energy > old_energy)) val += 28;
    if (e.inside(now.x, now.y)) {
        if (e.cell(now.x, now.y).t == MAGMA) val -= 80;
        else if (e.cell(now.x, now.y).burn > 0) val -= 25;
    }
    if (rejected) val -= 40;
    return {val, rejected};
}

double strategic_bonus(const player::Game& g, const Candidate& c, int goal_dir) {
    const Engine& e = g.e;
    const Player& p = g.self();
    const Value& a = c.act;
    double b = 0;
    if (const Value* mv = a.find("move")) {
        int d = dir_from(mv->str_val);
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (d == goal_dir) b += (e.orb_here && nx == e.orb_x() && ny == e.orb_y()) ? 20.0 : 7.0;
        if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) {
            b -= 0.08 * cell_risk(e, g.me, nx, ny);
            if (hot(e, p.x, p.y)) b += 12;
            if ((e.orb_here || e.orb_next - e.tick <= 24) && e.orb_next >= e.tick) {
                int oldd = cheb(p.x, p.y, e.orb_x(), e.orb_y());
                int newd = cheb(nx, ny, e.orb_x(), e.orb_y());
                b += 1.8 * (oldd - newd);
            }
            int ed = 0, enemy = nearest_enemy(e, g.me, &ed);
            if (enemy >= 0) {
                const Player& q = e.players[enemy];
                int nd = cheb(nx, ny, q.x, q.y);
                if (ed > 5 && nd < ed) b += 1.0;
                if (p.hp < 35 && ed < 4 && nd > ed) b += 2.0;
            }
        }
    } else if (const Value* dv = a.find("draw")) {
        int el = el_from(dv->str_val);
        int en = p.energy(el);
        b += 0.45 * (e.R.energy_cap - en) + 0.18 * element_priority(e, g.me, el);
        int ed = 0; nearest_enemy(e, g.me, &ed);
        if (ed <= 2) b -= 5;
        if (p.find_slot(el) < 0 && p.nslots >= e.R.slot_cap) {
            int lost = p.slot_el[p.nslots - 1];
            if ((lost == BOLT || lost == WATER) && p.slot_en[p.nslots - 1] >= 3) b -= 9;
        }
    } else if (const Value* cv = a.find("cast")) {
        b += 1.5;
        std::string sk = cv->str_val;
        if (sk == "fireball" || sk == "strike" || sk == "spear" || sk == "flame" || sk == "jet" ||
            sk == "chain" || sk == "gust" || sk == "tornado") b += 2.0;
        if (sk == "rain" || sk == "waterball") {
            if (p.energy(BOLT) >= e.R.cost[BOLT] || p.energy(ICE) > 0) b += 3;
        }
        if (sk == "tornado") b += 1;
    } else if (a.find("charge")) {
        b += 1.0;
    } else {
        b -= 0.5;
    }
    return b;
}

std::string action_key(const Value& a) {
    if (const Value* c = a.find("cast")) {
        std::string s = "c" + c->str_val;
        if (const Value* x = a.find("x")) s += ":" + std::to_string(static_cast<int>(x->num_val)) + "," + std::to_string(a.get_int("y"));
        if (const Value* d = a.find("dir")) s += ":" + d->str_val;
        if (const Value* p = a.find("power")) s += ":" + std::to_string(static_cast<int>(p->num_val));
        if (const Value* t = a.find("target")) s += ":" + std::to_string(static_cast<int>(t->num_val));
        return s;
    }
    if (const Value* d = a.find("draw")) return "d" + d->str_val;
    if (const Value* m = a.find("move")) return "m" + m->str_val;
    if (a.find("charge")) return "g";
    return "i";
}

void add_candidate(std::vector<Candidate>& out, std::set<std::string>& seen, const Value& a, double hint,
                   bool reserved = false, int horizon = 5) {
    std::string k = action_key(a);
    if (!seen.insert(k).second) return;
    out.push_back({a, hint, reserved, false, -1e100, -1e100, horizon});
}

void generate(const player::Game& g, int goal_dir, std::vector<Candidate>& out) {
    const Engine& e = g.e;
    const Player& p = g.self();
    std::set<std::string> seen;
    int want = desired_element(e, g.me);
    add_candidate(out, seen, player::idle(), -10, true, 4);
    for (int d = 0; d < 4; ++d) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
        if (e.cell(nx, ny).t == MAGMA) continue;
        if (e.R.team_count == 2 && e.ring_layer <= e.last_ring_layer() &&
            e.ring_tick(e.ring_layer) - e.tick <= 60 && e.layer_of(nx, ny) <= e.ring_layer) continue;
        if (e.is_water(nx, ny) && (enemy_bolt_threat(e, g.me) || enemy_ice_threat(e, g.me))) continue;
        add_candidate(out, seen, player::move(d), d == goal_dir ? 8 : 0, true, 4);
    }
    for (int el = 0; el < EL_COUNT; ++el) {
        if (p.energy(el) >= e.R.energy_cap || !e.source_near(el, p.x, p.y)) continue;
        if (p.find_slot(el) < 0 && p.nslots >= e.R.slot_cap) {
            int lost = p.slot_el[p.nslots - 1];
            if (lost == BOLT || (lost == WATER && el != BOLT) || (e.R.team_count == 2 && el != want)) continue;
        }
        add_candidate(out, seen, player::draw(el), 4 + element_priority(e, g.me, el) * 0.15, true, 6);
    }
    int ed = 0, enemy = nearest_enemy(e, g.me, &ed);
    if (!p.charging && p.energy(BOLT) >= e.R.spear_cost)
        add_candidate(out, seen, player::charge(), enemy >= 0 && ed <= 9 ? 28 : 8, true, 7);
    for (const Tornado& t : e.tornadoes) {
        if (t.owner == g.me && p.energy(WIND) >= e.R.steer_cost)
            for (int d = 0; d < 4; ++d) add_candidate(out, seen, player::steer(d), 26, true, 8);
    }

    std::vector<std::pair<int, int>> targets;
    auto add_target = [&](int x, int y) {
        if (!e.inside(x, y)) return;
        for (auto q : targets) if (q.first == x && q.second == y) return;
        targets.push_back({x, y});
    };
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        add_target(q.x, q.y);
        auto f1 = forecast_pos(e, q, 1); add_target(f1.first, f1.second);
        auto f2 = forecast_pos(e, q, 2); add_target(f2.first, f2.second);
    }

    if (p.cd <= 1) {
        if (p.energy(FIRE) >= e.R.cost[FIRE]) {
            for (auto [x, y] : targets)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int tx = x + dx, ty = y + dy;
                        if (cheb(p.x, p.y, tx, ty) <= e.R.range[FIRE])
                            add_candidate(out, seen, player::fireball(tx, ty), dx == 0 && dy == 0 ? 30 : 27);
                    }
            for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
                const Cell& c = e.cells[i];
                if (c.t != TOWER || c.hp > 35) continue;
                int x = i % e.w, y = i / e.w;
                if (cheb(p.x, p.y, x, y) > e.R.range[FIRE]) continue;
                int sx = signi(x - p.x), sy = signi(y - p.y);
                bool useful = false;
                for (const Player& q : e.players)
                    if (q.alive && q.team != p.team && cheb(q.x, q.y, x, y) <= e.R.tower_fall &&
                        (q.x - x) * sx + (q.y - y) * sy >= 0) useful = true;
                if (useful) add_candidate(out, seen, player::fireball(x, y), 42);
            }
        }
        if (p.energy(WATER) >= e.R.cost[WATER] && (p.energy(BOLT) >= e.R.cost[BOLT] || p.energy(ICE) > 0)) {
            for (auto [x, y] : targets) {
                if (cheb(p.x, p.y, x, y) > e.R.range[WATER]) continue;
                if (cheb(p.x, p.y, x, y) <= e.R.water_radius && enemy_ice_threat(e, g.me)) continue;
                add_candidate(out, seen, player::waterball(x, y), 31, false, 8);
            }
        }
        if (p.energy(BOLT) >= e.R.cost[BOLT]) {
            for (auto [x, y] : targets)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int tx = x + dx, ty = y + dy;
                        if (cheb(p.x, p.y, tx, ty) <= e.R.range[BOLT])
                            add_candidate(out, seen, player::strike(tx, ty), dx == 0 && dy == 0 ? 34 : 30);
                    }
            // Any cell in a connected water body electrifies everyone standing in it.
            for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
                int x = i % e.w, y = i / e.w;
                if (!e.is_water(x, y) || cheb(p.x, p.y, x, y) > e.R.range[BOLT]) continue;
                auto comp = e.water_component(x, y);
                int foes = 0, allies = 0, self_in = 0;
                for (const Player& q : e.players) {
                    if (!q.alive) continue;
                    for (int ci : comp) if (ci == e.idx(q.x, q.y)) {
                        if (q.seat == p.seat) self_in = 1;
                        else if (q.team == p.team) ++allies;
                        else ++foes;
                        break;
                    }
                }
                if (foes > 0) add_candidate(out, seen, player::strike(x, y), 30 + 18 * foes - 12 * allies - 25 * self_in);
            }
            for (const Tornado& t : e.tornadoes)
                if (cheb(p.x, p.y, t.x, t.y) <= e.R.range[BOLT]) add_candidate(out, seen, player::strike(t.x, t.y), 24);
            for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
                const Cell& c = e.cells[i];
                if (c.t != TOWER || c.hp > 35) continue;
                int x = i % e.w, y = i / e.w;
                if (cheb(p.x, p.y, x, y) > e.R.range[BOLT]) continue;
                int sx = signi(x - p.x), sy = signi(y - p.y);
                bool useful = false;
                for (const Player& q : e.players)
                    if (q.alive && q.team != p.team && cheb(q.x, q.y, x, y) <= e.R.tower_fall &&
                        (q.x - x) * sx + (q.y - y) * sy >= 0) useful = true;
                if (useful) add_candidate(out, seen, player::strike(x, y), 45);
            }
        }
        if (p.charging && p.charge >= e.R.spear_min) {
            for (auto [x, y] : targets)
                if ((x != p.x || y != p.y) && cheb(p.x, p.y, x, y) <= e.R.spear_range(p.charge))
                    add_candidate(out, seen, player::spear(x, y), 24 + 3 * p.charge, false, 6);
        }
        for (int d = 0; d < 4; ++d) {
            if (p.energy(FIRE) >= e.R.flame_cost) {
                int v = flame_victim(e, g.me, d);
                add_candidate(out, seen, player::flame(d), v >= 0 ? 32 : 3, false, 5);
            }
            if (p.energy(WATER) >= e.R.jet_cost) {
                int v = jet_victim(e, g.me, d);
                if (e.R.team_count == 2 && v < 0 && !(p.charging && p.charge >= e.R.spear_min) &&
                    !jet_setup_useful(e, g.me, d)) continue;
                double hint = v >= 0 ? 34.0 : 3.0;
                if (p.charging && p.charge >= e.R.spear_min && v >= 0) hint += 8 + p.charge;
                add_candidate(out, seen, player::jet(d), hint, false, 6);
            }
            if (p.energy(ICE) >= e.R.cost[ICE] && !e.shield_cells(p.x, p.y, d).empty())
                add_candidate(out, seen, player::shield(d), ed <= 4 ? 14 : 4, false, 5);
        }
        if (p.energy(WATER) >= e.R.rain_cost && (p.energy(BOLT) >= e.R.cost[BOLT] || p.energy(ICE) > 0)) {
            for (auto [x, y] : targets) {
                if (cheb(p.x, p.y, x, y) > e.R.rain_range) continue;
                if (cheb(p.x, p.y, x, y) <= e.R.rain_radius && enemy_ice_threat(e, g.me)) continue;
                bool covered = false;
                for (const Rain& r : e.rains)
                    if (r.owner == g.me && cheb(r.x, r.y, x, y) <= 1) covered = true;
                if (!covered) add_candidate(out, seen, player::rain(x, y), 29, false, 8);
            }
        }
        if (p.energy(BOLT) >= e.R.chain_cost) {
            for (const Player& q : e.players)
                if (q.alive && q.team != p.team && cheb(p.x, p.y, q.x, q.y) <= e.R.chain_range)
                    add_candidate(out, seen, player::chain(q.seat), 28, false, 5);
        }
        if (p.energy(ICE) >= 1) {
            // Turn our own water ball into an ice ball just before it lands.
            for (const Shot& s : e.shots) {
                if (s.owner == g.me && s.skill == SK_WATERBALL && s.t1 - e.tick <= 2 &&
                    cheb(p.x, p.y, s.x, s.y) <= e.R.range[ICE])
                    add_candidate(out, seen, player::freeze(s.x, s.y, 1), 42, false, 8);
            }
            for (auto [x, y] : targets) {
                if (cheb(p.x, p.y, x, y) <= e.R.range[ICE]) add_candidate(out, seen, player::freeze(x, y, 1), 27, false, 6);
            }
            for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
                int x = i % e.w, y = i / e.w;
                if (!e.is_water(x, y) || cheb(p.x, p.y, x, y) > e.R.range[ICE]) continue;
                auto comp = e.water_component(x, y);
                int last_foe = -1, allies = 0, self_in = 0;
                for (int k = 0; k < static_cast<int>(comp.size()); ++k) {
                    int ci = comp[k], q = e.player_at(ci % e.w, ci / e.w);
                    if (q < 0) continue;
                    if (q == p.seat) self_in = 1;
                    else if (e.players[q].team == p.team) ++allies;
                    else last_foe = k;
                }
                if (last_foe >= 0) {
                    int power = std::min(p.energy(ICE), (last_foe + e.R.freeze_cells) / e.R.freeze_cells);
                    if (power >= 1) add_candidate(out, seen, player::freeze(x, y, power), 28 + last_foe - 10 * allies - 18 * self_in, false, 6);
                }
            }
        }
        for (int power = 1; power <= std::min(e.R.gust_max, p.energy(WIND)); ++power) {
            int r = e.R.gust_radius(power), foes = 0;
            bool pit = false;
            for (const Player& q : e.players) {
                if (!q.alive || q.team == p.team) continue;
                int d = cheb(p.x, p.y, q.x, q.y);
                if (d > r) continue;
                ++foes;
                int sx = signi(q.x - p.x), sy = signi(q.y - p.y);
                for (int k = 1; k <= r + 1 - d; ++k) {
                    int nx = q.x + sx * k, ny = q.y + sy * k;
                    if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && q.pit_safe == 0) pit = true;
                }
            }
            add_candidate(out, seen, player::gust(power), foes ? 20 + 7 * foes + (pit ? 25 : 0) : 3, false, 5);
        }
        if (p.energy(WIND) >= e.R.cost[WIND]) {
            for (auto [x, y] : targets)
                if (cheb(p.x, p.y, x, y) <= e.R.range[WIND] && e.passable(x, y))
                    add_candidate(out, seen, player::tornado(x, y), 30, false, 8);
        }
    }
}

double elapsed_ms(std::clock_t start) {
    return 1000.0 * static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
}

bool strike_threatens(const Engine& e, const Shot& s, int me) {
    if (s.skill != SK_STRIKE) return false;
    const Player& p = e.players[me];
    if (!e.is_water(s.x, s.y)) return cheb(p.x, p.y, s.x, s.y) <= 1;
    auto comp = e.water_component(s.x, s.y);
    for (int i : comp) if (i == e.idx(p.x, p.y)) return true;
    return false;
}

int escape_incoming(const Engine& e, int me) {
    auto risk = [&](int x, int y) { return cell_risk(e, me, x, y); };
    for (const Tornado& t : e.tornadoes) {
        if (e.players[t.owner].team == e.players[me].team) continue;
        if (cheb(e.players[me].x, e.players[me].y, t.x, t.y) <= 2) {
            int d = navigate(e, me, [&](int x, int y) {
                return cheb(x, y, t.x, t.y) >= 3 && !hot(e, x, y);
            }, risk);
            if (d >= 0) return d;
        }
    }
    for (const Shot& s : e.shots) {
        if (e.players[s.owner].team == e.players[me].team) continue;
        int left = s.t1 - e.tick;
        if (s.skill == SK_STRIKE && left <= 2 && strike_threatens(e, s, me)) {
            if (e.is_water(s.x, s.y)) {
                int d = navigate(e, me, [&](int x, int y) { return !e.is_water(x, y) && !hot(e, x, y); }, risk);
                if (d >= 0) return d;
            }
            int d = navigate(e, me, [&](int x, int y) { return cheb(x, y, s.x, s.y) >= 2 && !hot(e, x, y); }, risk);
            if (d >= 0) return d;
            return safe_move(e, me);
        }
        if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && left <= 3 &&
            cheb(e.players[me].x, e.players[me].y, s.x, s.y) <= 1) {
            int d = navigate(e, me, [&](int x, int y) {
                return cheb(x, y, s.x, s.y) >= 2 && !hot(e, x, y);
            }, risk);
            if (d >= 0) return d;
        }
        if (s.skill == SK_FIREBALL && left <= 2 && cheb(e.players[me].x, e.players[me].y, s.x, s.y) <= 1) {
            int d = navigate(e, me, [&](int x, int y) { return cheb(x, y, s.x, s.y) >= 2 && !hot(e, x, y); }, risk);
            return d >= 0 ? d : safe_move(e, me);
        }
        if (s.skill == SK_SPEAR && left <= 3) {
            bool near = false;
            for (int k = 1; k <= s.speed * 2 + 1; ++k) {
                auto [x, y] = s.at(std::min(s.len(), s.pos + k));
                if (cheb(e.players[me].x, e.players[me].y, x, y) <= 0) near = true;
            }
            if (near) return safe_move(e, me);
        }
    }
    return -1;
}

}  // namespace

elem::Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& p = g.self();
    update_seat_memory(e);
    if (!p.alive || p.stun > 0) return player::idle();

    // Hard survival responses do not need search.
    if (e.cell(p.x, p.y).t == MAGMA || (p.burning > 0 && p.hp < 45)) {
        int d = enemy_bolt_threat(e, g.me) ? -1 : water_move(e, g.me);
        if (d < 0) d = safe_move(e, g.me);
        if (d >= 0) return player::move(d);
    }
    int dodge = escape_incoming(e, g.me);
    if (dodge >= 0) return player::move(dodge);
    if (e.R.team_count == 2 && e.is_water(p.x, p.y) && enemy_bolt_threat(e, g.me)) {
        auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
        int d = navigate(e, g.me, [&](int x, int y) { return !e.is_water(x, y) && !hot(e, x, y); }, risk);
        if (d >= 0) return player::move(d);
    }
    if (e.R.team_count == 2 && p.burning > 0) {
        auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
        int d = navigate(e, g.me, [&](int x, int y) {
            const Cell& c = e.cell(x, y);
            return !hot(e, x, y) && (c.t == FLOOR || c.t == ASH || c.t == RUBBLE) &&
                   !(e.is_water(x, y) && enemy_bolt_threat(e, g.me));
        }, risk);
        if (d >= 0) return player::move(d);
    }
    if (e.R.team_count == 2) {
        int chain_seat = -1;
        for (const Player& q : e.players) {
            if (q.alive && q.team != p.team && q.energy(BOLT) >= e.R.chain_cost && q.cd <= 1 &&
                cheb(p.x, p.y, q.x, q.y) <= e.R.chain_range) { chain_seat = q.seat; break; }
        }
        if (chain_seat >= 0) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                return cheb(x, y, e.players[chain_seat].x, e.players[chain_seat].y) > e.R.chain_range && !hot(e, x, y);
            }, risk);
            if (d >= 0) return player::move(d);
        }
    }
    if (e.R.team_count == 2 && e.tick >= 40 && e.tick <= e.R.orb_first && p.hp > 30 && p.root <= 1) {
        auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
        int d = navigate(e, g.me, [&](int x, int y) {
            return x == e.orb_x() && y == e.orb_y();
        }, risk);
        if (d >= 0) return player::move(d);
        if (p.x == e.orb_x() && p.y == e.orb_y() && !hot(e, p.x, p.y)) return player::idle();
    }
    if (e.R.team_count == 2 && p.energy(BOLT) >= 6 && p.hp > 40 && !e.has_tornado(g.me)) {
        int ed = 0, foe = nearest_enemy(e, g.me, &ed);
        bool rooted = false, in_water = false;
        if (foe >= 0) {
            rooted = e.players[foe].root > 0;
            in_water = e.is_water(e.players[foe].x, e.players[foe].y);
        }
        if (foe >= 0 && ed >= 4 && ed <= 10 && !rooted && !in_water) {
            if (p.charging) {
                if (p.cd <= 1 && p.charge >= 6) {
                    auto [tx, ty] = forecast_pos(e, e.players[foe], 2);
                    if (cheb(p.x, p.y, tx, ty) <= e.R.spear_range(p.charge)) return player::spear(tx, ty);
                    if (cheb(p.x, p.y, e.players[foe].x, e.players[foe].y) <= e.R.spear_range(p.charge))
                        return player::spear(e.players[foe].x, e.players[foe].y);
                    return player::charge();
                }
                return player::charge();
            }
            return player::charge();
        }
    }
    if (e.R.team_count == 2 && p.wet == 0 && enemy_ice_threat(e, g.me)) {
        int d = safe_move(e, g.me);
        if (d >= 0) return player::move(d);
    }
    if (e.R.team_count == 2 && p.energy(BOLT) >= e.R.cost[BOLT]) {
        int ed = 0, foe = nearest_enemy(e, g.me, &ed);
        if (foe >= 0 && e.players[foe].energy(ICE) >= 1 && ed < 7) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                return cheb(x, y, e.players[foe].x, e.players[foe].y) >= 7 && !hot(e, x, y);
            }, risk);
            if (d >= 0) return player::move(d);
        }
    }

    // Finish a rooted target deterministically instead of losing the window to
    // another forecast.  Charge is legal during the shared cooldown.
    int rooted = -1, root_hp = 1000000;
    for (const Player& q : e.players) {
        if (q.alive && q.team != p.team && q.root > 0 && q.hp < root_hp) { rooted = q.seat; root_hp = q.hp; }
    }
    if (e.R.team_count == 2 && rooted >= 0) {
        const Player& q = e.players[rooted];
        if (p.energy(BOLT) >= 4) {
            if (p.charging) {
                if (p.cd <= 1 && p.charge >= e.R.spear_min && cheb(p.x, p.y, q.x, q.y) <= e.R.spear_range(p.charge))
                    return player::spear(q.x, q.y);
                return player::charge();
            }
            if (p.cd > 1 || q.root >= 3) return player::charge();
        }
        if (p.cd <= 1 && p.energy(FIRE) >= e.R.cost[FIRE] && cheb(p.x, p.y, q.x, q.y) <= 4)
            return player::fireball(q.x, q.y);
        if (p.cd <= 1 && p.energy(WATER) >= e.R.jet_cost) {
            int d = line_dir(e, p.x, p.y, q.x, q.y, e.R.jet_range);
            if (d >= 0) return player::jet(d);
        }
    }

    // A water ball can be frozen on its landing tick; do not miss our own
    // water-ball -> ice-ball -> root -> spear sequence.
    if (e.R.team_count == 2 && p.cd <= 1 && p.energy(ICE) >= 1) {
        for (const Shot& s : e.shots) {
            if (s.owner == g.me && s.skill == SK_WATERBALL && s.t1 - e.tick <= 1 &&
                cheb(p.x, p.y, s.x, s.y) <= e.R.range[ICE])
                return player::freeze(s.x, s.y, 1);
        }
    }

    // Never wait on a pit lip when a nearby enemy can shove us off.
    if (p.pit_safe == 0) {
        bool lip = false, pusher = false;
        for (int dy = -1; dy <= 1 && !lip; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                if ((dx || dy) && e.inside(p.x + dx, p.y + dy) && e.cell(p.x + dx, p.y + dy).t == PIT) {
                    lip = true; break;
                }
        if (lip) {
            for (const Player& q : e.players) {
                if (!q.alive || q.team == p.team || cheb(p.x, p.y, q.x, q.y) > 7) continue;
                if ((q.energy(WATER) >= e.R.jet_cost && q.cd <= 1) || q.energy(WIND) >= 3 || q.charging) {
                    pusher = true; break;
                }
            }
            for (const Tornado& t : e.tornadoes)
                if (e.players[t.owner].team != p.team && cheb(p.x, p.y, t.x, t.y) <= 6) pusher = true;
        }
        if (pusher) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                if (hot(e, x, y)) return false;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if ((dx || dy) && e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) return false;
                return true;
            }, risk);
            if (d >= 0) return player::move(d);
        }
    }

    // Step inward before the next ring closes; taking attacks on a cell that is
    // about to become lava is never worth it.
    if (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 40 &&
        e.layer_of(p.x, p.y) <= e.ring_layer) {
        auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
        int d = navigate(e, g.me, [&](int x, int y) {
            return e.layer_of(x, y) > e.ring_layer && !hot(e, x, y);
        }, risk);
        if (d >= 0) return player::move(d);
    }

    // In brawls the first orb is a survival item: rush it before spending time
    // on a detour for elements, then hold the centre if the coast is clear.
    // In large brawls, do not sprint into the centre at tick 0 and stand in the
    // middle of seven crossfires.  Stage safely, then time the first-orb run.
    if (e.R.team_count >= 6 && e.tick < 40) {
        int ed = 0; nearest_enemy(e, g.me, &ed);
        if (p.burning > 0 || (p.wet > 0 && e.is_water(p.x, p.y) &&
            (enemy_bolt_threat(e, g.me) || enemy_ice_threat(e, g.me)))) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                const Cell& c = e.cell(x, y);
                return !hot(e, x, y) && (c.t == FLOOR || c.t == ASH || c.t == RUBBLE) &&
                       !(e.is_water(x, y) && enemy_bolt_threat(e, g.me));
            }, risk);
            if (d < 0) d = safe_move(e, g.me);
            if (d >= 0) return player::move(d);
        }
        if (ed <= 6) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                if (hot(e, x, y)) return false;
                for (const Player& q : e.players)
                    if (q.alive && q.team != p.team && cheb(x, y, q.x, q.y) <= 5) return false;
                return true;
            }, risk);
            if (d >= 0) return player::move(d);
        }
        int want = desired_element(e, g.me);
        if (want >= 0 && p.energy(want) < e.R.energy_cap && e.source_near(want, p.x, p.y)) {
            if (p.find_slot(want) >= 0 || p.nslots < e.R.slot_cap || p.slot_el[p.nslots - 1] == WIND ||
                p.slot_el[p.nslots - 1] == ICE || p.slot_el[p.nslots - 1] == FIRE)
                return player::draw(want);
        }
        return player::idle();
    }
    if (e.R.team_count >= 6 && e.tick >= 40 && e.tick <= e.R.orb_first) {
        int ed = 0; nearest_enemy(e, g.me, &ed);
        if (e.tick >= 55 || ed > 2 || p.hp > 55) {
            auto risk = [&](int x, int y) { return cell_risk(e, g.me, x, y); };
            int d = navigate(e, g.me, [&](int x, int y) {
                return x == e.orb_x() && y == e.orb_y();
            }, risk);
            if (d >= 0) return player::move(d);
            if (p.x == e.orb_x() && p.y == e.orb_y() && !hot(e, p.x, p.y)) return player::idle();
            if (cheb(p.x, p.y, e.orb_x(), e.orb_y()) <= 1 && ed > 3) return player::idle();
        }
    }

    // Acquiring lightning is the highest-value long-term plan; do not burn a whole
    // match firing the opening element while a pylon sits across the map.
    if (p.find_slot(BOLT) < 0 && !p.charging) {
        if (e.source_near(BOLT, p.x, p.y)) return player::draw(BOLT);
        int ed = 0; nearest_enemy(e, g.me, &ed);
        bool no_damage = p.energy(FIRE) < e.R.cost[FIRE];
        bool orb_soon = e.orb_here || (e.orb_next - e.tick <= 24 && e.orb_next >= e.tick);
        if (e.R.team_count != 2 && orb_soon) {
            // An orb refills what we already carry; in a brawl it is still worth taking.
        } else if (e.R.team_count == 2 ? (no_damage || ed > 3 || e.tick < 90) : (ed > 3 || e.tick < 90)) {
            int d = source_move(e, g.me, BOLT);
            if (d >= 0) return player::move(d);
        }
    }
    if (e.R.team_count == 2 && p.chan_el == BOLT && p.energy(BOLT) < 8) {
        int ed = 0; nearest_enemy(e, g.me, &ed);
        if (p.hp > 32 || ed > 4) return player::idle();
    }
    if (p.chan_el >= 0) {
        int ed = 0; nearest_enemy(e, g.me, &ed);
        int want = desired_element(e, g.me);
        if (p.chan_el != want && want >= 0 && p.energy(want) < 3) {
            if (e.source_near(want, p.x, p.y)) return player::draw(want);
            if (ed > 3) {
                int d = source_move(e, g.me, want);
                if (d >= 0) return player::move(d);
            }
        }
        if (ed > 6) return player::idle();
    }

    std::clock_t started = std::clock();
    int goal_dir = goal_move(g);
    std::vector<Candidate> cs;
    generate(g, goal_dir, cs);
    for (Candidate& c : cs) c.hint += strategic_bonus(g, c, goal_dir);
    std::stable_sort(cs.begin(), cs.end(), [](const Candidate& a, const Candidate& b) {
        if (a.reserved != b.reserved) return a.reserved > b.reserved;
        return a.hint > b.hint;
    });

    // Always evaluate the small set of safe/utility actions, then the most promising attacks.
    size_t reserve_end = 0;
    while (reserve_end < cs.size() && cs[reserve_end].reserved) ++reserve_end;
    size_t limit = std::min<size_t>(cs.size(), 120);
    const double soft_budget = g.turn == 0 ? 120.0 : 10.0;
    for (size_t i = 0; i < limit; ++i) {
        if (i >= reserve_end && elapsed_ms(started) > soft_budget) break;
        Candidate& c = cs[i];
        Rollout r = rollout(g, c, false);
        c.primary = r.value + strategic_bonus(g, c, goal_dir);
        c.simulated = true;
    }
    for (Candidate& c : cs) c.final = c.simulated ? c.primary : c.hint - 1000;

    // Re-check the best plans against enemies that move out of telegraphs.
    std::vector<size_t> order;
    for (size_t i = 0; i < cs.size(); ++i) if (cs[i].simulated) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return cs[a].primary > cs[b].primary; });
    size_t second = std::min<size_t>(order.size(), 22);
    for (size_t k = 0; k < second; ++k) {
        if (elapsed_ms(started) > soft_budget + 3.0) break;
        Candidate& c = cs[order[k]];
        Rollout r = rollout(g, c, true);
        c.final = 0.75 * c.primary + 0.25 * (r.value + strategic_bonus(g, c, goal_dir));
    }
    size_t best = 0;
    for (size_t i = 1; i < cs.size(); ++i) if (cs[i].final > cs[best].final) best = i;
    if (const Value* mv = cs[best].act.find("move")) {
        int d = dir_from(mv->str_val);
        if (d >= 0) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || e.cell(nx, ny).t == MAGMA) {
                int safe = safe_move(e, g.me);
                return safe >= 0 ? player::move(safe) : player::idle();
            }
        }
    }
    return cs[best].act;
}
