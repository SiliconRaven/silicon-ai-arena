// AI Element Arena engine, rules elem-0.10.
//
// One header shared by the referee, the sparring bots and the players' programs, so a program can load an
// observation into an Engine and simulate ahead with exactly the referee's rules. Integer-only, no randomness in
// the rules themselves; the only seeded draw breaks exact ties in kill credit and fire ownership.
//
// Coordinates: x grows to the right, y grows downwards, cell index = y * w + x. Directions N, E, S, W.
// Distances: "cheb" is the Chebyshev distance max(|dx|, |dy|).
//
// One tick, in this order (see docs/DESIGN.md and workspace/RULES.md):
//   0. timers: cast cooldown, move cooldown and stun each go down by 1 (not below 0)
//   1. decisions (only on decision ticks): move intent, draw channel, spear charge, casts
//   2. movement, then the orb: it appears on the middle cell, and a player standing there takes it
//   3. channels: draws gain energy, spear charges grow
//   4. direct skills: ice shields, gusts, water jets (knockback), freezes, chain lightning, flames, flying spears,
//      tornadoes, then rain
//   5. landing shots: water splashes, then ice balls, then fireballs, then lightning
//   6. fire: burning cells burn one tick (burn out to ash; a burning tower keeps burning and loses hp), then spread;
//      towers at 0 hp collapse
//   7. puddles evaporate, ice and ice walls melt, visual timers
//   8. ring of magma
//   9. standing in water wets, in fire dries; burning players take damage and light the ground; fire or magma hurts
//  10. all damage of the tick is applied together; deaths; teams out
//  11. empty element slots are dropped; end check
//
// Element slots: a player holds at most `player.slots` elements, each with its own energy (0..energy_cap). The
// slot list is ordered by when each element was last drawn, the most recent last; drawing an element not held
// when every slot is taken replaces the last slot.
#pragma once

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"

namespace elem {

using ej::Value;

enum El : int { FIRE = 0, WATER = 1, BOLT = 2, ICE = 3, WIND = 4, EL_COUNT = 5 };

inline const char* el_name(int e) {
    switch (e) {
        case FIRE: return "fire";
        case WATER: return "water";
        case BOLT: return "bolt";
        case ICE: return "ice";
        case WIND: return "wind";
        default: return "none";
    }
}

inline int el_from(const std::string& s) {
    if (s == "fire") return FIRE;
    if (s == "water") return WATER;
    if (s == "bolt") return BOLT;
    if (s == "ice") return ICE;
    if (s == "wind") return WIND;
    return -1;
}

enum Terrain : uint8_t {
    FLOOR, GRASS, LAKE, WALL, WOOD, BRAZIER, PYLON, ASH, MAGMA, CRYSTAL, VENT, TOWER, RUBBLE, PIT, TERRAIN_COUNT
};

inline char terrain_char(int t) { return ".,~#=BP_MIVTRH"[t]; }

inline int terrain_from(char c) {
    const char* codes = ".,~#=BP_MIVTRH";
    for (int i = 0; i < TERRAIN_COUNT; ++i)
        if (codes[i] == c) return i;
    return -1;
}

// Direction order N, E, S, W is also the tie order wherever the rules need one.
constexpr int DX[4] = {0, 1, 0, -1};
constexpr int DY[4] = {-1, 0, 1, 0};
inline const char* dir_name(int d) { return d == 0 ? "N" : d == 1 ? "E" : d == 2 ? "S" : "W"; }
inline int dir_from(const std::string& s) {
    if (s == "N") return 0;
    if (s == "E") return 1;
    if (s == "S") return 2;
    if (s == "W") return 3;
    return -1;
}

inline int cheb(int x0, int y0, int x1, int y1) { return std::max(std::abs(x1 - x0), std::abs(y1 - y0)); }

// Damage causes.
enum Cause : int {
    C_HIT = 0, C_FIRE = 1, C_ZAP = 2, C_STRIKE = 3, C_MAGMA = 4, C_FLAME = 5, C_JET = 6, C_SPEAR = 7, C_FREEZE = 8,
    C_ICEBALL = 9, C_GUST = 10, C_TORNADO = 11, C_CHAIN = 12, C_COLLAPSE = 13, C_BURNING = 14, C_FALL = 15,
    C_SURGE = 16, CAUSE_COUNT = 17
};
inline const char* cause_name(int c) {
    switch (c) {
        case C_HIT: return "fireball";
        case C_FIRE: return "fire";
        case C_ZAP: return "zap";
        case C_STRIKE: return "strike";
        case C_FLAME: return "flame";
        case C_JET: return "jet";
        case C_SPEAR: return "spear";
        case C_FREEZE: return "freeze";
        case C_ICEBALL: return "iceball";
        case C_GUST: return "gust";
        case C_TORNADO: return "tornado";
        case C_CHAIN: return "chain";
        case C_COLLAPSE: return "collapse";
        case C_BURNING: return "burning";
        case C_FALL: return "fall";
        case C_SURGE: return "surge";
        default: return "magma";
    }
}

// Skills. A cast names one; fireball, waterball, strike and freeze aim at a cell, flame, jet and shield at a
// direction, spear at a cell after charging. An ice ball is a water ball that was frozen in flight (not castable).
enum Skill : int {
    SK_FIREBALL = 0, SK_WATERBALL = 1, SK_STRIKE = 2, SK_FLAME = 3, SK_JET = 4, SK_SPEAR = 5, SK_FREEZE = 6,
    SK_SHIELD = 7, SK_ICEBALL = 8, SK_GUST = 9, SK_TORNADO = 10, SK_STEER = 11, SK_RAIN = 12, SK_CHAIN = 13, SKILL_COUNT = 14
};
inline const char* skill_name(int k) {
    switch (k) {
        case SK_FIREBALL: return "fireball";
        case SK_WATERBALL: return "waterball";
        case SK_STRIKE: return "strike";
        case SK_FLAME: return "flame";
        case SK_JET: return "jet";
        case SK_SPEAR: return "spear";
        case SK_FREEZE: return "freeze";
        case SK_SHIELD: return "shield";
        case SK_ICEBALL: return "iceball";
        case SK_GUST: return "gust";
        case SK_TORNADO: return "tornado";
        case SK_STEER: return "steer";
        case SK_RAIN: return "rain";
        case SK_CHAIN: return "chain";
        default: return "none";
    }
}
inline int skill_from(const std::string& s) {
    for (int k = 0; k < SKILL_COUNT; ++k)
        if (s == skill_name(k)) return k;
    return -1;
}
inline int skill_el(int k) {
    if (k == SK_FIREBALL || k == SK_FLAME) return FIRE;
    if (k == SK_WATERBALL || k == SK_JET || k == SK_RAIN) return WATER;
    if (k == SK_FREEZE || k == SK_SHIELD || k == SK_ICEBALL) return ICE;
    if (k == SK_GUST || k == SK_TORNADO || k == SK_STEER) return WIND;
    return BOLT;
}
// The plain cast of each element (fireball, waterball, strike; for ice the shield, which has a fixed cost).
inline int ball_skill(int el) {
    return el == FIRE ? SK_FIREBALL : el == WATER ? SK_WATERBALL : el == ICE ? SK_SHIELD : el == WIND ? SK_TORNADO : SK_STRIKE;
}

constexpr int MAX_SLOTS = 5;

// Integer division rounded to nearest, halves away from zero (b > 0).
inline int rdiv(int a, int b) { return a >= 0 ? (2 * a + b) / (2 * b) : -((-2 * a + b) / (2 * b)); }

// ---------------------------------------------------------------------------------------------------------------
// Rules

inline const Value& path_value(const Value& root, const char* path_c) {
    const std::string path(path_c);
    const Value* cur = &root;
    size_t start = 0;
    while (true) {
        size_t dot = path.find('.', start);
        std::string key = path.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        const Value* next = cur->find(key);
        if (!next) throw std::runtime_error("rules: missing " + path);
        cur = next;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return *cur;
}

inline int path_int(const Value& root, const std::string& path) {
    const Value& v = path_value(root, path.c_str());
    if (!v.is_number()) throw std::runtime_error("rules: " + path + " is not a number");
    return static_cast<int>(std::llround(v.num_val));
}

// Defaults mirror game/rules.json; matches always load the real numbers with Rules::from_json.
struct Rules {
    std::string version;
    int tick_rate = 10, decision_ticks = 2, max_ticks = 1500;
    int team_count = 4, team_size = 1;
    int hp = 100, move_ticks = 3, water_move_ticks = 5;
    int slot_cap = 3, energy_cap = 12;
    int start_n = 0, start_el[MAX_SLOTS] = {}, start_en[MAX_SLOTS] = {};  // what a match can start with ...
    int start_draw = 3;                                                   // ... and how many of them it does
    int draw_reach = 1, draw_per_tick = 1;
    int cast_cooldown = 6;
    int range[EL_COUNT] = {6, 6, 7, 6, 4};  // fireball, waterball, strike, freeze, tornado
    int speed[EL_COUNT] = {1, 1, 0, 1, 0};  // an ice ball flies on at the water ball's speed
    int cost[EL_COUNT] = {4, 6, 4, 4, 6};   // energy of a fireball, waterball, strike, shield, tornado
    int flame_range = 3, flame_cost = 1, flame_damage = 2, flame_cooldown = 2;
    int jet_range = 5, jet_cost = 2, jet_damage = 3, jet_push = 2, jet_impact = 4, jet_cooldown = 2, jet_wet = 30;
    int freeze_cells = 2, frozen_ticks = 60, melt_puddle = 60, freeze_damage = 0, root_ticks = 10, ice_ball_damage = 10;
    int wall_ticks = 60;
    int gust_max = 6, gust_impact = 4, gust_radius_base = 1, gust_radius_step = 3, tornado_ticks = 60, tornado_move = 3, tornado_damage = 3;
    int tornado_fire_damage = 6, steer_cost = 1, tornado_radius = 1, storm_damage = 8, storm_stun = 2;
    int rain_cost = 8, rain_range = 6, rain_radius = 1, rain_ticks = 50;
    int chain_cost = 6, chain_range = 5, chain_damage = 12, chain_decay = 75, chain_jump = 3, chain_hops = 3;
    int tower_hp = 60, tower_burn = 2, tower_fall = 3, collapse_damage = 35, collapse_stun = 4;
    int wet_ticks = 30, burning_ticks = 30, burning_dpt = 1;  // player status effects
    int dry_reach = 1;                                        // standing this close to a brazier dries
    int pit_damage = 50, pit_stun = 4, pit_safe_ticks = 20;   // falling into a pit
    int gust_cut = 10, steer_refill = 10;                     // tornado ticks an enemy gust takes off per power, a steer adds
    int spear_min = 2, spear_max = 8, spear_cost = 1, spear_range_base = 2, spear_range_per = 1;
    int spear_damage_base = 4, spear_damage_per = 4, spear_speed_base = 1, spear_speed_step = 3, spear_stun = 0;
    int fire_hit_damage = 12, floor_burn = 12, grass_burn = 40, wood_burn = 80, spread_after = 6, fire_dpt = 3;
    int water_radius = 1, puddle_ticks = 250;
    int bolt_delay = 6, strike_damage = 30, strike_stun = 4, zap_damage = 40, zap_stun = 4;
    int ring_start = 100, ring_every = 100, ring_dpt = 8;
    int orb_first = 80, orb_every = 120, orb_hp = 25, orb_max_hp = 200;  // the orb in the middle
    int credit_window = 50;
    int steam_ticks = 12, zap_ticks = 4;

    std::string map_id;
    int w = 0, h = 0;
    std::vector<std::string> rows;
    std::vector<std::pair<int, int>> anchors;

    int seat_count() const { return team_count * team_size; }
    // The opening of a match: which start_draw of the start slots everybody begins with (indices, in list order). Match
    // seed s takes choice s mod C(start_n, start_draw), so any C(n, k) seeds in a row (10 for 3 of 5) play each opening once.
    std::vector<int> opening(uint64_t match_seed) const {
        const int k = std::min(start_draw, start_n);
        std::vector<std::vector<int>> choices;
        for (int mask = 0; mask < (1 << start_n); ++mask) {
            std::vector<int> picked;
            for (int i = 0; i < start_n; ++i)
                if (mask >> i & 1) picked.push_back(i);
            if (static_cast<int>(picked.size()) == k) choices.push_back(picked);
        }
        return choices[static_cast<size_t>(match_seed % choices.size())];
    }
    int spear_range(int charge) const { return spear_range_base + spear_range_per * charge; }
    int gust_radius(int power) const { return gust_radius_base + power / std::max(1, gust_radius_step); }
    int spear_damage(int charge) const { return spear_damage_base + spear_damage_per * charge; }
    int spear_speed(int charge) const { return spear_speed_base + charge / spear_speed_step; }

    static Rules from_json(const Value& v) {
        Rules r;
        if (const Value* ver = v.find("version")) r.version = ver->is_string() ? ver->str_val : "";
        r.tick_rate = path_int(v, "match.tick_rate");
        r.decision_ticks = path_int(v, "match.decision_ticks");
        r.max_ticks = path_int(v, "match.max_ticks");
        r.team_count = path_int(v, "teams.count");
        r.team_size = path_int(v, "teams.size");
        r.hp = path_int(v, "player.hp");
        r.move_ticks = path_int(v, "player.move_ticks");
        r.water_move_ticks = path_int(v, "player.water_move_ticks");
        r.slot_cap = path_int(v, "player.slots");
        r.energy_cap = path_int(v, "player.energy_cap");
        const Value& ss = path_value(v, "player.start_slots");
        if (!ss.is_array()) throw std::runtime_error("rules: player.start_slots is not a list");
        for (const Value& s : ss.arr_val) {
            if (!s.is_array() || s.arr_val.size() != 2 || !s.arr_val[0].is_string() || !s.arr_val[1].is_number())
                throw std::runtime_error("rules: player.start_slots entries are [element, energy]");
            if (r.start_n >= MAX_SLOTS) throw std::runtime_error("rules: too many start slots");
            r.start_el[r.start_n] = el_from(s.arr_val[0].str_val);
            r.start_en[r.start_n] = static_cast<int>(std::llround(s.arr_val[1].num_val));
            r.start_n += 1;
        }
        r.start_draw = path_int(v, "player.start_draw");
        r.draw_reach = path_int(v, "draw.reach");
        r.draw_per_tick = path_int(v, "draw.per_tick");
        r.cast_cooldown = path_int(v, "cast.cooldown_ticks");
        r.range[FIRE] = path_int(v, "fire.range");
        r.speed[FIRE] = path_int(v, "fire.speed");
        r.fire_hit_damage = path_int(v, "fire.hit_damage");
        r.cost[FIRE] = path_int(v, "fire.cost");
        r.flame_range = path_int(v, "fire.flame.range");
        r.flame_cost = path_int(v, "fire.flame.cost_per_tick");
        r.flame_damage = path_int(v, "fire.flame.damage_per_tick");
        r.flame_cooldown = path_int(v, "fire.flame.cooldown_ticks");
        r.floor_burn = path_int(v, "fire.floor_burn_ticks");
        r.grass_burn = path_int(v, "fire.grass_burn_ticks");
        r.wood_burn = path_int(v, "fire.wood_burn_ticks");
        r.spread_after = path_int(v, "fire.spread_after_ticks");
        r.fire_dpt = path_int(v, "fire.damage_per_tick");
        r.range[WATER] = path_int(v, "water.range");
        r.speed[WATER] = path_int(v, "water.speed");
        r.water_radius = path_int(v, "water.radius");
        r.puddle_ticks = path_int(v, "water.puddle_ticks");
        r.cost[WATER] = path_int(v, "water.cost");
        r.jet_range = path_int(v, "water.jet.range");
        r.jet_cost = path_int(v, "water.jet.cost");
        r.jet_damage = path_int(v, "water.jet.damage");
        r.jet_push = path_int(v, "water.jet.push");
        r.jet_impact = path_int(v, "water.jet.impact_per_cell");
        r.jet_cooldown = path_int(v, "water.jet.cooldown_ticks");
        r.jet_wet = path_int(v, "water.jet.wet_ticks");
        r.range[BOLT] = path_int(v, "bolt.range");
        r.bolt_delay = path_int(v, "bolt.delay_ticks");
        r.strike_damage = path_int(v, "bolt.strike_damage");
        r.strike_stun = path_int(v, "bolt.strike_stun_ticks");
        r.zap_damage = path_int(v, "bolt.zap_damage");
        r.zap_stun = path_int(v, "bolt.zap_stun_ticks");
        r.cost[BOLT] = path_int(v, "bolt.cost");
        r.spear_min = path_int(v, "bolt.spear.min_charge");
        r.spear_max = path_int(v, "bolt.spear.max_charge");
        r.spear_cost = path_int(v, "bolt.spear.cost_per_charge");
        r.spear_range_base = path_int(v, "bolt.spear.range_base");
        r.spear_range_per = path_int(v, "bolt.spear.range_per_charge");
        r.spear_damage_base = path_int(v, "bolt.spear.damage_base");
        r.spear_damage_per = path_int(v, "bolt.spear.damage_per_charge");
        r.spear_speed_base = path_int(v, "bolt.spear.speed_base");
        r.spear_speed_step = path_int(v, "bolt.spear.speed_charge_step");
        r.spear_stun = path_int(v, "bolt.spear.stun_ticks");
        r.range[ICE] = path_int(v, "ice.freeze.range");
        r.speed[ICE] = r.speed[WATER];
        r.cost[ICE] = path_int(v, "ice.shield.cost");
        r.freeze_cells = path_int(v, "ice.freeze.cells_per_energy");
        r.frozen_ticks = path_int(v, "ice.frozen_ticks");
        r.melt_puddle = path_int(v, "ice.melt_puddle_ticks");
        r.freeze_damage = path_int(v, "ice.freeze_damage");
        r.root_ticks = path_int(v, "ice.root_ticks");
        r.ice_ball_damage = path_int(v, "ice.ball_damage");
        r.wall_ticks = path_int(v, "ice.shield.wall_ticks");
        r.gust_max = path_int(v, "wind.gust.max_power");
        r.gust_impact = path_int(v, "wind.gust.impact_per_cell");
        r.gust_radius_base = path_int(v, "wind.gust.radius_base");
        r.gust_radius_step = path_int(v, "wind.gust.radius_step");
        r.range[WIND] = path_int(v, "wind.tornado.range");
        r.cost[WIND] = path_int(v, "wind.tornado.cost");
        r.tornado_ticks = path_int(v, "wind.tornado.ticks");
        r.tornado_move = path_int(v, "wind.tornado.move_ticks");
        r.tornado_damage = path_int(v, "wind.tornado.damage");
        r.tornado_fire_damage = path_int(v, "wind.tornado.fire_damage");
        r.steer_cost = path_int(v, "wind.tornado.steer_cost");
        r.tornado_radius = path_int(v, "wind.tornado.radius");
        r.storm_damage = path_int(v, "wind.tornado.storm_damage");
        r.storm_stun = path_int(v, "wind.tornado.storm_stun_ticks");
        r.rain_cost = path_int(v, "water.rain.cost");
        r.rain_range = path_int(v, "water.rain.range");
        r.rain_radius = path_int(v, "water.rain.radius");
        r.rain_ticks = path_int(v, "water.rain.ticks");
        r.chain_cost = path_int(v, "bolt.chain.cost");
        r.chain_range = path_int(v, "bolt.chain.range");
        r.chain_damage = path_int(v, "bolt.chain.damage");
        r.chain_decay = path_int(v, "bolt.chain.decay_percent");
        r.chain_jump = path_int(v, "bolt.chain.jump");
        r.chain_hops = path_int(v, "bolt.chain.hops");
        r.tower_hp = path_int(v, "tower.hp");
        r.tower_burn = path_int(v, "tower.burn_damage_per_tick");
        r.tower_fall = path_int(v, "tower.fall_length");
        r.collapse_damage = path_int(v, "tower.collapse_damage");
        r.collapse_stun = path_int(v, "tower.collapse_stun_ticks");
        r.wet_ticks = path_int(v, "status.wet_ticks");
        r.burning_ticks = path_int(v, "status.burn_ticks");
        r.burning_dpt = path_int(v, "status.burn_damage_per_tick");
        r.dry_reach = path_int(v, "status.brazier_dry_reach");
        r.pit_damage = path_int(v, "pit.damage");
        r.pit_stun = path_int(v, "pit.stun_ticks");
        r.pit_safe_ticks = path_int(v, "pit.safe_ticks");
        r.gust_cut = path_int(v, "wind.tornado.gust_cut_ticks_per_power");
        r.steer_refill = path_int(v, "wind.tornado.steer_refill_ticks");
        r.ring_start = path_int(v, "ring.start_tick");
        r.ring_every = path_int(v, "ring.every_ticks");
        r.ring_dpt = path_int(v, "ring.damage_per_tick");
        r.orb_first = path_int(v, "orb.first_tick");
        r.orb_every = path_int(v, "orb.every_ticks");
        r.orb_hp = path_int(v, "orb.hp");
        r.orb_max_hp = path_int(v, "orb.max_hp");
        r.credit_window = path_int(v, "credit.window_ticks");
        r.steam_ticks = path_int(v, "visual.steam_ticks");
        r.zap_ticks = path_int(v, "visual.zap_ticks");

        const Value& m = path_value(v, "map");
        r.map_id = m.get_string("id", "");
        r.w = static_cast<int>(m.get_int("w", 0));
        r.h = static_cast<int>(m.get_int("h", 0));
        const Value& rows = path_value(m, "rows");
        for (const Value& row : rows.arr_val) r.rows.push_back(row.str_val);
        const Value& anchors = path_value(m, "anchors");
        for (const Value& a : anchors.arr_val) {
            if (!a.is_array() || a.arr_val.size() != 2) throw std::runtime_error("rules: bad anchor");
            r.anchors.emplace_back(static_cast<int>(a.arr_val[0].num_val), static_cast<int>(a.arr_val[1].num_val));
        }
        r.validate();
        return r;
    }

    void validate() const {
        if (tick_rate < 1 || decision_ticks < 1 || max_ticks < 1) throw std::runtime_error("rules: bad match timing");
        if (team_count < 2) throw std::runtime_error("rules: need at least 2 teams");
        if (team_size < 1) throw std::runtime_error("rules: team size must be at least 1");
        if (static_cast<int>(anchors.size()) < team_count)
            throw std::runtime_error("rules: map has fewer spawn anchors than teams");
        if (w < 3 || h < 3 || static_cast<int>(rows.size()) != h) throw std::runtime_error("rules: bad map size");
        for (const std::string& row : rows) {
            if (static_cast<int>(row.size()) != w) throw std::runtime_error("rules: map row has the wrong width");
            for (char c : row) {
                int t = terrain_from(c);
                if (t < 0 || t == ASH || t == MAGMA || t == RUBBLE) throw std::runtime_error(std::string("rules: bad map cell ") + c);
            }
        }
        if (move_ticks < 1 || water_move_ticks < 1 || cast_cooldown < 1 || flame_cooldown < 1 || jet_cooldown < 1)
            throw std::runtime_error("rules: timers must be at least 1");
        if (slot_cap < 1 || slot_cap > MAX_SLOTS || energy_cap < 1 || draw_per_tick < 1)
            throw std::runtime_error("rules: bad element slots");
        if (start_draw < 0 || std::min(start_draw, start_n) > slot_cap) throw std::runtime_error("rules: more start slots than slots");
        for (int i = 0; i < start_n; ++i) {
            if (start_el[i] < 0 || start_en[i] < 1 || start_en[i] > energy_cap) throw std::runtime_error("rules: bad start slot");
            for (int j = 0; j < i; ++j)
                if (start_el[j] == start_el[i]) throw std::runtime_error("rules: an element twice in start slots");
        }
        for (int e = 0; e < EL_COUNT; ++e)
            if (cost[e] < 1) throw std::runtime_error("rules: costs must be at least 1");
        if (flame_cost < 1 || jet_cost < 1 || spear_cost < 1 || flame_range < 1 || jet_range < 1 || jet_push < 0 ||
            jet_impact < 0)
            throw std::runtime_error("rules: bad flame or jet");
        if (spear_min < 1 || spear_max < spear_min || spear_speed_base < 1 || spear_speed_step < 1)
            throw std::runtime_error("rules: bad spear");
        if (freeze_cells < 1 || frozen_ticks < 1 || melt_puddle < 0 || root_ticks < 0 || wall_ticks < 1 || jet_wet < 0)
            throw std::runtime_error("rules: bad ice");
        if (gust_max < 1 || gust_impact < 0 || tornado_ticks < 1 || tornado_move < 1 || steer_cost < 1 || tornado_radius < 0)
            throw std::runtime_error("rules: bad wind");
        if (rain_cost < 1 || rain_ticks < 1 || rain_radius < 0 || chain_cost < 1 || chain_hops < 0 || chain_decay < 0 ||
            tower_hp < 1 || tower_fall < 0)
            throw std::runtime_error("rules: bad rain, chain or tower");
        if (pit_damage < 0 || pit_stun < 0 || pit_safe_ticks < 0 || gust_cut < 0 || steer_refill < 0 || dry_reach < 0)
            throw std::runtime_error("rules: bad pit, gust cut or drying");
        if (speed[FIRE] < 1 || speed[WATER] < 1 || bolt_delay < 1) throw std::runtime_error("rules: bad shot timing");
        if (ring_every < 1) throw std::runtime_error("rules: ring.every_ticks must be at least 1");
        if (orb_every < 1 || orb_hp < 0 || orb_max_hp < 1) throw std::runtime_error("rules: bad orb");
    }
};

// ---------------------------------------------------------------------------------------------------------------
// State

struct Cell {
    uint8_t t = FLOOR;
    int burn = 0;    // ticks of fire left; > 0 means burning (magma burns forever and keeps 0 here)
    int age = 0;     // fire ticks already burnt
    int owner = -1;  // seat whose fire this is, -1 for none
    int puddle = 0;  // ticks of puddle water left; only on floor, grass or ash
    int ice = 0;     // ticks of ice left on the surface (frozen water or frost); > 0: not water, walkable
    int wall = 0;    // ticks of ice wall left; > 0: impassable, stops jets, flames and spears
    int hp = 0;      // a tower's hit points
    int hit_by = -1, hit_fx = -1, hit_fy = -1;  // a tower's last damage: who, and from where (fall direction)
    int steam = 0;   // visual only
    int zap = 0;     // visual only
};

struct Player {
    int seat = 0, team = 0, slot = 0;
    int x = 0, y = 0;
    int hp = 0;
    bool alive = true;
    // element slots, ordered by when each was last drawn (most recent last)
    int nslots = 0;
    int slot_el[MAX_SLOTS] = {};
    int slot_en[MAX_SLOTS] = {};
    int stun = 0, cd = 0, move_cd = 0;
    int root = 0;                                // frozen in place: cannot move or be pushed
    int wet = 0;                                 // ticks of being wet (lightning paralyses, freezing roots)
    int burning = 0, burn_owner = -1;            // ticks of being on fire, and who lit them
    int pit_safe = 0;                            // ticks after climbing out of a pit in which pushes stop at its edge
    int chan_el = -1, chan_start = 0;            // draw channel: element, tick it started
    bool charging = false;                       // spear charge
    int charge = 0, charge_start = 0;
    int spray_dir = -1, spray_left = 0;          // flame: direction, ticks of spraying left in this window
    int jet_dir = -1;                            // jet fired by this tick's decision (resolved in the same tick)
    int jet_charge = 0;                          // ... and the spear charge it carries (0: a plain jet)
    int shield_dir = -1;                         // shield raised by this tick's decision
    int freeze_x = -1, freeze_y = -1, freeze_power = 0;  // freeze cast by this tick's decision
    int gust_dir = -1, gust_power = 0;           // gust cast by this tick's decision
    int tornado_x = -1, tornado_y = -1;          // tornado cast by this tick's decision
    int steer_dir = -1;                          // steering of the own tornado decided this tick
    int rain_x = -1, rain_y = -1;                // rain cast by this tick's decision
    int chain_target = -1;                       // chain lightning cast by this tick's decision
    int intent = -1;  // move direction for the current decision window
    // kill credit
    int last_enemy = -1, last_enemy_tick = INT_MIN / 2;
    int died_tick = -1;
    // stats
    int dealt = 0, taken = 0, self_dmg = 0, team_dmg = 0, kills = 0;
    // presentation
    int from_x = 0, from_y = 0, move_start = -1000, move_len = 0;
    int face = 2;
    std::string act = "idle";
    int act_el = -1;
    int flame_tick = -1000, flame_first = -1000, flame_dir = -1, flame_len = 0;  // flame emitted (presentation)

    int find_slot(int el) const {
        for (int i = 0; i < nslots; ++i)
            if (slot_el[i] == el) return i;
        return -1;
    }
    int energy(int el) const {
        int i = find_slot(el);
        return i < 0 ? 0 : slot_en[i];
    }
    void spend(int el, int amount) {
        int i = find_slot(el);
        if (i >= 0) slot_en[i] = std::max(0, slot_en[i] - amount);
    }
    // Move slot i to the end of the list (most recently drawn).
    void touch_slot(int i) {
        int el = slot_el[i], en = slot_en[i];
        for (int j = i; j + 1 < nslots; ++j) {
            slot_el[j] = slot_el[j + 1];
            slot_en[j] = slot_en[j + 1];
        }
        slot_el[nslots - 1] = el;
        slot_en[nslots - 1] = en;
    }
    // Drop slots with no energy left, except the one a draw is filling.
    void prune_slots() {
        int k = 0;
        for (int i = 0; i < nslots; ++i) {
            if (slot_en[i] <= 0 && slot_el[i] != chan_el) continue;
            slot_el[k] = slot_el[i];
            slot_en[k] = slot_en[i];
            ++k;
        }
        nslots = k;
    }
    void clear_channels() {
        chan_el = -1;
        charging = false;
        charge = 0;
        spray_left = 0;
        spray_dir = -1;
    }
};

struct Shot {
    int id = 0, el = FIRE, owner = 0;
    int skill = SK_FIREBALL;
    int x0 = 0, y0 = 0, x = 0, y = 0;
    int t0 = 0, t1 = 0;  // cast tick, landing (or striking) tick; for a spear the tick it reaches its target
    // spear: cells flown so far along its line, cells per tick, damage
    int pos = 0, speed = 0, dmg = 0;

    // Cell k (1..n) of a spear's line from (x0, y0) to (x, y), n = Chebyshev distance.
    int len() const { return cheb(x0, y0, x, y); }
    std::pair<int, int> at(int k) const {
        int n = len(), dx = x - x0, dy = y - y0;
        if (n == 0 || k <= 0) return {x0, y0};
        if (k > n) k = n;
        return {x0 + rdiv(k * dx, n), y0 + rdiv(k * dy, n)};
    }
};

// A tornado: spins in place until its owner steers it, then walks one cell every move_ticks; it takes up fire or
// water from the cells it crosses and throws players aside.
enum TornadoKind : int { TK_PLAIN = 0, TK_FIRE = 1, TK_WATER = 2, TK_STORM = 3 };
inline const char* tornado_kind_name(int k) {
    return k == TK_FIRE ? "fire" : k == TK_WATER ? "water" : k == TK_STORM ? "storm" : "plain";
}
inline int tornado_kind_from(const std::string& s) {
    return s == "fire" ? TK_FIRE : s == "water" ? TK_WATER : s == "storm" ? TK_STORM : TK_PLAIN;
}

struct Tornado {
    int id = 0, owner = 0, x = 0, y = 0;
    int kind = TK_PLAIN;
    int t0 = 0, end = 0, next_move = 0;  // spawn tick, tick it is gone, tick of its next step
    int heading = -1;                     // where it walks, set by its owner's steer; -1: spinning in place
    int dir = 0;                          // direction of its last step (presentation)
    int px = 0, py = 0;                   // cell before its last step (presentation)
};

// A rain cloud: rains on the cells within radius of its cell every tick until it ends.
struct Rain {
    int id = 0, owner = 0, x = 0, y = 0, t0 = 0, end = 0;
};

// The air a gust leaves around its caster for the rest of that decision window: it stops flames and jets that would
// enter it and blows away balls and spears inside it, each only when the gust's power is at least what that attack
// cost (a fireball's or waterball's cost, a spear's charge, a jet's cost, two ticks of flame).
struct Barrier {
    int owner = 0, x = 0, y = 0, r = 0, power = 0, end = 0;
};

struct Hit {
    int victim, attacker, amount, cause, stun;
};

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

class Engine {
public:
    Rules R;
    int tick = 0;
    int w = 0, h = 0;
    std::vector<Cell> cells;
    std::vector<Player> players;
    std::vector<Shot> shots;
    int next_shot_id = 0;
    std::vector<Tornado> tornadoes;
    int next_tornado_id = 0;
    std::vector<Rain> rains;
    int next_rain_id = 0;
    std::vector<Barrier> barriers;  // gust air, lasts within one decision window (never in an observation)
    int ring_layer = 0;
    bool orb_here = false;         // an orb lies on the middle cell
    int orb_next = 0;              // the tick the next one appears, while there is none
    std::vector<int> team_out;     // tick the team was knocked out, -1 while alive
    std::vector<int> elim_order;   // teams in the order they went out
    bool finished = false;
    std::string end_reason;
    uint64_t seed = 0;
    std::vector<int> dmg_to;       // dmg_to[victim * n + attacker]: damage over the match
    std::vector<Value> events;     // events of the current turn (cleared by turn())

    // ---- set-up -------------------------------------------------------------------------------------------

    void init(const Rules& rules, uint64_t match_seed) {
        R = rules;
        seed = match_seed;
        tick = 0;
        w = R.w;
        h = R.h;
        cells.assign(static_cast<size_t>(w * h), Cell{});
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                Cell& c = cells[idx(x, y)];
                c.t = static_cast<uint8_t>(terrain_from(R.rows[y][x]));
                if (c.t == TOWER) c.hp = R.tower_hp;
            }
        shots.clear();
        next_shot_id = 0;
        tornadoes.clear();
        next_tornado_id = 0;
        rains.clear();
        next_rain_id = 0;
        barriers.clear();
        ring_layer = 0;
        orb_here = false;
        orb_next = R.orb_first;
        finished = false;
        end_reason.clear();
        events.clear();
        team_out.assign(static_cast<size_t>(R.team_count), -1);
        elim_order.clear();
        const int n = R.seat_count();
        dmg_to.assign(static_cast<size_t>(n * n), 0);
        players.assign(static_cast<size_t>(n), Player{});
        std::vector<char> taken(cells.size(), 0);
        const int anchors = static_cast<int>(R.anchors.size());
        const std::vector<int> opening = R.opening(match_seed);
        for (int t = 0; t < R.team_count; ++t) {
            auto a = R.anchors[static_cast<size_t>(t * anchors / R.team_count)];
            std::vector<int> spots = spawn_cells(a.first, a.second, R.team_size, taken);
            if (static_cast<int>(spots.size()) < R.team_size) throw std::runtime_error("map: not enough spawn cells");
            for (int s = 0; s < R.team_size; ++s) {
                Player& p = players[static_cast<size_t>(t * R.team_size + s)];
                p.seat = t * R.team_size + s;
                p.team = t;
                p.slot = s;
                p.x = spots[static_cast<size_t>(s)] % w;
                p.y = spots[static_cast<size_t>(s)] / w;
                p.from_x = p.x;
                p.from_y = p.y;
                p.hp = R.hp;
                p.nslots = static_cast<int>(opening.size());
                for (int i = 0; i < p.nslots; ++i) {
                    p.slot_el[i] = R.start_el[opening[static_cast<size_t>(i)]];
                    p.slot_en[i] = R.start_en[opening[static_cast<size_t>(i)]];
                }
                p.face = face_towards(p.x, p.y, w / 2, h / 2);
                taken[static_cast<size_t>(spots[static_cast<size_t>(s)])] = 1;
            }
        }
        Value ev = event("score");
        ej::set(ev, "kills", ej::int_array(team_kills()));
        ej::set(ev, "alive", ej::int_array(team_alive()));
        events.push_back(ev);
    }

    // ---- helpers ------------------------------------------------------------------------------------------

    int idx(int x, int y) const { return y * w + x; }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h; }
    const Cell& cell(int x, int y) const { return cells[static_cast<size_t>(idx(x, y))]; }
    Cell& cell(int x, int y) { return cells[static_cast<size_t>(idx(x, y))]; }

