// AI Siege engine. The defense side builds a base around its core; both sides buy vehicles and drive them, including
// gun trucks with turret weapons and mechs with short-range siege hammers.
// Each side may have several seats (rules.match.roles); every seat owns its own buildings, units and budget share.
// Integer positions only (1 cell = rules.world.cell units), integer square roots, table angles. No randomness.
#pragma once

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "team_memory.hpp"
#include "trig.hpp"

namespace siege {

using i64 = int64_t;

inline i64 isqrt(i64 v) {
    if (v <= 0) return 0;
    i64 r = static_cast<i64>(std::sqrt(static_cast<double>(v)));
    while (r > 0 && r * r > v) --r;
    while ((r + 1) * (r + 1) <= v) ++r;
    return r;
}

// Angle (whole degrees, 0 = +x, 90 = +y) whose table direction best matches (dx, dy).
inline int best_angle(i64 dx, i64 dy) {
    if (dx == 0 && dy == 0) return 0;
    int best = 0;
    i64 best_dot = LLONG_MIN;
    for (int k = 0; k < 360; ++k) {
        const i64 d = dx * cos_deg(k) + dy * sin_deg(k);
        if (d > best_dot) {
            best_dot = d;
            best = k;
        }
    }
    return best;
}

// Signed shortest turn from a to b, in (-180, 180].
inline int angle_diff(int a, int b) {
    const int d = ((b - a) % 360 + 360) % 360;
    return d > 180 ? d - 360 : d;
}

// Inclusive half-angle between the velocity and the displacement to the aim
// point. Compare sin(limit - angle) with zero without rounding vector lengths.
inline bool in_fire_cone(i64 vx, i64 vy, i64 dx, i64 dy, int degrees) {
    if (degrees < 0 || degrees > 180 || (vx == 0 && vy == 0) || (dx == 0 && dy == 0)) return false;
    const i64 dot = vx * dx + vy * dy;
    const i64 cross = std::abs(vx * dy - vy * dx);
    if (degrees == 0) return cross == 0 && dot > 0;
    return dot * sin_deg(degrees) >= cross * cos_deg(degrees);
}

enum Side { SIDE_DEF = 0, SIDE_ATK = 1 };
inline constexpr const char* SCORE_VERSION = "siege-percent@1";
inline constexpr i64 FULL_SCORE_MILLI = 100000;
// Keep existing replay indices stable, including core = 6.
enum BType { B_WALL = 0, B_AT, B_MG, B_AA, B_MINE, B_MISSILE, B_CORE, B_INTERCEPTOR, B_AUTOCANNON, B_COUNT };
enum UType { U_TANK = 0, U_CAR, U_JET, U_TRUCK, U_MECH, U_COUNT };
enum PKind { P_TANK = 0, P_CAR, P_ROCKET, P_AT, P_MG, P_AA, P_MISSILE, P_AUTOCANNON, P_COUNT };
enum Layer { L_GROUND = 0, L_AIR, L_ROCKET, L_HOMING };
enum Priority { PR_NEAREST = 0, PR_WEAKEST, PR_TANK, PR_CAR, PR_JET, PR_TRUCK, PR_MECH, PR_COUNT };
enum Phase { PH_BUILD = 0, PH_DEPLOY, PH_BATTLE, PH_END };

inline const char* const SIDE_NAMES[2] = {"defense", "attack"};
inline const char* const B_NAMES[B_COUNT] = {"wall", "at_gun", "mg_tower", "aa_gun", "mine", "missile", "core", "interceptor",
                                           "autocannon"};
inline const char* const U_NAMES[U_COUNT] = {"tank", "car", "jet", "gun_truck", "mech"};
inline const char* const P_NAMES[P_COUNT] = {"tank_shell", "car_shell", "rocket", "at_shell", "mg_bullet", "aa_flak", "missile",
                                           "autocannon_shell"};
inline const char* const PR_NAMES[PR_COUNT] = {"nearest", "weakest", "tank", "car", "jet", "gun_truck", "mech"};
inline const char* const PH_NAMES[4] = {"build", "deploy", "battle", "end"};

inline int find_name(const char* const* names, int n, const std::string& s) {
    for (int k = 0; k < n; ++k) {
        if (s == names[k]) return k;
    }
    return -1;
}

// Interceptors lock ammunition instead of spawning a projectile.
inline int mount_projectile_kind(int weapon) {
    switch (weapon) {
        case B_AT: return P_AT;
        case B_MG: return P_MG;
        case B_AA: return P_AA;
        case B_MISSILE: return P_MISSILE;
        case B_AUTOCANNON: return P_AUTOCANNON;
        default: return -1;
    }
}

// Turrets fire and run a program; the same weapons are the modules a gun truck can carry (rules.units.gun_truck.modules).
inline bool is_turret(int t) { return t == B_INTERCEPTOR || mount_projectile_kind(t) >= 0; }

struct Rect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // cells, half-open
    bool contains(int x, int y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
};

struct BuildingRule {
    int size = 1, cost = 0, hp = 1;
    i64 weight = 1;
    i64 vision = 0;       // turrets: how far their program sees
    int build_ticks = 0;  // construction time when built during the battle
    i64 range = 0;
    int cooldown = 0, turn_deg = 0;
    i64 shot_speed = 0;
    int damage[U_COUNT] = {};
    int damage_building = 0;  // turrets: what this weapon does to a building when an attack-side gun truck carries it
    i64 trigger_radius = 0, blast_radius = 0;
    int steer_deg = 0;  // missile: most it turns toward its target per tick
    i64 flight = 0;     // missile: how far it flies before it expires
};

struct BombRule {
    i64 loaded_speed = 0, splash = 0;
    int fall_ticks = 0, damage_building = 0, damage_core = 0, damage_wall = 0;
    int damage[U_COUNT] = {};
};

// A gun truck's rule is only its chassis (cost, hp, size, movement, vision); its weapon is the turret it carries.
struct UnitRule {
    int cost = 0, hp = 1;
    i64 vision = 0;  // how far the unit's program sees
    i64 radius = 0, speed = 0, min_speed = 0, accel = 0, range = 0;
    int cooldown = 0;
    int damage_building = 0;
    int damage_core = 0;  // jet rockets only
    int damage[U_COUNT] = {};
    i64 splash = 0, shot_speed = 0;
    int fire_cone_deg = 180;
    BombRule bomb;
    i64 weight_speed_penalty = 0;
};

struct MapRule {
    std::string id, name;
    int w = 0, h = 0, attack_w = 0;
    Rect build;
    int core_x = 0, core_y = 0;
    std::vector<Rect> rocks;
    std::vector<Rect> peaks;  // high mountains: rock to the ground, and a jet touching one is destroyed; may reach past the map edge
};

// req() returns a reference into its first argument; GCC 13+ wrongly flags the temporary path string.
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-reference"
#endif
struct Rules {
    std::string version;
    int seat_count = 2;
    std::vector<int> seat_side;      // per seat: SIDE_DEF or SIDE_ATK
    std::vector<int> side_seats[2];  // seats of each side, ascending
    int tick_rate = 30, battle_ticks = 2700, decision_ticks = 3, score_event_ticks = 15;
    int max_message_bytes = 64;
    int memory_slots = 0, memory_slot_bytes = 0;
    // rules.limits. Building ids are 0 (core), 1, 2, ...; defense unit ids first_unit_id, first_unit_id + 1, ...;
    // attack unit ids first_attack_unit_id, ... (two ranges, so an id says nothing about the other side's purchases).
    int first_unit_id = 1001;
    int first_attack_unit_id = 5001;
    int max_params_bytes = 1024;  // a unit's or turret's params, as compact JSON text
    int max_waves = 30;           // per seat; later ones are rejected
    int max_wave_items = 200;     // per seat, all waves together
    int max_program_name = 32;    // characters
    i64 cell = 1000, air_margin = 3000, arrive_dist = 60;
    int side_start[2] = {600, 600};   // money at the start, per side
    int side_income[2] = {6, 6};      // money per second during the battle, per side
    i64 build_block_radius = 3000;    // no building within this distance of an enemy unit during the battle
    int build_start_pct = 10, repair_hp_per_tick = 2, repair_cost_pct = 50;
    int repair_budget_per_second = 30;  // health a second for all the defense's repairs together, every seat's
    int repair_delay_seconds = 0;       // a building hit at tick H heals no earlier than tick H + this * tick_rate
    int side_max_units[2] = {8, 12};
    int max_buildings = 120;
    BuildingRule b[B_COUNT];
    UnitRule u[U_COUNT];
    std::vector<int> modules;  // building types a gun truck can carry
    i64 proj_radius = 150, extra_range = 1000;
    int score_core = 70, score_buildings = 10, score_money = 15, score_breach = 15;
    MapRule map;

    // A side's total split evenly over its seats; the first seats get the remainder.
    static int share(int total, const std::vector<int>& seats, int seat) {
        const int n = static_cast<int>(seats.size());
        int pos = 0;
        while (pos < n && seats[static_cast<size_t>(pos)] != seat) ++pos;
        return total / n + (pos < total % n ? 1 : 0);
    }
    int side_of(int s) const { return seat_side[static_cast<size_t>(s)]; }
    int seat_start(int s) const { return share(side_start[side_of(s)], side_seats[side_of(s)], s); }
    int seat_income(int s) const { return share(side_income[side_of(s)], side_seats[side_of(s)], s); }
    int seat_max_units(int s) const { return share(side_max_units[side_of(s)], side_seats[side_of(s)], s); }
    int seat_max_buildings(int s) const { return share(max_buildings, side_seats[SIDE_DEF], s); }

    static const sj::Value& req(const sj::Value& o, const char* key, const std::string& path) {
        const sj::Value* v = o.find(key);
        if (!v) throw std::runtime_error("rules: missing " + path + "." + key);
        return *v;
    }
    static i64 req_int(const sj::Value& o, const char* key, const std::string& path) {
        int64_t x = 0;
        if (!req(o, key, path).as_int(x)) throw std::runtime_error("rules: " + path + "." + key + " must be an integer");
        return x;
    }
    static Rect req_rect(const sj::Value& v, const std::string& path) {
        int64_t q[4];
        if (!v.is_array() || v.a.size() != 4) throw std::runtime_error("rules: " + path + " must be [x0,y0,x1,y1]");
        for (int k = 0; k < 4; ++k) {
            if (!v.a[static_cast<size_t>(k)].as_int(q[k])) throw std::runtime_error("rules: " + path + " must hold integers");
        }
        Rect r;
        r.x0 = static_cast<int>(q[0]);
        r.y0 = static_cast<int>(q[1]);
        r.x1 = static_cast<int>(q[2]);
        r.y1 = static_cast<int>(q[3]);
        if (r.x1 <= r.x0 || r.y1 <= r.y0) throw std::runtime_error("rules: " + path + " is empty");
        return r;
    }
    static void damage_table(const sj::Value& o, int out[U_COUNT], const std::string& path) {
        const sj::Value& d = req(o, "damage", path);
        for (int k = 0; k < U_COUNT; ++k) out[k] = static_cast<int>(req_int(d, U_NAMES[k], path + ".damage"));
    }
    // Older rules use the ordinary building value for every target.
    static int special_damage(const sj::Value& damage, const char* key, int fallback, const std::string& path) {
        const sj::Value* v = damage.find(key);
        if (!v) return fallback;
        if (!v->is_int() || v->i < 0 || v->i > INT_MAX)
            throw std::runtime_error("rules: " + path + ".damage." + key + " must be a nonnegative integer");
        return static_cast<int>(v->i);
    }

