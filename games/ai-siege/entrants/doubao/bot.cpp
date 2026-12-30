// AI Siege starter program: a small, complete example of the unit protocol. Copy it to submission/bot.cpp and make
// it yours.
//
// In a battle every unit and every turret is its own process running `bot --unit`. The organizer's unit host talks to
// each one with one JSON line each way (protocol siege-unit-1):
//
//   host -> {"t":"init","proto":"siege-unit-1","self":{...},"rules":{...}}   you -> {"t":"ready"}
//   host -> {"t":"obs","turn":N,"obs":{...}}                                  you -> {"t":"act","turn":N,"act":{...}}
//   host -> {"t":"end"}                                                       you exit
//
// self.program is the program name your plan gave this unit or turret, self.params its params from the plan. An act
// may include "move":[x,y] (units only), "say":"text" and one weapon order per decision:
//   gun or rocket: {"fire":true,"aimAt":[x,y],"layer":"ground"} (use "air" for guns that can hit jets)
//   autocannon:    {"fire":true,"aimAt":[x,y],"layer":"air"} (use "ground" against ground vehicles)
//   missile:       {"fire":true,"aimAt":[x,y],"layer":"air","target":5001} (visible enemy on that layer)
//   mech:          {"fire":true,"target":0} (visible enemy ground unit or building)
//   interceptor:   {"fire":true,"intercept":8} (visible enemy missile, rocket or bomb id)
// The autocannon uses the same orders on a tower and on a gun truck. Neither can damage buildings.
// A gun can turn with just aimAt. Without fire it will not shoot. Bomb release is independent.
// Jets set "throttle" to an integer target speed in units/tick (jet.min_speed through jet.speed).
// self.throttle starts at jet.min_speed and persists even when a bomb lowers self.speedLimit.
// Unit positions are world units (init.rules.world.cell per cell). Building x, y and size are cells.
// A late answer gives no new orders. Previous movement and throttle still apply.
//
// Two optional examples, disabled by default:
//   * Give a sentry and a guard "params":{"team_memory":true}. A sentry can say and write
//     "remember":{"slot":0,"text":"e 39000 23000"} together. Next turn, obs.memory lists your side's
//     nonempty slots as {slot,text,from,tick}. The referee adds from and tick. The lowest writer id wins
//     a same-slot tie. Reports outlive their writers, so guards check the timestamp. Empty text clears a slot.
//   * Deploy {"type":"jet","x":3,"y":12,"program":"assault","bomb":true,"params":{"auto_bomb":true}}.
//     While self.bomb is true this jet can issue "dropBomb":true once, at its current position. It keeps
//     firing rockets, and self.speedLimit rises after release. Guard jets can use the same parameter.
//
// Programs here: assault (attacking units), guard (defending units), sentry (turrets). A name this program does not
// know falls back to the one for its kind. Without --unit there is nothing to do: plans are JSON files.
#include <algorithm>
#include <climits>
#include <cstdio>
#include <iostream>
#include <queue>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"  // siege::Rules (reads the rules object), type names, isqrt; it includes json.hpp (sj::Value)

using namespace siege;

