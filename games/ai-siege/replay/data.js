// Replay data for the 3D gallery: derive everything once from an aae.replay/1 bundle, then answer "what is on the
// field at tick t" as a pure function of t. Nothing here reads a clock or keeps state between calls.
// Coordinates: 1 scene unit = 1 cell. Engine x -> scene X, engine y -> scene Z, height -> scene Y.

import { clearPolar, crashPoint, room, terrain } from "./terrain.js";

export const JET_ALT = 4.95; // Clear the fortress spires even while banking. Visual height in cells only.
export const SAY_TICKS = 36; // a message stays on screen this many ticks
export const NAMES = {
  wall: "墙", at_gun: "反坦克炮", mg_tower: "机枪塔", aa_gun: "防空炮", mine: "地雷", core: "主堡", missile: "导弹塔",
  tank: "坦克", car: "装甲车", jet: "战斗机", gun_truck: "炮车", mech: "攻城机甲", hammer: "机甲重锤",
  tank_shell: "坦克", car_shell: "装甲车", rocket: "战斗机", at_shell: "反坦克炮", mg_bullet: "机枪塔",
  aa_flak: "防空炮", mine_hit: "地雷", bomb: "航弹", interceptor: "拦截塔",
  autocannon: "高平两用机关炮", autocannon_shell: "机关炮",
};
export const PHASES = { build: "布防", deploy: "出兵", battle: "交战", end: "结束" };

const MUZZLE_H = { at_gun: 0.72, mg_tower: 1.45, aa_gun: 1.0, missile: 1.0, autocannon: 1.35, tank: 0.62, car: 0.55, gun_truck: 0.8, core: 1.2 };

export function lerpAngle(a, b, k) {
  const d = ((b - a) % (2 * Math.PI) + 3 * Math.PI) % (2 * Math.PI) - Math.PI;
  return a + d * k;
}
const angDiff = (a, b) => ((b - a) % (2 * Math.PI) + 3 * Math.PI) % (2 * Math.PI) - Math.PI;
const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);

// Deterministic 0..1 hash of a few integers.
export function hash(a, b = 0, c = 0) {
  let h = (a * 374761393 + b * 668265263 + c * 2147483647) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  h ^= h >>> 16;
  return (h >>> 0) / 4294967296;
}

function clip(s, n) {
  const a = Array.from(s);
  return a.length > n ? a.slice(0, n - 1).join("") + "…" : s;
}

// A delta belongs to its replay frame, even when the writer's decision was earlier.
// Copy only the affected side, so seeking backwards never needs to undo writes.
function memoryFrame(previous, writes, roles) {
  if (!Array.isArray(writes) || !writes.length) return previous;
  const next = { ...previous };
  for (const w of writes) {
    if (!Number.isInteger(w?.seat) || !Number.isInteger(w.slot) || w.slot < 0 || w.slot >= 64 || typeof w.text !== "string") continue;
    const side = roles[w.seat];
    if (side !== "attack" && side !== "defense") continue;
    if (next[side] === previous[side]) next[side] = previous[side].slice();
    next[side][w.slot] = w.text === "" ? null : w;
  }
  return next;
}

export function derive(bundle) {
  const meta = bundle.META || {};
  const frames = bundle.FRAM;
  const events = bundle.EVNT || [];
  const result = bundle.RSLT || null;
  const f0 = frames[0];
  const kinds = f0.kinds;
  const cell = f0.cell || 1000;
  const roles = f0.roles || ["defense", "attack"];
  const seatSide = (s) => (s >= 0 ? roles[s] || "attack" : "defense");
  const bStatic = new Map();
  const uStatic = new Map();
  const unitPrograms = new Map();
  const turretPrograms = new Map();
  const modules = new Map();
  let mines = [];
  let memory = { attack: [], defense: [] };
  for (const f of frames) {
    f._memory = memory = memoryFrame(memory, f.memoryWrites, roles);
    if (f.loadedJets?.length) f._loaded = new Set(f.loadedJets);
    for (const b of f.buildingsStatic || []) {
      bStatic.set(b[0], { id: b[0], type: kinds.buildings[b[1]], x: b[2], y: b[3], size: b[4], maxHp: b[5], seat: b[7], side: seatSide(b[7]) });
    }
    if (f.minesStatic && f.minesStatic.length >= mines.length) mines = f.minesStatic.map((m) => ({ x: m[0], y: m[1], seat: m[2], side: seatSide(m[2]) }));
    for (const u of f.unitsStatic || []) {
      uStatic.set(u[0], { id: u[0], type: kinds.units[u[1]], spawn: u[2], maxHp: u[5], seat: u[6], side: seatSide(u[6]) });
    }
    for (const row of f.unitPrograms || []) unitPrograms.set(row[0], String(row[1]));
    for (const row of f.buildingPrograms || []) turretPrograms.set(row[0], String(row[1]));
    for (const row of f.unitModules || []) modules.set(row[0], String(row[1]));
  }
  const seats = meta.seats || [];
  const names = { attack: [], defense: [] };
  seats.forEach((row) => {
    names[seatSide(row.seat)].push(String(row.label || row.entrant || "seat " + row.seat).replace(/ · [攻守]$/, ""));
  });
  const endTick = result && typeof result.tick === "number" ? result.tick : frames[frames.length - 1].tick;
  const land = terrain(f0.map);
  const core = [...bStatic.values()].find((b) => b.type === "core") || { id: 0, x: f0.map.core[0], y: f0.map.core[1], size: 3, maxHp: 1 };
  const frameTicks = Int32Array.from(frames, (f) => f.tick);
  const intercepted = new Map(), drops = new Map();
  for (const e of events) {
    if (e.type === "intercept_hit") intercepted.set(e.projectile, e);
    if (e.type === "bomb_drop") {
      drops.set(e.projectile, e);
      const jet = uStatic.get(e.id);
      if (jet) jet.dropTick = e.tick;
    }
  }
  const end = events.find(e => e.type === "match_end");
  const D = {
    meta, frames, events, result, kinds, cell, roles, seatSide, bStatic, uStatic, mines, names, endTick, core,
    end, percent: end?.scorer === "siege-percent@1", finalSpent: end?.spent,
    map: f0.map, ranges: f0.ranges || {}, tickRate: f0.tickRate || 30, buildTicks: f0.buildTicks || {},
    battleTicks: f0.battleTicks || endTick, unitPrograms, turretPrograms, modules, frameTicks, intercepted, drops,
    labels: bundle.labels || null,
    // Null without mountains. `map.rocks` blocks the ground everywhere; only `lowRocks` get the styles' rock models.
    terrain: land, lowRocks: land ? land.rocks : f0.map.rocks, ...room(land),
  };
  // Playback runs a little past the last tick so the final blasts can finish.
  D.playEnd = endTick + (events.some((e) => e.type === "breach") ? 150 : 60);
  deriveMotion(D);
  deriveShots(D);
  deriveFx(D);
  D.says = deriveSays(D);
  deriveDirector(D);
  return D;
}

