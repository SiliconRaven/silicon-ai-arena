// A forward operating base on the edge of a dry mountain basin.
import { THREE, Model, Particles, canvasTexture, mat, noise2, rnd, clamp } from "../kit.js";
import { unitPosAt } from "../data.js";
import military from "./military.js";
import { airfield } from "./frontline-ground.js";
import { building, unit, wall, prepareMaterials, weatheredMesh } from "./frontline-arsenal.js";

const HALF_PI = Math.PI / 2;
const STEEL = 0x44484a, IRON = 0x24292c, CEMENT = 0xa39e91, CHALK = 0xdedacc;

function light(scene, map) {
  const x = map.w / 2, z = map.h / 2;
  scene.background = new THREE.Color(0xe5d6bd);
  scene.fog = new THREE.Fog(0xe5d6bd, 21, 86);
  scene.onBeforeRender = (_, __, camera) => {
    // At low angles, airborne dust silhouettes the ridges behind the base.
    // Moving up to the tactical view should leave the entire map clear.
    scene.fog.near = Math.max(18, Math.abs(camera.position.y) * 1.59);
    scene.fog.far = scene.fog.near + 80;
  };
  scene.add(new THREE.HemisphereLight(0xc0d7fa, 0x92755b, 1.5));
  const sun = new THREE.DirectionalLight(0xffdfb1, 3.65);
  sun.position.set(x - 48, 41, z - 29);
  sun.target.position.set(x, 0, z);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  const radius = Math.max(32, Math.hypot(x + 6, z + 6));
  Object.assign(sun.shadow.camera, { left: -radius, right: radius, top: radius * 0.8, bottom: -radius * 0.8, near: 1, far: 145 });
  sun.shadow.camera.updateProjectionMatrix();
  sun.shadow.bias = -0.00023;
  sun.shadow.normalBias = 0.025;
  const fill = new THREE.DirectionalLight(0x9dbbe4, 0.51);
  fill.position.set(x + 14, 11, z + 19);
  fill.target.position.set(x, 0, z);
  scene.add(sun, sun.target, fill, fill.target);
}

function highlands(scene, { w, h }) {
  // Successive eroded ridges: shallow dunes, dark scree and pale distant peaks.
  const g = new THREE.PlaneGeometry(238, 238, 194, 194);
  g.rotateX(-HALF_PI);
  const p = g.attributes.position, rgb = [];
  for (let i = 0; i < p.count; i++) {
    const x = p.getX(i), z = p.getZ(i);
    const distance = Math.max(Math.abs(x) - w / 2, Math.abs(z) - h / 2);
    const edge = clamp((distance - 11) / 5, 0, 1);
    const ridge = noise2(x / 15, z / 16, 851) * 0.66 + noise2(x / 6, z / 8, 81) * 0.23
      + noise2(x / 3.2, z / 3.5, 87) * 0.085 + rnd(i, 2) * 0.025;
    const range = (d, width) => Math.exp(-(((distance - d) / width) ** 2));
    const gain = 1.6 + range(17, 4) * 4 + range(29, 6) * 12 + range(47, 9) * 20 + range(78, 20) * 31;
    const y = edge * gain * (0.016 + ridge ** 1.6) - 0.12;
    p.setY(i, y);
    const col = new THREE.Color(0xd0a47b).lerp(new THREE.Color(0x5a4d47), ridge);
    col.lerp(new THREE.Color(0x737d87), clamp((distance - 14) / 31, 0, 1));
    col.multiplyScalar(0.90 + 0.08 * Math.sin(y * 6 + x * 0.58) + rnd(i, 46) * 0.14);
    rgb.push(col.r, col.g, col.b);
  }
  g.setAttribute("color", new THREE.Float32BufferAttribute(rgb, 3));
  g.computeVertexNormals();
  const hills = new THREE.Mesh(g, new THREE.MeshLambertMaterial({ vertexColors: true }));
  hills.position.set(w / 2, 0, h / 2);
  scene.add(hills);
}

