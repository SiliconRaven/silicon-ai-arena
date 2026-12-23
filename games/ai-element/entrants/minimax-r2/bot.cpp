// 元素连锁乱斗：每次决策复制引擎，把候选招式逐个往后推演几个决策，用估值函数挑最好的。
// 招式之间的连锁（水线导电、冻住水面、把人推进坑）由推演自己算出来，不靠手写规则。
//
// 结构：
//   1. 候选：空动作、四向移动、身边能取的元素、蓄雷枪、操控龙卷风，以及冷却好时对最近几个敌人的
//      火球/水球/落雷/雷链/冰冻/龙卷风/降雨/风压/水枪/喷火；合不合法交给推演判断。
//   2. 估值：敌人掉血和击杀、自己和队友掉血、能量、离宝珠/源/安全区的距离、坑边和水里、
//      别人水枪喷火直线上的风险、被冻住眩晕的代价。
//   3. 熔岩圈硬规则：身处将被熔岩吞没的层且圈快收时，直接沿最短路往安全格走。
//   4. 落雷躲避：飞行中的敌方落雷，最后站在目标格 3×3 内扣分（对手会在旁边降雨再导电）。
//   5. 冻住/眩晕的加分按距离衰减：够不着的控制不值钱，别在射程边缘原地放冰冻。
//   6. 宝珠权重 3.0/格：捡到就是 +25 血和全元素充满。
//   7. 有雷/火敌人够得着我时，不给原地取元素和蓄力（站着不动就是活靶子）。
#include <algorithm>
#include <chrono>
#include <climits>
#include <tuple>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

constexpr int DEPTH = 3;      // 每个候选往后推几个决策（1 决策 = 2 tick）
constexpr int MAX_CANDS = 72;
constexpr int MAX_FOES = 4;      // 只给最近几个敌人生成招式候选
constexpr double BUDGET_MS = 11.0;

struct Ctx {
    const Engine& e;
    int me = 0, team = 0, n = 0;
    std::vector<int> d_orb, d_src, d_ctr, d_safe;
};

bool hot(const Engine& e, int x, int y) { return e.inside(x, y) && e.burning(e.cell(x, y)); }

// 多源 BFS：能走、不着火的格子上的步数。
void bfs(const Engine& e, const std::vector<int>& starts, std::vector<int>& dist) {
    dist.assign(static_cast<size_t>(e.w * e.h), INT_MAX);
    std::vector<int> q;
    q.reserve(dist.size());
    for (int i : starts)
        if (dist[static_cast<size_t>(i)] != 0) {
            dist[static_cast<size_t>(i)] = 0;
            q.push_back(i);
        }
    for (size_t h = 0; h < q.size(); ++h) {
        const int i = q[h], x = i % e.w, y = i / e.w;
        for (int d = 0; d < 4; ++d) {
            const int nx = x + DX[d], ny = y + DY[d];
            if (!e.passable(nx, ny)) continue;
            const int j = e.idx(nx, ny);
            if (dist[static_cast<size_t>(j)] != INT_MAX) continue;
            if (e.burning(e.cell(nx, ny))) continue;
            dist[static_cast<size_t>(j)] = dist[static_cast<size_t>(i)] + 1;
            q.push_back(j);
        }
    }
}

void build_fields(Ctx& c) {
    const Engine& e = c.e;
    const Player& me = e.players[c.me];
    std::vector<int> orb{e.idx(e.orb_x(), e.orb_y())};
    bfs(e, orb, c.d_orb);
    std::vector<int> ctr;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.layer_of(x, y) >= std::max(2, e.ring_layer + 1) && e.passable(x, y) && !hot(e, x, y))
                ctr.push_back(e.idx(x, y));
    bfs(e, ctr, c.d_ctr);
    std::vector<int> safe;   // 离熔岩圈够远的格子
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.layer_of(x, y) > e.ring_layer + 2 && e.passable(x, y) && !hot(e, x, y))
                safe.push_back(e.idx(x, y));
    bfs(e, safe, c.d_safe);
    std::vector<int> src;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            if (!e.passable(x, y) || hot(e, x, y)) continue;
            for (int el = 0; el < EL_COUNT; ++el) {
                if (me.find_slot(el) < 0 || me.energy(el) >= e.R.energy_cap) continue;
                if (e.source_near(el, x, y)) {
                    src.push_back(e.idx(x, y));
                    break;
                }
            }
        }
    bfs(e, src, c.d_src);
}

int pit_near(const Engine& e, int x, int y) {
    int k = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (e.inside(x + dx, y + dy) && e.cell(x + dx, y + dy).t == PIT) ++k;
    return k;
}

