#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include <emmintrin.h>

#include "player.hpp"
// ============================================================================================================
// Fast simulator: a lean, allocation-free port of elem::Engine (no events, no JSON). Verified bit for bit against it.
// ============================================================================================================
namespace fs {

constexpr int NC = 448;   // 21 x 21 = 441 cells, padded to a multiple of 16
constexpr int NW = 7;     // 64-bit words of a cell mask
constexpr int MAXP = 24;  // seats
constexpr int MAXSH = 64;

enum AK : uint8_t { K_IDLE = 0, K_MOVE, K_DRAW, K_CHARGE, K_CAST };
struct Act {
    uint8_t k = K_IDLE;
    int8_t s = 0;        // skill for K_CAST
    int8_t a = 0, b = 0; // dir / element / x, y / target seat
    int8_t p = 0;        // power
    bool operator==(const Act& o) const { return k == o.k && s == o.s && a == o.a && b == o.b && p == o.p; }
};
inline Act aIdle() { return Act{}; }
inline Act aMove(int d) { return Act{K_MOVE, 0, (int8_t)d, 0, 0}; }
inline Act aDraw(int e) { return Act{K_DRAW, 0, (int8_t)e, 0, 0}; }
inline Act aCharge() { return Act{K_CHARGE, 0, 0, 0, 0}; }
inline Act aCast(int s, int a, int b = 0, int p = 0) { return Act{K_CAST, (int8_t)s, (int8_t)a, (int8_t)b, (int8_t)p}; }

// ---- per game constants --------------------------------------------------------------------------------------
struct Glob {
    elem::Rules R;
    uint64_t seed = 0;
    int w = 0, h = 0, n = 0, nc = 0;
    int16_t nb[NC][4];
    uint8_t layer[NC];
    std::vector<int> layerCells[16];
    uint8_t srcStatic[5][NC];  // brazier / - / pylon / crystal / vent within reach
    uint8_t bzNear[NC];
    int8_t cx[NC], cy[NC];
    int16_t n9[NC][9];
    int8_t nn9[NC];
    bool ready = false;
};
static Glob G;

inline int IX(int x, int y) { return y * G.w + x; }
inline bool INS(int x, int y) { return (unsigned)x < (unsigned)G.w && (unsigned)y < (unsigned)G.h; }
inline int iabs(int a) { return a < 0 ? -a : a; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int imin(int a, int b) { return a < b ? a : b; }
inline int chb(int x0, int y0, int x1, int y1) { return imax(iabs(x0 - x1), iabs(y0 - y1)); }

constexpr unsigned PASSM = (1u << elem::FLOOR) | (1u << elem::GRASS) | (1u << elem::LAKE) | (1u << elem::ASH) | (1u << elem::MAGMA) | (1u << elem::RUBBLE);
constexpr unsigned ICYM = (1u << elem::FLOOR) | (1u << elem::GRASS) | (1u << elem::ASH) | (1u << elem::RUBBLE);
constexpr unsigned BEAMM = (1u << elem::WALL) | (1u << elem::WOOD) | (1u << elem::BRAZIER) | (1u << elem::PYLON) | (1u << elem::CRYSTAL) | (1u << elem::VENT) | (1u << elem::TOWER);
constexpr unsigned SOLIDM = (1u << elem::WALL) | (1u << elem::BRAZIER) | (1u << elem::PYLON) | (1u << elem::CRYSTAL) | (1u << elem::VENT);
constexpr unsigned FLAMM = (1u << elem::GRASS) | (1u << elem::WOOD) | (1u << elem::TOWER);

struct FP {
    int32_t last_enemy_tick;
    int32_t chan_start;
    int32_t dealt;
    int16_t hp;
    int16_t kills;
    int8_t x, y;
    uint8_t alive, team;
    int8_t nslots;
    int8_t sel[5];
    int8_t sen[5];
    uint8_t stun, cd, move_cd, root, wet, burning, pit_safe;
    int8_t burn_owner;
    int8_t chan_el;
    uint8_t charging, charge;
    int8_t spray_dir, spray_left;
    int8_t jet_dir, jet_charge, shield_dir;
    int8_t freeze_x, freeze_y, freeze_power;
    int8_t gust_power, tor_x, tor_y, steer_dir, rain_x, rain_y, chain_target, intent;
    int8_t last_enemy;
    int16_t died;

    int slot(int el) const {
        for (int i = 0; i < nslots; ++i)
            if (sel[i] == el) return i;
        return -1;
    }
    int en(int el) const {
        for (int i = 0; i < nslots; ++i)
            if (sel[i] == el) return sen[i];
        return 0;
    }
    void spend(int el, int a) {
        int i = slot(el);
        if (i >= 0) sen[i] = (int8_t)imax(0, sen[i] - a);
    }
    void clear_channels() {
        chan_el = -1;
        charging = 0;
        charge = 0;
        spray_left = 0;
        spray_dir = -1;
    }
};
struct FShot {
    int32_t t0, t1, id;
    int8_t el, owner, skill;
    int8_t x0, y0, x, y;
    int8_t pos, speed;
    int8_t dmg;
    std::pair<int, int> at(int k) const {
        int dx = x - x0, dy = y - y0, n = imax(iabs(dx), iabs(dy));
        if (n == 0 || k <= 0) return {x0, y0};
        if (k > n) k = n;
        return {x0 + elem::rdiv(k * dx, n), y0 + elem::rdiv(k * dy, n)};
    }
    int len() const { return chb(x0, y0, x, y); }
};
struct FTor {
    int32_t t0, end, next_move, id;
    int8_t owner, x, y, kind, heading;
};
struct FRain {
    int32_t end;
    int8_t owner, x, y;
};
struct FBar {
    int32_t end;
    int8_t owner, x, y, r, power;
};
struct FTow {
    int16_t i, hp;
    int8_t by, fx, fy;
};
struct FHit {
    int8_t v, a;
    int16_t amt;
    uint8_t stun;
};

static uint8_t g_seen[NC];
static int16_t g_comp[NC];

struct Sim {
    alignas(16) uint8_t t[NC], burn[NC], age[NC], puddle[NC], ice[NC], wall[NC];
    int8_t owner[NC], occ[NC];
    uint64_t burnM[NW], iwM[NW], fuelM[NW];  // fuelM: superset of the grass and wood cells
    int32_t tick, ring_layer, orb_next, next_id;
    uint8_t orb_here, finished, anyPud;
    int8_t n, ntow, nsh, ntr, nrn, nbr, nteams, left;
    int8_t outOrder[MAXP];
    int8_t nout;
    int8_t aliveT[MAXP];
    FTow tow[16];
    FP p[MAXP];
    FShot sh[MAXSH];
    FTor tr[MAXP];
    FRain rn[MAXP];
    FBar br[MAXP];
    // per tick scratch (not copied)
    FHit hits[160];
    int nh;
    uint64_t freshM[NW];

    void copyFrom(const Sim& o) {
        std::memcpy(static_cast<void*>(this), &o, offsetof(Sim, p));
        std::memcpy(p, o.p, sizeof(FP) * (size_t)o.n);
        if (o.nsh) std::memcpy(sh, o.sh, sizeof(FShot) * (size_t)o.nsh);
        if (o.ntr) std::memcpy(tr, o.tr, sizeof(FTor) * (size_t)o.ntr);
        if (o.nrn) std::memcpy(rn, o.rn, sizeof(FRain) * (size_t)o.nrn);
        if (o.nbr) std::memcpy(br, o.br, sizeof(FBar) * (size_t)o.nbr);
    }

    // ---- helpers
    void setB(uint64_t* m, int i) { m[i >> 6] |= 1ull << (i & 63); }
    void clrB(uint64_t* m, int i) { m[i >> 6] &= ~(1ull << (i & 63)); }
    bool passable(int i) const { return ((PASSM >> t[i]) & 1u) && wall[i] == 0; }
    bool passable(int x, int y) const { return INS(x, y) && passable(IX(x, y)); }
    bool is_water(int i) const { return (t[i] == elem::LAKE || puddle[i] > 0) && ice[i] == 0 && wall[i] == 0; }
    bool burning(int i) const { return t[i] == elem::MAGMA || burn[i] > 0; }
    bool flammable(int i) const { return ((FLAMM >> t[i]) & 1u) && !(burn[i] | puddle[i] | ice[i] | wall[i]); }
    bool wind_light(int i) const {
        return (((FLAMM | (1u << elem::FLOOR) | (1u << elem::ASH) | (1u << elem::RUBBLE)) >> t[i]) & 1u) && !(burn[i] | puddle[i] | ice[i] | wall[i]);
    }
    bool stops_beam(int x, int y) const {
        if (!INS(x, y)) return true;
        int i = IX(x, y);
        return ((BEAMM >> t[i]) & 1u) || wall[i] > 0;
    }
    int player_at(int x, int y) const { return INS(x, y) ? occ[IX(x, y)] : -1; }
    void place(FP& q, int seat, int x, int y) {
        int o = IX(q.x, q.y);
        if (occ[o] == seat) occ[o] = -1;
        q.x = (int8_t)x;
        q.y = (int8_t)y;
        occ[IX(x, y)] = (int8_t)seat;
    }
    bool source_near(int el, int i) const {
        if (el == elem::BOLT || el == elem::WIND) return G.srcStatic[el][i];
        if (el != elem::WATER && G.srcStatic[el][i]) return true;
        const int c = G.nn9[i];
        const int16_t* q = G.n9[i];
        if (el == elem::FIRE) {
            for (int k = 0; k < c; ++k)
                if (burning(q[k])) return true;
        } else if (el == elem::WATER) {
            for (int k = 0; k < c; ++k)
                if (is_water(q[k])) return true;
        } else {
            for (int k = 0; k < c; ++k)
                if (ice[q[k]] | wall[q[k]]) return true;
        }
        return false;
    }
    static uint64_t lottery(int tk, int seat) {
        return elem::splitmix64(G.seed ^ elem::splitmix64((uint64_t)tk * 1000003ull + (uint64_t)seat));
    }
    void sortSeats(int8_t* a, int c, int now) const {
        if (c < 2) return;
        uint64_t k[MAXP];
        for (int i = 0; i < c; ++i) k[i] = lottery(now, a[i]);
        for (int i = 1; i < c; ++i)
            for (int j = i; j > 0 && (k[j] < k[j - 1] || (k[j] == k[j - 1] && a[j] < a[j - 1])); --j) {
                std::swap(k[j], k[j - 1]);
                std::swap(a[j], a[j - 1]);
            }
    }
    void hit(int v, int a, int amt, int stun) {
        if (nh < 160) hits[nh++] = FHit{(int8_t)v, (int8_t)a, (int16_t)amt, (uint8_t)stun};
    }
    int towerAt(int i) const {
        for (int k = 0; k < ntow; ++k)
            if (tow[k].i == i) return k;
        return -1;
    }
    void damage_tower(int i, int amt, int by, int fx, int fy) {
        if (amt <= 0) return;
        int k = towerAt(i);
        if (k < 0) return;
        tow[k].hp = (int16_t)(tow[k].hp - amt);
        tow[k].by = (int8_t)by;
        tow[k].fx = (int8_t)fx;
        tow[k].fy = (int8_t)fy;
    }
    void wet_player(FP& v) {
        if (!v.alive) return;
        if (v.burning > 0) {
            v.burning = 0;
            v.burn_owner = -1;
            return;
        }
        v.wet = (uint8_t)imax(v.wet, G.R.wet_ticks);
    }
    void ignite_player(FP& v, int own) {
        if (!v.alive) return;
        if (v.wet > 0) {
            v.wet = 0;
            return;
        }
        v.burning = (uint8_t)imax(v.burning, G.R.burning_ticks);
        v.burn_owner = (int8_t)own;
    }
    bool ignite(int i, int own) {
        if (wall[i] > 0 || ice[i] > 0) {
            if (t[i] != elem::LAKE) {
                puddle[i] = (uint8_t)imax(puddle[i], G.R.melt_puddle);
                anyPud = 1;
            }
            wall[i] = 0;
            ice[i] = 0;
            clrB(iwM, i);
            return false;
        }
        if (t[i] == elem::LAKE) return false;
        if (puddle[i] > 0) {
            puddle[i] = 0;
            return false;
        }
        const int tt = t[i];
        if (((SOLIDM >> tt) & 1u) || tt == elem::PIT || tt == elem::MAGMA || burn[i] > 0) return false;
        burn[i] = (uint8_t)(tt == elem::GRASS ? G.R.grass_burn : (tt == elem::WOOD || tt == elem::TOWER) ? G.R.wood_burn : G.R.floor_burn);
        age[i] = 0;
        owner[i] = (int8_t)own;
        setB(burnM, i);
        setB(freshM, i);
        return true;
    }
    void douse(int i) {
        burn[i] = 0;
        age[i] = 0;
        owner[i] = -1;
        clrB(burnM, i);
    }
    void splash(int i) {
        const int tt = t[i];
        if (tt == elem::LAKE || ((SOLIDM >> tt) & 1u) || tt == elem::PIT || ice[i] > 0 || wall[i] > 0) return;
        if (tt == elem::MAGMA) return;
        if (burn[i] > 0) douse(i);
        if (tt == elem::WOOD || tt == elem::TOWER) return;
        puddle[i] = (uint8_t)G.R.puddle_ticks;
        anyPud = 1;
    }
    // breadth first water component into g_comp; returns the size
    int water_comp(int s) const {
        if (!is_water(s)) return 0;
        int c = 0;
        g_comp[c++] = (int16_t)s;
        g_seen[s] = 1;
        for (int head = 0; head < c; ++head) {
            const int16_t* q = G.nb[g_comp[head]];
            for (int d = 0; d < 4; ++d) {
                int j = q[d];
                if (j < 0 || g_seen[j] || !is_water(j)) continue;
                g_seen[j] = 1;
                g_comp[c++] = (int16_t)j;
            }
        }
        for (int k = 0; k < c; ++k) g_seen[g_comp[k]] = 0;
        return c;
    }
    void zapComp(int s, int own, int dmg, int except, uint32_t* hurt) {
        int c = water_comp(s);
        for (int k = 0; k < c; ++k) {
            int q = occ[g_comp[k]];
            if (q >= 0 && q != except) {
                hit(q, own, dmg, G.R.zap_stun);
                if (hurt) *hurt |= 1u << q;
            }
        }
    }
    bool has_tor(int seat) const {
        for (int i = 0; i < ntr; ++i)
            if (tr[i].owner == seat) return true;
        return false;
    }
    bool falls_at(const FP& v, int x, int y) const { return INS(x, y) && t[IX(x, y)] == elem::PIT && v.pit_safe == 0; }
    void fall_in(FP& v, int seat, int by) {
        v.pit_safe = (uint8_t)G.R.pit_safe_ticks;
        hit(seat, by, G.R.pit_damage, G.R.pit_stun);
    }
    int air_power(int x, int y, int except = -1) const {
        int best = 0;
        for (int i = 0; i < nbr; ++i)
            if (br[i].owner != except && chb(x, y, br[i].x, br[i].y) <= br[i].r) best = imax(best, br[i].power);
        return best;
    }
    int shield_cells(int x, int y, int d, int* out) const {
        const int fx = x + elem::DX[d], fy = y + elem::DY[d], side = (d + 1) % 4;
        int c = 0;
        for (int k = -1; k <= 1; ++k) {
            int cx = fx + elem::DX[side] * k, cy = fy + elem::DY[side] * k;
            if (!INS(cx, cy)) continue;
            int i = IX(cx, cy);
            if (!((ICYM >> t[i]) & 1u) || wall[i] > 0 || occ[i] >= 0) continue;
            out[c++] = i;
        }
        return c;
    }

    // ---- decisions
    static void stopChan(FP& q) {
        q.chan_el = -1;
        q.charging = 0;
        q.charge = 0;
    }
    bool legalCast(int seat, const Act& a) const {
        const FP& q = p[seat];
        const elem::Rules& R = G.R;
        if (!q.alive || q.stun > 1) return false;
        if (a.s != elem::SK_STEER && q.cd > 1) return false;
        switch (a.s) {
            case elem::SK_GUST: return a.p >= 1 && a.p <= R.gust_max && q.en(elem::WIND) >= a.p;
            case elem::SK_STEER: return q.en(elem::WIND) >= R.steer_cost && has_tor(seat);
            case elem::SK_CHAIN: {
                const FP& v = p[a.a];
                return v.alive && v.team != q.team && chb(q.x, q.y, v.x, v.y) <= R.chain_range && q.en(elem::BOLT) >= R.chain_cost;
            }
            case elem::SK_RAIN: return INS(a.a, a.b) && chb(q.x, q.y, a.a, a.b) <= R.rain_range && q.en(elem::WATER) >= R.rain_cost;
            case elem::SK_TORNADO: return passable(a.a, a.b) && chb(q.x, q.y, a.a, a.b) <= R.range[elem::WIND] && q.en(elem::WIND) >= R.cost[elem::WIND];
            case elem::SK_SHIELD: {
                int o[3];
                return q.en(elem::ICE) >= R.cost[elem::ICE] && shield_cells(q.x, q.y, a.a, o) > 0;
            }
            case elem::SK_FREEZE: return a.p >= 1 && INS(a.a, a.b) && chb(q.x, q.y, a.a, a.b) <= R.range[elem::ICE] && q.en(elem::ICE) >= a.p;
            case elem::SK_FLAME: return q.en(elem::FIRE) >= R.flame_cost;
            case elem::SK_JET: return q.en(elem::WATER) >= R.jet_cost;
            case elem::SK_SPEAR: return q.charging && q.charge >= R.spear_min && !(a.a == q.x && a.b == q.y) && INS(a.a, a.b) && chb(q.x, q.y, a.a, a.b) <= R.spear_range(q.charge);
            default: {
                const int el = elem::skill_el(a.s);
                return INS(a.a, a.b) && chb(q.x, q.y, a.a, a.b) <= R.range[el] && q.en(el) >= R.cost[el];
            }
        }
    }
    bool cast(int seat, const Act& a) {
        FP& q = p[seat];
        const elem::Rules& R = G.R;
        const int k = a.s;
        const int px = q.x, py = q.y;
        switch (k) {
            case elem::SK_GUST:
                if (a.p < 1 || a.p > R.gust_max || q.cd > 0 || q.en(elem::WIND) < a.p) return false;
                q.spend(elem::WIND, a.p);
                stopChan(q);
                q.gust_power = a.p;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            case elem::SK_STEER:
                if (!has_tor(seat) || q.en(elem::WIND) < R.steer_cost) return false;
                q.spend(elem::WIND, R.steer_cost);
                stopChan(q);
                q.steer_dir = a.a;
                return true;
            case elem::SK_CHAIN: {
                if (a.a < 0 || a.a >= n) return false;
                const FP& v = p[a.a];
                if (!v.alive || v.team == q.team || chb(px, py, v.x, v.y) > R.chain_range || q.cd > 0 || q.en(elem::BOLT) < R.chain_cost) return false;
                q.spend(elem::BOLT, R.chain_cost);
                stopChan(q);
                q.chain_target = a.a;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            }
            case elem::SK_RAIN:
                if (!INS(a.a, a.b) || chb(px, py, a.a, a.b) > R.rain_range || q.cd > 0 || q.en(elem::WATER) < R.rain_cost) return false;
                q.spend(elem::WATER, R.rain_cost);
                stopChan(q);
                q.rain_x = a.a;
                q.rain_y = a.b;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            case elem::SK_TORNADO:
                if (!passable(a.a, a.b) || chb(px, py, a.a, a.b) > R.range[elem::WIND] || q.cd > 0 || q.en(elem::WIND) < R.cost[elem::WIND]) return false;
                q.spend(elem::WIND, R.cost[elem::WIND]);
                stopChan(q);
                q.tor_x = a.a;
                q.tor_y = a.b;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            case elem::SK_SHIELD: {
                int o[3];
                if (q.cd > 0 || q.en(elem::ICE) < R.cost[elem::ICE] || shield_cells(px, py, a.a, o) == 0) return false;
                q.spend(elem::ICE, R.cost[elem::ICE]);
                stopChan(q);
                q.shield_dir = a.a;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            }
            case elem::SK_FREEZE:
                if (a.p < 1 || !INS(a.a, a.b) || chb(px, py, a.a, a.b) > R.range[elem::ICE] || q.cd > 0 || q.en(elem::ICE) < a.p) return false;
                q.spend(elem::ICE, a.p);
                stopChan(q);
                q.freeze_x = a.a;
                q.freeze_y = a.b;
                q.freeze_power = a.p;
                q.cd = (uint8_t)R.cast_cooldown;
                return true;
            case elem::SK_FLAME:
                if (q.cd > 0 || q.en(elem::FIRE) < R.flame_cost) return false;
                stopChan(q);
                q.spray_dir = a.a;
                q.spray_left = (int8_t)R.decision_ticks;
                q.cd = (uint8_t)R.flame_cooldown;
                return true;
            case elem::SK_JET: {
                if (q.cd > 0 || q.en(elem::WATER) < R.jet_cost) return false;
                const int ch = q.charging && q.charge >= R.spear_min ? q.charge : 0;
                stopChan(q);
                q.spend(elem::WATER, R.jet_cost);
                q.jet_dir = a.a;
                q.jet_charge = (int8_t)ch;
                q.cd = (uint8_t)(ch ? R.cast_cooldown : R.jet_cooldown);
                return true;
            }
            default: break;
        }
        // shots
        if (!INS(a.a, a.b) || q.cd > 0 || nsh >= MAXSH) return false;
        const int el = elem::skill_el(k), dist = chb(px, py, a.a, a.b);
        FShot s;
        s.pos = 0;
        s.speed = 0;
        s.dmg = 0;
        if (k == elem::SK_SPEAR) {
            if (!q.charging || q.charge < R.spear_min || dist == 0 || dist > R.spear_range(q.charge)) return false;
            s.speed = (int8_t)R.spear_speed(q.charge);
            s.dmg = (int8_t)R.spear_damage(q.charge);
            s.t1 = tick + (dist + s.speed - 1) / s.speed;
        } else {
            if (dist > R.range[el] || q.en(el) < R.cost[el]) return false;
            q.spend(el, R.cost[el]);
            s.t1 = el == elem::BOLT ? tick + R.bolt_delay : tick + imax(1, (dist + R.speed[el] - 1) / R.speed[el]);
        }
        stopChan(q);
        q.cd = (uint8_t)R.cast_cooldown;
        s.id = next_id++;
        s.el = (int8_t)el;
        s.skill = (int8_t)k;
        s.owner = (int8_t)seat;
        s.x0 = q.x;
        s.y0 = q.y;
        s.x = a.a;
        s.y = a.b;
        s.t0 = tick;
        sh[nsh++] = s;
        return true;
    }
    void start_draw(FP& q, int el) {
        int i = q.slot(el);
        if (i >= 0) {
            int8_t e = q.sel[i], v = q.sen[i];
            for (int j = i; j + 1 < q.nslots; ++j) {
                q.sel[j] = q.sel[j + 1];
                q.sen[j] = q.sen[j + 1];
            }
            q.sel[q.nslots - 1] = e;
            q.sen[q.nslots - 1] = v;
        } else if (q.nslots < G.R.slot_cap) {
            q.sel[q.nslots] = (int8_t)el;
            q.sen[q.nslots] = 0;
            q.nslots++;
        } else {
            q.sel[q.nslots - 1] = (int8_t)el;
            q.sen[q.nslots - 1] = 0;
        }
        q.chan_el = (int8_t)el;
        q.chan_start = tick;
    }
    bool decide(int seat, const Act& a) {
        FP& q = p[seat];
        q.intent = -1;
        q.jet_dir = -1;
        q.shield_dir = -1;
        q.freeze_power = 0;
        q.gust_power = 0;
        q.tor_x = -1;
        q.steer_dir = -1;
        q.rain_x = -1;
        q.chain_target = -1;
        q.spray_left = 0;
        if (!q.alive) return false;
        if (q.stun > 0) {
            q.clear_channels();
            return false;
        }
        switch (a.k) {
            case K_CAST: return cast(seat, a);
            case K_CHARGE:
                if (!q.charging && q.en(elem::BOLT) < G.R.spear_cost) return false;
                q.chan_el = -1;
                if (!q.charging) {
                    q.charging = 1;
                    q.charge = 0;
                }
                return true;
            case K_DRAW:
                if (q.en(a.a) >= G.R.energy_cap || !source_near(a.a, IX(q.x, q.y))) return false;
                q.charging = 0;
                q.charge = 0;
                if (q.chan_el != a.a) start_draw(q, a.a);
                return true;
            case K_MOVE:
                stopChan(q);
                q.intent = a.a;
                return true;
            default: return true;
        }
    }

    // ---- phases
    void move_phase() {
        int16_t tgt[MAXP];
        int c = 0;
        for (int i = 0; i < n; ++i) {
            const FP& q = p[i];
            tgt[i] = -1;
            if (!q.alive || q.intent < 0 || q.stun > 0 || q.root > 0 || q.chan_el >= 0 || q.move_cd > 0) continue;
            int j = G.nb[IX(q.x, q.y)][q.intent];
            if (j < 0 || !passable(j)) continue;
            tgt[i] = (int16_t)j;
            ++c;
        }
        if (!c) return;
        bool ok[MAXP];
        for (int i = 0; i < n; ++i) {
            ok[i] = tgt[i] >= 0 && occ[tgt[i]] < 0;
            if (ok[i])
                for (int j = 0; j < n; ++j)
                    if (j != i && tgt[j] == tgt[i]) ok[i] = false;
        }
        for (int i = 0; i < n; ++i)
            if (ok[i]) {
                FP& q = p[i];
                int j = tgt[i];
                place(q, i, G.cx[j], G.cy[j]);
                q.move_cd = (uint8_t)(is_water(j) ? G.R.water_move_ticks : G.R.move_ticks);
            }
    }
    void orb_phase(int now) {
        if (!orb_here && now >= orb_next) orb_here = 1;
        if (!orb_here) return;
        int s = occ[IX(G.w / 2, G.h / 2)];
        if (s < 0) return;
        FP& q = p[s];
        q.hp = (int16_t)imax(q.hp, imin(G.R.orb_max_hp, q.hp + G.R.orb_hp));
        for (int i = 0; i < q.nslots; ++i) q.sen[i] = (int8_t)G.R.energy_cap;
        orb_here = 0;
        orb_next = now + G.R.orb_every;
    }
    int gather(int8_t* o, int now, int8_t FP::*f, bool pos) const {
        int c = 0;
        for (int i = 0; i < n; ++i)
            if (p[i].alive && (pos ? p[i].*f > 0 : p[i].*f >= 0)) o[c++] = (int8_t)i;
        sortSeats(o, c, now);
        return c;
    }
    void blow_shots(int now) {
        if (!nbr || !nsh) return;
        int c = 0;
        for (int i = 0; i < nsh; ++i) {
            const FShot& s = sh[i];
            bool gone = false;
            if (s.skill == elem::SK_FIREBALL || s.skill == elem::SK_WATERBALL || s.skill == elem::SK_ICEBALL) {
                auto b = s.at((now - s.t0) * imax(1, G.R.speed[s.el]));
                gone = air_power(b.first, b.second) >= G.R.cost[s.skill == elem::SK_FIREBALL ? elem::FIRE : elem::WATER];
            } else if (s.skill == elem::SK_SPEAR) {
                auto b = s.at(s.pos);
                gone = air_power(b.first, b.second) >= (s.dmg > 0 ? (s.dmg - G.R.spear_damage_base) / imax(1, G.R.spear_damage_per) : 0);
            }
            if (!gone) {
                if (c != i) sh[c] = sh[i];
                ++c;
            }
        }
        nsh = (int8_t)c;
    }
    void gust_phase(int now) {
        if (nbr) {
            int c = 0;
            for (int i = 0; i < nbr; ++i)
                if (now < br[i].end) br[c++] = br[i];
            nbr = (int8_t)c;
        }
        int8_t o[MAXP];
        int c = gather(o, now, &FP::gust_power, true);
        if (!c) {
            if (nbr) blow_shots(now);
            return;
        }
        const elem::Rules& R = G.R;
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            if (!q.alive || q.gust_power <= 0) continue;
            const int power = q.gust_power, r = R.gust_radius(power);
            q.gust_power = 0;
            if (nbr < MAXP) br[nbr++] = FBar{now + R.decision_ticks, (int8_t)seat, q.x, q.y, (int8_t)r, (int8_t)power};
            int16_t bn[128];
            int nbn = 0;
            const int y0 = imax(0, q.y - r), y1 = imin(G.h - 1, q.y + r), x0 = imax(0, q.x - r), x1 = imin(G.w - 1, q.x + r);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    int i = IX(x, y);
                    if ((x != q.x || y != q.y) && burning(i) && nbn < 128) bn[nbn++] = (int16_t)i;
                }
            for (int k = 0; k < nbn; ++k) {
                int cx = G.cx[bn[k]], cy = G.cy[bn[k]];
                int nx = cx + (cx > q.x ? 1 : cx < q.x ? -1 : 0), ny = cy + (cy > q.y ? 1 : cy < q.y ? -1 : 0);
                if (!INS(nx, ny)) continue;
                int j = IX(nx, ny);
                if (t[j] == elem::TOWER ? flammable(j) : wind_light(j)) ignite(j, seat);
            }
            for (int k = 0; k < ntow; ++k) {
                int cx = G.cx[tow[k].i], cy = G.cy[tow[k].i], d = chb(q.x, q.y, cx, cy);
                if (d >= 1 && d <= r) damage_tower(tow[k].i, (r + 1 - d) * R.gust_impact, seat, q.x, q.y);
            }
            blow_shots(now);
            // victims sorted by distance (farthest first), seat order inside
            int vs[MAXP], vd[MAXP], nv = 0;
            for (int s = 0; s < n; ++s) {
                const FP& v = p[s];
                if (!v.alive || s == seat) continue;
                int d = chb(q.x, q.y, v.x, v.y);
                if (d <= r) {
                    int k = nv++;
                    while (k > 0 && vd[k - 1] < d) {
                        vd[k] = vd[k - 1];
                        vs[k] = vs[k - 1];
                        --k;
                    }
                    vd[k] = d;
                    vs[k] = s;
                }
            }
            for (int k = 0; k < nv; ++k) {
                FP& v = p[vs[k]];
                const int want = r + 1 - vd[k];
                int moved = 0;
                bool fell = false;
                v.wet = 0;
                if (v.root == 0) {
                    const int sx = v.x > q.x ? 1 : v.x < q.x ? -1 : 0, sy = v.y > q.y ? 1 : v.y < q.y ? -1 : 0;
                    for (int m = 0; m < want; ++m) {
                        int nx = v.x + sx, ny = v.y + sy;
                        if (falls_at(v, nx, ny)) {
                            fell = true;
                            ++moved;
                            break;
                        }
                        if (!passable(nx, ny) || player_at(nx, ny) >= 0) break;
                        place(v, vs[k], nx, ny);
                        ++moved;
                    }
                    int impact = fell ? 0 : (want - moved) * R.gust_impact;
                    if (impact > 0) hit(vs[k], seat, impact, 0);
                }
                v.clear_channels();
                v.intent = -1;
                if (fell) fall_in(v, vs[k], seat);
                if (v.team != q.team && v.alive) {
                    v.last_enemy = (int8_t)seat;
                    v.last_enemy_tick = now;
                }
            }
            q.wet = 0;
            if (ntr) {
                int kk = 0;
                for (int i = 0; i < ntr; ++i) {
                    FTor tt = tr[i];
                    const int d = chb(q.x, q.y, tt.x, tt.y);
                    if (d > r) {
                        tr[kk++] = tt;
                        continue;
                    }
                    const int sx = tt.x > q.x ? 1 : tt.x < q.x ? -1 : 0, sy = tt.y > q.y ? 1 : tt.y < q.y ? -1 : 0;
                    bool gone = false;
                    for (int m = 0; m < r + 1 - d && (sx || sy) && !gone; ++m) {
                        const int nx = tt.x + sx, ny = tt.y + sy;
                        if (!INS(nx, ny)) break;
                        const int j = IX(nx, ny);
                        if (t[j] == elem::PIT || t[j] == elem::MAGMA) gone = true;
                        else if (!passable(j)) break;
                        tt.x = (int8_t)nx;
                        tt.y = (int8_t)ny;
                    }
                    if (p[tt.owner].team != q.team) {
                        tt.end -= power * R.gust_cut;
                        if (tt.end <= now) gone = true;
                    }
                    if (!gone) tr[kk++] = tt;
                }
                ntr = (int8_t)kk;
            }
        }
    }

