// Sloped armour, ammunition boxes, concrete revetments and the command bunker.
// The shared World controls translation, steering, turret aim and construction.
import { THREE, Model, canvasTexture, mat, noise2, rnd } from "../kit.js";

const HALF_PI = Math.PI / 2;
const STEEL = 0x474e51, DARK = 0x25292c, TYRE = 0x17181a, GREY = 0x83837e, GLASS = 0x163446;
const IVORY = 0xe7dcbf, CEMENT = 0xbeb9a7, AMBER = 0xffba39;
const SIDES = {
  attack: { plate: 0x2475bb, shade: 0x173f65, stripe: 0x349dff, trim: 0x7cbdec },
  defense: { plate: 0xb03527, shade: 0x70231d, stripe: 0xef412d, trim: 0xe29269 },
};

export function prepareMaterials(ctx) {
  const map = canvasTexture(192, 192, (g, w, h) => {
    const img = g.createImageData(w, h);
    for (let y = 0, p = 0; y < h; y++) for (let x = 0; x < w; x++) {
      const chip = rnd(x, y, 44) < 0.023 ? 87 : 0;
      const v = 186 + noise2(x / 14, y / 12, 41) * 52 + rnd(x, y, 43) * 41 - chip;
      img.data[p++] = v;
      img.data[p++] = v;
      img.data[p++] = v;
      img.data[p++] = 255;
    }
    g.putImageData(img, 0, 0);
    for (let i = 0; i < 80; i++) {
      g.fillStyle = i % 2 ? "#efe8cf52" : "#503e282d";
      g.fillRect(rnd(i, 8) * w, rnd(i, 12) * h, 1 + rnd(i, 29) * 3, 1 + rnd(i, 4) ** 3 * 28);
    }
  }, { repeat: [1, 1] });
  const opts = { map, vertexColors: true, flatShading: true };
  ctx.frontline = {
    stone: new THREE.MeshStandardMaterial({ ...opts, roughness: 0.91, metalness: 0.025 }),
    armour: new THREE.MeshStandardMaterial({ ...opts, roughness: 0.47, metalness: 0.23 }),
    cache: new Map(),
  };
}

// Project UVs on the dominant plane of each face after the kit has merged it.
export function weatheredMesh(model, ctx, metal = false) {
  const g = model.geometry(), p = g.attributes.position, n = g.attributes.normal;
  const uv = new Float32Array(p.count * 2);
  const scale = metal ? 1.16 : 0.48;
  for (let i = 0; i < p.count; i++) {
    const nx = Math.abs(n.getX(i)), ny = Math.abs(n.getY(i)), nz = Math.abs(n.getZ(i));
    uv[2 * i] = scale * (nx > Math.max(ny, nz) ? p.getZ(i) : p.getX(i));
    uv[2 * i + 1] = scale * (ny > Math.max(nx, nz) ? p.getZ(i) : p.getY(i));
  }
  g.setAttribute("uv", new THREE.BufferAttribute(uv, 2));
  const obj = new THREE.Mesh(g, metal ? ctx.frontline.armour : ctx.frontline.stone);
  obj.castShadow = obj.receiveShadow = true;
  return obj;
}

// Two octagonal rings form a cast body with sloping sides and clipped corners.
function plate(m, x, y, z, w, h, d, taper, color) {
  const ring = (k, yy) => [[-0.72,-1],[-1,-0.72],[-1,0.72],[-0.72,1],[0.72,1],[1,0.72],[1,-0.72],[0.72,-1]]
    .map(([u, v]) => [x + 0.5 * u * w * k, yy, z + 0.5 * v * d * k]);
  const b = ring(1, y), a = ring(taper, y + h), vertices = [];
  for (let i = 0; i < 8; i++) {
    const k = (i + 1) % 8;
    vertices.push(...b[i], ...b[k], ...a[i], ...a[i], ...b[k], ...a[k]);
    vertices.push(...a[i], ...a[k], x, y + h, z, ...b[k], ...b[i], x, y, z);
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.Float32BufferAttribute(vertices, 3));
  m.add(g, color);
}

