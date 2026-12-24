// 元素反应乱斗 · 团队赛 slot1 程序。
// 每次决策复制引擎，逐个候选动作往后推演 3 个决策（6 tick），用估值函数挑最好的一手；
// 招式之间的连锁（水线导电、冻住水面、风把人推进坑、倒塔砸人）由推演自己算出来。
// 团队赛的三处改动：
//   1. 队内信号板：读队友的集火/铺水/冰冻预警并接力，按协议发自己的意图；
//   2. 友伤做成硬约束：推演后凡是让队友掉血、被推、被冻、被晕的候选一律不选（没有安全候选时才退而求其次）；
//   3. 估值里把队友点名集火的目标、队友冰冻预警的碎冰机会算进去。
#include <algorithm>
#include <climits>
#include <tuple>
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

constexpr int DEPTH = 3;  // 每个候选往后推几个决策（1 决策 = 2 tick）
constexpr int MAX_FOES = 6;  // 只给最近几个敌人生成招式候选

// ---- 队内信号：word = kind(4b@20)|target(4b@16)|x(5b@11)|y(5b@6)|aux(3b@3)|stamp(3b@0 = turn&7) ----
int enc(int kind, int target, int x, int y, int aux, int turn) {
    return ((kind & 15) << 20) | ((target & 15) << 16) | ((x & 31) << 11) | ((y & 31) << 6) | ((aux & 7) << 3) |
           (turn & 7);
}

struct Sig {
    int kind = 0, target = -1, x = -1, y = -1, aux = 0;
};

bool decode(int word, int turn, Sig& out) {
    if (word <= 0) return false;
    int kind = (word >> 20) & 15, target = (word >> 16) & 15;
    int x = (word >> 11) & 31, y = (word >> 6) & 31, aux = (word >> 3) & 7;
    const int age = (turn - (word & 7)) & 7;
    if (age < 1 || age > 3 || kind < 1 || kind > 11) {
        // 兼容早期格式 (stamp<<16)|(kind<<8)|target
        const int st = (word >> 16) & 0xFF, k2 = (word >> 8) & 0xFF, t2 = word & 0xFF;
        const int a2 = (turn - st) & 0xFF;
        if (a2 < 1 || a2 > 3 || k2 < 1 || k2 > 11 || t2 > 15) return false;
        kind = k2;
        target = t2;
        x = 31;
        y = 31;
        aux = 0;
    }
    out.kind = kind;
    out.target = target >= 15 ? -1 : target;
    out.x = x > 30 ? -1 : x;
    out.y = y > 30 ? -1 : y;
    out.aux = aux;
    return true;
}

struct Ctx {
    const Engine& e;
    int me = 0, team = 0, n = 0, turn = 0;
    std::vector<int> d_orb, d_side, d_src, d_ctr, d_safe, d_foe;
    double w_orb = 0.0, w_side = 0.0;
    int focus = -1;      // 队友点名的集火目标席位
    int wet_hint = -1;   // 队友说该目标已湿或在水里
    int freeze_cell = -1;
    int freeze_seat = -1;  // 队友冰冻的目标格与目标席位
    int danger_cell = -1;  // 队友预警的范围技落点
    int retreat_cell = -1; // 队友要撤退到的格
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
    bfs(e, {e.idx(e.orb_x(), e.orb_y())}, c.d_orb);
    std::vector<int> side;
    for (const SideOrb& so : e.side_orbs)
        if (so.here || so.next_tick >= 0) side.push_back(e.idx(so.x, so.y));
    if (side.empty()) side.push_back(e.idx(e.orb_x(), e.orb_y()));
    bfs(e, side, c.d_side);
    std::vector<int> ctr;
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x)
            if (e.layer_of(x, y) >= std::max(2, e.ring_layer + 1) && e.passable(x, y) && !hot(e, x, y))
                ctr.push_back(e.idx(x, y));
    bfs(e, ctr, c.d_ctr);
    std::vector<int> safe;  // 离熔岩圈够远的格子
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
    std::vector<int> foes;
    for (const Player& q : e.players)
        if (q.alive && q.team != c.team) foes.push_back(e.idx(q.x, q.y));
    if (foes.empty()) foes.push_back(e.idx(e.orb_x(), e.orb_y()));
    bfs(e, foes, c.d_foe);
    // 宝珠：现在就在场上最值钱；还没出现但赶得上也值得靠过去。
    // 只有宝珠在场、或马上出现且赶得上时才值得为它走位；否则站在中格上等着等于白挨打。
    c.w_orb = 0.0;
    const int steps = c.d_orb[static_cast<size_t>(e.idx(me.x, me.y))];
    if (steps != INT_MAX) {
        if (e.orb_here) {
            c.w_orb = 3.0;
        } else {
            const int eta = e.orb_next - e.tick;
            if (eta >= 0 && eta <= 40 && steps * 3 <= eta + 6) c.w_orb = 1.5;
        }
    }
    for (const SideOrb& so : e.side_orbs)
        if (so.here) c.w_side = 1.2;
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

