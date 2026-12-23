// 元素连锁乱斗
// 每次从观测构造 Brain。跨决策只保存真实对局中的位置、意图和移动习惯。
// 推演中的动作全部交给 Engine 执行。手算的部分用于选点、预估远期威胁和分配搜索时间。
#include "player.hpp"
#include <cmath>
#include <ctime>
#include <queue>
#include <numeric>

using namespace elem;
using namespace std;

namespace {

constexpr double INF = 1e6;
constexpr int MOVE = SKILL_COUNT, DRAW = MOVE+1, CHARGE = MOVE+2, IDLE = MOVE+3;
struct Action {
    int k = IDLE, a = 0, b = 0, n = 0;
    Value json() const {
        switch (k) {
            case MOVE: return player::move(a);
            case DRAW: return player::draw(a);
            case CHARGE: return player::charge();
            case IDLE: return player::idle();
            case SK_GUST: return player::gust(a);
            case SK_FREEZE: return player::freeze(a, b, n);
            case SK_CHAIN: return player::chain(a);
            case SK_FLAME: case SK_SHIELD: case SK_STEER: case SK_JET: return player::cast_dir(k, a);
            default: return player::cast_at(k, a, b);
        }
    }

    bool operator==(const Action& r) const { return k == r.k && a == r.a && b == r.b && n == r.n; }
};

struct Pattern {
    int lastStep = -100, direction = -1, straight = 0;
    int decisions = 0, moved = 0, stayed = 0, confronted = 0;
    int rain = 0;
    double mobility() const { return (moved+4.)/(decisions+7.); }
    double dodgeBias() const { return (stayed-.28*confronted)/(5.+confronted); }
};

struct Memory {
    int dest = -1, el = -1, last = -1, lastChange = -1000, stalled = 0;
    vector<int> visited;
    vector<Player> prev;
    vector<Pattern> habits;
    vector<Shot> flying;
    int lastTick = -10;
};
Memory mem;

inline int walk(const Player& p) { return max(p.root, p.move_cd); }
inline int dxs(int x) { return (x>0)-(x<0); }
inline int dist(const Player& p, const Player& q) { return cheb(p.x, p.y, q.x, q.y); }
inline int dist(const Player& p, int x, int y) { return cheb(p.x, p.y, x, y); }
inline int man(int x, int y, int u, int v) { return abs(x-u)+abs(y-v); }
inline bool dryFlame(const Engine& e, int x, int y) {
    auto &c = e.cell(x, y);
    return !e.is_water(c) && c.ice == 0 && c.t != MAGMA;
}
inline int ray(const Engine& e, int x, int y, int tx, int ty, int range, bool people = false) {
    if ((x != tx && y != ty) || (x == tx && y == ty) || cheb(x, y, tx, ty)>range) return -1;
    int d = tx>x ? 1 : tx<x ? 3 : ty>y ? 2 : 0;
    while (x != tx || y != ty) {
        x += DX[d]; y += DY[d];
        if (e.stops_beam(x, y)) return -1;
        if (people && (x != tx || y != ty) && e.player_at(x, y) >= 0) return -1;
    }
    return d;
}
int pushedDanger(const Engine& e, int x, int y, int dx, int dy, int len, bool pit) {
    int harm = 0;
    for (int k = 0; k<len; k++) {
        x += dx; y += dy;
        if (pit && e.inside(x, y) && e.cell(x, y).t == PIT) return e.R.pit_damage;
        if (!e.passable(x, y) || e.player_at(x, y) >= 0) return harm+(len-k)*e.R.jet_impact;
        auto& c = e.cell(x, y);
        harm = c.t == MAGMA ? 32 : c.burn ? 8 : 0;
    }
    return harm;
}
bool nearPit(const Engine& e, int x, int y) {
    for (int j = y-1; j <= y+1; j++) for (int i = x-1; i <= x+1; i++)
        if (e.inside(i, j) && e.cell(i, j).t == PIT) return true;
    return false;
}
int firstMove(const Player& p) {
    int z = max(0, walk(p)-1);
    return max(z, 2*(p.stun/2));
}
bool active(const Player& p, int dt = 0) { return p.alive && max(p.cd, p.stun) <= dt+1; }
double elapsed(clock_t t) { return (clock()-t)*1000.0/CLOCKS_PER_SEC; }

struct Plan {
    int dest = -1, el = -1;
    double pace = 2;
    bool urgent = false, hold = false;
    vector<double> toGoal;
    double drawPri[EL_COUNT] = {};
};

struct Brain {
    clock_t start;
    const Engine& E;
    const Rules& R;
    int me;
    const Player& M;
    int w, h, n, ox, oy, center, here, eta, foes = 0, nearby = 0, closest = 99;
    bool manyPits = false;
    vector<int> enemies;
    vector<double> tile, toOrb, fromMe;
    vector<int> pit, source, ring, windPath, rivalDist;
    vector<double> focus;
    vector<int> leaveBy, escape;
    // Earliest projected hazard per tile. The engine resolves water,
    // fire and ice before the lightning check on each landing tick.
    vector<int> zapAt, hotAt;
    bool antiRain = false;
    bool withdrawing = false;
    bool grouped = false;
    int orbRunner = -1;
    bool vent = false, windOnline = false;
    int liveWind = 0;
    Plan plan;

    Brain(const Engine& e, int seat) : start(clock()), E(e), R(E.R), me(seat), M(E.players[seat]),
        w(E.w), h(E.h), n(w*h), ox(E.orb_x()), oy(E.orb_y()), center(E.idx(ox, oy)), here(E.idx(M.x, M.y)),
        eta(E.orb_here ? 0 : max(0, E.orb_next-E.tick)), tile(n), pit(n), source(n), ring(n) {
        if (!E.tick || int(mem.visited.size()) != n || mem.habits.size() != E.players.size()) {
            mem = Memory(); mem.visited.assign(n, -999); mem.habits.resize(E.players.size());
        }
        for (const auto& p : E.players) if (p.alive && p.team != M.team) {
            enemies.push_back(p.seat); foes++;
            int d = dist(M, p); closest = min(closest, d);
            if (d <= 6) nearby++;
        }
        sort(enemies.begin(), enemies.end(), [&](int a, int b) { return dist(M, E.players[a])<dist(M, E.players[b]); });
    }

    // Update only on real observations. Count opportunities to walk
    // separately from decisions on which movement was still cooling down.
    void observe() {
        if (mem.lastTick+R.decision_ticks == E.tick && mem.prev.size() == E.players.size()) {
            for (int id : enemies) {
                auto& p = E.players[id];
                auto& q = mem.prev[id];
                auto& history = mem.habits[id];
                if (firstMove(q)<2 && q.stun <= 1) {
                    bool stepped = dist(p, q) == 1 && p.move_cd >= 2;
                    history.decisions++;
                    if (stepped) {
                        history.moved++;
                        int d = E.face_towards(q.x, q.y, p.x, p.y);
                        history.straight = d == history.direction && E.tick-history.lastStep <= 6 ? history.straight+1 : 1;
                        history.direction = d; history.lastStep = E.tick;
                    }
                    for (auto& s : mem.flying) if (s.owner != id && s.t1<E.tick+1 && dist(q, s.x, s.y) == 0 &&
                       (s.skill == SK_FIREBALL || s.skill == SK_STRIKE || s.skill == SK_SPEAR)) {
                        history.confronted++;
                        if (!stepped && dist(q, p) == 0) history.stayed++;
                        break;
                    }
                }
            }
        }
        for (auto& rain : E.rains) if (rain.t0 >= E.tick-R.decision_ticks) mem.habits[rain.owner].rain++;
        mem.lastTick = E.tick;
        mem.flying = E.shots;
    }

    vector<double> paths(int st, bool backwards = false) const {
        vector<double> cost(n, INF);
        priority_queue<pair<double, int>, vector<pair<double, int>>, greater<pair<double, int>>> q;
        q.push({0, st}); cost[st] = 0;
        while (!q.empty()) {
            auto [c, i] = q.top(); q.pop();
            if (c>cost[i]) continue;
            int x = i%w, y = i/w;
            for (int d = 0; d<4; d++) {
                int a = x+DX[d], b = y+DY[d];
                if (!E.passable(a, b)) continue;
                int j = E.idx(a, b);
                double t = c+tile[backwards ? i : j];
                if (t<cost[j]) {
                    cost[j] = t;
                    q.push({t, j});
                }
            }
        }
        return cost;
    }

    // Estimate which enemies will prefer to attack us. A cluster with
    // other, closer targets is safer to attack from the edge.
    double pressure(int x, int y) const {
        double heat = 0;
        for (int s : enemies) {
            auto& q = E.players[s];
            int d = dist(q, x, y);
            if (d>8) continue;
            double interest = clamp(.65+.2*(rivalDist[s]-d), .18, 1.);
            double tools = .36;
            if (q.energy(WIND) >= 6) tools += .51;
            if (q.energy(BOLT) >= 4) tools += .51;
            if (q.energy(ICE)>0) tools += .4;
            if (q.energy(FIRE) >= 4 || q.energy(WATER) >= 2) tools += .23;
            heat += tools*interest*clamp((8.-d)*.29, 0., 1.4);
        }
        return heat;
    }

