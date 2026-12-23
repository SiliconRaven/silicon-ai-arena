// Elemental Chain Brawl — Champion Bot v10 (Gemini 4 Neon)
// Hybrid architecture: exact elem::Engine 3-turn rollout + dedicated charge->Surge/Spear 2-ply payoff +
// split lethal/poke adversarial threat model (pit-push, deep-magma, tornado steer/spawn, deep-water zap) +
// true reverse-Dijkstra potential fields + dynamic endgame phase switching + strict CPU budget guard.

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <iostream>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

constexpr double CPU_BUDGET_MS = 11.5;       // hard cutoff well below 30ms step budget
constexpr double FIRST_CPU_BUDGET_MS = 45.0; // generous on turn 0 (budget 1000ms)
constexpr float INF_F = 1e8f;

inline double process_cpu_ms() {
    timespec ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return ts.tv_sec * 1000.0 + ts.tv_nsec * 1e-6;
    }
    return 0.0;
}

inline double wall_ms() {
    using clk = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clk::now().time_since_epoch()).count();
}

struct Timer {
    double cpu0 = 0.0;
    double wall0 = 0.0;
    double cpu_limit = CPU_BUDGET_MS;
    double wall_limit = 26.0;

    void start(int turn) {
        cpu0 = process_cpu_ms();
        wall0 = wall_ms();
        cpu_limit = (turn == 0) ? FIRST_CPU_BUDGET_MS : CPU_BUDGET_MS;
        wall_limit = (turn == 0) ? 120.0 : 30.0;
    }
    bool expired() const {
        return (process_cpu_ms() - cpu0) >= cpu_limit || (wall_ms() - wall0) >= wall_limit;
    }
};

struct MapMeta {
    int pit_count = 0;
    int water_count = 0;
    int grass_count = 0;
    int tower_count = 0;
    std::array<int, EL_COUNT> el_base_val{};
    std::array<int, EL_COUNT> el_synergy_val{};
};

MapMeta analyze_map_meta(const Engine& e, const Player& me) {
    MapMeta m;
    for (const Cell& c : e.cells) {
        if (c.t == PIT) ++m.pit_count;
        else if (c.t == LAKE || c.puddle > 0) ++m.water_count;
        else if (c.t == GRASS) ++m.grass_count;
        else if (c.t == TOWER) ++m.tower_count;
    }
    m.el_base_val[BOLT] = 108;
    m.el_base_val[WATER] = 96 + (m.pit_count >= 12 ? 20 : 0) + (m.grass_count >= 40 ? 6 : 0) + (e.ring_layer >= 4 ? 14 : 0);
    m.el_base_val[WIND] = 78 + (m.pit_count >= 12 ? 34 : (m.pit_count > 0 ? 16 : 0)) + (e.tick >= 280 ? 22 : 0) + (e.ring_layer >= 4 ? 22 : 0);
    m.el_base_val[FIRE] = 92 + (m.grass_count >= 40 ? 14 : 0) + (m.tower_count >= 4 ? 8 : 0);
    m.el_base_val[ICE] = 80 + (m.water_count >= 25 ? 16 : 0);

    m.el_synergy_val = m.el_base_val;
    bool has_fire = me.energy(FIRE) >= 2;
    bool has_water = me.energy(WATER) >= 2;
    bool has_bolt = me.energy(BOLT) >= 2;
    bool has_wind = me.energy(WIND) >= 2;
    if (has_bolt) {
        m.el_synergy_val[WATER] += 22;
        m.el_synergy_val[ICE] += 8;
    }
    if (has_water) {
        m.el_synergy_val[BOLT] += 24;
        m.el_synergy_val[ICE] += 10;
    }
    if (has_fire) {
        m.el_synergy_val[ICE] += 14;
        m.el_synergy_val[WIND] += 10;
    }
    if (has_wind) {
        m.el_synergy_val[FIRE] += 12;
        m.el_synergy_val[BOLT] += 12;
    }
    return m;
}

struct WaterInfo {
    std::vector<int> comp_id;
    std::vector<int> comp_size;
    std::vector<int> comp_enemies;
    std::vector<int> comp_allies;
    std::vector<bool> comp_has_me;
    std::vector<std::vector<int>> comp_cells;
    std::vector<int> exit_steps;
};

WaterInfo analyze_water(const Engine& e, int me_seat) {
    const int ncells = static_cast<int>(e.cells.size());
    WaterInfo wi;
    wi.comp_id.assign(ncells, -1);
    wi.exit_steps.assign(ncells, 0);
    const int my_team = e.players[me_seat].team;

    std::vector<int> q;
    q.reserve(ncells);
    for (int i = 0; i < ncells; ++i) {
        int x = i % e.w, y = i / e.w;
        if (wi.comp_id[i] != -1 || !e.is_water(x, y)) continue;
        int cid = static_cast<int>(wi.comp_size.size());
        wi.comp_size.push_back(0);
        wi.comp_enemies.push_back(0);
        wi.comp_allies.push_back(0);
        wi.comp_has_me.push_back(false);
        wi.comp_cells.emplace_back();
        q.clear();
        q.push_back(i);
        wi.comp_id[i] = cid;
        for (size_t head = 0; head < q.size(); ++head) {
            int cur = q[head];
            wi.comp_cells[cid].push_back(cur);
            int cx = cur % e.w, cy = cur / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + DX[d], ny = cy + DY[d];
                if (!e.inside(nx, ny)) continue;
                int ni = e.idx(nx, ny);
                if (wi.comp_id[ni] == -1 && e.is_water(nx, ny)) {
                    wi.comp_id[ni] = cid;
                    q.push_back(ni);
                }
            }
        }
        wi.comp_size[cid] = static_cast<int>(wi.comp_cells[cid].size());
    }

    for (const Player& p : e.players) {
        if (!p.alive) continue;
        int cid = wi.comp_id[e.idx(p.x, p.y)];
        if (cid < 0) continue;
        if (p.seat == me_seat) wi.comp_has_me[cid] = true;
        else if (p.team == my_team) wi.comp_allies[cid] += 1;
        else wi.comp_enemies[cid] += 1;
    }

    std::vector<int> dist(ncells, 99);
    q.clear();
    for (int i = 0; i < ncells; ++i) {
        int x = i % e.w, y = i / e.w;
        if (e.passable(x, y) && !e.is_water(x, y) && e.cell(x, y).t != MAGMA) {
            dist[i] = 0;
            q.push_back(i);
        }
    }
    for (size_t head = 0; head < q.size(); ++head) {
        int cur = q[head];
        int cx = cur % e.w, cy = cur / e.w;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!e.inside(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (e.is_water(nx, ny) && dist[ni] > dist[cur] + 1) {
                dist[ni] = dist[cur] + 1;
                q.push_back(ni);
            }
        }
    }
    for (int i = 0; i < ncells; ++i)
        if (wi.comp_id[i] >= 0) wi.exit_steps[i] = dist[i];
    return wi;
}

bool clear_spear_line(const Engine& e, int x0, int y0, int tx, int ty, int ignore_seat = -1) {
    Shot s;
    s.x0 = x0;
    s.y0 = y0;
    s.x = tx;
    s.y = ty;
    int n = s.len();
    if (n <= 0) return false;
    for (int k = 1; k <= n; ++k) {
        auto [cx, cy] = s.at(k);
        if (e.stops_beam(cx, cy)) return false;
        if (k < n) {
            int p = e.player_at(cx, cy);
            if (p >= 0 && p != ignore_seat) return false;
        }
    }
    return true;
}

bool adjacent_to_pit(const Engine& e, int x, int y) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if ((dx || dy) && e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) return true;
    return false;
}

bool tornado_throws_into_pit(const Engine& e, int tx, int ty, const Player& v) {
    if (v.pit_safe > 1 || v.root > 1) return false;
    if (cheb(tx, ty, v.x, v.y) > e.R.tornado_radius) return false;
    int sx = v.x > tx ? 1 : (v.x < tx ? -1 : 0);
    int sy = v.y > ty ? 1 : (v.y < ty ? -1 : 0);
    if (sx != 0 || sy != 0) {
        auto is_free_pit = [&](int nx, int ny) { return e.inside(nx, ny) && e.cell(nx, ny).t == PIT; };
        auto is_free = [&](int nx, int ny) {
            return is_free_pit(nx, ny) || (e.passable(nx, ny) && e.player_at(nx, ny) < 0);
        };
        if (sx != 0 && sy != 0 && is_free(v.x + sx, v.y + sy)) return is_free_pit(v.x + sx, v.y + sy);
        if (sx != 0 && is_free(v.x + sx, v.y)) return is_free_pit(v.x + sx, v.y);
        if (sy != 0 && is_free(v.x, v.y + sy)) return is_free_pit(v.x, v.y + sy);
        return false;
    }
    for (int d = 0; d < 4; ++d) {
        int nx = v.x + DX[d], ny = v.y + DY[d];
        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) return true;
        if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) return false;
    }
    return false;
}

struct PushOutcome {
    int end_x = 0, end_y = 0;
    int pushed = 0;
    int impact_dmg = 0;
    bool fell_pit = false;
    bool into_magma = false;
    int magma_depth = 0; // cells deep into magma (1 = edge, 2+ = lethal trap!)
    bool into_fire = false;
};

PushOutcome sim_jet_push(const Engine& e, const Player& v, int d) {
    PushOutcome out;
    out.end_x = v.x;
    out.end_y = v.y;
    if (v.root > 1) return out;
    int cx = v.x, cy = v.y;
    bool blocked = false;
    for (int k = 0; k < e.R.jet_push; ++k) {
        int nx = cx + DX[d], ny = cy + DY[d];
        bool falls = e.inside(nx, ny) && e.cell(nx, ny).t == PIT && v.pit_safe <= 1;
        if (falls) {
            out.fell_pit = true;
            out.pushed++;
            break;
        }
        int occ = e.inside(nx, ny) ? e.player_at(nx, ny) : -1;
        if (!e.passable(nx, ny) || (occ >= 0 && occ != v.seat)) {
            blocked = !e.inside(nx, ny) || e.cell(nx, ny).t != PIT;
            break;
        }
        cx = nx;
        cy = ny;
        out.pushed++;
    }
    out.end_x = cx;
    out.end_y = cy;
    if (blocked) out.impact_dmg = (e.R.jet_push - out.pushed) * e.R.jet_impact;
    if (!out.fell_pit) {
        const Cell& c = e.cell(cx, cy);
        out.into_magma = (c.t == MAGMA);
        if (out.into_magma) out.magma_depth = std::max(1, e.ring_layer - e.layer_of(cx, cy));
        out.into_fire = (c.burn > 0);
    }
    return out;
}

PushOutcome sim_gust_push(const Engine& e, int px, int py, int power, const Player& v) {
    PushOutcome out;
    out.end_x = v.x;
    out.end_y = v.y;
    int r = e.R.gust_radius(power);
    int dist = cheb(px, py, v.x, v.y);
    if (dist == 0 || dist > r || v.root > 1) return out;
    int want = r + 1 - dist;
    int sx = v.x > px ? 1 : (v.x < px ? -1 : 0);
    int sy = v.y > py ? 1 : (v.y < py ? -1 : 0);
    int cx = v.x, cy = v.y;
    for (int k = 0; k < want; ++k) {
        int nx = cx + sx, ny = cy + sy;
        bool falls = e.inside(nx, ny) && e.cell(nx, ny).t == PIT && v.pit_safe <= 1;
        if (falls) {
            out.fell_pit = true;
            out.pushed++;
            break;
        }
        int occ = e.inside(nx, ny) ? e.player_at(nx, ny) : -1;
        if (!e.passable(nx, ny) || (occ >= 0 && occ != v.seat)) break;
        cx = nx;
        cy = ny;
        out.pushed++;
    }
    out.end_x = cx;
    out.end_y = cy;
    if (!out.fell_pit) {
        out.impact_dmg = (want - out.pushed) * e.R.gust_impact;
        const Cell& c = e.cell(cx, cy);
        out.into_magma = (c.t == MAGMA);
        if (out.into_magma) out.magma_depth = std::max(1, e.ring_layer - e.layer_of(cx, cy));
        out.into_fire = (c.burn > 0);
    }
    return out;
}

struct HazardMap {
    std::vector<float> cell_danger;
    std::vector<float> lethal_threat; // pit-push, tornado-pit, water-zap, surge, magma-push!
    std::vector<float> poke_threat;   // regular beam/freeze/spear pressure
    std::vector<int> burn_soon;
};

