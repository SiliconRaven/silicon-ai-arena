// AI Siege sparring: how the sparring jets fly round high mountains (map.peaks). A jet cannot stop and turns in an arc of
// about three cells, so it has to turn before the mountain is close. Included inside bot_sparring.cpp's namespace.
#pragma once

class Pilot {
public:
    // Accelerate along the run, slow for turns. Use the same waypoint test
    // for the real command and every simulated decision around a peak.
    static i64 throttle(const UnitRule& jet, i64 vx, i64 vy, i64 dx, i64 dy) {
        return in_fire_cone(vx, vy, dx, dy, jet.fire_cone_deg) ? jet.speed : jet.min_speed;
    }

    void init(const Rules& r) {
        R = &r;
        w_ = (r.map.w * 1000 + 2 * M) / G;
        h_ = (r.map.h * 1000 + 2 * M) / G;
        cost_.assign(static_cast<size_t>(w_ * h_), 0);
        for (int k = 0; k < w_ * h_; ++k) {
            const i64 d = gap(cx(k), cy(k));
            cost_[static_cast<size_t>(k)] = d < 0 ? -1 : d < 600 ? 5 : d < 1300 ? 2 : 1;
        }
    }
    // Distance from a jet's circle to the nearest peak, negative when touching.
    i64 gap(i64 x, i64 y) const {
        i64 best = 100000000;
        for (const Rect& p : R->map.peaks) {
            const i64 dx = x - std::clamp<i64>(x, p.x0 * 1000, p.x1 * 1000), dy = y - std::clamp<i64>(y, p.y0 * 1000, p.y1 * 1000);
            best = std::min(best, dx * dx + dy * dy);
        }
        return isqrt(best) - R->u[U_JET].radius;
    }
    bool near(i64 x, i64 y, i64 room) const {
        const i64 r = R->u[U_JET].radius + room;
        for (const Rect& p : R->map.peaks) {
            const i64 dx = x - std::clamp<i64>(x, p.x0 * 1000, p.x1 * 1000), dy = y - std::clamp<i64>(y, p.y0 * 1000, p.y1 * 1000);
            if (dx * dx + dy * dy < r * r) return true;
        }
        return false;
    }
    // Follow the shortest cleared path to the goal: fly several turns ahead in a copy of the flight model and keep the
    // best one that stays clear. (gx, gy) is the goal going in and the point to fly at coming out.
    void plan(i64 x, i64 y, i64 vx, i64 vy, i64 limit, i64& gx, i64& gy) {
        const int goal = cell(gx, gy);
        if (goal != goal_) build(goal);
        const i64 ox = gx, oy = gy;
        double best = 1e18;
        const auto consider = [&](int kind, int value) {
            i64 px = x, py = y, qx = vx, qy = vy, fx = 0, fy = 0;
            double score = 0;
            for (int turn = 0; turn < 18; ++turn) {
                i64 mx = 0, my = 0;
                if (kind == 1 && turn < 4) {
                    mx = px + 8000LL * cos_deg(value) / TRIG_SCALE;
                    my = py + 8000LL * sin_deg(value) / TRIG_SCALE;
                } else if (kind == 2) {
                    mx = ox;
                    my = oy;
                } else carrot(px, py, kind == 0 ? value : 3, ox, oy, mx, my);
                mx = std::clamp(mx, -R->air_margin, R->map.w * R->cell + R->air_margin);
                my = std::clamp(my, -R->air_margin, R->map.h * R->cell + R->air_margin);
                if (turn == 0) { fx = mx; fy = my; }
                const i64 target = throttle(R->u[U_JET], qx, qy, mx - px, my - py);
                for (int k = 0; k < R->decision_ticks; ++k) {
                    Engine::step_air_velocity(qx, qy, mx - px, my - py, target, limit, R->u[U_JET]);
                    px = std::clamp(px + qx, -R->air_margin, R->map.w * R->cell + R->air_margin);
                    py = std::clamp(py + qy, -R->air_margin, R->map.h * R->cell + R->air_margin);
                    if (near(px, py, 100)) {
                        score = 1e9 - (turn * R->decision_ticks + k) * 1e6;
                        break;
                    }
                }
                if (score > 0) break;
            }
            if (score == 0) score = dist_[static_cast<size_t>(cell(px, py))];
            if (score < best) {
                best = score;
                gx = fx;
                gy = fy;
            }
        };
        // Nothing in between: fly the attack run itself.
        const i64 dx = ox - x, dy = oy - y, d = std::max<i64>(1, isqrt(dx * dx + dy * dy));
        if (d < 14000 && clear(x, y, dx, dy, d, d, 200)) consider(2, 0);
        if (best < 1e8) return;
        for (const int ahead : {2, 3, 4, 6, 1}) consider(0, ahead);
        for (int a = 0; a < 360; a += 20) consider(1, a);
    }

private:
    static constexpr i64 G = 1000, M = 3000;
    const Rules* R = nullptr;
    int w_ = 0, h_ = 0, goal_ = -1;
    std::vector<int> cost_, next_;
    std::vector<double> dist_;
    i64 cx(int k) const { return (k % w_) * G + G / 2 - M; }
    i64 cy(int k) const { return (k / w_) * G + G / 2 - M; }
    int cell(i64 x, i64 y) const {
        const int gx = static_cast<int>(std::clamp<i64>((x + M) / G, 0, w_ - 1)), gy = static_cast<int>(std::clamp<i64>((y + M) / G, 0, h_ - 1));
        return gy * w_ + gx;
    }
    bool clear(i64 x, i64 y, i64 dx, i64 dy, i64 s, i64 reach, i64 room = 0) const {
        for (i64 d = 250; d <= reach; d += 250)
            if (near(x + dx * d / s, y + dy * d / s, room)) return false;
        return true;
    }
    void build(int goal) {
        goal_ = goal;
        if (cost_[static_cast<size_t>(goal)] < 0) {  // inside a peak: the nearest free point instead
            int alt = -1;
            i64 near = 0;
            for (int k = 0; k < w_ * h_; ++k) {
                if (cost_[static_cast<size_t>(k)] < 0) continue;
                const i64 dx = cx(k) - cx(goal), dy = cy(k) - cy(goal), d = dx * dx + dy * dy;
                if (alt < 0 || d < near) { alt = k; near = d; }
            }
            goal = alt;
        }
        dist_.assign(cost_.size(), 1e8);
        next_.assign(cost_.size(), -1);
        std::priority_queue<std::pair<double, int>, std::vector<std::pair<double, int>>, std::greater<>> q;
        dist_[static_cast<size_t>(goal)] = 0;
        q.push({0, goal});
        while (!q.empty()) {
            const auto [d, k] = q.top();
            q.pop();
            if (d > dist_[static_cast<size_t>(k)]) continue;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int gx = k % w_ + dx, gy = k / w_ + dy;
                    if ((!dx && !dy) || gx < 0 || gy < 0 || gx >= w_ || gy >= h_) continue;
                    const size_t n = static_cast<size_t>(gy * w_ + gx);
                    if (cost_[n] < 0) continue;
                    const double e = d + cost_[n] * (dx && dy ? 1.41421356 : 1.0);
                    if (e < dist_[n]) { dist_[n] = e; next_[n] = k; q.push({e, static_cast<int>(n)}); }
                }
        }
    }
    void carrot(i64 x, i64 y, int steps, i64 ox, i64 oy, i64& mx, i64& my) const {
        int k = cell(x, y);
        for (int i = 0; i < steps; ++i) {
            const int n = next_[static_cast<size_t>(k)];
            if (n < 0) { mx = ox; my = oy; return; }
            k = n;
        }
        mx = cx(k);
        my = cy(k);
    }
};
