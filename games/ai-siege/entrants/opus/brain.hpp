// Program library shared by every unit and turret. bot.cpp feeds it JSON observations.
#pragma once
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include "engine.hpp"

namespace {
using siege::i64;
using siege::Rules;
using siege::Rect;
using namespace siege;

constexpr double PI = 3.14159265358979323846;
constexpr int K_BOMB = 100;

struct OUnit { int id = 0, type = 0; bool enemy = false; double x = 0, y = 0, vx = 0, vy = 0; int hp = 0, cd = 0; bool bomb = false; int module = -1; };
struct OBld { int id = 0, type = 0, x = 0, y = 0, size = 1, hp = 0, left = 0; };
struct OProj { int id = 0, kind = 0; bool enemy = false; double x = 0, y = 0, vx = 0, vy = 0; bool locked = false; int impact = -1, target = -1; };
struct Msg { int from = 0; std::string text; };
struct Mem { int slot = 0, from = 0, tick = 0; std::string text; };
struct Obs {
    int tick = 0, money = 0;
    double x = 0, y = 0, vx = 0, vy = 0;
    int hp = 0, cd = 0, aim = 0, left = 0, throttle = 150, limit = 0;
    bool bomb = false;
    std::vector<OUnit> units;
    std::vector<OBld> blds;
    std::vector<OProj> projs;
    std::vector<Msg> inbox;
    std::vector<Mem> mem;
};
struct Act {
    bool has_move = false;
    i64 mx = 0, my = 0;
    int throttle = -1;
    bool aim = false, fire = false, drop = false;
    i64 ax = 0, ay = 0;
    int layer = -1, target = -1, intercept = -1;
    std::string say;
    int slot = -1;
    std::string mem;
};
struct Pt { double x = 0, y = 0; };
inline double hyp(double x, double y) { return std::sqrt(x * x + y * y); }
inline double dist(Pt a, Pt b) { return hyp(a.x - b.x, a.y - b.y); }

struct KB { int id = -1, type = 0, x = 0, y = 0, size = 1; double hp = 0; bool alive = true; int left = 0; bool real = false; };

class Brain {
public:
    const Rules* R = nullptr;
    int id = 0, type = 0, module = -1, prio = 0;
    bool turret = false, attack = false;
    std::string prog;
    sj::Value params;
    Pt spawn;
    int W = 64, H = 40;

    void init(const Rules* rules, const sj::Value& self) {
        R = rules;
        W = R->map.w; H = R->map.h;
        id = static_cast<int>(self.get_int("id", 0));
        const std::string ty = self.get_string("type", "");
        const int bt = find_name(B_NAMES, B_COUNT, ty);
        turret = bt >= 0;
        type = turret ? bt : std::max(0, find_name(U_NAMES, U_COUNT, ty));
        module = turret ? bt : find_name(B_NAMES, B_COUNT, self.get_string("module", ""));
        attack = !turret && self.get_string("side", "") == "attack";
        prog = self.get_string("program", "default");
        prio = std::max(0, find_name(PR_NAMES, PR_COUNT, self.get_string("priority", "nearest")));
        if (const sj::Value* p = self.find("params")) params = *p;
        spawn = turret ? Pt{double(self.get_int("cx", 0)), double(self.get_int("cy", 0))}
                       : Pt{double(self.get_int("x", 0)), double(self.get_int("y", 0))};
        rock.assign(size_t(W * H), 0);
        for (const Rect& r : R->map.rocks) mark_rock(r);
        for (const Rect& r : R->map.peaks) mark_rock(r);
        core = {double(R->map.core_x * 1000 + 1500), double(R->map.core_y * 1000 + 1500)};
        if (type == U_JET && !turret) build_clearance();
        if (attack) load_known();
        if (const sj::Value* v = params.find("via"))
            if (v->is_array())
                for (const sj::Value& q : v->a)
                    if (q.is_array() && q.a.size() >= 2) via.push_back({num(q.a[0]) * 1000 + 500, num(q.a[1]) * 1000 + 500});
        wait_until = int(pnum("wait", 0));
    }

    Act decide(const Obs& o) {
        Act a;
        if (attack) update_known(o);
        track(o);
        if (turret) {
            if (type == B_INTERCEPTOR) interceptor(o, a);
            else turret_act(o, a);
        } else if (type == U_JET) {
            if (attack) attack_jet(o, a);
            else guard_jet(o, a);
        } else if (attack) ground_attack(o, a);
        else ground_guard(o, a);
        remember_units(o);
        return a;
    }

private:
    Pt core;
    std::vector<char> rock;
    std::vector<Pt> via;
    size_t via_i = 0;
    int wait_until = 0;

    static double num(const sj::Value& v) { return v.type == sj::Type::Int ? double(v.i) : v.type == sj::Type::Float ? v.d : 0.0; }
    double pnum(const char* k, double d) const {
        const sj::Value* v = params.find(k);
        return v && (v->type == sj::Type::Int || v->type == sj::Type::Float) ? num(*v) : d;
    }
    bool ppt(const char* k, Pt& out) const {
        const sj::Value* v = params.find(k);
        if (!v || !v->is_array() || v->a.size() < 2) return false;
        out = {num(v->a[0]) * 1000 + 500, num(v->a[1]) * 1000 + 500};
        return true;
    }
    void mark_rock(const Rect& r) {
        for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
            for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x) rock[size_t(y * W + x)] = 1;
    }
    bool rock_at(double x, double y) const {
        if (x < 0 || y < 0) return false;
        const int gx = int(x / 1000), gy = int(y / 1000);
        return gx < W && gy < H && rock[size_t(gy * W + gx)];
    }
    bool rock_between(Pt a, Pt b) const {
        const double d = dist(a, b);
        const int n = int(d / 240) + 1;
        for (int i = 1; i <= n; ++i)
            if (rock_at(a.x + (b.x - a.x) * i / n, a.y + (b.y - a.y) * i / n)) return true;
        return false;
    }
    static double rect_dist(double bx, double by, double size, Pt p) {
        const double x0 = bx * 1000, x1 = (bx + size) * 1000, y0 = by * 1000, y1 = (by + size) * 1000;
        const double dx = p.x < x0 ? x0 - p.x : p.x > x1 ? p.x - x1 : 0, dy = p.y < y0 ? y0 - p.y : p.y > y1 ? p.y - y1 : 0;
        return hyp(dx, dy);
    }
    double core_dist(Pt p) const { return rect_dist(R->map.core_x, R->map.core_y, 3, p); }

    // ------------------------------------------------------------ velocity history, for turn-rate prediction
    struct Hist { double vx = 0, vy = 0; int tick = -100; };
    std::map<int, Hist> hist;
    std::map<int, double> omega;  // radians per tick
    void track(const Obs& o) {
        omega.clear();
        for (const OUnit& u : o.units) {
            if (u.type != U_JET) continue;
            auto it = hist.find(u.id);
            if (it == hist.end() || o.tick - it->second.tick != 3) continue;
            const Hist& h = it->second;
            const double cr = h.vx * u.vy - h.vy * u.vx, dt = h.vx * u.vx + h.vy * u.vy;
            if (cr != 0 || dt != 0) omega[u.id] = std::atan2(cr, dt) / 3.0;
        }
    }
    void remember_units(const Obs& o) {
        for (const OUnit& u : o.units)
            if (u.type == U_JET) hist[u.id] = {u.vx, u.vy, o.tick};
    }
    // positions after 1..n ticks
    void path(const OUnit& u, int n, std::vector<Pt>& out) const {
        out.clear();
        double x = u.x, y = u.y, vx = u.vx, vy = u.vy, w = 0;
        auto it = omega.find(u.id);
        if (it != omega.end()) w = it->second;
        const double c = std::cos(w), s = std::sin(w);
        for (int i = 0; i < n; ++i) {
            if (w != 0) { const double nx = vx * c - vy * s, ny = vx * s + vy * c; vx = nx; vy = ny; }
            x += vx; y += vy;
            out.push_back({x, y});
        }
    }
    // Shell fired on tick offset k reaches path position m ticks later. Returns m (0 = no solution).
    static int solve(Pt from, const std::vector<Pt>& p, double speed, double reach, int k, Pt& aim) {
        for (int m = 1; k + m <= int(p.size()); ++m) {
            const Pt q = p[size_t(k + m - 1)];
            const double d = dist(from, q);
            if (d <= m * speed + 150) {
                if (d > reach) return 0;
                aim = q;
                return m;
            }
        }
        return 0;
    }
    static void clamp_aim(Pt from, Pt& aim, double range) {
        const double d = dist(from, aim);
        if (d > range - 5) { aim.x = from.x + (aim.x - from.x) * (range - 5) / d; aim.y = from.y + (aim.y - from.y) * (range - 5) / d; }
    }
    void set_aim(Act& a, Pt p) const {
        a.aim = true;
        a.ax = std::clamp<i64>(i64(std::llround(p.x)), -3000, W * 1000 + 3000);
        a.ay = std::clamp<i64>(i64(std::llround(p.y)), -3000, H * 1000 + 3000);
    }