    static bool passable_terrain(int t) { return t == FLOOR || t == GRASS || t == LAKE || t == ASH || t == MAGMA || t == RUBBLE; }
    bool passable(int x, int y) const { return inside(x, y) && passable_terrain(cell(x, y).t) && cell(x, y).wall == 0; }
    bool is_water(const Cell& c) const { return (c.t == LAKE || c.puddle > 0) && c.ice == 0 && c.wall == 0; }
    bool is_water(int x, int y) const { return inside(x, y) && is_water(cell(x, y)); }
    bool burning(const Cell& c) const { return c.t == MAGMA || c.burn > 0; }
    bool flammable(const Cell& c) const {
        return (c.t == GRASS || c.t == WOOD || c.t == TOWER) && c.burn == 0 && c.puddle == 0 && c.ice == 0 && c.wall == 0;
    }
    // Ground that can carry frost, a puddle or an ice wall: floor, grass, ash, rubble (and lake for frost).
    static bool icy_ground(int t) { return t == FLOOR || t == GRASS || t == ASH || t == RUBBLE; }
    // What a gust blowing fire along a lane can light: anything flammable, or dry bare ground.
    bool wind_can_light(const Cell& c) const {
        if (flammable(c)) return true;
        return (c.t == FLOOR || c.t == ASH || c.t == RUBBLE) && c.burn == 0 && c.puddle == 0 && c.ice == 0 && c.wall == 0;
    }

    // Ring layer of a cell: 0 on the border, 1 inside that, ...
    int layer_of(int x, int y) const { return std::min(std::min(x, y), std::min(w - 1 - x, h - 1 - y)); }
    int last_ring_layer() const { return (std::min(w, h) - 1) / 2 - 1; }
    int ring_tick(int layer) const { return R.ring_start + layer * R.ring_every; }

    bool source_near(int el, int x, int y) const {
        for (int dy = -R.draw_reach; dy <= R.draw_reach; ++dy)
            for (int dx = -R.draw_reach; dx <= R.draw_reach; ++dx) {
                int cx = x + dx, cy = y + dy;
                if (!inside(cx, cy)) continue;
                const Cell& c = cell(cx, cy);
                if (el == FIRE && (c.t == BRAZIER || burning(c))) return true;
                if (el == WATER && is_water(c)) return true;
                if (el == BOLT && c.t == PYLON) return true;
                if (el == ICE && (c.t == CRYSTAL || c.ice > 0 || c.wall > 0)) return true;
                if (el == WIND && c.t == VENT) return true;
            }
        return false;
    }

