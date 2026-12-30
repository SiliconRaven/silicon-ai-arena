# AI Siege Program Library (`submission/bot.cpp`)

All programs run inside the single compiled binary (`bot --unit`, protocol `siege-unit-1`). Unknown program names fall back to smart dispatch (`guard` on defense, `assault` on attack, `intercept`/`turret` for turrets).

Common notes:
- Coordinates in `params` (`via`, `breach`, `targets`, `rally`, `post`, `drop_at`, `peers`, `guard_pts`, `patrol`, `zone`, `leash_x`, `stay_behind_x`, `sync_x`) are **grid cells** (integer).
- `spread` is `[dx, dy]` in **world units** (1000 per cell).
- `standoff`, `follow_dist`, `follow_min_dist`, `max_range` are **world units**.
- `radius` is **grid cells** (default 14).
- All jet programs (`jet_strike`, `def_jet`) run peak-inflated weighted Dijkstra routing plus exact `Engine::step_air_velocity` rollout checks to avoid crashing into mountains (`peaks`).
- Ground programs (`tank_push`, `escort`, `car_scout`, `guard`) automatically dodge unlocked incoming enemy bombs within splash range.
- Turrets and ground guns use sticky target focus (`+380`) to avoid needless barrel swings and strong one-shot-kill priority (`+2800`) to remove enemy DPS cleanly.

---

## Defense Programs

### `turret`
- **For**: Fixed turrets `at_gun`, `mg_tower`, `aa_gun`, `missile`, `autocannon`.
- **Behavior**: Exact integer lead prediction accounting for cooldown wait, barrel turn ticks, and projectile flight time. Pre-aims while reloading. Checks rock LOS on ground shots. Prioritizes loaded bombers, high-DPS gun trucks, kill shots, and threats near the core; uses `self.priority` as a bonus hint. Missiles track incoming friendly missiles (`obs.projectiles`) to reduce overkill. Writes compact threat alerts to team memory slots `0` (ground), `1` (air/bombers), `2` (core breach).
- **`params`**:
  - `prefer_layer`: `"auto" | "air" | "ground"` (default `"auto"`). Forces strong preference for air or ground targets on dual-layer turrets (`autocannon`, `mg_tower`, `missile`).
  - `hold_for_bomb`: `bool` (default `false`). When `true`, `autocannon`/`mg_tower` switch priority to `"air"` whenever a loaded enemy jet is near range.
  - `max_range`: `int` (world units, optional). Clamps effective firing range downward.
  - `team_memory`: `bool` (default `true`). Enables writing threat slots `0..2`.

### `intercept`
- **For**: Fixed turret `interceptor`.
- **Behavior**: Intercepts unlocked enemy `bomb`, `missile`, and `rocket` within 6500 units. Uses exact impact timing check (`tick + max(0, cd-1) + flight <= impactTick`). Strongly prioritizes falling bombs threatening core, self, `guard_pts`, or friendly units > missiles targeting high-value units > rockets directed toward core/self/units. Uses `peers` and visible friendly interceptor trucks to reduce double-locking.
- **`params`**:
  - `peers`: `[[x, y], ...]` (cells, optional). Positions of sibling fixed interceptors to reduce double-locking.
  - `guard_pts`: `[[x, y], ...]` (cells, optional). Extra friendly turret coordinates to protect against falling bombs.
  - `team_memory`: `bool` (default `true`).

### `sentry`
- **For**: Any defense turret (auto-dispatches to `intercept` for `interceptor`, otherwise `turret`).
- **`params`**: Same as `turret` / `intercept`.

### `guard`
- **For**: Defending ground units (`tank`, `mech`, `gun_truck(*)`, `car`). Auto-dispatches `jet` to `def_jet`.
- **Behavior**: Dodges unlocked falling bombs, applies gentle friendly anti-splash separation (`1400` tanks, `2100` trucks), stays inside `zone`/`leash_x`/`stay_behind_x` if configured, routes around rocks and own buildings using cached BFS, responds to turret memory alerts (slots `0..2`), and fires through own buildings (rock LOS checked). `gun_truck(interceptor)` runs the same priority logic as `intercept` while positioning between core and threats. Holds firing position once enemy is in range with clear LOS (avoids oscillation).
- **`params`**:
  - `post`: `[x, y]` (cell, default spawn cell). Home anchor position.
  - `zone`: `[x0, y0, x1, y1]` (cells, half-open, optional). Clamps desired movement inside this rectangle.
  - `leash_x`: `[min_x, max_x]` (cells, optional). Horizontal clamp.
  - `stay_behind_x`: `int` (cell, optional). Keeps unit at `x >= stay_behind_x`.
  - `radius`: `int` (cells, default `14`). Max distance from core to respond to enemies/alerts.
  - `hold_line`: `bool` (default `false`). Hold `post` cell instead of sliding toward enemies.
  - `peers`, `guard_pts`: same as `intercept` (used when `module == "interceptor"`).
  - `team_memory`: `bool` (default `true`).