// Each rectangular outcrop has an unbroken base and overlapping strata. Vertices
// stay inside the replay rectangle, including the chipped upper ledges.
function rockFace(m, rect, seed, height) {
  const [x0, z0, x1, z1] = rect;
  const w = x1 - x0, h = z1 - z0;
  const nx = Math.ceil(w * 1.9), nz = Math.ceil(h * 1.9), n = (nx + nz) * 2;
  const outline = [];
  for (let i = 0; i < nx; i++) outline.push([i / nx, 0]);
  for (let i = 0; i < nz; i++) outline.push([1, i / nz]);
  for (let i = 0; i < nx; i++) outline.push([1 - i / nx, 1]);
  for (let i = 0; i < nz; i++) outline.push([0, 1 - i / nz]);
  const layers = [[0, 0], [0.26, 0.08], [0.42, 0.18], [0.48, 0.09], [0.83, 0.17], [1, 0.38]];
  const colors = [0x554943, 0x776659, 0x483e37, 0x887463, 0xa48d76, 0xac947a];
  const rings = layers.map(([e, taper], j) => outline.map(([u, v], i) => {
    const noise = noise2(x0 + u * w, z0 + v * h, seed);
    const d = taper * (0.62 + noise * 0.56) + rnd(i, j, seed) * (j ? 0.11 : 0.025);
    const y = height * e * (0.74 + noise * 0.39 + 0.1 * rnd(i, j, 51)) - 0.028;
    return [x0 + w * (u + d * (0.5 - u)), y, z0 + h * (v + d * (0.5 - v))];
  }));
  for (let j = 0; j < rings.length; j++) {
    const v = [], top = [x0 + w / 2, height * 0.88, z0 + h / 2];
    for (let i = 0; i < n; i++) {
      const k = (i + 1) % n, a = rings[j][i], b = rings[j][k];
      if (j === rings.length - 1) v.push(...a, ...top, ...b);
      else v.push(...a, ...rings[j + 1][i], ...b, ...b, ...rings[j + 1][i], ...rings[j + 1][k]);
    }
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(v, 3));
    m.add(g, colors[j]);
  }
}

function outcrops(model, rocks) {
  const chunk = new THREE.DodecahedronGeometry(1, 0);
  for (const [seed, r] of rocks.entries()) {
    const [x0, z0, x1, z1] = r, w = x1 - x0, h = z1 - z0;
    const height = 0.88 + 0.26 * Math.min(w, h);
    rockFace(model, r, seed + 241, height);
    // Break the silhouette with tilted boulders and sparse, dry brush.
    for (let i = 0; i < Math.ceil(w * h * 2.4); i++) {
      const r = 0.08 + 0.45 * rnd(i, seed, 14) ** 2;
      const x = x0 + r + (w - 2 * r) * rnd(i, seed, 2), z = z0 + r + (h - 2 * r) * rnd(i, seed, 3);
      const y = height * (0.80 + 0.16 * noise2(x, z, 241 + seed));
      model.add(chunk, [0x635346, 0xa59278, 0xb8a285, 0x82705d][i % 4],
        mat(x, y, z, 0.38, i * 0.81, i * 0.43, r, r * 0.88, r));
      if (i % 7 === 0) model.add(chunk, 0x60603d, mat(x, y + 0.06, z, 0, i, 0, 0.19, 0.16, 0.17));
    }
    // Short, derelict retaining walls at the foot of the cut.
    const alongX = w > h;
    const length = Math.max(w, h);
    for (let i = 0; i < length; i++) {
      if (i % 5 === 3) continue;
      const x = alongX ? x0 + i + 0.5 : x0 + 0.14;
      const z = alongX ? z1 - 0.14 : z0 + i + 0.5;
      const ry = alongX ? 0 : HALF_PI;
      const hh = 0.29 + rnd(i, seed, 91) * 0.49;
      model.box(0.96, hh, 0.27, x, hh / 2, z, 0x958877, { ry });
      model.box(0.97, 0.08, 0.28, x, hh, z, CEMENT, { ry });
    }
  }
}

