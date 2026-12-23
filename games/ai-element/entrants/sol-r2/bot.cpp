#include "player.hpp"

#include <cmath>
#include <ctime>
#include <limits>
#include <numeric>
#include <queue>
#include <tuple>

namespace {
using namespace elem;

constexpr double INF = 1e8;
constexpr int FORECAST = 12;

bool use_combinations(const Rules& rules) {
    return rules.team_count < 6 && (rules.team_count > 2 || rules.team_size > 1);
}

struct Strategy {
    bool counterplay;
    bool combinations;

    explicit Strategy(const Rules& r)
        : counterplay(r.team_count > 2 || r.team_size > 1), combinations(use_combinations(r)) {}
};

struct Pos {
    int x = 0, y = 0;
    bool operator==(Pos b) const { return x == b.x && y == b.y; }
    bool operator!=(Pos b) const { return !(*this == b); }
};

Pos where(const Player& p) { return {p.x, p.y}; }
Pos step(Pos p, int d) { return {p.x + DX[d], p.y + DY[d]}; }
int distance(Pos a, Pos b) { return cheb(a.x, a.y, b.x, b.y); }
int manhattan(Pos a, Pos b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y); }
int sign(int d) { return (d > 0) - (d < 0); }
bool inside(const Engine& e, Pos p) { return e.inside(p.x, p.y); }
bool passable(const Engine& e, Pos p) { return e.passable(p.x, p.y); }
const Cell& tile(const Engine& e, Pos p) { return e.cell(p.x, p.y); }
Pos center(const Engine& e) { return {e.orb_x(), e.orb_y()}; }
int index(const Engine& e, Pos p) { return e.idx(p.x, p.y); }
Pos coords(const Engine& e, int i) { return {i % e.w, i / e.w}; }

enum { WAIT = -1, MOVE = -2, DRAW = -3, CHARGE = -4 };

struct Action {
    int skill = WAIT, x = 0, y = 0, power = 0;

    static Action at(int skill, Pos p, int power = 0) { return {skill, p.x, p.y, power}; }
    Pos aim() const { return {x, y}; }
    bool operator==(const Action& other) const {
        return skill == other.skill && x == other.x && y == other.y && power == other.power;
    }
    Value as_json() const {
        switch (skill) {
            case WAIT: return player::idle();
            case MOVE: return player::move(x);
            case DRAW: return player::draw(x);
            case CHARGE: return player::charge();
            case SK_GUST: return player::gust(power);
            case SK_CHAIN: return player::chain(x);
            case SK_FREEZE: return player::freeze(x, y, power);
            case SK_FLAME: case SK_JET: case SK_SHIELD: case SK_STEER: return player::cast_dir(skill, x);
            default: return player::cast_at(skill, x, y);
        }
    }
};

struct Trace {
    Pos p;
    std::array<double, 4> heading{};
    double motion = 0.53;
    int still = 0;
    int cd = 0;
};

struct Memory {
    std::vector<Trace> traces;
    int weather_until = 0;
    void update(const player::Game& g) {
        if (g.turn == 0 || traces.size() != g.e.players.size()) {
            traces.assign(g.e.players.size(), {});
            weather_until = 0;
            for (const Player& p : g.e.players) {
                Trace& t = traces[p.seat];
                t.p = where(p);
                t.cd = p.move_cd;
            }
            return;
        }
        for (const Player& p : g.e.players) {
            Trace& t = traces[p.seat];
            Pos next = where(p);
            for (double& speed : t.heading) speed *= 0.83;
            if (next != t.p) {
                if (manhattan(next, t.p) == 1 && p.move_cd >= g.rules.move_ticks - g.rules.decision_ticks + 1) {
                    for (int d = 0; d < 4; ++d)
                        if (step(t.p, d) == next) t.heading[d] += 0.58;
                    t.motion += 0.19 * (1.0 - t.motion);
                }
                t.still = 0;
            } else if (p.stun <= 1 && p.root <= 1 && t.cd <= g.rules.decision_ticks) {
                t.motion *= 0.85;
                t.still++;
            }
            t.p = next;
            t.cd = p.move_cd;
        }
    }
};

int ring_at(const Engine& e, Pos p) {
    const int layer = e.layer_of(p.x, p.y);
    return layer <= e.last_ring_layer() ? e.ring_tick(layer) : std::numeric_limits<int>::max() / 4;
}

bool may_walk(const Engine& e, const Player& p) {
    return p.stun <= 1 && std::max(p.move_cd, p.root) <= e.R.decision_ticks;
}

int open_neighbors(const Engine& e, Pos p) {
    int count = 0;
    for (int d = 0; d < 4; ++d) {
        const Pos q = step(p, d);
        if (passable(e, q) && tile(e, q).t != MAGMA) ++count;
    }
    return count;
}

int axis(Pos a, Pos b, int range) {
    const int dist = distance(a, b);
    if (dist == 0 || dist > range || (a.x != b.x && a.y != b.y)) return -1;
    return Engine::face_towards(a.x, a.y, b.x, b.y);
}

bool beam_open(const Engine& e, Pos a, Pos b, bool first_player) {
    int d = axis(a, b, e.w + e.h);
    if (d < 0) return false;
    for (a = step(a, d); a != b; a = step(a, d)) {
        if (e.stops_beam(a.x, a.y) || (first_player && e.player_at(a.x, a.y) >= 0)) return false;
    }
    return true;
}

bool spear_open(const Engine& e, Pos start, Pos target) {
    Shot line;
    line.x0 = start.x;
    line.y0 = start.y;
    line.x = target.x;
    line.y = target.y;
    int len = line.len();
    for (int k = 1; k < len; ++k) {
        auto [x, y] = line.at(k);
        if (e.stops_beam(x, y) || e.player_at(x, y) >= 0) return false;
    }
    return len > 0;
}

double lava_exposure(const Engine& e, const Player& p, Pos at) {
    const Cell& c = tile(e, at);
    const int distance_to_ring = ring_at(e, at) - e.tick;
    if (c.t != MAGMA && distance_to_ring > 4) return 0;
    int unsafe_layers = e.ring_layer;
    if (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) - e.tick <= 4) ++unsafe_layers;
    const int depth = std::max(1, unsafe_layers - e.layer_of(at.x, at.y));
    int travel = std::max(2, p.move_cd - 1) + (depth - 1) * e.R.move_ticks;
    int doors = 0;
    for (int d = 0; d < 4; ++d) {
        const Pos nb = step(at, d);
        if (passable(e, nb) && e.layer_of(nb.x, nb.y) >= e.layer_of(at.x, at.y)) ++doors;
    }
    if (doors <= 1) travel += 2;
    const double damage = static_cast<double>(e.R.ring_dpt) * std::clamp(travel, 2, 13);
    return c.t == MAGMA ? damage : damage * (distance_to_ring <= 1 ? 0.87 : 0.56);
}

double push_value(const Engine& e, const Player& p, Pos start, int dx, int dy,
                  int count, int impact, bool jet = false) {
    if (p.root > 1 || (dx == 0 && dy == 0)) return 0;
    Pos at = start;
    int k = 0;
    for (; k < count; ++k) {
        Pos next{at.x + dx, at.y + dy};
        if (inside(e, next) && tile(e, next).t == PIT) {
            if (p.pit_safe <= 1) return e.R.pit_damage + 3.0;
            if (jet) return 0;
        }
        if (!passable(e, next)) break;
        int there = e.player_at(next.x, next.y);
        if (there != -1 && there != p.seat) break;
        at = next;
    }
    double v = (count - k) * impact;
    const Cell& c = tile(e, at);
    const double magma = use_combinations(e.R) ? lava_exposure(e, p, at) :
                         c.t == MAGMA ? e.R.ring_dpt * (2.1 + 0.9 * std::max(0, e.ring_layer - e.layer_of(at.x, at.y))) : 0;
    if (magma > 0) {
        v += magma;
    } else if (c.burn > 0) {
        v += e.R.fire_dpt * std::min(3, c.burn);
    }
    return v;
}

double burn_status(const Engine& e, const Player& p) {
    if (p.burning <= 0) return 0;
    int water = 5;
    for (int dy = -3; dy <= 3; ++dy)
        for (int dx = -3; dx <= 3; ++dx)
            if (std::abs(dx) + std::abs(dy) < water && e.is_water(p.x + dx, p.y + dy))
                water = std::abs(dx) + std::abs(dy);
    int reachable = std::max(1, std::min(water * 4 + std::max(0, p.root - 2), 14));
    return e.R.burning_dpt * std::min(p.burning, reachable);
}

Pos tornado_step(const Engine& e, Pos p, int direction) {
    if (direction >= 0 && passable(e, step(p, direction))) return step(p, direction);
    return p;
}

double tornado_contact(const Engine& e, const Tornado& t, const Player& p, Pos at, Pos spot, int heading, int eta) {
    if (distance(at, spot) > e.R.tornado_radius) return 0;
    const Cell& c = tile(e, spot);
    const int kind = e.burning(c) ? TK_FIRE : e.is_water(c) ? TK_WATER : t.kind;
    double damage = kind == TK_FIRE ? e.R.tornado_fire_damage + (p.wet > eta ? 1.0 : 7.0) :
                    kind == TK_STORM ? e.R.storm_damage + 3.0 : e.R.tornado_damage + 1.4;
    if (p.root > eta + 1) return damage;
    Tornado proxy = t;
    proxy.x = spot.x;
    proxy.y = spot.y;
    proxy.heading = heading;
    Player victim = p;
    victim.x = at.x;
    victim.y = at.y;
    victim.pit_safe = std::max(0, p.pit_safe - eta - 1);
    int to = e.throw_target(proxy, victim);
    if (to >= 0) {
        const Cell& there = e.cells[to];
        if (there.t == PIT) damage += e.R.pit_damage;
        damage += use_combinations(e.R) ? lava_exposure(e, victim, coords(e, to)) :
                                          there.t == MAGMA ? 2.7 * e.R.ring_dpt : 0;
        if (there.burn > 0) damage += 1.6 * e.R.fire_dpt;
    } else {
        damage += 1.5;
    }
    return damage;
}

// Estimate the hazards a move must cross before the next chance to reposition.
double local_hazard(const Engine& e, const Player& p, Pos at, int arrival, int until) {
    if (!inside(e, at)) return INF;
    const Cell& c = tile(e, at);
    const int span = std::max(1, until - arrival + 1);
    double risk = 0;
    if (c.t == MAGMA) {
        risk += e.R.ring_dpt * span;
    } else {
        const int to_ring = ring_at(e, at) - e.tick;
        if (to_ring <= until) risk += e.R.ring_dpt * (until - std::max(to_ring, arrival) + 1);
        if (c.burn > arrival) risk += e.R.fire_dpt * std::min(span, c.burn - arrival);
        else if (e.flammable(c)) {
            for (int d = 0; d < 4; ++d) {
                Pos nb = step(at, d);
                if (!inside(e, nb)) continue;
                const Cell& n = tile(e, nb);
                if (n.t == MAGMA || (n.burn > 0 && n.age + until >= e.R.spread_after)) {
                    risk += e.R.fire_dpt * 1.15;
                    break;
                }
            }
        }
    }
    if (p.burning > 0) {
        if (e.is_water(c)) risk -= std::min(12, p.burning) * e.R.burning_dpt * 0.57;
        else {
            for (int d = 0; d < 4; ++d) {
                Pos nb = step(at, d);
                if (e.is_water(nb.x, nb.y)) { risk -= std::min(6, p.burning) * 0.42; break; }
            }
        }
    }

    for (const Shot& s : e.shots) {
        const Pos aim{s.x, s.y};
        int eta = s.t1 - e.tick;
        if (s.skill != SK_SPEAR && (eta < arrival || eta > until + 1)) continue;
        const double soon = eta <= until ? 1.0 : 0.60;
        if (s.skill == SK_STRIKE) {
            if (at == aim) risk += soon * (e.is_water(c) ? e.R.zap_damage : e.R.strike_damage);
            else if (e.is_water(c) && e.is_water(aim.x, aim.y)) {
                const int d = manhattan(at, aim);
                const double factor = d == 1 ? 1.0 : distance(at, aim) <= 3 ? 0.80 : 0.33;
                risk += soon * factor * e.R.zap_damage;
            }
        } else if (s.skill == SK_FIREBALL && manhattan(at, aim) <= 1) {
            const bool lights = (Engine::icy_ground(c.t) && !e.is_water(c) && c.ice <= eta) || c.burn > 0;
            if (lights) risk += soon * (2.0 + e.R.fire_dpt * std::max(1, until + 1 - eta));
            if (at == aim) risk += soon * (e.R.fire_hit_damage + (p.wet > eta ? 0 : 9));
        } else if (s.skill == SK_ICEBALL && distance(at, aim) <= e.R.water_radius) {
            risk += soon * (at == aim ? e.R.ice_ball_damage + 4.0 : 4.0);
        } else if (s.skill == SK_SPEAR && s.owner != p.seat) {
            for (int j = s.pos + 1; j <= s.len(); ++j) {
                auto xy = s.at(j);
                if (e.stops_beam(xy.first, xy.second)) break;
                const int when = std::max(s.t0 + 1, e.tick) - e.tick + (j - s.pos - 1) / std::max(1, s.speed);
                if (when > until + 1) break;
                if (when >= arrival && at == Pos{xy.first, xy.second}) {
                    risk += (when <= until ? 0.90 : 0.49) * s.dmg;
                    break;
                }
            }
        }
    }
    for (const Tornado& t : e.tornadoes) {
        if (t.end <= e.tick + arrival || t.next_move > e.tick + until + 1) continue;
        Pos previous{t.x, t.y};
        if (distance(at, previous) > e.R.tornado_radius + 4) continue;
        const Player& owner = e.players[t.owner];
        const bool can_steer = owner.alive && owner.team != p.team && owner.energy(WIND) >= e.R.steer_cost;
        for (int now = t.next_move; now < t.end && now <= e.tick + until + 1; now += e.R.tornado_move) {
            Pos to = now > t.t0 ? tornado_step(e, previous, t.heading) : previous;
            const int eta = now - e.tick;
            if (eta >= arrival) {
                double actual = tornado_contact(e, t, p, at, to, t.heading, eta);
                double potential = actual;
                if (can_steer && now > t.t0) {
                    for (int d = 0; d < 4; ++d) {
                        Pos other = tornado_step(e, previous, d);
                        potential = std::max(potential, tornado_contact(e, t, p, at, other, d, eta));
                    }
                }
                risk += std::max(actual, 0.47 * potential) * (eta <= until ? 1.0 : 0.70);
                if (actual > 0) break;
            }
            previous = to;
        }
    }
    return risk;
}

struct Board {
    const Engine& e;
    const Player& me;
    const Strategy strategy;
    const bool weather_guard;
    int size;
    std::vector<std::array<int, 4>> next;
    std::vector<int> occupant, components, sources, exits, water_casters;
    std::vector<double> entry, supply, from_me, from_orb, to_goal, refuge, to_water, off_water;
    std::vector<int> latest;
    std::vector<int> first;
    std::array<double, EL_COUNT> unit{};
    int goal = -1, orb = -1, mine = -1;
    int enemies = 0, allies = 0;
    int closest_enemy = 99;
    int wait_orb = 0;
    bool has_pits = false;
    double hp_lead = 0;

