// AI Siege unit program library (protocol siege-unit-1).
//
// Every unit and every turret is its own process running `bot --unit`; the host talks to each one with one JSON line
// each way:
//   host -> {"t":"init","proto":"siege-unit-1","self":{...},"rules":{...}}   you -> {"t":"ready"}
//   host -> {"t":"obs","turn":N,"obs":{...}}                                  you -> {"t":"act","turn":N,"act":{...}}
//   host -> {"t":"end"}                                                       you exit
//
// Programs (self.program): sentry (turrets), guard (defending units), assault (attacking tanks/cars/mechs),
// breach (attacking mech), escort (attacking gun truck), bomber / raider (attacking jet). An unknown name falls back
// to the one for its kind. See PROGRAMS.md for the params each one reads.
#include <algorithm>
#include <climits>
#include <cstdio>
#include <iostream>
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
    int id = 0, type = -1, x = 0, y = 0, size = 1, hp = 1;
};

struct Shot {
    int id = -1;
    i64 ax = 0, ay = 0;
    bool air = false;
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
        else if (program_ != "assault" && program_ != "guard" && program_ != "breach" && program_ != "escort" &&
                 program_ != "bomber" && program_ != "raider")
            program_ = attack_ ? "assault" : "guard";
        post_x_ = self_.get_int(turret_ ? "cx" : "x", 0);
        post_y_ = self_.get_int(turret_ ? "cy" : "y", 0);
        const int W = R_.map.w, H = R_.map.h;
        rocks_.assign(static_cast<size_t>(W * H), 0);
        for (const Rect& r : R_.map.rocks)
            for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x) rocks_[static_cast<size_t>(y * W + x)] = 1;
        build_air(2, air_);
        build_air(1, air_thin_);
        build_air(0, air_real_);
        const int cs = R_.b[B_CORE].size;
        to_core_ = field(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, rocks_);
        const sj::Value* params = self_.find("params");
        if (params) {
            if (const sj::Value* via = params->find("via")) {
                int64_t vx = 0, vy = 0;
                if (via->is_array() && via->a.size() == 2 && via->a[0].as_int(vx) && via->a[1].as_int(vy) && vx >= 0 &&
                    vy >= 0 && vx < W && vy < H) {
                    via_ = true;
                    via_x_ = static_cast<int>(vx);
                    via_y_ = static_cast<int>(vy);
                    to_via_ = field(via_x_, via_y_, via_x_ + 1, via_y_ + 1, rocks_);
                }
            }
            if (const sj::Value* focus = params->find("focus")) {
                if (focus->is_array() && focus->a.size() == 2 && focus->a[0].is_array()) {
                    for (const sj::Value& f : focus->a) {
                        int64_t fx = 0, fy = 0;
                        if (f.is_array() && f.a.size() == 2 && f.a[0].as_int(fx) && f.a[1].as_int(fy) && fx >= 0 && fy >= 0 &&
                            fx < W && fy < H)
                            focus_.emplace_back(static_cast<int>(fx), static_cast<int>(fy));
                    }
                } else {
                    int64_t fx = 0, fy = 0;
                    if (focus->is_array() && focus->a.size() == 2 && focus->a[0].as_int(fx) && focus->a[1].as_int(fy) &&
                        fx >= 0 && fy >= 0 && fx < W && fy < H)
                        focus_.emplace_back(static_cast<int>(fx), static_cast<int>(fy));
                }
            }
            if (const sj::Value* post = params->find("post")) {
                int64_t px = 0, py = 0;
                if (post->is_array() && post->a.size() == 2 && post->a[0].as_int(px) && post->a[1].as_int(py) && px >= 0 &&
                    py >= 0 && px < W && py < H) {
                    post_x_ = px * R_.cell + R_.cell / 2;
                    post_y_ = py * R_.cell + R_.cell / 2;
                }
            }
            if (const sj::Value* eg = params->find("egress")) {
                int64_t ex = 0, ey = 0;
                if (eg->is_array() && eg->a.size() == 2 && eg->a[0].as_int(ex) && eg->a[1].as_int(ey)) {
                    egress_x_ = ex * R_.cell + R_.cell / 2;
                    egress_y_ = ey * R_.cell + R_.cell / 2;
                }
            }
            if (const sj::Value* pref = params->find("prefer"))
                if (pref->is_string()) prefer_ = pref->s;
        }
        bomb_min_ = static_cast<int>(param("bomb_min", 1));
        rockets_ = param("rockets", 1) != 0;
        auto_bomb_ = param("auto_bomb", program_ == "bomber" ? 1 : 0) != 0;
        ready_ = true;
    }

    sj::Value act(const sj::Value& obs) {
        if (!ready_) return sj::Value::object();
        if (const sj::Value* sv = obs.find("self")) self_ = *sv;
        tick_ = obs.get_int("tick", 0);
        read(obs);
        sj::Value a = sj::Value::object();
        if (program_ == "sentry") {
            sentry(a);
            if (weapon_ == B_INTERCEPTOR) intercept(obs, a);
            else order(pick(-1), a);
            return a;
        }
        if (program_ == "guard") {
            guard(a);
            if (weapon_ == B_INTERCEPTOR) intercept(obs, a);
            else order(pick(-1), a);
            return a;
        }
        // attacking programs
        if (unit_ == U_JET) {
            const int objective = jet_attack(a);
            if (rockets_) order(pick_attack(objective), a);
            return a;
        }
        if (unit_ == U_MECH) {
            const int objective = mech_assault(a);
            order(mech_shot(objective), a);
            return a;
        }
        const int objective = assault(a);
        if (weapon_ == B_INTERCEPTOR) intercept(obs, a);
        else order(pick_attack(objective), a);
        return a;
    }

