// Effect choreography shared by the styles. Every function draws one effect at a given age into particle layers,
// using only the effect's own data, its age and a seeded hash: the same tick always gives the same picture.
// Layers a style may provide: fire, smoke, debris, flash, ring, decal (and its own extras).
import { rnd, clamp, ease } from "./kit.js";
import { THREE } from "./kit.js";
import { shotPos, unitPosAt, JET_ALT } from "./data.js";

const TAU = Math.PI * 2;
const _a = new THREE.Color(), _b = new THREE.Color();
export function mix(cols, k) {
  if (!Array.isArray(cols)) return _a.set(cols);
  const n = cols.length - 1;
  const x = clamp(k, 0, 1) * n, i = Math.min(n - 1, Math.floor(x));
  if (n === 0) return _a.set(cols[0]);
  return _a.set(cols[i]).lerp(_b.set(cols[i + 1]), x - i);
}

function ballistic(x0, y0, z0, vx, vy, vz, g, s, floor) {
  const disc = vy * vy + 2 * g * (y0 - floor);
  const tl = (vy + Math.sqrt(Math.max(0, disc))) / g;
  const tt = Math.min(s, tl);
  return [x0 + vx * tt, Math.max(floor, y0 + vy * tt - 0.5 * g * tt * tt), z0 + vz * tt, s >= tl];
}

// A blast: flash, fireballs, smoke, flying debris and a ground ring. o: scale, air, n (count factor), rise, ringR.
export function explosion(P, pal, e, age, k, o = {}) {
  const S = o.scale ?? 1, seed = e.seed | 0, s = age / 30;
  const x = e.x, z = e.z, y0 = e.h ?? 0.3;
  const n = o.n ?? 1;
  if (P.flash && age < 9) P.flash.add(x, y0 + 0.4 * S, z, S * (pal.flashSize ?? 2.4) * (0.5 + 0.5 * (1 - age / 9)), pal.flash, 0, 0, 0, undefined, undefined, (1 - age / 9) * (pal.flashAlpha ?? 0.9));
  if (P.fire) {
    const nf = Math.round((pal.fireN ?? 8) * n);
    for (let i = 0; i < nf; i++) {
      const a = rnd(seed, i, 1) * TAU, el = rnd(seed, i, 2) * 1.3 - 0.15, sp = 0.35 + rnd(seed, i, 3) * 0.8;
      const life = 0.3 + rnd(seed, i, 4) * 0.3;
      const kk = k / life;
      if (kk >= 1) continue;
      const grow = ease.out(clamp(age / 4, 0, 1));
      const r = S * (pal.fireSize ?? 0.42) * (0.6 + 0.7 * rnd(seed, i, 5)) * grow * (1 - kk * kk * kk);
      const d = S * sp * ease.out(kk) * 0.9;
      P.fire.add(x + Math.cos(a) * Math.cos(el) * d, y0 + 0.2 * S + Math.sin(el) * d + kk * 0.4 * S, z + Math.sin(a) * Math.cos(el) * d,
        r, mix(pal.fire, kk * 0.8 + rnd(seed, i, 6) * 0.2), rnd(seed, i, 7) * 3, a, 0, undefined, undefined, 1);
    }
  }
  if (P.smoke) {
    const ns = Math.round((pal.smokeN ?? 9) * n);
    for (let i = 0; i < ns; i++) {
      const delay = 0.05 + rnd(seed, i, 11) * 0.2;
      const kk = (k - delay) / (1 - delay);
      if (kk <= 0) continue;
      const a = rnd(seed, i, 12) * TAU, rr = rnd(seed, i, 13);
      const r = S * (pal.smokeSize ?? 0.55) * (0.5 + 0.6 * rnd(seed, i, 14)) * (0.35 + 0.65 * ease.out(kk)) * (pal.smokeShrink ? 1 - kk * kk : 1);
      const spread = S * (0.15 + 0.9 * ease.out(kk)) * rr;
      const rise = y0 + 0.25 * S + (o.rise ?? 1.6) * S * ease.out(kk) * (0.5 + 0.7 * rnd(seed, i, 15));
      P.smoke.add(x + Math.cos(a) * spread, rise, z + Math.sin(a) * spread, r, mix(pal.smoke, kk), rnd(seed, i, 16) * 3, a, 0,
        undefined, undefined, (pal.smokeAlpha ?? 0.85) * Math.pow(1 - kk, 1.4));
    }
  }
  if (P.debris) {
    const nd = Math.round((pal.debrisN ?? 8) * n);
    const cols = o.debrisColors || pal.debris || [0x666666];
    for (let i = 0; i < nd; i++) {
      const a = rnd(seed, i, 21) * TAU, sp = (1.2 + rnd(seed, i, 22) * 2.6) * Math.sqrt(S);
      const vy = 2.5 + rnd(seed, i, 23) * 4.5;
      const [px, py, pz, landed] = ballistic(x, y0 + 0.2, z, Math.cos(a) * sp, vy, Math.sin(a) * sp, 14, s, 0.04);
      const sc = S * (pal.debrisSize ?? 0.12) * (0.6 + 0.8 * rnd(seed, i, 24)) * (k > 0.8 ? (1 - k) / 0.2 : 1);
      const spin = landed ? 1 : s;
      P.debris.add(px, py, pz, sc, cols[i % cols.length], spin * 7 * rnd(seed, i, 25), a + spin * 5, spin * 6 * rnd(seed, i, 26));
    }
  }
  if (P.ring && !o.air) {
    const r = S * (0.3 + (o.ringR ?? 2.0) * ease.outCubic(k));
    P.ring.add(x, 0.05, z, r, pal.ring, -Math.PI / 2, 0, 0, r, 1, (1 - k) * (pal.ringAlpha ?? 0.8));
  }
}

