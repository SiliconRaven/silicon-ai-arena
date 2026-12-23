// AI Element Arena - Bot v4
// Exact elem::Engine 2-stage lookahead (H=3 fast + H=4 refined with surge/orb follow-ups),
// multi-layer ring-closure pocket-evacuation BFS (solves astral/skyisles traps completely!),
// reactive enemy dodge & focus-fire profiles, giant-water-component escape urgency,
// charge->surge burst synergy, storm tornado mastery, mode-tuned Duel/FFA4/FFA8 scoring,
// and strict <14ms CPU budget (30ms official limit).

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

int g_last_freeze_tick[64];

inline double cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec * 1e-6;
}

struct Ctx {
    const Engine* e = nullptr;
    const Rules* R = nullptr;
    int me = 0, team = 0, now = 0, w = 0, h = 0, sz = 0, np = 0;
    int orb_x = 0, orb_y = 0;
    bool is_duel = false, is_team = false, is_ffa8 = false;
    double kill_val = 46.7;
    double t0 = 0.0, budget = 14.0;

    // Effective timers at step 1 (after step-0 decrement on tick `now`)
    std::vector<int> e_cd, e_stun, e_root, e_mcd, e_wet, e_burn, e_psafe;
    std::vector<uint8_t> mv0, mvW;

    // Water components
    std::vector<int> cid, csz, cen, cal, cme;

    // Precomputed maps
    std::vector<double> haz, imm, zapd, threat, pitr, tfall;
    std::vector<uint8_t> ring_warn;  // 0 safe, 1 <=22, 2 <=10, 3 <=2 or magma
    std::array<std::vector<int>, EL_COUNT> sdist;
    std::vector<int> odist;      // tick-cost BFS to orb
    std::vector<int> safe_dist;  // tick-cost BFS to interior safe cells
    std::vector<int> low_dist;   // tick-cost BFS to wounded enemies (FFA kill chase)

    // Multi-ring pocket-escape detection (solves astral outer-corner trap!)
    bool pocket_escape = false;
    int evac_deadline = 100000;
    std::vector<int> evac_dist;  // distance to safe zone that survives `evac_layer`

    // Map stats
    int mpits = 0, mgrass = 0, mlake = 0, mtowers = 0;
    std::array<int, EL_COUNT> msrc{};
    int my_orb_eta = 10000, best_en_orb_eta = 10000;
    int alive_enemies = 0;
    bool any_enemy_bolt = false, any_enemy_ice = false;

    int idx(int x, int y) const { return y * w + x; }
    bool in(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    const Player& self() const { return e->players[static_cast<size_t>(me)]; }
    bool is_en(const Player& p) const { return p.alive && p.team != team; }
    bool ok_time(double res = 2.0) const { return (cpu_ms() - t0) < (budget - res); }

    int t_ring(int x, int y) const {
        int l = e->layer_of(x, y);
        return l > e->last_ring_layer() ? 100000 : e->ring_tick(l) - now;
    }

    static int t_ring_sim(const Engine& sim, int x, int y) {
        int l = sim.layer_of(x, y);
        return l > sim.last_ring_layer() ? 100000 : sim.ring_tick(l) - sim.tick;
    }

    double el_val(int el) const {
        double v = 1.0;
        if (el == BOLT) {
            v = 1.64 + (mlake >= 25 ? 0.30 : 0.0) + (msrc[BOLT] >= 8 ? 0.16 : 0.0);
        } else if (el == WATER) {
            v = 1.54 + (mpits >= 12 ? 0.25 : 0.0) + (mlake >= 20 ? 0.15 : 0.0) - (msrc[WATER] <= 12 ? 0.08 : 0.0);
        } else if (el == WIND) {
            v = 1.44 + (mpits >= 40 ? 0.56 : (mpits >= 8 ? 0.26 : 0.0)) + (mgrass >= 100 ? 0.10 : 0.0);
        } else if (el == FIRE) {
            v = 1.30 + (mgrass >= 100 ? 0.36 : 0.0) + (mtowers >= 6 ? 0.26 : 0.0) - (mpits >= 80 ? 0.22 : 0.0);
        } else if (el == ICE) {
            v = 1.00 + (mlake >= 30 ? 0.28 : 0.0) + (msrc[ICE] >= 6 ? 0.10 : 0.0);
        }
        const Player& p = self();
        if (el == BOLT && p.find_slot(WATER) >= 0) v += 0.28;
        if (el == WATER && p.find_slot(BOLT) >= 0) v += 0.28;
        if (el == WIND && p.find_slot(FIRE) >= 0 && mgrass >= 60) v += 0.12;
        if (el == ICE && p.find_slot(WATER) >= 0 && mlake >= 20) v += 0.14;
        return v;
    }

    double en_cost(int el) const {
        int en = self().energy(el);
        double b = en >= 10 ? 0.68 : (en >= 7 ? 1.02 : (en >= 4 ? 1.50 : 2.15));
        int sd = sdist[el][idx(self().x, self().y)];
        if (sd == 0) b *= 0.75;
        else if (sd > 20) b *= 1.35;
        else if (sd > 12) b *= 1.12;
        if (el == BOLT) b *= 1.04;
        return b;
    }

    double dmg_val(int seat, int dmg, int stun = 0) const {
        const Player& p = e->players[static_cast<size_t>(seat)];
        double v = static_cast<double>(std::min(p.hp, dmg));
        if (dmg >= p.hp && p.alive) v += (seat == me ? 320.0 : (p.team == team ? 160.0 : kill_val * 1.35));
        if (stun > 0) v += std::max(0, stun - e_stun[seat]) * (is_duel ? 7.5 : 5.2);
        if (seat == me) return -v * (is_duel ? 1.50 : 1.80) - (dmg >= p.hp ? 480.0 : 0.0);
        if (p.team == team) return -v * 1.45;
        return v * (is_duel ? 1.28 : (dmg >= p.hp ? 1.38 : (p.hp <= 45 ? 1.18 : 1.0)));
    }

    template <class Pred>
    std::vector<int> bfs_goals(Pred is_goal, bool avoid_ring = true, int min_layer = -1) const {
        std::vector<int> d(sz, 10000), q;
        q.reserve(sz);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                if (!e->passable(x, y) || e->cell(x, y).t == MAGMA) continue;
                if (min_layer >= 0 && e->layer_of(x, y) < min_layer) continue;
                if (avoid_ring && t_ring(x, y) <= 14) continue;
                if (is_goal(x, y)) { int i = idx(x, y); d[i] = 0; q.push_back(i); }
            }
        for (size_t head = 0; head < q.size(); ++head) {
            int cur = q[head], cx = cur % w, cy = cur / w, cd = d[cur];
            for (int k = 0; k < 4; ++k) {
                int nx = cx + DX[k], ny = cy + DY[k];
                if (!e->passable(nx, ny)) continue;
                if (min_layer >= 0 && e->layer_of(nx, ny) < min_layer) continue;
                const Cell& nc = e->cell(nx, ny);
                if (nc.t == MAGMA) continue;
                int ni = idx(nx, ny);
                int cost = (e->is_water(nc) ? (any_enemy_bolt ? 7 : 5) : 3) + (nc.burn > 0 ? 9 : 0) +
                           (avoid_ring && t_ring(nx, ny) <= 10 ? 22 : 0);
                if (cd + cost < d[ni]) { d[ni] = cd + cost; q.push_back(ni); }
            }
        }
        return d;
    }

