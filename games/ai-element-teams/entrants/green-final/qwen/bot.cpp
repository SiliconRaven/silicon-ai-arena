// Element Arena team bot. Rollout search over candidate actions, team-aware evaluation.
// @element-team-signal {"word":0,"text":"清除信号"}
// @element-team-signal {"word":0,"mask":114688,"text":"移动/意图 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":16384,"mask":114688,"text":"准备推/风压 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":32768,"mask":114688,"text":"已放落雷(落点,6tick后劈) 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":49152,"mask":114688,"text":"已接降雨(中心,4tick后落) 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":65536,"mask":114688,"text":"已放冰冻(目标格,3tick后结算) 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":81920,"mask":114688,"text":"认领宝珠/资源 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":98304,"mask":114688,"text":"撤退/危险 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
// @element-team-signal {"word":114688,"mask":114688,"text":"求援/低血 目标{p} 格({x},{y}) 可接雨{r}","fields":{"p":[0,4,"player"],"x":[4,5],"y":[9,5],"r":[17,1]}}
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

inline double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---------------------------------------------------------------- team board
// bit0-3 focus seat (15 = none), 4-8 x, 9-13 y, 14-16 kind, 17 rain ready, 18-23 write stamp.
// kind: 0 move/intent, 1 push, 2 strike cast, 3 rain cast, 4 freeze cast, 5 claim orb, 6 retreat, 7 help.
struct Sig {
    int target = 15, x = 0, y = 0, kind = 0;
    bool rain = false, fresh = false;
};

Sig decode(int w, int turn) {
    Sig s;
    if (w <= 0) return s;
    s.fresh = ((w >> 18) & 63) == (turn & 63);
    s.target = w & 15;
    s.x = (w >> 4) & 31;
    s.y = (w >> 9) & 31;
    s.kind = (w >> 14) & 7;
    s.rain = ((w >> 17) & 1) != 0;
    return s;
}

int encode(int target, int x, int y, int kind, bool rain, int turn) {
    target = clampd(target, 0, 15);
    x = std::max(0, std::min(31, x));
    y = std::max(0, std::min(31, y));
    return (target & 15) | ((x & 31) << 4) | ((y & 31) << 9) | ((kind & 7) << 14) | ((rain ? 1 : 0) << 17) |
           (((turn + 1) & 63) << 18);
}

// ---------------------------------------------------------------- scratch fields
struct Fields {
    std::vector<int> dry, hot, cen, ene;
    std::vector<int> q;
    bool dry_ok = false, hot_ok = false;
};

void bfs(const Engine& e, std::vector<int>& d, std::vector<int>& q, const std::vector<int>& src) {
    const int n = e.w * e.h;
    d.assign(static_cast<size_t>(n), 999);
    q.clear();
    for (int i : src)
        if (d[static_cast<size_t>(i)] == 999) { d[static_cast<size_t>(i)] = 0; q.push_back(i); }
    for (size_t h = 0; h < q.size(); ++h) {
        int i = q[h], x = i % e.w, y = i / e.w, nd = d[static_cast<size_t>(i)] + 1;
        for (int k = 0; k < 4; ++k) {
            int nx = x + DX[k], ny = y + DY[k];
            if (!e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (d[static_cast<size_t>(ni)] <= nd) continue;
            d[static_cast<size_t>(ni)] = nd;
            q.push_back(ni);
        }
    }
}

bool hot(const Engine& e, int x, int y) {
    if (!e.inside(x, y)) return false;
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

void make_dry(const Engine& e, Fields& F) {
    if (F.dry_ok) return;
    std::vector<int> src;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.passable(x, y) && !e.is_water(x, y)) src.push_back(e.idx(x, y));
    bfs(e, F.dry, F.q, src);
    F.dry_ok = true;
}

void make_hot(const Engine& e, Fields& F) {
    if (F.hot_ok) return;
    std::vector<int> src;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.passable(x, y) && !hot(e, x, y)) src.push_back(e.idx(x, y));
    bfs(e, F.hot, F.q, src);
    F.hot_ok = true;
}

int line_dir(const Engine& e, int x, int y, int tx, int ty, int range) {
    for (int d = 0; d < 4; ++d)
        for (int k = 1; k <= range; ++k) {
            int cx = x + DX[d] * k, cy = y + DY[d] * k;
            if (e.stops_beam(cx, cy)) break;
            if (cx == tx && cy == ty) return d;
        }
    return -1;
}

// ---------------------------------------------------------------- context
struct Ctx {
    int me = 0, myteam = 0, nseat = 0;
    int focus = -1;
    double elw[EL_COUNT] = {0.32, 0.24, 0.62, 0.28, 0.58};
    std::vector<int> pdist, edist, bdist, wdist;
    double pw = 1.0;
    bool has_pit = false, has_water = false, has_grass = false;
    std::vector<Sig> sig;
    int kill_bonus = 50;
};