function tower(m, x, z) {
  for (const s of [-1, 1]) {
    for (const k of [-1, 1]) {
      m.box(0.14, 3.4, 0.14, x + s * 0.63, 1.7, z + k * 0.63, STEEL);
      m.box(0.38, 0.27, 0.38, x + s * 0.63, 0.135, z + k * 0.63, CEMENT);
      m.box(0.076, 2.97, 0.076, x + s * 0.63, 1.55, z, STEEL, { rx: k * 0.42 });
      m.box(0.076, 2.97, 0.076, x, 1.55, z + s * 0.63, STEEL, { rz: k * 0.42 });
    }
  }
  m.box(2.07, 0.16, 2.07, x, 3.23, z, IRON);
  m.box(1.63, 0.59, 1.63, x, 3.57, z, CEMENT);
  m.box(1.5, 0.49, 1.5, x, 4.05, z, 0x26373e);
  m.box(2.12, 0.12, 2.12, x, 4.34, z, STEEL);
  m.cyl(0.027, 0.045, 1.32, x + 0.67, 4.98, z - 0.67, IRON, { seg: 5 });
  m.sphere(0.082, x + 0.67, 5.65, z - 0.67, 0xff5523, { ico: 0 });
  for (let i = -1; i <= 1; i++) {
    m.box(0.052, 0.47, 1.55, x + i * 0.69, 4.05, z, STEEL);
    m.box(1.55, 0.47, 0.052, x, 4.05, z + i * 0.69, STEEL);
  }
}

function cargo(m, x, y, z, color) {
  m.box(2.6, 1.03, 1.09, x, y + 0.515, z, color);
  for (let i = -5; i <= 5; i++) m.box(0.066, 1.07, 1.12, x + i * 0.226, y + 0.535, z, color);
  for (const s of [-1, 1]) {
    m.box(0.048, 0.98, 1.10, x + s * 1.31, y + 0.52, z, STEEL);
    m.box(2.68, 0.058, 0.086, x, y + 1.04, z + s * 0.53, color);
  }
}

function hangar(m, x, z) {
  m.box(5.2, 1.35, 5.35, x, 0.67, z, 0x676851);
  m.box(4.35, 1.62, 5.44, x, 0.82, z, IRON);
  m.box(3.84, 1.48, 5.48, x, 0.74, z, 0x56595a);
  for (const s of [-1, 1]) {
    m.box(0.92, 1.87, 5.52, x + 2.14 * s, 0.935, z, CEMENT);
    m.box(0.95, 0.23, 5.54, x + 2.14 * s, 1.38, z, 0xac502d);
  }
  const roof = new THREE.CylinderGeometry(2.58, 2.58, 5.49, 15, 1, false, HALF_PI, Math.PI);
  m.add(roof, 0x828573, mat(x, 1.7, z, HALF_PI, 0, 0, 1, 1, 0.55));
  for (let i = -4; i <= 4; i++) {
    m.add(roof, STEEL, mat(x, 1.7, z + i * 0.67, HALF_PI, 0, 0, 1.012, 0.018, 0.572));
  }
  m.box(1, 0.10, 5.56, x, 2.2, z, 0xf3cb77);
}

function oilTank(m, x, z) {
  m.cyl(1.54, 1.56, 2.48, x, 1.24, z, 0xb7b5a5, { seg: 20 });
  for (const y of [0.18, 1.25, 2.42]) m.cyl(1.6, 1.6, 0.09, x, y, z, STEEL, { seg: 20 });
  m.cyl(1.58, 1.58, 0.35, x, 1.83, z, 0xb55338, { seg: 20 });
  m.cyl(0.68, 1.54, 0.28, x, 2.62, z, CHALK, { seg: 20 });
  m.cyl(0.32, 0.32, 0.19, x, 2.84, z, STEEL, { seg: 8 });
  for (const s of [-1, 1]) m.box(0.052, 2.81, 0.052, x + s * 0.24, 1.4, z + 1.62, IRON);
  for (let i = 0; i < 10; i++) m.box(0.48, 0.053, 0.053, x, 0.14 + i * 0.26, z + 1.64, IRON);
}

