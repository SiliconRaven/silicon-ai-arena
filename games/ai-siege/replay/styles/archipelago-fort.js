// Stonework, enamel and brass for the island keep. All dimensions in cells.
import { THREE, Model, mat } from "../kit.js";

const TAU = 2 * Math.PI, BOTH = [-1, 1];
const NAVY = 0x343448, IRON = 0x51485b, MORTAR = 0x978576, IVORY = 0xffedc9;
const BRONZE = 0xa45928, GOLD = 0xffb935, LIGHT = 0xffe786;
const STONE = [0xeed6b3, 0xecd0a9, 0xffe7c7, 0xf3dbba, 0xf6e2c5];
const BLOCK = [0xb69b87, 0xc3ac98, 0xdfbea3, 0xc3a690, 0xd8b897];

// Flat facets with individual tints, sharing the vertex layout of kit.Model.
export class Facets {
  positions = [];
  colors = [];
  face(color, a, b, c, d) {
    const tint = new THREE.Color(color);
    this.positions.push(...a, ...b, ...c);
    if (d) this.positions.push(...a, ...c, ...d);
    for (let i = 0; i < (d ? 6 : 3); i++) this.colors.push(tint.r, tint.g, tint.b);
  }
  geometry() {
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(this.positions, 3));
    g.setAttribute("color", new THREE.Float32BufferAttribute(this.colors, 3));
    g.computeVertexNormals();
    return g;
  }
}

// Revolve one profile segment. The angular offset staggers the mortar joints.
function course(f, y, h, bottom, top, count, palette, offset = 0, gap = 0) {
  const point = (r, a, v) => [r * Math.sin(a), v, r * Math.cos(a)];
  for (let k = 0; k < count; k++) {
    const a = TAU * (k + offset) / count + gap;
    const b = TAU * (k + offset + 1) / count - gap;
    f.face(palette[k % palette.length], point(bottom, a, y), point(bottom, b, y),
      point(top, b, y + h), point(top, a, y + h));
  }
}

function tower(team, rear) {
  const m = new Model(), f = new Facets(), eaves = rear ? 2.44 : 2.17;
  const tiles = [team.paint, team.tile, team.paint, team.glaze, team.tile];
  // Tapered stone courses with a recessed mortar core and banded footing.
  m.cyl(0.367, 0.427, eaves - 0.35, 0, (eaves + 0.35) / 2, 0, 0xc1aa96, { seg: 24 });
  m.cyl(0.455, 0.472, 0.17, 0, 0.49, 0, MORTAR, { seg: 16 });
  m.cyl(0.43, 0.47, 0.085, 0, 0.61, 0, STONE[0], { seg: 16 });
  const n = rear ? 9 : 8, h = (eaves - 0.78) / n;
  for (let k = 0; k < n; k++) {
    const r = 0.436 - 0.052 * k / n;
    course(f, 0.646 + k * h, h - 0.009, r, r - 0.052 / n, 12,
      k === 0 || k === n - 1 ? BLOCK : STONE, k / 2, 0.013);
  }
  // Paired arches face out from each corner turret. The jambs are built
  // once and rotated with the tower so the leaded glass faces the camera.
  const pane = new Model();
  const lit = new THREE.Color(LIGHT).multiplyScalar(2.4);
  for (const [r, z, color] of [[0.134, 0.38, MORTAR], [0.105, 0.403, NAVY], [0.07, 0.426, lit]]) {
    pane.cyl(r, r, 0.033, 0, 0.16, z, color, { rx: TAU / 4, seg: 12 });
    pane.box(r * 2, 0.349, 0.033, 0, -0.014, z, color);
  }
  pane.box(0.026, 0.415, 0.025, 0, 0.014, 0.444, IRON);
  pane.box(0.18, 0.03, 0.025, 0, 0.076, 0.444, IRON);
  pane.box(0.34, 0.058, 0.13, 0, -0.21, 0.401, IVORY);
  pane.box(0.28, 0.046, 0.1, 0, -0.26, 0.398, BLOCK[0]);
  const window = pane.geometry();
  for (const angle of [0, TAU / 4]) m.parts.push(window.clone().applyMatrix4(mat(0, eaves - 0.615, 0, 0, angle)));

  // Each flared roof has six overlapping rows of pantiles. A dark fascia
  // and a light lip on each row keep the layers legible at replay scale.
  m.cyl(0.452, 0.383, 0.105, 0, eaves - 0.107, 0, IVORY, { seg: 16 });
  m.cyl(0.51, 0.435, 0.095, 0, eaves - 0.042, 0, NAVY, { seg: 16 });
  m.cyl(0.51, 0.51, 0.043, 0, eaves - 0.014, 0, GOLD, { seg: 16 });
  const radii = [0.524, 0.436, 0.35, 0.275, 0.206, 0.137, 0.058];
  for (let k = 0; k < 6; k++) {
    const y = eaves + 0.137 * k, r = radii[k], next = radii[k + 1] - 0.024;
    const count = 20 - 2 * k;
    m.cyl(next, r - 0.009, 0.14, 0, y + 0.07, 0, team.shade, { seg: count * 2 });
    course(f, y, 0.035, r, r, count, [team.shade], 0.5 * k);
    course(f, y + 0.035, 0.114, r, next, count, tiles, 0.5 * k, 0.009);
  }
  const peak = eaves + 0.83;
  m.cyl(0.036, 0.105, 0.135, 0, peak - 0.033, 0, GOLD, { seg: 10 });
  m.sphere(0.071, 0, peak + 0.032, 0, LIGHT, { seg: 10, rings: 6 });
  if (rear) {
    m.cyl(0.019, 0.031, 0.78, 0, 3.66, 0, IRON, { seg: 8 });
    m.sphere(0.053, 0, 4.045, 0, GOLD, { seg: 8, rings: 5 });
  }
  m.parts.push(f.geometry());
  return m.geometry();
}