    void jet_phase(int now) {
        int8_t o[MAXP];
        int c = gather(o, now, &FP::jet_dir, false);
        const elem::Rules& R = G.R;
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            if (!q.alive || q.jet_dir < 0) continue;
            const int d = q.jet_dir, charged = q.jet_charge, volt = charged > 0 ? R.spear_damage(charged) : 0;
            q.jet_dir = -1;
            q.jet_charge = 0;
            int len = 0, victim = -1;
            const int dx = elem::DX[d], dy = elem::DY[d];
            for (int k = 1; k <= R.jet_range; ++k) {
                int cx = q.x + dx * k, cy = q.y + dy * k;
                if (nbr && INS(cx, cy) && air_power(cx, cy, seat) >= R.jet_cost) break;
                if (stops_beam(cx, cy)) {
                    if (INS(cx, cy)) {
                        int i = IX(cx, cy);
                        if (t[i] == elem::TOWER) {
                            if (burn[i] > 0) douse(i);
                            damage_tower(i, R.jet_damage + volt, seat, q.x, q.y);
                        }
                    }
                    break;
                }
                len = k;
                int i = IX(cx, cy);
                if (occ[i] >= 0) {
                    victim = occ[i];
                    break;
                }
                if (burn[i] > 0) douse(i);
            }
            for (int k = 1; k <= len; ++k) {
                int i = IX(q.x + dx * k, q.y + dy * k);
                if (((ICYM >> t[i]) & 1u) && ice[i] == 0 && wall[i] == 0 && burn[i] == 0) {
                    puddle[i] = (uint8_t)imax(puddle[i], R.jet_wet);
                    anyPud = 1;
                }
            }
            if (victim >= 0) {
                FP& v = p[victim];
                wet_player(v);
                int pushed = 0;
                bool fell = false, blocked = false;
                for (int k = 0; k < R.jet_push && v.root == 0 && !fell; ++k) {
                    int nx = v.x + dx, ny = v.y + dy;
                    fell = falls_at(v, nx, ny);
                    if (!fell && (!passable(nx, ny) || player_at(nx, ny) >= 0)) {
                        blocked = !INS(nx, ny) || t[IX(nx, ny)] != elem::PIT;
                        break;
                    }
                    if (!fell) place(v, victim, nx, ny);
                    ++pushed;
                }
                const int impact = blocked ? (R.jet_push - pushed) * R.jet_impact : 0;
                hit(victim, seat, R.jet_damage + impact + volt, volt ? R.zap_stun : 0);
                v.clear_channels();
                v.intent = -1;
                if (fell) fall_in(v, victim, seat);
            }
            if (volt) {
                uint32_t done = 0;
                for (int k = 1; k <= len; ++k) {
                    int cc = water_comp(IX(q.x + dx * k, q.y + dy * k));
                    for (int m = 0; m < cc; ++m) {
                        int s = occ[g_comp[m]];
                        if (s >= 0 && s != victim && !((done >> s) & 1u)) {
                            done |= 1u << s;
                            hit(s, seat, volt, R.zap_stun);
                        }
                    }
                }
            }
        }
    }
    bool freeze_cell(int i, uint32_t& vict) {
        if (t[i] == elem::MAGMA) return false;
        if (wall[i] > 0 || !(((ICYM >> t[i]) & 1u) || t[i] == elem::LAKE)) return false;
        if (burn[i] > 0) douse(i);
        puddle[i] = 0;
        ice[i] = (uint8_t)G.R.frozen_ticks;
        setB(iwM, i);
        int s = occ[i];
        if (s >= 0) {
            p[s].root = (uint8_t)imax(p[s].root, G.R.root_ticks);
            p[s].intent = -1;
            vict |= 1u << s;
        }
        return true;
    }
    void root_wet_near(int x, int y, int r, uint32_t& vict) {
        for (int s = 0; s < n; ++s) {
            FP& q = p[s];
            if (!q.alive || q.wet == 0 || chb(q.x, q.y, x, y) > r || ((vict >> s) & 1u)) continue;
            q.root = (uint8_t)imax(q.root, G.R.root_ticks);
            q.intent = -1;
            vict |= 1u << s;
        }
    }
    void freeze_phase(int now) {
        int8_t o[MAXP];
        int c = gather(o, now, &FP::freeze_power, true);
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            const int tx = q.freeze_x, ty = q.freeze_y, power = q.freeze_power;
            q.freeze_power = 0;
            for (int i = 0; i < nsh; ++i) {
                FShot& s = sh[i];
                if (s.skill != elem::SK_WATERBALL) continue;
                auto b = s.at((now - s.t0) * imax(1, G.R.speed[s.el]));
                if (chb(b.first, b.second, tx, ty) > 1) continue;
                s.skill = elem::SK_ICEBALL;
                s.el = elem::ICE;
                s.owner = (int8_t)seat;
            }
            uint32_t vict = 0;
            const int ti = IX(tx, ty);
            if (is_water(ti)) {
                int cc = imin(water_comp(ti), power * G.R.freeze_cells);
                for (int k = 0; k < cc; ++k) freeze_cell(g_comp[k], vict);
            } else {
                freeze_cell(ti, vict);
            }
            root_wet_near(tx, ty, 1, vict);
        }
    }
    void chain_phase(int now) {
        int8_t o[MAXP];
        int c = gather(o, now, &FP::chain_target, false);
        const elem::Rules& R = G.R;
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            int cur = q.chain_target;
            q.chain_target = -1;
            uint32_t hurt = 0;
            int dmg = R.chain_damage;
            if (!p[cur].alive || chb(q.x, q.y, p[cur].x, p[cur].y) > R.chain_range) cur = -1;
            for (int hop = 0; cur >= 0 && hop <= R.chain_hops && dmg > 0; ++hop) {
                const FP& v = p[cur];
                int i = IX(v.x, v.y);
                if (is_water(i)) {
                    zapComp(i, seat, dmg, -1, &hurt);
                } else {
                    hit(cur, seat, dmg, v.wet > 0 ? R.zap_stun : 0);
                    hurt |= 1u << cur;
                }
                int best = -1, bd = 99;
                for (int s = 0; s < n; ++s) {
                    const FP& w = p[s];
                    if (!w.alive || w.team == q.team || ((hurt >> s) & 1u)) continue;
                    int d = chb(w.x, w.y, v.x, v.y);
                    if (d > R.chain_jump) continue;
                    if (best < 0 || d < bd || (d == bd && lottery(now, s) < lottery(now, best))) {
                        best = s;
                        bd = d;
                    }
                }
                cur = best;
                dmg = dmg * R.chain_decay / 100;
            }
        }
    }
    void flame_phase(int now) {
        int8_t o[MAXP];
        int c = gather(o, now, &FP::spray_left, true);
        const elem::Rules& R = G.R;
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            if (!q.alive || q.spray_left <= 0) continue;
            q.spray_left--;
            if (q.en(elem::FIRE) < R.flame_cost) {
                q.spray_left = 0;
                continue;
            }
            q.spend(elem::FIRE, R.flame_cost);
            const int d = q.spray_dir;
            for (int k = 1; k <= R.flame_range; ++k) {
                int cx = q.x + elem::DX[d] * k, cy = q.y + elem::DY[d] * k;
                if (!INS(cx, cy)) break;
                if (nbr && air_power(cx, cy, seat) >= 2 * R.flame_cost) break;
                const int i = IX(cx, cy), tt = t[i];
                if ((SOLIDM >> tt) & 1u) break;
                if (wall[i] > 0) {
                    ignite(i, seat);
                    break;
                }
                if (tt == elem::WOOD || tt == elem::TOWER) {
                    if (flammable(i)) ignite(i, seat);
                    break;
                }
                ignite(i, seat);
                int s = occ[i];
                if (s >= 0 && s != seat) {
                    hit(s, seat, R.flame_damage, 0);
                    ignite_player(p[s], seat);
                }
            }
        }
    }
    void spear_phase(int now) {
        int fl[MAXSH], nf = 0;
        for (int i = 0; i < nsh; ++i)
            if (sh[i].skill == elem::SK_SPEAR && sh[i].t0 < now) fl[nf++] = i;
        if (!nf) return;
        const elem::Rules& R = G.R;
        auto less = [&](const FShot& a, const FShot& b) {
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        };
        for (int i = 1; i < nf; ++i)
            for (int j = i; j > 0 && less(sh[fl[j]], sh[fl[j - 1]]); --j) std::swap(fl[j], fl[j - 1]);
        bool dead[MAXSH] = {};
        for (int z = 0; z < nf; ++z) {
            FShot& s = sh[fl[z]];
            const int ln = s.len();
            bool done = false;
            int ex = -1, ey = -1, victim = -1;
            for (int st = 0; st < s.speed && !done; ++st) {
                auto b = s.at(s.pos + 1);
                if (stops_beam(b.first, b.second)) {
                    if (INS(b.first, b.second) && t[IX(b.first, b.second)] == elem::TOWER) damage_tower(IX(b.first, b.second), s.dmg, s.owner, s.x0, s.y0);
                    auto pr = s.pos > 0 ? s.at(s.pos) : std::make_pair((int)s.x0, (int)s.y0);
                    ex = pr.first;
                    ey = pr.second;
                    done = true;
                    break;
                }
                s.pos++;
                int v = player_at(b.first, b.second);
                if (v >= 0 && v != s.owner) {
                    victim = v;
                    ex = b.first;
                    ey = b.second;
                    done = true;
                } else if (s.pos >= ln) {
                    ex = b.first;
                    ey = b.second;
                    done = true;
                }
            }
            if (!done) continue;
            dead[fl[z]] = true;
            const bool reached = s.pos > 0 && (victim >= 0 || s.pos >= ln);
            if (reached && is_water(IX(ex, ey))) zapComp(IX(ex, ey), s.owner, s.dmg, -1, nullptr);
            else if (victim >= 0) hit(victim, s.owner, s.dmg, p[victim].wet > 0 ? R.zap_stun : R.spear_stun);
        }
        int c = 0;
        // engine order: shots not flying keep their order, then the spears still flying (in resolve order)
        FShot tmp[MAXSH];
        for (int i = 0; i < nsh; ++i)
            if (!(sh[i].skill == elem::SK_SPEAR && sh[i].t0 < now)) tmp[c++] = sh[i];
        for (int z = 0; z < nf; ++z)
            if (!dead[fl[z]]) tmp[c++] = sh[fl[z]];
        std::memcpy(static_cast<void*>(sh), tmp, sizeof(FShot) * (size_t)c);
        nsh = (int8_t)c;
    }
    int throw_target(const FTor& tt, const FP& v) const {
        const int x = v.x, y = v.y;
        auto fr = [&](int nx, int ny) { return falls_at(v, nx, ny) || (passable(nx, ny) && player_at(nx, ny) < 0); };
        const int sx = x > tt.x ? 1 : x < tt.x ? -1 : 0, sy = y > tt.y ? 1 : y < tt.y ? -1 : 0;
        if (sx || sy) {
            if (sx && sy && fr(x + sx, y + sy)) return IX(x + sx, y + sy);
            if (sx && fr(x + sx, y)) return IX(x + sx, y);
            if (sy && fr(x, y + sy)) return IX(x, y + sy);
            return -1;
        }
        if (tt.heading >= 0) {
            const int a[2] = {(tt.heading + 1) % 4, (tt.heading + 3) % 4};
            for (int d : a)
                if (fr(x + elem::DX[d], y + elem::DY[d])) return IX(x + elem::DX[d], y + elem::DY[d]);
            return -1;
        }
        for (int d = 0; d < 4; ++d)
            if (fr(x + elem::DX[d], y + elem::DY[d])) return IX(x + elem::DX[d], y + elem::DY[d]);
        return -1;
    }
    void tor_act(FTor& tt) {
        const elem::Rules& R = G.R;
        const int i = IX(tt.x, tt.y);
        if (t[i] == elem::MAGMA || burn[i] > 0) tt.kind = elem::TK_FIRE;
        else if (is_water(i)) tt.kind = elem::TK_WATER;
        if (tt.kind == elem::TK_FIRE) ignite(i, tt.owner);
        else if (tt.kind == elem::TK_WATER) splash(i);
        const int dmg = tt.kind == elem::TK_FIRE ? R.tornado_fire_damage : tt.kind == elem::TK_STORM ? R.storm_damage : R.tornado_damage;
        const int stun = tt.kind == elem::TK_STORM ? R.storm_stun : 0;
        int8_t in[MAXP];
        int c = 0;
        for (int d = 0; d <= R.tornado_radius; ++d)
            for (int s = 0; s < n; ++s)
                if (p[s].alive && chb(p[s].x, p[s].y, tt.x, tt.y) == d) in[c++] = (int8_t)s;
        for (int z = 0; z < c; ++z) {
            FP& v = p[in[z]];
            hit(in[z], tt.owner, dmg, stun);
            if (tt.kind == elem::TK_WATER) wet_player(v);
            else if (tt.kind == elem::TK_FIRE) ignite_player(v, tt.owner);
            if (v.root == 0) {
                int to = throw_target(tt, v);
                if (to >= 0) {
                    if (t[to] == elem::PIT) fall_in(v, in[z], tt.owner);
                    else place(v, in[z], G.cx[to], G.cy[to]);
                }
            }
            v.clear_channels();
            v.intent = -1;
        }
    }
    void tornado_phase(int now) {
        const elem::Rules& R = G.R;
        int8_t o[MAXP];
        int c = gather(o, now, &FP::tor_x, false);
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            for (int i = 0; i < ntr; ++i)
                if (tr[i].owner == seat) {
                    for (int j = i; j + 1 < ntr; ++j) tr[j] = tr[j + 1];
                    ntr--;
                    break;
                }
            FTor tt;
            tt.id = 0;
            tt.owner = (int8_t)seat;
            tt.x = q.tor_x;
            tt.y = q.tor_y;
            tt.kind = elem::TK_PLAIN;
            tt.t0 = now;
            tt.end = now + R.tornado_ticks;
            tt.next_move = now;
            tt.heading = -1;
            q.tor_x = -1;
            tr[ntr++] = tt;
        }
        if (!ntr) return;
        for (int i = 0; i < ntr; ++i) {
            FP& q = p[tr[i].owner];
            if (q.alive && q.steer_dir >= 0) {
                tr[i].heading = q.steer_dir;
                q.steer_dir = -1;
                tr[i].end = imin(now + R.tornado_ticks, tr[i].end + R.steer_refill);
            }
        }
        int k = 0;
        for (int i = 0; i < ntr; ++i) {
            FTor tt = tr[i];
            if (now >= tt.end) continue;
            if (now == tt.next_move) {
                if (now > tt.t0 && tt.heading >= 0) {
                    int nx = tt.x + elem::DX[tt.heading], ny = tt.y + elem::DY[tt.heading];
                    if (passable(nx, ny)) {
                        tt.x = (int8_t)nx;
                        tt.y = (int8_t)ny;
                    } else {
                        tt.heading = -1;
                    }
                }
                tt.next_move = now + R.tornado_move;
                tor_act(tt);
            }
            tr[k++] = tt;
        }
        ntr = (int8_t)k;
    }
    void rain_phase(int now) {
        const elem::Rules& R = G.R;
        int8_t o[MAXP];
        int c = gather(o, now, &FP::rain_x, false);
        for (int z = 0; z < c; ++z) {
            const int seat = o[z];
            FP& q = p[seat];
            for (int i = 0; i < nrn; ++i)
                if (rn[i].owner == seat) {
                    for (int j = i; j + 1 < nrn; ++j) rn[j] = rn[j + 1];
                    nrn--;
                    break;
                }
            rn[nrn++] = FRain{now + R.rain_ticks, (int8_t)seat, q.rain_x, q.rain_y};
            q.rain_x = -1;
        }
        if (!nrn) return;
        int k = 0;
        for (int i = 0; i < nrn; ++i) {
            const FRain r = rn[i];
            if (now >= r.end) continue;
            for (int dy = -R.rain_radius; dy <= R.rain_radius; ++dy)
                for (int dx = -R.rain_radius; dx <= R.rain_radius; ++dx) {
                    int cx = r.x + dx, cy = r.y + dy;
                    if (!INS(cx, cy)) continue;
                    int j = IX(cx, cy);
                    if (burn[j] > 0) douse(j);
                    if (((ICYM >> t[j]) & 1u) && ice[j] == 0 && wall[j] == 0) {
                        puddle[j] = (uint8_t)R.puddle_ticks;
                        anyPud = 1;
                    }
                    if (occ[j] >= 0) wet_player(p[occ[j]]);
                }
            rn[k++] = r;
        }
        nrn = (int8_t)k;
    }
    void land_shots(int now) {
        int l[MAXSH], nl = 0;
        for (int i = 0; i < nsh; ++i)
            if (sh[i].skill != elem::SK_SPEAR && sh[i].t1 == now) l[nl++] = i;
        if (!nl) return;
        const elem::Rules& R = G.R;
        auto ord = [](int el) { return el == elem::WATER ? 0 : el == elem::ICE ? 1 : el == elem::FIRE ? 2 : 3; };
        auto less = [&](const FShot& a, const FShot& b) {
            if (ord(a.el) != ord(b.el)) return ord(a.el) < ord(b.el);
            if (a.t0 != b.t0) return a.t0 < b.t0;
            uint64_t la = lottery(now, a.owner), lb = lottery(now, b.owner);
            if (la != lb) return la < lb;
            return a.id < b.id;
        };
        FShot ls[MAXSH];
        for (int i = 0; i < nl; ++i) {
            FShot s = sh[l[i]];
            int j = i;
            while (j > 0 && less(s, ls[j - 1])) {
                ls[j] = ls[j - 1];
                --j;
            }
            ls[j] = s;
        }
        int c = 0;
        for (int i = 0; i < nsh; ++i)
            if (!(sh[i].skill != elem::SK_SPEAR && sh[i].t1 == now)) {
                if (c != i) sh[c] = sh[i];
                ++c;
            }
        nsh = (int8_t)c;
        for (int z = 0; z < nl; ++z) {
            const FShot& s = ls[z];
            const int si = IX(s.x, s.y);
            if (s.el == elem::WATER) {
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (!INS(cx, cy)) continue;
                        int j = IX(cx, cy);
                        splash(j);
                        if (occ[j] >= 0) wet_player(p[occ[j]]);
                    }
            } else if (s.el == elem::ICE) {
                if (occ[si] >= 0) hit(occ[si], s.owner, R.ice_ball_damage, 0);
                uint32_t vict = 0;
                for (int dy = -R.water_radius; dy <= R.water_radius; ++dy)
                    for (int dx = -R.water_radius; dx <= R.water_radius; ++dx) {
                        int cx = s.x + dx, cy = s.y + dy;
                        if (INS(cx, cy)) freeze_cell(IX(cx, cy), vict);
                    }
                root_wet_near(s.x, s.y, R.water_radius, vict);
            } else if (s.el == elem::FIRE) {
                ignite(si, s.owner);
                for (int d = 0; d < 4; ++d)
                    if (G.nb[si][d] >= 0) ignite(G.nb[si][d], s.owner);
                if (occ[si] >= 0) {
                    hit(occ[si], s.owner, R.fire_hit_damage, 0);
                    ignite_player(p[occ[si]], s.owner);
                }
                if (t[si] == elem::TOWER) damage_tower(si, R.fire_hit_damage, s.owner, s.x0, s.y0);
            } else {
                for (int i = 0; i < ntr; ++i)
                    if (tr[i].x == s.x && tr[i].y == s.y) tr[i].kind = elem::TK_STORM;
                if (is_water(si)) {
                    zapComp(si, s.owner, R.zap_damage, -1, nullptr);
                } else {
                    if (occ[si] >= 0) hit(occ[si], s.owner, R.strike_damage, R.strike_stun);
                    if (flammable(si)) ignite(si, s.owner);
                    if (t[si] == elem::TOWER) damage_tower(si, R.strike_damage, s.owner, s.x0, s.y0);
                }
            }
        }
    }
    static void shiftOr(const uint64_t* a, uint64_t* o) {
        const int W = G.w, q = W >> 6, r = W & 63;
        for (int k = 0; k < NW; ++k) {
            uint64_t v = (a[k] << 1) | (k ? a[k - 1] >> 63 : 0) | (a[k] >> 1) | (k + 1 < NW ? a[k + 1] << 63 : 0);
            v |= (k - q >= 0 ? a[k - q] << r : 0) | (r && k - q - 1 >= 0 ? a[k - q - 1] >> (64 - r) : 0);
            v |= (k + q < NW ? a[k + q] >> r : 0) | (r && k + q + 1 < NW ? a[k + q + 1] << (64 - r) : 0);
            o[k] = v;  // row wrap-around only adds false candidates, checked cell by cell afterwards
        }
    }
    void fire_phase() {
        bool any = false;
        uint64_t cand[NW] = {};
        const int sa = G.R.spread_after;
        for (int w = 0; w < NW; ++w) {
            uint64_t m = burnM[w];
            if (!m) continue;
            any = true;
            m &= ~freshM[w];
            while (m) {
                int i = (w << 6) + __builtin_ctzll(m);
                m &= m - 1;
                if (t[i] == elem::TOWER) {
                    if (age[i] < 250) age[i]++;
                    int k = towerAt(i);
                    if (k < 0 || tow[k].hp <= 0) continue;
                    tow[k].hp = (int16_t)(tow[k].hp - G.R.tower_burn);
                    tow[k].by = owner[i];
                    tow[k].fx = tow[k].fy = -1;
                    if (owner[i] >= 0 && p[owner[i]].alive) {
                        tow[k].fx = p[owner[i]].x;
                        tow[k].fy = p[owner[i]].y;
                    }
                    continue;
                }
                age[i]++;
                if (--burn[i] == 0) {
                    if (t[i] == elem::GRASS || t[i] == elem::WOOD) {
                        t[i] = elem::ASH;
                        clrB(fuelM, i);
                    }
                    age[i] = 0;
                    owner[i] = -1;
                    clrB(burnM, i);
                }
            }
        }
        bool anyc = false;
        if (any) {
            // unburnt fuel next to a fire, by bitboard; most ticks there is none
            uint64_t nbm[NW];
            shiftOr(burnM, nbm);
            for (int w = 0; w < NW; ++w) {
                uint64_t m = nbm[w] & fuelM[w] & ~burnM[w];
                while (m) {
                    int j = (w << 6) + __builtin_ctzll(m);
                    m &= m - 1;
                    if (!flammable(j) || t[j] == elem::TOWER) continue;
                    for (int d = 0; d < 4; ++d) {
                        int i = G.nb[j][d];
                        if (i >= 0 && burn[i] > 0 && age[i] >= sa) {
                            setB(cand, j);
                            anyc = true;
                            break;
                        }
                    }
                }
            }
        }
        if (ring_layer > 0 && ring_layer < 16)
            for (int i : G.layerCells[ring_layer])
                if (flammable(i) && t[i] != elem::TOWER)
                    for (int d = 0; d < 4; ++d) {
                        int j = G.nb[i][d];
                        if (j >= 0 && t[j] == elem::MAGMA) {
                            setB(cand, i);
                            anyc = true;
                            break;
                        }
                    }
        if (!anyc) return;
        int16_t ci[NC];
        int8_t co[NC];
        int c = 0;
        for (int w = 0; w < NW; ++w) {
            uint64_t m = cand[w];
            while (m) {
                int i = (w << 6) + __builtin_ctzll(m);
                m &= m - 1;
                int ba = -1, bo = -2;
                for (int d = 0; d < 4; ++d) {
                    int j = G.nb[i][d];
                    if (j < 0) continue;
                    int ag = t[j] == elem::MAGMA ? INT_MAX : (burn[j] > 0 ? age[j] : -1);
                    if (ag < sa) continue;
                    if (ag > ba) {
                        ba = ag;
                        bo = t[j] == elem::MAGMA ? -1 : owner[j];
                    }
                }
                if (ba >= 0) {
                    ci[c] = (int16_t)i;
                    co[c++] = (int8_t)bo;
                }
            }
        }
        for (int k = 0; k < c; ++k) {
            int i = ci[k];
            burn[i] = (uint8_t)(t[i] == elem::GRASS ? G.R.grass_burn : G.R.wood_burn);
            age[i] = 0;
            owner[i] = co[k];
            setB(burnM, i);
        }
    }
    void collapse_phase(int now) {
        for (int k = 0; k < ntow; ++k) {
            if (tow[k].hp > 0) continue;
            const FTow w = tow[k];
            const int i = w.i, x = G.cx[i], y = G.cy[i];
            int d;
            if (w.fx >= 0 && (w.fx != x || w.fy != y)) d = elem::Engine::face_towards(w.fx, w.fy, x, y);
            else d = (int)(lottery(now, 5000 + i) % 4);
            const bool wb = burn[i] > 0;
            const int fo = owner[i];
            int line[8], c = 0;
            line[c++] = i;
            for (int m = 1; m <= G.R.tower_fall && m < 8; ++m) {
                int cx = x + elem::DX[d] * m, cy = y + elem::DY[d] * m;
                if (!INS(cx, cy)) break;
                int j = IX(cx, cy);
                if (((BEAMM >> t[j]) & 1u) || wall[j] > 0) break;
                line[c++] = j;
            }
            for (int m = 0; m < c; ++m) {
                int j = line[m];
                t[j] = elem::RUBBLE;
                puddle[j] = 0;
                ice[j] = 0;
                wall[j] = 0;
                clrB(iwM, j);
                douse(j);
                if (wb) {
                    burn[j] = (uint8_t)G.R.floor_burn;
                    owner[j] = (int8_t)fo;
                    setB(burnM, j);
                }
                if (occ[j] >= 0) hit(occ[j], w.by, G.R.collapse_damage, G.R.collapse_stun);
            }
            for (int m = k; m + 1 < ntow; ++m) tow[m] = tow[m + 1];
            ntow--;
            --k;
        }
    }
    void water_ice() {
        if (anyPud) {
            const __m128i one = _mm_set1_epi8(1);
            __m128i acc = _mm_setzero_si128();
            for (int i = 0; i < NC; i += 16) {
                __m128i v = _mm_load_si128(reinterpret_cast<const __m128i*>(puddle + i));
                v = _mm_subs_epu8(v, one);
                acc = _mm_or_si128(acc, v);
                _mm_store_si128(reinterpret_cast<__m128i*>(puddle + i), v);
            }
            anyPud = _mm_movemask_epi8(_mm_cmpeq_epi8(acc, _mm_setzero_si128())) != 0xFFFF;
        }
        for (int w = 0; w < NW; ++w) {
            uint64_t m = iwM[w];
            while (m) {
                int i = (w << 6) + __builtin_ctzll(m);
                m &= m - 1;
                if (ice[i] > 0 && --ice[i] == 0 && t[i] != elem::LAKE) {
                    puddle[i] = (uint8_t)imax(puddle[i], G.R.melt_puddle);
                    anyPud = 1;
                }
                if (wall[i] > 0 && --wall[i] == 0) {
                    puddle[i] = (uint8_t)imax(puddle[i], G.R.melt_puddle);
                    anyPud = 1;
                }
                if (!(ice[i] | wall[i])) clrB(iwM, i);
            }
        }
    }
    void ring_phase(int now) {
        const elem::Rules& R = G.R;
        if (now < R.ring_start || (now - R.ring_start) % R.ring_every != 0 || ring_layer > (imin(G.w, G.h) - 1) / 2 - 1) return;
        for (int i : G.layerCells[ring_layer]) {
            if ((SOLIDM >> t[i]) & 1u) continue;
            if (t[i] == elem::TOWER) {
                int k = towerAt(i);
                if (k >= 0) {
                    for (int m = k; m + 1 < ntow; ++m) tow[m] = tow[m + 1];
                    ntow--;
                }
            }
            t[i] = elem::MAGMA;
            ice[i] = 0;
            wall[i] = 0;
            clrB(iwM, i);
            douse(i);
            puddle[i] = 0;
        }
        ring_layer++;
    }
    void apply_hits(int now) {
        if (!nh) return;
        int total[MAXP] = {};
        uint32_t touched = 0;
        for (int z = 0; z < nh; ++z) {
            const FHit& H = hits[z];
            FP& v = p[H.v];
            if (!v.alive) continue;
            total[H.v] += H.amt;
            touched |= 1u << H.v;
            if (H.stun > v.stun) v.stun = H.stun;
            if (H.stun > 0) v.clear_channels();
            if (H.a >= 0 && H.a != H.v && p[H.a].team != v.team) p[H.a].dealt += H.amt;
        }
        bool anyDead = false;
        for (int s = 0; s < n; ++s) {
            if (!((touched >> s) & 1u) || total[s] == 0) continue;
            FP& v = p[s];
            int by[MAXP] = {};
            for (int z = 0; z < nh; ++z)
                if (hits[z].v == s && hits[z].a >= 0) by[hits[z].a] += hits[z].amt;
            int best = -1;
            for (int a = 0; a < n; ++a) {
                if (a == s || by[a] <= 0 || p[a].team == v.team) continue;
                if (best < 0 || by[a] > by[best] || (by[a] == by[best] && lottery(now, a) < lottery(now, best))) best = a;
            }
            v.hp = (int16_t)(v.hp - total[s]);
            if (best >= 0) {
                v.last_enemy = (int8_t)best;
                v.last_enemy_tick = now;
            }
            if (v.hp <= 0) {
                anyDead = true;
                v.hp = 0;
                v.alive = 0;
                v.died = (int16_t)now;
                occ[IX(v.x, v.y)] = -1;
                v.clear_channels();
                v.jet_dir = -1;
                v.root = v.wet = v.burning = v.pit_safe = v.stun = v.cd = v.move_cd = 0;
                v.gust_power = 0;
                v.tor_x = -1;
                v.steer_dir = -1;
                v.burn_owner = -1;
                v.intent = -1;
                int killer = best;
                if (killer < 0 && now - v.last_enemy_tick <= G.R.credit_window) killer = v.last_enemy;
                if (killer >= 0) p[killer].kills++;
                aliveT[v.team]--;
            }
        }
        if (anyDead)
            for (int s = 0; s < n; ++s) {
                int tm = p[s].team;
                if (aliveT[tm] == 0) {
                    aliveT[tm] = -1;
                    left--;
                    if (nout < MAXP) outOrder[nout++] = (int8_t)tm;
                }
            }
    }

    void tick_once(const Act* acts) {
        const int now = tick;
        nh = 0;
        std::memset(freshM, 0, sizeof freshM);
        bool jet = false, gust = nbr > 0, frz = false, chn = false, shd = false, rnn = nrn > 0, tor = ntr > 0, mov = false, spr = false;
        for (int i = 0; i < n; ++i) {
            FP& q = p[i];
            if (!q.alive) continue;
            q.cd -= q.cd > 0;
            q.move_cd -= q.move_cd > 0;
            q.stun -= q.stun > 0;
            q.root -= q.root > 0;
            q.wet -= q.wet > 0;
            q.burning -= q.burning > 0;
            if (q.burning == 0) q.burn_owner = -1;
            q.pit_safe -= q.pit_safe > 0;
        }
        if (acts)
            for (int i = 0; i < n; ++i) decide(i, acts[i]);
        for (int i = 0; i < n; ++i) {
            const FP& q = p[i];
            if (!q.alive) continue;
            mov |= q.intent >= 0;
            jet |= q.jet_dir >= 0;
            gust |= q.gust_power > 0;
            frz |= q.freeze_power > 0;
            chn |= q.chain_target >= 0;
            shd |= q.shield_dir >= 0;
            rnn |= q.rain_x >= 0;
            tor |= q.tor_x >= 0;
            spr |= q.spray_left > 0;
        }
        if (mov) move_phase();
        orb_phase(now);
        for (int i = 0; i < n; ++i) {
            FP& q = p[i];
            if (!q.alive) continue;
            if (q.chan_el >= 0 && q.chan_start < now) {
                int s = q.slot(q.chan_el);
                if (s < 0 || !source_near(q.chan_el, IX(q.x, q.y))) q.chan_el = -1;
                else {
                    q.sen[s] = (int8_t)imin(G.R.energy_cap, q.sen[s] + G.R.draw_per_tick);
                    if (q.sen[s] >= G.R.energy_cap) q.chan_el = -1;
                }
            }
            if (q.charging && q.charge < G.R.spear_max && q.en(elem::BOLT) >= G.R.spear_cost) {
                q.spend(elem::BOLT, G.R.spear_cost);
                q.charge++;
            }
        }
        if (shd) {
            int8_t o[MAXP];
            int c = gather(o, now, &FP::shield_dir, false);
            for (int z = 0; z < c; ++z) {
                FP& q = p[o[z]];
                int out[3], m = shield_cells(q.x, q.y, q.shield_dir, out);
                q.shield_dir = -1;
                for (int k = 0; k < m; ++k) {
                    int i = out[k];
                    douse(i);
                    puddle[i] = 0;
                    ice[i] = 0;
                    wall[i] = (uint8_t)G.R.wall_ticks;
                    setB(iwM, i);
                }
            }
        }
        if (gust) gust_phase(now);
        if (jet) jet_phase(now);
        if (frz) freeze_phase(now);
        if (chn) chain_phase(now);
        if (spr) flame_phase(now);
        if (nsh) spear_phase(now);
        if (tor) tornado_phase(now);
        if (rnn) rain_phase(now);
        if (nsh) land_shots(now);
        fire_phase();
        if (ntow) collapse_phase(now);
        water_ice();
        ring_phase(now);
        for (int s = 0; s < n; ++s) {
            FP& q = p[s];
            if (!q.alive) continue;
            const int i = IX(q.x, q.y);
            if (is_water(i)) wet_player(q);
            else if (burning(i)) q.wet = 0;
            if (G.bzNear[i]) q.wet = 0;
            if (q.burning > 0) {
                hit(s, q.burn_owner, G.R.burning_dpt, 0);
                if (flammable(i)) ignite(i, q.burn_owner);
            }
            if (t[i] == elem::MAGMA) hit(s, -1, G.R.ring_dpt, 0);
            else if (burn[i] > 0) hit(s, owner[i], G.R.fire_dpt, 0);
        }
        apply_hits(now);
        for (int s = 0; s < n; ++s) {
            FP& q = p[s];
            bool z = false;
            for (int i = 0; i < q.nslots; ++i) z |= q.sen[i] <= 0;
            if (!z) continue;
            int k = 0;
            for (int i = 0; i < q.nslots; ++i) {
                if (q.sen[i] <= 0 && q.sel[i] != q.chan_el) continue;
                q.sel[k] = q.sel[i];
                q.sen[k] = q.sen[i];
                ++k;
            }
            q.nslots = (int8_t)k;
        }
        tick = now + 1;
        if (left <= 1 || tick >= G.R.max_ticks) finished = 1;
    }
    void turn(const Act* acts) {
        for (int k = 0; k < G.R.decision_ticks && !finished; ++k) tick_once(k == 0 ? acts : nullptr);
    }
};

