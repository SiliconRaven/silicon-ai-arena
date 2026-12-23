// AI Element Arena sparring bots. One program, four tiers, weakest first (arena/match.py SPARRING). The top tier is
// the benchmark the players' programs are measured against; the three below it are fixed, readable styles.
//
//   1 starter  新手      Walk straight at the nearest enemy, step out of fire, and use any attack in range.
//                        No lookahead, status checks, lightning avoidance or team planning.
//   2 pyro     纵火犯    Lead walkers with fireballs, close in to flame, set grass or towers alight, melt ice,
//                        and use wind to spread fire or push enemies into hazards. Forecast the blaze, keep
//                        clear of pits, avoid lightning and extinguish burns in nearby water. Coordinate
//                        the direct attack, fire on exits and the push into it.
//   3 storm    雷雨      Make puddles for lightning, soak or freeze enemies, push them into
//                        hazards and steer water or storm tornadoes. Use gusts to parry incoming shots,
//                        avoid charged water and dry off near a brazier. Split water, lightning and control.
//   4 sage     元素大师  search with the referee's engine, deterministic (candidates in priority order up to a fixed
//                        count and a fixed amount of work, g_work). Each candidate action is run 2 s forward
//                        with all skills and their combos (water
//                        then lightning on the puddle, rain then chain lightning, jet then lightning into the water,
//                        jet or water ball then chain lightning on the soaked enemy, water ball then a freeze that
//                        roots the soaked enemy on any ground, freeze then the fireball or the spear charged during the
//                        cooldown, ice balls, gusts of three powers and what their air cancels, tornadoes and a chase
//                        steered after a walker, tower drops, shields across flame, jet, spear and tornado lines,
//                        freezing the water under itself before lightning lands, putting itself out with a water ball
//                        or rain on its own cell, a water ball on an enemy's fire tornado), draws (which element to
//                        hold), moves - and scored on its own damage (planning its escape through the result), the
//                        damage enemies take dodging well or keeping on (weighted by how often each has dodged),
//                        position, energy and danger (flames; jets and gusts into magma, fire or walls, from where the
//                        enemy stands or one step away; the cells an enemy can steer its tornado over; lightning
//                        falling near it, which rain can turn into a zap; chain range; tower fall lines; spears being
//                        charged; being frozen where fire, lightning or the ring is coming). Statuses: it never puts
//                        out a burning enemy for nothing, and soaking itself costs while an enemy close by holds chain
//                        lightning, a spear or ice. Terrain: keeps off water while enemies hold lightning, keeps two
//                        layers inside the ring while an enemy can push, never walls itself in, anchors itself with a
//                        freeze against pushes next to the lava (not while a strike can follow), and holds the last
//                        cell when the ring closes, frozen onto it and with the lake round it frozen (no push moves
//                        it, no zap reaches it). Pits: prices the cells an enemy can push it in from, and looks for
//                        pushes of its own like storm, weighted by the chance that the victim is still there; saves its
//                        wind for an enemy close to a pit. Gusts are also weighed by the tornado they push off or blow
//                        out, and by drying itself while lightning or ice is about; a tornado counts for less against
//                        someone who can blow it out, and is fed (steered) while it is close to its victim.
//                        Share focus and roles, yield supplies and check teammates' projected paths for harm.
//
// Statuses (elem-0.6) in the forecast every style plans through: a fresh ignition (a fireball's landing cell, a
// flame line, a fire tornado's 3x3) costs about half a full burn on that cell; spear and chain hits can paralyse a wet
// victim and a freeze roots wet players next to it. A burning player plans in two layers, still burning and put out:
// burning costs burn damage a tick (and the fire of the grass it lights under itself) until the plan stands in water
// or the forecast's script puts it out.
//
// Energy is continuous: a draw gains every tick and can stop at any decision, so the planners draw while standing
// there is safe and value energy with a concave worth per element (energy_value); a draw that would throw away a
// fuller slot (all slots taken: the last slot, the element drawn most recently, is replaced) is refused, and storm
// and pyro take a new element only into a slot they do not need. Frozen players (root) cannot move: the planners
// wait it out, and a rooted bot never sends a move (it would only break a draw or a charge).
//
// Pits and tornadoes (elem-0.7): the forecast knows who falls (Forecast::fell) and from which cells a tornado throws
// someone in; pit_threat prices the rest of what enemies could do. Nobody aims a push at someone who cannot fall (frozen
// in place, or out of a pit a moment ago). After a fall the victim is back on the pit's edge, stunned.
//
// Every style loads the observation into the shared engine (engine.hpp), the way a player's program can, and runs
// its final action through one simulated decision so that it never sends an action the referee would reject.
// Tie-breaks, routes and preferred range come from an RNG seeded with the match seed and the seat, so identical
// bots play different matches for different seeds, and the same seed replays exactly.
// For tuning, a {"t":"debug"} line before an observation explains that decision on stderr.
// --profile prints decision times on stderr at the end. Builds with -DSPARRING_STYLE,
// -DSPARRING_PROFILE_FILE, -DSPARRING_DEBUG_FILE or -DGUST_POLICY select one style, log to
// files or change gust use for A/B tests with arena.event lab.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

using namespace elem;

namespace {

using Clock = std::chrono::steady_clock;
constexpr int INF = 1 << 30;
bool g_debug = false;  // set by a {"t":"debug"} line: explain the next decision on stderr
#define DBG(x)                                  \
    do {                                        \
        if (g_debug) std::cerr << x << '\n';    \
    } while (0)
constexpr int BIG_HP = 1000000;
// Pits and tornadoes (elem-0.7): the weights below were tuned in free-for-alls and duels of the four styles.
constexpr int PIT_NOW = 36, PIT_SOON = 14;  // standing where an enemy can push me into a pit now / after one step
                                            // (quarter damage points per tick)
constexpr double PIT_TAKE = 30;             // least chance-weighted worth of a pit shot pyro and storm take
constexpr double SAGE_ORB = 26.0;          // sage: worth of standing on the orb's cell, fading over 20 steps
constexpr double SAGE_PIT_SEEK = 2.0;       // sage: worth of a cell to push from, per point of pit_launch
constexpr int STORM_PIT_STEPS = 5;          // storm: how far it walks to such a cell before it refills
constexpr int PIT_HOLD = 2;                 // sage: saves its wind for an enemy this close to a pit
constexpr double TORNADO_FEAR = 0.3;        // sage: discount on a tornado whose victim has the wind to blow it out
constexpr double TORNADO_RELIEF = 0.5;      // pyro, storm: weight of what a gust does to enemy tornadoes

struct Rng {
    uint64_t s = 1;
    uint64_t next() {
        s = splitmix64(s);
        return s;
    }
    int below(int n) { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<uint64_t>(n)); }
    double unit() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }
};

// ---------------------------------------------------------------------------------------------------------------
// Actions and timers

Value hold_act() { return ej::obj(); }

Value move_act(int d) {
    Value a = ej::obj();
    if (d >= 0) ej::set(a, "move", ej::str(dir_name(d)));
    return a;
}

Value cast_act(int el, int x, int y) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str(skill_name(ball_skill(el))));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    return a;
}

Value draw_act(int el) {
    Value a = ej::obj();
    ej::set(a, "draw", ej::str(el_name(el)));
    return a;
}

Value dir_act(int skill, int d) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str(skill_name(skill)));
    ej::set(a, "dir", ej::str(dir_name(d)));
    return a;
}

Value flame_move_act(int d, int md) {
    Value a = dir_act(SK_FLAME, d);
    if (md >= 0) ej::set(a, "move", ej::str(dir_name(md)));
    return a;
}

Value spear_act(int x, int y) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("spear"));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    return a;
}

Value freeze_act(int x, int y, int power) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("freeze"));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    ej::set(a, "power", ej::num(power));
    return a;
}

Value gust_act(int power) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("gust"));
    ej::set(a, "power", ej::num(power));
    return a;
}

Value rain_act(int x, int y) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("rain"));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    return a;
}

Value chain_act(int target) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("chain"));
    ej::set(a, "target", ej::num(target));
    return a;
}

Value tornado_cast(int x, int y) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("tornado"));
    ej::set(a, "x", ej::num(x));
    ej::set(a, "y", ej::num(y));
    return a;
}

Value steer_act(int d) {
    Value a = ej::obj();
    ej::set(a, "cast", ej::str("steer"));
    ej::set(a, "dir", ej::str(dir_name(d)));
    return a;
}

Value charge_act() {
    Value a = ej::obj();
    ej::set(a, "charge", ej::str("spear"));
    return a;
}

// Gust policy, for balance tests only (a build with -DGUST_POLICY=0 never gusts, 2 gusts eagerly: at every ball, spear,
// flame or jet it can cancel and at lower thresholds); the sparring bots play 1.
#ifndef GUST_POLICY
#define GUST_POLICY 1
#endif
constexpr int g_gust_policy = GUST_POLICY;

// Element energy. nc() counts it in aimed casts (fireball, waterball, strike).
int g_cost[EL_COUNT] = {4, 4, 4};
int g_draw_ticks = 5;  // ticks from starting a draw until it holds one aimed cast more (it gains from the next tick)
void set_rule_units(const Rules& R) {
    for (int e = 0; e < EL_COUNT; ++e) g_cost[e] = std::max(1, R.cost[e]);
    g_draw_ticks = 1 + (g_cost[BOLT] + std::max(1, R.draw_per_tick) - 1) / std::max(1, R.draw_per_tick);
}
int nc(const Player& p, int el) { return p.energy(el) / g_cost[el]; }
bool has_cast(const Player& p, int el) { return p.energy(el) >= g_cost[el]; }
bool is_full(const Rules& R, const Player& p, int el) { return p.energy(el) >= R.energy_cap; }

// Energy a draw of el holds after `ticks` more ticks of drawing (a new draw gains from the tick after it starts).
int draw_gain(const Rules& R, const Player& p, int el, int ticks) {
    int t = p.chan_el == el ? ticks : ticks - 1;
    return std::max(0, std::min(R.energy_cap - p.energy(el), t * R.draw_per_tick));
}

// A style may weigh an element up for a while (the sage keeps ice for holding the last cell when the ring closes).
double g_value_mult[EL_COUNT] = {1.0, 1.0, 1.0, 1.0, 1.0};

// What holding en energy of el is worth, in rough damage points: the first aimed cast's worth counts most.
double energy_value(int el, int en) {
    // ice: a freeze of one point holds an enemy in place (and a shield takes four), so the first points count most
    // wind: a tornado steered after a walker cannot be outrun (the strongest thing in elem-0.5)
    static const double base[EL_COUNT] = {10.0, 6.0, 10.0, 12.0, 14.0};
    static const double step[4] = {1.0, 0.6, 0.4, 0.3};
    double k = std::max(0, en) / static_cast<double>(g_cost[el]), v = 0;
    for (int i = 0; k > 1e-9; ++i) {
        double part = std::min(1.0, k);
        v += base[el] * step[std::min(i, 3)] * part;
        k -= part;
    }
    return v * g_value_mult[el];
}
// Worth lost by spending `spend` of the en energy held.
double energy_cost(int el, int en, int spend) { return energy_value(el, en) - energy_value(el, std::max(0, en - spend)); }
// Worth of the next aimed cast's worth of el (what a trip to a source is for).
double next_cast_value(const Player& p, int el) {
    return energy_value(el, p.energy(el) + g_cost[el]) - energy_value(el, p.energy(el));
}

// Drawing el when every slot is taken and el is not held throws away the element in the last slot: its worth.
double draw_loss(const Rules& R, const Player& p, int el) {
    if (p.find_slot(el) >= 0 || p.nslots < R.slot_cap || p.nslots == 0) return 0;
    return energy_value(p.slot_el[p.nslots - 1], p.slot_en[p.nslots - 1]);
}

// The observation is the state before the decision tick's timers run, so a timer of 1 is already over.
// Timers decrement before hits. Index zero is the upcoming decision tick.
int paralysis_ready(const Rules& r, const Player& p) {
    if (!r.paralysis_safe_ticks) return 0;
    return std::max(0, (p.paralysis ? p.paralysis + r.paralysis_safe_ticks : p.paralysis_safe) - 1);
}

bool is_stunned(const Player& p) { return p.stun >= 2; }
bool is_rooted(const Player& p) { return p.root >= 2; }  // frozen in place: can act, cannot move or be pushed
bool cast_ready(const Player& p) { return p.cd <= 1 && p.stun <= 1; }

// First tick at which p can start a move if it keeps asking (stun and root end on a decision tick).
int move_ready_tick(const Player& p, int T, int dt) {
    int r = T + std::max(0, p.move_cd - 1);
    for (int left : {p.stun, p.root})
        if (left >= 2) {
            int s = T + left - 1;
            if (s % dt) s += dt - s % dt;
            r = std::max(r, s);
        }
    return r;
}

int manhattan(int x0, int y0, int x1, int y1) { return std::abs(x1 - x0) + std::abs(y1 - y0); }

// ---------------------------------------------------------------------------------------------------------------
// Memory across decisions: where everybody was, which way they last walked.

struct Track {
    int x = -1, y = -1, dir = -1, moved = -1000;
};

// A shot seen in flight, and who stood where it will land: at landing we learn whether they stepped away.
struct Seen {
    int id = 0, el = 0, x = 0, y = 0, t1 = 0;
    std::vector<std::pair<int, int>> at;  // (seat, cell) of the players it was going to hit
};

struct Memory {
    std::vector<int> last_words, changed_at;
    int next_callout = 0;
    std::vector<Track> tr;
    Rng rng;
    int rejects = 0;
    int splash_tick = -1000, splash_x = -1, splash_y = -1;  // storm: last splash it threw
    int charge_tick = -1000;                                 // when my current spear charge started
    int jet_tick = -1000, jet_victim = -1;                   // storm: last enemy it shoved into water
    int gust_victim_hint = -1;                               // storm: the enemy a gust option would shove into water
    int storm_strike_tick = -1000;                           // storm: lightning cast on my tornado's centre
    std::vector<Seen> seen;
    std::vector<std::array<double, EL_COUNT>> threatened, stayed;  // per seat and element
    std::vector<int> noise;  // per cell, 0..2: this match's taste in routes (drawn from the seed and the seat)
    int reach = 0;           // this match's taste in distance to the target: -1 closer, +1 farther

    // How often q steps away from a shot of this element that would hit it where it stands (prior: 60 % for
    // fireballs, 80 % for bolts, which give six ticks of warning).
    double dodge(int seat, int el) const {
        const double prior = el == BOLT ? 0.8 : 0.6;
        if (seat < 0 || static_cast<size_t>(seat) >= threatened.size()) return prior;
        double t = threatened[static_cast<size_t>(seat)][static_cast<size_t>(el)];
        double h = stayed[static_cast<size_t>(seat)][static_cast<size_t>(el)];
        return (t - h + 3.0 * prior) / (t + 3.0);
    }
};

void update_tracks(Memory& m, const Engine& e) {
    if (m.tr.size() != e.players.size()) m.tr.assign(e.players.size(), Track{});
    for (const Player& p : e.players) {
        Track& t = m.tr[static_cast<size_t>(p.seat)];
        if (t.x >= 0 && (t.x != p.x || t.y != p.y)) {
            int dx = p.x - t.x, dy = p.y - t.y;
            t.dir = -1;
            for (int d = 0; d < 4; ++d)
                if (DX[d] == dx && DY[d] == dy) t.dir = d;
            t.moved = e.tick;
        }
        t.x = p.x;
        t.y = p.y;
    }
    // dodging statistics
    if (m.threatened.size() != e.players.size()) {
        m.threatened.assign(e.players.size(), {0.0, 0.0, 0.0});
        m.stayed.assign(e.players.size(), {0.0, 0.0, 0.0});
    }
    for (size_t k = 0; k < m.seen.size();) {
        Seen& s = m.seen[k];
        if (s.t1 >= e.tick) {
            ++k;
            continue;
        }
        std::vector<int> water;
        if (s.el == BOLT && e.is_water(s.x, s.y)) water = e.water_distances(s.x, s.y);
        for (auto& sc : s.at) {
            const Player& q = e.players[static_cast<size_t>(sc.first)];
            if (!q.alive) continue;
            m.threatened[static_cast<size_t>(sc.first)][static_cast<size_t>(s.el)] += 1;
            // Estimate exposure from position, including movement within connected water.
            const int pos = e.idx(q.x, q.y);
            bool hit = s.el != BOLT ? pos == sc.second : pos == e.idx(s.x, s.y) || (!water.empty() && water[pos] >= 0);
            if (hit) m.stayed[static_cast<size_t>(sc.first)][static_cast<size_t>(s.el)] += 1;
        }
        m.seen.erase(m.seen.begin() + static_cast<long>(k));
    }
    for (const Shot& s : e.shots) {
        if (s.el == WATER) continue;
        bool known = false;
        for (const Seen& k : m.seen)
            if (k.id == s.id) known = true;
        if (known) continue;
        Seen n;
        n.id = s.id;
        n.el = s.el;
        n.x = s.x;
        n.y = s.y;
        n.t1 = s.t1;
        std::vector<char> in(e.cells.size(), 0);
        if (s.el == BOLT && e.is_water(s.x, s.y))
            for (int i : e.water_component(s.x, s.y)) in[static_cast<size_t>(i)] = 1;
        else
            in[static_cast<size_t>(e.idx(s.x, s.y))] = 1;
        for (const Player& q : e.players)
            if (q.alive && q.seat != s.owner && in[static_cast<size_t>(e.idx(q.x, q.y))]) n.at.push_back({q.seat, e.idx(q.x, q.y)});
        m.seen.push_back(n);
    }
}

bool walking(const Engine& e, const Memory& m, const Player& q) {
    const Track& t = m.tr[static_cast<size_t>(q.seat)];
    return t.dir >= 0 && e.tick - t.moved <= 4 && q.chan_el < 0 && q.stun < 2 && q.root < 2;
}

// Where q stands at tick t if it keeps walking the way it last walked (or stays if it has not walked lately).
std::pair<int, int> predict(const Engine& e, const Memory& m, const Player& q, int t) {
    int x = q.x, y = q.y;
    if (!walking(e, m, q)) return {x, y};
    const int dir = m.tr[static_cast<size_t>(q.seat)].dir;
    int next = move_ready_tick(q, e.tick, e.R.decision_ticks);
    while (next <= t) {
        int nx = x + DX[dir], ny = y + DY[dir];
        if (!e.passable(nx, ny)) break;
        x = nx;
        y = ny;
        next += e.is_water(nx, ny) ? e.R.water_move_ticks : e.R.move_ticks;
    }
    return {x, y};
}

// ---------------------------------------------------------------------------------------------------------------
// Pits (elem-0.7): nobody walks into one, a push (jet, gust, tornado) drops its victim in: pit_damage, a short stun,
// back on the last cell before the pit. Found once per decision; no pits on the map: nothing below costs anything.

struct PitMap {
    static constexpr int REACH = 4;  // the longest push: two jets in a row (a full gust next to its victim: 3)
    bool any = false;
    std::vector<int> pits;
    std::vector<uint8_t> steps;  // 9 per cell: cells a push in direction (sx, sy) moves someone until it drops them in
    std::vector<uint8_t> edge;   // next to a pit (diagonals too): a tornado can throw someone in from here

    void find(const Engine& e) {
        pits.clear();
        for (size_t i = 0; i < e.cells.size(); ++i)
            if (e.cells[i].t == PIT) pits.push_back(static_cast<int>(i));
        any = !pits.empty();
        steps.assign(any ? 9 * e.cells.size() : 0, 0);
        edge.assign(any ? e.cells.size() : 0, 0);
        for (int i : pits)
            for (int sy = -1; sy <= 1; ++sy)
                for (int sx = -1; sx <= 1; ++sx)
                    for (int k = 1; (sx || sy) && k <= REACH; ++k) {
                        const int x = i % e.w - sx * k, y = i / e.w - sy * k;
                        if (!e.passable(x, y)) break;
                        uint8_t& st = steps[static_cast<size_t>(9 * e.idx(x, y) + 3 * (sy + 1) + sx + 1)];
                        if (st == 0 || k < st) st = static_cast<uint8_t>(k);
                        if (k == 1) edge[static_cast<size_t>(e.idx(x, y))] = 1;
                    }
    }
    // Cells pushed in direction (sx, sy) from cell i until a pit, 0: no pit within `want` cells that way.
    int within(int i, int sx, int sy, int want) const {
        if (!any) return 0;
        const int st = steps[static_cast<size_t>(9 * i + 3 * (sy + 1) + sx + 1)];
        return st <= want ? st : 0;
    }
};
PitMap g_pits;

// The observation is the state before the timers run: a pit_safe of 1 is over when this decision's pushes resolve.
bool can_steer(const Rules& r, const Player& p, const Tornado& t) {
    return p.energy(WIND) >= r.steer_cost && (r.steer_range < 0 || cheb(p.x, p.y, t.x, t.y) <= r.steer_range);
}

bool fire_reaches(const Rules& r, int x, int y, int tx, int ty) {
    return r.fire_radius ? cheb(x, y, tx, ty) <= r.fire_radius : manhattan(x, y, tx, ty) <= 1;
}

bool can_fall(const Player& q) { return q.pit_safe <= 1 && q.root < 2; }

// ---------------------------------------------------------------------------------------------------------------
// Forecast: the engine played forward with nobody doing anything new (plus an optional script of my own actions).
// It records, per tick and cell, the damage and stun someone standing there would take, and which cells are water.

void restore(Engine& dst, const Engine& src) {
    dst.tick = src.tick;
    dst.w = src.w;
    dst.h = src.h;
    dst.cells = src.cells;
    dst.players = src.players;
    dst.team_board = src.team_board;
    dst.shots = src.shots;
    dst.pending_freezes = src.pending_freezes;
    dst.next_shot_id = src.next_shot_id;
    dst.tornadoes = src.tornadoes;
    dst.next_tornado_id = src.next_tornado_id;
    dst.rains = src.rains;
    dst.next_rain_id = src.next_rain_id;
    dst.barriers = src.barriers;
    dst.ring_layer = src.ring_layer;
    dst.team_out = src.team_out;
    dst.elim_order = src.elim_order;
    dst.finished = src.finished;
    dst.end_reason.clear();
    dst.seed = src.seed;
    dst.dmg_to = src.dmg_to;
    dst.events.clear();
}

struct Forecast {
    int T = 0, H = 0, N = 0;
    std::vector<uint8_t> dmg, stun, wet, paralysis;
    int guard = 0, zap_soon = 0;
    int control(int at, int k, int& ready) const {
        int duration = stun[at];
        if (guard && k >= ready && paralysis[at]) {
            ready = k + paralysis[at] + guard;
            duration = std::max<int>(duration, paralysis[at]);
        }
        return duration;
    }
    std::vector<int> risk;  // rough damage of being on a cell after the horizon (fire coming, ring coming)
    std::vector<uint8_t> threat;  // per tick: what enemies could do to someone there (see add_threat), may be empty
    std::vector<Player> after;    // everybody after the first tick (a water jet may have pushed someone)
    std::vector<int> lost;        // hp each player lost over the horizon if nobody moved (my script played)
    std::vector<int> end_cell;    // and the cell each player was left on
    std::vector<int> burn_stop;   // per player burning now: tick index from which they no longer burn (0: not burning)
    std::vector<int> wet_from;    // per player: first tick index at which they are wet (-1: not within the horizon)
    std::vector<int> fell;        // per player: first tick index at which a push dropped them into a pit (-1: never)
    std::vector<Tornado> tornadoes;  // after the first tick (my gust may have pushed, cut or ended an enemy's)
    std::string rejected;         // why the referee would reject my first scripted action (empty: accepted)
    int at(int k, int i) const { return dmg[static_cast<size_t>(k * N + i)]; }
    bool wet_at(int k, int i) const { return wet[static_cast<size_t>(std::min(k, H - 1) * N + i)] != 0; }
};

struct ScriptStep {
    int tick;
    Value act;
};

// Would this tornado, acting where it is, throw someone on (x, y) into a pit?
bool thrown_into_pit(const Engine& e, const Tornado& tw, int x, int y) {
    Player v;
    v.x = x;
    v.y = y;
    const int to = e.throw_target(tw, v);
    return to >= 0 && e.cells[static_cast<size_t>(to)].t == PIT;
}

// Work done in this decision, in units of one player simulated for one tick (about 1.75 us here): forecasts add
// their player-ticks, plans their states / 16 + 15. The sage stops looking at more casts past a fixed budget, so
// machine load does not change the search depth.
long long g_work = 0;

void run_forecast(const Engine& base, Engine& sim, Forecast& F, int H, int me, const std::vector<ScriptStep>& script,
                  bool see_bolts) {
    restore(sim, base);
    for (Player& p : sim.players) {
        p.intent = -1;
        if (p.alive) p.hp += BIG_HP;  // nobody dies in a forecast: we only want what the cells do
    }
    const Rules& R = sim.R;
    H = std::max(1, std::min(H, R.max_ticks - base.tick));
    const int N = sim.w * sim.h;
    F.guard = R.paralysis_safe_ticks;
    if (F.guard) F.paralysis.assign(static_cast<size_t>(H * N), 0);
    F.zap_soon = 0;
    F.T = base.tick;
    F.H = H;
    F.N = N;
    F.dmg.assign(static_cast<size_t>(H * N), 0);
    F.stun.assign(static_cast<size_t>(H * N), 0);
    F.wet.assign(static_cast<size_t>(H * N), 0);
    F.risk.assign(static_cast<size_t>(N), 0);
    std::vector<Value> acts(sim.players.size()), eff;
    std::vector<int> hp0;
    for (const Player& p : sim.players) hp0.push_back(p.hp);
    const int dt = R.decision_ticks;
    // a fresh ignition burns burning_dpt a tick for burning_ticks unless put out: count about half of it on the cell
    // where it happens (a fireball's landing cell, a flame line, a fire tornado's 3x3)
    const int ignite = R.burning_dpt * R.burning_ticks / 2;
    F.burn_stop.assign(sim.players.size(), 0);
    F.wet_from.assign(sim.players.size(), -1);
    F.fell.assign(sim.players.size(), -1);
    // nobody who climbed out of a pit just now falls again; the cells are priced for me
    const int push_safe = me >= 0 ? base.players[static_cast<size_t>(me)].tornado_push_safe : 0;
    const int pit_safe = me >= 0 ? base.players[static_cast<size_t>(me)].pit_safe : 0;
    std::vector<char> burning0(sim.players.size(), 0);
    for (size_t s = 0; s < sim.players.size(); ++s) {
        burning0[s] = sim.players[s].alive && sim.players[s].burning > 0;
        if (burning0[s]) F.burn_stop[s] = -1;  // still open
        if (sim.players[s].alive && sim.players[s].wet > 0) F.wet_from[s] = 0;
    }
    for (int k = 0; k < H; ++k) {
        const int t = sim.tick;
        for (const Player& q : sim.players) g_work += q.alive ? 1 : 0;
        if ((t - F.T) % dt == 0) {
            for (Value& a : acts) a = Value::make_object();
            for (const ScriptStep& s : script)
                if (s.tick == t && me >= 0) acts[static_cast<size_t>(me)] = s.act;
            sim.tick_once(&acts, &eff);
            if (k == 0) {
                F.rejected.clear();
                if (me >= 0 && static_cast<size_t>(me) < eff.size())
                    if (const Value* rv = eff[static_cast<size_t>(me)].find("rejected")) F.rejected = rv->str_val;
            }
        } else {
            sim.tick_once(nullptr, nullptr);
        }
        if (k == 0) {
            F.after = sim.players;
            F.tornadoes = sim.tornadoes;
        }
        for (size_t s = 0; s < sim.players.size(); ++s) {
            const Player& sp = sim.players[s];
            if (burning0[s] && F.burn_stop[s] < 0 && sp.burning == 0) F.burn_stop[s] = k;
            if (F.wet_from[s] < 0 && sp.alive && sp.wet > 0) F.wet_from[s] = k;
        }
        uint8_t* D = &F.dmg[static_cast<size_t>(k * N)];
        uint8_t* S = &F.stun[static_cast<size_t>(k * N)];
        uint8_t* W = &F.wet[static_cast<size_t>(k * N)];
        for (int i = 0; i < N; ++i) {
            const Cell& c = sim.cells[static_cast<size_t>(i)];
            D[i] = static_cast<uint8_t>(c.t == MAGMA ? R.ring_dpt : c.burn > 0 ? R.fire_dpt : 0);
            W[i] = sim.is_water(c) ? 1 : 0;
        }
        auto add = [&](int i, int dmg, int st) {
            D[i] = static_cast<uint8_t>(std::min(255, D[i] + dmg));
            S[i] = static_cast<uint8_t>(std::max<int>(S[i], st));
        };
        auto electric = [&](int i, int dmg, int st) {
            add(i, dmg, F.guard ? 0 : st);
            if (F.guard && st) {
                auto& pa = F.paralysis[k * N + i];
                pa = static_cast<uint8_t>(std::max<int>(pa, st));
            }
        };
        // tornadoes that acted this tick: whoever stands on their cell is hit (a fire tornado harder)
        for (const Tornado& tw : sim.tornadoes)
            if (tw.next_move == t + R.tornado_move) {
                const int dmg = tw.kind == TK_FIRE ? R.tornado_fire_damage + ignite : tw.kind == TK_STORM ? R.storm_damage : R.tornado_damage;
                for (int y = std::max(0, tw.y - R.tornado_radius); y <= std::min(sim.h - 1, tw.y + R.tornado_radius); ++y)
                    for (int x = std::max(0, tw.x - R.tornado_radius); x <= std::min(sim.w - 1, tw.x + R.tornado_radius); ++x) {
                        const int i = sim.idx(x, y);
                        add(i, dmg, 0);  // Storm tornadoes shove and interrupt but never paralyse.
                        if (g_pits.any && g_pits.edge[static_cast<size_t>(i)] && k >= pit_safe && k + 1 >= push_safe && thrown_into_pit(sim, tw, x, y))
                            add(i, R.pit_damage, R.pit_stun);
                    }
            }
        // flames sprayed this tick: every cell of the line burns whoever stands there
        for (const Player& p : sim.players)
            if (p.alive && p.flame_tick == t && p.flame_dir >= 0)
                for (int j = 1; j <= p.flame_len; ++j) {
                    int x = p.x + DX[p.flame_dir] * j, y = p.y + DY[p.flame_dir] * j;
                    if (sim.inside(x, y) && sim.passable(x, y)) add(sim.idx(x, y), R.flame_damage + ignite, 0);
                }
        for (const Value& ev : sim.events) {
            const Value* tv = ev.find("type");
            if (!tv || !tv->is_string()) continue;
            const std::string& type = tv->str_val;
            if (type == "gust") {  // pushed against a wall: the impact lands where the push left them
                if (const Value* pv = ev.find("pushed"))
                    for (const Value& v : pv->arr_val)
                        if (v.arr_val.size() >= 6 && v.arr_val[5].num_val > 0)
                            add(sim.idx(static_cast<int>(v.arr_val[3].num_val), static_cast<int>(v.arr_val[4].num_val)),
                                static_cast<int>(v.arr_val[5].num_val), 0);
                continue;
            }
            if (type == "tornado_hit") continue;  // counted above from where the tornadoes act
            if (type == "fall") {
                int& f = F.fell[static_cast<size_t>(ev.get_int("seat"))];
                if (f < 0) f = k;
                continue;
            }
            if (type == "shatter") {
                int sx = static_cast<int>(ev.get_int("x")), sy = static_cast<int>(ev.get_int("y"));
                if (sim.inside(sx, sy)) add(sim.idx(sx, sy), static_cast<int>(ev.get_int("damage")), 0);
                continue;
            }
            if (type == "chain") {  // every hop: its damage where it struck, or the whole water if it stood in water
                if (!see_bolts) continue;
                if (const Value* hv = ev.find("hops"))
                    for (const Value& h : hv->arr_val) {
                        if (h.arr_val.size() < 5) continue;
                        const int hx = static_cast<int>(h.arr_val[1].num_val), hy = static_cast<int>(h.arr_val[2].num_val);
                        const int dmg = static_cast<int>(h.arr_val[3].num_val);
                        if (h.arr_val[4].num_val > 0) {
                            std::vector<int> comp;
                            std::vector<int> wd = sim.water_distances(hx, hy, &comp);
                            for (int i : comp) electric(i, R.zap_damage_at(dmg, wd[static_cast<size_t>(i)]), R.zap_stun_at(wd[static_cast<size_t>(i)]));
                        } else {  // on dry ground it paralyses only a wet victim
                            const int v = static_cast<int>(h.arr_val[0].num_val);
                            const bool wet_v = v >= 0 && v < static_cast<int>(sim.players.size()) && sim.players[static_cast<size_t>(v)].wet > 0;
                            electric(sim.idx(hx, hy), dmg, wet_v ? R.zap_stun : 0);
                        }
                    }
                continue;
            }
            if (type == "collapse") {  // a falling tower crushes its line
                if (const Value* cv = ev.find("cells"))
                    for (const Value& xy : cv->arr_val)
                        add(sim.idx(static_cast<int>(xy.arr_val[0].num_val), static_cast<int>(xy.arr_val[1].num_val)),
                            R.collapse_damage, R.collapse_stun);
                continue;
            }
            if (type == "splash") {
                int sx = static_cast<int>(ev.get_int("x")), sy = static_cast<int>(ev.get_int("y"));
                if (sim.inside(sx, sy)) {
                    if (R.water_hit_damage > 0) add(sim.idx(sx, sy), R.water_hit_damage, 0);
                    if (R.water_splash_damage > 0)
                        for (int dy = -1; dy <= 1; ++dy)
                            for (int dx = -1; dx <= 1; ++dx)
                                if ((dx || dy) && sim.inside(sx + dx, sy + dy))
                                    add(sim.idx(sx + dx, sy + dy), R.water_splash_damage, 0);
                }
                if (const Value* pv = ev.find("pushed"))
                    for (const Value& v : pv->arr_val)
                        if (v.arr_val.size() >= 6 && v.arr_val[5].num_val > 0)
                            add(sim.idx(static_cast<int>(v.arr_val[3].num_val), static_cast<int>(v.arr_val[4].num_val)),
                                static_cast<int>(v.arr_val[5].num_val), 0);
                continue;
            }
            if (type != "blast" && type != "strike" && type != "zap" && type != "spear_hit" && type != "jet" &&
                type != "freeze" && type != "ice_blast")
                continue;
            int x = static_cast<int>(ev.get_int("x")), y = static_cast<int>(ev.get_int("y"));
            if (!sim.inside(x, y)) continue;
            if (type == "freeze" || type == "ice_blast") {  // frozen cells: damage, and stuck there (a root)
                if (const Value* cv = ev.find("cells"))
                    for (const Value& xy : cv->arr_val)
                        add(sim.idx(static_cast<int>(xy.arr_val[0].num_val), static_cast<int>(xy.arr_val[1].num_val)),
                            R.freeze_damage, R.root_ticks);
                if (type == "ice_blast") add(sim.idx(x, y), R.ice_ball_damage, 0);
                // wet players next to it are frozen in place even on ground that cannot freeze
                if (const Value* vv = ev.find("victims"))
                    for (const Value& v : vv->arr_val) {
                        const int s = static_cast<int>(v.num_val);
                        if (s < 0 || s >= static_cast<int>(sim.players.size())) continue;
                        add(sim.idx(sim.players[static_cast<size_t>(s)].x, sim.players[static_cast<size_t>(s)].y), 0, R.root_ticks);
                    }
            } else if (type == "blast") add(sim.idx(x, y), R.fire_hit_damage + ignite, 0);
            else if (type == "jet") {
                const int volt = static_cast<int>(ev.get_int("damage"));  // a surge: the spear charge the jet carries
                const Value* fv = ev.find("from");
                if (fv && fv->is_array() && fv->arr_val.size() == 2) {
                    const int from = sim.idx(static_cast<int>(fv->arr_val[0].num_val), static_cast<int>(fv->arr_val[1].num_val));
                    const Value* to = ev.find("to");
                    // a later jet into a pit can be stepped away from; one now (F.fell 0) is counted on its victim
                    const bool pit = k > 0 && to && to->arr_val.size() == 2 &&
                                     sim.cell(static_cast<int>(to->arr_val[0].num_val), static_cast<int>(to->arr_val[1].num_val)).t == PIT;
                    electric(from, R.jet_damage + volt + static_cast<int>(ev.get_int("impact")), volt ? R.zap_stun : 0);
                    if (pit) add(from, R.pit_damage, R.pit_stun);
                }
                if (volt > 0) {
                    const int d = dir_from(ev.get_string("dir"));
                    const int len = static_cast<int>(ev.get_int("len"));
                    std::vector<int> origins;
                    if (d >= 0 && len > 0) {
                        for (int step = 1; step <= len; ++step) {
                            const int cx = x + DX[d] * step, cy = y + DY[d] * step;
                            if (sim.inside(cx, cy) && sim.is_water(cx, cy)) origins.push_back(sim.idx(cx, cy));
                        }
                    }
                    if (!origins.empty()) {
                        std::vector<int> comp;
                        std::vector<int> wd = sim.water_distances(origins, &comp);
                        for (int i : comp) electric(i, R.zap_damage_at(volt, wd[static_cast<size_t>(i)]), R.zap_stun_at(wd[static_cast<size_t>(i)]));
                    }
                }
            } else if (!see_bolts) continue;
            else if (type == "strike") electric(sim.idx(x, y), R.strike_damage, R.strike_stun);
            else if (type == "zap") {
                std::vector<int> comp;
                std::vector<int> wd = sim.water_distances(x, y, &comp);
                if (me >= 0 && k <= R.bolt_delay) {
                    const Player& p = base.players[me];
                    const int dist = wd[base.idx(p.x, p.y)];
                    if (dist >= 0) F.zap_soon = std::max(F.zap_soon, R.zap_damage_at(R.zap_damage, dist));
                }
                for (int i : comp) electric(i, R.zap_damage_at(R.zap_damage, wd[static_cast<size_t>(i)]), R.zap_stun_at(wd[static_cast<size_t>(i)]));
            } else if (!ev.get_bool("wall", false)) {  // a spear: zaps the water it stops on, else hits that cell
                const int dmg = static_cast<int>(ev.get_int("damage"));
                if (ev.get_bool("zap", false)) {
                    std::vector<int> comp;
                    std::vector<int> wd = sim.water_distances(x, y, &comp);
                    for (int i : comp) electric(i, R.zap_damage_at(dmg, wd[static_cast<size_t>(i)]), R.zap_stun_at(wd[static_cast<size_t>(i)]));
                } else {  // a wet victim can be paralysed
                    int st = R.spear_stun;
                    if (const Value* vv = ev.find("victims"))
                        for (const Value& v : vv->arr_val) {
                            const int s = static_cast<int>(v.num_val);
                            if (s >= 0 && s < static_cast<int>(sim.players.size()) && sim.players[static_cast<size_t>(s)].wet > 0)
                                st = std::max(st, R.zap_stun);
                        }
                    electric(sim.idx(x, y), dmg, st);
                }
            }
        }
        sim.events.clear();
    }
    for (size_t s = 0; s < sim.players.size(); ++s)
        if (burning0[s] && F.burn_stop[s] < 0) F.burn_stop[s] = H + sim.players[s].burning;
    F.lost.assign(sim.players.size(), 0);
    F.end_cell.assign(sim.players.size(), 0);
    for (size_t s = 0; s < sim.players.size(); ++s) {
        F.lost[s] = std::max(0, hp0[s] - sim.players[s].hp);
        F.end_cell[s] = sim.idx(sim.players[s].x, sim.players[s].y);
    }
    // after the horizon: fire about to arrive, fire still burning, the ring
    const int end = F.T + H;
    for (int y = 0; y < sim.h; ++y)
        for (int x = 0; x < sim.w; ++x) {
            const int i = sim.idx(x, y);
            const Cell& c = sim.cell(x, y);
            int r = 0;
            if (c.t == MAGMA) r = 80;
            else if (c.burn > 0) r = R.fire_dpt * std::min(c.burn, 10);
            else if (sim.flammable(c)) {
                int near = 9;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx) {
                        int md = std::abs(dx) + std::abs(dy);
                        if (md == 0 || md > 2 || !sim.inside(x + dx, y + dy)) continue;
                        if (sim.burning(sim.cell(x + dx, y + dy))) near = std::min(near, md);
                    }
                if (near == 1) r = 9;
                else if (near == 2) r = 3;
            }
            int layer = sim.layer_of(x, y);
            if (layer >= sim.ring_layer && layer <= sim.last_ring_layer() && c.t != MAGMA) {
                int dtk = sim.ring_tick(layer) - end;
                if (dtk <= 20) r += 60;
                else if (dtk <= 50) r += 20;
                else if (dtk <= 80) r += 6;
            }
            F.risk[static_cast<size_t>(i)] = r;
        }
}

