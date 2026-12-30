// The siege walker faces +X. Each rigid link is one merged mesh. Each world
// shares the geometry between its walkers, while their joints move independently.
import { THREE, clamp, lerp, outlineGeometry, outlineMaterial } from "../kit.js";
import { lerpAngle } from "../data.js";
import { Machine, BOTH, lit } from "./orbit-fort.js";
import { weatheredMesh } from "./frontline-arsenal.js";

const HALF = Math.PI / 2, AXLE = { rx: HALF, seg: 10 }, FACE = { rz: -HALF, seg: 8 };
const BLACK = 0x192338, METAL = 0x536583, EDGE = 0xb9c9dc, BRASS = 0xffb426, IVORY = 0xfff1cc;
const HIP = 0.755, ANKLE = 0.14, LEG = 0.366, ARM = 0.39, FORE = 0.46;
const SHOULDER = 0.558, WIDTH = 0.541, HANDLE = 0.79;

function axle(m, x, y, depth, r, color) {
  m.cyl(r, r, depth, x, y, 0, BLACK, AXLE);
  for (const s of BOTH) {
    m.cyl(r * 0.78, r * 0.78, 0.022, x, y, s * depth / 2, color, AXLE);
    m.cyl(r * 0.39, r * 0.39, 0.032, x, y, s * (depth / 2 + 0.007), EDGE, { rx: HALF, seg: 6 });
  }
}

function boot(m, c) {
  m.plate(0.5, 0.075, 0.317, 0.054, 0.04, 0, BLACK);
  m.plate(0.483, 0.106, 0.307, 0.054, 0.119, 0, c.dark, { top: 0.91 });
  m.plate(0.255, 0.117, 0.315, 0.155, 0.155, 0, c.paint, { rz: -0.23 });
  m.box(0.046, 0.052, 0.268, 0.279, 0.1, 0, EDGE);
  for (const s of BOTH) {
    m.box(0.08, 0.048, 0.027, 0.285, 0.106, s * 0.08, BLACK);
    for (let j = -1; j <= 1; j++) m.box(0.052, 0.063, 0.026, j * 0.121 + 0.05, 0.04, s * 0.153, METAL);
  }
  axle(m, -0.046, ANKLE, 0.286, 0.087, METAL);
}

function thigh(m, c) {
  axle(m, 0, 0, 0.23, 0.111, c.dark);
  m.plate(0.19, 0.25, 0.186, 0, -0.17, 0, METAL);
  m.plate(0.138, 0.217, 0.258, 0.05, -0.167, 0, c.dark, { top: 1.14 });
  m.box(0.038, 0.045, 0.26, 0.118, -0.175, 0, IVORY);
}

function shin(m, c) {
  m.plate(0.205, 0.315, 0.239, 0, -0.194, 0, METAL);
  m.plate(0.17, 0.278, 0.27, 0.063, -0.201, 0, c.paint, { top: 0.88 });
  for (const s of BOTH) {
    m.cyl(0.029, 0.029, 0.318, -0.1, -0.195, 0.084 * s, EDGE);
    m.cyl(0.044, 0.044, 0.163, -0.1, -0.245, 0.084 * s, BLACK);
    m.box(0.09, 0.055, 0.019, 0.064, -0.219, 0.13 * s, c.light);
  }
  axle(m, 0, 0, 0.288, 0.123, BRASS);
  m.plate(0.125, 0.179, 0.222, 0.113, 0.006, 0, c.paint, { rz: 0.15 });
}

