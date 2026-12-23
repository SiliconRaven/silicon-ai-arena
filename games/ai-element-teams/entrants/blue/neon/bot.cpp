// Elemental Chain Brawl (elem-0.19 Team) — Blue Team Slot 0 (Neon) v1
// Unified 24-bit team board protocol:
//   word = (kind<<20) | (target<<16) | (x<<11) | (y<<6) | (aux<<3) | (turn & 7)
// @element-team-signal {"word":1048576,"mask":15728640,"text":"目标湿/水中请接雷 {p} ({x},{y})","fields":{"p":[16,4,"player"],"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":2097152,"mask":15728640,"text":"范围技预警#{a} ({x},{y})","fields":{"a":[3,3],"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":3145728,"mask":15728640,"text":"冰冻待碎冰 ({x},{y}) dt={a}","fields":{"x":[11,5],"y":[6,5],"a":[3,3]}}
// @element-team-signal {"word":4194304,"mask":15728640,"text":"倒塔锁向 ({x},{y}) dir={a}","fields":{"x":[11,5],"y":[6,5],"a":[3,3]}}
// @element-team-signal {"word":5242880,"mask":15728640,"text":"集火 {p} ({x},{y})","fields":{"p":[16,4,"player"],"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":6291456,"mask":15728640,"text":"抢宝珠 ({x},{y})","fields":{"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":7340032,"mask":15728640,"text":"残血撤退别挡路 ({x},{y})","fields":{"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":8388608,"mask":15728640,"text":"雷枪就绪 c={a} ({x},{y})","fields":{"a":[3,3],"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":9437184,"mask":15728640,"text":"补元素#{a} ({x},{y})","fields":{"a":[3,3],"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":10485760,"mask":15728640,"text":"被控/危险 ({x},{y})","fields":{"x":[11,5],"y":[6,5]}}
// @element-team-signal {"word":11534336,"mask":15728640,"text":"这片水别放雷 ({x},{y})","fields":{"x":[11,5],"y":[6,5]}}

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

constexpr double CPU_EMERGENCY_MS = 16.0;    // hard safety cutoff well below 30ms step budget
constexpr double FIRST_CPU_BUDGET_MS = 60.0; // turn 0 budget is 1000ms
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
    double cpu_limit = CPU_EMERGENCY_MS;
    double wall_limit = 30.0;

    void start(int turn) {
        cpu0 = process_cpu_ms();
        wall0 = wall_ms();
        cpu_limit = (turn == 0) ? FIRST_CPU_BUDGET_MS : CPU_EMERGENCY_MS;
        wall_limit = (turn == 0) ? 140.0 : 32.0;
    }
    bool expired() const {
        return (process_cpu_ms() - cpu0) >= cpu_limit || (wall_ms() - wall0) >= wall_limit;
    }
};

// ============================================================================
// Team 24-bit Board Signal Protocol
// ============================================================================

enum SigKind : int {
    SIG_NONE = 0,
    SIG_WET_BOLT = 1,
    SIG_AOE_WARN = 2,
    SIG_FREEZE_SHATTER = 3,
    SIG_TOWER_LOCK = 4,
    SIG_FOCUS = 5,
    SIG_ORB_CLAIM = 6,
    SIG_RETREAT = 7,
    SIG_SPEAR_READY = 8,
    SIG_DRAW_EL = 9,
    SIG_DANGER_CC = 10,
    SIG_NO_BOLT_WATER = 11,
};

inline int encode_signal(int kind, int target, int x, int y, int aux, int turn) {
    int k = std::clamp(kind, 0, 15);
    int t = (target >= 0 && target <= 11) ? target : 15;
    int cx = (x >= 0 && x <= 22) ? x : 31;
    int cy = (y >= 0 && y <= 22) ? y : 31;
    int a = std::clamp(aux, 0, 7);
    int st = turn & 7;
    return (k << 20) | (t << 16) | (cx << 11) | (cy << 6) | (a << 3) | st;
}

struct AllySignal {
    int slot = -1;
    int seat = -1;
    int kind = 0;
    int target = -1;
    int x = -1;
    int y = -1;
    int aux = 0;
    int age = 99;
};

struct TeamIntel {
    std::vector<AllySignal> sigs;
    int focus_seat = -1;
    int focus_prio = 0;
    std::vector<int> shatter_seats; // enemy seats signaled as frozen/freezing
    std::vector<std::pair<int, int>> retreat_cells;
    std::vector<std::pair<int, int>> orb_claims; // (x, y) claimed by closer ally
    std::vector<std::pair<int, int>> no_bolt_cells;
    struct LockedTower { int x, y, dir, seat; };
    std::vector<LockedTower> locked_towers;
    struct WarnAoE { int x, y, sub, seat; };
    std::vector<WarnAoE> aoe_warns;
    std::vector<std::pair<int, int>> ally_draw_cells;
};

TeamIntel read_team_intel(const player::Game& g) {
    TeamIntel ti;
    const Engine& e = g.e;
    const Player& me = g.self();
    if (g.rules.team_size <= 1 || g.board.max_value() == 0) return ti;
    const int nplayers = static_cast<int>(e.players.size());
    const int my_slot = g.board.my_slot();
    const int base_seat = g.team * g.rules.team_size;

    for (int sl = 0; sl < g.rules.team_size; ++sl) {
        if (sl == my_slot) continue;
        int seat = base_seat + sl;
        if (seat < 0 || seat >= nplayers || !e.players[seat].alive) continue;
        int w = g.board.get(sl);
        if (w <= 0) continue;
        int kind = (w >> 20) & 0xF;
        int target = (w >> 16) & 0xF;
        int x = (w >> 11) & 0x1F;
        int y = (w >> 6) & 0x1F;
        int aux = (w >> 3) & 0x7;
        int stamp = w & 0x7;
        int age = (g.turn - stamp) & 7;
        if (kind < 1 || kind > 11 || age < 1 || age > 3) continue;

        AllySignal s;
        s.slot = sl;
        s.seat = seat;
        s.kind = kind;
        s.target = (target < nplayers && e.players[target].alive && e.players[target].team != g.team) ? target : -1;
        s.x = (x < e.w && y < e.h) ? x : -1;
        s.y = (x < e.w && y < e.h) ? y : -1;
        s.aux = aux;
        s.age = age;
        ti.sigs.push_back(s);

        auto set_focus = [&](int seat_id, int prio) {
            if (seat_id >= 0 && prio > ti.focus_prio) {
                ti.focus_seat = seat_id;
                ti.focus_prio = prio;
            }
        };

        if (kind == SIG_FREEZE_SHATTER) {
            if (s.target >= 0) {
                ti.shatter_seats.push_back(s.target);
                set_focus(s.target, 100 - age * 5);
            } else if (s.x >= 0) {
                for (const Player& q : e.players) {
                    if (q.alive && q.team != g.team && cheb(q.x, q.y, s.x, s.y) <= 1) {
                        ti.shatter_seats.push_back(q.seat);
                        set_focus(q.seat, 95 - age * 5);
                    }
                }
            }
        } else if (kind == SIG_FOCUS) {
            set_focus(s.target, 85 - age * 5);
        } else if (kind == SIG_WET_BOLT) {
            set_focus(s.target, 75 - age * 5);
        } else if (kind == SIG_SPEAR_READY) {
            set_focus(s.target, 70 - age * 5);
        } else if (kind == SIG_TOWER_LOCK && s.x >= 0 && s.aux <= 3) {
            ti.locked_towers.push_back({s.x, s.y, s.aux, seat});
        } else if (kind == SIG_AOE_WARN && s.x >= 0) {
            ti.aoe_warns.push_back({s.x, s.y, s.aux, seat});
        } else if (kind == SIG_ORB_CLAIM && s.x >= 0) {
            const Player& mate = e.players[seat];
            if (cheb(mate.x, mate.y, s.x, s.y) <= cheb(me.x, me.y, s.x, s.y)) {
                ti.orb_claims.push_back({s.x, s.y});
            }
        } else if (kind == SIG_RETREAT) {
            if (s.x >= 0) ti.retreat_cells.push_back({s.x, s.y});
            if (s.target >= 0) set_focus(s.target, 60 - age * 5);
        } else if (kind == SIG_NO_BOLT_WATER && s.x >= 0) {
            ti.no_bolt_cells.push_back({s.x, s.y});
        } else if (kind == SIG_DRAW_EL && s.x >= 0) {
            ti.ally_draw_cells.push_back({s.x, s.y});
        }
    }
    return ti;
}

// ============================================================================
// Exact Elem-0.19 Geometry & Combat Helpers
// ============================================================================

// Exact 5x3 tower collapse cells matching engine.hpp:2464-2498
std::vector<int> tower_collapse_cells(const Engine& e, int tx, int ty, int d) {
    std::vector<int> line;
    if (!e.inside(tx, ty)) return line;
    auto blocks = [&](int cx, int cy) {
        if (!e.inside(cx, cy)) return true;
        const Cell& n = e.cell(cx, cy);
        return n.t == WALL || n.t == WOOD || n.t == BRAZIER || n.t == PYLON || n.t == CRYSTAL || n.t == VENT ||
               n.t == TOWER || n.wall > 0;
    };
    line.reserve(16);
    line.push_back(e.idx(tx, ty));
    auto push_if = [&](int cx, int cy) {
        if (blocks(cx, cy)) return;
        int ci = e.idx(cx, cy);
        if (std::find(line.begin(), line.end(), ci) == line.end()) line.push_back(ci);
    };
    const int side = (d + 1) % 4;
    int tip_x = tx, tip_y = ty;
    for (int k = 1; k <= e.R.tower_fall; ++k) {
        int cx = tx + DX[d] * k, cy = ty + DY[d] * k;
        if (blocks(cx, cy)) break;
        push_if(cx, cy);
        tip_x = cx;
        tip_y = cy;
        if (e.R.tower_fall_width >= 3) {
            push_if(cx + DX[side], cy + DY[side]);
            push_if(cx - DX[side], cy - DY[side]);
        }
    }
    if (e.R.tower_fall_width == 2 && (tip_x != tx || tip_y != ty)) {
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) push_if(tip_x + dx, tip_y + dy);
    }
    return line;
}

// Check if a flying fireball/waterball/iceball from (x0,y0) to (tx,ty) will be intercepted by an existing ice wall!
bool ball_blocked_by_wall(const Engine& e, int x0, int y0, int tx, int ty) {
    if (!e.R.shield_blocks_balls) return false;
    Shot s;
    s.x0 = x0;
    s.y0 = y0;
    s.x = tx;
    s.y = ty;
    int n = s.len();
    for (int k = 1; k <= n; ++k) {
        auto [bx, by] = s.at(k);
        if (e.inside(bx, by) && e.cell(bx, by).wall > 0) return true;
    }
    return false;
}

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
    // Elem-0.19 balanced team element hierarchy (ICE promoted to S-tier: 3-cost ball-blocking shield + ice source + 1-ice shatter setup!):
    m.el_base_val[BOLT] = 140;
    m.el_base_val[WATER] = 122 + (m.pit_count >= 12 ? 14 : 0) + (e.ring_layer >= 4 ? 12 : 0);
    m.el_base_val[ICE] = 122 + (m.water_count >= 20 ? 10 : 0);
    m.el_base_val[FIRE] = 114 + (m.grass_count >= 40 ? 12 : 0) + (m.tower_count >= 4 ? 12 : 0);
    m.el_base_val[WIND] = 108 + (m.pit_count >= 12 ? 26 : (m.pit_count > 0 ? 12 : 0)) +
                          (e.tick >= 260 ? 18 : 0) + (e.ring_layer >= 4 ? 16 : 0);

    m.el_synergy_val = m.el_base_val;
    bool has_fire = me.energy(FIRE) >= 2;
    bool has_water = me.energy(WATER) >= 2;
    bool has_bolt = me.energy(BOLT) >= 2;
    bool has_ice = me.energy(ICE) >= 2;
    bool has_wind = me.energy(WIND) >= 2;
    if (has_bolt) {
        m.el_synergy_val[WATER] += 22;
        m.el_synergy_val[ICE] += 18;
        m.el_synergy_val[WIND] += 8;
    }
    if (has_water) {
        m.el_synergy_val[BOLT] += 24;
        m.el_synergy_val[ICE] += 18;
    }
    if (has_fire) {
        m.el_synergy_val[WIND] += 10;
        m.el_synergy_val[ICE] += 16;
    }
    if (has_ice) {
        m.el_synergy_val[BOLT] += 18;
        m.el_synergy_val[FIRE] += 16;
        m.el_synergy_val[WATER] += 14;
    }
    if (has_wind) {
        m.el_synergy_val[FIRE] += 8;
        m.el_synergy_val[BOLT] += 10;
    }
    return m;
}

struct WaterInfo {
    std::vector<int> comp_id;
    std::vector<int> comp_size;
    std::vector<int> comp_enemies;
    std::vector<int> comp_allies;
    std::vector<int> comp_ally_near; // ally within Manhattan 1 or signaled no-bolt!
    std::vector<bool> comp_has_me;
    std::vector<std::vector<int>> comp_cells;
    std::vector<int> exit_steps;
};