std::vector<int> walk_dist(const Engine& e, const std::vector<int>& from, bool avoid_water = false);
std::vector<int> source_cells(const Engine& e, int el, bool dry_only);

// Cells from which an enemy's jet, gust or steered tornado drops me into a pit, in quarter damage points per tick.
void pit_threat(const Engine& e, const Player& p, const std::vector<Tornado>& tornadoes, std::vector<uint8_t>& pit) {
    const Rules& R = e.R;
    pit.assign(e.cells.size(), 0);
    auto bump = [&](int i, int amount) {
        pit[static_cast<size_t>(i)] = static_cast<uint8_t>(std::max<int>(pit[static_cast<size_t>(i)], amount));
    };
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team || q.stun >= 2) continue;
        if (q.energy(WATER) >= R.jet_cost)
            for (int o = -1; o < 4; ++o) {  // a jet from where it stands, or from one step away
                const int ox = q.x + (o < 0 ? 0 : DX[o]), oy = q.y + (o < 0 ? 0 : DY[o]);
                if (o >= 0 && (q.root >= 2 || !e.passable(ox, oy))) continue;
                for (int d = 0; d < 4; ++d)
                    for (int j = 1; j <= R.jet_range; ++j) {
                        const int x = ox + DX[d] * j, y = oy + DY[d] * j;
                        if (e.stops_beam(x, y)) break;
                        if (e.passable(x, y) && g_pits.within(e.idx(x, y), DX[d], DY[d], R.jet_push)) bump(e.idx(x, y), o < 0 ? PIT_NOW : PIT_SOON);
                        const int who = e.player_at(x, y);
                        if (who >= 0 && who != p.seat && who != q.seat) break;
                    }
            }
        if (q.energy(WIND) >= 1) {
            const int r = R.gust_radius(std::min(R.gust_max, q.energy(WIND)));
            for (int y = std::max(0, q.y - r); y <= std::min(e.h - 1, q.y + r); ++y)
                for (int x = std::max(0, q.x - r); x <= std::min(e.w - 1, q.x + r); ++x) {
                    if ((x == q.x && y == q.y) || !e.passable(x, y)) continue;
                    const int sx = x > q.x ? 1 : x < q.x ? -1 : 0, sy = y > q.y ? 1 : y < q.y ? -1 : 0;
                    if (g_pits.within(e.idx(x, y), sx, sy, r + 1 - cheb(x, y, q.x, q.y))) bump(e.idx(x, y), PIT_NOW);
                }
        }
    }
    for (const Tornado& tw : tornadoes) {
        const Player& o = e.players[static_cast<size_t>(tw.owner)];
        if (!o.alive || o.team == p.team || !can_steer(R, o, tw)) continue;
        const int reach = R.tornado_radius + 2;
        for (int y = std::max(0, tw.y - reach); y <= std::min(e.h - 1, tw.y + reach); ++y)
            for (int x = std::max(0, tw.x - reach); x <= std::min(e.w - 1, tw.x + reach); ++x)
                if (g_pits.edge[static_cast<size_t>(e.idx(x, y))]) bump(e.idx(x, y), PIT_SOON);
    }
}

// What enemies could do to someone standing on a cell, per tick, in quarter damage points:
//  - water with no dry cell next to it, within reach of an enemy holding lightning (or who can fetch some at a
//    pylon by then; not one stuck deep in the same water): a bolt cast after you see it still lands before you
//    can wade out (conducted damage);
//  - water at the edge: you can step out if you are not stunned, a small price;
//  - next to an enemy holding fire: a fireball from there lands before you can step away;
//  - in line with an enemy holding fire, within flame range: a flame burns you before you see it;
//  - in line with an enemy holding water, where its jet would push you into fire, magma or (lightning about) water;
//  - on a clear line from an enemy charging a lightning spear, within the range it is about to have;
//  - where an enemy's push would drop me into a pit (pit_threat).
void add_threat(const Engine& e, Forecast& F, int me, bool bolts, bool fire) {
    const int N = F.N;
    const Rules& R = e.R;
    F.threat.assign(static_cast<size_t>(F.H * N), 0);
    const Player& p = e.players[static_cast<size_t>(me)];
    std::vector<uint8_t> near(static_cast<size_t>(N), 0), soon(static_cast<size_t>(N), 0);
    std::vector<const Player*> zappers;
    std::vector<int> from_k;  // tick index from which each zapper could have a bolt land
    std::vector<int> to_pylon;
    auto bump = [&](std::vector<uint8_t>& v, int x, int y, int amount) {
        size_t i = static_cast<size_t>(e.idx(x, y));
        v[i] = static_cast<uint8_t>(std::min(255, std::max<int>(v[i], amount)));
    };
    // where an enemy's push would drop me into a pit, from the tick I can fall again (every style fears this)
    std::vector<uint8_t> pit;
    if (g_pits.any && p.pit_safe < F.H) pit_threat(e, p, F.tornadoes, pit);
    const bool wet_me = F.after[static_cast<size_t>(me)].wet > R.decision_ticks;  // (a gust dries me)
    bool lightning = false;
    for (const Player& q : e.players)
        if (q.alive && q.team != p.team && q.energy(BOLT) >= std::min(g_cost[BOLT], R.spear_min * R.spear_cost))
            lightning = true;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        if (bolts && nc(q, BOLT) > 0) {
            zappers.push_back(&q);
            from_k.push_back(0);
        } else if (bolts) {
            if (to_pylon.empty()) to_pylon = walk_dist(e, source_cells(e, BOLT, false));
            int d = to_pylon[static_cast<size_t>(e.idx(q.x, q.y))];
            int k = d == INF ? INF : d * e.R.move_ticks + g_draw_ticks + 2 + e.R.bolt_delay;
            if (k < F.H) {
                zappers.push_back(&q);
                from_k.push_back(k);
            }
        }
        if (fire && nc(q, FIRE) > 0)
            for (int y = std::max(0, q.y - 2); y <= std::min(e.h - 1, q.y + 2); ++y)
                for (int x = std::max(0, q.x - 2); x <= std::min(e.w - 1, q.x + 2); ++x) {
                    int d = cheb(x, y, q.x, q.y);
                    bump(near, x, y, d <= 1 ? 8 : 4);
                }
        if (q.stun >= 2) continue;
        // jets from a step away (it moves before it jets in the same tick), priced only when they end in magma
        if (bolts && q.energy(WATER) >= R.jet_cost && q.root < 2)
            for (int o = 0; o < 4; ++o) {
                const int ox = q.x + DX[o], oy = q.y + DY[o];
                if (!e.passable(ox, oy)) continue;
                for (int d = 0; d < 4; ++d)
                    for (int j = 1; j <= R.jet_range; ++j) {
                        int x = ox + DX[d] * j, y = oy + DY[d] * j;
                        if (e.stops_beam(x, y)) break;
                        int px = x, py = y;
                        for (int st = 0; st < R.jet_push && e.passable(px + DX[d], py + DY[d]); ++st) {
                            px += DX[d];
                            py += DY[d];
                        }
                        if ((px != x || py != y) && e.cell(px, py).t == MAGMA) bump(near, x, y, 40);
                        int who = e.player_at(x, y);
                        if (who >= 0 && who != me) break;
                    }
            }
        for (int d = 0; d < 4; ++d) {
            const bool flame = fire && q.energy(FIRE) >= 2 * R.flame_cost;
            const bool jet = bolts && q.energy(WATER) >= R.jet_cost;
            const int len = std::max(flame ? R.flame_range : 0, jet ? R.jet_range : 0);
            bool shielded = false;  // a jet stops at the first player
            for (int j = 1; j <= len; ++j) {
                int x = q.x + DX[d] * j, y = q.y + DY[d] * j;
                if (e.stops_beam(x, y)) break;
                if (flame && j <= R.flame_range) bump(near, x, y, 8);
                if (jet && !shielded && j <= R.jet_range) {
                    int px = x, py = y;
                    for (int s = 0; s < R.jet_push && e.passable(px + DX[d], py + DY[d]); ++s) {
                        px += DX[d];
                        py += DY[d];
                    }
                    // priced by what the push lands in: magma kills, fire hurts, water waits for lightning, a wall
                    // costs the rest of the push (a jet every jet_cooldown ticks, about every third one aimed here)
                    int pi = e.idx(px, py);
                    const int left = R.jet_push - std::abs(px - x) - std::abs(py - y);
                    if (left > 0) bump(near, x, y, left * R.jet_impact * 4 / (3 * R.jet_cooldown));
                    if (px != x || py != y) {
                        if (e.cell(px, py).t == MAGMA) bump(near, x, y, 48);
                        else if (F.at(0, pi) > 0) bump(near, x, y, 16);
                        else if (lightning && F.wet_at(0, pi) && !F.wet_at(0, e.idx(x, y))) bump(near, x, y, 12);
                    }
                }
                int who = e.player_at(x, y);
                if (who >= 0 && who != me) shielded = true;
            }
        }
        // gusts: a burst of air round the enemy, radius r(P); someone at distance d is pushed r + 1 - d cells
        // straight away from it; priced by what that push does (magma, fire, water near lightning, a wall)
        if ((bolts || fire) && q.energy(WIND) >= 2) {
            const int P = std::min(R.gust_max, q.energy(WIND)), r = R.gust_radius(P);
            for (int y = std::max(0, q.y - r); y <= std::min(e.h - 1, q.y + r); ++y)
                for (int x = std::max(0, q.x - r); x <= std::min(e.w - 1, q.x + r); ++x) {
                    if ((x == q.x && y == q.y) || !e.passable(x, y)) continue;
                    const int want = r + 1 - cheb(x, y, q.x, q.y);
                    const int sx = x > q.x ? 1 : x < q.x ? -1 : 0, sy = y > q.y ? 1 : y < q.y ? -1 : 0;
                    int px = x, py = y, moved = 0;
                    while (moved < want && e.passable(px + sx, py + sy) &&
                           (e.player_at(px + sx, py + sy) < 0 || e.player_at(px + sx, py + sy) == me)) {
                        px += sx;
                        py += sy;
                        ++moved;
                    }
                    int v = (want - moved) * R.gust_impact / 2;
                    const int li = e.idx(px, py);
                    if (moved > 0) {
                        if (e.cell(px, py).t == MAGMA) v += 48;
                        else if (F.at(0, li) > 0) v += 16;
                        else if (lightning && F.wet_at(0, li) && !F.wet_at(0, e.idx(x, y))) v += 12;
                    }
                    if (v > 0) bump(near, x, y, std::min(64, v));
                }
        }
        // chain lightning: instant inside its range; standing in water it takes the whole water; wet, it can paralyse me
        // too (next to a brazier I dry at once)
        if (bolts && q.energy(BOLT) >= R.chain_cost) {
            const int reach = R.chain_range + 1;
            for (int y = std::max(0, q.y - reach); y <= std::min(e.h - 1, q.y + reach); ++y)
                for (int x = std::max(0, q.x - reach); x <= std::min(e.w - 1, q.x + reach); ++x)
                    bump(near, x, y, F.wet_at(0, e.idx(x, y)) || (wet_me && R.zap_stun && !paralysis_ready(R, p) && !e.brazier_near(x, y)) ? 10 : 4);
        }
        if (bolts && q.charging) {
            const int c2 = std::min(R.spear_max, q.charge + 2);
            const int reach = R.spear_range(c2), dmg = R.spear_damage(c2);
            for (int y = std::max(0, q.y - reach); y <= std::min(e.h - 1, q.y + reach); ++y)
                for (int x = std::max(0, q.x - reach); x <= std::min(e.w - 1, q.x + reach); ++x) {
                    if (x == q.x && y == q.y) continue;
                    Shot s;
                    s.x0 = q.x;
                    s.y0 = q.y;
                    s.x = x;
                    s.y = y;
                    const int n = s.len();
                    bool clear = true;
                    for (int j = 1; j < n && clear; ++j) {
                        auto c = s.at(j);
                        if (e.stops_beam(c.first, c.second)) clear = false;
                    }
                    if (clear) bump(soon, x, y, std::min(200, e.is_water(x, y) ? dmg : dmg / 2));
                }
        }
    }
    // In freeze range of an enemy holding ice: it can root me there for root_ticks, so standing there costs what
    // the forecast does to that cell meanwhile (fire coming, lightning landing), and a little for what the other
    // enemies could throw at a target that cannot step aside.
    std::vector<uint8_t> freezable(static_cast<size_t>(N), 0);
    bool freezers = false;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team || q.energy(ICE) < 1 || q.stun >= 2) continue;
        freezers = true;
        // a freezer that can follow up (a spear charged meanwhile, a fireball) makes the root cost more
        const int follow = q.energy(BOLT) >= 2 * R.spear_min ? R.spear_damage(R.cast_cooldown - R.decision_ticks) / 2
                           : has_cast(q, FIRE)               ? R.fire_hit_damage / 2
                                                             : 0;
        const int reach = R.range[ICE] + 1;
        for (int y = std::max(0, q.y - reach); y <= std::min(e.h - 1, q.y + reach); ++y)
            for (int x = std::max(0, q.x - reach); x <= std::min(e.w - 1, q.x + reach); ++x) {
                uint8_t& f = freezable[static_cast<size_t>(e.idx(x, y))];
                f = static_cast<uint8_t>(std::max<int>(f, 1 + follow));
            }
    }
    std::vector<int> stuck;  // per cell: damage over the next root_ticks from the tick being filled (sliding window)
    if (freezers) {
        stuck.assign(static_cast<size_t>(N), 0);
        for (int i = 0; i < N; ++i)
            for (int k = 0; k < std::min(F.H, R.root_ticks); ++k) stuck[static_cast<size_t>(i)] += F.at(k, i);
    }
    int throwers = 0;
    for (const Player& q : e.players)
        if (q.alive && q.team != p.team && (has_cast(q, FIRE) || has_cast(q, BOLT))) ++throwers;
    // an enemy's tornado can be steered at me, a cell every move_ticks, as long as its owner feeds it; a gust of mine in
    // the first tick has pushed it away, cut its time or blown it out
    struct Chase {
        int x, y, v, until;
    };
    std::vector<Chase> chases;
    for (const Tornado& tw : F.tornadoes) {
        const Player& o = e.players[static_cast<size_t>(tw.owner)];
        if (!o.alive || o.team == p.team || !can_steer(R, o, tw)) continue;
        const int left = tw.end - e.tick + o.energy(WIND) / std::max(1, R.steer_cost) * R.steer_refill;
        chases.push_back({tw.x, tw.y, tw.kind == TK_FIRE ? 10 : tw.kind == TK_STORM ? 14 : 5, std::min(left, R.tornado_ticks)});
    }
    // a tower that is about to fall (burning low, or low enough for one more blow): the lines it can fall along
    for (int i = 0; i < N; ++i) {
        const Cell& tc = e.cells[static_cast<size_t>(i)];
        if (tc.t != TOWER) continue;
        const bool soon = (tc.burn > 0 && tc.hp <= 2 * R.tower_burn * 10) || tc.hp <= R.fire_hit_damage;
        if (!soon && tc.hp > R.strike_damage) continue;
        const int v = soon ? 20 : 6;
        for (int d = 0; d < 4; ++d) {
            const int side = (d + 1) % 4;
            int tip_x = i % e.w, tip_y = i / e.w;
            for (int k = 1; k <= R.tower_fall; ++k) {
                int x = i % e.w + DX[d] * k, y = i / e.w + DY[d] * k;
                if (e.stops_beam(x, y)) break;
                bump(near, x, y, v);
                tip_x = x;
                tip_y = y;
                if (R.tower_fall_width >= 3) {
                    if (e.inside(x + DX[side], y + DY[side]) && !e.stops_beam(x + DX[side], y + DY[side]))
                        bump(near, x + DX[side], y + DY[side], v);
                    if (e.inside(x - DX[side], y - DY[side]) && !e.stops_beam(x - DX[side], y - DY[side]))
                        bump(near, x - DX[side], y - DY[side], v);
                }
            }
            if (R.tower_fall_width == 2 && (tip_x != i % e.w || tip_y != i / e.w))
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (e.inside(tip_x + dx, tip_y + dy) && !e.stops_beam(tip_x + dx, tip_y + dy))
                            bump(near, tip_x + dx, tip_y + dy, v);
        }
    }
    // an enemy strike already falling: the cells round its target too (rain or a puddle thrown under me turns a near
    // miss into a zap); the further, the better until it lands
    std::vector<std::pair<int, int>> strike_k;  // (cell, landing tick index)
    if (bolts)
        for (const Shot& sh : e.shots) {
            if (sh.skill != SK_STRIKE || e.players[static_cast<size_t>(sh.owner)].team == p.team) continue;
            const Player& o = e.players[static_cast<size_t>(sh.owner)];
            const int rad = o.energy(WATER) >= std::min(R.rain_cost, R.cost[WATER]) ? 2 : 1;
            for (int y = std::max(0, sh.y - rad); y <= std::min(e.h - 1, sh.y + rad); ++y)
                for (int x = std::max(0, sh.x - rad); x <= std::min(e.w - 1, sh.x + rad); ++x)
                    if (x != sh.x || y != sh.y) strike_k.push_back({e.idx(x, y), sh.t1 - e.tick});
        }
    std::vector<int> label(static_cast<size_t>(N));
    std::vector<int> stack;
    const int reach = e.R.range[BOLT] + 2;
    for (int k = 0; k < F.H; ++k) {
        uint8_t* Tk = &F.threat[static_cast<size_t>(k * N)];
        for (int i = 0; i < N; ++i)
            Tk[i] = static_cast<uint8_t>(std::min(255, near[static_cast<size_t>(i)] + (k < 10 ? soon[static_cast<size_t>(i)] : 0)));
        for (const Chase& ch : chases) {
            const int cr = R.tornado_radius + 2;
            for (int y = std::max(0, ch.y - cr); k < ch.until && y <= std::min(e.h - 1, ch.y + cr); ++y)
                for (int x = std::max(0, ch.x - cr); x <= std::min(e.w - 1, ch.x + cr); ++x) {
                    uint8_t& t = Tk[e.idx(x, y)];
                    t = static_cast<uint8_t>(std::max<int>(t, ch.v));
                }
        }
        if (!pit.empty() && k + 1 >= p.pit_safe)
            for (int i = 0; i < N; ++i) Tk[i] = static_cast<uint8_t>(std::min(255, Tk[i] + pit[static_cast<size_t>(i)]));
        for (const auto& sk : strike_k)
            if (k <= sk.second) Tk[sk.first] = static_cast<uint8_t>(std::min(255, Tk[sk.first] + 24));
        if (freezers) {
            for (int i = 0; i < N; ++i) {
                // a freeze is a one-off cost paid now and then, not every tick: keep the per-tick price modest so
                // that being in range never beats the ring or the fight
                if (freezable[static_cast<size_t>(i)])
                    Tk[i] = static_cast<uint8_t>(std::min(255, Tk[i] + std::min(24, stuck[static_cast<size_t>(i)] / 2 + std::min(throwers, 2) +
                                                                                    (freezable[static_cast<size_t>(i)] - 1) / 3)));
                // slide the window one tick on
                stuck[static_cast<size_t>(i)] -= F.at(k, i);
                if (k + R.root_ticks < F.H) stuck[static_cast<size_t>(i)] += F.at(k + R.root_ticks, i);
            }
        }
        if (zappers.empty()) continue;
        const uint8_t* W = &F.wet[static_cast<size_t>(k * N)];
        std::fill(label.begin(), label.end(), -1);
        int labels = 0;
        for (int i0 = 0; i0 < N; ++i0) {
            if (!W[i0] || label[static_cast<size_t>(i0)] >= 0) continue;
            label[static_cast<size_t>(i0)] = labels;
            stack.assign(1, i0);
            while (!stack.empty()) {
                int i = stack.back();
                stack.pop_back();
                int x = i % e.w, y = i / e.w;
                for (int d = 0; d < 4; ++d) {
                    int nx = x + DX[d], ny = y + DY[d];
                    if (!e.inside(nx, ny)) continue;
                    int n = e.idx(nx, ny);
                    if (!W[n] || label[static_cast<size_t>(n)] >= 0) continue;
                    label[static_cast<size_t>(n)] = labels;
                    stack.push_back(n);
                }
            }
            ++labels;
        }
        auto edge = [&](int x, int y) {  // a dry, cool cell to step out onto
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (e.passable(nx, ny) && !W[e.idx(nx, ny)] && F.at(k, e.idx(nx, ny)) == 0) return true;
            }
            return false;
        };
        std::vector<int> stuck_in;  // components a zapper cannot leave in time
        for (const Player* q : zappers) {
            int qi = e.idx(q->x, q->y);
            stuck_in.push_back(W[qi] && !edge(q->x, q->y) ? label[static_cast<size_t>(qi)] : -2);
        }
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                const int i = e.idx(x, y);
                if (!W[i]) continue;
                bool threatened = false;
                for (size_t z = 0; z < zappers.size(); ++z) {
                    if (k < from_k[z] || cheb(x, y, zappers[z]->x, zappers[z]->y) > reach) continue;
                    if (stuck_in[z] == label[static_cast<size_t>(i)]) continue;
                    threatened = true;
                }
                if (!threatened) continue;
                Tk[i] = static_cast<uint8_t>(std::min(255, Tk[i] + (edge(x, y) ? 4 : 32)));
            }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Planner: the cheapest way through a forecast (damage taken + stun + a terminal cost on the cell reached),
// over states "ready to move from cell i at tick T+k". Moves take move_ticks (water: water_move_ticks); a player
// that does not move on a decision tick waits for the next one.

struct PlanQuery {
    int x = 0, y = 0;
    int ready = 0;    // absolute tick of the first possible move
    int forced = -1;  // the first move must go this way (if it can happen in the current decision window)
    int horizon = 1000;
    const std::vector<int>* term = nullptr;         // extra terminal cost per cell
    const std::vector<uint8_t>* blocked = nullptr;  // cells taken by other players (only for the first moves)
    const std::vector<uint8_t>* walls = nullptr;    // cells that cannot be entered at all (a wall the plan raises)
    bool threat = false;                            // also pay the forecast's threat per tick
    int burn_until = 0;  // burning: pays burn_dpt a tick before this tick index, until the plan stands in water
    int burn_dpt = 0, ready_pa = 0;
};

struct PlanResult {
    double cost = INF;  // damage + stun + risk + terminal (+ a little of the terminal cost for every tick spent)
    double dmg = 0;     // damage + stun part
    int first = -1;     // first move of the best plan, -1 = stay
    int end = -1;       // cell reached at the horizon
};

// Costs inside the planner are in 1/SCALE damage; every tick on a cell also costs that cell's terminal cost / SCALE,
// so of two plans that end equally well the one that gets there sooner wins.
constexpr int SCALE = 64;

class Planner {
public:
    PlanResult run(const Engine& e, const Forecast& F, const PlanQuery& q) {
        const int N = F.N, H = std::max(0, std::min(q.horizon, F.H));
        const int dt = e.R.decision_ticks;
        // layer 0: still burning (only when q.burn_until > 0), layer 1: not burning
        layers_ = q.burn_until > 0 ? 2 : 1;
        HN_ = (H + 1) * N;
        const size_t cells = static_cast<size_t>(layers_ * HN_);
        best_.assign(cells, INF);
        first_.assign(cells, -2);
        // Keep the protection window of the cheapest path to each state.
        if (F.guard) ready_.resize(cells);
        if (static_cast<int>(bucket_.size()) < H + 1) bucket_.resize(static_cast<size_t>(H + 1));
        for (int k = 0; k <= H; ++k) bucket_[static_cast<size_t>(k)].clear();
        PlanResult res;
        const int s0 = e.idx(q.x, q.y);
        int c0 = 0;
        const uint8_t* thr = q.threat && !F.threat.empty() ? F.threat.data() : nullptr;
        if (layers_ == 2) {
            flam_.assign(static_cast<size_t>(N), 0);
            for (int i = 0; i < N; ++i) flam_[static_cast<size_t>(i)] = e.flammable(e.cells[static_cast<size_t>(i)]) ? 1 : 0;
        }
        const uint8_t* flam = layers_ == 2 ? flam_.data() : nullptr;
        const int fdpt = e.R.fire_dpt;
        Burn burn{q.burn_until, q.burn_dpt, layers_ == 1, flam, fdpt, q.ready_pa};
        int k0 = stay(F, H, dt, s0, 0, std::max(0, q.ready - F.T), c0, q.term, thr, burn);
        const bool forced_now = q.forced >= 0 && k0 < dt;
        relax(burn.out && layers_ == 2 ? 1 : 0, k0, s0, c0, -1, N, F.guard, burn.ready_pa);
        long long states = 0;
        for (int k = k0; k < H; ++k) {
            std::vector<int>& b = bucket_[static_cast<size_t>(k)];
            states += static_cast<long long>(b.size());
            for (size_t bi = 0; bi < b.size(); ++bi) {
                const int L = layers_ == 2 ? b[bi] / N : 0;
                const int i = b[bi] % N;
                const size_t at = static_cast<size_t>(L * HN_ + k * N + i);
                const int c = best_[at];
                const int f = first_[at];
                const bool start = k == k0 && i == s0;
                const int x = i % e.w, y = i / e.w;
                const bool out0 = layers_ == 1 || L == 1;
                if (!(start && forced_now)) {
                    int ph = (F.T + k) % dt;
                    int nk = k + (ph == 0 ? dt : dt - ph);
                    int cc = c;
                    Burn bs{q.burn_until, q.burn_dpt, out0, flam, fdpt, F.guard ? ready_[at] : 0};
                    int k2 = stay(F, H, dt, i, k, nk, cc, q.term, thr, bs);
                    relax(bs.out && layers_ == 2 ? 1 : 0, k2, i, cc, start ? -1 : f, N, F.guard, bs.ready_pa);
                }
                for (int d = 0; d < 4; ++d) {
                    if (start && forced_now && d != q.forced) continue;
                    const int nx = x + DX[d], ny = y + DY[d];
                    if (!e.passable(nx, ny)) continue;
                    const int n = e.idx(nx, ny);
                    if (q.blocked && k <= 3 && (*q.blocked)[static_cast<size_t>(n)]) continue;
                    if (q.walls && (*q.walls)[static_cast<size_t>(n)]) continue;
                    const int mt = F.wet_at(k, n) ? e.R.water_move_ticks : e.R.move_ticks;
                    int cc = c;
                    Burn bm{q.burn_until, q.burn_dpt, out0, flam, fdpt, F.guard ? ready_[at] : 0};
                    int k2 = stay(F, H, dt, n, k, k + mt, cc, q.term, thr, bm);
                    relax(bm.out && layers_ == 2 ? 1 : 0, k2, n, cc, start ? d : f, N, F.guard, bm.ready_pa);
                }
            }
        }
        long long bestv = (1LL << 60);
        for (int code : bucket_[static_cast<size_t>(H)]) {
            const int L = layers_ == 2 ? code / N : 0;
            const int i = code % N;
            long long d = best_[static_cast<size_t>(L * HN_ + H * N + i)];
            // still burning at the horizon: the rest of the burn
            if (layers_ == 2 && L == 0 && q.burn_until > H) d += static_cast<long long>(SCALE) * q.burn_dpt * (q.burn_until - H);
            long long total = d + static_cast<long long>(SCALE) *
                                      (F.risk[static_cast<size_t>(i)] + (q.term ? (*q.term)[static_cast<size_t>(i)] : 0));
            if (total < bestv) {
                bestv = total;
                res.cost = static_cast<double>(total) / SCALE;
                res.dmg = static_cast<double>(d) / SCALE;
                res.first = first_[static_cast<size_t>(L * HN_ + H * N + i)];
                res.end = i;
            }
        }
        if (res.first < -1) res.first = -1;
        g_work += 15 + states / 16;
        return res;
    }

