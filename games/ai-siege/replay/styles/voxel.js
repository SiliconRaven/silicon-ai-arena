// (e) 体素积木: everything built from little cubes on a floating block island. Hard light, cube smoke and debris.
import * as THREE from "three";
import { canvasTexture, groundText, rnd, noise2, Particles, UI_FONT } from "../kit.js";
import * as fx from "../fxlib.js";

const V = 1 / 6; // voxel size in cells
const C = {
  grass: [0x7cc45a, 0x75be54], sand: [0xead48e, 0xe3cc86], blue: [0x90bfee, 0x88b8e8], dirt: 0x8a5a3a,
  stone: [0x8d8f98, 0x7b7d86, 0xa0a2aa, 0x6e7079], moss: 0x6aa050, white: 0xf4efe4, dark: 0x3c3a40, metal: 0x6a6e78,
  glass: 0x9fe2ff, gold: 0xffc83a, wood: 0x8a5a36, leaf: [0x4f9e3e, 0x5cb048, 0x468c38],
};
const SIDE = {
  defense: { main: 0xe0483a, dark: 0xa8322a, light: 0xf2a090 },
  attack: { main: 0x3a78e0, dark: 0x2a56a8, light: 0x9cc4f4 },
};
const PAL = {
  fire: [0xfff6c0, 0xffd040, 0xff8020, 0xc83a18],
  smoke: [0x4a4a50, 0x8a8a92, 0xc8c8d0],
  smokeAlpha: 0.9, smokeSize: 0.42, fireSize: 0.36, smokeN: 9,
  debris: [0xe0483a, 0x3a78e0, 0x8d8f98, 0x3c3a40],
  rubble: [0x8d8f98, 0x7b7d86, 0xa0a2aa, 0xf4efe4],
  flash: 0xffe080, flashSize: 1.4, flashAlpha: 0.6,
  ring: 0xffffff, ringAlpha: 0.7, spark: 0xfff0a0,
  flak: [0x3c3a40, 0x8a8a92], flakFlash: 0x60d0ff,
  mineFire: [0xffffff, 0xffb040, 0xd04020], mineSmoke: [0x7a5a3a, 0xb09070],
  scorch: 0x2a2420, wreck: 0x34323a, wreck2: 0x46444c,
  trail: [0xffffff, 0xd0d0d8], contrail: 0xffffff, dust: 0xe8dcc0, debrisSize: 0.14,
};

// A sparse voxel grid that only emits faces with no neighbour; each voxel's colour is jittered a little.
class Vox {
  constructor(v = V) { this.v = v; this.m = new Map(); }
  set(x, y, z, c) { this.m.set(`${x},${y},${z}`, c); return this; }
  fill(x0, y0, z0, x1, y1, z1, c) {
    for (let x = x0; x <= x1; x++) for (let y = y0; y <= y1; y++) for (let z = z0; z <= z1; z++) this.set(x, y, z, typeof c === "function" ? c(x, y, z) : c);
    return this;
  }
  geometry(ox = 0, oy = 0, oz = 0) {
    const P = [], N = [], Cc = [], v = this.v, col = new THREE.Color();
    const F = [
      [[1, 0, 0], [[1, 0, 0], [1, 1, 0], [1, 1, 1], [1, 0, 1]]],
      [[-1, 0, 0], [[0, 0, 1], [0, 1, 1], [0, 1, 0], [0, 0, 0]]],
      [[0, 1, 0], [[0, 1, 1], [1, 1, 1], [1, 1, 0], [0, 1, 0]]],
      [[0, -1, 0], [[0, 0, 0], [1, 0, 0], [1, 0, 1], [0, 0, 1]]],
      [[0, 0, 1], [[1, 0, 1], [1, 1, 1], [0, 1, 1], [0, 0, 1]]],
      [[0, 0, -1], [[0, 0, 0], [0, 1, 0], [1, 1, 0], [1, 0, 0]]],
    ];
    for (const [key, c] of this.m) {
      const [x, y, z] = key.split(",").map(Number);
      const j = 0.92 + rnd(x + 99, y + 7, z + 13) * 0.14;
      col.set(c).multiplyScalar(j);
      for (const [n, q] of F) {
        if (this.m.has(`${x + n[0]},${y + n[1]},${z + n[2]}`)) continue;
        const pts = q.map(([a, b, d]) => [(x + a) * v + ox, (y + b) * v + oy, (z + d) * v + oz]);
        for (const i of [0, 1, 2, 0, 2, 3]) { P.push(...pts[i]); N.push(...n); Cc.push(col.r, col.g, col.b); }
      }
    }
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(P, 3));
    g.setAttribute("normal", new THREE.Float32BufferAttribute(N, 3));
    g.setAttribute("color", new THREE.Float32BufferAttribute(Cc, 3));
    g.computeBoundingSphere();
    return g;
  }
}

