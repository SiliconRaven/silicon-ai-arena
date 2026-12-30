// Spring above the clouds. The village is scenery outside the replay field.
import { THREE, Model, canvasTexture, mat, outlineGeometry, outlineMaterial, rnd } from "../kit.js";
import cel from "./cel.js";
import { garden, homes } from "./storybook-garden.js";

const TAU = Math.PI * 2;
const INK = 0x4b283f, PLUM = 0x952947, RED = 0xe82e43, CORAL = 0xff6945;
const GOLD = 0xffba24, CREAM = 0xffebbd, WOOD = 0x753a39, GLASS = 0x21576a;

function model(parent, parts, material, outline) {
  const geo = parts.geometry();
  const mesh = new THREE.Mesh(geo, material);
  mesh.castShadow = mesh.receiveShadow = true;
  parent.add(mesh);
  if (outline) mesh.add(new THREE.Mesh(outlineGeometry(geo), outlineMaterial(INK, outline)));
  return mesh;
}

function spire(m, x, y, z, r, h) {
  // Flared tiers with a shadow under the eaves and a gold bead at the peak.
  m.cyl(r, r * 0.84, h * 0.1, x, y, z, PLUM, { seg: 16 });
  m.cyl(r * 1.01, r, h * 0.049, x, y + h * 0.057, z, GOLD, { seg: 16 });
  for (const [a, b, rise, height, c] of [
    [1, 0.58, 0.24, 0.32, RED], [0.73, 0.34, 0.5, 0.32, 0xf23a39], [0.46, 0.02, 0.8, 0.46, CORAL],
  ]) m.cyl(r * b, r * a, h * height, x, y + h * rise, z, c, { seg: 16 });
  m.sphere(r * 0.13, x, y + 1.03 * h, z, GOLD, { seg: 8, rings: 6 });
}

