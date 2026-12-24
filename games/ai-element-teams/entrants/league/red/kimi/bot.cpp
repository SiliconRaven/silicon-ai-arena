#include <algorithm>
#include <array>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

std::vector<int> old_x, old_y, velocity_x, velocity_y, last_move;
int history_tick = -1;
int focus_target = -1;
bool leave_orb = false;
std::vector<std::pair<int, int>> team_danger;
int perspective_team = 0;
int previous_move = -1;
int stagnant = 0;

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

bool signaled_danger(int x, int y) {
    for (auto [dx, dy] : team_danger)
        if (cheb(x, y, dx, dy) <= 2) return true;
    return false;
}

bool potential_pit_threat(const Engine& e, int x, int y) {
    if (e.R.team_count == 2) return false;
    bool pit = false;
    for (int dy = -2; dy <= 2 && !pit; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            if (e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) {
                pit = true;
                break;
            }
    if (!pit) return false;
    for (const Player& q : e.players)
        if (q.alive && q.team != perspective_team && q.cd <= 1 && q.energy(WIND) >= e.R.cost[WIND] &&
            cheb(q.x, q.y, x, y) <= e.R.range[WIND]) return true;
    return false;
}

bool path_safe(const Engine& e, int x, int y) {
    if (hot(e, x, y) || signaled_danger(x, y) || potential_pit_threat(e, x, y)) return false;
    if (leave_orb && e.orb_here && x == e.orb_x() && y == e.orb_y()) return false;
    for (const Shot& s : e.shots) {
        if (s.t1 < e.tick || s.t1 > e.tick + 8) continue;
        if (s.skill == SK_FIREBALL && cheb(s.x, s.y, x, y) <= 1) return false;
        if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && cheb(s.x, s.y, x, y) <= 1) return false;
        if (s.skill == SK_STRIKE && s.x == x && s.y == y) return false;
    }
    for (const PendingFreeze& f : e.pending_freezes)
        if (f.due >= e.tick && f.due <= e.tick + 6 &&
            ((f.x == x && f.y == y) || (cheb(f.x, f.y, x, y) <= 1 && e.is_water(x, y)))) return false;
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

bool spear_clear(const Engine& e, const Player& me, int tx, int ty, int target_seat) {
    Shot s;
    s.x0 = me.x;
    s.y0 = me.y;
    s.x = tx;
    s.y = ty;
    int n = s.len();
    for (int k = 1; k <= n; ++k) {
        auto [x, y] = s.at(k);
        if (e.stops_beam(x, y)) return false;
        int other = e.player_at(x, y);
        if (other >= 0 && other != me.seat && other != target_seat) return false;
        if (e.R.team_count != 2)
            for (const Player& ally : e.players)
                if (ally.alive && ally.team == me.team && ally.seat != me.seat && cheb(ally.x, ally.y, x, y) <= 1)
                    return false;
    }
    return true;
}

int threat(const Engine& e, int x, int y, int horizon = 4) {
    if (!e.inside(x, y)) return 10000;
    const Cell& c = e.cell(x, y);
    int result = c.t == MAGMA ? 1200 : c.burn > 0 ? 550 : 0;
    if (signaled_danger(x, y)) result += 500;
    if (potential_pit_threat(e, x, y)) result += 380;
    for (const Shot& s : e.shots) {
        if (s.t1 > e.tick + horizon || s.t1 < e.tick) continue;
        if (s.skill == SK_STRIKE) {
            if (s.x == x && s.y == y) result += 1000;
            else if (e.is_water(s.x, s.y) && e.is_water(x, y)) {
                std::vector<int> comp = e.water_component(s.x, s.y);
                if (std::find(comp.begin(), comp.end(), e.idx(x, y)) != comp.end()) result += 850;
            }
        }
        if (s.skill == SK_FIREBALL) {
            if (s.x == x && s.y == y) result += 700;
            else if (cheb(s.x, s.y, x, y) <= e.R.fire_radius) result += 180;
        }
        if (s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) {
            int d = cheb(s.x, s.y, x, y);
            if (d == 0) result += s.skill == SK_ICEBALL ? 800 : 450;
            else if (d <= 1) result += 240;
            else if (d <= e.R.water_radius) result += 35;
        }
        if (s.skill == SK_SPEAR) {
            int last = std::min(s.len(), s.pos + std::max(1, s.speed) * horizon);
            for (int k = s.pos + 1; k <= last; ++k) {
                auto [sx, sy] = s.at(k);
                if (sx == x && sy == y) result += 650;
            }
        }
    }
    for (const PendingFreeze& f : e.pending_freezes) {
        if (f.due > e.tick + horizon || f.due < e.tick) continue;
        if (f.x == x && f.y == y) result += 420;
        else if (cheb(f.x, f.y, x, y) <= 1 && e.is_water(x, y)) result += 180;
    }
    for (const Tornado& t : e.tornadoes)
        if (t.next_move <= e.tick + horizon && cheb(t.x, t.y, x, y) <= e.R.tornado_radius) result += 300;
    if (e.ring_layer <= e.last_ring_layer() && e.ring_tick(e.ring_layer) <= e.tick + horizon &&
        e.layer_of(x, y) <= e.ring_layer) result += 1200;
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
        if ((a == focus_target) != (b == focus_target)) return a == focus_target;
        const Player& x = e.players[static_cast<size_t>(a)];
        const Player& y = e.players[static_cast<size_t>(b)];
        int sx = x.hp * 2 + cheb(me.x, me.y, x.x, x.y) * 9 - (x.root > 0 ? 18 : 0);
        int sy = y.hp * 2 + cheb(me.x, me.y, y.x, y.y) * 9 - (y.root > 0 ? 18 : 0);
        return sx != sy ? sx < sy : a < b;
    });
    return out;
}