// 从 q 出发朝某个方向，range 格内能不能用光束（喷火/水枪）打到 (tx, ty)；返回方向或 -1。
int beam_dir_to(const Engine& e, const Player& q, int tx, int ty, int range) {
    for (int d = 0; d < 4; ++d)
        for (int k = 1; k <= range; ++k) {
            const int cx = q.x + DX[d] * k, cy = q.y + DY[d] * k;
            if (e.stops_beam(cx, cy)) break;
            if (cx == tx && cy == ty) return d;
        }
    return -1;
}

double evaluate(const Engine& s, const Ctx& c) {
    const Player& me0 = c.e.players[c.me];
    const Player& me = s.players[c.me];
    if (!me.alive) return -1e5;
    double sc = 0;
    int near_enemy = INT_MAX;
    for (int i = 0; i < c.n; ++i) {
        if (i == c.me) continue;
        const Player& a = c.e.players[i];
        const Player& b = s.players[i];
        if (!a.alive) continue;
        const bool ally = a.team == c.team;
        if (!b.alive) {
            sc += ally ? -400.0 : 70.0 + 0.4 * a.hp;
            continue;
        }
        const double dmg = a.hp - b.hp;
        sc += ally ? -1.2 * dmg : dmg * (a.hp < 45 ? 1.5 : 1.0);   // 残血的敌人优先补刀，击杀最值钱
        if (ally) continue;
        // 冻住/眩晕只在够得着的时候值钱：第一轮回放里我在射程边缘反复放 1 点冰冻、原地站着白挨打。
        const double ctl = 3.0 * std::clamp((6 - cheb(me.x, me.y, b.x, b.y)) / 2.0, 0.0, 1.0);
        if (b.stun > 0) sc += ctl;
        if (b.root > 0) sc += ctl;
        if (b.wet > 0) sc += 0.8;
        if (b.burning > 0) sc += 1.0;
        if (s.is_water(b.x, b.y)) sc += 1.5;
        near_enemy = std::min(near_enemy, cheb(me.x, me.y, b.x, b.y));
    }
    // 便宜的风险检查：别站在别人的水枪/喷火直线上；站在水里时别让有雷的敌人够得着。
    for (int i = 0; i < c.n; ++i) {
        if (i == c.me) continue;
        const Player& b = s.players[i];
        if (!b.alive || b.team == c.team || b.cd > 1 || b.stun > 1) continue;
        if (b.energy(WATER) >= s.R.jet_cost && beam_dir_to(s, b, me.x, me.y, s.R.jet_range) >= 0)
            sc -= 3.0;
        else if (b.energy(FIRE) >= s.R.flame_cost && beam_dir_to(s, b, me.x, me.y, s.R.flame_range) >= 0)
            sc -= 3.0;
        if (b.energy(BOLT) >= s.R.cost[BOLT] && s.is_water(me.x, me.y) &&
            cheb(b.x, b.y, me.x, me.y) <= s.R.range[BOLT])
            sc -= 8.0;
    }
    // 飞行中的落雷：对手常在落雷落地前在目标格旁边降雨，3×3 都会变成水再导电。
    // 躲落雷要躲出 3×3，不能只离开目标格。注意要拿决策时刻（c.e）的落雷列表来判断我最后站在哪，
    // 推演结束时的列表里落雷早就落地消失了。
    for (const Shot& sh : c.e.shots) {
        if (sh.skill != SK_STRIKE || sh.owner == c.me) continue;
        if (c.e.players[static_cast<size_t>(sh.owner)].team == c.team) continue;
        if (sh.t1 - c.e.tick > 10) continue;
        const int dd = cheb(me.x, me.y, sh.x, sh.y);
        if (dd == 1) sc -= 14.0;
        else if (dd == 2) sc -= 3.0;
    }
    sc -= 1.4 * (me0.hp - me.hp);
    if (near_enemy <= 1) sc -= 2.5;
    for (int i = 0; i < me.nslots; ++i) sc += 0.45 * std::min(me.slot_en[i], s.R.energy_cap);
    const int id = s.idx(me.x, me.y);
    // 宝珠是数据上最值钱的东西（4 人局 0 颗 23.5 分、1 颗 49.9、2 颗 96.1），第一轮我每局只捡 0.88 颗。
    if (c.d_orb[static_cast<size_t>(id)] != INT_MAX) sc -= 3.0 * c.d_orb[static_cast<size_t>(id)];
    if (c.d_src[static_cast<size_t>(id)] != INT_MAX) sc -= 0.5 * c.d_src[static_cast<size_t>(id)];
    if (c.d_ctr[static_cast<size_t>(id)] != INT_MAX) sc -= 0.35 * c.d_ctr[static_cast<size_t>(id)];
    if (s.ring_layer <= s.last_ring_layer()) {
        const int lay = s.layer_of(me.x, me.y);
        if (lay <= s.ring_layer) {
            const int left = s.ring_tick(s.ring_layer) - s.tick;
            sc -= left <= 24 ? 16.0 : 5.0;
        }
        sc -= 1.5 * std::max(0, s.ring_layer + 6 - lay);   // 一直往里靠，别等圈收到脚下
    }
    sc -= 2.0 * pit_near(s, me.x, me.y);   // 坑边容易被水枪/风压推进去（掉坑 50 伤害）
    if (s.is_water(me.x, me.y)) sc -= 1.0;
    return sc;
}