    // A burning player: burn damage per tick before `until`, until standing in water puts it out (`out`).
    struct Burn {
        int until = 0, dpt = 0;
        bool out = true;
        const uint8_t* flam = nullptr;  // grass I would light under me (and then stand in its fire)
        int fire_dpt = 0, ready_pa = 0;
    };

    // Standing on cell i from tick index k0 until k1 (exclusive); stuns keep you there longer.
    static int stay(const Forecast& F, int H, int dt, int i, int k0, int k1, int& cost,
                    const std::vector<int>* term, const uint8_t* thr, Burn& burn) {
        int k = k0;
        const int per_tick = term ? (*term)[static_cast<size_t>(i)] : 0;
        while (k < k1 && k < H) {
            cost += SCALE * F.at(k, i) + per_tick;
            if (!burn.out) {
                if (F.wet_at(k, i)) burn.out = true;
                else if (k < burn.until) cost += SCALE * (burn.dpt + (burn.flam && burn.flam[i] ? burn.fire_dpt : 0));
            }
            if (thr) cost += SCALE * thr[k * F.N + i] / 4;
            int s = F.control(k * F.N + i, k, burn.ready_pa);
            if (s) {
                cost += SCALE * s / 2;
                int r = k + s;
                int ph = (F.T + r) % dt;
                if (ph) r += dt - ph;
                k1 = std::max(k1, r);
            }
            ++k;
        }
        return std::min(k1, H);
    }

private:
    void relax(int L, int k, int i, int c, int f, int N, int guard, int ready) {
        const size_t at = static_cast<size_t>(L * HN_ + k * N + i);
        int& b = best_[at];
        if (c >= b) return;
        if (b == INF) bucket_[static_cast<size_t>(k)].push_back(L * N + i);
        b = c;
        if (guard) ready_[at] = ready;
        first_[at] = static_cast<int8_t>(f);
    }

    int layers_ = 1, HN_ = 0;
    std::vector<uint8_t> flam_;
    std::vector<int> best_, ready_;
    std::vector<int8_t> first_;
    std::vector<std::vector<int>> bucket_;
};

// ---------------------------------------------------------------------------------------------------------------
// Shared context

enum Role { NONE, BLAZE, CORRAL, SHOVE, SOAK, ZAP, LOCK, FINISH, REFILL };
struct TeamPlan {
    int focus = -1, role = NONE;
    std::vector<int> calls;
};

struct Ctx {
    const Engine& e;
    int me;
    Memory& mem;
    Engine& sim;
    Planner& pl;
    Clock::time_point start;
    TeamPlan team{};

    const Player& self() const { return e.players[static_cast<size_t>(me)]; }
    double ms() const { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); }
    int T() const { return e.tick; }
    int dt() const { return e.R.decision_ticks; }
    bool enemy(const Player& q) const { return q.alive && q.team != self().team; }
    bool mate(const Player& q) const { return q.alive && q.team == self().team && q.seat != me; }
};

// A D5 prefix, a four-bit role, the low four bits of the game second and a
// target seat. These are intentions; nobody sees another bot's current choice.
// @element-signal {"word":13963264,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我用火力集火 {target}"}
// @element-signal {"word":13967360,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我封住 {target} 的退路"}
// @element-signal {"word":13971456,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我找机会推 {target}"}
// @element-signal {"word":13975552,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我给 {target} 铺水"}
// @element-signal {"word":13979648,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我准备电 {target}"}
// @element-signal {"word":13983744,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我来控制 {target}"}
// @element-signal {"word":13987840,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我追击 {target}"}
// @element-signal {"word":13991936,"mask":16773120,"fields":{"target":[0,8,"player"]},"text":"我先补给，你们盯住 {target}"}
constexpr int TEAM_PREFIX = 0xd50000;

void plan_team(Ctx& c, const std::string& style) {
    const Engine& e = c.e;
    const Rules& r = e.R;
    const size_t n = e.players.size();
    c.team = {};
    if (style == "starter" || r.board_max() < 0xffffff || n > 256 || e.team_board.size() != n) return;
    auto& plan = c.team;
    auto& mem = c.mem;
    plan.calls.assign(n, NONE);
    if (mem.last_words.size() != n) {
        mem.last_words.assign(n, 0);
        mem.changed_at.assign(n, 0);
    }
    std::vector<int> votes(n), allies;
    std::vector<bool> available(n);
    for (const Player& m : e.players) {
        if (!m.alive || m.team != c.self().team) continue;
        const int i = m.seat;
        allies.push_back(i);
        const int w = e.team_board[i];
        if (w != mem.last_words[i]) {
            mem.last_words[i] = w;
            mem.changed_at[i] = e.tick;
        }
        const int role = (w >> 12) & 15, target = w & 255;
        if ((w & 0xff0000) != TEAM_PREFIX || role < BLAZE || role > REFILL ||
            target >= static_cast<int>(n) || !c.enemy(e.players[target]) ||
            e.tick - mem.changed_at[i] >= 7 * r.tick_rate ||
            ((e.tick / r.tick_rate + 16 - ((w >> 8) & 15)) & 15) >= 7) continue;
        plan.calls[i] = role;
        available[i] = true;
        if (role != REFILL && !is_stunned(m)) ++votes[target];
    }
    if (allies.size() < 2) return;

    // Keep a reachable call through minor changes in range, but switch for a
    // vulnerable target or a retreating enemy beyond the team's reach.
    double best = 1e9;
    for (const Player& q : e.players) {
        if (!c.enemy(q)) continue;
        int dist = 0;
        for (int i : allies) dist += cheb(q.x, q.y, e.players[i].x, e.players[i].y);
        double cost = 5.0 * dist / allies.size() + 0.24 * q.hp - 6 * std::min(votes[q.seat], 2);
        if (is_stunned(q) || is_rooted(q)) cost -= 8;
        if (cost < best) {
            best = cost;
            plan.focus = q.seat;
        }
    }
    if (plan.focus < 0) return;
    const auto& q = e.players[plan.focus];
    std::vector<int> jobs(n, NONE);
    for (int i : allies) {
        if ((e.team_board[i] & 255) != q.seat && plan.calls[i] != REFILL) plan.calls[i] = NONE;
        const Player& m = e.players[i];
        if (style == "sage" && !m.charging && m.energy(WIND) < 2 && !m.energy(ICE) &&
            m.energy(FIRE) < r.flame_cost && m.energy(WATER) < r.jet_cost && m.energy(BOLT) < r.spear_cost)
            jobs[i] = REFILL;
    }
    // Identical public bids break ties by seat. Previous claims discourage
    // swapping on every step, unless a caster is disabled or out of energy.
    auto assign = [&](int role, int el, int need, int range) {
        int winner = -1, low = INF;
        for (int i : allies) {
            const Player& m = e.players[i];
            // After the opening handshake, never delegate to a silent slot.
            if (i != c.me && !available[i] && e.tick >= r.tick_rate) continue;
            if (jobs[i] || is_stunned(m) || m.energy(el) < need || (m.charging && el != BOLT)) continue;
            const int d = cheb(q.x, q.y, m.x, m.y);
            int bid = d + 4 * std::max(0, d - range) + m.cd - (plan.calls[i] == role ? 5 : 0);
            if (role == SOAK && m.energy(BOLT) >= r.chain_cost) bid += 3;
            if (bid < low) {
                low = bid;
                winner = i;
            }
        }
        if (winner >= 0) jobs[winner] = role;
    };
    if (style == "pyro") {
        assign(BLAZE, FIRE, r.flame_cost, r.flame_range);
        assign(SHOVE, WIND, 2, r.gust_radius(r.gust_max));
        assign(CORRAL, FIRE, r.cost[FIRE], r.range[FIRE]);
    } else {
        const bool wet = q.wet > 0 || e.is_water(q.x, q.y);
        if (!wet && !q.burning) assign(SOAK, WATER, std::min(r.cost[WATER], r.rain_cost), r.range[WATER]);
        assign(ZAP, BOLT, std::min(r.cost[BOLT], r.chain_cost), r.chain_range);
        if (!is_rooted(q)) assign(LOCK, ICE, 1, r.range[ICE]);
    }
    plan.role = jobs[c.me] ? jobs[c.me] : FINISH;
}

void announce_team(Ctx& c, Value& act) {
    if (c.team.focus < 0 || is_stunned(c.self()) || c.T() < c.mem.next_callout) return;
    const int hz = c.e.R.tick_rate;
    const int intent = TEAM_PREFIX | (c.team.role << 12) | c.team.focus;
    const int last = c.e.team_board[c.me];
    if ((last & ~0xf00) == intent && c.T() - c.mem.changed_at[c.me] < 5 * hz) return;
    ej::set(act, "signal", ej::num(intent | (((c.T() / hz) & 15) << 8)));
    c.mem.next_callout = c.T() + 2 * hz;
}

bool partner(const Ctx& c, int role) {
    if (c.team.focus < 0) return false;
    for (const Player& m : c.e.players)
        if (c.mate(m) && !is_stunned(m) && c.team.calls[m.seat] == role) return true;
    return false;
}

// Coordinate with the current focus only. A call alone is not evidence that
// the target is wet: use actual status or the forecast of a pending splash.
double combo_bonus(const Ctx& c, const Value& act, const Forecast& base) {
    if (c.team.focus < 0) return 0;
    const Player& q = c.e.players[c.team.focus];
    const int skill = skill_from(act.get_string("cast"));
    const bool direct = act.get_int("target", -1) == q.seat;
    if (!direct && (!act.find("x") || cheb(q.x, q.y, static_cast<int>(act.get_int("x")),
                                          static_cast<int>(act.get_int("y"))) > 1)) return 0;
    const int role = c.team.role;
    const bool wet = q.wet > 0 || c.e.is_water(q.x, q.y);
    const bool pending = base.wet_at(std::min(base.H - 1, c.e.R.bolt_delay), c.e.idx(q.x, q.y));
    if (skill == SK_RAIN || skill == SK_WATERBALL) {
        if (wet || pending || q.burning || partner(c, BLAZE)) return -8;
        if (role == SOAK) return (partner(c, ZAP) ? 18 : 10) + (skill == SK_RAIN ? 4 : 0);
        if (partner(c, SOAK)) return -10;
    }
    if (skill == SK_CHAIN || skill == SK_STRIKE || skill == SK_SPEAR) {
        const bool conducts = skill == SK_STRIKE ? pending : c.e.is_water(q.x, q.y) ||
            (q.wet > 0 && c.e.R.zap_stun && !paralysis_ready(c.e.R, q));
        if (conducts || is_rooted(q)) return role == ZAP ? 16 : 9;
        if (role == ZAP && partner(c, SOAK)) return -6;
    }
    if (skill == SK_FREEZE && role == LOCK && !is_rooted(q))
        return c.e.is_water(q.x, q.y) && partner(c, ZAP) ? -12 : (wet || partner(c, ZAP) ? 14 : 6);
    return role == FINISH ? 8 : 4;
}

std::vector<uint8_t> blocked_except(const Engine& e, int seat) {
    std::vector<uint8_t> b(e.cells.size(), 0);
    for (const Player& q : e.players)
        if (q.alive && q.seat != seat) b[static_cast<size_t>(e.idx(q.x, q.y))] = 1;
    return b;
}

// Plan for player q through F. hold_until: q does not move before this tick.
PlanResult plan_for(Ctx& c, const Forecast& F, const Player& q, int hold_until, int forced,
                    const std::vector<int>* term, const std::vector<uint8_t>* blocked, int horizon = 1000,
                    bool threat = true, const std::vector<uint8_t>* walls = nullptr) {
    PlanQuery pq;
    pq.ready_pa = paralysis_ready(c.e.R, c.e.players[q.seat]);
    pq.walls = walls;
    pq.x = q.x;
    pq.y = q.y;
    pq.ready = std::max(move_ready_tick(q, c.T(), c.dt()), hold_until);
    pq.forced = forced;
    pq.term = term;
    pq.blocked = blocked;
    pq.horizon = horizon;
    pq.threat = threat && q.seat == c.me;
    if (q.seat == c.me && q.burning > 0 && static_cast<size_t>(q.seat) < F.burn_stop.size()) {
        pq.burn_until = std::max(0, F.burn_stop[static_cast<size_t>(q.seat)]);
        pq.burn_dpt = c.e.R.burning_dpt;
    }
    return c.pl.run(c.e, F, pq);
}

// Damage for standing still on q's cell through F (no escape at all).
double still_damage(const Forecast& F, int dt, int i, int ready) {
    int cost = 0;
    Planner::Burn state;
    state.ready_pa = ready;
    Planner::stay(F, F.H, dt, i, 0, F.H, cost, nullptr, nullptr, state);
    return static_cast<double>(cost) / SCALE + F.risk[static_cast<size_t>(i)];
}

// Damage along the path q is walking (continue model).
double walk_damage(Ctx& c, const Forecast& F, const Player& q) {
    if (!walking(c.e, c.mem, q)) return still_damage(F, c.dt(), c.e.idx(q.x, q.y), paralysis_ready(c.e.R, q));
    double cost = 0;
    int k = 0;
    auto pos = std::make_pair(q.x, q.y);
    while (k < F.H) {
        auto p = predict(c.e, c.mem, q, F.T + k);
        if (p != pos) pos = p;
        int i = c.e.idx(pos.first, pos.second);
        cost += F.at(k, i);
        Planner::Burn state;
        state.ready_pa = paralysis_ready(c.e.R, q);
        int ready = state.ready_pa;
        if (F.control(k * F.N + i, k, ready)) {  // stunned: stays here for the rest
            int rest = 0;
            Planner::stay(F, F.H, c.dt(), i, k, F.H, rest, nullptr, nullptr, state);
            return cost + static_cast<double>(rest) / SCALE + F.risk[static_cast<size_t>(i)];
        }
        ++k;
    }
    return cost + F.risk[static_cast<size_t>(c.e.idx(pos.first, pos.second))];
}

bool source_safe(const Forecast& F, int i, int ticks) {
    for (int k = 0; k < std::min(ticks, F.H); ++k)
        if (F.at(k, i) > 0 || F.stun[static_cast<size_t>(k * F.N + i)]) return false;
    return F.risk[static_cast<size_t>(i)] < 9;
}

// Walking distance (4-neighbour, passable terrain, avoiding cells that are burning now) from a set of cells.
std::vector<int> walk_dist(const Engine& e, const std::vector<int>& from, bool avoid_water) {
    std::vector<int> d(e.cells.size(), INF);
    std::vector<int> q;
    q.reserve(e.cells.size());
    for (int i : from)
        if (d[static_cast<size_t>(i)] == INF) {
            d[static_cast<size_t>(i)] = 0;
            q.push_back(i);
        }
    for (size_t h = 0; h < q.size(); ++h) {
        int i = q[h], x = i % e.w, y = i / e.w;
        for (int k = 0; k < 4; ++k) {
            int nx = x + DX[k], ny = y + DY[k];
            if (!e.passable(nx, ny)) continue;
            int n = e.idx(nx, ny);
            if (d[static_cast<size_t>(n)] != INF) continue;
            if (avoid_water && e.cell(nx, ny).t == LAKE) continue;
            d[static_cast<size_t>(n)] = d[static_cast<size_t>(i)] + 1;
            q.push_back(n);
        }
    }
    return d;
}

// Cells from which an element can be drawn (and that one can stand on).
std::vector<int> source_cells(const Engine& e, int el, bool dry_only) {
    std::vector<int> out;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            if (!e.passable(x, y)) continue;
            const Cell& c = e.cell(x, y);
            if (c.t == MAGMA || c.burn > 0) continue;
            if (dry_only && e.is_water(c)) continue;
            if (e.source_near(el, x, y)) out.push_back(e.idx(x, y));
        }
    return out;
}

// Is any living player of my team (me excluded if skip_me) standing in the water component of (x, y)?
bool team_in_component(const Engine& e, int team, int x, int y, int skip_seat) {
    if (!e.is_water(x, y)) return false;
    std::vector<int> comp = e.water_component(x, y);
    std::vector<char> in(e.cells.size(), 0);
    for (int i : comp) in[static_cast<size_t>(i)] = 1;
    for (const Player& p : e.players)
        if (p.alive && p.team == team && p.seat != skip_seat && in[static_cast<size_t>(e.idx(p.x, p.y))]) return true;
    return false;
}

// Announce only a chosen cast, never a forecast or its predicted outcome. The low
// twelve bits carry a cell (x + 64*y) or a global seat. Leave the last call on the board.
// @element-signal {"word":4096,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"火球瞄准 ({x},{y})"}
// @element-signal {"word":8192,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"水球瞄准 ({x},{y})"}
// @element-signal {"word":12288,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"落雷目标 ({x},{y})"}
// @element-signal {"word":16384,"text":"我要喷火"}
// @element-signal {"word":20480,"text":"我用水枪"}
// @element-signal {"word":24576,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"雷枪瞄准 ({x},{y})"}
// @element-signal {"word":28672,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"我冻 ({x},{y})"}
// @element-signal {"word":32768,"text":"我架冰盾"}
// @element-signal {"word":40960,"text":"我要放风压"}
// @element-signal {"word":45056,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"龙卷风起点 ({x},{y})"}
// @element-signal {"word":53248,"mask":16773120,"fields":{"x":[0,6],"y":[6,6]},"text":"我在 ({x},{y}) 降雨"}
// @element-signal {"word":57344,"mask":16773120,"fields":{"target":[0,12,"player"]},"text":"雷链瞄准 {target}"}
void announce_cast(Ctx& c, Value& act) {
    const Rules& rules = c.e.R;
    if (!rules.board_max() || c.T() < c.mem.next_callout || !act.find("cast")) return;
    const int skill = skill_from(act.get_string("cast"));
    if (skill < 0 || skill == SK_STEER || skill == SK_ICEBALL) return;
    int word = (skill + 1) << 12;
    if (skill == SK_CHAIN) {
        const auto target = act.get_int("target", -1);
        if (target < 0 || target >= 4096) return;
        word += static_cast<int>(target);
    } else if (act.find("x")) {
        const auto x = act.get_int("x"), y = act.get_int("y", -1);
        if (x < 0 || x >= 64 || y < 0 || y >= 64) return;
        word += static_cast<int>(x + 64 * y);
    }
    if (word > rules.board_max() || word == c.e.team_board[static_cast<size_t>(c.me)]) return;
    for (const Player& p : c.e.players) {
        if (!c.mate(p)) continue;
        ej::set(act, "signal", ej::num(word));
        c.mem.next_callout = c.T() + 6 * rules.tick_rate;
        break;
    }
}

// One simulated decision: would the referee accept this action?
Value guard(Ctx& c, const Value& act) {
    if (act.obj_val.empty()) return act;
    restore(c.sim, c.e);
    std::vector<Value> acts(c.sim.players.size(), Value::make_object()), eff;
    acts[static_cast<size_t>(c.me)] = act;
    c.sim.tick_once(&acts, &eff);
    c.sim.events.clear();
    if (eff.size() > static_cast<size_t>(c.me) && eff[static_cast<size_t>(c.me)].find("rejected")) {
        ++c.mem.rejects;
        std::ostringstream msg;
        msg << "sparring: dropped an action the referee would reject: " << ej::dump(act) << " -> "
            << ej::dump(eff[static_cast<size_t>(c.me)]) << " (tick " << c.T() << ")\n";
        std::cerr << msg.str();
#ifdef SPARRING_PROFILE_FILE
        std::ofstream(SPARRING_PROFILE_FILE, std::ios::app) << msg.str();
#endif
        return hold_act();
    }
    return act;
}

// ---------------------------------------------------------------------------------------------------------------
// starter: walk at the nearest enemy, throw whatever fits, refill fire at the nearest source, step out of fire.

bool danger(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    if (c.t == MAGMA || c.burn > 0) return true;
    for (const auto& f : e.pending_freezes)
        if ((f.x == x && f.y == y) || (e.is_water(x, y) && cheb(f.x, f.y, x, y) <= 1)) return true;
    int layer = e.layer_of(x, y);
    if (layer >= e.ring_layer && layer <= e.last_ring_layer() && e.tick >= e.ring_tick(layer) - 30) return true;
    return false;
}

// First step of a shortest path (4-neighbour, around players and danger) to a cell that satisfies goal.
template <class Goal>
int step_towards(Ctx& c, Goal goal, bool avoid_danger = true) {
    const Engine& e = c.e;
    const Player& p = c.self();
    int order[4] = {0, 1, 2, 3};
    for (int i = 3; i > 0; --i) std::swap(order[i], order[c.mem.rng.below(i + 1)]);
    std::vector<int> first(e.cells.size(), -2);
    std::vector<int> queue{e.idx(p.x, p.y)};
    first[static_cast<size_t>(e.idx(p.x, p.y))] = -1;
    for (size_t head = 0; head < queue.size(); ++head) {
        int i = queue[head];
        int x = i % e.w, y = i / e.w;
        if (head > 0 && goal(x, y)) return first[static_cast<size_t>(i)];
        for (int k = 0; k < 4; ++k) {
            int d = order[k];
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.passable(nx, ny) || first[static_cast<size_t>(e.idx(nx, ny))] != -2) continue;
            if (e.player_at(nx, ny) >= 0) continue;
            if (avoid_danger && danger(e, nx, ny)) continue;
            first[static_cast<size_t>(e.idx(nx, ny))] = head == 0 ? d : first[static_cast<size_t>(i)];
            queue.push_back(e.idx(nx, ny));
        }
    }
    return -1;
}

int nearest_enemy(Ctx& c) {
    const Player& p = c.self();
    int best = -1, bd = 1 << 30;
    for (const Player& q : c.e.players) {
        if (!c.enemy(q)) continue;
        int d = cheb(p.x, p.y, q.x, q.y) * 8 + c.mem.rng.below(8);  // random among equally near
        if (d < bd) {
            bd = d;
            best = q.seat;
        }
    }
    return best;
}

// Direction from (x, y) to (tx, ty) if they share a row or column and nothing stops a beam between them; else -1.
int line_dir(const Engine& e, int x, int y, int tx, int ty, int max_len) {
    if (x != tx && y != ty) return -1;
    int dist = std::abs(tx - x) + std::abs(ty - y);
    if (dist == 0 || dist > max_len) return -1;
    int d = tx > x ? 1 : tx < x ? 3 : ty > y ? 2 : 0;
    for (int k = 1; k < dist; ++k)
        if (e.stops_beam(x + DX[d] * k, y + DY[d] * k) || e.player_at(x + DX[d] * k, y + DY[d] * k) >= 0) return -1;
    return d;
}

// Where a spear thrown now from (x0, y0) at (tx, ty) stops if nobody moves (the engine's line and rules).
struct SpearPath {
    int x = -1, y = -1;  // cell it stops on
    int ticks = 0;       // ticks after the throw until it stops
    int victim = -1;     // the player it stops at, if any
    bool wall = false;   // stopped by a wall: nothing happens
    bool zap = false;    // stops on water: the whole water is charged
};

SpearPath spear_path(const Engine& e, int owner, int x0, int y0, int tx, int ty, int speed) {
    Shot s;
    s.x0 = x0;
    s.y0 = y0;
    s.x = tx;
    s.y = ty;
    const int n = s.len();
    SpearPath r;
    for (int j = 1; j <= n; ++j) {
        auto c = s.at(j);
        if (e.stops_beam(c.first, c.second)) {
            r.wall = true;
            r.ticks = std::max(1, (j - 1 + speed - 1) / speed);
            return r;
        }
        int q = e.player_at(c.first, c.second);
        if ((q >= 0 && q != owner) || j == n) {
            r.victim = q != owner ? q : -1;
            r.x = c.first;
            r.y = c.second;
            r.ticks = (j + speed - 1) / speed;
            r.zap = e.is_water(c.first, c.second);
            return r;
        }
    }
    return r;
}

// The cell at distance `reach` along the line from (x0, y0) through (x1, y1), pulled back inside the map: a spear
// aimed there flies past (x1, y1) and still hits someone who steps back along the line.
std::pair<int, int> past(const Engine& e, int x0, int y0, int x1, int y1, int reach) {
    int n = cheb(x0, y0, x1, y1);
    if (n == 0) return {x1, y1};
    for (int r = reach; r > n; --r) {
        int x = x0 + rdiv((x1 - x0) * r, n), y = y0 + rdiv((y1 - y0) * r, n);
        if (e.inside(x, y)) return {x, y};
    }
    return {x1, y1};
}

// A water jet fired now in direction d if nobody moves: who it hits and where the push leaves them.
struct JetShot {
    int victim = -1;
    int x = -1, y = -1;  // the victim's cell after the push (after a fall: the pit's edge, where it climbs out)
    int pushed = 0;
    int impact = 0;     // damage for the cells of the push a wall or somebody else stopped
    bool fell = false;  // the push ends in a pit
};

JetShot jet_shot(const Engine& e, int me, int d) {
    const Player& p = e.players[static_cast<size_t>(me)];
    JetShot r;
    for (int k = 1; k <= e.R.jet_range; ++k) {
        int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
        if (e.stops_beam(cx, cy)) break;
        int q = e.player_at(cx, cy);
        if (q < 0) continue;
        r.victim = q;
        r.x = cx;
        r.y = cy;
        for (int s = 0; s < e.R.jet_push && !is_rooted(e.players[static_cast<size_t>(q)]); ++s) {
            int nx = r.x + DX[d], ny = r.y + DY[d];
            if (e.inside(nx, ny) && e.cell(nx, ny).t == PIT && can_fall(e.players[static_cast<size_t>(q)])) {
                r.fell = true;  // back on (r.x, r.y), the last cell before the pit
                ++r.pushed;
                break;
            }
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) {
                if (!e.inside(nx, ny) || e.cell(nx, ny).t != PIT) r.impact = (e.R.jet_push - r.pushed) * e.R.jet_impact;
                break;
            }
            r.x = nx;
            r.y = ny;
            ++r.pushed;
        }
        break;
    }
    return r;
}

// Fire one flame window burns.
int dt_flame(const Rules& R) { return R.decision_ticks * R.flame_cost; }

// q is likely to stay where it is this decision: stunned, or busy drawing or charging a spear.
bool rooted(const Player& q) { return q.stun >= 2 || q.root >= 2 || q.chan_el >= 0 || q.charging; }

// What a gust would do this tick, played on a copy with nobody else doing anything new: who it pushes where, the
// wall impact, how many balls or spears in flight it blows away right now, and the cells its wind sets alight.
struct GustShot {
    struct Push {
        int seat, fx, fy, x, y, impact;
    };
    std::vector<Push> pushed;
    std::vector<std::pair<int, int>> lit;
    int blown = 0;
    bool ok = false;
};

GustShot gust_shot(Ctx& c, int power) {
    GustShot g;
    restore(c.sim, c.e);
    std::vector<Value> acts(c.sim.players.size(), Value::make_object()), eff;
    acts[static_cast<size_t>(c.me)] = gust_act(power);
    c.sim.tick_once(&acts, &eff);
    for (const Value& ev : c.sim.events) {
        if (ev.get_string("type") != "gust" || ev.get_int("seat") != c.me) continue;
        g.ok = true;
        if (const Value* pv = ev.find("pushed"))
            for (const Value& v : pv->arr_val)
                if (v.arr_val.size() >= 6)
                    g.pushed.push_back({static_cast<int>(v.arr_val[0].num_val), static_cast<int>(v.arr_val[1].num_val),
                                        static_cast<int>(v.arr_val[2].num_val), static_cast<int>(v.arr_val[3].num_val),
                                        static_cast<int>(v.arr_val[4].num_val), static_cast<int>(v.arr_val[5].num_val)});
        if (const Value* bv = ev.find("blown")) g.blown = static_cast<int>(bv->arr_val.size());
        if (const Value* lv = ev.find("lit"))
            for (const Value& xy : lv->arr_val)
                g.lit.push_back({static_cast<int>(xy.arr_val[0].num_val), static_cast<int>(xy.arr_val[1].num_val)});
    }
    c.sim.events.clear();
    return g;
}

// Hp each player loses in one tick of an action of mine played on a copy (nobody else doing anything new).
std::vector<int> one_tick_loss(Ctx& c, const Value& act) {
    restore(c.sim, c.e);
    for (Player& q : c.sim.players)
        if (q.alive) q.hp += BIG_HP;
    std::vector<int> before;
    for (const Player& q : c.sim.players) before.push_back(q.hp);
    std::vector<Value> acts(c.sim.players.size(), Value::make_object()), eff;
    acts[static_cast<size_t>(c.me)] = act;
    c.sim.tick_once(&acts, &eff);
    c.sim.events.clear();
    std::vector<int> loss;
    for (size_t i = 0; i < before.size(); ++i) loss.push_back(std::max(0, before[i] - c.sim.players[i].hp));
    return loss;
}

// What gust air of power P round me cancels this window. Shots: balls and spears in flight that come within its
// radius by the end of the window and are light enough (counted by the harm they would have done, my own count
// against). Lines (P >= 2): jets and flames an enemy in line with me could aim at me cannot get in.
std::pair<double, double> gust_cancel(Ctx& c, int P) {
    const Engine& e = c.e;
    const Rules& R = e.R;
    const Player& p = c.self();
    const int r = R.gust_radius(P);
    double shots = 0, lines = 0;
    for (const Shot& s : e.shots) {
        int weight = e.shot_weight(s);
        std::pair<int, int> a, b;
        if (s.skill == SK_SPEAR) {
            a = s.at(s.pos);
            b = s.at(s.pos + std::max(1, s.speed));
        } else if (s.skill == SK_FIREBALL || s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) {
            a = e.ball_at(s, c.T());
            b = e.ball_at(s, c.T() + 1);
        } else {
            continue;
        }
        if (P < weight) continue;
        if (cheb(a.first, a.second, p.x, p.y) > r && cheb(b.first, b.second, p.x, p.y) > r) continue;
        const bool ours = e.players[static_cast<size_t>(s.owner)].team == p.team;
        double harm = s.skill == SK_FIREBALL ? R.fire_hit_damage + 6 : s.skill == SK_ICEBALL ? R.ice_ball_damage + 8
                    : s.skill == SK_SPEAR ? s.dmg : 4;
        bool at_me = s.skill == SK_SPEAR ? spear_path(e, s.owner, s.x0, s.y0, s.x, s.y, std::max(1, s.speed)).victim == c.me
                    : s.skill == SK_FIREBALL ? fire_reaches(R, p.x, p.y, s.x, s.y)
                    : manhattan(s.x, s.y, p.x, p.y) <= 1;
        if (ours) shots -= harm;
        else if (at_me) shots += harm;
        else shots += 1;
    }
    if (P >= std::min(R.gust_block_flame, R.gust_block_jet))
        for (const Player& q : e.players) {
            if (!c.enemy(q) || q.stun >= 2 || (q.x != p.x && q.y != p.y)) continue;
            const int d = cheb(p.x, p.y, q.x, q.y);
            if (d <= r) continue;  // inside the air it is pushed, not blocked
            if (P >= R.gust_block_flame && d <= R.flame_range + 1 && q.energy(FIRE) >= 2 * R.flame_cost) lines += 5;
            if (P >= R.gust_block_jet && d <= R.jet_range && q.energy(WATER) >= R.jet_cost) lines += 3;
        }
    return {shots, lines};
}

// Predict where tornado `t` will be at `target_tick` if it keeps its current heading.
std::pair<int, int> predict_tornado_at(const Engine& e, const Tornado& t, int target_tick) {
    int x = t.x, y = t.y;
    if (t.heading < 0) return {x, y};
    int nm = t.next_move;
    while (nm <= target_tick) {
        if (nm > t.t0) {
            int nx = x + DX[t.heading], ny = y + DY[t.heading];
            if (!e.passable(nx, ny)) break;
            x = nx;
            y = ny;
        }
        nm += e.R.tornado_move;
    }
    return {x, y};
}

// A jet that leaves its victim where one more the same way would drop it into a pit (and I have the water for both).
bool pit_line(Ctx& c, const JetShot& js, int d) {
    const Engine& e = c.e;
    const Player& p = c.self();
    return js.victim >= 0 && js.pushed > 0 && p.energy(WATER) >= 2 * e.R.jet_cost && cheb(p.x, p.y, js.x, js.y) <= e.R.jet_range &&
           can_fall(e.players[static_cast<size_t>(js.victim)]) && g_pits.within(e.idx(js.x, js.y), DX[d], DY[d], e.R.jet_push) > 0;
}

// How likely q is still on its cell when an instant cast of this decision resolves (moves come before casts).
double stay_chance(Ctx& c, const Player& q) {
    if (q.stun >= 2 || q.root >= 2 || q.move_cd >= 2) return 1.0;  // it cannot move this tick
    if (q.chan_el >= 0 || q.charging) return 0.9;
    return walking(c.e, c.mem, q) ? 0.3 : 0.7;
}

// What a fall into a pit is worth against q, in damage points.
double fall_value(const Rules& R, const Player& q) {
    return std::min(q.hp, R.pit_damage) + (q.hp <= R.pit_damage ? 30.0 : 5.0);
}

// What the pushes of a gust do to enemies: wall impacts, and where they land (magma, fire, water when lightning can
// follow). A push of a teammate rules the gust out.
double gust_push_value(Ctx& c, const Forecast& F, const GustShot& g, bool lightning, int* wet_victim) {
    const Engine& e = c.e;
    double sc = 0;
    for (const auto& v : g.pushed) {
        const Player& q = e.players[static_cast<size_t>(v.seat)];
        if (!c.enemy(q)) return -100;
        sc += v.impact;
        if (v.x == v.fx && v.y == v.fy) continue;
        const int li = e.idx(v.x, v.y);
        if (e.cell(v.x, v.y).t == MAGMA) sc += 45;
        else if (e.cell(v.x, v.y).t == PIT) sc += fall_value(e.R, q) * stay_chance(c, q);
        else if (F.at(0, li) > 0) sc += 24;
        else if (lightning && F.wet_at(0, li) && !team_in_component(e, c.self().team, v.x, v.y, -1)) {
            sc += 22;
            if (wet_victim) *wet_victim = v.seat;
        }
    }
    return sc;
}

