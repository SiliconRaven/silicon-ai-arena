// Starter program for AI Element Arena. Rewrite decide() as you like; keep the include.
// It walks towards the nearest enemy, sprays fire at an enemy in a straight line within flame range, throws
// fireballs in range, refills fire at the nearest source and steps out of fire.
#include <vector>

#include "player.hpp"

using namespace elem;

namespace {

bool hot(const Engine& e, int x, int y) {
    const Cell& c = e.cell(x, y);
    return c.t == MAGMA || c.burn > 0;
}

// First step of a shortest 4-neighbour path to a cell where goal(x, y) holds, around players and fire. -1 if none.
template <class Goal>
int first_step(const Engine& e, int sx, int sy, Goal goal) {
    std::vector<int> first(e.cells.size(), -2);
    std::vector<int> queue{e.idx(sx, sy)};
    first[static_cast<size_t>(e.idx(sx, sy))] = -1;
    for (size_t head = 0; head < queue.size(); ++head) {
        int i = queue[head], x = i % e.w, y = i / e.w;
        if (head > 0 && goal(x, y)) return first[static_cast<size_t>(i)];
        for (int d = 0; d < 4; ++d) {
            int nx = x + DX[d], ny = y + DY[d];
            if (!e.passable(nx, ny) || first[static_cast<size_t>(e.idx(nx, ny))] != -2) continue;
            if (e.player_at(nx, ny) >= 0 || hot(e, nx, ny)) continue;
            first[static_cast<size_t>(e.idx(nx, ny))] = head == 0 ? d : first[static_cast<size_t>(i)];
            queue.push_back(e.idx(nx, ny));
        }
    }
    return -1;
}

// Direction (0 N, 1 E, 2 S, 3 W) in which (tx, ty) lies on a straight line from (x, y) within `range` cells and
// no wall stands in between, or -1.
int line_dir(const Engine& e, int x, int y, int tx, int ty, int range) {
    for (int d = 0; d < 4; ++d)
        for (int k = 1; k <= range; ++k) {
            int cx = x + DX[d] * k, cy = y + DY[d] * k;
            if (e.stops_beam(cx, cy)) break;
            if (cx == tx && cy == ty) return d;
        }
    return -1;
}

}  // namespace

Value decide(const player::Game& g) {
    const Engine& e = g.e;
    const Player& me = g.self();
    if (hot(e, me.x, me.y)) {
        int d = first_step(e, me.x, me.y, [&](int x, int y) { return !hot(e, x, y); });
        if (d >= 0) return player::move(d);
    }
    if (me.chan_el >= 0) return player::idle();  // keep drawing until the bar is full or the source is gone
    const Player* target = nullptr;
    for (const Player& p : e.players)
        if (p.alive && p.team != me.team && (!target || cheb(me.x, me.y, p.x, p.y) < cheb(me.x, me.y, target->x, target->y)))
            target = &p;
    if (!target) return player::idle();
    int dist = cheb(me.x, me.y, target->x, target->y);
    int fire = me.energy(FIRE);
    if (me.cd == 0) {
        int d = line_dir(e, me.x, me.y, target->x, target->y, e.R.flame_range);
        if (d >= 0 && fire >= e.R.flame_cost) return player::flame(d);
        if (fire >= e.R.cost[FIRE] && dist <= e.R.range[FIRE]) return player::fireball(target->x, target->y);
    }
    if (fire < e.R.cost[FIRE]) {
        if (e.source_near(FIRE, me.x, me.y)) return player::draw(FIRE);
        int d = first_step(e, me.x, me.y, [&](int x, int y) { return e.source_near(FIRE, x, y); });
        if (d >= 0) return player::move(d);
    }
    const int near = e.R.flame_range;
    if (dist > near) {
        int d = first_step(e, me.x, me.y, [&](int x, int y) { return cheb(x, y, target->x, target->y) <= near; });
        if (d >= 0) return player::move(d);
    }
    return player::idle();
}