inline void setupGlob(const elem::Engine& e, uint64_t seed) {
    G.R = e.R;
    G.seed = seed;
    G.w = e.w;
    G.h = e.h;
    G.nc = e.w * e.h;
    G.n = (int)e.players.size();
    std::memset(G.srcStatic, 0, sizeof G.srcStatic);
    std::memset(G.bzNear, 0, sizeof G.bzNear);
    for (auto& v : G.layerCells) v.clear();
    for (int i = 0; i < NC; ++i) {
        G.nn9[i] = 0;
        G.layer[i] = 0;
        for (int d = 0; d < 4; ++d) G.nb[i][d] = -1;
    }
    for (int y = 0; y < G.h; ++y)
        for (int x = 0; x < G.w; ++x) {
            int i = y * G.w + x;
            G.cx[i] = (int8_t)x;
            G.cy[i] = (int8_t)y;
            G.layer[i] = (uint8_t)e.layer_of(x, y);
            if (G.layer[i] < 16) G.layerCells[G.layer[i]].push_back(i);
            for (int d = 0; d < 4; ++d) {
                int nx = x + elem::DX[d], ny = y + elem::DY[d];
                if (e.inside(nx, ny)) G.nb[i][d] = (int16_t)(ny * G.w + nx);
            }
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (e.inside(x + dx, y + dy)) G.n9[i][G.nn9[i]++] = (int16_t)((y + dy) * G.w + x + dx);
            for (int dy = -G.R.draw_reach; dy <= G.R.draw_reach; ++dy)
                for (int dx = -G.R.draw_reach; dx <= G.R.draw_reach; ++dx) {
                    if (!e.inside(x + dx, y + dy)) continue;
                    int tt = e.cell(x + dx, y + dy).t;
                    if (tt == elem::BRAZIER) G.srcStatic[elem::FIRE][i] = 1;
                    if (tt == elem::PYLON) G.srcStatic[elem::BOLT][i] = 1;
                    if (tt == elem::CRYSTAL) G.srcStatic[elem::ICE][i] = 1;
                    if (tt == elem::VENT) G.srcStatic[elem::WIND][i] = 1;
                }
            G.bzNear[i] = e.brazier_near(x, y);
        }
    G.ready = true;
}