// Legacy replays score only attacks. Never backfill defense from an older scoring scale.
export function replayScores(D, frame) {
  const end = frame.tick >= D.endTick ? D.end : null;
  const attack = end?.attackScore ?? frame.score?.[D.roles.indexOf("attack")];
  const defense = D.percent ? end?.defenseScore ?? frame.score?.[D.roles.indexOf("defense")] : null;
  return { attack, defense };
}

// Old recordings have balances throughout but only report spending at the end.
export function finances(D, frame, side) {
  const total = values => {
    if (!Array.isArray(values)) return null;
    let sum = 0;
    for (let i = 0; i < D.roles.length; i++) {
      if (D.roles[i] !== side) continue;
      if (!Number.isFinite(values[i])) return null;
      sum += values[i];
    }
    return sum;
  };
  return {
    money: total(frame.money),
    spent: total(frame.spent ?? (frame.phase === "end" ? D.finalSpent : null)),
  };
}

export function frameIndex(D, tick) {
  const ft = D.frameTicks;
  let lo = 0, hi = ft.length - 1;
  while (lo < hi) {
    const mid = (lo + hi + 1) >> 1;
    if (ft[mid] <= tick) lo = mid; else hi = mid - 1;
  }
  return lo;
}

// Hull heading per unit per frame (keeps the last heading while standing still) and jet bank from the turn rate.
function deriveMotion(D) {
  const last = new Map();
  const walkers = new Map();
  for (const f of D.frames) {
    f._uIdx = new Map();
    f._uh = new Float32Array(f.units.length);
    f._ub = new Float32Array(f.units.length);
    f.units.forEach((u, j) => {
      f._uIdx.set(u[0], j);
      const sp = Math.hypot(u[4], u[5]);
      let h = last.get(u[0]);
      if (sp > 4 || h === undefined) h = sp > 4 ? Math.atan2(u[5], u[4]) : D.seatSide(u[8]) === "attack" ? 0 : Math.PI;
      last.set(u[0], h);
      f._uh[j] = h;
      // Integrate recorded displacement, not replay time. The planted foot stays
      // in place as a walker slows down, and a seek always finds the same gait.
      if (D.kinds.units[u[1]] === "mech") {
        const prev = walkers.get(u[0]);
        const distance = prev ? prev.distance + Math.hypot(u[2] - prev.x, u[3] - prev.y) / D.cell : 0;
        walkers.set(u[0], { x: u[2], y: u[3], distance });
        (f._walk ??= new Map()).set(u[0], distance);
      }
    });
    f._bIdx = new Map();
    f.buildings.forEach((b, j) => f._bIdx.set(b[0], j));
  }
  const F = D.frames;
  for (let i = 0; i < F.length; i++) {
    const f = F[i], p = F[Math.max(0, i - 1)], n = F[Math.min(F.length - 1, i + 1)];
    const dt = Math.max(1, n.tick - p.tick);
    f.units.forEach((u, j) => {
      if (D.kinds.units[u[1]] !== "jet") return;
      const jp = p._uIdx.get(u[0]), jn = n._uIdx.get(u[0]);
      const hp = jp !== undefined ? p._uh[jp] : f._uh[j];
      const hn = jn !== undefined ? n._uh[jn] : f._uh[j];
      f._ub[j] = clamp((angDiff(hp, hn) / dt) * 11, -1.0, 1.0);
    });
  }
}