export function wall(ctx) {
  const m = new Model();
  m.box(0.999, 0.19, 0.999, 0, 0.095, 0, 0x726958);
  m.box(0.975, 0.51, 0.975, 0, 0.43, 0, 0xb2ab98);
  m.box(0.948, 0.088, 0.948, 0, 0.706, 0, 0x57534c);
  m.box(0.995, 0.118, 0.995, 0, 0.797, 0, 0xcac0a9);
  m.box(0.80, 0.025, 0.80, 0, 0.86, 0, 0x918777);
  for (const s of [-1, 1]) {
    for (const t of [-1, 1]) {
      m.box(0.042, 0.044, 0.976, s * 0.341, 0.592, 0, STEEL);
      m.box(0.976, 0.044, 0.042, 0, 0.592, t * 0.341, STEEL);
      m.box(0.51, 0.083, 0.217, s * 0.224, 0.889, t * 0.217, 0xb49b73, { ry: t * 0.06, r: 0.039, seg: 2 });
    }
  }
  // The wall batch follows bStatic order. Vary individual panel finish and
  // local UV origin without splitting the wall into separate draw calls.
  const obj = weatheredMesh(m, ctx);
  obj.material = obj.material.clone();
  obj.material.onBeforeCompile = shader => {
    shader.vertexShader = shader.vertexShader.replace("#include <color_vertex>", `
      #include <color_vertex>
      float panel = float(gl_InstanceID);
      vMapUv += vec2(fract(panel * 0.35), fract(panel * 0.21));
      vColor.rgb *= 0.74 + 0.35 * fract(panel * 0.654);
      if (position.y > 0.74 && mod(panel, 5.) < 1.) vColor.rgb *= vec3(1., .09, .065);
      if (position.y > 0.865 && mod(panel, 4.) < 1.) vColor.rgb *= vec3(.32, .36, .34);
    `);
  };
  return [obj];
}

function commandPost(m, team) {
  plate(m, 0, 0, 0, 3, 0.34, 3, 0.93, GREY);
  plate(m, 0, 0.34, 0, 2.82, 0.91, 2.82, 0.84, CEMENT);
  plate(m, 0, 1.25, 0, 2.47, 0.125, 2.47, 1, team.plate);
  plate(m, 0, 1.375, 0, 2.18, 0.34, 2.18, 1, GLASS);
  plate(m, 0, 1.715, 0, 2.55, 0.18, 2.55, 0.95, STEEL);
  plate(m, 0, 1.895, 0, 2.46, 0.16, 2.46, 0.85, CEMENT);
  m.box(2.68, 0.32, 1.14, 0, 0.84, 0, DARK);
  for (let i = -3; i <= 3; i++) m.box(2.71, 0.13, 0.085, 0, 0.84, i * 0.142, i % 2 ? AMBER : STEEL);
  for (const s of [-1, 1]) {
    for (const k of [-1, 1]) {
      m.box(0.35, 1.22, 0.4, s * 0.82, 0.71, k * 1.21, 0x928c7e, { rx: -0.22 * k });
      m.box(0.4, 1.22, 0.35, k * 1.21, 0.71, s * 0.82, 0x928c7e, { rz: 0.22 * k });
    }
    for (let i = -2; i <= 2; i++) {
      m.box(0.04, 0.34, 0.09, i * 0.34, 1.542, s * 1.1, STEEL);
      m.box(0.09, 0.34, 0.04, s * 1.1, 1.542, i * 0.34, STEEL);
    }
    m.box(1.13, 0.98, 0.23, 0, 0.58, s * 1.38, STEEL);
    m.box(0.89, 0.77, 0.2, 0, 0.48, s * 1.42, DARK);
    for (let i = 0; i < 6; i++) m.box(0.84, 0.062, 0.215, 0, 0.23 + i * 0.104, s * 1.43, STEEL);
    m.box(1.34, 0.12, 0.46, 0, 1.10, s * 1.44, GREY);
    m.box(0.94, 0.049, 0.09, 0, 1.02, s * 1.5, AMBER);
    for (let j = -4; j <= 4; j++) m.box(0.065, 0.126, 0.038, j * 0.132, 1.1, s * 1.674, j % 2 ? AMBER : DARK, { rz: 0.45 });
    for (let k = -2; k <= 2; k++) m.box(0.08, 0.047, 2.26, k * 0.34 + 0.17, 1.61, 0, 0x56808b);
    m.box(1.49, 0.09, 0.08, 0, 2.20, s * 0.847, DARK);
    for (let j = -2; j <= 2; j++) m.box(0.035, 0.18, 0.035, j * 0.34, 2.118, s * 0.847, DARK);
  }
  // Baffled vents, armoured shutters and the observation deck.
  plate(m, -0.22, 2.055, 0.05, 1.39, 0.33, 1.47, 0.92, team.shade);
  plate(m, -0.22, 2.385, 0.05, 1.44, 0.102, 1.49, 0.92, team.plate);
  for (const s of [-1, 1]) {
    m.box(0.51, 0.034, 0.15, -0.22 + 0.197 * s, 2.498, 0.05, IVORY, { ry: -0.63 * s });
    m.box(0.37, 0.23, 0.61, 0.78, 2.13, s * 0.4, STEEL);
    for (let j = -2; j <= 2; j++) m.box(0.35, 0.041, 0.047, 0.78, 2.26, s * 0.4 + j * 0.1, GREY);
  }
  m.cyl(0.035, 0.064, 1.12, -0.71, 2.89, -0.37, STEEL, { seg: 6 });
  m.cyl(0.063, 0.061, 0.14, -0.71, 3.42, -0.37, AMBER, { seg: 6 });
  m.cyl(0.021, 0.034, 0.81, 0.92, 2.48, 0.65, STEEL, { seg: 5 });
  m.cyl(0.06, 0.059, 0.095, 0.92, 2.9, 0.65, AMBER, { seg: 6 });
  for (const z of [-0.38, 0.38]) m.box(0.15, 0.19, 0.29, -0.93, 2.17, z, DARK);
  // Dark exposed aggregate and small shell scars near the entrance.
  for (let i = 0; i < 21; i++) {
    const y = 0.33 + rnd(i, 41) * 0.69, z = (i % 2 ? 1 : -1) * (0.53 + rnd(i, 42) * 0.38);
    m.sphere(0.022 + rnd(i, 43) * 0.044, -1.425 + 0.24 * (y - 0.32), y, z, i % 4 ? 0x554737 : 0xe9d5b9, { ico: 0 });
  }
}

