// Element Arena bot: rollout search over candidate actions with a terrain-aware evaluation.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

using Clock = std::chrono::steady_clock;

inline double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---------------------------------------------------------------- helpers

bool hot(const Engine& e, int x, int y) {
    if (!e.inside(x, y)) return false;
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

// BFS over connected water, capped. Returns cells of the region containing (x,y).
void water_region(const Engine& e, int x, int y, std::vector<int>& out, int cap = 200) {
    out.clear();
    if (!e.is_water(x, y)) return;
    std::vector<char> seen(static_cast<size_t>(e.w * e.h), 0);
    out.push_back(e.idx(x, y));
    seen[static_cast<size_t>(e.idx(x, y))] = 1;
    for (size_t h = 0; h < out.size() && (int)out.size() < cap; ++h) {
        int i = out[h], cx = i % e.w, cy = i / e.w;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!e.is_water(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (seen[static_cast<size_t>(ni)]) continue;
            seen[static_cast<size_t>(ni)] = 1;
            out.push_back(ni);
        }
    }
}

bool same_region(const Engine& e, int ax, int ay, int bx, int by) {
    if (!e.is_water(ax, ay) || !e.is_water(bx, by)) return false;
    std::vector<int> reg;
    water_region(e, ax, ay, reg, 441);
    int bi = e.idx(bx, by);
    for (int i : reg)
        if (i == bi) return true;
    return false;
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

// Ticks until each cell catches fire from the current burning front (multiples of spread_after; 999 = never).
void fire_eta(const Engine& e, std::vector<int>& eta) {
    const int n = e.w * e.h;
    eta.assign(static_cast<size_t>(n), 999);
    std::vector<int> buck[16];
    for (int i = 0; i < n; ++i) {
        const Cell& c = e.cells[static_cast<size_t>(i)];
        if (c.t == MAGMA) { eta[static_cast<size_t>(i)] = 0; buck[0].push_back(i); }
        else if (c.burn > 0) {
            int t = c.age >= e.R.spread_after ? 0 : 6;
            eta[static_cast<size_t>(i)] = t;
            buck[t / 6].push_back(i);
        }
    }
    for (int b = 0; b < 16; ++b) {
        for (size_t h = 0; h < buck[b].size(); ++h) {
            int i = buck[b][h];
            if (eta[static_cast<size_t>(i)] != b * 6) continue;
            int x = i % e.w, y = i / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.inside(nx, ny)) continue;
                const Cell& nc = e.cell(nx, ny);
                if ((nc.t != GRASS && nc.t != WOOD) || nc.burn > 0 || nc.puddle > 0 || nc.ice > 0 || nc.wall > 0)
                    continue;
                int ni = e.idx(nx, ny), ne = b * 6 + 6;
                if (ne < eta[static_cast<size_t>(ni)] && ne / 6 < 16) {
                    eta[static_cast<size_t>(ni)] = ne;
                    buck[ne / 6].push_back(ni);
                }
            }
        }
    }
}

// Steps from (x,y) to the nearest ground that is not burning and not about to catch, in this state.
int escape_dist(const Engine& e, const std::vector<int>& eta, int x, int y) {
    (void)eta;
    std::vector<int> dist(static_cast<size_t>(e.w * e.h), -1);
    std::vector<int> q;
    int start = e.idx(x, y);
    dist[static_cast<size_t>(start)] = 0;
    q.push_back(start);
    for (size_t h = 0; h < q.size() && h < 500; ++h) {
        int i = q[h], cx = i % e.w, cy = i / e.w;
        if (e.passable(cx, cy) && !hot(e, cx, cy))
            return dist[static_cast<size_t>(i)];
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (dist[static_cast<size_t>(ni)] >= 0) continue;
            dist[static_cast<size_t>(ni)] = dist[static_cast<size_t>(i)] + 1;
            q.push_back(ni);
        }
    }
    return 999;
}