// What a gust of power P does to enemy tornadoes near me that their owners can still steer, in the damage it saves me:
// each act (one every move_ticks) would hit me about three times in ten; the gust takes the acts of the time it cuts
// (all of them when that ends it) and of the cells it pushes it back.
double tornado_relief(Ctx& c, int P) {
    const Engine& e = c.e;
    const Rules& R = e.R;
    const Player& p = c.self();
    const int r = R.gust_radius(P);
    double sum = 0;
    for (const Tornado& tw : e.tornadoes) {
        const Player& o = e.players[static_cast<size_t>(tw.owner)];
        const int d = cheb(p.x, p.y, tw.x, tw.y), left = tw.end - c.T(), cut = P * R.gust_cut;
        if (o.team == p.team || d > r || d == 0) continue;
        const int feed = o.alive && can_steer(R, o, tw) ? o.energy(WIND) / std::max(1, R.steer_cost) * R.steer_refill : 0;
        if (feed == 0 && d > R.tornado_radius) continue;  // it will not come any closer
        const double acts = std::min(R.tornado_ticks, left + feed) / static_cast<double>(R.tornado_move);
        const double gone = cut >= left ? acts : std::min(acts, static_cast<double>(cut) / R.tornado_move + (r + 1 - d));
        const double dmg = tw.kind == TK_FIRE ? R.tornado_fire_damage + 6 : tw.kind == TK_STORM ? R.storm_damage + 4 : R.tornado_damage;
        sum += std::min(40.0, 0.3 * gone * dmg);
    }
    return TORNADO_RELIEF * sum;
}

// The share of a tornado's work left when its victim q can blow it out: a gust takes gust_cut ticks off it per power.
double tornado_keeps(const Engine& e, const Player& q) {
    const Rules& R = e.R;
    if (can_fall(q))  // close to a pit: worth more in a moment, when it steps onto the edge
        for (int i : g_pits.pits)
            if (cheb(i % e.w, i / e.w, q.x, q.y) <= PIT_HOLD) return 0.1;
    const int P = std::min(R.gust_max, q.energy(WIND));
    if (P < 3) return 1.0;  // (too little to reach it or to matter)
    return 1.0 - TORNADO_FEAR * std::min(1.0, static_cast<double>(P * R.gust_cut) / std::max(1, R.tornado_ticks));
}

// My own tornado, if I have one.
const Tornado* my_tornado(const Engine& e, int me) {
    for (const Tornado& t : e.tornadoes)
        if (t.owner == me) return &t;
    return nullptr;
}

// Casts of this decision that drop an enemy into a pit: a jet along a line that ends in one, the smallest gust that
// does it, a tornado raised (or my own steered) beside an enemy on a pit's edge. Never at someone who cannot fall
// (just climbed out, or frozen in place). `now`: it works on the cells everybody is on; else on the cell a walker is
// stepping to, which the forecast (nobody does anything new) does not show.
struct PitShot {
    Value act;
    int victim = -1, el = -1, spend = 0;
    double chance = 0, value = 0;  // value: chance-weighted
    bool now = true, steer = false;
};

std::vector<PitShot> pit_shots(Ctx& c) {
    const Engine& e = c.e;
    const Rules& R = e.R;
    const Player& p = c.self();
    std::vector<PitShot> out;
    if (!g_pits.any) return out;
    const bool ready = cast_ready(p);
    const Tornado* tw = my_tornado(e, c.me);
    if (tw && (!can_steer(R, p, *tw) || tw->next_move > c.T() + 1 || p.stun >= 2)) tw = nullptr;
    const bool jets = ready && p.energy(WATER) >= R.jet_cost, winds = ready && p.energy(WIND) >= 1;
    if (!jets && !winds && !tw) return out;
    for (const Player& q : e.players) {
        if (!c.enemy(q) || !can_fall(q) || cheb(p.x, p.y, q.x, q.y) > (tw ? 12 : R.jet_range + 1)) continue;
        const double stays = stay_chance(c, q);
        const auto pr = predict(e, c.mem, q, c.T());
        for (int s = 0; s < 2; ++s) {
            const int x = s == 0 ? q.x : pr.first, y = s == 0 ? q.y : pr.second;
            if (s == 1 && x == q.x && y == q.y) break;
            const int i = e.idx(x, y), d = cheb(p.x, p.y, x, y);
            const double chance = s == 0 ? stays : 0.6;
            auto add = [&](Value act, int el, int spend, double odds, bool steer) {
                PitShot o;
                o.act = std::move(act);
                o.victim = q.seat;
                o.el = el;
                o.spend = spend;
                o.chance = odds;
                o.value = odds * fall_value(R, q);
                o.now = s == 0;
                o.steer = steer;
                out.push_back(std::move(o));
            };
            const int sx = x > p.x ? 1 : x < p.x ? -1 : 0, sy = y > p.y ? 1 : y < p.y ? -1 : 0;
            auto clear = [&](int steps) {  // nobody in the way of the push
                for (int k = 1; k < steps; ++k)
                    if (const int w = e.player_at(x + sx * k, y + sy * k); w >= 0 && w != q.seat) return false;
                return true;
            };
            if (jets && d > 0 && (sx == 0 || sy == 0))
                if (const int st = g_pits.within(i, sx, sy, R.jet_push))
                    if (const int dir = line_dir(e, p.x, p.y, x, y, R.jet_range); dir >= 0 && clear(st))
                        add(dir_act(SK_JET, dir), WATER, R.jet_cost, chance, false);
            if (winds && d > 0)
                for (int P = 1; P <= std::min(R.gust_max, p.energy(WIND)); ++P) {
                    const int r = R.gust_radius(P);
                    if (d > r) continue;
                    const int st = g_pits.within(i, sx, sy, r + 1 - d);
                    if (!st) continue;
                    bool mate = false;
                    for (const Player& m : e.players)
                        if (c.mate(m) && cheb(p.x, p.y, m.x, m.y) <= r) mate = true;
                    if (!mate && clear(st)) add(gust_act(P), WIND, P, chance, false);
                    break;
                }
            if (!g_pits.edge[static_cast<size_t>(i)]) continue;
            if (q.tornado_push_safe > 1 + (tw ? tw->next_move - c.T() : 0)) continue;
            Player v = q;
            v.x = x;
            v.y = y;
            v.pit_safe = 0;
            auto throws = [&](int cx, int cy, int heading) {
                if (cheb(cx, cy, x, y) > R.tornado_radius || cheb(cx, cy, p.x, p.y) <= R.tornado_radius) return false;
                for (const Player& m : e.players)
                    if (c.mate(m) && cheb(cx, cy, m.x, m.y) <= R.tornado_radius) return false;
                Tornado t;
                t.x = cx;
                t.y = cy;
                t.heading = heading;
                const int to = e.throw_target(t, v);
                return to >= 0 && e.cells[static_cast<size_t>(to)].t == PIT;
            };
            if (tw)
                for (int dir = 0; dir < 4; ++dir) {
                    const bool open = e.passable(tw->x + DX[dir], tw->y + DY[dir]);
                    if (dir != tw->heading && throws(tw->x + (open ? DX[dir] : 0), tw->y + (open ? DY[dir] : 0), open ? dir : -1))
                        add(steer_act(dir), WIND, R.steer_cost, tw->next_move == c.T() ? chance : 0.7 * chance, true);
                }
            else if (winds && p.energy(WIND) >= R.cost[WIND])
                for (int dy = -1, done = 0; dy <= 1 && !done; ++dy)
                    for (int dx = -1; dx <= 1 && !done; ++dx)
                        if (e.passable(x + dx, y + dy) && cheb(p.x, p.y, x + dx, y + dy) <= R.range[WIND] && throws(x + dx, y + dy, -1)) {
                            add(tornado_cast(x + dx, y + dy), WIND, R.cost[WIND], chance, false);
                            done = 1;
                        }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const PitShot& a, const PitShot& b) { return a.value > b.value; });
    return out;
}

// Cells from which a push I can pay for would drop an enemy, where it stands now, into a pit: 10 for one that is busy
// there (drawing, charging), 6 for one that may walk off. Empty when there are none.
std::vector<uint8_t> pit_launch(Ctx& c) {
    const Engine& e = c.e;
    const Rules& R = e.R;
    const Player& p = c.self();
    std::vector<uint8_t> out;
    const bool jets = p.energy(WATER) >= R.jet_cost;
    const bool raise = p.energy(WIND) >= R.cost[WIND] && !my_tornado(e, c.me);
    const int r = p.energy(WIND) >= 1 ? R.gust_radius(std::min(R.gust_max, p.energy(WIND))) : 0;
    if (!g_pits.any || (!jets && r == 0)) return out;
    for (const Player& q : e.players) {
        if (!c.enemy(q) || q.root >= 2 || q.pit_safe > R.cast_cooldown) continue;
        const uint8_t worth = q.chan_el >= 0 || q.charging ? 10 : 6;
        auto mark = [&](int x, int y) {
            if (!e.passable(x, y) || (x == q.x && y == q.y)) return;
            if (out.empty()) out.assign(e.cells.size(), 0);
            uint8_t& o = out[static_cast<size_t>(e.idx(x, y))];
            o = std::max(o, worth);
        };
        if (raise && g_pits.edge[static_cast<size_t>(e.idx(q.x, q.y))])  // in reach of a tornado raised beside it
            for (int cy = q.y - 1; cy <= q.y + 1; ++cy)
                for (int cx = q.x - 1; cx <= q.x + 1; ++cx) {
                    Tornado t;
                    t.x = cx;
                    t.y = cy;
                    if (!e.passable(cx, cy) || !thrown_into_pit(e, t, q.x, q.y)) continue;
                    for (int y = std::max(0, cy - R.range[WIND]); y <= std::min(e.h - 1, cy + R.range[WIND]); ++y)
                        for (int x = std::max(0, cx - R.range[WIND]); x <= std::min(e.w - 1, cx + R.range[WIND]); ++x)
                            if (cheb(x, y, cx, cy) > R.tornado_radius) mark(x, y);
                }
        for (int sy = -1; sy <= 1; ++sy)
            for (int sx = -1; sx <= 1; ++sx) {
                const int st = g_pits.within(e.idx(q.x, q.y), sx, sy, PitMap::REACH);
                if (!st) continue;
                const int reach = R.jet_range - (st > R.jet_push ? R.jet_push : 0);  // two jets: in reach of the second too
                if (jets && (sx == 0 || sy == 0) && st <= (p.energy(WATER) >= 2 * R.jet_cost ? 2 : 1) * R.jet_push)
                    for (int j = 1; j <= reach; ++j) {
                        const int x = q.x - sx * j, y = q.y - sy * j, who = e.player_at(x, y);
                        if (e.stops_beam(x, y) || (who >= 0 && who != c.me)) break;
                        mark(x, y);
                    }
                for (int d = 1; d <= r + 1 - st; ++d) {  // a gust pushes straight away from its caster, diagonals too
                    if (sx == 0 || sy == 0) mark(q.x - sx * d, q.y - sy * d);
                    for (int k = 1; sx != 0 && sy != 0 && k <= d; ++k) {
                        mark(q.x - sx * d, q.y - sy * k);
                        mark(q.x - sx * k, q.y - sy * d);
                    }
                }
            }
    }
    return out;
}

// A tower burning with my fire falls away from where I stand when it gives way: the cells to stand on so that its
// line (tower + fall_length cells) runs over an enemy next to it. Marks those cells (1) in `out`; true if any.
bool tower_drop_cells(const Engine& e, int me, std::vector<uint8_t>& out) {
    const Rules& R = e.R;
    const Player& p = e.players[static_cast<size_t>(me)];
    out.assign(e.cells.size(), 0);
    bool any = false;
    for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
        const Cell& tc = e.cells[static_cast<size_t>(i)];
        if (tc.t != TOWER || tc.burn <= 0 || tc.owner != me || tc.hp > 8 * R.tower_burn * R.decision_ticks) continue;
        const int tx = i % e.w, ty = i / e.w;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == p.team || cheb(q.x, q.y, tx, ty) > R.tower_fall) continue;
            const int d = Engine::face_towards(tx, ty, q.x, q.y);  // the way it must fall
            bool on_line = false;
            for (int k = 1; k <= R.tower_fall; ++k)
                if (manhattan(tx + DX[d] * k, ty + DY[d] * k, q.x, q.y) <= 1) on_line = true;
            if (!on_line) continue;
            for (int y = std::max(0, ty - 4); y <= std::min(e.h - 1, ty + 4); ++y)
                for (int x = std::max(0, tx - 4); x <= std::min(e.w - 1, tx + 4); ++x)
                    if (e.passable(x, y) && (x != tx || y != ty) && Engine::face_towards(x, y, tx, ty) == d &&
                        cheb(x, y, tx, ty) >= 2) {
                        out[static_cast<size_t>(e.idx(x, y))] = 1;
                        any = true;
                    }
        }
    }
    return any;
}

// The step (direction) that brings a tornado at (x, y) closest to (tx, ty), or -1 if none gets closer.
int tornado_step_towards(const Engine& e, int x, int y, int tx, int ty) {
    int best = -1, bd = manhattan(x, y, tx, ty);
    for (int d = 0; d < 4; ++d) {
        int nx = x + DX[d], ny = y + DY[d];
        if (!e.passable(nx, ny)) continue;
        int dd = manhattan(nx, ny, tx, ty);
        if (dd < bd) {
            bd = dd;
            best = d;
        }
    }
    return best;
}

// Where to send a tornado at (x, y) after q, expected on `at` by then: onto it, or, when that is beside a pit, to the
// nearest cell from which it throws q in.
std::pair<int, int> tornado_aim(const Engine& e, const Player& q, int x, int y, std::pair<int, int> at) {
    if (!g_pits.any || !can_fall(q) || !g_pits.edge[static_cast<size_t>(e.idx(at.first, at.second))]) return at;
    std::pair<int, int> best = at;
    int bd = INF;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            Tornado t;
            t.x = at.first + dx;
            t.y = at.second + dy;
            if ((dx == 0 && dy == 0) || !e.passable(t.x, t.y) || !thrown_into_pit(e, t, at.first, at.second)) continue;
            const int dd = manhattan(x, y, t.x, t.y);
            if (dd < bd) bd = dd, best = {t.x, t.y};
        }
    return best;
}

Value act_starter(Ctx& c) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    if (is_stunned(p)) return hold_act();
    if (danger(e, p.x, p.y)) {
        int d = step_towards(c, [&](int x, int y) { return !danger(e, x, y); }, false);
        if (d >= 0) return move_act(d);
    }
    if (p.chan_el >= 0) return hold_act();
    int t = nearest_enemy(c);
    if (t < 0) return hold_act();
    const Player& q = e.players[static_cast<size_t>(t)];
    int dist = cheb(p.x, p.y, q.x, q.y);
    if (p.charging) {
        bool ready = p.charge >= 4 || p.charge >= R.spear_max || p.energy(BOLT) < R.spear_cost;
        if (ready && p.charge >= R.spear_min && cast_ready(p) && dist <= R.spear_range(p.charge))
            return spear_act(q.x, q.y);
        if (!ready) return hold_act();
        if (p.charge >= R.spear_min && cast_ready(p)) {  // out of reach: throw as far as it goes towards the target
            int r = R.spear_range(p.charge);
            int tx = p.x + rdiv((q.x - p.x) * r, dist), ty = p.y + rdiv((q.y - p.y) * r, dist);
            if (e.inside(tx, ty) && (tx != p.x || ty != p.y)) return spear_act(tx, ty);
        }
    }
    if (cast_ready(p)) {
        // wind: blow a close enemy away (into a wall hurts), or drop a tornado on it
        if (p.energy(WIND) >= 3 && (q.x == p.x || q.y == p.y) && manhattan(p.x, p.y, q.x, q.y) <= 3) {
            Value a = ej::obj();
            ej::set(a, "cast", ej::str("gust"));
            ej::set(a, "dir", ej::str(dir_name(Engine::face_towards(p.x, p.y, q.x, q.y))));
            ej::set(a, "power", ej::num(std::min(p.energy(WIND), 4)));
            return a;
        }
        if (p.energy(WIND) >= R.cost[WIND] && dist <= R.range[WIND] && e.passable(q.x, q.y)) {
            Value a = ej::obj();
            ej::set(a, "cast", ej::str("tornado"));
            ej::set(a, "x", ej::num(q.x));
            ej::set(a, "y", ej::num(q.y));
            return a;
        }
        // ice: freeze an enemy standing in water (or on wet ground), wall off a flame or jet line
        if (p.energy(ICE) >= 2 && e.is_water(q.x, q.y) && dist <= R.range[ICE] && q.root == 0 && q.root_safe <= 1) {
            Value a = ej::obj();
            ej::set(a, "cast", ej::str("freeze"));
            ej::set(a, "x", ej::num(q.x));
            ej::set(a, "y", ej::num(q.y));
            ej::set(a, "power", ej::num(std::min(p.energy(ICE), 3)));
            return a;
        }
        if (p.energy(ICE) >= R.cost[ICE] && dist <= 3 && (q.x == p.x || q.y == p.y) && !e.shield_cells(p.x, p.y, Engine::face_towards(p.x, p.y, q.x, q.y)).empty())
            return dir_act(SK_SHIELD, Engine::face_towards(p.x, p.y, q.x, q.y));
        if (nc(p, BOLT) > 0 && e.is_water(q.x, q.y) && dist <= R.range[BOLT] && !team_in_component(e, p.team, q.x, q.y, -1))
            return cast_act(BOLT, q.x, q.y);
        int fd = line_dir(e, p.x, p.y, q.x, q.y, R.flame_range);
        if (fd >= 0 && p.energy(FIRE) >= 2 * R.flame_cost) return dir_act(SK_FLAME, fd);
        int jd = line_dir(e, p.x, p.y, q.x, q.y, R.jet_range);
        if (jd >= 0 && p.energy(WATER) >= R.jet_cost) {
            int bx = q.x + DX[jd], by = q.y + DY[jd];
            if (e.inside(bx, by) && (e.is_water(bx, by) || danger(e, bx, by) || dist <= 1)) return dir_act(SK_JET, jd);
        }
        bool mate_there = false;
        for (const Player& m : e.players)
            if (c.mate(m) && fire_reaches(R, m.x, m.y, q.x, q.y)) mate_there = true;
        if (nc(p, FIRE) > 0 && dist <= R.range[FIRE] && dist >= 2 && !mate_there) return cast_act(FIRE, q.x, q.y);
        if (p.energy(BOLT) >= R.spear_min * R.spear_cost + 2 && dist >= 4 && dist <= R.spear_range(4) + 2) return charge_act();
        if (nc(p, WATER) > 0 && nc(p, BOLT) > 0 && dist <= R.range[WATER]) return cast_act(WATER, q.x, q.y);
        if (nc(p, BOLT) > 0 && dist <= R.range[BOLT]) return cast_act(BOLT, q.x, q.y);
    }
    if (nc(p, FIRE) == 0) {
        if (e.source_near(FIRE, p.x, p.y)) return draw_act(FIRE);
        int d = step_towards(c, [&](int x, int y) { return e.source_near(FIRE, x, y); });
        if (d >= 0) return move_act(d);
    }
    if (p.energy(BOLT) < 6 && e.source_near(BOLT, p.x, p.y) && dist > 3) return draw_act(BOLT);
    if (p.energy(ICE) < 8 && e.source_near(ICE, p.x, p.y) && dist > 3) return draw_act(ICE);
    if (p.energy(WIND) < 8 && e.source_near(WIND, p.x, p.y) && dist > 3) return draw_act(WIND);
    // close in: to flame range when holding fire, else to fireball range
    const int want = p.energy(FIRE) >= 3 * R.flame_cost ? 2 : 4;
    if (dist > want) return move_act(step_towards(c, [&](int x, int y) { return cheb(x, y, q.x, q.y) <= want; }));
    if (p.x != q.x && p.y != q.y && p.energy(FIRE) >= 3 * R.flame_cost) {
        int d = step_towards(c, [&](int x, int y) { return (x == q.x || y == q.y) && manhattan(x, y, q.x, q.y) <= R.flame_range; });
        if (d >= 0) return move_act(d);
    }
    return hold_act();
}


// ---------------------------------------------------------------------------------------------------------------
// Helpers for the forecast styles (pyro, storm)

struct Base {
    Forecast F;
    std::vector<uint8_t> blocked;
    PlanResult free;  // best plan from here, no goal
    double hold = 0;  // cost of not moving this window (then planning freely)
    bool in_danger = false;
};

void make_base(Ctx& c, Base& b, int H, bool see_bolts, bool threat) {
    run_forecast(c.e, c.sim, b.F, H, c.me, {}, see_bolts);
    // without the full threat map a style still fears being frozen in place where fire or lightning is coming
    add_threat(c.e, b.F, c.me, threat, false);
    b.blocked = blocked_except(c.e, c.me);
    b.free = plan_for(c, b.F, c.self(), 0, -1, nullptr, &b.blocked);
    b.hold = plan_for(c, b.F, c.self(), c.T() + c.dt(), -1, nullptr, &b.blocked).cost;
    b.in_danger = b.hold > b.free.cost + 2;
}

// The walk to the orb in the middle from every cell when it is time to go there: it lies there and no enemy is clearly
// closer, or it appears about when I can arrive. Empty otherwise.
std::vector<int> orb_walk(const Ctx& c) {
    const Engine& e = c.e;
    const Player& p = c.self();
    std::vector<int> d = walk_dist(e, {e.idx(e.orb_x(), e.orb_y())});
    const int mine = d[static_cast<size_t>(e.idx(p.x, p.y))];
    if (mine == INF) return {};
    if (!e.orb_here) return e.orb_next - e.tick <= mine * e.R.move_ticks + 12 ? d : std::vector<int>{};
    for (const Player& q : e.players)
        if (c.enemy(q) && q.stun == 0 && d[static_cast<size_t>(e.idx(q.x, q.y))] + 3 < mine) return {};
    return d;
}

// Goal potential: weight * walking distance to the nearest goal cell.
std::vector<int> goal_term(const Engine& e, const std::vector<int>& goals, int weight, bool avoid_water = false) {
    std::vector<int> d = walk_dist(e, goals, avoid_water);
    for (int& v : d) v = v == INF ? 60 * weight : v * weight;
    return d;
}

// An enemy holds lightning (water conducts it) or ice (water freezes round you).
bool water_danger(Ctx& c) {
    for (const Player& q : c.e.players)
        if (c.enemy(q) && (q.energy(BOLT) >= std::min(g_cost[BOLT], c.e.R.spear_min * c.e.R.spear_cost) || q.energy(ICE) >= 1))
            return true;
    return false;
}

// A goal potential that keeps out of water while an enemy holds lightning or ice.
std::vector<int> dry_term(Ctx& c, std::vector<int> term) {
    const Engine& e = c.e;
    const bool bolts_out = water_danger(c);
    if (bolts_out)
        for (size_t i = 0; i < term.size(); ++i)
            if (e.is_water(e.cells[i])) term[i] += 12;
    return term;
}

// Move along the best plan through the base forecast towards a goal potential.
Value go(Ctx& c, Base& b, std::vector<int> term) {
    for (size_t i = 0; i < term.size() && i < c.mem.noise.size(); ++i) term[i] += c.mem.noise[i];
    PlanResult r = plan_for(c, b.F, c.self(), 0, -1, &term, &b.blocked);
    DBG("go: cost " << r.cost << " dmg " << r.dmg << " first " << r.first << " end " << r.end % c.e.w << ","
                    << r.end / c.e.w << " term here " << term[static_cast<size_t>(c.e.idx(c.self().x, c.self().y))]);
    return r.first >= 0 ? move_act(r.first) : hold_act();
}

// My plan cost after casting (no move this window), through a forecast that includes the cast.
struct CastCheck {
    double me = INF;
    double mates = 0;
};

CastCheck check_cast(Ctx& c, const Value& act, bool see_bolts, const std::vector<uint8_t>& blocked,
                     const std::vector<ScriptStep>& extra = {}, int threat = -1) {
    Forecast F;
    std::vector<ScriptStep> script{{c.T(), act}};
    for (const ScriptStep& s : extra) script.push_back(s);
    run_forecast(c.e, c.sim, F, 20, c.me, script, see_bolts);
    add_threat(c.e, F, c.me, threat < 0 ? see_bolts : threat != 0, false);  // the same threats as the style's base plan
    CastCheck r;
    const Player& after_me = act.find("move") && static_cast<size_t>(c.me) < F.after.size() ? F.after[static_cast<size_t>(c.me)] : c.self();
    r.me = plan_for(c, F, after_me, c.T() + c.dt(), -1, nullptr, &blocked).cost;
    for (const Player& m : c.e.players)
        if (c.mate(m)) {
            std::vector<uint8_t> bm = blocked_except(c.e, m.seat);
            r.mates += plan_for(c, F, m, c.T() + c.dt(), -1, nullptr, &bm).cost;
        }
    return r;
}

// The best pit shot worth taking now for pyro and storm: likely enough to hit, and what it costs me (standing there for
// this window, with the forecast's threats) well below what it does. victim -1: none.
PitShot take_pit_shot(Ctx& c, const Base& b, bool threat, bool jets) {
    int tries = 0;
    for (const PitShot& s : pit_shots(c)) {
        if (s.value < PIT_TAKE || tries >= 2) break;
        if (s.el == WATER && !jets) continue;
        ++tries;
        const CastCheck ck = check_cast(c, s.act, true, b.blocked, {}, threat ? 1 : 0);
        DBG("  pit " << ej::dump(s.act) << " value " << s.value << " me " << ck.me << " hold " << b.hold);
        if (ck.me <= std::min(b.hold, b.free.cost) + 0.6 * s.value) return s;
    }
    return PitShot{};
}

double mates_cost(Ctx& c, const Forecast& F) {
    double s = 0;
    for (const Player& m : c.e.players)
        if (c.mate(m)) {
            std::vector<uint8_t> bm = blocked_except(c.e, m.seat);
            s += plan_for(c, F, m, c.T() + c.dt(), -1, nullptr, &bm).cost;
        }
    return s;
}

// Drawing el here is worth it and safe. A draw gains energy every tick and can stop at any decision, so it only
// has to be safe until the decision after next; it must not throw away a fuller slot (all slots taken).
bool can_draw_here(Ctx& c, const Base& b, int el) {
    const Player& p = c.self();
    const Rules& R = c.e.R;
    if (is_full(R, p, el) || !c.e.source_near(el, p.x, p.y)) return false;
    if (draw_loss(R, p, el) > energy_value(el, R.energy_cap) * 0.5) return false;
    return source_safe(b.F, c.e.idx(p.x, p.y), 2 * c.dt() + 1);
}

int choose_target(Ctx& c, bool weakest_first) {
    if (c.team.focus >= 0) return c.team.focus;
    const Player& p = c.self();
    int best = -1;
    double bs = 1e18;
    for (const Player& q : c.e.players) {
        if (!c.enemy(q)) continue;
        double s = cheb(p.x, p.y, q.x, q.y) * 6.0 + (weakest_first ? q.hp * 0.25 : 0.0) + c.mem.rng.unit() * 2.0;
        if (s < bs) {
            bs = s;
            best = q.seat;
        }
    }
    return best;
}

std::vector<int> ring_cells(const Engine& e, int target, int lo, int hi) {
    const Player& q = e.players[static_cast<size_t>(target)];
    std::vector<int> out;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            int d = cheb(x, y, q.x, q.y);
            if (d >= lo && d <= hi && e.passable(x, y)) out.push_back(e.idx(x, y));
        }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// pyro

