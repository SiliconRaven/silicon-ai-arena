// Element arena bot: safe navigation, source management, and explicit elemental combos.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

constexpr int INF = 1000000000;

// Water plus ice that may melt before a delayed lightning spell lands.
bool potential_water_linked(const Engine& e, int tx, int ty, int x, int y) {
    if (!e.inside(tx, ty) || !e.inside(x, y)) return false;
    auto wetlike = [&](int cx, int cy) {
        if (!e.inside(cx, cy)) return false;
        const Cell& c = e.cell(cx, cy);
        return e.is_water(cx, cy) || c.ice > 0;
    };
    if (!wetlike(tx, ty) || !wetlike(x, y)) return false;
    std::vector<char> seen(e.cells.size(), 0);
    std::vector<int> q{e.idx(tx, ty)};
    seen[e.idx(tx, ty)] = 1;
    for (size_t h = 0; h < q.size(); ++h) {
        int i = q[h], cx = i % e.w, cy = i / e.w;
        if (cx == x && cy == y) return true;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!wetlike(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (seen[ni]) continue;
            seen[ni] = 1;
            q.push_back(ni);
        }
    }
    return false;
}

struct Mem {
    int tick = -100;
    int me = -1;
    int target_seat = -1;
    std::vector<int> lx, ly, vx, vy, seen;
};
Mem mem;

struct EnemyInfo {
    int seat;
    int dist;
    int hp;
    bool ally_water;
};

// True if pushing a victim from (vx, vy) would drop it into a pit. The victim itself is ignored
// for occupancy so this also works while scoring a possible destination cell.
bool push_would_fall(const Engine& e, int vx, int vy, int pit_safe, int ax, int ay, int want,
                     int ignore_seat) {
    if (pit_safe > 0) return false;
    int x = vx, y = vy;
    int sx = vx > ax ? 1 : vx < ax ? -1 : 0;
    int sy = vy > ay ? 1 : vy < ay ? -1 : 0;
    for (int k = 0; k < want; ++k) {
        int nx = x + sx, ny = y + sy;
        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) return true;
        if (!e.passable(nx, ny)) return false;
        int occ = e.player_at(nx, ny);
        if (occ >= 0 && occ != ignore_seat) return false;
        x = nx;
        y = ny;
    }
    return false;
}

double cellHazard(const Engine& e, int x, int y, int me_seat, int look = 18) {
    if (!e.inside(x, y)) return 1e9;
    const Cell& c = e.cell(x, y);
    if (!e.passable(x, y)) return 1e9;
    double h = 0;
    if (c.t == MAGMA) h += 180;
    if (c.burn > 0) h += 28 + std::min(20, c.burn);

    // The ring is lethal if we remain on a layer about to become magma.
    int layer = e.layer_of(x, y);
    if (layer <= e.ring_layer && e.tick >= e.ring_tick(layer) - 2) h += 160;
    int rt = e.ring_tick(layer);
    if (rt >= e.tick && rt <= e.tick + look) h += 70.0 * (1.0 - double(rt - e.tick) / (look + 1)) + 15;

    int threat_bolt = 0;
    for (const Player& p : e.players) {
        if (!p.alive || p.team == e.players[me_seat].team) continue;
        if (p.energy(BOLT) >= e.R.cost[BOLT] && cheb(p.x, p.y, x, y) <= e.R.range[BOLT] + 3) threat_bolt++;
    }
    if (e.is_water(x, y)) h += 5.0 + 9.0 * threat_bolt;

    // A pit edge is instantly lethal if a ready gust or jet can shove us in. Price the exact
    // push direction and distance instead of applying a vague "near pit" penalty.
    bool pit_near = false;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            int nx = x + dx, ny = y + dy;
            if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) pit_near = true;
        }
    if (pit_near && e.players[me_seat].pit_safe <= 1) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == e.players[me_seat].team) continue;
            int d = cheb(p.x, p.y, x, y);
            bool ready = p.cd <= 1 && p.stun <= 1;
            if (p.energy(WIND) >= 1 && d <= 6) {
                if (ready) {
                    int maxp = std::min(e.R.gust_max, p.energy(WIND));
                    for (int power = 1; power <= maxp; ++power) {
                        int r = e.R.gust_radius(power);
                        if (d <= r && push_would_fall(e, x, y, e.players[me_seat].pit_safe,
                                                      p.x, p.y, r + 1 - d, me_seat)) {
                            h += 240;
                            break;
                        }
                    }
                } else {
                    h += 12;
                }
            }
            if (ready && p.energy(WATER) >= e.R.jet_cost && d <= e.R.jet_range &&
                (p.x == x || p.y == y)) {
                int dir = e.face_towards(p.x, p.y, x, y);
                bool clear = true;
                for (int k = 1; k < d; ++k) {
                    int cx = p.x + DX[dir] * k, cy = p.y + DY[dir] * k;
                    if (e.stops_beam(cx, cy)) { clear = false; break; }
                }
                if (clear && push_would_fall(e, x, y, e.players[me_seat].pit_safe,
                                             p.x, p.y, e.R.jet_push, me_seat))
                    h += 190;
            }
        }
    }

    // Telegraphs and existing area effects.
    for (const Shot& s : e.shots) {
        if (!e.players[s.owner].alive) continue;
        bool own_shot = s.owner == me_seat;
        if (e.players[s.owner].team == e.players[me_seat].team && !own_shot) continue;
        int in = std::max(0, s.t1 - e.tick);
        if (in > look + 4) continue;
        if (own_shot && s.skill != SK_STRIKE && s.skill != SK_FIREBALL) continue;
        if (s.skill == SK_STRIKE) {
            bool water_hit = potential_water_linked(e, s.x, s.y, x, y);
            if (x == s.x && y == s.y) h += 150;
            else if (water_hit) h += own_shot ? 220 : 85;
        } else if (s.skill == SK_FIREBALL) {
            if (cheb(x, y, s.x, s.y) == 0) h += 90;
            else if (cheb(x, y, s.x, s.y) <= 1) h += 8;
        } else if (s.skill == SK_SPEAR) {
            if (cheb(x, y, s.x, s.y) <= 1 && in <= 5) h += 35;
        }
    }
    for (const Tornado& t : e.tornadoes) {
        bool own_nado = t.owner == me_seat;
        if (e.players[t.owner].team == e.players[me_seat].team && !own_nado) continue;
        int d = cheb(x, y, t.x, t.y);
        if (d <= 1) h += own_nado ? 18 : 35;
        else if (d <= 3) h += 7;
    }
    for (const Rain& r : e.rains) {
        if (e.players[r.owner].team != e.players[me_seat].team && cheb(x, y, r.x, r.y) <= e.R.rain_radius)
            h += 2;
    }
    return h;
}

// Dijkstra/BFS hybrid: every step costs one plus local danger. Returns first direction, or -1.
template <class Goal>
int path_step(const Engine& e, const Player& me, Goal goal, double* goal_dist = nullptr, int max_expand = 460,
              bool allow_occupied = false) {
    const int n = e.w * e.h;
    std::vector<double> dist(n, 1e100);
    std::vector<int> first(n, -1);
    std::vector<char> occupied(n, 0);
    for (const Player& p : e.players)
        if (p.alive && p.seat != me.seat) occupied[e.idx(p.x, p.y)] = 1;

    using Q = std::pair<double, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> pq;
    int start = e.idx(me.x, me.y);
    if (goal(me.x, me.y)) {
        if (goal_dist) *goal_dist = 0;
        return -1;  // already at the goal; do not pace between equivalent goal cells
    }
    dist[start] = 0;
    pq.push({0, start});
    int expanded = 0;
    while (!pq.empty() && expanded++ < max_expand) {
        auto [d, i] = pq.top();
        pq.pop();
        if (d > dist[i] + 1e-9) continue;
        int x = i % e.w, y = i / e.w;
        if (i != start && goal(x, y)) {
            if (goal_dist) *goal_dist = d;
            return first[i];
        }
        for (int dir = 0; dir < 4; ++dir) {
            int nx = x + DX[dir], ny = y + DY[dir];
            if (!e.inside(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (occupied[ni] && !allow_occupied) continue;
            if (!e.passable(nx, ny)) continue;
            if (e.cell(nx, ny).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
            double hazard = cellHazard(e, nx, ny, me.seat);
            if (hazard >= 1e8) continue;
            double step = occupied[ni] ? 8.0 : 1.0;
            if (e.is_water(nx, ny)) step += 0.8;
            if (e.cell(nx, ny).burn > 0 || e.cell(nx, ny).t == MAGMA) step += 12;
            step += std::min(30.0, hazard * 0.10);
            double nd = d + step;
            if (nd < dist[ni]) {
                dist[ni] = nd;
                first[ni] = i == start ? dir : first[i];
                pq.push({nd, ni});
            }
        }
    }
    return -1;
}

// Static shortest route to a deeper ring layer. Temporary threats are deliberately ignored here:
// repeatedly swapping between two detours is itself fatal when the ring closes.
int ring_step(const Engine& e, const Player& me, int need_layer) {
    const int n = e.w * e.h;
    std::vector<int> first(n, -2);
    std::vector<int> q;
    int start = e.idx(me.x, me.y);
    first[start] = -1;
    q.push_back(start);
    for (size_t head = 0; head < q.size(); ++head) {
        int i = q[head], x = i % e.w, y = i / e.w;
        if (i != start && e.layer_of(x, y) >= need_layer) return first[i];
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            if (e.cell(nx, ny).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
            int ni = e.idx(nx, ny);
            if (first[ni] != -2) continue;
            first[ni] = i == start ? d : first[i];
            q.push_back(ni);
        }
    }
    return -1;
}

int neighbor_safe_move(const Engine& e, const Player& me, bool toward_center = false) {
    int best = -1;
    double best_score = 1e100;
    for (int d = 0; d < 4; ++d) {
        int x = me.x + DX[d], y = me.y + DY[d];
        if (!e.inside(x, y) || !e.passable(x, y) || e.player_at(x, y) >= 0) continue;
        if (e.cell(x, y).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
        double h = cellHazard(e, x, y, me.seat, 10);
        h += cheb(x, y, e.w / 2, e.h / 2) * (toward_center ? 0.7 : 0.08);
        if (h < best_score) {
            best_score = h;
            best = d;
        }
    }
    return best;
}

std::vector<int> beam_players(const Engine& e, int x, int y, int d, int range) {
    std::vector<int> out;
    for (int k = 1; k <= range; ++k) {
        int cx = x + DX[d] * k, cy = y + DY[d] * k;
        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
        int s = e.player_at(cx, cy);
        if (s >= 0) out.push_back(s);
    }
    return out;
}

bool enemy_on_line_first(const Engine& e, const Player& me, int d, int range, int* hit_seat = nullptr) {
    for (int k = 1; k <= range; ++k) {
        int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) return false;
        int s = e.player_at(cx, cy);
        if (s >= 0) {
            if (e.players[s].team == me.team) return false;
            if (hit_seat) *hit_seat = s;
            return true;
        }
    }
    return false;
}

struct PushEstimate {
    int damage = 0;
    bool pit = false;
    int moved = 0;
};

PushEstimate estimate_push(const Engine& e, const Player& v, int ax, int ay, int want) {
    PushEstimate pe;
    if (v.root > 0) return pe;
    int x = v.x, y = v.y;
    int sx = v.x > ax ? 1 : v.x < ax ? -1 : 0;
    int sy = v.y > ay ? 1 : v.y < ay ? -1 : 0;
    for (int k = 0; k < want; ++k) {
        int nx = x + sx, ny = y + sy;
        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && v.pit_safe == 0) {
            pe.pit = true;
            pe.moved++;
            break;
        }
        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) break;
        x = nx;
        y = ny;
        pe.moved++;
    }
    if (!pe.pit) pe.damage = (want - pe.moved) * e.R.gust_impact;
    return pe;
}

double kill_bonus(const Player& p, double expected) {
    return expected >= p.hp ? 150.0 + std::min(80.0, expected - p.hp) : 0.0;
}

bool same_water_team_risk(const Engine& e, const Player& me, int tx, int ty) {
    if (!e.inside(tx, ty)) return true;
    if (e.is_water(tx, ty)) {
        std::vector<int> dist = e.water_distances(tx, ty);
        for (const Player& p : e.players) {
            if (!p.alive || p.team != me.team) continue;
            int d = dist[static_cast<size_t>(e.idx(p.x, p.y))];
            if (d < 0) continue;
            // Close conduction can paralyse; a far hit is only unacceptable if it kills an ally.
            if (d <= e.R.zap_stun_max_dist || e.R.zap_damage_at(e.R.zap_damage, d) >= p.hp) return true;
        }
        return false;
    }
    // Ice may melt before a delayed strike lands, so retain the conservative link check there.
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && potential_water_linked(e, tx, ty, p.x, p.y)) return true;
    return false;
}

int extra_chain_targets(const Engine& e, const Player& first) {
    int n = 0;
    for (const Player& p : e.players)
        if (p.alive && p.team != first.team && p.seat != first.seat && cheb(first.x, first.y, p.x, p.y) <= e.R.chain_jump)
            ++n;
    return n;
}

struct Choice {
    Value act = player::idle();
    double score = -1e100;
    std::string tag = "idle";
};

// Water conduction is scored by actual shortest water distance, not just component membership.
struct WaterRisk {
    double ally_cost = 0;
    double enemy_value = 0;
    bool lethal_ally = false;
};

WaterRisk assess_water(const Engine& e, const Player& me, int tx, int ty, int base) {
    WaterRisk wr;
    if (!e.inside(tx, ty) || !e.is_water(tx, ty)) return wr;
    std::vector<int> dist = e.water_distances(tx, ty);
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        int d = dist[static_cast<size_t>(e.idx(p.x, p.y))];
        if (d < 0) continue;
        int dmg = e.R.zap_damage_at(base, d);
        if (p.team == me.team) {
            wr.ally_cost += dmg * (p.seat == me.seat ? 1.45 : 1.0);
            if (d <= e.R.zap_stun_max_dist && p.paralysis_safe <= 0) wr.ally_cost += 12;
            if (dmg >= p.hp) wr.lethal_ally = true;
        } else {
            wr.enemy_value += dmg;
        }
    }
    return wr;
}

// Would this freeze newly root a teammate (including wet splash around the target)?
bool freeze_endangers_ally(const Engine& e, const Player& me, int tx, int ty, int power) {
    if (!e.inside(tx, ty)) return false;
    std::vector<int> comp;
    int limit = 0;
    if (e.is_water(tx, ty)) {
        comp = e.water_component(tx, ty);
        limit = std::min(static_cast<int>(comp.size()), power * e.R.freeze_cells);
    }
    for (const Player& p : e.players) {
        if (!p.alive || p.team != me.team) continue;
        if (p.root > 0 || p.root_safe > e.R.freeze_delay + 1) continue;
        if (p.wet > 0 && cheb(p.x, p.y, tx, ty) <= 1) return true;
        if (!comp.empty()) {
            int pi = e.idx(p.x, p.y);
            for (int k = 0; k < limit && k < static_cast<int>(comp.size()); ++k)
                if (comp[static_cast<size_t>(k)] == pi) return true;
        } else if (p.x == tx && p.y == ty &&
                   (e.icy_ground(e.cell(tx, ty).t) || e.cell(tx, ty).t == LAKE)) {
            return true;
        }
    }
    return false;
}

struct TeamMsg {
    int slot = -1;
    int target = -1;
    int x = -1, y = -1, kind = -1;
    bool rain_ready = false;
};

int encode_signal(int target, int x, int y, int kind, bool rain_ready, int turn) {
    int t = (target >= 0 && target < 16) ? target : 15;
    x = std::max(0, std::min(31, x));
    y = std::max(0, std::min(31, y));
    kind = std::max(0, std::min(7, kind));
    int word = t | (x << 4) | (y << 9) | (kind << 14);
    if (rain_ready) word |= 1 << 17;
    word |= ((turn + 1) & 63) << 18;
    return word;
}

void consider(Choice& best, const Value& act, double score, const std::string& tag) {
    if (score > best.score) {
        best.score = score;
        best.act = act;
        best.tag = tag;
    }
}

std::vector<std::pair<int, int>> aim_points(const Engine& e, const Player& me, const Player& target, int ticks) {
    std::vector<std::pair<int, int>> pts;
    pts.push_back({target.x, target.y});
    if (target.seat < static_cast<int>(mem.vx.size())) {
        int vx = mem.vx[target.seat], vy = mem.vy[target.seat];
        int steps = ticks >= 5 ? 2 : 1;
        for (int k = 1; k <= steps; ++k) {
            int x = target.x + vx * k, y = target.y + vy * k;
            if (e.inside(x, y)) pts.push_back({x, y});
        }
    }
    // Close shots are hard to dodge even at the current cell.
    return pts;
}

double immobilized_for(const Player& p, int ticks) {
    return std::max(p.stun, p.root) >= ticks ? 1.0 : 0.0;
}

int desired_element(const Engine& e, const Player& me) {
    bool has_bolt = me.find_slot(BOLT) >= 0;
    bool has_water = me.find_slot(WATER) >= 0;
    bool has_ice = me.find_slot(ICE) >= 0;
    bool has_wind = me.find_slot(WIND) >= 0;
    bool has_fire = me.find_slot(FIRE) >= 0;
    bool pits = false;
    for (const Cell& c : e.cells) if (c.t == PIT) { pits = true; break; }

    int best = -1;
    double best_score = -1e100;
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.find_slot(el) >= 0) continue;
        double pref = 0;
        if (el == BOLT && has_water) pref += 6;
        if (el == WATER && has_bolt) pref += 5;
        if (el == ICE && has_water) pref += 3;
        if (el == WIND && pits) pref += 3;
        if (el == FIRE && !has_fire) pref += 3.5;
        if (el == BOLT && !has_bolt) pref += 3.0;
        if (el == WATER && !has_water) pref += 1;

        int nearest = 99;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || !e.source_near(el, x, y)) continue;
                nearest = std::min(nearest, cheb(me.x, me.y, x, y));
            }
        double score = pref - nearest * 0.45;
        if (score > best_score) {
            best_score = score;
            best = el;
        }
    }
    return best;
}