// 直线 (x,y) 出发朝 d 方向，range 格内有没有敌人；返回方向或 -1。
int line_to_enemy(const Engine& e, int me, int d, int range) {
    const Player& p = e.players[me];
    for (int k = 1; k <= range; ++k) {
        const int cx = p.x + DX[d] * k, cy = p.y + DY[d] * k;
        if (e.stops_beam(cx, cy)) return -1;
        const int q = e.player_at(cx, cy);
        if (q >= 0 && q != me && e.players[static_cast<size_t>(q)].team != p.team) return d;
    }
    return -1;
}

// 推演中后续决策的廉价策略：逃出火里、保持取元素/蓄力、冷却好了就继续喷火或水枪。
Value followup(const Engine& s, int me) {
    const Player& p = s.players[me];
    if (!p.alive || p.stun > 1) return player::idle();
    if (p.chan_el >= 0 || p.charging) return player::idle();
    if (hot(s, p.x, p.y) && p.root <= 1) {
        int best = -1, bd = 99;
        for (int d = 0; d < 4; ++d) {
            const int nx = p.x + DX[d], ny = p.y + DY[d];
            if (!s.passable(nx, ny) || s.player_at(nx, ny) >= 0 || hot(s, nx, ny)) continue;
            int danger = 0;
            for (int k = 0; k < 4; ++k)
                if (hot(s, nx + DX[k], ny + DY[k])) ++danger;
            if (danger < bd) {
                bd = danger;
                best = d;
            }
        }
        if (best >= 0) return player::move(best);
    }
    if (p.cd <= 1) {
        for (int d = 0; d < 4; ++d) {
            if (p.energy(WATER) >= s.R.jet_cost && line_to_enemy(s, me, d, s.R.jet_range) >= 0)
                return player::jet(d);
            if (p.energy(FIRE) >= s.R.flame_cost && line_to_enemy(s, me, d, s.R.flame_range) >= 0)
                return player::flame(d);
        }
    }
    return player::idle();
}

double rollout(const Ctx& c, const Value& act) {
    Engine s = c.e;
    std::vector<Value> acts(s.players.size(), Value::make_object());
    acts[c.me] = act;
    for (int k = 0; k < DEPTH && !s.finished; ++k) {
        s.turn(acts);
        acts.assign(s.players.size(), Value::make_object());
        if (k + 1 < DEPTH) acts[c.me] = followup(s, c.me);
    }
    return evaluate(s, c);
}

