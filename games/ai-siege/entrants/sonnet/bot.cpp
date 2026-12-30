// AI Siege unit program library (siege-unit-1). One process per unit / turret.
// Programs: push, support, strike (attack); turret, guard, patrol (defense). See PROGRAMS.md.
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <queue>
#include <string>
#include <vector>

#include "engine.hpp"

using namespace siege;

namespace {

struct Pt {
    i64 x = 0, y = 0;
};
inline i64 sq(i64 v) { return v * v; }
inline i64 d2(Pt a, Pt b) { return sq(a.x - b.x) + sq(a.y - b.y); }
inline i64 dist(Pt a, Pt b) { return isqrt(d2(a, b)); }
inline Pt toward(Pt a, Pt b, i64 len) {  // point at distance len from a toward b
    const i64 d = dist(a, b);
    if (d <= 0) return a;
    return {a.x + (b.x - a.x) * len / d, a.y + (b.y - a.y) * len / d};
}

struct Veh {
    int id = 0, type = -1, module = -1, hp = 1, cd = 0;
    bool enemy = false, bomb = false;
    i64 x = 0, y = 0, vx = 0, vy = 0;
    Pt p() const { return {x, y}; }
};
struct Bld {
    int id = -1, type = -1, x = 0, y = 0, size = 1, hp = 1;
    bool alive = true;
    i64 seen = -1;
};
struct Rnd {
    int id = 0, kind = 0;  // 1 missile, 2 rocket, 3 bomb
    bool enemy = false, locked = false;
    i64 x = 0, y = 0, vx = 0, vy = 0, impact = 0;
};

const char* B64 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
int b64(char c) {
    for (int k = 0; k < 64; ++k)
        if (B64[k] == c) return k;
    return 0;
}

class Brain {
public:
    void init(const sj::Value& msg) {
        if (const sj::Value* rv = msg.find("rules")) R = Rules::from_json(*rv);
        C = R.cell;
        W = R.map.w;
        H = R.map.h;
        sj::Value s;
        if (const sj::Value* sv = msg.find("self")) s = *sv;
        myid = static_cast<int>(s.get_int("id", 0));
        const std::string type = s.get_string("type", "");
        btype = find_name(B_NAMES, B_COUNT, type);
        utype = find_name(U_NAMES, U_COUNT, type);
        isTurret = btype >= 0;
        attack = s.get_string("side", "defense") == "attack";
        weapon = isTurret ? btype : find_name(B_NAMES, B_COUNT, s.get_string("module", ""));
        program = s.get_string("program", "default");
        if (const sj::Value* p = s.find("params"))
            if (p->is_object()) params = *p;
        rock.assign(static_cast<size_t>(W * H), 0);
        for (const Rect& r : R.map.rocks)
            for (int y = std::max(0, r.y0); y < std::min(H, r.y1); ++y)
                for (int x = std::max(0, r.x0); x < std::min(W, r.x1); ++x) rock[idx(x, y)] = 1;
        topAt.assign(static_cast<size_t>(W * H), -1);
        occ.assign(static_cast<size_t>(W * H), -1);
        // the core is always known
        addBld(0, B_CORE, R.map.core_x, R.map.core_y, R.b[B_CORE].size, R.b[B_CORE].hp);
        decodeBase(params.get_string("b", ""));
        rebuildOcc();
        start = {s.get_int(isTurret ? "cx" : "x", 0), s.get_int(isTurret ? "cy" : "y", 0)};
        wps = cellList("wp");
        tg = cellList("tg");
        bt = cellList("bt");
        std::vector<Pt> ry = cellList("ry");
        if (!ry.empty()) {
            rally = ry[0];
            hasRally = true;
        }
        goTick = params.get_int("go", 0) * R.tick_rate;
        kIdx = params.get_int("k", myid);
        if (!R.map.peaks.empty() && utype == U_JET) buildAir();
        if (program == "default" || !known(program)) program = defaultProgram();
        ready = true;
    }

    sj::Value act(const sj::Value& obs) {
        sj::Value a = sj::Value::object();
        if (!ready) return a;
        read(obs);
        if (isTurret) {
            turretAct(a);
        } else if (attack) {
            if (utype == U_JET) attackJet(a);
            else if (program == "support") supportAct(a);
            else pushAct(a);
        } else {
            if (utype == U_JET) patrolAct(a);
            else guardAct(a);
        }
        if (!attack) report(a);
        return a;
    }

private:
    Rules R;
    i64 C = 1000;
    int W = 64, H = 40;
    sj::Value params = sj::Value::object();
    int myid = 0, utype = -1, btype = -1, weapon = -1;
    bool attack = false, isTurret = false, ready = false;
    std::string program;
    std::vector<char> rock;
    std::vector<Bld> kb;
    std::vector<int> topAt, occ;
    bool occDirty = false;
    std::vector<Veh> veh;
    std::vector<Rnd> rnd;
    i64 tick = 0, lastTick = -1;
    Pt pos, start;
    i64 vx = 0, vy = 0, hp = 0, cd = 0, speedLimit = 0;
    bool bombLoaded = false;
    std::vector<Pt> wps, tg, bt;
    Pt rally;
    bool hasRally = false, rallied = false;
    i64 goTick = 0, kIdx = 0;
    size_t wpIdx = 0;
    std::vector<int> fieldCache;
    Pt fieldGoal{-1, -1};
    i64 fieldTick = -1000;
    std::vector<std::pair<Pt, std::pair<i64, int>>> intel;  // reported enemy clusters (pos, (tick, count))

    static bool known(const std::string& p) {
        return p == "push" || p == "support" || p == "strike" || p == "turret" || p == "guard" || p == "patrol";
    }
    std::string defaultProgram() const {
        if (isTurret) return "turret";
        if (utype == U_JET) return attack ? "strike" : "patrol";
        if (!attack) return "guard";
        if (weapon == B_INTERCEPTOR || weapon == B_AA || weapon == B_MISSILE) return "support";
        return "push";
    }

    size_t idx(int x, int y) const { return static_cast<size_t>(y * W + x); }
    bool inMap(int x, int y) const { return x >= 0 && y >= 0 && x < W && y < H; }
    Pt center(int cx, int cy) const { return {cx * C + C / 2, cy * C + C / 2}; }
    Pt corePt() const { return {R.map.core_x * C + C * 3 / 2, R.map.core_y * C + C * 3 / 2}; }
    Pt bcenter(const Bld& b) const { return {b.x * C + b.size * C / 2, b.y * C + b.size * C / 2}; }
    Pt nearestOn(const Bld& b, Pt p, i64 inset = 0) const {
        return {std::clamp(p.x, b.x * C + inset, (b.x + b.size) * C - inset),
                std::clamp(p.y, b.y * C + inset, (b.y + b.size) * C - inset)};
    }
    i64 rectDist(const Bld& b, Pt p) const { return dist(p, nearestOn(b, p)); }

    std::vector<Pt> cellList(const char* key) const {
        std::vector<Pt> out;
        const sj::Value* v = params.find(key);
        if (!v || !v->is_array()) return out;
        int64_t a = 0, b = 0;
        if (v->a.size() == 2 && v->a[0].as_int(a) && v->a[1].as_int(b)) {
            out.push_back(center(static_cast<int>(a), static_cast<int>(b)));
            return out;
        }
        for (const auto& e : v->a)
            if (e.is_array() && e.a.size() == 2 && e.a[0].as_int(a) && e.a[1].as_int(b))
                out.push_back(center(static_cast<int>(a), static_cast<int>(b)));
        return out;
    }