Value act_pyro(Ctx& c) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    if (is_stunned(p)) return hold_act();
    Base b;
    make_base(c, b, 20, true, false);
    DBG("pyro: free " << b.free.cost << " first " << b.free.first << " hold " << b.hold << " danger " << b.in_danger);
    // an enemy beside a pit: a gust or a tornado (raised or steered) that drops it in
    if (const PitShot s = take_pit_shot(c, b, false, false); s.victim >= 0) return s.act;
    if (b.in_danger && b.free.first >= 0) {
        // trapped badly and carrying water: douse my own cell if that is clearly better
        if (b.free.dmg >= 15 && nc(p, WATER) > 0 && cast_ready(p)) {
            CastCheck ck = check_cast(c, cast_act(WATER, p.x, p.y), true, b.blocked, {}, 0);
            if (ck.me + 6 < b.free.cost) return cast_act(WATER, p.x, p.y);
        }
        // dodge AND flame simultaneously if an enemy is in flame line from the escape cell
        if (cast_ready(p) && p.energy(FIRE) >= 2 * R.flame_cost && p.move_cd <= 1 && !is_rooted(p)) {
            const int md = b.free.first;
            const int nx = p.x + DX[md], ny = p.y + DY[md];
            if (e.passable(nx, ny) && e.player_at(nx, ny) < 0) {
                int best_d = -1;
                double best_s = 0;
                for (int d = 0; d < 4; ++d) {
                    double s = 0;
                    bool mate = false;
                    for (int j = 1; j <= R.flame_range; ++j) {
                        int x = nx + DX[d] * j, y = ny + DY[d] * j;
                        if (!e.inside(x, y)) break;
                        const int t = e.cell(x, y).t;
                        if (t == WALL || t == BRAZIER || t == PYLON || t == CRYSTAL || e.cell(x, y).wall > 0) break;
                        for (const Player& q : e.players) {
                            if (!q.alive || q.seat == c.me) continue;
                            if (c.mate(q) && q.x == x && q.y == y) mate = true;
                            if (c.enemy(q) && q.x == x && q.y == y) s += 14;
                        }
                        if (t == WOOD || t == TOWER) break;
                    }
                    if (!mate && s > best_s) { best_s = s; best_d = d; }
                }
                if (best_d >= 0) return flame_move_act(best_d, md);
            }
        }
        return move_act(b.free.first);
    }

    struct Opt {
        Value act;
        double s;
    };
    std::vector<Opt> opts;
    const double base_mates = mates_cost(c, b.F);
    auto try_opts = [&](double need, int max_tries) -> Value {
        std::sort(opts.begin(), opts.end(), [](const Opt& a, const Opt& b2) { return a.s > b2.s; });
        int tries = 0;
        for (const Opt& o : opts) {
            if (o.s < need || tries >= max_tries) break;
            ++tries;
            CastCheck ck = check_cast(c, o.act, true, b.blocked, {}, 0);
            DBG("  try " << ej::dump(o.act) << " s " << o.s << " me " << ck.me << " hold " << b.hold);
            if (ck.me > b.hold + 2) continue;
            if (ck.mates > base_mates + 2) continue;
            return o.act;
        }
        return Value::make_null();
    };

    // wind: my tornado steered into fire (a fire tornado) and then through enemies; a new one raised on a burning
    // cell next to them; gusts that throw enemies into fire, magma or a wall
    const Tornado* tw = my_tornado(e, c.me);
    if (cast_ready(p) && tw && can_steer(R, p, *tw) && tw->next_move == c.T()) {
        int tx = -1, ty = -1, best = INF;
        if (tw->kind != TK_FIRE) {  // fire first
            for (int y = std::max(0, tw->y - 6); y <= std::min(e.h - 1, tw->y + 6); ++y)
                for (int x = std::max(0, tw->x - 6); x <= std::min(e.w - 1, tw->x + 6); ++x)
                    if (e.burning(e.cell(x, y)) && manhattan(x, y, tw->x, tw->y) < best) {
                        best = manhattan(x, y, tw->x, tw->y);
                        tx = x;
                        ty = y;
                    }
        }
        if (tx < 0)
            for (const Player& q : e.players)
                if (c.enemy(q) && manhattan(q.x, q.y, tw->x, tw->y) < best) {
                    auto pr = tornado_aim(e, q, tw->x, tw->y, predict(e, c.mem, q, c.T() + R.tornado_move));
                    best = manhattan(q.x, q.y, tw->x, tw->y);
                    tx = pr.first;
                    ty = pr.second;
                }
        const int d = tx >= 0 ? tornado_step_towards(e, tw->x, tw->y, tx, ty) : -1;
        const bool worth = tw->kind == TK_FIRE ? best <= 8 : best <= 6;
        // (the right way already: steered again only to keep a fire tornado alive close to its victim)
        const bool feed = tw->kind == TK_FIRE && tw->end - c.T() <= R.steer_refill && best <= 4;
        if (d >= 0 && (d != tw->heading || feed) && worth) opts.push_back({steer_act(d), tw->kind == TK_FIRE ? 27.0 : 20.0});
    }
    if (cast_ready(p) && !tw && p.energy(WIND) >= R.cost[WIND] + R.steer_cost) {
        int bx = -1, by = -1, bd = INF;
        for (int y = std::max(0, p.y - R.range[WIND]); y <= std::min(e.h - 1, p.y + R.range[WIND]); ++y)
            for (int x = std::max(0, p.x - R.range[WIND]); x <= std::min(e.w - 1, p.x + R.range[WIND]); ++x) {
                if (!e.passable(x, y) || !e.burning(e.cell(x, y)) || manhattan(x, y, p.x, p.y) < 2) continue;
                for (const Player& q : e.players)
                    if (c.enemy(q) && manhattan(q.x, q.y, x, y) < bd) {
                        bd = manhattan(q.x, q.y, x, y);
                        bx = x;
                        by = y;
                    }
            }
        if (bx >= 0 && bd <= 6) opts.push_back({tornado_cast(bx, by), 24.0 + (6 - bd)});
    }
    // gusts: enemies close by thrown into fire, magma or a wall, the fire round me blown out at them, a fireball or
    // spear about to hit me blown away (a gust's radius grows with its power)
    if (g_gust_policy > 0 && cast_ready(p) && p.energy(WIND) >= 2) {
        for (int P : {2, 3, 4, R.gust_max}) {
            if (P > p.energy(WIND)) continue;
            const int r = R.gust_radius(P);
            bool close = false;
            for (const Player& q : e.players)
                if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= r + 1) close = true;
            const auto cancel = gust_cancel(c, P);
            const double relief = tornado_relief(c, P);
            if (!close && relief <= 0 && cancel.first + cancel.second < (g_gust_policy == 2 ? 3 : 8)) continue;
            GustShot g = gust_shot(c, P);
            double sc = gust_push_value(c, b.F, g, false, nullptr) + cancel.first + cancel.second + relief;
            if (c.team.role == SHOVE)
                for (const auto& push : g.pushed)
                    if (push.seat == c.team.focus && (push.impact || e.burning(e.cell(push.x, push.y)) ||
                        (partner(c, CORRAL) && e.flammable(e.cell(push.x, push.y))))) sc += 10;
            for (const auto& xy : g.lit)  // wind-blown fire next to an enemy
                for (const Player& q : e.players)
                    if (c.enemy(q) && cheb(q.x, q.y, xy.first, xy.second) <= 1) sc += 4;
            if (g_gust_policy == 2) sc *= 2;
            if (sc >= 10 && (p.energy(WIND) - P >= R.cost[WIND] || tw || sc >= 16)) opts.push_back({gust_act(P), sc});
        }
    }
    // towers: set one alight next to an enemy (it burns down and falls away from me); one weak enough for a
    // fireball falls away from me now; enemies on that line are crushed
    if (cast_ready(p) && has_cast(p, FIRE))
        for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
            const Cell& tc = e.cells[static_cast<size_t>(i)];
            const int tx = i % e.w, ty = i / e.w;
            if (tc.t != TOWER || tc.burn > 0 || cheb(p.x, p.y, tx, ty) > R.range[FIRE] || cheb(p.x, p.y, tx, ty) < 2) continue;
            int foes = 0;
            for (const Player& q : e.players)
                if (c.enemy(q) && cheb(q.x, q.y, tx, ty) <= 2) ++foes;
            if (foes > 0) opts.push_back({cast_act(FIRE, tx, ty), 16.0 + 4 * foes});
        }
    if (cast_ready(p) && has_cast(p, FIRE))
        for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
            const Cell& tc = e.cells[static_cast<size_t>(i)];
            const int tx = i % e.w, ty = i / e.w;
            if (tc.t != TOWER || tc.hp > R.fire_hit_damage || cheb(p.x, p.y, tx, ty) > R.range[FIRE] ||
                (tx == p.x && ty == p.y))
                continue;
            const int d = Engine::face_towards(p.x, p.y, tx, ty);
            const int side = (d + 1) % 4;
            int crushed = 0;
            auto check_cell = [&](int x, int y) {
                if (!e.inside(x, y) || e.stops_beam(x, y)) return;
                for (const Player& q : e.players) {
                    if (!q.alive) continue;
                    auto pr = predict(e, c.mem, q, c.T() + std::max(1, cheb(p.x, p.y, tx, ty)));
                    if (pr.first == x && pr.second == y) crushed += c.enemy(q) ? 1 : -3;
                }
            };
            int tip_x = tx, tip_y = ty;
            for (int k = 1; k <= R.tower_fall; ++k) {
                int x = tx + DX[d] * k, y = ty + DY[d] * k;
                if (e.stops_beam(x, y)) break;
                check_cell(x, y);
                tip_x = x;
                tip_y = y;
                if (R.tower_fall_width >= 3) {
                    check_cell(x + DX[side], y + DY[side]);
                    check_cell(x - DX[side], y - DY[side]);
                }
            }
            if (R.tower_fall_width == 2 && (tip_x != tx || tip_y != ty))
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        if (dx || dy) check_cell(tip_x + dx, tip_y + dy);
            if (crushed > 0) opts.push_back({cast_act(FIRE, tx, ty), 30.0 + 10 * crushed});
        }
    if (cast_ready(p) && !opts.empty()) {
        Value a = try_opts(18, 2);
        if (!a.is_null()) return a;
        opts.clear();
    }

    // flame (stationary OR while moving: strafing, kiting, or stepping into alignment)
    if (cast_ready(p) && p.energy(FIRE) >= 2 * R.flame_cost) {
        const bool can_step = p.move_cd <= 1 && !is_rooted(p);
        for (int md = -1; md < (can_step ? 4 : 0); ++md) {
            int ox = p.x, oy = p.y;
            if (md >= 0) {
                ox += DX[md];
                oy += DY[md];
                if (!e.passable(ox, oy) || e.player_at(ox, oy) >= 0) continue;
                const Cell& oc = e.cell(ox, oy);
                if (oc.t == MAGMA || oc.burn > 0) continue;
            }
            for (int d = 0; d < 4; ++d) {
                double s = 0;
                bool mate = false;
                for (int j = 1; j <= R.flame_range; ++j) {
                    int x = ox + DX[d] * j, y = oy + DY[d] * j;
                    if (!e.inside(x, y)) break;
                    const int t = e.cell(x, y).t;
                    if (e.cell(x, y).wall > 0) {  // an ice wall: the flame melts it, the next one reaches who hides behind
                        for (int k = j + 1; k <= R.flame_range + 1; ++k) {
                            int bx = ox + DX[d] * k, by = oy + DY[d] * k;
                            if (!e.inside(bx, by) || (e.stops_beam(bx, by) && e.cell(bx, by).wall == 0)) break;
                            int who = e.player_at(bx, by);
                            if (who >= 0 && c.enemy(e.players[static_cast<size_t>(who)])) s += 12;
                        }
                        break;
                    }
                    if (t == WALL || t == BRAZIER || t == PYLON || t == CRYSTAL) break;
                    bool grass = e.flammable(e.cell(x, y));
                    for (const Player& q : e.players) {
                        if (!q.alive || q.seat == c.me) continue;
                        if (c.mate(q) && q.x == x && q.y == y) mate = true;
                        if (!c.enemy(q)) continue;
                        auto pr = predict(e, c.mem, q, c.T());
                        if (pr.first == x && pr.second == y) s += rooted(q) ? 22 : 16;
                        else if (q.x == x && q.y == y) s += 8;
                        if (q.seat == c.team.focus && q.x == x && q.y == y) s += c.team.role == BLAZE ? 10 : 4;
                        if (grass && manhattan(q.x, q.y, x, y) <= 2) s += 2;
                    }
                    if (t == WOOD || t == TOWER) break;
                }
                if (mate || s < 6) continue;
                if (md >= 0 && s >= 12) {
                    if (md == (d + 2) % 4) s += 3.0;
                    else if (md != d) s += 2.5;
                    else s += 1.0;
                }
                opts.push_back({flame_move_act(d, md), s + c.mem.rng.unit()});
            }
        }
        Value a = try_opts(12, 4);
        if (!a.is_null()) return a;
        // flames that only light grass stay in the running with the fireballs
        opts.erase(std::remove_if(opts.begin(), opts.end(), [](const Opt& o) { return o.s >= 12; }), opts.end());
    }

    // fire at enemies: light the grass on and around them, lead the walkers
    if (cast_ready(p) && nc(p, FIRE) > 0) {
        for (const Player& q : e.players) {
            if (!c.enemy(q)) continue;
            int dq = cheb(p.x, p.y, q.x, q.y);
            if (dq > R.range[FIRE] + 2) continue;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx) {
                    if (std::abs(dx) + std::abs(dy) > 2) continue;
                    int tx = q.x + dx, ty = q.y + dy;
                    if (!e.inside(tx, ty) || cheb(p.x, p.y, tx, ty) > R.range[FIRE]) continue;
                    if (manhattan(p.x, p.y, tx, ty) <= 2) continue;  // never next to myself
                    bool mate_near = false;
                    for (const Player& m : e.players)
                        if (c.mate(m) && manhattan(m.x, m.y, tx, ty) <= 2) mate_near = true;
                    if (mate_near) continue;
                    int land = c.T() + std::max(1, cheb(p.x, p.y, tx, ty));
                    auto pr = predict(e, c.mem, q, land);
                    double s = 0;
                    if (pr.first == tx && pr.second == ty) s += 12;
                    else if (fire_reaches(R, pr.first, pr.second, tx, ty)) s += 6;
                    int grass = 0;
                    for (int cy = ty - 1; cy <= ty + 1; ++cy)
                        for (int cx = tx - 1; cx <= tx + 1; ++cx)
                            if (e.inside(cx, cy) && fire_reaches(R, cx, cy, tx, ty) && e.flammable(e.cell(cx, cy))) ++grass;
                    s += grass * 2.0;
                    if (q.seat == c.team.focus) {
                        if (tx == pr.first && ty == pr.second) s += c.team.role == BLAZE ? 10 : 4;
                        // Cover the exit behind a victim, preferably on the
                        // far side from the teammate lining up a push.
                        if (c.team.role == CORRAL && grass && (dx || dy) && fire_reaches(R, q.x, q.y, tx, ty)) {
                            s += 12;
                            for (const Player& m : e.players)
                                if (c.mate(m) && c.team.calls[m.seat] == SHOVE &&
                                    dx * (q.x - m.x) + dy * (q.y - m.y) > 0) s += 6;
                        }
                    }
                    // the enemy stands on grass the fire will reach
                    if (grass > 0 && e.flammable(e.cell(q.x, q.y)) && manhattan(q.x, q.y, tx, ty) <= 2) s += 4;
                    s += c.mem.rng.unit();
                    opts.push_back({cast_act(FIRE, tx, ty), s});
                }
        }
    }
    if (cast_ready(p) && !opts.empty()) {
        // with fire for flames and an enemy close, only sure fireballs: the flame is coming
        bool closing = false;
        for (const Player& q : e.players)
            if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= R.flame_range + 2) closing = true;
        // keep the fire for flames when an enemy is close or the bar runs low: only sure fireballs then
        const bool keep = closing || p.energy(FIRE) < 2 * g_cost[FIRE];
        Value a = try_opts(keep ? 12 : 9, 2);
        if (!a.is_null()) return a;
    }

    int target = choose_target(c, false);
    const bool bolts_out = water_danger(c);
    int tdist = target >= 0 ? cheb(p.x, p.y, e.players[static_cast<size_t>(target)].x, e.players[static_cast<size_t>(target)].y) : INF;
    if (!orb_walk(c).empty()) return go(c, b, goal_term(e, {e.idx(e.orb_x(), e.orb_y())}, 3));
    const int fire = p.energy(FIRE), flame = dt_flame(R);
    // draw at a source while it is safe (a flame or a sure fireball interrupts it); with an enemy at the door
    // only when out of flames
    if (!is_full(R, p, FIRE) && can_draw_here(c, b, FIRE) && (tdist > 2 || fire < flame)) return draw_act(FIRE);
    // wind: take it into the slot of an element I do not use (the slot a new element replaces is the last one
    // drawn: while that is fire, no), at a vent while nobody is near; top it up there
    {
        const bool held = p.find_slot(WIND) >= 0;
        const bool room = held || p.nslots < R.slot_cap || (p.nslots > 0 && p.slot_el[p.nslots - 1] != FIRE);
        if (room && p.energy(WIND) < R.cost[WIND] + 2 * R.steer_cost && fire >= g_cost[FIRE] && tdist > 5) {
            if (e.source_near(WIND, p.x, p.y) && source_safe(b.F, e.idx(p.x, p.y), 2 * c.dt() + 1)) return draw_act(WIND);
            std::vector<int> src;
            for (int i : source_cells(e, WIND, bolts_out))
                if (source_safe(b.F, i, 10)) src.push_back(i);
            if (!src.empty()) {
                std::vector<int> d = walk_dist(e, src);
                if (d[static_cast<size_t>(e.idx(p.x, p.y))] <= 10) return go(c, b, dry_term(c, goal_term(e, src, 2)));
            }
        }
    }
    // refill when low, or when the enemies are far
    if (fire < 3 * flame || (fire < R.energy_cap - flame && tdist > R.range[FIRE] + 1)) {
        std::vector<int> src;
        for (int i : source_cells(e, FIRE, bolts_out))
            if (source_safe(b.F, i, 10)) src.push_back(i);
        if (!src.empty()) return go(c, b, dry_term(c, goal_term(e, src, 2)));
    }
    {  // a tower burning with my fire is about to fall: stand where it falls onto the enemy beside it
        std::vector<uint8_t> drop;
        if (tower_drop_cells(e, c.me, drop)) {
            std::vector<int> goals;
            for (size_t i = 0; i < drop.size(); ++i)
                if (drop[i]) goals.push_back(static_cast<int>(i));
            return go(c, b, dry_term(c, goal_term(e, goals, 3)));
        }
    }
    if (target < 0) return hold_act();
    // close in: with fire for a few flames, to a cell in line two or three steps away; else to fireball range
    const Player& q = e.players[static_cast<size_t>(target)];
    std::vector<int> goals;
    if (fire >= 3 * R.flame_cost * 2)
        for (int d = 0; d < 4; ++d)
            for (int j = 1; j <= R.flame_range; ++j) {
                int x = q.x + DX[d] * j, y = q.y + DY[d] * j;
                if (e.stops_beam(x, y)) break;
                if (j >= 2 && e.passable(x, y) && !e.flammable(e.cell(x, y)) && !e.is_water(x, y)) goals.push_back(e.idx(x, y));
            }
    if (goals.empty()) goals = ring_cells(e, target, 3 + std::max(0, c.mem.reach), 5 + c.mem.reach);
    return go(c, b, dry_term(c, goal_term(e, goals, 2)));
}

// ---------------------------------------------------------------------------------------------------------------
// storm

// Tick until which q certainly stands still: stunned, or held by a bolt of my team about to strike it.
int frozen_until(Ctx& c, const Player& q) {
    const Engine& e = c.e;
    int until = c.T();
    for (int left : {q.stun, q.root})  // stunned or rooted: it stands there until that ends
        if (left >= 2) {
            int s = c.T() + left - 1;
            if (s % c.dt()) s += c.dt() - s % c.dt();
            until = std::max(until, s);
        }
    if (!e.R.zap_stun && !e.R.strike_stun) return until;
    int ready = c.T() + paralysis_ready(e.R, q);
    // Shots are in cast order, with the same delay for every bolt.
    for (const Shot& s : e.shots) {
        if (s.el != BOLT || e.players[static_cast<size_t>(s.owner)].team != c.self().team) continue;
        if (s.t1 > until || s.t1 < ready) continue;
        int stun = s.x == q.x && s.y == q.y ? e.R.strike_stun : 0;
        if (e.is_water(s.x, s.y) && e.is_water(q.x, q.y)) {
            const int dist = e.water_distances(s.x, s.y)[e.idx(q.x, q.y)];
            stun = dist < 0 ? 0 : e.R.zap_stun_at(dist);
        }
        if (!stun) continue;
        if (e.R.paralysis_safe_ticks) ready = s.t1 + stun + e.R.paralysis_safe_ticks;
        int r = s.t1 + stun;
        if (r % c.dt()) r += c.dt() - r % c.dt();
        until = std::max(until, r);
    }
    return until;
}

// Fewest ticks (from now) until someone on (x, y), able to start moving `start` ticks from now, stands on a dry cell,
// through the forecast's water (moves start on decision ticks; a step into water takes water_move_ticks).
int dry_after(const Engine& e, const Forecast& F, int x0, int y0, int start) {
    const int dt = e.R.decision_ticks;
    auto align = [&](int k) { return k % dt ? k + dt - k % dt : k; };
    std::vector<int> best(e.cells.size(), INF);
    std::vector<int> q2{e.idx(x0, y0)};
    best[static_cast<size_t>(q2[0])] = align(std::max(0, start));
    if (!F.wet_at(0, q2[0])) return 0;
    int answer = INF;
    // Dijkstra-light: costs are small, relax a few rounds
    for (int round = 0; round < 6 && !q2.empty(); ++round) {
        std::vector<int> next;
        for (int i : q2) {
            int x = i % e.w, y = i / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.passable(nx, ny)) continue;
                int n = e.idx(nx, ny);
                int t = best[static_cast<size_t>(i)];
                bool w = F.wet_at(t, n);
                if (!w) {
                    answer = std::min(answer, t);
                    continue;
                }
                int t2 = align(t + e.R.water_move_ticks);
                if (t2 < best[static_cast<size_t>(n)]) {
                    best[static_cast<size_t>(n)] = t2;
                    next.push_back(n);
                }
            }
        }
        q2.swap(next);
    }
    return answer;
}

// Fewest ticks q needs to stand on a dry cell (leaving the water it is in), from the base forecast's water.
int ticks_to_dry(Ctx& c, const Forecast& F, const Player& q) {
    return dry_after(c.e, F, q.x, q.y, move_ready_tick(q, c.T(), c.dt()) - c.T());
}

// Tick my lightning lands on the water of cell i (strikes in flight that will find water there), INF if none.
std::vector<int> my_zaps(Ctx& c, const Forecast& F) {
    const Engine& e = c.e;
    std::vector<int> at(e.cells.size(), INF);
    for (const Shot& s : e.shots) {
        if (s.skill != SK_STRIKE || (s.owner != c.me &&
            (c.team.focus < 0 || !c.mate(e.players[s.owner])))) continue;
        int k = s.t1 - c.T();
        if (k < 0 || !F.wet_at(std::min(k, F.H - 1), e.idx(s.x, s.y))) continue;
        for (int i : e.water_component(s.x, s.y)) at[static_cast<size_t>(i)] = std::min(at[static_cast<size_t>(i)], s.t1);
    }
    return at;
}

// The best spear I can throw now with my charge: what it should do to enemies (chance-weighted damage), or a null
// action. A spear that would zap water I or a teammate stand in is never thrown.
struct SpearOpt {
    Value act;
    double s = 0;
};

SpearOpt best_spear(Ctx& c, const Forecast& F, int focus) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    SpearOpt best;
    best.act = Value::make_null();
    if (!p.charging || p.charge < R.spear_min) return best;
    const int range = R.spear_range(p.charge), dmg = R.spear_damage(p.charge), speed = R.spear_speed(p.charge);
    std::vector<std::pair<int, int>> targets;
    for (const Player& q : e.players) {
        if (!c.enemy(q) || cheb(p.x, p.y, q.x, q.y) > range + 1) continue;
        if (cheb(p.x, p.y, q.x, q.y) <= range) {
            targets.push_back({q.x, q.y});
            targets.push_back(past(e, p.x, p.y, q.x, q.y, range));
        }
        if (e.is_water(q.x, q.y)) {  // the nearest cells of its water in reach
            int n = 0;
            for (int i : e.water_component(q.x, q.y)) {
                int x = i % e.w, y = i / e.w;
                if (cheb(p.x, p.y, x, y) <= range && (x != p.x || y != p.y) && n < 4) {
                    targets.push_back({x, y});
                    ++n;
                }
            }
        }
    }
    for (auto t : targets) {
        if (t.first == p.x && t.second == p.y) continue;
        SpearPath sp = spear_path(e, c.me, p.x, p.y, t.first, t.second, speed);
        if (sp.wall || sp.x < 0) continue;
        double s = 0;
        if (sp.zap) {
            std::vector<char> in(e.cells.size(), 0);
            for (int i : e.water_component(sp.x, sp.y)) in[static_cast<size_t>(i)] = 1;
            bool ours = false;
            for (const Player& m : e.players)
                if (m.alive && m.team == p.team && in[static_cast<size_t>(e.idx(m.x, m.y))]) ours = true;
            if (ours) continue;
            for (const Player& q : e.players) {
                if (!c.enemy(q) || !in[static_cast<size_t>(e.idx(q.x, q.y))]) continue;
                double chance = ticks_to_dry(c, F, q) > sp.ticks ? 1.0 : 0.35;
                s += chance * (std::min(dmg, q.hp) + 8) * (q.seat == focus ? 1.2 : 1.0);
            }
        } else if (sp.victim >= 0 && c.enemy(e.players[static_cast<size_t>(sp.victim)])) {
            const Player& q = e.players[static_cast<size_t>(sp.victim)];
            double chance = sp.ticks <= 1 ? 0.95 : rooted(q) ? 0.85 : walking(e, c.mem, q) ? 0.15 : 0.4;
            s += chance * std::min(dmg, q.hp) * (q.seat == focus ? 1.2 : 1.0);
        }
        if (s > best.s) {
            best.s = s;
            best.act = spear_act(t.first, t.second);
        }
    }
    return best;
}