// Small hit puff where a projectile ends.
export function impact(P, pal, e, age, k) {
  const kind = e.kind, seed = e.seed | 0;
  const air = e.h > 1.2;
  if (kind === "mg_bullet" || kind === "car_shell") {
    if (P.flash) P.flash.add(e.x, e.h + 0.1, e.z, (kind === "mg_bullet" ? 0.35 : 0.5) * (1 - k), pal.spark ?? pal.flash, 0, 0, 0, undefined, undefined, 1 - k);
    if (P.fire && kind === "car_shell") P.fire.add(e.x, e.h + 0.1, e.z, 0.12 * (1 - k), mix(pal.fire, k), 0, 0, 0);
    return;
  }
  if (kind === "aa_flak") {
    if (P.flash) P.flash.add(e.x, e.h, e.z, 0.55 * (1 - k), pal.flakFlash ?? pal.flash, 0, 0, 0, undefined, undefined, (1 - k) * 0.8);
    if (P.smoke) for (let i = 0; i < 4; i++) {
      const a = rnd(seed, i, 2) * TAU;
      P.smoke.add(e.x + Math.cos(a) * 0.25 * k, e.h + Math.sin(a) * 0.2 * k, e.z + Math.sin(a + 1) * 0.25 * k,
        0.22 + 0.3 * ease.out(k), mix(pal.flak ?? pal.smoke, k), 0, a, 0, undefined, undefined, (1 - k) * 0.9);
    }
    return;
  }
  const big = kind === "at_shell" || kind === "rocket" || kind === "missile";
  explosion(P, pal, { x: e.x, z: e.z, h: e.h, seed }, age, k, { scale: big ? 0.55 : 0.38, n: 0.45, air, rise: 0.8, ringR: 1.2 });
}

export function muzzle(P, pal, e, age, k) {
  if (!P.flash) return;
  const sz = (e.kind === "mg_bullet" ? 0.16 : e.kind === "at_shell" || e.kind === "tank_shell" ? 0.36 : 0.24) * (pal.muzzleSize ?? 1);
  P.flash.add(e.x + e.dx * 0.3, e.h, e.z + e.dz * 0.3, sz * (1 - k * 0.6), pal.muzzle ?? 0xffa040, 0, 0, 0, undefined, undefined, (1 - k) * 0.9);
  if (P.smoke && (e.kind === "at_shell" || e.kind === "tank_shell" || e.kind === "rocket" || e.kind === "missile")) {
    P.smoke.add(e.x + e.dx * (0.3 + 0.3 * k), e.h + 0.1 * k, e.z + e.dz * (0.3 + 0.3 * k), 0.15 + 0.25 * k, mix(pal.smoke, 0.7), 0, 0, 0, undefined, undefined, (1 - k) * 0.6);
  }
}

