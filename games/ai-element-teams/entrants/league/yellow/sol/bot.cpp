#include "player.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

// @element-team-signal {"word":65536,"mask":983040,"text":"集火 {target}","fields":{"target":[20,4,"player"]}}
// @element-team-signal {"word":131072,"mask":983040,"text":"可接降雨"}
// @element-team-signal {"word":196608,"mask":983040,"text":"请求在 ({x},{y}) 接雨，落雷 tick≡{tick}","fields":{"x":[0,5],"y":[5,5],"tick":[10,6]}}
// @element-team-signal {"word":262144,"mask":983040,"text":"范围招预警 ({x},{y})，结算 tick≡{tick}","fields":{"x":[0,5],"y":[5,5],"tick":[10,6]}}
// @element-team-signal {"word":327680,"mask":983040,"text":"避开 ({x},{y})","fields":{"x":[0,5],"y":[5,5]}}

namespace {
using namespace elem;

constexpr double INF = 1e8;
constexpr int NO_DEADLINE = 100000;
constexpr int LOOK = 8;
constexpr int PROFILES = 3;

struct Point {
    int x = 0, y = 0;

    bool operator==(Point b) const { return x == b.x && y == b.y; }
    bool operator!=(Point b) const { return !(*this == b); }
};

Point at(const Player& p) { return {p.x, p.y}; }
Point step(Point p, int d) { return {p.x + DX[d], p.y + DY[d]}; }
int gap(Point a, Point b) { return cheb(a.x, a.y, b.x, b.y); }
int taxi(Point a, Point b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y); }
int sign(int x) { return (x > 0) - (x < 0); }
bool inside(const Engine& e, Point p) { return e.inside(p.x, p.y); }
bool walkable(const Engine& e, Point p) { return e.passable(p.x, p.y); }
const Cell& tile(const Engine& e, Point p) { return e.cell(p.x, p.y); }
int cell_id(const Engine& e, Point p) { return e.idx(p.x, p.y); }
Point point(const Engine& e, int i) { return {i % e.w, i / e.w}; }
int ring_deadline(const Engine& e, Point p) {
    const int layer = e.layer_of(p.x, p.y);
    return layer <= e.last_ring_layer() ? e.ring_tick(layer) : NO_DEADLINE;
}

int axis(Point a, Point b) {
    if (a.x == b.x && a.y != b.y) return b.y > a.y ? 2 : 0;
    if (a.y == b.y && a.x != b.x) return b.x > a.x ? 1 : 3;
    return -1;
}

int move_wait(const Player& p) {
    return std::max({0, p.move_cd - 1, p.stun - 1, p.root - 1});
}

int move_cost(const Engine& e, Point p) {
    return e.is_water(p.x, p.y) ? e.R.water_move_ticks : e.R.move_ticks;
}

double charge_value_factor(const Rules& r, const Player& p, int tick) {
    const int holding = tick - p.charge_start;
    const int grace = r.spear_max + 2 * r.decision_ticks;
    return std::clamp(1.0 - std::max(0, holding - grace) / (6.0 * r.decision_ticks), 0.06, 1.0);
}

enum { WAIT = -1, MOVE = -2, DRAW = -3, CHARGE = -4 };

struct Action {
    int kind = WAIT, x = 0, y = 0, power = 0;
    int move_dir = -1;

    Point aim() const { return {x, y}; }
    Value json() const {
        switch (kind) {
            case WAIT: return player::idle();
            case MOVE: return player::move(x);
            case DRAW: return player::draw(x);
            case CHARGE: return player::charge();
            case SK_GUST: return player::gust(power);
            case SK_CHAIN: return player::chain(x);
            case SK_FREEZE: return player::freeze(x, y, power);
            case SK_FLAME: return player::flame(x, move_dir);
            case SK_JET: case SK_SHIELD: case SK_STEER: return player::cast_dir(kind, x);
            default: return player::cast_at(kind, x, y);
        }
    }
};

enum SignalKind { FOCUS = 1, RAIN_READY = 2, REQUEST_RAIN = 3, INCOMING = 4, AVOID = 5 };

struct Signal {
    int kind = 0;
    Point target;
    int tick = 0;
    int seat = 15;

    static Signal read(int word) {
        return {(word >> 16) & 15, {word & 31, (word >> 5) & 31}, (word >> 10) & 63, (word >> 20) & 15};
    }

    int word() const {
        return target.x | (target.y << 5) | ((tick & 63) << 10) | (kind << 16) | (seat << 20);
    }
};

struct Trace {
    Point last, previous;
    std::array<double, 4> heading{};
    int cooldown = 0;
    double mobility = 0.60;
    int still = 0;
};

struct Memory {
    std::vector<Trace> trace;
    std::vector<int> words, word_tick;
    int focus = -1;

    void update(const player::Game& g) {
        const auto& e = g.e;
        if (g.turn == 0 || trace.size() != e.players.size()) {
            trace.assign(e.players.size(), {});
            words.assign(g.rules.team_size, 0);
            word_tick.assign(g.rules.team_size, -NO_DEADLINE);
            focus = -1;
            for (const Player& p : e.players) {
                Trace& t = trace[p.seat];
                t.last = t.previous = at(p);
                t.cooldown = p.move_cd;
            }
        }
        for (const Player& p : e.players) {
            Trace& t = trace[p.seat];
            for (double& v : t.heading) v *= 0.78;
            if (at(p) != t.last) {
                int d = taxi(t.last, at(p)) == 1 ? axis(t.last, at(p)) : -1;
                if (d >= 0 && p.move_cd >= e.R.move_ticks - e.R.decision_ticks + 1) {
                    t.heading[d] += 0.70;
                    t.mobility += (1.0 - t.mobility) * 0.27;
                }
                t.previous = t.last;
                t.still = 0;
            } else if (p.stun <= 1 && p.root <= 1 && t.cooldown <= e.R.decision_ticks) {
                t.mobility *= 0.86;
                ++t.still;
            }
            t.last = at(p);
            t.cooldown = p.move_cd;
        }
        for (int slot = 0; slot < g.rules.team_size; ++slot) {
            int word = g.board.get(slot);
            if (words[slot] == word) continue;
            words[slot] = word;
            word_tick[slot] = e.tick;
        }
    }
};

struct Ground {
    std::array<int, 4> next{};
    int seat = -1, source = 0, water = -1, deadline = NO_DEADLINE;
    int exits = 0, pits = 0;
    bool pass = false;
    double cost = INF;
};

struct Field {
    const Engine& e;
    const Player& me;
    std::vector<Ground> g;
    std::vector<int> allies, enemies, towers, latest, wet_exit;
    std::vector<double> water_threat, from_me, from_orb, to_goal;
    std::array<double, EL_COUNT> unit{};
    int mine, orb, focus = -1, goal = -1, closest = 99, wait_orb, orb_runner = -1;
    int ally_rain = -1;
    bool has_pits = false;
    double drive = 1.0;
    Point home;