inline void loadSim(Sim& s, const elem::Engine& e) {
    std::memset(static_cast<void*>(&s), 0, sizeof s);
    std::memset(s.occ, -1, sizeof s.occ);
    std::memset(s.owner, -1, sizeof s.owner);
    s.tick = e.tick;
    s.ring_layer = e.ring_layer;
    s.orb_here = e.orb_here;
    s.orb_next = e.orb_next;
    s.next_id = e.next_shot_id;
    s.finished = e.finished;
    s.n = (int8_t)e.players.size();
    s.nteams = (int8_t)e.R.team_count;
    for (int i = 0; i < G.nc; ++i) {
        const elem::Cell& c = e.cells[(size_t)i];
        s.t[i] = c.t;
        s.burn[i] = (uint8_t)imin(255, c.burn);
        s.age[i] = (uint8_t)imin(250, c.age);
        s.owner[i] = (int8_t)c.owner;
        s.puddle[i] = (uint8_t)imin(255, c.puddle);
        s.ice[i] = (uint8_t)imin(255, c.ice);
        s.wall[i] = (uint8_t)imin(255, c.wall);
        if (c.burn > 0) s.setB(s.burnM, i);
        if (c.t == elem::GRASS || c.t == elem::WOOD) s.setB(s.fuelM, i);
        if (c.ice > 0 || c.wall > 0) s.setB(s.iwM, i);
        if (c.puddle > 0) s.anyPud = 1;
        if (c.t == elem::TOWER && s.ntow < 16) s.tow[s.ntow++] = FTow{(int16_t)i, (int16_t)c.hp, (int8_t)c.hit_by, (int8_t)c.hit_fx, (int8_t)c.hit_fy};
    }
    for (int k = 0; k < s.nteams && k < MAXP; ++k) s.aliveT[k] = 0;
    for (int k = 0; k < s.n; ++k) {
        const elem::Player& q = e.players[(size_t)k];
        FP& f = s.p[k];
        f.hp = (int16_t)q.hp;
        f.x = (int8_t)q.x;
        f.y = (int8_t)q.y;
        f.alive = q.alive;
        f.team = (uint8_t)q.team;
        f.nslots = (int8_t)q.nslots;
        for (int i = 0; i < 5; ++i) {
            f.sel[i] = (int8_t)q.slot_el[i];
            f.sen[i] = (int8_t)q.slot_en[i];
        }
        f.stun = (uint8_t)q.stun;
        f.cd = (uint8_t)q.cd;
        f.move_cd = (uint8_t)q.move_cd;
        f.root = (uint8_t)q.root;
        f.wet = (uint8_t)q.wet;
        f.burning = (uint8_t)q.burning;
        f.pit_safe = (uint8_t)q.pit_safe;
        f.burn_owner = (int8_t)q.burn_owner;
        f.chan_el = (int8_t)q.chan_el;
        f.chan_start = q.chan_start;
        f.charging = q.charging;
        f.charge = (uint8_t)q.charge;
        f.spray_dir = -1;
        f.jet_dir = f.shield_dir = f.tor_x = f.steer_dir = f.rain_x = f.chain_target = f.intent = -1;
        f.last_enemy = (int8_t)q.last_enemy;
        f.last_enemy_tick = imax(-1000000, q.last_enemy_tick);
        f.dealt = q.dealt;
        f.kills = (int16_t)q.kills;
        f.died = (int16_t)q.died_tick;
        if (q.alive) {
            s.occ[IX(q.x, q.y)] = (int8_t)k;
            s.aliveT[q.team]++;
        }
    }
    for (int k = 0; k < s.nteams; ++k) {
        if (s.aliveT[k] == 0) s.aliveT[k] = -1;
        else s.left++;
    }
    for (int tm : e.elim_order) s.outOrder[s.nout++] = (int8_t)tm;
    for (const elem::Shot& q : e.shots) {
        if (s.nsh >= MAXSH) break;
        FShot f;
        f.t0 = q.t0;
        f.t1 = q.t1;
        f.id = q.id;
        f.el = (int8_t)q.el;
        f.owner = (int8_t)q.owner;
        f.skill = (int8_t)q.skill;
        f.x0 = (int8_t)q.x0;
        f.y0 = (int8_t)q.y0;
        f.x = (int8_t)q.x;
        f.y = (int8_t)q.y;
        f.pos = (int8_t)q.pos;
        f.speed = (int8_t)q.speed;
        f.dmg = (int8_t)q.dmg;
        s.sh[s.nsh++] = f;
    }
    for (const elem::Tornado& q : e.tornadoes)
        if (s.ntr < MAXP) s.tr[s.ntr++] = FTor{q.t0, q.end, q.next_move, q.id, (int8_t)q.owner, (int8_t)q.x, (int8_t)q.y, (int8_t)q.kind, (int8_t)q.heading};
    for (const elem::Rain& q : e.rains)
        if (s.nrn < MAXP) s.rn[s.nrn++] = FRain{q.end, (int8_t)q.owner, (int8_t)q.x, (int8_t)q.y};
}