// Where each shooter's muzzle is at a frame, for guessing which unit or turret fired a projectile.
function shootersAt(D, f) {
  const out = [];
  for (const u of f.units) {
    const type = D.kinds.units[u[1]], module = D.modules.get(u[0]);
    if (type === "mech" || module === "interceptor") continue;
    out.push({ x: u[2] / D.cell, z: u[3] / D.cell, side: D.seatSide(u[8]), autocannon: module === "autocannon",
      h: type === "jet" ? JET_ALT : MUZZLE_H[type] || 0.6 });
  }
  for (const b of f.buildings) {
    const s = D.bStatic.get(b[0]);
    if (!s || s.type === "interceptor" || !(s.type in D.ranges) || D.ranges[s.type] === undefined) continue;
    out.push({ x: s.x + s.size / 2, z: s.y + s.size / 2, side: s.side, autocannon: s.type === "autocannon", h: MUZZLE_H[s.type] || 0.8 });
  }
  return out;
}

// Keep every recorded position and velocity: a guided missile can turn between frames.
function deriveShots(D) {
  const tracks = new Map();
  const cell = D.cell;
  D.autocannonPeak = 0;
  D.frames.forEach((f, i) => {
    let shells = 0;
    for (const p of f.projectiles) {
      let tr = tracks.get(p[0]);
      if (!tr) {
        tr = { id: p[0], kind: D.kinds.projectiles[p[1]], side: p[6] === 1 || p[6] === "attack" ? "attack" : "defense",
          firstFrame: i, tFirst: f.tick, points: [] };
        tracks.set(p[0], tr);
      }
      if (tr.kind === "autocannon_shell") {
        shells++;
        if (p[7] === 0 || p[7] === 1) tr.air = p[7] === 1;
      }
      tr.lastFrame = i;
      tr.points.push({ tick: f.tick, x: p[2] / cell, z: p[3] / cell, vx: p[4] / cell, vz: p[5] / cell });
    }
    D.autocannonPeak = Math.max(D.autocannonPeak, shells);
  });
  // Tracks are inserted in first-frame order. A whole volley shares one muzzle lookup.
  let frame, shooters;
  for (const tr of tracks.values()) {
    const first = tr.points[0], last = tr.points[tr.points.length - 1];
    tr.speed = Math.hypot(first.vx, first.vz) || 1 / cell;
    const dx = first.vx / tr.speed, dz = first.vz / tr.speed;
    // Only the two partial intervals outside the samples need estimates. Use the
    // launch velocity near the muzzle and the final velocity near the impact.
    const f = D.frames[tr.firstFrame];
    const gap = f.tick - (D.frames[tr.firstFrame - 1]?.tick ?? f.tick);
    let best = null, bd = 1e9;
    if (frame !== f) { frame = f; shooters = shootersAt(D, f); }
    const autocannon = tr.kind === "autocannon_shell";
    for (const s of shooters) {
      if (s.side !== tr.side || s.autocannon !== autocannon) continue;
      const ox = first.x - s.x, oz = first.z - s.z;
      const along = ox * dx + oz * dz;
      const off = Math.abs(ox * dz - oz * dx);
      if (along < -0.8 || along > tr.speed * gap + 2.5 || off > 1.4) continue;
      const d = Math.hypot(ox, oz);
      if (d < bd) { bd = d; best = s; }
    }
    const back = best ? ((first.x - best.x) * dx + (first.z - best.z) * dz) / tr.speed : gap / 2;
    tr.t0 = first.tick - clamp(back, 0, gap);
    tr.h0 = best ? best.h : 0.5;
    const next = D.frames[tr.lastFrame + 1];
    const hit = D.intercepted.get(tr.id);
    tr.t1 = hit?.tick ?? next?.tick ?? last.tick;
    if (hit && hit.tick > last.tick) {
      tr.points.push({ ...last, tick: hit.tick, x: hit.tx / cell, z: hit.ty / cell });
    }
    const ex = last.x + last.vx * (tr.t1 - last.tick);
    const ez = last.z + last.vz * (tr.t1 - last.tick);
    // The dual-purpose gun records its layer even on a miss. For seven-column
    // records look in the last frame before impact, when a downed jet is still present.
    let h1 = tr.air === undefined ? 0.25 : tr.air ? JET_ALT : 0.4, nd = 1.6;
    if (tr.air === undefined) for (const u of D.frames[tr.lastFrame].units) {
      if (D.seatSide(u[8]) === tr.side) continue;
      const d = Math.hypot(u[2] / cell - ex, u[3] / cell - ez);
      if (d < nd) { nd = d; h1 = D.kinds.units[u[1]] === "jet" ? JET_ALT : 0.4; }
    }
    if (tr.kind === "aa_flak" && h1 < 1) h1 = JET_ALT; // flak bursts in the air whatever it hit
    if (autocannon) tr.air = h1 === JET_ALT;
    tr.h1 = hit ? Math.max(0.9, (tr.h0 + h1) / 2) : h1;
    tr.arc = D.terrain && (LOFTED.has(tr.kind) || tr.air) ? arcOver(D.terrain, tr) : 0;
  }
  D.tracks = tracks;
}

