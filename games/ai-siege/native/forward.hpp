    // Included inside Bot. Work from the public build rectangle, never from a map name.
    sj::Value forward_plan(const sj::Value& obs) const {
        const auto& m = R_.map;
        const Rect& z = m.build;
        const int money = static_cast<int>(obs.get_int("money", 0));
        const int room = R_.seat_max_units(seat_);
        const int cx = m.core_x, cy = m.core_y + R_.b[B_CORE].size / 2;
        const int front = z.x0, middle = (front + cx) / 2;
        const bool heavy = style_ == "bulwark" || style_ == "tankball";
        const bool air = style_ == "skyhammer", light = style_ == "starter";
        const auto route = lane_cells();
        const int lane = route.empty() ? cy : route.back().second;
        // A second lane covers the other side of a rock barrier, or the open flank.
        const int other = std::clamp(lane + (lane < (z.y0 + z.y1) / 2 ? 13 : -13), z.y0, z.y1 - 1);

        const Pick tank{U_TANK, "guard", nullptr}, mech{U_MECH, "guard", nullptr};
        const bool dual = has_autocannon();
        const Pick jet{U_JET, "guard", nullptr}, truck{U_TRUCK, "escort", nullptr, dual && !air ? autocannon : B_MISSILE};
        const auto patrol = [&]() -> std::vector<Pick> {
            if (light) return {tank};
            if (heavy) return {tank, tank, mech};
            if (air) return {jet, tank, jet, truck};
            return {mech, truck, tank, mech};
        }();
        int reserve = 0, guards = 0;
        const int allotment = money * (heavy ? 21 : light ? 16 : 29) / 100;
        while (guards < room) {
            const auto& g = patrol[guards % patrol.size()];
            if (reserve + pick_cost(g) > allotment) break;
            reserve += pick_cost(g);
            ++guards;
        }
        Placer p(R_, money - reserve);
        const auto gun = [&](int type, int x, int y, const char* priority) {
            return p.place_near(type, x, y - R_.b[type].size / 2, priority, 5);
        };
        // Reserve a last line at the keep. The front guns shoot through friendly walls.
        const int rear = cx - 4;
        gun(dual ? autocannon : B_AT, rear, cy - 2, "mech");
        gun(B_AA, cx - 2, cy + 2, "jet");
        if (air || style_ == "marshal") gun(B_INTERCEPTOR, cx - 2, cy - 1, nullptr);
        gun(B_AT, front + 1, lane, "tank");
        gun(air ? B_MISSILE : B_AT, front + 1, other, air ? "jet" : "nearest");
        if (!light) {
            gun(heavy ? B_AT : B_MISSILE, rear, cy + 3, heavy ? "tank" : "jet");
            gun(dual ? autocannon : B_MG, front + 2, lane + 3, "car");
        }
        // Grow from both approaches. A bulwark can span the whole open width;
        // other styles leave gaps between their shorter, staggered barricades.
        const int quota = std::min(z.y1 - z.y0, money * (heavy ? 35 : air ? 10 : 15) /
                                                   (100 * std::max(1, R_.b[B_WALL].cost)));
        int walls = 0;
        for (int r = 0; r < z.y1 - z.y0 && walls < quota; ++r) {
            for (int center : {lane, other}) {
                for (int y : {center - r, center + r}) {
                    if (walls >= quota) break;
                    const int x = front + (!heavy && center == other ? 4 : 0);
                    if (p.place(B_WALL, x, y)) ++walls;
                }
            }
        }
        // Stagger the reserve guns and mines along the shortest unobstructed approach.
        gun(air ? B_AA : B_AT, middle, lane, air ? "jet" : "mech");
        gun(heavy ? B_AT : B_MISSILE, middle + 2, other, "nearest");
        gun(B_AT, rear + 3, cy - 5, "tank");
        if (!heavy) gun(B_AA, cx + 3, cy - 1, "jet");
        int mines = 0;
        for (const auto& c : route) {
            if (mines >= (heavy ? 2 : 5)) break;
            if (c.first >= cx - 5 || c.first <= front + 3) continue;
            if (p.place(B_MINE, c.first, c.second)) ++mines;
        }
        for (int y : {lane - 5, other + 5, lane + 6, other - 6})
            gun(air ? B_MISSILE : B_AT, front + 3, y, "nearest");
        gun(B_MG, rear, cy, "car");
        // Use spare funds for a second, shorter line of cover.
        for (int k = 0; k < 10; ++k)
            p.place(B_WALL, middle - 2, lane + (k % 2 ? 1 : -1) * (1 + k / 2));
        sj::Value plan = sj::Value::object(), units = sj::Value::array(), waves = sj::Value::array();
        sj::Value shared = sj::Value::object();
        shared.set("team_memory", sj::Value::boolean(true));
        if (!light) {
            for (auto& b : p.list.a)
                if (b.has("program")) b.set("params", shared);
        }
        const auto post = [&](Pick g, int x, int y) {
            const auto c = free_cell(x, y, p);
            if (!z.contains(c.first, c.second) || p.used[p.at(c.first, c.second)]) return sj::Value::null();
            p.used[p.at(c.first, c.second)] = 1;
            sj::Value u = sj::Value::object();
            u.set("type", sj::Value::str(U_NAMES[g.type]));
            if (g.module >= 0) u.set("module", sj::Value::str(B_NAMES[g.module]));
            if (g.type == U_JET) u.set("bomb", sj::Value::boolean(true));
            if (!light) u.set("params", shared);
            u.set("program", sj::Value::str(g.program));
            u.set("x", sj::Value::integer(c.first));
            u.set("y", sj::Value::integer(c.second));
            return u;
        };
        // After the fixed layout, spend any extra opening money on the same patrol mix.
        int bank = reserve + p.budget;
        for (int i = 0; i < room; ++i) {
            const auto& g = patrol[i % patrol.size()];
            if (pick_cost(g) > bank) break;
            const bool inner = g.type == U_MECH || i % 4 >= 2;
            const int flank = (i % 2 ? 1 : -1) * ((i + 1) / 2);
            auto u = post(g, inner ? cx - 7 : front + 4, inner ? cy + flank : i % 2 ? other : lane);
            if (u.is_null()) break;
            units.push(u);
            bank -= pick_cost(g);
        }
        // Reinforce on income, leaving the last seconds for repair. No builds under moving units.
        const int income = R_.seat_income(seat_);
        int used = -bank;
        const int slots = std::min({room - static_cast<int>(units.a.size()), R_.max_waves, R_.max_wave_items});
        for (int i = 0; i < slots && income > 0; ++i) {
            const auto& g = patrol[static_cast<size_t>(i) % patrol.size()];
            used += pick_cost(g);
            const int due = std::max(1, (used + income - 1) / income);
            if (due + 8 >= R_.battle_ticks / R_.tick_rate) break;
            auto u = post(g, cx - 6, cy + (i % 2 ? 1 : -1) * ((i + 1) / 2));
            if (u.is_null()) break;
            sj::Value group = sj::Value::array(), wave = sj::Value::object();
            group.push(u);
            wave.set("at", sj::Value::integer(due));
            wave.set("units", group);
            waves.push(wave);
        }
        sj::Value repair = sj::Value::object();
        repair.set("below", sj::Value::integer(light ? 0 : 50));
        plan.set("build", p.list);
        plan.set("units", units);
        plan.set("waves", waves);
        plan.set("repair", repair);
        return plan;
    }