// 队友里有没有人能在下一手用重击打到 (x, y) 附近（决定冻住值不值）。
bool mate_can_shatter(const Engine& s, const Ctx& c, int x, int y) {
    for (int i = 0; i < c.n; ++i) {
        if (i == c.me) continue;
        const Player& p = s.players[i];
        if (!p.alive || p.team != c.team || p.cd > 1 || p.stun > 1) continue;
        const int dd = cheb(p.x, p.y, x, y);
        if ((p.energy(BOLT) >= s.R.cost[BOLT] && dd <= s.R.range[BOLT]) ||
            (p.energy(FIRE) >= s.R.cost[FIRE] && dd <= s.R.range[FIRE]) ||
            (p.energy(WATER) >= s.R.cost[WATER] && dd <= s.R.range[WATER]))
            return true;
    }
    return false;
}

// 敌人里有没有人能在下一手用重击打到 (x, y) 附近（被冻住时这就是碎冰）。
bool foe_can_shatter(const Engine& s, const Ctx& c, int x, int y) {
    for (int i = 0; i < c.n; ++i) {
        if (i == c.me) continue;
        const Player& p = s.players[i];
        if (!p.alive || p.team == c.team || p.cd > 1 || p.stun > 1) continue;
        const int dd = cheb(p.x, p.y, x, y);
        if ((p.energy(BOLT) >= s.R.cost[BOLT] && dd <= s.R.range[BOLT]) ||
            (p.energy(FIRE) >= s.R.cost[FIRE] && dd <= s.R.range[FIRE]) ||
            (p.energy(WATER) >= s.R.cost[WATER] && dd <= s.R.range[WATER]))
            return true;
    }
    return false;
}

struct Res {
    double score = -1e18;
    double hurt = 0;  // 队友损失：掉血、被推、被冻、被晕
};

