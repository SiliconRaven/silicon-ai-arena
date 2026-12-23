// Element Arena bot: candidate actions evaluated by exact rollouts of elem::Engine.
#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace r11ns {
using namespace elem;
namespace {

const int MAXP = 128;
const int INF = 1000000;

struct Hist {
    uint64_t seed = ~0ull;
    int me = -1;
    int last_tick = -100000;
    int prev_x[MAXP] = {}, prev_y[MAXP] = {};
    int dir[MAXP] = {};
    bool have[MAXP] = {};
};
Hist H;

struct DistMaps {
    std::vector<int> center;
    std::vector<int> ringSafe;
    std::vector<int> src[EL_COUNT];
};
DistMaps DM;

void bfs(const Engine& e, std::vector<int>& dist, const std::vector<int>& starts) {
    const int n = e.w * e.h;
    dist.assign(static_cast<size_t>(n), INF);
    std::vector<int> q;
    q.reserve(static_cast<size_t>(n));
    for (int s : starts) {
        if (s < 0 || s >= n) continue;
        int x = s % e.w, y = s / e.w;
        if (!e.passable(x, y)) continue;
        if (dist[static_cast<size_t>(s)] == 0) continue;
        dist[static_cast<size_t>(s)] = 0;
        q.push_back(s);
    }
    for (size_t head = 0; head < q.size(); ++head) {
        int i = q[head], x = i % e.w, y = i / e.w;
        int nd = dist[static_cast<size_t>(i)] + 1;
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (dist[static_cast<size_t>(ni)] <= nd) continue;
            dist[static_cast<size_t>(ni)] = nd;
            q.push_back(ni);
        }
    }
}

void compute_dist_maps(const Engine& e) {
    DM.center.clear();
    DM.ringSafe.clear();
    for (int el = 0; el < EL_COUNT; ++el) DM.src[el].clear();
    std::vector<int> starts;
    int ox = e.orb_x(), oy = e.orb_y();
    if (e.inside(ox, oy)) starts.push_back(e.idx(ox, oy));
    bfs(e, DM.center, starts);
    for (int el = 0; el < EL_COUNT; ++el) {
        starts.clear();
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.passable(x, y) && e.source_near(el, x, y)) starts.push_back(e.idx(x, y));
        bfs(e, DM.src[el], starts);
    }
    starts.clear();
    if (e.ring_layer <= e.last_ring_layer()) {
        int needLayer = e.ring_layer + 1;
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.layer_of(x, y) >= needLayer && e.passable(x, y)) starts.push_back(e.idx(x, y));
    }
    bfs(e, DM.ringSafe, starts);
}

void update_history(const Engine& e, int me, uint64_t seed) {
    bool reset = (seed != H.seed || me != H.me || e.tick <= H.last_tick || e.tick == 0);
    if (reset) {
        H.seed = seed;
        H.me = me;
        H.last_tick = -100000;
        for (int i = 0; i < MAXP; ++i) {
            H.dir[i] = -1;
            H.have[i] = false;
        }
    }
    int n = static_cast<int>(e.players.size());
    if (n > MAXP) n = MAXP;
    for (int i = 0; i < n; ++i) {
        const Player& p = e.players[static_cast<size_t>(i)];
        if (H.have[i] && p.alive) {
            int dx = p.x - H.prev_x[i], dy = p.y - H.prev_y[i];
            if (std::abs(dx) + std::abs(dy) == 1) {
                if (dx == 1) H.dir[i] = 1;
                else if (dx == -1) H.dir[i] = 3;
                else if (dy == 1) H.dir[i] = 2;
                else H.dir[i] = 0;
            } else if (std::abs(dx) + std::abs(dy) > 1) {
                H.dir[i] = -1;  // pushed or teleported; don't extrapolate
            } else if (p.move_cd == 0) {
                // Ready to move but did not: the old walking direction is stale.
                H.dir[i] = -1;
            }
            if (p.chan_el >= 0 || p.charging) H.dir[i] = -1;
        } else if (!p.alive) {
            H.dir[i] = -1;
        }
        H.prev_x[i] = p.x;
        H.prev_y[i] = p.y;
        H.have[i] = p.alive;
    }
    H.last_tick = e.tick;
}

bool is_hot_cell(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

int step_towards_cell(const Engine& sim, int x, int y, int tx, int ty) {
    int dx = tx - x, dy = ty - y;
    if (dx == 0 && dy == 0) return -1;
    auto ok = [&](int d) {
        int nx = x + DX[d], ny = y + DY[d];
        return sim.passable(nx, ny) && sim.player_at(nx, ny) < 0;
    };
    if (std::abs(dx) >= std::abs(dy)) {
        if (dx != 0 && ok(dx > 0 ? 1 : 3)) return dx > 0 ? 1 : 3;
        if (dy != 0 && ok(dy > 0 ? 2 : 0)) return dy > 0 ? 2 : 0;
    } else {
        if (dy != 0 && ok(dy > 0 ? 2 : 0)) return dy > 0 ? 2 : 0;
        if (dx != 0 && ok(dx > 0 ? 1 : 3)) return dx > 0 ? 1 : 3;
    }
    return -1;
}

int step_away_from_cell(const Engine& sim, int x, int y, int tx, int ty) {
    int bestd = -1, best = -1;
    for (int d = 0; d < 4; ++d) {
        int nx = x + DX[d], ny = y + DY[d];
        if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
        int dist = cheb(nx, ny, tx, ty);
        if (dist > best) {
            best = dist;
            bestd = d;
        }
    }
    return bestd;
}

// scenario 0: stay; 1: keep last observed direction; 2: walk greedily towards me;
// 3: flee me; 4: sideways.
Value predict_enemy_action(const Engine& sim, int seat, int scenario, int me, int myteam) {
    const Player& p = sim.players[static_cast<size_t>(seat)];
    if (!p.alive) return player::idle();
    if (p.stun > 1) return player::idle();
    // Model the same-tick strike + rain water combo: at the landing tick the rain floods a 3x3
    // around a cell covering the bolt target, turning the strike into a conductive zap.
    if (p.cd <= 1 && p.energy(WATER) >= sim.R.rain_cost) {
        for (const Shot& st : sim.shots) {
            if (st.owner != seat || st.skill != SK_STRIKE) continue;
            if (st.t1 < sim.tick || st.t1 > sim.tick + 1) continue;
            int bx = -1, by = -1, bscore = -100000;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = st.x + dx, ry = st.y + dy;
                    if (!sim.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > sim.R.rain_range) continue;
                    if (cheb(p.x, p.y, rx, ry) <= 1) continue;  // would zap itself
                    int sc = (rx == st.x && ry == st.y) ? 5 : 0;
                    for (const Player& q : sim.players)
                        if (q.alive && q.team != p.team && cheb(q.x, q.y, rx, ry) <= 1) sc += 10;
                    if (sc > bscore) {
                        bscore = sc;
                        bx = rx;
                        by = ry;
                    }
                }
            if (bx >= 0) return player::rain(bx, by);
        }
    }
    if (p.stun > 0 || p.root > 0) return player::idle();
    // Model a visibly charging enemy spear aimed at the nearest enemy.
    if (p.cd <= 1 && !p.chan_el && p.charging && p.charge >= sim.R.spear_min) {
        const Player* tgt = nullptr;
        int bd = INF;
        for (const Player& q : sim.players) {
            if (!q.alive || q.team == p.team) continue;
            int d = cheb(p.x, p.y, q.x, q.y);
            if (d < bd) {
                bd = d;
                tgt = &q;
            }
        }
        if (tgt && bd <= sim.R.spear_range(p.charge) && (p.x != tgt->x || p.y != tgt->y))
            return player::spear(tgt->x, tgt->y);
    }
    if (p.chan_el >= 0 || p.charging) return player::idle();
    if (scenario == 0) return player::idle();
    const Player& target = sim.players[static_cast<size_t>(me)];
    if (scenario == 2 && p.team != myteam && target.alive) {
        int d = step_towards_cell(sim, p.x, p.y, target.x, target.y);
        if (d >= 0) return player::move(d);
        return player::idle();
    }
    if (scenario == 3 && p.team != myteam && target.alive) {
        int d = step_away_from_cell(sim, p.x, p.y, target.x, target.y);
        if (d >= 0) return player::move(d);
        return player::idle();
    }
    if (scenario == 4) {
        int d = H.dir[seat] >= 0 ? (H.dir[seat] + 1) % 4 : -1;
        if (d < 0 && p.team != myteam && target.alive) {
            int dx = target.x - p.x, dy = target.y - p.y;
            d = std::abs(dx) >= std::abs(dy) ? (dy >= 0 ? 0 : 2) : (dx >= 0 ? 1 : 3);
        }
        if (d >= 0) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (sim.passable(nx, ny) && sim.player_at(nx, ny) < 0) return player::move(d);
        }
        return player::idle();
    }
    int d = H.dir[seat];
    if (d >= 0) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (sim.passable(nx, ny) && sim.player_at(nx, ny) < 0) return player::move(d);
    } else if (p.team != myteam && target.alive) {
        int ad = step_towards_cell(sim, p.x, p.y, target.x, target.y);
        if (ad >= 0) return player::move(ad);
    }
    return player::idle();
}

