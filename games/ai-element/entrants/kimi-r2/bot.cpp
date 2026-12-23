#include <algorithm>
#include <array>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

std::vector<int> old_x, old_y, velocity_x, velocity_y, last_move;
int history_tick = -1;

void track_players(const Engine& e) {
    size_t n = e.players.size();
    if (old_x.size() != n || e.tick == 0) {
        old_x.assign(n, 0);
        old_y.assign(n, 0);
        velocity_x.assign(n, 0);
        velocity_y.assign(n, 0);
        last_move.assign(n, -1000);
        history_tick = -1;
    }
    if (history_tick == e.tick) return;
    for (const Player& p : e.players) {
        size_t s = static_cast<size_t>(p.seat);
        if (history_tick >= 0 && (p.x != old_x[s] || p.y != old_y[s])) {
            velocity_x[s] = (p.x > old_x[s]) - (p.x < old_x[s]);
            velocity_y[s] = (p.y > old_y[s]) - (p.y < old_y[s]);
            last_move[s] = e.tick;
        }
        old_x[s] = p.x;
        old_y[s] = p.y;
    }
    history_tick = e.tick;
}

bool hot(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

bool path_safe(const Engine& e, int x, int y) {
    if (hot(e, x, y)) return false;
    for (const Shot& s : e.shots) {
        if (s.t1 < e.tick || s.t1 > e.tick + 6) continue;
        if (s.skill == SK_FIREBALL && s.x == x && s.y == y) return false;
        if (s.skill == SK_STRIKE && cheb(s.x, s.y, x, y) <= 1) return false;
    }
    for (const Tornado& t : e.tornadoes)
        if (t.next_move <= e.tick + 6 && cheb(t.x, t.y, x, y) <= 1) return false;
    return e.ring_layer > e.last_ring_layer() || e.ring_tick(e.ring_layer) - e.tick > 40 ||
           e.layer_of(x, y) > e.ring_layer;
}

template <class Goal>
int first_step(const Engine& e, int sx, int sy, int team, Goal goal) {
    auto run = [&](bool dry) {
        std::vector<int> first(e.cells.size(), -2), queue{e.idx(sx, sy)};
        first[static_cast<size_t>(e.idx(sx, sy))] = -1;
        for (size_t head = 0; head < queue.size(); ++head) {
            int i = queue[head], x = i % e.w, y = i / e.w;
            if (head > 0 && goal(x, y)) return first[static_cast<size_t>(i)];
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.passable(nx, ny) || first[static_cast<size_t>(e.idx(nx, ny))] != -2) continue;
                if (e.player_at(nx, ny) >= 0 || !path_safe(e, nx, ny) || (dry && e.is_water(nx, ny))) continue;
                first[static_cast<size_t>(e.idx(nx, ny))] = head == 0 ? d : first[static_cast<size_t>(i)];
                queue.push_back(e.idx(nx, ny));
            }
        }
        return -1;
    };
    bool bolt_risk = false;
    for (const Player& p : e.players)
        if (p.alive && p.team != team && (p.energy(BOLT) > 0 || p.charging)) bolt_risk = true;
    if (bolt_risk) {
        int d = run(true);
        if (d >= 0) return d;
    }
    return run(false);
}