    static Rules from_json(const sj::Value& j) {
        Rules r;
        r.version = j.get_string("version", "");
        const sj::Value& m = req(j, "match", "");
        const sj::Value& roles = req(m, "roles", "match");
        if (!roles.is_array() || roles.a.size() < 2) throw std::runtime_error("rules: match.roles must list the seats");
        r.seat_count = static_cast<int>(roles.a.size());
        for (int s = 0; s < r.seat_count; ++s) {
            const sj::Value& rv = roles.a[static_cast<size_t>(s)];
            const std::string role = rv.is_string() ? rv.s : "";
            const int side = role == "defense" ? SIDE_DEF : (role == "attack" ? SIDE_ATK : -1);
            if (side < 0) throw std::runtime_error("rules: match.roles entries must be \"defense\" or \"attack\"");
            r.seat_side.push_back(side);
            r.side_seats[side].push_back(s);
        }
        if (r.side_seats[SIDE_DEF].empty() || r.side_seats[SIDE_ATK].empty())
            throw std::runtime_error("rules: match.roles needs at least one defense and one attack seat");
        r.tick_rate = static_cast<int>(req_int(m, "tick_rate", "match"));
        r.battle_ticks = static_cast<int>(req_int(m, "battle_ticks", "match"));
        r.decision_ticks = static_cast<int>(req_int(m, "decision_ticks", "match"));
        r.score_event_ticks = static_cast<int>(req_int(m, "score_event_ticks", "match"));
        r.max_message_bytes = static_cast<int>(req_int(m, "max_message_bytes", "match"));
        const auto memory_limit = [&m](const char* key) {
            const sj::Value& v = req(m, key, "match");
            if (!v.is_int() || v.i < 1 || v.i > INT_MAX)
                throw std::runtime_error(std::string("rules: match.") + key + " must be a positive integer");
            return static_cast<int>(v.i);
        };
        r.memory_slots = memory_limit("memory_slots");
        r.memory_slot_bytes = memory_limit("memory_slot_bytes");
        if (r.battle_ticks < 1 || r.tick_rate < 1 || r.decision_ticks < 1) throw std::runtime_error("rules: bad tick counts");

        const sj::Value& w = req(j, "world", "");
        r.cell = req_int(w, "cell", "world");
        r.air_margin = req_int(w, "air_margin", "world");
        r.arrive_dist = req_int(w, "arrive_dist", "world");

        const sj::Value& ec = req(j, "economy", "");
        r.side_start[SIDE_DEF] = r.side_start[SIDE_ATK] = static_cast<int>(req_int(ec, "start", "economy"));
        r.side_income[SIDE_DEF] = r.side_income[SIDE_ATK] = static_cast<int>(req_int(ec, "income_per_second", "economy"));
        r.build_block_radius = req_int(ec, "build_block_radius", "economy");
        r.build_start_pct = static_cast<int>(req_int(ec, "build_start_hp_percent", "economy"));
        r.repair_hp_per_tick = static_cast<int>(req_int(ec, "repair_hp_per_tick", "economy"));
        r.repair_cost_pct = static_cast<int>(req_int(ec, "repair_cost_percent", "economy"));
        r.repair_budget_per_second = static_cast<int>(req_int(ec, "repair_budget_per_second", "economy"));
        r.repair_delay_seconds = static_cast<int>(req_int(ec, "repair_delay_seconds", "economy"));
        if (r.repair_hp_per_tick < 1 || r.repair_budget_per_second < 1) throw std::runtime_error("rules: repairs must heal");
        if (r.repair_delay_seconds < 0) throw std::runtime_error("rules: economy.repair_delay_seconds must be >= 0");

        const sj::Value& d = req(j, "defense", "");
        r.max_buildings = static_cast<int>(req_int(d, "max_buildings", "defense"));
        r.side_max_units[SIDE_DEF] = static_cast<int>(req_int(d, "max_units", "defense"));
        const sj::Value& core = req(d, "core", "defense");
        r.b[B_CORE].size = static_cast<int>(req_int(core, "size", "defense.core"));
        r.b[B_CORE].hp = static_cast<int>(req_int(core, "hp", "defense.core"));
        const sj::Value& bl = req(d, "buildings", "defense");
        for (int t = 0; t < B_COUNT; ++t) {
            if (t == B_CORE) continue;
            const std::string path = std::string("defense.buildings.") + B_NAMES[t];
            const sj::Value& o = req(bl, B_NAMES[t], "defense.buildings");
            BuildingRule& br = r.b[t];
            br.size = static_cast<int>(req_int(o, "size", path));
            br.cost = static_cast<int>(req_int(o, "cost", path));
            br.build_ticks = static_cast<int>(req_int(o, "build_ticks", path));
            if (t != B_MINE) br.hp = static_cast<int>(req_int(o, "hp", path));
            if (is_turret(t)) {
                br.weight = req_int(o, "weight", path);
                if (br.weight < 1) throw std::runtime_error("rules: weight must be positive in " + path);
                br.vision = req_int(o, "vision", path);
                br.range = req_int(o, "range", path);
                br.cooldown = static_cast<int>(req_int(o, "cooldown", path));
                br.turn_deg = static_cast<int>(req_int(o, "turn_deg", path));
                br.shot_speed = req_int(o, "shot_speed", path);
                damage_table(o, br.damage, path);
                // Only attacking trucks can damage buildings. An autocannon ground round stops at one without damage.
                br.damage_building = static_cast<int>(req_int(req(o, "damage", path), "building", path + ".damage"));
                if (br.damage_building < 0 || ((t == B_AA || t == B_MISSILE || t == B_AUTOCANNON) && br.damage_building != 0))
                    throw std::runtime_error("rules: " + path + ".damage.building must be 0 for anti-air guns, missiles and autocannons, else >= 0");
                if (t == B_INTERCEPTOR) {
                    if (br.cooldown < 1 || br.range < 0 || br.shot_speed < 1)
                        throw std::runtime_error("rules: bad interceptor flight in " + path);
                    if (br.damage_building != 0) throw std::runtime_error("rules: an interceptor cannot damage buildings");
                    for (int dmg : br.damage)
                        if (dmg != 0) throw std::runtime_error("rules: an interceptor cannot damage units");
                }
            }
            if (t == B_MISSILE) {
                br.steer_deg = static_cast<int>(req_int(o, "steer_deg", path));
                br.flight = req_int(o, "flight", path);
                if (br.steer_deg < 1 || br.flight < 1 || br.shot_speed < 1) throw std::runtime_error("rules: bad missile flight in " + path);
            }
            if (t == B_MINE) {
                br.trigger_radius = req_int(o, "trigger_radius", path);
                br.blast_radius = req_int(o, "blast_radius", path);
                damage_table(o, br.damage, path);
            }
            if (br.size < 1 || br.cost < 0) throw std::runtime_error("rules: bad size or cost in " + path);
        }

        const sj::Value& a = req(j, "attack", "");
        r.side_max_units[SIDE_ATK] = static_cast<int>(req_int(a, "max_units", "attack"));

        const sj::Value& ul = req(j, "units", "");
        for (int t = 0; t < U_COUNT; ++t) {
            const std::string path = std::string("units.") + U_NAMES[t];
            const sj::Value& o = req(ul, U_NAMES[t], "units");
            UnitRule& ur = r.u[t];
            ur.cost = static_cast<int>(req_int(o, "cost", path));
            ur.hp = static_cast<int>(req_int(o, "hp", path));
            ur.radius = req_int(o, "radius", path);
            ur.vision = req_int(o, "vision", path);
            ur.speed = req_int(o, "speed", path);
            ur.accel = req_int(o, "accel", path);
            if (t == U_TRUCK) {
                ur.weight_speed_penalty = req_int(o, "weight_speed_penalty", path);
                if (ur.weight_speed_penalty < 0 || ur.speed < 1) throw std::runtime_error("rules: bad truck speed or penalty");
                const sj::Value& ml = req(o, "modules", path);
                if (!ml.is_array() || ml.a.empty()) throw std::runtime_error("rules: " + path + ".modules must list turrets");
                for (const sj::Value& mv : ml.a) {
                    const int bt = mv.is_string() ? find_name(B_NAMES, B_COUNT, mv.s) : -1;
                    if (bt < 0 || !is_turret(bt)) throw std::runtime_error("rules: " + path + ".modules may only list turrets");
                    if (ur.weight_speed_penalty && r.b[bt].weight - 1 > (ur.speed - 1) / ur.weight_speed_penalty)
                        throw std::runtime_error("rules: module too heavy for truck: " + mv.s);
                    r.modules.push_back(bt);
                }
                continue;
            }
            ur.range = req_int(o, "range", path);
            ur.cooldown = static_cast<int>(req_int(o, "cooldown", path));
            if (t != U_MECH) ur.shot_speed = req_int(o, "shot_speed", path);
            const sj::Value& dmg = req(o, "damage", path);
            ur.damage_building = static_cast<int>(req_int(dmg, "building", path + ".damage"));
            for (int k = 0; k < U_COUNT; ++k) ur.damage[k] = static_cast<int>(req_int(dmg, U_NAMES[k], path + ".damage"));
            if (t == U_JET) {
                ur.damage_core = special_damage(dmg, "core", ur.damage_building, path);
                ur.min_speed = req_int(o, "min_speed", path);
                ur.splash = req_int(o, "splash", path);
                ur.fire_cone_deg = static_cast<int>(req_int(o, "fire_cone_deg", path));
                const sj::Value& bomb = req(o, "bomb", path);
                const std::string bp = path + ".bomb";
                const i64 fall = req_int(bomb, "fall_ticks", bp);
                ur.bomb.loaded_speed = req_int(bomb, "loaded_speed", bp);
                ur.bomb.splash = req_int(bomb, "splash", bp);
                if (fall < 1 || fall > INT_MAX - r.battle_ticks || ur.bomb.splash < 0 ||
                    ur.bomb.loaded_speed < ur.min_speed || ur.bomb.loaded_speed > ur.speed)
                    throw std::runtime_error("rules: bad bomb parameters in " + bp);
                ur.bomb.fall_ticks = static_cast<int>(fall);
                const sj::Value& bomb_damage = req(bomb, "damage", bp);
                ur.bomb.damage_building = static_cast<int>(req_int(bomb_damage, "building", bp + ".damage"));
                ur.bomb.damage_core = special_damage(bomb_damage, "core", ur.bomb.damage_building, bp);
                ur.bomb.damage_wall = special_damage(bomb_damage, "wall", ur.bomb.damage_building, bp);
                damage_table(bomb, ur.bomb.damage, bp);
                if (ur.bomb.damage[U_JET] != 0) throw std::runtime_error("rules: bombs cannot damage jets");
            }
        }

        const sj::Value& p = req(j, "projectile", "");
        r.proj_radius = req_int(p, "radius", "projectile");
        r.extra_range = req_int(p, "extra_range", "projectile");
        const sj::Value& sc = req(j, "score", "");
        const auto points = [&sc](const char* key) {
            const i64 n = req_int(sc, key, "score");
            if (n < 0 || n > 100) throw std::runtime_error("rules: score weights must be in [0,100]");
            return static_cast<int>(n);
        };
        r.score_core = points("core");
        r.score_buildings = points("buildings");
        r.score_money = points("money");
        r.score_breach = points("breach_time");
        if (r.score_core + r.score_money + r.score_breach != 100 || r.score_buildings > r.score_core)
            throw std::runtime_error("rules: invalid percentage weights");
        const i64 funds = r.side_start[SIDE_ATK] + i64(r.side_income[SIDE_ATK]) * (r.battle_ticks / r.tick_rate);
        if (r.b[B_CORE].hp < 1 || r.side_start[SIDE_ATK] < 0 || r.side_income[SIDE_ATK] < 0 || funds < 1 || funds > INT_MAX)
            throw std::runtime_error("rules: invalid core health or full-match budget");

        const sj::Value& lm = req(j, "limits", "");
        r.first_unit_id = static_cast<int>(req_int(lm, "first_unit_id", "limits"));
        r.first_attack_unit_id = static_cast<int>(req_int(lm, "first_attack_unit_id", "limits"));
        r.max_params_bytes = static_cast<int>(req_int(lm, "max_params_bytes", "limits"));
        r.max_waves = static_cast<int>(req_int(lm, "max_waves", "limits"));
        r.max_wave_items = static_cast<int>(req_int(lm, "max_wave_items", "limits"));
        r.max_program_name = static_cast<int>(req_int(lm, "max_program_name_chars", "limits"));
        if (r.max_params_bytes < 1 || r.max_waves < 1 || r.max_wave_items < 1 || r.max_program_name < 1)
            throw std::runtime_error("rules: limits must be positive");
        // Every building id (the core, the opening bases, every wave item) stays below the first unit id.
        if (r.first_unit_id <= r.max_buildings + static_cast<int>(r.side_seats[SIDE_DEF].size()) * r.max_wave_items)
            throw std::runtime_error("rules: limits.first_unit_id must be above every building id");
        // A side's units: at most its unit limit at the start, then one per wave item.
        const auto most_units = [&r](int side) {
            return r.side_max_units[side] + static_cast<int>(r.side_seats[side].size()) * r.max_wave_items;
        };
        if (r.first_attack_unit_id < r.first_unit_id + most_units(SIDE_DEF))
            throw std::runtime_error("rules: limits.first_attack_unit_id must be above every defense unit id");
        if (r.first_attack_unit_id + most_units(SIDE_ATK) > 1000000)
            throw std::runtime_error("rules: unit ids must stay below 1000000");

        const sj::Value& mp = req(j, "map", "");
        r.map.id = mp.get_string("id", "");
        r.map.name = mp.get_string("name", "");
        r.map.w = static_cast<int>(req_int(mp, "w", "map"));
        r.map.h = static_cast<int>(req_int(mp, "h", "map"));
        r.map.attack_w = static_cast<int>(req_int(mp, "attack_w", "map"));
        r.map.build = req_rect(req(mp, "build_zone", "map"), "map.build_zone");
        const sj::Value& cv = req(mp, "core", "map");
        int64_t cx = 0, cy = 0;
        if (!cv.is_array() || cv.a.size() != 2 || !cv.a[0].as_int(cx) || !cv.a[1].as_int(cy))
            throw std::runtime_error("rules: map.core must be [x,y]");
        r.map.core_x = static_cast<int>(cx);
        r.map.core_y = static_cast<int>(cy);
        const sj::Value& rocks = req(mp, "rocks", "map");
        if (!rocks.is_array()) throw std::runtime_error("rules: map.rocks must be an array");
        for (size_t k = 0; k < rocks.a.size(); ++k) r.map.rocks.push_back(req_rect(rocks.a[k], "map.rocks"));
        if (const sj::Value* peaks = mp.find("peaks")) {
            if (!peaks->is_array()) throw std::runtime_error("rules: map.peaks must be an array");
            for (const sj::Value& rect : peaks->a) r.map.peaks.push_back(req_rect(rect, "map.peaks"));
        }
        if (r.map.w < 8 || r.map.h < 8 || r.map.attack_w < 1 || r.map.attack_w >= r.map.w)
            throw std::runtime_error("rules: bad map size");
        return r;
    }
};
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic pop
#endif

// A program can aim without firing. A trigger is consumed by at most
// one shot and all these fields are replaced at the next decision.
struct FireOrder {
    bool fire = false, has_aim = false;
    i64 ax = 0, ay = 0;
    int layer = -1;      // L_GROUND or L_AIR
    int target = -1;     // unit id for a missile, unit or building id for a hammer
    int intercept = -1;  // authoritative id resolved from the observer's order
};

struct Building {
    int id = 0;  // == index in Engine::bs
    int type = B_WALL;
    int seat = -1;  // owner; -1 for the core
    int x = 0, y = 0, size = 1;
    int hp = 1, max_hp = 1;
    bool alive = true;
    int aim = 180;
    int cooldown = 0;
    int priority = PR_NEAREST;
    int build_left = 0;      // ticks of construction left; it cannot fire until 0
    bool repairing = false;  // being repaired now
    int hit_tick = -1000000;  // the last tick it took damage; repairs wait repair_delay_seconds after it
    std::string program = "default";  // turrets: the program it runs
    sj::Value params;
    FireOrder order;
    int next_round = 1;  // first sightings in this turret's own view
};

// Mines are kept apart from the other buildings so they never show up in the attack side's view or ids.
struct Mine {
    int x = 0, y = 0, seat = 0;
    int armed_at = 0;  // tick from which it can go off
    bool alive = true;
};

struct Unit {
    int id = 0;  // the side's first unit id (rules.limits) + how many units that side bought before it
    int type = U_TANK;
    int seat = 0, side = SIDE_ATK;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    int hp = 1, max_hp = 1;
    bool spawned = false, alive = true;
    int spawn_tick = 0;
    int cooldown = 0;
    bool has_move = false;
    i64 mx = 0, my = 0;
    i64 throttle = 0;  // Jet's requested speed, independent of heading and bomb load.
    int aim = -1;     // turret angle for drawing, -1 = follow the hull; a gun truck's barrel angle (it turns)
    int module = -1;  // gun truck: the building type of the turret it carries
    bool bomb = false, drop_bomb = false;  // one carried bomb, one pending release
    bool crashed = false;                  // a jet that flew into a high mountain this tick
    std::string program = "default";  // the program it runs
    sj::Value params;                 // what the plan told it
    FireOrder order;
    int next_round = 1;  // first sightings in this unit's own view

    // A crash is immediate, before weapons and projectile collisions.
    // Damage from this tick's hits is still settled simultaneously later.
    bool active() const { return alive && spawned && !crashed && hp > 0; }
};

// Lock a single interception to a round in flight. If the round lands or
// expires first, the interception goes away with it. Its launcher can die.
struct Incoming {
    int id = 0, side = SIDE_ATK, seat = 0;
    i64 x = 0, y = 0;
    bool alive = true;
    struct Lock {
        int id = 0, seat = 0;
        i64 x = 0, y = 0, impact_tick = -1;
    } lock;
    // Keep an observer's number through loss of sight, but release all
    // mappings with the round. Observer ids are unique within a half.
    std::map<int, int> local_ids;
    int local_id(int observer) const {
        const auto it = local_ids.find(observer);
        return it == local_ids.end() ? 0 : it->second;
    }
};

struct FallingBomb : Incoming {
    int jet = 0, impact_tick = 0;
};

struct Projectile : Incoming {
    int kind = P_TANK;
    int layer = L_GROUND;
    i64 vx = 0, vy = 0;
    static constexpr i64 FLIGHT_SCALE = 10000;
    i64 left = 0;  // remaining flight distance in 1/10000 world units
    i64 burst_x = 0, burst_y = 0;  // rocket aim point at launch
    int damage_building = 0, damage_core = 0;
    int damage[U_COUNT] = {};
    i64 splash = 0;
    int target = -1;  // missile: index into Engine::us of the unit it chases
    int launch_tick = -1;  // a missile starts steering only after launch

    // Round up the actual displacement once per tick. Dropping fractions at
    // every sample would let diagonal shots travel beyond their range.
    i64 tick_distance() const {
        const i64 squared = (vx * vx + vy * vy) * FLIGHT_SCALE * FLIGHT_SCALE;
        return squared ? isqrt(squared - 1) + 1 : FLIGHT_SCALE;
    }

    // Keep the original samples until the last one. Check contact there
    // before expiring, even if only a fraction of a step remained.
    bool sample(i64 sx, i64 sy, i64 distance, i64 k, i64 n) {
        const bool last = left * n <= distance * k;
        const i64 num = last ? left : k, den = last ? distance : n;
        x = sx + vx * num / den;
        y = sy + vy * num / den;
        return last;
    }
};

struct Hit {
    bool on_unit = false;
    int index = 0;  // index into us or bs
    int damage = 0;
    const char* by = "";
    int by_seat = -1;
    int hammer_event = -1;  // fill in the HP actually lost once damage is settled
};

class Engine {
public:
    Rules R;
    std::vector<Building> bs;  // bs[0] is the core
    std::vector<Mine> mines;
    std::vector<Unit> us;
    std::vector<Projectile> ps;
    std::vector<sj::Value> events;  // events of the current turn
    int phase = PH_BUILD;
    int tick = 0;
    bool finished = false;
    int breach_tick = -1;
    std::string end_reason;
    std::vector<int> spent;  // per seat, everything bought
    std::vector<int> money;  // per seat, money in hand
    // Building score (DESIGN 已定 2026-12-09): the value of the opening base (buildings placed before the battle, no
    // mines, no core) and of every building destroyed so far, opening or built later.
    int opening_value = 0, destroyed_value = 0;

    void init(const Rules& rules, uint64_t /*seed*/) {
        R = rules;
        const MapRule& m = R.map;
        rock_.assign(static_cast<size_t>(m.w * m.h), 0);
        occ_.assign(static_cast<size_t>(m.w * m.h), -1);
        mine_.assign(static_cast<size_t>(m.w * m.h), -1);
        for (const auto* rects : {&m.rocks, &m.peaks})
            for (const Rect& rc : *rects) {
                for (int y = std::max(0, rc.y0); y < std::min(m.h, rc.y1); ++y)
                    for (int x = std::max(0, rc.x0); x < std::min(m.w, rc.x1); ++x) rock_[idx(x, y)] = 1;
            }
        bs.clear();
        mines.clear();
        us.clear();
        ps.clear();
        bombs_.clear();
        Building core;
        core.id = 0;
        core.type = B_CORE;
        core.x = m.core_x;
        core.y = m.core_y;
        core.size = R.b[B_CORE].size;
        core.hp = core.max_hp = R.b[B_CORE].hp;
        bs.push_back(core);
        mark(bs[0], 0);
        phase = PH_BUILD;
        tick = 0;
        finished = false;
        breach_tick = -1;
        end_reason.clear();
        spent.assign(static_cast<size_t>(R.seat_count), 0);
        money.assign(static_cast<size_t>(R.seat_count), 0);
        repair_debt_.assign(static_cast<size_t>(R.seat_count), 0);
        for (int sd = 0; sd < 2; ++sd) side_units_[sd].clear();
        rejections_.assign(static_cast<size_t>(R.seat_count), 0);
        rejection_details_.assign(static_cast<size_t>(R.seat_count), 0);
        missed_.assign(static_cast<size_t>(R.seat_count), 0);
        waves_.assign(static_cast<size_t>(R.seat_count), std::vector<Wave>());
        for (int sd = 0; sd < 2; ++sd) {
            inbox_[sd].clear();
            outbox_[sd].clear();
            memory_[sd].clear();
        }
        memory_writes_.a.clear();
        repair_below_.assign(static_cast<size_t>(R.seat_count), 0);
        for (int s = 0; s < R.seat_count; ++s) money[static_cast<size_t>(s)] = R.seat_start(s);
        opening_value = destroyed_value = 0;
        next_proj_ = 1;
        static_built_ = static_units_ = false;
        built_sent_ = 0;
        units_sent_ = 0;
        events.clear();
        last_score_tick_ = 0;
        last_score_ = 0;
        push_score_event();
    }

    int side_of(int seat) const { return R.side_of(seat); }