bool safe_water_strike_at(const Engine& e, const Player& me, int x, int y) {
    if (!e.is_water(x, y)) {
        int at = e.player_at(x, y);
        return at < 0 || e.players[static_cast<size_t>(at)].team != me.team;
    }
    std::vector<int> comp = e.water_component(x, y);
    for (const Player& p : e.players) {
        if (!p.alive || p.team != me.team || !e.is_water(p.x, p.y)) continue;
        if (std::find(comp.begin(), comp.end(), e.idx(p.x, p.y)) != comp.end()) return false;
    }
    return true;
}

bool safe_water_strike(const Engine& e, const Player& me, const Player& q) {
    return e.is_water(q.x, q.y) && safe_water_strike_at(e, me, q.x, q.y);
}

bool safe_waterball(const Engine& e, const Player& me, int x, int y, bool include_self = true) {
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && (include_self || p.seat != me.seat) &&
            cheb(p.x, p.y, x, y) <= e.R.water_push_radius) return false;
    return true;
}

bool safe_freeze(const Engine& e, const Player& me, int x, int y) {
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && cheb(p.x, p.y, x, y) <= 1) return false;
    for (const Shot& s : e.shots) {
        if (s.skill != SK_WATERBALL) continue;
        auto [bx, by] = e.ball_at(s, e.tick + e.R.freeze_delay);
        if (cheb(bx, by, x, y) > 1) continue;
        for (const Player& p : e.players)
            if (p.alive && p.team == me.team && cheb(p.x, p.y, s.x, s.y) <= e.R.ice_ball_radius) return false;
    }
    return true;
}

bool safe_fireball(const Engine& e, const Player& me, int x, int y) {
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && cheb(p.x, p.y, x, y) <= e.R.fire_radius) return false;
    return true;
}

bool safe_gust(const Engine& e, const Player& me, int power) {
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && p.seat != me.seat &&
            cheb(p.x, p.y, me.x, me.y) <= e.R.gust_radius(power)) return false;
    return true;
}

bool safe_flame(const Engine& e, const Player& me, int d) {
    for (int k = 1; k <= e.R.flame_range; ++k) {
        int x = me.x + DX[d] * k, y = me.y + DY[d] * k;
        if (e.stops_beam(x, y)) break;
        int at = e.player_at(x, y);
        if (at >= 0 && e.players[static_cast<size_t>(at)].team == me.team) return false;
    }
    return true;
}

bool safe_tornado(const Engine& e, const Player& me, int x, int y) {
    for (const Player& p : e.players)
        if (p.alive && p.team == me.team && cheb(p.x, p.y, x, y) <= e.R.tornado_radius) return false;
    return true;
}

struct Direct {
    Value action = player::idle();
    double score = -1e9;
    int dealt = 0;
    bool kill = false;
    int skill = -1;
    int saved = 0;
};