function weapon(top, type, team, y) {
  const antiAir = type === "aa_gun", small = type === "mg_tower";
  top.cyl(0.26, 0.34, 0.17, 0, y - 0.15, 0, DARK, { seg: 10 });
  plate(top, -0.07, y - 0.15, 0, 0.74, 0.33, 0.66, 0.84, team.plate);
  if (type === "missile") {
    for (const s of [-1, 1]) {
      top.box(1.19, 0.47, 0.49, 0, y + 0.17, 0.28 * s, team.shade, { rz: 0.38 });
      top.box(0.23, 0.49, 0.51, -0.07, y + 0.14, 0.28 * s, team.stripe, { rz: 0.38 });
      for (const k of [-1, 1]) for (const j of [-1, 1]) {
        top.cyl(0.088, 0.088, 0.13, 0.54 - j * 0.046, y + 0.4 + j * 0.12, s * 0.28 + k * 0.11, DARK, { rz: -HALF_PI + 0.38, seg: 8 });
      }
    }
    return;
  }
  const elevation = antiAir ? 0.73 : 0.028;
  const radius = antiAir || small ? 0.049 : 0.074;
  const length = antiAir ? 1.01 : small ? 0.75 : 1.39;
  for (const z of antiAir ? [-0.29,-0.13,0.13,0.29] : [0]) {
    const along = (d, r, len, color) => top.cyl(r, r, len, 0.16 + d * Math.cos(elevation), y + d * Math.sin(elevation), z, color, { rz: elevation - HALF_PI, seg: 8 });
    along(length * 0.5, radius, length, STEEL);
    along(0.26, radius * 1.5, 0.43, DARK);
    along(length, radius * 1.37, 0.19, DARK);
    along(length - 0.12, radius * 1.18, 0.058, IVORY);
  }
  for (const s of [-1, 1]) {
    plate(top, -0.07, y - 0.184, s * 0.39, 0.69, 0.374, 0.21, 0.8, team.plate);
    top.box(0.12, 0.35, 0.202, 0, y + 0.016, s * 0.39, team.stripe, { rz: 0.14 });
    top.box(0.21, 0.132, 0.17, -0.14, y + 0.216, s * 0.281, STEEL);
    top.box(0.13, 0.052, 0.174, -0.14, y + 0.219, s * 0.281, GLASS);
    top.cyl(0.109, 0.109, 0.039, 0, y - 0.033, s * 0.492, DARK, { rx: HALF_PI, seg: 10 });
    top.cyl(0.076, 0.076, 0.044, 0, y - 0.033, s * 0.496, GREY, { rx: HALF_PI, seg: 8 });
    for (let i = -1; i <= 1; i++) top.box(0.043, 0.032, 0.14, 0.148 + 0.054 * i, y + 0.193, s * 0.396, DARK);
  }
  top.box(0.24, 0.23, 0.25, 0.347, y, 0, STEEL, { rz: -0.29 });
  top.cyl(0.017, 0.021, 0.48, -0.29, y + 0.31, -0.31, STEEL, { seg: 5 });
}