inline elem::Value toValue(const Act& a) {
    switch (a.k) {
        case K_MOVE: return player::move(a.a);
        case K_DRAW: return player::draw(a.a);
        case K_CHARGE: return player::charge();
        case K_CAST:
            switch (a.s) {
                case elem::SK_FLAME:
                case elem::SK_JET:
                case elem::SK_SHIELD:
                case elem::SK_STEER: return player::cast_dir(a.s, a.a);
                case elem::SK_FREEZE: return player::freeze(a.a, a.b, a.p);
                case elem::SK_GUST: return player::gust(a.p);
                case elem::SK_CHAIN: return player::chain(a.a);
                default: return player::cast_at(a.s, a.a, a.b);
            }
        default: return player::idle();
    }
}

}  // namespace fs
// ============================================================================================================
// Brain: heuristic policy (used for everybody inside rollouts), candidate generator, evaluation, plan search.
// ============================================================================================================
namespace br {
using namespace fs;
using elem::BOLT;
using elem::DX;
using elem::DY;
using elem::FIRE;
using elem::ICE;
using elem::WATER;
using elem::WIND;

#ifdef ARENA
static double envP(const char* n, double d) {
    const char* v = std::getenv(n);
    return v ? std::atof(v) : d;
}
#define PV(name, def) static const double name = envP(TAG "_" #name, def);
#else
#define PV(name, def) constexpr double name = def;
#endif
PV(W_EN, 0.55)
PV(W_CEN, 0.09)
PV(W_LATE, 0.35)
PV(W_ORB, 20.0)
PV(W_BURN, 0.80)
PV(W_AGG, 0.12)
PV(W_PIT, 1.2)
PV(W_TOR, 0.24)
PV(W_WIND, 8.0)
PV(P_VENT, 1)
PV(W_SRC, 3.0)
PV(P_NOISE, 18)
PV(P_NS, 4)
PV(P_FIN, 0.25)
PV(W_ROOT, 0.04)
PV(P_H2, 11)
PV(P_H4, 10)
PV(P_H8, 9)
PV(P_S1, 0.8)
PV(P_S2, 1.0)
PV(P_KILL, 0.4)
PV(P_PLACE, 0.575)
PV(P_WE, 0.5)
PV(W_HUNT, 0)
PV(W_MAG, 1.4)
PV(W_EDGE, 16)
PV(W_THROW, 2.5)
PV(P_FZE, 30)
PV(P_DIE, 0.12)
PV(P_U, 60)

struct Nav {
    uint16_t src[5][NC];
    uint16_t cen[NC];
    uint16_t pl[MAXP][NC];
    int8_t magAdj[NC];  // the same for magma (or the ring's next layer, when it is close)
    int8_t pitAdj[NC];  // number of straight directions with a pit within 2 cells
    int32_t late[NC];   // latest tick one can stand here and still walk to the middle without touching magma
};
static Nav nav;
constexpr uint16_t FAR = 9999;

// multi source shortest path in ticks over walkable cells; magma and fire are expensive
static void dijkstra(const Sim& s, uint16_t* D, const int16_t* seeds, int ns) {
    static int16_t bucket[32][NC * 4];
    int bc[32] = {};
    for (int i = 0; i < NC; ++i) D[i] = FAR;
    for (int k = 0; k < ns; ++k) {
        D[seeds[k]] = 0;
        bucket[0][bc[0]++] = seeds[k];
    }
    int left = ns;
    for (int d = 0; left > 0 && d < 2000; ++d) {
        const int b = d & 31;
        for (int k = 0; k < bc[b]; ++k) {
            const int i = bucket[b][k];
            --left;
            if (D[i] != d) continue;
            // leaving i costs the time spent after entering i (water is slow); entering magma or fire hurts
            int c = s.is_water(i) ? 5 : 3;
            if (s.t[i] == elem::MAGMA) c += 16;
            else if (s.burn[i] > 6) c += 6;
            for (int e = 0; e < 4; ++e) {
                const int j = G.nb[i][e];
                if (j < 0 || !s.passable(j) || D[j] <= d + c) continue;
                D[j] = (uint16_t)(d + c);
                const int nb2 = (d + c) & 31;
                if (bc[nb2] < NC * 4) {
                    bucket[nb2][bc[nb2]++] = (int16_t)j;
                    ++left;
                }
            }
        }
        bc[b] = 0;
    }
}

// Widest-path style search from the middle outwards: late(i) = min(own deadline, max over neighbours (late(j) - step)).
static void buildLate(const Sim& s) {
    static std::vector<std::pair<int, int>> heap;
    heap.clear();
    for (int i = 0; i < NC; ++i) nav.late[i] = -100000;
    const int c = IX(G.w / 2, G.h / 2);
    nav.late[c] = 100000;
    heap.push_back({100000, c});
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end());
        auto [v, i] = heap.back();
        heap.pop_back();
        if (v < nav.late[i]) continue;
        for (int d = 0; d < 4; ++d) {
            const int j = G.nb[i][d];
            if (j < 0 || s.t[j] == elem::MAGMA) continue;
            const bool ok = ((PASSM >> s.t[j]) & 1u) != 0;
            if (!ok) continue;
            const int dl = G.R.ring_start + G.layer[j] * G.R.ring_every;
            const int step = s.is_water(j) ? 6 : 4;
            const int nv = imin(dl, v - step);
            if (nv > nav.late[j]) {
                nav.late[j] = nv;
                heap.push_back({nv, j});
                std::push_heap(heap.begin(), heap.end());
            }
        }
    }
}

static void buildNav(const Sim& s) {
    buildLate(s);
    int16_t seeds[NC];
    for (int el = 0; el < 5; ++el) {
        int c = 0;
        for (int i = 0; i < G.nc; ++i) {
            if (!s.passable(i) || s.t[i] == elem::MAGMA || G.layer[i] < s.ring_layer) continue;
            if (el == FIRE && s.burn[i] > 0) continue;
            bool ok;
            if (el == FIRE) ok = G.srcStatic[FIRE][i];
            else if (el == ICE) ok = G.srcStatic[ICE][i];
            else ok = s.source_near(el, i);
            if (ok) seeds[c++] = (int16_t)i;
        }
        dijkstra(s, nav.src[el], seeds, c);
    }
    seeds[0] = (int16_t)IX(G.w / 2, G.h / 2);
    dijkstra(s, nav.cen, seeds, 1);
    for (int k = 0; k < s.n; ++k) {
        if (!s.p[k].alive) continue;
        seeds[0] = (int16_t)IX(s.p[k].x, s.p[k].y);
        dijkstra(s, nav.pl[k], seeds, 1);
    }
    for (int i = 0; i < G.nc; ++i) {
        int c = 0;
        for (int d = 0; d < 4; ++d) {
            int a = G.nb[i][d];
            if (a < 0) continue;
            if (s.t[a] == elem::PIT) ++c;
            else if (s.passable(a)) {
                int b = G.nb[a][d];
                if (b >= 0 && s.t[b] == elem::PIT) ++c;
            }
        }
        nav.pitAdj[i] = (int8_t)c;
        c = 0;
        const int rt = G.R.ring_start + s.ring_layer * G.R.ring_every - s.tick;
        for (int d = 0; d < 4; ++d) {
            int j = i;
            for (int k = 0; k < 2; ++k) {
                j = G.nb[j][d];
                if (j < 0) break;
                if (s.t[j] == elem::MAGMA || (rt < 25 && G.layer[j] == s.ring_layer && s.passable(j))) {
                    ++c;
                    break;
                }
                if (!s.passable(j)) break;
            }
        }
        nav.magAdj[i] = (int8_t)c;
    }
}

// ---- quick estimates --------------------------------------------------------------------------------------------
// Expected damage of being on cell i during the next few ticks.
static int hazard(const Sim& s, int me, int i) {
    int h = 0;
    const FP& q = s.p[me];
    if (s.t[i] == elem::MAGMA) h += 26;
    else if (s.burn[i] > 0) h += 3 * imin(4, s.burn[i]);
    else if (s.t[i] == elem::GRASS && !(s.puddle[i] | s.ice[i])) {
        for (int d = 0; d < 4; ++d) {
            int j = G.nb[i][d];
            if (j >= 0 && s.burn[j] > 0 && s.age[j] >= 3) {
                h += 5;
                break;
            }
        }
    }
    if (G.layer[i] == s.ring_layer) {
        int rt = G.R.ring_start + s.ring_layer * G.R.ring_every - s.tick;
        if (rt >= 0 && rt <= 5) h += 26;
    }
    if (s.nsh) {
        const int x = G.cx[i], y = G.cy[i];
        for (int k = 0; k < s.nsh; ++k) {
            const FShot& f = s.sh[k];
            if (f.skill == elem::SK_STRIKE) {
                if (f.x == x && f.y == y) h += 32;
                else if (s.is_water(i) && s.is_water(IX(f.x, f.y)) && chb(x, y, f.x, f.y) <= 12) h += 40;
            } else if (f.skill == elem::SK_SPEAR) {
                if (f.owner != me) {
                    const int L = f.len();
                    for (int m = f.pos + 1; m <= L; ++m) {
                        auto c = f.at(m);
                        if (c.first == x && c.second == y) {
                            h += f.dmg;
                            break;
                        }
                    }
                }
            } else if (f.skill == elem::SK_FIREBALL) {
                int man = iabs(f.x - x) + iabs(f.y - y);
                if (man == 0) h += q.wet > 0 ? 14 : 34;
                else if (man == 1 && !s.is_water(i)) h += 6;
            } else if (f.skill == elem::SK_ICEBALL) {
                if (chb(f.x, f.y, x, y) <= 1) h += 14;
            }
        }
    }
    for (int k = 0; k < s.ntr; ++k) {
        const FTor& f = s.tr[k];
        int tx = f.x, ty = f.y;
        if (f.heading >= 0) {
            tx += DX[f.heading];
            ty += DY[f.heading];
        }
        const int x = G.cx[i], y = G.cy[i];
        if (chb(tx, ty, x, y) <= 1 || (f.heading < 0 && chb(f.x, f.y, x, y) <= 1)) {
            h += f.kind == elem::TK_FIRE ? 24 : f.kind == elem::TK_STORM ? 12 : 5;
            if (nav.pitAdj[i] && q.pit_safe == 0) h += 20;
        }
    }
    return h;
}