function antenna(scene, m, x, z, ctx) {
  m.cyl(1.5, 1.85, 0.58, x, 0.29, z, CEMENT, { seg: 8 });
  m.cyl(0.46, 1.17, 1.89, x, 1.45, z, STEEL, { seg: 8 });
  m.cyl(0.69, 0.69, 0.46, x, 2.31, z, 0x9e442a, { seg: 12 });
  // Dish and feed horns share a pivot on the pedestal.
  const a = new Model();
  a.cyl(0.51, 0.64, 0.38, 0, 0, 0, IRON, { seg: 10 });
  const dish = new THREE.LatheGeometry(
    [[0,0],[0.69,0.07],[1.37,0.23],[2.12,0.59],[2.11,0.69],[1.36,0.34],[0.68,0.17],[0,0.14]]
      .map(([r, y]) => new THREE.Vector2(r, y)), 32);
  a.add(dish, CHALK, mat());
  a.torus(2.12, 0.058, 0, 0.65, 0, STEEL, { rx: HALF_PI, rs: 4, ts: 32 });
  for (let i = 0; i < 4; i++) {
    const t = i * HALF_PI;
    a.box(0.055, 2.29, 0.055, Math.cos(t) * 0.9, 1.13, -Math.sin(t) * 0.9, STEEL, { rz: 0.9, ry: t });
  }
  a.cyl(0.19, 0.29, 0.44, 0, 1.94, 0, 0xa84b2a, { seg: 8 });
  const pivot = weatheredMesh(a, ctx);
  pivot.position.set(x, 2.77, z);
  pivot.rotation.order = "YXZ";
  pivot.rotation.x = 0.84;
  scene.add(pivot);
  return pivot;
}

function radioMast(m, x, z, height) {
  const seg = height / 7;
  for (let k = 0; k < 7; k++) {
    const color = k % 2 ? CHALK : 0xb54732;
    const y = seg * (k + 0.5), tilt = Math.atan2(0.6, seg) * ((k % 2) * 2 - 1);
    for (const s of [-1, 1]) {
      for (const t of [-1, 1]) m.box(0.074, seg, 0.074, x + s * 0.31, y, z + t * 0.31, color);
      m.box(0.057, Math.hypot(0.6, seg), 0.057, x + s * 0.31, y, z, color, { rx: tilt });
      m.box(0.057, Math.hypot(0.6, seg), 0.057, x, y, z + s * 0.31, color, { rz: tilt });
    }
    m.box(0.75, 0.065, 0.75, x, y + seg * 0.5, z, color);
  }
  m.cyl(0.037, 0.068, 1.53, x, height + 0.75, z, IRON, { seg: 6 });
  m.sphere(0.121, x, height + 1.55, z, 0xff521a, { ico: 1 });
  for (const s of [-1, 1]) m.box(0.17, 1.22, 0.35, x + s * 0.43, height * 0.86, z, CHALK);
}

function outskirts(m, w, h) {
  radioMast(m, w * 0.875, -9.32, 7.8);
  for (const [x, z] of [[w + 5.2, -8.6], [w + 8.7, -9.7], [w + 10, -6.3]]) {
    m.cyl(0.33, 0.49, 4.5, x, 2.25, z, 0x746e64);
    m.cyl(0.35, 0.36, 0.43, x, 3.61, z, CHALK);
    m.cyl(0.38, 0.38, 0.21, x, 4.42, z, STEEL);
  }
  const rubble = new THREE.IcosahedronGeometry(1, 0);
  for (let i = 0; i < 360; i++) {
    const side = i % 2 ? -1 : 1;
    const x = i % 3 ? rnd(i, 2) * (w + 18) - 9 : w / 2 + side * (w / 2 + 9 + rnd(i, 11) * 3);
    const z = i % 3 ? (side > 0 ? h + 1.1 + rnd(i, 5) * 7 : -10 - rnd(i, 14) * 3) : rnd(i, 13) * h;
    const r = 0.067 + rnd(i, 24) ** 3 * 0.79;
    m.add(rubble, [0x726456, 0x8e7765, 0x82755e, 0x6a673b][i % 4], mat(x, 0, z, 0, i, 0, r, r * 0.61, r * 0.71));
  }
}

