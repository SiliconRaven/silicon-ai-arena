// (b) 战术沙盘: a gritty military sand table under a warm lamp. Earth tones, sandbags, dust and black smoke.
import * as THREE from "three";
import { Model, canvasTexture, groundText, rnd, noise2, Particles, roundedBox, mat, blobTexture } from "../kit.js";
import * as fx from "../fxlib.js";
import { unitPosAt } from "../data.js";

const C = {
  sand: 0xb9a47a, sandDark: 0x9a8560, bag: 0xc2ad82, bagDark: 0xa08c64, wood: 0x6e5136, woodDark: 0x4b3624,
  concrete: 0x8f8a7c, concreteDark: 0x6f6a5e, steel: 0x3d3f3a, tread: 0x2e2c28, glass: 0x2a3238,
};
// Team colours, muted: defence oxide red, attack steel blue (hull) with a brighter marker.
const SIDE = {
  defense: { hull: 0x8a5442, dark: 0x6a3e30, mark: 0xd0563e, light: 0xb27a62 },
  attack: { hull: 0x55697c, dark: 0x3e4f60, mark: 0x5a9ad4, light: 0x7d93a6 },
};
const PAL = {
  fire: [0xfff0b0, 0xffb040, 0xe0601c, 0x8a2a10],
  smoke: [0x2c2826, 0x4a4440, 0x7a7068],
  smokeAlpha: 0.88, smokeSize: 0.6, smokeN: 11,
  debris: [0x3a3630, 0x5a5048, 0x7a6a50],
  rubble: [0x77705f, 0x8f8a7c, 0x5e584c, 0xa08c64],
  flash: 0xffc070, flashSize: 1.9, flashAlpha: 0.75,
  ring: 0xc8a878, ringAlpha: 0.6,
  spark: 0xffd27a,
  flak: [0x1e1c1c, 0x4a4645], flakFlash: 0xffb060,
  mineFire: [0xfff0b0, 0xff9a40, 0x7a3a18], mineSmoke: [0x5a4630, 0x8a7458],
  scorch: 0x1c1712, wreck: 0x24211e, wreck2: 0x302b26,
  trail: [0xd8d2c8, 0x8a847c],
  contrail: 0xe8e4dc, jetShadow: 0x000000, jetShadowAlpha: 0.22,
  dust: 0xc8b48c,
};

let MAT, ROCK, SHOTM;
function mats() {
  if (MAT) return;
  MAT = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.92, metalness: 0.05, flatShading: true });
  ROCK = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 1, flatShading: true });
  SHOTM = {};
}
function mesh(m, mt = MAT) {
  const o = new THREE.Mesh(m.geometry(), mt);
  o.castShadow = o.receiveShadow = true;
  return o;
}
function barrel(m, len, r, y, color, o = {}) {
  const e = o.elev || 0, z = o.z || 0, x0 = o.x || 0, dx = Math.cos(e), dy = Math.sin(e);
  m.cyl(r, r * 1.1, len, x0 + (dx * len) / 2, y + (dy * len) / 2, z, color, { rz: -(Math.PI / 2 - e), seg: 8 });
  if (o.brake !== false) m.box(len * 0.12, r * 2.6, r * 2.6, x0 + dx * len, y + dy * len, z, color, { rz: e });
}
// A ring or line of sandbags (flattened rounded boxes), two layers.
function sandbagRing(m, r, layers = 2, n = 14) {
  for (let l = 0; l < layers; l++) for (let i = 0; i < n; i++) {
    const a = ((i + l * 0.5) / n) * Math.PI * 2;
    m.add(roundedBox(0.36, 0.16, 0.22, 0.07, 2), l % 2 ? C.bag : C.bagDark, mat(Math.cos(a) * r, 0.08 + l * 0.15, Math.sin(a) * r, 0, -a + Math.PI / 2, 0));
  }
}
// Craggy rock: icosahedron with its corners pushed about.
function crag(r, seed) {
  const g = new THREE.IcosahedronGeometry(r, 1);
  const p = g.attributes.position;
  for (let i = 0; i < p.count; i++) {
    const x = p.getX(i), y = p.getY(i), z = p.getZ(i);
    const k = 0.75 + 0.5 * noise2(x * 2.1 + seed, z * 2.1 + y, seed);
    p.setXYZ(i, x * k, Math.max(-r * 0.3, y * k * 0.8), z * k);
  }
  g.computeVertexNormals();
  return g;
}