    // One referee turn: build, deploy, or decision_ticks ticks of battle. Returns the effective action per seat.
    std::vector<sj::Value> turn(const std::vector<sj::Value>& actions) {
        events.clear();
        rejection_groups_.clear();
        memory_writes_.a.clear();
        std::vector<sj::Value> eff(static_cast<size_t>(R.seat_count), sj::Value::object());
        if (finished) return eff;
        if (phase == PH_BUILD) {
            // The defense plan: opening base, opening units, waves, repair threshold.
            apply_build(actions, eff);
            for (int s : R.side_seats[SIDE_DEF]) {
                const sj::Value& act = actions[static_cast<size_t>(s)];
                sj::Value& e = eff[static_cast<size_t>(s)];
                sj::Value accepted = sj::Value::array();
                apply_units(s, act.find("units"), accepted);
                e.set("units", accepted);
                e.set("waves", read_waves(s, act.find("waves")));
                int64_t below = 0;
                if (const sj::Value* rp = act.find("repair")) {
                    if (!rp->is_object() || !rp->find("below") || !rp->find("below")->as_int(below) || below < 0 || below > 100) below = 0;
                }
                repair_below_[static_cast<size_t>(s)] = static_cast<int>(below);
                sj::Value rv = sj::Value::object();
                rv.set("below", sj::Value::integer(below));
                e.set("repair", rv);
            }
            phase = PH_DEPLOY;
        } else if (phase == PH_DEPLOY) {
            // The attack plan: opening units and waves.
            for (int s : R.side_seats[SIDE_ATK]) {
                const sj::Value& act = actions[static_cast<size_t>(s)];
                sj::Value accepted = sj::Value::array();
                apply_units(s, act.find("units"), accepted);
                eff[static_cast<size_t>(s)].set("units", accepted);
                eff[static_cast<size_t>(s)].set("waves", read_waves(s, act.find("waves")));
            }
            static_units_ = true;
            phase = PH_BATTLE;
        } else if (phase == PH_BATTLE) {
            // Choose one writer for each side and slot across all seats before
            // recording effective actions. A losing writer's other orders stand.
            PendingMemory pending[2];
            std::vector<sj::Value> applied;
            for (int s = 0; s < R.seat_count; ++s)
                applied.push_back(apply_agents(s, actions[static_cast<size_t>(s)], pending[side_of(s)]));
            for (int sd = 0; sd < 2; ++sd) commit_memory(sd, pending[sd], applied);
            for (int s = 0; s < R.seat_count; ++s) {
                eff[static_cast<size_t>(s)].set("agents", std::move(applied[static_cast<size_t>(s)]));
                // The seat's host lists the units and turrets that did not answer in time; keep that in the replay.
                const sj::Value* missed = actions[static_cast<size_t>(s)].find("missed");
                if (missed && missed->is_array() && !missed->a.empty()) {
                    sj::Value ids = sj::Value::array();
                    for (const sj::Value& v : missed->a) {
                        int64_t id = 0;
                        if (v.as_int(id) && id >= 0 && id < 1000000 && ids.a.size() < 256) ids.push(sj::Value::integer(id));
                    }
                    missed_[static_cast<size_t>(s)] += static_cast<int>(ids.a.size());
                    eff[static_cast<size_t>(s)].set("missed", ids);
                    const sj::Value* cut = actions[static_cast<size_t>(s)].find("cpuCut");  // its CPU for the turn ran out
                    if (cut && cut->is_bool() && cut->b) eff[static_cast<size_t>(s)].set("cpuCut", *cut);
                }
            }
            // Assign bomb ids in purchase order, before tick T's movement.
            for (Unit& u : us)
                if (u.drop_bomb) drop_bomb(u);
            for (int k = 0; k < R.decision_ticks && !finished; ++k) step_tick();
            if (!finished) number_visible_rounds();
            // Messages said this turn are read at the next decision, in sender order.
            for (int sd = 0; sd < 2; ++sd) {
                std::stable_sort(outbox_[sd].begin(), outbox_[sd].end(),
                                 [](const std::pair<int, std::string>& a, const std::pair<int, std::string>& b) { return a.first < b.first; });
                inbox_[sd].swap(outbox_[sd]);
                outbox_[sd].clear();
            }
        }
        return eff;
    }

    // Both branches use one common denominator and round only the sum. Two 31-bit
    // denominators times 100,000 millipoints fit in a signed 128-bit intermediate.
    i64 attack_score_milli() const {
        using Wide = __int128_t;
        Wide num, den;
        if (breach_tick >= 0) {
            const Wide funds = R.side_start[SIDE_ATK] + Wide(R.side_income[SIDE_ATK]) * (R.battle_ticks / R.tick_rate);
            Wide saved = funds;
            for (int seat : R.side_seats[SIDE_ATK]) saved -= spent[static_cast<size_t>(seat)];
            den = funds * R.battle_ticks;
            num = R.score_core * den + R.score_money * saved * R.battle_ticks
                + R.score_breach * funds * (R.battle_ticks - breach_tick);
        } else {
            // Only damage counts during play. A destroyed reinforcement counts
            // even with no opening buildings, when its share is immediately full.
            const Wide hp = bs[0].max_hp, left = std::clamp(bs[0].hp, 0, bs[0].max_hp);
            const Wide base = std::max(1, opening_value);
            const Wide destroyed = std::min<Wide>(destroyed_value, base);
            den = hp * base;
            num = R.score_core * (hp - left) * base + R.score_buildings * destroyed * left;
        }
        num *= 1000;
        const i64 q = static_cast<i64>(num / den);
        const Wide twice = 2 * (num % den);
        return q + (twice > den || (twice == den && q % 2 != 0));
    }

    sj::Value seat_scores(i64 attack) const {
        sj::Value scores = sj::Value::array();
        for (int s = 0; s < R.seat_count; ++s)
            scores.push(sj::Value::milli(side_of(s) == SIDE_ATK ? attack : FULL_SCORE_MILLI - attack));
        return scores;
    }

    // ---- observations -------------------------------------------------------------------------------------------

    sj::Value observation(int seat) const {
        sj::Value o = sj::Value::object();
        const int side = side_of(seat);
        o.set("seat", sj::Value::integer(seat));
        o.set("role", sj::Value::str(SIDE_NAMES[side]));
        sj::Value mates = sj::Value::array();
        for (int s : R.side_seats[side])
            if (s != seat) mates.push(sj::Value::integer(s));
        o.set("teammates", mates);
        o.set("money", sj::Value::integer(money[static_cast<size_t>(seat)]));
        o.set("income", sj::Value::integer(R.seat_income(seat)));
        // Only one's own side's money is shown (DESIGN 已定 2026-12-09): the other side's would give away what it
        // spent on mines and units.
        sj::Value mb = sj::Value::array();
        for (int s : R.side_seats[side]) {
            sj::Value q = sj::Value::object();
            q.set("seat", sj::Value::integer(s));
            q.set("money", sj::Value::integer(money[static_cast<size_t>(s)]));
            mb.push(q);
        }
        o.set("teamMoney", mb);
        if (phase == PH_BUILD && side == SIDE_DEF) {
            o.set("phase", sj::Value::str("build"));
            o.set("maxUnits", sj::Value::integer(R.seat_max_units(seat)));
            o.set("maxBuildings", sj::Value::integer(R.seat_max_buildings(seat)));
        } else if (phase == PH_DEPLOY && side == SIDE_ATK) {
            o.set("phase", sj::Value::str("deploy"));
            o.set("maxUnits", sj::Value::integer(R.seat_max_units(seat)));
            o.set("buildings", buildings_obs(false));
            o.set("waveBuildings", wave_buildings_obs());
            o.set("units", unit_kinds_obs(false));
            o.set("waveUnits", unit_kinds_obs(true));
        } else if (phase == PH_BATTLE) {
            // Every unit and turret of this seat gets its own view; the seat's host passes each to its process.
            o.set("phase", sj::Value::str("battle"));
            o.set("tick", sj::Value::integer(tick));
            // Only explicit team communications are identical for the whole side. Send each once per seat;
            // the unit host attaches both to individual views. Sighting and projectile data stay local.
            sj::Value memory = sj::Value::array();
            for (const auto& entry : memory_[side]) memory.push(entry.second);
            o.set("memory", std::move(memory));
            sj::Value inbox = sj::Value::array();
            inbox.a.reserve(inbox_[side].size());
            for (const auto& m : inbox_[side]) {
                sj::Value q = sj::Value::object();
                q.set("from", sj::Value::integer(m.first));
                q.set("text", sj::Value::str(m.second));
                inbox.push(std::move(q));
            }
            o.set("inbox", std::move(inbox));
            sj::Value agents = sj::Value::object();
            for (const Unit& u : us)
                if (u.seat == seat && u.active()) agents.set(std::to_string(u.id), unit_view(u));
            for (const Building& b : bs)
                if (b.seat == seat && b.alive && is_turret(b.type)) agents.set(std::to_string(b.id), turret_view(b));
            o.set("agents", agents);
        } else {
            o.set("phase", sj::Value::str("wait"));
        }
        return o;
    }

    // ---- replay frames ------------------------------------------------------------------------------------------

    sj::Value frame(bool with_map) const {
        sj::Value f = sj::Value::object();
        f.set("tick", sj::Value::integer(tick));
        f.set("phase", sj::Value::str(PH_NAMES[phase]));
        if (with_map) {
            f.set("map", map_json());
            sj::Value roles = sj::Value::array();
            for (int s = 0; s < R.seat_count; ++s) roles.push(sj::Value::str(SIDE_NAMES[side_of(s)]));
            f.set("roles", roles);
            f.set("cell", sj::Value::integer(R.cell));
            f.set("tickRate", sj::Value::integer(R.tick_rate));
            f.set("battleTicks", sj::Value::integer(R.battle_ticks));
            sj::Value kinds = sj::Value::object();
            sj::Value kb = sj::Value::array(), ku = sj::Value::array(), kp = sj::Value::array();
            for (int k = 0; k < B_COUNT; ++k) kb.push(sj::Value::str(B_NAMES[k]));
            for (int k = 0; k < U_COUNT; ++k) ku.push(sj::Value::str(U_NAMES[k]));
            for (int k = 0; k < P_COUNT; ++k) kp.push(sj::Value::str(P_NAMES[k]));
            kinds.set("buildings", kb);
            kinds.set("units", ku);
            kinds.set("projectiles", kp);
            f.set("kinds", kinds);
            sj::Value ranges = sj::Value::object();
            for (int k = 0; k < B_COUNT; ++k) {
                if (is_turret(k)) ranges.set(B_NAMES[k], sj::Value::integer(R.b[k].range));
            }
            for (int k = 0; k < U_COUNT; ++k)
                if (k != U_TRUCK) ranges.set(U_NAMES[k], sj::Value::integer(R.u[k].range));  // a truck has its module's
            f.set("ranges", ranges);
            sj::Value bt = sj::Value::object();
            for (int k = 0; k < B_COUNT; ++k)
                if (k != B_CORE) bt.set(B_NAMES[k], sj::Value::integer(R.b[k].build_ticks));
            f.set("buildTicks", bt);
        }
        // Static tables go out once, in the frame right after the turn that created them.
        if (static_built_ && built_sent_ != static_cast<int>(bs.size() + mines.size())) {
            built_sent_ = static_cast<int>(bs.size() + mines.size());
            sj::Value st = sj::Value::array();
            for (const Building& b : bs) st.push(sj::ints({b.id, b.type, b.x, b.y, b.size, b.max_hp, b.priority, b.seat}));
            f.set("buildingsStatic", st);
            sj::Value bp = sj::Value::array();
            for (const Building& b : bs) {
                if (!is_turret(b.type)) continue;
                sj::Value row = sj::Value::array();
                row.push(sj::Value::integer(b.id));
                row.push(sj::Value::str(b.program));
                bp.push(row);
            }
            f.set("buildingPrograms", bp);
            sj::Value ms = sj::Value::array();
            for (const Mine& m : mines) ms.push(sj::ints({m.x, m.y, m.seat}));
            f.set("minesStatic", ms);
        }
        if (static_built_) {
            sj::Value alive = sj::Value::array();
            for (size_t k = 0; k < mines.size(); ++k) {
                if (mines[k].alive) alive.push(sj::Value::integer(static_cast<i64>(k)));
            }
            f.set("mines", alive);
        }
        if (static_built_ && units_sent_ != static_cast<int>(us.size())) {
            units_sent_ = static_cast<int>(us.size());
            sj::Value st = sj::Value::array();
            for (const Unit& u : us) st.push(sj::ints({u.id, u.type, u.spawn_tick, u.x, u.y, u.max_hp, u.seat}));
            f.set("unitsStatic", st);
            sj::Value up = sj::Value::array();
            for (const Unit& u : us) {
                sj::Value row = sj::Value::array();
                row.push(sj::Value::integer(u.id));
                row.push(sj::Value::str(u.program));
                up.push(row);
            }
            f.set("unitPrograms", up);
            sj::Value um = sj::Value::array();
            for (const Unit& u : us) {
                if (u.module < 0) continue;
                sj::Value row = sj::Value::array();
                row.push(sj::Value::integer(u.id));
                row.push(sj::Value::str(B_NAMES[u.module]));
                um.push(row);
            }
            f.set("unitModules", um);
        }
        f.set("score", seat_scores(attack_score_milli()));
        sj::Value mo = sj::Value::array();
        for (int s = 0; s < R.seat_count; ++s) mo.push(sj::Value::integer(money[static_cast<size_t>(s)]));
        f.set("money", mo);
        sj::Value sp = sj::Value::array();
        for (int cost : spent) sp.push(sj::Value::integer(cost));
        f.set("spent", sp);
        sj::Value bl = sj::Value::array();
        for (const Building& b : bs) {
            if (b.alive) bl.push(sj::ints({b.id, b.hp, b.aim, b.build_left, b.repairing ? 1 : 0}));
        }
        f.set("buildings", bl);
        sj::Value ul = sj::Value::array();
        sj::Value loaded = sj::Value::array();
        for (const Unit& u : us) {
            if (!u.spawned || !u.alive) continue;
            ul.push(sj::ints({u.id, u.type, u.x, u.y, u.vx, u.vy, u.hp, u.aim, u.seat}));
            if (u.bomb) loaded.push(sj::Value::integer(u.id));
        }
        f.set("units", ul);
        f.set("loadedJets", loaded);
        sj::Value pl = sj::Value::array();
        for (const Projectile& p : ps) {
            if (!p.alive) continue;
            auto& row = pl.push(sj::ints({p.id, p.kind, p.x, p.y, p.vx, p.vy, p.side}));
            // Replay height only. Keep the existing seven columns and the player observation unchanged.
            if (p.kind == P_AUTOCANNON) row.push(sj::Value::integer(p.layer == L_AIR ? 1 : 0));
        }
        f.set("projectiles", pl);
        sj::Value said = sj::Value::array();
        for (int sd = 0; sd < 2; ++sd)
            for (const auto& m : inbox_[sd]) {
                sj::Value row = sj::Value::array();
                row.push(sj::Value::integer(m.first));
                row.push(sj::Value::str(m.second));
                said.push(row);
            }
        if (!said.a.empty()) f.set("say", said);
        if (!memory_writes_.a.empty()) f.set("memoryWrites", memory_writes_);
        return f;
    }

    // Ranks and scores are per side, as aae teams: team 0 = defense, team 1 = attack.
    sj::Value result() const {
        sj::Value r = sj::Value::object();
        const i64 attack = attack_score_milli(), defense = FULL_SCORE_MILLI - attack;
        r.set("tick", sj::Value::integer(tick));
        r.set("domain", sj::Value::str("team"));
        r.set("winner", sj::Value::null());
        // The runner requires an ordered list of team IDs even on equal points.
        r.set("ranks", attack > defense ? sj::ints({SIDE_ATK, SIDE_DEF}) : sj::ints({SIDE_DEF, SIDE_ATK}));
        sj::Value scores = sj::Value::object();
        scores.set(std::to_string(SIDE_DEF), sj::Value::milli(defense));
        scores.set(std::to_string(SIDE_ATK), sj::Value::milli(attack));
        r.set("scores", scores);
        r.set("reason", sj::Value::str(end_reason));
        return r;
    }

    // One tick of flight, also usable for prediction from a unit's observations.
    // A zero direction means hold the current heading. A lower throttle is a
    // target for braking, never an instantaneous limit on existing momentum.
    static void step_air_velocity(i64& vx, i64& vy, i64 dx, i64 dy, i64 throttle, i64 limit, const UnitRule& rule) {
        if (vx * vx + vy * vy > limit * limit) jet_vector(vx, vy, limit, vx, vy);
        if (dx == 0 && dy == 0) {
            dx = vx;
            dy = vy;
        }
        const i64 target = std::min(throttle, limit);
        i64 tx, ty;
        jet_vector(dx, dy, target, tx, ty);
        const auto norm2 = [](i64 x, i64 y) { return x * x + y * y; };
        const i64 accel2 = rule.accel * rule.accel;
        if (norm2(tx - vx, ty - vy) <= accel2) {
            vx = tx;
            vy = ty;
            return;
        }
        // Integer rounding, especially after a minimum-speed correction, may
        // put a turn just outside the allowed speed or acceleration. Retry
        // with a smaller step in that case, down to holding the old velocity.
        const i64 max2 = std::max(norm2(vx, vy), target * target);
        const bool behind = vx * dx + vy * dy < 0;
        const i64 turn = vx * dy - vy * dx < 0 ? -1 : 1;
        for (i64 a = rule.accel; a > 0; --a) {
            i64 ax, ay;
            aim_vector(tx - vx, ty - vy, a, ax, ay);
            i64 nx = vx + ax, ny = vy + ay;
            if (norm2(nx, ny) < rule.min_speed * rule.min_speed)
                jet_vector(nx, ny, rule.min_speed, nx, ny);
            if (norm2(nx, ny) > max2 || norm2(nx - vx, ny - vy) > accel2) continue;
            if (behind) {
                const i64 progress = turn * (vx * ny - vy * nx);
                if (progress < 0 || (progress == 0 && norm2(nx, ny) >= norm2(vx, vy))) break;
            }
            vx = nx;
            vy = ny;
            return;
        }
        // Near the tail, rounding can erase or even reverse the lateral
        // impulse while the speed floor cancels braking. Use a tangential
        // step on the requested side (+angle for an exact reversal).
        if (!behind) return;
        const i64 speed = std::max(rule.min_speed, isqrt(norm2(vx, vy)));
        for (i64 a = rule.accel; a > 0; --a) {
            i64 ax, ay, nx, ny;
            aim_vector(-turn * vy, turn * vx, a, ax, ay);
            jet_vector(vx + ax, vy + ay, speed, nx, ny);
            if (norm2(nx, ny) > max2 || norm2(nx - vx, ny - vy) > accel2 || turn * (vx * ny - vy * nx) <= 0) continue;
            vx = nx;
            vy = ny;
            return;
        }
    }

