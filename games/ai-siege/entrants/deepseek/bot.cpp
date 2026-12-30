// AI Siege bot library for siege-0.22.
// Programs: assault (attack units incl. jets), guard (defense units), sentry (turrets).
// Protocol: one JSON line in/out; see RULES.md section 9.
#include <algorithm>
#include <climits>
#include <cstdio>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

struct Seen {
    int id = 0, type = -1, hp = 1;
    bool enemy = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
};

struct Building {
    int id = 0, type = -1, x = 0, y = 0, size = 1, hp = 1;
};

struct Proj {
    int id = -1;
    std::string kind, side;
    bool locked = false;
    i64 x = 0, y = 0, vx = 0, vy = 0, impact = -1;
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
        weapon_ = turret_ ? find_name(B_NAMES, B_COUNT, type)
                          : find_name(B_NAMES, B_COUNT, self_.get_string("module", ""));
        raw_program_ = self_.get_string("program", "default");
        if (raw_program_ == "sentry") program_ = SENTRY;
        else if (raw_program_ == "guard") program_ = GUARD;
        else if (raw_program_ == "assault") program_ = ASSAULT;
        else program_ = turret_ ? SENTRY : (attack_ ? ASSAULT : GUARD);

        const int W = R_.map.w, H = R_.map.h;
        rocks_.assign(static_cast<size_t>(W * H), 0);
        for (const Rect& r : R_.map.rocks)
            for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x)
                    rocks_[static_cast<size_t>(y * W + x)] = 1;

        post_x_ = self_.get_int("x", 0);
        post_y_ = self_.get_int("y", 0);
        if (turret_) {
            post_x_ = self_.get_int("cx", 0);
            post_y_ = self_.get_int("cy", 0);
        }
        if (const sj::Value* p = self_.find("params")) {
            const sj::Value* post = p->find("post");
            if (post && post->is_array() && post->a.size() == 2) {
                int64_t px = 0, py = 0;
                if (post->a[0].as_int(px) && post->a[1].as_int(py)) {
                    if (px >= 0 && px < W && py >= 0 && py < H) {
                        post_x_ = px * R_.cell + R_.cell / 2;
                        post_y_ = py * R_.cell + R_.cell / 2;
                    }
                }
            }
        }
        hold_ = enabled("hold");
        radius_cells_ = param("radius", 12);
        ignore_units_ = enabled("ignore_units");
        std::string pr = turret_ ? self_.get_string("priority", "nearest") : param_str("priority", "");
        if (pr.empty() && turret_) pr = "nearest";
        if (pr.empty() && !attack_ && !turret_) pr = "threat";
        if (pr.empty()) pr = param_str("focus", "");
        priority_ = pr;
        focus_ = param_str("focus", "");
        if (!focus_.empty() && focus_ == "core") focus_.clear();
        load_cells_param("focus_cells", focus_cells_);

        // Ground attack route: optional via waypoints then core.
        if (!turret_ && program_ == ASSAULT && unit_ != U_JET) {
            load_vias();
            build_ground_fields();
        }
        // Guard units that are not holding need a field to return to their post.
        if (!turret_ && program_ == GUARD && unit_ != U_JET && !hold_) {
            guard_field_ = field_for_point(static_cast<int>(post_x_ / R_.cell),
                                           static_cast<int>(post_y_ / R_.cell), rocks_);
        }
        // Jets: prepare a peak-avoiding grid. Route is built lazily for the current goal.
        if (unit_ == U_JET) {
            build_jet_blocked();
            load_vias();
            if (!vias_.empty()) build_jet_field(0);
            else build_jet_field(-1);
        }
        ready_ = true;
    }

    sj::Value act(const sj::Value& obs) {
        if (!ready_) return sj::Value::object();
        if (const sj::Value* sv = obs.find("self")) self_ = *sv;
        tick_ = obs.get_int("tick", 0);
        read(obs);
        sj::Value a = sj::Value::object();
        if (turret_) {
            sentry_action(a);
            if (weapon_ == B_INTERCEPTOR) {
                intercept_action(obs, a);
            } else {
                Shot s = pick(-1);
                order(s, a);
            }
        } else if (unit_ == U_JET) {
            if (program_ == GUARD) jet_guard(a);
            else jet_assault(a);
        } else {
            int objective = -1;
            if (program_ == GUARD) guard_ground(a);
            else objective = assault_ground(a);
            if (weapon_ == B_INTERCEPTOR) {
                intercept_action(obs, a);
            } else {
                Shot s = pick(objective);
                order(s, a);
            }
        }
        if (unit_ == U_JET) {
            const auto* bomb = self_.find("bomb");
            if (bomb && bomb->is_bool() && bomb->b && should_drop_bomb()) {
                a.set("dropBomb", sj::Value::boolean(true));
            }
        }
        return a;
    }