// Damage a jet does to v when pushed towards d.
static int pushValue(const Sim& s, const FP& v, int d, int cells) {
    if (v.root > 0) return 0;
    int x = v.x, y = v.y, extra = 0;
    for (int k = 0; k < cells; ++k) {
        int nx = x + DX[d], ny = y + DY[d];
        if (INS(nx, ny) && s.t[IX(nx, ny)] == elem::PIT) return v.pit_safe > 1 ? extra : 58;
        if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0) return extra + (cells - k) * G.R.jet_impact;
        x = nx;
        y = ny;
        int i = IX(x, y);
        if (s.t[i] == elem::MAGMA) extra = 18;
        else if (s.burn[i] > 0) extra = 6;
        else extra = 0;
    }
    return extra;
}

struct Pick {
    Act a;
    int v = 0;
};
inline void upd(Pick& b, const Act& a, int v) {
    if (v > b.v) {
        b.v = v;
        b.a = a;
    }
}

static int killBonus(int dmg, const FP& v) { return dmg >= v.hp ? 45 : dmg * 2 >= v.hp ? 6 : 0; }

static Pick bestAttack(const Sim& s, int me) {
    Pick best;
    const FP& q = s.p[me];
    const elem::Rules& R = G.R;
    const int fire = q.en(FIRE), water = q.en(WATER), bolt = q.en(BOLT), ice = q.en(ICE), wind = q.en(WIND);
    const int c = q.charging ? q.charge : 0;
    const bool meWater = s.is_water(IX(q.x, q.y));
    // straight lines
    if (water >= R.jet_cost || fire > 0) {
        for (int d = 0; d < 4; ++d) {
            int x = q.x, y = q.y;
            for (int k = 1; k <= R.jet_range; ++k) {
                x += DX[d];
                y += DY[d];
                if (s.stops_beam(x, y)) break;
                const int o = s.occ[IX(x, y)];
                if (o < 0) continue;
                const FP& v = s.p[o];
                if (v.team == q.team) break;
                if (water >= R.jet_cost) {
                    int dmg = R.jet_damage + pushValue(s, v, d, R.jet_push);
                    int val = dmg - 2 + (v.charging && v.charge >= 3 ? 8 : 0);
                    if (v.burning > 6) val -= v.burning / 2;
                    if (c >= R.spear_min) {
                        dmg += R.spear_damage(c);
                        val = dmg + 6 - (c < 6 && bolt > 0 && dmg < v.hp ? 14 : 0);
                        if (meWater) val -= R.spear_damage(c);
                    }
                    upd(best, aCast(elem::SK_JET, d), val + killBonus(dmg, v));
                }
                if (fire > 0 && k <= R.flame_range) {
                    const int vi = IX(v.x, v.y);
                    const bool lake = s.t[vi] == elem::LAKE && s.ice[vi] == 0;
                    int dmg = 4 + (lake ? 0 : 4);
                    int val = dmg + (lake ? 0 : (30 - v.burning) * 6 / 10) + (v.root > 2 || v.stun > 2 ? 5 : 0);
                    if (fire < 2) val = val * 2 / 3;
                    upd(best, aCast(elem::SK_FLAME, d), val + killBonus(dmg + 2, v));
                }
                break;
            }
        }
    }
    for (int e = 0; e < s.n; ++e) {
        const FP& v = s.p[e];
        if (!v.alive || v.team == q.team) continue;
        const int d = chb(q.x, q.y, v.x, v.y);
        if (d > 7) continue;
        const int vi = IX(v.x, v.y);
        const bool vw = s.is_water(vi);
        const int hold = imax(v.root, v.stun);
        if (bolt >= R.chain_cost && d <= R.chain_range && !(vw && meWater)) {
            int val = 12 - 4 + (v.wet > 0 || vw ? 8 : 0);
            for (int f = 0; f < s.n; ++f)
                if (f != e && s.p[f].alive && s.p[f].team != q.team && chb(v.x, v.y, s.p[f].x, s.p[f].y) <= R.chain_jump) {
                    val += 8;
                    break;
                }
            upd(best, aCast(elem::SK_CHAIN, e), val + killBonus(12, v));
        }
        if (bolt >= R.cost[BOLT] && d <= R.range[BOLT] && c < 2) {
            int val = 2;
            if (vw && !meWater) {
                bool exit = false;
                for (int k = 0; k < 4; ++k) {
                    int j = G.nb[vi][k];
                    if (j >= 0 && s.passable(j) && !s.is_water(j)) exit = true;
                }
                val = hold >= 5 || !exit ? 34 : v.move_cd >= 3 ? 16 : 9;
                if (killBonus(40, v) > 40 && val >= 16) val += 25;
            } else if (hold >= 7) {
                val = 26 + killBonus(30, v);
            }
            upd(best, aCast(elem::SK_STRIKE, v.x, v.y), val);
        }
        if (fire >= R.cost[FIRE] && d <= R.range[FIRE]) {
            const bool lake = vw && s.t[vi] == elem::LAKE;
            int full = 12 + (lake ? 0 : v.wet > 0 ? 3 : 4 + (30 - v.burning) * 6 / 10);
            int val = hold > d ? full - 1 : d <= 1 ? full * 6 / 10 : d <= 3 ? full * 35 / 100 + (v.chan_el >= 0 ? 4 : 0) : full * 22 / 100 + (fire >= 8 ? 3 : 0);
            if (s.t[vi] == elem::GRASS && !s.puddle[vi]) val += 3;
            upd(best, aCast(elem::SK_FIREBALL, v.x, v.y), val + (hold > d ? killBonus(12, v) : 0));
        }
        if (c >= R.spear_min && d <= R.spear_range(c) && d >= 1) {
            const int sp = R.spear_speed(c), D = R.spear_damage(c), tt = (d + sp - 1) / sp;
            // clear line?
            bool ok = true;
            FShot f;
            f.x0 = q.x;
            f.y0 = q.y;
            f.x = v.x;
            f.y = v.y;
            for (int m = 1; m < d && ok; ++m) {
                auto cc = f.at(m);
                if (s.stops_beam(cc.first, cc.second) || s.player_at(cc.first, cc.second) >= 0) ok = false;
            }
            if (ok && !(vw && meWater)) {
                int pr = hold > tt ? 10 : tt <= 1 ? 9 : tt == 2 ? 6 : 3;
                int val = D * pr / 10 + (v.wet > 0 ? 4 : 0);
                if (c < 6 && bolt > 0 && D < v.hp) val -= 10;
                upd(best, aCast(elem::SK_SPEAR, v.x, v.y), val + (pr >= 6 ? killBonus(D, v) : 0));
            }
        }
        if (ice > 0 && d <= R.range[ICE] && v.root <= 2) {
            int val = 0;
            if (vw && bolt >= 4) val = 12;
            else if (fire >= 4 && d <= 4) val = v.wet > 0 ? 9 : 14;
            else if (bolt >= 4 && d <= 5) val = 8;
            // hold the victim inside a tornado: ten ticks of root against six of cooldown never lets go
            for (int k = 0; k < s.ntr; ++k) {
                const FTor& t = s.tr[k];
                const int td = chb(t.x, t.y, v.x, v.y);
                if (td > 2) continue;
                const int tv = (t.kind == elem::TK_PLAIN || t.kind == elem::TK_WATER ? 13 : 20) + (t.owner == me ? 4 : 0) - (td == 2 ? 4 : 0);
                val = imax(val, tv);
            }
            // hold the victim on magma, or on a cell the ring is about to turn into magma
            {
                const int lay = G.layer[vi];
                const int due = G.R.ring_start + lay * G.R.ring_every - s.tick;
                if (s.t[vi] == elem::MAGMA || (lay < 10 && due > 0 && due <= 8)) val = imax(val, P_FZE - (s.t[vi] == elem::MAGMA ? 0 : due));
            }
            if (val) upd(best, aCast(elem::SK_FREEZE, v.x, v.y, vw ? imin(ice, 2) : 1), val);
        }
        if (wind >= 6 && d <= R.range[WIND] && d >= 2 && !s.has_tor(me)) {
            int val = 9 + imin(5, wind - 6) + (nav.pitAdj[vi] && v.pit_safe == 0 ? 14 : 0);
            if (s.burning(vi)) val += 8;
            upd(best, aCast(elem::SK_TORNADO, v.x, v.y), val);
        }
    }
    if (wind > 0) {
        for (int P : {1, 3, 6}) {
            if (P > wind || P > R.gust_max) break;
            const int r = R.gust_radius(P);
            int val = -P;
            for (int e = 0; e < s.n; ++e) {
                const FP& v = s.p[e];
                if (!v.alive || e == me) continue;
                const int d = chb(q.x, q.y, v.x, v.y);
                if (d > r || d == 0 || v.root > 0) continue;
                const int sx = v.x > q.x ? 1 : v.x < q.x ? -1 : 0, sy = v.y > q.y ? 1 : v.y < q.y ? -1 : 0;
                int x = v.x, y = v.y, dm = 0;
                for (int k = 0; k < r + 1 - d; ++k) {
                    int nx = x + sx, ny = y + sy;
                    if (INS(nx, ny) && s.t[IX(nx, ny)] == elem::PIT) {
                        dm = v.pit_safe > 1 ? dm : 58;
                        break;
                    }
                    if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0) {
                        dm += (r + 1 - d - k) * R.gust_impact;
                        break;
                    }
                    x = nx;
                    y = ny;
                    if (s.t[IX(x, y)] == elem::MAGMA) dm = 18;
                }
                val += v.team == q.team ? -dm : dm + killBonus(dm, v);
            }
            upd(best, aCast(elem::SK_GUST, 0, 0, P), val);
        }
    }
    // put myself out
    if (q.burning > 12 && water >= R.cost[WATER] && !meWater) upd(best, aCast(elem::SK_WATERBALL, q.x, q.y), q.burning * 7 / 10);
    return best;
}

// Best heading for my own tornado towards the enemy it can hurt most; -1: leave it alone.
static int steerChoice(const Sim& s, int me, int* gain) {
    *gain = 0;
    const FTor* t = nullptr;
    for (int k = 0; k < s.ntr; ++k)
        if (s.tr[k].owner == me) t = &s.tr[k];
    if (!t) return -1;
    const int due = t->next_move - s.tick;
    if (due > 1) return -1;
    int bt = -1, bd = 99;
    for (int e = 0; e < s.n; ++e) {
        const FP& v = s.p[e];
        if (!v.alive || v.team == s.p[me].team) continue;
        int d = (iabs(v.x - t->x) + iabs(v.y - t->y)) + 2 * chb(v.x, v.y, t->x, t->y);
        if (d < bd) {
            bd = d;
            bt = e;
        }
    }
    if (bt < 0) return -1;
    const FP& v = s.p[bt];
    const FP& q = s.p[me];
    auto cost = [&](int x, int y) {
        int c = 4 * chb(x, y, v.x, v.y) + iabs(x - v.x) + iabs(y - v.y);
        if (chb(x, y, q.x, q.y) <= 1) c += 5;
        const int i = IX(x, y);
        if (s.burning(i) && t->kind != elem::TK_STORM) c -= 3;
        return c;
    };
    const int stay = cost(t->x, t->y);
    int cur = stay;
    if (t->heading >= 0) {
        int nx = t->x + DX[t->heading], ny = t->y + DY[t->heading];
        if (s.passable(nx, ny)) cur = cost(nx, ny);
    }
    int b = -1, bv = cur;
    for (int d = 0; d < 4; ++d) {
        int nx = t->x + DX[d], ny = t->y + DY[d];
        if (!s.passable(nx, ny)) continue;
        int c = cost(nx, ny);
        if (c < bv) {
            bv = c;
            b = d;
        }
    }
    *gain = cur - bv;
    return b;
}

enum Mode { M_ACTIVE = 0, M_EVADE = 1, M_STILL = 2, M_HUNT = 3 };

static int stepTo(const Sim& s, int me, const uint16_t* D) {
    const FP& q = s.p[me];
    const int i = IX(q.x, q.y);
    int best = -1, bv = D[i];
    for (int d = 0; d < 4; ++d) {
        int j = G.nb[i][d];
        if (j < 0 || !s.passable(j) || s.occ[j] >= 0) continue;
        int v = D[j] + (s.burn[j] > 0 ? 9 : 0) + (s.t[j] == elem::MAGMA ? 30 : 0);
        if (v < bv) {
            bv = v;
            best = d;
        }
    }
    return best;
}

static Act policy(const Sim& s, int me, int mode) {
    const FP& q = s.p[me];
    if (!q.alive || q.stun > 1) return aIdle();
    const int i = IX(q.x, q.y);
    const bool canMove = q.move_cd <= 2 && q.root <= 2;
    // danger under my feet
    int hz = mode == M_STILL ? 0 : hazard(s, me, i);
    if (hz >= 5 && canMove) {
        int bd = -1, bv = hz - 2;
        for (int d = 0; d < 4; ++d) {
            int j = G.nb[i][d];
            if (j < 0 || !s.passable(j) || s.occ[j] >= 0) continue;
            int v = hazard(s, me, j) + (nav.cen[j] > nav.cen[i] && s.ring_layer + 1 >= G.layer[i] ? 2 : 0);
            if (v < bv) {
                bv = v;
                bd = d;
            }
        }
        if (bd >= 0) return aMove(bd);
        if (hz >= 20) {  // no safe neighbour: run towards the middle
            int d = stepTo(s, me, nav.cen);
            if (d >= 0) return aMove(d);
        }
    }
    if (mode != M_STILL) {
        Pick a;
        if (q.cd <= 1) a = bestAttack(s, me);
        if (s.ntr && a.v < 18 && q.en(WIND) > 0) {
            int gain, d = steerChoice(s, me, &gain);
            if (d >= 0 && gain >= 2) return aCast(elem::SK_STEER, d);
        }
        if (a.v >= (mode == M_EVADE ? 12 : 7)) return a.a;
    }
    // nearest enemy
    int ne = -1, nd = 99;
    for (int e = 0; e < s.n; ++e) {
        const FP& v = s.p[e];
        if (!v.alive || v.team == q.team) continue;
        int d = chb(q.x, q.y, v.x, v.y);
        if (d < nd || (d == nd && ne >= 0 && v.hp < s.p[ne].hp)) {
            nd = d;
            ne = e;
        }
    }
    if (q.charging) return q.charge < G.R.spear_max && q.en(BOLT) > 0 ? aCharge() : (nd > 7 ? aIdle() : aIdle());
    const int rt = G.R.ring_start + s.ring_layer * G.R.ring_every - s.tick;
    if (((G.layer[i] <= s.ring_layer && rt < 30) || nav.late[i] - s.tick < 24) && canMove) {
        int d = stepTo(s, me, nav.cen);
        if (d >= 0) return aMove(d);
    }
    if (q.chan_el >= 0 && nd > 2) return aIdle();
    if (mode == M_STILL) return aIdle();
    // the orb
    const int oc = nav.cen[i];
    if ((s.orb_here || s.orb_next - s.tick <= oc + 4) && oc <= 45 && canMove && oc > 0) {
        int d = stepTo(s, me, nav.cen);
        if (d >= 0) return aMove(d);
    }
    int tot = 0, top = 0;
    for (int k = 0; k < q.nslots; ++k) {
        tot += q.sen[k];
        top = imax(top, q.sen[k]);
    }
    // refill when next to a source of something I hold (or have room for)
    if (nd > 3 || tot <= 4) {
        for (int k = 0; k < q.nslots; ++k)
            if (q.sen[k] <= 9 && s.source_near(q.sel[k], i)) return aDraw(q.sel[k]);
    }
    if (mode == M_EVADE && ne >= 0 && nd <= 4 && canMove) {
        // leave the line of the nearest enemy, keep away
        const FP& v = s.p[ne];
        int bd = -1, bv = 1 << 20;
        for (int d = -1; d < 4; ++d) {
            int j = d < 0 ? i : G.nb[i][d];
            if (j < 0 || (d >= 0 && (!s.passable(j) || s.occ[j] >= 0))) continue;
            int x = G.cx[j], y = G.cy[j];
            int val = hazard(s, me, j) + (x == v.x || y == v.y ? 8 : 0) - 2 * chb(x, y, v.x, v.y) + nav.pitAdj[j] * 3;
            if (val < bv) {
                bv = val;
                bd = d;
            }
        }
        if (bd >= 0) return aMove(bd);
        return aIdle();
    }
    if (P_VENT > 0 && s.tick < 800 && nd > 3 && q.en(WIND) < 7 && nav.src[WIND][i] <= 24) {
        if (s.source_near(WIND, i)) return aDraw(WIND);
        if (canMove && q.en(WIND) < 6) {
            int d = stepTo(s, me, nav.src[WIND]);
            if (d >= 0) return aMove(d);
        }
    }
    if (tot <= 6 || top < 3) {
        int be = -1, bv = FAR;
        for (int el = 0; el < 5; ++el) {
            int v = nav.src[el][i];
            if (v >= FAR) continue;
            if (q.slot(el) < 0 && q.nslots >= G.R.slot_cap) v += 12;
            if (v < bv) {
                bv = v;
                be = el;
            }
        }
        if (be >= 0) {
            if (bv == 0 || s.source_near(be, i)) return aDraw(be);
            if (canMove) {
                int d = stepTo(s, me, nav.src[be]);
                if (d >= 0) return aMove(d);
            }
        }
    }
    if (ne >= 0 && canMove) {
        const FP& v = s.p[ne];
        if (nd > 4) {
            int d = stepTo(s, me, nav.pl[ne]);
            if (d >= 0) return aMove(d);
        } else {
            // line up with the target
            const int dx = v.x - q.x, dy = v.y - q.y;
            if (dx != 0 && dy != 0) {
                int d1 = iabs(dx) <= iabs(dy) ? (dx > 0 ? 1 : 3) : (dy > 0 ? 2 : 0);
                int d2 = iabs(dx) <= iabs(dy) ? (dy > 0 ? 2 : 0) : (dx > 0 ? 1 : 3);
                for (int d : {d1, d2}) {
                    int j = G.nb[i][d];
                    if (j >= 0 && s.passable(j) && s.occ[j] < 0 && s.burn[j] == 0 && s.t[j] != elem::MAGMA) return aMove(d);
                }
            } else if (nd > 2) {
                int d = dx > 0 ? 1 : dx < 0 ? 3 : dy > 0 ? 2 : 0;
                int j = G.nb[i][d];
                if (j >= 0 && s.passable(j) && s.occ[j] < 0 && s.burn[j] == 0 && s.t[j] != elem::MAGMA) return aMove(d);
            }
        }
    }
    if (q.en(BOLT) >= 2 && nd <= 6 && q.cd > 1) return aCharge();
    return aIdle();
}

