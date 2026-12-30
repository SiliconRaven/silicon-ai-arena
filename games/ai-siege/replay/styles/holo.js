// (d) 全息战术桌: a dark command table with glowing wireframes, range rings, a sweeping scan line and wire bursts.
import * as THREE from "three";
import { Model, canvasTexture, groundText, rnd, Particles, roundedBox, mat, blobTexture, UI_FONT } from "../kit.js";
import * as fx from "../fxlib.js";
import { JET_ALT } from "../data.js";

const COL = { attack: 0x39c8ff, defense: 0xff6a48, neutral: 0x9fe8ff, rock: 0x2f8fb8, core: 0xffb040 };
const PAL = {
  fire: [0xffffff, 0xffe08a, 0xff8a40, 0x802010],
  smoke: [0x123048, 0x0a1a28],
  smokeAlpha: 0.35, smokeN: 4,
  debris: [0x39c8ff, 0xff6a48, 0x9fe8ff],
  rubble: [0x1d5a78, 0x2a7090],
  flash: 0xfff0d0, flashSize: 2.0, flashAlpha: 0.9,
  ring: 0x9fe8ff, ringAlpha: 1,
  spark: 0xffffff, flak: [0x9fe8ff, 0x204060], flakFlash: 0x9fe8ff,
  scorch: 0x401818, wreck: 0x5a2020, wreck2: 0x5a2020,
  trail: [0xffd08a, 0x402010], contrail: 0x39c8ff, jetShadow: 0x39c8ff, jetShadowAlpha: 0.25,
  dust: 0x204860,
};

// Every model: faint additive fill plus bright edges, both in one colour.
const fillMats = new Map(), lineMats = new Map();
function fillMat(c) {
  if (!fillMats.has(c)) fillMats.set(c, new THREE.MeshBasicMaterial({ color: c, transparent: true, opacity: 0.16, blending: THREE.AdditiveBlending, depthWrite: false }));
  return fillMats.get(c);
}
function lineMat(c) {
  if (!lineMats.has(c)) lineMats.set(c, new THREE.LineBasicMaterial({ color: c, transparent: true, opacity: 0.95, blending: THREE.AdditiveBlending, depthWrite: false }));
  return lineMats.get(c);
}
function holo(model, color, angle = 28) {
  const g = new THREE.Group();
  const geo = model.geometry();
  g.add(new THREE.Mesh(geo, fillMat(color)));
  const e = new THREE.LineSegments(new THREE.EdgesGeometry(geo, angle), lineMat(color));
  g.add(e);
  return g;
}
function barrel(m, len, r, y, o = {}) {
  const e = o.elev || 0, z = o.z || 0, x0 = o.x || 0, dx = Math.cos(e), dy = Math.sin(e);
  m.cyl(r, r, len, x0 + (dx * len) / 2, y + (dy * len) / 2, z, 0xffffff, { rz: -(Math.PI / 2 - e), seg: 6 });
}
function circleLine(r, segs, color, opacity) {
  const pts = [];
  for (let i = 0; i <= segs; i++) { const a = (i / segs) * Math.PI * 2; pts.push(new THREE.Vector3(Math.cos(a) * r, 0, Math.sin(a) * r)); }
  return new THREE.Line(new THREE.BufferGeometry().setFromPoints(pts), new THREE.LineBasicMaterial({ color, transparent: true, opacity, blending: THREE.AdditiveBlending, depthWrite: false }));
}