    double water_trap_prob(int seat, int comp, int land_t) const {
        const Player& q = e->players[static_cast<size_t>(seat)];
        if (comp < 0 || cid[idx(q.x, q.y)] != comp) return 0.0;
        int dt = land_t - now;
        int t_first = std::max({e_stun[seat], e_root[seat], e_mcd[seat]});
        if (t_first > dt) return 1.0;
        std::vector<int> dmap(sz, 10000);
        int st = idx(q.x, q.y);
        dmap[st] = t_first;
        std::vector<int> que{st};
        for (size_t head = 0; head < que.size(); ++head) {
            int cur = que[head], cx = cur % w, cy = cur / w, cd = dmap[cur];
            if (cd > dt) continue;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + DX[d], ny = cy + DY[d];
                if (!e->passable(nx, ny)) continue;
                int ni = idx(nx, ny);
                if (e->player_at(nx, ny) >= 0 || e->cell(nx, ny).t == MAGMA) continue;
                if (cid[ni] != comp) return cd <= dt - 2 ? 0.06 : (cd == dt - 1 ? 0.25 : 0.50);
                int nd = cd + R->water_move_ticks;
                if (nd < dmap[ni] && nd <= dt) { dmap[ni] = nd; que.push_back(ni); }
            }
        }
        return 0.98;
    }

    int beam_first(const Engine& sim, int sx, int sy, int d, int max_r, int& out_len, int& out_tx, int& out_ty) const {
        out_len = 0; out_tx = -1; out_ty = -1;
        for (int k = 1; k <= max_r; ++k) {
            int cx = sx + DX[d] * k, cy = sy + DY[d] * k;
            if (sim.stops_beam(cx, cy)) {
                if (in(cx, cy) && sim.cell(cx, cy).t == TOWER) { out_tx = cx; out_ty = cy; }
                return -1;
            }
            out_len = k;
            int q = sim.player_at(cx, cy);
            if (q >= 0) return q;
        }
        return -1;
    }

    // Multi-ring pocket-escape detection!
    // Checks if closing ring layer `L` (for L = ring_layer .. ring_layer+3) permanently seals `me` off from center!
    void detect_pocket_trap() {
        const Player& p = self();
        const int max_l = e->last_ring_layer();
        for (int L = e->ring_layer; L <= std::min(max_l, e->ring_layer + 3); ++L) {
            // Skip layers that don't close soon enough to care yet (> 160 ticks away)
            int close_t = e->ring_tick(L);
            if (close_t - now > 160) break;
            // BFS from center avoiding layer <= L
            std::vector<uint8_t> reachable(sz, 0);
            if (e->passable(orb_x, orb_y) && e->layer_of(orb_x, orb_y) > L) {
                std::vector<int> q{idx(orb_x, orb_y)};
                reachable[q[0]] = 1;
                for (size_t head = 0; head < q.size(); ++head) {
                    int cur = q[head], cx = cur % w, cy = cur / w;
                    for (int d = 0; d < 4; ++d) {
                        int nx = cx + DX[d], ny = cy + DY[d];
                        if (!e->passable(nx, ny) || e->cell(nx, ny).t == MAGMA) continue;
                        if (e->layer_of(nx, ny) <= L) continue;
                        int ni = idx(nx, ny);
                        if (!reachable[ni]) { reachable[ni] = 1; q.push_back(ni); }
                    }
                }
            }
            if (reachable[idx(p.x, p.y)]) continue;  // safe even after layer L closes!
            // We are SEALED OFF when layer L closes! Compute path to `reachable` allowing current open layers (> ring_layer - 1).
            auto ed = bfs_goals([&](int x, int y) { return reachable[idx(x, y)] != 0; }, false);
            int cur_eta = ed[idx(p.x, p.y)];
            if (cur_eta >= 5000) continue;  // already completely sealed (magma path handled normally)
            // Trigger evacuation with generous margin (75 ticks buffer so we don't get blocked fighting in the doorway!)
            int rem = close_t - now;
            if (rem <= cur_eta + 75) {
                pocket_escape = true;
                evac_deadline = close_t;
                evac_dist = std::move(ed);
                return;
            }
        }
    }

    void build(const player::Game& g, double start_t) {
        e = &g.e; R = &g.e.R; me = g.me; team = g.team; now = e->tick;
        w = e->w; h = e->h; sz = w * h; np = static_cast<int>(e->players.size());
        t0 = start_t;
        budget = (g.turn == 0) ? 110.0 : 14.0;
        is_duel = (R->team_count == 2 && R->team_size == 1);
        is_team = (R->team_size > 1);
        is_ffa8 = (R->team_count >= 6 && R->team_size == 1);
        int T = std::max(2, R->team_count);
        kill_val = 35.0 * T / (T - 1);
        orb_x = e->orb_x(); orb_y = e->orb_y();

        e_cd.assign(np, 0); e_stun.assign(np, 0); e_root.assign(np, 0);
        e_mcd.assign(np, 0); e_wet.assign(np, 0); e_burn.assign(np, 0); e_psafe.assign(np, 0);
        mv0.assign(np, 0); mvW.assign(np, 0);
        for (const Player& p : e->players) {
            if (!p.alive) continue;
            int s = p.seat;
            e_cd[s] = std::max(0, p.cd - 1);
            e_stun[s] = std::max(0, p.stun - 1);
            e_root[s] = std::max(0, p.root - 1);
            e_mcd[s] = std::max(0, p.move_cd - 1);
            e_wet[s] = std::max(0, p.wet - 1);
            e_burn[s] = std::max(0, p.burning - 1);
            e_psafe[s] = std::max(0, p.pit_safe - 1);
            mv0[s] = (e_stun[s] == 0 && e_root[s] == 0 && e_mcd[s] == 0);
            mvW[s] = (e_stun[s] == 0 && e_root[s] <= 1 && e_mcd[s] <= 1);
            if (p.team != team) {
                ++alive_enemies;
                if (p.energy(BOLT) >= 2 || p.charging) any_enemy_bolt = true;
                if (p.energy(ICE) >= 1) any_enemy_ice = true;
            }
        }

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Cell& c = e->cell(x, y);
                if (c.t == PIT) ++mpits;
                else if (c.t == GRASS) ++mgrass;
                else if (c.t == LAKE) ++mlake;
                else if (c.t == TOWER) ++mtowers;
                if (c.t == BRAZIER) ++msrc[FIRE];
                if (e->is_water(c)) ++msrc[WATER];
                if (c.t == PYLON) ++msrc[BOLT];
                if (c.t == CRYSTAL) ++msrc[ICE];
                if (c.t == VENT) ++msrc[WIND];
            }

        // Water components
        cid.assign(sz, -1);
        for (int i = 0; i < sz; ++i) {
            if (cid[i] >= 0 || !e->is_water(i % w, i / w)) continue;
            int id = static_cast<int>(csz.size());
            int cnt = 0, en = 0, al = 0, hasme = 0;
            std::vector<int> q{i};
            cid[i] = id;
            for (size_t head = 0; head < q.size(); ++head) {
                int cur = q[head], cx = cur % w, cy = cur / w;
                ++cnt;
                int s = e->player_at(cx, cy);
                if (s >= 0) {
                    if (s == me) hasme = 1;
                    else if (e->players[s].team == team) ++al;
                    else ++en;
                }
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + DX[d], ny = cy + DY[d];
                    if (!in(nx, ny)) continue;
                    int ni = idx(nx, ny);
                    if (cid[ni] >= 0 || !e->is_water(nx, ny)) continue;
                    cid[ni] = id; q.push_back(ni);
                }
            }
            csz.push_back(cnt); cen.push_back(en); cal.push_back(al); cme.push_back(hasme);
        }

        // Distances
        for (int el = 0; el < EL_COUNT; ++el) sdist[el] = bfs_goals([&](int x, int y) { return e->source_near(el, x, y); });
        odist = bfs_goals([&](int x, int y) { return x == orb_x && y == orb_y; }, false);
        int target_safe_layer = std::min(e->last_ring_layer() + 1, e->ring_layer + 2);
        safe_dist = bfs_goals([&](int x, int y) { return e->layer_of(x, y) >= target_safe_layer; }, false);
        low_dist = bfs_goals([&](int x, int y) {
            int s = e->player_at(x, y);
            return s >= 0 && e->players[s].team != team && e->players[s].hp <= 42;
        });

        my_orb_eta = odist[idx(self().x, self().y)];
        for (const Player& q : e->players) {
            if (!is_en(q)) continue;
            best_en_orb_eta = std::min(best_en_orb_eta, odist[idx(q.x, q.y)]);
        }

        detect_pocket_trap();
        build_danger();
    }

    void build_danger() {
        haz.assign(sz, 0.0); imm.assign(sz, 0.0); zapd.assign(sz, 0.0);
        threat.assign(sz, 0.0); pitr.assign(sz, 0.0); tfall.assign(sz, 0.0);
        ring_warn.assign(sz, 0);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                int i = idx(x, y);
                const Cell& c = e->cell(x, y);
                int tr = t_ring(x, y);
                if (c.t != WALL && c.t != BRAZIER && c.t != PYLON && c.t != CRYSTAL && c.t != VENT) {
                    if (c.t == MAGMA || tr <= 2) { ring_warn[i] = 3; imm[i] += 18.0; haz[i] += 60.0; }
                    else if (tr <= 10) { ring_warn[i] = 2; haz[i] += 36.0 + (10 - tr) * 2.0; }
                    else if (tr <= 22) { ring_warn[i] = 1; haz[i] += 12.0 + (22 - tr) * 0.9; }
                }
                if (c.burn > 0) {
                    imm[i] += R->fire_dpt * std::min(c.burn, 2);
                    haz[i] += R->fire_dpt * std::min(c.burn, 4) * 1.4;
                }
                if (c.t == TOWER && c.hp <= 36 && c.hit_fx >= 0 && (c.hit_fx != x || c.hit_fy != y)) {
                    double prob = (c.hp <= 12 || c.burn > 0) ? 0.9 : 0.4;
                    int d = Engine::face_towards(c.hit_fx, c.hit_fy, x, y);
                    for (int k = 1; k <= R->tower_fall; ++k) {
                        int cx = x + DX[d] * k, cy = y + DY[d] * k;
                        if (!in(cx, cy)) break;
                        const Cell& nc = e->cell(cx, cy);
                        if (nc.t == WALL || nc.t == WOOD || nc.t == BRAZIER || nc.t == PYLON ||
                            nc.t == CRYSTAL || nc.t == VENT || nc.t == TOWER || nc.wall > 0) break;
                        tfall[idx(cx, cy)] += R->collapse_damage * prob;
                    }
                }
            }

        for (const Shot& s : e->shots) {
            int dt = s.t1 - now;
            if (dt < 0 || dt > 10) continue;
            if (s.skill == SK_STRIKE) {
                double urg = dt <= 1 ? 1.6 : (dt <= 3 ? 1.3 : 0.95);
                if (e->is_water(s.x, s.y)) {
                    int id = cid[idx(s.x, s.y)];
                    if (id >= 0)
                        for (int i = 0; i < sz; ++i)
                            if (cid[i] == id) {
                                // Only mark self-freeze-saveable zap when NOT striking our exact cell directly!
                                if (i != idx(s.x, s.y)) zapd[i] += (R->zap_damage + 28.0) * urg;
                                haz[i] += (R->zap_damage + 28.0) * urg;
                                if (dt <= 2) imm[i] += R->zap_damage + 20.0;
                            }
                } else {
                    haz[idx(s.x, s.y)] += (R->strike_damage + 28.0) * urg;
                    if (dt <= 2) imm[idx(s.x, s.y)] += R->strike_damage + 20.0;
                }
            } else if (s.skill == SK_FIREBALL) {
                double urg = dt <= 1 ? 1.5 : (dt <= 3 ? 1.15 : 0.75);
                haz[idx(s.x, s.y)] += (R->fire_hit_damage + 8.0) * urg;
                if (dt <= 2) imm[idx(s.x, s.y)] += R->fire_hit_damage + 4.0;
            } else if (s.skill == SK_ICEBALL) {
                double urg = dt <= 1 ? 1.4 : 0.9;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (in(s.x + dx, s.y + dy))
                            haz[idx(s.x + dx, s.y + dy)] += ((dx == 0 && dy == 0) ? 24.0 : 9.0) * urg;
            } else if (s.skill == SK_SPEAR) {
                int n = s.len(), sp = std::max(1, s.speed), pos = s.pos;
                for (int t = 0; t <= 6; ++t) {
                    bool stop = false;
                    int ex = -1, ey = -1;
                    for (int st = 0; st < sp; ++st) {
                        auto [cx, cy] = s.at(pos + 1);
                        if (e->stops_beam(cx, cy)) { stop = true; break; }
                        pos += 1;
                        if (e->player_at(cx, cy) != s.owner) {
                            haz[idx(cx, cy)] += s.dmg * (t <= 1 ? 1.5 : 1.0);
                            if (t <= 2) imm[idx(cx, cy)] += s.dmg;
                        }
                        ex = cx; ey = cy;
                        if (pos >= n) { stop = true; break; }
                    }
                    if (stop) {
                        if (ex >= 0 && e->is_water(ex, ey)) {
                            int id = cid[idx(ex, ey)];
                            if (id >= 0)
                                for (int i = 0; i < sz; ++i)
                                    if (cid[i] == id) {
                                        // Only safe to self-freeze if the spear is NOT flying through our exact cell!
                                        bool on_line = false;
                                        for (int sk = s.pos + 1; sk <= s.len(); ++sk) {
                                            auto [sx, sy] = s.at(sk);
                                            if (idx(sx, sy) == i) { on_line = true; break; }
                                        }
                                        if (!on_line) zapd[i] += s.dmg + 20.0;
                                        haz[i] += s.dmg + 20.0;
                                    }
                        }
                        break;
                    }
                }
            }
        }

        for (const Tornado& t : e->tornadoes) {
            int rem = t.end - now;
            if (rem <= 0) continue;
            int dmg = t.kind == TK_FIRE ? R->tornado_fire_damage : (t.kind == TK_STORM ? R->storm_damage : R->tornado_damage);
            double base = dmg + (t.kind == TK_STORM ? 15.0 : (t.kind == TK_FIRE ? 11.0 : 4.5));
            int dtm = t.next_move - now;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = t.x + dx, ny = t.y + dy;
                    if (!in(nx, ny)) continue;
                    haz[idx(nx, ny)] += base * (dtm <= 1 ? 1.5 : 1.0);
                    if (dtm <= 2) imm[idx(nx, ny)] += base;
                }
            if (e->players[t.owner].team != team && rem > 6) {
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (in(t.x + dx, t.y + dy)) threat[idx(t.x + dx, t.y + dy)] += base * 0.7;
            }
        }

        for (const Player& q : e->players) {
            if (!is_en(q)) continue;
            double rm = (e_stun[q.seat] == 0 && e_cd[q.seat] == 0) ? 1.0 : (e_cd[q.seat] <= 1 ? 0.55 : 0.25);
            int qw = q.energy(WATER), qb = q.energy(BOLT), qf = q.energy(FIRE), qi = q.energy(ICE), qn = q.energy(WIND);
            int qchg = q.charging ? q.charge : 0;

            if (qw >= R->jet_cost) {
                for (int d = 0; d < 4; ++d)
                    for (int k = 1; k <= R->jet_range; ++k) {
                        int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                        if (e->stops_beam(cx, cy)) break;
                        int ci = idx(cx, cy);
                        double th = 3.0 + (qchg >= R->spear_min ? (R->spear_damage(qchg) + 24.0) * 0.90 : 0.0);
                        int tx = cx, ty = cy, blk = 0;
                        bool ph = false;
                        for (int p = 0; p < R->jet_push; ++p) {
                            int nx = tx + DX[d], ny = ty + DY[d];
                            if (in(nx, ny) && e->cell(nx, ny).t == PIT && e_psafe[me] <= 1 && e_root[me] <= 1) { ph = true; break; }
                            if (!e->passable(nx, ny) || (e->player_at(nx, ny) >= 0 && e->player_at(nx, ny) != me)) { blk = R->jet_push - p; break; }
                            tx = nx; ty = ny;
                        }
                        if (ph) { pitr[ci] += 48.0 * rm; th += 48.0; }
                        else if (blk > 0) th += blk * R->jet_impact * 0.65;
                        if (!ph && in(tx, ty)) {
                            if (e->cell(tx, ty).t == MAGMA) th += 34.0;
                            else if (t_ring(tx, ty) <= 16) th += 22.0;
                            else if (e->ring_layer >= 3) {
                                // Check 1 extra cell along push direction: edge against magma is lethal!
                                int nx = tx + DX[d], ny = ty + DY[d];
                                if (in(nx, ny) && e->cell(nx, ny).t == MAGMA) th += 16.0;
                            }
                        }
                        threat[ci] += th * rm;
                    }
            }
            if (qn >= 1) {
                int r = R->gust_radius(std::min(qn, R->gust_max));
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        if (!dx && !dy) continue;
                        int cx = q.x + dx, cy = q.y + dy;
                        if (!in(cx, cy)) continue;
                        int want = r + 1 - cheb(q.x, q.y, cx, cy);
                        int sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0), sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
                        int tx = cx, ty = cy, blk = 0;
                        bool ph = false;
                        for (int p = 0; p < want; ++p) {
                            int nx = tx + sx, ny = ty + sy;
                            if (in(nx, ny) && e->cell(nx, ny).t == PIT && e_psafe[me] <= 1 && e_root[me] <= 1) { ph = true; break; }
                            if (!e->passable(nx, ny) || (e->player_at(nx, ny) >= 0 && e->player_at(nx, ny) != me)) { blk = want - p; break; }
                            tx = nx; ty = ny;
                        }
                        int ci = idx(cx, cy);
                        if (ph) { pitr[ci] += 48.0 * rm; threat[ci] += 48.0 * rm; }
                        else if (blk > 0) threat[ci] += blk * R->gust_impact * 0.60 * rm;
                        if (!ph && in(tx, ty)) {
                            if (e->cell(tx, ty).t == MAGMA) threat[ci] += 36.0 * rm;
                            else if (t_ring(tx, ty) <= 16) threat[ci] += 22.0 * rm;
                            else if (e->ring_layer >= 3) {
                                int nx = tx + sx, ny = ty + sy;
                                if (in(nx, ny) && e->cell(nx, ny).t == MAGMA) threat[ci] += 16.0 * rm;
                            }
                        }
                    }
            }
            if (qf >= R->flame_cost) {
                for (int d = 0; d < 4; ++d)
                    for (int k = 1; k <= R->flame_range; ++k) {
                        int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                        if (!in(cx, cy)) break;
                        const Cell& c = e->cell(cx, cy);
                        if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT) break;
                        threat[idx(cx, cy)] += 11.5 * rm;
                        if (c.t == WOOD || c.t == TOWER || c.wall > 0) break;
                    }
            }
            if (qb >= R->chain_cost) {
                for (int dy = -R->chain_range; dy <= R->chain_range; ++dy)
                    for (int dx = -R->chain_range; dx <= R->chain_range; ++dx) {
                        int cx = q.x + dx, cy = q.y + dy;
                        if (!in(cx, cy)) continue;
                        threat[idx(cx, cy)] += (e->is_water(cx, cy) ? 18.0 : (e_wet[me] > 1 ? 10.5 : 2.5)) * rm;
                    }
            }
            if (qb >= R->cost[BOLT] || qi >= 1) {
                int mr = qb >= R->cost[BOLT] ? R->range[BOLT] : R->range[ICE];
                for (int dy = -mr; dy <= mr; ++dy)
                    for (int dx = -mr; dx <= mr; ++dx) {
                        int cx = q.x + dx, cy = q.y + dy;
                        if (in(cx, cy) && e->is_water(cx, cy))
                            threat[idx(cx, cy)] += (qb >= R->cost[BOLT] ? 9.5 : 2.5) * rm;
                    }
            }
            if (qchg >= R->spear_min) {
                int sr = R->spear_range(qchg);
                for (int d = 0; d < 4; ++d)
                    for (int k = 1; k <= sr; ++k) {
                        int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
                        if (e->stops_beam(cx, cy)) break;
                        threat[idx(cx, cy)] += (R->spear_damage(qchg) * 0.50) * rm;
                    }
            }
        }
    }

    double eval_pos(const Engine& sim, int x, int y) const {
        const Player& p = sim.players[static_cast<size_t>(me)];
        const Cell& c = sim.cell(x, y);
        double s = 0.0;

        // 1. MULTI-RING POCKET EVACUATION (CRUSHES astral/skyisles traps!)
        if (pocket_escape) {
            int ed = evac_dist[sim.idx(x, y)];
            if (ed == 0) {
                s += 85.0;  // safely inside!
            } else if (ed < 5000) {
                int rem = std::max(1, evac_deadline - sim.tick);
                double urg = (rem <= ed + 18) ? 5.2 : (rem <= ed + 40 ? 3.2 : 1.9);
                s -= ed * urg;
            }
        }

        // 2. Ring safety + interior routing + endgame center dominance (fixes duel magma losses!)
        int tr = t_ring_sim(sim, x, y);
        if (c.t != WALL && c.t != BRAZIER && c.t != PYLON && c.t != CRYSTAL && c.t != VENT) {
            if (c.t == MAGMA) s -= 105.0;
            else if (tr <= 4) s -= 82.0;
            else if (tr <= 14) s -= 52.0 + (14 - tr) * 2.5;
            else if (tr <= 30) s -= (30 - tr) * 1.5;
            else if (tr <= 48) s -= (48 - tr) * 0.35;
        }
        if (sim.tick >= 30 || tr <= 45) {
            int sd = safe_dist[sim.idx(x, y)];
            if (sd < 1000 && sd > 0) {
                double rw = (tr <= 20) ? 2.1 : ((tr <= 45) ? 0.72 : 0.18);
                s -= sd * rw;
            }
        }
        if (sim.ring_layer >= 3) {
            int my_l = sim.layer_of(x, y);
            s += my_l * (sim.ring_layer >= 5 ? 2.6 : 1.3);
            // Never sit farther from center than a nearby enemy holding knockback!
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == team) continue;
                if (cheb(x, y, q.x, q.y) <= 5 && (q.energy(WATER) >= 2 || q.energy(WIND) >= 2)) {
                    int ql = sim.layer_of(q.x, q.y);
                    if (my_l < ql) s -= (ql - my_l) * (sim.ring_layer >= 5 ? 4.8 : 2.2);
                }
            }
        }

        // 3. Fire / burning
        if (c.burn > 0) s -= 22.5;
        if (p.burning > 0 && sim.is_water(c)) s += 21.0;
        if (p.burning > 0 && c.t == GRASS && sim.flammable(c)) s -= 4.5;

        // 4. Active shots & tornadoes
        for (const Shot& sh : sim.shots) {
            int dt = sh.t1 - sim.tick;
            if (dt < 0 || dt > 9) continue;
            if (sh.skill == SK_STRIKE) {
                if (sh.x == x && sh.y == y) s -= (sim.is_water(x, y) ? 52.0 : 42.0);
                else if (sim.is_water(sh.x, sh.y) && sim.is_water(x, y) && cheb(sh.x, sh.y, x, y) <= 7) {
                    auto comp = sim.water_component(sh.x, sh.y);
                    if (std::find(comp.begin(), comp.end(), sim.idx(x, y)) != comp.end()) s -= 50.0;
                }
            } else if (sh.skill == SK_FIREBALL) {
                if (sh.x == x && sh.y == y) s -= 19.0;
                else if (std::abs(sh.x - x) + std::abs(sh.y - y) == 1 && !sim.is_water(x, y)) s -= 4.0;
            } else if (sh.skill == SK_ICEBALL) {
                if (cheb(sh.x, sh.y, x, y) <= 1) s -= (sh.x == x && sh.y == y ? 24.0 : 10.0);
            } else if (sh.skill == SK_SPEAR && sh.owner != me && cheb(sh.x, sh.y, x, y) <= 5) {
                for (int k = sh.pos + 1; k <= sh.len(); ++k) {
                    auto [cx, cy] = sh.at(k);
                    if (sim.stops_beam(cx, cy)) break;
                    if (cx == x && cy == y) { s -= sh.dmg * 0.95; break; }
                }
            }
        }
        for (const Tornado& t : sim.tornadoes) {
            if (t.end <= sim.tick) continue;
            int d = cheb(t.x, t.y, x, y);
            int dmg = t.kind == TK_FIRE ? R->tornado_fire_damage : (t.kind == TK_STORM ? R->storm_damage : R->tornado_damage);
            bool enemy_t = (sim.players[t.owner].team != team);
            if (d <= 1) s -= dmg + (t.kind == TK_STORM ? 17.0 : (t.kind == TK_FIRE ? 15.0 : 6.0));
            else if (d == 2 && enemy_t) s -= dmg + 4.5;
            else if (d == 3 && enemy_t && (t.kind == TK_FIRE || t.kind == TK_STORM)) s -= 4.5;
            // Perpendicular escape from moving enemy tornado! (Stops sage tornado-juggling!)
            if (enemy_t && t.heading >= 0) {
                int hdx = DX[t.heading], hdy = DY[t.heading];
                int rx = x - t.x, ry = y - t.y;
                int ahead = rx * hdx + ry * hdy;
                int perp = std::abs(rx * hdy - ry * hdx);
                if (perp <= 1 && ahead >= -1 && ahead <= 6) {
                    s -= (t.kind == TK_FIRE || t.kind == TK_STORM) ? 18.0 : 12.0;
                }
            }
        }

        // 5. Giant rain/lake swamp danger — BUT DO NOT concede center-lake orbs when safe from bolt!
        int orb_t = sim.orb_here ? 0 : (sim.orb_next - sim.tick);
        bool orb_rush = (orb_t <= 14 && my_orb_eta <= 18 && odist[sim.idx(x, y)] <= 14);
        if (sim.is_water(c) && p.burning == 0 && !(x == orb_x && y == orb_y && orb_t <= 4)) {
            s -= orb_rush ? 2.0 : 3.5;
            if (any_enemy_bolt) {
                int wc = cid[sim.idx(x, y)];
                int wsz = (wc >= 0 && wc < static_cast<int>(csz.size())) ? csz[wc] : 1;
                double wp = (wsz >= 6 ? 14.0 : (wsz >= 3 ? 9.5 : 6.5));
                if (orb_rush) wp *= 0.25;  // still dodge active strikes above; don't concede every meadow/frost orb!
                s -= wp;
            } else if (any_enemy_ice && !orb_rush) {
                s -= 2.5;
            }
        }

        // 6. Orb contest & denial (potential computed from initial self() so healing/refilling is NEVER penalized!)
        if (orb_t <= 40 && !pocket_escape) {
            const Player& p0 = self();
            int miss0 = 0;
            for (int i = 0; i < p0.nslots; ++i) miss0 += (R->energy_cap - p0.slot_en[i]);
            bool comp = (my_orb_eta <= best_en_orb_eta + 16) || orb_t >= 10;
            double orb_w = 34.0 + (p0.hp <= 75 ? 38.0 : (p0.hp < 140 ? 22.0 : 9.0)) + miss0 * 1.9;
            if (is_duel) orb_w *= 1.45;
            if (!comp) orb_w *= 0.45;
            int od = odist[sim.idx(x, y)];
            if (od < 1000) {
                double div = orb_t <= 2 ? 14.0 : (orb_t <= 14 ? 22.0 : 38.0);
                s -= od * (orb_w / div);
                if (x == orb_x && y == orb_y && orb_t <= 1) s += orb_w + 22.0;
            }
        }

        // 7. Combat distance, FFA8 caution & kill-chasing (energy/hp state read from initial self()!)
        const Player& p0 = self();
        int near_d = 999, e4 = 0, e6 = 0;
        for (const Player& q : sim.players) {
            if (!q.alive || q.team == team) continue;
            int d = cheb(x, y, q.x, q.y);
            near_d = std::min(near_d, d);
            if (d <= 4) ++e4;
            if (d <= 6) ++e6;
        }
        int tot_en0 = 0;
        for (int i = 0; i < p0.nslots; ++i) tot_en0 += p0.slot_en[i];
        double ideal_d = tot_en0 >= 4 ? ((p0.hp <= 40 && !is_duel && alive_enemies >= 2) ? 6.5 :
                                       ((p0.energy(WIND) >= 3 && mpits >= 20) ? 2.8 :
                                       (p0.energy(BOLT) >= 4 ? 5.0 : (is_ffa8 && alive_enemies >= 5 ? 5.2 : 4.2)))) : 7.5;
        if (near_d < 999 && !pocket_escape) {
            if (tot_en0 >= 4) {
                s -= std::abs(near_d - ideal_d) * (is_duel ? 2.1 : 1.3);
                if (!is_duel && p0.hp >= 38) {
                    int ld = low_dist[sim.idx(x, y)];
                    if (ld < 1000 && ld > 0) s -= ld * (is_ffa8 ? 0.34 : 0.28);
                }
            } else if (near_d < 5) {
                s -= (5 - near_d) * 4.2;
            }
            if (!is_duel && e4 >= 2) s -= (e4 - 1) * (p0.hp < 55 ? 13.0 : (is_ffa8 ? 8.5 : 6.0));
            if (!is_duel && e6 >= 3 && p0.hp < 75) s -= (e6 - 2) * 5.5;
        }

        // 8. Pit-edge caution
        if (p.pit_safe <= 2 && mpits > 0 && near_d <= 6) {
            int ap = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if ((dx || dy) && in(x + dx, y + dy) && sim.cell(x + dx, y + dy).t == PIT) ++ap;
            if (ap > 0) s -= 4.0 + ap * 1.6;
        }

        // 9. Surge alignment bonus
        if (p.energy(WATER) >= R->jet_cost) {
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == team) continue;
                if ((q.x == x || q.y == y) && cheb(x, y, q.x, q.y) <= R->jet_range) {
                    int len = 0, tx = -1, ty = -1;
                    if (beam_first(sim, x, y, Engine::face_towards(x, y, q.x, q.y), R->jet_range, len, tx, ty) == q.seat) {
                        s += (p.charging && p.charge >= R->spear_min) ? 9.5 : 1.5;
                        break;
                    }
                }
            }
        }

        // 10. Source attraction when low — STRICTLY uses initial self() energy p0 so refilling/orb NEVER gets penalized!
        if (!pocket_escape) {
            for (int i = 0; i < p0.nslots; ++i) {
                int el = p0.slot_el[i], en = p0.slot_en[i];
                if (en <= 7) {
                    double need = (12.0 - en) * el_val(el) * (en <= 2 ? 0.65 : (en <= 4 ? 0.35 : 0.10));
                    if (tot_en0 <= 6) need *= 1.9;
                    int sd = sdist[el][sim.idx(x, y)];
                    if (sd < 1000) s += (sd == 0 ? need * 2.1 : -sd * (need / 20.0));
                }
            }
            // If we have an empty slot (e.g. spent an element to 0), gently attract toward the best missing element!
            if (p0.nslots < R->slot_cap) {
                int best_el = -1;
                double best_ev = 0.0;
                for (int el = 0; el < EL_COUNT; ++el) {
                    if (p0.find_slot(el) >= 0) continue;
                    int sd = sdist[el][sim.idx(x, y)];
                    if (sd >= 1000) continue;
                    double ev = el_val(el) / (1.0 + sd * 0.05);
                    if (ev > best_ev) { best_ev = ev; best_el = el; }
                }
                if (best_el >= 0) {
                    double need = 8.0 * el_val(best_el) * (tot_en0 <= 6 ? 1.7 : 1.0);
                    int sd = sdist[best_el][sim.idx(x, y)];
                    if (sd < 1000) s += (sd == 0 ? need * 1.8 : -sd * (need / 22.0));
                }
            }
        }

        // 11. Escape mobility (don't get pinned!)
        int exits = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (sim.passable(nx, ny) && sim.cell(nx, ny).t != MAGMA) ++exits;
        }
        if (exits <= 1) s -= 13.0;
        else if (exits == 2) s -= 3.5;

        if (is_team) {
            for (const Player& q : sim.players)
                if (q.alive && q.team == team && q.seat != me && cheb(x, y, q.x, q.y) <= 1) s -= 4.0;
        }
        return s;
    }

    bool cell_under_imminent_attack(const Engine& sim, int seat, int x, int y) const {
        const Cell& c = sim.cell(x, y);
        if (c.t == MAGMA || c.burn > 0) return true;
        if (c.t != WALL && c.t != BRAZIER && c.t != PYLON && c.t != CRYSTAL && c.t != VENT &&
            t_ring_sim(sim, x, y) <= 8) return true;
        for (const Shot& sh : sim.shots) {
            int dt = sh.t1 - sim.tick;
            if (dt < 0 || dt > 5) continue;
            if (sh.skill == SK_STRIKE) {
                if (sh.x == x && sh.y == y) return true;
                if (sim.is_water(sh.x, sh.y) && sim.is_water(x, y) && cheb(sh.x, sh.y, x, y) <= 6) {
                    auto comp = sim.water_component(sh.x, sh.y);
                    if (std::find(comp.begin(), comp.end(), sim.idx(x, y)) != comp.end()) return true;
                }
            } else if (sh.skill == SK_FIREBALL || sh.skill == SK_ICEBALL) {
                if (sh.x == x && sh.y == y) return true;
                if (sh.skill == SK_ICEBALL && cheb(sh.x, sh.y, x, y) <= 1) return true;
            } else if (sh.skill == SK_SPEAR && sh.owner != seat) {
                for (int k = sh.pos + 1; k <= sh.len(); ++k) {
                    auto [cx, cy] = sh.at(k);
                    if (sim.stops_beam(cx, cy)) break;
                    if (cx == x && cy == y) return true;
                }
            }
        }
        for (const Tornado& t : sim.tornadoes)
            if (t.end > sim.tick && cheb(t.x, t.y, x, y) <= 1) return true;
        return false;
    }

    Value smart_opp_dodge(const Engine& sim, int seat, int avoid_x = -1, int avoid_y = -1) const {
        const Player& q = sim.players[static_cast<size_t>(seat)];
        if (!q.alive || q.stun > 1 || q.root > 1 || q.move_cd > 1) return player::idle();
        bool in_danger = cell_under_imminent_attack(sim, seat, q.x, q.y);
        if (!in_danger && avoid_x < 0) return player::idle();
        auto sc = [&](int x, int y) {
            double v = 0.0;
            const Cell& c = sim.cell(x, y);
            if (c.t == MAGMA) v -= 80.0;
            if (c.burn > 0) v -= 14.0;
            if (t_ring_sim(sim, x, y) <= 8) v -= 40.0;
            if (cell_under_imminent_attack(sim, seat, x, y)) v -= 32.0;
            if (sim.is_water(x, y)) v -= 4.0;
            if (avoid_x >= 0) v += cheb(x, y, avoid_x, avoid_y) * 2.2;
            return v;
        };
        int best_d = -1;
        double best_s = sc(q.x, q.y);
        for (int d = 0; d < 4; ++d) {
            int nx = q.x + DX[d], ny = q.y + DY[d];
            if (!sim.passable(nx, ny)) continue;
            if (q.move_cd <= 1 && sim.player_at(nx, ny) >= 0) continue;
            double v = sc(nx, ny);
            if (v > best_s + 0.5) { best_s = v; best_d = d; }
        }
        return best_d >= 0 ? player::move(best_d) : player::idle();
    }

    Value enemy_best_attack(int seat, int target_seat) const {
        const Player& q = e->players[static_cast<size_t>(seat)];
        const Player& t = e->players[static_cast<size_t>(target_seat)];
        if (e_stun[seat] > 0 || e_cd[seat] > 0) return player::idle();
        int d = cheb(q.x, q.y, t.x, t.y);
        if (q.energy(WATER) >= R->jet_cost && (q.x == t.x || q.y == t.y) && d <= R->jet_range) {
            int dir = Engine::face_towards(q.x, q.y, t.x, t.y), len = 0, tx = -1, ty = -1;
            if (beam_first(*e, q.x, q.y, dir, R->jet_range, len, tx, ty) == target_seat) return player::jet(dir);
        }
        if (q.charging && q.charge >= R->spear_min && d > 0 && d <= R->spear_range(q.charge))
            return player::spear(t.x, t.y);
        if (q.energy(FIRE) >= R->flame_cost && (q.x == t.x || q.y == t.y) && d <= R->flame_range) {
            int dir = Engine::face_towards(q.x, q.y, t.x, t.y), len = 0, tx = -1, ty = -1;
            if (beam_first(*e, q.x, q.y, dir, R->flame_range, len, tx, ty) == target_seat) return player::flame(dir);
        }
        if (q.energy(WIND) >= 1) {
            int mp = std::min(q.energy(WIND), R->gust_max), r = R->gust_radius(mp);
            if (d <= r) {
                int sx = t.x > q.x ? 1 : (t.x < q.x ? -1 : 0), sy = t.y > q.y ? 1 : (t.y < q.y ? -1 : 0);
                int tx = t.x, ty = t.y;
                for (int k = 0; k < r + 1 - d; ++k) {
                    int nx = tx + sx, ny = ty + sy;
                    if (in(nx, ny) && e->cell(nx, ny).t == PIT) return player::gust(mp);
                    if (!e->passable(nx, ny)) return player::gust(mp);
                    tx = nx; ty = ny;
                }
            }
        }
        if (q.energy(BOLT) >= R->chain_cost && d <= R->chain_range && (e->is_water(t.x, t.y) || e_wet[target_seat] > 0))
            return player::chain(target_seat);
        if (q.energy(FIRE) >= R->cost[FIRE] && d <= R->range[FIRE]) return player::fireball(t.x, t.y);
        if (q.energy(BOLT) >= R->cost[BOLT] && d <= R->range[BOLT] && e->is_water(t.x, t.y)) return player::strike(t.x, t.y);
        return player::idle();
    }

    // Smart self follow-up inside rollouts: escapes danger, grabs orb, AND fires READY SURGE/SPEAR/ROOT COMBO!
    Value simple_self_followup(const Engine& sim) const {
        const Player& p = sim.players[static_cast<size_t>(me)];
        if (!p.alive || p.stun > 1) return player::idle();
        // If holding a spear charge during cooldown, keep charging cleanly up to 4!
        if (p.cd > 1 && p.charging && p.charge < 4 && p.energy(BOLT) >= R->spear_cost && !cell_under_imminent_attack(sim, me, p.x, p.y)) {
            return player::charge();
        }
        // Start charging during cd > 1 ONLY if an enemy is rooted (freeze -> charge -> spear/surge combo!)
        if (p.cd > 1 && !p.charging && p.energy(BOLT) >= 2 && !cell_under_imminent_attack(sim, me, p.x, p.y)) {
            for (const Player& q : sim.players) {
                if (q.alive && q.team != team && q.root >= p.cd && cheb(p.x, p.y, q.x, q.y) <= 6)
                    return player::charge();
            }
        }
        // Steer own active tornado toward nearest enemy while waiting on cooldown (ONLY if NOT drawing or charging!)
        if (p.cd > 1 && p.chan_el < 0 && !p.charging && p.energy(WIND) >= R->steer_cost && !cell_under_imminent_attack(sim, me, p.x, p.y)) {
            for (const Tornado& t : sim.tornadoes) {
                if (t.owner != me || t.end <= sim.tick) continue;
                int bd = 999; const Player* bt = nullptr;
                for (const Player& q : sim.players)
                    if (q.alive && q.team != team) {
                        int d = cheb(t.x, t.y, q.x, q.y);
                        if (d < bd) { bd = d; bt = &q; }
                    }
                if (bt && bd <= 4) {
                    int dir = Engine::face_towards(t.x, t.y, bt->x, bt->y);
                    int ntx = t.x + DX[dir], nty = t.y + DY[dir];
                    if (sim.passable(ntx, nty) && cheb(ntx, nty, p.x, p.y) >= 2) return player::steer(dir);
                }
            }
        }
        // Fire ready Surge on lined-up enemy!
        if (p.cd <= 1 && p.charging && p.charge >= R->spear_min && p.energy(WATER) >= R->jet_cost) {
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == team) continue;
                if ((q.x == p.x || q.y == p.y) && cheb(p.x, p.y, q.x, q.y) <= R->jet_range) {
                    int dir = Engine::face_towards(p.x, p.y, q.x, q.y), len = 0, tx = -1, ty = -1;
                    if (beam_first(sim, p.x, p.y, dir, R->jet_range, len, tx, ty) == q.seat)
                        return player::jet(dir);
                }
            }
        }
        // Fire ready spear on a ROOTED enemy with clear LOS! (Exact payoff for sage's freeze->charge->spear!)
        if (p.cd <= 1 && p.charging && p.charge >= R->spear_min) {
            int sr = R->spear_range(p.charge);
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == team || q.root < 2) continue;
                int d = cheb(p.x, p.y, q.x, q.y);
                if (d == 0 || d > sr) continue;
                Shot sh; sh.x0 = p.x; sh.y0 = p.y; sh.x = q.x; sh.y = q.y;
                bool clear = true;
                for (int k = 1; k < sh.len(); ++k) {
                    auto [cx, cy] = sh.at(k);
                    if (sim.stops_beam(cx, cy)) { clear = false; break; }
                }
                if (clear) return player::spear(q.x, q.y);
            }
        }
        // Fire guaranteed close fireball on a rooted enemy!
        if (p.cd <= 1 && p.energy(FIRE) >= R->cost[FIRE]) {
            for (const Player& q : sim.players) {
                if (!q.alive || q.team == team || q.root < 3) continue;
                if (cheb(p.x, p.y, q.x, q.y) <= 3 && !cell_under_imminent_attack(sim, me, p.x, p.y))
                    return player::fireball(q.x, q.y);
            }
        }
        if (p.root <= 1 && p.move_cd <= 1) {
            if ((sim.orb_here || sim.orb_next <= sim.tick + 1) &&
                std::abs(p.x - orb_x) + std::abs(p.y - orb_y) == 1 &&
                sim.passable(orb_x, orb_y) && sim.player_at(orb_x, orb_y) < 0)
                return player::move(Engine::face_towards(p.x, p.y, orb_x, orb_y));
            if (cell_under_imminent_attack(sim, me, p.x, p.y)) {
                int best_d = -1;
                double best_s = eval_pos(sim, p.x, p.y);
                for (int d = 0; d < 4; ++d) {
                    int nx = p.x + DX[d], ny = p.y + DY[d];
                    if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
                    double s = eval_pos(sim, nx, ny);
                    if (s > best_s) { best_s = s; best_d = d; }
                }
                if (best_d >= 0) return player::move(best_d);
            }
        }
        return player::idle();
    }

    double eval_state(const Engine& sim) const {
        const Player& p0 = self();
        const Player& p1 = sim.players[static_cast<size_t>(me)];
        if (!p1.alive) return -780.0 - std::max(0, R->max_ticks - sim.tick) * 0.05;
        if (sim.finished) {
            auto r = sim.ranking();
            int place = static_cast<int>(r.size());
            for (size_t i = 0; i < r.size(); ++i) if (r[i] == team) { place = static_cast<int>(i); break; }
            double sc = 100.0 * (R->team_count - 1 - place) / std::max(1, R->team_count - 1) + p1.kills * kill_val;
            return 340.0 + sc * 2.0;
        }

        double score = 0.0;
        double self_hp_w = 1.95;
        if (is_duel) {
            for (const Player& q : e->players)
                if (is_en(q) && p0.hp >= q.hp + 25) self_hp_w = 2.25;  // protect big orb/HP lead!
        }
        score += (p1.hp - p0.hp) * self_hp_w;
        if (p1.hp < 35 && p0.hp >= 35) score -= 25.0;
        if (p1.hp < 18 && p0.hp >= 18) score -= 40.0;

        int my_kills = p1.kills - p0.kills;
        score += my_kills * kill_val * (is_duel ? 1.35 : 1.65);
        for (const Player& q0 : e->players) {
            if (q0.seat == me || !q0.alive) continue;
            const Player& q1 = sim.players[static_cast<size_t>(q0.seat)];
            int dmg = q0.hp - q1.hp;
            if (q0.team == team) {
                score -= dmg * 1.5;
                if (!q1.alive) score -= 190.0;
            } else {
                int my_dmg = sim.dmg_to[q0.seat * np + me] - e->dmg_to[q0.seat * np + me];
                if (is_duel) {
                    score += dmg * 1.40;
                    if (!q1.alive) score += kill_val * 1.25;
                } else {
                    double dm = (q0.hp <= 40) ? 1.55 : 1.30;  // hunt low-HP kills in FFA!
                    score += my_dmg * dm + (dmg - my_dmg) * 0.25;
                    if (!q1.alive && my_kills == 0) score += 18.0;
                }
                if (q1.alive) {
                    if (q1.stun > 0) score += std::min(q1.stun, 4) * (is_duel ? 5.8 : 3.8);
                    if (q1.burning > q0.burning) score += 7.0;
                    if (q1.wet > q0.wet && p1.energy(BOLT) >= 2) score += 5.5;
                    // Reward pushing enemy closer to the closing magma ring!
                    if (t_ring_sim(sim, q1.x, q1.y) <= 35 && sim.layer_of(q1.x, q1.y) < sim.layer_of(q0.x, q0.y))
                        score += (sim.layer_of(q0.x, q0.y) - sim.layer_of(q1.x, q1.y)) * (is_duel ? 8.5 : 5.5);
                    if (q1.root > q0.root) {
                        const Cell& qc = sim.cell(q1.x, q1.y);
                        bool recent_frz = (q0.seat < 64 && now - g_last_freeze_tick[q0.seat] < 12);
                        if (qc.t == MAGMA) score += 19.0;
                        else if (qc.burn > 0) score += 9.5;
                        else if (cheb(q1.x, q1.y, orb_x, orb_y) == 1 && (sim.orb_here || sim.orb_next <= sim.tick + 6)) score += 10.0;
                        else if (q0.root > 1 || recent_frz) score += 0.0;
                        else if (p1.energy(BOLT) >= 4 && cheb(p1.x, p1.y, q1.x, q1.y) <= 6) score += 11.0;
                        else if (p1.energy(FIRE) >= R->cost[FIRE] && cheb(p1.x, p1.y, q1.x, q1.y) <= 3) score += 8.0;
                        else score += 0.5;
                    }
                }
            }
        }

        if (p1.stun > 0) score -= std::min(p1.stun, 4) * 8.5;
        if (p1.root > 0 && p0.root == 0) score -= 5.0;
        if (p1.burning > p0.burning) score -= 10.5;
        if (p1.wet > p0.wet && (any_enemy_bolt || any_enemy_ice)) score -= 4.5;

        auto slot_val = [&](const Player& p) {
            double t = 0.0;
            for (int i = 0; i < p.nslots; ++i) t += p.slot_en[i] * el_val(p.slot_el[i]) * 0.98;
            return t;
        };
        score += (slot_val(p1) - slot_val(p0));
        if (p1.chan_el >= 0 && p0.find_slot(p1.chan_el) < 0 && p1.nslots == p0.nslots) {
            int lost_el = p0.slot_el[p0.nslots - 1], lost_en = p0.slot_en[p0.nslots - 1];
            double upg = (el_val(p1.chan_el) - el_val(lost_el)) * 12.0 - lost_en * 0.45;
            if (upg > 4.0) score += upg;
        }
        // Safe charge credit (never encourage sitting idle at spawn holding a charge with no target!)
        if (p1.charging && p1.charge > 0 && !pocket_escape) {
            int near_en = 999;
            for (const Player& q : sim.players)
                if (q.alive && q.team != team) near_en = std::min(near_en, cheb(p1.x, p1.y, q.x, q.y));
            if (near_en <= 7 && t_ring_sim(sim, p1.x, p1.y) > 16) {
                score += std::min(p1.charge, 6) * (p1.energy(WATER) >= R->jet_cost ? 3.2 : 1.8);
            }
        }
        if (p1.chan_el >= 0 && p1.energy(p1.chan_el) < R->energy_cap && sim.source_near(p1.chan_el, p1.x, p1.y))
            score += 2.2 * el_val(p1.chan_el);

        for (const Tornado& t : sim.tornadoes) {
            if (t.owner != me || t.end <= sim.tick) continue;
            int near_en = 999;
            for (const Player& q : sim.players)
                if (q.alive && q.team != team) near_en = std::min(near_en, cheb(t.x, t.y, q.x, q.y));
            double tv = t.kind == TK_STORM ? 19.0 : (t.kind == TK_FIRE ? 14.0 : 7.5);
            if (near_en <= 2) tv += 9.5;
            else if (near_en <= 4) tv += 5.0;
            else tv *= 0.30;
            score += tv * std::min(1.0, (t.end - sim.tick) / 24.0);
        }
        for (const Rain& r : sim.rains) {
            if (r.owner != me || r.end <= sim.tick || p1.energy(BOLT) < 4) continue;
            int en_in = 0;
            for (const Player& q : sim.players)
                if (q.alive && q.team != team && cheb(r.x, r.y, q.x, q.y) <= 1) ++en_in;
            if (en_in > 0) score += 7.0 * en_in;
        }
        for (const Shot& sh : sim.shots) {
            if (sh.owner == me && sh.skill == SK_STRIKE) {
                for (const Tornado& t : sim.tornadoes)
                    if (t.x == sh.x && t.y == sh.y && t.owner == me && t.kind != TK_STORM) score += 13.0;
            }
        }

        score += eval_pos(sim, p1.x, p1.y);
        int p1i = sim.idx(p1.x, p1.y);
        score -= threat[p1i] * 0.36;
        score -= pitr[p1i] * 0.56;
        score -= tfall[p1i] * 0.65;
        score -= p1.cd * 0.85;
        return score;
    }
};