// Rockets, missiles and flak pass over mountains: how much higher the middle of the path must be to clear them.
const LOFTED = new Set(["rocket", "missile", "aa_flak"]);
function arcOver(land, tr) {
  let arc = 0;
  for (let k = 0.06; k < 0.95; k += 0.04) {
    const s = shotPos(tr, tr.t0 + (tr.t1 - tr.t0) * k), top = land.height(s.x, s.z);
    if (top) arc = Math.max(arc, (top + 0.3 - s.h) / Math.max(0.3, Math.sin(Math.PI * k)));
  }
  return Math.min(arc, 7);
}

// The same interpolation drives the model, its orientation and the smoke trail.
export function shotPos(tr, t) {
  const points = tr.points;
  let i = 0;
  while (i + 1 < points.length && points[i + 1].tick <= t) i++;
  const a = points[i], b = points[i + 1];
  const dt = t - a.tick;
  let { x, z, vx, vz } = a;
  if (b && dt >= 0) {
    const weight = dt / (b.tick - a.tick);
    x += (b.x - x) * weight;
    z += (b.z - z) * weight;
    vx += (b.vx - vx) * weight;
    vz += (b.vz - vz) * weight;
  } else {
    x += vx * dt;
    z += vz * dt;
  }
  const speed = Math.hypot(vx, vz) || 1;
  const k = clamp((t - tr.t0) / Math.max(1, tr.t1 - tr.t0), 0, 1);
  let h = tr.h0 + (tr.h1 - tr.h0) * k;
  if (tr.kind === "tank_shell" || tr.kind === "at_shell") h += Math.sin(Math.PI * k) * 0.25;
  let rise = tr.h1 - tr.h0;
  if (tr.arc) {
    h += Math.sin(Math.PI * k) * tr.arc;
    rise += Math.PI * Math.cos(Math.PI * k) * tr.arc;
  }
  const slope = rise / Math.max(0.5, tr.speed * (tr.t1 - tr.t0));
  return { x, z, h, k, slope, dx: vx / speed, dz: vz / speed };
}

// A vertical fall lasts until impact or interception. Shortening the visible
// interval must not change the acceleration or the height of the hit.
export function bombHeight(drop, tick) {
  const k = clamp((tick - drop.tick) / (drop.impactTick - drop.tick), 0, 1);
  return 0.41 + (JET_ALT - 0.8) * (1 - k * k);
}