    Board(const Engine& engine, const Player& self, bool guard = true)
        : e(engine), me(self), strategy(e.R), weather_guard(guard), size(static_cast<int>(e.cells.size())), next(size), occupant(size, -1),
          components(size, -1), sources(size), exits(size), water_casters(size), entry(size, INF), supply(size),
          latest(size, -1000000), first(size, -1) {
        mine = index(e, where(me));
        orb = index(e, center(e));
        wait_orb = e.orb_here ? 0 : std::max(0, e.orb_next - e.tick);
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            occupant[index(e, where(p))] = p.seat;
            if (p.team == me.team) {
                ++allies;
            } else {
                ++enemies;
                closest_enemy = std::min(closest_enemy, distance(where(me), where(p)));
                hp_lead = enemies == 1 ? me.hp - p.hp : std::min(hp_lead, double(me.hp - p.hp));
            }
        }
        int pit_cells = 0;
        for (const Cell& c : e.cells) if (c.t == PIT) ++pit_cells;
        has_pits = pit_cells > 0;
        unit = {1.23, has_pits ? 1.13 : 0.85, 1.43, 0.77, has_pits ? 1.39 : 1.18};
        if (e.tick > e.R.ring_start + 3 * e.R.ring_every) unit[WIND] += 0.32;
        if (me.energy(FIRE) == 0 && me.energy(BOLT) == 0 && me.energy(WIND) == 0) {
            unit[FIRE] += 0.26;
            unit[BOLT] += 0.24;
            unit[WIND] += 0.12;
        }

        for (int i = 0; i < size; ++i) {
            const Pos p = coords(e, i);
            int k = 0;
            for (int d = 0; d < 4; ++d) {
                Pos nb = step(p, d);
                next[i][d] = inside(e, nb) ? index(e, nb) : -1;
                if (passable(e, nb) && tile(e, nb).t != MAGMA) ++k;
            }
            exits[i] = k;
            const Cell& c = e.cells[i];
            if (!passable(e, p) && i != mine) continue;
            const int speed = e.is_water(c) ? e.R.water_move_ticks : e.R.move_ticks;
            entry[i] = double(((speed + e.R.decision_ticks - 1) / e.R.decision_ticks) * e.R.decision_ticks);
            if (c.t == MAGMA) entry[i] += 40;
            else if (c.burn > 0) entry[i] += 3.5 + 0.18 * std::min(32, c.burn);
            if (occupant[i] >= 0 && i != mine) entry[i] += 13.0;
            if (occupant[i] >= 0 && i != mine && e.players[occupant[i]].team == me.team) entry[i] += 3.0;
            if (c.t != MAGMA) {
                const int until = ring_at(e, p) - e.tick;
                if (until <= 26) entry[i] += std::max(0.0, (26 - until) * 0.38);
            }
            for (int dy = -e.R.draw_reach; dy <= e.R.draw_reach; ++dy)
                for (int dx = -e.R.draw_reach; dx <= e.R.draw_reach; ++dx) {
                    Pos nb{p.x + dx, p.y + dy};
                    if (!inside(e, nb)) continue;
                    const Cell& a = tile(e, nb);
                    if (a.t == BRAZIER || e.burning(a)) sources[i] |= 1 << FIRE;
                    if (e.is_water(a)) sources[i] |= 1 << WATER;
                    if (a.t == PYLON) sources[i] |= 1 << BOLT;
                    if (a.t == CRYSTAL || a.ice > 0 || a.wall > 0) sources[i] |= 1 << ICE;
                    if (a.t == VENT) sources[i] |= 1 << WIND;
                }
        }
        std::vector<int> queue;
        for (int i = 0; i < size; ++i) {
            if (components[i] >= 0 || !e.is_water(e.cells[i])) continue;
            queue.assign(1, i);
            components[i] = i;
            for (size_t j = 0; j < queue.size(); ++j)
                for (int n : next[queue[j]])
                    if (n >= 0 && components[n] < 0 && e.is_water(e.cells[n])) {
                        components[n] = i;
                        queue.push_back(n);
                    }
        }
        for (const Player& p : e.players) {
            if (!p.alive || p.team == me.team || p.energy(BOLT) < e.R.cost[BOLT]) continue;
            const int here = components[index(e, where(p))];
            std::vector<char> reach(size, 0);
            for (int i = 0; i < size; ++i) {
                const int comp = components[i];
                if (comp >= 0 && comp != here && !reach[comp] && distance(where(p), coords(e, i)) <= e.R.range[BOLT]) {
                    reach[comp] = 1;
                    ++water_casters[comp];
                }
            }
        }
        if (weather_guard)
            for (int i = 0; i < size; ++i)
                if (components[i] >= 0 && water_casters[components[i]] > 0 && entry[i] < INF)
                    entry[i] += 1.5 + 0.9 * std::min(3, water_casters[components[i]]);
    }

    double energy_bar(int el, int en) const {
        return en > 0 ? unit[el] * (1.15 + 0.82 * std::min(7, en) + 0.43 * std::max(0, en - 7)) : 0;
    }

    double stock(const Player& p) const {
        double value = 0;
        int attacks = 0;
        for (int i = 0; i < p.nslots; ++i) {
            int el = p.slot_el[i], en = p.slot_en[i];
            value += energy_bar(el, en);
            if ((el == FIRE && en >= e.R.flame_cost) || (el == BOLT && en >= e.R.cost[BOLT]) ||
                (el == WATER && en >= e.R.jet_cost) || (el == WIND && en >= e.R.cost[WIND])) ++attacks;
        }
        if (p.charging) {
            value += 0.87 * unit[BOLT] * p.charge;
            if (p.charge >= e.R.spear_min) ++attacks;
        }
        return value + (attacks > 0 ? 1.9 : 0.0);
    }

    double draw_value(int el, int turns) const {
        const int old = me.energy(el);
        double value = energy_bar(el, std::min(e.R.energy_cap, old + turns * e.R.draw_per_tick)) - energy_bar(el, old);
        if (me.nslots == e.R.slot_cap && me.find_slot(el) < 0) {
            int last = me.nslots - 1;
            value -= 1.15 * energy_bar(me.slot_el[last], me.slot_en[last]);
        }
        if (me.chan_el == el) value += 1.1;
        return value;
    }

    std::vector<double> paths(int start, bool reverse, bool toward_orb, bool track) {
        std::vector<double> dist(size, INF);
        using Node = std::pair<double, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        dist[start] = 0;
        open.emplace(0, start);
        while (!open.empty()) {
            auto [cost, u] = open.top();
            open.pop();
            if (cost != dist[u]) continue;
            for (int d = 0; d < 4; ++d) {
                int v = next[u][d];
                if (v < 0 || entry[v] >= INF) continue;
                int into = reverse ? u : v;
                double length = entry[into];
                if (toward_orb && e.cells[into].t != MAGMA) length = std::min(11.0, length);
                else if (track && u == mine) {
                    length += occupant[v] >= 0 ? 9.0 : 0.0;
                }
                if (cost + length >= dist[v]) continue;
                dist[v] = cost + length;
                if (track) first[v] = u == mine ? d : first[u];
                open.emplace(dist[v], v);
            }
        }
        return dist;
    }

    std::vector<double> distances_to(const std::vector<int>& targets, double lava_cost) const {
        std::vector<double> d(size, INF);
        using Node = std::pair<double, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        for (int i : targets) {
            d[i] = 0;
            open.emplace(0, i);
        }
        while (!open.empty()) {
            auto [cost, u] = open.top();
            open.pop();
            if (cost != d[u]) continue;
            const Cell& c = e.cells[u];
            const double move = e.is_water(c) ? e.R.water_move_ticks + 1 : e.R.move_ticks + 1;
            const double edge = move + (c.t == MAGMA ? lava_cost : 0) + (c.burn > 0 ? 2.2 : 0);
            for (int v : next[u]) {
                if (v < 0 || entry[v] >= INF || cost + edge >= d[v]) continue;
                d[v] = cost + edge;
                open.emplace(d[v], v);
            }
        }
        return d;
    }

    void escape_routes() {
        int root = orb;
        if (entry[root] >= INF || e.cells[root].t == MAGMA) {
            double best = INF;
            for (int i = 0; i < size; ++i) {
                if (entry[i] >= INF || e.cells[i].t == MAGMA) continue;
                double key = 10.0 * distance(coords(e, i), center(e)) - e.layer_of(i % e.w, i / e.w);
                if (key < best) { best = key; root = i; }
            }
        }
        using Node = std::pair<int, int>;
        std::priority_queue<Node> pq;
        latest[root] = ring_at(e, coords(e, root));
        pq.emplace(latest[root], root);
        while (!pq.empty()) {
            auto [deadline, u] = pq.top();
            pq.pop();
            if (deadline != latest[u]) continue;
            const int speed = e.is_water(e.cells[u]) ? e.R.water_move_ticks : e.R.move_ticks;
            const int spend = ((speed + e.R.decision_ticks - 1) / e.R.decision_ticks) * e.R.decision_ticks;
            for (int v : next[u]) {
                if (v < 0 || entry[v] >= INF || e.cells[v].t == MAGMA) continue;
                const int next_deadline = std::min(ring_at(e, coords(e, v)), deadline - spend);
                if (next_deadline <= latest[v]) continue;
                latest[v] = next_deadline;
                pq.emplace(latest[v], v);
            }
        }
        std::vector<int> safe;
        for (int i = 0; i < size; ++i)
            if (entry[i] < INF && e.cells[i].t != MAGMA && latest[i] >= e.tick + 26) safe.push_back(i);
        refuge = distances_to(safe, 36.0);
        std::vector<int> wet, dry;
        for (int i = 0; i < size; ++i) {
            if (entry[i] >= INF || e.cells[i].t == MAGMA) continue;
            if (e.is_water(e.cells[i])) {
                if (latest[i] > e.tick + 7) wet.push_back(i);
            } else if (e.cells[i].burn == 0) {
                dry.push_back(i);
            }
        }
        to_water = distances_to(wet, 48.0);
        off_water = distances_to(dry, 48.0);
    }

    double ring_pressure(Pos p, double now) const {
        const int i = index(e, p);
        const double slack = latest[i] - now;
        if (slack >= 31) return 0;
        if (slack >= 0) return 0.63 * (31 - slack);
        return 19.6 + std::min(48.0, 0.61 * refuge[i]) + (e.cells[i].t == MAGMA ? 4.0 : 0.0);
    }

    double water_distance(Pos p) const {
        const int i = index(e, p);
        return to_water[i];
    }

    double strategic_burn(const Player& p) const {
        if (p.burning <= 0) return 0;
        double eta = water_distance(where(p)) + std::max({0, p.root - 1, p.stun - 1, p.move_cd - 1});
        return std::min(double(p.burning), eta) * e.R.burning_dpt;
    }

    double electric_pressure(Pos a, const Player& self) const {
        if (!strategy.counterplay || !weather_guard) return 0.0;
        const Rules& r = e.R;
        const int i = index(e, a), comp = components[i];
        double threat = 0, total = 0;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == self.team || q.stun > 3) continue;
            const Pos at = where(q);
            const int d = distance(a, at);
            if (d > r.range[BOLT] + 1) continue;
            const bool reload = (sources[index(e, at)] & (1 << BOLT)) != 0 && ring_at(e, at) > e.tick + 8;
            const int energy = q.energy(BOLT);
            const bool can_strike = energy >= r.cost[BOLT] || reload;
            const bool can_chain = energy >= r.chain_cost || reload;
            if (!can_strike) continue;
            double v = 0;
            if (can_chain && d <= r.chain_range + 1) {
                const double hit = d <= r.chain_range - 1 ? 1.0 : d == r.chain_range ? 0.75 : 0.25;
                v += hit * (1.3 + (self.hp <= 28 ? 2.0 : 0.0) + (self.hp <= r.chain_damage ? 10.0 : 0.0));
                if (reload) v += hit * 2.1;
                if (self.wet > 1 || comp >= 0) v += 1.25 * hit;
            }
            const bool can_rain = q.energy(WATER) >= r.rain_cost ||
                                  (q.energy(WATER) + 3 >= r.rain_cost && (sources[index(e, at)] & (1 << WATER)));
            if (can_rain && d <= r.range[BOLT] + 1 && e.cells[i].ice <= 3) {
                double rain = d <= r.rain_range ? 2.25 + 0.35 * (r.rain_range - d) : 0.78;
                if (self.hp <= r.zap_damage) rain += 2.7;
                if (comp >= 0 && components[index(e, at)] != comp) rain += 1.5;
                if (self.root > 2 || self.move_cd > r.decision_ticks) rain += 1.25;
                v += rain;
            }
            if (energy < r.cost[BOLT] || q.cd > 2) v *= 0.77;
            threat = std::max(threat, v);
            total += v;
        }
        return 0.71 * threat + 0.29 * total;
    }

    double freeze_pressure(Pos a, const Player& self) const {
        if (!strategy.counterplay || !weather_guard) return 0.0;
        const Rules& r = e.R;
        const int ext = self.wet > 1 || e.is_water(a.x, a.y) ? 1 : 0;
        double frozen = 0, strike = 0, flame = 0;
        int locking = -1, shoot = -1;
        double second = 0;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == self.team || q.stun > 3) continue;
            const int d = distance(a, where(q));
            const double ready = q.cd <= 3 ? 1.0 : 0.59;
            if (d <= r.range[ICE] + ext && q.energy(ICE) > 0) {
                double lock = ready * (d < r.range[ICE] + ext ? 1.0 : 0.76);
                if (q.energy(ICE) >= 3 || (sources[index(e, where(q))] & (1 << ICE))) lock += 0.23;
                if (lock > frozen) { frozen = lock; locking = q.seat; }
            }
            if (d <= r.range[BOLT] && (q.energy(BOLT) >= r.cost[BOLT] || (sources[index(e, where(q))] & (1 << BOLT)))) {
                const double hit = ready * (q.energy(BOLT) >= r.cost[BOLT] ? 1.0 : 0.60);
                if (hit > strike) {
                    second = strike;
                    strike = hit;
                    shoot = q.seat;
                } else second = std::max(second, hit);
            }
            if (d <= r.range[FIRE] && q.energy(FIRE) >= r.cost[FIRE]) flame = std::max(flame, 0.52 * ready);
        }
        if (frozen <= 0) return 0;
        if (shoot == locking) strike = std::max(0.52 * strike, second);
        double v = frozen * (0.50 + 4.65 * strike + 2.45 * flame);
        if (self.hp < 60) v *= 1.29;
        if (self.hp < 32) v += 2.7 * frozen * strike;
        return v;
    }

    double position_threat(Pos a, const Player& self) const {
        double highest = 0, extra = 0;
        if (strategy.combinations && self.hp <= 28) {
            double chain = 0;
            for (const Player& p : e.players) {
                if (!p.alive || p.team == self.team || p.energy(BOLT) < e.R.chain_cost || p.stun > 3 || p.cd > 4) continue;
                int hit = 0;
                if (distance(a, where(p)) <= e.R.chain_range) {
                    hit = e.R.chain_damage;
                } else if (e.R.chain_hops > 0 && distance(a, where(p)) <= e.R.chain_range + e.R.chain_jump) {
                    for (const Player& q : e.players)
                        if (q.alive && q.seat != self.seat && q.team != p.team && distance(where(q), a) <= e.R.chain_jump &&
                            distance(where(q), where(p)) <= e.R.chain_range)
                            hit = std::max(hit, e.R.chain_damage * e.R.chain_decay / 100);
                }
                if (hit > 0) chain += hit >= self.hp ? 11.6 + 0.33 * hit : 0.23 * hit;
            }
            highest += chain;
            extra += chain;
        }
        for (const Player& p : e.players) {
            if (!p.alive || p.team == self.team || distance(a, where(p)) > 6) continue;
            Pos b = where(p);
            int d = distance(a, b);
            double threat = 0;
            if (d == 0) continue;
            if (p.energy(WIND) > 0) {
                int radius = e.R.gust_radius(std::min(e.R.gust_max, p.energy(WIND)));
                if (d <= radius) {
                    const double slam = push_value(e, self, a, sign(a.x - b.x), sign(a.y - b.y),
                                                   radius + 1 - d, e.R.gust_impact);
                    const bool fatal = (strategy.combinations || (strategy.counterplay && weather_guard)) &&
                                       slam >= self.hp && slam >= 22.0;
                    const double weight = fatal ? 0.34 : (strategy.combinations ? 0.21 : 0.19);
                    threat = std::max(threat, weight * slam + (fatal ? 4.5 : 0));
                }
            }
            const int line = axis(b, a, std::max(e.R.jet_range, e.R.flame_range));
            if (line >= 0 && beam_open(e, b, a, true)) {
                if (d <= e.R.jet_range && p.energy(WATER) >= e.R.jet_cost) {
                    double shove = push_value(e, self, a, DX[line], DY[line], e.R.jet_push, e.R.jet_impact, true);
                    const bool lethal = (strategy.combinations || (strategy.counterplay && weather_guard)) &&
                                        shove + e.R.jet_damage >= self.hp && shove >= 14.0;
                    threat = std::max(threat, 1.2 + (lethal ? 0.32 : 0.20) * shove + (lethal ? 4.0 : 0) +
                                                (p.charging ? 0.16 * e.R.spear_damage(p.charge) : 0));
                }
                if (d <= e.R.flame_range && p.energy(FIRE) >= e.R.flame_cost)
                    threat = std::max(threat, e.is_water(a.x, a.y) ? 2.8 : 5.2);
            }
            if (p.energy(WIND) >= e.R.cost[WIND] && d <= e.R.range[WIND] + e.R.tornado_radius && self.pit_safe <= 1) {
                for (int dir = 0; dir < 4; ++dir) {
                    Pos nb = step(a, dir);
                    if (inside(e, nb) && tile(e, nb).t == PIT) {
                        threat = std::max(threat, 4.7);
                        break;
                    }
                }
            }
            if (strategy.counterplay && p.charging && p.charge >= e.R.spear_min && d <= e.R.spear_range(p.charge) &&
                spear_open(e, b, a)) {
                const int hit_in = (d + e.R.spear_speed(p.charge) - 1) / e.R.spear_speed(p.charge);
                threat += (self.root > hit_in || self.move_cd > hit_in + 1 ? 0.28 : 0.14) * e.R.spear_damage(p.charge);
            }
            if (strategy.counterplay && self.wet > 1 && p.energy(ICE) > 0 && d <= e.R.range[ICE] &&
                p.energy(FIRE) >= e.R.cost[FIRE])
                threat += 0.90;
            if (e.is_water(a.x, a.y) && p.energy(BOLT) >= e.R.cost[BOLT] && d <= e.R.range[BOLT])
                threat += e.is_water(b.x, b.y) && components[index(e, a)] == components[index(e, b)] ? 0.55 : 2.85;
            if (d <= 2 && enemies > 1) threat += 1.1;
            threat *= p.cd <= 3 && p.stun <= 2 ? 1.0 : 0.70;
            highest = std::max(highest, threat);
            extra += threat;
        }
        double exposed_water = 0;
        const int i = index(e, a), comp = components[i];
        if (comp >= 0 && water_casters[comp] > 0) {
            const double slow_exit = std::clamp(off_water[i] - 4.0, 0.0, 17.0);
            const double wet_risk = weather_guard ? 2.6 + 0.45 * slow_exit : 2.0 + 0.27 * slow_exit;
            exposed_water += wet_risk * std::min(2, water_casters[comp]);
            if (self.root > 2 || self.stun > 2) exposed_water += 1.8;
        }
        return 0.81 * highest + 0.19 * extra + exposed_water + electric_pressure(a, self) + freeze_pressure(a, self);
    }

    void route() {
        from_me = paths(mine, false, false, true);
        from_orb = paths(orb, true, true, false);
        escape_routes();
        double best = -INF;
        const bool duel = e.R.team_count == 2 && e.R.team_size == 1;
        const bool long_opening = e.tick < e.R.orb_first && from_orb[mine] > 44.0 && from_orb[mine] < 105.0;
        const double urgency = (duel ? 0.138 : long_opening ? 0.126 : 0.075) +
                               0.125 * std::max(0.0, 1.0 - wait_orb / 62.0);
        const int tleft = e.R.max_ticks - e.tick;
        for (int i = 0; i < size; ++i) {
            if (from_me[i] >= INF || (i != mine && occupant[i] >= 0)) continue;
            const Pos at = coords(e, i);
            const Cell& c = e.cells[i];
            const double travel = from_me[i];
            if (c.t == MAGMA && i != mine) continue;
            if (ring_at(e, at) - e.tick <= travel + 1 && i != mine) continue;
            const double orb_dist = std::min(from_orb[i], 125.0);
            double value = -urgency * orb_dist - 0.104 * travel;
            value -= 0.89 * ring_pressure(at, e.tick + travel);
            if (me.burning > 0) {
                double douse = std::min(double(me.burning), travel * 0.72 + water_distance(at));
                const double burn_weight = me.hp <= me.burning + 25 ? 0.71 : 0.48;
                value -= burn_weight * douse;
            }
            value -= e.is_water(c) ? 1.25 : 0.0;
            value += 0.45 * std::min(3, exits[i]);
            value -= c.burn > 0 ? std::max(1.0, 5.5 - 0.22 * travel) : 0;
            value -= c.t == MAGMA ? 33.0 : 0.0;
            value -= 0.35 * std::max(0.0, 29 + travel - (ring_at(e, at) - e.tick));
            const double near_orb = std::max(0.0, 1.0 - (std::max(0.0, wait_orb - 3.0) + orb_dist) / 34.0);
            value += (e.orb_here ? 12 : 7.5) * near_orb * near_orb;
            if (i == orb && wait_orb <= 12) value += 3.0;

            for (int el = 0; el < EL_COUNT; ++el)
                if (sources[i] & (1 << el)) {
                    const double v = draw_value(el, 8);
                    supply[i] = std::max(supply[i], v);
                }
            const double economy = wait_orb < 18 ? 0.39 : duel ? 0.72 : 0.81;
            value += economy * supply[i];
            const double threat = position_threat(at, me);
            value -= (me.hp < 45 ? 0.92 : 0.58) * threat;

            double fight = 0;
            for (const Player& p : e.players) {
                if (!p.alive || p.team == me.team) continue;
                int d = distance(at, where(p));
                if (d == 0) continue;
                const bool ready = me.energy(FIRE) >= e.R.cost[FIRE] || me.energy(WIND) >= e.R.cost[WIND] ||
                                   me.energy(BOLT) >= e.R.chain_cost || me.charge >= e.R.spear_min;
                const bool lightning_ready = strategy.counterplay && weather_guard && me.energy(BOLT) >= e.R.cost[BOLT] &&
                                             (me.energy(WATER) >= e.R.rain_cost || e.is_water(p.x, p.y));
                const double ideal = lightning_ready ? 5.7 :
                                     strategy.counterplay && weather_guard && me.energy(FIRE) >= e.R.cost[FIRE] ? 4.1 : 3.2;
                double v = ready || lightning_ready ? std::max(0.0, 5.0 - std::abs(d - ideal)) * 0.46 :
                                                       0.08 * std::max(0, 6 - d);
                const int line = axis(at, where(p), e.R.jet_range);
                if (line >= 0 && beam_open(e, at, where(p), true)) {
                    if (me.energy(WATER) >= e.R.jet_cost) {
                        double shove = push_value(e, p, where(p), DX[line], DY[line], e.R.jet_push, e.R.jet_impact, true);
                        v += 0.065 * shove + 0.7;
                    }
                    if (d <= e.R.flame_range && me.energy(FIRE) >= e.R.flame_cost) v += 1.3;
                }
                const int wind = std::min(e.R.gust_max, me.energy(WIND));
                if (strategy.combinations && wind >= 3 && d <= e.R.gust_radius(wind) && p.root <= 2) {
                    const double shove = push_value(e, p, where(p), sign(p.x - at.x), sign(p.y - at.y),
                                                   e.R.gust_radius(wind) + 1 - d, e.R.gust_impact);
                    v += std::max(0.0, shove - 10.0) * (p.hp <= shove ? 0.10 : 0.048);
                }
                if (p.hp <= 48 && ready) v += std::max(0.0, 6.5 - d * 0.66) * (enemies == 1 ? 0.60 : 0.90);
                if (d == 1 && !ready) v -= 2.0;
                fight = std::max(fight, v);
            }
            value += fight * (wait_orb < 16 ? 0.75 : 1.0);
            if (tleft < 30 && hp_lead > 0) value -= fight * 1.30;
            if (i == mine) value += 0.12;
            if (value > best) {
                best = value;
                goal = i;
            }
        }
        if (goal < 0) goal = mine;
        to_goal = paths(goal, true, false, false);
    }

    double progress(Pos at) const {
        int i = index(e, at);
        if (to_goal[mine] >= INF || to_goal[i] >= INF) return 0;
        return std::clamp((to_goal[mine] - to_goal[i]) / 4.0, -4.5, 5.5);
    }
};