    void addBld(int id, int type, int x, int y, int size, int hpv) {
        if (!inMap(x, y)) return;
        const int at = topAt[idx(x, y)];
        if (at >= 0 && kb[static_cast<size_t>(at)].type == type) {
            Bld& b = kb[static_cast<size_t>(at)];
            if (!b.alive) occDirty = true;
            b.alive = true;
            if (id >= 0) b.id = id;
            b.hp = hpv;
            b.seen = tick;
            return;
        }
        if (at >= 0) kb[static_cast<size_t>(at)].alive = false;
        Bld b;
        b.id = id;
        b.type = type;
        b.x = x;
        b.y = y;
        b.size = size;
        b.hp = hpv;
        b.seen = tick;
        topAt[idx(x, y)] = static_cast<int>(kb.size());
        kb.push_back(b);
        occDirty = true;
    }

    // "b": known enemy base. type letter + x + y (base64 digits); H/V + x + y + n = wall run.
    void decodeBase(const std::string& s) {
        const std::string letters = "wtmyriu";
        const int types[] = {B_WALL, B_AT, B_MG, B_AA, B_MISSILE, B_INTERCEPTOR, B_AUTOCANNON};
        size_t i = 0;
        while (i + 2 < s.size()) {
            const char c = s[i];
            if (c == 'H' || c == 'V') {
                if (i + 3 >= s.size()) break;
                const int x = b64(s[i + 1]), y = b64(s[i + 2]), n = b64(s[i + 3]);
                for (int k = 0; k < n; ++k) addBld(-1, B_WALL, x + (c == 'H' ? k : 0), y + (c == 'V' ? k : 0), 1, R.b[B_WALL].hp);
                i += 4;
                continue;
            }
            const size_t t = letters.find(c);
            if (t != std::string::npos) {
                const int type = types[t];
                addBld(-1, type, b64(s[i + 1]), b64(s[i + 2]), R.b[type].size, R.b[type].hp);
            }
            i += 3;
        }
    }

    void rebuildOcc() {
        std::fill(occ.begin(), occ.end(), -1);
        for (size_t k = 0; k < kb.size(); ++k) {
            const Bld& b = kb[k];
            if (!b.alive) continue;
            for (int y = b.y; y < b.y + b.size; ++y)
                for (int x = b.x; x < b.x + b.size; ++x)
                    if (inMap(x, y)) occ[idx(x, y)] = static_cast<int>(k);
        }
        occDirty = false;
        fieldTick = -1000;
    }

    i64 vision() const {
        if (isTurret) return R.b[btype].vision;
        i64 v = R.u[std::max(0, utype)].vision;
        if (weapon >= 0) v = std::max(v, R.b[weapon].vision);
        return v;
    }

    void read(const sj::Value& obs) {
        lastTick = tick;
        tick = obs.get_int("tick", 0);
        veh.clear();
        rnd.clear();
        const sj::Value* s = obs.find("self");
        if (s) {
            pos = {s->get_int(isTurret ? "cx" : "x", 0), s->get_int(isTurret ? "cy" : "y", 0)};
            vx = s->get_int("vx", 0);
            vy = s->get_int("vy", 0);
            hp = s->get_int("hp", 0);
            cd = s->get_int("cooldown", 0);
            speedLimit = s->get_int("speedLimit", 0);
            const sj::Value* bm = s->find("bomb");
            bombLoaded = bm && bm->is_bool() && bm->b;
        }
        const std::string mine = attack ? "attack" : "defense";
        if (const sj::Value* ul = obs.find("units"))
            for (const sj::Value& u : ul->a) {
                Veh v;
                v.id = static_cast<int>(u.get_int("id", 0));
                v.type = find_name(U_NAMES, U_COUNT, u.get_string("type", ""));
                if (v.type < 0) continue;
                const std::string m = u.get_string("module", "");
                v.module = m.empty() ? -1 : find_name(B_NAMES, B_COUNT, m);
                v.hp = static_cast<int>(u.get_int("hp", 1));
                v.cd = static_cast<int>(u.get_int("cooldown", 0));
                v.enemy = u.get_string("side", "") != mine;
                const sj::Value* bm = u.find("bomb");
                v.bomb = bm && bm->is_bool() && bm->b;
                v.x = u.get_int("x", 0);
                v.y = u.get_int("y", 0);
                v.vx = u.get_int("vx", 0);
                v.vy = u.get_int("vy", 0);
                veh.push_back(v);
            }
        if (!isTurret) {
            if (const sj::Value* bl = obs.find("buildings"))
                for (const sj::Value& b : bl->a) {
                    const int type = find_name(B_NAMES, B_COUNT, b.get_string("type", ""));
                    if (type < 0) continue;
                    addBld(static_cast<int>(b.get_int("id", 0)), type, static_cast<int>(b.get_int("x", 0)),
                           static_cast<int>(b.get_int("y", 0)), static_cast<int>(b.get_int("size", 1)),
                           static_cast<int>(b.get_int("hp", 1)));
                }
            // anything we should see but don't is gone
            const i64 v = vision() - 300;
            for (Bld& b : kb)
                if (b.alive && b.seen != tick && rectDist(b, pos) <= v) {
                    b.alive = false;
                    occDirty = true;
                }
            if (occDirty) rebuildOcc();
        }
        if (const sj::Value* pl = obs.find("projectiles"))
            for (const sj::Value& p : pl->a) {
                Rnd r;
                r.id = static_cast<int>(p.get_int("id", -1));
                const std::string k = p.get_string("kind", "");
                r.kind = k == "missile" ? 1 : k == "rocket" ? 2 : k == "bomb" ? 3 : 0;
                if (!r.kind) continue;
                r.enemy = p.get_string("side", "") != mine;
                const sj::Value* lk = p.find("locked");
                r.locked = lk && lk->is_bool() && lk->b;
                r.x = p.get_int("x", 0);
                r.y = p.get_int("y", 0);
                r.vx = p.get_int("vx", 0);
                r.vy = p.get_int("vy", 0);
                r.impact = p.get_int("impactTick", 0);
                rnd.push_back(r);
            }
        if (!attack) {
            intel.clear();
            if (const sj::Value* mem = obs.find("memory"))
                for (const auto& e : mem->a) {
                    const std::string t = e.get_string("text", "");
                    long long x = 0, y = 0, n = 0;
                    if (std::sscanf(t.c_str(), "E %lld %lld %lld", &x, &y, &n) == 3) {
                        const i64 when = e.get_int("tick", 0);
                        if (tick - when <= 45) intel.push_back({{x, y}, {when, static_cast<int>(n)}});
                    }
                }
        }
    }