    Field(const player::Game& game, const Memory& memory)
        : e(game.e), me(game.self()), g(e.cells.size()), latest(g.size(), -NO_DEADLINE),
          wet_exit(g.size(), 50), water_threat(g.size(), 0), mine(cell_id(e, at(me))),
          orb(e.idx(e.orb_x(), e.orb_y())),
          wait_orb(e.orb_here ? 0 : std::max(0, e.orb_next - e.tick)), home(at(me)) {
        const int physical = e.spawn_order[game.team];
        const int anchor = e.R.anchor_index(physical);
        if (anchor >= 0 && anchor < static_cast<int>(e.R.anchors.size())) {
            const auto [x, y] = e.R.anchors[anchor];
            home = {x, y};
        }
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            g[cell_id(e, at(p))].seat = p.seat;
            if (p.team == me.team) allies.push_back(p.seat);
            else {
                enemies.push_back(p.seat);
                closest = std::min(closest, gap(at(me), at(p)));
            }
        }
        for (int i = 0; i < size(); ++i) {
            const Point p = point(e, i);
            Ground& here = g[i];
            here.pass = walkable(e, p);
            here.deadline = ring_deadline(e, p);
            for (int d = 0; d < 4; ++d) {
                Point q = step(p, d);
                here.next[d] = inside(e, q) ? cell_id(e, q) : -1;
                if (walkable(e, q) && tile(e, q).t != MAGMA) ++here.exits;
                if (inside(e, q) && tile(e, q).t == PIT) ++here.pits;
            }
            const Cell& c = e.cells[i];
            if (c.t == TOWER) towers.push_back(i);
            has_pits = has_pits || c.t == PIT;
            int bits = 0;
            if (c.t == MAGMA) bits |= 1 << e.magma_source(p.x, p.y);
            else if (c.t == BRAZIER || c.burn > 0) bits |= 1 << FIRE;
            if (e.is_water(c)) bits |= 1 << WATER;
            if (c.t == PYLON) bits |= 1 << BOLT;
            if (c.t == CRYSTAL || c.ice > 0 || c.wall > 0) bits |= 1 << ICE;
            if (c.t == VENT) bits |= 1 << WIND;
            if (bits != 0) {
                for (int dy = -e.R.draw_reach; dy <= e.R.draw_reach; ++dy)
                    for (int dx = -e.R.draw_reach; dx <= e.R.draw_reach; ++dx)
                        if (inside(e, {p.x + dx, p.y + dy})) g[e.idx(p.x + dx, p.y + dy)].source |= bits;
            }
            if (!here.pass) continue;
            here.cost = move_cost(e, p);
            if (c.t == MAGMA) here.cost += 48;
            else if (c.burn > 0) here.cost += 4.0 + 0.26 * std::min(22, c.burn);
            if (here.seat >= 0 && here.seat != me.seat) here.cost += 7.0;
            if (here.deadline - e.tick < 22) here.cost += 0.18 * std::max(0, 22 + e.tick - here.deadline);
        }
        unit = {1.10, has_pits ? 1.08 : 0.84, 1.42, 0.62, has_pits ? 1.15 : 0.91};
        if (e.ring_layer >= 5) unit[WIND] += 0.24;
        mark_water();
        choose_focus(game, memory);
        plan_route();
    }

    int size() const { return static_cast<int>(g.size()); }
    bool team_protocol(const player::Game& game) const {
        return game.rules.team_size > 1 && game.board.bits() == 24 && e.players.size() <= 16 &&
               e.w <= 32 && e.h <= 32;
    }

    void mark_water() {
        std::vector<int> queue;
        queue.reserve(g.size());
        for (int i = 0; i < size(); ++i) {
            if (g[i].water >= 0 || !e.is_water(e.cells[i])) continue;
            g[i].water = i;
            queue.assign(1, i);
            for (size_t j = 0; j < queue.size(); ++j) {
                const int u = queue[j];
                if (g[u].exits > 0) {
                    for (int v : g[u].next) {
                        if (v >= 0 && g[v].pass && e.cells[v].t != MAGMA && !e.is_water(e.cells[v])) {
                            wet_exit[u] = 1;
                            break;
                        }
                    }
                }
                for (int v : g[u].next) {
                    if (v < 0 || g[v].water >= 0 || !e.is_water(e.cells[v])) continue;
                    g[v].water = i;
                    queue.push_back(v);
                }
            }
            // Relax only this component. There are few cells away from all its shores.
            for (int k = 0; k < 5; ++k)
                for (int u : queue)
                    for (int v : g[u].next)
                        if (v >= 0 && g[v].water == i) wet_exit[u] = std::min(wet_exit[u], wet_exit[v] + 1);
            for (int n : enemies) {
                const Player& p = e.players[n];
                const int pi = cell_id(e, at(p));
                const bool charged = p.charging && p.charge >= e.R.spear_min;
                const bool can_strike = p.energy(BOLT) >= e.R.cost[BOLT];
                const bool can_reload = (g[pi].source & (1 << BOLT)) != 0;
                if (!charged && !can_strike && !can_reload) continue;
                if (g[pi].water == i && wet_exit[pi] > 1) continue;
                for (int u : queue) {
                    const int reach = charged ? e.R.spear_range(p.charge) : e.R.range[BOLT];
                    if (gap(at(p), point(e, u)) > reach) continue;
                    water_threat[i] += charged ? 1.14 : can_strike ? 1.0 : 0.62;
                    break;
                }
            }
        }
    }

    void choose_focus(const player::Game& game, const Memory& memory) {
        std::vector<double> votes(e.players.size(), 0.0);
        if (team_protocol(game)) {
            for (int seat : allies) {
                if (seat == me.seat) continue;
                const Player& sender = e.players[seat];
                int slot = seat % game.rules.team_size;
                Signal s = Signal::read(memory.words[slot]);
                if (e.tick - memory.word_tick[slot] > 6 || ((e.tick - s.tick) & 63) > 6) continue;
                if (s.kind == FOCUS && s.seat < static_cast<int>(e.players.size())) {
                    const Player& q = e.players[s.seat];
                    if (q.alive && q.team != me.team && gap(s.target, at(q)) <= 2 && gap(at(me), at(q)) <= 10)
                        votes[q.seat] += 2.8;
                } else if (s.kind == RAIN_READY && sender.cd <= e.R.decision_ticks + 1 &&
                           sender.stun <= e.R.decision_ticks + 1 && sender.energy(WATER) >= e.R.rain_cost &&
                           gap(s.target, at(sender)) <= 2) {
                    if (ally_rain < 0 || sender.slot == 1) ally_rain = seat;
                }
            }
        }
        double best = -INF;
        for (int n : enemies) {
            const Player& p = e.players[n];
            const int d = gap(at(me), at(p));
            int support = d + 2;
            for (int ally : allies)
                if (ally != me.seat) support = std::min(support, gap(at(e.players[ally]), at(p)));
            double score = -1.32 * d - 0.54 * support + 0.113 * (e.R.hp - p.hp) + votes[n];
            if (d <= closest + 2) score += 1.8;
            if (d <= 7 && p.hp <= 38) score += 3.0;
            if (n == memory.focus) score += 1.25;
            if (p.root > 2 || p.stun > 2) score += 1.35;
            if (score > best) {
                best = score;
                focus = n;
            }
        }
    }

    double water_risk(int i) const {
        const int comp = g[i].water;
        if (comp < 0) return 0;
        return std::min(2.6, water_threat[comp]) * (2.05 + 1.83 * std::min(5, wet_exit[i]));
    }

    std::vector<double> path(int start, bool reverse, bool race = false) const {
        std::vector<double> dist(g.size(), INF);
        using Node = std::pair<double, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        open.emplace(0, start);
        dist[start] = 0;
        while (!open.empty()) {
            auto [cost, u] = open.top();
            open.pop();
            if (cost != dist[u]) continue;
            for (int v : g[u].next) {
                if (v < 0 || !g[v].pass) continue;
                int into = reverse ? u : v;
                double edge = g[into].cost + 0.45 * water_risk(into);
                if (race) {
                    const Cell& c = e.cells[into];
                    edge = (e.is_water(c) ? e.R.water_move_ticks : e.R.move_ticks) +
                           (c.t == MAGMA ? 52.0 : c.burn > 0 ? 2.5 : 0.0);
                } else if (!reverse && u == mine && g[v].seat >= 0) {
                    edge += 6.0;
                }
                if (!reverse && v != mine && e.cells[v].t != MAGMA && g[v].deadline <= e.tick + cost + 1.0)
                    edge += 32.0;
                if (cost + edge >= dist[v]) continue;
                dist[v] = cost + edge;
                open.emplace(dist[v], v);
            }
        }
        return dist;
    }

    void deadlines() {
        std::priority_queue<std::pair<int, int>> open;
        if (g[orb].pass && e.cells[orb].t != MAGMA) {
            latest[orb] = g[orb].deadline;
            open.emplace(latest[orb], orb);
        } else {
            for (int i = 0; i < size(); ++i) {
                if (!g[i].pass || gap(point(e, i), point(e, orb)) > 2 || e.cells[i].t == MAGMA) continue;
                latest[i] = g[i].deadline;
                open.emplace(latest[i], i);
            }
        }
        while (!open.empty()) {
            auto [time, u] = open.top();
            open.pop();
            if (time != latest[u]) continue;
            const int speed = move_cost(e, point(e, u)) + e.R.decision_ticks - 1;
            for (int v : g[u].next) {
                if (v < 0 || !g[v].pass || e.cells[v].t == MAGMA) continue;
                int limit = std::min(g[v].deadline, time - speed);
                if (limit <= latest[v]) continue;
                latest[v] = limit;
                open.emplace(limit, v);
            }
        }
    }

    double deadline_cost(int id, int tick, int locked = 0) const {
        if (e.cells[id].t == MAGMA) return 34.0;
        int left = (latest[id] == -NO_DEADLINE ? g[id].deadline : latest[id]) - tick - locked;
        return 0.64 * std::clamp(23 - left, 0, 70);
    }

    double bar(int el, int en) const {
        if (en <= 0) return 0;
        return unit[el] * (1.05 + 0.78 * std::min(7, en) + 0.48 * std::max(0, en - 7));
    }

    double draw_gain(int el, int refill) const {
        const int before = me.energy(el);
        double value = bar(el, std::min(e.R.energy_cap, before + refill * e.R.draw_per_tick)) - bar(el, before);
        if (me.find_slot(el) < 0 && me.nslots >= e.R.slot_cap)
            value -= 1.12 * bar(me.slot_el[me.nslots - 1], me.slot_en[me.nslots - 1]);
        if (el == me.chan_el) value += 0.55;
        return value;
    }

    bool armed(const Player& p) const {
        return p.energy(FIRE) >= e.R.flame_cost || p.energy(BOLT) >= e.R.cost[BOLT] ||
               p.energy(WIND) >= 1 || p.energy(WATER) >= e.R.jet_cost || p.charge >= e.R.spear_min;
    }

    double stock(const Player& p) const {
        if (!p.alive) return 0;
        double score = 0;
        for (int i = 0; i < p.nslots; ++i) score += bar(p.slot_el[i], p.slot_en[i]);
        if (armed(p)) score += 1.9;
        if (wait_orb <= 24) score += 0.72 * p.nslots;
        if (p.charging && closest <= 12) {
            const double reserve = unit[BOLT] * (0.85 * std::min(6, p.charge) + 0.47 * std::max(0, p.charge - 6));
            score += charge_value_factor(e.R, p, e.tick) * (reserve + (p.charge >= e.R.spear_min ? 0.8 : 0.0));
        }
        return score;
    }

    bool clear_axis(Point a, Point b) const {
        const int d = axis(a, b);
        if (d < 0) return false;
        for (a = step(a, d); a != b; a = step(a, d))
            if (e.stops_beam(a.x, a.y) || g[cell_id(e, a)].seat >= 0) return false;
        return true;
    }

    void plan_route() {
        deadlines();
        from_me = path(mine, false);
        from_orb = path(orb, true, true);
        double best_runner = INF;
        for (int seat : allies) {
            const Player& p = e.players[seat];
            double eta = from_orb[cell_id(e, at(p))] + move_wait(p);
            eta += 0.065 * (p.hp - e.R.hp) + (p.slot == 1 ? -0.65 : 0.0);
            if (eta < best_runner) {
                best_runner = eta;
                orb_runner = seat;
            }
        }
        const bool armed_now = armed(me);
        const bool racing = orb_runner == me.seat && wait_orb <= std::min(96.0, from_orb[mine] + 26.0);
        const bool late_ring = deadline_cost(mine, e.tick, move_wait(me)) > 9.0;
        drive = late_ring ? 1.46 : racing ? 1.22 : 0.87;
        const Point c = point(e, orb);
        const Point q = focus >= 0 ? at(e.players[focus]) : c;
        const int ideal = me.energy(FIRE) >= e.R.flame_cost || me.energy(WATER) >= e.R.jet_cost ? 3 : 5;
        const bool wounded = me.hp <= 46;
        const double orb_pull = racing ? (wait_orb <= 18 ? 0.49 : 0.39) : wait_orb <= 24 ? 0.20 : 0.14;
        const double max_route = std::min(130.0, std::max(30.0, from_orb[mine] + 15.0));
        double best = -INF;
        for (int i = 0; i < size(); ++i) {
            const double travel = from_me[i];
            if (travel > max_route || !g[i].pass || (i != mine && e.cells[i].t == MAGMA)) continue;
            if (i != mine && g[i].deadline < e.tick + travel + 4) continue;
            if (i != mine && i != orb && g[i].seat >= 0) continue;
            const Point p = point(e, i);
            const Cell& cell = e.cells[i];
            double value = -0.19 * travel - deadline_cost(i, e.tick + static_cast<int>(travel));
            value -= orb_pull * std::min(from_orb[i], 110.0);
            value += 0.55 * std::min(3, g[i].exits);
            value -= (cell.burn > 0 ? 6.0 : 0.0) + (cell.t == MAGMA ? 40.0 : 0.0);
            value -= 0.86 * water_risk(i) + (g[i].water >= 0 ? 1.4 : 0.0);
            if (racing) {
                const double eta = std::max(0.0, travel + move_wait(me));
                if (i == orb && (e.orb_here || wait_orb <= eta + 17))
                    value += 8.0 + 0.04 * std::max(0, e.R.orb_max_hp - me.hp);
                if (g[i].pits > 0) value -= 0.40 * g[i].pits;
            } else if (allies.size() > 1) {
                int friend_gap = 99;
                for (int ally : allies)
                    if (ally != me.seat) friend_gap = std::min(friend_gap, gap(p, at(e.players[ally])));
                if (closest <= 9 && travel <= 18) {
                    value -= friend_gap <= 1 ? 2.5 : 0.0;
                    value -= 0.63 * std::max(0, friend_gap - 6);
                }
                if (wait_orb < 28 && i == orb && orb_runner != me.seat) value -= 8.0;
                if (e.tick < e.R.orb_first + 12 && gap(p, c) <= 6) {
                    const int lateral = (p.y - c.y) * sign(home.x - c.x) - (p.x - c.x) * sign(home.y - c.y);
                    const int lane = me.slot == 0 ? -3 : me.slot == 1 ? 0 : 3;
                    value -= 0.41 * std::abs(lateral - lane);
                }
            }
            if (focus >= 0) {
                const int d = gap(p, q);
                const double attack = std::max(0.0, 5.2 - std::abs(d - ideal) * 0.96);
                if (armed_now) value += (racing ? 0.76 : 1.22) * attack;
                if (d <= std::max(e.R.flame_range, e.R.jet_range) && d > 0 &&
                    (me.energy(FIRE) >= e.R.flame_cost || me.energy(WATER) >= e.R.jet_cost) && clear_axis(p, q))
                    value += wounded ? 1.35 : 4.0;
                if (d <= 2 && !racing) value -= wounded ? 5.2 : armed_now ? 0.8 : 3.0;
                if (d <= 5 && e.players[focus].hp <= 35) value += 1.6;
                double crowd = 0;
                for (int n : enemies)
                    if (n != focus && gap(p, at(e.players[n])) <= 4) crowd += 1.12;
                value -= crowd * (wounded ? 1.9 : 0.78);
            }
            if (me.burning > 0) {
                int douse = g[i].water >= 0 ? 0 : 5;
                for (int v : g[i].next)
                    if (v >= 0 && g[v].water >= 0) douse = std::min(douse, 2);
                value -= (wounded ? 0.74 : 0.51) * std::min(static_cast<double>(me.burning), travel + douse * 3.0);
            }
            double supply = 0;
            for (int el = 0; el < EL_COUNT; ++el)
                if (g[i].source & (1 << el)) supply = std::max(supply, draw_gain(el, 9));
            value += supply * (racing && wait_orb < from_orb[mine] + 10 ? 0.34 : armed_now ? 0.91 : 1.48);
            for (const SideOrb& s : e.side_orbs) {
                if (s.x == p.x && s.y == p.y && (s.here || (s.next_tick >= 0 && s.next_tick - e.tick <= travel + 10))) {
                    int missing = 0;
                    for (int k = 0; k < me.nslots; ++k) missing += e.R.energy_cap - me.slot_en[k];
                    value += std::min(17.0, 0.68 * missing);
                }
            }
            value += i == mine ? 0.16 : 0.0;
            if (value > best) {
                best = value;
                goal = i;
            }
        }
        if (goal < 0) goal = mine;
        to_goal = path(goal, true);
    }

    double progress(Point p) const {
        const int i = cell_id(e, p);
        if (to_goal[mine] >= INF || to_goal[i] >= INF) return 0;
        return std::clamp((to_goal[mine] - to_goal[i]) / e.R.move_ticks, -5.0, 5.0);
    }
};