struct Cand {
    Value act;
    double pre = -1e18;
    int cat = 0;
    int freeze_seat = -1;
};

Value choose_action(const player::Game& g) {
    if (g.turn == 0) {
        for (int i = 0; i < 64; ++i) g_last_freeze_tick[i] = -1000;
    }
    double start_t = cpu_ms();
    Ctx ctx;
    ctx.build(g, start_t);
    const Engine& e = *ctx.e;
    const Rules& R = *ctx.R;
    const Player& me = ctx.self();
    const int my = ctx.me, mx = me.x, myy = me.y, w = ctx.w, h = ctx.h;

    if (ctx.e_stun[my] > 0) return player::idle();

    const bool can_cast = (ctx.e_cd[my] == 0);
    const bool mv0 = (ctx.mv0[my] != 0), mvW = (ctx.mvW[my] != 0);
    const int ef = me.energy(FIRE), ew = me.energy(WATER), eb = me.energy(BOLT), ei = me.energy(ICE), en = me.energy(WIND);
    const int my_i = ctx.idx(mx, myy);
    const bool urgent = (e.cell(mx, myy).t == MAGMA || ctx.ring_warn[my_i] >= 2 || ctx.imm[my_i] >= 6.0 ||
                         ctx.pitr[my_i] >= 25.0 || e.cell(mx, myy).burn > 0);
    const bool evac_now = (ctx.pocket_escape && (ctx.evac_deadline - ctx.now <= ctx.evac_dist[my_i] + 75));

    std::vector<Cand> cands;
    cands.reserve(180);
    auto add = [&](Value act, double pre, int cat, int frz_seat = -1) { cands.push_back({std::move(act), pre, cat, frz_seat}); };

    // 1. IDLE (cat 0)
    {
        double s = 0.0;
        if (me.chan_el >= 0 && me.energy(me.chan_el) < R.energy_cap && e.source_near(me.chan_el, mx, myy) && !evac_now)
            s += 7.0 * ctx.el_val(me.chan_el);
        if (me.charging && me.charge < R.spear_max && eb >= 1 && !urgent && !evac_now)
            s += (ew >= R.jet_cost ? 10.0 : 5.0);
        add(player::idle(), s, 0);
    }

    // 2. MOVE (cat 1)
    if (mvW) {
        double cur_p = ctx.eval_pos(e, mx, myy);
        for (int d = 0; d < 4; ++d) {
            int nx = mx + DX[d], ny = myy + DY[d];
            if (!e.passable(nx, ny)) continue;
            if (mv0 && e.player_at(nx, ny) >= 0) continue;
            double s = ctx.eval_pos(e, nx, ny) - cur_p;
            s += (ctx.imm[my_i] - ctx.imm[ctx.idx(nx, ny)]) * 0.85;
            s += (ctx.haz[my_i] - ctx.haz[ctx.idx(nx, ny)]) * 0.55;
            if (nx == ctx.orb_x && ny == ctx.orb_y && (e.orb_here || e.orb_next <= ctx.now + 1)) s += 60.0;
            add(player::move(d), s, 1);
        }
    }

    // 3. DRAW (cat 2) - NEVER stop to draw/swap when an enemy tornado is right next to us!
    bool near_enemy_tornado = false;
    for (const Tornado& t : e.tornadoes)
        if (t.end > ctx.now && e.players[t.owner].team != ctx.team && cheb(mx, myy, t.x, t.y) <= 2)
            near_enemy_tornado = true;
    if (!evac_now && !near_enemy_tornado) {
        for (int el = 0; el < EL_COUNT; ++el) {
            if (me.energy(el) >= R.energy_cap || !e.source_near(el, mx, myy)) continue;
            int si = me.find_slot(el);
            bool swap = (si < 0 && me.nslots >= R.slot_cap);
            double s = 0.0;
            if (swap) {
                int lost = me.slot_el[me.nslots - 1], len = me.slot_en[me.nslots - 1];
                double gv = ctx.el_val(el) * 10.5, lv = ctx.el_val(lost) * (len + 4.0);
                if (gv < lv + 3.0) continue;
                s += (gv - lv) * 1.4;
            }
            int cur = me.energy(el);
            s += (me.chan_el == el ? 2.0 : 1.0) * 3.0 * ctx.el_val(el) * (cur <= 3 ? 1.9 : (cur <= 6 ? 1.35 : 0.8));
            if (urgent) s -= 30.0;
            add(player::draw(el), s, 2);
        }
    }

    // 4. CHARGE SPEAR (cat 3) - prioritize FREE charging during cd >= 2, NEVER sit at spawn charging!
    if (!urgent && !evac_now && ctx.now >= 12 && me.charge < R.spear_max && eb >= R.spear_cost) {
        int near_d = 999;
        bool line_t = false;
        bool rooted_t = false;
        for (const Player& q : e.players) {
            if (!ctx.is_en(q)) continue;
            int d = cheb(mx, myy, q.x, q.y);
            near_d = std::min(near_d, d);
            if ((q.x == mx || q.y == myy) && d <= R.jet_range) line_t = true;
            if (ctx.e_root[q.seat] >= 3 && d <= 6) rooted_t = true;
        }
        if (near_d <= 6 && (me.charge < 4 || (me.charge < 6 && (!can_cast || ew >= R.jet_cost)))) {
            double s = (!can_cast ? 18.0 : 4.5) + (ew >= R.jet_cost ? 7.5 : 2.0) + (line_t ? 6.5 : 0.0) + (rooted_t ? 20.0 : 0.0);
            if (me.charge >= 4) s -= 3.5;
            add(player::charge(), s, 3);
        }
    }

    // 5. STEER OWN TORNADO (cat 4) - ignores cooldown!
    if (en >= R.steer_cost && !urgent && !evac_now) {
        const Tornado* mine = nullptr;
        for (const Tornado& t : e.tornadoes)
            if (t.owner == my && t.end > ctx.now) mine = &t;
        if (mine) {
            for (int d = 0; d < 4; ++d) {
                int nx = mine->x + DX[d], ny = mine->y + DY[d];
                if (!e.passable(nx, ny)) continue;
                double s = 0.0;
                int cx = mine->x, cy = mine->y, kind = mine->kind;
                for (int st = 1; st <= 5; ++st) {
                    cx += DX[d]; cy += DY[d];
                    if (!e.passable(cx, cy)) break;
                    double dec = st == 1 ? 1.5 : (st == 2 ? 0.9 : (st == 3 ? 0.5 : 0.25));
                    if (kind == TK_PLAIN) {
                        if (e.burning(e.cell(cx, cy))) { s += 9.5 * dec; kind = TK_FIRE; }
                        else if (e.is_water(cx, cy)) { s += 5.5 * dec; kind = TK_WATER; }
                    }
                    int dmg = kind == TK_FIRE ? R.tornado_fire_damage : (kind == TK_STORM ? R.storm_damage : R.tornado_damage);
                    for (const Player& q : e.players) {
                        if (!q.alive || cheb(q.x, q.y, cx, cy) > 1) continue;
                        if (q.team == ctx.team) s -= dmg * 1.4 * dec;
                        else {
                            s += (dmg + 5.5) * dec;
                            int ql = e.layer_of(q.x, q.y);
                            if (ctx.t_ring(q.x, q.y) <= 24 && e.layer_of(q.x + DX[d], q.y + DY[d]) < ql) s += 18.0 * dec;
                            if (ctx.mpits > 0) {
                                int sx = q.x > cx ? 1 : (q.x < cx ? -1 : 0), sy = q.y > cy ? 1 : (q.y < cy ? -1 : 0);
                                if ((sx && ctx.in(q.x + sx, q.y) && e.cell(q.x + sx, q.y).t == PIT) ||
                                    (sy && ctx.in(q.x, q.y + sy) && e.cell(q.x, q.y + sy).t == PIT) ||
                                    (sx && sy && ctx.in(q.x + sx, q.y + sy) && e.cell(q.x + sx, q.y + sy).t == PIT))
                                    s += 30.0 * dec;
                            }
                        }
                    }
                }
                if (mine->end - ctx.now <= 14 && s > 3.0) s += 8.0;
                if (!can_cast && s > 3.0) s += 8.0;
                if (s > 2.0) add(player::steer(d), s, 4);
            }
        }
    }

    // 6. CAST SKILLS
    if (can_cast) {
        // 6a. FIREBALL (cat 5)
        if (ef >= R.cost[FIRE]) {
            for (const Player& q : e.players) {
                if (!ctx.is_en(q)) continue;
                int d = cheb(mx, myy, q.x, q.y);
                if (d > R.range[FIRE]) continue;
                double s = (12.0 + (ctx.e_wet[q.seat] == 0 ? 7.0 : 0.0)) + (q.hp <= 15 ? 18.0 : 0.0);
                if (d <= 2) s += 5.5;
                else if (ctx.e_root[q.seat] < d && ctx.e_stun[q.seat] < d) s -= (d - 2) * 2.2;
                if (ctx.e_root[q.seat] >= d || ctx.e_stun[q.seat] >= d) s += 14.0;
                if (cheb(mx, myy, q.x, q.y) <= 1 && (q.x == mx || q.y == myy)) s -= 10.0;
                add(player::fireball(q.x, q.y), s - ctx.en_cost(FIRE) * 2.3, 5);
            }
            if (cheb(mx, myy, ctx.orb_x, ctx.orb_y) <= R.range[FIRE] && (e.orb_here || e.orb_next <= ctx.now + 6)) {
                for (const Player& q : e.players)
                    if (ctx.is_en(q) && cheb(q.x, q.y, ctx.orb_x, ctx.orb_y) == 1) {
                        add(player::fireball(ctx.orb_x, ctx.orb_y), 16.0, 5); break;
                    }
            }
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (cheb(mx, myy, x, y) <= R.range[FIRE] && e.cell(x, y).t == TOWER && e.cell(x, y).hp <= 24) {
                        int d = Engine::face_towards(mx, myy, x, y), en_in = 0;
                        for (int k = 1; k <= R.tower_fall; ++k) {
                            int cx = x + DX[d] * k, cy = y + DY[d] * k;
                            if (!ctx.in(cx, cy)) break;
                            int q = e.player_at(cx, cy);
                            if (q >= 0 && e.players[q].team != ctx.team) ++en_in;
                        }
                        if (en_in > 0) add(player::fireball(x, y), en_in * (e.cell(x, y).hp <= 12 ? 36.0 : 9.0), 5);
                    }
        }

        // 6b. FLAME (cat 6)
        if (ef >= R.flame_cost) {
            for (int d = 0; d < 4; ++d) {
                double s = 0.0; int hit = 0;
                for (int k = 1; k <= R.flame_range; ++k) {
                    int cx = mx + DX[d] * k, cy = myy + DY[d] * k;
                    if (!ctx.in(cx, cy)) break;
                    const Cell& c = e.cell(cx, cy);
                    if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT) break;
                    if (c.wall > 0) { s += 5.0; break; }
                    if (c.t == WOOD || c.t == TOWER) { if (e.flammable(c)) s += (c.t == TOWER ? 7.0 : 2.0); break; }
                    int q = e.player_at(cx, cy);
                    if (q >= 0 && q != my) { s += e.players[q].team != ctx.team ? 15.0 : -18.0; if (e.players[q].team != ctx.team) ++hit; }
                }
                if (hit > 0 || s >= 6.0) add(player::flame(d), s, 6);
            }
        }

        // 6c. JET & SURGE (cat 7)
        if (ew >= R.jet_cost) {
            bool surge = (me.charging && me.charge >= R.spear_min);
            for (int d = 0; d < 4; ++d) {
                int len = 0, tx = -1, ty = -1;
                int v = ctx.beam_first(e, mx, myy, d, R.jet_range, len, tx, ty);
                double s = 0.0;
                if (v >= 0 && e.players[v].team != ctx.team) {
                    s += surge ? (R.spear_damage(me.charge) + 26.0) : 11.0;
                    int px = e.players[v].x + DX[d], py = e.players[v].y + DY[d];
                    int px2 = px + DX[d], py2 = py + DY[d];
                    if ((ctx.in(px, py) && e.cell(px, py).t == PIT) ||
                        (e.passable(px, py) && ctx.in(px2, py2) && e.cell(px2, py2).t == PIT)) s += 50.0;
                    if (px == ctx.orb_x && py == ctx.orb_y && e.orb_here) s -= 25.0;
                    if (e.players[v].x == ctx.orb_x && e.players[v].y == ctx.orb_y && e.orb_next <= ctx.now + 3) s += 32.0;
                } else if (v >= 0 && e.players[v].team == ctx.team) s -= 22.0;
                if (surge && len > 0) {
                    for (int k = 1; k <= len; ++k) {
                        int cx = mx + DX[d] * k, cy = myy + DY[d] * k;
                        if (e.is_water(cx, cy)) {
                            int id = ctx.cid[ctx.idx(cx, cy)];
                            if (id >= 0 && ctx.cen[id] > 0 && !ctx.cme[id]) s += 36.0 * ctx.cen[id];
                        }
                    }
                }
                if (tx >= 0 && e.cell(tx, ty).hp <= R.jet_damage + (surge ? R.spear_damage(me.charge) : 0)) s += 24.0;
                if (s > 4.0) add(player::jet(d), s, 7);
            }
        }

        // 6d. WATERBALL (cat 8) - never water our own feet into a bolt swamp (P9/m06 fix!)
        if (ew >= R.cost[WATER]) {
            for (const Player& q : e.players) {
                if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.range[WATER] || ctx.e_wet[q.seat] >= 12) continue;
                if (ctx.any_enemy_bolt && cheb(mx, myy, q.x, q.y) <= 1 && me.hp <= 85 && ctx.e_burn[my] < 8) continue;
                double s = eb >= 4 ? 14.0 : (ei >= 1 ? 6.0 : 2.0);
                for (const Player& f : e.players)
                    if (ctx.is_en(f) && f.energy(ICE) >= 1 && cheb(f.x, f.y, q.x, q.y) <= R.range[ICE] + 1) s -= 7.0;
                if (s > 4.0) add(player::waterball(q.x, q.y), s - ctx.en_cost(WATER) * 2.0, 8);
            }
            if (ctx.e_burn[my] >= 10 && !e.is_water(mx, myy) && (!ctx.any_enemy_bolt || ctx.e_burn[my] >= 18))
                add(player::waterball(mx, myy), 12.0, 8);
        }

        // 6e. RAIN (cat 9) - don't rain on our own feet when enemies hold bolt!
        if (ew >= R.rain_cost && (eb >= 4 || ctx.e_burn[my] >= 14)) {
            for (const Player& q : e.players) {
                if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.rain_range) continue;
                if (ctx.any_enemy_bolt && cheb(mx, myy, q.x, q.y) <= 1 && me.hp <= 90) continue;
                bool dup = false;
                for (const Rain& r : e.rains) if (cheb(r.x, r.y, q.x, q.y) <= 2 && r.end - ctx.now > 16) dup = true;
                if (dup) continue;
                int cluster = 0;
                for (const Player& q2 : e.players)
                    if (ctx.is_en(q2) && cheb(q2.x, q2.y, q.x, q.y) <= 1) ++cluster;
                bool on_orb = (cheb(q.x, q.y, ctx.orb_x, ctx.orb_y) <= 1);
                if (cluster >= 2 || on_orb || ctx.e_root[q.seat] >= 2 || ctx.e_stun[q.seat] >= 2 || ctx.e_mcd[q.seat] >= 2)
                    add(player::rain(q.x, q.y), 10.0 * cluster + (on_orb ? 10.0 : 0.0), 9);
            }
        }

        // 6f. STRIKE (cat 10)
        if (eb >= R.cost[BOLT]) {
            int lt = ctx.now + R.bolt_delay;
            std::vector<int> seen;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (cheb(mx, myy, x, y) > R.range[BOLT]) continue;
                    int id = ctx.cid[ctx.idx(x, y)];
                    if (id < 0 || ctx.cen[id] == 0 || std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
                    seen.push_back(id);
                    double s = 0.0;
                    for (const Player& q : e.players) {
                        if (!q.alive || ctx.cid[ctx.idx(q.x, q.y)] != id) continue;
                        double p = ctx.water_trap_prob(q.seat, id, lt);
                        s += ctx.dmg_val(q.seat, R.zap_damage, R.zap_stun) * (q.seat == my ? 1.0 : p);
                    }
                    if (s > 12.0) add(player::strike(x, y), s, 10);
                }
            for (const Player& q : e.players) {
                if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.range[BOLT] || e.is_water(q.x, q.y)) continue;
                if (ctx.e_root[q.seat] >= R.bolt_delay || ctx.e_stun[q.seat] >= R.bolt_delay)
                    add(player::strike(q.x, q.y), ctx.dmg_val(q.seat, R.strike_damage, R.strike_stun), 10);
            }
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (cheb(mx, myy, x, y) <= R.range[BOLT] && e.cell(x, y).t == TOWER && e.cell(x, y).hp <= R.strike_damage) {
                        int d = Engine::face_towards(mx, myy, x, y), en_in = 0;
                        for (int k = 1; k <= R.tower_fall; ++k) {
                            int cx = x + DX[d] * k, cy = y + DY[d] * k;
                            if (!ctx.in(cx, cy)) break;
                            int q = e.player_at(cx, cy);
                            if (q >= 0 && e.players[q].team != ctx.team) ++en_in;
                        }
                        if (en_in > 0) add(player::strike(x, y), 32.0 * en_in, 10);
                    }
            for (const Tornado& t : e.tornadoes) {
                if (t.kind != TK_STORM && t.end - ctx.now >= 15 && cheb(mx, myy, t.x, t.y) <= R.range[BOLT] &&
                    (t.heading < 0 || t.next_move > lt)) {
                    int nen = 0;
                    for (const Player& q : e.players) if (ctx.is_en(q) && cheb(q.x, q.y, t.x, t.y) <= 2) ++nen;
                    if (nen > 0) add(player::strike(t.x, t.y), 17.0 * nen + (t.owner == my ? 8.0 : 0.0), 10);
                }
            }
            if (cheb(mx, myy, ctx.orb_x, ctx.orb_y) <= R.range[BOLT] && (e.orb_here || e.orb_next <= lt)) {
                for (const Player& q : e.players)
                    if (ctx.is_en(q) && cheb(q.x, q.y, ctx.orb_x, ctx.orb_y) <= 2) {
                        add(player::strike(ctx.orb_x, ctx.orb_y), e.is_water(ctx.orb_x, ctx.orb_y) ? 34.0 : 12.0, 10); break;
                    }
            }
        }

        // 6g. CHAIN (cat 11)
        if (eb >= R.chain_cost) {
            for (const Player& q : e.players) {
                if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.chain_range) continue;
                double s = 12.0 + (e.is_water(q.x, q.y) ? 30.0 : (ctx.e_wet[q.seat] > 0 ? 18.0 : 0.0));
                if (q.hp <= 12) s += ctx.kill_val;
                if (cheb(mx, myy, q.x, q.y) == R.chain_range && ctx.mv0[q.seat]) s *= 0.55;
                add(player::chain(q.seat), s - ctx.en_cost(BOLT) * 2.0, 11);
            }
        }

        // 6h. SPEAR (cat 12) - verify clear LOS (no hitting walls!)
        if (me.charging && me.charge >= R.spear_min) {
            int sr = R.spear_range(me.charge), sdmg = R.spear_damage(me.charge);
            for (const Player& q : e.players) {
                if (!ctx.is_en(q)) continue;
                int d = cheb(mx, myy, q.x, q.y);
                if (d == 0 || d > sr) continue;
                Shot sh; sh.x0 = mx; sh.y0 = myy; sh.x = q.x; sh.y = q.y;
                bool clear = true;
                for (int k = 1; k < sh.len(); ++k) {
                    auto [cx, cy] = sh.at(k);
                    if (e.stops_beam(cx, cy)) { clear = false; break; }
                }
                if (!clear) continue;
                add(player::spear(q.x, q.y), sdmg + (ctx.e_wet[q.seat] > 0 || e.is_water(q.x, q.y) ? 20.0 : 0.0) +
                    (ctx.e_root[q.seat] >= 2 ? 15.0 : 0.0), 12);
            }
        }

        // 6i. FREEZE (cat 13)
        if (ei >= 1) {
            // Only self-freeze to stop a water-component zap (never root self directly under a strike/spear!)
            bool direct_shot_on_me = false;
            for (const Shot& sh : e.shots) {
                if (sh.t1 < ctx.now || sh.t1 > ctx.now + 7) continue;
                if (sh.skill == SK_STRIKE && sh.x == mx && sh.y == myy) direct_shot_on_me = true;
                else if (sh.skill == SK_SPEAR && sh.owner != my) {
                    for (int k = sh.pos + 1; k <= sh.len(); ++k) {
                        auto [cx, cy] = sh.at(k);
                        if (e.stops_beam(cx, cy)) break;
                        if (cx == mx && cy == myy) { direct_shot_on_me = true; break; }
                    }
                }
            }
            if (!direct_shot_on_me && ctx.zapd[my_i] >= 20.0 && e.is_water(mx, myy))
                add(player::freeze(mx, myy, 1), ctx.zapd[my_i] + 22.0, 13);
            for (const Shot& sh : e.shots) {
                if (sh.skill != SK_WATERBALL || sh.owner == my) continue;
                auto [bx, by] = e.ball_at(sh, ctx.now);
                if (cheb(mx, myy, bx, by) <= R.range[ICE]) add(player::freeze(bx, by, 1), 24.0, 13);
            }
            bool self_in_zapped_water = (e.is_water(mx, myy) && (ctx.zapd[my_i] >= 20.0 || ctx.imm[my_i] >= 20.0));
            for (const Player& q : e.players) {
                if (self_in_zapped_water) break;  // save yourself or move out, don't freeze someone else!
                if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.range[ICE] + 1 || ctx.e_root[q.seat] >= 2) continue;
                if (q.seat < 64 && ctx.now - g_last_freeze_tick[q.seat] < 12) continue;  // never spam freeze twice in a row!
                int d_en = cheb(mx, myy, q.x, q.y);
                bool trap = (e.cell(q.x, q.y).t == MAGMA || e.cell(q.x, q.y).burn > 0 ||
                             ctx.haz[ctx.idx(q.x, q.y)] >= 16.0 ||
                             (cheb(q.x, q.y, ctx.orb_x, ctx.orb_y) == 1 && (e.orb_here || e.orb_next <= ctx.now + 8)));
                // Unlock sage's 100% guaranteed root-kill combo: freeze -> charge(2) -> charge(4) -> spear/surge!
                bool combo_spear = (eb >= 4 && d_en <= 6 && !urgent);
                bool combo_fire = (ef >= R.cost[FIRE] && d_en <= 3 && !urgent);
                bool peel = (d_en <= 2 && me.hp <= 45);
                if (!trap && !combo_spear && !combo_fire && !peel) continue;
                int fx = q.x, fy = q.y;
                if (ctx.e_wet[q.seat] > 0 && (e.is_water(q.x, q.y) || e.cell(q.x, q.y).burn > 0 || e.cell(q.x, q.y).t == MAGMA)) {
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            int ax = q.x + dx, ay = q.y + dy;
                            if (ctx.in(ax, ay) && !e.is_water(ax, ay) && cheb(mx, myy, ax, ay) <= R.range[ICE]) {
                                fx = ax; fy = ay; break;
                            }
                        }
                }
                if (cheb(mx, myy, fx, fy) <= R.range[ICE] && cheb(mx, myy, fx, fy) >= 2) {
                    double fv = trap ? 22.0 : (combo_spear ? 21.0 : (combo_fire ? 17.0 : 12.0));
                    add(player::freeze(fx, fy, 1), fv, 13, q.seat);
                }
            }
        }

        // 6j. SHIELD (cat 14)
        if (ei >= R.cost[ICE]) {
            for (int d = 0; d < 4; ++d) {
                auto sc = e.shield_cells(mx, myy, d);
                if (sc.empty()) continue;
                double s = 0.0;
                for (const Shot& sh : e.shots)
                    if (sh.skill == SK_SPEAR && sh.owner != my)
                        for (int k = sh.pos + 1; k <= sh.len(); ++k) {
                            auto [cx, cy] = sh.at(k);
                            if (std::find(sc.begin(), sc.end(), ctx.idx(cx, cy)) != sc.end()) { s += sh.dmg; break; }
                        }
                for (const Player& q : e.players)
                    if (ctx.is_en(q) && cheb(mx, myy, q.x, q.y) <= 5 && d == Engine::face_towards(mx, myy, q.x, q.y) &&
                        ((q.charging && q.charge >= 3) || (ctx.pitr[my_i] >= 25.0 && q.energy(WATER) >= 2)))
                        s += 18.0;
                for (const Tornado& t : e.tornadoes)
                    if (t.owner != my && cheb(mx, myy, t.x, t.y) <= 3 && d == Engine::face_towards(mx, myy, t.x, t.y))
                        s += 12.0;
                if (s >= 10.0) add(player::shield(d), s, 14);
            }
        }

        // 6k. GUST (cat 15)
        if (en >= 1) {
            int mp = std::min(en, R.gust_max);
            std::array<int, 5> plist{1, 2, 3, 4, 6};
            for (int p : plist) {
                if (p > mp) continue;
                int r = R.gust_radius(p);
                double s = 0.0; bool rel = false;
                for (const Player& q : e.players)
                    if (ctx.is_en(q) && cheb(mx, myy, q.x, q.y) <= r) { s += 9.5; rel = true; }
                for (const Shot& sh : e.shots) {
                    if (sh.skill == SK_STRIKE || sh.owner == my || p < e.shot_weight(sh)) continue;
                    auto bp = sh.skill == SK_SPEAR ? sh.at(sh.pos) : e.ball_at(sh, ctx.now);
                    if (cheb(mx, myy, bp.first, bp.second) <= r) { s += 22.0; rel = true; }
                }
                for (const Tornado& t : e.tornadoes) {
                    if (e.players[t.owner].team == ctx.team) continue;
                    int td = cheb(mx, myy, t.x, t.y);
                    if (td > r) continue;
                    // Don't blow 6 wind & 6 cd on a far-away tornado we can easily sidestep! (P10/m09 fix!)
                    if (td >= 3 && en < 9 && !(t.kind == TK_FIRE || t.kind == TK_STORM)) continue;
                    int rem = t.end - ctx.now;
                    int cut = p * R.gust_cut;
                    if (td <= 2 || cut >= rem) {
                        s += (cut >= rem ? 18.0 : 10.0) - (p > 4 && cut - R.gust_cut >= rem ? 4.0 : 0.0);
                        rel = true;
                    }
                }
                if (rel) add(player::gust(p), s - p * 1.35, 15);
            }
        }

        // 6l. TORNADO (cat 16)
        if (en >= R.cost[WIND]) {
            bool has_live = false;
            for (const Tornado& t : e.tornadoes) if (t.owner == my && t.end - ctx.now > 16) has_live = true;
            if (!has_live) {
                for (const Shot& sh : e.shots) {
                    if (sh.owner == my && sh.skill == SK_STRIKE && sh.t1 >= ctx.now && sh.t1 <= ctx.now + 2 &&
                        e.passable(sh.x, sh.y) && cheb(mx, myy, sh.x, sh.y) <= R.range[WIND] && cheb(mx, myy, sh.x, sh.y) >= 2)
                        add(player::tornado(sh.x, sh.y), 34.0, 16);
                }
                int added = 0;
                for (const Player& q : e.players) {
                    if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > R.range[WIND] + 1) continue;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            int tx = q.x + dx, ty = q.y + dy;
                            if (!e.passable(tx, ty) || cheb(mx, myy, tx, ty) > R.range[WIND] || cheb(mx, myy, tx, ty) <= 1) continue;
                            double s = 11.0 + (e.burning(e.cell(tx, ty)) ? 11.0 : 0.0) + (e.is_water(tx, ty) ? 5.0 : 0.0);
                            if (ctx.mpits > 0) {
                                int sx = q.x > tx ? 1 : (q.x < tx ? -1 : 0), sy = q.y > ty ? 1 : (q.y < ty ? -1 : 0);
                                if ((sx && ctx.in(q.x + sx, q.y) && e.cell(q.x + sx, q.y).t == PIT) ||
                                    (sy && ctx.in(q.x, q.y + sy) && e.cell(q.x, q.y + sy).t == PIT)) s += 32.0;
                            }
                            if (s >= 12.0 && added < 6) { add(player::tornado(tx, ty), s, 16); ++added; }
                        }
                }
            }
        }
    }

    if (cands.empty()) return player::idle();

    // Stage 1 Pool: top diverse candidates (up to 32)
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.pre > b.pre; });
    std::vector<Cand> pool;
    pool.reserve(34);
    std::array<int, 18> ccnt{};
    for (const Cand& c : cands) {
        int cap = (c.cat == 1) ? 4 : ((c.cat == 5 || c.cat == 7 || c.cat == 10 || c.cat == 13 || c.cat == 15) ? 3 : 2);
        if (ccnt[c.cat] < cap) { pool.push_back(c); ++ccnt[c.cat]; }
        if (pool.size() >= 32) break;
    }

    std::vector<Value> idle_all(ctx.np, player::idle());
    std::vector<Value> prof_atk = idle_all, prof_eva = idle_all;
    for (const Player& q : e.players) {
        if (!ctx.is_en(q) || cheb(mx, myy, q.x, q.y) > 8) continue;
        Value atk = ctx.enemy_best_attack(q.seat, my);
        prof_atk[q.seat] = !atk.obj_val.empty() ? atk : ctx.smart_opp_dodge(e, q.seat);
        prof_eva[q.seat] = ctx.smart_opp_dodge(e, q.seat, mx, myy);
    }

    auto rollout = [&](const Value& my_act, const std::vector<Value>& opp0, bool reactive_opp, int horizon, bool& rej) -> double {
        Engine sim = e;
        std::vector<Value> acts = opp0;
        acts[my] = my_act;
        auto eff = sim.turn(acts);
        if (eff[my].find("rejected")) { rej = true; return -1e18; }
        rej = false;
        double min_hp = sim.players[my].alive ? sim.players[my].hp : 0;
        for (int k = 1; k < horizon && !sim.finished && sim.players[my].alive; ++k) {
            std::vector<Value> fa(ctx.np, player::idle());
            fa[my] = ctx.simple_self_followup(sim);
            if (reactive_opp) {
                for (const Player& q : sim.players) {
                    if (!q.alive || q.team == ctx.team) continue;
                    if (cheb(sim.players[my].x, sim.players[my].y, q.x, q.y) <= 9)
                        fa[q.seat] = ctx.smart_opp_dodge(sim, q.seat);
                }
            }
            sim.turn(fa);
            if (sim.players[my].alive) min_hp = std::min(min_hp, static_cast<double>(sim.players[my].hp));
            else min_hp = 0;
        }
        double sc = ctx.eval_state(sim);
        if (min_hp <= 0 && sim.players[my].alive) sc -= 200.0;
        return sc;
    };

    // Stage 1: fast H=3 evaluation on all pool candidates (idle + atk)
    struct Scored { int idx; double sc; double s0; };
    std::vector<Scored> stage1;
    stage1.reserve(pool.size());
    for (size_t i = 0; i < pool.size(); ++i) {
        if (i >= 4 && !ctx.ok_time(3.5)) break;
        bool rej = false;
        double s0 = rollout(pool[i].act, idle_all, false, 3, rej);
        if (rej) continue;
        double s1 = ctx.ok_time(3.0) ? rollout(pool[i].act, prof_atk, true, 3, rej) : s0;
        stage1.push_back({static_cast<int>(i), s0 * 0.30 + s1 * 0.70, s0});
    }
    if (stage1.empty()) return player::idle();
    std::sort(stage1.begin(), stage1.end(), [](const Scored& a, const Scored& b) { return a.sc > b.sc; });

    // Stage 2: Deep refinement — H=5 in Duel (covers freeze->charge->charge->spear!), H=4 & k=10 in FFA!
    const int ref_H = (ctx.np <= 2) ? 5 : 4;
    const int k_ref = std::min(static_cast<int>(stage1.size()), (ctx.np <= 2) ? 8 : 10);
    double best_sc = -1e18;
    int best_i = stage1[0].idx;
    const bool use_eva = (ctx.np <= 6);
    for (int j = 0; j < k_ref; ++j) {
        if (j >= 2 && !ctx.ok_time(1.8)) break;
        int i = stage1[j].idx;
        bool rej = false;
        double s0 = rollout(pool[i].act, idle_all, false, ref_H, rej);
        if (rej) continue;
        double s1 = ctx.ok_time(1.6) ? rollout(pool[i].act, prof_atk, true, ref_H, rej) : s0;
        double total;
        if (use_eva && ctx.ok_time(1.4)) {
            double s2 = rollout(pool[i].act, prof_eva, true, ref_H, rej);
            total = s0 * 0.12 + s1 * 0.38 + s2 * 0.50;
        } else {
            total = s0 * 0.25 + s1 * 0.75;
        }
        if (total > best_sc) { best_sc = total; best_i = i; }
    }

    if (pool[best_i].freeze_seat >= 0 && pool[best_i].freeze_seat < 64)
        g_last_freeze_tick[pool[best_i].freeze_seat] = ctx.now;
    return pool[best_i].act;
}

}  // namespace

Value decide(const player::Game& g) { return choose_action(g); }