class WaterField {
public:
    explicit WaterField(const Engine& e) : e(e), count(static_cast<int>(e.cells.size())), component(count, -1) {
        std::vector<int> queue;
        queue.reserve(count);
        for (int i = 0; i < count; ++i) {
            if (component[i] >= 0 || !e.is_water(e.cells[i])) continue;
            queue.assign(1, i);
            component[i] = i;
            for (size_t j = 0; j < queue.size(); ++j) {
                Pos at = coords(e, queue[j]);
                for (int d = 0; d < 4; ++d) {
                    Pos nb = step(at, d);
                    if (!inside(e, nb)) continue;
                    int k = index(e, nb);
                    if (component[k] >= 0 || !e.is_water(e.cells[k])) continue;
                    component[k] = i;
                    queue.push_back(k);
                }
            }
        }
    }

    struct Patch {
        std::array<int, 128> keys{}, parent{};
        int used = 0;

        int locate(int key) const {
            for (int i = 0; i < used; ++i)
                if (keys[i] == key) return i;
            return -1;
        }
        int add(int key) {
            int i = locate(key);
            if (i >= 0) return i;
            keys[used] = key;
            parent[used] = used;
            return used++;
        }
        int root(int i) const {
            while (parent[i] != i) i = parent[i];
            return i;
        }
        void merge(int a, int b) {
            int first = add(a), second = add(b);
            parent[root(second)] = root(first);
        }
        int group(int key) const {
            const int i = locate(key);
            return i < 0 ? -1 : root(i);
        }
    };

    const Engine& e;
    const int count;
    std::vector<int> component;

    int key(int i) const { return component[i] >= 0 ? component[i] : count + i; }
    int key(Pos p) const { return key(index(e, p)); }

    bool rainable(Pos p) const {
        if (!inside(e, p)) return false;
        const Cell& c = tile(e, p);
        return (e.is_water(c) || Engine::icy_ground(c.t)) && c.ice == 0 && c.wall == 0;
    }

    Patch patch(Pos center, int radius) const {
        Patch p;
        if (radius > 2) return p;
        for (int y = center.y - radius; y <= center.y + radius; ++y)
            for (int x = center.x - radius; x <= center.x + radius; ++x) {
                Pos at{x, y};
                if (!rainable(at)) continue;
                const int k = key(at);
                p.add(k);
                for (int d = 0; d < 4; ++d) {
                    Pos nb = step(at, d);
                    if (!inside(e, nb)) continue;
                    if (component[index(e, nb)] >= 0 || (distance(center, nb) <= radius && rainable(nb)))
                        p.merge(k, key(nb));
                }
            }
        return p;
    }
};

int rain_energy_at(const Engine& e, const Player& p, int eta) {
    const int en = p.energy(WATER);
    if (en >= e.R.rain_cost || eta <= 0) return en;
    if (!e.source_near(WATER, p.x, p.y)) return en;
    const int bonus = std::max(0, eta - (p.chan_el == WATER ? 0 : 1));
    return std::min(e.R.energy_cap, en + bonus * e.R.draw_per_tick);
}

int rain_reach(const Engine& e, const Player& p, int eta) {
    const int interval = e.R.decision_ticks;
    const int first = std::max({0, p.move_cd - 1, p.stun - 1, p.root - 1});
    const int last = eta - interval;
    if (last < first) return e.R.rain_range;
    return e.R.rain_range + 1 + (last - first) / std::max(e.R.move_ticks, interval);
}

std::vector<double> rain_lightning_area(const Engine& initial, const WaterField& field, const Shot& s, int eta, int team) {
    const Engine& future = field.e;
    const Pos land{s.x, s.y};
    const int goal = field.key(land);
    std::vector<double> connected(static_cast<size_t>(2 * field.count));
    if (!field.rainable(land)) return connected;
    struct Caster { Pos pos; int range; double confidence; };
    std::vector<Caster> helpers;
    for (const Player& p : initial.players) {
        if (!p.alive || p.team == team || p.cd > eta + 1 || p.stun > eta + 1 ||
            rain_energy_at(initial, p, eta) < initial.R.rain_cost) continue;
        const bool owner = p.seat == s.owner;
        if (!owner && (p.energy(WATER) < initial.R.rain_cost || distance(where(p), land) > initial.R.rain_range + 3)) continue;
        double confidence = owner ? (p.energy(WATER) >= initial.R.rain_cost ? 0.94 : 0.85) :
                                    (initial.R.team_count >= 6 ? 0.30 : 0.49);
        helpers.push_back({where(p), rain_reach(initial, p, eta), confidence});
    }
    if (helpers.empty()) return connected;
    const int radius = initial.R.rain_radius;
    const bool wet = field.component[index(future, land)] >= 0;
    int x0 = wet ? 0 : std::max(0, land.x - radius);
    int x1 = wet ? future.w - 1 : std::min(future.w - 1, land.x + radius);
    int y0 = wet ? 0 : std::max(0, land.y - radius);
    int y1 = wet ? future.h - 1 : std::min(future.h - 1, land.y + radius);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            Pos center{x, y};
            bool any = false;
            for (const Caster& p : helpers)
                if (distance(p.pos, center) <= p.range) { any = true; break; }
            if (!any) continue;
            const auto patch = field.patch(center, radius);
            int k = patch.group(goal);
            if (k < 0) continue;
            double weight = 0;
            for (const Caster& p : helpers) {
                const int d = distance(p.pos, center);
                if (d > p.range) continue;
                const bool multiple = initial.R.team_count > 2 || initial.R.team_size > 1;
                const double self_zap = multiple && patch.group(field.key(p.pos)) == k ? (eta <= 2 ? 0.28 : 0.60) : 1.0;
                weight = std::max(weight, p.confidence * self_zap * (d <= initial.R.rain_range ? 1.0 : 0.72));
            }
            for (int i = 0; i < patch.used; ++i)
                if (patch.root(i) == k)
                    connected[patch.keys[i]] = std::max(connected[patch.keys[i]], weight);
        }
    return connected;
}