// ---------------------------------------------------------------- model policy
double cell_score(const Engine& e, Fields& F, const Ctx& C, int x, int y, int seat, int tx, int ty) {
    const Player& p = e.players[static_cast<size_t>(seat)];
    const Rules& R = e.R;
    double s = -3.0 * cheb(x, y, tx, ty);
    const Cell& c = e.cell(x, y);
    if (c.t == MAGMA) s -= 85;
    else if (c.burn > 0) s -= 32;
    for (int d = 0; d < 4; ++d)
        if (e.inside(x + DX[d], y + DY[d]) && e.cell(x + DX[d], y + DY[d]).t == MAGMA) s -= 30;
    if (c.t == GRASS || c.t == WOOD)
        for (int d = 0; d < 4; ++d)
            if (hot(e, x + DX[d], y + DY[d])) s -= 13;
    bool bolt = false, push = false;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        int d = cheb(x, y, q.x, q.y);
        if (q.energy(BOLT) >= R.cost[BOLT] && d <= R.range[BOLT] + 1) bolt = true;
        if ((q.energy(WIND) >= 1 || q.energy(WATER) >= R.jet_cost) && d <= 4) push = true;
    }
    if (e.is_water(x, y) && bolt) {
        make_dry(e, F);
        int dd = F.dry[static_cast<size_t>(e.idx(x, y))];
        s -= 24 + 7.0 * std::min(dd, 7);
    }
    if (push && p.pit_safe <= 1)
        for (int d = 0; d < 4; ++d)
            if (e.inside(x + DX[d], y + DY[d]) && e.cell(x + DX[d], y + DY[d]).t == PIT) s -= 26;
    for (const Shot& sh : e.shots) {
        if (e.players[static_cast<size_t>(sh.owner)].team == p.team) continue;
        int dt = sh.t1 - e.tick;
        if (dt < 0 || dt > 4) continue;
        int r = sh.skill == SK_WATERBALL ? 1 : 0;
        if (cheb(sh.x, sh.y, x, y) <= r) s -= sh.skill == SK_STRIKE ? 30 : 18;
    }
    int L = e.layer_of(x, y);
    if (L <= e.last_ring_layer()) {
        int dt = e.ring_tick(L) - e.tick;
        if (dt <= 0) s -= 85;
        else if (dt < 50) s -= (50 - dt) * 0.8;
    }
    if (e.orb_here) s += std::max(0.0, 13.0 - 1.5 * cheb(x, y, e.orb_x(), e.orb_y()));
    return s;
}

// Which enemy this seat wants to hit.
const Player* pick_target(const Engine& e, const Ctx& C, int seat) {
    const Player& p = e.players[static_cast<size_t>(seat)];
    const Player* best = nullptr;
    double bs = -1e18;
    int want = -1;
    if (p.team == C.myteam && C.focus >= 0) want = C.focus;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        double d = cheb(p.x, p.y, q.x, q.y);
        double s = -d * 2.0 - q.hp * 0.06;
        if (q.seat == want) s += 14;
        // an instant skill resolves after movement: a target that cannot move this tick cannot dodge it
        if (q.root > 0) s += 9;
        else if (q.stun > 0) s += 7;
        else if (q.move_cd >= 2) s += 5;
        if (s > bs) { bs = s; best = &q; }
    }
    return best;
}

// A strike of mine/ours that is about to land: rain on it makes the whole puddle conduct.
const Shot* pending_strike(const Engine& e, int seat, bool own_team) {
    const Shot* best = nullptr;
    for (const Shot& s : e.shots) {
        if (s.skill != SK_STRIKE) continue;
        bool ours = e.players[static_cast<size_t>(s.owner)].team == e.players[static_cast<size_t>(seat)].team;
        if (ours != own_team) continue;
        int dt = s.t1 - e.tick;
        if (dt < 1 || dt > 5) continue;
        if (!best || s.t1 < best->t1) best = &s;
    }
    return best;
}

