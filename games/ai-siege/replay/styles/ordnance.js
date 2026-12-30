// Close-in defence, dual-purpose guns and air ordnance shared by all scene styles. The replay
// supplies the flight intervals, targets and outcomes. Only height is visual.
import { THREE, Model, Particles, rnd } from "../kit.js";
import { bombHeight } from "../data.js";

const HALF = Math.PI / 2, DARK = 0x182637, STEEL = 0x45536a, WHITE = 0xe9f0e9;
const MINT = 0x47ffd8, GOLD = 0xffb526;
const VIOLET = 0xc08aff, PINK = 0xff63aa;
const mesh = (model, material) => {
  const part = new THREE.Mesh(model.geometry(), material);
  part.castShadow = part.receiveShadow = true;
  return part;
};

function weapon(team) {
  const m = new Model();
  m.cyl(0.35, 0.41, 0.14, 0, 0.07, 0, DARK);
  m.cyl(0.33, 0.34, 0.08, 0, 0.16, 0, MINT);
  m.box(0.67, 0.43, 0.66, -0.07, 0.39, 0, team, { r: 0.08 });
  // Pale radar dome, mint sight and two rotary cannon pods.
  m.cyl(0.22, 0.26, 0.12, -0.09, 0.62, 0, DARK);
  m.sphere(0.23, -0.09, 0.68, 0, WHITE);
  m.box(0.19, 0.19, 0.35, 0.23, 0.415, 0, DARK, { r: 0.04 });
  m.box(0.05, 0.092, 0.23, 0.33, 0.422, 0, MINT);
  for (const sign of [-1, 1]) {
    const z = sign * 0.37;
    m.box(0.54, 0.32, 0.19, -0.08, 0.38, z, WHITE, { r: 0.045 });
    m.cyl(0.113, 0.113, 0.056, -0.15, 0.38, sign * 0.467, STEEL, { rx: HALF });
    m.cyl(0.074, 0.074, 0.061, -0.15, 0.38, sign * 0.475, team, { rx: HALF, seg: 6 });
    for (let i = 0; i < 3; i++) m.box(0.025, 0.118, 0.018, 0.054 * i, 0.384, sign * 0.465, DARK, { rz: -0.23 });
    for (const [x, r, length, color] of [[0.18, 0.148, 0.26, STEEL], [0.48, 0.093, 0.43, DARK],
      [0.68, 0.116, 0.105, STEEL], [0.749, 0.096, 0.044, MINT], [0.784, 0.064, 0.031, DARK]]) {
      m.cyl(r, r, length, x, 0.37 + x * 0.48, z, color, { rz: -HALF + 0.45, seg: 8 });
    }
  }
  return m;
}

// A single long rotary barrel, ammunition drums and a violet sight distinguish
// the dual-purpose gun from both the twin AA gun and the radar interceptor.
function autocannon(team) {
  const m = new Model(), axis = { rz: -HALF, seg: 8 };
  m.cyl(0.39, 0.43, 0.15, 0, 0.075, 0, DARK, { seg: 8 });
  m.cyl(0.36, 0.39, 0.08, 0, 0.18, 0, VIOLET, { seg: 8 });
  m.box(0.7, 0.48, 0.55, -0.07, 0.43, 0, team, { r: 0.09 });
  m.box(0.45, 0.12, 0.33, -0.09, 0.68, 0, DARK, { r: 0.03 });
  m.box(0.31, 0.05, 0.13, -0.045, 0.75, 0, VIOLET);
  for (const sign of [-1, 1]) {
    const z = sign * 0.37;
    m.cyl(0.235, 0.235, 0.21, -0.13, 0.43, z, DARK, { rx: HALF, seg: 10 });
    m.cyl(0.2, 0.2, 0.045, -0.13, 0.43, sign * 0.49, VIOLET, { rx: HALF, seg: 10 });
    m.cyl(0.12, 0.12, 0.057, -0.13, 0.43, sign * 0.515, STEEL, { rx: HALF, seg: 6 });
    m.box(0.11, 0.38, 0.12, 0.18, 0.44, sign * 0.29, WHITE, { rz: -0.27 });
  }
  m.cyl(0.16, 0.23, 0.22, 0.34, 0.45, 0, STEEL, axis);
  for (const [y, z] of [[0.53, 0], [0.41, 0.075], [0.41, -0.075]]) {
    m.cyl(0.051, 0.051, 0.8, 0.82, y, z, DARK, axis);
    m.cyl(0.027, 0.027, 0.018, 1.221, y, z, VIOLET, axis);
  }
  m.cyl(0.15, 0.15, 0.12, 0.58, 0.45, 0, VIOLET, axis);
  m.cyl(0.17, 0.17, 0.18, 1.04, 0.45, 0, STEEL, axis);
  m.cyl(0.173, 0.173, 0.062, 1.086, 0.45, 0, WHITE, axis);
  return m;
}