function turretBase(m, type, team, size) {
  if (type === "mg_tower") {
    plate(m, 0, 0, 0, size, 1.11, size, 0.67, CEMENT);
    plate(m, 0, 1.11, 0, 0.95, 0.13, 0.95, 1, team.plate);
    return;
  }
  plate(m, 0, 0, 0, size * 0.96, 0.22, size * 0.96, 0.87, GREY);
  m.cyl(0.56, 0.63, 0.25, 0, 0.34, 0, STEEL, { seg: 12 });
  for (let i = 0; i < 8; i++) {
    const a = i * Math.PI / 4;
    const x = 0.795 * Math.sin(a), z = 0.795 * Math.cos(a);
    m.box(0.588, 0.48, 0.259, x, 0.36, z, CEMENT, { ry: a });
    m.box(0.58, 0.075, 0.261, x, 0.6, z, i % 2 ? team.plate : STEEL, { ry: a });
  }
}

export function building(type, side, size, s, ctx) {
  const key = type + ":" + side + ":" + size;
  const team = SIDES[side] || SIDES.defense, root = new THREE.Group();
  const cache = ctx.frontline.cache;
  if (!cache.has(key)) {
    const base = new Model(), top = new Model();
    if (type === "core") commandPost(base, team);
    else {
      turretBase(base, type, team, size);
      weapon(top, type, team, type === "mg_tower" ? 1.45 : type === "at_gun" ? 0.74 : 0.88);
    }
    cache.set(key, [weatheredMesh(base, ctx), top.parts.length ? weatheredMesh(top, ctx, true) : null]);
  }
  const [base, top] = cache.get(key);
  const turret = top?.clone();
  root.add(base.clone());
  if (turret) root.add(turret);
  if (type !== "core") return { root, turret };
  const flag = new THREE.Mesh(new THREE.PlaneGeometry(0.92, 0.51, 9, 2),
    new THREE.MeshStandardMaterial({ color: team.stripe, side: THREE.DoubleSide }));
  flag.position.set(-0.25, 3.084, -0.37);
  root.add(flag);
  const pos = flag.geometry.attributes.position;
  return { root, update(t) {
    for (let i = 0; i < pos.count; i++) {
      const x = pos.getX(i) + 0.46;
      pos.setZ(i, Math.sin(x * 9 - t * 0.18) * 0.12 * x);
    }
    pos.needsUpdate = true;
    flag.geometry.computeVertexNormals();
  } };
}

// Twin-engine jets use swept wing profiles. Local forward is +X for every unit.
function jet(m, team) {
  const foil = (points, y, color) => {
    const g = new THREE.ExtrudeGeometry(new THREE.Shape(points.map(([x, z]) => new THREE.Vector2(x, -z))),
      { depth: 0.052, bevelEnabled: false });
    m.add(g, color, mat(0, y, 0, -HALF_PI));
  };
  for (const s of [-1, 1]) {
    foil([[0.61, s * 0.1], [-0.35, s * 1.02], [-0.62, s * 1.02], [-0.39, s * 0.13]], -0.026, team.plate);
    foil([[-0.12, s * 0.78], [-0.21, s * 0.87], [-0.58, s * 0.87], [-0.55, s * 0.78]], -0.016, IVORY);
    foil([[-0.49, s * 0.1], [-0.87, s * 0.56], [-1.04, s * 0.56], [-0.98, s * 0.1]], 0.017, team.trim);
    m.box(0.32, 0.39, 0.055, -0.82, 0.21, s * 0.22, team.plate, { rx: s * 0.36, rz: 0.52 });
    m.box(0.317, 0.081, 0.065, -0.89, 0.328, s * 0.265, IVORY, { rx: s * 0.36, rz: 0.52 });
    m.cyl(0.118, 0.096, 1.31, -0.26, 0, s * 0.144, team.shade, { rz: -HALF_PI, seg: 8 });
    m.cyl(0.098, 0.119, 0.28, -0.89, 0, s * 0.144, STEEL, { rz: HALF_PI, seg: 8 });
    m.cyl(0.07, 0.071, 0.048, -1.032, 0, s * 0.144, 0xff9835, { rz: HALF_PI, seg: 8 });
    m.cyl(0.032, 0.044, 0.59, -0.085, -0.08, s * 0.57, IVORY, { rz: -HALF_PI, seg: 6 });
  }
  m.sphere(0.194, 0.065, 0, 0, team.trim, { sx: 4.9, sy: 0.78, seg: 12, rings: 8 });
  m.cone(0.162, 0.63, 0.92, 0, 0, team.trim, { rz: -HALF_PI, seg: 8 });
  m.sphere(0.142, 0.38, 0.124, 0, GLASS, { sx: 2.48, sy: 0.78, seg: 12, rings: 6 });
  m.box(0.28, 0.027, 0.054, 0.39, 0.209, -0.052, 0x83aabc);
}