Value act_storm(Ctx& c) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    const int T = c.T();
    if (is_stunned(p)) return hold_act();
    Base b;
    make_base(c, b, 20, true, true);
    const double base_mates = mates_cost(c, b.F);
    const int focus = choose_target(c, true);
    // on fire: a water ball on my own cell puts it out (walking into water is in the plan already)
    if (p.burning > R.decision_ticks && has_cast(p, WATER) && cast_ready(p) && !p.charging) {
        const Value douse = cast_act(WATER, p.x, p.y);
        if (check_cast(c, douse, true, b.blocked).me + 4 < std::min(b.hold, b.free.cost)) return douse;
    }
    // an enemy's fire tornado close by: a water ball on it puts its fire out (on water it spins as a water tornado)
    if (has_cast(p, WATER) && cast_ready(p) && !p.charging)
        for (const Tornado& tw : e.tornadoes) {
            const Player& o = e.players[static_cast<size_t>(tw.owner)];
            if (tw.kind != TK_FIRE || o.team == p.team) continue;
            // (it can be steered at me, which the forecast does not play: count on that, not on the forecast)
            const int d = cheb(p.x, p.y, tw.x, tw.y);
            if (d > 3 || d > R.range[WATER] || (!can_steer(R, o, tw) && d > R.tornado_radius + 1)) continue;
            const Value douse = cast_act(WATER, tw.x, tw.y);
            if (check_cast(c, douse, true, b.blocked).me <= b.hold + 4) return douse;
        }
    // a push that drops an enemy into a pit comes before everything else; a jet's victim is soaked and stunned on the
    // edge after it: the follow-ups below (ice, chain lightning) are for that
    if (const PitShot s = take_pit_shot(c, b, true, true); s.victim >= 0) {
        if (s.el == WATER) {
            c.mem.jet_tick = T;
            c.mem.jet_victim = s.victim;
        }
        return s.act;
    }
    // a charged spear: what it can do right now
    SpearOpt spear = best_spear(c, b.F, focus);
    const int spear_dmg = p.charging ? R.spear_damage(p.charge) : 0;
    if (b.in_danger && b.free.first >= 0) {
        if (!spear.act.is_null() && spear.s >= 0.6 * spear_dmg && cast_ready(p) &&
            check_cast(c, spear.act, true, b.blocked).me <= b.free.cost + 4)
            return spear.act;
        // lightning about to hit the water I cannot leave: freeze it under me (frozen water does not conduct)
        if (b.free.dmg >= 25 && e.is_water(p.x, p.y) && p.energy(ICE) >= 1 && cast_ready(p)) {
            Value fa = freeze_act(p.x, p.y, std::min(p.energy(ICE), 3));
            if (check_cast(c, fa, true, b.blocked).me + 10 < b.free.cost) return fa;
        }
        if (b.free.dmg >= 12 && nc(p, WATER) > 0 && cast_ready(p)) {
            CastCheck ck = check_cast(c, cast_act(WATER, p.x, p.y), true, b.blocked);
            if (ck.me + 6 < b.free.cost) return cast_act(WATER, p.x, p.y);
        }
        return move_act(b.free.first);
    }
    auto safe_cast = [&](const Value& act, const std::vector<ScriptStep>& extra = {}) {
        CastCheck ck = check_cast(c, act, true, b.blocked, extra);
        return ck.me <= b.hold + 2 && ck.mates <= base_mates + 2;
    };

    // a spear in hand: throw it when it will hit hard, else keep charging while a target may come in reach
    if (p.charging) {
        const bool grows = p.charge < R.spear_max && p.energy(BOLT) >= R.spear_cost;
        const double need = p.charge >= 2 * c.dt() || !grows ? 0.25 : 0.8;
        // an enemy in line and water at hand: the charge goes into a jet, which nobody can step away from
        if (cast_ready(p) && p.charge >= R.spear_min && p.energy(WATER) >= R.jet_cost)
            for (int d = 0; d < 4; ++d) {
                const JetShot js = jet_shot(e, c.me, d);
                if (js.victim < 0 || !c.enemy(e.players[static_cast<size_t>(js.victim)])) continue;
                // (charge on only while it is held there: the next step takes it off the line)
                const Player& q = e.players[static_cast<size_t>(js.victim)];
                const bool held = (rooted(q) || is_rooted(q)) && q.hp > R.jet_damage + js.impact + spear_dmg && !js.fell;
                if ((!held || !grows) && safe_cast(dir_act(SK_JET, d))) return dir_act(SK_JET, d);
            }
        if (!spear.act.is_null() && cast_ready(p) && spear.s >= need * spear_dmg && safe_cast(spear.act)) return spear.act;
        // nobody walks into reach for a few seconds: give it up (standing there is a stalemate, not a fight)
        const int reach = R.spear_range(std::min(R.spear_max, p.charge + p.energy(BOLT) / R.spear_cost)) + 1;
        bool coming = false;
        for (const Player& q : e.players)
            if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= reach) coming = true;
        if (coming && T - c.mem.charge_tick <= 16 && b.hold <= b.free.cost + 2) return grows ? charge_act() : hold_act();
        if (!spear.act.is_null() && cast_ready(p) && spear.s > 0 && safe_cast(spear.act)) return spear.act;
    }

    const std::vector<int> zaps = my_zaps(c, b.F);
    if (cast_ready(p)) {
        const int land = T + R.bolt_delay;
        // 1. bolts that cannot miss: enemies held still past the strike, or stuck in water past it
        struct Opt {
            Value act;
            double s;
            int splash_x = -1, splash_y = -1;
        };
        std::vector<Opt> opts;
        for (const Player& q : e.players) {
            if (!c.enemy(q)) continue;
            int dq = cheb(p.x, p.y, q.x, q.y);
            int fz = frozen_until(c, q);
            if (nc(p, BOLT) > 0 && dq <= R.range[BOLT]) {
                int k6 = std::min(R.bolt_delay, b.F.H - 1);
                bool wet6 = b.F.wet_at(k6, e.idx(q.x, q.y));
                if (wet6 && (fz > land || ticks_to_dry(c, b.F, q) > R.bolt_delay)) {
                    opts.push_back({cast_act(BOLT, q.x, q.y), 50.0 - q.hp * 0.1});
                } else if (wet6 && !walking(e, c.mem, q) && q.chan_el >= 0) {
                    opts.push_back({cast_act(BOLT, q.x, q.y), 25.0});
                } else if (fz > land) {
                    opts.push_back({cast_act(BOLT, q.x, q.y), 40.0 - q.hp * 0.1});
                } else if (q.chan_el >= 0 && nc(p, BOLT) >= 2) {
                    opts.push_back({cast_act(BOLT, q.x, q.y), 15.0});  // a gamble: drawers often draw again
                }
            }
            // fire only on enemies that cannot step out of it
            if (nc(p, FIRE) > 0 && dq <= R.range[FIRE] && dq >= 2) {
                int fl = T + std::max(1, dq);
                if (fz > fl + 2) opts.push_back({cast_act(FIRE, q.x, q.y), 30.0 + (fz - fl)});
            }
            // set up: water under an enemy (also offensive when waterball deals dmg/push)
            if (nc(p, WATER) > 0 && dq <= R.range[WATER] &&
                (nc(p, BOLT) > 0 || R.water_hit_damage > 0 || R.water_push > 0 || partner(c, ZAP))) {
                int fl = T + std::max(1, dq);
                auto pr = predict(e, c.mem, q, fl);
                if (manhattan(p.x, p.y, pr.first, pr.second) >= 3 && cheb(p.x, p.y, pr.first, pr.second) <= R.range[WATER]) {
                    double s = (nc(p, BOLT) > 0 && !e.is_water(q.x, q.y) ? 20.0 : 12.0) +
                               R.water_hit_damage * 0.7 + (R.water_push > 0 ? 5.0 : 0.0) +
                               (q.chan_el >= 0 ? 6 : 0) + (walking(e, c.mem, q) ? -3 : 0) + c.mem.rng.unit();
                    if (R.water_push > 0 && g_pits.any && g_pits.edge[static_cast<size_t>(e.idx(pr.first, pr.second))]) s += 16.0;
                    opts.push_back({cast_act(WATER, pr.first, pr.second), s, pr.first, pr.second});
                }
            }
        }
        // the puddle I threw is under an enemy now
        if (nc(p, BOLT) > 0 && T - c.mem.splash_tick <= 12) {
            for (const Player& q : e.players) {
                if (!c.enemy(q) || cheb(p.x, p.y, q.x, q.y) > R.range[BOLT]) continue;
                if (b.F.wet_at(std::min(R.bolt_delay, b.F.H - 1), e.idx(q.x, q.y)) &&
                    manhattan(q.x, q.y, c.mem.splash_x, c.mem.splash_y) <= 2)
                    opts.push_back({cast_act(BOLT, q.x, q.y), 35.0});
            }
        }
        // 2. water jets: shove an enemy into my lightning, into fire or magma; push a burner off me; break a charge
        if (p.energy(WATER) >= R.jet_cost)
            for (int d = 0; d < 4; ++d) {
                JetShot js = jet_shot(e, c.me, d);
                if (js.victim < 0 || !c.enemy(e.players[static_cast<size_t>(js.victim)])) continue;
                const Player& q = e.players[static_cast<size_t>(js.victim)];
                const int di = e.idx(js.x, js.y);
                double s = 0;
                const int L = zaps[static_cast<size_t>(di)];
                // the victim keeps its own move timer: it wades out no sooner than its next decision
                const int ready = std::max(c.dt(), move_ready_tick(q, T, c.dt()) - T);
                const int wade = js.pushed > 0 && b.F.wet_at(0, di) ? dry_after(e, b.F, js.x, js.y, ready) : 0;
                if (L < INF && wade > L - T) s = 60;  // it cannot wade out before my lightning lands
                else if (js.pushed > 0 && b.F.at(0, di) > 0) s = e.cell(js.x, js.y).t == MAGMA ? 45 : 26;
                else if (has_cast(p, BOLT) && wade >= c.dt() + R.bolt_delay - 1 && !team_in_component(e, p.team, js.x, js.y, -1))
                    s = wade > c.dt() + R.bolt_delay ? 40 : 30;  // into deep water: lightning follows at once
                else if (has_cast(p, BOLT) && wade > 0 && !team_in_component(e, p.team, js.x, js.y, -1)) s = 22;
                if (!js.fell && pit_line(c, js, d)) s = std::max(s, 28.0);  // shoved up to a pit: the next jet drops it in
                if (q.charging && q.charge >= 3) s = std::max(s, 22.0 + q.charge);
                const int dq = cheb(p.x, p.y, q.x, q.y);
                if (dq <= 2 && q.energy(FIRE) >= 2 * R.flame_cost) s = std::max(s, 18.0);
                else if (dq <= 3) s = std::max(s, 15.0);  // too close: back to my range
                if (q.chan_el >= 0 && q.energy(q.chan_el) < R.energy_cap - 4) s = std::max(s, 14.0);  // break its draw
                if (js.impact > 0) s = std::max(s, 8.0 + 1.5 * (R.jet_damage + js.impact));  // against a wall
                if (s > 0) opts.push_back({dir_act(SK_JET, d), s + c.mem.rng.unit()});
            }
        // 3. set up: lightning on the lake where my jet would shove an enemy; the jet follows when it lands
        if (has_cast(p, BOLT) && p.energy(WATER) >= R.jet_cost)
            for (int d = 0; d < 4; ++d) {
                JetShot js = jet_shot(e, c.me, d);
                if (js.victim < 0 || !c.enemy(e.players[static_cast<size_t>(js.victim)]) || js.pushed == 0) continue;
                const Player& q = e.players[static_cast<size_t>(js.victim)];
                const int di = e.idx(js.x, js.y);
                if (e.is_water(q.x, q.y) || zaps[static_cast<size_t>(di)] < INF) continue;
                if (cheb(p.x, p.y, js.x, js.y) > R.range[BOLT] || !b.F.wet_at(R.bolt_delay, di)) continue;
                // my next cast (the jet) comes when the cooldown ends: the push must still find the water charged
                const int gap = R.bolt_delay - R.cast_cooldown;
                if (gap < 0 || (gap > 0 && dry_after(e, b.F, js.x, js.y, c.dt()) <= gap)) continue;
                if (team_in_component(e, p.team, js.x, js.y, -1)) continue;
                opts.push_back({cast_act(BOLT, js.x, js.y), 32.0 + c.mem.rng.unit()});
            }
        // 4. ice: root an enemy and follow up before it thaws; freeze the water round an enemy I shoved in; turn a
        //    water ball in flight into an ice ball over enemies; wall off a flame line
        if (p.energy(ICE) >= 1) {
            const int follow = R.cast_cooldown;  // my next cast after the freeze
            for (const Player& q : e.players) {
                if (!c.enemy(q) || (R.root_safe_ticks > 0 ? q.root > 0 : q.root >= 2) || q.root_safe >= 2 + R.freeze_delay || q.stun >= 2 + R.freeze_delay) continue;
                auto pr = predict(e, c.mem, q, T + R.freeze_delay);
                if (cheb(p.x, p.y, pr.first, pr.second) > R.range[ICE]) continue;
                const Cell& tc = e.cell(pr.first, pr.second);
                const bool wet = e.is_water(pr.first, pr.second);
                if (!wet && !Engine::icy_ground(tc.t) && q.wet <= 0) continue;
                const int dq = cheb(p.x, p.y, pr.first, pr.second);
                const int spear_c = 2 * c.dt();
                const bool spear_next = p.energy(BOLT) >= spear_c * R.spear_cost && dq <= R.spear_range(spear_c) && dq >= 2 &&
                                        spear_path(e, c.me, p.x, p.y, pr.first, pr.second, R.spear_speed(spear_c)).victim == q.seat;
                const bool fire_next = has_cast(p, FIRE) && dq >= 2 && follow + dq < R.freeze_delay + R.root_ticks;
                double sc = spear_next || fire_next ? 34 : 0;
                int stuck = 0;  // what the forecast does to that cell while it is held there
                for (int k = R.freeze_delay; k < std::min(b.F.H, R.freeze_delay + R.root_ticks); ++k) stuck += b.F.at(k, e.idx(pr.first, pr.second));
                if (stuck >= 10) sc = std::max(sc, 28.0 + stuck);
                if (sc <= 0) continue;
                if (walking(e, c.mem, q)) sc -= 6;  // it may not be where I think
                opts.push_back({freeze_act(pr.first, pr.second, wet ? std::min(p.energy(ICE), 2) : 1), sc + c.mem.rng.unit()});
            }
            if (T - c.mem.jet_tick <= c.dt() && c.mem.jet_victim >= 0) {
                const Player& q = e.players[static_cast<size_t>(c.mem.jet_victim)];
                if (c.enemy(q) && (e.is_water(q.x, q.y) || q.wet > 0) && cheb(p.x, p.y, q.x, q.y) <= R.range[ICE] && (R.root_safe_ticks > 0 ? q.root == 0 : q.root < 2) && q.root_safe < 2)
                    opts.push_back({freeze_act(q.x, q.y, std::min(p.energy(ICE), 3)), 42.0});
            }
            for (const Shot& sh : e.shots) {
                if (sh.skill != SK_WATERBALL || sh.t1 < T + R.freeze_delay) continue;
                auto bp = e.ball_at(sh, T + R.freeze_delay);
                if (cheb(p.x, p.y, bp.first, bp.second) > R.range[ICE]) continue;
                int foes = 0, ours = 0;
                for (const Player& q : e.players) {
                    if (!q.alive) continue;
                    auto pr = predict(e, c.mem, q, sh.t1);
                    if (cheb(pr.first, pr.second, sh.x, sh.y) > R.ice_ball_radius) continue;
                    if (q.team == p.team) ++ours;
                    else ++foes;
                }
                if (foes > 0 && ours == 0) opts.push_back({freeze_act(bp.first, bp.second, 1), 30.0 + 4 * foes});
            }
            if (p.energy(ICE) >= R.cost[ICE])
                for (int d = 0; d < 4; ++d) {
                    for (int j = 1; j <= R.flame_range + 1; ++j) {
                        int x = p.x + DX[d] * j, y = p.y + DY[d] * j;
                        if (e.stops_beam(x, y)) break;
                        int who = e.player_at(x, y);
                        if (who < 0) continue;
                        const Player& q = e.players[static_cast<size_t>(who)];
                        if (c.enemy(q) && j >= 2 && q.energy(FIRE) >= 2 * R.flame_cost && !e.shield_cells(p.x, p.y, d).empty())
                            opts.push_back({dir_act(SK_SHIELD, d), 24.0});
                        break;
                    }
                }
        }
        // spend the starting fire on a fireball to free its slot for wind
        if (p.find_slot(ICE) < 0 && p.find_slot(WIND) < 0 && has_cast(p, FIRE) && p.nslots >= R.slot_cap)
            for (const Player& q : e.players) {
                if (!c.enemy(q)) continue;
                auto pr = predict(e, c.mem, q, T + std::max(1, cheb(p.x, p.y, q.x, q.y)));
                if (cheb(p.x, p.y, pr.first, pr.second) <= R.range[FIRE] && manhattan(p.x, p.y, pr.first, pr.second) >= 3)
                    opts.push_back({cast_act(FIRE, pr.first, pr.second), 12.0 + c.mem.rng.unit()});
            }
        // 5. wind: blow away a ball or spear about to hit me; gust enemies into water (lightning follows), magma,
        //    fire or a wall; a water tornado from the lake steered through enemies leaves a line of puddles
        c.mem.gust_victim_hint = -1;
        if (p.energy(WIND) >= 1) {
            for (int P : {2, 3, 4, R.gust_max}) {
                if (g_gust_policy == 0 || P > p.energy(WIND)) continue;
                const int r = R.gust_radius(P);
                bool close = false;
                for (const Player& q : e.players)
                    if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= r + 1) close = true;
                const auto cancel = gust_cancel(c, P);
                const double relief = tornado_relief(c, P);
                if (!close && relief <= 0 && cancel.first + cancel.second < (g_gust_policy == 2 ? 3 : 8)) continue;
                GustShot g = gust_shot(c, P);
                int wet_victim = -1;
                double sc = gust_push_value(c, b.F, g, has_cast(p, BOLT) || p.energy(BOLT) >= R.chain_cost, &wet_victim) +
                            cancel.first + cancel.second + relief;
                if (g_gust_policy == 2) sc *= 2;
                if (sc >= 12) {
                    opts.push_back({gust_act(P), sc});
                    if (wet_victim >= 0) c.mem.gust_victim_hint = wet_victim;
                }
            }
            const Tornado* tw = my_tornado(e, c.me);
            if (tw && tw->next_move == T && can_steer(R, p, *tw)) {
                int tx = -1, ty = -1, best = INF;
                for (const Player& q : e.players)
                    if (c.enemy(q) && manhattan(q.x, q.y, tw->x, tw->y) < best) {
                        auto pr = tornado_aim(e, q, tw->x, tw->y, predict(e, c.mem, q, T + R.tornado_move));
                        best = manhattan(q.x, q.y, tw->x, tw->y);
                        tx = pr.first;
                        ty = pr.second;
                    }
                const int d = tx >= 0 ? tornado_step_towards(e, tw->x, tw->y, tx, ty) : -1;
                const bool waiting = T - c.mem.storm_strike_tick < R.bolt_delay;  // lightning is about to land on it
                // a short drive through the enemy (the puddle line is the point), not a chase across the map
                const bool feed = tw->end - T <= R.steer_refill && best <= 2;  // the right way already: keep it alive
                if (d >= 0 && (d != tw->heading || feed) && best <= 4 && !waiting && (has_cast(p, BOLT) || p.energy(BOLT) >= R.chain_cost))
                    opts.push_back({steer_act(d), tw->kind == TK_WATER || tw->kind == TK_STORM ? 24.0 : 18.0});
            } else if (!tw && p.energy(WIND) >= R.cost[WIND] + R.steer_cost && has_cast(p, BOLT)) {
                int bx = -1, by = -1, bd = INF;  // water within reach, close to an enemy: a water tornado from the start
                for (int y = std::max(0, p.y - R.range[WIND]); y <= std::min(e.h - 1, p.y + R.range[WIND]); ++y)
                    for (int x = std::max(0, p.x - R.range[WIND]); x <= std::min(e.w - 1, p.x + R.range[WIND]); ++x) {
                        if (!e.passable(x, y) || !e.is_water(x, y) || manhattan(x, y, p.x, p.y) < 2) continue;
                        for (const Player& q : e.players)
                            if (c.enemy(q) && manhattan(q.x, q.y, x, y) < bd) {
                                bd = manhattan(q.x, q.y, x, y);
                                bx = x;
                                by = y;
                            }
                    }
                if (bx >= 0 && bd <= 3) opts.push_back({tornado_cast(bx, by), 20.0 + (3 - bd)});
            }
        }
        // 6. chain lightning (instant; standing in water takes the whole water), rain over enemies (a 3x3 of water that
        //    conducts) for lightning to follow, a storm tornado: lightning on the centre of my tornado while it spins
        if (p.energy(BOLT) >= R.chain_cost)
            for (const Player& q : e.players) {
                if (!c.enemy(q) || cheb(p.x, p.y, q.x, q.y) > R.chain_range) continue;
                const std::vector<int> loss = one_tick_loss(c, chain_act(q.seat));
                double sc = 0;
                for (const Player& m : e.players) {
                    const int l = loss[static_cast<size_t>(m.seat)];
                    if (l <= 0 || !m.alive) continue;
                    if (m.team == p.team) sc -= 3 * l;
                    else sc += std::min(l, m.hp) + (l >= m.hp ? 30 : 0) + (m.wet > 0 && !e.is_water(m.x, m.y) && R.zap_stun && !paralysis_ready(R, m) ? 12 : 0);
                }
                if (sc >= R.chain_damage) opts.push_back({chain_act(q.seat), sc + (sc > R.chain_damage ? 12 : 0)});
            }
        if (p.energy(WATER) >= R.rain_cost && (p.energy(BOLT) >= R.chain_cost || has_cast(p, BOLT) || partner(c, ZAP)))
            for (const Player& q : e.players) {
                if (!c.enemy(q) || e.is_water(q.x, q.y)) continue;
                auto pr = predict(e, c.mem, q, T);
                if (cheb(p.x, p.y, pr.first, pr.second) > R.rain_range) continue;
                bool ours = false;
                for (const Player& m : e.players)
                    if (m.alive && m.team == p.team && cheb(m.x, m.y, pr.first, pr.second) <= R.rain_radius + 1) ours = true;
                if (ours) continue;
                int foes = 0;
                for (const Player& o : e.players)
                    if (c.enemy(o) && cheb(o.x, o.y, pr.first, pr.second) <= R.rain_radius) ++foes;
                opts.push_back({rain_act(pr.first, pr.second), 22.0 + 6 * (foes - 1) + (rooted(q) ? 6 : 0)});
            }
        if (has_cast(p, BOLT))
            for (const Tornado& mt : e.tornadoes) {
                if (e.players[static_cast<size_t>(mt.owner)].team != p.team) continue;
                if (mt.kind == TK_STORM || mt.end <= T + R.bolt_delay + 4) continue;
                if (R.storm_radius == 0 && mt.heading >= 0) continue;
                auto [px, py] = predict_tornado_at(e, mt, T + R.bolt_delay);
                int foes = 0;
                for (const Player& o : e.players)
                    if (c.enemy(o) && cheb(o.x, o.y, px, py) <= R.tornado_radius + 3) ++foes;
                if (foes == 0) continue;
                int best_x = -1, best_y = -1;
                double best_sc = -1e9;
                for (int dy = -R.storm_radius; dy <= R.storm_radius; ++dy)
                    for (int dx = -R.storm_radius; dx <= R.storm_radius; ++dx) {
                        int cx = px + dx, cy = py + dy;
                        if (!e.inside(cx, cy) || cheb(p.x, p.y, cx, cy) > R.range[BOLT]) continue;
                        if (cheb(p.x, p.y, cx, cy) <= 1) continue;
                        if (e.is_water(cx, cy) && team_in_component(e, p.team, cx, cy, -1)) continue;
                        bool mate_on = false;
                        for (const Player& m : e.players)
                            if (m.alive && m.team == p.team && m.x == cx && m.y == cy) mate_on = true;
                        if (mate_on) continue;
                        double sc = 22.0 + 4 * foes - 0.5 * (std::abs(dx) + std::abs(dy));
                        for (const Player& o : e.players) {
                            if (!c.enemy(o)) continue;
                            auto op = predict(e, c.mem, o, T + R.bolt_delay);
                            if (op.first == cx && op.second == cy) sc += 16.0;
                            else if (o.x == cx && o.y == cy) sc += 8.0;
                        }
                        if (sc > best_sc) {
                            best_sc = sc;
                            best_x = cx;
                            best_y = cy;
                        }
                    }
                if (best_x >= 0) {
                    opts.push_back({cast_act(BOLT, best_x, best_y), best_sc});
                    if (mt.owner == c.me && mt.heading < 0) c.mem.storm_strike_tick = T;
                }
            }
        // the enemy I just shoved into water: lightning on it now
        if (has_cast(p, BOLT) && T - c.mem.jet_tick <= c.dt() && c.mem.jet_victim >= 0 && p.energy(ICE) < 1) {
            const Player& q = e.players[static_cast<size_t>(c.mem.jet_victim)];
            if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= R.range[BOLT] &&
                b.F.wet_at(std::min(R.bolt_delay, b.F.H - 1), e.idx(q.x, q.y)) && !team_in_component(e, p.team, q.x, q.y, -1))
                opts.push_back({cast_act(BOLT, q.x, q.y), 45.0});
        }
        if (c.team.focus >= 0) {
            const Player& q = e.players[focus];
            // Land a bolt after a visible allied rain or waterball, without
            // waiting for water to be present in this observation.
            if (c.team.role == ZAP && has_cast(p, BOLT) && cheb(p.x, p.y, q.x, q.y) <= R.range[BOLT] &&
                !e.is_water(q.x, q.y) && b.F.wet_at(std::min(R.bolt_delay, b.F.H - 1), e.idx(q.x, q.y)))
                opts.push_back({cast_act(BOLT, q.x, q.y), 36.0});
            for (auto& o : opts) o.s += combo_bonus(c, o.act, b.F);
        }
        std::sort(opts.begin(), opts.end(), [](const Opt& a, const Opt& b2) { return a.s > b2.s; });
        int tries = 0;
        for (const Opt& o : opts) {
            if (tries >= 3 || (c.team.focus >= 0 && o.s <= 0)) break;
            ++tries;
            if (!safe_cast(o.act)) continue;
            if (const Value* jd = o.act.find("dir")) {
                if (o.act.get_string("cast") == "jet") {
                    JetShot js = jet_shot(e, c.me, dir_from(jd->str_val));
                    c.mem.jet_tick = T;
                    c.mem.jet_victim = js.victim;
                } else if (o.act.get_string("cast") == "gust" && c.mem.gust_victim_hint >= 0) {
                    c.mem.jet_tick = T;  // shoved into water: lightning follows, as after a jet
                    c.mem.jet_victim = c.mem.gust_victim_hint;
                }
            }
            if (o.splash_x >= 0) {
                c.mem.splash_tick = T;
                c.mem.splash_x = o.splash_x;
                c.mem.splash_y = o.splash_y;
            }
            return o.act;
        }
    }

    // my lightning is about to hit water: get in line to shove an enemy into it
    {
        std::vector<int> goals;
        for (const Player& q : e.players) {
            if (!c.enemy(q) || e.is_water(q.x, q.y) || p.energy(WATER) < R.jet_cost) continue;
            for (int d = 0; d < 4; ++d) {
                int px = q.x, py = q.y;
                for (int s = 0; s < R.jet_push && e.passable(px + DX[d], py + DY[d]); ++s) {
                    px += DX[d];
                    py += DY[d];
                }
                const int L = zaps[static_cast<size_t>(e.idx(px, py))];
                if (L == INF || L - T < c.dt()) continue;
                for (int j = 1; j <= R.jet_range; ++j) {
                    int x = q.x - DX[d] * j, y = q.y - DY[d] * j;
                    if (e.stops_beam(x, y) || (e.player_at(x, y) >= 0 && e.player_at(x, y) != c.me)) break;
                    if (!e.is_water(x, y)) goals.push_back(e.idx(x, y));
                }
            }
        }
        if (!goals.empty()) return go(c, b, goal_term(e, goals, 3, true));
    }

    // a spear for range: charge where it is quiet, with an enemy at the edge of strike range
    bool held_target = false;
    for (const Player& q : e.players)
        if (c.enemy(q) && q.root >= 2 * c.dt() + 2) held_target = true;
    if (!p.charging && p.energy(BOLT) >= (held_target ? 2 * c.dt() : 7) && !e.is_water(p.x, p.y) && b.hold <= b.free.cost + 1) {
        const int ct = std::min(R.spear_max, p.energy(BOLT) / R.spear_cost);
        bool burner = false, target_far = false;
        for (const Player& q : e.players) {
            if (!c.enemy(q)) continue;
            int dq = cheb(p.x, p.y, q.x, q.y);
            if (dq <= 3 && q.energy(FIRE) >= 2) burner = true;
            // a target that will still be there when the charge is ready: a long draw, or water it cannot leave
            const int ready = 2 * c.dt() + 2;
            const bool sitting = (q.chan_el >= 0 && R.energy_cap - q.energy(q.chan_el) >= ready) ||
                                 (e.is_water(q.x, q.y) && ticks_to_dry(c, b.F, q) > ready) || q.charging ||
                                 q.root >= ready || (!walking(e, c.mem, q) && dq <= R.spear_range(2 * c.dt()) - 1);
            const bool held = q.root >= ready;  // frozen in place: my strike would land after it thaws
            if (dq >= (held ? 2 : 4) && dq <= R.spear_range(std::min(ct, 4)) && (held || frozen_until(c, q) <= T) && sitting) {
                SpearPath sp = spear_path(e, c.me, p.x, p.y, q.x, q.y, R.spear_speed(ct));
                if (!sp.wall && sp.victim == q.seat) target_far = true;
            }
        }
        if (!burner && target_far) {
            c.mem.charge_tick = T;
            return charge_act();
        }
    }

    // an enemy on a pit's edge and a cell a few steps away from which my push drops it in: go there before refilling
    const std::vector<uint8_t> launch = pit_launch(c);
    if (!launch.empty() && b.hold <= b.free.cost + 2) {
        std::vector<int> goals;
        for (size_t i = 0; i < launch.size(); ++i)
            if (launch[i] && !e.is_water(e.cells[i]) && !b.blocked[i]) goals.push_back(static_cast<int>(i));
        const int steps = goals.empty() ? INF : walk_dist(e, goals)[static_cast<size_t>(e.idx(p.x, p.y))];
        if (steps >= 1 && steps <= STORM_PIT_STEPS) return go(c, b, dry_term(c, goal_term(e, goals, 3, true)));
    }

    if (b.hold <= b.free.cost + 2 && !orb_walk(c).empty()) return go(c, b, goal_term(e, {e.idx(e.orb_x(), e.orb_y())}, 3));
    if (p.chan_el >= 0 && can_draw_here(c, b, p.chan_el)) return draw_act(p.chan_el);
    // refill: lightning at pylons, water at the lake or puddles
    int want = -1;
    // the third slot: wind (ice only if already held); it never pushes out water or lightning
    const int third = p.find_slot(ICE) >= 0 ? ICE : WIND;
    const bool third_room = p.find_slot(third) >= 0 || p.nslots < R.slot_cap;
    if (p.energy(BOLT) < 2 * g_cost[BOLT]) want = BOLT;
    else if (p.energy(WATER) < g_cost[WATER]) want = WATER;
    else if (third_room && p.energy(third) < R.cost[third]) want = third;
    else if (!is_full(R, p, BOLT)) want = BOLT;
    else if (third_room && !is_full(R, p, third)) want = third;
    bool near_enemy = false;
    for (const Player& q : e.players)
        if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= 3) near_enemy = true;
    if (want >= 0 && !(near_enemy && has_cast(p, BOLT))) {
        if (can_draw_here(c, b, want)) return draw_act(want);
        if (want == BOLT && p.energy(WATER) < R.energy_cap - 2 && can_draw_here(c, b, WATER)) return draw_act(WATER);
        std::vector<int> src;
        for (int i : source_cells(e, want, true))
            if (source_safe(b.F, i, 10)) src.push_back(i);
        if (!src.empty()) return go(c, b, goal_term(e, src, 2, true));
    }
    if (focus < 0) return hold_act();
    std::vector<int> term = goal_term(e, ring_cells(e, focus, 4 + std::min(0, c.mem.reach), 6 + std::min(0, c.mem.reach)), 2, true);
    // stay out of water while anybody else holds lightning
    bool bolts_out = false;
    for (const Player& q : e.players)
        if (c.enemy(q) && nc(q, BOLT) > 0) bolts_out = true;
    if (bolts_out)
        for (size_t i = 0; i < term.size(); ++i)
            if (e.is_water(e.cells[i])) term[i] += 12;
    for (size_t i = 0; i < launch.size(); ++i) term[i] -= launch[i] * 8 / 10;
    return go(c, b, term);
}

// ---------------------------------------------------------------------------------------------------------------
// sage: search with the engine

// One candidate action and, optionally, the follow-up it sets up (played in the forecast at follow_tick).
struct SageCand {
    Value act;
    int el = -1, spend = 0;  // element and energy it spends now
    int x = -1, y = -1;      // the cell it aims at (or -1 for a direction)
    std::vector<int> walls;  // cells this action turns into a wall (a shield): my plan cannot cross them
    Value follow;            // e.g. lightning on the puddle a waterball makes, or on the water a jet shoves into
    std::vector<ScriptStep> more;  // further scripted steps (charging a spear after a freeze)
    double bonus = 0;              // what the forecast cannot see (a shield blocking flames and jets)
    int follow_tick = -1, follow_el = -1, follow_spend = 0;
    int bx = -1, by = -1;    // the cell a planned bolt (the action's or the follow-up's) lands on
    bool bolt_now = false;   // the action itself is a strike
    double prio = 0;
    const char* what = "cast";
};

int focus_target(Ctx& c) {
    // shared by teammates: depends only on the state, measured from the team's centre
    const Engine& e = c.e;
    int sx = 0, sy = 0, n = 0;
    for (const Player& q : e.players)
        if (q.alive && q.team == c.self().team) {
            sx += q.x;
            sy += q.y;
            ++n;
        }
    if (n == 0) return -1;
    int best = -1;
    double bs = 1e18;
    for (const Player& q : e.players) {
        if (!c.enemy(q)) continue;
        double d = std::max(std::abs(q.x * n - sx), std::abs(q.y * n - sy)) / static_cast<double>(n);
        double s = d * 5.0 + q.hp * 0.3 + q.seat * 1e-3;
        if (s < bs) {
            bs = s;
            best = q.seat;
        }
    }
    return best;
}

struct EnemyEstimate {
    int seat;
    double r, h;  // damage through the baseline forecast: dodging well / doing what it does
};

// Damage q takes through F when it dodges as well as it can once it has seen my cast (r), and when it keeps doing
// what it does (h). delayed: a follow-up cast it only sees at that tick. A player the forecast's first tick moved
// (a water jet) is planned from where it landed, its draw or charge broken; one that stands still "keeps doing
// what it does" exactly as the forecast played it.
std::pair<double, double> enemy_damage(Ctx& c, const Forecast& F, const Player& q0, int delayed) {
    Player q = q0;
    bool pushed = false;
    double sure = 0;
    if (static_cast<size_t>(q0.seat) < F.after.size()) {
        const Player& a = F.after[static_cast<size_t>(q0.seat)];
        if (a.root > q.root) {  // frozen in place by the first tick (counted from the next decision's view)
            q.root = a.root + 1;
            pushed = true;
        }
        const bool fell = F.fell[static_cast<size_t>(q0.seat)] == 0;
        if (a.x != q0.x || a.y != q0.y || fell) {
            q.x = a.x;
            q.y = a.y;
            q.chan_el = -1;
            q.charging = false;
            q.charge = 0;
            pushed = true;
        }
        if (fell) {  // no dodging a fall once pushed: it climbs out hurt and stunned
            q.stun = std::max(q.stun, a.stun + 1);
            sure = c.e.R.pit_damage;
        }
    }
    std::vector<uint8_t> bq = blocked_except(c.e, q.seat);
    double r = plan_for(c, F, q, c.T() + c.dt(), -1, nullptr, &bq).cost;
    if (delayed > 0) r = 0.5 * r + 0.5 * plan_for(c, F, q, delayed, -1, nullptr, &bq).cost;
    r += sure;
    double h;
    if (!pushed && walking(c.e, c.mem, q0)) h = walk_damage(c, F, q0);
    else if (static_cast<size_t>(q0.seat) < F.lost.size())  // as the forecast played it, then where it was left
        h = F.lost[static_cast<size_t>(q0.seat)] + F.risk[static_cast<size_t>(F.end_cell[static_cast<size_t>(q0.seat)])];
    else
        h = still_damage(F, c.dt(), c.e.idx(q.x, q.y), paralysis_ready(c.e.R, q));
    return {r, h};
}

// What a spear charged to `charge`, thrown `wait` ticks from now, could do from here: the best chance-weighted damage
// on one enemy in reach on a clear line. It counts on targets that will still be there: water it cannot wade out
// of (the zap takes the whole water), a stun, a long draw; a spear in flight is seen and a walker steps aside.
double spear_potential(Ctx& c, const Forecast& F, int charge, int wait, int focus) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    if (charge < R.spear_min) return 0;
    const int range = R.spear_range(charge), dmg = R.spear_damage(charge), speed = R.spear_speed(charge);
    double best = 0;
    for (const Player& q : e.players) {
        if (!c.enemy(q) || cheb(p.x, p.y, q.x, q.y) > range) continue;
        SpearPath sp = spear_path(e, c.me, p.x, p.y, q.x, q.y, speed);
        if (sp.wall || sp.victim != q.seat) continue;
        const int hit = wait + sp.ticks;
        double chance = walking(e, c.mem, q) ? 0.05 : 0.2;
        if (sp.zap && !team_in_component(e, p.team, q.x, q.y, -1) && ticks_to_dry(c, F, q) > hit) chance = 0.9;
        else if (q.stun > hit || q.root > hit) chance = 0.9;  // stunned or frozen in place past the hit
        else if (q.chan_el >= 0 && e.R.energy_cap - q.energy(q.chan_el) >= hit) chance = 0.5;
        else if (q.charging) chance = 0.4;
        else if (sp.ticks <= 1 && wait == 0) chance = 0.8;
        best = std::max(best, chance * std::min(dmg, q.hp) * (q.seat == focus ? 1.15 : 1.0));
    }
    return best;
}

// A side orb fills only the slots still held. Compare alternative pickups instead
// of rewarding positions between several orbs as if one walk collected them all.
std::vector<double> side_orb_value(const Ctx& c) {
    const Engine& e = c.e;
    if (e.side_orbs.empty()) return {};
    const Player& p = c.self();
    auto refill = [&](const Player& q) {
        double gain = 0;
        for (int j = 0; j < q.nslots; ++j) {
            const int el = q.slot_el[j];
            gain += energy_value(el, e.R.energy_cap) - energy_value(el, q.slot_en[j]);
        }
        return gain;
    };
    const double need = refill(p);
    if (need <= 0) return {};
    std::vector<double> value;
    for (const auto& orb : e.side_orbs) {
        if ((!orb.here && orb.next_tick < 0) || !e.passable(orb.x, orb.y)) continue;
        const auto d = walk_dist(e, {e.idx(orb.x, orb.y)});
        // Optimistic dry-ground arrival. The planner still prices water, hazards and blocking.
        auto arrival = [&](const Player& q) {
            const int steps = d[static_cast<size_t>(e.idx(q.x, q.y))];
            if (steps == INF) return INF;
            if (!steps) return e.tick;
            return e.tick + std::max({1, q.move_cd, q.root, q.stun}) - 1 + (steps - 1) * e.R.move_ticks;
        };
        const int mine = arrival(p);
        if (mine == INF || orb.next_tick > mine + 2 * c.dt()) continue;
        const int pickup = std::max(mine, orb.next_tick);
        const int layer = e.layer_of(orb.x, orb.y);
        if (layer <= e.last_ring_layer() && pickup >= e.ring_tick(layer)) continue;
        const double uncontested = std::min(SAGE_ORB, need);
        double worth = uncontested;
        for (const Player& q : e.players) {
            if (!q.alive || q.seat == c.me) continue;
            const int other = arrival(q);
            if (c.enemy(q)) {
                if (other + e.R.move_ticks < mine) worth = 0;
                else if (other <= pickup) worth = std::min(worth, 0.5 * uncontested);
            } else if (c.team.focus >= 0 && c.team.calls[q.seat] == REFILL && c.team.role != REFILL &&
                       other <= mine + e.R.move_ticks && refill(q) > need) {
                // A teammate one step behind explicitly needs this side orb.
                worth = 0;
            } else if (other <= mine) {
                // Yield to a closer teammate who needs a refill. Break equal races by need, then seat.
                const double theirs = refill(q);
                if (theirs > 0 && (other < mine || theirs > need || (theirs == need && q.seat < c.me))) worth = 0;
            }
        }
        if (worth <= 0) continue;
        if (value.empty()) value.resize(d.size());
        for (size_t i = 0; i < d.size(); ++i)
            value[i] = std::max(value[i], worth * (1.0 - d[i] / 12.0));
    }
    return value;
}

