// (a) 玩具沙盘: a bright toy diorama on a wooden board. Rounded pastel blocks, soft daylight, cotton-ball smoke.
import * as THREE from "three";
import { Model, canvasTexture, groundText, rnd, noise2, Particles, roundedBox, mat, blobTexture } from "../kit.js";
import * as fx from "../fxlib.js";

const C = {
  def: 0xf07a6c, defLight: 0xffd0c6, defDark: 0xc85a50,
  atk: 0x58a4ee, atkLight: 0xcfe6ff, atkDark: 0x3a7cc6,
  cream: 0xfff4e2, stone: 0xeadfcd, ink: 0x5c5468, metal: 0x9a96ad, tread: 0x6c6878, gold: 0xffcf5a,
};
const SIDE = {
  attack: { main: C.atk, light: C.atkLight, dark: C.atkDark },
  defense: { main: C.def, light: C.defLight, dark: C.defDark },
};
const PAL = {
  fire: [0xffe46a, 0xffb040, 0xff7a4a, 0xe8604a],
  smoke: [0x9a92a8, 0xcfc8dc, 0xeeeaf4],
  smokeAlpha: 0.95,
  smokeSize: 0.6,
  debris: [0xfff4e2, 0xf07a6c, 0xffcf5a, 0x9a96ad],
  rubble: [0xeadfcd, 0xd8ccb8, 0xc9bca6],
  flash: 0xffd25a,
  flashSize: 1.1, flashAlpha: 0.55,
  ring: 0xffffff,
  spark: 0xfff6b0,
  flak: [0x8a8498, 0xc8c2d6],
  flakFlash: 0x9ad8ff,
  mineFire: [0xffffff, 0xffb070, 0xff6a5a],
  mineSmoke: [0xc8a882, 0xe6d6c0],
  scorch: 0x7a6e66,
  wreck: 0x6e6676, wreck2: 0x857d8e,
  trail: [0xffffff, 0xece8f4],
  contrail: 0xffffff,
  jetShadow: 0x3c3650, jetShadowAlpha: 0.28,
  dust: 0xf3e6cf,
};

let MAT, ROCK_MAT, SHOT_MATS;
export function mats() {
  if (MAT) return;
  MAT = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.62, metalness: 0.0 });
  ROCK_MAT = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.85, flatShading: true });
  SHOT_MATS = {};
}

function mesh(model, m = MAT) {
  const o = new THREE.Mesh(model.geometry(), m);
  o.castShadow = true;
  o.receiveShadow = true;
  return o;
}

// Barrel from a pivot along +X, raised by elev radians; z shifts it sideways.
function barrel(m, len, r, y, color, o = {}) {
  const e = o.elev || 0, z = o.z || 0, x0 = o.x || 0;
  const dx = Math.cos(e), dy = Math.sin(e);
  m.cyl(r, r, len, x0 + (dx * len) / 2, y + (dy * len) / 2, z, color, { rz: -(Math.PI / 2 - e), seg: 10 });
  m.cyl(r * 1.45, r * 1.45, len * 0.14, x0 + dx * len * 0.95, y + dy * len * 0.95, z, color, { rz: -(Math.PI / 2 - e), seg: 10 });
}

// A round-headed commander standing in the hatch.
function driver(side, x, y) {
  const g = new THREE.Group();
  g.position.set(x, y, 0);
  g.rotation.y = Math.PI / 2;
  g.scale.setScalar(0.42);
  const ph = new Model();
  ph.sphere(0.32, 0, 0.75, 0, 0xffe3cf, { seg: 12, rings: 8 });
  ph.sphere(0.34, 0, 0.84, -0.03, (SIDE[side] || SIDE.attack).dark, { seg: 12, rings: 8, sy: 0.7 });
  g.add(mesh(ph));
  return g;
}

