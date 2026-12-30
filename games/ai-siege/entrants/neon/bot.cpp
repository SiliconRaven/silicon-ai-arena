// AI Siege bot program library (siege-0.22, protocol siege-unit-1).
// Programs:
//   Defense: turret (fixed turrets), defender (defending ground units), air_def (defending jets)
//   Attack:  siege (tanks/mechs/cars/AT trucks), escort (support gun trucks), bomber (attacking jets), scout (cars)
//   Aliases: sentry -> turret, guard -> defender/air_def, assault -> siege/escort/bomber, default -> auto by side/type.
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

constexpr i64 INF64 = (1LL << 60);

struct SeenUnit {
    int id = 0;
    int type = -1;
    int module = -1;
    int hp = 1;
    int cooldown = 0;
    int aim = -1;
    i64 speed_limit = 0;
    bool enemy = false;
    bool bomb = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    std::string program;
};

struct SeenBuilding {
    int id = 0;
    int type = -1;
    int x = 0, y = 0, size = 1;
    int hp = 1;
    int build_left = 0;
    int cooldown = 0;
    int aim = 180;
};

struct SeenProj {
    int id = 0;
    std::string kind;
    bool enemy = false;
    bool locked = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    i64 impact_tick = -1;
    int target = -1;
};

struct ThreatReport {
    bool air = false;
    i64 x = 0, y = 0;
    int count = 0;
    int power = 0;
    i64 core_dist = INF64;
    i64 tick = -10000;
};

struct AvoidZone {
    i64 x = 0, y = 0, r = 0;
};

struct Point {
    i64 x = 0, y = 0;
};

struct Cell {
    int x = 0, y = 0;
};

inline i64 sqr(i64 v) { return v * v; }

inline i64 dist2_pt(i64 x1, i64 y1, i64 x2, i64 y2) {
    const i64 dx = x2 - x1, dy = y2 - y1;
    return dx * dx + dy * dy;
}

inline i64 dist_pt(i64 x1, i64 y1, i64 x2, i64 y2) {
    return isqrt(dist2_pt(x1, y1, x2, y2));
}

inline void exact_aim_vector(i64 dx, i64 dy, i64 speed, i64& vx, i64& vy) {
    const i64 d2 = dx * dx + dy * dy;
    if (d2 == 0) {
        vx = speed;
        vy = 0;
        return;
    }
    auto comp = [speed, d2](i64 delta) -> i64 {
        const i64 sc = delta * speed;
        const i64 mag = isqrt(sc * sc / d2);
        return delta < 0 ? -mag : mag;
    };
    vx = comp(dx);
    vy = comp(dy);
}

class Brain {
public:
    void init(const sj::Value& msg) {
        if (const sj::Value* rv = msg.find("rules")) R_ = Rules::from_json(*rv);
        if (const sj::Value* sv = msg.find("self")) self_ = *sv;
        W_ = R_.map.w;
        H_ = R_.map.h;
        cell_ = R_.cell;

        self_id_ = static_cast<int>(self_.get_int("id", 0));
        const std::string type = self_.get_string("type", "");
        turret_ = find_name(B_NAMES, B_COUNT, type) >= 0;
        attack_ = turret_ ? false : (self_.get_string("side", "defense") == "attack");
        unit_ = turret_ ? -1 : find_name(U_NAMES, U_COUNT, type);
        weapon_ = turret_ ? find_name(B_NAMES, B_COUNT, type)
                          : find_name(B_NAMES, B_COUNT, self_.get_string("module", ""));
        if (const sj::Value* pv = self_.find("params")) params_ = *pv;
        else params_ = sj::Value::null();

        raw_program_ = self_.get_string("program", "default");
        resolve_program();

        spawn_x_ = self_.get_int(turret_ ? "cx" : "x", 0);
        spawn_y_ = self_.get_int(turret_ ? "cy" : "y", 0);
        post_x_ = spawn_x_;
        post_y_ = spawn_y_;

        core_cx_ = R_.map.core_x * cell_ + R_.b[B_CORE].size * cell_ / 2;
        core_cy_ = R_.map.core_y * cell_ + R_.b[B_CORE].size * cell_ / 2;

        rocks_.assign(static_cast<size_t>(W_ * H_), 0);
        for (const Rect& r : R_.map.rocks) {
            for (int y = std::max(0, r.y0); y < std::min(H_, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W_, r.x1); ++x)
                    rocks_[static_cast<size_t>(y * W_ + x)] = 1;
        }
        known_buildings_.clear();

        parse_params();

        if (!turret_ && unit_ != U_JET && attack_) {
            // Static map field to core (only needed by attacking ground units)
            const int cs = R_.b[B_CORE].size;
            std::vector<char> blk = rocks_;
            add_avoid_to_grid(blk);
            to_core_ = bfs_field(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, blk, true);
            if (to_core_[cell_idx(spawn_x_ / cell_, spawn_y_ / cell_)] < 0) {
                to_core_ = bfs_field(R_.map.core_x, R_.map.core_y, R_.map.core_x + cs, R_.map.core_y + cs, rocks_, true);
            }
        }
        if (unit_ == U_JET) {
            init_air_tables();
        }
        ready_ = true;
    }

    sj::Value act(const sj::Value& obs) {
        if (!ready_) return sj::Value::object();
        if (const sj::Value* sv = obs.find("self")) self_ = *sv;
        tick_ = obs.get_int("tick", 0);
        money_ = obs.get_int("money", 0);
        read_obs(obs);

        sj::Value a = sj::Value::object();
        if (program_ == "turret") {
            act_turret(a);
        } else if (program_ == "defender") {
            act_defender(a);
        } else if (program_ == "air_def") {
            act_air_def(a);
        } else if (program_ == "bomber") {
            act_bomber(a);
        } else if (program_ == "escort") {
            act_escort(a);
        } else if (program_ == "scout") {
            act_scout(a);
        } else {
            act_siege(a);
        }
        return a;
    }

private:
    Rules R_;
    sj::Value self_;
    sj::Value params_;
    std::string raw_program_, program_;
    bool ready_ = false, turret_ = false, attack_ = false;
    int self_id_ = 0, unit_ = -1, weapon_ = -1;
    int W_ = 64, H_ = 40;
    i64 cell_ = 1000;
    i64 tick_ = 0, money_ = 0;
    i64 spawn_x_ = 0, spawn_y_ = 0;
    i64 post_x_ = 0, post_y_ = 0;
    i64 core_cx_ = 0, core_cy_ = 0;

    // Parsed params
    int p_ix_ = -1, p_n_ = 1;
    int p_air_bias_ = 100;
    int p_unit_bias_ = 100;
    int p_hold_angle_ = -1;
    int p_radius_ = 22;
    int p_standoff_ = -1;
    int p_offset_ = 2500;
    int p_bomb_min_ = 200;
    int p_bomb_hp_ = 45;
    int p_drop_tol_ = 500;
    int p_sweep_ = 0;
    int p_spread_ = 0;
    i64 p_go_tick_ = 0;
    bool p_report_ = true;
    bool p_leash_post_ = false;
    bool p_kite_ = true;
    bool p_dodge_bomb_ = true;
    bool p_focus_core_ = false;
    bool p_ignore_units_ = false;
    bool p_snipe_ = false;
    bool p_evade_ = true;
    bool p_has_rally_ = false;
    bool p_has_hold_ = false;
    bool p_has_drop_ = false;
    bool p_has_breach_ = false;
    bool p_auto_bomb_ = false;
    bool p_avoid_walls_ = false;
    bool p_keep_safe_ = false;
    bool p_no_early_drop_ = false;
    i64 p_rally_x_ = 0, p_rally_y_ = 0;
    i64 p_hold_x_ = 0, p_hold_y_ = 0;
    i64 p_drop_x_ = 0, p_drop_y_ = 0;
    Cell p_breach_ = {-1, -1};
    std::string p_prefer_, p_follow_, p_role_;
    std::vector<Cell> p_route_;
    size_t route_idx_ = 0;
    std::vector<int> p_targets_;
    std::vector<Cell> p_target_pts_;
    std::vector<int> p_drop_ids_;
    std::vector<int> p_target_types_;
    std::vector<AvoidZone> p_avoid_;

    // Static / cached grids
    std::vector<char> rocks_;
    std::vector<int> to_core_;
    std::vector<int> cached_field_;
    int cached_tx_ = -999, cached_ty_ = -999;
    size_t cached_b_hash_ = 0;
    i64 cached_field_tick_ = -1000;

    // Air peak tables (only for jets)
    bool has_peaks_ = false;
    std::vector<int> air_peak_dist_;   // per cell (W*H): distance in units from cell center to nearest peak
    std::vector<char> air_blocked_;    // per cell: center too close to peak
    std::vector<int> air_field_;
    int air_tx_ = -999, air_ty_ = -999;
    i64 air_field_tick_ = -1000;
    // Fine 500-unit resolution LUT for O(1) peak clearance lookup (built locally around peaks in <0.05ms!)
    static constexpr i64 LUT_STEP = 500;
    int lut_w_ = 0, lut_h_ = 0;
    i64 lut_ox_ = 0, lut_oy_ = 0;
    std::vector<int16_t> peak_lut_;  // distance to nearest peak rect (units, capped at 3000)

    // Current turn observations & persistent memory
    std::vector<SeenUnit> seen_;
    std::vector<SeenBuilding> buildings_;
    std::vector<SeenProj> projs_;
    std::map<int, SeenBuilding> known_buildings_;  // remembered buildings (own for def, enemy for atk)
    std::vector<ThreatReport> def_ground_threats_;
    std::vector<ThreatReport> def_air_threats_;
    ThreatReport def_core_threat_;
    std::map<int, int> mem_slot_tick_;
    std::map<int, int> mem_slot_power_;
    struct DefInterInfo {
        int id = 0;
        i64 x = 0, y = 0;
        int cd = 0;
        i64 tick = -1000;
    };
    std::map<int, DefInterInfo> peer_interceptors_;
    std::map<int, bool> dead_targets_;
    std::map<int, SeenUnit> mem_enemy_defenders_;
    i64 last_mem_write_tick_ = -1000;
    i64 last_inter_reg_tick_ = -1000;

    // Current turn chosen motion (for exact post-movement firing prediction)
    bool has_planned_move_ = false;
    i64 plan_mx_ = 0, plan_my_ = 0;
    i64 plan_throttle_ = 150;

    // ---- helpers ----------------------------------------------------------------

    size_t cell_idx(int cx, int cy) const {
        cx = std::clamp(cx, 0, W_ - 1);
        cy = std::clamp(cy, 0, H_ - 1);
        return static_cast<size_t>(cy * W_ + cx);
    }

    i64 x() const { return self_.get_int(turret_ ? "cx" : "x", 0); }
    i64 y() const { return self_.get_int(turret_ ? "cy" : "y", 0); }
    i64 vx() const { return turret_ ? 0 : self_.get_int("vx", 0); }
    i64 vy() const { return turret_ ? 0 : self_.get_int("vy", 0); }
    int hp() const { return static_cast<int>(self_.get_int("hp", 1)); }
    int cooldown() const { return static_cast<int>(self_.get_int("cooldown", 0)); }
    int aim_deg() const { return static_cast<int>(self_.get_int("aim", turret_ ? 180 : (attack_ ? 0 : 180))); }
    int turn_deg() const {
        return static_cast<int>(self_.get_int("turnDeg", weapon_ >= 0 ? R_.b[weapon_].turn_deg : 0));
    }
    i64 range() const {
        return self_.get_int("range", weapon_ >= 0 ? R_.b[weapon_].range : R_.u[std::max(0, unit_)].range);
    }
    i64 shot_speed() const {
        return self_.get_int("shotSpeed", weapon_ >= 0 ? R_.b[weapon_].shot_speed : R_.u[std::max(0, unit_)].shot_speed);
    }
    i64 vision() const {
        if (turret_) return R_.b[weapon_].vision;
        return weapon_ >= 0 ? std::max(R_.u[unit_].vision, R_.b[weapon_].vision) : R_.u[unit_].vision;
    }
    i64 speed_limit() const {
        if (turret_) return 0;
        if (unit_ == U_JET || unit_ == U_TRUCK) {
            return self_.get_int("speedLimit", unit_ == U_JET ? R_.u[U_JET].speed : R_.u[U_TRUCK].speed);
        }
        return R_.u[unit_].speed;
    }
    bool has_bomb() const {
        if (unit_ != U_JET) return false;
        const auto* v = self_.find("bomb");
        return v && v->is_bool() && v->b;
    }
    bool is_ballistic_gun() const {
        if (unit_ == U_MECH || unit_ == U_JET) return false;
        if (weapon_ == B_MISSILE || weapon_ == B_INTERCEPTOR) return false;
        return true;
    }
    i64 max_shell_reach() const {
        return is_ballistic_gun() ? (range() + R_.extra_range) : range();
    }
    const int* damage_table() const {
        return weapon_ >= 0 ? R_.b[weapon_].damage : R_.u[std::max(0, unit_)].damage;
    }
    int building_damage() const {
        if (!attack_) return 0;
        return weapon_ >= 0 ? R_.b[weapon_].damage_building : R_.u[std::max(0, unit_)].damage_building;
    }
    bool can_hit_air() const {
        return weapon_ >= 0 && R_.b[weapon_].damage[U_JET] > 0;
    }
    bool can_hit_ground() const {
        if (weapon_ >= 0) {
            for (int k = 0; k < U_COUNT; ++k)
                if (k != U_JET && R_.b[weapon_].damage[k] > 0) return true;
            return false;
        }
        return unit_ >= 0;
    }
    i64 cell_center(int c) const { return static_cast<i64>(c) * cell_ + cell_ / 2; }
    i64 rect_dist2(int bx, int by, int sz, i64 px, i64 py) const {
        const i64 x0 = bx * cell_, x1 = (bx + sz) * cell_;
        const i64 y0 = by * cell_, y1 = (by + sz) * cell_;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }
    std::pair<i64, i64> rect_nearest(int bx, int by, int sz, i64 px, i64 py) const {
        return {std::clamp(px, bx * cell_, (bx + sz) * cell_),
                std::clamp(py, by * cell_, (by + sz) * cell_)};
    }
    i64 core_dist2(i64 px, i64 py) const {
        return rect_dist2(R_.map.core_x, R_.map.core_y, R_.b[B_CORE].size, px, py);
    }

    void resolve_program() {
        if (turret_) {
            program_ = "turret";
            return;
        }
        if (raw_program_ == "defender" || raw_program_ == "guard") {
            program_ = (unit_ == U_JET) ? "air_def" : "defender";
        } else if (raw_program_ == "air_def") {
            program_ = (unit_ == U_JET) ? "air_def" : "defender";
        } else if (raw_program_ == "bomber") {
            program_ = (unit_ == U_JET) ? "bomber" : "siege";
        } else if (raw_program_ == "escort") {
            program_ = "escort";
        } else if (raw_program_ == "scout") {
            program_ = "scout";
        } else if (raw_program_ == "siege") {
            program_ = (unit_ == U_JET) ? "bomber" : "siege";
        } else if (raw_program_ == "assault") {
            if (unit_ == U_JET) program_ = "bomber";
            else if (unit_ == U_TRUCK && weapon_ >= 0 && R_.b[weapon_].damage_building <= 0) program_ = "escort";
            else program_ = "siege";
        } else {
            // default / unknown fallback
            if (!attack_) {
                program_ = (unit_ == U_JET) ? "air_def" : "defender";
            } else {
                if (unit_ == U_JET) program_ = "bomber";
                else if (unit_ == U_TRUCK && weapon_ >= 0 && R_.b[weapon_].damage_building <= 0) program_ = "escort";
                else program_ = "siege";
            }
        }
    }

    static bool read_coord_pair(const sj::Value* v, i64& ox, i64& oy, i64 cell, bool auto_units = true) {
        if (!v || !v->is_array() || v->a.size() != 2) return false;
        int64_t a = 0, b = 0;
        if (!v->a[0].as_int(a) || !v->a[1].as_int(b)) return false;
        if (auto_units && (std::abs(a) > 200 || std::abs(b) > 200)) {
            ox = a;
            oy = b;
        } else {
            ox = a * cell + cell / 2;
            oy = b * cell + cell / 2;
        }
        return true;
    }

    static bool read_cell_pair(const sj::Value* v, Cell& out, int W, int H) {
        if (!v || !v->is_array() || v->a.size() != 2) return false;
        int64_t a = 0, b = 0;
        if (!v->a[0].as_int(a) || !v->a[1].as_int(b)) return false;
        out.x = std::clamp(static_cast<int>(a), 0, W - 1);
        out.y = std::clamp(static_cast<int>(b), 0, H - 1);
        return true;
    }

    i64 p_int(const char* key, i64 def) const {
        if (!params_.is_object()) return def;
        return params_.get_int(key, def);
    }
    bool p_bool(const char* key, bool def) const {
        if (!params_.is_object()) return def;
        const auto* v = params_.find(key);
        return (v && v->is_bool()) ? v->b : def;
    }
    std::string p_str(const char* key, const std::string& def = "") const {
        if (!params_.is_object()) return def;
        return params_.get_string(key, def);
    }