double push_damage(const Engine& e, const Player& p, Point from, int dx, int dy,
                   int count, int impact, int eta, bool jet_or_ball = false) {
    if (p.root > eta + 1 || (dx == 0 && dy == 0)) return 0;
    Point there = from;
    int moved = 0;
    for (; moved < count; ++moved) {
        const Point next{there.x + dx, there.y + dy};
        if (inside(e, next) && tile(e, next).t == PIT) {
            if (p.pit_safe <= eta + 1) return e.R.pit_damage + 3.0;
            if (jet_or_ball) break;
        }
        if (!walkable(e, next)) break;
        const int occupied = e.player_at(next.x, next.y);
        if (occupied >= 0 && occupied != p.seat) break;
        there = next;
    }
    const Point block{there.x + dx, there.y + dy};
    const bool immune_pit = jet_or_ball && inside(e, block) && tile(e, block).t == PIT && p.pit_safe > eta + 1;
    double damage = (immune_pit ? 0 : count - moved) * impact;
    const Cell& c = tile(e, there);
    if (c.t == MAGMA || ring_deadline(e, there) <= e.tick + eta + 1)
        damage += e.R.ring_dpt * (2.1 + 1.6 * std::max(0, e.ring_layer - 1 - e.layer_of(there.x, there.y)));
    else if (c.burn > eta) damage += std::min(3, c.burn - eta) * e.R.fire_dpt;
    return damage;
}

bool short_line(const Engine& e, Point from, Point end, bool occupied) {
    const int d = axis(from, end);
    if (d < 0) return false;
    for (from = step(from, d); from != end; from = step(from, d))
        if (e.stops_beam(from.x, from.y) || (occupied && e.player_at(from.x, from.y) >= 0)) return false;
    return true;
}

bool spear_line(const Engine& e, Point from, Point end) {
    Shot shot;
    shot.x0 = from.x;
    shot.y0 = from.y;
    shot.x = end.x;
    shot.y = end.y;
    for (int k = 1; k < shot.len(); ++k) {
        auto [x, y] = shot.at(k);
        if (e.stops_beam(x, y) || e.player_at(x, y) >= 0) return false;
    }
    return from != end;
}

bool falls_on(const Engine& e, Point tower, Point source, Point target) {
    if (tower == target) return true;
    if (source == tower) return gap(tower, target) <= 3;
    const int d = Engine::face_towards(source.x, source.y, tower.x, tower.y);
    int forward = (target.x - tower.x) * DX[d] + (target.y - tower.y) * DY[d];
    int across = (target.x - tower.x) * DY[d] - (target.y - tower.y) * DX[d];
    if (forward < 1 || forward > e.R.tower_fall || std::abs(across) > (e.R.tower_fall_width >= 3 ? 1 : 0))
        return false;
    for (int k = 0; k < forward; ++k) {
        tower = step(tower, d);
        if (e.stops_beam(tower.x, tower.y)) return false;
    }
    return !e.stops_beam(target.x, target.y);
}

bool future_water(const Engine& e, Point p, int eta) {
    const auto& c = tile(e, p);
    if (c.t == LAKE && c.ice <= eta + 1) return true;
    if (!Engine::icy_ground(c.t) || c.ice > eta + 1 || c.wall > eta + 1) return false;
    if (c.puddle > eta) return true;
    for (const Rain& r : e.rains)
        if (r.t0 <= e.tick + eta && r.end > e.tick + eta && gap(p, {r.x, r.y}) <= e.R.rain_radius)
            return true;
    for (const Shot& s : e.shots)
        if (s.skill == SK_WATERBALL && s.t1 <= e.tick + eta && gap(p, {s.x, s.y}) <= e.R.water_radius)
            return true;
    return false;
}

double impending(const Field& f, const Engine& e, const Player& p, Point pos, int arrival, int next_move,
                 bool anticipate_rain) {
    const auto& r = e.R;
    const Cell& c = tile(e, pos);
    const int until = std::clamp(next_move, arrival, 9);
    const int span = std::max(1, until - arrival + 1);
    const int deadline = ring_deadline(e, pos) - e.tick;
    double loss = 0;
    if (c.t == MAGMA || deadline <= until)
        loss += r.ring_dpt * (c.t == MAGMA ? span : until - std::max(arrival, deadline) + 1);
    if (c.burn > arrival) loss += r.fire_dpt * std::min(span, c.burn - arrival);
    else if (c.t == GRASS) {
        for (int d = 0; d < 4; ++d) {
            Point q = step(pos, d);
            if (!inside(e, q)) continue;
            const Cell& n = tile(e, q);
            if (n.t == MAGMA || (n.burn > 0 && n.age + until >= r.spread_after)) {
                loss += 2.7;
                break;
            }
        }
    }
    if (p.burning > arrival && e.is_water(c)) loss -= 0.63 * std::min(12, p.burning - arrival);
    for (const Shot& s : e.shots) {
        const Point aim{s.x, s.y};
        const int eta = s.t1 - e.tick;
        const int g = gap(pos, aim);
        if (s.skill == SK_SPEAR) {
            if (s.owner == p.seat) continue;
            const int pos_water = f.g[cell_id(e, pos)].water;
            const int aim_water = f.g[cell_id(e, aim)].water;
            const bool connected = pos_water >= 0 && pos_water == aim_water;
            if (!connected && taxi(pos, aim) > 2 * s.len() + 2) continue;
            const int start = std::max(0, s.t0 + 1 - e.tick);
            for (int j = s.pos + 1; j <= s.len(); ++j) {
                const int when = start + (j - s.pos - 1) / std::max(1, s.speed);
                if (when > until + 1) break;
                auto [x, y] = s.at(j);
                if (e.stops_beam(x, y)) break;
                if (when >= arrival && (pos == Point{x, y} ||
                    (j == s.len() && (connected || g <= 3) && e.is_water(c) && e.is_water(x, y)))) {
                    const double hurt = pos == Point{x, y} ? s.dmg :
                                        (connected ? r.zap_damage_at(s.dmg, taxi(pos, aim)) : 0.56 * s.dmg);
                    loss += hurt * (when <= until ? 1.0 : 0.60);
                    break;
                }
            }
            continue;
        }
        if (eta < arrival || eta > until + 2) continue;
        const double weight = eta <= until ? 1.0 : 0.49;
        if (s.skill == SK_STRIKE) {
            double damage = 0;
            if (g == 0) {
                damage = r.strike_damage + 2.0;
            } else if (future_water(e, pos, eta) && future_water(e, aim, eta)) {
                const int a = f.g[cell_id(e, pos)].water;
                const int b = f.g[cell_id(e, aim)].water;
                if (a >= 0 && a == b) damage = r.zap_damage_at(r.zap_damage, taxi(pos, aim)) + 1.5;
                else if (g <= 3) damage = 0.70 * r.zap_damage;
            }
            if (anticipate_rain && g <= 4 && eta >= r.rain_delay && Engine::icy_ground(c.t) &&
                p.team != e.players[s.owner].team) {
                const int enemy_team = e.players[s.owner].team;
                for (const Player& caster : e.players) {
                    if (!caster.alive || caster.team != enemy_team || caster.energy(WATER) < r.rain_cost ||
                        caster.cd > eta - r.rain_delay + 1 || caster.stun > eta - r.rain_delay + 1 ||
                        gap(at(caster), aim) > r.rain_range + r.rain_radius) continue;
                    damage = std::max(damage, (g <= 2 ? 0.65 : 0.33) * r.zap_damage);
                    break;
                }
            }
            loss += weight * damage;
        } else if (s.skill == SK_FIREBALL && g <= r.fire_radius) {
            if (g == 0) loss += weight * (r.fire_hit_damage + (p.wet > eta ? 0.0 : 6.0));
            if (Engine::icy_ground(c.t) && !future_water(e, pos, eta) && c.ice <= eta)
                loss += weight * (3.0 + r.fire_dpt * std::max(0, until - eta + 1));
        } else if (s.skill == SK_WATERBALL && g <= r.water_push_radius) {
            double hit = g == 0 ? r.water_hit_damage : r.water_splash_damage;
            int dx = sign(pos.x - aim.x), dy = sign(pos.y - aim.y);
            if (g == 0 && aim != Point{s.x0, s.y0}) {
                int d = Engine::face_towards(s.x0, s.y0, aim.x, aim.y);
                dx = DX[d];
                dy = DY[d];
            }
            hit += push_damage(e, p, pos, dx, dy, r.water_push, r.water_impact, eta, true);
            loss += weight * hit;
        } else if (s.skill == SK_ICEBALL && g <= r.ice_ball_radius) {
            loss += weight * ((g == 0 ? r.ice_ball_damage : 0) + (p.root_safe > eta ? 0 : 4.2));
        }
    }
    for (const PendingFreeze& a : e.pending_freezes) {
        const int eta = a.due - e.tick;
        if (eta < arrival || eta > until + 1 || p.root_safe > eta + 1 || p.root > eta + 1) continue;
        const Point aim{a.x, a.y};
        const int d = gap(pos, aim);
        const int water = f.g[cell_id(e, pos)].water;
        const bool same_water = water >= 0 && f.g[cell_id(e, aim)].water == water;
        if (d == 0 || (d <= 1 && (p.wet > eta || future_water(e, pos, eta)))) loss += 12.5;
        else if (same_water && taxi(pos, aim) <= 1 + a.power) loss += 6.0;
    }
    for (const Tornado& t : e.tornadoes) {
        Point center{t.x, t.y};
        if (gap(center, pos) > r.tornado_radius + 4) continue;
        for (int now = t.next_move; now < t.end && now <= e.tick + until + 1; now += r.tornado_move) {
            const Point moved = t.heading >= 0 ? step(center, t.heading) : center;
            if (walkable(e, moved)) center = moved;
            if (now < e.tick + arrival || gap(center, pos) > r.tornado_radius) continue;
            double harm = t.kind == TK_FIRE ? r.tornado_fire_damage + 6.0 :
                          t.kind == TK_STORM ? r.storm_damage : r.tornado_damage + 1.2;
            if (p.root <= now - e.tick + 1 && p.tornado_push_safe <= now - e.tick + 1) {
                Player v = p;
                v.x = pos.x;
                v.y = pos.y;
                v.pit_safe = std::max(0, p.pit_safe - (now - e.tick + 1));
                Tornado proxy = t;
                proxy.x = center.x;
                proxy.y = center.y;
                int to = e.throw_target(proxy, v);
                if (to >= 0) {
                    if (e.cells[to].t == PIT) harm += r.pit_damage;
                    else if (e.cells[to].t == MAGMA) harm += 2.5 * r.ring_dpt;
                }
            }
            loss += harm * (now <= e.tick + until ? 1.0 : 0.6);
            break;
        }
    }
    for (int id : f.towers) {
        const Cell& t = e.cells[id];
        if (t.t != TOWER || t.burn <= 0 || r.tower_burn <= 0) continue;
        const int eta = (t.hp + r.tower_burn - 1) / r.tower_burn - 1;
        if (eta < arrival || eta > until + 1) continue;
        Point source = t.owner >= 0 && e.players[t.owner].alive ? at(e.players[t.owner]) : point(e, id);
        if (falls_on(e, point(e, id), source, pos)) loss += 0.82 * r.collapse_damage;
    }
    return loss;
}