HazardMap compute_hazards(const Engine& e, int me_seat, const WaterInfo& wi) {
    const int ncells = static_cast<int>(e.cells.size());
    HazardMap hm;
    hm.cell_danger.assign(ncells, 0.0f);
    hm.lethal_threat.assign(ncells, 0.0f);
    hm.poke_threat.assign(ncells, 0.0f);
    hm.burn_soon.assign(ncells, 99);
    const Player& me = e.players[me_seat];
    const int my_team = me.team;

    Engine sim = e;
    std::vector<Value> idle_acts(sim.players.size(), ej::obj());
    for (int t = 0; t < 4 && !sim.finished; ++t) {
        int t_start = sim.tick;
        int t_end = sim.tick + sim.R.decision_ticks;
        for (const Shot& s : sim.shots) {
            if (s.skill == SK_STRIKE && s.t1 >= t_start && s.t1 < t_end + 4) {
                float wgt = (s.t1 <= t_start + 2) ? 50.0f : 25.0f;
                int si = sim.idx(s.x, s.y);
                hm.cell_danger[si] += wgt;
                hm.burn_soon[si] = std::min(hm.burn_soon[si], std::max(0, s.t1 - e.tick));
                if (sim.is_water(s.x, s.y)) {
                    for (int ci : sim.water_component(s.x, s.y)) {
                        hm.cell_danger[ci] += wgt * 1.3f;
                        hm.burn_soon[ci] = std::min(hm.burn_soon[ci], std::max(0, s.t1 - e.tick));
                    }
                }
            } else if (s.skill == SK_FIREBALL && s.t1 >= t_start && s.t1 < t_end + 3) {
                float wgt = (s.t1 <= t_start + 2) ? 30.0f : 15.0f;
                int si = sim.idx(s.x, s.y);
                hm.cell_danger[si] += wgt;
                hm.burn_soon[si] = std::min(hm.burn_soon[si], std::max(0, s.t1 - e.tick));
                for (int d = 0; d < 4; ++d) {
                    int nx = s.x + DX[d], ny = s.y + DY[d];
                    if (sim.inside(nx, ny)) hm.cell_danger[sim.idx(nx, ny)] += wgt * 0.35f;
                }
            } else if (s.skill == SK_ICEBALL && s.t1 >= t_start && s.t1 < t_end + 3) {
                float wgt = (s.t1 <= t_start + 2) ? 26.0f : 13.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = s.x + dx, ny = s.y + dy;
                        if (sim.inside(nx, ny))
                            hm.cell_danger[sim.idx(nx, ny)] += (dx == 0 && dy == 0) ? wgt : wgt * 0.55f;
                    }
            } else if (s.skill == SK_SPEAR) {
                int n = s.len();
                for (int k = s.pos + 1; k <= n; ++k) {
                    auto [cx, cy] = s.at(k);
                    if (sim.stops_beam(cx, cy)) break;
                    int ci = sim.idx(cx, cy);
                    hm.cell_danger[ci] += (t == 0) ? (float)s.dmg * 0.9f : 8.0f;
                    if (k == n && sim.is_water(cx, cy)) {
                        for (int wci : sim.water_component(cx, cy)) hm.cell_danger[wci] += (float)s.dmg * 0.8f;
                    }
                }
            }
        }
        for (const Tornado& tor : sim.tornadoes) {
            bool enemy_tor = (sim.players[tor.owner].team != my_team);
            bool steerable = enemy_tor && sim.players[tor.owner].alive &&
                             sim.players[tor.owner].energy(WIND) >= sim.R.steer_cost;
            float tw = (tor.kind == TK_STORM) ? 28.0f : (tor.kind == TK_FIRE ? 20.0f : 12.0f);
            float decay = (t == 0) ? 1.0f : (t == 1 ? 0.65f : 0.35f);
            int rad = (steerable && t <= 1) ? 2 : 1;
            for (int dy = -rad; dy <= rad; ++dy)
                for (int dx = -rad; dx <= rad; ++dx) {
                    int nx = tor.x + dx, ny = tor.y + dy;
                    if (!sim.inside(nx, ny) || !sim.passable(nx, ny)) continue;
                    int dd = std::max(std::abs(dx), std::abs(dy));
                    float factor = (dd <= 1) ? 1.0f : 0.55f;
                    hm.cell_danger[sim.idx(nx, ny)] += tw * decay * factor;
                    if (t <= 1 && me.pit_safe <= 2 && adjacent_to_pit(sim, nx, ny)) {
                        hm.cell_danger[sim.idx(nx, ny)] += (dd <= 1 ? 58.0f : 34.0f) * decay;
                    }
                }
        }

        sim.turn(idle_acts);
        float decay = (t == 0) ? 1.0f : (t == 1 ? 0.55f : (t == 2 ? 0.30f : 0.15f));
        for (int i = 0; i < ncells; ++i) {
            const Cell& c = sim.cells[i];
            if (c.t == MAGMA) {
                hm.cell_danger[i] += 38.0f * decay;
                hm.burn_soon[i] = std::min(hm.burn_soon[i], (t + 1) * 2);
            } else if (c.burn > 0) {
                hm.cell_danger[i] += 14.0f * decay;
                hm.burn_soon[i] = std::min(hm.burn_soon[i], (t + 1) * 2);
            }
        }
    }

    if (e.ring_layer <= e.last_ring_layer()) {
        int dt = e.ring_tick(e.ring_layer) - e.tick;
        if (dt <= 42) {
            float rw = (dt <= 8) ? 75.0f : (dt <= 22 ? 34.0f : 13.0f);
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x)
                    if (e.layer_of(x, y) <= e.ring_layer) hm.cell_danger[e.idx(x, y)] += rw;
        }
    }

    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            const Cell& c = e.cell(x, y);
            if (c.t != TOWER) continue;
            if (c.hp <= 30 || (c.burn > 0 && c.hp <= 20)) {
                float tw = (c.hp <= 14) ? 30.0f : 13.0f;
                int known_d = -1;
                if (c.burn > 0 && c.owner >= 0 && e.players[c.owner].alive) {
                    const Player& o = e.players[c.owner];
                    if (o.x != x || o.y != y) known_d = Engine::face_towards(o.x, o.y, x, y);
                } else if (c.hit_fx >= 0 && (c.hit_fx != x || c.hit_fy != y)) {
                    known_d = Engine::face_towards(c.hit_fx, c.hit_fy, x, y);
                }
                for (int d = 0; d < 4; ++d) {
                    if (known_d >= 0 && d != known_d && c.hp <= 10) continue;
                    float wgt = (d == known_d) ? tw : tw * 0.45f;
                    for (int k = 1; k <= e.R.tower_fall; ++k) {
                        int cx = x + DX[d] * k, cy = y + DY[d] * k;
                        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                        hm.cell_danger[e.idx(cx, cy)] += wgt;
                    }
                }
            }
        }
    }

    for (const Player& q : e.players) {
        if (!q.alive || q.team == my_team || q.stun > 1) continue;
        bool q_cast = (q.cd <= 1);
        int q_water = q.energy(WATER);
        int q_bolt = q.energy(BOLT);
        int q_wind = q.energy(WIND);
        int q_fire = q.energy(FIRE);
        int q_ice = q.energy(ICE);

        if (q_cast && q_water >= e.R.jet_cost) {
            bool is_surge = q.charging && q.charge >= e.R.spear_min;
            for (int d = 0; d < 4; ++d) {
                for (int k = 1; k <= e.R.jet_range; ++k) {
                    int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                    if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                    Player dummy = me;
                    dummy.x = cx;
                    dummy.y = cy;
                    PushOutcome po = sim_jet_push(e, dummy, d);
                    int ci = e.idx(cx, cy);
                    if (po.fell_pit) hm.lethal_threat[ci] += 65.0f;
                    if (po.into_magma) hm.lethal_threat[ci] += (po.magma_depth >= 2 ? 64.0f : 38.0f);
                    if (is_surge) hm.lethal_threat[ci] += (float)e.R.spear_damage(q.charge) + 18.0f;
                    hm.poke_threat[ci] += 6.0f + po.impact_dmg * 0.9f + (po.into_fire ? 8.0f : 0.0f);
                    if (is_surge && e.is_water(cx, cy)) {
                        int cid = wi.comp_id[ci];
                        if (cid >= 0 && wi.comp_id[e.idx(q.x, q.y)] != cid) {
                            for (int wci : wi.comp_cells[cid])
                                hm.lethal_threat[wci] += (float)e.R.spear_damage(q.charge) * 0.95f + 16.0f;
                        }
                    }
                    int occ = e.player_at(cx, cy);
                    if (occ >= 0 && occ != me_seat) break;
                }
            }
        }

        if (q_cast && q_wind >= 1) {
            int max_p = std::min(q_wind, e.R.gust_max);
            int max_r = e.R.gust_radius(max_p);
            for (int dy = -max_r; dy <= max_r; ++dy)
                for (int dx = -max_r; dx <= max_r; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int cx = q.x + dx, cy = q.y + dy;
                    if (!e.inside(cx, cy) || !e.passable(cx, cy)) continue;
                    Player dummy = me;
                    dummy.x = cx;
                    dummy.y = cy;
                    PushOutcome po = sim_gust_push(e, q.x, q.y, max_p, dummy);
                    int ci = e.idx(cx, cy);
                    if (po.fell_pit) hm.lethal_threat[ci] += 65.0f;
                    if (po.into_magma) hm.lethal_threat[ci] += (po.magma_depth >= 2 ? 62.0f : 36.0f);
                    hm.poke_threat[ci] += po.impact_dmg * 0.8f + (po.into_fire ? 6.0f : 0.0f);
                }
            if (q_wind >= e.R.cost[WIND] && me.pit_safe <= 1) {
                int r_tor = e.R.range[WIND] + 1;
                for (int dy = -r_tor; dy <= r_tor; ++dy)
                    for (int dx = -r_tor; dx <= r_tor; ++dx) {
                        int cx = q.x + dx, cy = q.y + dy;
                        if (!e.inside(cx, cy) || !e.passable(cx, cy) || !adjacent_to_pit(e, cx, cy)) continue;
                        hm.lethal_threat[e.idx(cx, cy)] += 36.0f;
                    }
            }
        }

        if (q_cast && q_fire >= e.R.flame_cost) {
            for (int d = 0; d < 4; ++d)
                for (int k = 1; k <= e.R.flame_range; ++k) {
                    int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                    if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                    hm.poke_threat[e.idx(cx, cy)] += 12.0f;
                }
        }

        if (q_bolt >= e.R.cost[BOLT] || (q.charging && q.charge >= e.R.spear_min)) {
            int zap_rng = (q.charging && q.charge >= e.R.spear_min)
                              ? std::max(e.R.range[BOLT], e.R.spear_range(q.charge))
                              : e.R.range[BOLT];
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            for (size_t cid = 0; cid < wi.comp_cells.size(); ++cid) {
                if ((int)cid == q_cid) continue;
                bool reachable = false;
                for (int ci : wi.comp_cells[cid])
                    if (cheb(q.x, q.y, ci % e.w, ci / e.w) <= zap_rng) {
                        reachable = true;
                        break;
                    }
                if (reachable) {
                    float zw = (q.charging && q.charge >= e.R.spear_min) ? 40.0f
                               : (q_bolt >= e.R.chain_cost ? 28.0f : 18.0f);
                    for (int ci : wi.comp_cells[cid]) hm.lethal_threat[ci] += zw;
                }
            }
        }
        // Instant undodgeable chain-lightning lethal range threat at low HP or when wet!
        if (q_cast && q_bolt >= e.R.chain_cost && (me.hp <= 28 || me.wet > 1)) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (e.inside(cx, cy) && cheb(q.x, q.y, cx, cy) <= e.R.chain_range) {
                        if (me.hp <= 26) hm.lethal_threat[e.idx(cx, cy)] += 34.0f;
                        else if (me.wet > 1) hm.poke_threat[e.idx(cx, cy)] += 22.0f;
                    }
                }
        }

        if (q_cast && q_ice >= 1) {
            // Check if any enemy has bolt/fire to combo off a freeze at low HP!
            bool combo_killer_near = false;
            if (me.hp <= 44) {
                for (const Player& r : e.players)
                    if (r.alive && r.team != my_team && cheb(me.x, me.y, r.x, r.y) <= 8 &&
                        (r.energy(BOLT) >= e.R.cost[BOLT] || r.energy(FIRE) >= e.R.cost[FIRE])) {
                        combo_killer_near = true;
                        break;
                    }
            }
            if (me.wet > 1 || combo_killer_near) {
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx) {
                        int cx = me.x + dx, cy = me.y + dy;
                        if (e.inside(cx, cy) && cheb(q.x, q.y, cx, cy) <= e.R.range[ICE]) {
                            if (me.wet > 1 && std::abs(dx) <= 1 && std::abs(dy) <= 1)
                                hm.poke_threat[e.idx(cx, cy)] += 12.0f;
                            if (combo_killer_near) hm.lethal_threat[e.idx(cx, cy)] += 16.0f;
                        }
                    }
            }
        }

        if (q.charging && q.charge >= e.R.spear_min && q_cast) {
            int sr = e.R.spear_range(q.charge);
            int spd = e.R.spear_speed(q.charge);
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (!e.inside(cx, cy) || !e.passable(cx, cy)) continue;
                    int dd = cheb(q.x, q.y, cx, cy);
                    if (dd > 0 && dd <= sr && clear_spear_line(e, q.x, q.y, cx, cy, me_seat)) {
                        if (dd <= spd) hm.lethal_threat[e.idx(cx, cy)] += (float)e.R.spear_damage(q.charge) * 0.9f;
                        else hm.poke_threat[e.idx(cx, cy)] += (float)e.R.spear_damage(q.charge) * 0.35f;
                    }
                }
        }
    }

    return hm;
}