// Every visual effect, as {type, tick, life, ...}: transient ones sorted by tick, persistent ones (rubble, craters)
// apart. Drawing at tick t looks only at entries with tick <= t < tick + life.
function deriveFx(D) {
  const fx = [], persist = [];
  for (const tr of D.tracks.values()) {
    const rapid = tr.kind === "autocannon_shell";
    fx.push({ type: "muzzle", tick: tr.t0, life: rapid ? 3 : 5, kind: tr.kind, ...shotPos(tr, tr.t0), side: tr.side, seed: tr.id });
    if (tr.lastFrame === D.frames.length - 1 || D.intercepted.has(tr.id)) continue;
    fx.push({ type: "impact", tick: tr.t1, life: tr.kind === "rocket" ? 22 : tr.kind === "aa_flak" ? 20 : rapid || tr.kind === "mg_bullet" ? 6 : 14,
      kind: tr.kind, ...shotPos(tr, tr.t1), side: tr.side, seed: tr.id });
  }
  // Last known heading of each unit, for wrecks.
  const lastSeen = new Map();
  D.frames.forEach((f) => f.units.forEach((u, j) => lastSeen.set(u[0], { t: f.tick, h: f._uh[j], b: f._ub[j] })));
  D.events.forEach((e, n) => {
    const seed = 1000 + n;
    if (e.type === "bomb_drop" || e.type === "bomb_blast") {
      const x = e.x / D.cell, z = e.y / D.cell, radius = e.radius / D.cell, side = D.seatSide(e.seat);
      if (e.type === "bomb_drop") {
        const hit = D.intercepted.get(e.projectile);
        const life = (hit?.tick ?? e.impactTick) - e.tick;
        const heading = unitPosAt(D, e.id, e.tick)?.heading ?? 0;
        fx.push({ type: "bomb_drop", tick: e.tick, impactTick: e.impactTick, life, x, z, radius, heading, side, seed });
      } else {
        // Use the style's own large explosion, without spawning building debris.
        fx.push({ type: "bboom", kind: "bomb", tick: e.tick, life: 45, x, z, h: 0.36, size: radius * 1.5, radius, side, seed });
        persist.push({ type: "crater", tick: e.tick, x, z, size: radius, seed });
      }
    } else if (e.type === "intercept_fire" || e.type === "intercept_hit") {
      const fire = e.type === "intercept_fire", hit = D.intercepted.get(e.projectile);
      const end = fire ? e.impactTick : e.tick;
      const drop = D.drops.get(e.projectile);
      const th = drop ? bombHeight(drop, end) : D.tracks.get(e.projectile)?.h1 ?? 1.5;
      const tx = (hit ?? e).tx / D.cell, tz = (hit ?? e).ty / D.cell;
      const h = D.bStatic.has(e.id) ? 1.52 : 0.91;
      fx.push({ type: e.type, tick: e.tick, life: fire ? end - e.tick : 12, seed, kind: e.kind,
        x: e.x / D.cell, z: e.y / D.cell, h, tx, tz, th, side: D.seatSide(e.seat) });
    } else if (e.type === "hammer_hit") {
      const mech = D.uStatic.get(e.id);
      if (mech?.type !== "mech" || ![e.x, e.y, e.tx, e.ty].every(Number.isFinite)) return;
      const strike = {
        tick: e.tick, x: e.tx / D.cell, z: e.ty / D.cell, h: D.bStatic.has(e.target) ? 0.8 : 0.48,
        heading: Math.atan2(e.ty - e.y, e.tx - e.x), reach: Math.hypot(e.tx - e.x, e.ty - e.y) / D.cell,
      };
      (mech.strikes ??= []).push(strike);
      fx.push({ type: "impact", kind: "hammer", ...strike, life: 13, side: mech.side, seed });
    } else if (e.type === "building_destroyed") {
      const x = e.x / D.cell, z = e.y / D.cell;
      fx.push({ type: "bboom", tick: e.tick, life: e.kind === "core" ? 90 : 48, kind: e.kind, x, z, h: 0.4, size: e.size || 1, side: D.seatSide(e.seat), seed });
      persist.push({ type: "rubble", tick: e.tick, kind: e.kind, x, z, size: e.size || 1, side: D.seatSide(e.seat), seed });
    } else if (e.type === "unit_destroyed") {
      const x = e.x / D.cell, z = e.y / D.cell;
      const ls = lastSeen.get(e.id) || { h: 0 };
      const jet = e.kind === "jet", land = D.terrain;
      const crash = e.by === "crash" && land && crashPoint(land, x, z, JET_ALT);
      if (crash) {
        // Burst on the slope, a little towards where the jet came from, and leave the wreck lying there.
        const side = e.side || D.seatSide(e.seat), unit = D.uStatic.get(e.id), at = { heading: ls.h, side, seed, kind: e.kind };
        if (unit) unit.crash = { ...crash, tick: e.tick, dx: crash.x - x, dz: crash.z - z };
        fx.push({ type: "uboom", tick: e.tick, life: 54, x: crash.x - (crash.x - x) * 0.3, z: crash.z - (crash.z - z) * 0.3, h: crash.y + 0.2, ...at });
        fx.push({ type: "wreck", tick: e.tick + 6, life: 600, x: crash.x, z: crash.z, y: crash.y, ...at });
        return;
      }
      fx.push({ type: "uboom", tick: e.tick, life: jet ? 54 : 40, kind: e.kind, x, z, h: jet ? JET_ALT : 0.4, heading: ls.h, side: e.side || D.seatSide(e.seat), seed });
      const wx = jet ? x + Math.cos(ls.h) * 3.2 : x, wz = jet ? z + Math.sin(ls.h) * 3.2 : z;
      fx.push({ type: "wreck", tick: e.tick + (jet ? 20 : 0), life: 600, kind: e.kind, x: wx, z: wz, y: land?.height(wx, wz) ?? 0, heading: ls.h, side: e.side || D.seatSide(e.seat), seed });
    } else if (e.type === "mine_blast") {
      const x = e.x / D.cell, z = e.y / D.cell;
      fx.push({ type: "mine", tick: e.tick, life: 40, x, z, h: 0, seed });
      persist.push({ type: "crater", tick: e.tick, x, z, size: 1.2, seed });
    } else if (e.type === "breach") {
      const c = D.core;
      fx.push({ type: "breach", tick: e.tick, life: 150, x: c.x + c.size / 2, z: c.y + c.size / 2, h: 0.5, size: c.size, seed });
    } else if (e.type === "build_started") {
      // dust as construction starts; the building itself rises from the build_left countdown
      const s = D.bStatic.get(e.id);
      const size = s ? s.size : 1;
      if (e.kind !== "mine") fx.push({ type: "dust", tick: e.tick, life: 30, x: e.x + size / 2, z: e.y + size / 2, h: 0, size, seed });
    } else if (e.type === "reinforcement") {
      const s = D.uStatic.get(e.id);
      if (s) fx.push({ type: "spawn", tick: Math.max(e.tick, s.spawn), life: 24, unit: e.id, kind: e.kind, side: D.seatSide(e.seat), seed });
    }
  });
  fx.sort((a, b) => a.tick - b.tick);
  persist.sort((a, b) => a.tick - b.tick);
  D.fx = fx;
  D.fxTicks = Float64Array.from(fx, (e) => e.tick);
  D.fxMaxLife = fx.reduce((m, e) => Math.max(m, e.life), 1);
  D.persist = persist;
}