function castle(size, material) {
  const root = new THREE.Group(), m = new Model();
  m.box(2.94, 0.28, 2.94, 0, 0.14, 0, 0x835765, { r: 0.09 });
  m.box(2.85, 0.15, 2.85, 0, 0.31, 0, 0xe3aa74, { r: 0.06 });
  m.box(2.37, 1.04, 2.32, 0, 0.83, 0, CREAM, { r: 0.1 });
  m.box(2.41, 0.28, 2.37, 0, 1.33, 0, PLUM, { r: 0.1 });
  m.box(2.45, 0.076, 2.39, 0, 1.39, 0, GOLD, { r: 0.04 });
  for (const direction of [-1, 1]) for (let i = -1; i <= 1; i++) {
    m.box(0.23, 0.21, 0.24, i * 0.42, 1.51, 1.06 * direction, CREAM, { r: 0.03 });
    m.box(0.24, 0.21, 0.23, 1.06 * direction, 1.51, i * 0.42, CREAM, { r: 0.03 });
  }
  for (const x of [-1.03,1.03]) for (const z of [-1.03,1.03]) {
    const y = z < 0 ? 2 : 1.69;
    m.cyl(0.32, 0.41, y - 0.18, x, y / 2 + 0.09, z, CREAM, { seg: 12 });
    m.cyl(0.38, 0.42, 0.19, x, 0.46, z, 0xc98e6b);
    m.cyl(0.39, 0.35, 0.11, x, y - 0.12, z, GOLD);
    for (let i = 0; i < 4; i++) {
      const a = i * TAU / 4;
      m.box(0.115, 0.39, 0.065, x + Math.sin(a) * 0.342, y - 0.51, z + Math.cos(a) * 0.342,
        INK, { ry: a, r: 0.03 });
    }
    spire(m, x, y, z, 0.51, z < 0 ? 1.04 : 0.91);
  }
  // Round keep, brass clock and arched double gate.
  m.cyl(0.76, 0.87, 1.22, 0, 1.89, 0, 0xfff0cf, { seg: 20 });
  m.cyl(0.85, 0.8, 0.15, 0, 2.32, 0, GOLD, { seg: 20 });
  for (let i = 0; i < 8; i++) {
    const a = i * TAU / 8;
    m.box(0.18, 0.39, 0.095, Math.sin(a) * 0.801, 1.93, Math.cos(a) * 0.801, PLUM, { ry: a, r: 0.036 });
  }
  for (const [r, z, color] of [[0.347,0.84,PLUM], [0.31,0.88,GOLD], [0.26,0.92,0xfff9d6]]) {
    m.cyl(r, r, 0.067, 0, 1.96, z, color, { rx: Math.PI / 2, seg: 20 });
  }
  m.box(0.05, 0.21, 0.032, 0.032, 2.04, 0.97, INK, { rz: -0.41 });
  m.box(0.15, 0.05, 0.032, -0.06, 1.96, 0.974, INK);
  for (const [r, z, c] of [[0.51,1.18,0xd38756], [0.41,1.22,INK], [0.34,1.25,WOOD]]) {
    m.box(2 * r, 0.52, 0.13, 0, 0.63, z, c);
    m.cyl(r, r, 0.13, 0, 0.88, z, c, { rx: Math.PI / 2, seg: 16 });
  }
  m.box(0.035, 0.8, 0.04, 0, 0.78, 1.32, INK);
  for (const x of [-0.16, 0.16]) m.sphere(0.058, x, 0.72, 1.33, GOLD, { ico: 0 });
  spire(m, 0, 2.43, 0, 1.07, 1.28);
  m.cyl(0.026, 0.047, 0.89, 0, 4.04, 0, GOLD, { seg: 7 });
  m.sphere(0.09, 0, 4.5, 0, GOLD, { ico: 1 });
  const castleMesh = model(root, m, material, 0.019);
  castleMesh.scale.setScalar(size / 3);
  const banner = new Model();
  banner.cone(0.25, 0.83, 0.41, 0, 0, RED, { rz: -Math.PI / 2, seg: 4, sz: 0.16 });
  banner.box(0.14, 0.14, 0.09, 0.17, 0, 0, GOLD, { rz: Math.PI / 4 });
  const flag = model(castleMesh, banner, material, 0.018);
  flag.position.y = 4.18;
  return { root, update(t) { flag.rotation.y = 0.14 + Math.cos(0.064 * t) * 0.19; } };
}

function wall(ctx) {
  const m = new Model();
  m.box(0.99, 0.21, 0.99, 0, 0.11, 0, 0x925970, { r: 0.045, seg: 2 });
  m.box(0.91, 0.53, 0.91, 0, 0.424, 0, CREAM, { r: 0.044, seg: 2 });
  m.box(0.97, 0.15, 0.97, 0, 0.704, 0, PLUM, { r: 0.03, seg: 2 });
  m.box(0.94, 0.085, 0.94, 0, 0.794, 0, CORAL, { r: 0.026, seg: 2 });
  m.box(0.22, 0.04, 0.22, 0, 0.847, 0, GOLD, { ry: Math.PI / 4 });
  for (const x of [-0.32,0.32]) for (const z of [-0.32,0.32]) {
    m.box(0.26, 0.2, 0.26, x, 0.91, z, 0xffefc9, { r: 0.035, seg: 2 });
  }
  const geometry = m.geometry();
  return [
    { geometry, material: ctx.paint },
    { geometry: outlineGeometry(geometry), material: outlineMaterial(INK, 0.018), castShadow: false, receiveShadow: false },
  ];
}

function star(m, x, y, z, r, face = 0) {
  const shape = new THREE.Shape();
  for (let i = 0; i < 10; i++) {
    const a = i * TAU / 10 + Math.PI / 2, d = i % 2 ? r * 0.46 : r;
    const u = d * Math.cos(a), v = d * Math.sin(a);
    if (i) shape.lineTo(u,v);
    else shape.moveTo(u,v);
  }
  m.add(new THREE.ShapeGeometry(shape), 0xffe060, mat(x, y, z, face ? 0 : -Math.PI / 2, face < 0 ? Math.PI : 0));
}