let MAT;
function mats() { if (!MAT) MAT = new THREE.MeshLambertMaterial({ vertexColors: true }); }
function vmesh(vox, ox = 0, oy = 0, oz = 0) {
  const m = new THREE.Mesh(vox.geometry(ox, oy, oz), MAT);
  m.castShadow = m.receiveShadow = true;
  return m;
}

export default {
  id: "voxel",
  name: "体素积木",
  blurb: "小方块 · 硬光 · 方块烟尘",
  toneMapping: THREE.NoToneMapping,
  exposure: 1,
  bar: { bgColor: 0x2a2830, bgOpacity: 1, good: 0x5ad04a, mid: 0xffc83a, bad: 0xe0483a },
  mountain: {
    // Half-cell blocks like the low rocks, with grass on the steps and snow on top.
    build(land) {
      const { x0, z0, nx, nz, step, at, filled } = land.lattice, v = new Vox(step);
      for (let j = 0; j < nz; j++) for (let i = 0; i < nx; i++) {
        if (!filled(i, j)) continue;
        const h = Math.max(1, Math.round((at(i, j) + at(i + 1, j) + at(i, j + 1) + at(i + 1, j + 1)) / 4 / step));
        for (let k = 0; k < h; k++) {
          const top = k >= h - 1 - (rnd(i, j, 3) > 0.6), snow = k * step > 5.2 + noise2(i / 3, j / 3, 4) * 1.4;
          v.set(x0 / step + i, k, z0 / step + j, snow ? C.white : top && k < 5 ? C.moss : C.stone[(i * 3 + j + k * 5) % 4]);
        }
      }
      return vmesh(v);
    },
  },
  labelColor: "#ffffff", labelStroke: "rgba(40,40,50,0.85)",

  env(scene, D) {
    mats();
    const W = D.map.w, H = D.map.h, m = D.map;
    scene.background = canvasTexture(4, 256, (g) => {
      const gr = g.createLinearGradient(0, 0, 0, 256);
      gr.addColorStop(0, "#8ec8f2");
      gr.addColorStop(1, "#e4f4ff");
      g.fillStyle = gr;
      g.fillRect(0, 0, 4, 256);
    });
    scene.add(new THREE.HemisphereLight(0xffffff, 0x8a9a7a, 1.4));
    const sun = new THREE.DirectionalLight(0xfff4e0, 2.4);
    sun.position.set(W / 2 - 26, 44, H / 2 + 18);
    sun.target.position.set(W / 2, 0, H / 2);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -46, right: 46, top: 38, bottom: -38, near: 1, far: 150 });
    sun.shadow.bias = -0.0006;
    sun.shadow.normalBias = 0.02;
    sun.shadow.radius = 1;
    scene.add(sun, sun.target);

    // Ground tiles: one thin block per cell, coloured by zone with a checker and noise.
    const R = 1; // border ring of extra tiles
    const tiles = new THREE.InstancedMesh(new THREE.BoxGeometry(1, 0.4, 1), new THREE.MeshLambertMaterial({ color: 0xffffff }), (W + 2 * R) * (H + 2 * R));
    const mm = new THREE.Matrix4(), col = new THREE.Color();
    let n = 0;
    const z = m.build_zone;
    for (let y = -R; y < H + R; y++) for (let x = -R; x < W + R; x++) {
      const inside = x >= 0 && y >= 0 && x < W && y < H;
      let pal = C.grass;
      if (inside && x < m.attack_w) pal = C.blue;
      else if (inside && x >= z[0] && x < z[2] && y >= z[1] && y < z[3]) pal = C.sand;
      col.set(pal[(x + y) & 1]).multiplyScalar(0.92 + noise2(x / 4, y / 4, 5) * 0.16 - (inside ? 0 : 0.12));
      mm.makeTranslation(x + 0.5, inside ? -0.2 : -0.32, y + 0.5);
      tiles.setMatrixAt(n, mm);
      tiles.setColorAt(n, col);
      n++;
    }
    tiles.receiveShadow = true;
    scene.add(tiles);
    // Earth below, with block strata painted on the sides.
    const side = (w) => canvasTexture(w * 8, 24, (g) => {
      for (let x = 0; x < w; x++) for (let r = 0; r < 3; r++) {
        const k = 0.85 + rnd(x, r, 3) * 0.25;
        const base = r === 0 ? [138, 90, 58] : r === 1 ? [118, 80, 54] : [110, 108, 116];
        g.fillStyle = `rgb(${base.map((c) => Math.round(c * k)).join(",")})`;
        g.fillRect(x * 8, r * 8, 8, 8);
      }
    }, { nearest: true });
    const earthMat = [side(H + 2 * R), side(H + 2 * R), new THREE.MeshLambertMaterial({ color: C.dirt }), new THREE.MeshLambertMaterial({ color: 0x5a4a40 }), side(W + 2 * R), side(W + 2 * R)]
      .map((t) => (t.isTexture ? new THREE.MeshLambertMaterial({ map: t }) : t));
    const earth = new THREE.Mesh(new THREE.BoxGeometry(W + 2 * R, 3, H + 2 * R), earthMat);
    earth.position.set(W / 2, -0.52 - 1.5, H / 2);
    scene.add(earth);

    // Rocks: half-cell stone blocks stacked into stepped outcrops.
    const rv = new Vox(0.5);
    D.lowRocks.forEach((r, ri) => {
      for (let x = r[0] * 2; x < r[2] * 2; x++) for (let y = r[1] * 2; y < r[3] * 2; y++) {
        const ex = Math.min(x - r[0] * 2, r[2] * 2 - 1 - x), ey = Math.min(y - r[1] * 2, r[3] * 2 - 1 - y);
        const edge = Math.min(ex, ey);
        const h = 1 + Math.min(4, edge) + Math.floor(noise2(x / 2.5, y / 2.5, ri) * 2);
        for (let k = 0; k < h; k++) rv.set(x, k, y, k === h - 1 && rnd(x, y, 9) > 0.7 ? C.moss : C.stone[(x * 3 + y + k) % 4]);
      }
    });
    scene.add(vmesh(rv));
    // Voxel trees on the border ring.
    const tv = new Vox(V);
    for (let i = 0; i < 60; i++) {
      const e = i % 4, f = rnd(i, 21);
      const cx = e < 2 ? f * W : e === 2 ? -0.5 : W + 0.5, cz = e === 0 ? -0.5 : e === 1 ? H + 0.5 : f * H;
      if (rnd(i, 22) < 0.5 || !D.fits(cx, cz, 0.8)) continue;
      const bx = Math.round(cx / V), bz = Math.round(cz / V), by = Math.round(-0.12 / V);
      const th = 3 + Math.floor(rnd(i, 23) * 2);
      tv.fill(bx, by, bz, bx, by + th, bz, C.wood);
      tv.fill(bx - 2, by + th, bz - 2, bx + 2, by + th + 2, bz + 2, (x, y, zz) => C.leaf[(x + y + zz) % 3]);
      tv.fill(bx - 1, by + th + 3, bz - 1, bx + 1, by + th + 3, bz + 1, C.leaf[1]);
    }
    scene.add(vmesh(tv));
    const ls = Math.min(1, W / 64);
    const font = `900 64px ${UI_FONT}`;
    scene.add(groundText("进攻出发区", m.attack_w / 2, H / 2, 1.4 * ls, "#ffffff", { rot: Math.PI / 2, stroke: "rgba(40,70,120,0.7)", font }));
    scene.add(groundText("防守建造区", D.settle((z[0] + z[2]) / 2, z[3] - 1.2 * ls, 4, 0.8, 24), z[3] - 1.2 * ls, 1.3 * ls, "#ffffff", { stroke: "rgba(140,100,40,0.7)", font }));
    return {};
  },

  layers() {
    const cube = new THREE.BoxGeometry(1, 1, 1);
    const sq = (inner) => { const g = new THREE.RingGeometry(inner, 1, 4, 1); g.rotateZ(Math.PI / 4); return g; };
    return {
      fire: new Particles(cube, new THREE.MeshBasicMaterial({ color: 0xffffff }), 400, { alpha: true }),
      smoke: new Particles(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshLambertMaterial({ color: 0xffffff, depthWrite: false }), 900, { alpha: true }),
      debris: new Particles(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshLambertMaterial({ color: 0xffffff }), 600, { castShadow: true, receiveShadow: true }),
      flash: new Particles(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false }), 300, { alpha: true, renderOrder: 5 }),
      ring: new Particles(sq(0.86), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 4 }),
      decal: new Particles(new THREE.PlaneGeometry(1.4, 1.4), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -2 }), 200, { alpha: true, renderOrder: 1 }),
    };
  },

  wall() {
    mats();
    const w = new Vox(V);
    w.fill(-3, 0, -3, 2, 3, 2, (x, y, z) => (y & 1 ? 0xdcd4c4 : 0xeee8dc));
    w.fill(-3, 4, -3, 2, 4, 2, SIDE.defense.main);
    return [{ geometry: w.geometry(), material: MAT }];
  },

  building(type, side, size) {
    mats();
    const S = SIDE[side] || SIDE.defense;
    const root = new THREE.Group(), turret = new THREE.Group();
    const base = new Vox(V), top = new Vox(V);
    let update = null;
    const hb = Math.round((size * 0.5) / V); // half footprint in voxels
    if (type === "core") {
      base.fill(-hb + 1, 0, -hb + 1, hb - 2, 1, hb - 2, (x, y, z) => C.stone[(x + z) & 3]);
      base.fill(-6, 2, -6, 5, 7, 5, (x, y, z) => ((y & 1) ^ (x + z) & 1 ? C.white : 0xe6dfd2));
      base.fill(-2, 2, 6, 1, 5, 6, S.dark);
      for (const [x, z] of [[-7, -7], [4, -7], [-7, 4], [4, 4]]) {
        base.fill(x, 2, z, x + 2, 10, z + 2, C.white);
        base.fill(x, 11, z, x + 2, 11, z + 2, S.main);
        base.set(x + 1, 12, z + 1, S.main);
      }
      for (let i = -6; i <= 5; i += 2) { base.set(i, 8, -6, C.white); base.set(i, 8, 5, C.white); base.set(-6, 8, i, C.white); base.set(5, 8, i, C.white); }
      const gem = new Vox(V);
      gem.fill(-1, -2, -1, 0, 1, 0, C.gold);
      gem.fill(-2, -1, -1, 1, 0, 0, C.gold);
      gem.fill(-1, -1, -2, 0, 0, 1, C.gold);
      const g = vmesh(gem);
      g.position.y = 2.4;
      root.add(g);
      update = (t) => { g.rotation.y = Math.floor(t / 6) * (Math.PI / 8); g.position.y = 2.4 + (Math.floor(t / 20) % 2) * V; };
    } else if (type === "at_gun") {
      base.fill(-hb + 1, 0, -hb + 1, hb - 2, 1, hb - 2, (x, y, z) => (Math.max(Math.abs(x + 0.5), Math.abs(z + 0.5)) > hb - 2 ? S.main : C.stone[(x + z + y) & 3]));
      top.fill(-2, 2, -2, 1, 3, 1, C.white);
      top.fill(-2, 4, -2, 1, 4, 1, S.main);
      top.fill(2, 3, -1, 7, 3, 0, C.dark);
      top.fill(8, 3, -1, 8, 3, 0, C.metal);
    } else if (type === "mg_tower") {
      base.fill(-2, 0, -2, 1, 6, 1, (x, y, z) => (y % 3 === 2 ? S.main : C.white));
      base.fill(-3, 7, -3, 2, 7, 2, S.dark);
      top.fill(-1, 8, -1, 0, 9, 0, S.main);
      top.fill(1, 9, 0, 3, 9, 0, C.dark);
      top.fill(1, 8, -1, 3, 8, -1, C.dark);
    } else if (type === "aa_gun") {
      base.fill(-hb + 1, 0, -hb + 1, hb - 2, 1, hb - 2, (x, y, z) => (Math.max(Math.abs(x + 0.5), Math.abs(z + 0.5)) > hb - 2 ? S.main : C.stone[(x + z + y) & 3]));
      top.fill(-2, 2, -2, 1, 4, 1, C.white);
      for (const zz of [-2, 1]) for (let i = 0; i < 5; i++) top.set(1 + i, 4 + i, zz, C.dark);
      top.set(-1, 5, -1, C.glass);
    } else if (type === "missile") {
      base.fill(-hb + 1, 0, -hb + 1, hb - 2, 1, hb - 2, (x, y, z) => (Math.max(Math.abs(x + 0.5), Math.abs(z + 0.5)) > hb - 2 ? S.main : C.stone[(x + z + y) & 3]));
      top.fill(-3, 2, -2, 2, 5, 1, C.white);
      for (const [y, zz] of [[3, -2], [3, 1], [5, -2], [5, 1]]) top.set(3, y, zz, 0xff8a3a);
    } else {
      base.fill(-hb + 1, 0, -hb + 1, hb - 2, 4, hb - 2, S.light);
      top.fill(0, 5, 0, 4, 5, 0, C.dark);
    }
    root.add(vmesh(base));
    if (top.m.size) { turret.add(vmesh(top)); root.add(turret); }
    return { root, turret: top.m.size ? turret : null, update };
  },

  unit(type, side, s, ctx, module) {
    mats();
    const S = SIDE[side] || SIDE.attack;
    const root = new THREE.Group(), hull = new THREE.Group(), turret = new THREE.Group();
    root.add(hull);
    const b = new Vox(V), tm = new Vox(V);
    if (type === "tank") {
      b.fill(-3, 1, -2, 2, 2, 1, (x, y, z) => (y === 2 && (x + z) & 1 ? S.main : S.dark));
      b.fill(3, 1, -2, 3, 1, 1, S.dark);
      for (const zz of [-3, 2]) b.fill(-3, 0, zz, 3, 1, zz, (x) => (x & 1 ? C.dark : 0x2a282e));
      tm.fill(-2, 3, -1, 0, 3, 1, S.light);
      tm.set(-1, 4, 0, S.light);
      tm.fill(1, 3, 0, 4, 3, 0, C.dark);
    } else if (type === "car") {
      b.fill(-2, 1, -1, 2, 1, 1, S.light);
      b.fill(1, 2, -1, 1, 2, 1, C.glass);
      for (const [x, zz] of [[-2, -2], [2, -2], [-2, 2], [2, 2]]) b.set(x, 0, zz, C.dark);
      tm.set(-1, 2, 0, S.main);
      tm.fill(0, 2, 0, 1, 2, 0, C.dark);
    } else if (type === "jet") {
      b.fill(-3, 0, 0, 3, 0, 0, S.light);
      b.set(4, 0, 0, S.light);
      b.fill(-1, 0, -4, 0, 0, 3, S.main);
      b.fill(-3, 0, -1, -3, 0, 1, S.main);
      b.set(-3, 1, 0, S.main);
      b.set(1, 1, 0, C.glass);
      b.set(-4, 0, 0, 0xffa030);
    } else {
      b.fill(-3, 1, -2, 2, 1, 1, S.main);
      b.fill(2, 2, -2, 3, 3, 1, S.light);
      for (const x of [-3, 0, 3]) for (const zz of [-3, 2]) b.set(x, 0, zz, C.dark);
      tm.fill(-2, 2, -1, -1, 2, 0, S.light);
      if (module === "aa_gun") for (const zz of [-1, 0]) for (let i = 0; i < 3; i++) tm.set(i, 3 + i, zz, C.dark);
      else tm.fill(0, 2, -1, 2, 2, -1, C.dark);
    }
    hull.add(vmesh(b, 0, type === "jet" ? -V / 2 : 0, 0));
    if (tm.m.size) { turret.add(vmesh(tm)); hull.add(turret); }
    return { root, hull, turret: tm.m.size ? turret : null };
  },

  mine() {
    mats();
    const v = new Vox(V / 2);
    v.fill(-2, 0, -2, 1, 0, 1, C.dark);
    v.set(-1, 1, -1, 0xff4030);
    const g = new THREE.Group();
    g.add(vmesh(v));
    return g;
  },

  shot(kind, side) {
    const c = { tank_shell: 0xffb030, car_shell: 0xffe070, at_shell: 0xff5a30, mg_bullet: 0xfff4b0, rocket: 0xffffff, aa_flak: 0x60d0ff, missile: 0xffffff }[kind] ?? 0xd6c8ff;
    const s = kind === "mg_bullet" ? [0.24, 0.06] : kind === "at_shell" || kind === "tank_shell" ? [0.3, 0.12] : [0.22, 0.1];
    const geo = new THREE.BoxGeometry(s[0], s[1], s[1]);
    return new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ color: c }));
  },

  drawFx(e, age, k, P, t, ctx) {
    fx.drawDefault(P, PAL, e, age, k, ctx, (s) => (s === "attack" ? SIDE.attack.main : SIDE.defense.main));
  },
  drawPersist(e, age, P) {
    if (e.type === "rubble") fx.rubble(P, PAL, e);
    else fx.crater(P, { ...PAL, crater: 0x5a4030, craterRim: 0x8a5a3a }, e);
  },
  drawShot(s, P, t) {
    if (s.tr.kind === "rocket" || s.tr.kind === "missile") fx.shotTrail(P, PAL, s, t, { n: 7, step: 2, size: 0.1, grow: 0.12, alpha: 0.85 });
  },
  drawUnit(u, P, t, ctx) {
    if (u.type === "jet") fx.contrail(P, PAL, ctx.D, u, t, { n: 6, size: 0.1, grow: 0.08, alpha: 0.7 });
  },
  drawPing(p, k, side, P) {
    fx.ping(P, PAL, p, k, side === "attack" ? SIDE.attack.main : SIDE.defense.main);
  },
};