Value policy(const Engine& e, Fields& F, const Ctx& C, int seat, bool self, bool hold = false) {
    const Player& p = e.players[static_cast<size_t>(seat)];
    const Rules& R = e.R;
    if (!p.alive || p.stun > 0) return player::idle();
    if (p.chan_el >= 0 && p.energy(p.chan_el) < R.energy_cap && e.source_near(p.chan_el, p.x, p.y))
        return player::idle();
    const Player* tgt = pick_target(e, C, seat);
    if (!tgt) return player::idle();
    int bd = cheb(p.x, p.y, tgt->x, tgt->y);
    if (p.move_cd <= 2 && p.root <= 1) {
        bool threat = false;
        for (const Shot& sh : e.shots) {
            if (e.players[static_cast<size_t>(sh.owner)].team == p.team) continue;
            int dt = sh.t1 - e.tick;
            if (dt < 0 || dt > 4) continue;
            if (cheb(sh.x, sh.y, p.x, p.y) <= (sh.skill == SK_WATERBALL ? 1 : 0)) { threat = true; break; }
        }
        if (threat) {
            int bd2 = -1;
            double bs2 = cell_score(e, F, C, p.x, p.y, seat, tgt->x, tgt->y) + 0.5;
            for (int d = 0; d < 4; ++d) {
                int nx = p.x + DX[d], ny = p.y + DY[d];
                if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
                double v = cell_score(e, F, C, nx, ny, seat, tgt->x, tgt->y);
                if (v > bs2) { bs2 = v; bd2 = d; }
            }
            if (bd2 >= 0) return player::move(bd2);
        }
    }
    int bolt = p.energy(BOLT), fire = p.energy(FIRE), wat = p.energy(WATER), ice = p.energy(ICE),
        wind = p.energy(WIND);
    bool ready = p.cd <= 1;

    // combo continuation: our strike is in the air, add rain so it conducts
    if (ready && wat >= R.rain_cost) {
        const Shot* st = pending_strike(e, seat, true);
        if (st && st->t1 - e.tick <= R.rain_delay + 1 && cheb(p.x, p.y, st->x, st->y) <= R.rain_range) {
            bool danger = false;
            for (const Player& q : e.players) {
                if (!q.alive || q.team != p.team) continue;
                if (cheb(q.x, q.y, st->x, st->y) <= R.water_radius + 1 && q.root == 0) {
                    make_dry(e, F);
                    if (F.dry[static_cast<size_t>(e.idx(q.x, q.y))] > 1) danger = true;
                }
            }
            if (!danger) return player::rain(st->x, st->y);
        }
    }
    // combo continuation: a freeze is about to root someone, hit them for the shatter
    if (ready) {
        for (const PendingFreeze& f : e.pending_freezes) {
            if (f.due - e.tick > 2 || f.due < e.tick) continue;
            const Player* v = nullptr;
            for (const Player& q : e.players)
                if (q.alive && q.team != p.team && cheb(q.x, q.y, f.x, f.y) <= 1) v = &q;
            if (!v) continue;
            if (fire >= R.cost[FIRE] && cheb(p.x, p.y, f.x, f.y) <= R.range[FIRE])
                return player::fireball(f.x, f.y);
            if (wat >= R.cost[WATER] && cheb(p.x, p.y, f.x, f.y) <= R.range[WATER])
                return player::waterball(f.x, f.y);
        }
    }

    if (ready) {
        bool fixed = tgt->root > 0 || tgt->chan_el >= 0 || tgt->stun > 0 ||
                     (e.orb_here && tgt->x == e.orb_x() && tgt->y == e.orb_y());
        if (fire >= R.flame_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.flame_range);
            if (d >= 0) return player::flame(d);
        }
        if (bolt >= R.chain_cost && bd <= R.chain_range) return player::chain(tgt->seat);
        if (wat >= R.jet_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.jet_range);
            if (d >= 0) return player::jet(d);
        }
        if (fire >= R.cost[FIRE] && bd <= R.range[FIRE] && tgt->wet == 0 && (bd <= 3 || fixed))
            return player::fireball(tgt->x, tgt->y);
        if (bolt >= R.cost[BOLT] && bd <= R.range[BOLT] && !e.is_water(p.x, p.y) &&
            (e.is_water(tgt->x, tgt->y) || tgt->root > 0 || bd <= 2))
            return player::strike(tgt->x, tgt->y);
        if (fire >= R.flame_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.flame_range);
            if (d >= 0) return player::flame(d);
        }
        if (bolt >= R.chain_cost && bd <= R.chain_range) return player::chain(tgt->seat);
        if (wat >= R.cost[WATER] && bd <= R.range[WATER] && (tgt->burning > 0 || e.is_water(tgt->x, tgt->y)))
            return player::waterball(tgt->x, tgt->y);
        if (ice >= 2 && bd <= R.range[ICE] && (tgt->wet > 0 || e.is_water(tgt->x, tgt->y)))
            return player::freeze(tgt->x, tgt->y, 2);
        if (wind >= 3 && bd <= R.gust_radius(std::min(wind, R.gust_max)))
            return player::gust(std::min(wind, R.gust_max));
        if (wat >= R.jet_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.jet_range);
            if (d >= 0) return player::jet(d);
        }
        if (bolt >= R.cost[BOLT] && bd <= R.range[BOLT] && !e.is_water(p.x, p.y))
            return player::strike(tgt->x, tgt->y);
        if (fire >= R.cost[FIRE] && bd <= R.range[FIRE]) return player::fireball(tgt->x, tgt->y);
        if (wat >= R.cost[WATER] && bd <= R.range[WATER]) return player::waterball(tgt->x, tgt->y);
        if (ice >= 1 && bd <= R.range[ICE]) return player::freeze(tgt->x, tgt->y, 1);
        if (wind >= R.cost[WIND] && bd <= R.range[WIND] && e.passable(tgt->x, tgt->y))
            return player::tornado(tgt->x, tgt->y);
    }
    if (wind >= R.steer_cost)
        for (const Tornado& t : e.tornadoes)
            if (t.owner == seat && cheb(p.x, p.y, t.x, t.y) <= R.steer_range &&
                cheb(t.x, t.y, tgt->x, tgt->y) > 1)
                return player::steer(Engine::face_towards(t.x, t.y, tgt->x, tgt->y));

    double here = cell_score(e, F, C, p.x, p.y, seat, tgt->x, tgt->y);
    if (!hold && p.move_cd <= 2 && p.root <= 1) {
        int best = -1;
        double bs = here + 1.5;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            double s = cell_score(e, F, C, nx, ny, seat, tgt->x, tgt->y);
            if (s > bs) { bs = s; best = d; }
        }
        if (best >= 0) return player::move(best);
    }
    int want = -1;
    if (fire < R.cost[FIRE] && e.source_near(FIRE, p.x, p.y)) want = FIRE;
    else if (bolt < R.cost[BOLT] && e.source_near(BOLT, p.x, p.y)) want = BOLT;
    else if (wat < R.cost[WATER] && e.source_near(WATER, p.x, p.y)) want = WATER;
    else if (ice < 2 && e.source_near(ICE, p.x, p.y)) want = ICE;
    else if (wind < 3 && e.source_near(WIND, p.x, p.y)) want = WIND;
    if (want >= 0 && p.energy(want) < R.energy_cap && here > -25) return player::draw(want);
    (void)self;
    return player::idle();
}

