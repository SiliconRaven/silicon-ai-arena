// AI Siege sparring: plan makers and unit programs. One binary, four tiered styles (--style starter|bulwark|skyhammer|
// marshal) and one for the lab (tankball: every tank the money buys against an anti-tank base). Before the battle a
// style writes its plan: the defense its base for this map, the attack its deployment against the base it sees. In
// the battle every unit and turret is its own process (--unit) running the program its plan named (rush, assault,
// breaker, strike, guard, escort, sentry).
#include <algorithm>
#include <array>
#include <climits>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <map>
#include <queue>
#include <string>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

// Keep the planner usable with older rules and headers in paired comparisons.
const int autocannon = find_name(B_NAMES, B_COUNT, "autocannon");

struct VBuilding {
    int id = 0;
    int type = B_WALL;
    int x = 0, y = 0, size = 1, hp = 1;
};

struct VUnit {
    int id = 0;
    int type = U_TANK;
    int seat = 0;
    bool enemy = false;
    std::string state, program;
    sj::Value params;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    int hp = 0, cooldown = 0;
};

struct JetPlan {
    int mode = 0;  // 0 = attack run, 1 = extend
    int target = -1;
    int until = 0;
    i64 ex = 0, ey = 0;
    int last_cd = 0;
};

struct Pick {
    int type;
    const char* program;
    const char* param_key;  // one optional flag in params, or nullptr
    int module = -1;        // gun trucks: the turret it carries
    bool bomb = false;      // jets: trade speed for one vertical drop
};

class Bot {
public:
    explicit Bot(std::string style, sj::Value plan = sj::Value::null()) : style_(std::move(style)), plan_(std::move(plan)) {}

    void init(const sj::Value& msg) {
        const sj::Value* rv = msg.find("rules");
        if (rv && rv->is_object()) {
            R_ = Rules::from_json(*rv);
            have_rules_ = true;
        }
        seat_ = static_cast<int>(msg.get_int("seat", 0));
    }

    sj::Value act(const sj::Value& obs) {
        if (!have_rules_ || !obs.is_object()) return sj::Value::object();
        const std::string phase = obs.get_string("phase", "");
        // A plan given on the command line replaces the style's own (the units still run the style's programs).
        if ((phase == "build" || phase == "deploy") && plan_.is_object()) return plan_;
        if (phase == "build") return base_plan(obs);
        if (phase == "deploy") return attack_plan(obs);
        return sj::Value::object();
    }

private:
    std::string style_;
    sj::Value plan_;
    Rules R_;
    bool have_rules_ = false;
    int seat_ = 0;

    int pick_cost(const Pick& pk) const { return R_.u[pk.type].cost + (pk.module >= 0 ? R_.b[pk.module].cost : 0); }
    bool has_autocannon() const {
        return autocannon >= 0 && std::find(R_.modules.begin(), R_.modules.end(), autocannon) != R_.modules.end();
    }

    // ================================================================ defense plan

    struct Placer {
        const Rules& R;
        std::vector<int> used;
        int budget = 0;
        int count = 0;
        sj::Value list = sj::Value::array();

        Placer(const Rules& r, int money) : R(r), used(static_cast<size_t>(r.map.w * r.map.h), 0), budget(money) {
            for (const Rect& rc : R.map.rocks)
                for (int y = std::max(0, rc.y0); y < std::min(R.map.h, rc.y1); ++y)
                    for (int x = std::max(0, rc.x0); x < std::min(R.map.w, rc.x1); ++x) used[at(x, y)] = 1;
            const int cs = R.b[B_CORE].size;
            for (int y = R.map.core_y; y < R.map.core_y + cs; ++y)
                for (int x = R.map.core_x; x < R.map.core_x + cs; ++x) used[at(x, y)] = 1;
        }
        size_t at(int x, int y) const { return static_cast<size_t>(y * R.map.w + x); }
        bool fits(int type, int x, int y) const {
            const int s = R.b[type].size;
            const Rect& z = R.map.build;
            if (x < z.x0 || y < z.y0 || x + s > z.x1 || y + s > z.y1) return false;
            if (budget < R.b[type].cost || count >= R.max_buildings) return false;
            for (int yy = y; yy < y + s; ++yy)
                for (int xx = x; xx < x + s; ++xx)
                    if (used[at(xx, yy)]) return false;
            return true;
        }
        bool place(int type, int x, int y, const char* priority = nullptr) {
            if (!fits(type, x, y)) return false;
            const int s = R.b[type].size;
            for (int yy = y; yy < y + s; ++yy)
                for (int xx = x; xx < x + s; ++xx) used[at(xx, yy)] = 1;
            budget -= R.b[type].cost;
            ++count;
            sj::Value e = sj::Value::object();
            e.set("type", sj::Value::str(B_NAMES[type]));
            e.set("x", sj::Value::integer(x));
            e.set("y", sj::Value::integer(y));
            if (is_turret(type)) {
                if (priority) e.set("priority", sj::Value::str(priority));
                e.set("program", sj::Value::str("sentry"));
            }
            list.push(e);
            return true;
        }
        // Place near (x, y), searching outward in rings.
        bool place_near(int type, int x, int y, const char* priority = nullptr, int radius = 6) {
            for (int r = 0; r <= radius; ++r)
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        if (place(type, x + dx, y + dy, priority)) return true;
                    }
            return false;
        }
    };

    // Cells on the ring at Chebyshev distance d around the core, front (small x) first.
    std::vector<std::pair<int, int>> ring(int d) const {
        std::vector<std::pair<int, int>> out;
        const int x0 = R_.map.core_x - d, y0 = R_.map.core_y - d;
        const int x1 = R_.map.core_x + R_.b[B_CORE].size - 1 + d, y1 = R_.map.core_y + R_.b[B_CORE].size - 1 + d;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                if (x == x0 || x == x1 || y == y0 || y == y1) out.push_back({x, y});
        std::stable_sort(out.begin(), out.end(),
                         [](const std::pair<int, int>& a, const std::pair<int, int>& b) { return a.first < b.first; });
        return out;
    }

    bool blocked_static(int x, int y) const {
        for (const Rect& rc : R_.map.rocks)
            if (rc.contains(x, y)) return true;
        const int cs = R_.b[B_CORE].size;
        return x >= R_.map.core_x && x < R_.map.core_x + cs && y >= R_.map.core_y && y < R_.map.core_y + cs;
    }

    // Ground cells of the shortest open route from the attack zone to the core, inside the build zone.
    std::vector<std::pair<int, int>> lane_cells() const {
        const int W = R_.map.w, H = R_.map.h;
        std::vector<int> prev(static_cast<size_t>(W * H), -2);
        std::queue<int> q;
        for (int y = 0; y < H; ++y) {
            if (blocked_static(0, y)) continue;
            prev[static_cast<size_t>(y * W)] = -1;
            q.push(y * W);
        }
        const int cs = R_.b[B_CORE].size;
        int goal = -1;
        while (!q.empty()) {
            const int c = q.front();
            q.pop();
            const int x = c % W, y = c / W;
            if (x >= R_.map.core_x - 1 && x <= R_.map.core_x + cs && y >= R_.map.core_y - 1 && y <= R_.map.core_y + cs) {
                goal = c;
                break;
            }
            const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4; ++k) {
                const int nx = x + dx[k], ny = y + dy[k];
                if (nx < 0 || ny < 0 || nx >= W || ny >= H || blocked_static(nx, ny)) continue;
                const int n = ny * W + nx;
                if (prev[static_cast<size_t>(n)] != -2) continue;
                prev[static_cast<size_t>(n)] = c;
                q.push(n);
            }
        }
        std::vector<std::pair<int, int>> out;
        for (int c = goal; c >= 0; c = prev[static_cast<size_t>(c)]) {
            const int x = c % W, y = c / W;
            if (R_.map.build.contains(x, y)) out.push_back({x, y});
        }
        return out;  // from the core outward
    }

    // Tankball uses the original short minefield and a wall at the core.
    void tankball_layout(Placer& p) const {
        const int cx = R_.map.core_x, cy = R_.map.core_y;
        p.place_near(B_AT, cx - 5, cy - 2, "tank");
        p.place_near(B_AT, cx - 5, cy + 3, "tank");
        p.place_near(B_AT, cx - 2, cy - 5, "tank");
        p.place_near(B_AT, cx - 2, cy + 6, "tank");
        int mines = 0;
        for (const auto& c : lane_cells()) {
            if (mines >= 5) break;
            if (std::abs(c.first - cx) + std::abs(c.second - cy) < 7) continue;
            if (p.place(B_MINE, c.first, c.second)) ++mines;
        }
        for (const auto& c : ring(2)) {
            if (c.first > cx) break;
            p.place(B_WALL, c.first, c.second);
        }
    }

    // A cell near (x, y) whose 3x3 block is open ground in the build zone.
    std::pair<int, int> free_cell(int x, int y, const Placer& p) const {
        for (int r = 0; r < R_.map.h; ++r)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    const int cx = x + dx, cy = y + dy;
                    if (cx < 1 || cy < 1 || cx >= R_.map.w - 1 || cy >= R_.map.h - 1 || !R_.map.build.contains(cx, cy)) continue;
                    bool open = true;
                    for (int ey = -1; ey <= 1 && open; ++ey)
                        for (int ex = -1; ex <= 1 && open; ++ex)
                            if (p.used[p.at(cx + ex, cy + ey)]) open = false;
                    if (open) return {cx, cy};
                }
        return {-1, -1};
    }

