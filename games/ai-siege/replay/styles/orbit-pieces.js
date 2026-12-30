// Expedition vehicles and coil weapons. All weapons and airframes face +X.
import { THREE, mat } from "../kit.js";
import { Machine, BOTH, TAU, DARK, STEEL, RIM, WHITE, ATTACK, DEFENSE, lit, reactor } from "./orbit-fort.js";
export { wall } from "./orbit-fort.js";

const X = { rz: -TAU / 4, seg: 10 }, Z = { rx: TAU / 4, seg: 10 };
const caches = new WeakMap();
function cached(ctx, key, build) {
  if (!caches.has(ctx)) caches.set(ctx, new Map());
  const cache = caches.get(ctx);
  if (!cache.has(key)) {
    const m = new Machine();
    build(m);
    cache.set(key, m.mesh());
  }
  return cache.get(key).clone();
}

function pedestal(m, team, high, size) {
  const r = high ? 0.451 : 0.808, h = high ? 1.194 : 0.482;
  m.plate(size * 0.954, 0.134, size * 0.954, 0, 0.069, 0, DARK, { cut: size * 0.237 });
  m.cyl(0.687 * r, r, h - 0.09, 0, (h + 0.09) / 2, 0, STEEL, { seg: 8, ry: TAU / 16 });
  for (let k = 0; k < 8; k++) {
    const ry = k * TAU / 8, x = Math.sin(ry), z = Math.cos(ry);
    const cover = k % 2 === 0;
    m.plate(0.535 * r, h * 0.744, 0.362 * r, 0.851 * r * x, h * 0.566, 0.851 * r * z,
      cover ? team.paint : WHITE, { ry, rx: high ? -0.144 : -0.562, top: 0.881 });
    if (high) {
      m.box(0.047, 0.454, 0.053, 0.466 * x, 0.63, 0.466 * z, cover ? lit(team.lamp) : DARK, { ry, rx: -0.144 });
    } else {
      m.box(0.248, 0.047, 0.057, 0.831 * x, 0.282, 0.831 * z, cover ? lit(team.lamp) : DARK, { ry, rx: -0.562 });
    }
  }
  m.cyl(0.823 * r, 0.903 * r, 0.121, 0, h - 0.045, 0, DARK, { seg: 16 });
  m.cyl(0.712 * r, 0.745 * r, 0.072, 0, h + 0.045, 0, RIM, { seg: 16 });
  m.torus(0.798 * r, 0.019, 0, h + 0.014, 0, lit(team.lamp), { rx: TAU / 4, ts: 24, rs: 4 });
}

// Two distinct insulated rails enclose a bright acceleration gap.
function rail(m, team) {
  m.plate(0.918, 0.386, 0.748, -0.043, 0, 0, STEEL, { top: 0.842 });
  m.plate(0.734, 0.198, 0.662, -0.108, 0.158, 0, WHITE, { top: 0.848 });
  m.plate(0.409, 0.081, 0.282, -0.167, 0.277, 0, team.paint);
  m.box(1.034, 0.048, 0.067, 0.919, 0, 0, lit(team.lamp, 5));
  for (const i of BOTH) {
    m.plate(0.661, 0.346, 0.21, -0.031, 0.012, i * 0.362, team.paint, { top: 0.839 });
    m.cyl(0.133, 0.133, 0.064, 0.113, 0.016, i * 0.451, DARK, Z);
    m.cyl(0.076, 0.076, 0.035, 0.113, 0.016, i * 0.482, lit(team.lamp), Z);
    for (let j = 0; j < 3; j++) m.box(0.036, 0.156, 0.046, -0.249 + j * 0.079, 0.031, i * 0.461, DARK, { rz: -0.32 });
    const z = i * 0.128;
    m.plate(1.272, 0.174, 0.128, 0.924, 0, z, DARK);
    m.box(0.808, 0.049, 0.022, 1.052, 0.009, i * 0.194, lit(team.lamp));
    for (let j = 0; j < 4; j++) {
      m.plate(0.107, 0.216, 0.181, 0.436 + j * 0.143, 0, z, j === 0 ? team.paint : RIM);
    }
    m.plate(0.367, 0.238, 0.183, 1.361, 0, z, WHITE, { top: 0.923 });
    m.box(0.065, 0.084, 0.111, 1.547, 0, z, lit(team.lamp));
    m.box(0.063, 0.247, 0.189, 1.273, 0, z, team.paint);
  }
}