class EscapePlan {
public:
    explicit EscapePlan(const Board& board) : b(board), e(b.e), me(b.me), pulse(e.R.decision_ticks) {
        const Pos at = where(me);
        bool exposed = b.ring_pressure(at, e.tick + 9) > 2.0 || e.burning(tile(e, at)) || me.burning > 0;
        for (const Shot& s : e.shots)
            if (distance(at, {s.x, s.y}) <= 4 ||
                (s.skill == SK_STRIKE && (e.is_water(at.x, at.y) || (b.weather_guard && e.is_water(s.x, s.y)))) ||
                (s.skill == SK_SPEAR && distance(at, {s.x0, s.y0}) + distance(at, {s.x, s.y}) <= s.len() + 4))
                exposed = true;
        for (const Tornado& t : e.tornadoes)
            if (distance(at, {t.x, t.y}) <= e.R.tornado_radius + 4) exposed = true;
        if (!exposed || pulse > 4) return;

        horizon = pulse * (12 / pulse);
        cooldowns = 1 + std::max(e.R.move_ticks, e.R.water_move_ticks);
        if (cooldowns > 14 || b.size > 2000) return;
        width = 2 * (horizon / std::max(1, e.R.move_ticks) + 2) + 1;
        west = std::max(0, me.x - width / 2);
        east = std::min(e.w - 1, me.x + width / 2);
        north = std::max(0, me.y - width / 2);
        south = std::min(e.h - 1, me.y + width / 2);
        width = east - west + 1;
        area = width * (south - north + 1);

        std::vector<std::vector<double>> risk(horizon, std::vector<double>(area));
        std::vector<std::vector<int>> speed(horizon, std::vector<int>(area));
        Engine future = e;
        std::vector<Value> empty(e.players.size(), player::idle()), effective;
        for (int eta = 0; eta < horizon; ++eta) {
            for (int i = 0; i < area; ++i) {
                Pos p = cell(i);
                if (passable(future, p) && (eta >= pulse || b.occupant[index(e, p)] < 0 || p == at))
                    speed[eta][i] = future.is_water(p.x, p.y) ? e.R.water_move_ticks : e.R.move_ticks;
            }
            std::vector<Shot> landing;
            for (const Shot& s : future.shots)
                if (s.t1 == future.tick && s.skill != SK_SPEAR) landing.push_back(s);
            const auto tornadoes = future.tornadoes;
            future.events.clear();
            future.tick_once(eta % pulse == 0 ? &empty : nullptr, &effective);

            for (int i = 0; i < area; ++i) {
                Pos p = cell(i);
                const Cell& c = tile(future, p);
                if (c.t == MAGMA) risk[eta][i] += e.R.ring_dpt;
                else if (c.burn > 0) risk[eta][i] += e.R.fire_dpt;
                if (me.burning > eta && future.is_water(c)) risk[eta][i] -= 0.39;
            }
            auto add_risk = [&](Pos p, double damage) {
                int i = cell_id(p);
                if (i >= 0) risk[eta][i] += damage;
            };
            for (const Shot& s : landing) {
                const Pos p{s.x, s.y};
                if (s.skill == SK_STRIKE) {
                    const WaterField field(future);
                    const int component = field.component[index(e, p)];
                    const auto rain = b.weather_guard && e.players[s.owner].team != me.team ?
                                      rain_lightning_area(e, field, s, eta, me.team) : std::vector<double>();
                    for (int i = 0; i < area; ++i) {
                        const Pos target = cell(i);
                        const int j = index(e, target);
                        double danger = target == p ? e.R.strike_damage + 2.8 : 0;
                        if (component >= 0 && field.component[j] == component) danger = e.R.zap_damage + 3.0;
                        if (!rain.empty() && rain[field.key(j)] > 0) {
                            danger = std::max(danger, rain[field.key(j)] * (e.R.zap_damage + 3.0));
                            if (distance(target, at) <= 3) rain_warning = true;
                        }
                        risk[eta][i] += danger;
                    }
                } else if (s.skill == SK_FIREBALL) {
                    add_risk(p, e.R.fire_hit_damage + (me.wet <= eta && !future.is_water(p.x, p.y) ? 6.5 : 0));
                } else if (s.skill == SK_ICEBALL) {
                    add_risk(p, e.R.ice_ball_damage + 3.5);
                    for (int d = 0; d < 4; ++d) add_risk(step(p, d), 2.1);
                }
            }
            for (const Shot& s : e.shots) {
                if (s.skill != SK_SPEAR || s.owner == me.seat || s.t0 >= e.tick + eta) continue;
                int first = s.pos + 1 + std::max(0, eta - std::max(0, s.t0 + 1 - e.tick)) * s.speed;
                for (int j = first; j < first + s.speed && j <= s.len(); ++j) {
                    auto xy = s.at(j);
                    if (e.stops_beam(xy.first, xy.second)) break;
                    add_risk({xy.first, xy.second}, 0.76 * s.dmg);
                }
            }
            for (const Tornado& t : tornadoes) {
                if (t.next_move != e.tick + eta || t.end <= t.next_move) continue;
                const Pos before{t.x, t.y};
                const Pos moved = t.next_move > t.t0 ? tornado_step(future, before, t.heading) : before;
                if (distance(moved, at) > e.R.tornado_radius + width / 2 + 1) continue;
                const Player& owner = e.players[t.owner];
                const bool can_steer = owner.alive && owner.team != me.team && owner.energy(WIND) >= e.R.steer_cost;
                for (int i = 0; i < area; ++i) {
                    const Pos p = cell(i);
                    if (distance(p, before) > e.R.tornado_radius + 1) continue;
                    double contact = tornado_contact(future, t, me, p, moved, t.heading, eta);
                    if (can_steer && t.next_move > t.t0)
                        for (int d = 0; d < 4; ++d) {
                            const Pos alternative = tornado_step(future, before, d);
                            contact = std::max(contact, 0.34 * tornado_contact(future, t, me, p, alternative, d, eta));
                        }
                    risk[eta][i] += contact;
                }
            }
            for (const Value& ev : future.events)
                if (ev.get_string("type") == "collapse") {
                    const Value* cells = ev.find("cells");
                    if (!cells) continue;
                    for (const Value& xy : cells->arr_val) {
                        if (xy.arr_val.size() != 2) continue;
                        add_risk({static_cast<int>(xy.arr_val[0].num_val), static_cast<int>(xy.arr_val[1].num_val)},
                                 e.R.collapse_damage + e.R.collapse_stun);
                    }
                }
        }

        const int decisions = horizon / pulse;
        states.assign(decisions * area * cooldowns, Node{});
        std::vector<double> tail(area * cooldowns);
        for (int i = 0; i < area; ++i) {
            const Pos at_end = cell(i);
            const Cell& c = tile(future, at_end);
            double closing = c.t == MAGMA ? 8.0 : c.burn > 0 ? 2.8 : 0.0;
            closing += 0.17 * b.ring_pressure(at_end, e.tick + horizon);
            closing -= 0.18 * b.progress(at_end);
            for (int wait = 0; wait < cooldowns; ++wait) tail[i * cooldowns + wait] = closing;
        }
        for (int t = decisions - 1; t >= 0; --t) {
            const int tick = t * pulse;
            const int root = std::max(0, me.root - 1 - tick);
            const bool stunned = me.stun - 1 - tick > 0;
            for (int i = 0; i < area; ++i)
                for (int wait = 0; wait < cooldowns; ++wait) {
                    double idle_harm = 0;
                    for (int k = 0; k < pulse; ++k) idle_harm += risk[tick + k][i];
                    int wait_next = std::max(0, wait - pulse);
                    Node v{idle_harm + tail[i * cooldowns + wait_next], -1};
                    int delay = std::max(wait, root);
                    if (t == 0 && i == cell_id(where(me)) && wait == std::max(0, me.move_cd - 1))
                        first_risk[0] = v.harm;
                    if (!stunned && delay < pulse) {
                        for (int d = 0; d < 4; ++d) {
                            const int dst = cell_id(step(cell(i), d));
                            if (dst < 0 || speed[tick + delay][dst] == 0) continue;
                            double cost = 0;
                            for (int k = 0; k < pulse; ++k) cost += risk[tick + k][k < delay ? i : dst];
                            wait_next = std::max(0, delay + speed[tick + delay][dst] - pulse);
                            cost += tail[dst * cooldowns + wait_next];
                            if (t == 0 && i == cell_id(where(me)) && wait == std::max(0, me.move_cd - 1))
                                first_risk[d + 1] = cost;
                            if (cost < v.harm) v = {cost, d};
                        }
                    }
                    states[(t * area + i) * cooldowns + wait] = v;
                }
            for (int i = 0; i < area * cooldowns; ++i) tail[i] = states[t * area * cooldowns + i].harm;
        }
        floor = *std::min_element(first_risk.begin(), first_risk.end());
        enabled = floor < INF / 2 && first_risk[0] < INF / 2;
        if (rain_warning && enabled && me.root <= pulse && me.stun <= 1) {
            const int i = cell_id(where(me));
            double waiting = 0.0;
            for (int k = 0; k < horizon; ++k) waiting = std::max(waiting, risk[k][i]);
            const double move = *std::min_element(first_risk.begin() + 1, first_risk.end());
            hasty_cast_penalty = waiting >= 31.0 && move < std::min(first_risk[0] + 1, me.hp - 6.0) ?
                                 (me.hp <= 55 ? 11.5 : 6.0) : 0.0;
        }
    }

    bool active() const { return enabled; }

    double penalty(Action a) const {
        if (!active()) return 0;
        const double cost = first_risk[a.skill == MOVE ? a.x + 1 : 0];
        if (cost >= INF / 2) return 0;
        const double diff = std::max(0.0, cost - floor);
        if (a.skill == SK_GUST || a.skill == SK_SHIELD || a.skill == SK_FREEZE ||
            a.skill == SK_RAIN || a.skill == SK_WATERBALL || a.skill == SK_STEER)
            return (rain_warning && a.skill != SK_FREEZE && a.skill != SK_SHIELD ? 0.49 : 0.10) * diff +
                   (rain_warning && a.skill != SK_FREEZE && a.skill != SK_SHIELD ? hasty_cast_penalty : 0.0);
        double out = (rain_warning ? 0.76 : 0.30) * diff + (a.skill != MOVE ? hasty_cast_penalty : 0.0);
        if (cost >= me.hp + 1 && floor + 7 < me.hp) out += 10.0;
        return out;
    }

    bool lightning(const Engine& sim) const {
        if (!rain_warning) return false;
        for (const Shot& s : sim.shots)
            if (s.skill == SK_STRIKE && sim.players[s.owner].team != me.team && s.t1 < e.tick + horizon) return true;
        return false;
    }

    int direction(const Engine& sim, const Player& p) const {
        if (!active() || sim.tick >= e.tick + horizon || !may_walk(sim, p)) return -1;
        if (std::abs(p.root - std::max(0, me.root - (sim.tick - e.tick))) > 2) return -1;
        const int i = cell_id(where(p));
        if (i < 0 || p.move_cd >= cooldowns) return -1;
        const int t = (sim.tick - e.tick) / pulse;
        return states[(t * area + i) * cooldowns + std::max(0, p.move_cd - 1)].direction;
    }

private:
    struct Node {
        double harm = 0.0;
        int direction = -1;
    };

    const Board& b;
    const Engine& e;
    const Player& me;
    int pulse, horizon = 0, cooldowns = 0;
    int west = 0, east = 0, north = 0, south = 0, width = 0, area = 0;
    bool enabled = false, rain_warning = false;
    double floor = 0, hasty_cast_penalty = 0;
    std::array<double, 5> first_risk{INF, INF, INF, INF, INF};
    std::vector<Node> states;

    Pos cell(int i) const { return {west + i % width, north + i / width}; }
    int cell_id(Pos p) const {
        if (p.x < west || p.x > east || p.y < north || p.y > south) return -1;
        return (p.y - north) * width + p.x - west;
    }
};

struct Sample {
    std::array<Pos, FORECAST + 1> pos{};
    double weight = 0;
};

Pos preferred_motion(const Engine& e, const Player& p, Pos from, const Trace& trace,
                     Pos focus, int style, int offset, bool react) {
    Pos best = from;
    const Pos og = center(e);
    const bool orb = e.orb_here || e.orb_next <= e.tick + offset + 26;
    double best_value = -INF;

    auto merit = [&](Pos at, int d) {
        double v = 0;
        if (react) {
            const int arrive = d < 0 ? 0 : std::max(0, std::max(p.move_cd, p.root) - 1);
            const int hold = d < 0 ? std::max(e.R.decision_ticks, arrive + 2) :
                                    (e.is_water(at.x, at.y) ? e.R.water_move_ticks : e.R.move_ticks);
            v -= local_hazard(e, p, at, offset + arrive, offset + arrive + hold - 1);
            if (d >= 0 && tile(e, at).t != MAGMA && open_neighbors(e, at) <= 1) v -= 0.75;
        } else {
            const Cell& c = tile(e, at);
            if (c.t == MAGMA) v -= 30;
            if (c.burn > 0) v -= 5.5;
            if (e.is_water(c)) v -= 1.35;
        }
        if (d < 0) {
            v += style == 0 ? 1.2 : -0.15;
            if (p.chan_el >= 0) v += 2.4;
            if (p.charging && p.charge < e.R.spear_max) v += 1.6;
        }
        if (style != 0) {
            const double center_weight = orb ? 0.94 : 0.43;
            v -= center_weight * manhattan(at, og);
            int dst = distance(at, focus);
            if (style == 1) v -= 0.66 * std::abs(dst - 2.5);
            else v -= 0.33 * std::abs(dst - 4.8);
            if (d >= 0) {
                v += (offset < 3 ? 1.8 : 1.1) * trace.heading[d];
                if (style == 3) v += 0.83 * trace.heading[(d + 1) % 4];
                if (e.is_water(at.x, at.y)) v -= 0.55;
            }
        }
        if (p.burning > 0 && e.is_water(at.x, at.y)) v += 2.7;
        return v;
    };
    best_value = merit(from, -1);
    for (int d = 0; d < 4; ++d) {
        Pos at = step(from, d);
        if (!passable(e, at) || e.player_at(at.x, at.y) >= 0) continue;
        double v = merit(at, d);
        if (v > best_value) {
            best_value = v;
            best = at;
        }
    }
    return best;
}

std::vector<std::array<Sample, 4>> forecast(const Board& b, const Memory& memory) {
    const Engine& e = b.e;
    std::vector<std::array<Sample, 4>> predictions(e.players.size());
    for (const Player& p : e.players) {
        if (!p.alive || p.team == b.me.team) continue;
        const Trace& tr = memory.traces[p.seat];
        const double hold = p.chan_el >= 0 || p.charging ? 0.62 :
                            std::clamp(0.63 - 0.48 * tr.motion + 0.02 * tr.still, 0.26, 0.66);
        for (int m = 0; m < 4; ++m) {
            Sample& sample = predictions[p.seat][m];
            sample.weight = m == 0 ? hold : (1 - hold) * (m == 1 ? 0.45 : m == 2 ? 0.34 : 0.21);
            Pos at = where(p);
            int end = std::max({0, p.move_cd - 1, p.stun - 1, p.root - 1});
            if (p.stun > 1) end = std::max(end, ((p.stun - 1 + e.R.decision_ticks - 1) / e.R.decision_ticks) * e.R.decision_ticks);
            sample.pos.fill(at);
            if (m == 0) continue;
            for (int tick = 0; tick <= FORECAST; ++tick) {
                if (tick >= end) {
                    Pos q = preferred_motion(e, p, at, tr, where(b.me), m, tick, false);
                    if (q != at) {
                        at = q;
                        const int wait = e.is_water(at.x, at.y) ? e.R.water_move_ticks : e.R.move_ticks;
                        end = tick + ((wait + e.R.decision_ticks - 1) / e.R.decision_ticks) * e.R.decision_ticks;
                    }
                }
                sample.pos[tick] = at;
            }
        }
    }
    return predictions;
}