private:
    Rules R_;
    sj::Value self_;
    std::string program_;
    bool ready_ = false, turret_ = false, attack_ = false;
    int unit_ = -1, weapon_ = -1;
    i64 tick_ = 0, post_x_ = 0, post_y_ = 0;
    std::vector<Seen> seen_;
    std::vector<Building> buildings_;
    i64 heard_x_ = 0, heard_y_ = 0, heard_tick_ = -1000;
    std::vector<char> rocks_, air_, air_thin_, air_real_;
    std::vector<int> to_core_, to_via_, to_focus_;
    bool via_ = false;
    int via_x_ = 0, via_y_ = 0;
    std::vector<std::pair<int, int>> focus_;
    size_t focus_i_ = 0;
    int focus_field_i_ = -1;
    i64 egress_x_ = -1, egress_y_ = -1, egress_until_ = -1;
    std::string prefer_;
    int bomb_min_ = 1;
    bool rockets_ = true, auto_bomb_ = false, dropped_ = false;
    // cached air route
    std::vector<int> air_field_;
    const std::vector<char>* air_grid_ = nullptr;
    int air_goal_ = -1, air_seed_x_ = 0, air_seed_y_ = 0;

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
    int cell_of(i64 v) const { return static_cast<int>(std::max<i64>(0, std::min<i64>(R_.map.w - 1, v / R_.cell))); }
    int cell_of_y(i64 v) const { return static_cast<int>(std::max<i64>(0, std::min<i64>(R_.map.h - 1, v / R_.cell))); }
    bool hits_air() const {
        if (weapon_ >= 0) return R_.b[weapon_].damage[U_JET] > 0;
        return unit_ >= 0 && R_.u[unit_].damage[U_JET] > 0;
    }
    bool hits_ground() const {
        if (weapon_ >= 0) return R_.b[weapon_].damage[U_TANK] > 0 || R_.b[weapon_].damage[U_CAR] > 0;
        return unit_ >= 0 && (R_.u[unit_].damage[U_TANK] > 0 || R_.u[unit_].damage[U_CAR] > 0);
    }
    i64 rect_dist2(int bx, int by, int size, i64 px, i64 py) const {
        const i64 x0 = bx * R_.cell, x1 = (bx + size) * R_.cell, y0 = by * R_.cell, y1 = (by + size) * R_.cell;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0), dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }
    i64 core_dist2(i64 px, i64 py) const { return rect_dist2(R_.map.core_x, R_.map.core_y, R_.b[B_CORE].size, px, py); }

    // ---- air navigation: keep jets away from the peaks (a jet touching one is destroyed) ----
    void build_air(int inflate, std::vector<char>& g) const {
        const int W = R_.map.w, H = R_.map.h;
        g.assign(static_cast<size_t>(W * H), 0);
        for (const Rect& r : R_.map.peaks)
            for (int y = std::max(0, r.y0 - inflate); y < std::min(H, r.y1 + inflate); ++y)
                for (int x = std::max(0, r.x0 - inflate); x < std::min(W, r.x1 + inflate); ++x)
                    g[static_cast<size_t>(y * W + x)] = 1;
    }
    bool air_cell_blocked(const std::vector<char>& g, int cx, int cy) const {
        if (cx < 0 || cy < 0 || cx >= R_.map.w || cy >= R_.map.h) return true;
        return g[static_cast<size_t>(cy * R_.map.w + cx)] != 0;
    }
    bool air_blocked(const std::vector<char>& g, i64 px, i64 py) const {
        const int cx = static_cast<int>(px / R_.cell), cy = static_cast<int>(py / R_.cell);
        if (cx < 0 || cy < 0 || cx >= R_.map.w || cy >= R_.map.h) return true;
        return g[static_cast<size_t>(cy * R_.map.w + cx)] != 0;
    }
    // The jet flies an arc, not the straight line, so a line is only clear when a corridor around it is clear too.
    bool air_clear(const std::vector<char>& g, i64 px, i64 py, i64 qx, i64 qy) const {
        const i64 dx = qx - px, dy = qy - py;
        const i64 len = isqrt(dx * dx + dy * dy);
        if (len < 1) return !air_blocked(g, px, py);
        const i64 steps = len / 400 + 1;
        const i64 ox = -dy * 700 / len, oy = dx * 700 / len;
        for (int k = -1; k <= 1; ++k)
            for (i64 s = 0; s <= steps; ++s) {
                if (air_blocked(g, px + dx * s / steps + k * ox, py + dy * s / steps + k * oy)) return false;
            }
        return true;
    }
    // True when the whole segment keeps at least `margin` units away from every real peak and stays inside the map.
    bool safe_line(i64 px, i64 py, i64 qx, i64 qy, i64 margin) const {
        const i64 dx = qx - px, dy = qy - py;
        const i64 steps = isqrt(dx * dx + dy * dy) / 300 + 1;
        for (i64 s = 0; s <= steps; ++s) {
            const i64 x = px + dx * s / steps, y = py + dy * s / steps;
            for (int k = 0; k < 8; ++k) {
                const i64 ox = (k == 0 || k == 4 || k == 5) ? margin : (k == 1 || k == 6 || k == 7) ? -margin : 0;
                const i64 oy = (k == 2 || k == 4 || k == 6) ? margin : (k == 3 || k == 5 || k == 7) ? -margin : 0;
                if (air_blocked(air_real_, x + ox, y + oy)) return false;
            }
        }
        return true;
    }
    int nearest_free(int cx, int cy, i64 from_x, i64 from_y, int& ox, int& oy, const std::vector<char>& g,
                     bool require_safe) const {
        const int W = R_.map.w, H = R_.map.h;
        int best = -1;
        i64 best_d = 0;
        for (int rad = 0; rad <= 10; ++rad) {
            for (int y = cy - rad; y <= cy + rad; ++y)
                for (int x = cx - rad; x <= cx + rad; ++x) {
                    if (x < 0 || y < 0 || x >= W || y >= H) continue;
                    if (std::max(std::abs(x - cx), std::abs(y - cy)) != rad) continue;
                    if (air_cell_blocked(g.empty() ? air_ : g, x, y)) continue;
                    const i64 d = static_cast<i64>(x - cx) * (x - cx) + static_cast<i64>(y - cy) * (y - cy);
                    if (best >= 0 && d >= best_d) continue;
                    if (require_safe && !safe_line(from_x, from_y, cell_center(x), cell_center(y), 700)) continue;
                    {
                        best = static_cast<int>(y * W + x);
                        best_d = d;
                        ox = x;
                        oy = y;
                    }
                }
            if (best >= 0) return best;
        }
        return -1;
    }
    // Steer toward (gx, gy) without touching a peak. Returns the point to aim the nose at.
    void air_route(i64 gx, i64 gy, i64& tx, i64& ty) {
        const int W = R_.map.w, H = R_.map.h;
        const int gcx = cell_of(gx), gcy = cell_of_y(gy);
        if (air_goal_ != gcy * W + gcx || air_field_.empty()) {
            int sx = gcx, sy = gcy;
            if (air_cell_blocked(air_, gcx, gcy)) nearest_free(gcx, gcy, x(), y(), sx, sy, air_, true);
            air_seed_x_ = sx;
            air_seed_y_ = sy;
            air_grid_ = &air_;
            air_field_ = field(sx, sy, sx + 1, sy + 1, air_);
            if (air_field_[static_cast<size_t>(sy * W + sx)] < 0) {  // corridor too narrow for the wide margin
                air_grid_ = &air_thin_;
                air_field_ = field(sx, sy, sx + 1, sy + 1, air_thin_);
            }
            air_goal_ = gcy * W + gcx;
        }
        const std::vector<char>& g = *air_grid_;
        int cx = cell_of(x()), cy = cell_of_y(y());
        if (air_field_[static_cast<size_t>(cy * W + cx)] < 0) {
            int sx = cx, sy = cy;
            if (nearest_free(cx, cy, x(), y(), sx, sy, g, true) >= 0 || nearest_free(cx, cy, x(), y(), sx, sy, g, false) >= 0) {
                tx = cell_center(sx);
                ty = cell_center(sy);
                return;
            }
            tx = cell_center(air_seed_x_);
            ty = cell_center(air_seed_y_);
            return;
        }
        int best = air_field_[static_cast<size_t>(cy * W + cx)], bx = cx, by = cy;
        for (int s = 0; s < 6; ++s) {
            int nbx = -1, nby = -1, nb = best;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = bx + dx, ny = by + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy && (air_cell_blocked(g, nx, by) || air_cell_blocked(g, bx, ny))) continue;
                    const int v = air_field_[static_cast<size_t>(ny * W + nx)];
                    if (v >= 0 && v < nb) {
                        nb = v;
                        nbx = nx;
                        nby = ny;
                    }
                }
            if (nbx < 0) break;
            if (!safe_line(x(), y(), cell_center(nbx), cell_center(nby), 1500)) break;
            bx = nbx;
            by = nby;
            best = nb;
        }
        tx = cell_center(bx);
        ty = cell_center(by);
    }
    void pilot(sj::Value& a, i64 gx, i64 gy) {
        const auto& jet = R_.u[U_JET];
        gx = std::clamp<i64>(gx, 500, R_.map.w * R_.cell - 500);
        gy = std::clamp<i64>(gy, 500, R_.map.h * R_.cell - 500);
        i64 tx = gx, ty = gy;
        // Out of bounds or too close to a mountain: get back to the nearest safe cell first.
        const int here_x = cell_of(x()), here_y = cell_of_y(y());
        if (air_cell_blocked(air_, here_x, here_y)) {
            // Inside the safety margin: crawl to the nearest clear cell.
            int sx = here_x, sy = here_y;
            if (nearest_free(here_x, here_y, x(), y(), sx, sy, air_, true) < 0)
                nearest_free(here_x, here_y, x(), y(), sx, sy, air_, false);
            a.set("move", sj::ints({cell_center(sx), cell_center(sy)}));
            a.set("throttle", sj::Value::integer(jet.min_speed));
            return;
        }
        if (!safe_line(x(), y(), gx, gy, 1800)) air_route(gx, gy, tx, ty);
        tx = std::clamp<i64>(tx, 1500, R_.map.w * R_.cell - 1500);
        ty = std::clamp<i64>(ty, 1500, R_.map.h * R_.cell - 1500);
        const i64 vx = self_.get_int("vx", 0), vy = self_.get_int("vy", 0);
        const bool aligned = in_fire_cone(vx, vy, tx - x(), ty - y(), 25);
        const int cx = cell_of(x()), cy = cell_of_y(y());
        // Slow down next to the mountains: the turn radius at full speed is about three cells.
        bool near_peak = air_cell_blocked(air_, cx, cy);
        for (int dy = -4; dy <= 4 && !near_peak; ++dy)
            for (int dx = -4; dx <= 4; ++dx)
                if (air_cell_blocked(air_, cx + dx, cy + dy)) {
                    near_peak = true;
                    break;
                }
        if (!safe_line(x(), y(), x() + vx * 20, y() + vy * 20, 900)) near_peak = true;
        a.set("move", sj::ints({tx, ty}));
        a.set("throttle", sj::Value::integer(aligned && !near_peak ? jet.speed : jet.min_speed));
    }

    // Steps to the goal rectangle (cells [x0,x1) x [y0,y1)) from every cell, -1 where it cannot be reached.
    std::vector<int> field(int x0, int y0, int x1, int y1, const std::vector<char>& blocked) const {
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
        int cx = cell_of(x()), cy = cell_of_y(y());
        mx = x();
        my = y();
        blocker = -1;
        for (int s = 0; s < 3; ++s) {
            int best = f[static_cast<size_t>(cy * W + cx)] < 0 ? INT_MAX : f[static_cast<size_t>(cy * W + cx)], bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy && (blocked[static_cast<size_t>(cy * W + nx)] || blocked[static_cast<size_t>(ny * W + cx)])) continue;
                    const int v = f[static_cast<size_t>(ny * W + nx)];
                    if (v >= 0 && (v < best || (bx >= 0 && v == best && (!dx || !dy)))) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            int b = building_at(bx, by);
            if (bx != cx && by != cy) {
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

    // Both sides move before the shot. Each pass estimates the flight time to the previous prediction.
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

    // Choose the closest unlocked enemy round.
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

    // Defenders and turrets: best enemy vehicle in reach.
    Shot pick(int objective) const {
        (void)objective;
        const std::string pr = turret_ ? self_.get_string("priority", "nearest") : "";
        const int pr_type = find_name(U_NAMES, U_COUNT, pr);
        Shot best;
        i64 best_score = -1, best_d = 0;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || damage()[u.type] <= 0) continue;
            const i64 d2 = dist2(u.x, u.y);
            if (d2 > range() * range()) continue;
            const Shot shot = predict(u.id, u.x, u.y, u.vx, u.vy, u.type == U_JET);
            if (shot.id < 0) continue;
            i64 score = damage()[u.type] * 1000LL / std::max(1, u.hp);
            if (pr == "nearest") score = 0;
            else if (pr == "weakest") score = 1000000 - u.hp;
            else if (pr_type >= 0) score = u.type == pr_type ? 1 : 0;
            if (prefer_ == "air" && u.type == U_JET) score += 1000000;
            if (prefer_ == "ground" && u.type != U_JET) score += 1000000;
            if (best.id < 0 || score > best_score || (score == best_score && d2 < best_d)) {
                best = shot;
                best_score = score;
                best_d = d2;
            }
        }
        return best;
    }

    bool hits_buildings() const {
        if (weapon_ >= 0) return R_.b[weapon_].damage_building > 0;
        return unit_ >= 0 && R_.u[unit_].damage_building > 0;
    }

    // Attackers: the objective building first, then the nearest turret, then vehicles, then any building.
    Shot pick_attack(int objective) const {
        const i64 r2 = range() * range();
        const bool buildings = hits_buildings();
        if (objective >= 0)
            for (const Building& b : buildings_) {
                if (b.id != objective) continue;
                if (rect_dist2(b.x, b.y, b.size, x(), y()) > r2) continue;
                const i64 half = b.size * R_.cell / 2;
                const Shot shot = predict(b.id, b.x * R_.cell + half, b.y * R_.cell + half, 0, 0, false);
                if (shot.id >= 0) return shot;
            }
        Shot best;
        i64 best_d = 0;
        int best_rank = 9;
        if (buildings)
        for (const Building& b : buildings_) {
            if (b.type < 0) continue;
            const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
            if (d2 > r2) continue;
            const int rank = is_turret(b.type) ? 1 : 3;
            if (best.id >= 0 && rank > best_rank) continue;
            const i64 half = b.size * R_.cell / 2;
            const Shot shot = predict(b.id, b.x * R_.cell + half, b.y * R_.cell + half, 0, 0, false);
            if (shot.id < 0) continue;
            if (best.id < 0 || rank < best_rank || (rank == best_rank && d2 < best_d)) {
                best = shot;
                best_d = d2;
                best_rank = rank;
            }
        }
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || damage()[u.type] <= 0) continue;
            const i64 d2 = dist2(u.x, u.y);
            if (d2 > r2) continue;
            if (best.id >= 0 && best_rank < 2) continue;
            const Shot shot = predict(u.id, u.x, u.y, u.vx, u.vy, u.type == U_JET);
            if (shot.id < 0) continue;
            if (best.id < 0 || best_rank > 2 || d2 < best_d) {
                best = shot;
                best_d = d2;
                best_rank = 2;
            }
        }
        return best;
    }

    // ---- mech hammer ----
    bool hammer_clear(i64 hx, i64 hy, int target_id) const {
        const int W = R_.map.w, H = R_.map.h;
        const i64 dx = hx - x(), dy = hy - y();
        const i64 len = isqrt(dx * dx + dy * dy);
        const i64 stop = len > 300 ? len - 300 : 0;
        for (i64 s = 0; s <= stop; s += 200) {
            const int cx = static_cast<int>((x() + dx * s / std::max<i64>(1, len)) / R_.cell);
            const int cy = static_cast<int>((y() + dy * s / std::max<i64>(1, len)) / R_.cell);
            if (cx < 0 || cy < 0 || cx >= W || cy >= H) return false;
            if (rocks_[static_cast<size_t>(cy * W + cx)]) return false;
            const int b = building_at(cx, cy);
            if (b >= 0 && b != target_id) return false;
        }
        return true;
    }
    Shot mech_shot(int objective) const {
        const i64 r2 = range() * range();
        int best = -1, best_rank = 9;
        i64 best_d = 0;
        if (attack_)
            for (const Building& b : buildings_) {
                if (b.type < 0) continue;
                const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                if (d2 > r2) continue;
                const i64 hx = std::clamp<i64>(x(), b.x * R_.cell, (b.x + b.size) * R_.cell);
                const i64 hy = std::clamp<i64>(y(), b.y * R_.cell, (b.y + b.size) * R_.cell);
                if (!hammer_clear(hx, hy, b.id)) continue;
                const int rank = b.id == objective ? 0 : (is_turret(b.type) ? 1 : 2);
                if (best < 0 || rank < best_rank || (rank == best_rank && d2 < best_d)) {
                    best = b.id;
                    best_rank = rank;
                    best_d = d2;
                }
            }
        if (best < 0)
            for (const Seen& u : seen_) {
                if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
                const i64 d2 = dist2(u.x, u.y);
                if (d2 > r2) continue;
                if (!hammer_clear(u.x, u.y, -1)) continue;
                if (best < 0 || d2 < best_d) {
                    best = u.id;
                    best_d = d2;
                }
            }
        if (best < 0) return {};
        return {best, 0, 0, false};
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

    // ---- guard (defending units): hold the post; go for enemies it can hurt that come within params.radius cells
    // (default 12) of the core, or to where a turret last reported one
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
            pilot(a, gx, gy);
        } else {
            std::vector<char> blocked = rocks_;
            for (const Building& b : buildings_)
                for (int yy = b.y; yy < b.y + b.size; ++yy)
                    for (int xx = b.x; xx < b.x + b.size; ++xx)
                        if (xx >= 0 && yy >= 0 && xx < R_.map.w && yy < R_.map.h) blocked[static_cast<size_t>(yy * R_.map.w + xx)] = 1;
            const int tx = cell_of(gx), ty = cell_of_y(gy);
            i64 mx = 0, my = 0;
            int blocker = -1;
            step(field(tx, ty, tx + 1, ty + 1, blocked), blocked, mx, my, blocker);
            a.set("move", sj::ints({mx, my}));
        }
    }

    // Current focus building: the enemy building closest to the active focus cell. Clears finished focus points.
    int focus_building() {
        if (focus_i_ >= focus_.size()) return -1;
        const int fx = focus_[focus_i_].first, fy = focus_[focus_i_].second;
        const i64 px = cell_center(fx), py = cell_center(fy);
        int best = -1;
        i64 best_d = 0;
        for (const Building& b : buildings_) {
            if (b.type < 0) continue;
            const i64 d2 = rect_dist2(b.x, b.y, b.size, px, py);
            if (d2 > 1500 * 1500) continue;
            if (best < 0 || d2 < best_d) {
                best = b.id;
                best_d = d2;
            }
        }
        if (best < 0 && dist2(px, py) <= 9000 * 9000) {
            ++focus_i_;
            focus_field_i_ = -1;
            return focus_building();
        }
        return best;
    }

    // ---- assault (attacking tanks, cars, trucks): drive round the rocks to the focus point (params.focus, one or more
    // cells, each one attacked in turn) and then the core, through params.via first. Shoot the objective while it is
    // in reach, otherwise whatever stands in the way.
    int assault(sj::Value& a) {
        if (via_ && dist2(cell_center(via_x_), cell_center(via_y_)) <= 4 * R_.cell * R_.cell) via_ = false;
        const int objective = focus_building();
        const std::vector<int>* f = &to_core_;
        if (via_) f = &to_via_;
        else if (focus_i_ < focus_.size()) {
            if (focus_field_i_ != static_cast<int>(focus_i_) || to_focus_.empty()) {
                to_focus_ = field(focus_[focus_i_].first, focus_[focus_i_].second, focus_[focus_i_].first + 1,
                                  focus_[focus_i_].second + 1, rocks_);
                focus_field_i_ = static_cast<int>(focus_i_);
            }
            f = &to_focus_;
        }
        i64 mx = 0, my = 0;
        int blocker = -1;
        step(*f, rocks_, mx, my, blocker);
        if (weapon_ >= 0) {
            const Seen* leader = nullptr;
            for (const Seen& u : seen_)
                if (!u.enemy && (u.type == U_TANK || u.type == U_CAR || u.type == U_MECH) &&
                    (!leader || dist2(u.x, u.y) < dist2(leader->x, leader->y)))
                    leader = &u;
            if (leader && dist2(leader->x, leader->y) > 9 * R_.cell * R_.cell) {
                mx = leader->x;
                my = leader->y;
            } else if (leader) {
                mx = x();
                my = y();
            }
        }
        a.set("move", sj::ints({mx, my}));
        if (weapon_ >= 0 && R_.b[weapon_].damage_building <= 0) return -1;
        if (objective >= 0) return objective;
        if (core_dist2(x(), y()) <= range() * range()) return 0;
        if (blocker >= 0) return blocker;
        return -1;
    }

    // ---- breach (attacking mech): same route, but it needs contact. Break what is in the way, then the objective.
    int mech_assault(sj::Value& a) {
        if (via_ && dist2(cell_center(via_x_), cell_center(via_y_)) <= 4 * R_.cell * R_.cell) via_ = false;
        const int objective = focus_building();
        const std::vector<int>* f = &to_core_;
        if (via_) f = &to_via_;
        else if (focus_i_ < focus_.size()) {
            if (focus_field_i_ != static_cast<int>(focus_i_) || to_focus_.empty()) {
                to_focus_ = field(focus_[focus_i_].first, focus_[focus_i_].second, focus_[focus_i_].first + 1,
                                  focus_[focus_i_].second + 1, rocks_);
                focus_field_i_ = static_cast<int>(focus_i_);
            }
            f = &to_focus_;
        }
        i64 mx = 0, my = 0;
        int blocker = -1;
        step(*f, rocks_, mx, my, blocker);
        if (blocker >= 0)
            for (const Building& b : buildings_) {
                if (b.id != blocker) continue;
                mx = std::clamp<i64>(x(), b.x * R_.cell, (b.x + b.size) * R_.cell);
                my = std::clamp<i64>(y(), b.y * R_.cell, (b.y + b.size) * R_.cell);
                break;
            }
        a.set("move", sj::ints({mx, my}));
        if (objective >= 0) return objective;
        if (core_dist2(x(), y()) <= range() * range()) return 0;
        return blocker;
    }

    // How many enemy buildings and vehicles a bomb released here would hurt.
    int bomb_value() const {
        const auto& bomb = R_.u[U_JET].bomb;
        const i64 radius2 = bomb.splash * bomb.splash;
        int hits = 0;
        if (attack_)
            for (const Building& b : buildings_)
                if (rect_dist2(b.x, b.y, b.size, x(), y()) <= radius2) hits += (b.type >= 0 && is_turret(b.type)) || b.id == 0 ? 2 : 1;
        for (const Seen& u : seen_)
            if (u.enemy && u.type >= 0 && u.type != U_JET && bomb.damage[u.type] > 0 &&
                dist2(u.x + u.vx * bomb.fall_ticks, u.y + u.vy * bomb.fall_ticks) <= radius2)
                hits += 2;
        return hits;
    }

    // ---- bomber / raider (attacking jets): fly round the peaks to the nearest turret seen (or params.focus, or the
    // core), release the bomb over it, then leave the way params.egress points until the rockets are loaded again.
    int jet_attack(sj::Value& a) {
        const Building* t = nullptr;
        i64 best_d = 0;
        for (const Building& b : buildings_) {
            if (b.type < 0 || !is_turret(b.type)) continue;
            const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
            if (!t || d2 < best_d) {
                t = &b;
                best_d = d2;
            }
        }
        int tx = R_.map.core_x, ty = R_.map.core_y, ts = R_.b[B_CORE].size, objective = 0;
        if (focus_i_ < focus_.size()) {
            tx = focus_[focus_i_].first;
            ty = focus_[focus_i_].second;
            ts = 1;
            objective = -1;
        }
        if (t) {
            tx = t->x;
            ty = t->y;
            ts = t->size;
            objective = t->id;
        }
        const i64 gx = tx * R_.cell + ts * R_.cell / 2, gy = ty * R_.cell + ts * R_.cell / 2;
        const auto* loaded = self_.find("bomb");
        const bool has_bomb = loaded && loaded->is_bool() && loaded->b;
        if (has_bomb && auto_bomb_ && bomb_value() >= 2 * bomb_min_) {
            a.set("dropBomb", sj::Value::boolean(true));
            dropped_ = true;
            egress_until_ = tick_ + 4 * R_.tick_rate;
        } else if (!has_bomb && !dropped_ && param("egress_turns", 0) > 0) {
            dropped_ = true;
            egress_until_ = tick_ + param("egress_turns", 0) * R_.decision_ticks;
        }
        if (egress_until_ > tick_) {
            const i64 ex = egress_x_ >= 0 ? egress_x_ : std::max<i64>(2000, x() - 12000);
            const i64 ey = egress_y_ >= 0 ? egress_y_ : y();
            pilot(a, ex, ey);
            return -1;
        }
        pilot(a, gx, gy);
        return objective;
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
                v.hp = static_cast<int>(b.get_int("hp", 1));
                buildings_.push_back(v);
            }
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
                    heard_tick_ = when;
                }
            }
        }
        if (const auto* inbox = obs.find("inbox"))
            for (const sj::Value& m : inbox->a) {
                long long ex = 0, ey = 0;
                if (std::sscanf(m.get_string("text", "").c_str(), "e %lld %lld", &ex, &ey) == 2) {
                    heard_x_ = ex;
                    heard_y_ = ey;
                    heard_tick_ = tick_;
                }
            }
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
            continue;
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
                std::cerr << "unit: obs: " << ex.what() << "\n";
            }
            sj::Value reply = sj::Value::object();
            reply.set("t", sj::Value::str("act"));
            reply.set("turn", sj::Value::integer(msg.get_int("turn", 0)));
            reply.set("act", act);
            std::cout << sj::dump(reply) << "\n" << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