// ---- evaluation ---------------------------------------------------------------------------------------------------
struct Ctx {
    int me = 0, team = 0, N = 2;
    double kp = 70, pp = 100, D = 90, we = 85, es = 1;
    int kills0 = 0;
    int nout0 = 0;
};
static Ctx C;
static double utab[256];

static void initU() {
    for (int h = 0; h < 256; ++h) utab[h] = 1.0 - std::exp(-h / P_U);
}
inline double U(double h) {
    if (h <= 0) return 0;
    if (h >= 255) return utab[255];
    int k = (int)h;
    return utab[k] + (utab[imin(255, k + 1)] - utab[k]) * (h - k);
}

static double energyValue(const Sim& s, const FP& q, int seat) {
    static const double wel[5] = {1.1, 1.1, 1.0, 0.9, 1.1};
    double v = 0;
    for (int k = 0; k < q.nslots; ++k) {
        int e = q.sen[k];
        double a = imin(e, 6) + 0.5 * imax(0, e - 6);
        v += wel[(int)q.sel[k]] * a;
    }
    if (q.charging) v += 0.9 * q.charge;
    if (s.tick < 900) {
        const int w = imin(6, q.en(WIND));
        const bool tor = s.ntr && s.has_tor(seat);
        v += (tor ? 0.5 : 1.0) * W_WIND * w / 6.0;
    }
    return v;
}

static double effHp(const Sim& s, const FP& q) {
    double h = q.hp;
    if (q.burning > 0) {
        const int i = IX(q.x, q.y);
        double k = W_BURN;
        if (nav.src[WATER][i] <= 6) k *= 0.6;
        h -= k * q.burning;
        if (h < 1) h = 1 + 0.02 * q.hp;
    }
    const int i = IX(q.x, q.y);
    if (s.t[i] == elem::MAGMA) h -= 8.0 * imin(6, imax(q.move_cd, q.root) + 1);
    else if (s.burn[i] > 0) h -= 3.0 * imin(4, imax(q.move_cd, q.root) + 1);
    if (h < 1) h = 1;
    return h;
}

static double evaluate(const Sim& s) {
    const FP& m = s.p[C.me];
    double v = 0;
    v += C.kp * (m.kills - C.kills0);
    if (!m.alive) {
        v -= P_DIE * C.D;
    } else {
        double h = effHp(s, m);
        const int i = IX(m.x, m.y);
        // pending shots that will hit me where I stand
        if (s.nsh) {
            int hz = 0;
            for (int k = 0; k < s.nsh; ++k) {
                const FShot& f = s.sh[k];
                if (f.skill == elem::SK_STRIKE && f.x == m.x && f.y == m.y && f.t1 - s.tick <= imax(m.root, m.move_cd)) hz += 30;
            }
            h = h - hz < 1 ? 1 : h - hz;
        }
        {
            const int held = imax(m.root, imax(m.stun, m.move_cd));
            const int dl = G.layer[i] < 10 ? G.R.ring_start + G.layer[i] * G.R.ring_every - s.tick : 999;
            if (s.t[i] != elem::MAGMA && dl > 0 && held > dl) h = std::max(1.0, h - 8.0 * imin(8, held - dl));
        }
        v += C.D * U(h);
        v += W_EN * C.es * energyValue(s, m, C.me);
        v -= 0.25 * m.stun + 0.12 * m.root + (m.wet > 0 ? 0.6 : 0);
        // ring
        const int L = G.layer[i];
        const int due = G.R.ring_start + L * G.R.ring_every - s.tick;
        if (s.t[i] != elem::MAGMA && L < 10 && due < 30) v -= (30 - due) * 0.12;
        const int slack = nav.late[i] - s.tick;
        if (slack < 45) v -= W_LATE * imin(70, 45 - slack);
        if (slack < 100) v -= 0.03 * imin(100, 100 - slack);
        v -= W_CEN * nav.cen[i] * (s.tick > 40 ? 1.0 : 0.5) / 3.0 * (1.0 + s.tick / 400.0);
        // orb
        const int wait = s.orb_here ? 0 : s.orb_next - s.tick;
        if (wait < 60) {
            double t = imax(wait, nav.cen[i]);
            double o = W_ORB * std::exp(-t / 25.0);
            for (int e = 0; e < s.n; ++e)
                if (s.p[e].alive && s.p[e].team != C.team && nav.cen[IX(s.p[e].x, s.p[e].y)] < nav.cen[i]) {
                    o *= 0.6;
                    break;
                }
            v += o;
        }
        {
            double bestS = 0;
            for (int k = 0; k < m.nslots; ++k) {
                const int el = m.sel[k];
                const double need = (12 - m.sen[k]) / 12.0;
                const double near = std::exp(-(double)nav.src[el][i] / 18.0);
                bestS = std::max(bestS, need * near);
            }
            v += W_SRC * bestS;
        }
        // the ring's edge: a freeze holds me on a cell that is about to turn, a tornado or wind throws me into magma
        const bool soon = s.t[i] != elem::MAGMA && L < 10 && due < 14;
        if (soon || nav.magAdj[i]) {
            double iceT = 0, windT = 0;
            for (int e = 0; e < s.n; ++e) {
                const FP& q = s.p[e];
                if (!q.alive || q.team == C.team) continue;
                const int d = chb(m.x, m.y, q.x, q.y);
                const double f = d <= 6 ? 1.0 : d <= 9 ? 0.6 : 0.15;
                if (q.en(ICE) > 0) iceT = std::max(iceT, f);
                if (q.en(WIND) >= 2) windT = std::max(windT, 0.6 * f);
            }
            for (int k = 0; k < s.ntr; ++k)
                if (s.tr[k].owner != C.me && chb(m.x, m.y, s.tr[k].x, s.tr[k].y) <= 5) windT = 1.4;
            if (soon) v -= W_EDGE * (0.2 + iceT) * imin(10, 14 - due) / 10.0 * C.D / 100.0;
            if (nav.magAdj[i]) v -= nav.magAdj[i] * (W_MAG + W_THROW * windT * C.D / 100.0);
        }
        if (nav.pitAdj[i] && m.pit_safe < 6) v -= W_PIT * nav.pitAdj[i];
    }
    int nearest = 99;
    double hunt = 0;
    for (int e = 0; e < s.n; ++e) {
        const FP& q = s.p[e];
        if (e == C.me) continue;
        if (q.team == C.team) {
            v += 0.5 * C.D * U(q.alive ? effHp(s, q) : 0);
            continue;
        }
        if (!q.alive) {
            v += 0.5 * C.pp * (m.alive ? 1 : 0.3);
            continue;
        }
        double h = effHp(s, q);
        v -= C.we * U(h);
        v += 0.25 * q.stun + W_ROOT * q.root;
        if (m.alive) {
            int d = chb(m.x, m.y, q.x, q.y);
            nearest = imin(nearest, d + (q.hp > 60 ? 1 : 0));
            if (C.N > 2 && h < 70 && m.hp > 25) {
                const double pull = W_HUNT * C.kp * (1.0 - U(h) / U(100)) * std::exp(-imax(0, d - 3) / 6.0);
                hunt = std::max(hunt, pull);
            }
        }
        if (C.N == 2) v -= 0.35 * W_EN * energyValue(s, q, e);
    }
    v += hunt;
    if (nearest < 99) {
        int tot = 0;
        for (int k = 0; k < m.nslots; ++k) tot += m.sen[k];
        v -= W_AGG * imax(0, nearest - 3) * imin(24, tot) / 24.0 * (m.hp >= 50 ? 1.0 : 0.4);
    }
    for (int k = 0; k < s.ntr; ++k) {
        const FTor& t = s.tr[k];
        const FP& o = s.p[t.owner];
        const int rem = imin(60, t.end - s.tick);
        const double per = t.kind == elem::TK_FIRE ? 6 : t.kind == elem::TK_STORM ? 8 : 3;
        const double grip = (o.alive && o.en(WIND) >= 2 ? 1.0 : 0.45) * rem / 3.0 * per * W_TOR;
        double worst = 0;
        for (int e = 0; e < s.n; ++e) {
            const FP& q = s.p[e];
            if (!q.alive || (e != C.me && t.owner != C.me && C.N > 2)) continue;
            const int d = chb(q.x, q.y, t.x, t.y);
            if (d > 12) continue;
            const double f = d <= 1 ? 1.0 : d == 2 ? 0.8 : d == 3 ? 0.65 : d == 4 ? 0.5 : d <= 7 ? 0.33 : 0.18;
            if (e == C.me) v -= grip * f * (t.owner == C.me ? 0.4 : 1.0) * C.D / 90.0;
            else if (q.team != C.team && t.owner == C.me) worst = std::max(worst, grip * f * C.we / 85.0);
        }
        v += worst;
    }
    return v;
}

// ---- candidates ----------------------------------------------------------------------------------------------------
struct CandList {
    Act a[160];
    int n = 0;
    void add(const Act& x) {
        if (n >= 160) return;
        for (int i = 0; i < n; ++i)
            if (a[i] == x) return;
        a[n++] = x;
    }
};

static void gen(const Sim& s, int me, CandList& L, bool full) {
    const FP& q = s.p[me];
    L.n = 0;
    L.add(aIdle());
    if (!q.alive || q.stun > 1) return;
    const elem::Rules& R = G.R;
    const int i = IX(q.x, q.y);
    const bool canMove = q.move_cd <= 2 && q.root <= 2;
    if (canMove)
        for (int d = 0; d < 4; ++d) {
            int j = G.nb[i][d];
            if (j >= 0 && s.passable(j) && s.occ[j] < 0) L.add(aMove(d));
        }
    for (int el = 0; el < 5; ++el)
        if (q.chan_el != el && q.en(el) < R.energy_cap && s.source_near(el, i)) L.add(aDraw(el));
    if (!q.charging && q.en(BOLT) >= 2) L.add(aCharge());
    const int wind = q.en(WIND);
    if (wind >= R.steer_cost && s.ntr && s.has_tor(me))
        for (int d = 0; d < 4; ++d) L.add(aCast(elem::SK_STEER, d));
    if (q.cd > 1) return;
    const int fire = q.en(FIRE), water = q.en(WATER), bolt = q.en(BOLT), ice = q.en(ICE);
    // enemies by distance
    int es[MAXP], ed[MAXP], ne = 0;
    for (int e = 0; e < s.n; ++e) {
        const FP& v = s.p[e];
        if (!v.alive || v.team == q.team) continue;
        int d = chb(q.x, q.y, v.x, v.y);
        if (d > 11) continue;
        int k = ne++;
        while (k > 0 && ed[k - 1] > d) {
            ed[k] = ed[k - 1];
            es[k] = es[k - 1];
            --k;
        }
        ed[k] = d;
        es[k] = e;
    }
    // directional skills
    for (int d = 0; d < 4; ++d) {
        bool foe5 = false, foe3 = false, fireLine = false;
        int x = q.x, y = q.y;
        for (int k = 1; k <= R.jet_range; ++k) {
            x += DX[d];
            y += DY[d];
            if (!INS(x, y)) break;
            const int j = IX(x, y);
            // somebody on the line or able to step on it
            for (int z = 0; z < ne; ++z) {
                const FP& v = s.p[es[z]];
                int man = iabs(v.x - x) + iabs(v.y - y);
                if (man <= 1) {
                    foe5 = true;
                    if (k <= R.flame_range) foe3 = true;
                }
            }
            if (s.burn[j] > 0 && k <= 2) fireLine = true;
            if (s.stops_beam(x, y)) {
                if (s.t[j] == elem::TOWER) foe5 = true;
                break;
            }
        }
        if (water >= R.jet_cost && (foe5 || fireLine || q.burning > 0)) L.add(aCast(elem::SK_JET, d));
        if (fire >= R.flame_cost && foe3) L.add(aCast(elem::SK_FLAME, d));
        if (ice >= R.cost[ICE] && ne && ed[0] <= 7) {
            const FP& v = s.p[es[0]];
            int dx = v.x - q.x, dy = v.y - q.y;
            if (dx * DX[d] + dy * DY[d] > 0) L.add(aCast(elem::SK_SHIELD, d));
        }
    }
    if (wind > 0 && ne && ed[0] <= 4) {
        for (int P = 1; P <= imin(wind, R.gust_max); ++P)
            if (ed[0] <= R.gust_radius(P) + 1 || (P == 6 && s.nsh)) L.add(aCast(elem::SK_GUST, 0, 0, P));
    } else if (wind >= 4 && s.nsh) {
        L.add(aCast(elem::SK_GUST, 0, 0, imin(wind, 4)));
    }
    if (water >= R.cost[WATER] && (q.burning > 6 || s.burn[i] > 0)) L.add(aCast(elem::SK_WATERBALL, q.x, q.y));
    const int maxE = full ? 3 : 2;
    for (int z = 0; z < ne && z < maxE; ++z) {
        const int e = es[z], d = ed[z];
        const FP& v = s.p[e];
        const int vi = IX(v.x, v.y);
        const bool vw = s.is_water(vi);
        if (bolt >= R.chain_cost && d <= R.chain_range) L.add(aCast(elem::SK_CHAIN, e));
        // aimed at the target's cell and the cells it can step to
        for (int k = -1; k < 4; ++k) {
            int j = k < 0 ? vi : G.nb[vi][k];
            if (j < 0) continue;
            if (k >= 0 && !s.passable(j)) continue;
            const int tx = G.cx[j], ty = G.cy[j], dd = chb(q.x, q.y, tx, ty);
            if (fire >= R.cost[FIRE] && dd <= R.range[FIRE]) L.add(aCast(elem::SK_FIREBALL, tx, ty));
            if (bolt >= R.cost[BOLT] && dd <= R.range[BOLT] && (k < 0 || !vw || full)) L.add(aCast(elem::SK_STRIKE, tx, ty));
            if (q.charging && q.charge >= R.spear_min && dd <= R.spear_range(q.charge) && dd > 0) L.add(aCast(elem::SK_SPEAR, tx, ty));
            if (ice > 0 && dd <= R.range[ICE] && (k < 0 || full)) {
                L.add(aCast(elem::SK_FREEZE, tx, ty, 1));
                if (vw && ice >= 3 && k < 0) L.add(aCast(elem::SK_FREEZE, tx, ty, 3));
            }
            if (wind >= R.cost[WIND] && dd <= R.range[WIND] && s.passable(j)) L.add(aCast(elem::SK_TORNADO, tx, ty));
            if (k < 0) {
                if (water >= R.cost[WATER] && dd <= R.range[WATER]) L.add(aCast(elem::SK_WATERBALL, tx, ty));
                if (water >= R.rain_cost && dd <= R.rain_range) L.add(aCast(elem::SK_RAIN, tx, ty));
            }
        }
        // water a bit farther along the same pool: strike it from outside
        if (bolt >= R.cost[BOLT] && vw && d > R.range[BOLT] - 1 && z == 0) {
            int c = s.water_comp(vi);
            int bj = -1, bd = 99;
            for (int k = 0; k < c; ++k) {
                int j = g_comp[k], dd = chb(q.x, q.y, G.cx[j], G.cy[j]);
                if (dd <= R.range[BOLT] && chb(v.x, v.y, G.cx[j], G.cy[j]) < bd) {
                    bd = chb(v.x, v.y, G.cx[j], G.cy[j]);
                    bj = j;
                }
            }
            if (bj >= 0) L.add(aCast(elem::SK_STRIKE, G.cx[bj], G.cy[bj]));
        }
    }
    // towers near an enemy
    if (ne && s.ntow)
        for (int k = 0; k < s.ntow; ++k) {
            const int tx = G.cx[s.tow[k].i], ty = G.cy[s.tow[k].i];
            bool nearE = false;
            for (int z = 0; z < ne && z < 3; ++z) nearE = nearE || iabs(s.p[es[z]].x - tx) + iabs(s.p[es[z]].y - ty) <= 3;
            if (!nearE || s.tow[k].hp > 30) continue;
            if (bolt >= R.cost[BOLT] && chb(q.x, q.y, tx, ty) <= R.range[BOLT]) L.add(aCast(elem::SK_STRIKE, tx, ty));
            if (fire >= R.cost[FIRE] && s.tow[k].hp <= 12 && chb(q.x, q.y, tx, ty) <= R.range[FIRE]) L.add(aCast(elem::SK_FIREBALL, tx, ty));
        }
}