export function defenceGun(ctx, kind, side, truck = null) {
  const team = side === "attack" ? 0x368eed : 0xe45437;
  const dual = kind === "autocannon";
  const material = ctx.defenceMaterial ??= new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.64 });
  const cache = (ctx.defence ??= {})[kind + side] ??= {};
  cache.turret ??= mesh(dual ? autocannon(team) : weapon(team), material);
  const turret = cache.turret.clone();
  if (truck) {
    truck.turret?.removeFromParent();
    truck.turret = turret;
    turret.scale.setScalar(0.68);
    turret.position.set(-0.175, 0.47, 0);
    truck.hull.add(turret);
    return truck;
  }
  if (!cache.base) {
    const m = new Model();
    m.box(1.86, 0.2, 1.86, 0, 0.115, 0, STEEL, { r: 0.08 });
    m.cyl(0.59, 0.82, 0.41, 0, 0.405, 0, DARK, { seg: 8 });
    m.cyl(0.64, 0.64, 0.12, 0, 0.642, 0, team, { seg: 8 });
    m.cyl(0.51, 0.56, 0.16, 0, 0.774, 0, WHITE);
    for (let i = 0; i < 8; i++) {
      const a = i * Math.PI / 4;
      m.box(0.32, 0.26, 0.09, 0.666 * Math.sin(a), 0.406, 0.666 * Math.cos(a), STEEL, { ry: a, rx: -0.49 });
    }
    for (const x of [-0.73, 0.73]) for (const z of [-0.73, 0.73]) {
      m.box(0.29, 0.23, 0.29, x, 0.26, z, team, { r: 0.05 });
      m.cyl(0.075, 0.075, 0.075, x, 0.389, z, dual ? VIOLET : MINT);
    }
    cache.base = mesh(m, material);
  }
  const root = new THREE.Group();
  turret.position.y = 0.83;
  turret.scale.setScalar(1.15);
  root.add(cache.base.clone(), turret);
  return { root, turret };
}

// Two instances per shot, plus one per short flash. Reserve both interpolation
// frames and up to four muzzle / six impact cohorts even at one frame per tick.
export function addAutocannon(P, peak) {
  P.autocannon = new Particles(new THREE.SphereGeometry(1, 6, 4),
    new THREE.MeshBasicMaterial({ depthWrite: false, toneMapped: false }), 14 * peak,
    { alpha: true, renderOrder: 6 });
}

export function drawAutocannonShot(P, s) {
  const yaw = -Math.atan2(s.dz, s.dx), pitch = Math.atan(s.slope);
  const half = 0.46, offset = half * Math.cos(pitch);
  P.autocannon.add(s.x - s.dx * offset, s.h - s.slope * offset, s.z - s.dz * offset,
    half, s.tr.air ? PINK : VIOLET, 0, yaw, pitch, 0.082, 0.082);
  P.autocannon.add(s.x, s.h, s.z, 0.145, WHITE, 0, yaw, pitch, 0.066, 0.066);
}

export function drawAutocannonFlash(P, { e, k }) {
  const muzzle = e.type === "muzzle";
  const offset = muzzle ? (e.h > 1 ? 1.42 : 0.7) : 0;
  P.autocannon.add(e.x + offset * e.dx, e.h, e.z + offset * e.dz, 0.22 * (1 - k),
    muzzle ? WHITE : e.h > 1 ? PINK : VIOLET, 0, 0, 0, undefined, undefined, 1 - k);
}