export default {
  id: "toy",
  name: "玩具沙盘",
  blurb: "圆角积木 · 粉彩 · 柔光",
  toneMapping: THREE.NeutralToneMapping,
  exposure: 1.05,
  bar: { bgColor: 0xffffff, bgOpacity: 0.9, good: 0x6fd08c, mid: 0xffc94a, bad: 0xf06a5a, core: null },
  mountain: { ramp: [0xa3c79a, 0x7f7da6, 0x9c98c2, 0xc3bcdb, 0xffffff], base: -1.43 },

  env(scene, D) {
    mats();
    const W = D.map.w, H = D.map.h, m = D.map;
    scene.background = canvasTexture(4, 256, (g) => {
      const gr = g.createLinearGradient(0, 0, 0, 256);
      gr.addColorStop(0, "#c9d8ff");
      gr.addColorStop(0.55, "#f3e6ff");
      gr.addColorStop(1, "#ffe9dc");
      g.fillStyle = gr;
      g.fillRect(0, 0, 4, 256);
    });
    scene.add(new THREE.HemisphereLight(0xfdf6ff, 0xa9c9a4, 1.5));
    const sun = new THREE.DirectionalLight(0xfff1de, 2.3);
    sun.position.set(W / 2 - 22, 46, H / 2 + 26);
    sun.target.position.set(W / 2, 0, H / 2);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -44, right: 44, top: 36, bottom: -36, near: 1, far: 140 });
    sun.shadow.bias = -0.0008;
    sun.shadow.normalBias = 0.03;
    sun.shadow.radius = 4;
    scene.add(sun, sun.target);

    // Wooden board under the field.
    const board = new THREE.Mesh(roundedBox(W + 3.2, 1.4, H + 3.2, 0.6, 4), new THREE.MeshStandardMaterial({ color: 0xe8bf86, roughness: 0.7 }));
    board.position.set(W / 2, -0.72, H / 2);
    board.receiveShadow = true;
    scene.add(board);
    const table = new THREE.Mesh(new THREE.CircleGeometry(80, 48), new THREE.MeshStandardMaterial({ color: 0xf6efe6, roughness: 1 }));
    table.rotation.x = -Math.PI / 2;
    table.position.set(W / 2, -1.43, H / 2);
    table.receiveShadow = true;
    scene.add(table);

    // Felt-like ground with the zones painted on.
    const PX = 24;
    const tex = canvasTexture(W * PX, H * PX, (g) => {
      g.fillStyle = "#bfe5bd";
      g.fillRect(0, 0, W * PX, H * PX);
      for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) {
        const n = noise2(x / 7, y / 7, 3) * 0.6 + noise2(x / 2.5, y / 2.5, 9) * 0.4;
        g.fillStyle = `rgba(${n > 0.55 ? "255,255,240" : "120,170,120"},${Math.abs(n - 0.55) * 0.35})`;
        g.fillRect(x * PX, y * PX, PX, PX);
        if ((x + y) % 2 === 0) { g.fillStyle = "rgba(255,255,255,0.05)"; g.fillRect(x * PX, y * PX, PX, PX); }
      }
      const rr = (x, y, w, h, r) => { g.beginPath(); g.roundRect(x, y, w, h, r); };
      g.fillStyle = "rgba(150,195,255,0.55)";
      rr(6, 6, m.attack_w * PX - 12, H * PX - 12, 18);
      g.fill();
      g.strokeStyle = "rgba(255,255,255,0.8)";
      g.lineWidth = 4;
      g.setLineDash([14, 10]);
      g.stroke();
      const z = m.build_zone;
      g.fillStyle = "rgba(255,226,200,0.55)";
      rr(z[0] * PX + 4, z[1] * PX + 4, (z[2] - z[0]) * PX - 8, (z[3] - z[1]) * PX - 8, 22);
      g.fill();
      g.strokeStyle = "rgba(255,255,255,0.9)";
      g.stroke();
      g.setLineDash([]);
      // flower dots
      for (let i = 0; i < 260; i++) {
        const x = rnd(i, 1, 77) * W * PX, y = rnd(i, 2, 77) * H * PX;
        g.fillStyle = ["#fff7b0", "#ffd6e6", "#ffffff", "#d9ecff"][i % 4];
        g.beginPath();
        g.arc(x, y, 2.5, 0, Math.PI * 2);
        g.fill();
      }
    });
    const ground = new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.MeshStandardMaterial({ map: tex, roughness: 0.95 }));
    ground.rotation.x = -Math.PI / 2;
    ground.position.set(W / 2, 0, H / 2);
    ground.receiveShadow = true;
    scene.add(ground);
    const ls = Math.min(1, W / 64);
    scene.add(groundText("进攻出发区", m.attack_w / 2, H / 2, 1.5 * ls, "rgba(255,255,255,0.95)", { rot: Math.PI / 2, stroke: "rgba(70,120,190,0.55)" }));
    const z = m.build_zone;
    scene.add(groundText("防守建造区", D.settle((z[0] + z[2]) / 2, z[3] - 1.2 * ls, 4, 0.8, 24), z[3] - 1.2 * ls, 1.3 * ls, "rgba(255,255,255,0.95)", { stroke: "rgba(200,110,90,0.5)" }));

    // Rocks: a rounded plinth per block with pastel boulders on it; trees around the board edge.
    const rm = new Model();
    D.lowRocks.forEach((r, ri) => {
      const w = r[2] - r[0], h = r[3] - r[1];
      rm.add(roundedBox(w - 0.1, 0.9, h - 0.1, 0.35, 3), 0xd9d2ec, mat(r[0] + w / 2, 0.45, r[1] + h / 2));
      const n = Math.max(2, Math.round(w * h * 0.28));
      for (let i = 0; i < n; i++) {
        const x = r[0] + 0.7 + rnd(ri, i, 1) * (w - 1.4), zz = r[1] + 0.7 + rnd(ri, i, 2) * (h - 1.4);
        const s = 0.55 + rnd(ri, i, 3) * 0.5;
        const col = [0xc6bfe0, 0xb6aed4, 0xd7d0ea, 0xa9b9d9][i % 4];
        rm.add(new THREE.IcosahedronGeometry(s, 1), col, mat(x, 0.8 + s * 0.4, zz, rnd(ri, i, 4) * 3, rnd(ri, i, 5) * 3, 0, 1, 0.7, 1));
      }
    });
    const rocks = new THREE.Mesh(rm.geometry(), ROCK_MAT);
    rocks.castShadow = rocks.receiveShadow = true;
    scene.add(rocks);
    const tm = new Model();
    const tree = (x, z, s, i) => {
      if (!D.fits(x, z, 0.6)) return;
      tm.cyl(0.08 * s, 0.1 * s, 0.5 * s, x, 0.25 * s, z, 0xb98a5e, { seg: 6 });
      tm.sphere(0.42 * s, x, 0.75 * s, z, [0x8fd48a, 0x7cc98a, 0xa6dc8e][i % 3], { seg: 10, rings: 8 });
    };
    let ti = 0;
    for (let x = -0.6; x <= W + 0.6; x += 2.3) {
      if (rnd(ti, 5) > 0.35) tree(x + rnd(ti, 6) * 0.6, -0.9, 0.8 + rnd(ti, 7) * 0.5, ti);
      ti++;
      if (rnd(ti, 5) > 0.45) tree(x + rnd(ti, 6) * 0.6, H + 0.9, 0.8 + rnd(ti, 7) * 0.5, ti);
      ti++;
    }
    for (let z2 = 1; z2 < H; z2 += 2.6) {
      if (rnd(ti, 8) > 0.4) tree(W + 0.9, z2, 0.8 + rnd(ti, 9) * 0.4, ti);
      ti++;
      if (rnd(ti, 8) > 0.4) tree(-0.9, z2, 0.8 + rnd(ti, 9) * 0.4, ti);
      ti++;
    }
    const trees = mesh(tm);
    trees.position.y = -0.02;
    scene.add(trees);
    return {};
  },

  layers(scene) {
    const ico = new THREE.IcosahedronGeometry(1, 1);
    return {
      fire: new Particles(ico, new THREE.MeshBasicMaterial({ color: 0xffffff }), 400, { alpha: true }),
      smoke: new Particles(new THREE.IcosahedronGeometry(1, 1), new THREE.MeshLambertMaterial({ color: 0xffffff, depthWrite: false }), 900, { alpha: true }),
      debris: new Particles(roundedBox(1, 1, 1, 0.2, 2), new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 0.7 }), 500, { castShadow: true, receiveShadow: true }),
      flash: new Particles(new THREE.SphereGeometry(1, 12, 8), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false }), 300, { alpha: true, renderOrder: 5 }),
      ring: new Particles(new THREE.RingGeometry(0.8, 1, 48), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 4 }),
      decal: new Particles(new THREE.PlaneGeometry(2, 2), new THREE.MeshBasicMaterial({ color: 0xffffff, map: blobTexture("rgba(255,255,255,1)", "rgba(255,255,255,0)"), depthWrite: false, polygonOffset: true, polygonOffsetFactor: -2 }), 200, { alpha: true, renderOrder: 1 }),
    };
  },

  wall() {
    mats();
    const m = new Model();
    m.add(roundedBox(0.94, 0.78, 0.94, 0.16, 3), C.cream, mat(0, 0.39, 0));
    m.add(roundedBox(0.7, 0.16, 0.7, 0.07, 2), C.defLight, mat(0, 0.84, 0));
    return [{ geometry: m.geometry(), material: MAT }];
  },

  building(type, side, size) {
    mats();
    const S = SIDE[side] || SIDE.defense;
    const root = new THREE.Group();
    const turret = new THREE.Group();
    const base = new Model(), top = new Model();
    let update = null;
    if (type === "core") {
      base.add(roundedBox(2.9, 0.45, 2.9, 0.2, 3), C.stone, mat(0, 0.22, 0));
      base.add(roundedBox(2.0, 1.5, 2.0, 0.28, 3), C.cream, mat(0, 1.15, 0));
      for (const [dx, dz] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
        base.cyl(0.36, 0.4, 2.1, dx * 1.05, 1.1, dz * 1.05, C.cream, { seg: 14 });
        base.cone(0.5, 0.7, dx * 1.05, 2.5, dz * 1.05, S.main, { seg: 14 });
      }
      base.add(roundedBox(0.7, 0.9, 0.2, 0.1, 2), S.dark, mat(0, 0.75, 1.0));
      const gem = new Model();
      gem.add(new THREE.OctahedronGeometry(0.55, 0), 0xc9a2ff, mat(0, 0, 0, 0, 0, 0, 1, 1.5, 1));
      const g = new THREE.Mesh(gem.geometry(), new THREE.MeshStandardMaterial({ vertexColors: true, emissive: 0x8a5cff, emissiveIntensity: 0.55, roughness: 0.25, flatShading: true }));
      g.position.y = 2.55;
      g.castShadow = true;
      root.add(g);
      update = (t) => { g.rotation.y = t * 0.03; g.position.y = 2.6 + Math.sin(t * 0.05) * 0.08; };
    } else if (type === "at_gun") {
      base.add(roundedBox(1.75, 0.42, 1.75, 0.2, 3), S.main, mat(0, 0.21, 0));
      base.cyl(0.62, 0.7, 0.16, 0, 0.5, 0, S.dark, { seg: 18 });
      top.add(roundedBox(0.95, 0.42, 0.9, 0.18, 3), C.cream, mat(0, 0.78, 0));
      barrel(top, 1.25, 0.1, 0.8, C.ink, { x: 0.3 });
      top.sphere(0.12, -0.1, 1.02, 0, S.main, { seg: 8, rings: 6 });
    } else if (type === "mg_tower") {
      base.cyl(0.36, 0.44, 1.2, 0, 0.6, 0, C.cream, { seg: 14 });
      base.cyl(0.46, 0.46, 0.16, 0, 0.3, 0, S.main, { seg: 14 });
      base.cyl(0.42, 0.42, 0.14, 0, 1.12, 0, S.main, { seg: 14 });
      top.sphere(0.3, 0, 1.3, 0, S.light, { seg: 12, rings: 8, sy: 0.8 });
      barrel(top, 0.55, 0.035, 1.34, C.ink, { z: 0.08, x: 0.15 });
      barrel(top, 0.55, 0.035, 1.34, C.ink, { z: -0.08, x: 0.15 });
    } else if (type === "aa_gun") {
      base.cyl(0.86, 0.9, 0.34, 0, 0.17, 0, S.main, { seg: 24 });
      base.cyl(0.55, 0.55, 0.14, 0, 0.4, 0, C.cream, { seg: 18 });
      top.add(roundedBox(0.66, 0.4, 0.8, 0.14, 3), C.cream, mat(0, 0.66, 0));
      barrel(top, 1.0, 0.06, 0.72, C.ink, { elev: 0.75, z: 0.2, x: 0.05 });
      barrel(top, 1.0, 0.06, 0.72, C.ink, { elev: 0.75, z: -0.2, x: 0.05 });
      top.sphere(0.16, -0.25, 0.92, 0, 0x9ad8ff, { seg: 10, rings: 6 });
    } else if (type === "missile") {
      base.add(roundedBox(1.75, 0.36, 1.75, 0.18, 3), S.main, mat(0, 0.18, 0));
      top.add(roundedBox(1.0, 0.55, 1.0, 0.16, 3), C.cream, mat(0, 0.7, 0, 0, 0, 0.35));
      for (const [dy, dz] of [[0.12, 0.22], [0.12, -0.22], [-0.12, 0.22], [-0.12, -0.22]]) top.sphere(0.1, 0.48, 0.86 + dy, dz, 0xff9a5a, { seg: 8, rings: 6 });
    } else {
      // A building type this gallery does not know yet: a neutral block in the side colour.
      base.add(roundedBox(size * 0.9, 0.8, size * 0.9, 0.2, 3), S.light, mat(0, 0.4, 0));
      barrel(top, 0.8, 0.08, 0.9, C.ink, {});
    }
    root.add(mesh(base));
    if (top.parts.length) { turret.add(mesh(top)); root.add(turret); }
    return { root, turret: top.parts.length ? turret : null, update };
  },

  unit(type, side, s, ctx, module) {
    mats();
    const S = SIDE[side] || SIDE.attack;
    const root = new THREE.Group(), hull = new THREE.Group(), turret = new THREE.Group();
    root.add(hull);
    const b = new Model(), tm = new Model();
    let wheels = null;
    if (type === "tank") {
      b.add(roundedBox(1.08, 0.3, 0.62, 0.12, 3), S.main, mat(0, 0.3, 0));
      for (const z of [-0.36, 0.36]) b.add(roundedBox(1.12, 0.26, 0.2, 0.11, 3), C.tread, mat(0, 0.15, z));
      b.add(roundedBox(0.2, 0.12, 0.5, 0.05, 2), S.light, mat(0.42, 0.42, 0));
      tm.add(roundedBox(0.52, 0.24, 0.46, 0.12, 3), S.light, mat(-0.02, 0.56, 0));
      barrel(tm, 0.6, 0.055, 0.58, C.ink, { x: 0.18 });
    } else if (type === "car") {
      b.add(roundedBox(0.9, 0.3, 0.52, 0.13, 3), S.light, mat(0, 0.33, 0));
      b.add(roundedBox(0.3, 0.16, 0.44, 0.07, 2), 0xbfe6ff, mat(0.2, 0.52, 0));
      tm.cyl(0.12, 0.14, 0.12, 0, 0.56, 0, S.main, { seg: 10 });
      barrel(tm, 0.36, 0.035, 0.58, C.ink, { x: 0.05 });
      const wm = new Model();
      for (const [x, z] of [[-0.28, -0.29], [0.28, -0.29], [-0.28, 0.29], [0.28, 0.29]]) wm.cyl(0.14, 0.14, 0.1, x, 0.14, z, C.tread, { rx: Math.PI / 2, seg: 10 });
      wheels = mesh(wm);
      hull.add(wheels);
    } else if (type === "jet") {
      b.cyl(0.13, 0.16, 1.1, 0, 0, 0, S.light, { rz: -Math.PI / 2, seg: 12 });
      b.sphere(0.16, 0.55, 0, 0, S.light, { seg: 10, rings: 8, sx: 1.6 });
      b.add(roundedBox(0.42, 0.06, 1.3, 0.03, 2), S.main, mat(-0.02, -0.02, 0));
      b.add(roundedBox(0.22, 0.05, 0.56, 0.02, 2), S.main, mat(-0.5, 0.02, 0));
      b.add(roundedBox(0.24, 0.3, 0.05, 0.02, 2), S.main, mat(-0.48, 0.16, 0, 0, 0, 0.3));
      b.sphere(0.12, 0.25, 0.1, 0, 0xbfe8ff, { seg: 10, rings: 6, sx: 1.8 });
      b.sphere(0.06, -0.58, 0, 0, 0xffc060, { seg: 8, rings: 6 });
    } else {
      // gun_truck and anything newer: a truck with a cab and a turret ring carrying its module
      b.add(roundedBox(1.05, 0.3, 0.58, 0.12, 3), S.main, mat(0, 0.34, 0));
      b.add(roundedBox(0.3, 0.28, 0.52, 0.1, 3), S.light, mat(0.36, 0.6, 0));
      for (const x of [-0.32, 0, 0.32]) for (const z of [-0.31, 0.31]) b.cyl(0.13, 0.13, 0.1, x, 0.13, z, C.tread, { rx: Math.PI / 2, seg: 10 });
      tm.cyl(0.18, 0.2, 0.12, -0.15, 0.56, 0, S.light, { seg: 12 });
      if (module === "aa_gun") { barrel(tm, 0.5, 0.035, 0.62, C.ink, { elev: 0.7, z: 0.07, x: -0.15 }); barrel(tm, 0.5, 0.035, 0.62, C.ink, { elev: 0.7, z: -0.07, x: -0.15 }); }
      else if (module === "missile") tm.add(roundedBox(0.5, 0.2, 0.36, 0.06, 2), C.cream, mat(-0.05, 0.72, 0, 0, 0, 0.3));
      else barrel(tm, 0.55, 0.05, 0.62, C.ink, { x: -0.05 });
    }
    hull.add(mesh(b));
    if (tm.parts.length) { turret.add(mesh(tm)); hull.add(turret); }
    if (type === "tank" || type === "gun_truck") turret.add(driver(side, type === "tank" ? -0.1 : -0.2, type === "tank" ? 0.47 : 0.45));
    return { root, hull, turret: tm.parts.length ? turret : null };
  },

  mine() {
    mats();
    const g = new THREE.Group();
    const m = new Model();
    m.cyl(0.26, 0.3, 0.08, 0, 0.04, 0, 0x8b8597, { seg: 16 });
    g.add(mesh(m));
    const btn = new THREE.Mesh(new THREE.SphereGeometry(0.09, 10, 6), new THREE.MeshStandardMaterial({ color: 0xff6a5a, emissive: 0xff3020, emissiveIntensity: 0 }));
    btn.position.y = 0.1;
    g.add(btn);
    g.userData.update = (t) => { btn.material.emissiveIntensity = (t % 45) < 8 ? 1.4 : 0.1; };
    return g;
  },

  shot(kind, side) {
    mats();
    const key = kind + side;
    if (!SHOT_MATS[key]) SHOT_MATS[key] = new THREE.MeshBasicMaterial({ color: { tank_shell: 0xffb347, car_shell: 0xffe27a, at_shell: 0xff6a4a, mg_bullet: 0xfff1a0, rocket: 0xffffff, aa_flak: 0x8ad8ff, missile: 0xffffff }[kind] ?? 0xd6c8ff });
    const mtl = SHOT_MATS[key];
    let geo;
    if (kind === "rocket" || kind === "missile") {
      const m = new Model();
      m.cyl(0.05, 0.05, 0.36, 0, 0, 0, 0xffffff, { rz: -Math.PI / 2, seg: 8 });
      m.cone(0.06, 0.12, 0.24, 0, 0, side === "attack" ? C.atk : C.def, { rz: -Math.PI / 2, seg: 8 });
      return new THREE.Mesh(m.geometry(), new THREE.MeshBasicMaterial({ vertexColors: true }));
    }
    if (kind === "mg_bullet") geo = new THREE.CapsuleGeometry(0.03, 0.22, 2, 6);
    else if (kind === "aa_flak" || kind === "car_shell") geo = new THREE.SphereGeometry(kind === "aa_flak" ? 0.09 : 0.07, 8, 6);
    else geo = new THREE.CapsuleGeometry(kind === "at_shell" ? 0.09 : 0.075, 0.2, 3, 8);
    if (geo.type === "CapsuleGeometry") geo.rotateZ(-Math.PI / 2);
    return new THREE.Mesh(geo, mtl);
  },

  drawFx(e, age, k, P, t, ctx) {
    fx.drawDefault(P, PAL, e, age, k, ctx, (s) => (s === "attack" ? C.atk : C.def));
  },
  drawPersist(e, age, P) {
    if (e.type === "rubble") fx.rubble(P, PAL, e);
    else if (e.type === "crater") fx.crater(P, { ...PAL, crater: 0x8a7a62, craterRim: 0xb59a78 }, e);
  },
  drawShot(s, P, t) {
    if (s.tr.kind === "rocket" || s.tr.kind === "missile") fx.shotTrail(P, PAL, s, t, { n: 7, size: 0.08, grow: 0.16, alpha: 0.85 });
  },
  drawUnit(u, P, t, ctx) {
    if (u.type !== "jet") return; // the sun casts the jet's shadow here
    fx.contrail(P, PAL, ctx.D, u, t, { n: 7, alpha: 0.6 });
  },
  drawPing(p, k, side, P) {
    fx.ping(P, PAL, p, k, side === "attack" ? C.atk : C.def);
  },
};
