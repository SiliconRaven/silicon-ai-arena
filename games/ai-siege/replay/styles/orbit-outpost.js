// The shelf is surrounded by a rift, a ring of foothills and a low horizon.
// Everything above the playing surface lives either off field or inside rocks.
import { THREE, Model, mat, rnd, noise2, clamp } from "../kit.js";

const PI = Math.PI, TAU = 2 * PI;
const DARK = 0x202941, GUNMETAL = 0x455572, WHITE = 0xd0d5de, GREY = 0x8795ac;
const AMBER = 0xe58938, PANEL = 0x293d7f, LAVENDER = 0x8c86d6;
const CYAN = 0x61efff, WARM = 0xff9659;

export function rim(w, h, margin) {
  const pts = [], m = margin - 1;
  const nx = Math.ceil((w + 2 * m) / 1.07), nz = Math.ceil((h + 2 * m) / 1.07);
  for (let side = 0; side < 4; side++) {
    const n = side % 2 ? nz : nx;
    for (let i = 0; i < n; i++) {
      const u = i / n;
      const inset = (i === 0 || i === n - 1 ? 0.25 : 1) * (noise2(i / 3.9, side, 8) * 1.9 + rnd(i, side, 19) * 0.94);
      if (side === 0) pts.push([-m + (w + 2 * m) * u, -m + inset]);
      if (side === 1) pts.push([w + m - inset, -m + (h + 2 * m) * u]);
      if (side === 2) pts.push([w + m - (w + 2 * m) * u, h + m - inset]);
      if (side === 3) pts.push([-m + inset, h + m - (h + 2 * m) * u]);
    }
  }
  return pts;
}

function strip(model, upper, lower, color) {
  const positions = [];
  for (let i = 0; i < upper.length; i++) {
    const j = (i + 1) % upper.length;
    positions.push(...lower[i], ...upper[i], ...lower[j], ...lower[j], ...upper[i], ...upper[j]);
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.Float32BufferAttribute(positions, 3));
  model.add(g, color);
}

function rift(model, glow, w, h, margin) {
  const edge = rim(w, h, margin);
  const layers = [[0, 0, 0], [-0.38, 0.24, 0x526286], [-0.53, 0.08, 0x343a61],
    [-1.4, 0.5, 0x384266], [-1.49, 0.46, 0x636292], [-2.7, 0.26, 0x2d3154], [-8, 2.45, 0x161b34]];
  let prev;
  for (const [level, width, color] of layers) {
    const next = edge.map(([x, z], i) => {
      const k = width * (0.25 + rnd(i, 26) * 0.76);
      const y = level * (0.77 + 0.43 * noise2(x * 0.26, z * 0.26, 19));
      return [x + k * (x / w - 0.5) * 2, y, z + k * (z / h - 0.5) * 2];
    });
    if (prev) strip(model, prev, next, color);
    prev = next;
  }
  const rock = new THREE.IcosahedronGeometry(1, 0);
  for (let i = 0; i < edge.length * 3; i++) {
    const [x, z] = edge[i % edge.length];
    const r = 0.12 + rnd(i, 8) ** 3 * 1.32;
    const posX = x + (w / 2 - x) * rnd(i, 48) * 0.038;
    const posZ = z + (h / 2 - z) * rnd(i, 34) * 0.071;
    const col = [0x424862, 0x576083, 0x838fb1, 0x474865][i % 4];
    model.add(rock, col, mat(posX, -0.035, posZ, 0.31, i * 0.83, 0.09, r, r * 0.58, r * 0.9));
    if (i % 43 === 0) glow.add(rock, LAVENDER, mat(posX, 0.09, posZ, 0, i, 0, 0.11, 0.18, 0.095));
  }
}