// Steps to the nearest walkable dry cell. A strike electrifies the whole connected water region, so
// moving around inside it is useless -- only getting out counts.
int dry_dist(const Engine& e, int x, int y) {
    if (!e.is_water(x, y)) return 0;
    std::vector<int> dist(static_cast<size_t>(e.w * e.h), -1);
    std::vector<int> q;
    int st = e.idx(x, y);
    dist[static_cast<size_t>(st)] = 0;
    q.push_back(st);
    for (size_t h = 0; h < q.size() && h < 600; ++h) {
        int i = q[h], cx = i % e.w, cy = i / e.w;
        if (e.passable(cx, cy) && !e.is_water(cx, cy)) return dist[static_cast<size_t>(i)];
        for (int d = 0; d < 4; ++d) {
            int nx = cx + DX[d], ny = cy + DY[d];
            if (!e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (dist[static_cast<size_t>(ni)] >= 0) continue;
            dist[static_cast<size_t>(ni)] = dist[static_cast<size_t>(i)] + 1;
            q.push_back(ni);
        }
    }
    return 999;
}

// ---------------------------------------------------------------- opponent model

double cell_score(const Engine& e, int x, int y, int seat, int tx, int ty, bool evade) {
    const Player& p = e.players[static_cast<size_t>(seat)];
    const Rules& R = e.R;
    double s = -3.0 * cheb(x, y, tx, ty);
    const Cell& c = e.cell(x, y);
    if (c.t == MAGMA) s -= 80;
    else if (c.burn > 0) s -= 30;
    for (int d = 0; d < 4; ++d)
        if (e.inside(x + DX[d], y + DY[d]) && e.cell(x + DX[d], y + DY[d]).t == MAGMA) s -= 32;
    if (c.t == GRASS || c.t == WOOD)
        for (int d = 0; d < 4; ++d)
            if (hot(e, x + DX[d], y + DY[d])) s -= 12;
    bool bolt = false, push = false;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        int d = cheb(x, y, q.x, q.y);
        if (q.energy(BOLT) >= R.cost[BOLT] && d <= R.range[BOLT] + 1) bolt = true;
        if ((q.energy(WIND) >= 1 || q.energy(WATER) >= R.jet_cost) && d <= 4) push = true;
    }
    if (e.is_water(x, y) && bolt) s -= 36 + 13.0 * std::min(dry_dist(e, x, y), 8);
    if (push && p.pit_safe <= 1)
        for (int d = 0; d < 4; ++d)
            if (e.inside(x + DX[d], y + DY[d]) && e.cell(x + DX[d], y + DY[d]).t == PIT) s -= 25;
    for (const Shot& sh : evade ? e.shots : std::vector<Shot>{}) {
        if (e.players[static_cast<size_t>(sh.owner)].team == p.team) continue;
        int dt = sh.t1 - e.tick;
        if (dt < 0 || dt > 5) continue;
        int r = sh.skill == SK_FIREBALL ? 0 : sh.skill == SK_STRIKE ? 0 : 1;
        if (cheb(sh.x, sh.y, x, y) <= r) s -= sh.skill == SK_STRIKE ? 30 : 20;
    }
    int L = e.layer_of(x, y);
    if (L <= e.last_ring_layer()) {
        int dt = e.ring_tick(L) - e.tick;
        if (dt <= 0) s -= 80;
        else if (dt < 50) s -= (50 - dt) * 0.8;
    }
    if (e.orb_here) s += std::max(0.0, 14.0 - 1.5 * cheb(x, y, e.orb_x(), e.orb_y()));
    for (const Player& q : evade ? e.players : std::vector<Player>{}) {
        if (!q.alive || q.team == p.team || q.cd > 1) continue;
        int d = cheb(x, y, q.x, q.y);
        if (q.energy(FIRE) >= 1 && d <= R.flame_range && line_dir(e, q.x, q.y, x, y, R.flame_range) >= 0) s -= 13;
        if (q.energy(WATER) >= R.jet_cost && d <= R.jet_range && line_dir(e, q.x, q.y, x, y, R.jet_range) >= 0)
            s -= 11;
    }
    return s;
}