    bool brazier_near(int x, int y) const {
        for (int dy = -R.dry_reach; dy <= R.dry_reach; ++dy)
            for (int dx = -R.dry_reach; dx <= R.dry_reach; ++dx)
                if (inside(x + dx, y + dy) && cell(x + dx, y + dy).t == BRAZIER) return true;
        return false;
    }

    int player_at(int x, int y) const {
        for (const Player& p : players)
            if (p.alive && p.x == x && p.y == y) return p.seat;
        return -1;
    }

    // Seeded tie order: a smaller value wins. Depends only on the match seed, the tick and the seat.
    uint64_t lottery(int t, int seat) const {
        return splitmix64(seed ^ splitmix64(static_cast<uint64_t>(t) * 1000003ull + static_cast<uint64_t>(seat)));
    }

    static int face_towards(int x, int y, int tx, int ty) {
        int dx = tx - x, dy = ty - y;
        if (std::abs(dx) >= std::abs(dy)) return dx >= 0 ? 1 : 3;
        return dy >= 0 ? 2 : 0;
    }

    std::vector<int> team_kills() const {
        std::vector<int> k(static_cast<size_t>(R.team_count), 0);
        for (const Player& p : players) k[static_cast<size_t>(p.team)] += p.kills;
        return k;
    }

    std::vector<int> team_alive() const {
        std::vector<int> a(static_cast<size_t>(R.team_count), 0);
        for (const Player& p : players)
            if (p.alive) a[static_cast<size_t>(p.team)] += 1;
        return a;
    }

    Value event(const std::string& type) const {
        Value e = ej::obj();
        ej::set(e, "tick", ej::num(tick));
        ej::set(e, "type", ej::str(type));
        return e;
    }

    // ---- the turn -----------------------------------------------------------------------------------------

    // Apply one decision for every seat and run decision_ticks ticks (fewer if the match ends).
    // Returns the effective action of every seat.
    std::vector<Value> turn(const std::vector<Value>& actions) {
        events.clear();
        std::vector<Value> eff;
        for (int k = 0; k < R.decision_ticks && !finished; ++k) {
            if (k == 0) tick_once(&actions, &eff);
            else tick_once(nullptr, nullptr);
        }
        if (eff.empty()) eff.assign(players.size(), ej::obj());
        return eff;
    }