double evaluate(const Engine& s, const Ctx& c, double& hurt) {
    const Player& me0 = c.e.players[c.me];
    const Player& me = s.players[c.me];
    hurt = 0;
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
            if (ally) {
                sc -= 250.0;
                hurt += 1000;
            } else {
                sc += 80.0 + 0.4 * a.hp;
            }
            continue;
        }
        const double dmg = a.hp - b.hp;
        if (ally) {
            sc -= 1.5 * dmg;
            hurt += dmg;
            if (b.x != a.x || b.y != a.y) hurt += 5;
            if (b.root > a.root) hurt += 5;
            if (b.stun > a.stun) hurt += 5;
            continue;
        }
        double mult = a.hp < 45 ? 1.5 : 1.0;
        if (i == c.focus) mult *= 1.4;
        if (i == c.wet_hint) mult *= 1.2;
        sc += dmg * mult;
        // 控制只在够得着的时候值钱；冻住值更多，但只有队友（或自己）能接重击时才真的赚。
        const int dd = cheb(me.x, me.y, b.x, b.y);
        const double reach = std::clamp((7 - dd) / 3.0, 0.0, 1.0);
        if (b.stun > a.stun) sc += 3.0 * reach;
        if (b.root > a.root) {
            double v = 4.0 * reach;
            if (mate_can_shatter(s, c, b.x, b.y)) v += 8.0;
            sc += v;
        }
        if (b.wet > a.wet) sc += 1.0;
        if (b.burning > a.burning) sc += 1.2;
        if (s.is_water(b.x, b.y)) sc += 1.2;  // 站在水里：等着被电
        near_enemy = std::min(near_enemy, dd);
    }
    // 便宜的风险检查：别站在别人的水枪/喷火直线上；站在水里时别让有雷的敌人够得着。
    // 残血时把这些风险放大，逼自己往队友和安全格退。
    const double fear = me.hp < 50 ? 1.8 : (me.hp < 75 ? 1.3 : 1.0);
    for (int i = 0; i < c.n; ++i) {
        if (i == c.me) continue;
        const Player& b = s.players[i];
        if (!b.alive || b.team == c.team || b.cd > 1 || b.stun > 1) continue;
        const int dd = cheb(b.x, b.y, me.x, me.y);
        if (b.energy(WATER) >= s.R.jet_cost && beam_dir_to(s, b, me.x, me.y, s.R.jet_range) >= 0)
            sc -= 3.0 * fear;
        else if (b.energy(FIRE) >= s.R.flame_cost && beam_dir_to(s, b, me.x, me.y, s.R.flame_range) >= 0)
            sc -= 3.0 * fear;
        // 站在水里被电是本期最贵的死法（导电 30/24/18 + 麻痹）；干地上躲落雷意义不大，
        // 因为对手的雷枪射程 6+蓄力，躲到 8 格外照样挨打，不如贴上去打。
        if (b.energy(BOLT) >= s.R.cost[BOLT] && dd <= s.R.range[BOLT])
            sc -= (s.is_water(me.x, me.y) ? 10.0 : 3.0) * fear;
        if (b.energy(FIRE) >= s.R.cost[FIRE] && dd <= s.R.range[FIRE]) sc -= 1.5 * fear;
        if (b.energy(WATER) >= s.R.cost[WATER] && dd <= s.R.range[WATER]) sc -= 1.5 * fear;
        if (b.energy(WIND) >= 1 && dd <= s.R.gust_radius(s.R.gust_max)) sc -= 4.0 * fear;
        if (b.energy(ICE) >= 1 && me.wet > 0 && dd <= s.R.range[ICE]) sc -= 2.5 * fear;
    }
    // 飞行中的落雷：对手常在落雷落地前在旁边铺水，3×3 都会变成水再导电。
    for (const Shot& sh : c.e.shots) {
        if (sh.skill != SK_STRIKE || sh.owner == c.me) continue;
        if (c.e.players[static_cast<size_t>(sh.owner)].team == c.team) continue;
        if (sh.t1 - c.e.tick > 10) continue;
        const int dd = cheb(me.x, me.y, sh.x, sh.y);
        if (dd <= 1) sc -= 16.0;
        else if (dd == 2) sc -= 3.0;
    }
    sc -= (me.hp < 60 ? 2.2 : 1.4) * (me0.hp - me.hp);
    if (me.root > me0.root) sc -= 1.5 * (me.root - me0.root);
    if (me.stun > me0.stun) sc -= 1.5 * (me.stun - me0.stun);
    // 被冻住 10 tick：敌人接着一发重击就是 +12 碎冰加一整套输出，能躲就躲。
    if (me.root > 0 && me0.root == 0) sc -= 10.0 + (foe_can_shatter(s, c, me.x, me.y) ? 12.0 : 0.0);
    if (me.burning > me0.burning) sc -= 4.0;  // 身上着火：每 tick 掉血，还会把脚下的草点着
    // 敌多我少又残血：别一个人站在人家堆里（官方练习里我 7 局死 5 局，多半是这么死的）。
    {
        int near_foes = 0, near_mates = 0;
        for (int i = 0; i < c.n; ++i) {
            if (i == c.me || !s.players[i].alive) continue;
            const int dd = cheb(s.players[i].x, s.players[i].y, me.x, me.y);
            if (dd > 5) continue;
            if (s.players[i].team == c.team) ++near_mates;
            else ++near_foes;
        }
        if (near_foes > near_mates && me.hp < 75) sc -= 3.0 * (near_foes - near_mates);
    }
    if (near_enemy <= 1) sc -= 2.5 * fear;
    if (me.hp < 45 && near_enemy <= 3) sc -= 3.0;
    for (int i = 0; i < me.nslots; ++i) sc += 0.45 * std::min(me.slot_en[i], s.R.energy_cap);
    const int id = s.idx(me.x, me.y);
    // 手上有招、cd 也好，却够不着人：往最近的敌人靠（走的是绕开墙和火的最短路）。
    if (c.d_foe[static_cast<size_t>(id)] != INT_MAX) {
        const bool armed = me.energy(BOLT) >= s.R.cost[BOLT] || me.energy(FIRE) >= s.R.cost[FIRE] ||
                           me.energy(WATER) >= s.R.cost[WATER] || me.energy(ICE) >= 3 || me.energy(WIND) >= 4;
        const double k = (armed && me.hp >= 45) ? 1.6 : 0.15;
        sc -= k * std::max(0, c.d_foe[static_cast<size_t>(id)] - 4);
    }
    if (c.d_orb[static_cast<size_t>(id)] != INT_MAX) sc -= c.w_orb * c.d_orb[static_cast<size_t>(id)];
    if (c.d_side[static_cast<size_t>(id)] != INT_MAX) sc -= c.w_side * c.d_side[static_cast<size_t>(id)];
    if (c.d_src[static_cast<size_t>(id)] != INT_MAX) sc -= 0.5 * c.d_src[static_cast<size_t>(id)];
    if (c.d_ctr[static_cast<size_t>(id)] != INT_MAX) sc -= 0.35 * c.d_ctr[static_cast<size_t>(id)];
    if (c.danger_cell == id) sc -= 8.0;
    if (c.retreat_cell == id) sc -= 5.0;
    if (s.ring_layer <= s.last_ring_layer()) {
        const int lay = s.layer_of(me.x, me.y);
        if (lay <= s.ring_layer) {
            const int left = s.ring_tick(s.ring_layer) - s.tick;
            sc -= left <= 24 ? 16.0 : 5.0;
        }
        sc -= 1.5 * std::max(0, s.ring_layer + 6 - lay);  // 一直往里靠，别等圈收到脚下
    }
    if (s.cell(me.x, me.y).t == MAGMA) sc -= 20.0;
    // 火：站在烧着的格子上每 tick 3 点；站在火旁边的草上，6 tick 后就烧过来。
    // 官方练习里我 7 局有 4 局是被地火烧死的，推演只有 6 tick，看不到蔓延。
    {
        const Cell& cc = s.cell(me.x, me.y);
        if (cc.burn > 0) sc -= 8.0;
        else if (cc.t == GRASS && cc.puddle == 0 && cc.ice == 0) {
            for (int k = 0; k < 4; ++k)
                if (hot(s, me.x + DX[k], me.y + DY[k])) {
                    sc -= 4.0;
                    break;
                }
        }
    }
    // 倒塔：被打过或在烧的塔随时会倒（5×3、50 伤害、眩晕 4 tick），四个方向都可能，躲远点。
    for (int ty = 0; ty < s.h; ++ty)
        for (int tx = 0; tx < s.w; ++tx) {
            const Cell& tc = s.cell(tx, ty);
            if (tc.t != TOWER || tc.hp <= 0) continue;
            if (tc.hp >= s.R.tower_hp && tc.burn == 0) continue;
            const int dd = cheb(me.x, me.y, tx, ty);
            if (dd <= 2) sc -= 8.0;
            else if (dd <= 6 && (me.x == tx || me.y == ty || std::abs(me.x - tx) == std::abs(me.y - ty))) sc -= 3.0;
            // 着着火、血又薄：随时会倒，倒向取点火人当时的位置，四个方向都躲。
            if (tc.burn > 0 && tc.hp <= 18) {
                const int ax = std::abs(me.x - tx), ay = std::abs(me.y - ty);
                if (ax <= s.R.tower_fall + 1 && ay <= s.R.tower_fall + 1 && (ax <= 1 || ay <= 1)) sc -= 8.0;
            }
        }
    sc -= 2.0 * pit_near(s, me.x, me.y);  // 坑边容易被水枪/风压推进去（掉坑 50 伤害）
    if (s.is_water(me.x, me.y)) sc -= 3.0;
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