WaterInfo analyze_water(const Engine& e, int me_seat, const TeamIntel* ti = nullptr) {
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
        wi.comp_ally_near.push_back(0);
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
        if (cid >= 0) {
            if (p.seat == me_seat) wi.comp_has_me[cid] = true;
            else if (p.team == my_team) wi.comp_allies[cid] += 1;
            else wi.comp_enemies[cid] += 1;
        }
        if (p.team == my_team && p.seat != me_seat) {
            // Mark adjacent water components as risky for delayed lightning / puddle bridging
            for (int d = 0; d < 4; ++d) {
                int nx = p.x + DX[d], ny = p.y + DY[d];
                if (!e.inside(nx, ny)) continue;
                int acid = wi.comp_id[e.idx(nx, ny)];
                if (acid >= 0) wi.comp_ally_near[acid] += 1;
            }
        }
    }
    if (ti) {
        for (auto [bx, by] : ti->no_bolt_cells) {
            if (!e.inside(bx, by)) continue;
            int cid = wi.comp_id[e.idx(bx, by)];
            if (cid >= 0) wi.comp_allies[cid] += 1;
        }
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

bool clear_spear_line(const Engine& e, int x0, int y0, int tx, int ty, int ignore_seat = -1, bool* hits_ally = nullptr, int my_team = -1) {
    if (hits_ally) *hits_ally = false;
    Shot s;
    s.x0 = x0;
    s.y0 = y0;
    s.x = tx;
    s.y = ty;
    int n = s.len();
    if (n <= 0) return false;
    for (int k = 1; k <= n; ++k) {
        auto [cx, cy] = s.at(k);
        if (e.stops_beam(cx, cy)) return (k == n && e.inside(cx, cy) && e.cell(cx, cy).t == TOWER);
        int p = e.player_at(cx, cy);
        if (p >= 0 && p != ignore_seat) {
            if (my_team >= 0 && e.players[p].team == my_team) {
                if (hits_ally) *hits_ally = true;
                return false;
            }
            if (k < n) return false;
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
    if (v.pit_safe > 1 || v.root > 1 || v.tornado_push_safe > 1) return false;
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
    int magma_depth = 0;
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

PushOutcome sim_waterball_push(const Engine& e, int x0, int y0, int wx, int wy, const Player& v) {
    PushOutcome out;
    out.end_x = v.x;
    out.end_y = v.y;
    int dist = cheb(wx, wy, v.x, v.y);
    if (dist > e.R.water_push_radius || v.root > 1) return out;
    int sx = 0, sy = 0;
    if (dist > 0) {
        sx = v.x > wx ? 1 : (v.x < wx ? -1 : 0);
        sy = v.y > wy ? 1 : (v.y < wy ? -1 : 0);
    } else if (wx != x0 || wy != y0) {
        int fd = Engine::face_towards(x0, y0, wx, wy);
        sx = DX[fd];
        sy = DY[fd];
    }
    if (sx == 0 && sy == 0) return out;
    int cx = v.x, cy = v.y;
    bool blocked = false;
    for (int k = 0; k < e.R.water_push; ++k) {
        int nx = cx + sx, ny = cy + sy;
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
    if (blocked) out.impact_dmg = (e.R.water_push - out.pushed) * e.R.water_impact;
    if (!out.fell_pit) {
        const Cell& c = e.cell(cx, cy);
        out.into_magma = (c.t == MAGMA);
        if (out.into_magma) out.magma_depth = std::max(1, e.ring_layer - e.layer_of(cx, cy));
        out.into_fire = (c.burn > 0);
    }
    return out;
}

// ============================================================================
// Elem-0.19 Hazard Map
// ============================================================================

struct HazardMap {
    std::vector<float> cell_danger;
    std::vector<float> lethal_threat;
    std::vector<float> poke_threat;
    std::vector<int> burn_soon;
};

HazardMap compute_hazards(const Engine& e, int me_seat, const WaterInfo& wi, const TeamIntel& ti) {
    const int ncells = static_cast<int>(e.cells.size());
    HazardMap hm;
    hm.cell_danger.assign(ncells, 0.0f);
    hm.lethal_threat.assign(ncells, 0.0f);
    hm.poke_threat.assign(ncells, 0.0f);
    hm.burn_soon.assign(ncells, 99);
    const Player& me = e.players[me_seat];
    const int my_team = me.team;

    // 3-turn idle rollout to predict shots, pending freezes, rain, fire spread, magma, tornadoes
    Engine sim = e;
    std::vector<Value> idle_acts(sim.players.size(), ej::obj());
    for (int t = 0; t < 3 && !sim.finished; ++t) {
        int t_start = sim.tick;
        int t_end = sim.tick + sim.R.decision_ticks;

        // Pending freezes (3-tick warning in elem-0.19 — dodging freeze prevents +12 shatter!)
        for (const PendingFreeze& pfz : sim.pending_freezes) {
            if (pfz.due >= t_start && pfz.due < t_end + 3) {
                if (me.root == 0 && me.root_safe <= std::max(0, pfz.due - e.tick)) {
                    float fw = (pfz.due <= t_start + 2) ? 74.0f : 44.0f;
                    int fi = sim.idx(pfz.x, pfz.y);
                    hm.cell_danger[fi] += fw;
                    if (sim.is_water(pfz.x, pfz.y)) {
                        auto comp = sim.water_component(pfz.x, pfz.y);
                        size_t cap = std::min<size_t>(comp.size(), (size_t)pfz.power * (size_t)sim.R.freeze_cells);
                        for (size_t k = 0; k < cap; ++k) hm.cell_danger[comp[k]] += fw * 0.92f;
                    }
                    if (me.wet > 1) {
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx) {
                                int nx = pfz.x + dx, ny = pfz.y + dy;
                                if (sim.inside(nx, ny)) hm.cell_danger[sim.idx(nx, ny)] += fw * 0.92f;
                            }
                    }
                }
            }
        }

        // Active / gathering rains (5x5 water hazard when enemy bolt/ice is near)
        for (const Rain& r : sim.rains) {
            if (t == 0 && r.t0 <= sim.tick + 4 && sim.players[r.owner].team != my_team) {
                for (int dy = -sim.R.rain_radius; dy <= sim.R.rain_radius; ++dy)
                    for (int dx = -sim.R.rain_radius; dx <= sim.R.rain_radius; ++dx) {
                        int nx = r.x + dx, ny = r.y + dy;
                        if (sim.inside(nx, ny)) hm.poke_threat[sim.idx(nx, ny)] += 7.0f;
                    }
            }
        }

        for (const Shot& s : sim.shots) {
            if (s.skill == SK_STRIKE && s.t1 >= t_start && s.t1 < t_end + 6) {
                float wgt = (s.t1 <= t_start + 2) ? 46.0f : 24.0f;
                int si = sim.idx(s.x, s.y);
                hm.cell_danger[si] += wgt;
                hm.burn_soon[si] = std::min(hm.burn_soon[si], std::max(0, s.t1 - e.tick));
                // Check if strike lands on water OR inside an existing/gathering rain cloud!
                bool rain_wets_strike = false;
                for (const Rain& r : sim.rains)
                    if (r.t0 <= s.t1 && r.end > s.t1 && cheb(r.x, r.y, s.x, s.y) <= sim.R.rain_radius)
                        rain_wets_strike = true;
                if (sim.is_water(s.x, s.y)) {
                    std::vector<int> comp;
                    auto wdist = sim.water_distances(s.x, s.y, &comp);
                    for (int ci : comp) {
                        int wd = wdist[ci];
                        float dmg_ratio = (float)sim.R.zap_damage_at(sim.R.zap_damage, wd) / (float)std::max(1, sim.R.zap_damage);
                        float stun_add = (wd <= sim.R.zap_stun_max_dist && me.paralysis_safe <= 1) ? 0.30f : 0.0f;
                        hm.cell_danger[ci] += wgt * (dmg_ratio + stun_add);
                        hm.burn_soon[ci] = std::min(hm.burn_soon[ci], std::max(0, s.t1 - e.tick));
                    }
                } else if (rain_wets_strike && t == 0) {
                    for (int dy = -2; dy <= 2; ++dy)
                        for (int dx = -2; dx <= 2; ++dx) {
                            int nx = s.x + dx, ny = s.y + dy;
                            if (sim.inside(nx, ny)) hm.cell_danger[sim.idx(nx, ny)] += wgt * 0.85f;
                        }
                }
            } else if (s.skill == SK_FIREBALL && s.t1 >= t_start && s.t1 < t_end + 3) {
                float wgt = (s.t1 <= t_start + 2) ? 30.0f : 15.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = s.x + dx, ny = s.y + dy;
                        if (!sim.inside(nx, ny)) continue;
                        hm.cell_danger[sim.idx(nx, ny)] += (dx == 0 && dy == 0) ? wgt : wgt * 0.32f;
                        if (dx == 0 && dy == 0) hm.burn_soon[sim.idx(nx, ny)] = std::min(hm.burn_soon[sim.idx(nx, ny)], std::max(0, s.t1 - e.tick));
                    }
            } else if (s.skill == SK_WATERBALL && s.t1 >= t_start && s.t1 < t_end + 3) {
                float wgt = (s.t1 <= t_start + 2) ? 20.0f : 10.0f;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = s.x + dx, ny = s.y + dy;
                        if (!sim.inside(nx, ny)) continue;
                        float cw = (dx == 0 && dy == 0) ? wgt : wgt * 0.65f;
                        if (me.pit_safe <= 2 && adjacent_to_pit(sim, nx, ny)) cw += 45.0f;
                        hm.cell_danger[sim.idx(nx, ny)] += cw;
                    }
            } else if (s.skill == SK_ICEBALL && s.t1 >= t_start && s.t1 < t_end + 3) {
                float wgt = (s.t1 <= t_start + 2) ? 36.0f : 18.0f;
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
                    hm.cell_danger[ci] += (t == 0) ? (float)s.dmg * 1.15f : 10.0f;
                    if (k == n && sim.is_water(cx, cy)) {
                        std::vector<int> comp;
                        auto wdist = sim.water_distances(cx, cy, &comp);
                        for (int wci : comp)
                            hm.cell_danger[wci] += (float)sim.R.zap_damage_at(s.dmg, wdist[wci]) * 0.9f;
                    }
                }
            }
        }

        for (const Tornado& tor : sim.tornadoes) {
            bool enemy_tor = (sim.players[tor.owner].team != my_team);
            const Player& ow = sim.players[tor.owner];
            bool steerable = enemy_tor && ow.alive && ow.energy(WIND) >= sim.R.steer_cost &&
                             cheb(ow.x, ow.y, tor.x, tor.y) <= sim.R.steer_range;
            float tw = (tor.kind == TK_STORM) ? 24.0f : (tor.kind == TK_FIRE ? 18.0f : 11.0f);
            float decay = (t == 0) ? 1.0f : (t == 1 ? 0.65f : 0.35f);
            int rad = (steerable && t <= 1) ? 2 : 1;
            for (int dy = -rad; dy <= rad; ++dy)
                for (int dx = -rad; dx <= rad; ++dx) {
                    int nx = tor.x + dx, ny = tor.y + dy;
                    if (!sim.inside(nx, ny) || !sim.passable(nx, ny)) continue;
                    int dd = std::max(std::abs(dx), std::abs(dy));
                    float factor = (dd <= 1) ? 1.0f : 0.50f;
                    hm.cell_danger[sim.idx(nx, ny)] += tw * decay * factor;
                    if (t <= 1 && me.pit_safe <= 2 && me.tornado_push_safe <= 2 && adjacent_to_pit(sim, nx, ny)) {
                        hm.cell_danger[sim.idx(nx, ny)] += (dd <= 1 ? 56.0f : 32.0f) * decay;
                    }
                }
        }

        sim.turn(idle_acts);
        float decay = (t == 0) ? 1.0f : (t == 1 ? 0.55f : 0.25f);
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

    // Teammate AoE warnings & locked tower collapse 5x3 zones
    for (const auto& w : ti.aoe_warns) {
        int rad = (w.sub == 2 || w.sub == 3) ? 2 : 1;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx) {
                int nx = w.x + dx, ny = w.y + dy;
                if (e.inside(nx, ny)) hm.cell_danger[e.idx(nx, ny)] += (dx == 0 && dy == 0) ? 28.0f : 14.0f;
            }
    }
    for (const auto& lt : ti.locked_towers) {
        if (e.inside(lt.x, lt.y) && e.cell(lt.x, lt.y).t == TOWER) {
            for (int ci : tower_collapse_cells(e, lt.x, lt.y, lt.dir)) hm.cell_danger[ci] += 65.0f;
        }
    }

    // Ring warning
    if (e.ring_layer <= e.last_ring_layer()) {
        int dt = e.ring_tick(e.ring_layer) - e.tick;
        if (dt <= 42) {
            float rw = (dt <= 8) ? 78.0f : (dt <= 22 ? 34.0f : 13.0f);
            for (int y = 0; y < e.h; ++y)
                for (int x = 0; x < e.w; ++x)
                    if (e.layer_of(x, y) <= e.ring_layer) hm.cell_danger[e.idx(x, y)] += rw;
        }
    }

    // Full 5x3 tower collapse danger (35-HP towers!)
    for (int y = 0; y < e.h; ++y) {
        for (int x = 0; x < e.w; ++x) {
            const Cell& c = e.cell(x, y);
            if (c.t != TOWER) continue;
            bool shot_targeting = false;
            int shot_d = -1;
            for (const Shot& s : e.shots) {
                if (s.x == x && s.y == y && (s.skill == SK_STRIKE || s.skill == SK_SPEAR || s.skill == SK_FIREBALL || s.skill == SK_WATERBALL)) {
                    shot_targeting = true;
                    if (s.x0 != x || s.y0 != y) shot_d = Engine::face_towards(s.x0, s.y0, x, y);
                }
            }
            if (c.hp <= 26 || c.burn > 0 || shot_targeting) {
                float tw = (c.hp <= 14 || shot_targeting) ? 68.0f : ((c.burn > 0 && c.hp <= 20) ? 58.0f : 26.0f);
                int known_d = shot_d;
                if (known_d < 0 && c.burn > 0 && c.owner >= 0 && e.players[c.owner].alive) {
                    const Player& o = e.players[c.owner];
                    if (o.x != x || o.y != y) known_d = Engine::face_towards(o.x, o.y, x, y);
                } else if (known_d < 0 && c.hit_fx >= 0 && (c.hit_fx != x || c.hit_fy != y)) {
                    known_d = Engine::face_towards(c.hit_fx, c.hit_fy, x, y);
                }
                for (int d = 0; d < 4; ++d) {
                    if (known_d >= 0 && d != known_d && (c.hp <= 14 || (c.burn > 0 && c.hp <= 20) || shot_targeting)) continue;
                    float wgt = (d == known_d) ? tw : tw * 0.35f;
                    for (int ci : tower_collapse_cells(e, x, y, d)) hm.cell_danger[ci] += wgt;
                }
            }
        }
    }

    // Immediate enemy capability threats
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
                    if (po.fell_pit) hm.lethal_threat[ci] += 68.0f;
                    if (po.into_magma) hm.lethal_threat[ci] += (po.magma_depth >= 2 ? 64.0f : 38.0f);
                    if (is_surge) hm.lethal_threat[ci] += (float)e.R.spear_damage(q.charge) + 20.0f;
                    hm.poke_threat[ci] += 6.0f + po.impact_dmg * 0.9f + (po.into_fire ? 8.0f : 0.0f);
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
                    if (po.fell_pit) hm.lethal_threat[ci] += 68.0f;
                    if (po.into_magma) hm.lethal_threat[ci] += (po.magma_depth >= 2 ? 62.0f : 36.0f);
                    hm.poke_threat[ci] += po.impact_dmg * 0.85f + (po.into_fire ? 6.0f : 0.0f);
                }
            if (q_wind >= e.R.cost[WIND] && me.pit_safe <= 1 && me.tornado_push_safe <= 1) {
                int r_tor = e.R.range[WIND] + 1;
                for (int dy = -r_tor; dy <= r_tor; ++dy)
                    for (int dx = -r_tor; dx <= r_tor; ++dx) {
                        int cx = q.x + dx, cy = q.y + dy;
                        if (!e.inside(cx, cy) || !e.passable(cx, cy) || !adjacent_to_pit(e, cx, cy)) continue;
                        hm.lethal_threat[e.idx(cx, cy)] += 34.0f;
                    }
            }
        }

        if (q_cast && q_fire >= e.R.flame_cost) {
            for (int d = 0; d < 4; ++d)
                for (int k = 1; k <= e.R.flame_range; ++k) {
                    int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                    if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                    hm.poke_threat[e.idx(cx, cy)] += 11.0f;
                }
        }

        // Waterball pit-push threat
        if (q_cast && q_water >= e.R.cost[WATER] && me.pit_safe <= 1 && cheb(q.x, q.y, me.x, me.y) <= e.R.range[WATER] + 2) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (e.inside(cx, cy) && e.passable(cx, cy) && adjacent_to_pit(e, cx, cy))
                        hm.lethal_threat[e.idx(cx, cy)] += 22.0f;
                }
        }

        // Water zap threat (distance-decayed in elem-0.19!)
        if (q_bolt >= e.R.cost[BOLT] || (q.charging && q.charge >= e.R.spear_min)) {
            int zap_rng = (q.charging && q.charge >= e.R.spear_min)
                              ? std::max(e.R.range[BOLT], e.R.spear_range(q.charge))
                              : e.R.range[BOLT];
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            for (size_t cid = 0; cid < wi.comp_cells.size(); ++cid) {
                if ((int)cid == q_cid) continue;
                int min_cell_d = 999;
                for (int ci : wi.comp_cells[cid]) {
                    int dd = cheb(q.x, q.y, ci % e.w, ci / e.w);
                    if (dd < min_cell_d) min_cell_d = dd;
                }
                if (min_cell_d <= zap_rng) {
                    float base_zw = (q.charging && q.charge >= e.R.spear_min)
                                        ? (float)e.R.spear_damage(q.charge) * 0.95f
                                        : (q_bolt >= e.R.chain_cost ? 22.0f : 16.0f);
                    for (int ci : wi.comp_cells[cid]) {
                        // Approximate decay by distance from nearest reachable edge of water
                        int cd = std::max(0, cheb(q.x, q.y, ci % e.w, ci / e.w) - zap_rng);
                        float scale = (cd <= 3) ? 1.0f : (cd <= 6 ? 0.75f : 0.45f);
                        hm.lethal_threat[ci] += base_zw * scale;
                    }
                }
            }
        }

        // Instant chain lightning at low HP / wet
        if (q_cast && q_bolt >= e.R.chain_cost && (me.hp <= 26 || (me.wet > 1 && me.paralysis_safe <= 1))) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (e.inside(cx, cy) && cheb(q.x, q.y, cx, cy) <= e.R.chain_range) {
                        if (me.hp <= 22) hm.lethal_threat[e.idx(cx, cy)] += 30.0f;
                        else hm.poke_threat[e.idx(cx, cy)] += 16.0f;
                    }
                }
        }

        // Charged spear line threat (buffed range 6+c, speed 1+c/2, dmg 4+5c!)
        if (q.charging && q.charge >= e.R.spear_min && q_cast) {
            int sr = e.R.spear_range(q.charge);
            int spd = e.R.spear_speed(q.charge);
            float sdmg = (float)e.R.spear_damage(q.charge) + (me.root > 1 ? (float)e.R.shatter_damage : 0.0f);
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (!e.inside(cx, cy) || !e.passable(cx, cy)) continue;
                    int dd = cheb(q.x, q.y, cx, cy);
                    if (dd > 0 && dd <= sr && clear_spear_line(e, q.x, q.y, cx, cy, me_seat)) {
                        if (dd <= spd) hm.lethal_threat[e.idx(cx, cy)] += sdmg * 1.05f;
                        else hm.poke_threat[e.idx(cx, cy)] += sdmg * 0.42f;
                    }
                }
        }

        // Freeze + shatter risk when wet and no root_safe
        if (q_cast && q_ice >= 1 && me.root == 0 && me.root_safe <= 3 && me.wet > 1) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int cx = me.x + dx, cy = me.y + dy;
                    if (e.inside(cx, cy) && cheb(q.x, q.y, cx, cy) <= e.R.range[ICE])
                        hm.poke_threat[e.idx(cx, cy)] += 10.0f;
                }
        }
    }

    return hm;
}

// ============================================================================
// Reverse Dijkstra Potential Fields
// ============================================================================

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
        if (c.t == MAGMA) enter_cost += 48.0f;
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
    std::vector<float> to_side_orb;
    std::vector<float> to_safe_ring;
    std::vector<float> to_water;
    std::vector<float> to_source;
    std::vector<float> to_hunt;
    std::vector<float> from_me;
    std::vector<int> first_dir_me;
    int best_side_orb_x = -1, best_side_orb_y = -1;
    int best_side_orb_dt = 999;
};

PathFields build_path_fields(const Engine& e, int me_seat, const MapMeta& meta, const HazardMap& hm, const TeamIntel& ti) {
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
                if (c.t == MAGMA) step += 48.0f;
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

    // Central orb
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

    // Side orbs (twin map)
    {
        std::vector<std::pair<int, float>> seeds;
        for (const SideOrb& so : e.side_orbs) {
            if (!so.here && so.next_tick < 0) continue; // retired
            int dt = so.here ? 0 : std::max(0, so.next_tick - e.tick);
            if (dt > 36) continue;
            // Skip if claimed by a closer teammate
            bool ally_claimed = false;
            for (auto [cx, cy] : ti.orb_claims)
                if (cx == so.x && cy == so.y) ally_claimed = true;
            if (ally_claimed) continue;
            if (e.passable(so.x, so.y) && e.cell(so.x, so.y).t != MAGMA) {
                float bias = (float)dt * 0.35f;
                seeds.push_back({e.idx(so.x, so.y), bias});
                float my_d = pf.from_me[e.idx(so.x, so.y)] + bias;
                if (pf.best_side_orb_x < 0 || my_d < pf.from_me[e.idx(pf.best_side_orb_x, pf.best_side_orb_y)] + pf.best_side_orb_dt * 0.35f) {
                    pf.best_side_orb_x = so.x;
                    pf.best_side_orb_y = so.y;
                    pf.best_side_orb_dt = dt;
                }
            }
        }
        pf.to_side_orb = seeds.empty() ? std::vector<float>(ncells, INF_F) : reverse_dijkstra(e, seeds, hm);
    }

    // Safe ring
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

    // Water for self-extinguish
    if (me.burning >= 5) {
        std::vector<std::pair<int, float>> seeds;
        for (int i = 0; i < ncells; ++i)
            if (e.is_water(i % e.w, i / e.w) && e.passable(i % e.w, i / e.w)) seeds.push_back({i, 0.0f});
        pf.to_water = reverse_dijkstra(e, seeds, hm);
    } else {
        pf.to_water.assign(ncells, INF_F);
    }

    // Sources (including late-game ring_sources for BOLT/WIND from safe adjacent non-magma tiles!)
    {
        std::vector<std::pair<int, float>> seeds;
        const bool missing_bolt = (me.find_slot(BOLT) < 0);
        const bool need_bolt = (me.energy(BOLT) < (e.tick < 50 ? 10 : 8));
        int my_total_en = 0;
        for (int i = 0; i < me.nslots; ++i) my_total_en += me.slot_en[i];
        int min_safe_layer = (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 26)
                                 ? (e.ring_layer + 1)
                                 : e.ring_layer;

        for (int y = 0; y < e.h; ++y) {
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || e.cell(x, y).t == MAGMA) continue;
                int lay = e.layer_of(x, y);
                if (e.ring_layer <= e.last_ring_layer() && lay < min_safe_layer) continue;

                // Check if FIRE here is only from magma
                bool only_magma_fire = true;
                for (int dy = -1; dy <= 1 && only_magma_fire; ++dy)
                    for (int dx = -1; dx <= 1 && only_magma_fire; ++dx)
                        if (e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == BRAZIER) only_magma_fire = false;

                float best_bias = 1e9f;
                for (int el = 0; el < EL_COUNT; ++el) {
                    if (!e.source_near(el, x, y)) continue;
                    if (el == FIRE && only_magma_fire && lay <= e.ring_layer + 1) continue;
                    int si = me.find_slot(el);
                    int ev = meta.el_synergy_val[el];
                    if (missing_bolt && el == BOLT) ev += 55;
                    else if (need_bolt && el == BOLT) ev += 38;

                    if (si >= 0) {
                        int cap_want = (el == ICE) ? 9 : ((el == BOLT || el == WATER) ? 11 : 9);
                        if (me.slot_en[si] < cap_want) {
                            float bias = (float)me.slot_en[si] * 1.1f - (float)ev * 0.085f;
                            best_bias = std::min(best_bias, bias);
                        }
                    } else if (me.nslots < e.R.slot_cap) {
                        float bias = -(float)ev * 0.14f;
                        best_bias = std::min(best_bias, bias);
                    } else {
                        int lost_el = me.slot_el[me.nslots - 1];
                        int lost_en = me.slot_en[me.nslots - 1];
                        if (lost_el == BOLT) continue; // never evict BOLT
                        bool can_swap = (el == BOLT && lost_en <= 6) ||
                                        (lost_en <= 3 && ev >= meta.el_synergy_val[lost_el] + 14);
                        if (can_swap) {
                            float bias = 2.0f - (float)ev * 0.09f + lost_en * 1.5f;
                            best_bias = std::min(best_bias, bias);
                        }
                    }
                }
                if (best_bias < 1e8f) {
                    float safety_pen = hm.lethal_threat[e.idx(x, y)] * 0.45f + hm.poke_threat[e.idx(x, y)] * 0.18f + hm.cell_danger[e.idx(x, y)] * 0.35f;
                    for (auto [ax, ay] : ti.ally_draw_cells)
                        if (ax == x && ay == y) safety_pen += 12.0f; // avoid colliding on same source cell
                    for (const Player& q : e.players) {
                        if (!q.alive || q.team == my_team) continue;
                        int dq = cheb(x, y, q.x, q.y);
                        if (dq <= 4) {
                            float pen = (dq <= 2 ? 26.0f : 12.0f) * (me.hp < 65 ? 1.8f : 1.0f);
                            safety_pen += pen;
                        }
                    }
                    seeds.push_back({e.idx(x, y), std::max(0.0f, 16.0f + best_bias + safety_pen)});
                }
            }
        }
        pf.to_source = reverse_dijkstra(e, seeds, hm);
    }

    // Hunt / Team Focus target gradient
    {
        std::vector<std::pair<int, float>> seeds;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == my_team) continue;
            float target_bias = 16.0f;
            if (q.hp <= 28) target_bias = 0.0f;
            else if (q.hp <= 52) target_bias = 3.5f;
            else if (q.hp <= 75 && (q.stun > 1 || q.root > 1 || e.is_water(q.x, q.y) || q.wet > 4)) target_bias = 5.5f;
            else if (q.hp <= 85) target_bias = 10.5f;

            // Strong team focus pull!
            if (q.seat == ti.focus_seat) target_bias = std::max(0.0f, target_bias - 8.0f);
            for (int ss : ti.shatter_seats)
                if (q.seat == ss) target_bias = std::max(0.0f, target_bias - 9.0f);
            // Also check live pending_freezes
            for (const PendingFreeze& pfz : e.pending_freezes)
                if (cheb(pfz.x, pfz.y, q.x, q.y) <= 1) target_bias = std::max(0.0f, target_bias - 7.0f);

            // Avoid diving solo into enemy crowds in 3v3v3v3
            int near_e = 0, near_a = 0;
            for (const Player& r : e.players) {
                if (!r.alive || r.seat == q.seat || r.seat == me_seat) continue;
                if (r.team != my_team && cheb(q.x, q.y, r.x, r.y) <= 4) ++near_e;
                if (r.team == my_team && cheb(q.x, q.y, r.x, r.y) <= 6) ++near_a;
            }
            if (near_a > 0) target_bias = std::max(0.0f, target_bias - near_a * 2.5f);
            if (near_e >= 2 && near_a == 0 && q.hp > 45) target_bias += near_e * 5.0f;

            for (int dy = -4; dy <= 4; ++dy) {
                for (int dx = -4; dx <= 4; ++dx) {
                    int dd = std::max(std::abs(dx), std::abs(dy));
                    if (dd < 2 || dd > 4) continue;
                    int tx = q.x + dx, ty = q.y + dy;
                    if (!e.inside(tx, ty) || !e.passable(tx, ty) || e.cell(tx, ty).t == MAGMA) continue;
                    float extra = (dd <= 3 ? 0.0f : 1.5f) + ((dx == 0 || dy == 0) ? 0.0f : 1.0f);
                    seeds.push_back({e.idx(tx, ty), target_bias + extra});
                }
            }
        }
        pf.to_hunt = reverse_dijkstra(e, seeds, hm);
    }

    return pf;
}