Value predict_my_continue(const Engine& sim, int me) {
    const Player& p = sim.players[static_cast<size_t>(me)];
    if (!p.alive) return player::idle();
    if (p.stun > 1) return player::idle();
    bool danger = is_hot_cell(sim, p.x, p.y);
    bool enemyBoltNear = false;
    bool enemyRainHere = false;
    for (const Player& q : sim.players) {
        if (!q.alive || q.team == p.team) continue;
        if (q.energy(BOLT) >= sim.R.cost[BOLT] && cheb(q.x, q.y, p.x, p.y) <= sim.R.range[BOLT] + 2)
            enemyBoltNear = true;
    }
    for (const Rain& r : sim.rains) {
        if (sim.players[static_cast<size_t>(r.owner)].team == p.team) continue;
        if (cheb(p.x, p.y, r.x, r.y) <= sim.R.rain_radius) enemyRainHere = true;
    }
    if (!danger && enemyRainHere && enemyBoltNear) danger = true;
    if (!danger) {
        for (const Tornado& t : sim.tornadoes) {
            if (sim.players[static_cast<size_t>(t.owner)].team == p.team) continue;
            if (cheb(p.x, p.y, t.x, t.y) <= 1) danger = true;
        }
    }
    if (!danger && sim.is_water(p.x, p.y)) {
        for (const Player& q : sim.players)
            if (q.alive && q.team != p.team && q.energy(BOLT) >= sim.R.cost[BOLT] &&
                cheb(q.x, q.y, p.x, p.y) <= sim.R.range[BOLT])
                danger = true;
    }
    if (!danger) {
        for (const Shot& s : sim.shots) {
            const Player& o = sim.players[static_cast<size_t>(s.owner)];
            if (o.team == p.team || s.t1 > sim.tick + 2) continue;
            if (s.skill == SK_STRIKE) {
                bool combo = o.energy(WATER) >= sim.R.rain_cost && cheb(s.x, s.y, p.x, p.y) <= 2;
                if ((s.x == p.x && s.y == p.y) || combo ||
                    (sim.is_water(p.x, p.y) && sim.is_water(s.x, s.y)))
                    danger = true;
            } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, p.x, p.y) <= 1) danger = true;
            else if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.x == p.x && s.y == p.y)
                danger = true;
        }
    }
    if (danger) {
        int bestd = -1;
        double best = -1e9;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
            const Cell& c = sim.cell(nx, ny);
            double v = 0.0;
            if (c.t == MAGMA) v -= 100.0;
            if (c.burn > 0) v -= 40.0;
            if (sim.is_water(nx, ny) && enemyBoltNear) v -= 40.0;
            for (const Tornado& t : sim.tornadoes) {
                if (sim.players[static_cast<size_t>(t.owner)].team == p.team) continue;
                if (cheb(nx, ny, t.x, t.y) <= 1) v -= 50.0;
            }
            for (const Rain& r : sim.rains) {
                if (sim.players[static_cast<size_t>(r.owner)].team == p.team) continue;
                if (cheb(nx, ny, r.x, r.y) <= sim.R.rain_radius && enemyBoltNear) v -= 35.0;
            }
            for (const Shot& s : sim.shots) {
                const Player& o = sim.players[static_cast<size_t>(s.owner)];
                if (o.team == p.team || s.t1 > sim.tick + 2) continue;
                if (s.skill == SK_STRIKE) {
                    bool combo = o.energy(WATER) >= sim.R.rain_cost && cheb(s.x, s.y, nx, ny) <= 2;
                    if ((s.x == nx && s.y == ny) || combo ||
                        (sim.is_water(nx, ny) && sim.is_water(s.x, s.y)))
                        v -= 75.0;
                } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, nx, ny) <= 1) v -= 30.0;
                else if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.x == nx && s.y == ny)
                    v -= 15.0;
            }
            if (v > best) {
                best = v;
                bestd = d;
            }
        }
        if (bestd >= 0) return player::move(bestd);
    }
    // Planned own combo: when our pending strike lands in this decision window, rain on a cell
    // covering its target (if we stay out of the 3x3 puddle and are dry).
    if (p.cd <= 1 && p.energy(WATER) >= sim.R.rain_cost && !sim.is_water(p.x, p.y)) {
        for (const Shot& st : sim.shots) {
            if (st.owner != me || st.skill != SK_STRIKE) continue;
            if (st.t1 < sim.tick || st.t1 > sim.tick + 1) continue;
            int bx = -1, by = -1, bscore = -100000;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = st.x + dx, ry = st.y + dy;
                    if (!sim.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > sim.R.rain_range) continue;
                    if (cheb(p.x, p.y, rx, ry) <= 1) continue;
                    int sc = (rx == st.x && ry == st.y) ? 5 : 0;
                    for (const Player& q : sim.players)
                        if (q.alive && q.team != p.team && cheb(q.x, q.y, rx, ry) <= 1) sc += 10;
                    if (sc > bscore) {
                        bscore = sc;
                        bx = rx;
                        by = ry;
                    }
                }
            if (bx >= 0) return player::rain(bx, by);
        }
    }
    return player::idle();
}

double en_weight(int el) {
    switch (el) {
        case FIRE: return 0.42;
        case WATER: return 0.48;
        case BOLT: return 0.55;
        case ICE: return 0.35;
        case WIND: return 0.46;
        default: return 0.4;
    }
}

// Extra energy above 6 is worth much less: avoids standing at a source filling to 12 early.
double energy_value(int el, int en) {
    if (en <= 0) return 0.0;
    int first = std::min(en, 6);
    int extra = std::max(0, en - 6);
    return en_weight(el) * (first + 0.18 * extra);
}