    void parse_params() {
        p_ix_ = static_cast<int>(p_int("ix", -1));
        p_n_ = std::max(1, static_cast<int>(p_int("n", 1)));
        p_air_bias_ = static_cast<int>(p_int("air_bias", (weapon_ == B_AA ? 1000 : (program_ == "escort" ? 150 : 120))));
        p_unit_bias_ = static_cast<int>(p_int("unit_bias", 100));
        p_hold_angle_ = static_cast<int>(p_int("hold_angle", -1));
        p_radius_ = static_cast<int>(p_int("radius", program_ == "air_def" ? 32 : 22));
        p_standoff_ = static_cast<int>(p_int("standoff", -1));
        p_offset_ = static_cast<int>(p_int("offset", 2500));
        p_bomb_min_ = static_cast<int>(p_int("bomb_min", attack_ ? 180 : 210));
        p_bomb_hp_ = static_cast<int>(p_int("bomb_hp", 48));
        p_drop_tol_ = static_cast<int>(p_int("drop_tol", 550));
        p_sweep_ = static_cast<int>(p_int("sweep", 0));
        p_spread_ = static_cast<int>(p_int("spread", 0));
        p_go_tick_ = p_int("go_tick", 0);
        if (p_go_tick_ == 0) {
            const i64 gs = p_int("go_sec", p_int("delay_sec", 0));
            if (gs > 0) p_go_tick_ = gs * R_.tick_rate;
        }
        p_report_ = p_bool("report", true);
        p_leash_post_ = p_bool("leash_post", false);
        p_kite_ = p_bool("kite", unit_ != U_MECH);
        p_dodge_bomb_ = p_bool("dodge_bomb", true);
        p_focus_core_ = p_bool("focus_core", false);
        p_ignore_units_ = p_bool("ignore_units", false);
        p_snipe_ = p_bool("snipe", false);
        p_evade_ = p_bool("evade", true);
        p_auto_bomb_ = p_bool("auto_bomb", true);
        p_avoid_walls_ = p_bool("avoid_walls", false);
        p_keep_safe_ = p_bool("keep_safe", false);
        p_no_early_drop_ = p_bool("no_early_drop", false);
        p_prefer_ = p_str("prefer", "");
        p_follow_ = p_str("follow", "");
        p_role_ = p_str("role", program_ == "scout" ? "sweep" : "strike");

        if (!params_.is_object()) return;

        read_coord_pair(params_.find("post"), post_x_, post_y_, cell_);
        p_has_rally_ = read_coord_pair(params_.find("rally"), p_rally_x_, p_rally_y_, cell_);
        p_has_hold_ = read_coord_pair(params_.find("hold"), p_hold_x_, p_hold_y_, cell_);
        p_has_drop_ = read_coord_pair(params_.find("drop"), p_drop_x_, p_drop_y_, cell_);
        p_has_breach_ = read_cell_pair(params_.find("breach"), p_breach_, W_, H_);

        // route or via
        if (const auto* rv = params_.find("route"); rv && rv->is_array()) {
            for (const auto& item : rv->a) {
                Cell c;
                if (read_cell_pair(&item, c, W_, H_)) p_route_.push_back(c);
            }
        } else if (const auto* vv = params_.find("via")) {
            Cell c;
            if (read_cell_pair(vv, c, W_, H_)) {
                p_route_.push_back(c);
            } else if (vv->is_array()) {
                for (const auto& item : vv->a)
                    if (read_cell_pair(&item, c, W_, H_)) p_route_.push_back(c);
            }
        }

        if (const auto* tv = params_.find("targets"); tv && tv->is_array()) {
            for (const auto& item : tv->a) {
                int64_t id = -1;
                if (item.as_int(id) && id >= 0) p_targets_.push_back(static_cast<int>(id));
            }
        }
        if (const auto* tpv = params_.find("target_pts"); tpv && tpv->is_array()) {
            for (const auto& item : tpv->a) {
                Cell c;
                if (read_cell_pair(&item, c, W_, H_)) p_target_pts_.push_back(c);
            }
        }
        if (const auto* dv = params_.find("drop_ids"); dv && dv->is_array()) {
            for (const auto& item : dv->a) {
                int64_t id = -1;
                if (item.as_int(id) && id >= 0) p_drop_ids_.push_back(static_cast<int>(id));
            }
        }
        const sj::Value* ttv = params_.find("target_types");
        if (!ttv) ttv = params_.find("focus_types");
        if (ttv && ttv->is_array()) {
            for (const auto& item : ttv->a) {
                if (!item.is_string()) continue;
                const int bt = find_name(B_NAMES, B_COUNT, item.s);
                if (bt >= 0) p_target_types_.push_back(bt);
            }
        }
        if (const auto* av = params_.find("avoid"); av && av->is_array()) {
            for (const auto& item : av->a) {
                if (!item.is_array() || item.a.size() != 3) continue;
                int64_t ax = 0, ay = 0, ar = 0;
                if (item.a[0].as_int(ax) && item.a[1].as_int(ay) && item.a[2].as_int(ar) && ar > 0) {
                    AvoidZone z;
                    z.x = (std::abs(ax) > 200) ? ax : (ax * cell_ + cell_ / 2);
                    z.y = (std::abs(ay) > 200) ? ay : (ay * cell_ + cell_ / 2);
                    z.r = (ar > 100) ? ar : (ar * cell_);
                    p_avoid_.push_back(z);
                }
            }
        }
    }

    void add_avoid_to_grid(std::vector<char>& blk) const {
        for (const auto& z : p_avoid_) {
            const int x0 = std::max(0, static_cast<int>((z.x - z.r) / cell_));
            const int x1 = std::min(W_ - 1, static_cast<int>((z.x + z.r) / cell_));
            const int y0 = std::max(0, static_cast<int>((z.y - z.r) / cell_));
            const int y1 = std::min(H_ - 1, static_cast<int>((z.y + z.r) / cell_));
            for (int cy = y0; cy <= y1; ++cy) {
                for (int cx = x0; cx <= x1; ++cx) {
                    if (dist2_pt(cell_center(cx), cell_center(cy), z.x, z.y) <= z.r * z.r) {
                        blk[static_cast<size_t>(cy * W_ + cx)] = 1;
                    }
                }
            }
        }
    }

    // ---- Observation & Memory parsing -------------------------------------------