// ---- plans and rollouts ----------------------------------------------------------------------------------------------
constexpr int HMAX = 16;
struct Plan {
    Act g[HMAX];
    uint8_t set[HMAX];  // 0: policy, 1: explicit, 2: draw a random candidate (then becomes explicit)
    double v = -1e18;
    Plan() { std::memset(set, 0, sizeof set); }
};

static uint64_t rngs = 88172645463325252ull;
inline uint32_t rnd() {
    rngs ^= rngs << 13;
    rngs ^= rngs >> 7;
    rngs ^= rngs << 17;
    return (uint32_t)(rngs >> 20);
}

struct Scen {
    uint32_t seed = 0;   // common random numbers: the same noise for every plan
    int noise = 0;       // percent of decisions in which a foe does something else
    int mode[MAXP];
    Act first[MAXP][HMAX];
    uint8_t set[MAXP][HMAX];
    double w = 1;
};
static Scen SC[10];
static int nSC = 0;
static int HOR = 11;
static long nRoll = 0;
static uint32_t activeMask = 0;  // seats close enough to matter

static double rollout(const Sim& base, Plan& P, const Scen& sc, int me) {
    static Sim s;
    s.copyFrom(base);
    ++nRoll;
    Act acts[MAXP];
    CandList cl;
    double acc = 0;
    for (int k = 0; k < HOR && !s.finished; ++k) {
        for (int i = 0; i < s.n; ++i) {
            if (!s.p[i].alive) {
                acts[i] = aIdle();
                continue;
            }
            if (i == me) {
                if (k < HMAX && P.set[k] == 2) {
                    gen(s, me, cl, false);
                    P.g[k] = cl.a[rnd() % (uint32_t)cl.n];
                    P.set[k] = 1;
                }
                if (k < HMAX && P.set[k] == 1) {
                    acts[i] = P.g[k];
                    if (acts[i].k == K_CAST && !s.legalCast(me, acts[i])) acts[i] = policy(s, me, M_ACTIVE);
                } else {
                    acts[i] = policy(s, me, M_ACTIVE);
                }
            } else if (k < HMAX && sc.set[i][k]) {
                acts[i] = sc.first[i][k];
            } else if ((activeMask >> i) & 1u) {
                uint32_t r = 0;
                if (sc.noise) {
                    r = (sc.seed + (uint32_t)(i * 131 + k)) * 2654435761u;
                    r ^= r >> 15;
                    r *= 2246822519u;
                    r ^= r >> 13;
                }
                if (sc.noise && (int)(r % 100u) < sc.noise) {
                    const int d = (int)((r >> 8) & 7u);
                    const FP& f = s.p[i];
                    int j = d < 4 ? G.nb[IX(f.x, f.y)][d] : -1;
                    if (d >= 6) acts[i] = policy(s, i, sc.mode[i] == M_ACTIVE ? M_EVADE : M_ACTIVE);
                    else if (j >= 0 && s.passable(j) && s.occ[j] < 0 && s.t[j] != elem::MAGMA) acts[i] = aMove(d);
                    else acts[i] = aIdle();
                } else {
                    acts[i] = policy(s, i, sc.mode[i]);
                }
            } else {
                acts[i] = (k & 3) ? aIdle() : policy(s, i, M_EVADE);
            }
        }
        s.turn(acts);
        if (!s.p[me].alive) break;
    }
    acc += evaluate(s);
    return acc;
}

}  // namespace br
// ---- search -----------------------------------------------------------------------------------------------------------
static double cpuMs() {
    timespec t;
#ifdef ARENA
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
#else
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
#endif
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6;
}

namespace br {

struct Node {
    Act a;
    Plan best;
    double v = -1e18, v0 = -1e18;
    int tries = 0;
};
static Node nodes[200];
static Plan prevPlan;
static bool havePrev = false;
static double lastV = 0;

static void setCtx(const Sim& s, int me) {
    C.me = me;
    C.team = s.p[me].team;
    C.N = s.nteams;
    const double N = s.nteams;
    C.kp = 35.0 * N / (N - 1.0);
    C.pp = 100.0 / (N - 1.0);
    const int foes = imax(1, s.left - 1);
    C.D = C.pp * foes * 0.6 + C.kp * foes * P_KILL;
    C.we = P_WE * (C.kp + C.pp);
    C.es = 1;
    C.kills0 = s.p[me].kills;
}

static double evalAll(const Sim& root, Plan& P, int me, double cut, double* v0out) {
    double sum = 0, w = 0;
    for (int k = 0; k < nSC; ++k) {
        double v = rollout(root, P, SC[k], me);
        if (k == 0) {
            if (v0out) *v0out = v;
            if (v < cut) return -1e17 + v;
        }
        sum += v * SC[k].w;
        w += SC[k].w;
    }
    return sum / w;
}

static Act bestResponse(const Sim& root, int e, double tEnd, int maxTry, Plan& out) {
    Ctx save = C;
    const int saveH = HOR;
    HOR = imin(HOR, 8);
    setCtx(root, e);
    Scen sc;
    std::memset(sc.set, 0, sizeof sc.set);
    for (int i = 0; i < root.n; ++i) sc.mode[i] = M_ACTIVE;
    CandList cl;
    gen(root, e, cl, false);
    double bv = -1e18;
    Plan P;
    double v = rollout(root, P, sc, e);
    out = P;
    bv = v + 0.5;
    for (int i = 0; i < cl.n && i < maxTry; ++i) {
        Plan Q;
        Q.g[0] = cl.a[i];
        Q.set[0] = 1;
        v = rollout(root, Q, sc, e);
        if (v > bv) {
            bv = v;
            out = Q;
        }
        if ((i & 7) == 7 && cpuMs() > tEnd) break;
    }
    C = save;
    HOR = saveH;
    return out.set[0] ? out.g[0] : policy(root, e, M_ACTIVE);
}

static Act search(const Sim& root, int me, double t0, double tEnd) {
    setCtx(root, me);
    const FP& q = root.p[me];
    {
        int al = 0;
        for (int e = 0; e < root.n; ++e) al += root.p[e].alive;
        HOR = (int)(al <= 2 ? P_H2 : al <= 4 ? P_H4 : P_H8);
    }
    // who matters
    activeMask = 0;
    int near[MAXP], nd[MAXP], nn = 0;
    for (int e = 0; e < root.n; ++e) {
        const FP& v = root.p[e];
        if (!v.alive || e == me) continue;
        int d = chb(q.x, q.y, v.x, v.y);
        if (d <= 9) activeMask |= 1u << e;
        if (v.team == q.team) continue;
        int k = nn++;
        while (k > 0 && nd[k - 1] > d) {
            nd[k] = nd[k - 1];
            near[k] = near[k - 1];
            --k;
        }
        nd[k] = d;
        near[k] = e;
    }
    nSC = 2;
    for (int k = 0; k < 10; ++k) {
        std::memset(SC[k].set, 0, sizeof SC[k].set);
        SC[k].seed = rnd();
        SC[k].noise = (int)P_NOISE;
        SC[k].w = 1.0;
        for (int i = 0; i < root.n; ++i) SC[k].mode[i] = (k == 1 || k == 4 || k == 7) ? M_EVADE : M_ACTIVE;
    }
    SC[0].noise = 0;
    SC[0].w = 1.0;
    SC[1].w = P_S1;
    // the nearest enemies answer with their own best action
    bool br = false;
    for (int k = 0; k < nn && k < 2; ++k) {
        if (nd[k] > 9 || root.p[near[k]].stun > 1) continue;
        Plan P;
        Act a = bestResponse(root, near[k], t0 + (tEnd - t0) * 0.3, 60, P);
        SC[2].first[near[k]][0] = a;
        SC[2].set[near[k]][0] = 1;
        br = true;
    }
    if (br) SC[2].w = P_S2;
    nSC = imax(2, (int)P_NS);
    setCtx(root, me);
    static CandList cl;
    gen(root, me, cl, true);
    cl.add(policy(root, me, M_ACTIVE));
    int n = cl.n;
    for (int i = 0; i < n; ++i) {
        Node& N = nodes[i];
        N.a = cl.a[i];
        N.best = Plan();
        N.best.g[0] = N.a;
        N.best.set[0] = 1;
        N.tries = 0;
        N.v = -1e18;
    }
    // first pass: everything on two scenarios, then the better part on the others
    const int allSC = nSC;
    int done = 0;
    nSC = imin(2, allSC);
    for (int i = 0; i < n; ++i) {
        Node& N = nodes[i];
        N.v = evalAll(root, N.best, me, -1e18, &N.v0);
        ++done;
        if ((i & 3) == 3 && cpuMs() > tEnd) break;
    }
    n = done;
    std::sort(nodes, nodes + n, [](const Node& a, const Node& b) { return a.v > b.v; });
    nSC = allSC;
    {
        const int keep = imin(n, 16);
        int i = 0;
        for (; i < keep; ++i) {
            if (i >= 6 && cpuMs() > t0 + (tEnd - t0) * 0.6) break;
            Node& N = nodes[i];
            double w = SC[0].w + SC[1].w, sum = N.v * w;
            for (int k = 2; k < nSC; ++k) {
                sum += SC[k].w * rollout(root, N.best, SC[k], me);
                w += SC[k].w;
            }
            N.v = sum / w;
            N.best.v = N.v;
        }
        n = i;
    }
    if (havePrev) {
        Plan P;
        for (int k = 0; k + 1 < HMAX; ++k) {
            P.g[k] = prevPlan.g[k + 1];
            P.set[k] = prevPlan.set[k + 1];
        }
        if (!P.set[0]) {
            P.g[0] = policy(root, me, M_ACTIVE);
            P.set[0] = 1;
        }
        for (int i = 0; i < n; ++i)
            if (nodes[i].a == P.g[0]) {
                double v0;
                double v = evalAll(root, P, me, -1e18, &v0) + 0.15;
                if (v > nodes[i].v) {
                    nodes[i].v = v;
                    nodes[i].v0 = v0;
                    nodes[i].best = P;
                }
                break;
            }
    }
    std::sort(nodes, nodes + n, [](const Node& a, const Node& b) { return a.v > b.v; });
    // refine: mutate later steps of the plans of the best first actions
    const int K = imin(n, 14);
    int it = 0;
    const double tMut = tEnd - (tEnd - t0) * P_FIN;
    while (cpuMs() < tMut && it < 20000) {
        ++it;
        // rank weighted choice
        int r = (int)(rnd() % 100);
        int k = r < 34 ? 0 : r < 52 ? 1 : r < 64 ? 2 : r < 73 ? 3 : (int)(rnd() % (uint32_t)K);
        if (k >= K) k = 0;
        Node& N = nodes[k];
        N.tries++;
        Plan P = N.best;
        const int m = 1 + (rnd() % 3 == 0);
        for (int z = 0; z < m; ++z) {
            int st = 1 + (int)(rnd() % (uint32_t)imin(6, HOR - 1));
            if (rnd() % 5 == 0) P.set[st] = 0;
            else P.set[st] = 2;
        }
        double v0;
        double v = evalAll(root, P, me, N.v0 - 12.0, &v0);
        if (v > N.v) {
            N.v = v;
            N.v0 = v0;
            N.best = P;
            // keep the top sorted
            while (k > 0 && nodes[k].v > nodes[k - 1].v) {
                std::swap(nodes[k], nodes[k - 1]);
                --k;
            }
        }
    }
    // finals: fresh noise for the best few, so that a plan living off one lucky foe model is found out
    const int F = imin(n, 6);
    double fs[6] = {}, fw = 0;
    int rounds = 0;
    while (F > 1 && rounds < 24) {
        Scen sc;
        std::memset(sc.set, 0, sizeof sc.set);
        sc.seed = rnd();
        sc.noise = (int)P_NOISE + 6;
        for (int i = 0; i < root.n; ++i) sc.mode[i] = rounds % 3 == 1 ? M_EVADE : M_ACTIVE;
        if (rounds % 3 == 2)
            for (int i = 0; i < root.n; ++i)
                if (SC[2].set[i][0]) {
                    sc.set[i][0] = 1;
                    sc.first[i][0] = SC[2].first[i][0];
                }
        for (int i = 0; i < F; ++i) fs[i] += rollout(root, nodes[i].best, sc, me);
        ++rounds;
        fw += 1;
        if (cpuMs() > tEnd) break;
    }
    if (fw > 0) {
        for (int i = 0; i < F; ++i) nodes[i].v = (nodes[i].v * nSC + fs[i]) / (nSC + fw);
        int b = 0;
        for (int i = 1; i < F; ++i)
            if (nodes[i].v > nodes[b].v) b = i;
        std::swap(nodes[0], nodes[b]);
    }
    prevPlan = nodes[0].best;
    havePrev = true;
    lastV = nodes[0].v;
    return nodes[0].a;
}

}  // namespace br

#ifdef ARENA
static double envNum(const char* n, double d) {
    const char* v = std::getenv(n);
    return v ? std::atof(v) : d;
}
static double BUDGET = envNum("BOT_MS", 5.0);
#else
static double BUDGET = 19.0;
static const double SLOW_MS = 27.0;
#endif

elem::Value decide(const player::Game& g) {
    static double lastEnd = -1;
    static int decisions = 0;
    double t0 = cpuMs();
#ifndef ARENA
    if (lastEnd >= 0 && g.turn > 0) t0 = lastEnd;
#endif
    const elem::Engine& e = g.e;
    if (e.w * e.h > fs::NC || (int)e.players.size() > fs::MAXP) return player::idle();
    if (!fs::G.ready || g.turn == 0 || fs::G.seed != g.seed) {
        fs::setupGlob(e, g.seed);
        br::initU();
        br::havePrev = false;
    }
    static fs::Sim root;
    fs::loadSim(root, e);
    br::buildNav(root);
    double b = BUDGET;
#ifndef ARENA
    // a stall of the machine is billed as our CPU time: after one, keep a wider margin for the rest of the match
    static int slow = 0;
    if (g.turn == 0) {
        slow = 0;
        b = 200.0;
    } else if (slow) {
        b = slow == 1 ? 14.0 : 10.0;
    }
#endif
    fs::Act a = br::search(root, g.me, t0, t0 + b);
    ++decisions;
    elem::Value v = fs::toValue(a);
    const double now = cpuMs();
#ifndef ARENA
    if (lastEnd >= 0 && g.turn > 0 && now - lastEnd > SLOW_MS) ++slow;
#endif
    lastEnd = now;
    return v;
}