#include "forward.hpp"

    sj::Value base_plan(const sj::Value& obs) const {
        if (style_ != "tankball") return forward_plan(obs);
        Placer p(R_, static_cast<int>(obs.get_int("money", 0)));
        tankball_layout(p);
        sj::Value plan = sj::Value::object();
        plan.set("build", p.list);
        plan.set("units", sj::Value::array());
        sj::Value waves = sj::Value::array();
        Placer later = p;
        later.budget = R_.seat_income(seat_) * 60;
        later.list = sj::Value::array();
        tankball_layout(later);
        const int chunk = R_.seat_income(seat_) * 15;
        int at = 10, used = 0;
        sj::Value build = sj::Value::array();
        for (const sj::Value& e : later.list.a) {
            const int cost = R_.b[find_name(B_NAMES, B_COUNT, e.get_string("type", ""))].cost;
            if (used + cost > chunk && !build.a.empty()) {
                sj::Value w = sj::Value::object();
                w.set("at", sj::Value::integer(at));
                w.set("build", build);
                waves.push(w);
                build = sj::Value::array();
                used = 0;
                at = std::min(at + 15, 80);
            }
            build.push(e);
            used += cost;
        }
        if (!build.a.empty()) {
            sj::Value w = sj::Value::object();
            w.set("at", sj::Value::integer(at));
            w.set("build", build);
            waves.push(w);
        }
        plan.set("waves", waves);
        sj::Value repair = sj::Value::object();
        repair.set("below", sj::Value::integer(50));
        plan.set("repair", repair);
        return plan;
    }

    // ================================================================ attack plan

    // The base as the deploy view shows it: the opening buildings, and the wave buildings due by `wave_by` seconds
    // (they have no id yet: -1), which are likely standing by the time the units get there.
    static std::vector<VBuilding> read_buildings(const sj::Value& obs, int wave_by) {
        std::vector<VBuilding> out;
        for (const char* key : {"buildings", "waveBuildings"}) {
            const sj::Value* bl = obs.find(key);
            if (!bl || !bl->is_array()) continue;
            const bool wave = key[0] == 'w';
            for (const sj::Value& b : bl->a) {
                if (wave && b.get_int("at", 0) > wave_by) continue;
                VBuilding v;
                v.id = wave ? -1 : static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                v.hp = static_cast<int>(b.get_int("hp", 1));
                if (v.type >= 0) out.push_back(v);
            }
        }
        return out;
    }

    // The defense's units as the deploy view lists them (siege-0.10: types only, no positions): the opening ones and
    // those of the waves due by `wave_by` seconds. Only the marshal reads them.
    struct Army {
        int tanks = 0, cars = 0, jets = 0;
        int aa = 0, at = 0, interceptors = 0;
    };
    static Army read_units(const sj::Value& obs, int wave_by) {
        Army a;
        for (const char* key : {"units", "waveUnits"}) {
            const sj::Value* ul = obs.find(key);
            if (!ul || !ul->is_array()) continue;
            const bool wave = key[0] == 'w';
            for (const sj::Value& u : ul->a) {
                if (wave && u.get_int("at", 0) > wave_by) continue;
                const int t = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                const int m = find_name(B_NAMES, B_COUNT, u.get_string("module", ""));
                a.tanks += t == U_TANK || t == U_MECH;
                a.cars += t == U_CAR;
                a.jets += t == U_JET;
                if (t != U_TRUCK || m < 0) continue;
                a.aa += m == B_AA || m == B_MISSILE || m == autocannon;
                a.at += m == B_AT || m == autocannon;
                a.interceptors += m == B_INTERCEPTOR;
            }
        }
        return a;
    }

    std::vector<Pick> composition(const std::vector<VBuilding>& seen, const Army& army) const {
        int aa = army.aa, at = army.at, interceptors = army.interceptors;
        for (const VBuilding& b : seen) {
            aa += b.type == B_AA || b.type == B_MISSILE || b.type == autocannon;
            at += b.type == B_AT || b.type == autocannon;
            interceptors += b.type == B_INTERCEPTOR;
        }
        const Pick aa_escort{U_TRUCK, "escort", nullptr, B_AA};
        const Pick missile_escort{U_TRUCK, "escort", nullptr, B_MISSILE};
        const Pick shield{U_TRUCK, "escort", nullptr, B_INTERCEPTOR};
        const Pick mech{U_MECH, "breaker", nullptr}, tank{U_TANK, "breaker", "focus_turrets"};
        const Pick jet{U_JET, "strike", "avoid_aa"}, bomber{U_JET, "strike", nullptr, -1, true};
        if (style_ == "starter")  // like a contestant who keeps the starter program: its assault finds the way round rocks
            return {{U_TANK, "assault", nullptr}, {U_TANK, "assault", nullptr}, {U_CAR, "assault", nullptr}};
        if (style_ == "tankball") return {{U_TANK, "assault", nullptr}};  // every tank the money buys, as one ball
        if (style_ == "bulwark") return {mech, tank, tank, shield, tank, missile_escort};
        if (style_ == "skyhammer") return {jet, bomber, mech, bomber, jet, tank};
        // Marshal sends an air wing against exposed gun lines, or drops the
        // bombers entirely when anti-air and interception cover both lanes.
        const Pick support = has_autocannon() ? Pick{U_TRUCK, "escort", nullptr, autocannon} : tank;
        const Pick escort = army.jets ? aa_escort : support;
        if (aa + interceptors <= 1 || at > 2 * (aa + interceptors))
            return {jet, mech, bomber, tank, bomber, escort};
        if (aa + interceptors >= at && aa + interceptors >= 4)
            return {mech, tank, shield, mech, tank, escort};
        return {bomber, tank, mech, shield, tank, escort};
    }

    std::pair<int, int> spawn_cell(int type, int k) const {
        // Two six-unit groups abreast, subsequent ranks one column back.
        constexpr int offset[] = {0, 1, -1, 2, -2, 3};
        const int width = R_.map.attack_w;
        const bool control = style_ == "tankball";
        const int x = control ? (width / 2 + width - (k / 7) % width) % width : width - 1 - (k / 12) % width;
        const int y0 = control ? R_.map.h * (k % 7 + 1) / 8 :
                       R_.map.h / 2 + ((k / 6) % 2 ? 1 : -1) * (R_.map.h / 5) + offset[k % 6];
        if (type == U_JET) return {x, y0};
        for (int off = 0; off < R_.map.h; ++off)
            for (int sgn : {1, -1}) {
                const int y = y0 + sgn * off;
                if (y < 1 || y >= R_.map.h - 1) continue;
                bool rock = false;
                for (const Rect& rc : R_.map.rocks)
                    if (rc.contains(x, y)) rock = true;
                if (!rock) return {x, y};
            }
        return {x, y0};
    }

    sj::Value unit_entry(const Pick& pk, int k) const {
        const auto c = spawn_cell(pk.type, k);
        sj::Value e = sj::Value::object();
        e.set("type", sj::Value::str(U_NAMES[pk.type]));
        if (pk.module >= 0) e.set("module", sj::Value::str(B_NAMES[pk.module]));
        if (pk.bomb) e.set("bomb", sj::Value::boolean(true));
        e.set("x", sj::Value::integer(c.first));
        e.set("y", sj::Value::integer(c.second));
        e.set("program", sj::Value::str(pk.program));
        const bool shared = style_ == "marshal" || style_ == "skyhammer";
        if (pk.param_key || shared) {
            sj::Value params = sj::Value::object();
            if (pk.param_key) params.set(pk.param_key, sj::Value::boolean(true));
            if (shared) params.set("team_memory", sj::Value::boolean(true));
            e.set("params", params);
        }
        return e;
    }

    // Split the opening across seconds 0, 1, 2 to spread out unit process
    // startup. Keep unspent money for the next reinforcement.
    sj::Value attack_plan(const sj::Value& obs) {
        const std::vector<Pick> mix = composition(read_buildings(obs, 40), read_units(obs, 40));
        int money = static_cast<int>(obs.get_int("money", 0));
        int k = 0, last = 0;
        const int cap = R_.seat_max_units(seat_);
        const auto buy = [&](int limit) {
            sj::Value units = sj::Value::array();
            while (k < cap && static_cast<int>(units.a.size()) < limit) {
                const Pick& pk = mix[k % mix.size()];
                if (pick_cost(pk) > money) break;
                money -= pick_cost(pk);
                units.push(unit_entry(pk, k++));
            }
            return units;
        };
        // Scale the ranks with the seat's capacity. Cost still bounds each purchase.
        sj::Value opening = buy((cap + 2) / 3);
        const int batch = (cap + 5) / 6;
        const int step = style_ == "marshal" ? 30 : 15;
        sj::Value waves = sj::Value::array();
        for (int at = 1; at < R_.battle_ticks / R_.tick_rate - 10 && k < cap; ++at) {
            if (at > 2 && at % step) continue;
            if (static_cast<int>(waves.a.size()) >= R_.max_waves) break;
            money += R_.seat_income(seat_) * (at - last);
            last = at;
            sj::Value units = buy(std::min(batch, R_.max_wave_items - (k - static_cast<int>(opening.a.size()))));
            if (units.a.empty()) continue;
            sj::Value w = sj::Value::object();
            w.set("at", sj::Value::integer(at));
            w.set("units", units);
            waves.push(w);
        }
        sj::Value plan = sj::Value::object();
        plan.set("units", opening);
        plan.set("waves", waves);
        return plan;
    }

};