int draw_goal(int el) {
    if (el == WATER) return 8;
    if (el == BOLT) return 6;
    if (el == WIND) return 6;
    if (el == ICE) return 3;
    if (el == FIRE) return 8;
    return 4;
}

int low_element_to_refill(const Engine& e, const Player& me) {
    int best = -1;
    double best_score = -1e100;
    for (int el = 0; el < EL_COUNT; ++el) {
        int i = me.find_slot(el);
        if (i < 0) continue;
        int en = me.slot_en[i];
        int threshold = draw_goal(el);
        if (en >= threshold) continue;
        int nearest = 99;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || !e.source_near(el, x, y)) continue;
                nearest = std::min(nearest, cheb(me.x, me.y, x, y));
            }
        if (nearest >= 90) continue;
        double score = (threshold - en) * 0.7 - nearest * 0.35;
        if (en == 0) score += 7;
        if (en < e.R.cost[el] || (el == WATER && en < e.R.jet_cost) || (el == BOLT && en < e.R.chain_cost)) score += 4;
        if (el == BOLT) score += 1.5;
        if (el == WATER) score += 1.0;
        if (score > best_score) {
            best_score = score;
            best = el;
        }
    }
    return best;
}

bool source_reachable_near(const Engine& e, const Player& me, int el) {
    return e.source_near(el, me.x, me.y);
}

int nearest_source_dist(const Engine& e, int el, int mx, int my) {
    int best = 99;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.passable(x, y) && e.source_near(el, x, y))
                best = std::min(best, cheb(mx, my, x, y));
    return best;
}

double strategic_move_score(const Engine& e, const Player& me, const Player& target, int dist) {
    if (me.hp <= 28) {
        // Live to contest the orb or wait for a mistake; do not chase evenly matched enemies.
        return -double(dist) * 0.45;
    }
    return -std::abs(dist - 4) * 0.25;
}

}  // namespace