function perimeter(m, w, h) {
  // Keep the near perimeter low so that a camera looking north can see the battle.
  for (const z of [-0.71, h + 0.71]) {
    for (let x = 0; x < w; x += 2) {
      m.box(1.94, 0.38, 0.47, x + 1, 0.19, z, x % 6 ? CEMENT : 0x776e59);
      m.box(0.06, 1.03, 0.06, x, 0.50, z, STEEL);
      m.box(0.06, 0.32, 0.06, x, 1.09, z + 0.08, STEEL, { rx: 0.69 });
    }
    for (const y of [0.68, 0.95, 1.21]) m.box(w, 0.021, 0.021, w / 2, y, z + (y > 1 ? 0.19 : 0), IRON);
  }
  for (const x of [-0.53, w + 0.53]) {
    for (let i = 0; i < h; i += 2) {
      if (i % 10 === 4 || i % 10 === 6) continue;
      m.box(0.49, 0.68, 1.95, x, 0.34, i + 1, CEMENT);
      m.box(0.52, 0.17, 1.99, x, 0.61, i + 1, STEEL);
    }
  }
}

function facilities(scene, m, D, ctx) {
  const { w, h } = D.map;
  const pad = Math.min(w - 6, 0.72 * w);
  perimeter(m, w, h);
  outskirts(m, w, h);
  tower(m, -3, 5);
  tower(m, w + 2.1, h - 4.2);
  if (D.fits(w * 0.44, -2.72, 1.1)) tower(m, w * 0.44, -2.72);
  for (let i = 0; i < (w > 45 ? 3 : 2); i++) if (D.fits(2 + i * 6.36, -4.81, 2.6, 2.8)) hangar(m, 2 + i * 6.36, -4.81);
  for (const x of [w - 5.2, w - 1.6, w + 2]) {
    oilTank(m, x, -3.2);
    oilTank(m, x, -6.68);
  }
  const COLORS = [0x785238, 0x695e45, 0x535f5b, 0x8c4a34, 0x4b636b];
  for (let i = 0; i < 6; i++) {
    const x = i % 2 ? -2.58 : -5.42, z = h / 2 - 3.4 + Math.floor(i / 2) * 1.36;
    cargo(m, x, 0, z, COLORS[i % 5]);
    if (i % 3) cargo(m, x, 1.08, z, COLORS[(i + 2) % 5]);
    cargo(m, w + 3.09, 0, 5 + i * 1.38, COLORS[(i + 1) % 5]);
    const back = -3 - Math.floor(i / 2) * 1.41;
    if (w > 45 && D.fits(34 + i % 2 * 3, back, 1.4, 0.6)) cargo(m, 34 + i % 2 * 3, 0, back, COLORS[i % 5]);
  }
  if (w > 45) {
    // Utility buildings and supply stores along the far access road.
    for (const x of [w + 5.6, -6.4]) {
      m.box(4, 1.59, 7.5, x, 0.79, h - 9, CEMENT);
      m.box(4.35, 0.19, 7.85, x, 1.63, h - 9, 0x5c6456);
      for (let i = 0; i < 4; i++) m.box(4.15, 0.5, 0.83, x, 1.07, h - 11.4 + i * 1.43, IRON);
      for (let i = 0; i < 14; i++) m.box(4.39, 0.07, 0.075, x, 1.75, h - 12.73 + i * 0.56, STEEL);
    }
  }
  return antenna(scene, m, pad, -4.35, ctx);
}

function dustTexture() {
  return canvasTexture(128, 128, (g) => {
    const img = g.createImageData(128, 128);
    for (let y = 0, p = 0; y < 128; y++) for (let x = 0; x < 128; x++) {
      const r = Math.hypot(x - 64, y - 64) / 60;
      const n = noise2(x / 21, y / 21, 4) * 0.62 + noise2(x / 8, y / 8, 62) * 0.24 + noise2(x / 3, y / 3, 97) * 0.14;
      const light = 232 - 63 * (1 - n) + (64 - y) * 0.64;
      img.data[p++] = light;
      img.data[p++] = light;
      img.data[p++] = light;
      img.data[p++] = 255 * clamp(1.32 - r * 1.58 + n * 0.61, 0, 1) * clamp((1 - r) * 4, 0, 1);
    }
    g.putImageData(img, 0, 0);
  });
}