function gate() {
  const m = new Model(), f = new Facets();
  const arch = (r, a, z) => [Math.cos(a) * r, 1.18 + Math.sin(a) * r, z];
  m.box(0.85, 0.74, 0.1, 0, 0.81, 0.08, NAVY);
  m.cyl(0.425, 0.425, 0.1, 0, 1.18, 0.08, NAVY, { rx: TAU / 4, seg: 20 });
  // Individual wooden boards under an arch of wedge-shaped voussoirs.
  for (let j = 0; j < 8; j++) {
    const x = (j - 3.5) * 0.097;
    const h = 0.68 + Math.sqrt(0.385 ** 2 - x ** 2);
    m.box(0.089, h, 0.04, x, 0.48 + h / 2, 0.136, [0x90472b, 0xb16134, 0xa2502c][j % 3]);
  }
  for (let j = 0; j < 11; j++) {
    const a = j * Math.PI / 11 + 0.015, b = (j + 1) * Math.PI / 11 - 0.015;
    const r = j === 5 ? 0.644 : 0.579, z = j === 5 ? 0.21 : 0.176;
    f.face(j === 5 ? GOLD : STONE[j % 5], arch(r, a, z), arch(r, b, z), arch(0.423, b, z), arch(0.423, a, z));
    f.face(BLOCK[j % 5], arch(r, a, 0.04), arch(r, b, 0.04), arch(r, b, z), arch(r, a, z));
    f.face(MORTAR, arch(0.423, a, z), arch(0.423, b, z), arch(0.423, b, 0.04), arch(0.423, a, 0.04));
  }
  for (const i of BOTH) {
    for (let k = 0; k < 4; k++) m.box(0.17, 0.17, 0.17, i * 0.505, 0.55 + k * 0.18, 0.09, STONE[k]);
    for (const y of [0.7, 1.217]) {
      m.box(0.315, 0.063, 0.04, i * 0.233, y, 0.169, IRON);
      for (const x of [0.135, 0.32]) m.sphere(0.023, i * x, y, 0.192, GOLD, { seg: 6, rings: 4 });
    }
    m.torus(0.054, 0.014, i * 0.104, 0.957, 0.195, GOLD, { rs: 4, ts: 10 });
    m.box(0.047, 0.053, 0.05, i * 0.104, 1.016, 0.173, LIGHT);
    m.box(0.141, 0.217, 0.145, i * 0.535, 1.138, 0.242, new THREE.Color(0xffc442).multiplyScalar(3.2));
    for (const y of [1.035, 1.24]) m.box(0.163, 0.044, 0.171, i * 0.535, y, 0.238, BRONZE);
    m.cone(0.125, 0.1, i * 0.535, 1.302, 0.238, NAVY, { seg: 4, ry: TAU / 8 });
  }
  m.parts.push(f.geometry());
  return m.geometry();
}