Value decide_v3(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    const int n = static_cast<int>(e.players.size());

    if (mem.me != g.me || e.tick < mem.tick || static_cast<int>(mem.lx.size()) != n) {
        mem.me = g.me;
        mem.tick = -1;
        mem.lx.assign(n, -1);
        mem.ly.assign(n, -1);
        mem.vx.assign(n, 0);
        mem.vy.assign(n, 0);
        mem.seen.assign(n, 0);
        mem.target_seat = -1;
    }
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        if (mem.seen[p.seat] && mem.tick >= 0 && e.tick == mem.tick + 2) {
            int dx = p.x - mem.lx[p.seat], dy = p.y - mem.ly[p.seat];
            if (std::abs(dx) <= 1 && std::abs(dy) <= 1 && (dx || dy)) {
                mem.vx[p.seat] = dx;
                mem.vy[p.seat] = dy;
            } else if (p.x != mem.lx[p.seat] || p.y != mem.ly[p.seat]) {
                mem.vx[p.seat] = mem.vy[p.seat] = 0;
            }
        }
        mem.lx[p.seat] = p.x;
        mem.ly[p.seat] = p.y;
        mem.seen[p.seat] = 1;
    }
    mem.tick = e.tick;

    if (!me.alive) return player::idle();
    if (me.stun > 1) return player::idle();

    std::vector<const Player*> enemies;
    for (const Player& p : e.players)
        if (p.alive && p.team != me.team) enemies.push_back(&p);

    // Read the shared compact board protocol. A message is fresh only for the decision after it was written.
    std::vector<TeamMsg> team_msgs;
    int team_focus = -1;
    if (g.board.max_value() > 0) {
        int expected_stamp = g.turn & 63;
        for (int s = 0; s < g.rules.team_size; ++s) {
            if (s == g.board.my_slot()) continue;
            int word = g.board.get(s);
            if (((word >> 18) & 63) != expected_stamp) continue;
            TeamMsg m;
            m.slot = s;
            int raw_target = word & 15;
            if (raw_target < n && e.players[raw_target].alive && e.players[raw_target].team != me.team)
                m.target = raw_target;
            m.x = (word >> 4) & 31;
            m.y = (word >> 9) & 31;
            m.kind = (word >> 14) & 7;
            m.rain_ready = (word >> 17) & 1;
            team_msgs.push_back(m);
            if (team_focus < 0 && m.target >= 0) team_focus = m.target;
        }
    }

    const Player* target = nullptr;
    int target_dist = INF;
    double target_metric = 1e100;
    for (const Player* p : enemies) {
        int d = cheb(me.x, me.y, p->x, p->y);
        // Prefer the team's called target, low health slightly, and nearby enemies strongly.
        double metric = d + p->hp * 0.10;
        if (p->seat == team_focus && d <= 9) metric -= 8.0;
        if (p->seat == mem.target_seat && d <= 12) metric -= 5.0;
        if (p->hp <= e.R.strike_damage) metric -= 4.0;
        if (!target || metric < target_metric) {
            target = p;
            target_metric = metric;
        }
    }
    if (target) target_dist = cheb(me.x, me.y, target->x, target->y);
    mem.target_seat = target ? target->seat : -1;

    const bool rain_ready_now = me.energy(WATER) >= e.R.rain_cost && me.cd <= 1 && me.stun <= 1;
    if (g.board.max_value() > 0) {
        int sx = target ? target->x : me.x, sy = target ? target->y : me.y;
        g.board.set(encode_signal(target ? target->seat : -1, sx, sy, me.hp <= 35 ? 7 : 0,
                                 rain_ready_now, g.turn));
    }

    if (std::getenv("BOT_DEBUG") && e.tick % 50 == 0) {
        std::cerr << "t=" << e.tick << " hp=" << me.hp << " pos=" << me.x << "," << me.y << " en";
        for (int i = 0; i < me.nslots; ++i) std::cerr << " " << el_name(me.slot_el[i]) << ":" << me.slot_en[i];
        std::cerr << " cd=" << me.cd << " ch=" << me.charge << " wet=" << me.wet << " root=" << me.root << "\n";
    }

    // ---- immediate survival -------------------------------------------------
    int cur_hazard = cellHazard(e, me.x, me.y, me.seat, 12);
    bool urgent_fire = e.cell(me.x, me.y).t == MAGMA || e.cell(me.x, me.y).burn > 0 || me.burning > 0;
    bool urgent_telegraph = false;
    bool incoming_strike = false;
    auto avoids_all_strikes = [&](int x, int y) {
        for (const Shot& s : e.shots) {
            if (s.skill != SK_STRIKE || s.t1 < e.tick || s.t1 - e.tick > e.R.bolt_delay + 2) continue;
            if (x == s.x && y == s.y) return false;
            if (potential_water_linked(e, s.x, s.y, x, y)) return false;
        }
        return true;
    };
    for (const Shot& s : e.shots) {
        if (s.skill == SK_STRIKE && s.t1 >= e.tick && s.t1 - e.tick <= e.R.bolt_delay + 2 &&
            (potential_water_linked(e, s.x, s.y, me.x, me.y) || (s.x == me.x && s.y == me.y))) {
            urgent_telegraph = true;
            incoming_strike = true;
        }
        if (s.t1 - e.tick > 3) continue;
        if (s.skill == SK_FIREBALL && s.x == me.x && s.y == me.y) urgent_telegraph = true;
        if (s.skill == SK_SPEAR && cheb(me.x, me.y, s.x, s.y) <= 1) urgent_telegraph = true;
    }
    auto beam_danger = [&](int x, int y) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == me.team || p.stun > 1 || p.cd > 1) continue;
            if (p.energy(WATER) < e.R.jet_cost && !(p.charging && p.charge >= e.R.spear_min)) continue;
            int dx = x - p.x, dy = y - p.y;
            if (dx && dy) continue;
            int dist = std::abs(dx) + std::abs(dy);
            if (dist <= 0 || dist > e.R.jet_range) continue;
            int d = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
            bool clear = true;
            for (int k = 1; k < dist; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (e.stops_beam(cx, cy)) { clear = false; break; }
            }
            if (clear) return true;
        }
        return false;
    };
    bool incoming_beam = beam_danger(me.x, me.y);

    bool ring_urgent = false;
    int my_layer = e.layer_of(me.x, me.y);
    int ring_in = e.ring_tick(my_layer) - e.tick;
    int ring_floor = -1;
    if (my_layer < e.last_ring_layer() && e.tick >= 70 && ring_in <= 140)
        ring_floor = std::min(e.last_ring_layer(), my_layer + 2);
    if (my_layer <= e.ring_layer)
        ring_floor = std::max(ring_floor, std::min(e.last_ring_layer(), e.ring_layer + 2));
    if (my_layer <= e.ring_layer + 1 && ring_in <= 16) ring_urgent = true;
    if (urgent_fire || urgent_telegraph || incoming_beam || ring_urgent || cur_hazard >= 70) {
        if (e.cell(me.x, me.y).t == MAGMA) {
            int escape_layer = std::min(e.last_ring_layer(), std::max(e.ring_layer + 1, my_layer + 1));
            int mstep = ring_step(e, me, escape_layer);
            if (mstep < 0)
                mstep = path_step(e, me, [&](int x, int y) {
                    return e.cell(x, y).t != MAGMA && e.layer_of(x, y) > e.ring_layer;
                }, nullptr, 460, true);
            if (mstep >= 0) return player::move(mstep);
        }
        if (incoming_beam) {
            int bstep = path_step(e, me, [&](int x, int y) {
                return !beam_danger(x, y) && cellHazard(e, x, y, me.seat, 8) < 100;
            });
            if (bstep >= 0) return player::move(bstep);
        }
        if (incoming_strike) {
            int sstep = path_step(e, me, [&](int x, int y) {
                return avoids_all_strikes(x, y) && cellHazard(e, x, y, me.seat, 8) < 90;
            });
            if (sstep >= 0) return player::move(sstep);
        }
        if (me.burning > 0) {
            int wstep = path_step(e, me, [&](int x, int y) { return e.is_water(x, y); });
            if (wstep >= 0) return player::move(wstep);
        }
        int d = neighbor_safe_move(e, me, ring_urgent);
        if (d >= 0) return player::move(d);
    }

    // If about to be pushed into a pit and can step away, do so before attacking.
    if (me.pit_safe <= 1 && target && target_dist <= 5) {
        for (int d = 0; d < 4; ++d) {
            int nx = me.x + DX[d], ny = me.y + DY[d];
            if (!e.inside(nx, ny) || e.cell(nx, ny).t != PIT) continue;
            // We are on the rim. A perpendicular/inward safe step is valuable if an enemy can shove.
            bool enemy_push_line = false;
            for (int dd = 0; dd < 4; ++dd) {
                int ox = me.x - DX[dd] * 2, oy = me.y - DY[dd] * 2;
                if (target && cheb(ox, oy, target->x, target->y) <= 1 &&
                    (target->energy(WATER) >= 2 || target->energy(WIND) >= 1))
                    enemy_push_line = true;
            }
            if (enemy_push_line && me.move_cd <= 1 && me.root <= 1) {
                int md = neighbor_safe_move(e, me, false);
                if (md >= 0 && !(me.x + DX[md] == nx && me.y + DY[md] == ny)) return player::move(md);
            }
        }
    }

    // ---- offensive options --------------------------------------------------
    Choice best;
    bool can_cast = me.cd <= 1;

    if (can_cast) {
        // Chain lightning: instant, long range, and excellent against wet targets.
        if (me.energy(BOLT) >= e.R.chain_cost) {
            for (const Player* p : enemies) {
                int d = cheb(me.x, me.y, p->x, p->y);
                if (d > e.R.chain_range) continue;
                if (same_water_team_risk(e, me, p->x, p->y)) continue;
                double expected = e.R.chain_damage;
                int jumps = extra_chain_targets(e, *p);
                bool jump_water_risk = false;
                for (const Player* q : enemies) {
                    if (q != p && cheb(p->x, p->y, q->x, q->y) <= e.R.chain_jump &&
                        same_water_team_risk(e, me, q->x, q->y)) {
                        jump_water_risk = true;
                        break;
                    }
                }
                if (jump_water_risk) continue;
                expected += jumps * 7;
                double shatter = p->root > 1 ? e.R.shatter_damage : 0;
                expected += shatter;
                WaterRisk wr = assess_water(e, me, p->x, p->y, e.R.chain_damage);
                if (wr.lethal_ally || wr.ally_cost > 55) continue;
                double score = 30 + jumps * 5 + (p->wet > 0 ? 7 : 0) + kill_bonus(*p, expected)
                               + shatter * 1.5 + wr.enemy_value * 0.35 - wr.ally_cost * 0.9;
                if (p->hp <= 12) score += 35;
                if (p->seat == team_focus) score += 7;
                consider(best, player::chain(p->seat), score, "chain");
            }
        }

        // Water jet and charged thunder jet: line skill, push, wet, and interrupt.
        if (me.energy(WATER) >= e.R.jet_cost) {
            for (int d = 0; d < 4; ++d) {
                int hit = -1;
                if (!enemy_on_line_first(e, me, d, e.R.jet_range, &hit)) continue;
                const Player& v = e.players[hit];
                int want = e.R.jet_push;
                PushEstimate pe = estimate_push(e, v, me.x, me.y, want);
                bool charged = me.charging && me.charge >= e.R.spear_min;
                int direct = e.R.jet_damage + pe.damage + (charged ? e.R.spear_damage(me.charge) : 0);
                double score = 10 + direct * 1.15 + pe.moved * 0.8 + (v.wet == 0 ? 3 : 0) + 4;
                if (pe.pit) score += 170;
                if (charged) score += 22 + (me.charge >= 4 ? 12 : 0);
                score += kill_bonus(v, direct + (pe.pit ? e.R.pit_damage : 0));
                consider(best, player::jet(d), score, charged ? "thunder_jet" : "jet");
            }
        }

        // Flame: hits everyone in a line and can spread through grass.
        if (me.energy(FIRE) >= e.R.flame_cost) {
            for (int d = 0; d < 4; ++d) {
                bool ally = false;
                int hits = 0;
                double potential = 0;
                for (int k = 1; k <= e.R.flame_range; ++k) {
                    int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
                    if (!e.inside(cx, cy)) break;
                    const Cell& c = e.cell(cx, cy);
                    if (e.stops_beam(cx, cy)) {
                        if (c.t == TOWER && c.burn == 0) potential += 3;
                        if (c.t == WOOD && c.burn == 0) potential += 1;
                        break;
                    }
                    int s = e.player_at(cx, cy);
                    if (s >= 0) {
                        const Player& v = e.players[s];
                        if (v.team == me.team) ally = true;
                        else {
                            hits++;
                            potential += 11 + (v.wet == 0 ? 12 : 0);
                            if (v.root > 1 || v.stun > 1) potential += 8;
                            if (v.seat == team_focus) potential += 4;
                            potential += kill_bonus(v, e.R.flame_damage * 2 + (v.wet == 0 ? 24 : 0)) * 0.65;
                        }
                    }
                    if (c.t == GRASS && c.burn == 0 && c.puddle == 0 && c.ice == 0) potential += 0.8;
                }
                if (!ally && hits > 0) consider(best, player::flame(d), 20 + potential + hits * 7, "flame");
            }
        }

        // Freeze: one power is enough for a wet target or a target already on water.
        if (me.energy(ICE) >= 1) {
            bool followup = me.energy(BOLT) >= e.R.chain_cost || me.charging ||
                            me.energy(FIRE) >= e.R.flame_cost || me.energy(WATER) >= e.R.jet_cost ||
                            me.energy(WIND) >= 1;
            for (const Player* p : enemies) {
                if (!followup && me.hp > 35) continue;
                if (cheb(me.x, me.y, p->x, p->y) > e.R.range[ICE]) continue;
                // Existing roots and freeze protection cannot be extended.
                if (p->root > 0 || p->root_safe > e.R.freeze_delay + 1) continue;
                bool on_water = e.is_water(p->x, p->y);
                bool freezable = e.icy_ground(e.cell(p->x, p->y).t) || e.cell(p->x, p->y).t == LAKE;
                bool can_escape = p->move_cd <= e.R.freeze_delay && p->stun <= e.R.freeze_delay;
                if (!on_water && !freezable && p->wet == 0) continue;
                if (!on_water && p->wet == 0 && can_escape) continue;
                int power = 1;
                int rooted = 1;
                // Spend extra ice only when the leading frozen water cells contain several enemies.
                if (on_water && me.energy(ICE) > 1) {
                    auto comp = e.water_component(p->x, p->y);
                    int nearby = 0;
                    for (const Player* q : enemies) {
                        int qi = e.idx(q->x, q->y);
                        if (std::find(comp.begin(), comp.end(), qi) != comp.end()) nearby++;
                    }
                    if (nearby >= 2) power = std::min({me.energy(ICE), 3, std::max(2, nearby)});
                    int limit = std::min(static_cast<int>(comp.size()), power * e.R.freeze_cells);
                    rooted = 0;
                    for (int k = 0; k < limit; ++k) {
                        int s = e.player_at(comp[static_cast<size_t>(k)] % e.w,
                                            comp[static_cast<size_t>(k)] / e.w);
                        if (s >= 0 && e.players[s].team != me.team) ++rooted;
                    }
                }
                if (freeze_endangers_ally(e, me, p->x, p->y, power)) {
                    if (power > 1 && !freeze_endangers_ally(e, me, p->x, p->y, 1)) power = 1;
                    else continue;
                }
                double score = 8 + rooted * 7 + (p->wet > 0 ? 10 : 0) + (can_escape ? -7 : 8);
                if (me.hp < 45 && cheb(me.x, me.y, p->x, p->y) <= 3) score += 12;
                if (me.energy(BOLT) >= e.R.chain_cost && cheb(me.x, me.y, p->x, p->y) <= e.R.chain_range) score += 5;
                if (p->seat == team_focus) score += 6;
                consider(best, player::freeze(p->x, p->y, power), score, "freeze");
            }
        }

        // Shatter window: a friendly pending freeze at due D lets a projectile arriving at or after D
        // deal the extra 12 damage. Do not waste the hit by landing before the freeze.
        for (const PendingFreeze& f : e.pending_freezes) {
            if (f.seat < 0 || f.seat >= n || e.players[f.seat].team != me.team) continue;
            int delta = f.due - e.tick;
            if (delta < 0 || delta > e.R.freeze_delay + 2) continue;
            int arrival = std::max(1, cheb(me.x, me.y, f.x, f.y));
            if (arrival > e.R.range[FIRE] || arrival < delta) continue;
            bool enemy_near = false, fixed = false, ally_near = false;
            for (const Player* p : enemies) {
                if (cheb(p->x, p->y, f.x, f.y) <= 1) {
                    enemy_near = true;
                    if (p->root > 0 || p->stun > 1 || p->move_cd > e.R.freeze_delay + 1) fixed = true;
                }
            }
            for (const Player& p : e.players)
                if (p.alive && p.team == me.team && cheb(p.x, p.y, f.x, f.y) <= 1) ally_near = true;
            if (!enemy_near || ally_near) continue;
            double timing = arrival == delta ? 14 : 0;
            double score = 43 + timing + (fixed ? 16 : 0) + (f.power >= 2 ? 4 : 0);
            if (me.energy(FIRE) >= e.R.cost[FIRE]) {
                consider(best, player::fireball(f.x, f.y), score + e.R.fire_hit_damage, "shatter_fire");
            }
            if (me.energy(WATER) >= e.R.cost[WATER]) {
                consider(best, player::waterball(f.x, f.y), score + e.R.water_hit_damage, "shatter_water");
            }
        }

        // Gust: value wall impact, pit kills, interrupts, and defense against shots.
        if (me.energy(WIND) >= 1) {
            int maxp = std::min(e.R.gust_max, me.energy(WIND));
            for (int power = 1; power <= maxp; ++power) {
                int r = e.R.gust_radius(power);
                double score = 3.0 + power * 0.25;
                bool any = false;
                double ally_cost = 0;
                bool ally_forbidden = false;
                for (const Player* p : enemies) {
                    int d = cheb(me.x, me.y, p->x, p->y);
                    if (d > r) continue;
                    any = true;
                    int want = r + 1 - d;
                    PushEstimate pe = estimate_push(e, *p, me.x, me.y, want);
                    int direct = pe.damage;
                    score += 7 + direct * 1.25 + pe.moved * 0.7;
                    if (pe.pit) score += 175;
                    score += kill_bonus(*p, direct + (pe.pit ? e.R.pit_damage : 0));
                    if (me.hp < 40 && d <= 2) score += 8;
                }
                for (const Player& p : e.players) {
                    if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
                    int ad = cheb(me.x, me.y, p.x, p.y);
                    if (ad > r) continue;
                    PushEstimate ape = estimate_push(e, p, me.x, me.y, r + 1 - ad);
                    if (ape.pit || ape.damage >= p.hp || (ape.damage > 0 && p.hp < 45)) {
                        ally_forbidden = true;
                    }
                    ally_cost += 18 + ape.damage * 2.0 + ape.moved * 1.5;
                }
                if (ally_forbidden) continue;
                score -= ally_cost;
                for (const Shot& s : e.shots) {
                    if (s.t1 - e.tick > 3) continue;
                    std::pair<int, int> bp = s.skill == SK_SPEAR ? s.at(std::max(0, s.pos)) : e.ball_at(s, e.tick);
                    int bx = bp.first, by = bp.second;
                    if (cheb(me.x, me.y, bx, by) <= r && power >= e.shot_weight(s)) score += 12;
                }
                if (any) consider(best, player::gust(power), score, "gust");
            }
        }

        // Directed projectile attacks. Aim at current position and recent-motion leads.
        if (target) {
            int td = target_dist;

            if (me.energy(BOLT) >= e.R.cost[BOLT] && td <= e.R.range[BOLT]) {
                bool water = e.is_water(target->x, target->y);
                if (water) {
                    WaterRisk wr = assess_water(e, me, target->x, target->y, e.R.zap_damage);
                    if (!wr.lethal_ally && wr.ally_cost <= 65 && wr.enemy_value > 0) {
                        double score = 22 + wr.enemy_value * 1.15 + kill_bonus(*target, e.R.zap_damage)
                                       - wr.ally_cost * 1.25;
                        if (target->seat == team_focus) score += 8;
                        consider(best, player::strike(target->x, target->y), score, "strike_water");
                    }
                }
                int delay = e.R.bolt_delay;
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    if (cheb(me.x, me.y, ax, ay) > e.R.range[BOLT]) continue;
                    if (same_water_team_risk(e, me, ax, ay)) continue;
                    bool lead = ax != target->x || ay != target->y;
                    bool moving = target->seat < static_cast<int>(mem.vx.size()) &&
                                  (mem.vx[target->seat] || mem.vy[target->seat]);
                    double chance;
                    if (immobilized_for(*target, delay + 1) > 0) chance = 1.0;
                    else if (lead) chance = moving ? 0.42 : 0.12;
                    else chance = moving ? 0.20 : 0.38;
                    if (target->move_cd > delay) chance = std::max(chance, 0.80);
                    if (target_dist <= 2) chance = std::max(chance, 0.70);
                    // A six-tick delayed bolt at a healthy, mobile target is usually wasted energy.
                    if (chance < 0.55 && target->hp > 15) continue;
                    double expected = e.R.strike_damage * chance;
                    double score = 8 + expected * 1.8 + (chance > 0.7 ? 12 : 0) + kill_bonus(*target, expected) * chance;
                    if (target->hp <= e.R.strike_damage && chance > 0.5) score += 25;
                    consider(best, player::strike(ax, ay), score, "strike");
                }
                // A tower hit can collapse onto nearby enemies.
                for (int y = 0; y < e.h; ++y) for (int x = 0; x < e.w; ++x) {
                    if (e.cell(x, y).t != TOWER || cheb(me.x, me.y, x, y) > e.R.range[BOLT]) continue;
                    for (const Player* p : enemies)
                        if (cheb(x, y, p->x, p->y) <= e.R.tower_fall + 1)
                            consider(best, player::strike(x, y), 12 + e.R.strike_damage * 0.35, "tower_strike");
                }
            }

            if (me.energy(FIRE) >= e.R.cost[FIRE] && td <= e.R.range[FIRE]) {
                int delay = std::max(1, td);
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    int flight = std::max(1, cheb(me.x, me.y, ax, ay));
                    if (flight > e.R.range[FIRE]) continue;
                    bool ally_center = false, ally_near = false;
                    for (const Player& q : e.players) {
                        if (!q.alive || q.team != me.team) continue;
                        if (q.x == ax && q.y == ay) ally_center = true;
                        else if (cheb(q.x, q.y, ax, ay) <= 1) ally_near = true;
                    }
                    if (ally_center) continue;
                    bool lead = ax != target->x || ay != target->y;
                    bool moving = target->seat < static_cast<int>(mem.vx.size()) &&
                                  (mem.vx[target->seat] || mem.vy[target->seat]);
                    double chance;
                    if (immobilized_for(*target, flight + 1) > 0) chance = 1.0;
                    else if (lead) chance = moving ? 0.52 : 0.14;
                    else chance = moving ? 0.24 : 0.46;
                    if (target->move_cd > delay) chance = std::max(chance, 0.82);
                    if (target_dist <= 2) chance = std::max(chance, 0.72);
                    if (chance < 0.34 && target->hp > 12) continue;
                    double shatter = target->root > flight + 1 ? e.R.shatter_damage : 0;
                    double expected = e.R.fire_hit_damage * chance + shatter;
                    double score = 7 + expected * 2.0 + (target->wet == 0 ? 4 * chance : 0);
                    score += kill_bonus(*target, expected) * chance + shatter * 1.3;
                    if (ally_near) score -= 14;
                    if (target->seat == team_focus) score += 5;
                    if (e.cell(ax, ay).t == GRASS) score += 1.5;
                    consider(best, player::fireball(ax, ay), score, "fireball");
                }
            }

            if (me.energy(WATER) >= e.R.cost[WATER] && td <= e.R.range[WATER]) {
                // Water ball is useful even on a near miss because it creates a puddle and wets an area.
                for (auto [ax, ay] : aim_points(e, me, *target, std::max(1, td))) {
                    if (cheb(me.x, me.y, ax, ay) > e.R.range[WATER]) continue;
                    int area_enemies = 0, allies = 0;
                    for (const Player* p : enemies)
                        if (cheb(ax, ay, p->x, p->y) <= 1) area_enemies++;
                    bool ally_center = false, ally_danger = false;
                    for (const Player& p : e.players) {
                        if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
                        if (cheb(ax, ay, p.x, p.y) > 1) continue;
                        ++allies;
                        if (p.x == ax && p.y == ay) ally_center = true;
                        for (int dd = 0; dd < 4; ++dd) {
                            int nx = p.x + DX[dd], ny = p.y + DY[dd];
                            if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && p.pit_safe <= 1) ally_danger = true;
                        }
                        if (p.hp <= 12) ally_danger = true;
                    }
                    if (ally_center || ally_danger) continue;
                    bool self_splash = cheb(ax, ay, me.x, me.y) <= 1;
                    double shatter = target->root > std::max(1, cheb(me.x, me.y, ax, ay)) + 1
                                         ? e.R.shatter_damage : 0;
                    double score = 4 + area_enemies * 5 - allies * 18 - (self_splash ? 24 : 0)
                                   + shatter * 1.5;
                    if (self_splash) {
                        for (const Player* p : enemies)
                            if (p->energy(BOLT) >= e.R.cost[BOLT]) score -= 8;
                    }
                    if (area_enemies >= 2) score += 8;
                    if (me.find_slot(BOLT) >= 0 || me.find_slot(ICE) >= 0) score += 4;
                    if (target->seat == team_focus) score += 5;
                    if (e.cell(ax, ay).burn > 0) score += 5;
                    consider(best, player::waterball(ax, ay), score, "waterball");
                }
            }

            if (me.energy(WATER) >= e.R.rain_cost && td <= e.R.rain_range && enemies.size() >= 2) {
                int clustered = 0;
                for (const Player* p : enemies)
                    if (cheb(target->x, target->y, p->x, p->y) <= 2) clustered++;
                if (clustered >= 2)
                    consider(best, player::rain(target->x, target->y), 8 + clustered * 6, "rain");
            }

            if (me.energy(WIND) >= e.R.cost[WIND] && td <= e.R.range[WIND]) {
                for (const Player* p : enemies) {
                    int d = cheb(me.x, me.y, p->x, p->y);
                    if (d > e.R.range[WIND]) continue;
                    int tx = p->x, ty = p->y;
                    if (!e.passable(tx, ty)) continue;
                    bool self_risk = cheb(me.x, me.y, tx, ty) <= 1;
                    bool ally_risk = false;
                    for (const Player& q : e.players)
                        if (q.alive && q.team == me.team && q.seat != me.seat && cheb(q.x, q.y, tx, ty) <= 1)
                            ally_risk = true;
                    if (self_risk || ally_risk) continue;
                    int kind_damage = e.cell(tx, ty).burn > 0 || e.cell(tx, ty).t == MAGMA ? e.R.tornado_fire_damage
                                      : e.is_water(tx, ty) ? e.R.tornado_damage : e.R.tornado_damage;
                    double score = 20 + kind_damage + (p->hp <= kind_damage ? 40 : 0);
                    if (p->seat == team_focus) score += 6;
                    for (int dd = 0; dd < 4; ++dd) {
                        int nx = tx + DX[dd], ny = ty + DY[dd];
                        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) score += 25;
                    }
                    consider(best, player::tornado(tx, ty), score, "tornado");
                }
            }
        }

        // Backup rain for a teammate's called strike. 千问 (slot 1) is primary when able; otherwise
        // our cloud started now lands on the same tick as a strike with four ticks remaining.
        if (me.energy(WATER) >= e.R.rain_cost) {
            for (const TeamMsg& m : team_msgs) {
                if (m.kind != 2 || !e.inside(m.x, m.y)) continue;
                const Shot* called = nullptr;
                for (const Shot& s : e.shots)
                    if (s.skill == SK_STRIKE && s.owner == m.slot && s.x == m.x && s.y == m.y &&
                        s.t1 >= e.tick) { called = &s; break; }
                if (!called || called->t1 - e.tick > e.R.bolt_delay) continue;
                bool already_raining = false;
                for (const Rain& r : e.rains)
                    if (r.t0 <= called->t1 && cheb(r.x, r.y, m.x, m.y) <= e.R.rain_radius)
                        already_raining = true;
                if (already_raining) continue;
                bool primary_can = false;
                if (g.rules.team_size > 1) {
                    int qs = me.team * g.rules.team_size + 1;
                    if (qs >= 0 && qs < n) {
                        const Player& q = e.players[qs];
                        primary_can = q.alive && q.stun <= 1 && q.cd <= 1 &&
                                      q.energy(WATER) >= e.R.rain_cost &&
                                      cheb(q.x, q.y, m.x, m.y) <= e.R.rain_range;
                    }
                }
                if (primary_can) continue;
                bool ally_near = false, enemy_near = false;
                for (const Player& p : e.players) {
                    if (!p.alive) continue;
                    int pd = cheb(p.x, p.y, m.x, m.y);
                    if (p.team == me.team && pd <= e.R.rain_radius) ally_near = true;
                    if (p.team != me.team && pd <= e.R.rain_radius + 1) enemy_near = true;
                    if (p.team == me.team && e.is_water(p.x, p.y) && pd <= 4) ally_near = true;
                }
                if (ally_near || !enemy_near) continue;
                double score = 34 + called->t1 * 0.02;
                consider(best, player::rain(m.x, m.y), score, "backup_rain");
            }
        }

        // Spear release while already charged. Only throw at a plausible line target.
        if (me.charging && me.charge >= e.R.spear_min && me.energy(BOLT) >= 0 && target) {
            int range = e.R.spear_range(me.charge);
            if (target_dist <= range) {
                int dmg = e.R.spear_damage(me.charge);
                int delay = std::max(1, (target_dist + e.R.spear_speed(me.charge) - 1) / e.R.spear_speed(me.charge));
                double chance = std::max(immobilized_for(*target, delay + 1), delay <= 1 ? 0.72 : 0.48);
                double score = 8 + dmg * chance + (target->wet > 0 ? 6 : 0) + kill_bonus(*target, dmg) * chance;
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    if (cheb(me.x, me.y, ax, ay) <= range && !(ax == me.x && ay == me.y) &&
                        !same_water_team_risk(e, me, ax, ay))
                        consider(best, player::spear(ax, ay), score, "spear");
                }
            }
        }

        // Defensive ice shield against a nearby line threat.
        if (me.energy(ICE) >= e.R.cost[ICE] && me.hp < 95) {
            for (int d = 0; d < 4; ++d) {
                if (e.shield_cells(me.x, me.y, d).empty()) continue;
                int threat = 0;
                for (const Player* p : enemies) {
                    if (cheb(me.x, me.y, p->x, p->y) > e.R.jet_range) continue;
                    int pd = e.face_towards(me.x, me.y, p->x, p->y);
                    if (pd == d) threat++;
                }
                if (threat) consider(best, player::shield(d), 14 + threat * 8, "shield");
            }
        }
    }

    // Existing tornado: extend and steer during downtime, not instead of a high-value cast.
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != me.seat || me.energy(WIND) < e.R.steer_cost) continue;
        if (t.end - e.tick > 32 && t.heading >= 0) continue;
        const Player* vt = target;
        if (!vt) break;
        int d = e.face_towards(t.x, t.y, vt->x, vt->y);
        if (t.heading == d && t.end - e.tick > 20) continue;
        double score = best.score > 25 ? best.score - 4 : 11;
        consider(best, player::steer(d), score, "steer");
        break;
    }

    // Charging does not wait for the shared cast cooldown. Use downtime (including CD ticks) to
    // build a spear, but cancel for immediate pressure or danger.
    if (!me.charging && me.energy(BOLT) >= 2 && target && target_dist >= 3 && target_dist <= 10 &&
        me.hp > 35 && cur_hazard < 45 && me.chan_el < 0) {
        bool jet_range = can_cast && target_dist <= e.R.jet_range && me.energy(WATER) >= e.R.jet_cost;
        if (jet_range && best.score < 31)
            consider(best, player::charge(), 31, "charge_jet");
        else if (!jet_range && target_dist > e.R.jet_range && best.score < 16)
            consider(best, player::charge(), 17, "charge_spear");
    }
    if (me.charging && target) {
        bool pressure = target_dist <= 2 || me.hp < 30 || cur_hazard >= 60;
        int future_range = e.R.spear_range(std::max(e.R.spear_min, me.charge + 2));
        if (!pressure && target_dist <= future_range && me.hp > 30 && cur_hazard < 55)
            consider(best, player::charge(), 15 + me.charge * 1.4, "charge_keep");
        if (target_dist <= 2 || (me.hp <= 55 && target_dist <= 5)) {
            int d = neighbor_safe_move(e, me, false);
            if (d >= 0) consider(best, player::move(d), 36, "cancel_charge_escape");
        }
    }

    // ---- movement / resource / orb options ---------------------------------
    {
        // Orb is the only healing source; contest it when reasonably close or hurt.
        int ox = e.orb_x(), oy = e.orb_y();
        bool orb_soon = e.orb_here || (e.orb_next >= e.tick && e.orb_next <= e.tick + 18);
        int orb_d = cheb(me.x, me.y, ox, oy);
        bool central_claimed = false;
        for (const TeamMsg& m : team_msgs)
            if (m.kind == 5 && cheb(m.x, m.y, ox, oy) <= 1) central_claimed = true;
        if (orb_soon && (me.hp < 155 || orb_d <= 6) && e.cell(ox, oy).wall == 0 &&
            !(central_claimed && me.hp >= 75)) {
            if (me.x == ox && me.y == oy && e.orb_next == e.tick) return player::idle();
            int step = path_step(e, me, [&](int x, int y) { return x == ox && y == oy; });
            if (step >= 0) {
                double score = (me.hp < 90 ? 28 : 17) + std::max(0, 8 - orb_d);
                if (target && target_dist <= 3) score -= 8;
                consider(best, player::move(step), score, "orb");
            }
        }

        // Twin side orbs refill existing elements (not HP). Use one when ammunition is actually low.
        int orb_need = 0;
        for (int i = 0; i < me.nslots; ++i)
            orb_need += std::max(0, draw_goal(me.slot_el[i]) - me.slot_en[i]);
        if (orb_need >= 5) {
            for (const SideOrb& so : e.side_orbs) {
                if (so.next_tick < 0) continue;
                bool soon = so.here || (so.next_tick >= e.tick && so.next_tick <= e.tick + 18);
                int sd = cheb(me.x, me.y, so.x, so.y);
                if (!soon || sd > 10 || e.cell(so.x, so.y).wall > 0) continue;
                bool claimed = false;
                for (const TeamMsg& m : team_msgs)
                    if (m.kind == 5 && cheb(m.x, m.y, so.x, so.y) <= 1) claimed = true;
                if (claimed) continue;
                int step = path_step(e, me, [&](int x, int y) { return x == so.x && y == so.y; });
                if (step >= 0)
                    consider(best, player::move(step), 13 + std::min(12, orb_need) + std::max(0, 6 - sd),
                             "side_orb");
            }
        }

        // Ring safety takes precedence over ordinary chasing. Start moving before the next two
        // layers close, and keep the centre as the final fallback even while somebody stands on it.
        if (ring_floor > my_layer) {
            int need = ring_floor;
            int step = ring_step(e, me, need);
            if (step < 0) {
                step = path_step(e, me, [&](int x, int y) {
                    return e.layer_of(x, y) >= need && cellHazard(e, x, y, me.seat, 20) < 50;
                }, nullptr, 460, true);
            }
            if (step >= 0) {
                double urgency = std::max(0, 120 - ring_in) * 0.55;
                double score = 30 + urgency + (ring_urgent ? 45 : 0);
                consider(best, player::move(step), score, "ring");
                if (ring_in <= 110) return player::move(step);
            }
        }

        // Low health: disengage earlier when several enemies are nearby.
        int near_enemies = 0;
        for (const Player* p : enemies)
            if (cheb(me.x, me.y, p->x, p->y) <= 7) ++near_enemies;
        int retreat_hp = near_enemies >= 2 ? 52 : near_enemies == 1 ? 34 : 24;
        if (me.hp <= retreat_hp && target && target_dist <= 9) {
            int step = path_step(e, me, [&](int x, int y) {
                return cheb(x, y, target->x, target->y) >= 8 && cellHazard(e, x, y, me.seat, 20) < 45;
            });
            if (step >= 0)
                consider(best, player::move(step), 22 + (retreat_hp - me.hp) * 0.22, "retreat");
        }

        // Draw an existing element if standing at a source and below a useful amount.
        int refill = me.chan_el >= 0 ? -1 : low_element_to_refill(e, me);
        bool damage_ammo = me.energy(BOLT) >= e.R.cost[BOLT] || me.energy(FIRE) >= e.R.flame_cost ||
                           me.energy(WATER) >= e.R.jet_cost || me.energy(WIND) >= 1;
        double supply_boost = damage_ammo ? 0 : 12;
        int minimum_ammo = refill < 0 ? 0
                            : refill == FIRE ? e.R.flame_cost
                            : refill == WATER ? e.R.jet_cost : e.R.cost[refill];
        if (refill >= 0 && source_reachable_near(e, me, refill) && cur_hazard < 60 &&
            !(target && target_dist <= 4 && me.hp < 70) &&
            (!damage_ammo || target_dist > 5 || e.tick < 24 || me.energy(refill) < minimum_ammo)) {
            consider(best, player::draw(refill), 16 + (target_dist > 5 ? 3 : 0) + supply_boost, "draw");
        }

        // Missing elements are a long-term investment, never a reason to leave an even fight with
        // usable initial ammunition. After emptying all attack slots, resupply becomes urgent.
        bool urgent_supply = !damage_ammo;
        int tactical_el = -1;
        if (!urgent_supply && me.chan_el < 0 && me.hp > 35 && (target == nullptr || target_dist >= 4)) {
            int last_el = me.nslots > 0 ? me.slot_el[me.nslots - 1] : -1;
            bool can_replace = me.nslots < e.R.slot_cap || last_el == ICE;
            if (can_replace && me.find_slot(BOLT) < 0) {
                int sd = nearest_source_dist(e, BOLT, me.x, me.y);
                if (sd <= 8) tactical_el = BOLT;
            }
            if (tactical_el < 0 && can_replace && me.find_slot(WIND) < 0) {
                int sd = nearest_source_dist(e, WIND, me.x, me.y);
                if (sd <= 8) tactical_el = WIND;
            }
        }
        int want_el = tactical_el >= 0 ? tactical_el
                      : (me.chan_el < 0 && me.hp > 15 && (urgent_supply || me.nslots < e.R.slot_cap))
                          ? desired_element(e, me) : -1;
        if (want_el >= 0 && !urgent_supply && tactical_el < 0 && !e.source_near(want_el, me.x, me.y))
            want_el = -1;
        if (want_el >= 0 && (!urgent_supply || tactical_el >= 0 || target == nullptr ||
                            target_dist > 2 || me.hp > 35)) {
            if (e.source_near(want_el, me.x, me.y) && me.energy(want_el) < e.R.energy_cap)
                consider(best, player::draw(want_el),
                         tactical_el >= 0 ? 23 : (urgent_supply ? 15 + supply_boost : 19), "new_element");
            else if (urgent_supply || tactical_el >= 0) {
                int step = path_step(e, me, [&](int x, int y) { return e.source_near(want_el, x, y); });
                if (step >= 0)
                    consider(best, player::move(step),
                             tactical_el >= 0 ? 17 : 14 + supply_boost, "seek_element");
            }
        }
        if (want_el < 0 && refill >= 0 && (!damage_ammo || me.hp <= 25)) {
            int step = path_step(e, me, [&](int x, int y) { return e.source_near(refill, x, y); });
            if (step >= 0) {
                double score = 12 + supply_boost + (target_dist > 7 ? 4 : 0) + (me.hp <= 35 ? 5 : 0);
                consider(best, player::move(step), score, "refill");
            }
        }

        // Chase / maintain a useful casting distance.
        if (target) {
            int preferred = 4;
            if (me.energy(BOLT) >= e.R.chain_cost) preferred = e.R.chain_range;
            else if (me.energy(WIND) >= 1) preferred = 3;
            else if (me.energy(WATER) >= e.R.jet_cost) preferred = 4;
            else if (me.energy(FIRE) >= e.R.flame_cost) preferred = 3;
            else if (me.energy(BOLT) >= e.R.cost[BOLT] || me.energy(FIRE) >= e.R.cost[FIRE] ||
                     me.energy(WATER) >= e.R.cost[WATER]) preferred = 4;
            int step = path_step(e, me, [&](int x, int y) {
                int d = cheb(x, y, target->x, target->y);
                if (d > preferred + 1) return false;
                if (ring_floor > 0 && e.layer_of(x, y) < ring_floor) return false;
                if (cellHazard(e, x, y, me.seat, 15) > 55) return false;
                // Prefer a beam line when our best available attack is directional.
                bool only_jet_left = me.energy(BOLT) < e.R.cost[BOLT] &&
                                     me.energy(FIRE) < e.R.cost[FIRE] && me.energy(WATER) >= e.R.jet_cost;
                if ((only_jet_left || target->root > 0) && me.energy(WATER) >= e.R.jet_cost && d <= e.R.jet_range) {
                    bool lined = false;
                    for (int dd = 0; dd < 4 && !lined; ++dd) {
                        for (int k = 1; k <= e.R.jet_range; ++k) {
                            int cx = x + DX[dd] * k, cy = y + DY[dd] * k;
                            if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                            if (cx == target->x && cy == target->y) { lined = true; break; }
                        }
                    }
                    return lined;
                }
                return d <= std::min(preferred + 1, 6);
            });
            if (step < 0 && ring_floor <= 0) {
                step = path_step(e, me, [&](int x, int y) {
                    return cheb(x, y, target->x, target->y) <= std::max(6, preferred + 2);
                });
            }
            if (step >= 0) {
                double score = 9 + strategic_move_score(e, me, *target, target_dist);
                if (target_dist > 8) score += 4;
                consider(best, player::move(step), score, "chase");
            }
        }

        // If no goal path was found, take the safest neighbouring step rather than standing in danger.
        if (best.score < 5 && me.move_cd <= 1 && me.root <= 1) {
            int d = neighbor_safe_move(e, me, ring_urgent);
            if (d >= 0 && cellHazard(e, me.x + DX[d], me.y + DY[d], me.seat) < cur_hazard + 10)
                consider(best, player::move(d), 6, "safe_step");
        }
    }

    // Under pressure, stop being a stationary mana fountain: queue a sidestep even when the
    // movement cooldown has not expired yet. The intent persists and executes when it reaches 0.
    if (me.chan_el >= 0 && (me.hp <= 70 || (target && target_dist <= 5) || cur_hazard >= 40) &&
        (best.tag == "idle" || best.tag == "draw" || best.tag == "new_element")) {
        int d = neighbor_safe_move(e, me, ring_urgent);
        if (d >= 0) consider(best, player::move(d), 40, "break_draw");
    }

    // A draw channel takes several ticks to pay off. Do not cancel it for chasing or pacing; only a
    // real cast, orb/ring emergency, or retreat is worth breaking it for.
    if (me.chan_el >= 0 && e.source_near(me.chan_el, me.x, me.y) && cur_hazard < 40 &&
        me.energy(me.chan_el) < draw_goal(me.chan_el) && me.hp > 70 &&
        (target == nullptr || target_dist > 5)) {
        bool casting = best.act.find("cast") != nullptr;
        bool important_move = best.tag == "orb" || best.tag == "ring" || best.tag == "retreat" ||
                              best.tag == "seek_element" || best.tag == "safe_step";
        if (!casting && !important_move) return player::idle();
    }
    // If currently drawing and nothing urgent was chosen, continue the channel explicitly (idle also works).
    if (me.chan_el >= 0 && best.tag == "idle" && cur_hazard < 60) return player::idle();

    if (g.board.max_value() > 0) {
        int kind = 0;
        int sx = target ? target->x : me.x, sy = target ? target->y : me.y;
        if (best.tag == "freeze") kind = 4;
        else if (best.tag == "strike" || best.tag == "strike_water" || best.tag == "tower_strike") kind = 2;
        else if (best.tag == "rain" || best.tag == "backup_rain") kind = 3;
        else if (best.tag == "orb" || best.tag == "side_orb") kind = 5;
        else if (best.tag == "gust") kind = 1;
        else if (best.tag == "retreat") kind = 6;
        if (const Value* xv = best.act.find("x")) if (xv->is_number()) sx = static_cast<int>(xv->num_val);
        if (const Value* yv = best.act.find("y")) if (yv->is_number()) sy = static_cast<int>(yv->num_val);
        if (best.tag == "retreat") {
            std::string md = best.act.get_string("move");
            int d = md.empty() ? -1 : dir_from(md);
            if (d >= 0) { sx = me.x + DX[d]; sy = me.y + DY[d]; }
        }
        if (kind == 0 && me.hp <= 35) kind = 7;
        g.board.set(encode_signal(target ? target->seat : -1, sx, sy, kind, rain_ready_now, g.turn));
    }

    if (std::getenv("BOT_DEBUG") && e.tick % 20 == 0)
        std::cerr << "  -> " << best.tag << " score " << best.score << "\n";
    return best.act;
}