function cannon(material) {
  const root = new THREE.Group(), turret = new THREE.Group();
  const base = new Model(), gun = new Model();
  base.box(1.75, 0.29, 1.75, 0, 0.16, 0, PLUM, { r: 0.11 });
  base.box(1.66, 0.14, 1.66, 0, 0.32, 0, RED, { r: 0.06 });
  base.cyl(0.58, 0.74, 0.28, 0, 0.46, 0, CREAM, { seg: 16 });
  base.cyl(0.63, 0.58, 0.08, 0, 0.58, 0, GOLD, { seg: 16 });
  for (const x of [-0.62,0.62]) for (const z of [-0.62,0.62]) {
    base.cyl(0.07, 0.08, 0.075, x, 0.4, z, GOLD, { seg: 6 });
  }
  gun.box(0.89, 0.5, 0.86, 0, 0.86, 0, RED, { r: 0.15 });
  gun.box(0.16, 0.53, 0.89, -0.15, 0.86, 0, CREAM, { r: 0.06 });
  gun.cyl(0.19, 0.23, 0.105, 0.03, 1.136, 0, PLUM, { seg: 12 });
  star(gun, 0.03, 1.19, 0, 0.175);
  const axis = { rz: -Math.PI / 2, seg: 12 };
  gun.cyl(0.144, 0.17, 1.07, 0.96, 0.88, 0, 0x3e395d, axis);
  gun.cyl(0.19, 0.235, 0.23, 0.53, 0.88, 0, GOLD, axis);
  gun.cyl(0.22, 0.19, 0.28, 1.41, 0.88, 0, 0x443650, axis);
  gun.cyl(0.215, 0.21, 0.065, 1.34, 0.88, 0, GOLD, axis);
  gun.cyl(0.135, 0.135, 0.018, 1.554, 0.88, 0, 0x150f28, axis);
  for (const dir of [-1,1]) {
    gun.cyl(0.206, 0.206, 0.05, 0.16, 0.855, dir * 0.447, PLUM, { rx: Math.PI / 2 });
    star(gun, 0.16, 0.855, dir * 0.475, 0.177, dir);
  }
  model(root, base, material, 0.024);
  model(turret, gun, material, 0.019);
  root.add(turret);
  return { root, turret };
}

function jet(side, material) {
  const root = new THREE.Group(), hull = new THREE.Group(), m = new Model();
  const blue = side === "attack", paint = blue ? 0x3278f7 : RED, deep = blue ? 0x1741b6 : PLUM;
  const axis = { rz: -Math.PI / 2, seg: 12 };
  m.sphere(0.231, 0, 0, 0, paint, { sx: 2.85, sy: 0.92 });
  m.sphere(0.184, 0.053, -0.068, 0, 0xfff9df, { sx: 3.12 });
  m.cyl(0.153, 0.19, 0.095, 0.468, 0.008, 0, CREAM, axis);
  m.sphere(0.148, 0.535, 0.006, 0, GOLD, { sx: 1.08 });
  // Dark gasket, blue glass and an asymmetric sun glint.
  m.sphere(0.18, 0.15, 0.15, 0, 0x192645, { sx: 1.59, sy: 0.86 });
  m.sphere(0.16, 0.15, 0.21, 0, 0x34adf7, { sx: 1.54, sy: 0.92 });
  m.sphere(0.054, 0.2, 0.339, 0.045, 0xeeffff, { sx: 1.6, sy: 0.42, seg: 8, rings: 5 });
  for (const dir of [-1,1]) {
    const a = dir * -0.29;
    m.box(0.415, 0.082, 0.76, -0.045, -0.028, 0.421 * dir, paint, { ry: a, r: 0.04 });
    m.box(0.42, 0.09, 0.083, -0.132, -0.028, 0.713 * dir, CREAM, { ry: a, r: 0.025 });
    m.cyl(0.143, 0.143, 0.022, -0.058, 0.016, dir * 0.468, deep);
    star(m, -0.058, 0.029, dir * 0.468, 0.133);
    m.box(0.24, 0.067, 0.39, -0.531, 0.034, dir * 0.176, deep, { ry: a, r: 0.03 });
  }
  m.box(0.228, 0.43, 0.075, -0.497, 0.218, 0, paint, { rz: 0.42, r: 0.037 });
  m.box(0.228, 0.069, 0.08, -0.553, 0.344, 0, GOLD, { rz: 0.42, r: 0.02 });
  m.cyl(0.151, 0.117, 0.16, -0.611, 0, 0, INK, axis);
  m.sphere(0.09, -0.697, 0, 0, 0xffaa23, { sx: 1.42, seg: 8, rings: 5 });
  model(hull, m, material, 0.014);
  root.add(hull);
  return { root, hull };
}