double pinned_spear(const Engine& e, const Player& p) {
    if (p.charging || p.stun > 1 || p.energy(BOLT) < 2 * e.R.spear_cost) return 0;
    const Rules& r = e.R;
    const int top = std::min(r.spear_max, p.energy(BOLT) / r.spear_cost);
    const int cooldown = ((std::max(0, p.cd - 1) + r.decision_ticks - 1) / r.decision_ticks) * r.decision_ticks;
    double best = 0;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team || std::max(q.root, q.stun) < 4) continue;
        const int range = distance(where(p), where(q));
        if (range == 0 || range > r.spear_range(top) || !spear_open(e, where(p), where(q))) continue;
        if (e.is_water(p.x, p.y) && e.is_water(q.x, q.y) && range <= 4) continue;
        for (int power = r.spear_min; power <= top; ++power) {
            if (range > r.spear_range(power)) continue;
            const int cast = std::max(cooldown, ((power + r.decision_ticks - 1) / r.decision_ticks) * r.decision_ticks);
            const int flight = (range + r.spear_speed(power) - 1) / r.spear_speed(power);
            if (cast + flight + 1 >= std::max(q.root, q.stun)) continue;
            const double dmg = r.spear_damage(power);
            double merit = dmg - 1.0 * power + (q.hp <= dmg ? 18 : 0);
            if (q.energy(ICE) >= r.cost[ICE] || q.energy(WIND) >= power) merit *= 0.79;
            best = std::max(best, merit);
        }
    }
    return best;
}

struct Candidate {
    Action action;
    double prior = 0;
};

void add(std::vector<Candidate>& list, Action a, double prior = 0) {
    for (Candidate& c : list) {
        if (c.action == a) {
            c.prior = std::max(c.prior, prior);
            return;
        }
    }
    list.push_back({a, prior});
}

void add_best(std::vector<Candidate>& out, std::vector<Candidate>& list, int limit, double cutoff) {
    std::stable_sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) { return a.prior > b.prior; });
    for (int i = 0; i < std::min(limit, static_cast<int>(list.size())); ++i) {
        if (list[i].prior < cutoff) break;
        add(out, list[i].action, list[i].prior);
    }
    list.clear();
}

int flight_ticks(const Rules& r, int el, int d) {
    return std::max(1, (d + r.speed[el] - 1) / r.speed[el]);
}

double collapse_opportunity(const Engine& e, const Player& caster, Pos at, int damage, int eta) {
    const Cell& c = tile(e, at);
    if (c.t != TOWER || c.hp > damage + (c.burn > 0 ? eta * e.R.tower_burn : 0)) return 0;
    int d = Engine::face_towards(caster.x, caster.y, at.x, at.y);
    double out = 0;
    for (int k = 0; k < e.R.tower_fall; ++k) {
        at = step(at, d);
        if (e.stops_beam(at.x, at.y)) break;
        const int to = e.player_at(at.x, at.y);
        if (to < 0) continue;
        const Player& p = e.players[to];
        double w = p.stun > eta || p.root > eta ? 1.0 : 0.62;
        out += w * e.R.collapse_damage * (p.team == caster.team ? -1.35 : 1.0);
    }
    return out;
}

double urgency_of(const Player& p, double damage) {
    if (p.hp <= 0) return 0;
    if (damage >= p.hp) return damage * 0.75 + 38.0;
    return damage * (p.hp < 33 ? 1.46 : p.hp < 62 ? 1.19 : 1.0);
}

std::vector<Candidate> candidates(const Board& b, const std::vector<std::array<Sample, 4>>& predictions) {
    const Engine& e = b.e;
    const Rules& r = e.R;
    const Player& me = b.me;
    const Pos self = where(me);
    const int en_fire = me.energy(FIRE), en_water = me.energy(WATER), en_bolt = me.energy(BOLT);
    const int en_ice = me.energy(ICE), en_wind = me.energy(WIND);
    const bool ready = me.cd <= 1;
    const bool spear = ready && me.charging && me.charge >= r.spear_min;
    std::vector<Candidate> result{{{}, 0.0}}, aimed;
    if (may_walk(e, me)) {
        for (int d = 0; d < 4; ++d) {
            Pos at = step(self, d);
            if (!passable(e, at)) continue;
            if (e.player_at(at.x, at.y) >= 0 && me.move_cd <= 1 && me.root <= 1) continue;
            add(result, {MOVE, d}, 2.4 * b.progress(at) + (b.first[b.goal] == d ? 0.22 : 0));
        }
    }
    for (int el = 0; el < EL_COUNT; ++el) {
        if (!(b.sources[b.mine] & (1 << el)) || me.energy(el) >= r.energy_cap || me.chan_el == el) continue;
        if (b.draw_value(el, 8) > 0.6 || (me.nslots == 0 && el != ICE)) add(result, {DRAW, el}, b.draw_value(el, 6));
    }
    if (!me.charging && en_bolt >= r.spear_cost * r.spear_min && b.closest_enemy <= r.spear_range(r.spear_max) + 1) {
        const double combo = b.strategy.combinations ? pinned_spear(e, me) : 0.0;
        add(result, {CHARGE}, 2.1 + 0.27 * combo + (me.move_cd > r.decision_ticks ? 1.25 : 0));
    }

    for (const Tornado& t : e.tornadoes) {
        if (t.owner != me.seat || en_wind < r.steer_cost) continue;
        for (int d = 0; d < 4; ++d) {
            if (t.heading == d && t.end - e.tick > 13) continue;
            if (!passable(e, step({t.x, t.y}, d))) continue;
            add(result, {SK_STEER, d}, 1.1);
        }
    }
    if (!ready) return result;

    for (int d = 0; d < 4; ++d) {
        if (en_fire >= r.flame_cost) {
            double value = 0;
            Pos at = self;
            for (int k = 1; k <= r.flame_range; ++k) {
                at = step(at, d);
                if (!inside(e, at)) break;
                const Cell& c = tile(e, at);
                if (e.stops_beam(at.x, at.y)) {
                    if (c.t == TOWER && c.burn == 0 && b.closest_enemy < 6) value += 0.8;
                    break;
                }
                for (const Player& p : e.players) {
                    if (!p.alive || p.seat == me.seat) continue;
                    if (p.team == me.team) {
                        if (where(p) == at) value -= 12;
                        continue;
                    }
                    for (const Sample& s : predictions[p.seat])
                        if (s.pos[0] == at || s.pos[1] == at) {
                            double damage = e.is_water(c) ? 5.0 : (p.wet > 1 ? 12.0 : 20.0);
                            if (p.burning > 0) damage -= 6;
                            value += s.weight * urgency_of(p, damage);
                        }
                }
            }
            Pos first = step(self, d);
            if (b.strategy.counterplay && inside(e, first) && e.flammable(tile(e, first)) &&
                !(b.sources[b.mine] & (1 << FIRE)) &&
                en_fire <= r.cost[FIRE] + 1 && !e.burning(tile(e, self))) value += 2.5;
            if (value >= 0.4) add(result, {SK_FLAME, d}, value);
        }
        if (en_water >= r.jet_cost) {
            double value = 0;
            Pos at = self;
            const int volts = spear ? r.spear_damage(me.charge) : 0;
            std::vector<int> live_water;
            for (int k = 1; k <= r.jet_range; ++k) {
                at = step(at, d);
                if (!inside(e, at)) break;
                const Cell& c = tile(e, at);
                if (e.stops_beam(at.x, at.y)) {
                    value += collapse_opportunity(e, me, at, volts + r.jet_damage, 0);
                    break;
                }
                if (b.strategy.combinations && volts > 0 && (e.is_water(c) || (Engine::icy_ground(c.t) && c.ice == 0))) {
                    int component = b.components[index(e, at)];
                    if (component >= 0) live_water.push_back(component);
                    for (int i : b.next[index(e, at)])
                        if (i >= 0 && b.components[i] >= 0) live_water.push_back(b.components[i]);
                }
                bool blocked = false;
                for (const Player& p : e.players) {
                    if (!p.alive || p.seat == me.seat) continue;
                    if (p.team == me.team) {
                        if (where(p) == at) { blocked = true; value -= 12; }
                        continue;
                    }
                    for (const Sample& s : predictions[p.seat])
                        if (s.pos[0] == at) {
                            double push = push_value(e, p, at, DX[d], DY[d], r.jet_push, r.jet_impact, true);
                            value += s.weight * urgency_of(p, push + r.jet_damage + volts);
                        }
                }
                if (blocked) break;
                if (c.burn > 0 && k <= 2) value += b.progress(at) > 0 ? 1.8 : 0.35;
            }
            if (!live_water.empty()) {
                for (const Player& p : e.players) {
                    if (!p.alive) continue;
                    const int water = b.components[index(e, where(p))];
                    if (water < 0 || std::find(live_water.begin(), live_water.end(), water) == live_water.end()) continue;
                    if (p.team == me.team) value -= volts * 1.05;
                    else value += 0.76 * urgency_of(p, volts);
                }
            }
            if (value >= 0.7) add(result, {SK_JET, d}, value);
        }
        if (en_ice >= r.cost[ICE] && !e.shield_cells(me.x, me.y, d).empty()) {
            double value = 0;
            for (const Tornado& t : e.tornadoes)
                if (e.players[t.owner].team != me.team && distance(self, {t.x, t.y}) <= 4 &&
                    Engine::face_towards(me.x, me.y, t.x, t.y) == d) value += 5.5;
            for (const Player& p : e.players) {
                if (!p.alive || p.team == me.team) continue;
                if (axis(self, where(p), std::max(r.flame_range, r.jet_range)) == d && beam_open(e, self, where(p), false))
                    if (p.energy(WATER) >= r.jet_cost || p.energy(FIRE) >= r.flame_cost || p.charging) value += 3;
                const int dist = distance(self, where(p));
                if (b.strategy.counterplay && p.charging && p.charge >= r.spear_min && dist <= r.spear_range(p.charge) &&
                    spear_open(e, where(p), self)) {
                    const Pos front = step(self, d);
                    if (manhattan(where(p), front) < manhattan(where(p), self)) value += 6.0;
                }
            }
            for (const Shot& s : e.shots)
                if (s.skill == SK_SPEAR && s.owner != me.seat &&
                    Engine::face_towards(me.x, me.y, s.x0, s.y0) == d && distance(self, {s.x, s.y}) <= 2)
                    value += 6;
            if (value > 0) add(result, {SK_SHIELD, d}, value);
        }
    }

    for (int power = 1; power <= std::min(r.gust_max, en_wind); ++power) {
        const int radius = r.gust_radius(power);
        double value = 0;
        for (const Player& p : e.players) {
            if (!p.alive || p.seat == me.seat) continue;
            if (p.team == me.team) {
                int dist = distance(self, where(p));
                if (dist <= radius) value -= 0.65 * push_value(e, p, where(p), sign(p.x - me.x), sign(p.y - me.y),
                                                               radius + 1 - dist, r.gust_impact);
                continue;
            }
            for (const Sample& s : predictions[p.seat]) {
                Pos at = s.pos[0];
                int dist = distance(self, at);
                if (dist > radius) continue;
                double push = push_value(e, p, at, sign(at.x - me.x), sign(at.y - me.y), radius + 1 - dist, r.gust_impact);
                value += s.weight * (urgency_of(p, push) + 1.3);
            }
        }
        for (const Shot& s : e.shots) {
            if (s.owner == me.seat || power < e.shot_weight(s)) continue;
            const auto xy = s.skill == SK_SPEAR ? s.at(s.pos) : e.ball_at(s, e.tick + 1);
            if (distance(self, {xy.first, xy.second}) <= radius && distance(self, {s.x, s.y}) <= 3) value += 9;
        }
        for (const Tornado& t : e.tornadoes)
            if (e.players[t.owner].team != me.team && distance(self, {t.x, t.y}) <= radius) value += 4.2 + 0.8 * power;
        if (value > 0.9 || (b.closest_enemy <= radius + r.jet_range && power == 2)) add(result, {SK_GUST, 0, 0, power}, value);
    }

    if (en_bolt >= r.chain_cost) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == me.team || distance(self, where(p)) > r.chain_range) continue;
            double v = urgency_of(p, r.chain_damage);
            for (const Player& q : e.players)
                if (q.alive && q.team != me.team && q.seat != p.seat && distance(where(p), where(q)) <= r.chain_jump)
                    v += 4.5;
            if (b.components[b.mine] >= 0 && b.components[b.mine] == b.components[index(e, where(p))]) v -= 10;
            add(result, {SK_CHAIN, p.seat}, v);
        }
    }

    const int max_freeze = std::min(en_ice, 6);
    auto for_aim = [&](int range, auto visit) {
        for (int y = std::max(0, me.y - range); y <= std::min(e.h - 1, me.y + range); ++y)
            for (int x = std::max(0, me.x - range); x <= std::min(e.w - 1, me.x + range); ++x) visit(Pos{x, y});
    };

    if (en_fire >= r.cost[FIRE] && b.closest_enemy <= r.range[FIRE] + 3) {
        for_aim(r.range[FIRE], [&](Pos at) {
            const int eta = std::min(FORECAST, flight_ticks(r, FIRE, distance(self, at)));
            double value = collapse_opportunity(e, me, at, r.fire_hit_damage + r.tower_burn, eta);
            for (const Player& p : e.players) {
                if (!p.alive) continue;
                if (p.team == me.team) {
                    int d = manhattan(where(p), at);
                    if (d <= 1) value -= p.seat == me.seat && d == 0 ? 28 : d == 0 ? 20 : 6;
                    continue;
                }
                for (const Sample& s : predictions[p.seat]) {
                    Pos pt = s.pos[eta];
                    int dist = manhattan(pt, at);
                    if (dist > 1) continue;
                    const Cell& c = tile(e, pt);
                    double damage = dist == 0 ? r.fire_hit_damage + (p.wet > eta || e.is_water(c) ? 0 : 9) : 0;
                    if (!e.is_water(c) && c.ice <= eta) damage += (p.root > eta + 3 ? 10 : 6);
                    value += s.weight * urgency_of(p, damage);
                }
            }
            if (distance(at, center(e)) <= 1 && b.wait_orb <= 24 && distance(self, center(e)) > 2)
                value += 0.9;
            if (value >= 1.8) aimed.push_back({Action::at(SK_FIREBALL, at), value});
        });
        add_best(result, aimed, 9, 1.8);
    }

    if (en_bolt >= r.cost[BOLT] && b.closest_enemy <= r.range[BOLT] + 4) {
        const int eta = std::min(FORECAST, r.bolt_delay);
        for_aim(r.range[BOLT], [&](Pos at) {
            const int i = index(e, at), water = b.components[i];
            double value = collapse_opportunity(e, me, at, r.strike_damage + r.tower_burn, eta);
            if (water >= 0 && water == b.components[b.mine]) value -= 25.0;
            if (self == at) value -= r.strike_damage;
            for (const Player& p : e.players) {
                if (!p.alive || p.seat == me.seat) continue;
                if (p.team == me.team) {
                    if (where(p) == at || (water >= 0 && water == b.components[index(e, where(p))])) value -= 23;
                    continue;
                }
                for (const Sample& s : predictions[p.seat]) {
                    Pos pt = s.pos[eta];
                    if (water >= 0 && water == b.components[index(e, pt)]) value += s.weight * urgency_of(p, r.zap_damage);
                    else if (at == pt) value += s.weight * urgency_of(p, r.strike_damage + (tile(e, at).t == GRASS ? 5 : 0));
                }
            }
            for (const Tornado& t : e.tornadoes)
                if (t.owner == me.seat && t.heading < 0 && Pos{t.x, t.y} == at &&
                    t.kind == TK_PLAIN && b.closest_enemy < 6) value += 3.8;
            if (tile(e, at).t == GRASS && value > 1.2) value += 0.6;
            if (value >= 2.2) aimed.push_back({Action::at(SK_STRIKE, at), value});
        });
        std::stable_sort(aimed.begin(), aimed.end(), [](const Candidate& a, const Candidate& c) { return a.prior > c.prior; });
        std::vector<int> comp_count(e.cells.size(), 0);
        int n = 0;
        for (const Candidate& c : aimed) {
            int comp = b.components[index(e, c.action.aim())];
            if (comp >= 0 && comp_count[comp]++ >= 2) continue;
            add(result, c.action, c.prior);
            if (++n >= 8) break;
        }
        aimed.clear();
    }

    if (en_wind >= r.cost[WIND] && b.closest_enemy <= r.range[WIND] + r.tornado_radius + 1) {
        for_aim(r.range[WIND], [&](Pos at) {
            if (!passable(e, at)) return;
            const Cell& c = tile(e, at);
            const bool hot = e.burning(c);
            const double dmg = hot ? r.tornado_fire_damage + 12.5 : r.tornado_damage + 1.7;
            double value = 0.0;
            if (distance(self, at) <= r.tornado_radius) value -= 5.0 + dmg;
            for (const Player& p : e.players) {
                if (!p.alive || p.seat == me.seat) continue;
                if (p.team == me.team) {
                    if (distance(where(p), at) <= r.tornado_radius) value -= 1.2 * dmg;
                    continue;
                }
                for (const Sample& s : predictions[p.seat]) {
                    const Pos pt = s.pos[0];
                    if (distance(pt, at) > r.tornado_radius) continue;
                    Tornado t;
                    t.x = at.x;
                    t.y = at.y;
                    Player proxy = p;
                    proxy.x = pt.x;
                    proxy.y = pt.y;
                    double push = 0;
                    if (proxy.root <= 1) {
                        const int dest = e.throw_target(t, proxy);
                        if (dest >= 0) {
                            const Cell& ground = e.cells[dest];
                            push = ground.t == PIT ? r.pit_damage + 7 : ground.t == MAGMA ? 26 :
                                   ground.burn > 0 ? 7 : 0;
                            if (b.strategy.combinations && ground.t != PIT)
                                push = std::max(push, lava_exposure(e, proxy, coords(e, dest)));
                        } else {
                            push = 2.5;
                        }
                    }
                    value += s.weight * urgency_of(p, dmg + push);
                }
            }
            if (value >= 1.8) aimed.push_back({Action::at(SK_TORNADO, at), value});
        });
        add_best(result, aimed, 10, 1.8);
    }

    if (en_ice > 0) {
        bool freeze_underfoot = tile(e, self).burn > 0 && !may_walk(e, me);
        for (const Shot& s : e.shots)
            if (b.weather_guard && s.skill == SK_STRIKE && e.players[s.owner].team != me.team && s.t1 - e.tick <= 4 &&
                Pos{s.x, s.y} != self && distance(self, {s.x, s.y}) <= 2 &&
                rain_energy_at(e, e.players[s.owner], s.t1 - e.tick) >= r.rain_cost) freeze_underfoot = true;
        if (b.components[b.mine] >= 0) {
            for (const Shot& s : e.shots)
                if (s.skill == SK_STRIKE && s.t1 - e.tick <= 4 && s.t1 >= e.tick && e.inside(s.x, s.y) &&
                    b.components[b.mine] == b.components[e.idx(s.x, s.y)] && (!b.strategy.counterplay || Pos{s.x, s.y} != self))
                    freeze_underfoot = true;
        }
        if (freeze_underfoot) add(result, Action::at(SK_FREEZE, self, 1), 2.3);
        for_aim(r.range[ICE], [&](Pos at) {
            if (at == self && !freeze_underfoot) return;
            const int water = b.components[index(e, at)];
            double value = 0, wide = 0;
            for (const Player& p : e.players) {
                if (!p.alive || p.team == me.team) continue;
                for (const Sample& s : predictions[p.seat]) {
                    Pos pt = s.pos[0];
                    const int dist = distance(pt, at);
                    double root = 2.7 + 0.42 * static_cast<double>(std::min(10, en_fire + en_bolt + en_wind));
                    if (p.root > 2) root *= 0.66;
                    if (b.strategy.combinations && en_bolt >= r.spear_cost * 4 && distance(self, pt) <= r.spear_range(4) &&
                        spear_open(e, self, pt))
                        root += 1.9;
                    if (pt == at || (p.wet > 1 && dist <= 1)) value += s.weight * root;
                    if (water >= 0 && dist <= 4 && water == b.components[index(e, pt)]) {
                        wide += s.weight * (dist > 1 ? root * 0.68 : 0.18 * root);
                        if (manhattan(pt, at) <= 1) value += s.weight * 0.20 * root;
                    }
                }
            }
            for (const Shot& s : e.shots) {
                if (s.skill == SK_WATERBALL) {
                    const auto xy = e.ball_at(s, e.tick);
                    if (distance(at, {xy.first, xy.second}) <= 1) {
                        if (distance(self, {s.x, s.y}) <= 1) value -= 3;
                        for (const Player& p : e.players)
                            if (p.alive && p.team != me.team && distance(where(p), {s.x, s.y}) <= 2) value += 7;
                    }
                }
                if (s.skill == SK_STRIKE && s.t1 - e.tick <= 4 && water >= 0 && distance(at, {s.x, s.y}) <= 1 &&
                    water == b.components[b.mine]) value += 14;
            }
            if (at != self && distance(at, self) <= 1 && me.wet > 1 && !freeze_underfoot) value -= 3.8;
            if (value >= 1.2) aimed.push_back({Action::at(SK_FREEZE, at, 1), value});
            if (max_freeze >= 2 && wide >= 2.3) aimed.push_back({Action::at(SK_FREEZE, at, max_freeze), value + wide - 1.0});
        });
        add_best(result, aimed, 7, 1.2);
    }

    if (spear) {
        const int range = r.spear_range(me.charge), speed = r.spear_speed(me.charge), damage = r.spear_damage(me.charge);
        for_aim(range, [&](Pos at) {
            if (at == self) return;
            Shot arrow;
            arrow.x0 = me.x;
            arrow.y0 = me.y;
            arrow.x = at.x;
            arrow.y = at.y;
            double value = 0;
            std::vector<double> hits(e.players.size(), 0);
            for (int k = 1; k <= arrow.len(); ++k) {
                const auto xy = arrow.at(k);
                const Pos cell{xy.first, xy.second};
                const int eta = std::min(FORECAST, (k + speed - 1) / speed);
                if (e.stops_beam(cell.x, cell.y)) {
                    value += collapse_opportunity(e, me, cell, damage, eta);
                    break;
                }
                int comp = b.components[index(e, cell)];
                bool friendly_block = false;
                for (const Player& p : e.players) {
                    if (!p.alive || p.seat == me.seat) continue;
                    if (p.team == me.team) {
                        if (where(p) == cell) friendly_block = true;
                        continue;
                    }
                    for (const Sample& s : predictions[p.seat]) {
                        Pos pt = s.pos[eta];
                        const bool zap = comp >= 0 && comp == b.components[index(e, pt)];
                        if (pt == cell || (k == arrow.len() && zap))
                            hits[p.seat] = std::min(1.0, hits[p.seat] + s.weight);
                    }
                }
                if (friendly_block) { value -= 27; break; }
            }
            for (const Player& p : e.players)
                if (hits[p.seat] > 0) value += hits[p.seat] * urgency_of(p, damage + (p.wet > 1 ? 3 : 0));
            if (b.components[b.mine] >= 0 && b.components[b.mine] == b.components[index(e, at)]) value -= 18;
            if (value >= 2.5) aimed.push_back({Action::at(SK_SPEAR, at), value - 0.025 * arrow.len()});
        });
        add_best(result, aimed, 10, 2.5);
    }

    if (en_water >= r.cost[WATER]) {
        if (me.burning > 0 || tile(e, self).burn > 0) {
            add(result, Action::at(SK_WATERBALL, self), 8.5);
            if (en_water >= r.rain_cost) add(result, Action::at(SK_RAIN, self), 9.0);
        }
        if (en_bolt >= r.cost[BOLT] && b.closest_enemy <= r.range[WATER] + 2) {
            for_aim(r.range[WATER], [&](Pos at) {
                if (distance(at, self) <= r.water_radius + 1 || !passable(e, at)) return;
                const int eta = std::min(FORECAST, flight_ticks(r, WATER, distance(self, at)));
                double value = 0;
                for (const Player& p : e.players) {
                    if (!p.alive || p.team == me.team || p.burning > 6) continue;
                    for (const Sample& s : predictions[p.seat]) {
                        Pos pt = s.pos[eta];
                        if (distance(at, pt) <= r.water_radius && !e.is_water(pt.x, pt.y)) value += s.weight * 3.8;
                    }
                }
                if (b.wait_orb <= 18 && at == center(e)) value += 1.3;
                if (value >= 2.8) aimed.push_back({Action::at(SK_WATERBALL, at), value});
            });
            add_best(result, aimed, 3, 2.8);
        }
    }
    return result;
}