Value opp_act(const Engine& e, int seat, bool evade) {
    const Player& p = e.players[static_cast<size_t>(seat)];
    if (!p.alive || p.stun > 1) return player::idle();
    if (p.chan_el >= 0 && p.energy(p.chan_el) < e.R.energy_cap && e.source_near(p.chan_el, p.x, p.y))
        return player::idle();
    const Player* tgt = nullptr;
    int bd = 999;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == p.team) continue;
        int d = cheb(p.x, p.y, q.x, q.y);
        if (d < bd) { bd = d; tgt = &q; }
    }
    if (!tgt) return player::idle();
    const Rules& R = e.R;
    int bolt = p.energy(BOLT), fire = p.energy(FIRE), wat = p.energy(WATER), ice = p.energy(ICE),
        wind = p.energy(WIND);
    if (p.cd <= 1 && !evade) {
        if (bolt >= R.cost[BOLT] && bd <= R.range[BOLT] && !e.is_water(p.x, p.y))
            return player::strike(tgt->x, tgt->y);
        if (fire >= R.cost[FIRE] && bd <= R.range[FIRE]) return player::fireball(tgt->x, tgt->y);
        if (fire >= R.flame_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.flame_range);
            if (d >= 0) return player::flame(d);
        }
        if (wat >= R.cost[WATER] && bd <= R.range[WATER]) return player::waterball(tgt->x, tgt->y);
    }
    if (p.cd <= 1) {
        if (bolt >= R.chain_cost && bd <= R.chain_range) return player::chain(tgt->seat);
        if (ice >= 2 && bd <= R.range[ICE] && (tgt->wet > 0 || e.is_water(tgt->x, tgt->y)))
            return player::freeze(tgt->x, tgt->y, 2);
        if (wind >= 3 && bd <= R.gust_radius(std::min(wind, R.gust_max)))
            return player::gust(std::min(wind, R.gust_max));
        if (wat >= R.jet_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.jet_range);
            if (d >= 0) return player::jet(d);
        }
        if (fire >= R.flame_cost) {
            int d = line_dir(e, p.x, p.y, tgt->x, tgt->y, R.flame_range);
            if (d >= 0) return player::flame(d);
        }
        if (bolt >= R.cost[BOLT] && bd <= R.range[BOLT] && (e.is_water(tgt->x, tgt->y) || tgt->root > 1))
            return player::strike(tgt->x, tgt->y);
        if (ice >= 1 && bd <= R.range[ICE]) return player::freeze(tgt->x, tgt->y, 1);
        if (fire >= R.cost[FIRE] && bd <= 3) return player::fireball(tgt->x, tgt->y);
        if (wat >= R.cost[WATER] && bd <= R.range[WATER]) return player::waterball(tgt->x, tgt->y);
        if (bolt >= R.cost[BOLT] && bd <= R.range[BOLT] && !e.is_water(p.x, p.y))
            return player::strike(tgt->x, tgt->y);
        if (fire >= R.cost[FIRE] && bd <= R.range[FIRE]) return player::fireball(tgt->x, tgt->y);
        if (wind >= R.cost[WIND] && bd <= R.range[WIND] && e.passable(tgt->x, tgt->y))
            return player::tornado(tgt->x, tgt->y);
    }
    if (p.cd > 1 && wind >= R.steer_cost) {
        for (const Tornado& t : e.tornadoes)
            if (t.owner == seat && cheb(t.x, t.y, tgt->x, tgt->y) > 1)
                return player::steer(Engine::face_towards(t.x, t.y, tgt->x, tgt->y));
    }
    double here = cell_score(e, p.x, p.y, seat, tgt->x, tgt->y, evade);
    if (p.move_cd <= 1 && p.root <= 1) {
        int best = -1;
        double bs = here + 1.5;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            double s = cell_score(e, nx, ny, seat, tgt->x, tgt->y, evade);
            if (s > bs) { bs = s; best = d; }
        }
        if (best >= 0) return player::move(best);
    }
    int want = -1;
    if (fire < R.cost[FIRE] && e.source_near(FIRE, p.x, p.y)) want = FIRE;
    else if (bolt < R.chain_cost && e.source_near(BOLT, p.x, p.y)) want = BOLT;
    else if (wat < R.cost[WATER] && e.source_near(WATER, p.x, p.y)) want = WATER;
    else if (ice < 2 && e.source_near(ICE, p.x, p.y)) want = ICE;
    else if (wind < 3 && e.source_near(WIND, p.x, p.y)) want = WIND;
    if (want >= 0 && p.energy(want) < R.energy_cap && here > -20) return player::draw(want);
    return player::idle();
}

// ---------------------------------------------------------------- evaluation