Direct best_direct(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    Direct best;
    std::vector<Value> actions;
    if (me.energy(WATER) >= e.R.jet_cost)
        for (int d = 0; d < 4; ++d) actions.push_back(player::jet(d));
    if (me.energy(WIND) > 0)
        for (int p = 1; p <= std::min(e.R.gust_max, me.energy(WIND)); ++p)
            if (safe_gust(e, me, p)) actions.push_back(player::gust(p));
    if (me.energy(WIND) >= e.R.cost[WIND])
        for (const Player& q : e.players)
            if (q.alive && q.team != me.team && cheb(me.x, me.y, q.x, q.y) <= e.R.range[WIND] &&
                e.passable(q.x, q.y) && safe_tornado(e, me, q.x, q.y)) actions.push_back(player::tornado(q.x, q.y));
    Engine base = e;
    std::vector<Value> idle_actions(base.players.size(), player::idle());
    base.turn(idle_actions);
    for (const Value& a : actions) {
        Engine sim = e;
        std::vector<Value> acts(sim.players.size(), player::idle());
        acts[static_cast<size_t>(g.me)] = a;
        sim.turn(acts);
        int dealt = 0, kills = 0, friendly = 0;
        bool displaced = false;
        for (const Player& q : e.players) {
            const Player& before = base.players[static_cast<size_t>(q.seat)];
            const Player& after = sim.players[static_cast<size_t>(q.seat)];
            if (q.team != me.team) {
                dealt += std::max(0, before.hp - after.hp);
                if (before.alive && !after.alive) ++kills;
            } else if (q.seat != me.seat) {
                friendly += std::max(0, before.hp - after.hp);
                if (before.alive && !after.alive) friendly += 1000;
                if (before.x != after.x || before.y != after.y) displaced = true;
            }
        }
        if (friendly > 0 || displaced) continue;
        const Player& base_me = base.players[static_cast<size_t>(g.me)];
        const Player& after_me = sim.players[static_cast<size_t>(g.me)];
        if (base_me.alive && !after_me.alive) continue;
        int saved = after_me.hp - base_me.hp;
        double score = dealt * 4.5 + kills * 190.0 + saved * 7.0;
        if (score > best.score) {
            int skill = -1;
            if (const Value* cast = a.find("cast")) skill = skill_from(cast->str_val);
            best = {a, score, dealt, kills > 0, skill, saved};
        }
    }
    return best;
}

bool safe_delayed(const player::Game& g, const Value& action, int turns = 4, int* enemy_out = nullptr,
                  int* kills_out = nullptr) {
    const Engine& e = g.e;
    const Player& me = g.self();
    Engine base = e, sim = e;
    std::vector<Value> idle_actions(e.players.size(), player::idle());
    std::vector<Value> actions = idle_actions;
    actions[static_cast<size_t>(g.me)] = action;
    for (int k = 0; k < turns; ++k) {
        base.turn(idle_actions);
        sim.turn(k == 0 ? actions : idle_actions);
    }
    int enemy = 0, kills = 0;
    for (const Player& q : e.players) {
        const Player& before = base.players[static_cast<size_t>(q.seat)];
        const Player& after = sim.players[static_cast<size_t>(q.seat)];
        if (q.team != me.team) {
            enemy += std::max(0, before.hp - after.hp);
            if (before.alive && !after.alive) ++kills;
            continue;
        }
        if (q.seat == me.seat) continue;
        if (before.hp > after.hp || (before.alive && !after.alive) || before.x != after.x || before.y != after.y ||
            after.root > before.root) return false;
    }
    const Player& before_me = base.players[static_cast<size_t>(g.me)];
    const Player& after_me = sim.players[static_cast<size_t>(g.me)];
    int self_loss = before_me.hp - after_me.hp;
    if (enemy_out) *enemy_out = enemy;
    if (kills_out) *kills_out = kills;
    return self_loss <= 0 || enemy >= self_loss * 2 || kills > 0;
}

int defense_saved(const player::Game& g, const Value& action) {
    Engine base = g.e, sim = g.e;
    std::vector<Value> idle_actions(g.e.players.size(), player::idle());
    std::vector<Value> actions = idle_actions;
    actions[static_cast<size_t>(g.me)] = action;
    for (int k = 0; k < 4; ++k) {
        base.turn(idle_actions);
        sim.turn(k == 0 ? actions : idle_actions);
    }
    for (const Player& p : g.e.players) {
        if (p.team != g.team || p.seat == g.me) continue;
        const Player& before = base.players[static_cast<size_t>(p.seat)];
        const Player& after = sim.players[static_cast<size_t>(p.seat)];
        if (before.hp > after.hp || (before.alive && !after.alive)) return -1000;
    }
    return sim.players[static_cast<size_t>(g.me)].hp - base.players[static_cast<size_t>(g.me)].hp;
}

int energy_total(const Player& me) {
    int total = 0;
    for (int i = 0; i < me.nslots; ++i) total += me.slot_en[i];
    return total;
}