    // ---- geometry ---------------------------------------------------------------------------------------------
    bool rockAt(i64 px, i64 py) const {
        if (px < 0 || py < 0) return false;
        const int cx = static_cast<int>(px / C), cy = static_cast<int>(py / C);
        return inMap(cx, cy) && rock[idx(cx, cy)];
    }
    bool rockLine(Pt a, Pt b) const {  // true when rock blocks the segment
        const i64 L = dist(a, b);
        for (i64 k = 200; k < L; k += 200) {
            const Pt p = toward(a, b, k);
            if (rockAt(p.x, p.y)) return true;
        }
        return false;
    }
    int bldAtPoint(i64 px, i64 py, i64 r) const {
        const int gx0 = static_cast<int>(std::max<i64>(0, (px - r) / C)), gx1 = static_cast<int>(std::min<i64>(W - 1, (px + r) / C));
        const int gy0 = static_cast<int>(std::max<i64>(0, (py - r) / C)), gy1 = static_cast<int>(std::min<i64>(H - 1, (py + r) / C));
        for (int gy = gy0; gy <= gy1; ++gy)
            for (int gx = gx0; gx <= gx1; ++gx) {
                const int k = occ[idx(gx, gy)];
                if (k >= 0 && rectDist(kb[static_cast<size_t>(k)], {px, py}) < r) return k;
            }
        return -1;
    }
    // first building an attacking shell would hit: kb index, -1 none, -2 rock
    int trace(Pt s, Pt t, i64 len) const {
        const i64 L = dist(s, t);
        if (L <= 0) return -1;
        for (i64 k = 200; k <= len; k += 200) {
            const Pt p = {s.x + (t.x - s.x) * k / L, s.y + (t.y - s.y) * k / L};
            const int b = bldAtPoint(p.x, p.y, 150);
            if (b >= 0) return b;
            if (rockAt(p.x, p.y)) return -2;
        }
        return -1;
    }
    bool clearLine(Pt a, Pt b, i64 r) const {
        const i64 L = dist(a, b);
        for (i64 k = 0; k <= L + 149; k += 150) {
            const Pt p = toward(a, b, std::min(k, L));
            const int gx0 = static_cast<int>(std::max<i64>(0, (p.x - r) / C)), gx1 = static_cast<int>(std::min<i64>(W - 1, (p.x + r) / C));
            const int gy0 = static_cast<int>(std::max<i64>(0, (p.y - r) / C)), gy1 = static_cast<int>(std::min<i64>(H - 1, (p.y + r) / C));
            for (int gy = gy0; gy <= gy1; ++gy)
                for (int gx = gx0; gx <= gx1; ++gx) {
                    if (!rock[idx(gx, gy)] && occ[idx(gx, gy)] < 0) continue;
                    const i64 ex = p.x - std::clamp(p.x, gx * C, (gx + 1) * C), ey = p.y - std::clamp(p.y, gy * C, (gy + 1) * C);
                    if (ex * ex + ey * ey < r * r) return false;
                }
        }
        return true;
    }
    bool hammerBlocked(Pt u, Pt t, int targetKb) const {
        const i64 dx = t.x - u.x, dy = t.y - u.y;
        const auto crosses = [this](i64 a, i64 da, i64 b, i64 db, i64 lo_a, i64 lo_b) {
            const i64 span = std::abs(da);
            const i64 step = da > 0 ? lo_a - a : a - (lo_a + C);
            if (step < 0 || step >= span) return false;
            const i64 offset = (b - lo_b) * span + db * step;
            return offset >= 0 && offset <= C * span;
        };
        const int x0 = static_cast<int>(std::max<i64>(0, (std::min(u.x, t.x) - 1) / C));
        const int y0 = static_cast<int>(std::max<i64>(0, (std::min(u.y, t.y) - 1) / C));
        const int x1 = static_cast<int>(std::min<i64>(W - 1, std::max(u.x, t.x) / C));
        const int y1 = static_cast<int>(std::min<i64>(H - 1, std::max(u.y, t.y) / C));
        for (int gy = y0; gy <= y1; ++gy)
            for (int gx = x0; gx <= x1; ++gx) {
                const int k = occ[idx(gx, gy)];
                if (!rock[idx(gx, gy)] && (k < 0 || k == targetKb)) continue;
                if (crosses(u.x, dx, u.y, dy, gx * C, gy * C) || crosses(u.y, dy, u.x, dx, gy * C, gx * C)) return true;
            }
        return false;
    }