double position_threat(const Field& f, const Engine& e, const Player& p, Point pos) {
    const Rules& r = e.R;
    const int id = cell_id(e, pos);
    const bool wet_ground = e.is_water(pos.x, pos.y);
    double threat = wet_ground ? f.water_risk(id) : 0.0;
    double biggest = 0;
    int crowd = 0;
    for (int n : f.enemies) {
        const Player& q = e.players[n];
        if (!q.alive || q.stun > 3) continue;
        const Point other = at(q);
        const int d = gap(pos, other);
        if (d == 0 || d > 9) continue;
        if (d <= 4) ++crowd;
        double v = 0.0;
        const int power = std::min(r.gust_max, q.energy(WIND));
        if (power > 0 && d <= r.gust_radius(power) && p.root <= 2) {
            double hit = push_damage(e, p, pos, sign(pos.x - other.x), sign(pos.y - other.y),
                                     r.gust_radius(power) + 1 - d, r.gust_impact, 0);
            v = std::max(v, hit * (hit >= p.hp ? 0.53 : 0.27));
        }
        const int dir = axis(other, pos);
        if (dir >= 0 && d <= std::max(r.jet_range, r.flame_range) && short_line(e, other, pos, true)) {
            if (d <= r.flame_range && q.energy(FIRE) >= r.flame_cost)
                v = std::max(v, wet_ground ? 1.8 : p.wet > 1 ? 3.1 : 5.2);
            if (d <= r.jet_range && q.energy(WATER) >= r.jet_cost) {
                double hit = r.jet_damage + push_damage(e, p, pos, DX[dir], DY[dir], r.jet_push, r.jet_impact, 0, true);
                if (q.charging && q.charge >= r.spear_min) hit += r.spear_damage(q.charge);
                v = std::max(v, hit * (hit >= p.hp ? 0.50 : 0.24));
            }
        }
        if (d <= r.chain_range && q.energy(BOLT) >= r.chain_cost)
            v += p.hp <= r.chain_damage ? 10.0 : wet_ground ? 3.6 : p.hp <= 28 ? 2.6 : 1.35;
        if (q.charging && q.charge >= r.spear_min && d <= r.spear_range(q.charge) && spear_line(e, other, pos))
            v += (p.root > 2 ? 0.29 : 0.14) * r.spear_damage(q.charge);
        if (d <= r.range[WIND] + r.tornado_radius && q.energy(WIND) >= r.cost[WIND] && p.pit_safe <= 2)
            v += f.g[id].pits > 0 ? 4.5 : 0.0;
        if (d <= r.range[BOLT] + 1 && q.energy(BOLT) >= r.cost[BOLT] && wet_ground) v += 2.0;
        if (p.root_safe <= 3 && p.root <= 2 && q.energy(ICE) > 0 && d <= r.range[ICE] + (p.wet > 1 || wet_ground)) {
            double freeze = 0.90;
            if (p.wet > 1 || wet_ground) freeze += 3.2;
            if (wet_ground) freeze += 0.68 * std::min(5, f.wet_exit[id]);
            if (p.hp <= 45) freeze *= 1.42;
            v += freeze;
        }
        v *= q.cd <= 3 && q.stun <= 1 ? 1.0 : 0.67;
        biggest = std::max(biggest, v);
        threat += 0.25 * v;
    }
    int friend_gap = 99, friends = 0;
    for (int n : f.allies) {
        if (n == p.seat || !e.players[n].alive) continue;
        friend_gap = std::min(friend_gap, gap(pos, at(e.players[n])));
        if (gap(pos, at(e.players[n])) <= 5) ++friends;
    }
    if (crowd >= 2 + friends) threat += 1.85 * (crowd - 1 - friends);
    if (friend_gap <= 1 && crowd > 0) threat += wet_ground ? 2.7 : 1.15;
    return 0.83 * biggest + threat;
}

struct Rated {
    Action action;
    double score = 0;
    int target = -1;
    int helper = -1;
};

bool allied_water_near(const Engine& e, const Player& p, Point aim) {
    if (!e.is_water(aim.x, aim.y)) return false;
    for (const Player& q : e.players)
        if (q.alive && q.team == p.team && gap(at(q), aim) <= 4 && e.is_water(q.x, q.y)) return true;
    return false;
}

Rated quick_attack(const Engine& e, const Player& p, bool predict_delayed) {
    const Rules& r = e.R;
    Rated best;
    if (p.cd > 1 || p.stun > 1) return best;
    auto offer = [&](Action a, double v, int target = -1) {
        if (v > best.score) best = {a, v, target, -1};
    };
    const Point us = at(p);
    for (int d = 0; d < 4; ++d) {
        double flame_value = 0;
        int flame_target = -1;
        bool jet_clear = true;
        for (int k = 1; k <= std::max(r.jet_range, r.flame_range); ++k) {
            const Point pos{us.x + DX[d] * k, us.y + DY[d] * k};
            if (e.stops_beam(pos.x, pos.y)) break;
            int victim = e.player_at(pos.x, pos.y);
            if (victim < 0) continue;
            const Player& q = e.players[victim];
            const bool foe = q.team != p.team;
            if (jet_clear && k <= r.jet_range && foe && p.energy(WATER) >= r.jet_cost) {
                double v = r.jet_damage + push_damage(e, q, pos, DX[d], DY[d], r.jet_push, r.jet_impact, 0, true);
                if (q.chan_el >= 0 || q.charging) v += 3.5;
                if (p.charging && p.charge >= r.spear_min) v += r.spear_damage(p.charge);
                if (v >= q.hp) v += 19;
                offer({SK_JET, d}, v, victim);
            }
            jet_clear = false;
            if (k <= r.flame_range && p.energy(FIRE) >= r.flame_cost) {
                double v = (q.wet > 1 || e.is_water(pos.x, pos.y) ? 5.0 : 16.0) + (q.root > 2 ? 5.0 : 0.0);
                if (v >= q.hp) v += 16;
                flame_value += foe ? v : -1.32 * v;
                if (foe) flame_target = victim;
            }
        }
        offer({SK_FLAME, d}, flame_value, flame_target);
    }
    const int max_power = std::min(r.gust_max, p.energy(WIND));
    for (int power = 1; power <= max_power; ++power) {
        if (power > 1 && r.gust_radius(power) == r.gust_radius(power - 1)) continue;
        const int radius = r.gust_radius(power);
        double total = -0.52 * power;
        int target = -1;
        for (const Player& q : e.players) {
            const int d = gap(us, at(q));
            if (!q.alive || d == 0 || d > radius || q.root > 1) continue;
            double v = push_damage(e, q, at(q), sign(q.x - us.x), sign(q.y - us.y),
                                   radius + 1 - d, r.gust_impact, 0);
            if (q.charging || q.chan_el >= 0) v += 2.5;
            if (v >= q.hp) v += 17;
            if (q.team == p.team) total -= 1.30 * v + 1.5;
            else {
                total += v;
                target = q.seat;
            }
        }
        offer({SK_GUST, 0, 0, power}, total, target);
    }
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        const Point pos = at(q);
        const int d = gap(us, pos);
        if (d > 14) continue;
        const bool safe_water = !allied_water_near(e, p, pos);
        const int shatter = q.root > 1 ? r.shatter_damage : 0;
        if (d <= r.chain_range && p.energy(BOLT) >= r.chain_cost && safe_water) {
            double v = 0.77 * r.chain_damage + shatter;
            if (r.chain_damage + shatter >= q.hp) v += 24.0;
            for (const Player& other : e.players)
                if (other.alive && other.team != p.team && other.seat != q.seat && gap(pos, at(other)) <= r.chain_jump)
                    v += 3.4;
            offer({SK_CHAIN, q.seat}, v, q.seat);
        }
        if (p.charging && p.charge >= r.spear_min && d <= r.spear_range(p.charge) && safe_water &&
            spear_line(e, us, pos)) {
            const int dmg = r.spear_damage(p.charge) + shatter;
            const double chance = move_wait(q) >= (d + r.spear_speed(p.charge) - 1) / r.spear_speed(p.charge) ? 0.94 : 0.69;
            offer({SK_SPEAR, pos.x, pos.y}, chance * (dmg + (dmg >= q.hp ? 24 : 0)), q.seat);
        }
        if (!predict_delayed) continue;
        if (d <= r.range[BOLT] && p.energy(BOLT) >= r.cost[BOLT] && safe_water) {
            double v = move_wait(q) >= r.bolt_delay ? r.strike_damage + shatter :
                       e.is_water(q.x, q.y) ? 19.0 : d <= 3 ? 9.0 : 7.3;
            if (v >= q.hp) v += 12.0;
            offer({SK_STRIKE, pos.x, pos.y}, v, q.seat);
        }
        if (d <= r.range[FIRE] && p.energy(FIRE) >= r.cost[FIRE]) {
            double v = std::max(0.0, 15.0 - 1.72 * d) + (q.root > d ? 11.0 : 0.0);
            if (q.wet > 1) v *= 0.70;
            for (const Player& friend_ : e.players)
                if (friend_.alive && friend_.team == p.team && gap(at(friend_), pos) <= r.fire_radius) v -= 17.0;
            offer({SK_FIREBALL, pos.x, pos.y}, v, q.seat);
        }
        if (d <= r.range[ICE] && p.energy(ICE) > 0 && q.root_safe <= r.freeze_delay + 1 && q.root <= 1 &&
            (q.wet > r.freeze_delay || e.is_water(q.x, q.y) || move_wait(q) > r.freeze_delay)) {
            double v = 7.5 + (e.is_water(q.x, q.y) ? 2.4 : 0.0) + (move_wait(q) >= r.freeze_delay ? 2.8 : 0.0);
            if (p.energy(BOLT) >= r.cost[BOLT] || p.energy(FIRE) >= r.cost[FIRE]) v += 2.2;
            for (const Player& friend_ : e.players)
                if (friend_.alive && friend_.team == p.team && gap(at(friend_), pos) <= 1 && friend_.wet > r.freeze_delay)
                    v -= 10.0;
            offer({SK_FREEZE, pos.x, pos.y, 1}, v, q.seat);
        }
    }
    return best;
}

int rival_focus(const Field& f, const Engine& e, const Player& p) {
    int index = -1;
    double best = INF;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        double key = gap(at(p), at(q)) + 0.012 * q.hp;
        if (q.seat == f.me.seat) key -= 0.5;
        if (p.team == f.me.team && q.seat == f.focus) key -= 0.9;
        if (key >= best) continue;
        best = key;
        index = q.seat;
    }
    return index;
}

Action predict_action(const Field& f, const Memory& memory, const Engine& e, const Player& p,
                      int profile, bool cast) {
    if (!p.alive || p.stun > 1) return {};
    const Point us = at(p);
    const Trace& tr = memory.trace[p.seat];
    const int enemy = rival_focus(f, e, p);
    const Point center = point(e, f.orb);
    const Point target = enemy >= 0 ? at(e.players[enemy]) : center;
    const int distance = gap(us, target);
    const int wait = move_wait(p);
    const bool rush = (e.orb_here || e.orb_next <= e.tick + taxi(us, center) * e.R.move_ticks + 6) &&
                      (gap(us, center) <= 9 || distance > 7);
    const bool danger_mode = profile != 0;
    const double current_danger = impending(f, e, p, us, 0, std::max(2, wait + 2), false);
    double best_movement = 0.0;
    int best_dir = -1;
    if (wait < e.R.decision_ticks) {
        for (int d = 0; d < 4; ++d) {
            Point to = step(us, d);
            if (!walkable(e, to) || e.player_at(to.x, to.y) >= 0) continue;
            const int id = cell_id(e, to);
            double v = 0;
            const int duration = move_cost(e, to);
            double new_danger = impending(f, e, p, to, wait, wait + duration, false);
            v += (danger_mode ? 0.92 : 0.43) * (current_danger - new_danger);
            v += 0.82 * (f.deadline_cost(cell_id(e, us), e.tick) - f.deadline_cost(id, e.tick));
            const double toward_foe = static_cast<double>(taxi(us, target) - taxi(to, target));
            if (rush) {
                const double a = f.from_orb[cell_id(e, us)], b = f.from_orb[id];
                v += a < INF && b < INF ? (a - b) * 0.68 : 1.6 * (taxi(us, center) - taxi(to, center));
            } else if (distance > 4 || profile == 1) {
                v += toward_foe * (profile == 1 ? 1.9 : 0.95);
            } else if (profile == 2 && p.hp < 40) {
                v -= 0.95 * toward_foe;
            }
            v += tr.heading[d] * (profile == 1 ? 0.95 : 2.7);
            v -= (1.0 - tr.mobility) * (profile == 0 ? 2.3 : 1.25);
            if (to == tr.previous && current_danger < 5) v -= 0.8;
            if (p.chan_el >= 0) v -= danger_mode ? 2.9 : 5.0;
            if (p.charging) v -= 0.74 * p.charge;
            if (profile == 0 && distance <= 4) v -= 0.6;
            if (p.burning > 0 && e.is_water(to.x, to.y)) v += 3.0;
            if (v > best_movement) {
                best_movement = v;
                best_dir = d;
            }
        }
    }
    if (cast && p.cd <= 1 && distance <= 11 &&
        (profile != 2 || best_movement < 8.0)) {
        const Rated s = quick_attack(e, p, profile != 2);
        if (s.score >= (profile == 0 ? 7.8 : profile == 1 ? 9.0 : 12.0) &&
            (best_dir < 0 || s.score * (profile == 2 ? 0.48 : 0.72) >= best_movement))
            return s.action;
    }
    if (best_dir >= 0) return {MOVE, best_dir};
    if (p.chan_el < 0 && cast && current_danger < 6.0 && distance >= 4) {
        for (int el : {FIRE, BOLT, WIND, WATER, ICE}) {
            if (p.energy(el) > e.R.energy_cap / 2 || (p.find_slot(el) < 0 && p.nslots >= e.R.slot_cap)) continue;
            if (e.source_near(el, p.x, p.y)) return {DRAW, el};
        }
    }
    return {};
}

