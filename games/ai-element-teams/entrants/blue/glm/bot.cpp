// AI Element Arena entry (team edition, elem-0.19). Each decision copies the engine, tries every candidate action
// (enemies either stand still or keep walking their last direction), scores the resulting state and plays the best.
// Team play: a candidate that hurts a teammate in the simulation (damage, control, a push) is dropped outright, and
// the team board carries the frozen 24-bit protocol described at SIG_KIND below.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

// ---- team board protocol (frozen during the opening discussion) ----------------------------------------
// word = kind(4b@20) | target(4b@16, global seat, 15 = none) | x(5b@11, 31 = none) | y(5b@6, 31 = none)
//      | aux(3b@3) | stamp(3b@0 = turn & 7); a word is only read while age = (turn - stamp) & 7 is 1..3.
enum {
    SIG_NONE = 0,
    SIG_WET_ZAP = 1,  // target is wet or in water: follow up with lightning
    SIG_DANGER = 2,   // area skill incoming at (x, y): aux 0 strike, 1 spear, 2 rain, 3 waterball, 4 tornado, 5 surge
    SIG_FREEZE = 3,   // freeze pending or done at (x, y): land a heavy hit there to shatter
    SIG_TOWER = 4,    // felling the tower at (x, y), aux = fall direction
    SIG_FOCUS = 5,    // focus fire on target at (x, y)
    SIG_ORB = 6,      // going for the orb at (x, y)
    SIG_RETREAT = 7,  // retreating to (x, y), target = chaser
    SIG_SPEAR_READY = 8,
    SIG_REFILL = 9,   // refilling element aux
    SIG_IN_TROUBLE = 10,
    SIG_NO_ZAP = 11,  // do not drop lightning into the water at (x, y)
    SIG_NONE_T = 15,
    SIG_NONE_XY = 31,
};

int sig_make(int kind, int target, int x, int y, int aux, int turn) {
    if (target < 0 || target > SIG_NONE_T) target = SIG_NONE_T;
    if (x < 0 || x > SIG_NONE_XY) x = SIG_NONE_XY;
    if (y < 0 || y > SIG_NONE_XY) y = SIG_NONE_XY;
    return (kind << 20) | (target << 16) | (x << 11) | (y << 6) | ((aux & 7) << 3) | (turn & 7);
}

struct Sig {
    int kind = 0, target = SIG_NONE_T, x = SIG_NONE_XY, y = SIG_NONE_XY, aux = 0, age = 99, slot = -1;
};

constexpr int INF = 100000;
constexpr int MAXN = 64;
constexpr int MAXWIN = 4;

struct Hist {
    int px = -1, py = -1, move_tick = -1000, dx = 0, dy = 0;
};
Hist g_hist[MAXN];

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

struct Snap {
    int hp[MAXN], stun[MAXN], root[MAXN], burning[MAXN], x[MAXN], y[MAXN];
};

struct Cand {
    Value act;
    double mult = 1.0;  // how sure the damage of a delayed shot is
    int windows = 1;    // decision windows to simulate
    double bonus = 0.0;
    int sig = 0;        // board word to send with this action
    bool still = false; // simulate the enemies as standing still (a freeze is about to pin them)
    int tower_x = -1, tower_y = -1;  // a tower this action fells in the simulation
    double score = 0.0;
    bool ok = true;
    Snap snap[MAXWIN];
};


struct Bot {
    const player::Game& g;
    const Engine& e;
    const Rules& R;
    int me, n, w, h, team, team_size;
    const Player& m;
    std::vector<char> enemy, mate, moving, move_dir;
    std::vector<int> dist;     // distance to the goal
    std::vector<int> from_me;  // distance from me
    std::vector<float> threat;
    std::vector<int> deadline;
    std::vector<char> no_zap;      // water cells a teammate asked us not to electrify
    std::vector<float> fall_zone;  // cells a signalled tower fall will crush
    std::vector<int> mate_freezes; // teammates' pending freezes (indices into e.pending_freezes)
    std::vector<Sig> sigs;
    Snap base[MAXWIN];
    bool have_base = false;
    bool have_goal = false;
    int goal_x = -1, goal_y = -1;
    int goal_kind = 0;  // 1 refill (R element in goal_el), 2 orb, 3 retreat
    int goal_el = -1;
    double self_w = 1.6;
    bool wet_useful = false;
    int my_dist = INF;
    bool ring_escape = false, ring_urgent = false;
    bool duel = false;  // a single enemy team: the orb is the only source of health
    int focus = -1, zap_target = -1, orb_mate = -1, retreat_x = -1, retreat_y = -1;
    int reach_now = 0;  // reach of my ready skills while no foe is inside it (0: nothing to close in for)

    explicit Bot(const player::Game& game)
        : g(game), e(game.e), R(game.e.R), me(game.me), n(static_cast<int>(game.e.players.size())), w(game.e.w),
          h(game.e.h), team(game.team), team_size(game.rules.team_size), m(game.self()) {}

    int idx(int x, int y) const { return y * w + x; }

    // ---- signals ----------------------------------------------------------------------------------------

    void read_signals() {
        sigs.clear();
        for (int s = 0; s < team_size; ++s) {
            if (s == g.board.my_slot()) continue;
            const int word = g.board.get(s);
            if (word == 0) continue;
            const int age = (g.turn - (word & 7)) & 7;
            if (age < 1 || age > 3) continue;
            const int seat = team * team_size + s;
            if (seat < 0 || seat >= n || !e.players[static_cast<size_t>(seat)].alive) continue;
            Sig p;
            p.slot = s;
            p.kind = (word >> 20) & 15;
            p.target = (word >> 16) & 15;
            p.x = (word >> 11) & 31;
            p.y = (word >> 6) & 31;
            p.aux = (word >> 3) & 7;
            p.age = age;
            sigs.push_back(p);
        }
        no_zap.assign(static_cast<size_t>(w * h), 0);
        fall_zone.assign(static_cast<size_t>(w * h), 0.0f);
        mate_freezes.clear();
        focus = zap_target = orb_mate = retreat_x = retreat_y = -1;
        for (const Sig& s : sigs) {
            const bool valid_seat = s.target < n && s.target != SIG_NONE_T;
            switch (s.kind) {
                case SIG_FOCUS:
                    if (valid_seat && enemy[static_cast<size_t>(s.target)]) focus = s.target;
                    break;
                case SIG_WET_ZAP:
                    if (valid_seat && enemy[static_cast<size_t>(s.target)]) zap_target = s.target;
                    break;
                case SIG_NO_ZAP:
                    if (e.inside(s.x, s.y) && e.is_water(s.x, s.y))
                        for (int i : e.water_component(s.x, s.y)) no_zap[static_cast<size_t>(i)] = 1;
                    break;
                case SIG_ORB:
                    orb_mate = team * team_size + s.slot;
                    break;
                case SIG_RETREAT:
                    retreat_x = s.x;
                    retreat_y = s.y;
                    break;
                case SIG_TOWER:
                    if (e.inside(s.x, s.y))
                        for (int k = 0; k <= R.tower_fall; ++k)
                            for (int j = -1; j <= 1; ++j) {
                                int cx = s.x + DX[s.aux] * k + DY[s.aux] * j, cy = s.y + DY[s.aux] * k + DX[s.aux] * j;
                                if (e.inside(cx, cy)) fall_zone[static_cast<size_t>(idx(cx, cy))] = 1.0f;
                            }
                    break;
                default:
                    break;
            }
        }
        for (size_t i = 0; i < e.pending_freezes.size(); ++i) {
            const int seat = e.pending_freezes[i].seat;
            if (seat != me && seat >= 0 && seat < n && mate[static_cast<size_t>(seat)]) mate_freezes.push_back(static_cast<int>(i));
        }
    }