int needed_element(const Engine& e, const Player& me) {
    for (int el : {BOLT, FIRE, WATER, ICE, WIND}) {
        if (me.find_slot(el) < 0) continue;
        int need = el == FIRE ? e.R.cost[FIRE] : el == BOLT ? e.R.cost[BOLT] : el == WATER ? e.R.jet_cost : 1;
        if (me.energy(el) < need) return el;
    }
    if (me.nslots < e.R.slot_cap) {
        if (me.find_slot(WATER) >= 0 && me.find_slot(BOLT) < 0) return BOLT;
        if (me.find_slot(BOLT) >= 0 && me.find_slot(WATER) < 0) return WATER;
        if (me.find_slot(FIRE) < 0) return FIRE;
        if (me.find_slot(WATER) < 0) return WATER;
        if (me.find_slot(BOLT) < 0) return BOLT;
    }
    return -1;
}

Value obvious_cast(const player::Game& g, bool& wait) {
    const Engine& e = g.e;
    const Player& me = g.self();
    std::vector<int> enemies = enemies_of(e, me);
    if (enemies.empty()) return player::idle();
    bool cast = me.cd <= 1;
    const Player& primary = e.players[static_cast<size_t>(enemies.front())];

    if (cast && me.charging && me.charge >= e.R.spear_min) {
        Direct surge = best_direct(g);
        if (me.energy(WATER) >= e.R.jet_cost && surge.score > 0 && surge.dealt >= e.R.spear_damage(me.charge))
            return surge.action;
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(me.x, me.y, q.x, q.y);
            if (dist == 0 || dist > e.R.spear_range(me.charge)) continue;
            int speed = e.R.spear_speed(me.charge);
            auto [x, y] = e.R.team_count == 2 ? std::make_pair(q.x, q.y) : aim_cell(e, me, q, (dist + speed - 1) / speed);
            if (cheb(me.x, me.y, x, y) > e.R.spear_range(me.charge) ||
                (x == me.x && y == me.y) || !spear_clear(e, me, x, y, s)) continue;
            if (me.charge >= 4 || q.wet > 0 || q.hp <= e.R.spear_damage(me.charge) || me.energy(FIRE) < 4) {
                Value action = player::spear(x, y);
                if (safe_delayed(g, action)) return action;
            }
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
        if (me.energy(BOLT) >= e.R.chain_cost && q.hp <= e.R.chain_damage + (q.root > 0 ? e.R.shatter_damage : 0) &&
            cheb(me.x, me.y, q.x, q.y) <= e.R.chain_range && safe_water_strike_at(e, me, q.x, q.y))
            return player::chain(s);
    }
    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        if (me.energy(BOLT) >= e.R.cost[BOLT] && cheb(me.x, me.y, q.x, q.y) <= e.R.range[BOLT] &&
            safe_water_strike(e, me, q)) {
            Value action = player::strike(q.x, q.y);
            if (safe_delayed(g, action)) return action;
        }
    }
    if (!e.has_tornado(g.me) && me.energy(WIND) >= e.R.cost[WIND]) {
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            int dist = cheb(me.x, me.y, q.x, q.y);
            if (dist < 2 || dist > e.R.range[WIND] || !e.passable(q.x, q.y)) continue;
            if (safe_tornado(e, me, q.x, q.y)) return player::tornado(q.x, q.y);
        }
    }
    Direct direct = best_direct(g);
    if (direct.kill || direct.dealt >= 15 || direct.saved >= 12) return direct.action;
    int primary_dist = cheb(me.x, me.y, primary.x, primary.y);
    if (e.R.team_count != 2 && !me.charging && primary_dist >= 5 && primary_dist <= 9 && me.energy(BOLT) >= 4)
        return player::charge();

    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        int dist = cheb(me.x, me.y, q.x, q.y);
        if (me.energy(WATER) >= e.R.cost[WATER] && !me.charging && dist <= e.R.range[WATER] &&
            (e.R.team_count == 2 ? (q.root == 0 || q.root > dist)
                                 : (dist <= 4 || q.root > dist || q.stun > dist || q.chan_el >= 0 || q.charging ||
                                    q.hp <= e.R.water_hit_damage + (q.root > 0 ? e.R.shatter_damage : 0)))) {
            auto [x, y] = aim_cell(e, me, q, dist);
            if (cheb(me.x, me.y, x, y) <= e.R.range[WATER] && safe_waterball(e, me, x, y)) {
                Value action = player::waterball(x, y);
                if (safe_delayed(g, action)) return action;
            }
        }
        if (me.energy(FIRE) >= e.R.flame_cost && !me.charging && q.root == 0) {
            int d = line_dir(e, me.x, me.y, q.x, q.y, e.R.flame_range);
            if (d >= 0 && safe_flame(e, me, d)) return player::flame(d);
        }
        if (me.energy(FIRE) >= e.R.cost[FIRE] && !me.charging && dist <= e.R.range[FIRE] &&
            (e.R.team_count == 2 ? (q.root == 0 || q.root > dist)
                                 : (dist <= 3 || q.root > dist || q.stun > dist || q.chan_el >= 0 || q.charging ||
                                    q.hp <= e.R.fire_hit_damage + (q.root > 0 ? e.R.shatter_damage : 0)))) {
            auto [x, y] = aim_cell(e, me, q, dist);
            if (cheb(me.x, me.y, x, y) <= e.R.range[FIRE] && safe_fireball(e, me, x, y)) {
                Value action = player::fireball(x, y);
                if (safe_delayed(g, action)) return action;
            }
        }
    }
    if (!me.charging && me.energy(FIRE) < 4 && me.energy(WATER) >= 2 && me.energy(BOLT) >= 4 &&
        cheb(me.x, me.y, primary.x, primary.y) <= 9) return player::charge();
    for (int s : enemies) {
        const Player& q = e.players[static_cast<size_t>(s)];
        int dist = cheb(me.x, me.y, q.x, q.y);
        if (me.energy(BOLT) >= e.R.cost[BOLT] && !me.charging && dist <= e.R.range[BOLT] &&
            (((e.R.team_count == 2 || dist <= 4) && me.energy(FIRE) < e.R.cost[FIRE]) || q.root > e.R.bolt_delay ||
             q.stun > e.R.bolt_delay || q.chan_el >= 0 || q.charging ||
             q.hp <= e.R.strike_damage + (q.root > 0 ? e.R.shatter_damage : 0))) {
            auto [x, y] = aim_cell(e, me, q, e.R.bolt_delay);
            if (cheb(me.x, me.y, x, y) <= e.R.range[BOLT] && safe_water_strike_at(e, me, x, y)) {
                Value action = player::strike(x, y);
                if (safe_delayed(g, action)) return action;
            }
        }
    }
    if (direct.dealt >= 3 && !me.charging) return direct.action;

    if (!me.charging && me.energy(BOLT) >= e.R.chain_cost) {
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            if (cheb(me.x, me.y, q.x, q.y) > e.R.chain_range) continue;
            int close = 0;
            for (int other : enemies)
                if (cheb(q.x, q.y, e.players[static_cast<size_t>(other)].x, e.players[static_cast<size_t>(other)].y) <= e.R.chain_jump)
                    ++close;
            if ((close >= 2 || q.hp <= e.R.chain_damage) && safe_water_strike_at(e, me, q.x, q.y))
                return player::chain(s);
        }
    }
    bool enemy_fire = false;
    for (int s : enemies) enemy_fire = enemy_fire || e.players[static_cast<size_t>(s)].energy(FIRE) > 0;
    if (!me.charging && direct.dealt > 0 && me.energy(FIRE) < 4 && me.energy(BOLT) < 4 &&
        (direct.skill != SK_JET || me.energy(WATER) > 6 || !enemy_fire)) return direct.action;
    if (!me.charging && me.energy(ICE) > 0)
        for (int s : enemies) {
            const Player& q = e.players[static_cast<size_t>(s)];
            bool setup = q.wet > 0 || q.stun > e.R.freeze_delay || q.chan_el >= 0 || q.charging;
            if (!setup || q.root > 0 || q.root_safe > 1 || cheb(me.x, me.y, q.x, q.y) > e.R.range[ICE]) continue;
            auto [x, y] = aim_cell(e, me, q, e.R.freeze_delay);
            if (cheb(me.x, me.y, x, y) <= e.R.range[ICE] && safe_freeze(e, me, x, y)) {
                Value action = player::freeze(x, y, 1);
                if (safe_delayed(g, action)) return action;
            }
        }
    return player::idle();
}