namespace {

struct Seen {  // a unit in obs.units
    int id = 0, type = -1, hp = 1;
    bool enemy = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
};

struct Building {  // a building in obs.buildings (cells)
    int id = 0, type = -1, x = 0, y = 0, size = 1;
};

class Brain {
public:
    void init(const sj::Value& msg) {
        if (const sj::Value* rv = msg.find("rules")) R_ = Rules::from_json(*rv);
        if (const sj::Value* sv = msg.find("self")) self_ = *sv;
        const std::string type = self_.get_string("type", "");
        turret_ = find_name(B_NAMES, B_COUNT, type) >= 0;
        attack_ = self_.get_string("side", "defense") == "attack";
        unit_ = find_name(U_NAMES, U_COUNT, type);
        weapon_ = turret_ ? find_name(B_NAMES, B_COUNT, type) : find_name(B_NAMES, B_COUNT, self_.get_string("module", ""));
        program_ = self_.get_string("program", "default");
        if (turret_) program_ = "sentry";
        post_x_ = self_.get_int("x", 0);
        post_y_ = self_.get_int("y", 0);
        const int W = R_.map.w, H = R_.map.h;
        rocks_.assign(static_cast<size_t>(W * H), 0);
        for (const Rect& r : R_.map.rocks)
            for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x) rocks_[static_cast<size_t>(y * W + x)] = 1;
        peaks_.assign(rocks_.size(), 0);
        for (const Rect& r : R_.map.peaks)
            for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x) peaks_[static_cast<size_t>(y * W + x)] = 1;
        const sj::Value* params = self_.find("params");
        auto point = [](const sj::Value* v, int& px, int& py, int w, int h) {
            int64_t a = 0, b = 0;
            if (!v || !v->is_array() || v->a.size() < 2 || !v->a[0].as_int(a) || !v->a[1].as_int(b)) return false;
            if (a < 0 || b < 0 || a >= w || b >= h) return false;
            px = static_cast<int>(a);
            py = static_cast<int>(b);
            return true;
        };
        goal_x_ = R_.map.core_x;
        goal_y_ = R_.map.core_y;
        if (params) {
            int gx = 0, gy = 0;
            if (point(params->find("goal"), gx, gy, W, H)) {
                goal_x_ = gx;
                goal_y_ = gy;
                custom_goal_ = true;
            }
            const sj::Value* bt = params->find("bomb_target");
            if (!bt) bt = params->find("bomb_point");
            bomb_target_ = point(bt, bomb_x_, bomb_y_, W, H);
            if (const sj::Value* targets = params->find("targets"); targets && targets->is_array()) {
                for (const sj::Value& tv : targets->a) {
                    int64_t id = 0;
                    int tx = 0, ty = 0;
                    if (tv.as_int(id)) focus_ids_.push_back(static_cast<int>(id));
                    else if (point(&tv, tx, ty, W, H)) focus_cells_.push_back({tx, ty});
                }
            }
            if (const sj::Value* rt = params->find("route"); rt && rt->is_array()) {
                for (const sj::Value& rv : rt->a) {
                    int rx = 0, ry = 0;
                    if (point(&rv, rx, ry, W, H)) route_.push_back({rx, ry});
                }
            }
        }
        const int cs = R_.b[B_CORE].size;
        to_core_ = custom_goal_ ? make_field(goal_x_, goal_y_, goal_x_ + 1, goal_y_ + 1, rocks_)
                                : make_field(goal_x_, goal_y_, goal_x_ + cs, goal_y_ + cs, rocks_);
        // "via" remains compatible with the starter.  It may also be a list of one point;
        // explicit air routes use "route": [[x,y], ...].
        const sj::Value* via = params ? params->find("via") : nullptr;
        int vx = 0, vy = 0;
        if (point(via, vx, vy, W, H)) {
            via_ = true;
            via_x_ = vx;
            via_y_ = vy;
            to_via_ = make_field(via_x_, via_y_, via_x_ + 1, via_y_ + 1, rocks_);
        }
        role_ = program_;
        if (params) {
            if (const sj::Value* mode = params->find("mode"); mode && mode->is_string()) role_ = mode->s;
        }
        breach_ = role_ != "escort" && role_ != "aa" && role_ != "air_escort" && role_ != "guard";
        escort_ = role_ == "escort" || role_ == "aa" || role_ == "air_escort";
        if (params) {
            const sj::Value* ar = params->find("air_route");
            air_route_ = ar && ar->is_bool() && ar->b;
        }
        standoff_ = param("standoff", unit_ == U_MECH ? 1350 : 5000);
        if (unit_ == U_JET) build_air_route();
        ready_ = true;
    }

    sj::Value act(const sj::Value& obs) {
        if (!ready_) return sj::Value::object();  // init failed (see stderr): do nothing rather than crash
        if (const sj::Value* sv = obs.find("self")) self_ = *sv;
        tick_ = obs.get_int("tick", 0);
        read(obs);
        sj::Value a = sj::Value::object();
        int objective = -1;
        if (turret_) sentry(a);
        else if (!attack_) guard(a);
        else objective = assault(a);
        if (weapon_ == B_INTERCEPTOR) intercept(obs, a);
        else order(pick(objective), a);
        const auto* loaded = self_.find("bomb");
        if (unit_ == U_JET && loaded && loaded->is_bool() && loaded->b && (enabled("auto_bomb") || bomb_target_) && over_target())
            a.set("dropBomb", sj::Value::boolean(true));
        return a;
    }