function windmill(m, x, z, color) {
  m.cyl(0.75, 1.15, 3.19, x, 1.58, z, CREAM, { seg: 16 });
  m.cyl(1.09, 1.18, 0.52, x, 0.26, z, WOOD);
  m.cyl(1.15, 1.08, 0.18, x, 1.96, z, WOOD);
  m.cone(1.24, 1.94, x, 3.96, z, color, { seg: 16 });
  m.cyl(1.28, 1.13, 0.21, x, 2.96, z, PLUM);
  m.sphere(0.15, x, 4.96, z, GOLD, { ico: 1 });
  m.box(0.67, 1.31, 0.22, x, 0.64, z + 1.03, WOOD, { r: 0.08 });
  for (const dx of [-0.62,0.62]) m.box(0.25, 0.46, 0.18, x + dx, 1.45, z + 0.74, GLASS, { r: 0.06 });
}

function sails() {
  const rotor = new Model();
  for (let i = 0; i < 4; i++) {
    const a = i * TAU / 4;
    const blade = (w, h, x, y, z, c) => rotor.box(w, h, 0.075, x * Math.cos(a) - y * Math.sin(a),
      y * Math.cos(a) + x * Math.sin(a), z, c, { rz: a });
    blade(0.13, 2.39, 0, 1.18, 0, WOOD);
    blade(0.65, 1.69, 0.24, 1.58, 0.025, 0xc87535);
    blade(0.51, 1.51, 0.24, 1.58, 0.072, 0xfff9d6);
    for (let j = 0; j < 3; j++) blade(0.5, 0.057, 0.24, 1.04 + j * 0.41, 0.093, 0xe79747);
  }
  rotor.sphere(0.35, 0, 0, 0.12, RED);
  rotor.sphere(0.19, 0, 0, 0.38, GOLD);
  return rotor;
}

function cottage(m, x, z, c) {
  m.box(2.62, 1.48, 1.96, x, 0.73, z, CREAM);
  m.box(2.72, 0.32, 2.06, x, 0.15, z, WOOD);
  for (const dir of [-1, 1]) {
    m.box(3.09, 0.25, 1.81, x, 1.89, z + dir * 0.67, c, { rx: dir * 0.74 });
    m.box(0.43, 0.61, 0.19, x + dir * 0.83, 0.9, z + 0.98, GLASS);
    m.box(0.65, 0.08, 0.22, x + dir * 0.83, 0.56, z + 1, WOOD);
  }
  m.box(0.55, 1.17, 0.18, x, 0.57, z + 1, WOOD);
  m.box(0.37, 1.16, 0.36, x + 0.95, 2.27, z - 0.15, 0xa94435);
}