// 塔从来源 (sx,sy) 看向塔 (tx,ty) 的倒向：0N 1E 2S 3W。
int fall_dir(int sx, int sy, int tx, int ty) {
    const int dx = tx - sx, dy = ty - sy;
    if (std::abs(dx) >= std::abs(dy)) return dx >= 0 ? 1 : 3;
    return dy >= 0 ? 2 : 0;
}

// 塔倒下时会不会砸到 (x,y) 附近的敌人（粗算：塔前方 5×3 条带里有没有敌人）。
bool foe_in_fall_zone(const Engine& e, int me, int tx, int ty) {
    const Player& p = e.players[me];
    const int d = fall_dir(p.x, p.y, tx, ty);
    for (int k = 1; k <= e.R.tower_fall; ++k)
        for (int w = -1; w <= 1; ++w) {
            const int cx = tx + DX[d] * k + (DX[d] == 0 ? w : 0), cy = ty + DY[d] * k + (DY[d] == 0 ? w : 0);
            if (!e.inside(cx, cy)) continue;
            const int q = e.player_at(cx, cy);
            if (q >= 0 && e.players[static_cast<size_t>(q)].team != p.team) return true;
        }
    return false;
}

// 推演中后续决策的廉价策略：逃出火里、保持取元素/蓄力、接冰冻预警打碎冰、把残血的塔砸向敌人、喷火/水枪。
Value followup(const Engine& s, const Ctx& c) {
    const int me = c.me;
    const Player& p = s.players[me];
    if (!p.alive || p.stun > 1) return player::idle();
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
        // 冰冻预警：目标格 3×3 里的敌人用重击接碎冰（+12），不用小伤蹭。
        for (const PendingFreeze& f : s.pending_freezes) {
            if (f.due > s.tick + 3) continue;
            for (const Player& q : s.players) {
                if (!q.alive || q.team == p.team || cheb(q.x, q.y, f.x, f.y) > 1) continue;
                const int dd = cheb(p.x, p.y, q.x, q.y);
                if (p.energy(BOLT) >= s.R.cost[BOLT] && dd <= s.R.range[BOLT]) return player::strike(q.x, q.y);
                if (p.energy(FIRE) >= s.R.cost[FIRE] && dd <= s.R.range[FIRE]) return player::fireball(q.x, q.y);
                if (p.energy(WATER) >= s.R.cost[WATER] && dd <= s.R.range[WATER]) return player::waterball(q.x, q.y);
            }
        }
        // 残血的塔：把塔砸向站在倒塌条带里的敌人（50 伤害 + 眩晕 4 tick）。
        for (int y = 0; y < s.h; ++y)
            for (int x = 0; x < s.w; ++x) {
                const Cell& cc = s.cell(x, y);
                if (cc.t != TOWER || cc.hp <= 0 || cc.hp > s.R.fire_hit_damage) continue;
                if (cheb(p.x, p.y, x, y) > s.R.range[FIRE]) continue;
                if (p.energy(FIRE) >= s.R.cost[FIRE] && foe_in_fall_zone(s, me, x, y)) return player::fireball(x, y);
            }
        // 站在水里的敌人：落雷导电（30/24/18 + 麻痹 2 tick），这是本期最稳的一手伤害。
        if (p.energy(BOLT) >= s.R.cost[BOLT]) {
            int bx = -1, by = -1, bd = 99;
            for (const Player& q : s.players) {
                if (!q.alive || q.team == p.team) continue;
                const int dd = cheb(p.x, p.y, q.x, q.y);
                if (dd > s.R.range[BOLT] || dd >= bd || !s.is_water(q.x, q.y)) continue;
                bd = dd;
                bx = q.x;
                by = q.y;
            }
            if (bx >= 0) return player::strike(bx, by);
        }
        // 湿身的敌人：雷链（直击湿身者麻痹）。
        if (p.energy(BOLT) >= s.R.chain_cost) {
            int bs = -1, bd = 99;
            for (const Player& q : s.players) {
                if (!q.alive || q.team == p.team || q.wet <= 0) continue;
                const int dd = cheb(p.x, p.y, q.x, q.y);
                if (dd > s.R.chain_range || dd >= bd) continue;
                bd = dd;
                bs = q.seat;
            }
            if (bs >= 0) return player::chain(bs);
        }
        // 蓄好的雷枪：射程 6 + 蓄力，伤害 4 + 5×蓄力。
        if (p.charging && p.charge >= s.R.spear_min) {
            int bx = -1, by = -1, bd = 99;
            for (const Player& q : s.players) {
                if (!q.alive || q.team == p.team) continue;
                const int dd = cheb(p.x, p.y, q.x, q.y);
                if (dd < 1 || dd > s.R.spear_range(p.charge) || dd >= bd) continue;
                bd = dd;
                bx = q.x;
                by = q.y;
            }
            if (bx >= 0) return player::spear(bx, by);
        }
        // 湿身或站在水里的敌人：1 点冰冻住，下一手（或队友）打碎冰。
        if (p.energy(ICE) >= 1) {
            for (const Player& q : s.players) {
                if (!q.alive || q.team == p.team || q.root > 0 || q.root_safe > 0) continue;
                if (!(q.wet > 3 || s.is_water(q.x, q.y))) continue;
                if (cheb(p.x, p.y, q.x, q.y) > s.R.range[ICE]) continue;
                return player::freeze(q.x, q.y, 1);
            }
        }
        for (int d = 0; d < 4; ++d) {
            if (p.energy(WATER) >= s.R.jet_cost && line_to_enemy(s, me, d, s.R.jet_range) >= 0) return player::jet(d);
            if (p.energy(FIRE) >= s.R.flame_cost && line_to_enemy(s, me, d, s.R.flame_range) >= 0)
                return player::flame(d);
        }
    }
    if (p.chan_el >= 0 || p.charging) return player::idle();
    return player::idle();
}