    // ---- test helpers -------------------------------------------------------------------------------------------

    bool is_rock(int x, int y) const { return rock_[idx(x, y)] != 0; }
    Unit* unit_by_id(int id) {
        const int k = unit_index(id);
        return k >= 0 ? &us[static_cast<size_t>(k)] : nullptr;
    }

private:
    std::vector<uint8_t> rock_;
    std::vector<int> occ_;   // index into bs of the solid building on a cell, -1 if none
    std::vector<int> mine_;  // index into mines, -1 if none
    int next_proj_ = 1;
    std::vector<FallingBomb> bombs_;  // fixed positions, visible in range and in replay events
    int last_score_tick_ = 0;
    i64 last_score_ = 0;
    bool static_built_ = false;
    bool static_units_ = false;
    mutable int built_sent_ = 0;  // frame() writes a static table again only when it has grown
    std::vector<i64> repair_debt_;  // per seat, thousandths of money owed for repairs
    std::vector<int> rejections_;   // per seat, rejected build and buy entries this match
    std::vector<int> rejection_details_;  // per seat, detailed rejection events this match
    struct RejectionGroup {
        int details = 0, omitted = 0;
        size_t summary = 0;
    };
    std::map<std::pair<int, std::string>, RejectionGroup> rejection_groups_;  // one per seat and kind this turn
    std::vector<int> missed_;       // per seat, unit and turret turns its host reported unanswered
    std::vector<int> repair_below_;  // per seat: repair a building once its health is below this percent (0 = never)
    mutable int units_sent_ = 0;

    size_t idx(int x, int y) const { return static_cast<size_t>(y * R.map.w + x); }

    std::vector<int> side_units_[2];  // per side, index into us of its n-th unit (id = the side's first id + n)

    int first_id(int side) const { return side == SIDE_ATK ? R.first_attack_unit_id : R.first_unit_id; }

    // Index into us of a unit id, or -1 if no unit has it.
    int unit_index(i64 id) const {
        for (int sd = 0; sd < 2; ++sd) {
            const i64 k = id - first_id(sd);
            if (k >= 0 && k < static_cast<i64>(side_units_[sd].size())) return side_units_[sd][static_cast<size_t>(k)];
        }
        return -1;
    }

    void mark(const Building& b, int index) {
        for (int y = b.y; y < b.y + b.size; ++y)
            for (int x = b.x; x < b.x + b.size; ++x) occ_[idx(x, y)] = index;
    }
    void unmark(const Building& b) {
        for (int y = b.y; y < b.y + b.size; ++y)
            for (int x = b.x; x < b.x + b.size; ++x) occ_[idx(x, y)] = -1;
    }

    i64 bcx(const Building& b) const { return b.x * R.cell + b.size * R.cell / 2; }
    i64 bcy(const Building& b) const { return b.y * R.cell + b.size * R.cell / 2; }

    std::pair<i64, i64> nearest_point(const Building& b, i64 px, i64 py) const {
        return {std::clamp(px, b.x * R.cell, (b.x + b.size) * R.cell),
                std::clamp(py, b.y * R.cell, (b.y + b.size) * R.cell)};
    }

    // Squared distance from a point to a building's rectangle.
    i64 rect_dist2(const Building& b, i64 px, i64 py) const {
        const auto [x, y] = nearest_point(b, px, py);
        const i64 dx = px - x, dy = py - y;
        return dx * dx + dy * dy;
    }

    // True if a jet's circle at (cx, cy) touches a high mountain.
    bool hits_peak(i64 cx, i64 cy) const {
        const i64 r = R.u[U_JET].radius;
        for (const Rect& p : R.map.peaks) {
            const i64 dx = cx - std::clamp<i64>(cx, p.x0 * R.cell, p.x1 * R.cell);
            const i64 dy = cy - std::clamp<i64>(cy, p.y0 * R.cell, p.y1 * R.cell);
            if (dx * dx + dy * dy < r * r) return true;
        }
        return false;
    }