std::vector<Value> gen(const Ctx& c) {
    const Engine& e = c.e;
    const Player& me = e.players[c.me];
    std::vector<Value> out;
    out.push_back(player::idle());
    for (int d = 0; d < 4; ++d) out.push_back(player::move(d));
    for (int el = 0; el < EL_COUNT; ++el) {
        if (me.energy(el) >= e.R.energy_cap) continue;
        if (me.find_slot(el) < 0 && me.nslots >= e.R.slot_cap) continue;
        if (e.source_near(el, me.x, me.y)) out.push_back(player::draw(el));
    }
    if (!me.charging && me.energy(BOLT) >= 1) out.push_back(player::charge());
    for (const Tornado& t : e.tornadoes)
        if (t.owner == c.me)
            for (int d = 0; d < 4; ++d) out.push_back(player::steer(d));
    if (me.cd > 1) return out;

    const int fire = me.energy(FIRE), water = me.energy(WATER), bolt = me.energy(BOLT);
    const int ice = me.energy(ICE), wind = me.energy(WIND);
    std::vector<std::tuple<int, int, int>> frozen;
    for (int d = 0; d < 4; ++d) {
        if (water >= e.R.jet_cost && line_to_enemy(e, c.me, d, e.R.jet_range) >= 0) out.push_back(player::jet(d));
        if (fire >= e.R.flame_cost && line_to_enemy(e, c.me, d, e.R.flame_range) >= 0) out.push_back(player::flame(d));
    }
    std::vector<const Player*> foes;
    for (const Player& q : e.players)
        if (q.alive && q.team != c.team) foes.push_back(&q);
    std::sort(foes.begin(), foes.end(), [&](const Player* a, const Player* b) {
        return cheb(me.x, me.y, a->x, a->y) < cheb(me.x, me.y, b->x, b->y);
    });
    if (foes.size() > MAX_FOES) foes.resize(MAX_FOES);   // 8 人混战里别让远处的敌人挤掉近处的候选
    for (const Player* qp : foes) {
        const Player& q = *qp;
        const int dist = cheb(me.x, me.y, q.x, q.y);
        const bool held = q.stun > 0 || q.root > 0;
        if (fire >= e.R.cost[FIRE] && dist <= e.R.range[FIRE] && !held) {
            out.push_back(player::fireball(q.x, q.y));
            // 前置一格打会走位的敌人；越出射程的候选会被拒绝、白丢一个决策，所以先量好距离。
            const int lead_x = q.x + (q.x > me.x ? 1 : -1);
            if (cheb(me.x, me.y, lead_x, q.y) <= e.R.range[FIRE]) out.push_back(player::fireball(lead_x, q.y));
        }
        if (water >= e.R.cost[WATER] && dist <= e.R.range[WATER]) out.push_back(player::waterball(q.x, q.y));
        if (bolt >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) out.push_back(player::strike(q.x, q.y));
        if (bolt >= e.R.chain_cost && dist <= e.R.chain_range) out.push_back(player::chain(q.seat));
        if (ice >= 1 && dist <= e.R.range[ICE]) {
            const int ps[3] = {1, std::min(ice, 3), std::min(ice, 6)};
            for (int p : ps) {
                if (p < 1 || std::find(frozen.begin(), frozen.end(), std::make_tuple(q.x, q.y, p)) != frozen.end())
                    continue;
                frozen.emplace_back(q.x, q.y, p);
                out.push_back(player::freeze(q.x, q.y, p));
            }
        }
        if (wind >= e.R.cost[WIND] && dist <= e.R.range[WIND] && e.passable(q.x, q.y))
            out.push_back(player::tornado(q.x, q.y));
        if (water >= e.R.rain_cost && dist <= e.R.rain_range) out.push_back(player::rain(q.x, q.y));
        if (wind >= 1 && dist <= e.R.gust_radius(e.R.gust_max)) {
            const int ps[3] = {std::min(wind, 2), std::min(wind, 4), std::min(wind, 6)};
            int last = -1;
            for (int p : ps)
                if (p >= 1 && p != last) {
                    last = p;
                    out.push_back(player::gust(p));
                }
        }
        if (me.charging && me.charge >= e.R.spear_min && dist <= e.R.spear_range(me.charge) && dist >= 1)
            out.push_back(player::spear(q.x, q.y));
    }
    if (out.size() > MAX_CANDS) out.resize(MAX_CANDS);
    return out;
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    if (!me.alive || e.finished || me.stun > 1) return player::idle();
    Ctx c{e, g.me, g.team, static_cast<int>(e.players.size()), {}, {}, {}, {}};
    build_fields(c);
    const std::vector<Value> cands = gen(c);
    const auto t0 = std::chrono::steady_clock::now();
    double best = -1e18;
    size_t bi = 0;
    // 有人能对我落雷/扔火球时，原地取元素或蓄力就是活靶子（第一轮里我常在开局连取 24 tick）。
    bool threatened = false;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == g.team || q.cd > 1 || q.stun > 1) continue;
        const int dd = cheb(q.x, q.y, me.x, me.y);
        if ((q.energy(BOLT) >= e.R.cost[BOLT] && dd <= e.R.range[BOLT]) ||
            (q.energy(FIRE) >= e.R.cost[FIRE] && dd <= e.R.range[FIRE]))
            threatened = true;
    }
    for (size_t i = 0; i < cands.size(); ++i) {
        double sc = rollout(c, cands[i]);
        if (i == 0) sc += 0.05;
        if (threatened && (i == 0 || cands[i].find("draw") || cands[i].find("charge"))) sc -= 6.0;
        if (sc > best) {
            best = sc;
            bi = i;
        }
        if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > BUDGET_MS)
            break;
    }
    // 硬规则：人在即将变成熔岩的层、圈又快收时，直接沿最短路往安全格走，不许原地耗着。
    const int lay = e.layer_of(me.x, me.y);
    if (e.ring_layer <= e.last_ring_layer() && lay <= e.ring_layer + 2 &&
        e.ring_tick(e.ring_layer) - e.tick <= 90 && me.root <= 1 && me.stun <= 1) {
        const int cur = c.d_safe[e.idx(me.x, me.y)];
        if (cur != INT_MAX && cur > 0) {
            int bestd = -1, bd = cur;
            for (int d = 0; d < 4; ++d) {
                const int nx = me.x + DX[d], ny = me.y + DY[d];
                if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) continue;
                const int v = c.d_safe[e.idx(nx, ny)];
                if (v < bd) {
                    bd = v;
                    bestd = d;
                }
            }
            if (bestd >= 0) return player::move(bestd);
        }
    }
    return cands[bi];
}