function bomb() {
  const m = new Model();
  m.cyl(0.148, 0.148, 0.37, 0, -0.077, 0, GOLD);
  m.sphere(0.147, 0, -0.259, 0, GOLD, { sy: 1.18 });
  m.cyl(0.15, 0.15, 0.05, 0, -0.2, 0, DARK);
  m.cyl(0.15, 0.15, 0.045, 0, 0.056, 0, WHITE);
  m.cyl(0.057, 0.148, 0.23, 0, 0.22, 0, STEEL);
  for (const ry of [0, HALF]) m.box(0.34, 0.17, 0.031, 0, 0.326, 0, DARK, { ry });
  m.cyl(0.115, 0.115, 0.045, 0, 0.405, 0, GOLD, { seg: 8 });
  return m.geometry();
}

export function addOrdnance(P, D) {
  const capacity = Math.max(1, D.uStatic.size + D.bStatic.size);
  const glow = () => new THREE.MeshBasicMaterial({ depthWrite: false, toneMapped: false });
  P.bombs = new Particles(bomb(), new THREE.MeshStandardMaterial({ vertexColors: true }), capacity,
    { colors: false, castShadow: true });
  P.rack = new Particles(new THREE.BoxGeometry(0.33, 0.22, 0.108),
    new THREE.MeshStandardMaterial({ color: STEEL }), capacity, { colors: false });
  P.ordRing = new Particles(new THREE.RingGeometry(0.967, 1, 72), glow(), 2 * capacity, { alpha: true, renderOrder: 5 });
  P.tracer = new Particles(new THREE.SphereGeometry(1, 7, 5), glow(), 16 * capacity, { alpha: true, renderOrder: 6 });
}

export function payload(P, handle) {
  const { position: p } = handle.root;
  const { x: bank, y: yaw } = handle.hull.rotation;
  const support = -0.178 * Math.sin(bank);
  P.rack.add(p.x + support * Math.sin(yaw), p.y - 0.178 * Math.cos(bank), p.z + support * Math.cos(yaw),
    1, null, bank, yaw);
  const offset = -0.365 * Math.sin(bank);
  P.bombs.add(p.x + offset * Math.sin(yaw), p.y - 0.365 * Math.cos(bank), p.z + offset * Math.cos(yaw),
    1, null, bank, yaw, HALF);
}

function tracer(P, e, k, alpha) {
  const dx = (e.tx - e.x) * k, dy = (e.th - e.h) * k, dz = (e.tz - e.z) * k;
  const yaw = -Math.atan2(dz, dx), pitch = Math.atan2(dy, Math.hypot(dx, dz));
  const len = Math.hypot(dx, dy, dz);
  P.tracer.add(e.x + dx / 2, e.h + dy / 2, e.z + dz / 2, len / 2, MINT, 0, yaw, pitch, 0.037, 0.037, alpha);
  if (k < 1) P.tracer.add(e.x + dx, e.h + dy, e.z + dz, 0.105, WHITE);
}

export function drawOrdnance(P, { e, age, k }, t) {
  const ring = (radius, color, opacity) => P.ordRing.add(e.x, 0.065, e.z, radius, color, -HALF, 0, 0, undefined, 1, opacity);
  if (e.type === "bomb_drop") {
    const progress = age / (e.impactTick - e.tick);
    P.bombs.add(e.x, bombHeight(e, t), e.z, 1, null, 0, -e.heading, HALF * (1 - progress) ** 4);
    ring(e.radius, GOLD, 0.85);
    ring(e.radius * (1 - progress), WHITE, 0.7);
  } else if (e.type === "intercept_fire") tracer(P, e, k, 1);
  else if (e.type === "intercept_hit") {
    if (k < 0.3) tracer(P, e, 1, 1 - k / 0.3);
    P.tracer.add(e.tx, e.th, e.tz, 0.33 * (1 - k), WHITE, 0, 0, 0, undefined, undefined, 1 - k);
    for (let i = 0; i < 10; i++) {
      const yaw = i * Math.PI / 5, pitch = (rnd(e.seed, i) - 0.5) * 2.4;
      const r = 0.25 + 0.75 * k, d = r * Math.cos(pitch);
      P.tracer.add(e.tx + d * Math.cos(yaw), e.th + r * Math.sin(pitch), e.tz - d * Math.sin(yaw),
        0.21, MINT, 0, yaw, pitch, 0.041, 0.041, 1 - k);
    }
  } else {
    if (e.kind === "bomb" && k < 0.5) ring(e.radius, GOLD, 1 - 2 * k);
    return false;
  }
  return true;
}