function gun(m, type, team) {
  if (type === "at_gun") return rail(m, team);
  const mg = type === "mg_tower", missile = type === "missile";
  m.plate(mg ? 0.545 : 0.75, mg ? 0.281 : 0.398, mg ? 0.542 : 0.784, 0, -0.083, 0, team.paint, { top: 0.773 });
  m.cyl(mg ? 0.26 : 0.37, mg ? 0.23 : 0.416, mg ? 0.187 : 0.244, 0, mg ? -0.117 : -0.322, 0, DARK);
  if (missile) {
    const rack = new Machine();
    rack.plate(1.036, 0.581, 0.943, 0, 0, 0, WHITE);
    rack.plate(0.061, 0.552, 0.918, 0.512, 0, 0, DARK);
    for (const i of BOTH) {
      rack.plate(0.123, 0.598, 0.958, i * 0.293, 0, 0, team.paint);
      for (let j = -1; j <= 1; j++) {
        rack.cyl(0.113, 0.113, 0.081, 0.533, i * 0.126, j * 0.266, STEEL, X);
        rack.cyl(0.073, 0.074, 0.088, 0.544, i * 0.126, j * 0.266, lit(team.lamp), X);
      }
    }
    m.parts.push(rack.geometry().rotateZ(0.433).translate(0, 0.065, 0));
    return;
  }
  const length = mg ? 0.641 : 1.068, r = mg ? 0.047 : 0.074;
  for (const i of BOTH) {
    const barrel = new Machine();
    barrel.cyl(r, 1.4 * r, length, length / 2, 0, 0, STEEL, X);
    barrel.cyl(r * 1.38, r * 1.38, 0.108, length, 0, 0, DARK, X);
    barrel.cyl(r * 0.89, r * 0.89, 0.03, length + 0.056, 0, 0, lit(team.lamp), X);
    barrel.plate(0.48 * length, r * 3.65, r * 3.62, 0.283 * length, 0, 0, WHITE);
    barrel.box(0.182, 0.037, 0.033, 0.304 * length, 0, r * 1.84 * i, team.dark);
    m.parts.push(barrel.geometry().rotateZ(mg ? 0.036 : 0.803).translate(0, 0.067, (mg ? 0.111 : 0.255) * i));
  }
  m.plate(0.231, 0.133, 0.202, -0.117, 0.153, 0, DARK);
  m.box(0.032, 0.062, 0.148, -0.003, 0.16, 0, lit(team.lamp));
}

export function building(type, side, size, s, ctx) {
  const team = side === "attack" ? ATTACK : DEFENSE;
  if (type === "core") return reactor(team);
  const root = new THREE.Group(), mg = type === "mg_tower";
  root.add(cached(ctx, [type, side, size].join(":"), m => pedestal(m, team, mg, size)));
  const turret = cached(ctx, "gun:" + type + side, m => gun(m, type, team));
  turret.position.y = mg ? 1.45 : type === "at_gun" ? 0.72 : 1.0;
  root.add(turret);
  return { root, turret };
}

// The upper and lower chines converge to a thin blade beyond the cockpit.
function nose(m, team) {
  const section = (x, y, w, h) => [
    [x, y + h, 0], [x, y + 0.522 * h, w * 0.82], [x, y, w],
    [x, y - 0.736 * h, w * 0.49], [x, y - 0.736 * h, -w * 0.49],
    [x, y, -w], [x, y + 0.522 * h, -w * 0.82],
  ];
  let back = section(0.221, 0.039, 0.26, 0.173);
  for (const [front, tint] of [
    [section(0.609, 0.006, 0.158, 0.115), WHITE],
    [section(0.699, 0.002, 0.132, 0.097), team.paint],
    [section(1.072, -0.024, 0.009, 0.008), RIM],
  ]) {
    for (let k = 0; k < back.length; k++) {
      const j = (k + 1) % back.length;
      const p = [...back[k], ...back[j], ...front[j], ...back[k], ...front[j], ...front[k]];
      const color = k === 3 ? DARK : k === 2 || k === 4 ? team.dark : tint;
      m.add(new THREE.BufferGeometry().setAttribute("position", new THREE.Float32BufferAttribute(p, 3)), color);
    }
    back = front;
  }
}