// A mountain is its contour map: a line at every step of height over a dim body that hides what stands behind it.
function contours(land) {
  const { x0, z0, nx, nz, step, at, filled } = land.lattice, points = [], bright = [];
  const cut = (tri, y, out) => {
    const on = [];
    for (let i = 0; i < 3; i++) {
      const a = tri[i], b = tri[(i + 1) % 3];
      if ((a[1] < y) === (b[1] < y)) continue;
      const k = (y - a[1]) / (b[1] - a[1]);
      on.push(a[0] + (b[0] - a[0]) * k, y, a[2] + (b[2] - a[2]) * k);
    }
    if (on.length === 6) out.push(...on);
  };
  for (let j = 0; j < nz; j++) for (let i = 0; i < nx; i++) {
    if (!filled(i, j)) continue;
    const p = (u, v) => [x0 + (i + u) * step, at(i + u, j + v), z0 + (j + v) * step];
    const corners = [p(0, 0), p(1, 0), p(0, 1), p(1, 1)];
    for (const tri of [[corners[0], corners[2], corners[1]], [corners[1], corners[2], corners[3]]])
      for (let k = 1; k < 16; k++) cut(tri, k * 0.6, k % 4 ? points : bright);
    for (const [a, b, open] of [[0, 1, !filled(i, j - 1)], [2, 3, !filled(i, j + 1)], [0, 2, !filled(i - 1, j)], [1, 3, !filled(i + 1, j)]])
      if (open) bright.push(corners[a][0], 0.05, corners[a][2], corners[b][0], 0.05, corners[b][2]);
  }
  const lines = (list, color) => new THREE.LineSegments(new THREE.BufferGeometry()
    .setAttribute("position", new THREE.Float32BufferAttribute(list, 3)), lineMat(color));
  const g = new THREE.Group();
  g.add(lines(points, 0x2380a8), lines(bright, 0x8fe6ff));
  return g;
}

const GROUND_VS = `varying vec3 vW; void main(){ vec4 w = modelMatrix * vec4(position,1.0); vW = w.xyz; gl_Position = projectionMatrix * viewMatrix * w; }`;
const GROUND_FS = `
uniform float uT; uniform vec2 uSize; uniform float uAtk; uniform vec4 uBZ;
varying vec3 vW;
float gridLine(float x, float w){ float d = abs(fract(x - 0.5) - 0.5) / fwidth(x); return 1.0 - smoothstep(0.0, w, d); }
float edge(float d, float w){ return 1.0 - smoothstep(0.0, w, abs(d)); }
void main(){
  vec2 p = vW.xz;
  vec3 col = vec3(0.012, 0.03, 0.055);
  float g1 = max(gridLine(p.x, 1.0), gridLine(p.y, 1.0));
  float g8 = max(gridLine(p.x / 8.0, 1.3), gridLine(p.y / 8.0, 1.3));
  col += vec3(0.10, 0.42, 0.62) * (g1 * 0.16 + g8 * 0.45);
  if (p.x < uAtk) {
    float h = step(0.72, fract((p.x + p.y) * 0.7));
    col += vec3(0.05, 0.25, 0.55) * (0.25 + 0.5 * h);
  }
  col += vec3(0.25, 0.7, 1.0) * edge(p.x - uAtk, 0.06) * 0.8;
  bool inB = p.x > uBZ.x && p.x < uBZ.z && p.y > uBZ.y && p.y < uBZ.w;
  if (inB) col += vec3(0.30, 0.10, 0.04) * 0.14;
  float bd = min(min(abs(p.x - uBZ.x), abs(p.x - uBZ.z)), min(abs(p.y - uBZ.y), abs(p.y - uBZ.w)));
  bool onB = p.x > uBZ.x - 0.1 && p.x < uBZ.z + 0.1 && p.y > uBZ.y - 0.1 && p.y < uBZ.w + 0.1;
  float dash = step(0.45, fract((p.x + p.y) * 0.8));
  if (onB) col += vec3(1.0, 0.45, 0.25) * edge(bd, 0.06) * dash * 0.9;
  float sx = mod(uT * 0.16, uSize.x + 30.0) - 15.0;
  float band = exp(-pow((p.x - sx) * 0.9, 2.0));
  float trail = (p.x < sx) ? exp(-(sx - p.x) * 0.35) * 0.25 : 0.0;
  col += vec3(0.25, 0.85, 1.0) * (band * 0.45 + trail * (0.4 + 0.6 * g1));
  float border = min(min(p.x, uSize.x - p.x), min(p.y, uSize.y - p.y));
  col += vec3(0.3, 0.85, 1.0) * edge(border, 0.08) * 1.2;
  gl_FragColor = vec4(col, 1.0);
}`;