Res rollout(const Ctx& c, const Value& act) {
    Engine s = c.e;
    std::vector<Value> acts(s.players.size(), Value::make_object());
    acts[c.me] = act;
    Res r;
    for (int k = 0; k < DEPTH && !s.finished; ++k) {
        s.turn(acts);
        acts.assign(s.players.size(), Value::make_object());
        if (k + 1 < DEPTH) acts[c.me] = followup(s, c);
    }
    r.score = evaluate(s, c, r.hurt);
    return r;
}

// 场上火/水/冰越多，每次 turn() 越贵；按局面复杂度压候选数，保证最坏情况也不超预算。
int cand_cap(const Engine& e) {
    int busy = 0;
    for (const Cell& c : e.cells)
        if (c.burn > 0 || c.puddle > 0 || c.ice > 0 || c.wall > 0) ++busy;
    busy += 4 * static_cast<int>(e.shots.size()) + 8 * static_cast<int>(e.tornadoes.size());
    return std::clamp(150 - busy / 5, 80, 150);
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
        if (t.owner == c.me && cheb(me.x, me.y, t.x, t.y) <= e.R.steer_range)
            for (int d = 0; d < 4; ++d) out.push_back(player::steer(d));
    if (me.cd > 1) return out;

    const int fire = me.energy(FIRE), water = me.energy(WATER), bolt = me.energy(BOLT);
    // 冰盾：挡水枪、喷火、雷枪、龙卷风，火球撞墙融化、水球冰球被吸收；冻住时是唯一能自保的一手。
    // 推演里别人站着不动，看不到冰盾挡下东西的好处，所以只在真能挡的时候才立：
    // 被冻住跑不掉、有球正朝我飞、或有人能在下个决策用水枪/喷火打到我的直线上。
    if (me.energy(ICE) >= e.R.cost[ICE]) {
        bool pressed = me.root > 0;
        for (const Shot& sh : e.shots)
            if (sh.owner != c.me && cheb(sh.x, sh.y, me.x, me.y) <= 2) pressed = true;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == c.team || q.cd > 1 || q.stun > 1) continue;
            if (q.energy(WATER) >= e.R.jet_cost && beam_dir_to(e, q, me.x, me.y, e.R.jet_range) >= 0) pressed = true;
            if (q.energy(FIRE) >= e.R.flame_cost && beam_dir_to(e, q, me.x, me.y, e.R.flame_range) >= 0) pressed = true;
        }
        if (pressed)
            for (int d = 0; d < 4; ++d)
                if (!e.shield_cells(me.x, me.y, d).empty()) out.push_back(player::shield(d));
    }
    const int ice = me.energy(ICE), wind = me.energy(WIND);
    for (int d = 0; d < 4; ++d) {
        if (water >= e.R.jet_cost && line_to_enemy(e, c.me, d, e.R.jet_range) >= 0) out.push_back(player::jet(d));
        if (fire >= e.R.flame_cost && line_to_enemy(e, c.me, d, e.R.flame_range) >= 0) out.push_back(player::flame(d));
    }
    std::vector<const Player*> foes;
    for (const Player& q : e.players)
        if (q.alive && q.team != c.team) foes.push_back(&q);
    std::sort(foes.begin(), foes.end(), [&](const Player* a, const Player* b) {
        const int ka = (a->seat == c.focus ? -100 : 0) + (a->seat == c.wet_hint ? -50 : 0) +
                       cheb(me.x, me.y, a->x, a->y);
        const int kb = (b->seat == c.focus ? -100 : 0) + (b->seat == c.wet_hint ? -50 : 0) +
                       cheb(me.x, me.y, b->x, b->y);
        return ka < kb;
    });
    if (foes.size() > MAX_FOES) foes.resize(MAX_FOES);  // 混战里别让远处的敌人挤掉近处的候选
    std::vector<std::tuple<int, int, int>> frozen;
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
        // 冰冻有 3 tick 公开预警、冻住后不能续、解冻还有 15 tick 保护：只在接得上后手时才放。
        // 目标站在水里（3 tick 走不出一格）或队友能接重击打碎冰（+12）才值得。
        // 湿身的人在目标格 3×3 内必被冻住（3 tick 走不出一格），这是本期最稳的控制。
        const bool water_held = e.is_water(q.x, q.y);
        if (ice >= 1 && dist <= e.R.range[ICE] && q.root == 0 && q.root_safe <= 3 &&
            (water_held || q.wet > 3 || q.stun > 0 || mate_can_shatter(e, c, q.x, q.y))) {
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
    // 冰冻预警（任何人的）：目标格 3×3 里的敌人用重击接碎冰。
    for (const PendingFreeze& f : e.pending_freezes) {
        if (f.due - e.tick > 4) continue;
        for (const Player& q : e.players) {
            if (!q.alive || q.team == c.team || cheb(q.x, q.y, f.x, f.y) > 1) continue;
            const int dist = cheb(me.x, me.y, q.x, q.y);
            if (bolt >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) out.push_back(player::strike(q.x, q.y));
            if (fire >= e.R.cost[FIRE] && dist <= e.R.range[FIRE]) out.push_back(player::fireball(q.x, q.y));
            if (water >= e.R.cost[WATER] && dist <= e.R.range[WATER]) out.push_back(player::waterball(q.x, q.y));
        }
    }
    // 倒塔：塔前方 5×3 条带里有敌人时，直接打塔（落雷 30 / 火球 12 / 水球 8）。
    for (int y = 0; y < e.h; ++y)
        for (int x = 0; x < e.w; ++x) {
            const Cell& cc = e.cell(x, y);
            if (cc.t != TOWER || cc.hp <= 0) continue;
            const int dist = cheb(me.x, me.y, x, y);
            if (dist > e.R.range[BOLT] || dist == 0) continue;
            if (!foe_in_fall_zone(e, c.me, x, y)) continue;
            if (bolt >= e.R.cost[BOLT] && dist <= e.R.range[BOLT]) out.push_back(player::strike(x, y));
            if (fire >= e.R.cost[FIRE] && dist <= e.R.range[FIRE]) out.push_back(player::fireball(x, y));
            if (water >= e.R.cost[WATER] && dist <= e.R.range[WATER]) out.push_back(player::waterball(x, y));
        }
    const size_t cap = static_cast<size_t>(cand_cap(e));
    if (out.size() > cap) out.resize(cap);
    return out;
}