function chassis(m, team, type) {
  const tank = type === "tank", car = type === "car";
  const length = car ? 1.08 : 1.44, width = car ? 0.66 : 0.86;
  plate(m, 0, 0.17, 0, length, 0.28, width, 0.84, team.plate);
  for (const s of [-1, 1]) {
    const z = s * (width * 0.5 - 0.038);
    if (tank) {
      m.box(1.31, 0.26, 0.216, 0, 0.154, z, TYRE);
      for (let i = -4; i <= 4; i++) m.box(0.125, 0.14, 0.24, i * 0.143, 0.31, z, i % 3 ? team.shade : team.plate);
    }
    const count = tank ? 6 : car ? 2 : 3;
    for (let i = 0; i < count; i++) {
      const x = length * 0.72 * (i / (count - 1) - 0.5);
      const r = tank ? 0.115 : 0.157;
      m.cyl(r, r, 0.226, x, r, z, tank ? STEEL : TYRE, { rx: HALF_PI, seg: 9 });
      m.cyl(r * 0.57, r * 0.57, 0.238, x, r, z, tank ? DARK : STEEL, { rx: HALF_PI, seg: 7 });
    }
    m.box(0.067, 0.067, 0.11, length * 0.46, 0.338, s * width * 0.34, IVORY);
  }
  for (let i = 0; i < 4; i++) m.box(0.042, 0.032, width * 0.6, -length * 0.38 + i * 0.052, 0.455, 0, DARK);
  if (type === "gun_truck") {
    plate(m, 0.423, 0.43, 0, 0.51, 0.31, 0.71, 0.84, team.plate);
    m.box(0.09, 0.13, 0.56, 0.64, 0.629, 0, GLASS);
    m.box(0.26, 0.032, 0.56, 0.43, 0.752, 0, team.stripe);
  }
}

export function unit(type, side, s, ctx, module) {
  const team = SIDES[side] || SIDES.attack;
  const key = [type, side, module].join("/");
  const cache = ctx.frontline.cache;
  if (!cache.has(key)) {
    const base = new Model(), top = new Model();
    if (type === "jet") jet(base, team);
    else {
      chassis(base, team, type);
      if (type === "gun_truck") weapon(top, module || "at_gun", team, 0.78);
      else {
        const tank = type === "tank";
        const y = tank ? 0.62 : 0.55, r = tank ? 0.047 : 0.033, len = tank ? 0.96 : 0.59;
        plate(top, -0.035, 0.44, 0, tank ? 0.81 : 0.48, tank ? 0.28 : 0.21, tank ? 0.68 : 0.44, 0.74, team.plate);
        top.box(0.19, 0.145, tank ? 0.48 : 0.28, -0.08, y + 0.045, 0, team.stripe);
        top.cyl(0.11, 0.13, 0.062, -0.16, y + 0.126, 0.04, STEEL, { seg: 8 });
        top.cyl(r, r * 1.29, len, 0.17 + len * 0.5, y, 0, STEEL, { rz: -HALF_PI, seg: 8 });
        top.cyl(r * 1.46, r * 1.5, 0.14, 0.16 + len, y, 0, DARK, { rz: -HALF_PI, seg: 8 });
        if (tank) {
          top.box(0.25, 0.16, 0.18, 0.34, y, 0, team.shade);
          top.box(0.071, 0.021, 0.49, 0.119, 0.729, 0, IVORY);
          top.cyl(0.012, 0.02, 0.51, -0.33, 0.87, -0.19, DARK, { seg: 5 });
        }
      }
    }
    cache.set(key, [weatheredMesh(base, ctx, true), top.parts.length ? weatheredMesh(top, ctx, true) : null]);
  }
  const root = new THREE.Group(), hull = new THREE.Group();
  const [base, top] = cache.get(key);
  const turret = top?.clone();
  root.add(hull);
  hull.add(base.clone());
  if (turret) {
    if (type === "gun_truck") {
      turret.scale.setScalar(0.8);
      turret.position.set(-0.19, 0.12, 0);
    }
    hull.add(turret);
  }
  if (type !== "jet") return { root, hull, turret };
  return { root, hull, turret, update(t, u) {
    // Slight trim and aileron motion, in addition to the replay's turn bank.
    // The flight path and cruising altitude stay entirely under World control.
    hull.rotation.x = u.bank + 0.183 * Math.sin(s.id * 2.38 + t / 45);
    hull.rotation.z = 0.047 + 0.046 * Math.sin(s.id * 3.67 + t / 23);
  } };
}