function cabin(m, c) {
  // Waist bearing, tapered breastplate and a recessed windscreen below the hatch.
  m.plate(0.379, 0.186, 0.631, -0.024, 0.034, 0, METAL);
  m.cyl(0.247, 0.25, 0.097, 0, 0.143, 0, BLACK);
  m.cyl(0.251, 0.251, 0.039, 0, 0.16, 0, BRASS);
  m.plate(0.55, 0.294, 0.529, -0.014, 0.314, 0, c.dark, { top: 1.22 });
  m.plate(0.731, 0.229, 0.679, 0.014, 0.519, 0, c.paint, { top: 0.94 });
  m.plate(0.655, 0.15, 0.599, 0.012, 0.675, 0, BLACK, { top: 0.83 });
  m.plate(0.635, 0.109, 0.579, 0.033, 0.677, 0, 0x146891, { top: 0.83 });
  m.box(0.026, 0.04, 0.275, 0.32, 0.706, 0, c.lamp, { rz: 0.45 });
  m.box(0.048, 0.136, 0.027, 0.328, 0.682, 0, METAL, { rz: 0.45 });
  m.cyl(0.25, 0.265, 0.059, 0.005, 0.748, 0, c.paint, { seg: 12 });
  m.torus(0.212, 0.023, 0.005, 0.777, 0, BRASS, { rx: HALF });
  m.cyl(0.19, 0.19, 0.008, 0.005, 0.775, 0, BLACK);
  // Twin engine blocks, slatted radiators and exhausts visible from behind.
  for (const s of BOTH) {
    m.box(0.121, 0.085, 0.336, 0.335, 0.497, s * 0.135, c.light, { rx: s * 0.427 });
    m.box(0.086, 0.181, 0.09, 0.283, 0.343, s * 0.17, METAL, { rz: -0.34 });
    m.plate(0.253, 0.463, 0.27, -0.384, 0.48, s * 0.193, c.dark);
    m.plate(0.259, 0.115, 0.267, -0.39, 0.699, s * 0.193, c.paint);
    for (let i = 0; i < 4; i++) m.box(0.048, 0.038, 0.184, -0.514, 0.363 + i * 0.072, s * 0.193, EDGE, { rz: -0.31 });
    m.cyl(0.081, 0.073, 0.126, -0.418, 0.789, s * 0.193, METAL, { seg: 8 });
    m.cyl(0.062, 0.062, 0.016, -0.418, 0.854, s * 0.193, BLACK, { seg: 8 });
    m.box(0.026, 0.038, 0.134, -0.515, 0.695, s * 0.193, c.lamp);
  }
  m.cyl(0.095, 0.107, 0.059, 0.394, 0.47, 0, BLACK, FACE);
  m.cyl(0.068, 0.068, 0.023, 0.431, 0.47, 0, BRASS, FACE);
  m.cyl(0.047, 0.047, 0.012, 0.443, 0.47, 0, c.lamp, FACE);
  m.cyl(0.01, 0.018, 0.415, -0.36, 0.902, -0.26, BLACK, { seg: 5, rz: 0.146 });
  m.sphere(0.029, -0.39, 1.103, -0.26, c.lamp, { ico: 1 });
}

function pilot(m, c) {
  m.cyl(0.132, 0.162, 0.151, 0, 0.79, 0, METAL);
  m.sphere(0.169, 0.016, 0.927, 0, IVORY, { seg: 16 });
  m.sphere(0.154, 0.066, 0.934, 0, BLACK, { sy: 0.776, seg: 16 });
  m.sphere(0.141, 0.088, 0.945, 0, 0x16568a, { sy: 0.634, seg: 16 });
  m.sphere(0.177, -0.023, 1.005, 0, c.paint, { sy: 0.66, seg: 16 });
  for (const s of BOTH) {
    m.cyl(0.077, 0.077, 0.047, 0, 0.936, s * 0.169, BRASS, AXLE);
    m.sphere(0.032, 0.217, 0.947, s * 0.045, c.lamp, { sx: 0.39, sz: 0.56 });
  }
}

function shoulder(m, c) {
  axle(m, 0, -0.023, 0.325, 0.137, EDGE);
  m.plate(0.52, 0.134, 0.383, -0.022, 0.02, 0, c.dark);
  m.plate(0.56, 0.226, 0.429, -0.014, 0.139, 0, c.paint, { top: 0.771 });
  m.plate(0.138, 0.231, 0.441, 0.059, 0.143, 0, c.light, { top: 0.774 });
  for (const s of BOTH) {
    m.cyl(0.109, 0.109, 0.06, 0.011, 0.008, s * 0.199, BLACK, AXLE);
    m.cyl(0.085, 0.085, 0.035, 0.011, 0.008, s * 0.229, EDGE, AXLE);
    m.cyl(0.053, 0.053, 0.03, 0.011, 0.008, s * 0.245, c.dark, { rx: HALF, seg: 6 });
    m.box(0.042, 0.042, 0.022, 0.011, 0.008, s * 0.257, BRASS, { rz: 0.785 });
  }
  for (const i of [-1, 0, 1]) m.box(0.037, 0.017, 0.17, -0.134 + 0.05 * i, 0.251, 0, BLACK);
  m.box(0.037, 0.089, 0.218, 0.235, 0.14, 0, c.dark, { rz: 0.28 });
  m.box(0.042, 0.04, 0.158, 0.24, 0.137, 0, c.lamp, { rz: 0.28 });
}

function arm(m, c) {
  m.plate(0.18, 0.355, 0.184, -0.018, -0.195, 0, METAL);
  m.plate(0.206, 0.158, 0.242, -0.008, -0.215, 0, c.dark);
  m.cyl(0.029, 0.029, 0.278, 0.102, -0.236, 0, EDGE);
  axle(m, 0, -ARM, 0.268, 0.108, BRASS);
}