void read_signals(const player::Game& g, Ctx& c) {
    const int sz = g.e.R.team_size;
    for (int s = 0; s < sz; ++s) {
        if (s == g.board.my_slot()) continue;
        Sig sg;
        if (!decode(g.board.get(s), g.turn, sg)) continue;
        const int tgt = sg.target;
        const bool tgt_ok = tgt >= 0 && tgt < c.n && g.e.players[static_cast<size_t>(tgt)].alive &&
                            g.e.players[static_cast<size_t>(tgt)].team != c.team;
        switch (sg.kind) {
            case 5:  // 集火
                if (tgt_ok) c.focus = tgt;
                break;
            case 1:  // 已湿/在水里，请接雷
                if (tgt_ok) c.wet_hint = tgt;
                break;
            case 3:  // 冰冻预警
                if (sg.x >= 0 && sg.y >= 0 && g.e.inside(sg.x, sg.y)) c.freeze_cell = g.e.idx(sg.x, sg.y);
                if (tgt_ok) c.freeze_seat = tgt;
                break;
            case 2:  // 范围危险预警
                if (sg.x >= 0 && sg.y >= 0 && g.e.inside(sg.x, sg.y)) c.danger_cell = g.e.idx(sg.x, sg.y);
                break;
            case 7:  // 撤退
                if (sg.x >= 0 && sg.y >= 0 && g.e.inside(sg.x, sg.y)) c.retreat_cell = g.e.idx(sg.x, sg.y);
                break;
            case 6:  // 队友去抢珠：比我近就让给他，别撞格
                if (sg.x >= 0 && sg.y >= 0 && g.e.inside(sg.x, sg.y)) {
                    const Player& me = g.e.players[c.me];
                    const int mine = cheb(me.x, me.y, sg.x, sg.y);
                    for (int i = 0; i < c.n; ++i) {
                        const Player& p = g.e.players[i];
                        if (!p.alive || p.team != c.team || i == c.me) continue;
                        if (cheb(p.x, p.y, sg.x, sg.y) < mine) {
                            c.w_orb *= 0.5;
                            c.w_side *= 0.5;
                            break;
                        }
                    }
                }
                break;
            default:
                break;
        }
    }
}