Action follow_move(const Field& f, const Engine& e, const Player& p, bool preserve_charge) {
    if (!p.alive || move_wait(p) >= e.R.decision_ticks) return {};
    const Point us = at(p);
    const int from = cell_id(e, us);
    double current = impending(f, e, p, us, 0, std::max(2, move_wait(p) + 2), true);
    int best_dir = -1;
    double best = 0;
    for (int d = 0; d < 4; ++d) {
        const Point to = step(us, d);
        if (!walkable(e, to) || e.player_at(to.x, to.y) >= 0) continue;
        const int id = cell_id(e, to);
        double value = 0.92 * (current - impending(f, e, p, to, move_wait(p),
                                                  move_wait(p) + move_cost(e, to), true));
        if (f.to_goal[from] < INF && f.to_goal[id] < INF)
            value += f.drive * 0.79 * (f.to_goal[from] - f.to_goal[id]) / e.R.move_ticks;
        value += f.deadline_cost(from, e.tick) - f.deadline_cost(id, e.tick);
        if (p.chan_el >= 0) value -= 3.9;
        if (p.charging && preserve_charge)
            value -= (2.2 + 0.40 * p.charge) * charge_value_factor(e.R, p, e.tick);
        if (value > best + 0.17) {
            best = value;
            best_dir = d;
        }
    }
    return best_dir >= 0 ? Action{MOVE, best_dir} : Action{};
}

struct Figure {
    Point pos;
    int hp = 0, root = 0, wet = 0, pit = 0, push_safe = 0, root_safe = 0;
    bool alive = false;
};

struct Forecast {
    using Frames = std::array<std::array<Figure, LOOK + 1>, PROFILES>;
    const Field& f;
    const Memory& memory;
    std::vector<Frames> people;
    std::array<std::vector<Value>, PROFILES> lead;

    Forecast(const Field& field, const Memory& history, bool tactical)
        : f(field), memory(history), people(f.e.players.size()) {
        for (int model = 0; model < PROFILES; ++model) {
            lead[model].assign(f.e.players.size(), player::idle());
            if (!tactical) continue;
            for (const Player& p : f.e.players)
                if (p.seat != f.me.seat && p.alive)
                    lead[model][p.seat] = predict_action(f, memory, f.e, p, model, true).json();
            Engine sim = f.e;
            std::vector<Value> actions = lead[model], used;
            for (int dt = 0; dt <= LOOK; ++dt) {
                if (!sim.finished) {
                    const bool decide_now = dt % sim.R.decision_ticks == 0;
                    if (decide_now && dt > 0) {
                        for (const Player& p : sim.players) {
                            if (p.seat == f.me.seat) actions[p.seat] = player::idle();
                            else actions[p.seat] = predict_action(f, memory, sim, p, model, dt == sim.R.decision_ticks).json();
                        }
                    }
                    sim.events.clear();
                    sim.tick_once(decide_now ? &actions : nullptr, &used);
                }
                for (const Player& p : sim.players) {
                    people[p.seat][model][dt] = {at(p), p.hp, p.root, p.wet, p.pit_safe,
                                                p.tornado_push_safe, p.root_safe, p.alive};
                }
            }
        }
    }
};

constexpr std::array<double, PROFILES> PROFILE_WEIGHT{0.34, 0.39, 0.27};

struct Catalog {
    const player::Game& game;
    const Field& f;
    const Forecast& forecast;
    const Engine& e;
    const Rules& r;
    const Player& me;
    Point us;
    std::vector<Rated> mobility, offense;

    Catalog(const player::Game& game_, const Field& field, const Forecast& predictions)
        : game(game_), f(field), forecast(predictions), e(f.e), r(e.R), me(f.me), us(at(me)) {}

    const Figure& sample(int seat, int model, int dt) const {
        return forecast.people[seat][model][std::clamp(dt, 0, LOOK)];
    }

    double target_weight(int seat) const {
        const Player& p = e.players[seat];
        if (p.team == me.team) return seat == me.seat ? -1.32 : -1.52;
        return 1.0 + (seat == f.focus ? 0.14 : 0.0) + (p.hp <= 42 ? 0.11 : 0.0);
    }

    double tower_value(Point tower, int damage, bool lights, int dt) const {
        if (tile(e, tower).t != TOWER) return 0;
        const Cell& c = tile(e, tower);
        if (!lights && damage == 0) return 0;
        const int residual = c.hp - damage;
        const bool falls_soon = residual <= 0 || ((c.burn > 0 || lights) && residual <= 14);
        double value = 0;
        for (const Player& p : e.players) {
            double contact = 0;
            if (!p.alive || gap(tower, at(p)) > r.tower_fall + 2) continue;
            for (int model = 0; model < PROFILES; ++model) {
                const Figure& q = sample(p.seat, model, dt + (residual <= 0 ? 0 : 3));
                if (q.alive && falls_on(e, tower, us, q.pos)) contact += PROFILE_WEIGHT[model];
            }
            value += target_weight(p.seat) * contact * (falls_soon ? 0.82 * r.collapse_damage :
                                                            lights && c.burn == 0 ? 9.0 : 0.12 * damage);
        }
        return value;
    }

    double aimed_prior(int skill, Point aim, int power = 0, int helper = -1) const {
        const int d0 = gap(us, aim);
        int dt = 0;
        if (skill == SK_STRIKE) dt = r.bolt_delay;
        if (skill == SK_FREEZE) dt = r.freeze_delay;
        if (skill == SK_FIREBALL || skill == SK_WATERBALL) {
            const int speed = std::max(1, r.speed[skill == SK_FIREBALL ? FIRE : WATER]);
            dt = std::max(1, (d0 + speed - 1) / speed);
        }
        const int aim_id = cell_id(e, aim);
        const Ground& aim_ground = f.g[aim_id];
        const bool wave = skill == SK_STRIKE && future_water(e, aim, dt);
        double score = 0;
        for (const Player& victim : e.players) {
            if (!victim.alive) continue;
            const int seat = victim.seat;
            for (int model = 0; model < PROFILES; ++model) {
                const Figure& q = sample(seat, model, dt);
                if (!q.alive) continue;
                const int d = gap(q.pos, aim);
                const int q_id = cell_id(e, q.pos);
                const Cell& c = e.cells[q_id];
                const bool open_water = e.is_water(c);
                const int shatter = q.root > 0 ? r.shatter_damage : 0;
                double hit = 0;
                if (skill == SK_FIREBALL && d <= r.fire_radius) {
                    if (d == 0) hit += r.fire_hit_damage + shatter + (q.wet == 0 ? 7.0 : 0.0);
                    if (Engine::icy_ground(c.t) && !open_water && c.ice <= dt) {
                        hit += (q.root > 0 ? 11.0 : 6.5) + (c.t == GRASS ? 1.8 : 0.0);
                    }
                } else if (skill == SK_WATERBALL && d <= r.water_push_radius) {
                    int dx = sign(q.pos.x - aim.x), dy = sign(q.pos.y - aim.y);
                    if (d == 0 && aim != us) {
                        int fd = Engine::face_towards(us.x, us.y, aim.x, aim.y);
                        dx = DX[fd];
                        dy = DY[fd];
                    }
                    hit = (d == 0 ? r.water_hit_damage : r.water_splash_damage) + shatter;
                    hit += push_damage(e, victim, q.pos, dx, dy, r.water_push, r.water_impact, dt, true);
                    if (!open_water && victim.team != me.team && (me.energy(BOLT) > 0 || me.energy(ICE) > 0)) hit += 1.2;
                } else if (skill == SK_STRIKE) {
                    if (d == 0) hit = r.strike_damage + shatter + 1.7;
                    else if (wave && future_water(e, q.pos, dt)) {
                        if (aim_ground.water >= 0 && aim_ground.water == f.g[q_id].water)
                            hit = r.zap_damage_at(r.zap_damage, taxi(aim, q.pos)) + shatter + 1.3;
                        else if (d <= 2) hit = 0.47 * r.zap_damage;
                    }
                    if (helper >= 0 && !wave && d <= r.rain_radius && Engine::icy_ground(c.t) &&
                        c.ice <= dt && c.wall <= dt)
                        hit = std::max(hit, 0.69 * (r.zap_damage + shatter));
                } else if (skill == SK_FREEZE && q.root_safe == 0 && q.root <= 1) {
                    if (d == 0 && (Engine::icy_ground(c.t) || c.t == LAKE) && c.wall == 0) hit = 7.9;
                    if (d <= 1 && (q.wet > 0 || open_water)) hit = std::max(hit, 8.6);
                    if (aim_ground.water >= 0 && aim_ground.water == f.g[q_id].water && d > 1 &&
                        taxi(aim, q.pos) <= power + 1) hit = std::max(hit, 4.1);
                } else if (skill == SK_TORNADO && d <= r.tornado_radius) {
                    hit = e.burning(tile(e, aim)) ? r.tornado_fire_damage + 10.2 : r.tornado_damage + 4.0;
                    hit += shatter;
                    if (q.root == 0 && q.push_safe == 0) {
                        Tornado t;
                        t.x = aim.x;
                        t.y = aim.y;
                        Player proxy = victim;
                        proxy.x = q.pos.x;
                        proxy.y = q.pos.y;
                        proxy.pit_safe = q.pit;
                        const int to = e.throw_target(t, proxy);
                        if (to >= 0) {
                            if (e.cells[to].t == PIT) hit += r.pit_damage;
                            if (e.cells[to].t == MAGMA) hit += 3.0 * r.ring_dpt;
                        } else {
                            hit += 4.2;
                        }
                    }
                }
                if (skill == SK_WATERBALL && d <= r.water_radius && victim.burning > dt)
                    hit -= std::min(12, victim.burning - dt) * 0.75;
                if (hit > 0 && hit >= q.hp && skill != SK_FREEZE)
                    hit = q.hp + 25.0;
                score += PROFILE_WEIGHT[model] * target_weight(seat) * hit;
            }
        }
        if (skill == SK_FIREBALL)
            for (int i : f.towers) {
                const Point t = point(e, i);
                if (gap(aim, t) <= r.fire_radius) score += tower_value(t, aim == t ? r.fire_hit_damage : 0, true, dt);
            }
        else if (skill == SK_STRIKE || skill == SK_WATERBALL) {
            score += tower_value(aim, skill == SK_STRIKE ? r.strike_damage : r.water_hit_damage, skill == SK_STRIKE, dt);
        } else if (skill == SK_FREEZE) {
            for (const Shot& s : e.shots)
                if (s.skill == SK_WATERBALL && s.t1 >= e.tick + dt) {
                    const auto [x, y] = e.ball_at(s, e.tick + dt);
                    if (gap(aim, {x, y}) > 1) continue;
                    for (int seat : f.enemies) {
                        if (gap(sample(seat, 0, s.t1 - e.tick).pos, {s.x, s.y}) == 0) score += 12.0;
                    }
                    for (int seat : f.allies) {
                        if (gap(sample(seat, 0, s.t1 - e.tick).pos, {s.x, s.y}) <= 1) score -= 7.0;
                    }
                }
        }
        if (skill == SK_STRIKE)
            for (const Tornado& t : e.tornadoes)
                if (t.end > e.tick + dt && gap(aim, {t.x, t.y}) <= r.storm_radius && t.kind != TK_STORM) {
                    for (const Player& p : e.players)
                        if (p.alive && gap(at(p), {t.x, t.y}) <= 2)
                            score += (e.players[t.owner].team == me.team ? 1.0 : 0.70) * 2.8 * target_weight(p.seat);
                }
        return score;
    }