#include "pilot.hpp"

// ================================================================ unit programs
// One unit or turret per process (siege-unit-1). It sees only what is near it, remembers what it has seen, and can
// talk to its side in short messages ("e <x> <y>": an enemy seen there).

class UnitBrain {
public:
    void init(const sj::Value& msg, const std::string& program) {
        program_ = program;
        if (const sj::Value* rv = msg.find("rules")) R_ = Rules::from_json(*rv);
        if (const sj::Value* sv = msg.find("self")) read_self(*sv);
        side_ = self_.get_string("side", "") == "attack" ? SIDE_ATK : SIDE_DEF;
        weapon_ = find_name(B_NAMES, B_COUNT, self_.get_string("type", ""));
        turret_ = weapon_ >= 0;
        if (!turret_) weapon_ = module();
        if (type() == U_MECH && program_ == "default") program_ = side_ == SIDE_ATK ? "assault" : "guard";
        if (program_ == "default")
            program_ = turret_ ? "sentry" : (type() == U_TRUCK ? "escort" : (side_ == SIDE_DEF ? "guard" : (type() == U_JET ? "strike" : "breaker")));
    }

    sj::Value act(const sj::Value& obs) {
        objective_ = -1;
        sj::Value o = think(obs);
        if (weapon_ == B_INTERCEPTOR) intercept(obs, o);
        else order(pick(obs), o);
        if (type() != U_JET) return o;
        const auto& jet = R_.u[U_JET];
        const i64 vx = self_.get_int("vx", 0), vy = self_.get_int("vy", 0);
        const sj::Value* mv = o.find("move");
        i64 gx = 0, gy = 0;
        if (!mv || !mv->is_array() || mv->a.size() != 2 || !mv->a[0].as_int(gx) || !mv->a[1].as_int(gy)) {
            o.set("throttle", sj::Value::integer(jet.min_speed));
            return o;
        }
        if (!R_.map.peaks.empty()) {
            if (!pilot_ready_) pilot_.init(R_);
            pilot_ready_ = true;
            // Release precedes movement, so the first simulated tick is already unloaded.
            const i64 limit = o.find("dropBomb") ? jet.speed : self_.get_int("speedLimit", jet.speed);
            pilot_.plan(sx(), sy(), vx, vy, limit, gx, gy);
            o.set("move", sj::ints({gx, gy}));
        }
        o.set("throttle", sj::Value::integer(Pilot::throttle(jet, vx, vy, gx - sx(), gy - sy())));
        return o;
    }

private:
    Pilot pilot_;
    bool pilot_ready_ = false;

    sj::Value think(const sj::Value& obs) {
        if (const sj::Value* sv = obs.find("self")) read_self(*sv);
        tick_ = static_cast<int>(obs.get_int("tick", 0));
        sj::Value o = sj::Value::object();
        if (flag("team_memory") && R_.memory_slots > 0) {
            if (const sj::Value* board = obs.find("memory")) {
                if (side_ == SIDE_ATK) scout(obs, *board, o);
                else coordinate(obs, *board, o);
            }
        }
        remember(obs);  // Current local sight overrides a scout's older map.
        if (type() == U_JET && (program_ == "strike" || program_ == "guard") && bomb_run(obs, o)) return o;
        if (program_ == "sentry") sentry(obs, o);
        else if (program_ == "guard") guard(obs, o);
        else if (program_ == "rush") rush(o);
        else if (program_ == "assault" && type() != U_JET) assault(o);
        else if (program_ == "escort") escort(obs, o);
        else if (program_ == "strike" || type() == U_JET) strike(o);
        else breaker(o);
        return o;
    }

private:
    Rules R_;
    std::string program_;
    sj::Value self_;
    int side_ = SIDE_ATK;
    bool turret_ = false;
    int weapon_ = -1;     // turret or truck module
    int objective_ = -1;  // preferred target for this decision only
    int tick_ = 0;
    std::map<int, VBuilding> known_;  // buildings seen so far, by id
    std::vector<int> field_;
    int field_tick_ = -1000;
    bool field_dirty_ = true;
    JetPlan jp_;
    bool has_post_ = false;
    i64 post_x_ = 0, post_y_ = 0;
    i64 report_x_ = 0, report_y_ = 0;  // last enemy position heard of
    int report_tick_ = -1000;
    std::vector<char> charted_;   // one static scouting report per building id
    int focus_id_ = -1;
    std::vector<char> rock_;        // assault: rock cells
    std::vector<int> rock_field_;   // assault: steps to the core round the rocks, -1 where unreachable