// Transient effects alive at tick t, each with its age in ticks.
export function activeFx(D, t) {
  const T = D.fxTicks;
  let lo = 0, hi = T.length;
  const from = t - D.fxMaxLife;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (T[mid] < from) lo = mid + 1; else hi = mid;
  }
  const out = [];
  for (let i = lo; i < T.length && T[i] <= t; i++) {
    const e = D.fx[i];
    const age = t - e.tick;
    if (age < e.life) out.push({ e, age, k: age / e.life });
  }
  return out;
}

export function activePersist(D, t) {
  const out = [];
  for (const e of D.persist) { if (e.tick > t) break; out.push({ e, age: t - e.tick }); }
  return out;
}

function deriveSays(D) {
  const out = [];
  D.frames.forEach((f, i) => {
    if (!Array.isArray(f.say)) return;
    for (const row of f.say) {
      const id = row[0];
      const raw = String(row[1] == null ? "" : row[1]).replace(/\s+/g, " ").trim();
      if (!raw) continue;
      const m = /^e (-?\d+) (-?\d+)$/.exec(raw);
      let text, ping = null;
      if (m) {
        ping = { x: Number(m[1]) / D.cell, z: Number(m[2]) / D.cell };
        text = `发现敌人 (${Math.round(ping.x)},${Math.round(ping.z)})`;
      } else text = clip(raw, 18);
      const st = D.uStatic.get(id) || D.bStatic.get(id);
      let fx = null, fz = null;
      if (D.uStatic.has(id)) {
        for (let j = i; j >= 0 && j > i - 60; j--) {
          const u = D.frames[j].units.find((r) => r[0] === id);
          if (u) { fx = u[2] / D.cell; fz = u[3] / D.cell; break; }
        }
      }
      out.push({ tick: f.tick, id, text, raw, ping, side: st ? st.side : null, fx, fz });
    }
  });
  return out;
}

// Messages on screen at a tick: the latest of each sender said within SAY_TICKS, by sender id.
export function activeSays(D, tick) {
  const S = D.says;
  let lo = 0, hi = S.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (S[mid].tick > tick - SAY_TICKS) hi = mid; else lo = mid + 1;
  }
  const latest = new Map();
  for (let i = lo; i < S.length && S[i].tick <= tick; i++) latest.set(S[i].id, S[i]);
  return [...latest.values()].sort((a, b) => a.id - b.id);
}