private:
    enum Program { ASSAULT, GUARD, SENTRY };

    Rules R_;
    sj::Value self_;
    std::string raw_program_;
    Program program_ = ASSAULT;
    bool ready_ = false, turret_ = false, attack_ = false, hold_ = false, ignore_units_ = false;
    int unit_ = -1, weapon_ = -1;
    i64 tick_ = 0, post_x_ = 0, post_y_ = 0, radius_cells_ = 12;
    std::string priority_, focus_;
    std::vector<Seen> seen_;
    std::vector<Building> buildings_;
    std::vector<Proj> projs_;
    std::vector<char> rocks_;
    std::vector<int> core_field_, guard_field_;
    std::vector<std::vector<int>> via_fields_;
    std::vector<std::pair<int, int>> vias_;
    std::vector<std::pair<int, int>> focus_cells_;
    size_t stage_ = 0;
    int last_enemy_x_ = -1, last_enemy_y_ = -1, last_enemy_tick_ = -100000;
    std::vector<char> jet_blocked_;
    std::vector<int> jet_field_;
    int jet_goal_kind_ = 0;  // 0 core, 1 via
    size_t jet_stage_ = 0;

    // ---------- small params helpers ----------
    i64 param(const char* key, i64 fallback) const {
        const sj::Value* p = self_.find("params");
        return p ? p->get_int(key, fallback) : fallback;
    }
    std::string param_str(const char* key, const char* fallback) const {
        const sj::Value* p = self_.find("params");
        if (!p) return fallback;
        const sj::Value* v = p->find(key);
        return (v && v->is_string()) ? v->s : fallback;
    }
    bool enabled(const char* key) const {
        const sj::Value* p = self_.find("params");
        const sj::Value* v = p ? p->find(key) : nullptr;
        return v && v->is_bool() && v->b;
    }
    bool disabled(const char* key) const {
        const sj::Value* p = self_.find("params");
        const sj::Value* v = p ? p->find(key) : nullptr;
        return v && v->is_bool() && !v->b;
    }
    void load_cells_param(const char* key, std::vector<std::pair<int, int>>& out) const {
        const sj::Value* p = self_.find("params");
        if (!p) return;
        const sj::Value* v = p->find(key);
        if (!v || !v->is_array()) return;
        for (const sj::Value& q : v->a) {
            if (!q.is_array() || q.a.size() != 2) continue;
            int64_t x = 0, y = 0;
            if (!q.a[0].as_int(x) || !q.a[1].as_int(y)) continue;
            if (x >= 0 && y >= 0 && x < R_.map.w && y < R_.map.h) out.push_back({static_cast<int>(x), static_cast<int>(y)});
        }
    }
    void load_vias() {
        vias_.clear();
        const sj::Value* p = self_.find("params");
        if (!p) return;
        const sj::Value* via = p->find("via");
        if (via && via->is_array() && via->a.size() == 2) {
            int64_t x = 0, y = 0;
            if (via->a[0].as_int(x) && via->a[1].as_int(y) && x >= 0 && y >= 0 && x < R_.map.w && y < R_.map.h)
                vias_.push_back({static_cast<int>(x), static_cast<int>(y)});
        }
        const sj::Value* vs = p->find("vias");
        if (vs && vs->is_array()) {
            for (const sj::Value& q : vs->a) {
                if (!q.is_array() || q.a.size() != 2) continue;
                int64_t x = 0, y = 0;
                if (!q.a[0].as_int(x) || !q.a[1].as_int(y)) continue;
                if (x >= 0 && y >= 0 && x < R_.map.w && y < R_.map.h) vias_.push_back({static_cast<int>(x), static_cast<int>(y)});
            }
        }
    }

    // ---------- geometry ----------
    i64 x() const { return self_.get_int(turret_ ? "cx" : "x", 0); }
    i64 y() const { return self_.get_int(turret_ ? "cy" : "y", 0); }
    i64 dist2(i64 px, i64 py) const { return (px - x()) * (px - x()) + (py - y()) * (py - y()); }
    i64 cell_center(int c) const { return static_cast<i64>(c) * R_.cell + R_.cell / 2; }
    i64 rect_dist2(int bx, int by, int size, i64 px, i64 py) const {
        const i64 x0 = bx * R_.cell, x1 = (bx + size) * R_.cell, y0 = by * R_.cell, y1 = (by + size) * R_.cell;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }
    i64 core_dist2(i64 px, i64 py) const {
        return rect_dist2(R_.map.core_x, R_.map.core_y, R_.b[B_CORE].size, px, py);
    }
    i64 range() const {
        if (turret_) return self_.get_int("range", weapon_ >= 0 ? R_.b[weapon_].range : 0);
        if (unit_ == U_JET) return R_.u[U_JET].range;
        if (unit_ == U_MECH) return R_.u[U_MECH].range;
        if (weapon_ >= 0) return R_.b[weapon_].range;
        return self_.get_int("range", unit_ >= 0 ? R_.u[unit_].range : 0);
    }
    i64 shot_speed() const {
        if (weapon_ >= 0) return R_.b[weapon_].shot_speed;
        if (unit_ >= 0) return R_.u[unit_].shot_speed;
        return 0;
    }
    const int* unit_damage() const {
        if (weapon_ >= 0) return R_.b[weapon_].damage;
        if (unit_ >= 0) return R_.u[unit_].damage;
        return nullptr;
    }
    int building_damage() const {
        if (weapon_ >= 0) return R_.b[weapon_].damage_building;
        if (unit_ == U_JET) return R_.u[U_JET].damage_building;
        if (unit_ >= 0) return R_.u[unit_].damage_building;
        return 0;
    }

    // ---------- observation parsing ----------
    void read(const sj::Value& obs) {
        seen_.clear();
        buildings_.clear();
        projs_.clear();
        const std::string mine = turret_ ? "defense" : self_.get_string("side", "");
        if (const sj::Value* ul = obs.find("units")) {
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
        }
        if (const sj::Value* bl = obs.find("buildings")) {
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
        }
        if (const sj::Value* pl = obs.find("projectiles")) {
            for (const sj::Value& p : pl->a) {
                Proj q;
                q.id = static_cast<int>(p.get_int("id", -1));
                q.kind = p.get_string("kind", "");
                q.side = p.get_string("side", "");
                const sj::Value* lk = p.find("locked");
                q.locked = lk && lk->is_bool() && lk->b;
                q.x = p.get_int("x", 0);
                q.y = p.get_int("y", 0);
                q.vx = p.get_int("vx", 0);
                q.vy = p.get_int("vy", 0);
                q.impact = p.get_int("impactTick", -1);
                projs_.push_back(q);
            }
        }
        // Optional team memory report for non-holding guards.
        if (!hold_ && program_ == GUARD && !turret_ && enabled("team_memory")) {
            if (const sj::Value* board = obs.find("memory")) {
                for (const auto& entry : board->a) {
                    const i64 when = entry.get_int("tick", -1);
                    if (entry.get_int("slot", -1) != 0 || when < 0 || when >= tick_ || when <= last_enemy_tick_) continue;
                    std::istringstream text(entry.get_string("text", ""));
                    std::string kind;
                    i64 ex, ey;
                    if (text >> kind >> ex >> ey && kind == "e" && ex >= 0 && ex < R_.map.w * R_.cell &&
                        ey >= 0 && ey < R_.map.h * R_.cell) {
                        last_enemy_x_ = static_cast<int>(ex);
                        last_enemy_y_ = static_cast<int>(ey);
                        last_enemy_tick_ = static_cast<int>(when);
                    }
                }
            }
        }
    }

    // ---------- path fields ----------
    std::vector<int> field(int x0, int y0, int x1, int y1, const std::vector<char>& blocked) const {
        const int W = R_.map.w, H = R_.map.h;
        std::vector<int> d(static_cast<size_t>(W * H), -1);
        std::vector<int> queue;
        queue.reserve(static_cast<size_t>(W * H));
        for (int y = std::max(0, y0); y < std::min(H, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(W, x1); ++x) {
                if (blocked[static_cast<size_t>(y * W + x)]) continue;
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
    std::vector<int> field_for_rect(int x0, int y0, int x1, int y1, const std::vector<char>& blocked) const {
        return field(x0, y0, x1, y1, blocked);
    }
    std::vector<int> field_for_point(int x, int y, const std::vector<char>& blocked) const {
        x = std::clamp(x, 0, R_.map.w - 1);
        y = std::clamp(y, 0, R_.map.h - 1);
        return field(x, y, x + 1, y + 1, blocked);
    }
    void build_ground_fields() {
        const int cs = R_.b[B_CORE].size;
        core_field_ = field(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, rocks_);
        via_fields_.clear();
        for (auto& v : vias_) {
            via_fields_.push_back(field(v.first, v.second, v.first + 1, v.second + 1, rocks_));
        }
        stage_ = 0;
    }
    void build_jet_blocked() {
        const int W = R_.map.w, H = R_.map.h;
        jet_blocked_.assign(static_cast<size_t>(W * H), 0);
        if (R_.map.peaks.empty()) return;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const i64 px = cell_center(x), py = cell_center(y);
                bool near = false;
                for (const Rect& p : R_.map.peaks) {
                    const i64 x0 = p.x0 * R_.cell, x1 = p.x1 * R_.cell, y0 = p.y0 * R_.cell, y1 = p.y1 * R_.cell;
                    const i64 dx = px - std::clamp(px, x0, x1);
                    const i64 dy = py - std::clamp(py, y0, y1);
                    if (dx * dx + dy * dy < 1500LL * 1500LL) {
                        near = true;
                        break;
                    }
                }
                if (near) jet_blocked_[static_cast<size_t>(y * W + x)] = 1;
            }
    }
    void build_jet_field(int via_index) {
        if (via_index >= 0 && static_cast<size_t>(via_index) < vias_.size()) {
            jet_field_ = field_for_point(vias_[via_index].first, vias_[via_index].second, jet_blocked_);
            jet_goal_kind_ = 1;
        } else {
            const int cs = R_.b[B_CORE].size;
            jet_field_ = field(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, jet_blocked_);
            jet_goal_kind_ = 0;
        }
    }
    int building_at(int cx, int cy) const {
        for (const Building& b : buildings_)
            if (cx >= b.x && cx < b.x + b.size && cy >= b.y && cy < b.y + b.size) return b.id;
        return -1;
    }
    const Building* building_by_id(int id) const {
        for (const Building& b : buildings_) if (b.id == id) return &b;
        return nullptr;
    }

    // Step up to three cells along a field; stop at a visible building and report it as blocker.
    void step(const std::vector<int>& f, const std::vector<char>& blocked, i64& mx, i64& my, int& blocker) const {
        const int W = R_.map.w, H = R_.map.h;
        mx = x();
        my = y();
        blocker = -1;
        if (f.empty()) return;
        int cx = static_cast<int>(std::max<i64>(0, std::min<i64>(W - 1, x() / R_.cell)));
        int cy = static_cast<int>(std::max<i64>(0, std::min<i64>(H - 1, y() / R_.cell)));
        const bool melee = unit_ == U_MECH && program_ == ASSAULT && attack_;
        for (int s = 0; s < 3; ++s) {
            const size_t here = static_cast<size_t>(cy * W + cx);
            int best = f[here] < 0 ? INT_MAX : f[here];
            int bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy && (blocked[static_cast<size_t>(cy * W + nx)] || blocked[static_cast<size_t>(ny * W + cx)])) continue;
                    const int v = f[static_cast<size_t>(ny * W + nx)];
                    if (v < 0) continue;
                    // Prefer lower distance; among equal, prefer orthogonal for melee / avoid zig-zag.
                    if (v < best || (melee && bx >= 0 && v == best && (!dx || !dy))) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            int b = building_at(bx, by);
            if (melee && bx != cx && by != cy) {
                const int h = building_at(bx, cy), v = building_at(cx, by);
                if (h >= 0 || v >= 0) b = h >= 0 ? h : v;
            }
            if (b >= 0) {
                if (blocker < 0) blocker = b;
                break;
            }
            cx = bx;
            cy = by;
            mx = cell_center(cx);
            my = cell_center(cy);
        }
    }

    // ---------- shooting prediction ----------
    struct Shot {
        int id = -1;
        i64 ax = 0, ay = 0;
        bool air = false;
    };

    Shot predict_unit(const Seen& u) const {
        const bool air = u.type == U_JET;
        const i64 speed = shot_speed();
        i64 ax = u.x, ay = u.y;
        // Missiles home; a short lead is enough and avoids sending them off course.
        if (weapon_ == B_MISSILE) {
            const i64 d = 1 + isqrt(dist2(u.x, u.y));
            const i64 t = std::min<i64>(4, d / std::max<i64>(1, speed));
            ax = u.x + u.vx * t;
            ay = u.y + u.vy * t;
        } else if (speed > 0 && (u.vx || u.vy)) {
            const i64 cd = turret_ ? self_.get_int("cooldown", 0) : self_.get_int("cooldown", 0);
            const i64 wait = std::clamp<i64>(cd - 1, 0, R_.decision_ticks - 1);
            for (int pass = 0; pass < 4; ++pass) {
                const i64 flight = 1 + isqrt(std::max<i64>(0, dist2(ax, ay) - 1)) / speed;
                ax = u.x + u.vx * (wait + flight);
                ay = u.y + u.vy * (wait + flight);
            }
        }
        const i64 margin = R_.air_margin;
        ax = std::clamp(ax, -margin, R_.map.w * R_.cell + margin);
        ay = std::clamp(ay, -margin, R_.map.h * R_.cell + margin);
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
        return {u.id, ax, ay, air};
    }

    bool aim_point_for_building(const Building& b, i64& ax, i64& ay) const {
        const i64 x0 = b.x * R_.cell, x1 = (b.x + b.size) * R_.cell;
        const i64 y0 = b.y * R_.cell, y1 = (b.y + b.size) * R_.cell;
        i64 px = std::clamp(x(), x0, x1), py = std::clamp(y(), y0, y1);
        if (px == x() && py == y()) {
            // Above/inside the rectangle: aim at its center (or a nearby point).
            px = (x0 + x1) / 2;
            py = (y0 + y1) / 2;
            if (px == x() && py == y()) px += 1;
        }
        const i64 d2 = dist2(px, py);
        if (d2 > range() * range() || d2 == 0) {
            // Pull toward the nearest point on the rectangle if the center is too far.
            i64 nx = std::clamp(x(), x0, x1), ny = std::clamp(y(), y0, y1);
            if (nx == x() && ny == y()) {
                nx = (x0 + x1) / 2;
                ny = (y0 + y1) / 2;
            }
            const i64 nd2 = dist2(nx, ny);
            if (nd2 > 0 && nd2 <= range() * range()) {
                px = nx; py = ny;
            } else {
                i64 dx = px - x(), dy = py - y();
                const i64 dd2 = dist2(px, py);
                if (dd2 == 0) return false;
                const i64 d = 1 + isqrt(dd2 - 1);
                px = x() + dx * range() / d;
                py = y() + dy * range() / d;
            }
        }
        if (unit_ == U_JET) {
            const i64 dx = px - x(), dy = py - y();
            const i64 fx = self_.get_int("vx", 0), fy = self_.get_int("vy", 0);
            if (!in_fire_cone(fx, fy, dx, dy, R_.u[U_JET].fire_cone_deg)) return false;
        }
        ax = px;
        ay = py;
        return true;
    }

    Shot predict_building(const Building& b) const {
        i64 ax = 0, ay = 0;
        if (!aim_point_for_building(b, ax, ay)) return {};
        return {b.id, ax, ay, false};
    }

    void order(const Shot& s, sj::Value& a) const {
        if (s.id < 0) return;
        if (unit_ != U_MECH) a.set("aimAt", sj::ints({s.ax, s.ay}));
        if (self_.get_int("cooldown", 0) > R_.decision_ticks) return;
        a.set("fire", sj::Value::boolean(true));
        if (unit_ != U_MECH) a.set("layer", sj::Value::str(s.air ? "air" : "ground"));
        if (unit_ == U_MECH || weapon_ == B_MISSILE) a.set("target", sj::Value::integer(s.id));
    }

    // ---------- targeting ----------
    bool is_enemy_turret(const Building& b) const {
        return b.type >= 0 && is_turret(b.type);
    }
    bool building_matches_focus(const Building& b) const {
        if (focus_.empty()) return false;
        if (focus_ == "turrets" || focus_ == "turret") return is_enemy_turret(b);
        if (focus_ == "buildings") return true;
        if (focus_ == "core") return b.id == 0;
        return focus_ == B_NAMES[b.type < 0 ? 0 : b.type];
    }
    bool matches_focus_cell(const Building& b) const {
        for (auto& c : focus_cells_)
            if (c.first >= b.x && c.first < b.x + b.size && c.second >= b.y && c.second < b.y + b.size) return true;
        return false;
    }

    Shot pick(int objective) const {
        const int* dmg = unit_damage();
        if (!dmg) return {};
        const std::string pr = turret_ ? priority_ : priority_;
        const int pr_type = find_name(U_NAMES, U_COUNT, pr);
        Shot best;
        const Seen* best_u = nullptr;
        bool have_build = false;
        // For ground attackers with ignore_units, skip vehicle targets.
        const bool allow_units = !(attack_ && !turret_ && ignore_units_);
        if (allow_units) {
            for (const Seen& u : seen_) {
                if (!u.enemy || u.type < 0 || dmg[u.type] <= 0) continue;
                const i64 d2 = dist2(u.x, u.y);
                if (d2 > range() * range()) continue;
                const Shot shot = predict_unit(u);
                if (shot.id < 0) continue;
                bool take = false;
                if (!best_u) take = true;
                else {
                    const i64 db = dist2(best_u->x, best_u->y);
                    if (pr == "nearest") {
                        take = d2 < db;
                    } else if (pr == "weakest") {
                        take = u.hp < best_u->hp || (u.hp == best_u->hp && d2 < db);
                    } else if (pr == "threat") {
                        auto rank = [](int t) -> int {
                            if (t == U_MECH) return 5;
                            if (t == U_TANK) return 4;
                            if (t == U_TRUCK) return 3;
                            if (t == U_CAR) return 2;
                            if (t == U_JET) return 1;
                            return 0;
                        };
                        const int ru = rank(u.type), rb = rank(best_u->type);
                        take = ru > rb || (ru == rb && d2 < db);
                    } else if (pr_type >= 0) {
                        const bool cm = u.type == pr_type, bm = best_u->type == pr_type;
                        if (cm != bm) take = cm;
                        else take = d2 < db;
                    } else {
                        const i64 sc = static_cast<i64>(dmg[u.type]) * 1000LL / std::max(1, u.hp);
                        const i64 sb = static_cast<i64>(dmg[best_u->type]) * 1000LL / std::max(1, best_u->hp);
                        take = sc > sb || (sc == sb && d2 < db);
                    }
                }
                if (take) {
                    best_u = &u;
                    best = shot;
                    have_build = false;
                }
            }
        }
        if (!attack_) return best;
        // Attacking side: choose a building if units are not taking priority.
        if (best_u && !ignore_units_) return best;
        if (!turret_ && weapon_ >= 0 && building_damage() <= 0) return best;
        if (!turret_ && unit_ == U_JET && building_damage() <= 0) return best;
        if (!turret_ && unit_ == U_MECH && building_damage() <= 0) return best;

        const Building* chosen = nullptr;
        // Focus target by cell or type gets priority if it is visible and shootable.
        if (!focus_.empty() || !focus_cells_.empty()) {
            for (const Building& b : buildings_) {
                if (b.type < 0) continue;
                const bool fc = !focus_cells_.empty() && matches_focus_cell(b);
                const bool ft = !focus_.empty() && building_matches_focus(b);
                if (!fc && !ft) continue;
                if (RECT_DIST_OUT_OF_RANGE(b)) continue;
                if (!chosen || rect_dist2(b.x, b.y, b.size, x(), y()) < rect_dist2(chosen->x, chosen->y, chosen->size, x(), y()))
                    chosen = &b;
            }
        }
        if (!chosen && !attack_) return best;
        if (!chosen) {
            if (objective >= 0) {
                const Building* ob = building_by_id(objective);
                if (ob && rect_dist2(ob->x, ob->y, ob->size, x(), y()) <= range() * range()) chosen = ob;
            }
            if (!chosen) {
                // Closest visible turret in range (or any building for mech/tank near core).
                for (const Building& b : buildings_) {
                    if (b.type < 0) continue;
                    const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                    if (d2 > range() * range()) continue;
                    if (!chosen || d2 < rect_dist2(chosen->x, chosen->y, chosen->size, x(), y())) chosen = &b;
                }
            }
        }
        if (chosen) {
            const Shot s = predict_building(*chosen);
            if (s.id >= 0) best = s;
            (void)have_build;
        }
        return best;
    }

    // Helper macro workaround as a private method.
    bool RECT_DIST_OUT_OF_RANGE(const Building& b) const {
        return rect_dist2(b.x, b.y, b.size, x(), y()) > range() * range();
    }

    // Choose which building a ground attacker should aim at from its route state.
    int choose_building_objective() const {
        if (!attack_) return -1;
        // pick() uses objective only as fallback; assault_ground computes it for us. For turrets, none.
        return -1;
    }

    // ---------- turret / unit shooting actions ----------
    void sentry_action(sj::Value& a) const {
        if (weapon_ == B_INTERCEPTOR) return;
        // Report nearest enemy occasionally for team memory users.
        if (!enabled("team_memory")) return;
        const Seen* near = nullptr;
        for (const Seen& u : seen_) {
            if (!u.enemy) continue;
            if (!near || dist2(u.x, u.y) < dist2(near->x, near->y)) near = &u;
        }
        if (near && tick_ % R_.tick_rate < R_.decision_ticks) {
            const std::string report = "e " + std::to_string(near->x) + " " + std::to_string(near->y);
            a.set("say", sj::Value::str(report));
            if (R_.memory_slots > 0 && static_cast<int>(report.size()) <= R_.memory_slot_bytes) {
                sj::Value entry = sj::Value::object();
                entry.set("slot", sj::Value::integer(0));
                entry.set("text", sj::Value::str(report));
                a.set("remember", entry);
            }
        }
    }

    void intercept_action(const sj::Value&, sj::Value& a) const {
        if (weapon_ != B_INTERCEPTOR) return;
        const i64 cd = self_.get_int("cooldown", 0);
        if (cd > R_.decision_ticks) return;
        const std::string hostile = attack_ ? "defense" : "attack";
        int best = -1;
        i64 best_score = LLONG_MIN;
        const i64 speed = R_.b[B_INTERCEPTOR].shot_speed;
        for (const Proj& p : projs_) {
            if (p.side != hostile || p.locked || p.id <= 0) continue;
            if (p.kind != "bomb" && p.kind != "rocket" && p.kind != "missile") continue;
            const i64 d2 = dist2(p.x, p.y);
            if (d2 > range() * range()) continue;
            const i64 flight = std::max<i64>(1, ceil_div(isqrt(d2), speed));
            if (p.kind == "bomb" && p.impact >= 0 && tick_ + flight > p.impact) continue;
            i64 score = 0;
            if (p.kind == "bomb") {
                score = 100000000LL + (p.impact >= 0 ? -p.impact : 0);  // bombs first, earliest impact
            } else if (p.kind == "rocket") {
                // Prefer rockets close to our core / important buildings, then closer to us.
                const i64 cd2 = core_dist2(p.x, p.y);
                score = 50000000LL - std::min<i64>(cd2, 49999999LL);
            } else {
                score = 20000000LL - std::min<i64>(d2, 19999999LL);
            }
            // Avoid impossible interceptions of a rocket that will obviously land before our intercept.
            if (p.kind == "rocket") {
                // Rough time to reach core if it is on a line toward the core.
                const i64 cdx = (R_.map.core_x + 1) * R_.cell + R_.cell / 2 - p.x;
                const i64 cdy = (R_.map.core_y + 1) * R_.cell + R_.cell / 2 - p.y;
                const i64 v2 = p.vx * p.vx + p.vy * p.vy;
                if (v2 > 0) {
                    const i64 dot = cdx * p.vx + cdy * p.vy;
                    if (dot > 0) {
                        const i64 tcore = dot / v2;
                        const i64 px = p.x + p.vx * tcore, py = p.y + p.vy * tcore;
                        if (core_dist2(px, py) <= 1600LL * 1600LL && tcore < flight + 1) continue;
                    }
                }
            }
            if (score > best_score || (score == best_score && (best < 0 || p.id < best))) {
                best_score = score;
                best = p.id;
            }
        }
        if (best > 0) {
            a.set("fire", sj::Value::boolean(true));
            a.set("intercept", sj::Value::integer(best));
        }
    }
    static i64 ceil_div(i64 a, i64 b) { return b > 0 ? (a + b - 1) / b : 0; }

    // ---------- guard ----------
    void guard_ground(sj::Value& a) {
        const i64 radius = radius_cells_ * R_.cell;
        const int* dmg = unit_damage();
        const Seen* foe = nullptr;
        bool noisy = false;
        (void)noisy;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || !dmg || dmg[u.type] <= 0) continue;
            const i64 d2p = dist2(u.x, u.y);
            const i64 d2c = core_dist2(u.x, u.y);
            if (d2p > radius * radius && d2c > radius * radius) continue;
            if (!foe || dist2(u.x, u.y) < dist2(foe->x, foe->y)) foe = &u;
        }
        if (hold_) return;  // stationary but still shoots in pick()
        i64 gx = post_x_, gy = post_y_;
        if (foe) {
            gx = foe->x;
            gy = foe->y;
        } else if (tick_ - last_enemy_tick_ <= 2 * R_.tick_rate &&
                   (last_enemy_x_ >= 0) &&
                   core_dist2(last_enemy_x_, last_enemy_y_) <= radius * radius) {
            gx = last_enemy_x_;
            gy = last_enemy_y_;
        }
        // Dynamic blocked grid: rocks plus visible buildings (own walls included).
        std::vector<char> blocked = rocks_;
        for (const Building& b : buildings_)
            for (int yy = std::max(0, b.y); yy < std::min(R_.map.h, b.y + b.size); ++yy)
                for (int xx = std::max(0, b.x); xx < std::min(R_.map.w, b.x + b.size); ++xx)
                    blocked[static_cast<size_t>(yy * R_.map.w + xx)] = 1;
        const int tx = static_cast<int>(std::clamp<i64>(0, R_.map.w - 1, gx / R_.cell));
        const int ty = static_cast<int>(std::clamp<i64>(0, R_.map.h - 1, gy / R_.cell));
        std::vector<int> f = field(tx, ty, tx + 1, ty + 1, blocked);
        i64 mx = x(), my = y();
        int blocker = -1;
        step(f, blocked, mx, my, blocker);
        if (mx != x() || my != y()) a.set("move", sj::ints({mx, my}));
        else if (!foe) a.set("move", sj::ints({post_x_, post_y_}));
    }

    // ---------- ground assault ----------
    int assault_ground(sj::Value& a) {
        // Advance through via waypoints then towards the core.
        const std::vector<int>* f = &core_field_;
        if (stage_ < vias_.size() && stage_ < via_fields_.size()) {
            const i64 dx = x() - cell_center(vias_[stage_].first);
            const i64 dy = y() - cell_center(vias_[stage_].second);
            if (dx * dx + dy * dy <= 3 * R_.cell * R_.cell) {
                ++stage_;
            }
        }
        if (stage_ < vias_.size() && stage_ < via_fields_.size()) f = &via_fields_[stage_];
        i64 mx = x(), my = y();
        int blocker = -1;
        step(*f, rocks_, mx, my, blocker);
        if (unit_ == U_MECH && blocker >= 0) {
            const Building* b = building_by_id(blocker);
            if (b) {
                mx = std::clamp(x(), static_cast<i64>(b->x) * R_.cell, static_cast<i64>(b->x + b->size) * R_.cell);
                my = std::clamp(y(), static_cast<i64>(b->y) * R_.cell, static_cast<i64>(b->y + b->size) * R_.cell);
            }
        }
        // Gun trucks with a non-building weapon trail the nearest friendly ground unit.
        if (!turret_ && weapon_ >= 0 && building_damage() <= 0 && true) {
            const Seen* leader = nullptr;
            for (const Seen& u : seen_)
                if (!u.enemy && (u.type == U_TANK || u.type == U_CAR || u.type == U_MECH) &&
                    (!leader || dist2(u.x, u.y) < dist2(leader->x, leader->y)))
                    leader = &u;
            if (leader) {
                const i64 d2 = dist2(leader->x, leader->y);
                if (d2 > 4 * R_.cell * R_.cell) {
                    mx = leader->x;
                    my = leader->y;
                    // Do not path directly into rocks/buildings: fall back to step if no leader route.
                } else if (!hold_) {
                    mx = x();
                    my = y();
                }
            }
        }
        if (mx != x() || my != y()) a.set("move", sj::ints({mx, my}));
        else if (!hold_) a.set("move", sj::ints({mx, my}));

        // Select a building objective.
        if (!turret_ && weapon_ >= 0 && building_damage() <= 0) return -1;
        if (unit_ == U_JET && building_damage() <= 0) return -1;
        if (unit_ == U_MECH && building_damage() <= 0) return -1;
        // Focus target visible and in range gets chosen by pick(); fallback objective:
        if (!focus_.empty() || !focus_cells_.empty()) {
            for (const Building& b : buildings_) {
                const bool fc = !focus_cells_.empty() && matches_focus_cell(b);
                const bool ft = !focus_.empty() && building_matches_focus(b);
                if ((fc || ft) && rect_dist2(b.x, b.y, b.size, x(), y()) <= range() * range()) return b.id;
            }
        }
        if (blocker >= 0) return blocker;
        if (core_dist2(x(), y()) <= range() * range()) return 0;
        // Otherwise nearest visible turret within range.
        int best = -1;
        i64 bd = LLONG_MAX;
        for (const Building& b : buildings_) {
            if (b.type < 0 || !is_enemy_turret(b)) continue;
            const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
            if (d2 <= range() * range() && d2 < bd) {
                bd = d2;
                best = b.id;
            }
        }
        if (best >= 0) return best;
        return core_dist2(x(), y()) <= range() * range() ? 0 : -1;
    }

    // ---------- jets ----------
    // Pick a safe next waypoint along a jet field. Returns false if no usable field.
    bool jet_next_target(i64& gx, i64& gy) const {
        if (jet_field_.empty()) return false;
        const int W = R_.map.w, H = R_.map.h;
        int cx = static_cast<int>(std::clamp<i64>(0, W - 1, x() / R_.cell));
        int cy = static_cast<int>(std::clamp<i64>(0, H - 1, y() / R_.cell));
        auto val = [&](int ax, int ay) -> int {
            if (ax < 0 || ay < 0 || ax >= W || ay >= H) return -1;
            return jet_field_[static_cast<size_t>(ay * W + ax)];
        };
        int cur = val(cx, cy);
        if (cur < 0) {
            // Drifted into the inflated safety margin: steer back to the nearest reachable free cell.
            int bx = -1, by = -1, bd = INT_MAX;
            for (int r = 1; r <= 8 && bx < 0; ++r)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        const int nx = cx + dx, ny = cy + dy;
                        if (val(nx, ny) >= 0 && val(nx, ny) < bd) {
                            bd = val(nx, ny);
                            bx = nx; by = ny;
                        }
                    }
            if (bx < 0) return false;
            gx = cell_center(bx); gy = cell_center(by);
            return true;
        }
        // Trace up to 3 cells downhill, preferring straight continuation.
        int px = cx, py = cy;
        int heading_dx = self_.get_int("vx", 0) >= 0 ? 1 : -1;
        int heading_dy = self_.get_int("vy", 0) >= 0 ? 1 : -1;
        int *hdx = &heading_dx, *hdy = &heading_dy;
        (void)hdx; (void)hdy;
        for (int s = 0; s < 3; ++s) {
            int bestv = cur;
            int bx = -1, by = -1;
            // Candidate order favors orthogonal forward based on current velocity quadrant.
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = px + dx, ny = py + dy;
                    if (dx && dy && (val(px + dx, py) < 0 || val(px, py + dy) < 0)) continue;
                    const int v = val(nx, ny);
                    if (v < 0 || v >= bestv) continue;
                    // Tie preference: direction aligned with velocity is better.
                    if (v == bestv - 0) {}
                    bestv = v;
                    bx = nx; by = ny;
                }
            if (bx < 0) break;
            px = bx; py = by;
            cur = bestv;
            if (cur <= 0) break;
            // stop lookahead if current point is already very far from the line to next (keeps corners tight)
        }
        gx = cell_center(px);
        gy = cell_center(py);
        return true;
    }

    void jet_fly_to(sj::Value& a, i64 tx, i64 ty, bool direct_core_orbit) {
        const auto& jet = R_.u[U_JET];
        if (direct_core_orbit) {
            // When circling close to the goal, aim at its center with low throttle for a tight turn.
            a.set("move", sj::ints({tx, ty}));
            const i64 d2 = dist2(tx, ty);
            const i64 fx = self_.get_int("vx", 0), fy = self_.get_int("vy", 0);
            const bool aligned = in_fire_cone(fx, fy, tx - x(), ty - y(), jet.fire_cone_deg);
            i64 thr = jet.min_speed;
            if (aligned && d2 > 5000LL * 5000LL) thr = jet.speed;
            a.set("throttle", sj::Value::integer(thr));
            return;
        }
        i64 gx = tx, gy = ty;
        if (!jet_next_target(gx, gy)) {
            gx = tx; gy = ty;
        }
        const i64 dx = gx - x(), dy = gy - y();
        const i64 fx = self_.get_int("vx", 0), fy = self_.get_int("vy", 0);
        const bool aligned = in_fire_cone(fx, fy, dx, dy, 30);
        const i64 way_d2 = dx * dx + dy * dy;
        i64 thr = jet.min_speed;
        if (aligned && way_d2 > 1500LL * 1500LL) thr = jet.speed;
        if (jet_goal_kind_ == 1 && way_d2 < 2500LL * 2500LL) thr = jet.min_speed;
        a.set("move", sj::ints({gx, gy}));
        a.set("throttle", sj::Value::integer(thr));
    }

    const Building* jet_focus_building() const {
        if (focus_.empty() && focus_cells_.empty()) return nullptr;
        const Building* best = nullptr;
        for (const Building& b : buildings_) {
            if (b.type < 0) continue;
            const bool fc = !focus_cells_.empty() && matches_focus_cell(b);
            const bool ft = !focus_.empty() && building_matches_focus(b);
            if (!fc && !ft) continue;
            if (rect_dist2(b.x, b.y, b.size, x(), y()) > range() * range()) continue;
            // Must be within rocket cone; aim_point check inside predict_building.
            if (!best || rect_dist2(b.x, b.y, b.size, x(), y()) < rect_dist2(best->x, best->y, best->size, x(), y()))
                best = &b;
        }
        return best;
    }

    void jet_assault(sj::Value& a) {
        // Advance via stages.
        if (jet_stage_ < vias_.size()) {
            const i64 dx = x() - cell_center(vias_[jet_stage_].first);
            const i64 dy = y() - cell_center(vias_[jet_stage_].second);
            if (dx * dx + dy * dy <= 2 * R_.cell * 2 * R_.cell) {
                ++jet_stage_;
                if (jet_stage_ < vias_.size()) build_jet_field(static_cast<int>(jet_stage_));
                else build_jet_field(-1);
            }
        }
        const Building* target = jet_focus_building();
        const i64 core_cx = cell_center(R_.map.core_x) + R_.cell;  // 3x3 center
        const i64 core_cy = cell_center(R_.map.core_y) + R_.cell;
        i64 gx = core_cx, gy = core_cy;
        if (target) {
            gx = (target->x + target->size / 2) * R_.cell + R_.cell / 2;
            gy = (target->y + target->size / 2) * R_.cell + R_.cell / 2;
        }
        // Fly along peak-avoiding field until close to core/target, then orbit.
        const i64 orbit_d2 = target ? 1800LL * 1800LL : 2600LL * 2600LL;
        bool orbit = false;
        if (jet_stage_ == vias_.size()) {
            if (target) {
                const i64 dx = x() - gx, dy = y() - gy;
                orbit = dx * dx + dy * dy <= orbit_d2;
            } else {
                orbit = core_dist2(x(), y()) <= 2600LL * 2600LL;
            }
        }
        // If target focus building is visible but not in rocket reach, route BFS still points to core.
        jet_fly_to(a, gx, gy, orbit);
        // Rocket target: explicit focus if present, otherwise core when in range.
        if (target) {
            Shot s = predict_building(*target);
            order(s, a);
        } else if (core_dist2(x(), y()) <= range() * range()) {
            // Build a temporary core building-like object from rules.
            Building core;
            core.id = 0;
            core.type = B_CORE;
            core.x = R_.map.core_x;
            core.y = R_.map.core_y;
            core.size = R_.b[B_CORE].size;
            Shot s = predict_building(core);
            order(s, a);
        }
        // If a non-core target is gone/out of sight, still shoot core when possible.
        if (target && core_dist2(x(), y()) <= range() * range()) {
            Building core;
            core.id = 0;
            core.type = B_CORE;
            core.x = R_.map.core_x;
            core.y = R_.map.core_y;
            core.size = R_.b[B_CORE].size;
            const Shot s = predict_building(core);
            if (s.id >= 0 && self_.get_int("cooldown", 0) <= R_.decision_ticks) {
                // order() overwrites previous shot; core preferred only if no focus shot was issued
                if (!a.has("fire")) order(s, a);
            }
        }
    }

    void jet_guard(sj::Value& a) {
        // Defensive jets patrol near the core and attack visible enemy ground units.
        const Building* target = jet_focus_building();
        const Seen* foe = nullptr;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
            if (dist2(u.x, u.y) <= range() * range() && (!foe || dist2(u.x, u.y) < dist2(foe->x, foe->y))) foe = &u;
        }
        i64 gx = core_cell_center_x(), gy = core_cell_center_y();
        if (foe) { gx = foe->x; gy = foe->y; }
        else if (last_enemy_x_ >= 0 && tick_ - last_enemy_tick_ <= 2 * R_.tick_rate) {
            gx = last_enemy_x_; gy = last_enemy_y_;
        }
        const i64 dx = x() - gx, dy = y() - gy;
        bool orbit = dx * dx + dy * dy <= 3000LL * 3000LL;
        jet_fly_to(a, gx, gy, orbit);
        if (target) {
            Shot s = predict_building(*target);
            order(s, a);
        } else if (foe) {
            Shot s = predict_unit(*foe);
            order(s, a);
        }
    }
    i64 core_cell_center_x() const { return cell_center(R_.map.core_x) + R_.cell; }
    i64 core_cell_center_y() const { return cell_center(R_.map.core_y) + R_.cell; }

    bool should_drop_bomb() const {
        if (unit_ != U_JET) return false;
        if (disabled("auto_bomb")) return false;
        const auto& bomb = R_.u[U_JET].bomb;
        const i64 radius = bomb.splash;
        if (attack_) {
            if (!focus_.empty() || !focus_cells_.empty()) {
                for (const Building& b : buildings_) {
                    const bool fc = !focus_cells_.empty() && matches_focus_cell(b);
                    const bool ft = !focus_.empty() && building_matches_focus(b);
                    if ((fc || ft) && rect_dist2(b.x, b.y, b.size, x(), y()) <= (radius - 100) * (radius - 100)) return true;
                }
            }
            return core_dist2(x(), y()) <= (radius - 100) * (radius - 100);
        }
        // Defense jet: target predicted ground unit positions at impact.
        const i64 r2 = radius * radius;
        for (const Seen& u : seen_) {
            if (!u.enemy || u.type < 0 || u.type == U_JET || bomb.damage[u.type] <= 0) continue;
            const i64 px = u.x + u.vx * bomb.fall_ticks;
            const i64 py = u.y + u.vy * bomb.fall_ticks;
            const i64 dx = px - x(), dy = py - y();
            if (dx * dx + dy * dy <= r2) return true;
        }
        return false;
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
    if (!unit) {
        std::cerr << "usage: bot --unit\n";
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
