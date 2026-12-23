// AI Element Arena entry: simulate every candidate action on a copy of the engine (enemies either stand still or
// keep walking their last direction), score the resulting state (damage, status, kills, energy, positional danger,
// progress towards a goal) and play the best one.
#include <algorithm>
#include <chrono>
#include <queue>
#include <cmath>
#include <cstdlib>
#include <cstdlib>
#include <cstdlib>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

constexpr int INF = 100000;
constexpr int MAXN = 64;
constexpr double EL_BASE[EL_COUNT] = {1.0, 0.9, 1.1, 0.9, 0.9};

struct Hist {
    int px = -1, py = -1, move_tick = -1000, dx = 0, dy = 0;
};
Hist g_hist[MAXN];

double energy_value(int el, int cur) { return EL_BASE[el] * (1.3 - 0.9 * cur / 12.0); }
int sign(int v) { return (v > 0) - (v < 0); }

bool in_line(const Engine& e, int x0, int y0, int x1, int y1, int range) {
    if (x0 != x1 && y0 != y1) return false;
    int d = cheb(x0, y0, x1, y1);
    if (d > range || d == 0) return false;
    int sx = sign(x1 - x0), sy = sign(y1 - y0);
    for (int k = 1; k < d; ++k)
        if (e.stops_beam(x0 + sx * k, y0 + sy * k)) return false;
    return true;
}

struct Cand {
    Value act;
    double mult = 1.0;  // how sure the damage of a delayed shot is
    int windows = 1;    // decision windows to simulate
    double bonus = 0.0;
};

struct Bot {
    const player::Game& g;
    const Engine& e;
    const Rules& R;
    int me, n, w, h;
    const Player& m;
    std::vector<char> enemy, moving, move_dir;
    std::vector<int> dist;   // distance to the goal
    std::vector<int> from_me;  // distance from me
    std::vector<float> threat;
    std::vector<int> deadline;
    bool have_goal = false;
    int goal_x = -1, goal_y = -1;
    double self_w = 1.6;
    bool wet_useful = false;
    int my_dist = INF;
    bool ring_escape = false, ring_urgent = false;
    const bool duel = n == 2;  // one opponent: nobody else joins in, so closing in is worth the risk

    explicit Bot(const player::Game& game)
        : g(game), e(game.e), R(game.e.R), me(game.me), n(static_cast<int>(game.e.players.size())), w(game.e.w),
          h(game.e.h), m(game.self()) {}

    int idx(int x, int y) const { return y * w + x; }

    // ---- threats and danger ------------------------------------------------------------------------