    void read_obs(const sj::Value& obs) {
        seen_.clear();
        buildings_.clear();
        projs_.clear();
        const std::string mine = attack_ ? "attack" : "defense";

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
                s.speed_limit = u.get_int("speedLimit", s.type >= 0 ? R_.u[s.type].speed : 0);
                s.enemy = u.get_string("side", "") != mine;
                if (const auto* bv = u.find("bomb"); bv && bv->is_bool()) s.bomb = bv->b;
                s.x = u.get_int("x", 0);
                s.y = u.get_int("y", 0);
                s.vx = u.get_int("vx", 0);
                s.vy = u.get_int("vy", 0);
                s.program = u.get_string("program", "");
                seen_.push_back(std::move(s));
            }
        }

        if (const sj::Value* bl = obs.find("buildings"); bl && bl->is_array()) {
            buildings_.reserve(bl->a.size());
            std::vector<int> vis_ids;
            vis_ids.reserve(bl->a.size());
            for (const sj::Value& b : bl->a) {
                SeenBuilding v;
                v.id = static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                v.hp = static_cast<int>(b.get_int("hp", 1));
                v.build_left = static_cast<int>(b.get_int("buildLeft", 0));
                v.cooldown = static_cast<int>(b.get_int("cooldown", 0));
                v.aim = static_cast<int>(b.get_int("aim", 180));
                buildings_.push_back(v);
                vis_ids.push_back(v.id);
                known_buildings_[v.id] = v;
            }
            // Prune remembered buildings that are within our current vision but no longer alive!
            const i64 vis = vision();
            for (auto it = known_buildings_.begin(); it != known_buildings_.end();) {
                const SeenBuilding& kb = it->second;
                if (rect_dist2(kb.x, kb.y, kb.size, x(), y()) <= (vis - 300) * (vis - 300)) {
                    if (std::find(vis_ids.begin(), vis_ids.end(), kb.id) == vis_ids.end()) {
                        dead_targets_[kb.id] = true;
                        it = known_buildings_.erase(it);
                        continue;
                    }
                }
                ++it;
            }
        }

        if (const sj::Value* pl = obs.find("projectiles"); pl && pl->is_array()) {
            projs_.reserve(pl->a.size());
            for (const sj::Value& p : pl->a) {
                SeenProj sp;
                sp.id = static_cast<int>(p.get_int("id", 0));
                sp.kind = p.get_string("kind", "");
                sp.enemy = p.get_string("side", "") != mine;
                if (const auto* lv = p.find("locked"); lv && lv->is_bool()) sp.locked = lv->b;
                sp.x = p.get_int("x", 0);
                sp.y = p.get_int("y", 0);
                sp.vx = p.get_int("vx", 0);
                sp.vy = p.get_int("vy", 0);
                sp.impact_tick = p.get_int("impactTick", -1);
                sp.target = static_cast<int>(p.get_int("target", -1));
                projs_.push_back(std::move(sp));
            }
        }

        read_memory(obs);
    }

    void read_memory(const sj::Value& obs) {
        def_ground_threats_.clear();
        def_air_threats_.clear();
        def_core_threat_ = {};
        mem_slot_tick_.clear();
        mem_slot_power_.clear();

        const sj::Value* mem = obs.find("memory");
        if (!mem || !mem->is_array()) return;

        for (const sj::Value& e : mem->a) {
            const int slot = static_cast<int>(e.get_int("slot", -1));
            const i64 t = e.get_int("tick", -10000);
            const std::string txt = e.get_string("text", "");
            if (slot < 0 || txt.empty()) continue;
            mem_slot_tick_[slot] = static_cast<int>(t);

            if (!attack_) {
                if (txt[0] == 'G') {
                    long long ex = 0, ey = 0, cd = INF64;
                    int cnt = 0, pwr = 0;
                    if (std::sscanf(txt.c_str(), "G %lld %lld %d %d %lld", &ex, &ey, &cnt, &pwr, &cd) >= 4) {
                        mem_slot_power_[slot] = pwr;
                        if (tick_ - t <= 120) {
                            ThreatReport r;
                            r.air = false;
                            r.x = ex;
                            r.y = ey;
                            r.count = cnt;
                            r.power = pwr;
                            r.core_dist = cd;
                            r.tick = t;
                            def_ground_threats_.push_back(r);
                        }
                    }
                } else if (txt[0] == 'A') {
                    long long ex = 0, ey = 0;
                    int cnt = 0, bombs = 0;
                    if (std::sscanf(txt.c_str(), "A %lld %lld %d %d", &ex, &ey, &cnt, &bombs) >= 3) {
                        mem_slot_power_[slot] = cnt * 10 + bombs * 15;
                        if (tick_ - t <= 90) {
                            ThreatReport r;
                            r.air = true;
                            r.x = ex;
                            r.y = ey;
                            r.count = cnt;
                            r.power = cnt * 10 + bombs * 15;
                            r.core_dist = isqrt(core_dist2(ex, ey));
                            r.tick = t;
                            def_air_threats_.push_back(r);
                        }
                    }
                } else if (txt[0] == 'C') {
                    long long ex = 0, ey = 0, cd = INF64;
                    int pwr = 0;
                    if (std::sscanf(txt.c_str(), "C %lld %lld %d %lld", &ex, &ey, &pwr, &cd) >= 4) {
                        mem_slot_power_[slot] = pwr;
                        if (tick_ - t <= 90) {
                            def_core_threat_.x = ex;
                            def_core_threat_.y = ey;
                            def_core_threat_.power = pwr;
                            def_core_threat_.core_dist = cd;
                            def_core_threat_.tick = t;
                        }
                    }
                } else if (txt[0] == 'I') {
                    int id = 0, cd = 0;
                    long long ix = 0, iy = 0;
                    if (std::sscanf(txt.c_str(), "I %d %lld %lld %d", &id, &ix, &iy, &cd) == 4) {
                        if (tick_ - t <= 30) {
                            peer_interceptors_[id] = {id, ix, iy, cd, t};
                        }
                    }
                }
            } else {
                // Attack side memory
                if (txt[0] == 'K') {
                    int kid = -1;
                    if (std::sscanf(txt.c_str(), "K %d", &kid) == 1 && kid >= 0) {
                        dead_targets_[kid] = true;
                    }
                } else if (txt[0] == 'E') {
                    int eid = 0, etype = -1, ehp = 1;
                    long long ex = 0, ey = 0;
                    if (std::sscanf(txt.c_str(), "E %d %d %lld %lld %d", &eid, &etype, &ex, &ey, &ehp) == 5) {
                        if (tick_ - t <= 90 && etype >= 0 && etype < U_COUNT) {
                            SeenUnit su;
                            su.id = eid;
                            su.type = etype;
                            su.x = ex;
                            su.y = ey;
                            su.hp = ehp;
                            su.enemy = true;
                            mem_enemy_defenders_[eid] = su;
                        }
                    }
                }
            }
        }
    }

    static int unit_threat_power(const SeenUnit& u) {
        switch (u.type) {
            case U_MECH: return 22;
            case U_TANK: return 15;
            case U_TRUCK: return (u.module == B_AUTOCANNON || u.module == B_AT) ? 16 : 12;
            case U_JET: return u.bomb ? 22 : 12;
            case U_CAR: return 5;
            default: return 8;
        }
    }

    void write_defense_memory(sj::Value& a) {
        if (!p_report_) return;
        // Interceptors register themselves every 15 ticks in slots 16..23 so peers know live interceptors
        if (weapon_ == B_INTERCEPTOR && tick_ - last_inter_reg_tick_ >= 15) {
            const int slot = 16 + ((p_ix_ >= 0 ? p_ix_ : self_id_) % 8);
            char buf[64];
            std::snprintf(buf, sizeof(buf), "I %d %lld %lld %d", self_id_,
                          static_cast<long long>(x()), static_cast<long long>(y()), cooldown());
            sj::Value rem = sj::Value::object();
            rem.set("slot", sj::Value::integer(slot));
            rem.set("text", sj::Value::str(buf));
            a.set("remember", rem);
            last_inter_reg_tick_ = tick_;
            return;
        }

        if (tick_ - last_mem_write_tick_ < 6) return;

        // Aggregate visible ground and air enemies
        i64 gx_sum = 0, gy_sum = 0, min_gd = INF64;
        int g_cnt = 0, g_pwr = 0;
        const SeenUnit* near_core_u = nullptr;
        i64 near_core_d2 = INF64;

        i64 ax_sum = 0, ay_sum = 0;
        int a_cnt = 0, a_bombs = 0;

        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0) continue;
            const i64 cd2 = core_dist2(u.x, u.y);
            if (u.type == U_JET) {
                ax_sum += u.x;
                ay_sum += u.y;
                ++a_cnt;
                if (u.bomb) ++a_bombs;
            } else {
                const int pw = unit_threat_power(u);
                gx_sum += u.x * pw;
                gy_sum += u.y * pw;
                g_pwr += pw;
                ++g_cnt;
                const i64 cd = isqrt(cd2);
                if (cd < min_gd) min_gd = cd;
                if (cd2 < near_core_d2) {
                    near_core_d2 = cd2;
                    near_core_u = &u;
                }
            }
        }

        // Priority 1: Enemy ground near core (< 14000) -> slot 24
        if (near_core_u && near_core_d2 <= 14000LL * 14000LL) {
            const int prev_t = mem_slot_tick_.count(24) ? mem_slot_tick_[24] : -10000;
            const int prev_p = mem_slot_power_.count(24) ? mem_slot_power_[24] : 0;
            if (tick_ - prev_t >= 9 || g_pwr > prev_p + 10) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "C %lld %lld %d %lld",
                              static_cast<long long>(near_core_u->x),
                              static_cast<long long>(near_core_u->y),
                              g_pwr, static_cast<long long>(isqrt(near_core_d2)));
                sj::Value rem = sj::Value::object();
                rem.set("slot", sj::Value::integer(24));
                rem.set("text", sj::Value::str(buf));
                a.set("remember", rem);
                last_mem_write_tick_ = tick_;
                return;
            }
        }

        // Priority 2: Ground threat sector slot 0..7
        if (g_cnt > 0 && g_pwr > 0) {
            const i64 cx = gx_sum / g_pwr, cy = gy_sum / g_pwr;
            const int slot = std::clamp(static_cast<int>(cy / 5000), 0, 7);
            const int prev_t = mem_slot_tick_.count(slot) ? mem_slot_tick_[slot] : -10000;
            const int prev_p = mem_slot_power_.count(slot) ? mem_slot_power_[slot] : 0;
            if (tick_ - prev_t >= 12 || g_pwr > prev_p) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "G %lld %lld %d %d %lld",
                              static_cast<long long>(cx), static_cast<long long>(cy),
                              g_cnt, g_pwr, static_cast<long long>(min_gd));
                sj::Value rem = sj::Value::object();
                rem.set("slot", sj::Value::integer(slot));
                rem.set("text", sj::Value::str(buf));
                a.set("remember", rem);
                last_mem_write_tick_ = tick_;
                return;
            }
        }

        // Priority 3: Air threat sector slot 8..15
        if (a_cnt > 0) {
            const i64 cx = ax_sum / a_cnt, cy = ay_sum / a_cnt;
            const int slot = 8 + std::clamp(static_cast<int>(cy / 5000), 0, 7);
            const int prev_t = mem_slot_tick_.count(slot) ? mem_slot_tick_[slot] : -10000;
            const int prev_p = mem_slot_power_.count(slot) ? mem_slot_power_[slot] : 0;
            const int apwr = a_cnt * 10 + a_bombs * 15;
            if (tick_ - prev_t >= 9 || apwr > prev_p) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "A %lld %lld %d %d",
                              static_cast<long long>(cx), static_cast<long long>(cy), a_cnt, a_bombs);
                sj::Value rem = sj::Value::object();
                rem.set("slot", sj::Value::integer(slot));
                rem.set("text", sj::Value::str(buf));
                a.set("remember", rem);
                last_mem_write_tick_ = tick_;
                return;
            }
        }
    }

    void write_attack_memory(sj::Value& a) {
        if (!p_report_ || tick_ - last_mem_write_tick_ < 9) return;
        // Report high-value spotted enemy defenders (gun_truck, jet, tank) into slots 0..15
        const SeenUnit* best = nullptr;
        int best_v = -1;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0) continue;
            int v = (u.type == U_TRUCK ? 30 : (u.type == U_JET ? 25 : (u.type == U_TANK ? 15 : 10)));
            if (v > best_v) {
                best_v = v;
                best = &u;
            }
        }
        if (best) {
            const int slot = best->id % 16;
            const int prev_t = mem_slot_tick_.count(slot) ? mem_slot_tick_[slot] : -10000;
            if (tick_ - prev_t >= 12) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "E %d %d %lld %lld %d",
                              best->id, best->type,
                              static_cast<long long>(best->x), static_cast<long long>(best->y), best->hp);
                sj::Value rem = sj::Value::object();
                rem.set("slot", sj::Value::integer(slot));
                rem.set("text", sj::Value::str(buf));
                a.set("remember", rem);
                last_mem_write_tick_ = tick_;
                return;
            }
        }
    }

    // ---- Ground Pathfinding & LOS -----------------------------------------------

    std::vector<int> bfs_field(int x0, int y0, int x1, int y1, const std::vector<char>& blocked,
                               bool allow_start_blocked = false) const {
        std::vector<int> d(static_cast<size_t>(W_ * H_), -1);
        std::vector<int> q;
        q.reserve(static_cast<size_t>(W_ * H_));
        for (int y = std::max(0, y0); y < std::min(H_, y1); ++y) {
            for (int x = std::max(0, x0); x < std::min(W_, x1); ++x) {
                const size_t idx = static_cast<size_t>(y * W_ + x);
                if (!allow_start_blocked && blocked[idx]) continue;
                d[idx] = 0;
                q.push_back(y * W_ + x);
            }
        }
        for (size_t k = 0; k < q.size(); ++k) {
            const int c = q[k], cx = c % W_, cy = c / W_;
            const int cd = d[static_cast<size_t>(c)];
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    const size_t ni = static_cast<size_t>(ny * W_ + nx);
                    if (d[ni] >= 0 || blocked[ni]) continue;
                    if (dx && dy &&
                        (blocked[static_cast<size_t>(cy * W_ + nx)] || blocked[static_cast<size_t>(ny * W_ + cx)]))
                        continue;
                    d[ni] = cd + 1;
                    q.push_back(static_cast<int>(ni));
                }
            }
        }
        return d;
    }

    int building_at_cell(int cx, int cy) const {
        for (const SeenBuilding& b : buildings_) {
            if (cx >= b.x && cx < b.x + b.size && cy >= b.y && cy < b.y + b.size) return b.id;
        }
        return -1;
    }

    std::vector<char> build_obstacle_grid(bool include_known_buildings, bool include_avoid) const {
        std::vector<char> blk = rocks_;
        if (include_known_buildings) {
            for (const auto& kv : known_buildings_) {
                const SeenBuilding& b = kv.second;
                for (int yy = b.y; yy < b.y + b.size; ++yy)
                    for (int xx = b.x; xx < b.x + b.size; ++xx)
                        if (xx >= 0 && yy >= 0 && xx < W_ && yy < H_)
                            blk[static_cast<size_t>(yy * W_ + xx)] = 1;
            }
        }
        if (include_avoid) add_avoid_to_grid(blk);
        return blk;
    }

    size_t known_buildings_hash() const {
        size_t h = known_buildings_.size() * 1315423911ULL;
        for (const auto& kv : known_buildings_) {
            h ^= static_cast<size_t>(kv.first * 2654435761ULL);
        }
        return h;
    }

    const std::vector<int>& get_cached_field(int tx, int ty, const std::vector<char>& blk) {
        const size_t bh = known_buildings_hash();
        const bool same_target = std::abs(tx - cached_tx_) <= 1 && std::abs(ty - cached_ty_) <= 1;
        if (cached_field_.empty() || !same_target || (bh != cached_b_hash_ && tick_ - cached_field_tick_ >= 6) ||
            tick_ - cached_field_tick_ >= 30) {
            cached_tx_ = tx;
            cached_ty_ = ty;
            cached_b_hash_ = bh;
            cached_field_tick_ = tick_;
            cached_field_ = bfs_field(tx, ty, tx + 1, ty + 1, blk, true);
        }
        return cached_field_;
    }

    void step_along_field(const std::vector<int>& f, const std::vector<char>& blocked,
                          i64& mx, i64& my, int& blocker, bool melee = false) const {
        int cx = std::clamp(static_cast<int>(x() / cell_), 0, W_ - 1);
        int cy = std::clamp(static_cast<int>(y() / cell_), 0, H_ - 1);
        mx = x();
        my = y();
        blocker = -1;
        for (int s = 0; s < 3; ++s) {
            int cur = f[static_cast<size_t>(cy * W_ + cx)];
            int best = (cur < 0) ? INT_MAX : cur;
            int bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    if (dx && dy &&
                        (blocked[static_cast<size_t>(cy * W_ + nx)] || blocked[static_cast<size_t>(ny * W_ + cx)]))
                        continue;
                    const int v = f[static_cast<size_t>(ny * W_ + nx)];
                    if (v >= 0 && (v < best || (melee && bx >= 0 && v == best && (!dx || !dy)))) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            }
            if (bx < 0) break;
            int b = building_at_cell(bx, by);
            if (melee && bx != cx && by != cy) {
                const int h = building_at_cell(bx, cy), v = building_at_cell(cx, by);
                if (h >= 0 || v >= 0) b = (h >= 0) ? h : v;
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

    bool rock_at_unit(i64 px, i64 py) const {
        if (px < 0 || py < 0) return false;
        const int gx = static_cast<int>(px / cell_), gy = static_cast<int>(py / cell_);
        if (gx >= W_ || gy >= H_) return false;
        return rocks_[static_cast<size_t>(gy * W_ + gx)] != 0;
    }

    // Exact ground shot ray check: returns false if a rock blocks the shot before reaching (tx, ty).
    // If check_buildings is true (for attack-side), returns the first building hit (or -1 if none).
    bool shot_clear(i64 sx, i64 sy, i64 tx, i64 ty, bool check_buildings, int ignore_building_id,
                    int* hit_building = nullptr) const {
        if (hit_building) *hit_building = -1;
        const i64 dx = tx - sx, dy = ty - sy;
        const i64 d = isqrt(dx * dx + dy * dy);
        if (d <= 0) return true;
        const i64 steps = std::max<i64>(1, (d + 249) / 250);
        const i64 pr2 = R_.proj_radius * R_.proj_radius;
        for (i64 k = 1; k <= steps; ++k) {
            const i64 px = sx + dx * k / steps;
            const i64 py = sy + dy * k / steps;
            if (check_buildings) {
                for (const SeenBuilding& b : buildings_) {
                    if (rect_dist2(b.x, b.y, b.size, px, py) < pr2) {
                        if (b.id == ignore_building_id) return true;
                        if (hit_building) *hit_building = b.id;
                        return false;
                    }
                }
            }
            if (rock_at_unit(px, py)) return false;
        }
        return true;
    }

    // Exact mirror of Engine::hammer_blocked using visible buildings + static rocks
    bool is_hammer_blocked(i64 ux, i64 uy, i64 tx, i64 ty) const {
        const i64 dx = tx - ux, dy = ty - uy;
        auto crosses = [this](i64 a, i64 da, i64 b, i64 db, i64 lo_a, i64 lo_b) {
            const i64 span = std::abs(da);
            const i64 step = da > 0 ? lo_a - a : a - (lo_a + cell_);
            if (step < 0 || step >= span) return false;
            const i64 offset = (b - lo_b) * span + db * step;
            return offset >= 0 && offset <= cell_ * span;
        };
        const int x0 = std::max(0, static_cast<int>((std::min(ux, tx) - 1) / cell_));
        const int y0 = std::max(0, static_cast<int>((std::min(uy, ty) - 1) / cell_));
        const int x1 = std::min(W_ - 1, static_cast<int>(std::max(ux, tx) / cell_));
        const int y1 = std::min(H_ - 1, static_cast<int>(std::max(uy, ty) / cell_));
        for (int gy = y0; gy <= y1; ++gy) {
            for (int gx = x0; gx <= x1; ++gx) {
                if (!rocks_[static_cast<size_t>(gy * W_ + gx)] && building_at_cell(gx, gy) < 0) continue;
                if (crosses(ux, dx, uy, dy, gx * cell_, gy * cell_) ||
                    crosses(uy, dy, ux, dx, gy * cell_, gx * cell_))
                    return true;
            }
        }
        return false;
    }

    // Check if a ground circle at (cx, cy) is blocked by map edge, rock, or visible building
    bool ground_circle_blocked(i64 cx, i64 cy, i64 r) const {
        if (cx - r < 0 || cy - r < 0 || cx + r > W_ * cell_ || cy + r > H_ * cell_) return true;
        const int gx0 = std::max(0, static_cast<int>((cx - r) / cell_));
        const int gx1 = std::min(W_ - 1, static_cast<int>((cx + r) / cell_));
        const int gy0 = std::max(0, static_cast<int>((cy - r) / cell_));
        const int gy1 = std::min(H_ - 1, static_cast<int>((cy + r) / cell_));
        for (int gy = gy0; gy <= gy1; ++gy) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                if (!rocks_[static_cast<size_t>(gy * W_ + gx)] && building_at_cell(gx, gy) < 0) continue;
                const i64 x0 = gx * cell_, x1 = x0 + cell_, y0 = gy * cell_, y1 = y0 + cell_;
                const i64 px = std::clamp(cx, x0, x1), py = std::clamp(cy, y0, y1);
                if (dist2_pt(cx, cy, px, py) < r * r) return true;
            }
        }
        return false;
    }

    // Predict ground unit position after `ticks` ticks of moving toward (mx, my)
    void predict_self_ground(int ticks, i64& ox, i64& oy) const {
        ox = x();
        oy = y();
        if (turret_ || ticks <= 0) return;
        i64 cvx = vx(), cvy = vy();
        const i64 lim = speed_limit();
        const i64 acc = R_.u[unit_].accel;
        const i64 rad = R_.u[unit_].radius;
        for (int t = 0; t < ticks; ++t) {
            i64 dvx = 0, dvy = 0;
            if (has_planned_move_) {
                const i64 dx = plan_mx_ - ox, dy = plan_my_ - oy;
                const i64 d = isqrt(dx * dx + dy * dy);
                if (d > R_.arrive_dist) {
                    const i64 sp = std::min(lim, d);
                    dvx = dx * sp / d;
                    dvy = dy * sp / d;
                }
            }
            i64 ex = dvx - cvx, ey = dvy - cvy;
            const i64 e = isqrt(ex * ex + ey * ey);
            if (e > acc) {
                ex = ex * acc / e;
                ey = ey * acc / e;
            }
            cvx += ex;
            cvy += ey;
            const i64 s2 = cvx * cvx + cvy * cvy;
            const i64 s = isqrt(s2);
            if (unit_ == U_TRUCK && s2 > lim * lim) exact_aim_vector(cvx, cvy, lim, cvx, cvy);
            else if (s > lim) {
                cvx = cvx * lim / s;
                cvy = cvy * lim / s;
            }
            if (cvx != 0 && !ground_circle_blocked(ox + cvx, oy, rad)) ox += cvx;
            else cvx = 0;
            if (cvy != 0 && !ground_circle_blocked(ox, oy + cvy, rad)) oy += cvy;
            else cvy = 0;
        }
    }

    // Predict jet position and velocity after `ticks` ticks using exact Engine::step_air_velocity
    void predict_self_air(int ticks, i64 mx, i64 my, i64 thr, bool drop_now,
                          i64& ox, i64& oy, i64& ovx, i64& ovy) const {
        ox = x();
        oy = y();
        ovx = vx();
        ovy = vy();
        if (ovx == 0 && ovy == 0) ovx = attack_ ? R_.u[U_JET].min_speed : -R_.u[U_JET].min_speed;
        const i64 lim = (has_bomb() && !drop_now) ? R_.u[U_JET].bomb.loaded_speed : R_.u[U_JET].speed;
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;
        for (int t = 0; t < ticks; ++t) {
            const i64 dx = mx - ox, dy = my - oy;
            Engine::step_air_velocity(ovx, ovy, dx, dy, thr, lim, R_.u[U_JET]);
            ox = std::clamp(ox + ovx, minx, maxx);
            oy = std::clamp(oy + ovy, miny, maxy);
        }
    }

    // ---- Peak-Safe Air Navigation (Exact LUT + Exact Step Rollout) --------------

    i64 exact_peak_dist(i64 px, i64 py) const {
        if (!has_peaks_) return 100000;
        i64 best2 = INF64;
        for (const Rect& p : R_.map.peaks) {
            const i64 dx = px - std::clamp<i64>(px, p.x0 * cell_, p.x1 * cell_);
            const i64 dy = py - std::clamp<i64>(py, p.y0 * cell_, p.y1 * cell_);
            const i64 d2 = dx * dx + dy * dy;
            if (d2 < best2) best2 = d2;
        }
        return isqrt(best2);
    }

    bool hits_peak_exact(i64 px, i64 py, i64 margin = 0) const {
        if (!has_peaks_) return false;
        const i64 r = R_.u[U_JET].radius + margin;
        // Fast LUT reject when far from any peak
        const int lx = static_cast<int>((px - lut_ox_) / LUT_STEP);
        const int ly = static_cast<int>((py - lut_oy_) / LUT_STEP);
        if (lx >= 0 && ly >= 0 && lx < lut_w_ && ly < lut_h_) {
            const i64 approx = peak_lut_[static_cast<size_t>(ly * lut_w_ + lx)];
            if (approx > r + LUT_STEP) return false;
        }
        const i64 r2 = r * r;
        for (const Rect& p : R_.map.peaks) {
            const i64 dx = px - std::clamp<i64>(px, p.x0 * cell_, p.x1 * cell_);
            const i64 dy = py - std::clamp<i64>(py, p.y0 * cell_, p.y1 * cell_);
            if (dx * dx + dy * dy < r2) return true;
        }
        return false;
    }

    i64 fast_peak_dist(i64 px, i64 py) const {
        if (!has_peaks_) return 30000;
        const int lx = std::clamp(static_cast<int>((px - lut_ox_) / LUT_STEP), 0, lut_w_ - 1);
        const int ly = std::clamp(static_cast<int>((py - lut_oy_) / LUT_STEP), 0, lut_h_ - 1);
        return peak_lut_[static_cast<size_t>(ly * lut_w_ + lx)];
    }

    void init_air_tables() {
        has_peaks_ = !R_.map.peaks.empty();
        if (!has_peaks_) return;
        lut_ox_ = -R_.air_margin;
        lut_oy_ = -R_.air_margin;
        lut_w_ = static_cast<int>((W_ * cell_ + 2 * R_.air_margin) / LUT_STEP) + 2;
        lut_h_ = static_cast<int>((H_ * cell_ + 2 * R_.air_margin) / LUT_STEP) + 2;
        peak_lut_.assign(static_cast<size_t>(lut_w_ * lut_h_), 4000);
        // Only rasterize a 4000-unit halo around each peak rect (> max turn radius 3125 + 400 = 3525!)
        constexpr i64 HALO = 4000;
        for (const Rect& p : R_.map.peaks) {
            const i64 rx0 = p.x0 * cell_, rx1 = p.x1 * cell_;
            const i64 ry0 = p.y0 * cell_, ry1 = p.y1 * cell_;
            const int lx0 = std::max(0, static_cast<int>((rx0 - HALO - lut_ox_) / LUT_STEP));
            const int lx1 = std::min(lut_w_ - 1, static_cast<int>((rx1 + HALO - lut_ox_) / LUT_STEP));
            const int ly0 = std::max(0, static_cast<int>((ry0 - HALO - lut_oy_) / LUT_STEP));
            const int ly1 = std::min(lut_h_ - 1, static_cast<int>((ry1 + HALO - lut_oy_) / LUT_STEP));
            for (int ly = ly0; ly <= ly1; ++ly) {
                const i64 py = lut_oy_ + ly * LUT_STEP + LUT_STEP / 2;
                const i64 dy = py - std::clamp(py, ry0, ry1);
                for (int lx = lx0; lx <= lx1; ++lx) {
                    const i64 px = lut_ox_ + lx * LUT_STEP + LUT_STEP / 2;
                    const i64 dx = px - std::clamp(px, rx0, rx1);
                    const i64 d = std::min<i64>(4000, isqrt(dx * dx + dy * dy));
                    int16_t& cur = peak_lut_[static_cast<size_t>(ly * lut_w_ + lx)];
                    if (d < cur) cur = static_cast<int16_t>(d);
                }
            }
        }
        air_peak_dist_.assign(static_cast<size_t>(W_ * H_), 4000);
        air_blocked_.assign(static_cast<size_t>(W_ * H_), 0);
        for (int cy = 0; cy < H_; ++cy) {
            for (int cx = 0; cx < W_; ++cx) {
                const i64 d = fast_peak_dist(cell_center(cx), cell_center(cy));
                air_peak_dist_[static_cast<size_t>(cy * W_ + cx)] = static_cast<int>(d);
                if (d < 850) air_blocked_[static_cast<size_t>(cy * W_ + cx)] = 1;
            }
        }
    }

    // Weighted Dijkstra on cell grid for peak-safe air routing (cached aggressively for low CPU!)
    void update_air_field(int tx, int ty) {
        tx = std::clamp(tx, 0, W_ - 1);
        ty = std::clamp(ty, 0, H_ - 1);
        if (!air_field_.empty() && std::abs(tx - air_tx_) <= 3 && std::abs(ty - air_ty_) <= 3) return;
        if (!air_field_.empty() && tick_ - air_field_tick_ < 15 && std::abs(tx - air_tx_) <= 6 &&
            std::abs(ty - air_ty_) <= 6)
            return;
        air_tx_ = tx;
        air_ty_ = ty;
        air_field_tick_ = tick_;

        // Precompute cell extra costs (near peaks + avoid zones)
        std::vector<int> cost(static_cast<size_t>(W_ * H_), 10);
        for (int cy = 0; cy < H_; ++cy) {
            for (int cx = 0; cx < W_; ++cx) {
                const size_t idx = static_cast<size_t>(cy * W_ + cx);
                if (has_peaks_) {
                    const int pd = air_peak_dist_[idx];
                    if (pd < 850) cost[idx] = -1;  // blocked
                    else if (pd < 1500) cost[idx] += 35;
                    else if (pd < 2300) cost[idx] += 10;
                }
                if (cost[idx] > 0 && !p_avoid_.empty()) {
                    const i64 px = cell_center(cx), py = cell_center(cy);
                    for (const auto& z : p_avoid_) {
                        if (dist2_pt(px, py, z.x, z.y) <= z.r * z.r) cost[idx] += 60;
                    }
                }
            }
        }

        // Fast bucket / simple Dijkstra (2560 cells -> <0.08ms)
        air_field_.assign(static_cast<size_t>(W_ * H_), INT_MAX);
        // If goal cell is blocked by peak, seed nearest non-blocked cell
        int sx = tx, sy = ty;
        if (cost[static_cast<size_t>(sy * W_ + sx)] < 0) {
            int bestd = INT_MAX;
            for (int cy = 0; cy < H_; ++cy)
                for (int cx = 0; cx < W_; ++cx)
                    if (cost[static_cast<size_t>(cy * W_ + cx)] > 0) {
                        const int dd = (cx - tx) * (cx - tx) + (cy - ty) * (cy - ty);
                        if (dd < bestd) {
                            bestd = dd;
                            sx = cx;
                            sy = cy;
                        }
                    }
        }
        // Simple min-heap via vector
        struct Node {
            int d, c;
            bool operator>(const Node& o) const { return d > o.d; }
        };
        std::vector<Node> pq;
        pq.reserve(static_cast<size_t>(W_ * H_));
        air_field_[static_cast<size_t>(sy * W_ + sx)] = 0;
        pq.push_back({0, sy * W_ + sx});
        auto push = [&](Node nd) {
            pq.push_back(nd);
            std::push_heap(pq.begin(), pq.end(), std::greater<Node>());
        };
        while (!pq.empty()) {
            std::pop_heap(pq.begin(), pq.end(), std::greater<Node>());
            const Node cur = pq.back();
            pq.pop_back();
            if (cur.d != air_field_[static_cast<size_t>(cur.c)]) continue;
            const int cx = cur.c % W_, cy = cur.c / W_;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    const size_t ni = static_cast<size_t>(ny * W_ + nx);
                    if (cost[ni] < 0) continue;
                    if (dx && dy &&
                        (cost[static_cast<size_t>(cy * W_ + nx)] < 0 || cost[static_cast<size_t>(ny * W_ + cx)] < 0))
                        continue;
                    const int step_cost = (dx && dy) ? (cost[ni] * 14 / 10) : cost[ni];
                    const int nd = cur.d + step_cost;
                    if (nd < air_field_[ni]) {
                        air_field_[ni] = nd;
                        push({nd, static_cast<int>(ni)});
                    }
                }
            }
        }
    }

    // Returns a lookahead waypoint along air_field_ from current jet position
    Point air_waypoint_toward(i64 gx, i64 gy) {
        if (!has_peaks_ && p_avoid_.empty()) return {gx, gy};
        const int tx = std::clamp(static_cast<int>(gx / cell_), 0, W_ - 1);
        const int ty = std::clamp(static_cast<int>(gy / cell_), 0, H_ - 1);
        update_air_field(tx, ty);
        int cx = std::clamp(static_cast<int>(x() / cell_), 0, W_ - 1);
        int cy = std::clamp(static_cast<int>(y() / cell_), 0, H_ - 1);
        // If we're very close to goal and straight line is peak-free, go direct
        if (dist2_pt(x(), y(), gx, gy) <= 4500LL * 4500LL) {
            bool clear = true;
            for (int k = 1; k <= 10; ++k) {
                const i64 px = x() + (gx - x()) * k / 10;
                const i64 py = y() + (gy - y()) * k / 10;
                if (hits_peak_exact(px, py, 200)) {
                    clear = false;
                    break;
                }
            }
            if (clear) return {gx, gy};
        }
        // Walk up to 5 steps down air_field_
        for (int s = 0; s < 5; ++s) {
            int best = air_field_[static_cast<size_t>(cy * W_ + cx)];
            int bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    const int v = air_field_[static_cast<size_t>(ny * W_ + nx)];
                    if (v < best) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            }
            if (bx < 0) break;
            cx = bx;
            cy = by;
            if (cx == tx && cy == ty) return {gx, gy};
        }
        return {cell_center(cx), cell_center(cy)};
    }

    // Check if from state (px, py, pvx, pvy) there exists a peak-safe escape maneuver for `escape_ticks` ticks
    bool can_escape_peaks(i64 px, i64 py, i64 pvx, i64 pvy, i64 lim, int escape_ticks) const {
        if (!has_peaks_) return true;
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;
        const i64 min_sp = R_.u[U_JET].min_speed;
        // Try 3 escape policies: hard-left@150, hard-right@150, straight@150
        for (int mode = 0; mode < 3; ++mode) {
            i64 sx = px, sy = py, svx = pvx, svy = pvy;
            bool ok = true;
            for (int t = 0; t < escape_ticks; ++t) {
                i64 dx = svx, dy = svy;
                if (mode == 0) {
                    dx = -svy;
                    dy = svx;
                } else if (mode == 1) {
                    dx = svy;
                    dy = -svx;
                }
                Engine::step_air_velocity(svx, svy, dx, dy, min_sp, lim, R_.u[U_JET]);
                sx = std::clamp(sx + svx, minx, maxx);
                sy = std::clamp(sy + svy, miny, maxy);
                if (hits_peak_exact(sx, sy, 30)) {
                    ok = false;
                    break;
                }
                const i64 cur_sp2 = svx * svx + svy * svy;
                const i64 safe_clear = (cur_sp2 <= 165LL * 165LL) ? 2100 : 3800;
                if (t >= 4 && fast_peak_dist(sx, sy) >= safe_clear) return true;  // provably beyond turning radius!
            }
            if (ok) return true;
        }
        return false;
    }

    // Safe jet flight controller: chooses (move, throttle) using exact physics rollout.
    // Guarantees zero peak crashes while maximizing progress toward (gx, gy), optionally aligning rocket cone to (aim_x, aim_y).
    void fly_safe(sj::Value& a, i64 gx, i64 gy, bool drop_now, bool want_fast,
                  bool has_aim_pref = false, i64 aim_x = 0, i64 aim_y = 0) {
        const auto& jr = R_.u[U_JET];
        const i64 lim = (has_bomb() && !drop_now) ? jr.bomb.loaded_speed : jr.speed;
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;

        const Point wp = air_waypoint_toward(gx, gy);
        const i64 ux = x(), uy = y();
        i64 uvx = vx(), uvy = vy();
        if (uvx == 0 && uvy == 0) uvx = attack_ ? jr.min_speed : -jr.min_speed;

        // If no peaks on map (e.g. outpost), fast analytical throttle & steering!
        if (!has_peaks_) {
            const bool aligned = in_fire_cone(uvx, uvy, wp.x - ux, wp.y - uy, jr.fire_cone_deg);
            i64 thr = (want_fast && aligned) ? jr.speed : jr.min_speed;
            // Slow down when very close to exact drop point to make sharp turn onto it
            if (p_has_drop_ && has_bomb() && !drop_now && dist2_pt(ux, uy, p_drop_x_, p_drop_y_) < 2500LL * 2500LL) {
                thr = aligned ? jr.bomb.loaded_speed : jr.min_speed;
            }
            plan_mx_ = std::clamp(wp.x, minx, maxx);
            plan_my_ = std::clamp(wp.y, miny, maxy);
            plan_throttle_ = thr;
            has_planned_move_ = true;
            a.set("move", sj::ints({plan_mx_, plan_my_}));
            a.set("throttle", sj::Value::integer(thr));
            return;
        }

        // Fast path on peak-bearing maps ONLY when strictly beyond max turning radius (3800 at 250, or 2200 at 150)!
        const i64 cur_pd = fast_peak_dist(ux, uy);
        const i64 cur_sp2 = uvx * uvx + uvy * uvy;
        if (cur_pd >= 3800) {
            const bool aligned = in_fire_cone(uvx, uvy, wp.x - ux, wp.y - uy, jr.fire_cone_deg);
            const i64 thr = (want_fast && aligned) ? jr.speed : jr.min_speed;
            i64 sx = ux, sy = uy, svx = uvx, svy = uvy;
            bool ok = true;
            for (int t = 0; t < R_.decision_ticks; ++t) {
                Engine::step_air_velocity(svx, svy, wp.x - sx, wp.y - sy, thr, lim, jr);
                sx = std::clamp(sx + svx, minx, maxx);
                sy = std::clamp(sy + svy, miny, maxy);
                if (hits_peak_exact(sx, sy, 40)) {
                    ok = false;
                    break;
                }
            }
            if (ok && (fast_peak_dist(sx, sy) >= 3800 || can_escape_peaks(sx, sy, svx, svy, lim, 18))) {
                plan_mx_ = std::clamp(wp.x, minx, maxx);
                plan_my_ = std::clamp(wp.y, miny, maxy);
                plan_throttle_ = thr;
                has_planned_move_ = true;
                a.set("move", sj::ints({plan_mx_, plan_my_}));
                a.set("throttle", sj::Value::integer(thr));
                return;
            }
        }
        // Suppress fast candidates when close to peaks so jet slows down BEFORE entering high-speed turn zone!
        const bool allow_fast = want_fast && (cur_pd >= 3200 || cur_sp2 <= 165LL * 165LL);

        // Near peaks: evaluate compact high-coverage candidate set with exact 3-tick + 18-tick escape rollout!
        const int cur_ang = best_angle(uvx, uvy);
        struct Cand {
            i64 mx, my, thr;
        };
        std::vector<Cand> cands;
        cands.reserve(14);
        cands.push_back({wp.x, wp.y, jr.min_speed});
        if (allow_fast) cands.push_back({wp.x, wp.y, jr.speed});
        static constexpr int OFFSETS[] = {0, 30, -30, 60, -60, 95, -95, 140, -140};
        for (int off : OFFSETS) {
            const int ang = (cur_ang + off + 360) % 360;
            const i64 mx = std::clamp(ux + cos_deg(ang), minx, maxx);
            const i64 my = std::clamp(uy + sin_deg(ang), miny, maxy);
            cands.push_back({mx, my, jr.min_speed});
            if (allow_fast && off == 0) cands.push_back({mx, my, jr.speed});
        }

        i64 best_score = -INF64;
        Cand best_cand = cands[0];
        bool found_safe = false;

        for (const Cand& c : cands) {
            i64 sx = ux, sy = uy, svx = uvx, svy = uvy;
            bool crashed = false;
            i64 min_pd = 4000;
            for (int t = 0; t < R_.decision_ticks; ++t) {
                Engine::step_air_velocity(svx, svy, c.mx - sx, c.my - sy, c.thr, lim, jr);
                sx = std::clamp(sx + svx, minx, maxx);
                sy = std::clamp(sy + svy, miny, maxy);
                if (hits_peak_exact(sx, sy, 20)) {
                    crashed = true;
                    break;
                }
                const i64 pd = fast_peak_dist(sx, sy);
                if (pd < min_pd) min_pd = pd;
            }
            if (crashed) continue;

            const i64 end_sp2 = svx * svx + svy * svy;
            const i64 safe_clear = (end_sp2 <= 165LL * 165LL) ? 2100 : 3800;
            const int esc_ticks = (end_sp2 <= 165LL * 165LL) ? 14 : 18;
            const bool safe = (min_pd >= safe_clear) || can_escape_peaks(sx, sy, svx, svy, lim, esc_ticks);
            if (found_safe && !safe) continue;

            // Score candidate: distance to waypoint + air field value + clearance + cone alignment
            i64 score = 0;
            if (!safe) score -= 50000000LL;
            const i64 d_wp = dist_pt(sx, sy, wp.x, wp.y);
            score -= d_wp * 12;

            // Air field progress
            const int fcx = std::clamp(static_cast<int>(sx / cell_), 0, W_ - 1);
            const int fcy = std::clamp(static_cast<int>(sy / cell_), 0, H_ - 1);
            if (!air_field_.empty()) {
                const int fv = air_field_[static_cast<size_t>(fcy * W_ + fcx)];
                if (fv < INT_MAX / 2) score -= static_cast<i64>(fv) * 80;
                else score -= 500000;
            }

            // Reward alignment of velocity with waypoint
            const i64 wdx = wp.x - sx, wdy = wp.y - sy;
            const i64 wd = std::max<i64>(1, isqrt(wdx * wdx + wdy * wdy));
            const i64 sp = std::max<i64>(1, isqrt(svx * svx + svy * svy));
            const i64 align = (svx * wdx + svy * wdy) * 1000 / (sp * wd);  // -1000..1000
            score += align * 6;

            // Peak clearance cushion
            if (min_pd < 900) score -= (900 - min_pd) * 80;
            else if (min_pd < 1500) score -= (1500 - min_pd) * 10;

            // Prefer staying inside map unless needed
            if (sx < 0 || sx > W_ * cell_ || sy < 0 || sy > H_ * cell_) score -= 12000;

            // Speed bonus when aligned and safe far from peaks
            if (want_fast && min_pd >= 1800) score += sp * 10;

            // Fire cone alignment bonus if ready to shoot
            if (has_aim_pref && in_fire_cone(svx, svy, aim_x - sx, aim_y - sy, jr.fire_cone_deg)) {
                score += 18000;
            }

            if ((!found_safe && safe) || score > best_score) {
                if (safe) found_safe = true;
                best_score = score;
                best_cand = c;
            }
        }

        plan_mx_ = std::clamp(best_cand.mx, minx, maxx);
        plan_my_ = std::clamp(best_cand.my, miny, maxy);
        plan_throttle_ = best_cand.thr;
        has_planned_move_ = true;
        a.set("move", sj::ints({plan_mx_, plan_my_}));
        a.set("throttle", sj::Value::integer(best_cand.thr));
    }

    // ---- Bomb Dodging (for ground units) ----------------------------------------

    bool find_bomb_dodge(i64& out_x, i64& out_y) const {
        if (!p_dodge_bomb_ || turret_ || unit_ == U_JET) return false;
        const i64 splash = R_.u[U_JET].bomb.splash;
        const i64 danger_r = splash + 250;
        i64 rx = 0, ry = 0;
        bool danger = false;
        for (const SeenProj& p : projs_) {
            if (!p.enemy || p.kind != "bomb" || p.locked) continue;
            const i64 dx = x() - p.x, dy = y() - p.y;
            const i64 d2 = dx * dx + dy * dy;
            if (d2 > danger_r * danger_r) continue;
            const i64 d = std::max<i64>(1, isqrt(d2));
            // Check if we can plausibly escape before impactTick
            const i64 ticks_left = std::max<i64>(1, p.impact_tick - tick_);
            const i64 max_travel = ticks_left * speed_limit() + 200;
            if (splash - d > max_travel) continue;  // dead center and no time, keep fighting!
            danger = true;
            if (d < 50) {
                rx += attack_ ? -1000 : 1000;
            } else {
                rx += dx * 2000 / d;
                ry += dy * 2000 / d;
            }
        }
        // Also dodge incoming enemy rockets for fragile gun_trucks!
        if (!danger && unit_ == U_TRUCK) {
            const i64 rspl = R_.u[U_JET].splash + 200;
            for (const SeenProj& p : projs_) {
                if (!p.enemy || p.kind != "rocket" || p.locked) continue;
                const i64 rvx = p.vx, rvy = p.vy;
                const i64 v2 = rvx * rvx + rvy * rvy;
                if (v2 == 0) continue;
                const i64 dx = x() - p.x, dy = y() - p.y;
                const i64 dot = dx * rvx + dy * rvy;
                if (dot <= 0) continue;  // already passed or flying away
                // Closest point on rocket ray to our truck
                const i64 t_num = std::min<i64>(dot, v2 * 12);
                const i64 cx = p.x + rvx * t_num / v2;
                const i64 cy = p.y + rvy * t_num / v2;
                if (dist2_pt(x(), y(), cx, cy) <= rspl * rspl) {
                    // Sidestep perpendicular to rocket velocity!
                    const i64 cross = rvx * dy - rvy * dx;
                    const i64 sgn = (cross >= 0) ? 1 : -1;
                    const i64 vlen = std::max<i64>(1, isqrt(v2));
                    rx += (-rvy * sgn) * 1800 / vlen;
                    ry += (rvx * sgn) * 1800 / vlen;
                    danger = true;
                }
            }
        }
        if (!danger) return false;
        const i64 len = std::max<i64>(1, isqrt(rx * rx + ry * ry));
        out_x = std::clamp(x() + rx * 2000 / len, static_cast<i64>(500), W_ * cell_ - 500);
        out_y = std::clamp(y() + ry * 2000 / len, static_cast<i64>(500), H_ * cell_ - 500);
        return true;
    }

    // ---- Coordinated Interceptor Targeting --------------------------------------

    void run_interceptor(sj::Value& a) const {
        const int cd = cooldown();
        if (cd > R_.decision_ticks) return;
        const i64 rng = range();
        const i64 spd = shot_speed();
        const int wait = std::clamp(cd - 1, 0, R_.decision_ticks - 1);

        i64 sx = x(), sy = y();
        if (!turret_) predict_self_ground(wait + 1, sx, sy);

        // Count nearby loaded enemy bombers: if bombers are about to drop 120/150-dmg bombs,
        // reserve interceptors for bombs rather than wasting 24-tick cooldown on 45-dmg rockets!
        int nearby_bombers = 0;
        for (const SeenUnit& u : seen_) {
            if (u.enemy && u.type == U_JET && u.bomb && dist2_pt(sx, sy, u.x, u.y) <= 7400LL * 7400LL) {
                ++nearby_bombers;
            }
        }
        const bool hold_for_bombs = (nearby_bombers > 0) && !(p_n_ >= 3 && p_ix_ == 0);

        struct CandThreat {
            int local_id;
            i64 priority;
            i64 x, y, vx, vy, impact;
            bool is_bomb;
        };
        std::vector<CandThreat> cands;
        bool has_any_bomb = false;
        for (const SeenProj& p : projs_) {
            if (!p.enemy || p.locked) continue;
            if (p.kind != "bomb" && p.kind != "rocket" && p.kind != "missile") continue;
            const bool is_bomb = (p.kind == "bomb");
            // Check earliest tick k in [wait, decision_ticks - 1] when projectile is in range!
            int fire_k = -1;
            i64 fx = p.x, fy = p.y, fd2 = INF64;
            for (int k = wait; k < R_.decision_ticks; ++k) {
                i64 msx = sx, msy = sy;
                if (!turret_ && k != wait) predict_self_ground(k + 1, msx, msy);
                const i64 px = p.x + p.vx * k;
                const i64 py = p.y + p.vy * k;
                const i64 d2 = dist2_pt(msx, msy, px, py);
                if (d2 <= rng * rng) {
                    fire_k = k;
                    fx = px;
                    fy = py;
                    fd2 = d2;
                    break;
                }
            }
            if (fire_k < 0) continue;
            const i64 flight = (fd2 <= 1) ? 1 : (1 + isqrt(fd2 - 1) / spd);
            if (is_bomb) {
                if (tick_ + fire_k + flight > p.impact_tick) continue;
                has_any_bomb = true;
            } else if (p.kind == "rocket") {
                if (hold_for_bombs) continue;
                // Skip rockets flying away from core & far from us
                if (!attack_) {
                    const i64 dot_core = (core_cx_ - fx) * p.vx + (core_cy_ - fy) * p.vy;
                    if (dot_core < 0 && fd2 > 3800LL * 3800LL) continue;
                }
            }
            // Compute observer-independent canonical priority!
            i64 prio = 0;
            if (is_bomb) {
                prio = 10000000LL - p.impact_tick * 1000;
                const i64 cd_core = isqrt(core_dist2(p.x, p.y));
                prio += std::max<i64>(0, 15000 - cd_core);
            } else if (p.kind == "rocket") {
                prio = 5000000LL - isqrt(core_dist2(fx, fy));
            } else {
                prio = 3000000LL - isqrt(core_dist2(fx, fy));
            }
            cands.push_back({p.id, prio, p.x, p.y, p.vx, p.vy, p.impact_tick, is_bomb});
        }
        if (cands.empty()) return;
        // If any bomb is present, drop non-bombs so no interceptor wastes a shot on a rocket while bombs fall!
        if (has_any_bomb) {
            cands.erase(std::remove_if(cands.begin(), cands.end(), [](const CandThreat& c) { return !c.is_bomb; }),
                        cands.end());
        }

        // Canonical observer-independent sort!
        std::sort(cands.begin(), cands.end(), [](const CandThreat& l, const CandThreat& r) {
            if (l.priority != r.priority) return l.priority > r.priority;
            if (l.impact != r.impact) return l.impact < r.impact;
            if (l.x != r.x) return l.x < r.x;
            if (l.y != r.y) return l.y < r.y;
            if (l.vx != r.vx) return l.vx < r.vx;
            return l.vy < r.vy;
        });

        // De-conflict multiple interceptors!
        // Determine our rank among ready nearby interceptors.
        int my_rank = 0;
        if (cands.size() > 1) {
            if (p_n_ > 1 && p_ix_ >= 0) {
                my_rank = p_ix_ % static_cast<int>(cands.size());
            } else if (!attack_ && !peer_interceptors_.empty()) {
                // Count alive ready peer interceptors with lower ID whose range covers cands[0]
                int earlier = 0;
                for (const auto& kv : peer_interceptors_) {
                    const auto& pi = kv.second;
                    if (pi.id >= self_id_ || pi.cd > R_.decision_ticks) continue;
                    if (dist2_pt(pi.x, pi.y, cands[0].x, cands[0].y) <= rng * rng) ++earlier;
                }
                my_rank = earlier % static_cast<int>(cands.size());
            } else if (attack_) {
                // Count visible friendly interceptor trucks with lower ID
                int earlier = 0;
                for (const SeenUnit& u : seen_) {
                    if (u.enemy || u.module != B_INTERCEPTOR || u.id >= self_id_ || u.cooldown > R_.decision_ticks)
                        continue;
                    if (dist2_pt(u.x, u.y, cands[0].x, cands[0].y) <= rng * rng) ++earlier;
                }
                my_rank = earlier % static_cast<int>(cands.size());
            }
        }

        a.set("fire", sj::Value::boolean(true));
        a.set("intercept", sj::Value::integer(cands[static_cast<size_t>(my_rank)].local_id));
    }

    // ---- Exact Kinematic Firing & Lead Prediction -------------------------------

    struct ShotPlan {
        bool valid = false;
        bool fire = false;
        int target_id = -1;
        i64 ax = 0, ay = 0;
        bool air = false;
    };

    // Computes exact lead aim point & whether we can fire this turn.
    // For ballistic weapons, exploits FULL range + extra_range (1000) while keeping aimAt safely inside `range`!
    ShotPlan compute_shot_at_unit(const SeenUnit& u, bool drop_bomb_now = false) const {
        ShotPlan sp;
        const bool is_air = (u.type == U_JET);
        if (is_air && !can_hit_air()) return sp;
        if (!is_air && !can_hit_ground()) return sp;
        if (damage_table()[u.type] <= 0) return sp;

        const int cd = cooldown();
        const int wait_cd = std::clamp(cd - 1, 0, R_.decision_ticks - 1);
        const i64 rng = range();
        const i64 spd = shot_speed();
        const int td = turn_deg();
        const i64 hit_r = R_.u[u.type].radius + R_.proj_radius;

        if (unit_ == U_MECH) {
            i64 sx = x(), sy = y();
            predict_self_ground(wait_cd + 1, sx, sy);
            const i64 tx = u.x + u.vx * (wait_cd + 1);
            const i64 ty = u.y + u.vy * (wait_cd + 1);
            if (dist2_pt(sx, sy, tx, ty) > rng * rng) return sp;
            if (is_hammer_blocked(sx, sy, tx, ty)) return sp;
            sp.valid = true;
            sp.fire = (cd <= R_.decision_ticks);
            sp.target_id = u.id;
            return sp;
        }

        // Estimate firing tick k in [0, decision_ticks - 1]
        int k = wait_cd;
        i64 sx = x(), sy = y(), svx = vx(), svy = vy();
        if (unit_ == U_JET) {
            predict_self_air(k + 1, plan_mx_, plan_my_, plan_throttle_, drop_bomb_now, sx, sy, svx, svy);
        } else if (!turret_) {
            predict_self_ground(k + 1, sx, sy);
        }

        // Iterative kinematic lead (accounts for turn delay too!)
        i64 px = u.x, py = u.y;
        for (int pass = 0; pass < 4; ++pass) {
            const i64 d = dist_pt(sx, sy, px, py);
            const i64 eff_d = std::max<i64>(1, d - hit_r / 2);
            const i64 flight = (spd > 0) ? std::max<i64>(1, (eff_d + spd - 1) / spd) : 1;
            const i64 dt = (k + 1) + (flight - 1);  // target has moved k+1 on fire tick, + (flight-1) more ticks!
            px = u.x + u.vx * dt;
            py = u.y + u.vy * dt;
            if (td > 0 && pass == 1) {
                const int want = best_angle(px - sx, py - sy);
                const int diff = std::abs(angle_diff(aim_deg(), want));
                const int wait_turn = (diff == 0) ? 0 : (diff - 1) / td;
                k = std::min(R_.decision_ticks - 1, std::max(wait_cd, wait_turn));
                if (!turret_) predict_self_ground(k + 1, sx, sy);
            }
        }

        // Clamp predicted target inside legal aim bounds
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;
        px = std::clamp(px, minx, maxx);
        py = std::clamp(py, miny, maxy);

        // Check reachability!
        const i64 dx = px - sx, dy = py - sy;
        const i64 d2 = dx * dx + dy * dy;
        if (d2 == 0) return sp;
        const i64 d = isqrt(d2);

        if (weapon_ == B_MISSILE) {
            // Missile requires BOTH target center at launch tick AND aimAt <= range!
            const i64 tx_k = u.x + u.vx * (k + 1), ty_k = u.y + u.vy * (k + 1);
            const bool in_rng = dist2_pt(sx, sy, tx_k, ty_k) <= rng * rng;
            // Even if slightly outside range, allow aimAt pre-tracking!
            const i64 aim_d = std::min<i64>(d, rng - 400);
            sp.ax = std::clamp(sx + dx * aim_d / d, minx, maxx);
            sp.ay = std::clamp(sy + dy * aim_d / d, miny, maxy);
            sp.valid = true;
            sp.air = is_air;
            sp.target_id = u.id;
            sp.fire = in_rng && (cd <= R_.decision_ticks);
            return sp;
        }

        if (unit_ == U_JET) {
            // Rocket explodes at aimAt (radius 1000). Can aim slightly short if target is at 7000..7900!
            i64 ax = px, ay = py;
            if (d > rng - 30) {
                if (d > rng + R_.u[U_JET].splash - 150) return sp;
                ax = sx + dx * (rng - 40) / d;
                ay = sy + dy * (rng - 40) / d;
            }
            ax = std::clamp(ax, minx, maxx);
            ay = std::clamp(ay, miny, maxy);
            if (!in_fire_cone(svx, svy, ax - sx, ay - sy, R_.u[U_JET].fire_cone_deg)) return sp;
            sp.valid = true;
            sp.fire = (cd <= R_.decision_ticks);
            sp.target_id = u.id;
            sp.ax = ax;
            sp.ay = ay;
            sp.air = false;
            return sp;
        }

        // Ballistic gun (tank, car, at_gun, mg_tower, aa_gun, autocannon):
        // Shell flies range + extra_range (1000) and hits within hit_r!
        const i64 max_hit_dist = rng + R_.extra_range + hit_r - 120;
        const bool can_reach = (d <= max_hit_dist);
        if (!can_reach && td == 0) return sp;  // units without turn lag don't need pre-tracking

        // Check ground LOS (rocks block both sides; defense buildings block attack ground shots!)
        if (!is_air && can_reach) {
            if (!shot_clear(sx, sy, px, py, attack_, -1)) {
                // Attack autocannon/mg does 0 damage to buildings -> don't waste shots into walls/rocks!
                if (!attack_ || building_damage() <= 0) return sp;
                // Tank/AT truck blocked by rock -> don't waste shot!
                if (!shot_clear(sx, sy, px, py, false, -1)) return sp;
            }
        }

        // Choose aimAt along exact (dx, dy) vector, strictly well inside `range` so post-move aim_in_range NEVER fails!
        // Keep aim_d >= 1000 when possible so aim_vector has high angular accuracy.
        const i64 safe_rng = std::max<i64>(500, rng - (turret_ ? 50 : 350));
        const i64 aim_d = std::min(d, safe_rng);
        sp.ax = std::clamp(sx + dx * aim_d / d, minx, maxx);
        sp.ay = std::clamp(sy + dy * aim_d / d, miny, maxy);
        if (sp.ax == sx && sp.ay == sy) return sp;
        sp.valid = true;
        sp.air = is_air;
        sp.target_id = u.id;
        // Also check barrel turn feasibility if turret/truck
        bool turn_ok = true;
        if (td > 0) {
            const int want = best_angle(sp.ax - sx, sp.ay - sy);
            const int diff = std::abs(angle_diff(aim_deg(), want));
            turn_ok = (diff <= td * R_.decision_ticks);
        }
        sp.fire = can_reach && (cd <= R_.decision_ticks) && turn_ok;
        return sp;
    }

    ShotPlan compute_shot_at_building(const SeenBuilding& b, bool drop_bomb_now = false) const {
        ShotPlan sp;
        if (!attack_ || building_damage() <= 0) return sp;
        const int cd = cooldown();
        const int wait_cd = std::clamp(cd - 1, 0, R_.decision_ticks - 1);
        const i64 rng = range();

        if (unit_ == U_MECH) {
            i64 sx = x(), sy = y();
            predict_self_ground(wait_cd + 1, sx, sy);
            const auto [nx, ny] = rect_nearest(b.x, b.y, b.size, sx, sy);
            if (dist2_pt(sx, sy, nx, ny) > rng * rng) return sp;
            if (is_hammer_blocked(sx, sy, nx, ny)) return sp;
            sp.valid = true;
            sp.fire = (cd <= R_.decision_ticks);
            sp.target_id = b.id;
            return sp;
        }

        i64 sx = x(), sy = y(), svx = vx(), svy = vy();
        if (unit_ == U_JET) {
            predict_self_air(wait_cd + 1, plan_mx_, plan_my_, plan_throttle_, drop_bomb_now, sx, sy, svx, svy);
        } else {
            predict_self_ground(wait_cd + 1, sx, sy);
        }

        const i64 bcx = b.x * cell_ + b.size * cell_ / 2;
        const i64 bcy = b.y * cell_ + b.size * cell_ / 2;
        const auto [nx, ny] = rect_nearest(b.x, b.y, b.size, sx, sy);
        const i64 d_edge = dist_pt(sx, sy, nx, ny);
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;

        if (unit_ == U_JET) {
            // Rocket splash = 1000! Aim at building center if in range, else closest point within 950 of building edge
            i64 ax = bcx, ay = bcy;
            const i64 dc = dist_pt(sx, sy, bcx, bcy);
            if (dc > rng - 30) {
                if (d_edge > rng + R_.u[U_JET].splash - 100) return sp;
                const i64 dx = nx - sx, dy = ny - sy;
                const i64 dd = std::max<i64>(1, d_edge);
                const i64 aim_d = std::min(dd, rng - 40);
                ax = sx + dx * aim_d / dd;
                ay = sy + dy * aim_d / dd;
                if (rect_dist2(b.x, b.y, b.size, ax, ay) > R_.u[U_JET].splash * R_.u[U_JET].splash) return sp;
            }
            ax = std::clamp(ax, minx, maxx);
            ay = std::clamp(ay, miny, maxy);
            if (!in_fire_cone(svx, svy, ax - sx, ay - sy, R_.u[U_JET].fire_cone_deg)) return sp;
            sp.valid = true;
            sp.fire = (cd <= R_.decision_ticks);
            sp.target_id = b.id;
            sp.ax = ax;
            sp.ay = ay;
            sp.air = false;
            return sp;
        }

        // Ballistic ground weapon (tank, car, gun_truck(at_gun)):
        // Can hit building rectangle up to range + extra_range + proj_radius - 60!
        const i64 max_edge_dist = rng + R_.extra_range + R_.proj_radius - 80;
        if (d_edge > max_edge_dist) {
            // Pre-track barrel for AT truck if within vision
            if (turn_deg() > 0 && d_edge <= vision()) {
                const i64 dx = bcx - sx, dy = bcy - sy;
                const i64 dd = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                const i64 ad = std::min<i64>(dd, rng - 400);
                sp.ax = std::clamp(sx + dx * ad / dd, minx, maxx);
                sp.ay = std::clamp(sy + dy * ad / dd, miny, maxy);
                sp.valid = true;
                sp.fire = false;
                sp.target_id = b.id;
            }
            return sp;
        }

        // Aim at nearest point nudged 100 units into building (or center if close) so shell definitely clips rectangle
        i64 tx = (d_edge <= rng - 500) ? bcx : (nx + (bcx > nx ? 50 : (bcx < nx ? -50 : 0)));
        i64 ty = (d_edge <= rng - 500) ? bcy : (ny + (bcy > ny ? 50 : (bcy < ny ? -50 : 0)));
        if (!shot_clear(sx, sy, tx, ty, false, b.id)) {
            // Try building center if nearest point was behind a rock corner
            if (shot_clear(sx, sy, bcx, bcy, false, b.id)) {
                tx = bcx;
                ty = bcy;
            } else {
                return sp;
            }
        }
        const i64 dx = tx - sx, dy = ty - sy;
        const i64 dd = std::max<i64>(1, isqrt(dx * dx + dy * dy));
        const i64 safe_rng = std::max<i64>(500, rng - 350);
        const i64 aim_d = std::min(dd, safe_rng);
        sp.ax = std::clamp(sx + dx * aim_d / dd, minx, maxx);
        sp.ay = std::clamp(sy + dy * aim_d / dd, miny, maxy);
        if (sp.ax == sx && sp.ay == sy) return sp;
        sp.valid = true;
        sp.fire = (cd <= R_.decision_ticks);
        sp.target_id = b.id;
        sp.air = false;
        return sp;
    }

    void emit_shot(const ShotPlan& sp, sj::Value& a) const {
        if (!sp.valid) return;
        if (unit_ != U_MECH) {
            a.set("aimAt", sj::ints({sp.ax, sp.ay}));
        }
        if (!sp.fire) return;
        a.set("fire", sj::Value::boolean(true));
        if (unit_ != U_MECH) a.set("layer", sj::Value::str(sp.air ? "air" : "ground"));
        if (unit_ == U_MECH || weapon_ == B_MISSILE) a.set("target", sj::Value::integer(sp.target_id));
    }

    // ---- Target Selection Scoring -----------------------------------------------

    i64 score_enemy_unit_for_defense(const SeenUnit& u, const std::string& pr) const {
        const int dmg = damage_table()[u.type];
        if (dmg <= 0) return -INF64;
        const i64 d = dist_pt(x(), y(), u.x, u.y);
        const i64 cd = isqrt(core_dist2(u.x, u.y));

        // Base value: DPS effectiveness + kill-finishing bonus (removing an enemy removes its DPS immediately!)
        const int shots_to_kill = (u.hp + dmg - 1) / dmg;
        i64 score = 100000LL / std::max(1, shots_to_kill);

        // Slow missiles (speed 400, ~15-25 ticks flight) should avoid wasting cooldown on near-dead targets
        // that fast AA/autocannons will finish first; prefer healthy / outer-ring targets!
        if (weapon_ == B_MISSILE) {
            if (u.hp <= 30) score -= 90000;
            else if (u.hp >= 60) score += 35000;
            if (d >= 7500) score += 40000;
        }

        // Role danger bonuses
        if (u.type == U_JET) {
            score = score * p_air_bias_ / 100;
            if (u.bomb) score += 95000;  // HUGE priority: kill loaded bomber before it drops!!
            score += std::max<i64>(0, 14000 - cd) * 4;
        } else {
            if (attack_) {
                // Attack escorts strongly prioritize high-DPS enemy defending gun trucks & tanks!
                if (u.type == U_TRUCK) {
                    score += (u.module == B_AUTOCANNON || u.module == B_AA || u.module == B_INTERCEPTOR) ? 85000 : 55000;
                } else if (u.type == U_TANK) {
                    score += 40000;
                } else if (u.type == U_MECH) {
                    score += 25000;
                }
            } else {
                if (u.type == U_MECH) score += 45000 + std::max<i64>(0, 16000 - cd) * 6;
                else if (u.type == U_TRUCK) {
                    score += (u.module == B_INTERCEPTOR || u.module == B_AT || u.module == B_AUTOCANNON) ? 55000 : 35000;
                } else if (u.type == U_TANK) {
                    score += 32000 + std::max<i64>(0, 14000 - cd) * 3;
                } else if (u.type == U_CAR) {
                    score += 8000;
                }
            }
        }

        // Priority hint from plan (`priority` or `params.prefer`)
        const std::string eff_pr = !p_prefer_.empty() ? p_prefer_ : pr;
        if (eff_pr == "bomb_jet" && u.type == U_JET && u.bomb) score += 150000;
        else if (eff_pr == "weakest") score += (1000 - std::min(1000, u.hp)) * 120;
        else if (eff_pr == "core_threat") score += std::max<i64>(0, 20000 - cd) * 8;
        else if (eff_pr == "nearest") score += std::max<i64>(0, 15000 - d) * 6;
        else {
            const int pr_type = find_name(U_NAMES, U_COUNT, eff_pr);
            if (pr_type >= 0 && u.type == pr_type) score += 60000;
        }

        // Small penalty for barrel turn time (prefer targets already near current barrel aim!)
        if (turn_deg() > 0) {
            const int want = best_angle(u.x - x(), u.y - y());
            const int diff = std::abs(angle_diff(aim_deg(), want));
            score -= static_cast<i64>(diff) * 200 / std::max(1, turn_deg());
        }

        // Slight preference for closer target when otherwise equal
        score -= d / 4;
        return score;
    }

    ShotPlan pick_best_defense_shot() const {
        const std::string pr = turret_ ? self_.get_string("priority", "nearest") : "";
        ShotPlan best_fire, best_track;
        i64 best_fire_sc = -INF64, best_track_sc = -INF64;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0) continue;
            const ShotPlan sp = compute_shot_at_unit(u);
            if (!sp.valid) continue;
            const i64 sc = score_enemy_unit_for_defense(u, pr);
            if (sp.fire) {
                if (sc > best_fire_sc) {
                    best_fire_sc = sc;
                    best_fire = sp;
                }
            } else {
                if (sc > best_track_sc) {
                    best_track_sc = sc;
                    best_track = sp;
                }
            }
        }
        if (best_fire.valid) return best_fire;
        return best_track;
    }

    // ---- Program 1: TURRET (Fixed Defense Turrets) ------------------------------

    void act_turret(sj::Value& a) {
        write_defense_memory(a);
        if (self_.get_int("buildLeft", 0) > 0) return;
        if (weapon_ == B_INTERCEPTOR) {
            run_interceptor(a);
            return;
        }
        const ShotPlan sp = pick_best_defense_shot();
        if (sp.valid) {
            emit_shot(sp, a);
        } else if (p_hold_angle_ >= 0 && turn_deg() > 0) {
            // Pre-aim barrel toward expected approach direction
            const i64 ax = std::clamp(x() + cos_deg(p_hold_angle_) * 3 / 10, -R_.air_margin, W_ * cell_ + R_.air_margin);
            const i64 ay = std::clamp(y() + sin_deg(p_hold_angle_) * 3 / 10, -R_.air_margin, H_ * cell_ + R_.air_margin);
            a.set("aimAt", sj::ints({ax, ay}));
        }
    }

    // ---- Program 2: DEFENDER (Defending Ground Units) ---------------------------

    void act_defender(sj::Value& a) {
        write_defense_memory(a);
        const i64 radius = static_cast<i64>(p_radius_) * cell_;
        const i64 anchor_x = p_leash_post_ ? post_x_ : core_cx_;
        const i64 anchor_y = p_leash_post_ ? post_y_ : core_cy_;
        auto in_leash = [&](i64 px, i64 py) {
            return p_leash_post_ ? (dist2_pt(px, py, anchor_x, anchor_y) <= radius * radius)
                                 : (core_dist2(px, py) <= radius * radius);
        };

        // 1. Bomb dodging takes top movement priority!
        i64 dodge_x = 0, dodge_y = 0;
        const bool dodging = find_bomb_dodge(dodge_x, dodge_y);

        // 2. Choose movement goal
        i64 gx = post_x_, gy = post_y_;
        bool kiting_move = false;
        i64 kite_mx = x(), kite_my = y();

        if (dodging) {
            gx = dodge_x;
            gy = dodge_y;
            kiting_move = true;
            kite_mx = dodge_x;
            kite_my = dodge_y;
        } else if (weapon_ == B_INTERCEPTOR) {
            // Stay near post/core or drift slightly toward incoming air/rocket threat while staying behind walls
            gx = post_x_;
            gy = post_y_;
            if (!def_air_threats_.empty()) {
                // Shift up to 3 cells from post toward air threat
                const auto& at = def_air_threats_.front();
                const i64 dx = at.x - post_x_, dy = at.y - post_y_;
                const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                const i64 shift = std::min<i64>(2500, d / 2);
                gx = std::clamp(post_x_ + dx * shift / d, cell_, (W_ - 1) * cell_);
                gy = std::clamp(post_y_ + dy * shift / d, cell_, (H_ - 1) * cell_);
            }
        } else {
            // Find best visible enemy we can hurt within leash
            const SeenUnit* vis_foe = nullptr;
            i64 vis_sc = -INF64;
            const SeenUnit* nearest_ground_threat = nullptr;
            i64 nearest_g_d2 = INF64;

            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type < 0) continue;
                const i64 d2 = dist2_pt(x(), y(), u.x, u.y);
                if (u.type != U_JET && d2 < nearest_g_d2) {
                    nearest_g_d2 = d2;
                    nearest_ground_threat = &u;
                }
                if (damage_table()[u.type] <= 0 || !in_leash(u.x, u.y)) continue;
                const i64 sc = score_enemy_unit_for_defense(u, "");
                if (sc > vis_sc) {
                    vis_sc = sc;
                    vis_foe = &u;
                }
            }

            const i64 standoff = (p_standoff_ >= 0)
                                     ? p_standoff_
                                     : (weapon_ >= 0 ? (max_shell_reach() - 700)
                                                     : (unit_ == U_TANK ? 6400 : (unit_ == U_CAR ? 4600 : 0)));

            if (vis_foe) {
                const i64 d = dist_pt(x(), y(), vis_foe->x, vis_foe->y);
                // Anti-decoy check: if a major enemy force is right on our core (<8500) while we're
                // far away (>12000) fighting a small decoy, pull back toward the core threat while firing!
                const bool core_emergency = can_hit_ground() && def_core_threat_.tick >= 0 &&
                                            def_core_threat_.core_dist < 8500 && def_core_threat_.power >= 60 &&
                                            core_dist2(vis_foe->x, vis_foe->y) > 12000LL * 12000LL &&
                                            core_dist2(x(), y()) > 9500LL * 9500LL;
                // Kiting: if an enemy ground unit is getting too close, back away toward core/post while shooting!
                const bool too_close = p_kite_ && nearest_ground_threat &&
                                       nearest_g_d2 < (standoff - 900) * (standoff - 900) && standoff > 2000;
                if (core_emergency) {
                    gx = def_core_threat_.x;
                    gy = def_core_threat_.y;
                } else if (too_close) {
                    const i64 fx = nearest_ground_threat->x, fy = nearest_ground_threat->y;
                    // Blend away-from-enemy vector with toward-core/post vector so we don't get cornered
                    i64 ax = x() - fx, ay = y() - fy;
                    const i64 ad = std::max<i64>(1, isqrt(ax * ax + ay * ay));
                    i64 cx = post_x_ - x(), cy = post_y_ - y();
                    const i64 cd = std::max<i64>(1, isqrt(cx * cx + cy * cy));
                    i64 bx = ax * 1800 / ad + cx * 600 / cd;
                    i64 by = ay * 1800 / ad + cy * 600 / cd;
                    const i64 bd = std::max<i64>(1, isqrt(bx * bx + by * by));
                    gx = std::clamp(x() + bx * 2200 / bd, cell_, (W_ - 1) * cell_);
                    gy = std::clamp(y() + by * 2200 / bd, cell_, (H_ - 1) * cell_);
                } else if (d <= standoff + 300 &&
                           (vis_foe->type == U_JET || weapon_ == B_MISSILE ||
                            shot_clear(x(), y(), vis_foe->x, vis_foe->y, false, -1))) {
                    // Hold position — optimal standoff range with clear LOS!
                    gx = x();
                    gy = y();
                } else {
                    // Advance toward enemy up to standoff distance
                    gx = vis_foe->x;
                    gy = vis_foe->y;
                }
            } else {
                // Check team memory threat board!
                i64 best_th_sc = -INF64;
                bool found_mem = false;
                if (can_hit_ground() && def_core_threat_.tick >= 0 && in_leash(def_core_threat_.x, def_core_threat_.y)) {
                    gx = def_core_threat_.x;
                    gy = def_core_threat_.y;
                    best_th_sc = 500000 + def_core_threat_.power * 1000 - def_core_threat_.core_dist * 10;
                    found_mem = true;
                }
                if (can_hit_ground()) {
                    for (const auto& r : def_ground_threats_) {
                        if (!in_leash(r.x, r.y)) continue;
                        const i64 sc = r.power * 2000 - r.core_dist * 4 - dist_pt(x(), y(), r.x, r.y);
                        if (sc > best_th_sc) {
                            best_th_sc = sc;
                            gx = r.x;
                            gy = r.y;
                            found_mem = true;
                        }
                    }
                }
                if (can_hit_air()) {
                    for (const auto& r : def_air_threats_) {
                        if (!in_leash(r.x, r.y)) continue;
                        const i64 sc = r.power * 2000 * p_air_bias_ / 100 - r.core_dist * 5;
                        if (sc > best_th_sc) {
                            best_th_sc = sc;
                            gx = r.x;
                            gy = r.y;
                            found_mem = true;
                        }
                    }
                }
                if (!found_mem) {
                    gx = post_x_;
                    gy = post_y_;
                }
            }
        }

        // Compute own-building-aware ground step
        if (kiting_move) {
            plan_mx_ = kite_mx;
            plan_my_ = kite_my;
            has_planned_move_ = true;
            a.set("move", sj::ints({plan_mx_, plan_my_}));
        } else if (dist2_pt(x(), y(), gx, gy) <= 250 * 250) {
            has_planned_move_ = false;
            a.set("move", sj::Value::null());
        } else {
            const std::vector<char> blk = build_obstacle_grid(true, false);
            const int tx = std::clamp(static_cast<int>(gx / cell_), 0, W_ - 1);
            const int ty = std::clamp(static_cast<int>(gy / cell_), 0, H_ - 1);
            const std::vector<int>& fld = get_cached_field(tx, ty, blk);
            i64 mx = x(), my = y();
            int blocker = -1;
            step_along_field(fld, blk, mx, my, blocker, false);
            plan_mx_ = mx;
            plan_my_ = my;
            has_planned_move_ = true;
            a.set("move", sj::ints({mx, my}));
        }

        // Fire / Intercept!
        if (weapon_ == B_INTERCEPTOR) {
            run_interceptor(a);
        } else {
            const ShotPlan sp = pick_best_defense_shot();
            emit_shot(sp, a);
        }
    }

    // ---- Shared Jet Combat Helpers (Bombing & Rocket Cluster Splash) ------------

    // Evaluate AOE bomb score if dropped right now at (x(), y())
    int eval_bomb_now(int& hits_count) const {
        hits_count = 0;
        const auto& br = R_.u[U_JET].bomb;
        const i64 r2 = br.splash * br.splash;
        int total = 0;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0 || br.damage[u.type] <= 0) continue;
            const i64 fx = u.x + u.vx * br.fall_ticks;
            const i64 fy = u.y + u.vy * br.fall_ticks;
            if (dist2_pt(x(), y(), fx, fy) <= r2) {
                ++hits_count;
                total += std::min(u.hp, br.damage[u.type]);
                if (u.type == U_TRUCK) total += 40;  // bonus for wiping squishy trucks
                if (u.type == U_MECH) total += 25;
            }
        }
        if (attack_) {
            for (const SeenBuilding& b : buildings_) {
                if (rect_dist2(b.x, b.y, b.size, x(), y()) > r2) continue;
                ++hits_count;
                if (b.type == B_CORE) total += br.damage_core;
                else if (b.type == B_WALL) total += br.damage_wall / 2;
                else {
                    total += std::min(b.hp, br.damage_building);
                    if (b.type == B_AA || b.type == B_INTERCEPTOR || b.type == B_AUTOCANNON) total += 50;
                    if (b.hp <= br.damage_building) total += 60;  // finishing blow bonus!
                }
            }
        }
        return total;
    }

    // Optimize jet rocket aim point (1000 splash) using exact post-movement jet state!
    ShotPlan pick_jet_rocket(bool drop_now, bool prefer_units, bool prefer_core) const {
        ShotPlan best;
        if (cooldown() > R_.decision_ticks) return best;
        const int wait = std::clamp(cooldown() - 1, 0, R_.decision_ticks - 1);
        i64 sx = 0, sy = 0, svx = 0, svy = 0;
        predict_self_air(wait + 1, plan_mx_, plan_my_, plan_throttle_, drop_now, sx, sy, svx, svy);

        const auto& jr = R_.u[U_JET];
        const i64 rng = jr.range;
        const i64 spl = jr.splash;
        const i64 spl2 = spl * spl;
        const i64 minx = -R_.air_margin, maxx = W_ * cell_ + R_.air_margin;
        const i64 miny = -R_.air_margin, maxy = H_ * cell_ + R_.air_margin;

        // Collect candidate aim points: predicted enemy units, enemy buildings, and midpoints of nearby pairs!
        std::vector<Point> pts;
        pts.reserve(48);

        struct PredU {
            i64 x, y;
            int hp, type, module;
        };
        std::vector<PredU> pus;
        for (const SeenUnit& u : seen_) {
            if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
            const i64 d0 = dist_pt(sx, sy, u.x, u.y);
            if (d0 > rng + spl + 500) continue;
            const i64 fl = std::max<i64>(1, (d0 + jr.shot_speed - 1) / jr.shot_speed);
            const i64 px = u.x + u.vx * (wait + fl);
            const i64 py = u.y + u.vy * (wait + fl);
            pus.push_back({px, py, u.hp, u.type, u.module});
            pts.push_back({px, py});
        }
        if (attack_) {
            for (const SeenBuilding& b : buildings_) {
                if (rect_dist2(b.x, b.y, b.size, sx, sy) > (rng + spl) * (rng + spl)) continue;
                const i64 bcx = b.x * cell_ + b.size * cell_ / 2;
                const i64 bcy = b.y * cell_ + b.size * cell_ / 2;
                pts.push_back({bcx, bcy});
                const auto [nx, ny] = rect_nearest(b.x, b.y, b.size, sx, sy);
                if (dist2_pt(sx, sy, bcx, bcy) > rng * rng) {
                    const i64 dx = nx - sx, dy = ny - sy;
                    const i64 dd = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                    const i64 ad = std::min(dd, rng - 50);
                    pts.push_back({sx + dx * ad / dd, sy + dy * ad / dd});
                }
            }
        }
        // Add midpoints between close targets to catch multi-target splashes!
        const size_t base_n = std::min<size_t>(pts.size(), 14);
        for (size_t i = 0; i < base_n; ++i) {
            for (size_t j = i + 1; j < base_n; ++j) {
                if (dist2_pt(pts[i].x, pts[i].y, pts[j].x, pts[j].y) <= 1900LL * 1900LL) {
                    pts.push_back({(pts[i].x + pts[j].x) / 2, (pts[i].y + pts[j].y) / 2});
                }
            }
        }

        i64 best_val = 0;
        for (const Point& c : pts) {
            i64 ax = std::clamp(c.x, minx, maxx);
            i64 ay = std::clamp(c.y, miny, maxy);
            const i64 dx = ax - sx, dy = ay - sy;
            const i64 d2 = dx * dx + dy * dy;
            if (d2 == 0) continue;
            if (d2 > (rng - 20) * (rng - 20)) {
                const i64 d = isqrt(d2);
                ax = sx + dx * (rng - 40) / d;
                ay = sy + dy * (rng - 40) / d;
            }
            if (!in_fire_cone(svx, svy, ax - sx, ay - sy, jr.fire_cone_deg)) continue;

            // Score splash damage at (ax, ay)
            i64 val = 0;
            for (const PredU& u : pus) {
                if (dist2_pt(ax, ay, u.x, u.y) <= spl2) {
                    i64 uv = std::min(u.hp, jr.damage[u.type]) * (prefer_units ? 3 : 2);
                    if (u.hp <= jr.damage[u.type]) uv += 80;
                    if (u.type == U_TRUCK && (u.module == B_AA || u.module == B_AUTOCANNON || u.module == B_INTERCEPTOR))
                        uv += 70;
                    val += uv;
                }
            }
            if (attack_) {
                for (const SeenBuilding& b : buildings_) {
                    if (rect_dist2(b.x, b.y, b.size, ax, ay) > spl2) continue;
                    if (b.type == B_CORE) {
                        val += prefer_core ? 200 : 30;
                    } else if (b.type == B_WALL) {
                        val += 25;
                    } else {
                        i64 bv = std::min(b.hp, jr.damage_building) * 2;
                        if (b.hp <= jr.damage_building) bv += 90;
                        if (std::find(p_targets_.begin(), p_targets_.end(), b.id) != p_targets_.end()) bv += 200;
                        if (std::find(p_target_types_.begin(), p_target_types_.end(), b.type) != p_target_types_.end())
                            bv += 120;
                        if (b.type == B_AA || b.type == B_INTERCEPTOR) bv += 80;
                        else if (b.type == B_AUTOCANNON || b.type == B_MISSILE) bv += 60;
                        val += bv;
                    }
                }
            }
            if (val > best_val) {
                best_val = val;
                best.valid = true;
                best.fire = true;
                best.ax = ax;
                best.ay = ay;
                best.air = false;
                best.target_id = 0;
            }
        }
        return best;
    }

    // Check if an enemy homing missile is chasing this jet
    bool find_missile_evade(i64& gx, i64& gy) const {
        for (const SeenProj& p : projs_) {
            if (!p.enemy || p.kind != "missile" || p.locked) continue;
            if (p.target == self_id_ || dist2_pt(x(), y(), p.x, p.y) < 3500LL * 3500LL) {
                const i64 dx = x() - p.x, dy = y() - p.y;
                const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                gx = std::clamp(x() + dx * 6000 / d, -R_.air_margin, W_ * cell_ + R_.air_margin);
                gy = std::clamp(y() + dy * 6000 / d, -R_.air_margin, H_ * cell_ + R_.air_margin);
                return true;
            }
        }
        return false;
    }

    // ---- Program 3: AIR_DEF (Defending Jets) ------------------------------------

    void act_air_def(sj::Value& a) {
        write_defense_memory(a);
        const bool loaded = has_bomb();
        bool drop_now = false;

        // 1. Evaluate bombing right now!
        if (loaded && p_auto_bomb_) {
            int hits = 0;
            const int sc = eval_bomb_now(hits);
            if (sc >= p_bomb_min_ || (hits > 0 && hp() <= p_bomb_hp_) ||
                (hits > 0 && core_dist2(x(), y()) <= 7000LL * 7000LL && sc >= 140)) {
                drop_now = true;
                a.set("dropBomb", sj::Value::boolean(true));
            }
        }

        // 2. Pick flight target
        i64 gx = post_x_, gy = post_y_;
        bool want_fast = true;
        bool has_aim_pref = false;
        i64 aim_x = 0, aim_y = 0;

        i64 evx = 0, evy = 0;
        if (find_missile_evade(evx, evy) && (!loaded || drop_now)) {
            gx = evx;
            gy = evy;
            want_fast = true;
        } else {
            // Look for best visible ground enemy cluster (within radius of core)
            const i64 rad2 = sqr(static_cast<i64>(p_radius_) * cell_);
            const SeenUnit* best_u = nullptr;
            i64 best_sc = -INF64;
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
                if (core_dist2(u.x, u.y) > rad2) continue;
                // Count cluster density around this unit
                int nearby = 0;
                for (const SeenUnit& o : seen_) {
                    if (o.enemy && o.type >= 0 && o.type != U_JET &&
                        dist2_pt(u.x, u.y, o.x, o.y) <= (loaded ? 2600LL * 2600LL : 1100LL * 1100LL)) {
                        nearby += unit_threat_power(o);
                    }
                }
                const i64 sc = nearby * 200 - dist_pt(x(), y(), u.x, u.y) - isqrt(core_dist2(u.x, u.y));
                if (sc > best_sc) {
                    best_sc = sc;
                    best_u = &u;
                }
            }

            if (best_u) {
                const bool still_loaded = loaded && !drop_now;
                if (still_loaded) {
                    // Lead where enemy will be in ~fall_ticks so we fly directly over their future position!
                    gx = best_u->x + best_u->vx * R_.u[U_JET].bomb.fall_ticks;
                    gy = best_u->y + best_u->vy * R_.u[U_JET].bomb.fall_ticks;
                    want_fast = true;
                } else if (cooldown() > 15 && p_evade_) {
                    // Boom-and-zoom: pull away from enemy AA trucks while reloading
                    const SeenUnit* aa = nullptr;
                    i64 aad2 = INF64;
                    for (const SeenUnit& u : seen_) {
                        if (u.enemy && u.type == U_TRUCK &&
                            (u.module == B_AA || u.module == B_AUTOCANNON || u.module == B_MISSILE)) {
                            const i64 d2 = dist2_pt(x(), y(), u.x, u.y);
                            if (d2 < aad2) {
                                aad2 = d2;
                                aa = &u;
                            }
                        }
                    }
                    if (aa && aad2 < 9500LL * 9500LL) {
                        const i64 dx = x() - aa->x, dy = y() - aa->y;
                        const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                        gx = x() + dx * 5000 / d;
                        gy = y() + dy * 5000 / d;
                        want_fast = true;
                    } else {
                        gx = post_x_;
                        gy = post_y_;
                        want_fast = false;
                    }
                } else {
                    gx = best_u->x;
                    gy = best_u->y;
                    has_aim_pref = true;
                    aim_x = best_u->x;
                    aim_y = best_u->y;
                    want_fast = dist2_pt(x(), y(), gx, gy) > 6500LL * 6500LL;
                }
            } else {
                // Use team memory ground threats!
                i64 bsc = -INF64;
                for (const auto& r : def_ground_threats_) {
                    if (core_dist2(r.x, r.y) > rad2) continue;
                    const i64 sc = r.power * 3000 - r.core_dist * 3;
                    if (sc > bsc) {
                        bsc = sc;
                        gx = r.x;
                        gy = r.y;
                    }
                }
                if (def_core_threat_.tick >= 0 && def_core_threat_.core_dist < 14000) {
                    gx = def_core_threat_.x;
                    gy = def_core_threat_.y;
                }
                if (gx == post_x_ && gy == post_y_) {
                    // Orbit smoothly around post_x_, post_y_
                    const int ang = static_cast<int>((tick_ * 4 + self_id_ * 47) % 360);
                    gx = post_x_ + cos_deg(ang) * 3 / 10;
                    gy = post_y_ + sin_deg(ang) * 3 / 10;
                    want_fast = false;
                }
            }
        }

        fly_safe(a, gx, gy, drop_now, want_fast, has_aim_pref, aim_x, aim_y);
        const ShotPlan rkt = pick_jet_rocket(drop_now, true, false);
        emit_shot(rkt, a);
    }

    // ---- Program 4: BOMBER (Attacking Jets) -------------------------------------

    void act_bomber(sj::Value& a) {
        write_attack_memory(a);
        const bool loaded = has_bomb();
        bool drop_now = false;

        // 1. Check exact drop condition!
        if (loaded) {
            if (p_has_drop_) {
                const i64 d = dist_pt(x(), y(), p_drop_x_, p_drop_y_);
                int hits = 0;
                const int sc = eval_bomb_now(hits);
                if (d <= p_drop_tol_ || (d <= 2400 && hp() <= p_bomb_hp_) ||
                    (!p_no_early_drop_ && hits > 0 && hp() <= 30)) {
                    drop_now = true;
                    a.set("dropBomb", sj::Value::boolean(true));
                } else if (d <= 1200 && sc >= p_bomb_min_) {
                    // Check if we're moving away from drop point (closest approach passed!)
                    if ((p_drop_x_ - x()) * vx() + (p_drop_y_ - y()) * vy() <= 0) {
                        drop_now = true;
                        a.set("dropBomb", sj::Value::boolean(true));
                    }
                }
            } else if (!p_drop_ids_.empty()) {
                // Find centroid of alive visible drop_ids
                i64 cx = 0, cy = 0;
                int cnt = 0;
                for (int tid : p_drop_ids_) {
                    for (const SeenBuilding& b : buildings_) {
                        if (b.id == tid) {
                            cx += b.x * cell_ + b.size * cell_ / 2;
                            cy += b.y * cell_ + b.size * cell_ / 2;
                            ++cnt;
                        }
                    }
                }
                if (cnt > 0) {
                    cx /= cnt;
                    cy /= cnt;
                    const i64 d = dist_pt(x(), y(), cx, cy);
                    if (d <= p_drop_tol_ || (d <= 2500 && hp() <= p_bomb_hp_)) {
                        drop_now = true;
                        a.set("dropBomb", sj::Value::boolean(true));
                    }
                } else if (p_auto_bomb_) {
                    int hits = 0;
                    if (eval_bomb_now(hits) >= p_bomb_min_ || (hits > 0 && hp() <= p_bomb_hp_)) {
                        drop_now = true;
                        a.set("dropBomb", sj::Value::boolean(true));
                    }
                }
            } else if (p_auto_bomb_ && (!p_no_early_drop_ || (tick_ >= p_go_tick_ && route_idx_ >= p_route_.size()))) {
                int hits = 0;
                const int sc = eval_bomb_now(hits);
                if (sc >= p_bomb_min_ || (hits > 0 && hp() <= p_bomb_hp_)) {
                    drop_now = true;
                    a.set("dropBomb", sj::Value::boolean(true));
                }
            }
        }

        // Advance waypoints
        while (route_idx_ < p_route_.size()) {
            const i64 wx = cell_center(p_route_[route_idx_].x);
            const i64 wy = cell_center(p_route_[route_idx_].y);
            if (dist2_pt(x(), y(), wx, wy) <= 2500LL * 2500LL) ++route_idx_;
            else break;
        }

        // 2. Choose flight target
        i64 gx = core_cx_, gy = core_cy_;
        bool want_fast = true;
        bool has_aim_pref = false;
        i64 aim_x = 0, aim_y = 0;
        const bool still_loaded = loaded && !drop_now;

        if (tick_ < p_go_tick_) {
            // Hold/orbit safely before synchronized strike wave!
            const i64 hx = p_has_hold_ ? p_hold_x_ : (p_route_.empty() ? spawn_x_ + 2000 : cell_center(p_route_[0].x));
            const i64 hy = p_has_hold_ ? p_hold_y_ : (p_route_.empty() ? spawn_y_ : cell_center(p_route_[0].y));
            const int ang = static_cast<int>((tick_ * 5 + self_id_ * 53) % 360);
            gx = hx + cos_deg(ang) * 2 / 10;
            gy = hy + sin_deg(ang) * 2 / 10;
            want_fast = false;
        } else if (route_idx_ < p_route_.size()) {
            gx = cell_center(p_route_[route_idx_].x);
            gy = cell_center(p_route_[route_idx_].y);
            want_fast = true;
        } else if (still_loaded && p_has_drop_) {
            gx = p_drop_x_;
            gy = p_drop_y_;
            want_fast = dist2_pt(x(), y(), gx, gy) > 2200LL * 2200LL;
        } else {
            // Check missile evasion (only after dropping bomb!)
            i64 evx = 0, evy = 0;
            if (!still_loaded && find_missile_evade(evx, evy)) {
                gx = evx;
                gy = evy;
                want_fast = true;
            } else if (!still_loaded && cooldown() > 14 && p_evade_) {
                // Boom-and-zoom away from nearest visible enemy AA/autocannon/missile turret or truck!
                i64 tx = 0, ty = 0;
                i64 td2 = INF64;
                for (const SeenBuilding& b : buildings_) {
                    if (b.type == B_AA || b.type == B_AUTOCANNON || b.type == B_MISSILE) {
                        const i64 bx = b.x * cell_ + b.size * cell_ / 2;
                        const i64 by = b.y * cell_ + b.size * cell_ / 2;
                        const i64 d2 = dist2_pt(x(), y(), bx, by);
                        if (d2 < td2) {
                            td2 = d2;
                            tx = bx;
                            ty = by;
                        }
                    }
                }
                for (const SeenUnit& u : seen_) {
                    if (u.enemy && u.type == U_TRUCK &&
                        (u.module == B_AA || u.module == B_AUTOCANNON || u.module == B_MISSILE)) {
                        const i64 d2 = dist2_pt(x(), y(), u.x, u.y);
                        if (d2 < td2) {
                            td2 = d2;
                            tx = u.x;
                            ty = u.y;
                        }
                    }
                }
                if (td2 < 10000LL * 10000LL) {
                    const i64 dx = x() - tx, dy = y() - ty;
                    const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                    gx = x() + dx * 6000 / d;
                    gy = y() + dy * 6000 / d;
                    want_fast = true;
                } else {
                    // Orbit at standoff range
                    gx = core_cx_ - 6500;
                    gy = core_cy_;
                    want_fast = false;
                }
            } else if (p_role_ == "cas") {
                // Close air support: hunt defending ground units!
                const SeenUnit* best_u = nullptr;
                i64 bd2 = INF64;
                for (const SeenUnit& u : seen_) {
                    if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
                    const i64 d2 = dist2_pt(x(), y(), u.x, u.y);
                    if (d2 < bd2) {
                        bd2 = d2;
                        best_u = &u;
                    }
                }
                if (best_u) {
                    gx = best_u->x;
                    gy = best_u->y;
                    has_aim_pref = true;
                    aim_x = gx;
                    aim_y = gy;
                } else if (!mem_enemy_defenders_.empty()) {
                    const auto& eu = mem_enemy_defenders_.begin()->second;
                    gx = eu.x;
                    gy = eu.y;
                }
            } else if (p_role_ == "core") {
                gx = core_cx_;
                gy = core_cy_;
                has_aim_pref = true;
                aim_x = core_cx_;
                aim_y = core_cy_;
            } else {
                // Strike priority targets -> target_types -> target_pts -> nearest turret -> core
                const SeenBuilding* tgt = nullptr;
                for (int tid : p_targets_) {
                    for (const SeenBuilding& b : buildings_) {
                        if (b.id == tid) {
                            tgt = &b;
                            break;
                        }
                    }
                    if (tgt) break;
                }
                if (!tgt && !p_target_types_.empty()) {
                    i64 bd2 = INF64;
                    for (const SeenBuilding& b : buildings_) {
                        if (std::find(p_target_types_.begin(), p_target_types_.end(), b.type) == p_target_types_.end())
                            continue;
                        const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                        if (d2 < bd2) {
                            bd2 = d2;
                            tgt = &b;
                        }
                    }
                }
                if (!tgt) {
                    i64 best_sc = -INF64;
                    for (const SeenBuilding& b : buildings_) {
                        if (b.type < 0 || !is_turret(b.type)) continue;
                        i64 sc = 100000 - isqrt(rect_dist2(b.x, b.y, b.size, x(), y()));
                        if (b.type == B_AA || b.type == B_INTERCEPTOR) sc += 25000;
                        else if (b.type == B_AUTOCANNON) sc += 15000;
                        if (sc > best_sc) {
                            best_sc = sc;
                            tgt = &b;
                        }
                    }
                }
                if (tgt) {
                    gx = tgt->x * cell_ + tgt->size * cell_ / 2;
                    gy = tgt->y * cell_ + tgt->size * cell_ / 2;
                    has_aim_pref = true;
                    aim_x = gx;
                    aim_y = gy;
                    want_fast = still_loaded || dist2_pt(x(), y(), gx, gy) > 6500LL * 6500LL;
                } else if (!p_target_pts_.empty()) {
                    // Fly to next target_pt whose cell isn't cleared yet
                    const Cell& tc = p_target_pts_.front();
                    gx = cell_center(tc.x);
                    gy = cell_center(tc.y);
                } else {
                    gx = core_cx_;
                    gy = core_cy_;
                    has_aim_pref = true;
                    aim_x = core_cx_;
                    aim_y = core_cy_;
                }
            }
        }

        fly_safe(a, gx, gy, drop_now, want_fast, has_aim_pref, aim_x, aim_y);
        const ShotPlan rkt = pick_jet_rocket(drop_now, p_role_ == "cas", p_role_ == "core");
        emit_shot(rkt, a);
    }

    // ---- Program 5: SIEGE (Attacking Tanks, Mechs, Cars, AT Trucks) -------------

    const SeenBuilding* find_building_by_id(int id) const {
        for (const SeenBuilding& b : buildings_)
            if (b.id == id) return &b;
        return nullptr;
    }

    void act_siege(sj::Value& a) {
        write_attack_memory(a);

        // Advance waypoints
        while (route_idx_ < p_route_.size()) {
            const i64 wx = cell_center(p_route_[route_idx_].x);
            const i64 wy = cell_center(p_route_[route_idx_].y);
            if (dist2_pt(x(), y(), wx, wy) <= 2200LL * 2200LL) ++route_idx_;
            else break;
        }
        // Clear reached/empty target_pts
        while (!p_target_pts_.empty()) {
            const Cell tc = p_target_pts_.front();
            if (dist2_pt(x(), y(), cell_center(tc.x), cell_center(tc.y)) <= (vision() - 1000) * (vision() - 1000) &&
                building_at_cell(tc.x, tc.y) < 0) {
                p_target_pts_.erase(p_target_pts_.begin());
            } else {
                break;
            }
        }
        // Clear destroyed p_targets_ that we know are dead
        while (!p_targets_.empty() && dead_targets_.count(p_targets_.front())) {
            p_targets_.erase(p_targets_.begin());
        }

        const bool is_mech = (unit_ == U_MECH);
        const i64 eff_reach = max_shell_reach();
        const i64 standoff = (p_standoff_ >= 0)
                                 ? p_standoff_
                                 : (p_snipe_ ? (eff_reach - 180)
                                             : (is_mech ? 0 : (unit_ == U_TANK ? 7000 : (weapon_ == B_AT ? 8600 : 5300))));

        // 1. Movement
        i64 dodge_x = 0, dodge_y = 0;
        int blocker = -1;
        bool hold_pos = false;

        if (find_bomb_dodge(dodge_x, dodge_y)) {
            plan_mx_ = dodge_x;
            plan_my_ = dodge_y;
            has_planned_move_ = true;
            a.set("move", sj::ints({plan_mx_, plan_my_}));
        } else if (tick_ < p_go_tick_) {
            // Rally & wait for synchronized push
            const i64 rx = p_has_rally_ ? p_rally_x_ : (p_route_.empty() ? spawn_x_ : cell_center(p_route_[0].x));
            const i64 ry = p_has_rally_ ? p_rally_y_ : (p_route_.empty() ? spawn_y_ : cell_center(p_route_[0].y));
            if (dist2_pt(x(), y(), rx, ry) <= 800LL * 800LL) {
                has_planned_move_ = false;
                a.set("move", sj::Value::null());
            } else {
                const std::vector<char> blk = build_obstacle_grid(false, !p_avoid_.empty());
                const std::vector<int>& fld = get_cached_field(static_cast<int>(rx / cell_), static_cast<int>(ry / cell_), blk);
                i64 mx = x(), my = y();
                step_along_field(fld, blk, mx, my, blocker, is_mech);
                plan_mx_ = mx;
                plan_my_ = my;
                has_planned_move_ = true;
                a.set("move", sj::ints({mx, my}));
            }
        } else {
            // Determine current navigation objective cell
            bool has_obj_pt = false;
            i64 obj_x = core_cx_, obj_y = core_cy_;
            int obj_bid = 0;

            if (route_idx_ < p_route_.size()) {
                has_obj_pt = true;
                obj_x = cell_center(p_route_[route_idx_].x);
                obj_y = cell_center(p_route_[route_idx_].y);
                obj_bid = -1;
            } else if (!p_target_pts_.empty()) {
                has_obj_pt = true;
                obj_x = cell_center(p_target_pts_.front().x);
                obj_y = cell_center(p_target_pts_.front().y);
                obj_bid = building_at_cell(p_target_pts_.front().x, p_target_pts_.front().y);
            } else if (!p_targets_.empty()) {
                if (const SeenBuilding* tb = find_building_by_id(p_targets_.front())) {
                    has_obj_pt = true;
                    obj_x = tb->x * cell_ + tb->size * cell_ / 2;
                    obj_y = tb->y * cell_ + tb->size * cell_ / 2;
                    obj_bid = tb->id;
                }
            } else if (p_has_breach_ && building_at_cell(p_breach_.x, p_breach_.y) >= 0) {
                has_obj_pt = true;
                obj_x = cell_center(p_breach_.x);
                obj_y = cell_center(p_breach_.y);
                obj_bid = building_at_cell(p_breach_.x, p_breach_.y);
            }

            // Snipe / Standoff stop check for ranged siege units!
            if (!is_mech && standoff > 0) {
                const SeenBuilding* stop_b = nullptr;
                if (obj_bid >= 0) stop_b = find_building_by_id(obj_bid);
                if (!stop_b && p_snipe_) {
                    // Stop at snipe distance from nearest visible turret/building blocking our lane!
                    i64 best_d2 = INF64;
                    for (const SeenBuilding& b : buildings_) {
                        if (b.type == B_WALL) continue;
                        const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                        if (d2 <= standoff * standoff && d2 < best_d2) {
                            best_d2 = d2;
                            stop_b = &b;
                        }
                    }
                }
                if (stop_b) {
                    const i64 d_edge = isqrt(rect_dist2(stop_b->x, stop_b->y, stop_b->size, x(), y()));
                    const i64 bcx = stop_b->x * cell_ + stop_b->size * cell_ / 2;
                    const i64 bcy = stop_b->y * cell_ + stop_b->size * cell_ / 2;
                    if (d_edge <= standoff && shot_clear(x(), y(), bcx, bcy, false, stop_b->id)) {
                        // In snipe mode, back up slightly if we drifted closer than standoff - 500!
                        if (p_snipe_ && d_edge < standoff - 450) {
                            const i64 dx = x() - bcx, dy = y() - bcy;
                            const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                            plan_mx_ = std::clamp(x() + dx * 1200 / d, cell_, (W_ - 1) * cell_);
                            plan_my_ = std::clamp(y() + dy * 1200 / d, cell_, (H_ - 1) * cell_);
                            has_planned_move_ = true;
                            a.set("move", sj::ints({plan_mx_, plan_my_}));
                            hold_pos = true;
                        } else {
                            has_planned_move_ = false;
                            a.set("move", sj::Value::null());
                            hold_pos = true;
                        }
                    }
                }
            }

            if (!hold_pos) {
                i64 mx = x(), my = y();
                if (has_obj_pt || p_avoid_walls_) {
                    std::vector<char> blk = build_obstacle_grid(p_avoid_walls_, !p_avoid_.empty());
                    if (p_avoid_walls_) {
                        // Never mark the core itself as blocked so pathfinding reaches the core's face!
                        const int cs = R_.b[B_CORE].size;
                        for (int cy = R_.map.core_y; cy < R_.map.core_y + cs; ++cy)
                            for (int cx = R_.map.core_x; cx < R_.map.core_x + cs; ++cx)
                                blk[static_cast<size_t>(cy * W_ + cx)] = 0;
                    }
                    const std::vector<int>& fld =
                        get_cached_field(static_cast<int>(obj_x / cell_), static_cast<int>(obj_y / cell_), blk);
                    step_along_field(fld, blk, mx, my, blocker, is_mech);
                    if (mx == x() && my == y() && blocker < 0 && p_avoid_walls_) {
                        // All routes sealed by walls -> fall back to breaching through!
                        step_along_field(to_core_, rocks_, mx, my, blocker, is_mech);
                    }
                } else {
                    step_along_field(to_core_, rocks_, mx, my, blocker, is_mech);
                }
                // For mech blocked by a building: step directly to nearest face of the blocker so hammer is unblocked!
                if (is_mech && blocker >= 0) {
                    if (const SeenBuilding* bb = find_building_by_id(blocker)) {
                        const auto [nx, ny] = rect_nearest(bb->x, bb->y, bb->size, x(), y());
                        mx = nx;
                        my = ny;
                    }
                } else if (p_spread_ > 0 && blocker < 0 && core_dist2(x(), y()) > 4000LL * 4000LL) {
                    // Anti-mine / anti-bomb lateral formation spread!
                    const int lane = (self_id_ % 5) - 2;
                    const i64 sy = std::clamp(my + lane * (p_spread_ / 2), cell_, (H_ - 1) * cell_);
                    if (!ground_circle_blocked(mx, sy, R_.u[unit_].radius)) my = sy;
                }
                plan_mx_ = mx;
                plan_my_ = my;
                has_planned_move_ = true;
                a.set("move", sj::ints({mx, my}));
            }
        }

        // 2. Choose best shot (buildings & core vs enemy defenders)
        ShotPlan best;
        i64 best_sc = -INF64;

        // First: if focus_core and core is reachable (and not blocked for mech), smash core!
        if (const SeenBuilding* core = find_building_by_id(0)) {
            const ShotPlan sp = compute_shot_at_building(*core);
            if (sp.valid && sp.fire) {
                // For ground shells, check if a wall blocks the shot to core -> if so, we actually hit that wall!
                int hit_b = -1;
                if (!is_mech && !shot_clear(x(), y(), core_cx_, core_cy_, true, 0, &hit_b)) {
                    // Building `hit_b` blocks core -> score hitting `hit_b` very high instead
                    if (const SeenBuilding* hb = find_building_by_id(hit_b)) {
                        const ShotPlan hsp = compute_shot_at_building(*hb);
                        if (hsp.valid) {
                            best = hsp;
                            best_sc = p_focus_core_ ? 900000 : 180000;
                        }
                    }
                } else {
                    best = sp;
                    best_sc = p_focus_core_ ? 1000000 : 350000;
                }
            }
        }

        // Priority explicit targets (p_targets_ and blocker)
        for (const SeenBuilding& b : buildings_) {
            const ShotPlan sp = compute_shot_at_building(b);
            if (!sp.valid) continue;
            i64 sc = 0;
            if (b.id == 0) sc = 350000;
            else if (std::find(p_targets_.begin(), p_targets_.end(), b.id) != p_targets_.end()) sc = 320000;
            else if (std::find(p_target_types_.begin(), p_target_types_.end(), b.type) != p_target_types_.end()) sc = 240000;
            else if (b.id == blocker) sc = is_mech ? 260000 : 190000;
            else if (b.type == B_AUTOCANNON || b.type == B_AT) sc = 160000;
            else if (b.type == B_INTERCEPTOR || b.type == B_AA) sc = 145000;
            else if (b.type == B_MISSILE) sc = 135000;
            else if (b.type == B_MG) sc = 110000;
            else sc = 55000;  // non-blocking wall

            // Bonus for low HP building (finishing blow removes turret DPS immediately!)
            sc += std::max(0, 300 - b.hp) * 120;
            sc -= isqrt(rect_dist2(b.x, b.y, b.size, x(), y())) / 2;

            // Check if another building blocks this shot for ranged ground units
            if (!is_mech && sp.fire) {
                int hit_b = -1;
                const i64 bcx = b.x * cell_ + b.size * cell_ / 2;
                const i64 bcy = b.y * cell_ + b.size * cell_ / 2;
                if (!shot_clear(x(), y(), bcx, bcy, true, b.id, &hit_b)) {
                    sc -= 40000;  // prefer unblocked turrets unless we have to shoot through a wall
                }
            }
            if (!sp.fire) sc -= 500000;
            if (sc > best_sc) {
                best_sc = sc;
                best = sp;
            }
        }

        // Enemy defending units (unless ignore_units)
        if (!p_ignore_units_) {
            for (const SeenUnit& u : seen_) {
                if (!u.enemy || u.type < 0) continue;
                const ShotPlan sp = compute_shot_at_unit(u);
                if (!sp.valid) continue;
                const int dmg = damage_table()[u.type];
                if (dmg <= 0) continue;
                i64 sc = 0;
                if (is_mech) {
                    // Mechs deal only 45 to units vs 150 to buildings -> only hammer units if no building in reach!
                    sc = 40000 + (u.type == U_TRUCK ? 25000 : 0) - dist_pt(x(), y(), u.x, u.y);
                } else {
                    const int stk = (u.hp + dmg - 1) / dmg;
                    sc = (120000LL / std::max(1, stk)) * p_unit_bias_ / 100;
                    if (u.type == U_TRUCK) sc += 75000;  // wipe fragile high-DPS defending gun_trucks fast!
                    else if (u.type == U_TANK) sc += 30000;
                    sc -= dist_pt(x(), y(), u.x, u.y) / 2;
                }
                if (!sp.fire) sc -= 500000;
                if (sc > best_sc) {
                    best_sc = sc;
                    best = sp;
                }
            }
        }

        emit_shot(best, a);
    }

    // ---- Program 6: ESCORT (Attacking Support Gun Trucks) -----------------------

    void act_escort(sj::Value& a) {
        write_attack_memory(a);

        while (route_idx_ < p_route_.size()) {
            const i64 wx = cell_center(p_route_[route_idx_].x);
            const i64 wy = cell_center(p_route_[route_idx_].y);
            if (dist2_pt(x(), y(), wx, wy) <= 2200LL * 2200LL) ++route_idx_;
            else break;
        }

        // 1. Movement
        i64 dodge_x = 0, dodge_y = 0;
        if (find_bomb_dodge(dodge_x, dodge_y)) {
            plan_mx_ = dodge_x;
            plan_my_ = dodge_y;
            has_planned_move_ = true;
            a.set("move", sj::ints({plan_mx_, plan_my_}));
        } else if (tick_ < p_go_tick_) {
            const i64 rx = p_has_rally_ ? p_rally_x_ : (p_route_.empty() ? spawn_x_ : cell_center(p_route_[0].x));
            const i64 ry = p_has_rally_ ? p_rally_y_ : (p_route_.empty() ? spawn_y_ : cell_center(p_route_[0].y));
            if (dist2_pt(x(), y(), rx, ry) <= 800LL * 800LL) {
                has_planned_move_ = false;
                a.set("move", sj::Value::null());
            } else {
                const std::vector<char> blk = build_obstacle_grid(false, !p_avoid_.empty());
                const std::vector<int>& fld = get_cached_field(static_cast<int>(rx / cell_), static_cast<int>(ry / cell_), blk);
                i64 mx = x(), my = y();
                int blocker = -1;
                step_along_field(fld, blk, mx, my, blocker, false);
                plan_mx_ = mx;
                plan_my_ = my;
                has_planned_move_ = true;
                a.set("move", sj::ints({mx, my}));
            }
        } else {
            // Find friendly frontline leader to follow (unless follow == "none" -> overwatch at last route cell!)
            const bool overwatch = (p_follow_ == "none");
            const int follow_type = overwatch ? -2 : find_name(U_NAMES, U_COUNT, p_follow_);
            const SeenUnit* leader = nullptr;
            if (!overwatch) {
                i64 best_lsc = -INF64;
                for (const SeenUnit& u : seen_) {
                    if (u.enemy || u.type < 0 || u.type == U_JET) continue;
                    if (follow_type >= 0) {
                        if (u.type != follow_type) continue;
                    } else {
                        if (u.type != U_TANK && u.type != U_MECH && u.type != U_CAR) continue;
                    }
                    const i64 d_me = dist_pt(x(), y(), u.x, u.y);
                    const i64 d_core = isqrt(core_dist2(u.x, u.y));
                    const i64 sc = -d_core - d_me / 2;
                    if (sc > best_lsc) {
                        best_lsc = sc;
                        leader = &u;
                    }
                }
            }

            i64 gx = core_cx_, gy = core_cy_;
            if (leader) {
                // Target a point `p_offset_` behind the leader (away from core)
                const i64 dx = leader->x - core_cx_, dy = leader->y - core_cy_;
                const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                gx = std::clamp(leader->x + dx * p_offset_ / d, cell_, (W_ - 1) * cell_);
                gy = std::clamp(leader->y + dy * p_offset_ / d, cell_, (H_ - 1) * cell_);
            } else if (route_idx_ < p_route_.size()) {
                gx = cell_center(p_route_[route_idx_].x);
                gy = cell_center(p_route_[route_idx_].y);
            } else if (overwatch && !p_route_.empty()) {
                gx = cell_center(p_route_.back().x);
                gy = cell_center(p_route_.back().y);
            } else if (overwatch && p_has_rally_) {
                gx = p_rally_x_;
                gy = p_rally_y_;
            }

            // Safety check: don't walk closer than safe standoff to an enemy ground turret!
            const i64 safe_turret_d = (p_standoff_ >= 0) ? p_standoff_
                                                         : (weapon_ == B_MISSILE ? 9600 : (weapon_ == B_INTERCEPTOR ? 8500 : 8400));
            const SeenBuilding* danger_t = nullptr;
            i64 danger_d2 = INF64;
            for (const SeenBuilding& b : buildings_) {
                if (b.type == B_AT || b.type == B_AUTOCANNON || b.type == B_MG) {
                    const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                    if (d2 < danger_d2) {
                        danger_d2 = d2;
                        danger_t = &b;
                    }
                }
            }

            if (danger_t && (!leader || p_keep_safe_) && danger_d2 < safe_turret_d * safe_turret_d) {
                // Back off slightly outside enemy turret fire
                const i64 bx = danger_t->x * cell_ + danger_t->size * cell_ / 2;
                const i64 by = danger_t->y * cell_ + danger_t->size * cell_ / 2;
                const i64 dx = x() - bx, dy = y() - by;
                const i64 d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
                plan_mx_ = std::clamp(x() + dx * 1500 / d, cell_, (W_ - 1) * cell_);
                plan_my_ = std::clamp(y() + dy * 1500 / d, cell_, (H_ - 1) * cell_);
                has_planned_move_ = true;
                a.set("move", sj::ints({plan_mx_, plan_my_}));
            } else if (dist2_pt(x(), y(), gx, gy) <= 600LL * 600LL) {
                has_planned_move_ = false;
                a.set("move", sj::Value::null());
            } else {
                const std::vector<char> blk = build_obstacle_grid(true, !p_avoid_.empty());
                const std::vector<int>& fld = get_cached_field(static_cast<int>(gx / cell_), static_cast<int>(gy / cell_), blk);
                i64 mx = x(), my = y();
                int blocker = -1;
                step_along_field(fld, blk, mx, my, blocker, false);
                plan_mx_ = mx;
                plan_my_ = my;
                has_planned_move_ = true;
                a.set("move", sj::ints({mx, my}));
            }
        }

        // 2. Fire / Intercept
        if (weapon_ == B_INTERCEPTOR) {
            run_interceptor(a);
        } else {
            // Shoot enemy defending units (prioritizing jets with bombs, autocannon/aa/missile trucks, tanks!)
            const ShotPlan sp = pick_best_defense_shot();
            if (sp.valid) {
                emit_shot(sp, a);
            } else if (building_damage() > 0) {
                // If AT truck escort has no units to shoot, shoot buildings!
                ShotPlan best_b;
                i64 bd2 = INF64;
                for (const SeenBuilding& b : buildings_) {
                    const ShotPlan bsp = compute_shot_at_building(b);
                    if (!bsp.valid) continue;
                    const i64 d2 = rect_dist2(b.x, b.y, b.size, x(), y());
                    if (d2 < bd2) {
                        bd2 = d2;
                        best_b = bsp;
                    }
                }
                emit_shot(best_b, a);
            }
        }
    }

    // ---- Program 7: SCOUT (Mine Sweeper & Recon Cars) ---------------------------

    void act_scout(sj::Value& a) {
        write_attack_memory(a);

        while (route_idx_ < p_route_.size()) {
            const i64 wx = cell_center(p_route_[route_idx_].x);
            const i64 wy = cell_center(p_route_[route_idx_].y);
            if (dist2_pt(x(), y(), wx, wy) <= 1500LL * 1500LL) ++route_idx_;
            else break;
        }

        i64 dodge_x = 0, dodge_y = 0;
        if (find_bomb_dodge(dodge_x, dodge_y)) {
            plan_mx_ = dodge_x;
            plan_my_ = dodge_y;
            has_planned_move_ = true;
            a.set("move", sj::ints({plan_mx_, plan_my_}));
        } else if (tick_ < p_go_tick_) {
            has_planned_move_ = false;
            a.set("move", sj::Value::null());
        } else {
            i64 mx = x(), my = y();
            int blocker = -1;
            if (route_idx_ < p_route_.size()) {
                const Cell& wp = p_route_[route_idx_];
                const std::vector<char> blk = build_obstacle_grid(false, false);
                const std::vector<int>& fld = get_cached_field(wp.x, wp.y, blk);
                step_along_field(fld, blk, mx, my, blocker, false);
            } else {
                step_along_field(to_core_, rocks_, mx, my, blocker, false);
            }
            if (p_sweep_ > 0) {
                // Zigzag laterally to sweep a wider lane for hidden mines!
                const int phase = static_cast<int>((tick_ / 12) % 4);
                const i64 lat = (phase == 1) ? p_sweep_ : ((phase == 3) ? -p_sweep_ : 0);
                my = std::clamp(my + lat, cell_, (H_ - 1) * cell_);
            }
            plan_mx_ = mx;
            plan_my_ = my;
            has_planned_move_ = true;
            a.set("move", sj::ints({mx, my}));
        }

        // Shoot nearest enemy car/truck or blocking building while sweeping!
        ShotPlan best = pick_best_defense_shot();
        if (!best.valid || !best.fire) {
            for (const SeenBuilding& b : buildings_) {
                const ShotPlan bsp = compute_shot_at_building(b);
                if (bsp.valid && bsp.fire) {
                    best = bsp;
                    break;
                }
            }
        }
        emit_shot(best, a);
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    bool unit = false;
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--unit") unit = true;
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
                std::cerr << "init error: " << ex.what() << "\n";
            }
            std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        } else if (t == "obs") {
            sj::Value act = sj::Value::object();
            try {
                if (const sj::Value* obs = msg.find("obs")) act = brain.act(*obs);
            } catch (const std::exception& ex) {
                std::cerr << "obs error: " << ex.what() << "\n";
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