struct Choice {
    Action a;
    double score = 0;
};

Choice fast_attack(const Engine& e, const Player& p, bool full, int focus = -1) {
    const Rules& r = e.R;
    if (p.stun > 1 || p.cd > 1) return {};
    const Pos self = where(p);
    const int en_fire = p.energy(FIRE), en_water = p.energy(WATER), en_bolt = p.energy(BOLT);
    const int en_wind = p.energy(WIND);
    Choice best;
    auto consider = [&](Action a, double v) {
        if (v > best.score) best = {a, v};
    };
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team || (focus >= 0 && q.seat != focus)) continue;
        const Pos at = where(q);
        const int dist = distance(self, at);
        if (dist > 11) continue;
        const Cell& c = tile(e, at);
        const int dir = axis(self, at, std::max(r.flame_range, r.jet_range));
        const double mobile = q.stun > 1 || q.root > 1 || q.move_cd > 1 ? 1.0 : 0.74;
        if (dir >= 0 && beam_open(e, self, at, false)) {
            if (dist <= r.flame_range && en_fire >= r.flame_cost) {
                double dmg = e.is_water(c) ? 4.0 : (q.wet > 1 ? 11.0 : q.burning > 0 ? 11.0 : 20.0);
                consider({SK_FLAME, dir}, mobile * urgency_of(q, dmg) - 1.0);
            }
            if (dist <= r.jet_range && en_water >= r.jet_cost && beam_open(e, self, at, true)) {
                double dmg = r.jet_damage + push_value(e, q, at, DX[dir], DY[dir], r.jet_push, r.jet_impact, true);
                if (p.charging && p.charge >= r.spear_min) dmg += r.spear_damage(p.charge) + 2.5;
                consider({SK_JET, dir}, mobile * urgency_of(q, dmg) - 1.6);
            }
        }
        if (en_bolt >= r.chain_cost && dist <= r.chain_range) {
            double dmg = urgency_of(q, r.chain_damage) + (q.wet > 1 ? 2 : 0);
            if (e.is_water(c) && e.is_water(self.x, self.y) && dist <= 4) dmg -= 15;
            for (const Player& v : e.players)
                if (v.alive && v.team != p.team && v.seat != q.seat && distance(at, where(v)) <= r.chain_jump)
                    dmg += 6.0;
            consider({SK_CHAIN, q.seat}, dmg - 4.0);
        }
        if (p.charging && p.charge >= r.spear_min && dist > 0 && dist <= r.spear_range(p.charge)) {
            if (spear_open(e, self, at)) {
                const int eta = (dist + r.spear_speed(p.charge) - 1) / r.spear_speed(p.charge);
                double aim = q.root > eta || q.stun > eta || q.move_cd > eta + 1 ? 1.0 :
                             q.charging || q.chan_el >= 0 ? 0.79 : std::max(0.27, 0.73 - 0.12 * eta);
                if (e.is_water(c) && e.is_water(self.x, self.y) && dist <= 4) aim *= 0.14;
                consider(Action::at(SK_SPEAR, at), aim * urgency_of(q, r.spear_damage(p.charge)) - 1.2);
            }
        }
        if (en_fire >= r.cost[FIRE] && dist <= r.range[FIRE] && (full || q.root > 2 || q.stun > 2 || q.chan_el >= 0)) {
            const int eta = flight_ticks(r, FIRE, dist);
            const bool anchored = std::max(q.stun, q.root) > eta + 1;
            const double dmg = e.is_water(c) || c.ice > eta ? r.fire_hit_damage : (q.wet > eta ? 17 : 26);
            double aim = anchored ? 1.0 : q.chan_el >= 0 || q.charging ? 0.59 : std::max(0.16, 0.55 - 0.045 * dist);
            consider(Action::at(SK_FIREBALL, at), aim * urgency_of(q, dmg) - 2.3);
        }
        if (en_bolt >= r.cost[BOLT] && dist <= r.range[BOLT] && (full || std::max(q.root, q.stun) > r.bolt_delay)) {
            double aim = std::max(q.root, q.stun) > r.bolt_delay + 1 ? 0.94 : q.chan_el >= 0 ? 0.39 : 0.16;
            int dmg = r.strike_damage;
            if (e.is_water(c)) {
                if (e.is_water(self.x, self.y)) aim *= 0.12;
                else {
                    aim = 0.53;
                    dmg = r.zap_damage;
                }
            }
            consider(Action::at(SK_STRIKE, at), aim * urgency_of(q, dmg) - 3.1);
        }

        if (en_wind >= r.cost[WIND] && dist <= r.range[WIND] + r.tornado_radius && (full || q.hp <= 53)) {
            for (int dy = -r.tornado_radius; dy <= r.tornado_radius; ++dy)
                for (int dx = -r.tornado_radius; dx <= r.tornado_radius; ++dx) {
                    const Pos spot{q.x + dx, q.y + dy};
                    if (distance(self, spot) <= r.tornado_radius || distance(self, spot) > r.range[WIND] || !passable(e, spot)) continue;
                    Tornado t;
                    t.x = spot.x;
                    t.y = spot.y;
                    int th = e.throw_target(t, q);
                    double hit = e.burning(tile(e, spot)) ? r.tornado_fire_damage + 10 : r.tornado_damage + 1;
                    if (th >= 0 && q.root <= 1) {
                        if (e.cells[th].t == PIT && q.pit_safe <= 1) hit += r.pit_damage;
                        hit += use_combinations(e.R) ? lava_exposure(e, q, coords(e, th)) :
                                                       e.cells[th].t == MAGMA ? 30.0 : 0.0;
                    }
                    if (std::abs(dx) + std::abs(dy) == 1) hit += 1.1;
                    consider(Action::at(SK_TORNADO, spot), mobile * urgency_of(q, hit) - 4.0);
                }
        }
    }

    const int max_gust = std::min(r.gust_max, en_wind);
    for (int power : {2, 3, 6, max_gust}) {
        if (power < 1 || power > max_gust) continue;
        const int rad = r.gust_radius(power);
        double value = -0.85 * power;
        for (const Player& q : e.players) {
            if (!q.alive || q.seat == p.seat || distance(self, where(q)) > rad ||
                (focus >= 0 && q.team != p.team && q.seat != focus)) continue;
            const int n = rad + 1 - distance(self, where(q));
            double dmg = push_value(e, q, where(q), sign(q.x - p.x), sign(q.y - p.y), n, r.gust_impact);
            if (q.team == p.team) value -= 1.1 * dmg;
            else value += urgency_of(q, dmg) + (q.charging ? 3.8 : 1.0);
        }
        for (const Tornado& t : e.tornadoes)
            if (e.players[t.owner].team != p.team && t.next_move <= e.tick + 2 && distance(self, {t.x, t.y}) <= rad)
                value += 6.0 + power;
        consider({SK_GUST, 0, 0, power}, value);
    }
    return best;
}