// ---------------------------------------------------------------- evaluation
double evaluate(const Engine& s, const Engine& b, const Ctx& C, Fields& F) {
    const Player& m = s.players[static_cast<size_t>(C.me)];
    const Player& m0 = b.players[static_cast<size_t>(C.me)];
    double sc = 0;
    int my_alive = 0;
    std::vector<int> en_alive(static_cast<size_t>(s.R.team_count), 0);
    for (const Player& p : s.players) {
        const Player& p0 = b.players[static_cast<size_t>(p.seat)];
        if (p.team == C.myteam) {
            if (p.alive) ++my_alive;
            if (!p.alive) {
                sc -= p.seat == C.me ? 300 : 80;
                if (p0.alive) sc -= p.seat == C.me ? 120 : 45;
                continue;
            }
            double w = p.seat == C.me ? 1.0 : 0.82;
            sc += w * p.hp;
            sc -= w * (3.0 * p.stun + 2.4 * p.root + 1.1 * p.burning);
            const Cell& c = s.cell(p.x, p.y);
            if (c.t == MAGMA) sc -= w * 55;
            else if (c.burn > 0) sc -= w * 14;
            if (p.seat == C.me) {
            bool reach = false;
            for (const Player& q : s.players)
                if (q.alive && q.team != C.myteam && cheb(p.x, p.y, q.x, q.y) <= s.R.spear_range(p.charge))
                    reach = true;
            sc += (reach ? 2.6 : 0.3) * p.charge;
        }
        } else {
            if (p.alive) ++en_alive[static_cast<size_t>(p.team)];
            if (!p.alive) {
                sc += C.kill_bonus;
                if (p0.alive) sc += 14;
                continue;
            }
            sc -= 0.88 * p.hp;
            sc += 1.0 * p.burning + 2.2 * p.stun + 2.5 * p.root + 0.35 * p.wet;
        }
    }
    for (int t = 0; t < s.R.team_count; ++t)
        if (t != C.myteam && en_alive[static_cast<size_t>(t)] == 0) sc += 26;
    sc -= 1.3 * (m.team_dmg - m0.team_dmg);
    if (my_alive == 1) sc -= 30;
    if (my_alive == 0) sc -= 500;

    if (!m.alive) return sc;

    // threats around me
    bool bolt_threat = false, bolt_possible = false, push_threat = false;
    int nenemy_near = 0, nenemy = 0, best_ed = 999;
    for (const Player& p : s.players) {
        if (p.team == C.myteam || !p.alive) continue;
        ++nenemy;
        int d = cheb(m.x, m.y, p.x, p.y);
        best_ed = std::min(best_ed, d);
        if (d <= 2) ++nenemy_near;
        if (d <= s.R.range[BOLT] + 2) {
            if (p.energy(BOLT) >= s.R.cost[BOLT]) bolt_threat = true;
            else if (p.find_slot(BOLT) >= 0) bolt_possible = true;
        }
        if (p.charging && p.charge >= 2) bolt_threat = true;
        if ((p.energy(WIND) >= 1 || p.energy(WATER) >= s.R.jet_cost) && d <= 4) push_threat = true;
    }

    make_hot(s, F);
    const Cell& c = s.cell(m.x, m.y);
    int hd = F.hot[static_cast<size_t>(s.idx(m.x, m.y))];
    if (c.t == MAGMA) sc -= 70;
    else if (c.burn > 0) sc -= 2.5 * std::min(c.burn, 25);
    int magma_adj = 0;
    for (int d = 0; d < 4; ++d)
        if (s.inside(m.x + DX[d], m.y + DY[d]) && s.cell(m.x + DX[d], m.y + DY[d]).t == MAGMA) ++magma_adj;
    sc -= 30.0 * magma_adj;
    if (hd > 0 && hd < 900) sc -= 7.0 * std::min(hd, 8);
    if (m.burning > 0) {
        int dw = 99;
        for (int y = 0; y < s.h; ++y)
            for (int x = 0; x < s.w; ++x)
                if (s.is_water(x, y)) dw = std::min(dw, cheb(m.x, m.y, x, y));
        sc -= dw < 99 ? 2.0 * std::min(dw, 12) : 20;
    }
    if (s.is_water(m.x, m.y) && (bolt_threat || bolt_possible)) {
        make_dry(s, F);
        int dd = std::min(F.dry[static_cast<size_t>(s.idx(m.x, m.y))], 8);
        sc -= bolt_threat ? 25 + 8.0 * dd : 9 + 4.0 * dd;
    }
    if (m.pit_safe <= 1 && push_threat)
        for (int d = 0; d < 4; ++d)
            if (s.inside(m.x + DX[d], m.y + DY[d]) && s.cell(m.x + DX[d], m.y + DY[d]).t == PIT) sc -= 20;
    int L = s.layer_of(m.x, m.y);
    if (L <= s.last_ring_layer()) {
        int dt = s.ring_tick(L) - s.tick;
        if (dt <= 0) sc -= 220;
        else {
            double urg = clampd(1.0 - dt / 130.0, 0, 1);
            sc -= urg * 7.0 * cheb(m.x, m.y, s.orb_x(), s.orb_y());
            if (dt < 40) sc -= (40 - dt) * 1.2;
        }
    }
    int dorb = cheb(m.x, m.y, s.orb_x(), s.orb_y());
    if (s.orb_here) {
        int occ = s.player_at(s.orb_x(), s.orb_y());
        sc += std::max(0.0, 17.0 - 1.5 * dorb);
        if (occ >= 0 && dorb <= 1) sc -= 16;
    }
    else if (s.orb_next > 0 && s.orb_next - s.tick <= 40) sc += std::max(0.0, 12.0 - 0.9 * dorb);
    double pull = 0.26 + 0.8 * clampd((s.tick - 100) / 500.0, 0, 1);
    sc -= pull * dorb;
    int pd = C.pdist[static_cast<size_t>(s.idx(m.x, m.y))];
    if (pd < 900) sc -= C.pw * pd;
    if (m.energy(BOLT) < 10) {
        int bd = C.bdist[static_cast<size_t>(s.idx(m.x, m.y))];
        // without a bolt slot we have no instant chain and no spear, i.e. no reliable damage at all
        double pull = m.find_slot(BOLT) < 0 ? 2.0 : 0.75;
        if (bd < 900) sc -= pull * bd;
        if (s.source_near(BOLT, m.x, m.y)) sc += m.find_slot(BOLT) < 0 ? 11 : 7;
    }
    if (m.energy(WIND) < 6 && !s.has_tornado(C.me)) {
        int wd = C.wdist[static_cast<size_t>(s.idx(m.x, m.y))];
        if (wd < 900) sc -= 0.70 * wd;
        if (s.source_near(WIND, m.x, m.y)) sc += 5;
    }

    for (const Shot& sh : s.shots) {
        if (s.players[static_cast<size_t>(sh.owner)].team == C.myteam) continue;
        if (sh.skill == SK_STRIKE) {
            if (sh.x == m.x && sh.y == m.y) sc -= 26;
            else if (s.is_water(sh.x, sh.y) && s.is_water(m.x, m.y)) {
                auto comp = s.water_component(sh.x, sh.y);
                for (int i : comp)
                    if (i == s.idx(m.x, m.y)) { sc -= 32; break; }
            }
        } else if (sh.skill != SK_SPEAR) {
            if (cheb(sh.x, sh.y, m.x, m.y) <= (sh.skill == SK_FIREBALL ? 0 : 1)) sc -= 9;
        } else {
            int n = sh.len();
            for (int k = sh.pos + 1; k <= n; ++k) {
                auto pr = sh.at(k);
                if (pr.first == m.x && pr.second == m.y) { sc -= 0.7 * sh.dmg; break; }
            }
        }
    }
    for (const Tornado& t : s.tornadoes) {
        bool mine = s.players[static_cast<size_t>(t.owner)].team == C.myteam;
        double dmg = t.kind == TK_FIRE ? 6 : t.kind == TK_STORM ? 8 : 3;
        int d = cheb(t.x, t.y, m.x, m.y);
        if (mine) {
            double v = 6 + 0.18 * std::max(0, t.end - s.tick) + (t.kind != TK_PLAIN ? 6 : 0);
            for (const Player& p : s.players)
                if (p.alive && p.team != C.myteam && cheb(t.x, t.y, p.x, p.y) <= 2) v += 2.6 * dmg;
            if (d <= 1) v -= 13 + 2.0 * dmg;
            else if (d <= 2) v -= 5;
            sc += v;
        } else if (d <= 2) sc -= 5 + 1.0 * dmg;
    }
    sc -= 5.0 * nenemy_near;
    if (nenemy > 0) {
        bool armed = m.energy(FIRE) >= s.R.flame_cost || m.energy(BOLT) >= s.R.cost[BOLT] ||
                     m.energy(WATER) >= s.R.jet_cost || m.energy(ICE) >= 1 || m.energy(WIND) >= 1;
        int ed = C.edist[static_cast<size_t>(s.idx(m.x, m.y))];
        if (ed > 900) ed = best_ed;
        if (armed) sc -= (nenemy_near >= 2 ? 1.2 : 3.2) * std::max(0, ed - 3);
        else sc -= 0.8 * std::max(0, best_ed - 6);
    }
    for (int i = 0; i < m.nslots; ++i) {
        int en = m.slot_en[i];
        sc += C.elw[m.slot_el[i]] * (std::min(en, 8) + 0.3 * std::max(0, en - 8));
    }
    return sc;
}

