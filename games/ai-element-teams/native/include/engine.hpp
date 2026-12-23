// AI Element Arena engine. The rules version and parameters come from game/rules.json.
//
// One header shared by the referee, the sparring bots and the players' programs, so a program can load an
// observation into an Engine and simulate ahead with exactly the referee's rules. Integer-only, no randomness in
// combat formulas. The seed determines default team corners, the opening, resolution order and tie breaks.
//
// Coordinates: x grows to the right, y grows downwards, cell index = y * w + x. Directions N, E, S, W.
// Distances: "cheb" is the Chebyshev distance max(|dx|, |dy|).
//
// One tick, in this order (see docs/DESIGN.md and workspace/RULES.md):
//   0. timers: cast cooldown, move cooldown and stun each go down by 1 (not below 0)
//   1. decisions (only on decision ticks): move intent, draw channel, spear charge, casts
//   2. retire side orbs on this tick's ring, move, then spawn and collect the middle and side orbs
//   3. channels: draws gain energy, spear charges grow
//   4. direct skills: ice shields, gusts, water jets (knockback), freezes, chain lightning, flames, flying spears,
//      tornadoes, then rain
//   5. flying balls vs ice walls, then landing shots: water splashes, then ice balls, then fireballs, then lightning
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
#include <cmath>
#include <cstdint>
#include <memory>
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
    C_SURGE = 16, C_WATERBALL = 17, C_SHATTER = 18, CAUSE_COUNT = 19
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
        case C_SHATTER: return "shatter";
        case C_ICEBALL: return "iceball";
        case C_GUST: return "gust";
        case C_TORNADO: return "tornado";
        case C_CHAIN: return "chain";
        case C_COLLAPSE: return "collapse";
        case C_BURNING: return "burning";
        case C_FALL: return "fall";
        case C_SURGE: return "surge";
        case C_WATERBALL: return "waterball";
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
    int board_bits = 0;  // absent in older rules
    int board_max() const {
        return team_size > 1 && board_bits > 0 && board_bits <= 31 ? static_cast<int>((1u << board_bits) - 1) : 0;
    }
    bool valid_signal(const Value& word) const {
        return board_max() && word.is_number() && word.num_val >= 0 && word.num_val <= board_max()
               && std::trunc(word.num_val) == word.num_val;
    }
    // Team rules configured in game/rules.json (teams.friendly_fire / teams.mates_yield).
    bool friendly_fire = true;  // teams.friendly_fire false: teammates' attacks do no damage and do not stun
    bool mates_yield = false;   // teams.mates_yield true: teammates never block each other, see move_phase
    int hp = 120, move_ticks = 3, water_move_ticks = 5;
    int slot_cap = 3, energy_cap = 12;
    int start_n = 0, start_el[MAX_SLOTS] = {}, start_en[MAX_SLOTS] = {};  // what a match can start with ...
    int start_draw = 3;                                                   // ... and how many of them it does
    int draw_reach = 1, draw_per_tick = 1;
    int cast_cooldown = 6;
    int range[EL_COUNT] = {6, 6, 7, 6, 4};  // fireball, waterball, strike, freeze, tornado
    int speed[EL_COUNT] = {1, 1, 0, 1, 0};  // an ice ball flies on at the water ball's speed
    int cost[EL_COUNT] = {4, 6, 5, 3, 6};   // energy of a fireball, waterball, strike, shield, tornado
    int flame_range = 4, flame_cost = 1, flame_damage = 2, flame_cooldown = 2;
    int jet_range = 5, jet_cost = 2, jet_damage = 3, jet_push = 2, jet_impact = 4, jet_cooldown = 2, jet_wet = 30;
    int freeze_cells = 2, frozen_ticks = 60, melt_puddle = 60, freeze_damage = 0, root_ticks = 10, root_safe_ticks = 15;
    int shatter_damage = 12, ice_ball_damage = 20, ice_ball_radius = 1;
    int wall_ticks = 35;
    bool shield_blocks_balls = true;
    int gust_max = 6, gust_impact = 6, gust_radius_base = 1, gust_radius_step = 3, gust_cooldown = 4;
    int gust_block_fireball = 2, gust_block_waterball = 3, gust_block_jet = 2, gust_block_flame = 2;
    int tornado_ticks = 40, tornado_move = 3, tornado_damage = 3;
    int tornado_fire_damage = 6, steer_cost = 1, tornado_radius = 1, storm_damage = 8, storm_stun = 0, storm_radius = 1;
    int rain_cost = 6, rain_range = 6, rain_radius = 2, rain_ticks = 50, rain_delay = 4;
    int chain_cost = 6, chain_range = 5, chain_damage = 10, chain_decay = 75, chain_jump = 3, chain_hops = 3;
    int tower_hp = 35, tower_burn = 2, tower_fall = 5, tower_fall_width = 3, collapse_damage = 50, collapse_stun = 4;
    int wet_ticks = 30, burning_ticks = 30, burning_dpt = 1;  // player status effects
    int dry_reach = 1;                                        // standing this close to a brazier dries
    int pit_damage = 50, pit_stun = 4, pit_safe_ticks = 20;   // falling into a pit
    int gust_cut = 10, steer_refill = 10;                     // tornado ticks an enemy gust takes off per power, a steer adds
    int tornado_push_safe_ticks = 5, steer_range = 6;
    int fire_radius = 1, freeze_delay = 3;
    int spear_min = 2, spear_max = 8, spear_cost = 1, spear_range_base = 6, spear_range_per = 1;
    int spear_damage_base = 4, spear_damage_per = 5, spear_speed_base = 1, spear_speed_step = 2, spear_stun = 0;
    int fire_hit_damage = 12, floor_burn = 12, grass_burn = 40, wood_burn = 80, spread_after = 6, fire_dpt = 3;
    int water_radius = 2, puddle_ticks = 100;
    int water_hit_damage = 8, water_splash_damage = 4, water_push = 1, water_push_radius = 1, water_impact = 4;
    int bolt_delay = 6, strike_damage = 30, strike_stun = 2, zap_damage = 30, zap_stun = 2, zap_stun_max_dist = 6;
    int paralysis_safe_ticks = 15;
    int ring_start = 100, ring_every = 100, ring_dpt = 8;
    int gap_first = 0, gap_last = 0;  // 1-based ring numbers, both zero for legacy rules
    int orb_first = 80, orb_every = 120, orb_hp = 30, orb_max_hp = 220;  // the orb in the middle
    int credit_window = 50;
    int steam_ticks = 12, zap_ticks = 4;

    std::string map_id;
    int w = 0, h = 0;
    std::vector<std::string> rows;
    std::vector<std::pair<int, int>> anchors;
    bool shuffle_spawns = false;
    std::vector<int> deployment_order;
    std::vector<std::vector<int>> deployment_cells;  // flat map indices, by team then slot
    std::vector<std::pair<int, int>> side_orbs;

    struct GapPlan {
        std::vector<std::string> rows;
        int reach, first, last;
        std::vector<std::vector<std::array<int, 3>>> rings;  // [ring] -> (x, y, element)
    };
    std::shared_ptr<const GapPlan> gap_plan;  // shared by forward simulations

    // Analyze the initial map only. A fixed source is useful until its last adjacent
    // walkable tile becomes magma. Count rings instead of seconds so timing can vary.
    void prepare_gap_supply() {
        if (gap_first <= 0 || gap_last < gap_first || w != h || w % 2 == 0) {
            gap_plan.reset();
            return;
        }
        if (gap_plan && gap_plan->reach == draw_reach && gap_plan->first == gap_first &&
            gap_plan->last == gap_last && gap_plan->rows == rows) return;
        const int mid = w / 2;
        auto plan = std::make_shared<GapPlan>();
        plan->rows = rows;
        plan->reach = draw_reach;
        plan->first = gap_first;
        plan->last = gap_last;
        plan->rings.resize(static_cast<size_t>(mid + 1));
        auto walkable = [&](int x, int y) {
            int t = terrain_from(rows[y][x]);
            return t == FLOOR || t == GRASS || t == LAKE || t == ASH || t == RUBBLE;
        };
        auto fixed = [&](int x, int y) {
            int t = terrain_from(rows[y][x]);
            return t == WALL || t == BRAZIER || t == PYLON || t == VENT || t == CRYSTAL;
        };
        int last_bolt = 0, last_wind = 0;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            if (!walkable(x, y)) continue;
            int at = 1 + std::min({x, y, w - 1 - x, h - 1 - y});
            for (int v = std::max(0, y - draw_reach); v <= std::min(h - 1, y + draw_reach); ++v)
                for (int u = std::max(0, x - draw_reach); u <= std::min(w - 1, x + draw_reach); ++u) {
                    if (rows[v][u] == 'P') last_bolt = std::max(last_bolt, at);
                    if (rows[v][u] == 'V') last_wind = std::max(last_wind, at);
                }
        }
        for (int p = gap_first; p <= std::min(mid, gap_last); ++p) {
            int missing[2], n = 0;
            if (last_bolt <= p) missing[n++] = BOLT;
            if (last_wind <= p) missing[n++] = WIND;
            if (!n) continue;
            // Choose one or two points on the north edge. Score in half-cell units,
            // keeping the leftmost solution in a tie, then rotate clockwise.
            int right = w - 1 - p, radius = mid + 1 - p;
            std::vector<std::pair<int, int>> options;
            for (int x = p; x <= right; ++x) {
                if (fixed(x, p - 1)) continue;
                int count = 0;
                for (int u = std::max(x - 1, p); u <= std::min(x + 1, right); ++u)
                    if (walkable(u, p)) ++count;
                if (count) options.emplace_back(x, 20 * std::min(2, count));
            }
            int best = INT_MIN, xs[2] = {};
            for (auto [x, a] : options) {
                int score = a - std::abs(2 * (x - mid) + (n - 1) * radius);
                if (n == 1) {
                    if (score > best) { best = score; xs[0] = x; }
                    continue;
                }
                for (auto [b, weight] : options) {
                    if (b - x < 3 || (x <= p + 1 && b >= right - 1)) continue;
                    int total = score + weight - std::abs(2 * (b - mid) - radius);
                    if (total > best) { best = total; xs[0] = x; xs[1] = b; }
                }
            }
            if (best == INT_MIN) continue;
            for (int j = 0; j < n; ++j) {
                int x = xs[j], y = p - 1;
                for (int side = 0; side < 4; ++side) {
                    if (!fixed(x, y)) plan->rings[p].push_back({x, y, missing[j]});
                    int nx = w - 1 - y;
                    y = x;
                    x = nx;
                }
            }
        }
        gap_plan = std::move(plan);
    }

    int seat_count() const { return team_count * team_size; }
    bool corner_teams() const { return team_size > 1 && (team_count == 2 || team_count == 4); }
    int anchor_index(int corner) const { return corner * static_cast<int>(anchors.size()) / team_count; }

    // Rotate between openings and advance each opening one more corner on its next cycle.
    std::vector<int> spawn_order(uint64_t match_seed) const {
        if (!deployment_order.empty()) return deployment_order;
        int offset = 0;
        if (shuffle_spawns && corner_teams()) {
            int cycle = 1;
            for (int i = 1; i <= std::min(start_n, start_draw); ++i)
                cycle = cycle * (start_n - i + 1) / i;
            offset = static_cast<int>((match_seed % cycle + (match_seed / cycle) % team_count) % team_count);
            for (unsigned char c : map_id) offset = (offset + c) % team_count;
        }
        std::vector<int> order;
        for (int t = 0; t < team_count; ++t) order.push_back((t + offset) % team_count);
        return order;
    }

    static int deployment_index(const Value& v, int bound) {
        if (!v.is_number() || !(v.num_val >= 0 && v.num_val < bound) || std::floor(v.num_val) != v.num_val)
            throw std::runtime_error("rules: invalid deployment index");
        return static_cast<int>(v.num_val);
    }

    std::vector<int> parse_order(const Value& v) const {
        if (!v.is_array() || v.arr_val.size() != static_cast<size_t>(team_count))
            throw std::runtime_error("rules: invalid spawn order length");
        std::vector<int> order;
        for (const Value& value : v.arr_val) {
            int corner = deployment_index(value, team_count);
            if ((!corner_teams() && corner != static_cast<int>(order.size())) ||
                std::find(order.begin(), order.end(), corner) != order.end())
                throw std::runtime_error("rules: invalid spawn permutation");
            order.push_back(corner);
        }
        return order;
    }

    void read_deployment(const Value& d) {
        deployment_order = parse_order(path_value(d, "order"));
        const Value& cells = path_value(d, "cells");
        if (d.obj_val.size() != 2 || !cells.is_array() || cells.arr_val.size() != deployment_order.size())
            throw std::runtime_error("rules: invalid deployment");
        deployment_cells.resize(deployment_order.size());
        std::vector<char> used(static_cast<size_t>(w * h), 0);
        for (size_t t = 0; t < deployment_order.size(); ++t) {
            const Value& team = cells.arr_val[t];
            if (team.is_null()) continue;
            if (!corner_teams() || !team.is_array() || team.arr_val.size() != static_cast<size_t>(team_size))
                throw std::runtime_error("rules: invalid team formation");
            auto [ax, ay] = anchors[anchor_index(deployment_order[t])];
            for (const Value& point : team.arr_val) {
                if (!point.is_array() || point.arr_val.size() != 2)
                    throw std::runtime_error("rules: invalid deployment point");
                int x = deployment_index(point.arr_val[0], w), y = deployment_index(point.arr_val[1], h);
                int terrain = terrain_from(rows[y][x]);
                int i = y * w + x;
                if (std::abs(x - ax) > 1 || std::abs(y - ay) > 1 || (terrain != FLOOR && terrain != GRASS) || used[i])
                    throw std::runtime_error("rules: illegal deployment cell");
                used[i] = 1;
                deployment_cells[t].push_back(i);
            }
        }
    }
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
    int zap_damage_at(int base, int dist) const {
        if (base <= 0) return 0;
        const int band = dist <= 3 ? 0 : (dist - 1) / 3;
        const int pct = std::max(20, 100 - 20 * band);
        return std::max(1, base * pct / 100);
    }
    int zap_stun_at(int dist) const { return dist <= zap_stun_max_dist ? zap_stun : 0; }

    static Rules from_json(const Value& v) {
        Rules r;
        if (const Value* ver = v.find("version")) r.version = ver->is_string() ? ver->str_val : "";
        r.tick_rate = path_int(v, "match.tick_rate");
        r.decision_ticks = path_int(v, "match.decision_ticks");
        r.max_ticks = path_int(v, "match.max_ticks");
        r.team_count = path_int(v, "teams.count");
        r.team_size = path_int(v, "teams.size");
        if (const Value* board = v.find("team_board")) {
            double bits = board->get_number("bits_per_seat", -1);
            if (bits < 0 || bits > 31 || std::trunc(bits) != bits)
                throw std::runtime_error("rules: team_board.bits_per_seat must be an integer in [0,31]");
            r.board_bits = static_cast<int>(bits);
        }
        r.friendly_fire = path_value(v, "teams").get_bool("friendly_fire", true);
        r.mates_yield = path_value(v, "teams").get_bool("mates_yield", false);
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
        r.fire_radius = static_cast<int>(path_value(v, "fire").get_int("radius", 0));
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
        const Value& wv = path_value(v, "water");
        r.water_hit_damage = static_cast<int>(wv.get_int("hit_damage", 0));
        r.water_splash_damage = static_cast<int>(wv.get_int("splash_damage", 0));
        r.water_push = static_cast<int>(wv.get_int("push", 0));
        r.water_push_radius = static_cast<int>(wv.get_int("push_radius", 1));
        r.water_impact = static_cast<int>(wv.get_int("impact_per_cell", r.jet_impact));
        r.range[BOLT] = path_int(v, "bolt.range");
        r.bolt_delay = path_int(v, "bolt.delay_ticks");
        r.strike_damage = path_int(v, "bolt.strike_damage");
        r.strike_stun = path_int(v, "bolt.strike_stun_ticks");
        r.zap_damage = path_int(v, "bolt.zap_damage");
        r.zap_stun = path_int(v, "bolt.zap_stun_ticks");
        r.paralysis_safe_ticks = static_cast<int>(path_value(v, "bolt").get_int("paralysis_safe_ticks", 0));
        r.zap_stun_max_dist = static_cast<int>(path_value(v, "bolt").get_int("zap_stun_max_dist", 6));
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
        r.freeze_delay = static_cast<int>(path_value(v, "ice.freeze").get_int("delay_ticks", 0));
        r.freeze_cells = path_int(v, "ice.freeze.cells_per_energy");
        r.frozen_ticks = path_int(v, "ice.frozen_ticks");
        r.melt_puddle = path_int(v, "ice.melt_puddle_ticks");
        r.freeze_damage = path_int(v, "ice.freeze_damage");
        r.root_ticks = path_int(v, "ice.root_ticks");
        const Value& iv = path_value(v, "ice");
        r.root_safe_ticks = static_cast<int>(iv.get_int("root_safe_ticks", 0));
        r.shatter_damage = static_cast<int>(iv.get_int("shatter_damage", 0));
        r.ice_ball_damage = path_int(v, "ice.ball_damage");
        r.ice_ball_radius = static_cast<int>(iv.get_int("ball_radius", r.water_radius));
        r.wall_ticks = path_int(v, "ice.shield.wall_ticks");
        r.shield_blocks_balls = path_value(v, "ice.shield").get_bool("blocks_balls", true);
        r.gust_max = path_int(v, "wind.gust.max_power");
        r.gust_impact = path_int(v, "wind.gust.impact_per_cell");
        r.gust_radius_base = path_int(v, "wind.gust.radius_base");
        r.gust_radius_step = path_int(v, "wind.gust.radius_step");
        const Value& wg = path_value(v, "wind.gust");
        r.gust_cooldown = static_cast<int>(wg.get_int("cooldown_ticks", r.cast_cooldown));
        r.gust_block_fireball = static_cast<int>(wg.get_int("block_fireball", r.cost[FIRE]));
        r.gust_block_waterball = static_cast<int>(wg.get_int("block_waterball", r.cost[WATER]));
        r.gust_block_jet = static_cast<int>(wg.get_int("block_jet", r.jet_cost));
        r.gust_block_flame = static_cast<int>(wg.get_int("block_flame", 2 * r.flame_cost));
        r.range[WIND] = path_int(v, "wind.tornado.range");
        r.cost[WIND] = path_int(v, "wind.tornado.cost");
        r.tornado_ticks = path_int(v, "wind.tornado.ticks");
        r.tornado_move = path_int(v, "wind.tornado.move_ticks");
        r.tornado_damage = path_int(v, "wind.tornado.damage");
        r.tornado_fire_damage = path_int(v, "wind.tornado.fire_damage");
        r.steer_cost = path_int(v, "wind.tornado.steer_cost");
        r.tornado_push_safe_ticks = static_cast<int>(path_value(v, "wind.tornado").get_int("push_safe_ticks", 0));
        r.steer_range = static_cast<int>(path_value(v, "wind.tornado").get_int("steer_range", -1));
        r.tornado_radius = path_int(v, "wind.tornado.radius");
        r.storm_damage = path_int(v, "wind.tornado.storm_damage");
        // Keep storm_stun for existing players, but ignore legacy storm_stun_ticks values.
        r.storm_radius = static_cast<int>(path_value(v, "wind.tornado").get_int("storm_radius", 0));
        r.rain_cost = path_int(v, "water.rain.cost");
        r.rain_range = path_int(v, "water.rain.range");
        r.rain_radius = path_int(v, "water.rain.radius");
        r.rain_ticks = path_int(v, "water.rain.ticks");
        r.rain_delay = path_int(v, "water.rain.delay_ticks");
        r.chain_cost = path_int(v, "bolt.chain.cost");
        r.chain_range = path_int(v, "bolt.chain.range");
        r.chain_damage = path_int(v, "bolt.chain.damage");
        r.chain_decay = path_int(v, "bolt.chain.decay_percent");
        r.chain_jump = path_int(v, "bolt.chain.jump");
        r.chain_hops = path_int(v, "bolt.chain.hops");
        r.tower_hp = path_int(v, "tower.hp");
        r.tower_burn = path_int(v, "tower.burn_damage_per_tick");
        r.tower_fall = path_int(v, "tower.fall_length");
        r.tower_fall_width = static_cast<int>(path_value(v, "tower").get_int("fall_width", 1));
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
        if (const Value* gap = path_value(v, "ring").find("gap_supply")) {
            r.gap_first = path_int(*gap, "first");
            r.gap_last = path_int(*gap, "last");
            if (r.gap_first < 1 || r.gap_last < r.gap_first)
                throw std::runtime_error("rules: invalid ring.gap_supply range");
        }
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
        if (const Value* list = m.find("side_orbs")) {
            if (!list->is_array()) throw std::runtime_error("rules: bad side_orbs");
            auto coordinate = [](const Value& v, int bound) {
                if (!v.is_number() || !(v.num_val >= 0 && v.num_val < bound) || std::floor(v.num_val) != v.num_val)
                    throw std::runtime_error("rules: bad side orb coordinate");
                return static_cast<int>(v.num_val);
            };
            for (const Value& a : list->arr_val) {
                if (!a.is_array() || a.arr_val.size() != 2) throw std::runtime_error("rules: bad side orb");
                r.side_orbs.emplace_back(coordinate(a.arr_val[0], r.w), coordinate(a.arr_val[1], r.h));
            }
        }
        r.validate();
        if (const Value* shuffle = path_value(v, "teams").find("shuffle_spawns")) {
            if (!shuffle->is_bool()) throw std::runtime_error("rules: shuffle_spawns must be boolean");
            r.shuffle_spawns = shuffle->bool_val;
        }
        if (const Value* deployment = v.find("deployment")) r.read_deployment(*deployment);
        r.prepare_gap_supply();
        return r;
    }

    void validate() const {
        if (paralysis_safe_ticks < 0) throw std::runtime_error("rules: negative paralysis protection");
        if (tornado_push_safe_ticks < 0 || steer_range < -1 || fire_radius < 0 || fire_radius > 1 || freeze_delay < 0)
            throw std::runtime_error("rules: invalid tornado, fire or freeze parameters");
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
        for (auto [x, y] : side_orbs) {
            if (x < 0 || y < 0 || x >= w || y >= h || (x == w / 2 && y == h / 2) ||
                std::count(side_orbs.begin(), side_orbs.end(), std::make_pair(x, y)) != 1)
                throw std::runtime_error("rules: invalid side orb position");
            int t = terrain_from(rows[y][x]);
            if (t != FLOOR && t != GRASS && t != LAKE) throw std::runtime_error("rules: blocked side orb");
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
        if (water_hit_damage < 0 || water_splash_damage < 0 || water_push < 0 || water_push_radius < 0 || water_impact < 0)
            throw std::runtime_error("rules: bad waterball");
        if (spear_min < 1 || spear_max < spear_min || spear_speed_base < 1 || spear_speed_step < 1 || zap_stun_max_dist < 0)
            throw std::runtime_error("rules: bad spear");
        if (freeze_cells < 1 || frozen_ticks < 1 || melt_puddle < 0 || root_ticks < 0 || root_safe_ticks < 0 ||
            shatter_damage < 0 || ice_ball_radius < 0 || wall_ticks < 1 || jet_wet < 0)
            throw std::runtime_error("rules: bad ice");
        if (gust_max < 1 || gust_impact < 0 || gust_cooldown < 1 || gust_block_fireball < 1 || gust_block_waterball < 1 ||
            gust_block_jet < 1 || gust_block_flame < 1 || tornado_ticks < 1 || tornado_move < 1 || steer_cost < 1 ||
            tornado_radius < 0 || storm_radius < 0)
            throw std::runtime_error("rules: bad wind");
        if (rain_cost < 1 || rain_ticks < 1 || rain_delay < 0 || rain_radius < 0 || chain_cost < 1 || chain_hops < 0 || chain_decay < 0 ||
            tower_hp < 1 || tower_fall < 0 || tower_fall_width < 1 || tower_fall_width > 3)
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
    int paralysis = 0, paralysis_safe = 0;       // guarded lightning only; stun includes longer non-lightning effects
    int root = 0;                                // frozen in place: cannot move or be pushed
    int root_safe = 0;                           // ticks after a root/shatter ends during which the player cannot be re-rooted
    int tornado_push_safe = 0;                   // only blocks displacement, not damage or interruption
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

struct PendingFreeze {
    int seat, x0, y0, x, y, power, t0, due;

    Value json(Value j = ej::obj()) const {
        ej::set(j, "seat", ej::num(seat));
        ej::set(j, "x0", ej::num(x0));
        ej::set(j, "y0", ej::num(y0));
        ej::set(j, "x", ej::num(x));
        ej::set(j, "y", ej::num(y));
        ej::set(j, "power", ej::num(power));
        ej::set(j, "t0", ej::num(t0));
        ej::set(j, "due", ej::num(due));
        return j;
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

// A rain cloud: gathers over its cell until t0, then rains on the cells within radius of it every tick until it ends.
struct Rain {
    int id = 0, owner = 0, x = 0, y = 0, t0 = 0, end = 0;
};

// The air a gust leaves around its caster for the rest of that decision window: it stops flames and jets that would
// enter it and blows away balls and spears inside it. Power must reach the configured block threshold
// for that attack, or the spear's charge.
struct Barrier {
    int owner = 0, x = 0, y = 0, r = 0, power = 0, end = 0;
};

struct Hit {
    int victim, attacker, amount, cause, stun;
    bool can_shatter = false;
};

inline uint64_t splitmix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

struct SideOrb {
    int x, y;
    bool here;
    int next_tick;  // -1 when present or permanently retired
};

class Engine {
public:
    Rules R;
    int tick = 0;
    int w = 0, h = 0;
    std::vector<Cell> cells;
    std::vector<Player> players;
    std::vector<int> team_board;  // by seat; unknown teams are zero in a simulation
    std::vector<Shot> shots;
    int next_shot_id = 0;
    std::vector<PendingFreeze> pending_freezes;
    std::vector<Tornado> tornadoes;
    int next_tornado_id = 0;
    std::vector<Rain> rains;
    int next_rain_id = 0;
    std::vector<Barrier> barriers;  // gust air, lasts within one decision window (never in an observation)
    int ring_layer = 0;
    bool orb_here = false;         // an orb lies on the middle cell
    std::vector<SideOrb> side_orbs;
    int orb_next = 0;              // the tick the next one appears, while there is none
    std::vector<int> team_out;     // tick the team was knocked out, -1 while alive
    std::vector<int> elim_order;   // teams in the order they went out
    std::vector<int> spawn_order;  // team -> physical spawn, clockwise from NW
    bool finished = false;
    std::string end_reason;
    uint64_t seed = 0;
    std::vector<int> dmg_to;       // dmg_to[victim * n + attacker]: damage over the match
    std::vector<Value> events;     // events of the current turn (cleared by turn())

    // ---- set-up -------------------------------------------------------------------------------------------

    void init(const Rules& rules, uint64_t match_seed) {
        R = rules;
        R.prepare_gap_supply();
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
        pending_freezes.clear();
        tornadoes.clear();
        next_tornado_id = 0;
        rains.clear();
        next_rain_id = 0;
        barriers.clear();
        ring_layer = 0;
        orb_here = false;
        orb_next = R.orb_first;
        side_orbs.clear();
        for (auto [x, y] : R.side_orbs) side_orbs.push_back({x, y, false, R.orb_first});
        finished = false;
        end_reason.clear();
        events.clear();
        team_out.assign(static_cast<size_t>(R.team_count), -1);
        elim_order.clear();
        const int n = R.seat_count();
        dmg_to.assign(static_cast<size_t>(n * n), 0);
        players.assign(static_cast<size_t>(n), Player{});
        team_board.assign(players.size(), 0);
        std::vector<char> taken(cells.size(), 0);
        const int anchors = static_cast<int>(R.anchors.size());
        const std::vector<int> opening = R.opening(match_seed);
        spawn_order = R.spawn_order(match_seed);
        for (int t = 0; t < R.team_count; ++t) {
            const int at = R.anchor_index(spawn_order[t]);
            auto a = R.anchors[static_cast<size_t>(at)];
            // the maps repeat every quarter turn and so do their anchors: turning the search with the anchor gives
            // every team the same places, seen from its own corner
            std::vector<int> spots;
            if (!R.deployment_cells.empty()) spots = R.deployment_cells[t];
            if (spots.empty()) spots = spawn_cells(a.first, a.second, R.team_size, at * 4 / anchors, taken);
            if (static_cast<int>(spots.size()) < R.team_size) throw std::runtime_error("map: not enough spawn cells");
            for (int s = 0; s < R.team_size; ++s) {
                if (taken[spots[s]]) throw std::runtime_error("map: overlapping spawns");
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

    const std::vector<std::array<int, 3>>& ring_sources() const {
        static const std::vector<std::array<int, 3>> empty;
        if (!R.gap_plan || static_cast<size_t>(ring_layer) >= R.gap_plan->rings.size()) return empty;
        return R.gap_plan->rings[ring_layer];
    }

    // Only for magma tiles. A supply changes drawing, never the tile or its hazards.
    int magma_source(int x, int y) const {
        if (layer_of(x, y) + 1 == ring_layer)
            for (const auto& s : ring_sources())
                if (s[0] == x && s[1] == y) return s[2];
        return FIRE;
    }

    Value ring_sources_json() const {
        Value out = ej::arr();
        for (const auto& s : ring_sources()) {
            Value point = ej::int_array({s[0], s[1]});
            ej::push(point, ej::str(el_name(s[2])));
            ej::push(out, std::move(point));
        }
        return out;
    }

    bool source_near(int el, int x, int y) const {
        for (int dy = -R.draw_reach; dy <= R.draw_reach; ++dy)
            for (int dx = -R.draw_reach; dx <= R.draw_reach; ++dx) {
                int cx = x + dx, cy = y + dy;
                if (!inside(cx, cy)) continue;
                const Cell& c = cell(cx, cy);
                if (c.t == MAGMA) {
                    if (el == magma_source(cx, cy)) return true;
                    continue;
                }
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
            if (p.paralysis_safe > 0) --p.paralysis_safe;
            if (p.paralysis > 0 && --p.paralysis == 0) p.paralysis_safe = R.paralysis_safe_ticks;
            p.root_safe = std::max(0, p.root_safe - 1);
            if (p.tornado_push_safe > 0) --p.tornado_push_safe;
            if (p.root > 0) {
                p.root -= 1;
                if (p.root == 0 && R.root_safe_ticks > 0) p.root_safe = std::max(p.root_safe, R.root_safe_ticks);
            }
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
                // All inputs are fixed before this phase. Combat never reads the board.
                Value& out = (*eff)[static_cast<size_t>(p.seat)];
                const Value* signal = a.find("signal");
                int word = p.alive && signal && R.valid_signal(*signal) ? static_cast<int>(signal->num_val) : -1;
                if (signal) a.obj_val.erase("signal");
                out = decide(p, a);
                if (word < 0) continue;
                ej::set(out, "signal", ej::num(word));
                int& previous = team_board[static_cast<size_t>(p.seat)];
                if (word == previous) continue;
                previous = word;
                Value e = event("team_signal");
                ej::set(e, "seat", ej::num(p.seat));
                ej::set(e, "team", ej::num(p.team));
                ej::set(e, "slot", ej::num(p.seat % R.team_size));
                ej::set(e, "word", ej::num(word));
                events.push_back(std::move(e));
            }
        }

        // Retire side orbs before movement, even though magma is applied in phase 8.
        for (SideOrb& s : side_orbs) {
            int layer = layer_of(s.x, s.y);
            if (layer <= last_ring_layer() && now >= ring_tick(layer)) {
                s.here = false;
                s.next_tick = -1;
            }
        }
        // 2. movement
        move_phase(now);
        orb_phase(now);
        side_orb_phase(now);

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

        // 5. flying balls vs ice walls, then landing shots: water, then ice balls, then fire, then lightning
        shield_block_balls(now);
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
            ring_layer += 1;
            ej::set(e, "sources", ring_sources_json());
            events.push_back(e);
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

    void side_orb_phase(int now) {
        for (SideOrb& s : side_orbs) {
            if (!s.here) {
                if (s.next_tick < 0 || now < s.next_tick) continue;
                s.here = true;
                s.next_tick = -1;
                Value e = event("side_orb");
                ej::set(e, "x", ej::num(s.x));
                ej::set(e, "y", ej::num(s.y));
                events.push_back(e);
            }
            int seat = player_at(s.x, s.y);
            if (seat < 0) continue;
            Player& p = players[seat];
            for (int i = 0; i < p.nslots; ++i) p.slot_en[i] = R.energy_cap;
            s.here = false;
            s.next_tick = now + R.orb_every;
            Value e = event("side_orb_take");
            ej::set(e, "x", ej::num(s.x));
            ej::set(e, "y", ej::num(s.y));
            ej::set(e, "seat", ej::num(seat));
            events.push_back(e);
        }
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

    // A whole number that fits an int64 (casting a larger double is undefined).
    static bool whole(double d) { return std::abs(d) < 9.2e18 && d == std::trunc(d); }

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
                if (!pv || !pv->is_number() || !whole(pv->num_val) ||
                    pv->num_val < 1 || pv->num_val > R.gust_max)
                    return "bad_power";
                power = static_cast<int>(pv->num_val);
            } else if (!has_tornado(p.seat)) {
                return "no_tornado";
            } else if (R.steer_range >= 0) {
                for (const Tornado& t : tornadoes)
                    if (t.owner == p.seat && cheb(p.x, p.y, t.x, t.y) > R.steer_range) return "out_of_range";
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
                p.cd = R.gust_cooldown;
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
            if (!tv || !tv->is_number() || !whole(tv->num_val))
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
            if (!pv || !pv->is_number() || !whole(pv->num_val) || pv->num_val < 1)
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
            pending_freezes.push_back({p.seat, p.x, p.y, tx, ty, power, tick, tick + R.freeze_delay});
            if (R.freeze_delay) events.push_back(pending_freezes.back().json(event("freeze_cast")));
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
            int md = -1;
            if (k == SK_FLAME) {
                if (const Value* mv = a.find("move")) {
                    md = mv->is_string() ? dir_from(mv->str_val) : -1;
                    if (md < 0) return "bad_direction";
                }
            }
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
                if (md >= 0) {
                    p.intent = md;
                    ej::set(out, "move", ej::str(dir_name(md)));
                }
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

    static bool shatter_cause(int c) {
        switch (c) {
            case C_HIT: case C_STRIKE: case C_ZAP: case C_SPEAR: case C_SURGE:
            case C_CHAIN: case C_JET: case C_ICEBALL: case C_GUST: case C_TORNADO:
            case C_COLLAPSE: case C_FALL: case C_WATERBALL:
                return true;
            default:
                return false;
        }
    }
    void add_hit(std::vector<Hit>& hits, int victim, int attacker, int amount, int cause, int stun) {
        const bool elig = R.shatter_damage > 0 && amount > 0 && shatter_cause(cause) &&
                          players[static_cast<size_t>(victim)].root > 0;
        hits.push_back({victim, attacker, amount, cause, stun, elig});
    }
    bool apply_root(Player& q, int dur) {
        if (dur <= 0) return false;
        if (R.root_safe_ticks > 0 && (q.root > 0 || q.root_safe > 0)) return false;
        q.root = std::max(q.root, dur);
        q.intent = -1;
        return true;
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
                if (apply_root(q, R.root_ticks) || R.freeze_damage > 0) ej::push(victims, ej::num(q.seat));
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
            if (apply_root(q, R.root_ticks) || R.freeze_damage > 0) ej::push(victims, ej::num(q.seat));
        }
    }

    // Where a ball in flight is at tick `now`: cell min(n, (now - t0) * speed) of its line.
    std::pair<int, int> ball_at(const Shot& s, int now) const { return s.at((now - s.t0) * std::max(1, R.speed[s.el])); }

    // Freezes: water balls in flight next to the target become ice balls (now the freezer's); then water connected
    // to the target freezes breadth-first, up to power * cells_per_energy cells, or just the target cell if it is
    // dry ground.
    void freeze_phase(int now, std::vector<Hit>& hits) {
        // A fixed delay keeps the queue in due-tick order. Resolve ties by the impact tick's lottery.
        if (pending_freezes.empty() || pending_freezes.front().due > now) return;
        for (int seat : lottery_order(now)) {
            auto it = std::find_if(pending_freezes.begin(), pending_freezes.end(),
                                   [=](const PendingFreeze& f) { return f.due <= now && f.seat == seat; });
            if (it == pending_freezes.end()) continue;
            const int tx = it->x, ty = it->y, power = it->power;
            // Legacy instant casts originate after this tick's movement and pushes.
            const Player& caster = players[static_cast<size_t>(seat)];
            const int x0 = R.freeze_delay ? it->x0 : caster.x, y0 = R.freeze_delay ? it->y0 : caster.y;
            pending_freezes.erase(it);
            Value balls = ej::arr(), ball_cells = ej::arr(), victims = ej::arr();
            for (Shot& s : shots) {
                if (s.skill != SK_WATERBALL) continue;
                auto [bx, by] = ball_at(s, now);
                if (cheb(bx, by, tx, ty) > 1) continue;
                s.skill = SK_ICEBALL;
                s.el = ICE;
                s.owner = seat;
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
                if (freeze_cell(i % w, i / w, seat, hits, victims)) ej::push(list, ej::int_array({i % w, i / w}));
            root_wet_near(tx, ty, 1, seat, hits, victims);
            Value e = event("freeze");
            ej::set(e, "seat", ej::num(seat));
            ej::set(e, "x0", ej::num(x0));
            ej::set(e, "y0", ej::num(y0));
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
        add_hit(hits, v.seat, by, R.pit_damage, C_FALL, R.pit_stun);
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

    // Strength a gust needs to stop or blow away a shot.
    int shot_weight(const Shot& s) const {
        if (s.skill == SK_SPEAR) return s.dmg > 0 ? (s.dmg - R.spear_damage_base) / std::max(1, R.spear_damage_per) : 0;
        if (s.skill == SK_FIREBALL) return R.gust_block_fireball;
        if (s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) return R.gust_block_waterball;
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
                    if (impact > 0) add_hit(hits, q, p.seat, impact, C_GUST, 0);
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
                // A real push can earn magma credit. Damage is credited in apply_hits.
                if (moved > 0 && v.team != p.team && v.alive) {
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
            add_hit(hits, v.seat, t.owner, dmg, C_TORNADO, 0);
            if (t.kind == TK_WATER) wet_player(v);
            else if (t.kind == TK_FIRE) ignite_player(v, t.owner);
            const int fx = v.x, fy = v.y;
            int tx = fx, ty = fy;  // where the throw ends (a pit, if it drops them in)
            if (v.root == 0 && v.tornado_push_safe == 0) {
                const int to = throw_target(t, v);
                if (to >= 0) {
                    v.tornado_push_safe = R.tornado_push_safe_ticks;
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

    // Rain: new clouds spawn (an owner's older one ends) and gather for rain_delay ticks, old ones end; every cloud
    // that has gathered rains on the cells within its radius: fires go out, bare ground gets a full puddle, magma steams.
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
            r.t0 = now + R.rain_delay;
            r.end = r.t0 + R.rain_ticks;
            p.rain_x = -1;
            rains.push_back(r);
            Value e = event("rain");
            ej::set(e, "seat", ej::num(p.seat));
            ej::set(e, "id", ej::num(r.id));
            ej::set(e, "x", ej::num(r.x));
            ej::set(e, "y", ej::num(r.y));
            ej::set(e, "start", ej::num(r.t0));
            events.push_back(e);
        }
        if (rains.empty()) return;
        std::vector<Rain> keep;
        for (const Rain& r : rains) {
            if (now >= r.end) {
                rain_gone(r, "expired");
                continue;
            }
            if (now < r.t0) {  // still gathering: everybody sees where it will rain
                keep.push_back(r);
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
                    std::vector<int> comp;
                    std::vector<int> dist = water_distances(v.x, v.y, &comp);
                    zcells = static_cast<int>(comp.size());
                    for (int i : comp) cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                    for (const Player& q : players) {
                        if (!q.alive) continue;
                        int wd = dist[static_cast<size_t>(idx(q.x, q.y))];
                        if (wd >= 0) {
                            add_hit(hits, q.seat, p.seat, R.zap_damage_at(dmg, wd), C_ZAP, R.zap_stun_at(wd));
                            hurt[static_cast<size_t>(q.seat)] = 1;
                        }
                    }
                } else {
                    add_hit(hits, v.seat, p.seat, dmg, C_CHAIN, v.wet > 0 ? R.zap_stun : 0);  // wet: paralysed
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
        if (c.t != TOWER || c.hp <= 0 || amount <= 0) return;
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

    // Towers at 0 hp fall: away from where the lethal blow came from (a burnt tower: from the fire's owner, or a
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
            auto blocks_collapse = [&](int cx, int cy) {
                if (!inside(cx, cy)) return true;
                const Cell& n = cell(cx, cy);
                return n.t == WALL || n.t == WOOD || n.t == BRAZIER || n.t == PYLON || n.t == CRYSTAL || n.t == VENT ||
                       n.t == TOWER || n.wall > 0;
            };
            std::vector<int> line{i};
            std::vector<char> seen(cells.size(), 0);
            seen[static_cast<size_t>(i)] = 1;
            auto add_cell = [&](int cx, int cy) {
                if (blocks_collapse(cx, cy)) return;
                int ci = idx(cx, cy);
                if (!seen[static_cast<size_t>(ci)]) {
                    seen[static_cast<size_t>(ci)] = 1;
                    line.push_back(ci);
                }
            };
            const int side = (d + 1) % 4;
            int tip_x = x, tip_y = y;
            for (int k = 1; k <= R.tower_fall; ++k) {
                int cx = x + DX[d] * k, cy = y + DY[d] * k;
                if (blocks_collapse(cx, cy)) break;
                add_cell(cx, cy);
                tip_x = cx;
                tip_y = cy;
                if (R.tower_fall_width >= 3) {
                    add_cell(cx + DX[side], cy + DY[side]);
                    add_cell(cx - DX[side], cy - DY[side]);
                }
            }
            if (R.tower_fall_width == 2 && (tip_x != x || tip_y != y)) {
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        add_cell(tip_x + dx, tip_y + dy);
            }
            Value victims = ej::arr(), list = ej::arr();
            for (int j : line) {
                Cell& f = cells[static_cast<size_t>(j)];
                if (f.t != MAGMA) {  // Crush players on magma without undoing the ring.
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
                }
                ej::push(list, ej::int_array({j % w, j / w}));
                for (const Player& v : players)
                    if (v.alive && v.x == j % w && v.y == j / w) {
                        add_hit(hits, v.seat, by, R.collapse_damage, C_COLLAPSE, R.collapse_stun);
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
                if (inside(cx, cy) && air_power(cx, cy, p.seat) >= R.gust_block_jet) {  // gust air stops the jet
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
                add_hit(hits, victim, p.seat, R.jet_damage + impact + volt, volt ? C_SURGE : C_JET, volt ? R.zap_stun : 0);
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
                std::vector<int> origins;
                for (int k = 1; k <= len; ++k) origins.push_back(idx(p.x + DX[d] * k, p.y + DY[d] * k));
                std::vector<int> comp;
                std::vector<int> dist = water_distances(origins, &comp);
                int wet = static_cast<int>(comp.size());
                for (int i : comp) cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                Value zapped = ej::arr();
                for (const Player& q : players) {
                    if (!q.alive || q.seat == victim) continue;
                    int wd = dist[static_cast<size_t>(idx(q.x, q.y))];
                    if (wd >= 0) {
                        add_hit(hits, q.seat, p.seat, R.zap_damage_at(volt, wd), C_ZAP, R.zap_stun_at(wd));
                        ej::push(zapped, ej::num(q.seat));
                    }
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
                if (air_power(cx, cy, p.seat) >= R.gust_block_flame) break;  // gust air blows the flame back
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
            p.face = d;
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
            bool done = false, blown = false;
            int ex = -1, ey = -1, victim = -1;
            for (int step = 0; step < s.speed && !done; ++step) {
                auto [cx, cy] = s.at(s.pos + 1);
                if (inside(cx, cy) && air_power(cx, cy) >= shot_weight(s)) {
                    blown = true;
                    done = true;
                    break;
                }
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
            if (blown) {
                Value e = event("blown");
                ej::set(e, "shots", ej::int_array({s.id}));
                events.push_back(e);
                continue;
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
                std::vector<int> comp;
                std::vector<int> dist = water_distances(ex, ey, &comp);
                zcells = static_cast<int>(comp.size());
                for (int i : comp) cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                for (const Player& p : players) {
                    if (!p.alive) continue;
                    int wd = dist[static_cast<size_t>(idx(p.x, p.y))];
                    if (wd >= 0) {
                        add_hit(hits, p.seat, s.owner, R.zap_damage_at(s.dmg, wd), C_ZAP, R.zap_stun_at(wd));
                        ej::push(victims, ej::num(p.seat));
                    }
                }
            } else if (victim >= 0) {
                // a wet player hit by a spear is paralysed like a zap
                add_hit(hits, victim, s.owner, s.dmg, C_SPEAR, players[static_cast<size_t>(victim)].wet > 0 ? R.zap_stun : R.spear_stun);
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
        std::vector<char> swaps(n, 0);
        if (R.mates_yield) {
            // two teammates want the same cell: the one with the lower seat goes (an enemy who wants it still blocks them)
            for (const Player& p : players)
                for (const Player& q : players)
                    if (q.team == p.team && q.seat > p.seat && target[static_cast<size_t>(p.seat)] >= 0 &&
                        target[static_cast<size_t>(q.seat)] == target[static_cast<size_t>(p.seat)]) {
                        claims[static_cast<size_t>(target[static_cast<size_t>(q.seat)])] -= 1;
                        target[static_cast<size_t>(q.seat)] = -1;
                    }
            // two teammates walk into each other's cell, and nobody else wants either: they swap places
            for (const Player& p : players)
                for (const Player& q : players)
                    if (q.alive && q.team == p.team && q.seat != p.seat && target[static_cast<size_t>(p.seat)] == idx(q.x, q.y) &&
                        target[static_cast<size_t>(q.seat)] == idx(p.x, p.y) && claims[static_cast<size_t>(idx(p.x, p.y))] == 1 &&
                        claims[static_cast<size_t>(idx(q.x, q.y))] == 1)
                        swaps[static_cast<size_t>(p.seat)] = 1;
        }
        for (Player& p : players) {
            int t = target[static_cast<size_t>(p.seat)];
            if (t < 0 || (!swaps[static_cast<size_t>(p.seat)] && occupied[static_cast<size_t>(t)]) || claims[static_cast<size_t>(t)] != 1) continue;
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

    // Flying balls (fireball, waterball, iceball) intercepted by an ice wall during their tick's flight step.
    // A fireball melts that single ice wall cell into a puddle (steam) and vanishes; waterballs and iceballs are
    // absorbed by the wall without melting it.
    void shield_block_balls(int now) {
        if (!R.shield_blocks_balls || shots.empty()) return;
        std::vector<size_t> order;
        for (size_t i = 0; i < shots.size(); ++i) {
            const Shot& s = shots[i];
            if ((s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.t0 < now)
                order.push_back(i);
        }
        if (order.empty()) return;
        std::sort(order.begin(), order.end(), [&](size_t ia, size_t ib) {
            const Shot& a = shots[ia];
            const Shot& b = shots[ib];
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        });
        std::vector<char> removed(shots.size(), 0);
        for (size_t si : order) {
            const Shot& s = shots[si];
            const int n = s.len();
            if (n <= 0) continue;
            const int spd = std::max(1, R.speed[s.el]);
            const int k_prev = (now - 1 - s.t0) * spd;
            const int k_cur = std::min(n, (now - s.t0) * spd);
            for (int k = std::max(1, k_prev + 1); k <= k_cur; ++k) {
                auto [bx, by] = s.at(k);
                if (!inside(bx, by)) continue;
                Cell& c = cell(bx, by);
                if (c.wall > 0) {
                    if (s.skill == SK_FIREBALL) {
                        if (c.t != LAKE) c.puddle = std::max(c.puddle, R.melt_puddle);
                        c.wall = 0;
                        c.ice = 0;
                        c.steam = R.steam_ticks;
                    }
                    removed[si] = 1;
                    Value e = event("shield_block");
                    ej::set(e, "skill", ej::str(skill_name(s.skill)));
                    ej::set(e, "seat", ej::num(s.owner));
                    ej::set(e, "id", ej::num(s.id));
                    ej::set(e, "x", ej::num(bx));
                    ej::set(e, "y", ej::num(by));
                    events.push_back(e);
                    break;
                }
            }
        }
        std::vector<Shot> keep;
        keep.reserve(shots.size());
        for (size_t i = 0; i < shots.size(); ++i)
            if (!removed[i]) keep.push_back(shots[i]);
        shots.swap(keep);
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
                if (R.water_hit_damage > 0 && cell(s.x, s.y).t == TOWER)
                    damage_tower(s.x, s.y, R.water_hit_damage, s.owner, s.x0, s.y0);
                Value victims = ej::arr();
                Value pushed_arr = ej::arr();
                if (R.water_hit_damage > 0 || R.water_splash_damage > 0 || R.water_push > 0) {
                    const int hit_r = std::max(R.water_push > 0 ? R.water_push_radius : 0, R.water_splash_damage > 0 ? 1 : 0);
                    std::vector<std::pair<int, int>> vlist;
                    for (const Player& q : players) {
                        if (!q.alive) continue;
                        const int d = cheb(q.x, q.y, s.x, s.y);
                        if (d <= hit_r) vlist.push_back({d, q.seat});
                    }
                    std::stable_sort(vlist.begin(), vlist.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                    for (const auto& [dist, qseat] : vlist) {
                        Player& v = players[static_cast<size_t>(qseat)];
                        const int base_dmg = dist == 0 ? R.water_hit_damage : (dist <= R.water_push_radius ? R.water_splash_damage : 0);
                        int impact = 0, moved = 0, fx = v.x, fy = v.y, tx = fx, ty = fy;
                        bool fell = false;
                        if (R.water_push > 0 && dist <= R.water_push_radius) {
                            if (v.root == 0) {
                                int sx = 0, sy = 0;
                                if (dist > 0) {
                                    sx = v.x > s.x ? 1 : v.x < s.x ? -1 : 0;
                                    sy = v.y > s.y ? 1 : v.y < s.y ? -1 : 0;
                                } else if (s.x != s.x0 || s.y != s.y0) {
                                    int fd = face_towards(s.x0, s.y0, s.x, s.y);
                                    sx = DX[fd];
                                    sy = DY[fd];
                                }
                                if (sx != 0 || sy != 0) {
                                    bool blocked = false;
                                    for (int k = 0; k < R.water_push && !fell; ++k) {
                                        int nx = v.x + sx, ny = v.y + sy;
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
                                        ++moved;
                                    }
                                    impact = blocked ? (R.water_push - moved) * R.water_impact : 0;
                                    if (moved > 0) {
                                        v.from_x = fx;
                                        v.from_y = fy;
                                        v.move_start = now;
                                        v.move_len = moved;
                                    }
                                }
                            }
                            shove_interrupt(v);
                            if (v.team != players[static_cast<size_t>(s.owner)].team && v.alive) {
                                v.last_enemy = s.owner;
                                v.last_enemy_tick = now;
                            }
                        }
                        if (base_dmg + impact > 0) add_hit(hits, v.seat, s.owner, base_dmg + impact, C_WATERBALL, 0);
                        if (fell) fall_in(v, tx, ty, s.owner, "waterball", hits);
                        if (base_dmg > 0 || moved > 0 || impact > 0 || fell) {
                            ej::push(victims, ej::num(v.seat));
                            ej::push(pushed_arr, ej::int_array({v.seat, fx, fy, tx, ty, impact}));
                        }
                    }
                }
                Value e = event("splash");
                ej::set(e, "seat", ej::num(s.owner));
                ej::set(e, "x", ej::num(s.x));
                ej::set(e, "y", ej::num(s.y));
                ej::set(e, "doused", ej::num(extinguished));
                ej::set(e, "victims", victims);
                ej::set(e, "pushed", pushed_arr);
                events.push_back(e);
            } else if (s.el == ICE) {
                Value victims = ej::arr(), list = ej::arr(), frozen_people = ej::arr();
                int struck = -1;
                for (const Player& q : players)
                    if (q.alive && q.x == s.x && q.y == s.y) {
                        add_hit(hits, q.seat, s.owner, R.ice_ball_damage, C_ICEBALL, 0);
                        struck = q.seat;
                    }
                for (int dy = -R.ice_ball_radius; dy <= R.ice_ball_radius; ++dy)
                    for (int dx = -R.ice_ball_radius; dx <= R.ice_ball_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (inside(cx, cy) && freeze_cell(cx, cy, s.owner, hits, frozen_people)) ej::push(list, ej::int_array({cx, cy}));
                    }
                root_wet_near(s.x, s.y, R.ice_ball_radius, s.owner, hits, frozen_people);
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
                if (R.fire_radius == 1) {
                    for (int dx : {-1, 1}) for (int dy : {-1, 1}) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (inside(cx, cy) && ignite(cx, cy, s.owner, fresh)) ++lit;
                    }
                }
                Value victims = ej::arr();
                for (const Player& p : players)
                    if (p.alive && p.x == s.x && p.y == s.y) {
                        add_hit(hits, p.seat, s.owner, R.fire_hit_damage, C_HIT, 0);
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
                    std::vector<int> comp;
                    std::vector<int> dist = water_distances(s.x, s.y, &comp);
                    for (int i : comp) cells[static_cast<size_t>(i)].zap = R.zap_ticks;
                    for (const Player& p : players) {
                        if (!p.alive) continue;
                        int wd = dist[static_cast<size_t>(idx(p.x, p.y))];
                        if (wd >= 0) {
                            add_hit(hits, p.seat, s.owner, R.zap_damage_at(R.zap_damage, wd), C_ZAP, R.zap_stun_at(wd));
                            ej::push(victims, ej::num(p.seat));
                        }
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
                            add_hit(hits, p.seat, s.owner, R.strike_damage, C_STRIKE, R.strike_stun);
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

    // A strike within storm_radius of a tornado's centre turns it into a storm tornado.
    void strike_tornadoes(const Shot& s) {
        for (Tornado& t : tornadoes)
            if (cheb(t.x, t.y, s.x, s.y) <= R.storm_radius && t.kind != TK_STORM) {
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
        water_distances(x, y, &out);
        return out;
    }

    // Shortest distance through connected water cells from one or more origin cells (-1 when unreachable).
    // When `comp` is non-null, writes all reached water cell indices in breadth-first order.
    std::vector<int> water_distances(const std::vector<int>& origins, std::vector<int>* comp = nullptr) const {
        std::vector<int> dist(cells.size(), -1);
        std::vector<int> queue;
        for (int i : origins) {
            if (i < 0 || i >= static_cast<int>(cells.size())) continue;
            if (!is_water(i % w, i / w) || dist[static_cast<size_t>(i)] >= 0) continue;
            dist[static_cast<size_t>(i)] = 0;
            queue.push_back(i);
        }
        for (size_t head = 0; head < queue.size(); ++head) {
            int cur = queue[head];
            int cd = dist[static_cast<size_t>(cur)];
            int cx = cur % w, cy = cur / w;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + DX[d], ny = cy + DY[d];
                if (!inside(nx, ny)) continue;
                int ni = idx(nx, ny);
                if (dist[static_cast<size_t>(ni)] >= 0 || !is_water(nx, ny)) continue;
                dist[static_cast<size_t>(ni)] = cd + 1;
                queue.push_back(ni);
            }
        }
        if (comp) *comp = std::move(queue);
        return dist;
    }

    std::vector<int> water_distances(int x, int y, std::vector<int>* comp = nullptr) const {
        if (!inside(x, y)) {
            if (comp) comp->clear();
            return std::vector<int>(cells.size(), -1);
        }
        return water_distances(std::vector<int>{idx(x, y)}, comp);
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
        std::vector<char> shattered(static_cast<size_t>(n), 0);
        // All lightning hits in a tick see the same guard.
        std::vector<int> new_paralysis(R.paralysis_safe_ticks ? static_cast<size_t>(n) : 0, 0);
        auto record_hit = [&](int victim, int attacker, int amount, int cause, int stun) {
            Player& v = players[static_cast<size_t>(victim)];
            total[static_cast<size_t>(victim)] += amount;
            by[static_cast<size_t>(victim * (n + 1) + attacker + 1)] += amount;
            cause_amt[static_cast<size_t>(victim * CAUSE_COUNT + cause)] += amount;
            if (stun > 0 && R.paralysis_safe_ticks &&
                (cause == C_STRIKE || cause == C_ZAP || cause == C_SPEAR || cause == C_CHAIN || cause == C_SURGE)) {
                if (v.paralysis > 0 || v.paralysis_safe > 0) stun = 0;
                else {
                    int& duration = new_paralysis[static_cast<size_t>(victim)];
                    duration = std::max(duration, stun);
                }
            }
            if (stun > v.stun) v.stun = stun;
            if (stun > 0) v.clear_channels();
            if (attacker >= 0) {
                Player& a = players[static_cast<size_t>(attacker)];
                if (attacker == victim) a.self_dmg += amount;
                else if (a.team == v.team) a.team_dmg += amount;
                else {
                    a.dealt += amount;
                    dmg_to[static_cast<size_t>(victim * n + attacker)] += amount;
                }
            }
        };
        for (const Hit& hit : hits) {
            Player& v = players[static_cast<size_t>(hit.victim)];
            if (!v.alive) continue;
            if (!R.friendly_fire && hit.attacker >= 0 && hit.attacker != hit.victim && players[static_cast<size_t>(hit.attacker)].team == v.team) continue;
            record_hit(hit.victim, hit.attacker, hit.amount, hit.cause, hit.stun);
            if (hit.can_shatter && R.shatter_damage > 0 && !shattered[static_cast<size_t>(hit.victim)]) {
                shattered[static_cast<size_t>(hit.victim)] = 1;
                v.root = 0;
                if (R.root_safe_ticks > 0) v.root_safe = std::max(v.root_safe, R.root_safe_ticks);
                record_hit(hit.victim, hit.attacker, R.shatter_damage, C_SHATTER, 0);
                Value e = event("shatter");
                ej::set(e, "victim", ej::num(hit.victim));
                ej::set(e, "by", hit.attacker >= 0 ? ej::num(hit.attacker) : Value::make_null());
                ej::set(e, "damage", ej::num(R.shatter_damage));
                ej::set(e, "x", ej::num(v.x));
                ej::set(e, "y", ej::num(v.y));
                events.push_back(e);
            }
        }
        for (int v = 0; v < n; ++v) {
            if (R.paralysis_safe_ticks && new_paralysis[static_cast<size_t>(v)] > 0)
                players[static_cast<size_t>(v)].paralysis = new_paralysis[static_cast<size_t>(v)];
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
            pv.root_safe = 0;
            pv.tornado_push_safe = 0;
            pv.gust_power = 0;
            pv.tornado_x = -1;
            pv.steer_dir = -1;
            pv.wet = 0;
            pv.burning = 0;
            pv.burn_owner = -1;
            pv.pit_safe = 0;
            pv.stun = 0;
            pv.paralysis = pv.paralysis_safe = 0;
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

    // ---- observation (public combat state plus a private board added by observation) -----------------------

    Value pending_freezes_json() const {
        Value list = ej::arr();
        for (const PendingFreeze& f : pending_freezes) ej::push(list, f.json());
        return list;
    }

    Value state_json() const {
        Value o = ej::obj();
        ej::set(o, "spawn_order", ej::int_array(spawn_order));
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
            if (R.paralysis_safe_ticks) {
                ej::set(j, "paralysis", ej::num(p.paralysis));
                ej::set(j, "paralysis_safe", ej::num(p.paralysis_safe));
            }
            ej::set(j, "root", ej::num(p.root));
            ej::set(j, "root_safe", ej::num(p.root_safe));
            if (R.tornado_push_safe_ticks) ej::set(j, "tornado_push_safe", ej::num(p.tornado_push_safe));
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
        ej::set(o, "pending_freezes", pending_freezes_json());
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
        ej::set(o, "ring_sources", ring_sources_json());
        Value orb = ej::obj();
        ej::set(orb, "x", ej::num(orb_x()));
        ej::set(orb, "y", ej::num(orb_y()));
        ej::set(orb, "here", ej::boolean(orb_here));
        ej::set(orb, "next_tick", ej::num(orb_here ? -1 : orb_next));
        ej::set(o, "orb", orb);
        if (!side_orbs.empty()) {
            Value list = ej::arr();
            for (const SideOrb& s : side_orbs) {
                Value v = ej::obj();
                ej::set(v, "x", ej::num(s.x));
                ej::set(v, "y", ej::num(s.y));
                ej::set(v, "here", ej::boolean(s.here));
                ej::set(v, "next_tick", ej::num(s.next_tick));
                ej::push(list, v);
            }
            ej::set(o, "side_orbs", list);
        }
        ej::set(o, "team_out", ej::int_array(team_out));
        ej::set(o, "elim_order", ej::int_array(elim_order));
        return o;
    }

    Value observation(int seat) const {
        Value o = state_json();
        ej::set(o, "you", ej::num(seat));
        ej::set(o, "team", ej::num(players[static_cast<size_t>(seat)].team));
        if (R.board_max()) {
            Value board = ej::arr();
            int base = seat - seat % R.team_size;
            for (int i = 0; i < R.team_size; ++i)
                ej::push(board, ej::num(team_board[static_cast<size_t>(base + i)]));
            ej::set(o, "team_board", std::move(board));
        }
        return o;
    }

    // Rebuild the state from an observation, for programs that simulate ahead. The rules must be set first
    // (R = Rules::from_json(init rules)). Kill-credit tie draws use `match_seed` (the seed from the init line).
    void load_observation(const Value& o, uint64_t match_seed = 0) {
        R.prepare_gap_supply();
        seed = match_seed;
        const Value* order = o.find("spawn_order");
        spawn_order = order ? R.parse_order(*order) : R.spawn_order(match_seed);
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
            if (R.paralysis_safe_ticks) {
                p.paralysis = static_cast<int>(j.get_int("paralysis", 0));
                p.paralysis_safe = static_cast<int>(j.get_int("paralysis_safe", 0));
            }
            p.root = static_cast<int>(j.get_int("root", 0));
            p.root_safe = static_cast<int>(j.get_int("root_safe", 0));
            if (R.tornado_push_safe_ticks) p.tornado_push_safe = static_cast<int>(j.get_int("tornado_push_safe", 0));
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
        pending_freezes.clear();
        if (const Value* fs = o.find("pending_freezes"))
            for (const Value& j : fs->arr_val) {
                auto field = [&](const char* name) { return static_cast<int>(j.get_int(name)); };
                pending_freezes.push_back({field("seat"), field("x0"), field("y0"), field("x"), field("y"),
                                           field("power"), field("t0"), field("due")});
            }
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
        side_orbs.clear();
        if (const Value* list = o.find("side_orbs")) {
            for (const Value& v : list->arr_val)
                side_orbs.push_back({static_cast<int>(v.get_int("x")), static_cast<int>(v.get_int("y")),
                                     v.get_bool("here"), static_cast<int>(v.get_int("next_tick"))});
        }
        team_out.clear();
        for (const Value& t : path_value(o, "team_out").arr_val) team_out.push_back(static_cast<int>(t.num_val));
        elim_order.clear();
        if (const Value* eo = o.find("elim_order"))
            for (const Value& t : eo->arr_val) elim_order.push_back(static_cast<int>(t.num_val));
        finished = false;
        const int n = static_cast<int>(players.size());
        team_board.assign(players.size(), 0);
        const Value* board = o.find("team_board");
        if (board && board->is_array() && R.board_max()) {
            int64_t team = o.get_int("team", -1);
            if (team >= 0 && team < R.team_count && (team + 1) * R.team_size <= n) {
                for (int i = 0; i < R.team_size && static_cast<size_t>(i) < board->arr_val.size(); ++i) {
                    const Value& word = board->arr_val[static_cast<size_t>(i)];
                    if (R.valid_signal(word))
                        team_board[static_cast<size_t>(team * R.team_size + i)] = static_cast<int>(word.num_val);
                }
            }
        }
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
            ej::set(f, "spawn_order", ej::int_array(spawn_order));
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
            ej::set(f, "shatterDamage", ej::num(R.shatter_damage));
            ej::set(f, "rootSafeTicks", ej::num(R.root_safe_ticks));
            if (R.paralysis_safe_ticks) ej::set(f, "paralysisSafeTicks", ej::num(R.paralysis_safe_ticks));
            ej::set(f, "freezeDelay", ej::num(R.freeze_delay));
            ej::set(f, "fireRadius", ej::num(R.fire_radius));
            ej::set(f, "tornadoPushSafeTicks", ej::num(R.tornado_push_safe_ticks));
            ej::set(f, "steerRange", ej::num(R.steer_range));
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
            if (R.paralysis_safe_ticks) {
                ej::set(j, "pa", ej::num(p.paralysis));
                ej::set(j, "pas", ej::num(p.paralysis_safe));
            }
            ej::set(j, "rt", ej::num(p.root));
            ej::set(j, "rs", ej::num(p.root_safe));
            if (R.tornado_push_safe_ticks) ej::set(j, "tps", ej::num(p.tornado_push_safe));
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
        ej::set(f, "ringSources", ring_sources_json());
        ej::set(f, "ringNext", ej::num(ring_layer <= last_ring_layer() ? ring_tick(ring_layer) : -1));
        ej::set(f, "orb", ej::num(orb_here ? 1 : 0));
        ej::set(f, "orbNext", ej::num(orb_here ? -1 : orb_next));
        if (!side_orbs.empty()) {
            Value list = ej::arr();
            for (const SideOrb& s : side_orbs)
                ej::push(list, ej::int_array({s.x, s.y, s.here ? 1 : 0, s.next_tick}));
            ej::set(f, "sideOrbs", list);
        }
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
        ej::set(f, "pendingFreezes", pending_freezes_json());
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
    std::vector<int> spawn_cells(int ax, int ay, int count, int quarter, const std::vector<char>& taken) const {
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
                int nx = x + DX[(d + quarter) % 4], ny = y + DY[(d + quarter) % 4];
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