function distantTerrain(scene, w, h) {
  // Share the distant mesh across all views. The northeastern limb is low to
  // keep the planet clear in the fort camera, even on the short showcase map.
  const g = new THREE.PlaneGeometry(204, 204, 186, 186);
  g.rotateX(-PI / 2);
  const p = g.attributes.position, color = [];
  const rock = new THREE.Color(0x333655), ice = new THREE.Color(0x736899);
  const haze = new THREE.Color(0x65609b), alpenglow = new THREE.Color(0xcb89b8);
  for (let i = 0; i < p.count; i++) {
    const x = p.getX(i), z = p.getZ(i);
    const d = Math.max(Math.abs(x) - w / 2, Math.abs(z) - h / 2);
    const mesa = clamp((d - 9) / 6, 0, 1);
    const n = noise2(x / 13, z / 12, 93);
    const profile = 0.51 * n + 0.30 * noise2(x / 5, z / 6, 38)
      + 0.13 * noise2(x / 2.12, z / 2.4, 72) + 0.06 * rnd(i, 12);
    const east = clamp((x - w / 2) / 16, 0, 1) * clamp(-z / 14, 0, 1);
    const crest = (distance, spread) => Math.exp(-(((d - distance + 2.4 * n) / spread) ** 2));
    const foothills = crest(17, 4), divide = crest(29, 6), peaks = crest(48, 9);
    const strength = (1 - east * 0.24) * (foothills * 2.25 + divide * 4.68 + peaks * 6.44);
    const y = -6.9 + mesa * (5.83 + strength * (0.22 + profile * 0.88));
    p.setY(i, y);
    const c = rock.clone().lerp(ice, profile * 0.58 + Math.sin(y * 4.7 + 0.29 * x) * 0.12);
    c.lerp(haze, clamp((d - 13) / 38, 0, 0.74));
    c.lerp(alpenglow, peaks * clamp((y - 1) / 5, 0, 0.7));
    c.multiplyScalar(0.16 + mesa * (0.6 + profile * 0.57));
    color.push(c.r, c.g, c.b);
  }
  g.setAttribute("color", new THREE.Float32BufferAttribute(color, 3));
  g.computeVertexNormals();
  const mountains = new THREE.Mesh(g, new THREE.MeshLambertMaterial({ vertexColors: true, flatShading: true }));
  mountains.position.set(w / 2, 0, h / 2);
  scene.add(mountains);
}

// A fractured crystal with a tapered, leaning axis. Each plane has its own
// colour and specular response, including a bright edge on the cleaved tip.
function shard(m, glow, x, y, z, r, h, angle, seed) {
  const lean = 0.41 * h;
  const ax = Math.cos(angle), az = Math.sin(angle);
  const base = [], top = [];
  for (let i = 0; i < 5; i++) {
    const a = i * TAU / 5 + angle, u = Math.cos(a) * r, v = Math.sin(a) * r;
    const k = 0.58 + 0.25 * rnd(seed, i, 37);
    base.push([x + u * 0.77, y, z + v * 0.77]);
    top.push([x + lean * k * ax + u, y + h * k, z + lean * k * az + v]);
  }
  const tip = [x + lean * ax + r * 0.32, y + h, z + lean * az];
  const face = (model, points, color) => {
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(points.flat(), 3));
    model.add(g, color);
  };
  const palette = seed % 3 === 0 ? [0x146095,0x55cdeb,0x6ab8fa,0x454dab,0x283e99]
    : [0x5440ae,0x9671ff,0xa36eff,0x58299b,0x4032ad];
  for (let i = 0; i < 5; i++) {
    const j = (i + 1) % 5;
    face(m, [base[i], top[i], base[j], base[j], top[i], top[j]], palette[(i + seed) % 5]);
    face(i === 3 ? glow : m, [top[i], tip, top[j]], i % 2 ? 0x9ba5ff : palette[(i + seed + 2) % 5]);
  }
}

