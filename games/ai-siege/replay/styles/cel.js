// (c) 卡通描边: saturated cartoon with three-step toon shading, thick ink outlines and comic "轰!" bursts.
import * as THREE from "three";
import { Model, canvasTexture, groundText, rnd, noise2, Particles, roundedBox, mat, outlineGeometry, outlineMaterial, UI_FONT } from "../kit.js";
import * as fx from "../fxlib.js";

const INK = 0x1b1424;
const C = { white: 0xfffaf0, metal: 0x6f7591, dark: 0x3a3550, tread: 0x3b3646, yellow: 0xffd23f, glass: 0x9ff0ff, stone: 0xb7b0cc };
const SIDE = {
  defense: { main: 0xff4f4f, dark: 0xc22f3c, light: 0xffb3a8 },
  attack: { main: 0x3d8bff, dark: 0x2a5fd0, light: 0xa8d4ff },
};
const PAL = {
  fire: [0xffffff, 0xfff05a, 0xffa020, 0xff5030],
  smoke: [0xffffff, 0xe4e0f0, 0xb8b2cc],
  smokeAlpha: 1, smokeSize: 0.5, smokeN: 7, fireN: 6, fireSize: 0.4, smokeShrink: true,
  debris: [0xffd23f, 0xff4f4f, 0x3d8bff, 0xfffaf0],
  rubble: [0xb7b0cc, 0x9a92b4, 0xd4cee4],
  flash: 0xfff05a, flashSize: 1.2, flashAlpha: 0.7,
  ring: 0xffffff, ringAlpha: 0.9, spark: 0xfff05a,
  flak: [0x5a5470, 0x9a94b0], flakFlash: 0x7ae0ff,
  mineFire: [0xffffff, 0xffd060, 0xff6040], mineSmoke: [0xd8b080, 0xf0dcc0],
  scorch: 0x3a2e3a, scorchSize: 0.55, scorchAlpha: 0.45, wreck: 0x4a4458, wreck2: 0x5c5670,
  trail: [0xffffff, 0xf0ecff], contrail: 0xffffff, dust: 0xfff0d0,
};

let TOON, GRAD, OUT, OUT_THIN, ROCK;
function mats() {
  if (TOON) return;
  GRAD = new THREE.DataTexture(new Uint8Array([90, 90, 90, 255, 175, 175, 175, 255, 255, 255, 255, 255]), 3, 1, THREE.RGBAFormat);
  GRAD.minFilter = GRAD.magFilter = THREE.NearestFilter;
  GRAD.generateMipmaps = false;
  GRAD.needsUpdate = true;
  TOON = new THREE.MeshToonMaterial({ vertexColors: true, gradientMap: GRAD });
  ROCK = TOON;
  OUT = outlineMaterial(INK, 0.045);
  OUT_THIN = outlineMaterial(INK, 0.028);
}
// A toon mesh with its ink outline.
function inked(model, thin = false) {
  const g = new THREE.Group();
  const geo = model.geometry();
  const m = new THREE.Mesh(geo, TOON);
  m.castShadow = m.receiveShadow = true;
  const o = new THREE.Mesh(outlineGeometry(geo), thin ? OUT_THIN : OUT);
  g.add(m, o);
  return g;
}
function barrel(m, len, r, y, color, o = {}) {
  const e = o.elev || 0, z = o.z || 0, x0 = o.x || 0, dx = Math.cos(e), dy = Math.sin(e);
  m.cyl(r, r, len, x0 + (dx * len) / 2, y + (dy * len) / 2, z, color, { rz: -(Math.PI / 2 - e), seg: 10 });
  m.cyl(r * 1.6, r * 1.4, len * 0.18, x0 + dx * len * 0.94, y + dy * len * 0.94, z, color, { rz: -(Math.PI / 2 - e), seg: 10 });
}
function star(points = 10, inner = 0.55) {
  const s = new THREE.Shape();
  for (let i = 0; i <= points * 2; i++) {
    const a = (i / (points * 2)) * Math.PI * 2, r = i % 2 ? inner : 1;
    const x = Math.cos(a) * r, y = Math.sin(a) * r;
    if (i === 0) s.moveTo(x, y); else s.lineTo(x, y);
  }
  return new THREE.ShapeGeometry(s);
}
function wordTexture(text, fill) {
  return canvasTexture(256, 160, (g) => {
    g.font = `900 120px ${UI_FONT}`;
    g.textAlign = "center";
    g.textBaseline = "middle";
    g.lineJoin = "round";
    g.lineWidth = 22;
    g.strokeStyle = "#1b1424";
    g.strokeText(text, 128, 84);
    g.fillStyle = fill;
    g.fillText(text, 128, 84);
  });
}