std::pair<int, int> aim_cell(const Engine& e, const Player& me, const Player& q, int flight) {
    if (e.R.team_count == 2) return {q.x, q.y};
    if (flight <= 2 || q.stun > flight || q.root > flight || q.cd > 1 || q.chan_el >= 0 || q.charging)
        return {q.x, q.y};
    int sx = velocity_x[static_cast<size_t>(q.seat)], sy = velocity_y[static_cast<size_t>(q.seat)];
    if ((sx == 0 && sy == 0) || e.tick - last_move[static_cast<size_t>(q.seat)] > 6) {
        int best = -1, bd = 9999;
        for (const Player& other : e.players) {
            if (!other.alive || other.team == q.team) continue;
            int d = cheb(q.x, q.y, other.x, other.y);
            if (d < bd) {
                bd = d;
                best = other.seat;
            }
        }
        if (best >= 0) {
            const Player& other = e.players[static_cast<size_t>(best)];
            int dx = other.x - q.x, dy = other.y - q.y;
            if (std::abs(dx) >= std::abs(dy)) sx = (dx > 0) - (dx < 0), sy = 0;
            else sy = (dy > 0) - (dy < 0), sx = 0;
        }
    }
    if (sx == 0 && sy == 0) return {q.x, q.y};
    int x = q.x, y = q.y, cd = q.move_cd, root = q.root, stun = q.stun;
    int pause = q.chan_el >= 0 || q.charging ? 2 : 0;
    for (int k = 0; k < flight; ++k) {
        cd = std::max(0, cd - 1);
        root = std::max(0, root - 1);
        stun = std::max(0, stun - 1);
        if (pause > 0) {
            --pause;
            continue;
        }
        if (cd == 0 && root == 0 && stun == 0) {
            int nx = x + sx, ny = y + sy;
            if (!e.passable(nx, ny)) break;
            x = nx;
            y = ny;
            cd = e.is_water(x, y) ? e.R.water_move_ticks : e.R.move_ticks;
        }
    }
    if (cheb(me.x, me.y, x, y) > 6) return {q.x, q.y};
    return {x, y};
}

int line_dir(const Engine& e, int x, int y, int tx, int ty, int range) {
    for (int d = 0; d < 4; ++d)
        for (int k = 1; k <= range; ++k) {
            int cx = x + DX[d] * k, cy = y + DY[d] * k;
            if (e.stops_beam(cx, cy)) break;
            if (cx == tx && cy == ty) return d;
        }
    return -1;
}

bool spear_clear(const Engine& e, const Player& me, const Player& q) {
    Shot s;
    s.x0 = me.x;
    s.y0 = me.y;
    s.x = q.x;
    s.y = q.y;
    int n = s.len();
    for (int k = 1; k <= n; ++k) {
        auto [x, y] = s.at(k);
        if (e.stops_beam(x, y)) return false;
        int other = e.player_at(x, y);
        if (other >= 0 && other != me.seat && other != q.seat) return false;
    }
    return true;
}

int threat(const Engine& e, int x, int y, int horizon = 4) {
    if (!e.inside(x, y)) return 10000;
    const Cell& c = e.cell(x, y);
    int result = c.t == MAGMA ? 1000 : c.burn > 0 ? 500 : 0;
    for (const Shot& s : e.shots) {
        if (s.t1 > e.tick + horizon || s.t1 < e.tick) continue;
        if (s.skill == SK_STRIKE) {
            if (s.x == x && s.y == y) result += 900;
            else if (cheb(s.x, s.y, x, y) <= 1 && Engine::icy_ground(c.t) && c.ice == 0) result += 700;
            else if (e.is_water(s.x, s.y) && e.is_water(x, y)) {
                std::vector<int> comp = e.water_component(s.x, s.y);
                if (std::find(comp.begin(), comp.end(), e.idx(x, y)) != comp.end()) result += 900;
            }
        }
        if (s.skill == SK_FIREBALL) {
            if (s.x == x && s.y == y) result += 700;
            else if (cheb(s.x, s.y, x, y) <= 1) result += 180;
        }
    }
    for (const Tornado& t : e.tornadoes)
        if (t.next_move <= e.tick + horizon && cheb(t.x, t.y, x, y) <= 1) result += 250;
    if (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) <= e.tick + horizon &&
        e.layer_of(x, y) <= e.ring_layer) result += 1000;
    return result;
}