// Each deposit's foundation follows the full blocking rectangle. Individual
// splinters and crystals are inset so the rim matches the replay footprint.
function ore(m, glow, rect, seed) {
  const [x, z, right, bottom] = rect;
  const w = right - x, d = bottom - z, cx = x + w / 2, cz = z + d / 2;
  const cut = Math.min(0.41, w * 0.14, d * 0.14);
  const shape = [[x + cut, z], [right - cut, z], [right, z + cut], [right, bottom - cut],
    [right - cut, bottom], [x + cut, bottom], [x, bottom - cut], [x, z + cut]];
  const rings = [[0.001, 1], [0.18, 0.99], [0.32, 0.96], [0.42, 0.95]];
  const levels = rings.map(([height, k]) => shape.map(([u, v]) => [cx + (u - cx) * k, height, cz + (v - cz) * k]));
  strip(m, levels[1], levels[0], 0x282839);
  strip(m, levels[2], levels[1], 0x363950);
  strip(m, levels[3], levels[2], 0x525274);
  strip(m, levels[3].map(() => [cx, 0.41, cz]), levels[3], 0x24243e);
  const nx = Math.ceil(w / 0.93), nz = Math.ceil(d / 0.93);
  const rock = new THREE.DodecahedronGeometry(1, 0);
  const dark = [0x29304d, 0x444c78, 0x323555, 0x595379, 0x353c61];
  for (let i = 0; i < nx; i++) for (let j = 0; j < nz; j++) {
    const u = x + (i + 0.5) * w / nx, v = z + (j + 0.5) * d / nz;
    const k = i * 71 + j * 13 + seed * 103;
    const rise = 0.27 + 0.63 * noise2(u / 1.82, v / 1.35, 101) + rnd(k, 75) * 0.29;
    const r = Math.min(0.73, u - x, v - z, right - u, bottom - v);
    const ry = rnd(k, 8) * 1.76;
    m.add(rock, dark[k % 5], mat(u, 0.41, v, 0, ry, 0, r, rise, r));
    if (rnd(k, 22) < 0.43) {
      m.add(rock, 0x636995, mat(u + 0.08, rise + 0.29, v, 0.25, ry, 0.43, 0.17, 0.19, 0.16));
    }
  }
  for (let i = 0; i < Math.max(1, Math.round(w * d * 0.16)); i++) {
    const k = i * 19 + seed * 101;
    const u = x + 1 + (w - 2) * rnd(k, 73);
    const v = z + 1 + (d - 2) * rnd(k, 74);
    const angle = rnd(k, 40) * TAU;
    const height = 0.94 + rnd(k, 27) * 0.82;
    shard(m, glow, u, 0.59, v, 0.233, height, angle, k);
    for (let j = 1; j <= 3; j++) {
      const a = angle + j * 1.64;
      shard(m, glow, u + 0.26 * Math.cos(a), 0.52, v + 0.26 * Math.sin(a),
        0.16, height * (0.41 + 0.27 * rnd(k, j, 19)), a, k + j);
    }
  }
}

function habitat(m, glow, x, z, scale) {
  const body = (top, base, height, y, col) => {
    m.cyl(top * scale, base * scale, height * scale, x, y * scale, z, col, { seg: 12 });
  };
  body(1.48, 1.78, 0.39, 0.194, GUNMETAL);
  body(1.55, 1.53, 0.57, 0.65, WHITE);
  body(1.44, 1.48, 0.54, 1.16, DARK);
  body(1.64, 1.64, 0.11, 1.45, GREY);
  body(1.17, 1.62, 0.38, 1.69, WHITE);
  body(0.82, 0.93, 0.15, 1.94, GUNMETAL);
  body(0.6, 0.78, 0.13, 2.06, GREY);
  for (let j = 0; j < 12; j++) {
    const a = (j + 0.5) * TAU / 12;
    const dx = Math.sin(a) * scale, dz = Math.cos(a) * scale;
    glow.box(0.54 * scale, 0.15 * scale, 0.057 * scale, x + dx * 1.43, 1.18 * scale, z + dz * 1.43, j % 4 ? CYAN : WARM, { ry: a });
    if (j % 2) continue;
    m.box(0.27 * scale, 1.23 * scale, 0.27 * scale, x + dx * 1.5, 0.87 * scale, z + dz * 1.5, GREY, { ry: a, rx: -0.14 });
    m.box(0.29 * scale, 0.16 * scale, 0.29 * scale, x + dx * 1.51, 0.88 * scale, z + dz * 1.51, AMBER, { ry: a });
  }
}