    // ------------------------------------------------------------ guns: shared target assignment
    struct Mate { int id = 0, kind = 0; double x = 0, y = 0; int aim = 0, ready = 0; };
    struct ShotRec { int tgt = 0, impact = 0, kind = 0; };
    std::vector<Mate> mates;
    std::vector<ShotRec> shots;

    static double unit_cost(int t, int mod) {
        if (t == U_TANK) return 150;
        if (t == U_CAR) return 70;
        if (t == U_JET) return 120;
        if (t == U_MECH) return 220;
        return mod == B_AA ? 170 : mod == B_AUTOCANNON ? 180 : mod == B_AT ? 150 : 150;
    }
    double threat(const OUnit& e) const {
        const Pt p{e.x, e.y};
        const double dc = core_dist(p);
        if (e.type == U_JET) return e.bomb ? 300 : 75;
        if (e.type == U_MECH) return dc < 4000 ? 600 : 260;
        if (e.type == U_TANK) return dc < 7500 ? 330 : 190;
        if (e.type == U_CAR) return dc < 6000 ? 120 : 70;
        return e.module == B_AA || e.module == B_AUTOCANNON || e.module == B_MISSILE ? 230 : 160;
    }
    void read_mates(const Obs& o) {
        mates.clear();
        for (const Msg& m : o.inbox) {
            if (m.text.empty() || m.text[0] != 'T') continue;
            int k, x, y, aim, ready, tgt, imp;
            if (std::sscanf(m.text.c_str(), "T%d %d %d %d %d %d %d", &k, &x, &y, &aim, &ready, &tgt, &imp) != 7) continue;
            if (k < 0 || k >= B_COUNT || m.from == id) continue;
            mates.push_back({m.from, k, x * 100.0, y * 100.0, aim, ready});
            if (tgt > 0) shots.push_back({tgt, imp, k});
        }
        shots.erase(std::remove_if(shots.begin(), shots.end(), [&](const ShotRec& s) { return s.impact < o.tick; }), shots.end());
    }
    static int turn_ticks(int aim, double dx, double dy, int turn) {
        int want = int(std::lround(std::atan2(dy, dx) * 180 / PI));
        int d = ((want - aim) % 360 + 360) % 360;
        if (d > 180) d = 360 - d;
        return d == 0 ? 0 : (d + turn - 1) / std::max(1, turn);
    }
    // One gun (this one or a mate's) picks its best enemy given what earlier guns already took.
    void gun_fire(const Obs& o, Act& a, Pt self_pos, Pt self_vel) {
        const int kind = module;
        const BuildingRule& br = R->b[kind];
        const int T = o.tick;
        read_mates(o);
        std::vector<const OUnit*> es;
        for (const OUnit& u : o.units)
            if (u.enemy && u.hp > 0) es.push_back(&u);
        const int my_ready = T + std::max(0, o.cd - 1);
        int tgt = 0, imp = 0, ready = my_ready;
        double want_aim = o.aim;
        if (!es.empty()) {
            const size_t n = es.size();
            const int NP = kind == B_MISSILE ? 34 : 16;
            std::vector<std::vector<Pt>> paths(n);
            std::vector<double> rem(n), thr(n);
            for (size_t i = 0; i < n; ++i) {
                path(*es[i], NP, paths[i]);
                rem[i] = es[i]->hp;
                thr[i] = threat(*es[i]);
                for (const ShotRec& s : shots)
                    if (s.tgt == es[i]->id) rem[i] -= R->b[s.kind].damage[es[i]->type];
            }
            const auto choose = [&](int k, Pt pos, int aim, int rdy, bool strict, int& best_k) {
                const BuildingRule& g = R->b[k];
                int best = -1;
                double bs_ = 0;
                const int k0 = std::max(0, rdy - T);
                if (strict && k0 > 2) return -1;
                for (size_t i = 0; i < n; ++i) {
                    const double dm = g.damage[es[i]->type];
                    if (dm <= 0) continue;
                    const Pt q = paths[i][size_t(std::min(k0, 6) + 2)];
                    const double d = dist(pos, q);
                    if (d > g.range + (strict ? 400 : 4000)) continue;
                    if (strict && dist(pos, {es[i]->x, es[i]->y}) > R->b[k].vision) continue;
                    const int rot = turn_ticks(aim, q.x - pos.x, q.y - pos.y, g.turn_deg);
                    const int kk = std::max(k0, rot - 1);
                    if (strict && kk > 2) continue;
                    if (es[i]->type != U_JET && k != B_MISSILE && rock_between(pos, q)) continue;
                    double s = dm * thr[i] / std::max(rem[i], dm) * (1.5 - 0.7 * std::min(1.4, d / double(g.range))) / (1.0 + 0.08 * kk);
                    if (rem[i] <= 0) s *= 0.02;
                    if (s > bs_) { bs_ = s; best = int(i); best_k = kk; }
                }
                return best;
            };
            for (const Mate& m : mates) {
                if (m.id > id) continue;
                int kk = 0;
                const int b = choose(m.kind, {m.x, m.y}, m.aim, m.ready, true, kk);
                if (b >= 0) rem[size_t(b)] -= R->b[m.kind].damage[es[size_t(b)]->type];
            }
            int kk = 0;
            int b = choose(kind, self_pos, o.aim, my_ready, true, kk);
            bool fire = b >= 0;
            if (b < 0) b = choose(kind, self_pos, o.aim, my_ready, false, kk);
            if (b >= 0) {
                const OUnit& e = *es[size_t(b)];
                Pt from = self_pos, aim{e.x, e.y};
                const int k = std::min(kk, 8);
                from.x += self_vel.x * (k + 1); from.y += self_vel.y * (k + 1);
                const int m = solve(from, paths[size_t(b)], double(br.shot_speed), double(br.range) + 900, k, aim);
                if (m == 0) aim = paths[size_t(b)][size_t(std::min(NP - 1, k + 5))];
                if (fire && m == 0 && kind != B_MISSILE) fire = false;
                Pt c = aim;
                clamp_aim(from, c, double(br.range) - (self_vel.x != 0 || self_vel.y != 0 ? 150 : 0));
                if (dist(from, c) < 5) c.x += 50;
                set_aim(a, c);
                a.layer = e.type == U_JET ? L_AIR : L_GROUND;
                const int rot = turn_ticks(o.aim, c.x - from.x, c.y - from.y, br.turn_deg);
                want_aim = rot <= 3 ? std::atan2(c.y - from.y, c.x - from.x) * 180 / PI : o.aim;
                if (kind == B_MISSILE && (dist(from, {e.x, e.y}) > br.range - 200)) fire = false;
                if (fire) {
                    a.fire = true;
                    if (kind == B_MISSILE) a.target = e.id;
                    tgt = e.id;
                    const int kf = std::max(std::max(0, o.cd - 1), rot - 1);
                    imp = T + kf + std::max(1, m) - 1;
                    ready = T + kf + br.cooldown;
                    shots.push_back({tgt, imp, kind});
                }
            }
        }
        if (!attack) report_ground(o, a);
        char buf[64];
        const int wa = ((int(std::lround(want_aim)) % 360) + 360) % 360;
        std::snprintf(buf, sizeof buf, "T%d %d %d %d %d %d %d", kind, int(self_pos.x / 100), int(self_pos.y / 100), wa, ready, tgt, imp);
        a.say = buf;
    }
    // Tell the bombers (team memory, one slot per gun) where the richest group of enemy ground vehicles is.
    void report_ground(const Obs& o, Act& a) const {
        if ((o.tick / 3 + id) % 3) return;
        double bv = 0;
        int flak = 0;
        Pt bp;
        for (const OUnit& u : o.units) {
            if (!u.enemy || u.type == U_JET) continue;
            flak += u.type == U_TRUCK && (u.module == B_AA || u.module == B_AUTOCANNON || u.module == B_MISSILE);
            double v = 0, sx = 0, sy = 0;
            for (const OUnit& w : o.units)
                if (w.enemy && w.type != U_JET && dist({u.x, u.y}, {w.x, w.y}) < 2600) {
                    const double c = unit_cost(w.type, w.module) * std::min(150.0, double(w.hp)) / double(R->u[w.type].hp);
                    v += c; sx += (w.x + w.vx * 15) * c; sy += (w.y + w.vy * 15) * c;
                }
            if (v > bv) { bv = v; bp = {sx / v, sy / v}; }
        }
        if (bv <= 0) return;
        char buf[48];
        std::snprintf(buf, sizeof buf, "G%d %d %d %d", int(bp.x / 100), int(bp.y / 100), int(bv), flak);
        a.slot = id % 64;
        a.mem = buf;
    }
    void turret_act(const Obs& o, Act& a) {
        if (o.left > 3) return;
        gun_fire(o, a, spawn, {0, 0});
    }