namespace alt {
// Element arena bot: safe navigation, source management, and explicit elemental combos.


using namespace elem;

namespace {

constexpr int INF = 1000000000;

// Water plus ice that may melt before a delayed lightning spell lands.
bool potential_water_linked(const Engine& e, int tx, int ty, int x, int y) {
    if (!e.inside(tx, ty) || !e.inside(x, y)) return false;
    auto wetlike = [&](int cx, int cy) {
        if (!e.inside(cx, cy)) return false;
        const Cell& c = e.cell(cx, cy);
        return e.is_water(cx, cy) || c.ice > 0;
    };
    if (!wetlike(tx, ty) || !wetlike(x, y)) return false;
    std::vector<char> seen(e.cells.size(), 0);
    std::vector<int> q{e.idx(tx, ty)};
    seen[e.idx(tx, ty)] = 1;
    for (size_t h = 0; h < q.size(); ++h) {
        int i = q[h], cx = i % e.w, cy = i / e.w;
        if (cx == x && cy == y) return true;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!wetlike(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (seen[ni]) continue;
            seen[ni] = 1;
            q.push_back(ni);
        }
    }
    return false;
}

struct Mem {
    int tick = -100;
    int me = -1;
    int target_seat = -1;
    int move_dir = -1, move_since = -100;
    std::vector<int> lx, ly, vx, vy, seen;
};
Mem mem;

struct EnemyInfo {
    int seat;
    int dist;
    int hp;
    bool ally_water;
};

// True if pushing a victim from (vx, vy) would drop it into a pit. The victim itself is ignored
// for occupancy so this also works while scoring a possible destination cell.
bool push_would_fall(const Engine& e, int vx, int vy, int pit_safe, int ax, int ay, int want,
                     int ignore_seat) {
    if (pit_safe > 0) return false;
    int x = vx, y = vy;
    int sx = vx > ax ? 1 : vx < ax ? -1 : 0;
    int sy = vy > ay ? 1 : vy < ay ? -1 : 0;
    for (int k = 0; k < want; ++k) {
        int nx = x + sx, ny = y + sy;
        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) return true;
        if (!e.passable(nx, ny)) return false;
        int occ = e.player_at(nx, ny);
        if (occ >= 0 && occ != ignore_seat) return false;
        x = nx;
        y = ny;
    }
    return false;
}

double cellHazard(const Engine& e, int x, int y, int me_seat, int look = 18) {
    if (!e.inside(x, y)) return 1e9;
    const Cell& c = e.cell(x, y);
    if (!e.passable(x, y)) return 1e9;
    double h = 0;
    if (c.t == MAGMA) h += 180;
    if (c.burn > 0) h += 28 + std::min(20, c.burn);

    // The ring is lethal if we remain on a layer about to become magma.
    int layer = e.layer_of(x, y);
    if (layer <= e.ring_layer && e.tick >= e.ring_tick(layer) - 2) h += 160;
    int rt = e.ring_tick(layer);
    if (rt >= e.tick && rt <= e.tick + look) h += 70.0 * (1.0 - double(rt - e.tick) / (look + 1)) + 15;

    int threat_bolt = 0;
    for (const Player& p : e.players) {
        if (!p.alive || p.team == e.players[me_seat].team) continue;
        if (p.energy(BOLT) >= e.R.cost[BOLT] && cheb(p.x, p.y, x, y) <= e.R.range[BOLT] + 3) threat_bolt++;
    }
    if (e.is_water(x, y)) {
        // Prefer a bank when lightning is available, but do not treat every puddle as an
        // automatic emergency: perpetual retreat also means zero damage and lost fights.
        h += 6.0 + 12.0 * threat_bolt;
    }

    // A pit edge is instantly lethal if a ready gust or jet can shove us in. Price the exact
    // push direction and distance instead of applying a vague "near pit" penalty.
    bool pit_near = false;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            int nx = x + dx, ny = y + dy;
            if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) pit_near = true;
        }
    if (pit_near && e.players[me_seat].pit_safe <= 1) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == e.players[me_seat].team) continue;
            int d = cheb(p.x, p.y, x, y);
            bool ready = p.cd <= 1 && p.stun <= 1;
            if (p.energy(WIND) >= 1 && d <= 6) {
                if (ready) {
                    int maxp = std::min(e.R.gust_max, p.energy(WIND));
                    for (int power = 1; power <= maxp; ++power) {
                        int r = e.R.gust_radius(power);
                        if (d <= r && push_would_fall(e, x, y, e.players[me_seat].pit_safe,
                                                      p.x, p.y, r + 1 - d, me_seat)) {
                            h += 240;
                            break;
                        }
                    }
                } else {
                    h += 12;
                }
            }
            if (ready && p.energy(WATER) >= e.R.jet_cost && d <= e.R.jet_range &&
                (p.x == x || p.y == y)) {
                int dir = e.face_towards(p.x, p.y, x, y);
                bool clear = true;
                for (int k = 1; k < d; ++k) {
                    int cx = p.x + DX[dir] * k, cy = p.y + DY[dir] * k;
                    if (e.stops_beam(cx, cy)) { clear = false; break; }
                }
                if (clear && push_would_fall(e, x, y, e.players[me_seat].pit_safe,
                                             p.x, p.y, e.R.jet_push, me_seat))
                    h += 190;
            }
        }
    }

    // Telegraphs and existing area effects.
    for (const Shot& s : e.shots) {
        if (!e.players[s.owner].alive) continue;
        bool own_shot = s.owner == me_seat;
        if (e.players[s.owner].team == e.players[me_seat].team && !own_shot) continue;
        int in = std::max(0, s.t1 - e.tick);
        if (in > look + 4) continue;
        if (own_shot && s.skill != SK_STRIKE && s.skill != SK_FIREBALL) continue;
        if (s.skill == SK_STRIKE) {
            bool water_hit = potential_water_linked(e, s.x, s.y, x, y);
            if (x == s.x && y == s.y) h += 150;
            else if (water_hit) h += own_shot ? 220 : 85;
        } else if (s.skill == SK_FIREBALL) {
            if (cheb(x, y, s.x, s.y) == 0) h += 90;
            else if (cheb(x, y, s.x, s.y) <= 1) h += 8;
        } else if (s.skill == SK_SPEAR) {
            if (cheb(x, y, s.x, s.y) <= 1 && in <= 5) h += 35;
        }
    }
    for (const Tornado& t : e.tornadoes) {
        bool own_nado = t.owner == me_seat;
        if (e.players[t.owner].team == e.players[me_seat].team && !own_nado) continue;
        int d = cheb(x, y, t.x, t.y);
        if (d <= 1) h += own_nado ? 18 : 35;
        else if (d <= 3) h += 7;
    }
    for (const Rain& r : e.rains) {
        if (e.players[r.owner].team != e.players[me_seat].team && cheb(x, y, r.x, r.y) <= e.R.rain_radius)
            h += 2;
    }
    return h;
}