// The camera director: a focus point and distance per frame from where things happen, smoothed over about two
// seconds both ways so the shot leads the action a little. Precomputed once; the shot at a tick is a lookup.
function deriveDirector(D) {
  const F = D.frames, n = F.length, cell = D.cell;
  const rx = new Float64Array(n), rz = new Float64Array(n), rs = new Float64Array(n), rw = new Float64Array(n);
  const coreX = D.core.x + D.core.size / 2, coreZ = D.core.y + D.core.size / 2;
  const big = D.events.filter((e) => ["building_destroyed", "unit_destroyed", "mine_blast", "breach", "hammer_hit", "bomb_blast"].includes(e.type));
  for (let i = 0; i < n; i++) {
    const f = F[i], T = f.tick;
    let sw = 0, sx = 0, sz = 0;
    const pts = [];
    const add = (x, z, w) => { pts.push([x, z, w]); sw += w; sx += x * w; sz += z * w; };
    for (const e of big) {
      const d = e.tick - T;
      if (d < -45 || d > 75) continue;
      const w = (e.type === "breach" ? 14 : 6) * (d > 0 ? 1 - d / 90 : 1 + d / 60);
      const x = e.type === "breach" ? coreX : e.x / cell, z = e.type === "breach" ? coreZ : e.y / cell;
      add(x, z, w);
    }
    for (const p of f.projectiles) add(p[2] / cell, p[3] / cell, 0.5);
    for (const u of f.units) {
      const atk = D.seatSide(u[8]) === "attack";
      add(u[2] / cell, u[3] / cell, atk ? 0.7 : 0.25);
    }
    if (sw < 1) add(coreX - 8, coreZ, 1 - sw);
    // Focus on the busiest spot rather than the mean of everything: score each point by its weighted
    // neighbourhood, then average only around the winner.
    // Both endpoints share the same distance. Evaluate each pair just once,
    // preserving the input order of additions and the original tie-break.
    const scores = new Float64Array(pts.length);
    let best = pts[0], bestScore = -1;
    for (let j = 0; j < pts.length; j++) {
      const c = pts[j];
      let sc = scores[j] + c[2];
      for (let k = j + 1; k < pts.length; k++) {
        const p = pts[k], w = Math.exp(-((p[0] - c[0]) ** 2 + (p[1] - c[1]) ** 2) / 72);
        sc += p[2] * w;
        scores[k] += c[2] * w;
      }
      if (sc > bestScore) { bestScore = sc; best = c; }
    }
    let lw = 0, lx = 0, lz = 0;
    for (const p of pts) {
      const w = p[2] * Math.exp(-((p[0] - best[0]) ** 2 + (p[1] - best[1]) ** 2) / 162);
      lw += w; lx += p[0] * w; lz += p[1] * w;
    }
    const mx = lx / lw, mz = lz / lw;
    let v = 0;
    for (const p of pts) v += p[2] * Math.exp(-((p[0] - best[0]) ** 2 + (p[1] - best[1]) ** 2) / 162) * ((p[0] - mx) ** 2 + (p[1] - mz) ** 2);
    rx[i] = mx; rz[i] = mz; rs[i] = Math.sqrt(v / lw); rw[i] = sw;
    void sx; void sz;
  }
  const smooth = (src, sigma) => {
    const out = new Float64Array(n), R = Math.ceil(sigma * 2.5);
    for (let i = 0; i < n; i++) {
      let s = 0, w = 0;
      for (let j = Math.max(0, i - R); j <= Math.min(n - 1, i + R); j++) {
        const g = Math.exp(-((j - i) ** 2) / (2 * sigma * sigma));
        s += src[j] * g; w += g;
      }
      out[i] = s / w;
    }
    return out;
  };
  const sx = smooth(rx, 11), sz = smooth(rz, 11), ss = smooth(rs, 24);
  D.director = { x: sx, z: sz, spread: ss };
  const hit = D.events.find(e => e.type === "hammer_hit" && D.uStatic.get(e.target)?.type === "mech"
    && [e.x, e.y, e.tx, e.ty].every(Number.isFinite));
  if (hit) {
    const side = D.seatSide(hit.seat) === "attack" ? 1 : -1;
    const heading = Math.atan2(side * (hit.ty - hit.y), side * (hit.tx - hit.x));
    D.director.duel = {
      tick: hit.tick, x: (hit.x + hit.tx) / (2 * cell), z: (hit.y + hit.ty) / (2 * cell),
      yaw: 2.77 - heading,
    };
  }
  // Keep the plane and the whole blast radius in view together. Prefer a
  // recorded interception when available. The jet keeps moving after release.
  const drop = [...D.drops.values()].find(e => D.intercepted.has(e.projectile)) ?? D.drops.values().next().value;
  if (drop) {
    const intercept = D.intercepted.get(drop.projectile);
    const unit = unitPosAt(D, drop.id, drop.tick);
    const heading = unit?.heading ?? 0;
    const x = drop.x / cell, z = drop.y / cell;
    D.director.air = {
      tick: intercept ? intercept.tick + 1 : Math.round((drop.tick + drop.impactTick) / 2),
      x: intercept ? (x + intercept.x / cell) / 2 : x + Math.cos(heading),
      z: intercept ? (z + intercept.y / cell) / 2 : z + Math.sin(heading),
      yaw: 0.43 - heading,
    };
  }
  // Look down more steeply where a mountain would stand in the way. Reach the angle before it is needed: the highest
  // need in the window comes first, then the average over a shorter one.
  if (D.terrain) {
    const need = D.frames.map((f) => { const s = directorAt(D, f.tick); return s.polar - clearPolar(D.terrain, { ...s, dist: s.dist * 1.2 }); });
    const peak = need.map((_, i) => Math.max(...need.slice(Math.max(0, i - 24), i + 25)));
    D.director.tilt = smooth(peak, 9);
  }
}

// The opening action gets a brief side view. Blend out on the same side of
// the players so that attack and defense don't cross on screen as we pull back.
export function directorAt(D, t) {
  const i = frameIndex(D, t);
  const j = Math.min(D.frames.length - 1, i + 1);
  const a = D.frames[i].tick, b = D.frames[j].tick;
  const k = b > a ? clamp((t - a) / (b - a), 0, 1) : 0;
  const L = (arr) => arr[i] + (arr[j] - arr[i]) * k;
  const x = clamp(L(D.director.x), 8, D.map.w - 8);
  const z = clamp(L(D.director.z), 6, D.map.h - 6);
  const dist = clamp(L(D.director.spread) * 1.8 + 14, 16, 32);
  const yaw = 0.32 * Math.sin(t / 380) - 0.12;
  const air = D.director.air, focus = air ?? D.director.duel;
  const flat = 0.86 - (D.director.tilt ? L(D.director.tilt) : 0);
  if (!focus) return { x, y: 0, z, dist, polar: flat, yaw };
  const r = clamp((Math.abs(t - focus.tick) / D.tickRate - (air ? 0.38 : 0.29)) / 1.8, 0, 1);
  const close = 1 - r * r * (3 - 2 * r);
  return {
    x: x + close * (focus.x - x), y: close * (air ? 2.42 : 1.42), z: z + close * (focus.z - z),
    dist: dist + close * ((air ? 13.7 : 6.49) - dist), polar: flat + (air ? 0.4 : 0.43) * close,
    yaw: lerpAngle(yaw + (Math.cos(focus.yaw) < 0 ? Math.PI : 0), focus.yaw, close),
  };
}

// The recorded hit is where the jet touches the blocked cells. Steer the last moments on to the drawn slope: 0 to 1.
const dive = (crash, tick) => (crash ? clamp(1 - (crash.tick - tick) / 8, 0, 1) ** 2 : 0);