    double spear_prior(Point aim) const {
        Shot shot;
        shot.x0 = us.x;
        shot.y0 = us.y;
        shot.x = aim.x;
        shot.y = aim.y;
        const int len = shot.len();
        if (len == 0) return 0;
        const int speed = r.spear_speed(me.charge);
        const int damage = r.spear_damage(me.charge);
        double total = 0;
        for (int model = 0; model < PROFILES; ++model) {
            double value = 0;
            for (int k = 1; k <= len; ++k) {
                auto [x, y] = shot.at(k);
                const int dt = (k + speed - 1) / speed;
                const Point pos{x, y};
                if (e.stops_beam(x, y)) {
                    if (model == 0) total += tower_value(pos, damage, false, dt);
                    break;
                }
                int victim = -1;
                for (const Player& p : e.players) {
                    if (p.seat == me.seat || !p.alive) continue;
                    const Figure& q = sample(p.seat, model, dt);
                    if (q.alive && q.pos == pos) {
                        victim = p.seat;
                        break;
                    }
                }
                if (victim < 0 && k < len) continue;
                if (future_water(e, pos, dt)) {
                    const int comp = f.g[e.idx(x, y)].water;
                    for (const Player& p : e.players) {
                        const Figure& q = sample(p.seat, model, dt);
                        if (!p.alive || !q.alive || !future_water(e, q.pos, dt)) continue;
                        const int wc = f.g[cell_id(e, q.pos)].water;
                        if (q.pos != pos && (comp < 0 || comp != wc)) continue;
                        int dmg = r.zap_damage_at(damage, taxi(q.pos, pos)) + (q.root > 0 ? r.shatter_damage : 0);
                        value += target_weight(p.seat) * (dmg >= q.hp ? q.hp + 25 : dmg);
                    }
                } else if (victim >= 0) {
                    const auto& q = sample(victim, model, dt);
                    int dmg = damage + (q.root > 0 ? r.shatter_damage : 0);
                    value += target_weight(victim) * (dmg >= q.hp ? q.hp + 25 : dmg);
                }
                break;
            }
            total += PROFILE_WEIGHT[model] * value;
        }
        return total;
    }

    double line_prior(int skill, int dir, int walk = -1) const {
        double score = 0;
        const int range = skill == SK_JET ? r.jet_range : r.flame_range;
        const int ticks = skill == SK_JET ? 1 : r.decision_ticks;
        for (int dt = 0; dt < ticks; ++dt) {
            Point origin = us;
            if (walk >= 0 && move_wait(me) <= dt) {
                Point dest = step(us, walk);
                if (walkable(e, dest) && e.player_at(dest.x, dest.y) < 0) origin = dest;
            }
            for (int model = 0; model < PROFILES; ++model) {
                for (int k = 1; k <= range; ++k) {
                    const Point pos{origin.x + DX[dir] * k, origin.y + DY[dir] * k};
                    if (!inside(e, pos)) break;
                    if (e.stops_beam(pos.x, pos.y)) {
                        if (model == 0 && dt == 0 && tile(e, pos).t == TOWER) {
                            const int charged = me.charging && me.charge >= r.spear_min ? r.spear_damage(me.charge) : 0;
                            score += tower_value(pos, skill == SK_JET ? r.jet_damage + charged : 0, skill == SK_FLAME, 0);
                        }
                        break;
                    }
                    int hit = -1;
                    for (const Player& p : e.players) {
                        if (p.seat == me.seat || !p.alive) continue;
                        const Figure& q = sample(p.seat, model, dt);
                        if (q.alive && q.pos == pos) {
                            hit = p.seat;
                            break;
                        }
                    }
                    if (hit < 0) continue;
                    const Player& victim = e.players[hit];
                    const Figure& q = sample(hit, model, dt);
                    double value;
                    if (skill == SK_JET) {
                        value = r.jet_damage + push_damage(e, victim, pos, DX[dir], DY[dir], r.jet_push, r.jet_impact, 0, true);
                        if (me.charging && me.charge >= r.spear_min) value += r.spear_damage(me.charge);
                        if (q.root > 0) value += r.shatter_damage;
                        if (victim.charging || victim.chan_el >= 0) value += 3.5;
                    } else {
                        value = r.flame_damage + (q.wet > 0 || e.is_water(pos.x, pos.y) ? 1.7 : 6.4);
                    }
                    if (value >= q.hp) value = q.hp + 21.0;
                    score += PROFILE_WEIGHT[model] * target_weight(hit) * value;
                    if (skill == SK_JET) break;
                }
            }
        }
        if (walk >= 0) score += 1.6 * f.progress(step(us, walk));
        return score;
    }

    int rain_helper(Point aim) const {
        if (f.ally_rain < 0 || r.bolt_delay != r.decision_ticks + r.rain_delay) return -1;
        const Player& helper = e.players[f.ally_rain];
        if (gap(at(helper), aim) > r.rain_range || !Engine::icy_ground(tile(e, aim).t) ||
            e.is_water(aim.x, aim.y) || tile(e, aim).ice > r.bolt_delay) return -1;
        for (int seat : f.allies) {
            if (gap(at(e.players[seat]), aim) <= r.rain_radius + 1) return -1;
            for (int model = 0; model < PROFILES; ++model) {
                const auto& q = sample(seat, model, r.bolt_delay);
                if (q.alive && gap(q.pos, aim) <= r.rain_radius) return -1;
            }
        }
        return helper.seat;
    }

    void aimed(int skill, int range, int power = 0) {
        std::vector<Rated> options;
        for (int y = std::max(0, us.y - range); y <= std::min(e.h - 1, us.y + range); ++y) {
            for (int x = std::max(0, us.x - range); x <= std::min(e.w - 1, us.x + range); ++x) {
                Point aim{x, y};
                if (skill == SK_TORNADO && (!walkable(e, aim) || tile(e, aim).t == MAGMA)) continue;
                if (skill == SK_SPEAR && aim == us) continue;
                if (skill == SK_FREEZE && power > 1 && f.g[cell_id(e, aim)].water < 0) continue;
                if (skill == SK_SPEAR && gap(us, aim) > f.closest + 7 && !e.is_water(x, y) && tile(e, aim).t != TOWER)
                    continue;
                if (skill == SK_TORNADO && gap(aim, us) <= 1 && f.closest > 3) continue;
                if (skill != SK_STRIKE && skill != SK_SPEAR && tile(e, aim).t != TOWER) {
                    bool close = false;
                    for (int n : f.enemies)
                        if (gap(at(e.players[n]), aim) <= (skill == SK_TORNADO ? 3 : 5)) {
                            close = true;
                            break;
                        }
                    if (skill == SK_WATERBALL && (me.burning > 0 || e.burning(tile(e, us)))) close = true;
                    if (skill == SK_FREEZE && !e.shots.empty()) close = true;
                    if (!close) continue;
                }
                int helper = skill == SK_STRIKE ? rain_helper(aim) : -1;
                double score = skill == SK_SPEAR ? spear_prior(aim) : aimed_prior(skill, aim, power, helper);
                score -= 0.10 * gap(us, aim);
                if (skill == SK_FREEZE) score -= 0.41 * power;
                if (skill == SK_TORNADO && e.burning(tile(e, aim))) score += 1.3;
                if (skill == SK_WATERBALL && me.burning > 0 && gap(us, aim) <= r.water_radius &&
                    gap(us, aim) > r.water_push_radius)
                    score += 4.1 + 0.30 * std::min(me.burning, 15);
                if (score > 0.9) options.push_back({{skill, x, y, power}, score, f.focus, helper});
            }
        }
        std::stable_sort(options.begin(), options.end(), [](const Rated& a, const Rated& b) { return a.score > b.score; });
        const int limit = skill == SK_STRIKE || skill == SK_TORNADO || skill == SK_SPEAR ? 4 : 3;
        for (int k = 0; k < std::min(limit, static_cast<int>(options.size())); ++k) offense.push_back(options[k]);
    }

    void rain_options() {
        if (me.energy(WATER) < r.rain_cost) return;
        for (const Shot& s : e.shots) {
            if (s.skill != SK_STRIKE || s.owner == me.seat || e.players[s.owner].team != me.team ||
                s.t1 != e.tick + r.rain_delay || !e.players[s.owner].alive) continue;
            Point land{s.x, s.y};
            const int sender = s.owner % r.team_size;
            const Signal message = Signal::read(game.board.get(sender));
            const bool asked = message.kind == REQUEST_RAIN && message.target == land && message.tick == (s.t1 & 63);
            if (f.ally_rain >= 0 && f.ally_rain != s.owner && e.players[f.ally_rain].slot == 1) continue;
            if (!asked && e.is_water(land.x, land.y)) continue;
            if (!Engine::icy_ground(tile(e, land).t) && !e.is_water(land.x, land.y)) continue;
            std::vector<Rated> options;
            for (int dy = -r.rain_radius; dy <= r.rain_radius; ++dy)
                for (int dx = -r.rain_radius; dx <= r.rain_radius; ++dx) {
                    const Point aim{land.x + dx, land.y + dy};
                    if (!inside(e, aim) || gap(us, aim) > r.rain_range) continue;
                    double value = 0;
                    for (const Player& p : e.players) {
                        if (!p.alive) continue;
                        for (int model = 0; model < PROFILES; ++model) {
                            const Figure& q = sample(p.seat, model, r.rain_delay);
                            if (q.alive && gap(q.pos, aim) <= r.rain_radius && q.pos != land)
                                value += PROFILE_WEIGHT[model] * target_weight(p.seat) *
                                         r.zap_damage_at(r.zap_damage, taxi(q.pos, land));
                        }
                    }
                    if (value > 5.0) options.push_back({{SK_RAIN, aim.x, aim.y}, value, f.focus});
                }
            std::stable_sort(options.begin(), options.end(), [](const Rated& a, const Rated& b) { return a.score > b.score; });
            for (int k = 0; k < std::min(3, static_cast<int>(options.size())); ++k) offense.push_back(options[k]);
        }
        if (me.burning >= 13 && me.hp < 70 && !e.is_water(me.x, me.y))
            offense.push_back({{SK_RAIN, us.x, us.y}, 3.5, -1});
    }