    // ---- ground path ------------------------------------------------------------------------------------------
    bool hard(int x, int y) const { return rock[idx(x, y)] || occ[idx(x, y)] >= 0; }
    int enterCost(int x, int y, int wallCost, int turretCost, const std::vector<char>& danger) const {
        const int k = occ[idx(x, y)];
        if (rock[idx(x, y)]) return -1;
        int c = danger.empty() ? 0 : danger[idx(x, y)];
        if (k >= 0) {
            if (!attack) return -1;
            const Bld& b = kb[static_cast<size_t>(k)];
            if (b.type == B_WALL) c += wallCost * (b.hp + 150) / 450;
            else if (b.type == B_CORE) c += 400;
            else c += turretCost;
        }
        return c;
    }
    std::vector<char> dangerMap(int per) const {
        std::vector<char> d;
        if (!attack || per <= 0) return d;
        d.assign(static_cast<size_t>(W * H), 0);
        for (const Bld& b : kb) {
            if (!b.alive || !(b.type == B_AT || b.type == B_AUTOCANNON || b.type == B_MISSILE)) continue;
            const Pt c = bcenter(b);
            const i64 r = R.b[b.type].range;
            const int x0 = static_cast<int>(std::max<i64>(0, (c.x - r) / C)), x1 = static_cast<int>(std::min<i64>(W - 1, (c.x + r) / C));
            const int y0 = static_cast<int>(std::max<i64>(0, (c.y - r) / C)), y1 = static_cast<int>(std::min<i64>(H - 1, (c.y + r) / C));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    if (d2(center(x, y), c) <= r * r) d[idx(x, y)] = static_cast<char>(std::min(100, d[idx(x, y)] + per));
        }
        return d;
    }
    void buildField(Pt goal, int wallCost, int turretCost, int dangerPer) {
        const std::vector<char> danger = dangerMap(dangerPer);
        std::vector<int>& f = fieldCache;
        f.assign(static_cast<size_t>(W * H), INT_MAX);
        std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>, std::greater<std::pair<int, int>>> q;
        const int gx = static_cast<int>(std::clamp<i64>(goal.x / C, 0, W - 1)), gy = static_cast<int>(std::clamp<i64>(goal.y / C, 0, H - 1));
        const int gk = occ[idx(gx, gy)];
        if (gk >= 0) {
            const Bld& b = kb[static_cast<size_t>(gk)];
            for (int y = b.y; y < b.y + b.size; ++y)
                for (int x = b.x; x < b.x + b.size; ++x)
                    if (inMap(x, y)) {
                        f[idx(x, y)] = 0;
                        q.push({0, static_cast<int>(idx(x, y))});
                    }
        } else {
            f[idx(gx, gy)] = 0;
            q.push({0, static_cast<int>(idx(gx, gy))});
        }
        while (!q.empty()) {
            const auto [d, c] = q.top();
            q.pop();
            if (d > f[static_cast<size_t>(c)]) continue;
            const int cx = c % W, cy = c / W;
            int ec = f[static_cast<size_t>(c)] == 0 ? 0 : enterCost(cx, cy, wallCost, turretCost, danger);
            if (ec < 0) ec = 1000;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || !inMap(nx, ny)) continue;
                    if (rock[idx(nx, ny)] || (!attack && occ[idx(nx, ny)] >= 0)) continue;
                    if (dx && dy && (hard(nx, cy) || hard(cx, ny))) continue;
                    const int nd = d + (dx && dy ? 14 : 10) + ec;
                    if (nd < f[idx(nx, ny)]) {
                        f[idx(nx, ny)] = nd;
                        q.push({nd, static_cast<int>(idx(nx, ny))});
                    }
                }
        }
    }

    struct Route {
        Pt move;
        int blocker = -1;  // kb index of the first building on the route
        bool immediate = false;
        bool ok = false;
    };
    Route route(Pt goal, int wallCost, int turretCost, int dangerPer) {
        if (fieldTick < 0 || d2(goal, fieldGoal) > 0 || tick - fieldTick >= 45) {
            buildField(goal, wallCost, turretCost, dangerPer);
            fieldGoal = goal;
            fieldTick = tick;
        }
        Route out;
        out.move = goal;
        const std::vector<int>& f = fieldCache;
        int cx = static_cast<int>(std::clamp<i64>(pos.x / C, 0, W - 1)), cy = static_cast<int>(std::clamp<i64>(pos.y / C, 0, H - 1));
        Pt best = pos;
        bool first = true;
        for (int step = 0; step < 8; ++step) {
            if (f[idx(cx, cy)] == 0) {
                if (first) best = goal;
                break;
            }
            int bv = INT_MAX, bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if ((!dx && !dy) || !inMap(nx, ny) || f[idx(nx, ny)] == INT_MAX) continue;
                    if (dx && dy && (hard(nx, cy) || hard(cx, ny))) continue;
                    int extra = 0;
                    const int k = occ[idx(nx, ny)];
                    if (k >= 0) {
                        const Bld& b = kb[static_cast<size_t>(k)];
                        extra = b.type == B_WALL ? wallCost * (b.hp + 150) / 450 : b.type == B_CORE ? 0 : turretCost;
                    }
                    const int v = f[idx(nx, ny)] + (dx && dy ? 14 : 10) + extra;
                    if (v < bv) {
                        bv = v;
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            const int k = occ[idx(bx, by)];
            if (k >= 0) {
                out.blocker = k;
                out.immediate = step == 0;
                break;
            }
            cx = bx;
            cy = by;
            const Pt c = center(cx, cy);
            if (first || clearLine(pos, c, 470)) best = c;
            first = false;
            out.ok = true;
        }
        out.move = best;
        return out;
    }

    void setMove(sj::Value& a, Pt p) const { a.set("move", sj::ints({p.x, p.y})); }

    // ---- shooting ---------------------------------------------------------------------------------------------
    i64 range() const {
        if (isTurret || weapon >= 0) return R.b[weapon].range;
        return R.u[utype].range;
    }
    i64 shotSpeed() const { return weapon >= 0 ? R.b[weapon].shot_speed : R.u[utype].shot_speed; }
    int dmgTo(int type) const { return weapon >= 0 ? R.b[weapon].damage[type] : R.u[utype].damage[type]; }
    int bldDamage() const { return weapon >= 0 ? R.b[weapon].damage_building : R.u[utype].damage_building; }
    bool canAir() const { return weapon == B_AA || weapon == B_MG || weapon == B_AUTOCANNON || weapon == B_MISSILE; }
    bool canGround() const { return weapon != B_AA; }

    Pt leadPoint(const Veh& t, i64 speed) const {
        Pt a = t.p();
        if (speed <= 0) return a;
        const i64 wait = std::clamp<i64>(cd - 1, 0, 2);
        for (int pass = 0; pass < 3; ++pass) {
            const i64 flight = 1 + dist(pos, a) / speed;
            a = {t.x + t.vx * (wait + flight), t.y + t.vy * (wait + flight)};
        }
        return a;
    }
    Pt clampRange(Pt a, i64 r) const {
        if (d2(pos, a) > r * r) return toward(pos, a, r - 2);
        return a;
    }
    void fireAt(sj::Value& a, Pt aim, bool air, int targetId) const {
        aim.x = std::clamp(aim.x, -R.air_margin, W * C + R.air_margin);
        aim.y = std::clamp(aim.y, -R.air_margin, H * C + R.air_margin);
        aim = clampRange(aim, range());
        if (d2(aim, pos) == 0) return;
        a.set("aimAt", sj::ints({aim.x, aim.y}));
        if (cd > R.decision_ticks) return;
        a.set("fire", sj::Value::boolean(true));
        a.set("layer", sj::Value::str(air ? "air" : "ground"));
        if (weapon == B_MISSILE) a.set("target", sj::Value::integer(targetId));
    }

    int unitMax(const Veh& v) const { return R.u[v.type].hp; }

    // value of shooting an enemy unit with this weapon
    i64 unitValue(const Veh& u) const {
        i64 s = 0;
        const bool air = u.type == U_JET;
        if (air) s = u.bomb ? 140 : 90;
        else if (u.type == U_MECH) s = 80;
        else if (u.type == U_TANK) s = 75;
        else if (u.type == U_CAR) s = 45;
        else if (u.type == U_TRUCK) {
            s = u.module == B_INTERCEPTOR ? 95 : u.module == B_AA ? 85 : u.module == B_AT ? 100 : u.module == B_MISSILE ? 92 : 80;
            if (!attack && u.module == B_AA) s = 70;
        }
        if (weapon == B_MG && u.type == U_CAR) s = 120;
        if (weapon == B_AT && u.type == U_MECH) s = 95;
        s += (unitMax(u) - u.hp) * 45 / std::max(1, unitMax(u));
        if (u.hp <= dmgTo(u.type)) s += 20;
        if (!attack) {
            const i64 cdist = dist(u.p(), corePt()) / C;
            if (cdist < 16) s += (16 - cdist) * 3;
        }
        return s;
    }

    // Best enemy vehicle for a gun (not mech). Returns true and fills the order.
    bool shootUnits(sj::Value& a, const std::string& priority) const {
        const Veh* best = nullptr;
        i64 bs = LLONG_MIN;
        Pt bestAim;
        const i64 rg = range();
        const int pr = find_name(U_NAMES, U_COUNT, priority);
        for (const Veh& u : veh) {
            if (!u.enemy || dmgTo(u.type) <= 0) continue;
            const bool air = u.type == U_JET;
            if (air ? !canAir() : !canGround()) continue;
            if (d2(pos, u.p()) > sq(rg + (weapon == B_MISSILE ? 0 : 500))) continue;
            Pt aim = weapon == B_MISSILE ? u.p() : leadPoint(u, shotSpeed());
            if (d2(pos, aim) > sq(rg)) {
                if (d2(pos, aim) > sq(rg + 700)) continue;
                aim = clampRange(aim, rg);
            }
            if (!air && weapon != B_MISSILE && rockLine(pos, aim)) continue;
            i64 s = unitValue(u);
            if (pr >= 0 && u.type == pr) s += 30;
            const i64 dd = dist(pos, u.p());
            s -= dd / 1000;
            if (weapon == B_AT) s -= std::abs(angle_diff(static_cast<int>(lastAim), best_angle(aim.x - pos.x, aim.y - pos.y))) / 8;
            if (s > bs) {
                bs = s;
                best = &u;
                bestAim = aim;
            }
        }
        if (!best) return false;
        fireAt(a, bestAim, best->type == U_JET, best->id);
        return true;
    }
    i64 lastAim = 180;

    bool shootJet(sj::Value& a) const {
        if (!canAir()) return false;
        const Veh* best = nullptr;
        Pt bestAim;
        i64 bs = LLONG_MIN;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type != U_JET) continue;
            const Pt aim = leadPoint(u, shotSpeed());
            if (d2(pos, aim) > sq(range())) continue;
            const i64 s = (u.bomb ? 100000 : 0) - u.hp * 100 - dist(pos, u.p()) / 100;
            if (s > bs) {
                bs = s;
                best = &u;
                bestAim = aim;
            }
        }
        if (!best) return false;
        fireAt(a, bestAim, true, best->id);
        return true;
    }

    // ---- interception -------------------------------------------------------------------------------------------
    bool intercept(sj::Value& a) const {
        if (cd > R.decision_ticks) return false;
        const i64 rg = R.b[B_INTERCEPTOR].range;
        std::vector<std::pair<i64, int>> list;
        // with a loaded enemy jet closing in, every other interceptor saves its shot for the bomb
        bool hold = false;
        if (params.get_int("i", 0) % 2 == 0 && params.get_int("hold", 1) != 0)
            for (const Veh& u : veh)
                if (u.enemy && u.type == U_JET && u.bomb && d2(pos, u.p()) <= sq(4500) &&
                    u.vx * (pos.x - u.x) + u.vy * (pos.y - u.y) > 0)
                    hold = true;
        for (const Rnd& r : rnd) {
            if (!r.enemy || r.locked || (hold && r.kind != 3)) continue;
            const Pt p = {r.x, r.y};
            const i64 dd = dist(pos, p);
            // missiles/rockets may come into reach during this turn
            if (dd > rg + (r.kind == 3 ? 0 : 1000)) continue;
            i64 key = 0;
            if (r.kind == 3) key = 0 + std::max<i64>(0, r.impact - tick) * 100;
            else if (r.kind == 2) key = 100000 + dist(p, corePt()) / 10;
            else key = 200000 + dd / 10;
            list.push_back({key, r.id});
        }
        if (list.empty()) return false;
        std::sort(list.begin(), list.end());
        const size_t i = static_cast<size_t>(std::max<i64>(0, params.get_int("i", 0))) % list.size();
        a.set("fire", sj::Value::boolean(true));
        a.set("intercept", sj::Value::integer(list[i].second));
        return true;
    }

    // ---- turrets ------------------------------------------------------------------------------------------------
    void turretAct(sj::Value& a) {
        if (weapon == B_INTERCEPTOR) {
            intercept(a);
            return;
        }
        shootUnits(a, priorityOf);
        if (const sj::Value* aim = a.find("aimAt"))
            if (aim->a.size() == 2) lastAim = best_angle(aim->a[0].i - pos.x, aim->a[1].i - pos.y);
    }

    // ---- defender intel -----------------------------------------------------------------------------------------
    void report(sj::Value& a) const {
        const Veh* best = nullptr;
        int bn = 0;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type == U_JET) continue;
            int n = 0;
            for (const Veh& v : veh)
                if (v.enemy && v.type != U_JET && d2(u.p(), v.p()) <= sq(2500)) ++n;
            if (n > bn) {
                bn = n;
                best = &u;
            }
        }
        if (!best) return;
        sj::Value m = sj::Value::object();
        m.set("slot", sj::Value::integer(myid % 48));
        m.set("text", sj::Value::str("E " + std::to_string(best->x + best->vx * 6) + " " + std::to_string(best->y + best->vy * 6) +
                                     " " + std::to_string(bn)));
        a.set("remember", m);
    }

    // ---- defending ground units ---------------------------------------------------------------------------------
    void guardAct(sj::Value& a) {
        std::vector<Pt> post = cellList("post");
        const Pt home = post.empty() ? start : post[0];
        const i64 leash = params.get_int("leash", 5) * C;
        const i64 alert = params.get_int("alert", 18) * C;
        // nearest threat known (seen, or reported)
        const Veh* foe = nullptr;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type == U_JET) continue;
            if (dist(u.p(), corePt()) > alert) continue;
            if (!foe || d2(pos, u.p()) < d2(pos, foe->p())) foe = &u;
        }
        Pt goal = home;
        const bool mech = utype == U_MECH;
        if (weapon == B_INTERCEPTOR) {
            intercept(a);
        } else if (mech) {
            hammerStrike(a, -1);
        } else {
            shootUnits(a, "");
        }
        const i64 reach = mech ? 1300 : weapon == B_INTERCEPTOR ? 5000 : range() - 500;
        if (foe && weapon != B_INTERCEPTOR) {
            const i64 fd = dist(pos, foe->p());
            if (fd > reach || (!mech && rockLine(pos, foe->p()))) goal = foe->p();
            else if (!mech) goal = pos;
            else goal = foe->p();
        } else if (!intel.empty() && weapon != B_INTERCEPTOR) {
            Pt best = home;
            i64 bd = LLONG_MAX;
            for (const auto& e : intel)
                if (dist(e.first, corePt()) <= alert && d2(e.first, home) < bd) {
                    bd = d2(e.first, home);
                    best = e.first;
                }
            goal = best;
        }
        if (dist(goal, home) > leash) goal = toward(home, goal, leash);
        if (d2(goal, pos) <= sq(300)) {
            a.set("move", sj::Value::null());
            return;
        }
        const Route r = route(goal, 0, 0, 0);
        if (!r.ok) {
            setMove(a, clearLine(pos, goal, 460) ? goal : home);
            return;
        }
        if (dist(r.move, home) > leash + 3 * C) setMove(a, home);
        else setMove(a, r.move);
    }

    // ---- mech hammer (both sides) -------------------------------------------------------------------------------
    bool hammerStrike(sj::Value& a, int blocker) const {
        const i64 rg = R.u[U_MECH].range;
        int best = -1;
        i64 bs = LLONG_MIN;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type == U_JET) continue;
            const Pt p = {u.x + u.vx, u.y + u.vy};
            if (dist(pos, p) > rg + 100 || hammerBlocked(pos, u.p(), -1)) continue;
            const i64 s = 50 + (u.hp <= 45 ? 40 : 0) + (unitMax(u) - u.hp) * 10 / unitMax(u) + (u.module >= 0 ? 8 : 0);
            if (s > bs) {
                bs = s;
                best = u.id;
            }
        }
        if (attack) {
            for (size_t k = 0; k < kb.size(); ++k) {
                const Bld& b = kb[k];
                if (!b.alive || b.id < 0) continue;
                const Pt q = nearestOn(b, pos);
                if (dist(pos, q) > rg || hammerBlocked(pos, q, static_cast<int>(k))) continue;
                i64 s = b.type == B_CORE ? 200 : b.type == B_WALL ? 30 : 100;
                if (b.type == B_WALL && static_cast<int>(k) == blocker) s = 90;
                if (isPriority(b)) s += 150;
                s += std::max(0, R.b[b.type].hp - b.hp) * 15 / std::max(1, R.b[b.type].hp);
                if (b.type != B_CORE && b.hp <= 150) s += 10;
                if (s > bs) {
                    bs = s;
                    best = b.id;
                }
            }
        }
        if (best < 0 || cd > R.decision_ticks) return best >= 0;
        a.set("fire", sj::Value::boolean(true));
        a.set("target", sj::Value::integer(best));
        return true;
    }

    bool isPriority(const Bld& b) const {
        for (const Pt& p : tg) {
            const int cx = static_cast<int>(p.x / C), cy = static_cast<int>(p.y / C);
            if (cx >= b.x && cx < b.x + b.size && cy >= b.y && cy < b.y + b.size) return true;
        }
        return false;
    }

    i64 bldValue(int k, int blocker) const {
        const Bld& b = kb[static_cast<size_t>(k)];
        i64 s = 0;
        switch (b.type) {
            case B_CORE: s = 110; break;
            case B_AUTOCANNON: s = 80; break;
            case B_AT: s = 82; break;
            case B_INTERCEPTOR: s = 60; break;
            case B_MISSILE: s = 65; break;
            case B_AA: s = 45; break;
            case B_MG: s = 40; break;
            default: s = 16; break;
        }
        if (k == blocker) s += b.type == B_WALL ? 30 : 20;
        if (isPriority(b)) s += 100;
        s += std::max(0, R.b[b.type].hp - b.hp) * 20 / std::max(1, R.b[b.type].hp);
        return s;
    }

    // Attacking direct-fire shell: pick what the shell will actually hit.
    bool shootGround(sj::Value& a, int blocker) const {
        const i64 rg = range();
        const bool bld = bldDamage() > 0;
        i64 bs = 0;
        Pt bestAim;
        int bestId = -1;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type == U_JET || dmgTo(u.type) <= 0) continue;
            if (d2(pos, u.p()) > sq(rg + 300)) continue;
            const Pt aim = clampRange(leadPoint(u, shotSpeed()), rg);
            const int hit = trace(pos, aim, dist(pos, aim) - 400);
            i64 s = 0;
            if (hit == -1) s = unitValue(u);
            else if (hit >= 0 && bld) s = bldValue(hit, blocker);
            if (s > bs) {
                bs = s;
                bestAim = aim;
                bestId = u.id;
            }
        }
        if (bld) {
            int tried = 0;
            std::vector<std::pair<i64, int>> cand;
            for (size_t k = 0; k < kb.size(); ++k) {
                const Bld& b = kb[k];
                if (!b.alive) continue;
                const i64 dd = rectDist(b, pos);
                if (dd > rg + 700) continue;
                cand.push_back({bldValue(static_cast<int>(k), blocker) * 1000 - dd / 10, static_cast<int>(k)});
            }
            std::sort(cand.rbegin(), cand.rend());
            for (const auto& c : cand) {
                if (++tried > 24) break;
                const Bld& b = kb[static_cast<size_t>(c.second)];
                if (bldValue(c.second, blocker) <= bs) break;
                const Pt aim0 = nearestOn(b, pos, std::min<i64>(400, b.size * C / 2));
                const Pt aim = clampRange(aim0, rg);
                const int hit = trace(pos, aim, std::min(dist(pos, aim0) + 600, rg + 900));
                if (hit < 0) continue;
                const i64 s = bldValue(hit, blocker);
                if (s > bs) {
                    bs = s;
                    bestAim = aim;
                    bestId = -2;
                }
            }
        }
        if (bs <= 0) return false;
        (void)bestId;
        fireAt(a, bestAim, false, 0);
        return true;
    }

    // ---- attacking ground units -----------------------------------------------------------------------------------
    Pt currentGoal() {
        if (hasRally && !rallied) {
            if (tick >= goTick) rallied = true;
            else return rally;
        }
        while (wpIdx < wps.size() && d2(pos, wps[wpIdx]) <= sq(2 * C + 200)) ++wpIdx;
        if (wpIdx < wps.size()) return wps[wpIdx];
        // priority targets first, while they stand
        for (const Pt& p : tg) {
            const int cx = static_cast<int>(p.x / C), cy = static_cast<int>(p.y / C);
            if (inMap(cx, cy) && occ[idx(cx, cy)] >= 0 && utype == U_MECH) return p;
        }
        return corePt();
    }

    int wallCost() const {
        const i64 base = params.get_int("wc", utype == U_MECH ? 30 : 60);
        return static_cast<int>(std::clamp<i64>(base, 0, 2000));
    }

    void pushAct(sj::Value& a) {
        const bool waiting = hasRally && !rallied && tick < goTick;
        const Pt goal = currentGoal();
        const int dc = static_cast<int>(params.get_int("dc", 1));
        Route r = route(goal, wallCost(), 60, dc);
        const Bld* blk = r.blocker >= 0 ? &kb[static_cast<size_t>(r.blocker)] : nullptr;
        if (utype == U_MECH) {
            hammerStrike(a, r.blocker);
            if (waiting && d2(pos, goal) <= sq(1500)) {
                a.set("move", sj::Value::null());
            } else if (blk && (r.immediate || rectDist(*blk, pos) <= 2 * C)) {
                setMove(a, nearestOn(*blk, pos));
            } else if (core_reach(1450)) {
                a.set("move", sj::Value::null());
            } else {
                setMove(a, r.move);
            }
            return;
        }
        if (weapon == B_INTERCEPTOR) intercept(a);
        else if (weapon == B_MISSILE || weapon == B_AA) shootUnits(a, "");
        else if (!shootJet(a)) shootGround(a, r.blocker);
        // movement
        const i64 standoff = std::min<i64>(params.get_int("so", weapon == B_AT ? 75 : 45) * 100, range() - 300);
        if (waiting && d2(pos, goal) <= sq(1500)) {
            a.set("move", sj::Value::null());
        } else if (utype == U_CAR) {
            // cars run ahead right up to the walls: they sweep the mines for the heavy units
            setMove(a, blk && r.immediate ? nearestOn(*blk, pos) : r.move);
        } else if (blk && rectDist(*blk, pos) <= (bldDamage() > 0 ? standoff : 4000)) {
            a.set("move", sj::Value::null());
        } else if (core_reach(standoff)) {
            a.set("move", sj::Value::null());
        } else {
            setMove(a, r.move);
        }
    }

    bool core_reach(i64 r) const {
        const Bld& core = kb[0];
        if (rectDist(core, pos) > r) return false;
        const Pt q = nearestOn(core, pos, 300);
        if (utype == U_MECH) return !hammerBlocked(pos, nearestOn(core, pos), 0);
        const int hit = trace(pos, q, dist(pos, q) + 600);
        return hit == 0;
    }

    // Interceptor / AA / missile trucks: stay just behind the leading fighter.
    void supportAct(sj::Value& a) {
        const Pt goal = currentGoal();
        if (weapon == B_INTERCEPTOR) intercept(a);
        else if (weapon == B_MISSILE || weapon == B_AA) shootUnits(a, "");
        else if (weapon >= 0) shootGround(a, -1);
        const Veh* lead = nullptr;
        i64 bd = LLONG_MAX;
        for (const Veh& u : veh) {
            if (u.enemy || (u.type != U_MECH && u.type != U_TANK)) continue;
            const i64 s = dist(u.p(), corePt()) + dist(u.p(), pos) / 2;
            if (s < bd) {
                bd = s;
                lead = &u;
            }
        }
        const i64 back = params.get_int("back", weapon == B_MISSILE ? 70 : 20) * 100;
        Pt target = goal;
        if (lead) {
            target = toward(lead->p(), start, back);
        }
        const bool waiting = hasRally && !rallied && tick < goTick;
        if (waiting && d2(pos, goal) <= sq(1500)) {
            a.set("move", sj::Value::null());
            return;
        }
        if (d2(pos, target) <= sq(900)) {
            a.set("move", sj::Value::null());
            return;
        }
        const Route r = route(target, 400, 200, 1);
        if (r.blocker >= 0 && rectDist(kb[static_cast<size_t>(r.blocker)], pos) <= 2 * C) a.set("move", sj::Value::null());
        else setMove(a, r.move);
    }

    // ---- air ----------------------------------------------------------------------------------------------------
    static constexpr i64 SUB = 250;
    int aw = 0, ah = 0;
    std::vector<char> airBad;   // sub-cells too close to a peak
    std::vector<char> airCell;  // cells to avoid in route planning
    void buildAir() {
        const i64 m = R.air_margin;
        aw = static_cast<int>((W * C + 2 * m) / SUB + 1);
        ah = static_cast<int>((H * C + 2 * m) / SUB + 1);
        airBad.assign(static_cast<size_t>(aw * ah), 0);
        const i64 rr = R.u[U_JET].radius + 200;
        for (const Rect& p : R.map.peaks) {
            const i64 x0 = p.x0 * C - rr, x1 = p.x1 * C + rr, y0 = p.y0 * C - rr, y1 = p.y1 * C + rr;
            for (int j = std::max<i64>(0, (y0 + m) / SUB); j < ah && j * SUB - m <= y1; ++j)
                for (int i = std::max<i64>(0, (x0 + m) / SUB); i < aw && i * SUB - m <= x1; ++i) {
                    const i64 px = i * SUB - m + SUB / 2, py = j * SUB - m + SUB / 2;
                    const i64 dx = px - std::clamp(px, p.x0 * C, p.x1 * C), dy = py - std::clamp(py, p.y0 * C, p.y1 * C);
                    if (dx * dx + dy * dy < rr * rr) airBad[static_cast<size_t>(j * aw + i)] = 1;
                }
        }
        airCell.assign(static_cast<size_t>(W * H), 0);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const Pt c = center(x, y);
                for (const Rect& p : R.map.peaks) {
                    const i64 dx = c.x - std::clamp(c.x, p.x0 * C, p.x1 * C), dy = c.y - std::clamp(c.y, p.y0 * C, p.y1 * C);
                    if (dx * dx + dy * dy < sq(1150)) airCell[idx(x, y)] = 1;
                }
            }
    }
    bool airUnsafe(i64 px, i64 py) const {
        if (airBad.empty()) return false;
        const int i = static_cast<int>((px + R.air_margin) / SUB), j = static_cast<int>((py + R.air_margin) / SUB);
        if (i < 0 || j < 0 || i >= aw || j >= ah) return false;
        return airBad[static_cast<size_t>(j * aw + i)];
    }
    struct JS {
        i64 x, y, vx, vy;
    };
    void jstep(JS& s, i64 mx, i64 my, i64 thr, i64 lim) const {
        Engine::step_air_velocity(s.vx, s.vy, mx - s.x, my - s.y, thr, lim, R.u[U_JET]);
        s.x = std::clamp(s.x + s.vx, -R.air_margin, W * C + R.air_margin);
        s.y = std::clamp(s.y + s.vy, -R.air_margin, H * C + R.air_margin);
    }
    // ticks survived following (mx,my) then turning away; 1000 = safe
    int airSafety(Pt m, i64 thr) const {
        const i64 lim = speedLimit > 0 ? speedLimit : 250;
        JS s{pos.x, pos.y, vx, vy};
        for (int t = 0; t < 8; ++t) {
            jstep(s, m.x, m.y, thr, lim);
            if (airUnsafe(s.x, s.y)) return t;
        }
        int worst = 8;
        for (int side = -1; side <= 1; side += 2) {
            JS e = s;
            int t = 0;
            for (; t < 48; ++t) {
                jstep(e, e.x - side * e.vy * 20, e.y + side * e.vx * 20, 150, lim);
                if (airUnsafe(e.x, e.y)) break;
            }
            if (t >= 48) return 1000;
            worst = std::max(worst, 8 + t);
        }
        return worst;
    }
    bool airLine(Pt a, Pt b) const {
        const i64 L = dist(a, b);
        for (i64 k = 0; k < L; k += 300) {
            const Pt p = toward(a, b, k);
            const int cx = static_cast<int>(p.x / C), cy = static_cast<int>(p.y / C);
            if (p.x >= 0 && p.y >= 0 && inMap(cx, cy) && airCell[idx(cx, cy)]) return false;
        }
        return true;
    }
    std::vector<int> airField;
    Pt airGoal{-1, -1};
    Pt airWaypoint(Pt goal) {
        if (airCell.empty() || airLine(pos, goal)) return goal;
        if (airField.empty() || d2(goal, airGoal) > sq(1500)) {
            airGoal = goal;
            airField.assign(static_cast<size_t>(W * H), INT_MAX);
            std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>, std::greater<std::pair<int, int>>> q;
            const int gx = static_cast<int>(std::clamp<i64>(goal.x / C, 0, W - 1)), gy = static_cast<int>(std::clamp<i64>(goal.y / C, 0, H - 1));
            airField[idx(gx, gy)] = 0;
            q.push({0, static_cast<int>(idx(gx, gy))});
            while (!q.empty()) {
                const auto [d, c] = q.top();
                q.pop();
                if (d > airField[static_cast<size_t>(c)]) continue;
                const int cx = c % W, cy = c / W;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = cx + dx, ny = cy + dy;
                        if ((!dx && !dy) || !inMap(nx, ny)) continue;
                        int cost = dx && dy ? 14 : 10;
                        if (airCell[idx(nx, ny)]) cost += 300;
                        const int nd = d + cost;
                        if (nd < airField[idx(nx, ny)]) {
                            airField[idx(nx, ny)] = nd;
                            q.push({nd, static_cast<int>(idx(nx, ny))});
                        }
                    }
            }
        }
        int cx = static_cast<int>(std::clamp<i64>(pos.x / C, 0, W - 1)), cy = static_cast<int>(std::clamp<i64>(pos.y / C, 0, H - 1));
        Pt best = goal;
        bool any = false;
        for (int step = 0; step < 14; ++step) {
            int bv = airField[idx(cx, cy)], bx = -1, by = -1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx, ny = cy + dy;
                    if (!inMap(nx, ny)) continue;
                    if (airField[idx(nx, ny)] < bv) {
                        bv = airField[idx(nx, ny)];
                        bx = nx;
                        by = ny;
                    }
                }
            if (bx < 0) break;
            cx = bx;
            cy = by;
            const Pt c = center(cx, cy);
            if (!any || airLine(pos, c)) best = c;
            any = true;
        }
        if (d2(pos, best) < sq(4000)) best = toward(pos, best, 4000);
        return best;
    }
    // Steer toward goal (routing around peaks), with a safety check.
    void fly(sj::Value& a, Pt goal, i64 thr) {
        const Pt wp = airWaypoint(goal);
        const bool aligned = in_fire_cone(vx, vy, wp.x - pos.x, wp.y - pos.y, 60);
        if (!aligned && d2(pos, wp) < sq(5000)) thr = 150;
        if (airBad.empty()) {
            setMove(a, wp);
            a.set("throttle", sj::Value::integer(thr));
            return;
        }
        const int want = best_angle(wp.x - pos.x, wp.y - pos.y);
        static const int off[] = {0, 15, -15, 30, -30, 50, -50, 75, -75, 105, -105, 140, -140, 180};
        Pt bm = wp;
        i64 bt2 = thr;
        int bs = -1;
        for (int o : off) {
            Pt m = wp;
            if (o != 0) m = {pos.x + cos_deg(want + o) * 6000 / TRIG_SCALE, pos.y + sin_deg(want + o) * 6000 / TRIG_SCALE};
            for (i64 t : {thr, static_cast<i64>(150)}) {
                const int s = airSafety(m, t);
                if (s > bs) {
                    bs = s;
                    bm = m;
                    bt2 = t;
                }
                if (s >= 1000) break;
            }
            if (bs >= 1000) break;
        }
        setMove(a, bm);
        a.set("throttle", sj::Value::integer(bt2));
    }

    // Rocket at a ground point, when in the cone and range.
    bool rocket(sj::Value& a, Pt aim) const {
        if (cd > R.decision_ticks) return false;
        const i64 rg = R.u[U_JET].range;
        const Pt next = {pos.x + vx, pos.y + vy};
        if (d2(next, aim) > sq(rg - 100)) return false;
        if (!in_fire_cone(vx, vy, aim.x - next.x, aim.y - next.y, 40)) return false;
        a.set("fire", sj::Value::boolean(true));
        a.set("aimAt", sj::ints({std::clamp(aim.x, -R.air_margin, W * C + R.air_margin), std::clamp(aim.y, -R.air_margin, H * C + R.air_margin)}));
        a.set("layer", sj::Value::str("ground"));
        return true;
    }

    // Count of enemy ground units a bomb dropped at p would hit (positions 12 ticks ahead).
    int bombHits(Pt p) const {
        const i64 r = R.u[U_JET].bomb.splash;
        int n = 0;
        for (const Veh& u : veh)
            if (u.enemy && u.type != U_JET && d2({u.x + u.vx * 12, u.y + u.vy * 12}, p) <= sq(r - 150)) {
                int coming = 0;
                for (const Rnd& b : rnd)
                    if (!b.enemy && b.kind == 3 && !b.locked &&
                        d2({u.x + u.vx * (b.impact - tick), u.y + u.vy * (b.impact - tick)}, {b.x, b.y}) <= sq(r - 150))
                        ++coming;
                if (coming * 150 < u.hp) n += u.module == B_INTERCEPTOR || u.module == B_AA ? 2 : 1;
            }
        return n;
    }
    i64 bombBuildingValue(Pt p) const {
        const i64 r = R.u[U_JET].bomb.splash;
        i64 v = 0;
        for (const Bld& b : kb) {
            if (!b.alive || rectDist(b, p) > r) continue;
            v += b.type == B_CORE ? 60 : b.type == B_WALL ? 8 : 40;
        }
        return v;
    }

    // Pick the best rocket target and run at it; egress while reloading.
    void rocketRun(sj::Value& a, Pt tgt, Pt aim) {
        rocket(a, aim);
        const i64 dd = dist(pos, tgt);
        if (cd > 24 && dd < 5500) {
            Pt away = {pos.x * 2 - tgt.x, pos.y * 2 - tgt.y};
            if (d2(pos, away) < sq(2000)) away = {pos.x - 4000, pos.y + 4000};
            fly(a, away, 250);
        } else {
            fly(a, tgt, 250);
        }
    }

    // ---- attacking jets -------------------------------------------------------------------------------------------
    size_t bombSlot = 0;
    void attackJet(sj::Value& a) {
        const bool waiting = tick < goTick;
        if (waiting) {
            const Pt h = hasRally ? rally : start;
            if (d2(pos, h) > sq(3000)) fly(a, h, 250);
            else {
                fly(a, {pos.x - vy * 20, pos.y + vx * 20}, 150);
            }
            return;
        }
        while (wpIdx < wps.size() && d2(pos, wps[wpIdx]) <= sq(3 * C)) ++wpIdx;
        if (wpIdx < wps.size()) {
            fly(a, wps[wpIdx], bombLoaded ? 180 : 250);
            const Pt q = nearestOn(kb[0], pos);
            if (d2(pos, q) <= sq(7800)) rocket(a, toward(q, pos, 850));
            return;
        }
        if (bombLoaded) {
            Pt target = corePt();
            if (!bt.empty()) {
                target = bt[static_cast<size_t>(std::max<i64>(0, kIdx)) % bt.size()];
            } else {
                i64 bv = -1;
                for (const Bld& b : kb) {
                    if (!b.alive || b.type == B_WALL) continue;
                    const Pt c = bcenter(b);
                    const i64 v = bombBuildingValue(c) * 1000 - dist(pos, c) / 10;
                    if (v > bv) {
                        bv = v;
                        target = c;
                    }
                }
            }
            const Pt next = {pos.x + vx * 3, pos.y + vy * 3};
            const i64 dd = dist(pos, target);
            const bool passing = dd < 2000 && dist(next, target) >= dd;
            const bool units = params.get_int("du", 0) > 0 && bombHits(pos) >= params.get_int("du", 0);
            if (dd < 900 || passing || units) a.set("dropBomb", sj::Value::boolean(true));
            rocket(a, rocketAim(target));
            fly(a, target, 180);
            return;
        }
        // "hunt": rocket defending vehicles first (missile trucks and tanks behind walls)
        if (params.get_int("hunt", 0) > 0) {
            const Veh* best = nullptr;
            i64 bv = LLONG_MAX;
            for (const Veh& u : veh) {
                if (!u.enemy || u.type == U_JET) continue;
                const i64 v = dist(pos, u.p()) + u.hp * 10;
                if (v < bv) {
                    bv = v;
                    best = &u;
                }
            }
            if (best) {
                const Pt lead = {best->x + best->vx * 12, best->y + best->vy * 12};
                rocketRun(a, lead, lead);
                return;
            }
        }
        // rockets: priority list, then core or nearest turret
        Pt tgt = corePt();
        const Pt coreNear = nearestOn(kb[0], pos);
        Pt aim = d2(pos, coreNear) > sq(1500) ? toward(coreNear, pos, 850) : coreNear;
        const bool coreOnly = params.get_int("core", 0) > 0;
        if (!coreOnly) {
            bool found = false;
            for (const Pt& p : tg) {
                const int cx = static_cast<int>(p.x / C), cy = static_cast<int>(p.y / C);
                if (inMap(cx, cy) && occ[idx(cx, cy)] >= 0) {
                    const Bld& b = kb[static_cast<size_t>(occ[idx(cx, cy)])];
                    tgt = bcenter(b);
                    aim = nearestOn(b, pos, 300);
                    found = true;
                    break;
                }
            }
            if (!found) {
                i64 bd = LLONG_MAX;
                for (const Bld& b : kb) {
                    if (!b.alive || b.type == B_WALL || b.type == B_CORE) continue;
                    const i64 v = dist(pos, bcenter(b)) - (b.type == B_AT || b.type == B_AUTOCANNON ? 3000 : 0);
                    if (v < bd) {
                        bd = v;
                        tgt = bcenter(b);
                        aim = nearestOn(b, pos, 300);
                    }
                }
            }
        }
        rocketRun(a, tgt, aim);
    }
    Pt rocketAim(Pt target) const {
        const int cx = static_cast<int>(std::clamp<i64>(target.x / C, 0, W - 1)), cy = static_cast<int>(std::clamp<i64>(target.y / C, 0, H - 1));
        if (occ[idx(cx, cy)] >= 0) return nearestOn(kb[static_cast<size_t>(occ[idx(cx, cy)])], pos, 300);
        return target;
    }

    // ---- defending jets: wait, then bomb the densest enemy group, then rocket runs ---------------------------------
    bool committed = false;
    void patrolAct(sj::Value& a) {
        std::vector<Pt> hm = cellList("home");
        const Pt home = hm.empty() ? corePt() : hm[0];
        const i64 near = params.get_int("near", 22) * C;
        const int minBomb = static_cast<int>(params.get_int("mb", 3));
        const i64 after = params.get_int("after", 0) * R.tick_rate;
        // candidate group: seen, else reported
        Pt group{-1, -1};
        int gn = 0;
        i64 gs = LLONG_MIN;
        for (const Veh& u : veh) {
            if (!u.enemy || u.type == U_JET || dist(u.p(), corePt()) > near) continue;
            const int n = bombHits({u.x + u.vx * 12, u.y + u.vy * 12});
            const i64 s = n * 10000 - dist(pos, u.p()) / 10;
            if (s > gs) {
                gs = s;
                gn = n;
                group = {u.x + u.vx * 12, u.y + u.vy * 12};
            }
        }
        if (group.x < 0) {
            for (const auto& e : intel) {
                if (dist(e.first, corePt()) > near) continue;
                const i64 s = e.second.second * 10000 - dist(pos, e.first) / 10 + (e.second.first - tick) * 100;
                if (s > gs) {
                    gs = s;
                    gn = e.second.second;
                    group = e.first;
                }
            }
        }
        // attack in salvos so that enemy interceptors cannot pick the bombs off one by one
        int mates = 1;
        for (const Veh& u : veh)
            if (!u.enemy && u.type == U_JET && u.bomb && d2(pos, u.p()) <= sq(7000)) ++mates;
        const bool urgent = group.x >= 0 && dist(group, corePt()) < 11 * C;
        if (group.x >= 0 && (mates >= params.get_int("salvo", 4) || urgent)) committed = true;
        const bool active = group.x >= 0 && tick >= after && (committed || !bombLoaded);
        if (bombLoaded) {
            const int here = bombHits(pos);
            const bool emergency = here >= 1 && dist(pos, corePt()) < 6 * C;
            const bool good = here >= minBomb || (here >= 1 && here >= gn && d2(pos, group) < sq(1500)) || hp <= 40;
            if ((good && here >= 1 && tick >= after) || emergency) a.set("dropBomb", sj::Value::boolean(true));
            if (active && (gn >= minBomb || dist(group, corePt()) < 12 * C)) {
                if (d2(pos, group) < sq(6000)) rocket(a, group);
                fly(a, group, 250);
                return;
            }
        } else if (active) {
            // rocket the densest group
            Pt aim = group;
            rocketRun(a, group, aim);
            return;
        }
        // loiter at home
        if (d2(pos, home) > sq(3500)) fly(a, home, 200);
        else fly(a, {pos.x - vy * 20 + (home.x - pos.x) * 2, pos.y + vx * 20 + (home.y - pos.y) * 2}, 150);
        // targets of opportunity
        for (const Veh& u : veh)
            if (u.enemy && u.type != U_JET && rocket(a, {u.x + u.vx * 10, u.y + u.vy * 10})) break;
    }

public:
    std::string priorityOf = "nearest";
};

}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    bool unit = false;
    for (int i = 1; i < argc; ++i) unit = unit || std::string(argv[i]) == "--unit";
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
                if (const sj::Value* sv = msg.find("self")) brain.priorityOf = sv->get_string("priority", "nearest");
                brain.init(msg);
            } catch (const std::exception& ex) {
                std::cerr << "init: " << ex.what() << "\n";
            }
            std::cout << "{\"t\":\"ready\"}\n" << std::flush;
        } else if (t == "obs") {
            sj::Value act = sj::Value::object();
            try {
                if (const sj::Value* obs = msg.find("obs")) act = brain.act(*obs);
            } catch (const std::exception& ex) {
                std::cerr << "obs: " << ex.what() << "\n";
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