function gauntlet(m, c) {
  m.plate(0.261, 0.255, 0.253, 0, -0.208, 0, c.paint, { top: 0.835 });
  m.plate(0.27, 0.052, 0.266, 0, -0.314, 0, c.light);
  m.plate(0.213, 0.079, 0.238, 0, -0.361, 0, BLACK);
  m.plate(0.217, 0.195, 0.201, 0, -FORE, 0, METAL);
  for (const i of [-1, 0, 1]) {
    m.box(0.059, 0.101, 0.223, i * 0.072, -FORE - 0.065, 0, BLACK, { r: 0.014 });
    for (const s of BOTH) m.box(0.091, 0.029, 0.015, 0, -0.182 + i * 0.055, s * 0.121, c.dark);
  }
}

function hammer(m, c) {
  // A long piston handle, replaceable steel anvils and a striped safety cage.
  m.cyl(0.041, 0.046, 1.025, 0, 0.312, 0, EDGE);
  m.cyl(0.059, 0.079, 0.071, 0, -0.204, 0, BRASS, { seg: 8 });
  m.cyl(0.066, 0.061, 0.293, 0, 0.026, 0, BLACK);
  for (const y of [0.163, 0.317, 0.54]) m.cyl(0.079, 0.079, 0.047, 0, y, 0, BRASS, { seg: 8 });
  m.cyl(0.096, 0.068, 0.245, 0, 0.446, 0, c.dark, { seg: 8 });
  m.cyl(0.136, 0.094, 0.133, 0, 0.607, 0, METAL, { seg: 8 });
  m.plate(0.572, 0.327, 0.358, 0, HANDLE, 0, BLACK);
  m.plate(0.37, 0.381, 0.405, 0, HANDLE, 0, BRASS);
  m.plate(0.221, 0.034, 0.26, 0, HANDLE + 0.201, 0, METAL);
  for (const s of BOTH) {
    m.plate(0.069, 0.333, 0.352, s * 0.245, HANDLE, 0, c.paint);
    m.plate(0.095, 0.353, 0.377, s * 0.337, HANDLE, 0, EDGE);
    m.plate(0.063, 0.327, 0.348, s * 0.404, HANDLE, 0, METAL);
    for (const i of [-1, 0, 1]) {
      m.box(0.057, 0.213, 0.012, i * 0.104, HANDLE, s * 0.204, BLACK, { rz: -0.368 });
      m.box(0.017, 0.045, 0.251, s * 0.438, HANDLE + i * 0.095, 0, BLACK);
    }
    m.cyl(0.063, 0.063, 0.036, 0, HANDLE, s * 0.214, EDGE, { rx: HALF, seg: 6 });
    m.cyl(0.039, 0.039, 0.041, 0, HANDLE, s * 0.218, c.dark, AXLE);
  }
}

function workshop(style, side, ctx) {
  const attack = side === "attack", orbit = style === "orbit", military = style === "frontline" || style === "military";
  const ink = style === "storybook" || style === "cel";
  const colors = {
    paint: attack ? (military ? 0x337bbe : 0x228bff) : (military ? 0xbf4832 : 0xf34438),
    dark: attack ? 0x183f85 : 0x9e2535, light: military ? 0xc3bb99 : IVORY,
    lamp: orbit ? lit(attack ? 0x62eeff : 0xff9437) : 0x7affff,
  };
  const material = style === "holo" ? new THREE.MeshBasicMaterial({ color: attack ? 0x39c8ff : 0xff6a48, wireframe: true }) :
    ctx.paint || new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.47, metalness: 0.08 });
  const outline = ink && outlineMaterial(0x331831, 0.009);
  const cache = new Map();
  return function part(build, parent, x = 0, y = 0, z = 0) {
    if (!cache.has(build)) {
      const m = new Machine();
      build(m, colors);
      const obj = orbit ? m.mesh() : ctx.frontline ? weatheredMesh(m, ctx, true) : new THREE.Mesh(m.geometry(), material);
      obj.castShadow = obj.receiveShadow = true;
      if (ink) obj.add(new THREE.Mesh(outlineGeometry(obj.geometry), outline));
      cache.set(build, obj);
    }
    const piece = cache.get(build).clone();
    piece.position.set(x, y, z);
    parent.add(piece);
    return piece;
  };
}

function smooth(a, b, t) {
  const v = clamp((t - a) / (b - a), 0, 1);
  return v * v * (3 - 2 * v);
}