    void collect(bool tactical, const Trace& trace) {
        mobility.push_back({{}, 0.0});
        if (move_wait(me) < r.decision_ticks) {
            const double current = impending(f, e, me, us, 0, 3, true);
            for (int d = 0; d < 4; ++d) {
                Point pos = step(us, d);
                if (!walkable(e, pos)) continue;
                const int i = cell_id(e, pos);
                if (f.g[i].seat >= 0 &&
                    (move_wait(me) == 0 || move_wait(e.players[f.g[i].seat]) >= move_wait(me))) continue;
                double prior = f.drive * 1.65 * f.progress(pos) +
                               0.66 * (current - impending(f, e, me, pos, move_wait(me), move_wait(me) + 3, true));
                if (trace.previous == pos && current < 4.0) prior -= 0.75;
                mobility.push_back({{MOVE, d}, prior});
            }
        }
        for (int el = 0; el < EL_COUNT; ++el) {
            if (!(f.g[f.mine].source & (1 << el)) || me.energy(el) >= r.energy_cap || me.chan_el == el) continue;
            double prior = f.draw_gain(el, 6);
            if (prior > 0.65) mobility.push_back({{DRAW, el}, prior});
        }
        if (!me.charging && tactical && me.energy(BOLT) >= r.spear_min * r.spear_cost &&
            (f.closest <= 10 || f.wait_orb <= 24)) {
            double prior = f.closest <= 6 ? 4.0 : 2.0;
            if (f.focus >= 0 && spear_line(e, us, at(e.players[f.focus]))) prior += 1.8;
            mobility.push_back({{CHARGE}, prior});
        }
        if (!tactical) return;
        if (me.energy(WIND) >= r.steer_cost) {
            for (const Tornado& t : e.tornadoes) {
                if (t.owner != me.seat || (r.steer_range >= 0 && gap(us, {t.x, t.y}) > r.steer_range)) continue;
                for (int d = 0; d < 4; ++d) {
                    const Point p = step({t.x, t.y}, d);
                    if (!walkable(e, p) || tile(e, p).t == MAGMA) continue;
                    double prior = 0;
                    for (int n : f.enemies) prior = std::max(prior, 7.0 - 1.4 * gap(p, at(e.players[n])));
                    if (t.heading == d && t.end > e.tick + r.tornado_ticks - r.steer_refill) continue;
                    if (prior > 0.2) offense.push_back({{SK_STEER, d}, prior, f.focus});
                }
            }
        }
        if (me.cd > 1) return;
        if (me.energy(FIRE) >= r.flame_cost) {
            for (int d = 0; d < 4; ++d) {
                double prior = line_prior(SK_FLAME, d);
                if (prior > 0.9) offense.push_back({{SK_FLAME, d}, prior, f.focus});
                if (me.energy(FIRE) < r.flame_cost * r.decision_ticks || move_wait(me) >= r.decision_ticks) continue;
                for (int m = 0; m < 4; ++m) {
                    const Point dest = step(us, m);
                    if (!walkable(e, dest) || e.player_at(dest.x, dest.y) >= 0) continue;
                    prior = line_prior(SK_FLAME, d, m);
                    if (prior > 2.1) offense.push_back({{SK_FLAME, d, 0, 0, m}, prior, f.focus});
                }
            }
            if (me.energy(FIRE) >= r.cost[FIRE]) aimed(SK_FIREBALL, r.range[FIRE]);
        }
        if (me.energy(WATER) >= r.jet_cost) {
            for (int d = 0; d < 4; ++d) {
                double prior = line_prior(SK_JET, d);
                if (prior > 0.5) offense.push_back({{SK_JET, d}, prior, f.focus});
            }
            if (me.energy(WATER) >= r.cost[WATER]) aimed(SK_WATERBALL, r.range[WATER]);
            rain_options();
        }
        if (me.energy(BOLT) >= r.cost[BOLT]) aimed(SK_STRIKE, r.range[BOLT]);
        if (me.charging && me.charge >= r.spear_min) aimed(SK_SPEAR, r.spear_range(me.charge));
        if (me.energy(BOLT) >= r.chain_cost) {
            for (int n : f.enemies) {
                const Player& q = e.players[n];
                if (gap(us, at(q)) > r.chain_range) continue;
                double prior = 0.95 * r.chain_damage + (q.root > 1 ? r.shatter_damage : 0.0);
                if (prior >= q.hp) prior += 24.0;
                for (int other : f.enemies)
                    if (other != n && gap(at(q), at(e.players[other])) <= r.chain_jump) prior += 3.8;
                if (allied_water_near(e, me, at(q))) prior -= 11.0;
                offense.push_back({{SK_CHAIN, n}, prior, n});
            }
        }
        if (me.energy(ICE) > 0) {
            aimed(SK_FREEZE, r.range[ICE], 1);
            if (me.energy(ICE) >= 4) aimed(SK_FREEZE, r.range[ICE], std::min(me.energy(ICE), 5));
        }
        if (me.energy(ICE) >= r.cost[ICE] && (f.closest <= 6 || !e.shots.empty() || !e.tornadoes.empty())) {
            for (int d = 0; d < 4; ++d)
                if (!e.shield_cells(me.x, me.y, d).empty())
                    offense.push_back({{SK_SHIELD, d}, f.closest <= 4 ? 1.5 : 2.4});
        }
        for (int p = 1; p <= std::min(r.gust_max, me.energy(WIND)); ++p) {
            double prior = 0;
            const int range = r.gust_radius(p);
            for (const Player& victim : e.players) {
                if (!victim.alive || victim.seat == me.seat) continue;
                for (int model = 0; model < PROFILES; ++model) {
                    const Figure& q = sample(victim.seat, model, 0);
                    const int d = gap(us, q.pos);
                    if (!q.alive || d == 0 || d > range || q.root > 0) continue;
                    double v = push_damage(e, victim, q.pos, sign(q.pos.x - us.x), sign(q.pos.y - us.y),
                                           range + 1 - d, r.gust_impact, 0);
                    if (victim.charging || victim.chan_el >= 0) v += 2.6;
                    if (v >= q.hp) v = q.hp + 24.0;
                    prior += PROFILE_WEIGHT[model] * target_weight(victim.seat) * v;
                }
            }
            for (int id : f.towers) {
                const Point q = point(e, id);
                if (gap(us, q) <= range) prior += tower_value(q, (range + 1 - gap(us, q)) * r.gust_impact, false, 0);
            }
            for (const Tornado& t : e.tornadoes)
                if (gap(us, {t.x, t.y}) <= range && e.players[t.owner].team != me.team)
                    prior += 4.7 + 4.4 * (p * r.gust_cut >= t.end - e.tick);
            if ((!e.shots.empty() || f.closest <= 4) && p >= r.gust_block_jet) prior += 3.2;
            if (prior - 0.40 * p > 0.2) offense.push_back({{SK_GUST, 0, 0, p}, prior - 0.40 * p, f.focus});
        }
        if (me.energy(WIND) >= r.cost[WIND]) aimed(SK_TORNADO, r.range[WIND]);
    }
};

struct Outcome {
    double value = -INF;
    double harm = 0;
};

double health(int hp) {
    return hp + 0.39 * std::min(hp, 56) + 0.36 * std::min(hp, 21);
}

double burn_debt(const Engine& e, const Player& p) {
    if (!p.alive || p.burning == 0) return 0;
    int water = 5;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            if (std::abs(dx) + std::abs(dy) < water && e.is_water(p.x + dx, p.y + dy))
                water = std::abs(dx) + std::abs(dy);
    const int duration = std::min(p.burning, water * e.R.move_ticks + move_wait(p));
    return duration * e.R.burning_dpt;
}

int aimed_delay(const Engine& e, const Player& p, Action a) {
    if (a.kind == SK_STRIKE) return e.R.bolt_delay;
    if (a.kind == SK_FREEZE) return e.R.freeze_delay;
    if (a.kind == SK_RAIN) return e.R.rain_delay;
    const int distance = gap(at(p), a.aim());
    if (a.kind == SK_SPEAR) {
        const int speed = e.R.spear_speed(p.charge);
        return (distance + speed - 1) / speed;
    }
    const int speed = std::max(1, e.R.speed[a.kind == SK_WATERBALL ? WATER : FIRE]);
    return std::max(1, (distance + speed - 1) / speed);
}

struct Search {
    const Field& f;
    const Forecast& forecast;
    const Engine& e;
    const Player& me;
    bool tactical;
    double threat, stock;

    Search(const Field& field, const Forecast& predictions, bool combat)
        : f(field), forecast(predictions), e(f.e), me(f.me), tactical(combat),
          threat(position_threat(f, e, me, at(me))), stock(f.stock(me)) {}

    double frozen_value(const Engine& sim, const Player& q) const {
        if (!q.alive || q.root <= 0) return 0;
        double best = 0;
        for (int n : f.allies) {
            const Player& p = sim.players[n];
            if (!p.alive || p.stun > q.root || p.cd > q.root + 1) continue;
            const int d = gap(at(p), at(q));
            double v = 0.0;
            if (p.energy(BOLT) >= e.R.cost[BOLT] && d <= e.R.range[BOLT]) v = 0.87;
            if (p.energy(FIRE) >= e.R.cost[FIRE] && d <= e.R.range[FIRE]) v = std::max(v, 0.65);
            if (p.charging && p.charge >= e.R.spear_min && d <= e.R.spear_range(p.charge)) v = 1.05;
            if (p.energy(WATER) >= e.R.jet_cost && d <= e.R.jet_range && axis(at(p), at(q)) >= 0)
                v = std::max(v, 0.74);
            if (p.energy(WIND) >= e.R.cost[WIND] && d <= e.R.range[WIND] + 1)
                v = std::max(v, 0.49);
            best = std::max(best, v);
        }
        return q.root * (0.32 + best) + (best >= 0.6 ? 1.3 : 0.0);
    }