// 选好动作后按协议发自己的意图（一次只能发一个词，取最重要的）。
void emit_signal(const player::Game& g, const Ctx& c, const Value& act) {
    const Engine& e = g.e;
    const Player& me = g.self();
    const int turn = g.turn & 7;
    const std::string cast = act.find("cast") ? act.get_string("cast") : std::string();
    // 我这一手打的是谁
    int tgt = -1, tx = -1, ty = -1;
    if (!cast.empty()) {
        if (const Value* v = act.find("x")) {
            tx = static_cast<int>(v->num_val);
            ty = static_cast<int>(act.get_int("y", -1));
        }
        if (const Value* v = act.find("target")) tgt = static_cast<int>(v->num_val);
        if (tgt < 0 && tx >= 0) {
            int bd = 2;
            for (const Player& q : e.players) {
                if (!q.alive || q.team == c.team) continue;
                const int dd = cheb(q.x, q.y, tx, ty);
                if (dd <= bd) {
                    bd = dd;
                    tgt = q.seat;
                }
            }
        }
    }
    int kind = 0, aux = 0, x = 31, y = 31;
    if (!cast.empty() && tx >= 0 && e.inside(tx, ty) && e.cell(tx, ty).t == TOWER && e.cell(tx, ty).hp > 0) {
        kind = 4;  // 准备倒塔：先报塔格和倒向，队友躲开前方 5×3
        x = tx;
        y = ty;
        aux = fall_dir(me.x, me.y, tx, ty);
    } else if (cast == "freeze" && tx >= 0) {
        kind = 3;
        x = tx;
        y = ty;
        aux = 1;  // 队友读到这条信号时，due 落在本次决策窗口内
    } else if ((cast == "waterball" || cast == "jet" || cast == "rain") && tgt >= 0) {
        kind = 1;  // 铺水/打湿了，请接雷
        const Player& q = e.players[static_cast<size_t>(tgt)];
        x = q.x;
        y = q.y;
    } else if ((cast == "strike" || cast == "spear") && tx >= 0) {
        kind = 2;  // 落雷/雷枪预警：队友别站在落点
        aux = cast == "strike" ? 0 : 1;
        x = tx;
        y = ty;
    } else if (cast == "tornado" && tx >= 0) {
        kind = 2;
        aux = 4;
        x = tx;
        y = ty;
    } else if (me.hp < 45) {
        kind = 7;  // 残血撤退
        x = me.x;
        y = me.y;
    } else if (me.hp < 70 && e.is_water(me.x, me.y)) {
        kind = 11;  // 这片水别放雷
        x = me.x;
        y = me.y;
    } else if (cast.empty() && act.find("draw")) {
        kind = 9;  // 补元素
        aux = el_from(act.get_string("draw"));
        x = me.x;
        y = me.y;
    } else if (cast.empty() && act.find("move") && e.orb_here &&
               c.d_orb[static_cast<size_t>(e.idx(me.x, me.y))] <= 6) {
        kind = 6;  // 珠在场而且我够得着：去抢珠
        x = e.orb_x();
        y = e.orb_y();
    } else if (tgt >= 0) {
        kind = 5;  // 集火
        const Player& q = e.players[static_cast<size_t>(tgt)];
        x = q.x;
        y = q.y;
    } else if (c.focus >= 0 && e.players[static_cast<size_t>(c.focus)].alive) {
        kind = 5;
        const Player& q = e.players[static_cast<size_t>(c.focus)];
        tgt = q.seat;
        x = q.x;
        y = q.y;
    }
    if (kind == 0) return;
    g.board.set(enc(kind, tgt < 0 ? 15 : tgt, x, y, aux, turn));
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    if (!me.alive || e.finished) return player::idle();
    Ctx c{e, g.me, g.team, static_cast<int>(e.players.size()), g.turn, {}, {}, {}, {}, {}, {}, 0.0, 0.0, -1, -1, -1,
         -1, -1, -1};
    if (me.stun > 1) return player::idle();
    read_signals(g, c);
    build_fields(c);
    const std::vector<Value> cands = gen(c);
    // 有人能对我落雷/扔火球时，原地取元素或蓄力就是活靶子。
    bool threatened = false;
    for (const Player& q : e.players) {
        if (!q.alive || q.team == g.team || q.cd > 1 || q.stun > 1) continue;
        const int dd = cheb(q.x, q.y, me.x, me.y);
        if (dd > 6) continue;
        if ((q.energy(BOLT) >= e.R.cost[BOLT] && dd <= e.R.range[BOLT]) ||
            (q.energy(FIRE) >= e.R.cost[FIRE] && dd <= e.R.range[FIRE]))
            threatened = true;
    }
    int far_foe = 99;
    for (const Player& q : e.players)
        if (q.alive && q.team != g.team) far_foe = std::min(far_foe, cheb(q.x, q.y, me.x, me.y));
    Res best_safe, best_any;
    int bi_safe = -1, bi_any = 0;
    for (size_t i = 0; i < cands.size(); ++i) {
        Res r = rollout(c, cands[i]);
        double sc = r.score;
        if (i == 0) sc += 0.05;
        const bool passive = i == 0 || cands[i].find("draw") || cands[i].find("charge");
        if (threatened && passive) sc -= 6.0;
        // 新开一个槽时优先补能打远的元素（火球 6 格、落雷 7 格、雷枪 6+蓄力），冰和风留到有控制机会再说。
        if (const Value* dv = cands[i].find("draw")) {
            const int el = el_from(cands[i].get_string("draw"));
            if (el >= 0 && me.find_slot(el) < 0 && (el == BOLT || el == FIRE || el == WATER)) sc += 2.0;
        }
        // 敌人在射程外：蓄雷枪（射程 6+蓄力、伤害 4+5×蓄力，每点雷 5.5 伤害）是唯一能反打的手。
        // 推演只有 6 tick，看不到蓄力兑现，所以这里按雷量和目标距离直接给分。
        if (cands[i].find("charge") && far_foe >= 5 && far_foe <= 14 && me.energy(BOLT) >= 4)
            sc += 3.0 + 0.7 * std::min(me.energy(BOLT), 8);
        // 正在蓄力：别乱动打断它（移动、取元素都会让已花的雷作废）。
        if (me.charging && me.charge >= e.R.spear_min && (i == 0 || cands[i].find("charge"))) sc += 4.0;
        if (r.hurt <= 0 && sc > best_safe.score) {
            best_safe = r;
            bi_safe = static_cast<int>(i);
        }
        if (sc > best_any.score) {
            best_any = r;
            bi_any = static_cast<int>(i);
        }
    }
    int bi = bi_safe >= 0 ? bi_safe : bi_any;
    // 硬规则：人在即将变成熔岩的层、圈又快收时，直接沿最短路往安全格走，不许原地耗着。
    const int lay = e.layer_of(me.x, me.y);
    if (e.ring_layer <= e.last_ring_layer() && lay <= e.ring_layer + 2 &&
        e.ring_tick(e.ring_layer) - e.tick <= 90 && me.root <= 1) {
        const int cur = c.d_safe[static_cast<size_t>(e.idx(me.x, me.y))];
        if (cur != INT_MAX && cur > 0) {
            int bestd = -1, bd = cur;
            for (int d = 0; d < 4; ++d) {
                const int nx = me.x + DX[d], ny = me.y + DY[d];
                if (!e.passable(nx, ny) || e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) continue;
                const int v = c.d_safe[static_cast<size_t>(e.idx(nx, ny))];
                if (v < bd) {
                    bd = v;
                    bestd = d;
                }
            }
            if (bestd >= 0) {
                Value act = player::move(bestd);
                emit_signal(g, c, act);
                return act;
            }
        }
    }
    Value act = cands[static_cast<size_t>(bi)];
    emit_signal(g, c, act);
    return act;
}