// Swept, forked interceptor with a ventral keel and two independent nacelles.
function aircraft(m, team) {
  const panel = (outline, y, depth, color) => {
    const shape = new THREE.Shape(outline.map(([x, z]) => new THREE.Vector2(x, -z)));
    const g = new THREE.ExtrudeGeometry(shape, { depth, bevelEnabled: false });
    m.add(g, color, mat(0, y, 0, -TAU / 4));
  };
  nose(m, team);
  m.plate(0.97, 0.148, 0.306, -0.125, -0.012, 0, STEEL, { top: 0.824 });
  panel([[0.343, 0], [0.24, 0.243], [-0.446, 0.133], [-0.446, -0.133], [0.24, -0.243]], 0.013, 0.094, WHITE);
  m.plate(0.646, 0.221, 0.32, 0.119, 0.183, 0, DARK, { top: 0.458, cut: 0.108 });
  m.plate(0.423, 0.075, 0.206, 0.116, 0.265, 0, team.dark, { top: 0.616 });
  m.box(0.19, 0.017, 0.066, 0.107, 0.304, 0, lit(team.lamp, 1.62));
  for (const i of BOTH) {
    const wing = (outline, y, h, color) => panel(outline.map(([x, z]) => [x, i * z]), y, h, color);
    wing([[0.667, 0.085], [-0.421, 0.967], [-0.731, 0.934], [-0.403, 0.57], [-0.683, 0.187]], -0.044, 0.079, team.paint);
    wing([[0.31, 0.369], [-0.43, 0.967], [-0.503, 0.953], [-0.091, 0.507]], 0.035, 0.014, WHITE);
    wing([[-0.139, 0.49], [-0.499, 0.826], [-0.273, 0.489]], 0.035, 0.014, team.dark);
    wing([[0.553, 0.123], [0.461, 0.285], [0.298, 0.37], [0.297, 0.136]], 0.05, 0.048, team.paint);
    m.box(0.292, 0.026, 0.027, 0.144, 0.215, i * 0.112, lit(team.lamp, 1.435), { rz: -0.088 });
    const z = 0.32 * i;
    m.plate(1.018, 0.218, 0.282, -0.173, 0, z, STEEL, { top: 0.74 });
    m.plate(0.726, 0.116, 0.227, -0.108, 0.094, z, team.paint, { top: 0.825 });
    m.box(0.414, 0.019, 0.042, -0.133, 0.154, z, lit(team.lamp));
    m.cyl(0.147, 0.126, 0.277, -0.67, 0, z, DARK, X);
    m.cyl(0.125, 0.122, 0.053, -0.779, 0, z, RIM, X);
    m.cyl(0.097, 0.097, 0.041, -0.8, 0, z, lit(team.lamp, 5), X);
    m.plate(0.393, 0.252, 0.063, -0.461, 0.167, i * 0.431, WHITE, { rx: i * 0.567, rz: 0.582, top: 0.587 });
    m.box(0.206, 0.093, 0.063, -0.538, 0.269, i * 0.487, team.paint, { rx: i * 0.567, rz: 0.582 });
    m.box(0.259, 0.036, 0.044, -0.5, 0.038, i * 0.914, lit(team.lamp));
  }
}

function chassis(m, team, type) {
  const tank = type === "tank", truck = type === "gun_truck";
  const length = tank ? 1.22 : truck ? 1.36 : 0.99;
  m.plate(length, 0.223, 0.626, 0, 0.24, 0, DARK);
  m.plate(length, 0.21, 0.663, 0.019, 0.343, 0, team.paint, { top: 0.837 });
  for (const i of BOTH) {
    if (tank) {
      // Separated track pods and independent suspension armour.
      for (const j of BOTH) {
        const x = j * 0.336, z = i * 0.376;
        m.plate(0.599, 0.207, 0.221, x, 0.121, z, DARK);
        for (const k of [-1, 0, 1]) {
          m.cyl(0.084, 0.084, 0.061, x + k * 0.166, 0.137, i * 0.48, STEEL, Z);
          m.cyl(0.046, 0.046, 0.026, x + k * 0.166, 0.137, i * 0.512, RIM, Z);
        }
        m.plate(0.613, 0.213, 0.303, x, 0.3, z, team.paint, { top: 0.801 });
        m.plate(0.386, 0.044, 0.189, x - 0.018, 0.414, z, WHITE);
        m.box(0.354, 0.047, 0.026, x, 0.293, i * 0.515, lit(team.lamp));
      }
    } else {
      for (const x of truck ? [-0.43, 0, 0.43] : [-0.308, 0.308]) {
        const z = 0.317 * i;
        m.cyl(0.164, 0.164, 0.15, x, 0.164, z, DARK, Z);
        m.cyl(0.112, 0.112, 0.026, x, 0.164, i * 0.395, RIM, Z);
        m.cyl(0.07, 0.07, 0.034, x, 0.164, i * 0.406, team.dark, Z);
        m.torus(0.075, 0.014, x, 0.164, i * 0.421, lit(team.lamp), { ts: 10, rs: 4 });
      }
      m.plate(length * 0.918, 0.077, 0.138, 0, 0.352, i * 0.319, WHITE);
    }
    m.box(0.079, 0.062, 0.153, length / 2 - 0.043, 0.314, i * 0.181, lit(team.lamp));
  }
  for (let k = 0; k < 4; k++) m.box(0.033, 0.039, 0.319, -length * 0.388 + k * 0.056, 0.447, 0, STEEL);
  if (tank || truck) m.cyl(0.224, 0.267, truck ? 0.25 : 0.066, truck ? -0.179 : 0, truck ? 0.555 : 0.47, 0, STEEL);
  if (truck) {
    m.plate(0.427, 0.207, 0.584, 0.427, 0.497, 0, DARK, { top: 0.753 });
    m.plate(0.374, 0.082, 0.491, 0.433, 0.612, 0, WHITE);
    m.box(0.044, 0.051, 0.344, 0.618, 0.522, 0, lit(team.lamp));
  }
}