int escape_dir(const Engine& e, const Player& me) {
    int best = -1, score = threat(e, me.x, me.y) * 10 + cheb(me.x, me.y, e.w / 2, e.h / 2);
    int current = threat(e, me.x, me.y);
    for (int d = 0; d < 4; ++d) {
        int x = me.x + DX[d], y = me.y + DY[d];
        if (!e.passable(x, y) || e.player_at(x, y) >= 0) continue;
        int value = threat(e, x, y) * 10 + cheb(x, y, e.w / 2, e.h / 2);
        if (value < score) {
            score = value;
            best = d;
        }
    }
    if (best >= 0) return best;
    std::vector<int> first(e.cells.size(), -2), queue{e.idx(me.x, me.y)};
    first[static_cast<size_t>(e.idx(me.x, me.y))] = -1;
    for (size_t head = 0; head < queue.size(); ++head) {
        int i = queue[head], x = i % e.w, y = i / e.w;
        if (head > 0 && threat(e, x, y) < current) return first[static_cast<size_t>(i)];
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.passable(nx, ny) || first[static_cast<size_t>(e.idx(nx, ny))] != -2) continue;
            if (e.player_at(nx, ny) >= 0 || threat(e, nx, ny) > current) continue;
            first[static_cast<size_t>(e.idx(nx, ny))] = head == 0 ? d : first[static_cast<size_t>(i)];
            queue.push_back(e.idx(nx, ny));
        }
    }
    return -1;
}

std::vector<int> enemies_of(const Engine& e, const Player& me) {
    std::vector<int> out;
    for (const Player& q : e.players)
        if (q.alive && q.team != me.team) out.push_back(q.seat);
    std::sort(out.begin(), out.end(), [&](int a, int b) {
        const Player& x = e.players[static_cast<size_t>(a)];
        const Player& y = e.players[static_cast<size_t>(b)];
        int sx = x.hp + cheb(me.x, me.y, x.x, x.y) * 7;
        int sy = y.hp + cheb(me.x, me.y, y.x, y.y) * 7;
        return sx != sy ? sx < sy : a < b;
    });
    return out;
}

bool safe_water_strike(const Engine& e, const Player& me, const Player& q) {
    if (!e.is_water(q.x, q.y)) return false;
    if (!e.is_water(me.x, me.y)) return true;
    std::vector<int> comp = e.water_component(q.x, q.y);
    return std::find(comp.begin(), comp.end(), e.idx(me.x, me.y)) == comp.end();
}

struct Direct {
    Value action = player::idle();
    double score = -1e9;
    int dealt = 0;
    bool kill = false;
    int skill = -1;
};

Direct best_direct(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    Direct best;
    std::vector<Value> actions;
    if (me.energy(WATER) >= e.R.jet_cost)
        for (int d = 0; d < 4; ++d) actions.push_back(player::jet(d));
    if (me.energy(WIND) > 0)
        for (int p = 1; p <= std::min(e.R.gust_max, me.energy(WIND)); ++p) actions.push_back(player::gust(p));
    if (me.energy(WIND) >= e.R.cost[WIND])
        for (const Player& q : e.players)
            if (q.alive && q.team != me.team && cheb(me.x, me.y, q.x, q.y) <= e.R.range[WIND] && e.passable(q.x, q.y))
                actions.push_back(player::tornado(q.x, q.y));
    for (const Value& a : actions) {
        Engine sim = e;
        std::vector<Value> acts(sim.players.size(), player::idle());
        acts[static_cast<size_t>(g.me)] = a;
        sim.turn(acts);
        const Player& after = sim.players[static_cast<size_t>(g.me)];
        if (!after.alive) continue;
        int dealt = after.dealt - me.dealt;
        int kills = after.kills - me.kills;
        double score = dealt * 4.5 + kills * 190.0 - (me.hp - after.hp) * 7.0;
        score -= (after.self_dmg - me.self_dmg) * 5.0 + (after.team_dmg - me.team_dmg) * 10.0;
        for (const Player& q : sim.players) {
            const Player& old = e.players[static_cast<size_t>(q.seat)];
            if (!q.alive || q.team == me.team) continue;
            if (sim.cell(q.x, q.y).t == MAGMA && e.cell(old.x, old.y).t != MAGMA) score += 25;
            if (sim.cell(q.x, q.y).burn > 0 && e.cell(old.x, old.y).burn == 0) score += 10;
        }
        if (score > best.score) {
            int skill = -1;
            if (const Value* cast = a.find("cast")) skill = skill_from(cast->str_val);
            best = {a, score, dealt, kills > 0, skill};
        }
    }
    return best;
}

