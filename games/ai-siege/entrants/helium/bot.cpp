// AI Siege competitive unit library (`siege-0.22`, protocol `siege-unit-1`).
// Supports all defense turrets, mobile defenders, and parameterized attack formations.
//
// Core capabilities:
//   * Exact integer lead prediction (cooldown wait + barrel turn ticks + flight ticks + shooter velocity)
//   * Defense ground LOS check (ignores own buildings, checks rocks) vs Attack ground LOS check (checks buildings & rocks)
//   * Exact mech hammer obstruction check matching engine.hpp
//   * Peak-safe jet flight controller: peak-inflated weighted Dijkstra + line-of-sight smoothing +
//     exact Engine::step_air_velocity rollout safety filter (with emergency turn/brake search)
//   * Smart interceptor: prioritizes bombs threatening core/turrets/units > missiles > rockets, checks impact timing,
//     avoids wasting shots on unreachable/low-value/peer-covered projectiles
//   * Bomb dodging for all mobile ground units
//   * Low-overhead team memory & say coordination
//
// Programs:
//   Defense: turret, intercept, sentry (auto turret/intercept), guard, def_jet
//   Attack:  mech_breach, tank_push, escort, jet_strike, car_scout, assault (auto dispatch)
//   Fallback: default (dispatches by side & unit/turret type)

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <queue>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

constexpr i64 INF64 = (1LL << 60);