    // ------------------------------------------------------------ interceptors
    void interceptor(const Obs& o, Act& a) {
        if (o.left > 0) return;
        const Pt me{o.x, o.y};
        a.say = "I";
        int rank = 0;
        for (const Msg& m : o.inbox)
            if (m.text == "I" && m.from < id) ++rank;
        if (o.cd > 3) return;
        std::vector<std::pair<double, int>> c;
        for (const OProj& p : o.projs) {
            if (!p.enemy || p.locked) continue;
            if (p.kind != K_BOMB && p.kind != P_ROCKET && p.kind != P_MISSILE) continue;
            const double d = dist(me, {p.x, p.y});
            if (d > 6400) continue;
            double s = p.kind == K_BOMB ? 1000 : p.kind == P_MISSILE ? 300 : 200;
            if (p.kind == K_BOMB) {
                const int eta = std::max(0, o.cd - 1) + std::max(1, int(std::ceil(d / 2200)));
                if (o.tick + eta > p.impact) continue;
                s -= (p.impact - o.tick) * 5;
            }
            c.push_back({-s + d * 0.001, p.id});
        }
        if (c.empty()) return;
        std::sort(c.begin(), c.end());
        a.fire = true;
        a.intercept = c[size_t(rank) % c.size()].second;
    }

    // ------------------------------------------------------------ enemy base as known to an attacker
    std::vector<KB> known;
    void load_known() {
        // params.b: three characters per building: type letter, x, y (character = value + '0')
        static const char* L = "WTMY.RCIU";
        std::string s = params.get_string("b", "");
        for (size_t i = 0; i + 2 < s.size(); i += 3) {
            const char* p = std::strchr(L, s[i]);
            if (!p || !s[i]) continue;
            const int t = int(p - L);
            if (t == B_MINE || t == B_CORE) continue;
            KB k;
            k.type = t; k.x = s[i + 1] - '0'; k.y = s[i + 2] - '0'; k.size = R->b[t].size; k.hp = R->b[t].hp;
            known.push_back(k);
        }
    }
    void update_known(const Obs& o) {
        for (KB& k : known) k.real = false;
        for (const OBld& b : o.blds) {
            if (b.type == B_CORE) { core_hp = b.hp; continue; }
            KB* f = nullptr;
            for (KB& k : known)
                if (k.x == b.x && k.y == b.y && k.type == b.type) f = &k;
            if (!f) { known.push_back({}); f = &known.back(); f->type = b.type; f->x = b.x; f->y = b.y; f->size = b.size; }
            f->id = b.id; f->hp = b.hp; f->alive = true; f->left = b.left; f->real = true;
        }
        const Pt me{o.x, o.y};
        for (KB& k : known)
            if (!k.real && k.alive && rect_dist(k.x, k.y, k.size, me) < 9900) k.alive = false;
    }
    double core_hp = 8400;
    static Pt kcenter(const KB& k) { return {k.x * 1000.0 + k.size * 500.0, k.y * 1000.0 + k.size * 500.0}; }
    double bvalue(const KB& k) const {
        const double g = pnum("gw", 0.25);
        switch (k.type) {
            case B_AA: return k.left > 0 ? 70 : 100;
            case B_AUTOCANNON: return k.left > 0 ? 70 : 85 + 40 * g;
            case B_MISSILE: return 55;
            case B_MG: return 35;
            case B_INTERCEPTOR: return 45;
            case B_AT: return 8 + 90 * g;
            default: return 0.6;
        }
    }
    static bool shoots_air(int t) { return t == B_AA || t == B_AUTOCANNON || t == B_MISSILE || t == B_MG; }