std::vector<float> reverse_dijkstra(const Engine& e, const std::vector<std::pair<int, float>>& seeds,
                                    const HazardMap& hm) {
    const int ncells = static_cast<int>(e.cells.size());
    std::vector<float> dist(ncells, INF_F);
    if (seeds.empty()) return dist;
    using P = std::pair<float, int>;
    std::priority_queue<P, std::vector<P>, std::greater<P>> pq;
    for (auto [idx, init_c] : seeds) {
        if (init_c < dist[idx]) {
            dist[idx] = init_c;
            pq.push({init_c, idx});
        }
    }
    while (!pq.empty()) {
        auto [d, cur] = pq.top();
        pq.pop();
        if (d > dist[cur]) continue;
        int x = cur % e.w, y = cur / e.w;
        const Cell& c = e.cell(x, y);
        float enter_cost = e.is_water(c) ? 5.0f : 3.0f;
        if (c.t == MAGMA) enter_cost += 45.0f;
        else if (c.burn > 0) enter_cost += 12.0f;
        enter_cost += hm.cell_danger[cur] * 0.18f;

        for (int dir = 0; dir < 4; ++dir) {
            int nx = x + DX[dir], ny = y + DY[dir];
            if (!e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            float nd = d + enter_cost;
            if (nd < dist[ni]) {
                dist[ni] = nd;
                pq.push({nd, ni});
            }
        }
    }
    return dist;
}

struct PathFields {
    std::vector<float> to_orb;
    std::vector<float> to_safe_ring;
    std::vector<float> to_water;
    std::vector<float> to_source;
    std::vector<float> to_hunt;
    std::vector<float> from_me;
    std::vector<int> first_dir_me;
};

PathFields build_path_fields(const Engine& e, int me_seat, const MapMeta& meta, const HazardMap& hm) {
    PathFields pf;
    const Player& me = e.players[me_seat];
    const int my_team = me.team;
    const int ncells = static_cast<int>(e.cells.size());

    pf.from_me.assign(ncells, INF_F);
    pf.first_dir_me.assign(ncells, -1);
    {
        using P = std::pair<float, int>;
        std::priority_queue<P, std::vector<P>, std::greater<P>> pq;
        int start = e.idx(me.x, me.y);
        pf.from_me[start] = 0.0f;
        pq.push({0.0f, start});
        while (!pq.empty()) {
            auto [d, cur] = pq.top();
            pq.pop();
            if (d > pf.from_me[cur]) continue;
            int x = cur % e.w, y = cur / e.w;
            for (int dir = 0; dir < 4; ++dir) {
                int nx = x + DX[dir], ny = y + DY[dir];
                if (!e.passable(nx, ny)) continue;
                int ni = e.idx(nx, ny);
                if (cur == start) {
                    int occ = e.player_at(nx, ny);
                    if (occ >= 0 && occ != me_seat) continue;
                }
                const Cell& c = e.cell(nx, ny);
                float step = e.is_water(c) ? 5.0f : 3.0f;
                if (c.t == MAGMA) step += 45.0f;
                else if (c.burn > 0) step += 14.0f;
                step += hm.cell_danger[ni] * 0.25f + hm.lethal_threat[ni] * 0.22f + hm.poke_threat[ni] * 0.08f;
                float nd = d + step;
                if (nd < pf.from_me[ni]) {
                    pf.from_me[ni] = nd;
                    pf.first_dir_me[ni] = (cur == start) ? dir : pf.first_dir_me[cur];
                    pq.push({nd, ni});
                }
            }
        }
    }

    {
        int oi = e.idx(e.orb_x(), e.orb_y());
        std::vector<std::pair<int, float>> seeds;
        if (e.passable(e.orb_x(), e.orb_y())) seeds.push_back({oi, 0.0f});
        else {
            for (int d = 0; d < 4; ++d) {
                int nx = e.orb_x() + DX[d], ny = e.orb_y() + DY[d];
                if (e.passable(nx, ny)) seeds.push_back({e.idx(nx, ny), 3.0f});
            }
        }
        pf.to_orb = reverse_dijkstra(e, seeds, hm);
    }

    {
        int target_layer = std::min(e.ring_layer + 2, e.last_ring_layer() + 1);
        std::vector<std::pair<int, float>> seeds;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.passable(x, y) && e.cell(x, y).t != MAGMA && e.layer_of(x, y) >= target_layer)
                    seeds.push_back({e.idx(x, y), 0.0f});
        if (seeds.empty()) seeds.push_back({e.idx(e.orb_x(), e.orb_y()), 0.0f});
        pf.to_safe_ring = reverse_dijkstra(e, seeds, hm);
    }

    if (me.burning >= 5) {
        std::vector<std::pair<int, float>> seeds;
        for (int i = 0; i < ncells; ++i)
            if (e.is_water(i % e.w, i / e.w) && e.passable(i % e.w, i / e.w)) seeds.push_back({i, 0.0f});
        pf.to_water = reverse_dijkstra(e, seeds, hm);
    } else {
        pf.to_water.assign(ncells, INF_F);
    }

    {
        std::vector<std::pair<int, float>> seeds;
        bool need_burst_el = (me.energy(FIRE) < e.R.cost[FIRE] && me.energy(BOLT) < e.R.cost[BOLT]);
        int min_safe_layer = (e.tick >= 60) ? (e.ring_layer + 1) : e.ring_layer;
        for (int y = 0; y < e.h; ++y) {
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || e.cell(x, y).t == MAGMA) continue;
                int lay = e.layer_of(x, y);
                if (e.ring_layer <= e.last_ring_layer() && lay < min_safe_layer) continue;
                // Don't bait drawing fire from outer magma ring cells!
                bool only_magma_fire = true;
                for (int dy = -1; dy <= 1 && only_magma_fire; ++dy)
                    for (int dx = -1; dx <= 1 && only_magma_fire; ++dx)
                        if (e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == BRAZIER) only_magma_fire = false;
                float best_bias = 1e9f;
                for (int el = 0; el < EL_COUNT; ++el) {
                    if (!e.source_near(el, x, y)) continue;
                    if (el == FIRE && only_magma_fire && lay <= e.ring_layer + 2) continue;
                    int si = me.find_slot(el);
                    int ev = meta.el_synergy_val[el] + ((need_burst_el && (el == FIRE || el == BOLT)) ? 35 : 0);
                    if (si >= 0) {
                        if (me.slot_en[si] < 9) {
                            float bias = (float)me.slot_en[si] * 1.2f - (float)ev * 0.08f;
                            best_bias = std::min(best_bias, bias);
                        }
                    } else if (me.nslots < e.R.slot_cap) {
                        float bias = -(float)ev * 0.10f;
                        best_bias = std::min(best_bias, bias);
                    } else if (me.slot_en[me.nslots - 1] <= 4 &&
                               ev >= meta.el_synergy_val[me.slot_el[me.nslots - 1]] + 8) {
                        float bias = 4.0f - (float)ev * 0.06f;
                        best_bias = std::min(best_bias, bias);
                    }
                }
                if (best_bias < 1e8f) {
                    float safety_pen = hm.lethal_threat[e.idx(x, y)] * 0.45f + hm.poke_threat[e.idx(x, y)] * 0.18f + hm.cell_danger[e.idx(x, y)] * 0.35f;
                    if (e.tick >= 60 && lay <= e.ring_layer + 1) safety_pen += 16.0f;
                    for (const Player& q : e.players) {
                        if (!q.alive || q.team == my_team) continue;
                        int dq = cheb(x, y, q.x, q.y);
                        if (dq <= 4) {
                            float pen = (dq <= 2 ? 26.0f : 13.0f) * (me.hp < 60 ? 1.8f : 1.0f);
                            if (q.hp > me.hp + 15) pen *= 1.4f;
                            safety_pen += pen;
                        }
                    }
                    seeds.push_back({e.idx(x, y), std::max(0.0f, 14.0f + best_bias + safety_pen)});
                }
            }
        }
        pf.to_source = reverse_dijkstra(e, seeds, hm);
    }

    {
        std::vector<std::pair<int, float>> seeds;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == my_team) continue;
            float target_bias = 14.0f;
            if (q.hp <= 25) target_bias = 0.0f;
            else if (q.hp <= 48) target_bias = 4.0f;
            else if (q.hp <= 75) target_bias = 9.0f;
            if (e.R.team_count >= 4) {
                int others = 0;
                for (const Player& r : e.players)
                    if (r.alive && r.team != my_team && r.seat != q.seat && cheb(q.x, q.y, r.x, r.y) <= 4) ++others;
                if (others >= 2 && q.hp > 45) target_bias += others * 5.0f;
            }
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    int dd = std::max(std::abs(dx), std::abs(dy));
                    if (dd < 2 || dd > 3) continue;
                    int tx = q.x + dx, ty = q.y + dy;
                    if (!e.inside(tx, ty) || !e.passable(tx, ty) || e.cell(tx, ty).t == MAGMA) continue;
                    float extra = (dx == 0 || dy == 0) ? 0.0f : 1.5f;
                    seeds.push_back({e.idx(tx, ty), target_bias + extra});
                }
            }
        }
        pf.to_hunt = reverse_dijkstra(e, seeds, hm);
    }

    return pf;
}

Value sim_default_action(const Engine& sim, int seat) {
    const Player& p = sim.players[seat];
    if (!p.alive || p.stun > 1) return player::idle();
    bool can_move = (p.move_cd <= 1 && p.root <= 1);

    auto cell_bad = [&](int x, int y) -> float {
        const Cell& c = sim.cell(x, y);
        float b = 0.0f;
        if (c.t == MAGMA) b += 55.0f;
        if (c.burn > 0) b += 16.0f;
        for (const Shot& s : sim.shots) {
            if (s.skill == SK_STRIKE && s.t1 <= sim.tick + 6) {
                if (s.x == x && s.y == y) b += 42.0f;
                else if (sim.is_water(x, y) && sim.is_water(s.x, s.y) && cheb(x, y, s.x, s.y) <= 7) b += 34.0f;
            } else if (s.skill == SK_FIREBALL && s.t1 <= sim.tick + 4) {
                if (s.x == x && s.y == y) b += 28.0f;
                else if (std::abs(s.x - x) + std::abs(s.y - y) == 1) b += 8.0f;
            } else if (s.skill == SK_ICEBALL && s.t1 <= sim.tick + 4 && cheb(s.x, s.y, x, y) <= 1) {
                b += 22.0f;
            } else if (s.skill == SK_SPEAR && s.owner != seat) {
                int n = s.len();
                for (int k = s.pos + 1; k <= n; ++k) {
                    auto [sx, sy] = s.at(k);
                    if (sim.stops_beam(sx, sy)) break;
                    if (sx == x && sy == y) {
                        b += (float)s.dmg + 8.0f;
                        break;
                    }
                }
            }
        }
        for (const Tornado& tor : sim.tornadoes) {
            if (cheb(tor.x, tor.y, x, y) <= 1 && tor.next_move <= sim.tick + 3) {
                b += 18.0f;
                if (p.pit_safe <= 1 && adjacent_to_pit(sim, x, y)) b += 45.0f;
            }
        }
        if (sim.ring_layer <= sim.last_ring_layer() && sim.ring_tick(sim.ring_layer) - sim.tick <= 8 &&
            sim.layer_of(x, y) <= sim.ring_layer) {
            b += 45.0f;
        }
        return b;
    };

    float cur_bad = cell_bad(p.x, p.y);
    if (can_move && cur_bad >= 12.0f) {
        int best_d = -1;
        float best_b = cur_bad - 1.0f;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
            float nb = cell_bad(nx, ny) + (sim.is_water(nx, ny) ? 2.5f : 0.0f);
            if (nb < best_b) {
                best_b = nb;
                best_d = d;
            }
        }
        if (best_d >= 0) return player::move(best_d);
    }

    if (can_move && sim.orb_here && cheb(p.x, p.y, sim.orb_x(), sim.orb_y()) == 1) {
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (nx == sim.orb_x() && ny == sim.orb_y() && sim.passable(nx, ny) && sim.player_at(nx, ny) < 0 &&
                cell_bad(nx, ny) < 20.0f) {
                return player::move(d);
            }
        }
    }

    return player::idle();
}

// Dedicated 2-ply payoff ONLY for `charge()`: tests SURGE (`jet`) — instant, 0 flight time! —
// and (when `allow_spear` on step==0) guaranteed 1-tick/rooted/water `spear`!
Value sim_charge_payoff(const Engine& sim, int me_seat, bool allow_spear) {
    const Player& me = sim.players[me_seat];
    if (!me.alive || me.stun > 1 || me.cd > 1 || !me.charging || me.charge < sim.R.spear_min)
        return sim_default_action(sim, me_seat);

    const int my_team = me.team;
    const bool my_in_water = sim.is_water(me.x, me.y);
    const int volt = sim.R.spear_damage(me.charge);
    int best_sc = 0;
    Value best_act = sim_default_action(sim, me_seat);
    auto consider = [&](int sc, Value act) {
        if (sc > best_sc) {
            best_sc = sc;
            best_act = std::move(act);
        }
    };

    // 1. SURGE (instant, 0-tick un-dodgeable charged jet — safe on BOTH step 0 and step 1!)
    if (me.energy(WATER) >= sim.R.jet_cost) {
        for (int d = 0; d < 4; ++d) {
            bool touched_water = false;
            for (int k = 1; k <= sim.R.jet_range; ++k) {
                int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                if (!sim.inside(cx, cy) || sim.stops_beam(cx, cy)) break;
                if (!my_in_water && sim.is_water(cx, cy)) touched_water = true;
                int occ = sim.player_at(cx, cy);
                if (occ >= 0) {
                    const Player& v = sim.players[occ];
                    if (v.team != my_team) {
                        PushOutcome po = sim_jet_push(sim, v, d);
                        int dmg = sim.R.jet_damage + po.impact_dmg + volt + (po.fell_pit ? sim.R.pit_damage : 0);
                        int sc = dmg * 2 + 48 + (po.fell_pit ? 65 : 0);
                        if (v.hp <= dmg) sc += 140;
                        consider(sc, player::jet(d));
                    }
                    break;
                }
            }
            if (touched_water && !my_in_water) {
                for (const Player& q : sim.players) {
                    if (!q.alive || q.team == my_team || !sim.is_water(q.x, q.y)) continue;
                    if (cheb(me.x, me.y, q.x, q.y) <= 9) {
                        consider(volt * 2 + 52, player::jet(d));
                        break;
                    }
                }
            }
        }
    }

    // 2. SPEAR ONLY on step 0 (so it finishes flying!) and ONLY if guaranteed!
    if (allow_spear) {
        int rng = sim.R.spear_range(me.charge);
        int spd = sim.R.spear_speed(me.charge);
        for (const Player& q : sim.players) {
            if (!q.alive || q.team == my_team) continue;
            int d = cheb(me.x, me.y, q.x, q.y);
            bool guaranteed = (d <= spd) || (q.root >= 3) || (q.stun >= 2) || sim.is_water(q.x, q.y);
            if (guaranteed && d > 0 && d <= rng && clear_spear_line(sim, me.x, me.y, q.x, q.y, me_seat)) {
                if (!(sim.is_water(q.x, q.y) && my_in_water)) {
                    int sc = volt * 2 + (q.wet > 1 || sim.is_water(q.x, q.y) ? 35 : 0);
                    if (q.hp <= volt) sc += 120;
                    consider(sc, player::spear(q.x, q.y));
                }
            }
        }
    }

    return best_act;
}