    void read_self(const sj::Value& s) { self_ = s; }
    int type() const { return find_name(U_NAMES, U_COUNT, self_.get_string("type", "")); }
    int module() const { return find_name(B_NAMES, B_COUNT, self_.get_string("module", "")); }
    // How far this unit sees: a gun truck as far as its chassis or its turret, whichever is farther.
    i64 vision() const {
        i64 v = R_.u[std::max(0, type())].vision;
        if (module() >= 0) v = std::max(v, R_.b[module()].vision);
        return v;
    }
    i64 sx() const { return self_.get_int(turret_ ? "cx" : "x", 0); }
    i64 sy() const { return self_.get_int(turret_ ? "cy" : "y", 0); }
    bool flag(const char* key) const {
        const sj::Value* p = self_.find("params");
        const sj::Value* v = p ? p->find(key) : nullptr;
        return v && v->is_bool() && v->b;
    }
    i64 core_x() const { return static_cast<i64>(R_.map.core_x) * R_.cell + R_.b[B_CORE].size * R_.cell / 2; }
    i64 core_y() const { return static_cast<i64>(R_.map.core_y) * R_.cell + R_.b[B_CORE].size * R_.cell / 2; }

    void post(sj::Value& o, int slot, const std::string& text) const {
        if (text.size() > static_cast<size_t>(R_.memory_slot_bytes)) return;
        sj::Value entry = sj::Value::object();
        entry.set("slot", sj::Value::integer(slot));
        entry.set("text", sj::Value::str(text));
        o.set("remember", std::move(entry));
    }

    // Opt-in scouts chart walls and turrets for later waves. Slot n holds building n+1;
    // the core is on the map already. Never re-import a report after checking it locally.
    void scout(const sj::Value& obs, const sj::Value& board, sj::Value& o) {
        if (charted_.empty()) charted_.resize(static_cast<size_t>(std::min(R_.max_buildings, R_.memory_slots)));
        for (const auto& entry : board.a) {
            const auto slot = static_cast<size_t>(entry.get_int("slot", -1));
            if (slot >= charted_.size() || charted_[slot]) continue;
            charted_[slot] = 1;
            VBuilding b;
            b.id = static_cast<int>(slot) + 1;
            if (known_.count(b.id)) continue;
            std::istringstream input(entry.get_string("text", ""));
            std::string kind;
            if (!(input >> kind >> b.x >> b.y >> b.hp)) continue;
            b.type = find_name(B_NAMES, B_COUNT, kind);
            if (b.type != B_WALL && !is_turret(b.type)) continue;
            b.size = R_.b[b.type].size;
            if (b.hp <= 0 || b.hp > R_.b[b.type].hp || b.x < 0 || b.y < 0 ||
                b.x > R_.map.w - b.size || b.y > R_.map.h - b.size) continue;
            known_[b.id] = b;
            field_dirty_ = true;
        }
        if (const auto* buildings = obs.find("buildings")) {
            for (const auto& b : buildings->a) {
                const auto id = b.get_int("id", 0);
                if (id <= 0 || static_cast<size_t>(id) > charted_.size() || charted_[id - 1]) continue;
                post(o, static_cast<int>(id - 1), b.get_string("type", "") + " " + std::to_string(b.get_int("x", 0)) +
                     " " + std::to_string(b.get_int("y", 0)) + " " + std::to_string(b.get_int("hp", 0)));
                break;
            }
        }
    }

    // Defenders call a wounded ground target twice a second. Only focus a target
    // in personal range. Guards can follow the last position after a scout dies.
    void coordinate(const sj::Value& obs, const sj::Value& board, sj::Value& o) {
        focus_id_ = -1;
        if (!board.a.empty() && board.a.front().get_int("slot", -1) == 0) {
            const auto& call = board.a.front();
            const auto stamp = call.get_int("tick", -1);
            std::istringstream input(call.get_string("text", ""));
            int id;
            i64 x, y;
            if (stamp >= 0 && stamp < tick_ && input >> id >> x >> y && id >= R_.first_attack_unit_id &&
                x >= 0 && x < R_.map.w * R_.cell && y >= 0 && y < R_.map.h * R_.cell) {
                if (tick_ - stamp <= R_.tick_rate) focus_id_ = id;
                if (stamp > report_tick_) {
                    report_tick_ = static_cast<int>(stamp);
                    report_x_ = x;
                    report_y_ = y;
                }
            }
        }
        const auto* units = obs.find("units");
        if (!units || tick_ % std::max(1, R_.tick_rate / 2) >= R_.decision_ticks) return;
        const sj::Value* target = nullptr;
        for (const auto& u : units->a) {
            if (u.get_string("side", "") != "attack" || u.get_string("type", "") == "jet") continue;
            if (!target || u.get_int("hp", 0) < target->get_int("hp", 0)) target = &u;
        }
        if (target) post(o, 0, std::to_string(target->get_int("id", 0)) + " " +
                         std::to_string(target->get_int("x", 0)) + " " + std::to_string(target->get_int("y", 0)));
    }

    // Keep buildings in sight up to date; forget the ones in sight that are gone.
    void remember(const sj::Value& obs) {
        if (turret_) return;
        std::map<int, bool> seen;
        if (const sj::Value* bl = obs.find("buildings")) {
            for (const sj::Value& b : bl->a) {
                VBuilding v;
                v.id = static_cast<int>(b.get_int("id", 0));
                v.type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                v.x = static_cast<int>(b.get_int("x", 0));
                v.y = static_cast<int>(b.get_int("y", 0));
                v.size = static_cast<int>(b.get_int("size", 1));
                v.hp = static_cast<int>(b.get_int("hp", 1));
                if (v.type < 0) continue;
                if (!known_.count(v.id)) field_dirty_ = true;
                known_[v.id] = v;
                seen[v.id] = true;
            }
        }
        const i64 r = vision();
        for (auto it = known_.begin(); it != known_.end();) {
            const VBuilding& b = it->second;
            if (!seen.count(b.id) && dist2_rect(b, sx(), sy(), R_.cell) < r * r * 8 / 10) {
                it = known_.erase(it);
                field_dirty_ = true;
            } else {
                ++it;
            }
        }
        if (const sj::Value* inbox = obs.find("inbox")) {
            for (const sj::Value& m : inbox->a) {
                const std::string text = m.get_string("text", "");
                long long x = 0, y = 0;
                if (std::sscanf(text.c_str(), "e %lld %lld", &x, &y) == 2) {
                    report_x_ = x;
                    report_y_ = y;
                    report_tick_ = tick_;
                }
            }
        }
    }