export function mech(style, side, ctx) {
  const parts = ctx.mechParts ??= {};
  const part = parts[side] ??= workshop(style, side, ctx);
  const root = new THREE.Group(), hull = new THREE.Group();
  root.add(hull);
  const body = part(cabin, hull);
  part(pilot, body);
  const limbs = BOTH.map(s => {
    const upper = part(arm, body, 0, SHOULDER, s * WIDTH);
    const lower = part(gauntlet, upper, 0, -ARM, 0);
    part(shoulder, body, 0, SHOULDER, s * WIDTH);
    return { upper, lower, thigh: part(thigh, hull), shin: part(shin, hull), foot: part(boot, hull) };
  });
  const tool = part(hammer, limbs[1].lower, 0, -FORE, 0);
  tool.rotation.order = "ZXY";
  function update(t, u) {
    const hit = u.strike, seconds = hit ? (t - hit.tick) / ctx.D.tickRate : 1;
    const wind = smooth(-0.49, -0.2, seconds) * (1 - smooth(-0.2, 0, seconds));
    const slam = smooth(-0.2, 0, seconds) * (1 - smooth(0.045, 0.46, seconds));
    const turn = smooth(-0.49, -0.16, seconds) * (1 - smooth(0.1, 0.49, seconds));
    const reach = Math.sqrt(Math.max(0.16, (hit?.reach || 0) ** 2 - WIDTH ** 2));
    // Turn the hammer-side shoulder into line with the recorded target.
    const bearing = hit ? hit.heading - Math.atan2(WIDTH, reach) : u.heading;
    hull.rotation.y = -lerpAngle(u.heading, bearing, turn);
    const gait = u.walk / 0.88 + u.id * 0.317, moving = smooth(0, 0.029, u.speed);
    const swing = Math.cos(gait * Math.PI * 2) * moving;
    const hip = HIP + 0.031 * Math.abs(swing) - 0.082 * slam;
    body.position.y = hip;
    body.rotation.y = -0.171 * wind + 0.068 * swing * (1 - turn);
    for (let i = 0; i < 2; i++) {
      const { upper, lower, thigh, shin, foot } = limbs[i];
      // Stance travels backwards at exactly the walker's speed. Raise the
      // returning boot and solve both link angles to keep the ankle attached.
      const phase = (gait + i * 0.5) % 1;
      const step = phase < 0.5 ? 0.22 - 0.88 * phase : -0.22 + 0.44 * smooth(0.5, 1, phase);
      const dx = step * moving + BOTH[i] * 0.066 * (1 - moving);
      const lift = phase < 0.5 ? 0 : Math.sin((phase - 0.5) * 2 * Math.PI) ** 2 * 0.13 * moving;
      const dz = BOTH[i] * 0.213, dy = hip - ANKLE - lift;
      const angle = Math.atan2(dx, dy), bend = Math.acos(clamp(Math.hypot(dx, dy) / (2 * LEG), 0, 1));
      thigh.position.set(0, hip, dz);
      thigh.rotation.z = angle + bend;
      shin.position.set(LEG * Math.sin(angle + bend), hip - LEG * Math.cos(angle + bend), dz);
      shin.rotation.z = angle - bend;
      foot.position.set(dx + 0.046, lift, dz);
      upper.rotation.z = -0.42 - BOTH[i] * swing * 0.24;
      lower.rotation.z = i === 0 ? 1.13 : 1.86;
    }
    // Solve the wrist position for the contact pose; interpolate rotations
    // through the overhead wind-up instead of sliding the head through the arm.
    const { upper, lower } = limbs[1];
    const forward = clamp(0.24 + (reach - 0.4) * 0.529, 0.24, 0.767);
    const handleAngle = -Math.PI + Math.asin(forward / HANDLE);
    const wx = reach - forward, wy = (hit?.h ?? 0.8) - HANDLE * Math.cos(handleAngle) - (HIP - 0.082 + SHOULDER);
    const elbow = Math.acos(clamp((wx * wx + wy * wy - ARM * ARM - FORE * FORE) / (2 * ARM * FORE), -1, 1));
    const shoulderAngle = Math.atan2(wx, -wy) - Math.atan2(FORE * Math.sin(elbow), ARM + FORE * Math.cos(elbow));
    const pose = (rest, raised, down) => rest * (1 - wind - slam) + raised * wind + down * slam;
    upper.rotation.z = pose(upper.rotation.z, 1.435, shoulderAngle);
    lower.rotation.z = pose(lower.rotation.z, 1.383, elbow);
    tool.rotation.x = 0.146 * (1 - turn);
    tool.rotation.z = pose(-0.984 + 0.059 * swing, 0.53, handleAngle) - upper.rotation.z - lower.rotation.z;
    limbs[0].upper.rotation.z += 0.84 * wind - 0.45 * slam;
  }
  return { root, hull, update };
}