int encoded_target(int word) {
    int target = (word & 15) - 1;
    return target;
}

int choose_focus(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    auto valid = [&](int seat) {
        return seat >= 0 && seat < static_cast<int>(e.players.size()) && e.players[static_cast<size_t>(seat)].alive &&
               e.players[static_cast<size_t>(seat)].team != me.team;
    };
    int previous = encoded_target(g.board.mine());
    if (!valid(previous)) previous = -1;
    int suggested = -1;
    for (int slot = 0; slot < e.R.team_size; ++slot) {
        if (slot == g.board.my_slot()) continue;
        int candidate = encoded_target(g.board.get(slot));
        if (valid(candidate)) {
            suggested = candidate;
            break;
        }
    }
    int best = -1, best_score = 1000000;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == me.team) continue;
        int score = q.hp * 2 + cheb(me.x, me.y, q.x, q.y) * 9 - (q.root > 0 ? 18 : 0);
        if (q.seat == suggested) score -= 30;
        if (q.seat == previous) score -= 55;
        if (q.hp <= 35) score -= 15;
        if (score < best_score) {
            best_score = score;
            best = q.seat;
        }
    }
    return best;
}

Value steer_own(const player::Game& g, const Player& target) {
    const Engine& e = g.e;
    const Player& me = g.self();
    for (const Tornado& t : e.tornadoes) {
        if (t.owner != g.me || cheb(me.x, me.y, t.x, t.y) > e.R.steer_range) continue;
        bool escape = !safe_tornado(e, me, t.x, t.y);
        if (t.heading >= 0) {
            int nx = t.x + DX[t.heading], ny = t.y + DY[t.heading];
            escape = escape || !e.passable(nx, ny) || !safe_tornado(e, me, nx, ny);
        }
        int best = -1, best_dist = escape ? 10000 : cheb(t.x, t.y, target.x, target.y);
        for (int d = 0; d < 4; ++d) {
            int nx = t.x + DX[d], ny = t.y + DY[d];
            if (!e.passable(nx, ny) || !safe_tornado(e, me, nx, ny)) continue;
            int dd = cheb(nx, ny, target.x, target.y);
            if (dd < best_dist) {
                best_dist = dd;
                best = d;
            }
        }
        if (best >= 0 && (escape || t.heading < 0 || (t.heading != best && e.tick % 6 == 0))) return player::steer(best);
    }
    return player::idle();
}