export default {
  id: "cel",
  name: "卡通描边",
  blurb: "粗描边 · 三阶色 · 漫画爆字",
  toneMapping: THREE.NoToneMapping,
  exposure: 1,
  bar: { bgColor: INK, bgOpacity: 1, good: 0x59e05a, mid: 0xffd23f, bad: 0xff4f4f, coreY: 4.9 },
  mountain: {
    ramp: [0x6fc44a, 0x6a6390, 0x8a83b0, 0xb0aacb, 0xffffff], base: -2.4,
    material: () => TOON, outline: outlineMaterial(INK, 0.07),
  },
  labelColor: "#fffaf0", labelStroke: "rgba(27,20,36,0.95)",

  env(scene, D) {
    mats();
    const W = D.map.w, H = D.map.h, m = D.map;
    scene.background = canvasTexture(4, 256, (g) => {
      const gr = g.createLinearGradient(0, 0, 0, 256);
      gr.addColorStop(0, "#5ec8ff");
      gr.addColorStop(1, "#c8f0ff");
      g.fillStyle = gr;
      g.fillRect(0, 0, 4, 256);
    });
    scene.add(new THREE.AmbientLight(0xffffff, 1.1));
    const sun = new THREE.DirectionalLight(0xffffff, 2.2);
    sun.position.set(W / 2 - 20, 50, H / 2 + 22);
    sun.target.position.set(W / 2, 0, H / 2);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -44, right: 44, top: 36, bottom: -36, near: 1, far: 140 });
    sun.shadow.bias = -0.0008;
    sun.shadow.normalBias = 0.03;
    sun.shadow.radius = 1;
    scene.add(sun, sun.target);

    // Island slab with dirt sides and an ink rim.
    const slab = new Model();
    slab.add(roundedBox(W + 1.6, 2.0, H + 1.6, 0.4, 3), 0x9a6440, mat(W / 2, -1.25, H / 2));
    slab.add(roundedBox(W + 1.7, 0.3, H + 1.7, 0.15, 2), 0x6fc44a, mat(W / 2, -0.2, H / 2));
    scene.add(inked(slab));
    const sea = new THREE.Mesh(new THREE.CircleGeometry(120, 48), new THREE.MeshToonMaterial({ color: 0x5ec8ff, gradientMap: GRAD }));
    sea.rotation.x = -Math.PI / 2;
    sea.position.set(W / 2, -2.4, H / 2);
    scene.add(sea);

    const PX = 20;
    const tex = canvasTexture(W * PX, H * PX, (g) => {
      g.fillStyle = "#86d45a";
      g.fillRect(0, 0, W * PX, H * PX);
      // painted grass tufts: lighter blobs with a hard edge
      for (let i = 0; i < 160; i++) {
        const x = rnd(i, 1, 5) * W * PX, y = rnd(i, 2, 5) * H * PX, r = 10 + rnd(i, 3, 5) * 40;
        g.fillStyle = i % 3 ? "#9be36a" : "#74c24c";
        g.beginPath();
        g.ellipse(x, y, r, r * 0.6, 0, 0, Math.PI * 2);
        g.fill();
      }
      for (let i = 0; i < 400; i++) {
        const x = rnd(i, 4, 6) * W * PX, y = rnd(i, 5, 6) * H * PX;
        g.strokeStyle = "rgba(40,90,30,0.55)";
        g.lineWidth = 2;
        g.beginPath();
        g.moveTo(x - 3, y + 3); g.lineTo(x, y - 4); g.lineTo(x + 3, y + 3);
        g.stroke();
      }
      const ink = "#1b1424";
      g.lineJoin = "round";
      g.fillStyle = "#62b8ff";
      g.beginPath();
      g.roundRect(4, 4, m.attack_w * PX - 8, H * PX - 8, 16);
      g.fill();
      g.save();
      g.clip();
      g.fillStyle = "rgba(255,255,255,0.35)";
      for (let i = -H; i < W + H; i += 2) { g.beginPath(); g.moveTo(i * PX, 0); g.lineTo((i + 1) * PX, 0); g.lineTo((i + 1 - H) * PX, H * PX); g.lineTo((i - H) * PX, H * PX); g.fill(); }
      g.restore();
      g.strokeStyle = ink;
      g.lineWidth = 6;
      g.beginPath();
      g.roundRect(4, 4, m.attack_w * PX - 8, H * PX - 8, 16);
      g.stroke();
      const z = m.build_zone;
      g.fillStyle = "#ffd977";
      g.beginPath();
      g.roundRect(z[0] * PX + 4, z[1] * PX + 4, (z[2] - z[0]) * PX - 8, (z[3] - z[1]) * PX - 8, 20);
      g.fill();
      g.setLineDash([18, 12]);
      g.strokeStyle = ink;
      g.lineWidth = 6;
      g.stroke();
      g.setLineDash([]);
    });
    const ground = new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.MeshToonMaterial({ map: tex, gradientMap: GRAD }));
    ground.rotation.x = -Math.PI / 2;
    ground.position.set(W / 2, 0, H / 2);
    ground.receiveShadow = true;
    scene.add(ground);
    const ls = Math.min(1, W / 64);
    scene.add(groundText("进攻出发区", m.attack_w / 2, H / 2, 1.6 * ls, "#ffffff", { rot: Math.PI / 2, stroke: "#1b1424", font: `900 64px ${UI_FONT}` }));
    const z = m.build_zone;
    scene.add(groundText("防守建造区", D.settle((z[0] + z[2]) / 2, z[3] - 1.3 * ls, 4, 0.8, 24), z[3] - 1.3 * ls, 1.4 * ls, "#ffffff", { stroke: "#1b1424", font: `900 64px ${UI_FONT}` }));

    const rm = new Model();
    D.lowRocks.forEach((r, ri) => {
      const w = r[2] - r[0], h = r[3] - r[1];
      const n = Math.max(1, Math.round((w * h) / 3.5));
      for (let i = 0; i < n; i++) {
        const cx = r[0] + w / 2 + (rnd(ri, i, 1) - 0.5) * Math.max(0, w - 1.6), cz = r[1] + h / 2 + (rnd(ri, i, 2) - 0.5) * Math.max(0, h - 1.6);
        const s = Math.min(w, h, 3) * (0.36 + rnd(ri, i, 3) * 0.16);
        rm.add(new THREE.DodecahedronGeometry(s, 0), [0xb7b0cc, 0xa59dc0, 0xc8c2da][i % 3], mat(cx, s * 0.6, cz, rnd(ri, i, 4), rnd(ri, i, 5) * 3, 0, 1, 1.0, 1));
      }
      rm.add(roundedBox(w - 0.2, 0.5, h - 0.2, 0.22, 2), 0x9d95b8, mat(r[0] + w / 2, 0.25, r[1] + h / 2));
    });
    if (rm.parts.length) {
      const rg = new THREE.Group();
      const rgeo = rm.geometry();
      const rmesh = new THREE.Mesh(rgeo, new THREE.MeshToonMaterial({ vertexColors: true, gradientMap: GRAD }));
      rmesh.castShadow = rmesh.receiveShadow = true;
      rg.add(rmesh, new THREE.Mesh(outlineGeometry(rgeo), outlineMaterial(INK, 0.07)));
      scene.add(rg);
    }
    // round cartoon trees around the island edge
    const tm = new Model();
    for (let i = 0; i < 46; i++) {
      const edge = i % 4, f = rnd(i, 7);
      const x = edge === 0 ? f * W : edge === 1 ? f * W : edge === 2 ? -0.4 : W + 0.4;
      const zz = edge === 0 ? -0.4 : edge === 1 ? H + 0.4 : f * H;
      if (rnd(i, 8) < 0.45 || !D.fits(x, zz, 0.6)) continue;
      const s = 0.7 + rnd(i, 9) * 0.5;
      tm.cyl(0.1 * s, 0.13 * s, 0.6 * s, x, 0.3 * s, zz, 0x9a6440, { seg: 8 });
      tm.sphere(0.5 * s, x, 0.95 * s, zz, [0x4fbf4a, 0x66d05a][i % 2], { seg: 12, rings: 8 });
    }
    scene.add(inked(tm));
    return {};
  },

  layers() {
    mats();
    const ball = new THREE.IcosahedronGeometry(1, 2);
    const cube = roundedBox(1, 1, 1, 0.15, 2);
    const toonA = (c) => new THREE.MeshToonMaterial({ color: c, gradientMap: GRAD });
    const flat = (map, order) => new Particles(new THREE.PlaneGeometry(2, 1.25), new THREE.MeshBasicMaterial({ map, transparent: true, depthWrite: false }), 40, { alpha: true, billboard: true, renderOrder: order });
    const starGeo = star(11, 0.58);
    const starMat = (c) => new THREE.MeshBasicMaterial({ color: c, depthWrite: false, side: THREE.DoubleSide });
    return {
      starInk: new Particles(starGeo, starMat(INK), 60, { billboard: true, renderOrder: 7 }),
      starOut: new Particles(starGeo, starMat(0xff7a20), 60, { billboard: true, renderOrder: 8 }),
      starIn: new Particles(star(9, 0.62), starMat(0xfff04a), 60, { billboard: true, renderOrder: 9 }),
      fire: new Particles(ball, new THREE.MeshBasicMaterial({ color: 0xffffff }), 300, { outline: OUT_THIN }),
      smoke: new Particles(new THREE.IcosahedronGeometry(1, 2), toonA(0xffffff), 700, { outline: OUT_THIN }),
      debris: new Particles(cube, toonA(0xffffff), 500, { castShadow: true, outline: OUT_THIN, outlineGeometry: outlineGeometry(cube) }),
      flash: new Particles(new THREE.SphereGeometry(1, 12, 8), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false }), 300, { alpha: true, renderOrder: 5 }),
      ring: new Particles(new THREE.RingGeometry(0.72, 1, 40), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 4 }),
      ringInk: new Particles(new THREE.RingGeometry(0.66, 1.06, 40), new THREE.MeshBasicMaterial({ color: INK, depthWrite: false, side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 3 }),
      decal: new Particles(new THREE.CircleGeometry(1, 20), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -2 }), 200, { alpha: true, renderOrder: 1 }),
      wordBoom: flat(wordTexture("轰!", "#fff04a"), 12),
      wordBang: flat(wordTexture("砰!", "#ffffff"), 12),
      wordPop: flat(wordTexture("嘭!", "#ffb0a0"), 12),
    };
  },

  wall() {
    mats();
    const m = new Model();
    m.add(roundedBox(0.96, 0.7, 0.96, 0.12, 2), C.stone, mat(0, 0.35, 0));
    m.add(roundedBox(0.8, 0.16, 0.8, 0.07, 2), SIDE.defense.light, mat(0, 0.76, 0));
    const geo = m.geometry();
    return [{ geometry: geo, material: TOON }, { geometry: outlineGeometry(geo), material: OUT, castShadow: false, receiveShadow: false }];
  },

  building(type, side, size) {
    mats();
    const S = SIDE[side] || SIDE.defense;
    const root = new THREE.Group(), turret = new THREE.Group();
    const base = new Model(), top = new Model();
    let update = null;
    if (type === "core") {
      base.add(roundedBox(2.9, 0.5, 2.9, 0.2, 2), C.stone, mat(0, 0.25, 0));
      base.cyl(0.95, 1.1, 1.7, 0, 1.25, 0, C.white, { seg: 16 });
      base.cone(1.3, 1.3, 0, 2.75, 0, S.main, { seg: 16 });
      for (const [dx, dz] of [[-1.15, -1.15], [1.15, -1.15], [-1.15, 1.15], [1.15, 1.15]]) {
        base.cyl(0.3, 0.34, 1.3, dx, 1.0, dz, C.white, { seg: 12 });
        base.cone(0.42, 0.6, dx, 1.95, dz, S.main, { seg: 12 });
      }
      base.add(roundedBox(0.6, 0.8, 0.25, 0.12, 2), S.dark, mat(0, 0.85, 1.0));
      const gem = new Model();
      gem.add(new THREE.OctahedronGeometry(0.5, 0), C.yellow, mat(0, 0, 0, 0, 0, 0, 1, 1.4, 1));
      const g = inked(gem);
      g.position.y = 3.9;
      root.add(g);
      update = (t) => { g.rotation.y = t * 0.04; g.position.y = 3.95 + Math.sin(t * 0.06) * 0.1; };
    } else if (type === "at_gun") {
      base.add(roundedBox(1.7, 0.4, 1.7, 0.2, 2), S.dark, mat(0, 0.2, 0));
      base.cyl(0.62, 0.68, 0.14, 0, 0.47, 0, C.white, { seg: 16 });
      top.add(roundedBox(0.9, 0.5, 0.86, 0.2, 2), S.main, mat(0, 0.78, 0));
      barrel(top, 1.25, 0.12, 0.82, C.dark, { x: 0.3 });
      top.sphere(0.13, -0.15, 1.08, 0.18, C.yellow, { seg: 10, rings: 6 });
    } else if (type === "mg_tower") {
      base.cyl(0.3, 0.42, 1.15, 0, 0.58, 0, C.white, { seg: 12 });
      base.cyl(0.45, 0.45, 0.16, 0, 1.12, 0, S.main, { seg: 12 });
      top.sphere(0.32, 0, 1.36, 0, S.main, { seg: 12, rings: 8, sy: 0.8 });
      barrel(top, 0.55, 0.05, 1.38, C.dark, { z: 0.1, x: 0.15 });
      barrel(top, 0.55, 0.05, 1.38, C.dark, { z: -0.1, x: 0.15 });
      top.sphere(0.1, 0.18, 1.55, 0, C.glass, { seg: 8, rings: 6 });
    } else if (type === "aa_gun") {
      base.cyl(0.85, 0.9, 0.36, 0, 0.18, 0, S.dark, { seg: 18 });
      base.cyl(0.55, 0.55, 0.14, 0, 0.42, 0, C.white, { seg: 14 });
      top.add(roundedBox(0.7, 0.45, 0.8, 0.18, 2), S.main, mat(0, 0.68, 0));
      barrel(top, 1.0, 0.07, 0.75, C.dark, { elev: 0.8, z: 0.22, x: 0.05 });
      barrel(top, 1.0, 0.07, 0.75, C.dark, { elev: 0.8, z: -0.22, x: 0.05 });
      top.sphere(0.15, -0.25, 0.98, 0, C.glass, { seg: 10, rings: 6 });
    } else if (type === "missile") {
      base.add(roundedBox(1.7, 0.38, 1.7, 0.2, 2), S.dark, mat(0, 0.19, 0));
      top.add(roundedBox(1.0, 0.6, 0.9, 0.18, 2), S.main, mat(0, 0.75, 0, 0, 0, 0.35));
      for (const [dy, dz] of [[0.13, 0.22], [0.13, -0.22], [-0.13, 0.22], [-0.13, -0.22]]) top.sphere(0.11, 0.47, 0.92 + dy, dz, C.yellow, { seg: 8, rings: 6 });
    } else {
      base.add(roundedBox(size * 0.85, 0.8, size * 0.85, 0.2, 2), S.light, mat(0, 0.4, 0));
      barrel(top, 0.8, 0.09, 0.9, C.dark);
    }
    root.add(inked(base));
    if (top.parts.length) { turret.add(inked(top)); root.add(turret); }
    return { root, turret: top.parts.length ? turret : null, update };
  },

  unit(type, side, s, ctx, module) {
    mats();
    const S = SIDE[side] || SIDE.attack;
    const root = new THREE.Group(), hull = new THREE.Group(), turret = new THREE.Group();
    root.add(hull);
    const b = new Model(), tm = new Model();
    if (type === "tank") {
      b.add(roundedBox(1.05, 0.32, 0.66, 0.14, 2), S.main, mat(0, 0.3, 0));
      for (const z of [-0.38, 0.38]) b.add(roundedBox(1.12, 0.28, 0.2, 0.12, 2), C.tread, mat(0, 0.15, z));
      b.sphere(0.07, 0.52, 0.34, 0.2, C.yellow, { seg: 8, rings: 6 });
      b.sphere(0.07, 0.52, 0.34, -0.2, C.yellow, { seg: 8, rings: 6 });
      tm.sphere(0.3, -0.04, 0.55, 0, S.light, { seg: 14, rings: 10, sy: 0.7 });
      barrel(tm, 0.62, 0.07, 0.58, C.dark, { x: 0.15 });
    } else if (type === "car") {
      b.add(roundedBox(0.9, 0.3, 0.52, 0.14, 2), S.light, mat(0, 0.34, 0));
      b.add(roundedBox(0.34, 0.18, 0.44, 0.08, 2), C.glass, mat(0.16, 0.54, 0));
      for (const [x, z] of [[-0.28, -0.3], [0.28, -0.3], [-0.28, 0.3], [0.28, 0.3]]) b.cyl(0.15, 0.15, 0.12, x, 0.15, z, C.tread, { rx: Math.PI / 2, seg: 12 });
      tm.cyl(0.13, 0.15, 0.12, -0.12, 0.58, 0, S.main, { seg: 10 });
      barrel(tm, 0.36, 0.045, 0.6, C.dark, { x: -0.05 });
    } else if (type === "jet") {
      b.sphere(0.2, 0, 0, 0, S.light, { seg: 14, rings: 10, sx: 3.2, sy: 0.9 });
      b.add(roundedBox(0.44, 0.08, 1.36, 0.04, 2), S.main, mat(-0.05, -0.03, 0));
      b.add(roundedBox(0.22, 0.06, 0.6, 0.03, 2), S.main, mat(-0.55, 0.02, 0));
      b.add(roundedBox(0.26, 0.32, 0.07, 0.03, 2), S.main, mat(-0.52, 0.16, 0, 0, 0, 0.35));
      b.sphere(0.13, 0.2, 0.13, 0, C.glass, { seg: 10, rings: 8, sx: 1.8 });
      b.sphere(0.07, -0.65, 0, 0, C.yellow, { seg: 8, rings: 6 });
    } else {
      b.add(roundedBox(1.05, 0.32, 0.6, 0.14, 2), S.main, mat(0, 0.34, 0));
      b.add(roundedBox(0.32, 0.3, 0.54, 0.12, 2), S.light, mat(0.36, 0.62, 0));
      for (const x of [-0.32, 0, 0.32]) for (const z of [-0.32, 0.32]) b.cyl(0.14, 0.14, 0.12, x, 0.14, z, C.tread, { rx: Math.PI / 2, seg: 10 });
      tm.cyl(0.18, 0.2, 0.12, -0.15, 0.56, 0, S.light, { seg: 12 });
      if (module === "aa_gun") for (const z of [-0.08, 0.08]) barrel(tm, 0.5, 0.04, 0.62, C.dark, { elev: 0.75, z, x: -0.15 });
      else if (module === "missile") tm.add(roundedBox(0.5, 0.22, 0.38, 0.08, 2), C.white, mat(-0.1, 0.74, 0, 0, 0, 0.3));
      else barrel(tm, 0.55, 0.06, 0.62, C.dark, { x: -0.1 });
    }
    hull.add(inked(b, true));
    if (tm.parts.length) { turret.add(inked(tm, true)); hull.add(turret); }
    if (type === "tank" || type === "gun_truck") {
      const d = new THREE.Group();
      d.position.set(type === "tank" ? -0.12 : -0.2, 0.6, 0);
      d.rotation.y = Math.PI / 2;
      d.scale.setScalar(0.42);
      const ph = new Model();
      ph.sphere(0.32, 0, 0.75, 0, 0xffe3cf, { seg: 12, rings: 8 });
      ph.sphere(0.34, 0, 0.84, -0.03, S.dark, { seg: 12, rings: 8, sy: 0.7 });
      d.add(inked(ph, true));
      turret.add(d);
    }
    return { root, hull, turret: tm.parts.length ? turret : null };
  },

  mine() {
    mats();
    const g = new THREE.Group();
    const m = new Model();
    m.cyl(0.26, 0.3, 0.1, 0, 0.05, 0, C.dark, { seg: 14 });
    g.add(inked(m, true));
    const btn = new THREE.Mesh(new THREE.SphereGeometry(0.1, 10, 6), new THREE.MeshBasicMaterial({ color: 0xff4f4f }));
    btn.position.y = 0.12;
    g.add(btn);
    g.userData.update = (t) => btn.material.color.setHex((t % 40) < 8 ? 0xffee55 : 0xff4f4f);
    return g;
  },

  shot(kind, side) {
    mats();
    const col = { tank_shell: 0xffa020, car_shell: 0xfff05a, at_shell: 0xff5030, mg_bullet: 0xfff8c0, rocket: 0xffffff, aa_flak: 0x7ae0ff, missile: 0xffffff }[kind] ?? 0xd6c8ff;
    const m = new Model();
    if (kind === "rocket" || kind === "missile") {
      m.cyl(0.06, 0.06, 0.36, 0, 0, 0, C.white, { rz: -Math.PI / 2, seg: 8 });
      m.cone(0.07, 0.14, 0.25, 0, 0, side === "attack" ? SIDE.attack.main : SIDE.defense.main, { rz: -Math.PI / 2, seg: 8 });
    } else if (kind === "mg_bullet") m.sphere(0.05, 0, 0, 0, col, { seg: 6, rings: 4, sx: 3 });
    else m.sphere(kind === "at_shell" ? 0.12 : 0.09, 0, 0, 0, col, { seg: 8, rings: 6, sx: kind === "aa_flak" ? 1 : 1.8 });
    const g = new THREE.Group();
    const geo = m.geometry();
    g.add(new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ vertexColors: true })), new THREE.Mesh(outlineGeometry(geo), OUT_THIN));
    return g;
  },

  // Comic burst: ink-edged star, puffs, and a word for the big ones.
  drawFx(e, age, k, P, t, ctx) {
    const burst = (scale, word) => {
      const pop = k < 0.12 ? k / 0.12 : 1 - (k - 0.12) / 0.88;
      const s = scale * (0.6 + 0.6 * pop) * (k < 0.55 ? 1 : (1 - k) / 0.45);
      const y = (e.h || 0) + 0.6 * scale;
      const spin = (e.seed % 7) * 0.4 + age * 0.01;
      P.starInk.add(e.x, y, e.z, s * 1.12, null, 0, 0, spin);
      P.starOut.add(e.x, y, e.z, s, null, 0, 0, spin);
      P.starIn.add(e.x, y, e.z, s * 0.62, null, 0, 0, spin + 0.2);
      if (word && k < 0.7) {
        const ws = Math.min(2, scale * 0.9) * Math.min(1, age / 5) * (k < 0.5 ? 1 : (0.7 - k) / 0.2);
        word.add(e.x, y + scale * 1.1 + k * 0.6, e.z, ws, null, 0, 0, ((e.seed % 5) - 2) * 0.06);
      }
    };
    if (e.type === "bboom") { burst(1.1 + 0.3 * Math.min(2, e.size || 1), e.kind === "core" ? null : P.wordBoom); fx.explosion(P, PAL, e, age, k, { scale: 0.9, n: 1, rise: 1.6, ringR: 2 }); this.inkRing(e, k, P, 2.4); return; }
    if (e.type === "breach") { burst(3.2, P.wordBoom); fx.explosion(P, PAL, e, age, k, { scale: 2.4, n: 2, rise: 2.4, ringR: 4 }); this.inkRing(e, k, P, 5); return; }
    if (e.type === "uboom") { burst(0.9, P.wordBang); fx.explosion(P, PAL, e, age, k, { scale: 0.75, n: 0.8, rise: 1.3, air: e.h > 1 }); if (e.h < 1) this.inkRing(e, k, P, 1.8); return; }
    if (e.type === "mine") { burst(1.0, P.wordPop); fx.explosion(P, { ...PAL, smoke: PAL.mineSmoke }, e, age, k, { scale: 0.9, rise: 1.2 }); this.inkRing(e, k, P, 2.2); return; }
    if (e.type === "impact" && (e.kind === "tank_shell" || e.kind === "at_shell" || e.kind === "rocket" || e.kind === "missile")) {
      const s = 0.45 * (1 - k);
      P.starInk.add(e.x, e.h + 0.2, e.z, s * 1.15, null, 0, 0, e.seed);
      P.starOut.add(e.x, e.h + 0.2, e.z, s, null, 0, 0, e.seed);
      fx.impact(P, PAL, e, age, k);
      return;
    }
    if (e.type === "muzzle" && e.kind !== "mg_bullet") {
      const s = (e.kind === "at_shell" || e.kind === "tank_shell" ? 0.38 : 0.26) * (1 - k);
      P.starInk.add(e.x + e.dx * 0.25, e.h, e.z + e.dz * 0.25, s * 1.15, null, 0, 0, e.seed);
      P.starIn.add(e.x + e.dx * 0.25, e.h, e.z + e.dz * 0.25, s, null, 0, 0, e.seed);
      return;
    }
    fx.drawDefault(P, PAL, e, age, k, ctx, (s) => (s === "attack" ? SIDE.attack.main : SIDE.defense.main));
  },
  inkRing(e, k, P, R) {
    const r = 0.3 + R * (1 - Math.pow(1 - k, 3));
    P.ringInk.add(e.x, 0.05, e.z, r, null, -Math.PI / 2, 0, 0, r, 1, (1 - k) * 0.9);
    P.ring.add(e.x, 0.06, e.z, r, 0xffffff, -Math.PI / 2, 0, 0, r, 1, (1 - k));
  },
  drawPersist(e, age, P) {
    if (e.type === "rubble") fx.rubble(P, PAL, e);
    else fx.crater(P, { ...PAL, crater: 0x6a4a3a, craterRim: 0x9a6440 }, e);
  },
  drawShot(s, P, t) {
    if (s.tr.kind === "rocket" || s.tr.kind === "missile") fx.shotTrail(P, PAL, s, t, { n: 6, step: 2, size: 0.09, grow: 0.12, alpha: 1 });
  },
  drawUnit(u, P, t, ctx) {
    if (u.type === "jet") fx.contrail(P, PAL, ctx.D, u, t, { n: 5, size: 0.08, grow: 0.1, alpha: 1 });
  },
  drawPing(p, k, side, P) {
    const c = side === "attack" ? SIDE.attack.main : SIDE.defense.main;
    const r = 0.5 + 0.9 * (1 - Math.pow(1 - k, 2));
    P.ringInk.add(p.x, 0.06, p.z, r, null, -Math.PI / 2, 0, 0, r, 1, (1 - k));
    P.ring.add(p.x, 0.07, p.z, r, c, -Math.PI / 2, 0, 0, r, 1, (1 - k));
  },
};