// Static evaluation of a state from my team's point of view (absolute value; differences are used).
double eval_state(const Engine& e, int me) {
    const int nteams = e.R.team_count;
    const Player& mine = e.players[static_cast<size_t>(me)];
    const int team = mine.team;
    if (e.finished) {
        std::vector<int> order = e.ranking();
        int n = static_cast<int>(order.size());
        int idx = n - 1;
        for (int i = 0; i < n; ++i)
            if (order[static_cast<size_t>(i)] == team) idx = i;
        bool alive_team = e.team_out[static_cast<size_t>(team)] < 0;
        double place = n > 1 ? 100.0 * (n - 1 - idx) / (n - 1) : 100.0;
        double kills = 0.0;
        for (const Player& p : e.players)
            if (p.team == team) kills += p.kills;
        double sc = n > 1 ? 35.0 * kills * n / (n - 1) : 35.0 * kills;
        double base = alive_team ? 100000.0 : -100000.0;
        return base + 1000.0 * (n - 1 - idx) + 100.0 * (place + sc);
    }
    double sc = 0.0;
    // Determine team's bolt/ice ability for valuing wet enemies.
    int team_bolt = 0, team_ice = 0;
    bool any_enemy_near = false;
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        if (p.team == team) {
            team_bolt = std::max(team_bolt, p.energy(BOLT));
            team_ice = std::max(team_ice, p.energy(ICE));
        }
    }
    double wet_val = 0.0;
    if (team_bolt >= e.R.chain_cost) wet_val = 0.28;
    else if (team_bolt >= e.R.cost[BOLT] || team_ice >= 1) wet_val = 0.14;
    else wet_val = 0.04;

    for (const Player& p : e.players) {
        if (p.team == team) {
            if (p.alive) {
                sc += 1.70 * p.hp;
                for (int i = 0; i < p.nslots; ++i) sc += energy_value(p.slot_el[i], p.slot_en[i]);
                sc -= 0.60 * p.root + 0.40 * p.stun;
                sc -= 0.75 * p.burning;
                if (p.charging) sc += 0.80 * p.charge;
                if (p.nslots == e.R.slot_cap && (p.find_slot(BOLT) < 0 || p.find_slot(WATER) < 0)) {
                    int li = p.nslots - 1;
                    int le = p.slot_el[li];
                    double lc = le == BOLT ? 0.60 : le == WATER ? 0.50 : le == ICE ? 0.18 : le == WIND ? 0.25 : 0.30;
                    sc -= 0.70 * lc * p.slot_en[li];
                }
            } else {
                sc -= 40000.0;
            }
        } else {
            if (p.alive) {
                sc -= 1.0 * p.hp;
                sc -= 0.09 * p.energy(FIRE) + 0.09 * p.energy(WATER) + 0.12 * p.energy(BOLT) +
                      0.10 * p.energy(ICE) + 0.09 * p.energy(WIND);
                sc += 0.30 * p.root + 0.35 * p.stun;
                sc += 0.55 * p.burning;
                sc += wet_val * p.wet;
            } else {
                sc += 85.0;
            }
        }
    }

    // Tornadoes and rains have effects beyond the rollout horizon.
    for (const Tornado& t : e.tornadoes) {
        int rem = t.end - e.tick;
        if (rem <= 0) continue;
        double base = t.kind == TK_FIRE ? 18.0 : t.kind == TK_STORM ? 20.0 : t.kind == TK_WATER ? 8.0 : 6.0;
        double val = base * std::min(1.0, rem / 60.0);
        int near_own = INF, near_enemy = INF;
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            int d = cheb(p.x, p.y, t.x, t.y);
            if (p.team == team) near_own = std::min(near_own, d);
            else near_enemy = std::min(near_enemy, d);
        }
        if (e.players[static_cast<size_t>(t.owner)].team == team) {
            double prox = near_enemy <= 1 ? 1.25 : near_enemy <= 2 ? 1.0 : near_enemy <= 5 ? 0.60 : 0.20;
            sc += val * prox;
            if (near_own <= 1) sc -= val * 0.9;
        } else {
            double prox = near_own <= 1 ? 2.2 : near_own <= 2 ? 1.2 : near_own <= 4 ? 0.6 : 0.18;
            sc -= val * prox;
        }
    }
    for (const Rain& r : e.rains) {
        int rem = r.end - e.tick;
        if (rem <= 0) continue;
        double val = 2.5 * std::min(1.0, rem / 50.0);
        int near_own = INF, near_enemy = INF;
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            int d = cheb(p.x, p.y, r.x, r.y);
            if (p.team == team) near_own = std::min(near_own, d);
            else near_enemy = std::min(near_enemy, d);
        }
        if (e.players[static_cast<size_t>(r.owner)].team == team) {
            if (near_enemy <= 2) val += 3.0;
            sc += val;
        } else {
            if (near_own <= 2) val += 3.0;
            sc -= val;
        }
    }

    // Ice walls near enemies are a small defensive asset.
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            if (e.cell(x, y).wall <= 0) continue;
            int nearE = INF;
            for (const Player& p : e.players)
                if (p.alive && p.team != team) nearE = std::min(nearE, cheb(x, y, p.x, p.y));
            if (nearE <= 4) sc += 0.35;
        }

    if (!mine.alive) return sc;

    // Own positional shaping.
    int myidx = e.idx(mine.x, mine.y);
    int distC = DM.center.empty() ? cheb(mine.x, mine.y, e.orb_x(), e.orb_y())
                                  : DM.center[static_cast<size_t>(myidx)];
    if (distC >= INF) distC = 20;

    int ox = e.orb_x(), oy = e.orb_y();
    if (e.orb_here) {
        sc -= 1.6 * distC;
    } else {
        int until = e.orb_next - e.tick;
        if (until <= 25) sc -= 1.3 * distC;
        else if (until <= 60) sc -= 0.75 * distC;
        else if (until <= 140) sc -= 0.30 * distC;
    }

    // Ring: avoid cells about to become magma and drift center late.
    const Cell& myc = e.cell(mine.x, mine.y);
    if (myc.t == MAGMA) sc -= 8.0;
    else if (myc.burn > 0) sc -= 3.0;
    int layer = e.layer_of(mine.x, mine.y);
    if (layer <= e.last_ring_layer()) {
        int rt = e.ring_tick(layer);
        int left = rt - e.tick;
        if (left <= 0) sc -= 160.0;
        else {
            int need = 3 * cheb(mine.x, mine.y, ox, oy) + 8;
            if (left <= need) sc -= 35.0 * (1.0 - static_cast<double>(left) / need);
        }
    }
    if (!DM.ringSafe.empty() && mine.alive && e.ring_layer <= e.last_ring_layer()) {
        int rd = DM.ringSafe[static_cast<size_t>(e.idx(mine.x, mine.y))];
        if (rd > 0 && rd < INF) {
            int timeLeft = e.ring_tick(e.ring_layer) - e.tick;
            if (timeLeft < 0) timeLeft = 0;
            // Only panic about reaching the next safe band when the remaining time is tight
            // relative to the movement cooldown (3 ticks per cell). With ample slack the
            // gradient is mild, so crossing a soon-to-melt border cell early is allowed.
            int slack = timeLeft - 3 * rd;
            double urg = 1.0 - std::min(1.0, std::max(0.0, slack / 25.0));
            sc -= (0.5 + 55.0 * urg) * std::min(rd, 12);
            if (slack <= 0) sc -= 300.0;
        }
    }
    double pressure = std::max(0.0, std::min(1.0, (e.tick - 350.0) / 700.0));
    sc -= pressure * 1.4 * distC;

    // Resource planning: strongly seek missing BOLT/WATER (strike+rain core), top up held
    // slots only while below a modest target, and keep the replaceable last slot cheap.
    bool hasBolt = mine.find_slot(BOLT) >= 0;
    bool hasWater = mine.find_slot(WATER) >= 0;
    double sourcePen = 0.0;
    if (!hasBolt && !DM.src[BOLT].empty()) {
        int d = DM.src[BOLT][static_cast<size_t>(myidx)];
        if (d < INF) sourcePen += 0.72 * std::min(d, 25);
    }
    if (!hasWater && !DM.src[WATER].empty()) {
        int d = DM.src[WATER][static_cast<size_t>(myidx)];
        if (d < INF) sourcePen += 0.55 * std::min(d, 25);
    }
    if (mine.find_slot(WIND) < 0 && !DM.src[WIND].empty()) {
        int d = DM.src[WIND][static_cast<size_t>(myidx)];
        if (d < INF) sourcePen += 0.22 * std::min(d, 20);
    }
    double bestHeld = INF;
    for (int i = 0; i < mine.nslots; ++i) {
        int el = mine.slot_el[i], en = mine.slot_en[i];
        int target = (el == BOLT || el == WATER) ? 8 : 6;
        if (en < target && en < e.R.energy_cap && !DM.src[el].empty()) {
            int d = DM.src[el][static_cast<size_t>(myidx)];
            if (d < INF) {
                double w = (el == BOLT || el == WATER) ? 0.22 : 0.12;
                bestHeld = std::min(bestHeld, w * static_cast<double>(d));
            }
        }
    }
    if (bestHeld < INF) sourcePen += std::min(bestHeld, 12.0);
    if (mine.nslots < e.R.slot_cap) {
        double bestFree = INF;
        for (int el = 0; el < EL_COUNT; ++el)
            if (mine.find_slot(el) < 0 && !DM.src[el].empty())
                bestFree = std::min(bestFree, static_cast<double>(DM.src[el][static_cast<size_t>(myidx)]));
        if (bestFree < INF) sourcePen += 0.16 * std::min(bestFree, 15.0);
    }
    if (mine.chan_el >= 0 && mine.energy(mine.chan_el) < e.R.energy_cap) sourcePen *= 0.6;
    if (sourcePen > 0.0) sc -= std::min(sourcePen, 16.0);

    // Keep a ranged spacing: approach only until about 5 cells, then stop closing.
    int nearE = INF;
    for (const Player& p : e.players)
        if (p.alive && p.team != team) nearE = std::min(nearE, cheb(p.x, p.y, mine.x, mine.y));
    if (nearE < INF) {
        int off = std::max(mine.energy(FIRE), std::max(mine.energy(WATER), std::max(mine.energy(BOLT),
                    std::max(mine.energy(ICE), mine.energy(WIND)))));
        double w = off >= 4 ? 0.16 : 0.08;
        if (nearE > 5) sc -= w * std::min(nearE - 5, 8);
        else if (nearE <= 2) sc += 0.30 * (3 - nearE);
    }
    double lowFrac0 = std::max(0.0, std::min(1.0, (45.0 - mine.hp) / 45.0));
    for (const Player& q : e.players) {
        if (!q.alive || q.team == team) continue;
        int d = cheb(q.x, q.y, mine.x, mine.y);
        // An ice-holding enemy within range can root us in place for 10 ticks.
        if (q.find_slot(ICE) >= 0 && q.energy(ICE) >= 1 && d <= e.R.range[ICE])
            sc -= (0.6 + 0.8 * lowFrac0);
        // Soft spacing from an enemy holding the bolt+water strike/rain combo.
        if (q.energy(BOLT) >= e.R.cost[BOLT] && q.energy(WATER) >= e.R.rain_cost && d <= 6)
            sc -= (0.6 + 0.8 * lowFrac0) * (7 - d);
    }
    for (const Tornado& t : e.tornadoes) {
        if (e.players[static_cast<size_t>(t.owner)].team == team) continue;
        if (cheb(mine.x, mine.y, t.x, t.y) <= 1) sc -= 28.0 + 12.0 * lowFrac0;
    }

    double lowFrac = std::max(0.0, std::min(1.0, (45.0 - mine.hp) / 45.0));
    bool inWater = e.is_water(mine.x, mine.y);
    bool inEnemyRain = false;
    for (const Rain& r : e.rains) {
        if (e.players[static_cast<size_t>(r.owner)].team == team) continue;
        if (cheb(mine.x, mine.y, r.x, r.y) <= e.R.rain_radius) inEnemyRain = true;
    }
    bool waterVulnerable = false;
    if (inWater || inEnemyRain) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == team) continue;
            if (p.energy(BOLT) < e.R.cost[BOLT]) continue;
            if (cheb(p.x, p.y, mine.x, mine.y) <= e.R.range[BOLT] + 2) {
                waterVulnerable = true;
                break;
            }
        }
        // If we stand in a lake/puddle whose connected water reaches within the enemy's strike
        // range, a bolt on any cell of that component zaps us too.
        if (inWater && !waterVulnerable) {
            std::vector<char> vis(static_cast<size_t>(e.w * e.h), 0);
            std::vector<int> q;
            int start = e.idx(mine.x, mine.y);
            vis[static_cast<size_t>(start)] = 1;
            q.push_back(start);
            for (size_t head = 0; head < q.size() && !waterVulnerable; ++head) {
                int i = q[head], x = i % e.w, y = i / e.w;
                for (const Player& p : e.players) {
                    if (p.alive && p.team != team && p.energy(BOLT) >= e.R.cost[BOLT] &&
                        cheb(p.x, p.y, x, y) <= e.R.range[BOLT]) {
                        waterVulnerable = true;
                        break;
                    }
                }
                for (int d = 0; d < 4; ++d) {
                    int nx = x + DX[d], ny = y + DY[d];
                    if (!e.inside(nx, ny) || !e.is_water(nx, ny)) continue;
                    int ni = e.idx(nx, ny);
                    if (!vis[static_cast<size_t>(ni)]) {
                        vis[static_cast<size_t>(ni)] = 1;
                        q.push_back(ni);
                    }
                }
            }
        }
        if (waterVulnerable) sc -= (inEnemyRain ? 26.0 : 22.0);
        else sc -= 2.0;
    }
    if (mine.wet > 0) {
        int threat = 0;
        for (const Player& p : e.players) {
            if (!p.alive || p.team == team) continue;
            if ((p.energy(BOLT) >= e.R.cost[BOLT] || p.energy(ICE) >= 1) &&
                cheb(p.x, p.y, mine.x, mine.y) <= e.R.range[BOLT])
                threat = 1;
        }
        if (threat) sc -= (waterVulnerable ? 0.30 : 0.16) * mine.wet;
    }
    // Being pushed into a pit or lava by enemy wind / water / water comp.
    double vuln = 1.0 + lowFrac;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == team) continue;
        int d = cheb(q.x, q.y, mine.x, mine.y);
        if (q.energy(BOLT) >= e.R.chain_cost && d <= e.R.chain_range)
            sc -= ((inWater || inEnemyRain || mine.wet > 0) ? 3.0 : 1.5) * vuln;
        if (mine.pit_safe == 0 && q.energy(WIND) >= 1 && d >= 1) {
            int pw = std::min(q.energy(WIND), e.R.gust_max);
            int r = e.R.gust_radius(pw);
            if (d <= r) {
                int sx = mine.x > q.x ? 1 : mine.x < q.x ? -1 : 0;
                int sy = mine.y > q.y ? 1 : mine.y < q.y ? -1 : 0;
                int cx = mine.x, cy = mine.y;
                for (int k = 0; k < r + 1 - d; ++k) {
                    cx += sx; cy += sy;
                    if (!e.inside(cx, cy)) break;
                    const Cell& cc = e.cell(cx, cy);
                    if (cc.t == PIT) { sc -= 7.0 * vuln; break; }
                    if (cc.t == MAGMA) { sc -= 3.5 * vuln; break; }
                    if (!e.passable(cx, cy)) break;
                    if (e.player_at(cx, cy) >= 0) break;
                }
            }
        }
        if (q.energy(WATER) >= e.R.jet_cost) {
            int ld = -1;
            if (q.x == mine.x) ld = mine.y < q.y ? 0 : 2;
            else if (q.y == mine.y) ld = mine.x > q.x ? 1 : 3;
            if (ld >= 0) {
                int dist = std::abs(mine.x - q.x) + std::abs(mine.y - q.y);
                bool clear = dist >= 1 && dist <= e.R.jet_range;
                for (int k = 1; k < dist && clear; ++k) {
                    int cx = q.x + DX[ld] * k, cy = q.y + DY[ld] * k;
                    if (e.stops_beam(cx, cy)) clear = false;
                }
                if (clear) {
                    int cx = mine.x, cy = mine.y;
                    for (int k = 0; k < e.R.jet_push; ++k) {
                        cx += DX[ld]; cy += DY[ld];
                        if (!e.inside(cx, cy)) break;
                        const Cell& cc = e.cell(cx, cy);
                        if (cc.t == PIT) { sc -= (mine.pit_safe == 0 ? 6.0 : 3.0) * vuln; break; }
                        if (cc.t == MAGMA) { sc -= 3.0 * vuln; break; }
                        if (!e.passable(cx, cy) || cc.wall > 0) break;
                        if (e.player_at(cx, cy) >= 0) break;
                    }
                }
            }
        }
    }
    (void)any_enemy_near;
    (void)nteams;
    return sc;
}

struct Cand {
    Value act;
    double bonus = 0.0;
};

struct AimTarget {
    int x, y;
};

std::pair<int, int> predict_pos(const Engine& e, const Player& p, int ticks) {
    if (p.stun > 0 || p.root > 0 || p.chan_el >= 0 || p.charging) return {p.x, p.y};
    int d = H.dir[p.seat];
    if (d < 0) return {p.x, p.y};
    int x = p.x, y = p.y;
    int delay = std::max(0, p.move_cd - 1);
    for (int k = delay; k <= ticks; k += 3) {
        int nx = x + DX[d], ny = y + DY[d];
        if (!e.passable(nx, ny)) break;
        if (e.player_at(nx, ny) >= 0 && !(nx == p.x && ny == p.y)) break;
        x = nx;
        y = ny;
    }
    return {x, y};
}