    // Reverse the travel times from the interior. A narrow isthmus may
    // disappear before either endpoint is reached by the ring.
    void ringRoutes() {
        leaveBy.assign(n, -1000);
        escape.assign(n, 1000);
        priority_queue<pair<int, int>> q;
        // Only seed the central refuge. Seeding outer islands that
        // survive the next shrink can overlook an earlier loss of access.
        int inner = E.passable(ox, oy) ? 0 : 1;
        for (int i = 0; i<n; i++) if (cheb(i%w, i/w, ox, oy) <= inner && ring[i]>0 && E.passable(i%w, i/w)) {
            leaveBy[i] = ring[i];
            q.push({leaveBy[i], i});
        }
        while (!q.empty()) {
            auto [slack, i] = q.top(); q.pop();
            if (slack != leaveBy[i]) continue;
            int dt = E.is_water(E.cells[i]) ? R.water_move_ticks : R.move_ticks;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y);
                int latest = min(ring[j], slack-dt);
                if (latest>leaveBy[j]) {
                    leaveBy[j] = latest; q.push({latest, j});
                }
            }
        }
        if (leaveBy[here]>55) return;
        // A temporary ice wall or a destroyed bridge may seal off the
        // centre. Prefer the longest-lived reachable tiles in that case.
        int maxLocal = 0;
        for (int i = 0; i<n; i++) if (fromMe[i] <= 55) maxLocal = max(maxLocal, min(55, ring[i]));
        for (int i = 0; i<n; i++) if (E.passable(i%w, i/w)) {
            if (leaveBy[i]>60 || (leaveBy[here] == -1000 && maxLocal>0 && ring[i] >= maxLocal)) {
                escape[i] = 0;
                q.push({0, i});
            }
        }
        while (!q.empty()) {
            auto [neg, i] = q.top(); q.pop();
            if (-neg != escape[i]) continue;
            int step = (E.is_water(E.cells[i]) ? 5 : 3);
            if (ring[i] <= 2 || E.cells[i].t == MAGMA) step += 26;
            else if (ring[i] <= 9) step += 4;
            if (E.cells[i].burn) step += 6;
            int seat = E.player_at(i%w, i/w);
            if (seat >= 0 && seat != me) step += 12;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y), nd = step-neg;
                if (nd<escape[j]) {escape[j] = nd; q.push({-nd, j}); }
            }
        }
        withdrawing = escape[here]>0 && escape[here]<1000 &&
            leaveBy[here]<max(35, min(53, escape[here]+18));
    }

    void forecast() {
        int until = 0;
        for (auto& s : E.shots) {
            if (s.skill == SK_STRIKE || s.skill == SK_FIREBALL) until = max(until, s.t1-E.tick);
        }
        if (until<2) return;
        zapAt.assign(n, 10000);
        hotAt.assign(n, 10000);
        Engine f = E;
        vector<Value> actions(E.players.size(), player::idle()), out;
        for (int k = 0; k <= min(6, until) && !f.finished; k++) {
            f.events.clear();
            bool act = k%R.decision_ticks == 0;
            f.tick_once(act ? &actions : nullptr, act ? &out : nullptr);
            if (k<2) continue;
            for (int i = 0; i<n; i++) {
                auto& cell = f.cells[i];
                if (cell.zap == R.zap_ticks-1) zapAt[i] = min(zapAt[i], E.tick+k);
                if (cell.burn>0 && !E.cells[i].burn) hotAt[i] = min(hotAt[i], E.tick+k);
            }
        }
    }

    void mapInfo() {
        int pits = 0;
        grouped = foes>1 && R.team_count >= 3;
        focus.assign(n, 0);
        rivalDist.assign(E.players.size(), 25);
        if (grouped) for (int s : enemies) {
            auto& q = E.players[s];
            for (auto& r : E.players) if (r.alive && r.team != q.team && r.seat != me)
                rivalDist[s] = min(rivalDist[s], dist(q, r));
        }
        for (int i = 0; i<n; i++) {
            int x = i%w, y = i/w;
            const auto& c = E.cells[i];
            int el = -1;
            if (c.t == PIT)++pits;
            if (c.t == BRAZIER || E.burning(c)) el = FIRE;
            if (E.is_water(c)) el = WATER;
            if (c.t == PYLON) el = BOLT;
            if (c.t == VENT) el = WIND;
            if (c.t == CRYSTAL || c.ice || c.wall) el = ICE;
            if (el >= 0) for (int a = x-1; a <= x+1; a++) for (int b = y-1; b <= y+1; b++)
                if (E.inside(a, b)) source[E.idx(a, b)]|=1<<el;
            if (!E.passable(x, y)) continue;
            pit[i] = nearPit(E, x, y);
            int l = E.layer_of(x, y);
            int dt = l>E.last_ring_layer() ? 9999 : E.ring_tick(l)-E.tick;
            ring[i] = dt;
            double cst = E.is_water(c) ? R.water_move_ticks : R.move_ticks;
            if (c.burn>0) cst += min(26, c.burn*2);
            if (dt <= 7 || c.t == MAGMA) cst += 90;
            else if (dt <= 40) cst += (41-dt)*.45;
            if (E.is_water(c) && E.tick>0) {
                for (int id : enemies) if (dist(E.players[id], x, y) <= 7 && E.players[id].energy(BOLT) >= 4) {
                    cst += 4.5;
                    break;
                }
            }
            if (c.t == GRASS || c.t == WOOD) {
                for (int d = 0; d<4; d++) if (E.inside(x+DX[d], y+DY[d])) {
                    auto& q = E.cell(x+DX[d], y+DY[d]);
                    if (E.burning(q) && E.flammable(c)) {cst += 10; break; }
                }
            }
            if (grouped) {
                double exposure = pressure(x, y);
                focus[i] = exposure;
                cst += max(0., exposure-1.6)*1.3;
            }
            int seat = E.player_at(x, y);
            if (seat >= 0 && seat != me) cst += i == center ? 1.5 : 6;
            for (auto& t : E.tornadoes) if (cheb(x, y, t.x, t.y) <= 1) cst += 9;
            if (pit[i] && M.pit_safe <= 3) {
                double r = 0;
                for (int id : enemies) {
                    auto& p = E.players[id];
                    int d = dist(p, x, y);
                    if (p.energy(WIND) >= R.cost[WIND] && d <= 6) r = max(r, 12.);
                    else if (p.energy(WIND)>0 && d <= 3) r = max(r, 5.);
                }
                cst += r;
            }
            tile[i] = cst;
        }
        manyPits = pits>20;
        fromMe = paths(here);
        toOrb = paths(center, true);
        if (E.tick >= 21) ringRoutes();
    }

    double reserve(int el, int amount) const {
        if (amount <= 0) return 0;
        switch (el) {
            case BOLT: return 1.85*amount+(amount >= 4 ? 11: 2);
            case WATER: return min(amount, 8)*(M.energy(BOLT) >= 4 ? 2.45: .95)+4;
            case FIRE: return min(8, amount)*1.15+5;
            case WIND: return amount*(manyPits ? 1.42: .78)+(amount >= R.cost[WIND] ? 8: 1);
            default: return 1.6;
        }
    }

    double lost(int el) const {
        if (M.nslots<R.slot_cap || M.find_slot(el) >= 0) return 0;
        return reserve(M.slot_el[M.nslots-1], M.slot_en[M.nslots-1]);
    }

    void chartWind() {
        vent = source[here]>>WIND&1;
        for (auto& t : E.tornadoes) if (t.owner == me) liveWind = t.end-E.tick;
        windOnline = M.energy(WIND) >= R.cost[WIND] || liveWind>0;
        if (!windOnline && !vent) return;
        // Distance for a vortex is independent of the caster's movement.
        // Holes and walls partition the map, lava is a useful fire source.
        windPath.assign(n, 1000);
        priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> q;
        for (int s : enemies) {
            auto& p = E.players[s];
            int i = E.idx(p.x, p.y);
            int k = p.hp<12 ? -4 : p.hp<25 ? -2 : 0;
            if (p.pit_safe <= 1 && pit[i]) k -= 2;
            if (p.root>2) k--;
            windPath[i] = k;
            q.push({k, i});
        }
        while (!q.empty()) {
            auto [v, i] = q.top(); q.pop();
            if (windPath[i] != v) continue;
            for (int d = 0; d<4; d++) {
                int x = i%w+DX[d], y = i/w+DY[d];
                if (!E.passable(x, y)) continue;
                int j = E.idx(x, y);
                int c = v+(E.is_water(x, y) ? 3 : 2);
                if (c >= windPath[j]) continue;
                windPath[j] = c;
                q.push({c, j});
            }
        }
    }

    // 先比较各类目标点。路径的基本单位是 tick，技能价值大致按血量计。
    // 目的地只提供移动偏好，后面的试算可以随时改为施法、躲避或取元素。
    void strategy(bool full = true) {
        mapInfo(); chartWind();
        if (full) forecast();
        for (int id : enemies) if (E.players[id].energy(WATER) >= R.rain_cost && E.players[id].energy(BOLT) >= 4) antiRain = true;
        for (auto& rain : E.rains) if (E.players[rain.owner].team != M.team) antiRain = true;
        int f = M.energy(FIRE), b = M.energy(BOLT), a = M.energy(WATER), v = M.energy(WIND);
        bool duel = foes == 1;
        bool weak = b<6 && f<4 && v<6 && M.charge<2;
        double orbDist = toOrb[here];
        int closeOrb = 0;
        int otherDist = 100;
        for (int i : enemies) {
            auto& p = E.players[i];
            if (dist(p, ox, oy) <= 6) closeOrb++;
            otherDist = min(otherDist, man(p.x, p.y, ox, oy));
        }
        int threshold = (duel ? 13 : 7)+(otherDist <= 4 ? 3 : 0);
        bool crowded = grouped && orbDist>4 && (closeOrb >= 2 || (closeOrb>0 && weak) ||
            (foes >= 5 && M.hp <= 100) || (foes >= 3 && E.tick<R.orb_first+8 && orbDist>9));
        if (orbDist<7 && M.hp>55 && eta <= 4) crowded = false;
        bool canRace = orbDist<90 && (duel || !crowded || orbDist<6) &&
            (eta >= max(0., orbDist-10) || otherDist*3+9 >= orbDist);
        bool late = E.ring_layer >= E.last_ring_layer()-1;
        bool race = (canRace && eta <= orbDist+threshold) || late;
        // Use the common observation as a tie breaker when several
        // teammates are about to race for the same square.
        if (R.team_size>1) {
            int bestTime = INT_MAX;
            for (auto& q : E.players) if (q.alive && q.team == M.team) {
                int arrival = man(q.x, q.y, ox, oy)*R.move_ticks+firstMove(q);
                if (q.x == ox && q.y == oy) arrival = -1;
                if (arrival<bestTime) {
                    bestTime = arrival; orbRunner = q.seat;
                }
            }
            if (orbRunner != me && bestTime<18) race = false;
        }
        if (race) {
            plan.dest = center;
            plan.pace = orbDist<7 && eta <= 5 ? 10 : 4.15;
            plan.urgent = true;
            plan.hold = here == center;
        }
        // Value of refilling each element, including the slot it would replace.
        double want[EL_COUNT] = {};
        int wantN[EL_COUNT] = {8, 10, 12, 1, 10};
        want[BOLT] = b<12 ? ((12-b)*2.1+(b<6 ? 16 : 2)+(weak ? 14 : 0)+(!duel ? 3 : 0)) : 0;
        want[FIRE] = f<8 ? (8-f)*1.3+(f<4 ? 10 : 0)+(weak ? 8 : 0) : 0;
        want[WIND] = v<10 ? (manyPits ? 34 : 24)+(v<6 ? 10 : 0)-2.15*v : 0;
        want[WATER] = a<8 ? ((b >= 4 ? 19 : 5)+(manyPits && a<2 ? 6 : 0)+(a<2 ? 4 : 0)-.7*a) : 0;
        if (v >= 10 && v<12) want[WIND] = 3;
        if (f >= 8 && f<12) want[FIRE] = 2;
        if (a >= 8 && a<12) want[WATER] = a<10 && b >= 4 ? 7 : 1;
        if (M.burning>6 && a<6) want[WATER] += 15;
        if (a >= 8 && b<4) want[BOLT] += 11;
        if (a >= 2 && b<8) want[BOLT] += 8;
        if (b >= 4 && a<8) want[WATER] += duel ? 22 : 14;
        if (b>0 && a<2) want[WATER] += 8;
        if (a >= 8 && b >= 4) want[WIND] -= 6;
        if (b<4 && v<6 && a <= 1 && f>0) want[BOLT] += 6;
        if (v<8 && !duel && manyPits) want[WIND] += v<6 ? 6 : 3;
        if (grouped && E.tick<64) {
            if (b<4 && v<6) {
                want[WIND] += v>0 ? 14 : 7;
                want[BOLT] += 7;
            }
            if (v >= 6 && f>0 && v<10) want[WIND] += 7;
            if (v >= 6 && b<6 && a<8 && v<10) want[BOLT] -= 8;
        }
        if (liveWind>0 && v<6) want[WIND] += 5;
        if (vent && v<10) want[WIND] += 4;
        for (int el = 0; el<EL_COUNT; el++) {
            if (lost(el)>0) want[el] -= lost(el)*(el == BOLT && b<4 ? 1.32 : (el == WATER && b >= 4 ? 1.05 : 1.75));
            if (lost(el) >= 14 && el == WIND) want[el] = -8;
            if (lost(el)>0 && M.slot_el[M.nslots-1] == BOLT && b >= 4) want[el] = -8;
            if (lost(el)>0 && M.slot_el[M.nslots-1] == WATER && a >= 8 && b >= 4) want[el] = -8;
            if (M.chan_el == el && M.energy(el)<wantN[el]) want[el] += 6;
        }
        double best = -INF;
        int goal = center, element = -1;
        bool racingSoon = eta <= orbDist+45 && eta>0;
        auto propose = [&](int i, double score, int el) {
            if (i == mem.dest && el == mem.el) score += 3;
            if (score>best) {best = score; goal = i; element = el; }
        };
        for (int i = 0; i<n; i++) {
            if (fromMe[i] >= 130 || ring[i]<fromMe[i]+16) continue;
            if (!leaveBy.empty() && leaveBy[i] <= fromMe[i]+27 && leaveBy[here]>25) continue;
            int x = i%w, y = i/w;
            int d = dist(M, x, y);
            double t = fromMe[i];
            double base = -t*(grouped ? .57 : .73)-(tile[i]>7 ? 5. : 0.);
            if (grouped) base -= max(0., focus[i]-.7)*7.5;
            double reach = toOrb[i];
            double excess = max(0., t+reach-orbDist);
            int nearEnemies = 0;
            for (int id : enemies) {
                auto& p = E.players[id];
                int dr = dist(p, x, y);
                if (dr <= 4) nearEnemies++;
            }
            for (int el = 0; el<EL_COUNT; el++) if ((source[i]>>el&1) && want[el]>0) {
                double score = want[el]+base;
                score -= max(0., (48+t-ring[i])*.8);
                if (foes >= 3 && nearEnemies >= 2) score -= nearEnemies*4;
                if (el == WIND && closest<7 && v<6 && !duel) score += 2;
                if ((el == WIND || el == BOLT) && E.tick<45) {
                    if (i == mem.dest && mem.el == el) score += 4;
                    if (grouped && t<20) score += 5;
                }
                if (E.cells[i].t == MAGMA) score -= 100;
                double dt = wantN[el]-M.energy(el);
                if (racingSoon && !crowded)
                    score -= max(0., t+reach+dt+5-eta)*1.25;
                score -= (grouped ? .055 : .14)*min(65., excess)+max(0, nearEnemies-1)*3;
                if (grouped && el == BOLT && b<6) score += 5;
                if (grouped && el == WIND && v<6) score += 4;
                if (el == BOLT && dist(M, x, y) <= 1) score += 2;
                if (el == WIND && f >= 4) score += 4;
                if (el == WIND && nearEnemies == 0 && !duel) score += 3;
                if (el == BOLT && nearEnemies <= 1 && !duel) score += 6;
                if ((source[i]>>WATER&1) && (source[i]>>BOLT&1) && (el == BOLT || el == WATER)) score += 5;
                if (el == WATER && a<2 && b >= 4 && t<10) score += 5;
                if (el == BOLT && nearEnemies >= 1 && b<6 && a >= 8) score += 8;
                if (el == BOLT && b<6 && d <= 3) score += 5;
                if (el == FIRE && liveWind>0 && f<2) score += 6;
                if (el == WIND && v >= 6 && v<10) score -= 6;
                if (el == FIRE && v >= 6) score += 3;
                if (el == BOLT && reach <= 17) score += 5;
                if (M.chan_el == el && i == here) score += 2;
                if (el == WATER && E.is_water(x, y)) score -= 7;
                if (el == FIRE && E.cells[i].burn>0) score -= 14;
                if (el == FIRE && !E.brazier_near(x, y) && E.cells[i].t != MAGMA && d>3) score -= 8;
                if (!race || weak) propose(i, score, el);
            }
            double pos = base - min(50., reach)*(duel ? .38 : .23);
            if (reach <= 9) pos += duel ? 4 : 0;
            if (crowded && reach<18) pos -= (18.-reach)*1.3;
            if ((duel || closeOrb <= 1) && eta>0 && eta<orbDist+25) pos += max(0., 13-reach*.7);
            double bestEnemy = -40;
            for (int id : enemies) {
                auto& p = E.players[id];
                int range = dist(p, x, y);
                double score = (duel ? 12 : 15)-2.5*max(0, range-(b >= 6 || v >= 6 ? 4 : 3));
                score -= max(0, (duel ? 2 : 4)-range)*(duel ? 1.5 : 2.);
                if (range <= 5 && (source[i]>>BOLT&1)) score += 6;
                if (range <= 4 && v >= 6 && nearPit(E, p.x, p.y)) score += 5;
                if (range <= 3 && f>0 && p.energy(FIRE) == 0 && p.energy(WATER)<2) score += 3;
                if (!duel && p.hp <= 38) {
                    score += min(19., (44-p.hp)*.59);
                    score -= max(0, range-5)*1.85;
                    if (range <= 5 && b >= 6) score += 5;
                }
                if (weak) score -= 15;
                bestEnemy = max(bestEnemy, score);
            }
            double ringPressure = max(0., (toOrb[here]-20)*.4);
            pos -= max(0, nearEnemies-1)*4;
            if (source[i]>>BOLT&1) pos += foes>1 ? 6 : 3;
            if ((source[i]>>WIND&1) && (liveWind>0 || v >= 6)) pos += foes>1 ? 10 : 4;
            if (source[i]>>FIRE&1) pos += 1;
            if (here == i && E.tick-mem.lastChange>16) pos -= 6;
            propose(i, pos+bestEnemy, -1);
            if (duel || (!crowded && closeOrb <= 1)) {
                double control = (duel ? 8 : 4)+min(22., ringPressure) - min(120., reach)*.95 - .51*t;
                if (eta>0 && eta<orbDist+36) control += 7;
                if (i == center) control += 3;
                propose(i, control, -1);
            }
        }
        if (!race || (weak && element >= 0 && eta>orbDist+4 && fromMe[goal]<4 && !late)) {
            plan.dest = goal; plan.el = element;
            plan.pace = element >= 0 ? (weak ? 3.6 : 2.55) : 2.1;
            if (plan.dest == center) plan.pace = 2.65;
            if ((element == WIND || element == BOLT) && E.tick<40) plan.pace += grouped ? 1.4 : .6;
            plan.urgent = false;
        }
        for (int el = 0; el<EL_COUNT; el++) {
            if (!(source[here]>>el&1) || M.energy(el) >= R.energy_cap) continue;
            double s = 0;
            if (want[el]>0 && M.energy(el)<wantN[el]) {
                s = min(3.2, 1.15+want[el]*.06);
                if (el == BOLT) s += 1.15;
                if (el == WIND && v<7) s += .55;
                if (el == WATER && b >= 4) s += a<8 ? 1.35 : .25;
                if (el == WATER && M.burning>7 && a<2) s += 1.75;
                if (el == plan.el) s += 1.25;
                if (M.chan_el == el) s += .6;
            } else if (lost(el) == 0 && el != ICE) s = .3;
            if (want[el]<0) s = -4;
            if (lost(el)>0 && M.slot_el[M.nslots-1] != ICE) {
                int removed = M.slot_el[M.nslots-1];
                if (el != BOLT && M.energy(removed) >= 4 && !(el == WATER && b >= 4 && removed != BOLT && want[WATER]>8))
                    s -= min(7., lost(el)*.48);
            }
            if (plan.urgent && !plan.hold && walk(M) <= 2 && !weak) s -= 3;
            if (walk(M) <= 2 && el != plan.el && !plan.hold && E.tick<60) {
                if (el == FIRE && M.energy(FIRE) >= 4 && M.burning == 0) s = min(s, .1);
                if (el == WATER && b<4 && a >= 2) s = min(s, .25);
                if ((plan.el == WIND || plan.el == BOLT) && M.energy(el)>0 && M.energy(el) >= wantN[el]) s = min(s, -.5);
            }
            if (el == ICE && M.nslots<R.slot_cap && M.energy(ICE) == 0) s = antiRain ? 3.2 : .55;
            plan.drawPri[el] = s;
        }
        if (mem.stalled >= 4 && closest>6 && here != center && !withdrawing &&
            E.player_at(ox, oy) != me && toOrb[here]<85 && plan.el<0) {
            plan.dest = center; plan.pace = 3.35;
        }
        plan.toGoal = paths(plan.dest, true);
        if (withdrawing) {
            plan.urgent = true; plan.el = -1;
            plan.pace = leaveBy[here] <= 10 ? 10. : 6.;
            for (int i = 0; i<n; i++) plan.toGoal[i] = escape[i];
            for (double& priority : plan.drawPri) priority = min(priority, .5);
        }
    }

    // A longer aim point can change the rounded digital line at earlier
    // cells. Look for an unobstructed line through the intended victim.
    static bool spearLine(const Engine& e, const Player& p, const Player& q, int power, int& tx, int& ty) {
        int n = dist(p, q), range = e.R.spear_range(power);
        if (n == 0 || n>range) return false;
        int dx = q.x-p.x, dy = q.y-p.y;
        Shot s; s.x0 = p.x; s.y0 = p.y;
        for (int d = n; d <= range; d++) {
            int u = p.x+rdiv(dx*d, n), v = p.y+rdiv(dy*d, n);
            for (int offset = 0; offset<(d == n ? 1 : 3); offset++) {
                int a = offset == 0 ? 0 : offset == 1 ? 1 : -1;
                s.x = u+(abs(dx) == n ? 0 : a); s.y = v+(abs(dx) == n ? a : 0);
                if (!e.inside(s.x, s.y) || s.len() != d || s.at(n) != make_pair(q.x, q.y)) continue;
                bool clear = true;
                for (int k = 1; k<n; k++) {
                    auto [x, y] = s.at(k);
                    if (e.stops_beam(x, y) || e.player_at(x, y) >= 0) {clear = false; break; }
                }
                if (clear) {tx = s.x; ty = s.y; return true; }
            }
        }
        return false;
    }

    static double iceSetup(const Engine& e, const Player& p, const Player& q) {
        int d = dist(p, q), power = min(4, p.energy(BOLT)+p.charge), tx = -1, ty = -1;
        if (power<e.R.spear_min || !spearLine(e, p, q, power, tx, ty)) return 0;
        int flight = (d+e.R.spear_speed(power)-1)/e.R.spear_speed(power);
        if (flight>3) return 0;
        double value = e.R.spear_damage(power)*.53;
        if (q.energy(WIND) >= power) value *= .46;
        if (q.energy(ICE) >= e.R.cost[ICE] && d>1) value *= .77;
        if (q.energy(WATER) >= 2 && ray(e, p.x, p.y, q.x, q.y, e.R.jet_range, true) >= 0) value *= .38;
        if (e.is_water(p.x, p.y) || q.energy(BOLT) >= e.R.chain_cost) value *= .85;
        if (q.hp <= e.R.spear_damage(power)) value *= 1.24;
        if (p.energy(WATER) >= e.R.rain_cost && p.energy(BOLT) >= 4) value *= .4;
        return value;
    }

    // 取新元素会丢掉最近取过的槽。在雷柱边先把小槽用完或调到最后，
    // 可以留下水，取到雷后立刻准备下一轮降雨。
    bool waterAtRisk() const {
        return M.nslots == R.slot_cap && M.slot_el[M.nslots-1] == WATER &&
            M.energy(WATER) >= R.cost[WATER] && M.find_slot(BOLT)<0 &&
            E.source_near(BOLT, M.x, M.y) && (!plan.urgent || eta>12);
    }

    bool shouldFreeIce() const {
        if (M.nslots<R.slot_cap || M.energy(ICE) == 0 || M.energy(ICE)>4 || M.wet || M.charging || M.chan_el != -1) return false;
        if (closest<8 || eta<22 || plan.urgent || E.tick>55) return false;
        if (M.energy(BOLT) >= 4 && M.energy(WATER)>0 && M.energy(ICE)>0) return false;
        if (antiRain && M.energy(ICE)>0) return false;
        return M.move_cd>2 && (M.find_slot(ICE)<M.nslots-1 || plan.el == M.slot_el[M.nslots-1]);
    }

    // Include all movement options and only spells which can affect a player,
    // a shot in flight or an immediately useful part of the map.
    vector<Action> choices(int id, bool opponent) const {
        const auto& p = E.players[id];
        const int x = p.x, y = p.y, fire = p.energy(FIRE), ice = p.energy(ICE), wind = p.energy(WIND);
        const int water = p.energy(WATER), bolt = p.energy(BOLT);
        vector<Action> a;
        a.reserve(44);
        auto add = [&](Action t) {if (find(a.begin(), a.end(), t) == a.end()) a.push_back(t); };
        add({});
        if (p.stun>1) return a;
        if (walk(p) <= 2) {
            for (int d = 0; d<4; d++) {
                int u = x+DX[d], v = y+DY[d];
                if (E.passable(u, v) && (E.player_at(u, v)<0 || walk(p) == 2)) add({MOVE, d});
            }
        }
        if (!opponent) for (int el = 0; el<EL_COUNT; el++) {
            if (el != p.chan_el && p.energy(el)<R.energy_cap && E.source_near(el, x, y)
                   && (el != ICE || ((walk(M)>2 || antiRain || eta <= 2) && p.nslots<R.slot_cap))) add({DRAW, el});
        }
        bool can = active(p);
        if (wind >= R.steer_cost && E.has_tornado(id)) {
            for (int d = 0; d<4; d++) add({SK_STEER, d});
        }
        bool charge = p.charging && p.charge >= R.spear_min;
        int closestEnemy = 100;
        bool jetPossible = false, danger = false, gustUseful = false;
        for (auto& q : E.players) if (q.alive && q.team != p.team) {
            int d = dist(q, x, y);
            closestEnemy = min(closestEnemy, d);
            if (!can) continue;
            if (d <= R.chain_range && bolt >= R.chain_cost) add({SK_CHAIN, q.seat});
            if (d <= R.flame_range && fire >= R.flame_cost) {
                int line = ray(E, x, y, q.x, q.y, R.flame_range);
                if (line >= 0) add({SK_FLAME, line});
            }
            if (d <= R.jet_range && water >= R.jet_cost) {
                int line = ray(E, x, y, q.x, q.y, R.jet_range, true);
                if (line >= 0) add({SK_JET, line});
            }
            if (d <= R.range[FIRE] && fire >= R.cost[FIRE]) add({SK_FIREBALL, q.x, q.y});
            if (!opponent && firstMove(q) <= 2 && d <= R.range[BOLT]+1) {
                auto& history = mem.habits[q.seat];
                if (history.direction >= 0 && E.tick-history.lastStep <= 4) {
                    int u = q.x+DX[history.direction], v = q.y+DY[history.direction];
                    int lead = dist(p, u, v);
                    if (E.passable(u, v) && E.player_at(u, v)<0 && !E.burning(E.cell(u, v))) {
                        if (fire >= R.cost[FIRE] && lead <= R.range[FIRE] && lead>1) add({SK_FIREBALL, u, v});
                        if (bolt >= R.cost[BOLT] && water >= R.rain_cost && lead <= R.range[BOLT] && lead >= 3) add({SK_STRIKE, u, v});
                        if (ice>0 && firstMove(q) == 0 && lead <= R.range[ICE] && history.straight>1) add({SK_FREEZE, u, v, 1});
                    }
                }
            }
            if (!opponent && d>R.range[BOLT] && bolt >= R.cost[BOLT] && E.is_water(q.x, q.y)) {
                int aim = -1, best = 10000;
                for (int i : E.water_component(q.x, q.y)) {
                    int u = i%w, v = i/w, ds = dist(p, u, v);
                    if (ds <= R.range[BOLT] && ds >= 2 && dist(q, u, v)<best) {aim = i; best = dist(q, u, v); }
                }
                if (aim >= 0) add({SK_STRIKE, aim%w, aim/w});
            }
            if (d <= R.range[BOLT] && bolt >= R.cost[BOLT]) {
                if (water >= R.rain_cost || E.is_water(q.x, q.y) || q.root>3 || q.stun>1 || q.chan_el >= 0 || q.charging ||
                    (!opponent && (d>R.chain_range || bolt<R.chain_cost || eta <= 10))) add({SK_STRIKE, q.x, q.y});
            }
            if (charge && d <= R.spear_range(p.charge)) {
                int u = -1, v = -1;
                if (spearLine(E, p, q, p.charge, u, v)) add({SK_SPEAR, u, v});
                else add({SK_SPEAR, q.x, q.y});
            }
            if (charge && E.is_water(q.x, q.y)) {
                int bx = -1, by = -1, bd = 999;
                for (int i : E.water_component(q.x, q.y)) {
                    int v = dist(p, i%w, i/w);
                    if (v == 0 || v >= bd || v>R.spear_range(p.charge)) continue;
                    Shot s; s.x0 = x; s.y0 = y; s.x = i%w; s.y = i/w;
                    bool good = true;
                    for (int k = 1; k <= v; k++) {
                        auto[u, l] = s.at(k); if (E.stops_beam(u, l)) {good = false; break; }
                    }
                    if (good) {bd = v; bx = i%w; by = i/w; }
                }
                if (bx >= 0) add({SK_SPEAR, bx, by});
                jetPossible = true;
            }
            if (ice>0 && d <= R.range[ICE] && (q.root <= 4 || q.burning>0)) {
                add({SK_FREEZE, q.x, q.y, 1});
            }
            if (d <= 5 && (q.charge>0 || q.energy(WATER) >= 2 || q.energy(FIRE)>0)) danger = true;
            if (d <= 3) gustUseful = true;
        }
        if (!opponent && can && bolt >= R.cost[BOLT] && water >= 5) {
            // A warning between two players can cover either one. With
            // two movement decisions before the rain, reach extends by one.
            vector<pair<double, int>> aims;
            for (int u = max(0, x-R.range[BOLT]); u <= min(w-1, x+R.range[BOLT]); u++)
                for (int v = max(0, y-R.range[BOLT]); v <= min(h-1, y+R.range[BOLT]); v++) {
                    if (!E.passable(u, v) || E.cell(u, v).ice>R.bolt_delay || dist(p, u, v)<3) continue;
                    int count = 0; double score = 0;
                    for (auto& q : E.players) if (q.alive && q.team != p.team) {
                        int d = dist(q, u, v);
                        if (d <= 1 && dist(p, q) <= R.rain_range+2) {
                            if (d == 0) {count = -99; break; }
                            score += 1+(q.hp <= R.zap_damage ? 1 : 0);
                            count++;
                            if (dist(p, q) == R.rain_range+2) count++;
                        }
                    }
                    if (count >= 2) aims.emplace_back(-score, E.idx(u, v));
                }
            sort(aims.begin(), aims.end());
            for (int j = 0; j<min(4, (int) aims.size()); j++) {
                int i = aims[j].second;
                add({SK_STRIKE, i%w, i/w});
            }
        }
        if (!p.charging && bolt >= R.spear_min && closestEnemy <= 7 && !opponent) add({CHARGE});
        if (!can) return a;
        bool boltNow = false;
        for (const Shot& s : E.shots) {
            int d = dist(p, s.x, s.y);
            if (s.skill == SK_STRIKE) {
                if (s.t1 == E.tick) boltNow = true;
                if (s.t1 <= E.tick+2 && s.owner != id && ice && d <= R.range[ICE]) {
                    add({SK_FREEZE, s.x, s.y, 1});
                }
                if (d <= 1+R.rain_range && s.t1 == E.tick && water >= R.rain_cost && (!opponent || s.owner == id)) {
                    for (int u = s.x-1; u <= s.x+1; u++) for (int v = s.y-1; v <= s.y+1; v++)
                        if (E.inside(u, v) && dist(p, u, v) <= R.rain_range) add({SK_RAIN, u, v});
                }
            } else if (d <= 3 || s.skill == SK_SPEAR) {danger = gustUseful = true; }
            if (s.skill == SK_WATERBALL && ice>0) {
                auto [u, v] = E.ball_at(s, E.tick);
                if (dist(p, u, v)>R.range[ICE]+1) continue;
                int bx = clamp(u, x-R.range[ICE], x+R.range[ICE]);
                int by = clamp(v, y-R.range[ICE], y+R.range[ICE]);
                bool prey = false;
                for (auto& q : E.players) if (q.alive && q.team != p.team && dist(q, s.x, s.y) <= 2) prey = true;
                if (prey) add({SK_FREEZE, bx, by, 1});
                if (prey && s.t1 <= E.tick+1 && d <= R.range[ICE]) add({SK_FREEZE, s.x, s.y, 1});
            }
        }
        if (boltNow && ice && E.is_water(x, y)) add({SK_FREEZE, x, y, 1});
        if (!opponent && ice>0 && (shouldFreeIce() || (waterAtRisk() && ice <= 4 && !p.wet))) {
            for (int d = 0; d<4; d++) {
                int u = p.x+DX[d]*2, v = p.y+DY[d]*2;
                if (E.inside(u, v) && E.passable(u, v) && !E.is_water(u, v) && E.player_at(u, v)<0) {
                    add({SK_FREEZE, u, v, ice}); break;
                }
            }
        }
        if (!opponent && (p.burning>3 || E.cell(x, y).burn>0)) {
            if (water >= R.cost[WATER]) add({SK_WATERBALL, x, y});
            if (water >= R.rain_cost) add({SK_RAIN, x, y});
            if (ice>0 && E.cell(x, y).burn>0) add({SK_FREEZE, x, y, 1});
        }
        if (!opponent && eta <= 8 && dist(p, ox, oy)>1 && dist(p, ox, oy) <= R.range[BOLT]) {
            if (bolt >= R.cost[BOLT] && eta <= R.bolt_delay+2) add({SK_STRIKE, ox, oy});
            if (fire >= R.cost[FIRE] && dist(p, ox, oy) <= R.range[FIRE] && eta <= dist(p, ox, oy)+2) add({SK_FIREBALL, ox, oy});
        }
        for (const auto& t : E.tornadoes) if (dist(p, t.x, t.y) <= 4) gustUseful = true;
        if (wind>0 && (gustUseful || danger || (!opponent && wind <= R.gust_max && waterAtRisk()))) {
            add({SK_GUST, min(R.gust_max, wind)});
            if (wind>3 && !opponent) {
                for (auto& t : E.tornadoes) if (t.owner != id && t.end>E.tick) {
                    int power = (t.end-E.tick+R.gust_cut-1)/R.gust_cut;
                    if (power >= 1 && power <= min(wind, R.gust_max) && dist(p, t.x, t.y) <= R.gust_radius(power))
                        add({SK_GUST, power});
                }
                add({SK_GUST, 3});
                if (danger) add({SK_GUST, 2});
                if (wind >= 5 && danger) add({SK_GUST, 4});
            }
        }
        if (!opponent && ice >= R.cost[ICE] && danger) for (int d = 0; d<4; d++) {
            if (!E.shield_cells(x, y, d).empty()) add({SK_SHIELD, d});
        }
        if (water >= R.jet_cost && (!opponent || boltNow) &&
           (boltNow || jetPossible || p.burning>4 || (bolt >= 4 && water<8 && !E.source_near(WATER, x, y)))) {
            for (int d = 0; d<4; d++) if (!E.stops_beam(x+DX[d], y+DY[d])) add({SK_JET, d});
        }
        if (!opponent && fire >= R.flame_cost && !E.burning(E.cell(x, y)) &&
           ((fire<4 && !E.source_near(FIRE, x, y)) || (wind >= 6 && closestEnemy <= 9 && closestEnemy >= 4 && !liveWind))) {
            for (int d = 0; d<4; d++) if (!E.stops_beam(x+DX[d], y+DY[d])) add({SK_FLAME, d});
        }
        if (wind >= R.cost[WIND] && closestEnemy <= R.range[WIND]+6) {
            vector<int> seeds;
            for (const auto& q : E.players) if (q.alive && q.team != p.team && dist(p, q) <= R.range[WIND]+1) {
                bool pitRisk = pit[E.idx(q.x, q.y)] && q.pit_safe <= 1;
                for (int u = q.x-1; u <= q.x+1; u++) for (int v = q.y-1; v <= q.y+1; v++) {
                    if (!E.passable(u, v) || dist(p, u, v)>R.range[WIND]) continue;
                    if (opponent && !pitRisk && !E.burning(E.cell(u, v)) && (u != q.x || v != q.y)) continue;
                    seeds.push_back(E.idx(u, v));
                }
            }
            for (int i : seeds) add({SK_TORNADO, i%w, i/w});
            // Seed on existing fire, then steer it toward a distant opponent.
            if (!opponent && wind>R.cost[WIND]) {
                vector<pair<double, int>> tiles;
                for (int u = x-R.range[WIND]; u <= x+R.range[WIND]; u++)
                    for (int v = y-R.range[WIND]; v <= y+R.range[WIND]; v++) {
                        if (!E.passable(u, v) || dist(p, u, v) <= 1) continue;
                        bool hot = E.burning(E.cell(u, v));
                        double value = -INF;
                        for (auto& q : E.players) if (q.alive && q.team != p.team) {
                            int d = dist(q, u, v);
                            int walk = man(q.x, q.y, u, v);
                            if (d <= 1 || walk>10) continue;
                            bool pitSide = pit[E.idx(q.x, q.y)] && q.pit_safe <= 1;
                            if (!hot && !pitSide && walk>4 && !vent) continue;
                            double rating = (hot ? 10 : 0)+(pitSide ? 5 : 0)-1.9*walk+(q.hp<25 ? 3 : 0);
                            value = max(value, rating);
                        }
                        if (value>-16) tiles.emplace_back(-value, E.idx(u, v));
                    }
                sort(tiles.begin(), tiles.end());
                for (int j = 0; j<min(5, int(tiles.size())); j++) {
                    int i = tiles[j].second;
                    add({SK_TORNADO, i%w, i/w});
                }
            }
        }
        return a;
    }

    // Remaining cost of a status, in hit points. A burning player can
    // extinguish the status with ground water, a water ball or rain.
    double condition(const Engine& e, const Player& p) const {
        if (!p.alive) return 0;
        int x = p.x, y = p.y;
        const Cell& c = e.cell(x, y);
        int wait = firstMove(p);
        double loss = .55*max(0, p.root-1)+2.25*(p.stun/2);
        if (c.t == MAGMA) loss += (wait+1.25)*R.ring_dpt+5;
        else if (c.burn) {
            int outlet = 9;
            for (int d = 0; d<4; d++) {
                int u = x+DX[d], v = y+DY[d];
                if (!e.passable(u, v) || e.player_at(u, v) >= 0) continue;
                bool hot = e.burning(e.cell(u, v));
                outlet = min(outlet, hot ? 3 : 0);
            }
            loss += min(wait+outlet*.62+.48, double(c.burn-1))*R.fire_dpt;
        }
        if (p.burning>1) {
            int toWater = 40;
            for (int a = -3; a <= 3; a++) for (int b = -3; b <= 3; b++) {
                int d = abs(a)+abs(b);
                if (d <= 3 && e.is_water(x+a, y+b)) toWater = min(toWater, wait+max(0, d-1)*4);
            }
            double rem = p.burning-1;
            double turns = rem*.81;
            if (toWater<turns) turns = toWater+min(4., (turns-toWater)*.45);
            if (p.energy(WATER) >= R.cost[WATER]) turns = min(turns, 7.+max(p.cd, p.stun));
            loss += turns*R.burning_dpt;
        }
        return loss;
    }

    // Look past the next move when a strike covers connected water. Rain can
    // be cast on the landing tick, even if the warning is on dry ground.
    double lightningRisk(const Engine& e, const Shot& s, const Player& p, bool rain) const {
        int dt = s.t1-e.tick;
        const Player& caster = e.players[s.owner];
        bool water = e.is_water(s.x, s.y);
        bool friendCast = caster.team == p.team;
        rain = rain && !friendCast;
        bool expectedFlood = !zapAt.empty() && zapAt[E.idx(s.x, s.y)] == s.t1 &&
            e.cell(s.x, s.y).ice <= E.cell(s.x, s.y).ice;
        if (!water && !expectedFlood && dist(p, s.x, s.y)>2) return 0.;
        auto comp = water ? e.water_component(s.x, s.y) : vector<int>{};
        bool frozen = e.cell(s.x, s.y).ice>dt;
        if (!friendCast && !frozen) {
            auto& c = e.cell(s.x, s.y);
            rain = rain || (caster.alive && caster.energy(WATER) >= R.rain_cost && active(caster, dt)
                          && dist(caster, s.x, s.y) <= R.rain_range+1+dt/3 &&
                         (water || e.icy_ground(c.t)));
        }
        auto riskAt = [&](int x, int y)->double{
            int d = cheb(x, y, s.x, s.y);
            const auto& c = e.cell(x, y);
            if (!d) return water ? 45. : 35.;
            if (expectedFlood && zapAt[e.idx(x, y)] == s.t1 &&
               c.ice <= E.cell(x, y).ice) return 42.;
            if (water && e.is_water(c) && find(comp.begin(), comp.end(), e.idx(x, y)) != comp.end()) return 45.;
            if (!frozen && (e.is_water(c) || e.icy_ground(c.t)) && c.ice <= dt) {
                if (rain && d <= 2 && dist(caster, x, y) <= R.rain_range+1+dt/3) return d == 1 ? 34. : 22.;
                for (auto& ball : e.shots) if (ball.skill == SK_WATERBALL && ball.t1 <= s.t1 &&
                      cheb(x, y, ball.x, ball.y) <= 1 && cheb(s.x, s.y, ball.x, ball.y) <= 1) return 40.;
            }
            return 0.;
        };
        double now = riskAt(p.x, p.y);
        if (now == 0) return 0;
        bool counter = p.energy(ICE)>0 && active(p, dt) && dist(p, s.x, s.y) <= R.range[ICE] &&
                     (water || (rain && dist(p, s.x, s.y)>0));
        int readyAt = firstMove(p);
        double best = now;
        if (readyAt <= dt) {
            auto search = [&](auto && f, int x, int y, int at, int depth)->void{
                if (at>dt || depth>2) return;
                for (int d = 0; d<4; d++) {
                    int u = x+DX[d], v = y+DY[d];
                    if (!e.passable(u, v) || e.player_at(u, v) >= 0) continue;
                    double penalty = e.burning(e.cell(u, v)) ? 14 : 0;
                    best = min(best, riskAt(u, v)+penalty+depth*1.5);
                    if (best <= 1.5) return;
                    f(f, u, v, at+(e.is_water(u, v) ? R.water_move_ticks : R.move_ticks), depth+1);
                }
            };
            search(search, p.x, p.y, readyAt, 1);
        }
        double score = best+.155*(now-best);
        if (counter) {
            if (dist(p, s.x, s.y)>0) score = min(score, 7.8);
            else if (readyAt<dt) score = min(score, 22.);
        }
        return score;
    }

    // Direct future danger from a shot. The observation counts the tick
    // about to run, so a player with move_cd=2 escapes only at delay=1.
    double shotCost(const Engine& e, const Shot& s, const Player& p, bool self) const {
        int dt = s.t1-e.tick;
        if (dt<0) return 0;
        int x = p.x, y = p.y, d = dist(p, s.x, s.y);
        int walkAt = firstMove(p);
        if (s.skill == SK_FIREBALL) {
            int m = man(x, y, s.x, s.y);
            if (m>1) return 0;
            bool direct = !m;
            bool ignite = dryFlame(e, x, y) && !e.burning(e.cell(x, y));
            bool gust = p.energy(WIND) >= R.cost[FIRE] && active(p, (dt/2)*2) && dt >= 0;
            double full = direct ? R.fire_hit_damage : 0;
            if (direct && p.wet <= dt+1 && p.burning <= 3 && ignite)
                full += p.energy(WATER) >= R.cost[WATER] ? 9 : 18;
            if (ignite) full += 3.0*min(8, max(1, walkAt-dt)) + (direct ? 6 : 1);
            if (walkAt>dt) return full*(gust ? (self ? .7 : .68) : .97);
            bool unsafe = false;
            int ways = 0;
            for (int j = 0; j<4; j++) {
                int a = x+DX[j], b = y+DY[j];
                if (!e.passable(a, b) || e.player_at(a, b) >= 0 || e.burning(e.cell(a, b))) continue;
                ways++;
                if (!dryFlame(e, a, b)) unsafe = true;
            }
            if (!ways) return .66*full;
            int moves = 1+(dt-walkAt)/R.move_ticks;
            if (self) {
                if (!direct) return ignite ? (dt >= 2 ? 1. : 2.) : .1;
                return (moves >= 2 ? 2.45 : unsafe ? 3. : 6.5)+(dt<2 ? 1 : 0);
            }
            double stand = direct ? (dt <= 1 ? .28 : dt <= 3 ? .21 : .12) : .13;
            if (p.chan_el >= 0 || p.charging) stand += .1;
            if (p.seat != me) stand = clamp(stand+.66*mem.habits[p.seat].dodgeBias(), .04, .82);
            if (!direct) return full*stand;
            double hurt = stand*full+(!unsafe ? (moves >= 2 ? 1.9 : 4.7) : .8);
            return hurt*(gust ? .78 : 1);
        }
        if (s.skill == SK_STRIKE) {
            bool water = e.is_water(s.x, s.y);
            bool hit = d == 0;
            if (water && !hit && e.is_water(x, y)) {
                auto comp = e.water_component(s.x, s.y);
                hit = find(comp.begin(), comp.end(), e.idx(x, y)) != comp.end();
            }
            const auto& caster = e.players[s.owner];
            int waterCan = caster.energy(WATER);
            if (dt >= 2 && waterCan >= 5 && waterCan<R.rain_cost && e.source_near(WATER, caster.x, caster.y))
                waterCan += dt-(caster.chan_el == WATER ? 0 : 1);
            int steps = (firstMove(caster)<dt && dt >= 2) ? 1 : 0;
            bool rain = caster.alive && waterCan >= R.rain_cost && active(caster, dt)
                 && dist(caster, s.x, s.y) <= R.rain_range+1+steps && d <= 2 && dist(caster, x, y) <= R.rain_range+1+steps
                 && (e.is_water(x, y) || (e.icy_ground(e.cell(x, y).t) && !e.cell(x, y).ice)) &&
                (water || (e.icy_ground(e.cell(s.x, s.y).t) && !e.cell(s.x, s.y).ice));
            if (self) return lightningRisk(e, s, p, rain);
            if (hit && walkAt>dt) return (water ? 44 : 34);
            int options = 0;
            if (hit) for (int j = 0; j<4; j++) {
                int a = x+DX[j], b = y+DY[j];
                if (e.passable(a, b) && !e.burning(e.cell(a, b)) && e.player_at(a, b)<0 &&
                   (!water || !e.is_water(a, b))) options++;
            }
            if (rain && s.owner != p.seat) {
                if (cheb(caster.x, caster.y, s.x, s.y)>1) {
                    double chance = (d == 0 ? 25. : d == 1 ? 21. : 11.)*(dt>3 ? .86 : 1.);
                    if (e.is_water(caster.x, caster.y) && dist(caster, p) <= 4) chance *= .43;
                    if (p.energy(ICE)>0 && active(p, dt)) chance *= .82;
                    if (dist(caster, x, y)>R.rain_range+1) chance *= .7;
                    if (caster.energy(WATER)<R.rain_cost) chance *= .88;
                    return chance;
                }
            }
            if (!hit) return 0;
            double chance = (options == 0 ? (water ? .71 : .58) : (water ? .2 : .095));
            if (p.chan_el >= 0 || p.charging) chance += .035;
            if (p.seat != me) chance = clamp(chance+.66*mem.habits[p.seat].dodgeBias(), .035, .85);
            return (water ? 44 : 34)*chance;
        }
        if (s.skill == SK_SPEAR) {
            int at = -1;
            for (int k = s.pos+1; k <= s.len(); k++) {
                auto[u, v] = s.at(k);
                if (e.stops_beam(u, v)) return 0;
                int q = e.player_at(u, v);
                bool hit = q == p.seat && q != s.owner;
                if ((q >= 0 && q != s.owner) || k == s.len()) {
                    if (!hit && e.is_water(u, v) && e.is_water(x, y)) {
                        auto comp = e.water_component(u, v);
                        hit = find(comp.begin(), comp.end(), e.idx(x, y)) != comp.end();
                    }
                    if (hit) at = (k-1-s.pos)/max(1, s.speed);
                    break;
                }
            }
            if (at<0) return 0;
            double amt = s.dmg+(p.wet>at+1 || e.is_water(x, y) ? 5 : 0);
            if (walkAt>at) return amt;
            return self ? 3.0 : amt*((p.charging || p.chan_el >= 0) ? .34 : .17);
        }
        if (s.skill == SK_ICEBALL && d <= 1) return d ? 2 : walkAt>dt ? 12 : 5;
        if (self && s.skill == SK_WATERBALL && d <= 1) {
            bool canFreeze = false;
            for (auto& q : e.players) if (q.alive && q.team != p.team && q.energy(ICE)>0 && active(q, dt) &&
                dist(q, s.x, s.y) <= R.range[ICE]+1+dt/3) {canFreeze = true; break; }
            if (canFreeze) {
                if (d) return p.root>dt+2 ? .5 : 2.6;
                if (walkAt>dt) return R.ice_ball_damage+4.;
                return p.hp <= R.ice_ball_damage ? 9. : 3.;
            }
        }
        return 0;
    }

    double windCost(const Engine& e, const Tornado& t, const Player& p, bool self) const {
        int dt = t.next_move-e.tick;
        if (t.next_move >= t.end || dt<0) return 0;
        int u = t.x, v = t.y;
        if (t.heading != -1 && e.passable(u+DX[t.heading], v+DY[t.heading])) {
            u += DX[t.heading]; v += DY[t.heading];
        }
        int d = dist(p, u, v);
        if (self && t.owner != p.seat && e.players[t.owner].alive && e.players[t.owner].team != p.team &&
           e.players[t.owner].energy(WIND)>0 && dist(p, t.x, t.y) <= 2) {
            double worst = 0;
            for (int j = 0; j<4; j++) {
                int a = t.x+DX[j], b = t.y+DY[j];
                if (!e.passable(a, b) || dist(p, a, b)>1) continue;
                Tornado alt = t; alt.x = a; alt.y = b; alt.heading = j;
                int dest = e.throw_target(alt, p);
                double dmg = 5;
                if ((t.kind == TK_FIRE && !e.is_water(a, b)) || e.burning(e.cell(a, b))) dmg += p.wet>dt ? 4 : 14;
                if (dest >= 0 && p.root <= dt+1) {
                    if (e.cells[dest].t == PIT && p.pit_safe <= dt+1) dmg += R.pit_damage;
                    if (e.cells[dest].t == MAGMA) dmg += 20;
                }
                worst = max(worst, dmg);
            }
            if (d>1) return worst*(firstMove(p) <= dt ? .29 : .55);
        }
        if (d>1) return 0;
        bool flame = e.burning(e.cell(u, v)) || (!e.is_water(u, v) && t.kind == TK_FIRE);
        double loss = flame ? 6+(p.wet>dt+1 || p.burning ? 0 : 15) : t.kind == TK_STORM ? 10 : 4;
        if (p.root <= dt+1) {
            Tornado tmp = t; tmp.x = u; tmp.y = v;
            int z = e.throw_target(tmp, p);
            if (z >= 0) {
                auto& c = e.cells[z];
                if (c.t == PIT && p.pit_safe <= dt+1) loss += R.pit_damage;
                if (c.t == MAGMA) loss += 24;
                else if (c.burn>dt) loss += 7;
            } else loss += flame ? 6 : 2.4;
        }
        bool can = firstMove(p) <= dt;
        if (self && can) return min(13., loss*(d ? .39 : .67));
        return loss*(!can ? .98 : d ? .5 : .84);
    }

    // A heading persists. Plot the next few steps of our tornado, discounting
    // turns which require spending another action and another wind point.
    double chase(const Engine& e, const Player& p, const Tornado& t) const {
        int initial = t.next_move-e.tick;
        if (t.end <= t.next_move || initial<0) return 0;
        int gusts = p.energy(WIND);
        double best = 0;
        double guide = 0;
        if (!windPath.empty()) {
            int u = t.x, v = t.y;
            if (t.heading >= 0 && e.passable(u+DX[t.heading], v+DY[t.heading])) {
                u += DX[t.heading]; v += DY[t.heading];
            }
            int now = windPath[e.idx(t.x, t.y)];
            int later = windPath[e.idx(u, v)];
            bool flame = t.kind == TK_FIRE || e.burning(e.cell(t.x, t.y));
            if (now <= 26 && later <= 26) {
                if (now >= 5) {
                    guide = clamp(.95*(now-later), -4., 3.);
                    if (e.burning(e.cell(u, v)) && !flame) guide += 4.;
                    if (e.is_water(u, v) && flame) guide -= 6.;
                }
                if (flame) guide += max(1., 8.-.29*now);
                if (now <= 6) guide += 2;
                if (!gusts && !vent && now>6) guide -= 1.8;
            }
        }
        auto pursue = [&](auto && rec, int x, int y, int k, int heading, int level, int en, double tax)->void{
            if (level>3 || t.next_move+R.tornado_move*(level-1) >= t.end) return;
            for (int d = -1; d<4; d++) {
                bool turn = d != heading;
                if (turn && (d == -1 || !en || (level == 1 && initial <= 1))) continue;
                int u = x, v = y, hd = d;
                if (d >= 0 && e.passable(x+DX[d], y+DY[d])) {u += DX[d]; v += DY[d]; }
                else if (turn) continue;
                else hd = -1;
                auto& cell = e.cell(u, v);
                int kind = e.burning(cell) ? TK_FIRE : e.is_water(cell) ? TK_WATER : k;
                double attr = 0;
                for (const auto& q : e.players) if (q.alive) {
                    int dist1 = dist(q, u, v);
                    if (dist1>2) continue;
                    bool ally = q.team == p.team;
                    int manh = man(q.x, q.y, u, v);
                    if (dist1>1) {
                        if (!ally) attr = max(attr, (kind == TK_FIRE ? 7. : 3.)-.5*manh);
                        continue;
                    }
                    double v0 = kind == TK_FIRE ? (q.wet>1 || q.burning>0 ? 10. : 19.) : 6.4;
                    if (q.hp <= 10) v0 += 5;
                    if (q.root <= 1 && q.pit_safe <= 1 && pit[e.idx(q.x, q.y)]) {
                        Tornado nt = t; nt.x = u; nt.y = v; nt.heading = hd;
                        int pos = e.throw_target(nt, q);
                        if (pos >= 0 && e.cells[pos].t == PIT) v0 += 24;
                    }
                    if (q.charging || q.chan_el >= 0) v0 += 1.2;
                    if (dist1 == 0) v0 += 2.5;
                    attr += ally ? -v0*1.6 : v0;
                }
                double fee = tax+(turn ? 1.8 : 0);
                if (kind == TK_FIRE) attr += 2;
                if (level>1) attr *= level == 2 ? .61 : .38;
                best = max(best, attr-fee);
                if (level<3 && attr >= -5) rec(rec, u, v, kind, hd, level+1, en-turn, fee);
            }
        };
        pursue(pursue, t.x, t.y, t.kind, t.heading, 1, gusts, 0.);
        return best+guide;
    }

    // Risks and possible follow-up attacks at the next decision.
    double posture(const Engine& e, const Player& p, bool cheap) const {
        if (!p.alive) return 0;
        int x = p.x, y = p.y;
        bool free = firstMove(p) == 0;
        bool casting = active(p);
        bool fire = p.energy(FIRE)>0, jet = p.energy(WATER) >= R.jet_cost;
        bool exposed = p.pit_safe <= 1 && p.root <= 1 && pit[e.idx(x, y)];
        double threat = 0, aim = 0, second = 0;
        int count = 0;
        for (auto& q : e.players) if (q.alive && q.team != p.team) {
            int d = dist(p, q);
            if (d>7) continue;
            double danger = 0, gain = 0;
            bool ready = active(q), slow = firstMove(q)>0;
            bool flames = q.energy(FIRE)>0, gun = q.energy(WATER) >= R.jet_cost;
            int dir = ray(e, q.x, q.y, x, y, R.jet_range, true);
            if (d <= 5 && q.stun <= 1) count++;
            if (ready) {
                if (dir >= 0 && d <= R.flame_range && flames && p.burning<4 && !e.is_water(x, y)) {
                    double val = p.wet>1 && q.energy(FIRE) == 1 ? 4 : 20;
                    if (casting && (jet || p.energy(WIND) >= 2)) val *= .62;
                    danger = max(danger, val*(free ? .21 : .8));
                }
                if (dir >= 0 && gun) {
                    double jetD = 3+(p.root>1 ? 0 : pushedDanger(e, x, y, DX[dir], DY[dir], R.jet_push, p.pit_safe <= 1));
                    if (q.charge >= R.spear_min) jetD += R.spear_damage(q.charge)+4;
                    danger = max(danger, jetD*(free ? .23 : .77));
                }
                if (d <= 1 && q.energy(FIRE) >= R.cost[FIRE]) danger = max(danger, free ? 5. : walk(p)>2 ? 17. : 9.);
                int wq = q.energy(WIND);
                if (exposed && wq >= R.cost[WIND] && d <= 5) danger = max(danger, free ? 12. : 30.);
                if (wq>0 && p.root <= 1 && d <= R.gust_radius(min(wq, R.gust_max))) {
                    int val = pushedDanger(e, x, y, dxs(x-q.x), dxs(y-q.y), R.gust_radius(min(wq, R.gust_max))+1-d, p.pit_safe <= 1);
                    danger = max(danger, val*(free ? .28 : .65));
                }
                if (q.charge >= R.spear_min && d <= R.spear_speed(q.charge)) danger = max(danger, walk(p)>2 ? 18. : 6.);
                if (d <= R.chain_range && q.energy(BOLT) >= R.chain_cost)
                    danger = max(danger, (p.wet>1 ? 3.5 : 2.)+(d <= 4 ? 1. : 0.));
                if (d <= 3 && q.energy(FIRE)>0) danger += .6*(4-d);
            }
            if (q.energy(WIND) >= R.cost[WIND] && d <= 6 && exposed && q.cd <= 3) danger += 5;
            if (q.energy(FIRE) >= 4 && d <= 4 && q.cd <= 3 && !free) danger += 1;
            if (ready && !free && q.energy(FIRE) >= R.cost[FIRE] && p.energy(WATER)<2 && p.burning == 0){
                if (d <= 3) danger += 2.4;
                if (d == 2 && walk(p) >= 3) danger += 8.;
            }
            if (ready && q.energy(BOLT) >= R.chain_cost && p.hp <= R.chain_damage && d <= R.chain_range)
                danger = max(danger, d == R.chain_range && free ? 10. : 28.);
            if (q.energy(BOLT) >= R.chain_cost && ready && d <= R.chain_range && e.source_near(BOLT, q.x, q.y)) {
                danger += 2.1;
                if (p.hp <= R.chain_damage+2 || p.wet>1) danger += 2.6;
            }
            if (d <= R.range[ICE] && ready && q.energy(ICE)>0 && p.root <= 1 &&
                  (!free || p.wet>1) && (q.energy(FIRE) >= 4 || q.energy(BOLT) >= 4 || foes >= 3)) {
                danger += foes>2 ? 2.45 : .9;
            }
            if (casting && dir >= 0) {
                if (fire && d <= R.flame_range && q.burning <= 3 && !e.is_water(q.x, q.y)) {
                    gain = (ready && gun ? 1.8 : slow ? 8. : 4.);
                }
                if (jet) {
                    double val = q.root>1 ? 0 : pushedDanger(e, q.x, q.y, -DX[dir], -DY[dir], R.jet_push, q.pit_safe <= 1);
                    gain = max(gain, (val+3)*(slow ? .52 : .18));
                }
            }
            if (casting && d <= R.chain_range && p.energy(BOLT) >= R.chain_cost) {
                gain = max(gain, d <= 4 ? 2.35 : 1.55);
                if (q.hp <= R.chain_damage && !e.is_water(x, y)) gain = max(gain, d<5 ? 16. : 9.);
            }
            if (casting && d <= 4 && p.energy(WIND) >= R.cost[WIND] && q.pit_safe <= 1 && pit[e.idx(q.x, q.y)]) gain = max(gain, slow ? 11. : 5.);
            if (casting && d <= 3 && p.energy(FIRE) >= 4 && q.root >= d+2) gain = max(gain, 8.);
            if (danger>threat) {second = threat; threat = danger; } else second = max(second, danger);
            aim = max(aim, gain);
        }
        double val = aim-threat-.5*second;
        if (count>1) val -= (count-1)*(foes >= 4 ? 4.7 : 2.6);
        if (foes >= 4 && E.tick<90) {
            double heat = 0;
            for (auto& q : e.players) if (q.team != p.team && q.alive) {
                int d = dist(q, p);
                if (d <= 7) heat += .45*min(5, 8-d)+.15*(q.energy(BOLT) >= 4);
            }
            val -= max(0., heat-1.6)*2.1;
        }
        if (!cheap) {
            if (e.is_water(x, y)) {
                if (count) val -= 1.4;
                for (auto& q : e.players) if (q.alive && q.team != p.team && q.energy(BOLT) >= 4 && dist(q, p) <= 8) {
                    val -= walk(p)>2 ? 4. : 2.;
                    break;
                }
            }
            int i = e.idx(x, y);
            if (!hotAt.empty() && !e.burning(e.cell(x, y)) && hotAt[i] >= e.tick && hotAt[i]<e.tick+5) {
                int etaFire = hotAt[i]-e.tick;
                if (firstMove(p)>etaFire) val -= 3.5*(firstMove(p)-etaFire);
                else val -= etaFire <= 1 ? 1.8 : .75;
            }
            if (ring[i] <= 18 && ring[i] >= 0) val -= min(31., (19-ring[i])*1.9);
            if (e.cell(x, y).t == MAGMA) val -= withdrawing && leaveBy[here] <= 0 ? 11 : 28;
            if (withdrawing && escape[i]<1000 && escape[here]<1000) {
                int gain = escape[here]-escape[i];
                val += clamp(double(gain), -36., 42.);
                if (gain>0 && leaveBy[here] <= 5) val += 9;
                if (gain>0 && leaveBy[here] <= 0 && p.hp>45 && escape[here] <= 103) val += 35;
                if (gain>0 && leaveBy[here] >= 0 && leaveBy[here] <= 24) val += 4;
            }
            if (exposed && count) val -= 1.;
            for (auto& t : e.tornadoes) {
                if (e.players[t.owner].team == p.team || t.end-e.tick <= 3) continue;
                int dr = dist(p, t.x, t.y);
                if (dr>3) continue;
                bool canTurn = e.players[t.owner].alive && e.players[t.owner].energy(WIND)>0;
                bool hot = t.kind == TK_FIRE || e.burning(e.cell(t.x, t.y));
                if (dr <= 1) {
                    int paths = 0;
                    for (int d = 0; d<4; d++) {
                        int u = x+DX[d], v = y+DY[d];
                        if (e.passable(u, v) && !e.burning(e.cell(u, v)) && cheb(t.x, t.y, u, v)>1) paths++;
                    }
                    val -= paths == 0 ? 4. : 1.3;
                    if (hot || exposed) val -= 2.;
                } else if (canTurn && dr == 2) {
                    val -= hot || exposed ? 3. : 1.;
                }
            }
            if (count && foes >= 3 && p.root>1) val -= min(6., p.root*.65);
            if (grouped) {
                val -= max(0., focus[i]-.55)*4.9;
                if (exposed && count) val -= 2.;
            }
            if (e.is_water(x, y)) {
                int stepAway = 4;
                for (int d = 0; d<4; d++) {
                    int u = x+DX[d], v = y+DY[d];
                    if (e.passable(u, v) && !e.burning(e.cell(u, v)) && !e.is_water(u, v) && e.player_at(u, v)<0) stepAway--;
                }
                double exposure = 0;
                for (auto& q : e.players) if (q.alive && q.team != p.team && dist(p, q) <= 8) {
                    if (q.energy(BOLT) >= 4 || q.charge>0) exposure += .85;
                    if (q.energy(WATER) >= 2 && p.energy(BOLT) >= 4) exposure += .48;
                }
                val -= max(0, stepAway-1)*min(3., exposure);
                if (stepAway >= 3 && exposure>.5 && p.energy(ICE) == 0) val -= 2.2;
                if (antiRain && p.energy(ICE) == 0 && exposure>.5) val -= 1.7;
                for (auto& s : e.shots) if (s.skill == SK_STRIKE && s.owner == p.seat) {
                    int distWet = dist(p, s.x, s.y);
                    if (distWet>1) {
                        for (int z : e.water_component(x, y)) distWet = min(distWet, cheb(s.x, s.y, z%w, z/w));
                    }
                    if (distWet <= 2) val -= distWet <= 1 ? 14 : 7;
                }
            }
        }
        return val;
    }

    double actionValue(const Engine& e, const Player& p, const Action& a, bool cheap) const {
        const auto& before = E.players[p.seat];
        int k = a.k;
        double val = 0;
        if (k == MOVE && (p.x != before.x || p.y != before.y)) {
            if (!cheap) {
                int after = e.idx(p.x, p.y);
                double change = plan.toGoal[here]-plan.toGoal[after];
                if (!withdrawing && after == plan.dest) change = max(3., change);
                change = clamp(change, -4., 3.2);
                val += plan.pace*change/3.;
                if (after == mem.last && E.tick-mem.lastChange <= 4) val -= 1.75;
                if (E.tick-mem.visited[after]<14) val -= .6;
                if (E.tick-mem.lastChange>12 && change>0) val += 1.25;
                if (change>0 && mem.stalled>1 && here != center) val += min(7., mem.stalled*1.25);
                if (plan.dest == center && here == center && eta <= 6) val -= 8.;
                if (grouped && eta>10 && plan.el<0 && focus[after]>1.4) val -= 1.5;
            } else {
                int delta = man(before.x, before.y, ox, oy)-man(p.x, p.y, ox, oy);
                val += delta*.7+.4;
            }
        }
        if (!cheap && !plan.urgent && vent && liveWind>5 && !e.source_near(WIND, p.x, p.y) && foes>1) val -= 1.9;
        if (!cheap && p.x == ox && p.y == oy && eta <= 8) val += eta <= 4 ? 11 : 4;
        if (!cheap && orbRunner >= 0 && orbRunner != me && eta <= 12 && dist(E.players[orbRunner], ox, oy) <= 2) {
            if (p.x == ox && p.y == oy && here != center) val -= 24;
            if (dist(p, ox, oy) == 1) val -= 2;
        }
        if (!cheap && eta <= 2 && here == center && k == DRAW && before.find_slot(a.a)<0 && before.nslots<R.slot_cap) val += 5.;
        if (!cheap && plan.urgent && eta>0 && eta <= 12 && here != center && k != MOVE && walk(before) <= 2 &&
                plan.toGoal[here] >= eta-1 && E.player_at(ox, oy)<0) val -= 2.5;
        if (eta>0 && eta <= 12 && !cheap) {
            for (int i : enemies) {
                auto& q = e.players[i]; auto& r = E.players[i];
                int r0 = man(r.x, r.y, ox, oy), r1 = man(q.x, q.y, ox, oy);
                if (r0>5 || !q.alive) continue;
                double beforeETA = max(firstMove(r), 0)+max(0, r0-1)*3;
                double afterETA = firstMove(q)+max(0, r1-1)*3;
                if (r1 == 0) val -= eta <= 6 ? 8 : 3;
                if (r0 == 0 && r1>0) val += eta <= 4 ? 15 : 6;
                if (r1>0 && beforeETA <= eta && afterETA+2>eta && (r1>r0 || q.root>r.root || q.stun>r.stun))
                    val += foes == 1 ? 10 : 4;
            }
        }
        if (!cheap && here == center && eta <= 5 && (p.x != ox || p.y != oy)) val -= 7;
        if (!cheap && (k == DRAW || k == IDLE) && (p.chan_el != -1 || before.chan_el != -1 || k == DRAW)) {
            int el = k == DRAW ? a.a : before.chan_el;
            if (el >= 0) {
                val += plan.drawPri[el];
                if (p.energy(el) <= before.energy(el)) val -= 4;
                if (el == BOLT && p.energy(BOLT) >= R.chain_cost && before.energy(BOLT)<R.chain_cost) val += 2.1;
                if (el == FIRE && before.energy(el)<4 && p.energy(el) >= 4) val += 1;
                if (el == WATER && before.energy(el)<8 && p.energy(el) >= 8 && p.energy(BOLT) >= 4) val += 1.2;
                if (el == WIND && before.energy(el)<6 && p.energy(el) >= 6) val += 1.75;
            }
        }
        if (!cheap && waterAtRisk() && p.energy(WATER) >= before.energy(WATER) &&
            p.find_slot(BOLT)<0 && e.source_near(BOLT, p.x, p.y)){
            if (p.nslots<R.slot_cap) val += 11.5;
            else if (p.slot_el[p.nslots-1] != WATER && k == DRAW &&
                     p.energy(p.slot_el[p.nslots-1]) <= 8) val += 8.;
        }
        if (k<SKILL_COUNT) {
            int el = skill_el(k);
            int spent = before.energy(el)-p.energy(el);
            bool refill = E.source_near(el, before.x, before.y) || (!cheap && plan.urgent && eta<7 && p.energy(el)>0);
            if (k != SK_SPEAR) val -= max(0, spent)*(refill ? .12 : .35);
            if (k != SK_FLAME && k != SK_JET && k != SK_STEER) val -= 1.75;
            if (k == SK_FREEZE) {
                val -= 1.6;
                if (!cheap && antiRain && before.energy(ICE) == 1 && p.root <= 1 && E.shots.empty()) val -= 7;
                if (!cheap && shouldFreeIce() && p.energy(ICE) == 0) val += 8;
                if (a.n == 1) {
                    double setup = 0;
                    for (auto& q : e.players) if (q.alive && q.team != p.team && q.root >= 8 && E.players[q.seat].root <= 3) {
                        double gain = iceSetup(e, p, q);
                        if (q.root>6 && p.energy(FIRE)>0 && ray(e, p.x, p.y, q.x, q.y, R.flame_range, true) >= 0) gain = max(gain, 4.);
                        if (foes>1 && q.hp<38) gain += 1.2;
                        setup = max(setup, gain);
                    }
                    val += setup*.58;
                }
            }
            if (k == SK_RAIN && p.dealt == before.dealt && before.burning <= 1) val -= 6;
            if (k == SK_RAIN && e.is_water(p.x, p.y) && !e.burning(E.cell(p.x, p.y))) val -= 1.5;
            if (k == SK_RAIN && !cheap && p.dealt>before.dealt) {
                // If possible cover all four immediate escapes, not just
                // the observed position of the target.
                for (auto& q : E.players) if (q.alive && q.team != p.team && dist(q, a.a, a.b) <= 1) {
                    if (q.x == a.a && q.y == a.b) val += firstMove(q) == 0 ? 4. : .8;
                    else if (firstMove(q) == 0) {
                        for (int d = 0; d<4; d++) {
                            int x = q.x+DX[d], y = q.y+DY[d];
                            if (E.passable(x, y) && !E.burning(E.cell(x, y)) && cheb(x, y, a.a, a.b) <= 1) val += .45;
                        }
                    }
                }
            }
            if (k == SK_STEER) {
                val -= .3;
                for (auto& t : E.tornadoes) if (t.owner == p.seat) {
                    if (a.a == t.heading && t.end-E.tick>5) val -= 1.5;
                    if (!cheap && !windPath.empty() && t.next_move<E.tick+2 && e.passable(t.x+DX[a.a], t.y+DY[a.a])) {
                        int old = windPath[E.idx(t.x, t.y)], next = windPath[E.idx(t.x+DX[a.a], t.y+DY[a.a])];
                        if (old>4 && old <= 25 && next<old && a.a != t.heading) val += vent ? 2. : 1.3;
                    }
                }
                for (auto& t : E.tornadoes) if (t.owner == p.seat && t.next_move>E.tick+1) val -= 2.;
            }
            if (k == SK_SHIELD) val -= .8;
            if (k == SK_GUST && !cheap) {
                for (auto& t : E.tornadoes) if (E.players[t.owner].team != p.team &&
                       t.end>E.tick+3 && dist(before, t.x, t.y) <= R.gust_radius(a.a)) {
                    bool gone = true;
                    for (auto& after : e.tornadoes) if (after.id == t.id) {gone = false; break; }
                    if (gone) {
                        val += dist(before, t.x, t.y) <= 2 ? 4. : 1.;
                        if (t.kind == TK_FIRE || pit[here]) val += 3;
                        if (t.end-E.tick >= 18) val += 1.2;
                    }
                }
            }
            if (k == SK_FIREBALL && p.energy(WIND) >= R.cost[WIND]) val += .85;
            if (k == SK_FIREBALL && dist(p, a.a, a.b) >= 5 && before.energy(FIRE) <= 4 && !refill) val -= 1.9;
            if (k == SK_STRIKE) {
                if (before.energy(WATER) >= R.rain_cost && dist(before, a.a, a.b)>1) val += 2.;
                if (dist(before, a.a, a.b) <= 1) val -= 4;
                if (!cheap && before.energy(WATER)<R.rain_cost && !E.is_water(a.a, a.b) &&
                   !(before.energy(WATER) >= 5 && E.source_near(WATER, before.x, before.y))) {
                    if (before.energy(BOLT) <= 7 && !E.source_near(BOLT, before.x, before.y)) val -= 3;
                    if (plan.el == WATER) val -= 2.4;
                }
            }
            if (k == SK_TORNADO) {
                if (e.burning(e.cell(a.a, a.b))) val += 3.2;
                if (p.energy(WIND) >= R.steer_cost) val += 1.45;
                if (!cheap && vent && !liveWind) val += 1.35;
                if (!cheap && liveWind >= 8 && before.energy(WIND) <= 10) val -= 2.2;
            }
            if (!cheap && (k == SK_FIREBALL || k == SK_STRIKE || k == SK_FREEZE)) {
                for (int id : enemies) {
                    auto& q = E.players[id];
                    auto& history = mem.habits[id];
                    if (history.direction<0 || E.tick-history.lastStep>4 || firstMove(q)>2) continue;
                    if (q.x+DX[history.direction] != a.a || q.y+DY[history.direction] != a.b) continue;
                    double bonus = min(4., (2+history.straight)*history.mobility());
                    if (k == SK_STRIKE && before.energy(WATER) >= R.rain_cost) bonus += 1.15;
                    val += bonus; break;
                }
            }
            if (k == SK_CHAIN) val += 2.1;
            if (k == SK_CHAIN && p.dealt <= before.dealt) val -= 3.;
            if (!cheap && k == SK_STRIKE && eta == R.bolt_delay && a.a == ox && a.b == oy) {
                for (int id : enemies) if (dist(E.players[id], ox, oy) <= 2) {val += 7; break; }
            }
            if (!cheap && k == SK_FLAME && e.source_near(FIRE, p.x, p.y)) {
                if (before.energy(FIRE)<4 && !E.source_near(FIRE, p.x, p.y)) val += vent ? 4.7 : 2.1;
                if (before.energy(WIND) >= 6 && !liveWind && !windPath.empty() && closest <= 9) {
                    int lead = 0;
                    for (int i = 1; i <= R.flame_range; i++) {
                        int x = p.x+i*DX[a.a], y = p.y+i*DY[a.a];
                        if (e.stops_beam(x, y)) break;
                        if (i>1 && e.cell(x, y).burn && !E.cell(x, y).burn) {
                            lead = max(lead, windPath[here]-windPath[e.idx(x, y)]);
                        }
                    }
                    if (lead >= 2 && lead <= 7) val += lead*.78;
                }
            }
            if (k == SK_FLAME && p.energy(FIRE) == 0) val -= .45;
            if (k == SK_JET && before.charge == 0) val -= .38;
            if (!cheap && k == SK_JET && before.energy(WATER) >= R.rain_cost && p.energy(WATER)<R.rain_cost && before.energy(BOLT) >= 4) val -= 1.5;
            if (k == SK_JET && !cheap && before.energy(BOLT) >= 4 && before.energy(WATER)<R.rain_cost &&
               !E.source_near(WATER, before.x, before.y) && e.source_near(WATER, p.x, p.y)) {
                val += 2.45;
                if (E.tick<28 && closest >= 6) val += 1.2;
                if (E.source_near(BOLT, before.x, before.y) && eta>12 && closest>3) val += 2.65;
                if (eta<18 && plan.urgent) val -= 2.;
            }
            if (k == SK_JET && p.burning>0 && e.is_water(p.x+DX[a.a], p.y+DY[a.a])) val += 3;
            if (spent>0 && !p.energy(el) && !cheap && eta<17 && eta>1 && plan.urgent && el != ICE) val -= el == BOLT || el == WIND ? 6. : 3.;
        }
        if (before.charging && !p.charging && k != SK_SPEAR && k != SK_JET) val -= .67*before.charge;
        if (before.charging && k == SK_SPEAR) {
            for (auto& q : E.players) if (q.alive && q.team != before.team && q.root>1) {
                int d = dist(before, q);
                if (d <= R.spear_range(before.charge) && q.root>(d+R.spear_speed(before.charge)-1)/R.spear_speed(before.charge)) {
                    val += 1.7;
                    break;
                }
            }
        }
        if ((k == CHARGE || k == IDLE) && p.charging) {
            int c = p.charge;
            double power = -.4;
            for (const auto& q : e.players) if (q.alive && q.team != p.team) {
                int d = dist(q, p);
                if (d>R.spear_range(c+min(2, p.energy(BOLT)))) continue;
                int speed = R.spear_speed(c);
                int delay = (d+speed-1)/speed;
                bool wet = e.is_water(q.x, q.y);
                double gain = 0;
                if (d <= 3) gain = 1.6;
                if (q.root>delay+1 || q.move_cd>delay+1) gain = 5.3;
                if (wet) gain = max(gain, 4.);
                if (p.energy(WATER) >= R.jet_cost && ray(e, p.x, p.y, q.x, q.y, R.jet_range, true) >= 0) gain = max(gain, 4.2);
                if (before.energy(BOLT) >= R.chain_cost && !before.charging) gain -= 4;
                if (!before.charging && q.root <= 2 && !wet && walk(q) <= 2) gain -= 1.5;
                if (q.energy(WIND) >= c && active(q) && d <= 2) gain -= 1;
                if (gain>0) power = max(power, gain+(p.energy(BOLT) ? 1 : 0));
            }
            for (auto& q : e.players) if (q.alive && q.team != p.team && q.root >= 4) {
                int left = max(0, p.cd-1);
                int ready = min(R.spear_max, c+min(left, p.energy(BOLT)));
                int hit = left+(dist(p, q)+R.spear_speed(ready)-1)/R.spear_speed(ready);
                if (hit<q.root && dist(p, q) <= R.spear_range(ready))
                    power = max(power, iceSetup(e, p, q)+1.7);
            }
            if (c <= before.charge) power = min(0., power);
            if (!cheap && plan.urgent && p.energy(BOLT)<1 && eta>1) power -= 4;
            if (!cheap && grouped && before.energy(BOLT) >= R.chain_cost && !before.charging) power -= 3;
            if (!cheap && !before.charging && before.energy(BOLT) == 4 && before.energy(WATER) >= R.rain_cost) power -= 3;
            val += power;
        }
        return val;
    }

    // 用同一份决策前状态比较候选。第二轮搜索中 initial 指向第一步执行后的状态，
    // 从而保留第一步的行动成本，同时按两个回合的总掉血和剩余威胁估值。
    double evaluate(const Engine& e, int id, Action a, bool cheap, const Engine* initial = nullptr) const {
        const Player& p = e.players[id], &b = E.players[id];
        bool duel = foes == 1 || E.players.size() == 2;
        double selfWeight = duel ? 1.06 : (grouped ? 1.75 : 1.38);
        double val = 0, own = 0;
        if (e.finished && e.R.team_count == 2) {
            val += e.ranking()[0] == p.team ? 250 : -250;
        }
        val += (p.kills-b.kills)*(duel ? 34 : 65);
        for (const auto& q : e.players) {
            auto& prev = E.players[q.seat];
            if (!prev.alive) continue;
            bool team = q.team == p.team, self = q.seat == id;
            double hurt = prev.hp-q.hp;
            if (self && !cheap) own -= q.self_dmg*.19;
            if (!q.alive) {
                if (self) hurt += duel ? 87 : 80;
                else if (team) hurt += 50;
                else hurt += duel ? 60 : 8;
            } else {
                double rem = condition(e, q), later = 0;
                for (auto& s : e.shots) {
                    double x = shotCost(e, s, q, team);
                    if (!team && s.owner != id && !duel) x *= .35;
                    later += x;
                }
                for (auto& t : e.tornadoes) {
                    double x = windCost(e, t, q, team);
                    if (!team && t.owner != id && !duel) x *= .3;
                    later += x;
                }
                if (self && q.hp <= later+.55*rem) later += min(26., (later+.55*rem)*.65);
                if (!team && q.hp <= later+.55*rem && q.hp>0) later += min(18., (later+.55*rem)*.52);
                hurt += rem+later;
                if (!team && prev.charging && !q.charging && q.stun>1) hurt += prev.charge*.65;
                if (!team && !duel && q.last_enemy == id && prev.last_enemy != id) {
                    if (q.hp <= 22) hurt += 3;
                    if (e.cell(q.x, q.y).t == MAGMA || q.hp <= later+.55*rem) hurt += 6;
                }
                if (!team && prev.chan_el >= 0 && q.chan_el == -1 && q.energy(prev.chan_el)<R.energy_cap) hurt += 1.35;
            }
            if (self) own -= hurt*selfWeight;
            else if (team) val -= hurt*1.04;
            else {
                double wgt = 1;
                if (!duel) {
                    int done = e.dmg_to[q.seat*e.players.size()+id]-E.dmg_to[q.seat*e.players.size()+id];
                    wgt = prev.hp <= 26 ? 1.12 : .84;
                    if (done>0 && prev.hp <= 40 && q.alive) val += min(4., done*.26);
                    if (hurt>0 && prev.hp>q.hp) val -= .75*max(0, prev.hp-q.hp-done);
                    if (done>0 && q.hp <= 18 && q.alive) val += min(7., done*.55);
                }
                val += wgt*hurt;
            }
        }
        if (p.alive) {
            own += posture(e, p, cheap)*.79;
            if (initial) own += actionValue(*initial, initial->players[id], a, cheap);
            else own += actionValue(e, p, a, cheap);
            if (!cheap) {
                for (auto& t : e.tornadoes) if (t.owner == id) own += chase(e, p, t)*.73;
            }
        }
        return val+own;
    }
    struct Scenario {
        vector<Value> moves;
        double prob = 0;
    };
    // 对有机会干预当前战斗的每名对手，分别试算一次行动，再组合为同时行动的假设。
    vector<Scenario> predict(clock_t outer) {
        int cnt = E.players.size();
        vector<Value> idle(cnt, player::idle());
        vector<Scenario> out;
        vector<Value> likely = idle, mobile = idle, alt = idle;
        bool first = false, second = false, third = false;
        for (int id : enemies) {
            auto& p = E.players[id];
            if (dist(p, M)>7 && !E.has_tornado(id)) continue;
            if (p.stun>1) continue;
            if (elapsed(start)>4.8 || elapsed(outer)>12.5) break;
            auto choicesQ = choices(id, true);
            double best = -INF, other = -INF, step = -INF, nil = 0;
            Action top, next, move;
            Engine t;
            for (auto& a : choicesQ) {
                idle[id] = a.json();
                t = E; t.turn(idle);
                double v = evaluate(t, id, a, true);
                auto& history = mem.habits[id];
                if (a.k == MOVE && history.direction >= 0) {
                    v += (history.mobility()-.58)*3;
                    if (E.tick-history.lastStep <= 5) {
                        if (a.a == history.direction) v += min(2.6, .65*history.straight);
                        else if (a.a == (history.direction+2)%4) v -= .7;
                    }
                }
                if (a.k == IDLE && p.chan_el >= 0 && p.energy(p.chan_el)<8) v += 1.5;
                if (a.k == SK_RAIN && history.rain>0) v += 1.;
                if (a.k == IDLE) nil = v;
                if (a.k == MOVE && v>step) {move = a; step = v; }
                if (v>best) {next = top; other = best; top = a; best = v; }
                else if (v>other && a.k != top.k) {next = a; other = v; }
                if (elapsed(start)>5. || elapsed(outer)>12.8) break;
            }
            idle[id] = player::idle();
            if (best<nil+.15) top = {};
            if (step<nil-12 || best>step+38) move = top;
            if (other<best-13) next = top;
            likely[id] = top.json();
            mobile[id] = move.json();
            alt[id] = next.json();
            first|=top.k != IDLE;
            second|=!(move == top) && move.k != IDLE;
            third|=!(next == top) && next.k != IDLE;
        }
        if (first) out.push_back({likely, .52});
        out.push_back({idle, first ? .22 : .68});
        if (second) out.push_back({mobile, .18});
        if (third) out.push_back({alt, .10});
        return out;
    }

    // A second simultaneous decision. At each of the most promising
    // successors, re-evaluate the opponent's attacks and find a response
    // which works both against a counterattack and against a pause.
    double reply(const Engine& t, Action a, double original, bool& timeout) const {
        if (t.finished || !t.players[me].alive) return 0;
        Brain node(t, me);
        node.strategy(false);
        auto candidates = node.choices(me, false);
        if (elapsed(start)>10.0) {timeout = true; return 0; }
        auto response = node.predict(start);
        if (elapsed(start)>13.4) {timeout = true; return 0; }
        Engine next;
        double best = -1e30;
        int num = min(2, (int) response.size());
        for (Action b : candidates) {
            double score = 0, wt = 0;
            for (int j = 0; j<num; j++) {
                if (elapsed(start)>13.15) {timeout = true; return 0; }
                auto& s = response[j];
                s.moves[me] = b.json();
                next = t;
                next.turn(s.moves);
                double v = evaluate(next, me, a, false, &t);
                if (next.players[me].alive) v += .79*node.actionValue(next, next.players[me], b, false);
                score += v*s.prob; wt += s.prob;
            }
            best = max(best, score/wt);
            if (elapsed(start)>13.35) {timeout = true; return 0; }
        }
        // Terminal values should dominate tactical estimates only for
        // near-certain outcomes. Other branches still matter.
        return clamp(best-original, -64., 52.);
    }

    void refine(const vector<Action>& options, vector<Scenario>& scenarios,
                const vector<double>& scores, Action& best, double top) {
        if (elapsed(start)>5.5 || options.size()<2 || nearby>3) return;
        if (foes>4 && (nearby>2 || closest>6 || elapsed(start)>3.2)) return;
        if (withdrawing && leaveBy[here] <= 10 && closest>4) return;
        if (closest>6 && E.shots.empty() && E.tornadoes.empty() && eta>6) return;
        vector<int> order(options.size());
        iota(order.begin(), order.end(), 0);
        stable_sort(order.begin(), order.end(), [&](int a, int b) { return scores[a]>scores[b]; });
        int limit = foes>4 ? 3 : nearby >= 2 ? 4 : 6;
        // Keep at least one route out and one attacking alternative.
        vector<int> shortList;
        for (int cat : {0, 1, 2}) for (int idx : order) {
            int k = options[idx].k;
            if ((cat == 0 && k == MOVE) || (cat == 1 && k<MOVE) || (cat == 2 && k>MOVE)) {
                if (scores[idx] >= top-15) shortList.push_back(idx);
                break;
            }
        }
        for (int j : order) {
            if ((int) shortList.size() >= limit || scores[j]<top-12) break;
            if (find(shortList.begin(), shortList.end(), j) == shortList.end()) shortList.push_back(j);
        }
        if (shortList.size() <= 1) return;
        bool timeout = false;
        Action winner = best;
        double high = -1e30;
        for (int j : shortList) {
            auto& sc = scenarios[0];
            sc.moves[me] = options[j].json();
            Engine t = E; t.turn(sc.moves);
            double b = evaluate(t, me, options[j], false);
            double add = reply(t, options[j], b, timeout);
            if (timeout) return;
            double v = scores[j]+add*(foes == 1 ? .55 : foes <= 4 ? .39 : .32);
            if (v>high) {winner = options[j]; high = v; }
        }
        best = winner;
    }

    // 所有分支共用从本轮开始计的 CPU 时间。根据首轮结果筛选进入第二轮的候选。
    Action solve() {
        observe();
        strategy();
        auto options = choices(me, false);
        auto scenarios = predict(start);
        double top = -1e30;
        Action best;
        Engine t;
        vector<double> scores(options.size(), -INF);
        for (size_t j = 0; j<options.size(); j++) {
            auto a = options[j];
            double v = 0, weight = 0;
            bool complete = true;
            const Value chosen = a.json();
            for (auto& s : scenarios) {
                if (j>0 && elapsed(start)>13.4) {complete = false; break; }
                t = E;
                s.moves[me] = chosen;
                t.turn(s.moves);
                double r = evaluate(t, me, a, false);
                v += r*s.prob; weight += s.prob;
            }
            if (!complete) break;
            v /= weight;
            scores[j] = v;
            if (v>top) {top = v; best = a; }
            if (elapsed(start)>13.45) break;
        }
        refine(options, scenarios, scores, best, top);
        mem.dest = plan.dest; mem.el = plan.el;
        if (!mem.prev.empty()) {
            int before = E.idx(mem.prev[me].x, mem.prev[me].y);
            if (before != here) {mem.lastChange = E.tick; mem.last = before; }
        }
        if (best.k == IDLE && M.chan_el<0 && !M.charging && walk(M) <= 2) mem.stalled++;
        else if (best.k != IDLE) mem.stalled = 0;
        mem.visited[here] = E.tick;
        mem.prev = E.players;
        return best;
    }
};
}  // namespace

Value decide(const player::Game& g) {
    if (g.self().stun>1) return player::idle();
    return Brain(g.e, g.me).solve().json();
}