    void tick_once(const std::vector<Value>* actions, std::vector<Value>* eff) {
        const int now = tick;
        std::vector<Hit> hits;
        std::vector<char> fresh(cells.size(), 0);

        // 0. timers
        for (Player& p : players) {
            if (!p.alive) continue;
            p.cd = std::max(0, p.cd - 1);
            p.move_cd = std::max(0, p.move_cd - 1);
            p.stun = std::max(0, p.stun - 1);
            p.root = std::max(0, p.root - 1);
            p.wet = std::max(0, p.wet - 1);
            p.burning = std::max(0, p.burning - 1);
            if (p.burning == 0) p.burn_owner = -1;
            p.pit_safe = std::max(0, p.pit_safe - 1);
        }

        // 1. decisions
        if (actions) {
            eff->assign(players.size(), ej::obj());
            for (Player& p : players) {
                Value a = static_cast<size_t>(p.seat) < actions->size() ? (*actions)[static_cast<size_t>(p.seat)] : ej::obj();
                (*eff)[static_cast<size_t>(p.seat)] = decide(p, a);
            }
        }

        // 2. movement
        move_phase(now);
        orb_phase(now);

        // 3. channels: draws gain energy from the tick after they started; spear charges grow from the tick they
        //    started (so every decision spent charging adds decision_ticks levels)
        for (Player& p : players) {
            if (!p.alive) continue;
            if (p.chan_el >= 0 && p.chan_start < now) {
                int el = p.chan_el, i = p.find_slot(el);
                if (i < 0 || !source_near(el, p.x, p.y)) {
                    p.chan_el = -1;
                    Value e = event("draw_fail");
                    ej::set(e, "seat", ej::num(p.seat));
                    ej::set(e, "el", ej::str(el_name(el)));
                    events.push_back(e);
                } else {
                    p.slot_en[i] = std::min(R.energy_cap, p.slot_en[i] + R.draw_per_tick);
                    if (p.slot_en[i] >= R.energy_cap) {
                        p.chan_el = -1;
                        Value e = event("draw");
                        ej::set(e, "seat", ej::num(p.seat));
                        ej::set(e, "el", ej::str(el_name(el)));
                        ej::set(e, "energy", ej::num(p.slot_en[i]));
                        events.push_back(e);
                    }
                }
            }
            if (p.charging && p.charge < R.spear_max && p.energy(BOLT) >= R.spear_cost) {
                p.spend(BOLT, R.spear_cost);
                p.charge += 1;
            }
        }

        // 4. direct skills: shields, gusts, jets, freezes, chain lightning, flames, spears in flight, tornadoes, rain
        shield_phase(now);
        gust_phase(now, hits, fresh);
        jet_phase(now, hits);
        freeze_phase(now, hits);
        chain_phase(now, hits);
        flame_phase(now, hits, fresh);
        spear_phase(now, hits);
        tornado_phase(now, hits, fresh);
        rain_phase(now);

        // 5. landing shots: water, then ice balls, then fire, then lightning
        land_shots(now, hits, fresh);

        // 6. fire: burn, then spread; towers at 0 hp collapse
        fire_phase(fresh);
        collapse_phase(now, hits);

        // 7. puddles, ice and visual timers (melting ice leaves a puddle, a frozen lake stays a lake)
        for (Cell& c : cells) {
            if (c.puddle > 0) c.puddle -= 1;
            if (c.ice > 0 && --c.ice == 0 && c.t != LAKE) c.puddle = std::max(c.puddle, R.melt_puddle);
            if (c.wall > 0 && --c.wall == 0) c.puddle = std::max(c.puddle, R.melt_puddle);
            if (c.steam > 0) c.steam -= 1;
            if (c.zap > 0) c.zap -= 1;
        }

        // 8. ring
        if (now >= R.ring_start && (now - R.ring_start) % R.ring_every == 0 && ring_layer <= last_ring_layer()) {
            int converted = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (layer_of(x, y) != ring_layer) continue;
                    Cell& c = cell(x, y);
                    if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT) continue;
                    if (c.puddle > 0 || c.t == LAKE || c.ice > 0 || c.wall > 0) c.steam = R.steam_ticks;
                    c.t = MAGMA;
                    c.ice = 0;
                    c.wall = 0;
                    c.hp = 0;
                    c.burn = 0;
                    c.age = 0;
                    c.owner = -1;
                    c.puddle = 0;
                    ++converted;
                }
            Value e = event("ring");
            ej::set(e, "layer", ej::num(ring_layer));
            ej::set(e, "cells", ej::num(converted));
            events.push_back(e);
            ring_layer += 1;
        }

        // 9. statuses from the ground, burning players, standing in fire or magma
        for (Player& p : players) {
            if (!p.alive) continue;
            const Cell& c = cell(p.x, p.y);
            if (is_water(c)) wet_player(p);                  // water wets (and puts out a burning player)
            else if (c.t == MAGMA || c.burn > 0) p.wet = 0;  // fire dries
            if (brazier_near(p.x, p.y)) p.wet = 0;           // so does standing next to a brazier, without harm
            if (p.burning > 0) {
                hits.push_back({p.seat, p.burn_owner, R.burning_dpt, C_BURNING, 0});
                if (flammable(cell(p.x, p.y))) ignite(p.x, p.y, p.burn_owner, fresh);  // a burning player lights grass
            }
            const Cell& now_c = cell(p.x, p.y);
            if (now_c.t == MAGMA) hits.push_back({p.seat, -1, R.ring_dpt, C_MAGMA, 0});
            else if (now_c.burn > 0) hits.push_back({p.seat, now_c.owner, R.fire_dpt, C_FIRE, 0});
        }

        // 10. damage, deaths, teams out
        apply_hits(now, hits);

        // 11. empty slots, end
        for (Player& p : players) p.prune_slots();
        int teams_left = 0;
        for (int t = 0; t < R.team_count; ++t)
            if (team_out[static_cast<size_t>(t)] < 0) ++teams_left;
        tick = now + 1;
        if (teams_left <= 1) finish(teams_left == 1 ? "last_team" : "all_out");
        else if (tick >= R.max_ticks) finish("time");
    }

    int orb_x() const { return w / 2; }
    int orb_y() const { return h / 2; }

    // Whoever stands on the middle cell takes the orb: health, also beyond the starting hp, and every held element full.
    void orb_phase(int now) {
        if (!orb_here && now >= orb_next) {
            orb_here = true;
            Value e = event("orb");
            ej::set(e, "x", ej::num(orb_x()));
            ej::set(e, "y", ej::num(orb_y()));
            events.push_back(e);
        }
        const int seat = orb_here ? player_at(orb_x(), orb_y()) : -1;
        if (seat < 0) return;
        Player& p = players[static_cast<size_t>(seat)];
        const int before = p.hp;
        p.hp = std::max(p.hp, std::min(R.orb_max_hp, p.hp + R.orb_hp));
        for (int i = 0; i < p.nslots; ++i) p.slot_en[i] = R.energy_cap;
        orb_here = false;
        orb_next = now + R.orb_every;
        Value e = event("orb_take");
        ej::set(e, "seat", ej::num(seat));
        ej::set(e, "x", ej::num(orb_x()));
        ej::set(e, "y", ej::num(orb_y()));
        ej::set(e, "hp", ej::num(p.hp - before));
        events.push_back(e);
    }

    // What an empty action means: a draw or a spear charge in progress goes on.
    static const char* ongoing(const Player& p) { return p.chan_el >= 0 ? "draw" : p.charging ? "charge" : "idle"; }

    // Validate a decision and start it. Returns the effective action as JSON. A rejected action counts as the
    // empty action (channels go on) and carries the reason in "rejected".
    Value decide(Player& p, const Value& a) {
        Value out = ej::obj();
        p.intent = -1;
        p.jet_dir = -1;
        p.shield_dir = -1;
        p.freeze_power = 0;
        p.gust_power = 0;
        p.tornado_x = -1;
        p.steer_dir = -1;
        p.rain_x = -1;
        p.chain_target = -1;
        p.spray_left = 0;
        if (!p.alive) {
            p.act = "dead";
            return out;
        }
        if (p.stun > 0) {
            p.clear_channels();
            p.act = "stunned";
            if (a.is_object() && !a.obj_val.empty()) ej::set(out, "rejected", ej::str("stunned"));
            return out;
        }
        std::string why;
        if (!a.is_object()) why = "not_an_object";
        else if (const Value* cv = a.find("cast")) why = decide_cast(p, a, *cv, out);
        else if (const Value* gv = a.find("charge")) {
            int k = gv->is_string() ? skill_from(gv->str_val) : -1;
            if (k != SK_SPEAR) why = "bad_skill";
            else if (!p.charging && p.energy(BOLT) < R.spear_cost) why = "no_energy";
            else {
                p.chan_el = -1;
                if (!p.charging) {
                    p.charging = true;
                    p.charge = 0;
                    p.charge_start = tick;
                }
                p.act = "charge";
                p.act_el = BOLT;
                ej::set(out, "charge", ej::str("spear"));
            }
        } else if (const Value* dv = a.find("draw")) {
            int el = dv->is_string() ? el_from(dv->str_val) : -1;
            if (el < 0) why = "bad_element";
            else if (p.energy(el) >= R.energy_cap) why = "full";
            else if (!source_near(el, p.x, p.y)) why = "no_source";
            else {
                p.charging = false;
                p.charge = 0;
                if (p.chan_el != el) start_draw(p, el);
                p.act = "draw";
                p.act_el = el;
                ej::set(out, "draw", ej::str(el_name(el)));
            }
        } else if (const Value* mv = a.find("move")) {
            int d = mv->is_string() ? dir_from(mv->str_val) : -1;
            if (d < 0) why = "bad_direction";
            else {
                p.chan_el = -1;
                p.charging = false;
                p.charge = 0;
                p.intent = d;
                p.act = "move";
                ej::set(out, "move", ej::str(dir_name(d)));
            }
        } else {
            p.act = ongoing(p);
        }
        if (!why.empty()) {
            ej::set(out, "rejected", ej::str(why));
            p.act = ongoing(p);
        }
        return out;
    }

    // Start drawing el: an element already held moves to the end of the slot list; a new one takes a free slot,
    // or replaces the last slot (the most recently drawn element) when every slot is taken.
    void start_draw(Player& p, int el) {
        int i = p.find_slot(el);
        if (i >= 0) {
            p.touch_slot(i);
        } else if (p.nslots < R.slot_cap) {
            p.slot_el[p.nslots] = el;
            p.slot_en[p.nslots] = 0;
            p.nslots += 1;
        } else {
            int lost = p.slot_el[p.nslots - 1];
            p.slot_el[p.nslots - 1] = el;
            p.slot_en[p.nslots - 1] = 0;
            Value e = event("swap");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "el", ej::str(el_name(el)));
            ej::set(e, "lost", ej::str(el_name(lost)));
            events.push_back(e);
        }
        p.chan_el = el;
        p.chan_start = tick;
    }

    std::string decide_cast(Player& p, const Value& a, const Value& cv, Value& out) {
        int k = cv.is_string() ? skill_from(cv.str_val) : -1;
        if (k < 0 || k == SK_ICEBALL) return "bad_skill";
        const int el = skill_el(k);
        if (k == SK_GUST || k == SK_STEER) {
            const Value* dv = a.find("dir");
            int d = dv && dv->is_string() ? dir_from(dv->str_val) : -1;
            if (k == SK_STEER && d < 0) return "bad_direction";
            int power = R.steer_cost;
            if (k == SK_GUST) {
                const Value* pv = a.find("power");
                if (!pv || !pv->is_number() || pv->num_val != static_cast<double>(static_cast<int64_t>(pv->num_val)) ||
                    pv->num_val < 1 || pv->num_val > R.gust_max)
                    return "bad_power";
                power = static_cast<int>(pv->num_val);
            } else if (!has_tornado(p.seat)) {
                return "no_tornado";
            }
            if (k == SK_GUST && p.cd > 0) return "cooldown";  // steering ignores the cooldown and sets none
            if (p.energy(WIND) < power) return "no_energy";
            p.spend(WIND, power);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.act_el = WIND;
            ej::set(out, "cast", ej::str(skill_name(k)));
            if (k == SK_GUST) {
                p.gust_power = power;
                p.cd = R.cast_cooldown;
                p.act = "gust";
                ej::set(out, "power", ej::num(power));
            } else {
                ej::set(out, "dir", ej::str(dir_name(d)));
                p.steer_dir = d;
                p.act = "steer";
            }
            return "";
        }
        if (k == SK_CHAIN) {
            const Value* tv = a.find("target");
            if (!tv || !tv->is_number() || tv->num_val != static_cast<double>(static_cast<int64_t>(tv->num_val)))
                return "bad_target";
            const int64_t ts = static_cast<int64_t>(tv->num_val);
            if (ts < 0 || ts >= static_cast<int64_t>(players.size())) return "bad_target";
            const Player& q = players[static_cast<size_t>(ts)];
            if (!q.alive || q.team == p.team) return "bad_target";
            if (cheb(p.x, p.y, q.x, q.y) > R.chain_range) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            if (p.energy(BOLT) < R.chain_cost) return "no_energy";
            p.spend(BOLT, R.chain_cost);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.chain_target = static_cast<int>(ts);
            p.cd = R.cast_cooldown;
            p.face = face_towards(p.x, p.y, q.x, q.y);
            p.act = "chain";
            p.act_el = BOLT;
            ej::set(out, "cast", ej::str("chain"));
            ej::set(out, "target", ej::num(static_cast<int>(ts)));
            return "";
        }
        if (k == SK_RAIN) {
            if (!a.find("x") || !a.find("y") || !a.find("x")->is_number() || !a.find("y")->is_number()) return "bad_target";
            const int tx = static_cast<int>(a.get_int("x", -1)), ty = static_cast<int>(a.get_int("y", -1));
            if (!inside(tx, ty)) return "out_of_map";
            if (cheb(p.x, p.y, tx, ty) > R.rain_range) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            if (p.energy(WATER) < R.rain_cost) return "no_energy";
            p.spend(WATER, R.rain_cost);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.rain_x = tx;
            p.rain_y = ty;
            p.cd = R.cast_cooldown;
            if (tx != p.x || ty != p.y) p.face = face_towards(p.x, p.y, tx, ty);
            p.act = "rain";
            p.act_el = WATER;
            ej::set(out, "cast", ej::str("rain"));
            ej::set(out, "x", ej::num(tx));
            ej::set(out, "y", ej::num(ty));
            return "";
        }
        if (k == SK_TORNADO) {
            if (!a.find("x") || !a.find("y") || !a.find("x")->is_number() || !a.find("y")->is_number()) return "bad_target";
            const int tx = static_cast<int>(a.get_int("x", -1)), ty = static_cast<int>(a.get_int("y", -1));
            if (!inside(tx, ty)) return "out_of_map";
            if (!passable(tx, ty)) return "bad_target";
            if (cheb(p.x, p.y, tx, ty) > R.range[WIND]) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            if (p.energy(WIND) < R.cost[WIND]) return "no_energy";
            p.spend(WIND, R.cost[WIND]);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.tornado_x = tx;
            p.tornado_y = ty;
            p.cd = R.cast_cooldown;
            if (tx != p.x || ty != p.y) p.face = face_towards(p.x, p.y, tx, ty);
            p.act = "tornado";
            p.act_el = WIND;
            ej::set(out, "cast", ej::str("tornado"));
            ej::set(out, "x", ej::num(tx));
            ej::set(out, "y", ej::num(ty));
            return "";
        }
        if (k == SK_SHIELD) {
            const Value* dv = a.find("dir");
            int d = dv && dv->is_string() ? dir_from(dv->str_val) : -1;
            if (d < 0) return "bad_direction";
            if (p.cd > 0) return "cooldown";
            if (p.energy(ICE) < R.cost[ICE]) return "no_energy";
            if (shield_cells(p.x, p.y, d).empty()) return "no_room";
            p.spend(ICE, R.cost[ICE]);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.shield_dir = d;
            p.cd = R.cast_cooldown;
            p.face = d;
            p.act = "shield";
            p.act_el = ICE;
            ej::set(out, "cast", ej::str("shield"));
            ej::set(out, "dir", ej::str(dir_name(d)));
            return "";
        }
        if (k == SK_FREEZE) {
            if (!a.find("x") || !a.find("y") || !a.find("x")->is_number() || !a.find("y")->is_number()) return "bad_target";
            const Value* pv = a.find("power");
            if (!pv || !pv->is_number() || pv->num_val != static_cast<double>(static_cast<int64_t>(pv->num_val)) || pv->num_val < 1)
                return "bad_power";
            const int tx = static_cast<int>(a.get_int("x", -1)), ty = static_cast<int>(a.get_int("y", -1));
            if (!inside(tx, ty)) return "out_of_map";
            if (cheb(p.x, p.y, tx, ty) > R.range[ICE]) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            const int power = pv->num_val > 1e6 ? 1000000 : static_cast<int>(pv->num_val);
            if (p.energy(ICE) < power) return "no_energy";
            p.spend(ICE, power);
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.freeze_x = tx;
            p.freeze_y = ty;
            p.freeze_power = power;
            p.cd = R.cast_cooldown;
            if (tx != p.x || ty != p.y) p.face = face_towards(p.x, p.y, tx, ty);
            p.act = "freeze";
            p.act_el = ICE;
            ej::set(out, "cast", ej::str("freeze"));
            ej::set(out, "x", ej::num(tx));
            ej::set(out, "y", ej::num(ty));
            ej::set(out, "power", ej::num(power));
            return "";
        }
        if (k == SK_FLAME || k == SK_JET) {
            const Value* dv = a.find("dir");
            int d = dv && dv->is_string() ? dir_from(dv->str_val) : -1;
            if (d < 0) return "bad_direction";
            if (p.cd > 0) return "cooldown";
            if (p.energy(el) < (k == SK_FLAME ? R.flame_cost : R.jet_cost)) return "no_energy";
            const int charged = k == SK_JET && p.charging && p.charge >= R.spear_min ? p.charge : 0;
            p.chan_el = -1;
            p.charging = false;
            p.charge = 0;
            p.face = d;
            p.act_el = el;
            ej::set(out, "cast", ej::str(skill_name(k)));
            ej::set(out, "dir", ej::str(dir_name(d)));
            if (k == SK_FLAME) {
                p.spray_dir = d;
                p.spray_left = R.decision_ticks;
                p.cd = R.flame_cooldown;
                p.act = "flame";
            } else {
                p.spend(WATER, R.jet_cost);
                p.jet_dir = d;
                p.jet_charge = charged;  // a spear being charged goes into the jet: a surge, with a spear's cooldown
                if (charged) ej::set(out, "charge", ej::num(charged));
                p.cd = charged ? R.cast_cooldown : R.jet_cooldown;
                p.act = "jet";
            }
            return "";
        }
        if (!a.find("x") || !a.find("y") || !a.find("x")->is_number() || !a.find("y")->is_number()) return "bad_target";
        const int tx = static_cast<int>(a.get_int("x", -1)), ty = static_cast<int>(a.get_int("y", -1));
        if (!inside(tx, ty)) return "out_of_map";
        Shot s;
        const int spear_charge = p.charge;
        if (k == SK_SPEAR) {
            if (!p.charging || p.charge < R.spear_min) return "not_charged";
            if (tx == p.x && ty == p.y) return "bad_target";
            if (cheb(p.x, p.y, tx, ty) > R.spear_range(p.charge)) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            s.speed = R.spear_speed(p.charge);
            s.dmg = R.spear_damage(p.charge);
            s.t1 = tick + (cheb(p.x, p.y, tx, ty) + s.speed - 1) / s.speed;
            ej::set(out, "charge", ej::num(spear_charge));
            p.charging = false;
            p.charge = 0;
        } else {
            if (cheb(p.x, p.y, tx, ty) > R.range[el]) return "out_of_range";
            if (p.cd > 0) return "cooldown";
            if (p.energy(el) < R.cost[el]) return "no_energy";
            p.spend(el, R.cost[el]);
            if (el == BOLT) s.t1 = tick + R.bolt_delay;
            else s.t1 = tick + std::max(1, (cheb(p.x, p.y, tx, ty) + R.speed[el] - 1) / R.speed[el]);
            p.charging = false;
            p.charge = 0;
        }
        p.chan_el = -1;
        p.cd = R.cast_cooldown;
        s.id = next_shot_id++;
        s.el = el;
        s.skill = k;
        s.owner = p.seat;
        s.x0 = p.x;
        s.y0 = p.y;
        s.x = tx;
        s.y = ty;
        s.t0 = tick;
        shots.push_back(s);
        if (tx != p.x || ty != p.y) p.face = face_towards(p.x, p.y, tx, ty);
        p.act = "cast";
        p.act_el = el;
        ej::set(out, "cast", ej::str(skill_name(k)));
        ej::set(out, "x", ej::num(tx));
        ej::set(out, "y", ej::num(ty));
        Value e = event("cast");
        ej::set(e, "seat", ej::num(p.seat));
        ej::set(e, "id", ej::num(s.id));
        ej::set(e, "x0", ej::num(s.x0));
        ej::set(e, "y0", ej::num(s.y0));
        ej::set(e, "skill", ej::str(skill_name(k)));
        ej::set(e, "el", ej::str(el_name(el)));
        ej::set(e, "x", ej::num(tx));
        ej::set(e, "y", ej::num(ty));
        ej::set(e, "land", ej::num(s.t1));
        if (k == SK_SPEAR) {
            ej::set(e, "charge", ej::num(spear_charge));
            ej::set(e, "speed", ej::num(s.speed));
            ej::set(e, "damage", ej::num(s.dmg));
        }
        events.push_back(e);
        return "";
    }

    // Terrain a jet, flame or spear cannot pass (wood walls stop them too; a flame lights the wood it stops at).
    bool stops_beam(int x, int y) const {
        if (!inside(x, y)) return true;
        int t = cell(x, y).t;
        return t == WALL || t == WOOD || t == BRAZIER || t == PYLON || t == CRYSTAL || t == VENT || t == TOWER ||
               cell(x, y).wall > 0;
    }

    // Players in seed-lottery order for this tick (simultaneous skills of one kind resolve one after another).
    std::vector<int> lottery_order(int now) const {
        std::vector<int> order;
        for (const Player& p : players) order.push_back(p.seat);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            uint64_t la = lottery(now, a), lb = lottery(now, b);
            return la != lb ? la < lb : a < b;
        });
        return order;
    }

    // Statuses. Water on a burning player only puts the fire out; fire on a wet player only dries them.
    void wet_player(Player& v) {
        if (!v.alive) return;
        if (v.burning > 0) {
            v.burning = 0;
            v.burn_owner = -1;
            return;
        }
        v.wet = std::max(v.wet, R.wet_ticks);
    }
    void ignite_player(Player& v, int owner) {
        if (!v.alive) return;
        if (v.wet > 0) {
            v.wet = 0;
            return;
        }
        v.burning = std::max(v.burning, R.burning_ticks);
        v.burn_owner = owner;
    }

    // The cells an ice shield raised from (x, y) towards d would take now: the cell in front and its two side
    // neighbours, each only on empty floor, grass or ash.
    std::vector<int> shield_cells(int x, int y, int d) const {
        std::vector<int> out;
        const int fx = x + DX[d], fy = y + DY[d];
        const int side = (d + 1) % 4;
        for (int k = -1; k <= 1; ++k) {
            int cx = fx + DX[side] * k, cy = fy + DY[side] * k;
            if (!inside(cx, cy)) continue;
            const Cell& c = cell(cx, cy);
            if (!icy_ground(c.t) || c.wall > 0 || player_at(cx, cy) >= 0) continue;
            out.push_back(idx(cx, cy));
        }
        return out;
    }

    void shield_phase(int now) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.shield_dir >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.shield_dir < 0) continue;
            const int d = p.shield_dir;
            p.shield_dir = -1;
            Value list = ej::arr();
            for (int i : shield_cells(p.x, p.y, d)) {
                Cell& c = cells[static_cast<size_t>(i)];
                if (c.burn > 0) c.steam = R.steam_ticks;
                c.burn = 0;
                c.age = 0;
                c.owner = -1;
                c.puddle = 0;
                c.ice = 0;
                c.wall = R.wall_ticks;
                ej::push(list, ej::int_array({i % w, i / w}));
            }
            Value e = event("shield");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "dir", ej::str(dir_name(d)));
            ej::set(e, "cells", list);
            events.push_back(e);
        }
    }

    // Turn one cell to ice: frost on dry ground, a frozen surface on water. Fire on it goes out; a player on it
    // takes freeze damage and is frozen in place. Returns false for cells that cannot freeze.
    bool freeze_cell(int x, int y, int owner, std::vector<Hit>& hits, Value& victims) {
        Cell& c = cell(x, y);
        if (c.t == MAGMA) {
            c.steam = R.steam_ticks;
            return false;
        }
        if (c.wall > 0 || !(icy_ground(c.t) || c.t == LAKE)) return false;
        if (c.burn > 0) {
            c.burn = 0;
            c.age = 0;
            c.owner = -1;
            c.steam = R.steam_ticks;
        }
        c.puddle = 0;
        c.ice = R.frozen_ticks;
        for (Player& q : players)
            if (q.alive && q.x == x && q.y == y) {
                hits.push_back({q.seat, owner, R.freeze_damage, C_FREEZE, 0});
                q.root = std::max(q.root, R.root_ticks);
                q.intent = -1;
                ej::push(victims, ej::num(q.seat));
            }
        return true;
    }

    // Wet players within `r` of (x, y) are frozen in place even where the ground cannot freeze (once per player).
    void root_wet_near(int x, int y, int r, int owner, std::vector<Hit>& hits, Value& victims) {
        for (Player& q : players) {
            if (!q.alive || q.wet <= 0 || cheb(q.x, q.y, x, y) > r) continue;
            bool listed = false;
            for (const Value& v : victims.arr_val) listed = listed || static_cast<int>(v.num_val) == q.seat;
            if (listed) continue;
            hits.push_back({q.seat, owner, R.freeze_damage, C_FREEZE, 0});
            q.root = std::max(q.root, R.root_ticks);
            q.intent = -1;
            ej::push(victims, ej::num(q.seat));
        }
    }

    // Where a ball in flight is at tick `now`: cell min(n, (now - t0) * speed) of its line.
    std::pair<int, int> ball_at(const Shot& s, int now) const { return s.at((now - s.t0) * std::max(1, R.speed[s.el])); }

    // Freezes: water balls in flight next to the target become ice balls (now the freezer's); then water connected
    // to the target freezes breadth-first, up to power * cells_per_energy cells, or just the target cell if it is
    // dry ground.
    void freeze_phase(int now, std::vector<Hit>& hits) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.freeze_power > 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.freeze_power <= 0) continue;
            const int tx = p.freeze_x, ty = p.freeze_y, power = p.freeze_power;
            p.freeze_power = 0;
            Value balls = ej::arr(), ball_cells = ej::arr(), victims = ej::arr();
            for (Shot& s : shots) {
                if (s.skill != SK_WATERBALL) continue;
                auto [bx, by] = ball_at(s, now);
                if (cheb(bx, by, tx, ty) > 1) continue;
                s.skill = SK_ICEBALL;
                s.el = ICE;
                s.owner = p.seat;
                ej::push(balls, ej::num(s.id));
                ej::push(ball_cells, ej::int_array({s.id, bx, by}));  // where each ball was when it froze
            }
            std::vector<int> area;
            if (is_water(tx, ty)) {
                std::vector<int> comp = water_component(tx, ty);
                const size_t cap = static_cast<size_t>(power) * static_cast<size_t>(R.freeze_cells);
                if (comp.size() > cap) comp.resize(cap);
                area = comp;
            } else {
                area.push_back(idx(tx, ty));
            }
            Value list = ej::arr();
            for (int i : area)
                if (freeze_cell(i % w, i / w, p.seat, hits, victims)) ej::push(list, ej::int_array({i % w, i / w}));
            root_wet_near(tx, ty, 1, p.seat, hits, victims);
            Value e = event("freeze");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "x0", ej::num(p.x));
            ej::set(e, "y0", ej::num(p.y));
            ej::set(e, "x", ej::num(tx));
            ej::set(e, "y", ej::num(ty));
            ej::set(e, "power", ej::num(power));
            ej::set(e, "cells", list);
            ej::set(e, "balls", balls);
            ej::set(e, "ballCells", ball_cells);
            ej::set(e, "victims", victims);
            events.push_back(e);
        }
    }

    bool has_tornado(int seat) const {
        for (const Tornado& t : tornadoes)
            if (t.owner == seat) return true;
        return false;
    }

    // Pits: nobody walks into one, but a push (jet, gust, tornado) does drop a player in, unless they climbed out of
    // one less than pit_safe_ticks ago. The fall ends the push: damage credited to the pusher and a stun. The player is
    // back at once on the last cell before the pit, which is where v still stands here (so no pit favours a side).
    bool falls_at(const Player& v, int x, int y) const { return inside(x, y) && cell(x, y).t == PIT && v.pit_safe == 0; }
    void fall_in(Player& v, int px, int py, int by, const char* how, std::vector<Hit>& hits) {
        v.pit_safe = R.pit_safe_ticks;
        hits.push_back({v.seat, by, R.pit_damage, C_FALL, R.pit_stun});
        Value e = event("fall");
        ej::set(e, "seat", ej::num(v.seat));
        ej::set(e, "by", ej::num(by));
        ej::set(e, "how", ej::str(how));
        ej::set(e, "x", ej::num(px));
        ej::set(e, "y", ej::num(py));
        ej::set(e, "to", ej::int_array({v.x, v.y}));
        ej::set(e, "damage", ej::num(R.pit_damage));
        events.push_back(e);
    }

    // Interrupt what a player hit by a push is doing (draw, spear charge, flame, the rest of this window's move).
    static void shove_interrupt(Player& v) {
        v.clear_channels();
        v.intent = -1;
    }

    // Strength a gust needs to stop or blow away a shot: what the shot cost.
    int shot_weight(const Shot& s) const {
        if (s.skill == SK_SPEAR) return s.dmg > 0 ? (s.dmg - R.spear_damage_base) / std::max(1, R.spear_damage_per) : 0;
        if (s.skill == SK_FIREBALL) return R.cost[FIRE];
        if (s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) return R.cost[WATER];
        return 1 << 20;  // strikes come from the sky
    }
    // The strongest active gust air over (x, y), ignoring `except`'s own; 0 when none.
    int air_power(int x, int y, int except = -1) const {
        int best = 0;
        for (const Barrier& b : barriers)
            if (b.owner != except && cheb(x, y, b.x, b.y) <= b.r) best = std::max(best, b.power);
        return best;
    }
    // Balls and spears inside gust air strong enough for them are blown away.
    Value blow_shots(int now) {
        Value blown = ej::arr();
        if (barriers.empty()) return blown;
        std::vector<Shot> keep;
        for (const Shot& s : shots) {
            bool gone = false;
            if (s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) {
                auto [bx, by] = ball_at(s, now);
                gone = air_power(bx, by) >= shot_weight(s);
            } else if (s.skill == SK_SPEAR) {
                auto [bx, by] = s.at(s.pos);
                gone = air_power(bx, by) >= shot_weight(s);
            }
            if (gone) ej::push(blown, ej::num(s.id));
            else keep.push_back(s);
        }
        shots.swap(keep);
        return blown;
    }

    // Gusts: a burst of air around the caster with radius gust_radius(P). Players inside are pushed straight away
    // from the caster, farthest first, r + 1 - d cells from distance d; every cell of the push that is blocked costs
    // impact_per_cell damage. Towers inside take that damage too. Fire inside is blown one cell outwards. The air
    // stays for the rest of the window (see Barrier). Old air from the window before is cleared first.
    void gust_phase(int now, std::vector<Hit>& hits, std::vector<char>& fresh) {
        barriers.erase(std::remove_if(barriers.begin(), barriers.end(), [&](const Barrier& b) { return now >= b.end; }),
                       barriers.end());
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.gust_power > 0);
        if (!any) {
            if (!barriers.empty()) {  // air from this window's gust keeps blowing shots away
                Value blown = blow_shots(now);
                if (!blown.arr_val.empty()) {
                    Value e = event("blown");
                    ej::set(e, "shots", blown);
                    events.push_back(e);
                }
            }
            return;
        }
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.gust_power <= 0) continue;
            const int power = p.gust_power, r = R.gust_radius(power);
            p.gust_power = 0;
            Barrier bar;
            bar.owner = p.seat;
            bar.x = p.x;
            bar.y = p.y;
            bar.r = r;
            bar.power = power;
            bar.end = now + R.decision_ticks;
            barriers.push_back(bar);
            // fire inside is blown one cell outwards (from a snapshot, so it does not run on)
            Value lit_cells = ej::arr();
            std::vector<int> burning_now;
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    int cx = p.x + dx, cy = p.y + dy;
                    if ((dx || dy) && inside(cx, cy) && burning(cell(cx, cy))) burning_now.push_back(idx(cx, cy));
                }
            for (int i : burning_now) {
                int cx = i % w, cy = i / w;
                int sx = cx > p.x ? 1 : cx < p.x ? -1 : 0, sy = cy > p.y ? 1 : cy < p.y ? -1 : 0;
                int nx = cx + sx, ny = cy + sy;
                if (!inside(nx, ny)) continue;
                if (cell(nx, ny).t == TOWER ? flammable(cell(nx, ny)) : wind_can_light(cell(nx, ny)))
                    if (ignite(nx, ny, p.seat, fresh)) ej::push(lit_cells, ej::int_array({nx, ny}));
            }
            // towers inside take the slam
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    int cx = p.x + dx, cy = p.y + dy;
                    if ((dx || dy) && inside(cx, cy) && cell(cx, cy).t == TOWER)
                        damage_tower(cx, cy, (r + 1 - cheb(p.x, p.y, cx, cy)) * R.gust_impact, p.seat, p.x, p.y);
                }
            Value blown = blow_shots(now);
            // push players, farthest first (ties: seat order)
            std::vector<std::pair<int, int>> victims;  // (distance, seat)
            for (const Player& q : players) {
                if (!q.alive || q.seat == p.seat) continue;
                int d = cheb(p.x, p.y, q.x, q.y);
                if (d <= r) victims.push_back({d, q.seat});
            }
            std::stable_sort(victims.begin(), victims.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            Value pushed = ej::arr();
            for (const auto& [d, q] : victims) {
                Player& v = players[static_cast<size_t>(q)];
                const int fx = v.x, fy = v.y, want = r + 1 - d;
                int moved = 0, impact = 0, tx = fx, ty = fy;  // (tx, ty): where the push ended (a pit, if it dropped them in)
                bool fell = false;
                v.wet = 0;  // the air dries everyone in it
                if (v.root == 0) {
                    const int sx = v.x > p.x ? 1 : v.x < p.x ? -1 : 0, sy = v.y > p.y ? 1 : v.y < p.y ? -1 : 0;
                    for (int k = 0; k < want; ++k) {
                        int nx = v.x + sx, ny = v.y + sy;
                        if (falls_at(v, nx, ny)) {
                            fell = true;
                            ++moved;
                            tx = nx;
                            ty = ny;
                            break;
                        }
                        if (!passable(nx, ny) || player_at(nx, ny) >= 0) break;
                        v.x = tx = nx;
                        v.y = ty = ny;
                        ++moved;
                    }
                    impact = fell ? 0 : (want - moved) * R.gust_impact;
                    if (impact > 0) hits.push_back({q, p.seat, impact, C_GUST, 0});
                    if (moved > 0) {
                        v.from_x = fx;
                        v.from_y = fy;
                        v.move_start = now;
                        v.move_len = moved;
                    }
                }
                ej::push(pushed, ej::int_array({q, fx, fy, tx, ty, impact}));
                shove_interrupt(v);
                if (fell) fall_in(v, tx, ty, p.seat, "gust", hits);
                // a gust counts as the last enemy to hurt its victims even without damage (kill credit in magma)
                if (v.team != p.team && v.alive) {
                    v.last_enemy = p.seat;
                    v.last_enemy_tick = now;
                }
            }
            p.wet = 0;
            // tornadoes inside are pushed like players (into magma or a pit: gone); an enemy's gust also takes
            // gust_cut ticks per power off their time
            Value shoved = ej::arr();
            std::vector<std::pair<Tornado, const char*>> gone;
            std::vector<Tornado> stay;
            for (Tornado t : tornadoes) {
                const int d = cheb(p.x, p.y, t.x, t.y);
                if (d > r) {
                    stay.push_back(t);
                    continue;
                }
                const int fx = t.x, fy = t.y;
                const int sx = t.x > p.x ? 1 : t.x < p.x ? -1 : 0, sy = t.y > p.y ? 1 : t.y < p.y ? -1 : 0;
                const char* why = nullptr;
                for (int k = 0; k < r + 1 - d && (sx || sy) && !why; ++k) {
                    const int nx = t.x + sx, ny = t.y + sy;
                    if (!inside(nx, ny)) break;
                    if (cell(nx, ny).t == PIT) why = "pit";
                    else if (cell(nx, ny).t == MAGMA) why = "magma";
                    else if (!passable(nx, ny)) break;
                    t.x = t.px = nx;
                    t.y = t.py = ny;
                }
                int cut = 0;
                if (players[static_cast<size_t>(t.owner)].team != p.team) {
                    cut = power * R.gust_cut;
                    t.end -= cut;
                    if (!why && t.end <= now) why = "blown";
                }
                ej::push(shoved, ej::int_array({t.id, fx, fy, t.x, t.y, cut}));
                if (why) gone.push_back({t, why});
                else stay.push_back(t);
            }
            tornadoes.swap(stay);
            Value e = event("gust");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "x0", ej::num(p.x));
            ej::set(e, "y0", ej::num(p.y));
            ej::set(e, "power", ej::num(power));
            ej::set(e, "radius", ej::num(r));
            ej::set(e, "pushed", pushed);
            ej::set(e, "blown", blown);
            ej::set(e, "lit", lit_cells);
            ej::set(e, "tornadoes", shoved);
            events.push_back(e);
            for (const auto& [t, why] : gone) tornado_gone(t, why);
        }
    }

    // Tornadoes: new ones spawn (an owner's older one dies), old ones expire; an owner's steer sets the heading of
    // their tornado; then each takes its step when due (along its heading; blocked: it stops and spins in place),
    // takes up fire or water from its centre cell and acts on the cells around it.
    void tornado_phase(int now, std::vector<Hit>& hits, std::vector<char>& fresh) {
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.tornado_x < 0) continue;
            for (size_t i = 0; i < tornadoes.size(); ++i)
                if (tornadoes[i].owner == p.seat) {
                    tornado_gone(tornadoes[i], "replaced");
                    tornadoes.erase(tornadoes.begin() + static_cast<long>(i));
                    break;
                }
            Tornado t;
            t.id = next_tornado_id++;
            t.owner = p.seat;
            t.x = t.px = p.tornado_x;
            t.y = t.py = p.tornado_y;
            t.t0 = now;
            t.end = now + R.tornado_ticks;
            t.next_move = now;  // acts right away, steps from now + move_ticks
            t.heading = -1;
            t.dir = 0;
            p.tornado_x = -1;
            tornadoes.push_back(t);
            Value e = event("tornado");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "id", ej::num(t.id));
            ej::set(e, "x", ej::num(t.x));
            ej::set(e, "y", ej::num(t.y));
            events.push_back(e);
        }
        if (tornadoes.empty()) return;
        // steering sets the heading (it lasts until the tornado is blocked or steered again)
        for (Tornado& t : tornadoes) {
            Player& o = players[static_cast<size_t>(t.owner)];
            if (o.alive && o.steer_dir >= 0) {
                t.heading = o.steer_dir;
                o.steer_dir = -1;
                t.end = std::min(now + R.tornado_ticks, t.end + R.steer_refill);  // feeding it keeps it alive
            }
        }
        std::vector<Tornado> keep;
        for (Tornado t : tornadoes) {
            if (now >= t.end) {
                tornado_gone(t, "expired");
                continue;
            }
            if (now == t.next_move) {
                t.px = t.x;
                t.py = t.y;
                if (now > t.t0 && t.heading >= 0) {  // a step (the spawn tick only acts)
                    const int d = t.heading;
                    t.dir = d;
                    if (passable(t.x + DX[d], t.y + DY[d])) {
                        t.x += DX[d];
                        t.y += DY[d];
                    } else {
                        t.heading = -1;  // blocked: stop and spin in place
                    }
                }
                t.next_move = now + R.tornado_move;
                tornado_act(t, now, hits, fresh);
            }
            keep.push_back(t);
        }
        tornadoes.swap(keep);
    }

    void tornado_gone(const Tornado& t, const char* why) {
        Value e = event("tornado_end");
        ej::set(e, "seat", ej::num(t.owner));
        ej::set(e, "id", ej::num(t.id));
        ej::set(e, "x", ej::num(t.x));
        ej::set(e, "y", ej::num(t.y));
        ej::set(e, "why", ej::str(why));
        events.push_back(e);
    }

    // Where a tornado throws a player at (x, y): outwards from its centre (a diagonal neighbour tries the diagonal,
    // then the horizontal, then the vertical step); the one at the centre goes to the right of the heading, else the
    // left, or (spinning in place) to the first free side in the order N, E, S, W. Returns -1 when nowhere is free.
    int throw_target(const Tornado& t, const Player& v) const {
        const int x = v.x, y = v.y;
        auto free_cell = [&](int nx, int ny) { return falls_at(v, nx, ny) || (passable(nx, ny) && player_at(nx, ny) < 0); };
        const int sx = x > t.x ? 1 : x < t.x ? -1 : 0, sy = y > t.y ? 1 : y < t.y ? -1 : 0;
        if (sx != 0 || sy != 0) {
            if (sx != 0 && sy != 0 && free_cell(x + sx, y + sy)) return idx(x + sx, y + sy);
            if (sx != 0 && free_cell(x + sx, y)) return idx(x + sx, y);
            if (sy != 0 && free_cell(x, y + sy)) return idx(x, y + sy);
            return -1;
        }
        if (t.heading >= 0) {
            for (int d : {(t.heading + 1) % 4, (t.heading + 3) % 4})
                if (free_cell(x + DX[d], y + DY[d])) return idx(x + DX[d], y + DY[d]);
            return -1;
        }
        for (int d = 0; d < 4; ++d)
            if (free_cell(x + DX[d], y + DY[d])) return idx(x + DX[d], y + DY[d]);
        return -1;
    }

    void tornado_act(Tornado& t, int now, std::vector<Hit>& hits, std::vector<char>& fresh) {
        Cell& c = cell(t.x, t.y);
        if (c.t == MAGMA || c.burn > 0) t.kind = TK_FIRE;
        else if (is_water(c)) t.kind = TK_WATER;
        if (t.kind == TK_FIRE) ignite(t.x, t.y, t.owner, fresh);
        else if (t.kind == TK_WATER) splash(t.x, t.y);
        Value thrown = ej::arr();
        const int dmg = t.kind == TK_FIRE ? R.tornado_fire_damage : t.kind == TK_STORM ? R.storm_damage : R.tornado_damage;
        const int stun = t.kind == TK_STORM ? R.storm_stun : 0;
        // everyone in the area, nearest the centre first (then seat order), thrown one by one
        std::vector<int> inside_area;
        for (const Player& v : players)
            if (v.alive && cheb(v.x, v.y, t.x, t.y) <= R.tornado_radius) inside_area.push_back(v.seat);
        std::stable_sort(inside_area.begin(), inside_area.end(), [&](int a, int b) {
            const Player& pa = players[static_cast<size_t>(a)];
            const Player& pb = players[static_cast<size_t>(b)];
            return cheb(pa.x, pa.y, t.x, t.y) < cheb(pb.x, pb.y, t.x, t.y);
        });
        for (int seat : inside_area) {
            Player& v = players[static_cast<size_t>(seat)];
            hits.push_back({v.seat, t.owner, dmg, C_TORNADO, stun});
            if (t.kind == TK_WATER) wet_player(v);
            else if (t.kind == TK_FIRE) ignite_player(v, t.owner);
            const int fx = v.x, fy = v.y;
            int tx = fx, ty = fy;  // where the throw ends (a pit, if it drops them in)
            if (v.root == 0) {
                const int to = throw_target(t, v);
                if (to >= 0) {
                    tx = to % w;
                    ty = to / w;
                    if (cell(tx, ty).t == PIT) fall_in(v, tx, ty, t.owner, "tornado", hits);
                    else {
                        v.x = tx;
                        v.y = ty;
                    }
                    v.from_x = fx;
                    v.from_y = fy;
                    v.move_start = now;
                    v.move_len = 1;
                }
            }
            shove_interrupt(v);
            ej::push(thrown, ej::int_array({v.seat, fx, fy, tx, ty}));
        }
        if (!thrown.arr_val.empty()) {
            Value e = event("tornado_hit");
            ej::set(e, "seat", ej::num(t.owner));
            ej::set(e, "id", ej::num(t.id));
            ej::set(e, "x", ej::num(t.x));
            ej::set(e, "y", ej::num(t.y));
            ej::set(e, "kind", ej::str(tornado_kind_name(t.kind)));
            ej::set(e, "damage", ej::num(dmg));
            ej::set(e, "thrown", thrown);
            events.push_back(e);
        }
    }

    // Rain: new clouds spawn (an owner's older one ends), old ones end; every cloud rains on the cells within its
    // radius: fires go out, bare ground gets a full puddle, magma steams.
    void rain_phase(int now) {
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.rain_x < 0) continue;
            for (size_t i = 0; i < rains.size(); ++i)
                if (rains[i].owner == p.seat) {
                    rain_gone(rains[i], "replaced");
                    rains.erase(rains.begin() + static_cast<long>(i));
                    break;
                }
            Rain r;
            r.id = next_rain_id++;
            r.owner = p.seat;
            r.x = p.rain_x;
            r.y = p.rain_y;
            r.t0 = now;
            r.end = now + R.rain_ticks;
            p.rain_x = -1;
            rains.push_back(r);
            Value e = event("rain");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "id", ej::num(r.id));
            ej::set(e, "x", ej::num(r.x));
            ej::set(e, "y", ej::num(r.y));
            events.push_back(e);
        }
        if (rains.empty()) return;
        std::vector<Rain> keep;
        for (const Rain& r : rains) {
            if (now >= r.end) {
                rain_gone(r, "expired");
                continue;
            }
            for (int dy = -R.rain_radius; dy <= R.rain_radius; ++dy)
                for (int dx = -R.rain_radius; dx <= R.rain_radius; ++dx) {
                    int cx = r.x + dx, cy = r.y + dy;
                    if (!inside(cx, cy)) continue;
                    Cell& c = cell(cx, cy);
                    if (c.burn > 0) {
                        c.burn = 0;
                        c.age = 0;
                        c.owner = -1;
                        c.steam = R.steam_ticks;
                    }
                    if (c.t == MAGMA) c.steam = R.steam_ticks;
                    if (icy_ground(c.t) && c.ice == 0 && c.wall == 0) c.puddle = R.puddle_ticks;
                    for (Player& q : players)
                        if (q.alive && q.x == cx && q.y == cy) wet_player(q);
                }
            keep.push_back(r);
        }
        rains.swap(keep);
    }

    void rain_gone(const Rain& r, const char* why) {
        Value e = event("rain_end");
        ej::set(e, "seat", ej::num(r.owner));
        ej::set(e, "id", ej::num(r.id));
        ej::set(e, "x", ej::num(r.x));
        ej::set(e, "y", ej::num(r.y));
        ej::set(e, "why", ej::str(why));
        events.push_back(e);
    }

    // Chain lightning: hits its target if still in range, then jumps to the nearest enemy not yet hurt by this
    // chain within jump range of the last one hit, up to `hops` more times, the damage shrinking each jump. A player
    // hit while standing in water charges the whole connected water with that jump's damage.
    void chain_phase(int now, std::vector<Hit>& hits) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.chain_target >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.chain_target < 0) continue;
            int cur = p.chain_target;
            p.chain_target = -1;
            std::vector<char> hurt(players.size(), 0);
            Value hops = ej::arr();
            int dmg = R.chain_damage;
            {
                const Player& q = players[static_cast<size_t>(cur)];
                if (!q.alive || cheb(p.x, p.y, q.x, q.y) > R.chain_range) cur = -1;  // the target got away
            }
            for (int hop = 0; cur >= 0 && hop <= R.chain_hops && dmg > 0; ++hop) {
                Player& v = players[static_cast<size_t>(cur)];
                int zcells = 0;
                if (is_water(v.x, v.y)) {
                    std::vector<int> comp = water_component(v.x, v.y);
                    zcells = static_cast<int>(comp.size());
                    std::vector<char> in(cells.size(), 0);
                    for (int i : comp) {
                        in[static_cast<size_t>(i)] = 1;
                        cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                    }
                    for (const Player& q : players)
                        if (q.alive && in[static_cast<size_t>(idx(q.x, q.y))]) {
                            hits.push_back({q.seat, p.seat, dmg, C_ZAP, R.zap_stun});
                            hurt[static_cast<size_t>(q.seat)] = 1;
                        }
                } else {
                    hits.push_back({v.seat, p.seat, dmg, C_CHAIN, v.wet > 0 ? R.zap_stun : 0});  // wet: paralysed
                    hurt[static_cast<size_t>(v.seat)] = 1;
                    cell(v.x, v.y).zap = R.zap_ticks;
                }
                ej::push(hops, ej::int_array({v.seat, v.x, v.y, dmg, zcells}));
                int best = -1;
                for (const Player& q : players) {
                    if (!q.alive || q.team == p.team || hurt[static_cast<size_t>(q.seat)]) continue;
                    if (cheb(q.x, q.y, v.x, v.y) > R.chain_jump) continue;
                    if (best < 0) {
                        best = q.seat;
                        continue;
                    }
                    const Player& b = players[static_cast<size_t>(best)];
                    int dq = cheb(q.x, q.y, v.x, v.y), db = cheb(b.x, b.y, v.x, v.y);
                    if (dq < db || (dq == db && lottery(now, q.seat) < lottery(now, best))) best = q.seat;
                }
                cur = best;
                dmg = dmg * R.chain_decay / 100;
            }
            Value e = event("chain");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "x0", ej::num(p.x));
            ej::set(e, "y0", ej::num(p.y));
            ej::set(e, "hops", hops);
            events.push_back(e);
        }
    }

    // Damage to a tower; `fx, fy` is where the blow came from (the fall direction), -1 when unknown.
    void damage_tower(int x, int y, int amount, int attacker, int fx, int fy) {
        Cell& c = cell(x, y);
        if (c.t != TOWER || amount <= 0) return;
        c.hp -= amount;
        c.hit_by = attacker;
        c.hit_fx = fx;
        c.hit_fy = fy;
        Value e = event("tower_hit");
        ej::set(e, "x", ej::num(x));
        ej::set(e, "y", ej::num(y));
        ej::set(e, "damage", ej::num(amount));
        ej::set(e, "hp", ej::num(std::max(0, c.hp)));
        ej::set(e, "by", attacker >= 0 ? ej::num(attacker) : Value::make_null());
        events.push_back(e);
    }

    // Towers at 0 hp fall: away from where the last blow came from (a burnt tower: from the fire's owner, or a
    // seeded direction). The tower cell and up to fall_length cells beyond become rubble; players there are crushed.
    void collapse_phase(int now, std::vector<Hit>& hits) {
        for (int i = 0; i < static_cast<int>(cells.size()); ++i) {
            Cell& c = cells[static_cast<size_t>(i)];
            if (c.t != TOWER || c.hp > 0) continue;
            const int x = i % w, y = i / w;
            int d;
            if (c.hit_fx >= 0 && (c.hit_fx != x || c.hit_fy != y)) d = face_towards(c.hit_fx, c.hit_fy, x, y);
            else d = static_cast<int>(lottery(now, 5000 + i) % 4);
            const bool was_burning = c.burn > 0;
            const int fire_owner = c.owner, by = c.hit_by;
            std::vector<int> line{i};
            for (int k = 1; k <= R.tower_fall; ++k) {
                int cx = x + DX[d] * k, cy = y + DY[d] * k;
                if (!inside(cx, cy)) break;
                const Cell& n = cell(cx, cy);
                if (n.t == WALL || n.t == WOOD || n.t == BRAZIER || n.t == PYLON || n.t == CRYSTAL || n.t == VENT ||
                    n.t == TOWER || n.wall > 0)
                    break;
                line.push_back(idx(cx, cy));
            }
            Value victims = ej::arr(), list = ej::arr();
            for (int j : line) {
                Cell& f = cells[static_cast<size_t>(j)];
                f.t = RUBBLE;
                f.hp = 0;
                f.puddle = 0;
                f.ice = 0;
                f.wall = 0;
                f.burn = 0;
                f.age = 0;
                f.owner = -1;
                if (was_burning) {  // a burning tower leaves burning rubble
                    f.burn = R.floor_burn;
                    f.owner = fire_owner;
                }
                ej::push(list, ej::int_array({j % w, j / w}));
                for (const Player& v : players)
                    if (v.alive && v.x == j % w && v.y == j / w) {
                        hits.push_back({v.seat, by, R.collapse_damage, C_COLLAPSE, R.collapse_stun});
                        ej::push(victims, ej::num(v.seat));
                    }
            }
            Value e = event("collapse");
            ej::set(e, "x", ej::num(x));
            ej::set(e, "y", ej::num(y));
            ej::set(e, "dir", ej::str(dir_name(d)));
            ej::set(e, "cells", list);
            ej::set(e, "victims", victims);
            ej::set(e, "burning", ej::boolean(was_burning));
            ej::set(e, "by", by >= 0 ? ej::num(by) : Value::make_null());
            events.push_back(e);
        }
    }

    // Water jets: a straight line from the shooter; it puts out fires it passes and stops at the first living
    // player, who takes damage and is pushed along the jet until a wall or another player stops them: every cell of the
    // push left over costs them impact_per_cell damage, as with a gust (not at a pit they climbed out of a moment ago: jets
    // come fast enough to kill from full hp there). A jet fired while charging a spear (a surge)
    // carries the charge: the player it hits also takes the spear's damage and is paralysed, and the water on its line,
    // the streak it leaves included, is charged with all the water connected to it.
    void jet_phase(int now, std::vector<Hit>& hits) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.jet_dir >= 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.jet_dir < 0) continue;
            const int d = p.jet_dir, charged = p.jet_charge;
            const int volt = charged > 0 ? R.spear_damage(charged) : 0;
            p.jet_dir = -1;
            p.jet_charge = 0;
            int len = 0, victim = -1, doused = 0;
            bool windblock = false;
            for (int k = 1; k <= R.jet_range; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (inside(cx, cy) && air_power(cx, cy, p.seat) >= R.jet_cost) {  // gust air stops the jet
                    windblock = true;
                    break;
                }
                if (stops_beam(cx, cy)) {
                    if (inside(cx, cy) && cell(cx, cy).t == TOWER) {  // a jet on a tower: damage, and it puts out the fire
                        Cell& tc = cell(cx, cy);
                        if (tc.burn > 0) {
                            tc.burn = 0;
                            tc.age = 0;
                            tc.owner = -1;
                            tc.steam = R.steam_ticks;
                        }
                        damage_tower(cx, cy, R.jet_damage + volt, p.seat, p.x, p.y);
                    }
                    break;
                }
                len = k;
                int q = player_at(cx, cy);
                if (q >= 0) {
                    victim = q;
                    break;
                }
                Cell& c = cell(cx, cy);
                if (c.burn > 0) {
                    c.burn = 0;
                    c.age = 0;
                    c.owner = -1;
                    c.steam = R.steam_ticks;
                    ++doused;
                } else if (c.t == MAGMA) {
                    c.steam = R.steam_ticks;
                }
            }
            // the jet leaves a wet streak on the ground it crossed (the cell of the player it hit included)
            for (int k = 1; k <= len; ++k) {
                Cell& c = cell(p.x + DX[d] * k, p.y + DY[d] * k);
                if (icy_ground(c.t) && c.ice == 0 && c.wall == 0 && c.burn == 0) c.puddle = std::max(c.puddle, R.jet_wet);
            }
            Value e = event("jet");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "dir", ej::str(dir_name(d)));
            ej::set(e, "x", ej::num(p.x));
            ej::set(e, "y", ej::num(p.y));
            ej::set(e, "len", ej::num(len));
            ej::set(e, "doused", ej::num(doused));
            ej::set(e, "wind", ej::boolean(windblock));
            ej::set(e, "charge", ej::num(charged));
            if (victim >= 0) {
                Player& v = players[static_cast<size_t>(victim)];
                wet_player(players[static_cast<size_t>(victim)]);
                const int fx = v.x, fy = v.y;
                int pushed = 0, tx = fx, ty = fy;  // (tx, ty): where the push ended (a pit, if it dropped them in)
                bool fell = false, blocked = false;
                for (int k = 0; k < R.jet_push && v.root == 0 && !fell; ++k) {  // a frozen player is not pushed
                    int nx = v.x + DX[d], ny = v.y + DY[d];
                    fell = falls_at(v, nx, ny);
                    if (!fell && (!passable(nx, ny) || player_at(nx, ny) >= 0)) {
                        blocked = !inside(nx, ny) || cell(nx, ny).t != PIT;
                        break;
                    }
                    tx = nx;
                    ty = ny;
                    if (!fell) {
                        v.x = nx;
                        v.y = ny;
                    }
                    ++pushed;
                }
                const int impact = blocked ? (R.jet_push - pushed) * R.jet_impact : 0;
                hits.push_back({victim, p.seat, R.jet_damage + impact + volt, volt ? C_SURGE : C_JET, volt ? R.zap_stun : 0});
                v.clear_channels();
                v.intent = -1;
                if (pushed > 0) {
                    v.from_x = fx;
                    v.from_y = fy;
                    v.move_start = now;
                    v.move_len = pushed;
                }
                ej::set(e, "victim", ej::num(victim));
                ej::set(e, "from", ej::int_array({fx, fy}));
                ej::set(e, "to", ej::int_array({tx, ty}));
                ej::set(e, "impact", ej::num(impact));
                if (fell) fall_in(v, tx, ty, p.seat, "jet", hits);
            } else {
                ej::set(e, "victim", Value::make_null());
            }
            if (volt) {
                std::vector<char> live(cells.size(), 0);
                int wet = 0;
                for (int k = 1; k <= len; ++k)
                    for (int i : water_component(p.x + DX[d] * k, p.y + DY[d] * k)) {
                        wet += !live[static_cast<size_t>(i)];
                        live[static_cast<size_t>(i)] = 1;
                        cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                    }
                Value zapped = ej::arr();
                for (const Player& q : players)
                    if (q.alive && q.seat != victim && live[static_cast<size_t>(idx(q.x, q.y))]) {
                        hits.push_back({q.seat, p.seat, volt, C_ZAP, R.zap_stun});
                        ej::push(zapped, ej::num(q.seat));
                    }
                ej::set(e, "cells", ej::num(wet));
                ej::set(e, "zapped", zapped);
                ej::set(e, "damage", ej::num(volt));
            }
            events.push_back(e);
        }
    }

    // Flames: every tick of the window the sprayer pays energy and lights the cells in front of it, up to
    // flame range or a wall; players in those cells take flame damage.
    void flame_phase(int now, std::vector<Hit>& hits, std::vector<char>& fresh) {
        bool any = false;
        for (const Player& p : players) any = any || (p.alive && p.spray_left > 0);
        if (!any) return;
        for (int seat : lottery_order(now)) {
            Player& p = players[static_cast<size_t>(seat)];
            if (!p.alive || p.spray_left <= 0) continue;
            p.spray_left -= 1;
            if (p.energy(FIRE) < R.flame_cost) {
                p.spray_left = 0;
                continue;
            }
            p.spend(FIRE, R.flame_cost);
            const int d = p.spray_dir;
            int len = 0, lit = 0;
            Value victims = ej::arr();
            for (int k = 1; k <= R.flame_range; ++k) {
                int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                if (!inside(cx, cy)) break;
                if (air_power(cx, cy, p.seat) >= 2 * R.flame_cost) break;  // gust air blows the flame back
                const int t = cell(cx, cy).t;
                if (t == WALL || t == BRAZIER || t == PYLON || t == CRYSTAL || t == VENT) break;
                len = k;
                if (cell(cx, cy).wall > 0) {  // the flame melts an ice wall and stops there
                    ignite(cx, cy, p.seat, fresh);
                    break;
                }
                if (t == WOOD || t == TOWER) {
                    if (flammable(cell(cx, cy)) && ignite(cx, cy, p.seat, fresh)) ++lit;
                    break;
                }
                if (ignite(cx, cy, p.seat, fresh)) ++lit;
                for (const Player& q : players)
                    if (q.alive && q.seat != p.seat && q.x == cx && q.y == cy) {
                        hits.push_back({q.seat, p.seat, R.flame_damage, C_FLAME, 0});
                        ignite_player(players[static_cast<size_t>(q.seat)], p.seat);
                        ej::push(victims, ej::num(q.seat));
                    }
            }
            if (p.flame_tick != now - 1 || p.flame_dir != d) p.flame_first = now;  // a new stream starts
            p.flame_tick = now;
            p.flame_dir = d;
            p.flame_len = len;
            if (!victims.arr_val.empty()) {
                Value e = event("flame");
                ej::set(e, "seat", ej::num(p.seat));
                ej::set(e, "dir", ej::str(dir_name(d)));
                ej::set(e, "len", ej::num(len));
                ej::set(e, "lit", ej::num(lit));
                ej::set(e, "victims", victims);
                events.push_back(e);
            }
        }
    }

    // Spears fly `speed` cells a tick along their line from the tick after the throw. A spear stops at a wall
    // (nothing happens), at the first living player other than its thrower, or at its target. Where it stops on
    // water (a lake or a puddle, also under a player) the whole connected water is charged with the spear's
    // damage; otherwise a player it stopped at takes the damage.
    void spear_phase(int now, std::vector<Hit>& hits) {
        std::vector<Shot> keep;
        std::vector<Shot> flying;
        for (const Shot& s : shots) (s.skill == SK_SPEAR && s.t0 < now ? flying : keep).push_back(s);
        if (flying.empty()) return;
        std::sort(flying.begin(), flying.end(), [&](const Shot& a, const Shot& b) {
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        for (Shot s : flying) {
            const int n = s.len();
            bool done = false;
            int ex = -1, ey = -1, victim = -1;
            for (int step = 0; step < s.speed && !done; ++step) {
                auto [cx, cy] = s.at(s.pos + 1);
                if (stops_beam(cx, cy)) {
                    if (inside(cx, cy) && cell(cx, cy).t == TOWER) damage_tower(cx, cy, s.dmg, s.owner, s.x0, s.y0);
                    auto prev = s.pos > 0 ? s.at(s.pos) : std::make_pair(s.x0, s.y0);
                    ex = prev.first;
                    ey = prev.second;
                    done = true;
                    break;
                }
                s.pos += 1;
                int q = player_at(cx, cy);
                if (q >= 0 && q != s.owner) {
                    victim = q;
                    ex = cx;
                    ey = cy;
                    done = true;
                } else if (s.pos >= n) {
                    ex = cx;
                    ey = cy;
                    done = true;
                }
            }
            if (!done) {
                keep.push_back(s);
                continue;
            }
            Value victims = ej::arr();
            bool zap = false;
            int zcells = 0;
            const bool reached = s.pos > 0 && (victim >= 0 || s.pos >= n);
            if (reached && is_water(ex, ey)) {
                zap = true;
                std::vector<int> comp = water_component(ex, ey);
                zcells = static_cast<int>(comp.size());
                std::vector<char> in(cells.size(), 0);
                for (int i : comp) {
                    in[static_cast<size_t>(i)] = 1;
                    cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                }
                for (const Player& p : players)
                    if (p.alive && in[static_cast<size_t>(idx(p.x, p.y))]) {
                        hits.push_back({p.seat, s.owner, s.dmg, C_ZAP, R.zap_stun});
                        ej::push(victims, ej::num(p.seat));
                    }
            } else if (victim >= 0) {
                // a wet player hit by a spear is paralysed like a zap
                hits.push_back({victim, s.owner, s.dmg, C_SPEAR, players[static_cast<size_t>(victim)].wet > 0 ? R.zap_stun : R.spear_stun});
                ej::push(victims, ej::num(victim));
                cell(ex, ey).zap = R.zap_ticks;
            }
            Value e = event("spear_hit");
            ej::set(e, "seat", ej::num(s.owner));
            ej::set(e, "id", ej::num(s.id));
            ej::set(e, "x", ej::num(ex));
            ej::set(e, "y", ej::num(ey));
            ej::set(e, "pos", ej::num(s.pos));  // cells flown along the line when it stopped
            ej::set(e, "damage", ej::num(s.dmg));
            ej::set(e, "wall", ej::boolean(!reached));
            ej::set(e, "zap", ej::boolean(zap));
            ej::set(e, "cells", ej::num(zcells));
            ej::set(e, "victims", victims);
            events.push_back(e);
        }
        shots.swap(keep);
    }

    void move_phase(int now) {
        const size_t n = players.size();
        std::vector<int> target(n, -1);
        std::vector<int> claims(cells.size(), 0);
        std::vector<char> occupied(cells.size(), 0);
        for (const Player& p : players)
            if (p.alive) occupied[static_cast<size_t>(idx(p.x, p.y))] = 1;
        for (const Player& p : players) {
            if (!p.alive || p.stun > 0 || p.root > 0 || p.chan_el >= 0 || p.intent < 0 || p.move_cd > 0) continue;
            int tx = p.x + DX[p.intent], ty = p.y + DY[p.intent];
            if (!passable(tx, ty)) continue;
            target[static_cast<size_t>(p.seat)] = idx(tx, ty);
            claims[static_cast<size_t>(idx(tx, ty))] += 1;
        }
        for (Player& p : players) {
            int t = target[static_cast<size_t>(p.seat)];
            if (t < 0 || occupied[static_cast<size_t>(t)] || claims[static_cast<size_t>(t)] != 1) continue;
            p.from_x = p.x;
            p.from_y = p.y;
            p.x = t % w;
            p.y = t / w;
            p.face = p.intent;
            p.move_start = now;
            p.move_len = is_water(p.x, p.y) ? R.water_move_ticks : R.move_ticks;
            p.move_cd = p.move_len;
        }
    }

    // Light a cell by a landing fireball or a lightning strike. Returns true if it caught fire.
    bool ignite(int x, int y, int owner, std::vector<char>& fresh) {
        Cell& c = cell(x, y);
        if (c.wall > 0 || c.ice > 0) {  // fire melts ice: a wall or frost leaves a puddle, a frozen lake is a lake
            if (c.t != LAKE) c.puddle = std::max(c.puddle, R.melt_puddle);
            c.wall = 0;
            c.ice = 0;
            c.steam = R.steam_ticks;
            return false;
        }
        if (c.t == LAKE) {
            c.steam = R.steam_ticks;
            return false;
        }
        if (c.puddle > 0) {  // a fireball dries a puddle
            c.puddle = 0;
            c.steam = R.steam_ticks;
            return false;
        }
        if (c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT || c.t == PIT || c.t == MAGMA ||
            c.burn > 0)
            return false;
        c.burn = c.t == GRASS ? R.grass_burn : (c.t == WOOD || c.t == TOWER) ? R.wood_burn : R.floor_burn;
        c.age = 0;
        c.owner = owner;
        fresh[static_cast<size_t>(idx(x, y))] = 1;
        return true;
    }

    void splash(int x, int y) {
        Cell& c = cell(x, y);
        if (c.t == LAKE || c.t == WALL || c.t == BRAZIER || c.t == PYLON || c.t == CRYSTAL || c.t == VENT || c.t == PIT || c.ice > 0 ||
            c.wall > 0)
            return;
        if (c.t == MAGMA) {
            c.steam = R.steam_ticks;
            return;
        }
        if (c.burn > 0) {
            c.burn = 0;
            c.age = 0;
            c.owner = -1;
            c.steam = R.steam_ticks;
        }
        if (c.t == WOOD || c.t == TOWER) return;
        c.puddle = R.puddle_ticks;
    }

    void land_shots(int now, std::vector<Hit>& hits, std::vector<char>& fresh) {
        std::vector<Shot> landing, rest;
        for (const Shot& s : shots) (s.skill != SK_SPEAR && s.t1 == now ? landing : rest).push_back(s);
        shots.swap(rest);
        auto order = [](int el) { return el == WATER ? 0 : el == ICE ? 1 : el == FIRE ? 2 : 3; };
        std::sort(landing.begin(), landing.end(), [&](const Shot& a, const Shot& b) {
            if (order(a.el) != order(b.el)) return order(a.el) < order(b.el);
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        for (const Shot& s : landing) {
            if (s.el == WATER) {
                int extinguished = 0;
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (!inside(cx, cy)) continue;
                        if (cell(cx, cy).burn > 0) ++extinguished;
                        splash(cx, cy);
                        for (Player& q : players)
                            if (q.alive && q.x == cx && q.y == cy) wet_player(q);
                    }
                Value e = event("splash");
                ej::set(e, "seat", ej::num(s.owner));
                ej::set(e, "x", ej::num(s.x));
                ej::set(e, "y", ej::num(s.y));
                ej::set(e, "doused", ej::num(extinguished));
                events.push_back(e);
            } else if (s.el == ICE) {
                Value victims = ej::arr(), list = ej::arr(), frozen_people = ej::arr();
                int struck = -1;
                for (const Player& q : players)
                    if (q.alive && q.x == s.x && q.y == s.y) {
                        hits.push_back({q.seat, s.owner, R.ice_ball_damage, C_ICEBALL, 0});
                        struck = q.seat;
                    }
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (inside(cx, cy) && freeze_cell(cx, cy, s.owner, hits, frozen_people)) ej::push(list, ej::int_array({cx, cy}));
                    }
                root_wet_near(s.x, s.y, R.water_radius, s.owner, hits, frozen_people);
                // victims: the player struck on the landing cell first, then everyone frozen
                if (struck >= 0) ej::push(victims, ej::num(struck));
                for (const Value& v : frozen_people.arr_val)
                    if (static_cast<int>(v.num_val) != struck) ej::push(victims, v);
                Value e = event("ice_blast");
                ej::set(e, "seat", ej::num(s.owner));
                ej::set(e, "x", ej::num(s.x));
                ej::set(e, "y", ej::num(s.y));
                ej::set(e, "cells", list);
                ej::set(e, "victims", victims);
                events.push_back(e);
            } else if (s.el == FIRE) {
                int lit = 0;
                if (ignite(s.x, s.y, s.owner, fresh)) ++lit;
                for (int d = 0; d < 4; ++d) {
                    int cx = s.x + DX[d], cy = s.y + DY[d];
                    if (inside(cx, cy) && ignite(cx, cy, s.owner, fresh)) ++lit;
                }
                Value victims = ej::arr();
                for (const Player& p : players)
                    if (p.alive && p.x == s.x && p.y == s.y) {
                        hits.push_back({p.seat, s.owner, R.fire_hit_damage, C_HIT, 0});
                        ignite_player(players[static_cast<size_t>(p.seat)], s.owner);
                        ej::push(victims, ej::num(p.seat));
                    }
                if (cell(s.x, s.y).t == TOWER) damage_tower(s.x, s.y, R.fire_hit_damage, s.owner, s.x0, s.y0);
                Value e = event("blast");
                ej::set(e, "seat", ej::num(s.owner));
                ej::set(e, "x", ej::num(s.x));
                ej::set(e, "y", ej::num(s.y));
                ej::set(e, "lit", ej::num(lit));
                ej::set(e, "victims", victims);
                events.push_back(e);
            } else {
                strike_tornadoes(s);
                Value victims = ej::arr();
                if (is_water(s.x, s.y)) {
                    std::vector<int> comp = water_component(s.x, s.y);
                    std::vector<char> in(cells.size(), 0);
                    for (int i : comp) {
                        in[static_cast<size_t>(i)] = 1;
                        cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                    }
                    for (const Player& p : players)
                        if (p.alive && in[static_cast<size_t>(idx(p.x, p.y))]) {
                            hits.push_back({p.seat, s.owner, R.zap_damage, C_ZAP, R.zap_stun});
                            ej::push(victims, ej::num(p.seat));
                        }
                    Value e = event("zap");
                    ej::set(e, "seat", ej::num(s.owner));
                    ej::set(e, "x", ej::num(s.x));
                    ej::set(e, "y", ej::num(s.y));
                    ej::set(e, "cells", ej::num(static_cast<int64_t>(comp.size())));
                    ej::set(e, "victims", victims);
                    events.push_back(e);
                } else {
                    for (const Player& p : players)
                        if (p.alive && p.x == s.x && p.y == s.y) {
                            hits.push_back({p.seat, s.owner, R.strike_damage, C_STRIKE, R.strike_stun});
                            ej::push(victims, ej::num(p.seat));
                        }
                    bool lit = flammable(cell(s.x, s.y)) && ignite(s.x, s.y, s.owner, fresh);
                    if (cell(s.x, s.y).t == TOWER) damage_tower(s.x, s.y, R.strike_damage, s.owner, s.x0, s.y0);
                    cell(s.x, s.y).zap = R.zap_ticks;
                    Value e = event("strike");
                    ej::set(e, "seat", ej::num(s.owner));
                    ej::set(e, "x", ej::num(s.x));
                    ej::set(e, "y", ej::num(s.y));
                    ej::set(e, "lit", ej::boolean(lit));
                    ej::set(e, "victims", victims);
                    events.push_back(e);
                }
            }
        }
    }

    // A strike on a tornado's centre turns it into a storm tornado.
    void strike_tornadoes(const Shot& s) {
        for (Tornado& t : tornadoes)
            if (t.x == s.x && t.y == s.y && t.kind != TK_STORM) {
                t.kind = TK_STORM;
                Value e = event("storm");
                ej::set(e, "seat", ej::num(s.owner));
                ej::set(e, "id", ej::num(t.id));
                ej::set(e, "owner", ej::num(t.owner));
                ej::set(e, "x", ej::num(t.x));
                ej::set(e, "y", ej::num(t.y));
                events.push_back(e);
            }
    }

    // Water cells connected to (x, y) through shared edges, in breadth-first order.
    std::vector<int> water_component(int x, int y) const {
        std::vector<int> out;
        if (!is_water(x, y)) return out;
        std::vector<char> seen(cells.size(), 0);
        out.push_back(idx(x, y));
        seen[static_cast<size_t>(idx(x, y))] = 1;
        for (size_t head = 0; head < out.size(); ++head) {
            int cx = out[head] % w, cy = out[head] / w;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + DX[d], ny = cy + DY[d];
                if (!inside(nx, ny) || seen[static_cast<size_t>(idx(nx, ny))] || !is_water(nx, ny)) continue;
                seen[static_cast<size_t>(idx(nx, ny))] = 1;
                out.push_back(idx(nx, ny));
            }
        }
        return out;
    }

    void fire_phase(const std::vector<char>& fresh) {
        // burn: every cell that was already burning before this tick burns one more tick
        for (size_t i = 0; i < cells.size(); ++i) {
            Cell& c = cells[i];
            if (c.burn <= 0 || fresh[i]) continue;
            if (c.t == TOWER) {  // a tower burns until it falls or is put out, losing hp
                c.age += 1;
                if (c.hp <= 0) continue;  // already brought down by a blow this tick: that blow decides the fall
                c.hp -= R.tower_burn;
                c.hit_by = c.owner;
                c.hit_fx = c.hit_fy = -1;
                if (c.owner >= 0 && players[static_cast<size_t>(c.owner)].alive) {
                    c.hit_fx = players[static_cast<size_t>(c.owner)].x;
                    c.hit_fy = players[static_cast<size_t>(c.owner)].y;
                }
                continue;
            }
            c.age += 1;
            c.burn -= 1;
            if (c.burn == 0) {
                if (c.t == GRASS || c.t == WOOD) c.t = ASH;
                c.age = 0;
                c.owner = -1;
            }
        }
        // spread: a flammable cell catches from the oldest burning neighbour that has burnt spread_after ticks
        std::vector<int> catch_owner(cells.size(), -2);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Cell& c = cell(x, y);
                if (!flammable(c) || c.t == TOWER) continue;  // towers only catch from direct fire
                int best_age = -1, best_owner = -2;
                for (int d = 0; d < 4; ++d) {
                    int nx = x + DX[d], ny = y + DY[d];
                    if (!inside(nx, ny)) continue;
                    const Cell& n = cell(nx, ny);
                    int age = n.t == MAGMA ? INT_MAX : (n.burn > 0 ? n.age : -1);
                    if (age < R.spread_after) continue;
                    if (age > best_age) {
                        best_age = age;
                        best_owner = n.t == MAGMA ? -1 : n.owner;
                    }
                }
                if (best_age >= 0) catch_owner[static_cast<size_t>(idx(x, y))] = best_owner;
            }
        for (size_t i = 0; i < cells.size(); ++i) {
            if (catch_owner[i] == -2) continue;
            Cell& c = cells[i];
            c.burn = c.t == GRASS ? R.grass_burn : R.wood_burn;  // wood walls and towers
            c.age = 0;
            c.owner = catch_owner[i];
        }
    }

    void apply_hits(int now, const std::vector<Hit>& hits) {
        const int n = static_cast<int>(players.size());
        std::vector<int> total(static_cast<size_t>(n), 0);
        std::vector<int> by(static_cast<size_t>(n * (n + 1)), 0);  // [victim][attacker + 1], attacker -1 = none
        std::vector<int> top_cause(static_cast<size_t>(n), -1), top_cause_amt(static_cast<size_t>(n), 0);
        std::vector<int> cause_amt(static_cast<size_t>(n * CAUSE_COUNT), 0);
        for (const Hit& hit : hits) {
            Player& v = players[static_cast<size_t>(hit.victim)];
            if (!v.alive) continue;
            total[static_cast<size_t>(hit.victim)] += hit.amount;
            by[static_cast<size_t>(hit.victim * (n + 1) + hit.attacker + 1)] += hit.amount;
            cause_amt[static_cast<size_t>(hit.victim * CAUSE_COUNT + hit.cause)] += hit.amount;
            if (hit.stun > v.stun) v.stun = hit.stun;
            if (hit.stun > 0) v.clear_channels();
            if (hit.attacker >= 0) {
                Player& a = players[static_cast<size_t>(hit.attacker)];
                if (hit.attacker == hit.victim) a.self_dmg += hit.amount;
                else if (a.team == v.team) a.team_dmg += hit.amount;
                else {
                    a.dealt += hit.amount;
                    dmg_to[static_cast<size_t>(hit.victim * n + hit.attacker)] += hit.amount;
                }
            }
        }
        for (int v = 0; v < n; ++v) {
            for (int c = 0; c < CAUSE_COUNT; ++c)
                if (cause_amt[static_cast<size_t>(v * CAUSE_COUNT + c)] > top_cause_amt[static_cast<size_t>(v)]) {
                    top_cause_amt[static_cast<size_t>(v)] = cause_amt[static_cast<size_t>(v * CAUSE_COUNT + c)];
                    top_cause[static_cast<size_t>(v)] = c;
                }
        }
        // the enemy who hurt each victim most this tick
        std::vector<int> top_enemy(static_cast<size_t>(n), -1);
        for (int v = 0; v < n; ++v) {
            Player& pv = players[static_cast<size_t>(v)];
            if (!pv.alive || total[static_cast<size_t>(v)] == 0) continue;
            int best = -1;
            for (int a = 0; a < n; ++a) {
                if (a == v || players[static_cast<size_t>(a)].team == pv.team) continue;
                int amt = by[static_cast<size_t>(v * (n + 1) + a + 1)];
                if (amt <= 0) continue;
                if (best < 0) {
                    best = a;
                    continue;
                }
                int bamt = by[static_cast<size_t>(v * (n + 1) + best + 1)];
                if (amt != bamt) {
                    if (amt > bamt) best = a;
                    continue;
                }
                int ta = dmg_to[static_cast<size_t>(v * n + a)], tb = dmg_to[static_cast<size_t>(v * n + best)];
                if (ta != tb) {
                    if (ta > tb) best = a;
                    continue;
                }
                if (lottery(now, a) < lottery(now, best)) best = a;
            }
            top_enemy[static_cast<size_t>(v)] = best;
            pv.taken += total[static_cast<size_t>(v)];
            pv.hp -= total[static_cast<size_t>(v)];
            if (best >= 0) {
                pv.last_enemy = best;
                pv.last_enemy_tick = now;
            }
        }
        // deaths, all at once
        for (int v = 0; v < n; ++v) {
            Player& pv = players[static_cast<size_t>(v)];
            if (!pv.alive || pv.hp > 0) continue;
            pv.hp = 0;
            pv.alive = false;
            pv.died_tick = now;
            pv.clear_channels();  // death clears every temporary state
            pv.jet_dir = -1;
            pv.root = 0;
            pv.gust_power = 0;
            pv.tornado_x = -1;
            pv.steer_dir = -1;
            pv.wet = 0;
            pv.burning = 0;
            pv.burn_owner = -1;
            pv.pit_safe = 0;
            pv.stun = 0;
            pv.cd = 0;
            pv.move_cd = 0;
            pv.intent = -1;
            pv.act = "dead";
            int killer = top_enemy[static_cast<size_t>(v)];
            if (killer < 0 && now - pv.last_enemy_tick <= R.credit_window) killer = pv.last_enemy;
            std::string kind = "enemy";
            if (killer >= 0) players[static_cast<size_t>(killer)].kills += 1;
            else if (by[static_cast<size_t>(v * (n + 1) + v + 1)] > 0) kind = "self";
            else {
                bool team_hurt = false;
                for (int a = 0; a < n; ++a)
                    if (a != v && players[static_cast<size_t>(a)].team == pv.team && by[static_cast<size_t>(v * (n + 1) + a + 1)] > 0)
                        team_hurt = true;
                kind = team_hurt ? "team" : "env";
            }
            Value e = event("ko");
            ej::set(e, "seat", ej::num(v));
            ej::set(e, "by", killer >= 0 ? ej::num(killer) : Value::make_null());
            ej::set(e, "kind", ej::str(kind));
            ej::set(e, "cause", ej::str(cause_name(top_cause[static_cast<size_t>(v)] < 0 ? C_FIRE : top_cause[static_cast<size_t>(v)])));
            ej::set(e, "x", ej::num(pv.x));
            ej::set(e, "y", ej::num(pv.y));
            events.push_back(e);
        }
        // teams out this tick: the one that did more damage over the match goes out "later"
        std::vector<int> out_now;
        for (int t = 0; t < R.team_count; ++t) {
            if (team_out[static_cast<size_t>(t)] >= 0) continue;
            bool any = false;
            for (const Player& p : players)
                if (p.team == t && p.alive) any = true;
            if (!any) out_now.push_back(t);
        }
        if (out_now.empty()) return;
        std::sort(out_now.begin(), out_now.end(), [&](int a, int b) {
            int da = team_dealt(a), db = team_dealt(b);
            if (da != db) return da < db;
            return lottery(now, a * 1000 + 999) > lottery(now, b * 1000 + 999);
        });
        for (int t : out_now) {
            team_out[static_cast<size_t>(t)] = now;
            elim_order.push_back(t);
            Value e = event("team_out");
            ej::set(e, "team", ej::num(t));
            ej::set(e, "place", ej::num(R.team_count - static_cast<int>(elim_order.size()) + 1));
            events.push_back(e);
        }
        Value s = event("score");
        ej::set(s, "kills", ej::int_array(team_kills()));
        ej::set(s, "alive", ej::int_array(team_alive()));
        events.push_back(s);
    }

    int team_dealt(int t) const {
        int d = 0;
        for (const Player& p : players)
            if (p.team == t) d += p.dealt;
        return d;
    }

    int team_hp(int t) const {
        int s = 0;
        for (const Player& p : players)
            if (p.team == t && p.alive) s += p.hp;
        return s;
    }

    // Final order of teams, best first.
    std::vector<int> ranking() const {
        std::vector<int> alive_teams;
        for (int t = 0; t < R.team_count; ++t)
            if (team_out[static_cast<size_t>(t)] < 0) alive_teams.push_back(t);
        std::vector<int> alive = team_alive();
        std::sort(alive_teams.begin(), alive_teams.end(), [&](int a, int b) {
            if (alive[static_cast<size_t>(a)] != alive[static_cast<size_t>(b)])
                return alive[static_cast<size_t>(a)] > alive[static_cast<size_t>(b)];
            if (team_hp(a) != team_hp(b)) return team_hp(a) > team_hp(b);
            if (team_dealt(a) != team_dealt(b)) return team_dealt(a) > team_dealt(b);
            return lottery(R.max_ticks, a * 1000 + 999) < lottery(R.max_ticks, b * 1000 + 999);
        });
        std::vector<int> order = alive_teams;
        for (auto it = elim_order.rbegin(); it != elim_order.rend(); ++it) order.push_back(*it);
        return order;
    }

    void finish(const std::string& reason) {
        finished = true;
        end_reason = reason;
        std::vector<int> order = ranking();
        Value e = event("match_end");
        ej::set(e, "reason", ej::str(reason));
        ej::set(e, "ranks", ej::int_array(order));
        ej::set(e, "kills", ej::int_array(team_kills()));
        ej::set(e, "alive", ej::int_array(team_alive()));
        ej::set(e, "players", player_stats());
        events.push_back(e);
        Value s = event("score");
        ej::set(s, "kills", ej::int_array(team_kills()));
        ej::set(s, "alive", ej::int_array(team_alive()));
        ej::set(s, "final", ej::boolean(true));
        events.push_back(s);
    }

    // Result for aae: team ids rank best first; a team scores the number of teams it outlasted.
    Value result() const {
        std::vector<int> order = ranking();
        Value r = ej::obj();
        ej::set(r, "domain", ej::str(R.team_size == 1 ? "seat" : "team"));
        ej::set(r, "winner", ej::num(order.front()));
        ej::set(r, "ranks", ej::int_array(order));
        Value scores = ej::obj();
        for (size_t i = 0; i < order.size(); ++i)
            ej::set(scores, std::to_string(order[i]), ej::num(static_cast<int>(order.size() - 1 - i)));
        ej::set(r, "scores", scores);
        ej::set(r, "tick", ej::num(tick));
        ej::set(r, "reason", ej::str(end_reason));
        ej::set(r, "players", player_stats());
        return r;
    }

    Value player_stats() const {
        Value stats = ej::arr();
        for (const Player& p : players) {
            Value st = ej::obj();
            ej::set(st, "seat", ej::num(p.seat));
            ej::set(st, "team", ej::num(p.team));
            ej::set(st, "alive", ej::boolean(p.alive));
            ej::set(st, "hp", ej::num(p.hp));
            ej::set(st, "kills", ej::num(p.kills));
            ej::set(st, "dealt", ej::num(p.dealt));
            ej::set(st, "taken", ej::num(p.taken));
            ej::set(st, "self", ej::num(p.self_dmg));
            ej::set(st, "team_dmg", ej::num(p.team_dmg));
            ej::set(st, "died", ej::num(p.died_tick));
            ej::push(stats, st);
        }
        return stats;
    }

    // ---- observation (the full state; the game has no fog) ------------------------------------------------

    Value state_json() const {
        Value o = ej::obj();
        ej::set(o, "tick", ej::num(tick));
        ej::set(o, "w", ej::num(w));
        ej::set(o, "h", ej::num(h));
        Value rows = ej::arr();
        for (int y = 0; y < h; ++y) {
            std::string row(static_cast<size_t>(w), '.');
            for (int x = 0; x < w; ++x) row[static_cast<size_t>(x)] = terrain_char(cell(x, y).t);
            ej::push(rows, ej::str(row));
        }
        ej::set(o, "terrain", rows);
        Value fires = ej::arr(), puddles = ej::arr(), ice = ej::arr(), walls = ej::arr();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Cell& c = cell(x, y);
                if (c.burn > 0) ej::push(fires, ej::int_array({x, y, c.burn, c.age, c.owner}));
                if (c.puddle > 0) ej::push(puddles, ej::int_array({x, y, c.puddle}));
                if (c.ice > 0) ej::push(ice, ej::int_array({x, y, c.ice}));
                if (c.wall > 0) ej::push(walls, ej::int_array({x, y, c.wall}));
            }
        ej::set(o, "fires", fires);
        ej::set(o, "puddles", puddles);
        ej::set(o, "ice", ice);
        ej::set(o, "walls", walls);
        Value ps = ej::arr();
        for (const Player& p : players) {
            Value j = ej::obj();
            ej::set(j, "seat", ej::num(p.seat));
            ej::set(j, "team", ej::num(p.team));
            ej::set(j, "slot", ej::num(p.slot));
            ej::set(j, "x", ej::num(p.x));
            ej::set(j, "y", ej::num(p.y));
            ej::set(j, "hp", ej::num(p.hp));
            ej::set(j, "alive", ej::boolean(p.alive));
            Value sl = ej::arr();
            for (int i = 0; i < p.nslots; ++i) {
                Value one = ej::obj();
                ej::set(one, "el", ej::str(el_name(p.slot_el[i])));
                ej::set(one, "energy", ej::num(p.slot_en[i]));
                ej::push(sl, one);
            }
            ej::set(j, "slots", sl);
            ej::set(j, "stun", ej::num(p.stun));
            ej::set(j, "root", ej::num(p.root));
            ej::set(j, "wet", ej::num(p.wet));
            ej::set(j, "burning", ej::num(p.burning));
            ej::set(j, "burn_owner", ej::num(p.burn_owner));
            ej::set(j, "pit_safe", ej::num(p.pit_safe));
            ej::set(j, "cd", ej::num(p.cd));
            ej::set(j, "move_cd", ej::num(p.move_cd));
            if (p.chan_el >= 0) {
                Value c = ej::obj();
                ej::set(c, "el", ej::str(el_name(p.chan_el)));
                ej::set(c, "start", ej::num(p.chan_start));
                ej::set(j, "draw", c);
            } else {
                ej::set(j, "draw", Value::make_null());
            }
            if (p.charging) {
                Value c = ej::obj();
                ej::set(c, "level", ej::num(p.charge));
                ej::set(c, "start", ej::num(p.charge_start));
                ej::set(j, "charge", c);
            } else {
                ej::set(j, "charge", Value::make_null());
            }
            ej::set(j, "last_enemy", ej::num(p.last_enemy));
            ej::set(j, "last_enemy_tick", ej::num(p.last_enemy_tick < -1000000 ? -1000000 : p.last_enemy_tick));
            ej::set(j, "kills", ej::num(p.kills));
            ej::set(j, "dealt", ej::num(p.dealt));
            ej::push(ps, j);
        }
        ej::set(o, "players", ps);
        Value dm = ej::arr();
        const int n = static_cast<int>(players.size());
        for (int v = 0; v < n; ++v) {
            std::vector<int> row(static_cast<size_t>(n), 0);
            for (int a = 0; a < n; ++a) row[static_cast<size_t>(a)] = dmg_to[static_cast<size_t>(v * n + a)];
            ej::push(dm, ej::int_array(row));
        }
        ej::set(o, "damage_to", dm);
        Value ss = ej::arr();
        for (const Shot& s : shots) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(s.id));
            ej::set(j, "skill", ej::str(skill_name(s.skill)));
            ej::set(j, "el", ej::str(el_name(s.el)));
            ej::set(j, "owner", ej::num(s.owner));
            ej::set(j, "from", ej::int_array({s.x0, s.y0}));
            ej::set(j, "x", ej::num(s.x));
            ej::set(j, "y", ej::num(s.y));
            ej::set(j, "cast_tick", ej::num(s.t0));
            ej::set(j, "land_tick", ej::num(s.t1));
            if (s.skill == SK_SPEAR) {
                ej::set(j, "pos", ej::num(s.pos));
                ej::set(j, "speed", ej::num(s.speed));
                ej::set(j, "damage", ej::num(s.dmg));
            }
            ej::push(ss, j);
        }
        ej::set(o, "shots", ss);
        ej::set(o, "next_shot_id", ej::num(next_shot_id));
        Value ts = ej::arr();
        for (const Tornado& t : tornadoes) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(t.id));
            ej::set(j, "owner", ej::num(t.owner));
            ej::set(j, "x", ej::num(t.x));
            ej::set(j, "y", ej::num(t.y));
            ej::set(j, "kind", ej::str(tornado_kind_name(t.kind)));
            ej::set(j, "start", ej::num(t.t0));
            ej::set(j, "end", ej::num(t.end));
            ej::set(j, "next_move", ej::num(t.next_move));
            ej::set(j, "heading", t.heading >= 0 ? ej::str(dir_name(t.heading)) : Value::make_null());
            ej::set(j, "dir", ej::str(dir_name(t.dir)));
            ej::push(ts, j);
        }
        ej::set(o, "tornadoes", ts);
        ej::set(o, "next_tornado_id", ej::num(next_tornado_id));
        Value rs = ej::arr();
        for (const Rain& r : rains) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(r.id));
            ej::set(j, "owner", ej::num(r.owner));
            ej::set(j, "x", ej::num(r.x));
            ej::set(j, "y", ej::num(r.y));
            ej::set(j, "start", ej::num(r.t0));
            ej::set(j, "end", ej::num(r.end));
            ej::push(rs, j);
        }
        ej::set(o, "rains", rs);
        ej::set(o, "next_rain_id", ej::num(next_rain_id));
        Value tw = ej::arr();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (cell(x, y).t == TOWER) {
                    const Cell& c = cell(x, y);
                    ej::push(tw, ej::int_array({x, y, c.hp, c.hit_by, c.hit_fx, c.hit_fy}));
                }
        ej::set(o, "towers", tw);
        Value ring = ej::obj();
        ej::set(ring, "layer", ej::num(ring_layer));
        ej::set(ring, "next_tick", ej::num(ring_layer <= last_ring_layer() ? ring_tick(ring_layer) : -1));
        ej::set(o, "ring", ring);
        Value orb = ej::obj();
        ej::set(orb, "x", ej::num(orb_x()));
        ej::set(orb, "y", ej::num(orb_y()));
        ej::set(orb, "here", ej::boolean(orb_here));
        ej::set(orb, "next_tick", ej::num(orb_here ? -1 : orb_next));
        ej::set(o, "orb", orb);
        ej::set(o, "team_out", ej::int_array(team_out));
        ej::set(o, "elim_order", ej::int_array(elim_order));
        return o;
    }

    Value observation(int seat) const {
        Value o = state_json();
        ej::set(o, "you", ej::num(seat));
        ej::set(o, "team", ej::num(players[static_cast<size_t>(seat)].team));
        return o;
    }

    // Rebuild the state from an observation, for programs that simulate ahead. The rules must be set first
    // (R = Rules::from_json(init rules)). Kill-credit tie draws use `match_seed` (the seed from the init line).
    void load_observation(const Value& o, uint64_t match_seed = 0) {
        seed = match_seed;
        tick = static_cast<int>(o.get_int("tick", 0));
        w = static_cast<int>(o.get_int("w", R.w));
        h = static_cast<int>(o.get_int("h", R.h));
        cells.assign(static_cast<size_t>(w * h), Cell{});
        const Value& rows = path_value(o, "terrain");
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) cell(x, y).t = static_cast<uint8_t>(terrain_from(rows.arr_val[static_cast<size_t>(y)].str_val[static_cast<size_t>(x)]));
        for (const Value& f : path_value(o, "fires").arr_val) {
            Cell& c = cell(static_cast<int>(f.arr_val[0].num_val), static_cast<int>(f.arr_val[1].num_val));
            c.burn = static_cast<int>(f.arr_val[2].num_val);
            c.age = static_cast<int>(f.arr_val[3].num_val);
            c.owner = static_cast<int>(f.arr_val[4].num_val);
        }
        for (const Value& p : path_value(o, "puddles").arr_val)
            cell(static_cast<int>(p.arr_val[0].num_val), static_cast<int>(p.arr_val[1].num_val)).puddle = static_cast<int>(p.arr_val[2].num_val);
        if (const Value* iv = o.find("ice"))
            for (const Value& p : iv->arr_val)
                cell(static_cast<int>(p.arr_val[0].num_val), static_cast<int>(p.arr_val[1].num_val)).ice = static_cast<int>(p.arr_val[2].num_val);
        if (const Value* wv = o.find("walls"))
            for (const Value& p : wv->arr_val)
                cell(static_cast<int>(p.arr_val[0].num_val), static_cast<int>(p.arr_val[1].num_val)).wall = static_cast<int>(p.arr_val[2].num_val);
        players.clear();
        for (const Value& j : path_value(o, "players").arr_val) {
            Player p;
            p.seat = static_cast<int>(j.get_int("seat"));
            p.team = static_cast<int>(j.get_int("team"));
            p.slot = static_cast<int>(j.get_int("slot"));
            p.x = static_cast<int>(j.get_int("x"));
            p.y = static_cast<int>(j.get_int("y"));
            p.from_x = p.x;
            p.from_y = p.y;
            p.hp = static_cast<int>(j.get_int("hp"));
            p.alive = j.get_bool("alive");
            p.nslots = 0;
            for (const Value& one : path_value(j, "slots").arr_val) {
                if (p.nslots >= MAX_SLOTS) break;
                p.slot_el[p.nslots] = el_from(one.get_string("el"));
                p.slot_en[p.nslots] = static_cast<int>(one.get_int("energy"));
                p.nslots += 1;
            }
            p.stun = static_cast<int>(j.get_int("stun"));
            p.root = static_cast<int>(j.get_int("root", 0));
            p.wet = static_cast<int>(j.get_int("wet", 0));
            p.burning = static_cast<int>(j.get_int("burning", 0));
            p.burn_owner = static_cast<int>(j.get_int("burn_owner", -1));
            p.pit_safe = static_cast<int>(j.get_int("pit_safe", 0));
            p.cd = static_cast<int>(j.get_int("cd"));
            p.move_cd = static_cast<int>(j.get_int("move_cd"));
            const Value* dv = j.find("draw");
            if (dv && dv->is_object()) {
                p.chan_el = el_from(dv->get_string("el"));
                p.chan_start = static_cast<int>(dv->get_int("start"));
            }
            const Value* gv = j.find("charge");
            if (gv && gv->is_object()) {
                p.charging = true;
                p.charge = static_cast<int>(gv->get_int("level"));
                p.charge_start = static_cast<int>(gv->get_int("start"));
            }
            p.last_enemy = static_cast<int>(j.get_int("last_enemy", -1));
            p.last_enemy_tick = static_cast<int>(j.get_int("last_enemy_tick", -1000000));
            p.kills = static_cast<int>(j.get_int("kills"));
            p.dealt = static_cast<int>(j.get_int("dealt"));
            players.push_back(p);
        }
        shots.clear();
        next_shot_id = 0;
        for (const Value& j : path_value(o, "shots").arr_val) {
            Shot s;
            s.id = static_cast<int>(j.get_int("id"));
            s.el = el_from(j.get_string("el"));
            s.skill = skill_from(j.get_string("skill", "fireball"));
            s.owner = static_cast<int>(j.get_int("owner"));
            s.pos = static_cast<int>(j.get_int("pos", 0));
            s.speed = static_cast<int>(j.get_int("speed", 0));
            s.dmg = static_cast<int>(j.get_int("damage", 0));
            const Value& from = path_value(j, "from");
            s.x0 = static_cast<int>(from.arr_val[0].num_val);
            s.y0 = static_cast<int>(from.arr_val[1].num_val);
            s.x = static_cast<int>(j.get_int("x"));
            s.y = static_cast<int>(j.get_int("y"));
            s.t0 = static_cast<int>(j.get_int("cast_tick"));
            s.t1 = static_cast<int>(j.get_int("land_tick"));
            shots.push_back(s);
            next_shot_id = std::max(next_shot_id, s.id + 1);
        }
        next_shot_id = std::max(next_shot_id, static_cast<int>(o.get_int("next_shot_id", 0)));
        tornadoes.clear();
        next_tornado_id = static_cast<int>(o.get_int("next_tornado_id", 0));
        if (const Value* tv = o.find("tornadoes"))
            for (const Value& j : tv->arr_val) {
                Tornado t;
                t.id = static_cast<int>(j.get_int("id"));
                t.owner = static_cast<int>(j.get_int("owner"));
                t.x = t.px = static_cast<int>(j.get_int("x"));
                t.y = t.py = static_cast<int>(j.get_int("y"));
                t.kind = tornado_kind_from(j.get_string("kind"));
                t.t0 = static_cast<int>(j.get_int("start"));
                t.end = static_cast<int>(j.get_int("end"));
                t.next_move = static_cast<int>(j.get_int("next_move"));
                t.dir = std::max(0, dir_from(j.get_string("dir", "N")));
                const Value* hv = j.find("heading");
                t.heading = hv && hv->is_string() ? dir_from(hv->str_val) : -1;
                tornadoes.push_back(t);
                next_tornado_id = std::max(next_tornado_id, t.id + 1);
            }
        rains.clear();
        next_rain_id = static_cast<int>(o.get_int("next_rain_id", 0));
        if (const Value* rv = o.find("rains"))
            for (const Value& j : rv->arr_val) {
                Rain r;
                r.id = static_cast<int>(j.get_int("id"));
                r.owner = static_cast<int>(j.get_int("owner"));
                r.x = static_cast<int>(j.get_int("x"));
                r.y = static_cast<int>(j.get_int("y"));
                r.t0 = static_cast<int>(j.get_int("start"));
                r.end = static_cast<int>(j.get_int("end"));
                rains.push_back(r);
                next_rain_id = std::max(next_rain_id, r.id + 1);
            }
        if (const Value* tw = o.find("towers"))
            for (const Value& t : tw->arr_val) {
                Cell& c = cell(static_cast<int>(t.arr_val[0].num_val), static_cast<int>(t.arr_val[1].num_val));
                c.hp = static_cast<int>(t.arr_val[2].num_val);
                if (t.arr_val.size() >= 6) {
                    c.hit_by = static_cast<int>(t.arr_val[3].num_val);
                    c.hit_fx = static_cast<int>(t.arr_val[4].num_val);
                    c.hit_fy = static_cast<int>(t.arr_val[5].num_val);
                }
            }
        ring_layer = static_cast<int>(path_value(o, "ring").get_int("layer"));
        orb_here = path_value(o, "orb").get_bool("here");
        orb_next = static_cast<int>(path_value(o, "orb").get_int("next_tick"));
        team_out.clear();
        for (const Value& t : path_value(o, "team_out").arr_val) team_out.push_back(static_cast<int>(t.num_val));
        elim_order.clear();
        if (const Value* eo = o.find("elim_order"))
            for (const Value& t : eo->arr_val) elim_order.push_back(static_cast<int>(t.num_val));
        finished = false;
        const int n = static_cast<int>(players.size());
        dmg_to.assign(static_cast<size_t>(n * n), 0);
        if (const Value* dm = o.find("damage_to"))
            for (int v = 0; v < n && v < static_cast<int>(dm->arr_val.size()); ++v)
                for (int a = 0; a < n && a < static_cast<int>(dm->arr_val[static_cast<size_t>(v)].arr_val.size()); ++a)
                    dmg_to[static_cast<size_t>(v * n + a)] = static_cast<int>(dm->arr_val[static_cast<size_t>(v)].arr_val[static_cast<size_t>(a)].num_val);
        events.clear();
    }

    // ---- replay frame (what the viewer draws; explicit, the viewer computes nothing) ------------------------

    Value frame(bool first) const {
        Value f = ej::obj();
        ej::set(f, "tick", ej::num(tick));
        if (first) {
            ej::set(f, "tickRate", ej::num(R.tick_rate));
            ej::set(f, "w", ej::num(w));
            ej::set(f, "h", ej::num(h));
            ej::set(f, "map", ej::str(R.map_id));
            ej::set(f, "teams", ej::num(R.team_count));
            ej::set(f, "teamSize", ej::num(R.team_size));
            ej::set(f, "hp", ej::num(R.hp));
            ej::set(f, "slots", ej::num(R.slot_cap));
            ej::set(f, "energyCap", ej::num(R.energy_cap));
            ej::set(f, "ringStart", ej::num(R.ring_start));
            ej::set(f, "ringEvery", ej::num(R.ring_every));
            ej::set(f, "orbX", ej::num(orb_x()));
            ej::set(f, "orbY", ej::num(orb_y()));
            ej::set(f, "orbEvery", ej::num(R.orb_every));
            ej::set(f, "orbHp", ej::num(R.orb_hp));
            ej::set(f, "maxHp", ej::num(R.orb_max_hp));
            ej::set(f, "maxTicks", ej::num(R.max_ticks));
            ej::set(f, "decisionTicks", ej::num(R.decision_ticks));
            ej::set(f, "drawPerTick", ej::num(R.draw_per_tick));
            ej::set(f, "flameRange", ej::num(R.flame_range));
            ej::set(f, "spearMax", ej::num(R.spear_max));
            ej::set(f, "frozenTicks", ej::num(R.frozen_ticks));
            ej::set(f, "wallTicks", ej::num(R.wall_ticks));
            ej::set(f, "rootTicks", ej::num(R.root_ticks));
            ej::set(f, "tornadoMove", ej::num(R.tornado_move));
            ej::set(f, "tornadoRadius", ej::num(R.tornado_radius));
            ej::set(f, "tornadoTicks", ej::num(R.tornado_ticks));
            ej::set(f, "pitStun", ej::num(R.pit_stun));
            ej::set(f, "pitSafeTicks", ej::num(R.pit_safe_ticks));
            ej::set(f, "rainRadius", ej::num(R.rain_radius));
            ej::set(f, "towerHp", ej::num(R.tower_hp));
            ej::set(f, "wetTicks", ej::num(R.wet_ticks));
            ej::set(f, "burnTicks", ej::num(R.burning_ticks));
            ej::set(f, "spreadAfter", ej::num(R.spread_after));
            ej::set(f, "boltDelay", ej::num(R.bolt_delay));
        }
        std::string terr(cells.size(), '.'), fx(cells.size(), '0'), ice(cells.size(), '0');
        for (size_t i = 0; i < cells.size(); ++i) {
            const Cell& c = cells[i];
            char t = terrain_char(c.t);
            if (c.puddle > 0) t = c.t == GRASS ? ';' : c.t == ASH ? 'c' : c.t == RUBBLE ? 'r' : 'o';
            terr[i] = t;
            char e = '0';
            if (c.steam > 0) e = 's';
            if (c.burn > 0) e = c.age < R.spread_after ? '1' : (c.burn <= 10 ? '3' : '2');
            if (c.zap > 0) e = 'z';
            fx[i] = e;
            // ice layer: f frozen surface, g frozen and melting within 10 ticks, w ice wall, x wall melting soon
            if (c.wall > 0) ice[i] = c.wall <= 10 ? 'x' : 'w';
            else if (c.ice > 0) ice[i] = c.ice <= 10 ? 'g' : 'f';
        }
        ej::set(f, "terrain", ej::str(terr));
        ej::set(f, "fx", ej::str(fx));
        ej::set(f, "ice", ej::str(ice));
        Value ps = ej::arr();
        for (const Player& p : players) {
            Value j = ej::obj();
            ej::set(j, "s", ej::num(p.seat));
            ej::set(j, "t", ej::num(p.team));
            ej::set(j, "x", ej::num(p.x));
            ej::set(j, "y", ej::num(p.y));
            ej::set(j, "ox", ej::num(p.from_x));
            ej::set(j, "oy", ej::num(p.from_y));
            ej::set(j, "ms", ej::num(p.move_start));
            ej::set(j, "ml", ej::num(p.move_len));
            ej::set(j, "hp", ej::num(p.hp));
            ej::set(j, "a", ej::num(p.alive ? 1 : 0));
            ej::set(j, "dt", ej::num(p.died_tick));
            ej::set(j, "st", ej::num(p.stun));
            ej::set(j, "rt", ej::num(p.root));
            ej::set(j, "wt", ej::num(p.wet));
            ej::set(j, "bn", ej::num(p.burning));
            ej::set(j, "ps", ej::num(p.pit_safe));
            ej::set(j, "ch", ej::num(p.chan_el));
            Value sl = ej::arr();
            for (int i = 0; i < p.nslots; ++i) ej::push(sl, ej::int_array({p.slot_el[i], p.slot_en[i]}));
            ej::set(j, "sl", sl);
            ej::set(j, "cg", ej::num(p.charging ? p.charge : -1));
            if (p.flame_tick >= tick - R.decision_ticks && p.flame_tick >= 0)
                ej::set(j, "fl", ej::int_array({p.flame_dir, p.flame_len, p.flame_tick, p.flame_first}));
            ej::set(j, "cd", ej::num(p.cd));
            ej::set(j, "face", ej::str(dir_name(p.face)));
            ej::set(j, "act", ej::str(p.act));
            ej::set(j, "el", p.act_el >= 0 ? ej::str(el_name(p.act_el)) : Value::make_null());
            ej::set(j, "k", ej::num(p.kills));
            ej::push(ps, j);
        }
        ej::set(f, "players", ps);
        Value ss = ej::arr();
        for (const Shot& s : shots) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(s.id));
            ej::set(j, "el", ej::str(el_name(s.el)));
            ej::set(j, "sk", ej::str(skill_name(s.skill)));
            ej::set(j, "o", ej::num(s.owner));
            if (s.skill == SK_SPEAR) {
                ej::set(j, "pos", ej::num(s.pos));
                ej::set(j, "sp", ej::num(s.speed));
            }
            ej::set(j, "x0", ej::num(s.x0));
            ej::set(j, "y0", ej::num(s.y0));
            ej::set(j, "x", ej::num(s.x));
            ej::set(j, "y", ej::num(s.y));
            ej::set(j, "t0", ej::num(s.t0));
            ej::set(j, "t1", ej::num(s.t1));
            ej::push(ss, j);
        }
        ej::set(f, "shots", ss);
        ej::set(f, "ring", ej::num(ring_layer));
        ej::set(f, "ringNext", ej::num(ring_layer <= last_ring_layer() ? ring_tick(ring_layer) : -1));
        ej::set(f, "orb", ej::num(orb_here ? 1 : 0));
        ej::set(f, "orbNext", ej::num(orb_here ? -1 : orb_next));
        Value ts = ej::arr();
        for (const Tornado& t : tornadoes) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(t.id));
            ej::set(j, "o", ej::num(t.owner));
            ej::set(j, "x", ej::num(t.x));
            ej::set(j, "y", ej::num(t.y));
            ej::set(j, "px", ej::num(t.px));
            ej::set(j, "py", ej::num(t.py));
            ej::set(j, "k", ej::str(tornado_kind_name(t.kind)));
            ej::set(j, "t0", ej::num(t.t0));
            ej::set(j, "end", ej::num(t.end));
            ej::set(j, "d", ej::num(t.dir));
            ej::set(j, "hd", ej::num(t.heading));
            ej::set(j, "nm", ej::num(t.next_move));
            ej::push(ts, j);
        }
        ej::set(f, "tornadoes", ts);
        Value rs = ej::arr();
        for (const Rain& r : rains) {
            Value j = ej::obj();
            ej::set(j, "id", ej::num(r.id));
            ej::set(j, "o", ej::num(r.owner));
            ej::set(j, "x", ej::num(r.x));
            ej::set(j, "y", ej::num(r.y));
            ej::set(j, "t0", ej::num(r.t0));
            ej::set(j, "end", ej::num(r.end));
            ej::push(rs, j);
        }
        ej::set(f, "rains", rs);
        Value tw = ej::arr();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (cell(x, y).t == TOWER) ej::push(tw, ej::int_array({x, y, cell(x, y).hp}));
        ej::set(f, "towers", tw);
        return f;
    }

private:
    std::vector<int> spawn_cells(int ax, int ay, int count, const std::vector<char>& taken) const {
        std::vector<int> out;
        std::vector<char> seen(cells.size(), 0);
        std::vector<int> queue{idx(ax, ay)};
        seen[static_cast<size_t>(idx(ax, ay))] = 1;
        for (size_t head = 0; head < queue.size() && static_cast<int>(out.size()) < count; ++head) {
            int i = queue[head];
            const Cell& c = cells[static_cast<size_t>(i)];
            if ((c.t == FLOOR || c.t == GRASS) && !taken[static_cast<size_t>(i)]) out.push_back(i);
            int x = i % w, y = i / w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!inside(nx, ny) || seen[static_cast<size_t>(idx(nx, ny))]) continue;
                int t = cell(nx, ny).t;
                if (t != FLOOR && t != GRASS) continue;
                seen[static_cast<size_t>(idx(nx, ny))] = 1;
                queue.push_back(idx(nx, ny));
            }
        }
        return out;
    }
};

}  // namespace elem