inline i64 sq(i64 v) { return v * v; }
inline i64 dist2_i(i64 x1, i64 y1, i64 x2, i64 y2) { return sq(x1 - x2) + sq(y1 - y2); }
inline i64 clamp_i(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct SeenUnit {
    int id = 0;
    int type = -1;
    int module = -1;
    int hp = 1;
    int cooldown = 0;
    int aim = -1;
    bool enemy = false;
    bool bomb = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    i64 speed_limit = 0;
    std::string program;
};

struct SeenBuilding {
    int id = 0;
    int type = -1;
    int seat = -1;
    int x = 0, y = 0, size = 1;
    int hp = 1;
    int build_left = 0;
    int aim = 180;
    int cooldown = 0;
};

struct SeenProj {
    int id = 0;
    int kind = -1;  // PKind or -2 for bomb
    bool is_bomb = false;
    bool enemy = false;
    bool locked = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    i64 impact_tick = -1;
    int target = -1;
};

struct MemThreat {
    bool valid = false;
    i64 x = 0, y = 0;
    int count = 0;
    i64 tick = -10000;
};

struct MemBuilding {
    int id = -1;
    int type = -1;
    i64 x = 0, y = 0;
    int hp = 0;
    i64 tick = -10000;
};

struct ShotPlan {
    bool valid = false;
    bool fire = false;
    int id = -1;
    i64 ax = 0, ay = 0;
    bool air = false;
    bool is_missile = false;
    bool is_mech = false;
    i64 score = -1;
    i64 dist2 = INF64;
};

struct PointI {
    int x = 0, y = 0;
};

struct Point64 {
    i64 x = 0, y = 0;
};

static int parse_pkind(const std::string& k) {
    if (k == "bomb") return -2;
    return find_name(P_NAMES, P_COUNT, k);
}

static i64 rect_dist2_static(i64 x0, i64 y0, i64 x1, i64 y1, i64 px, i64 py) {
    const i64 cx = clamp_i(px, x0, x1);
    const i64 cy = clamp_i(py, y0, y1);
    return dist2_i(px, py, cx, cy);
}

static i64 seg_point_dist2(i64 ax, i64 ay, i64 bx, i64 by, i64 px, i64 py) {
    const i64 abx = bx - ax, aby = by - ay;
    const i64 ab2 = abx * abx + aby * aby;
    if (ab2 == 0) return dist2_i(ax, ay, px, py);
    const i64 apx = px - ax, apy = py - ay;
    const i64 dot = apx * abx + apy * aby;
    if (dot <= 0) return dist2_i(ax, ay, px, py);
    if (dot >= ab2) return dist2_i(bx, by, px, py);
    // Use double for safe non-overflowing projection at world coordinates (~64000)
    const double t = static_cast<double>(dot) / static_cast<double>(ab2);
    const double cx = static_cast<double>(ax) + t * static_cast<double>(abx);
    const double cy = static_cast<double>(ay) + t * static_cast<double>(aby);
    const double dx = static_cast<double>(px) - cx;
    const double dy = static_cast<double>(py) - cy;
    return static_cast<i64>(dx * dx + dy * dy);
}

static bool seg_intersects_aabb(i64 ax, i64 ay, i64 bx, i64 by, i64 rx0, i64 ry0, i64 rx1, i64 ry1) {
    // Liang-Barsky slab intersection in double for safety & speed.
    double t0 = 0.0, t1 = 1.0;
    const double dx = static_cast<double>(bx - ax);
    const double dy = static_cast<double>(by - ay);
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {static_cast<double>(ax - rx0), static_cast<double>(rx1 - ax),
                         static_cast<double>(ay - ry0), static_cast<double>(ry1 - ay)};
    for (int i = 0; i < 4; ++i) {
        if (std::abs(p[i]) < 1e-12) {
            if (q[i] < 0.0) return false;
        } else {
            const double t = q[i] / p[i];
            if (p[i] < 0.0) {
                if (t > t1) return false;
                if (t > t0) t0 = t;
            } else {
                if (t < t0) return false;
                if (t < t1) t1 = t;
            }
        }
    }
    return t0 <= t1;
}

static bool read_cell_pair(const sj::Value* v, int W, int H, PointI& out) {
    if (!v || !v->is_array() || v->a.size() != 2) return false;
    int64_t x = 0, y = 0;
    if (!v->a[0].as_int(x) || !v->a[1].as_int(y)) return false;
    if (x < 0 || y < 0 || x >= W || y >= H) return false;
    out = {static_cast<int>(x), static_cast<int>(y)};
    return true;
}

static void read_cell_list(const sj::Value* v, int W, int H, std::vector<PointI>& out) {
    out.clear();
    if (!v) return;
    if (v->is_array() && v->a.size() == 2 && v->a[0].is_number() && v->a[1].is_number()) {
        PointI p;
        if (read_cell_pair(v, W, H, p)) out.push_back(p);
        return;
    }
    if (!v->is_array()) return;
    for (const sj::Value& el : v->a) {
        PointI p;
        if (read_cell_pair(&el, W, H, p)) out.push_back(p);
    }
}

class Brain {
public:
    void init(const sj::Value& msg) {
        if (const sj::Value* rv = msg.find("rules")) R_ = Rules::from_json(*rv);
        if (const sj::Value* sv = msg.find("self")) self_ = *sv;
        W_ = R_.map.w;
        H_ = R_.map.h;
        CELL_ = R_.cell;
        const std::string type = self_.get_string("type", "");
        turret_ = find_name(B_NAMES, B_COUNT, type) >= 0;
        attack_ = turret_ ? false : (self_.get_string("side", "defense") == "attack");
        unit_ = turret_ ? -1 : find_name(U_NAMES, U_COUNT, type);
        weapon_ = turret_ ? find_name(B_NAMES, B_COUNT, type)
                          : find_name(B_NAMES, B_COUNT, self_.get_string("module", ""));
        id_ = static_cast<int>(self_.get_int("id", 0));
        raw_program_ = self_.get_string("program", "default");
        resolve_program();

        post_x_ = turret_ ? self_.get_int("cx", cell_center(static_cast<int>(self_.get_int("x", 0))))
                          : self_.get_int("x", 0);
        post_y_ = turret_ ? self_.get_int("cy", cell_center(static_cast<int>(self_.get_int("y", 0))))
                          : self_.get_int("y", 0);
        post_cell_x_ = static_cast<int>(clamp_i(post_x_ / CELL_, 0, W_ - 1));
        post_cell_y_ = static_cast<int>(clamp_i(post_y_ / CELL_, 0, H_ - 1));
        has_last_move_ = false;
        last_throttle_ = -1;
        last_mem_tick_ = -1000;
        last_say_tick_ = -1000;

        // Precompute rock grid (includes peaks).
        rocks_.assign(static_cast<size_t>(W_ * H_), 0);
        for (const Rect& r : R_.map.rocks) {
            for (int y = std::max(0, r.y0); y < std::min(H_, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W_, r.x1); ++x)
                    rocks_[idx(x, y)] = 1;
        }
        for (const Rect& r : R_.map.peaks) {
            for (int y = std::max(0, r.y0); y < std::min(H_, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W_, r.x1); ++x)
                    rocks_[idx(x, y)] = 1;
        }

        // Precompute jet clearance map from peak rectangles (in world units).
        if (unit_ == U_JET) {
            build_peak_maps();
        }

        // Parse params once (immutable during battle).
        parse_params();

        // Precompute core flow field for ground units (only rocks blocked initially).
        if (!turret_ && unit_ != U_JET) {
            const int cs = R_.b[B_CORE].size;
            if (attack_) {
                to_core_ = bfs_rect(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, rocks_);
            } else {
                to_core_.clear();
            }
            if (via_idx_ < via_.size()) {
                to_via_ = bfs_rect(via_[via_idx_].x, via_[via_idx_].y, via_[via_idx_].x + 1, via_[via_idx_].y + 1, rocks_);
            }
            if (has_breach_) {
                to_breach_ = bfs_rect(breach_.x, breach_.y, breach_.x + 1, breach_.y + 1, rocks_);
            }
        }
        ready_ = true;
    }

    sj::Value act(const sj::Value& obs) {
        sj::Value a = sj::Value::object();
        if (!ready_) return a;
        if (const sj::Value* sv = obs.find("self")) self_ = *sv;
        tick_ = obs.get_int("tick", 0);
        pending_say_.clear();
        pending_mem_slot_ = -1;
        pending_mem_text_.clear();

        read_obs(obs);

        // Build-in-progress turrets cannot fire, only report.
        if (turret_ && self_.get_int("buildLeft", 0) > 0) {
            turret_report();
            flush_comms(a);
            return a;
        }

        if (program_ == "intercept") {
            do_intercept(a);
            turret_report();
        } else if (program_ == "turret") {
            do_turret(a);
            turret_report();
        } else if (program_ == "guard") {
            do_guard(a);
        } else if (program_ == "def_jet") {
            do_def_jet(a);
        } else if (program_ == "mech_breach") {
            do_mech_breach(a);
        } else if (program_ == "tank_push") {
            do_tank_push(a);
        } else if (program_ == "escort") {
            do_escort(a);
        } else if (program_ == "jet_strike") {
            do_jet_strike(a);
        } else if (program_ == "car_scout") {
            do_car_scout(a);
        }

        flush_comms(a);
        return a;
    }

private:
    Rules R_;
    sj::Value self_;
    int W_ = 64, H_ = 40;
    i64 CELL_ = 1000;
    bool ready_ = false, turret_ = false, attack_ = false;
    int id_ = 0, unit_ = -1, weapon_ = -1;
    std::string raw_program_, program_;
    i64 tick_ = 0;
    i64 post_x_ = 0, post_y_ = 0;
    int post_cell_x_ = 0, post_cell_y_ = 0;

    std::vector<char> rocks_;
    std::vector<i64> peak_clear_;
    std::vector<char> peak_strict_, peak_loose_;
    std::vector<int> to_core_, to_via_, to_breach_;

    // Cached dynamic building grid & BFS for defenders/attackers
    uint64_t def_bldg_hash_ = 0;
    int def_goal_cx_ = -1, def_goal_cy_ = -1;
    std::vector<int> def_field_;
    std::vector<char> def_blocked_;
    std::vector<int> jet_field_;
    int jet_goal_cx_ = -1, jet_goal_cy_ = -1;
    bool jet_field_strict_ = true;

    // Parsed params
    std::vector<PointI> via_;
    size_t via_idx_ = 0;
    bool has_breach_ = false;
    PointI breach_;
    std::vector<PointI> target_cells_;
    std::vector<int> target_ids_;
    std::vector<int> target_types_;
    std::vector<PointI> peers_;
    std::vector<PointI> guard_pts_;
    bool has_rally_ = false;
    PointI rally_;
    bool has_post_param_ = false;
    PointI post_param_;
    bool has_zone_ = false;
    Rect zone_{};
    i64 wait_tick_ = 0;
    i64 max_wait_tick_ = -1;
    i64 sync_x_ = -1;
    i64 radius_ = 14000;
    i64 standoff_ = -1;
    i64 follow_dist_ = 3500;
    i64 follow_min_dist_ = 1800;
    i64 min_bomb_value_ = 90;
    bool auto_bomb_ = true;
    bool team_memory_ = true;
    bool avoid_aa_ = false;
    bool kite_ = false;
    bool hold_line_ = false;
    bool sweep_ = false;
    bool scout_ = false;
    bool raid_ = false;
    bool units_first_ = false;
    bool core_first_ = false;
    bool ignore_walls_ = false;
    bool keep_high_speed_ = true;
    bool has_spread_ = false;
    int spread_x_ = 0, spread_y_ = 0;
    std::string bomb_mode_ = "auto";
    std::string rocket_mode_ = "auto";
    std::string orbit_mode_ = "pass";
    std::string prefer_layer_ = "auto";
    std::string follow_type_ = "";
    std::string prefer_ = "";
    int patrol_idx_ = 0;
    std::vector<PointI> patrol_;
    bool has_leash_x_ = false;
    i64 leash_min_x_ = 0, leash_max_x_ = 64000;
    bool hold_for_bomb_ = false;
    bool has_max_range_ = false;
    i64 max_range_ = 0;
    bool has_drop_at_ = false;
    PointI drop_at_;
    bool has_stay_dir_ = false;
    int stay_behind_x_ = -1;

    // Runtime state
    std::vector<SeenUnit> seen_;
    std::vector<SeenBuilding> bldgs_;
    std::vector<SeenProj> projs_;
    std::vector<PointI> mines_;
    MemThreat mem_ground_, mem_air_, mem_breach_;
    std::vector<MemBuilding> mem_bldgs_;
    std::vector<SeenUnit> known_units_from_say_;
    i64 last_say_tick_ = -1000;
    i64 last_mem_tick_ = -1000;
    int last_mem_report_idx_ = 0;
    int attack_bldg_report_tick_ = -1000;
    bool has_last_move_ = false;
    i64 last_mx_ = 0, last_my_ = 0;
    int last_throttle_ = -1;
    bool released_via_wait_ = false;
    std::string pending_say_;
    int pending_mem_slot_ = -1;
    std::string pending_mem_text_;
    int stuck_ticks_ = 0;
    i64 prev_x_ = -1, prev_y_ = -1;
    int orbit_dir_ = 1;
    int bomb_bait_done_ = 0;
    int last_target_id_ = -1;

    // Remembered enemy buildings seen directly (persistent inside this unit process)
    struct RememberedB {
        int id = -1, type = -1, x = 0, y = 0, size = 1, hp = 0;
        i64 seen_tick = 0;
        bool destroyed = false;
    };
    std::vector<RememberedB> rem_bldgs_;

    size_t idx(int x, int y) const { return static_cast<size_t>(y * W_ + x); }
    i64 cx() const { return self_.get_int(turret_ ? "cx" : "x", 0); }
    i64 cy() const { return self_.get_int(turret_ ? "cy" : "y", 0); }
    i64 cell_center(int c) const { return static_cast<i64>(c) * CELL_ + CELL_ / 2; }
    i64 range() const {
        i64 r = self_.get_int("range", weapon_ >= 0 ? R_.b[weapon_].range : (unit_ >= 0 ? R_.u[unit_].range : 0));
        if (has_max_range_ && max_range_ > 0 && max_range_ < r) r = max_range_;
        return r;
    }
    i64 shot_speed() const {
        return self_.get_int("shotSpeed", weapon_ >= 0 ? R_.b[weapon_].shot_speed : (unit_ >= 0 ? R_.u[unit_].shot_speed : 0));
    }
    int turn_deg() const {
        return static_cast<int>(self_.get_int("turnDeg", weapon_ >= 0 ? R_.b[weapon_].turn_deg : 0));
    }
    int cooldown() const { return static_cast<int>(self_.get_int("cooldown", 0)); }
    int aim_deg() const { return static_cast<int>(self_.get_int("aim", turret_ ? 180 : (attack_ ? 0 : 180))); }
    const int* dmg_table() const { return weapon_ >= 0 ? R_.b[weapon_].damage : R_.u[std::max(0, unit_)].damage; }
    bool is_bomber_loaded() const {
        const auto* b = self_.find("bomb");
        return unit_ == U_JET && b && b->is_bool() && b->b;
    }
    i64 bldg_rect_dist2(const SeenBuilding& b, i64 px, i64 py) const {
        return rect_dist2_static(b.x * CELL_, b.y * CELL_, (b.x + b.size) * CELL_, (b.y + b.size) * CELL_, px, py);
    }
    i64 core_dist2(i64 px, i64 py) const {
        const int cs = R_.b[B_CORE].size;
        return rect_dist2_static(R_.map.core_x * CELL_, R_.map.core_y * CELL_,
                                 (R_.map.core_x + cs) * CELL_, (R_.map.core_y + cs) * CELL_, px, py);
    }
    i64 core_cx() const { return R_.map.core_x * CELL_ + R_.b[B_CORE].size * CELL_ / 2; }
    i64 core_cy() const { return R_.map.core_y * CELL_ + R_.b[B_CORE].size * CELL_ / 2; }

    void resolve_program() {
        if (turret_) {
            if (weapon_ == B_INTERCEPTOR) program_ = "intercept";
            else program_ = "turret";
            return;
        }
        if (raw_program_ == "guard" || raw_program_ == "def_jet" || raw_program_ == "mech_breach" ||
            raw_program_ == "tank_push" || raw_program_ == "escort" || raw_program_ == "jet_strike" ||
            raw_program_ == "car_scout") {
            program_ = raw_program_;
            if (unit_ == U_JET && (program_ == "guard")) program_ = "def_jet";
            if (unit_ == U_JET && (program_ != "def_jet" && program_ != "jet_strike")) program_ = attack_ ? "jet_strike" : "def_jet";
            if (unit_ == U_MECH && (program_ == "tank_push" || program_ == "escort" || program_ == "car_scout"))
                program_ = "mech_breach";
            return;
        }
        // Smart dispatch for "assault", "default", or unknown names.
        if (!attack_) {
            program_ = (unit_ == U_JET) ? "def_jet" : "guard";
        } else {
            if (unit_ == U_JET) program_ = "jet_strike";
            else if (unit_ == U_MECH) program_ = "mech_breach";
            else if (unit_ == U_CAR) program_ = "car_scout";
            else if (unit_ == U_TRUCK) {
                if (weapon_ == B_AT) program_ = "tank_push";
                else program_ = "escort";
            } else {
                program_ = "tank_push";
            }
        }
    }

    void parse_params() {
        const sj::Value* p = self_.find("params");
        if (!p || !p->is_object()) {
            orbit_dir_ = (id_ % 2 == 0) ? 1 : -1;
            return;
        }
        orbit_dir_ = (p->get_int("orbit_dir", (id_ % 2 == 0) ? 1 : -1) >= 0) ? 1 : -1;
        read_cell_list(p->find("via"), W_, H_, via_);
        if (const sj::Value* r = p->find("route")) {
            if (via_.empty()) read_cell_list(r, W_, H_, via_);
        }
        PointI br;
        if (read_cell_pair(p->find("breach"), W_, H_, br)) {
            has_breach_ = true;
            breach_ = br;
        }
        read_cell_list(p->find("targets"), W_, H_, target_cells_);
        if (const sj::Value* tl = p->find("target_cells")) {
            if (target_cells_.empty()) read_cell_list(tl, W_, H_, target_cells_);
        }
        if (const sj::Value* ti = p->find("target_ids"); ti && ti->is_array()) {
            for (const sj::Value& v : ti->a) {
                int64_t x = 0;
                if (v.as_int(x) && x >= 0) target_ids_.push_back(static_cast<int>(x));
            }
        }
        if (const sj::Value* tt = p->find("target_types"); tt && tt->is_array()) {
            for (const sj::Value& v : tt->a) {
                if (v.is_string()) {
                    int bt = find_name(B_NAMES, B_COUNT, v.s);
                    if (bt >= 0) target_types_.push_back(bt);
                }
            }
        }
        // Also accept numeric building ids in "first" (starter compat) or "targets"
        if (const sj::Value* fl = p->find("first"); fl && fl->is_array()) {
            for (const sj::Value& v : fl->a) {
                int64_t x = 0;
                if (v.as_int(x) && x >= 0) target_ids_.push_back(static_cast<int>(x));
            }
        }
        read_cell_list(p->find("peers"), W_, H_, peers_);
        read_cell_list(p->find("guard_pts"), W_, H_, guard_pts_);
        read_cell_list(p->find("patrol"), W_, H_, patrol_);
        PointI rl;
        if (read_cell_pair(p->find("rally"), W_, H_, rl)) {
            has_rally_ = true;
            rally_ = rl;
        }
        PointI pp;
        if (read_cell_pair(p->find("post"), W_, H_, pp)) {
            has_post_param_ = true;
            post_param_ = pp;
            post_x_ = cell_center(pp.x);
            post_y_ = cell_center(pp.y);
            post_cell_x_ = pp.x;
            post_cell_y_ = pp.y;
        }
        PointI da;
        if (read_cell_pair(p->find("drop_at"), W_, H_, da)) {
            has_drop_at_ = true;
            drop_at_ = da;
        }
        if (const sj::Value* z = p->find("zone"); z && z->is_array() && z->a.size() == 4) {
            int64_t x0, y0, x1, y1;
            if (z->a[0].as_int(x0) && z->a[1].as_int(y0) && z->a[2].as_int(x1) && z->a[3].as_int(y1)) {
                has_zone_ = true;
                zone_ = {static_cast<int>(x0), static_cast<int>(y0), static_cast<int>(x1), static_cast<int>(y1)};
            }
        }
        if (const sj::Value* lx = p->find("leash_x"); lx && lx->is_array() && lx->a.size() == 2) {
            int64_t a0, a1;
            if (lx->a[0].as_int(a0) && lx->a[1].as_int(a1)) {
                has_leash_x_ = true;
                leash_min_x_ = a0 * CELL_;
                leash_max_x_ = a1 * CELL_;
            }
        }
        if (p->has("stay_behind_x")) stay_behind_x_ = static_cast<int>(p->get_int("stay_behind_x", -1));
        if (p->has("wait_tick")) wait_tick_ = p->get_int("wait_tick", 0);
        else if (p->has("wait_sec")) wait_tick_ = p->get_int("wait_sec", 0) * R_.tick_rate;
        if (p->has("max_wait_sec")) max_wait_tick_ = p->get_int("max_wait_sec", -1) * R_.tick_rate;
        if (p->has("sync_x")) sync_x_ = p->get_int("sync_x", -1) * CELL_;
        if (p->has("radius")) radius_ = p->get_int("radius", 14) * CELL_;
        if (p->has("standoff")) standoff_ = p->get_int("standoff", -1);
        if (p->has("follow_dist")) follow_dist_ = p->get_int("follow_dist", 3500);
        if (p->has("follow_min_dist")) follow_min_dist_ = p->get_int("follow_min_dist", 1800);
        if (p->has("min_bomb_value")) min_bomb_value_ = p->get_int("min_bomb_value", 90);
        if (p->has("max_range")) { has_max_range_ = true; max_range_ = p->get_int("max_range", 0); }

        if (const auto* v = p->find("auto_bomb"); v && v->is_bool()) auto_bomb_ = v->b;
        if (const auto* v = p->find("team_memory"); v && v->is_bool()) team_memory_ = v->b;
        if (const auto* v = p->find("avoid_aa"); v && v->is_bool()) avoid_aa_ = v->b;
        if (const auto* v = p->find("kite"); v && v->is_bool()) kite_ = v->b;
        if (const auto* v = p->find("hold_line"); v && v->is_bool()) hold_line_ = v->b;
        if (const auto* v = p->find("sweep"); v && v->is_bool()) sweep_ = v->b;
        if (const auto* v = p->find("scout"); v && v->is_bool()) scout_ = v->b;
        if (const auto* v = p->find("raid"); v && v->is_bool()) raid_ = v->b;
        if (const auto* v = p->find("units_first"); v && v->is_bool()) units_first_ = v->b;
        if (const auto* v = p->find("core_first"); v && v->is_bool()) core_first_ = v->b;
        if (const auto* v = p->find("ignore_walls"); v && v->is_bool()) ignore_walls_ = v->b;
        if (const auto* v = p->find("keep_high_speed"); v && v->is_bool()) keep_high_speed_ = v->b;
        if (const auto* v = p->find("hold_for_bomb"); v && v->is_bool()) hold_for_bomb_ = v->b;

        if (const sj::Value* sp = p->find("spread"); sp && sp->is_array() && sp->a.size() == 2) {
            int64_t sx, sy;
            if (sp->a[0].as_int(sx) && sp->a[1].as_int(sy)) {
                has_spread_ = true;
                spread_x_ = static_cast<int>(sx);
                spread_y_ = static_cast<int>(sy);
            }
        }
        bomb_mode_ = p->get_string("bomb_mode", auto_bomb_ ? "auto" : "never");
        if (!auto_bomb_ && p->get_string("bomb_mode", "").empty()) bomb_mode_ = "never";
        rocket_mode_ = p->get_string("rocket_mode", "auto");
        orbit_mode_ = p->get_string("orbit", "pass");
        prefer_layer_ = p->get_string("prefer_layer", "auto");
        follow_type_ = p->get_string("follow", "");
        prefer_ = p->get_string("prefer", "");
    }

    // ---- Peak safety maps & exact rollout ----

    i64 dist_to_peaks2(i64 px, i64 py) const {
        if (R_.map.peaks.empty()) return INF64;
        i64 best = INF64;
        for (const Rect& p : R_.map.peaks) {
            const i64 d2 = rect_dist2_static(p.x0 * CELL_, p.y0 * CELL_, p.x1 * CELL_, p.y1 * CELL_, px, py);
            if (d2 < best) best = d2;
        }
        return best;
    }

    bool hits_peak_margin(i64 px, i64 py, i64 margin) const {
        const i64 m2 = margin * margin;
        for (const Rect& p : R_.map.peaks) {
            const i64 d2 = rect_dist2_static(p.x0 * CELL_, p.y0 * CELL_, p.x1 * CELL_, p.y1 * CELL_, px, py);
            if (d2 < m2) return true;
        }
        return false;
    }

    bool seg_hits_peak_margin(i64 ax, i64 ay, i64 bx, i64 by, i64 margin) const {
        for (const Rect& p : R_.map.peaks) {
            const i64 x0 = p.x0 * CELL_ - margin;
            const i64 y0 = p.y0 * CELL_ - margin;
            const i64 x1 = p.x1 * CELL_ + margin;
            const i64 y1 = p.y1 * CELL_ + margin;
            if (seg_intersects_aabb(ax, ay, bx, by, x0, y0, x1, y1)) return true;
        }
        return false;
    }

    void build_peak_maps() {
        peak_clear_.assign(static_cast<size_t>(W_ * H_), 6000);
        peak_strict_.assign(static_cast<size_t>(W_ * H_), 0);
        peak_loose_.assign(static_cast<size_t>(W_ * H_), 0);
        if (R_.map.peaks.empty()) return;
        for (int y = 0; y < H_; ++y) {
            for (int x = 0; x < W_; ++x) {
                const i64 px = cell_center(x), py = cell_center(y);
                const i64 d2 = dist_to_peaks2(px, py);
                const i64 d = isqrt(d2);
                peak_clear_[idx(x, y)] = std::min<i64>(6000, d);
                if (d < 450) peak_loose_[idx(x, y)] = 1;
                if (d < 900) peak_strict_[idx(x, y)] = 1;
            }
        }
    }

    // Weighted Dijkstra from goal cell, preferring valleys with wider clearance from peaks.
    std::vector<int> jet_dijkstra(int gx, int gy, bool strict) const {
        gx = std::clamp(gx, 0, W_ - 1);
        gy = std::clamp(gy, 0, H_ - 1);
        const auto& blk = strict ? peak_strict_ : peak_loose_;
        const int N = W_ * H_;
        std::vector<int> dist(static_cast<size_t>(N), INT_MAX);
        // Find closest passable cell if goal is inside a peak buffer.
        int sgx = gx, sgy = gy;
        if (blk[idx(sgx, sgy)]) {
            int best_d = INT_MAX;
            for (int y = std::max(0, gy - 4); y <= std::min(H_ - 1, gy + 4); ++y) {
                for (int x = std::max(0, gx - 4); x <= std::min(W_ - 1, gx + 4); ++x) {
                    if (!blk[idx(x, y)]) {
                        int d2 = (x - gx) * (x - gx) + (y - gy) * (y - gy);
                        if (d2 < best_d) { best_d = d2; sgx = x; sgy = y; }
                    }
                }
            }
        }
        using Node = std::pair<int, int>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> pq;
        dist[idx(sgx, sgy)] = 0;
        pq.push({0, sgy * W_ + sgx});
        static const int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        static const int DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        while (!pq.empty()) {
            const auto [cd, c] = pq.top();
            pq.pop();
            if (cd != dist[static_cast<size_t>(c)]) continue;
            const int ux = c % W_, uy = c / W_;
            for (int k = 0; k < 8; ++k) {
                const int nx = ux + DX[k], ny = uy + DY[k];
                if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                const size_t ni = idx(nx, ny);
                if (blk[ni]) continue;
                if (k >= 4 && (blk[idx(ux, ny)] || blk[idx(nx, uy)])) continue;
                int step_cost = (k < 4) ? 10 : 14;
                if (!R_.map.peaks.empty()) {
                    const i64 clr = peak_clear_[ni];
                    if (clr < 900) step_cost += 40;
                    else if (clr < 1400) step_cost += 12;
                    else if (clr < 2000) step_cost += 3;
                }
                const int nd = cd + step_cost;
                if (nd < dist[ni]) {
                    dist[ni] = nd;
                    pq.push({nd, ny * W_ + nx});
                }
            }
        }
        return dist;
    }

    // Choose a peak-safe lookahead waypoint toward (goal_x, goal_y).
    Point64 jet_route_waypoint(i64 goal_x, i64 goal_y) {
        if (R_.map.peaks.empty()) return {goal_x, goal_y};
        const i64 sx = cx(), sy = cy();
        // Fast path: straight segment clears all peaks with comfortable margin.
        if (!seg_hits_peak_margin(sx, sy, goal_x, goal_y, 850)) return {goal_x, goal_y};

        const int gx = static_cast<int>(clamp_i(goal_x / CELL_, 0, W_ - 1));
        const int gy = static_cast<int>(clamp_i(goal_y / CELL_, 0, H_ - 1));
        const int scx = static_cast<int>(clamp_i(sx / CELL_, 0, W_ - 1));
        const int scy = static_cast<int>(clamp_i(sy / CELL_, 0, H_ - 1));

        if (jet_field_.empty() || jet_goal_cx_ != gx || jet_goal_cy_ != gy) {
            jet_field_ = jet_dijkstra(gx, gy, true);
            jet_field_strict_ = true;
            jet_goal_cx_ = gx;
            jet_goal_cy_ = gy;
            if (jet_field_[idx(scx, scy)] == INT_MAX) {
                jet_field_ = jet_dijkstra(gx, gy, false);
                jet_field_strict_ = false;
            }
        }
        if (jet_field_[idx(scx, scy)] == INT_MAX && jet_field_strict_) {
            jet_field_ = jet_dijkstra(gx, gy, false);
            jet_field_strict_ = false;
        }
        const auto& blk = jet_field_strict_ ? peak_strict_ : peak_loose_;
        int curx = scx, cury = scy;
        // If standing inside strict buffer, step to nearest passable neighbor first.
        if (jet_field_[idx(curx, cury)] == INT_MAX) {
            i64 best_c = -1;
            int bx = curx, by = cury;
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    const int nx = curx + dx, ny = cury + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    if (jet_field_[idx(nx, ny)] < INT_MAX && peak_clear_[idx(nx, ny)] > best_c) {
                        best_c = peak_clear_[idx(nx, ny)];
                        bx = nx;
                        by = ny;
                    }
                }
            }
            return {cell_center(bx), cell_center(by)};
        }

        Point64 best_wp = {cell_center(curx), cell_center(cury)};
        static const int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        static const int DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        for (int step = 0; step < 18; ++step) {
            int cur_d = jet_field_[idx(curx, cury)];
            int bx = -1, by = -1, bd = cur_d;
            for (int k = 0; k < 8; ++k) {
                const int nx = curx + DX[k], ny = cury + DY[k];
                if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                if (blk[idx(nx, ny)]) continue;
                if (k >= 4 && (blk[idx(curx, ny)] || blk[idx(nx, cury)])) continue;
                const int nd = jet_field_[idx(nx, ny)];
                if (nd < bd) { bd = nd; bx = nx; by = ny; }
            }
            if (bx < 0) break;
            const i64 wx = cell_center(bx), wy = cell_center(by);
            if (!seg_hits_peak_margin(sx, sy, wx, wy, 700)) {
                best_wp = {wx, wy};
            } else if (step >= 1) {
                break;
            }
            curx = bx;
            cury = by;
            if (curx == gx && cury == gy) break;
        }
        return best_wp;
    }

    // Exact jet rollout safety check using Engine::step_air_velocity.
    // Returns ticks survived without hitting peak (up to max_ticks), and min clearance squared.
    int jet_rollout_safe(i64 wx, i64 wy, i64 throttle, int max_ticks, i64 margin, i64* out_min_d2 = nullptr) const {
        i64 px = cx(), py = cy();
        i64 vx = self_.get_int("vx", attack_ ? R_.u[U_JET].min_speed : -R_.u[U_JET].min_speed);
        i64 vy = self_.get_int("vy", 0);
        const i64 limit = self_.get_int("speedLimit", is_bomber_loaded() ? R_.u[U_JET].bomb.loaded_speed : R_.u[U_JET].speed);
        const i64 min_sp = R_.u[U_JET].min_speed;
        const i64 th = clamp_i(throttle, min_sp, R_.u[U_JET].speed);
        const i64 Wmax = W_ * CELL_ + R_.air_margin;
        const i64 Hmax = H_ * CELL_ + R_.air_margin;
        i64 min_d2 = INF64;
        for (int t = 0; t < max_ticks; ++t) {
            Engine::step_air_velocity(vx, vy, wx - px, wy - py, th, limit, R_.u[U_JET]);
            px = clamp_i(px + vx, -R_.air_margin, Wmax);
            py = clamp_i(py + vy, -R_.air_margin, Hmax);
            const i64 d2 = dist_to_peaks2(px, py);
            if (d2 < min_d2) min_d2 = d2;
            if (d2 < margin * margin) {
                if (out_min_d2) *out_min_d2 = min_d2;
                return t;
            }
        }
        if (out_min_d2) *out_min_d2 = min_d2;
        return max_ticks;
    }

    // Check if committing (wx, wy, th) for 3 ticks allows surviving the next 20 ticks via either
    // continuing, hard left turn at min speed, or hard right turn at min speed.
    bool jet_command_safe(i64 wx, i64 wy, i64 th) const {
        if (R_.map.peaks.empty()) return true;
        i64 px = cx(), py = cy();
        i64 vx = self_.get_int("vx", attack_ ? R_.u[U_JET].min_speed : -R_.u[U_JET].min_speed);
        i64 vy = self_.get_int("vy", 0);
        const i64 limit = self_.get_int("speedLimit", is_bomber_loaded() ? R_.u[U_JET].bomb.loaded_speed : R_.u[U_JET].speed);
        const i64 min_sp = R_.u[U_JET].min_speed;
        const i64 Wmax = W_ * CELL_ + R_.air_margin;
        const i64 Hmax = H_ * CELL_ + R_.air_margin;
        const i64 m_strict = 435;
        const i64 m_hard = 410;
        // First 3 ticks: committed command.
        for (int t = 0; t < R_.decision_ticks; ++t) {
            Engine::step_air_velocity(vx, vy, wx - px, wy - py, th, limit, R_.u[U_JET]);
            px = clamp_i(px + vx, -R_.air_margin, Wmax);
            py = clamp_i(py + vy, -R_.air_margin, Hmax);
            if (dist_to_peaks2(px, py) < m_hard * m_hard) return false;
        }
        // Then check if continuing OR a hard left/right turn at min_speed survives 20 more ticks.
        const auto escape_ok = [&](int mode) {
            i64 ex = px, ey = py, evx = vx, evy = vy;
            for (int t = 0; t < 20; ++t) {
                i64 dx = wx - ex, dy = wy - ey;
                if (mode == 1) { dx = -evy; dy = evx; }       // continuous left
                else if (mode == 2) { dx = evy; dy = -evx; }  // continuous right
                else if (mode == 3) { dx = evx; dy = evy; }   // straight brake
                const i64 eth = (mode == 0) ? th : min_sp;
                Engine::step_air_velocity(evx, evy, dx, dy, eth, limit, R_.u[U_JET]);
                ex = clamp_i(ex + evx, -R_.air_margin, Wmax);
                ey = clamp_i(ey + evy, -R_.air_margin, Hmax);
                const i64 req = (t < 8) ? m_strict : m_hard;
                if (dist_to_peaks2(ex, ey) < req * req) return false;
            }
            return true;
        };
        return escape_ok(0) || escape_ok(1) || escape_ok(2) || escape_ok(3);
    }

    void issue_jet_move(sj::Value& a, i64 gx, i64 gy, i64 desired_th) {
        const auto& jet = R_.u[U_JET];
        const i64 limit = self_.get_int("speedLimit", is_bomber_loaded() ? jet.bomb.loaded_speed : jet.speed);
        const i64 sx = cx(), sy = cy();
        i64 vx = self_.get_int("vx", attack_ ? jet.min_speed : -jet.min_speed);
        i64 vy = self_.get_int("vy", 0);

        gx = clamp_i(gx, -R_.air_margin, W_ * CELL_ + R_.air_margin);
        gy = clamp_i(gy, -R_.air_margin, H_ * CELL_ + R_.air_margin);
        i64 th = clamp_i(desired_th, jet.min_speed, jet.speed);

        if (!R_.map.peaks.empty()) {
            const bool aligned = in_fire_cone(vx, vy, gx - sx, gy - sy, 32);
            if (!aligned && keep_high_speed_) {
                th = std::min(th, jet.min_speed);
            }
            if (!jet_command_safe(gx, gy, th)) {
                // First try slowing to min_speed toward the same waypoint.
                if (jet_command_safe(gx, gy, jet.min_speed)) {
                    th = jet.min_speed;
                } else {
                    // Search angular deviations from current velocity at min_speed.
                    static const int OFFSETS[16] = {20, -20, 40, -40, 65, -65, 90, -90,
                                                    115, -115, 140, -140, 165, -165, 0, 180};
                    const int cur_ang = best_angle(vx, vy);
                    bool found_safe = false;
                    i64 best_score = -INF64;
                    i64 best_wx = gx, best_wy = gy, best_th = jet.min_speed;
                    const i64 goal_dx = gx - sx, goal_dy = gy - sy;
                    const i64 gnorm = std::max<i64>(1, isqrt(goal_dx * goal_dx + goal_dy * goal_dy));
                    for (int off : OFFSETS) {
                        const int ang = (cur_ang + off + 360) % 360;
                        const i64 dx = cos_deg(ang), dy = sin_deg(ang);
                        const i64 wx = clamp_i(sx + dx * 4000 / TRIG_SCALE, -R_.air_margin, W_ * CELL_ + R_.air_margin);
                        const i64 wy = clamp_i(sy + dy * 4000 / TRIG_SCALE, -R_.air_margin, H_ * CELL_ + R_.air_margin);
                        if (jet_command_safe(wx, wy, jet.min_speed)) {
                            const i64 prog = (dx * goal_dx + dy * goal_dy) / gnorm;
                            if (!found_safe || prog > best_score) {
                                found_safe = true;
                                best_score = prog;
                                best_wx = wx;
                                best_wy = wy;
                                best_th = jet.min_speed;
                            }
                        }
                    }
                    if (!found_safe) {
                        // Pick direction that survives longest & maximizes clearance.
                        int best_t = -1;
                        i64 best_clr = -1;
                        for (int off : OFFSETS) {
                            const int ang = (cur_ang + off + 360) % 360;
                            const i64 wx = clamp_i(sx + cos_deg(ang) * 4000 / TRIG_SCALE, -R_.air_margin, W_ * CELL_ + R_.air_margin);
                            const i64 wy = clamp_i(sy + sin_deg(ang) * 4000 / TRIG_SCALE, -R_.air_margin, H_ * CELL_ + R_.air_margin);
                            i64 md2 = 0;
                            const int st = jet_rollout_safe(wx, wy, jet.min_speed, 26, 405, &md2);
                            if (st > best_t || (st == best_t && md2 > best_clr)) {
                                best_t = st;
                                best_clr = md2;
                                best_wx = wx;
                                best_wy = wy;
                                best_th = jet.min_speed;
                            }
                        }
                    }
                    gx = best_wx;
                    gy = best_wy;
                    th = best_th;
                }
            }
        }
        (void)limit;
        if (!has_last_move_ || std::abs(gx - last_mx_) > 8 || std::abs(gy - last_my_) > 8) {
            a.set("move", sj::ints({gx, gy}));
            has_last_move_ = true;
            last_mx_ = gx;
            last_my_ = gy;
        }
        if (last_throttle_ != static_cast<int>(th)) {
            a.set("throttle", sj::Value::integer(th));
            last_throttle_ = static_cast<int>(th);
        }
    }

    void issue_ground_move(sj::Value& a, i64 mx, i64 my) {
        mx = clamp_i(mx, 0, W_ * CELL_);
        my = clamp_i(my, 0, H_ * CELL_);
        if (!has_last_move_ || std::abs(mx - last_mx_) > 4 || std::abs(my - last_my_) > 4) {
            a.set("move", sj::ints({mx, my}));
            has_last_move_ = true;
            last_mx_ = mx;
            last_my_ = my;
        }
    }

    // ---- Observation & Comms ----

    void read_obs(const sj::Value& obs) {
        seen_.clear();
        bldgs_.clear();
        projs_.clear();
        mines_.clear();
        known_units_from_say_.clear();

        const std::string mine = turret_ ? "defense" : self_.get_string("side", "");
        if (const sj::Value* ul = obs.find("units"); ul && ul->is_array()) {
            seen_.reserve(ul->a.size());
            for (const sj::Value& u : ul->a) {
                SeenUnit s;
                s.id = static_cast<int>(u.get_int("id", 0));
                s.type = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                s.module = find_name(B_NAMES, B_COUNT, u.get_string("module", ""));
                s.hp = static_cast<int>(u.get_int("hp", 1));
                s.cooldown = static_cast<int>(u.get_int("cooldown", 0));
                s.aim = static_cast<int>(u.get_int("aim", -1));
                s.enemy = u.get_string("side", "") != mine;
                const auto* bm = u.find("bomb");
                s.bomb = bm && bm->is_bool() && bm->b;
                s.x = u.get_int("x", 0);
                s.y = u.get_int("y", 0);
                s.vx = u.get_int("vx", 0);
                s.vy = u.get_int("vy", 0);
                s.speed_limit = u.get_int("speedLimit", 0);
                s.program = u.get_string("program", "");
                seen_.push_back(std::move(s));
            }
        }
        if (const sj::Value* bl = obs.find("buildings"); bl && bl->is_array()) {
            bldgs_.reserve(bl->a.size());
            for (const sj::Value& b : bl->a) {
                SeenBuilding v;
                v.id = static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.seat = static_cast<int>(b.get_int("seat", -1));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                v.hp = static_cast<int>(b.get_int("hp", 1));
                v.build_left = static_cast<int>(b.get_int("buildLeft", 0));
                v.aim = static_cast<int>(b.get_int("aim", 180));
                v.cooldown = static_cast<int>(b.get_int("cooldown", 0));
                bldgs_.push_back(v);
                if (attack_) update_remembered_bldg(v);
            }
            if (attack_) prune_remembered_bldgs();
        }
        if (const sj::Value* pl = obs.find("projectiles"); pl && pl->is_array()) {
            projs_.reserve(pl->a.size());
            for (const sj::Value& p : pl->a) {
                SeenProj sp;
                sp.id = static_cast<int>(p.get_int("id", -1));
                sp.kind = parse_pkind(p.get_string("kind", ""));
                sp.is_bomb = (sp.kind == -2);
                sp.enemy = p.get_string("side", "") != mine;
                const auto* lk = p.find("locked");
                sp.locked = lk && lk->is_bool() && lk->b;
                sp.x = p.get_int("x", 0);
                sp.y = p.get_int("y", 0);
                sp.vx = p.get_int("vx", 0);
                sp.vy = p.get_int("vy", 0);
                sp.impact_tick = p.get_int("impactTick", -1);
                sp.target = static_cast<int>(p.get_int("target", -1));
                projs_.push_back(sp);
            }
        }
        if (const sj::Value* ml = obs.find("mines"); ml && ml->is_array()) {
            for (const sj::Value& m : ml->a) {
                PointI pi;
                if (read_cell_pair(&m, W_, H_, pi)) mines_.push_back(pi);
            }
        }
        read_memory(obs);
        if (prev_x_ >= 0 && dist2_i(cx(), cy(), prev_x_, prev_y_) < 400) stuck_ticks_ += R_.decision_ticks;
        else stuck_ticks_ = 0;
        prev_x_ = cx();
        prev_y_ = cy();
    }

    void update_remembered_bldg(const SeenBuilding& v) {
        for (RememberedB& rb : rem_bldgs_) {
            if (rb.id == v.id) {
                rb.hp = v.hp;
                rb.seen_tick = tick_;
                rb.destroyed = false;
                return;
            }
        }
        rem_bldgs_.push_back({v.id, v.type, v.x, v.y, v.size, v.hp, tick_, false});
    }

    void prune_remembered_bldgs() {
        const i64 vis2 = sq(self_.get_int("vision", unit_ >= 0 ? R_.u[unit_].vision : 10000));
        for (RememberedB& rb : rem_bldgs_) {
            if (rb.destroyed) continue;
            if (rect_dist2_static(rb.x * CELL_, rb.y * CELL_, (rb.x + rb.size) * CELL_, (rb.y + rb.size) * CELL_, cx(), cy()) <= vis2) {
                bool still = false;
                for (const SeenBuilding& v : bldgs_) {
                    if (v.id == rb.id) { still = true; break; }
                }
                if (!still) rb.destroyed = true;
            }
        }
    }

    void read_memory(const sj::Value& obs) {
        mem_bldgs_.clear();
        const sj::Value* mem = obs.find("memory");
        if (mem && mem->is_array()) {
            for (const sj::Value& e : mem->a) {
                const int slot = static_cast<int>(e.get_int("slot", -1));
                const i64 t = e.get_int("tick", -1);
                const std::string text = e.get_string("text", "");
                if (slot < 0 || text.empty()) continue;
                if (!attack_) {
                    char kind = 0;
                    long long ex = 0, ey = 0;
                    int cnt = 1;
                    if (std::sscanf(text.c_str(), "%c %lld %lld %d", &kind, &ex, &ey, &cnt) >= 3) {
                        if (slot == 0 && (kind == 'g' || kind == 'e')) {
                            mem_ground_ = {true, ex, ey, cnt, t};
                        } else if (slot == 1 && kind == 'a') {
                            mem_air_ = {true, ex, ey, cnt, t};
                        } else if (slot == 2 && kind == 'b') {
                            mem_breach_ = {true, ex, ey, cnt, t};
                        }
                    }
                } else {
                    if (slot >= 0 && slot < 20) {
                        int bid = -1, btype = -1, hp = 0;
                        long long bx = 0, by = 0;
                        if (std::sscanf(text.c_str(), "t %d %d %lld %lld %d", &bid, &btype, &bx, &by, &hp) == 5) {
                            mem_bldgs_.push_back({bid, btype, bx, by, hp, t});
                        }
                    } else if (slot == 20) {
                        long long ex = 0, ey = 0;
                        int cnt = 1;
                        if (std::sscanf(text.c_str(), "u %lld %lld %d", &ex, &ey, &cnt) >= 2) {
                            mem_ground_ = {true, ex, ey, cnt, t};
                        }
                    }
                }
            }
        }
        // Fresh inbox messages override stale memory.
        if (const sj::Value* inb = obs.find("inbox"); inb && inb->is_array()) {
            for (const sj::Value& m : inb->a) {
                const std::string text = m.get_string("text", "");
                char kind = 0;
                long long ex = 0, ey = 0;
                int cnt = 1;
                if (!attack_ && std::sscanf(text.c_str(), "%c %lld %lld %d", &kind, &ex, &ey, &cnt) >= 3) {
                    if (kind == 'b') mem_breach_ = {true, ex, ey, cnt, tick_};
                    else if (kind == 'a') mem_air_ = {true, ex, ey, cnt, tick_};
                    else if (kind == 'g' || kind == 'e') mem_ground_ = {true, ex, ey, cnt, tick_};
                }
            }
        }
    }

    void queue_mem(int slot, const std::string& text) {
        if (!team_memory_ || slot < 0 || slot >= R_.memory_slots) return;
        if (static_cast<int>(text.size()) > R_.memory_slot_bytes) return;
        pending_mem_slot_ = slot;
        pending_mem_text_ = text;
        last_mem_tick_ = tick_;
    }

    void queue_say(const std::string& text) {
        if (text.empty() || static_cast<int>(text.size()) > R_.max_message_bytes) return;
        if (tick_ - last_say_tick_ < 15) return;
        pending_say_ = text;
        last_say_tick_ = tick_;
    }

    void flush_comms(sj::Value& a) {
        if (!pending_say_.empty()) a.set("say", sj::Value::str(pending_say_));
        if (pending_mem_slot_ >= 0) {
            sj::Value r = sj::Value::object();
            r.set("slot", sj::Value::integer(pending_mem_slot_));
            r.set("text", sj::Value::str(pending_mem_text_));
            a.set("remember", r);
        }
    }

    void turret_report() {
        if (tick_ - last_mem_tick_ < 18) return;
        int gcnt = 0, acnt = 0, loaded = 0;
        const SeenUnit* near_g = nullptr;
        const SeenUnit* near_a = nullptr;
        const SeenUnit* breach_g = nullptr;
        i64 ng_d2 = INF64, na_d2 = INF64, br_d2 = INF64;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy) continue;
            if (u.type == U_JET) {
                ++acnt;
                if (u.bomb) ++loaded;
                i64 d2 = core_dist2(u.x, u.y);
                if (u.bomb && (!near_a || !near_a->bomb || d2 < na_d2)) { near_a = &u; na_d2 = d2; }
                else if (!near_a || (!near_a->bomb && d2 < na_d2)) { near_a = &u; na_d2 = d2; }
            } else {
                ++gcnt;
                i64 d2 = core_dist2(u.x, u.y);
                if (d2 < ng_d2) { near_g = &u; ng_d2 = d2; }
                if (d2 <= sq(10 * CELL_) && d2 < br_d2) { breach_g = &u; br_d2 = d2; }
            }
        }
        char buf[64];
        if (breach_g && (!mem_breach_.valid || tick_ - mem_breach_.tick >= 18 || br_d2 + sq(2000) < core_dist2(mem_breach_.x, mem_breach_.y))) {
            std::snprintf(buf, sizeof buf, "b %lld %lld %d", static_cast<long long>(breach_g->x), static_cast<long long>(breach_g->y), gcnt);
            queue_mem(2, buf);
            queue_say(buf);
        } else if (near_a && (loaded > 0 || !mem_air_.valid || tick_ - mem_air_.tick >= 24)) {
            std::snprintf(buf, sizeof buf, "a %lld %lld %d", static_cast<long long>(near_a->x), static_cast<long long>(near_a->y), acnt + loaded * 10);
            queue_mem(1, buf);
            if (loaded > 0) queue_say(buf);
        } else if (near_g && (!mem_ground_.valid || tick_ - mem_ground_.tick >= 24 || ng_d2 < core_dist2(mem_ground_.x, mem_ground_.y))) {
            std::snprintf(buf, sizeof buf, "g %lld %lld %d", static_cast<long long>(near_g->x), static_cast<long long>(near_g->y), gcnt);
            queue_mem(0, buf);
            queue_say(buf);
        }
    }

    // ---- LOS & Obstruction checks ----

    bool rock_on_segment(i64 x0, i64 y0, i64 x1, i64 y1) const {
        if (R_.map.rocks.empty() && R_.map.peaks.empty()) return false;
        const i64 d = isqrt(dist2_i(x0, y0, x1, y1));
        const int steps = std::max(1, static_cast<int>((d + 249) / 250));
        for (int k = 1; k <= steps; ++k) {
            const i64 px = x0 + (x1 - x0) * k / steps;
            const i64 py = y0 + (y1 - y0) * k / steps;
            if (px < 0 || py < 0) continue;
            const int gx = static_cast<int>(px / CELL_), gy = static_cast<int>(py / CELL_);
            if (gx >= W_ || gy >= H_) continue;
            if (rocks_[idx(gx, gy)]) return true;
        }
        return false;
    }

    // Returns id of first enemy building that stops an attack-side ground projectile aimed from (x0,y0) to (x1,y1),
    // -2 if blocked by rock, or -1 if clear. Uses fast Minkowski AABB intersection for buildings.
    int ground_shot_blocker(i64 x0, i64 y0, i64 x1, i64 y1, int ignore_bldg_id = -1) const {
        const i64 r = R_.proj_radius;
        int best_b = -1;
        double best_t = 2.0;
        if (attack_) {
            const double dx = static_cast<double>(x1 - x0);
            const double dy = static_cast<double>(y1 - y0);
            for (const SeenBuilding& b : bldgs_) {
                if (b.id == ignore_bldg_id) continue;
                const double rx0 = static_cast<double>(b.x * CELL_ - r);
                const double ry0 = static_cast<double>(b.y * CELL_ - r);
                const double rx1 = static_cast<double>((b.x + b.size) * CELL_ + r);
                const double ry1 = static_cast<double>((b.y + b.size) * CELL_ + r);
                double t0 = 0.0, t1 = 1.0;
                const double p[4] = {-dx, dx, -dy, dy};
                const double q[4] = {static_cast<double>(x0) - rx0, rx1 - static_cast<double>(x0),
                                     static_cast<double>(y0) - ry0, ry1 - static_cast<double>(y0)};
                bool hit = true;
                for (int i = 0; i < 4; ++i) {
                    if (std::abs(p[i]) < 1e-12) {
                        if (q[i] < 0.0) { hit = false; break; }
                    } else {
                        const double t = q[i] / p[i];
                        if (p[i] < 0.0) { if (t > t1) { hit = false; break; } if (t > t0) t0 = t; }
                        else { if (t < t0) { hit = false; break; } if (t < t1) t1 = t; }
                    }
                }
                if (hit && t0 <= t1 && t0 < best_t) {
                    // Confirm circle distance < r (avoid false positive on exact outer corner).
                    const double hx = static_cast<double>(x0) + t0 * dx;
                    const double hy = static_cast<double>(y0) + t0 * dy;
                    const double mid = (t0 + t1) * 0.5;
                    const double mx = static_cast<double>(x0) + mid * dx;
                    const double my = static_cast<double>(y0) + mid * dy;
                    const i64 bx0 = b.x * CELL_, by0 = b.y * CELL_;
                    const i64 bx1 = (b.x + b.size) * CELL_, by1 = (b.y + b.size) * CELL_;
                    if (rect_dist2_static(bx0, by0, bx1, by1, static_cast<i64>(mx), static_cast<i64>(my)) < r * r ||
                        rect_dist2_static(bx0, by0, bx1, by1, static_cast<i64>(hx), static_cast<i64>(hy)) < r * r) {
                        best_t = t0;
                        best_b = b.id;
                    }
                }
            }
        }
        if (!R_.map.rocks.empty() || !R_.map.peaks.empty()) {
            const i64 d = isqrt(dist2_i(x0, y0, x1, y1));
            const int steps = std::max(1, static_cast<int>((d + 249) / 250));
            for (int k = 1; k <= steps; ++k) {
                const double frac = static_cast<double>(k) / static_cast<double>(steps);
                if (best_b >= 0 && frac >= best_t) break;
                const i64 px = x0 + (x1 - x0) * k / steps;
                const i64 py = y0 + (y1 - y0) * k / steps;
                if (px < 0 || py < 0) continue;
                const int gx = static_cast<int>(px / CELL_), gy = static_cast<int>(py / CELL_);
                if (gx >= W_ || gy >= H_) continue;
                if (rocks_[idx(gx, gy)]) return -2;
            }
        }
        return best_b;
    }

    // Exact match to Engine::hammer_blocked using visible buildings and rocks.
    bool mech_hammer_blocked(i64 ux, i64 uy, i64 tx, i64 ty) const {
        const i64 cell = CELL_, dx = tx - ux, dy = ty - uy;
        const auto crosses = [cell](i64 a, i64 da, i64 b, i64 db, i64 lo_a, i64 lo_b) {
            const i64 span = std::abs(da);
            const i64 step = da > 0 ? lo_a - a : a - (lo_a + cell);
            if (step < 0 || step >= span) return false;
            const i64 offset = (b - lo_b) * span + db * step;
            return offset >= 0 && offset <= cell * span;
        };
        auto is_solid = [&](int gx, int gy) {
            if (gx < 0 || gy < 0 || gx >= W_ || gy >= H_) return false;
            if (rocks_[idx(gx, gy)]) return true;
            for (const SeenBuilding& b : bldgs_) {
                if (gx >= b.x && gx < b.x + b.size && gy >= b.y && gy < b.y + b.size) return true;
            }
            return false;
        };
        const int x0 = std::max(0, static_cast<int>((std::min(ux, tx) - 1) / cell));
        const int y0 = std::max(0, static_cast<int>((std::min(uy, ty) - 1) / cell));
        const int x1 = std::min(W_ - 1, static_cast<int>(std::max(ux, tx) / cell));
        const int y1 = std::min(H_ - 1, static_cast<int>(std::max(uy, ty) / cell));
        for (int gy = y0; gy <= y1; ++gy) {
            for (int gx = x0; gx <= x1; ++gx) {
                if (!is_solid(gx, gy)) continue;
                if (crosses(ux, dx, uy, dy, gx * cell, gy * cell) ||
                    crosses(uy, dy, ux, dx, gy * cell, gx * cell)) return true;
            }
        }
        return false;
    }

    // ---- Ground BFS & Step ----

    std::vector<int> bfs_rect(int x0, int y0, int x1, int y1, const std::vector<char>& blocked) const {
        std::vector<int> d(static_cast<size_t>(W_ * H_), -1);
        std::vector<int> q;
        q.reserve(static_cast<size_t>(W_ * H_));
        for (int y = std::max(0, y0); y < std::min(H_, y1); ++y)
            for (int x = std::max(0, x0); x < std::min(W_, x1); ++x) {
                d[idx(x, y)] = 0;
                q.push_back(y * W_ + x);
            }
        for (size_t k = 0; k < q.size(); ++k) {
            const int c = q[k], ux = c % W_, uy = c / W_;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = ux + dx, ny = uy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    const size_t ni = idx(nx, ny);
                    if (d[ni] >= 0 || blocked[ni]) continue;
                    if (dx && dy && (blocked[idx(ux, ny)] || blocked[idx(nx, uy)])) continue;
                    d[ni] = d[static_cast<size_t>(c)] + 1;
                    q.push_back(ny * W_ + nx);
                }
            }
        }
        return d;
    }

    int building_at_cell(int bx, int by) const {
        for (const SeenBuilding& b : bldgs_) {
            if (bx >= b.x && bx < b.x + b.size && by >= b.y && by < b.y + b.size) return b.id;
        }
        return -1;
    }

    void step_field(const std::vector<int>& f, const std::vector<char>& blocked, bool melee, i64& mx, i64& my, int& blocker) const {
        int scx = static_cast<int>(clamp_i(cx() / CELL_, 0, W_ - 1));
        int scy = static_cast<int>(clamp_i(cy() / CELL_, 0, H_ - 1));
        mx = cx();
        my = cy();
        blocker = -1;
        if (f.empty()) return;
        for (int s = 0; s < 3; ++s) {
            int cur_v = f[idx(scx, scy)];
            int best = (cur_v < 0) ? INT_MAX : cur_v;
            int bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = scx + dx, ny = scy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    if (dx && dy && (blocked[idx(scx, ny)] || blocked[idx(nx, scy)])) continue;
                    const int v = f[idx(nx, ny)];
                    if (v >= 0 && (v < best || (melee && bx >= 0 && v == best && (!dx || !dy)))) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            }
            if (bx < 0) break;
            int bid = building_at_cell(bx, by);
            if (melee && bx != scx && by != scy) {
                const int h = building_at_cell(bx, scy), v = building_at_cell(scx, by);
                if (h >= 0 || v >= 0) bid = h >= 0 ? h : v;
            }
            if (bid >= 0) {
                if (s == 0) blocker = bid;
                break;
            }
            scx = bx;
            scy = by;
            mx = cell_center(scx);
            my = cell_center(scy);
        }
    }

    // Cached dynamic building-aware BFS for defenders (or attackers dodging buildings).
    void ensure_dynamic_field(int gx, int gy) {
        gx = std::clamp(gx, 0, W_ - 1);
        gy = std::clamp(gy, 0, H_ - 1);
        uint64_t h = 1469598103934665603ULL;
        for (const SeenBuilding& b : bldgs_) {
            h ^= static_cast<uint64_t>(b.id * 131 + b.x * 17 + b.y * 31);
            h *= 1099511628211ULL;
        }
        if (def_field_.empty() || def_bldg_hash_ != h || def_goal_cx_ != gx || def_goal_cy_ != gy) {
            def_bldg_hash_ = h;
            def_goal_cx_ = gx;
            def_goal_cy_ = gy;
            def_blocked_ = rocks_;
            for (const SeenBuilding& b : bldgs_) {
                for (int y = std::max(0, b.y); y < std::min(H_, b.y + b.size); ++y)
                    for (int x = std::max(0, b.x); x < std::min(W_, b.x + b.size); ++x)
                        def_blocked_[idx(x, y)] = 1;
            }
            def_field_ = bfs_rect(gx, gy, gx + 1, gy + 1, def_blocked_);
        }
    }

    // ---- Bomb Dodging ----

    // Returns true if a bomb dodge move was computed into (out_x, out_y).
    bool find_bomb_dodge(i64& out_x, i64& out_y) const {
        if (unit_ == U_JET || turret_) return false;
        const auto& bomb = R_.u[U_JET].bomb;
        const i64 splash = bomb.splash;
        const i64 safe_r = splash + 220;
        const i64 limit = self_.get_int("speedLimit", unit_ == U_TRUCK ? (R_.u[U_TRUCK].speed - (R_.b[std::max(0, weapon_)].weight - 1) * R_.u[U_TRUCK].weight_speed_penalty) : R_.u[unit_].speed);
        const i64 sx = cx(), sy = cy();
        i64 push_x = 0, push_y = 0;
        bool threat = false;
        for (const SeenProj& p : projs_) {
            if (!p.enemy || !p.is_bomb) continue;
            const i64 rem = p.impact_tick - tick_;
            if (rem < 0 || rem > bomb.fall_ticks + 1) continue;
            const i64 d2 = dist2_i(sx, sy, p.x, p.y);
            if (d2 > safe_r * safe_r) continue;
            const i64 d = isqrt(d2);
            // If locked and interceptor arrived before blast, still mildly safe; dodge only unlocked or imminent.
            if (p.locked) continue;
            // Only dodge if we can actually leave or reduce blast chance.
            if (d + limit * std::max<i64>(0, rem - 1) + 150 >= splash) {
                threat = true;
                if (d == 0) {
                    push_x += (id_ % 2 == 0) ? 1000 : -1000;
                    push_y += (id_ % 3 == 0) ? 1000 : -1000;
                } else {
                    push_x += (sx - p.x) * 1000 / d;
                    push_y += (sy - p.y) * 1000 / d;
                }
            }
        }
        if (!threat) return false;
        if (push_x == 0 && push_y == 0) push_x = -1000;
        const i64 pd = std::max<i64>(1, isqrt(push_x * push_x + push_y * push_y));
        out_x = clamp_i(sx + push_x * 2600 / pd, CELL_, (W_ - 1) * CELL_);
        out_y = clamp_i(sy + push_y * 2600 / pd, CELL_, (H_ - 1) * CELL_);
        return true;
    }

    // ---- Exact Lead Prediction & Firing ----

    ShotPlan build_shot(int tid, i64 tx, i64 ty, i64 tvx, i64 tvy, int tradius, bool air, bool is_missile, i64 score) const {
        ShotPlan sp;
        const i64 r = range();
        const i64 r2 = r * r;
        const i64 spd = shot_speed();
        const int cd = cooldown();
        const int tdeg = turn_deg();
        const int cur_aim = aim_deg();
        const i64 sx = cx(), sy = cy();
        const i64 svx = turret_ ? 0 : self_.get_int("vx", 0);
        const i64 svy = turret_ ? 0 : self_.get_int("vy", 0);

        const int min_k = std::clamp(cd - 1, 0, R_.decision_ticks - 1);
        const int max_k = R_.decision_ticks - 1;

        for (int k = min_k; k <= max_k; ++k) {
            const i64 lsx = sx + svx * (k + 1);
            const i64 lsy = sy + svy * (k + 1);
            // Predict target position after launch + projectile flight.
            i64 ax = tx + tvx * (k + 1);
            i64 ay = ty + tvy * (k + 1);
            if (is_missile) {
                if (dist2_i(lsx, lsy, ax, ay) > r2) continue;
                // Lead slightly so first straight tick helps missile curve toward target.
                ax = tx + tvx * (k + 2);
                ay = ty + tvy * (k + 2);
            } else if (spd > 0 && (tvx || tvy)) {
                for (int pass = 0; pass < 3; ++pass) {
                    const i64 d = isqrt(dist2_i(lsx, lsy, ax, ay));
                    // On launch tick k, projectile flies spd; hit radius is tradius + proj_radius.
                    const i64 eff_d = std::max<i64>(0, d - tradius / 2);
                    const i64 flight = eff_d / spd;
                    ax = tx + tvx * (k + 1 + flight);
                    ay = ty + tvy * (k + 1 + flight);
                }
            }
            ax = clamp_i(ax, -R_.air_margin, W_ * CELL_ + R_.air_margin);
            ay = clamp_i(ay, -R_.air_margin, H_ * CELL_ + R_.air_margin);
            const i64 ad2 = dist2_i(lsx, lsy, ax, ay);
            if (ad2 == 0) continue;
            if (ad2 > r2) {
                // Only clamp for rocket (exact burst) or when target itself is in range and lead barely exited.
                if (dist2_i(lsx, lsy, tx + tvx * (k + 1), ty + tvy * (k + 1)) > r2 && !is_missile) {
                    if (unit_ != U_JET) continue;
                    // For jets: rockets can still splash within 1000 of aim point.
                    const i64 ad = std::max<i64>(1, isqrt(ad2));
                    const i64 max_r = r - 1;
                    const i64 cax = lsx + (ax - lsx) * max_r / ad;
                    const i64 cay = lsy + (ay - lsy) * max_r / ad;
                    if (dist2_i(cax, cay, ax, ay) > sq(R_.u[U_JET].splash)) continue;
                    ax = cax;
                    ay = cay;
                } else {
                    const i64 ad = std::max<i64>(1, isqrt(ad2));
                    const i64 max_r = r - 2;
                    ax = lsx + (ax - lsx) * max_r / ad;
                    ay = lsy + (ay - lsy) * max_r / ad;
                }
            }
            if (unit_ == U_JET) {
                i64 fx = svx, fy = svy;
                if (!in_fire_cone(fx, fy, ax - lsx, ay - lsy, R_.u[U_JET].fire_cone_deg)) continue;
            }
            // Check barrel turn time for turrets / gun trucks.
            bool aligned = true;
            if (tdeg > 0 && tdeg < 180) {
                const int want = best_angle(ax - lsx, ay - lsy);
                const int diff = std::abs(angle_diff(cur_aim, want));
                if (diff > (k + 1) * tdeg) aligned = false;
            }
            if (aligned) {
                sp.valid = true;
                sp.fire = (cd <= R_.decision_ticks);
                sp.id = tid;
                sp.ax = ax;
                sp.ay = ay;
                sp.air = air;
                sp.is_missile = is_missile;
                sp.is_mech = false;
                sp.score = score;
                sp.dist2 = dist2_i(sx, sy, tx, ty);
                return sp;
            }
        }

        // Cannot align in time this turn, still return aim-only plan so barrel pre-turns toward target!
        i64 ax = clamp_i(tx + tvx * std::min(6, std::max(1, cd)), -R_.air_margin, W_ * CELL_ + R_.air_margin);
        i64 ay = clamp_i(ty + tvy * std::min(6, std::max(1, cd)), -R_.air_margin, H_ * CELL_ + R_.air_margin);
        const i64 d2 = dist2_i(sx, sy, ax, ay);
        if (d2 == 0) return sp;
        if (d2 > r2) {
            if (dist2_i(sx, sy, tx, ty) > r2) return sp;
            const i64 d = std::max<i64>(1, isqrt(d2));
            ax = sx + (ax - sx) * (r - 2) / d;
            ay = sy + (ay - sy) * (r - 2) / d;
        }
        if (unit_ == U_JET) return sp;
        sp.valid = true;
        sp.fire = false;
        sp.id = tid;
        sp.ax = ax;
        sp.ay = ay;
        sp.air = air;
        sp.is_missile = is_missile;
        sp.is_mech = false;
        sp.score = score;
        sp.dist2 = dist2_i(sx, sy, tx, ty);
        return sp;
    }

    // Count how many friendly missiles are already flying at target id (anti-overkill).
    int incoming_friendly_missiles(int target_id) const {
        int cnt = 0;
        for (const SeenProj& p : projs_) {
            if (!p.enemy && p.kind == P_MISSILE && p.target == target_id) ++cnt;
        }
        return cnt;
    }

    i64 unit_threat_score(const SeenUnit& u, const std::string& hint_pr) const {
        const int* dt = dmg_table();
        const int dmg = dt[u.type];
        if (dmg <= 0) return -1;
        i64 sc = 1000;
        // High-value targets that dictate battles
        if (u.type == U_JET) {
            sc += (u.bomb && u.hp > dmg) ? 2600 : (u.bomb ? 1800 : 1100);
            if (weapon_ == B_AA) sc += 2000;
        } else if (u.type == U_TRUCK) {
            if (u.module == B_INTERCEPTOR) sc += 1900;
            else if (u.module == B_AUTOCANNON) sc += 2200;
            else if (u.module == B_AT) sc += 1800;
            else if (u.module == B_AA) sc += 1600;
            else if (u.module == B_MISSILE) sc += 1500;
            else sc += 1100;
        } else if (u.type == U_MECH) {
            sc += 1800;
        } else if (u.type == U_TANK) {
            sc += 1400;
        } else if (u.type == U_CAR) {
            sc += 600;
        }

        // Effective DPS & kill-shot bonus (finishing dying units removes incoming DPS immediately!)
        const i64 eff_dmg = std::min<i64>(dmg, u.hp);
        sc += eff_dmg * 18;
        if (u.hp <= dmg) sc += 2800;  // One-shot kill!
        else if (u.hp <= dmg * 2) sc += 900;
        if (u.id == last_target_id_) sc += 380;  // Sticky focus to reduce barrel swing waste.

        // Avoid wasting heavy slow shots (at_gun / missile) on tiny HP cars when better targets exist.
        if ((weapon_ == B_AT || unit_ == U_TANK) && u.hp < 25 && u.type == U_CAR) sc -= 800;

        // Missile anti-overkill: don't dump 3 missiles into 1 dying unit.
        if (weapon_ == B_MISSILE) {
            const int inc = incoming_friendly_missiles(u.id);
            const i64 est_rem = u.hp - inc * dmg;
            if (est_rem <= 0) sc -= 3200;
            else if (inc > 0) sc -= inc * 450;
            // Missiles bypass walls & kill jets fast; don't let AA targets slip.
            if (u.type == U_JET && u.bomb) sc += 1500;
        }

        // Defense bonus: closer to core = more urgent!
        if (!attack_) {
            const i64 cd = isqrt(core_dist2(u.x, u.y));
            if (cd < 16000) sc += (16000 - cd) / 8;
        }

        // Honor plan's explicit priority hint as a strong tiebreaker / boost.
        if (!hint_pr.empty() && hint_pr != "nearest") {
            if (hint_pr == "weakest") {
                sc += std::max<i64>(0, 1200 - u.hp * 2);
            } else {
                const int pt = find_name(U_NAMES, U_COUNT, hint_pr);
                if (pt == u.type) sc += 1400;
            }
        }
        // Layer preference override from params.
        if (prefer_layer_ == "air" && u.type == U_JET) sc += 3000;
        else if (prefer_layer_ == "ground" && u.type != U_JET) sc += 3000;

        // Small barrel turn-time penalty so turret doesn't swing 180° back and forth needlessly.
        const int td = turn_deg();
        if (td > 0 && td < 180) {
            const int want = best_angle(u.x - cx(), u.y - cy());
            const int diff = std::abs(angle_diff(aim_deg(), want));
            sc -= diff * 3;
        }
        // Slightly prefer closer targets.
        const i64 d = isqrt(dist2_i(cx(), cy(), u.x, u.y));
        sc -= d / 35;
        return sc;
    }

    void emit_fire(const ShotPlan& sp, sj::Value& a) const {
        if (!sp.valid) return;
        if (sp.is_mech) {
            if (sp.fire && cooldown() <= R_.decision_ticks) {
                a.set("fire", sj::Value::boolean(true));
                a.set("target", sj::Value::integer(sp.id));
            }
            return;
        }
        a.set("aimAt", sj::ints({sp.ax, sp.ay}));
        a.set("layer", sj::Value::str(sp.air ? "air" : "ground"));
        if (sp.fire && cooldown() <= R_.decision_ticks) {
            a.set("fire", sj::Value::boolean(true));
            if (sp.is_missile) a.set("target", sj::Value::integer(sp.id));
        }
    }

    ShotPlan pick_unit_shot(const std::string& hint_pr, bool check_los) const {
        const bool is_missile = (weapon_ == B_MISSILE);
        const i64 r = range();
        const i64 r2 = r * r;
        const int cd = cooldown();
        const bool can_fire_soon = (cd <= R_.decision_ticks);
        ShotPlan best;
        // First scan units in range (or slightly outside range if cooling down and we want to pre-aim).
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0 || dmg_table()[u.type] <= 0) continue;
            const i64 d2 = dist2_i(cx(), cy(), u.x, u.y);
            if (d2 > r2) continue;
            // For ground projectiles, verify LOS (rocks block both sides; buildings block attack!).
            if (check_los && !is_missile && u.type != U_JET) {
                const int blk = ground_shot_blocker(cx(), cy(), u.x, u.y);
                if (blk != -1) continue;
            }
            const i64 sc = unit_threat_score(u, hint_pr);
            ShotPlan sp = build_shot(u.id, u.x, u.y, u.vx, u.vy, static_cast<int>(R_.u[u.type].radius),
                                     u.type == U_JET, is_missile, sc);
            if (!sp.valid) continue;
            // Prioritize actually fireable shots when cooldown allows.
            if (can_fire_soon) {
                const bool b_fire = best.valid && best.fire;
                if (sp.fire && !b_fire) { best = sp; continue; }
                if (!sp.fire && b_fire) continue;
            }
            if (!best.valid || sp.score > best.score || (sp.score == best.score && sp.dist2 < best.dist2)) {
                best = sp;
            }
        }
        // Pre-aiming while reloading or nothing in range: turn barrel toward nearest/highest threat slightly outside range.
        if (!best.valid && turn_deg() > 0 && turn_deg() < 180) {
            i64 best_sc = -INF64;
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type < 0 || dmg_table()[u.type] <= 0) continue;
                const i64 d2 = dist2_i(cx(), cy(), u.x, u.y);
                if (d2 > sq(r + 2500) || d2 == 0) continue;
                const i64 sc = unit_threat_score(u, hint_pr);
                if (sc > best_sc) {
                    best_sc = sc;
                    const i64 d = std::max<i64>(1, isqrt(d2));
                    const i64 mr = std::max<i64>(100, r - 50);
                    best.valid = true;
                    best.fire = false;
                    best.id = u.id;
                    best.ax = cx() + (u.x - cx()) * mr / d;
                    best.ay = cy() + (u.y - cy()) * mr / d;
                    best.air = (u.type == U_JET);
                    best.is_missile = is_missile;
                    best.score = sc;
                }
            }
        }
        return best;
    }

    // ---- Defense Turret & Interceptor ----

    void do_turret(sj::Value& a) {
        const std::string pr = self_.get_string("priority", "nearest");
        // Hold autocannon/mg for imminent loaded jet if param enabled.
        if (hold_for_bomb_ && (weapon_ == B_AUTOCANNON || weapon_ == B_MG)) {
            bool bomber_near = false;
            for (const SeenUnit& u : seen_) {
                if (u.enemy && u.type == U_JET && u.bomb && dist2_i(cx(), cy(), u.x, u.y) <= sq(range() + 1500)) {
                    bomber_near = true;
                    break;
                }
            }
            if (bomber_near) {
                prefer_layer_ = "air";
            } else {
                prefer_layer_ = "auto";
            }
        }
        ShotPlan sp = pick_unit_shot(pr, true);
        if (sp.valid) last_target_id_ = sp.id;
        emit_fire(sp, a);
    }

    void do_intercept(sj::Value& a) {
        const i64 cd = cooldown();
        if (cd > R_.decision_ticks) return;
        const i64 r = range();
        const i64 r2 = r * r;
        const i64 spd = shot_speed();
        const i64 sx = cx(), sy = cy();

        int best_id = -1;
        i64 best_score = -INF64;
        i64 best_d2 = INF64;

        for (const SeenProj& p : projs_) {
            if (!p.enemy || p.locked) continue;
            if (!p.is_bomb && p.kind != P_ROCKET && p.kind != P_MISSILE) continue;
            const i64 d2 = dist2_i(sx, sy, p.x, p.y);
            if (d2 > r2) continue;
            const i64 flight = (d2 == 0) ? 1 : (1 + isqrt(d2 - 1) / spd);
            const i64 fire_wait = std::max<i64>(0, cd - 1);

            i64 sc = 0;
            if (p.is_bomb) {
                if (p.impact_tick < 0 || tick_ + fire_wait + flight > p.impact_tick) continue;
                // Compute bomb danger score: check core, friendly units, self, and guard_pts!
                const i64 br2 = sq(R_.u[U_JET].bomb.splash + 150);
                i64 danger = 0;
                if (core_dist2(p.x, p.y) <= br2) danger += 4000;
                if (turret_ && dist2_i(sx, sy, p.x, p.y) <= br2) danger += 5000;
                for (const PointI& gp : guard_pts_) {
                    if (dist2_i(cell_center(gp.x), cell_center(gp.y), p.x, p.y) <= br2) danger += 4000;
                }
                for (const SeenUnit& u : seen_) {
                    if (u.enemy || u.type == U_JET) continue;
                    const i64 px = u.x + u.vx * std::max<i64>(0, p.impact_tick - tick_);
                    const i64 py = u.y + u.vy * std::max<i64>(0, p.impact_tick - tick_);
                    if (dist2_i(px, py, p.x, p.y) <= br2) {
                        danger += (u.type == U_TRUCK) ? 4500 : (u.type == U_TANK ? 3500 : (u.type == U_MECH ? 3800 : 1200));
                    }
                }
                // Defense turrets can't see other turrets in obs, so treat bombs inside our defense perimeter as dangerous.
                if (!attack_ && danger == 0 && core_dist2(p.x, p.y) <= sq(12 * CELL_)) danger = 2000;
                if (attack_ && danger == 0) continue;  // Attack interceptor shouldn't waste shot on irrelevant bomb!
                // Urgency: bombs about to land get priority!
                const i64 rem = p.impact_tick - tick_;
                sc = 100000 + danger + std::max<i64>(0, 15 - rem) * 600;
            } else if (p.kind == P_MISSILE) {
                sc = 40000;
                if (p.target > 0) {
                    for (const SeenUnit& u : seen_) {
                        if (!u.enemy && u.id == p.target) {
                            sc += (u.type == U_JET) ? 8000 : (u.type == U_TRUCK ? 6000 : 3000);
                            if (u.hp <= 70) sc += 5000;  // Would kill our unit!
                            break;
                        }
                    }
                }
            } else {
                // Rocket: check if moving toward core, self, or friendly units.
                sc = 15000;
                const i64 rx = p.vx, ry = p.vy;
                const i64 rn2 = rx * rx + ry * ry;
                if (rn2 > 0) {
                    const i64 to_self_dot = (sx - p.x) * rx + (sy - p.y) * ry;
                    const i64 to_core_dot = (core_cx() - p.x) * rx + (core_cy() - p.y) * ry;
                    if (!attack_) {
                        if (to_self_dot > 0 && seg_point_dist2(p.x, p.y, p.x + rx * 12, p.y + ry * 12, sx, sy) <= sq(1800)) sc += 8000;
                        if (to_core_dot > 0 && seg_point_dist2(p.x, p.y, p.x + rx * 12, p.y + ry * 12, core_cx(), core_cy()) <= sq(3000)) sc += 6000;
                    }
                    for (const SeenUnit& u : seen_) {
                        if (u.enemy || u.type == U_JET) continue;
                        if ((u.x - p.x) * rx + (u.y - p.y) * ry > 0 &&
                            seg_point_dist2(p.x, p.y, p.x + rx * 10, p.y + ry * 10, u.x, u.y) <= sq(1500)) {
                            sc += 7000;
                            break;
                        }
                    }
                }
            }

            // Anti-double-lock coordination: slight penalty if a listed peer is strictly closer.
            bool peer_closer = false;
            for (const PointI& gp : peers_) {
                if (dist2_i(cell_center(gp.x), cell_center(gp.y), p.x, p.y) + sq(800) < d2) {
                    peer_closer = true;
                    break;
                }
            }
            if (peer_closer) sc -= 1200;

            // Also penalize slightly if a closer friendly interceptor truck is visible.
            for (const SeenUnit& u : seen_) {
                if (!u.enemy && u.module == B_INTERCEPTOR && u.cooldown <= R_.decision_ticks &&
                    dist2_i(u.x, u.y, p.x, p.y) + sq(600) < d2) {
                    sc -= 800;
                    break;
                }
            }

            sc -= isqrt(d2) / 10;
            if (sc > best_score || (sc == best_score && d2 < best_d2)) {
                best_score = sc;
                best_d2 = d2;
                best_id = p.id;
            }
        }
        if (best_id >= 0) {
            a.set("fire", sj::Value::boolean(true));
            a.set("intercept", sj::Value::integer(best_id));
        }
    }

    // ---- Defense Mobile Units ----

    void do_guard(sj::Value& a) {
        // 1. Dodge unlocked falling bombs first!
        i64 dx = 0, dy = 0;
        if (find_bomb_dodge(dx, dy)) {
            if (has_zone_) {
                dx = clamp_i(dx, zone_.x0 * CELL_ + 500, zone_.x1 * CELL_ - 500);
                dy = clamp_i(dy, zone_.y0 * CELL_ + 500, zone_.y1 * CELL_ - 500);
            }
            issue_ground_move(a, dx, dy);
        } else {
            // 2. Determine defense goal position.
            i64 gx = post_x_, gy = post_y_;
            const bool fragile_support = (weapon_ == B_INTERCEPTOR || weapon_ == B_AA || weapon_ == B_MISSILE);
            const bool kite_ground = (weapon_ == B_AUTOCANNON || weapon_ == B_AT || fragile_support);
            const SeenUnit* best_foe = nullptr;
            const SeenUnit* near_ground_danger = nullptr;
            i64 near_gd2 = INF64;
            i64 best_score = -INF64;
            i64 g_rep_x = 0, g_rep_y = 0;
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type < 0) continue;
                if (u.type != U_JET) {
                    const i64 d2 = dist2_i(cx(), cy(), u.x, u.y);
                    if (d2 < near_gd2) { near_gd2 = d2; near_ground_danger = &u; }
                    const i64 threat_r = fragile_support ? 7800 : (range() - 1000);
                    if (kite_ground && d2 < sq(threat_r) && d2 > 0) {
                        const i64 d = isqrt(d2);
                        const i64 w = (u.type == U_MECH ? 2400 : (u.type == U_TANK ? 1800 : 1200));
                        g_rep_x += (cx() - u.x) * w / d;
                        g_rep_y += (cy() - u.y) * w / d;
                    }
                }
                const bool can_hurt = (weapon_ == B_INTERCEPTOR) ? (u.type == U_JET && u.bomb) : (dmg_table()[u.type] > 0);
                if (!can_hurt) continue;
                if (core_dist2(u.x, u.y) > sq(radius_)) continue;
                i64 sc = -isqrt(dist2_i(cx(), cy(), u.x, u.y));
                if (u.type == U_JET && u.bomb) sc += 5000;
                if (u.type == U_MECH) sc += 2000;
                if (weapon_ != B_INTERCEPTOR && !rock_on_segment(cx(), cy(), u.x, u.y)) sc += 1500;
                if (sc > best_score) { best_score = sc; best_foe = &u; }
            }
            if (weapon_ == B_INTERCEPTOR) {
                // Interceptor truck guards core / loaded bombers while backing away from ground threats!
                if (g_rep_x != 0 || g_rep_y != 0) {
                    const i64 rn = std::max<i64>(1, isqrt(g_rep_x * g_rep_x + g_rep_y * g_rep_y));
                    gx = cx() + g_rep_x * 2600 / rn;
                    gy = cy() + g_rep_y * 2600 / rn;
                } else if (best_foe && best_foe->type == U_JET && best_foe->bomb) {
                    gx = (best_foe->x + core_cx()) / 2;
                    gy = (best_foe->y + core_cy()) / 2;
                } else if (mem_air_.valid && tick_ - mem_air_.tick <= 90) {
                    gx = (mem_air_.x + core_cx() * 2) / 3;
                    gy = (mem_air_.y + core_cy() * 2) / 3;
                }
            } else if (fragile_support && (g_rep_x != 0 || g_rep_y != 0)) {
                // AA / missile gun trucks never walk into tanks or mechs!
                const i64 rn = std::max<i64>(1, isqrt(g_rep_x * g_rep_x + g_rep_y * g_rep_y));
                gx = cx() + g_rep_x * 2600 / rn;
                gy = cy() + g_rep_y * 2600 / rn;
            } else if (best_foe) {
                const i64 d = isqrt(dist2_i(cx(), cy(), best_foe->x, best_foe->y));
                const i64 r = range();
                if (unit_ == U_MECH) {
                    gx = best_foe->x;
                    gy = best_foe->y;
                } else if (kite_ground && near_ground_danger && (g_rep_x != 0 || g_rep_y != 0) &&
                           (best_foe->type != U_JET || near_gd2 < sq(6800))) {
                    // Stay out of tank (6500) & mech (1500) range while keeping 75 DPS straight through own walls!
                    const i64 rn = std::max<i64>(1, isqrt(g_rep_x * g_rep_x + g_rep_y * g_rep_y));
                    gx = cx() + g_rep_x * 2400 / rn;
                    gy = cy() + g_rep_y * 2400 / rn;
                } else if (d > r - 500 || rock_on_segment(cx(), cy(), best_foe->x, best_foe->y)) {
                    gx = best_foe->x;
                    gy = best_foe->y;
                } else {
                    // Already inside safe firing range with clear LOS: hold position (no oscillation back to post).
                    gx = cx();
                    gy = cy();
                }
            } else if (!fragile_support && mem_breach_.valid && tick_ - mem_breach_.tick <= 90 && core_dist2(mem_breach_.x, mem_breach_.y) <= sq(radius_)) {
                // Approach to ~6500 units from threat, never walk right into breach hole!
                const i64 dxm = cx() - mem_breach_.x, dym = cy() - mem_breach_.y;
                const i64 dm = std::max<i64>(1, isqrt(dxm * dxm + dym * dym));
                const i64 want_d = (unit_ == U_MECH) ? 0 : std::max<i64>(0, range() - 1400);
                gx = mem_breach_.x + dxm * want_d / dm;
                gy = mem_breach_.y + dym * want_d / dm;
            } else if (mem_air_.valid && tick_ - mem_air_.tick <= 90 &&
                       (weapon_ == B_AA || weapon_ == B_AUTOCANNON || weapon_ == B_MISSILE) &&
                       core_dist2(mem_air_.x, mem_air_.y) <= sq(radius_ + 4000)) {
                gx = mem_air_.x;
                gy = mem_air_.y;
            } else if (!fragile_support && mem_ground_.valid && tick_ - mem_ground_.tick <= 90 && core_dist2(mem_ground_.x, mem_ground_.y) <= sq(radius_)) {
                const i64 dxm = cx() - mem_ground_.x, dym = cy() - mem_ground_.y;
                const i64 dm = std::max<i64>(1, isqrt(dxm * dxm + dym * dym));
                const i64 want_d = (unit_ == U_MECH) ? 0 : std::max<i64>(0, range() - 1400);
                gx = mem_ground_.x + dxm * want_d / dm;
                gy = mem_ground_.y + dym * want_d / dm;
            }

            if (has_zone_) {
                gx = clamp_i(gx, zone_.x0 * CELL_ + 500, zone_.x1 * CELL_ - 500);
                gy = clamp_i(gy, zone_.y0 * CELL_ + 500, zone_.y1 * CELL_ - 500);
            }
            if (has_leash_x_) {
                gx = clamp_i(gx, leash_min_x_, leash_max_x_);
            }
            if (stay_behind_x_ >= 0) {
                gx = std::max<i64>(gx, stay_behind_x_ * CELL_ + 500);
            }
            if (hold_line_) {
                gx = post_x_;
                gy = post_y_;
            } else if (!attack_) {
                // Gentle anti-splash separation from visible nearby friendly ground units (prevents rocket/bomb multi-kills).
                i64 sep_x = 0, sep_y = 0;
                const i64 sep_r = (unit_ == U_TRUCK) ? 2100 : 1400;
                for (const SeenUnit& f : seen_) {
                    if (f.enemy || f.type == U_JET) continue;
                    const i64 d2 = dist2_i(cx(), cy(), f.x, f.y);
                    if (d2 < sq(sep_r)) {
                        const i64 d = isqrt(d2);
                        if (d == 0) {
                            sep_x += (id_ % 2 == 0 ? 500 : -500);
                            sep_y += (id_ % 3 == 0 ? 500 : -500);
                        } else {
                            sep_x += (cx() - f.x) * (sep_r - d) / d;
                            sep_y += (cy() - f.y) * (sep_r - d) / d;
                        }
                    }
                }
                if (sep_x != 0 || sep_y != 0) {
                    gx = clamp_i(gx + clamp_i(sep_x, -1600, 1600), 0, W_ * CELL_);
                    gy = clamp_i(gy + clamp_i(sep_y, -1600, 1600), 0, H_ * CELL_);
                    if (has_zone_) {
                        gx = clamp_i(gx, zone_.x0 * CELL_ + 500, zone_.x1 * CELL_ - 500);
                        gy = clamp_i(gy, zone_.y0 * CELL_ + 500, zone_.y1 * CELL_ - 500);
                    }
                }
            }

            const int gcx = static_cast<int>(clamp_i(gx / CELL_, 0, W_ - 1));
            const int gcy = static_cast<int>(clamp_i(gy / CELL_, 0, H_ - 1));
            ensure_dynamic_field(gcx, gcy);
            i64 mx = cx(), my = cy();
            int blk = -1;
            step_field(def_field_, def_blocked_, false, mx, my, blk);
            if (dist2_i(cx(), cy(), gx, gy) <= sq(400)) {
                mx = gx;
                my = gy;
            }
            issue_ground_move(a, mx, my);
        }

        // 3. Fire weapon!
        if (weapon_ == B_INTERCEPTOR) {
            do_intercept(a);
        } else if (unit_ == U_MECH) {
            do_mech_fire(a, false);
        } else {
            ShotPlan sp = pick_unit_shot("", true);
            if (sp.valid) last_target_id_ = sp.id;
            emit_fire(sp, a);
        }
        turret_report();
    }

    void do_def_jet(sj::Value& a) {
        const auto& jet = R_.u[U_JET];
        i64 gx = post_x_, gy = post_y_;
        const SeenUnit* foe = nullptr;
        i64 best_sc = -INF64;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type == U_JET) continue;
            i64 sc = 0;
            if (u.type == U_TRUCK) sc += (u.module == B_INTERCEPTOR || u.module == B_AA || u.module == B_AUTOCANNON) ? 4000 : 2500;
            else if (u.type == U_MECH) sc += 3200;
            else if (u.type == U_TANK) sc += 2800;
            else sc += 1000;
            sc -= isqrt(core_dist2(u.x, u.y)) / 12;
            if (sc > best_sc) { best_sc = sc; foe = &u; }
        }
        if (foe) {
            gx = foe->x + foe->vx * 6;
            gy = foe->y + foe->vy * 6;
        } else if (mem_ground_.valid && tick_ - mem_ground_.tick <= 120) {
            gx = mem_ground_.x;
            gy = mem_ground_.y;
        } else if (!patrol_.empty()) {
            const PointI pt = patrol_[static_cast<size_t>(patrol_idx_) % patrol_.size()];
            if (dist2_i(cx(), cy(), cell_center(pt.x), cell_center(pt.y)) <= sq(2200)) {
                patrol_idx_ = (patrol_idx_ + 1) % static_cast<int>(patrol_.size());
            }
            const PointI np = patrol_[static_cast<size_t>(patrol_idx_)];
            gx = cell_center(np.x);
            gy = cell_center(np.y);
        } else {
            // Orbit around post at safe distance from front edge.
            const int ang = static_cast<int>((tick_ * 2 * orbit_dir_ + id_ * 73) % 360 + 360) % 360;
            gx = clamp_i(post_x_ + cos_deg(ang) * 4500 / TRIG_SCALE, CELL_ * 12, (W_ - 4) * CELL_);
            gy = clamp_i(post_y_ + sin_deg(ang) * 4500 / TRIG_SCALE, CELL_ * 4, (H_ - 4) * CELL_);
        }

        Point64 wp = jet_route_waypoint(gx, gy);
        i64 th = jet.speed;
        const i64 d = isqrt(dist2_i(cx(), cy(), gx, gy));
        if (foe && d < 6500 && cooldown() > 6) th = jet.min_speed;
        issue_jet_move(a, wp.x, wp.y, th);

        // Fire rocket at ground cluster / highest-value enemy!
        if (cooldown() <= R_.decision_ticks) {
            ShotPlan sp = pick_jet_rocket_shot();
            emit_fire(sp, a);
        }
        // Smart bomb drop on high-value ground enemy cluster!
        if (is_bomber_loaded() && auto_bomb_ && bomb_mode_ != "never") {
            if (calc_bomb_value(true) >= min_bomb_value_) {
                a.set("dropBomb", sj::Value::boolean(true));
            }
        }
    }

    // ---- Attack: Helper routines ----

    bool wait_at_rally(sj::Value& a) {
        if (released_via_wait_) return false;
        if (wait_tick_ <= 0 && !has_rally_) {
            released_via_wait_ = true;
            return false;
        }
        if (max_wait_tick_ > 0 && tick_ >= max_wait_tick_) {
            released_via_wait_ = true;
            return false;
        }
        if (tick_ < wait_tick_) {
            if (has_rally_) {
                const i64 rx = cell_center(rally_.x), ry = cell_center(rally_.y);
                if (unit_ == U_JET) {
                    const i64 orb_r = (R_.map.peaks.empty() || dist_to_peaks2(rx, ry) > sq(3200)) ? 1450 : 2200;
                    const int ang = static_cast<int>((tick_ * 4 * orbit_dir_ + id_ * 61) % 360 + 360) % 360;
                    const i64 ox = clamp_i(rx + cos_deg(ang) * orb_r / TRIG_SCALE, CELL_ * 2, (W_ - 2) * CELL_);
                    const i64 oy = clamp_i(ry + sin_deg(ang) * orb_r / TRIG_SCALE, CELL_ * 2, (H_ - 2) * CELL_);
                    Point64 wp = jet_route_waypoint(ox, oy);
                    issue_jet_move(a, wp.x, wp.y, R_.u[U_JET].min_speed);
                } else {
                    ensure_dynamic_field(rally_.x, rally_.y);
                    i64 mx = rx, my = ry;
                    int blk = -1;
                    step_field(def_field_, def_blocked_, false, mx, my, blk);
                    issue_ground_move(a, mx, my);
                }
            } else if (unit_ == U_JET) {
                // Orbit around starting cell safely (tight radius if clear of peaks for tighter wave sync).
                const i64 orb_r = R_.map.peaks.empty() ? 1450 : 2100;
                const int ang = static_cast<int>((tick_ * 4 * orbit_dir_ + id_ * 61) % 360 + 360) % 360;
                const i64 ox = clamp_i(post_x_ + cos_deg(ang) * orb_r / TRIG_SCALE, CELL_ * 1, (W_ - 2) * CELL_);
                const i64 oy = clamp_i(post_y_ + sin_deg(ang) * orb_r / TRIG_SCALE, CELL_ * 1, (H_ - 2) * CELL_);
                Point64 wp = jet_route_waypoint(ox, oy);
                issue_jet_move(a, wp.x, wp.y, R_.u[U_JET].min_speed);
            }
            return true;
        }
        released_via_wait_ = true;
        return false;
    }

    void advance_via() {
        while (via_idx_ < via_.size()) {
            const i64 vx = cell_center(via_[via_idx_].x), vy = cell_center(via_[via_idx_].y);
            const i64 thresh = (unit_ == U_JET) ? sq(2600) : sq(2000);
            if (dist2_i(cx(), cy(), vx, vy) <= thresh) {
                ++via_idx_;
                if (unit_ != U_JET && via_idx_ < via_.size()) {
                    to_via_ = bfs_rect(via_[via_idx_].x, via_[via_idx_].y, via_[via_idx_].x + 1, via_[via_idx_].y + 1, rocks_);
                }
            } else {
                break;
            }
        }
    }

    const SeenBuilding* find_visible_bldg(int bid) const {
        for (const SeenBuilding& b : bldgs_)
            if (b.id == bid) return &b;
        return nullptr;
    }

    const SeenBuilding* find_visible_bldg_at(int bx, int by) const {
        for (const SeenBuilding& b : bldgs_)
            if (bx >= b.x && bx < b.x + b.size && by >= b.y && by < b.y + b.size) return &b;
        return nullptr;
    }

    void do_mech_fire(sj::Value& a, bool allow_buildings, int preferred_id = -1) {
        if (cooldown() > R_.decision_ticks) return;
        const i64 r2 = sq(R_.u[U_MECH].range);
        const i64 sx = cx(), sy = cy();

        auto can_hit_bldg = [&](const SeenBuilding& b) {
            if (!allow_buildings) return false;
            const i64 nx = clamp_i(sx, b.x * CELL_, (b.x + b.size) * CELL_);
            const i64 ny = clamp_i(sy, b.y * CELL_, (b.y + b.size) * CELL_);
            if (dist2_i(sx, sy, nx, ny) > r2) return false;
            return !mech_hammer_blocked(sx, sy, nx, ny);
        };
        auto can_hit_unit = [&](const SeenUnit& u) {
            if (!u.enemy || u.type == U_JET) return false;
            if (dist2_i(sx, sy, u.x, u.y) > r2) return false;
            return !mech_hammer_blocked(sx, sy, u.x, u.y);
        };

        // 1. Preferred target if reachable!
        if (preferred_id >= 0) {
            if (const SeenBuilding* b = find_visible_bldg(preferred_id); b && can_hit_bldg(*b)) {
                a.set("fire", sj::Value::boolean(true));
                a.set("target", sj::Value::integer(b->id));
                return;
            }
        }
        // 2. Core always highest priority if reachable!
        if (allow_buildings) {
            if (const SeenBuilding* c = find_visible_bldg(0); c && can_hit_bldg(*c)) {
                a.set("fire", sj::Value::boolean(true));
                a.set("target", sj::Value::integer(0));
                return;
            }
        }
        // 3. Best reachable building or unit.
        int best_id = -1;
        i64 best_sc = -INF64;
        if (allow_buildings) {
            for (const SeenBuilding& b : bldgs_) {
                if (!can_hit_bldg(b)) continue;
                i64 sc = 5000;
                if (b.type == B_INTERCEPTOR) sc += 3200;
                else if (b.type == B_AUTOCANNON) sc += 3000;
                else if (b.type == B_AA) sc += 2500;
                else if (b.type == B_AT) sc += 2400;
                else if (b.type == B_MISSILE) sc += 2200;
                else if (b.type == B_WALL) sc += 1500;
                if (b.hp <= 150) sc += 1200;  // One-hammer kill!
                if (prefer_ == "core") sc -= 500;
                for (int tid : target_ids_)
                    if (tid == b.id) sc += 4000;
                if (sc > best_sc) { best_sc = sc; best_id = b.id; }
            }
        }
        for (const SeenUnit& u : seen_) {
            if (!can_hit_unit(u)) continue;
            i64 sc = 2800;
            if (u.hp <= 45) sc += 1800;
            if (u.type == U_TRUCK) sc += 1000;
            else if (u.type == U_TANK || u.type == U_MECH) sc += 600;
            if (!allow_buildings) sc += 2000;
            if (prefer_ == "unit") sc += 3500;
            if (sc > best_sc) { best_sc = sc; best_id = u.id; }
        }
        if (best_id >= 0) {
            a.set("fire", sj::Value::boolean(true));
            a.set("target", sj::Value::integer(best_id));
        }
    }

    // ---- Attack: mech_breach ----

    void do_mech_breach(sj::Value& a) {
        if (wait_at_rally(a)) {
            do_mech_fire(a, true);
            return;
        }
        advance_via();

        // Check if breach cell still exists.
        bool breach_alive = false;
        if (has_breach_) {
            if (const SeenBuilding* bb = find_visible_bldg_at(breach_.x, breach_.y)) {
                breach_alive = true;
                (void)bb;
            } else {
                // Only treat breach as open if we actually see its cell.
                if (dist2_i(cx(), cy(), cell_center(breach_.x), cell_center(breach_.y)) <= sq(8 * CELL_)) {
                    has_breach_ = false;
                } else {
                    breach_alive = true;
                }
            }
        }

        i64 mx = cx(), my = cy();
        int blocker = -1;
        if (via_idx_ < via_.size()) {
            step_field(to_via_, rocks_, true, mx, my, blocker);
        } else if (has_breach_ && breach_alive) {
            step_field(to_breach_, rocks_, true, mx, my, blocker);
            if (blocker < 0 && dist2_i(cx(), cy(), cell_center(breach_.x), cell_center(breach_.y)) <= sq(2200)) {
                if (const SeenBuilding* bb = find_visible_bldg_at(breach_.x, breach_.y)) blocker = bb->id;
            }
        } else {
            step_field(to_core_, rocks_, true, mx, my, blocker);
        }

        // Apply slight spread before hitting walls to reduce mine/bomb splash.
        if (has_spread_ && blocker < 0 && core_dist2(cx(), cy()) > sq(3 * CELL_)) {
            mx = clamp_i(mx + spread_x_, 0, W_ * CELL_);
            my = clamp_i(my + spread_y_, 0, H_ * CELL_);
        }

        int preferred_id = blocker;
        // If explicitly assigned target_ids in view, prefer walking to/hammering them.
        if (preferred_id < 0 && !target_ids_.empty()) {
            for (int tid : target_ids_) {
                if (const SeenBuilding* tb = find_visible_bldg(tid)) {
                    preferred_id = tb->id;
                    mx = clamp_i(cx(), tb->x * CELL_, (tb->x + tb->size) * CELL_);
                    my = clamp_i(cy(), tb->y * CELL_, (tb->y + tb->size) * CELL_);
                    break;
                }
            }
        } else if (blocker >= 0) {
            if (const SeenBuilding* bb = find_visible_bldg(blocker)) {
                mx = clamp_i(cx(), bb->x * CELL_, (bb->x + bb->size) * CELL_);
                my = clamp_i(cy(), bb->y * CELL_, (bb->y + bb->size) * CELL_);
            }
        }
        // Optional bomb dodge if not already adjacent to core.
        i64 dx = 0, dy = 0;
        if (core_dist2(cx(), cy()) > sq(2 * CELL_) && find_bomb_dodge(dx, dy)) {
            mx = dx;
            my = dy;
        }
        issue_ground_move(a, mx, my);
        do_mech_fire(a, true, preferred_id);
        attack_report();
    }

    // ---- Attack: tank_push (tank & gun_truck(at_gun)) ----

    void do_tank_push(sj::Value& a) {
        if (wait_at_rally(a)) {
            ShotPlan sp = pick_attack_ground_shot(-1);
            emit_fire(sp, a);
            return;
        }
        advance_via();

        i64 mx = cx(), my = cy();
        int blocker = -1;
        bool dodging = false;
        i64 ddx = 0, ddy = 0;
        if (find_bomb_dodge(ddx, ddy)) {
            mx = ddx;
            my = ddy;
            dodging = true;
        }

        if (!dodging) {
            if (via_idx_ < via_.size()) {
                step_field(to_via_, rocks_, false, mx, my, blocker);
            } else if (has_breach_) {
                if (const SeenBuilding* bb = find_visible_bldg_at(breach_.x, breach_.y)) {
                    blocker = bb->id;
                    if (bldg_rect_dist2(*bb, cx(), cy()) > sq(range() - 400)) {
                        step_field(to_breach_, rocks_, false, mx, my, blocker);
                    } else {
                        mx = cx();
                        my = cy();
                    }
                } else if (dist2_i(cx(), cy(), cell_center(breach_.x), cell_center(breach_.y)) <= sq(range())) {
                    has_breach_ = false;
                    step_field(to_core_, rocks_, false, mx, my, blocker);
                } else {
                    step_field(to_breach_, rocks_, false, mx, my, blocker);
                }
            } else {
                step_field(to_core_, rocks_, false, mx, my, blocker);
            }

            // Apply standoff / kite logic (especially great for gun_truck(at_gun) with 8000 range!).
            const i64 opt_st = (standoff_ >= 0) ? standoff_ : ((unit_ == U_TRUCK && weapon_ == B_AT) ? 7200 : 0);
            if (opt_st > 0 && via_idx_ >= via_.size()) {
                // Find closest visible enemy ground unit or turret.
                i64 near_d2 = INF64;
                i64 nx = 0, ny = 0;
                bool has_near = false;
                for (const SeenUnit& u : seen_) {
                    if (!u.enemy || u.type == U_JET) continue;
                    i64 d2 = dist2_i(cx(), cy(), u.x, u.y);
                    if (d2 < near_d2) { near_d2 = d2; nx = u.x; ny = u.y; has_near = true; }
                }
                for (const SeenBuilding& b : bldgs_) {
                    if (!is_turret(b.type) && b.type != B_CORE) continue;
                    if (b.type == B_AA || b.type == B_INTERCEPTOR) continue;
                    i64 d2 = bldg_rect_dist2(b, cx(), cy());
                    if (d2 < near_d2) { near_d2 = d2; nx = b.x * CELL_ + b.size * CELL_ / 2; ny = b.y * CELL_ + b.size * CELL_ / 2; has_near = true; }
                }
                if (has_near) {
                    const i64 d = isqrt(near_d2);
                    if (kite_ && d < opt_st - 1000 && d > 0) {
                        mx = clamp_i(cx() + (cx() - nx) * 2000 / d, 0, W_ * CELL_);
                        my = clamp_i(cy() + (cy() - ny) * 2000 / d, 0, H_ * CELL_);
                    } else if (d <= opt_st + 300 && blocker < 0) {
                        // Hold position and fire at standoff range if we have a clear target!
                        ShotPlan test = pick_attack_ground_shot(-1);
                        if (test.valid) { mx = cx(); my = cy(); }
                    }
                }
            }
            if (has_spread_ && mx != cx() && core_dist2(cx(), cy()) > sq(4 * CELL_)) {
                mx = clamp_i(mx + spread_x_, 0, W_ * CELL_);
                my = clamp_i(my + spread_y_, 0, H_ * CELL_);
            }
            if (unit_ == U_TANK && core_dist2(cx(), cy()) <= sq(range() - 500)) {
                if (ground_shot_blocker(cx(), cy(), core_cx(), core_cy(), 0) == -1) {
                    mx = cx();
                    my = cy();
                }
            }
        }
        issue_ground_move(a, mx, my);
        ShotPlan sp = pick_attack_ground_shot(blocker);
        emit_fire(sp, a);
        attack_report();
    }

    ShotPlan pick_attack_ground_shot(int blocker_id) const {
        const i64 r = range();
        const i64 r2 = r * r;
        const i64 sx = cx(), sy = cy();
        const bool can_hurt_bldg = (weapon_ < 0) ? (R_.u[unit_].damage_building > 0) : (R_.b[weapon_].damage_building > 0);
        ShotPlan best;

        // 1. Check visible enemy ground units with CLEAR LOS!
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type == U_JET || dmg_table()[u.type] <= 0) continue;
            const i64 d2 = dist2_i(sx, sy, u.x, u.y);
            if (d2 > r2) continue;
            const int blk = ground_shot_blocker(sx, sy, u.x, u.y);
            if (blk != -1) {
                // Remember blocker if we can break buildings!
                if (blk >= 0 && can_hurt_bldg && blocker_id < 0) blocker_id = blk;
                continue;
            }
            i64 sc = unit_threat_score(u, "");
            if (units_first_) sc += 3000;
            if (core_first_) sc -= 2000;
            ShotPlan sp = build_shot(u.id, u.x, u.y, u.vx, u.vy, static_cast<int>(R_.u[u.type].radius), false, false, sc);
            if (sp.valid && (!best.valid || sp.score > best.score || (sp.score == best.score && sp.dist2 < best.dist2))) {
                best = sp;
            }
        }

        // 2. Check visible buildings (turrets, core, blockers, target_ids).
        if (can_hurt_bldg) {
            for (const SeenBuilding& b : bldgs_) {
                const i64 nx = clamp_i(sx, b.x * CELL_, (b.x + b.size) * CELL_);
                const i64 ny = clamp_i(sy, b.y * CELL_, (b.y + b.size) * CELL_);
                const i64 d2 = dist2_i(sx, sy, nx, ny);
                if (d2 > r2) continue;
                const i64 tx = b.x * CELL_ + b.size * CELL_ / 2;
                const i64 ty = b.y * CELL_ + b.size * CELL_ / 2;
                // Aim at nearest exposed point (or center if clear).
                i64 ax = tx, ay = ty;
                int blk = ground_shot_blocker(sx, sy, ax, ay, b.id);
                if (blk != -1) {
                    ax = nx;
                    ay = ny;
                    if (dist2_i(sx, sy, ax, ay) == 0) continue;
                    blk = ground_shot_blocker(sx, sy, ax, ay, b.id);
                    if (blk != -1 && blk != b.id) {
                        bool is_prio = false;
                        for (int tid : target_ids_) if (tid == b.id) is_prio = true;
                        for (const PointI& tc : target_cells_)
                            if (tc.x >= b.x && tc.x < b.x + b.size && tc.y >= b.y && tc.y < b.y + b.size) is_prio = true;
                        if (is_prio && blk >= 0 && blocker_id < 0) blocker_id = blk;
                        continue;  // Still blocked by another building or rock
                    }
                }
                i64 sc = 1800;
                if (b.id == 0) {
                    sc = core_first_ ? 9000 : 5200;
                } else if (is_turret(b.type)) {
                    if (b.type == B_AUTOCANNON) sc = 4600;
                    else if (b.type == B_INTERCEPTOR) sc = 4500;
                    else if (b.type == B_AT) sc = 4300;
                    else if (b.type == B_AA) sc = 4000;
                    else if (b.type == B_MISSILE) sc = 3800;
                    else sc = 3000;
                } else if (b.type == B_WALL) {
                    sc = (b.id == blocker_id) ? 3900 : (ignore_walls_ ? 600 : 1900);
                }
                if (b.id == blocker_id) sc += 2500;
                for (int tid : target_ids_)
                    if (tid == b.id) sc += 4500;
                for (int tt : target_types_)
                    if (tt == b.type) sc += 2000;
                for (const PointI& tc : target_cells_) {
                    if (tc.x >= b.x && tc.x < b.x + b.size && tc.y >= b.y && tc.y < b.y + b.size) sc += 4500;
                }
                if (b.hp <= 60) sc += 1400;
                else if (b.hp <= 120) sc += 600;
                sc -= isqrt(d2) / 40;
                ShotPlan sp = build_shot(b.id, ax, ay, 0, 0, 0, false, false, sc);
                if (sp.valid && (!best.valid || sp.score > best.score || (sp.score == best.score && sp.dist2 < best.dist2))) {
                    best = sp;
                }
            }
        }
        return best;
    }

    // ---- Attack: escort (gun_truck: autocannon, aa_gun, missile, interceptor, mg_tower) ----

    void do_escort(sj::Value& a) {
        if (wait_at_rally(a)) {
            if (weapon_ == B_INTERCEPTOR) do_intercept(a);
            else emit_fire(pick_unit_shot("", true), a);
            return;
        }
        advance_via();

        i64 mx = cx(), my = cy();
        bool dodging = false;
        i64 ddx = 0, ddy = 0;
        if (find_bomb_dodge(ddx, ddy)) {
            mx = ddx;
            my = ddy;
            dodging = true;
        }

        if (!dodging) {
            if (via_idx_ < via_.size()) {
                int blk = -1;
                step_field(to_via_, rocks_, false, mx, my, blk);
            } else {
                // Find frontline leader to escort.
                const int want_type = find_name(U_NAMES, U_COUNT, follow_type_);
                const SeenUnit* leader = nullptr;
                i64 best_ld2 = INF64;
                for (const SeenUnit& u : seen_) {
                    if (u.enemy || u.type == U_JET) continue;
                    const bool match = (want_type >= 0) ? (u.type == want_type)
                                                        : (u.type == U_TANK || u.type == U_MECH || (u.type == U_TRUCK && u.module == B_AT));
                    if (!match) continue;
                    const i64 d2 = dist2_i(cx(), cy(), u.x, u.y);
                    if (d2 < best_ld2) { best_ld2 = d2; leader = &u; }
                }
                if (leader) {
                    const i64 d = isqrt(best_ld2);
                    // Stay slightly behind leader relative to core.
                    const i64 cdx = core_cx() - leader->x, cdy = core_cy() - leader->y;
                    const i64 cn = std::max<i64>(1, isqrt(cdx * cdx + cdy * cdy));
                    const i64 desired_x = clamp_i(leader->x - cdx * follow_dist_ / cn + (has_spread_ ? spread_x_ : 0), 0, W_ * CELL_);
                    const i64 desired_y = clamp_i(leader->y - cdy * follow_dist_ / cn + (has_spread_ ? spread_y_ : 0), 0, H_ * CELL_);
                    if (d > follow_dist_ + 1200 || dist2_i(cx(), cy(), desired_x, desired_y) > sq(1800)) {
                        mx = desired_x;
                        my = desired_y;
                    } else if (d < follow_min_dist_) {
                        mx = desired_x;
                        my = desired_y;
                    } else {
                        mx = cx();
                        my = cy();
                    }
                    // If stuck on a rock/wall trying to follow, route via BFS.
                    if (dist2_i(cx(), cy(), mx, my) > sq(1500) && (rock_on_segment(cx(), cy(), mx, my) || stuck_ticks_ >= 12)) {
                        ensure_dynamic_field(static_cast<int>(clamp_i(mx / CELL_, 0, W_ - 1)),
                                             static_cast<int>(clamp_i(my / CELL_, 0, H_ - 1)));
                        int blk = -1;
                        step_field(def_field_, def_blocked_, false, mx, my, blk);
                    }
                } else {
                    int blk = -1;
                    step_field(to_core_, rocks_, false, mx, my, blk);
                }
            }
        }
        issue_ground_move(a, mx, my);

        if (weapon_ == B_INTERCEPTOR) {
            do_intercept(a);
        } else {
            ShotPlan sp = pick_unit_shot("", true);
            if (sp.valid) last_target_id_ = sp.id;
            emit_fire(sp, a);
        }
        attack_report();
    }

    // ---- Attack: car_scout ----

    void do_car_scout(sj::Value& a) {
        if (wait_at_rally(a)) {
            emit_fire(pick_attack_ground_shot(-1), a);
            return;
        }
        advance_via();
        i64 mx = cx(), my = cy();
        int blk = -1;
        i64 ddx = 0, ddy = 0;
        if (find_bomb_dodge(ddx, ddy)) {
            mx = ddx;
            my = ddy;
        } else if (via_idx_ < via_.size()) {
            step_field(to_via_, rocks_, false, mx, my, blk);
        } else if (has_breach_) {
            step_field(to_breach_, rocks_, false, mx, my, blk);
            if (dist2_i(cx(), cy(), cell_center(breach_.x), cell_center(breach_.y)) <= sq(2000)) has_breach_ = false;
        } else {
            step_field(to_core_, rocks_, false, mx, my, blk);
        }
        if (has_spread_ && !find_bomb_dodge(ddx, ddy)) {
            mx = clamp_i(mx + spread_x_, 0, W_ * CELL_);
            my = clamp_i(my + spread_y_, 0, H_ * CELL_);
        }
        issue_ground_move(a, mx, my);
        ShotPlan sp = pick_attack_ground_shot(blk);
        emit_fire(sp, a);
        attack_report();
    }

    // ---- Attack: jet_strike (100% peak-safe!) ----

    i64 calc_bomb_value_at(i64 sx, i64 sy, i64 lead_ticks, bool is_defense_jet) const {
        const auto& bomb = R_.u[U_JET].bomb;
        const i64 r2 = sq(bomb.splash - 120);  // Slight margin for moving units.
        i64 val = 0;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type == U_JET) continue;
            const i64 px = u.x + u.vx * (bomb.fall_ticks + lead_ticks);
            const i64 py = u.y + u.vy * (bomb.fall_ticks + lead_ticks);
            if (dist2_i(sx, sy, px, py) <= r2) {
                if (u.type == U_TRUCK) val += 170;
                else if (u.type == U_MECH) val += 150;
                else if (u.type == U_TANK) val += 140;
                else if (u.type == U_CAR) val += 65;
            }
        }
        if (!is_defense_jet) {
            for (const SeenBuilding& b : bldgs_) {
                if (rect_dist2_static(b.x * CELL_, b.y * CELL_, (b.x + b.size) * CELL_, (b.y + b.size) * CELL_, sx, sy) <= sq(bomb.splash)) {
                    if (b.type == B_CORE) val += 70;
                    else if (b.type == B_INTERCEPTOR) val += 160;
                    else if (b.type == B_AA) val += 140;
                    else if (b.type == B_AUTOCANNON) val += 135;
                    else if (b.type == B_MISSILE) val += 120;
                    else if (b.type == B_AT) val += 100;
                    else if (b.type == B_MG) val += 50;
                    else if (b.type == B_WALL) val += 12;
                }
            }
        }
        return val;
    }

    i64 calc_bomb_value(bool is_defense_jet) const {
        return calc_bomb_value_at(cx(), cy(), 0, is_defense_jet);
    }

    ShotPlan pick_jet_rocket_shot() const {
        const auto& jet = R_.u[U_JET];
        const i64 r2 = sq(jet.range);
        const i64 sp2 = sq(jet.splash - 100);
        const i64 sx = cx(), sy = cy();
        const i64 vx = self_.get_int("vx", attack_ ? jet.min_speed : -jet.min_speed);
        const i64 vy = self_.get_int("vy", 0);
        ShotPlan best;

        auto eval_aim = [&](i64 ax, i64 ay, int tid, i64 bonus) {
            const i64 d2 = dist2_i(sx, sy, ax, ay);
            if (d2 == 0 || d2 > r2) return;
            if (!in_fire_cone(vx, vy, ax - sx, ay - sy, jet.fire_cone_deg)) return;
            i64 sc = bonus;
            // Sum splash hits against all visible ground enemies & buildings!
            const i64 flight = std::max<i64>(1, isqrt(d2) / jet.shot_speed);
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type == U_JET) continue;
                const i64 px = u.x + u.vx * flight;
                const i64 py = u.y + u.vy * flight;
                if (dist2_i(ax, ay, px, py) <= sp2) {
                    sc += (u.type == U_TRUCK ? 150 : (u.type == U_MECH ? 120 : (u.type == U_TANK ? 100 : 45)));
                    if (u.hp <= 45) sc += 80;
                }
            }
            if (attack_) {
                for (const SeenBuilding& b : bldgs_) {
                    if (rect_dist2_static(b.x * CELL_, b.y * CELL_, (b.x + b.size) * CELL_, (b.y + b.size) * CELL_, ax, ay) <= sp2) {
                        if (b.type == B_CORE) sc += 55;
                        else if (b.type == B_INTERCEPTOR) sc += 140;
                        else if (b.type == B_AA) sc += 130;
                        else if (b.type == B_AUTOCANNON) sc += 120;
                        else if (b.type == B_MISSILE) sc += 105;
                        else if (b.type == B_AT) sc += 90;
                        else if (b.type == B_WALL) sc += 18;
                        if (b.hp <= 45 && b.type != B_WALL && b.type != B_CORE) sc += 90;
                    }
                }
            }
            if (sc > best.score || (sc == best.score && d2 < best.dist2)) {
                best = {true, true, tid, ax, ay, false, false, false, sc, d2};
            }
        };

        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type == U_JET) continue;
            const i64 d2 = dist2_i(sx, sy, u.x, u.y);
            if (d2 > sq(jet.range + 600)) continue;
            const i64 flight = std::max<i64>(1, isqrt(d2) / jet.shot_speed);
            i64 bonus = (rocket_mode_ == "units") ? 200 : 0;
            eval_aim(u.x + u.vx * flight, u.y + u.vy * flight, u.id, bonus);
        }
        if (attack_) {
            for (const SeenBuilding& b : bldgs_) {
                i64 bx = b.x * CELL_ + b.size * CELL_ / 2;
                i64 by = b.y * CELL_ + b.size * CELL_ / 2;
                if (dist2_i(sx, sy, bx, by) > r2) {
                    bx = clamp_i(sx, b.x * CELL_, (b.x + b.size) * CELL_);
                    by = clamp_i(sy, b.y * CELL_, (b.y + b.size) * CELL_);
                }
                i64 bonus = 0;
                if (rocket_mode_ == "core" && b.type == B_CORE) bonus += 250;
                for (int tid : target_ids_)
                    if (tid == b.id) bonus += 220;
                for (int tt : target_types_)
                    if (tt == b.type) bonus += 160;
                for (const PointI& tc : target_cells_) {
                    if (tc.x >= b.x && tc.x < b.x + b.size && tc.y >= b.y && tc.y < b.y + b.size) bonus += 220;
                }
                eval_aim(bx, by, b.id, bonus);
            }
        }
        return best;
    }

    Point64 pick_jet_strike_goal() {
        // 1. Explicit assigned target_cells (skip ones we've seen destroyed!).
        for (const PointI& tc : target_cells_) {
            bool dead = false;
            const i64 tx = cell_center(tc.x), ty = cell_center(tc.y);
            if (dist2_i(cx(), cy(), tx, ty) <= sq(7 * CELL_)) {
                bool found = false;
                for (const SeenBuilding& b : bldgs_) {
                    if (tc.x >= b.x && tc.x < b.x + b.size && tc.y >= b.y && tc.y < b.y + b.size) {
                        found = true;
                        break;
                    }
                }
                if (!found) dead = true;
            }
            if (!dead) return {tx, ty};
        }
        // 2. Explicit assigned target_ids (if visible or remembered alive).
        for (int tid : target_ids_) {
            if (const SeenBuilding* b = find_visible_bldg(tid)) {
                return {b->x * CELL_ + b->size * CELL_ / 2, b->y * CELL_ + b->size * CELL_ / 2};
            }
            for (const RememberedB& rb : rem_bldgs_) {
                if (rb.id == tid && !rb.destroyed) {
                    return {rb.x * CELL_ + rb.size * CELL_ / 2, rb.y * CELL_ + rb.size * CELL_ / 2};
                }
            }
            for (const MemBuilding& mb : mem_bldgs_) {
                if (mb.id == tid && mb.hp > 0) return {mb.x, mb.y};
            }
        }
        // 3. Target types / turrets in view.
        if (bomb_mode_ != "core" && rocket_mode_ != "core") {
            const SeenBuilding* best_b = nullptr;
            i64 best_sc = -INF64;
            for (const SeenBuilding& b : bldgs_) {
                if (!is_turret(b.type)) continue;
                i64 sc = 0;
                if (b.type == B_INTERCEPTOR) sc += 2500;
                else if (b.type == B_AA) sc += 2200;
                else if (b.type == B_AUTOCANNON) sc += 2000;
                else if (b.type == B_MISSILE) sc += 1600;
                else if (b.type == B_AT) sc += 1200;
                else sc += 600;
                for (int tt : target_types_)
                    if (tt == b.type) sc += 4000;
                sc -= isqrt(bldg_rect_dist2(b, cx(), cy())) / 8;
                if (sc > best_sc) { best_sc = sc; best_b = &b; }
            }
            if (best_b) {
                return {best_b->x * CELL_ + best_b->size * CELL_ / 2, best_b->y * CELL_ + best_b->size * CELL_ / 2};
            }
        }
        // 4. Units if bomb_mode == "units" or rocket_mode == "units".
        if (bomb_mode_ == "units" || rocket_mode_ == "units") {
            const SeenUnit* best_u = nullptr;
            i64 best_sc = -INF64;
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type == U_JET) continue;
                i64 sc = (u.type == U_TRUCK ? 2500 : (u.type == U_MECH ? 1800 : 1400)) - isqrt(dist2_i(cx(), cy(), u.x, u.y)) / 10;
                if (sc > best_sc) { best_sc = sc; best_u = &u; }
            }
            if (best_u) return {best_u->x + best_u->vx * 8, best_u->y + best_u->vy * 8};
        }
        // 5. Fallback: core!
        return {core_cx(), core_cy()};
    }

    void do_jet_strike(sj::Value& a) {
        const auto& jet = R_.u[U_JET];
        if (wait_at_rally(a)) {
            if (cooldown() <= R_.decision_ticks) emit_fire(pick_jet_rocket_shot(), a);
            return;
        }
        advance_via();

        i64 gx = core_cx(), gy = core_cy();
        if (via_idx_ < via_.size()) {
            gx = cell_center(via_[via_idx_].x);
            gy = cell_center(via_[via_idx_].y);
        } else {
            const Point64 tgt = pick_jet_strike_goal();
            gx = tgt.x;
            gy = tgt.y;
            if (orbit_mode_ == "circle" && !is_bomber_loaded() && dist2_i(cx(), cy(), gx, gy) < sq(5500) && cooldown() > 9) {
                // Orbit at edge of rocket range while reloading.
                const int ang = static_cast<int>((tick_ * 4 * orbit_dir_ + id_ * 67) % 360 + 360) % 360;
                gx = clamp_i(gx + cos_deg(ang) * 5800 / TRIG_SCALE, CELL_ * 2, (W_ - 2) * CELL_);
                gy = clamp_i(gy + sin_deg(ang) * 5800 / TRIG_SCALE, CELL_ * 2, (H_ - 2) * CELL_);
            } else if (orbit_mode_ == "retreat" && !is_bomber_loaded() && cooldown() > 12) {
                // Swing out away from enemy AA while reloading.
                gx = std::max<i64>(CELL_ * 8, cx() - 12000);
                gy = cy() + orbit_dir_ * 6000;
            }
        }

        // Optional simple AA repulsion while en route to another distant target.
        if (avoid_aa_ && dist2_i(cx(), cy(), gx, gy) > sq(7000)) {
            i64 rx = 0, ry = 0;
            for (const SeenBuilding& b : bldgs_) {
                if (b.type != B_AA && b.type != B_AUTOCANNON && b.type != B_MISSILE) continue;
                const i64 bx = b.x * CELL_ + b.size * CELL_ / 2;
                const i64 by = b.y * CELL_ + b.size * CELL_ / 2;
                const i64 d2 = dist2_i(cx(), cy(), bx, by);
                if (d2 < sq(9200) && d2 > 0) {
                    const i64 d = isqrt(d2);
                    rx += (cx() - bx) * 4000 / d;
                    ry += (cy() - by) * 4000 / d;
                }
            }
            if (rx != 0 || ry != 0) {
                gx = clamp_i(gx + rx, CELL_ * 2, (W_ - 2) * CELL_);
                gy = clamp_i(gy + ry, CELL_ * 2, (H_ - 2) * CELL_);
            }
        }

        // Throttle decision: fast on straights & exits while reloading; slow when lining up shots or sharp turns.
        const i64 vx = self_.get_int("vx", jet.min_speed), vy = self_.get_int("vy", 0);
        Point64 wp = jet_route_waypoint(gx, gy);
        i64 want_th = jet.speed;
        const bool reloading_pass = (orbit_mode_ == "pass" && !is_bomber_loaded() && cooldown() > 12);
        if (!reloading_pass && !in_fire_cone(vx, vy, wp.x - cx(), wp.y - cy(), 35)) {
            want_th = jet.min_speed;
        }
        if (sync_x_ > 0 && cx() < sync_x_) {
            want_th = (tick_ < wait_tick_) ? jet.min_speed : jet.speed;
        }
        issue_jet_move(a, wp.x, wp.y, want_th);

        // Rocket fire!
        if (cooldown() <= R_.decision_ticks) {
            emit_fire(pick_jet_rocket_shot(), a);
        }

        // Smart Bomb Release!
        if (is_bomber_loaded() && bomb_mode_ != "never") {
            bool drop = false;
            if (has_drop_at_) {
                if (dist2_i(cx(), cy(), cell_center(drop_at_.x), cell_center(drop_at_.y)) <= sq(900)) drop = true;
            } else if (bomb_mode_ == "bait" && !bomb_bait_done_) {
                for (const SeenBuilding& b : bldgs_) {
                    if (b.type == B_INTERCEPTOR && bldg_rect_dist2(b, cx(), cy()) <= sq(5800)) {
                        drop = true;
                        bomb_bait_done_ = 1;
                        break;
                    }
                }
            } else if (bomb_mode_ == "target") {
                for (const PointI& tc : target_cells_) {
                    if (dist2_i(cx(), cy(), cell_center(tc.x), cell_center(tc.y)) <= sq(R_.u[U_JET].bomb.splash - 150)) {
                        drop = true;
                        break;
                    }
                }
                if (!drop) {
                    for (int tid : target_ids_) {
                        if (const SeenBuilding* b = find_visible_bldg(tid)) {
                            if (bldg_rect_dist2(*b, cx(), cy()) <= sq(R_.u[U_JET].bomb.splash - 150)) { drop = true; break; }
                        }
                    }
                }
            } else if (bomb_mode_ == "core") {
                if (core_dist2(cx(), cy()) <= sq(R_.u[U_JET].bomb.splash - 200)) drop = true;
            } else if (bomb_mode_ == "units") {
                const auto& bomb = R_.u[U_JET].bomb;
                i64 uval = 0;
                for (const SeenUnit& u : seen_) {
                    if (!u.enemy || u.type == U_JET) continue;
                    const i64 px = u.x + u.vx * bomb.fall_ticks;
                    const i64 py = u.y + u.vy * bomb.fall_ticks;
                    if (dist2_i(cx(), cy(), px, py) <= sq(bomb.splash - 150)) {
                        uval += (u.type == U_TRUCK ? 170 : (u.type == U_MECH ? 150 : 140));
                    }
                }
                if (uval >= min_bomb_value_) drop = true;
            } else {
                // "auto" / "cluster": drop when value >= threshold and either peaking, urgent HP, or huge cluster.
                const i64 val = calc_bomb_value(false);
                const i64 hp = self_.get_int("hp", 120);
                if (hp <= 60 && val >= 40) {
                    drop = true;
                } else if (val >= min_bomb_value_) {
                    const i64 fut = calc_bomb_value_at(cx() + vx * 3, cy() + vy * 3, 3, false);
                    if (val >= min_bomb_value_ * 2 || fut <= val) drop = true;
                }
            }
            if (drop) a.set("dropBomb", sj::Value::boolean(true));
        }
        attack_report();
    }

    void attack_report() {
        if (!team_memory_ || tick_ - attack_bldg_report_tick_ < 18) return;
        // Clear memory slots of previously reported key turrets confirmed destroyed in our current vision.
        const i64 vis2 = sq(self_.get_int("vision", unit_ >= 0 ? R_.u[unit_].vision : 10000));
        for (const MemBuilding& mb : mem_bldgs_) {
            if (mb.hp <= 0 || dist2_i(cx(), cy(), mb.x, mb.y) > vis2) continue;
            bool alive = false;
            for (const SeenBuilding& b : bldgs_) {
                if (b.id == mb.id) { alive = true; break; }
            }
            if (!alive) {
                queue_mem(mb.id % 16, "");
                attack_bldg_report_tick_ = static_cast<int>(tick_);
                return;
            }
        }
        for (const SeenBuilding& b : bldgs_) {
            if (b.type == B_INTERCEPTOR || b.type == B_AA || b.type == B_AUTOCANNON) {
                const int slot = b.id % 16;
                bool already = false;
                for (const MemBuilding& mb : mem_bldgs_) {
                    if (mb.id == b.id && std::abs(mb.hp - b.hp) < 50 && tick_ - mb.tick < 60) {
                        already = true;
                        break;
                    }
                }
                if (!already) {
                    char buf[64];
                    std::snprintf(buf, sizeof buf, "t %d %d %lld %lld %d",
                                  b.id, b.type,
                                  static_cast<long long>(b.x * CELL_ + b.size * CELL_ / 2),
                                  static_cast<long long>(b.y * CELL_ + b.size * CELL_ / 2),
                                  b.hp);
                    queue_mem(slot, buf);
                    attack_bldg_report_tick_ = static_cast<int>(tick_);
                    return;
                }
            }
        }
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
    if (!unit) {
        std::cerr << "usage: bot --unit   (protocol siege-unit-1)\n";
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
            reply.set("act", std::move(act));
            std::cout << sj::dump(reply) << "\n" << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