function crest(team) {
  const m = new Model(), f = new Facets();
  // A convex shield with a folded rim. The central keel catches the light.
  const outline = [[0, -0.61], [0.34, -0.39], [0.428, -0.14], [0.428, 0.415],
    [0, 0.53], [-0.428, 0.415], [-0.428, -0.14], [-0.34, -0.39]];
  const ring = (scale, z) => outline.map(([x, y]) => [x * scale, y * scale, z]);
  let prev = ring(1.02, 0.014);
  for (const [s, z, color] of [[1, 0.124, NAVY], [0.92, 0.159, GOLD], [0.85, 0.158, LIGHT], [0.81, 0.14, BRONZE]]) {
    const next = ring(s, z);
    for (let i = 0; i < 8; i++) {
      const j = (i + 1) % 8;
      f.face(color, prev[i], prev[j], next[j], next[i]);
    }
    prev = next;
  }
  for (let i = 0; i < 8; i++) f.face(i < 4 ? team.paint : team.tile, prev[i], prev[(i + 1) % 8], [0, 0, 0.206]);
  // A little winged crystal is repeated on the pennants and the keep.
  for (const i of BOTH) {
    for (let k = 0; k < 3; k++) {
      m.box(0.18 - k * 0.034, 0.048, 0.035, i * (0.214 - k * 0.012), 0.1 - k * 0.083, 0.196, GOLD, { rz: i * 0.24 });
    }
  }
  m.box(0.273, 0.273, 0.06, 0, 0, 0.213, IVORY, { rz: TAU / 8 });
  m.add(new THREE.OctahedronGeometry(0.139), 0xa071ff, mat(0, 0, 0.24, 0, 0, 0, 0.79, 1, 0.64));
  m.parts.push(f.geometry());
  return m.geometry();
}

function crystal() {
  const f = new Facets();
  const purple = [0x9262ff, 0xbf9bff, 0x7046df, 0xb994ff, 0xa76df6];
  const ice = [0x99deff, 0xe7d8ff, 0xcaa7ff, 0xffedff, 0xbaadff];
  const p = (r, y, i) => [r * Math.sin(i * TAU / 8), y, r * Math.cos(i * TAU / 8)];
  for (let i = 0; i < 8; i++) {
    const a = p(0.52, -0.035, i), b = p(0.52, -0.035, i + 1);
    const c = p(0.461, 0.207, i + 0.5), d = p(0.461, 0.207, i - 0.5);
    f.face(purple[(i + 2) % 5], [0, -0.595, 0], b, a);
    f.face(purple[i % 5], a, b, c);
    f.face(ice[i % 5], d, a, c);
    f.face(ice[(i + 3) % 5], d, c, [0, 0.724, 0]);
  }
  return f.geometry();
}

// A single strip mesh for both split-tailed pennants. Each sample is
// reconstructed from its rest coordinates so seeks and captures agree.
function flags(root, team) {
  const f = new Facets();
  for (const i of BOTH) {
    const p = (u, v) => [u * (0.717 - 0.176 * (1 - Math.abs(v * 2 - 1))), 3.965 - v * 0.374, i];
    for (let j = 0; j < 16; j++) for (let k = 0; k < 10; k++) {
      const u = j / 16, v = k / 10;
      const jewel = Math.abs(j - 5) + Math.abs(k - 4.5) < 3;
      const tint = k === 0 || k === 9 || j === 0 ? GOLD : jewel ? IVORY : team.paint;
      f.face(tint, p(u, v), p(u, v + 0.1), p(u + 1 / 16, v + 0.1), p(u + 1 / 16, v));
    }
  }
  const g = f.geometry(), pos = g.attributes.position, rest = pos.array.slice();
  pos.setUsage(THREE.DynamicDrawUsage);
  const cloth = new THREE.Mesh(g, new THREE.MeshStandardMaterial({ vertexColors: true, flatShading: true, side: THREE.DoubleSide }));
  cloth.frustumCulled = false;
  root.add(cloth);
  return tick => {
    for (let i = 0; i < pos.count; i++) {
      const u = rest[3 * i], y = rest[3 * i + 1], side = rest[3 * i + 2];
      const wave = u * 10 - tick * 0.153 + side * 0.7;
      pos.setXYZ(i, side * 1.015 + u * 0.88, y + u * (0.061 * Math.cos(wave) - 0.054),
        -1.015 + u * (0.325 + 0.177 * Math.sin(wave)));
    }
    pos.needsUpdate = true;
  };
}