struct EvalCtx {
    int me = 0, myteam = 0;
    double elw[EL_COUNT] = {0.52, 0.40, 0.82, 0.46, 0.56};
    const std::vector<int>* pdist = nullptr;
    double pw = 0.5;
    const std::vector<int>* edist = nullptr;
    bool duel = false;
};

double evaluate(const Engine& s, const Engine& b, const EvalCtx& C) {
    const int me = C.me;
    const Player& m = s.players[static_cast<size_t>(me)];
    const Player& m0 = b.players[static_cast<size_t>(me)];
    double sc = 0;
    if (!m.alive) sc -= 2600;
    sc += 1.0 * m.hp;
    sc += (C.duel ? 50.0 : 34.0) * (m.kills - m0.kills);

    bool bolt_threat = false, bolt_possible = false, push_threat = false, ice_threat = false;
    int nenemy_near = 0, nenemy = 0;
    for (const Player& p : s.players) {
        if (p.team == C.myteam || !p.alive) continue;
        ++nenemy;
        int d = cheb(m.x, m.y, p.x, p.y);
        if (d <= 2) ++nenemy_near;
        if (d <= s.R.range[BOLT] + 2) {
            if (p.energy(BOLT) >= s.R.cost[BOLT]) bolt_threat = true;
            else if (p.find_slot(BOLT) >= 0) bolt_possible = true;
        }
        if (p.charging && p.charge >= 2) bolt_threat = true;
        if ((p.energy(WIND) >= 1 || p.energy(WATER) >= s.R.jet_cost) && d <= 4) push_threat = true;
        if (p.energy(ICE) >= 1 && d <= s.R.range[ICE]) ice_threat = true;
    }
    for (const Player& p : s.players) {
        if (p.team == C.myteam) continue;
        const Player& p0 = b.players[static_cast<size_t>(p.seat)];
        if (!p.alive) sc += C.duel ? 60 : 42;
        else sc -= (C.duel ? 1.25 : 0.90) * p.hp;
        sc += 1.05 * p.burning + 2.4 * p.stun + 2.6 * p.root + (bolt_threat || ice_threat ? 0.45 : 0.15) * p.wet;
        if (p.alive && !p0.alive) sc -= C.duel ? 60 : 42;
    }
    sc -= 3.2 * m.stun + 2.6 * m.root + 1.25 * m.burning;
    sc -= (bolt_threat || ice_threat ? 0.85 : 0.2) * m.wet;
    sc += 1.2 * m.charge;

    // ground under me
    if (m.alive) {
        static thread_local std::vector<int> eta;
        fire_eta(s, eta);
        const Cell& c = s.cell(m.x, m.y);
        if (c.t == MAGMA) sc -= 70;
        else if (c.burn > 0) sc -= 2.5 * std::min(c.burn, 25);
        int magma_adj = 0;
        for (int d = 0; d < 4; ++d)
            if (s.inside(m.x + DX[d], m.y + DY[d]) && s.cell(m.x + DX[d], m.y + DY[d]).t == MAGMA) ++magma_adj;
        sc -= 32.0 * magma_adj;
        int fe = eta[static_cast<size_t>(s.idx(m.x, m.y))];
        if (fe <= 24) sc -= (24 - fe) * (C.duel ? 0.6 : 1.0);
        if (c.burn > 0 || c.t == MAGMA || fe <= 18) {
            int fd = escape_dist(s, eta, m.x, m.y);
            if (fd < 900) sc -= 8.0 * fd;
        }
        for (const Player& p : s.players) {
            if (!p.alive || p.team == C.myteam) continue;
            int pe = eta[static_cast<size_t>(s.idx(p.x, p.y))];
            if (pe <= 12) sc += (12 - pe) * 0.7;
        }
        if (m.burning > 0) {
            int dw = 99;
            for (int y = 0; y < s.h; ++y)
                for (int x = 0; x < s.w; ++x)
                    if (s.is_water(x, y)) dw = std::min(dw, cheb(m.x, m.y, x, y));
            if (dw < 99) sc -= 2.0 * std::min(dw, 12);
            else sc -= 20;
        }
        if (s.is_water(m.x, m.y) && (bolt_threat || bolt_possible)) {
            int dd = std::min(dry_dist(s, m.x, m.y), 8);
            sc -= bolt_threat ? 36 + 13.0 * dd : 12 + 5.0 * dd;
        }
        // flame lanes from enemies
        for (const Player& p : s.players) {
            if (!p.alive || p.team == C.myteam || p.energy(FIRE) < 1) continue;
            if (line_dir(s, p.x, p.y, m.x, m.y, s.R.flame_range) >= 0) sc -= 5;
        }
        if (m.pit_safe <= 1 && push_threat) {
            for (int d = 0; d < 4; ++d)
                if (s.inside(m.x + DX[d], m.y + DY[d]) && s.cell(m.x + DX[d], m.y + DY[d]).t == PIT) sc -= 8;
        }
        // ring
        int L = s.layer_of(m.x, m.y);
        if (L <= s.last_ring_layer()) {
            int dt = s.ring_tick(L) - s.tick;
            if (dt <= 0) sc -= 200;
            else {
                double urg = clampd(1.0 - dt / 130.0, 0, 1);
                sc -= urg * 7.0 * cheb(m.x, m.y, s.orb_x(), s.orb_y());
                if (dt < 40) sc -= (40 - dt) * 1.2;
            }
        }
        // orb / centre
        int ocx = s.orb_x(), ocy = s.orb_y();
        int dorb = cheb(m.x, m.y, ocx, ocy);
        if (s.orb_here) sc += std::max(0.0, 26.0 - 2.4 * dorb);
        else if (s.orb_next > 0 && s.orb_next - s.tick <= 40) sc += std::max(0.0, 12.0 - 0.85 * dorb);
        double pull = 0.28 + 0.85 * clampd((s.tick - 100) / 500.0, 0, 1);
        sc -= pull * dorb;
        if (C.pdist) {
            int pd = (*C.pdist)[static_cast<size_t>(s.idx(m.x, m.y))];
            if (pd < 900) sc -= C.pw * pd;
        }
        // incoming shots
        for (const Shot& sh : s.shots) {
            if (s.players[static_cast<size_t>(sh.owner)].team == C.myteam) continue;
            if (sh.skill == SK_STRIKE) {
                if (sh.x == m.x && sh.y == m.y) sc -= 26;
                else if (s.is_water(sh.x, sh.y) && s.is_water(m.x, m.y) &&
                         same_region(s, sh.x, sh.y, m.x, m.y))
                    sc -= 40;
            } else if (sh.skill == SK_FIREBALL || sh.skill == SK_WATERBALL || sh.skill == SK_ICEBALL) {
                if (cheb(sh.x, sh.y, m.x, m.y) <= (sh.skill == SK_FIREBALL ? 0 : 1)) sc -= 9;
            } else if (sh.skill == SK_SPEAR) {
                int n = sh.len();
                for (int k = sh.pos + 1; k <= n; ++k) {
                    auto pr = sh.at(k);
                    if (pr.first == m.x && pr.second == m.y) { sc -= 0.7 * sh.dmg; break; }
                }
            }
        }
        // tornadoes
        for (const Tornado& t : s.tornadoes) {
            bool mine = s.players[static_cast<size_t>(t.owner)].team == C.myteam;
            double dmg = t.kind == TK_FIRE ? 6 : t.kind == TK_STORM ? 8 : 3;
            int d = cheb(t.x, t.y, m.x, m.y);
            if (mine) {
                double v = 2 + 0.15 * std::max(0, t.end - s.tick) + (t.kind != TK_PLAIN ? 4 : 0);
                for (const Player& p : s.players)
                    if (p.alive && p.team != C.myteam && cheb(t.x, t.y, p.x, p.y) <= 2) v += 2.2 * dmg;
                if (d <= 1) v -= 14 + 2.0 * dmg;
                else if (d <= 2) v -= 5;
                if (d <= 2 && m.pit_safe <= 1)
                    for (int k = 0; k < 4; ++k)
                        if (s.inside(m.x + DX[k], m.y + DY[k]) && s.cell(m.x + DX[k], m.y + DY[k]).t == PIT)
                            v -= 16;
                sc += v;
            } else if (d <= 2) sc -= 5 + 1.0 * dmg;
        }
        sc -= 5.0 * nenemy_near;
        if (nenemy > 0) {
            int best = 999;
            for (const Player& p : s.players)
                if (p.alive && p.team != C.myteam) best = std::min(best, cheb(m.x, m.y, p.x, p.y));
            bool armed = m.energy(FIRE) >= s.R.flame_cost || m.energy(BOLT) >= s.R.cost[BOLT] ||
                         m.energy(WATER) >= s.R.jet_cost || m.energy(ICE) >= 1 || m.energy(WIND) >= 1;
            int ed = C.edist ? (*C.edist)[static_cast<size_t>(s.idx(m.x, m.y))] : best;
            if (ed > 900) ed = best;
            if (armed) sc -= (nenemy_near >= 2 ? 0.9 : 2.4) * std::max(0, ed - 3);
            else sc -= 0.8 * std::max(0, best - 6);
        }
    }
    for (int i = 0; i < m.nslots; ++i) {
        int en = m.slot_en[i];
        sc += C.elw[m.slot_el[i]] * (std::min(en, 8) + 0.3 * std::max(0, en - 8));
    }
    return sc;
}