export default {
  ...military,
  id: "frontline",
  name: "军事基地",
  blurb: "荒漠机场 · 装甲突击 · 混凝土工事",
  exposure: 1.02,
  bar: { ...military.bar, coreY: 3.73 },
  mountain: { ramp: [0x9a7e5f, 0x5c5251, 0x857870, 0xb0a294, 0xf2eadd] },
  env(scene, D, ctx) {
    prepareMaterials(ctx);
    light(scene, D.map);
    highlands(scene, D.map);
    scene.add(airfield(D));
    const scenery = new Model();
    const dish = facilities(scene, scenery, D, ctx);
    outcrops(scenery, D.lowRocks);
    scene.add(weatheredMesh(scenery, ctx));
    const plume = new Particles(new THREE.PlaneGeometry(2, 2),
      new THREE.MeshBasicMaterial({ map: dustTexture(), depthWrite: false }),
      42, { alpha: true, billboard: true });
    scene.add(plume.mesh);
    let phase = 0;
    const onBeforeRender = scene.onBeforeRender;
    scene.onBeforeRender = (renderer, self, camera) => {
      onBeforeRender(renderer, self, camera);
      plume.reset();
      plume.camQ = camera.quaternion;
      for (let i = 0; i < 42; i++) {
        const k = (i / 42 + phase) % 1;
        const x = D.map.w + 5.2 + k * k * 10 + k * Math.sin(i * 3.6);
        const y = 4.48 + 6.6 * Math.sqrt(k) + k * Math.cos(i * 4.8);
        plume.add(x, y, -8.6 - k * 2, 0.41 + k * 3.4, 0x49443f, 0, 0, i, undefined, undefined, 0.47 * (1 - k));
      }
      plume.commit();
    };
    return { update(t) {
      phase = t / 448;
      dish.rotation.y = -0.7 + 0.43 * Math.sin(t / 145);
    } };
  },
  wall, unit, building,
  drawUnit(u, P, t, ctx) {
    if (u.type !== "jet") return military.drawUnit(u, P, t, ctx);
    // Soft projection directly beneath the aircraft, in addition to the sunlight.
    P.decal.add(u.x, 0.026, u.z, 1.28, 0x1d1b19, -HALF_PI, -u.heading, 0, 0.85, 1, 0.54);
    const y = u.alt + Math.sin(t * 0.07 + u.id) * 0.06;
    for (const s of [-1, 1]) {
      const x = u.x - Math.cos(u.heading) * 1.04 - Math.sin(u.heading) * s * 0.146;
      const z = u.z - Math.sin(u.heading) * 1.04 + Math.cos(u.heading) * s * 0.146;
      P.flash.add(x, y, z, 0.24, 0xff8a30, 0, 0, 0, 0.18, 1, 0.82);
    }
    for (let i = 0; i < 10; i++) {
      const p = unitPosAt(ctx.D, u.id, t - i);
      if (!p) break;
      const k = i / 10;
      for (const s of [-1, 1]) {
        const x = p.x - Math.cos(p.heading) - Math.sin(p.heading) * s * 0.42;
        const z = p.z - Math.sin(p.heading) + Math.cos(p.heading) * s * 0.42;
        P.smoke.add(x, y, z, 0.126 + 0.112 * k, 0xe7ecf6, 0, 0, 0, 0.069 + k * 0.10, 1, (1 - k) * 0.44);
      }
    }
  },
  layers() {
    const layers = military.layers();
    const map = dustTexture();
    for (const [name, capacity] of [["dust", 500], ["smoke", 1100], ["fire", 400]]) {
      const material = new THREE.MeshBasicMaterial({ map, depthWrite: false });
      if (name === "fire") material.blending = THREE.AdditiveBlending;
      layers[name] = new Particles(new THREE.PlaneGeometry(2.4, 2.4), material,
        capacity, { alpha: true, billboard: true, renderOrder: name === "fire" ? 5 : 2 });
    }
    return layers;
  },
};