### `def_jet`
- **For**: Defending `jet` (with or without `bomb`).
- **Behavior**: Peak-safe defensive patrol/interceptor. Hunts invading ground units (prioritizing gun trucks, mechs, tanks) using rockets and optional bomb release on clusters.
- **`params`**:
  - `patrol`: `[[x, y], ...]` (cells, optional). Patrol loop waypoints.
  - `post`: `[x, y]` (cell). Orbit anchor if no `patrol`.
  - `orbit_dir`: `1 | -1` (default by unit id parity).
  - `auto_bomb`: `bool` (default `true`).
  - `bomb_mode`: `"auto" | "never"` (default `"auto"`).
  - `min_bomb_value`: `int` (default `90`). Threshold of ground unit threat value before dropping bomb.
  - `keep_high_speed`: `bool` (default `true`).

---

## Attack Programs

### `mech_breach`
- **For**: Attacking `mech`.
- **Behavior**: Follows `via` waypoints, optional `breach` wall cell, then shortest BFS path around rocks to core. Uses exact `hammer_blocked` check matching `engine.hpp` so it never wastes strikes through walls or rocks; smoothly walks up to and hammers blocking wall cells, prioritized `target_ids`, turrets, or core (`0`). Spreads slightly before wall contact to reduce mine/bomb splash and dodges unlocked falling bombs when not adjacent to core.
- **`params`**:
  - `via` (or `route`): `[[x, y], ...]` (cells). Sequential waypoints.
  - `breach`: `[x, y]` (cell). Specific wall/gate cell to punch through first.
  - `targets` / `target_cells`: `[[x, y], ...]`. High-value building cells.
  - `target_ids` / `first`: `[id, ...]`. Building IDs from deploy view.
  - `prefer`: `"core" | "unit" | ""`.
  - `rally`: `[x, y]` (cell) + `wait_sec` / `wait_tick` + `max_wait_sec`: synchronized push timing.
  - `spread`: `[dx, dy]` (world units). Lateral offset while approaching.

### `tank_push`
- **For**: Attacking `tank` and `gun_truck(at_gun)`.
- **Behavior**: Ground assault and siege artillery. Checks building & rock LOS via Minkowski AABB intersection before shooting enemy units; if obstructed, shoots the blocking wall/building directly instead of wasting shots (also promotes walls blocking `target_ids`/`target_cells`). Focuses high-value turrets (`autocannon`, `interceptor`, `at_gun`, `aa_gun`, `missile`), enemy units with clear LOS, or `core`. Default `standoff` for `gun_truck(at_gun)` is `7200` (outranges tanks and hits turrets from 8000!). Dodges unlocked falling bombs.
- **`params`**:
  - `via` / `route`: `[[x, y], ...]`. Sequential cell waypoints.
  - `breach`: `[x, y]`. Wall cell to shoot open before rushing core.
  - `targets` / `target_cells`: `[[x, y], ...]`. Priority building cells.
  - `target_ids` / `first`: `[id, ...]`. Priority building IDs.
  - `target_types`: `["interceptor", "aa_gun", ...]`. Priority turret types.
  - `standoff`: `int` (world units, default `0` for tank, `7200` for `gun_truck(at_gun)`). Desired firing distance.
  - `kite`: `bool` (default `false`). Steps back when enemies close inside `standoff - 1000`.
  - `units_first`: `bool` (default `false`). Strongly prioritize enemy mobile units over buildings.
  - `core_first`: `bool` (default `false`). Strongly prioritize core when LOS is clear.
  - `ignore_walls`: `bool` (default `false`). Lower wall priority unless blocking movement/LOS.
  - `rally`, `wait_sec`, `wait_tick`, `max_wait_sec`, `spread`, `team_memory`.