    void build_threat() {
        threat.assign(static_cast<size_t>(w * h), 0.0f);
        for (const Shot& s : e.shots) {
            if (s.owner == me) continue;
            float urgency = s.t1 - e.tick <= 2 ? 1.0f : 0.5f;
            if (s.skill == SK_FIREBALL) {
                // the blast lights the landing cell and its 4 neighbours; the hit itself is on the landing cell
                threat[static_cast<size_t>(idx(s.x, s.y))] += (R.fire_hit_damage + R.burning_ticks * R.burning_dpt) * urgency;
                for (int d = 0; d < 4; ++d) {
                    int cx = s.x + DX[d], cy = s.y + DY[d];
                    if (e.inside(cx, cy)) threat[static_cast<size_t>(idx(cx, cy))] += 6.0f * urgency;
                }
            } else if (s.skill == SK_ICEBALL) {
                threat[static_cast<size_t>(idx(s.x, s.y))] += R.ice_ball_damage * urgency;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (e.inside(cx, cy)) threat[static_cast<size_t>(idx(cx, cy))] += 4.0f * urgency;
                    }
            } else if (s.skill == SK_STRIKE) {
                if (e.is_water(s.x, s.y)) {
                    for (int i : e.water_component(s.x, s.y)) threat[static_cast<size_t>(i)] += R.zap_damage * urgency;
                } else if (e.inside(s.x, s.y)) {
                    threat[static_cast<size_t>(idx(s.x, s.y))] += R.strike_damage * urgency;
                }
            } else if (s.skill == SK_SPEAR) {
                int ncells = s.len();
                for (int k = s.pos + 1; k <= ncells; ++k) {
                    auto [cx, cy] = s.at(k);
                    if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                    threat[static_cast<size_t>(idx(cx, cy))] += s.dmg * 0.8f;
                }
            }
        }
    }

    // A layer becomes lava at ring_tick(layer). Standing on a layer that goes within `lead` ticks is dangerous, more
    // so the closer it is; cells already lava are deadly.
    double ring_danger(int x, int y) const {
        int slack = deadline[static_cast<size_t>(idx(x, y))] - e.tick;
        if (slack < 0) return 200 + std::min(120, -slack);
        const int lead = 80;
        if (slack < lead) return (lead - slack) * 2.5;
        return 0;
    }

    int lava_tick(int layer) const { return layer > e.last_ring_layer() ? R.max_ticks : e.ring_tick(layer); }

    // The latest tick at which I may still be standing on a cell and walk from there to the permanent centre over
    // cells that have not turned to lava by the time I cross them (a step costs move_ticks, 5 in water). A pocket
    // whose only exit runs through an outer layer is cut off when that layer burns, long before the pocket itself.
    void compute_deadline() {
        deadline.assign(static_cast<size_t>(w * h), -1);
        std::vector<std::pair<int, int>> heap;  // (-deadline, cell): a max-heap on the deadline
        auto push = [&](int d, int i) {
            heap.emplace_back(-d, i);
            std::push_heap(heap.begin(), heap.end());
        };
        for (int i = 0; i < w * h; ++i)
            if (e.layer_of(i % w, i / w) > e.last_ring_layer() && Engine::passable_terrain(e.cell(i % w, i / w).t)) {
                deadline[static_cast<size_t>(i)] = R.max_ticks;
                push(R.max_ticks, i);
            }
        while (!heap.empty()) {
            std::pop_heap(heap.begin(), heap.end());
            auto [nd, i] = heap.back();
            heap.pop_back();
            int d = -nd;
            if (d != deadline[static_cast<size_t>(i)]) continue;
            int x = i % w, y = i / w;
            for (int k = 0; k < 4; ++k) {
                int nx = x + DX[k], ny = y + DY[k];
                if (!e.inside(nx, ny)) continue;
                const Cell& c = e.cell(nx, ny);
                if (!Engine::passable_terrain(c.t)) continue;
                int j = idx(nx, ny);
                int ndl = std::min(d, lava_tick(e.layer_of(nx, ny))) - (e.is_water(nx, ny) ? R.water_move_ticks : R.move_ticks);
                if (ndl > deadline[static_cast<size_t>(j)]) {
                    deadline[static_cast<size_t>(j)] = ndl;
                    push(ndl, j);
                }
            }
        }
    }

    bool hot(int x, int y) const {
        const Cell& c = e.cell(x, y);
        return c.t == MAGMA || c.burn > 0;
    }

    // Extra danger of standing at (x, y) when a push along (sx, sy) of up to `push` cells is possible.
    double push_behind(int x, int y, int sx, int sy, int push) const {
        double d = 0;
        if (sx == 0 && sy == 0) return 0;
        for (int k = 1; k <= push; ++k) {
            int nx = x + sx * k, ny = y + sy * k;
            if (!e.inside(nx, ny)) return d + 4 * (push - k + 1) * 0.6;
            const Cell& c = e.cell(nx, ny);
            if (c.t == PIT) return d + (m.pit_safe > 1 ? 4 * 0.6 : 35);
            if (!e.passable(nx, ny)) return d + 4 * (push - k + 1) * 0.6;
            if (c.t == MAGMA) return d + 70;
            if (c.burn > 0) return d + 20;
        }
        return d;
    }

    double danger(int x, int y, bool stuck) const {
        double d = threat[static_cast<size_t>(idx(x, y))] * (stuck ? 1.0 : 0.85);
        const Cell& c = e.cell(x, y);
        if (c.t == MAGMA) d += 40;
        else if (c.burn > 0) d += 9;
        if (c.t == GRASS && c.puddle == 0 && c.ice == 0) {
            // grass next to a burning cell catches fire within spread_after ticks; being on it then hurts
            for (int dd = 0; dd < 4; ++dd) {
                int nx = x + DX[dd], ny = y + DY[dd];
                if (!e.inside(nx, ny)) continue;
                const Cell& n = e.cell(nx, ny);
                if (n.burn > 0 || n.t == MAGMA) { d += (n.age >= R.spread_after ? 12.0 : 4.0); break; }
            }
        }
        d += ring_danger(x, y);
        bool on_water = e.is_water(x, y);
        for (int s = 0; s < n; ++s) {
            if (!enemy[s]) continue;
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(x, y, q.x, q.y);
            int sx = sign(x - q.x), sy = sign(y - q.y);
            bool line7 = in_line(e, q.x, q.y, x, y, 7);
            if (q.energy(BOLT) >= R.cost[BOLT] && dist <= R.range[BOLT]) {
                if (on_water) d += 24;
                d += stuck ? 20 : (duel ? 2 : 5);
            }
            if (q.charging && q.charge >= R.spear_min) {
                if (q.energy(WATER) >= R.jet_cost && line7 && dist <= R.jet_range)
                    d += (R.jet_damage + R.spear_damage(q.charge)) * 0.7;
                else if (dist <= R.spear_range(q.charge) + 1)
                    d += R.spear_damage(q.charge) * (stuck ? 0.9 : 0.35);
            }
            if (q.energy(FIRE) && line7 && dist <= R.flame_range) d += (R.flame_damage * 2 + 12) * (stuck ? 1.0 : 0.6);
            if (dist <= 2 && q.cd <= 1) d += 8;  // point blank: whatever they cast next lands on me
            if (q.energy(FIRE) >= R.cost[FIRE] && dist <= R.range[FIRE]) d += stuck ? 20 : (duel ? 2 : 5);
            if (q.energy(ICE) >= 1 && m.wet > 0 && dist <= R.range[ICE]) d += 6;
            if (!stuck) {
                if (dist <= 2 && q.energy(WIND) >= 1) {
                    // a gust of power 3 or more reaches radius 2; the closer I am the farther it throws me
                    int r = q.energy(WIND) >= 3 ? 2 : 1;
                    if (dist > r) r = std::max(r, dist);
                    int push = r + 1 - dist;
                    if (push > 0) d += push_behind(x, y, sx, sy, push) * 1.5;
                }
                if (q.energy(WATER) >= R.jet_cost && line7 && dist <= R.jet_range)
                    d += push_behind(x, y, sx, sy, R.jet_push);
            }
        }
        for (const Tornado& t : e.tornadoes) {
            // a tornado hits and throws everyone within radius 1 (into fire, pits or lava); a steered one walks a
            // cell every tornado_move ticks, so its path ahead is dangerous too
            int dd = cheb(x, y, t.x, t.y);
            int extra = 0;
            if (t.heading >= 0) {
                for (int k = 1; k <= 3; ++k)
                    extra = std::max(extra, 2 - cheb(x, y, t.x + DX[t.heading] * k, t.y + DY[t.heading] * k));
            }
            int near = std::max(0, 2 - dd + extra);
            if (near > 0) {
                double w = t.kind == TK_FIRE ? 14 : t.kind == TK_STORM ? 10 : 6;
                d += w * near;
            }
        }
        return d;
    }

    // ---- goal and paths ----------------------------------------------------------------------------

    // Distance from every cell to the goal cell (same as goal-to-cell on a 4-neighbour grid); unreachable: INF.
    void bfs(int gx, int gy) {
        dist.assign(static_cast<size_t>(w * h), INF);
        if (!e.inside(gx, gy)) return;
        std::vector<int> q;
        q.reserve(static_cast<size_t>(w * h));
        int s = idx(gx, gy);
        dist[static_cast<size_t>(s)] = 0;
        q.push_back(s);
        for (size_t head = 0; head < q.size(); ++head) {
            int i = q[head], x = i % w, y = i / w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.inside(nx, ny)) continue;
                int j = idx(nx, ny);
                if (dist[static_cast<size_t>(j)] != INF || !e.passable(nx, ny)) continue;
                if (hot(nx, ny) && !e.brazier_near(nx, ny) && ring_escape) continue;  // only cross fire when fleeing the ring
                dist[static_cast<size_t>(j)] = dist[static_cast<size_t>(i)] + 1;
                q.push_back(j);
            }
        }
        my_dist = 0;
    }

    int nearest_foe(int& out_dist) const {
        int best = -1;
        out_dist = INF;
        for (int s = 0; s < n; ++s) {
            if (!enemy[s]) continue;
            int d = from_me[static_cast<size_t>(idx(e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y))];
            if (d >= INF) d = 50 + cheb(m.x, m.y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y);
            if (d < out_dist) {
                out_dist = d;
                best = s;
            }
        }
        return best;
    }

    bool reachable(int x, int y) const {
        return e.inside(x, y) && from_me[static_cast<size_t>(idx(x, y))] < INF;
    }

    void choose_goal() {
        have_goal = false;
        // The ring comes first: when my cell's deadline is closer than two minutes of walking room, head for the
        // nearest cell that still has at least 200 ticks before it is cut off.
        {
            int mine = deadline[static_cast<size_t>(idx(m.x, m.y))] - e.tick;
            if (mine < 120) {
                double best = 1e18;
                for (int i = 0; i < w * h; ++i) {
                    if (deadline[static_cast<size_t>(i)] < e.tick + 200 || from_me[static_cast<size_t>(i)] >= INF) continue;
                    double sc = from_me[static_cast<size_t>(i)] + 2.5 * danger(i % w, i / w, false);
                    if (sc < best) {
                        best = sc;
                        goal_x = i % w;
                        goal_y = i / w;
                        have_goal = true;
                    }
                }
                if (!have_goal) {
                    best = 1e18;
                    for (int i = 0; i < w * h; ++i) {
                        if (from_me[static_cast<size_t>(i)] >= INF || deadline[static_cast<size_t>(i)] < 0) continue;
                        double sc = 0.3 * from_me[static_cast<size_t>(i)] - (deadline[static_cast<size_t>(i)] - e.tick);
                        if (sc < best) {
                            best = sc;
                            goal_x = i % w;
                            goal_y = i / w;
                            have_goal = true;
                        }
                    }
                }
                if (have_goal) return;
            }
        }
        // low health next to trouble: run away
        int near_foe = INF;
        for (int s = 0; s < n; ++s)
            if (enemy[s]) near_foe = std::min(near_foe, cheb(m.x, m.y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y));
        if (m.hp <= 40 && near_foe <= 6) {
            double best = -1e18;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (!reachable(x, y) || from_me[static_cast<size_t>(idx(x, y))] > 14) continue;
                    int mind = 99;
                    for (int s = 0; s < n; ++s)
                        if (enemy[s]) mind = std::min(mind, cheb(x, y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y));
                    double sc = mind * 1.5 - from_me[static_cast<size_t>(idx(x, y))] * 0.4 - danger(x, y, false);
                    if (sc > best) {
                        best = sc;
                        goal_x = x;
                        goal_y = y;
                        have_goal = true;
                    }
                }
            if (have_goal) return;
        }
        // the orb
        int ox = e.orb_x(), oy = e.orb_y();
        // in a duel the centre is the only source of health: leave in time to be there when the orb appears
        int orb_lead = duel ? 90 : 60, orb_reach = duel ? 16 : 9;
        bool want_orb = e.orb_here || (e.orb_next - e.tick <= orb_lead && e.orb_next >= e.tick && reachable(ox, oy) &&
                                       from_me[static_cast<size_t>(idx(ox, oy))] <= orb_reach);
        if (want_orb && reachable(ox, oy) && m.hp < R.orb_max_hp) {
            goal_x = ox;
            goal_y = oy;
            have_goal = true;
            return;
        }
        // out of ammunition: go to a source
        bool ready = false;
        const int main_cost[EL_COUNT] = {4, 2, 4, 2, 2};
        for (int el = 0; el < EL_COUNT; ++el)
            if (m.energy(el) >= main_cost[el]) ready = true;
        if (!ready || (m.nslots < R.slot_cap && e.tick > 20)) {
            int best_el = -1;
            double best_need = -1;
            for (int el = 0; el < EL_COUNT; ++el) {
                if (m.energy(el) >= 12) continue;
                double need = EL_BASE[el] * (1.0 - m.energy(el) / 12.0);
                if (m.find_slot(el) < 0) {
                    if (m.nslots >= R.slot_cap) {
                        if (m.slot_en[m.nslots - 1] > 3) continue;
                        need *= 0.8;
                    } else {
                        need *= 0.9;
                    }
                }
                if (need > best_need) {
                    best_need = need;
                    best_el = el;
                }
            }
            if (best_el >= 0) {
                double best = 1e18;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        if (!reachable(x, y) || !e.source_near(best_el, x, y)) continue;
                        if (best_el == FIRE && !e.brazier_near(x, y)) continue;  // only draw fire at a brazier
                        double sc = from_me[static_cast<size_t>(idx(x, y))] + 2.5 * danger(x, y, false);
                        if (sc < best) {
                            best = sc;
                            goal_x = x;
                            goal_y = y;
                            have_goal = true;
                        }
                    }
                if (have_goal) return;
            }
        }
        // approach the nearest enemy to firing distance
        int fd = INF;
        int foe = nearest_foe(fd);
        if (foe < 0) return;
        const Player& f = e.players[static_cast<size_t>(foe)];
        double best = 1e18;
        for (int y = std::max(0, f.y - 6); y <= std::min(h - 1, f.y + 6); ++y)
            for (int x = std::max(0, f.x - 6); x <= std::min(w - 1, f.x + 6); ++x) {
                int cd = cheb(x, y, f.x, f.y);
                if (cd < 3 || cd > 5 || !reachable(x, y)) continue;
                double sc = from_me[static_cast<size_t>(idx(x, y))] + 2.5 * danger(x, y, false) + std::abs(cd - 4) * 1.5;
                if (sc < best) {
                    best = sc;
                    goal_x = x;
                    goal_y = y;
                    have_goal = true;
                }
            }
        if (!have_goal) {
            goal_x = f.x;
            goal_y = f.y;
            have_goal = true;
        }
    }

    // ---- evaluation --------------------------------------------------------------------------------

    double evaluate(const Engine& sim, const Cand& c) {
        double sc = c.bonus;
        const Player& m1 = sim.players[static_cast<size_t>(me)];
        for (int el = 0; el < EL_COUNT; ++el) {
            int d = m1.energy(el) - m.energy(el);
            sc += d * energy_value(el, m.energy(el)) * (ring_urgent ? 0.0 : 1.0);
        }
        sc += (m1.charge - m.charge) * energy_value(BOLT, m.energy(BOLT)) * 0.9;
        bool stuck = m1.stun > 0 || m1.root > 0;
        for (int s = 0; s < n; ++s) {
            if (s == me) continue;
            const Player& q0 = e.players[static_cast<size_t>(s)];
            if (!q0.alive) continue;
            const Player& q1 = sim.players[static_cast<size_t>(s)];
            int lost = q0.hp - q1.hp;
            if (enemy[s]) {
                double mult = c.mult;
                sc += lost * mult;
                if (!q1.alive) sc += 100;
                sc += mult * (q1.stun * 3.0 + q1.root * 0.8 + q1.burning * 0.9 + (q1.wet > q0.wet && wet_useful ? 2.0 : 0.0));
            } else {
                sc -= lost * 1.3;
                if (!q1.alive) sc -= 150;
                sc -= q1.stun * 3.0 + q1.root * 2.5 + q1.burning * 0.9;
            }
        }
        int my_lost = m.hp - m1.hp;
        sc -= my_lost * self_w;
        if (!m1.alive) sc -= 300;
        sc -= m1.stun * 3.0 + m1.root * 2.5 + m1.burning * 0.9;
        if (m.burning > 0 && m1.burning == 0) sc += 25;
        sc -= danger(m1.x, m1.y, stuck) * (1.2 + 60.0 / std::max(20, m.hp));
        if (sim.cell(m1.x, m1.y).burn > 0 || sim.cell(m1.x, m1.y).t == MAGMA) sc -= 25;
        if (m.hp <= 35 && threat[static_cast<size_t>(idx(m.x, m.y))] > 0 && threat[static_cast<size_t>(idx(m1.x, m1.y))] == 0) sc += 20;
        if (have_goal) {
            int di = dist[static_cast<size_t>(idx(m1.x, m1.y))];
            if (di >= INF) di = dist[static_cast<size_t>(idx(m.x, m.y))] + 3;
            sc -= (ring_urgent ? 12.0 : (duel ? 2.5 : 0.6)) * di;
        }
        return sc;
    }

    double simulate(const Cand& c) {
        Engine sim = e;
        std::vector<Value> acts(static_cast<size_t>(n), ej::obj());
        acts[static_cast<size_t>(me)] = c.act;
        for (int s = 0; s < n; ++s)
            if (s != me && moving[static_cast<size_t>(s)]) acts[static_cast<size_t>(s)] = player::move(move_dir[static_cast<size_t>(s)]);
        for (int k = 0; k < c.windows && !sim.finished; ++k) {
            sim.turn(acts);
            acts[static_cast<size_t>(me)] = player::idle();
        }
        return evaluate(sim, c);
    }

    // ---- candidates --------------------------------------------------------------------------------

    double hit_prob(const Player& q, int flight) const {
        if (q.root > flight || q.stun > flight) return 1.0;
        bool mov = moving[static_cast<size_t>(q.seat)];
        if (q.chan_el >= 0 || q.charging) return mov ? 0.7 : 0.9;
        if (e.is_water(q.x, q.y)) {
            int comp = static_cast<int>(e.water_component(q.x, q.y).size());
            if (comp >= 4) return mov ? 0.85 : 0.95;
        }
        return mov ? 0.45 : 0.8;
    }

    std::vector<int> foes_in_range(int range, int limit) const {
        std::vector<std::pair<int, int>> v;
        for (int s = 0; s < n; ++s)
            if (enemy[s]) {
                const Player& q = e.players[static_cast<size_t>(s)];
                int d = cheb(m.x, m.y, q.x, q.y);
                if (d <= range) v.emplace_back(d, s);
            }
        std::sort(v.begin(), v.end());
        std::vector<int> out;
        for (auto& p : v) {
            out.push_back(p.second);
            if (static_cast<int>(out.size()) >= limit) break;
        }
        return out;
    }

    std::vector<Cand> candidates() {
        std::vector<Cand> out;
        Cand idle_c;
        idle_c.act = player::idle();
        out.push_back(idle_c);
        bool can_cast = m.cd <= 1;
        bool can_move = std::max(m.move_cd, m.root) <= 2;
        if (can_move)
            for (int d = 0; d < 4; ++d) {
                int nx = m.x + DX[d], ny = m.y + DY[d];
                if (!e.inside(nx, ny) || !e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
                Cand c;
                c.act = player::move(d);
                out.push_back(c);
            }
        for (int el = 0; el < EL_COUNT; ++el)
            if (m.energy(el) < R.energy_cap && e.source_near(el, m.x, m.y)) {
                Cand c;
                c.act = player::draw(el);
                out.push_back(c);
            }
        int fire = m.energy(FIRE), water = m.energy(WATER), bolt = m.energy(BOLT), ice = m.energy(ICE), wind = m.energy(WIND);
        std::vector<int> foes = foes_in_range(8, 4);
        if (can_cast) {
            if (fire >= R.flame_cost)
                for (int d = 0; d < 4; ++d) {
                    bool any = false;
                    for (int s : foes) {
                        const Player& q = e.players[static_cast<size_t>(s)];
                        if (in_line(e, m.x, m.y, q.x, q.y, R.flame_range) && face_dir(q) == d) any = true;
                    }
                    if (any) {
                        Cand c;
                        c.act = player::flame(d);
                        out.push_back(c);
                    }
                }
            if (water >= R.jet_cost)
                for (int d = 0; d < 4; ++d) {
                    bool any = false;
                    for (int s : foes) {
                        const Player& q = e.players[static_cast<size_t>(s)];
                        if (in_line(e, m.x, m.y, q.x, q.y, R.jet_range) && face_dir(q) == d) any = true;
                    }
                    if (any) {
                        Cand c;
                        c.act = player::jet(d);
                        out.push_back(c);
                    }
                }
            for (int s : foes) {
                const Player& q = e.players[static_cast<size_t>(s)];
                int d = cheb(m.x, m.y, q.x, q.y);
                int win = std::min(4, 1 + (d + 1) / 2);
                if (fire >= R.cost[FIRE] && d <= R.range[FIRE]) {
                    Cand c;
                    c.act = player::fireball(q.x, q.y);
                    c.mult = hit_prob(q, d);
                    c.windows = win;
                    out.push_back(c);
                }
                if (water >= R.cost[WATER] && d <= R.range[WATER]) {
                    Cand c;
                    c.act = player::waterball(q.x, q.y);
                    c.windows = win;
                    c.bonus = wet_useful ? 5.0 : 1.0;
                    if (m.burning > 0 && cheb(m.x, m.y, q.x, q.y) <= 1) c.bonus += 30.0;
                    out.push_back(c);
                }
                if (water >= R.rain_cost && d <= R.rain_range && bolt >= R.cost[BOLT]) {
                    Cand c;
                    c.act = player::rain(q.x, q.y);
                    c.bonus = 8.0;
                    out.push_back(c);
                }
                if (bolt >= R.cost[BOLT] && d <= R.range[BOLT] && !(e.is_water(q.x, q.y) && e.is_water(m.x, m.y) &&
                                                                     same_water(q.x, q.y))) {
                    Cand c;
                    c.act = player::strike(q.x, q.y);
                    c.mult = hit_prob(q, R.bolt_delay);
                    c.windows = 4;
                    out.push_back(c);
                }
                if (bolt >= R.chain_cost && d <= R.chain_range && !(e.is_water(q.x, q.y) && e.is_water(m.x, m.y) &&
                                                                     same_water(q.x, q.y))) {
                    Cand c;
                    c.act = player::chain(s);
                    c.mult = 1.0;  // resolved at once in this very tick: only a push out of range can spoil it
                    out.push_back(c);
                }
                if (m.charging && m.charge >= R.spear_min && d <= R.spear_range(m.charge) && d > 0) {
                    Cand c;
                    c.act = player::spear(q.x, q.y);
                    c.mult = 0.9;
                    c.windows = 2;
                    out.push_back(c);
                }
                if (ice >= 1 && d <= R.range[ICE] && q.root <= 1 && (q.wet > 0 || e.is_water(q.x, q.y))) {
                    for (int p : {1, std::min(ice, 6)}) {
                        if (p > ice) continue;
                        Cand c;
                        c.act = player::freeze(q.x, q.y, p);
                        out.push_back(c);
                    }
                }
                if (wind >= R.cost[WIND] && d <= R.range[WIND] && e.passable(q.x, q.y)) {
                    Cand c;
                    c.act = player::tornado(q.x, q.y);
                    out.push_back(c);
                }
            }
            if (wind >= 1 && !foes_in_range(2, 1).empty()) {
                int ps[4] = {1, 2, 3, std::min(6, wind)};
                for (int p : ps) {
                    if (p > wind) continue;
                    Cand c;
                    c.act = player::gust(p);
                    out.push_back(c);
                }
            }
            if (wind >= R.steer_cost && e.has_tornado(me))
                for (int d = 0; d < 4; ++d) {
                    Cand c;
                    c.act = player::steer(d);
                    out.push_back(c);
                }
        }
        if (!m.charging && bolt >= R.spear_cost) {
            Cand c;
            c.act = player::charge();
            if (bolt >= 4 && water >= R.jet_cost && !foes_in_range(5, 1).empty()) c.bonus = 3.0;
            out.push_back(c);
        }
        return out;
    }

    // Whether the water at (x, y) is connected to the water I stand in.
    bool same_water(int x, int y) const {
        if (!e.is_water(x, y) || !e.is_water(m.x, m.y)) return false;
        for (int i : e.water_component(x, y))
            if (i == idx(m.x, m.y)) return true;
        return false;
    }

    int face_dir(const Player& q) const {
        int dx = q.x - m.x, dy = q.y - m.y;
        if (dx != 0) return dx > 0 ? 1 : 3;
        return dy > 0 ? 2 : 0;
    }

    // ---- main --------------------------------------------------------------------------------------

    Value run() {
        auto start = std::chrono::steady_clock::now();
        enemy.assign(static_cast<size_t>(n), 0);
        moving.assign(static_cast<size_t>(n), 0);
        move_dir.assign(static_cast<size_t>(n), 0);
        for (int s = 0; s < n; ++s) {
            const Player& q = e.players[static_cast<size_t>(s)];
            enemy[static_cast<size_t>(s)] = q.alive && q.team != m.team;
            Hist& hh = g_hist[s];
            if (g.turn == 0 || hh.px < 0) {
                hh.px = q.x;
                hh.py = q.y;
                hh.move_tick = -1000;
            } else if (hh.px != q.x || hh.py != q.y) {
                hh.dx = sign(q.x - hh.px);
                hh.dy = sign(q.y - hh.py);
                hh.move_tick = e.tick;
                hh.px = q.x;
                hh.py = q.y;
            }
            moving[static_cast<size_t>(s)] = q.alive && e.tick - hh.move_tick <= 6;
            move_dir[static_cast<size_t>(s)] = hh.dx != 0 ? (hh.dx > 0 ? 1 : 3) : (hh.dy > 0 ? 2 : 0);
        }
        if (m.stun > 1) return player::idle();
        self_w = 2.2 + std::max(0.0, 1.0 - m.hp / 100.0) * 2.0;
        wet_useful = m.energy(BOLT) >= R.cost[BOLT] || m.energy(ICE) >= 1;
        build_threat();
        compute_deadline();
        int ring_left = deadline[static_cast<size_t>(idx(m.x, m.y))] - e.tick;
        ring_urgent = ring_left < 60;
        ring_escape = ring_left < 90;
        bfs(m.x, m.y);
        from_me = dist;
        choose_goal();
        if (have_goal) bfs(goal_x, goal_y);
        std::vector<Cand> cands = candidates();
        int best = 0;
        double best_sc = -1e18;
        for (size_t i = 0; i < cands.size(); ++i) {
            double sc = simulate(cands[i]);
            if (sc > best_sc) {
                best_sc = sc;
                best = static_cast<int>(i);
            }
            if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() > 14.0) break;
        }
        (void)start;
        return cands[static_cast<size_t>(best)].act;
    }
};

}  // namespace

Value decide(const player::Game& g) {
    try {
        Bot b(g);
        return b.run();
    } catch (const std::exception& ex) {
        std::cerr << "bot: " << ex.what() << '\n';
        return player::idle();
    }
}