    Outcome simulate(const Rated& option, int model, int horizon) const {
        Engine sim = e;
        auto actions = forecast.lead[model];
        actions[me.seat] = option.action.json();
        Point first = at(me);
        double orb_value = 0;
        const int n = static_cast<int>(sim.players.size());
        for (int elapsed = 0; elapsed < horizon && !sim.finished; elapsed = sim.tick - e.tick) {
            if (elapsed > 0) {
                for (const Player& p : sim.players) {
                    if (!p.alive) {
                        actions[p.seat] = player::idle();
                    } else if (p.seat == me.seat) {
                        actions[p.seat] = follow_move(f, sim, p, option.action.kind == CHARGE || p.charging).json();
                    } else if (tactical) {
                        actions[p.seat] = predict_action(f, forecast.memory, sim, p, model,
                                                        elapsed == sim.R.decision_ticks).json();
                    }
                }
                // Readiness was reported on the board. A second model tests the strike without the teammate's rain.
                if (option.helper >= 0 && model != 1 && option.action.kind == SK_STRIKE &&
                    elapsed + sim.R.rain_delay == sim.R.bolt_delay) {
                    const Player& helper = sim.players[option.helper];
                    if (helper.alive && helper.cd <= 1 && helper.stun <= 1 &&
                        gap(at(helper), option.action.aim()) <= sim.R.rain_range &&
                        helper.energy(WATER) >= sim.R.rain_cost)
                        actions[helper.seat] = player::rain(option.action.x, option.action.y);
                }
            }
            const auto used = sim.turn(actions);
            if (elapsed == 0) {
                if (used[me.seat].find("rejected")) return {-INF, 200};
                first = at(sim.players[me.seat]);
            }
            for (const Value& ev : sim.events) {
                auto type = ev.get_string("type");
                if (type != "orb_take" && type != "side_orb_take") continue;
                const int seat = static_cast<int>(ev.get_int("seat", -1));
                if (seat < 0 || seat >= n) continue;
                const Player& p = sim.players[seat];
                if (type == "orb_take") orb_value += p.team == me.team ? 9.0 : -5.0;
                else orb_value += p.team == me.team ? 3.2 : -1.6;
            }
        }

        const Player& p = sim.players[me.seat];
        const int elapsed = sim.tick - e.tick;
        double harm = health(me.hp) - health(p.hp) + 0.70 * (burn_debt(sim, p) - burn_debt(e, me));
        double value = -1.05 * harm + (f.stock(p) - stock) + orb_value;
        if (p.alive) {
            const Point pos = at(p);
            const int id = cell_id(e, pos);
            value += f.drive * (1.72 * f.progress(first) + 0.63 * f.progress(pos));
            value += 0.94 * (f.deadline_cost(f.mine, sim.tick, move_wait(me)) - f.deadline_cost(id, sim.tick, move_wait(p)));
            value += 0.63 * (threat - position_threat(f, sim, p, pos));
            value -= 0.72 * std::max(0, p.stun - 1) + 0.62 * std::max(0, p.root - std::max(0, me.root - elapsed));
            if (option.action.kind == MOVE && first == forecast.memory.trace[me.seat].previous && first != at(me))
                value -= 0.52;
            if (p.charging && f.closest <= 10 && f.focus >= 0) {
                const int ready = std::min(e.R.spear_max, p.charge + p.energy(BOLT) / e.R.spear_cost);
                if (ready >= e.R.spear_min && gap(pos, at(sim.players[f.focus])) <= e.R.spear_range(ready))
                    value += (0.9 + 0.31 * p.charge) * charge_value_factor(sim.R, p, sim.tick);
            }
            if (!sim.finished && tactical) {
                double pending = impending(f, sim, p, pos, 0, std::max(2, move_wait(p)), true);
                value -= 0.30 * std::max(0.0, pending);
            }
        } else {
            harm += 65.0;
            value -= 68.0 + (f.allies.size() <= 1 ? 28.0 : 0.0);
        }

        for (int seat : f.allies) {
            const Player& before = e.players[seat];
            const Player& after = sim.players[seat];
            value += (e.R.team_count <= 2 ? 55.0 : 47.0) * (after.kills - before.kills);
            if (seat == me.seat) continue;
            double loss = health(before.hp) - health(after.hp) + 0.56 * (burn_debt(sim, after) - burn_debt(e, before));
            if (!after.alive) loss += 66.0 + (f.allies.size() <= 2 ? 19.0 : 0.0);
            else loss += 0.59 * std::max(0, after.root - std::max(0, before.root - elapsed));
            harm += 0.68 * std::max(0.0, loss);
            value -= 1.04 * loss;
        }
        value -= 0.33 * std::max(0, p.team_dmg - me.team_dmg);
        for (int seat : f.enemies) {
            const Player& before = e.players[seat];
            const Player& after = sim.players[seat];
            int team_damage = 0;
            for (int ally : f.allies)
                team_damage += sim.dmg_to[seat * n + ally] - e.dmg_to[seat * n + ally];
            const bool credit = after.last_enemy >= 0 && sim.players[after.last_enemy].team == me.team &&
                                after.last_enemy_tick >= e.tick;
            double damage = team_damage;
            if (credit) damage = std::max(damage, before.hp - static_cast<double>(after.hp));
            const double weight = (e.R.team_count == 2 ? 0.94 : 0.86) + (seat == f.focus ? 0.14 : 0.0) +
                                  (before.hp <= 42 ? 0.13 : 0.0);
            damage = std::clamp(damage, 0.0, before.hp + static_cast<double>(e.R.orb_hp));
            value += weight * damage;
            if (after.alive) {
                if (after.burn_owner >= 0 && sim.players[after.burn_owner].team == me.team)
                    value += 0.60 * (burn_debt(sim, after) - (before.burn_owner == after.burn_owner ? burn_debt(e, before) : 0.0));
                if (credit) value += 0.62 * std::max(0, after.stun - 1);
                if (option.action.kind == SK_FREEZE)
                    value += frozen_value(sim, after) - 0.55 * std::max(0, before.root - elapsed);
            } else {
                value += e.R.team_count == 2 ? 30.0 : credit ? 13.0 : 3.0;
            }
        }

        // A newly lit tower may take longer than the rollout to fall.
        for (int i : f.towers) {
            const Cell& before = e.cells[i];
            const Cell& after = sim.cells[i];
            if (after.t != TOWER || after.burn == 0 || (before.burn > 0 && before.owner == after.owner) ||
                after.owner != me.seat) continue;
            double zone = 0;
            for (int seat : f.enemies) {
                const Player& q = sim.players[seat];
                if (q.alive && falls_on(sim, point(e, i), at(p), at(q))) zone += 3.7;
            }
            for (int seat : f.allies) {
                const Player& q = sim.players[seat];
                if (q.alive && falls_on(sim, point(e, i), at(p), at(q))) zone -= 5.2;
            }
            value += zone;
        }
        if (sim.finished) {
            const auto ranks = sim.ranking();
            int place = static_cast<int>(std::find(ranks.begin(), ranks.end(), me.team) - ranks.begin());
            value += (place == 0 ? 52.0 : 0.0) - 55.0 * place / std::max(1, e.R.team_count - 1);
        }
        return {value, harm};
    }
};

bool active_near(const Field& f) {
    const Engine& e = f.e;
    const Point us = at(f.me);
    if (f.closest <= std::min(12, f.me.charging ? e.R.spear_range(f.me.charge) + 1 : 10)) return true;
    if (e.cells[f.mine].burn > 0 || f.me.burning > 0 || e.cells[f.mine].t == MAGMA) return true;
    for (const Shot& s : e.shots) {
        if (gap(us, {s.x, s.y}) <= 7) return true;
        if (s.skill == SK_STRIKE && f.g[f.mine].water >= 0) return true;
        if (s.skill == SK_SPEAR && gap(us, {s.x0, s.y0}) + gap(us, {s.x, s.y}) <= s.len() + 4)
            return true;
    }
    for (const Tornado& t : e.tornadoes)
        if (gap(us, {t.x, t.y}) <= 8) return true;
    for (const PendingFreeze& a : e.pending_freezes)
        if (gap(us, {a.x, a.y}) <= 4) return true;
    return false;
}

Rated large_match_action(const Field& f) {
    const Engine& e = f.e;
    const Player& me = f.me;
    const Action move = follow_move(f, e, me, true);
    const double danger = impending(f, e, me, at(me), 0, std::max(3, move_wait(me)), true);
    const Rated attack = quick_attack(e, me, true);
    if (attack.score >= 7.5 + (move.kind == MOVE ? 1.24 * std::max(0.0, danger) : 0.0)) return attack;
    if (danger > 4.0 && move.kind == MOVE) return {move, 0.0, f.focus};
    int element = -1;
    double gain = 0;
    for (int el = 0; el < EL_COUNT; ++el) {
        if (!(f.g[f.mine].source & (1 << el)) || el == me.chan_el || me.energy(el) >= e.R.energy_cap) continue;
        const double value = f.draw_gain(el, 6);
        if (value > gain) {
            element = el;
            gain = value;
        }
    }
    if (element >= 0 && gain >= (move.kind == MOVE ? 4.2 : 1.2) && danger <= 5.0)
        return {{DRAW, element}, gain, f.focus};
    return {move, 0.0, f.focus};
}

Rated choose(const player::Game& game, const Field& f, const Memory& memory) {
    const Engine& e = f.e;
    if (e.players.size() > 24) return large_match_action(f);
    const bool tactical = active_near(f);
    const Forecast forecast(f, memory, tactical);
    Catalog catalog(game, f, forecast);
    catalog.collect(tactical, memory.trace[f.me.seat]);
    const Search search(f, forecast, tactical);
    std::stable_sort(catalog.offense.begin(), catalog.offense.end(), [](const Rated& a, const Rated& b) {
        return a.score > b.score;
    });
    const int fires = static_cast<int>(std::count_if(e.cells.begin(), e.cells.end(), [](const Cell& c) {
        return c.burn > 0;
    }));
    const size_t effects = e.shots.size() + e.pending_freezes.size() + e.tornadoes.size() + e.rains.size();
    // Bound the number of copies and turns by visible simulation work.
    const bool severe = effects >= 18 || e.tornadoes.size() + e.rains.size() >= 7 || fires >= 100;
    const bool busy = severe || e.players.size() > 16 || effects >= 13;
    std::array<int, 16> tried{};
    std::vector<Rated> actions = catalog.mobility;
    const int limit = severe ? 7 : busy ? 10 : 16;
    int selected = 0;
    for (const Rated& r : catalog.offense) {
        const int k = r.action.kind;
        if (k < 0 || k >= static_cast<int>(tried.size())) continue;
        if (tried[k] >= (k == SK_SHIELD ? 4 : 2)) continue;
        if ((k == SK_FIREBALL || k == SK_STRIKE || k == SK_TORNADO || k == SK_FLAME) && tried[k] > 0 &&
            selected >= limit - 4) continue;
        actions.push_back(r);
        ++tried[k];
        if (++selected >= limit) break;
    }
    if (actions.size() == 1) return actions.front();

    struct Tested {
        Rated option;
        double score;
        Outcome first, second;
    };
    std::vector<Tested> scored;
    scored.reserve(actions.size());
    const int horizon = tactical ? LOOK : 2 * e.R.decision_ticks;
    auto prior = [](const Rated& item) { return 0.087 * std::clamp(item.score, -16.0, 40.0); };
    for (const Rated& r : actions) {
        const Outcome first = search.simulate(r, 0, horizon);
        scored.push_back({r, first.value + prior(r), first, {}});
    }
    const auto descending = [](const Tested& a, const Tested& b) { return a.score > b.score; };
    std::stable_sort(scored.begin(), scored.end(), descending);
    if (!tactical) return scored.front().option;
    const int rerun = severe ? 4 : busy ? 6 : 9;
    if (static_cast<int>(scored.size()) > rerun) {
        for (int i = rerun; i < static_cast<int>(scored.size()); ++i) {
            if (scored[i].option.action.kind == MOVE) {
                scored[rerun - 1] = scored[i];
                break;
            }
        }
        scored.resize(rerun);
    }
    for (Tested& result : scored) {
        result.second = search.simulate(result.option, 1, horizon);
        result.score = 0.52 * result.first.value + 0.48 * result.second.value -
                       0.13 * std::abs(result.first.harm - result.second.harm) + prior(result.option);
    }
    std::stable_sort(scored.begin(), scored.end(), descending);
    Rated best = scored.front().option;
    double best_value = -INF;
    const int deep = severe ? 2 : busy ? 3 : 5;
    for (int i = 0; i < std::min(deep, static_cast<int>(scored.size())); ++i) {
        const Tested& r = scored[i];
        const Outcome evasive = search.simulate(r.option, 2, horizon);
        const double lo = std::min({r.first.harm, r.second.harm, evasive.harm});
        const double hi = std::max({r.first.harm, r.second.harm, evasive.harm});
        const double v = 0.33 * r.first.value + 0.39 * r.second.value + 0.28 * evasive.value -
                         0.15 * (hi - lo) + prior(r.option);
        if (v > best_value) {
            best_value = v;
            best = r.option;
        }
    }
    return best;
}

void post_signal(const player::Game& game, const Field& f, const Rated& choice) {
    if (!f.team_protocol(game)) return;
    const Engine& e = f.e;
    const Player& me = f.me;
    const Action a = choice.action;
    int target = choice.target >= 0 ? choice.target : f.focus;
    const int seat = target >= 0 ? target : 15;
    if (a.kind == SK_STRIKE || a.kind == SK_WATERBALL || a.kind == SK_FREEZE || a.kind == SK_RAIN ||
        a.kind == SK_FIREBALL || a.kind == SK_TORNADO) {
        const int kind = a.kind == SK_STRIKE && choice.helper >= 0 ? REQUEST_RAIN : INCOMING;
        const int due = a.kind == SK_TORNADO ? e.tick : e.tick + aimed_delay(e, me, a);
        game.board.set(Signal{kind, a.aim(), due, seat}.word());
    } else if (me.hp <= 41 && (tile(e, at(me)).t == MAGMA || impending(f, e, me, at(me), 0, 4, true) >= 16)) {
        game.board.set(Signal{AVOID, at(me), e.tick, me.seat}.word());
    } else if (me.slot == 1 && me.energy(WATER) >= e.R.rain_cost && me.cd <= 1 && me.stun <= 1 &&
               a.kind < 0 && !e.burning(tile(e, at(me)))) {
        game.board.set(Signal{RAIN_READY, at(me), e.tick, me.seat}.word());
    } else if (target >= 0 && f.closest <= 12) {
        const Signal last = Signal::read(game.board.mine());
        const Point pos = at(e.players[target]);
        if (last.kind != FOCUS || last.seat != target || gap(last.target, pos) > 1 || ((e.tick - last.tick) & 63) >= 6)
            game.board.set(Signal{FOCUS, pos, e.tick, target}.word());
    } else {
        game.board.set(0);
    }
}

}  // namespace

elem::Value decide(const player::Game& g) {
    static Memory memory;
    memory.update(g);
    if (g.self().stun > 1) {
        if (g.board.mine() != 0) g.board.set(0);
        return player::idle();
    }
    const Field field(g, memory);
    if (field.enemies.empty()) return player::idle();
    memory.focus = field.focus;
    const Rated selected = choose(g, field, memory);
    post_signal(g, field, selected);
    return selected.action.json();
}