function photovoltaic(m, glow, x, z) {
  // Articulated panel wings. Painted bus bars remain legible at long range.
  m.cyl(0.39, 0.67, 0.36, x, 0.18, z, GUNMETAL, { seg: 8 });
  m.cyl(0.13, 0.17, 1.34, x, 0.95, z, WHITE, { seg: 8 });
  m.box(4.44, 0.15, 0.16, x, 1.58, z, GUNMETAL);
  const tilt = 0.52, c = Math.cos(tilt), s = Math.sin(tilt);
  for (const dir of [-1, 1]) {
    const u = x + dir * 1.23;
    m.box(2.19, 0.13, 2.45, u, 1.67, z, GREY, { rx: tilt });
    m.box(2.06, 0.06, 2.32, u, 1.67 + c * 0.09, z + s * 0.09, PANEL, { rx: tilt });
    for (let i = -3; i <= 3; i++) {
      const off = i * 0.29;
      m.box(2.06, 0.024, 0.022, u, 1.67 + c * 0.12 - off * s, z + s * 0.12 + off * c, LAVENDER, { rx: tilt });
    }
    for (let i = -1; i <= 1; i++) m.box(0.029, 0.025, 2.32, u + i * 0.51, 1.67 + c * 0.12, z + s * 0.12, WHITE, { rx: tilt });
  }
  glow.box(0.17, 0.11, 0.16, x, 1.76, z, WARM);
}

function interferometer(scene, metal, glow, x, z) {
  // Twin gimbals over a ceramic cradle. One rotation for all moving components.
  metal.cyl(0.88, 1.2, 0.29, x, 0.14, z, GUNMETAL, { seg: 10 });
  metal.cyl(0.84, 0.92, 0.13, x, 0.32, z, WHITE, { seg: 10 });
  metal.cyl(0.34, 0.69, 0.95, x, 0.89, z, GREY, { seg: 8 });
  glow.cyl(0.89, 0.89, 0.051, x, 0.42, z, CYAN, { seg: 10 });
  for (const s of [-1, 1]) {
    metal.box(0.27, 2.68, 0.43, x + s * 1.11, 1.3, z, WHITE, { rz: -s * 0.28 });
    metal.cyl(0.29, 0.29, 0.39, x + s * 1.42, 2.54, z, AMBER, { rz: PI / 2, seg: 10 });
    glow.box(0.056, 1.47, 0.053, x + s * 1.09, 1.29, z + 0.23, WARM, { rz: -s * 0.28 });
  }
  const rotor = new THREE.Group(), steel = new Model(), neon = new Model();
  steel.torus(2.07, 0.157, 0, 0, 0, WHITE, { ts: 52, rs: 7 });
  steel.torus(1.82, 0.097, 0, 0, 0, GUNMETAL, { ts: 52, rs: 6 });
  neon.torus(1.84, 0.051, 0, 0, 0.092, CYAN, { ts: 52, rs: 5 });
  steel.torus(1.57, 0.068, 0, 0, 0, GREY, { ts: 48, rs: 6, ry: 0.93 });
  steel.cyl(0.24, 0.24, 4.52, 0, 0, 0, GUNMETAL, { rz: PI / 2, seg: 10 });
  steel.cyl(0.54, 0.62, 1.44, 0, 0, 0, WHITE, { rx: PI / 2, seg: 12 });
  neon.sphere(0.39, 0, 0, 0.72, WARM, { sy: 0.96, sz: 0.52 });
  for (let i = 0; i < 12; i++) {
    const a = i * TAU / 12;
    steel.box(0.22, 0.44, 0.45, Math.sin(a) * 1.98, Math.cos(a) * 1.98, 0, i % 3 ? GREY : AMBER, { rz: -a });
  }
  rotor.add(merged(steel, false), merged(neon, true));
  rotor.position.set(x, 2.54, z);
  rotor.scale.setScalar(0.6);
  scene.add(rotor);
  return rotor;
}