// Building start: a little dust around the footprint.
export function dust(P, pal, e, age, k) {
  if (!P.smoke) return;
  const n = 4 + 2 * (e.size || 1);
  for (let i = 0; i < n; i++) {
    const a = (i / n) * TAU + rnd(e.seed, i) * 0.5;
    const r = (e.size || 1) * 0.55 + k * 0.6;
    P.smoke.add(e.x + Math.cos(a) * r, 0.15 + k * 0.3, e.z + Math.sin(a) * r, 0.18 + 0.25 * k, pal.dust ?? mix(pal.smoke, 0.8), 0, a, 0, undefined, undefined, (1 - k) * 0.7);
  }
}

// A new unit on the field: an expanding ring in its side colour.
export function spawn(P, pal, e, age, k, color) {
  if (P.ring) P.ring.add(e.x, (e.h || 0) + 0.06, e.z, 0.4 + 1.1 * ease.out(k), color, -Math.PI / 2, 0, 0, undefined, 1, (1 - k) * 0.8);
}

// Burnt hull left where a unit died, smoking, then gone.
export function wreck(P, pal, e, age, k, o = {}) {
  const fade = k > 0.85 ? (1 - k) / 0.15 : 1;
  const jet = e.kind === "jet", y = e.y ?? 0; // on a mountain the jet lies against the slope
  if (P.debris) {
    const L = jet ? 0.9 : e.kind === "tank" ? 0.85 : 0.65, W = jet ? 0.5 : e.kind === "tank" ? 0.62 : 0.45;
    P.debris.add(e.x, y + 0.12, e.z, L * fade, pal.wreck ?? 0x2a2622, 0.1, -e.heading + 0.3, y ? 1.1 : jet ? 0.25 : 0.06, 0.24 * fade, W * fade);
    if (!jet) P.debris.add(e.x + 0.05, 0.3, e.z, 0.32 * fade, pal.wreck2 ?? pal.wreck ?? 0x332d28, 0.2, -e.heading + 0.9, 0.3, 0.16 * fade, 0.3 * fade);
  }
  if (P.decal && !y) P.decal.add(e.x, 0.025, e.z, pal.scorchSize ?? 0.85, pal.scorch ?? 0x201a16, -Math.PI / 2, 0, 0, undefined, 1, (pal.scorchAlpha ?? 0.55) * fade);
  if (P.smoke && age < 420) {
    const step = 7, base = Math.floor(age / step) * step;
    for (let j = 0; j < 9; j++) {
      const em = base - j * step;
      if (em < 0) break;
      const a = age - em; // this puff's own age
      const kk = a / (9 * step);
      const sway = Math.sin((em + e.seed) * 0.37) * 0.25;
      const weak = 1 - age / 420;
      P.smoke.add(e.x + sway * kk + kk * 0.5, y + 0.35 + a * 0.035, e.z + kk * 0.3, (0.18 + 0.4 * kk) * (0.5 + 0.5 * weak) * (pal.smokeShrink ? 1 - kk : 1), mix(pal.smoke, 0.25 + 0.6 * kk), 0, em, 0,
        undefined, undefined, (pal.smokeAlpha ?? 0.85) * (1 - kk) * weak * 0.8);
    }
  }
}

// What stays where a building was: chunks on a dark patch (bigger for the core).
export function rubble(P, pal, e) {
  const size = e.size || 1, n = 3 + size * 3;
  if (P.decal) P.decal.add(e.x, 0.022, e.z, size * 0.75, pal.scorch ?? 0x201a16, -Math.PI / 2, 0, 0, undefined, 1, 0.6);
  if (!P.debris) return;
  const cols = pal.rubble || pal.debris || [0x777777];
  for (let i = 0; i < n; i++) {
    const a = rnd(e.seed, i, 41) * TAU, r = Math.sqrt(rnd(e.seed, i, 42)) * size * 0.45;
    const sc = (0.14 + rnd(e.seed, i, 43) * 0.2) * Math.min(1.6, 0.7 + size * 0.3);
    P.debris.add(e.x + Math.cos(a) * r, sc * 0.35, e.z + Math.sin(a) * r, sc, cols[i % cols.length], rnd(e.seed, i, 44), a, rnd(e.seed, i, 45) * 0.6, sc * 0.7, sc * 0.9);
  }
}

export function crater(P, pal, e) {
  if (P.decal) P.decal.add(e.x, 0.024, e.z, 0.9, pal.crater ?? pal.scorch ?? 0x2a2018, -Math.PI / 2, 0, 0, undefined, 1, 0.75);
  if (P.debris) for (let i = 0; i < 5; i++) {
    const a = rnd(e.seed, i, 51) * TAU;
    P.debris.add(e.x + Math.cos(a) * 0.8, 0.05, e.z + Math.sin(a) * 0.8, 0.12, pal.craterRim ?? 0x5a4a3a, 0, a, 0, 0.5, 1);
  }
}