### `escort`
- **For**: Attacking `gun_truck` (`autocannon`, `aa_gun`, `missile`, `interceptor`, `mg_tower`).
- **Behavior**: Follows nearest frontline unit (`tank`, `mech`, `gun_truck(at_gun)`, or `params.follow`) at standoff distance behind the frontline relative to core, dodging bombs and routing around rocks/walls if stuck.
  - `autocannon`: checks ground LOS, kills jets (esp. loaded bombers), trucks, mechs, tanks.
  - `aa_gun`: kills jets (loaded bombers first).
  - `missile`: ignores walls/rocks, anti-overkill tracking of friendly in-flight missiles.
  - `interceptor`: protects attacking army from enemy bombs, missiles, and rockets.
- **`params`**:
  - `follow`: `"tank" | "mech" | "gun_truck" | ""` (default: any frontline fighter).
  - `follow_dist`: `int` (world units, default `3500`).
  - `follow_min_dist`: `int` (world units, default `1800`).
  - `prefer_layer`: `"auto" | "air" | "ground"`.
  - `via`, `rally`, `wait_sec`, `wait_tick`, `max_wait_sec`, `spread`, `peers`, `guard_pts`, `team_memory`.

### `jet_strike`
- **For**: Attacking `jet` (loaded bomber or rocket fighter).
- **Behavior**: 100% peak-safe navigation using precomputed peak-clearance weighted Dijkstra, line-of-sight smoothing, and exact `Engine::step_air_velocity` 23-tick safety rollout (auto-decelerates and steers around peaks if unsafe). Fires rockets maximizing splash over enemy turrets + ground units + core. Smart bomb release avoids prematurely dropping on edge walls when a denser cluster is 3 ticks ahead (and emergency-drops at low HP).
- **`params`**:
  - `via` / `route`: `[[x, y], ...]` (cells). Sequential waypoints (e.g., flank routes).
  - `targets` / `target_cells`: `[[x, y], ...]` (cells). Specific turret/building locations from deploy view (skips once seen destroyed).
  - `target_ids` / `first`: `[id, ...]`. Specific building IDs from deploy view.
  - `target_types`: `["interceptor", "aa_gun", "autocannon", ...]`. Preferred turret types.
  - `bomb_mode`: `"auto" | "cluster" | "target" | "core" | "units" | "bait" | "never"` (default `"auto"`).
    - `"target"`: drop when within bomb radius of assigned `target_cells`/`target_ids`.
    - `"core"`: drop on core.
    - `"units"`: drop on predicted positions (`t + 12`) of ground units.
    - `"bait"`: drop once within 5800 of an enemy `interceptor` to drain cooldown.
  - `drop_at`: `[x, y]` (cell, optional). Drop bomb when within 900 units of this exact cell.
  - `min_bomb_value`: `int` (default `90`). Minimum weighted cluster value to drop in `auto`/`cluster`/`units` mode.
  - `auto_bomb`: `bool` (default `true`). Set `false` to disable dropping.
  - `rocket_mode`: `"auto" | "units" | "core"` (default `"auto"`).
  - `orbit`: `"pass" | "circle" | "retreat"` (default `"pass"`). Behavior after bomb drop / during reload (`"pass"` keeps full speed `250` while reloading to exit AA range quickly).
  - `orbit_dir`: `1 | -1`.
  - `avoid_aa`: `bool` (default `false`). Steers away from spotted `aa_gun`/`autocannon`/`missile` while en route to another distant goal.
  - `keep_high_speed`: `bool` (default `true`). Accelerates to 250 on straights, slows to 150 on turns.
  - `rally`: `[x, y]` + `wait_sec` / `wait_tick` + `sync_x`: synchronized arrival timing (tight `1450` orbit radius when clear of peaks, `2100`/`2200` near peaks).
  - `team_memory`: `bool` (default `true`). Reports key enemy turrets (`interceptor`, `aa_gun`, `autocannon`) into slots `0..15` and clears slots when confirmed destroyed.

### `car_scout`
- **For**: Attacking `car`.
- **Behavior**: Fast mine-sweeper, scout, and flanker. Drives ahead along `via`/`breach`/core path, dodges bombs, reports enemy `interceptor`/`aa_gun`/`autocannon` positions into team memory slots `0..15`, and shoots unobstructed targets.
- **`params`**: `via`, `breach`, `rally`, `wait_sec`, `wait_tick`, `spread`, `units_first`, `core_first`, `team_memory`.

### `assault` / `default`
- Smart auto-dispatcher:
  - Defense turret: `interceptor` -> `intercept`, else `turret`.
  - Defense unit: `jet` -> `def_jet`, else `guard`.
  - Attack unit: `jet` -> `jet_strike`, `mech` -> `mech_breach`, `car` -> `car_scout`, `gun_truck(at_gun)` -> `tank_push`, other `gun_truck` -> `escort`, `tank` -> `tank_push`.