int side_orb_goal(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    if (energy_total(me) >= 24) return -1;
    int best = -1, best_dist = 7;
    for (int i = 0; i < static_cast<int>(e.side_orbs.size()); ++i) {
        const SideOrb& orb = e.side_orbs[static_cast<size_t>(i)];
        if (!orb.here) continue;
        int dist = cheb(me.x, me.y, orb.x, orb.y);
        if (dist >= best_dist) continue;
        bool claimed = false;
        for (const Player& p : e.players) {
            if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
            int other = cheb(p.x, p.y, orb.x, orb.y);
            if (other < dist || (other == dist && p.slot < me.slot)) claimed = true;
        }
        if (!claimed) {
            best = i;
            best_dist = dist;
        }
    }
    return best;
}

bool orb_mine(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    int my_dist = cheb(me.x, me.y, e.orb_x(), e.orb_y());
    for (const Player& p : e.players) {
        if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
        int d = cheb(p.x, p.y, e.orb_x(), e.orb_y());
        if (d < my_dist || (d == my_dist && p.slot < me.slot)) return false;
        int word = g.board.get(p.slot);
        int x = (word >> 4) & 31, y = (word >> 9) & 31;
        int kind = (word >> 14) & 3, intent = (word >> 16) & 7;
        if (kind == 2 && intent == 6 && x == e.orb_x() && y == e.orb_y() && d <= my_dist) return false;
    }
    return true;
}

}  // namespace