function scout(m, team) {
  m.plate(0.437, 0.19, 0.384, -0.068, 0, 0, team.dark, { top: 0.668 });
  m.plate(0.316, 0.078, 0.292, -0.094, 0.099, 0, WHITE);
  m.box(0.136, 0.037, 0.092, -0.078, 0.136, 0, lit(team.lamp));
  for (const i of BOTH) {
    m.cyl(0.035, 0.045, 0.401, 0.306, 0, i * 0.079, STEEL, X);
    m.cyl(0.045, 0.045, 0.061, 0.495, 0, i * 0.079, lit(team.lamp), X);
  }
}

export function unit(type, side, s, ctx, module) {
  const team = side === "defense" ? DEFENSE : ATTACK;
  const root = new THREE.Group(), hull = new THREE.Group();
  root.add(hull);
  hull.add(cached(ctx, "hull:" + type + side, m => type === "jet" ? aircraft(m, team) : chassis(m, team, type)));
  if (type === "jet") return { root, hull, turret: null };
  const tank = type === "tank", truck = type === "gun_truck";
  const kind = tank ? "at_gun" : truck ? module || "at_gun" : "scout";
  const turret = cached(ctx, "gun:" + kind + side, m => kind === "scout" ? scout(m, team) : gun(m, kind, team));
  turret.position.set(truck ? -0.179 : 0, tank ? 0.62 : truck ? 0.8 : 0.55, 0);
  turret.scale.setScalar(tank ? 0.657 : truck ? 0.685 : 1);
  hull.add(turret);
  return { root, hull, turret };
}

export function mine(side, ctx) {
  const team = side === "attack" ? ATTACK : DEFENSE;
  const root = cached(ctx, "mine:" + side, m => {
    m.cyl(0.209, 0.285, 0.093, 0, 0.047, 0, DARK, { seg: 6 });
    m.cyl(0.146, 0.178, 0.043, 0, 0.106, 0, team.paint, { seg: 6 });
    m.torus(0.167, 0.016, 0, 0.121, 0, lit(team.lamp), { rx: TAU / 4, ts: 12, rs: 4 });
  });
  const lens = cached(ctx, "mine-lens:" + side, m => m.sphere(0.064, 0, 0, 0, lit(team.lamp, 5), { ico: 1 }));
  lens.position.y = 0.146;
  root.add(lens);
  root.userData.update = tick => lens.scale.setScalar(0.58 + 0.42 * Math.cos(tick * 0.185));
  return root;
}

export function shot(kind, side, ctx) {
  const team = side === "attack" ? ATTACK : DEFENSE;
  return cached(ctx, "shot:" + kind + side, m => {
    if (kind === "rocket" || kind === "missile") {
      const length = kind === "rocket" ? 0.43 : 0.57, tail = kind === "rocket" ? -0.205 : -0.276;
      m.cyl(0.043, 0.062, length - 0.13, tail + (length - 0.13) / 2, 0, 0, WHITE, X);
      m.cone(0.046, 0.13, tail + length - 0.065, 0, 0, team.paint, X);
      m.cyl(0.046, 0.046, 0.018, tail, 0, 0, lit(team.lamp, 5), X);
      for (const i of BOTH) m.box(0.126, 0.02, 0.082, tail + 0.067, 0, 0.067 * i, STEEL);
    } else {
      const r = kind === "mg_bullet" ? 0.023 : kind === "car_shell" ? 0.036 : 0.053;
      m.cyl(r, r * 0.688, r * 5, 0, 0, 0, lit(team.lamp, 5), X);
      m.cone(r, r * 1.926, r * 3.449, 0, 0, lit(0xf8ffff), X);
    }
  });
}