export function fortress(piece, team) {
  const m = new Model(), door = gate(), shield = crest(team);
  const frontTower = tower(team, false), rearTower = tower(team, true);
  m.box(2.94, 0.2, 2.94, 0, 0.103, 0, IRON, { r: 0.066 });
  m.box(2.88, 0.28, 2.88, 0, 0.302, 0, MORTAR);
  m.box(2.14, 1.47, 2.14, 0, 1.155, 0, 0xc0a590);
  m.box(2.24, 0.164, 2.24, 0, 1.932, 0, IVORY);
  m.box(2.28, 0.084, 2.28, 0, 2.023, 0, BRONZE);
  m.box(2.23, 0.095, 2.23, 0, 2.096, 0, 0x776175);
  for (let k = 0; k < 4; k++) {
    const angle = k * TAU / 4, wall = new Model();
    for (let j = -2; j <= 2; j++) {
      wall.box(0.558, 0.224, 0.13, j * 0.575, 0.305, 1.407, BLOCK[j + 2]);
    }
    for (let row = 0; row < 7; row++) for (let j = 0; j < 4; j++) {
      const x = (j - (row % 2 ? 1.5 : 2)) * 0.395;
      wall.box(0.383, 0.192, 0.107, x, 0.541 + row * 0.202, 1.044, STONE[(row + 3 * j) % 5]);
    }
    for (const j of [-1, 0, 1]) {
      wall.box(0.264, 0.21, 0.218, 0.46 * j, 2.205, 0.99, STONE[0]);
      wall.box(0.307, 0.064, 0.273, 0.46 * j, 2.324, 0.99, IVORY);
    }
    if (!(k % 2)) {
      wall.box(1.14, 0.13, 0.44, 0, 0.444, 1.26, STONE[1]);
      wall.box(1.24, 0.12, 0.156, 0, 0.322, 1.415, BLOCK[1]);
    }
    m.parts.push(wall.geometry().applyMatrix4(mat(0, 0, 0, 0, angle)));
    const anchor = mat(Math.sin(angle) * 1.08, k % 2 ? 1.18 : 0, Math.cos(angle) * 1.08, 0, angle);
    m.parts.push((k % 2 ? shield : door).clone().applyMatrix4(anchor));
  }
  for (const i of BOTH) for (const j of BOTH) {
    const tower = j > 0 ? frontTower : rearTower;
    const angle = Math.atan2(i, j) - TAU / 8;
    m.parts.push(tower.clone().applyMatrix4(mat(i * 1.015, 0, j * 1.015, 0, angle)));
  }
  // Stepped, gilt bezel with eight separate prongs around the floating gem.
  m.cyl(0.63, 0.76, 0.164, 0, 2.209, 0, NAVY, { seg: 16 });
  m.cyl(0.661, 0.643, 0.073, 0, 2.31, 0, GOLD, { seg: 16 });
  m.cyl(0.538, 0.579, 0.086, 0, 2.373, 0, 0x4c346f, { seg: 16 });
  m.torus(0.454, 0.036, 0, 2.419, 0, 0xe3b7ff, { rx: TAU / 4, rs: 5, ts: 24 });
  for (let k = 0; k < 8; k++) {
    const a = TAU * (k + 0.5) / 8;
    m.add(new THREE.OctahedronGeometry(0.132), GOLD,
      mat(0.568 * Math.sin(a), 2.387, 0.568 * Math.cos(a), -0.259, a, 0, 0.84, 1.59, 0.77));
  }
  // Keep the existing root and animated crystal mesh from Toy.
  const [gem, shell] = piece.root.children;
  shell.geometry = m.geometry();
  gem.geometry = crystal();
  gem.material.emissiveIntensity = 0.31;
  const original = piece.update, flutter = flags(piece.root, team);
  piece.update = tick => {
    original(tick);
    gem.position.y += 0.48;
    flutter(tick);
  };
  piece.update(0);
  return piece;
}

export function wall(ctx) {
  const m = new Model();
  m.box(0.99, 0.151, 0.99, 0, 0.076, 0, IRON);
  m.box(0.932, 0.52, 0.932, 0, 0.394, 0, MORTAR);
  for (let k = 0; k < 3; k++) {
    const count = k === 1 ? 3 : 2, step = 0.96 / count;
    for (let j = 0; j < count; j++) for (const i of BOTH) {
      const x = (j + 0.5) * step - 0.48;
      m.box(step - 0.014, 0.161, 0.467, x, 0.23 + 0.173 * k, i * 0.241,
        (k ? STONE : BLOCK)[(j * 2 + i + k + 1) % 5]);
    }
  }
  m.box(0.98, 0.079, 0.98, 0, 0.684, 0, 0x9b4936);
  m.box(0.985, 0.084, 0.985, 0, 0.762, 0, 0xe6b677);
  m.box(0.835, 0.026, 0.835, 0, 0.808, 0, 0xa36b51);
  for (const i of BOTH) for (const j of BOTH) {
    m.box(0.314, 0.161, 0.314, i * 0.318, 0.874, j * 0.318, STONE[i + j + 2]);
    m.box(0.355, 0.059, 0.355, i * 0.318, 0.981, j * 0.318, IVORY);
  }
  return [{ geometry: m.geometry(), material: new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.8 }) }];
}