// ---------------------------------------------------------------- candidates
void gen_candidates(const Engine& e, const Ctx& C, std::vector<Value>& out) {
    const Player& m = e.players[static_cast<size_t>(C.me)];
    const Rules& R = e.R;
    std::vector<const Player*> en;
    for (const Player& p : e.players)
        if (p.alive && p.team != m.team) en.push_back(&p);
    std::sort(en.begin(), en.end(), [&](const Player* a, const Player* b) {
        double sa = cheb(m.x, m.y, a->x, a->y) * 2.0 + a->hp * 0.06 - (a->seat == C.focus ? 14 : 0);
        double sb = cheb(m.x, m.y, b->x, b->y) * 2.0 + b->hp * 0.06 - (b->seat == C.focus ? 14 : 0);
        return sa < sb;
    });

    std::vector<std::pair<int, int>> tc;
    auto addt = [&](int x, int y) {
        if (!e.inside(x, y)) return;
        for (auto& q : tc)
            if (q.first == x && q.second == y) return;
        tc.push_back({x, y});
    };
    for (const Player* p : en) {
        addt(p->x, p->y);
        for (int d = 0; d < 4; ++d) {
            int nx = p->x + DX[d], ny = p->y + DY[d];
            if (e.passable(nx, ny)) addt(nx, ny);
        }
    }
    // combo cells: strikes in the air and freezes about to root
    for (const Shot& s : e.shots)
        if (s.skill == SK_STRIKE && s.t1 - e.tick <= 6) addt(s.x, s.y);
    for (const PendingFreeze& f : e.pending_freezes)
        if (f.due - e.tick <= 4) addt(f.x, f.y);
    if (e.orb_here) addt(e.orb_x(), e.orb_y());
    std::vector<std::pair<int, int>> towers;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            const Cell& c = e.cell(x, y);
            if (c.t == TOWER && c.hp > 0 && cheb(m.x, m.y, x, y) <= R.range[FIRE]) towers.push_back({x, y});
        }

    int fire = m.energy(FIRE), wat = m.energy(WATER), bolt = m.energy(BOLT), ice = m.energy(ICE),
        wind = m.energy(WIND);
    bool ready = m.cd <= 1;

    if (ready) {
        if (fire >= R.cost[FIRE]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[FIRE]) continue;
                out.push_back(player::fireball(t.first, t.second));
                if (++n >= 9) break;
            }
            for (auto& t : towers) out.push_back(player::fireball(t.first, t.second));
        }
        if (fire >= R.flame_cost) {
            int face = en.empty() ? -1 : Engine::face_towards(m.x, m.y, en[0]->x, en[0]->y);
            for (int d = 0; d < 4; ++d) {
                out.push_back(player::flame(d));
                if (m.move_cd <= 2 && m.root <= 1) {
                    out.push_back(player::flame(d, d));
                    if (d == face)
                        for (int md = 0; md < 4; ++md)
                            if (md != d) out.push_back(player::flame(d, md));
                }
            }
        }
        if (bolt >= R.cost[BOLT]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[BOLT]) continue;
                out.push_back(player::strike(t.first, t.second));
                if (++n >= 9) break;
            }
            for (const Player* p : en) {
                if (!e.is_water(p->x, p->y)) continue;
                auto comp = e.water_component(p->x, p->y);
                int n2 = 0;
                for (int i : comp) {
                    int x = i % e.w, y = i / e.w;
                    if (cheb(m.x, m.y, x, y) > R.range[BOLT]) continue;
                    out.push_back(player::strike(x, y));
                    if (++n2 >= 2) break;
                }
            }
            for (auto& t : towers) out.push_back(player::strike(t.first, t.second));
        }
        if (bolt >= R.chain_cost)
            for (const Player* p : en)
                if (cheb(m.x, m.y, p->x, p->y) <= R.chain_range) out.push_back(player::chain(p->seat));
        if (m.charging && m.charge >= R.spear_min) {
            int rng = R.spear_range(m.charge), n = 0;
            for (auto& t : tc) {
                if (t.first == m.x && t.second == m.y) continue;
                if (cheb(m.x, m.y, t.first, t.second) > rng) continue;
                out.push_back(player::spear(t.first, t.second));
                if (++n >= 6) break;
            }
        }
        if (wat >= R.cost[WATER]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[WATER]) continue;
                out.push_back(player::waterball(t.first, t.second));
                if (++n >= 7) break;
            }
            if (m.burning > 0) out.push_back(player::waterball(m.x, m.y));
            for (auto& t : towers) out.push_back(player::waterball(t.first, t.second));
        }
        if (wat >= R.jet_cost)
            for (int d = 0; d < 4; ++d) out.push_back(player::jet(d));
        if (wat >= R.rain_cost) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.rain_range) continue;
                out.push_back(player::rain(t.first, t.second));
                if (++n >= 7) break;
            }
            if (m.burning > 0) out.push_back(player::rain(m.x, m.y));
        }
        if (ice >= 1) {
            int n = 0;
            for (auto& t : tc) {
                int d = cheb(m.x, m.y, t.first, t.second);
                if (d > R.range[ICE]) continue;
                bool wet = e.is_water(t.first, t.second);
                for (const Player* p : en)
                    if (cheb(p->x, p->y, t.first, t.second) <= 1 && (p->wet > 0 || d <= 3)) wet = true;
                if (!wet && d > 3) continue;
                if (ice >= 2) out.push_back(player::freeze(t.first, t.second, 2));
                else out.push_back(player::freeze(t.first, t.second, 1));
                if (ice >= 4 && e.is_water(t.first, t.second)) out.push_back(player::freeze(t.first, t.second, 4));
                if (++n >= 5) break;
            }
        }
        if (ice >= R.cost[ICE])
            for (int d = 0; d < 4; ++d)
                if (!e.shield_cells(m.x, m.y, d).empty()) out.push_back(player::shield(d));
        if (wind >= 1)
            for (int p = 1; p <= std::min(R.gust_max, wind); ++p) out.push_back(player::gust(p));
        if (wind >= R.cost[WIND]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[WIND]) continue;
                if (!e.passable(t.first, t.second)) continue;
                out.push_back(player::tornado(t.first, t.second));
                if (++n >= 5) break;
            }
        }
        if (wind >= R.steer_cost) {
            bool mine = false;
            for (const Tornado& t : e.tornadoes)
                if (t.owner == C.me && cheb(m.x, m.y, t.x, t.y) <= R.steer_range) mine = true;
            if (mine)
                for (int d = 0; d < 4; ++d) out.push_back(player::steer(d));
        }
    }
    if (bolt >= 1 && (!m.charging || m.charge < R.spear_max)) {
        int near = 999;
        for (const Player* p : en) near = std::min(near, cheb(m.x, m.y, p->x, p->y));
        if (near <= R.spear_range(std::max(2, m.charge)) + 2) out.push_back(player::charge());
    }
    for (int el = 0; el < EL_COUNT; ++el)
        if (m.energy(el) < R.energy_cap && e.source_near(el, m.x, m.y)) out.push_back(player::draw(el));
    if (m.move_cd <= 2 && m.root <= 1)
        for (int d = 0; d < 4; ++d) out.push_back(player::move(d));
    out.push_back(player::idle());
}