    // ---- threats and danger ------------------------------------------------------------------------

    void build_threat() {
        threat.assign(static_cast<size_t>(w * h), 0.0f);
        for (const Shot& s : e.shots) {
            if (s.owner == me) continue;
            const bool foe = s.owner >= 0 && s.owner < n && enemy[static_cast<size_t>(s.owner)];
            float urgency = s.t1 - e.tick <= 2 ? 1.0f : 0.5f;
            if (!foe) urgency *= 0.3f;  // a teammate's shot: they should not aim at me, stay wary all the same
            if (s.skill == SK_FIREBALL) {
                threat[static_cast<size_t>(idx(s.x, s.y))] += (R.fire_hit_damage + 12.0f) * urgency;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy) continue;
                        int cx = s.x + dx, cy = s.y + dy;
                        if (e.inside(cx, cy)) threat[static_cast<size_t>(idx(cx, cy))] += 7.0f * urgency;
                    }
            } else if (s.skill == SK_WATERBALL) {
                threat[static_cast<size_t>(idx(s.x, s.y))] += R.water_hit_damage * urgency;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy) continue;
                        int cx = s.x + dx, cy = s.y + dy;
                        if (e.inside(cx, cy)) threat[static_cast<size_t>(idx(cx, cy))] += (R.water_splash_damage + 3.0f) * urgency;
                    }
            } else if (s.skill == SK_ICEBALL) {
                threat[static_cast<size_t>(idx(s.x, s.y))] += (R.ice_ball_damage + 8.0f) * urgency;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!dx && !dy) continue;
                        int cx = s.x + dx, cy = s.y + dy;
                        if (e.inside(cx, cy)) threat[static_cast<size_t>(idx(cx, cy))] += 8.0f * urgency;
                    }
            } else if (s.skill == SK_STRIKE) {
                if (e.is_water(s.x, s.y)) {
                    std::vector<int> comp;
                    std::vector<int> wd = e.water_distances(s.x, s.y, &comp);
                    for (int i : comp)
                        threat[static_cast<size_t>(i)] += static_cast<float>(R.zap_damage_at(R.zap_damage, wd[static_cast<size_t>(i)])) * urgency;
                } else if (e.inside(s.x, s.y)) {
                    threat[static_cast<size_t>(idx(s.x, s.y))] += R.strike_damage * urgency;
                }
            } else if (s.skill == SK_SPEAR) {
                int ncells = s.len();
                for (int k = s.pos + 1; k <= ncells; ++k) {
                    std::pair<int, int> c = s.at(k);
                    if (!e.inside(c.first, c.second) || e.stops_beam(c.first, c.second)) break;
                    threat[static_cast<size_t>(idx(c.first, c.second))] += s.dmg * 0.8f;
                }
            }
        }
        // area skills teammates announced (their shots are not in the air yet)
        for (const Sig& s : sigs) {
            if (s.kind != SIG_DANGER || !e.inside(s.x, s.y)) continue;
            const size_t c = static_cast<size_t>(idx(s.x, s.y));
            switch (s.aux) {
                case 0:
                    if (e.is_water(s.x, s.y)) {
                        std::vector<int> comp;
                        std::vector<int> wd = e.water_distances(s.x, s.y, &comp);
                        for (int i : comp)
                            threat[static_cast<size_t>(i)] += 0.8f * static_cast<float>(R.zap_damage_at(R.zap_damage, wd[static_cast<size_t>(i)]));
                    } else {
                        threat[c] += 0.8f * R.strike_damage;
                    }
                    break;
                case 3:
                    threat[c] += 0.6f * R.water_hit_damage;
                    break;
                case 1:
                case 4:
                case 5:
                    threat[c] += 12.0f;
                    break;
                default:
                    break;
            }
        }
    }

    double ring_danger(int x, int y) const {
        int slack = deadline[static_cast<size_t>(idx(x, y))] - e.tick;
        if (slack < 0) return 200 + std::min(120, -slack);
        const int lead = 80;
        if (slack < lead) return (lead - slack) * 2.5;
        return 0;
    }

    int lava_tick(int layer) const { return layer > e.last_ring_layer() ? R.max_ticks : e.ring_tick(layer); }

    // The latest tick at which I may still be standing on a cell and walk from there to the permanent centre over
    // cells that have not turned to lava by the time I cross them.
    void compute_deadline() {
        deadline.assign(static_cast<size_t>(w * h), -1);
        std::vector<std::pair<int, int>> heap;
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
            if (!e.inside(nx, ny)) return d + R.jet_impact * (push - k + 1) * 0.6;
            const Cell& c = e.cell(nx, ny);
            if (c.t == PIT) return d + (m.pit_safe > 1 ? R.jet_impact * 0.6 : 35);
            if (!e.passable(nx, ny)) return d + R.jet_impact * (push - k + 1) * 0.6;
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
            for (int dd = 0; dd < 4; ++dd) {
                int nx = x + DX[dd], ny = y + DY[dd];
                if (!e.inside(nx, ny)) continue;
                const Cell& nc = e.cell(nx, ny);
                if (nc.burn > 0 || nc.t == MAGMA) {
                    d += (nc.age >= R.spread_after ? 12.0 : 4.0);
                    break;
                }
            }
        }
        d += ring_danger(x, y);
        d += fall_zone[static_cast<size_t>(idx(x, y))] * 60.0;
        // a freeze due on a cell next to me roots me for 10 ticks when I am wet (or standing on the frozen water):
        // a rooted player is a free shatter (12) plus whatever heavy hit follows
        for (const PendingFreeze& f : e.pending_freezes) {
            if (f.seat == me || mate[static_cast<size_t>(f.seat)]) continue;
            if (cheb(x, y, f.x, f.y) <= 1) {
                bool exposed = m.wet > 0 || e.is_water(x, y) || (x == f.x && y == f.y);
                if (exposed) d += (stuck ? 30.0 : 22.0) * (f.due - e.tick <= 2 ? 1.0 : 0.6);
            }
        }
        // a burning tower is about to fall: its fall lane crushes for 50
        for (int ty = std::max(0, y - R.tower_fall - 1); ty <= std::min(h - 1, y + R.tower_fall + 1); ++ty)
            for (int tx = std::max(0, x - R.tower_fall - 1); tx <= std::min(w - 1, x + R.tower_fall + 1); ++tx) {
                const Cell& tc = e.cell(tx, ty);
                if (tc.t != TOWER || tc.burn <= 0 || tc.hp > R.collapse_damage - 10) continue;
                // from the fire owner's position, like the engine does; unknown: any lane through the tower
                int fx = tc.hit_fx, fy = tc.hit_fy;
                const Player* owner = tc.owner >= 0 && tc.owner < n ? &e.players[static_cast<size_t>(tc.owner)] : nullptr;
                if (owner) {
                    fx = owner->x;
                    fy = owner->y;
                }
                int dir = (fx >= 0 && (fx != tx || fy != ty)) ? Engine::face_towards(fx, fy, tx, ty) : -1;
                for (int dd = 0; dd < (dir < 0 ? 4 : 1); ++dd) {
                    int ddir = dir < 0 ? dd : dir;
                    for (int k = 0; k <= R.tower_fall; ++k)
                        for (int j = -1; j <= 1; ++j) {
                            int cx = tx + DX[ddir] * k + DY[ddir] * j, cy = ty + DY[ddir] * k + DX[ddir] * j;
                            if (cx == x && cy == y) d += 35.0;
                        }
                }
            }
        if (retreat_x == x && retreat_y == y) d += 15;  // a retreating teammate's cell: keep it free
        const bool on_water = e.is_water(x, y);
        for (int s = 0; s < n; ++s) {
            if (!enemy[static_cast<size_t>(s)]) continue;
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(x, y, q.x, q.y);
            int sx = sign(x - q.x), sy = sign(y - q.y);
            bool line7 = in_line(e, q.x, q.y, x, y, 7);
            if (q.energy(BOLT) >= R.cost[BOLT] && dist <= R.range[BOLT]) {
                if (on_water || m.wet > 0) d += 24;
                d += stuck ? 20 : (duel ? 2 : 5);
            }
            if (q.charging && q.charge >= R.spear_min) {
                if (q.energy(WATER) >= R.jet_cost && line7 && dist <= R.jet_range)
                    d += (R.jet_damage + R.spear_damage(q.charge)) * 0.7;
                else if (dist <= R.spear_range(q.charge) + 1)
                    d += R.spear_damage(q.charge) * (stuck ? 0.9 : 0.35);
            }
            if (q.energy(FIRE) && line7 && dist <= R.flame_range) d += (R.flame_damage * 2 + 12) * (stuck ? 1.0 : 0.6);
            if (dist <= 2 && q.cd <= 1) d += 8;
            if (q.energy(FIRE) >= R.cost[FIRE] && dist <= R.range[FIRE]) d += stuck ? 20 : (duel ? 2 : 5);
            if (q.energy(WATER) >= R.cost[WATER] && dist <= R.range[WATER]) {
                d += (stuck ? 10 : 3) + push_behind(x, y, sx, sy, R.water_push) * 0.5;
            }
            if (q.energy(ICE) >= 1 && m.wet > 0 && dist <= R.range[ICE]) d += 6;
            if (!stuck) {
                if (dist <= 2 && q.energy(WIND) >= 1) {
                    int r = q.energy(WIND) >= R.gust_radius_step ? 2 : 1;
                    if (dist > r) r = std::max(r, dist);
                    int push = r + 1 - dist;
                    if (push > 0) d += push_behind(x, y, sx, sy, push) * 1.5;
                }
                if (q.energy(WATER) >= R.jet_cost && line7 && dist <= R.jet_range)
                    d += push_behind(x, y, sx, sy, R.jet_push);
            }
        }
        for (const Tornado& t : e.tornadoes) {
            if (t.owner == me) continue;
            int dd = cheb(x, y, t.x, t.y);
            int extra = 0;
            if (t.heading >= 0) {
                for (int k = 1; k <= 3; ++k)
                    extra = std::max(extra, 2 - cheb(x, y, t.x + DX[t.heading] * k, t.y + DY[t.heading] * k));
            }
            int near = std::max(0, 2 - dd + extra);
            if (near > 0) {
                double wt = t.kind == TK_FIRE ? 14 : t.kind == TK_STORM ? 10 : 6;
                d += wt * near;
            }
        }
        return d;
    }

    // ---- goal and paths ----------------------------------------------------------------------------

    // Distance from every cell to the goal. Lava and burning cells are only crossed when there is no other way:
    // a wavefront that avoids them runs first, and cells it cannot reach are filled by a second pass.
    void bfs(int gx, int gy) {
        dist.assign(static_cast<size_t>(w * h), INF);
        if (!e.inside(gx, gy)) return;
        std::vector<int> q;
        q.reserve(static_cast<size_t>(w * h));
        int s = idx(gx, gy);
        dist[static_cast<size_t>(s)] = 0;
        q.push_back(s);
        auto unsafe = [&](int x, int y) { return hot(x, y) && !e.brazier_near(x, y); };
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<int> next;
            next.reserve(static_cast<size_t>(w * h));
            for (size_t head = 0; head < q.size(); ++head) {
                int i = q[head], x = i % w, y = i / w;
                for (int d = 0; d < 4; ++d) {
                    int nx = x + DX[d], ny = y + DY[d];
                    if (!e.inside(nx, ny)) continue;
                    int j = idx(nx, ny);
                    if (dist[static_cast<size_t>(j)] != INF || !e.passable(nx, ny)) continue;
                    // pass 0 keeps off hot cells (a brazier's neighbour is safe ground); pass 1 takes them
                    if (pass == 0 && unsafe(nx, ny)) continue;
                    dist[static_cast<size_t>(j)] = dist[static_cast<size_t>(i)] + 1;
                    next.push_back(j);
                }
            }
            q.swap(next);
            if (q.empty()) break;
        }
        my_dist = 0;
    }

    bool reachable(int x, int y) const { return e.inside(x, y) && from_me[static_cast<size_t>(idx(x, y))] < INF; }

    void set_goal(int x, int y, int kind, int el = -1) {
        goal_x = x;
        goal_y = y;
        goal_kind = kind;
        goal_el = el;
        have_goal = true;
    }

    void choose_goal() {
        have_goal = false;
        goal_kind = 0;
        reach_now = 0;
        {
            int mine = deadline[static_cast<size_t>(idx(m.x, m.y))] - e.tick;
            if (mine < 120) {
                double best = 1e18;
                for (int i = 0; i < w * h; ++i) {
                    if (deadline[static_cast<size_t>(i)] < e.tick + 200 || from_me[static_cast<size_t>(i)] >= INF) continue;
                    double sc = from_me[static_cast<size_t>(i)] + 2.5 * danger(i % w, i / w, false);
                    if (sc < best) {
                        best = sc;
                        set_goal(i % w, i / w, 0);
                    }
                }
                if (!have_goal) {
                    best = 1e18;
                    for (int i = 0; i < w * h; ++i) {
                        if (from_me[static_cast<size_t>(i)] >= INF || deadline[static_cast<size_t>(i)] < 0) continue;
                        double sc = 0.3 * from_me[static_cast<size_t>(i)] - (deadline[static_cast<size_t>(i)] - e.tick);
                        if (sc < best) {
                            best = sc;
                            set_goal(i % w, i / w, 0);
                        }
                    }
                }
                if (have_goal) return;
            }
        }
        // low health next to trouble: run away
        int near_foe = INF;
        for (int s = 0; s < n; ++s)
            if (enemy[static_cast<size_t>(s)])
                near_foe = std::min(near_foe, cheb(m.x, m.y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y));
        if (m.hp <= 40 && near_foe <= 6) {
            double best = -1e18;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (!reachable(x, y) || from_me[static_cast<size_t>(idx(x, y))] > 14) continue;
                    int mind = 99;
                    for (int s = 0; s < n; ++s)
                        if (enemy[static_cast<size_t>(s)])
                            mind = std::min(mind, cheb(x, y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y));
                    double sc = mind * 1.5 - from_me[static_cast<size_t>(idx(x, y))] * 0.4 - danger(x, y, false);
                    if (sc > best) {
                        best = sc;
                        set_goal(x, y, 3);
                    }
                }
            if (have_goal) return;
        }
        // the orbs: the middle one heals, side orbs only refill
        bool all_full = true;
        for (int i = 0; i < m.nslots; ++i)
            if (m.slot_en[i] < R.energy_cap) all_full = false;
        if (!all_full || m.hp < R.orb_max_hp) {
            int best_i = -1;
            (void)best_i;
            double best = 1e18;
            for (int i = -1; i < static_cast<int>(e.side_orbs.size()); ++i) {
                int ox, oy;
                bool here;
                int next;
                if (i < 0) {
                    ox = e.orb_x();
                    oy = e.orb_y();
                    here = e.orb_here;
                    next = e.orb_next;
                    if (m.hp >= R.orb_max_hp && all_full) continue;
                } else {
                    const SideOrb& so = e.side_orbs[static_cast<size_t>(i)];
                    ox = so.x;
                    oy = so.y;
                    here = so.here;
                    next = so.next_tick;
                    if (all_full) continue;
                }
                const int lead = duel ? 90 : 60, reach = duel ? 16 : 9;
                if (!(here || (next >= e.tick && next - e.tick <= lead))) continue;
                if (!reachable(ox, oy) || from_me[static_cast<size_t>(idx(ox, oy))] > reach) continue;
                if (e.layer_of(ox, oy) <= e.last_ring_layer() && e.ring_tick(e.layer_of(ox, oy)) - e.tick < from_me[static_cast<size_t>(idx(ox, oy))] * R.move_ticks + 10)
                    continue;
                // a teammate who called the orb and is at least as close gets it
                if (orb_mate >= 0 && orb_mate < n && e.players[static_cast<size_t>(orb_mate)].alive &&
                    cheb(e.players[static_cast<size_t>(orb_mate)].x, e.players[static_cast<size_t>(orb_mate)].y, ox, oy) <=
                        cheb(m.x, m.y, ox, oy))
                    continue;
                double sc = from_me[static_cast<size_t>(idx(ox, oy))] + 2.5 * danger(ox, oy, false) + (i < 0 ? 0 : 4);
                if (sc < best) {
                    best = sc;
                    best_i = i;
                    set_goal(ox, oy, 2);
                }
            }
            if (have_goal) return;
        }
        // out of ammunition: go to a source
        bool ready = false;
        const int main_cost[EL_COUNT] = {R.cost[FIRE], R.jet_cost, R.cost[BOLT], 1, 1};
        for (int el = 0; el < EL_COUNT; ++el)
            if (m.energy(el) >= main_cost[el]) ready = true;
        if (!ready || (m.nslots < R.slot_cap && e.tick > 20)) {
            int best_el = -1;
            double best_need = -1;
            const double el_base[EL_COUNT] = {1.0, 0.9, 1.1, 0.9, 0.9};
            for (int el = 0; el < EL_COUNT; ++el) {
                if (m.energy(el) >= R.energy_cap) continue;
                double need = el_base[el] * (1.0 - m.energy(el) / 12.0);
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
                        if (best_el == FIRE && !e.brazier_near(x, y) && e.cell(x, y).t == MAGMA) continue;
                        if (e.cell(x, y).t == MAGMA) continue;
                        double sc = from_me[static_cast<size_t>(idx(x, y))] + 2.5 * danger(x, y, false);
                        if (sc < best) {
                            best = sc;
                            set_goal(x, y, 1, best_el);
                        }
                    }
                if (have_goal) return;
            }
        }
        // a teammate's focus target comes first
        int foe = -1;
        if (focus >= 0 && focus < n && enemy[static_cast<size_t>(focus)]) foe = focus;
        if (foe < 0) {
            int fd = INF;
            for (int s = 0; s < n; ++s) {
                if (!enemy[static_cast<size_t>(s)]) continue;
                int d = from_me[static_cast<size_t>(idx(e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y))];
                if (d >= INF) d = 50 + cheb(m.x, m.y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y);
                if (d < fd) {
                    fd = d;
                    foe = s;
                }
            }
        }
        if (foe < 0) return;
        const Player& f = e.players[static_cast<size_t>(foe)];
        // how far my ready skills reach: with full bars I must step into that range to take part at all
        int reach = 0;
        if (m.energy(FIRE) >= R.cost[FIRE] || m.energy(WATER) >= R.cost[WATER]) reach = std::max(reach, R.range[FIRE]);
        if (m.energy(BOLT) >= R.cost[BOLT]) reach = std::max(reach, R.range[BOLT]);
        if (m.charging && m.charge >= R.spear_min) reach = std::max(reach, R.spear_range(m.charge));
        if (reach == 0) reach = R.flame_range + 1;
        reach_now = reach;
        if (!foes_in_range(reach, 1).empty()) { reach_now = 0; }  // already in reach: hold a good cell
        double best = 1e18;
        for (int y = std::max(0, f.y - 6); y <= std::min(h - 1, f.y + 6); ++y)
            for (int x = std::max(0, f.x - 6); x <= std::min(w - 1, f.x + 6); ++x) {
                int cd = cheb(x, y, f.x, f.y);
                if (cd < 3 || cd > 5 || !reachable(x, y)) continue;
                double sc = from_me[static_cast<size_t>(idx(x, y))] + 2.5 * danger(x, y, false) + std::abs(cd - 4) * 1.5;
                if (sc < best) {
                    best = sc;
                    set_goal(x, y, 4);
                }
            }
        if (!have_goal) set_goal(f.x, f.y, 4);
    }

    // ---- evaluation --------------------------------------------------------------------------------

    double energy_value(int el, int cur) const {
        const double el_base[EL_COUNT] = {1.0, 0.9, 1.1, 0.9, 0.9};
        return el_base[el] * (1.3 - 0.9 * cur / 12.0);
    }

    double evaluate(const Engine& sim, const Cand& c) {
        double sc = c.bonus;
        const Player& m1 = sim.players[static_cast<size_t>(me)];
        for (int el = 0; el < EL_COUNT; ++el) {
            int d = m1.energy(el) - m.energy(el);
            sc += d * energy_value(el, m.energy(el)) * (ring_urgent ? 0.0 : 1.0);
        }
        // a spear level is worth less the more I already hold, and almost nothing once I could fire a strong one
        double lvl = m.charge >= 6 ? 0.25 : m.charge >= 4 ? (!duel ? 0.6 : 0.25) : m.charge >= 2 ? 0.6 : 0.9;
        sc += (m1.charge - m.charge) * energy_value(BOLT, m.energy(BOLT)) * lvl;
        bool stuck = m1.stun > 0 || m1.root > 0;
        for (int s = 0; s < n; ++s) {
            if (s == me || !enemy[static_cast<size_t>(s)]) continue;
            const Player& q0 = e.players[static_cast<size_t>(s)];
            if (!q0.alive) continue;
            const Player& q1 = sim.players[static_cast<size_t>(s)];
            int lost = q0.hp - q1.hp;
            double w = (s == focus) ? 1.35 : 1.0;
            sc += lost * c.mult * w;
            if (!q1.alive) sc += 100;
            sc += c.mult * w * (q1.stun * 3.0 + q1.root * 2.0 + q1.burning * 0.9 + (q1.wet > q0.wet && wet_useful ? 2.0 : 0.0));
        }
        int my_lost = m.hp - m1.hp;
        sc -= my_lost * self_w;
        if (!m1.alive) sc -= 300;
        sc -= m1.stun * 3.0 + m1.root * 2.5 + m1.burning * 0.9;
        if (m.burning > 0 && m1.burning == 0) sc += 25;
        sc -= danger(m1.x, m1.y, stuck) * (1.2 + 60.0 / std::max(20, m.hp));
        if (sim.cell(m1.x, m1.y).t == MAGMA) sc -= 60;
        else if (sim.cell(m1.x, m1.y).burn > 0) sc -= 25;
        if (m.hp <= 35 && threat[static_cast<size_t>(idx(m.x, m.y))] > 0 && threat[static_cast<size_t>(idx(m1.x, m1.y))] == 0) sc += 20;
        if (have_goal) {
            int di = dist[static_cast<size_t>(idx(m1.x, m1.y))];
            if (di >= INF) di = dist[static_cast<size_t>(idx(m.x, m.y))] + 3;
            double pull = ring_urgent ? 12.0 : (goal_kind == 3 ? 3.0 : (duel ? 2.5 : 0.6));
            if (goal_kind == 2) pull = 2.0;
            // loaded and out of range: in a duel of two teams close in; in a crowded field a push gets focussed by
            // several teams, so keep the old gentle pull and rely on the spear's long reach instead
            if (goal_kind == 4 && reach_now == 0 && m.hp > 50) pull = duel ? 1.0 : 0.6;
            sc -= pull * di;
        }
        return sc;
    }

    void snapshot(const Engine& sim, Snap& s) {
        for (int i = 0; i < n; ++i) {
            const Player& q = sim.players[static_cast<size_t>(i)];
            s.hp[i] = q.hp;
            s.stun[i] = q.stun;
            s.root[i] = q.root;
            s.burning[i] = q.burning;
            s.x[i] = q.x;
            s.y[i] = q.y;
        }
    }

    // Whether my action made a teammate worse off than in the idle baseline.
    bool harms_mate(const Engine& sim, const Snap& b) const {
        for (int s = 0; s < n; ++s) {
            if (!mate[static_cast<size_t>(s)]) continue;
            const Player& q1 = sim.players[static_cast<size_t>(s)];
            if (!q1.alive || q1.hp < b.hp[s] || q1.stun > b.stun[s] || q1.root > b.root[s] || q1.burning > b.burning[s])
                return true;
            if (q1.x != b.x[s] || q1.y != b.y[s]) return true;  // pushed
        }
        return false;
    }

    void simulate(Cand& c, bool check_mates) {
        Engine sim = e;
        std::vector<Value> acts(static_cast<size_t>(n), ej::obj());
        acts[static_cast<size_t>(me)] = c.act;
        if (!c.still)
            for (int s = 0; s < n; ++s)
                if (s != me && moving[static_cast<size_t>(s)] && enemy[static_cast<size_t>(s)])
                    acts[static_cast<size_t>(s)] = player::move(move_dir[static_cast<size_t>(s)]);
        Snap snap[MAXWIN];
        for (int k = 0; k < c.windows && !sim.finished; ++k) {
            sim.turn(acts);
            acts[static_cast<size_t>(me)] = player::idle();
            snapshot(sim, snap[k]);
        }
        c.score = evaluate(sim, c);
        c.tower_x = c.tower_y = -1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (e.cell(x, y).t == TOWER && e.cell(x, y).hp > 0 && sim.cell(x, y).t != TOWER) {
                    c.tower_x = x;
                    c.tower_y = y;
                }
        c.ok = !(check_mates && have_base && harms_mate(sim, snap[c.windows - 1]));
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
            if (enemy[static_cast<size_t>(s)]) {
                const Player& q = e.players[static_cast<size_t>(s)];
                int d = cheb(m.x, m.y, q.x, q.y);
                if (d <= range) v.emplace_back(d, s);
            }
        std::sort(v.begin(), v.end());
        std::vector<int> out;
        for (const auto& p : v) {
            out.push_back(p.second);
            if (static_cast<int>(out.size()) >= limit) break;
        }
        return out;
    }

    int nearest_enemy_seat(int x, int y) const {
        int best = -1, bd = 99;
        for (int s = 0; s < n; ++s)
            if (enemy[static_cast<size_t>(s)]) {
                int d = cheb(x, y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y);
                if (d < bd) {
                    bd = d;
                    best = s;
                }
            }
        return best;
    }

    // Whether a teammate stands on, or within a step of, the line a spear from me to (tx, ty) would fly along.
    bool spear_near_mate(int tx, int ty) const {
        Shot s;
        s.x0 = m.x;
        s.y0 = m.y;
        s.x = tx;
        s.y = ty;
        int ncells = s.len();
        for (int k = 1; k <= ncells; ++k) {
            std::pair<int, int> c = s.at(k);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int who = e.player_at(c.first + dx, c.second + dy);
                    if (who >= 0 && mate[static_cast<size_t>(who)]) return true;
                }
        }
        return false;
    }

    bool mate_within(int x, int y, int r) const {
        for (int s = 0; s < n; ++s)
            if (mate[static_cast<size_t>(s)]) {
                const Player& q = e.players[static_cast<size_t>(s)];
                if (cheb(x, y, q.x, q.y) <= r) return true;
            }
        return false;
    }

    // Whether a teammate stands within r of (x, y), or within r of where their last step would take them.
    bool mate_near_blast(int x, int y, int r) const {
        for (int s = 0; s < n; ++s) {
            if (!mate[static_cast<size_t>(s)]) continue;
            const Player& q = e.players[static_cast<size_t>(s)];
            if (cheb(x, y, q.x, q.y) <= r) return true;
            if (moving[static_cast<size_t>(s)] && cheb(x, y, q.x + DX[static_cast<int>(move_dir[static_cast<size_t>(s)])], q.y + DY[static_cast<int>(move_dir[static_cast<size_t>(s)])]) <= r)
                return true;
        }
        return false;
    }

    // Whether an ice wall stands on the straight flight path of a ball from me to (tx, ty).
    bool wall_on_path(int tx, int ty) const {
        Shot s;
        s.x0 = m.x;
        s.y0 = m.y;
        s.x = tx;
        s.y = ty;
        int ncells = s.len();
        for (int k = 1; k <= ncells; ++k) {
            std::pair<int, int> c = s.at(k);
            if (e.inside(c.first, c.second) && e.cell(c.first, c.second).wall > 0) return true;
        }
        return false;
    }

    bool water_has_mate(int x, int y) const {
        if (!e.is_water(x, y)) return false;
        for (int i : e.water_component(x, y)) {
            int who = e.player_at(i % w, i / w);
            if (who >= 0 && mate[static_cast<size_t>(who)]) return true;
        }
        return false;
    }

    // Aimed heavy shots (fireball, waterball, strike, spear) at a cell an enemy stands on or will be pinned to.
    void add_shots(std::vector<Cand>& out, const Player& q, int tx, int ty, bool pinned) {
        int d = cheb(m.x, m.y, tx, ty);
        int fire = m.energy(FIRE), water = m.energy(WATER), bolt = m.energy(BOLT), wind = m.energy(WIND);
        int win_land = std::min(MAXWIN, d / 2 + 1);  // windows until a ball thrown d cells lands
        const int tgt = pinned ? nearest_enemy_seat(tx, ty) : q.seat;
        if (fire >= R.cost[FIRE] && d <= R.range[FIRE] && d > 0 && !mate_near_blast(tx, ty, 0) && !wall_on_path(tx, ty)) {
            Cand c;
            c.act = player::fireball(tx, ty);
            c.mult = pinned ? 1.0 : hit_prob(q, d);
            c.windows = win_land;
            c.still = pinned;
            c.sig = sig_make(SIG_FOCUS, tgt, tx, ty, 0, g.turn);
            out.push_back(c);
        }
        if (bolt >= R.cost[BOLT] && d <= R.range[BOLT] && !no_zap[static_cast<size_t>(idx(tx, ty))] && !water_has_mate(tx, ty)) {
            Cand c;
            c.act = player::strike(tx, ty);
            c.mult = pinned ? 1.0 : hit_prob(q, R.bolt_delay);
            c.windows = 4;  // lands at +6 ticks
            c.still = pinned;
            c.sig = sig_make(SIG_DANGER, SIG_NONE_T, tx, ty, 0, g.turn);
            if (q.seat == zap_target && (q.wet > 0 || e.is_water(tx, ty))) c.bonus += 6.0;
            out.push_back(c);
        }
        // the splash hurts and shoves everyone within 1 of the landing cell: keep teammates a step clear of that
        if (water >= R.cost[WATER] && d <= R.range[WATER] && !pinned && !mate_near_blast(tx, ty, R.water_push_radius) &&
            !wall_on_path(tx, ty)) {
            Cand c;
            c.act = player::waterball(tx, ty);
            c.windows = win_land;
            c.sig = sig_make(SIG_DANGER, SIG_NONE_T, tx, ty, 3, g.turn);
            if (m.burning > 0 && cheb(m.x, m.y, tx, ty) <= 2) c.bonus += 30.0;
            out.push_back(c);
        }
        // a spear flies for several ticks: a teammate on or next to its line could step into it
        if (m.charging && m.charge >= R.spear_min && d <= R.spear_range(m.charge) && d > 0 && !spear_near_mate(tx, ty)) {
            Cand c;
            c.act = player::spear(tx, ty);
            c.mult = pinned ? 1.0 : 0.9;
            c.windows = std::min(MAXWIN, 1 + (d + 1) / 2);
            c.still = pinned;
            c.sig = sig_make(SIG_FOCUS, tgt, tx, ty, 0, g.turn);
            out.push_back(c);
        }
        (void)wind;
    }

    std::vector<Cand> candidates() {
        std::vector<Cand> out;
        Cand idle_c;
        idle_c.act = player::idle();
        out.push_back(idle_c);
        bool can_cast = m.cd <= 1;
        bool can_move = std::max(m.move_cd, m.root) <= 2 && m.stun <= 1;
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
                c.sig = sig_make(SIG_REFILL, SIG_NONE_T, m.x, m.y, el, g.turn);
                out.push_back(c);
            }
        int fire = m.energy(FIRE), water = m.energy(WATER), bolt = m.energy(BOLT), ice = m.energy(ICE), wind = m.energy(WIND);
        std::vector<int> foes = foes_in_range(8, 5);
        if (can_cast) {
            if (fire >= R.flame_cost)
                for (int d = 0; d < 4; ++d) {
                    bool any = false;
                    for (int s : foes) {
                        const Player& q = e.players[static_cast<size_t>(s)];
                        // never chip a frozen enemy with a small hit: the shatter is worth more from a heavy blow
                        if (q.root > 2) continue;
                        if (in_line(e, m.x, m.y, q.x, q.y, R.flame_range) && face_dir(q) == d) any = true;
                    }
                    if (any) {
                        Cand c;
                        c.act = player::flame(d);
                        c.sig = sig_make(SIG_FOCUS, SIG_NONE_T, SIG_NONE_XY, SIG_NONE_XY, 0, g.turn);
                        out.push_back(c);
                    }
                }
            if (water >= R.jet_cost)
                for (int d = 0; d < 4; ++d) {
                    bool any = false;
                    for (int s : foes) {
                        const Player& q = e.players[static_cast<size_t>(s)];
                        if (q.root > 2 && !(m.charging && m.charge >= R.spear_min)) continue;
                        if (in_line(e, m.x, m.y, q.x, q.y, R.jet_range) && face_dir(q) == d) any = true;
                    }
                    if (any) {
                        Cand c;
                        bool surge = m.charging && m.charge >= R.spear_min;
                        c.act = player::jet(d);
                        c.sig = surge ? sig_make(SIG_DANGER, SIG_NONE_T, m.x + DX[d] * 2, m.y + DY[d] * 2, 5, g.turn)
                                      : sig_make(SIG_FOCUS, SIG_NONE_T, SIG_NONE_XY, SIG_NONE_XY, 0, g.turn);
                        out.push_back(c);
                    }
                }
            // follow a teammate's pending freeze: hit the pinned cell once the root has taken hold
            for (int fi : mate_freezes) {
                const PendingFreeze& f = e.pending_freezes[static_cast<size_t>(fi)];
                int d = cheb(m.x, m.y, f.x, f.y);
                if (d > std::max(R.range[FIRE], R.range[BOLT])) continue;
                int flight_fire = d, flight_bolt = R.bolt_delay;
                if (f.due <= e.tick + flight_fire && f.due + R.root_ticks > e.tick + flight_fire && fire >= R.cost[FIRE] && d <= R.range[FIRE] && d > 0) {
                    Cand c;
                    c.act = player::fireball(f.x, f.y);
                    c.windows = std::min(MAXWIN, 1 + (d + 1) / 2);
                    c.still = true;
                    c.sig = sig_make(SIG_FOCUS, nearest_enemy_seat(f.x, f.y), f.x, f.y, 0, g.turn);
                    c.bonus = 4.0;
                    out.push_back(c);
                }
                if (f.due <= e.tick + flight_bolt && f.due + R.root_ticks > e.tick + flight_bolt && bolt >= R.cost[BOLT] && d <= R.range[BOLT] &&
                    !no_zap[static_cast<size_t>(idx(f.x, f.y))] && !water_has_mate(f.x, f.y)) {
                    Cand c;
                    c.act = player::strike(f.x, f.y);
                    c.windows = MAXWIN;
                    c.still = true;
                    c.sig = sig_make(SIG_DANGER, SIG_NONE_T, f.x, f.y, 0, g.turn);
                    c.bonus = 4.0;
                    out.push_back(c);
                }
            }
            for (int s : foes) {
                const Player& q = e.players[static_cast<size_t>(s)];
                int d = cheb(m.x, m.y, q.x, q.y);
                bool pinned = q.root > 0 || q.stun >= d;
                add_shots(out, q, q.x, q.y, pinned);
                if (water >= R.rain_cost && d <= R.rain_range && bolt >= R.cost[BOLT] && !q.root) {
                    Cand c;
                    c.act = player::rain(q.x, q.y);
                    c.windows = 1;
                    c.bonus = 4.0;
                    c.sig = sig_make(SIG_WET_ZAP, s, q.x, q.y, 0, g.turn);
                    out.push_back(c);
                }
                if (bolt >= R.chain_cost && d <= R.chain_range && !water_has_mate(q.x, q.y)) {
                    Cand c;
                    c.act = player::chain(s);
                    c.sig = sig_make(SIG_FOCUS, s, q.x, q.y, 0, g.turn);
                    out.push_back(c);
                }
                if (ice >= 1 && d <= R.range[ICE] && q.root_safe <= 1 && q.root <= 1 && (q.wet > 0 || e.is_water(q.x, q.y)) && !q.stun) {
                    for (int p : {1, std::min(ice, 6)}) {
                        if (p > ice) continue;
                        Cand c;
                        c.act = player::freeze(q.x, q.y, p);
                        c.mult = moving[static_cast<size_t>(s)] ? 0.5 : 1.0;
                        c.windows = MAXWIN;
                        c.sig = sig_make(SIG_FREEZE, s, q.x, q.y, 1, g.turn);
                        out.push_back(c);
                    }
                }
                // a tornado throws everyone in its 3x3, teammates included, into whatever is next door
                if (wind >= R.cost[WIND] && d <= R.range[WIND] && e.passable(q.x, q.y) && !q.root && !mate_within(q.x, q.y, 1)) {
                    Cand c;
                    c.act = player::tornado(q.x, q.y);
                    c.windows = MAXWIN;
                    c.sig = sig_make(SIG_DANGER, SIG_NONE_T, q.x, q.y, 4, g.turn);
                    out.push_back(c);
                }
            }
            if (wind >= 1 && !foes_in_range(2, 1).empty()) {
                int ps[4] = {1, 2, 3, std::min(R.gust_max, wind)};
                for (int p : ps) {
                    if (p > wind) continue;
                    bool rooted_only = true;
                    for (int s : foes)
                        if (cheb(m.x, m.y, e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y) <= R.gust_radius(p) &&
                            e.players[static_cast<size_t>(s)].root <= 2)
                            rooted_only = false;
                    if (rooted_only || mate_within(m.x, m.y, R.gust_radius(p))) continue;
                    Cand c;
                    c.act = player::gust(p);
                    out.push_back(c);
                }
            }
            // an ice shield stops balls (fire melts one wall cell, water and ice balls are swallowed), jets, flames
            // and spears: raise one towards a foe I am facing, more eagerly when a ball is flying at me
            if (ice >= R.cost[ICE]) {
                bool incoming = false;
                int in_dir = -1;
                for (const Shot& sh : e.shots) {
                    if (sh.owner == me || sh.skill == SK_STRIKE || sh.skill == SK_SPEAR) continue;
                    auto [bx, by] = e.ball_at(sh, e.tick);
                    if (cheb(bx, by, m.x, m.y) <= 4 && cheb(sh.x, sh.y, m.x, m.y) <= 1) {
                        incoming = true;
                        in_dir = Engine::face_towards(m.x, m.y, sh.x0, sh.y0);
                    }
                }
                for (int d = 0; d < 4; ++d) {
                    if (e.shield_cells(m.x, m.y, d).empty()) continue;
                    bool foe_dir = false;
                    for (int s : foes)
                        if (cheb(e.players[static_cast<size_t>(s)].x, e.players[static_cast<size_t>(s)].y, m.x + DX[d] * 3, m.y + DY[d] * 3) <= 3)
                            foe_dir = true;
                    if (!foe_dir && !(incoming && in_dir == d)) continue;
                    if (!incoming && foes_in_range(R.flame_range, 1).empty() && m.energy(ICE) < 6) continue;
                    Cand c;
                    c.act = player::shield(d);
                    c.windows = 2;
                    c.bonus = incoming && in_dir == d ? 14.0 : 5.0;
                    out.push_back(c);
                }
            }
            if (wind >= R.steer_cost && e.has_tornado(me))
                for (int d = 0; d < 4; ++d) {
                    Cand c;
                    c.act = player::steer(d);
                    c.windows = 2;
                    out.push_back(c);
                }
        }
        // Charging ties me down for several windows: only start with a plan (a surge, or a shot at a foe in reach)
        if (!m.charging && bolt >= R.spear_cost) {
            bool plan = false;
            if (bolt >= 4 && water >= R.jet_cost && !foes_in_range(R.jet_range + 1, 1).empty()) plan = true;
            if (bolt >= R.spear_min + 2 && !foes_in_range(R.spear_range(3), 1).empty()) plan = true;
            if (!duel && bolt >= 5 && !foes_in_range(R.spear_range(4), 1).empty()) plan = true;  // long-range spear
            if (plan || foes_in_range(8, 1).empty()) {
                Cand c;
                c.act = player::charge();
                c.windows = 2;
                if (plan) c.bonus = 3.0;
                out.push_back(c);
            }
        }
        return out;
    }

    int face_dir(const Player& q) const {
        int dx = q.x - m.x, dy = q.y - m.y;
        if (dx != 0) return dx > 0 ? 1 : 3;
        return dy > 0 ? 2 : 0;
    }

    // ---- main --------------------------------------------------------------------------------------

    int fallback_signal() {
        if (m.stun > 1 || m.root > 2) {
            if (!foes_in_range(4, 1).empty()) return sig_make(SIG_IN_TROUBLE, SIG_NONE_T, m.x, m.y, 0, g.turn);
        }
        if (goal_kind == 3) {
            int chaser = nearest_enemy_seat(m.x, m.y);
            return sig_make(SIG_RETREAT, chaser, goal_x, goal_y, 0, g.turn);
        }
        if (goal_kind == 2) return sig_make(SIG_ORB, SIG_NONE_T, goal_x, goal_y, 0, g.turn);
        if (goal_kind == 1 && foes_in_range(6, 1).empty()) return sig_make(SIG_REFILL, SIG_NONE_T, goal_x, goal_y, goal_el, g.turn);
        if (e.is_water(m.x, m.y) && !water_has_mate(m.x, m.y)) {
            bool enemy_here = false;
            for (int i : e.water_component(m.x, m.y)) {
                int who = e.player_at(i % w, i / w);
                if (who >= 0 && enemy[static_cast<size_t>(who)]) enemy_here = true;
            }
            if (!enemy_here) return sig_make(SIG_NO_ZAP, SIG_NONE_T, m.x, m.y, 0, g.turn);
        }
        return 0;
    }

    Value run() {
        auto start = std::chrono::steady_clock::now();
        enemy.assign(static_cast<size_t>(n), 0);
        mate.assign(static_cast<size_t>(n), 0);
        moving.assign(static_cast<size_t>(n), 0);
        move_dir.assign(static_cast<size_t>(n), 0);
        char eteam[16] = {0};
        int enemy_teams = 0;
        for (int s = 0; s < n; ++s) {
            const Player& q = e.players[static_cast<size_t>(s)];
            enemy[static_cast<size_t>(s)] = q.alive && q.team != team;
            mate[static_cast<size_t>(s)] = q.alive && q.team == team && s != me;
            if (enemy[static_cast<size_t>(s)] && q.team < 16 && !eteam[q.team]) {
                eteam[q.team] = 1;
                ++enemy_teams;
            }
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
        duel = enemy_teams == 1;
        read_signals();
        int sig = 0;
        if (m.stun > 1) {
            sig = fallback_signal();
            send(sig);
            return player::idle();
        }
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
        // idle baseline for the friendly-fire check
        have_base = false;
        {
            Cand b;
            b.act = player::idle();
            b.windows = MAXWIN;
            simulate(b, false);
            for (int k = 0; k < MAXWIN; ++k) base[k] = b.snap[k];
            have_base = true;
        }
        int best = -1;
        double best_sc = -1e18;
        for (size_t i = 0; i < cands.size(); ++i) {
            simulate(cands[i], true);
            if (getenv("BOT_DEBUG")) {
                const Value* cv = cands[i].act.find("cast");
                const Value* xv = cands[i].act.find("x");
                const Value* yv = cands[i].act.find("y");
                if (cv && cv->str_val == "waterball")
                    std::cerr << "dbg tick " << e.tick << " cand " << i << " waterball->(" << (xv ? xv->num_val : -1) << "," << (yv ? yv->num_val : -1)
                              << ") ok=" << cands[i].ok << " score=" << cands[i].score << " windows=" << cands[i].windows << '\n';
            }
            if (!cands[i].ok) continue;
            if (cands[i].score > best_sc) {
                best_sc = cands[i].score;
                best = static_cast<int>(i);
            }
            if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() > 9.0) break;
        }
        if (best < 0) {
            best = 0;
            cands[0].ok = true;
        }
        const Cand& chosen = cands[static_cast<size_t>(best)];
        sig = chosen.sig;
        if (chosen.tower_x >= 0) {
            int dir = Engine::face_towards(m.x, m.y, chosen.tower_x, chosen.tower_y);
            sig = sig_make(SIG_TOWER, SIG_NONE_T, chosen.tower_x, chosen.tower_y, dir, g.turn);
        }
        if (sig == 0) sig = fallback_signal();
        send(sig);
        return chosen.act;
    }

    void send(int sig) const {
        if (g.board.max_value() > 0) g.board.set(static_cast<unsigned>(sig));
    }
};

}  // namespace

elem::Value decide(const player::Game& g) {
    try {
        Bot b(g);
        return b.run();
    } catch (const std::exception& ex) {
        std::cerr << "bot: " << ex.what() << '\n';
        return player::idle();
    } catch (...) {
        return player::idle();
    }
}