Value enemy_best_threat_against_me(const Engine& e, int q_seat, int me_seat, const WaterInfo& wi) {
    const Player& q = e.players[q_seat];
    const Player& me = e.players[me_seat];
    if (!q.alive || q.stun > 1) return player::idle();

    int best_score = 0;
    Value best_act = sim_default_action(e, q_seat);
    auto consider = [&](int sc, Value act) {
        if (sc > best_score) {
            best_score = sc;
            best_act = std::move(act);
        }
    };

    // 0. Enemy tornado STEER (IGNORES q.cd!)
    if (q.energy(WIND) >= e.R.steer_cost) {
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner != q_seat) continue;
            if (cheb(tor.x, tor.y, me.x, me.y) <= 3 && tor.next_move <= e.tick + 2) {
                for (int d = 0; d < 4; ++d) {
                    int nx = tor.x + DX[d], ny = tor.y + DY[d];
                    if (!e.passable(nx, ny)) continue;
                    if (cheb(nx, ny, me.x, me.y) <= e.R.tornado_radius) {
                        int sc = (tor.kind == TK_STORM ? 32 : (tor.kind == TK_FIRE ? 22 : 14));
                        if (tornado_throws_into_pit(e, nx, ny, me)) sc += 80;
                        consider(sc, player::steer(d));
                    }
                }
            }
            break;
        }
    }

    if (q.cd > 1) return best_act;
    int dist = cheb(q.x, q.y, me.x, me.y);

    if (q.energy(WATER) >= e.R.jet_cost && (q.x == me.x || q.y == me.y) && dist > 0 && dist <= e.R.jet_range) {
        int d = Engine::face_towards(q.x, q.y, me.x, me.y);
        bool clear = true;
        for (int k = 1; k < dist; ++k) {
            int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
            if (e.stops_beam(cx, cy) || e.player_at(cx, cy) >= 0) {
                clear = false;
                break;
            }
        }
        if (clear) {
            PushOutcome po = sim_jet_push(e, me, d);
            int sc = e.R.jet_damage + po.impact_dmg + (po.fell_pit ? 72 : 0) + (po.into_magma ? 30 : 0);
            if (q.charging && q.charge >= e.R.spear_min) sc += e.R.spear_damage(q.charge) + 30;
            consider(sc, player::jet(d));
        }
    }

    if (q.energy(WATER) >= e.R.jet_cost && q.charging && q.charge >= e.R.spear_min) {
        int my_cid = wi.comp_id[e.idx(me.x, me.y)];
        int q_cid = wi.comp_id[e.idx(q.x, q.y)];
        if (my_cid >= 0 && my_cid != q_cid) {
            for (int d = 0; d < 4; ++d) {
                for (int k = 1; k <= e.R.jet_range; ++k) {
                    int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                    if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                    if (wi.comp_id[e.idx(cx, cy)] == my_cid) {
                        consider(e.R.spear_damage(q.charge) + 32, player::jet(d));
                        break;
                    }
                    if (e.player_at(cx, cy) >= 0) break;
                }
            }
        }
    }

    if (q.energy(WIND) >= 1 && dist <= e.R.gust_radius(std::min(q.energy(WIND), e.R.gust_max))) {
        int pwr = std::min(q.energy(WIND), e.R.gust_max);
        PushOutcome po = sim_gust_push(e, q.x, q.y, pwr, me);
        int sc = po.impact_dmg + (po.fell_pit ? 72 : 0) + (po.into_magma ? 30 : 0);
        if (sc > 0) consider(sc, player::gust(pwr));
    }

    if (q.energy(WIND) >= e.R.cost[WIND] && dist <= e.R.range[WIND] + 1 && me.pit_safe <= 1 && me.root <= 1) {
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                int tx = me.x + dx, ty = me.y + dy;
                if (!e.inside(tx, ty) || !e.passable(tx, ty)) continue;
                if (cheb(q.x, q.y, tx, ty) > e.R.range[WIND] || cheb(q.x, q.y, tx, ty) <= 1) continue;
                if (tornado_throws_into_pit(e, tx, ty, me)) consider(76, player::tornado(tx, ty));
            }
    }

    if (q.energy(BOLT) >= e.R.chain_cost && dist <= e.R.chain_range) {
        int my_cid = wi.comp_id[e.idx(me.x, me.y)];
        int q_cid = wi.comp_id[e.idx(q.x, q.y)];
        if (my_cid < 0 || my_cid != q_cid) {
            int sc = e.R.chain_damage + ((me.wet > 1 || my_cid >= 0) ? 24 : 0);
            consider(sc, player::chain(me_seat));
        }
    }

    if (q.charging && q.charge >= e.R.spear_min && dist <= e.R.spear_range(q.charge) &&
        clear_spear_line(e, q.x, q.y, me.x, me.y, me_seat)) {
        consider(e.R.spear_damage(q.charge) + (me.wet > 1 ? 20 : 0), player::spear(me.x, me.y));
    }

    if (q.energy(FIRE) >= e.R.flame_cost && (q.x == me.x || q.y == me.y) && dist <= e.R.flame_range) {
        int d = Engine::face_towards(q.x, q.y, me.x, me.y);
        bool clear = true;
        for (int k = 1; k < dist; ++k) {
            if (e.stops_beam(q.x + DX[d] * k, q.y + DY[d] * k)) {
                clear = false;
                break;
            }
        }
        if (clear) consider(18, player::flame(d));
    }

    if (q.energy(ICE) >= 1 && dist <= e.R.range[ICE] && me.root <= 1) {
        int sc = (me.wet > 1 || e.is_water(me.x, me.y)) ? 24 : 13;
        consider(sc, player::freeze(me.x, me.y, 1));
    }

    if (q.energy(BOLT) >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) {
        int my_cid = wi.comp_id[e.idx(me.x, me.y)];
        int q_cid = wi.comp_id[e.idx(q.x, q.y)];
        if (my_cid >= 0 && my_cid != q_cid) consider(40, player::strike(me.x, me.y));
        else if (me.root > 4 || me.stun > 2) consider(32, player::strike(me.x, me.y));
    }

    if (q.energy(FIRE) >= e.R.cost[FIRE] && dist <= e.R.range[FIRE]) {
        consider(dist <= 3 ? 22 : 11, player::fireball(me.x, me.y));
    }

    return best_act;
}

bool has_live_spear_target(const Engine& sim, const Player& p) {
    if (!p.charging || p.charge < 1) return false;
    int ch = std::max(p.charge, sim.R.spear_min);
    int sr = sim.R.spear_range(ch);
    bool can_surge = (p.energy(WATER) >= sim.R.jet_cost);
    for (const Player& q : sim.players) {
        if (!q.alive || q.team == p.team) continue;
        int d = cheb(p.x, p.y, q.x, q.y);
        if (d <= sr + 1 && clear_spear_line(sim, p.x, p.y, q.x, q.y, p.seat)) return true;
        if (can_surge && (p.x == q.x || p.y == q.y) && d <= sim.R.jet_range + 1) return true;
        if (sim.is_water(q.x, q.y) && !sim.is_water(p.x, p.y) && d <= sr + 4) return true;
    }
    return false;
}

struct Candidate {
    Value act;
    float prio = 0.0f;
    int kind = 0; // 0=idle, 1=move, 2=draw, 3=charge, 4=steer, 5=cast
    int tag_x = -1, tag_y = -1;
    int tag_extra = 0;
};