// Where one unit was at a (past) tick, interpolated; null if it was not on the field then.
export function unitPosAt(D, id, tick) {
  const i = frameIndex(D, tick);
  const a = D.frames[i], j = a._uIdx.get(id);
  if (j === undefined) return null;
  const u = a.units[j];
  const b = D.frames[i + 1];
  const jn = b ? b._uIdx.get(id) : undefined, crash = D.uStatic.get(id)?.crash;
  let p;
  if (jn === undefined || b.tick <= a.tick) p = { x: u[2] / D.cell, z: u[3] / D.cell, heading: a._uh[j] };
  else {
    const n = b.units[jn], k = (tick - a.tick) / (b.tick - a.tick);
    p = { x: (u[2] + (n[2] - u[2]) * k) / D.cell, z: (u[3] + (n[3] - u[3]) * k) / D.cell, heading: lerpAngle(a._uh[j], b._uh[jn], k) };
  }
  const q = dive(crash, tick);
  if (q) { p.x += crash.dx * q; p.z += crash.dz * q; }
  return p;
}

// The field at a fractional tick: units interpolated between decision frames, turrets turned, shots along tracks.
export function stateAt(D, tick) {
  const i = frameIndex(D, tick);
  const a = D.frames[i];
  const b = D.frames[i + 1] && D.frames[i + 1].tick > a.tick ? D.frames[i + 1] : null;
  const k = b ? clamp((tick - a.tick) / (b.tick - a.tick), 0, 1) : 0;
  const dt = b ? tick - a.tick : 0; // Hold the final unit poses while the last explosions play out.
  const cell = D.cell;
  const units = a.units.filter((u) => !(D.uStatic.get(u[0])?.crash?.tick <= tick)).map((u) => {
    const j = a._uIdx.get(u[0]);
    const jn = b ? b._uIdx.get(u[0]) : undefined;
    const n = jn !== undefined ? b.units[jn] : null;
    const x = n ? u[2] + (n[2] - u[2]) * k : u[2] + u[4] * dt;
    const y = n ? u[3] + (n[3] - u[3]) * k : u[3] + u[5] * dt;
    const heading = n ? lerpAngle(a._uh[j], b._uh[jn], k) : a._uh[j];
    const bank = n ? a._ub[j] + (b._ub[jn] - a._ub[j]) * k : a._ub[j];
    let aim = heading;
    if (u[7] >= 0) {
      const a0 = (u[7] * Math.PI) / 180;
      aim = n && n[7] >= 0 ? lerpAngle(a0, (n[7] * Math.PI) / 180, k) : a0;
    }
    const st = D.uStatic.get(u[0]);
    const unit = {
      id: u[0], type: D.kinds.units[u[1]], x: x / cell, z: y / cell, heading, bank, aim, hp: u[6],
      maxHp: st ? st.maxHp : u[6], seat: u[8], side: D.seatSide(u[8]), speed: Math.hypot(u[4], u[5]) / cell,
    };
    if (unit.type === "jet") {
      unit.loaded = !!a._loaded?.has(unit.id) && tick < (st?.dropTick ?? Infinity);
      unit.alt = JET_ALT;
      const q = dive(st?.crash, tick);
      if (q) { unit.x += st.crash.dx * q; unit.z += st.crash.dz * q; unit.alt += (st.crash.y - JET_ALT) * q; }
    }
    if (unit.type === "mech") {
      const distance = a._walk.get(unit.id);
      unit.walk = distance + ((b?._walk?.get(unit.id) ?? distance) - distance) * k;
      if (n) unit.speed += (Math.hypot(n[4], n[5]) / cell - unit.speed) * k;
      const at = Math.min(tick, D.endTick);
      unit.strike = st?.strikes?.find(hit => Math.abs(hit.tick - at) <= D.tickRate * 0.5);
    }
    return unit;
  });
  const buildings = a.buildings.map((q) => {
    const jn = b ? b._bIdx.get(q[0]) : undefined;
    const n = jn !== undefined ? b.buildings[jn] : null;
    const a0 = (q[2] * Math.PI) / 180;
    const aim = n ? lerpAngle(a0, (n[2] * Math.PI) / 180, k) : a0;
    const left = n ? q[3] + (n[3] - q[3]) * k : q[3];
    return { id: q[0], hp: q[1], aim, buildLeft: left, repairing: !!q[4], s: D.bStatic.get(q[0]) };
  });
  const shots = [];
  for (const p of a.projectiles) {
    const tr = D.tracks.get(p[0]);
    if (!tr || tick > tr.t1 || (tick === tr.t1 && D.intercepted.has(tr.id))) continue;
    shots.push({ tr, ...shotPos(tr, tick) });
  }
  // Shots born between this frame and the next are already on their way.
  if (b && tick > a.tick) for (const p of b.projectiles) {
    const tr = D.tracks.get(p[0]);
    if (tr && tr.tFirst > a.tick && tick >= tr.t0) shots.push({ tr, ...shotPos(tr, tick) });
  }
  return { tick, frame: a, units, buildings, shots, mines: new Set(a.mines || []) };
}