    // True if a ground circle at (cx, cy) overlaps the map edge, a rock or a solid building (only the core if
    // `fixed_only`: what never goes away).
    bool circle_blocked(i64 cx, i64 cy, i64 r, bool fixed_only = false) const {
        const i64 W = R.map.w * R.cell, H = R.map.h * R.cell;
        if (cx - r < 0 || cy - r < 0 || cx + r > W || cy + r > H) return true;
        const int gx0 = static_cast<int>((cx - r) / R.cell), gx1 = static_cast<int>((cx + r) / R.cell);
        const int gy0 = static_cast<int>((cy - r) / R.cell), gy1 = static_cast<int>((cy + r) / R.cell);
        for (int gy = gy0; gy <= gy1; ++gy) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                if (gx < 0 || gy < 0 || gx >= R.map.w || gy >= R.map.h) continue;
                if (rock_[idx(gx, gy)] == 0 && (fixed_only ? occ_[idx(gx, gy)] != 0 : occ_[idx(gx, gy)] < 0)) continue;
                const i64 x0 = gx * R.cell, x1 = x0 + R.cell, y0 = gy * R.cell, y1 = y0 + R.cell;
                const i64 px = std::max(x0, std::min(cx, x1)), py = std::max(y0, std::min(cy, y1));
                const i64 dx = cx - px, dy = cy - py;
                if (dx * dx + dy * dy < r * r) return true;
            }
        }
        return false;
    }

    sj::Value map_json() const {
        const MapRule& m = R.map;
        sj::Value o = sj::Value::object();
        o.set("id", sj::Value::str(m.id));
        o.set("name", sj::Value::str(m.name));
        o.set("w", sj::Value::integer(m.w));
        o.set("h", sj::Value::integer(m.h));
        o.set("attack_w", sj::Value::integer(m.attack_w));
        o.set("build_zone", sj::ints({m.build.x0, m.build.y0, m.build.x1, m.build.y1}));
        o.set("core", sj::ints({m.core_x, m.core_y}));
        sj::Value rocks = sj::Value::array();
        for (const Rect& rc : m.rocks) rocks.push(sj::ints({rc.x0, rc.y0, rc.x1, rc.y1}));
        o.set("rocks", rocks);
        if (!m.peaks.empty()) {
            sj::Value peaks = sj::Value::array();
            for (const Rect& rc : m.peaks) peaks.push(sj::ints({rc.x0, rc.y0, rc.x1, rc.y1}));
            o.set("peaks", peaks);
        }
        return o;
    }

    sj::Value buildings_obs(bool owner_view) const {
        sj::Value arr = sj::Value::array();
        for (const Building& b : bs) {
            if (!b.alive) continue;
            sj::Value o = sj::Value::object();
            o.set("id", sj::Value::integer(b.id));
            o.set("type", sj::Value::str(B_NAMES[b.type]));
            o.set("seat", sj::Value::integer(b.seat));
            o.set("x", sj::Value::integer(b.x));
            o.set("y", sj::Value::integer(b.y));
            o.set("size", sj::Value::integer(b.size));
            o.set("hp", sj::Value::integer(b.hp));
            o.set("buildLeft", sj::Value::integer(b.build_left));
            o.set("repairing", sj::Value::boolean(b.repairing));
            if (is_turret(b.type)) {
                o.set("aim", sj::Value::integer(b.aim));
                o.set("cooldown", sj::Value::integer(b.cooldown));
                o.set("priority", sj::Value::str(PR_NAMES[b.priority]));
                if (owner_view) {
                    o.set("program", sj::Value::str(b.program));
                    o.set("params", b.params);
                }
            }
            arr.push(o);
        }
        return arr;
    }

    // The buildings the defense's waves will try to build (DESIGN 已定 2026-12-09): type, cells, priority (turrets) and
    // the second the wave is due, in due order per seat. No ids (a wave building gets its id when it is built), no
    // mines, units, programs or params, and none that can never be placed (outside the build zone, on a rock or on
    // the core). Any of them may still be skipped in the battle (blocked, enemy near, no money).
    sj::Value wave_buildings_obs() const {
        sj::Value arr = sj::Value::array();
        for (int s : R.side_seats[SIDE_DEF]) {
            for (const Wave& w : waves_[static_cast<size_t>(s)]) {
                for (size_t k = w.next; k < w.items.size(); ++k) {
                    const Item& it = w.items[k];
                    if (it.unit || it.type == B_MINE || !ever_placeable(it.x, it.y, R.b[it.type].size)) continue;
                    sj::Value o = sj::Value::object();
                    o.set("type", sj::Value::str(B_NAMES[it.type]));
                    o.set("seat", sj::Value::integer(s));
                    o.set("x", sj::Value::integer(it.x));
                    o.set("y", sj::Value::integer(it.y));
                    o.set("size", sj::Value::integer(R.b[it.type].size));
                    o.set("at", sj::Value::integer(w.at / R.tick_rate));
                    if (is_turret(it.type)) o.set("priority", sj::Value::str(PR_NAMES[it.priority]));
                    arr.push(o);
                }
            }
        }
        return arr;
    }

    // The defense's units as the attack side sees them before the battle (DESIGN 已定 2026-12-09, unit types): the
    // opening units (`waves` false) or the units its waves will try to buy (`waves` true, with the second `at` the
    // wave is due). One entry per unit: its type, and a gun truck's module. Sorted by (at,) type, then module, so the
    // list tells nothing of positions, plan order or ids; no programs or params. Wave units that can never be bought
    // are left out (spawn cell outside the build zone; a ground unit on a rock, the core or the map edge); any other
    // may still be skipped or late in the battle (blocked, unit limit, no money).
    sj::Value unit_kinds_obs(bool waves) const {
        struct Kind {
            int at, type, module;
            bool bomb;
        };
        std::vector<Kind> kinds;
        if (!waves) {
            for (const Unit& u : us)
                if (u.side == SIDE_DEF && u.alive) kinds.push_back({0, u.type, u.module, u.bomb});
        } else {
            for (int s : R.side_seats[SIDE_DEF])
                for (const Wave& w : waves_[static_cast<size_t>(s)])
                    for (size_t k = w.next; k < w.items.size(); ++k) {
                        const Item& it = w.items[k];
                        if (it.unit && ever_spawnable(SIDE_DEF, it.type, it.x, it.y))
                            kinds.push_back({w.at / R.tick_rate, it.type, it.module, it.bomb});
                    }
        }
        std::sort(kinds.begin(), kinds.end(), [](const Kind& a, const Kind& b) {
            if (a.at != b.at) return a.at < b.at;
            if (a.type != b.type) return a.type < b.type;
            if (a.module != b.module) return a.module < b.module;
            return a.bomb < b.bomb;
        });
        sj::Value arr = sj::Value::array();
        for (const Kind& k : kinds) {
            sj::Value o = sj::Value::object();
            o.set("type", sj::Value::str(U_NAMES[k.type]));
            if (k.module >= 0) o.set("module", sj::Value::str(B_NAMES[k.module]));
            if (k.bomb) o.set("bomb", sj::Value::boolean(true));
            if (waves) o.set("at", sj::Value::integer(k.at));
            arr.push(o);
        }
        return arr;
    }

    // Whether a unit bought on this cell could ever appear: its centre in the side's spawn zone and, for a ground
    // unit, its circle clear of the map edge, the rocks and the core (other buildings can be destroyed).
    bool ever_spawnable(int side, int type, int x, int y) const {
        const i64 cx = static_cast<i64>(x) * R.cell + R.cell / 2, cy = static_cast<i64>(y) * R.cell + R.cell / 2;
        if (!in_spawn_zone(side, cx, cy)) return false;
        return type == U_JET ? !hits_peak(cx, cy) : !circle_blocked(cx, cy, R.u[type].radius, true);
    }

    // Whether a building of this size could ever stand here: inside the build zone, off the rocks and the core.
    bool ever_placeable(int x, int y, int size) const {
        const Rect& z = R.map.build;
        if (x < z.x0 || y < z.y0 || x + size > z.x1 || y + size > z.y1) return false;
        if (x < 0 || y < 0 || x + size > R.map.w || y + size > R.map.h) return false;
        const Building& core = bs[0];
        for (int yy = y; yy < y + size; ++yy)
            for (int xx = x; xx < x + size; ++xx) {
                if (rock_[idx(xx, yy)]) return false;
                if (xx >= core.x && xx < core.x + core.size && yy >= core.y && yy < core.y + core.size) return false;
            }
        return true;
    }

    // ---- what one unit or turret sees ---------------------------------------------------------------------------

    sj::Value view_header(int seat) const {
        sj::Value v = sj::Value::object();
        v.set("tick", sj::Value::integer(tick));
        v.set("endTick", sj::Value::integer(R.battle_ticks));
        v.set("scoreMilli", sj::Value::integer(attack_score_milli()));
        v.set("money", sj::Value::integer(money[static_cast<size_t>(seat)]));
        return v;
    }

    static bool within(i64 x, i64 y, i64 tx, i64 ty, i64 radius) {
        const i64 dx = tx - x, dy = ty - y;
        return dx * dx + dy * dy <= radius * radius;
    }

    // Other units on the field within r of (x, y); the viewer's own side shows its programs too.
    sj::Value units_near(i64 x, i64 y, i64 r, int self_id, int side) const {
        sj::Value arr = sj::Value::array();
        for (const Unit& o : us) {
            if (o.id == self_id || !o.active() || !within(x, y, o.x, o.y, r)) continue;
            arr.push(unit_obs(o, false));
            if (o.side == side) arr.a.back().set("program", sj::Value::str(o.program));
        }
        return arr;
    }

    sj::Value buildings_near(i64 x, i64 y, i64 r, bool owner_view) const {
        sj::Value arr = sj::Value::array();
        for (const Building& b : bs) {
            if (!b.alive || rect_dist2(b, x, y) > r * r) continue;
            sj::Value o = sj::Value::object();
            o.set("id", sj::Value::integer(b.id));
            o.set("type", sj::Value::str(B_NAMES[b.type]));
            o.set("seat", sj::Value::integer(b.seat));
            o.set("x", sj::Value::integer(b.x));
            o.set("y", sj::Value::integer(b.y));
            o.set("size", sj::Value::integer(b.size));
            o.set("hp", sj::Value::integer(b.hp));
            o.set("buildLeft", sj::Value::integer(b.build_left));
            if (is_turret(b.type)) {
                o.set("aim", sj::Value::integer(b.aim));
                o.set("cooldown", sj::Value::integer(b.cooldown));
                if (owner_view) o.set("program", sj::Value::str(b.program));
            }
            arr.push(o);
        }
        return arr;
    }

    // Number only live rounds visible at decision boundaries. Do this once
    // in the simulation so reading (or skipping) observations cannot affect
    // later orders. Break simultaneous first sightings in launch order.
    void number_visible_rounds() {
        const auto record = [&](Incoming& p) {
            const auto see = [&](int id, int& next, i64 x, i64 y, i64 vision) {
                if (within(x, y, p.x, p.y, vision) && p.local_ids.try_emplace(id, next).second) ++next;
            };
            for (Unit& u : us)
                if (u.active()) see(u.id, u.next_round, u.x, u.y, unit_vision(u));
            for (Building& b : bs)
                if (b.alive && is_turret(b.type)) see(b.id, b.next_round, bcx(b), bcy(b), R.b[b.type].vision);
        };
        // Both streams are in launch order; step_tick has erased dead rounds.
        auto bomb = bombs_.begin();
        for (Projectile& p : ps) {
            while (bomb != bombs_.end() && bomb->id < p.id) record(*bomb++);
            record(p);
        }
        while (bomb != bombs_.end()) record(*bomb++);
    }

    sj::Value projectiles_near(int observer, i64 x, i64 y, i64 r) const {
        sj::Value arr = sj::Value::array();
        const auto describe = [observer](const Incoming& p, const char* kind, i64 vx, i64 vy) {
            sj::Value q = sj::Value::object();
            q.set("id", sj::Value::integer(p.local_ids.at(observer)));
            q.set("kind", sj::Value::str(kind));
            q.set("side", sj::Value::str(SIDE_NAMES[p.side]));
            q.set("x", sj::Value::integer(p.x));
            q.set("y", sj::Value::integer(p.y));
            q.set("vx", sj::Value::integer(vx));
            q.set("vy", sj::Value::integer(vy));
            q.set("locked", sj::Value::boolean(p.lock.impact_tick >= 0));
            return q;
        };
        for (const Projectile& p : ps) {
            if (!p.alive || !within(x, y, p.x, p.y, r)) continue;
            sj::Value q = describe(p, P_NAMES[p.kind], p.vx, p.vy);
            if (p.kind == P_MISSILE) {
                const Unit& t = us[static_cast<size_t>(p.target)];
                if (t.active() && within(x, y, t.x, t.y, r)) q.set("target", sj::Value::integer(t.id));
            }
            arr.push(std::move(q));
        }
        for (const FallingBomb& p : bombs_) {
            if (!p.alive || !within(x, y, p.x, p.y, r)) continue;
            sj::Value q = describe(p, "bomb", 0, 0);
            q.set("impactTick", sj::Value::integer(p.impact_tick));
            arr.push(std::move(q));
        }
        // An older shot can enter sight after a newer one.
        std::sort(arr.a.begin(), arr.a.end(),
                  [](const sj::Value& a, const sj::Value& b) { return a.get_int("id", 0) < b.get_int("id", 0); });
        return arr;
    }

    static void weapon_stats(sj::Value& self, i64 range, i64 shot_speed, int turn_deg) {
        self.set("range", sj::Value::integer(range));
        self.set("shotSpeed", sj::Value::integer(shot_speed));
        self.set("turnDeg", sj::Value::integer(turn_deg));
    }

    void mount_stats(sj::Value& self, int weapon) const {
        const BuildingRule& br = R.b[weapon];
        weapon_stats(self, br.range, br.shot_speed, br.turn_deg);
    }

    // A gun truck's program sees as far as its chassis or its turret, whichever is farther.
    i64 unit_vision(const Unit& u) const {
        return u.module >= 0 ? std::max(R.u[u.type].vision, R.b[u.module].vision) : R.u[u.type].vision;
    }

    sj::Value unit_view(const Unit& u) const {
        sj::Value v = view_header(u.seat);
        sj::Value self = unit_obs(u, true);
        if (u.type == U_JET) self.set("throttle", sj::Value::integer(u.throttle));
        self.set("aim", sj::Value::integer(u.aim));
        if (u.module >= 0) mount_stats(self, u.module);
        else weapon_stats(self, R.u[u.type].range, R.u[u.type].shot_speed, 0);
        v.set("self", self);
        const i64 r = unit_vision(u);
        v.set("units", units_near(u.x, u.y, r, u.id, u.side));
        v.set("buildings", buildings_near(u.x, u.y, r, u.side == SIDE_DEF));
        v.set("projectiles", projectiles_near(u.id, u.x, u.y, r));
        if (u.side == SIDE_DEF) {
            sj::Value ml = sj::Value::array();
            for (const Mine& m : mines) {
                const i64 dx = m.x * R.cell + R.cell / 2 - u.x, dy = m.y * R.cell + R.cell / 2 - u.y;
                if (!m.alive || dx * dx + dy * dy > r * r) continue;
                ml.push(sj::ints({m.x, m.y}));
            }
            v.set("mines", ml);
        }
        return v;
    }

    sj::Value turret_view(const Building& b) const {
        sj::Value v = view_header(b.seat);
        sj::Value self = sj::Value::object();
        self.set("id", sj::Value::integer(b.id));
        self.set("type", sj::Value::str(B_NAMES[b.type]));
        self.set("seat", sj::Value::integer(b.seat));
        self.set("x", sj::Value::integer(b.x));
        self.set("y", sj::Value::integer(b.y));
        self.set("size", sj::Value::integer(b.size));
        self.set("cx", sj::Value::integer(bcx(b)));
        self.set("cy", sj::Value::integer(bcy(b)));
        self.set("hp", sj::Value::integer(b.hp));
        self.set("aim", sj::Value::integer(b.aim));
        self.set("cooldown", sj::Value::integer(b.cooldown));
        self.set("buildLeft", sj::Value::integer(b.build_left));
        self.set("priority", sj::Value::str(PR_NAMES[b.priority]));
        self.set("program", sj::Value::str(b.program));
        self.set("params", b.params);
        mount_stats(self, b.type);
        v.set("self", self);
        v.set("units", units_near(bcx(b), bcy(b), R.b[b.type].vision, -1, SIDE_DEF));
        v.set("projectiles", projectiles_near(b.id, bcx(b), bcy(b), R.b[b.type].vision));
        return v;
    }

    i64 speed_limit(const Unit& u) const {
        const UnitRule& rule = R.u[u.type];
        if (u.module >= 0) return rule.speed - (R.b[u.module].weight - 1) * rule.weight_speed_penalty;
        return u.bomb ? rule.bomb.loaded_speed : rule.speed;
    }

    sj::Value unit_obs(const Unit& u, bool friendly) const {
        sj::Value o = sj::Value::object();
        o.set("id", sj::Value::integer(u.id));
        o.set("type", sj::Value::str(U_NAMES[u.type]));
        o.set("seat", sj::Value::integer(u.seat));
        o.set("side", sj::Value::str(SIDE_NAMES[u.side]));
        o.set("state", sj::Value::str(!u.alive ? "dead" : (u.spawned ? "alive" : "pending")));
        o.set("x", sj::Value::integer(u.x));
        o.set("y", sj::Value::integer(u.y));
        o.set("vx", sj::Value::integer(u.vx));
        o.set("vy", sj::Value::integer(u.vy));
        o.set("hp", sj::Value::integer(u.hp));
        o.set("cooldown", sj::Value::integer(u.cooldown));
        if (u.type == U_JET) o.set("bomb", sj::Value::boolean(u.bomb));
        if (u.type == U_JET || u.type == U_TRUCK) o.set("speedLimit", sj::Value::integer(speed_limit(u)));
        if (u.module >= 0) {
            o.set("module", sj::Value::str(B_NAMES[u.module]));
            o.set("aim", sj::Value::integer(u.aim));
        }
        if (friendly) {
            o.set("program", sj::Value::str(u.program));
            o.set("params", u.params);
            o.set("spawnTick", sj::Value::integer(u.spawn_tick));
            o.set("move", u.has_move ? sj::ints({u.mx, u.my}) : sj::Value::null());
        }
        return o;
    }

    void emit(sj::Value e) { events.push_back(std::move(e)); }

    sj::Value event(const char* type) const {
        sj::Value e = sj::Value::object();
        e.set("type", sj::Value::str(type));
        e.set("tick", sj::Value::integer(tick));
        return e;
    }

    void push_score_event() {
        sj::Value e = event("score");
        const i64 attack = attack_score_milli();
        e.set("values", seat_scores(attack));
        emit(e);
        last_score_tick_ = tick;
        last_score_ = attack;
    }

    // At most 32 details per seat and kind per turn, 200 details per seat
    // per match. A single extra event per group counts all omitted entries.
    void reject(const char* type, int seat, size_t index, const char* reason, const char* list = nullptr) {
        const size_t s = static_cast<size_t>(seat);
        ++rejections_[s];
        RejectionGroup& group = rejection_groups_[{seat, type}];
        if (group.details >= 32 || rejection_details_[s] >= 200) {
            if (group.omitted == 0) {
                group.summary = events.size();
                sj::Value summary = event(type);
                summary.set("seat", sj::Value::integer(seat));
                emit(std::move(summary));
            }
            events[group.summary].set("more", sj::Value::integer(++group.omitted));
            return;
        }
        ++group.details;
        ++rejection_details_[s];
        sj::Value e = event(type);
        e.set("seat", sj::Value::integer(seat));
        e.set("index", sj::Value::integer(static_cast<i64>(index)));
        if (list) e.set("list", sj::Value::str(list));
        e.set("reason", sj::Value::str(reason));
        emit(e);
    }

    // ---- plans: opening build, opening units, waves ---------------------------------------------------------------
    // A seat's plan is its whole say before the battle: what to build (defense), which units to field, later waves
    // and (defense) when to repair. Positions are cells; a unit stands at the centre of its cell.

    bool valid_program_name(const std::string& s) const {
        if (s.empty() || s.size() > static_cast<size_t>(R.max_program_name)) return false;
        for (char c : s)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
        return true;
    }

    struct Item {
        bool unit = false;
        int seat = 0;
        size_t index = 0;
        int type = 0, x = 0, y = 0, priority = PR_NEAREST;
        int module = -1;  // gun trucks: the turret it carries
        bool bomb = false;
        std::string program = "default";
        sj::Value params;
    };

    struct Wave {
        int at = 0;         // tick from which it is due
        size_t listed = 0;  // its place in the plan's list
        std::vector<Item> items;
        size_t next = 0;
    };

    void start_jet(Unit& u) const {
        u.throttle = R.u[U_JET].min_speed;
        u.vx = u.side == SIDE_ATK ? u.throttle : -u.throttle;
        u.vy = 0;
    }

    // Reserve a full decision interval of uncontrolled flight for every
    // spawn, even if a reinforcement ends up arriving mid-decision.
    bool unsafe_takeoff(const Item& it) const {
        Unit jet;
        jet.type = U_JET;
        jet.side = side_of(it.seat);
        jet.bomb = it.bomb;
        jet.x = it.x * R.cell + R.cell / 2;
        jet.y = it.y * R.cell + R.cell / 2;
        // Existing placement errors keep their own reasons and timing.
        if (!in_spawn_zone(jet.side, jet.x, jet.y) || hits_peak(jet.x, jet.y)) return false;
        start_jet(jet);
        for (int k = 0; k < R.decision_ticks; ++k) {
            move_air(jet);
            if (hits_peak(jet.x, jet.y)) return true;
        }
        return false;
    }

    // Parse one build or unit entry. Whether its spot is free is checked when it is placed or bought.
    const char* read_item(const sj::Value& e, bool unit, Item& it) const {
        if (!e.is_object()) return "not_an_object";
        it.unit = unit;
        it.type = unit ? find_name(U_NAMES, U_COUNT, e.get_string("type", "")) : find_name(B_NAMES, B_COUNT, e.get_string("type", ""));
        if (it.type < 0 || (!unit && it.type == B_CORE)) return "unknown_type";
        if (const sj::Value* bomb = e.find("bomb")) {
            if (!unit || it.type != U_JET) return "bomb_not_allowed";
            if (!bomb->is_bool()) return "bad_bomb";
            it.bomb = bomb->b;
        }
        // A gun truck names exactly one module from rules.units.gun_truck.modules; nothing else takes one.
        it.module = -1;
        const sj::Value* mv = e.find("module");
        if (unit && it.type == U_TRUCK) {
            if (!mv) return "missing_module";
            const int bt = mv->is_string() ? find_name(B_NAMES, B_COUNT, mv->s) : -1;
            if (bt < 0 || std::find(R.modules.begin(), R.modules.end(), bt) == R.modules.end()) return "unknown_module";
            it.module = bt;
        } else if (mv) {
            return "module_not_allowed";
        }
        int64_t x = 0, y = 0;
        const sj::Value* xv = e.find("x");
        const sj::Value* yv = e.find("y");
        if (!xv || !yv || !xv->as_int(x) || !yv->as_int(y) || x < 0 || y < 0 || x >= R.map.w || y >= R.map.h) return "bad_position";
        it.x = static_cast<int>(x);
        it.y = static_cast<int>(y);
        it.priority = PR_NEAREST;
        if (const sj::Value* pv = e.find("priority")) {
            it.priority = pv->is_string() ? find_name(PR_NAMES, PR_COUNT, pv->s) : -1;
            if (it.priority < 0 || unit || !is_turret(it.type)) return "bad_priority";
        }
        it.program = "default";
        it.params = sj::Value::null();
        if (const sj::Value* pv = e.find("program")) {
            if (!pv->is_string() || !valid_program_name(pv->s)) return "bad_program";
            if (!unit && !is_turret(it.type)) return "bad_program";  // walls and mines run nothing
            it.program = pv->s;
        }
        if (const sj::Value* pa = e.find("params")) {
            if (!unit && !is_turret(it.type)) return "bad_params";
            if (sj::dump(*pa).size() > static_cast<size_t>(R.max_params_bytes)) return "params_too_long";
            it.params = *pa;
        }
        if (unit && it.type == U_JET && unsafe_takeoff(it)) return "spawn_crash";
        return nullptr;
    }

    sj::Value item_json(const Item& it) const {
        sj::Value ok = sj::Value::object();
        ok.set("type", sj::Value::str(it.unit ? U_NAMES[it.type] : B_NAMES[it.type]));
        ok.set("x", sj::Value::integer(it.x));
        ok.set("y", sj::Value::integer(it.y));
        if (it.module >= 0) ok.set("module", sj::Value::str(B_NAMES[it.module]));
        if (it.bomb) ok.set("bomb", sj::Value::boolean(true));
        if (!it.unit && is_turret(it.type)) ok.set("priority", sj::Value::str(PR_NAMES[it.priority]));
        if (it.unit || is_turret(it.type)) {
            ok.set("program", sj::Value::str(it.program));
            if (!it.params.is_null()) ok.set("params", it.params);
        }
        return ok;
    }

    // What an entry costs: a gun truck is its chassis plus the turret it carries.
    int item_cost(const Item& it) const {
        if (!it.unit) return R.b[it.type].cost;
        return R.u[it.type].cost + (it.module >= 0 ? R.b[it.module].cost : 0);
    }

    int seat_units(int seat) const {
        int n = 0;
        for (const Unit& u : us) n += u.alive && u.seat == seat;
        return n;
    }
    int seat_buildings(int seat) const {
        int n = 0;
        for (const Building& b : bs) n += b.alive && b.seat == seat;
        for (const Mine& m : mines) n += m.alive && m.seat == seat;
        return n;
    }

    // Put a paid-for building or mine on the map. During the battle it needs its construction time.
    void place_building(const Item& it, bool in_battle) {
        const BuildingRule& br = R.b[it.type];
        if (it.type == B_MINE) {
            Mine m;
            m.x = it.x;
            m.y = it.y;
            m.seat = it.seat;
            m.armed_at = in_battle ? tick + br.build_ticks : 0;
            mines.push_back(m);
            mine_[idx(m.x, m.y)] = static_cast<int>(mines.size()) - 1;
        } else {
            Building b;
            b.id = static_cast<int>(bs.size());
            b.type = it.type;
            b.seat = it.seat;
            b.x = it.x;
            b.y = it.y;
            b.size = br.size;
            b.hp = b.max_hp = br.hp;
            b.priority = it.priority;
            b.program = it.program;
            b.params = it.params;
            if (in_battle && br.build_ticks > 0) {
                b.build_left = br.build_ticks;
                b.hp = std::max(1, br.hp * R.build_start_pct / 100);
            }
            bs.push_back(b);
            mark(bs.back(), static_cast<int>(bs.size()) - 1);
            if (!in_battle) opening_value += br.cost;
        }
        money[static_cast<size_t>(it.seat)] -= br.cost;
        spent[static_cast<size_t>(it.seat)] += br.cost;
        if (in_battle) {
            sj::Value e = event("build_started");
            e.set("seat", sj::Value::integer(it.seat));
            e.set("kind", sj::Value::str(B_NAMES[it.type]));
            e.set("x", sj::Value::integer(it.x));
            e.set("y", sj::Value::integer(it.y));
            if (it.type != B_MINE) e.set("id", sj::Value::integer(static_cast<i64>(bs.size()) - 1));
            emit(e);
        }
    }

    // Opening base: every defense seat builds at once. A cell claimed by two seats goes to neither ("contested") and
    // neither pays for it, as in the waves. Each seat's list is read in order against its own budget and building
    // limit before the other seats' claims are known, so a contested entry still counted there.
    void apply_build(const std::vector<sj::Value>& actions, std::vector<sj::Value>& eff) {
        std::vector<Item> plans;
        std::vector<int> claim(static_cast<size_t>(R.map.w * R.map.h), -1);  // seat claiming a cell, -2 = contested
        std::vector<int> budget(money);  // money is taken when the buildings are placed
        for (int s : R.side_seats[SIDE_DEF]) {
            const sj::Value* list = actions[static_cast<size_t>(s)].find("build");
            int count = seat_buildings(s);
            if (!list || !list->is_array()) continue;
            for (size_t k = 0; k < list->a.size(); ++k) {
                Item it;
                it.seat = s;
                it.index = k;
                const char* why = read_item(list->a[k], false, it);
                if (why) { reject("build_rejected", s, k, why); continue; }
                const BuildingRule& br = R.b[it.type];
                if (count >= R.seat_max_buildings(s)) { reject("build_rejected", s, k, "too_many"); continue; }
                if (budget[static_cast<size_t>(s)] < br.cost) { reject("build_rejected", s, k, "over_budget"); continue; }
                why = placement_problem(it.x, it.y, br.size, s, &claim);
                if (why) { reject("build_rejected", s, k, why); continue; }
                for (int yy = it.y; yy < it.y + br.size; ++yy)
                    for (int xx = it.x; xx < it.x + br.size; ++xx) {
                        int& c = claim[idx(xx, yy)];
                        c = (c == -1 || c == s) ? s : -2;
                    }
                budget[static_cast<size_t>(s)] -= br.cost;
                ++count;
                plans.push_back(it);
            }
        }
        std::vector<sj::Value> built(static_cast<size_t>(R.seat_count), sj::Value::array());
        for (const Item& it : plans) {
            const BuildingRule& br = R.b[it.type];
            bool contested = false;
            for (int yy = it.y; yy < it.y + br.size; ++yy)
                for (int xx = it.x; xx < it.x + br.size; ++xx)
                    if (claim[idx(xx, yy)] == -2) contested = true;
            if (contested) {
                reject("build_rejected", it.seat, it.index, "contested");
                continue;
            }
            place_building(it, false);
            built[static_cast<size_t>(it.seat)].push(item_json(it));
        }
        static_built_ = true;
        for (int s : R.side_seats[SIDE_DEF]) eff[static_cast<size_t>(s)].set("build", built[static_cast<size_t>(s)]);
    }

    // During the battle: no vehicle on the spot, no enemy vehicle close by.
    const char* battle_build_problem(int x, int y, int size) const {
        Building probe;
        probe.x = x;
        probe.y = y;
        probe.size = size;
        for (const Unit& u : us) {
            // Opening purchases already reserve their spawn points. Waves run before
            // spawning, so spawned alone would let a tick-zero wall enclose them.
            if (!u.alive || u.spawn_tick > tick) continue;
            const i64 d2 = rect_dist2(probe, u.x, u.y);
            if (u.side == SIDE_ATK && d2 < R.build_block_radius * R.build_block_radius) return "enemy_near";
            if (u.type != U_JET && d2 < R.u[u.type].radius * R.u[u.type].radius) return "unit_in_way";
        }
        return nullptr;
    }

    const char* placement_problem(int x, int y, int size, int seat, const std::vector<int>* claim) const {
        const Rect& z = R.map.build;
        if (x < z.x0 || y < z.y0 || x + size > z.x1 || y + size > z.y1) return "outside_build_zone";
        if (x < 0 || y < 0 || x + size > R.map.w || y + size > R.map.h) return "outside_build_zone";
        for (int yy = y; yy < y + size; ++yy) {
            for (int xx = x; xx < x + size; ++xx) {
                if (rock_[idx(xx, yy)]) return "rock";
                if (occ_[idx(xx, yy)] >= 0 || mine_[idx(xx, yy)] >= 0) return "occupied";
                if (claim && (*claim)[idx(xx, yy)] == seat) return "occupied";
            }
        }
        return nullptr;
    }

    bool in_spawn_zone(int side, i64 x, i64 y) const {
        if (side == SIDE_ATK) return x >= 0 && y >= 0 && x < R.map.attack_w * R.cell && y < R.map.h * R.cell;
        const Rect& z = R.map.build;
        return x >= z.x0 * R.cell && y >= z.y0 * R.cell && x < z.x1 * R.cell && y < z.y1 * R.cell;
    }

    // Pay for a unit and put it on the field at the centre of its cell; nullptr on success.
    const char* buy_unit(const Item& it) {
        const int seat = it.seat;
        const UnitRule& ur = R.u[it.type];
        const int cost = item_cost(it);
        if (seat_units(seat) >= R.seat_max_units(seat)) return "too_many";
        if (money[static_cast<size_t>(seat)] < cost) return "over_budget";
        const i64 x = static_cast<i64>(it.x) * R.cell + R.cell / 2, y = static_cast<i64>(it.y) * R.cell + R.cell / 2;
        if (!in_spawn_zone(side_of(seat), x, y)) return "outside_spawn_zone";
        if (it.type == U_JET ? hits_peak(x, y) : circle_blocked(x, y, ur.radius)) return "blocked";
        Unit u;
        u.side = side_of(seat);
        u.id = first_id(u.side) + static_cast<int>(side_units_[u.side].size());
        side_units_[u.side].push_back(static_cast<int>(us.size()));
        u.type = it.type;
        u.seat = seat;
        u.x = x;
        u.y = y;
        u.hp = u.max_hp = ur.hp;
        u.spawn_tick = tick;
        u.program = it.program;
        u.params = it.params;
        u.module = it.module;
        u.bomb = it.bomb;
        if (u.module >= 0) u.aim = u.side == SIDE_ATK ? 0 : 180;  // the barrel starts facing the other side
        us.push_back(u);
        money[static_cast<size_t>(seat)] -= cost;
        spent[static_cast<size_t>(seat)] += cost;
        return nullptr;
    }

    void apply_units(int seat, const sj::Value* list, sj::Value& accepted) {
        if (!list || !list->is_array()) return;
        for (size_t k = 0; k < list->a.size(); ++k) {
            Item it;
            it.seat = seat;
            it.index = k;
            const char* why = read_item(list->a[k], true, it);
            if (!why) why = buy_unit(it);
            if (why) {
                reject("unit_rejected", seat, k, why);
                continue;
            }
            accepted.push(item_json(it));
        }
    }

    // A defense wave entry that stands on its own plan's mine or building would be skipped unpaid when its turn comes,
    // so it could only mislead: the attack side's view lists it. Such entries are rejected with the plan. The waves are
    // walked in due order as if nothing is destroyed. A building over an earlier building of the plan stays: that is
    // how a base plans to rebuild, and the view shows both.
    void reject_self_blocked(int seat, std::vector<Wave>& ws) {
        std::vector<uint8_t> built(rock_.size(), 0), mined(rock_.size(), 0);
        const auto any = [&](const std::vector<uint8_t>& on, int x, int y, int size) {
            for (int yy = y; yy < std::min(y + size, R.map.h); ++yy)
                for (int xx = x; xx < std::min(x + size, R.map.w); ++xx)
                    if (on[idx(xx, yy)]) return true;
            return false;
        };
        const auto fill = [&](std::vector<uint8_t>& on, int x, int y, int size) {
            for (int yy = y; yy < y + size; ++yy)
                for (int xx = x; xx < x + size; ++xx) on[idx(xx, yy)] = 1;
        };
        for (const Building& b : bs)
            if (b.seat == seat && b.type != B_CORE) fill(built, b.x, b.y, b.size);
        for (const Mine& m : mines)
            if (m.seat == seat) fill(mined, m.x, m.y, 1);
        for (Wave& w : ws) {
            std::vector<Item> kept;
            for (Item& it : w.items) {
                const char* why = nullptr;
                if (it.unit) {
                    if (it.type != U_JET && any(built, it.x, it.y, 1)) why = "on_own_building";
                } else {
                    const int size = R.b[it.type].size;
                    if (it.type != B_MINE && any(mined, it.x, it.y, size)) why = "on_own_mine";
                    else if (ever_placeable(it.x, it.y, size) && !any(built, it.x, it.y, size))
                        fill(it.type == B_MINE ? mined : built, it.x, it.y, size);
                }
                if (why) reject("wave_rejected", seat, it.index, why, it.unit ? "units" : "build");
                else kept.push_back(std::move(it));
            }
            w.items = std::move(kept);
        }
    }

    // Later waves, kept in time order (ties keep the listed order). Entries are parsed here; whether a spot is free is
    // checked when an entry's turn comes, except for what the plan itself blocks (reject_self_blocked).
    sj::Value read_waves(int seat, const sj::Value* list) {
        sj::Value norm = sj::Value::array();
        size_t total = 0;
        if (!list || !list->is_array()) return norm;
        std::vector<Wave>& ws = waves_[static_cast<size_t>(seat)];
        for (size_t k = 0; k < list->a.size(); ++k) {
            if (k >= static_cast<size_t>(R.max_waves)) {
                reject("wave_rejected", seat, k, "too_many_waves");
                continue;
            }
            const sj::Value& e = list->a[k];
            int64_t at = -1;
            const sj::Value* av = e.find("at");
            if (!av || !av->as_int(at) || at < 0 || at > R.battle_ticks || at * R.tick_rate >= R.battle_ticks) {
                reject("wave_rejected", seat, k, "bad_time");
                continue;
            }
            Wave w;
            w.at = static_cast<int>(at) * R.tick_rate;
            w.listed = k;
            for (int unit = 0; unit < 2; ++unit) {
                const char* key = unit ? "units" : "build";
                const sj::Value* items = e.find(key);
                if (items && items->is_array()) {
                    for (size_t j = 0; j < items->a.size(); ++j) {
                        Item it;
                        it.seat = seat;
                        it.index = k * 1000 + j;
                        const char* why = (!unit && side_of(seat) != SIDE_DEF) ? "attack_cannot_build" : read_item(items->a[j], unit != 0, it);
                        if (!why && total >= static_cast<size_t>(R.max_wave_items)) why = "too_many";
                        if (why) {
                            reject("wave_rejected", seat, it.index, why, key);
                            continue;
                        }
                        ++total;
                        w.items.push_back(it);
                    }
                }
            }
            ws.push_back(w);
        }
        std::stable_sort(ws.begin(), ws.end(), [](const Wave& a, const Wave& b) { return a.at < b.at; });
        if (side_of(seat) == SIDE_DEF) reject_self_blocked(seat, ws);
        // The accepted waves, in the plan's own order.
        std::vector<const Wave*> listed;
        for (const Wave& w : ws) listed.push_back(&w);
        std::sort(listed.begin(), listed.end(), [](const Wave* a, const Wave* b) { return a->listed < b->listed; });
        for (const Wave* w : listed) {
            sj::Value nw = sj::Value::object();
            nw.set("at", sj::Value::integer(w->at / R.tick_rate));
            for (int unit = 0; unit < 2; ++unit) {
                sj::Value accepted = sj::Value::array();
                for (const Item& it : w->items)
                    if (it.unit == (unit != 0)) accepted.push(item_json(it));
                if (!accepted.a.empty()) nw.set(unit ? "units" : "build", accepted);
            }
            norm.push(nw);
        }
        return norm;
    }

    // At most one item per seat per tick: the next item of its oldest due wave, once the seat can pay for it
    // (and, for units, has a free unit slot). Two seats' buildings landing on the same cell that tick are both
    // skipped ("contested"), as in the opening base. An item whose spot is not allowed is skipped without paying.
    void process_waves() {
        struct Cand {
            Wave* w;
            Item* it;
            bool contested;
        };
        std::vector<Cand> cands;
        for (int s = 0; s < R.seat_count; ++s) {
            std::vector<Wave>& ws = waves_[static_cast<size_t>(s)];
            while (!ws.empty() && ws.front().next >= ws.front().items.size()) ws.erase(ws.begin());
            if (ws.empty() || ws.front().at > tick) continue;
            Wave& w = ws.front();
            Item& it = w.items[w.next];
            if (money[static_cast<size_t>(s)] < item_cost(it)) continue;
            if (it.unit && seat_units(s) >= R.seat_max_units(s)) continue;
            cands.push_back({&w, &it, false});
        }
        for (size_t a = 0; a < cands.size(); ++a) {
            for (size_t b = a + 1; b < cands.size(); ++b) {
                const Item& p = *cands[a].it;
                const Item& q = *cands[b].it;
                if (p.unit || q.unit) continue;
                const int ps = R.b[p.type].size, qs = R.b[q.type].size;
                if (p.x < q.x + qs && q.x < p.x + ps && p.y < q.y + qs && q.y < p.y + ps) cands[a].contested = cands[b].contested = true;
            }
        }
        for (Cand& c : cands) {
            Item& it = *c.it;
            ++c.w->next;
            const char* why = c.contested ? "contested" : nullptr;
            if (!why && it.unit) {
                why = buy_unit(it);
                if (!why) {
                    const Unit& u = us.back();
                    sj::Value e = event("reinforcement");
                    e.set("seat", sj::Value::integer(it.seat));
                    e.set("id", sj::Value::integer(u.id));
                    e.set("kind", sj::Value::str(U_NAMES[u.type]));
                    if (u.module >= 0) e.set("module", sj::Value::str(B_NAMES[u.module]));
                    if (u.bomb) e.set("bomb", sj::Value::boolean(true));
                    e.set("program", sj::Value::str(u.program));
                    emit(e);
                }
            } else if (!why) {
                const int size = R.b[it.type].size;
                why = placement_problem(it.x, it.y, size, it.seat, nullptr);
                if (!why) why = battle_build_problem(it.x, it.y, size);
                if (!why && seat_buildings(it.seat) >= R.seat_max_buildings(it.seat)) why = "too_many";
                if (!why) place_building(it, true);
            }
            if (why) reject("wave_rejected", it.seat, it.index, why, it.unit ? "units" : "build");
        }
    }

    std::vector<std::vector<Wave>> waves_;  // per seat, due order
    std::vector<std::pair<int, std::string>> inbox_[2], outbox_[2];  // per side: (sender id, text)

    struct MemoryWrite {
        int from, seat;
        std::string text;
    };
    using PendingMemory = std::map<int, MemoryWrite>;
    std::map<int, sj::Value> memory_[2];  // side -> non-empty slots, in slot order
    sj::Value memory_writes_ = sj::Value::array();  // this turn's replay deltas, including clears

    void commit_memory(int side, const PendingMemory& pending, std::vector<sj::Value>& applied) {
        for (const auto& [slot, write] : pending) {
            sj::Value entry = sj::Value::object();
            entry.set("slot", sj::Value::integer(slot));
            entry.set("text", sj::Value::str(write.text));
            sj::Value& agents = applied[static_cast<size_t>(write.seat)];
            const std::string id = std::to_string(write.from);
            const sj::Value* other = agents.find(id);
            sj::Value action = other ? *other : sj::Value::object();
            action.set("remember", entry);
            agents.set(id, std::move(action));

            entry.set("from", sj::Value::integer(write.from));
            entry.set("tick", sj::Value::integer(tick));
            if (write.text.empty()) memory_[side].erase(slot);
            else memory_[side][slot] = entry;
            entry.set("seat", sj::Value::integer(write.seat));
            memory_writes_.push(std::move(entry));
        }
    }

    // ---- orders -------------------------------------------------------------------------------------------------

    static bool read_point(const sj::Value* v, int64_t& x, int64_t& y) {
        return v && v->is_array() && v->a.size() == 2 && v->a[0].as_int(x) && v->a[1].as_int(y);
    }

    // Only rounds visible in the decision snapshot can be named. A new
    // projectile created later in the turn cannot be caught by guessing its id.
    std::pair<Incoming*, const char*> threat(int id, int observer = -1) {
        const auto matches = [=](const Incoming& p) {
            return p.alive && (observer < 0 ? p.id : p.local_id(observer)) == id;
        };
        for (Projectile& p : ps)
            if ((p.kind == P_ROCKET || p.kind == P_MISSILE) && matches(p)) return {&p, P_NAMES[p.kind]};
        for (FallingBomb& p : bombs_)
            if (matches(p)) return {&p, "bomb"};
        return {nullptr, nullptr};
    }

    bool visible_target(int id, int side, i64 x, i64 y, i64 vision, bool mech, int layer) const {
        if (mech && side == SIDE_ATK && id < static_cast<int>(bs.size())) {
            const Building& b = bs[static_cast<size_t>(id)];
            return b.alive && rect_dist2(b, x, y) <= vision * vision;
        }
        const int index = unit_index(id);
        if (index < 0) return false;
        const Unit& t = us[static_cast<size_t>(index)];
        if (!t.active() || t.side == side || !within(x, y, t.x, t.y, vision)) return false;
        if (mech) return t.type != U_JET && R.u[U_MECH].damage[t.type] > 0;
        return (t.type == U_JET) == (layer == L_AIR) && R.b[B_MISSILE].damage[t.type] > 0;
    }

    // Validate identifiers before either side moves. Only the supplied aim point
    // turns a barrel. No weapon infers one from an enemy position or an old order.
    void read_fire_order(const sj::Value& e, sj::Value& ok, FireOrder& order, int observer, int side, i64 x, i64 y,
                         i64 vision, int module, bool mech) {
        const sj::Value* trigger = e.find("fire");
        const bool fire = trigger && trigger->is_bool() && trigger->b;
        if (module == B_INTERCEPTOR) {
            const sj::Value* want = e.find("intercept");
            if (!fire || !want || !want->is_int() || want->i <= 0 || want->i > INT_MAX) return;
            const Incoming* p = threat(static_cast<int>(want->i), observer).first;
            if (!p || p->side == side || p->lock.impact_tick >= 0 || !within(x, y, p->x, p->y, vision)) return;
            order.intercept = p->id;
            ok.set("intercept", *want);
        } else {
            if (!mech) {
                const sj::Value* aim = e.find("aimAt");
                if (!aim || !aim->is_array() || aim->a.size() != 2 || !aim->a[0].is_int() || !aim->a[1].is_int()) return;
                const i64 ax = aim->a[0].i, ay = aim->a[1].i;
                if (ax < -R.air_margin || ax > R.map.w * R.cell + R.air_margin ||
                    ay < -R.air_margin || ay > R.map.h * R.cell + R.air_margin) return;
                order.has_aim = true;
                order.ax = ax;
                order.ay = ay;
                ok.set("aimAt", *aim);
                const std::string layer = e.get_string("layer", "");
                if (layer == "ground" && (module < 0 || hits_ground(R.b[module]))) order.layer = L_GROUND;
                else if (layer == "air" && module >= 0 && R.b[module].damage[U_JET] > 0) order.layer = L_AIR;
                else return;
            }
            if (!fire) return;
            if (mech || module == B_MISSILE) {
                const sj::Value* want = e.find("target");
                if (!want || !want->is_int() || want->i < 0 || want->i >= 1000000) return;
                const int id = static_cast<int>(want->i);
                if (!visible_target(id, side, x, y, vision, mech, order.layer)) return;
                order.target = id;
                ok.set("target", *want);
            }
            if (!mech) ok.set("layer", *e.find("layer"));
        }
        order.fire = true;
        ok.set("fire", sj::Value::boolean(true));
    }

    // One action per unit and per turret. Destination and throttle persist between decisions.
    sj::Value apply_agents(int seat, const sj::Value& act, PendingMemory& pending) {
        sj::Value applied = sj::Value::object();
        for (Unit& u : us)
            if (u.seat == seat) u.order = {};
        for (Building& b : bs)
            if (b.seat == seat) b.order = {};
        const sj::Value* ag = act.find("agents");
        if (!ag || !ag->is_object()) return applied;
        const i64 W = R.map.w * R.cell, H = R.map.h * R.cell;
        for (const auto& kv : ag->o) {
            const sj::Value& e = kv.second;
            if (!e.is_object() || kv.first.empty() || kv.first.size() > 9) continue;
            // Each sender has one canonical key, so "01" cannot write a
            // second slot or send a second message as turret 1.
            if (kv.first.size() > 1 && kv.first.front() == '0') continue;
            int64_t id = 0;
            bool digits = true;
            for (char c : kv.first) digits = digits && c >= '0' && c <= '9';
            if (!digits) continue;
            id = std::stoll(kv.first);
            sj::Value ok = sj::Value::object();
            int side = -1;
            if (unit_index(id) >= 0) {
                Unit& u = us[static_cast<size_t>(unit_index(id))];
                if (u.seat != seat || !u.active()) continue;
                side = u.side;
                const i64 margin = u.type == U_JET ? R.air_margin : 0;
                int64_t x = 0, y = 0;
                if (const sj::Value* mv = e.find("move")) {
                    if (mv->is_null()) {
                        u.has_move = false;
                        ok.set("move", sj::Value::null());
                    } else if (read_point(mv, x, y)) {
                        u.has_move = true;
                        u.mx = std::max(-margin, std::min(static_cast<i64>(x), W + margin));
                        u.my = std::max(-margin, std::min(static_cast<i64>(y), H + margin));
                        ok.set("move", sj::ints({u.mx, u.my}));
                    }
                }
                if (const sj::Value* t = e.find("throttle"); u.type == U_JET && t && t->is_int() &&
                    t->i >= R.u[U_JET].min_speed && t->i <= R.u[U_JET].speed) {
                    u.throttle = t->i;
                    ok.set("throttle", *t);
                }
                if (const sj::Value* drop = e.find("dropBomb"); u.bomb && drop && drop->is_bool() && drop->b) {
                    u.drop_bomb = true;
                    ok.set("dropBomb", sj::Value::boolean(true));
                }
                read_fire_order(e, ok, u.order, u.id, side, u.x, u.y, unit_vision(u), u.module, u.type == U_MECH);
            } else if (id >= 0 && id < static_cast<int64_t>(bs.size())) {
                Building& b = bs[static_cast<size_t>(id)];
                if (b.seat != seat || !b.alive || !is_turret(b.type)) continue;
                side = SIDE_DEF;
                read_fire_order(e, ok, b.order, b.id, side, bcx(b), bcy(b), R.b[b.type].vision, b.type, false);
            } else {
                continue;
            }
            if (const sj::Value* sv = e.find("say")) {
                if (sv->is_string() && !sv->s.empty() && static_cast<int>(sv->s.size()) <= R.max_message_bytes && valid_utf8(sv->s)) {
                    outbox_[side].push_back({static_cast<int>(id), sv->s});
                    ok.set("say", *sv);
                }
            }
            int slot;
            std::string text;
            if (read_remember(e.find("remember"), R.memory_slots, R.memory_slot_bytes, slot, text)) {
                const auto old = pending.find(slot);
                if (old == pending.end() || id < old->second.from)
                    pending[slot] = {static_cast<int>(id), seat, std::move(text)};
            }
            if (!ok.o.empty()) applied.set(kv.first, ok);
        }
        return applied;
    }

    // ---- simulation ---------------------------------------------------------------------------------------------

    void finish(const char* reason) {
        finished = true;
        phase = PH_END;
        end_reason = reason;
        push_score_event();
        sj::Value e = event("match_end");
        e.set("reason", sj::Value::str(reason));
        e.set("scorer", sj::Value::str(SCORE_VERSION));
        e.set("attackScore", sj::Value::milli(last_score_));
        e.set("defenseScore", sj::Value::milli(FULL_SCORE_MILLI - last_score_));
        e.set("coreHp", sj::Value::integer(std::max(bs[0].hp, 0)));
        e.set("coreMaxHp", sj::Value::integer(bs[0].max_hp));
        e.set("destroyedValue", sj::Value::integer(destroyed_value));
        e.set("openingValue", sj::Value::integer(opening_value));
        e.set("breachTick", sj::Value::integer(breach_tick));
        sj::Value sp = sj::Value::array();
        for (int s = 0; s < R.seat_count; ++s) sp.push(sj::Value::integer(spent[static_cast<size_t>(s)]));
        e.set("spent", sp);
        sj::Value rj = sj::Value::array();
        for (int s = 0; s < R.seat_count; ++s) rj.push(sj::Value::integer(rejections_[static_cast<size_t>(s)]));
        e.set("rejections", rj);
        sj::Value ms = sj::Value::array();
        for (int s = 0; s < R.seat_count; ++s) ms.push(sj::Value::integer(missed_[static_cast<size_t>(s)]));
        e.set("missed", ms);
        emit(e);
    }

    void step_tick() {
        std::vector<Hit> hits;
        // 0. due waves: buy and build
        process_waves();
        // 1. spawn
        for (Unit& u : us) {
            if (u.alive && !u.spawned && u.spawn_tick == tick) {
                u.spawned = true;
                if (u.type == U_JET) start_jet(u);
            }
        }
        // 1b. construction, then repairs. A building under repair heals at most repair_hp_per_tick; all the side's
        // buildings under repair share this tick's part of repair_budget_per_second (spread evenly over the second:
        // floor((t+1)B/rate) - floor(tB/rate)), lowest health share first (then lowest id), each paid for by its own
        // seat. One that gets nothing this tick stays under repair and waits its turn. One hit in the last
        // repair_delay_seconds stays under repair too but heals nothing and takes none of the budget.
        std::vector<int> queue;
        for (size_t k = 0; k < bs.size(); ++k) {
            Building& b = bs[k];
            if (!b.alive || b.type == B_CORE) continue;
            if (b.build_left > 0) {
                const BuildingRule& br = R.b[b.type];
                const int start = std::max(1, br.hp * R.build_start_pct / 100);
                const int inc = (br.hp - start + br.build_ticks - 1) / br.build_ticks;
                b.hp = std::min(b.max_hp, b.hp + inc);
                --b.build_left;
                continue;
            }
            const size_t s = static_cast<size_t>(b.seat);
            const int below = repair_below_[s];
            if (!b.repairing && below > 0 && b.hp * 100 < b.max_hp * below && money[s] > 0) b.repairing = true;
            if (!b.repairing) continue;
            if (b.hp >= b.max_hp || money[s] <= 0) {
                b.repairing = false;
                continue;
            }
            if (tick < b.hit_tick + R.repair_delay_seconds * R.tick_rate) continue;  // hit lately: not yet
            queue.push_back(static_cast<int>(k));
        }
        std::sort(queue.begin(), queue.end(), [this](int a, int c) {
            const Building& x = bs[static_cast<size_t>(a)];
            const Building& y = bs[static_cast<size_t>(c)];
            const i64 l = static_cast<i64>(x.hp) * y.max_hp, r = static_cast<i64>(y.hp) * x.max_hp;
            return l != r ? l < r : x.id < y.id;
        });
        const i64 per_second = R.repair_budget_per_second;
        int budget = static_cast<int>((tick + 1) * per_second / R.tick_rate - tick * per_second / R.tick_rate);
        for (int k : queue) {
            Building& b = bs[static_cast<size_t>(k)];
            const size_t s = static_cast<size_t>(b.seat);
            if (money[s] <= 0) {
                b.repairing = false;
                continue;
            }
            const int add = std::min({R.repair_hp_per_tick, b.max_hp - b.hp, budget});
            if (add <= 0) continue;
            b.hp += add;
            budget -= add;
            repair_debt_[s] += static_cast<i64>(add) * R.b[b.type].cost * 10 * R.repair_cost_pct / b.max_hp;
            while (repair_debt_[s] >= 1000 && money[s] > 0) {
                repair_debt_[s] -= 1000;
                money[s] -= 1;
                spent[s] += 1;
            }
        }
        // 2. movement
        for (Unit& u : us) {
            if (!u.alive || !u.spawned) continue;
            if (u.type != U_JET) {
                move_ground(u);
                continue;
            }
            move_air(u);
            if (hits_peak(u.x, u.y)) {
                u.crashed = true;
                u.hp = 0;
            }
        }
        // 3. mines: set off by attack-side ground units, hurt only them
        const BuildingRule& mr = R.b[B_MINE];
        for (Mine& m : mines) {
            if (!m.alive || tick < m.armed_at) continue;
            const i64 cx = m.x * R.cell + mr.size * R.cell / 2, cy = m.y * R.cell + mr.size * R.cell / 2;
            bool trig = false;
            for (const Unit& u : us) {
                if (!u.alive || !u.spawned || u.type == U_JET || u.side != SIDE_ATK) continue;
                const i64 dx = u.x - cx, dy = u.y - cy;
                if (dx * dx + dy * dy <= mr.trigger_radius * mr.trigger_radius) { trig = true; break; }
            }
            if (!trig) continue;
            for (size_t j = 0; j < us.size(); ++j) {
                const Unit& u = us[j];
                if (!u.alive || !u.spawned || u.type == U_JET || u.side != SIDE_ATK) continue;
                const i64 dx = u.x - cx, dy = u.y - cy;
                if (dx * dx + dy * dy <= mr.blast_radius * mr.blast_radius && mr.damage[u.type] > 0)
                    hits.push_back(Hit{true, static_cast<int>(j), mr.damage[u.type], "mine", m.seat});
            }
            m.alive = false;
            mine_[idx(m.x, m.y)] = -1;
            sj::Value e = event("mine_blast");
            e.set("x", sj::Value::integer(cx));
            e.set("y", sj::Value::integer(cy));
            emit(e);
        }
        // 4. weapons
        for (Building& b : bs) {
            if (b.alive && b.build_left == 0 && is_turret(b.type) && b.type != B_INTERCEPTOR) fire_turret(b);
        }
        for (Unit& u : us) {
            if (u.active() && u.module != B_INTERCEPTOR) fire_unit(u, hits);
        }
        intercept();
        // 5. projectiles
        for (Projectile& p : ps) {
            if (p.alive) advance(p, hits);
        }
        ps.erase(std::remove_if(ps.begin(), ps.end(), [](const Projectile& p) { return !p.alive; }), ps.end());
        for (FallingBomb& p : bombs_) {
            if (!p.alive || p.impact_tick != tick) continue;
            bomb_event("bomb_blast", p);
            const BombRule& bomb = R.u[U_JET].bomb;
            blast(p, bomb.splash, {bomb.damage_building, bomb.damage_core, bomb.damage_wall}, bomb.damage, "bomb", hits);
        }
        bombs_.erase(std::remove_if(bombs_.begin(), bombs_.end(), [](const FallingBomb& p) { return !p.alive; }), bombs_.end());
        // 6. damage, in collection order
        std::vector<const Hit*> killer_b(bs.size(), nullptr), killer_u(us.size(), nullptr);
        for (const Hit& h : hits) {
            int& hp = h.on_unit ? us[static_cast<size_t>(h.index)].hp : bs[static_cast<size_t>(h.index)].hp;
            if (h.hammer_event >= 0)
                events[static_cast<size_t>(h.hammer_event)].set("damage", sj::Value::integer(std::clamp(hp, 0, h.damage)));
            if (hp > 0 && hp - h.damage <= 0) (h.on_unit ? killer_u : killer_b)[static_cast<size_t>(h.index)] = &h;
            hp -= h.damage;
            if (!h.on_unit && h.damage > 0) bs[static_cast<size_t>(h.index)].hit_tick = tick;
        }
        // 7. deaths
        tick += 1;
        if (tick % R.tick_rate == 0)
            for (int s = 0; s < R.seat_count; ++s) money[static_cast<size_t>(s)] += R.seat_income(s);
        for (size_t k = 0; k < bs.size(); ++k) {
            Building& b = bs[k];
            if (!b.alive || b.hp > 0) continue;
            b.hp = 0;
            b.alive = false;
            unmark(b);
            if (b.type != B_CORE) destroyed_value += R.b[b.type].cost;
            sj::Value e = event("building_destroyed");
            e.set("id", sj::Value::integer(b.id));
            e.set("kind", sj::Value::str(B_NAMES[b.type]));
            e.set("seat", sj::Value::integer(b.seat));
            e.set("by", sj::Value::str(killer_b[k] ? killer_b[k]->by : ""));
            e.set("bySeat", sj::Value::integer(killer_b[k] ? killer_b[k]->by_seat : -1));
            e.set("x", sj::Value::integer(bcx(b)));
            e.set("y", sj::Value::integer(bcy(b)));
            e.set("size", sj::Value::integer(b.size));
            emit(e);
            if (b.type == B_CORE) {
                breach_tick = tick;
                emit(event("breach"));
            }
        }
        for (size_t k = 0; k < us.size(); ++k) {
            Unit& u = us[k];
            if (!u.alive || !u.spawned || u.hp > 0) continue;
            u.hp = 0;
            u.alive = false;
            sj::Value e = event("unit_destroyed");
            e.set("id", sj::Value::integer(u.id));
            e.set("kind", sj::Value::str(U_NAMES[u.type]));
            if (u.module >= 0) e.set("module", sj::Value::str(B_NAMES[u.module]));
            e.set("seat", sj::Value::integer(u.seat));
            e.set("side", sj::Value::str(SIDE_NAMES[u.side]));
            e.set("by", sj::Value::str(u.crashed ? "crash" : killer_u[k] ? killer_u[k]->by : ""));
            e.set("bySeat", sj::Value::integer(killer_u[k] ? killer_u[k]->by_seat : -1));
            e.set("x", sj::Value::integer(u.x));
            e.set("y", sj::Value::integer(u.y));
            emit(e);
        }
        // 8. score and end. With income, a side that lost every unit can still buy more, so only a breach or
        // the clock ends the battle.
        if (breach_tick >= 0) finish("breach");
        else if (tick >= R.battle_ticks) finish("time");
        else {
            const i64 s = attack_score_milli();
            if (s != last_score_ && tick - last_score_tick_ >= R.score_event_ticks) push_score_event();
        }
    }

    // Step velocity toward the desired one by at most accel.
    static void steer(Unit& u, i64 dvx, i64 dvy, i64 accel) {
        i64 ex = dvx - u.vx, ey = dvy - u.vy;
        const i64 e = isqrt(ex * ex + ey * ey);
        if (e > accel) {
            ex = ex * accel / e;
            ey = ey * accel / e;
        }
        u.vx += ex;
        u.vy += ey;
    }

    void move_ground(Unit& u) {
        const UnitRule& ur = R.u[u.type];
        const i64 limit = speed_limit(u);
        i64 dvx = 0, dvy = 0;
        if (u.has_move) {
            const i64 dx = u.mx - u.x, dy = u.my - u.y;
            const i64 d = isqrt(dx * dx + dy * dy);
            if (d > R.arrive_dist) {
                const i64 sp = std::min(limit, d);
                dvx = dx * sp / d;
                dvy = dy * sp / d;
            }
        }
        steer(u, dvx, dvy, ur.accel);
        const i64 speed2 = u.vx * u.vx + u.vy * u.vy;
        const i64 s = isqrt(speed2);
        if (u.type == U_TRUCK && speed2 > limit * limit) {
            aim_vector(u.vx, u.vy, limit, u.vx, u.vy);
        } else if (s > limit) {
            u.vx = u.vx * limit / s;
            u.vy = u.vy * limit / s;
        }
        if (u.vx != 0) {
            if (circle_blocked(u.x + u.vx, u.y, ur.radius)) u.vx = 0;
            else u.x += u.vx;
        }
        if (u.vy != 0) {
            if (circle_blocked(u.x, u.y + u.vy, ur.radius)) u.vy = 0;
            else u.y += u.vy;
        }
    }

    // Keep length in (speed - 1, speed]. Truncating both components can
    // lose up to sqrt(2). In that case adding one to the larger magnitude
    // is safe and makes re-normalizing at cruise leave both components alone.
    static void jet_vector(i64 dx, i64 dy, i64 speed, i64& vx, i64& vy) {
        aim_vector(dx, dy, speed, vx, vy);
        if (vx * vx + vy * vy <= (speed - 1) * (speed - 1)) {
            i64& major = std::abs(vx) >= std::abs(vy) ? vx : vy;
            major += major < 0 ? -1 : 1;
        }
    }

    void move_air(Unit& u) const {
        const i64 dx = u.has_move ? u.mx - u.x : 0;
        const i64 dy = u.has_move ? u.my - u.y : 0;
        if (u.vx == 0 && u.vy == 0) u.vx = u.side == SIDE_ATK ? R.u[U_JET].min_speed : -R.u[U_JET].min_speed;
        step_air_velocity(u.vx, u.vy, dx, dy, u.throttle, speed_limit(u), R.u[U_JET]);
        u.x = std::max(-R.air_margin, std::min(u.x + u.vx, R.map.w * R.cell + R.air_margin));
        u.y = std::max(-R.air_margin, std::min(u.y + u.vy, R.map.h * R.cell + R.air_margin));
    }

    // Truncate each normalized component, never the divisor. Aiming one unit
    // along a diagonal must give the same velocity as aiming a thousand.
    static void aim_vector(i64 dx, i64 dy, i64 speed, i64& vx, i64& vy) {
        const i64 d2 = dx * dx + dy * dy;
        if (d2 == 0) {
            vx = speed;
            vy = 0;
            return;
        }
        const auto component = [speed, d2](i64 delta) {
            const i64 scaled = delta * speed;
            const i64 magnitude = isqrt(scaled * scaled / d2);
            return delta < 0 ? -magnitude : magnitude;
        };
        vx = component(dx);
        vy = component(dy);
    }

    // A fixed turret and a truck carrying it share the same barrel physics.
    struct Mount {
        int weapon, side, seat;
        i64 cx, cy;
        int& aim;
        int& cooldown;
        FireOrder& order;
    };

    static bool hits_ground(const BuildingRule& br) {
        for (int k = 0; k < U_COUNT; ++k)
            if (k != U_JET && br.damage[k] > 0) return true;
        return false;
    }

    // Do not turn toward a substituted point. Recheck the vector after motion
    // every tick, including while reloading. A point at the muzzle has no bearing.
    static bool aim_in_range(const FireOrder& order, i64 x, i64 y, i64 range) {
        return order.has_aim && (order.ax != x || order.ay != y) && within(x, y, order.ax, order.ay, range);
    }

    void fire_mount(const Mount& m) {
        const BuildingRule& br = R.b[m.weapon];
        FireOrder& order = m.order;
        if (m.cooldown > 0) --m.cooldown;
        if (!aim_in_range(order, m.cx, m.cy, br.range)) return;
        const i64 dx = order.ax - m.cx, dy = order.ay - m.cy;
        const int want = best_angle(dx, dy);
        const int diff = angle_diff(m.aim, want);
        const int step = std::clamp(diff, -br.turn_deg, br.turn_deg);
        m.aim = (m.aim + step + 360) % 360;
        if (m.aim != want || m.cooldown > 0 || !order.fire) return;

        Projectile p;
        if (m.weapon == B_MISSILE) {
            p.target = unit_index(order.target);
            if (p.target < 0) return;
            const Unit& t = us[static_cast<size_t>(p.target)];
            if (!t.active() || !within(m.cx, m.cy, t.x, t.y, br.range)) return;
            p.launch_tick = tick;
        }
        p.id = next_proj_++;
        p.kind = mount_projectile_kind(m.weapon);
        p.layer = m.weapon == B_MISSILE ? L_HOMING : order.layer;
        p.side = m.side;
        p.seat = m.seat;
        p.x = m.cx;
        p.y = m.cy;
        aim_vector(dx, dy, br.shot_speed, p.vx, p.vy);
        p.left = (m.weapon == B_MISSILE ? br.flight : br.range + R.extra_range) * Projectile::FLIGHT_SCALE;
        for (int k = 0; k < U_COUNT; ++k) p.damage[k] = br.damage[k];
        if (m.side == SIDE_ATK) p.damage_building = br.damage_building;
        ps.push_back(p);
        order.fire = false;
        m.cooldown = br.cooldown;
    }

    void fire_turret(Building& b) {
        fire_mount(Mount{b.type, SIDE_DEF, b.seat, bcx(b), bcy(b), b.aim, b.cooldown, b.order});
    }

    // Test the segment from a mech to a unit's centre or the nearest point of
    // a building. The first contact with a solid cell must be on one of its
    // two facing edges. Include corner grazes, but not a shared endpoint.
    bool hammer_blocked(const Unit& u, i64 tx, i64 ty) const {
        const i64 cell = R.cell, dx = tx - u.x, dy = ty - u.y;
        const auto crosses = [cell](i64 a, i64 da, i64 b, i64 db, i64 lo_a, i64 lo_b) {
            const i64 span = std::abs(da);
            const i64 step = da > 0 ? lo_a - a : a - (lo_a + cell);
            if (step < 0 || step >= span) return false;
            // At t = step / span the other coordinate must lie on the edge.
            const i64 offset = (b - lo_b) * span + db * step;
            return offset >= 0 && offset <= cell * span;
        };
        const int x0 = static_cast<int>((std::min(u.x, tx) - 1) / cell);
        const int y0 = static_cast<int>((std::min(u.y, ty) - 1) / cell);
        const int x1 = std::min(R.map.w - 1, static_cast<int>(std::max(u.x, tx) / cell));
        const int y1 = std::min(R.map.h - 1, static_cast<int>(std::max(u.y, ty) / cell));
        for (int gy = y0; gy <= y1; ++gy) {
            for (int gx = x0; gx <= x1; ++gx) {
                if (!rock_[idx(gx, gy)] && occ_[idx(gx, gy)] < 0) continue;
                if (crosses(u.x, dx, u.y, dy, gx * cell, gy * cell) ||
                    crosses(u.y, dy, u.x, dx, gy * cell, gx * cell)) return true;
            }
        }
        return false;
    }

    // The program must name a single visible target. Check reach and obstruction
    // again after movement, without trying any other unit or building.
    void hammer(Unit& u, std::vector<Hit>& hits) {
        FireOrder& order = u.order;
        const UnitRule& ur = R.u[U_MECH];
        if (!order.fire || u.cooldown > 0) return;
        const int unit = unit_index(order.target);
        i64 x, y;
        int damage;
        if (unit >= 0) {
            const Unit& t = us[static_cast<size_t>(unit)];
            if (!t.active()) return;
            x = t.x;
            y = t.y;
            damage = ur.damage[t.type];
        } else {
            if (u.side != SIDE_ATK || order.target < 0 || order.target >= static_cast<int>(bs.size())) return;
            const Building& b = bs[static_cast<size_t>(order.target)];
            if (!b.alive) return;
            const auto point = nearest_point(b, u.x, u.y);
            x = point.first;
            y = point.second;
            damage = ur.damage_building;
        }
        if (damage <= 0 || !within(u.x, u.y, x, y, ur.range) || hammer_blocked(u, x, y)) return;
        u.aim = best_angle(x - u.x, y - u.y);
        hits.push_back(Hit{unit >= 0, unit >= 0 ? unit : order.target, damage, "hammer", u.seat,
                           static_cast<int>(events.size())});
        sj::Value e = event("hammer_hit");
        e.set("seat", sj::Value::integer(u.seat));
        e.set("id", sj::Value::integer(u.id));
        e.set("target", sj::Value::integer(order.target));
        e.set("x", sj::Value::integer(u.x));
        e.set("y", sj::Value::integer(u.y));
        e.set("tx", sj::Value::integer(x));
        e.set("ty", sj::Value::integer(y));
        emit(e);
        order.fire = false;
        u.cooldown = ur.cooldown;
    }

    void fire_unit(Unit& u, std::vector<Hit>& hits) {
        if (u.module >= 0) {
            fire_mount(Mount{u.module, u.side, u.seat, u.x, u.y, u.aim, u.cooldown, u.order});
            return;
        }
        if (u.cooldown > 0) --u.cooldown;
        u.aim = -1;
        if (u.type == U_MECH) {
            hammer(u, hits);
            return;
        }
        FireOrder& order = u.order;
        if (!aim_in_range(order, u.x, u.y, R.u[u.type].range)) return;
        const i64 dx = order.ax - u.x, dy = order.ay - u.y;
        if (u.type == U_JET && !in_fire_cone(u.vx, u.vy, dx, dy, R.u[U_JET].fire_cone_deg)) return;
        if (u.type != U_JET) u.aim = best_angle(dx, dy);
        if (!order.fire || u.cooldown > 0) return;
        shoot(u, dx, dy);
        order.fire = false;
    }

    void shoot(Unit& u, i64 tx, i64 ty) {
        const UnitRule& ur = R.u[u.type];
        Projectile p;
        p.id = next_proj_++;
        p.side = u.side;
        p.seat = u.seat;
        p.x = u.x;
        p.y = u.y;
        aim_vector(tx, ty, ur.shot_speed, p.vx, p.vy);
        p.damage_building = ur.damage_building;
        for (int k = 0; k < U_COUNT; ++k) p.damage[k] = ur.damage[k];
        if (u.type == U_JET) {
            p.kind = P_ROCKET;
            p.layer = L_ROCKET;
            p.damage_core = ur.damage_core;
            p.burst_x = u.x + tx;
            p.burst_y = u.y + ty;
            p.splash = ur.splash;
        } else {
            p.kind = u.type == U_TANK ? P_TANK : P_CAR;
            p.layer = L_GROUND;
            p.left = (ur.range + R.extra_range) * Projectile::FLIGHT_SCALE;
        }
        ps.push_back(p);
        u.cooldown = ur.cooldown;
    }

    void bomb_event(const char* type, const FallingBomb& p) {
        sj::Value e = event(type);
        e.set("id", sj::Value::integer(p.jet));
        e.set("seat", sj::Value::integer(p.seat));
        e.set("projectile", sj::Value::integer(p.id));
        e.set("x", sj::Value::integer(p.x));
        e.set("y", sj::Value::integer(p.y));
        e.set("radius", sj::Value::integer(R.u[U_JET].bomb.splash));
        e.set("impactTick", sj::Value::integer(p.impact_tick));
        emit(std::move(e));
    }

    void drop_bomb(Unit& u) {
        u.bomb = u.drop_bomb = false;
        FallingBomb p;
        p.jet = u.id;
        p.id = next_proj_++;
        p.seat = u.seat;
        p.side = u.side;
        p.x = u.x;
        p.y = u.y;
        p.impact_tick = tick + R.u[U_JET].bomb.fall_ticks;
        bombs_.push_back(p);
        bomb_event("bomb_drop", p);
    }

    void intercept_event(const char* type, const Incoming& p, const char* kind) {
        sj::Value e = event(type);
        e.set("id", sj::Value::integer(p.lock.id));
        e.set("seat", sj::Value::integer(p.lock.seat));
        e.set("x", sj::Value::integer(p.lock.x));
        e.set("y", sj::Value::integer(p.lock.y));
        e.set("projectile", sj::Value::integer(p.id));
        e.set("localProjectile", sj::Value::integer(p.local_ids.at(p.lock.id)));
        e.set("kind", sj::Value::str(kind));
        e.set("tx", sj::Value::integer(p.x));
        e.set("ty", sj::Value::integer(p.y));
        e.set("impactTick", sj::Value::integer(p.lock.impact_tick));
        emit(std::move(e));
    }

    // Existing locks take effect before movement. Only a fresh order for a
    // specific, still-unlocked round can create a lock. A lost race never retargets.
    void intercept() {
        const auto resolve = [&](Incoming& p, const char* kind) {
            if (!p.alive || p.lock.impact_tick != tick) return;
            p.alive = false;
            intercept_event("intercept_hit", p, kind);
        };
        for (Projectile& p : ps) resolve(p, P_NAMES[p.kind]);
        for (FallingBomb& p : bombs_) resolve(p, "bomb");

        const BuildingRule& br = R.b[B_INTERCEPTOR];
        const auto fire = [&](int id, int seat, i64 x, i64 y, int& aim, int& cooldown, FireOrder& order) {
            if (cooldown > 0) --cooldown;
            if (cooldown > 0 || !order.fire) return;
            const auto [p, kind] = threat(order.intercept);
            if (!p || p->side == side_of(seat) || p->lock.impact_tick >= 0) return;
            const i64 dx = p->x - x, dy = p->y - y, d2 = dx * dx + dy * dy;
            if (d2 > br.range * br.range) return;
            // ceil(distance / speed), at least one tick even for a point-blank shot.
            const i64 flight = 1 + isqrt(d2 - 1) / br.shot_speed;
            p->lock = {id, seat, x, y, tick + flight};
            aim = best_angle(dx, dy);
            order.fire = false;
            cooldown = br.cooldown;
            intercept_event("intercept_fire", *p, kind);
        };
        for (Building& b : bs)
            if (b.alive && b.build_left == 0 && b.type == B_INTERCEPTOR)
                fire(b.id, b.seat, bcx(b), bcy(b), b.aim, b.cooldown, b.order);
        for (Unit& u : us)
            if (u.active() && u.module == B_INTERCEPTOR)
                fire(u.id, u.seat, u.x, u.y, u.aim, u.cooldown, u.order);
    }

    // Move a projectile one tick in short sub-steps and collect what it hits.
    void advance(Projectile& p, std::vector<Hit>& hits) {
        if (p.layer == L_HOMING) {
            advance_missile(p, hits);
            return;
        }
        // Rockets collide with nothing en route. Only snap to the original
        // aim point when that final displacement fits in one tick. Rounding
        // each velocity component can leave one axis a little behind.
        if (p.layer == L_ROCKET) {
            const i64 dx = p.burst_x - p.x, dy = p.burst_y - p.y;
            const i64 speed = R.u[U_JET].shot_speed;
            if (dx * dx + dy * dy <= speed * speed) {
                p.x = p.burst_x;
                p.y = p.burst_y;
                blast(p, p.splash, {p.damage_building, p.damage_core, p.damage_building}, p.damage, P_NAMES[p.kind], hits);
            } else {
                p.x += std::clamp(dx, -std::abs(p.vx), std::abs(p.vx));
                p.y += std::clamp(dy, -std::abs(p.vy), std::abs(p.vy));
            }
            return;
        }
        const i64 distance = p.tick_distance();
        const i64 n = std::max<i64>(1, (distance / Projectile::FLIGHT_SCALE + 249) / 250);
        const i64 sx = p.x, sy = p.y;
        for (i64 k = 1; k <= n; ++k) {
            const bool last = p.sample(sx, sy, distance, k, n);
            const i64 px = p.x, py = p.y;
            // Attack-side ground shots stop at the first building in the way; the defense never blocks its own shots.
            if (p.layer == L_GROUND && p.side == SIDE_ATK) {
                const int hb = building_at(px, py);
                if (hb >= 0) {
                    // A shell with no building damage (most gun trucks') does nothing to it, but it still stops.
                    if (p.damage_building > 0) hits.push_back(Hit{false, hb, p.damage_building, P_NAMES[p.kind], p.seat});
                    p.alive = false;
                    return;
                }
            }
            const int hu = unit_at(px, py, p.layer == L_AIR, 1 - p.side);
            if (hu >= 0) {
                const Unit& u = us[static_cast<size_t>(hu)];
                hits.push_back(Hit{true, hu, p.damage[u.type], P_NAMES[p.kind], p.seat});
                p.alive = false;
                return;
            }
            if (p.layer == L_GROUND && in_rock(px, py)) {
                p.alive = false;
                return;
            }
            if (last) {
                p.alive = false;
                return;
            }
        }
        p.left -= distance;
    }

    // At launch the missile follows the program's aim exactly. From the next
    // tick it can steer toward its named target. A lost target means straight
    // flight without hits until the remaining flight distance runs out.
    void advance_missile(Projectile& p, std::vector<Hit>& hits) {
        const BuildingRule& mr = R.b[B_MISSILE];
        const Unit& t = us[static_cast<size_t>(p.target)];
        const bool chase = t.active();
        if (chase && tick > p.launch_tick) {
            const i64 dx = t.x - p.x, dy = t.y - p.y;
            const int cur = best_angle(p.vx, p.vy), want = best_angle(dx, dy);
            const int diff = angle_diff(cur, want);
            if (diff >= -mr.steer_deg && diff <= mr.steer_deg) {
                aim_vector(dx, dy, mr.shot_speed, p.vx, p.vy);
            } else {
                const int a = cur + (diff > 0 ? mr.steer_deg : -mr.steer_deg);
                aim_vector(cos_deg(a), sin_deg(a), mr.shot_speed, p.vx, p.vy);
            }
        }
        const i64 n = std::max<i64>(1, (mr.shot_speed + 249) / 250);
        const i64 sx = p.x, sy = p.y;
        const i64 distance = p.tick_distance();
        const i64 rr = R.u[t.type].radius + R.proj_radius;
        for (i64 k = 1; k <= n; ++k) {
            const bool last = p.sample(sx, sy, distance, k, n);
            if (chase) {
                const i64 dx = t.x - p.x, dy = t.y - p.y;
                if (dx * dx + dy * dy < rr * rr) {
                    hits.push_back(Hit{true, p.target, p.damage[t.type], P_NAMES[p.kind], p.seat});
                    p.alive = false;
                    return;
                }
            }
            if (last) {
                p.alive = false;
                return;
            }
        }
        p.left -= distance;
    }

    bool in_rock(i64 px, i64 py) const {
        if (px < 0 || py < 0) return false;
        const int gx = static_cast<int>(px / R.cell), gy = static_cast<int>(py / R.cell);
        if (gx >= R.map.w || gy >= R.map.h) return false;
        return rock_[idx(gx, gy)] != 0;
    }

    // Lowest index of a solid building touched by a projectile circle at (px, py), or -1.
    int building_at(i64 px, i64 py) const {
        const i64 r = R.proj_radius;
        if (px + r < 0 || py + r < 0) return -1;
        int best = -1;
        const int gx0 = static_cast<int>(std::max<i64>(0, (px - r) / R.cell));
        const int gy0 = static_cast<int>(std::max<i64>(0, (py - r) / R.cell));
        const int gx1 = static_cast<int>(std::min<i64>(R.map.w - 1, (px + r) / R.cell));
        const int gy1 = static_cast<int>(std::min<i64>(R.map.h - 1, (py + r) / R.cell));
        for (int gy = gy0; gy <= gy1; ++gy) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                const int bi = occ_[idx(gx, gy)];
                if (bi < 0 || (best >= 0 && bi >= best)) continue;
                if (rect_dist2(bs[static_cast<size_t>(bi)], px, py) < r * r) best = bi;
            }
        }
        return best;
    }

    // Lowest index of a unit of the given side and layer touched at (px, py), or -1.
    int unit_at(i64 px, i64 py, bool air, int side) const {
        for (size_t k = 0; k < us.size(); ++k) {
            const Unit& u = us[k];
            if (!u.active() || u.side != side || (u.type == U_JET) != air) continue;
            const i64 rr = R.u[u.type].radius + R.proj_radius;
            const i64 dx = u.x - px, dy = u.y - py;
            if (dx * dx + dy * dy < rr * rr) return static_cast<int>(k);
        }
        return -1;
    }

    // Each building in a rocket or bomb blast takes damage according to its own type.
    struct BlastDamage {
        int building, core, wall;
    };
    void blast(Incoming& p, i64 radius, BlastDamage buildings, const int damage[U_COUNT], const char* by, std::vector<Hit>& hits) {
        if (p.side == SIDE_ATK) {
            for (size_t k = 0; k < bs.size(); ++k) {
                const Building& b = bs[k];
                if (!b.alive || rect_dist2(b, p.x, p.y) > radius * radius) continue;
                const int amount = b.type == B_CORE ? buildings.core : (b.type == B_WALL ? buildings.wall : buildings.building);
                if (amount > 0) hits.push_back(Hit{false, static_cast<int>(k), amount, by, p.seat});
            }
        }
        for (size_t k = 0; k < us.size(); ++k) {
            const Unit& u = us[k];
            if (!u.alive || !u.spawned || u.side == p.side || u.type == U_JET || damage[u.type] <= 0) continue;
            const i64 dx = u.x - p.x, dy = u.y - p.y;
            if (dx * dx + dy * dy <= radius * radius)
                hits.push_back(Hit{true, static_cast<int>(k), damage[u.type], by, p.seat});
        }
        p.alive = false;
    }
};

}  // namespace siege