// ============================================================================
// Rollout Default Policies & Enemy Threat Model (Elem-0.19)
// ============================================================================

Value sim_default_action(const Engine& sim, int seat, const TeamIntel* ti = nullptr, int my_team = -1) {
    const Player& p = sim.players[seat];
    if (!p.alive || p.stun > 1) return player::idle();
    bool can_move = (p.move_cd <= 1 && p.root <= 1);

    // If teammate signaled retreat destination, predict them moving toward it!
    if (ti && p.team == my_team && can_move) {
        for (const auto& s : ti->sigs) {
            if (s.seat == seat && s.kind == SIG_RETREAT && s.x >= 0 && (s.x != p.x || s.y != p.y)) {
                int best_d = -1, best_dd = cheb(p.x, p.y, s.x, s.y);
                for (int d = 0; d < 4; ++d) {
                    int nx = p.x + DX[d], ny = p.y + DY[d];
                    if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
                    int nd = cheb(nx, ny, s.x, s.y);
                    if (nd < best_dd) { best_dd = nd; best_d = d; }
                }
                if (best_d >= 0) return player::move(best_d);
            }
        }
    }

    auto cell_bad = [&](int x, int y) -> float {
        const Cell& c = sim.cell(x, y);
        float b = 0.0f;
        if (c.t == MAGMA) b += 55.0f;
        if (c.burn > 0) b += 16.0f;
        for (const PendingFreeze& pfz : sim.pending_freezes) {
            if (pfz.due <= sim.tick + 3 && p.root == 0 && p.root_safe <= std::max(0, pfz.due - sim.tick)) {
                if ((pfz.x == x && pfz.y == y) || (p.wet > 1 && cheb(pfz.x, pfz.y, x, y) <= 1)) b += 48.0f;
                else if (sim.is_water(x, y) && sim.is_water(pfz.x, pfz.y) && cheb(pfz.x, pfz.y, x, y) <= pfz.power * 2)
                    b += 42.0f;
            }
        }
        for (const Shot& s : sim.shots) {
            if (s.skill == SK_STRIKE && s.t1 <= sim.tick + 6) {
                if (s.x == x && s.y == y) b += 42.0f;
                else if (sim.is_water(x, y) && sim.is_water(s.x, s.y) && cheb(x, y, s.x, s.y) <= 8) b += 34.0f;
            } else if (s.skill == SK_FIREBALL && s.t1 <= sim.tick + 4) {
                if (s.x == x && s.y == y) b += 28.0f;
                else if (cheb(s.x, s.y, x, y) <= 1) b += 8.0f;
            } else if (s.skill == SK_WATERBALL && s.t1 <= sim.tick + 4 && cheb(s.x, s.y, x, y) <= 1) {
                b += (s.x == x && s.y == y) ? 24.0f : 17.0f;
                if (p.pit_safe <= 1 && adjacent_to_pit(sim, x, y)) b += 42.0f;
            } else if (s.skill == SK_ICEBALL && s.t1 <= sim.tick + 4 && cheb(s.x, s.y, x, y) <= 1) {
                b += (s.x == x && s.y == y) ? 38.0f : 24.0f;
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
            int td = cheb(tor.x, tor.y, x, y);
            bool enemy_tor = (sim.players[tor.owner].team != p.team);
            if (td <= 1) {
                b += enemy_tor ? 26.0f : 16.0f;
                if (p.pit_safe <= 1 && p.tornado_push_safe <= 1 && adjacent_to_pit(sim, x, y)) b += 48.0f;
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
            float nb = cell_bad(nx, ny) + (sim.is_water(nx, ny) ? 2.0f : 0.0f);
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

// 2-ply payoff for `charge()`: tests SURGE (instant!), guaranteed SPEAR, and 5x3 tower-collapse SPEAR!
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

    // 1. SURGE (instant beam — hard Zero-FF checked!)
    if (me.energy(WATER) >= sim.R.jet_cost && !my_in_water) {
        for (int d = 0; d < 4; ++d) {
            bool touched_water = false;
            bool ally_hit = false;
            int cand_sc = 0;
            for (int k = 1; k <= sim.R.jet_range; ++k) {
                int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                if (!sim.inside(cx, cy) || sim.stops_beam(cx, cy)) break;
                if (sim.is_water(cx, cy)) touched_water = true;
                int occ = sim.player_at(cx, cy);
                if (occ >= 0) {
                    const Player& v = sim.players[occ];
                    if (v.team != my_team) {
                        PushOutcome po = sim_jet_push(sim, v, d);
                        int shat = (v.root > 1) ? sim.R.shatter_damage : 0;
                        int dmg = sim.R.jet_damage + po.impact_dmg + volt + shat + (po.fell_pit ? sim.R.pit_damage : 0);
                        cand_sc = dmg * 2 + 45 + (po.fell_pit ? 70 : 0);
                        if (v.hp <= dmg) cand_sc += 150;
                    } else {
                        ally_hit = true;
                    }
                    break;
                }
            }
            if (!ally_hit && touched_water) {
                // Verify no ally in connected water
                std::vector<int> origins;
                for (int k = 1; k <= sim.R.jet_range; ++k) {
                    int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                    if (!sim.inside(cx, cy) || sim.stops_beam(cx, cy)) break;
                    if (sim.is_water(cx, cy)) origins.push_back(sim.idx(cx, cy));
                    if (sim.player_at(cx, cy) >= 0) break;
                }
                auto wd = sim.water_distances(origins);
                for (const Player& q : sim.players) {
                    if (!q.alive) continue;
                    int dd = wd[sim.idx(q.x, q.y)];
                    if (dd >= 0) {
                        if (q.team == my_team) { ally_hit = true; break; }
                        int zd = sim.R.zap_damage_at(volt, dd) + (q.root > 1 ? sim.R.shatter_damage : 0);
                        cand_sc = std::max(cand_sc, zd * 2 + 40);
                    }
                }
            }
            if (!ally_hit && cand_sc > 0) consider(cand_sc, player::jet(d));
        }
    }

    // 2. SPEAR (super-buffed in elem-0.19! Range 6+c, dmg 4+5c, speed 1+c/2!)
    if (allow_spear) {
        int rng = sim.R.spear_range(me.charge);
        int spd = sim.R.spear_speed(me.charge);
        for (const Player& q : sim.players) {
            if (!q.alive || q.team == my_team) continue;
            int d = cheb(me.x, me.y, q.x, q.y);
            bool guaranteed = (d <= spd) || (q.root >= 2) || (q.stun >= 2) || sim.is_water(q.x, q.y);
            bool hits_ally = false;
            if (guaranteed && d > 0 && d <= rng && clear_spear_line(sim, me.x, me.y, q.x, q.y, me_seat, &hits_ally, my_team) && !hits_ally) {
                if (sim.is_water(q.x, q.y)) {
                    auto wd = sim.water_distances(q.x, q.y);
                    bool ally_in_w = false;
                    for (const Player& al : sim.players)
                        if (al.alive && al.team == my_team && wd[sim.idx(al.x, al.y)] >= 0) ally_in_w = true;
                    if (ally_in_w) continue;
                }
                int shat = (q.root > 1) ? sim.R.shatter_damage : 0;
                int sc = (volt + shat) * 2 + ((q.wet > 1 && q.paralysis_safe <= 1) || sim.is_water(q.x, q.y) ? 30 : 0);
                if (q.hp <= volt + shat) sc += 140;
                consider(sc, player::spear(q.x, q.y));
            }
        }
        // Also allow 5x3 tower-collapse Spear inside charge payoff!
        for (int y = 0; y < sim.h; ++y)
            for (int x = 0; x < sim.w; ++x) {
                if (sim.cell(x, y).t != TOWER || sim.cell(x, y).hp > volt) continue;
                int d = cheb(me.x, me.y, x, y);
                bool ha = false;
                if (d == 0 || d > rng || !clear_spear_line(sim, me.x, me.y, x, y, me_seat, &ha, my_team) || ha) continue;
                int fd = Engine::face_towards(me.x, me.y, x, y);
                auto c53 = tower_collapse_cells(sim, x, y, fd);
                bool safe = true;
                int eh = 0;
                for (int ci : c53) {
                    int occ = sim.player_at(ci % sim.w, ci / sim.w);
                    if (occ >= 0) {
                        if (sim.players[occ].team == my_team) { safe = false; break; }
                        ++eh;
                    }
                }
                if (safe && eh > 0) consider(145 * eh, player::spear(x, y));
            }
    }

    return best_act;
}

// Same-tick JET detonator for landing dry STRIKE(sx, sy) (NOTE: rain now has 4-tick delay, so ONLY jet detonates on t+6!)
Value sim_strike_jet_detonate(const Engine& sim, int me_seat, int sx, int sy) {
    const Player& me = sim.players[me_seat];
    if (!me.alive || me.stun > 1 || me.cd > 1 || !sim.inside(sx, sy)) return sim_default_action(sim, me_seat);
    if (sim.is_water(sx, sy)) return sim_default_action(sim, me_seat);
    const Cell& scell = sim.cell(sx, sy);
    if (!Engine::icy_ground(scell.t) || scell.ice > 0 || scell.wall > 0) return sim_default_action(sim, me_seat);
    if (me.energy(WATER) < sim.R.jet_cost || sim.is_water(me.x, me.y)) return sim_default_action(sim, me_seat);

    const int my_team = me.team;
    for (int d = 0; d < 4; ++d) {
        bool wets_strike = false, ally_risk = false;
        int enemy_hits = 0;
        for (int k = 1; k <= sim.R.jet_range; ++k) {
            int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
            if (!sim.inside(cx, cy) || sim.stops_beam(cx, cy)) break;
            if (cx == sx && cy == sy) wets_strike = true;
            int occ = sim.player_at(cx, cy);
            if (occ >= 0) {
                if (sim.players[occ].team == my_team) ally_risk = true;
                else ++enemy_hits;
                break;
            }
        }
        if (wets_strike && !ally_risk) {
            // Check no ally adjacent to line water
            for (const Player& al : sim.players) {
                if (!al.alive || al.team != my_team) continue;
                if (sim.is_water(al.x, al.y)) { ally_risk = true; break; }
            }
            if (!ally_risk && enemy_hits > 0) return player::jet(d);
        }
    }
    return sim_default_action(sim, me_seat);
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

    // 0. Enemy tornado STEER (only if within steer_range!)
    if (q.energy(WIND) >= e.R.steer_cost) {
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner != q_seat) continue;
            if (cheb(q.x, q.y, tor.x, tor.y) <= e.R.steer_range && cheb(tor.x, tor.y, me.x, me.y) <= 3 &&
                tor.next_move <= e.tick + 2) {
                for (int d = 0; d < 4; ++d) {
                    int nx = tor.x + DX[d], ny = tor.y + DY[d];
                    if (!e.passable(nx, ny)) continue;
                    if (cheb(nx, ny, me.x, me.y) <= e.R.tornado_radius) {
                        int sc = (tor.kind == TK_STORM ? 28 : (tor.kind == TK_FIRE ? 22 : 14));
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

    // 1. Jet / Surge
    if (q.energy(WATER) >= e.R.jet_cost && (q.x == me.x || q.y == me.y) && dist > 0 && dist <= e.R.jet_range) {
        int d = Engine::face_towards(q.x, q.y, me.x, me.y);
        bool clear = true;
        for (int k = 1; k < dist; ++k) {
            int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
            if (e.stops_beam(cx, cy) || e.player_at(cx, cy) >= 0) { clear = false; break; }
        }
        if (clear) {
            PushOutcome po = sim_jet_push(e, me, d);
            int magma_sc = po.into_magma ? ((e.ring_layer >= 5) ? (po.magma_depth >= 2 ? 120 : 80) : 32) : 0;
            int sc = e.R.jet_damage + po.impact_dmg + (po.fell_pit ? 76 : 0) + magma_sc;
            if (q.charging && q.charge >= e.R.spear_min) sc += e.R.spear_damage(q.charge) + 28;
            if (me.root > 1) sc += e.R.shatter_damage;
            consider(sc, player::jet(d));
        }
    }

    // 2. Gust (6/cell impact + pit push!)
    if (q.energy(WIND) >= 1 && dist <= e.R.gust_radius(std::min(q.energy(WIND), e.R.gust_max))) {
        int pwr = std::min(q.energy(WIND), e.R.gust_max);
        PushOutcome po = sim_gust_push(e, q.x, q.y, pwr, me);
        int sc = po.impact_dmg + (po.fell_pit ? 76 : 0) + (po.into_magma ? 32 : 0);
        if (sc > 0) consider(sc, player::gust(pwr));
    }

    // 3. Waterball pit-push, shatter, or combat hit (respects ice walls!)
    if (q.energy(WATER) >= e.R.cost[WATER] && dist <= e.R.range[WATER] + 1) {
        if (me.pit_safe <= 1 && adjacent_to_pit(e, me.x, me.y)) {
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int wx = me.x + dx, wy = me.y + dy;
                    if (!e.inside(wx, wy) || cheb(q.x, q.y, wx, wy) > e.R.range[WATER]) continue;
                    if (ball_blocked_by_wall(e, q.x, q.y, wx, wy)) continue;
                    PushOutcome po = sim_waterball_push(e, q.x, q.y, wx, wy, me);
                    if (po.fell_pit) consider(68, player::waterball(wx, wy));
                }
        }
        if (dist >= 2 && dist <= e.R.range[WATER] && !ball_blocked_by_wall(e, q.x, q.y, me.x, me.y)) {
            int sc = 16 + (me.root >= dist ? 16 : 0);
            consider(sc, player::waterball(me.x, me.y));
        }
    }

    // 4. Spear (huge damage + shatter!)
    if (q.charging && q.charge >= e.R.spear_min && dist <= e.R.spear_range(q.charge) &&
        clear_spear_line(e, q.x, q.y, me.x, me.y, me_seat)) {
        int sc = e.R.spear_damage(q.charge) + (me.root > 1 ? e.R.shatter_damage : 0) +
                 ((me.wet > 1 && me.paralysis_safe <= 1) ? 18 : 0);
        consider(sc, player::spear(me.x, me.y));
    }

    // 5. Chain lightning
    if (q.energy(BOLT) >= e.R.chain_cost && dist <= e.R.chain_range) {
        int my_cid = wi.comp_id[e.idx(me.x, me.y)];
        int q_cid = wi.comp_id[e.idx(q.x, q.y)];
        if (my_cid < 0 || my_cid != q_cid) {
            int sc = e.R.chain_damage + (me.root > 1 ? e.R.shatter_damage : 0) +
                     (((me.wet > 1 || my_cid >= 0) && me.paralysis_safe <= 1) ? 20 : 0);
            consider(sc, player::chain(me_seat));
        }
    }

    // 6. Flame (range 4)
    if (q.energy(FIRE) >= e.R.flame_cost && (q.x == me.x || q.y == me.y) && dist <= e.R.flame_range) {
        int d = Engine::face_towards(q.x, q.y, me.x, me.y);
        bool clear = true;
        for (int k = 1; k < dist; ++k)
            if (e.stops_beam(q.x + DX[d] * k, q.y + DY[d] * k)) { clear = false; break; }
        if (clear) consider(18, player::flame(d));
    }

    // 7. Strike (on water or rooted me)
    if (q.energy(BOLT) >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) {
        int my_cid = wi.comp_id[e.idx(me.x, me.y)];
        int q_cid = wi.comp_id[e.idx(q.x, q.y)];
        if (my_cid >= 0 && my_cid != q_cid) consider(34, player::strike(me.x, me.y));
        else if (me.root > 4 || me.stun > 2) consider(36 + (me.root > 4 ? 12 : 0), player::strike(me.x, me.y));
    }

    // 8. Fireball (respects ice walls!)
    if (q.energy(FIRE) >= e.R.cost[FIRE] && dist <= e.R.range[FIRE] && !ball_blocked_by_wall(e, q.x, q.y, me.x, me.y)) {
        int sc = (dist <= 3 ? 26 : 16) + (me.root >= dist ? 20 : 0);
        consider(sc, player::fireball(me.x, me.y));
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
        bool ha = false;
        if (d > 0 && d <= sr + 1 && clear_spear_line(sim, p.x, p.y, q.x, q.y, p.seat, &ha, p.team) && !ha) return true;
        if (can_surge && (p.x == q.x || p.y == q.y) && d <= sim.R.jet_range) {
            int dir = Engine::face_towards(p.x, p.y, q.x, q.y);
            bool clr = true;
            for (int k = 1; k < d; ++k)
                if (sim.stops_beam(p.x + DX[dir] * k, p.y + DY[dir] * k)) { clr = false; break; }
            if (clr) return true;
        }
    }
    return false;
}

// ============================================================================
// Candidate Struct & Team-Aware State Evaluation
// ============================================================================

struct Candidate {
    Value act;
    float prio = 0.0f;
    int kind = 0; // 0=idle, 1=move, 2=draw, 3=charge, 4=steer, 5=cast
    int tag_x = -1, tag_y = -1;
    int tag_extra = 0;
    int sig_kind = 0, sig_target = 15, sig_x = 31, sig_y = 31, sig_aux = 0;
};

double eval_state(const Engine& init, const Engine& sim, int me_seat, const MapMeta& meta,
                  const HazardMap& init_hm, const PathFields& pf, const WaterInfo& init_wi,
                  const TeamIntel& ti, bool is_adv = false, double off_disc = 1.0) {
    const Player& m0 = init.players[me_seat];
    const Player& m1 = sim.players[me_seat];
    const int my_team = m0.team;
    const int n_teams = init.R.team_count;
    const int team_sz = std::max(1, init.R.team_size);

    int alive_teams_now = 0;
    for (int t = 0; t < n_teams; ++t)
        if (init.team_out[static_cast<size_t>(t)] < 0) ++alive_teams_now;

    // Exact team scoring weights: 100*(N-r)/(N-1) + 35*team_kills*N/(N-1)/S
    const double kill_pts = 35.0 * n_teams / std::max(1, n_teams - 1) / (double)team_sz;
    const double kill_mult = kill_pts / 20.0;
    const double place_mult = (100.0 / std::max(1, n_teams - 1)) / 33.3;
    const bool is_two_teams = (alive_teams_now <= 2);
    const bool is_four_teams = (alive_teams_now >= 3);

    int d_team_kills = 0;
    int my_team_alive_0 = 0, my_team_alive_1 = 0;
    for (size_t i = 0; i < sim.players.size(); ++i) {
        if (sim.players[i].team == my_team) {
            d_team_kills += (sim.players[i].kills - init.players[i].kills);
            if (init.players[i].alive) ++my_team_alive_0;
            if (sim.players[i].alive) ++my_team_alive_1;
        }
    }

    if (sim.finished) {
        auto rk = sim.ranking();
        int my_rank = n_teams;
        for (size_t i = 0; i < rk.size(); ++i)
            if (rk[i] == my_team) { my_rank = (int)i + 1; break; }
        double score_pts = 100.0 * (n_teams - my_rank) / std::max(1, n_teams - 1) + kill_pts * d_team_kills;
        if (my_rank == 1) return (240000.0 + score_pts * 500.0) * off_disc + sim.team_hp(my_team) * 15.0;
        return -60000.0 + score_pts * 320.0;
    }

    // HARD ZERO-FF CHECK (evaluated BEFORE death check so we never FF-trade!)
    const int d_ff = m1.team_dmg - m0.team_dmg;
    double ff_pen = 0.0;
    if (d_ff > 0) {
        ff_pen = 2600.0 + d_ff * 160.0;
    }

    if (!m1.alive) {
        double death_pen = is_adv ? -82000.0 : -68000.0;
        return death_pen - ff_pen + d_team_kills * 4800.0 * kill_mult * off_disc + (m1.dealt - m0.dealt) * 16.0;
    }

    double sc = -ff_pen;

    // 1. Team kills secured! (Extra snowbally multiplier in 3v3 where 3v3 -> 3v2 wins the match!)
    if (d_team_kills > 0) sc += d_team_kills * (is_two_teams ? 6000.0 : 5000.0) * kill_mult * off_disc;

    // 2. Self HP (scaled for 120 starting HP!)
    auto eff_hp = [&](const Player& p) -> double { return std::max(0.0, (double)p.hp - p.burning * 0.72); };
    auto hp_value = [&](double h) -> double {
        double v = h * 18.0;
        if (h < 82.0) v -= (82.0 - h) * 10.0;
        if (h < 48.0) v -= (48.0 - h) * 24.0;
        if (h < 25.0) v -= (25.0 - h) * 44.0;
        return v;
    };
    sc += (hp_value(eff_hp(m1)) - hp_value(eff_hp(m0))) * (0.85 + 0.22 * place_mult);

    int self_taken = m1.taken - m0.taken;
    if (self_taken > 0) sc -= self_taken * 7.5;
    int self_d = m1.self_dmg - m0.self_dmg;
    if (self_d > 0) {
        sc -= self_d * 16.0;
        if (self_d >= 20) sc -= 2800.0;
    }

    if (m1.stun > 0) sc -= m1.stun * 68.0;
    if (m1.root > 0) {
        sc -= m1.root * 46.0;
        // Getting newly rooted near enemies = eating fireball/spear/strike + 12 shatter!
        if (m0.root == 0) {
            int threats_near = 0;
            for (const Player& q : sim.players)
                if (q.alive && q.team != my_team && cheb(m1.x, m1.y, q.x, q.y) <= 9) ++threats_near;
            if (threats_near > 0) sc -= 560.0 + std::min(threats_near, 3) * 140.0;
        }
    }
    if (m1.burning > 0 && m0.burning == 0) sc -= 125.0;
    if (m1.burning == 0 && m0.burning >= 6) sc += m0.burning * 9.5;

    bool enemy_bolt_near = false, enemy_ice_near = false;
    int alive_enemies = 0, near_enemies = 0, enemies_in_6 = 0, allies_in_6 = 0;
    int closest_enemy_d = 99, closest_ally_d = 99;
    for (const Player& q : sim.players) {
        if (!q.alive) continue;
        if (q.team == my_team) {
            if (q.seat != me_seat) {
                int ad = cheb(m1.x, m1.y, q.x, q.y);
                closest_ally_d = std::min(closest_ally_d, ad);
                if (ad <= 6) ++allies_in_6;
            }
            continue;
        }
        ++alive_enemies;
        int d = cheb(m1.x, m1.y, q.x, q.y);
        closest_enemy_d = std::min(closest_enemy_d, d);
        if (d <= 4) ++near_enemies;
        if (d <= 6) ++enemies_in_6;
        if (d <= 9 && (q.energy(BOLT) >= 5 || q.charging)) enemy_bolt_near = true;
        if (d <= 6 && q.energy(ICE) >= 1) enemy_ice_near = true;
    }
    if (m1.wet > 0) {
        if (enemy_ice_near && m1.root_safe <= 3) sc -= (m1.hp <= 70 ? 92.0 : 48.0);
        else if (enemy_bolt_near) sc -= (m1.hp <= 60 ? 64.0 : 28.0);
    }

    // 3. Teammates & Enemies evaluation
    for (size_t i = 0; i < sim.players.size(); ++i) {
        const Player& p0 = init.players[i];
        const Player& p1 = sim.players[i];
        if ((int)i == me_seat) continue;
        if (p0.team == my_team) {
            if (p0.alive && !p1.alive) {
                sc -= (d_ff > 0) ? 32000.0 : 12000.0;
            } else if (p1.alive) {
                int td = p0.hp - p1.hp;
                if (td > 0) sc -= td * 24.0;
                if (p1.stun > p0.stun) sc -= (p1.stun - p0.stun) * (d_ff > 0 ? 350.0 : 45.0);
                if (p1.root > p0.root) sc -= (p1.root - p0.root) * 280.0; // NEVER root teammates!
            }
            continue;
        }
        if (!p0.alive) continue;

        bool is_focus = (p0.seat == ti.focus_seat);
        for (int ss : ti.shatter_seats)
            if (p0.seat == ss) is_focus = true;
        // Peel bonus: prioritizing enemies chasing a low-HP teammate!
        bool chasing_low_ally = false;
        for (const Player& al : sim.players) {
            if (al.alive && al.team == my_team && al.seat != me_seat && al.hp <= 64 &&
                cheb(al.x, al.y, p1.x, p1.y) <= 5) {
                chasing_low_ally = true;
                break;
            }
        }

        int dhp = p0.hp - p1.hp;
        if (dhp > 0) {
            double focus = (p1.hp <= 22) ? 3.2 : (p1.hp <= 42 ? 2.4 : (p1.hp <= 68 ? 1.7 : 1.0));
            if (is_focus) focus *= 1.32;
            if (chasing_low_ally) focus *= 1.25;
            double w = is_two_teams ? 22.0 : 15.0;
            sc += dhp * w * focus * 0.50 * off_disc;
        }

        // Blood-in-the-Water & Low-HP Execution Pursuit (finish 2-26 HP enemies instead of letting them live behind walls!)
        if (p1.alive && (p1.hp <= 52 || is_focus)) {
            int d_now = cheb(m1.x, m1.y, p1.x, p1.y);
            int d_was = cheb(m0.x, m0.y, p0.x, p0.y);
            bool have_finisher = (m1.energy(BOLT) >= 5 || m1.energy(FIRE) >= 4 || m1.energy(WATER) >= 2 ||
                                  m1.energy(WIND) >= 2 || m1.charging);
            if (have_finisher) {
                if (p1.hp <= 26 && m1.hp >= 42) {
                    if (d_now <= 5) sc += 210.0 * kill_mult;
                    else if (d_now <= 10 && d_now < d_was) sc += 125.0 * kill_mult;
                } else {
                    if (d_now <= 6) sc += (p1.hp <= 34 ? 95.0 : 45.0) * kill_mult;
                    else if (d_now <= 9 && d_now < d_was) sc += 32.0 * kill_mult;
                }
            }
        }

        // Kill credit
        if (p1.alive && p1.last_enemy >= 0 && sim.players[p1.last_enemy].team == my_team &&
            sim.tick - p1.last_enemy_tick <= init.R.credit_window) {
            if (p1.hp <= 28) sc += 210.0 * kill_mult;
            else if (p1.hp <= 50) sc += 65.0 * kill_mult;
            if (p1.burning > 0 || sim.cell(p1.x, p1.y).t == MAGMA) sc += 85.0 * kill_mult;
        }

        if (p1.alive) {
            if (p1.stun > p0.stun) sc += (p1.stun - p0.stun) * (is_two_teams ? 58.0 : 46.0) * off_disc;
            if (p1.root > p0.root) {
                // Newly rooted enemy -> big team shatter setup value!
                int new_root = p1.root - p0.root;
                bool ally_in_shatter_rng = false;
                for (const Player& al : sim.players) {
                    if (al.alive && al.team == my_team && cheb(al.x, al.y, p1.x, p1.y) <= 8 &&
                        (al.energy(BOLT) >= 4 || al.energy(FIRE) >= 4 || al.charging)) {
                        ally_in_shatter_rng = true;
                        break;
                    }
                }
                const Cell& qc = sim.cell(p1.x, p1.y);
                double fmult = is_focus ? 1.30 : 1.0;
                if (qc.t == MAGMA || qc.burn > 0) sc += new_root * 26.0 * fmult * off_disc;
                else if (ally_in_shatter_rng) sc += new_root * 22.0 * fmult * off_disc;
                else sc += new_root * 8.0 * fmult * off_disc;
            }
            if (p1.burning > p0.burning && sim.players[p1.burn_owner].team == my_team)
                sc += (p1.burning - p0.burning) * 11.0 * off_disc;
            if (p1.wet > p0.wet) {
                bool team_ice_bolt = (m1.energy(BOLT) >= 5 || m1.energy(ICE) >= 1);
                for (const Player& al : sim.players)
                    if (al.alive && al.team == my_team && (al.energy(ICE) >= 1 || al.energy(BOLT) >= 5))
                        team_ice_bolt = true;
                if (team_ice_bolt) sc += 62.0; // wet enables 100% undodgeable 3x3 1-ice freeze + shatter!
            }
            if (p0.charging && !p1.charging && p0.charge >= 2) sc += p0.charge * 22.0;
            if (p0.chan_el >= 0 && p1.chan_el < 0 && p1.energy(p0.chan_el) < init.R.energy_cap) sc += 26.0;
            // Strictly endgame (ring_layer >= 5) magma-push / magma-trap payoff
            if (sim.ring_layer >= 5 && sim.cell(p1.x, p1.y).t == MAGMA) {
                int mdepth = std::max(1, sim.ring_layer - sim.layer_of(p1.x, p1.y));
                sc += (120.0 + mdepth * 90.0 + ((p1.root > 0 || p1.stun > 0) ? 180.0 : 0.0)) * off_disc;
            }
        }
    }

    int my_dealt = m1.dealt - m0.dealt;
    if (my_dealt > 0) sc += my_dealt * (is_two_teams ? 26.0 : 20.0) * (0.8 + 0.2 * kill_mult) * off_disc;

    // 4. Energy & Slots
    auto energy_score = [&](const Player& p) -> double {
        double es = 0.0;
        for (int i = 0; i < p.nslots; ++i) {
            int el = p.slot_el[i];
            int en = p.slot_en[i];
            double mult = meta.el_synergy_val[el] / 100.0;
            double u = 0.0;
            if (el == ICE) {
                u = std::min(en, 9) * 13.5 + std::max(0, en - 9) * 6.0;
            } else if (el == BOLT) {
                u = std::min(en, 10) * 15.0 + std::max(0, en - 10) * 10.0;
            } else {
                u = std::min(en, 8) * 13.5 + std::max(0, en - 8) * 8.0;
            }
            es += u * mult;
        }
        return es;
    };
    sc += (energy_score(m1) - energy_score(m0)) * 0.90;

    // Buffed spear charge value — only when we actually have a clear LOS target (never camp behind walls!)
    if (m1.charging && m1.charge > 0) {
        if (has_live_spear_target(sim, m1)) {
            double cm = (m1.energy(WATER) >= init.R.jet_cost) ? 30.0 : 26.0;
            sc += std::min(m1.charge, 6) * cm;
        } else {
            sc += std::min(m1.charge, 3) * 4.0;
        }
    }
    if (m0.charging && m0.charge > 0 && has_live_spear_target(init, m0)) {
        double cm0 = (m0.energy(WATER) >= init.R.jet_cost) ? 25.0 : 21.0;
        sc -= std::min(m0.charge, 6) * cm0;
    }

    int total_en = 0, max_en = 0;
    for (int i = 0; i < m1.nslots; ++i) {
        total_en += m1.slot_en[i];
        max_en = std::max(max_en, m1.slot_en[i]);
    }
    if (m1.chan_el >= 0 && max_en >= 2) {
        if (closest_enemy_d <= 4) sc -= (m1.hp < 68 ? 130.0 : 52.0);
        else if (closest_enemy_d <= 6 && m1.hp <= 42) sc -= 85.0;
        if (sim.is_water(m1.x, m1.y) && enemy_bolt_near) sc -= 220.0;
    }

    // Central Orb pickup (team-level!)
    if (init.orb_here && !sim.orb_here) {
        bool team_got = false, enemy_got = false;
        for (size_t i = 0; i < sim.players.size(); ++i) {
            if (sim.players[i].alive && sim.players[i].hp > init.players[i].hp) {
                if (sim.players[i].team == my_team) team_got = true;
                else enemy_got = true;
            }
        }
        if (team_got) sc += 520.0;
        else if (enemy_got) sc -= is_two_teams ? 480.0 : 180.0;
    }
    // Side Orb pickup (twin map)
    for (size_t si = 0; si < init.side_orbs.size() && si < sim.side_orbs.size(); ++si) {
        if (init.side_orbs[si].here && !sim.side_orbs[si].here && m1.x == init.side_orbs[si].x && m1.y == init.side_orbs[si].y) {
            sc += 280.0;
        }
    }

    // Own tornado value
    for (const Tornado& tor : sim.tornadoes) {
        if (tor.owner != me_seat) continue;
        int rem = tor.end - sim.tick;
        double tv = std::min(rem, 35) * 1.35;
        if (tor.kind == TK_FIRE) tv *= 1.5;
        else if (tor.kind == TK_STORM) tv *= 1.9;
        int min_ed = 99;
        for (const Player& q : sim.players)
            if (q.alive && q.team != my_team) min_ed = std::min(min_ed, cheb(tor.x, tor.y, q.x, q.y));
        if (min_ed <= 2) tv += 90.0;
        else if (min_ed <= 4) tv += 40.0;
        if (cheb(tor.x, tor.y, m1.x, m1.y) <= 1) tv -= 130.0;
        for (const Player& al : sim.players)
            if (al.alive && al.team == my_team && al.seat != me_seat) {
                int td = cheb(tor.x, tor.y, al.x, al.y);
                if (td <= 1) tv -= 320.0;
                if (td <= 2 && adjacent_to_pit(sim, al.x, al.y)) tv -= 480.0;
            }
        sc += tv;
    }

    // Own burning tower direction aiming + frontline ice wall value!
    for (int y = 0; y < sim.h; ++y)
        for (int x = 0; x < sim.w; ++x) {
            const Cell& tc = sim.cell(x, y);
            if (tc.t == TOWER && tc.burn > 0 && tc.owner == me_seat && tc.hp <= 18) {
                if (m1.x != x || m1.y != y) {
                    int fd = Engine::face_towards(m1.x, m1.y, x, y);
                    auto c53 = tower_collapse_cells(sim, x, y, fd);
                    for (int ci : c53) {
                        int cx = ci % sim.w, cy = ci / sim.w;
                        if (m1.x == cx && m1.y == cy) sc -= 800.0;
                        int occ = sim.player_at(cx, cy);
                        if (occ >= 0) {
                            if (sim.players[occ].team == my_team) sc -= 1800.0;
                            else sc += (tc.hp <= 10 ? 190.0 : 95.0);
                        }
                    }
                }
            }
        }
    // Reward newly raised ice walls that sit between us and nearby enemy shooters (blocks balls/spears & gives free ICE source!)
    if (m1.energy(ICE) < m0.energy(ICE) && m0.energy(ICE) - m1.energy(ICE) == init.R.cost[ICE]) {
        int new_walls = 0;
        for (int dy = -2; dy <= 2; ++dy)
            for (int dx = -2; dx <= 2; ++dx) {
                int wx = m1.x + dx, wy = m1.y + dy;
                if (sim.inside(wx, wy) && sim.cell(wx, wy).wall > 0 && init.cell(wx, wy).wall == 0) ++new_walls;
            }
        if (new_walls > 0 && closest_enemy_d <= 8) {
            int blocked_shooters = 0;
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == my_team) continue;
                int dq = cheb(m1.x, m1.y, q.x, q.y);
                if (dq <= 8 && (q.energy(FIRE) >= 4 || q.energy(WATER) >= 2 || q.charging)) {
                    if (ball_blocked_by_wall(sim, q.x, q.y, m1.x, m1.y)) ++blocked_shooters;
                }
            }
            // HUGE priority when rooted (m0.root > 2) so we raise shield on tick 1 of root instead of eating shatter!
            double sw = (m0.root > 2) ? 260.0 : (m1.hp <= 75 ? 105.0 : 62.0);
            sc += blocked_shooters * sw;
        }
    }

    // 5. End-position safety & Team Anti-Blocking / Spacing
    int m0_idx = init.idx(m0.x, m0.y);
    int m1_idx = sim.idx(m1.x, m1.y);
    const Cell& mc = sim.cell(m1.x, m1.y);
    if (mc.t == MAGMA) sc -= 390.0;
    else if (mc.burn > 0) sc -= 65.0;

    // Anti-blocking: NEVER step onto a teammate's retreat tile!
    for (auto [rx, ry] : ti.retreat_cells) {
        if (m1.x == rx && m1.y == ry) sc -= 420.0;
    }
    // Mild anti-clumping with teammates (don't eat double AoE or block each other orthogonally!)
    if (closest_ally_d == 1 && closest_enemy_d <= 7) sc -= 38.0;
    // Anti-1v3 outnumbered & team cohesion discipline (fixes solo dives into 3-man corners in both 3v3 and 3v3v3v3!)
    const int my_local_force = 1 + allies_in_6;
    if (enemies_in_6 >= my_local_force + 1) {
        int excess = enemies_in_6 - my_local_force;
        double out_pen = (m1.hp < 85 ? 145.0 : 88.0) * (is_four_teams && my_team_alive_1 >= 2 ? 1.25 : 1.0);
        sc -= excess * out_pen;
    }
    if (my_team_alive_1 >= 2 && closest_enemy_d <= 8) {
        if (closest_ally_d > 7) sc -= (closest_ally_d - 7) * 18.0;
        if (m1.hp < 65 && closest_ally_d > 4) sc -= (closest_ally_d - 4) * 16.0;
    }

    // Fresh remaining hazards at sim.tick (includes pending freeze water cells!)
    double fresh_danger = 0.0;
    for (const PendingFreeze& pfz : sim.pending_freezes) {
        if (m1.root == 0 && m1.root_safe <= std::max(0, pfz.due - sim.tick)) {
            bool hit_pfz = (pfz.x == m1.x && pfz.y == m1.y) || (m1.wet > 0 && cheb(pfz.x, pfz.y, m1.x, m1.y) <= 1);
            if (!hit_pfz && sim.is_water(m1.x, m1.y) && sim.is_water(pfz.x, pfz.y)) {
                auto comp = sim.water_component(pfz.x, pfz.y);
                size_t cap = std::min<size_t>(comp.size(), (size_t)pfz.power * (size_t)sim.R.freeze_cells);
                for (size_t k = 0; k < cap; ++k)
                    if (comp[k] == m1_idx) { hit_pfz = true; break; }
            }
            if (hit_pfz) fresh_danger += 68.0;
        }
    }
    for (const Shot& s : sim.shots) {
        if (s.skill == SK_STRIKE) {
            if (s.x == m1.x && s.y == m1.y) fresh_danger += 46.0;
            else if (sim.is_water(m1.x, m1.y) && sim.is_water(s.x, s.y)) {
                auto wd = sim.water_distances(s.x, s.y);
                if (wd[m1_idx] >= 0) fresh_danger += (double)sim.R.zap_damage_at(sim.R.zap_damage, wd[m1_idx]) * 1.45;
            }
        } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, m1.x, m1.y) <= 1) {
            fresh_danger += (s.x == m1.x && s.y == m1.y) ? 28.0 : 8.0;
        } else if (s.skill == SK_WATERBALL && cheb(s.x, s.y, m1.x, m1.y) <= 1) {
            fresh_danger += (s.x == m1.x && s.y == m1.y) ? 18.0 : 10.0;
            if (m1.pit_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) fresh_danger += 45.0;
        } else if (s.skill == SK_ICEBALL && cheb(s.x, s.y, m1.x, m1.y) <= 1) {
            fresh_danger += (s.x == m1.x && s.y == m1.y) ? 34.0 : 18.0;
        } else if (s.skill == SK_SPEAR && s.owner != me_seat) {
            int n = s.len();
            for (int k = s.pos + 1; k <= n; ++k) {
                auto [sx, sy] = s.at(k);
                if (sim.stops_beam(sx, sy)) break;
                if (sx == m1.x && sy == m1.y) { fresh_danger += s.dmg; break; }
            }
        }
    }
    for (const Tornado& tor : sim.tornadoes) {
        int td = cheb(tor.x, tor.y, m1.x, m1.y);
        bool enemy_tor = (sim.players[tor.owner].team != my_team);
        if (td <= 1) {
            fresh_danger += (tor.kind == TK_STORM ? 50.0 : (tor.kind == TK_FIRE ? 42.0 : (enemy_tor ? 30.0 : 14.0)));
            if (m1.pit_safe <= 2 && m1.tornado_push_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) fresh_danger += 72.0;
        }
    }
    sc -= fresh_danger * 2.1;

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

    // Ring inward pull
    int my_layer = sim.layer_of(m1.x, m1.y);
    if (sim.ring_layer <= sim.last_ring_layer()) {
        int dt = sim.ring_tick(sim.ring_layer) - sim.tick;
        float d0 = pf.to_safe_ring[m0_idx], d1 = pf.to_safe_ring[m1_idx];
        bool far_outside = (d0 < INF_F * 0.5f && d0 + 18.0f >= (float)dt);
        if (my_layer <= sim.ring_layer) {
            if (dt <= 14) sc -= 350.0;
            else if (dt <= 32) sc -= 145.0;
            else if (dt <= 50) sc -= 48.0;
        } else if (my_layer == sim.ring_layer + 1 && dt <= 14) {
            sc -= 26.0;
        }
        if ((my_layer <= sim.ring_layer && (dt <= 60 || far_outside)) ||
            (my_layer == sim.ring_layer + 1 && (dt <= 45 || far_outside))) {
            if (d0 < INF_F * 0.5f && d1 < INF_F * 0.5f) {
                double rw = (dt <= 24 || far_outside) ? 32.0 : 14.0;
                sc += (d0 - d1) * rw;
            }
        }
    }
    sc += std::min(my_layer, 6) * (sim.tick >= 160 ? 8.5 : 3.0);
    if (sim.ring_layer >= 5) {
        int inside_margin = std::max(0, my_layer - sim.ring_layer);
        sc += std::min(inside_margin, 3) * 24.0;
    }

    // Threat penalties (recalibrated for elem-0.19 distance-decayed water zap!)
    double lethal_w = is_adv ? 1.35 : (m1.hp <= 60 ? 3.0 : 2.3);
    double poke_w = is_adv ? 0.20 : (m1.hp <= 52 ? 1.3 : 0.80);
    if (sim.is_water(m1.x, m1.y)) {
        sc -= 10.0;
        if (enemy_bolt_near) {
            bool deep_water = (init_wi.exit_steps[m1_idx] >= 2);
            if (deep_water) sc -= (m1.hp <= 56 ? 210.0 : 115.0);
            else sc -= (m1.hp <= 56 ? 95.0 : 38.0);
        }
        sc -= init_hm.lethal_threat[m1_idx] * (lethal_w * 1.10) + init_hm.poke_threat[m1_idx] * poke_w;
    } else {
        sc -= init_hm.lethal_threat[m1_idx] * lethal_w + init_hm.poke_threat[m1_idx] * poke_w;
    }

    if (m1.pit_safe <= 2 && adjacent_to_pit(sim, m1.x, m1.y)) {
        if (closest_enemy_d <= 5) sc -= (m1.hp <= 70 ? 115.0 : 60.0);
        for (const Tornado& tor : sim.tornadoes)
            if (cheb(tor.x, tor.y, m1.x, m1.y) <= 3 && m1.tornado_push_safe <= 2) sc -= 110.0;
    }

    // Crossfire crowd avoidance in 3v3v3v3!
    if (near_enemies >= 2) {
        double crowd_pen = is_four_teams ? (m1.hp < 80 ? 140.0 : 95.0) : (m1.hp < 70 ? 95.0 : 42.0);
        sc -= (near_enemies - 1) * crowd_pen;
    }

    // 6. Strategic Dijkstra Gradients (Central Orb, Side Orbs, Water, Sources, Hunt)
    bool have_killable_target = false;
    if (m1.energy(BOLT) >= 5 || m1.energy(FIRE) >= 4 || m1.charging) {
        for (const Player& q : sim.players) {
            if (!q.alive || q.team == my_team) continue;
            int dq = cheb(m1.x, m1.y, q.x, q.y);
            bool vul = q.hp <= 68 && (q.stun > 0 || q.root > 0 || q.seat == ti.focus_seat);
            if (dq <= 10 && (q.hp <= 48 || vul)) { have_killable_target = true; break; }
        }
    }

    // Central orb (skip heavy rush if closer teammate already claimed it!)
    bool central_claimed = false;
    for (auto [cx, cy] : ti.orb_claims)
        if (cx == sim.orb_x() && cy == sim.orb_y()) central_claimed = true;

    int orb_dt = sim.orb_here ? 0 : std::max(0, sim.orb_next - sim.tick);
    if (!central_claimed && (sim.orb_here || orb_dt <= 40)) {
        float od0 = pf.to_orb[m0_idx], od1 = pf.to_orb[m1_idx];
        if (od0 < INF_F * 0.5f && od1 < INF_F * 0.5f) {
            double orb_w = is_two_teams ? 18.0 : 12.5;
            if (m1.hp < 110) orb_w *= 1.30;
            if (m1.hp < 68) orb_w *= 1.30;
            if (!sim.orb_here) orb_w *= std::max(0.32, 1.0 - orb_dt / 46.0);
            // Don't suicide into 3+ enemies at center in 3v3v3v3 opening if undergeared
            if (is_four_teams && sim.tick < 85 && near_enemies >= 2 && m1.hp < 90) orb_w *= 0.35;
            sc += (od0 - od1) * orb_w;
            if (m1.x == sim.orb_x() && m1.y == sim.orb_y() && orb_dt <= 14) sc += is_two_teams ? 125.0 : 80.0;
        }
    }

    // Twin side orbs (when low on energy and closer than central orb!)
    if (pf.best_side_orb_x >= 0 && total_en < 22) {
        float sod0 = pf.to_side_orb[m0_idx], sod1 = pf.to_side_orb[m1_idx];
        if (sod0 < INF_F * 0.5f && sod1 < INF_F * 0.5f && sod0 <= 32.0f) {
            double sow = (total_en < 12) ? 14.0 : 8.5;
            sc += (sod0 - sod1) * sow;
        }
    }

    if (m1.burning >= 5) {
        float wd0 = pf.to_water[m0_idx], wd1 = pf.to_water[m1_idx];
        bool burn_lethal = (m1.hp <= m1.burning * 2 + 26);
        if (wd0 < INF_F * 0.5f && wd1 < INF_F * 0.5f && wd0 <= (burn_lethal ? 36.0f : 25.0f))
            sc += (wd0 - wd1) * (burn_lethal ? 44.0 : 15.0);
    }

    // Source refill pull
    bool missing_bolt = (m1.find_slot(BOLT) < 0);
    bool low_en = (total_en < 14 || max_en < 5 || m1.nslots < init.R.slot_cap || (missing_bolt && sim.tick < 65));
    if (m0.find_slot(BOLT) < 0 && m1.find_slot(BOLT) >= 0) sc += 190.0;
    if (low_en) {
        float sd0 = pf.to_source[m0_idx], sd1 = pf.to_source[m1_idx];
        if (sd0 < INF_F * 0.5f && sd1 < INF_F * 0.5f) {
            double sw = (max_en < 4) ? 15.0 : (missing_bolt ? 13.0 : (total_en < 10 ? 9.5 : 5.5));
            if (have_killable_target && max_en >= 5) sw *= 0.25;
            sc += (sd0 - sd1) * sw;
        }
    }

    // Hunt / Team engagement pull
    if (alive_enemies > 0 && (max_en >= 4 || m1.charging)) {
        float hd0 = pf.to_hunt[m0_idx], hd1 = pf.to_hunt[m1_idx];
        if (hd0 < INF_F * 0.5f && hd1 < INF_F * 0.5f) {
            if (have_killable_target) {
                sc += (hd0 - hd1) * (is_two_teams ? 14.0 : 12.0);
            } else if (is_two_teams || m1.hp >= 72) {
                double hw = is_two_teams ? 6.5 : 4.2;
                sc += (hd0 - hd1) * hw;
            } else if (closest_enemy_d < 5) {
                sc -= (5 - closest_enemy_d) * 18.0;
            }
        }
    }

    return sc;
}

// ============================================================================
// Candidate Generation (Elem-0.19 + Hard Zero-FF + Shatter + 5x3 Towers)
// ============================================================================

std::vector<Candidate> generate_candidates(const Engine& e, int me_seat, const MapMeta& meta,
                                           const HazardMap& hm, const PathFields& pf, const WaterInfo& wi,
                                           const TeamIntel& ti, const std::vector<Value>& opp_base,
                                           const std::vector<std::pair<int, int>>& vel_pos) {
    std::vector<Candidate> cands;
    cands.reserve(112);
    const Player& me = e.players[me_seat];
    const int my_team = me.team;
    const bool can_cast = (me.cd <= 1);
    const bool can_move = (std::max(me.move_cd, me.root) <= 2);

    auto add = [&](Value act, float prio, int kind, int tx = -1, int ty = -1, int extra = 0,
                   int sk = 0, int st = 15, int sx = 31, int sy = 31, int sa = 0) {
        for (const Candidate& c : cands)
            if (c.kind == kind && c.tag_x == tx && c.tag_y == ty && c.tag_extra == extra) return;
        cands.push_back({std::move(act), prio, kind, tx, ty, extra, sk, st, sx, sy, sa});
    };

    // Predict 1-step positions of all players
    std::vector<std::pair<int, int>> pred_pos(e.players.size());
    std::vector<int> allies, enemies;
    for (size_t s = 0; s < e.players.size(); ++s) {
        const Player& q = e.players[s];
        pred_pos[s] = {q.x, q.y};
        if (!q.alive) continue;
        if (q.team == my_team) {
            if ((int)s != me_seat) allies.push_back((int)s);
        } else {
            enemies.push_back((int)s);
        }
        if (q.stun > 1 || q.move_cd > 1 || q.root > 1) continue;
        if (const Value* mv = opp_base[s].find("move")) {
            int d = mv->is_string() ? dir_from(mv->str_val) : -1;
            if (d >= 0) {
                int nx = q.x + DX[d], ny = q.y + DY[d];
                if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) pred_pos[s] = {nx, ny};
            }
        }
    }
    std::sort(enemies.begin(), enemies.end(), [&](int a, int b) {
        return cheb(me.x, me.y, e.players[a].x, e.players[a].y) < cheb(me.x, me.y, e.players[b].x, e.players[b].y);
    });
    const int nearest_ed = enemies.empty() ? 99 : cheb(me.x, me.y, e.players[enemies[0]].x, e.players[enemies[0]].y);
    const int my_cid = wi.comp_id[e.idx(me.x, me.y)];

    // Hard Zero-FF helper: is any ally within `rad` of (x, y) now or at pred_pos?
    auto ally_near_cell = [&](int x, int y, int rad) -> bool {
        for (int as : allies) {
            const Player& al = e.players[as];
            if (cheb(al.x, al.y, x, y) <= rad || cheb(pred_pos[as].first, pred_pos[as].second, x, y) <= rad)
                return true;
        }
        return false;
    };

    // Hard Zero-FF helper: is water component `cid` safe to zap?
    auto water_safe_to_zap = [&](int cid, bool delayed) -> bool {
        if (cid < 0) return true;
        if (wi.comp_has_me[cid] || wi.comp_allies[cid] > 0) return false;
        if (delayed && wi.comp_ally_near[cid] > 0) return false;
        for (int as : allies) {
            int pcid = wi.comp_id[e.idx(pred_pos[as].first, pred_pos[as].second)];
            if (pcid == cid) return false;
            if (delayed) {
                // Delayed 6-tick strike: block if ally is within cheb 2 of ANY cell in cid!
                const Player& al = e.players[as];
                for (int ci : wi.comp_cells[cid]) {
                    if (cheb(al.x, al.y, ci % e.w, ci / e.w) <= 2) return false;
                }
            }
        }
        if (delayed) {
            // Also block if any flying waterball or rain cloud could bridge cid to an ally!
            for (const Shot& s : e.shots) {
                if (s.skill != SK_WATERBALL) continue;
                bool touches_cid = false, touches_ally = false;
                for (int dy = -2; dy <= 2 && !touches_cid; ++dy)
                    for (int dx = -2; dx <= 2 && !touches_cid; ++dx) {
                        int nx = s.x + dx, ny = s.y + dy;
                        if (e.inside(nx, ny) && wi.comp_id[e.idx(nx, ny)] == cid) touches_cid = true;
                    }
                if (!touches_cid) continue;
                for (int as : allies)
                    if (cheb(e.players[as].x, e.players[as].y, s.x, s.y) <= 3) touches_ally = true;
                if (cheb(me.x, me.y, s.x, s.y) <= 2) touches_ally = true;
                if (touches_ally) return false;
            }
        }
        return true;
    };

    // Identify frozen / pending-freeze enemies for SHATTER coordination!
    std::vector<int> shatter_due(e.players.size(), -1); // -1=none, 0=already rooted, >0=due tick
    for (int es : enemies) {
        const Player& q = e.players[es];
        if (q.root > 1) shatter_due[es] = 0;
    }
    for (const PendingFreeze& pfz : e.pending_freezes) {
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (q.root_safe > std::max(0, pfz.due - e.tick)) continue;
            bool will_hit = (q.x == pfz.x && q.y == pfz.y) ||
                            (q.wet > 1 && cheb(q.x, q.y, pfz.x, pfz.y) <= 1) ||
                            (wi.comp_id[e.idx(q.x, q.y)] >= 0 && wi.comp_id[e.idx(q.x, q.y)] == wi.comp_id[e.idx(pfz.x, pfz.y)]);
            if (will_hit && shatter_due[es] < 0) shatter_due[es] = pfz.due;
        }
    }
    for (int ss : ti.shatter_seats) {
        if (ss >= 0 && ss < (int)e.players.size() && shatter_due[ss] < 0) shatter_due[ss] = e.tick + 2;
    }

    // Helper: check tower collapse safety & enemy count for exact 5x3 footprint
    auto eval_tower_collapse = [&](int tx, int ty, int fx, int fy, int& out_dir) -> int {
        if (!e.inside(tx, ty) || e.cell(tx, ty).t != TOWER) return -1;
        out_dir = Engine::face_towards(fx, fy, tx, ty);
        // Don't steal a tower locked by a teammate from a different direction!
        for (const auto& lt : ti.locked_towers) {
            if (lt.x == tx && lt.y == ty && lt.dir != out_dir) return -1;
        }
        auto cells53 = tower_collapse_cells(e, tx, ty, out_dir);
        int e_hits = 0;
        for (int ci : cells53) {
            int cx = ci % e.w, cy = ci / e.w;
            if (me.x == cx && me.y == cy) return -1; // never crush self!
            for (int as : allies) {
                const Player& al = e.players[as];
                if ((al.x == cx && al.y == cy) || (pred_pos[as].first == cx && pred_pos[as].second == cy))
                    return -1; // HARD BAN crushing teammate!
            }
            for (int es : enemies) {
                const Player& q = e.players[es];
                if ((q.x == cx && q.y == cy) || (pred_pos[es].first == cx && pred_pos[es].second == cy))
                    ++e_hits;
            }
        }
        return e_hits;
    };

    // 0. IDLE
    add(player::idle(), (me.chan_el >= 0) ? 74.0f : 36.0f, 0);

    // 1. MOVE
    int nav_orb_dir = pf.first_dir_me[e.idx(e.orb_x(), e.orb_y())];
    if (can_move) {
        for (int d = 0; d < 4; ++d) {
            int nx = me.x + DX[d], ny = me.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            int ni = e.idx(nx, ny), mi = e.idx(me.x, me.y);
            float mp = 68.0f;
            if (d == nav_orb_dir && (e.orb_here || e.orb_next - e.tick <= 40)) mp += 28.0f;
            if (pf.to_safe_ring[ni] < pf.to_safe_ring[mi]) mp += 18.0f;
            if (pf.to_hunt[ni] < pf.to_hunt[mi]) mp += 16.0f;
            if (pf.to_source[ni] < pf.to_source[mi]) mp += 14.0f;
            if (pf.best_side_orb_x >= 0 && pf.to_side_orb[ni] < pf.to_side_orb[mi]) mp += 14.0f;
            if (hm.cell_danger[ni] < hm.cell_danger[mi] - 5.0f) mp += 46.0f;
            float t_ni = hm.lethal_threat[ni] + hm.poke_threat[ni];
            float t_mi = hm.lethal_threat[mi] + hm.poke_threat[mi];
            if (t_ni < t_mi - 10.0f) mp += 32.0f;
            mp -= hm.cell_danger[ni] * 0.4f;
            for (auto [rx, ry] : ti.retreat_cells)
                if (nx == rx && ny == ry) mp -= 50.0f;
            add(player::move(d), mp, 1, d);
        }
    }

    // 2. DRAW elements
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.energy(el) >= e.R.energy_cap || !e.source_near(el, me.x, me.y)) continue;
        int slot_i = me.find_slot(el);
        int ev = meta.el_synergy_val[el];
        float dp = 0.0f;
        if (slot_i >= 0) {
            if (el == ICE && me.energy(ICE) >= 9 && nearest_ed <= 8) continue;
            int deficit = e.R.energy_cap - me.slot_en[slot_i];
            dp = 52.0f + deficit * 3.6f + (me.slot_en[slot_i] < 5 ? 28.0f : 0.0f);
            if (!can_cast) dp += 38.0f; // FREE refill during cast cooldown!
        } else if (me.nslots < e.R.slot_cap) {
            dp = 92.0f + ev * 0.42f;
        } else {
            int lost_el = me.slot_el[me.nslots - 1];
            int lost_en = me.slot_en[me.nslots - 1];
            int lost_v = meta.el_synergy_val[lost_el];
            if (lost_el == BOLT) continue;
            if (el == BOLT && lost_en <= 6) dp = 90.0f - lost_en * 5.0f;
            else if (lost_en <= 3 && ev >= lost_v + 12) dp = 60.0f + (ev - lost_v) * 0.45f - lost_en * 6.0f;
            else if (lost_en <= 1) dp = 52.0f;
        }
        if (dp > 10.0f) add(player::draw(el), dp, 2, el, 0, 0, SIG_DRAW_EL, 15, me.x, me.y, el);
    }

    // 3. SPEAR CHARGE (only when clear LOS or during cd — never camp behind walls!)
    bool clear_los_any = false;
    for (int es : enemies) {
        const Player& q = e.players[es];
        int d = cheb(me.x, me.y, q.x, q.y);
        bool ha = false;
        if (d > 0 && d <= 12 && clear_spear_line(e, me.x, me.y, q.x, q.y, me_seat, &ha, my_team) && !ha) {
            clear_los_any = true;
            break;
        }
    }
    bool worth_charging = (clear_los_any || (!can_cast && nearest_ed <= 9)) &&
                          hm.cell_danger[e.idx(me.x, me.y)] < 14.0f &&
                          !(e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 20 &&
                            e.layer_of(me.x, me.y) <= e.ring_layer);
    int max_want_charge = (nearest_ed >= 8) ? 6 : 4;
    if (worth_charging &&
        ((me.charging && me.charge < max_want_charge && me.energy(BOLT) >= e.R.spear_cost) ||
         (!me.charging && me.energy(BOLT) >= e.R.spear_cost * 2))) {
        float cp = 48.0f;
        if (!can_cast) cp += 48.0f;
        if (me.energy(WATER) >= e.R.jet_cost) cp += 32.0f;
        if (me.charging && me.charge < 4) cp += 26.0f;
        if (ti.focus_seat >= 0 && cheb(me.x, me.y, e.players[ti.focus_seat].x, e.players[ti.focus_seat].y) <= 12) cp += 24.0f;
        int tgt = (ti.focus_seat >= 0) ? ti.focus_seat : (enemies.empty() ? 15 : enemies[0]);
        int tx = (tgt < (int)e.players.size()) ? e.players[tgt].x : 31;
        int ty = (tgt < (int)e.players.size()) ? e.players[tgt].y : 31;
        add(player::charge(), cp, 3, 0, 0, 0, SIG_SPEAR_READY, tgt, tx, ty, std::min(7, me.charge + 2));
    }

    // 4. STEER own tornado (no cooldown! Must be within steer_range == 6!)
    if (me.energy(WIND) >= e.R.steer_cost) {
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner != me_seat) continue;
            if (cheb(me.x, me.y, tor.x, tor.y) > e.R.steer_range) break;
            for (int d = 0; d < 4; ++d) {
                int nx = tor.x + DX[d], ny = tor.y + DY[d];
                if (!e.passable(nx, ny)) continue;
                if (ally_near_cell(nx, ny, 1)) continue; // Zero-FF tornado steer!
                bool ally_pit_risk = false;
                for (int as : allies) {
                    const Player& al = e.players[as];
                    if ((adjacent_to_pit(e, al.x, al.y) && cheb(nx, ny, al.x, al.y) <= 2) ||
                        tornado_throws_into_pit(e, nx, ny, al))
                        ally_pit_risk = true;
                }
                if (ally_pit_risk) continue;
                float sp = 30.0f;
                if (tor.end - e.tick <= 12) sp += 24.0f;
                if (tor.heading != d) sp += 8.0f;
                for (int es : enemies) {
                    const Player& q = e.players[es];
                    int d0 = cheb(tor.x, tor.y, q.x, q.y);
                    int d1 = cheb(nx, ny, q.x, q.y);
                    if (d1 < d0) sp += (d1 <= 1 ? 56.0f : 22.0f);
                    if (tornado_throws_into_pit(e, nx, ny, q)) sp += 120.0f;
                }
                if (tor.kind == TK_PLAIN && (e.burning(e.cell(nx, ny)) || e.is_water(nx, ny))) sp += 24.0f;
                if (cheb(nx, ny, me.x, me.y) <= 1) sp -= 75.0f;
                if (sp >= 35.0f) add(player::steer(d), sp, 4, d);
            }
            break;
        }
    }

    if (!can_cast) return cands;

    // 5. JET & SURGE (hard Zero-FF + shatter preservation!)
    if (me.energy(WATER) >= e.R.jet_cost) {
        const bool is_surge = (me.charging && me.charge >= e.R.spear_min);
        const int volt = is_surge ? e.R.spear_damage(me.charge) : 0;
        for (int d = 0; d < 4; ++d) {
            float jp = 0.0f;
            bool ally_risk = false;
            int enemy_water_zaps = 0;
            int hit_target = 15, tower_x = -1, tower_y = -1, tower_dir = 0;
            for (int k = 1; k <= e.R.jet_range; ++k) {
                int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                if (!e.inside(cx, cy)) break;
                if (e.stops_beam(cx, cy)) {
                    if (e.cell(cx, cy).t == TOWER && e.cell(cx, cy).hp <= e.R.jet_damage + volt) {
                        int td = 0;
                        int eh = eval_tower_collapse(cx, cy, me.x, me.y, td);
                        if (eh < 0) ally_risk = true;
                        else if (eh > 0) {
                            jp += 165.0f * eh;
                            tower_x = cx; tower_y = cy; tower_dir = td;
                        }
                    }
                    break;
                }
                if (is_surge) {
                    int cid = wi.comp_id[e.idx(cx, cy)];
                    if (cid >= 0) {
                        if (!water_safe_to_zap(cid, false)) ally_risk = true;
                        else enemy_water_zaps = std::max(enemy_water_zaps, wi.comp_enemies[cid]);
                    }
                    for (int ad = 0; ad < 4; ++ad) {
                        int ax = cx + DX[ad], ay = cy + DY[ad];
                        if (!e.inside(ax, ay)) continue;
                        int acid = wi.comp_id[e.idx(ax, ay)];
                        if (acid >= 0) {
                            if (!water_safe_to_zap(acid, false)) ally_risk = true;
                            else enemy_water_zaps = std::max(enemy_water_zaps, wi.comp_enemies[acid]);
                        }
                    }
                }
                int occ = e.player_at(cx, cy);
                if (occ < 0) {
                    // Check if ally is stepping into our beam!
                    for (int as : allies)
                        if (pred_pos[as].first == cx && pred_pos[as].second == cy) { ally_risk = true; break; }
                    if (ally_risk) break;
                    for (int es : enemies)
                        if (pred_pos[es].first == cx && pred_pos[es].second == cy) { occ = es; break; }
                }
                if (occ >= 0) {
                    const Player& v = e.players[occ];
                    if (v.team != my_team) {
                        hit_target = occ;
                        PushOutcome po = sim_jet_push(e, v, d);
                        int shat = (v.root > 1) ? e.R.shatter_damage : 0;
                        int total_d = e.R.jet_damage + po.impact_dmg + volt + shat + (po.fell_pit ? e.R.pit_damage : 0);
                        // SHATTER PRESERVATION: Don't waste +12 shatter with bare 3-dmg jet if enemy is frozen & won't die!
                        if (!is_surge && v.root > 1 && v.hp > total_d && !po.fell_pit && !po.into_magma) {
                            jp = 0.0f;
                            break;
                        }
                        bool meaningful = is_surge || po.fell_pit || po.into_magma || po.impact_dmg >= 8 ||
                                          po.into_fire || v.hp <= total_d || (v.x == e.orb_x() && v.y == e.orb_y()) ||
                                          v.charging || v.chan_el >= 0;
                        if (meaningful) {
                            jp += 78.0f + po.impact_dmg * 3.2f;
                            if (po.fell_pit) jp += 180.0f;
                            if (po.into_magma) jp += (po.magma_depth >= 2 ? 145.0f : 90.0f);
                            if (po.into_fire) jp += 28.0f;
                            if (is_surge) jp += (volt + shat) * 4.2f + 65.0f;
                            if (v.hp <= total_d) jp += 165.0f;
                            if (v.charging || v.chan_el >= 0) jp += 34.0f;
                            if (occ == ti.focus_seat) jp += 28.0f;
                        } else {
                            jp += 22.0f;
                        }
                    } else {
                        ally_risk = true;
                    }
                    break;
                }
            }
            if (ally_risk) continue;
            if (is_surge && (my_cid >= 0)) continue; // never self-zap surge!
            if (is_surge && enemy_water_zaps > 0) jp += enemy_water_zaps * (volt * 4.0f + 80.0f);

            // Same-tick JET detonator for landing dry strike (0-delay!)
            for (const Shot& s : e.shots) {
                if (s.owner == me_seat && s.skill == SK_STRIKE && s.t1 == e.tick && !e.is_water(s.x, s.y) && my_cid < 0) {
                    bool wets_s = false, j_risk = false;
                    for (int k = 1; k <= e.R.jet_range; ++k) {
                        int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                        if (cx == s.x && cy == s.y) wets_s = true;
                        for (int ad = 0; ad < 4; ++ad) {
                            int ax = cx + DX[ad], ay = cy + DY[ad];
                            if (e.inside(ax, ay) && !water_safe_to_zap(wi.comp_id[e.idx(ax, ay)], false)) j_risk = true;
                        }
                        if (e.player_at(cx, cy) >= 0) break;
                    }
                    if (wets_s && !j_risk) jp = std::max(jp, 220.0f);
                }
            }

            // Self-puddle refill trick when low water and safe
            bool self_puddle_jet = false;
            if (!is_surge && jp < 20.0f && !e.source_near(WATER, me.x, me.y) && me.energy(WATER) < 8 &&
                nearest_ed >= 6 && hm.cell_danger[e.idx(me.x, me.y)] < 10.0f) {
                int ax = me.x + DX[d], ay = me.y + DY[d];
                if (e.inside(ax, ay) && !e.stops_beam(ax, ay) && e.player_at(ax, ay) < 0 &&
                    Engine::icy_ground(e.cell(ax, ay).t) && e.cell(ax, ay).ice == 0 && e.cell(ax, ay).wall == 0 &&
                    e.cell(ax, ay).burn == 0) {
                    jp = 72.0f;
                    self_puddle_jet = true;
                }
            }
            if (jp >= 20.0f) {
                if (tower_x >= 0) add(player::jet(d), jp, 5, d, 0, SK_JET, SIG_TOWER_LOCK, 15, tower_x, tower_y, tower_dir);
                else if (is_surge) add(player::jet(d), jp, 5, d, 0, SK_JET, SIG_AOE_WARN, hit_target, me.x + DX[d], me.y + DY[d], 5);
                else add(player::jet(d), jp, 5, d, self_puddle_jet ? 1 : 0, SK_JET,
                         hit_target < 15 ? SIG_WET_BOLT : 0, hit_target,
                         hit_target < 15 ? e.players[hit_target].x : 31, hit_target < 15 ? e.players[hit_target].y : 31, 0);
            }
        }
    }

    // 6. GUST (4t cd, 6/cell impact, P=2 fireball/jet/flame block, P=3 water/iceball block — Zero-FF!)
    if (me.energy(WIND) >= 1) {
        int max_p = std::min(me.energy(WIND), e.R.gust_max);
        std::vector<int> powers;
        for (int p : {1, 2, 3, 4, 6})
            if (p <= max_p) powers.push_back(p);
        if (powers.back() != max_p) powers.push_back(max_p);

        for (int pwr : powers) {
            int r = e.R.gust_radius(pwr);
            // HARD ZERO-FF: don't gust teammates inside radius (now or at pred_pos)!
            bool hits_ally = false;
            for (int as : allies)
                if (cheb(me.x, me.y, e.players[as].x, e.players[as].y) <= r ||
                    cheb(me.x, me.y, pred_pos[as].first, pred_pos[as].second) <= r) {
                    hits_ally = true;
                    break;
                }
            if (hits_ally) continue;

            float gp = 0.0f;
            int t_x = -1, t_y = -1, t_dir = 0;
            bool bad_tower = false;
            for (int dy = -r; dy <= r && !bad_tower; ++dy)
                for (int dx = -r; dx <= r && !bad_tower; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int cx = me.x + dx, cy = me.y + dy;
                    if (!e.inside(cx, cy) || e.cell(cx, cy).t != TOWER) continue;
                    int tdmg = (r + 1 - std::max(std::abs(dx), std::abs(dy))) * e.R.gust_impact;
                    if (e.cell(cx, cy).hp <= tdmg) {
                        int fd = 0;
                        int eh = eval_tower_collapse(cx, cy, me.x, me.y, fd);
                        if (eh < 0) bad_tower = true;
                        else if (eh > 0) { gp += 170.0f * eh; t_x = cx; t_y = cy; t_dir = fd; }
                    }
                }
            if (bad_tower) continue;

            for (int es : enemies) {
                const Player& q = e.players[es];
                int d = cheb(me.x, me.y, q.x, q.y);
                if (d > r) continue;
                PushOutcome po = sim_gust_push(e, me.x, me.y, pwr, q);
                gp += 46.0f + po.impact_dmg * 3.6f + (me.hp <= 55 ? 26.0f : 0.0f);
                if (po.fell_pit) gp += 185.0f;
                if (po.into_magma) gp += (po.magma_depth >= 2 ? 150.0f : 96.0f);
                if (po.into_fire) gp += 28.0f;
                if (q.hp <= po.impact_dmg + (po.fell_pit ? e.R.pit_damage : 0)) gp += 160.0f;
                if (q.charging || q.chan_el >= 0) gp += 32.0f;
            }
            for (const Shot& s : e.shots) {
                if (s.owner == me_seat || e.players[s.owner].team == my_team) continue;
                if (pwr < e.shot_weight(s)) continue;
                auto [bx, by] = (s.skill == SK_SPEAR) ? s.at(s.pos) : e.ball_at(s, e.tick);
                if (cheb(me.x, me.y, bx, by) <= r) {
                    gp += (s.skill == SK_SPEAR ? 105.0f : 78.0f);
                    if (me.root > 1) gp += 95.0f; // emergency deflect while rooted to avoid +12 shatter!
                }
            }
            for (const Tornado& tor : e.tornadoes) {
                int td = cheb(me.x, me.y, tor.x, tor.y);
                if (e.players[tor.owner].team != my_team && td <= r) {
                    gp += (td <= 2 ? 95.0f : 60.0f) + pwr * 10.0f;
                    bool kills_tor = (pwr * e.R.gust_cut >= tor.end - e.tick);
                    if (!kills_tor && (tor.x != me.x || tor.y != me.y)) {
                        int sx = tor.x > me.x ? 1 : (tor.x < me.x ? -1 : 0);
                        int sy = tor.y > me.y ? 1 : (tor.y < me.y ? -1 : 0);
                        int cx = tor.x, cy = tor.y;
                        for (int k = 0; k < r + 1 - td; ++k) {
                            int nx = cx + sx, ny = cy + sy;
                            if (!e.inside(nx, ny)) break;
                            int tt = e.cell(nx, ny).t;
                            if (tt == PIT || tt == MAGMA) { kills_tor = true; break; }
                            if (!e.passable(nx, ny)) break;
                            cx = nx; cy = ny;
                        }
                    }
                    if (kills_tor) gp += 120.0f;
                }
            }
            if (me.wet > 1 && pwr == 1) {
                if ((hm.lethal_threat[e.idx(me.x, me.y)] + hm.poke_threat[e.idx(me.x, me.y)]) > 15.0f) gp += 38.0f;
                // Dry off when wet near enemy ICE & vulnerable to freeze+shatter
                if (me.root == 0 && me.root_safe <= 3 && me.hp <= 72) {
                    for (int es : enemies)
                        if (e.players[es].energy(ICE) >= 1 && cheb(me.x, me.y, e.players[es].x, e.players[es].y) <= 6) {
                            gp += 54.0f;
                            break;
                        }
                }
                // GENIUS COUNTER: gust(1) dries self BEFORE freeze_phase! Defuses 3x3 wet freeze!
                for (const PendingFreeze& pfz : e.pending_freezes) {
                    if (pfz.due <= e.tick + 2 && me.root == 0 && me.root_safe <= 2 &&
                        cheb(me.x, me.y, pfz.x, pfz.y) == 1 && !e.is_water(me.x, me.y)) {
                        gp += 125.0f;
                    }
                }
            }
            if (gp >= 30.0f) {
                if (t_x >= 0) add(player::gust(pwr), gp - pwr * 2.0f, 5, pwr, 0, SK_GUST, SIG_TOWER_LOCK, 15, t_x, t_y, t_dir);
                else add(player::gust(pwr), gp - pwr * 2.0f, 5, pwr, 0, SK_GUST);
            }
        }
    }

    // 7. CHAIN LIGHTNING (range 5, 10 dmg + 75% hops + wet paralysis + shatter! Hard Zero-FF on water!)
    if (me.energy(BOLT) >= e.R.chain_cost) {
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.chain_range) continue;
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            if (q_cid >= 0 && !water_safe_to_zap(q_cid, false)) continue;
            // Also check potential hop targets standing in ally-occupied water!
            bool hop_ff = false;
            for (int es2 : enemies) {
                if (es2 == es) continue;
                const Player& q2 = e.players[es2];
                if (cheb(q.x, q.y, q2.x, q2.y) <= e.R.chain_jump) {
                    int cid2 = wi.comp_id[e.idx(q2.x, q2.y)];
                    if (cid2 >= 0 && !water_safe_to_zap(cid2, false)) { hop_ff = true; break; }
                }
            }
            if (hop_ff) continue;
            int shat = (q.root > 1) ? e.R.shatter_damage : 0;
            float cp = 82.0f + shat * 4.5f;
            if (q.hp <= e.R.chain_damage + shat) cp += 260.0f; // instant wall-piercing execution!
            else if (q.hp <= 26) cp += 140.0f;
            if (ball_blocked_by_wall(e, me.x, me.y, q.x, q.y)) cp += 55.0f; // CHAIN ignores ice walls!
            if ((q.wet > 1 || q_cid >= 0) && q.paralysis_safe <= 1) cp += 64.0f;
            if (q_cid >= 0) cp += wi.comp_enemies[q_cid] * 42.0f;
            if (es == ti.focus_seat) cp += 32.0f;
            for (int es2 : enemies)
                if (es2 != es && cheb(q.x, q.y, e.players[es2].x, e.players[es2].y) <= e.R.chain_jump) cp += 36.0f;
            add(player::chain(es), cp, 5, es, 0, SK_CHAIN, SIG_FOCUS, es, q.x, q.y, 0);
        }
    }

    // 8. SPEAR (KING WEAPON: range 6+c, dmg 4+5c, speed 1+c/2, +12 SHATTER, 35-HP TOWER ONE-SHOT!)
    if (me.charging && me.charge >= e.R.spear_min) {
        int rng = e.R.spear_range(me.charge);
        int dmg = e.R.spear_damage(me.charge);
        int spd = e.R.spear_speed(me.charge);

        for (int es : enemies) {
            const Player& q = e.players[es];
            int q_cid = wi.comp_id[e.idx(q.x, q.y)];
            auto try_spear = [&](int tx, int ty, float bonus) {
                int d = cheb(me.x, me.y, tx, ty);
                bool hits_ally = false;
                if (d <= 0 || d > rng || !clear_spear_line(e, me.x, me.y, tx, ty, me_seat, &hits_ally, my_team) || hits_ally) return;
                // Also ensure no ally's predicted OR velocity position steps onto our spear line!
                Shot ts; ts.x0 = me.x; ts.y0 = me.y; ts.x = tx; ts.y = ty;
                for (int k = 1; k <= d; ++k) {
                    auto [sx, sy] = ts.at(k);
                    for (int as : allies)
                        if ((pred_pos[as].first == sx && pred_pos[as].second == sy) ||
                            (vel_pos[as].first == sx && vel_pos[as].second == sy))
                            return;
                }
                int t_cid = wi.comp_id[e.idx(tx, ty)];
                if (t_cid >= 0 && !water_safe_to_zap(t_cid, d > spd)) return;
                int arrive_tick = e.tick + (d + spd - 1) / spd;
                bool triggers_shatter = (q.root > (arrive_tick - e.tick)) || (shatter_due[es] > 0 && arrive_tick >= shatter_due[es]);
                int eff_dmg = dmg + (triggers_shatter ? e.R.shatter_damage : 0);
                float sp = 92.0f + eff_dmg * 2.8f + bonus;
                if (triggers_shatter) sp += 95.0f; // MASSIVE team shatter payoff!
                if (d <= spd || q.root > 1 || q.stun > 1 || q.chan_el >= 0 || q.charging) sp += 72.0f;
                if ((q.wet > 1 || t_cid >= 0) && q.paralysis_safe <= 1) sp += 44.0f;
                if (q.hp <= eff_dmg) sp += 170.0f;
                if (es == ti.focus_seat) sp += 38.0f;
                add(player::spear(tx, ty), sp, 5, tx, ty, SK_SPEAR, SIG_AOE_WARN, es, tx, ty, 1);
            };
            try_spear(q.x, q.y, 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_spear(pred_pos[es].first, pred_pos[es].second, 12.0f);

            // Shoot nearest clear water cell of enemy's water component!
            if (q_cid >= 0 && water_safe_to_zap(q_cid, false)) {
                int best_wx = -1, best_wy = -1, best_wd = 999;
                for (int ci : wi.comp_cells[q_cid]) {
                    int wx = ci % e.w, wy = ci / e.w;
                    int wd = cheb(me.x, me.y, wx, wy);
                    bool ha = false;
                    if (wd > 0 && wd <= rng && wd < best_wd && clear_spear_line(e, me.x, me.y, wx, wy, me_seat, &ha, my_team) && !ha) {
                        best_wd = wd; best_wx = wx; best_wy = wy;
                    }
                }
                if (best_wx >= 0) {
                    float sp = 130.0f + dmg * 3.0f + wi.comp_enemies[q_cid] * 48.0f + (best_wd <= spd ? 78.0f : 24.0f);
                    add(player::spear(best_wx, best_wy), sp, 5, best_wx, best_wy, SK_SPEAR, SIG_AOE_WARN, es, best_wx, best_wy, 1);
                }
            }
        }
        // 5x3 Tower collapse with Spear (includes burning towers close to dying!)
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                const Cell& tc = e.cell(x, y);
                if (tc.t != TOWER || tc.hp > dmg + (tc.burn > 0 ? 4 : 0)) continue;
                int d = cheb(me.x, me.y, x, y);
                bool ha = false;
                if (d == 0 || d > rng || !clear_spear_line(e, me.x, me.y, x, y, me_seat, &ha, my_team) || ha) continue;
                int fd = 0;
                int eh = eval_tower_collapse(x, y, me.x, me.y, fd);
                if (eh > 0) add(player::spear(x, y), 185.0f * eh, 5, x, y, SK_SPEAR, SIG_TOWER_LOCK, 15, x, y, fd);
            }
    }

    // 9. STRIKE (water-zap + rain-combo + rooted/shatter + 5x3 towers + storm tornado! Hard Zero-FF!)
    if (me.energy(BOLT) >= e.R.cost[BOLT]) {
        // A) Enemy in connected water (pick cell CLOSEST to enemy for 100% 30-dmg + 2t paralysis!)
        for (size_t cid = 0; cid < wi.comp_cells.size(); ++cid) {
            if (wi.comp_enemies[cid] == 0 || !water_safe_to_zap((int)cid, true)) continue;
            int tx = -1, ty = -1, best_ed = 999;
            for (int ci : wi.comp_cells[cid]) {
                int wx = ci % e.w, wy = ci / e.w;
                if (cheb(me.x, me.y, wx, wy) > e.R.range[BOLT]) continue;
                int ed = 999;
                for (int es : enemies)
                    if (wi.comp_id[e.idx(e.players[es].x, e.players[es].y)] == (int)cid)
                        ed = std::min(ed, cheb(wx, wy, e.players[es].x, e.players[es].y));
                if (ed < best_ed) { best_ed = ed; tx = wx; ty = wy; }
            }
            if (tx >= 0) {
                float sp = 105.0f + wi.comp_enemies[cid] * 48.0f + (best_ed <= 3 ? 35.0f : 0.0f);
                for (int es : enemies) {
                    const Player& q = e.players[es];
                    if (wi.comp_id[e.idx(q.x, q.y)] == (int)cid) {
                        int depth = wi.exit_steps[e.idx(q.x, q.y)];
                        if (depth >= 2 || q.root >= 5 || q.stun >= 2 || q.move_cd >= 4) sp += 95.0f;
                        if (q.hp <= e.R.zap_damage + (q.root >= 6 ? e.R.shatter_damage : 0)) sp += 125.0f;
                    }
                }
                add(player::strike(tx, ty), sp, 5, tx, ty, SK_STRIKE, SIG_AOE_WARN, 15, tx, ty, 0);
            }
        }
        // B) Direct / rooted / shatter / active-or-gathering rain / focus strikes
        for (int es : enemies) {
            const Player& q = e.players[es];
            auto try_strike = [&](int tx, int ty, float lead_bonus) {
                if (!e.inside(tx, ty)) return;
                int d = cheb(me.x, me.y, tx, ty);
                if (d > e.R.range[BOLT] || d == 0) return;
                if (ally_near_cell(tx, ty, 0)) return; // never strike ally tile!
                int t_cid = wi.comp_id[e.idx(tx, ty)];
                if (t_cid >= 0 && !water_safe_to_zap(t_cid, true)) return;
                // Check if gathering/active rain covers (tx, ty) at tick+6!
                bool in_rain_at_land = false;
                for (const Rain& r : e.rains) {
                    if (r.t0 <= e.tick + e.R.bolt_delay && r.end > e.tick + e.R.bolt_delay &&
                        cheb(r.x, r.y, tx, ty) <= e.R.rain_radius) {
                        in_rain_at_land = true;
                        // Hard Zero-FF: check no ally in that 5x5 rain!
                        if (ally_near_cell(r.x, r.y, e.R.rain_radius) || cheb(me.x, me.y, r.x, r.y) <= e.R.rain_radius)
                            return;
                    }
                }
                bool guaranteed = (q.root >= 6) || (q.stun >= 4) || (shatter_due[es] > 0 && shatter_due[es] <= e.tick + 6);
                bool can_jet_det = (me.energy(WATER) >= e.R.jet_cost && (tx == me.x || ty == me.y) &&
                                    d <= e.R.jet_range && d >= 2 && my_cid < 0 && !ally_near_cell(tx, ty, 1));
                if (!guaranteed && !in_rain_at_land && !can_jet_det && t_cid < 0 && q.hp > e.R.strike_damage &&
                    me.energy(BOLT) <= e.R.cost[BOLT] + 1)
                    return;
                float sp = 56.0f + lead_bonus;
                if (guaranteed) sp += 125.0f;
                if (in_rain_at_land) sp += 130.0f;
                if (can_jet_det) sp += 85.0f;
                if (es == ti.focus_seat) sp += 26.0f;
                if (ball_blocked_by_wall(e, me.x, me.y, tx, ty)) sp += 28.0f; // STRIKE ignores ice walls!
                if (q.hp <= e.R.strike_damage + (guaranteed ? e.R.shatter_damage : 0)) sp += 90.0f;
                add(player::strike(tx, ty), sp, 5, tx, ty, SK_STRIKE, SIG_AOE_WARN, es, tx, ty, 0);
            };
            try_strike(q.x, q.y, 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_strike(pred_pos[es].first, pred_pos[es].second, 12.0f);
            if (vel_pos[es].first != q.x || vel_pos[es].second != q.y)
                try_strike(vel_pos[es].first, vel_pos[es].second, 10.0f);
        }
        // C) 5x3 Tower collapse with Strike (30 dmg + IGNITES tower -> even a FULL 35-HP tower collapses 3 ticks later!)
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                const Cell& tc = e.cell(x, y);
                if (tc.t != TOWER || tc.hp > e.R.strike_damage + 6) continue;
                if (cheb(me.x, me.y, x, y) > e.R.range[BOLT]) continue;
                int fd = 0;
                int eh = eval_tower_collapse(x, y, me.x, me.y, fd);
                if (eh > 0) {
                    float prio = (tc.hp <= e.R.strike_damage) ? (185.0f * eh) : (145.0f * eh);
                    add(player::strike(x, y), prio, 5, x, y, SK_STRIKE, SIG_TOWER_LOCK, 15, x, y, fd);
                }
            }
        // D) Storm tornado upgrade (any cell within cheb<=1 of tornado center!)
        for (const Tornado& tor : e.tornadoes) {
            if (tor.owner == me_seat && tor.kind != TK_STORM &&
                cheb(me.x, me.y, tor.x, tor.y) <= e.R.range[BOLT] && tor.end - e.tick >= 18) {
                for (int es : enemies)
                    if (cheb(tor.x, tor.y, e.players[es].x, e.players[es].y) <= 3 && !ally_near_cell(tor.x, tor.y, 1)) {
                        add(player::strike(tor.x, tor.y), 74.0f, 5, tor.x, tor.y, SK_STRIKE, SIG_AOE_WARN, es, tor.x, tor.y, 0);
                        break;
                    }
            }
        }
    }

    // 10. FREEZE (3-tick delay! Respect root_safe <= 3, freeze waterballs at ball_at(t+3) ONLY when landing near enemy & away from us/allies!)
    if (me.energy(ICE) >= 1) {
        int ice_en = me.energy(ICE);
        // A) Convert flying waterball -> 20-dmg + 3x3-freeze ICEBALL!
        // CRITICAL SAFETY: NEVER freeze a waterball whose landing cell (s.x, s.y) is within cheb<=2 of self or ally!
        for (const Shot& s : e.shots) {
            if (s.skill != SK_WATERBALL || s.t1 < e.tick + e.R.freeze_delay) continue;
            if (cheb(s.x, s.y, me.x, me.y) <= 2 || ally_near_cell(s.x, s.y, 2)) continue;
            bool hits_enemy = false;
            for (int es : enemies)
                if (cheb(e.players[es].x, e.players[es].y, s.x, s.y) <= 1 ||
                    cheb(pred_pos[es].first, pred_pos[es].second, s.x, s.y) <= 1)
                    hits_enemy = true;
            if (!hits_enemy) continue;
            auto [bx, by] = e.ball_at(s, e.tick + e.R.freeze_delay);
            if (cheb(me.x, me.y, bx, by) <= e.R.range[ICE] + 1) {
                int tx = std::clamp(bx, me.x - e.R.range[ICE], me.x + e.R.range[ICE]);
                int ty = std::clamp(by, me.y - e.R.range[ICE], me.y + e.R.range[ICE]);
                if (e.inside(tx, ty) && cheb(tx, ty, bx, by) <= 1 && cheb(me.x, me.y, tx, ty) <= e.R.range[ICE] &&
                    !ally_near_cell(tx, ty, 1) && !(tx == me.x && ty == me.y) &&
                    !(me.wet > 1 && cheb(me.x, me.y, tx, ty) <= 1)) {
                    add(player::freeze(tx, ty, 1), 132.0f, 5, tx, ty, SK_FREEZE * 16 + 1, SIG_FREEZE_SHATTER, 15, s.x, s.y, 1);
                }
            }
        }
        // B) Root enemies for +12 SHATTER & trap (check root <= 3 && root_safe <= 3!)
        // Don't waste turns casting long-range freeze while burning to death at critical HP!
        bool critical_burn = (me.burning >= 6 && me.hp <= me.burning * 2 + 18);
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (q.root > 3 || q.root_safe > 3) continue;
            if (critical_burn && cheb(me.x, me.y, q.x, q.y) > 3) continue;
            auto try_fz = [&](int tx, int ty, float lead_b) {
                if (!e.inside(tx, ty) || cheb(me.x, me.y, tx, ty) > e.R.range[ICE]) return;
                if (cheb(me.x, me.y, tx, ty) <= 1 && me.wet > 1) return;
                if (ally_near_cell(tx, ty, 1)) return; // Zero-FF freeze!
                // CRITICAL SAFETY: don't accidentally convert a flying waterball aimed near self/ally into an FF iceball!
                for (const Shot& ws : e.shots) {
                    if (ws.skill != SK_WATERBALL || ws.t1 < e.tick + e.R.freeze_delay) continue;
                    auto [bx, by] = e.ball_at(ws, e.tick + e.R.freeze_delay);
                    if (cheb(bx, by, tx, ty) <= 1 && (cheb(ws.x, ws.y, me.x, me.y) <= 2 || ally_near_cell(ws.x, ws.y, 2)))
                        return;
                }
                int t_cid = wi.comp_id[e.idx(tx, ty)];
                if (t_cid >= 0 && (wi.comp_allies[t_cid] > 0 || wi.comp_has_me[t_cid])) return;
                bool ring_trap = (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 12 &&
                                  e.layer_of(tx, ty) <= e.ring_layer);
                float fp = 40.0f + lead_b;
                if (q.wet > 3) fp += 62.0f; // 100% undodgeable 3x3 wet freeze!
                if (t_cid >= 0) fp += 52.0f; // connected water freeze!
                if (e.cell(tx, ty).t == MAGMA || e.cell(tx, ty).burn > 0 || ring_trap) fp += 95.0f;
                if (q.move_cd > 1 || q.stun > 1 || q.chan_el >= 0 || q.charging) fp += 36.0f;
                if (ball_blocked_by_wall(e, me.x, me.y, tx, ty)) fp += 32.0f; // FREEZE ignores ice walls!
                if (es == ti.focus_seat) fp += 32.0f;
                bool shatter_ready = (me.energy(FIRE) >= e.R.cost[FIRE] || me.energy(BOLT) >= e.R.cost[BOLT]);
                for (int as : allies)
                    if (cheb(e.players[as].x, e.players[as].y, tx, ty) <= 8 &&
                        (e.players[as].energy(BOLT) >= 4 || e.players[as].energy(FIRE) >= 4 || e.players[as].charging))
                        shatter_ready = true;
                if (shatter_ready) fp += 38.0f;
                add(player::freeze(tx, ty, 1), fp, 5, tx, ty, SK_FREEZE * 16 + 1, SIG_FREEZE_SHATTER, es, tx, ty, 1);
                if (t_cid >= 0 && ice_en >= 2) {
                    int p2 = std::min(ice_en, 4);
                    add(player::freeze(tx, ty, p2), fp + 18.0f, 5, tx, ty, SK_FREEZE * 16 + p2, SIG_FREEZE_SHATTER, es, tx, ty, 1);
                }
            };
            try_fz(q.x, q.y, q.wet > 3 ? 14.0f : 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_fz(pred_pos[es].first, pred_pos[es].second, 10.0f);
        }
        // C) Self-insulation on lake ONLY when strike lands >= tick+3 on another cell of our lake
        if (my_cid >= 0 && me.root == 0 && me.root_safe <= 3) {
            bool real_zap = false;
            for (const Shot& s : e.shots) {
                if (s.skill == SK_STRIKE && s.t1 >= e.tick + e.R.freeze_delay && s.t1 <= e.tick + 6 &&
                    (s.x != me.x || s.y != me.y) && wi.comp_id[e.idx(s.x, s.y)] == my_cid)
                    real_zap = true;
            }
            if (real_zap) add(player::freeze(me.x, me.y, 1), 92.0f, 5, me.x, me.y, SK_FREEZE * 16 + 1);
        }
    }

    // 11. FLAME (4-range + MOVE-WHILE-FLAMING `flame(dir, move_dir)`! Hard Zero-FF!)
    if (me.energy(FIRE) >= e.R.flame_cost) {
        auto eval_flame_from = [&](int fx, int fy, int d, int move_d) {
            float fp = 0.0f;
            bool hits_ally = false;
            for (int k = 1; k <= e.R.flame_range; ++k) {
                int cx = fx + DX[d] * k, cy = fy + DY[d] * k;
                if (!e.inside(cx, cy)) break;
                const Cell& c = e.cell(cx, cy);
                if (c.wall > 0) { fp += 26.0f; break; }
                if (c.t == WOOD || c.t == TOWER) {
                    if (e.flammable(c) && c.t == TOWER) {
                        int fd = 0;
                        int eh = eval_tower_collapse(cx, cy, fx, fy, fd);
                        if (eh > 0) fp += 44.0f * eh;
                    }
                    break;
                }
                if (e.stops_beam(cx, cy)) break;
                for (int as : allies) {
                    const Player& al = e.players[as];
                    if ((al.x == cx && al.y == cy) || (pred_pos[as].first == cx && pred_pos[as].second == cy) ||
                        (vel_pos[as].first == cx && vel_pos[as].second == cy) ||
                        (std::abs(al.x - cx) + std::abs(al.y - cy) == 1 && al.move_cd <= 1))
                        hits_ally = true;
                }
                if (hits_ally) break;
                int occ = e.player_at(cx, cy);
                if (occ < 0) {
                    for (int es : enemies)
                        if (pred_pos[es].first == cx && pred_pos[es].second == cy) { occ = es; break; }
                }
                if (occ >= 0 && e.players[occ].team != my_team) {
                    const Player& v = e.players[occ];
                    fp += 86.0f + (v.burning == 0 ? 28.0f : 0.0f) + (v.root > 1 || v.stun > 1 ? 36.0f : 0.0f);
                    if (v.hp <= 18) fp += 105.0f;
                    if (occ == ti.focus_seat) fp += 25.0f;
                }
            }
            if (!hits_ally && fp >= 28.0f) {
                if (move_d >= 0) {
                    int ni = e.idx(fx, fy), mi = e.idx(me.x, me.y);
                    if (hm.cell_danger[ni] < hm.cell_danger[mi] - 4.0f) fp += 35.0f;
                    fp -= hm.cell_danger[ni] * 0.4f;
                    add(player::flame(d, move_d), fp + 12.0f, 5, d, move_d + 1, SK_FLAME);
                } else {
                    add(player::flame(d), fp, 5, d, 0, SK_FLAME);
                }
            }
        };
        for (int d = 0; d < 4; ++d) eval_flame_from(me.x, me.y, d, -1);
        // Move-while-flaming!
        if (can_move) {
            for (int md = 0; md < 4; ++md) {
                int nx = me.x + DX[md], ny = me.y + DY[md];
                if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || e.cell(nx, ny).t == MAGMA) continue;
                for (int d = 0; d < 4; ++d) eval_flame_from(nx, ny, d, md);
            }
        }
    }

    // 12. FIREBALL (3x3 ignite, 12 direct + 12 SHATTER = 24, tower killer! Hard Zero-FF!)
    if (me.energy(FIRE) >= e.R.cost[FIRE]) {
        int considered = 0;
        for (int es : enemies) {
            if (considered >= 4) break;
            const Player& q = e.players[es];
            int d = cheb(me.x, me.y, q.x, q.y);
            if (d > e.R.range[FIRE]) continue;
            ++considered;
            auto try_fb = [&](int tx, int ty, float bonus) {
                int dd = cheb(me.x, me.y, tx, ty);
                if (dd > e.R.range[FIRE] || dd <= 1) return;
                if (ally_near_cell(tx, ty, 1)) return; // HARD ZERO-FF 3x3!
                // CRITICAL elem-0.19 FIX: don't waste fireballs into enemy ice walls!
                if (ball_blocked_by_wall(e, me.x, me.y, tx, ty)) {
                    // For a critical low-HP enemy behind an ice wall, try an UNBLOCKED adjacent cell for 3x3 burn + wall melt!
                    if (q.hp <= 28) {
                        for (int ad = 0; ad < 4; ++ad) {
                            int ax = tx + DX[ad], ay = ty + DY[ad];
                            int adist = cheb(me.x, me.y, ax, ay);
                            if (e.inside(ax, ay) && adist >= 2 && adist <= e.R.range[FIRE] &&
                                !ally_near_cell(ax, ay, 1) && !ball_blocked_by_wall(e, me.x, me.y, ax, ay)) {
                                add(player::fireball(ax, ay), 78.0f, 5, ax, ay, SK_FIREBALL, SIG_FOCUS, es, tx, ty, 0);
                            }
                        }
                    }
                    add(player::fireball(tx, ty), 24.0f, 5, tx, ty, SK_FIREBALL); // low prio wall-melt only
                    return;
                }
                int arrive_tick = e.tick + std::max(1, dd);
                bool shat = (q.root >= dd) || (shatter_due[es] > 0 && arrive_tick >= shatter_due[es]);
                float fp = 62.0f + bonus + (dd <= 2 ? 32.0f : (dd <= 4 ? 14.0f : 0.0f));
                if (shat) fp += 115.0f; // 24-dmg shatter burst!
                if (q.stun >= dd) fp += 75.0f;
                if (q.chan_el >= 0 || q.charging) fp += 40.0f;
                if (e.cell(tx, ty).t == GRASS) fp += 16.0f;
                if (q.hp <= e.R.fire_hit_damage + (shat ? e.R.shatter_damage : 0)) fp += 95.0f;
                if (es == ti.focus_seat) fp += 30.0f;
                add(player::fireball(tx, ty), fp, 5, tx, ty, SK_FIREBALL, SIG_FOCUS, es, tx, ty, 0);
            };
            try_fb(q.x, q.y, 0.0f);
            if (pred_pos[es].first != q.x || pred_pos[es].second != q.y)
                try_fb(pred_pos[es].first, pred_pos[es].second, 12.0f);
        }
        // 5x3 Tower collapse & burning-tower priming with Fireball (12 dmg + 2/tick burn!)
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                const Cell& tc = e.cell(x, y);
                if (tc.t != TOWER) continue;
                int dd = cheb(me.x, me.y, x, y);
                if (dd <= 1 || dd > e.R.range[FIRE] || ally_near_cell(x, y, 1) || ball_blocked_by_wall(e, me.x, me.y, x, y)) continue;
                int fd = 0;
                int eh = eval_tower_collapse(x, y, me.x, me.y, fd);
                if (eh <= 0) continue;
                if (tc.hp <= e.R.fire_hit_damage + (tc.burn > 0 ? 4 : 0)) {
                    add(player::fireball(x, y), 185.0f * eh, 5, x, y, SK_FIREBALL, SIG_TOWER_LOCK, 15, x, y, fd);
                } else if (tc.hp <= 22 && !ally_near_cell(x, y, 5)) {
                    add(player::fireball(x, y), 78.0f + 42.0f * eh, 5, x, y, SK_FIREBALL, SIG_TOWER_LOCK, 15, x, y, fd);
                }
            }
    }

    // 13. WATERBALL (BUFFED: 5x5 puddle, 3x3 8/4 dmg + 1-cell push + PIT KILLS + SHATTER! Hard Zero-FF!)
    if (me.energy(WATER) >= e.R.cost[WATER]) {
        // A) Self-extinguish when burning far from water (or critically burning to death!)
        bool burn_crit = (me.burning >= 8 && me.hp <= me.burning * 2 + 22);
        if ((me.burning >= 15 || burn_crit) && !e.is_water(me.x, me.y) &&
            (burn_crit || pf.to_water[e.idx(me.x, me.y)] > 10.0f) && !ally_near_cell(me.x, me.y, 1)) {
            add(player::waterball(me.x, me.y), burn_crit ? 138.0f : 82.0f, 5, me.x, me.y, SK_WATERBALL);
        }
        // B) Pit-push waterballs & combat waterballs
        for (int es : enemies) {
            const Player& q = e.players[es];
            int d = cheb(me.x, me.y, q.x, q.y);
            if (d > e.R.range[WATER] + 1) continue;
            // Pit-kill adjacent placement!
            if (q.pit_safe <= 1 && q.root <= 1 && adjacent_to_pit(e, q.x, q.y)) {
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int wx = q.x + dx, wy = q.y + dy;
                        int wd = cheb(me.x, me.y, wx, wy);
                        if (!e.inside(wx, wy) || wd <= 1 || wd > e.R.range[WATER] || ally_near_cell(wx, wy, 1) ||
                            ball_blocked_by_wall(e, me.x, me.y, wx, wy)) continue;
                        PushOutcome po = sim_waterball_push(e, me.x, me.y, wx, wy, q);
                        if (po.fell_pit) {
                            add(player::waterball(wx, wy), 175.0f, 5, wx, wy, SK_WATERBALL, SIG_AOE_WARN, es, wx, wy, 3);
                        }
                    }
            }
            if (d >= 2 && d <= e.R.range[WATER] && !ally_near_cell(q.x, q.y, 1) &&
                !ball_blocked_by_wall(e, me.x, me.y, q.x, q.y)) {
                int arrive_tick = e.tick + std::max(1, d);
                bool shat = (q.root >= d) || (shatter_due[es] > 0 && arrive_tick >= shatter_due[es]);
                PushOutcome po = sim_waterball_push(e, me.x, me.y, q.x, q.y, q);
                float wp = 64.0f + po.impact_dmg * 3.0f;
                if (po.fell_pit) wp += 165.0f;
                if (po.into_magma) wp += 85.0f;
                if (shat && q.hp <= e.R.water_hit_damage + po.impact_dmg + e.R.shatter_damage) wp += 130.0f;
                else if (shat) wp += 28.0f;
                if (q.charging || q.chan_el >= 0) wp += 42.0f;
                if (q.wet <= 4) wp += 24.0f;
                if (es == ti.focus_seat) wp += 24.0f;
                // Bonus if multiple enemies inside 3x3!
                for (int es2 : enemies)
                    if (es2 != es && cheb(q.x, q.y, e.players[es2].x, e.players[es2].y) <= 1) wp += 45.0f;
                add(player::waterball(q.x, q.y), wp, 5, q.x, q.y, SK_WATERBALL, SIG_AOE_WARN, es, q.x, q.y, 3);
            }
        }
        // C) 5x3 Tower collapse with Waterball (8 dmg!)
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (e.cell(x, y).t != TOWER || e.cell(x, y).hp > e.R.water_hit_damage) continue;
                int dd = cheb(me.x, me.y, x, y);
                if (dd <= 1 || dd > e.R.range[WATER] || ally_near_cell(x, y, 1) || ball_blocked_by_wall(e, me.x, me.y, x, y)) continue;
                int fd = 0;
                int eh = eval_tower_collapse(x, y, me.x, me.y, fd);
                if (eh > 0) add(player::waterball(x, y), 170.0f * eh, 5, x, y, SK_WATERBALL, SIG_TOWER_LOCK, 15, x, y, fd);
            }
    }

    // 14. RAIN (6 water, 4-tick delay, 5x5 cloud! Team combo with ally strike at t+4 + area denial!)
    if (me.energy(WATER) >= e.R.rain_cost) {
        // A) TEAM COMBO: Teammate cast STRIKE landing in 4 ticks (s.t1 == tick + 4) -> cast RAIN now so it starts at s.t1!!
        for (const Shot& s : e.shots) {
            if (s.skill != SK_STRIKE || e.players[s.owner].team != my_team) continue;
            if (s.t1 != e.tick + e.R.rain_delay || e.is_water(s.x, s.y)) continue;
            if (cheb(me.x, me.y, s.x, s.y) > e.R.rain_range) continue;
            if (cheb(me.x, me.y, s.x, s.y) <= e.R.rain_radius || ally_near_cell(s.x, s.y, e.R.rain_radius)) continue;
            int e_in = 0;
            for (int es : enemies)
                if (cheb(e.players[es].x, e.players[es].y, s.x, s.y) <= e.R.rain_radius) ++e_in;
            if (e_in > 0) {
                add(player::rain(s.x, s.y), 195.0f + e_in * 65.0f, 5, s.x, s.y, SK_RAIN, SIG_AOE_WARN, 15, s.x, s.y, 2);
            }
        }
        // B) Proactive 5x5 rain on enemy cluster / rooted enemy (when we or ally have BOLT/ICE, Zero-FF!)
        bool team_has_bolt_or_ice = (me.energy(BOLT) >= 5 || me.energy(ICE) >= 1);
        for (int as : allies)
            if (e.players[as].energy(BOLT) >= 5 || e.players[as].energy(ICE) >= 1) team_has_bolt_or_ice = true;
        if (team_has_bolt_or_ice) {
            for (int es : enemies) {
                const Player& q = e.players[es];
                int d = cheb(me.x, me.y, q.x, q.y);
                if (d > e.R.rain_range || d <= e.R.rain_radius) continue;
                if (ally_near_cell(q.x, q.y, e.R.rain_radius)) continue;
                float rp = 58.0f;
                for (int es2 : enemies)
                    if (es2 != es && cheb(q.x, q.y, e.players[es2].x, e.players[es2].y) <= 2) rp += 38.0f;
                if (q.root >= 4 || q.stun >= 2) rp += 28.0f;
                add(player::rain(q.x, q.y), rp, 5, q.x, q.y, SK_RAIN, SIG_AOE_WARN, es, q.x, q.y, 2);
                break;
            }
        }
    }

    // 15. TORNADO (Zero-FF!)
    if (me.energy(WIND) >= e.R.cost[WIND]) {
        bool have_good_tor = false;
        for (const Tornado& tor : e.tornadoes)
            if (tor.owner == me_seat && tor.end - e.tick >= 16) have_good_tor = true;
        int best_tx = -1, best_ty = -1, best_es = 15;
        float best_tp = 0.0f;
        for (int es : enemies) {
            const Player& q = e.players[es];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.range[WIND] + 1) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int tx = q.x + dx, ty = q.y + dy;
                    if (!e.inside(tx, ty) || !e.passable(tx, ty)) continue;
                    if (cheb(me.x, me.y, tx, ty) > e.R.range[WIND] || cheb(me.x, me.y, tx, ty) <= 1) continue;
                    if (ally_near_cell(tx, ty, 1)) continue; // Zero-FF!
                    bool ally_pit_risk = false;
                    for (int as : allies) {
                        const Player& al = e.players[as];
                        if ((adjacent_to_pit(e, al.x, al.y) && cheb(tx, ty, al.x, al.y) <= 2) ||
                            tornado_throws_into_pit(e, tx, ty, al))
                            ally_pit_risk = true;
                    }
                    if (ally_pit_risk) continue;
                    float tp = have_good_tor ? 20.0f : 58.0f;
                    if (tornado_throws_into_pit(e, tx, ty, q)) tp += 180.0f;
                    if (e.burning(e.cell(tx, ty))) tp += 40.0f;
                    if (tp > best_tp) { best_tp = tp; best_tx = tx; best_ty = ty; best_es = es; }
                }
        }
        if (best_tx >= 0 && best_tp >= 48.0f) {
            add(player::tornado(best_tx, best_ty), best_tp, 5, best_tx, best_ty, SK_TORNADO, SIG_AOE_WARN, best_es, best_tx, best_ty, 4);
        }
    }

    // 16. SHIELD (BUFFED: 3 ice, blocks balls + spears + jets + flames + tornadoes! Don't block retreating allies!)
    if (me.energy(ICE) >= e.R.cost[ICE]) {
        bool orb_soon = (e.orb_here || e.orb_next - e.tick <= 24);
        int orb_dir = pf.first_dir_me[e.idx(e.orb_x(), e.orb_y())];
        for (int d = 0; d < 4; ++d) {
            auto scells = e.shield_cells(me.x, me.y, d);
            if (scells.empty()) continue;
            // Don't wall off a retreating teammate!
            bool blocks_retreat = false;
            for (int ci : scells)
                for (auto [rx, ry] : ti.retreat_cells)
                    if (ci == e.idx(rx, ry)) blocks_retreat = true;
            if (blocks_retreat) continue;

            float sp = 0.0f;
            for (const Shot& s : e.shots) {
                if (e.players[s.owner].team == my_team) continue;
                if (s.skill == SK_SPEAR || s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) {
                    // Check if shot path passes through any of scells!
                    int n = s.len();
                    int k0 = (s.skill == SK_SPEAR) ? (s.pos + 1) : std::max(1, (e.tick - s.t0) * std::max(1, e.R.speed[s.el]));
                    for (int k = k0; k <= n; ++k) {
                        auto [bx, by] = s.at(k);
                        if (!e.inside(bx, by)) break;
                        if (std::find(scells.begin(), scells.end(), e.idx(bx, by)) != scells.end()) {
                            sp += (s.skill == SK_SPEAR ? 105.0f : (s.skill == SK_ICEBALL ? 95.0f : 72.0f));
                            break;
                        }
                    }
                }
            }
            // Proactive & reactive frontline SHIELD (blocks enemy fireballs/waterballs/iceballs/spears/jets + gives free ICE source!)
            bool already_walled = false;
            for (int ci : scells) {
                if (e.cell(ci % e.w, ci / e.w).wall > 0) already_walled = true;
            }
            for (int es : enemies) {
                const Player& q = e.players[es];
                int dist = cheb(me.x, me.y, q.x, q.y);
                if (dist <= 8 && Engine::face_towards(me.x, me.y, q.x, q.y) == d &&
                    !ball_blocked_by_wall(e, q.x, q.y, me.x, me.y)) {
                    bool shooter = (q.charging && q.charge >= 2) ||
                                   (dist <= 6 && (q.energy(FIRE) >= 4 || q.energy(WATER) >= 6 ||
                                                  (q.energy(WATER) >= 2 && (q.x == me.x || q.y == me.y))));
                    if (shooter) {
                        if (me.root > 1) sp += 120.0f;
                        else if (e.ring_layer >= 5 && q.energy(WATER) >= 2 && (q.x == me.x || q.y == me.y) && dist <= e.R.jet_range)
                            sp += 90.0f; // block endgame magma-jet checkmate!
                        else if (me.hp <= 75) sp += 74.0f;
                        else if (!already_walled && q.cd <= 1) sp += 48.0f;
                    }
                }
            }
            if (orb_soon && d == orb_dir && me.hp > 75 && me.root <= 1 && sp < 85.0f) continue;
            if (sp >= 38.0f) add(player::shield(d), sp, 5, d, 0, SK_SHIELD);
        }
    }

    return cands;
}