double eval_state(const Engine& init, const Engine& sim, int me_seat, const MapMeta& meta,
                  const HazardMap& init_hm, const PathFields& pf, const WaterInfo& init_wi,
                  bool is_adv = false, double off_disc = 1.0) {
    const Player& m0 = init.players[me_seat];
    const Player& m1 = sim.players[me_seat];
    const int my_team = m0.team;
    const int n_teams = init.R.team_count;
    int alive_teams_now = 0;
    for (int t = 0; t < n_teams; ++t)
        if (init.team_out[static_cast<size_t>(t)] < 0) ++alive_teams_now;
    const double kill_mult = (35.0 * n_teams / std::max(1, n_teams - 1)) / 40.0;
    const double place_mult = (100.0 / std::max(1, n_teams - 1)) / 33.3;
    // Dynamically transition into undefeated Duel Killer Mode whenever <= 2 teams remain!
    const bool is_duel = (alive_teams_now <= 2);
    const bool is_big_ffa = (alive_teams_now >= 5);

    if (sim.finished) {
        auto rk = sim.ranking();
        int my_rank = n_teams;
        for (size_t i = 0; i < rk.size(); ++i)
            if (rk[i] == my_team) {
                my_rank = (int)i + 1;
                break;
            }
        double score_pts = 100.0 * (n_teams - my_rank) / std::max(1, n_teams - 1) +
                           35.0 * (m1.kills - m0.kills) * n_teams / std::max(1, n_teams - 1);
        if (my_rank == 1) return (220000.0 + score_pts * 500.0) * off_disc + m1.hp * 20.0;
        return -55000.0 + score_pts * 300.0;
    }

    if (!m1.alive) {
        double death_pen = is_adv ? -82000.0 : -68000.0;
        return death_pen + (m1.kills - m0.kills) * 5200.0 * kill_mult * off_disc + (m1.dealt - m0.dealt) * 16.0;
    }

    double sc = 0.0;

    // 1. Kills secured!
    int dkills = m1.kills - m0.kills;
    if (dkills > 0) sc += dkills * 4900.0 * kill_mult * off_disc;

    // 2. Self HP (non-linear survival + burning projection)
    auto eff_hp = [&](const Player& p) -> double { return std::max(0.0, (double)p.hp - p.burning * 0.72); };
    auto hp_value = [&](double h) -> double {
        double v = h * 19.0;
        if (h < 68.0) v -= (68.0 - h) * 11.0;
        if (h < 40.0) v -= (40.0 - h) * 24.0;
        if (h < 22.0) v -= (22.0 - h) * 42.0;
        return v;
    };
    sc += (hp_value(eff_hp(m1)) - hp_value(eff_hp(m0))) * (0.85 + 0.25 * place_mult);

    int self_taken = m1.taken - m0.taken;
    if (self_taken > 0) sc -= self_taken * 8.0;
    if (m1.self_dmg > m0.self_dmg) sc -= (m1.self_dmg - m0.self_dmg) * 10.0;

    if (m1.stun > 0) sc -= m1.stun * 62.0;
    if (m1.root > 0) sc -= m1.root * 28.0;
    if (m1.burning > 0 && m0.burning == 0) sc -= 130.0;
    if (m1.burning == 0 && m0.burning >= 6) sc += m0.burning * 9.5;

    bool enemy_bolt_near = false, enemy_ice_near = false;
    int alive_enemies = 0;
    int near_enemies = 0;
    int closest_enemy_d = 99;
    for (const Player& q : sim.players) {
        if (!q.alive || q.team == my_team) continue;
        ++alive_enemies;
        int d = cheb(m1.x, m1.y, q.x, q.y);
        closest_enemy_d = std::min(closest_enemy_d, d);
        if (d <= 4) ++near_enemies;
        if (d <= 8 && (q.energy(BOLT) >= 4 || q.charging)) enemy_bolt_near = true;
        if (d <= 6 && q.energy(ICE) >= 1) enemy_ice_near = true;
    }
    if (m1.wet > 0 && (enemy_bolt_near || enemy_ice_near)) {
        sc -= (m1.hp <= 50 ? 70.0 : 34.0);
    }

    // 3. Enemy damage, focus, status, teammate protection
    for (size_t i = 0; i < sim.players.size(); ++i) {
        const Player& p0 = init.players[i];
        const Player& p1 = sim.players[i];
        if ((int)i == me_seat) continue;
        if (p0.team == my_team) {
            if (p0.alive && !p1.alive) sc -= 9500.0;
            else if (p1.alive) {
                int td = p0.hp - p1.hp;
                if (td > 0) sc -= td * 26.0;
                if (p1.stun > p0.stun) sc -= (p1.stun - p0.stun) * 35.0;
                if (p1.root > p0.root) sc -= (p1.root - p0.root) * 18.0;
            }
            continue;
        }
        if (!p0.alive) continue;

        int dhp = p0.hp - p1.hp;
        if (dhp > 0) {
            double focus = (p1.hp <= 15) ? 2.7 : (p1.hp <= 25 ? 2.2 : (p1.hp <= 45 ? 1.65 : 1.0));
            double w = is_duel ? 22.0 : 12.0;
            sc += dhp * w * focus * 0.45 * off_disc;
        }
        if (p1.alive && p1.last_enemy == me_seat && sim.tick - p1.last_enemy_tick <= init.R.credit_window) {
            bool stole_credit = (p0.last_enemy != me_seat);
            if (p1.hp <= 22) sc += (stole_credit ? 310.0 : 230.0) * kill_mult;
            else if (p1.hp <= 45) sc += 82.0 * kill_mult;
            if (p1.burning > 0 || sim.cell(p1.x, p1.y).t == MAGMA) sc += 105.0 * kill_mult;
        }
        if (p1.alive) {
            if (p1.stun > p0.stun) sc += (p1.stun - p0.stun) * (is_duel ? 55.0 : 42.0) * off_disc;
            // Balanced root valuation: lethal in Duel/1v1, disciplined in FFA crossfire!
            if (p1.root > p0.root) {
                int new_root = p1.root - p0.root;
                const Cell& qc = sim.cell(p1.x, p1.y);
                bool ring_trap = (sim.ring_layer <= sim.last_ring_layer() &&
                                  sim.ring_tick(sim.ring_layer) - sim.tick <= p1.root &&
                                  sim.layer_of(p1.x, p1.y) <= sim.ring_layer);
                bool shot_trap = false;
                for (const Shot& s : sim.shots)
                    if ((s.skill == SK_STRIKE || s.skill == SK_FIREBALL) && s.x == p1.x && s.y == p1.y &&
                        s.t1 <= sim.tick + p1.root)
                        shot_trap = true;
                bool orb_deny = (sim.orb_here || sim.orb_next - sim.tick <= 10) &&
                                cheb(p1.x, p1.y, sim.orb_x(), sim.orb_y()) >= 1 &&
                                cheb(p1.x, p1.y, sim.orb_x(), sim.orb_y()) <= 2;

                int dist_p1 = cheb(m1.x, m1.y, p1.x, p1.y);
                // Real burst follow-up ONLY (FIRE or BOLT in range — NEVER Water/Jet, since rooted enemies can't be pushed!)
                bool can_burst_p1 = (m1.energy(FIRE) >= init.R.cost[FIRE] && dist_p1 <= init.R.range[FIRE]) ||
                                    (m1.energy(BOLT) >= init.R.cost[BOLT] && dist_p1 <= init.R.range[BOLT]) ||
                                    (m1.energy(FIRE) >= init.R.flame_cost * 2 && dist_p1 <= init.R.flame_range);

                if (qc.t == MAGMA || qc.burn > 0 || ring_trap || shot_trap) {
                    sc += new_root * 28.0;
                } else if (orb_deny && p0.root <= 1) {
                    sc += new_root * 12.0;
                } else if (p0.root <= 1 && can_burst_p1) {
                    if (is_duel) {
                        sc += new_root * 9.5;
                    } else if (near_enemies <= 1 && m1.hp >= 48) {
                        double rw = (is_big_ffa && alive_enemies >= 5) ? 3.5 : 7.0;
                        sc += new_root * rw;
                    }
                } else if (p0.root > 1) {
                    sc += new_root * 0.5;
                }
            }
            if (p1.burning > p0.burning && p1.burn_owner == me_seat)
                sc += (p1.burning - p0.burning) * (is_duel ? 13.5 : 9.5) * off_disc;
            if (p1.wet > p0.wet && (m1.energy(BOLT) >= 4 || m1.energy(ICE) >= 1)) sc += 56.0;
            if (p0.charging && !p1.charging && p0.charge >= 2) sc += p0.charge * 18.0;
            if (p0.chan_el >= 0 && p1.chan_el < 0 && p1.energy(p0.chan_el) < init.R.energy_cap) sc += 26.0;
        }
    }

    int my_dealt = m1.dealt - m0.dealt;
    if (my_dealt > 0) sc += my_dealt * (is_duel ? 27.0 : 19.5) * (0.8 + 0.2 * kill_mult) * off_disc;

    // 4. Energy & Synergy-Aware Slots & Safe Charge
    auto energy_score = [&](const Player& p) -> double {
        double es = 0.0;
        for (int i = 0; i < p.nslots; ++i) {
            int el = p.slot_el[i];
            int en = p.slot_en[i];
            double mult = meta.el_synergy_val[el] / 100.0;
            double u = std::min(en, 6) * 14.0 + std::max(0, en - 6) * 8.0;
            es += u * mult;
        }
        return es;
    };
    sc += (energy_score(m1) - energy_score(m0)) * 0.90;

    if (m1.charging && m1.charge > 0) {
        if (has_live_spear_target(sim, m1)) {
            double cm = (m1.energy(WATER) >= init.R.jet_cost) ? 21.5 : 17.5;
            sc += std::min(m1.charge, 6) * cm;
        } else {
            sc += std::min(m1.charge, 4) * 2.0;
        }
    }
    if (m0.charging && m0.charge > 0 && has_live_spear_target(init, m0)) {
        double cm0 = (m0.energy(WATER) >= init.R.jet_cost) ? 19.0 : 15.0;
        sc -= std::min(m0.charge, 6) * cm0;
    }

    int total_en = 0, max_en = 0;
    for (int i = 0; i < m1.nslots; ++i) {
        total_en += m1.slot_en[i];
        max_en = std::max(max_en, m1.slot_en[i]);
    }
    if (m1.chan_el >= 0 && max_en >= 2) {
        if (closest_enemy_d <= 4) sc -= (m1.hp < 58 ? 130.0 : 52.0);
        else if (closest_enemy_d <= 6 && m1.hp <= 36) sc -= 85.0; // don't sit still drawing at critical HP in freeze/strike range!
        if (sim.is_water(m1.x, m1.y) && enemy_bolt_near) sc -= 160.0;
    }

    if (init.orb_here && !sim.orb_here && m1.hp > m0.hp) sc += 440.0;
    if (init.orb_here && !sim.orb_here && m1.hp <= m0.hp) {
        for (const Player& q : sim.players)
            if (q.alive && q.team != my_team && q.hp > init.players[q.seat].hp) {
                sc -= is_duel ? 500.0 : 165.0;
                break;
            }
    }

    for (const Tornado& tor : sim.tornadoes) {
        if (tor.owner != me_seat) continue;
        int rem = tor.end - sim.tick;
        double tv = std::min(rem, 45) * 1.4;
        if (tor.kind == TK_FIRE) tv *= 1.5;
        else if (tor.kind == TK_STORM) tv *= 2.1;
        else if (tor.kind == TK_WATER && m1.energy(BOLT) >= 4) tv *= 1.3;
        int min_ed = 99;
        for (const Player& q : sim.players)
            if (q.alive && q.team != my_team) min_ed = std::min(min_ed, cheb(tor.x, tor.y, q.x, q.y));
        if (min_ed <= 2) tv += 95.0;
        else if (min_ed <= 4) tv += 45.0;
        if (cheb(tor.x, tor.y, m1.x, m1.y) <= 1) tv -= 130.0;
        sc += tv;
    }

    // 5. End-position safety (computed FRESH from `sim` — ZERO stale double-counting!)
    int m0_idx = init.idx(m0.x, m0.y);
    int m1_idx = sim.idx(m1.x, m1.y);
    const Cell& mc = sim.cell(m1.x, m1.y);
    if (mc.t == MAGMA) sc -= 380.0;
    else if (mc.burn > 0) sc -= 65.0; // burn damage during rollout is already in m1.hp; mild penalty for ending on fire!

    // Fresh remaining hazards at sim.tick (shots still in flight + active tornadoes!)
    double fresh_danger = 0.0;
    for (const Shot& s : sim.shots) {
        if (s.skill == SK_STRIKE) {
            if (s.x == m1.x && s.y == m1.y) fresh_danger += 42.0;
            else if (sim.is_water(m1.x, m1.y) && sim.is_water(s.x, s.y) && cheb(m1.x, m1.y, s.x, s.y) <= 6)
                fresh_danger += 48.0;
        } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, m1.x, m1.y) <= 1) {
            fresh_danger += (s.x == m1.x && s.y == m1.y) ? 26.0 : 8.0;
        } else if (s.skill == SK_ICEBALL && cheb(s.x, s.y, m1.x, m1.y) <= 1) {
            fresh_danger += 22.0;
        } else if (s.skill == SK_SPEAR && s.owner != me_seat) {
            int n = s.len();
            for (int k = s.pos + 1; k <= n; ++k) {
                auto [sx, sy] = s.at(k);
                if (sim.stops_beam(sx, sy)) break;
                if (sx == m1.x && sy == m1.y) {
                    fresh_danger += s.dmg;
                    break;
                }
            }
        }
    }
    for (const Tornado& tor : sim.tornadoes) {
        int td = cheb(tor.x, tor.y, m1.x, m1.y);
        bool steerable = (sim.players[tor.owner].team != my_team && sim.players[tor.owner].alive &&
                          sim.players[tor.owner].energy(WIND) >= sim.R.steer_cost);
        if (td <= 1) {
            fresh_danger += (tor.kind == TK_STORM ? 32.0 : (tor.kind == TK_FIRE ? 22.0 : 12.0));
            if (m1.pit_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) fresh_danger += 70.0;
        } else if (td == 2 && steerable && m1.pit_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) {
            fresh_danger += 42.0;
        }
    }
    sc -= fresh_danger * 2.2;

    // Count safe passable escape tiles (only penalize true dead-ends!)
    int safe_exits = 0;
    for (int d = 0; d < 4; ++d) {
        int nx = m1.x + DX[d], ny = m1.y + DY[d];
        if (!sim.passable(nx, ny)) continue;
        const Cell& nc = sim.cell(nx, ny);
        if (nc.t == MAGMA || nc.burn > 0) continue;
        int occ = sim.player_at(nx, ny);
        if (occ >= 0 && occ != me_seat) continue;
        ++safe_exits;
    }
    if (safe_exits == 0 && closest_enemy_d <= 5) sc -= 115.0;

    int my_layer = sim.layer_of(m1.x, m1.y);
    if (sim.ring_layer <= sim.last_ring_layer()) {
        int dt = sim.ring_tick(sim.ring_layer) - sim.tick;
        float d0 = pf.to_safe_ring[m0_idx], d1 = pf.to_safe_ring[m1_idx];
        bool far_outside = (d0 < INF_F * 0.5f && d0 + 18.0f >= (float)dt);
        if (my_layer <= sim.ring_layer) {
            if (dt <= 14) sc -= 340.0;
            else if (dt <= 32) sc -= 145.0;
            else if (dt <= 50) sc -= 48.0;
        } else if (my_layer == sim.ring_layer + 1 && dt <= 14) {
            sc -= 26.0;
        }
        // Smooth shortest-path pull inward (never blocks temporary detours around pits/pylons!)
        if ((my_layer <= sim.ring_layer && (dt <= 60 || far_outside)) ||
            (my_layer == sim.ring_layer + 1 && (dt <= 45 || far_outside))) {
            if (d0 < INF_F * 0.5f && d1 < INF_F * 0.5f) {
                double rw = (dt <= 24 || far_outside) ? 32.0 : 14.0;
                sc += (d0 - d1) * rw;
            }
        }
    }
    sc += std::min(my_layer, 6) * (sim.tick >= 160 ? 9.0 : 3.5);

    // Split threat penalties: ALWAYS respect lethal threats (pit-push, zap, surge, deep-water); keep poke light!
    double lethal_w = is_adv ? 1.35 : (m1.hp <= 52 ? 3.2 : 2.5);
    double poke_w = is_adv ? 0.20 : (m1.hp <= 45 ? 1.4 : 0.85);
    if (sim.is_water(m1.x, m1.y)) {
        sc -= 16.0;
        if (enemy_bolt_near) {
            bool deep_water = (init_wi.exit_steps[m1_idx] >= 2);
            if (deep_water) sc -= (m1.hp <= 48 ? 340.0 : 185.0); // 2+ steps deep in water = UN-DODGEABLE 40-dmg strike!
            else sc -= (m1.hp <= 48 ? 155.0 : 58.0);
        }
        sc -= init_hm.lethal_threat[m1_idx] * (lethal_w * 1.15) + init_hm.poke_threat[m1_idx] * poke_w;
    } else {
        sc -= init_hm.lethal_threat[m1_idx] * lethal_w + init_hm.poke_threat[m1_idx] * poke_w;
    }

    if (m1.pit_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) {
        if (closest_enemy_d <= 5) sc -= (m1.hp <= 60 ? 85.0 : 45.0);
        for (const Tornado& tor : sim.tornadoes)
            if (cheb(tor.x, tor.y, m1.x, m1.y) <= 3) sc -= 120.0;
    }

    if (!is_duel && near_enemies >= 2) {
        double crowd_pen = (is_big_ffa && alive_enemies >= 4) ? 115.0 : (m1.hp < 68 ? 105.0 : 50.0);
        sc -= (near_enemies - 1) * crowd_pen;
    }

    // Bonus for pushing an enemy OFF the center orb right before it spawns!
    if (sim.orb_here || (sim.orb_next - sim.tick <= 14)) {
        for (size_t i = 0; i < sim.players.size(); ++i) {
            const Player& p0 = init.players[i];
            const Player& p1 = sim.players[i];
            if (p0.alive && p0.team != my_team && p0.x == init.orb_x() && p0.y == init.orb_y() &&
                p1.alive && (p1.x != sim.orb_x() || p1.y != sim.orb_y())) {
                sc += is_duel ? 160.0 : 75.0;
            }
        }
    }

    // 6. True Dijkstra Strategic Gradients
    int orb_dt = sim.orb_here ? 0 : std::max(0, sim.orb_next - sim.tick);
    if (sim.orb_here || orb_dt <= 42) {
        float od0 = pf.to_orb[m0_idx], od1 = pf.to_orb[m1_idx];
        if (od0 < INF_F * 0.5f && od1 < INF_F * 0.5f) {
            double orb_w = is_duel ? 18.0 : (is_big_ffa && alive_enemies >= 5 ? 6.5 : 10.0);
            if (m1.hp < 95) orb_w *= 1.35;
            if (m1.hp < 58) orb_w *= 1.3;
            if (!sim.orb_here) orb_w *= std::max(0.32, 1.0 - orb_dt / 48.0);
            sc += (od0 - od1) * orb_w;
            if (m1.x == sim.orb_x() && m1.y == sim.orb_y() && orb_dt <= 14) sc += is_duel ? 115.0 : 70.0;
        }
    }

    if (m1.burning >= 6) {
        float wd0 = pf.to_water[m0_idx], wd1 = pf.to_water[m1_idx];
        if (wd0 < INF_F * 0.5f && wd1 < INF_F * 0.5f && wd0 <= 25.0f) sc += (wd0 - wd1) * 14.5;
    }

    bool no_burst_el = (m1.energy(FIRE) < init.R.cost[FIRE] && m1.energy(BOLT) < init.R.cost[BOLT]);
    bool low_primary_dmg = ((m1.find_slot(FIRE) >= 0 && m1.energy(FIRE) < init.R.cost[FIRE]) ||
                            (m1.find_slot(BOLT) >= 0 && m1.energy(BOLT) < init.R.cost[BOLT]));
    if (total_en < 12 || max_en < 5 || m1.nslots < init.R.slot_cap || low_primary_dmg || no_burst_el) {
        float sd0 = pf.to_source[m0_idx], sd1 = pf.to_source[m1_idx];
        if (sd0 < INF_F * 0.5f && sd1 < INF_F * 0.5f) {
            double sw = (max_en < 4) ? 10.5 : (no_burst_el ? 9.5 : (total_en < 10 ? 6.0 : (low_primary_dmg ? 4.8 : 3.2)));
            sc += (sd0 - sd1) * sw;
        }
    }

    if (alive_enemies > 0 && max_en >= 4) {
        float hd0 = pf.to_hunt[m0_idx], hd1 = pf.to_hunt[m1_idx];
        if (hd0 < INF_F * 0.5f && hd1 < INF_F * 0.5f) {
            if (is_duel || m1.hp >= 62) {
                double hw = is_duel ? 6.5 : (is_big_ffa && alive_enemies >= 5 ? 2.8 : 4.5);
                sc += (hd0 - hd1) * hw;
            } else if (closest_enemy_d < 5) {
                sc -= (5 - closest_enemy_d) * 20.0;
            }
        }
    }

    return sc;
}

