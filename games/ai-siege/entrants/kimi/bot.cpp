// AI Siege unit & turret program library (protocol siege-unit-1).
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

inline i64 sq(i64 v) { return v * v; }
inline i64 dist2(i64 ax, i64 ay, i64 bx, i64 by) { const i64 dx = ax - bx, dy = ay - by; return dx * dx + dy * dy; }
inline i64 idist(i64 ax, i64 ay, i64 bx, i64 by) { return isqrt(dist2(ax, ay, bx, by)); }
inline i64 clampi(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }

int exact_angle(i64 dx, i64 dy) {
    if (dx == 0 && dy == 0) return 0;
    const double r = std::atan2(static_cast<double>(dy), static_cast<double>(dx)) * 57.29577951308232;
    const int a = ((static_cast<int>(std::lround(r)) % 360) + 360) % 360;
    int best = a;
    i64 best_dot = LLONG_MIN;
    for (int k = -3; k <= 3; ++k) {
        const int ang = (a + k + 360) % 360;
        const i64 dot = dx * cos_deg(ang) + dy * sin_deg(ang);
        if (dot > best_dot) { best_dot = dot; best = ang; }
    }
    return best;
}

void aim_vec(i64 dx, i64 dy, i64 speed, i64& vx, i64& vy) {
    const i64 d2 = dx * dx + dy * dy;
    if (d2 == 0) { vx = speed; vy = 0; return; }
    auto comp = [speed, d2](i64 delta) {
        const i64 scaled = delta * speed;
        const i64 m = isqrt(scaled * scaled / d2);
        return delta < 0 ? -m : m;
    };
    vx = comp(dx);
    vy = comp(dy);
}

void jet_vec(i64 dx, i64 dy, i64 speed, i64& vx, i64& vy) {
    aim_vec(dx, dy, speed, vx, vy);
    if (vx * vx + vy * vy <= (speed - 1) * (speed - 1)) {
        i64& major = std::abs(vx) >= std::abs(vy) ? vx : vy;
        major += major < 0 ? -1 : 1;
    }
}

void step_air_vel(i64& vx, i64& vy, i64 dx, i64 dy, i64 throttle, i64 limit, const UnitRule& rule) {
    if (vx * vx + vy * vy > limit * limit) jet_vec(vx, vy, limit, vx, vy);
    if (dx == 0 && dy == 0) { dx = vx; dy = vy; }
    const i64 target = std::min(throttle, limit);
    i64 tx, ty;
    jet_vec(dx, dy, target, tx, ty);
    auto norm2 = [](i64 x, i64 y) { return x * x + y * y; };
    const i64 accel2 = rule.accel * rule.accel;
    if (norm2(tx - vx, ty - vy) <= accel2) { vx = tx; vy = ty; return; }
    const i64 max2 = std::max(norm2(vx, vy), target * target);
    const bool behind = vx * dx + vy * dy < 0;
    const i64 turn = vx * dy - vy * dx < 0 ? -1 : 1;
    for (i64 a = rule.accel; a > 0; --a) {
        i64 ax, ay;
        aim_vec(tx - vx, ty - vy, a, ax, ay);
        i64 nx = vx + ax, ny = vy + ay;
        if (norm2(nx, ny) < rule.min_speed * rule.min_speed) jet_vec(nx, ny, rule.min_speed, nx, ny);
        if (norm2(nx, ny) > max2 || norm2(nx - vx, ny - vy) > accel2) continue;
        if (behind) {
            const i64 progress = turn * (vx * ny - vy * nx);
            if (progress < 0 || (progress == 0 && norm2(nx, ny) >= norm2(vx, vy))) break;
        }
        vx = nx; vy = ny; return;
    }
    if (!behind) return;
    const i64 speed = std::max(rule.min_speed, isqrt(norm2(vx, vy)));
    for (i64 a = rule.accel; a > 0; --a) {
        i64 ax, ay, nx, ny;
        aim_vec(-turn * vy, turn * vx, a, ax, ay);
        jet_vec(vx + ax, vy + ay, speed, nx, ny);
        if (norm2(nx, ny) > max2 || norm2(nx - vx, ny - vy) > accel2 || turn * (vx * ny - vy * nx) <= 0) continue;
        vx = nx; vy = ny; return;
    }
}

struct SeenU {
    int id = 0, type = -1, hp = 1, cool = 0, mod = -1;
    bool enemy = false, bomb = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
};

struct SeenB {
    int id = 0, type = -1, x = 0, y = 0, size = 1, hp = 1;
    bool enemy = false;
};

struct TgtPt { int id = 0; i64 x = 0, y = 0; };

class Brain {
public:
    void init(const sj::Value& msg) {
        const sj::Value* rv = msg.find("rules");
        if (rv) R_ = Rules::from_json(*rv);
        const sj::Value* sv = msg.find("self");
        if (sv) self0_ = *sv;
        const std::string type = self0_.get_string("type", "tank");
        unit_ = find_name(U_NAMES, U_COUNT, type);
        const int btype = find_name(B_NAMES, B_COUNT, type);
        turret_ = (btype >= 0 && is_turret(btype));
        if (turret_) weapon_ = btype;
        else if (unit_ >= 0) weapon_ = find_name(B_NAMES, B_COUNT, self0_.get_string("module", ""));
        attack_ = self0_.get_string("side", turret_ ? "defense" : "defense") == "attack";
        my_seat_ = static_cast<int>(self0_.get_int("seat", turret_ ? 0 : -1));
        prog_ = self0_.get_string("program", "default");
        id_ = static_cast<int>(self0_.get_int("id", 0));
        sx_ = self0_.get_int(turret_ ? "cx" : "x", 0);
        sy_ = self0_.get_int(turret_ ? "cy" : "y", 0);
        spawn_x_ = sx_; spawn_y_ = sy_;
        W_ = R_.map.w; H_ = R_.map.h;
        cell_ = R_.cell;
        rocks_.assign(static_cast<size_t>(W_ * H_), 0);
        for (const Rect& r : R_.map.rocks)
            for (int y = std::max(0, r.y0); y < std::min(H_, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W_, r.x1); ++x)
                    rocks_[static_cast<size_t>(y * W_ + x)] = 1;
        rock_adj_.assign(static_cast<size_t>(W_ * H_), 0);
        for (int y = 0; y < H_; ++y)
            for (int x = 0; x < W_; ++x)
                if (rocks_[static_cast<size_t>(y * W_ + x)]) {
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, ny = y + dy;
                            if (nx >= 0 && ny >= 0 && nx < W_ && ny < H_)
                                rock_adj_[static_cast<size_t>(ny * W_ + nx)] = 1;
                        }
                }
        for (const Rect& p : R_.map.peaks)
            pk_u_.push_back({p.x0 * cell_, p.y0 * cell_, p.x1 * cell_, p.y1 * cell_});
        // Peak clearance lookup grid at 500-unit spacing, origin -4000.
        pk_gw_ = (W_ * cell_ + 8000) / 500;
        pk_gh_ = (H_ * cell_ + 8000) / 500;
        if (!pk_u_.empty()) {
            pk_clr_.assign(static_cast<size_t>(pk_gw_ * pk_gh_), 255);
            for (int gy = 0; gy < pk_gh_; ++gy) {
                const i64 py = -4000 + gy * 500 + 250;
                for (int gx = 0; gx < pk_gw_; ++gx) {
                    const i64 px = -4000 + gx * 500 + 250;
                    i64 best = 1000000;
                    for (const auto& r : pk_u_) {
                        const i64 dx = std::max<i64>({r.x0 - px, 0, px - r.x1});
                        const i64 dy = std::max<i64>({r.y0 - py, 0, py - r.y1});
                        const i64 d2 = dx * dx + dy * dy;
                        if (d2 == 0) { best = 0; break; }
                        best = std::min(best, isqrt(d2));
                    }
                    pk_clr_[static_cast<size_t>(gy * pk_gw_ + gx)] = static_cast<uint8_t>(std::min<i64>(255, best / 10));
                }
            }
        }
        air_ok_.assign(static_cast<size_t>(W_ * H_), 1);
        if (!pk_u_.empty()) {
            for (int y = 0; y < H_; ++y)
                for (int x = 0; x < W_; ++x) {
                    const i64 px = x * cell_ + cell_ / 2, py = y * cell_ + cell_ / 2;
                    bool ok = true;
                    for (const auto& r : pk_u_) {
                        const i64 dx = std::max<i64>({r.x0 - px, 0, px - r.x1});
                        const i64 dy = std::max<i64>({r.y0 - py, 0, py - r.y1});
                        if (dx * dx + dy * dy < 1350 * 1350) { ok = false; break; }
                    }
                    air_ok_[static_cast<size_t>(y * W_ + x)] = ok ? 1 : 0;
                }
        }
        parse_params();
        g_arr_.assign(static_cast<size_t>(W_ * H_), 0);
        par_arr_.assign(static_cast<size_t>(W_ * H_), -1);
        state_arr_.assign(static_cast<size_t>(W_ * H_), 0);
        pen_arr_.assign(static_cast<size_t>(W_ * H_), 0);
        occ_arr_.assign(static_cast<size_t>(W_ * H_), -1);
        field_.assign(static_cast<size_t>(W_ * H_), -1);
        bfs_q_.reserve(static_cast<size_t>(W_ * H_));
        ready_ = true;
    }

    std::string act(const sj::Value& obs) {
        act_.clear();
        act_.reserve(384);
        if (!ready_) return "{}";
        tick_ = obs.get_int("tick", 0);
        end_tick_ = obs.get_int("endTick", R_.battle_ticks);
        const sj::Value* so = obs.find("self");
        if (!so) return "{}";
        sx_ = so->get_int(turret_ ? "cx" : "x", sx_);
        sy_ = so->get_int(turret_ ? "cy" : "y", sy_);
        svx_ = so->get_int("vx", 0);
        svy_ = so->get_int("vy", 0);
        s_aim_ = static_cast<int>(so->get_int("aim", turret_ ? 180 : 0));
        s_cd_ = static_cast<int>(so->get_int("cooldown", 0));
        s_hp_ = static_cast<int>(so->get_int("hp", 100));
        s_range_ = so->get_int("range", 6500);
        s_shot_ = so->get_int("shotSpeed", 800);
        s_turn_ = so->get_int("turnDeg", 0);
        s_speedlim_ = so->get_int("speedLimit", R_.u[std::max(0, unit_)].speed);
        s_bomb_ = so->find("bomb") && so->find("bomb")->is_bool() && so->find("bomb")->b;
        s_thr_ = so->get_int("throttle", 150);
        build_left_ = static_cast<int>(so->get_int("buildLeft", 0));
        priority_ = so->get_string("priority", "nearest");
        obs_proj_ = obs.find("projectiles");
        read_obs(*so, obs);
        if (turret_) turret_act();
        else if (unit_ == U_JET) jet_act(guard_mode());
        else if (unit_ == U_MECH) mech_act(guard_mode());
        else ground_act(guard_mode());
        return "{" + act_ + "}";
    }