function village(scene, D, material) {
  const { map } = D, m = new Model(), rotors = [], [west, middle, east] = homes(D);
  for (const [x, roof] of [[west,0x3784ac], [east,0xea4431]]) {
    if (x === null) continue;
    windmill(m, x, -2.72, roof);
    const rotor = model(scene, sails(), material);
    rotor.position.set(x, 2.92, -1.32);
    rotors.push(rotor);
  }
  if (middle !== null) {
    cottage(m, middle, -2.6, 0xde5632);
    if (map.w > 46 && D.fits(middle + 3.16, -3.2, 1.6, 1.4)) cottage(m, middle + 3.16, -3.2, 0x257982);
  }
  for (const sign of [-1, 1]) {
    const x = sign === -1 ? -1.79 : map.w + 1.79;
    for (const dir of [-1,1]) {
      const z = map.h / 2 + dir * 2.17;
      m.cyl(0.06, 0.095, 2.47, x, 1.2, z, WOOD);
      m.sphere(0.13, x, 2.5, z, GOLD, { ico: 1 });
      m.box(1.05, 0.71, 0.08, x + sign * 0.53, 1.98, z, sign < 0 ? 0x2466db : RED);
      m.box(0.32, 0.32, 0.1, x + sign * 0.45, 1.98, z, CREAM, { rz: Math.PI / 4 });
    }
  }
  model(scene, m, material);
  return rotors;
}

function cloudSea(scene, { w, h }) {
  scene.background = canvasTexture(4, 256, (g) => {
    const sky = g.createLinearGradient(0, 0, 0, 256);
    sky.addColorStop(0, "#55c8fa");
    sky.addColorStop(1, "#c2efff");
    g.fillStyle = sky;
    g.fillRect(0, 0, 4, 256);
  });
  scene.fog = new THREE.Fog(0xc8eeff, 109, 207);
  const sky = new Model();
  for (let i = 0; i < 68; i++) {
    const a = i * TAU / 68, inset = 6.7 + 7 * rnd(i, 2);
    const x = w / 2 + (w / 2 + inset) * Math.sign(Math.cos(a)) * Math.pow(Math.abs(Math.cos(a)), 0.57);
    const z = h / 2 + (h / 2 + inset) * Math.sign(Math.sin(a)) * Math.pow(Math.abs(Math.sin(a)), 0.57);
    const y = -5.3 - 4.8 * rnd(i, 4), r = 2.2 + rnd(i, 3) * 4.9;
    for (let j = 0; j < 5; j++) {
      const s = j === 0 ? r : (0.32 + rnd(i, j, 2) * 0.48) * r;
      sky.sphere(s, x + Math.cos(j * 2.4) * r * 0.73, y, z + Math.sin(j * 2.4) * r * 0.63,
        i % 4 === 1 ? 0xc0e5ff : 0xfffbf4, { seg: 8, rings: 5, sy: 0.56 });
    }
  }
  const clouds = new THREE.Mesh(sky.geometry(), new THREE.MeshLambertMaterial({ vertexColors: true, emissive: 0x193971 }));
  scene.add(clouds);
  // A distant belt of painted cumulus stays on the horizon as the camera
  // turns. The higher, nearer clouds below the orchard are actual relief.
  const haze = canvasTexture(4096, 384, (g, width, height) => {
    const blue = g.createLinearGradient(0, 0, 0, height);
    blue.addColorStop(0, "#55c8fa");
    blue.addColorStop(0.39, "#61d1ff");
    blue.addColorStop(0.61, "#b0eeff");
    blue.addColorStop(1, "#c2efff");
    g.fillStyle = blue;
    g.fillRect(0, 0, width, height);
    for (let i = 0; i < 37; i++) {
      const x = (i + 0.5) * width / 37 + (rnd(i, 1) - 0.5) * 32, y = 173 + 49 * rnd(i, 2);
      const r = 9 + 12 * rnd(i, 3);
      const wash = g.createLinearGradient(x, y - r, x, y + r);
      wash.addColorStop(0, "#fffeef");
      wash.addColorStop(0.59, "#edfcff");
      wash.addColorStop(1, "#a2e3ff");
      for (let j = -2; j < 3; j++) {
        const s = r * (0.82 - 0.24 * Math.abs(j) + 0.36 * rnd(i,j,4));
        g.beginPath();
        g.ellipse(x + j * r * 0.83, y - s * 0.32, s * 1.06, s * 0.87, 0, 0, TAU);
        g.fillStyle = wash;
        g.fill();
      }
      g.beginPath();
      g.ellipse(x - r * 0.58, y + r * 0.17, r * 2.71, r * 0.22, 0, 0, TAU);
      g.fill();
    }
    // Wide vertical fields of view can see both rims of the cloud belt.
    // Feather the painted sky into the background at those angles.
    g.globalCompositeOperation = "destination-in";
    const fade = g.createLinearGradient(0, 0, 0, height);
    fade.addColorStop(0, "transparent");
    fade.addColorStop(0.24, "white");
    fade.addColorStop(0.76, "white");
    fade.addColorStop(1, "transparent");
    g.fillStyle = fade;
    g.fillRect(0, 0, width, height);
  });
  const horizon = new THREE.Mesh(new THREE.CylinderGeometry(180, 180, 106, 80, 1, true),
    new THREE.MeshBasicMaterial({ map: haze, side: THREE.BackSide, fog: false, transparent: true, depthWrite: false }));
  horizon.renderOrder = -10;
  horizon.position.set(w / 2, 0, h / 2);
  scene.add(horizon);
}