// Choose the highest-priority team signal to post alongside our selected action
void post_team_signal(const player::Game& g, const Candidate& chosen, const WaterInfo& wi, const TeamIntel& ti) {
    if (g.rules.team_size <= 1 || g.board.max_value() == 0) return;
    const Engine& e = g.e;
    const Player& me = g.self();

    // 1. Action-specific high-priority signal (tower lock, freeze/shatter, AoE warn, spear ready, draw)
    if (chosen.sig_kind > 0) {
        g.board.set(encode_signal(chosen.sig_kind, chosen.sig_target, chosen.sig_x, chosen.sig_y, chosen.sig_aux, g.turn));
        return;
    }

    // 2. Low-HP retreat warning so teammates don't block our escape path!
    if (me.hp <= 46 && chosen.kind == 1) {
        int d = chosen.tag_x;
        int nx = me.x + DX[d], ny = me.y + DY[d];
        int threat = 15, best_d = 99;
        for (const Player& q : e.players) {
            if (q.alive && q.team != me.team) {
                int dd = cheb(me.x, me.y, q.x, q.y);
                if (dd < best_d) { best_d = dd; threat = q.seat; }
            }
        }
        g.board.set(encode_signal(SIG_RETREAT, threat, nx, ny, d, g.turn));
        return;
    }

    // 3. Standing in water -> warn teammates not to bolt this water!
    if (e.is_water(me.x, me.y)) {
        g.board.set(encode_signal(SIG_NO_BOLT_WATER, 15, me.x, me.y, 0, g.turn));
        return;
    }

    // 4. Frozen enemy nearby -> call shatter!
    for (const Player& q : e.players) {
        if (q.alive && q.team != me.team && q.root >= 2 && cheb(me.x, me.y, q.x, q.y) <= 10) {
            g.board.set(encode_signal(SIG_FREEZE_SHATTER, q.seat, q.x, q.y, 0, g.turn));
            return;
        }
    }

    // 5. Claiming orb (moving near active/soon orb)
    if (chosen.kind == 1) {
        int nx = me.x + DX[chosen.tag_x], ny = me.y + DY[chosen.tag_x];
        if ((e.orb_here || e.orb_next - e.tick <= 18) && cheb(nx, ny, e.orb_x(), e.orb_y()) <= 5 &&
            cheb(nx, ny, e.orb_x(), e.orb_y()) < cheb(me.x, me.y, e.orb_x(), e.orb_y())) {
            g.board.set(encode_signal(SIG_ORB_CLAIM, 15, e.orb_x(), e.orb_y(), std::min(7, cheb(nx, ny, e.orb_x(), e.orb_y())), g.turn));
            return;
        }
        for (const SideOrb& so : e.side_orbs) {
            if ((so.here || (so.next_tick >= 0 && so.next_tick - e.tick <= 18)) &&
                cheb(nx, ny, so.x, so.y) <= 4 && cheb(nx, ny, so.x, so.y) < cheb(me.x, me.y, so.x, so.y)) {
                g.board.set(encode_signal(SIG_ORB_CLAIM, 15, so.x, so.y, std::min(7, cheb(nx, ny, so.x, so.y)), g.turn));
                return;
            }
        }
    }

    // 6. Wet/water enemy nearby -> call bolt!
    for (const Player& q : e.players) {
        if (q.alive && q.team != me.team && (q.wet >= 4 || e.is_water(q.x, q.y)) && cheb(me.x, me.y, q.x, q.y) <= 9) {
            int qcid = wi.comp_id[e.idx(q.x, q.y)];
            if (qcid < 0 || (wi.comp_allies[qcid] == 0 && !wi.comp_has_me[qcid])) {
                g.board.set(encode_signal(SIG_WET_BOLT, q.seat, q.x, q.y, 0, g.turn));
                return;
            }
        }
    }

    // 7. Best focus target (lowest HP enemy within 10)
    int best_e = -1, best_sc = -999;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == me.team) continue;
        int d = cheb(me.x, me.y, q.x, q.y);
        if (d > 10) continue;
        int s = (220 - q.hp) - d * 5 + (q.seat == ti.focus_seat ? 25 : 0);
        if (s > best_sc) { best_sc = s; best_e = q.seat; }
    }
    if (best_e >= 0) {
        const Player& q = e.players[best_e];
        g.board.set(encode_signal(SIG_FOCUS, best_e, q.x, q.y, std::min(7, q.hp / 30), g.turn));
        return;
    }

    g.board.set(0);
}

} // namespace