Choice steer_attack(const Engine& e, const Player& p) {
    if (p.energy(WIND) < e.R.steer_cost) return {};
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != p.seat || t.end <= e.tick + 1) continue;
        const Pos at{t.x, t.y};
        std::array<double, 4> merit{};
        bool opponents_near = false;
        for (const Player& q : e.players)
            if (q.alive && q.team != p.team && distance(at, where(q)) <= 6) opponents_near = true;
        if (!opponents_near) continue;
        for (int d = 0; d < 4; ++d) {
            Pos nb = tornado_step(e, at, d);
            if (nb == at) { merit[d] = -INF; continue; }
            Pos further = tornado_step(e, nb, d);
            for (const Player& q : e.players) {
                if (!q.alive || distance(at, where(q)) > 6) continue;
                const double hit = tornado_contact(e, t, q, where(q), nb, d, t.next_move - e.tick);
                const double future = tornado_contact(e, t, q, where(q), further, d, t.next_move - e.tick + e.R.tornado_move);
                if (q.team == p.team) merit[d] -= 1.2 * (hit + 0.40 * future);
                else {
                    merit[d] += 0.90 * urgency_of(q, hit) + 0.36 * future;
                    merit[d] += 0.65 * (distance(at, where(q)) - distance(further, where(q)));
                }
            }
        }
        const int best = static_cast<int>(std::max_element(merit.begin(), merit.end()) - merit.begin());
        if (merit[best] < 2.9 || (t.heading == best && t.end > e.tick + 8)) return {};
        if (t.heading >= 0 && merit[t.heading] + 1.8 >= merit[best] && t.end > e.tick + 10) return {};
        return {{SK_STEER, best}, merit[best]};
    }
    return {};
}

Choice defensive_cast(const Engine& e, const Player& p) {
    if (p.cd > 1 || p.stun > 1) return {};
    const Pos self = where(p);
    const int wind = std::min(e.R.gust_max, p.energy(WIND));
    Choice best;
    auto consider = [&](Action a, double v) {
        if (v > best.score) best = {a, v};
    };
    for (const Shot& s : e.shots) {
        const int eta = s.t1 - e.tick;
        if (s.skill == SK_FIREBALL && wind >= e.shot_weight(s) && eta >= 0 && eta <= e.R.decision_ticks + 1 &&
            manhattan(self, {s.x, s.y}) <= 1) {
            for (int power = e.shot_weight(s); power <= wind; ++power) {
                auto [x, y] = e.ball_at(s, e.tick + e.R.decision_ticks - 1);
                if (distance(self, {x, y}) > e.R.gust_radius(power)) continue;
                consider({SK_GUST, 0, 0, power}, (self == Pos{s.x, s.y} ? 20.0 : 7.0) - 0.7 * power);
                break;
            }
        }
        if (s.skill != SK_SPEAR || s.owner == p.seat) continue;
        bool on_ray = false;
        int progress = -1;
        for (int k = s.pos + 1; k <= std::min(s.len(), s.pos + s.speed * (e.R.decision_ticks + 1)); ++k) {
            auto [x, y] = s.at(k);
            if (e.stops_beam(x, y)) break;
            if (self == Pos{x, y}) { on_ray = true; progress = k; break; }
        }
        if (!on_ray) continue;
        if (wind >= e.shot_weight(s))
            for (int power = e.shot_weight(s); power <= wind; ++power) {
                auto [x, y] = s.at(s.pos);
                if (distance(self, {x, y}) > e.R.gust_radius(power)) continue;
                consider({SK_GUST, 0, 0, power}, s.dmg + 1.0 - 0.7 * power);
                break;
            }
        if (p.energy(ICE) >= e.R.cost[ICE])
            for (int d = 0; d < 4; ++d) {
                const auto wall = e.shield_cells(p.x, p.y, d);
                for (int k = s.pos + 1; k < progress; ++k) {
                    const auto xy = s.at(k);
                    if (std::find(wall.begin(), wall.end(), e.idx(xy.first, xy.second)) != wall.end())
                        consider({SK_SHIELD, d}, s.dmg - 2.5);
                }
            }
    }
    for (const Tornado& t : e.tornadoes) {
        const Pos at{t.x, t.y};
        if (t.owner == p.seat || t.next_move > e.tick + e.R.decision_ticks) continue;
        const Pos to = tornado_step(e, at, t.heading);
        const double hit = tornado_contact(e, t, p, self, to, t.heading, t.next_move - e.tick);
        if (hit < 7.5) continue;
        for (int power = 1; power <= wind; ++power) {
            const int rad = e.R.gust_radius(power), gap = distance(self, at);
            if (gap > rad) continue;
            const bool enemy = e.players[t.owner].team != p.team;
            if (gap >= 1 || (enemy && t.end - e.tick <= e.R.gust_cut * power)) {
                consider({SK_GUST, 0, 0, power}, 0.86 * hit + (enemy ? power : 0) - 0.8 * power);
                if (gap >= 1) break;
            }
        }
    }
    return best;
}

Choice locking_attack(const Engine& e, const Player& p) {
    if (p.stun > 1 || p.cd > 1 || p.energy(ICE) <= 0) return {};
    const Rules& r = e.R;
    Choice choice;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team || q.root >= r.root_ticks - 3 ||
            distance(where(p), where(q)) > r.range[ICE]) continue;
        const Cell& c = tile(e, where(q));
        if (c.t == MAGMA && q.wet <= 1) continue;
        double v = 2.0 + (q.wet > 1 ? 2.5 : 0.0);
        if (q.chan_el >= 0) v -= 1.0;
        if (q.hp <= 38) v += 2.2;
        for (const Shot& s : e.shots)
            if (s.t1 >= e.tick && s.t1 < e.tick + r.root_ticks - 1 && s.x == q.x && s.y == q.y &&
                (s.skill == SK_STRIKE || s.skill == SK_FIREBALL)) v += (s.skill == SK_STRIKE ? 18.0 : 6.0);
        for (const Player& ally : e.players) {
            if (!ally.alive || ally.seat == p.seat || ally.team == q.team || ally.stun > 2) continue;
            const int d = distance(where(ally), where(q));
            if (d <= r.range[BOLT] && ally.energy(BOLT) >= r.cost[BOLT]) v += 4.4;
            if (d <= r.range[FIRE] && ally.energy(FIRE) >= r.cost[FIRE]) v += 1.4;
        }
        if (ring_at(e, where(q)) - e.tick <= r.root_ticks - 2 && !e.burning(c)) v += 8.0;
        if (q.charging && q.charge >= r.spear_min) v -= 2.0;
        if (v > choice.score) choice = {Action::at(SK_FREEZE, where(q), 1), v};
    }
    return choice;
}

Action refill_near_enemy(const Engine& e, const Player& p, int reach) {
    if (reach > e.R.range[BOLT] + 1) return {};
    if (p.chan_el == BOLT && p.energy(BOLT) < e.R.chain_cost + 2) return {};
    if (p.energy(BOLT) < e.R.cost[BOLT] && !p.charging && e.source_near(BOLT, p.x, p.y))
        return {DRAW, BOLT};
    return {};
}

Pos nearest_enemy(const Engine& e, const Player& p) {
    Pos best = center(e);
    int merit = INT_MAX;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        const int value = 11 * distance(where(p), where(q)) + q.hp / 18;
        if (value < merit) { merit = value; best = where(q); }
    }
    return best;
}

Action move_to(Pos at, Pos to) {
    for (int d = 0; d < 4; ++d)
        if (step(at, d) == to) return {MOVE, d};
    return {};
}

Action rival_action(const Engine& e, const Player& p, const Trace& tr, int model, int elapsed,
                    bool counterplay, bool weather_guard) {
    if (!p.alive || p.stun > 1) return {};
    const Pos at = where(p);
    int style = model == 0 ? 0 : model == 1 ? 1 : 2;
    const bool mobile = may_walk(e, p);
    const int until = std::max(2, std::max(p.move_cd, p.root) - 1);
    const double danger = local_hazard(e, p, at, 0, until);
    Pos to = at;
    if (mobile) {
        const Pos focus = style == 0 ? at : nearest_enemy(e, p);
        to = preferred_motion(e, p, at, tr, focus, style, 0, true);
        if (model == 0 && danger < 3.0 && !(to == center(e) && e.orb_here)) to = at;
        if (model == 2 && elapsed == 0 && tr.motion < 0.27 && danger < 3.0 && p.chan_el >= 0) to = at;
    }
    if (mobile && to != at && danger >= 7.0) return move_to(at, to);
    if (model != 0) {
        if (counterplay && danger > 8.0) {
            Choice defense = defensive_cast(e, p);
            if (defense.score > 8.0) return defense.a;
        }
        Choice steer = steer_attack(e, p);
        if (model == 1) {
            Choice attack = fast_attack(e, p, elapsed == 0);
            if (counterplay && weather_guard) {
                const Choice root = locking_attack(e, p);
                if (root.score >= std::max(9.0, attack.score) && danger < 8.0) attack = root;
            }
            if (steer.score > std::max(4.0, attack.score)) return steer.a;
            if (attack.score >= (elapsed == 0 ? 7.8 : 10.0) && (danger < 9 || attack.score > danger * 1.55))
                return attack.a;
            if (counterplay && weather_guard && danger < 5.0) {
                const Action draw = refill_near_enemy(e, p, distance(at, nearest_enemy(e, p)));
                if (draw.skill == DRAW) return draw;
                if (p.chan_el == BOLT && p.energy(BOLT) < e.R.chain_cost + 2) return {};
            }
        } else {
            if (use_combinations(e.R)) {
                const Choice attack = fast_attack(e, p, elapsed == 0);
                const double decisive = p.chan_el >= 0 ? 26.0 : 20.0;
                if (attack.score >= decisive && (danger < 9 || attack.score > danger * 1.6)) return attack.a;
                if (p.chan_el >= 0 && danger < 5.0) return {};
            }
            if (steer.score > 7.5) return steer.a;
        }
    }
    if (to != at) return move_to(at, to);
    return {};
}

Action recover(const Engine& e, const Player& p, const Board& b, const EscapePlan& escape,
               int model, bool follow, bool& used) {
    if (!p.alive || p.stun > 1) return {};
    const Pos at = where(p);
    const int move_delay = std::max(0, std::max(p.move_cd, p.root) - 1);
    const double danger = local_hazard(e, p, at, 0, std::max(3, move_delay + 1));
    if (may_walk(e, p)) {
        double best = danger;
        int direction = -1;
        for (int d = 0; d < 4; ++d) {
            const Pos nb = step(at, d);
            if (!passable(e, nb) || e.player_at(nb.x, nb.y) >= 0) continue;
            int hold = (e.is_water(nb.x, nb.y) ? e.R.water_move_ticks : e.R.move_ticks);
            double v = local_hazard(e, p, nb, move_delay, move_delay + hold - 1);
            v += 0.68 * std::max(0, 2 - open_neighbors(e, nb));
            v -= 0.22 * (b.progress(nb) - b.progress(at));
            v += 0.72 * (b.ring_pressure(nb, e.tick + 6) - b.ring_pressure(at, e.tick + 6));
            if (p.burning > 0) {
                double move_water = b.water_distance(nb) - b.water_distance(at);
                v += 0.39 * std::clamp(move_water, -13.0, 13.0);
            }
            if (nb == center(e) && (e.orb_here || e.orb_next <= e.tick + 1)) v -= 14;
            if (v < best) { best = v; direction = d; }
        }
        const int planned = escape.direction(e, p);
        if (planned >= 0 && (danger > 4.0 || escape.lightning(e))) {
            const Pos nb = step(at, planned);
            if (passable(e, nb) && e.player_at(nb.x, nb.y) < 0) {
                const int to = move_delay + (e.is_water(nb.x, nb.y) ? e.R.water_move_ticks : e.R.move_ticks) - 1;
                if (local_hazard(e, p, nb, move_delay, to) <= best + (escape.lightning(e) ? 5.0 : 2.8))
                    return {MOVE, planned};
            }
        }
        if (direction >= 0) {
            const Pos nb = step(at, direction);
            const bool ring = b.ring_pressure(at, e.tick + 6) > 5.0 &&
                              (b.ring_pressure(nb, e.tick + 6) + 0.2 < b.ring_pressure(at, e.tick + 6) ||
                               b.progress(nb) - b.progress(at) > 0.5);
            if ((danger >= 3 && danger - best > 1.7) || best < -8.0 || ring ||
                (p.burning > 3 && danger - best > 1.0 && b.water_distance(nb) < b.water_distance(at)))
                return {MOVE, direction};
        }
    }
    if (b.strategy.combinations && follow && !used && danger <= 5.0 && pinned_spear(e, p) >= 10.0) return {CHARGE};
    if (b.strategy.counterplay && follow && !used && p.cd <= 1 && danger >= 8.0) {
        Choice defense = defensive_cast(e, p);
        if (defense.score > 9.0) {
            used = true;
            return defense.a;
        }
    }
    if (follow && !used && p.cd <= 1 && danger < 9.0) {
        Choice attack = fast_attack(e, p, false);
        Choice steer = b.strategy.counterplay ? steer_attack(e, p) : Choice{};
        if (steer.score > std::max(9.0, attack.score)) {
            used = true;
            return steer.a;
        }
        if (attack.score >= (model == 0 ? 14.0 : 12.0)) {
            used = true;
            return attack.a;
        }
    }
    return {};
}

Action large_match_action(Board& b) {
    const Engine& e = b.e;
    const Player& me = b.me;
    const Pos at = where(me);
    const int wait = std::max(0, std::max(me.move_cd, me.root) - 1);
    const double staying = local_hazard(e, me, at, 0, std::max(3, wait + 1));
    Action moving;
    double move_risk = staying;
    if (may_walk(e, me)) {
        const auto dist = b.paths(b.orb, true, true, false);
        double best = staying + 0.21 * std::min(95.0, dist[b.mine]);
        for (int d = 0; d < 4; ++d) {
            const Pos to = step(at, d);
            if (!passable(e, to) || e.player_at(to.x, to.y) >= 0) continue;
            const int speed = e.is_water(to.x, to.y) ? e.R.water_move_ticks : e.R.move_ticks;
            const double harm = local_hazard(e, me, to, wait, wait + speed - 1);
            const double score = harm + 0.21 * std::min(95.0, dist[index(e, to)]) -
                                 (to == center(e) && b.wait_orb <= 1 ? 18 : 0);
            if (score < best) {
                best = score;
                moving = {MOVE, d};
                move_risk = harm;
            }
        }
        if (moving.skill == MOVE && (staying - move_risk > 4 || (step(at, moving.x) == center(e) && b.wait_orb <= 1)))
            return moving;
    }

    int nearest = -1;
    double proximity = INF;
    for (const Player& p : e.players) {
        if (!p.alive || p.team == me.team) continue;
        const double cost = distance(at, where(p)) + p.hp / 65.0;
        if (cost < proximity) {
            proximity = cost;
            nearest = p.seat;
        }
    }
    const Choice defense = defensive_cast(e, me);
    if (defense.score > 8.5) return defense.a;
    const Choice attack = fast_attack(e, me, true, nearest);
    if (attack.score >= (b.wait_orb < 10 ? 11.0 : 7.5) && attack.score > staying) return attack.a;

    Choice refill;
    if (staying < 5.0 && b.wait_orb > 7 && ring_at(e, at) > e.tick + 18) {
        for (int el = 0; el < EL_COUNT; ++el) {
            if (!(b.sources[b.mine] & (1 << el)) || me.energy(el) >= e.R.energy_cap) continue;
            const double value = b.draw_value(el, 7);
            if (value > refill.score) refill = {{DRAW, el}, value};
        }
        if (refill.score > (moving.skill == MOVE ? 4.0 : 1.8)) {
            if (me.chan_el == refill.a.x) return {};
            return refill.a;
        }
    }
    return moving;
}

struct Outcome {
    double value = 0;
    double loss = 0;
};

struct Search {
    const Board& b;
    const Memory& memory;
    const EscapePlan& escape;
    const Engine& e;
    const Player& me;
    std::array<std::vector<Value>, 3> lead;
    int near = 0;
    double start_burn = 0, start_threat = 0, start_stock = 0;