// Dijkstra/BFS hybrid: every step costs one plus local danger. Returns first direction, or -1.
template <class Goal>
int path_step(const Engine& e, const Player& me, Goal goal, double* goal_dist = nullptr, int max_expand = 460,
              bool allow_occupied = false) {
    const int n = e.w * e.h;
    std::vector<double> dist(n, 1e100);
    std::vector<int> first(n, -1);
    std::vector<char> occupied(n, 0);
    for (const Player& p : e.players)
        if (p.alive && p.seat != me.seat) occupied[e.idx(p.x, p.y)] = 1;

    using Q = std::pair<double, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<Q>> pq;
    int start = e.idx(me.x, me.y);
    if (goal(me.x, me.y)) {
        if (goal_dist) *goal_dist = 0;
        return -1;  // already at the goal; do not pace between equivalent goal cells
    }
    dist[start] = 0;
    pq.push({0, start});
    int expanded = 0;
    while (!pq.empty() && expanded++ < max_expand) {
        auto [d, i] = pq.top();
        pq.pop();
        if (d > dist[i] + 1e-9) continue;
        int x = i % e.w, y = i / e.w;
        if (i != start && goal(x, y)) {
            if (goal_dist) *goal_dist = d;
            return first[i];
        }
        for (int dir = 0; dir < 4; ++dir) {
            int nx = x + DX[dir], ny = y + DY[dir];
            if (!e.inside(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (occupied[ni] && !allow_occupied) continue;
            if (!e.passable(nx, ny)) continue;
            if (e.cell(nx, ny).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
            double hazard = cellHazard(e, nx, ny, me.seat);
            if (hazard >= 1e8) continue;
            double step = occupied[ni] ? 8.0 : 1.0;
            if (i == start && mem.move_dir >= 0 && dir == (mem.move_dir + 2) % 4 &&
                e.tick - mem.move_since <= 8)
                step += 7.5;  // do not pace back and forth every time a path is recomputed
            if (e.is_water(nx, ny)) step += 0.8;
            if (e.cell(nx, ny).burn > 0 || e.cell(nx, ny).t == MAGMA) step += 12;
            step += std::min(30.0, hazard * 0.10);
            double nd = d + step;
            if (nd < dist[ni]) {
                dist[ni] = nd;
                first[ni] = i == start ? dir : first[i];
                pq.push({nd, ni});
            }
        }
    }
    return -1;
}

// Static shortest route to a deeper ring layer. Temporary threats are deliberately ignored here:
// repeatedly swapping between two detours is itself fatal when the ring closes.
int ring_step(const Engine& e, const Player& me, int need_layer) {
    const int n = e.w * e.h;
    std::vector<int> first(n, -2);
    std::vector<int> q;
    int start = e.idx(me.x, me.y);
    first[start] = -1;
    q.push_back(start);
    for (size_t head = 0; head < q.size(); ++head) {
        int i = q[head], x = i % e.w, y = i / e.w;
        if (i != start && e.layer_of(x, y) >= need_layer) return first[i];
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            if (e.cell(nx, ny).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
            int ni = e.idx(nx, ny);
            if (first[ni] != -2) continue;
            first[ni] = i == start ? d : first[i];
            q.push_back(ni);
        }
    }
    return -1;
}

int neighbor_safe_move(const Engine& e, const Player& me, bool toward_center = false) {
    int best = -1;
    double best_score = 1e100;
    for (int d = 0; d < 4; ++d) {
        int x = me.x + DX[d], y = me.y + DY[d];
        if (!e.inside(x, y) || !e.passable(x, y) || e.player_at(x, y) >= 0) continue;
        if (e.cell(x, y).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
        double h = cellHazard(e, x, y, me.seat, 10);
        if (mem.move_dir >= 0 && d == (mem.move_dir + 2) % 4 && e.tick - mem.move_since <= 8)
            h += 18;
        h += cheb(x, y, e.w / 2, e.h / 2) * (toward_center ? 0.7 : 0.08);
        if (h < best_score) {
            best_score = h;
            best = d;
        }
    }
    return best;
}

std::vector<int> beam_players(const Engine& e, int x, int y, int d, int range) {
    std::vector<int> out;
    for (int k = 1; k <= range; ++k) {
        int cx = x + DX[d] * k, cy = y + DY[d] * k;
        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
        int s = e.player_at(cx, cy);
        if (s >= 0) out.push_back(s);
    }
    return out;
}

bool enemy_on_line_first(const Engine& e, const Player& me, int d, int range, int* hit_seat = nullptr) {
    for (int k = 1; k <= range; ++k) {
        int cx = me.x + DX[d] * k, cy = me.y + DY[d] * k;
        if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) return false;
        int s = e.player_at(cx, cy);
        if (s >= 0) {
            if (e.players[s].team == me.team) return false;
            if (hit_seat) *hit_seat = s;
            return true;
        }
    }
    return false;
}

struct PushEstimate {
    int damage = 0;
    bool pit = false;
    int moved = 0;
};

PushEstimate estimate_push(const Engine& e, const Player& v, int ax, int ay, int want) {
    PushEstimate pe;
    if (v.root > 0) return pe;
    int x = v.x, y = v.y;
    int sx = v.x > ax ? 1 : v.x < ax ? -1 : 0;
    int sy = v.y > ay ? 1 : v.y < ay ? -1 : 0;
    for (int k = 0; k < want; ++k) {
        int nx = x + sx, ny = y + sy;
        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && v.pit_safe == 0) {
            pe.pit = true;
            pe.moved++;
            break;
        }
        if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) break;
        x = nx;
        y = ny;
        pe.moved++;
    }
    if (!pe.pit) pe.damage = (want - pe.moved) * e.R.gust_impact;
    return pe;
}

double kill_bonus(const Player& p, double expected) {
    return expected >= p.hp ? 150.0 + std::min(80.0, expected - p.hp) : 0.0;
}

bool same_water_team_risk(const Engine& e, const Player& me, int tx, int ty) {
    if (!e.inside(tx, ty)) return true;
    if (e.is_water(tx, ty)) {
        std::vector<int> dist = e.water_distances(tx, ty);
        for (const Player& p : e.players) {
            if (!p.alive || p.team != me.team) continue;
            int d = dist[static_cast<size_t>(e.idx(p.x, p.y))];
            if (d < 0) continue;
            // Close conduction can paralyse; a far hit is only unacceptable if it kills an ally.
            if (d <= e.R.zap_stun_max_dist || e.R.zap_damage_at(e.R.zap_damage, d) >= p.hp) return true;
        }
        return false;
    }
    // Ice may melt before a delayed strike lands, so retain the conservative link check there.
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && potential_water_linked(e, tx, ty, p.x, p.y)) return true;
    return false;
}

int extra_chain_targets(const Engine& e, const Player& first) {
    int n = 0;
    for (const Player& p : e.players)
        if (p.alive && p.team != first.team && p.seat != first.seat && cheb(first.x, first.y, p.x, p.y) <= e.R.chain_jump)
            ++n;
    return n;
}

struct Choice {
    Value act = player::idle();
    double score = -1e100;
    std::string tag = "idle";
};

// Water conduction is scored by actual shortest water distance, not just component membership.
struct WaterRisk {
    double ally_cost = 0;
    double enemy_value = 0;
    bool lethal_ally = false;
};

WaterRisk assess_water(const Engine& e, const Player& me, int tx, int ty, int base) {
    WaterRisk wr;
    if (!e.inside(tx, ty) || !e.is_water(tx, ty)) return wr;
    std::vector<int> dist = e.water_distances(tx, ty);
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        int d = dist[static_cast<size_t>(e.idx(p.x, p.y))];
        if (d < 0) continue;
        int dmg = e.R.zap_damage_at(base, d);
        if (p.team == me.team) {
            wr.ally_cost += dmg * (p.seat == me.seat ? 1.45 : 1.0);
            if (d <= e.R.zap_stun_max_dist && p.paralysis_safe <= 0) wr.ally_cost += 12;
            if (dmg >= p.hp) wr.lethal_ally = true;
        } else {
            wr.enemy_value += dmg;
        }
    }
    return wr;
}

// Would this freeze newly root a teammate (including wet splash around the target)?
bool freeze_endangers_ally(const Engine& e, const Player& me, int tx, int ty, int power) {
    if (!e.inside(tx, ty)) return false;
    std::vector<int> comp;
    int limit = 0;
    if (e.is_water(tx, ty)) {
        comp = e.water_component(tx, ty);
        limit = std::min(static_cast<int>(comp.size()), power * e.R.freeze_cells);
    }
    for (const Player& p : e.players) {
        if (!p.alive || p.team != me.team) continue;
        if (p.root > 0 || p.root_safe > e.R.freeze_delay + 1) continue;
        if (p.wet > 0 && cheb(p.x, p.y, tx, ty) <= 1) return true;
        if (!comp.empty()) {
            int pi = e.idx(p.x, p.y);
            for (int k = 0; k < limit && k < static_cast<int>(comp.size()); ++k)
                if (comp[static_cast<size_t>(k)] == pi) return true;
        } else if (p.x == tx && p.y == ty &&
                   (e.icy_ground(e.cell(tx, ty).t) || e.cell(tx, ty).t == LAKE)) {
            return true;
        }
    }
    return false;
}

struct TeamMsg {
    int slot = -1;
    int target = -1;
    int x = -1, y = -1, kind = -1;
    bool rain_ready = false;
};

int encode_signal(int target, int x, int y, int kind, bool rain_ready, int turn) {
    int t = (target >= 0 && target < 16) ? target : 15;
    x = std::max(0, std::min(31, x));
    y = std::max(0, std::min(31, y));
    kind = std::max(0, std::min(7, kind));
    int word = t | (x << 4) | (y << 9) | (kind << 14);
    if (rain_ready) word |= 1 << 17;
    word |= ((turn + 1) & 63) << 18;
    return word;
}

void consider(Choice& best, const Value& act, double score, const std::string& tag) {
    if (score > best.score) {
        best.score = score;
        best.act = act;
        best.tag = tag;
    }
}

std::vector<std::pair<int, int>> aim_points(const Engine& e, const Player& me, const Player& target, int ticks) {
    std::vector<std::pair<int, int>> pts;
    pts.push_back({target.x, target.y});
    if (target.seat < static_cast<int>(mem.vx.size())) {
        int vx = mem.vx[target.seat], vy = mem.vy[target.seat];
        int steps = ticks >= 5 ? 2 : 1;
        for (int k = 1; k <= steps; ++k) {
            int x = target.x + vx * k, y = target.y + vy * k;
            if (e.inside(x, y)) pts.push_back({x, y});
        }
    }
    // Close shots are hard to dodge even at the current cell.
    return pts;
}

double immobilized_for(const Player& p, int ticks) {
    return std::max(p.stun, p.root) >= ticks ? 1.0 : 0.0;
}

int desired_element(const Engine& e, const Player& me) {
    bool has_bolt = me.find_slot(BOLT) >= 0;
    bool has_water = me.find_slot(WATER) >= 0;
    bool has_ice = me.find_slot(ICE) >= 0;
    bool has_wind = me.find_slot(WIND) >= 0;
    bool has_fire = me.find_slot(FIRE) >= 0;
    bool pits = false;
    for (const Cell& c : e.cells) if (c.t == PIT) { pits = true; break; }

    int best = -1;
    double best_score = -1e100;
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.find_slot(el) >= 0) continue;
        double pref = 0;
        if (el == BOLT && has_water) pref += 6;
        if (el == WATER && has_bolt) pref += 5;
        if (el == ICE && has_water) pref += 3;
        if (el == WIND && pits) pref += 3;
        if (el == FIRE && !has_fire) pref += 3.5;
        if (el == BOLT && !has_bolt) pref += 3.0;
        if (el == WATER && !has_water) pref += 1;

        int nearest = 99;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || !e.source_near(el, x, y)) continue;
                nearest = std::min(nearest, cheb(me.x, me.y, x, y));
            }
        double score = pref - nearest * 0.45;
        if (score > best_score) {
            best_score = score;
            best = el;
        }
    }
    return best;
}

int draw_goal(int el) {
    if (el == WATER) return 8;
    if (el == BOLT) return 6;
    if (el == WIND) return 6;
    if (el == ICE) return 3;
    if (el == FIRE) return 8;
    return 4;
}

int low_element_to_refill(const Engine& e, const Player& me) {
    int best = -1;
    double best_score = -1e100;
    for (int el = 0; el < EL_COUNT; ++el) {
        int i = me.find_slot(el);
        if (i < 0) continue;
        int en = me.slot_en[i];
        int threshold = draw_goal(el);
        if (en >= threshold) continue;
        int nearest = 99;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || !e.source_near(el, x, y)) continue;
                nearest = std::min(nearest, cheb(me.x, me.y, x, y));
            }
        if (nearest >= 90) continue;
        double score = (threshold - en) * 0.7 - nearest * 0.35;
        if (en == 0) score += 7;
        if (en < e.R.cost[el] || (el == WATER && en < e.R.jet_cost) || (el == BOLT && en < e.R.chain_cost)) score += 4;
        if (el == BOLT) score += 1.5;
        if (el == WATER) score += 1.0;
        if (score > best_score) {
            best_score = score;
            best = el;
        }
    }
    return best;
}

bool source_reachable_near(const Engine& e, const Player& me, int el) {
    return e.source_near(el, me.x, me.y);
}

int nearest_source_dist(const Engine& e, int el, int mx, int my) {
    int best = 99;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.passable(x, y) && e.source_near(el, x, y))
                best = std::min(best, cheb(mx, my, x, y));
    return best;
}

double strategic_move_score(const Engine& e, const Player& me, const Player& target, int dist) {
    if (me.hp <= 28) {
        // Live to contest the orb or wait for a mistake; do not chase evenly matched enemies.
        return -double(dist) * 0.45;
    }
    return -std::abs(dist - 4) * 0.25;
}

}  // namespace