Value decide_action(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    track_players(e);
    if (me.stun > 1) return player::idle();
    if (me.cd <= 1 && me.energy(ICE) >= e.R.cost[ICE] && (me.root > 0 || threat(e, me.x, me.y) >= 250)) {
        int best_dir = -1, best_saved = 9;
        for (int d = 0; d < 4; ++d) {
            if (e.shield_cells(me.x, me.y, d).empty()) continue;
            int saved = defense_saved(g, player::shield(d));
            if (saved > best_saved) {
                best_saved = saved;
                best_dir = d;
            }
        }
        if (best_dir >= 0) return player::shield(best_dir);
    }
    if (me.cd <= 1 && me.energy(WATER) >= e.R.cost[WATER] && me.burning >= 10 && me.hp > 25 &&
        safe_waterball(e, me, me.x, me.y, false)) return player::waterball(me.x, me.y);
    if (me.cd <= 1 && me.energy(WIND) >= 2) {
        for (const Shot& s : e.shots) {
            if ((s.skill != SK_FIREBALL && s.skill != SK_WATERBALL && s.skill != SK_ICEBALL) ||
                s.t1 > e.tick + 2 || e.players[static_cast<size_t>(s.owner)].team == me.team) continue;
            int power = s.skill == SK_FIREBALL ? e.R.gust_block_fireball : e.R.gust_block_waterball;
            auto [x, y] = e.ball_at(s, e.tick);
            if (me.energy(WIND) >= power && cheb(me.x, me.y, x, y) <= e.R.gust_radius(power) &&
                safe_gust(e, me, power)) return player::gust(power);
        }
    }
    if (me.cd <= 1 && me.energy(WIND) > 0) {
        for (const Shot& s : e.shots) {
            if (s.skill != SK_SPEAR || e.players[static_cast<size_t>(s.owner)].team == me.team) continue;
            int charge = (s.dmg - e.R.spear_damage_base + e.R.spear_damage_per - 1) / e.R.spear_damage_per;
            if (charge < 1 || charge > e.R.gust_max || me.energy(WIND) < charge || !safe_gust(e, me, charge)) continue;
            auto [x, y] = s.at(s.pos);
            if (cheb(me.x, me.y, x, y) <= e.R.gust_radius(charge)) return player::gust(charge);
        }
    }
    if (me.cd <= 1 && me.energy(WIND) > 0) {
        for (const Tornado& t : e.tornadoes) {
            if (e.players[static_cast<size_t>(t.owner)].team == me.team || t.next_move > e.tick + 5) continue;
            int dist = cheb(me.x, me.y, t.x, t.y);
            int power = dist <= 1 ? 1 : dist <= 2 ? 3 : 6;
            if (dist <= e.R.gust_radius(power) && me.energy(WIND) >= power && safe_gust(e, me, power))
                return player::gust(power);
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

    if (e.R.team_count != 2 && stagnant >= 2 && previous_move >= 0 && std::max(me.move_cd, me.root) <= 2) {
        int best = -1, best_score = 1000000;
        for (int d = 0; d < 4; ++d) {
            if (d == previous_move) continue;
            int x = me.x + DX[d], y = me.y + DY[d];
            if (!e.passable(x, y) || e.player_at(x, y) >= 0 || hot(e, x, y)) continue;
            int score = threat(e, x, y) * 8;
            if (focus_target >= 0) {
                const Player& target = e.players[static_cast<size_t>(focus_target)];
                score += cheb(x, y, target.x, target.y) * 10;
            }
            for (const Player& ally : e.players)
                if (ally.alive && ally.team == me.team && ally.seat != me.seat)
                    score += std::abs(cheb(x, y, ally.x, ally.y) - 4) * 2;
            if (score < best_score) {
                best_score = score;
                best = d;
            }
        }
        if (best >= 0) return player::move(best);
    }

    bool bolt_risk = false;
    for (const Player& q : e.players)
        if (q.alive && q.team != me.team && (q.energy(BOLT) > 0 || q.charging)) bolt_risk = true;
    if (bolt_risk && e.is_water(me.x, me.y) && std::max(me.move_cd, me.root) <= 2) {
        int dry = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return !e.is_water(x, y); });
        if (dry >= 0) return player::move(dry);
    }

    int orb_dist = cheb(me.x, me.y, e.orb_x(), e.orb_y());
    bool orb_urgent = orb_mine(g) && e.R.team_count <= 4 && std::max(me.move_cd, me.root) <= 2 &&
                      ((e.orb_here && orb_dist <= 6) || (!e.orb_here && e.orb_next - e.tick <= 12 && orb_dist <= 4));
    if (orb_urgent) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return x == e.orb_x() && y == e.orb_y(); });
        if (d >= 0) return player::move(d);
    }

    const Player* anchor = nullptr;
    int anchor_dist = 1000;
    for (const Player& ally : e.players) {
        if (!ally.alive || ally.team != me.team || ally.seat == me.seat) continue;
        int d = cheb(me.x, me.y, ally.x, ally.y);
        if (d < anchor_dist) {
            anchor_dist = d;
            anchor = &ally;
        }
    }
    if (e.R.team_count != 2 && anchor && anchor_dist > 5) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) {
            return cheb(x, y, anchor->x, anchor->y) <= 3;
        });
        if (d >= 0) return player::move(d);
    }

    if (me.energy(WIND) >= e.R.steer_cost) {
        std::vector<int> visible_enemies = enemies_of(e, me);
        if (!visible_enemies.empty()) {
            const Player& target = e.players[static_cast<size_t>(visible_enemies.front())];
            Value steer = steer_own(g, target);
            if (!steer.obj_val.empty()) return steer;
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

    int need = needed_element(e, me);
    if (me.chan_el >= 0 && (dist > 6 || me.energy(me.chan_el) < 4)) return player::idle();
    if (need >= 0) {
        if (e.source_near(need, me.x, me.y)) return player::draw(need);
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return e.source_near(need, x, y); });
        if (d >= 0) return player::move(d);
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
    bool orb_goal = orb_mine(g) && (e.orb_here || (e.R.team_count == 2 && e.tick < 100) ||
                                   e.orb_next - e.tick < orb_lead || (me.hp < 65 && e.orb_next - e.tick < 60));
    if (orb_goal && (me.x != e.orb_x() || me.y != e.orb_y())) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return x == e.orb_x() && y == e.orb_y(); });
        if (d >= 0 && (dist > 3 || (e.orb_here && e.R.team_count <= 4))) return player::move(d);
    }
    if (e.R.team_count != 2 && anchor && anchor_dist < 2 && dist > 2) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) {
            int away = cheb(x, y, anchor->x, anchor->y);
            return away >= 3 && away <= 5;
        });
        if (d >= 0) return player::move(d);
    }
    int side_goal = side_orb_goal(g);
    if (side_goal >= 0 && dist > 2) {
        const SideOrb& orb = e.side_orbs[static_cast<size_t>(side_goal)];
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) { return x == orb.x && y == orb.y; });
        if (d >= 0) return player::move(d);
    }
    int engage_range = e.R.team_count == 2 ? 4 : 3;
    if (dist > engage_range) {
        int d = first_step(e, me.x, me.y, g.team, [&](int x, int y) {
            return cheb(x, y, target.x, target.y) <= engage_range;
        });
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

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    perspective_team = me.team;
    if (previous_move >= 0 && g.me < static_cast<int>(old_x.size())) {
        if (me.x == old_x[static_cast<size_t>(g.me)] && me.y == old_y[static_cast<size_t>(g.me)]) ++stagnant;
        else stagnant = 0;
    } else if (previous_move < 0) {
        stagnant = 0;
    }
    team_danger.clear();
    for (const Player& p : e.players) {
        if (!p.alive || p.team != me.team || p.seat == me.seat) continue;
        int word = g.board.get(p.slot);
        if (((word >> 14) & 3) != 1) continue;
        int x = (word >> 4) & 31, y = (word >> 9) & 31;
        if (e.inside(x, y)) team_danger.emplace_back(x, y);
    }
    focus_target = choose_focus(g);
    leave_orb = e.orb_here && !orb_mine(g);
    Value action = decide_action(g);
    previous_move = action.find("move") ? dir_from(action.get_string("move", "")) : -1;

    int x = 0, y = 0, kind = 0, intent = 0;
    if (focus_target >= 0 && focus_target < static_cast<int>(e.players.size())) {
        x = e.players[static_cast<size_t>(focus_target)].x;
        y = e.players[static_cast<size_t>(focus_target)].y;
    }
    if (const Value* cast = action.find("cast")) {
        int skill = skill_from(cast->str_val);
        if (action.find("x") && action.find("y")) {
            x = static_cast<int>(action.get_int("x", x));
            y = static_cast<int>(action.get_int("y", y));
        }
        if (skill == SK_WATERBALL || skill == SK_RAIN) {
            kind = 1;
            intent = 2;
        } else if (skill == SK_STRIKE || skill == SK_SPEAR) {
            kind = 1;
            intent = 3;
        } else if (skill == SK_CHAIN) {
            intent = 3;
        } else if (skill == SK_FREEZE) {
            kind = 1;
            intent = 4;
        } else if (skill == SK_FIREBALL || skill == SK_TORNADO) {
            kind = 1;
        } else if (skill == SK_GUST) {
            x = me.x;
            y = me.y;
            kind = 1;
        }
    } else if (action.find("charge")) {
        intent = 3;
    } else if (const Value* mv = action.find("move")) {
        int d = dir_from(mv->str_val);
        bool escaping = hot(e, me.x, me.y) || threat(e, me.x, me.y) >= 250;
        bool orb_window = orb_mine(g) && (e.orb_here || e.orb_next - e.tick < 35 ||
                                         (e.R.team_count == 2 && e.tick < 100));
        if (escaping && d >= 0) {
            x = me.x + DX[d];
            y = me.y + DY[d];
            kind = 2;
            intent = 5;
        } else if (orb_window) {
            x = e.orb_x();
            y = e.orb_y();
            kind = 2;
            intent = 6;
        } else if (side_orb_goal(g) >= 0) {
            const SideOrb& orb = e.side_orbs[static_cast<size_t>(side_orb_goal(g))];
            x = orb.x;
            y = orb.y;
            kind = 2;
            intent = 6;
        } else {
            intent = 1;
        }
    }
    unsigned target = focus_target >= 0 && focus_target < 15 ? static_cast<unsigned>(focus_target + 1) : 0u;
    x = std::max(0, std::min(31, x));
    y = std::max(0, std::min(31, y));
    unsigned word = target | (static_cast<unsigned>(x) << 4) | (static_cast<unsigned>(y) << 9) |
                    (static_cast<unsigned>(kind) << 14) | (static_cast<unsigned>(intent) << 16);
    g.board.set(word);
    return action;
}