private:
    Rules R_;
    sj::Value self_;
    std::string program_;
    bool ready_ = false, turret_ = false, attack_ = false;
    int unit_ = -1, weapon_ = -1;  // unit type; the turret type for turrets and gun trucks (they fire like that turret)
    i64 tick_ = 0, post_x_ = 0, post_y_ = 0;
    std::vector<Seen> seen_;
    std::vector<Building> buildings_;
    i64 heard_x_ = 0, heard_y_ = 0, heard_tick_ = -1000;  // last enemy position a teammate reported ("e x y")
    std::vector<char> rocks_, peaks_;
    std::vector<int> to_core_, to_via_, air_field_, route_field_;
    bool via_ = false;
    int via_x_ = 0, via_y_ = 0;
    std::string role_;
    bool breach_ = false, escort_ = false;
    bool air_route_ = false;
    i64 standoff_ = 5000;
    bool custom_goal_ = false;
    int goal_x_ = 0, goal_y_ = 0;
    std::vector<int> focus_ids_;
    std::vector<std::pair<int, int>> focus_cells_, route_;
    size_t route_index_ = 0;
    int route_goal_x_ = -1, route_goal_y_ = -1;
    int air_goal_x_ = -1, air_goal_y_ = -1;
    i64 last_air_replan_ = -10000;
    bool bomb_target_ = false;
    int bomb_x_ = 0, bomb_y_ = 0;
    size_t air_path_index_ = 0;
    i64 last_air_turn_ = -1;

    i64 x() const { return self_.get_int(turret_ ? "cx" : "x", 0); }
    i64 y() const { return self_.get_int(turret_ ? "cy" : "y", 0); }
    i64 dist2(i64 px, i64 py) const { return (px - x()) * (px - x()) + (py - y()) * (py - y()); }
    i64 param(const char* key, i64 fallback) const {
        const sj::Value* p = self_.find("params");
        return p ? p->get_int(key, fallback) : fallback;
    }
    bool enabled(const char* key) const {
        const auto* p = self_.find("params");
        const auto* v = p ? p->find(key) : nullptr;
        return v && v->is_bool() && v->b;
    }
    const int* damage() const { return weapon_ >= 0 ? R_.b[weapon_].damage : R_.u[std::max(0, unit_)].damage; }
    i64 range() const { return self_.get_int("range", weapon_ >= 0 ? R_.b[weapon_].range : R_.u[unit_].range); }
    i64 cell_center(int c) const { return static_cast<i64>(c) * R_.cell + R_.cell / 2; }
    // Squared distance from (px, py) to a building's rectangle; the engine measures reach the same way.
    i64 rect_dist2(int bx, int by, int size, i64 px, i64 py) const {
        const i64 x0 = bx * R_.cell, x1 = (bx + size) * R_.cell, y0 = by * R_.cell, y1 = (by + size) * R_.cell;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0), dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }
    i64 core_dist2(i64 px, i64 py) const { return rect_dist2(R_.map.core_x, R_.map.core_y, R_.b[B_CORE].size, px, py); }

    // The impact point stays fixed. Predict where ground units will be when the bomb lands.
    bool over_target() const {
        const auto& bomb = R_.u[U_JET].bomb;
        if (bomb_target_) {
            const i64 range = param("drop_range", 2200);
            const i64 tx = bomb_x_ * R_.cell, ty = bomb_y_ * R_.cell;
            const i64 dx = std::max<i64>({tx - x(), x() - (tx + R_.cell), 0});
            const i64 dy = std::max<i64>({ty - y(), y() - (ty + R_.cell), 0});
            return dx * dx + dy * dy <= range * range;
        }
        const i64 radius2 = bomb.splash * bomb.splash;
        for (const Seen& u : seen_)
            if (u.enemy && u.type >= 0 && bomb.damage[u.type] > 0 &&
                dist2(u.x + u.vx * bomb.fall_ticks, u.y + u.vy * bomb.fall_ticks) <= radius2) return true;
        if (attack_)
            for (const Building& b : buildings_)
                if (rect_dist2(b.x, b.y, b.size, x(), y()) <= radius2) return true;
        return false;
    }

    void read(const sj::Value& obs) {
        seen_.clear();
        buildings_.clear();
        const std::string mine = turret_ ? "defense" : self_.get_string("side", "");
        if (const sj::Value* ul = obs.find("units"))
            for (const sj::Value& u : ul->a) {
                Seen s;
                s.id = static_cast<int>(u.get_int("id", 0));
                s.type = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                s.hp = static_cast<int>(u.get_int("hp", 1));
                s.enemy = u.get_string("side", "") != mine;
                s.x = u.get_int("x", 0);
                s.y = u.get_int("y", 0);
                s.vx = u.get_int("vx", 0);
                s.vy = u.get_int("vy", 0);
                seen_.push_back(s);
            }
        if (const sj::Value* bl = obs.find("buildings"))
            for (const sj::Value& b : bl->a) {
                Building v;
                v.id = static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                buildings_.push_back(v);
            }
        // A newly spawned guard can still read an earlier alert. A fresh say takes precedence.
        const auto* board = obs.find("memory");
        if (board && program_ == "guard" && enabled("team_memory")) {
            for (const auto& entry : board->a) {
                const i64 when = entry.get_int("tick", -1);
                if (entry.get_int("slot", -1) != 0 || when < 0 || when >= tick_ || when <= heard_tick_) continue;
                std::istringstream text(entry.get_string("text", ""));
                std::string kind;
                i64 ex, ey;
                if (text >> kind >> ex >> ey && kind == "e" && ex >= 0 && ex < R_.map.w * R_.cell &&
                    ey >= 0 && ey < R_.map.h * R_.cell) {
                    heard_x_ = ex;
                    heard_y_ = ey;
                    heard_tick_ = when;  // guard() ignores reports more than two seconds old
                }
            }
        }
        if (const sj::Value* inbox = obs.find("inbox"))
            for (const sj::Value& m : inbox->a) {
                long long ex = 0, ey = 0;
                if (std::sscanf(m.get_string("text", "").c_str(), "e %lld %lld", &ex, &ey) == 2) {
                    heard_x_ = ex;
                    heard_y_ = ey;
                    heard_tick_ = tick_;
                }
            }
    }

    // Steps to the goal rectangle (cells [x0,x1) x [y0,y1)) from every cell, -1 where it cannot be reached. Breadth
    // first, 8 directions; a diagonal step may not cut the corner of a blocked cell.
    std::vector<int> make_field(int x0, int y0, int x1, int y1, const std::vector<char>& blocked) const {
        const int W = R_.map.w, H = R_.map.h;
        std::vector<int> d(static_cast<size_t>(W * H), -1), queue;
        for (int y = std::max(0, y0); y < std::min(H, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(W, x1); ++x) {
                d[static_cast<size_t>(y * W + x)] = 0;
                queue.push_back(y * W + x);
            }
        for (size_t k = 0; k < queue.size(); ++k) {
            const int c = queue[k], cx = c % W, cy = c / W;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    const size_t n = static_cast<size_t>(ny * W + nx);
                    if (d[n] >= 0 || blocked[n]) continue;
                    if (dx && dy && (blocked[static_cast<size_t>(cy * W + nx)] || blocked[static_cast<size_t>(ny * W + cx)])) continue;
                    d[n] = d[static_cast<size_t>(c)] + 1;
                    queue.push_back(static_cast<int>(n));
                }
        }
        return d;
    }

    int building_at(int cx, int cy) const {
        for (const Building& b : buildings_)
            if (cx >= b.x && cx < b.x + b.size && cy >= b.y && cy < b.y + b.size) return b.id;
        return -1;
    }

    // Where to drive: up to three cells down the field. Stops before a building in the way and names it as `blocker`
    // when it is the very next cell.
    void step(const std::vector<int>& f, const std::vector<char>& blocked, i64& mx, i64& my, int& blocker) const {
        const int W = R_.map.w, H = R_.map.h;
        const bool melee = unit_ == U_MECH && attack_;
        int cx = static_cast<int>(std::max<i64>(0, std::min<i64>(W - 1, x() / R_.cell)));
        int cy = static_cast<int>(std::max<i64>(0, std::min<i64>(H - 1, y() / R_.cell)));
        mx = x();
        my = y();
        blocker = -1;
        for (int s = 0; s < 3; ++s) {
            const int current = f[static_cast<size_t>(cy * W + cx)];
            int best = current < 0 ? INT_MAX : current, best_pref = 99, bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((!dx && !dy)) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy && (blocked[static_cast<size_t>(cy * W + nx)] || blocked[static_cast<size_t>(ny * W + cx)])) continue;
                    const int v = f[static_cast<size_t>(ny * W + nx)];
                    if (v < 0 || (current >= 0 && v >= current)) continue;
                    int pref = dx == 1 && dy == 0 ? 0 : (dx == 1 ? 1 : (dx == 0 ? 2 : 3));
                    if (melee && (!dx || !dy)) pref -= 2;
                    if (v < best || (v == best && pref < best_pref)) {
                        best = v;
                        best_pref = pref;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            int b = building_at(bx, by);
            if (melee && bx != cx && by != cy) {
                // A diagonal can touch a wall even when the destination cell is free.
                const int horizontal = building_at(bx, cy), vertical = building_at(cx, by);
                if (horizontal >= 0 || vertical >= 0) b = horizontal >= 0 ? horizontal : vertical;
            }
            if (b >= 0) {
                if (s == 0) blocker = b;
                break;
            }
            cx = bx;
            cy = by;
            mx = cell_center(cx);
            my = cell_center(cy);
        }
    }

    struct Shot {
        int id = -1;
        i64 ax = 0, ay = 0;
        bool air = false;
    };

    // Both sides move before the shot. Each pass estimates the flight time to
    // the previous prediction. Add any ticks spent reloading before launch.
    Shot predict(int id, i64 tx, i64 ty, i64 vx, i64 vy, bool air) const {
        i64 ax = tx, ay = ty;
        const i64 speed = self_.get_int("shotSpeed", weapon_ >= 0 ? R_.b[weapon_].shot_speed : R_.u[unit_].shot_speed);
        const i64 wait = std::clamp<i64>(self_.get_int("cooldown", 0) - 1, 0, R_.decision_ticks - 1);
        if (speed > 0 && (vx || vy)) {
            for (int pass = 0; pass < 3; ++pass) {
                const i64 flight = 1 + isqrt(dist2(ax, ay) - 1) / speed;
                ax = tx + vx * (wait + flight);
                ay = ty + vy * (wait + flight);
            }
        }
        ax = std::clamp(ax, -R_.air_margin, R_.map.w * R_.cell + R_.air_margin);
        ay = std::clamp(ay, -R_.air_margin, R_.map.h * R_.cell + R_.air_margin);
        // A predicted point can be beyond reach. Keep the direction but
        // submit a legal aim point. Rockets burst at that exact point.
        const i64 d2 = dist2(ax, ay);
        if (d2 > range() * range()) {
            const i64 d = 1 + isqrt(d2 - 1);
            ax = x() + (ax - x()) * range() / d;
            ay = y() + (ay - y()) * range() / d;
        }
        if (unit_ == U_JET) {
            const i64 dx = ax - x(), dy = ay - y();
            const i64 fx = self_.get_int("vx", 0), fy = self_.get_int("vy", 0);
            if (!in_fire_cone(fx, fy, dx, dy, R_.u[U_JET].fire_cone_deg)) return {};
        }
        return {id, ax, ay, air};
    }

    // Fire is a one-decision request. A cooling gun can still turn to track.
    void order(const Shot& shot, sj::Value& a) const {
        if (shot.id < 0) return;
        if (unit_ != U_MECH) a.set("aimAt", sj::ints({shot.ax, shot.ay}));
        if (self_.get_int("cooldown", 0) > R_.decision_ticks) return;
        a.set("fire", sj::Value::boolean(true));
        if (unit_ != U_MECH) a.set("layer", sj::Value::str(shot.air ? "air" : "ground"));
        if (unit_ == U_MECH || weapon_ == B_MISSILE) a.set("target", sj::Value::integer(shot.id));
    }

    // Choose the closest unlocked enemy round. A falling bomb can be
    // intercepted on its impact tick, but not afterwards.
    void intercept(const sj::Value& obs, sj::Value& a) const {
        const auto* rounds = obs.find("projectiles");
        const i64 cd = self_.get_int("cooldown", 0);
        if (!rounds || cd > R_.decision_ticks) return;
        const i64 speed = self_.get_int("shotSpeed", R_.b[B_INTERCEPTOR].shot_speed);
        int best = -1;
        i64 best_d = range() * range();
        for (const auto& p : rounds->a) {
            if (p.get_string("side", "") != (attack_ ? "defense" : "attack")) continue;
            const auto* lock = p.find("locked");
            if (lock && lock->is_bool() && lock->b) continue;
            const auto kind = p.get_string("kind", "");
            if (kind != "bomb" && kind != "rocket" && kind != "missile") continue;
            const i64 d = dist2(p.get_int("x", 0), p.get_int("y", 0));
            const int id = static_cast<int>(p.get_int("id", -1));
            if (d > best_d || (best >= 0 && d == best_d && id >= best)) continue;
            if (kind == "bomb" && tick_ + std::max<i64>(1, cd) + isqrt(d - 1) / speed > p.get_int("impactTick", 0)) continue;
            best = id;
            best_d = d;
        }
        if (best >= 0) {
            a.set("fire", sj::Value::boolean(true));
            a.set("intercept", sj::Value::integer(best));
        }
    }

    // A tower follows its plan. A vehicle chooses by damage per health left.
    // Attacking trucks escort first, while other attackers prefer the building
    // chosen by their route. Only use targets in this unit's current view.
    bool can_hit_buildings() const {
        if (unit_ == U_MECH || unit_ == U_TANK || unit_ == U_CAR || unit_ == U_JET) return true;
        return weapon_ >= 0 && R_.b[weapon_].damage_building > 0;
    }

    Shot building_shot(int id) const {
        for (const Building& b : buildings_) {
            if (b.id != id) continue;
            const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
            if (d2 > range() * range()) return {};
            const i64 half = b.size * R_.cell / 2;
            return predict(b.id, b.x * R_.cell + half, b.y * R_.cell + half, 0, 0, false);
        }
        return {};
    }

    Shot pick(int objective) const {
        const std::string pr = turret_ ? self_.get_string("priority", "nearest") : "";
        const int pr_type = find_name(U_NAMES, U_COUNT, pr);
        if (attack_ && breach_ && objective >= 0 && can_hit_buildings()) {
            int chosen = objective;
            if (unit_ == U_MECH) {
                const int shield = mech_core_blocker();
                if (shield >= 0) chosen = shield;
            }
            Shot shot = building_shot(chosen);
            if (shot.id >= 0) return shot;
        }
        Shot best;
        i64 best_score = -1, best_d = 0;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || damage()[u.type] <= 0) continue;
            const i64 d2 = dist2(u.x, u.y);
            if (d2 > range() * range()) continue;
            const Shot shot = predict(u.id, u.x, u.y, u.vx, u.vy, u.type == U_JET);
            if (shot.id < 0) continue;
            i64 score = damage()[u.type] * 1000LL / std::max(1, u.hp);
            if (pr == "nearest" || pr.empty()) score = 0;
            else if (pr == "weakest") score = 1000000 - u.hp;
            else if (pr_type >= 0) score = u.type == pr_type ? 1000000 : 0;
            // Mobile anti-air trucks stay with the column and prioritize jets.
            if (role_ == "aa" && u.type == U_JET) score += 2000000;
            if (best.id < 0 || score > best_score || (score == best_score && d2 < best_d)) {
                best = shot;
                best_score = score;
                best_d = d2;
            }
        }
        if (!attack_ || !can_hit_buildings()) return best;
        for (int id : focus_ids_) {
            Shot shot = building_shot(id);
            if (shot.id >= 0) return shot;
        }
        if (objective >= 0) {
            Shot shot = building_shot(objective);
            if (shot.id >= 0) return shot;
        }
        if (best.id >= 0 && !(breach_ && objective < 0)) return best;
        for (const Building& b : buildings_) {
            const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
            if (d2 > range() * range()) continue;
            const i64 half = b.size * R_.cell / 2;
            const Shot shot = predict(b.id, b.x * R_.cell + half, b.y * R_.cell + half, 0, 0, false);
            if (shot.id < 0) continue;
            if (best.id < 0 || d2 < best_d) {
                best = shot;
                best_d = d2;
            }
        }
        return best;
    }

    // ---- sentry (turrets): shoot the best target in range; once a second tell the side where the nearest enemy is
    void sentry(sj::Value& a) const {
        const Seen* near = nullptr;
        for (const Seen& u : seen_)
            if (u.enemy && (!near || dist2(u.x, u.y) < dist2(near->x, near->y))) near = &u;
        if (near && tick_ % R_.tick_rate < R_.decision_ticks) {
            const std::string report = "e " + std::to_string(near->x) + " " + std::to_string(near->y);
            a.set("say", sj::Value::str(report));
            if (enabled("team_memory") && R_.memory_slots > 0 && static_cast<int>(report.size()) <= R_.memory_slot_bytes) {
                sj::Value entry = sj::Value::object();
                entry.set("slot", sj::Value::integer(0));
                entry.set("text", sj::Value::str(report));
                a.set("remember", entry);
            }
        }
    }

    // Aircraft use a cell BFS over high mountains, with a one-cell safety
    // margin where possible.  The route is recomputed only when its destination
    // changes; this is cheap even for a new reinforcement's first turn.
    void build_air_route() {
        int gx = goal_x_, gy = goal_y_;
        if (bomb_target_) {
            gx = bomb_x_;
            gy = bomb_y_;
        } else if (!focus_cells_.empty()) {
            gx = focus_cells_.front().first;
            gy = focus_cells_.front().second;
        }
        replan_air(gx, gy);
    }

    void replan_air(int gx, int gy) {
        const int W = R_.map.w, H = R_.map.h;
        gx = std::clamp(gx, 0, W - 1);
        gy = std::clamp(gy, 0, H - 1);
        air_goal_x_ = gx;
        air_goal_y_ = gy;
        last_air_replan_ = tick_;
        std::vector<char> blocked = peaks_;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                if (!peaks_[static_cast<size_t>(y * W + x)]) continue;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx) {
                        int nx = x + dx, ny = y + dy;
                        if (nx >= 0 && ny >= 0 && nx < W && ny < H)
                            blocked[static_cast<size_t>(ny * W + nx)] = 1;
                    }
            }
        air_field_ = make_field(gx, gy, gx + 1, gy + 1, blocked);
        const int cx = std::clamp<int>(static_cast<int>(x() / R_.cell), 0, W - 1);
        const int cy = std::clamp<int>(static_cast<int>(y() / R_.cell), 0, H - 1);
        if (air_field_[static_cast<size_t>(cy * W + cx)] < 0) {
            blocked = peaks_;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    if (!peaks_[static_cast<size_t>(y * W + x)]) continue;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            int nx = x + dx, ny = y + dy;
                            if (nx >= 0 && ny >= 0 && nx < W && ny < H)
                                blocked[static_cast<size_t>(ny * W + nx)] = 1;
                        }
                }
            air_field_ = make_field(gx, gy, gx + 1, gy + 1, blocked);
        }
        if (air_field_[static_cast<size_t>(cy * W + cx)] < 0)
            air_field_ = make_field(gx, gy, gx + 1, gy + 1, peaks_);
    }

    void fly(sj::Value& a, i64 gx, i64 gy) {
        const int W = R_.map.w, H = R_.map.h;
        if (!route_.empty() && air_route_) {
            while (route_index_ < route_.size()) {
                const auto& p = route_[route_index_];
                if (dist2(cell_center(p.first), cell_center(p.second)) <= 1800 * 1800) ++route_index_;
                else {
                    gx = cell_center(p.first);
                    gy = cell_center(p.second);
                    break;
                }
            }
        } else if (!peaks_.empty()) {
            const int gcx = std::clamp<int>(static_cast<int>(gx / R_.cell), 0, W - 1);
            const int gcy = std::clamp<int>(static_cast<int>(gy / R_.cell), 0, H - 1);
            if ((gcx != air_goal_x_ || gcy != air_goal_y_) && tick_ - last_air_replan_ >= 15) replan_air(gcx, gcy);
            const int cx = std::clamp<int>(static_cast<int>(x() / R_.cell), 0, W - 1);
            const int cy = std::clamp<int>(static_cast<int>(y() / R_.cell), 0, H - 1);
            int cc = cy * W + cx;
            if (air_field_[static_cast<size_t>(cc)] >= 0) {
                int pcx = cx, pcy = cy;
                for (int step = 0; step < 1; ++step) {
                    const int cur = air_field_[static_cast<size_t>(pcy * W + pcx)];
                    int bx = -1, by = -1, best = cur;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            if ((!dx && !dy) || pcx + dx < 0 || pcy + dy < 0 || pcx + dx >= W || pcy + dy >= H) continue;
                            const int nx = pcx + dx, ny = pcy + dy;
                            if (dx && dy && (peaks_[static_cast<size_t>(pcy * W + nx)] || peaks_[static_cast<size_t>(ny * W + pcx)])) continue;
                            const int v = air_field_[static_cast<size_t>(ny * W + nx)];
                            if (v >= 0 && v < best) {
                                best = v;
                                bx = nx;
                                by = ny;
                            }
                        }
                    if (bx < 0) break;
                    pcx = bx;
                    pcy = by;
                    if (step == 0) cc = pcy * W + pcx;
                }
                if (pcx != cx || pcy != cy) {
                    gx = cell_center(pcx);
                    gy = cell_center(pcy);
                }
            }
        }
        const i64 vx = self_.get_int("vx", 0), vy = self_.get_int("vy", 0);
        const bool wide = in_fire_cone(vx, vy, gx - x(), gy - y(), 30);
        const bool narrow = in_fire_cone(vx, vy, gx - x(), gy - y(), 12);
        int throttle = narrow ? 250 : (wide ? 190 : 150);
        if (dist2(gx, gy) < 1800 * 1800 && !narrow) throttle = 150;
        a.set("move", sj::ints({gx, gy}));
        a.set("throttle", sj::Value::integer(throttle));
    }

    // ---- guard (defending units): hold the starting spot; go for enemies it can hurt that come within
    // params.radius cells (default 12) of the core, or to where a turret last reported one
    void guard(sj::Value& a) {
        const i64 radius = param("radius", 12) * R_.cell;
        const Seen* foe = nullptr;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || damage()[u.type] <= 0 || core_dist2(u.x, u.y) > radius * radius) continue;
            if (!foe || dist2(u.x, u.y) < dist2(foe->x, foe->y)) foe = &u;
        }
        i64 gx = post_x_, gy = post_y_;
        if (foe) {
            gx = foe->x;
            gy = foe->y;
        } else if (tick_ - heard_tick_ <= 2 * R_.tick_rate && core_dist2(heard_x_, heard_y_) <= radius * radius) {
            gx = heard_x_;
            gy = heard_y_;
        }
        if (unit_ == U_JET) {
            fly(a, gx, gy);
        } else {
            // Own buildings block our own vehicles too: route around the ones in sight.
            std::vector<char> blocked = rocks_;
            for (const Building& b : buildings_)
                for (int yy = b.y; yy < b.y + b.size; ++yy)
                    for (int xx = b.x; xx < b.x + b.size; ++xx)
                        if (xx >= 0 && yy >= 0 && xx < R_.map.w && yy < R_.map.h) blocked[static_cast<size_t>(yy * R_.map.w + xx)] = 1;
            const int tx = static_cast<int>(gx / R_.cell), ty = static_cast<int>(gy / R_.cell);
            i64 mx = 0, my = 0;
            int blocker = -1;
            step(make_field(tx, ty, tx + 1, ty + 1, blocked), blocked, mx, my, blocker);
            a.set("move", sj::ints({mx, my}));
        }
    }

    int focus_building() const {
        for (int id : focus_ids_)
            for (const Building& b : buildings_)
                if (b.id == id) return id;
        for (const auto& cell : focus_cells_) {
            int best = -1;
            i64 best_d = 3000LL * 3000LL;
            for (const Building& b : buildings_) {
                const i64 cx = cell.first * R_.cell + R_.cell / 2;
                const i64 cy = cell.second * R_.cell + R_.cell / 2;
                const i64 d = rect_dist2(b.x, b.y, b.size, cx, cy);
                if (d <= best_d) {
                    best_d = d;
                    best = b.id;
                }
            }
            if (best >= 0) return best;
        }
        return -1;
    }

    // A mech has no projectile: if a visible building lies on the segment to
    // the core, strike that first instead of issuing an impossible core order.
    int mech_core_blocker() const {
        const i64 tx = R_.map.core_x * R_.cell + 1500;
        const i64 ty = R_.map.core_y * R_.cell + 1500;
        const i64 dx = tx - x(), dy = ty - y();
        const i64 len2 = std::max<i64>(1, dx * dx + dy * dy);
        int best = -1;
        i64 best_t = len2 + 1;
        for (const Building& b : buildings_) {
            if (b.id == 0) continue;
            for (int s = 1; s < 30; ++s) {
                const i64 t = s * 100;
                if (t * t > len2) break;
                const i64 px = x() + dx * t / std::max<i64>(1, isqrt(len2));
                const i64 py = y() + dy * t / std::max<i64>(1, isqrt(len2));
                if (px >= b.x * R_.cell && px < (b.x + b.size) * R_.cell &&
                    py >= b.y * R_.cell && py < (b.y + b.size) * R_.cell) {
                    const i64 along = (px - x()) * dx + (py - y()) * dy;
                    if (along < best_t) {
                        best_t = along;
                        best = b.id;
                    }
                    break;
                }
            }
        }
        return best;
    }

    // ---- assault / breach: follow a rock-avoiding route, destroy blockers, then shoot the core.
    // Support gun trucks stay near the ground column and choose vehicles or aircraft.
    int assault(sj::Value& a) {
        if (unit_ == U_JET) {
            int objective = focus_building();
            const Building* t = nullptr;
            const auto* bomb_loaded = self_.find("bomb");
            const bool carrying = bomb_loaded && bomb_loaded->is_bool() && bomb_loaded->b;
            if (bomb_target_ && carrying) {
                fly(a, bomb_x_ * R_.cell + R_.cell / 2, bomb_y_ * R_.cell + R_.cell / 2);
                return objective;
            }
            if (objective >= 0) {
                for (const Building& b : buildings_) if (b.id == objective) t = &b;
            }
            if (!t) {
                for (const Building& b : buildings_)
                    if (b.type >= 0 && is_turret(b.type) &&
                        (!t || rect_dist2(b.x, b.y, b.size, x(), y()) < rect_dist2(t->x, t->y, t->size, x(), y())))
                        t = &b;
            }
            int tx = t ? t->x : goal_x_, ty = t ? t->y : goal_y_;
            int ts = t ? t->size : 1;
            fly(a, tx * R_.cell + ts * R_.cell / 2, ty * R_.cell + ts * R_.cell / 2);
            return t ? t->id : 0;
        }

        const std::vector<int>* path_field = &to_core_;
        if (!route_.empty()) {
            while (route_index_ < route_.size()) {
                const auto& p = route_[route_index_];
                if (dist2(cell_center(p.first), cell_center(p.second)) <= 2200 * 2200) ++route_index_;
                else break;
            }
            if (route_index_ < route_.size()) {
                const auto& p = route_[route_index_];
                if (p.first != route_goal_x_ || p.second != route_goal_y_) {
                    route_goal_x_ = p.first;
                    route_goal_y_ = p.second;
                    route_field_ = make_field(p.first, p.second, p.first + 1, p.second + 1, rocks_);
                }
                path_field = &route_field_;
            }
        } else if (via_) {
            if (dist2(cell_center(via_x_), cell_center(via_y_)) <= 4 * R_.cell * R_.cell) via_ = false;
            else path_field = &to_via_;
        }
        i64 mx = 0, my = 0;
        int blocker = -1;
        step(*path_field, rocks_, mx, my, blocker);
        const bool routing = !route_.empty() && route_index_ < route_.size();
        const i64 core_d2 = core_dist2(x(), y());
        i64 default_standoff = unit_ == U_MECH ? 1350 : (unit_ == U_CAR ? 4400 : 5900);
        if (weapon_ == B_AT) default_standoff = 7200;
        if (weapon_ == B_AUTOCANNON || weapon_ == B_MG) default_standoff = 6500;
        const i64 stop_d = param("standoff", default_standoff);
        bool in_firing_position = !routing && blocker < 0 && core_d2 <= stop_d * stop_d;
        if (!routing && blocker < 0) {
            for (const Building& b : buildings_) {
                if (rect_dist2(b.x, b.y, b.size, x(), y()) <= stop_d * stop_d) {
                    in_firing_position = true;
                    break;
                }
            }
            if (!in_firing_position)
                for (const Seen& u : seen_) {
                    if (u.enemy && damage()[u.type] > 0 && dist2(u.x, u.y) <= stop_d * stop_d) {
                        in_firing_position = true;
                        break;
                    }
                }
        }
        if (in_firing_position) {
            mx = x();
            my = y();
        }
        const bool support = escort_ || (weapon_ >= 0 && !can_hit_buildings() && role_ != "breach");
        if (support) {
            const Seen* leader = nullptr;
            for (const Seen& u : seen_)
                if (!u.enemy && (u.type == U_TANK || u.type == U_CAR || u.type == U_MECH) &&
                    (!leader || dist2(u.x, u.y) < dist2(leader->x, leader->y)))
                    leader = &u;
            const i64 follow = param("follow", 6500);
            if (leader && dist2(leader->x, leader->y) > follow * follow) {
                mx = leader->x;
                my = leader->y;
            } else if (leader && dist2(leader->x, leader->y) < 2200 * 2200) {
                mx = x();
                my = y();
            }
        }
        a.set("move", sj::ints({mx, my}));
        if (!can_hit_buildings()) return -1;

        int target = -1;
        if (blocker >= 0) target = blocker;
        if (target < 0) target = focus_building();
        if (unit_ == U_MECH) {
            // A core order is useless while any wall or turret blocks the hammer arc.
            const int shield = mech_core_blocker();
            if (shield >= 0) target = shield;
            else if (target < 0 && core_d2 <= range() * range()) target = 0;
        }
        if (target < 0 && core_d2 <= range() * range()) target = 0;
        if (target < 0) {
            i64 best = 0;
            for (const Building& b : buildings_) {
                const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                if (b.type >= 0 && is_turret(b.type) && d2 <= range() * range() && (target < 0 || d2 < best)) {
                    target = b.id;
                    best = d2;
                }
            }
        }
        return target;
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
    if (!unit) {
        std::cerr << "usage: bot --unit   (one unit or turret, protocol siege-unit-1; plans are JSON files)\n";
        return 0;
    }
    Brain brain;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        sj::Value msg;
        try {
            msg = sj::parse(line);
        } catch (...) {
            continue;  // not JSON: ignore the line
        }
        const std::string t = msg.get_string("t", "");
        if (t == "init") {
            try {
                brain.init(msg);
            } catch (const std::exception& ex) {
                std::cerr << "unit: init: " << ex.what() << "\n";
            }
            std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        } else if (t == "obs") {
            sj::Value act = sj::Value::object();
            try {
                if (const sj::Value* obs = msg.find("obs")) act = brain.act(*obs);
            } catch (const std::exception& ex) {
                std::cerr << "unit: obs: " << ex.what() << "\n";  // still answer: an empty act does nothing
            }
            sj::Value reply = sj::Value::object();
            reply.set("t", sj::Value::str("act"));
            reply.set("turn", sj::Value::integer(msg.get_int("turn", 0)));
            reply.set("act", act);
            std::cout << sj::dump(reply) << "\n" << std::flush;  // one line, flushed, every turn
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