double rollout(const Engine& base, const Ctx& C, const Value& myact, int depth, bool hold = false) {
    Engine s = base;
    Fields F;
    const int n = static_cast<int>(s.players.size());
    std::vector<Value> acts(static_cast<size_t>(n));
    for (int d = 0; d < depth && !s.finished; ++d) {
        F.dry_ok = F.hot_ok = false;
        for (int i = 0; i < n; ++i)
            acts[static_cast<size_t>(i)] =
                (i == C.me && d == 0) ? myact : policy(s, F, C, i, i == C.me, hold && i != C.me);
        s.turn(acts);
    }
    F.dry_ok = F.hot_ok = false;
    return evaluate(s, base, C, F);
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& m = g.self();
    if (!m.alive) return player::idle();

    Ctx C;
    C.me = g.me;
    C.myteam = m.team;
    C.nseat = static_cast<int>(e.players.size());
    C.sig.resize(static_cast<size_t>(g.rules.team_size));
    for (int s = 0; s < g.rules.team_size; ++s) C.sig[static_cast<size_t>(s)] = decode(g.board.get(s), g.turn);

    for (const Cell& c : e.cells) {
        if (c.t == PIT) C.has_pit = true;
        if (c.t == LAKE) C.has_water = true;
        if (c.t == GRASS) C.has_grass = true;
    }
    C.elw[BOLT] = C.has_water ? 0.68 : 0.58;
    C.elw[WIND] = C.has_pit ? 0.66 : 0.56;
    C.elw[FIRE] = C.has_grass ? 0.34 : 0.30;
    C.elw[ICE] = C.has_water ? 0.31 : 0.25;
    C.kill_bonus = g.rules.team_count == 2 ? 62 : 50;

    // focus target: agree with the team when possible, otherwise the weakest reachable enemy
    C.focus = -1;
    {
        int vote[16] = {};
        for (int s = 0; s < g.rules.team_size; ++s) {
            if (s == g.board.my_slot()) continue;
            const Sig& sg = C.sig[static_cast<size_t>(s)];
            if (!sg.fresh || sg.target >= C.nseat) continue;
            const Player& q = e.players[static_cast<size_t>(sg.target)];
            if (q.alive && q.team != m.team) vote[sg.target] += 2;
        }
        double bs = -1e18;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == m.team) continue;
            double d = cheb(m.x, m.y, q.x, q.y);
            double sc = -2.0 * d - 0.07 * q.hp + vote[q.seat] * 6.0;
            if (q.root > 0) sc += 5;
            if (sc > bs) { bs = sc; C.focus = q.seat; }
        }
    }

    Fields F0;
    C.pdist.assign(static_cast<size_t>(e.w * e.h), 999);
    {
        std::vector<int> src;
        if (e.passable(e.orb_x(), e.orb_y())) src.push_back(e.idx(e.orb_x(), e.orb_y()));
        bfs(e, C.pdist, F0.q, src);
    }
    C.edist.assign(static_cast<size_t>(e.w * e.h), 999);
    {
        std::vector<int> src;
        for (const Player& p : e.players)
            if (p.alive && p.team != m.team && e.passable(p.x, p.y)) src.push_back(e.idx(p.x, p.y));
        bfs(e, C.edist, F0.q, src);
    }
    C.bdist.assign(static_cast<size_t>(e.w * e.h), 999);
    C.wdist.assign(static_cast<size_t>(e.w * e.h), 999);
    {
        std::vector<int> bs, ws;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y)) continue;
                if (e.source_near(BOLT, x, y)) bs.push_back(e.idx(x, y));
                if (e.source_near(WIND, x, y)) ws.push_back(e.idx(x, y));
            }
        bfs(e, C.bdist, F0.q, bs);
        bfs(e, C.wdist, F0.q, ws);
    }
    {
        int L = e.layer_of(m.x, m.y);
        int dt = L <= e.last_ring_layer() ? e.ring_tick(L) - e.tick : 10000;
        double urg = clampd(1.0 - dt / 200.0, 0, 1);
        C.pw = 1.2 + 4.0 * urg + (e.orb_here ? 1.4 : 0);
    }

    std::vector<Value> cands;
    gen_candidates(e, C, cands);
    // Bound the worst case: a timeout ends our seat for the rest of the match. Stride-sample the
    // skill groups but always keep the tail (moves, draws, idle), which is what we fall back to.
    if (cands.size() > 64) {
        const int tail = 10;
        int head = static_cast<int>(cands.size()) - tail;
        std::vector<Value> keep;
        keep.reserve(64);
        int want = 64 - tail;
        for (int k = 0; k < want; ++k)
            keep.push_back(cands[static_cast<size_t>(static_cast<long long>(k) * head / want)]);
        for (int k = head; k < static_cast<int>(cands.size()); ++k) keep.push_back(cands[static_cast<size_t>(k)]);
        cands.swap(keep);
    }

    const int D1 = 4, D2 = 7, TOP = 6;
    std::vector<std::pair<double, int>> scored;
    scored.reserve(cands.size());
    for (size_t i = 0; i < cands.size(); ++i)
        scored.push_back({0.4 * rollout(e, C, cands[i], D1, false) +
                          0.6 * rollout(e, C, cands[i], D1, true), static_cast<int>(i)});
    std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    double best = -1e18;
    Value bestact = player::idle();
    int top = std::min(TOP, static_cast<int>(scored.size()));
    for (int k = 0; k < top; ++k) {
        int i = scored[static_cast<size_t>(k)].second;
        // an attack that only connects if the target stands still is worth half as much as one
        // that connects either way; average the two worlds instead of trusting one of them
        double v = 0.4 * rollout(e, C, cands[static_cast<size_t>(i)], D2, false) +
                   0.6 * rollout(e, C, cands[static_cast<size_t>(i)], D2, true);
        if (v > best) { best = v; bestact = cands[static_cast<size_t>(i)]; }
    }
    if (scored.empty()) return player::idle();
    if (best < -1e17) { bestact = cands[static_cast<size_t>(scored[0].second)]; best = scored[0].first; }

    // standing in fire: walk out along the shortest path, no vote
    make_hot(e, F0);
    if (hot(e, m.x, m.y) && m.move_cd <= 2 && m.root <= 1 && m.stun == 0 &&
        F0.hot[static_cast<size_t>(e.idx(m.x, m.y))] > 0) {
        int bv = F0.hot[static_cast<size_t>(e.idx(m.x, m.y))], bd = -1;
        for (int d = 0; d < 4; ++d) {
            int nx = m.x + DX[d], ny = m.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            int v = F0.hot[static_cast<size_t>(e.idx(nx, ny))];
            if (v < bv) { bv = v; bd = d; }
        }
        if (bd >= 0) bestact = player::move(bd);
    }
    // the ring is lethal: migrate inward when it is close
    int L = e.layer_of(m.x, m.y);
    int burnt = e.tick >= e.R.ring_start ? (e.tick - e.R.ring_start) / e.R.ring_every + 1 : 0;
    bool ring_push = e.tick >= 50 && L < burnt + 2 && L <= e.last_ring_layer();
    if ((ring_push || (L <= e.last_ring_layer() && e.ring_tick(L) - e.tick <= 130)) && m.move_cd <= 2 &&
        m.root <= 1 && m.stun == 0) {
        auto cost = [&](int x, int y) {
            return C.pdist[static_cast<size_t>(e.idx(x, y))] + (hot(e, x, y) ? 60.0 : 0.0);
        };
        double bv = cost(m.x, m.y);
        int bd = -1;
        for (int d = 0; d < 4; ++d) {
            int nx = m.x + DX[d], ny = m.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            double v = cost(nx, ny);
            if (v < bv) { bv = v; bd = d; }
        }
        if (bd >= 0) bestact = player::move(bd);
    }

    // ---- write the team signal
    {
        int kind = 0, sx = m.x, sy = m.y;
        const Value* cv = bestact.find("cast");
        std::string sk = cv && cv->is_string() ? cv->str_val : "";
        if (sk == "strike") { kind = 2; sx = bestact.get_int("x", m.x); sy = bestact.get_int("y", m.y); }
        else if (sk == "rain") { kind = 3; sx = bestact.get_int("x", m.x); sy = bestact.get_int("y", m.y); }
        else if (sk == "freeze") { kind = 4; sx = bestact.get_int("x", m.x); sy = bestact.get_int("y", m.y); }
        else if (sk == "gust" || sk == "tornado" || sk == "waterball" || sk == "jet") { kind = 1; sx = m.x; sy = m.y; }
        else if (m.hp <= 40) { kind = 7; }
        else if (e.orb_here && cheb(m.x, m.y, e.orb_x(), e.orb_y()) <= 6) { kind = 5; sx = e.orb_x(); sy = e.orb_y(); }
        const Value* mv = bestact.find("move");
        if (kind == 0 && mv && mv->is_string()) {
            int d = dir_from(mv->str_val);
            if (d >= 0) { sx = m.x + DX[d]; sy = m.y + DY[d]; }
        }
        bool rainready = m.energy(WATER) >= e.R.rain_cost && m.cd <= 1;
        g.board.set(encode(C.focus, sx, sy, kind, rainready, g.turn));
    }
    return bestact;
}