function light(scene, { w, h }) {
  scene.add(new THREE.HemisphereLight(0xfffbff, 0xc0b3fa, 1.43));
  const sun = new THREE.DirectionalLight(0xfff3de, 2.03);
  sun.position.set(w / 2 - 24, 41, h / 2 + 5);
  sun.target.position.set(w / 2, 0, h / 2);
  sun.castShadow = true;
  sun.shadow.mapSize.set(2048, 2048);
  Object.assign(sun.shadow.camera, { left: -44, right: 44, top: 42, bottom: -42, near: 1, far: 113 });
  sun.shadow.camera.updateProjectionMatrix();
  sun.shadow.bias = -0.00029;
  sun.shadow.normalBias = 0.035;
  scene.add(sun, sun.target);
}

export default {
  ...cel,
  id: "storybook",
  name: "手绘卡通",
  blurb: "云上风车村 · 春日花林 · 红瓦钟楼",
  bar: { ...cel.bar, coreY: 5.18 },
  mountain: { ramp: [0x5fa04c, 0x5b4f86, 0x8272ab, 0xb9a3cc, 0xfff8ec] },
  env(scene, D, ctx) {
    ctx.paint = new THREE.MeshLambertMaterial({ vertexColors: true });
    light(scene, D.map);
    cloudSea(scene, D.map);
    garden(scene, D, ctx.paint);
    const rotors = village(scene, D, ctx.paint);
    return {
      update(t) {
        rotors.forEach((rotor, i) => { rotor.rotation.z = 0.8 + i * 0.6 - t * (0.008 + i * 0.002); });
      },
    };
  },
  wall,
  layers() {
    const layers = cel.layers();
    // Work in billboard space to keep captions lower and left of the burst.
    for (const key of ["wordBoom", "wordBang", "wordPop"]) {
      layers[key].mesh.geometry.scale(0.55, 0.55, 1).translate(-1.29, -1.26, 0);
    }
    const bursts = new Set([layers.starInk, layers.starOut, layers.starIn].map((p) => p.mesh.geometry));
    for (const geometry of bursts) geometry.scale(0.55, 0.55, 1);
    return layers;
  },
  building(type, side, size, s, ctx) {
    if (type === "at_gun") return cannon(ctx.paint);
    return type === "core" ? castle(size, ctx.paint) : cel.building(type, side, size, s, ctx);
  },
  unit(type, side, s, ctx, module) {
    return type === "jet" ? jet(side, ctx.paint) : cel.unit(type, side, s, ctx, module);
  },
};