    std::vector<VBuilding> known() const {
        std::vector<VBuilding> out;
        for (const auto& kv : known_) out.push_back(kv.second);
        return out;
    }

    static i64 dist2_rect(const VBuilding& b, i64 px, i64 py, i64 cell) {
        const i64 x0 = b.x * cell, x1 = (b.x + b.size) * cell, y0 = b.y * cell, y1 = (b.y + b.size) * cell;
        const i64 dx = px < x0 ? x0 - px : (px > x1 ? px - x1 : 0);
        const i64 dy = py < y0 ? y0 - py : (py > y1 ? py - y1 : 0);
        return dx * dx + dy * dy;
    }

    i64 dist2(i64 x, i64 y) const { return (x - sx()) * (x - sx()) + (y - sy()) * (y - sy()); }
    i64 range() const { return self_.get_int("range", weapon_ >= 0 ? R_.b[weapon_].range : R_.u[type()].range); }

    struct Shot {
        int id = -1;
        i64 ax = 0, ay = 0;
        bool air = false;
    };

    // Both sides move before the shot. Each pass estimates the flight time to
    // the previous prediction. Add any ticks spent reloading before launch.
    Shot predict(int id, i64 tx, i64 ty, i64 vx, i64 vy, bool air) const {
        i64 ax = tx, ay = ty;
        const i64 speed = self_.get_int("shotSpeed", weapon_ >= 0 ? R_.b[weapon_].shot_speed : R_.u[type()].shot_speed);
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
            ax = sx() + (ax - sx()) * range() / d;
            ay = sy() + (ay - sy()) * range() / d;
        }
        if (type() == U_JET) {
            const i64 dx = ax - sx(), dy = ay - sy();
            const i64 fx = self_.get_int("vx", 0), fy = self_.get_int("vy", 0);
            if (!in_fire_cone(fx, fy, dx, dy, R_.u[U_JET].fire_cone_deg)) return {};
        }
        return {id, ax, ay, air};
    }

    // Fire is a one-decision request. A cooling gun can still turn to track.
    void order(const Shot& shot, sj::Value& a) const {
        if (shot.id < 0) return;
        if (type() != U_MECH) a.set("aimAt", sj::ints({shot.ax, shot.ay}));
        if (self_.get_int("cooldown", 0) > R_.decision_ticks) return;
        a.set("fire", sj::Value::boolean(true));
        if (type() != U_MECH) a.set("layer", sj::Value::str(shot.air ? "air" : "ground"));
        if (type() == U_MECH || weapon_ == B_MISSILE) a.set("target", sj::Value::integer(shot.id));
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
            if (p.get_string("side", "") != (side_ == SIDE_ATK ? "defense" : "attack")) continue;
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

    // Movement programs may ask for a particular target. Recheck it against
    // local sight and reach, then fall back to another target in this view.
    Shot pick(const sj::Value& obs) const {
        const int* damage = weapon_ >= 0 ? R_.b[weapon_].damage : R_.u[type()].damage;
        const auto* units = obs.find("units");
        const sj::Value* best = nullptr;
        Shot chosen;
        i64 best_d = 0, best_score = 0;
        if (units) {
            for (const auto& u : units->a) {
                if (u.get_string("side", "") == SIDE_NAMES[side_]) continue;
                const int ut = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                if (ut < 0 || damage[ut] <= 0) continue;
                const i64 x = u.get_int("x", 0), y = u.get_int("y", 0), d = dist2(x, y);
                if (d > range() * range()) continue;
                const Shot shot = predict(static_cast<int>(u.get_int("id", -1)), x, y,
                                          u.get_int("vx", 0), u.get_int("vy", 0), ut == U_JET);
                if (shot.id < 0) continue;
                if (shot.id == objective_) return shot;
                const i64 score = program_ == "escort" ? threat(u) * damage[ut] / std::max<i64>(1, u.get_int("hp", 1)) : 0;
                if (!best || (turret_ ? preferred(u, d, *best, best_d) : (score > best_score || (score == best_score && d < best_d)))) {
                    best = &u;
                    best_score = score;
                    best_d = d;
                    chosen = shot;
                }
            }
        }
        const auto* buildings = obs.find("buildings");
        if (side_ != SIDE_ATK || !buildings || (weapon_ >= 0 && (best || R_.b[weapon_].damage_building <= 0))) return chosen;
        for (const auto& visible : buildings->a) {
            const auto it = known_.find(static_cast<int>(visible.get_int("id", -1)));
            if (it == known_.end()) continue;
            const auto& b = it->second;
            const i64 d = dist2_rect(b, sx(), sy(), R_.cell);
            if (d > range() * range()) continue;
            const i64 half = b.size * R_.cell / 2;
            const Shot shot = predict(b.id, b.x * R_.cell + half, b.y * R_.cell + half, 0, 0, false);
            if (shot.id < 0) continue;
            if (b.id == objective_) return shot;
            if (chosen.id < 0 || d < best_d) {
                chosen = shot;
                best_d = d;
            }
        }
        return chosen;
    }

    // ---- sentry: report the nearest enemy, even if this turret cannot hit it
    void sentry(const sj::Value& obs, sj::Value& o) const {
        if (tick_ % R_.tick_rate >= R_.decision_ticks) return;
        const sj::Value* nearest = nullptr;
        i64 near_d = 0;
        if (const auto* units = obs.find("units")) {
            for (const auto& u : units->a) {
                if (u.get_string("side", "") != "attack") continue;
                const i64 d = dist2(u.get_int("x", 0), u.get_int("y", 0));
                if (!nearest || d < near_d) {
                    nearest = &u;
                    near_d = d;
                }
            }
        }
        if (nearest)
            o.set("say", sj::Value::str("e " + std::to_string(nearest->get_int("x", 0)) + " " + std::to_string(nearest->get_int("y", 0))));
    }

    // The turret's own priority from its plan: weakest first, a unit type first, or nearest.
    bool preferred(const sj::Value& a, i64 da, const sj::Value& b, i64 db) const {
        if (focus_id_ >= 0) {
            const bool af = a.get_int("id", 0) == focus_id_, bf = b.get_int("id", 0) == focus_id_;
            if (af != bf) return af;
        }
        const std::string pr = self_.get_string("priority", "nearest");
        if (pr == "weakest" && a.get_int("hp", 0) != b.get_int("hp", 0)) return a.get_int("hp", 0) < b.get_int("hp", 0);
        if (pr != "nearest" && pr != "weakest") {
            const bool am = a.get_string("type", "") == pr, bm = b.get_string("type", "") == pr;
            if (am != bm) return am;
        }
        if (da != db) return da < db;
        return a.get_int("id", 0) < b.get_int("id", 0);
    }

    // How dangerous an enemy unit is: its strongest hit per second, in thousandths.
    i64 threat(const sj::Value& u) const {
        const int ut = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
        if (ut < 0) return 0;
        int best = 0, cooldown = 1;
        if (ut == U_TRUCK) {
            const int m = find_name(B_NAMES, B_COUNT, u.get_string("module", ""));
            if (m < 0) return 0;
            for (int k = 0; k < U_COUNT; ++k) best = std::max(best, R_.b[m].damage[k]);
            cooldown = R_.b[m].cooldown;
        } else {
            best = R_.u[ut].damage_building;
            for (int k = 0; k < U_COUNT; ++k) best = std::max(best, R_.u[ut].damage[k]);
            cooldown = R_.u[ut].cooldown;
        }
        return static_cast<i64>(best) * 1000 * R_.tick_rate / std::max(1, cooldown);
    }

    // ---- escort: a gun truck stays a few cells behind the nearest friendly ground fighter it sees; with none in sight it
    // heads for the enemy core along the known path (attack) or goes back to its post by its own core (defense). It
    // shoots the enemy in range with the highest threat x share of health per shot.
    void escort(const sj::Value& obs, sj::Value& o) {
        if (!has_post_) {
            has_post_ = true;
            post_x_ = sx();
            post_y_ = sy();
        }
        const std::string mine = side_ == SIDE_ATK ? "attack" : "defense";
        const sj::Value* ul = obs.find("units");
        const sj::Value* leader = nullptr;
        i64 lead_d = 0;
        if (ul) {
            for (const sj::Value& u : ul->a) {
                const std::string t = u.get_string("type", "");
                if (u.get_string("side", "") != mine || (t != "tank" && t != "car" && t != "mech")) continue;
                const i64 dx = u.get_int("x", 0) - sx(), dy = u.get_int("y", 0) - sy();
                const i64 d2 = dx * dx + dy * dy;
                if (!leader || d2 < lead_d) {
                    leader = &u;
                    lead_d = d2;
                }
            }
        }
        const i64 gap = 3 * R_.cell;
        if (leader) {
            const i64 lx = leader->get_int("x", 0), ly = leader->get_int("y", 0);
            const i64 lvx = leader->get_int("vx", 0), lvy = leader->get_int("vy", 0);
            const i64 sp = isqrt(lvx * lvx + lvy * lvy);
            i64 tx = sx(), ty = sy();
            if (sp > 0) {
                tx = lx - lvx * gap / sp;
                ty = ly - lvy * gap / sp;
            } else {
                const i64 dx = sx() - lx, dy = sy() - ly, d = isqrt(dx * dx + dy * dy);
                if (d > gap) {
                    tx = lx + dx * gap / d;
                    ty = ly + dy * gap / d;
                }
            }
            o.set("move", sj::ints({tx, ty}));
        } else if (side_ == SIDE_ATK) {
            i64 mx = 0, my = 0;
            int blocker = -1;
            path_step(mx, my, blocker);
            o.set("move", sj::ints({mx, my}));
        } else {
            o.set("move", sj::ints({post_x_, post_y_}));
        }
    }

    // ---- guard: hold the post; chase ground attackers seen or reported within 14 cells of the core
    void guard(const sj::Value& obs, sj::Value& o) {
        if (!has_post_) {
            has_post_ = true;
            post_x_ = sx();
            post_y_ = sy();
        }
        const i64 alert = 14 * R_.cell;
        const sj::Value* best = nullptr;
        i64 best_d = 0;
        if (const sj::Value* ul = obs.find("units")) {
            for (const sj::Value& u : ul->a) {
                if (u.get_string("side", "") != "attack" || u.get_string("type", "") == "jet") continue;
                const i64 x = u.get_int("x", 0), y = u.get_int("y", 0);
                if ((x - core_x()) * (x - core_x()) + (y - core_y()) * (y - core_y()) > alert * alert) continue;
                const i64 d2 = (x - sx()) * (x - sx()) + (y - sy()) * (y - sy());
                if (!best || d2 < best_d) {
                    best = &u;
                    best_d = d2;
                }
            }
        }
        if (best) {
            o.set("move", sj::ints({best->get_int("x", 0), best->get_int("y", 0)}));
            objective_ = static_cast<int>(best->get_int("id", -1));
            return;
        }
        const bool fresh = tick_ - report_tick_ <= 2 * R_.tick_rate;
        const i64 rx = report_x_ - core_x(), ry = report_y_ - core_y();
        if (fresh && rx * rx + ry * ry <= alert * alert) {
            o.set("move", sj::ints({report_x_, report_y_}));
            return;
        }
        o.set("move", type() == U_JET ? sj::ints({core_x() - 6 * R_.cell, core_y()}) : sj::ints({post_x_, post_y_}));
    }

    // ---- rush: straight at the core
    void rush(sj::Value& o) const {
        o.set("move", sj::ints({core_x(), core_y()}));
    }

    // ---- assault: like the starter program's assault. The shortest way round the rocks to the core (buildings are
    // not avoided: the one in the way is shot), the core once in range, else the nearest turret in range.
    void assault(sj::Value& o) {
        const int W = R_.map.w, H = R_.map.h;
        const bool melee = type() == U_MECH;
        if (rock_field_.empty()) {
            std::vector<char> rock(static_cast<size_t>(W * H), 0);
            for (const Rect& rc : R_.map.rocks)
                for (int y = std::max(0, rc.y0); y < std::min(H, rc.y1); ++y)
                    for (int x = std::max(0, rc.x0); x < std::min(W, rc.x1); ++x) rock[static_cast<size_t>(y * W + x)] = 1;
            rock_ = rock;
            rock_field_.assign(static_cast<size_t>(W * H), -1);
            std::vector<int> queue;
            const int cs = R_.b[B_CORE].size;
            for (int y = R_.map.core_y; y < R_.map.core_y + cs; ++y)
                for (int x = R_.map.core_x; x < R_.map.core_x + cs; ++x) {
                    rock_field_[static_cast<size_t>(y * W + x)] = 0;
                    queue.push_back(y * W + x);
                }
            for (size_t h = 0; h < queue.size(); ++h) {
                const int c = queue[h], x = c % W, y = c / W;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx, ny = y + dy;
                        if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                        const size_t n = static_cast<size_t>(ny * W + nx);
                        if (rock_field_[n] >= 0 || rock[n]) continue;
                        if (dx && dy && (rock[static_cast<size_t>(y * W + nx)] || rock[static_cast<size_t>(ny * W + x)])) continue;
                        rock_field_[n] = rock_field_[static_cast<size_t>(c)] + 1;
                        queue.push_back(static_cast<int>(n));
                    }
            }
        }
        // Up to three cells down the field, no corner cutting; stop before a known building and name it the blocker.
        int x = static_cast<int>(std::max<i64>(0, std::min<i64>(W - 1, sx() / R_.cell)));
        int y = static_cast<int>(std::max<i64>(0, std::min<i64>(H - 1, sy() / R_.cell)));
        i64 mx = sx(), my = sy();
        int blocker = -1;
        for (int step = 0; step < 3; ++step) {
            const int here = rock_field_[static_cast<size_t>(y * W + x)];
            int best = here < 0 ? INT_MAX : here, bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy && (rock_[static_cast<size_t>(y * W + nx)] || rock_[static_cast<size_t>(ny * W + x)])) continue;
                    const int v = rock_field_[static_cast<size_t>(ny * W + nx)];
                    // A mech needs contact. On equally short routes, keep a straight approach to the core's face.
                    if (v >= 0 && (v < best || (melee && bx >= 0 && v == best && (!dx || !dy)))) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            int b = building_on(bx, by);
            if (melee && bx != x && by != y) {
                // A diagonal can touch a wall even when the destination cell is free.
                const int horizontal = building_on(bx, y), vertical = building_on(x, by);
                if (horizontal >= 0 || vertical >= 0) b = horizontal >= 0 ? horizontal : vertical;
            }
            if (b >= 0) {
                if (step == 0) blocker = b;
                break;
            }
            x = bx;
            y = by;
            mx = static_cast<i64>(x) * R_.cell + R_.cell / 2;
            my = static_cast<i64>(y) * R_.cell + R_.cell / 2;
        }
        const i64 range = R_.u[std::max(0, type())].range;
        VBuilding core;
        core.type = B_CORE;
        core.x = R_.map.core_x;
        core.y = R_.map.core_y;
        core.size = R_.b[B_CORE].size;
        int target = -1;
        if (melee && blocker >= 0) {
            // Close to the near face even if the current cell is adjacent. Let the referee test reach and cover.
            const VBuilding& b = known_.at(blocker);
            mx = std::clamp(sx(), b.x * R_.cell, (b.x + b.size) * R_.cell);
            my = std::clamp(sy(), b.y * R_.cell, (b.y + b.size) * R_.cell);
            target = blocker;
        } else if (dist2_rect(core, sx(), sy(), R_.cell) <= range * range) {
            target = 0;
        } else if (blocker >= 0) {
            target = blocker;
        } else {
            i64 best = 0;
            for (const auto& kv : known_) {
                const VBuilding& b = kv.second;
                const i64 d2 = dist2_rect(b, sx(), sy(), R_.cell);
                if (is_turret(b.type) && d2 <= range * range && (target < 0 || d2 < best)) {
                    target = b.id;
                    best = d2;
                }
            }
        }
        o.set("move", sj::ints({mx, my}));
        objective_ = target;
    }

    // Dijkstra from the core over ground cells; known buildings cost extra (they must be shot through).
    void build_field() {
        const int W = R_.map.w, H = R_.map.h;
        std::vector<int> cost(static_cast<size_t>(W * H), 10);
        for (const Rect& rc : R_.map.rocks)
            for (int y = std::max(0, rc.y0); y < std::min(H, rc.y1); ++y)
                for (int x = std::max(0, rc.x0); x < std::min(W, rc.x1); ++x) cost[static_cast<size_t>(y * W + x)] = -1;
        for (const auto& kv : known_) {
            const VBuilding& b = kv.second;
            if (b.type == B_CORE) continue;
            for (int y = b.y; y < b.y + b.size; ++y)
                for (int x = b.x; x < b.x + b.size; ++x) cost[static_cast<size_t>(y * W + x)] = 10 + b.hp / 2;
        }
        field_.assign(static_cast<size_t>(W * H), 1 << 29);
        using QItem = std::pair<int, int>;
        std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;
        const int cs = R_.b[B_CORE].size;
        for (int y = R_.map.core_y; y < R_.map.core_y + cs; ++y)
            for (int x = R_.map.core_x; x < R_.map.core_x + cs; ++x) {
                field_[static_cast<size_t>(y * W + x)] = 0;
                pq.push({0, y * W + x});
            }
        while (!pq.empty()) {
            const QItem it = pq.top();
            pq.pop();
            if (it.first != field_[static_cast<size_t>(it.second)]) continue;
            const int x = it.second % W, y = it.second / W;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    const int c = cost[static_cast<size_t>(ny * W + nx)];
                    if (c < 0) continue;
                    if (dx && dy && (cost[static_cast<size_t>(y * W + nx)] != 10 || cost[static_cast<size_t>(ny * W + x)] != 10)) continue;
                    const int nd = it.first + (dx && dy ? c * 14 / 10 : c);
                    if (nd < field_[static_cast<size_t>(ny * W + nx)]) {
                        field_[static_cast<size_t>(ny * W + nx)] = nd;
                        pq.push({nd, ny * W + nx});
                    }
                }
        }
        field_dirty_ = false;
        field_tick_ = tick_;
    }

    int building_on(int x, int y) const {
        for (const auto& kv : known_) {
            const VBuilding& b = kv.second;
            if (x >= b.x && x < b.x + b.size && y >= b.y && y < b.y + b.size) return b.id;
        }
        return -1;
    }

    // Up to three cells along the cheapest known path to the core; it stops short of a known building in the way and
    // names it as the blocker when that building is the very next cell.
    void path_step(i64& mx, i64& my, int& blocker) {
        if (field_dirty_ || field_.empty() || tick_ - field_tick_ >= 60) build_field();
        const int W = R_.map.w, H = R_.map.h;
        int x = static_cast<int>(sx() / R_.cell), y = static_cast<int>(sy() / R_.cell);
        x = std::max(0, std::min(W - 1, x));
        y = std::max(0, std::min(H - 1, y));
        mx = sx();
        my = sy();
        blocker = -1;
        for (int step = 0; step < 3; ++step) {
            int best = field_[static_cast<size_t>(y * W + x)], bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    // Like the field: never cut the corner of a rock, a vehicle catches on it and stays there.
                    if (dx && dy && (field_[static_cast<size_t>(y * W + nx)] >= 1 << 29 || field_[static_cast<size_t>(ny * W + x)] >= 1 << 29)) continue;
                    const int v = field_[static_cast<size_t>(ny * W + nx)];
                    if (v < best) {
                        best = v;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            const int b = building_on(bx, by);
            if (b >= 0) {
                if (step == 0) blocker = b;
                break;
            }
            x = bx;
            y = by;
            mx = static_cast<i64>(x) * R_.cell + R_.cell / 2;
            my = static_cast<i64>(y) * R_.cell + R_.cell / 2;
        }
    }

    // ---- breaker: follow the cheapest known path to the core, shoot what blocks it; with focus_turrets first pick
    // off anti-ground turrets in reach
    void breaker(sj::Value& o) {
        i64 mx = 0, my = 0;
        int blocker = -1;
        path_step(mx, my, blocker);
        const i64 range = R_.u[std::max(0, type())].range;
        int target = -1;
        const auto core = known_.find(0);
        if (core != known_.end() && dist2_rect(core->second, sx(), sy(), R_.cell) <= range * range * 8 / 10) {
            target = 0;
            mx = sx();
            my = sy();
        } else if (blocker >= 0) {
            target = blocker;
        }
        if (target < 0 && flag("focus_turrets")) {
            i64 best = 0;
            for (const auto& kv : known_) {
                const VBuilding& b = kv.second;
                if (!is_turret(b.type) || R_.b[b.type].damage[U_TANK] <= 0) continue;
                const i64 d2 = dist2_rect(b, sx(), sy(), R_.cell);
                if (d2 > range * range) continue;
                if (target < 0 || d2 < best) {
                    target = b.id;
                    best = d2;
                }
            }
        }
        o.set("move", sj::ints({mx, my}));
        objective_ = target;
    }

    // Inside the reach of a known anti-air gun, missile launcher or autocannon.
    bool covered_by_aa(const VBuilding& t) const {
        const i64 tx = static_cast<i64>(t.x) * R_.cell + t.size * R_.cell / 2;
        const i64 ty = static_cast<i64>(t.y) * R_.cell + t.size * R_.cell / 2;
        for (const auto& kv : known_) {
            const VBuilding& b = kv.second;
            if (b.type != B_AA && b.type != B_MISSILE && b.type != autocannon) continue;
            const i64 r = R_.b[b.type].range + R_.cell;
            const i64 ax = static_cast<i64>(b.x) * R_.cell + b.size * R_.cell / 2;
            const i64 ay = static_cast<i64>(b.y) * R_.cell + b.size * R_.cell / 2;
            if ((tx - ax) * (tx - ax) + (ty - ay) * (ty - ay) <= r * r) return true;
        }
        return false;
    }

    int pick_target() const {
        int best = -1;
        i64 best_score = 0;
        for (const auto& kv : known_) {
            const VBuilding& b = kv.second;
            int pref = 0;
            if (b.type == B_AT || b.type == B_INTERCEPTOR || b.type == autocannon) pref = 3;
            else if (b.type == B_CORE) pref = 2;
            else if (b.type == B_MG) pref = 1;
            else continue;
            if (flag("avoid_aa") && b.type != B_CORE && covered_by_aa(b)) continue;
            const i64 bx = static_cast<i64>(b.x) * R_.cell + b.size * R_.cell / 2 - sx();
            const i64 by = static_cast<i64>(b.y) * R_.cell + b.size * R_.cell / 2 - sy();
            const i64 score = pref * 100000000LL - (bx * bx + by * by) / 1000;
            if (best < 0 || score > best_score) {
                best = b.id;
                best_score = score;
            }
        }
        return best;
    }

    // A bomb falls at the *current* point, not ahead of the aircraft. Fly over
    // the first local cluster before resuming the ordinary rocket runs.
    bool bomb_run(const sj::Value& obs, sj::Value& o) {
        const auto* loaded = self_.find("bomb");
        if (!loaded || !loaded->is_bool() || !loaded->b) return false;
        const auto& bomb = R_.u[U_JET].bomb;
        const i64 reach2 = bomb.splash * bomb.splash;
        int best = -1, priority = -1, covered = 0;
        i64 tx = 0, ty = 0, nearest = 0;
        const auto consider = [&](int id, i64 x, i64 y, int value) {
            const i64 dx = x - sx(), dy = y - sy(), d2 = dx * dx + dy * dy;
            if (d2 <= reach2 * 3 / 4) covered += value;
            if (value > priority || (value == priority && d2 < nearest)) {
                best = id;
                priority = value;
                nearest = d2;
                tx = x;
                ty = y;
            }
        };
        if (const auto* units = obs.find("units")) {
            for (const auto& u : units->a) {
                if (u.get_string("side", "") == SIDE_NAMES[side_] || u.get_string("type", "") == "jet") continue;
                const i64 x = u.get_int("x", 0) + u.get_int("vx", 0) * bomb.fall_ticks;
                const i64 y = u.get_int("y", 0) + u.get_int("vy", 0) * bomb.fall_ticks;
                consider(static_cast<int>(u.get_int("id", -1)), x, y, 2);
            }
        }
        if (side_ == SIDE_ATK) {
            if (const auto* buildings = obs.find("buildings")) {
                for (const auto& b : buildings->a) {
                    const i64 half = b.get_int("size", 1) * R_.cell / 2;
                    const int value = b.get_string("type", "") == "wall" ? 1 : 2;
                    consider(static_cast<int>(b.get_int("id", -1)), b.get_int("x", 0) * R_.cell + half,
                             b.get_int("y", 0) * R_.cell + half, value);
                }
            }
        }
        if (best < 0) return false;
        o.set("move", sj::ints({tx, ty}));
        objective_ = best;
        if (covered >= 2 || (priority == 1 && covered == 1)) o.set("dropBomb", sj::Value::boolean(true));
        return true;
    }

    // ---- strike: attack runs on a known building (fly at the core until one is seen), then on and round again
    void strike(sj::Value& o) {
        const auto find = [&](int id) -> const VBuilding* {
            const auto it = known_.find(id);
            return it == known_.end() ? nullptr : &it->second;
        };
        const VBuilding* tb = find(jp_.target);
        if (jp_.mode == 0 && !tb) {
            jp_.target = pick_target();
            tb = find(jp_.target);
        }
        const int cd = static_cast<int>(self_.get_int("cooldown", 0));
        const bool fired = cd > jp_.last_cd;
        jp_.last_cd = cd;
        const i64 vx = self_.get_int("vx", 0), vy = self_.get_int("vy", 0);
        if (jp_.mode == 0 && tb) {
            const i64 tx = static_cast<i64>(tb->x) * R_.cell + tb->size * R_.cell / 2;
            const i64 ty = static_cast<i64>(tb->y) * R_.cell + tb->size * R_.cell / 2;
            const i64 d2 = (tx - sx()) * (tx - sx()) + (ty - sy()) * (ty - sy());
            if (fired || d2 < 4 * R_.cell * R_.cell) {
                const i64 sp = std::max<i64>(1, isqrt(vx * vx + vy * vy));
                jp_.mode = 1;
                jp_.until = tick_ + 45;
                jp_.ex = std::max<i64>(R_.cell, std::min<i64>(sx() + vx * 9 * R_.cell / sp, (R_.map.w - 1) * R_.cell));
                jp_.ey = std::max<i64>(R_.cell, std::min<i64>(sy() + vy * 9 * R_.cell / sp, (R_.map.h - 1) * R_.cell));
            } else {
                o.set("move", sj::ints({tx, ty}));
                objective_ = tb->id;
                return;
            }
        }
        if (jp_.mode == 1) {
            if (tick_ >= jp_.until) {
                jp_.mode = 0;
                jp_.target = -1;
            }
            o.set("move", sj::ints({jp_.ex, jp_.ey}));
            return;
        }
        o.set("move", sj::ints({core_x(), core_y()}));
    }
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string style = "starter";
    bool unit_mode = false;
    sj::Value plan;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--style") style = argv[i + 1];

        if (std::string(argv[i]) == "--plan") {
            std::ifstream in(argv[i + 1], std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            try {
                plan = sj::parse(text.str());
            } catch (const std::exception& ex) {
                std::cerr << "bot: plan " << argv[i + 1] << ": " << ex.what() << "\n";
            }
        }
    }
    for (int i = 1; i < argc; ++i)
        if (std::string(argv[i]) == "--unit") unit_mode = true;
    std::string line;
    if (unit_mode) {
        // One unit or turret (siege-unit-1).
        UnitBrain brain;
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
                    const sj::Value* self = msg.find("self");
                    brain.init(msg, self ? self->get_string("program", "default") : "default");
                } catch (const std::exception& ex) {
                    std::cerr << "unit: " << ex.what() << "\n";
                }
                std::cout << "{\"t\":\"ready\"}\n" << std::flush;
            } else if (t == "obs") {
                sj::Value act = sj::Value::object();
                try {
                    if (const sj::Value* obs = msg.find("obs")) act = brain.act(*obs);
                } catch (const std::exception& ex) {
                    std::cerr << "unit: " << ex.what() << "\n";
                }
                sj::Value r = sj::Value::object();
                r.set("t", sj::Value::str("act"));
                r.set("turn", sj::Value::integer(msg.get_int("turn", 0)));
                r.set("act", act);
                std::cout << sj::dump(r) << "\n" << std::flush;
            } else if (t == "end") {
                break;
            }
        }
        return 0;
    }
    Bot bot(style, plan);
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
                bot.init(msg);
            } catch (const std::exception& ex) {
                std::cerr << "bot: " << ex.what() << '\n';
            }
            sj::Value r = sj::Value::object();
            r.set("t", sj::Value::str("ready"));
            r.set("proto", sj::Value::str("aae-step-1"));
            std::cout << sj::dump(r) << '\n' << std::flush;
        } else if (t == "obs") {
            sj::Value act = sj::Value::object();
            try {
                const sj::Value* obs = msg.find("obs");
                if (obs) act = bot.act(*obs);
            } catch (const std::exception& ex) {
                std::cerr << "bot: " << ex.what() << '\n';
                act = sj::Value::object();
            }
            sj::Value r = sj::Value::object();
            r.set("t", sj::Value::str("act"));
            r.set("proto", sj::Value::str("aae-step-1"));
            r.set("turn", sj::Value::integer(msg.get_int("turn", 0)));
            r.set("act", act);
            std::cout << sj::dump(r) << '\n' << std::flush;
        } else if (t == "end") {
            break;
        }
    }
    return 0;
}