Value act_sage(Ctx& c) {
    const Engine& e = c.e;
    const Player& p = c.self();
    const Rules& R = e.R;
    const int T = c.T(), dt = c.dt();
    if (is_stunned(p)) return hold_act();
    g_work = 0;
    const int H = 20;
    Forecast FB;
    run_forecast(e, c.sim, FB, H, c.me, {}, true);
    add_threat(e, FB, c.me, true, true);
    const std::vector<uint8_t> blocked = blocked_except(e, c.me);
    const int focus = c.team.focus >= 0 ? c.team.focus : focus_target(c);
    // Reserve a teammate's next step. For each candidate, also compare damage
    // and stun on that path to the no-cast baseline, up to two walking steps.
    struct PathStep { int step, i, seat; };
    std::vector<PathStep> paths;
    std::vector<int> reserved;
    if (c.team.focus >= 0) {
        for (const Player& m : e.players) {
            if (!c.mate(m) || !walking(e, c.mem, m)) continue;
            for (int k = 0; k < std::min(FB.H, 2 * R.move_ticks); ++k) {
                auto xy = predict(e, c.mem, m, T + k);
                if (xy.first == m.x && xy.second == m.y) continue;
                const int i = e.idx(xy.first, xy.second);
                paths.push_back({k, i, m.seat});
                if (k == 0) reserved.push_back(i);
            }
        }
    }
    const int last_layer = e.last_ring_layer();
    // the last cell (a lake cell here) only matters once the last ring but one is about to close; before that the
    // dry ground left inside the ring is safer
    const bool endgame = T >= e.ring_tick(last_layer - 1) - 24;
    // ice holds me on the last cell when the ring closes: keep a full bar from some time before
    struct MultReset {
        ~MultReset() { g_value_mult[ICE] = 1.0; }
    } mult_reset;
    if (T >= e.ring_tick(last_layer) - 300) g_value_mult[ICE] = 2.0;

    // ---- the last cell the ring leaves: hold it, frozen onto it (no jet moves me), casting from there
    // the final ring: on the last cell, freeze the lake round me once (ice does not conduct lightning)
    if (endgame && e.layer_of(p.x, p.y) > last_layer && e.is_water(p.x, p.y) && cast_ready(p) && p.energy(ICE) >= 2) {
        bool zapper = false;
        for (const Player& q : e.players)
            if (c.enemy(q) && (has_cast(q, BOLT) || q.energy(BOLT) >= R.chain_cost)) zapper = true;
        if (zapper) return freeze_act(p.x, p.y, std::min(p.energy(ICE), 5));
    }
    if (endgame && e.layer_of(p.x, p.y) > last_layer) {
        // an enemy that could push me off this window: a jet from in line or one step from it (it moves before it
        // jets), a gust within its reach plus a step, a tornado close by; or the ring about to close
        bool pusher = false;
        for (const Player& q : e.players) {
            if (!c.enemy(q) || q.stun >= 2) continue;
            const int d = cheb(p.x, p.y, q.x, q.y);
            if (q.energy(WATER) >= R.jet_cost && d <= R.jet_range + 1 && (std::abs(q.x - p.x) <= 1 || std::abs(q.y - p.y) <= 1))
                pusher = true;
            if (q.energy(WIND) >= 2 && d <= R.gust_radius(std::min(R.gust_max, q.energy(WIND))) + 1) pusher = true;
        }
        for (const Tornado& et : e.tornadoes)
            if (e.players[static_cast<size_t>(et.owner)].team != p.team && cheb(et.x, et.y, p.x, p.y) <= R.tornado_radius + 2)
                pusher = true;
        if (T >= e.ring_tick(last_layer) - 12) pusher = true;
        // re-freeze while still held (when root_safe_ticks == 0) or once root & root_safe have ended
        if (pusher && p.root_safe <= 1 && (R.root_safe_ticks == 0 ? p.root <= R.cast_cooldown + 1 : p.root == 0) && cast_ready(p) && p.energy(ICE) >= 1 && p.hp > 2 * R.freeze_damage)
            return freeze_act(p.x, p.y, 1);
    }

    // ---- terminal value of the cell I end on (lower is better): offence, threat, resources, the ring
    std::vector<int> term(e.cells.size(), 0);
    {
        const bool armed = has_cast(p, FIRE) || has_cast(p, BOLT) || p.energy(FIRE) >= 2 * R.flame_cost;
        std::vector<int> dsrc[EL_COUNT];
        for (int el = 0; el < EL_COUNT; ++el)
            if (p.energy(el) < (el == WATER ? 1 : 2) * g_cost[el]) dsrc[el] = walk_dist(e, source_cells(e, el, true));
        bool zappers = false, freezers = false, pushers = false;
        for (const Player& q : e.players) {
            if (c.enemy(q) && (nc(q, BOLT) > 0 || nc(q, WATER) > 0)) zappers = true;
            if (c.enemy(q) && q.energy(ICE) >= 1) freezers = true;
            if (c.enemy(q) && (q.energy(WATER) >= R.jet_cost || q.energy(WIND) >= 2) && cheb(p.x, p.y, q.x, q.y) <= 9) pushers = true;
        }
        for (const Tornado& tw : e.tornadoes)
            if (e.players[static_cast<size_t>(tw.owner)].team != p.team && cheb(tw.x, tw.y, p.x, p.y) <= 5) pushers = true;
        std::vector<uint8_t> drop;
        const bool drop_any = tower_drop_cells(e, c.me, drop);
        const std::vector<uint8_t> launch = pit_launch(c);
        const std::vector<int> orb = orb_walk(c);
        const auto side = side_orb_value(c);
        // with someone about who can push: a cell two pushes away from magma (or a ring about to close) is a trap
        auto near_lava = [&](int x, int y) {
            for (int d = 0; d < 4; ++d)
                for (int k = 1; k <= 2; ++k) {
                    int nx = x + DX[d] * k, ny = y + DY[d] * k;
                    if (!e.inside(nx, ny)) break;
                    const int L = e.layer_of(nx, ny);
                    if (e.cell(nx, ny).t == MAGMA || (L <= last_layer && e.ring_tick(L) - T <= 12 && e.ring_tick(L) >= T)) return true;
                    if (!e.passable(nx, ny)) break;
                }
            return false;
        };
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                const int i = e.idx(x, y);
                double v = 0;
                if (focus >= 0 && armed && !endgame) {
                    const Player& f = e.players[static_cast<size_t>(focus)];
                    int d = cheb(x, y, f.x, f.y);
                    if (d >= 3 && d <= 5) v += 6;
                    else if (d == 6) v += 4;
                    else if (d == 2) v += 2;
                    else if (d == 7) v += 2;
                    else if (d > 7) v -= 0.7 * (d - 7);
                }
                for (const Player& q : e.players) {
                    if (!c.enemy(q)) continue;
                    int d = cheb(x, y, q.x, q.y);
                    if (nc(q, FIRE) > 0) v -= d <= 1 ? 8 : d == 2 ? 5 : d == 3 ? 2 : 0;
                }
                for (int el = 0; el < EL_COUNT; ++el) {
                    if (dsrc[el].empty()) continue;
                    int d = dsrc[el][static_cast<size_t>(i)];
                    if (d == INF) continue;
                    v += next_cast_value(p, el) * (c.team.role == REFILL ? 0.95 : 0.6) * std::max(0.0, 1.0 - d / 12.0);
                }
                if (zappers) {  // swamps are where lightning kills: keep to dry ground
                    int wet = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (e.inside(x + dx, y + dy) && FB.wet_at(H - 1, e.idx(x + dx, y + dy))) ++wet;
                    v -= 1.5 * wet;
                    if (FB.wet_at(H - 1, i)) {
                        // inside the ring, until the last rings leave only the lake, keep out of it
                        v -= T >= R.ring_start && T < e.ring_tick(last_layer - 3) ? 12 : 4;
                        bool edge = false;
                        for (int d = 0; d < 4; ++d)
                            if (e.passable(x + DX[d], y + DY[d]) && !FB.wet_at(H - 1, e.idx(x + DX[d], y + DY[d]))) edge = true;
                        if (!edge) v -= 8;
                    }
                }
                double pickup = side.empty() ? 0.0 : side[static_cast<size_t>(i)];
                if (!orb.empty() && orb[static_cast<size_t>(i)] != INF)
                    pickup = std::max(pickup, SAGE_ORB * std::max(0.0, 1.0 - orb[static_cast<size_t>(i)] / 20.0));
                v += pickup;
                const int layer = e.layer_of(x, y);
                if (T > R.ring_start - 150) v -= 0.4 * std::max(0, 8 - layer);
                if (pushers && T >= R.ring_start && near_lava(x, y)) v -= 10;
                if (drop_any && drop[static_cast<size_t>(i)]) v += 10;  // my burning tower falls onto them from here
                if (!launch.empty()) v += SAGE_PIT_SEEK * launch[static_cast<size_t>(i)];  // my push drops one into a pit from here
                // and a buffer of two layers inside the next ring to close (one push is two cells)
                if (pushers && T >= R.ring_start - 60 && layer <= e.ring_layer + 1 && layer <= last_layer) v -= 8;
                // the ring about to take this cell; an enemy with ice can hold me on it until then: keep well inside
                if (layer <= last_layer && e.ring_tick(layer) > T) {  // graded: sooner is worse, so the pull is inward
                    const int left = e.ring_tick(layer) - T;
                    if (left < 40) v -= 30;
                    if (left < 100) v -= 20;
                    if (freezers && left < 120) v -= 15;
                }
                if (endgame) v += layer > last_layer ? 40 : layer == last_layer ? 12 : 0;
                term[static_cast<size_t>(i)] = static_cast<int>(std::lround(-v)) + (c.mem.noise.empty() ? 0 : c.mem.noise[static_cast<size_t>(i)]);
            }
    }

    struct Option {
        Value act;
        double score;
        const char* what;
    };
    std::vector<Option> options;
    auto add = [&](Value act, double s, const char* what) {
        if (!reserved.empty() && act.find("move")) {
            int dir = dir_from(act.get_string("move"));
            if (dir >= 0) {
                int to = e.idx(p.x + DX[dir], p.y + DY[dir]);
                if (std::find(reserved.begin(), reserved.end(), to) != reserved.end()) s -= 6;
            }
        }
        options.push_back({std::move(act), s + c.mem.rng.unit() * 0.8, what});
    };
    // Least real damage I can take through F after an option (no taste, no threats). An option that leaves no
    // way to survive, or only a narrow one, is priced as what it is; damage an option accepts that the best free
    // plan would avoid counts half again (a sage does not trade its own health for a maybe).
    const double free_safe = plan_for(c, FB, p, 0, -1, nullptr, &blocked, 1000, false).dmg;
    auto survival = [&](const Forecast& F, int hold_until, int forced) {
        double d = plan_for(c, F, p, hold_until, forced, nullptr, &blocked, 1000, false).dmg;
        double pen = 0.5 * std::max(0.0, d - free_safe);
        if (d >= p.hp) pen += 120.0;
        else if (d >= p.hp - 12) pen += 25.0;
        return pen;
    };
    // A spear being charged is worth what it may still hit at the charge it is heading for (the one a new charge
    // is valued at); anything but holding on throws that away. Nobody coming into reach for a few seconds makes
    // it worth less and less: standing there is a stalemate, not a fight.
    const int bolt_en = p.energy(BOLT);
    const int spear_goal = 2 * dt;
    double keep_charge = 0;
    if (p.charging) {
        const int more = std::max(0, std::min(R.spear_max - p.charge, std::min(bolt_en / R.spear_cost, spear_goal - p.charge)));
        keep_charge = 0.6 * spear_potential(c, FB, p.charge + more, more, focus) - energy_cost(BOLT, bolt_en, more * R.spear_cost);
        const int held = T - c.mem.charge_tick;
        if (held > 30) keep_charge *= std::max(0.0, 1.0 - (held - 30) / 20.0);
    }

    // ---- moving or standing (standing keeps a draw or a charge going)
    for (int d = 0; d < 4; ++d) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (!e.passable(nx, ny) || blocked[static_cast<size_t>(e.idx(nx, ny))]) continue;
        PlanResult r = plan_for(c, FB, p, 0, d, &term, &blocked);
        if (r.cost < INF) add(move_act(d), -r.cost - survival(FB, 0, d), "move");
    }
    const PlanResult hold = plan_for(c, FB, p, T + dt, -1, &term, &blocked);
    add(hold_act(), -hold.cost - survival(FB, T + dt, -1) + keep_charge, p.charging ? "charge" : "hold");
    // ---- steering my tornado (it costs the decision, not the cooldown): at the nearest enemy, which cannot outrun it
    // (every steer also feeds it steer_refill ticks, so the wind I hold counts as time it has left)
    const std::vector<PitShot> shots = pit_shots(c);
    const double steer_price = energy_cost(WIND, p.energy(WIND), R.steer_cost);
    for (const PitShot& s : shots)
        if (s.steer) add(s.act, -hold.cost - survival(FB, T + dt, -1) + s.value - steer_price, "steer_pit");
    if (const Tornado* mt = my_tornado(e, c.me)) {
        const int life = std::min(R.tornado_ticks, mt->end - T + p.energy(WIND) / std::max(1, R.steer_cost) * R.steer_refill);
        if (can_steer(R, p, *mt)) {
            int best = -1, bd = INF;
            for (const Player& q : e.players)
                if (c.enemy(q) && manhattan(q.x, q.y, mt->x, mt->y) < bd) {
                    bd = manhattan(q.x, q.y, mt->x, mt->y);
                    best = q.seat;
                }
            if (best >= 0 && bd <= life / R.tornado_move) {  // it can still get there
                const Player& q = e.players[static_cast<size_t>(best)];
                auto pr = tornado_aim(e, q, mt->x, mt->y, predict(e, c.mem, q, T + R.tornado_move));
                const int d = tornado_step_towards(e, mt->x, mt->y, pr.first, pr.second);
                // the right way already: only to keep it alive, close to its victim, when its time runs out
                const bool feed = d == mt->heading && mt->end - T <= R.steer_refill && bd <= 4;
                if (d >= 0 && (d != mt->heading || feed) && cheb(p.x, p.y, mt->x + DX[d], mt->y + DY[d]) > R.tornado_radius + 1) {
                    const int dmg = mt->kind == TK_FIRE ? R.tornado_fire_damage : mt->kind == TK_STORM ? R.storm_damage : R.tornado_damage;
                    add(steer_act(d), -hold.cost - survival(FB, T + dt, -1) + std::min<double>(q.hp, (feed ? 2.0 : 4.0) * dmg) - steer_price,
                        feed ? "feed" : "steer");
                }
            }
        }
    }
    // ---- drawing: two windows of it (it can stop at any decision); never throwing away a fuller slot
    for (int el = 0; el < EL_COUNT; ++el) {
        if (is_full(R, p, el) || !e.source_near(el, p.x, p.y)) continue;
        const int until = T + 2 * dt;
        const int g = draw_gain(R, p, el, 2 * dt);
        PlanResult r = plan_for(c, FB, p, until, -1, &term, &blocked);
        double gain = energy_value(el, p.energy(el) + g) - energy_value(el, p.energy(el)) - draw_loss(R, p, el);
        // enemies close by with something to throw make standing still a bad idea
        for (const Player& q : e.players)
            if (c.enemy(q) && (nc(q, FIRE) > 0 || nc(q, BOLT) > 0) && cheb(p.x, p.y, q.x, q.y) <= 3)
                gain -= 6;
        if (r.cost < INF) add(draw_act(el), -r.cost + gain - survival(FB, until, -1), "draw");
    }
    // ---- starting a lightning spear: standing still for a few windows, for a hit that is hard to dodge
    if (!p.charging && bolt_en >= R.spear_min * R.spear_cost + 1) {
        const int ct = std::min(R.spear_max, std::min(bolt_en / R.spear_cost, spear_goal));
        double pot = spear_potential(c, FB, ct, ct, focus);
        if (pot > 0) {
            const int until = T + 2 * dt;
            PlanResult r = plan_for(c, FB, p, until, -1, &term, &blocked);
            if (r.cost < INF)
                add(charge_act(), -r.cost + 0.6 * pot - energy_cost(BOLT, bolt_en, ct * R.spear_cost) - survival(FB, until, -1),
                    "charge");
        }
    }

    // ---- casting
    const bool can_spear = p.charging && p.charge >= R.spear_min;
    const bool armed = has_cast(p, FIRE) || has_cast(p, WATER) || has_cast(p, BOLT) || p.energy(FIRE) >= R.flame_cost ||
                       p.energy(WATER) >= R.jet_cost || p.energy(WIND) >= 1 || can_spear;
    if (cast_ready(p) && armed) {
        // the nearest enemies in reach (at most three: crowded modes must stay cheap)
        std::vector<std::pair<int, int>> near_enemies;  // (distance, seat)
        for (const Player& q : e.players)
            if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= std::max(R.range[BOLT], can_spear ? R.spear_range(p.charge) : 0) + 3)
                near_enemies.push_back({cheb(p.x, p.y, q.x, q.y), q.seat});
        std::sort(near_enemies.begin(), near_enemies.end());
        if (near_enemies.size() > 3) near_enemies.resize(3);
        std::vector<EnemyEstimate> est;
        for (const auto& ne : near_enemies) {
            const Player& q = e.players[static_cast<size_t>(ne.second)];
            auto rh = enemy_damage(c, FB, q, 0);
            est.push_back({q.seat, rh.first, rh.second});
            DBG("  enemy " << q.seat << " at " << q.x << "," << q.y << " hp " << q.hp << " r " << rh.first << " h " << rh.second);
        }
        // teammates: how much they take through the baseline, dodging and standing still
        std::vector<std::pair<double, double>> base_mate(e.players.size(), {0.0, 0.0});
        for (const Player& m : e.players)
            if (c.mate(m)) base_mate[static_cast<size_t>(m.seat)] = enemy_damage(c, FB, m, 0);
        int enemies_left = 0;
        for (const Player& q : e.players)
            if (c.enemy(q)) ++enemies_left;

        // soaking myself is a risk while an enemy close by holds chain lightning, a spear or ice
        bool wet_hazard = false;
        for (const Player& q : e.players)
            if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= 9 &&
                (q.energy(ICE) >= 1 || (R.zap_stun && !paralysis_ready(R, p) && (q.energy(BOLT) >= R.chain_cost || q.charging))))
                wet_hazard = true;

        std::vector<SageCand> cands;
        auto push_ball = [&](int el, int x, int y, double prio, int bx = -1, int by = -1) {
            if (!e.inside(x, y) || cheb(p.x, p.y, x, y) > R.range[el] || !has_cast(p, el)) return;
            for (const SageCand& k : cands)
                if (k.el == el && k.x == x && k.y == y && k.bx == bx && k.by == by &&
                    std::string(k.what) == skill_name(ball_skill(el)))
                    return;
            SageCand k;
            k.act = cast_act(el, x, y);
            k.el = el;
            k.spend = g_cost[el];
            k.x = x;
            k.y = y;
            k.prio = prio;
            k.what = skill_name(ball_skill(el));
            if (el == BOLT) {
                k.bolt_now = true;
                k.bx = x;
                k.by = y;
            } else if (bx >= 0 && has_cast(p, BOLT)) {  // water now, lightning on it when the cooldown is over
                k.follow = cast_act(BOLT, bx, by);
                k.follow_tick = T + R.cast_cooldown;
                k.follow_el = BOLT;
                k.follow_spend = g_cost[BOLT];
                k.bx = bx;
                k.by = by;
            }
            cands.push_back(k);
        };
        for (const EnemyEstimate& es : est) {
            const Player& q = e.players[static_cast<size_t>(es.seat)];
            int dq = cheb(p.x, p.y, q.x, q.y);
            double w = (q.seat == focus ? 3.0 : 0.0) - dq * 0.5;
            // fire on, ahead of, and around the enemy
            if (has_cast(p, FIRE)) {
                auto pr = predict(e, c.mem, q, T + std::max(1, dq));
                if (!fire_reaches(R, p.x, p.y, pr.first, pr.second)) push_ball(FIRE, pr.first, pr.second, 20 + w);
                if (!fire_reaches(R, p.x, p.y, q.x, q.y)) push_ball(FIRE, q.x, q.y, 18 + w);
                for (int d = 0; d < 4; ++d) {
                    int tx = q.x + DX[d], ty = q.y + DY[d];
                    if (!fire_reaches(R, p.x, p.y, tx, ty)) push_ball(FIRE, tx, ty, 10 + w);
                }
                for (int d = 0; d < 4; ++d) {
                    int tx = q.x + 2 * DX[d], ty = q.y + 2 * DY[d];
                    if (!fire_reaches(R, p.x, p.y, tx, ty)) push_ball(FIRE, tx, ty, 4 + w);
                }
            }
            // lightning on an enemy (lands if it cannot or does not move), or on the water it will stand in
            if (has_cast(p, BOLT)) {
                int prio = 8;
                if (frozen_until(c, q) > T + R.bolt_delay) prio = 30;
                const int k6 = std::min(R.bolt_delay, FB.H - 1);
                if (FB.wet_at(k6, e.idx(q.x, q.y))) {
                    prio = 28;
                    if (cheb(p.x, p.y, q.x, q.y) > R.range[BOLT]) {
                        // any cell of its water in range will do
                        int bx = -1, by = -1, bd = INF;
                        std::vector<int> stack{e.idx(q.x, q.y)};
                        std::vector<char> seen(e.cells.size(), 0);
                        seen[static_cast<size_t>(stack[0])] = 1;
                        while (!stack.empty()) {
                            int i = stack.back();
                            stack.pop_back();
                            int x = i % e.w, y = i / e.w;
                            int d = cheb(p.x, p.y, x, y);
                            if (d <= R.range[BOLT] && d < bd) {
                                bd = d;
                                bx = x;
                                by = y;
                            }
                            for (int k = 0; k < 4; ++k) {
                                int nx = x + DX[k], ny = y + DY[k];
                                if (!e.inside(nx, ny)) continue;
                                int n = e.idx(nx, ny);
                                if (seen[static_cast<size_t>(n)] || !FB.wet_at(k6, n)) continue;
                                seen[static_cast<size_t>(n)] = 1;
                                stack.push_back(n);
                            }
                        }
                        if (bx >= 0) push_ball(BOLT, bx, by, prio + w);
                    }
                }
                push_ball(BOLT, q.x, q.y, prio + w);
            }
            // a water ball soaks an enemy: chain lightning can paralyse it on any ground, a freeze roots it on any ground
            if (has_cast(p, WATER) && q.wet <= R.cast_cooldown && !e.is_water(q.x, q.y)) {
                auto pr = predict(e, c.mem, q, T + std::max(1, dq));
                const int dw = cheb(p.x, p.y, pr.first, pr.second);
                if (dw <= R.range[WATER] && dw > R.water_radius + 1) {
                    SageCand k;
                    k.act = cast_act(WATER, pr.first, pr.second);
                    k.el = WATER;
                    k.spend = g_cost[WATER];
                    k.x = pr.first;
                    k.y = pr.second;
                    k.follow_tick = T + R.cast_cooldown;
                    k.follow_el = -1;
                    if (p.energy(BOLT) >= R.chain_cost && dw <= R.chain_range) {
                        SageCand f = k;
                        f.follow = chain_act(q.seat);
                        f.follow_el = BOLT;
                        f.follow_spend = R.chain_cost;
                        f.prio = 17 + w;
                        f.what = "waterball+chain";
                        cands.push_back(f);
                    }
                    if (p.energy(ICE) >= 1 && dw <= R.range[ICE]) {
                        SageCand f = k;
                        f.follow = freeze_act(pr.first, pr.second, 1);
                        f.follow_el = ICE;
                        f.follow_spend = 1;
                        f.prio = 15 + w;
                        f.what = "waterball+freeze";
                        cands.push_back(f);
                    }
                }
            }
            // water under an enemy, then lightning on the puddle (or standalone when waterball has impact dmg/push)
            if (has_cast(p, WATER) && has_cast(p, BOLT) && !FB.wet_at(R.bolt_delay, e.idx(q.x, q.y))) {
                auto pr = predict(e, c.mem, q, T + std::max(1, dq));
                if (cheb(p.x, p.y, pr.first, pr.second) <= R.range[BOLT] && manhattan(p.x, p.y, pr.first, pr.second) >= 3)
                    push_ball(WATER, pr.first, pr.second, 16 + w, pr.first, pr.second);
            } else if (has_cast(p, WATER) && (R.water_hit_damage > 0 || R.water_push > 0)) {
                auto pr = predict(e, c.mem, q, T + std::max(1, dq));
                if (cheb(p.x, p.y, pr.first, pr.second) <= R.range[WATER] && manhattan(p.x, p.y, pr.first, pr.second) >= 3)
                    push_ball(WATER, pr.first, pr.second, 15 + w + R.water_hit_damage * 0.5);
            }
        }
        // flames: an enemy in line within reach (or stepping into it), or the grass beside one
        bool zap_risk = false;  // I stand in or by water and an enemy holds lightning
        for (const Player& q : e.players)
            if (c.enemy(q) && q.energy(BOLT) >= g_cost[BOLT]) zap_risk = true;
        if (zap_risk) {
            bool wet = false;
            for (int d = -1; d < 4; ++d)
                if (e.is_water(p.x + (d < 0 ? 0 : DX[d]), p.y + (d < 0 ? 0 : DY[d]))) wet = true;
            zap_risk = wet;
        }
        if (p.energy(FIRE) >= R.flame_cost) {
            const bool can_step = p.move_cd <= 1 && !is_rooted(p);
            for (int md = -1; md < (can_step ? 4 : 0); ++md) {
                int ox = p.x, oy = p.y;
                if (md >= 0) {
                    ox += DX[md];
                    oy += DY[md];
                    if (!e.passable(ox, oy) || blocked[static_cast<size_t>(e.idx(ox, oy))]) continue;
                    const Cell& oc = e.cell(ox, oy);
                    if (oc.t == MAGMA || oc.burn > 0) continue;
                }
                for (int d = 0; d < 4; ++d) {
                    double prio = 0;
                    bool mate = false;
                    for (int j = 1; j <= R.flame_range; ++j) {
                        int x = ox + DX[d] * j, y = oy + DY[d] * j;
                        if (!e.inside(x, y)) break;
                        const int t = e.cell(x, y).t;
                        if (t == WALL || t == BRAZIER || t == PYLON || t == CRYSTAL || e.cell(x, y).wall > 0) break;
                        for (const Player& q : e.players) {
                            if (c.mate(q) && q.x == x && q.y == y) mate = true;
                            if (!c.enemy(q)) continue;
                            auto pr = predict(e, c.mem, q, T);
                            if ((pr.first == x && pr.second == y) || (q.x == x && q.y == y))
                                prio = std::max(prio, 24.0 + (q.seat == focus ? 3 : 0));
                            else if (md < 0 && e.flammable(e.cell(x, y)) && manhattan(q.x, q.y, x, y) <= 2)
                                prio = std::max(prio, 7.0);
                        }
                        if (t == WOOD || t == TOWER) break;
                    }
                    // a flame dries the puddles in its line: a way out of a swamp an enemy could zap
                    if (md < 0 && prio <= 0 && zap_risk) {
                        int dried = 0;
                        for (int j = 1; j <= R.flame_range; ++j) {
                            int x = ox + DX[d] * j, y = oy + DY[d] * j;
                            if (e.stops_beam(x, y)) break;
                            if (e.cell(x, y).puddle > 0) ++dried;
                        }
                        if (dried >= 2) prio = 9 + dried;
                    }
                    if (mate || prio <= 0) continue;
                    if (md >= 0) {
                        if (md == (d + 2) % 4) prio += 2.5;
                        else if (md != d) prio += 2.0;
                        else prio += 0.5;
                    }
                    SageCand k;
                    k.act = flame_move_act(d, md);
                    k.el = FIRE;
                    k.spend = std::min(p.energy(FIRE), dt * R.flame_cost);
                    k.prio = prio;
                    k.what = md >= 0 ? "flame+move" : "flame";
                    cands.push_back(k);
                }
            }
        }
        // water jets: whoever is first in line; into my lightning, fire or magma, or with lightning to follow
        if (p.energy(WATER) >= R.jet_cost) {
            const std::vector<int> zaps = my_zaps(c, FB);
            for (int d = 0; d < 4; ++d) {
                JetShot js = jet_shot(e, c.me, d);
                if (js.victim < 0 || !c.enemy(e.players[static_cast<size_t>(js.victim)])) continue;
                const int di = e.idx(js.x, js.y);
                double prio = 14 + (js.victim == focus ? 3 : 0) + js.impact;
                if (zaps[static_cast<size_t>(di)] < INF) prio = 45;
                else if (js.pushed > 0 && FB.at(0, di) > 0) prio = 30;
                if (js.fell) prio = 50;
                if (p.charging && p.charge >= R.spear_min) prio = std::max(prio, 20.0 + R.spear_damage(p.charge));  // a surge
                SageCand k;
                k.act = dir_act(SK_JET, d);
                k.el = WATER;
                k.spend = R.jet_cost;
                k.prio = prio;
                k.what = "jet";
                {  // a jet breaks a spear being charged (the forecast has nobody throw it)
                    const Player& v = e.players[static_cast<size_t>(js.victim)];
                    if (v.charging && v.charge >= R.spear_min) {
                        k.bonus = 0.6 * R.spear_damage(std::min(R.spear_max, v.charge + dt));
                        k.prio = std::max(k.prio, 20.0 + k.bonus);
                    }
                }
                cands.push_back(k);
                if (!js.fell && pit_line(c, js, d)) {  // shoved up to a pit: the next jet drops it in
                    SageCand f = k;
                    f.follow = dir_act(SK_JET, d);
                    f.follow_tick = T + R.jet_cooldown + (R.jet_cooldown % dt ? dt - R.jet_cooldown % dt : 0);
                    f.follow_el = WATER;
                    f.follow_spend = R.jet_cost;
                    f.prio = std::max(prio, 28.0);
                    f.what = "jet+jet";
                    cands.push_back(f);
                }
                if (p.energy(BOLT) >= R.chain_cost && cheb(p.x, p.y, js.x, js.y) <= R.chain_range) {
                    SageCand f = k;
                    f.follow = chain_act(js.victim);
                    f.follow_tick = T + R.jet_cooldown + (R.jet_cooldown % dt ? dt - R.jet_cooldown % dt : 0);
                    f.follow_el = BOLT;
                    f.follow_spend = R.chain_cost;
                    f.prio = std::max(prio, 22.0);
                    f.what = "jet+chain";
                    cands.push_back(f);
                }
                // shoved into water: lightning on it as soon as I can cast again
                if (js.pushed > 0 && FB.wet_at(R.jet_cooldown + R.bolt_delay, di) && has_cast(p, BOLT) &&
                    zaps[static_cast<size_t>(di)] == INF && cheb(p.x, p.y, js.x, js.y) <= R.range[BOLT]) {
                    k.follow = cast_act(BOLT, js.x, js.y);
                    k.follow_tick = T + R.jet_cooldown + (R.jet_cooldown % dt ? dt - R.jet_cooldown % dt : 0);
                    k.follow_el = BOLT;
                    k.follow_spend = g_cost[BOLT];
                    k.bx = js.x;
                    k.by = js.y;
                    k.prio = std::max(prio, 26.0);
                    k.what = "jet+bolt";
                    cands.push_back(k);
                }
            }
        }
        // a charged spear: at enemies (and past them along the line), at the water they stand in
        if (can_spear) {
            const int range = R.spear_range(p.charge), speed = R.spear_speed(p.charge), dmg = R.spear_damage(p.charge);
            for (const Player& q : e.players) {
                if (!c.enemy(q) || cheb(p.x, p.y, q.x, q.y) > range + 1) continue;
                std::vector<std::pair<int, int>> aims;
                if (cheb(p.x, p.y, q.x, q.y) <= range) {
                    aims.push_back({q.x, q.y});
                    aims.push_back(past(e, p.x, p.y, q.x, q.y, range));
                }
                if (e.is_water(q.x, q.y)) {
                    int n = 0;
                    for (int i : e.water_component(q.x, q.y)) {
                        int x = i % e.w, y = i / e.w;
                        if (cheb(p.x, p.y, x, y) <= range && n < 3) {
                            aims.push_back({x, y});
                            ++n;
                        }
                    }
                }
                for (auto a : aims) {
                    if (a.first == p.x && a.second == p.y) continue;
                    SpearPath sp = spear_path(e, c.me, p.x, p.y, a.first, a.second, speed);
                    if (sp.wall || sp.x < 0) continue;
                    if (sp.zap && team_in_component(e, p.team, sp.x, sp.y, -1)) continue;
                    bool dup = false;
                    for (const SageCand& k : cands)
                        if (k.what == std::string("spear") && k.x == a.first && k.y == a.second) dup = true;
                    if (dup) continue;
                    SageCand k;
                    k.act = spear_act(a.first, a.second);
                    k.el = BOLT;
                    k.x = a.first;
                    k.y = a.second;
                    k.prio = 20 + dmg * 0.3 + (sp.zap ? 8 : 0) + (sp.victim == focus ? 3 : 0);
                    k.what = "spear";
                    cands.push_back(k);
                }
            }
        }
        // ice: root an enemy where it stands or steps (alone, or with the fireball or spear that follows before it
        // thaws), turn a water ball in flight into an ice ball, freeze the water under me before lightning lands,
        // raise a shield across a flame, jet or spear line
        if (p.energy(ICE) >= 1) {
            for (const EnemyEstimate& es : est) {
                const Player& q = e.players[static_cast<size_t>(es.seat)];
                if ((R.root_safe_ticks > 0 ? q.root > 0 : q.root >= 2) || q.root_safe >= 2 + R.freeze_delay || q.stun >= 2 + R.freeze_delay) continue;
                auto pr = predict(e, c.mem, q, T + R.freeze_delay);
                const int dq = cheb(p.x, p.y, pr.first, pr.second);
                if (dq > R.range[ICE] || dq == 0) continue;
                const bool wet = e.is_water(pr.first, pr.second);
                if (!wet && !Engine::icy_ground(e.cell(pr.first, pr.second).t) && q.wet <= 0) continue;
                SageCand k;
                k.act = freeze_act(pr.first, pr.second, wet ? std::min(p.energy(ICE), 2) : 1);
                k.el = ICE;
                k.spend = wet ? std::min(p.energy(ICE), 2) : 1;
                k.x = pr.first;
                k.y = pr.second;
                k.prio = 15 + (q.seat == focus ? 3 : 0) - dq * 0.3;
                k.what = "freeze";
                cands.push_back(k);
                const int next = T + R.cast_cooldown;
                if (has_cast(p, FIRE) && dq >= 2 && R.cast_cooldown + dq < R.freeze_delay + R.root_ticks) {
                    SageCand f = k;
                    f.follow = cast_act(FIRE, pr.first, pr.second);
                    f.follow_tick = next;
                    f.follow_el = FIRE;
                    f.follow_spend = g_cost[FIRE];
                    f.prio = k.prio + 8;
                    f.what = "freeze+fireball";
                    cands.push_back(f);
                }
                // charging from the next decision, the charge reached when the cooldown ends
                const int sc = std::min(R.spear_max, std::max(0, R.cast_cooldown - dt));
                if (sc >= R.spear_min && bolt_en >= sc * R.spear_cost && dq >= 2 && dq <= R.spear_range(sc) &&
                    spear_path(e, c.me, p.x, p.y, pr.first, pr.second, R.spear_speed(sc)).victim == q.seat) {
                    SageCand f = k;
                    for (int t = T + dt; t < next; t += dt) f.more.push_back({t, charge_act()});
                    f.follow = spear_act(pr.first, pr.second);
                    f.follow_tick = next;
                    f.follow_el = BOLT;
                    f.follow_spend = sc * R.spear_cost;
                    f.prio = k.prio + 9;
                    f.what = "freeze+spear";
                    cands.push_back(f);
                }
            }
            for (const Shot& sh : e.shots) {
                if (sh.skill != SK_WATERBALL || sh.t1 < T + R.freeze_delay) continue;
                auto bp = e.ball_at(sh, T + R.freeze_delay);
                if (cheb(p.x, p.y, bp.first, bp.second) > R.range[ICE] || cheb(p.x, p.y, sh.x, sh.y) <= R.ice_ball_radius) continue;
                SageCand k;
                k.act = freeze_act(bp.first, bp.second, 1);
                k.el = ICE;
                k.spend = 1;
                k.x = sh.x;
                k.y = sh.y;
                k.prio = 22;
                k.what = "iceball";
                cands.push_back(k);
            }
            // anchored against a push into the lava: an enemy who can jet me (in line or a step from it) or gust me,
            // and magma (or a ring about to close) within two pushes of where I stand
            // (when the last rings close, only the last cell is worth holding: get there first, anchor there)
            if (T >= R.ring_start && p.root_safe <= 1 && (R.root_safe_ticks == 0 ? p.root <= R.cast_cooldown - 2 : p.root == 0) && (!endgame || e.layer_of(p.x, p.y) > last_layer)) {
                bool pusher = false;
                for (const Player& q : e.players) {
                    if (!c.enemy(q) || q.stun >= 2) continue;
                    const int d = cheb(p.x, p.y, q.x, q.y);
                    if (q.energy(WATER) >= R.jet_cost && d <= R.jet_range + 1 && (std::abs(q.x - p.x) <= 1 || std::abs(q.y - p.y) <= 1))
                        pusher = true;
                    if (q.energy(WIND) >= 2 && d <= R.gust_radius(std::min(R.gust_max, q.energy(WIND))) + 1) pusher = true;
                }
                // (a root invites a strike: not while an enemy holds one within reach)
                for (const Player& q : e.players)
                    if (c.enemy(q) && has_cast(q, BOLT) && q.cd <= 4 && cheb(p.x, p.y, q.x, q.y) <= R.range[BOLT] + 1) pusher = false;
                bool lava = false;
                for (int d = 0; d < 4 && !lava; ++d)
                    for (int k = 1; k <= 2 * R.jet_push; ++k) {
                        int nx = p.x + DX[d] * k, ny = p.y + DY[d] * k;
                        if (!e.inside(nx, ny)) break;
                        const int L = e.layer_of(nx, ny);
                        if (e.cell(nx, ny).t == MAGMA || (L <= last_layer && e.ring_tick(L) - T <= 12 && e.ring_tick(L) >= T)) {
                            lava = true;
                            break;
                        }
                        if (!e.passable(nx, ny)) break;
                    }
                if (pusher && lava) {
                    SageCand k;
                    k.act = freeze_act(p.x, p.y, 1);
                    k.el = ICE;
                    k.spend = 1;
                    k.bonus = 25;
                    k.prio = 30;
                    k.what = "anchor";
                    cands.push_back(k);
                }
            }
            if (e.is_water(p.x, p.y) && FB.zap_soon >= R.zap_damage / 2 && p.hp > 2 * R.freeze_damage) {
                SageCand k;
                k.act = freeze_act(p.x, p.y, std::min(p.energy(ICE), 3));
                k.el = ICE;
                k.spend = std::min(p.energy(ICE), 3);
                k.prio = 26;
                k.what = "freeze_me";
                cands.push_back(k);
            }
            if (p.energy(ICE) >= R.cost[ICE]) {
                bool lightning = false;
                for (const Player& q : e.players)
                    if (c.enemy(q) && q.energy(BOLT) >= g_cost[BOLT]) lightning = true;
                for (int d = 0; d < 4; ++d) {
                    if (e.shield_cells(p.x, p.y, d).empty()) continue;
                    double blocked_dmg = 0;
                    for (int j = 2; j <= std::max(R.jet_range, R.spear_range(R.spear_max)); ++j) {
                        int x = p.x + DX[d] * j, y = p.y + DY[d] * j;
                        if (e.stops_beam(x, y)) break;
                        int who = e.player_at(x, y);
                        if (who < 0) continue;
                        const Player& q = e.players[static_cast<size_t>(who)];
                        if (!c.enemy(q) || q.stun >= 2) break;
                        if (j <= R.flame_range + 1 && q.energy(FIRE) >= 2 * R.flame_cost) blocked_dmg += 6;
                        if (j <= R.jet_range && q.energy(WATER) >= R.jet_cost && !is_rooted(p)) {
                            int px = p.x, py = p.y;  // where its jet would push me
                            for (int st = 0; st < R.jet_push && e.passable(px - DX[d], py - DY[d]); ++st) {
                                px -= DX[d];
                                py -= DY[d];
                            }
                            if (e.cell(px, py).t == MAGMA) blocked_dmg += 20;
                            else if (FB.at(0, e.idx(px, py)) > 0) blocked_dmg += 8;
                            else if (lightning && e.is_water(px, py)) blocked_dmg += 8;
                        }
                        if (q.charging && j <= R.spear_range(std::min(R.spear_max, q.charge + 2)))
                            blocked_dmg += 0.5 * R.spear_damage(std::min(R.spear_max, q.charge + 2));
                        break;
                    }
                    // a spear being charged or flying at me from any angle: does the wall stand on its line?
                    const std::vector<int> wall = e.shield_cells(p.x, p.y, d);
                    for (const Player& q : e.players) {
                        if (!c.enemy(q) || !q.charging) continue;
                        const int c2 = std::min(R.spear_max, q.charge + dt);
                        if (cheb(p.x, p.y, q.x, q.y) > R.spear_range(c2)) continue;
                        Shot ln;
                        ln.x0 = q.x;
                        ln.y0 = q.y;
                        ln.x = p.x;
                        ln.y = p.y;
                        bool across = false;
                        for (int j = 1; j < ln.len() && !across; ++j) {
                            auto xy = ln.at(j);
                            for (int i : wall)
                                if (i == e.idx(xy.first, xy.second)) across = true;
                        }
                        if (across && !(q.x == p.x || q.y == p.y))  // (in line it was counted above)
                            blocked_dmg += (is_rooted(p) ? 0.7 : 0.35) * R.spear_damage(c2);
                        else if (across && is_rooted(p))
                            blocked_dmg += 0.2 * R.spear_damage(c2);
                    }
                    // incoming flying balls (fireball, waterball, iceball) whose remaining path crosses the shield wall
                    if (R.shield_blocks_balls) {
                        for (const Shot& sh : e.shots) {
                            if (sh.skill != SK_FIREBALL && sh.skill != SK_WATERBALL && sh.skill != SK_ICEBALL) continue;
                            if (sh.owner >= 0 && e.players[static_cast<size_t>(sh.owner)].team == p.team) continue;
                            if (sh.t1 < T) continue;
                            const int n = sh.len();
                            if (n <= 0) continue;
                            const int spd = std::max(1, R.speed[sh.el]);
                            const int k0 = std::max(1, (T - sh.t0) * spd);
                            bool across = false;
                            for (int k = k0; k <= n && !across; ++k) {
                                auto xy = sh.at(k);
                                for (int i : wall)
                                    if (i == e.idx(xy.first, xy.second)) across = true;
                            }
                            if (!across) continue;
                            const int dland = cheb(p.x, p.y, sh.x, sh.y);
                            if (sh.skill == SK_FIREBALL && fire_reaches(R, p.x, p.y, sh.x, sh.y))
                                blocked_dmg += (dland == 0 ? R.fire_hit_damage + (is_rooted(p) ? R.shatter_damage : 0) + 10 : 8);
                            else if (sh.skill == SK_ICEBALL && dland <= R.ice_ball_radius)
                                blocked_dmg += (dland == 0 ? R.ice_ball_damage + (is_rooted(p) ? R.shatter_damage : 0) : 10);
                            else if (sh.skill == SK_WATERBALL && dland <= R.water_radius)
                                blocked_dmg += (dland == 0 ? R.water_hit_damage + (is_rooted(p) ? R.shatter_damage : 0) : dland <= R.water_push_radius ? R.water_splash_damage : 0) + (lightning ? 14 : 6);
                        }
                    }
                    for (const Tornado& et : e.tornadoes) {  // an enemy tornado on that side stops at the wall
                        const Player& o = e.players[static_cast<size_t>(et.owner)];
                        if (!o.alive || o.team == p.team || cheb(et.x, et.y, p.x, p.y) > 4) continue;
                        const bool coming = et.heading >= 0 ? manhattan(et.x + DX[et.heading], et.y + DY[et.heading], p.x, p.y) <
                                                                  manhattan(et.x, et.y, p.x, p.y)
                                                            : cheb(et.x, et.y, p.x, p.y) <= 3;
                        if (!coming) continue;
                        const int ddx = et.x - p.x, ddy = et.y - p.y;
                        const bool side_ok = d == 0 ? -ddy >= std::abs(ddx) : d == 2 ? ddy >= std::abs(ddx) : d == 1 ? ddx >= std::abs(ddy) : -ddx >= std::abs(ddy);
                        if (side_ok) blocked_dmg += 4 * (et.kind == TK_FIRE ? R.tornado_fire_damage : et.kind == TK_STORM ? R.storm_damage : R.tornado_damage);
                    }
                    if (blocked_dmg < 5) continue;
                    SageCand k;
                    k.walls = e.shield_cells(p.x, p.y, d);
                    k.act = dir_act(SK_SHIELD, d);
                    k.el = ICE;
                    k.spend = R.cost[ICE];
                    k.bonus = blocked_dmg;
                    k.prio = 10 + blocked_dmg;
                    k.what = "shield";
                    cands.push_back(k);
                }
            }
        }
        // wind: gusts (at enemies in the lanes, or at a ball or spear about to hit me), a tornado (on an enemy, or on
        // fire or water next to one, which it takes up), steering my tornado
        if (p.energy(WIND) >= 1) {
            // (an enemy's tornado in the air is pushed off and loses time: the forecast's threats see that; so does the
            // smallest gust dry me when lightning or ice is about)
            const bool dry_off = wet_hazard && p.wet > R.cast_cooldown && !FB.wet_at(0, e.idx(p.x, p.y));
            for (int P : {1, 2, 3, 4, R.gust_max}) {
                if (g_gust_policy == 0 || P > p.energy(WIND) || (P == 1 && !dry_off)) continue;
                const int r = R.gust_radius(P);
                int close = 0, storms = 0;
                for (const Player& q : e.players)
                    if (c.enemy(q) && cheb(p.x, p.y, q.x, q.y) <= r) ++close;
                for (const Tornado& et : e.tornadoes)
                    if (P >= 3 && e.players[static_cast<size_t>(et.owner)].team != p.team && cheb(p.x, p.y, et.x, et.y) <= r) ++storms;
                const auto cancel = gust_cancel(c, P);  // shots are in the forecast; blocked jets and flames are not
                if (close == 0 && storms == 0 && P != 1 && cancel.first < (g_gust_policy == 2 ? 1 : 4) && cancel.second < (g_gust_policy == 2 ? 3 : 5)) continue;
                SageCand k;
                k.act = gust_act(P);
                k.el = WIND;
                k.spend = P;
                k.bonus = cancel.second * (g_gust_policy == 2 ? 2 : 1) + (g_gust_policy == 2 ? std::max(0.0, cancel.first) : 0.0);
                k.prio = 12 + 3 * close + 10 * storms + std::max(0.0, cancel.first) + cancel.second;
                k.what = "gust";
                cands.push_back(k);
            }
            const Tornado* tw = my_tornado(e, c.me);
            if (false) {
            } else if (!tw && p.energy(WIND) >= R.cost[WIND] + 2 * R.steer_cost) {
                // a chase from afar: raised near me on the way to the nearest enemy, then steered after it (it walks a
                // cell every move_ticks, faster than a walker, for its whole life)
                int best = -1, bd = INF;
                for (const Player& q : e.players)
                    if (c.enemy(q) && manhattan(q.x, q.y, p.x, p.y) < bd) {
                        bd = manhattan(q.x, q.y, p.x, p.y);
                        best = q.seat;
                    }
                const int reach_cells = R.tornado_ticks / R.tornado_move;
                if (best >= 0 && bd <= reach_cells / 2) {
                    const Player& q = e.players[static_cast<size_t>(best)];
                    int sx = -1, sy = -1, sd = INF;
                    for (int y = std::max(0, p.y - R.range[WIND]); y <= std::min(e.h - 1, p.y + R.range[WIND]); ++y)
                        for (int x = std::max(0, p.x - R.range[WIND]); x <= std::min(e.w - 1, p.x + R.range[WIND]); ++x) {
                            if (!e.passable(x, y) || cheb(x, y, p.x, p.y) < R.tornado_radius + 2) continue;
                            const int dd = manhattan(x, y, q.x, q.y);
                            if (dd < sd) sd = dd, sx = x, sy = y;
                        }
                    if (sx >= 0) {
                        SageCand k;
                        k.act = tornado_cast(sx, sy);
                        k.el = WIND;
                        k.spend = R.cost[WIND];
                        k.x = sx;
                        k.y = sy;
                        const int dmg = e.burning(e.cell(sx, sy)) ? R.tornado_fire_damage : R.tornado_damage;
                        k.bonus = std::min<double>(q.hp, 8.0 * dmg) * std::max(0.0, 1.0 - 2.0 * sd / reach_cells) * tornado_keeps(e, q);
                        k.prio = 18;
                        k.what = "tornado_chase";
                        cands.push_back(k);
                    }
                }
            }
            if (!tw && p.energy(WIND) >= R.cost[WIND]) {
                for (const EnemyEstimate& es : est) {
                    const Player& q = e.players[static_cast<size_t>(es.seat)];
                    auto pr = predict(e, c.mem, q, T);
                    std::vector<std::pair<int, int>> spots{{pr.first, pr.second}};
                    int fx = -1, fy = -1, wx = -1, wy = -1, fd = INF, wd = INF;
                    for (int y = std::max(0, q.y - 2); y <= std::min(e.h - 1, q.y + 2); ++y)
                        for (int x = std::max(0, q.x - 2); x <= std::min(e.w - 1, q.x + 2); ++x) {
                            if (!e.passable(x, y) || cheb(p.x, p.y, x, y) > R.range[WIND]) continue;
                            int dd = manhattan(x, y, q.x, q.y);
                            if (e.burning(e.cell(x, y)) && dd < fd) fd = dd, fx = x, fy = y;
                            if (e.is_water(x, y) && dd < wd) wd = dd, wx = x, wy = y;
                        }
                    if (fx >= 0) spots.push_back({fx, fy});
                    if (wx >= 0 && has_cast(p, BOLT)) spots.push_back({wx, wy});
                    for (auto sp : spots) {
                        if (!e.inside(sp.first, sp.second) || !e.passable(sp.first, sp.second) ||
                            cheb(p.x, p.y, sp.first, sp.second) > R.range[WIND] || manhattan(p.x, p.y, sp.first, sp.second) < 2)
                            continue;
                        SageCand k;
                        k.act = tornado_cast(sp.first, sp.second);
                        k.el = WIND;
                        k.spend = R.cost[WIND];
                        k.x = sp.first;
                        k.y = sp.second;
                        k.prio = 14 + (e.burning(e.cell(sp.first, sp.second)) ? 4 : 0) + (q.seat == focus ? 2 : 0);
                        // steered after it, a tornado outruns a walker: count a few more hits than the forecast sees
                        if (p.energy(WIND) >= R.cost[WIND] + 2 * R.steer_cost)
                            k.bonus = std::min<double>(q.hp, 8.0 * (e.burning(e.cell(sp.first, sp.second)) ? R.tornado_fire_damage : R.tornado_damage)) *
                                      tornado_keeps(e, q);
                        k.what = "tornado";
                        cands.push_back(k);
                    }
                }
            }
        }
        // strike a friendly tornado (within 3x3 when storm_radius >= 1) to upgrade it to a storm tornado
        if (has_cast(p, BOLT))
            for (const Tornado& mt : e.tornadoes) {
                if (e.players[static_cast<size_t>(mt.owner)].team != p.team) continue;
                if (mt.kind == TK_STORM || mt.end <= T + R.bolt_delay + 10) continue;
                if (R.storm_radius == 0 && mt.heading >= 0) continue;
                auto [px, py] = predict_tornado_at(e, mt, T + R.bolt_delay);
                int foes = 0;
                for (const Player& o : e.players)
                    if (c.enemy(o) && cheb(o.x, o.y, px, py) <= R.tornado_radius + 3) ++foes;
                if (foes == 0) continue;
                int bx = -1, by = -1;
                double bsc = -1e9;
                for (int dy = -R.storm_radius; dy <= R.storm_radius; ++dy)
                    for (int dx = -R.storm_radius; dx <= R.storm_radius; ++dx) {
                        int cx = px + dx, cy = py + dy;
                        if (!e.inside(cx, cy) || cheb(p.x, p.y, cx, cy) > R.range[BOLT]) continue;
                        double sc = -0.2 * (std::abs(dx) + std::abs(dy));
                        for (const Player& o : e.players) {
                            if (!c.enemy(o)) continue;
                            auto op = predict(e, c.mem, o, T + R.bolt_delay);
                            if (op.first == cx && op.second == cy) sc += 12.0;
                            else if (o.x == cx && o.y == cy) sc += 6.0;
                        }
                        if (sc > bsc) { bsc = sc; bx = cx; by = cy; }
                    }
                if (bx >= 0) {
                    SageCand k;
                    k.act = cast_act(BOLT, bx, by);
                    k.el = BOLT;
                    k.spend = g_cost[BOLT];
                    k.x = bx;
                    k.y = by;
                    k.bx = bx;
                    k.by = by;
                    k.bolt_now = true;
                    k.bonus = 10.0 + 4.0 * foes;
                    k.prio = 22 + 4 * foes;
                    k.what = "storm_strike";
                    cands.push_back(k);
                }
            }
        // chain lightning at an enemy in reach (instant; the water under anyone it strikes takes it all)
        if (p.energy(BOLT) >= R.chain_cost)
            for (const EnemyEstimate& es : est) {
                const Player& q = e.players[static_cast<size_t>(es.seat)];
                if (cheb(p.x, p.y, q.x, q.y) > R.chain_range) continue;
                int near_q = 0;
                for (const Player& o : e.players)
                    if (c.enemy(o) && o.seat != q.seat && cheb(o.x, o.y, q.x, q.y) <= R.chain_jump) ++near_q;
                SageCand k;
                k.act = chain_act(q.seat);
                k.el = BOLT;
                k.spend = R.chain_cost;
                k.x = q.x;
                k.y = q.y;
                k.prio = 14 + (e.is_water(q.x, q.y) ? 12 : q.wet > 0 && R.zap_stun && !paralysis_ready(R, q) ? 10 : 0) + 4 * near_q;
                k.what = "chain";
                cands.push_back(k);
            }
        // rain on an enemy (a 3x3 of water that conducts), with the lightning that follows when the cooldown ends
        if (p.energy(WATER) >= R.rain_cost && (p.energy(BOLT) >= R.chain_cost || has_cast(p, BOLT) || partner(c, ZAP)))
            for (const EnemyEstimate& es : est) {
                const Player& q = e.players[static_cast<size_t>(es.seat)];
                if (e.is_water(q.x, q.y)) continue;
                auto pr = predict(e, c.mem, q, T);
                if (cheb(p.x, p.y, pr.first, pr.second) > R.rain_range || cheb(p.x, p.y, pr.first, pr.second) <= R.rain_radius + 1)
                    continue;
                SageCand k;
                k.act = rain_act(pr.first, pr.second);
                k.el = WATER;
                k.spend = R.rain_cost;
                k.x = pr.first;
                k.y = pr.second;
                if (p.energy(BOLT) >= R.chain_cost || has_cast(p, BOLT)) {
                    k.follow_tick = T + R.cast_cooldown;
                    k.follow_el = BOLT;
                    if (p.energy(BOLT) >= R.chain_cost) {
                        k.follow = chain_act(q.seat);
                        k.follow_spend = R.chain_cost;
                    } else {
                        k.follow = cast_act(BOLT, pr.first, pr.second);
                        k.follow_spend = g_cost[BOLT];
                    }
                }
                k.prio = 16 + (q.seat == focus ? 2 : 0);
                k.what = "rain";
                cands.push_back(k);
            }
        // a tower weak enough for one blow falls away from me: enemies on (or next to) its line
        for (int i = 0; i < static_cast<int>(e.cells.size()); ++i) {
            const Cell& tc = e.cells[static_cast<size_t>(i)];
            const int tx = i % e.w, ty = i / e.w;
            if (tc.t != TOWER || (tx == p.x && ty == p.y)) continue;
            const int d = Engine::face_towards(p.x, p.y, tx, ty);
            int foes = 0;
            for (int j = 1; j <= R.tower_fall; ++j) {
                int x = tx + DX[d] * j, y = ty + DY[d] * j;
                if (e.stops_beam(x, y)) break;
                for (const Player& q : e.players)
                    if (q.alive && cheb(q.x, q.y, x, y) <= 1) foes += c.enemy(q) ? 1 : (q.team == p.team ? -5 : 0);
            }
            if (foes <= 0) continue;
            const int dt_ = cheb(p.x, p.y, tx, ty);
            int el = -1;
            if (has_cast(p, FIRE) && tc.hp <= R.fire_hit_damage && dt_ <= R.range[FIRE]) el = FIRE;
            else if (has_cast(p, BOLT) && tc.hp <= R.strike_damage && dt_ <= R.range[BOLT]) el = BOLT;
            else if (has_cast(p, WATER) && R.water_hit_damage > 0 && tc.hp <= R.water_hit_damage && dt_ <= R.range[WATER]) el = WATER;
            if (el < 0) continue;
            SageCand k;
            k.act = cast_act(el, tx, ty);
            k.el = el;
            k.spend = g_cost[el];
            k.x = tx;
            k.y = ty;
            k.prio = 22 + 4 * foes;
            k.what = "tower";
            cands.push_back(k);
        }
        // an enemy's fire tornado close by: a water ball on it puts its fire out (it spins on as a water tornado)
        if (has_cast(p, WATER))
            for (const Tornado& tw : e.tornadoes) {
                if (tw.kind != TK_FIRE || e.players[static_cast<size_t>(tw.owner)].team == p.team) continue;
                const int d = cheb(p.x, p.y, tw.x, tw.y);
                if (d > 5 || d > R.range[WATER]) continue;
                SageCand k;
                k.act = cast_act(WATER, tw.x, tw.y);
                k.el = WATER;
                k.spend = g_cost[WATER];
                k.prio = 32 - d;
                k.what = "douse_tornado";
                cands.push_back(k);
            }
        // on fire: a water ball or rain on my own cell puts it out
        if (p.burning > dt) {
            if (has_cast(p, WATER)) {
                SageCand k;
                k.act = cast_act(WATER, p.x, p.y);
                k.el = WATER;
                k.spend = g_cost[WATER];
                k.prio = 40;
                k.what = "douse";
                cands.push_back(k);
            } else if (p.energy(WATER) >= R.rain_cost) {
                SageCand k;
                k.act = rain_act(p.x, p.y);
                k.el = WATER;
                k.spend = R.rain_cost;
                k.prio = 38;
                k.what = "douse_rain";
                cands.push_back(k);
            }
        }
        // put out fire around me when there is no clean way out
        const PlanResult free = plan_for(c, FB, p, 0, -1, nullptr, &blocked);
        if (has_cast(p, WATER) && free.dmg >= 9) {
            push_ball(WATER, p.x, p.y, 12);
            for (int d = 0; d < 4; ++d) push_ball(WATER, p.x + DX[d], p.y + DY[d], 6);
        }
        // an enemy into a pit: the two best shots. One at a walker's next cell is priced here, the forecast has nobody
        // walk; the others it plays (the same cast may be a candidate already)
        for (size_t n = 0; n < shots.size() && n < 3; ++n) {
            const PitShot& s = shots[n];
            if (s.steer) continue;
            bool dup = false;
            for (SageCand& k : cands)
                if (k.el == s.el && k.spend == s.spend && k.follow.is_null() && ej::dump(k.act) == ej::dump(s.act)) {
                    dup = true;
                    k.prio = std::max(k.prio, 40.0 + 0.2 * s.value);
                    if (!s.now) k.bonus += s.value;
                }
            if (dup) continue;
            SageCand k;
            k.act = s.act;
            k.el = s.el;
            k.spend = s.spend;
            k.bonus = s.now ? 0.0 : s.value;
            k.prio = 40.0 + 0.2 * s.value;
            k.what = "pit";
            cands.push_back(k);
        }
        if (c.team.focus >= 0)
            for (auto& k : cands) {
                double bonus = combo_bonus(c, k.act, FB);
                k.prio += 0.6 * bonus;
                k.bonus += 0.35 * bonus;
            }
        std::stable_sort(cands.begin(), cands.end(), [](const SageCand& a2, const SageCand& b2) { return a2.prio > b2.prio; });

        // Search in priority order with fixed candidate and work limits.
        // Timing is diagnostic only. The match runner enforces the CPU limit.
        Forecast FA;
        const size_t max_cands = est.size() >= 3 ? 10 : est.size() == 2 ? 13 : 16;
        constexpr long long work_budget = 2000;
        size_t evaluated = 0;
        for (const SageCand& k : cands) {
            if (evaluated >= max_cands || g_work >= work_budget) break;
            ++evaluated;
            std::vector<ScriptStep> script{{T, k.act}};
            int reveal = 0;
            for (const ScriptStep& st : k.more) script.push_back(st);
            if (!k.follow.is_null() && k.follow_tick > T) {
                script.push_back({k.follow_tick, k.follow});
                reveal = k.follow_tick + dt;
            }
            run_forecast(e, c.sim, FA, H, c.me, script, true);
            if (!FA.rejected.empty()) {
                DBG("  cand " << k.what << " " << ej::dump(k.act) << " rejected: " << FA.rejected);
                continue;
            }
            add_threat(e, FA, c.me, true, true);
            std::vector<uint8_t> wallmask;
            if (!k.walls.empty()) {
                wallmask.assign(e.cells.size(), 0);
                for (int i : k.walls) wallmask[static_cast<size_t>(i)] = 1;
            }
            const std::vector<uint8_t>* wm = k.walls.empty() ? nullptr : &wallmask;
            const Player& after_me = k.act.find("move") && static_cast<size_t>(c.me) < FA.after.size() ? FA.after[static_cast<size_t>(c.me)] : p;
            PlanResult mine = plan_for(c, FA, after_me, T + dt, -1, &term, &blocked, 1000, true, wm);
            if (mine.cost >= INF) continue;
            // whose dodging record counts: lightning has a warning circle, a spear flies like a fireball
            const int wel = k.bx >= 0 ? BOLT : std::string(k.what) == "spear" ? FIRE : k.el;
            double gain = 0, kills = 0;
            for (const EnemyEstimate& es : est) {
                const Player& q = e.players[static_cast<size_t>(es.seat)];
                // only enemies the cast can touch
                const bool aimed = k.x >= 0;
                if (aimed && k.el != BOLT && cheb(q.x, q.y, k.x, k.y) > 4 && (k.bx < 0 || cheb(q.x, q.y, k.bx, k.by) > 4)) continue;
                if (!aimed && k.bx < 0 && cheb(q.x, q.y, p.x, p.y) > R.jet_range + 1) continue;
                auto rh = enemy_damage(c, FA, q, reveal);
                const double w = std::min(0.9, std::max(0.1, c.mem.dodge(q.seat, wel)));
                DBG("    vs " << q.seat << " r " << rh.first << " h " << rh.second << " w " << w);
                const double hp = q.hp;
                double before = w * std::min(es.r, hp) + (1 - w) * std::min(es.h, hp);
                double after = w * std::min(rh.first, hp) + (1 - w) * std::min(rh.second, hp);
                if (after <= before) continue;
                double wq = q.seat == focus ? (c.team.focus >= 0 ? 1.32 : 1.15) : 1.0;
                if (FA.fell[static_cast<size_t>(q.seat)] == 0) wq *= stay_chance(c, q);  // it may step off the line first
                gain += (after - before) * wq;
                double pk = (rh.first >= hp && es.r < hp ? w : 0.0) + (rh.second >= hp && es.h < hp ? 1 - w : 0.0);
                kills += (enemies_left <= 1 ? 60 : 30) * pk;
            }
            double mates = 0;  // extra damage to teammates, assuming they might not dodge
            for (const Player& m : e.players) {
                if (!c.mate(m)) continue;
                auto rh = enemy_damage(c, FA, m, 0);
                const auto& b0 = base_mate[static_cast<size_t>(m.seat)];
                mates += std::max(std::max(0.0, rh.first - b0.first), 0.6 * std::max(0.0, rh.second - b0.second));
            }
            int last_mate = -1, ra = 0, rb = 0;
            for (auto [step, i, seat] : paths) {
                if (seat != last_mate) {
                    last_mate = seat;
                    ra = rb = paralysis_ready(R, e.players[seat]);
                }
                if (step >= FA.H) continue;
                mates += 0.7 * std::max(0, FA.at(step, i) - FB.at(step, i));
                const int sa = FA.control(step * FA.N + i, step, ra);
                const int sb = FB.control(step * FB.N + i, step, rb);
                if (sa && !sb) mates += 4;
            }
            double cost = k.el >= 0 && k.spend > 0 ? energy_cost(k.el, p.energy(k.el), k.spend) : 0.0;
            for (const Player& q : e.players) {
                const size_t qs = static_cast<size_t>(q.seat);
                if (c.enemy(q) && q.burning > 0 && FA.burn_stop[qs] < FB.burn_stop[qs])
                    cost += 0.8 * R.burning_dpt * (FB.burn_stop[qs] - FA.burn_stop[qs]);
            }
            if (wet_hazard && FA.wet_from[static_cast<size_t>(c.me)] >= 0 && FB.wet_from[static_cast<size_t>(c.me)] < 0) cost += 8;
            if (k.el == WATER && k.x >= 0) {  // a splash leaves a swamp for 25 seconds: not next to me
                int near_me = 0;
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx)
                        if (cheb(k.x + dx, k.y + dy, p.x, p.y) <= 2) ++near_me;
                cost += 1.5 * near_me;
            }
            if (k.follow_el >= 0) cost += energy_cost(k.follow_el, p.energy(k.follow_el) - (k.follow_el == k.el ? k.spend : 0), k.follow_spend) * 0.5;
            // and it does not rely on stepping out of its own zap at the last moment
            if (k.bx >= 0) {
                const int bx = k.bx, by = k.by;
                const int ks = std::min(FA.H - 1, (k.bolt_now ? 0 : std::max(0, k.follow_tick - T)) + R.bolt_delay);
                {  // the water the bolt will zap (or the cell it strikes, which a splash can still turn into water)
                    std::vector<char> in(e.cells.size(), 0);
                    std::vector<int> st{e.idx(bx, by)};
                    in[static_cast<size_t>(st[0])] = 1;
                    const bool wet_target = FA.wet_at(ks, st[0]);
                    if (!wet_target) st.clear();
                    while (!st.empty()) {
                        int i = st.back();
                        st.pop_back();
                        for (int d = 0; d < 4; ++d) {
                            int nx = i % e.w + DX[d], ny = i / e.w + DY[d];
                            if (!e.inside(nx, ny)) continue;
                            int n = e.idx(nx, ny);
                            if (in[static_cast<size_t>(n)] || !FA.wet_at(ks, n)) continue;
                            in[static_cast<size_t>(n)] = 1;
                            st.push_back(n);
                        }
                    }
                    for (const Player& m : e.players) {
                        if (!m.alive || m.team != p.team) continue;
                        bool inside = in[static_cast<size_t>(e.idx(m.x, m.y))] != 0, close = false, splashable = false;
                        for (int dy = -2; dy <= 2; ++dy)
                            for (int dx = -2; dx <= 2; ++dx) {
                                int nx = m.x + dx, ny = m.y + dy;
                                if (!e.inside(nx, ny) || !in[static_cast<size_t>(e.idx(nx, ny))]) continue;
                                if (std::abs(dx) + std::abs(dy) == 1) close = true;
                                splashable = true;  // a splash on m would join m to that water
                            }
                        bool splasher = false;  // an enemy who could throw that splash before the strike
                        for (const Player& q : e.players)
                            if (c.enemy(q) && nc(q, WATER) > 0 && q.cd <= R.bolt_delay - 1 &&
                                cheb(q.x, q.y, m.x, m.y) <= R.range[WATER])
                                splasher = true;
                        const bool mine_seat = m.seat == c.me;
                        if (!wet_target) close = close && splasher;  // a dry strike only spreads if splashed
                        double risk = inside ? 1.0 : close ? (mine_seat ? 0.4 : 0.8) : splashable && splasher ? (mine_seat ? 0.4 : 0.6) : 0.0;
                        // never zap a teammate on a gamble; never gamble my own life on stepping out in time
                        double stake = mine_seat ? (m.hp <= R.zap_damage ? 100 : 45) : 100;
                        cost += risk * stake;
                    }
                }
            }
            double sc = -mine.cost + gain + kills - 3.0 * mates - cost + k.bonus;
            DBG("  cand " << k.what << " " << ej::dump(k.act) << (k.follow.is_null() ? "" : " +follow") << " me "
                          << mine.cost << " gain " << gain << " kills " << kills << " cost " << cost << " -> " << sc);
            {
                double d = plan_for(c, FA, after_me, T + dt, -1, nullptr, &blocked, 1000, false, wm).dmg;
                double pen = 0.5 * std::max(0.0, d - free_safe);
                if (d >= p.hp) pen += 120.0;
                else if (d >= p.hp - 12) pen += 25.0;
                sc -= pen;
            }
            add(k.act, sc, k.what);
        }
        DBG("  evaluated " << evaluated << " of " << cands.size() << " casts in " << c.ms() << " ms");
    }

    // never step off the last cell the ring leaves
    if (endgame && e.layer_of(p.x, p.y) > last_layer && T >= e.ring_tick(last_layer - 1))
        options.erase(std::remove_if(options.begin(), options.end(), [](const Option& o) { return o.act.find("move") != nullptr; }),
                      options.end());
    if (options.empty()) return hold_act();
    size_t bi = 0;
    for (size_t i = 1; i < options.size(); ++i)
        if (options[i].score > options[bi].score) bi = i;
    if (g_debug)
        for (const Option& o : options) DBG("  option " << o.what << " " << ej::dump(o.act) << " " << o.score);
    if (!p.charging && options[bi].act.find("charge")) c.mem.charge_tick = T;
    return options[bi].act;
}

}  // namespace