// ---------------------------------------------------------------- candidates

void gen_candidates(const Engine& e, int me, std::vector<Value>& out) {
    const Player& m = e.players[static_cast<size_t>(me)];
    const Rules& R = e.R;
    std::vector<const Player*> en;
    for (const Player& p : e.players)
        if (p.alive && p.team != m.team) en.push_back(&p);
    std::sort(en.begin(), en.end(), [&](const Player* a, const Player* b) {
        return cheb(m.x, m.y, a->x, a->y) < cheb(m.x, m.y, b->x, b->y);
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

    int fire = m.energy(FIRE), wat = m.energy(WATER), bolt = m.energy(BOLT), ice = m.energy(ICE),
        wind = m.energy(WIND);
    bool can_cast = m.cd <= 1;

    if (can_cast) {
        if (fire >= R.cost[FIRE]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[FIRE]) continue;
                out.push_back(player::fireball(t.first, t.second));
                if (++n >= 10) break;
            }
            for (const Cell& c : e.cells) {
                if (c.t != TOWER || c.hp <= 0) continue;
                int x = (&c - e.cells.data()) % e.w, y = (&c - e.cells.data()) / e.w;
                if (cheb(m.x, m.y, x, y) <= R.range[FIRE]) out.push_back(player::fireball(x, y));
            }
        }
        if (fire >= R.flame_cost)
            for (int d = 0; d < 4; ++d) out.push_back(player::flame(d));
        if (bolt >= R.cost[BOLT]) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[BOLT]) continue;
                out.push_back(player::strike(t.first, t.second));
                if (++n >= 10) break;
            }
            // zap: strike water connected to an enemy's cell
            std::vector<int> reg;
            for (const Player* p : en) {
                if (!e.is_water(p->x, p->y)) continue;
                water_region(e, p->x, p->y, reg, 90);
                int n2 = 0;
                for (int i : reg) {
                    int x = i % e.w, y = i / e.w;
                    if (cheb(m.x, m.y, x, y) > R.range[BOLT]) continue;
                    out.push_back(player::strike(x, y));
                    if (++n2 >= 3) break;
                }
            }
            for (const Tornado& t : e.tornadoes)
                if (t.owner == me && cheb(m.x, m.y, t.x, t.y) <= R.range[BOLT])
                    out.push_back(player::strike(t.x, t.y));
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
                if (++n >= 8) break;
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
        }
        if (wat >= R.rain_cost && m.burning > 0) out.push_back(player::rain(m.x, m.y));
        if (wat >= R.jet_cost)
            for (int d = 0; d < 4; ++d) out.push_back(player::jet(d));
        if (wat >= R.rain_cost) {
            int n = 0;
            for (const Player* p : en) {
                if (cheb(m.x, m.y, p->x, p->y) > R.rain_range) continue;
                out.push_back(player::rain(p->x, p->y));
                if (++n >= 4) break;
            }
        }
        if (ice >= 1) {
            int n = 0;
            for (auto& t : tc) {
                if (cheb(m.x, m.y, t.first, t.second) > R.range[ICE]) continue;
                out.push_back(player::freeze(t.first, t.second, 1));
                if (ice >= 2) out.push_back(player::freeze(t.first, t.second, 2));
                if (ice >= 4 && e.is_water(t.first, t.second)) out.push_back(player::freeze(t.first, t.second, 4));
                if (++n >= 6) break;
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
                if (++n >= 6) break;
            }
        }
        if (wind >= R.steer_cost) {
            bool mine = false;
            for (const Tornado& t : e.tornadoes)
                if (t.owner == me) mine = true;
            if (mine)
                for (int d = 0; d < 4; ++d) out.push_back(player::steer(d));
        }
    }
    if (bolt >= 1 && (!m.charging || m.charge < R.spear_max)) out.push_back(player::charge());
    for (int el = 0; el < EL_COUNT; ++el)
        if (m.energy(el) < R.energy_cap && e.source_near(el, m.x, m.y)) out.push_back(player::draw(el));
    if (m.move_cd <= 2 && m.root <= 1)
        for (int d = 0; d < 4; ++d) out.push_back(player::move(d));
    out.push_back(player::idle());
}