function station(m, glow, { map: { w, h }, fits, settle }) {
  const x = w * 0.55;
  for (const [u, v, s] of [[x - 3.1,-3,1.44], [x + 0.94,-4,1.12], [x + 4.24,-3,0.82],
    [w + 2.81,h * 0.48,1.23], [w + 3.83,h * 0.48 + 4,0.91], [-3.21,h * 0.22,1.22]]) {
    if (!fits(u, v, 1.64 * s)) continue;
    habitat(m, glow, u, v, s);
    m.cyl(0.023, 0.049, 1.74, u + s * 0.37, 2.07 * s + 0.82, v, WHITE, { seg: 5 });
    glow.sphere(0.092, u + s * 0.37, 2.07 * s + 1.73, v, WARM, { ico: 1 });
  }
  if (fits(x + 0.58, -3.27, 4.3, 0.5)) m.cyl(0.42, 0.42, 8.53, x + 0.58, 0.66, -3.27, GREY, { rz: PI / 2, seg: 8 });
  for (let i = 0; i < (w > 45 ? 4 : 2); i++) if (fits(1 + i * 5.26, -3.29, 2.3, 1.3)) photovoltaic(m, glow, 1 + i * 5.26, -3.29);
  if (w > 45) {
    photovoltaic(m, glow, w - 9.5, -2.72);
    photovoltaic(m, glow, w - 4.2, -2.72);
    for (const at of [w * 0.76, w * 0.76 + 5.36]) {
      const u = settle(at, h + 3.1, 2.3, 1.3);
      if (u !== null) photovoltaic(m, glow, u, h + 3.1);
    }
  }
  for (const z of [-0.65, h + 0.65]) for (let u = 1; u < w; u += 4.13) {
    m.cyl(0.094, 0.13, 0.43, u, 0.22, z, GUNMETAL, { seg: 6 });
    glow.cyl(0.097, 0.097, 0.102, u, 0.45, z, u < 9 ? CYAN : WARM, { seg: 6 });
  }
  for (let z = 2; z < h; z += 3) {
    m.box(0.61, 0.47, 1.95, -0.65, 0.24, z, GREY, { ry: -0.16 });
    glow.box(0.33, 0.04, 1.59, -0.65, 0.49, z, CYAN, { ry: -0.16 });
  }
}

function merged(model, lit) {
  const material = lit
    ? new THREE.MeshBasicMaterial({ vertexColors: true, color: new THREE.Color(1.95, 1.95, 1.95) })
    : new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.64, metalness: 0.23 });
  const mesh = new THREE.Mesh(model.geometry(), material);
  mesh.castShadow = mesh.receiveShadow = !lit;
  return mesh;
}

export function outpost(scene, D, margin) {
  const { w, h } = D.map;
  distantTerrain(scene, w, h);
  const shell = new Model(), glow = new Model();
  rift(shell, glow, w, h, margin);
  D.lowRocks.forEach((rect, i) => ore(shell, glow, rect, i));
  station(shell, glow, D);
  const rotor = interferometer(scene, shell, glow, w > 45 ? w * 0.685 : w - 5, -3.09);
  scene.add(merged(shell, false), merged(glow, true));
  return t => { rotor.rotation.x = -0.21 + 0.41 * Math.sin(t / 191); };
}