std::vector<Cand> gen_candidates(const Engine& e, int me) {
    std::vector<Cand> out;
    std::unordered_set<std::string> seen;
    auto add = [&](const Value& a, double bonus = 0.0) {
        std::string key = ej::dump(a);
        if (seen.insert(key).second) out.push_back({a, bonus});
    };
    const Player& p = e.players[static_cast<size_t>(me)];
    const Rules& R = e.R;
    if (!p.alive) return out;
    add(player::idle());

    int n = static_cast<int>(e.players.size());
    std::vector<const Player*> enemies;
    for (int i = 0; i < n; ++i) {
        const Player& q = e.players[static_cast<size_t>(i)];
        if (q.alive && q.team != p.team) enemies.push_back(&q);
    }

    // Draws (strongly favour acquiring a missing BOLT/WATER core).
    for (int el = 0; el < EL_COUNT; ++el) {
        if (p.energy(el) >= R.energy_cap || !e.source_near(el, p.x, p.y)) continue;
        double bonus = 0.0;
        if (p.find_slot(el) < 0 && (el == BOLT || el == WATER)) bonus += 1.2;
        add(player::draw(el), bonus);
    }

    // Charge spear.
    if (!p.charging && p.energy(BOLT) >= R.spear_cost) add(player::charge());

    // Moves.
    if (std::max(p.move_cd, p.root) <= 2) {
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            if (e.player_at(nx, ny) >= 0) continue;
            add(player::move(d));
        }
    }

    // Steer own tornado (ignores cooldown).
    bool own_tornado = false;
    for (const Tornado& t : e.tornadoes)
        if (t.owner == me) own_tornado = true;
    if (own_tornado && p.energy(WIND) >= R.steer_cost) {
        for (int d = 0; d < 4; ++d) add(player::steer(d));
    }

    int cd_eff = std::max(0, p.cd - 1);
    if (cd_eff > 0) return out;

    int fire = p.energy(FIRE), water = p.energy(WATER), bolt = p.energy(BOLT);
    int ice = p.energy(ICE), wind = p.energy(WIND);

    // Flame / jet: every direction.
    if (fire >= R.flame_cost)
        for (int d = 0; d < 4; ++d) add(player::flame(d));
    if (water >= R.jet_cost)
        for (int d = 0; d < 4; ++d) add(player::jet(d));

    // Shield, with a bonus when a threatening enemy stands in that direction.
    if (ice >= R.cost[ICE]) {
        for (int d = 0; d < 4; ++d) {
            if (e.shield_cells(p.x, p.y, d).empty()) continue;
            double bonus = 0.0;
            for (const Player* q : enemies) {
                int ldist = 0, ld = -1;
                if (q->x == p.x) ld = q->y < p.y ? 0 : 2;
                else if (q->y == p.y) ld = q->x > p.x ? 1 : 3;
                if (ld != d) continue;
                ldist = std::abs(q->x - p.x) + std::abs(q->y - p.y);
                bool clear = true;
                for (int k = 1; k < ldist && clear; ++k) {
                    int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                    if (e.stops_beam(cx, cy)) clear = false;
                }
                if (!clear) continue;
                bool ready = q->cd <= 1;
                if (q->charging && q->charge >= R.spear_min && ready && ldist <= R.spear_range(q->charge))
                    bonus += 6.0;
                if (ready && q->energy(WATER) >= R.jet_cost && ldist <= R.jet_range) bonus += 3.0;
                if (ready && q->energy(FIRE) >= R.flame_cost && ldist <= R.flame_range) bonus += 4.0;
            }
            // Also check whether any wall cell lies on an enemy spear's diagonal line to us.
            for (const Player* q : enemies) {
                if (!q->charging || q->charge < R.spear_min || q->cd > 1) continue;
                int n = cheb(q->x, q->y, p.x, p.y);
                if (n < 1 || n > R.spear_range(q->charge)) continue;
                bool hitWall = false;
                for (int idx : e.shield_cells(p.x, p.y, d)) {
                    int sx = idx % e.w, sy = idx / e.w;
                    for (int k = 1; k <= n && !hitWall; ++k) {
                        int lx = q->x + rdiv(k * (p.x - q->x), n);
                        int ly = q->y + rdiv(k * (p.y - q->y), n);
                        if (lx == sx && ly == sy) hitWall = true;
                    }
                    if (hitWall) break;
                }
                if (hitWall) {
                    bonus += 7.0;
                    break;
                }
            }
            for (const Tornado& t : e.tornadoes) {
                if (e.players[static_cast<size_t>(t.owner)].team == p.team) continue;
                for (int idx : e.shield_cells(p.x, p.y, d)) {
                    int sx = idx % e.w, sy = idx / e.w;
                    if (cheb(sx, sy, t.x, t.y) <= 1) {
                        bonus += 4.0;
                        break;
                    }
                }
            }
            if (p.root > 0) bonus += 1.5;
            add(player::shield(d), std::min(bonus, 12.0));
        }
    }

    // Gust.
    if (wind >= 1) {
        int mx = std::min(wind, R.gust_max);
        for (int pw = 1; pw <= mx; ++pw) add(player::gust(pw));
    }

    // Chain lightning.
    if (bolt >= R.chain_cost) {
        for (const Player* q : enemies) {
            if (cheb(p.x, p.y, q->x, q->y) <= R.chain_range) add(player::chain(q->seat));
        }
    }

    // Freeze: only when close enough to follow up or target already wet/disabled.
    if (ice >= 1) {
        for (const Player* q : enemies) {
            int ex = q->x, ey = q->y;
            int dq = cheb(p.x, p.y, ex, ey);
            if (dq > R.range[ICE]) continue;
            if (!(dq <= 4 || q->wet > 0 || q->stun > 0 || q->root > 0 || q->charging)) continue;
            bool waterCell = e.is_water(ex, ey);
            if (!waterCell) {
                add(player::freeze(ex, ey, 1));
            } else {
                int pws[4] = {1, std::min(2, ice), std::min(3, ice), std::min(4, ice)};
                for (int k = 0; k < 4; ++k) {
                    int pw = pws[k];
                    if (pw < 1 || pw > ice) continue;
                    add(player::freeze(ex, ey, pw));
                }
            }
        }
        // Freeze a water ball in flight (turn it into our ice ball).
        for (const Shot& s : e.shots) {
            if (s.skill != SK_WATERBALL) continue;
            auto [bx, by] = e.ball_at(s, e.tick);
            if (cheb(p.x, p.y, bx, by) <= R.range[ICE]) add(player::freeze(bx, by, 1));
        }
    }

    // Aimed / placed skills.
    for (const Player* q : enemies) {
        int ex = q->x, ey = q->y;
        int dme = cheb(p.x, p.y, ex, ey);

        // Fireball.
        if (fire >= R.cost[FIRE] && dme <= R.range[FIRE]) {
            int flight = std::max(1, dme);
            add(player::fireball(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (cheb(p.x, p.y, lx, ly) <= R.range[FIRE] && (lx != ex || ly != ey))
                add(player::fireball(lx, ly));
        }
        // Waterball.
        if (water >= R.cost[WATER] && dme <= R.range[WATER]) {
            int flight = std::max(1, dme);
            add(player::waterball(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (cheb(p.x, p.y, lx, ly) <= R.range[WATER] && (lx != ex || ly != ey))
                add(player::waterball(lx, ly));
        }
        // Rain.
        if (water >= R.rain_cost && dme <= R.rain_range) {
            add(player::rain(ex, ey));
        }
        // Strike (water targets handled below with self-zap risk accounting).
        if (bolt >= R.cost[BOLT] && dme <= R.range[BOLT]) {
            if (!e.is_water(ex, ey)) add(player::strike(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, R.bolt_delay);
            if (cheb(p.x, p.y, lx, ly) <= R.range[BOLT] && (lx != ex || ly != ey) && !e.is_water(lx, ly))
                add(player::strike(lx, ly));
        }
        // Tornado.
        if (wind >= R.cost[WIND] && dme <= R.range[WIND] && e.passable(ex, ey)) {
            add(player::tornado(ex, ey));
            for (int d = 0; d < 4; ++d) {
                int nx = ex + DX[d], ny = ey + DY[d];
                if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
                if (cheb(p.x, p.y, nx, ny) > R.range[WIND]) continue;
                const Cell& c = e.cell(nx, ny);
                if (e.is_water(nx, ny) || c.t == MAGMA || c.burn > 0) add(player::tornado(nx, ny));
            }
        }
        // Spear throw.
        if (p.charging && p.charge >= R.spear_min && dme <= R.spear_range(p.charge)) {
            int spd = std::max(1, R.spear_speed(p.charge));
            int flight = (dme + spd - 1) / spd;
            add(player::spear(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (!(lx == p.x && ly == p.y) && cheb(p.x, p.y, lx, ly) <= R.spear_range(p.charge) &&
                (lx != ex || ly != ey))
                add(player::spear(lx, ly));
        }
    }

    // Self-douse with waterball/rain if burning.
    if (p.burning > 0) {
        if (water >= R.cost[WATER]) add(player::waterball(p.x, p.y));
        if (water >= R.rain_cost) add(player::rain(p.x, p.y));
    }
    // Rain combo: flood a cell covering one of our pending strike targets (when it lands, the
    // strike hits a water component and zaps everyone in the 3x3 puddle).
    if (water >= R.rain_cost) {
        for (const Shot& s : e.shots) {
            if (s.owner != me || s.skill != SK_STRIKE) continue;
            if (s.t1 < e.tick) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = s.x + dx, ry = s.y + dy;
                    if (!e.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > R.rain_range) continue;
                    add(player::rain(rx, ry));
                }
        }
    }

    // Water strike on water cells near enemies, with a self-zap risk penalty.
    if (bolt >= R.cost[BOLT]) {
        for (const Player* q : enemies) {
            if (!e.is_water(q->x, q->y)) continue;
            if (cheb(p.x, p.y, q->x, q->y) > R.range[BOLT]) continue;
            double risk = 0.0;
            if (p.wet > 0) risk += 12.0;
            if (e.is_water(p.x, p.y)) risk += 30.0;
            if (e.is_water(p.x, p.y) || p.wet > 0) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (e.is_water(p.x + dx, p.y + dy)) risk += 4.0;
            int dTarget = cheb(p.x, p.y, q->x, q->y);
            if (dTarget <= 3) risk += 6.0;
            else if (dTarget <= 5) risk += 3.0;
            for (const Player* en : enemies) {
                if (en->energy(WATER) >= R.jet_cost && cheb(en->x, en->y, p.x, p.y) <= R.range[WATER])
                    risk += 5.0;
            }
            add(player::strike(q->x, q->y), -risk);
        }
    }
    return out;
}

Value choose_action(const player::Game& g) {
    const Engine& e = g.e;
    const int me = g.me;
    const Player& p = e.players[static_cast<size_t>(me)];
    if (!p.alive) return player::idle();
    int stun_eff = std::max(0, p.stun - 1);
    if (stun_eff > 0) return player::idle();

    compute_dist_maps(e);
    update_history(e, me, g.seed);
    // update_history before prediction; compute_dist_maps independent of it
    std::vector<Cand> cands = gen_candidates(e, me);
    if (cands.empty()) return player::idle();

    int n = static_cast<int>(e.players.size());
    const int TURNS = 4;

    const int SC = (n <= 2 ? 5 : 3);
    int myteam = p.team;
    auto rollout = [&](const Value& myAct, int scenario) {
        Engine sim = e;
        std::vector<Value> acts(static_cast<size_t>(n), player::idle());
        for (int t = 0; t < TURNS && !sim.finished; ++t) {
            for (int s = 0; s < n; ++s) {
                if (s == me) acts[static_cast<size_t>(s)] = (t == 0) ? myAct : predict_my_continue(sim, me);
                else acts[static_cast<size_t>(s)] = predict_enemy_action(sim, s, scenario, me, myteam);
            }
            sim.turn(acts);
        }
        return sim;
    };

    std::clock_t t_start = std::clock();
    double base_val[5] = {};
    for (int sc = 0; sc < SC; ++sc) base_val[sc] = eval_state(rollout(player::idle(), sc), me);

    double best = -1e100;
    Value bestAct = player::idle();
    for (const Cand& c : cands) {
        // Leave enough CPU headroom for the 30 ms per-decision budget.
        if (std::clock() - t_start > static_cast<std::clock_t>(0.018 * CLOCKS_PER_SEC)) break;
        double val = c.bonus;
        for (int sc = 0; sc < SC; ++sc) {
            Engine sim = rollout(c.act, sc);
            val += (eval_state(sim, me) - base_val[sc]) / SC;
        }
        if (val > best + 1e-9) {
            best = val;
            bestAct = c.act;
        }
    }
    return bestAct;
}

}  // namespace

elem::Value decide_impl(const player::Game& g) {
    try {
        return choose_action(g);
    } catch (...) {
        return player::idle();
    }
}

}  // namespace r11ns

namespace r2ns {
using namespace elem;
namespace {

const int MAXP = 128;
const int INF = 1000000;

struct Hist {
    uint64_t seed = ~0ull;
    int me = -1;
    int last_tick = -100000;
    int prev_x[MAXP] = {}, prev_y[MAXP] = {};
    int dir[MAXP] = {};
    bool have[MAXP] = {};
};
Hist H;

struct DistMaps {
    std::vector<int> center;
    std::vector<int> ringSafe;
    std::vector<int> src[EL_COUNT];
};
DistMaps DM;

void bfs(const Engine& e, std::vector<int>& dist, const std::vector<int>& starts) {
    const int n = e.w * e.h;
    dist.assign(static_cast<size_t>(n), INF);
    std::vector<int> q;
    q.reserve(static_cast<size_t>(n));
    for (int s : starts) {
        if (s < 0 || s >= n) continue;
        int x = s % e.w, y = s / e.w;
        if (!e.passable(x, y)) continue;
        if (dist[static_cast<size_t>(s)] == 0) continue;
        dist[static_cast<size_t>(s)] = 0;
        q.push_back(s);
    }
    for (size_t head = 0; head < q.size(); ++head) {
        int i = q[head], x = i % e.w, y = i / e.w;
        int nd = dist[static_cast<size_t>(i)] + 1;
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            int ni = e.idx(nx, ny);
            if (dist[static_cast<size_t>(ni)] <= nd) continue;
            dist[static_cast<size_t>(ni)] = nd;
            q.push_back(ni);
        }
    }
}

void compute_dist_maps(const Engine& e) {
    DM.center.clear();
    DM.ringSafe.clear();
    for (int el = 0; el < EL_COUNT; ++el) DM.src[el].clear();
    std::vector<int> starts;
    int ox = e.orb_x(), oy = e.orb_y();
    if (e.inside(ox, oy)) starts.push_back(e.idx(ox, oy));
    bfs(e, DM.center, starts);
    for (int el = 0; el < EL_COUNT; ++el) {
        starts.clear();
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.passable(x, y) && e.source_near(el, x, y)) starts.push_back(e.idx(x, y));
        bfs(e, DM.src[el], starts);
    }
    starts.clear();
    if (e.ring_layer <= e.last_ring_layer()) {
        int needLayer = std::min(e.last_ring_layer() + 1, e.ring_layer + 4);
        for (int y = 0; y < e.h; ++y)
            for (int x = 0; x < e.w; ++x)
                if (e.layer_of(x, y) >= needLayer && e.passable(x, y)) starts.push_back(e.idx(x, y));
    }
    bfs(e, DM.ringSafe, starts);
}

void update_history(const Engine& e, int me, uint64_t seed) {
    bool reset = (seed != H.seed || me != H.me || e.tick <= H.last_tick || e.tick == 0);
    if (reset) {
        H.seed = seed;
        H.me = me;
        H.last_tick = -100000;
        for (int i = 0; i < MAXP; ++i) {
            H.dir[i] = -1;
            H.have[i] = false;
        }
    }
    int n = static_cast<int>(e.players.size());
    if (n > MAXP) n = MAXP;
    for (int i = 0; i < n; ++i) {
        const Player& p = e.players[static_cast<size_t>(i)];
        if (H.have[i] && p.alive) {
            int dx = p.x - H.prev_x[i], dy = p.y - H.prev_y[i];
            if (std::abs(dx) + std::abs(dy) == 1) {
                if (dx == 1) H.dir[i] = 1;
                else if (dx == -1) H.dir[i] = 3;
                else if (dy == 1) H.dir[i] = 2;
                else H.dir[i] = 0;
            } else if (std::abs(dx) + std::abs(dy) > 1) {
                H.dir[i] = -1;  // pushed or teleported; don't extrapolate
            } else if (p.move_cd == 0) {
                // Ready to move but did not: the old walking direction is stale.
                H.dir[i] = -1;
            }
            if (p.chan_el >= 0 || p.charging) H.dir[i] = -1;
        } else if (!p.alive) {
            H.dir[i] = -1;
        }
        H.prev_x[i] = p.x;
        H.prev_y[i] = p.y;
        H.have[i] = p.alive;
    }
    H.last_tick = e.tick;
}

bool is_hot_cell(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

int step_towards_cell(const Engine& sim, int x, int y, int tx, int ty) {
    int dx = tx - x, dy = ty - y;
    if (dx == 0 && dy == 0) return -1;
    auto ok = [&](int d) {
        int nx = x + DX[d], ny = y + DY[d];
        return sim.passable(nx, ny) && sim.player_at(nx, ny) < 0;
    };
    if (std::abs(dx) >= std::abs(dy)) {
        if (dx != 0 && ok(dx > 0 ? 1 : 3)) return dx > 0 ? 1 : 3;
        if (dy != 0 && ok(dy > 0 ? 2 : 0)) return dy > 0 ? 2 : 0;
    } else {
        if (dy != 0 && ok(dy > 0 ? 2 : 0)) return dy > 0 ? 2 : 0;
        if (dx != 0 && ok(dx > 0 ? 1 : 3)) return dx > 0 ? 1 : 3;
    }
    return -1;
}

int step_away_from_cell(const Engine& sim, int x, int y, int tx, int ty) {
    int bestd = -1, best = -1;
    for (int d = 0; d < 4; ++d) {
        int nx = x + DX[d], ny = y + DY[d];
        if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
        int dist = cheb(nx, ny, tx, ty);
        if (dist > best) {
            best = dist;
            bestd = d;
        }
    }
    return bestd;
}

// scenario 0: stay; 1: keep last observed direction; 2: walk greedily towards me;
// 3: flee me; 4: sideways.
Value predict_enemy_action(const Engine& sim, int seat, int scenario, int me, int myteam) {
    const Player& p = sim.players[static_cast<size_t>(seat)];
    if (!p.alive) return player::idle();
    if (p.stun > 1) return player::idle();
    // Model the same-tick strike + rain water combo: at the landing tick the rain floods a 3x3
    // around a cell covering the bolt target, turning the strike into a conductive zap.
    if (p.cd <= 1 && p.energy(WATER) >= sim.R.rain_cost) {
        for (const Shot& st : sim.shots) {
            if (st.owner != seat || st.skill != SK_STRIKE) continue;
            if (st.t1 < sim.tick || st.t1 > sim.tick + 1) continue;
            int bx = -1, by = -1, bscore = -100000;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = st.x + dx, ry = st.y + dy;
                    if (!sim.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > sim.R.rain_range) continue;
                    if (cheb(p.x, p.y, rx, ry) <= 1) continue;  // would zap itself
                    int sc = (rx == st.x && ry == st.y) ? 5 : 0;
                    for (const Player& q : sim.players)
                        if (q.alive && q.team != p.team && cheb(q.x, q.y, rx, ry) <= 1) sc += 10;
                    if (sc > bscore) {
                        bscore = sc;
                        bx = rx;
                        by = ry;
                    }
                }
            if (bx >= 0) return player::rain(bx, by);
        }
    }
    if (p.stun > 0 || p.root > 0) return player::idle();
    if (p.chan_el >= 0 || p.charging) return player::idle();
    if (scenario == 0) return player::idle();
    const Player& target = sim.players[static_cast<size_t>(me)];
    if (scenario == 2 && p.team != myteam && target.alive) {
        int d = step_towards_cell(sim, p.x, p.y, target.x, target.y);
        if (d >= 0) return player::move(d);
        return player::idle();
    }
    if (scenario == 3 && p.team != myteam && target.alive) {
        int d = step_away_from_cell(sim, p.x, p.y, target.x, target.y);
        if (d >= 0) return player::move(d);
        return player::idle();
    }
    if (scenario == 4) {
        int d = H.dir[seat] >= 0 ? (H.dir[seat] + 1) % 4 : -1;
        if (d < 0 && p.team != myteam && target.alive) {
            int dx = target.x - p.x, dy = target.y - p.y;
            d = std::abs(dx) >= std::abs(dy) ? (dy >= 0 ? 0 : 2) : (dx >= 0 ? 1 : 3);
        }
        if (d >= 0) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (sim.passable(nx, ny) && sim.player_at(nx, ny) < 0) return player::move(d);
        }
        return player::idle();
    }
    int d = H.dir[seat];
    if (d >= 0) {
        int nx = p.x + DX[d], ny = p.y + DY[d];
        if (sim.passable(nx, ny) && sim.player_at(nx, ny) < 0) return player::move(d);
    } else if (p.team != myteam && target.alive) {
        int ad = step_towards_cell(sim, p.x, p.y, target.x, target.y);
        if (ad >= 0) return player::move(ad);
    }
    return player::idle();
}

Value predict_my_continue(const Engine& sim, int me) {
    const Player& p = sim.players[static_cast<size_t>(me)];
    if (!p.alive) return player::idle();
    if (p.stun > 1) return player::idle();
    bool danger = is_hot_cell(sim, p.x, p.y);
    bool enemyBoltNear = false;
    bool enemyRainHere = false;
    for (const Player& q : sim.players) {
        if (!q.alive || q.team == p.team) continue;
        if (q.energy(BOLT) >= sim.R.cost[BOLT] && cheb(q.x, q.y, p.x, p.y) <= sim.R.range[BOLT] + 2)
            enemyBoltNear = true;
    }
    for (const Rain& r : sim.rains) {
        if (sim.players[static_cast<size_t>(r.owner)].team == p.team) continue;
        if (cheb(p.x, p.y, r.x, r.y) <= sim.R.rain_radius) enemyRainHere = true;
    }
    if (!danger && enemyRainHere && enemyBoltNear) danger = true;
    if (!danger && sim.is_water(p.x, p.y)) {
        for (const Player& q : sim.players)
            if (q.alive && q.team != p.team && q.energy(BOLT) >= sim.R.cost[BOLT] &&
                cheb(q.x, q.y, p.x, p.y) <= sim.R.range[BOLT])
                danger = true;
    }
    if (!danger) {
        for (const Shot& s : sim.shots) {
            const Player& o = sim.players[static_cast<size_t>(s.owner)];
            if (o.team == p.team || s.t1 > sim.tick + 2) continue;
            if (s.skill == SK_STRIKE) {
                bool combo = o.energy(WATER) >= sim.R.rain_cost && cheb(s.x, s.y, p.x, p.y) <= 1;
                if ((s.x == p.x && s.y == p.y) || combo ||
                    (sim.is_water(p.x, p.y) && sim.is_water(s.x, s.y)))
                    danger = true;
            } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, p.x, p.y) <= 1) danger = true;
            else if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.x == p.x && s.y == p.y)
                danger = true;
        }
    }
    if (danger) {
        int bestd = -1;
        double best = -1e9;
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!sim.passable(nx, ny) || sim.player_at(nx, ny) >= 0) continue;
            const Cell& c = sim.cell(nx, ny);
            double v = 0.0;
            if (c.t == MAGMA) v -= 100.0;
            if (c.burn > 0) v -= 40.0;
            if (sim.is_water(nx, ny) && enemyBoltNear) v -= 40.0;
            for (const Rain& r : sim.rains) {
                if (sim.players[static_cast<size_t>(r.owner)].team == p.team) continue;
                if (cheb(nx, ny, r.x, r.y) <= sim.R.rain_radius && enemyBoltNear) v -= 35.0;
            }
            for (const Shot& s : sim.shots) {
                const Player& o = sim.players[static_cast<size_t>(s.owner)];
                if (o.team == p.team || s.t1 > sim.tick + 2) continue;
                if (s.skill == SK_STRIKE) {
                    bool combo = o.energy(WATER) >= sim.R.rain_cost && cheb(s.x, s.y, nx, ny) <= 1;
                    if ((s.x == nx && s.y == ny) || combo ||
                        (sim.is_water(nx, ny) && sim.is_water(s.x, s.y)))
                        v -= 60.0;
                } else if (s.skill == SK_FIREBALL && cheb(s.x, s.y, nx, ny) <= 1) v -= 30.0;
                else if ((s.skill == SK_WATERBALL || s.skill == SK_ICEBALL) && s.x == nx && s.y == ny)
                    v -= 15.0;
            }
            if (v > best) {
                best = v;
                bestd = d;
            }
        }
        if (bestd >= 0) return player::move(bestd);
    }
    // Planned own combo: when our pending strike lands in this decision window, rain on a cell
    // covering its target (if we stay out of the 3x3 puddle and are dry).
    if (p.cd <= 1 && p.energy(WATER) >= sim.R.rain_cost && !sim.is_water(p.x, p.y)) {
        for (const Shot& st : sim.shots) {
            if (st.owner != me || st.skill != SK_STRIKE) continue;
            if (st.t1 < sim.tick || st.t1 > sim.tick + 1) continue;
            int bx = -1, by = -1, bscore = -100000;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = st.x + dx, ry = st.y + dy;
                    if (!sim.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > sim.R.rain_range) continue;
                    if (cheb(p.x, p.y, rx, ry) <= 1) continue;
                    int sc = (rx == st.x && ry == st.y) ? 5 : 0;
                    for (const Player& q : sim.players)
                        if (q.alive && q.team != p.team && cheb(q.x, q.y, rx, ry) <= 1) sc += 10;
                    if (sc > bscore) {
                        bscore = sc;
                        bx = rx;
                        by = ry;
                    }
                }
            if (bx >= 0) return player::rain(bx, by);
        }
    }
    return player::idle();
}