std::vector<Candidate> generate_candidates(const Engine& e, int me_seat, const MapMeta& meta,
                                           const HazardMap& hm, const PathFields& pf, const WaterInfo& wi,
                                           const std::vector<Value>& opp_base) {
    std::vector<Candidate> cands;
    cands.reserve(96);
    const Player& me = e.players[me_seat];
    const int my_team = me.team;
    const bool can_cast = (me.cd <= 1);
    const bool can_move = (std::max(me.move_cd, me.root) <= 2);

    auto add = [&](Value act, float prio, int kind, int tx = -1, int ty = -1, int extra = 0) {
        for (const Candidate& c : cands)
            if (c.kind == kind && c.tag_x == tx && c.tag_y == ty && c.tag_extra == extra) return;
        cands.push_back({std::move(act), prio, kind, tx, ty, extra});
    };

    std::vector<std::pair<int, int>> pred_pos(e.players.size());
    for (size_t s = 0; s < e.players.size(); ++s) {
        const Player& q = e.players[s];
        pred_pos[s] = {q.x, q.y};
        if (!q.alive || q.stun > 1 || q.move_cd > 1 || q.root > 1) continue;
        if (const Value* mv = opp_base[s].find("move")) {
            int d = mv->is_string() ? dir_from(mv->str_val) : -1;
            if (d >= 0) {
                int nx = q.x + DX[d], ny = q.y + DY[d];
                if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) pred_pos[s] = {nx, ny};
            }
        }
    }

    add(player::idle(), (me.chan_el >= 0) ? 72.0f : 34.0f, 0);

    int nav_orb_dir = pf.first_dir_me[e.idx(e.orb_x(), e.orb_y())];
    if (can_move) {
        for (int d = 0; d < 4; ++d) {
            int nx = me.x + DX[d], ny = me.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            int ni = e.idx(nx, ny), mi = e.idx(me.x, me.y);
            float mp = 66.0f;
            if (d == nav_orb_dir && (e.orb_here || e.orb_next - e.tick <= 42)) mp += 30.0f;
            if (pf.to_safe_ring[ni] < pf.to_safe_ring[mi]) mp += 18.0f;
            if (pf.to_hunt[ni] < pf.to_hunt[mi]) mp += 15.0f;
            if (pf.to_source[ni] < pf.to_source[mi]) mp += 13.0f;
            if (hm.cell_danger[ni] < hm.cell_danger[mi] - 5.0f) mp += 46.0f;
            float t_ni = hm.lethal_threat[ni] + hm.poke_threat[ni];
            float t_mi = hm.lethal_threat[mi] + hm.poke_threat[mi];
            if (t_ni < t_mi - 10.0f) mp += 32.0f;
            mp -= hm.cell_danger[ni] * 0.4f;
            add(player::move(d), mp, 1, d);
        }
    }

    std::vector<int> enemies;
    for (const Player& q : e.players)
        if (q.alive && q.team != my_team) enemies.push_back(q.seat);
    std::sort(enemies.begin(), enemies.end(), [&](int a, int b) {
        return cheb(me.x, me.y, e.players[a].x, e.players[a].y) < cheb(me.x, me.y, e.players[b].x, e.players[b].y);
    });
    const int nearest_ed = enemies.empty() ? 99 : cheb(me.x, me.y, e.players[enemies[0]].x, e.players[enemies[0]].y);
    const int my_cid = wi.comp_id[e.idx(me.x, me.y)];

    // 2. Draw elements
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.energy(el) >= e.R.energy_cap || !e.source_near(el, me.x, me.y)) continue;
        int slot_i = me.find_slot(el);
        int ev = meta.el_synergy_val[el];
        float dp = 0.0f;
        if (slot_i >= 0) {
            int deficit = e.R.energy_cap - me.slot_en[slot_i];
            dp = 48.0f + deficit * 3.5f + (me.slot_en[slot_i] < 4 ? 26.0f : 0.0f);
        } else if (me.nslots < e.R.slot_cap) {
            dp = 80.0f + ev * 0.35f;
        } else {
            int lost_el = me.slot_el[me.nslots - 1];
            int lost_en = me.slot_en[me.nslots - 1];
            int lost_v = meta.el_synergy_val[lost_el];
            if (lost_en <= 4 && ev >= lost_v + 8) {
                dp = 56.0f + (ev - lost_v) * 0.5f - lost_en * 7.0f;
            } else if (lost_en <= 2 && ev >= lost_v - 10) {
                dp = 50.0f;
            }
        }
        if (dp > 10.0f) add(player::draw(el), dp, 2, el);
    }

    // 3. Tactical Spear Charge (free tempo during cd, OR Surge with water, OR instant water-zap!)
    bool enemy_water_close = false;
    for (size_t cid = 0; cid < wi.comp_cells.size(); ++cid) {
        if (wi.comp_enemies[cid] > 0 && !wi.comp_has_me[cid] && wi.comp_allies[cid] == 0) {
            for (int ci : wi.comp_cells[cid])
                if (cheb(me.x, me.y, ci % e.w, ci / e.w) <= 7) {
                    enemy_water_close = true;
                    break;
                }
        }
        if (enemy_water_close) break;
    }
    bool have_surge_water = (me.energy(WATER) >= e.R.jet_cost);
    bool worth_charging = (!can_cast || have_surge_water || enemy_water_close || me.charging) &&
                          (nearest_ed <= 7 || enemy_water_close) &&
                          hm.cell_danger[e.idx(me.x, me.y)] < 14.0f &&
                          !(e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 20 &&
                            e.layer_of(me.x, me.y) <= e.ring_layer);
    if (worth_charging &&
        ((me.charging && me.charge < 6 && me.energy(BOLT) >= e.R.spear_cost) ||
         (!me.charging && me.energy(BOLT) >= e.R.spear_cost * 2))) {
        float cp = 42.0f;
        if (!can_cast) cp += 46.0f;
        if (have_surge_water) cp += 38.0f;
        if (enemy_water_close) cp += 32.0f;
        if (me.charging && me.charge < 4) cp += 18.0f;
        add(player::charge(), cp, 3);
    }

    // 4. Steer own tornado (NO cooldown!)
    if (me.energy(WIND) >= e.R.steer_cost) {
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner != me_seat) continue;
            for (int d = 0; d < 4; ++d) {
                int nx = tor.x + DX[d], ny = tor.y + DY[d];
                if (!e.passable(nx, ny)) continue;
                float sp = 30.0f;
                if (tor.end - e.tick <= 14) sp += 26.0f;
                if (tor.heading != d) sp += 8.0f;
                for (int es : enemies) {
                    const Player& q = e.players[es];
                    int d0 = cheb(tor.x, tor.y, q.x, q.y);
                    int d1 = cheb(nx, ny, q.x, q.y);
                    if (d1 < d0) sp += (d1 <= 1 ? 58.0f : 24.0f);
                    if (tornado_throws_into_pit(e, nx, ny, q)) sp += 120.0f;
                }
                if (tor.kind == TK_PLAIN && (e.burning(e.cell(nx, ny)) || e.is_water(nx, ny))) sp += 26.0f;
                if (cheb(nx, ny, me.x, me.y) <= 1) sp -= 70.0f;
                if (sp >= 35.0f) add(player::steer(d), sp, 4, d);
            }
            break;
        }
    }

    if (!can_cast) return cands;

    // 5. JET & SURGE
    if (me.energy(WATER) >= e.R.jet_cost) {
        const bool is_surge = (me.charging && me.charge >= e.R.spear_min);
        const int volt = is_surge ? e.R.spear_damage(me.charge) : 0;
        for (int d = 0; d < 4; ++d) {
            float jp = 0.0f;
            bool touches_my_water = false;
            int enemy_water_zaps = 0;
            for (int k = 1; k <= e.R.jet_range; ++k) {
                int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                if (!e.inside(cx, cy)) break;
                if (e.stops_beam(cx, cy)) {
                    if (e.cell(cx, cy).t == TOWER && e.cell(cx, cy).hp <= e.R.jet_damage + volt) {
                        int fd = Engine::face_towards(me.x, me.y, cx, cy);
                        for (int f = 1; f <= e.R.tower_fall; ++f) {
                            int fx = cx + DX[fd] * f, fy = cy + DY[fd] * f;
                            if (!e.inside(fx, fy) || e.stops_beam(fx, fy)) break;
                            int occ = e.player_at(fx, fy);
                            if (occ >= 0 && e.players[occ].team != my_team) jp += 135.0f;
                        }
                    }
                    break;
                }
                if (is_surge) {
                    int cid = wi.comp_id[e.idx(cx, cy)];
                    if (cid >= 0) {
                        if (cid == my_cid || wi.comp_allies[cid] > 0) touches_my_water = true;
                        else enemy_water_zaps = std::max(enemy_water_zaps, wi.comp_enemies[cid]);
                    }
                    for (int ad = 0; ad < 4; ++ad) {
                        int ax = cx + DX[ad], ay = cy + DY[ad];
                        if (!e.inside(ax, ay)) continue;
                        int acid = wi.comp_id[e.idx(ax, ay)];
                        if (acid >= 0) {
                            if (acid == my_cid || wi.comp_allies[acid] > 0) touches_my_water = true;
                            else enemy_water_zaps = std::max(enemy_water_zaps, wi.comp_enemies[acid]);
                        }
                    }
                }
                int occ = e.player_at(cx, cy);
                if (occ < 0) {
                    for (int es : enemies)
                        if (pred_pos[es].first == cx && pred_pos[es].second == cy) {
                            occ = es;
                            break;
                        }
                }
                if (occ >= 0) {
                    const Player& v = e.players[occ];
                    if (v.team != my_team) {
                        PushOutcome po = sim_jet_push(e, v, d);
                        jp += 76.0f + po.impact_dmg * 3.2f;
                        if (po.fell_pit) jp += 175.0f;
                        if (po.into_magma) jp += (po.magma_depth >= 2 ? 145.0f : 90.0f);
                        if (po.into_fire) jp += 30.0f;
                        if (is_surge) jp += volt * 4.0f + 60.0f;
                        if (v.hp <= e.R.jet_damage + po.impact_dmg + volt + (po.fell_pit ? e.R.pit_damage : 0))
                            jp += 155.0f;
                        if (v.charging || v.chan_el >= 0) jp += 32.0f;
                    } else {
                        jp -= 110.0f;
                    }
                    break;
                }
                if (e.cell(cx, cy).burn > 0 && k == 1 && !is_surge) jp += 18.0f;
            }
            if (is_surge && enemy_water_zaps > 0 && !touches_my_water)
                jp += enemy_water_zaps * (volt * 4.0f + 85.0f);
            if (is_surge && touches_my_water) jp -= 240.0f;
            if (jp >= 20.0f) add(player::jet(d), jp, 5, d, 0, SK_JET);
        }
    }

    // 6. GUST (push, deflect lethal shots, counter enemy tornado, dry self)
    if (me.energy(WIND) >= 1) {
        int max_p = std::min(me.energy(WIND), e.R.gust_max);
        std::vector<int> powers;
        for (int p : {1, 2, 3, 4, 6})
            if (p <= max_p) powers.push_back(p);
        if (powers.back() != max_p) powers.push_back(max_p);

        for (int pwr : powers) {
            int r = e.R.gust_radius(pwr);
            float gp = 0.0f;
            for (int es : enemies) {
                const Player& q = e.players[es];
                int d = cheb(me.x, me.y, q.x, q.y);
                if (d > r) continue;
                PushOutcome po = sim_gust_push(e, me.x, me.y, pwr, q);
                gp += 44.0f + po.impact_dmg * 3.4f + (me.hp <= 45 ? 25.0f : 0.0f);
                if (po.fell_pit) gp += 180.0f;
                if (po.into_magma) gp += (po.magma_depth >= 2 ? 150.0f : 96.0f);
                if (po.into_fire) gp += 28.0f;
                if (q.hp <= po.impact_dmg + (po.fell_pit ? e.R.pit_damage : 0)) gp += 155.0f;
                if (q.charging || q.chan_el >= 0) gp += 28.0f;
            }
            for (const Shot& s : e.shots) {
                if (s.owner == me_seat || e.players[s.owner].team == my_team) continue;
                if (pwr < e.shot_weight(s)) continue;
                auto [bx, by] = (s.skill == SK_SPEAR) ? s.at(s.pos) : e.ball_at(s, e.tick);
                if (cheb(me.x, me.y, bx, by) <= r) gp += 68.0f;
            }
            for (const Tornado& tor : e.tornadoes) {
                if (e.players[tor.owner].team != my_team && cheb(me.x, me.y, tor.x, tor.y) <= r)
                    gp += 55.0f + pwr * 10.0f;
            }
            if (me.wet > 1 && pwr == 1 && (hm.lethal_threat[e.idx(me.x, me.y)] + hm.poke_threat[e.idx(me.x, me.y)]) > 15.0f) gp += 40.0f;
            // Check blowing adjacent fire/magma outward onto an enemy!
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int fx = me.x + dx, fy = me.y + dy;
                    if (!e.inside(fx, fy) || !e.burning(e.cell(fx, fy))) continue;
                    int sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0), sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
                    int tx = fx + sx, ty = fy + sy;
                    if (e.inside(tx, ty)) {
                        int occ = e.player_at(tx, ty);
                        if (occ >= 0 && e.players[occ].team != my_team) gp += 48.0f;
                    }
                }
            if (gp >= 30.0f) add(player::gust(pwr), gp - pwr * 2.5f, 5, pwr, 0, SK_GUST);
        }
    }

    // 7. CHAIN LIGHTNING
    if (me.energy(BOLT) >= e.R.chain_cost) {
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.chain_range) continue;
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            if (q_cid >= 0 && (q_cid == my_cid || wi.comp_allies[q_cid] > 0)) continue;
            float cp = 80.0f;
            if (q.hp <= e.R.chain_damage) cp += 165.0f;
            if (q.wet > 1 || q_cid >= 0) cp += 60.0f;
            if (q_cid >= 0) cp += wi.comp_enemies[q_cid] * 44.0f;
            for (int es2 : enemies)
                if (es2 != es && cheb(q.x, q.y, e.players[es2].x, e.players[es2].y) <= e.R.chain_jump) cp += 32.0f;
            add(player::chain(es), cp, 5, es, 0, SK_CHAIN);
        }
    }

    // 8. SPEAR
    if (me.charging && me.charge >= e.R.spear_min) {
        int rng = e.R.spear_range(me.charge);
        int dmg = e.R.spear_damage(me.charge);
        int spd = e.R.spear_speed(me.charge);

        for (int es : enemies) {
            const Player& q = e.players[es];
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            auto try_spear = [&](int tx, int ty, float bonus) {
                int d = cheb(me.x, me.y, tx, ty);
                if (d > 0 && d <= rng && clear_spear_line(e, me.x, me.y, tx, ty, me_seat)) {
                    int t_cid = wi.comp_id[e.idx(tx, ty)];
                    if (t_cid < 0 || (t_cid != my_cid && wi.comp_allies[t_cid] == 0)) {
                        float sp = 86.0f + dmg * 2.5f + bonus;
                        if (d <= spd || q.root > 1 || q.stun > 1 || q.chan_el >= 0 || q.charging) sp += 70.0f;
                        if (q.wet > 1 || t_cid >= 0) sp += 50.0f;
                        if (q.hp <= dmg) sp += 145.0f;
                        add(player::spear(tx, ty), sp, 5, tx, ty, SK_SPEAR);
                    }
                }
            };
            try_spear(q.x, q.y, 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_spear(pred_pos[es].first, pred_pos[es].second, 12.0f);

            if (q_cid >= 0 && q_cid != my_cid && wi.comp_allies[q_cid] == 0) {
                int best_wx = -1, best_wy = -1, best_wd = 999;
                for (int ci : wi.comp_cells[q_cid]) {
                    int wx = ci % e.w, wy = ci / e.w;
                    int wd = cheb(me.x, me.y, wx, wy);
                    if (wd > 0 && wd <= rng && wd < best_wd && clear_spear_line(e, me.x, me.y, wx, wy, me_seat)) {
                        best_wd = wd;
                        best_wx = wx;
                        best_wy = wy;
                    }
                }
                if (best_wx >= 0) {
                    float sp = 125.0f + dmg * 3.0f + wi.comp_enemies[q_cid] * 50.0f + (best_wd <= spd ? 80.0f : 24.0f);
                    add(player::spear(best_wx, best_wy), sp, 5, best_wx, best_wy, SK_SPEAR);
                }
            }
        }
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (e.cell(x, y).t != TOWER || e.cell(x, y).hp > dmg) continue;
                int d = cheb(me.x, me.y, x, y);
                if (d == 0 || d > rng) continue;
                int fd = Engine::face_towards(me.x, me.y, x, y);
                for (int f = 1; f <= e.R.tower_fall; ++f) {
                    int fx = x + DX[fd] * f, fy = y + DY[fd] * f;
                    if (!e.inside(fx, fy) || e.stops_beam(fx, fy)) break;
                    int occ = e.player_at(fx, fy);
                    if (occ >= 0 && e.players[occ].team != my_team) {
                        add(player::spear(x, y), 140.0f, 5, x, y, SK_SPEAR);
                        break;
                    }
                }
            }
    }

    // 9. STRIKE
    if (me.energy(BOLT) >= e.R.cost[BOLT]) {
        for (size_t cid = 0; cid < wi.comp_cells.size(); ++cid) {
            if (wi.comp_enemies[cid] == 0 || wi.comp_has_me[cid] || wi.comp_allies[cid] > 0) continue;
            int tx = -1, ty = -1;
            for (int ci : wi.comp_cells[cid]) {
                int wx = ci % e.w, wy = ci / e.w;
                if (cheb(me.x, me.y, wx, wy) <= e.R.range[BOLT]) {
                    tx = wx;
                    ty = wy;
                    break;
                }
            }
            if (tx >= 0) {
                float sp = 68.0f + wi.comp_enemies[cid] * 35.0f;
                for (int es : enemies) {
                    const Player& q = e.players[es];
                    if (wi.comp_id[e.idx(q.x, q.y)] == (int)cid) {
                        int depth = wi.exit_steps[e.idx(q.x, q.y)];
                        if (depth >= 2 || q.root >= 5 || q.stun >= 4 || q.move_cd >= 4) sp += 85.0f;
                        if (q.hp <= e.R.zap_damage) sp += 55.0f;
                    }
                }
                add(player::strike(tx, ty), sp, 5, tx, ty, SK_STRIKE);
            }
        }
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.range[BOLT]) continue;
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            if (q_cid >= 0 && (q_cid == my_cid || wi.comp_allies[q_cid] > 0)) continue;
            float sp = 42.0f;
            if (q.root >= 6 || q.stun >= 5) sp += 105.0f;
            else if (q.chan_el >= 0 || q.charging) sp += 44.0f;
            if (q.hp <= e.R.strike_damage) sp += 38.0f;
            add(player::strike(q.x, q.y), sp, 5, q.x, q.y, SK_STRIKE);
        }
        if ((e.orb_here || e.orb_next - e.tick <= 6) && cheb(me.x, me.y, e.orb_x(), e.orb_y()) <= e.R.range[BOLT]) {
            for (int es : enemies)
                if (cheb(e.players[es].x, e.players[es].y, e.orb_x(), e.orb_y()) <= 2) {
                    add(player::strike(e.orb_x(), e.orb_y()), 62.0f, 5, e.orb_x(), e.orb_y(), SK_STRIKE);
                    break;
                }
        }
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (e.cell(x, y).t != TOWER || e.cell(x, y).hp > e.R.strike_damage) continue;
                if (cheb(me.x, me.y, x, y) > e.R.range[BOLT]) continue;
                int fd = Engine::face_towards(me.x, me.y, x, y);
                for (int f = 1; f <= e.R.tower_fall; ++f) {
                    int fx = x + DX[fd] * f, fy = y + DY[fd] * f;
                    if (!e.inside(fx, fy) || e.stops_beam(fx, fy)) break;
                    int occ = e.player_at(fx, fy);
                    if (occ >= 0 && e.players[occ].team != my_team) {
                        add(player::strike(x, y), 125.0f, 5, x, y, SK_STRIKE);
                        break;
                    }
                }
            }
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner == me_seat && tor.kind != TK_STORM && tor.heading < 0 &&
                cheb(me.x, me.y, tor.x, tor.y) <= e.R.range[BOLT] && tor.end - e.tick >= 18) {
                for (int es : enemies)
                    if (cheb(tor.x, tor.y, e.players[es].x, e.players[es].y) <= 3) {
                        add(player::strike(tor.x, tor.y), 68.0f, 5, tor.x, tor.y, SK_STRIKE);
                        break;
                    }
            }
        }
    }

    // 10. FREEZE
    if (me.energy(ICE) >= 1) {
        int ice_en = me.energy(ICE);
        for (const Shot& s : e.shots) {
            if (s.skill != SK_WATERBALL) continue;
            bool is_enemy = (e.players[s.owner].team != my_team);
            if (!is_enemy && s.t1 != e.tick) continue;
            auto [bx, by] = e.ball_at(s, e.tick);
            if (cheb(me.x, me.y, bx, by) <= e.R.range[ICE] + 1) {
                int tx = std::clamp(bx, me.x - e.R.range[ICE], me.x + e.R.range[ICE]);
                int ty = std::clamp(by, me.y - e.R.range[ICE], me.y + e.R.range[ICE]);
                if (e.inside(tx, ty) && cheb(tx, ty, bx, by) <= 1 && cheb(me.x, me.y, tx, ty) <= e.R.range[ICE]) {
                    add(player::freeze(tx, ty, 1), is_enemy ? 98.0f : 84.0f, 5, tx, ty, SK_FREEZE * 16 + 1);
                }
            }
        }
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (q.root > 2) continue;
            auto [tx, ty] = pred_pos[es];
            if (cheb(me.x, me.y, tx, ty) > e.R.range[ICE]) {
                tx = q.x;
                ty = q.y;
                if (cheb(me.x, me.y, tx, ty) > e.R.range[ICE]) continue;
            }
            if (cheb(me.x, me.y, tx, ty) <= 1 && me.wet > 1) continue;
            bool ring_trap = (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 10 &&
                              e.layer_of(tx, ty) <= e.ring_layer);
            float fp = 42.0f;
            if (q.wet > 1) fp += 48.0f;
            if (e.cell(tx, ty).t == MAGMA || e.cell(tx, ty).burn > 0 || ring_trap) fp += 86.0f;
            if (me.energy(FIRE) >= e.R.cost[FIRE] || me.energy(BOLT) >= 4) fp += 26.0f;
            if (q.move_cd > 1 || q.stun > 1 || q.chan_el >= 0) fp += 30.0f;
            add(player::freeze(tx, ty, 1), fp, 5, tx, ty, SK_FREEZE * 16 + 1);
            if (e.is_water(tx, ty) && ice_en >= 2 && wi.comp_id[e.idx(tx, ty)] != my_cid) {
                int p2 = std::min(ice_en, 3);
                add(player::freeze(tx, ty, p2), fp + 10.0f, 5, tx, ty, SK_FREEZE * 16 + p2);
            }
        }
        if (e.is_water(me.x, me.y) && hm.cell_danger[e.idx(me.x, me.y)] >= 30.0f) {
            add(player::freeze(me.x, me.y, 1), 90.0f, 5, me.x, me.y, SK_FREEZE * 16 + 1);
        }
    }

    // 11. FLAME
    if (me.energy(FIRE) >= e.R.flame_cost) {
        for (int d = 0; d < 4; ++d) {
            float fp = 0.0f;
            for (int k = 1; k <= e.R.flame_range; ++k) {
                int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                if (!e.inside(cx, cy)) break;
                const Cell& c = e.cell(cx, cy);
                if (c.wall > 0) {
                    fp += 24.0f;
                    break;
                }
                if (c.t == WOOD || c.t == TOWER) {
                    if (e.flammable(c) && c.t == TOWER) fp += 28.0f;
                    break;
                }
                if (e.stops_beam(cx, cy)) break;
                int occ = e.player_at(cx, cy);
                if (occ < 0) {
                    for (int es : enemies)
                        if (pred_pos[es].first == cx && pred_pos[es].second == cy) {
                            occ = es;
                            break;
                        }
                }
                if (occ >= 0) {
                    if (e.players[occ].team != my_team) {
                        const Player& v = e.players[occ];
                        fp += 88.0f + (v.burning == 0 ? 28.0f : 0.0f) + (v.root > 1 || v.stun > 1 ? 38.0f : 0.0f);
                        if (v.hp <= 16) fp += 105.0f;
                    } else {
                        fp -= 95.0f;
                    }
                }
            }
            if (fp >= 25.0f) add(player::flame(d), fp, 5, d, 0, SK_FLAME);
        }
    }

    // 12. FIREBALL
    if (me.energy(FIRE) >= e.R.cost[FIRE]) {
        int max_fb_targets = (e.R.team_count >= 6) ? 4 : 3;
        int considered = 0;
        for (int es : enemies) {
            if (considered >= max_fb_targets) break;
            const Player& q = e.players[es];
            int d = cheb(me.x, me.y, q.x, q.y);
            if (d > e.R.range[FIRE]) continue;
            ++considered;
            auto try_fb = [&](int tx, int ty, float bonus) {
                int dd = cheb(me.x, me.y, tx, ty);
                if (dd > e.R.range[FIRE] || dd <= 1) return;
                float fp = 60.0f + bonus + (dd <= 2 ? 34.0f : (dd <= 4 ? 16.0f : 0.0f));
                if (q.root >= dd || q.stun >= dd) fp += 84.0f;
                if (q.chan_el >= 0 || q.charging) fp += 42.0f;
                if (e.cell(tx, ty).t == GRASS) fp += 18.0f;
                if (q.hp <= 18) fp += 54.0f;
                add(player::fireball(tx, ty), fp, 5, tx, ty, SK_FIREBALL);
            };
            try_fb(q.x, q.y, 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_fb(pred_pos[es].first, pred_pos[es].second, 12.0f);
        }
        if ((e.orb_here || e.orb_next - e.tick <= 4) && cheb(me.x, me.y, e.orb_x(), e.orb_y()) <= e.R.range[FIRE] &&
            cheb(me.x, me.y, e.orb_x(), e.orb_y()) >= 2) {
            for (int es : enemies)
                if (cheb(e.players[es].x, e.players[es].y, e.orb_x(), e.orb_y()) <= 2) {
                    add(player::fireball(e.orb_x(), e.orb_y()), 68.0f, 5, e.orb_x(), e.orb_y(), SK_FIREBALL);
                    break;
                }
        }
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (e.cell(x, y).t != TOWER || e.cell(x, y).hp > e.R.fire_hit_damage) continue;
                if (cheb(me.x, me.y, x, y) > e.R.range[FIRE]) continue;
                int fd = Engine::face_towards(me.x, me.y, x, y);
                for (int f = 1; f <= e.R.tower_fall; ++f) {
                    int fx = x + DX[fd] * f, fy = y + DY[fd] * f;
                    if (!e.inside(fx, fy) || e.stops_beam(fx, fy)) break;
                    int occ = e.player_at(fx, fy);
                    if (occ >= 0 && e.players[occ].team != my_team) {
                        add(player::fireball(x, y), 115.0f, 5, x, y, SK_FIREBALL);
                        break;
                    }
                }
            }
    }

    // 13. WATERBALL (self-extinguish ONLY when truly far from water & not 1-2 steps from orb!)
    if (me.energy(WATER) >= e.R.cost[WATER]) {
        bool near_orb = (e.orb_here || e.orb_next - e.tick <= 12) && cheb(me.x, me.y, e.orb_x(), e.orb_y()) <= 2;
        if (me.burning >= 15 && !e.is_water(me.x, me.y) && pf.to_water[e.idx(me.x, me.y)] > 10.0f && !near_orb) {
            add(player::waterball(me.x, me.y), 85.0f, 5, me.x, me.y, SK_WATERBALL);
        }
        if (me.energy(BOLT) >= 4 || me.energy(ICE) >= 1) {
            for (int es : enemies) {
                const Player& q = e.players[es];
                int d = cheb(me.x, me.y, q.x, q.y);
                if (d > e.R.range[WATER] || d <= 1) continue;
                if (q.wet <= 4 && !e.is_water(q.x, q.y)) {
                    add(player::waterball(q.x, q.y), 52.0f + (q.root > 2 ? 26.0f : 0.0f), 5, q.x, q.y, SK_WATERBALL);
                    break;
                }
            }
        }
    }

    // 14. RAIN
    if (me.energy(WATER) >= e.R.rain_cost && (me.energy(BOLT) >= 4 || me.energy(ICE) >= 1)) {
        for (int es : enemies) {
            const Player& q = e.players[es];
            int d = cheb(me.x, me.y, q.x, q.y);
            if (d <= e.R.rain_range && d >= 2) {
                float rp = 52.0f;
                for (int es2 : enemies)
                    if (es2 != es && cheb(q.x, q.y, e.players[es2].x, e.players[es2].y) <= 2) rp += 28.0f;
                if (q.root >= 4 || q.stun >= 2) rp += 22.0f;
                add(player::rain(q.x, q.y), rp, 5, q.x, q.y, SK_RAIN);
                break;
            }
        }
    }

    // 15. TORNADO
    if (me.energy(WIND) >= e.R.cost[WIND]) {
        bool have_good_tor = false;
        for (const Tornado& tor : e.tornadoes)
            if (tor.owner == me_seat && tor.end - e.tick >= 20) have_good_tor = true;

        int best_tx = -1, best_ty = -1;
        float best_tp = 0.0f;
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.range[WIND] + 1) continue;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int tx = q.x + dx, ty = q.y + dy;
                    if (!e.inside(tx, ty) || !e.passable(tx, ty)) continue;
                    if (cheb(me.x, me.y, tx, ty) > e.R.range[WIND] || cheb(me.x, me.y, tx, ty) <= 1) continue;
                    float tp = have_good_tor ? 20.0f : 60.0f;
                    if (tornado_throws_into_pit(e, tx, ty, q)) tp += 185.0f;
                    if (e.burning(e.cell(tx, ty))) tp += 42.0f;
                    else if (e.is_water(tx, ty) && me.energy(BOLT) >= 4) tp += 24.0f;
                    if (tp > best_tp) {
                        best_tp = tp;
                        best_tx = tx;
                        best_ty = ty;
                    }
                }
            }
        }
        if (best_tx >= 0 && best_tp >= 45.0f) {
            add(player::tornado(best_tx, best_ty), best_tp, 5, best_tx, best_ty, SK_TORNADO);
        }
    }

    // 16. SHIELD (only block ACTUAL flying spears, critical low-HP beams, or deny orb — never wall off own orb path!)
    if (me.energy(ICE) >= e.R.cost[ICE]) {
        bool orb_soon = (e.orb_here || e.orb_next - e.tick <= 28);
        int orb_dir = pf.first_dir_me[e.idx(e.orb_x(), e.orb_y())];
        for (int d = 0; d < 4; ++d) {
            auto scells = e.shield_cells(me.x, me.y, d);
            if (scells.empty()) continue;
            float sp = 0.0f;
            for (const Shot& s : e.shots) {
                if (s.skill == SK_SPEAR && e.players[s.owner].team != my_team &&
                    Engine::face_towards(me.x, me.y, s.x0, s.y0) == d)
                    sp += 80.0f;
            }
            if (me.hp <= 46) {
                for (int es : enemies) {
                    const Player& q = e.players[es];
                    int dist = cheb(me.x, me.y, q.x, q.y);
                    if (dist <= 5 && Engine::face_towards(me.x, me.y, q.x, q.y) == d) {
                        if ((q.charging && q.charge >= 3) || q.energy(WATER) >= 2 || (dist <= 3 && q.energy(FIRE) >= 2))
                            sp += 58.0f;
                    }
                }
            }
            if (e.orb_here) {
                int oi = e.idx(e.orb_x(), e.orb_y());
                if (std::find(scells.begin(), scells.end(), oi) != scells.end()) {
                    for (int es : enemies)
                        if (cheb(e.players[es].x, e.players[es].y, e.orb_x(), e.orb_y()) <= 2) sp += 55.0f;
                }
            }
            // Don't wall off our own route to the orb at healthy HP!
            if (orb_soon && d == orb_dir && me.hp > 46 && sp < 75.0f) continue;
            if (sp >= 48.0f) add(player::shield(d), sp, 5, d, 0, SK_SHIELD);
        }
    }

    return cands;
}

} // namespace