// The style when no --style is given (a build with -DSPARRING_STYLE=\"sage\" runs as a plain program, for A/B tests
// with arena.event lab, which passes a program file no arguments).
#ifndef SPARRING_STYLE
#define SPARRING_STYLE "starter"
#endif

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::string style = SPARRING_STYLE;
    bool profile = false;  // --profile: print decision times on stderr at the end (for tuning)
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--style" && i + 1 < argc) style = argv[i + 1];
        if (std::string(argv[i]) == "--profile") profile = true;
    }
    // A build with -DSPARRING_PROFILE_FILE=\"<file>\" also appends the profile line to that file (the match runner
    // keeps no seat stderr and passes no environment).
    // A build with -DSPARRING_DEBUG_FILE=\"<file>\" explains every decision into that file.
    bool debug_all = false;
#ifdef SPARRING_DEBUG_FILE
    static std::ofstream debug_out(SPARRING_DEBUG_FILE, std::ios::app);
    std::cerr.rdbuf(debug_out.rdbuf());
    debug_all = true;
    g_debug = true;
#endif
#ifdef SPARRING_PROFILE_FILE
    const char* profile_file = SPARRING_PROFILE_FILE;
    profile = true;
#else
    const char* profile_file = nullptr;
#endif
    std::vector<double> times;
    if (style != "starter" && style != "pyro" && style != "storm" && style != "sage") {
        std::cerr << "sparring: unknown style " << style << ", using starter\n";
        style = "starter";
    }

    Rules rules;
    uint64_t seed = 0;
    int seat = 0;
    Memory mem;
    Engine base, sim;
    Planner pl;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line == "\r") continue;
        Value msg;
        try {
            msg = ej::parse(line);
        } catch (const std::exception& ex) {
            std::cerr << "sparring: bad line: " << ex.what() << '\n';
            continue;
        }
        std::string t = msg.get_string("t");
        if (t == "init") {
            if (const Value* rv = msg.find("rules")) {
                rules = Rules::from_json(*rv);
                set_rule_units(rules);
            }
            seed = static_cast<uint64_t>(msg.get_int("seed", 0));
            seat = static_cast<int>(msg.get_int("seat", 0));
            mem.next_callout = 0;
            uint64_t salt = 0;
            for (char ch : style) salt = salt * 131 + static_cast<unsigned char>(ch);
            mem.rng.s = splitmix64(seed * 0x9E3779B97F4A7C15ull ^ splitmix64(static_cast<uint64_t>(seat) + 17) ^ salt);
            base.R = rules;
            sim.R = rules;
            Value r = ej::obj();
            ej::set(r, "t", ej::str("ready"));
            ej::set(r, "proto", ej::str("aae-step-1"));
            std::cout << ej::dump(r) << '\n' << std::flush;
        } else if (t == "obs") {
            const auto started = Clock::now();
            Value act = ej::obj();
            const Value* obs = msg.find("obs");
            if (obs && obs->is_object()) {
                try {
                    base.load_observation(*obs, seed);
                    g_pits.find(base);
                    int me = static_cast<int>(obs->get_int("you", seat));
                    update_tracks(mem, base);
                    if (mem.noise.size() != base.cells.size()) {
                        mem.noise.assign(base.cells.size(), 0);
                        for (int& v : mem.noise) v = mem.rng.below(3);
                        mem.reach = mem.rng.below(3) - 1;
                    }
                    if (me >= 0 && me < static_cast<int>(base.players.size()) && base.players[static_cast<size_t>(me)].alive) {
                        Ctx c{base, me, mem, sim, pl, started};
                        DBG("== " << style << " seat " << me << " tick " << base.tick);
                        plan_team(c, style);
                        if (style == "pyro") act = act_pyro(c);
                        else if (style == "storm") act = act_storm(c);
                        else if (style == "sage") act = act_sage(c);
                        else act = act_starter(c);
                        // rooted: a pure move would only break a draw or a charge
                        if (is_rooted(base.players[static_cast<size_t>(me)]) && act.find("move") && !act.find("cast")) act = hold_act();
                        act = guard(c, act);
                        if (style == "starter") announce_cast(c, act);
                        else announce_team(c, act);
                        if (profile) times.push_back(c.ms());
                    }
                } catch (const std::exception& ex) {
                    std::cerr << "sparring: decision failed: " << ex.what() << '\n';
                    act = ej::obj();
                }
            }
            Value r = ej::obj();
            ej::set(r, "t", ej::str("act"));
            ej::set(r, "proto", ej::str("aae-step-1"));
            ej::set(r, "turn", ej::num(msg.get_int("turn", 0)));
            ej::set(r, "act", act);
            std::cout << ej::dump(r) << '\n' << std::flush;
        } else if (t == "debug") {
            g_debug = true;
            continue;
        } else if (t == "end") {
            break;
        }
        g_debug = debug_all;
    }
    if (profile && !times.empty()) {
        const double first = times.front();  // the first decision has its own, larger budget
        if (times.size() > 1) times.erase(times.begin());
        double sum = 0;
        for (double t : times) sum += t;
        std::sort(times.begin(), times.end());
        auto at = [&](double q) { return times[std::min(times.size() - 1, static_cast<size_t>(q * times.size()))]; };
        std::ostringstream line;
        line << "profile " << style << ": " << times.size() << " decisions, mean " << sum / times.size() << " ms, median "
             << at(0.5) << ", p90 " << at(0.9) << ", p99 " << at(0.99) << ", max " << times.back() << ", dropped "
             << mem.rejects << ", first " << first << '\n';
        std::cerr << line.str();
        if (profile_file && *profile_file) {
            std::ofstream f(profile_file, std::ios::app);
            f << line.str();
        }
    }
    return 0;
}