Value decide_alt(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    const int n = static_cast<int>(e.players.size());

    if (mem.me != g.me || e.tick < mem.tick || static_cast<int>(mem.lx.size()) != n) {
        mem.me = g.me;
        mem.tick = -1;
        mem.lx.assign(n, -1);
        mem.ly.assign(n, -1);
        mem.vx.assign(n, 0);
        mem.vy.assign(n, 0);
        mem.seen.assign(n, 0);
        mem.target_seat = -1;
        mem.move_dir = -1;
        mem.move_since = -100;
    }
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        if (mem.seen[p.seat] && mem.tick >= 0 && e.tick == mem.tick + 2) {
            int dx = p.x - mem.lx[p.seat], dy = p.y - mem.ly[p.seat];
            if (std::abs(dx) <= 1 && std::abs(dy) <= 1 && (dx || dy)) {
                mem.vx[p.seat] = dx;
                mem.vy[p.seat] = dy;
            } else if (p.x != mem.lx[p.seat] || p.y != mem.ly[p.seat]) {
                mem.vx[p.seat] = mem.vy[p.seat] = 0;
            }
        }
        mem.lx[p.seat] = p.x;
        mem.ly[p.seat] = p.y;
        mem.seen[p.seat] = 1;
    }
    mem.tick = e.tick;

    if (!me.alive) return player::idle();
    if (me.stun > 1) return player::idle();

    std::vector<const Player*> enemies;
    for (const Player& p : e.players)
        if (p.alive && p.team != me.team) enemies.push_back(&p);

    // Read the shared compact board protocol. A message is fresh only for the decision after it was written.
    std::vector<TeamMsg> team_msgs;
    int team_focus = -1;
    if (g.board.max_value() > 0) {
        int expected_stamp = g.turn & 63;
        for (int s = 0; s < g.rules.team_size; ++s) {
            if (s == g.board.my_slot()) continue;
            int word = g.board.get(s);
            if (((word >> 18) & 63) != expected_stamp) continue;
            TeamMsg m;
            m.slot = s;
            int raw_target = word & 15;
            if (raw_target < n && e.players[raw_target].alive && e.players[raw_target].team != me.team)
                m.target = raw_target;
            m.x = (word >> 4) & 31;
            m.y = (word >> 9) & 31;
            m.kind = (word >> 14) & 7;
            m.rain_ready = (word >> 17) & 1;
            team_msgs.push_back(m);
            if (team_focus < 0 && m.target >= 0) team_focus = m.target;
        }
    }

    const Player* target = nullptr;
    const Player* near_target = nullptr;
    int near_dist = INF;
    int target_dist = INF;
    double target_metric = 1e100;
    for (const Player* p : enemies) {
        int d = cheb(me.x, me.y, p->x, p->y);
        // Prefer the team's called target, low health slightly, and nearby enemies strongly.
        if (d < near_dist) {
            near_dist = d;
            near_target = p;
        }
        double metric = d + p->hp * 0.10;
        if (p->seat == team_focus && d <= 9) metric -= 8.0;
        if (p->seat == mem.target_seat && d <= 12) metric -= 5.0;
        if (p->hp <= e.R.strike_damage) metric -= 4.0;
        if (!target || metric < target_metric) {
            target = p;
            target_metric = metric;
        }
    }
    if (target) target_dist = cheb(me.x, me.y, target->x, target->y);
    // If the called target is far away, the closest enemy is the one we can actually answer now.
    if (near_target && near_dist <= 6 && (!target || target_dist > near_dist + 2)) {
        target = near_target;
        target_dist = near_dist;
    }
    mem.target_seat = target ? target->seat : -1;
    auto move_action = [&](int dir) {
        if (dir >= 0) {
            if (dir != mem.move_dir) mem.move_since = e.tick;
            mem.move_dir = dir;
        }
        return player::move(dir);
    };

    const bool rain_ready_now = me.energy(WATER) >= e.R.rain_cost && me.cd <= 1 && me.stun <= 1;
    if (g.board.max_value() > 0) {
        int sx = target ? target->x : me.x, sy = target ? target->y : me.y;
        g.board.set(encode_signal(target ? target->seat : -1, sx, sy, me.hp <= 35 ? 7 : 0,
                                 rain_ready_now, g.turn));
    }

    if (std::getenv("BOT_DEBUG") && e.tick % 50 == 0) {
        std::cerr << "t=" << e.tick << " hp=" << me.hp << " pos=" << me.x << "," << me.y << " en";
        for (int i = 0; i < me.nslots; ++i) std::cerr << " " << el_name(me.slot_el[i]) << ":" << me.slot_en[i];
        std::cerr << " cd=" << me.cd << " ch=" << me.charge << " wet=" << me.wet << " root=" << me.root << "\n";
    }

    // ---- immediate survival -------------------------------------------------
    int cur_hazard = cellHazard(e, me.x, me.y, me.seat, 12);
    bool urgent_fire = e.cell(me.x, me.y).t == MAGMA || e.cell(me.x, me.y).burn > 0 || me.burning > 0;
    bool urgent_telegraph = false;
    bool incoming_strike = false;
    auto avoids_all_strikes = [&](int x, int y) {
        for (const Shot& s : e.shots) {
            if (s.skill != SK_STRIKE || s.t1 < e.tick || s.t1 - e.tick > e.R.bolt_delay + 2) continue;
            if (x == s.x && y == s.y) return false;
            if (potential_water_linked(e, s.x, s.y, x, y)) return false;
        }
        return true;
    };
    for (const Shot& s : e.shots) {
        if (s.skill == SK_STRIKE && s.t1 >= e.tick && s.t1 - e.tick <= e.R.bolt_delay + 2 &&
            (potential_water_linked(e, s.x, s.y, me.x, me.y) || (s.x == me.x && s.y == me.y))) {
            urgent_telegraph = true;
            incoming_strike = true;
        }
        if (s.t1 - e.tick > 3) continue;
        if (s.skill == SK_FIREBALL && s.x == me.x && s.y == me.y) urgent_telegraph = true;
        if (s.skill == SK_SPEAR && cheb(me.x, me.y, s.x, s.y) <= 1) urgent_telegraph = true;
    }
    auto beam_danger = [&](int x, int y) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == me.team || p.stun > 1 || p.cd > 1) continue;
            if (p.energy(WATER) < e.R.jet_cost && !(p.charging && p.charge >= e.R.spear_min)) continue;
            int dx = x - p.x, dy = y - p.y;
            if (dx && dy) continue;
            int dist = std::abs(dx) + std::abs(dy);
            if (dist <= 0 || dist > e.R.jet_range) continue;
            int d = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
            bool clear = true;
            for (int k = 1; k < dist; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (e.stops_beam(cx, cy)) { clear = false; break; }
            }
            if (clear) return true;
        }
        return false;
    };
    bool incoming_beam = beam_danger(me.x, me.y);

    bool ring_urgent = false;
    int my_layer = e.layer_of(me.x, me.y);
    int ring_in = e.ring_tick(my_layer) - e.tick;
    int ring_floor = -1;
    if (my_layer < e.last_ring_layer() && e.tick >= 70 && ring_in <= 140)
        ring_floor = std::min(e.last_ring_layer(), my_layer + 2);
    if (my_layer <= e.ring_layer)
        ring_floor = std::max(ring_floor, std::min(e.last_ring_layer(), e.ring_layer + 2));
    if (my_layer <= e.ring_layer + 1 && ring_in <= 16) ring_urgent = true;

    // Enemy freeze telegraphs are public. Leave the wet 3x3 or the leading connected-water
    // cells before due; being rooted is what turns the next yellow fireball/spear into a kill.
    if (me.stun <= 1 && me.root <= 2 && me.move_cd <= 4) {
        for (const PendingFreeze& f : e.pending_freezes) {
            if (f.seat < 0 || f.seat >= n || e.players[f.seat].team == me.team) continue;
            int delta = f.due - e.tick;
            if (delta < 0 || delta > 4) continue;
            std::vector<int> comp;
            int limit = 0;
            if (e.is_water(f.x, f.y)) {
                comp = e.water_component(f.x, f.y);
                limit = std::min(static_cast<int>(comp.size()), f.power * e.R.freeze_cells);
            }
            auto dangerous = [&](int x, int y) {
                if (me.root > 0 || me.root_safe > delta + 1) return false;
                if (me.wet > 0 && cheb(x, y, f.x, f.y) <= 1) return true;
                if (!comp.empty() && e.is_water(x, y)) {
                    int ci = e.idx(x, y);
                    for (int k = 0; k < limit; ++k)
                        if (comp[static_cast<size_t>(k)] == ci) return true;
                }
                if (x == f.x && y == f.y &&
                    (e.icy_ground(e.cell(x, y).t) || e.cell(x, y).t == LAKE)) return true;
                return false;
            };
            if (!dangerous(me.x, me.y)) continue;
            int best_d = -1;
            double best_h = 1e100;
            for (int d = 0; d < 4; ++d) {
                int x = me.x + DX[d], y = me.y + DY[d];
                if (!e.inside(x, y) || !e.passable(x, y) || e.player_at(x, y) >= 0) continue;
                if (dangerous(x, y)) continue;
                if (e.cell(x, y).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
                double h = cellHazard(e, x, y, me.seat, 8);
                if (mem.move_dir >= 0 && d == (mem.move_dir + 2) % 4 && e.tick - mem.move_since <= 8)
                    h += 10;
                if (h < best_h) { best_h = h; best_d = d; }
            }
            if (best_d >= 0 && best_h < 150) return move_action(best_d);
        }
    }

    // Incoming water/ice balls: leave the inner push/freeze radius before landing. A water ball
    // near a pit is lethal even when its direct damage is small, so also avoid staying in a push
    // lane that would throw us into the void.
    if (me.stun <= 1 && me.root <= 2 && me.move_cd <= 2) {
        for (const Shot& s : e.shots) {
            if (s.owner < 0 || s.owner >= n || e.players[s.owner].team == me.team) continue;
            if (s.skill != SK_WATERBALL && s.skill != SK_ICEBALL) continue;
            int in = s.t1 - e.tick;
            if (in < 0 || in > 2 || cheb(me.x, me.y, s.x, s.y) > 1) continue;
            int best_d = -1;
            double best_h = 1e100;
            bool best_out = false;
            bool current_pit = push_would_fall(e, me.x, me.y, me.pit_safe, s.x, s.y, 1, me.seat);
            auto consider_evade_cell = [&](int d, int x, int y) {
                if (!e.inside(x, y) || !e.passable(x, y)) return;
                int occ = e.player_at(x, y);
                if (occ >= 0 && occ != me.seat) return;
                if (e.cell(x, y).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) return;
                double h = cellHazard(e, x, y, me.seat, 8);
                bool out = cheb(x, y, s.x, s.y) > 1;
                bool pit = push_would_fall(e, x, y, me.pit_safe, s.x, s.y, 1, me.seat);
                bool safe_push = !pit && h < 110;
                if (!out && !safe_push) return;
                double score = h + (out ? 0 : 1000) + (d < 0 ? 4 : 0);
                if (mem.move_dir >= 0 && d == (mem.move_dir + 2) % 4 && e.tick - mem.move_since <= 8)
                    score += 12;
                if (score < best_h) {
                    best_h = score;
                    best_d = d;
                    best_out = out;
                }
            };
            consider_evade_cell(-1, me.x, me.y);
            for (int d = 0; d < 4; ++d)
                consider_evade_cell(d, me.x + DX[d], me.y + DY[d]);
            if (best_d >= 0 && (best_out || current_pit)) {
                if (best_d != mem.move_dir) {
                    mem.move_dir = best_d;
                    mem.move_since = e.tick;
                }
                return move_action(best_d);
            }
        }
    }

    if (urgent_fire || urgent_telegraph || incoming_beam || ring_urgent || cur_hazard >= 70) {
        if (e.cell(me.x, me.y).t == MAGMA) {
            int escape_layer = std::min(e.last_ring_layer(), std::max(e.ring_layer + 1, my_layer + 1));
            int mstep = ring_step(e, me, escape_layer);
            if (mstep < 0)
                mstep = path_step(e, me, [&](int x, int y) {
                    return e.cell(x, y).t != MAGMA && e.layer_of(x, y) > e.ring_layer;
                }, nullptr, 460, true);
            if (mstep >= 0) return move_action(mstep);
        }
        if (incoming_beam) {
            int bstep = path_step(e, me, [&](int x, int y) {
                return !beam_danger(x, y) && cellHazard(e, x, y, me.seat, 8) < 100;
            });
            if (bstep >= 0) return move_action(bstep);
        }
        if (incoming_strike) {
            int sstep = path_step(e, me, [&](int x, int y) {
                return avoids_all_strikes(x, y) && cellHazard(e, x, y, me.seat, 8) < 90;
            });
            if (sstep >= 0) return move_action(sstep);
        }
        if (me.burning > 0) {
            int wstep = path_step(e, me, [&](int x, int y) { return e.is_water(x, y); });
            if (wstep >= 0) return move_action(wstep);
        }
        int d = neighbor_safe_move(e, me, ring_urgent);
        if (d >= 0) return move_action(d);
    }

    // If about to be pushed into a pit and can step away, do so before attacking.
    if (me.pit_safe <= 1 && target && target_dist <= 5) {
        for (int d = 0; d < 4; ++d) {
            int nx = me.x + DX[d], ny = me.y + DY[d];
            if (!e.inside(nx, ny) || e.cell(nx, ny).t != PIT) continue;
            // We are on the rim. A perpendicular/inward safe step is valuable if an enemy can shove.
            bool enemy_push_line = false;
            for (int dd = 0; dd < 4; ++dd) {
                int ox = me.x - DX[dd] * 2, oy = me.y - DY[dd] * 2;
                if (target && cheb(ox, oy, target->x, target->y) <= 1 &&
                    (target->energy(WATER) >= 2 || target->energy(WIND) >= 1))
                    enemy_push_line = true;
            }
            if (enemy_push_line && me.move_cd <= 1 && me.root <= 1) {
                int md = neighbor_safe_move(e, me, false);
                if (md >= 0 && !(me.x + DX[md] == nx && me.y + DY[md] == ny)) return move_action(md);
            }
        }
    }

    // ---- offensive options --------------------------------------------------
    Choice best;
    bool can_cast = me.cd <= 1;

    if (can_cast) {
        // Chain lightning: instant, long range, and excellent against wet targets.
        if (me.energy(BOLT) >= e.R.chain_cost) {
            for (const Player* p : enemies) {
                int d = cheb(me.x, me.y, p->x, p->y);
                if (d > e.R.chain_range) continue;
                if (same_water_team_risk(e, me, p->x, p->y)) continue;
                double expected = e.R.chain_damage;
                int jumps = extra_chain_targets(e, *p);
                bool jump_water_risk = false;
                for (const Player* q : enemies) {
                    if (q != p && cheb(p->x, p->y, q->x, q->y) <= e.R.chain_jump &&
                        same_water_team_risk(e, me, q->x, q->y)) {
                        jump_water_risk = true;
                        break;
                    }
                }
                if (jump_water_risk) continue;
                expected += jumps * 7;
                double shatter = p->root > 1 ? e.R.shatter_damage : 0;
                expected += shatter;
                WaterRisk wr = assess_water(e, me, p->x, p->y, e.R.chain_damage);
                if (wr.lethal_ally || wr.ally_cost > 55) continue;
                double score = 30 + jumps * 5 + (p->wet > 0 ? 7 : 0) + kill_bonus(*p, expected)
                               + shatter * 1.5 + wr.enemy_value * 0.35 - wr.ally_cost * 0.9;
                if (p->hp <= 12) score += 35;
                if (p->seat == team_focus) score += 7;
                consider(best, player::chain(p->seat), score, "chain");
            }
        }

        // Water jet and charged thunder jet: line skill, push, wet, and interrupt.
        if (me.energy(WATER) >= e.R.jet_cost) {
            for (int d = 0; d < 4; ++d) {
                int hit = -1;
                if (!enemy_on_line_first(e, me, d, e.R.jet_range, &hit)) continue;
                const Player& v = e.players[hit];
                int want = e.R.jet_push;
                PushEstimate pe = estimate_push(e, v, me.x, me.y, want);
                bool charged = me.charging && me.charge >= e.R.spear_min;
                int direct = e.R.jet_damage + pe.damage + (charged ? e.R.spear_damage(me.charge) : 0);
                double score = 10 + direct * 1.15 + pe.moved * 0.8 + (v.wet == 0 ? 3 : 0) + 4;
                if (pe.pit) score += 170;
                if (charged) score += 22 + (me.charge >= 4 ? 12 : 0);
                score += kill_bonus(v, direct + (pe.pit ? e.R.pit_damage : 0));
                consider(best, player::jet(d), score, charged ? "thunder_jet" : "jet");
            }
        }

        // Flame: hits everyone in a line, spreads through grass, and can be combined with a step.
        if (me.energy(FIRE) >= e.R.flame_cost) {
            auto eval_flame = [&](int d, int mx, int my, int move_dir) {
                bool ally = false;
                int hits = 0;
                double potential = 0;
                for (int k = 1; k <= e.R.flame_range; ++k) {
                    int cx = mx + DX[d] * k, cy = my + DY[d] * k;
                    if (!e.inside(cx, cy)) break;
                    const Cell& c = e.cell(cx, cy);
                    if (e.stops_beam(cx, cy)) {
                        if (c.t == TOWER && c.burn == 0) potential += 3;
                        if (c.t == WOOD && c.burn == 0) potential += 1;
                        break;
                    }
                    int s = e.player_at(cx, cy);
                    if (s >= 0) {
                        const Player& v = e.players[s];
                        if (v.team == me.team) ally = true;
                        else {
                            hits++;
                            potential += 13 + (v.wet == 0 ? 15 : 0);
                            if (v.root > 1 || v.stun > 1) potential += 8;
                            if (v.seat == team_focus) potential += 4;
                            potential += kill_bonus(v, e.R.flame_damage * 2 + (v.wet == 0 ? 24 : 0)) * 0.65;
                        }
                    }
                    if (c.t == GRASS && c.burn == 0 && c.puddle == 0 && c.ice == 0) potential += 0.8;
                }
                if (!ally && hits > 0)
                    consider(best, player::flame(d, move_dir), 23 + potential + hits * 8 + (move_dir >= 0 ? 5 : 0),
                             move_dir >= 0 ? "flame_step" : "flame");
            };
            for (int d = 0; d < 4; ++d) {
                eval_flame(d, me.x, me.y, -1);
                if (me.move_cd <= 2 && me.root <= 2) {
                    for (int md = 0; md < 4; ++md) {
                        int nx = me.x + DX[md], ny = me.y + DY[md];
                        if (!e.inside(nx, ny) || !e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
                        if (e.cell(nx, ny).t == MAGMA && e.cell(me.x, me.y).t != MAGMA) continue;
                        eval_flame(d, nx, ny, md);
                    }
                }
            }
        }

        // Freeze: one power is enough for a wet target or a target already on water.
        if (me.energy(ICE) >= 1) {
            bool followup = me.energy(BOLT) >= e.R.chain_cost || me.charging ||
                            me.energy(FIRE) >= e.R.flame_cost || me.energy(WATER) >= e.R.jet_cost ||
                            me.energy(WIND) >= 1;
            for (const Player* p : enemies) {
                if (!followup && me.hp > 35) continue;
                if (cheb(me.x, me.y, p->x, p->y) > e.R.range[ICE]) continue;
                // Existing roots and freeze protection cannot be extended.
                if (p->root > 0 || p->root_safe > e.R.freeze_delay + 1) continue;
                bool on_water = e.is_water(p->x, p->y);
                bool freezable = e.icy_ground(e.cell(p->x, p->y).t) || e.cell(p->x, p->y).t == LAKE;
                bool can_escape = p->move_cd <= e.R.freeze_delay && p->stun <= e.R.freeze_delay;
                if (!on_water && !freezable && p->wet == 0) continue;
                if (!on_water && p->wet == 0 && can_escape) continue;
                int power = 1;
                int rooted = 1;
                // Spend extra ice only when the leading frozen water cells contain several enemies.
                if (on_water && me.energy(ICE) > 1) {
                    auto comp = e.water_component(p->x, p->y);
                    int nearby = 0;
                    for (const Player* q : enemies) {
                        int qi = e.idx(q->x, q->y);
                        if (std::find(comp.begin(), comp.end(), qi) != comp.end()) nearby++;
                    }
                    if (nearby >= 2) power = std::min({me.energy(ICE), 3, std::max(2, nearby)});
                    int limit = std::min(static_cast<int>(comp.size()), power * e.R.freeze_cells);
                    rooted = 0;
                    for (int k = 0; k < limit; ++k) {
                        int s = e.player_at(comp[static_cast<size_t>(k)] % e.w,
                                            comp[static_cast<size_t>(k)] / e.w);
                        if (s >= 0 && e.players[s].team != me.team) ++rooted;
                    }
                }
                if (freeze_endangers_ally(e, me, p->x, p->y, power)) {
                    if (power > 1 && !freeze_endangers_ally(e, me, p->x, p->y, 1)) power = 1;
                    else continue;
                }
                double score = 8 + rooted * 7 + (p->wet > 0 ? 10 : 0) + (can_escape ? -7 : 8);
                if (me.hp < 45 && cheb(me.x, me.y, p->x, p->y) <= 3) score += 12;
                if (me.energy(BOLT) >= e.R.chain_cost && cheb(me.x, me.y, p->x, p->y) <= e.R.chain_range) score += 5;
                if (p->seat == team_focus) score += 6;
                consider(best, player::freeze(p->x, p->y, power), score, "freeze");
            }
        }

        // Shatter window: a friendly pending freeze at due D lets a projectile arriving at or after D
        // deal the extra 12 damage. Do not waste the hit by landing before the freeze.
        for (const PendingFreeze& f : e.pending_freezes) {
            if (f.seat < 0 || f.seat >= n || e.players[f.seat].team != me.team) continue;
            int delta = f.due - e.tick;
            if (delta < 0 || delta > e.R.freeze_delay + 2) continue;
            int arrival = std::max(1, cheb(me.x, me.y, f.x, f.y));
            if (arrival > e.R.range[FIRE] || arrival < delta) continue;
            bool enemy_near = false, fixed = false, ally_near = false;
            for (const Player* p : enemies) {
                if (cheb(p->x, p->y, f.x, f.y) <= 1) {
                    enemy_near = true;
                    if (p->root > 0 || p->stun > 1 || p->move_cd > e.R.freeze_delay + 1) fixed = true;
                }
            }
            for (const Player& p : e.players)
                if (p.alive && p.team == me.team && cheb(p.x, p.y, f.x, f.y) <= 1) ally_near = true;
            if (!enemy_near || ally_near) continue;
            double timing = arrival == delta ? 14 : 0;
            double score = 43 + timing + (fixed ? 16 : 0) + (f.power >= 2 ? 4 : 0);
            if (me.energy(FIRE) >= e.R.cost[FIRE]) {
                consider(best, player::fireball(f.x, f.y), score + e.R.fire_hit_damage, "shatter_fire");
            }
            if (me.energy(WATER) >= e.R.cost[WATER]) {
                consider(best, player::waterball(f.x, f.y), score + e.R.water_hit_damage, "shatter_water");
            }
        }

        // Gust: value wall impact, pit kills, interrupts, and defense against shots.
        if (me.energy(WIND) >= 1) {
            int maxp = std::min(e.R.gust_max, me.energy(WIND));
            for (int power = 1; power <= maxp; ++power) {
                int r = e.R.gust_radius(power);
                double score = 3.0 + power * 0.25;
                bool any = false;
                double ally_cost = 0;
                bool ally_forbidden = false;
                for (const Player* p : enemies) {
                    int d = cheb(me.x, me.y, p->x, p->y);
                    if (d > r) continue;
                    any = true;
                    int want = r + 1 - d;
                    PushEstimate pe = estimate_push(e, *p, me.x, me.y, want);
                    int direct = pe.damage;
                    score += 7 + direct * 1.25 + pe.moved * 0.7;
                    if (pe.pit) score += 175;
                    score += kill_bonus(*p, direct + (pe.pit ? e.R.pit_damage : 0));
                    if (me.hp < 40 && d <= 2) score += 8;
                }
                for (const Player& p : e.players) {
                    if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
                    int ad = cheb(me.x, me.y, p.x, p.y);
                    if (ad > r) continue;
                    PushEstimate ape = estimate_push(e, p, me.x, me.y, r + 1 - ad);
                    if (ape.pit || ape.damage >= p.hp || (ape.damage > 0 && p.hp < 45)) {
                        ally_forbidden = true;
                    }
                    ally_cost += 18 + ape.damage * 2.0 + ape.moved * 1.5;
                }
                if (ally_forbidden) continue;
                score -= ally_cost;
                for (const Shot& s : e.shots) {
                    if (s.t1 - e.tick > 3) continue;
                    std::pair<int, int> bp = s.skill == SK_SPEAR ? s.at(std::max(0, s.pos)) : e.ball_at(s, e.tick);
                    int bx = bp.first, by = bp.second;
                    if (cheb(me.x, me.y, bx, by) <= r && power >= e.shot_weight(s)) score += 12;
                }
                if (any) consider(best, player::gust(power), score, "gust");
            }
        }

        // Directed projectile attacks. Aim at current position and recent-motion leads.
        if (target) {
            int td = target_dist;

            if (me.energy(BOLT) >= e.R.cost[BOLT] && td <= e.R.range[BOLT]) {
                bool water = e.is_water(target->x, target->y);
                if (water) {
                    WaterRisk wr = assess_water(e, me, target->x, target->y, e.R.zap_damage);
                    if (!wr.lethal_ally && wr.ally_cost <= 65 && wr.enemy_value > 0) {
                        double score = 22 + wr.enemy_value * 1.15 + kill_bonus(*target, e.R.zap_damage)
                                       - wr.ally_cost * 1.25;
                        if (target->seat == team_focus) score += 8;
                        consider(best, player::strike(target->x, target->y), score, "strike_water");
                    }
                }
                int delay = e.R.bolt_delay;
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    if (cheb(me.x, me.y, ax, ay) > e.R.range[BOLT]) continue;
                    if (same_water_team_risk(e, me, ax, ay)) continue;
                    bool lead = ax != target->x || ay != target->y;
                    bool moving = target->seat < static_cast<int>(mem.vx.size()) &&
                                  (mem.vx[target->seat] || mem.vy[target->seat]);
                    double chance;
                    if (immobilized_for(*target, delay + 1) > 0) chance = 1.0;
                    else if (lead) chance = moving ? 0.42 : 0.12;
                    else chance = moving ? 0.20 : 0.38;
                    if (target->move_cd > delay) chance = std::max(chance, 0.80);
                    if (target_dist <= 2) chance = std::max(chance, 0.70);
                    // A six-tick delayed bolt at a healthy, mobile target is usually wasted energy.
                    if (chance < 0.55 && target->hp > 15) continue;
                    double expected = e.R.strike_damage * chance;
                    double score = 8 + expected * 1.8 + (chance > 0.7 ? 12 : 0) + kill_bonus(*target, expected) * chance;
                    if (target->hp <= e.R.strike_damage && chance > 0.5) score += 25;
                    consider(best, player::strike(ax, ay), score, "strike");
                }
                // A tower hit can collapse onto nearby enemies.
                for (int y = 0; y < e.h; ++y) for (int x = 0; x < e.w; ++x) {
                    if (e.cell(x, y).t != TOWER || cheb(me.x, me.y, x, y) > e.R.range[BOLT]) continue;
                    for (const Player* p : enemies)
                        if (cheb(x, y, p->x, p->y) <= e.R.tower_fall + 1)
                            consider(best, player::strike(x, y), 12 + e.R.strike_damage * 0.35, "tower_strike");
                }
            }

            if (me.energy(FIRE) >= e.R.cost[FIRE] && td <= e.R.range[FIRE]) {
                int delay = std::max(1, td);
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    int flight = std::max(1, cheb(me.x, me.y, ax, ay));
                    if (flight > e.R.range[FIRE]) continue;
                    bool ally_center = false, ally_near = false;
                    for (const Player& q : e.players) {
                        if (!q.alive || q.team != me.team) continue;
                        if (q.x == ax && q.y == ay) ally_center = true;
                        else if (cheb(q.x, q.y, ax, ay) <= 1) ally_near = true;
                    }
                    if (ally_center) continue;
                    bool lead = ax != target->x || ay != target->y;
                    bool moving = target->seat < static_cast<int>(mem.vx.size()) &&
                                  (mem.vx[target->seat] || mem.vy[target->seat]);
                    double chance;
                    if (immobilized_for(*target, flight + 1) > 0) chance = 1.0;
                    else if (lead) chance = moving ? 0.52 : 0.14;
                    else chance = moving ? 0.24 : 0.46;
                    if (target->move_cd > delay) chance = std::max(chance, 0.82);
                    if (target_dist <= 2) chance = std::max(chance, 0.72);
                    if (chance < 0.20 && target->hp > 12) continue;
                    double shatter = target->root > flight + 1 ? e.R.shatter_damage : 0;
                    double expected = e.R.fire_hit_damage * chance + shatter;
                    double score = 10 + expected * 2.0 + (target->wet == 0 ? 12 * chance : 0);
                    score += kill_bonus(*target, expected) * chance + shatter * 1.3;
                    if (ally_near) score -= 14;
                    if (target->seat == team_focus) score += 5;
                    if (e.cell(ax, ay).t == GRASS) score += 1.5;
                    consider(best, player::fireball(ax, ay), score, "fireball");
                }
            }

            if (me.energy(WATER) >= e.R.cost[WATER] && td <= e.R.range[WATER]) {
                // Water ball is useful even on a near miss because it creates a puddle and wets an area.
                for (auto [ax, ay] : aim_points(e, me, *target, std::max(1, td))) {
                    if (cheb(me.x, me.y, ax, ay) > e.R.range[WATER]) continue;
                    int area_enemies = 0, allies = 0;
                    for (const Player* p : enemies)
                        if (cheb(ax, ay, p->x, p->y) <= 1) area_enemies++;
                    bool ally_center = false, ally_danger = false;
                    for (const Player& p : e.players) {
                        if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
                        if (cheb(ax, ay, p.x, p.y) > 1) continue;
                        ++allies;
                        if (p.x == ax && p.y == ay) ally_center = true;
                        for (int dd = 0; dd < 4; ++dd) {
                            int nx = p.x + DX[dd], ny = p.y + DY[dd];
                            if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && p.pit_safe <= 1) ally_danger = true;
                        }
                        if (p.hp <= 12) ally_danger = true;
                    }
                    if (ally_center || ally_danger) continue;
                    bool self_splash = cheb(ax, ay, me.x, me.y) <= 1;
                    double shatter = target->root > std::max(1, cheb(me.x, me.y, ax, ay)) + 1
                                         ? e.R.shatter_damage : 0;
                    double score = 12 + area_enemies * 6 - allies * 18 - (self_splash ? 24 : 0)
                                   + shatter * 1.5;
                    if (self_splash) {
                        for (const Player* p : enemies)
                            if (p->energy(BOLT) >= e.R.cost[BOLT]) score -= 8;
                    }
                    if (area_enemies >= 2) score += 8;
                    if (me.find_slot(BOLT) >= 0 || me.find_slot(ICE) >= 0) score += 4;
                    if (target->seat == team_focus) score += 5;
                    if (e.cell(ax, ay).burn > 0) score += 5;
                    consider(best, player::waterball(ax, ay), score, "waterball");
                }
            }

            if (me.energy(WATER) >= e.R.rain_cost && td <= e.R.rain_range && enemies.size() >= 2) {
                int clustered = 0;
                for (const Player* p : enemies)
                    if (cheb(target->x, target->y, p->x, p->y) <= 2) clustered++;
                if (clustered >= 2)
                    consider(best, player::rain(target->x, target->y), 8 + clustered * 6, "rain");
            }

            if (me.energy(WIND) >= e.R.cost[WIND] && td <= e.R.range[WIND]) {
                for (const Player* p : enemies) {
                    int d = cheb(me.x, me.y, p->x, p->y);
                    if (d > e.R.range[WIND]) continue;
                    int tx = p->x, ty = p->y;
                    if (!e.passable(tx, ty)) continue;
                    bool self_risk = cheb(me.x, me.y, tx, ty) <= 1;
                    bool ally_risk = false;
                    for (const Player& q : e.players)
                        if (q.alive && q.team == me.team && q.seat != me.seat && cheb(q.x, q.y, tx, ty) <= 1)
                            ally_risk = true;
                    if (self_risk || ally_risk) continue;
                    int kind_damage = e.cell(tx, ty).burn > 0 || e.cell(tx, ty).t == MAGMA ? e.R.tornado_fire_damage
                                      : e.is_water(tx, ty) ? e.R.tornado_damage : e.R.tornado_damage;
                    double score = 20 + kind_damage + (p->hp <= kind_damage ? 40 : 0);
                    if (p->seat == team_focus) score += 6;
                    for (int dd = 0; dd < 4; ++dd) {
                        int nx = tx + DX[dd], ny = ty + DY[dd];
                        if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT) score += 25;
                    }
                    consider(best, player::tornado(tx, ty), score, "tornado");
                }
            }
        }

        // Backup rain for a teammate's called strike. 千问 (slot 1) is primary when able; otherwise
        // our cloud started now lands on the same tick as a strike with four ticks remaining.
        if (me.energy(WATER) >= e.R.rain_cost) {
            for (const TeamMsg& m : team_msgs) {
                if (m.kind != 2 || !e.inside(m.x, m.y)) continue;
                const Shot* called = nullptr;
                for (const Shot& s : e.shots)
                    if (s.skill == SK_STRIKE && s.owner == m.slot && s.x == m.x && s.y == m.y &&
                        s.t1 >= e.tick) { called = &s; break; }
                if (!called || called->t1 - e.tick > e.R.bolt_delay) continue;
                bool already_raining = false;
                for (const Rain& r : e.rains)
                    if (r.t0 <= called->t1 && cheb(r.x, r.y, m.x, m.y) <= e.R.rain_radius)
                        already_raining = true;
                if (already_raining) continue;
                bool primary_can = false;
                if (g.rules.team_size > 1) {
                    int qs = me.team * g.rules.team_size + 1;
                    if (qs >= 0 && qs < n) {
                        const Player& q = e.players[qs];
                        primary_can = q.alive && q.stun <= 1 && q.cd <= 1 &&
                                      q.energy(WATER) >= e.R.rain_cost &&
                                      cheb(q.x, q.y, m.x, m.y) <= e.R.rain_range;
                    }
                }
                if (primary_can) continue;
                bool ally_near = false, enemy_near = false;
                for (const Player& p : e.players) {
                    if (!p.alive) continue;
                    int pd = cheb(p.x, p.y, m.x, m.y);
                    if (p.team == me.team && pd <= e.R.rain_radius) ally_near = true;
                    if (p.team != me.team && pd <= e.R.rain_radius + 1) enemy_near = true;
                    if (p.team == me.team && e.is_water(p.x, p.y) && pd <= 4) ally_near = true;
                }
                if (ally_near || !enemy_near) continue;
                double score = 34 + called->t1 * 0.02;
                consider(best, player::rain(m.x, m.y), score, "backup_rain");
            }
        }

        // Spear release while already charged. Only throw at a plausible line target.
        if (me.charging && me.charge >= e.R.spear_min && me.energy(BOLT) >= 0 && target) {
            int range = e.R.spear_range(me.charge);
            if (target_dist <= range) {
                int dmg = e.R.spear_damage(me.charge);
                int delay = std::max(1, (target_dist + e.R.spear_speed(me.charge) - 1) / e.R.spear_speed(me.charge));
                double chance = std::max(immobilized_for(*target, delay + 1), delay <= 1 ? 0.72 : 0.48);
                double score = 8 + dmg * chance + (target->wet > 0 ? 6 : 0) + kill_bonus(*target, dmg) * chance;
                for (auto [ax, ay] : aim_points(e, me, *target, delay)) {
                    if (cheb(me.x, me.y, ax, ay) <= range && !(ax == me.x && ay == me.y) &&
                        !same_water_team_risk(e, me, ax, ay))
                        consider(best, player::spear(ax, ay), score, "spear");
                }
            }
        }

        // Defensive ice shield against a nearby line threat.
        if (me.energy(ICE) >= e.R.cost[ICE] && me.hp < 95) {
            for (int d = 0; d < 4; ++d) {
                if (e.shield_cells(me.x, me.y, d).empty()) continue;
                int threat = 0;
                for (const Player* p : enemies) {
                    if (cheb(me.x, me.y, p->x, p->y) > e.R.jet_range) continue;
                    int pd = e.face_towards(me.x, me.y, p->x, p->y);
                    if (pd == d) threat++;
                }
                if (threat) consider(best, player::shield(d), 14 + threat * 8, "shield");
            }
        }
    }

    // Existing tornado: extend and steer during downtime, not instead of a high-value cast.
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != me.seat || me.energy(WIND) < e.R.steer_cost) continue;
        if (t.end - e.tick > 32 && t.heading >= 0) continue;
        const Player* vt = target;
        if (!vt) break;
        int d = e.face_towards(t.x, t.y, vt->x, vt->y);
        if (t.heading == d && t.end - e.tick > 20) continue;
        double score = best.score > 25 ? best.score - 4 : 11;
        consider(best, player::steer(d), score, "steer");
        break;
    }

    // Charging does not wait for the shared cast cooldown. Use downtime (including CD ticks) to
    // build a spear, but cancel for immediate pressure or danger.
    if (!me.charging && me.energy(BOLT) >= 2 && target && target_dist >= 3 && target_dist <= 10 &&
        me.hp > 35 && cur_hazard < 45 && me.chan_el < 0) {
        bool jet_range = can_cast && target_dist <= e.R.jet_range && me.energy(WATER) >= e.R.jet_cost;
        if (jet_range && best.score < 31)
            consider(best, player::charge(), 31, "charge_jet");
        else if (!jet_range && target_dist > e.R.jet_range && best.score < 16)
            consider(best, player::charge(), 17, "charge_spear");
    }
    if (me.charging && target) {
        bool pressure = target_dist <= 2 || me.hp < 30 || cur_hazard >= 60;
        int future_range = e.R.spear_range(std::max(e.R.spear_min, me.charge + 2));
        if (!pressure && target_dist <= future_range && me.hp > 30 && cur_hazard < 55)
            consider(best, player::charge(), 15 + me.charge * 1.4, "charge_keep");
        if (target_dist <= 2 || (me.hp <= 55 && target_dist <= 5)) {
            int d = neighbor_safe_move(e, me, false);
            if (d >= 0) consider(best, player::move(d), 36, "cancel_charge_escape");
        }
    }

    // ---- movement / resource / orb options ---------------------------------
    {
        // Orb is the only healing source; contest it when reasonably close or hurt.
        int ox = e.orb_x(), oy = e.orb_y();
        bool orb_soon = e.orb_here || (e.orb_next >= e.tick && e.orb_next <= e.tick + 18);
        int orb_d = cheb(me.x, me.y, ox, oy);
        bool central_claimed = false;
        for (const TeamMsg& m : team_msgs)
            if (m.kind == 5 && cheb(m.x, m.y, ox, oy) <= 1) central_claimed = true;
        bool orb_fight_guard = target && target_dist <= 5 && me.hp >= 75;
        if (orb_soon && (me.hp < 105 || (!target && orb_d <= 6)) && e.cell(ox, oy).wall == 0 &&
            !orb_fight_guard && !(central_claimed && me.hp >= 75)) {
            if (me.x == ox && me.y == oy && e.orb_next == e.tick) return player::idle();
            int step = path_step(e, me, [&](int x, int y) { return x == ox && y == oy; });
            if (step >= 0) {
                double score = (me.hp < 90 ? 28 : 17) + std::max(0, 8 - orb_d);
                if (target && target_dist <= 3) score -= 8;
                consider(best, player::move(step), score, "orb");
            }
        }

        // Twin side orbs refill existing elements (not HP). Use one when ammunition is actually low.
        int orb_need = 0;
        for (int i = 0; i < me.nslots; ++i)
            orb_need += std::max(0, draw_goal(me.slot_el[i]) - me.slot_en[i]);
        if (orb_need >= 5) {
            for (const SideOrb& so : e.side_orbs) {
                if (so.next_tick < 0) continue;
                bool soon = so.here || (so.next_tick >= e.tick && so.next_tick <= e.tick + 18);
                int sd = cheb(me.x, me.y, so.x, so.y);
                if (!soon || sd > 10 || e.cell(so.x, so.y).wall > 0) continue;
                bool claimed = false;
                for (const TeamMsg& m : team_msgs)
                    if (m.kind == 5 && cheb(m.x, m.y, so.x, so.y) <= 1) claimed = true;
                if (claimed) continue;
                int step = path_step(e, me, [&](int x, int y) { return x == so.x && y == so.y; });
                if (step >= 0)
                    consider(best, player::move(step), 13 + std::min(12, orb_need) + std::max(0, 6 - sd),
                             "side_orb");
            }
        }

        // Ring safety takes precedence over ordinary chasing. Start moving before the next two
        // layers close, and keep the centre as the final fallback even while somebody stands on it.
        if (ring_floor > my_layer) {
            int need = ring_floor;
            int step = ring_step(e, me, need);
            if (step < 0) {
                step = path_step(e, me, [&](int x, int y) {
                    return e.layer_of(x, y) >= need && cellHazard(e, x, y, me.seat, 20) < 50;
                }, nullptr, 460, true);
            }
            if (step >= 0) {
                double urgency = std::max(0, 120 - ring_in) * 0.55;
                double score = 30 + urgency + (ring_urgent ? 45 : 0);
                consider(best, player::move(step), score, "ring");
                if (ring_in <= 110) return move_action(step);
            }
        }

        // Low health: disengage earlier when several enemies are nearby.
        int near_enemies = 0;
        for (const Player* p : enemies)
            if (cheb(me.x, me.y, p->x, p->y) <= 7) ++near_enemies;
        int retreat_hp = near_enemies >= 2 ? 40 : near_enemies == 1 ? 30 : 22;
        if (me.hp <= retreat_hp && target && target_dist <= 9) {
            int step = path_step(e, me, [&](int x, int y) {
                return cheb(x, y, target->x, target->y) >= 8 && cellHazard(e, x, y, me.seat, 20) < 45;
            });
            if (step >= 0)
                consider(best, player::move(step), 22 + (retreat_hp - me.hp) * 0.22, "retreat");
        }

        // Early 3v3 fights are lost by feeding one at a time. If both teammates are far away,
        // close up before chasing a distant target into three opponents.
        if (target && e.tick < 180 && target_dist > 5) {
            int ally_d = INF;
            int asx = -1, asy = -1;
            for (const Player& q : e.players) {
                if (!q.alive || q.team != me.team || q.seat == me.seat) continue;
                int d = cheb(me.x, me.y, q.x, q.y);
                if (d < ally_d) { ally_d = d; asx = q.x; asy = q.y; }
            }
            if (ally_d > 7 && asx >= 0) {
                int step = path_step(e, me, [&](int x, int y) {
                    return cheb(x, y, asx, asy) <= 3 &&
                           cellHazard(e, x, y, me.seat, 10) < 80;
                });
                if (step >= 0) consider(best, player::move(step), 15, "regroup");
            }
        }

        // Draw an existing element if standing at a source and below a useful amount.
        int refill = me.chan_el >= 0 ? -1 : low_element_to_refill(e, me);
        bool damage_ammo = me.energy(BOLT) >= e.R.cost[BOLT] || me.energy(FIRE) >= e.R.flame_cost ||
                           me.energy(WATER) >= e.R.jet_cost ||
                           (me.energy(WIND) >= 1 && target && target_dist <= 3);
        double supply_boost = damage_ammo ? 0 : 12;
        int minimum_ammo = refill < 0 ? 0
                            : refill == FIRE ? e.R.flame_cost
                            : refill == WATER ? e.R.jet_cost : e.R.cost[refill];
        if (refill >= 0 && source_reachable_near(e, me, refill) && cur_hazard < 60 &&
            !(target && target_dist <= 4 && me.hp < 70) &&
            (!damage_ammo || target_dist > 5 || e.tick < 24 || me.energy(refill) < minimum_ammo)) {
            consider(best, player::draw(refill), 16 + (target_dist > 5 ? 3 : 0) + supply_boost, "draw");
        }

        // Missing elements are a long-term investment, never a reason to leave an even fight with
        // usable initial ammunition. After emptying all attack slots, resupply becomes urgent.
        bool urgent_supply = !damage_ammo;
        int tactical_el = -1;
        if (!urgent_supply && me.chan_el < 0 && me.hp > 35 && (target == nullptr || target_dist >= 4)) {
            int last_el = me.nslots > 0 ? me.slot_el[me.nslots - 1] : -1;
            bool can_replace = me.nslots < e.R.slot_cap || last_el == ICE;
            if (can_replace && me.find_slot(BOLT) < 0) {
                int sd = nearest_source_dist(e, BOLT, me.x, me.y);
                if (sd <= 8) tactical_el = BOLT;
            }
            if (tactical_el < 0 && can_replace && me.find_slot(WIND) < 0) {
                int sd = nearest_source_dist(e, WIND, me.x, me.y);
                if (sd <= 8) tactical_el = WIND;
            }
        }
        int sustain_el = -1;
        if (!urgent_supply && me.nslots < e.R.slot_cap && me.hp > 45 &&
            (!target || target_dist >= 6)) {
            for (int el : {BOLT, WATER, FIRE}) {
                if (me.find_slot(el) >= 0) continue;
                int sd = nearest_source_dist(e, el, me.x, me.y);
                if (sd <= 12) { sustain_el = el; break; }
            }
        }
        int want_el = tactical_el >= 0 ? tactical_el
                      : sustain_el >= 0 ? sustain_el
                      : (me.chan_el < 0 && me.hp > 15 && (urgent_supply || me.nslots < e.R.slot_cap))
                          ? desired_element(e, me) : -1;
        if (want_el >= 0 && !urgent_supply && tactical_el < 0 && sustain_el < 0 &&
            !e.source_near(want_el, me.x, me.y))
            want_el = -1;
        if (want_el >= 0 && (!urgent_supply || tactical_el >= 0 || sustain_el >= 0 ||
                            target == nullptr || target_dist > 2 || me.hp > 35)) {
            if (e.source_near(want_el, me.x, me.y) && me.energy(want_el) < e.R.energy_cap)
                consider(best, player::draw(want_el),
                         tactical_el >= 0 ? 23 : (urgent_supply ? 15 + supply_boost : 19), "new_element");
            else if (urgent_supply || tactical_el >= 0 || sustain_el >= 0) {
                int step = path_step(e, me, [&](int x, int y) { return e.source_near(want_el, x, y); });
                if (step >= 0)
                    consider(best, player::move(step),
                             tactical_el >= 0 ? 17 : sustain_el >= 0 ? 15 : 14 + supply_boost, "seek_element");
            }
        }
        bool low_after_disengage = refill >= 0 && target && target_dist >= 7 &&
                                   me.energy(refill) < minimum_ammo;
        if (want_el < 0 && refill >= 0 && (!damage_ammo || me.hp <= 25 || low_after_disengage)) {
            int step = path_step(e, me, [&](int x, int y) { return e.source_near(refill, x, y); });
            if (step >= 0) {
                double score = 12 + supply_boost + (target_dist > 7 ? 4 : 0) + (me.hp <= 35 ? 5 : 0);
                consider(best, player::move(step), score, "refill");
            }
        }

        // Chase / maintain a useful casting distance.
        if (target) {
            int preferred = 4;
            if (me.energy(BOLT) >= e.R.chain_cost) preferred = e.R.chain_range;
            else if (me.energy(WIND) >= 1) preferred = 3;
            else if (me.energy(WATER) >= e.R.jet_cost) preferred = 4;
            else if (me.energy(FIRE) >= e.R.flame_cost) preferred = 3;
            else if (me.energy(BOLT) >= e.R.cost[BOLT] || me.energy(FIRE) >= e.R.cost[FIRE] ||
                     me.energy(WATER) >= e.R.cost[WATER]) preferred = 4;
            int step = path_step(e, me, [&](int x, int y) {
                int d = cheb(x, y, target->x, target->y);
                if (d > preferred + 1) return false;
                if (ring_floor > 0 && e.layer_of(x, y) < ring_floor) return false;
                if (cellHazard(e, x, y, me.seat, 15) > 55) return false;
                // Prefer a beam line when our best available attack is directional.
                bool only_jet_left = me.energy(BOLT) < e.R.cost[BOLT] &&
                                     me.energy(FIRE) < e.R.cost[FIRE] && me.energy(WATER) >= e.R.jet_cost;
                if ((only_jet_left || target->root > 0) && me.energy(WATER) >= e.R.jet_cost && d <= e.R.jet_range) {
                    bool lined = false;
                    for (int dd = 0; dd < 4 && !lined; ++dd) {
                        for (int k = 1; k <= e.R.jet_range; ++k) {
                            int cx = x + DX[dd] * k, cy = y + DY[dd] * k;
                            if (!e.inside(cx, cy) || e.stops_beam(cx, cy)) break;
                            if (cx == target->x && cy == target->y) { lined = true; break; }
                        }
                    }
                    return lined;
                }
                return d <= std::min(preferred + 1, 6);
            });
            if (step < 0 && ring_floor <= 0) {
                step = path_step(e, me, [&](int x, int y) {
                    return cheb(x, y, target->x, target->y) <= std::max(6, preferred + 2);
                });
            }
            if (step >= 0) {
                double score = 9 + strategic_move_score(e, me, *target, target_dist);
                if (target_dist > 8) score += 4;
                consider(best, player::move(step), score, "chase");
            }
        }

        // If no goal path was found, take the safest neighbouring step rather than standing in danger.
        if (best.score < 5 && me.move_cd <= 1 && me.root <= 1) {
            int d = neighbor_safe_move(e, me, ring_urgent);
            if (d >= 0 && cellHazard(e, me.x + DX[d], me.y + DY[d], me.seat) < cur_hazard + 10)
                consider(best, player::move(d), 6, "safe_step");
        }
    }

    // Under pressure, stop being a stationary mana fountain: queue a sidestep even when the
    // movement cooldown has not expired yet. The intent persists and executes when it reaches 0.
    if (me.chan_el >= 0 && (me.hp <= 70 || (target && target_dist <= 5) || cur_hazard >= 40) &&
        (best.tag == "idle" || best.tag == "draw" || best.tag == "new_element")) {
        int d = neighbor_safe_move(e, me, ring_urgent);
        if (d >= 0) consider(best, player::move(d), 40, "break_draw");
    }

    // A draw channel takes several ticks to pay off. Do not cancel it for chasing or pacing; only a
    // real cast, orb/ring emergency, or retreat is worth breaking it for.
    if (me.chan_el >= 0 && e.source_near(me.chan_el, me.x, me.y) && cur_hazard < 40 &&
        me.energy(me.chan_el) < draw_goal(me.chan_el) && me.hp > 70 &&
        (target == nullptr || target_dist > 5)) {
        bool casting = best.act.find("cast") != nullptr;
        bool important_move = best.tag == "orb" || best.tag == "ring" || best.tag == "retreat" ||
                              best.tag == "seek_element" || best.tag == "safe_step" ||
                              best.tag == "break_draw" || best.tag == "side_orb";
        if (!casting && !important_move) return player::idle();
    }
    // If currently drawing and nothing urgent was chosen, continue the channel explicitly (idle also works).
    if (me.chan_el >= 0 && best.tag == "idle" && cur_hazard < 60) return player::idle();

    std::string final_move = best.act.get_string("move");
    if (!final_move.empty()) {
        int d = dir_from(final_move);
        if (d >= 0) {
            if (d != mem.move_dir) mem.move_since = e.tick;
            mem.move_dir = d;
        }
    }

    if (g.board.max_value() > 0) {
        int kind = 0;
        int sx = target ? target->x : me.x, sy = target ? target->y : me.y;
        if (best.tag == "freeze") kind = 4;
        else if (best.tag == "strike" || best.tag == "strike_water" || best.tag == "tower_strike") kind = 2;
        else if (best.tag == "rain" || best.tag == "backup_rain") kind = 3;
        else if (best.tag == "orb" || best.tag == "side_orb") kind = 5;
        else if (best.tag == "gust") kind = 1;
        else if (best.tag == "retreat") kind = 6;
        if (const Value* xv = best.act.find("x")) if (xv->is_number()) sx = static_cast<int>(xv->num_val);
        if (const Value* yv = best.act.find("y")) if (yv->is_number()) sy = static_cast<int>(yv->num_val);
        if (best.tag == "retreat") {
            std::string md = best.act.get_string("move");
            int d = md.empty() ? -1 : dir_from(md);
            if (d >= 0) { sx = me.x + DX[d]; sy = me.y + DY[d]; }
        }
        if (kind == 0 && me.hp <= 35) kind = 7;
        g.board.set(encode_signal(target ? target->seat : -1, sx, sy, kind, rain_ready_now, g.turn));
    }

    if (std::getenv("BOT_DEBUG") && e.tick % 20 == 0)
        std::cerr << "  -> " << best.tag << " score " << best.score << "\n";
    return best.act;
}

}  // namespace alt

// Final event-driven selection: the proven v3 policy everywhere, except Twin starts
// without fire where the more resource/cautious variant won both tested openings.
elem::Value decide(const player::Game& g) {
    static const bool twin_no_fire = g.rules.map_id == "twin" && g.self().find_slot(FIRE) < 0;
    if (twin_no_fire) return alt::decide_alt(g);
    return decide_v3(g);
}