int energy_total(const Player& me) {
    int total = 0;
    for (int i = 0; i < me.nslots; ++i) total += me.slot_en[i];
    return total;
}

int needed_element(const Player& me) {
    for (int el : {FIRE, BOLT, WATER, ICE, WIND}) {
        if (me.find_slot(el) < 0) continue;
        int need = el == FIRE || el == BOLT ? 4 : el == WATER ? 2 : 1;
        if (me.energy(el) < need) return el;
    }
    if (me.nslots < 3) {
        if (me.find_slot(WATER) >= 0 && me.find_slot(BOLT) < 0) return BOLT;
        if (me.find_slot(BOLT) >= 0 && me.find_slot(WATER) < 0) return WATER;
        if (me.find_slot(FIRE) < 0) return FIRE;
        if (me.find_slot(WATER) < 0) return WATER;
        if (me.find_slot(BOLT) < 0) return BOLT;
    }
    return -1;
}

bool rain_safe(const player::Game& g, int x, int y) {
    Engine sim = g.e;
    std::vector<Value> actions(sim.players.size(), player::idle());
    actions[static_cast<size_t>(g.me)] = player::rain(x, y);
    sim.turn(actions);
    const Player& after = sim.players[static_cast<size_t>(g.me)];
    return after.alive && after.self_dmg == g.self().self_dmg && after.hp >= g.self().hp;
}