private:
    Rules R_;
    sj::Value self0_;
    bool ready_ = false, turret_ = false, attack_ = false;
    int unit_ = -1, weapon_ = -1, my_seat_ = 0, id_ = 0;
    std::string prog_, priority_, act_;
    i64 tick_ = 0, end_tick_ = 2700, cell_ = 1000;
    i64 sx_ = 0, sy_ = 0, svx_ = 0, svy_ = 0, spawn_x_ = 0, spawn_y_ = 0;
    i64 s_range_ = 6500, s_shot_ = 800, s_turn_ = 0, s_speedlim_ = 250;
    int s_aim_ = 0, s_cd_ = 0, s_hp_ = 100, s_thr_ = 150, build_left_ = 0;
    bool s_bomb_ = false;
    int W_ = 64, H_ = 40;
    std::vector<char> rocks_, rock_adj_, air_ok_;
    struct URect { i64 x0, y0, x1, y1; };
    std::vector<URect> pk_u_;
    std::vector<uint8_t> pk_clr_;
    int pk_gw_ = 0, pk_gh_ = 0;

    std::vector<SeenU> seen_;
    std::vector<SeenB> blds_;
    std::vector<int> dirty_cells_;

    // params (parsed once)
    std::vector<std::pair<i64, i64>> via_;
    i64 goal_x_ = 0, goal_y_ = 0, post_x_ = 0, post_y_ = 0;
    bool has_post_ = false, has_goal_ = false;
    std::vector<TgtPt> targets_;
    uint32_t cleared_mask_ = 0;
    i64 leash_ = 18000, standoff_ = 4200, orbit_r_ = 5200, wp_r_g_ = 2300, wp_r_a_ = 3400;
    int drop_val_ = 120;
    bool drop_core_ = false, focus_core_ = false, keep_moving_ = false, no_via_done_ = false;

    // path state
    size_t via_idx_ = 0;
    std::vector<int> path_cells_;
    size_t path_pos_ = 0;
    i64 last_plan_tick_ = -1000, plan_goal_x_ = -1, plan_goal_y_ = -1;
    i64 last_sent_mx_ = -1, last_sent_my_ = -1, last_sent_thr_ = -1;
    bool has_last_move_ = false;
    int field_goal_cell_ = -1;
    int field_root_ = -1;
    std::vector<int> g_arr_, par_arr_, state_arr_, pen_arr_, field_, bfs_q_;
    std::vector<int> occ_arr_;

    // last reported enemy from inbox / memory
    i64 heard_x_ = 0, heard_y_ = 0, heard_tick_ = -100000;
    // last position for stuck detection
    i64 stuck_x_ = 0, stuck_y_ = 0;
    i64 stuck_since_ = 0;

    bool guard_mode() const {
        if (prog_ == "guard" || prog_ == "defend" || prog_ == "garrison") return true;
        if (attack_) return false;
        return true;
    }

    static i64 rect_dist2_u(int bx, int by, int size, i64 cell, i64 px, i64 py) {
        const i64 x0 = bx * cell, x1 = (bx + size) * cell, y0 = by * cell, y1 = (by + size) * cell;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }
    i64 core_rect_d2(i64 px, i64 py) const {
        return rect_dist2_u(R_.map.core_x, R_.map.core_y, R_.b[B_CORE].size, cell_, px, py);
    }
    i64 rect_dist_u(i64 x0, i64 y0, i64 x1, i64 y1, i64 px, i64 py) const {
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return isqrt(dx * dx + dy * dy);
    }
    i64 pk_clear_at(i64 x, i64 y) const {
        if (pk_clr_.empty()) return 100000;
        const int gx = static_cast<int>(clampi((x + 4000) / 500, 0, pk_gw_ - 1));
        const int gy = static_cast<int>(clampi((y + 4000) / 500, 0, pk_gh_ - 1));
        return static_cast<i64>(pk_clr_[static_cast<size_t>(gy * pk_gw_ + gx)]) * 10;
    }

    void parse_params() {
        const sj::Value* p = self0_.find("params");
        goal_x_ = (R_.map.core_x + 1.5) * cell_;
        goal_y_ = (R_.map.core_y + 1.5) * cell_;
        if (!p || !p->is_object()) return;
        if (const sj::Value* v = p->find("via"); v && v->is_array()) {
            for (const auto& pt : v->a)
                if (pt.is_array() && pt.a.size() >= 2) {
                    const i64 x = pt.a[0].get_int("", 0); (void)x;
                    i64 cx = 0, cy = 0;
                    if (pt.a[0].as_int(cx) && pt.a[1].as_int(cy))
                        via_.push_back({(cx + 0) * cell_ + cell_ / 2, cy * cell_ + cell_ / 2});
                }
        }
        auto read_pt = [&](const char* key, i64& ox, i64& oy) {
            const sj::Value* v = p->find(key);
            if (v && v->is_array() && v->a.size() >= 2) {
                i64 x = 0, y = 0;
                if (v->a[0].as_int(x) && v->a[1].as_int(y)) {
                    ox = x * cell_ + cell_ / 2; oy = y * cell_ + cell_ / 2; return true;
                }
            }
            return false;
        };
        i64 gx, gy;
        if (read_pt("goal", gx, gy)) { goal_x_ = gx; goal_y_ = gy; has_goal_ = true; }
        if (read_pt("post", gx, gy)) { post_x_ = gx; post_y_ = gy; has_post_ = true; }
        if (!has_post_) { if (guard_mode()) { post_x_ = goal_x_; post_y_ = goal_y_; } else { post_x_ = spawn_x_; post_y_ = spawn_y_; } }
        if (const sj::Value* tl = p->find("targets"); tl && tl->is_array()) {
            for (const auto& t : tl->a) {
                if (!t.is_array() || t.a.size() < 2) continue;
                i64 a = 0, b = 0, c = 0;
                TgtPt tp;
                if (t.a.size() >= 3) {
                    t.a[0].as_int(a); t.a[1].as_int(b); t.a[2].as_int(c);
                    tp.id = static_cast<int>(a);
                    tp.x = b * cell_ + cell_ / 2; tp.y = c * cell_ + cell_ / 2;
                } else {
                    t.a[0].as_int(a); t.a[1].as_int(b);
                    tp.x = a * cell_ + cell_ / 2; tp.y = b * cell_ + cell_ / 2;
                }
                targets_.push_back(tp);
            }
        }
        leash_ = p->get_int("leash", 18) * cell_;
        standoff_ = p->get_int("standoff", 4200);
        orbit_r_ = p->get_int("orbit_r", 5200);
        drop_val_ = static_cast<int>(p->get_int("drop_val", 120));
        drop_core_ = p->find("drop_core") && p->find("drop_core")->is_bool() && p->find("drop_core")->b;
        focus_core_ = p->find("focus_core") && p->find("focus_core")->is_bool() && p->find("focus_core")->b;
        keep_moving_ = p->find("keep_moving") && p->find("keep_moving")->is_bool() && p->find("keep_moving")->b;
        if (const sj::Value* r = p->find("radius")) {
            int64_t rv = 0;
            if (r->as_int(rv)) leash_ = rv * cell_;
        }
    }

    void read_obs(const sj::Value& so, const sj::Value& obs) {
        seen_.clear();
        blds_.clear();
        for (int c : dirty_cells_) occ_arr_[static_cast<size_t>(c)] = -1;
        dirty_cells_.clear();
        const std::string my_side = turret_ ? "defense" : so.get_string("side", "defense");
        if (const sj::Value* ul = obs.find("units"))
            for (const sj::Value& u : ul->a) {
                SeenU s;
                s.id = static_cast<int>(u.get_int("id", 0));
                s.type = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                s.hp = static_cast<int>(u.get_int("hp", 1));
                s.cool = static_cast<int>(u.get_int("cooldown", 0));
                s.enemy = u.get_string("side", "") != my_side;
                s.bomb = u.find("bomb") && u.find("bomb")->is_bool() && u.find("bomb")->b;
                s.x = u.get_int("x", 0); s.y = u.get_int("y", 0);
                s.vx = u.get_int("vx", 0); s.vy = u.get_int("vy", 0);
                s.mod = find_name(B_NAMES, B_COUNT, u.get_string("module", ""));
                seen_.push_back(s);
            }
        if (const sj::Value* bl = obs.find("buildings"))
            for (const sj::Value& b : bl->a) {
                SeenB v;
                v.id = static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                v.hp = static_cast<int>(b.get_int("hp", 1));
                v.enemy = v.type == B_CORE || static_cast<int>(b.get_int("seat", -1)) != my_seat_;
                blds_.push_back(v);
                if (!turret_ && unit_ == U_MECH) {
                    for (int yy = std::max(0, v.y); yy < std::min(H_, v.y + v.size); ++yy)
                        for (int xx = std::max(0, v.x); xx < std::min(W_, v.x + v.size); ++xx) {
                            const int c = yy * W_ + xx;
                            if (occ_arr_[static_cast<size_t>(c)] < 0) dirty_cells_.push_back(c);
                            occ_arr_[static_cast<size_t>(c)] = v.id;  // last id (for blocking we only need occupied)
                        }
                }
            }
        heard_tick_ = -100000;
        if (!turret_ && guard_mode()) {
            if (const sj::Value* inb = obs.find("inbox")) {
                int best_id = INT_MAX;
                for (const auto& m : inb->a) {
                    i64 ex = 0, ey = 0;
                    if (parse_report(m.get_string("text", ""), ex, ey)) {
                        const int from = static_cast<int>(m.get_int("from", 0));
                        if (heard_tick_ < 0 || from < best_id) {
                            heard_tick_ = tick_; best_id = from; heard_x_ = ex; heard_y_ = ey;
                        }
                    }
                }
            }
        }
    }

    // Output helpers (JSON inside act object)
    void kv_sep() { if (!act_.empty()) act_.push_back(','); }
    void put_bool(const char* k, bool v) { kv_sep(); act_ += '"'; act_ += k; act_ += "\":"; act_ += v ? "true" : "false"; }
    void put_int(const char* k, i64 v) { kv_sep(); act_ += '"'; act_ += k; act_ += "\":"; act_ += std::to_string(v); }
    void put_layer(bool air) { kv_sep(); act_ += "\"layer\":\""; act_ += air ? "air" : "ground"; act_.push_back('"'); }
    void put_pt(const char* k, i64 x, i64 y) {
        kv_sep(); act_ += '"'; act_ += k; act_ += "\":["; act_ += std::to_string(x); act_.push_back(','); act_ += std::to_string(y); act_.push_back(']');
    }
    void clamp_aim(i64& ax, i64& ay) const {
        ax = clampi(ax, -R_.air_margin, W_ * cell_ + R_.air_margin);
        ay = clampi(ay, -R_.air_margin, H_ * cell_ + R_.air_margin);
    }
    void set_move(i64 mx, i64 my, i64 thr = -1) {
        mx = clampi(mx, 0, W_ * cell_); my = clampi(my, 0, H_ * cell_);
        if (!has_last_move_ || std::abs(mx - last_sent_mx_) > 120 || std::abs(my - last_sent_my_) > 120) {
            put_pt("move", mx, my);
            last_sent_mx_ = mx; last_sent_my_ = my; has_last_move_ = true;
        }
        if (thr >= 0 && thr != s_thr_) {
            put_int("throttle", thr);
            last_sent_thr_ = thr;
        }
    }
    void set_air_move(i64 mx, i64 my, i64 thr) {
        mx = clampi(mx, -R_.air_margin, W_ * cell_ + R_.air_margin);
        my = clampi(my, -R_.air_margin, H_ * cell_ + R_.air_margin);
        if (!has_last_move_ || std::abs(mx - last_sent_mx_) > 200 || std::abs(my - last_sent_my_) > 200) {
            put_pt("move", mx, my);
            last_sent_mx_ = mx; last_sent_my_ = my; has_last_move_ = true;
        }
        if (thr >= 150 && thr != s_thr_) put_int("throttle", thr);
    }

    // True if line segment (x0,y0)-(x1,y1) crosses no rock cell (and optionally no building rect).
    bool rock_los(i64 x0, i64 y0, i64 x1, i64 y1) const {
        const i64 dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
        const int n = static_cast<int>(std::max(dx, dy) / 250) + 1;
        for (int i = 0; i <= n; ++i) {
            const i64 x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * i / n;
            const int gx = static_cast<int>(x / cell_), gy = static_cast<int>(y / cell_);
            if (gx < 0 || gy < 0 || gx >= W_ || gy >= H_) return false;
            if (rocks_[static_cast<size_t>(gy * W_ + gx)]) return false;
        }
        return true;
    }

    // Segment vs rect interior overlap (shrunk slightly to avoid grazing tolerance issues).
    static bool seg_hits_rect(i64 x0, i64 y0, i64 x1, i64 y1, i64 rx0, i64 ry0, i64 rx1, i64 ry1) {
        // Liang-Barsky clip
        const i64 dx = x1 - x0, dy = y1 - y0;
        // Use double for t parameters (few rects, cheap).
        const double ddx = static_cast<double>(dx), ddy = static_cast<double>(dy);
        double t0 = 0.0, t1 = 1.0;
        const double p[4] = {-ddx, ddx, -ddy, ddy};
        const double q[4] = {static_cast<double>(x0 - rx0), static_cast<double>(rx1 - x0),
                             static_cast<double>(y0 - ry0), static_cast<double>(ry1 - y0)};
        for (int i = 0; i < 4; ++i) {
            if (p[i] == 0.0) { if (q[i] < 0.0) return false; }
            else {
                const double r = q[i] / p[i];
                if (p[i] < 0.0) { if (r > t1) return false; if (r > t0) t0 = r; }
                else { if (r < t0) return false; if (r < t1) t1 = r; }
            }
        }
        return t0 <= t1 && t1 > 0.0 && t0 < 1.0;
    }

    bool bld_los(i64 x0, i64 y0, i64 x1, i64 y1) const {
        for (const SeenB& b : blds_) {
            if (b.type == B_MINE) continue;
            const i64 bx0 = b.x * cell_ + 140, by0 = b.y * cell_ + 140;
            const i64 bx1 = (b.x + b.size) * cell_ - 140, by1 = (b.y + b.size) * cell_ - 140;
            if (seg_hits_rect(x0, y0, x1, y1, bx0, by0, bx1, by1)) return false;
        }
        return true;
    }

    static bool parse_report(const std::string& s, i64& ox, i64& oy) {
        if (s.size() < 7 || s[0] != 'e' || s[1] != ' ') return false;
        size_t i = 2;
        i64 x = 0, y = 0;
        bool any = false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { x = x * 10 + (s[i] - '0'); ++i; any = true; }
        if (!any || i >= s.size() || s[i] != ' ') return false;
        ++i; any = false;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') { y = y * 10 + (s[i] - '0'); ++i; any = true; }
        if (!any) return false;
        ox = x; oy = y; return true;
    }

    // Exact replica of engine hammer_blocked (using visible buildings which cover whole 1500 range).
    bool hammer_blocked(i64 tx, i64 ty) const {
        const i64 cell = cell_, dx = tx - sx_, dy = ty - sy_;
        auto crosses = [cell](i64 a, i64 da, i64 b, i64 db, i64 lo_a, i64 lo_b) {
            const i64 span = std::abs(da);
            const i64 step = da > 0 ? lo_a - a : a - (lo_a + cell);
            if (step < 0 || step >= span) return false;
            const i64 offset = (b - lo_b) * span + db * step;
            return offset >= 0 && offset <= cell * span;
        };
        const int x0 = static_cast<int>((std::min(sx_, tx) - 1) / cell);
        const int y0 = static_cast<int>((std::min(sy_, ty) - 1) / cell);
        const int x1 = std::min(W_ - 1, static_cast<int>(std::max(sx_, tx) / cell));
        const int y1 = std::min(H_ - 1, static_cast<int>(std::max(sy_, ty) / cell));
        for (int gy = std::max(0, y0); gy <= y1; ++gy) {
            for (int gx = std::max(0, x0); gx <= x1; ++gx) {
                if (!rocks_[static_cast<size_t>(gy * W_ + gx)] && occ_arr_[static_cast<size_t>(gy * W_ + gx)] < 0) continue;
                if (crosses(sx_, dx, sy_, dy, gx * cell, gy * cell) ||
                    crosses(sy_, dy, sx_, dx, gy * cell, gx * cell)) return true;
            }
        }
        return false;
    }

    // ---- weapon fire control ----

    int dmg_unit(int ut) const {
        if (ut < 0 || ut >= U_COUNT) return 0;
        if (unit_ == U_TANK || unit_ == U_CAR) return R_.u[unit_].damage[ut];
        if (unit_ == U_JET) return R_.u[U_JET].damage[ut];
        if (unit_ == U_MECH) return R_.u[U_MECH].damage[ut];
        if (weapon_ >= 0) return R_.b[weapon_].damage[ut];
        return 0;
    }
    bool weapon_hits_air() const {
        if (unit_ == U_JET || unit_ == U_MECH || unit_ == U_TANK || unit_ == U_CAR) return false;
        return weapon_ >= 0 && R_.b[weapon_].damage[U_JET] > 0;
    }
    bool can_target_unit(const SeenU& u) const {
        if (!u.enemy || u.type < 0) return false;
        if (u.type == U_JET) return weapon_hits_air();
        return dmg_unit(u.type) > 0;
    }
    bool attack_can_hurt_buildings() const {
        if (!attack_) return false;
        if (unit_ == U_TANK) return true;
        return unit_ == U_TRUCK && weapon_ >= 0 && R_.b[weapon_].damage_building > 0;
    }

    void ballistic_shot(i64 tx, i64 ty, i64 vx, i64 vy, i64 mx0, i64 my0, i64 mvx, i64 mvy,
                        i64 range, i64 shot_sp, i64 turn_deg, int aim0, int cd0,
                        bool need_rock, bool need_bld, i64& out_ax, i64& out_ay, bool& out_fire) const {
        out_fire = false;
        out_ax = sx_; out_ay = sy_;
        i64 best_pre_score = LLONG_MIN;
        const int k_fire_min = std::max(0, cd0 - 1);
        const int k_end = k_fire_min <= 2 ? 2 : std::min(k_fire_min, 12);
        for (int k = k_fire_min; k <= k_end; ++k) {
            const bool try_fire = (k <= 2 && k >= k_fire_min);
            const i64 mxk = mx0 + mvx * (k + 1), myk = my0 + mvy * (k + 1);
            i64 px = tx + vx * (k + 1), py = ty + vy * (k + 1);
            i64 tf = 0;
            if (shot_sp > 0) {
                for (int it = 0; it < 3; ++it) {
                    const i64 d = idist(mxk, myk, px, py);
                    tf = d / shot_sp;
                    px = tx + vx * (k + 1 + tf);
                    py = ty + vy * (k + 1 + tf);
                }
            }
            i64 ddx = px - mxk, ddy = py - myk;
            const i64 d2 = ddx * ddx + ddy * ddy;
            if (d2 == 0) continue;
            const i64 maxr = range * 97 / 100;
            if (d2 > maxr * maxr) {
                const i64 d = isqrt(d2);
                ddx = ddx * maxr / d; ddy = ddy * maxr / d;
            }
            const i64 ax = mxk + ddx, ay = myk + ddy;
            if (ax == mxk && ay == myk) continue;
            if (dist2(mxk, myk, ax, ay) > range * range) continue;
            // Shell flies along ray to impact point px,py (clamped to max shell travel).
            const i64 pd = isqrt(d2);
            const i64 max_travel = range + 900;
            const i64 ex = pd > max_travel ? mxk + ddx * max_travel / maxr : px;
            const i64 ey = pd > max_travel ? myk + ddy * max_travel / maxr : py;
            if (need_rock && !rock_los(mxk, myk, ex, ey)) continue;
            if (need_bld && !bld_los(mxk, myk, ex, ey)) continue;

            bool aligned = true;
            int cur_aim = aim0, want_k = 0;
            if (turn_deg > 0) {
                for (int j = 0; j <= k; ++j) {
                    const i64 mjx = mx0 + mvx * (j + 1), mjy = my0 + mvy * (j + 1);
                    want_k = exact_angle(ax - mjx, ay - mjy);
                    int diff = angle_diff(cur_aim, want_k);
                    diff = static_cast<int>(clampi(diff, -turn_deg, turn_deg));
                    cur_aim = ((cur_aim + diff) % 360 + 360) % 360;
                }
                aligned = (cur_aim == want_k);
            }
            if (try_fire && aligned) {
                out_ax = ax; out_ay = ay; out_fire = true;
                return;
            }
            const int mis = turn_deg > 0 ? std::abs(angle_diff(cur_aim, want_k)) : 0;
            const i64 pscore = -mis * 1000LL - (try_fire ? 50000 : 0) - k * 100;
            if (pscore > best_pre_score) {
                best_pre_score = pscore;
                out_ax = ax; out_ay = ay;
            }
        }
        clamp_aim(out_ax, out_ay);
    }

    void put_gun_order(i64 ax, i64 ay, bool fire, bool air, int target_id = -1, bool missile = false) {
        put_bool("fire", fire);
        put_pt("aimAt", ax, ay);
        put_layer(air);
        if (missile && fire && target_id > 0) put_int("target", target_id);
    }

    void missile_shot(const SeenU& u, i64& ax, i64& ay, bool& ok) const {
        const i64 range = s_range_;
        ok = false;
        ax = u.x; ay = u.y;
        const int k = std::max(0, s_cd_ - 1);
        if (k > 2) {
            // Pre-aim toward target while reloading.
            i64 ddx = u.x - sx_, ddy = u.y - sy_;
            const i64 d = isqrt(ddx * ddx + ddy * ddy);
            const i64 maxr = range * 95 / 100;
            if (d > maxr && d > 0) { ddx = ddx * maxr / d; ddy = ddy * maxr / d; }
            ax = sx_ + ddx; ay = sy_ + ddy;
            clamp_aim(ax, ay);
            return;
        }
        const i64 mpx = sx_ + svx_ * (k + 1), mpy = sy_ + svy_ * (k + 1);
        i64 tdx = u.x + u.vx * (k + 1) - mpx, tdy = u.y + u.vy * (k + 1) - mpy;
        const i64 td = isqrt(tdx * tdx + tdy * tdy);
        if (td > range * 98 / 100) return;  // target center must be in range at fire tick
        // Lead modestly so missile initial heading is not too far off target.
        i64 lead_t = std::min<i64>(10, td / 380);
        i64 px = u.x + u.vx * (k + 1 + lead_t * 6 / 10), py = u.y + u.vy * (k + 1 + lead_t * 6 / 10);
        i64 adx = px - mpx, ady = py - mpy;
        const i64 ad2 = adx * adx + ady * ady;
        const i64 maxr = range * 96 / 100;
        if (ad2 > maxr * maxr) { const i64 d = isqrt(ad2); adx = adx * maxr / d; ady = ady * maxr / d; }
        ax = mpx + adx; ay = mpy + ady;
        clamp_aim(ax, ay);
        // Barrel alignment simulation
        int cur = s_aim_, want = 0;
        for (int j = 0; j <= k; ++j) {
            want = exact_angle(ax - (sx_ + svx_ * (j + 1)), ay - (sy_ + svy_ * (j + 1)));
            int diff = angle_diff(cur, want);
            cur = ((cur + static_cast<int>(clampi(diff, -s_turn_, s_turn_))) % 360 + 360) % 360;
        }
        ok = (cur == want);
    }

    void intercept_act() {
        build_brects();
        const sj::Value* rounds = nullptr;
        // obs projectiles pointer is stored in member during act? Pass via member ptr.
        rounds = obs_proj_;
        if (!rounds || s_cd_ > 3 || build_left_ > 0) return;
        const i64 cd_w = std::max<i64>(0, static_cast<i64>(s_cd_) - 1);
        if (cd_w > 2) return;
        const std::string enemy_side = attack_ ? "defense" : "attack";
        i64 best_score = LLONG_MIN;
        int best_id = -1;
        const i64 shot = R_.b[B_INTERCEPTOR].shot_speed;
        const i64 rng = s_range_ > 0 ? std::min<i64>(s_range_, 6400) : 6400;
        for (const sj::Value& p : rounds->a) {
            if (p.get_string("side", "") != enemy_side) continue;
            const sj::Value* lk = p.find("locked");
            if (lk && lk->is_bool() && lk->b) continue;
            const std::string kind = p.get_string("kind", "");
            if (kind != "bomb" && kind != "missile" && kind != "rocket") continue;
            const i64 px = p.get_int("x", 0), py = p.get_int("y", 0);
            const i64 vx = p.get_int("vx", 0), vy = p.get_int("vy", 0);
            const i64 k = cd_w;
            const i64 ppx = px + vx * k, ppy = py + vy * k;
            const i64 mxk = turret_ ? sx_ : sx_ + svx_ * (k + 1);
            const i64 myk = turret_ ? sy_ : sy_ + svy_ * (k + 1);
            const i64 d2 = dist2(mxk, myk, ppx, ppy);
            if (d2 > rng * rng) continue;
            const i64 fl = 1 + isqrt(std::max<i64>(0, d2 - 1)) / shot;
            const i64 ti = tick_ + k + fl;
            i64 score = 0;
            if (kind == "bomb") {
                const i64 imp = p.get_int("impactTick", 0);
                if (imp > 0 && ti > imp) continue;
                score = 3000000 + (imp > 0 ? (imp - ti) * 2000 : 0) - d2 / 20000;
            } else if (kind == "missile") {
                score = 1800000 - d2 / 20000;
                if (vx * (mxk - px) + vy * (myk - py) < 0 && d2 > 3500 * 3500) score -= 900000;
            } else {
                i64 rem_flight = 30;
                // Project rocket's velocity ray; find nearest building/core within 2500 of ray ahead of it -> burst estimate.
                const i64 cx0 = (R_.map.core_x + 1.5) * cell_, cy0 = (R_.map.core_y + 1.5) * cell_;
                auto chk_pt = [&](i64 tx, i64 ty) {
                    const i64 tnum = (tx - ppx) * vx + (ty - ppy) * vy;
                    if (tnum <= 0) return;
                    const i64 tt = tnum / std::max<i64>(1, isqrt(vx * vx + vy * vy));
                    const i64 fx = ppx + vx * tt, fy = ppy + vy * tt;
                    if (dist2(fx, fy, tx, ty) < 2500LL * 2500LL && tt < rem_flight) rem_flight = tt;
                };
                chk_pt(cx0, cy0);
                for (const auto& bb : brects_) chk_pt(bb.x0 + (bb.x1-bb.x0)/2, bb.y0 + (bb.y1-bb.y0)/2);
                if (ti - tick_ > rem_flight + 2) continue;  // rocket likely bursts before our lock resolves
                score = 900000 - d2 / 20000 + (rem_flight < 8 ? 200000 : 0);
                if (vx * (mxk - px) + vy * (myk - py) < 0 && !attack_) score -= 300000;
            }
            const int lid = static_cast<int>(p.get_int("id", -1));
            // Deterministic spread across interceptors.
            score += ((lid * 131 + id_ * 71) % 97) * 50;
            if (score > best_score) { best_score = score; best_id = lid; }
        }
        if (best_id > 0) {
            put_bool("fire", true);
            put_int("intercept", best_id);
        }
    }

    const sj::Value* obs_proj_ = nullptr;

    static int pr_type_code(const std::string& pr) {
        if (pr == "tank") return U_TANK;
        if (pr == "car") return U_CAR;
        if (pr == "jet") return U_JET;
        if (pr == "gun_truck") return U_TRUCK;
        if (pr == "mech") return U_MECH;
        return -1;
    }

    i64 unit_target_value(const SeenU& u, bool defense_side) const {
        i64 v = 50;
        if (u.type == U_JET) {
            v = u.bomb ? 115 : 60;
        } else if (u.type == U_CAR) {
            if (weapon_ == B_AT) v = u.hp <= 55 ? 60 : 18;
            else if (weapon_ == B_MG || weapon_ == B_AUTOCANNON) v = 62;
            else v = 36;
        } else if (u.type == U_TRUCK) {
            if (u.mod == B_AT) v = 105;
            else if (u.mod == B_AUTOCANNON) v = 62;
            else if (u.mod == B_MG) v = 50;
            else if (u.mod == B_MISSILE) v = 55;
            else v = 35;
        } else if (u.type == U_TANK) {
            v = 105;
        } else if (u.type == U_MECH) {
            v = 104;
        }
        if (defense_side) {
            // Existential threats to core: enemies within ~10 cells of core that can hurt core/buildings.
            const i64 cd = isqrt(core_rect_d2(u.x, u.y));
            if (u.type == U_TANK || u.type == U_MECH || (u.type == U_TRUCK && u.mod == B_AT)) {
                if (cd <= 9000) v += 90;       // can hit core or inner wall ring right now
                else if (cd <= 12000) v += 35;
            }
        }
        if (weapon_ == B_AT && u.type == U_CAR && u.hp > 55) v = std::min<i64>(v, 24);
        const int prc = pr_type_code(priority_);
        if (prc >= 0 && u.type == prc) v = v * 22 / 10;
        if (priority_ == "weakest") v += std::max(0, 120 - u.hp);
        const int dmg = dmg_unit(u.type);
        if (dmg > 0 && dmg >= u.hp) v = v * 15 / 10;
        if (dmg > 0) {
            const double eff = std::min(1.0, static_cast<double>(u.hp) / dmg);
            v = static_cast<i64>(v * (0.5 + 0.5 * eff));
        }
        return v;
    }

    void turret_act() {
        if (build_left_ > 0) return;
        if (weapon_ == B_INTERCEPTOR) { intercept_act(); return; }
        if (weapon_ == B_MISSILE) { missile_turret_act(); report_near_enemy(); return; }
        const bool can_air = weapon_hits_air();
        const bool can_gnd = dmg_unit(U_TANK) > 0 || dmg_unit(U_CAR) > 0 || dmg_unit(U_TRUCK) > 0 || dmg_unit(U_MECH) > 0;
        const i64 range = s_range_;
        i64 best_score = -1;
        bool best_fire = false, best_air = false, best_any = false;
        i64 best_ax = 0, best_ay = 0;

        for (const SeenU& u : seen_) {
            if (!u.enemy || u.type < 0) continue;
            const i64 d2 = dist2(sx_, sy_, u.x, u.y);
            const bool air = u.type == U_JET;
            if ((air && !can_air) || (!air && !can_gnd) || (air && dmg_unit(U_JET) <= 0) || (!air && dmg_unit(u.type) <= 0)) continue;
            if (d2 > (range + 2500) * (range + 2500)) continue;
            i64 ax, ay; bool fok;
            ballistic_shot(u.x, u.y, u.vx, u.vy, sx_, sy_, 0, 0, range, s_shot_, s_turn_, s_aim_, s_cd_,
                           !air, false, ax, ay, fok);
            i64 val = unit_target_value(u, true);
            if (priority_ == "weakest") val = 1000000 - u.hp * 100;
            const double dfrac = static_cast<double>(isqrt(d2)) / static_cast<double>(range);
            if (priority_ == "nearest") val = static_cast<i64>(val * (1.18 - 0.32 * std::min(1.2, dfrac)));
            else val = static_cast<i64>(val * (1.2 - 0.35 * std::min(1.2, dfrac)));
            if (fok) val = val * 2;
            if (d2 > range * range) val = val / 4;  // prefer in-range for pre-aim tiebreak
            val = val * (96 + static_cast<i64>(((u.id * 2654435761u) ^ (static_cast<uint32_t>(id_) * 2246822519u)) & 15u)) / 100;
            if (val > best_score) {
                best_score = val;
                best_fire = fok && d2 <= range * range;
                best_air = air;
                best_ax = ax; best_ay = ay;
                best_any = true;
            }
        }
        if (best_any) {
            put_pt("aimAt", best_ax, best_ay);
            put_layer(best_air);
            if (best_fire && s_cd_ <= 3) put_bool("fire", true);
        }
        report_near_enemy();
    }

    void report_near_enemy() {
        const SeenU* near_enemy = nullptr;
        i64 near_d2 = LLONG_MAX;
        for (const SeenU& u : seen_)
            if (u.enemy && dist2(sx_, sy_, u.x, u.y) < near_d2) { near_d2 = dist2(sx_, sy_, u.x, u.y); near_enemy = &u; }
        if (near_enemy && (tick_ % 135) == (id_ % 45) * 3) {
            const std::string msg = "e " + std::to_string(near_enemy->x) + " " + std::to_string(near_enemy->y);
            kv_sep(); act_ += "\"say\":\""; act_ += msg; act_.push_back('"');
        }
    }

    void missile_turret_act() {
        // Missile turret or missile truck fire control with explicit target id.
        if (build_left_ > 0) return;
        i64 best_score = -1;
        int best_id = -1;
        bool best_air = false, best_ok = false;
        i64 best_ax = 0, best_ay = 0;
        const i64 range = s_range_;
        for (const SeenU& u : seen_) {
            if (!can_target_unit(u)) continue;
            const i64 d2 = dist2(sx_, sy_, u.x, u.y);
            if (d2 > (range + 2000) * (range + 2000)) continue;
            i64 ax, ay; bool ok;
            missile_shot(u, ax, ay, ok);
            i64 val = unit_target_value(u, attack_);
            // Missiles avoid interceptor-covered targets when alternatives exist.
            for (const SeenU& e : seen_)
                if (e.enemy && e.type == U_TRUCK && e.mod == B_INTERCEPTOR &&
                    dist2(e.x, e.y, u.x, u.y) < 5500LL * 5500LL) { val = val * 45 / 100; break; }
            if (ok) val *= 2;
            if (d2 > range * range) val /= 4;
            if (val > best_score) {
                best_score = val; best_id = u.id; best_air = (u.type == U_JET);
                best_ax = ax; best_ay = ay; best_ok = ok && d2 <= range * range;
            }
        }
        if (best_id > 0) {
            put_pt("aimAt", best_ax, best_ay);
            put_layer(best_air);
            if (best_ok && s_cd_ <= 3) {
                put_bool("fire", true);
                put_int("target", best_id);
            }
        }
    }

    // ---- ground pathfinding & movement ----

    struct BRect { i64 x0, y0, x1, y1; int id, type; bool enemy; };
    mutable std::vector<BRect> brects_;

    void build_brects() const {
        brects_.clear();
        bool have_core = false;
        for (const SeenB& b : blds_) {
            if (b.type == B_MINE) continue;
            if (b.type == B_CORE) have_core = true;
            brects_.push_back({b.x * cell_, b.y * cell_, (b.x + b.size) * cell_, (b.y + b.size) * cell_, b.id, b.type, b.enemy});
        }
        if (!have_core)
            brects_.push_back({R_.map.core_x * cell_, R_.map.core_y * cell_, (R_.map.core_x + R_.b[B_CORE].size) * cell_,
                               (R_.map.core_y + R_.b[B_CORE].size) * cell_, 0, B_CORE, true});
    }

    static i64 point_rect_d2(i64 px, i64 py, i64 x0, i64 y0, i64 x1, i64 y1) {
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }

    bool circle_hits_rock(i64 cx, i64 cy, i64 r) const {
        if (cx - r < 0 || cy - r < 0 || cx + r > W_ * cell_ || cy + r > H_ * cell_) return true;
        const int gx0 = std::max(0, static_cast<int>((cx - r) / cell_));
        const int gx1 = std::min(W_ - 1, static_cast<int>((cx + r) / cell_));
        const int gy0 = std::max(0, static_cast<int>((cy - r) / cell_));
        const int gy1 = std::min(H_ - 1, static_cast<int>((cy + r) / cell_));
        for (int gy = gy0; gy <= gy1; ++gy)
            for (int gx = gx0; gx <= gx1; ++gx)
                if (rocks_[static_cast<size_t>(gy * W_ + gx)]) {
                    const i64 x0 = gx * cell_, y0 = gy * cell_;
                    const i64 dx = cx < x0 ? x0 - cx : (cx > x0 + cell_ ? cx - (x0 + cell_) : 0);
                    const i64 dy = cy < y0 ? y0 - cy : (cy > y0 + cell_ ? cy - (y0 + cell_) : 0);
                    if (dx * dx + dy * dy < r * r) return true;
                }
        return false;
    }

    bool circle_clear(i64 cx, i64 cy, i64 r) const {
        if (circle_hits_rock(cx, cy, r)) return false;
        for (const auto& b : brects_)
            if (point_rect_d2(cx, cy, b.x0, b.y0, b.x1, b.y1) < r * r) return false;
        return true;
    }

    bool corridor_clear(i64 x0, i64 y0, i64 x1, i64 y1, i64 rad) const {
        const i64 dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
        const int n = static_cast<int>(std::max(dx, dy) / 320) + 1;
        for (int i = 1; i <= n; ++i) {
            const i64 x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * i / n;
            if (!circle_clear(x, y, rad)) return false;
        }
        return true;
    }

    int blocker_building(i64 mx, i64 my, i64 rad) const {
        int best_id = -1;
        i64 best_d = LLONG_MAX;
        for (const auto& b : brects_) {
            if (!b.enemy || b.type == B_CORE) continue;
            if (seg_hits_rect(sx_, sy_, mx, my, b.x0 - rad / 2, b.y0 - rad / 2, b.x1 + rad / 2, b.y1 + rad / 2)) {
                const i64 d = dist2(sx_, sy_, b.x0, b.y0);
                if (d < best_d) { best_d = d; best_id = b.id; }
            }
        }
        return best_id;
    }

    static constexpr int DX8[8] = {1, 1, 0, -1, -1, -1, 0, 1};
    static constexpr int DY8[8] = {0, 1, 1, 1, 0, -1, -1, -1};

    int nearest_open_cell(int gx, int gy) const {
        gx = static_cast<int>(clampi(gx, 0, W_ - 1));
        gy = static_cast<int>(clampi(gy, 0, H_ - 1));
        if (!rocks_[static_cast<size_t>(gy * W_ + gx)]) return gy * W_ + gx;
        for (int r = 1; r <= 5; ++r)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    const int nx = gx + dx, ny = gy + dy;
                    if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                    if (!rocks_[static_cast<size_t>(ny * W_ + nx)]) return ny * W_ + nx;
                }
        return gy * W_ + gx;
    }

    // A* on map cells. ring_r > 0 means any cell with core rect distance <= ring_r is a goal.
    void plan_ground_path(i64 gx, i64 gy, i64 ring_r, bool to_core, i64 unit_rad) {
        build_brects();
        std::fill(pen_arr_.begin(), pen_arr_.end(), 0);
        for (const auto& b : brects_) {
            int pen = 0;
            if (b.type == B_CORE) pen = 900;
            else if (!b.enemy) pen = unit_ == U_MECH ? 500 : 700;
            else pen = unit_ == U_MECH ? 95 : 260;
            const int x0 = std::max(0, static_cast<int>(b.x0 / cell_));
            const int x1 = std::min(W_ - 1, static_cast<int>((b.x1 - 1) / cell_));
            const int y0 = std::max(0, static_cast<int>(b.y0 / cell_));
            const int y1 = std::min(H_ - 1, static_cast<int>((b.y1 - 1) / cell_));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const int c = y * W_ + x;
                    pen_arr_[static_cast<size_t>(c)] += pen;
                    // Also penalize immediate neighbors slightly so paths don't scrape building edges.
                    for (int d = 0; d < 4; ++d) {
                        const int nx = x + DX8[d * 2], ny = y + DY8[d * 2];
                        if (nx >= 0 && ny >= 0 && nx < W_ && ny < H_) {
                            const int nc = ny * W_ + nx;
                            if (pen_arr_[static_cast<size_t>(nc)] < pen / 4) pen_arr_[static_cast<size_t>(nc)] += pen / 6;
                        }
                    }
                }
        }
        const int start = nearest_open_cell(static_cast<int>(sx_ / cell_), static_cast<int>(sy_ / cell_));
        const int tgx = static_cast<int>(clampi(gx / cell_, 0, W_ - 1));
        const int tgy = static_cast<int>(clampi(gy / cell_, 0, H_ - 1));
        const int goal_cell = nearest_open_cell(tgx, tgy);
        const i64 ring2 = ring_r * ring_r;
        auto is_goal = [&](int c) {
            if (ring_r <= 0) return c == goal_cell;
            if (rocks_[static_cast<size_t>(c)] || pen_arr_[static_cast<size_t>(c)] >= 400) return false;
            const i64 cx = (c % W_) * cell_ + cell_ / 2, cy = (c / W_) * cell_ + cell_ / 2;
            return core_rect_d2(cx, cy) <= ring2;
        };
        auto heur = [&](int c) {
            const int x = c % W_, y = c / W_;
            if (ring_r > 0) {
                const i64 px = x * cell_ + cell_ / 2, py = y * cell_ + cell_ / 2;
                const i64 d = std::max<i64>(0, isqrt(core_rect_d2(px, py)) - ring_r);
                return static_cast<int>(d / (cell_ / 10));
            }
            const int dx = std::abs(x - tgx), dy = std::abs(y - tgy);
            return 10 * std::max(dx, dy) + 4 * std::min(dx, dy);
        };

        std::fill(state_arr_.begin(), state_arr_.end(), 0);
        std::vector<std::pair<int, int>> open;
        open.reserve(512);
        state_arr_[static_cast<size_t>(start)] = 1;
        g_arr_[static_cast<size_t>(start)] = 0;
        par_arr_[static_cast<size_t>(start)] = -1;
        open.push_back({heur(start), start});
        std::push_heap(open.begin(), open.end(), std::greater<std::pair<int, int>>());
        int best_partial = start, best_ph = heur(start);
        int found = -1, expansions = 0;
        while (!open.empty() && expansions < 1700) {
            std::pop_heap(open.begin(), open.end(), std::greater<std::pair<int, int>>());
            const int c = open.back().second;
            open.pop_back();
            if (state_arr_[static_cast<size_t>(c)] == 2) continue;
            state_arr_[static_cast<size_t>(c)] = 2;
            ++expansions;
            const int hc = heur(c);
            if (hc < best_ph) { best_ph = hc; best_partial = c; }
            if (is_goal(c)) { found = c; break; }
            const int cx = c % W_, cy = c / W_;
            for (int d = 0; d < 8; ++d) {
                const int nx = cx + DX8[d], ny = cy + DY8[d];
                if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                const int nc = ny * W_ + nx;
                if (rocks_[static_cast<size_t>(nc)]) continue;
                if (d % 2 == 1) {
                    if (rocks_[static_cast<size_t>(cy * W_ + nx)] || rocks_[static_cast<size_t>(ny * W_ + cx)]) continue;
                    // Avoid diagonal squeezes between close building rects.
                    if (pen_arr_[static_cast<size_t>(cy * W_ + nx)] >= 400 || pen_arr_[static_cast<size_t>(ny * W_ + cx)] >= 400) continue;
                }
                int step = (d % 2 == 0) ? 10 : 14;
                step += pen_arr_[static_cast<size_t>(nc)];
                if (rock_adj_[static_cast<size_t>(nc)]) step += 4;
                const int ng = g_arr_[static_cast<size_t>(c)] + step;
                if (state_arr_[static_cast<size_t>(nc)] == 2 && ng >= g_arr_[static_cast<size_t>(nc)]) continue;
                if (state_arr_[static_cast<size_t>(nc)] == 1 && ng >= g_arr_[static_cast<size_t>(nc)]) continue;
                g_arr_[static_cast<size_t>(nc)] = ng;
                par_arr_[static_cast<size_t>(nc)] = c;
                state_arr_[static_cast<size_t>(nc)] = 1;
                open.push_back({ng + heur(nc), nc});
                std::push_heap(open.begin(), open.end(), std::greater<std::pair<int, int>>());
            }
        }
        const int endc = found >= 0 ? found : best_partial;
        path_cells_.clear();
        int cur = endc;
        while (cur >= 0) {
            path_cells_.push_back(cur);
            if (cur == start) break;
            cur = par_arr_[static_cast<size_t>(cur)];
        }
        std::reverse(path_cells_.begin(), path_cells_.end());
        path_pos_ = path_cells_.size() > 1 ? 1 : 0;
        last_plan_tick_ = tick_;
        plan_goal_x_ = gx; plan_goal_y_ = gy;
        (void)to_core; (void)unit_rad;
    }

    void follow_ground_path(i64 unit_rad, bool active_move, i64& out_mx, i64& out_my) {
        out_mx = sx_; out_my = sy_;
        if (path_cells_.empty()) return;
        int base = static_cast<int>(path_pos_);
        while (base < static_cast<int>(path_cells_.size())) {
            const int c = path_cells_[static_cast<size_t>(base)];
            const i64 cx = (c % W_) * cell_ + cell_ / 2, cy = (c / W_) * cell_ + cell_ / 2;
            if (idist(sx_, sy_, cx, cy) < 950 && base + 1 < static_cast<int>(path_cells_.size())) ++base;
            else break;
        }
        path_pos_ = static_cast<size_t>(base);
        int best_idx = base;
        const int max_look = std::min(static_cast<int>(path_cells_.size()) - 1, base + 6);
        for (int j = base; j <= max_look; ++j) {
            const int c = path_cells_[static_cast<size_t>(j)];
            const i64 cx = (c % W_) * cell_ + cell_ / 2, cy = (c / W_) * cell_ + cell_ / 2;
            if (corridor_clear(sx_, sy_, cx, cy, unit_rad + 30)) best_idx = j;
            else if (j > base) break;
        }
        const int bc = path_cells_[static_cast<size_t>(best_idx)];
        out_mx = (bc % W_) * cell_ + cell_ / 2;
        out_my = (bc / W_) * cell_ + cell_ / 2;
        if (!active_move) { out_mx = sx_; out_my = sy_; }
    }

    void ground_act(bool guard) {
        if (weapon_ == B_INTERCEPTOR) {
            // Escort / escort-like movement + intercept weapon.
            ground_move_only(guard);
            intercept_act();
            return;
        }
        if (weapon_ == B_MISSILE) {
            ground_move_only(guard);
            missile_turret_act();  // works for gun trucks too (uses s_cd_, s_aim_, s_turn_, s_range_)
            return;
        }

        build_brects();
        const i64 range = s_range_;
        const bool dmg_bld = attack_can_hurt_buildings();
        const bool need_bld_los_ground = (unit_ == U_TRUCK && weapon_ >= 0 && R_.b[weapon_].damage_building <= 0);

        // Movement target decision (sets desired goal & standoff).
        i64 nav_gx = goal_x_, nav_gy = goal_y_, ring_r = standoff_ > 0 ? standoff_ : 1200;
        bool to_core_ring = false;
        bool want_hold = false;
        const SeenU* chase_u = nullptr;
        i64 chase_score = LLONG_MIN;

        if (guard) {
            const i64 ax = has_post_ ? post_x_ : goal_x_, ay = has_post_ ? post_y_ : goal_y_;
            for (const SeenU& u : seen_) {
                if (!can_target_unit(u)) continue;
                const i64 d_post = idist(ax, ay, u.x, u.y);
                if (d_post > leash_ && core_rect_d2(u.x, u.y) > leash_ * leash_) continue;
                const i64 dc = isqrt(core_rect_d2(u.x, u.y));
                i64 sc = unit_target_value(u, true) * 1000 - idist(sx_, sy_, u.x, u.y) / 2 - dc * 3;
                if (sc > chase_score) { chase_score = sc; chase_u = &u; }
            }
        }

        // Advance via waypoints in assault mode.
        if (!guard) {
            while (via_idx_ < via_.size() && idist(sx_, sy_, via_[via_idx_].first, via_[via_idx_].second) <= wp_r_g_) ++via_idx_;
            if (via_idx_ < via_.size() && via_idx_ + 1 < via_.size()) {
                const i64 dcur = dist2(sx_, sy_, via_[via_idx_].first, via_[via_idx_].second);
                const i64 dnext = dist2(sx_, sy_, via_[via_idx_ + 1].first, via_[via_idx_ + 1].second);
                if (dnext < dcur && dcur < 4200LL * 4200LL) ++via_idx_;
            }
        }

        // Unit fire selection (top candidates by cheap score first).
        i64 best_unit_score = -1;
        int best_ui = -1;
        i64 best_uax = 0, best_uay = 0;
        bool best_ufire = false, best_uair = false;
        i64 best_any_uval = -1;
        for (const SeenU& u : seen_) {
            if (!can_target_unit(u)) continue;
            const i64 d2 = dist2(sx_, sy_, u.x, u.y);
            if (d2 > range * range) continue;
            i64 v = unit_target_value(u, guard);
            const i64 du = idist(sx_, sy_, u.x, u.y);
            if (du < 2600) v += 70;  // self defense against melee/hammers
            else if (du < 4500) v += 30;
            v += ((u.id * 131u + static_cast<uint32_t>(id_) * 57u) & 63u);
            if (v > best_any_uval) best_any_uval = v;
            if (best_ui >= 0 && v <= best_unit_score && best_ufire) {
                // still evaluate a few candidates via simple list below
            }
            // Evaluate up to reasonable count directly (seen_ in range is small).
            i64 ax, ay; bool fok;
            const bool air = u.type == U_JET;
            const bool need_bld = (!air && need_bld_los_ground);
            ballistic_shot(u.x, u.y, u.vx, u.vy, sx_, sy_, svx_, svy_, range, s_shot_, s_turn_, s_aim_, s_cd_,
                           true, need_bld, ax, ay, fok);
            i64 sc = v * (fok ? 22 : 11);
            if (sc > best_unit_score) {
                best_unit_score = sc; best_ui = u.id; best_uax = ax; best_uay = ay;
                best_ufire = fok; best_uair = air;
            }
        }

        // Building fire selection for tank / AT truck.
        int blocker_id = -1;
        if (dmg_bld && !guard) {
            // Identify building blocking straight path to nav goal.
            i64 tgx = goal_x_, tgy = goal_y_;
            if (via_idx_ < via_.size()) { tgx = via_[via_idx_].first; tgy = via_[via_idx_].second; }
            else if (chase_u && guard) { tgx = chase_u->x; tgy = chase_u->y; }
            // Probe immediate path cells for nearby wall blocking us
            i64 px = sx_, py = sy_;
            i64 best_d = LLONG_MAX;
            for (int k = 1; k <= 4; ++k) {
                const i64 tx = sx_ + (tgx - sx_) * k * 1000 / 4500, ty = sy_ + (tgy - sy_) * k * 1000 / 4500;
                const int gx0 = static_cast<int>(clampi(tx / cell_, 0, W_ - 1)), gy0 = static_cast<int>(clampi(ty / cell_, 0, H_ - 1));
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int cx = gx0 + dx, cy = gy0 + dy;
                        if (cx < 0 || cy < 0 || cx >= W_ || cy >= H_) continue;
                        const i64 cxx = cx * cell_ + cell_ / 2, cyy = cy * cell_ + cell_ / 2;
                        const i64 d = dist2(sx_, sy_, cxx, cyy) + dist2(cxx, cyy, tx, ty) * 4;
                        if (d < best_d) { best_d = d; px = cxx; py = cyy; }
                    }
            }
            blocker_id = blocker_building(px, py, R_.u[unit_].radius);
        }
        i64 best_b_score = -1, best_bax = 0, best_bay = 0;
        bool best_bfire = false;
        if (dmg_bld) {
            for (const auto& b : brects_) {
                if (!b.enemy || b.type == B_MINE) continue;
                // Nearest point on building rect.
                const i64 nx = std::clamp(sx_, b.x0, b.x1), ny = std::clamp(sy_, b.y0, b.y1);
                const i64 d2 = dist2(sx_, sy_, nx, ny);
                if (d2 == 0 || d2 > range * range) continue;
                i64 val = 30;
                if (b.type == B_CORE) val = focus_core_ ? 5000 : (guard ? 0 : 92);
                else if (is_turret(b.type)) {
                    if (b.type == B_AT || b.type == B_AUTOCANNON) val = 105;
                    else if (b.type == B_MISSILE || b.type == B_MG) val = 85;
                    else if (b.type == B_AA) val = 12;
                    else val = 18;  // interceptor harmless to ground shells
                } else if (b.type == B_WALL) {
                    val = (b.id == blocker_id) ? 115 : 25;
                }
                if (val <= 0) continue;
                for (const TgtPt& tp : targets_)
                    if (tp.id > 0 && tp.id == b.id) { val += 140; break; }
                i64 ax, ay; bool fok;
                ballistic_shot(nx, ny, 0, 0, sx_, sy_, svx_, svy_, range, s_shot_, s_turn_, s_aim_, s_cd_,
                               true, false, ax, ay, fok);
                i64 sc = val * (fok ? 17 : 7) - idist(sx_, sy_, nx, ny) / 250;
                if (sc > best_b_score) {
                    best_b_score = sc; best_bax = ax; best_bay = ay; best_bfire = fok;
                }
            }
        }

        const bool have_unit = best_ui > 0;
        const bool have_bld = best_b_score >= 0;
        bool fire_now = false;
        if (focus_core_ && have_bld) {
            // Already scores core highest.
        }
        if (have_unit && (!have_bld || best_unit_score >= best_b_score)) {
            put_gun_order(best_uax, best_uay, best_ufire && s_cd_ <= 3, best_uair);
            fire_now = best_ufire;
        } else if (have_bld) {
            put_gun_order(best_bax, best_bay, best_bfire && s_cd_ <= 3, false);
            fire_now = best_bfire;
        }

        // Movement output
        i64 mx = sx_, my = sy_;
        i64 urad = R_.u[unit_].radius;
        if (guard) {
            i64 tgx = has_post_ ? post_x_ : goal_x_, tgy = has_post_ ? post_y_ : goal_y_;
            i64 engage = (unit_ == U_TANK || weapon_ == B_AT) ? 4800 : (weapon_ == B_AUTOCANNON ? 5600 : 2600);
            bool hold = false;
            if (chase_u) {
                tgx = chase_u->x; tgy = chase_u->y;
                const i64 du = idist(sx_, sy_, chase_u->x, chase_u->y);
                if (du <= engage && rock_los(sx_, sy_, chase_u->x, chase_u->y)) hold = true;
            } else if (tick_ - heard_tick_ <= 120 && heard_tick_ >= 0) {
                tgx = heard_x_; tgy = heard_y_;
                if (idist(sx_, sy_, tgx, tgy) < 1800) hold = true;
            } else if (idist(sx_, sy_, tgx, tgy) < 1500) hold = true;

            if (hold) {
                set_move(sx_, sy_);
                return;
            }
            const i64 d_goal = idist(sx_, sy_, tgx, tgy);
            bool need_plan = (tick_ - last_plan_tick_ >= 18) || path_cells_.empty() ||
                             std::abs(tgx - plan_goal_x_) > 3000 || std::abs(tgy - plan_goal_y_) > 3000;
            // Offset replan phase per unit.
            if (tick_ - last_plan_tick_ >= 12 && ((tick_ / 12 + id_) % 2 == 0 || tick_ - last_plan_tick_ >= 24)) need_plan = true;
            if (need_plan) plan_ground_path(tgx, tgy, 0, false, urad);
            follow_ground_path(urad, true, mx, my);
            // If close & clear line to goal, drive directly to goal point.
            if (d_goal < 6000 && corridor_clear(sx_, sy_, tgx, tgy, urad + 20)) { mx = tgx; my = tgy; }
            set_move(mx, my);
            return;
        }

        // Assault movement
        if (via_idx_ < via_.size()) {
            nav_gx = via_[via_idx_].first; nav_gy = via_[via_idx_].second;
            to_core_ring = false; ring_r = 0;
        } else {
            nav_gx = goal_x_; nav_gy = goal_y_;
            to_core_ring = !has_goal_;  // default goal = core -> use core ring; custom goal cell otherwise
            if (to_core_ring) {
                ring_r = std::max<i64>(1400, standoff_);
                const i64 dc = isqrt(core_rect_d2(sx_, sy_));
                if (!keep_moving_ && standoff_ > 0 && dc <= standoff_ && (have_unit || have_bld)) {
                    want_hold = true;
                }
            } else if (!keep_moving_ && idist(sx_, sy_, goal_x_, goal_y_) < standoff_ && fire_now) {
                want_hold = true;
            }
        }
        if (want_hold) {
            set_move(sx_, sy_);
            return;
        }
        // If stuck (barely moved in 1s while not holding), force replan.
        if (tick_ - stuck_since_ >= 36) {
            if (idist(sx_, sy_, stuck_x_, stuck_y_) < 500) {
                last_plan_tick_ = -1000;
                // Direct nudge toward goal perpendicular? Path replan handles.
            }
            stuck_since_ = tick_; stuck_x_ = sx_; stuck_y_ = sy_;
        }
        bool need_plan = path_cells_.empty() || std::abs(nav_gx - plan_goal_x_) > 1500 || std::abs(nav_gy - plan_goal_y_) > 1500;
        if (tick_ - last_plan_tick_ >= 15 && ((tick_ / 15 + id_) % 3 != 0 || tick_ - last_plan_tick_ >= 30)) need_plan = true;
        if (need_plan) plan_ground_path(nav_gx, nav_gy, ring_r, to_core_ring, urad);
        follow_ground_path(urad, true, mx, my);
        set_move(mx, my);
    }

    void ground_move_only(bool guard) {
        build_brects();
        const i64 urad = R_.u[unit_].radius;
        // If an enemy ground unit is very close and we are a fragile escort truck, back away.
        i64 near_ed = LLONG_MAX; i64 nex = 0, ney = 0;
        for (const SeenU& u : seen_)
            if (u.enemy && u.type != U_JET) {
                const i64 d = dist2(sx_, sy_, u.x, u.y);
                if (d < near_ed) { near_ed = d; nex = u.x; ney = u.y; }
            }
        if (near_ed < 2800LL * 2800LL) {
            i64 ax = sx_ - nex, ay = sy_ - ney;
            const i64 d = std::max<i64>(1, idist(0, 0, ax, ay));
            set_move(sx_ + ax * 4000 / d, sy_ + ay * 4000 / d);
            return;
        }
        i64 tgx = goal_x_, tgy = goal_y_;
        bool hold = false;
        if (!guard) {
            // Escort centroid of friendly tanks/mechs
            i64 fx = 0, fy = 0, fn = 0;
            for (const SeenU& u : seen_)
                if (!u.enemy && (u.type == U_TANK || u.type == U_MECH)) { fx += u.x; fy += u.y; ++fn; }
            if (fn > 0) {
                fx /= fn; fy /= fn;
                if (idist(sx_, sy_, fx, fy) > 2600) { tgx = fx; tgy = fy; }
                else hold = true;
            }
        }
        if (guard) {
            tgx = has_post_ ? post_x_ : goal_x_; tgy = has_post_ ? post_y_ : goal_y_;
            if (idist(sx_, sy_, tgx, tgy) < 1800) hold = true;
        } else {
            while (via_idx_ < via_.size() && idist(sx_, sy_, via_[via_idx_].first, via_[via_idx_].second) <= wp_r_g_) ++via_idx_;
            if (via_idx_ < via_.size()) { tgx = via_[via_idx_].first; tgy = via_[via_idx_].second; }
            else if (isqrt(core_rect_d2(sx_, sy_)) < std::max<i64>(2500, standoff_)) hold = true;
            // Follow friendly tanks if nearby and slightly behind? Stay near core siege line.
        }
        if (hold) { set_move(sx_, sy_); return; }
        bool need_plan = path_cells_.empty() || std::abs(tgx - plan_goal_x_) > 1500 || tick_ - last_plan_tick_ >= 24;
        if (need_plan) plan_ground_path(tgx, tgy, 0, false, urad);
        i64 mx, my;
        follow_ground_path(urad, true, mx, my);
        set_move(mx, my);
    }

    void mech_act(bool guard) {
        build_brects();
        // 1. Hammer target selection.
        int best_tid = -1;
        i64 best_score = -1;
        bool best_is_core = false;
        int mech_blocker = -1;
        if (!guard) {
            const i64 cx0 = std::clamp(sx_, R_.map.core_x * cell_, (R_.map.core_x + 3) * cell_);
            const i64 cy0 = std::clamp(sy_, R_.map.core_y * cell_, (R_.map.core_y + 3) * cell_);
            i64 tx = cx0, ty = cy0;
            if (via_idx_ < via_.size()) { tx = via_[via_idx_].first; ty = via_[via_idx_].second; }
            const i64 d = std::max<i64>(1, idist(sx_, sy_, tx, ty));
            const i64 ex = sx_ + (tx - sx_) * std::min<i64>(d, 2600) / d;
            const i64 ey = sy_ + (ty - sy_) * std::min<i64>(d, 2600) / d;
            mech_blocker = blocker_building(ex, ey, 250);
        }
        if (s_cd_ <= 3) {
            if (!guard) {
                const i64 cx = std::clamp(sx_, R_.map.core_x * cell_, (R_.map.core_x + 3) * cell_);
                const i64 cy = std::clamp(sy_, R_.map.core_y * cell_, (R_.map.core_y + 3) * cell_);
                if (idist(sx_, sy_, cx, cy) <= 1400 && !hammer_blocked(cx, cy)) {
                    best_tid = 0; best_score = LLONG_MAX / 4; best_is_core = true;
                }
                for (const auto& b : brects_) {
                    if (best_is_core || !b.enemy || b.type == B_CORE || b.type == B_MINE) continue;
                    const i64 nx = std::clamp(sx_, b.x0, b.x1), ny = std::clamp(sy_, b.y0, b.y1);
                    const i64 d2 = dist2(sx_, sy_, nx, ny);
                    if (d2 > 1360LL * 1360LL) continue;
                    if (hammer_blocked(nx, ny)) continue;
                    i64 val = 40;
                    if (b.type == B_AT || b.type == B_AUTOCANNON || b.type == B_MG || b.type == B_MISSILE) val = 105;
                    else if (b.type == B_WALL) val = (b.id == mech_blocker) ? 115 : 35;
                    else val = 25;
                    if (b.id == mech_blocker && b.type != B_WALL) val = 115;
                    i64 sc = val * 100 - d2 / 2000;
                    if (sc > best_score) { best_score = sc; best_tid = b.id; }
                }
            }
            for (const SeenU& u : seen_) {
                if (best_is_core) break;
                if (!u.enemy || u.type < 0 || u.type == U_JET || R_.u[U_MECH].damage[u.type] <= 0) continue;
                const i64 px = u.x + u.vx * (std::max(0, s_cd_ - 1) + 1);
                const i64 py = u.y + u.vy * (std::max(0, s_cd_ - 1) + 1);
                const i64 d2 = dist2(sx_, sy_, px, py);
                if (d2 > 1380LL * 1380LL) continue;
                if (hammer_blocked(px, py)) continue;
                i64 sc = (u.type == U_CAR ? 100 : (u.hp <= 45 ? 125 : 80)) * 100 - d2 / 1500;
                if (guard) sc += 5000;
                if (sc > best_score) { best_score = sc; best_tid = u.id; }
            }
        }
        if (best_tid >= 0) {
            put_bool("fire", true);
            put_int("target", best_tid);
        }

        // 2. Movement
        const i64 urad = R_.u[U_MECH].radius;
        if (guard) {
            i64 tgx = has_post_ ? post_x_ : goal_x_, tgy = has_post_ ? post_y_ : goal_y_;
            const SeenU* foe = nullptr;
            i64 fd = LLONG_MAX;
            for (const SeenU& u : seen_) {
                if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
                const i64 dp = idist(u.x, u.y, post_x_, post_y_);
                if (dp > leash_) continue;
                const i64 d = dist2(sx_, sy_, u.x, u.y);
                if (d < fd) { fd = d; foe = &u; }
            }
            bool hold = false;
            if (foe) { tgx = foe->x; tgy = foe->y; }
            else if (tick_ - heard_tick_ <= 120 && heard_tick_ >= 0) { tgx = heard_x_; tgy = heard_y_; }
            else if (idist(sx_, sy_, tgx, tgy) < 1200) hold = true;
            if (hold) { set_move(sx_, sy_); return; }
            bool need_plan = path_cells_.empty() || tick_ - last_plan_tick_ >= 18 || std::abs(tgx - plan_goal_x_) > 2500;
            if (need_plan) plan_ground_path(tgx, tgy, 0, false, urad);
            i64 mx, my;
            follow_ground_path(urad, true, mx, my);
            if (idist(sx_, sy_, tgx, tgy) < 5000 && corridor_clear(sx_, sy_, tgx, tgy, urad + 20)) { mx = tgx; my = tgy; }
            set_move(mx, my);
            return;
        }

        // Attack mech: press onto core when close, else path via waypoints to core ring.
        if (via_idx_ < via_.size() && idist(sx_, sy_, via_[via_idx_].first, via_[via_idx_].second) <= wp_r_g_) ++via_idx_;
        i64 tgx, tgy;
        i64 ring_r = 0;
        if (via_idx_ < via_.size()) { tgx = via_[via_idx_].first; tgy = via_[via_idx_].second; }
        else {
            // Press against core rect.
            tgx = std::clamp(sx_, R_.map.core_x * cell_, (R_.map.core_x + 3) * cell_);
            tgy = std::clamp(sy_, R_.map.core_y * cell_, (R_.map.core_y + 3) * cell_);
            ring_r = 1050;
        }
        const bool close_core = (via_idx_ >= via_.size() && isqrt(core_rect_d2(sx_, sy_)) < 1400);
        if (close_core && idist(sx_, sy_, tgx, tgy) < 700) {
            set_move(tgx, tgy);  // keeps pushing gently against core face
            return;
        }
        bool need_plan = path_cells_.empty() || tick_ - last_plan_tick_ >= 15 || std::abs(tgx - plan_goal_x_) > 1500;
        if (via_idx_ >= via_.size() && ring_r > 0 && !has_goal_) {
            // plan to core ring
            if (need_plan) plan_ground_path(goal_x_, goal_y_, ring_r, true, urad);
        } else {
            if (need_plan) plan_ground_path(tgx, tgy, 0, false, urad);
        }
        i64 mx, my;
        follow_ground_path(urad, true, mx, my);
        if (close_core || (idist(sx_, sy_, tgx, tgy) < 3500 && corridor_clear(sx_, sy_, tgx, tgy, urad + 20))) {
            mx = tgx; my = tgy;
        }
        set_move(mx, my);
    }

    // ---- jet navigation & control ----

    i64 field_built_tick_ = -100000;
    i64 jpx_[3] = {}, jpy_[3] = {}, jvx_[3] = {}, jvy_[3] = {};
    i64 eff_mx_ = 0, eff_my_ = 0, eff_thr_ = 150;

    int nearest_air_cell(int gcx, int gcy) const {
        gcx = static_cast<int>(clampi(gcx, 0, W_ - 1));
        gcy = static_cast<int>(clampi(gy_c(gcy), 0, H_ - 1));
        if (air_ok_[static_cast<size_t>(gcy * W_ + gcx)]) return gcy * W_ + gcx;
        for (int r = 1; r <= 10; ++r) {
            int best = -1;
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::abs(dx) != r && std::abs(dy) != r) continue;
                    const int x = gcx + dx, y = gcy + dy;
                    if (x < 0 || y < 0 || x >= W_ || y >= H_) continue;
                    if (air_ok_[static_cast<size_t>(y * W_ + x)]) {
                        if (best < 0 || std::abs(dx) + std::abs(dy) < std::abs((best % W_) - gcx) + std::abs((best / W_) - gcy))
                            best = y * W_ + x;
                    }
                }
            if (best >= 0) return best;
        }
        return gcy * W_ + gcx;
    }
    static int gy_c(int v) { return v; }

    void compute_air_field(int root) {
        std::fill(field_.begin(), field_.end(), -1);
        bfs_q_.clear();
        if (!air_ok_[static_cast<size_t>(root)]) { field_root_ = root; field_built_tick_ = tick_; return; }
        field_[static_cast<size_t>(root)] = 0;
        bfs_q_.push_back(root);
        for (size_t qi = 0; qi < bfs_q_.size(); ++qi) {
            const int c = bfs_q_[qi];
            const int cx = c % W_, cy = c / W_, nd = field_[static_cast<size_t>(c)] + 1;
            for (int d = 0; d < 8; ++d) {
                const int nx = cx + DX8[d], ny = cy + DY8[d];
                if (nx < 0 || ny < 0 || nx >= W_ || ny >= H_) continue;
                const int nc = ny * W_ + nx;
                if (!air_ok_[static_cast<size_t>(nc)] || field_[static_cast<size_t>(nc)] >= 0) continue;
                if (d % 2 == 1 && (!air_ok_[static_cast<size_t>(cy * W_ + nx)] || !air_ok_[static_cast<size_t>(ny * W_ + cx)])) continue;
                field_[static_cast<size_t>(nc)] = nd;
                bfs_q_.push_back(nc);
            }
        }
        field_root_ = root;
        field_built_tick_ = tick_;
    }

    bool seg_air_clear(i64 x0, i64 y0, i64 x1, i64 y1, i64 min_clr) const {
        const i64 d = idist(x0, y0, x1, y1);
        const int n = static_cast<int>(d / 400) + 1;
        for (int i = 0; i <= n; ++i) {
            const i64 x = x0 + (x1 - x0) * i / n, y = y0 + (y1 - y0) * i / n;
            if (pk_clear_at(x, y) < min_clr) return false;
        }
        return true;
    }

    void air_nav_point(i64 gx, i64 gy, i64& nx_out, i64& ny_out) {
        nx_out = gx; ny_out = gy;
        if (pk_clr_.empty()) return;
        const int gcx = static_cast<int>(clampi(gx / cell_, 0, W_ - 1));
        const int gcy = static_cast<int>(clampi(gy / cell_, 0, H_ - 1));
        const int root = nearest_air_cell(gcx, gcy);
        if (field_root_ != root && (tick_ - field_built_tick_ >= 12 || field_root_ < 0)) {
            compute_air_field(root);
        }
        // Direct line when close and clear
        if (idist(sx_, sy_, gx, gy) < 5200 && seg_air_clear(sx_, sy_, gx, gy, 1150)) return;
        const int ccx = static_cast<int>(clampi(sx_ / cell_, 0, W_ - 1));
        const int ccy = static_cast<int>(clampi(sy_ / cell_, 0, H_ - 1));
        int cc = ccy * W_ + ccx;
        if (field_[static_cast<size_t>(cc)] < 0 || !air_ok_[static_cast<size_t>(cc)]) {
            // Head to nearest reachable air_ok cell.
            int best_c = -1;
            for (int r = 1; r <= 10 && best_c < 0; ++r) {
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int x = ccx + dx, y = ccy + dy;
                        if (x < 0 || y < 0 || x >= W_ || y >= H_) continue;
                        const int c = y * W_ + x;
                        if (air_ok_[static_cast<size_t>(c)] && field_[static_cast<size_t>(c)] >= 0) { best_c = c; break; }
                    }
            }
            if (best_c >= 0) {
                nx_out = (best_c % W_) * cell_ + cell_ / 2;
                ny_out = (best_c / W_) * cell_ + cell_ / 2;
            }
            return;
        }
        int cur = cc, chosen = cc;
        for (int s = 0; s < 6; ++s) {
            const int cx = cur % W_, cy = cur / W_;
            int best_n = cur, best_v = field_[static_cast<size_t>(cur)];
            for (int d = 0; d < 8; ++d) {
                const int x = cx + DX8[d], y = cy + DY8[d];
                if (x < 0 || y < 0 || x >= W_ || y >= H_) continue;
                const int nc = y * W_ + x;
                const int v = field_[static_cast<size_t>(nc)];
                if (v < 0) continue;
                if (d % 2 == 1 && (!air_ok_[static_cast<size_t>(cy * W_ + x)] || !air_ok_[static_cast<size_t>(y * W_ + cx)])) continue;
                if (v < best_v) { best_v = v; best_n = nc; }
            }
            if (best_n == cur) break;
            cur = best_n;
            const i64 px = (cur % W_) * cell_ + cell_ / 2, py = (cur / W_) * cell_ + cell_ / 2;
            if (seg_air_clear(sx_, sy_, px, py, 1150)) chosen = cur;
            else if (s == 0) { chosen = cur; break; }
            else break;
        }
        nx_out = (chosen % W_) * cell_ + cell_ / 2;
        ny_out = (chosen / W_) * cell_ + cell_ / 2;
    }

    void set_jet_cmd(i64 mx, i64 my, i64 thr) {
        mx = clampi(mx, -R_.air_margin, W_ * cell_ + R_.air_margin);
        my = clampi(my, -R_.air_margin, H_ * cell_ + R_.air_margin);
        if (!has_last_move_ || std::abs(mx - last_sent_mx_) > 180 || std::abs(my - last_sent_my_) > 180) {
            put_pt("move", mx, my);
            last_sent_mx_ = mx; last_sent_my_ = my; has_last_move_ = true;
        }
        eff_mx_ = last_sent_mx_; eff_my_ = last_sent_my_;
        eff_thr_ = thr;
        if (thr != s_thr_) put_int("throttle", thr);
    }

    void simulate_3tick(i64 limit_override = -1) {
        const i64 lim = limit_override > 0 ? limit_override : s_speedlim_;
        i64 px = sx_, py = sy_, vx = svx_, vy = svy_;
        const UnitRule& jr = R_.u[U_JET];
        for (int j = 0; j < 3; ++j) {
            step_air_vel(vx, vy, eff_mx_ - px, eff_my_ - py, eff_thr_, lim, jr);
            px = clampi(px + vx, -R_.air_margin, W_ * cell_ + R_.air_margin);
            py = clampi(py + vy, -R_.air_margin, H_ * cell_ + R_.air_margin);
            jpx_[j] = px; jpy_[j] = py; jvx_[j] = vx; jvy_[j] = vy;
        }
    }

    void jet_mpc(i64 nav_x, i64 nav_y) {
        const i64 limit = std::min<i64>(250, s_speedlim_);
        if (pk_clr_.empty()) {
            const i64 vang = (svx_ || svy_) ? exact_angle(svx_, svy_) : 0;
            const i64 gang = exact_angle(nav_x - sx_, nav_y - sy_);
            const i64 turn = std::abs(angle_diff(static_cast<int>(vang), static_cast<int>(gang)));
            const i64 thr = turn > 55 ? 150 : limit;
            set_jet_cmd(nav_x, nav_y, thr);
            simulate_3tick();
            return;
        }
        struct Cand { i64 mx, my, thr; i64 score; bool ok; };
        std::vector<Cand> cands;
        cands.reserve(28);
        cands.push_back({nav_x, nav_y, limit, 0, false});
        cands.push_back({nav_x, nav_y, 150, 0, false});
        const int ha = (svx_ || svy_) ? exact_angle(svx_, svy_) : 0;
        const int offs[11] = {-150, -120, -90, -60, -35, 35, 60, 90, 120, 150, 180};
        for (int off : offs) {
            const int a = ((ha + off) % 360 + 360) % 360;
            const i64 mx = clampi(sx_ + 9500 * cos_deg(a) / 10000, -2500, W_ * cell_ + 2500);
            const i64 my = clampi(sy_ + 9500 * sin_deg(a) / 10000, -2500, H_ * cell_ + 2500);
            cands.push_back({mx, my, 150, 0, false});
            if (std::abs(off) <= 60) cands.push_back({mx, my, limit, 0, false});
        }
        // Tier 1: strict clearance (grid clearance >= 820 => actual center clearance >= ~467 > 400 crash radius).
        auto eval = [&](Cand& c, i64 hard_min, i64 soft_min, int look) {
            i64 px = sx_, py = sy_, vx = svx_, vy = svy_;
            i64 pen = 0, px3 = sx_, py3 = sy_;
            const UnitRule& jr = R_.u[U_JET];
            for (int t = 1; t <= look; ++t) {
                step_air_vel(vx, vy, c.mx - px, c.my - py, c.thr, limit, jr);
                px = clampi(px + vx, -R_.air_margin, W_ * cell_ + R_.air_margin);
                py = clampi(py + vy, -R_.air_margin, H_ * cell_ + R_.air_margin);
                const i64 clr = pk_clear_at(px, py);
                if (clr < hard_min) { c.ok = false; c.score = -1000000000LL + t * 1000000LL; return; }
                if (clr < soft_min) pen += (soft_min - clr);
                const i64 bx0 = 2500, bx1 = W_ * cell_ - 2500, by0 = 2500, by1 = H_ * cell_ - 2500;
                i64 outd = 0;
                if (px < bx0) outd += bx0 - px; else if (px > bx1) outd += px - bx1;
                if (py < by0) outd += by0 - py; else if (py > by1) outd += py - by1;
                pen += outd / 20 + 400;
                if (t == 3) { px3 = px; py3 = py; }
            }
            c.ok = true;
            const i64 d_end = idist(px, py, nav_x, nav_y);
            const i64 d_3 = idist(px3, py3, nav_x, nav_y);
            const i64 distn = std::max<i64>(1, idist(px, py, nav_x, nav_y));
            const i64 align = (vx * (nav_x - px) + vy * (nav_y - py)) / distn;
            c.score = -(d_end * 2 + d_3) - pen * 22 + align * 25 - (c.thr < limit ? 1500 : 0);
        };
        bool any_ok = false;
        for (auto& c : cands) {
            eval(c, 960, 1550, 32);
            if (c.ok) any_ok = true;
        }
        if (!any_ok) {
            for (auto& c : cands) eval(c, 480, 900, 20);
        }
        i64 best_i = 0, best_s = LLONG_MIN;
        for (size_t i = 0; i < cands.size(); ++i) {
            if (cands[i].score > best_s) { best_s = cands[i].score; best_i = static_cast<i64>(i); }
        }
        const Cand& b = cands[static_cast<size_t>(best_i)];
        set_jet_cmd(b.mx, b.my, b.thr);
        simulate_3tick();
    }

    i64 bomb_value_here(int unit_w) const {
        const auto& br = R_.u[U_JET].bomb;
        const i64 sp2 = br.splash * br.splash;
        i64 val = 0;
        for (const SeenU& u : seen_) {
            if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
            const i64 ux = u.x + u.vx * 11, uy = u.y + u.vy * 11;
            if (dist2(sx_, sy_, ux, uy) <= sp2) val += unit_w;
        }
        if (attack_) {
            for (const SeenB& b : blds_) {
                if (!b.enemy || b.type == B_MINE) continue;
                if (rect_dist2_u(b.x, b.y, b.size, cell_, sx_, sy_) <= sp2) {
                    if (b.type == B_CORE) val += br.damage_core;
                    else if (b.type == B_WALL) val += br.damage_wall;
                    else val += br.damage_building;
                }
            }
        }
        return val;
    }

    void jet_rockets() {
        if (s_cd_ > 3) return;
        const int kmin = std::max(0, s_cd_ - 1);
        const i64 range = s_range_ > 0 ? s_range_ : R_.u[U_JET].range;
        struct Cand { i64 x, y, vx, vy; int type; int id; i64 val; bool is_bld; int bsize, bx, by; };
        std::vector<Cand> list;
        list.reserve(24);
        for (const SeenU& u : seen_) {
            if (!can_target_unit(u)) continue;
            const i64 d2 = dist2(sx_, sy_, u.x, u.y);
            if (d2 > (range + 1500) * (range + 1500)) continue;
            i64 val = unit_target_value(u, guard_mode()) + 40;
            list.push_back({u.x, u.y, u.vx, u.vy, u.type, u.id, val, false, 0, 0, 0});
        }
        if (attack_) {
            bool have_any_nonwall = false;
            for (const SeenB& b : blds_)
                if (b.enemy && b.type != B_MINE && b.type != B_WALL) have_any_nonwall = true;
            for (const SeenB& b : blds_) {
                if (!b.enemy || b.type == B_MINE) continue;
                const i64 nx = std::clamp(sx_, b.x * cell_, (b.x + b.size) * cell_);
                const i64 ny = std::clamp(sy_, b.y * cell_, (b.y + b.size) * cell_);
                const i64 d2 = dist2(sx_, sy_, nx, ny);
                if (d2 > range * range) continue;
                i64 val = 20;
                if (b.type == B_CORE) val = focus_core_ ? 300 : (have_any_nonwall ? 55 : 140);
                else if (b.type == B_AA) val = 115;
                else if (b.type == B_INTERCEPTOR) val = 110;
                else if (b.type == B_AUTOCANNON || b.type == B_AT) val = 100;
                else if (b.type == B_MISSILE) val = 90;
                else if (b.type == B_MG) val = 65;
                else val = (have_any_nonwall ? 4 : 12);
                if (d2 < 3500LL * 3500LL) val = val * 11 / 10;
                list.push_back({0, 0, 0, 0, -1, b.id, val, true, b.size, b.x, b.y});
            }
        }
        i64 best_v = -1, bax = 0, bay = 0;
        bool found = false;
        for (const Cand& c : list) {
            for (int k = kmin; k <= 2; ++k) {
                i64 ax, ay;
                const i64 jx = jpx_[k], jy = jpy_[k];
                if (!c.is_bld) {
                    const i64 d0 = idist(jx, jy, c.x + c.vx * (k + 1), c.y + c.vy * (k + 1));
                    const i64 tf = d0 / 600;
                    ax = c.x + c.vx * (k + 1 + tf);
                    ay = c.y + c.vy * (k + 1 + tf);
                    i64 ddx = ax - jx, ddy = ay - jy;
                    const i64 d2 = ddx * ddx + ddy * ddy;
                    const i64 maxr = range * 96 / 100;
                    if (d2 > maxr * maxr) { const i64 d = isqrt(d2); ddx = ddx * maxr / d; ddy = ddy * maxr / d; }
                    ax = jx + ddx; ay = jy + ddy;
                } else {
                    const i64 x0 = c.bx * cell_, y0 = c.by * cell_, x1 = (c.bx + c.bsize) * cell_, y1 = (c.by + c.bsize) * cell_;
                    ax = std::clamp(jx, x0, x1); ay = std::clamp(jy, y0, y1);
                }
                const i64 d2 = dist2(jx, jy, ax, ay);
                if (d2 == 0 || d2 > range * range) continue;
                if (!in_fire_cone(jvx_[k], jvy_[k], ax - jx, ay - jy, R_.u[U_JET].fire_cone_deg)) continue;
                if (c.val > best_v) { best_v = c.val; bax = ax; bay = ay; found = true; }
                break;
            }
        }
        if (found) {
            put_bool("fire", true);
            put_pt("aimAt", bax, bay);
            put_layer(false);
        }
    }

    void orbit_target_point(i64 cx, i64 cy, i64& gx, i64& gy) {
        const int phi = exact_angle(sx_ - cx, sy_ - cy);
        const int dir = (id_ % 2 == 0) ? 1 : -1;
        const int deltas[12] = {100, 115, 130, 145, 160, 175, 190, 205, 220, 235, 250, 85};
        for (int d : deltas) {
            const int pa = (phi + dir * d % 360 + 360) % 360;
            const i64 ox = cx + orbit_r_ * cos_deg(pa) / 10000;
            const i64 oy = cy + orbit_r_ * sin_deg(pa) / 10000;
            if (pk_clr_.empty() || (pk_clear_at(ox, oy) >= 1250 && seg_air_clear(sx_, sy_, ox, oy, 1000))) {
                gx = ox; gy = oy; return;
            }
        }
        gx = cx + orbit_r_ * cos_deg((phi + dir * 100 + 360) % 360) / 10000;
        gy = cy + orbit_r_ * sin_deg((phi + dir * 100 + 360) % 360) / 10000;
    }

    void jet_act(bool guard) {
        // Advance via waypoints.
        while (via_idx_ < via_.size() && idist(sx_, sy_, via_[via_idx_].first, via_[via_idx_].second) <= wp_r_a_) ++via_idx_;

        bool drop = false;
        if (s_bomb_) {
            const int uw = guard ? 140 : 70;
            const i64 bval = bomb_value_here(uw);
            if (bval >= drop_val_) drop = true;
        }

        i64 gx = goal_x_, gy = goal_y_, nav_x = gx, nav_y = gy;
        if (guard) {
            const i64 ax = has_post_ ? post_x_ : goal_x_, ay = has_post_ ? post_y_ : goal_y_;
            // Find best ground enemy near base to bomb/strafe.
            const SeenU* best_u = nullptr;
            i64 best_s = LLONG_MIN;
            for (const SeenU& u : seen_) {
                if (!u.enemy || u.type < 0 || u.type == U_JET) continue;
                const i64 dp = idist(ax, ay, u.x, u.y);
                if (dp > leash_ * 6 / 5) continue;
                const i64 sc = (u.type == U_MECH || u.type == U_TANK ? 3000 : 1800) - dp - idist(sx_, sy_, u.x, u.y) / 3;
                if (sc > best_s) { best_s = sc; best_u = &u; }
            }
            if (s_bomb_ && best_u) {
                gx = best_u->x + best_u->vx * 8; gy = best_u->y + best_u->vy * 8;
                air_nav_point(gx, gy, nav_x, nav_y);
            } else {
                const i64 cx = best_u ? best_u->x : ax, cy = best_u ? best_u->y : ay;
                orbit_target_point(cx, cy, gx, gy);
                air_nav_point(gx, gy, nav_x, nav_y);
            }
        } else {
            i64 obj_x = goal_x_, obj_y = goal_y_;
            if (via_idx_ >= via_.size()) {
                // Pick target from params targets first.
                bool picked = false;
                for (size_t i = 0; i < targets_.size() && i < 32; ++i) {
                    if (cleared_mask_ & (1u << i)) continue;
                    const TgtPt& tp = targets_[i];
                    const SeenB* live = nullptr;
                    if (tp.id > 0) {
                        for (const SeenB& b : blds_)
                            if (b.id == tp.id && b.enemy) { live = &b; break; }
                    }
                    if (live) {
                        obj_x = (live->x * 2 + live->size) * cell_ / 2;
                        obj_y = (live->y * 2 + live->size) * cell_ / 2;
                        picked = true; break;
                    }
                    // Not visible right now: check if we can see its area and find nothing there.
                    const i64 d_to = idist(sx_, sy_, tp.x, tp.y);
                    if (d_to <= 9000) {
                        bool any_near = false;
                        for (const SeenB& b : blds_)
                            if (b.enemy && rect_dist2_u(b.x, b.y, b.size, cell_, tp.x, tp.y) <= 1700LL * 1700LL) { any_near = true; break; }
                        if (!any_near) { cleared_mask_ |= (1u << i); continue; }
                    }
                    obj_x = tp.x; obj_y = tp.y;
                    // If close and bomb already dropped and no building visible near spot, move on next time.
                    picked = true; break;
                }
                if (!picked) {
                    i64 best_s = LLONG_MIN;
                    bool have_turret_vis = false;
                    for (const SeenB& b : blds_)
                        if (b.enemy && b.type != B_WALL && b.type != B_CORE && b.type != B_MINE) have_turret_vis = true;
                    for (const SeenB& b : blds_) {
                        if (!b.enemy || b.type == B_MINE || b.type == B_WALL) continue;
                        i64 v = 40;
                        if (b.type == B_CORE) v = focus_core_ ? 400 : (have_turret_vis ? 60 : 220);
                        else if (b.type == B_INTERCEPTOR) v = 130;
                        else if (b.type == B_AA) v = 120;
                        else if (b.type == B_AUTOCANNON || b.type == B_AT) v = 110;
                        else if (b.type == B_MISSILE) v = 95;
                        else v = 70;
                        const i64 bx = (b.x * 2 + b.size) * cell_ / 2, by = (b.y * 2 + b.size) * cell_ / 2;
                        const i64 d = idist(sx_, sy_, bx, by);
                        const i64 sc = v * 1000 - d;
                        if (sc > best_s) { best_s = sc; obj_x = bx; obj_y = by; }
                    }
                }
            }
            if (via_idx_ < via_.size()) {
                obj_x = via_[via_idx_].first; obj_y = via_[via_idx_].second;
                gx = obj_x; gy = obj_y;
                air_nav_point(gx, gy, nav_x, nav_y);
            } else if (s_bomb_) {
                gx = obj_x; gy = obj_y;
                air_nav_point(gx, gy, nav_x, nav_y);
            } else {
                // Strafing orbit around objective.
                orbit_target_point(obj_x, obj_y, gx, gy);
                air_nav_point(gx, gy, nav_x, nav_y);
            }
        }

        // Extra drop check: close to target objective and bomb hits something worthwhile.
        if (!drop && s_bomb_ && via_idx_ >= via_.size()) {
            const i64 bval = bomb_value_here(guard ? 140 : 70);
            if (bval >= 40 && idist(sx_, sy_, gx, gy) < 3000) drop = true;
        }
        if (drop) put_bool("dropBomb", true);

        jet_mpc(nav_x, nav_y);
        jet_rockets();
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
    if (!unit) {
        std::cerr << "usage: bot --unit\n";
        return 0;
    }
    Brain brain;
    std::string line;
    line.reserve(65536);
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
                std::cerr << "unit init: " << ex.what() << "\n";
            }
            std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        } else if (t == "obs") {
            std::string act_s = "{}";
            try {
                if (const sj::Value* obs = msg.find("obs")) act_s = brain.act(*obs);
            } catch (const std::exception& ex) {
                std::cerr << "unit obs: " << ex.what() << "\n";
                act_s = "{}";
            }
            std::string out;
            out.reserve(act_s.size() + 48);
            out += "{\"t\":\"act\",\"turn\":";
            out += std::to_string(msg.get_int("turn", 0));
            out += ",\"act\":";
            out += act_s;
            out += "}\n";
            std::cout << out << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