    // ------------------------------------------------------------ flying
    // Distance to the nearest peak, sampled on a 500-unit grid; the exact test runs only near the limit.
    std::vector<float> clr;
    int clr_w = 0, clr_h = 0;
    void build_clearance() {
        if (R->map.peaks.empty()) return;
        clr_w = (W + 8) * 2; clr_h = (H + 8) * 2;
        clr.assign(size_t(clr_w * clr_h), 1e9f);
        for (const Rect& p : R->map.peaks) {
            const double x0 = p.x0 * 1000.0, x1 = p.x1 * 1000.0, y0 = p.y0 * 1000.0, y1 = p.y1 * 1000.0;
            for (int j = 0; j < clr_h; ++j) {
                const double y = j * 500.0 - 3750, dy = y < y0 ? y0 - y : y > y1 ? y - y1 : 0;
                if (dy > 4000) continue;
                const int i0 = std::max(0, int((x0 - 4000 + 3750) / 500)), i1 = std::min(clr_w - 1, int((x1 + 4000 + 3750) / 500));
                for (int i = i0; i <= i1; ++i) {
                    const double x = i * 500.0 - 3750, dx = x < x0 ? x0 - x : x > x1 ? x - x1 : 0;
                    float& c = clr[size_t(j * clr_w + i)];
                    c = std::min(c, float(dx * dx + dy * dy));
                }
            }
        }
        for (float& c : clr) c = std::sqrt(c);
    }
    bool peak_hit(double x, double y, double r) const {
        if (!clr.empty()) {
            const int i = int((x + 4000) / 500), j = int((y + 4000) / 500);
            if (i >= 0 && j >= 0 && i < clr_w && j < clr_h) {
                const double c = clr[size_t(j * clr_w + i)];
                if (c - 360 > r) return false;
                if (c + 360 < r) return true;
            }
        }
        for (const Rect& p : R->map.peaks) {
            const double x0 = p.x0 * 1000.0, x1 = p.x1 * 1000.0, y0 = p.y0 * 1000.0, y1 = p.y1 * 1000.0;
            const double dx = x < x0 ? x0 - x : x > x1 ? x - x1 : 0, dy = y < y0 ? y0 - y : y > y1 ? y - y1 : 0;
            if (dx * dx + dy * dy < r * r) return true;
        }
        return false;
    }
    bool line_clear(Pt a, Pt b, double r) const {
        if (R->map.peaks.empty()) return true;
        const double d = dist(a, b);
        const int n = int(d / 400) + 1;
        for (int i = 0; i <= n; ++i)
            if (peak_hit(a.x + (b.x - a.x) * i / n, a.y + (b.y - a.y) * i / n, r)) return false;
        return true;
    }
    // air route on a grid with 3 margin cells
    std::vector<float> air_f;
    int air_gx = -99, air_gy = -99;
    std::vector<char> air_block;
    static constexpr int M = 3;
    int aw() const { return W + 2 * M; }
    int ah() const { return H + 2 * M; }
    void air_field(Pt g) {
        const int gx = std::clamp(int(std::floor(g.x / 1000)) + M, 0, aw() - 1), gy = std::clamp(int(std::floor(g.y / 1000)) + M, 0, ah() - 1);
        if (gx == air_gx && gy == air_gy) return;
        air_gx = gx; air_gy = gy;
        const int n = aw() * ah();
        if (air_block.empty()) {
            air_block.assign(size_t(n), 0);
            for (int y = 0; y < ah(); ++y)
                for (int x = 0; x < aw(); ++x) {
                    const double cx = (x - M) * 1000.0 + 500, cy = (y - M) * 1000.0 + 500;
                    air_block[size_t(y * aw() + x)] = peak_hit(cx, cy, 900) ? 2 : peak_hit(cx, cy, 1700) ? 1 : 0;
                }
        }
        air_f.assign(size_t(n), 1e9f);
        using Q = std::pair<float, int>;
        std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
        air_f[size_t(gy * aw() + gx)] = 0;
        q.push({0, gy * aw() + gx});
        while (!q.empty()) {
            const auto [d, c] = q.top();
            q.pop();
            if (d > air_f[size_t(c)]) continue;
            const int cx = c % aw(), cy = c / aw();
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= aw() || ny >= ah()) continue;
                    const char bl = air_block[size_t(ny * aw() + nx)];
                    if (bl == 2) continue;
                    const float nd = d + float((dx && dy ? 1.414 : 1.0) * (bl ? 1.6 : 1.0));
                    if (nd < air_f[size_t(ny * aw() + nx)]) { air_f[size_t(ny * aw() + nx)] = nd; q.push({nd, ny * aw() + nx}); }
                }
        }
    }
    Pt air_step(Pt p, Pt g) {
        if (R->map.peaks.empty() || line_clear(p, g, 650)) return g;
        air_field(g);
        int x = std::clamp(int(std::floor(p.x / 1000)) + M, 0, aw() - 1), y = std::clamp(int(std::floor(p.y / 1000)) + M, 0, ah() - 1);
        Pt best = g;
        bool any = false;
        for (int s = 0; s < 40; ++s) {
            int bx = -1, by = -1;
            float bv = air_f[size_t(y * aw() + x)];
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= aw() || ny >= ah()) continue;
                    const float v = air_f[size_t(ny * aw() + nx)];
                    if (v < bv) { bv = v; bx = nx; by = ny; }
                }
            if (bx < 0) break;
            x = bx; y = by;
            const Pt c{(x - M) * 1000.0 + 500, (y - M) * 1000.0 + 500};
            if (any && !line_clear(p, c, 650)) break;
            best = c; any = true;
        }
        return best;
    }
    // Would flying toward `t` with `thr` stay clear of peaks for a while?
    bool safe_flight(const Obs& o, Pt t, int thr, int limit, int horizon) const {
        i64 x = i64(o.x), y = i64(o.y), vx = i64(o.vx), vy = i64(o.vy);
        const i64 tx = i64(t.x), ty = i64(t.y);
        for (int i = 0; i < horizon; ++i) {
            Engine::step_air_velocity(vx, vy, tx - x, ty - y, thr, limit, R->u[U_JET]);
            x = std::clamp<i64>(x + vx, -3000, W * 1000 + 3000);
            y = std::clamp<i64>(y + vy, -3000, H * 1000 + 3000);
            if (peak_hit(double(x), double(y), 460)) return false;
        }
        return true;
    }
    void fly(const Obs& o, Pt g, int thr, Act& a) {
        const Pt p{o.x, o.y};
        const int limit = o.limit > 0 ? o.limit : 250;
        const bool peaks = !R->map.peaks.empty();
        Pt t = peaks ? air_step(p, g) : g;
        // stretch near points so that the heading, not the arrival, matters
        double dx = t.x - p.x, dy = t.y - p.y;
        const double d = std::max(1.0, hyp(dx, dy));
        const double sp = std::max(1.0, hyp(o.vx, o.vy));
        const double ca = (dx * o.vx + dy * o.vy) / d / sp;
        if (ca < 0.5) thr = 150;
        a.has_move = true;
        if (!peaks) { a.mx = i64(t.x); a.my = i64(t.y); a.throttle = thr; return; }
        const double base = std::atan2(dy, dx);
        static const double off[] = {0, 0.2, -0.2, 0.45, -0.45, 0.75, -0.75, 1.1, -1.1, 1.5, -1.5, 2.0, -2.0, 2.6, -2.6, 3.1};
        for (int pass = 0; pass < 2; ++pass)
            for (double f : off) {
                const double reach = f == 0 ? d : 6000;
                const Pt c{p.x + std::cos(base + f) * reach, p.y + std::sin(base + f) * reach};
                const int th = pass ? 150 : (f == 0 ? thr : std::min(thr, 180));
                if (safe_flight(o, c, th, limit, pass ? 14 : 26)) {
                    a.mx = i64(c.x); a.my = i64(c.y); a.throttle = th;
                    return;
                }
            }
        a.mx = i64(t.x); a.my = i64(t.y); a.throttle = 150;
    }
    // Tight circle; dir = +1 / -1. Drifts so that the circle centre moves toward c.
    void circle(const Obs& o, Pt c, Act& a) {
        const Pt p{o.x, o.y};
        const double d = dist(p, c);
        if (d > 2600) { fly(o, c, d > 6000 ? 250 : 180, a); return; }
        const double h = std::atan2(o.vy, o.vx);
        // keep turning to the side on which the centre lies
        const double cr = o.vx * (c.y - p.y) - o.vy * (c.x - p.x);
        const double s = cr >= 0 ? 1 : -1;
        const double step = d > 1300 ? 0.44 : 0.38;
        const Pt t{p.x + std::cos(h + s * step) * 5000, p.y + std::sin(h + s * step) * 5000};
        if (!R->map.peaks.empty()) { fly(o, t, 150, a); return; }
        a.has_move = true; a.mx = i64(t.x); a.my = i64(t.y); a.throttle = 150;
    }
    static bool in_cone(double vx, double vy, double dx, double dy) {
        const double m = hyp(vx, vy) * hyp(dx, dy);
        return m > 0 && (vx * dx + vy * dy) / m > 0.73;
    }

    // ------------------------------------------------------------ attack jets
    struct JetView { int id; Pt p, v; int hp, cd; bool bomb; bool me; };
    struct RocketRec { Pt p; int impact; };
    std::vector<RocketRec> rockets;
    Pt orb_t{-1e9, -1e9}, orb_c;
    int orb_tick = -1000;

    double enemy_unit_value(const OUnit& u) const {
        if (u.type == U_JET) return 0;
        if (u.type == U_TRUCK) return u.module == B_AA ? 100 : u.module == B_AUTOCANNON ? 90 : u.module == B_MISSILE ? 70 : u.module == B_MG ? 40 : 20;
        return pnum("uw", 6);
    }

    struct Tgt { Pt p; double size; double rem, maxhp, val; double bomb, rocket; Pt v; bool unit; bool air; };
    static double tdist(const Tgt& t, Pt p) {
        if (t.unit) return dist(t.p, p);
        const double h = t.size * 500, dx = std::max(0.0, std::fabs(p.x - t.p.x) - h), dy = std::max(0.0, std::fabs(p.y - t.p.y) - h);
        return hyp(dx, dy);
    }
    static double tgain(const Tgt& t, double dmg) {
        if (t.rem <= 0 || dmg <= 0) return 0;
        const double g = t.val * std::min(dmg, t.rem) / t.maxhp;
        return dmg >= t.rem ? g * 1.25 : g;
    }
    static double gain(const std::vector<Tgt>& ts, Pt p, bool bomb, double radius, int lead) {
        double g = 0;
        for (const Tgt& t : ts) {
            if (t.rem <= 0) continue;
            if (tdist(t, t.unit ? Pt{p.x - t.v.x * lead, p.y - t.v.y * lead} : p) <= radius) g += tgain(t, bomb ? t.bomb : t.rocket);
        }
        return g;
    }
    static void hurt(std::vector<Tgt>& ts, Pt p, bool bomb, double radius, int lead) {
        for (Tgt& t : ts) {
            if (tdist(t, t.unit ? Pt{p.x - t.v.x * lead, p.y - t.v.y * lead} : p) <= radius) t.rem -= bomb ? t.bomb : t.rocket;
        }
    }

    void attack_jet(const Obs& o, Act& a) {
        const Pt me{o.x, o.y};
        const int T = o.tick;
        // own rockets under way
        for (const Msg& m : o.inbox) {
            int x, y, imp;
            if (std::sscanf(m.text.c_str(), "R%d %d %d", &x, &y, &imp) == 3 && m.from != id) rockets.push_back({{x * 100.0, y * 100.0}, imp});
        }
        rockets.erase(std::remove_if(rockets.begin(), rockets.end(), [&](const RocketRec& r) { return r.impact < T; }), rockets.end());
        std::vector<Tgt> ts;
        const double cw = pnum("cw", 2500);
        ts.push_back({core, 3, core_hp, 8400, cw, 40, 15, {0, 0}, false, false});
        for (const KB& k : known) {
            if (!k.alive) continue;
            if (k.type == B_WALL) continue;
            ts.push_back({kcenter(k), double(k.size), std::max(1.0, k.hp), double(R->b[k.type].hp), bvalue(k), 120, 45, {0, 0}, false, shoots_air(k.type)});
        }
        for (const OUnit& u : o.units)
            if (u.enemy && u.type != U_JET) {
                const double v = enemy_unit_value(u);
                if (v > 0) ts.push_back({{u.x, u.y}, 0, double(u.hp), double(R->u[u.type].hp), v, 150, 45, {u.vx, u.vy}, true, u.type == U_TRUCK && shoots_air(u.module)});
            }
        for (const OProj& p : o.projs)
            if (!p.enemy && p.kind == K_BOMB && !p.locked) hurt(ts, {p.x, p.y}, true, 2650, std::max(0, p.impact - T));
        for (const RocketRec& r : rockets) hurt(ts, r.p, false, 950, std::max(0, r.impact - T));

        std::vector<JetView> js;
        js.push_back({id, me, {o.vx, o.vy}, o.hp, o.cd, o.bomb, true});
        for (const OUnit& u : o.units)
            if (!u.enemy && u.type == U_JET) js.push_back({u.id, {u.x, u.y}, {u.vx, u.vy}, u.hp, u.cd, u.bomb, false});
        std::sort(js.begin(), js.end(), [](const JetView& x, const JetView& y) { return x.id < y.id; });

        const bool waiting = T < wait_until;
        while (via_i < via.size() && dist(me, via[via_i]) < 2500) ++via_i;

        // ---- bombs
        Pt goal = core;
        double goal_gain = 0;
        if (o.bomb) {
            std::vector<Pt> cand;
            for (size_t i = 0; i < ts.size(); ++i) {
                if (ts[i].val < 5) continue;
                Pt c = ts[i].p;
                if (ts[i].unit) { c.x += ts[i].v.x * 20; c.y += ts[i].v.y * 20; }
                cand.push_back(c);
                for (size_t j = i + 1; j < ts.size() && cand.size() < 90; ++j)
                    if (ts[j].val >= 5 && !ts[i].unit && !ts[j].unit && dist(ts[i].p, ts[j].p) < 6500)
                        cand.push_back({(ts[i].p.x + ts[j].p.x) / 2, (ts[i].p.y + ts[j].p.y) / 2});
            }
            // covered targets per candidate
            const size_t C = cand.size();
            std::vector<std::vector<int>> cov(C);
            for (size_t c = 0; c < C; ++c)
                for (size_t i = 0; i < ts.size(); ++i)
                    if (tdist(ts[i], cand[c]) <= 2500) cov[c].push_back(int(i));
            std::vector<Tgt> plan = ts, now = ts;
            for (const JetView& j : js) {
                if (!j.bomb) continue;
                int bc = -1;
                double bs_ = 0, bg = 0;
                for (size_t c = 0; c < C; ++c) {
                    double g = 0;
                    for (int i : cov[c]) g += tgain(plan[size_t(i)], plan[size_t(i)].bomb);
                    if (g <= 0) continue;
                    const double s = g / (1 + dist(j.p, cand[c]) / 9000);
                    if (s > bs_) { bs_ = s; bg = g; bc = int(c); }
                }
                if (bc >= 0)
                    for (int i : cov[size_t(bc)]) plan[size_t(i)].rem -= plan[size_t(i)].bomb;
                const double gn = gain(now, j.p, true, 2650, 12);
                bool drop = false;
                if (gn > 0.5) {
                    const Pt nx{j.p.x + j.v.x * 3, j.p.y + j.v.y * 3};
                    const double g2 = gain(now, nx, true, 2650, 12);
                    if (gn >= 0.85 * bg) drop = true;
                    else if (g2 < gn && gn >= 0.55 * bg) drop = true;
                    else if (j.hp <= 60 && gn >= 0.25 * bg) drop = true;
                    else if (j.hp <= 30 && gn >= 0.1 * bg) drop = true;
                }
                if (drop) hurt(now, j.p, true, 2650, 12);
                if (j.me) {
                    if (bc >= 0) { goal = cand[size_t(bc)]; goal_gain = bg; }
                    a.drop = drop && !waiting;
                    break;
                }
            }
        }
        // ---- rockets
        const bool loaded = o.bomb && !a.drop;
        if (!waiting) rocket_fire(o, a, ts, js);

        // ---- movement
        if (waiting) {
            Pt h = spawn;
            h.x = std::max(h.x, 1500.0);
            ppt("hold", h);
            circle(o, h, a);
        } else if (via_i < via.size()) fly(o, via[via_i], 250, a);
        else if (loaded && goal_gain > 0) fly(o, goal, 250, a);
        else {
            // unloaded (or nothing worth a bomb): hover within rocket range of the best remaining target
            int b = -1;
            double bs_ = 0;
            for (size_t i = 0; i < ts.size(); ++i) {
                if (ts[i].rem <= 0) continue;
                double v = ts[i].val * std::min(45.0, ts[i].rem) / ts[i].maxhp;
                if (i == 0) v = cw * 15 / 8400;
                if (ts[i].air) v *= 3;
                const double s = v / (1 + std::max(0.0, dist(me, ts[i].p) - 5000) / 6000);
                if (s > bs_) { bs_ = s; b = int(i); }
            }
            const Pt t = b >= 0 ? ts[size_t(b)].p : core;
            // orbit centre: on my side of the target, spread by id
            const double base = std::atan2(me.y - t.y, me.x - t.x);
            const double D = pnum("orbit", 4700);
            Pt c{t.x + std::cos(base) * D, t.y + std::sin(base) * D};
            if (!R->map.peaks.empty() && dist(t, orb_t) < 1200 && T - orb_tick < 90) c = orb_c;
            else if (!R->map.peaks.empty()) {
                double bd = 1e18;
                Pt bc = c;
                air_field(me);  // one field from here serves every candidate
                for (int i = 0; i < 24; ++i) {
                    const double an = 2 * PI * i / 24;
                    for (double r : {4700.0, 3600.0}) {
                        const Pt q{t.x + std::cos(an) * r, t.y + std::sin(an) * r};
                        if (peak_hit(q.x, q.y, 1900)) continue;
                        const int qx = std::clamp(int(std::floor(q.x / 1000)) + M, 0, aw() - 1), qy = std::clamp(int(std::floor(q.y / 1000)) + M, 0, ah() - 1);
                        const double dd = std::min(1e8, double(air_f[size_t(qy * aw() + qx)]) * 1000) + (r < 4000 ? 600 : 0);
                        if (dd < bd) { bd = dd; bc = q; }
                    }
                }
                c = bc;
                orb_t = t; orb_c = c; orb_tick = T;
            }
            const double d = dist(me, t);
            if (d > D + 2500 || !R->map.peaks.empty()) {
                if (dist(me, c) > 2600) fly(o, c, 250, a);
                else circle(o, c, a);
            } else circle(o, c, a);
        }
    }

    // Decide jointly (in id order) where each ready jet's rocket goes; act on this jet's own share.
    void rocket_fire(const Obs& o, Act& a, std::vector<Tgt> ts, const std::vector<JetView>& js) {
        if (o.cd > 3) return;
        const int T = o.tick;
        for (const JetView& j : js) {
            if (j.cd > 3) continue;
            if (!j.me && dist(j.p, {o.x, o.y}) > 9000) continue;
            const int k = std::max(0, j.cd - 1);
            const Pt from{j.p.x + j.v.x * (k + 1), j.p.y + j.v.y * (k + 1)};
            int b = -1;
            double bs_ = 0;
            Pt baim;
            int bm = 0;
            for (size_t i = 0; i < ts.size(); ++i) {
                if (ts[i].rem <= 0) continue;
                Pt q = ts[i].p;
                double d = dist(from, q);
                int m = std::max(1, int(std::ceil(d / 600)));
                if (ts[i].unit) { q.x += ts[i].v.x * (k + m); q.y += ts[i].v.y * (k + m); d = dist(from, q); }
                if (!ts[i].unit && d > 6900 && tdist(ts[i], from) < 7000) {  // reach the near edge of a building
                    const double f = 6880 / d;
                    q = {from.x + (q.x - from.x) * f, from.y + (q.y - from.y) * f};
                    if (tdist(ts[i], q) > 900) continue;
                    d = 6880;
                }
                if (d > 6900 || d < 100 || !in_cone(j.v.x, j.v.y, q.x - from.x, q.y - from.y)) continue;
                double g = 0;
                for (const Tgt& t : ts) {
                    if (t.rem <= 0) continue;
                    if (tdist(t, t.unit ? Pt{q.x - t.v.x * (k + m), q.y - t.v.y * (k + m)} : q) <= 950) g += tgain(t, t.rocket) * (t.air ? 3 : 1);
                }
                if (g > bs_) { bs_ = g; b = int(i); baim = q; bm = m; }
            }
            if (j.me) {
                if (b >= 0) {
                    set_aim(a, baim);
                    a.fire = true;
                    a.layer = L_GROUND;
                    char buf[48];
                    const int imp = T + k + bm - 1;
                    std::snprintf(buf, sizeof buf, "R%d %d %d", int(baim.x / 100), int(baim.y / 100), imp);
                    a.say = buf;
                    rockets.push_back({baim, imp});
                }
                return;
            }
            if (b >= 0) hurt(ts, baim, false, 950, k + bm);
        }
    }

    // ------------------------------------------------------------ defending jets
    void guard_jet(const Obs& o, Act& a) {
        const Pt me{o.x, o.y};
        const int T = o.tick;
        Pt post = spawn;
        ppt("post", post);
        std::vector<Tgt> ts;
        for (const OUnit& u : o.units) {
            if (!u.enemy || u.type == U_JET) continue;
            const Pt p{u.x, u.y};
            const double dc = core_dist(p);
            double v = u.type == U_CAR ? 35 : unit_cost(u.type, u.module);  // guns deal with cars; do not waste bombs
            if (dc < 7500) v *= u.type == U_MECH ? (dc < 4500 ? 2.2 : 1.3) : 1.6;
            ts.push_back({p, 0, double(u.hp), double(R->u[u.type].hp), v, 150, 45, {u.vx, u.vy}, true, u.type == U_TRUCK && shoots_air(u.module)});
        }
        // heard positions extend the view beyond 10 cells
        for (const OProj& p : o.projs)
            if (!p.enemy && p.kind == K_BOMB) hurt(ts, {p.x, p.y}, true, 2600, std::max(0, p.impact - T));
        for (const Msg& m : o.inbox) {
            int x, y, imp;
            if (std::sscanf(m.text.c_str(), "R%d %d %d", &x, &y, &imp) == 3 && m.from != id) rockets.push_back({{x * 100.0, y * 100.0}, imp});
        }
        rockets.erase(std::remove_if(rockets.begin(), rockets.end(), [&](const RocketRec& r) { return r.impact < T; }), rockets.end());
        for (const RocketRec& r : rockets) hurt(ts, r.p, false, 900, std::max(0, r.impact - T));
        std::vector<JetView> js;
        js.push_back({id, me, {o.vx, o.vy}, o.hp, o.cd, o.bomb, true});
        for (const OUnit& u : o.units)
            if (!u.enemy && u.type == U_JET) js.push_back({u.id, {u.x, u.y}, {u.vx, u.vy}, u.hp, u.cd, u.bomb, false});
        std::sort(js.begin(), js.end(), [](const JetView& x, const JetView& y) { return x.id < y.id; });

        // Bombs are worth saving for groups, unless bombers are plentiful or the core is already under attack.
        double thr = pnum("min", 120);
        int loaded_n = 0;
        double near_v = 0;
        for (const JetView& j : js) loaded_n += j.bomb;
        for (const Tgt& t : ts)
            if (core_dist(t.p) < 8000) near_v += t.val;
        if (near_v > 0 && loaded_n >= 2) thr = std::min(thr, 40.0);
        else if (near_v > 0) thr = std::min(thr, 75.0);
        const double leash = pnum("leash", 16) * 1000;
        Pt goal;
        double goal_gain = 0;
        int escorts = 0;
        for (const Tgt& t : ts) escorts += t.air;
        // Under escort fire every extra second costs jets: take the nearest worthwhile group and release early.
        const double reach_scale = escorts > 1 ? pnum("rs", 3000) : 14000;
        if (o.bomb && !ts.empty()) {
            std::vector<Tgt> plan = ts, now = ts;
            for (const JetView& j : js) {
                if (!j.bomb) continue;
                double bs_ = 0, bg = 0;
                Pt bp;
                int bl = 12;
                for (size_t i = 0; i < ts.size(); ++i) {
                    if (plan[i].rem <= 0) continue;
                    const double d0 = dist(j.p, ts[i].p);
                    const int lead = 12 + int(std::max(0.0, d0 - 1500) / 180);
                    // candidate: the target itself, or the centroid of what is around it
                    for (int c = 0; c < 2; ++c) {
                        Pt q{ts[i].p.x + ts[i].v.x * lead, ts[i].p.y + ts[i].v.y * lead};
                        if (c == 1) {
                            double sx = 0, sy = 0, n = 0;
                            for (size_t m = 0; m < ts.size(); ++m) {
                                if (plan[m].rem <= 0) continue;
                                const Pt w{ts[m].p.x + ts[m].v.x * lead, ts[m].p.y + ts[m].v.y * lead};
                                if (dist(w, q) < 3800) { sx += w.x; sy += w.y; ++n; }
                            }
                            q = {sx / n, sy / n};
                        }
                        if (dist(q, core) > leash) continue;
                        const double g = gain(plan, q, true, 2400, lead);
                        if (g < thr) continue;
                        const double s = g / (1 + dist(j.p, q) / reach_scale);
                        if (s > bs_) { bs_ = s; bg = g; bp = q; bl = lead; }
                    }
                }
                if (bg > 0) hurt(plan, bp, true, 2400, bl);
                const double gn = gain(now, j.p, true, 2500, 12);
                bool drop = false;
                if (gn >= thr * 0.8) {
                    const double g2 = gain(now, {j.p.x + j.v.x * 3, j.p.y + j.v.y * 3}, true, 2500, 12);
                    drop = gn >= 0.85 * std::max(bg, thr) || (g2 < gn && gn >= 0.6 * bg);
                }
                if (j.hp <= 60 && gn >= 60) drop = true;
                if (escorts > 1 && ((j.hp < 120 && gn >= 50) || gn >= std::max(90.0, 0.45 * bg))) drop = true;
                if (drop) hurt(now, j.p, true, 2500, 12);
                if (j.me) {
                    goal = bp; goal_gain = bg; a.drop = drop;
                    break;
                }
            }
        }
        rocket_fire(o, a, ts, js);
        // groups seen by the guns, beyond this jet's own view
        Pt heard;
        double hv = 0;
        double engage = pnum("engage", 12) * 1000;
        int flak = 0;
        for (const Mem& m : o.mem) {
            int x, y, v, f;
            if (m.tick < T - 18 || std::sscanf(m.text.c_str(), "G%d %d %d %d", &x, &y, &v, &f) != 4) continue;
            flak = std::max(flak, f);
        }
        // Escorted groups: strike together, either in strength or once they are close to the core.
        if (flak > 1 && loaded_n < 2 * flak + 2) engage = std::min(engage, pnum("close", 7) * 1000);
        for (const Mem& m : o.mem) {
            int x, y, v;
            if (m.tick < T - 18 || std::sscanf(m.text.c_str(), "G%d %d %d", &x, &y, &v) != 3) continue;
            const Pt p{x * 100.0, y * 100.0};
            const double dc = core_dist(p);
            if (dc > engage) continue;
            const double q = v * (dc < 7500 ? 1.6 : 1.0);
            if (q > hv) { hv = q; heard = p; }
        }
        if (o.bomb && !a.drop) {
            if (goal_gain > 0) fly(o, goal, 250, a);
            else if (hv >= thr) fly(o, heard, 250, a);
            else circle(o, post, a);
            return;
        }
        int b = -1;
        double bd = 1e18;
        for (size_t i = 0; i < ts.size(); ++i) {
            if (ts[i].rem <= 0 || dist(ts[i].p, core) > leash) continue;
            const double d = dist(me, ts[i].p) - (dist(ts[i].p, core) < 6000 ? 3000 : 0);
            if (d < bd) { bd = d; b = int(i); }
        }
        if (b < 0) {
            if (hv > 0) {
                const double an = std::atan2(core.y - heard.y, core.x - heard.x);
                circle(o, {heard.x + std::cos(an) * 4200, heard.y + std::sin(an) * 4200}, a);
            } else circle(o, post, a);
            return;
        }
        const Pt t = ts[size_t(b)].p;
        const double an = std::atan2(core.y - t.y, core.x - t.x);
        circle(o, {t.x + std::cos(an) * 4200, t.y + std::sin(an) * 4200}, a);
    }

    // ------------------------------------------------------------ ground movement
    std::vector<float> gf;
    std::vector<int> occ;  // index into known, -1 free
    int gf_tick = -1000;
    size_t gf_alive = 0;
    unsigned hash(unsigned a) const { a ^= a >> 16; a *= 0x45d9f3bu; a ^= a >> 16; a *= 0x45d9f3bu; a ^= a >> 16; return a; }
    void ground_field(const Obs& o, Pt goal, double goal_r) {
        size_t alive = 0;
        for (const KB& k : known) alive += k.alive;
        if (!gf.empty() && o.tick - gf_tick < 60 && alive == gf_alive) return;
        if (!gf.empty() && o.tick - gf_tick < 9) return;
        gf_tick = o.tick; gf_alive = alive;
        occ.assign(size_t(W * H), -1);
        for (size_t i = 0; i < known.size(); ++i)
            if (known[i].alive)
                for (int y = known[i].y; y < known[i].y + known[i].size; ++y)
                    for (int x = known[i].x; x < known[i].x + known[i].size; ++x)
                        if (x >= 0 && y >= 0 && x < W && y < H) occ[size_t(y * W + x)] = int(i);
        gf.assign(size_t(W * H), 1e9f);
        const double wallc = pnum("wall", type == U_MECH ? 5 : 9), noise = pnum("noise", 0.6), danger = pnum("danger", 0.0);
        std::vector<float> cost(size_t(W * H), 1.f);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const size_t c = size_t(y * W + x);
                double v = 1 + noise * (hash(unsigned(id * 7919 + (x / 3) * 131 + (y / 3) * 17)) % 1000) / 1000.0;
                if (occ[c] >= 0) v += wallc * std::max(0.25, known[size_t(occ[c])].hp / 300.0);
                if (danger > 0)
                    for (const KB& k : known)
                        if (k.alive && (k.type == B_AT || k.type == B_AUTOCANNON) && dist(kcenter(k), {x * 1000.0 + 500, y * 1000.0 + 500}) < 8000) v += danger;
                cost[c] = float(v);
            }
        using Q = std::pair<float, int>;
        std::priority_queue<Q, std::vector<Q>, std::greater<Q>> q;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                if (dist({x * 1000.0 + 500, y * 1000.0 + 500}, goal) <= goal_r) { gf[size_t(y * W + x)] = 0; q.push({0, y * W + x}); }
        while (!q.empty()) {
            const auto [d, c] = q.top();
            q.pop();
            if (d > gf[size_t(c)]) continue;
            const int cx = c % W, cy = c / W;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    const size_t n = size_t(ny * W + nx);
                    if (rock[n]) continue;
                    if (dx && dy) {
                        const size_t p1 = size_t(cy * W + nx), p2 = size_t(ny * W + cx);
                        if (rock[p1] || rock[p2] || occ[p1] >= 0 || occ[p2] >= 0) continue;
                    }
                    const float nd = d + cost[size_t(c)] * float(dx && dy ? 1.414 : 1.0);
                    if (nd < gf[n]) { gf[n] = nd; q.push({nd, int(n)}); }
                }
        }
    }
    // Next waypoint down the field; blocker = known building on the very next cell.
    Pt ground_step(Pt p, int& blocker) const {
        int x = std::clamp(int(p.x / 1000), 0, W - 1), y = std::clamp(int(p.y / 1000), 0, H - 1);
        blocker = -1;
        Pt t = p;
        for (int s = 0; s < 3; ++s) {
            int bx = -1, by = -1;
            float bv = gf[size_t(y * W + x)];
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx, ny = y + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    if (dx && dy) {
                        const size_t p1 = size_t(y * W + nx), p2 = size_t(ny * W + x);
                        if (rock[p1] || rock[p2] || occ[p1] >= 0 || occ[p2] >= 0) continue;
                    }
                    const float v = gf[size_t(ny * W + nx)];
                    if (v < bv) { bv = v; bx = nx; by = ny; }
                }
            if (bx < 0) break;
            const int b = occ[size_t(by * W + bx)];
            if (b >= 0) {
                if (s == 0) { blocker = b; t = {bx * 1000.0 + 500, by * 1000.0 + 500}; }
                break;
            }
            const Pt c{bx * 1000.0 + 500, by * 1000.0 + 500};
            if (s > 0 && !ground_clear(p, c)) break;
            t = c;
            x = bx; y = by;
        }
        return t;
    }
    bool ground_clear(Pt a, Pt b) const {
        const double d = dist(a, b);
        const int n = int(d / 250) + 1;
        for (int i = 1; i <= n; ++i) {
            const double x = a.x + (b.x - a.x) * i / n, y = a.y + (b.y - a.y) * i / n;
            for (double ox : {-470.0, 470.0})
                for (double oy : {-470.0, 470.0}) {
                    const int gx = int((x + ox) / 1000), gy = int((y + oy) / 1000);
                    if (gx < 0 || gy < 0 || gx >= W || gy >= H) continue;
                    if (rock[size_t(gy * W + gx)] || occ[size_t(gy * W + gx)] >= 0) return false;
                }
        }
        return true;
    }
    bool hammer_clear(Pt a, Pt b, int self_index, bool core_target) const {
        const double d = dist(a, b);
        const int n = int(d / 60) + 1;
        for (int i = 0; i < n; ++i) {
            const double x = a.x + (b.x - a.x) * i / n, y = a.y + (b.y - a.y) * i / n;
            const int gx = int(x / 1000), gy = int(y / 1000);
            if (gx < 0 || gy < 0 || gx >= W || gy >= H) return false;
            if (rock[size_t(gy * W + gx)]) return false;
            const int q = occ[size_t(gy * W + gx)];
            if (q >= 0 && q != self_index) return false;
            const bool in_core = gx >= R->map.core_x && gx < R->map.core_x + 3 && gy >= R->map.core_y && gy < R->map.core_y + 3;
            if (in_core && !core_target) return false;
        }
        return true;
    }
    static Pt nearest_pt(double bx, double by, double s, Pt p) { return {std::clamp(p.x, bx * 1000, (bx + s) * 1000), std::clamp(p.y, by * 1000, (by + s) * 1000)}; }

    void ground_attack(const Obs& o, Act& a) {
        const Pt me{o.x, o.y};
        const int T = o.tick;
        ground_field(o, core, 1600);
        while (via_i < via.size() && dist(me, via[via_i]) < 1800) { ++via_i; gf_tick = -1000; }
        if (T < wait_until) { if (module >= 0) gun_fire(o, a, me, {o.vx, o.vy}); a.has_move = true; a.mx = i64(me.x); a.my = i64(me.y); return; }
        int blocker = -1;
        Pt t;
        if (via_i < via.size()) {
            gf_tick = -1000;
            ground_field(o, via[via_i], 900);
            t = ground_step(me, blocker);
            gf_tick = -1000;
        } else t = ground_step(me, blocker);
        a.has_move = true;
        a.mx = i64(t.x); a.my = i64(t.y);
        if (type == U_MECH) { mech_fire(o, a, me, blocker); return; }
        if (module >= 0 && module != B_AT) {
            truck_escort(o, a, me);
            if (module == B_INTERCEPTOR) interceptor(o, a);
            else gun_fire(o, a, me, {o.vx, o.vy});
            return;
        }
        const double range = module == B_AT ? 8000 : double(R->u[type].range);
        const double speed = module == B_AT ? 1200 : double(R->u[type].shot_speed);
        const double dc = core_dist(me);
        if (dc < range - 1300 && blocker < 0) { a.mx = i64(me.x); a.my = i64(me.y); }
        // target: blocker, core, turrets in reach, vehicles
        double bs_ = 0;
        Pt aim;
        const auto consider = [&](Pt q, double s) { if (s > bs_ && dist(me, q) < range - 80 && dist(me, q) > 10 && !rock_between(me, q)) { bs_ = s; aim = q; } };
        if (blocker >= 0) consider(kcenter(known[size_t(blocker)]), 50);
        if (dc < range - 100) consider(dist(me, core) < range - 100 ? core : nearest_pt(R->map.core_x, R->map.core_y, 3, me), pnum("corew", 60));
        for (const KB& k : known)
            if (k.alive && k.type != B_WALL) {
                const double d = dist(me, kcenter(k));
                consider(kcenter(k), (k.type == B_AUTOCANNON ? 45 : k.type == B_AT ? 42 : k.type == B_MISSILE ? 25 : k.type == B_MG ? 15 : 10) * (1.2 - d / 16000));
            }
        for (const OUnit& u : o.units)
            if (u.enemy && u.type != U_JET) {
                const double d = dist(me, {u.x, u.y});
                const double tt = d / speed;
                consider({u.x + u.vx * tt, u.y + u.vy * tt}, (u.type == U_TRUCK ? 46 : 40) * (1.2 - d / 16000));
            }
        if (bs_ > 0) {
            set_aim(a, aim);
            a.layer = L_GROUND;
            a.fire = o.cd <= 3;
        }
    }
    void mech_fire(const Obs& o, Act& a, Pt me, int blocker) {
        const double reach = 1440;
        if (o.cd > 3) {
            // keep pressing toward the target
        }
        const Pt c = nearest_pt(R->map.core_x, R->map.core_y, 3, me);
        const bool core_ok = dist(me, c) <= reach && hammer_clear(me, c, -5, true);
        if (core_ok) {
            a.target = 0; a.fire = o.cd <= 3;
            a.mx = i64(me.x); a.my = i64(me.y);
            return;
        }
        double bs_ = 0;
        int bt = -1;
        for (size_t i = 0; i < known.size(); ++i) {
            const KB& k = known[i];
            if (!k.alive || k.id < 0 || !k.real) continue;
            const Pt q = nearest_pt(k.x, k.y, k.size, me);
            if (dist(me, q) > reach || !hammer_clear(me, q, int(i), false)) continue;
            double s = k.type == B_WALL ? 3 : k.type == B_AUTOCANNON ? 40 : k.type == B_AT ? 38 : 15;
            if (int(i) == blocker) s += 50;
            if (s > bs_) { bs_ = s; bt = k.id; }
        }
        for (const OUnit& u : o.units)
            if (u.enemy && u.type != U_JET && dist(me, {u.x, u.y}) <= reach + 100 && bs_ < 12) { bs_ = 12; bt = u.id; }
        if (bt >= 0 && bs_ > 3.5) { a.target = bt; a.fire = o.cd <= 3; }
        if (bt >= 0 && blocker >= 0 && known[size_t(blocker)].id == bt) { a.mx = i64(me.x); a.my = i64(me.y); }
    }
    void truck_escort(const Obs& o, Act& a, Pt me) {
        // follow the nearest ground fighter ahead; otherwise keep to the route
        const OUnit* l = nullptr;
        double bd = 1e18;
        for (const OUnit& u : o.units)
            if (!u.enemy && u.type != U_JET && u.type != U_TRUCK) {
                const double d = core_dist({u.x, u.y});
                if (d < bd) { bd = d; l = &u; }
            }
        if (l && dist(me, {l->x, l->y}) < 2500 && core_dist(me) < bd + 1500) { a.mx = i64(me.x); a.my = i64(me.y); }
    }

    // ------------------------------------------------------------ defending vehicles: hold a post and shoot
    void ground_guard(const Obs& o, Act& a) {
        const Pt me{o.x, o.y};
        Pt post = spawn;
        ppt("post", post);
        if (occ.empty()) occ.assign(size_t(W * H), -1);
        std::fill(occ.begin(), occ.end(), -1);
        if (dist(me, post) > 400) { a.has_move = true; a.mx = i64(post.x); a.my = i64(post.y); }
        if (module >= 0) {
            if (module == B_INTERCEPTOR) interceptor(o, a);
            else gun_fire(o, a, me, {o.vx, o.vy});
            return;
        }
        const double range = double(R->u[type].range);
        const OUnit* e = nullptr;
        double bs_ = 1e18;
        for (const OUnit& u : o.units)
            if (u.enemy && u.type != U_JET) {
                const double d = dist(me, {u.x, u.y});
                if (d < bs_) { bs_ = d; e = &u; }
            }
        if (!e) return;
        if (type == U_MECH) {
            if (core_dist({e->x, e->y}) < pnum("radius", 8) * 1000) { a.has_move = true; a.mx = i64(e->x); a.my = i64(e->y); }
            if (bs_ < 1600) { a.target = e->id; a.fire = o.cd <= 3; }
            return;
        }
        if (bs_ < range) {
            const double tt = bs_ / double(R->u[type].shot_speed);
            Pt q{e->x + e->vx * tt, e->y + e->vy * tt};
            clamp_aim(me, q, range - 100);
            if (dist(me, q) > 10) { set_aim(a, q); a.layer = L_GROUND; a.fire = o.cd <= 3; }
        }
    }
};

}  // namespace