Value obvious_cast(const player::Game& g, bool& wait) {
    const Engine& e = g.e;
    const Player& me = g.self();
    std::vector<int> enemies = enemies_of(e, me);
    if (enemies.empty()) return player::idle();
    bool cast = me.cd <= 1;
    const Player& primary = e.players[static_cast<size_t>(enemies.front())];

    if (cast && me.energy(WATER) >= e.R.rain_cost) {
        for (const Shot& s : e.shots)
            if (s.owner == g.me && s.skill == SK_STRIKE && s.t1 == e.tick && cheb(me.x, me.y, s.x, s.y) > 1 &&
                cheb(me.x, me.y, s.x, s.y) <= e.R.rain_range && rain_safe(g, s.x, s.y)) return player::rain(s.x, s.y);
    }
    if (cast && me.charging && me.charge >= e.R.spear_min) {
        Direct surge = best_direct(g);
        if (me.energy(WATER) >= e.R.jet_cost && surge.score > 0 && surge.dealt >= e.R.spear_damage(me.charge))
            return surge.action;
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(me.x, me.y, q.x, q.y);
            if (dist == 0 || dist > e.R.spear_range(me.charge) || !spear_clear(e, me, q)) continue;
            if (me.charge >= 4 || q.wet > 0 || q.hp <= e.R.spear_damage(me.charge) || me.energy(FIRE) < 4)
                return player::spear(q.x, q.y);
        }
    }
    if (me.charging && (me.charge >= 2 || me.charge + me.energy(BOLT) >= 2) &&
        cheb(me.x, me.y, primary.x, primary.y) <= 9 && me.charge < 4 && me.energy(BOLT) > 0) {
        wait = true;
        return player::idle();
    }
    if (!cast) {
        if (me.charging && (me.charge >= 2 || me.charge + me.energy(BOLT) >= 2)) wait = true;
        return player::idle();
    }

    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        if (me.energy(BOLT) >= e.R.chain_cost && q.hp <= e.R.chain_damage &&
            cheb(me.x, me.y, q.x, q.y) <= e.R.chain_range) return player::chain(s);
    }
    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        if (me.energy(BOLT) >= e.R.cost[BOLT] && cheb(me.x, me.y, q.x, q.y) <= e.R.range[BOLT] &&
            safe_water_strike(e, me, q)) return player::strike(q.x, q.y);
    }
    if (!e.has_tornado(g.me) && me.energy(WIND) >= e.R.cost[WIND]) {
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(me.x, me.y, q.x, q.y);
            if (dist < 2 || dist > e.R.range[WIND] || !e.passable(q.x, q.y)) continue;
            bool teammate_close = false;
            for (const Player& ally : e.players)
                if (ally.alive && ally.team == me.team && ally.seat != me.seat && cheb(ally.x, ally.y, q.x, q.y) <= 1)
                    teammate_close = true;
            if (!teammate_close) return player::tornado(q.x, q.y);
        }
    }
    Direct direct = best_direct(g);
    if (direct.kill || direct.dealt >= 15) return direct.action;

    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        int dist = cheb(me.x, me.y, q.x, q.y);
        if (me.energy(FIRE) >= e.R.flame_cost && !me.charging) {
            int d = line_dir(e, me.x, me.y, q.x, q.y, e.R.flame_range);
            if (d >= 0) return player::flame(d);
        }
        if (me.energy(FIRE) >= e.R.cost[FIRE] && !me.charging && dist <= e.R.range[FIRE]) {
            auto [x, y] = aim_cell(e, me, q, dist);
            return player::fireball(x, y);
        }
    }
    if (!me.charging && me.energy(FIRE) < 4 && me.energy(WATER) >= e.R.rain_cost && me.energy(BOLT) >= 4) {
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            auto [x, y] = aim_cell(e, me, q, e.R.bolt_delay);
            if (cheb(me.x, me.y, q.x, q.y) <= e.R.range[BOLT] && cheb(me.x, me.y, x, y) > 1)
                return player::strike(x, y);
        }
    }
    if (!me.charging && me.energy(FIRE) < 4 && me.energy(WATER) >= 2 && me.energy(BOLT) >= 4 &&
        cheb(me.x, me.y, primary.x, primary.y) <= 9) return player::charge();
    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        int dist = cheb(me.x, me.y, q.x, q.y);
        if (me.energy(BOLT) >= e.R.cost[BOLT] && !me.charging && dist <= e.R.range[BOLT] &&
            (me.energy(FIRE) < 4 || q.root > 0 || q.stun > 0 || q.hp <= e.R.strike_damage))
            return player::strike(aim_cell(e, me, q, e.R.bolt_delay).first, aim_cell(e, me, q, e.R.bolt_delay).second);
    }
    if (direct.dealt >= 7 && !me.charging) return direct.action;

    if (!me.charging && me.energy(BOLT) >= e.R.chain_cost) {
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.chain_range) continue;
            int close = 0;
            for (int other : enemies)
                if (cheb(q.x, q.y, e.players[static_cast<size_t>(other)].x, e.players[static_cast<size_t>(other)].y) <= e.R.chain_jump)
                    ++close;
            if (close >= 3 || q.hp <= e.R.chain_damage) return player::chain(s);
        }
    }
    bool enemy_fire = false;
    for (int s : enemies) enemy_fire = enemy_fire || e.players[static_cast<size_t>(s)].energy(FIRE) > 0;
    if (!me.charging && direct.dealt > 0 && me.energy(FIRE) < 4 && me.energy(BOLT) < 4 &&
        (direct.skill != SK_JET || me.energy(WATER) > 6 || !enemy_fire)) return direct.action;
    if (!me.charging && me.energy(ICE) > 0)
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            if (q.wet > 0 && q.root <= 1 && me.energy(FIRE) >= 4 &&
                cheb(me.x, me.y, q.x, q.y) <= e.R.range[ICE]) return player::freeze(q.x, q.y, 1);
        }
    return player::idle();
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    track_players(e);
    if (me.stun > 1) return player::idle();
    if (me.cd <= 1 && me.energy(ICE) > 0 && e.is_water(me.x, me.y)) {
        for (const Shot& s : e.shots) {
            if (s.skill != SK_STRIKE || s.t1 > e.tick + 2 || (s.x == me.x && s.y == me.y) || !e.is_water(s.x, s.y))
                continue;
            std::vector<int> comp = e.water_component(s.x, s.y);
            if (std::find(comp.begin(), comp.end(), e.idx(me.x, me.y)) != comp.end())
                return player::freeze(me.x, me.y, 1);
        }
    }
    if (me.cd <= 1 && me.energy(WATER) >= e.R.cost[WATER] &&
        (me.burning > 0 || (hot(e, me.x, me.y) && std::max(me.move_cd, me.root) > 2)))
        return player::waterball(me.x, me.y);
    if (me.cd <= 1 && me.energy(WIND) >= 4 && threat(e, me.x, me.y) >= 700) {
        for (const Shot& s : e.shots) {
            if (s.skill != SK_FIREBALL || s.t1 > e.tick + 2 || e.players[static_cast<size_t>(s.owner)].team == me.team) continue;
            auto [x, y] = e.ball_at(s, e.tick);
            if (cheb(me.x, me.y, x, y) <= e.R.gust_radius(4)) return player::gust(4);
        }
    }
    if (me.cd <= 1 && me.energy(WIND) > 0) {
        for (const Tornado& t : e.tornadoes) {
            if (e.players[static_cast<size_t>(t.owner)].team == me.team || t.next_move > e.tick + 5) continue;
            int dist = cheb(me.x, me.y, t.x, t.y);
            int power = dist <= 1 ? 1 : dist <= 2 ? 3 : 6;
            if (dist <= e.R.gust_radius(power) && me.energy(WIND) >= power) return player::gust(power);
        }
    }
    if ((hot(e, me.x, me.y) || threat(e, me.x, me.y) >= 250) && std::max(me.move_cd, me.root) <= 2) {
        int d = escape_dir(e, me);
        if (d >= 0) return player::move(d);
    }
    if (std::max(me.move_cd, me.root) <= 2) {
        for (const Tornado& t : e.tornadoes) {
            if (e.players[static_cast<size_t>(t.owner)].team == me.team || t.next_move > e.tick + 6 ||
                cheb(me.x, me.y, t.x, t.y) > 2) continue;
            int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return cheb(x, y, t.x, t.y) >= 3; });
            if (d >= 0) return player::move(d);
        }
    }

    bool bolt_risk = false;
    for (const Player& q : e.players)
        if (q.alive && q.team != me.team && (q.energy(BOLT) > 0 || q.charging)) bolt_risk = true;
    if (bolt_risk && e.is_water(me.x, me.y) && std::max(me.move_cd, me.root) <= 2) {
        int dry = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return !e.is_water(x, y); });
        if (dry >= 0) return player::move(dry);
    }

    int orb_dist = cheb(me.x, me.y, e.orb_x(), e.orb_y());
    bool orb_urgent = e.R.team_count <= 4 && std::max(me.move_cd, me.root) <= 2 &&
                      ((e.orb_here && orb_dist <= 6) || (!e.orb_here && e.orb_next - e.tick <= 12 && orb_dist <= 4));
    if (orb_urgent) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return x == e.orb_x() && y == e.orb_y(); });
        if (d >= 0) return player::move(d);
    }

    if (me.energy(WIND) >= e.R.steer_cost) {
        std::vector<int> visible_enemies = enemies_of(e, me);
        if (!visible_enemies.empty()) {
            const Player& target = e.players[static_cast<size_t>(visible_enemies.front())];
            for (const Tornado& t : e.tornadoes) {
                if (t.owner != g.me) continue;
                int best = -1, bd = cheb(t.x, t.y, target.x, target.y);
                for (int d = 0; d < 4; ++d) {
                    int dd = cheb(t.x + DX[d], t.y + DY[d], target.x, target.y);
                    if (dd < bd && e.passable(t.x + DX[d], t.y + DY[d])) {
                        bd = dd;
                        best = d;
                    }
                }
                if (best >= 0 && (t.heading < 0 || (t.heading != best && e.tick % 6 == 0))) return player::steer(best);
            }
        }
    }
    bool wait = false;
    Value cast = obvious_cast(g, wait);
    if (wait || !cast.obj_val.empty()) return cast;
    std::vector<int> enemies = enemies_of(e, me);
    if (enemies.empty()) return player::idle();
    const Player& target = e.players[static_cast<size_t>(enemies.front())];
    int dist = cheb(me.x, me.y, target.x, target.y);

    if (!me.charging && me.cd > 1 && me.energy(BOLT) > 0 && dist <= 9 &&
        (me.energy(WATER) >= 2 || me.energy(FIRE) < 4)) return player::charge();

    int need = needed_element(me);
    if (me.chan_el >= 0 && (dist > 6 || me.energy(me.chan_el) < 4)) return player::idle();
    if (need >= 0) {
        if (e.source_near(need, me.x, me.y)) return player::draw(need);
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return e.source_near(need, x, y); });
        if (d >= 0) return player::move(d);
    }

    if (e.has_tornado(g.me) && me.energy(WIND) >= e.R.steer_cost) {
        for (const Tornado& t : e.tornadoes)
            if (t.owner == g.me && t.heading < 0) {
                int best = -1, bd = cheb(t.x, t.y, target.x, target.y);
                for (int d = 0; d < 4; ++d) {
                    int dd = cheb(t.x + DX[d], t.y + DY[d], target.x, target.y);
                    if (dd < bd && e.passable(t.x + DX[d], t.y + DY[d])) {
                        bd = dd;
                        best = d;
                    }
                }
                if (best >= 0) return player::steer(best);
            }
    }

    if (!path_safe(e, me.x, me.y)) {
        int inward = first_step(e, me.x, me.y, g.team, [&](int x, int y) {
            return path_safe(e, x, y) && e.layer_of(x, y) > e.ring_layer;
        });
        if (inward >= 0) return player::move(inward);
    }
    if (e.R.team_count >= 6 && e.tick < 55 && dist > 5 && me.seat % 2 == 0) {
        for (int el = 0; el < EL_COUNT; ++el)
            if (me.find_slot(el) >= 0 && me.energy(el) < e.R.energy_cap && e.source_near(el, me.x, me.y))
                return player::draw(el);
        return player::idle();
    }
    int orb_lead = e.R.team_count >= 6 ? 25 : 35;
    bool orb_goal = e.orb_here || (e.R.team_count == 2 && e.tick < 100) || e.orb_next - e.tick < orb_lead ||
                    (me.hp < 65 && e.orb_next - e.tick < 60);
    if (orb_goal && (me.x != e.orb_x() || me.y != e.orb_y())) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return x == e.orb_x() && y == e.orb_y(); });
        if (d >= 0 && (dist > 3 || (e.orb_here && e.R.team_count <= 4))) return player::move(d);
    }
    if (dist > 4) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return cheb(x, y, target.x, target.y) <= 4; });
        if (d >= 0) return player::move(d);
    }
    if (me.chan_el < 0 && energy_total(me) < 20) {
        for (int el = 0; el < EL_COUNT; ++el)
            if (me.find_slot(el) >= 0 && me.energy(el) < e.R.energy_cap && e.source_near(el, me.x, me.y))
                return player::draw(el);
    }
    if (dist <= 3 && me.root > 2) return player::idle();
    if (dist < 3 && me.cd > 1 && target.energy(FIRE) >= 1 && me.energy(WATER) < 6) {
        int retreat = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return cheb(x, y, target.x, target.y) == 4; });
        if (retreat >= 0) return player::move(retreat);
    }
    if (me.energy(WATER) >= 2 || (me.energy(FIRE) >= 1 && me.energy(FIRE) < 4)) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) {
            return cheb(x, y, target.x, target.y) <= 3 && line_dir(e, x, y, target.x, target.y, e.R.jet_range) >= 0;
        });
        if (d >= 0 && me.move_cd <= 2 && me.root <= 2) return player::move(d);
    }
    return player::idle();
}