Value decide(const player::Game& g) {
    Timer timer;
    timer.start(g.turn);

    const Engine& e = g.e;
    const int me_seat = g.me;
    const Player& me = g.self();

    if (!me.alive) return player::idle();
    // Even when stunned, we can still post a team signal!
    if (me.stun > 1) {
        if (g.rules.team_size > 1 && g.board.max_value() > 0) {
            int sk = e.is_water(me.x, me.y) ? SIG_NO_BOLT_WATER : SIG_DANGER_CC;
            g.board.set(encode_signal(sk, 15, me.x, me.y, std::min(7, me.stun), g.turn));
        }
        return player::idle();
    }

    const TeamIntel ti = read_team_intel(g);
    const MapMeta meta = analyze_map_meta(e, me);
    const WaterInfo wi = analyze_water(e, me_seat, &ti);
    const HazardMap hm = compute_hazards(e, me_seat, wi, ti);
    const PathFields pf = build_path_fields(e, me_seat, meta, hm, ti);

    const size_t nplayers = e.players.size();
    std::vector<Value> opp_base(nplayers, ej::obj());
    std::vector<Value> opp_adv(nplayers, ej::obj());
    for (size_t s = 0; s < nplayers; ++s) {
        if ((int)s == me_seat || !e.players[s].alive) continue;
        opp_base[s] = sim_default_action(e, (int)s, &ti, me.team);
        if (e.players[s].team != me.team && cheb(me.x, me.y, e.players[s].x, e.players[s].y) <= 9) {
            opp_adv[s] = enemy_best_threat_against_me(e, (int)s, me_seat, wi);
        } else {
            opp_adv[s] = opp_base[s];
        }
    }

    // Track velocity across turns
    static std::vector<std::pair<int, int>> last_pos;
    static int vel_last_turn = -99;
    std::vector<std::pair<int, int>> vel_pos(nplayers);
    if (g.turn == 0 || last_pos.size() != nplayers || g.turn != vel_last_turn + 1) {
        last_pos.assign(nplayers, {-1, -1});
    }
    for (size_t s = 0; s < nplayers; ++s) {
        const Player& q = e.players[s];
        vel_pos[s] = {q.x, q.y};
        if (q.alive && last_pos[s].first >= 0 && q.stun <= 1 && q.root <= 1) {
            int vx = q.x - last_pos[s].first;
            int vy = q.y - last_pos[s].second;
            if (std::abs(vx) + std::abs(vy) == 1) {
                int nx = q.x + vx, ny = q.y + vy;
                if (e.inside(nx, ny) && e.passable(nx, ny) && e.player_at(nx, ny) < 0) vel_pos[s] = {nx, ny};
            }
        }
        last_pos[s] = q.alive ? std::make_pair(q.x, q.y) : std::make_pair(-1, -1);
    }
    vel_last_turn = g.turn;

    std::vector<Candidate> cands = generate_candidates(e, me_seat, meta, hm, pf, wi, ti, opp_base, vel_pos);
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.prio > b.prio; });

    // Deterministic candidate caps sized for 12-player 23x23 CPU headroom (v4 P13 max was only 4.29ms!)
    const size_t max_base_eval = (nplayers >= 9) ? 36 : 48;
    if (cands.size() > max_base_eval) cands.resize(max_base_eval);

    struct ScoredCand {
        size_t idx;
        double base_sc;
        double final_sc;
        bool adv_done = false;
    };
    std::vector<ScoredCand> scored;
    scored.reserve(cands.size());

    // Universal anti-deadlock memory: breaks BOTH orb deadlocks AND 2-player simultaneous-entry collisions!
    static int prev_turn = -99, prev_x = -1, prev_y = -1, same_pos_turns = 0;
    static int prev_move_dir = -1, move_collide_streak = 0;
    if (g.turn == prev_turn + 1 && me.x == prev_x && me.y == prev_y) {
        ++same_pos_turns;
        if (prev_move_dir >= 0 && me.root == 0 && me.stun == 0) ++move_collide_streak;
        else move_collide_streak = 0;
    } else {
        same_pos_turns = 0;
        move_collide_streak = 0;
    }
    int blocked_move_dir = (move_collide_streak >= 1 && prev_move_dir >= 0) ? prev_move_dir : -1;
    // If colliding with a teammate on an empty target cell, higher slot yields after 1 collision; everyone yields after 2!
    if (blocked_move_dir >= 0 && move_collide_streak == 1) {
        int tx = me.x + DX[blocked_move_dir], ty = me.y + DY[blocked_move_dir];
        bool yield_now = false;
        for (const Player& al : e.players) {
            if (al.alive && al.team == me.team && al.seat != me_seat &&
                std::abs(al.x - tx) + std::abs(al.y - ty) == 1 && al.slot < me.slot) {
                yield_now = true;
                break;
            }
        }
        if (!yield_now && same_pos_turns < 2) blocked_move_dir = -1;
    }
    prev_turn = g.turn; prev_x = me.x; prev_y = me.y;
    bool orb_deadlock = false;
    if (same_pos_turns >= 6 && e.orb_here && cheb(me.x, me.y, e.orb_x(), e.orb_y()) == 1) {
        for (const Player& q : e.players)
            if (q.alive && q.team != me.team && cheb(q.x, q.y, e.orb_x(), e.orb_y()) == 1) orb_deadlock = true;
    }

    // Stage 1: Exact rollout (3 turns normally, 4 turns for strike/long shot/puddle-jet)
    const bool me_on_cd = (me.cd > 1);
    for (size_t ci = 0; ci < cands.size(); ++ci) {
        if (ci >= 8 && timer.expired()) break;
        const bool is_charge_cand = (cands[ci].kind == 3);
        const bool is_strike_cand = (cands[ci].kind == 5 && cands[ci].tag_extra == SK_STRIKE);
        const bool is_puddle_jet = (cands[ci].kind == 5 && cands[ci].tag_extra == SK_JET && cands[ci].tag_y == 1);
        const bool is_long_ball = (cands[ci].kind == 5 &&
                                   (cands[ci].tag_extra == SK_FIREBALL || cands[ci].tag_extra == SK_WATERBALL) &&
                                   cheb(me.x, me.y, cands[ci].tag_x, cands[ci].tag_y) >= 5);
        const int extra_steps = (is_strike_cand || is_long_ball || is_puddle_jet) ? 3 : 2;

        Engine sim = e;
        std::vector<Value> acts = opp_base;
        acts[me_seat] = cands[ci].act;
        auto eff = sim.turn(acts);
        if (eff[me_seat].find("rejected") != nullptr) continue;

        bool used_charge_payoff = false;
        bool used_strike_detonate = false;
        for (int step = 0; step < extra_steps && !sim.finished; ++step) {
            std::vector<Value> f_acts(nplayers, ej::obj());
            for (size_t s = 0; s < nplayers; ++s) {
                if (!sim.players[s].alive) continue;
                if ((int)s == me_seat && is_puddle_jet && step == 0 &&
                    sim.source_near(WATER, sim.players[me_seat].x, sim.players[me_seat].y)) {
                    f_acts[s] = player::draw(WATER);
                } else if ((int)s == me_seat && is_puddle_jet && step > 0 && sim.players[me_seat].chan_el == WATER) {
                    f_acts[s] = player::idle();
                } else if ((int)s == me_seat && is_charge_cand && !used_charge_payoff && sim.players[me_seat].cd <= 1) {
                    f_acts[s] = sim_charge_payoff(sim, me_seat, step <= 1);
                    if (f_acts[s].find("cast") != nullptr) used_charge_payoff = true;
                } else if ((int)s == me_seat && is_strike_cand && step == 2) {
                    f_acts[s] = sim_strike_jet_detonate(sim, me_seat, cands[ci].tag_x, cands[ci].tag_y);
                    if (f_acts[s].find("cast") != nullptr) used_strike_detonate = true;
                } else {
                    f_acts[s] = sim_default_action(sim, (int)s);
                }
            }
            sim.turn(f_acts);
        }

        double off_disc = used_charge_payoff ? (me_on_cd ? 0.88 : 0.74) : (used_strike_detonate ? 0.86 : 1.0);
        double bsc = eval_state(e, sim, me_seat, meta, hm, pf, wi, ti, false, off_disc);
        if (orb_deadlock && cands[ci].kind == 1) {
            int d = cands[ci].tag_x;
            if (me.x + DX[d] == e.orb_x() && me.y + DY[d] == e.orb_y()) bsc -= 650.0;
        }
        if (blocked_move_dir >= 0 && cands[ci].kind == 1 && cands[ci].tag_x == blocked_move_dir) {
            bsc -= (move_collide_streak >= 2 ? 1800.0 : 650.0);
        }
        scored.push_back({ci, bsc, bsc, false});
    }

    if (scored.empty()) {
        g.board.set(0);
        return player::idle();
    }

    // Stage 2: Adversarial 2-turn rollout on top candidates + defensive options
    std::sort(scored.begin(), scored.end(), [](const ScoredCand& a, const ScoredCand& b) { return a.base_sc > b.base_sc; });
    int alive_teams_cnt = 0;
    for (int t = 0; t < e.R.team_count; ++t)
        if (e.team_out[static_cast<size_t>(t)] < 0) ++alive_teams_cnt;
    const double adv_w = (alive_teams_cnt <= 2) ? (me.hp < 58 ? 0.42 : 0.36) : (me.hp < 68 ? 0.45 : 0.40);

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
        double asc = eval_state(e, sim, me_seat, meta, hm, pf, wi, ti, true, 1.0);
        sc_item.final_sc = (1.0 - adv_w) * sc_item.base_sc + adv_w * asc;
    };

    const size_t top_n = std::min<size_t>(scored.size(), (nplayers >= 9) ? 10 : 14);
    for (size_t k = 0; k < top_n; ++k) {
        if (timer.expired()) break;
        run_adv(scored[k]);
    }
    for (size_t k = top_n; k < scored.size(); ++k) {
        if (timer.expired()) break;
        const Candidate& c = cands[scored[k].idx];
        if (c.kind == 0 || c.kind == 1 ||
            (c.kind == 5 && (c.tag_extra == SK_GUST || c.tag_extra == SK_SHIELD))) {
            run_adv(scored[k]);
        }
    }

    size_t best_k = 0;
    for (size_t k = 1; k < scored.size(); ++k) {
        if (scored[k].final_sc > scored[best_k].final_sc) best_k = k;
    }
    const Candidate& winner = cands[scored[best_k].idx];
    prev_move_dir = (winner.kind == 1) ? winner.tag_x : -1;
    post_team_signal(g, winner, wi, ti);
    return winner.act;
}