double en_weight(int el) {
    switch (el) {
        case FIRE: return 0.42;
        case WATER: return 0.48;
        case BOLT: return 0.55;
        case ICE: return 0.35;
        case WIND: return 0.46;
        default: return 0.4;
    }
}

// Static evaluation of a state from my team's point of view (absolute value; differences are used).
double eval_state(const Engine& e, int me) {
    const int nteams = e.R.team_count;
    const Player& mine = e.players[static_cast<size_t>(me)];
    const int team = mine.team;
    if (e.finished) {
        std::vector<int> order = e.ranking();
        int n = static_cast<int>(order.size());
        int idx = n - 1;
        for (int i = 0; i < n; ++i)
            if (order[static_cast<size_t>(i)] == team) idx = i;
        bool alive_team = e.team_out[static_cast<size_t>(team)] < 0;
        double place = n > 1 ? 100.0 * (n - 1 - idx) / (n - 1) : 100.0;
        double kills = 0.0;
        for (const Player& p : e.players)
            if (p.team == team) kills += p.kills;
        double sc = n > 1 ? 35.0 * kills * n / (n - 1) : 35.0 * kills;
        double base = alive_team ? 100000.0 : -100000.0;
        return base + 1000.0 * (n - 1 - idx) + 100.0 * (place + sc);
    }
    double sc = 0.0;
    // Determine team's bolt/ice ability for valuing wet enemies.
    int team_bolt = 0, team_ice = 0;
    bool any_enemy_near = false;
    for (const Player& p : e.players) {
        if (!p.alive) continue;
        if (p.team == team) {
            team_bolt = std::max(team_bolt, p.energy(BOLT));
            team_ice = std::max(team_ice, p.energy(ICE));
        }
    }
    double wet_val = 0.0;
    if (team_bolt >= e.R.chain_cost) wet_val = 0.28;
    else if (team_bolt >= e.R.cost[BOLT] || team_ice >= 1) wet_val = 0.14;
    else wet_val = 0.04;

    for (const Player& p : e.players) {
        if (p.team == team) {
            if (p.alive) {
                sc += 1.70 * p.hp;
                for (int i = 0; i < p.nslots; ++i) sc += en_weight(p.slot_el[i]) * p.slot_en[i];
                sc -= 0.60 * p.root + 0.40 * p.stun;
                sc -= 0.75 * p.burning;
            } else {
                sc -= 40000.0;
            }
        } else {
            if (p.alive) {
                sc -= 1.0 * p.hp;
                sc -= 0.09 * p.energy(FIRE) + 0.09 * p.energy(WATER) + 0.12 * p.energy(BOLT) +
                      0.10 * p.energy(ICE) + 0.09 * p.energy(WIND);
                sc += 0.40 * p.root + 0.35 * p.stun;
                sc += 0.55 * p.burning;
                sc += wet_val * p.wet;
            } else {
                sc += 85.0;
            }
        }
    }

    // Tornadoes and rains have effects beyond the rollout horizon.
    for (const Tornado& t : e.tornadoes) {
        int rem = t.end - e.tick;
        if (rem <= 0) continue;
        double base = t.kind == TK_FIRE ? 18.0 : t.kind == TK_STORM ? 20.0 : t.kind == TK_WATER ? 8.0 : 6.0;
        double val = base * std::min(1.0, rem / 60.0);
        int near_own = INF, near_enemy = INF;
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            int d = cheb(p.x, p.y, t.x, t.y);
            if (p.team == team) near_own = std::min(near_own, d);
            else near_enemy = std::min(near_enemy, d);
        }
        if (e.players[static_cast<size_t>(t.owner)].team == team) {
            double prox = near_enemy <= 2 ? 1.0 : near_enemy <= 5 ? 0.65 : 0.25;
            sc += val * prox;
        } else {
            double prox = near_own <= 2 ? 1.0 : near_own <= 5 ? 0.65 : 0.25;
            sc -= val * prox;
        }
    }
    for (const Rain& r : e.rains) {
        int rem = r.end - e.tick;
        if (rem <= 0) continue;
        double val = 2.5 * std::min(1.0, rem / 50.0);
        int near_own = INF, near_enemy = INF;
        for (const Player& p : e.players) {
            if (!p.alive) continue;
            int d = cheb(p.x, p.y, r.x, r.y);
            if (p.team == team) near_own = std::min(near_own, d);
            else near_enemy = std::min(near_enemy, d);
        }
        if (e.players[static_cast<size_t>(r.owner)].team == team) {
            if (near_enemy <= 2) val += 3.0;
            sc += val;
        } else {
            if (near_own <= 2) val += 3.0;
            sc -= val;
        }
    }

    // Ice walls near enemies are a small defensive asset.
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            if (e.cell(x, y).wall <= 0) continue;
            int nearE = INF;
            for (const Player& p : e.players)
                if (p.alive && p.team != team) nearE = std::min(nearE, cheb(x, y, p.x, p.y));
            if (nearE <= 4) sc += 0.35;
        }

    if (!mine.alive) return sc;

    // Own positional shaping.
    int myidx = e.idx(mine.x, mine.y);
    int distC = DM.center.empty() ? cheb(mine.x, mine.y, e.orb_x(), e.orb_y())
                                  : DM.center[static_cast<size_t>(myidx)];
    if (distC >= INF) distC = 20;

    int ox = e.orb_x(), oy = e.orb_y();
    if (e.orb_here) {
        sc -= 1.6 * distC;
    } else {
        int until = e.orb_next - e.tick;
        if (until <= 25) sc -= 1.3 * distC;
        else if (until <= 60) sc -= 0.75 * distC;
        else if (until <= 140) sc -= 0.30 * distC;
    }

    // Ring: avoid cells about to become magma and drift center late.
    const Cell& myc = e.cell(mine.x, mine.y);
    if (myc.t == MAGMA) sc -= 8.0;
    else if (myc.burn > 0) sc -= 3.0;
    int layer = e.layer_of(mine.x, mine.y);
    if (layer <= e.last_ring_layer()) {
        int rt = e.ring_tick(layer);
        int left = rt - e.tick;
        if (left <= 0) sc -= 160.0;
        else {
            int need = 3 * cheb(mine.x, mine.y, ox, oy) + 8;
            if (left <= need) sc -= 35.0 * (1.0 - static_cast<double>(left) / need);
        }
    }
    if (!DM.ringSafe.empty() && mine.alive && e.ring_layer <= e.last_ring_layer()) {
        int rd = DM.ringSafe[static_cast<size_t>(e.idx(mine.x, mine.y))];
        if (rd > 0 && rd < INF) {
            int timeLeft = e.ring_tick(e.ring_layer) - e.tick;
            if (timeLeft < 0) timeLeft = 0;
            double urgency = std::max(0.0, std::min(1.0, (70.0 - timeLeft) / 70.0));
            sc -= (40.0 + 35.0 * urgency) * std::min(rd, 12);
            if (timeLeft <= 3 * rd) sc -= 300.0;
        }
    }
    double pressure = std::max(0.0, std::min(1.0, (e.tick - 350.0) / 700.0));
    sc -= pressure * 1.4 * distC;

    // Source attraction when some energy is missing.
    bool want[EL_COUNT] = {};
    bool any_need = false;
    bool channeling = mine.chan_el >= 0;
    for (int i = 0; i < mine.nslots; ++i) {
        int el = mine.slot_el[i], en = mine.slot_en[i];
        if (en < e.R.energy_cap) {
            if (channeling && mine.chan_el != el && en >= 8) continue;
            want[el] = true;
            any_need = true;
        }
    }
    if (mine.nslots < e.R.slot_cap) {
        for (int el = 0; el < EL_COUNT; ++el)
            if (!want[el]) {
                // A free slot makes any missing element worth walking to.
                bool held = false;
                for (int i = 0; i < mine.nslots; ++i)
                    if (mine.slot_el[i] == el) held = true;
                if (!held) want[el] = true;
            }
        any_need = true;
    }
    if (channeling && mine.chan_el >= 0) {
        want[mine.chan_el] = true;
        any_need = true;
    }
    if (any_need) {
        int bestSrc = INF;
        for (int el = 0; el < EL_COUNT; ++el)
            if (want[el] && !DM.src[el].empty())
                bestSrc = std::min(bestSrc, DM.src[el][static_cast<size_t>(myidx)]);
        if (bestSrc < INF) sc -= 0.22 * std::min(bestSrc, 15);
    }

    // Mild attraction toward enemies when we can fight.
    int nearE = INF;
    for (const Player& p : e.players)
        if (p.alive && p.team != team) nearE = std::min(nearE, cheb(p.x, p.y, mine.x, mine.y));
    if (nearE < INF) {
        int off = std::max(mine.energy(FIRE), std::max(mine.energy(WATER), std::max(mine.energy(BOLT),
                    std::max(mine.energy(ICE), mine.energy(WIND)))));
        double w = off >= 4 ? 0.14 : 0.07;
        sc -= w * std::min(nearE, 12);
    }

    double lowFrac = std::max(0.0, std::min(1.0, (45.0 - mine.hp) / 45.0));
    bool inWater = e.is_water(mine.x, mine.y);
    bool inEnemyRain = false;
    for (const Rain& r : e.rains) {
        if (e.players[static_cast<size_t>(r.owner)].team == team) continue;
        if (cheb(mine.x, mine.y, r.x, r.y) <= e.R.rain_radius) inEnemyRain = true;
    }
    bool waterVulnerable = false;
    if (inWater || inEnemyRain) {
        for (const Player& p : e.players) {
            if (!p.alive || p.team == team) continue;
            if (p.energy(BOLT) < e.R.cost[BOLT]) continue;
            if (cheb(p.x, p.y, mine.x, mine.y) <= e.R.range[BOLT] + 2) {
                waterVulnerable = true;
                break;
            }
        }
        // If we stand in a lake/puddle whose connected water reaches within the enemy's strike
        // range, a bolt on any cell of that component zaps us too.
        if (inWater && !waterVulnerable) {
            std::vector<char> vis(static_cast<size_t>(e.w * e.h), 0);
            std::vector<int> q;
            int start = e.idx(mine.x, mine.y);
            vis[static_cast<size_t>(start)] = 1;
            q.push_back(start);
            for (size_t head = 0; head < q.size() && !waterVulnerable; ++head) {
                int i = q[head], x = i % e.w, y = i / e.w;
                for (const Player& p : e.players) {
                    if (p.alive && p.team != team && p.energy(BOLT) >= e.R.cost[BOLT] &&
                        cheb(p.x, p.y, x, y) <= e.R.range[BOLT]) {
                        waterVulnerable = true;
                        break;
                    }
                }
                for (int d = 0; d < 4; ++d) {
                    int nx = x + DX[d], ny = y + DY[d];
                    if (!e.inside(nx, ny) || !e.is_water(nx, ny)) continue;
                    int ni = e.idx(nx, ny);
                    if (!vis[static_cast<size_t>(ni)]) {
                        vis[static_cast<size_t>(ni)] = 1;
                        q.push_back(ni);
                    }
                }
            }
        }
        if (waterVulnerable) sc -= (inEnemyRain ? 26.0 : 22.0);
        else sc -= 2.0;
    }
    if (mine.wet > 0) {
        int threat = 0;
        for (const Player& p : e.players) {
            if (!p.alive || p.team == team) continue;
            if ((p.energy(BOLT) >= e.R.cost[BOLT] || p.energy(ICE) >= 1) &&
                cheb(p.x, p.y, mine.x, mine.y) <= e.R.range[BOLT])
                threat = 1;
        }
        if (threat) sc -= (waterVulnerable ? 0.30 : 0.16) * mine.wet;
    }
    // Being pushed into a pit or lava by enemy wind / water / water comp.
    double vuln = 1.0 + lowFrac;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == team) continue;
        int d = cheb(q.x, q.y, mine.x, mine.y);
        if (q.energy(BOLT) >= e.R.chain_cost && d <= e.R.chain_range)
            sc -= ((inWater || inEnemyRain || mine.wet > 0) ? 3.0 : 1.5) * vuln;
        if (mine.pit_safe == 0 && q.energy(WIND) >= 1 && d >= 1) {
            int pw = std::min(q.energy(WIND), e.R.gust_max);
            int r = e.R.gust_radius(pw);
            if (d <= r) {
                int sx = mine.x > q.x ? 1 : mine.x < q.x ? -1 : 0;
                int sy = mine.y > q.y ? 1 : mine.y < q.y ? -1 : 0;
                int cx = mine.x, cy = mine.y;
                for (int k = 0; k < r + 1 - d; ++k) {
                    cx += sx; cy += sy;
                    if (!e.inside(cx, cy)) break;
                    const Cell& cc = e.cell(cx, cy);
                    if (cc.t == PIT) { sc -= 7.0 * vuln; break; }
                    if (cc.t == MAGMA) { sc -= 3.5 * vuln; break; }
                    if (!e.passable(cx, cy)) break;
                    if (e.player_at(cx, cy) >= 0) break;
                }
            }
        }
        if (q.energy(WATER) >= e.R.jet_cost) {
            int ld = -1;
            if (q.x == mine.x) ld = mine.y < q.y ? 0 : 2;
            else if (q.y == mine.y) ld = mine.x > q.x ? 1 : 3;
            if (ld >= 0) {
                int dist = std::abs(mine.x - q.x) + std::abs(mine.y - q.y);
                bool clear = dist >= 1 && dist <= e.R.jet_range;
                for (int k = 1; k < dist && clear; ++k) {
                    int cx = q.x + DX[ld] * k, cy = q.y + DY[ld] * k;
                    if (e.stops_beam(cx, cy)) clear = false;
                }
                if (clear) {
                    int cx = mine.x, cy = mine.y;
                    for (int k = 0; k < e.R.jet_push; ++k) {
                        cx += DX[ld]; cy += DY[ld];
                        if (!e.inside(cx, cy)) break;
                        const Cell& cc = e.cell(cx, cy);
                        if (cc.t == PIT) { sc -= (mine.pit_safe == 0 ? 6.0 : 3.0) * vuln; break; }
                        if (cc.t == MAGMA) { sc -= 3.0 * vuln; break; }
                        if (!e.passable(cx, cy) || cc.wall > 0) break;
                        if (e.player_at(cx, cy) >= 0) break;
                    }
                }
            }
        }
    }
    (void)any_enemy_near;
    (void)nteams;
    return sc;
}