Value decide(const player::Game& g) {
    Timer timer;
    timer.start(g.turn);

    const Engine& e = g.e;
    const int me_seat = g.me;
    const Player& me = g.self();

    if (!me.alive || me.stun > 1) return player::idle();

    const MapMeta meta = analyze_map_meta(e, me);
    const WaterInfo wi = analyze_water(e, me_seat);
    const HazardMap hm = compute_hazards(e, me_seat, wi);
    const PathFields pf = build_path_fields(e, me_seat, meta, hm);

    const size_t nplayers = e.players.size();
    std::vector<Value> opp_base(nplayers, ej::obj());
    std::vector<Value> opp_adv(nplayers, ej::obj());
    for (size_t s = 0; s < nplayers; ++s) {
        if ((int)s == me_seat || !e.players[s].alive) continue;
        opp_base[s] = sim_default_action(e, (int)s);
        if (e.players[s].team != me.team && cheb(me.x, me.y, e.players[s].x, e.players[s].y) <= 8) {
            opp_adv[s] = enemy_best_threat_against_me(e, (int)s, me_seat, wi);
        } else {
            opp_adv[s] = opp_base[s];
        }
    }

    std::vector<Candidate> cands = generate_candidates(e, me_seat, meta, hm, pf, wi, opp_base);
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.prio > b.prio; });

    const size_t max_base_eval = 44;
    if (cands.size() > max_base_eval) cands.resize(max_base_eval);

    struct ScoredCand {
        size_t idx;
        double base_sc;
        double final_sc;
        bool adv_done = false;
    };
    std::vector<ScoredCand> scored;
    scored.reserve(cands.size());

    // Static memory to break orb-collision deadlocks (e.g. two bots colliding on (10,10) for 100+ ticks!)
    static int prev_turn = -99, prev_x = -1, prev_y = -1, same_pos_turns = 0;
    if (g.turn == prev_turn + 1 && me.x == prev_x && me.y == prev_y) ++same_pos_turns;
    else same_pos_turns = 0;
    prev_turn = g.turn;
    prev_x = me.x;
    prev_y = me.y;
    bool orb_deadlock = false;
    if (same_pos_turns >= 8 && e.orb_here && cheb(me.x, me.y, e.orb_x(), e.orb_y()) == 1) {
        for (const Player& q : e.players)
            if (q.alive && q.team != me.team && cheb(q.x, q.y, e.orb_x(), e.orb_y()) == 1 &&
                (me.hp <= q.hp || same_pos_turns >= 20))
                orb_deadlock = true;
    }

    // Stage 1: Exact 3-turn rollout (charge() unlocks instant Surge on step 0/1 & guaranteed spear on step 0!)
    const bool me_on_cd = (me.cd > 1);
    for (size_t ci = 0; ci < cands.size(); ++ci) {
        if (ci >= 10 && timer.expired()) break;
        const bool is_charge_cand = (cands[ci].kind == 3);
        Engine sim = e;
        std::vector<Value> acts = opp_base;
        acts[me_seat] = cands[ci].act;
        auto eff = sim.turn(acts);
        if (eff[me_seat].find("rejected") != nullptr) continue;

        bool used_charge_payoff = false;
        for (int step = 0; step < 2 && !sim.finished; ++step) {
            std::vector<Value> f_acts(nplayers, ej::obj());
            for (size_t s = 0; s < nplayers; ++s) {
                if (!sim.players[s].alive) continue;
                if ((int)s == me_seat && is_charge_cand && !used_charge_payoff && sim.players[me_seat].cd <= 1) {
                    f_acts[s] = sim_charge_payoff(sim, me_seat, step == 0);
                    if (f_acts[s].find("cast") != nullptr) used_charge_payoff = true;
                } else {
                    f_acts[s] = sim_default_action(sim, (int)s);
                }
            }
            sim.turn(f_acts);
        }

        double off_disc = used_charge_payoff ? (me_on_cd ? 0.88 : 0.72) : 1.0;
        double bsc = eval_state(e, sim, me_seat, meta, hm, pf, wi, false, off_disc);
        if (orb_deadlock && cands[ci].kind == 1) {
            int d = cands[ci].tag_x;
            if (me.x + DX[d] == e.orb_x() && me.y + DY[d] == e.orb_y()) bsc -= 650.0;
        }
        scored.push_back({ci, bsc, bsc, false});
    }

    if (scored.empty()) return player::idle();

    // Stage 2: Adversarial 2-turn rollout on top 10 + ALWAYS idle, moves, gust, shield!
    // Dynamically use bold Duel weight once <= 2 teams remain in FFA!
    std::sort(scored.begin(), scored.end(), [](const ScoredCand& a, const ScoredCand& b) { return a.base_sc > b.base_sc; });
    int alive_teams_cnt = 0;
    for (int t = 0; t < e.R.team_count; ++t)
        if (e.team_out[static_cast<size_t>(t)] < 0) ++alive_teams_cnt;
    const double adv_w = (alive_teams_cnt <= 2) ? (me.hp < 50 ? 0.42 : 0.36)
                         : (alive_teams_cnt >= 5 ? 0.45 : (me.hp < 55 ? 0.42 : 0.38));

    auto run_adv = [&](ScoredCand& sc_item) {
        if (sc_item.adv_done) return;
        sc_item.adv_done = true;
        Engine sim = e;
        std::vector<Value> acts = opp_adv;
        acts[me_seat] = cands[sc_item.idx].act;
        sim.turn(acts);
        if (!sim.finished) {
            std::vector<Value> f_acts(nplayers, ej::obj());
            for (size_t s = 0; s < nplayers; ++s)
                if (sim.players[s].alive) f_acts[s] = sim_default_action(sim, (int)s);
            sim.turn(f_acts);
        }
        double asc = eval_state(e, sim, me_seat, meta, hm, pf, wi, true, 1.0);
        sc_item.final_sc = (1.0 - adv_w) * sc_item.base_sc + adv_w * asc;
    };

    size_t top_n = std::min<size_t>(scored.size(), 10);
    for (size_t k = 0; k < top_n; ++k) {
        if (timer.expired()) break;
        run_adv(scored[k]);
    }
    for (size_t k = top_n; k < scored.size(); ++k) {
        if (timer.expired()) break;
        const Candidate& c = cands[scored[k].idx];
        if (c.kind == 0 || c.kind == 1 || (c.kind == 5 && (c.tag_extra == SK_GUST || c.tag_extra == SK_SHIELD))) {
            run_adv(scored[k]);
        }
    }

    size_t best_k = 0;
    for (size_t k = 1; k < scored.size(); ++k) {
        if (scored[k].final_sc > scored[best_k].final_sc) best_k = k;
    }
    return cands[scored[best_k].idx].act;
}