double rollout(const Engine& base, int me, const Value& myact, int depth, const EvalCtx& C, bool evade) {
    Engine s = base;
    const int n = static_cast<int>(s.players.size());
    std::vector<Value> acts(static_cast<size_t>(n));
    for (int d = 0; d < depth && !s.finished; ++d) {
        for (int i = 0; i < n; ++i) {
            if (i == me) acts[static_cast<size_t>(i)] = d == 0 ? myact : opp_act(s, i, evade);
            else acts[static_cast<size_t>(i)] = opp_act(s, i, evade);
        }
        s.turn(acts);
    }
    return evaluate(s, base, C);
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& m = g.self();
    if (!m.alive || m.stun > 1) return player::idle();
    auto t0 = Clock::now();
    const double budget = g.turn == 0 ? 700.0 : (e.players.size() >= 6 ? 7.0 : 8.5);
    auto elapsed = [&]() { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); };

    EvalCtx C;
    C.me = g.me;
    C.myteam = m.team;
    C.duel = e.players.size() == 2;
    bool has_pit = false, has_water = false, has_grass = false;
    for (const Cell& c : e.cells) {
        if (c.t == PIT) has_pit = true;
        if (c.t == LAKE) has_water = true;
        if (c.t == GRASS) has_grass = true;
    }
    C.elw[BOLT] = has_water ? 0.88 : 0.72;
    C.elw[WIND] = has_pit ? 0.72 : 0.52;
    C.elw[FIRE] = has_grass ? 0.58 : 0.50;
    C.elw[ICE] = has_water ? 0.52 : 0.43;

    // Potential field towards the middle: the only place the ring never reaches, and where orbs appear.
    std::vector<int> pdist(static_cast<size_t>(e.w * e.h), 999);
    {
        int gx = e.orb_x(), gy = e.orb_y();
        std::vector<int> q;
        if (e.passable(gx, gy)) {
            pdist[static_cast<size_t>(e.idx(gx, gy))] = 0;
            q.push_back(e.idx(gx, gy));
        }
        for (size_t h = 0; h < q.size(); ++h) {
            int i = q[h], x = i % e.w, y = i / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.passable(nx, ny)) continue;
                int ni = e.idx(nx, ny);
                if (pdist[static_cast<size_t>(ni)] <= pdist[static_cast<size_t>(i)] + 1) continue;
                pdist[static_cast<size_t>(ni)] = pdist[static_cast<size_t>(i)] + 1;
                q.push_back(ni);
            }
        }
    }
    C.pdist = &pdist;
    std::vector<int> hd(static_cast<size_t>(e.w * e.h), 999);
    {
        std::vector<int> q;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x) {
                if (!e.passable(x, y) || hot(e, x, y)) continue;
                hd[static_cast<size_t>(e.idx(x, y))] = 0;
                q.push_back(e.idx(x, y));
            }
        for (size_t h = 0; h < q.size(); ++h) {
            int i = q[h], x = i % e.w, y = i / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.passable(nx, ny)) continue;
                int ni = e.idx(nx, ny);
                if (hd[static_cast<size_t>(ni)] <= hd[static_cast<size_t>(i)] + 1) continue;
                hd[static_cast<size_t>(ni)] = hd[static_cast<size_t>(i)] + 1;
                q.push_back(ni);
            }
        }
    }
    std::vector<int> edist(static_cast<size_t>(e.w * e.h), 999);
    {
        std::vector<int> q;
        for (const Player& p : e.players)
            if (p.alive && p.team != m.team && e.passable(p.x, p.y)) {
                edist[static_cast<size_t>(e.idx(p.x, p.y))] = 0;
                q.push_back(e.idx(p.x, p.y));
            }
        for (size_t h = 0; h < q.size(); ++h) {
            int i = q[h], x = i % e.w, y = i / e.w;
            for (int d = 0; d < 4; ++d) {
                int nx = x + DX[d], ny = y + DY[d];
                if (!e.passable(nx, ny)) continue;
                int ni = e.idx(nx, ny);
                if (edist[static_cast<size_t>(ni)] <= edist[static_cast<size_t>(i)] + 1) continue;
                edist[static_cast<size_t>(ni)] = edist[static_cast<size_t>(i)] + 1;
                q.push_back(ni);
            }
        }
    }
    C.edist = &edist;
    {
        int L = e.layer_of(m.x, m.y);
        int dt = L <= e.last_ring_layer() ? e.ring_tick(L) - e.tick : 10000;
        double urg = clampd(1.0 - dt / 200.0, 0, 1);
        C.pw = 1.3 + 4.0 * urg + (e.orb_here ? 1.4 : 0);
    }

    std::vector<Value> cands;
    gen_candidates(e, g.me, cands);
    const int depth = cands.size() > 90 ? 4 : 5;
    std::vector<std::pair<double, int>> scored;
    scored.reserve(cands.size());
    for (size_t i = 0; i < cands.size(); ++i) {
        if (i > 4 && elapsed() > budget) break;
        double v = 0.25 * rollout(e, g.me, cands[i], depth, C, false) +
                   0.75 * rollout(e, g.me, cands[i], depth, C, true);
        scored.push_back({v, static_cast<int>(i)});
    }
    if (scored.empty()) return player::idle();
    std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    int top = std::min<int>(e.players.size() >= 6 ? 7 : 10, static_cast<int>(scored.size()));
    const int deep = e.players.size() >= 6 ? 8 : 12;
    double best = -1e18;
    Value bestact = player::idle();
    for (int k = 0; k < top; ++k) {
        if (k > 0 && elapsed() > budget * (e.players.size() >= 6 ? 1.3 : 1.35)) break;
        int i = scored[static_cast<size_t>(k)].second;
        double v = 0.25 * rollout(e, g.me, cands[static_cast<size_t>(i)], deep, C, false) +
                   0.75 * rollout(e, g.me, cands[static_cast<size_t>(i)], deep, C, true);
        if (v > best) { best = v; bestact = cands[static_cast<size_t>(i)]; }
    }
    // Standing in fire is 3 damage every tick: step out along the shortest path, do not put it to a vote.
    if (hot(e, m.x, m.y) && m.move_cd <= 2 && m.root <= 1 && hd[static_cast<size_t>(e.idx(m.x, m.y))] > 0) {
        int bv = hd[static_cast<size_t>(e.idx(m.x, m.y))], bd = -1;
        for (int d = 0; d < 4; ++d) {
            int nx = m.x + DX[d], ny = m.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            int v = hd[static_cast<size_t>(e.idx(nx, ny))];
            if (v < bv) { bv = v; bd = d; }
        }
        if (bd >= 0) return player::move(bd);
    }
    // The ring is lethal and non-negotiable: walk the shortest path inward when it is about to reach us.
    int L = e.layer_of(m.x, m.y);
    int burnt = e.tick >= e.R.ring_start ? (e.tick - e.R.ring_start) / e.R.ring_every + 1 : 0;
    bool ring_push = e.tick >= 50 && L < burnt + 2 && L <= e.last_ring_layer();
    if ((ring_push || (L <= e.last_ring_layer() && e.ring_tick(L) - e.tick <= 130)) && m.move_cd <= 2 &&
        m.root <= 1) {
        auto cost = [&](int x, int y) {
            return pdist[static_cast<size_t>(e.idx(x, y))] + (hot(e, x, y) ? 60.0 : 0.0);
        };
        double bv = cost(m.x, m.y);
        int bd = -1;
        for (int d = 0; d < 4; ++d) {
            int nx = m.x + DX[d], ny = m.y + DY[d];
            if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0) continue;
            double v = cost(nx, ny);
            if (v < bv) { bv = v; bd = d; }
        }
        if (bd >= 0) return player::move(bd);
    }
    return bestact;
}