struct Cand {
    Value act;
    double bonus = 0.0;
};

struct AimTarget {
    int x, y;
};

std::pair<int, int> predict_pos(const Engine& e, const Player& p, int ticks) {
    if (p.stun > 0 || p.root > 0 || p.chan_el >= 0 || p.charging) return {p.x, p.y};
    int d = H.dir[p.seat];
    if (d < 0) return {p.x, p.y};
    int x = p.x, y = p.y;
    int delay = std::max(0, p.move_cd - 1);
    for (int k = delay; k <= ticks; k += 3) {
        int nx = x + DX[d], ny = y + DY[d];
        if (!e.passable(nx, ny)) break;
        if (e.player_at(nx, ny) >= 0 && !(nx == p.x && ny == p.y)) break;
        x = nx;
        y = ny;
    }
    return {x, y};
}

std::vector<Cand> gen_candidates(const Engine& e, int me) {
    std::vector<Cand> out;
    std::unordered_set<std::string> seen;
    auto add = [&](const Value& a, double bonus = 0.0) {
        std::string key = ej::dump(a);
        if (seen.insert(key).second) out.push_back({a, bonus});
    };
    const Player& p = e.players[static_cast<size_t>(me)];
    const Rules& R = e.R;
    if (!p.alive) return out;
    add(player::idle());

    int n = static_cast<int>(e.players.size());
    std::vector<const Player*> enemies;
    for (int i = 0; i < n; ++i) {
        const Player& q = e.players[static_cast<size_t>(i)];
        if (q.alive && q.team != p.team) enemies.push_back(&q);
    }

    // Draws.
    for (int el = 0; el < EL_COUNT; ++el) {
        if (p.energy(el) < R.energy_cap && e.source_near(el, p.x, p.y)) add(player::draw(el));
    }

    // Charge spear.
    if (!p.charging && p.energy(BOLT) >= R.spear_cost) add(player::charge());

    // Moves.
    if (std::max(p.move_cd, p.root) <= 2) {
        for (int d = 0; d < 4; ++d) {
            int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
            if (e.player_at(nx, ny) >= 0) continue;
            add(player::move(d));
        }
    }

    // Steer own tornado (ignores cooldown).
    bool own_tornado = false;
    for (const Tornado& t : e.tornadoes)
        if (t.owner == me) own_tornado = true;
    if (own_tornado && p.energy(WIND) >= R.steer_cost) {
        for (int d = 0; d < 4; ++d) add(player::steer(d));
    }

    int cd_eff = std::max(0, p.cd - 1);
    if (cd_eff > 0) return out;

    int fire = p.energy(FIRE), water = p.energy(WATER), bolt = p.energy(BOLT);
    int ice = p.energy(ICE), wind = p.energy(WIND);

    // Flame / jet: every direction.
    if (fire >= R.flame_cost)
        for (int d = 0; d < 4; ++d) add(player::flame(d));
    if (water >= R.jet_cost)
        for (int d = 0; d < 4; ++d) add(player::jet(d));

    // Shield, with a bonus when a threatening enemy stands in that direction.
    if (ice >= R.cost[ICE]) {
        for (int d = 0; d < 4; ++d) {
            if (e.shield_cells(p.x, p.y, d).empty()) continue;
            double bonus = 0.0;
            for (const Player* q : enemies) {
                int ldist = 0, ld = -1;
                if (q->x == p.x) ld = q->y < p.y ? 0 : 2;
                else if (q->y == p.y) ld = q->x > p.x ? 1 : 3;
                if (ld != d) continue;
                ldist = std::abs(q->x - p.x) + std::abs(q->y - p.y);
                bool clear = true;
                for (int k = 1; k < ldist && clear; ++k) {
                    int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
                    if (e.stops_beam(cx, cy)) clear = false;
                }
                if (!clear) continue;
                bool ready = q->cd <= 1;
                if (q->charging && q->charge >= R.spear_min && ready && ldist <= R.spear_range(q->charge))
                    bonus += 6.0;
                if (ready && q->energy(WATER) >= R.jet_cost && ldist <= R.jet_range) bonus += 3.0;
                if (ready && q->energy(FIRE) >= R.flame_cost && ldist <= R.flame_range) bonus += 4.0;
            }
            // Also check whether any wall cell lies on an enemy spear's diagonal line to us.
            for (const Player* q : enemies) {
                if (!q->charging || q->charge < R.spear_min || q->cd > 1) continue;
                int n = cheb(q->x, q->y, p.x, p.y);
                if (n < 1 || n > R.spear_range(q->charge)) continue;
                bool hitWall = false;
                for (int idx : e.shield_cells(p.x, p.y, d)) {
                    int sx = idx % e.w, sy = idx / e.w;
                    for (int k = 1; k <= n && !hitWall; ++k) {
                        int lx = q->x + rdiv(k * (p.x - q->x), n);
                        int ly = q->y + rdiv(k * (p.y - q->y), n);
                        if (lx == sx && ly == sy) hitWall = true;
                    }
                    if (hitWall) break;
                }
                if (hitWall) {
                    bonus += 7.0;
                    break;
                }
            }
            if (p.root > 0) bonus += 1.5;
            add(player::shield(d), std::min(bonus, 12.0));
        }
    }

    // Gust.
    if (wind >= 1) {
        int mx = std::min(wind, R.gust_max);
        for (int pw = 1; pw <= mx; ++pw) add(player::gust(pw));
    }

    // Chain lightning.
    if (bolt >= R.chain_cost) {
        for (const Player* q : enemies) {
            if (cheb(p.x, p.y, q->x, q->y) <= R.chain_range) add(player::chain(q->seat));
        }
    }

    // Freeze.
    if (ice >= 1) {
        for (const Player* q : enemies) {
            int ex = q->x, ey = q->y;
            if (cheb(p.x, p.y, ex, ey) > R.range[ICE]) continue;
            bool waterCell = e.is_water(ex, ey);
            if (!waterCell) {
                add(player::freeze(ex, ey, 1));
            } else {
                int pws[4] = {1, std::min(2, ice), std::min(4, ice), ice};
                for (int k = 0; k < 4; ++k) {
                    int pw = pws[k];
                    if (pw < 1 || pw > ice) continue;
                    add(player::freeze(ex, ey, pw));
                }
            }
        }
        // Freeze a water ball in flight (turn it into our ice ball).
        for (const Shot& s : e.shots) {
            if (s.skill != SK_WATERBALL) continue;
            auto [bx, by] = e.ball_at(s, e.tick);
            if (cheb(p.x, p.y, bx, by) <= R.range[ICE]) add(player::freeze(bx, by, 1));
        }
    }

    // Aimed / placed skills.
    for (const Player* q : enemies) {
        int ex = q->x, ey = q->y;
        int dme = cheb(p.x, p.y, ex, ey);

        // Fireball.
        if (fire >= R.cost[FIRE] && dme <= R.range[FIRE]) {
            int flight = std::max(1, dme);
            add(player::fireball(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (cheb(p.x, p.y, lx, ly) <= R.range[FIRE] && (lx != ex || ly != ey))
                add(player::fireball(lx, ly));
        }
        // Waterball.
        if (water >= R.cost[WATER] && dme <= R.range[WATER]) {
            int flight = std::max(1, dme);
            add(player::waterball(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (cheb(p.x, p.y, lx, ly) <= R.range[WATER] && (lx != ex || ly != ey))
                add(player::waterball(lx, ly));
        }
        // Rain.
        if (water >= R.rain_cost && dme <= R.rain_range) {
            add(player::rain(ex, ey));
        }
        // Strike (water targets handled below with self-zap risk accounting).
        if (bolt >= R.cost[BOLT] && dme <= R.range[BOLT]) {
            if (!e.is_water(ex, ey)) add(player::strike(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, R.bolt_delay);
            if (cheb(p.x, p.y, lx, ly) <= R.range[BOLT] && (lx != ex || ly != ey) && !e.is_water(lx, ly))
                add(player::strike(lx, ly));
        }
        // Tornado.
        if (wind >= R.cost[WIND] && dme <= R.range[WIND] && e.passable(ex, ey)) {
            add(player::tornado(ex, ey));
            for (int d = 0; d < 4; ++d) {
                int nx = ex + DX[d], ny = ey + DY[d];
                if (!e.inside(nx, ny) || !e.passable(nx, ny)) continue;
                if (cheb(p.x, p.y, nx, ny) > R.range[WIND]) continue;
                const Cell& c = e.cell(nx, ny);
                if (e.is_water(nx, ny) || c.t == MAGMA || c.burn > 0) add(player::tornado(nx, ny));
            }
        }
        // Spear throw.
        if (p.charging && p.charge >= R.spear_min && dme <= R.spear_range(p.charge)) {
            int spd = std::max(1, R.spear_speed(p.charge));
            int flight = (dme + spd - 1) / spd;
            add(player::spear(ex, ey));
            auto [lx, ly] = predict_pos(e, *q, flight);
            if (!(lx == p.x && ly == p.y) && cheb(p.x, p.y, lx, ly) <= R.spear_range(p.charge) &&
                (lx != ex || ly != ey))
                add(player::spear(lx, ly));
        }
    }

    // Self-douse with waterball/rain if burning.
    if (p.burning > 0) {
        if (water >= R.cost[WATER]) add(player::waterball(p.x, p.y));
        if (water >= R.rain_cost) add(player::rain(p.x, p.y));
    }
    // Rain combo: flood a cell covering one of our pending strike targets (when it lands, the
    // strike hits a water component and zaps everyone in the 3x3 puddle).
    if (water >= R.rain_cost) {
        for (const Shot& s : e.shots) {
            if (s.owner != me || s.skill != SK_STRIKE) continue;
            if (s.t1 < e.tick) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int rx = s.x + dx, ry = s.y + dy;
                    if (!e.inside(rx, ry)) continue;
                    if (cheb(p.x, p.y, rx, ry) > R.rain_range) continue;
                    add(player::rain(rx, ry));
                }
        }
    }

    // Water strike on water cells near enemies, with a self-zap risk penalty.
    if (bolt >= R.cost[BOLT]) {
        for (const Player* q : enemies) {
            if (!e.is_water(q->x, q->y)) continue;
            if (cheb(p.x, p.y, q->x, q->y) > R.range[BOLT]) continue;
            double risk = 0.0;
            if (p.wet > 0) risk += 12.0;
            if (e.is_water(p.x, p.y)) risk += 30.0;
            if (e.is_water(p.x, p.y) || p.wet > 0) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (e.is_water(p.x + dx, p.y + dy)) risk += 4.0;
            int dTarget = cheb(p.x, p.y, q->x, q->y);
            if (dTarget <= 3) risk += 6.0;
            else if (dTarget <= 5) risk += 3.0;
            for (const Player* en : enemies) {
                if (en->energy(WATER) >= R.jet_cost && cheb(en->x, en->y, p.x, p.y) <= R.range[WATER])
                    risk += 5.0;
            }
            add(player::strike(q->x, q->y), -risk);
        }
    }
    return out;
}

Value choose_action(const player::Game& g) {
    const Engine& e = g.e;
    const int me = g.me;
    const Player& p = e.players[static_cast<size_t>(me)];
    if (!p.alive) return player::idle();
    int stun_eff = std::max(0, p.stun - 1);
    if (stun_eff > 0) return player::idle();

    compute_dist_maps(e);
    update_history(e, me, g.seed);
    // update_history before prediction; compute_dist_maps independent of it
    std::vector<Cand> cands = gen_candidates(e, me);
    if (cands.empty()) return player::idle();

    int n = static_cast<int>(e.players.size());
    const int TURNS = 4;

    const int SC = (n <= 2 ? 5 : 3);
    int myteam = p.team;
    auto rollout = [&](const Value& myAct, int scenario) {
        Engine sim = e;
        std::vector<Value> acts(static_cast<size_t>(n), player::idle());
        for (int t = 0; t < TURNS && !sim.finished; ++t) {
            for (int s = 0; s < n; ++s) {
                if (s == me) acts[static_cast<size_t>(s)] = (t == 0) ? myAct : predict_my_continue(sim, me);
                else acts[static_cast<size_t>(s)] = predict_enemy_action(sim, s, scenario, me, myteam);
            }
            sim.turn(acts);
        }
        return sim;
    };

    std::clock_t t_start = std::clock();
    double base_val[5] = {};
    for (int sc = 0; sc < SC; ++sc) base_val[sc] = eval_state(rollout(player::idle(), sc), me);

    double best = -1e100;
    Value bestAct = player::idle();
    for (const Cand& c : cands) {
        // Leave enough CPU headroom for the 30 ms per-decision budget.
        if (std::clock() - t_start > static_cast<std::clock_t>(0.018 * CLOCKS_PER_SEC)) break;
        double val = c.bonus;
        for (int sc = 0; sc < SC; ++sc) {
            Engine sim = rollout(c.act, sc);
            val += (eval_state(sim, me) - base_val[sc]) / SC;
        }
        if (val > best + 1e-9) {
            best = val;
            bestAct = c.act;
        }
    }
    return bestAct;
}

}  // namespace

elem::Value decide_impl(const player::Game& g) {
    try {
        return choose_action(g);
    } catch (...) {
        return player::idle();
    }
}

}  // namespace r2ns

elem::Value decide(const player::Game& g) {
    try {
        if (g.e.players.size() <= 2) return r2ns::decide_impl(g);
        return r11ns::decide_impl(g);
    } catch (...) {
        return player::idle();
    }
}