    Search(const Board& board, const Memory& mem, const EscapePlan& safety)
        : b(board), memory(mem), escape(safety), e(b.e), me(b.me) {
        start_burn = b.strategic_burn(me);
        start_threat = b.position_threat(where(me), me);
        start_stock = b.stock(me);
        for (int model = 0; model < 3; ++model) {
            lead[model].assign(e.players.size(), player::idle());
            for (const Player& p : e.players) {
                if (!p.alive || p.seat == me.seat) continue;
                if (model == 0 && p.team == me.team) continue;
                lead[model][p.seat] = rival_action(e, p, memory.traces[p.seat], model, 0, b.strategy.counterplay, b.weather_guard).as_json();
            }
        }
        const int range = me.charging ? std::max(7, e.R.spear_range(me.charge)) : 7;
        for (const Player& p : e.players)
            if (p.alive && p.team != me.team && distance(where(me), where(p)) <= range) ++near;
        for (const Tornado& t : e.tornadoes)
            if (e.players[t.owner].team != me.team &&
                distance(where(me), {t.x, t.y}) <= e.R.tornado_radius + 4) ++near;
    }

    std::vector<Value> challenge(Action a) const {
        std::vector<Value> acts = lead[1];
        const Pos current = where(me);
        Pos projected = current;
        if (a.skill == MOVE && me.move_cd <= 1 && me.root <= 1) projected = step(current, a.x);
        Engine counter = e;
        Player& persona = counter.players[me.seat];
        persona.x = projected.x;
        persona.y = projected.y;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == me.team || q.stun > 1 || q.cd > 1 || distance(projected, where(q)) > 8) continue;
            Choice counterattack = fast_attack(counter, counter.players[q.seat], true, me.seat);
            if (counterattack.a.skill == SK_CHAIN && distance(current, where(q)) > e.R.chain_range) continue;
            double hurdle = b.enemies == 1 ? 6.6 : 12.0;
            if (projected != current) hurdle += 1.6;
            if (counterattack.score > hurdle) acts[q.seat] = counterattack.a.as_json();
        }
        return acts;
    }

    double renewal(const Engine& state, const Player& p) const {
        if (!p.alive || p.charging) return 0;
        double best = 0;
        for (int el = 0; el < EL_COUNT; ++el) {
            if (p.energy(el) >= state.R.energy_cap - 2) continue;
            int lasts = 0;
            for (int y = p.y - state.R.draw_reach; y <= p.y + state.R.draw_reach; ++y)
                for (int x = p.x - state.R.draw_reach; x <= p.x + state.R.draw_reach; ++x) {
                    if (!state.inside(x, y)) continue;
                    const Cell& c = state.cell(x, y);
                    int time = 0;
                    if (el == FIRE) time = c.t == BRAZIER || c.t == MAGMA ? 10 : c.burn;
                    if (el == WATER && state.is_water(c)) time = c.t == LAKE ? 10 : c.puddle;
                    if (el == BOLT && c.t == PYLON) time = 10;
                    if (el == ICE) time = c.t == CRYSTAL ? 10 : std::max(c.ice, c.wall);
                    if (el == WIND && c.t == VENT) time = 10;
                    lasts = std::max(lasts, time);
                }
            if (lasts < 3) continue;
            int en = p.energy(el);
            double gain = b.energy_bar(el, std::min(state.R.energy_cap, en + std::min(lasts - 2, 6))) - b.energy_bar(el, en);
            if (p.nslots >= state.R.slot_cap && p.find_slot(el) < 0) {
                const int last = p.nslots - 1;
                gain -= b.energy_bar(p.slot_el[last], p.slot_en[last]);
            }
            best = std::max(best, gain);
        }
        return best;
    }

    double health(int hp) const {
        return hp + 0.47 * std::min(hp, 46) + 0.5 * std::min(hp, 19);
    }

    Outcome simulate(Action action, int model, int horizon, bool follow) const {
        Engine sim = e;
        auto acts = model == 3 ? challenge(action) : lead[model];
        acts[me.seat] = action.as_json();
        int n = static_cast<int>(sim.players.size());
        int elapsed = 0;
        Pos first = where(me);
        int orb_gain = 0;
        bool used = false;
        while (elapsed < horizon && !sim.finished) {
            if (elapsed > 0) {
                std::fill(acts.begin(), acts.end(), player::idle());
                for (const Player& p : sim.players) {
                    if (!p.alive) continue;
                    if (p.seat == me.seat) {
                        if (elapsed < horizon - 1)
                            acts[p.seat] = recover(sim, p, b, escape, model,
                                                  follow && elapsed >= (b.strategy.combinations && action.skill == SK_FREEZE ? 2 : 4),
                                                  used).as_json();
                    } else if (p.team != me.team || model == 2) {
                        acts[p.seat] = rival_action(sim, p, memory.traces[p.seat], model == 3 ? 1 : model, elapsed, b.strategy.counterplay, b.weather_guard).as_json();
                    }
                }
            }
            const auto effective = sim.turn(acts);
            for (const Value& ev : sim.events)
                if (ev.get_string("type") == "orb_take") {
                    int collector = static_cast<int>(ev.get_int("seat", -1));
                    if (collector >= 0)
                        orb_gain += collector == me.seat ? 9 : sim.players[collector].team == me.team ? 4 : -5;
                }
            if (elapsed == 0) {
                if (effective[me.seat].find("rejected")) return {-1100.0, 200};
                first = where(sim.players[me.seat]);
            }
            elapsed = sim.tick - e.tick;
        }
        const Player& us = sim.players[me.seat];
        const double new_burn = b.strategic_burn(us);
        const double loss = health(me.hp) - health(us.hp) + 0.83 * (new_burn - start_burn);
        double score = -1.08 * loss + orb_gain;
        score += (e.tick > e.R.max_ticks - 36 ? 0.45 : 1.0) * (b.stock(us) - start_stock);
        if (!us.alive) {
            score -= (b.enemies == 1 ? 106 : 67.0) / std::sqrt(static_cast<double>(b.allies));
        } else {
            const Pos at = where(us);
            score += 1.40 * b.progress(first) + 0.55 * b.progress(at);
            if (b.strategy.counterplay) score += (near > 1 ? 0.20 : 0.37) * renewal(sim, us);
            const double baseline = b.ring_pressure(where(me), sim.tick);
            score += 0.45 * (baseline - b.ring_pressure(first, sim.tick));
            score += 0.55 * (baseline - b.ring_pressure(at, sim.tick));
            score += 0.64 * (start_threat - b.position_threat(at, us));
            score += 0.29 * (b.electric_pressure(where(me), me) - b.electric_pressure(first, us));
            score += 0.21 * (b.freeze_pressure(where(me), me) - b.freeze_pressure(first, us));
            if (b.wait_orb <= 24) score -= 0.55 * std::max(0, me.nslots - us.nslots);
            score -= 0.6 * std::max(0, us.stun - 1);
            score -= 0.45 * std::max(0, us.root - 1);
            if (action.skill == SK_FREEZE) {
                int new_root = std::max(0, us.root - std::max(0, me.root - elapsed));
                if (near > 0) score -= 0.84 * new_root;
            }
            if (us.wet > 0 && me.wet == 0 && near > 0) score -= 0.36;
            if (us.charging) {
                const int willingness = std::min(sim.R.spear_max, us.charge + us.energy(BOLT) / sim.R.spear_cost);
                if (willingness >= sim.R.spear_min && b.closest_enemy <= sim.R.spear_range(willingness) + 1)
                    score += 1.8 + 0.36 * us.charge - (us.energy(BOLT) < sim.R.spear_cost && us.charge < 4 ? 1.6 : 0.0);
            }
            if (!sim.finished) {
                const double hazard = local_hazard(sim, us, at, 0, std::max(2, std::max(us.move_cd, us.root) - 1));
                score -= 0.24 * std::max(0.0, hazard);
            }
        }

        for (const Player& before : e.players) {
            if (!before.alive || before.seat == me.seat) continue;
            const Player& after = sim.players[before.seat];
            if (before.team == me.team) {
                score -= 0.73 * (health(before.hp) - health(after.hp));
                if (!after.alive) score -= 32;
                continue;
            }
            int damage = sim.dmg_to[before.seat * n + me.seat] - e.dmg_to[before.seat * n + me.seat];
            const bool credit = after.last_enemy == me.seat && after.last_enemy_tick >= e.tick;
            damage = std::min(before.hp + (orb_gain < 0 ? e.R.orb_hp : 0), damage);
            const int actual = std::max(0, before.hp - after.hp);
            double value = (b.enemies == 1 ? 0.97 : 0.80) * damage;
            if (before.hp <= 58) value *= 1.13;
            if (credit && actual > damage) value += 0.42 * (actual - damage);
            if (after.alive) {
                if (after.burn_owner == me.seat)
                    value += 0.68 * (burn_status(sim, after) - (before.burn_owner == me.seat ? burn_status(e, before) : 0.0));
                if (credit) {
                    value += 0.70 * std::max(0, after.stun - 1);
                    if (after.hp <= 42) value += 0.10 * damage;
                }
                if (action.skill == SK_FREEZE) {
                    const int root = std::max(0, after.root - std::max(0, before.root - elapsed));
                    if (root > 0 && before.root < sim.R.root_ticks - 2) {
                        double combo = me.energy(FIRE) >= sim.R.cost[FIRE] || me.energy(WIND) >= sim.R.cost[WIND] ||
                                       me.energy(BOLT) >= sim.R.spear_cost * 3 ? 0.58 : 0.25;
                        value += combo * root;
                    }
                }
            } else {
                value += b.enemies == 1 ? 32.0 : 6.5;
            }
            score += value;
        }
        score += (b.enemies == 1 ? 59.0 : 51.5) * (us.kills - me.kills);
        if (sim.finished) {
            const auto ranks = sim.ranking();
            int place = static_cast<int>(std::find(ranks.begin(), ranks.end(), me.team) - ranks.begin());
            if (sim.end_reason == "time") score -= 82.0 * place / std::max(1, sim.R.team_count - 1);
            else if (b.strategy.counterplay && place == 0) score += b.enemies == 1 ? 39.0 : 12.0;
        }
        return {score, loss + (us.alive ? 0.0 : 52.0)};
    }
};

bool electric_alert(const Engine& e, const Player& me, Memory& memory) {
    if (e.R.team_count < 6) return true;
    const Rules& r = e.R;
    bool active = false;
    const Pos us = where(me);
    const bool wet = e.is_water(me.x, me.y);
    for (const Shot& s : e.shots) {
        if (s.skill != SK_STRIKE || s.owner == me.seat || e.players[s.owner].team == me.team || s.t1 < e.tick) continue;
        const Player& caster = e.players[s.owner];
        const int gap = distance(us, {s.x, s.y});
        const int eta = s.t1 - e.tick;
        if ((gap <= 4 || wet) && rain_energy_at(e, caster, eta) >= r.rain_cost) active = true;
    }
    for (const Player& q : e.players) {
        if (!q.alive || q.team == me.team || q.stun > 3) continue;
        const int d = distance(us, where(q));
        if (d > r.range[BOLT] + 1) continue;
        const bool rain_ready = q.energy(WATER) >= r.rain_cost;
        const bool bolt_ready = q.energy(BOLT) >= r.cost[BOLT] || e.source_near(BOLT, q.x, q.y);
        if (!bolt_ready) continue;
        if (rain_ready && ((wet && d <= r.range[BOLT]) || (d <= r.range[BOLT] - 1 && q.energy(BOLT) >= 2 * r.cost[BOLT])))
            active = true;
        if (q.seat == me.last_enemy && e.tick - me.last_enemy_tick <= 28 && (wet || me.wet > 1 || rain_ready))
            active = true;
        if (me.root > 2 && d <= r.range[BOLT] && q.energy(BOLT) >= r.cost[BOLT]) active = true;
        for (const Rain& rain : e.rains)
            if (rain.owner == q.seat && distance(us, {rain.x, rain.y}) <= r.rain_radius + 2) {
                active = true;
                break;
            }
    }
    if (active) memory.weather_until = e.tick + 26;
    return active || e.tick < memory.weather_until;
}

struct Tested {
    Candidate c;
    double score = -INF;
    Outcome calm, fight;
};

double elapsed_ms(std::clock_t start) {
    return 1000.0 * static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC;
}

}  // namespace

elem::Value decide(const player::Game& g) {
    const auto start = std::clock();
    const auto& e = g.e;
    const auto& me = g.self();
    static Memory memory;
    memory.update(g);
    if (me.stun > 1) return player::idle();
    Board board(e, me, electric_alert(e, me, memory));
    if (board.enemies <= 0) return player::idle();
    // Hit accounting in the referee grows quadratically with seats.
    if (e.players.size() > 24) return large_match_action(board).as_json();
    board.route();
    const auto predictions = forecast(board, memory);
    auto actions = candidates(board, predictions);
    if (actions.size() == 1) return actions.front().action.as_json();
    const EscapePlan escape(board);
    const Search search(board, memory, escape);
    const int pulse = e.R.decision_ticks;
    const int horizon = search.near > 0 || !e.shots.empty() || !e.tornadoes.empty() ? std::max(8, pulse * 4) : pulse * 3;
    std::stable_sort(actions.begin(), actions.end(), [](const Candidate& a, const Candidate& b) {
        const bool ag = a.action.skill < 0, bg = b.action.skill < 0;
        if (ag != bg) return ag;
        return a.prior > b.prior;
    });
    std::vector<Tested> tested;
    tested.reserve(actions.size());
    const double cheap_deadline = g.turn == 0 ? 30.0 : 11.8;
    for (const Candidate& a : actions) {
        Tested t;
        t.c = a;
        t.calm = search.simulate(a.action, 0, horizon, false);
        t.fight = search.near > 0 ? search.simulate(a.action, 1, horizon, false) : t.calm;
        t.score = 0.48 * t.calm.value + 0.52 * t.fight.value -
                  0.13 * std::abs(t.calm.loss - t.fight.loss) + 0.10 * std::clamp(a.prior, -8.0, 43.0) -
                  escape.penalty(a.action);
        tested.push_back(t);
        if (tested.size() >= 4 && elapsed_ms(start) > cheap_deadline) break;
    }
    std::stable_sort(tested.begin(), tested.end(), [](const Tested& a, const Tested& b) { return a.score > b.score; });
    Action best = tested.front().c.action;
    if (search.near <= 0) return best.as_json();

    const auto& first = tested.front();
    double best_value = -INF;
    const double deadline = g.turn == 0 ? 48.0 : board.strategy.counterplay ? 18.5 : 17.0;
    const bool challenge = board.strategy.counterplay && board.closest_enemy <= 6 &&
                           (board.enemies <= 3 || me.hp < 60);
    for (int i = 0; i < std::min(9, static_cast<int>(tested.size())); ++i) {
        if (elapsed_ms(start) > deadline) break;
        const Tested& trial = tested[i];
        if (trial.score + 23.0 < first.score && i > 2) break;
        const Action action = trial.c.action;
        Outcome evasive = search.simulate(action, 2, horizon + pulse, true);
        const Outcome stress = challenge ? search.simulate(action, 3, horizon, false) : trial.fight;
        const double min_loss = std::min({trial.calm.loss, trial.fight.loss, evasive.loss, stress.loss});
        const double max_loss = std::max({trial.calm.loss, trial.fight.loss, evasive.loss, stress.loss});
        const double weighted = board.strategy.counterplay ?
                                0.29 * trial.calm.value + 0.27 * trial.fight.value + 0.29 * evasive.value + 0.15 * stress.value :
                                0.30 * trial.calm.value + 0.40 * trial.fight.value + 0.30 * evasive.value;
        const double v = weighted - 0.16 * (max_loss - min_loss) +
                         0.10 * std::clamp(trial.c.prior, -8.0, 43.0) - escape.penalty(action);
        if (v > best_value) {
            best_value = v;
            best = action;
        }
    }
    return best.as_json();
}