// Where a side reported an enemy: a pulsing ring on the ground.
export function ping(P, pal, p, k, color) {
  if (!P.ring) return;
  P.ring.add(p.x, 0.07, p.z, 0.5 + 0.9 * ease.out(k), color, -Math.PI / 2, 0, 0, undefined, 1, (1 - k) * 0.85);
  P.ring.add(p.x, 0.07, p.z, 0.35, color, -Math.PI / 2, 0, 0, undefined, 1, (1 - k) * 0.5);
}

// Soft blob on the ground under a jet, smaller and lighter the higher it flies.
export function jetShadow(P, pal, u) {
  if (!P.decal) return;
  P.decal.add(u.x, 0.03, u.z, 0.7, pal.jetShadow ?? 0x000000, -Math.PI / 2, -u.heading, 0, 0.45, 1, pal.jetShadowAlpha ?? 0.35);
}

// Puffs left behind a projectile at fixed ticks along its track (they stay put and fade).
export function shotTrail(P, pal, s, t, o = {}) {
  if (!P.smoke) return;
  const tr = s.tr, step = o.step ?? 1.5, n = o.n ?? 8;
  const base = Math.floor(t / step) * step;
  for (let j = 0; j < n; j++) {
    const at = base - j * step;
    if (at < tr.t0) break;
    const p = shotPos(tr, at);
    const a = t - at, kk = a / (n * step);
    P.smoke.add(p.x, p.h, p.z, ((o.size ?? 0.1) + (o.grow ?? 0.2) * kk) * (pal.smokeShrink ? 1 - kk : 1), mix(o.colors || pal.trail || pal.smoke, kk), 0, at, 0, undefined, undefined, (o.alpha ?? 0.7) * (1 - kk));
  }
}

// Contrail behind a jet from where it was a moment ago.
export function contrail(P, pal, D, u, t, o = {}) {
  if (!P.smoke) return;
  const step = o.step ?? 3, n = o.n ?? 8;
  const base = Math.floor(t / step) * step;
  for (let j = 1; j <= n; j++) {
    const at = base - j * step;
    if (at < 0) break;
    const p = unitPosAt(D, u.id, at);
    if (!p) break;
    const a = t - at, kk = a / ((n + 1) * step);
    const bx = -Math.cos(p.heading) * 0.45, bz = -Math.sin(p.heading) * 0.45;
    P.smoke.add(p.x + bx, JET_ALT + 0.02, p.z + bz, ((o.size ?? 0.09) + (o.grow ?? 0.18) * kk) * (pal.smokeShrink ? 1 - kk : 1), o.color ?? pal.contrail ?? 0xffffff, 0, at, 0, undefined, undefined, (o.alpha ?? 0.55) * (1 - kk));
  }
}

// Default handling of every effect type, for styles that do not draw one themselves.
export function drawDefault(P, pal, e, age, k, ctx, side) {
  switch (e.type) {
    case "bboom": explosion(P, pal, e, age, k, { scale: 0.8 + 0.35 * (e.size || 1), n: 1 + 0.25 * (e.size || 1), rise: 1.8 }); break;
    case "uboom": explosion(P, pal, e, age, k, { scale: e.kind === "tank" ? 1.0 : 0.8, air: e.h > 1, rise: 1.4 }); break;
    case "mine": explosion(P, { ...pal, fire: pal.mineFire ?? pal.fire, smoke: pal.mineSmoke ?? pal.smoke }, e, age, k, { scale: 1.0, rise: 1.2, ringR: 2.4 }); break;
    case "breach": explosion(P, { ...pal, flashSize: (pal.flashSize ?? 2.4) * 0.6 }, e, age, k, { scale: 2.6, n: 2.2, rise: 2.4, ringR: 4 }); break;
    case "impact": impact(P, pal, e, age, k); break;
    case "muzzle": muzzle(P, pal, e, age, k); break;
    case "dust": dust(P, pal, e, age, k); break;
    case "spawn": spawn(P, pal, e, age, k, side ? side(e.side) : 0xffffff); break;
    case "wreck": wreck(P, pal, e, age, k); break;
  }
}