export default {
  id: "military",
  name: "战术沙盘",
  blurb: "沙土 · 沙袋 · 黑烟 · 暖灯",
  toneMapping: THREE.ACESFilmicToneMapping,
  exposure: 1.15,
  bar: { bgColor: 0x15140f, bgOpacity: 0.85, good: 0x9ac25a, mid: 0xe0b040, bad: 0xd0452e },
  mountain: { ramp: [0x8d7c5e, 0x5d554c, 0x80766a, 0xa79b8a, 0xece3d0], base: -1.5 },
  labelColor: "#efe6cc", labelStroke: "rgba(40,30,20,0.8)",

  env(scene, D) {
    mats();
    const W = D.map.w, H = D.map.h, m = D.map;
    scene.background = new THREE.Color(0x1d1813);
    scene.fog = new THREE.Fog(0x1d1813, 120, 300);
    scene.add(new THREE.HemisphereLight(0xb9c3cc, 0x5a4630, 0.9));
    const sun = new THREE.DirectionalLight(0xffd7a0, 3.2);
    sun.position.set(W / 2 - 34, 30, H / 2 - 10);
    sun.target.position.set(W / 2, 0, H / 2);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -46, right: 46, top: 40, bottom: -40, near: 1, far: 150 });
    sun.shadow.bias = -0.0006;
    sun.shadow.normalBias = 0.03;
    sun.shadow.radius = 2;
    scene.add(sun, sun.target);
    const fill = new THREE.DirectionalLight(0x8aa0c0, 0.5);
    fill.position.set(W / 2 + 30, 20, H / 2 + 30);
    scene.add(fill);

    // Sand table: dark wooden frame with a lip, sand inside.
    const frame = new Model();
    frame.box(W + 2.4, 1.6, H + 2.4, W / 2, -0.82, H / 2, C.woodDark);
    frame.box(W + 2.4, 0.5, 1.0, W / 2, 0.1, -0.7, C.wood);
    frame.box(W + 2.4, 0.5, 1.0, W / 2, 0.1, H + 0.7, C.wood);
    frame.box(1.0, 0.5, H + 0.4, -0.7, 0.1, H / 2, C.wood);
    frame.box(1.0, 0.5, H + 0.4, W + 0.7, 0.1, H / 2, C.wood);
    for (const [x, z] of [[-0.7, -0.7], [W + 0.7, -0.7], [-0.7, H + 0.7], [W + 0.7, H + 0.7]]) frame.box(1.1, 0.56, 1.1, x, 0.12, z, 0xa08040);
    scene.add(mesh(frame));
    const floor = new THREE.Mesh(new THREE.PlaneGeometry(400, 400), new THREE.MeshStandardMaterial({ color: 0x2a221a, roughness: 1 }));
    floor.rotation.x = -Math.PI / 2;
    floor.position.y = -1.5;
    floor.receiveShadow = true;
    scene.add(floor);

    const PX = 24;
    const tex = canvasTexture(W * PX, H * PX, (g) => {
      const img = g.createImageData(W * PX, H * PX);
      for (let y = 0; y < H * PX; y++) for (let x = 0; x < W * PX; x++) {
        const u = x / PX, v = y / PX;
        const n = noise2(u / 5, v / 5, 1) * 0.5 + noise2(u / 1.3, v / 1.3, 2) * 0.3 + noise2(u * 2.5, v * 2.5, 3) * 0.2;
        const ripple = Math.sin(u * 2.2 + noise2(u / 4, v / 4, 4) * 6) * 0.04;
        const k = 0.78 + n * 0.35 + ripple;
        const i = (y * W * PX + x) * 4;
        img.data[i] = 186 * k; img.data[i + 1] = 162 * k; img.data[i + 2] = 118 * k; img.data[i + 3] = 255;
      }
      g.putImageData(img, 0, 0);
      // map grid, like a planning table
      g.strokeStyle = "rgba(60,45,25,0.16)";
      g.lineWidth = 1;
      for (let x = 0; x <= W; x += 1) { g.beginPath(); g.moveTo(x * PX, 0); g.lineTo(x * PX, H * PX); g.stroke(); }
      for (let y = 0; y <= H; y += 1) { g.beginPath(); g.moveTo(0, y * PX); g.lineTo(W * PX, y * PX); g.stroke(); }
      g.strokeStyle = "rgba(60,45,25,0.3)";
      g.lineWidth = 2;
      for (let x = 0; x <= W; x += 8) { g.beginPath(); g.moveTo(x * PX, 0); g.lineTo(x * PX, H * PX); g.stroke(); }
      for (let y = 0; y <= H; y += 8) { g.beginPath(); g.moveTo(0, y * PX); g.lineTo(W * PX, y * PX); g.stroke(); }
      // tyre tracks across the open ground
      g.strokeStyle = "rgba(70,55,35,0.18)";
      g.lineWidth = 5;
      for (let i = 0; i < 6; i++) {
        const y0 = (4 + rnd(i, 3) * (H - 8)) * PX;
        for (const off of [-7, 7]) {
          g.beginPath();
          g.moveTo(m.attack_w * PX, y0 + off);
          g.bezierCurveTo(W * 0.3 * PX, y0 + off + (rnd(i, 4) - 0.5) * 200, W * 0.5 * PX, y0 + off + (rnd(i, 5) - 0.5) * 240, m.build_zone[0] * PX, H * PX * 0.5 + off + (rnd(i, 6) - 0.5) * 160);
          g.stroke();
        }
      }
      // attack staging: blue hatching; build zone: red dashed planning line
      g.save();
      g.beginPath();
      g.rect(0, 0, m.attack_w * PX, H * PX);
      g.clip();
      g.strokeStyle = "rgba(70,110,160,0.35)";
      g.lineWidth = 3;
      for (let i = -H; i < W + H; i += 1) { g.beginPath(); g.moveTo(i * PX, 0); g.lineTo((i - H) * PX, H * PX); g.stroke(); }
      g.restore();
      g.strokeStyle = "rgba(60,90,140,0.7)";
      g.lineWidth = 4;
      g.strokeRect(2, 2, m.attack_w * PX - 4, H * PX - 4);
      const z = m.build_zone;
      g.setLineDash([16, 10]);
      g.strokeStyle = "rgba(150,50,35,0.75)";
      g.lineWidth = 4;
      g.strokeRect(z[0] * PX, z[1] * PX, (z[2] - z[0]) * PX, (z[3] - z[1]) * PX);
      g.setLineDash([]);
    });
    const ground = new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.MeshStandardMaterial({ map: tex, roughness: 1 }));
    ground.rotation.x = -Math.PI / 2;
    ground.position.set(W / 2, 0, H / 2);
    ground.receiveShadow = true;
    scene.add(ground);
    const ls = Math.min(1, W / 64);
    scene.add(groundText("集结区", m.attack_w / 2, H / 2, 1.3 * ls, "rgba(40,60,90,0.85)", { rot: Math.PI / 2, font: `bold 64px "SimHei","Microsoft YaHei",sans-serif` }));
    const z = m.build_zone;
    scene.add(groundText("防区", D.settle((z[0] + z[2]) / 2, z[3] - 1.3 * ls, 4, 0.8, 24), z[3] - 1.3 * ls, 1.4 * ls, "rgba(120,40,30,0.8)", { font: `bold 64px "SimHei","Microsoft YaHei",sans-serif` }));

    // Rocks: craggy outcrops; scrub and stones scattered on the sand.
    const rm = new Model();
    D.lowRocks.forEach((r, ri) => {
      const w = r[2] - r[0], h = r[3] - r[1];
      const n = Math.max(2, Math.round(w * h * 0.9));
      for (let i = 0; i < n; i++) {
        const x = r[0] + 0.5 + rnd(ri, i, 1) * (w - 1), zz = r[1] + 0.5 + rnd(ri, i, 2) * (h - 1);
        const s = 0.6 + rnd(ri, i, 3) * 0.6;
        const col = [0x6f6458, 0x7d7264, 0x5e554b, 0x8a7e6c][i % 4];
        rm.add(crag(s, ri * 31 + i), col, mat(x, s * 0.55, zz, 0, rnd(ri, i, 5) * 6, 0, 1, 1.1 + rnd(ri, i, 6) * 0.6, 1));
      }
      rm.add(crag(Math.min(w, h) * 0.55, ri), 0x6a5f52, mat(r[0] + w / 2, 0.15, r[1] + h / 2, 0, 0, 0, w / Math.min(w, h), 0.5, h / Math.min(w, h)));
    });
    for (let i = 0; i < 70; i++) {
      const x = 1 + rnd(i, 11) * (W - 2), zz = 1 + rnd(i, 12) * (H - 2);
      if (m.rocks.some((r) => x > r[0] - 0.5 && x < r[2] + 0.5 && zz > r[1] - 0.5 && zz < r[3] + 0.5)) continue;
      if (i % 3 === 0) rm.add(crag(0.16 + rnd(i, 13) * 0.12, i), 0x7a6e60, mat(x, 0.05, zz));
      else rm.add(new THREE.IcosahedronGeometry(0.18 + rnd(i, 14) * 0.12, 0), [0x5e6a3a, 0x6b6a3c, 0x4f5a34][i % 3], mat(x, 0.08, zz, 0, 0, 0, 1, 0.6, 1));
    }
    const rocks = new THREE.Mesh(rm.geometry(), ROCK);
    rocks.castShadow = rocks.receiveShadow = true;
    scene.add(rocks);
    return {};
  },

  layers() {
    const ico = new THREE.IcosahedronGeometry(1, 1);
    const soft = blobTexture("rgba(255,255,255,1)", "rgba(255,255,255,0)");
    return {
      fire: new Particles(ico, new THREE.MeshBasicMaterial({ color: 0xffffff }), 400, { alpha: true }),
      smoke: new Particles(new THREE.IcosahedronGeometry(1, 1), new THREE.MeshLambertMaterial({ color: 0xffffff, depthWrite: false, flatShading: true }), 1100, { alpha: true }),
      debris: new Particles(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ color: 0xffffff, roughness: 1, flatShading: true }), 600, { castShadow: true, receiveShadow: true }),
      flash: new Particles(new THREE.PlaneGeometry(2, 2), new THREE.MeshBasicMaterial({ color: 0xffffff, map: soft, depthWrite: false, blending: THREE.AdditiveBlending }), 300, { alpha: true, billboard: true, renderOrder: 6 }),
      ring: new Particles(new THREE.RingGeometry(0.75, 1, 40), new THREE.MeshBasicMaterial({ color: 0xffffff, depthWrite: false, side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 4 }),
      decal: new Particles(new THREE.PlaneGeometry(2, 2), new THREE.MeshBasicMaterial({ color: 0xffffff, map: soft, depthWrite: false, polygonOffset: true, polygonOffsetFactor: -2 }), 300, { alpha: true, renderOrder: 1 }),
      dust: new Particles(new THREE.IcosahedronGeometry(1, 0), new THREE.MeshLambertMaterial({ color: 0xffffff, depthWrite: false, flatShading: true }), 500, { alpha: true }),
    };
  },

  wall() {
    mats();
    const m = new Model();
    for (let l = 0; l < 3; l++) for (let i = 0; i < 2; i++) for (let j = 0; j < 2; j++) {
      const off = l % 2 ? 0.12 : 0;
      m.add(roundedBox(0.44, 0.2, 0.42, 0.08, 2), (i + j + l) % 2 ? C.bag : C.bagDark, mat(-0.23 + i * 0.46 + off * (j ? -1 : 1) * 0.3, 0.1 + l * 0.19, -0.23 + j * 0.46, 0, (rnd(l, i, j) - 0.5) * 0.3, 0));
    }
    return [{ geometry: m.geometry(), material: MAT }];
  },

  building(type, side, size, s) {
    mats();
    const S = SIDE[side] || SIDE.defense;
    const root = new THREE.Group(), turret = new THREE.Group();
    const base = new Model(), top = new Model();
    let update = null;
    if (type === "core") {
      base.box(2.9, 0.3, 2.9, 0, 0.15, 0, C.concreteDark);
      base.box(2.3, 1.1, 2.3, 0, 0.85, 0, C.concrete);
      base.box(2.5, 0.18, 2.5, 0, 1.45, 0, C.concreteDark);
      base.box(1.4, 0.5, 1.4, 0, 1.75, 0, C.concrete);
      for (const r of [[0, 0.9, 1.16, 1.2, 0.12, 0.05], [1.16, 0.9, 0, 0.05, 0.12, 1.2]]) base.box(r[3], r[4], r[5], r[0], r[1], r[2], 0x15140f);
      for (let i = 0; i < 4; i++) { const a = (i / 4) * Math.PI * 2 + Math.PI / 4; base.add(roundedBox(1.0, 0.3, 0.4, 0.1, 2), C.bag, mat(Math.cos(a) * 1.55, 0.15, Math.sin(a) * 1.55, 0, -a + Math.PI / 2, 0)); }
      base.cyl(0.03, 0.04, 2.2, 0.5, 3.0, 0.5, C.steel, { seg: 5 });
      base.cyl(0.035, 0.035, 1.6, -0.55, 2.7, -0.4, C.steel, { seg: 5 });
      const flag = new THREE.Mesh(new THREE.PlaneGeometry(0.7, 0.42, 6, 1), new THREE.MeshStandardMaterial({ color: S.mark, side: THREE.DoubleSide, roughness: 1 }));
      flag.position.set(-0.2, 3.25, -0.4);
      flag.castShadow = true;
      root.add(flag);
      const fp = flag.geometry.attributes.position, fx0 = Float32Array.from(fp.array);
      update = (t) => {
        for (let i = 0; i < fp.count; i++) {
          const x = fx0[i * 3] + 0.35;
          fp.setZ(i, Math.sin(t * 0.25 + x * 6) * 0.08 * x);
        }
        fp.needsUpdate = true;
      };
    } else if (type === "at_gun") {
      sandbagRing(base, 0.82, 2, 14);
      base.cyl(0.5, 0.55, 0.12, 0, 0.06, 0, C.sandDark, { seg: 10 });
      top.box(0.5, 0.26, 0.5, 0, 0.32, 0, S.hull);
      top.box(0.08, 0.5, 0.8, 0.32, 0.45, 0, S.hull, { rz: -0.25 });
      top.box(0.04, 0.12, 0.6, 0.37, 0.62, 0, S.mark, { rz: -0.25 });
      barrel(top, 1.35, 0.065, 0.4, C.steel, { x: 0.2 });
      for (const z of [-0.18, 0.18]) top.box(0.8, 0.07, 0.07, -0.45, 0.14, z * 1.6, C.steel, { ry: z > 0 ? 0.35 : -0.35 });
      for (const z of [-0.3, 0.3]) top.cyl(0.17, 0.17, 0.08, 0, 0.17, z, C.tread, { rx: Math.PI / 2, seg: 10 });
    } else if (type === "mg_tower") {
      for (const [x, z] of [[-0.3, -0.3], [0.3, -0.3], [-0.3, 0.3], [0.3, 0.3]]) base.box(0.08, 1.2, 0.08, x, 0.6, z, C.wood, { rx: z * 0.15, rz: -x * 0.15 });
      base.box(0.75, 0.06, 0.06, 0, 0.55, 0.3, C.woodDark, { rx: 0, ry: 0, rz: 0.9 });
      base.box(0.06, 0.06, 0.75, 0.3, 0.55, 0, C.woodDark, { rx: 0.9 });
      base.box(0.84, 0.08, 0.84, 0, 1.22, 0, C.woodDark);
      for (let i = 0; i < 4; i++) { const a = (i / 4) * Math.PI * 2; base.add(roundedBox(0.7, 0.18, 0.16, 0.06, 2), C.bag, mat(Math.cos(a) * 0.36, 1.34, Math.sin(a) * 0.36, 0, -a + Math.PI / 2, 0)); }
      base.box(0.9, 0.04, 0.9, 0, 1.75, 0, S.dark);
      for (const [x, z] of [[-0.38, -0.38], [0.38, -0.38], [-0.38, 0.38], [0.38, 0.38]]) base.box(0.04, 0.35, 0.04, x, 1.57, z, C.woodDark);
      top.box(0.22, 0.14, 0.14, 0, 1.48, 0, C.steel);
      barrel(top, 0.5, 0.025, 1.5, C.steel, { x: 0.1, brake: false });
      top.box(0.1, 0.1, 0.06, -0.05, 1.42, 0.1, S.mark);
    } else if (type === "aa_gun") {
      sandbagRing(base, 0.85, 2, 15);
      base.cyl(0.45, 0.5, 0.2, 0, 0.1, 0, C.concreteDark, { seg: 10 });
      top.cyl(0.3, 0.34, 0.2, 0, 0.3, 0, S.hull, { seg: 8 });
      top.box(0.36, 0.3, 0.5, -0.05, 0.5, 0, S.hull);
      top.box(0.04, 0.2, 0.52, -0.06, 0.66, 0, S.mark);
      for (const z of [-0.2, -0.08, 0.08, 0.2]) barrel(top, 0.95, 0.03, 0.55, C.steel, { elev: 0.8, z, x: 0.05, brake: false });
    } else if (type === "missile") {
      sandbagRing(base, 0.85, 1, 15);
      base.box(1.0, 0.3, 1.0, 0, 0.15, 0, C.concreteDark);
      top.box(1.1, 0.5, 0.7, 0, 0.6, 0, S.hull, { rz: 0.35 });
      for (const [dy, dz] of [[0.12, 0.17], [0.12, -0.17], [-0.12, 0.17], [-0.12, -0.17]]) top.cyl(0.09, 0.09, 0.04, 0.52, 0.78 + dy, dz, 0x15140f, { rz: -Math.PI / 2 + 0.35, seg: 8 });
      top.box(0.06, 0.52, 0.72, -0.3, 0.42, 0, S.mark, { rz: 0.35 });
    } else {
      base.box(size * 0.85, 0.7, size * 0.85, 0, 0.35, 0, S.light);
      barrel(top, 0.8, 0.07, 0.8, C.steel);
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
    if (type === "tank") {
      b.box(0.86, 0.24, 0.6, 0, 0.3, 0, S.hull);
      b.box(0.3, 0.16, 0.6, 0.5, 0.25, 0, S.hull, { rz: -0.6 });
      b.box(0.2, 0.14, 0.6, -0.46, 0.3, 0, S.dark, { rz: 0.4 });
      for (const z of [-0.33, 0.33]) {
        b.box(1.08, 0.24, 0.18, 0, 0.14, z, C.tread);
        for (let i = 0; i < 5; i++) b.cyl(0.08, 0.08, 0.2, -0.36 + i * 0.18, 0.1, z, 0x45423c, { rx: Math.PI / 2, seg: 8 });
        b.box(1.0, 0.04, 0.2, 0, 0.29, z, S.dark);
      }
      b.box(0.2, 0.1, 0.16, -0.32, 0.47, 0.18, 0x4a4436);
      tm.box(0.5, 0.2, 0.44, -0.02, 0.52, 0, S.hull, { r: 0 });
      tm.box(0.2, 0.16, 0.44, 0.24, 0.5, 0, S.hull, { rz: -0.5 });
      tm.box(0.3, 0.04, 0.46, -0.05, 0.6, 0, S.mark);
      tm.cyl(0.08, 0.09, 0.08, -0.12, 0.66, 0.1, S.dark, { seg: 8 });
      barrel(tm, 0.7, 0.04, 0.54, C.steel, { x: 0.24 });
    } else if (type === "car") {
      b.box(0.78, 0.22, 0.48, 0, 0.32, 0, S.hull);
      b.box(0.24, 0.14, 0.46, 0.42, 0.3, 0, S.hull, { rz: -0.55 });
      b.box(0.14, 0.05, 0.38, 0.3, 0.42, 0, C.glass);
      for (const [x, z] of [[-0.26, -0.27], [0.26, -0.27], [-0.26, 0.27], [0.26, 0.27]]) b.cyl(0.13, 0.13, 0.1, x, 0.13, z, C.tread, { rx: Math.PI / 2, seg: 10 });
      tm.cyl(0.12, 0.14, 0.1, -0.05, 0.48, 0, S.hull, { seg: 8 });
      tm.box(0.16, 0.03, 0.2, -0.05, 0.54, 0, S.mark);
      barrel(tm, 0.32, 0.025, 0.5, C.steel, { x: 0.02, brake: false });
    } else if (type === "jet") {
      b.box(1.15, 0.16, 0.18, 0, 0, 0, S.light);
      b.cone(0.1, 0.3, 0.72, 0, 0, S.light, { rz: -Math.PI / 2, seg: 6 });
      b.box(0.36, 0.04, 1.36, -0.02, -0.02, 0, S.hull, { ry: 0 });
      for (const z of [-0.66, 0.66]) b.box(0.24, 0.05, 0.06, 0.02, -0.02, z, S.mark);
      b.box(0.2, 0.04, 0.56, -0.5, 0.02, 0, S.hull);
      for (const z of [-0.09, 0.09]) b.box(0.18, 0.24, 0.03, -0.5, 0.13, z, S.hull, { rz: 0.35 });
      b.box(0.26, 0.08, 0.1, 0.28, 0.1, 0, C.glass);
      for (const z of [-0.32, 0.32]) b.cyl(0.035, 0.035, 0.3, 0.05, -0.08, z, 0x3a3a34, { rz: -Math.PI / 2, seg: 6 });
    } else {
      b.box(1.0, 0.26, 0.56, 0, 0.34, 0, S.hull);
      b.box(0.3, 0.26, 0.52, 0.36, 0.6, 0, S.dark);
      b.box(0.08, 0.1, 0.46, 0.52, 0.64, 0, C.glass);
      for (const x of [-0.32, 0, 0.32]) for (const z of [-0.3, 0.3]) b.cyl(0.13, 0.13, 0.1, x, 0.13, z, C.tread, { rx: Math.PI / 2, seg: 10 });
      tm.cyl(0.16, 0.18, 0.1, -0.15, 0.52, 0, S.hull, { seg: 8 });
      if (module === "aa_gun") for (const z of [-0.06, 0.06]) barrel(tm, 0.5, 0.025, 0.6, C.steel, { elev: 0.75, z, x: -0.15, brake: false });
      else if (module === "missile") tm.box(0.5, 0.2, 0.36, -0.1, 0.7, 0, S.hull, { rz: 0.3 });
      else barrel(tm, 0.55, 0.04, 0.6, C.steel, { x: -0.1 });
    }
    hull.add(mesh(b));
    if (tm.parts.length) { turret.add(mesh(tm)); hull.add(turret); }
    return { root, hull, turret: tm.parts.length ? turret : null };
  },

  mine() {
    mats();
    const m = new Model();
    m.cyl(0.24, 0.28, 0.07, 0, 0.02, 0, 0x4d5230, { seg: 12 });
    m.cyl(0.1, 0.1, 0.04, 0, 0.07, 0, 0x3a3e26, { seg: 8 });
    const g = new THREE.Group();
    g.add(mesh(m));
    return g;
  },

  shot(kind, side) {
    mats();
    const key = kind;
    const col = { tank_shell: 0xffb050, car_shell: 0xffd080, at_shell: 0xff8040, mg_bullet: 0xffe070, rocket: 0xd0ccc0, aa_flak: 0xffc060, missile: 0xd8d4c8 }[kind] ?? 0xd6c8ff;
    if (!SHOTM[key]) SHOTM[key] = new THREE.MeshBasicMaterial({ color: col });
    if (kind === "rocket" || kind === "missile") {
      const m = new Model();
      m.cyl(0.04, 0.04, 0.34, 0, 0, 0, 0x8a8a80, { rz: -Math.PI / 2, seg: 6 });
      m.cone(0.045, 0.1, 0.22, 0, 0, 0x3a3a34, { rz: -Math.PI / 2, seg: 6 });
      m.sphere(0.06, -0.2, 0, 0, 0xffb040, { seg: 6, rings: 4 });
      return new THREE.Mesh(m.geometry(), new THREE.MeshBasicMaterial({ vertexColors: true }));
    }
    // tracers: long thin glowing streaks
    const len = kind === "mg_bullet" ? 0.5 : kind === "aa_flak" ? 0.3 : 0.55;
    const r = kind === "at_shell" || kind === "tank_shell" ? 0.05 : 0.03;
    const geo = new THREE.BoxGeometry(len, r, r);
    geo.translate(-len / 2, 0, 0);
    return new THREE.Mesh(geo, SHOTM[key]);
  },

  drawFx(e, age, k, P, t, ctx) {
    if (e.type === "bboom" || e.type === "uboom" || e.type === "breach") {
      // heavy black smoke column that lingers
      const big = e.type === "breach" ? 2.4 : e.type === "bboom" ? 1.1 : 0.8;
      fx.explosion(P, PAL, e, age, k, { scale: big, n: e.type === "breach" ? 2.2 : 1.2, rise: 2.6, ringR: 2.4, air: e.h > 1 });
      if (P.dust && e.h < 1) for (let i = 0; i < 10; i++) {
        const a = (i / 10) * Math.PI * 2 + rnd(e.seed, i) * 0.5;
        const rr = big * (0.5 + 1.6 * Math.min(1, k * 2));
        P.dust.add(e.x + Math.cos(a) * rr, 0.12 + k * 0.2, e.z + Math.sin(a) * rr, (0.25 + 0.3 * k) * big, PAL.dust, 0, a, 0, 0.6, 1, (1 - k) * 0.7);
      }
      return;
    }
    if (e.type === "mine") {
      fx.explosion(P, { ...PAL, fire: PAL.mineFire, smoke: PAL.mineSmoke }, e, age, k, { scale: 1.1, rise: 2.0, ringR: 2.6 });
      return;
    }
    fx.drawDefault(P, PAL, e, age, k, ctx, (s) => (s === "attack" ? SIDE.attack.mark : SIDE.defense.mark));
  },
  drawPersist(e, age, P) {
    if (e.type === "rubble") fx.rubble(P, PAL, e);
    else fx.crater(P, PAL, e);
  },
  drawShot(s, P, t) {
    if (s.tr.kind === "rocket" || s.tr.kind === "missile") fx.shotTrail(P, PAL, s, t, { n: 10, size: 0.08, grow: 0.3, alpha: 0.75 });
  },
  drawUnit(u, P, t, ctx) {
    if (u.type === "jet") {
      fx.contrail(P, PAL, ctx.D, u, t, { n: 6, alpha: 0.35, color: 0xd8d0c0 });
      return;
    }
    // dust kicked up behind moving ground vehicles, left at fixed ticks so it stays where it rose
    if (!P.dust || u.speed < 0.02) return;
    const step = 4, base = Math.floor(t / step) * step;
    for (let j = 1; j <= 6; j++) {
      const at = base - j * step;
      const p = unitPosAt(ctx.D, u.id, at);
      if (!p) break;
      const a = t - at, kk = a / (7 * step);
      const bx = -Math.cos(p.heading) * 0.45, bz = -Math.sin(p.heading) * 0.45;
      P.dust.add(p.x + bx, 0.12 + kk * 0.35, p.z + bz, 0.14 + 0.32 * kk, PAL.dust, 0, at, 0, 0.7, 1, 0.55 * (1 - kk));
    }
  },
  drawPing(p, k, side, P) {
    fx.ping(P, PAL, p, k, side === "attack" ? SIDE.attack.mark : SIDE.defense.mark);
  },
};