export default {
  id: "holo",
  name: "全息战术桌",
  blurb: "暗场 · 发光线框 · 射程圈 · 扫描线",
  toneMapping: THREE.NoToneMapping,
  exposure: 1,
  bar: { bgColor: 0x06121c, bgOpacity: 0.85, good: 0x39e0ff, mid: 0xffd060, bad: 0xff4a3a, additive: false, coreY: 4.3 },
  labelColor: "#9fe8ff", labelStroke: "rgba(0,20,40,0.9)",

  mountain: { ramp: [0x04101a, 0x04101a, 0x061826, 0x082032, 0x0b2a40], material: () => new THREE.MeshBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.72 }), detail: contours },

  env(scene, D) {
    const W = D.map.w, H = D.map.h, m = D.map;
    scene.background = canvasTexture(256, 256, (g) => {
      const gr = g.createRadialGradient(128, 110, 10, 128, 128, 200);
      gr.addColorStop(0, "#0b1a2c");
      gr.addColorStop(1, "#020509");
      g.fillStyle = gr;
      g.fillRect(0, 0, 256, 256);
    });
    // Table body and rim.
    const table = new THREE.Mesh(roundedBox(W + 3, 1.2, H + 3, 0.4, 2), new THREE.MeshBasicMaterial({ color: 0x060c14 }));
    table.position.set(W / 2, -0.62, H / 2);
    scene.add(table);
    const rim = new THREE.LineSegments(new THREE.EdgesGeometry(new THREE.BoxGeometry(W + 3, 1.2, H + 3)), lineMat(0x1c5a7a));
    rim.position.copy(table.position);
    scene.add(rim);
    const uniforms = { uT: { value: 0 }, uSize: { value: new THREE.Vector2(W, H) }, uAtk: { value: m.attack_w }, uBZ: { value: new THREE.Vector4(m.build_zone[0], m.build_zone[1], m.build_zone[2], m.build_zone[3]) } };
    const ground = new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.ShaderMaterial({ uniforms, vertexShader: GROUND_VS, fragmentShader: GROUND_FS }));
    ground.rotation.x = -Math.PI / 2;
    ground.position.set(W / 2, 0, H / 2);
    scene.add(ground);
    const font = `bold 64px Consolas, ${UI_FONT}`;
    const ls = Math.min(1, W / 64);
    scene.add(groundText("ATK · 进攻出发区", m.attack_w / 2, H / 2, 1.0 * ls, "rgba(120,210,255,0.85)", { rot: Math.PI / 2, font, additive: true }));
    const z = m.build_zone;
    scene.add(groundText("DEF · 防守建造区", D.settle((z[0] + z[2]) / 2, z[3] - 1.0 * ls, 4, 0.8, 24), z[3] - 1.0 * ls, 1.0 * ls, "rgba(255,150,110,0.85)", { font, additive: true }));
    // Rocks as contour stacks: translucent block, edge box and shrinking contour rings.
    D.lowRocks.forEach((r) => {
      const w = r[2] - r[0], h = r[3] - r[1];
      const box = new Model();
      box.box(w, 1.3, h, r[0] + w / 2, 0.65, r[1] + h / 2, 0xffffff);
      scene.add(holo(box, COL.rock));
      for (let l = 1; l <= 3; l++) {
        const sh = 0.32 * l;
        const pts = [[r[0] + sh * 0.4, r[1] + sh * 0.4], [r[2] - sh * 0.4, r[1] + sh * 0.4], [r[2] - sh * 0.4, r[3] - sh * 0.4], [r[0] + sh * 0.4, r[3] - sh * 0.4], [r[0] + sh * 0.4, r[1] + sh * 0.4]]
          .map(([x, zz]) => new THREE.Vector3(x, 1.3 + l * 0.22, zz));
        scene.add(new THREE.Line(new THREE.BufferGeometry().setFromPoints(pts), lineMat(0x1d6d90)));
      }
    });
    // Corner brackets of the projection.
    const br = new THREE.Group();
    for (const [x, zz, sx, sz] of [[0, 0, 1, 1], [W, 0, -1, 1], [0, H, 1, -1], [W, H, -1, -1]]) {
      const pts = [new THREE.Vector3(x + sx * 3, 0.05, zz), new THREE.Vector3(x, 0.05, zz), new THREE.Vector3(x, 0.05, zz + sz * 3)];
      br.add(new THREE.Line(new THREE.BufferGeometry().setFromPoints(pts), lineMat(0x9fe8ff)));
    }
    scene.add(br);
    return {
      update(t) {
        uniforms.uT.value = t;
        const flick = 0.9 + 0.1 * Math.sin(t * 0.7) * Math.sin(t * 0.13);
        for (const mtl of lineMats.values()) mtl.opacity = 0.95 * flick;
      },
    };
  },

  layers() {
    const glow = blobTexture("rgba(255,255,255,1)", "rgba(255,255,255,0)");
    const add = (o = {}) => new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending, ...o });
    return {
      wire: new Particles(new THREE.IcosahedronGeometry(1, 1), add({ wireframe: true }), 200, { alpha: true, renderOrder: 6 }),
      fire: new Particles(new THREE.OctahedronGeometry(1, 0), add({ wireframe: true }), 300, { alpha: true, renderOrder: 6 }),
      smoke: new Particles(new THREE.PlaneGeometry(2, 2), add({ map: glow }), 600, { alpha: true, billboard: true, renderOrder: 5 }),
      debris: new Particles(new THREE.BoxGeometry(1, 1, 1), add(), 400, { alpha: true, renderOrder: 6 }),
      flash: new Particles(new THREE.PlaneGeometry(2, 2), add({ map: glow }), 400, { alpha: true, billboard: true, renderOrder: 7 }),
      ring: new Particles(new THREE.RingGeometry(0.93, 1, 64), add({ side: THREE.DoubleSide }), 400, { alpha: true, renderOrder: 4 }),
      range: new Particles(new THREE.RingGeometry(0.992, 1, 128), add({ side: THREE.DoubleSide }), 80, { alpha: true, renderOrder: 3 }),
      decal: new Particles(new THREE.RingGeometry(0.0, 1, 32), add({ side: THREE.DoubleSide }), 300, { alpha: true, renderOrder: 3 }),
      xmark: new Particles(new THREE.PlaneGeometry(1, 0.12), add({ side: THREE.DoubleSide }), 200, { alpha: true, renderOrder: 4 }),
      drop: new Particles(new THREE.BoxGeometry(0.02, 1, 0.02), add(), 60, { alpha: true, renderOrder: 4 }),
    };
  },

  wall() {
    const fill = new Model();
    fill.box(0.9, 0.8, 0.9, 0, 0.4, 0, 0xffffff);
    const frame = new Model();
    const h = 0.45, y0 = 0, y1 = 0.8, d = 0.025;
    for (const [x, z] of [[-h, -h], [h, -h], [-h, h], [h, h]]) frame.box(d, 0.8, d, x, 0.4, z, 0xffffff);
    for (const y of [y0, y1]) {
      for (const z of [-h, h]) frame.box(0.9, d, d, 0, y, z, 0xffffff);
      for (const x of [-h, h]) frame.box(d, d, 0.9, x, y, 0, 0xffffff);
    }
    return [
      { geometry: fill.geometry(), material: fillMat(COL.defense), castShadow: false, receiveShadow: false },
      { geometry: frame.geometry(), material: new THREE.MeshBasicMaterial({ color: COL.defense, transparent: true, opacity: 0.9, blending: THREE.AdditiveBlending, depthWrite: false }), castShadow: false, receiveShadow: false },
    ];
  },

  building(type, side, size) {
    const c = type === "core" ? COL.core : COL[side] || COL.defense;
    const root = new THREE.Group(), turret = new THREE.Group();
    const base = new Model(), top = new Model();
    let update = null;
    if (type === "wall") base.box(0.9, 0.8, 0.9, 0, 0.4, 0, 0xffffff);
    else if (type === "core") {
      base.box(2.8, 0.3, 2.8, 0, 0.15, 0, 0xffffff);
      base.box(2.0, 1.0, 2.0, 0, 0.8, 0, 0xffffff);
      const gem = new Model();
      gem.add(new THREE.OctahedronGeometry(0.75, 0), 0xffffff, mat(0, 0, 0, 0, 0, 0, 1, 1.5, 1));
      const g = holo(gem, COL.core, 1);
      g.position.y = 2.6;
      root.add(g);
      const rings = new THREE.Group();
      for (let i = 0; i < 3; i++) { const r = circleLine(1.4 + i * 0.35, 48, COL.core, 0.7 - i * 0.18); r.position.y = 1.4 + i * 0.5; rings.add(r); }
      root.add(rings);
      update = (t) => {
        g.rotation.y = t * 0.03;
        g.position.y = 2.6 + Math.sin(t * 0.05) * 0.12;
        rings.children.forEach((r, i) => { r.rotation.y = t * 0.02 * (i % 2 ? -1 : 1); r.position.y = 1.4 + i * 0.5 + Math.sin(t * 0.04 + i) * 0.1; });
      };
    } else if (type === "at_gun") {
      base.box(1.6, 0.3, 1.6, 0, 0.15, 0, 0xffffff);
      top.box(0.8, 0.4, 0.8, 0, 0.5, 0, 0xffffff);
      barrel(top, 1.3, 0.08, 0.55, { x: 0.3 });
    } else if (type === "mg_tower") {
      base.cyl(0.3, 0.4, 1.2, 0, 0.6, 0, 0xffffff, { seg: 6 });
      top.cyl(0.32, 0.32, 0.25, 0, 1.33, 0, 0xffffff, { seg: 6 });
      barrel(top, 0.55, 0.03, 1.35, { z: 0.08, x: 0.2 });
      barrel(top, 0.55, 0.03, 1.35, { z: -0.08, x: 0.2 });
    } else if (type === "aa_gun") {
      base.cyl(0.85, 0.85, 0.3, 0, 0.15, 0, 0xffffff, { seg: 8 });
      top.box(0.6, 0.4, 0.75, 0, 0.55, 0, 0xffffff);
      barrel(top, 1.0, 0.05, 0.6, { elev: 0.8, z: 0.2 });
      barrel(top, 1.0, 0.05, 0.6, { elev: 0.8, z: -0.2 });
    } else if (type === "missile") {
      base.box(1.6, 0.3, 1.6, 0, 0.15, 0, 0xffffff);
      top.box(1.0, 0.5, 0.8, 0, 0.65, 0, 0xffffff, { rz: 0.35 });
    } else {
      base.box(size * 0.85, 0.7, size * 0.85, 0, 0.35, 0, 0xffffff);
      barrel(top, 0.8, 0.06, 0.8);
    }
    root.add(holo(base, c));
    if (top.parts.length) { turret.add(holo(top, c)); root.add(turret); }
    return { root, turret: top.parts.length ? turret : null, update };
  },

  unit(type, side, s, ctx, module) {
    const c = COL[side] || COL.attack;
    const root = new THREE.Group(), hull = new THREE.Group(), turret = new THREE.Group();
    root.add(hull);
    const b = new Model(), tm = new Model();
    if (type === "tank") {
      b.box(1.0, 0.3, 0.7, 0, 0.22, 0, 0xffffff);
      b.box(0.25, 0.2, 0.7, 0.55, 0.2, 0, 0xffffff, { rz: -0.6 });
      tm.box(0.5, 0.22, 0.44, 0, 0.48, 0, 0xffffff);
      barrel(tm, 0.65, 0.04, 0.48, { x: 0.22 });
    } else if (type === "car") {
      b.box(0.8, 0.28, 0.5, 0, 0.25, 0, 0xffffff);
      b.box(0.2, 0.18, 0.5, 0.45, 0.22, 0, 0xffffff, { rz: -0.6 });
      tm.cyl(0.13, 0.13, 0.12, 0, 0.45, 0, 0xffffff, { seg: 6 });
      barrel(tm, 0.35, 0.025, 0.46, { x: 0.05 });
    } else if (type === "jet") {
      const sh = new THREE.Shape();
      sh.moveTo(0.7, 0); sh.lineTo(-0.1, 0.65); sh.lineTo(-0.35, 0.65); sh.lineTo(-0.2, 0.12); sh.lineTo(-0.55, 0.12); sh.lineTo(-0.62, 0.32);
      sh.lineTo(-0.72, 0.32); sh.lineTo(-0.65, 0); sh.lineTo(-0.72, -0.32); sh.lineTo(-0.62, -0.32); sh.lineTo(-0.55, -0.12); sh.lineTo(-0.2, -0.12);
      sh.lineTo(-0.35, -0.65); sh.lineTo(-0.1, -0.65); sh.lineTo(0.7, 0);
      b.add(new THREE.ExtrudeGeometry(sh, { depth: 0.08, bevelEnabled: false }), 0xffffff, mat(0, 0.04, 0, Math.PI / 2, 0, 0));
      b.box(0.9, 0.14, 0.14, 0, 0.04, 0, 0xffffff);
    } else {
      b.box(1.0, 0.3, 0.58, 0, 0.25, 0, 0xffffff);
      b.box(0.3, 0.3, 0.55, 0.36, 0.55, 0, 0xffffff);
      tm.cyl(0.17, 0.17, 0.12, -0.15, 0.46, 0, 0xffffff, { seg: 6 });
      if (module === "aa_gun") for (const z of [-0.07, 0.07]) barrel(tm, 0.5, 0.025, 0.5, { elev: 0.75, z, x: -0.15 });
      else barrel(tm, 0.55, 0.04, 0.5, { x: -0.1 });
    }
    hull.add(holo(b, c, 20));
    if (tm.parts.length) { turret.add(holo(tm, c, 20)); hull.add(turret); }
    return { root, hull, turret: tm.parts.length ? turret : null };
  },

  mine(side) {
    const g = new THREE.Group();
    const r = circleLine(0.28, 16, COL[side] || COL.defense, 0.9);
    r.position.y = 0.04;
    g.add(r);
    const dot = new THREE.Mesh(new THREE.CircleGeometry(0.1, 12), new THREE.MeshBasicMaterial({ color: COL.defense, transparent: true, blending: THREE.AdditiveBlending, depthWrite: false }));
    dot.rotation.x = -Math.PI / 2;
    dot.position.y = 0.045;
    g.add(dot);
    g.userData.update = (t) => { dot.material.opacity = (t % 40) < 10 ? 1 : 0.25; };
    return g;
  },

  shot(kind, side) {
    const c = { at_shell: 0xff8a5a, tank_shell: 0xffd070, car_shell: 0xffe0a0, mg_bullet: 0xffffff, rocket: 0x9fe8ff, aa_flak: 0x9fe8ff, missile: 0xffffff }[kind] ?? 0xffffff;
    const len = kind === "mg_bullet" ? 0.45 : kind === "rocket" || kind === "missile" ? 0.4 : 0.6;
    const w = kind === "at_shell" || kind === "tank_shell" ? 0.07 : 0.04;
    const geo = new THREE.BoxGeometry(len, w, w);
    geo.translate(-len / 2 + 0.05, 0, 0);
    return new THREE.Mesh(geo, new THREE.MeshBasicMaterial({ color: c, transparent: true, blending: THREE.AdditiveBlending, depthWrite: false }));
  },

  drawFx(e, age, k, P, t, ctx) {
    const sideCol = (s) => COL[s] || COL.neutral;
    if (e.type === "bboom" || e.type === "uboom" || e.type === "mine" || e.type === "breach") {
      const S = e.type === "breach" ? 2.2 : e.type === "bboom" ? 1 + 0.3 * Math.min(2, e.size || 1) : e.type === "mine" ? 1.1 : 0.8;
      const c = e.type === "mine" ? 0xff4a3a : e.type === "breach" ? COL.core : e.type === "uboom" ? sideCol(e.side) : 0xffa060;
      const y = (e.h || 0) + 0.3;
      for (let i = 0; i < 3; i++) {
        const kk = Math.min(1, k * (1.4 - i * 0.25));
        P.wire.add(e.x, y, e.z, S * (0.2 + (1.2 + i * 0.4) * (1 - Math.pow(1 - kk, 3))), c, i, i * 0.7 + age * 0.02, 0, undefined, undefined, (1 - kk) * 0.9);
      }
      for (let i = 0; i < 3; i++) {
        const kk = Math.min(1, k * (1.2 + i * 0.3));
        const r = S * (0.3 + (1.6 + i * 0.8) * (1 - Math.pow(1 - kk, 3)));
        P.ring.add(e.x, 0.06 + (e.h > 1 ? e.h : 0), e.z, r, c, -Math.PI / 2, 0, 0, r, 1, (1 - kk) * 0.9);
      }
      if (age < 10) P.flash.add(e.x, y, e.z, S * 1.6 * (1 - age / 10) + 0.3, 0xffffff, 0, 0, 0, undefined, undefined, 1 - age / 10);
      // sparks: thin boxes flying out and falling
      for (let i = 0; i < Math.round(10 * S); i++) {
        const a = rnd(e.seed, i, 3) * Math.PI * 2, sp = (2 + rnd(e.seed, i, 4) * 3) * Math.sqrt(S), vy = 2 + rnd(e.seed, i, 5) * 4, s = age / 30;
        const py = Math.max(0.03, y + vy * s - 7 * s * s);
        P.debris.add(e.x + Math.cos(a) * sp * s, py, e.z + Math.sin(a) * sp * s, 0.05, c, 0, -a, 0, 0.05, 0.3, 1 - k);
      }
      return;
    }
    if (e.type === "impact") {
      const c = e.side === "attack" ? COL.attack : COL.defense;
      const big = e.kind === "at_shell" || e.kind === "tank_shell" || e.kind === "rocket" || e.kind === "missile";
      P.flash.add(e.x, e.h + 0.1, e.z, (big ? 0.9 : 0.35) * (1 - k), c, 0, 0, 0, undefined, undefined, 1 - k);
      if (big) { const r = 0.2 + 1.0 * k; P.ring.add(e.x, Math.max(0.06, e.h), e.z, r, c, -Math.PI / 2, 0, 0, r, 1, 1 - k); }
      return;
    }
    if (e.type === "muzzle") {
      P.flash.add(e.x + e.dx * 0.3, e.h, e.z + e.dz * 0.3, (e.kind === "mg_bullet" ? 0.25 : 0.55) * (1 - k), e.side === "attack" ? COL.attack : COL.defense, 0, 0, 0, undefined, undefined, 1 - k);
      return;
    }
    if (e.type === "wreck") {
      const a = (k > 0.85 ? (1 - k) / 0.15 : 1) * 0.8;
      const c = sideCol(e.side);
      const y = (e.y ?? 0) + 0.05;
      P.xmark.add(e.x, y, e.z, 0.9, c, -Math.PI / 2, Math.PI / 4, 0, undefined, undefined, a);
      P.xmark.add(e.x, y, e.z, 0.9, c, -Math.PI / 2, -Math.PI / 4, 0, undefined, undefined, a);
      return;
    }
    if (e.type === "dust") { const r = (e.size || 1) * (0.6 + 0.6 * k); P.ring.add(e.x, 0.05, e.z, r, COL.defense, -Math.PI / 2, 0, 0, r, 1, 1 - k); return; }
    if (e.type === "spawn") { const r = 0.4 + 1.4 * k; P.ring.add(e.x, (e.h || 0) + 0.05, e.z, r, sideCol(e.side), -Math.PI / 2, 0, 0, r, 1, 1 - k); }
  },
  drawPersist(e, age, P) {
    const s = (e.size || 1) * 0.7;
    P.xmark.add(e.x, 0.04, e.z, s * 1.6, 0x7a3a30, -Math.PI / 2, Math.PI / 4, 0, undefined, undefined, 0.8);
    P.xmark.add(e.x, 0.04, e.z, s * 1.6, 0x7a3a30, -Math.PI / 2, -Math.PI / 4, 0, undefined, undefined, 0.8);
    P.ring.add(e.x, 0.04, e.z, s, 0x7a3a30, -Math.PI / 2, 0, 0, s, 1, 0.8);
  },
  drawShot(s, P, t) {
    const c = s.tr.side === "attack" ? COL.attack : COL.defense;
    P.flash.add(s.x, s.h, s.z, s.tr.kind === "mg_bullet" ? 0.16 : 0.3, c, 0, 0, 0, undefined, undefined, 0.8);
    if (s.tr.kind === "rocket" || s.tr.kind === "missile") fx.shotTrail(P, { ...PAL, trail: [c, 0x000000] }, s, t, { n: 8, size: 0.12, grow: 0.15, alpha: 0.6 });
  },
  drawUnit(u, P, t, ctx) {
    const c = COL[u.side] || COL.attack;
    if (u.type === "jet") {
      // altitude drop line and a ground marker
      P.drop.add(u.x, JET_ALT / 2, u.z, 1, c, 0, 0, 0, JET_ALT, 1, 0.5);
      P.ring.add(u.x, 0.05, u.z, 0.45, c, -Math.PI / 2, 0, 0, 0.45, 1, 0.8);
      P.decal.add(u.x, 0.04, u.z, 0.1, c, -Math.PI / 2, 0, 0, 0.1, 1, 0.9);
      fx.contrail(P, PAL, ctx.D, u, t, { n: 8, alpha: 0.35, color: c, size: 0.12, grow: 0.12 });
      return;
    }
    P.ring.add(u.x, 0.04, u.z, 0.55, c, -Math.PI / 2, 0, 0, 0.55, 1, 0.55);
  },
  // turret range rings, drawn for every live turret
  drawBuilding(b, P, t, ctx) {
    const s = b.s;
    if (!s) return;
    const r = ctx.D.ranges[s.type];
    if (!r || s.type === "core") return;
    const R = r / ctx.D.cell;
    const c = s.type === "aa_gun" ? 0x39e0ff : COL.defense;
    P.range.add(s.x + s.size / 2, 0.03, s.y + s.size / 2, R, c, -Math.PI / 2, 0, 0, R, 1, 0.35);
  },
  drawPing(p, k, side, P) {
    const c = side === "attack" ? COL.attack : COL.defense;
    for (let i = 0; i < 2; i++) {
      const kk = Math.min(1, k * (1 + i * 0.6));
      const r = 0.3 + 1.6 * kk;
      P.ring.add(p.x, 0.06, p.z, r, c, -Math.PI / 2, 0, 0, r, 1, (1 - kk) * 0.9);
    }
    P.xmark.add(p.x, 0.06, p.z, 0.6, c, -Math.PI / 2, Math.PI / 4, 0, undefined, undefined, 1 - k);
    P.xmark.add(p.x, 0.06, p.z, 0.6, c, -Math.PI / 2, -Math.PI / 4, 0, undefined, undefined, 1 - k);
  },
};
