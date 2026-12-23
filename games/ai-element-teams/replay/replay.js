// AI Element Arena · 元素反应乱斗 — deterministic 3D replay viewer.
//
// Everything drawn is a pure function of the replay time t (in ticks, fractional). The wall clock only moves the
// playhead while playing; noise, flicker, particles and animation clips all derive from (t, cell / seat / event).
// Format: aae.replay/1 with META / FRAM / EVNT / RSLT.

import * as THREE from 'three';
import { OrbitControls } from 'three/addons/OrbitControls.js';

// ---------------------------------------------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------------------------------------------

const $ = (id) => document.getElementById(id);
const clamp = (v, lo, hi) => (v < lo ? lo : v > hi ? hi : v);
const sat = (v) => (v < 0 ? 0 : v > 1 ? 1 : v);
const lerp = (a, b, t) => a + (b - a) * t;
const smooth = (v) => { v = sat(v); return v * v * (3 - 2 * v); };
const easeOut = (v) => { v = sat(v); return 1 - (1 - v) * (1 - v); };
function hashU(n) {
  n |= 0;
  n = Math.imul(n ^ (n >>> 16), 0x7feb352d);
  n = Math.imul(n ^ (n >>> 15), 0x846ca68b);
  n ^= n >>> 16;
  return (n >>> 0) / 4294967296;
}
const h2 = (a, b) => hashU(Math.imul(a | 0, 73856093) ^ Math.imul(b | 0, 19349663));
const h3 = (a, b, c) => hashU(Math.imul(a | 0, 73856093) ^ Math.imul(b | 0, 19349663) ^ Math.imul(c | 0, 83492791));
function seeded(seed) {
  let s = seed >>> 0;
  return () => {
    s = (s + 0x6d2b79f5) >>> 0;
    let t = s;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}
const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
function fmtClock(sec, tenths = true) {
  sec = Math.max(0, sec);
  const m = Math.floor(sec / 60);
  const s = sec - m * 60;
  const ss = tenths ? s.toFixed(1).padStart(4, '0') : String(Math.floor(s)).padStart(2, '0');
  return `${String(m).padStart(2, '0')}:${ss}`;
}
function lowerBound(arr, v) { // first index with arr[i] > v  (arr ascending)
  let lo = 0, hi = arr.length;
  while (lo < hi) { const mid = (lo + hi) >> 1; if (arr[mid] <= v) lo = mid + 1; else hi = mid; }
  return lo;
}
function angleLerp(a, b, t) {
  let d = b - a;
  while (d > Math.PI) d -= Math.PI * 2;
  while (d < -Math.PI) d += Math.PI * 2;
  return a + d * t;
}

// ---------------------------------------------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------------------------------------------

const TEAM_COLORS = ['#ff4d5e', '#3d8bff', '#ffc23d', '#3ddc84', '#b06bff', '#ff8a3d', '#2ee6d6', '#ff6bcb'];
const MAP_NAME = { meadow: '草原湖', skyisles: '浮空群岛', astral: '星界裂环', frost: '冰晶圣殿', ember: '熔火祭坛', spire: '雷鸣尖塔', twin: '双生神殿' };
const VOID_MAPS = ['skyisles', 'astral']; // where the pits are one open void, and the texts call them that
const EL_KEYS = ['fire', 'water', 'bolt', 'ice', 'wind']; // slot element index -> key (wind is the next step's)
const EL_CN = { fire: '火', water: '水', bolt: '雷', ice: '冰', wind: '风' };
// 24 x 24 outlines: flame, drop, bolt, snowflake, gust
const EL_ICON = {
  fire: '<path d="M12.5 2c.6 4 4.9 6 4.9 11.2a5.4 5.4 0 0 1-10.8 0c0-2.2 1-3.5 2.2-4.6.1 1.9.9 2.9 1.9 3.1C11.6 8.5 10.6 5.2 12.5 2z"/>',
  water: '<path d="M12 2.8c3.2 4.6 6.2 7.8 6.2 11.4a6.2 6.2 0 0 1-12.4 0C5.8 10.6 8.8 7.4 12 2.8z"/>',
  bolt: '<path d="M14 2 5 13.6h5.6L9.2 22 19 9.8h-6z"/>',
  ice: '<path class="ln" d="M12 3v18M4.2 7.5l15.6 9M19.8 7.5l-15.6 9M9.6 4.6 12 7l2.4-2.4M9.6 19.4 12 17l2.4 2.4"/>',
  wind: '<path class="ln" d="M3 9.5h11a3 3 0 1 0-3-3M3 13.5h15a3 3 0 1 1-3 3M3 17.5h6.5a2 2 0 1 1-2 2"/>',
};
const EL_RGB = { fire: [1.0, 0.52, 0.12], water: [0.3, 0.72, 1.0], bolt: [0.55, 0.95, 1.0], ice: [0.72, 0.93, 1.0], wind: [0.55, 0.95, 0.8] };
const DIR4 = [[0, -1], [1, 0], [0, 1], [-1, 0]]; // `fl` / jet direction index: 0 N, 1 E, 2 S, 3 W
const DIR_IDX = { N: 0, E: 1, S: 2, W: 3 };
// Pose names of the skills that have one.
const SKILL_CLIP = { flame: 'deposit', jet: 'stab', charge: 'bow_draw' };
const JET_LEAD = 2.2;          // the jet clip starts this many ticks before the jet so its thrust lands on the jet tick
const SPEAR_Y = 0.78;          // flight height of a spear (hand height)
const FROST_STEP = 0.35;       // ticks between cells of a freeze spreading over water (in the event's BFS order)
const ICE_GROW = 3;            // ticks for frost / spikes / an ice wall to grow in
const TAIL_TICKS = 30;         // playhead runs a little past the end so falls and the result card can play out
const MODEL_HEIGHT = 1.42;     // world units (a cell is 1); chibis stand taller than a tile so they read from above
const FADE_TICKS = 1.6;        // clip cross-fade
const HIT_TICKS = 6;
const THROW_SPEED = 1.55;
const LAKE_Y = -0.1;
const PUDDLE_Y = 0.02;
const TILE_H = 0.32;

const query = new URLSearchParams(location.search);
const reducedMotion = matchMedia('(prefers-reduced-motion: reduce)').matches;

// ---------------------------------------------------------------------------------------------------------------
// Renderer, scene, camera
// ---------------------------------------------------------------------------------------------------------------

const canvas = $('scene');
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, alpha: true, powerPreference: 'high-performance' });
renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
renderer.toneMappingExposure = 1.08;
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;
renderer.setClearColor(0x000000, 0);

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(34, 1, 0.1, 300);
const controls = new OrbitControls(camera, canvas);
controls.enableDamping = false;
controls.maxPolarAngle = 1.32;
controls.minDistance = 6;
controls.maxDistance = 70;
controls.screenSpacePanning = true;

const U_TIME = { value: 0 }; // replay seconds, shared by every shader
// Which cells are ground (255) or void (0), one texel per cell. The slab is cut open where there is none; marks on
// the ground (decals) all but vanish past the edge of land that has one. uLandSize = (width, height, has an edge).
const U_LAND = { value: null }, U_LAND_SIZE = { value: new THREE.Vector3(1, 1, 0) };

const hemi = new THREE.HemisphereLight(0xc4d6ff, 0x3b2c24, 1.05);
scene.add(hemi);
const keyLight = new THREE.DirectionalLight(0xffe4c0, 2.3);
keyLight.position.set(-9, 18, 9);
keyLight.castShadow = true;
keyLight.shadow.mapSize.set(2048, 2048);
keyLight.shadow.camera.left = -18; keyLight.shadow.camera.right = 18;
keyLight.shadow.camera.top = 18; keyLight.shadow.camera.bottom = -18;
keyLight.shadow.camera.near = 1; keyLight.shadow.camera.far = 60;
keyLight.shadow.bias = -0.0006;
keyLight.shadow.normalBias = 0.025;
scene.add(keyLight);
const rimLight = new THREE.DirectionalLight(0x86a8ff, 0.75);
rimLight.position.set(6, 9, -14);
scene.add(rimLight);

const FIRE_LIGHTS = [];
for (let i = 0; i < 5; i++) {
  const l = new THREE.PointLight(0xff8a2a, 0, 7.5, 1.6);
  l.position.set(0, -50, 0);
  scene.add(l);
  FIRE_LIGHTS.push(l);
}
const zapLight = new THREE.PointLight(0x9ff6ff, 0, 16, 1.3);
zapLight.position.set(0, -50, 0);
scene.add(zapLight);
const boltLight = new THREE.PointLight(0xe8fbff, 0, 12, 1.4);
boltLight.position.set(0, -50, 0);
scene.add(boltLight);
// Lights for skills (flame streams, spears): a fixed set so the shader programs never change, handed out each draw.
const SKILL_LIGHTS = [];
for (let i = 0; i < 4; i++) {
  const l = new THREE.PointLight(0xffffff, 0, 6, 1.5);
  l.position.set(0, -50, 0);
  scene.add(l);
  SKILL_LIGHTS.push(l);
}
let skillLightN = 0;
function skillLight(x, y, z, r, g, b, intensity, distance) {
  if (skillLightN >= SKILL_LIGHTS.length || intensity <= 0.01) return;
  const l = SKILL_LIGHTS[skillLightN++];
  l.position.set(x, y, z);
  l.color.setRGB(r, g, b);
  l.intensity = intensity;
  l.distance = distance;
}

const world = new THREE.Group();
scene.add(world);

// ---------------------------------------------------------------------------------------------------------------
// Procedural textures (seeded, so the same every load)
// ---------------------------------------------------------------------------------------------------------------

function canvasTexture(size, seed, paint) {
  const c = document.createElement('canvas');
  c.width = c.height = size;
  const g = c.getContext('2d');
  paint(g, size, seeded(seed));
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.anisotropy = 4;
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  return tex;
}
function speckle(g, s, r, n, colors, min, max) {
  for (let i = 0; i < n; i++) {
    g.fillStyle = colors[Math.floor(r() * colors.length)];
    g.globalAlpha = 0.15 + r() * 0.35;
    const w = min + r() * (max - min);
    g.beginPath();
    g.ellipse(r() * s, r() * s, w, w * (0.5 + r() * 0.6), r() * Math.PI, 0, Math.PI * 2);
    g.fill();
  }
  g.globalAlpha = 1;
}
const TEX = {};
function buildTextures(theme) {
  for (const k of Object.keys(TEX)) TEX[k].dispose();
  const { floor, grass, wall } = theme;
  TEX.floor = canvasTexture(256, 11, (g, s, r) => {
    g.fillStyle = floor.base; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 260, floor.spots, 4, 22);
    FLOOR_CUTS[floor.cut](g, s, r, floor);
    const grd = g.createRadialGradient(s / 2, s / 2, s * 0.25, s / 2, s / 2, s * 0.75);
    grd.addColorStop(0, 'rgba(0,0,0,0)'); grd.addColorStop(1, floor.edge);
    g.fillStyle = grd; g.fillRect(0, 0, s, s);
  });
  TEX.grass = canvasTexture(256, 23, (g, s, r) => {
    g.fillStyle = grass.base; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 160, grass.spots, 6, 26);
    for (let i = 0; i < 520; i++) {
      const x = r() * s, y = r() * s, l = 5 + r() * 9;
      g.strokeStyle = grass.blades[Math.floor(r() * 4)];
      g.globalAlpha = 0.55; g.lineWidth = 1.5;
      g.beginPath(); g.moveTo(x, y); g.lineTo(x + (r() - 0.5) * 4, y - l); g.stroke();
    }
    g.globalAlpha = 1;
  });
  TEX.ash = canvasTexture(256, 37, (g, s, r) => {
    g.fillStyle = '#5a524b'; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 220, ['#4a433e', '#6a615a', '#3f3834', '#746a62'], 5, 26);
    speckle(g, s, r, 120, ['#958a80', '#a59a8f', '#2e2825'], 1, 3);
    g.strokeStyle = 'rgba(30,22,18,0.6)'; g.lineWidth = 2;
    for (let i = 0; i < 6; i++) { g.beginPath(); let x = r() * s, y = r() * s; g.moveTo(x, y); for (let k = 0; k < 4; k++) { x += (r() - 0.5) * 60; y += (r() - 0.5) * 60; g.lineTo(x, y); } g.stroke(); }
  });
  TEX.bed = canvasTexture(128, 41, (g, s, r) => {
    g.fillStyle = '#2b5d66'; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 120, ['#24505a', '#356d73', '#3e7a7a', '#1f4650'], 3, 14);
  });
  TEX.wall = canvasTexture(256, 53, (g, s, r) => {
    g.fillStyle = wall.base; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 160, wall.spots, 2, 9);
    if (!wall.tint) return; // plain carved stone
    const rows = 4, bh = s / rows;
    for (let y = 0; y < rows; y++) {
      const off = (y % 2) * s / 4;
      for (let x = -1; x < 3; x++) {
        const bx = x * s / 2 + off, shade = (105 + Math.floor(r() * 34)) * wall.bright;
        g.fillStyle = `rgb(${wall.tint.map((d) => Math.round(shade + d)).join(',')})`;
        g.fillRect(bx + 3, y * bh + 3, s / 2 - 6, bh - 6);
      }
    }
    speckle(g, s, r, 160, wall.spots, 2, 9);
    g.strokeStyle = 'rgba(30,32,42,0.75)'; g.lineWidth = 4;
    for (let y = 0; y <= rows; y++) { g.beginPath(); g.moveTo(0, y * bh); g.lineTo(s, y * bh); g.stroke(); }
    for (let y = 0; y < rows; y++) { const off = (y % 2) * s / 4; for (let x = 0; x < 3; x++) { g.beginPath(); g.moveTo(x * s / 2 + off, y * bh); g.lineTo(x * s / 2 + off, (y + 1) * bh); g.stroke(); } }
  });
  TEX.wood = canvasTexture(256, 61, (g, s, r) => {
    g.fillStyle = '#a36d3b'; g.fillRect(0, 0, s, s);
    const planks = 5, pw = s / planks;
    for (let i = 0; i < planks; i++) {
      const shade = 0.85 + r() * 0.25;
      g.fillStyle = `rgb(${Math.floor(170 * shade)},${Math.floor(112 * shade)},${Math.floor(60 * shade)})`;
      g.fillRect(i * pw + 2, 0, pw - 4, s);
      g.strokeStyle = 'rgba(90,50,20,0.35)'; g.lineWidth = 1.5;
      for (let k = 0; k < 5; k++) { const x = i * pw + 6 + r() * (pw - 12); g.beginPath(); g.moveTo(x, 0); g.bezierCurveTo(x + 4, s * 0.3, x - 4, s * 0.6, x + 2, s); g.stroke(); }
    }
    g.fillStyle = '#5e3a1c';
    g.fillRect(0, 0, s, 22); g.fillRect(0, s - 22, s, 22); g.fillRect(0, 0, 22, s); g.fillRect(s - 22, 0, 22, s);
    g.strokeStyle = '#5e3a1c'; g.lineWidth = 18; g.beginPath(); g.moveTo(14, 14); g.lineTo(s - 14, s - 14); g.stroke();
    g.fillStyle = '#c9c2b0';
    for (const [x, y] of [[11, 11], [s - 11, 11], [11, s - 11], [s - 11, s - 11]]) { g.beginPath(); g.arc(x, y, 4, 0, Math.PI * 2); g.fill(); }
  });
  TEX.rubble = canvasTexture(256, 83, (g, s, r) => {
    g.fillStyle = '#7d7266'; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 220, ['#6a5f54', '#8e8376', '#5a5047', '#9a8f80'], 4, 20);
    for (let i = 0; i < 26; i++) { // broken stones
      g.fillStyle = ['#8f8a84', '#a19b93', '#6f6a64'][Math.floor(r() * 3)];
      g.beginPath(); const x = r() * s, y = r() * s, w = 8 + r() * 18;
      g.moveTo(x, y); for (let k = 1; k < 6; k++) g.lineTo(x + Math.cos(k * 1.2) * w * (0.6 + r() * 0.5), y + Math.sin(k * 1.2) * w * (0.6 + r() * 0.5)); g.fill();
    }
    for (let i = 0; i < 9; i++) { // plank splinters
      g.save(); g.translate(r() * s, r() * s); g.rotate(r() * Math.PI);
      g.fillStyle = ['#7a4e2a', '#5e3a1c', '#3a2618'][Math.floor(r() * 3)]; g.fillRect(-22, -4, 44, 8); g.restore();
    }
  });
  TEX.stone = canvasTexture(128, 71, (g, s, r) => {
    g.fillStyle = '#6a6460'; g.fillRect(0, 0, s, s);
    speckle(g, s, r, 120, ['#57514d', '#7d7671', '#625c58'], 3, 12);
  });
}

// ---------------------------------------------------------------------------------------------------------------
// Geometry helpers
// ---------------------------------------------------------------------------------------------------------------

function roundedRectShape(size, r) {
  const h = size / 2;
  const sh = new THREE.Shape();
  sh.moveTo(-h + r, -h); sh.lineTo(h - r, -h); sh.quadraticCurveTo(h, -h, h, -h + r);
  sh.lineTo(h, h - r); sh.quadraticCurveTo(h, h, h - r, h); sh.lineTo(-h + r, h);
  sh.quadraticCurveTo(-h, h, -h, h - r); sh.lineTo(-h, -h + r); sh.quadraticCurveTo(-h, -h, -h + r, -h);
  return sh;
}
// Rounded block whose top sits at y = 0 (bottom at -height), box-projected UVs.
function roundedBlock(size, height, radius, bevel) {
  const g = new THREE.ExtrudeGeometry(roundedRectShape(size - bevel * 2, radius), {
    depth: Math.max(0.001, height - bevel * 2), bevelEnabled: bevel > 0, bevelThickness: bevel, bevelSize: bevel,
    bevelSegments: 2, curveSegments: 3,
  });
  g.rotateX(-Math.PI / 2);
  g.translate(0, -(height - bevel), 0);
  const p = g.attributes.position, n = g.attributes.normal, uv = g.attributes.uv;
  for (let i = 0; i < p.count; i++) {
    const ax = Math.abs(n.getX(i)), ay = Math.abs(n.getY(i)), az = Math.abs(n.getZ(i));
    if (ay >= ax && ay >= az) uv.setXY(i, p.getX(i) / size + 0.5, p.getZ(i) / size + 0.5);
    else if (ax >= az) uv.setXY(i, p.getZ(i) / size + 0.5, (p.getY(i) + height) / height);
    else uv.setXY(i, p.getX(i) / size + 0.5, (p.getY(i) + height) / height);
  }
  return g;
}
function tuftGeometry({ root, tip }) {
  const pos = [], col = [];
  const blades = 6;
  for (let b = 0; b < blades; b++) {
    const a = (b / blades) * Math.PI * 2 + (b % 2) * 0.4;
    const ca = Math.cos(a), sa = Math.sin(a);
    const lean = 0.05 + (b % 3) * 0.02, hgt = 0.16 + (b % 3) * 0.05, wdt = 0.028;
    const bx = ca * 0.02, bz = sa * 0.02;
    pos.push(bx - sa * wdt, 0, bz + ca * wdt, bx + sa * wdt, 0, bz - ca * wdt, bx + ca * lean, hgt, bz + sa * lean);
    col.push(...root, ...root, ...tip);
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  g.setAttribute('color', new THREE.Float32BufferAttribute(col, 3));
  g.computeVertexNormals();
  return g;
}

// A pit (elem-0.7): a broken stone lip around a ragged mouth (the cell's own ground, so it carries an outer skirt
// like a tile) and a shaft of rock facets that goes from lit earth to black within a man's height.
const PIT_DEPTH = 1.45;
const ABYSS_DEPTH = 8; // how far a body drops in sight where pits are open space
function pitGeometry(seed) {
  const n = 30, hs = 0.4925;
  const dir = (j) => { const a = (j / n) * Math.PI * 2; return [Math.cos(a), Math.sin(a)]; };
  const mouth = (j) => { // ragged rounded square
    const [c, s] = dir(j), sq = 0.43 / Math.pow(c ** 4 + s ** 4, 0.25);
    return sq * (0.88 + 0.13 * h3(seed, j % n, 1));
  };
  const border = (j) => { const [c, s] = dir(j); return hs / Math.max(Math.abs(c), Math.abs(s)); };
  const at = (j, r, y) => { const [c, s] = dir(j); return [c * r, y, s * r]; };
  const lip = [], lipCol = [], shaft = [], shaftCol = [];
  const tri = (pos, a, b, c) => pos.push(...a, ...b, ...c);
  const quad = (pos, a, b, c, d) => { tri(pos, a, b, c); tri(pos, a, c, d); };
  const tint = (col, r, g, b, k = 6) => { for (let i = 0; i < k; i++) col.push(r, g, b); };
  const crest = (j) => lerp(border(j), mouth(j), 0.5);
  const crestY = (j) => 0.015 + 0.06 * h3(seed, j % n, 2);
  for (let j = 0; j < n; j++) {
    const v = 0.72 + 0.5 * h3(seed, j, 3);
    quad(lip, at(j, border(j), 0), at(j + 1, border(j + 1), 0), at(j + 1, crest(j + 1), crestY(j + 1)), at(j, crest(j), crestY(j)));
    tint(lipCol, 0.4 * v, 0.355 * v, 0.29 * v);
    quad(lip, at(j, crest(j), crestY(j)), at(j + 1, crest(j + 1), crestY(j + 1)), at(j + 1, mouth(j + 1), -0.05), at(j, mouth(j), -0.05));
    tint(lipCol, 0.2 * v, 0.17 * v, 0.13 * v);
    quad(lip, at(j, border(j), -TILE_H), at(j + 1, border(j + 1), -TILE_H), at(j + 1, border(j + 1), 0), at(j, border(j), 0));
    tint(lipCol, 0.13, 0.11, 0.09);
  }
  // shaft: rings of rock facets, shaded here (the side facing the key light is lit) and lost in the dark below
  const ys = [-0.05, -0.17, -0.34, -0.58, -0.9, -PIT_DEPTH], mul = [1, 0.95, 0.99, 0.9, 0.94, 0.85];
  const rr = (j, q) => mouth(j) * mul[q] * (q ? 0.95 + 0.1 * h3(seed, j % n, 10 + q) : 1);
  for (let q = 0; q + 1 < ys.length; q++) {
    for (let j = 0; j < n; j++) {
      quad(shaft, at(j, rr(j, q), ys[q]), at(j, rr(j, q + 1), ys[q + 1]), at(j + 1, rr(j + 1, q + 1), ys[q + 1]), at(j + 1, rr(j + 1, q), ys[q]));
      const [c, s] = dir(j + 0.5);
      const lit = 0.45 + 0.55 * sat(0.5 + 0.62 * c - 0.62 * s); // the wall across from the light (which comes from -x, +z)
      const shade = (y) => Math.exp((y + 0.05) * 7.5) * lit * (0.75 + 0.5 * h3(seed, j, 20 + q));
      const a = shade(ys[q]), b = shade(ys[q + 1]);
      const put = (v) => shaftCol.push(0.2 * v, 0.145 * v, 0.105 * v);
      put(a); put(b); put(b); put(a); put(b); put(a);
    }
  }
  for (let j = 0; j < n; j++) { tri(shaft, at(j, rr(j, 5), -PIT_DEPTH), [0, -PIT_DEPTH, 0], at(j + 1, rr(j + 1, 5), -PIT_DEPTH)); for (let i = 0; i < 3; i++) shaftCol.push(0.001, 0.001, 0.002); }
  const make = (pos, col) => {
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    g.setAttribute('color', new THREE.Float32BufferAttribute(col, 3));
    g.computeVertexNormals();
    return g;
  };
  return { lip: make(lip, lipCol), shaft: make(shaft, shaftCol), mouth };
}

// ---------------------------------------------------------------------------------------------------------------
// GLSL
// ---------------------------------------------------------------------------------------------------------------

const GLSL_NOISE = /* glsl */`
float h21(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
float vnoise(vec2 p) {
  vec2 i = floor(p); vec2 f = fract(p); vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(h21(i), h21(i + vec2(1.0, 0.0)), u.x), mix(h21(i + vec2(0.0, 1.0)), h21(i + vec2(1.0, 1.0)), u.x), u.y);
}
float fbm(vec2 p) { float s = 0.0; float a = 0.5; for (int i = 0; i < 4; i++) { s += a * vnoise(p); p = p * 2.03 + 17.1; a *= 0.5; } return s; }
`;

// Camera-facing particles. aPar = (size, kind, rot/seed, stretch); aVel orients streaks along screen-space velocity.
const SPRITE_VS = /* glsl */`
attribute vec3 aPos; attribute vec4 aCol; attribute vec4 aPar; attribute vec3 aVel;
varying vec2 vUv; varying vec4 vCol; varying float vKind; varying float vSeed;
void main() {
  vUv = uv; vCol = aCol; vKind = aPar.y; vSeed = aPar.z;
  vec4 mv = viewMatrix * vec4(aPos, 1.0);
  vec2 dir = vec2(cos(aPar.z), sin(aPar.z));
  vec3 vv = (viewMatrix * vec4(aVel, 0.0)).xyz;
  if (dot(vv.xy, vv.xy) > 1e-6) dir = normalize(vv.xy);
  vec2 p = position.xy; p.y *= aPar.w;
  vec2 q = vec2(p.x * dir.y + p.y * dir.x, -p.x * dir.x + p.y * dir.y);
  mv.xy += q * aPar.x;
  gl_Position = projectionMatrix * mv;
}`;
const SPRITE_FS = /* glsl */`
varying vec2 vUv; varying vec4 vCol; varying float vKind; varying float vSeed;
${GLSL_NOISE}
void main() {
  vec2 p = vUv * 2.0 - 1.0; float r = length(p); float a = 0.0; vec3 col = vCol.rgb;
  if (vKind < 0.5) { a = exp(-r * r * 4.5); }
  else if (vKind < 1.5) { a = exp(-r * r * 6.0); col = mix(col, vec3(1.0), exp(-r * r * 28.0) * 0.7); }
  else if (vKind < 2.5) { float n = fbm(p * 1.7 + vSeed * 7.0); a = smoothstep(1.0, 0.25, r + (n - 0.5) * 0.75); a *= 0.5 + 0.65 * n; }
  else if (vKind < 3.5) { float ax = abs(p.x); float ay = abs(p.y); a = max(exp(-ax * 15.0) * exp(-ay * 2.4), exp(-ay * 15.0) * exp(-ax * 2.4)) + exp(-r * r * 10.0); }
  else if (vKind < 4.5) { a = smoothstep(1.0, 0.72, r); col = mix(col, vec3(1.0), smoothstep(0.5, 0.0, length(p - vec2(-0.3, 0.35))) * 0.85); }
  else { a = smoothstep(0.17, 0.0, abs(r - 0.8)); }
  a *= vCol.a;
  if (a < 0.004) discard;
  gl_FragColor = vec4(col, a);
}`;

// Flat ground decals. aPar = (kind, p1, p2, rotation).
const DECAL_VS = /* glsl */`
attribute vec3 aPos; attribute vec2 aSize; attribute vec4 aCol; attribute vec4 aPar;
varying vec2 vUv; varying vec4 vCol; varying vec4 vPar; varying vec3 vWorld;
void main() {
  vUv = uv; vCol = aCol; vPar = aPar;
  float c = cos(aPar.w); float s = sin(aPar.w);
  vec2 l = vec2(position.x * aSize.x, position.z * aSize.y);
  l = vec2(l.x * c - l.y * s, l.x * s + l.y * c);
  vec3 w = aPos + vec3(l.x, 0.0, l.y);
  vWorld = w;
  gl_Position = projectionMatrix * viewMatrix * vec4(w, 1.0);
}`;
const DECAL_FS = /* glsl */`
uniform float uTime; uniform sampler2D uLand; uniform vec3 uLandSize;
varying vec2 vUv; varying vec4 vCol; varying vec4 vPar; varying vec3 vWorld;
${GLSL_NOISE}
void main() {
  vec2 p = vUv * 2.0 - 1.0; float r = length(p); float k = vPar.x; float a = 0.0; vec3 col = vCol.rgb;
  if (k < 0.5) { a = exp(-r * r * 3.2) * smoothstep(1.0, 0.65, r); }
  else if (k < 1.5) { float th = vPar.y; a = smoothstep(th, th * 0.3, abs(r - (1.0 - th))); }
  else if (k < 2.5) {
    float ring = smoothstep(0.075, 0.02, abs(r - 0.9));
    float ang = atan(p.y, p.x) + vPar.z;
    float dash = step(0.45, fract(ang / 6.2831853 * 10.0));
    float closing = smoothstep(0.06, 0.0, abs(r - mix(0.9, 0.06, vPar.y)));
    float fill = step(r, 0.9) * (0.08 + 0.22 * vPar.y * vPar.y);
    float cross = (smoothstep(0.03, 0.0, abs(p.x)) + smoothstep(0.03, 0.0, abs(p.y))) * step(r, 0.3) * 0.8;
    a = ring * (0.45 + 0.55 * dash) + closing * 0.95 + fill + cross;
  }
  else if (k < 3.5) {
    float st = floor(uTime * 22.0 + vPar.z * 5.0);
    vec2 w = vWorld.xz * 2.4;
    float n1 = vnoise(w + vec2(st * 1.37, st * 2.11));
    float n2 = vnoise(w * 1.9 + vec2(-st * 0.71, st * 1.53) + 9.0);
    float l1 = 1.0 - smoothstep(0.0, 0.06, abs(n1 - 0.5));
    float l2 = (1.0 - smoothstep(0.0, 0.045, abs(n2 - 0.5))) * 0.85;
    float lines = max(l1, l2);
    float core = max(1.0 - smoothstep(0.0, 0.018, abs(n1 - 0.5)), 1.0 - smoothstep(0.0, 0.014, abs(n2 - 0.5)));
    float edge = smoothstep(1.0, 0.9, max(abs(p.x), abs(p.y)));
    float base = 0.09 + 0.05 * sin(uTime * 41.0 + vPar.z * 13.0);
    col = mix(col, vec3(0.75, 1.0, 1.0), lines);
    col = mix(col, vec3(1.0), core);
    a = (base + lines * 0.9 + core * 0.8) * edge;
  }
  else if (k < 4.5) {
    float m = max(abs(p.x), abs(p.y));
    float border = smoothstep(0.72, 0.84, m) * smoothstep(1.0, 0.92, m);
    float stripes = step(0.5, fract((vWorld.x + vWorld.z) * 2.0 - uTime * 0.7));
    a = border + stripes * step(m, 0.9) * 0.34;
  }
  else if (k < 5.5) { float m = max(abs(p.x), abs(p.y)); a = smoothstep(1.0, 0.78, m); }
  else if (k < 6.5) { float n = fbm(p * 1.8 + vPar.z * 5.0); a = smoothstep(1.0, 0.3, r + (n - 0.5) * 0.7); }
  else if (k < 7.5) { float tri = step(abs(p.x) * 1.25 + p.y * 0.9, 0.55) * step(-0.75, p.y); a = tri; }
  else if (k < 8.5) {
    float ang = fract(atan(p.x, p.y) / 6.2831853 + 1.0);
    float ring = smoothstep(0.15, 0.07, abs(r - 0.84));
    a = ring * (ang < vPar.y ? 1.0 : 0.2);
  }
  else if (k < 9.5) { a = smoothstep(1.0, 0.15, r); }
  else if (k < 10.5) {
    // frozen lake: a pale sheet with cracks that line up across cells; p1 = melt 0..1 (darker, holes open up)
    vec2 w = vWorld.xz;
    float m = max(abs(p.x), abs(p.y));
    float n = fbm(w * 1.6 + 3.7);
    float c1 = vnoise(w * 3.1 + 7.0), c2 = vnoise(w * 6.3 - 3.0);
    float crack = (1.0 - smoothstep(0.0, 0.04, abs(c1 - 0.5))) * 0.85 + (1.0 - smoothstep(0.0, 0.028, abs(c2 - 0.5))) * 0.5;
    float melt = vPar.y;
    float hole = smoothstep(0.78 - melt * 0.55, 0.84 - melt * 0.55, n) * melt;
    col = mix(vec3(0.74, 0.89, 0.98), vec3(0.95, 0.99, 1.0), n);
    col = mix(col, vec3(0.38, 0.62, 0.82), clamp(crack, 0.0, 1.0) * 0.75 * (1.0 - melt * 0.5));
    col += pow(max(0.0, vnoise(w * 2.2 + 3.1) - 0.55) * 2.2, 2.0) * 0.3;
    col = mix(col, vec3(0.32, 0.55, 0.75), melt * 0.55);
    a = smoothstep(1.0, 0.97, m) * (0.96 - hole * 0.96) * (0.88 + 0.12 * n);
  }
  else if (k < 11.5) {
    // frost on the ground: feathery white crystals, ragged at the edge; p1 = melt
    vec2 w = vWorld.xz;
    float n = fbm(w * 2.6 + vPar.z);
    float f = vnoise(w * 9.0 + vPar.z * 2.0);
    float m = max(abs(p.x), abs(p.y));
    col = mix(vec3(0.72, 0.88, 1.0), vec3(1.0), f);
    col = mix(col, vec3(0.4, 0.6, 0.78), vPar.y * 0.6);
    a = smoothstep(1.0, 0.7, m + (n - 0.5) * 0.55) * (0.55 + 0.45 * f) * (1.0 - vPar.y * 0.55);
  }
  if (uLandSize.z > 0.5) {
    vec2 q = vWorld.xz / uLandSize.xy + 0.5;
    if (min(q.x, q.y) < 0.0 || max(q.x, q.y) > 1.0 || texture2D(uLand, q).r < 0.5) a *= 0.16;
  }
  a *= vCol.a;
  if (a < 0.004) discard;
  gl_FragColor = vec4(col, a);
}`;

// Flames: camera-facing quads anchored at their base. aPar = (seed, stage 1..3 continuous, amplitude).
const FLAME_VS = /* glsl */`
uniform float uTime;
attribute vec3 aPos; attribute vec2 aDim; attribute vec3 aPar;
varying vec2 vUv; varying vec3 vPar;
void main() {
  vUv = uv; vPar = aPar;
  vec4 mv = viewMatrix * vec4(aPos, 1.0);
  float fl = 0.86 + 0.12 * sin(uTime * 11.0 + aPar.x * 31.0) + 0.07 * sin(uTime * 23.0 + aPar.x * 7.0);
  mv.xy += vec2(position.x * aDim.x, (position.y + 0.5) * aDim.y * fl);
  gl_Position = projectionMatrix * mv;
}`;
const FLAME_FS = /* glsl */`
uniform float uTime;
varying vec2 vUv; varying vec3 vPar;
${GLSL_NOISE}
void main() {
  vec2 uv = vUv; float seed = vPar.x; float st = vPar.y;
  float x = (uv.x - 0.5) * 2.0;
  float y = uv.y;
  float n1 = fbm(vec2(x * 1.3 + seed * 13.0, y * 1.9 - uTime * 2.6 + seed * 7.0));
  float n2 = vnoise(vec2(x * 3.2 - seed * 3.0, y * 3.4 - uTime * 4.6));
  x += (n1 - 0.5) * 0.9 * y;
  float prof = 1.9 * pow(y + 0.015, 0.5) * pow(max(1.0 - y, 0.0), 1.25);
  float s = 1.0 - abs(x) / max(prof, 1e-3);
  s -= (n2 - 0.35) * 0.75 * smoothstep(0.15, 0.9, y);
  s *= smoothstep(0.0, 0.06, y);
  float a = smoothstep(0.0, 0.22, s);
  float core = smoothstep(0.35, 0.85, s) * (1.0 - y * 0.75);
  float s2 = clamp(st - 1.0, 0.0, 1.0); float s3 = clamp(st - 2.0, 0.0, 1.0);
  vec3 outer = mix(mix(vec3(1.0, 0.42, 0.05), vec3(0.86, 0.17, 0.03), s2), vec3(0.42, 0.06, 0.03), s3);
  vec3 mid = mix(mix(vec3(1.0, 0.72, 0.16), vec3(1.0, 0.5, 0.07), s2), vec3(0.78, 0.2, 0.05), s3);
  vec3 hot = mix(mix(vec3(1.0, 0.97, 0.7), vec3(1.0, 0.88, 0.45), s2), vec3(1.0, 0.5, 0.16), s3);
  vec3 col = mix(outer, mid, smoothstep(0.1, 0.5, s));
  col = mix(col, hot, core);
  a *= vPar.z;
  if (a < 0.004) discard;
  // premultiplied: the dark-red rim covers what is behind it, the core adds light on top
  gl_FragColor = vec4(col * a, a * (0.9 - 0.55 * core));
}`;

// Streams (flame spray, water jet): a camera-facing ribbon from A to B that widens from w0 to w1, textured with
// noise scrolling away from the mouth. aW = (w0, w1, width curve power, -), aPar = (seed, alpha, mode 0 fire /
// 1 water, distance of A from the mouth in cells).
const STREAM_VS = /* glsl */`
attribute vec3 aA; attribute vec3 aB; attribute vec4 aW; attribute vec4 aPar;
varying vec2 vUv; varying vec4 vPar; varying float vLen;
void main() {
  float u = position.y + 0.5;
  vec3 axis = aB - aA;
  vec3 p = aA + axis * u;
  vec3 side = normalize(cross(axis, cameraPosition - p) + vec3(1e-5, 0.0, 0.0));
  p += side * position.x * mix(aW.x, aW.y, pow(u, aW.z));
  vUv = vec2(position.x + 0.5, u); vPar = aPar; vLen = length(axis);
  gl_Position = projectionMatrix * viewMatrix * vec4(p, 1.0);
}`;
const STREAM_FS = /* glsl */`
uniform float uTime;
varying vec2 vUv; varying vec4 vPar; varying float vLen;
${GLSL_NOISE}
void main() {
  float u = vUv.y; float x = vUv.x * 2.0 - 1.0;
  float s = u * vLen + vPar.w;
  float seed = vPar.x;
  float a; vec3 col;
  if (vPar.z < 0.5) {
    float n1 = fbm(vec2(s * 1.25 - uTime * 9.0, x * 1.1 + seed * 7.0));
    float n2 = vnoise(vec2(s * 3.1 - uTime * 15.0, x * 2.6 - seed * 3.0));
    float xx = x + (n1 - 0.5) * 1.0 * u;
    float body = 1.0 - abs(xx);
    body -= (n2 - 0.35) * 0.95 * smoothstep(0.25, 1.0, u);
    body *= smoothstep(0.0, 0.06, u) * (1.0 - smoothstep(0.72, 1.0, u + (n1 - 0.5) * 0.4));
    a = smoothstep(0.0, 0.28, body);
    float core = smoothstep(0.32, 0.85, body) * (1.0 - 0.65 * u);
    vec3 outer = mix(vec3(1.0, 0.42, 0.05), vec3(0.62, 0.1, 0.03), smoothstep(0.35, 1.0, u));
    vec3 mid = mix(vec3(1.0, 0.76, 0.22), vec3(1.0, 0.42, 0.07), u);
    col = mix(outer, mid, smoothstep(0.08, 0.5, body));
    col = mix(col, vec3(1.0, 0.97, 0.8), core);
    a *= vPar.y;
    if (a < 0.004) discard;
    gl_FragColor = vec4(col * a, a * (0.92 - 0.5 * core));
  } else if (vPar.z > 1.5) {
    // freezing ray: pale, glinting, mostly see-through
    float n1 = vnoise(vec2(s * 2.2 - uTime * 16.0, x * 4.0 + seed));
    float n2 = vnoise(vec2(s * 5.0 - uTime * 24.0, x * 7.0 - seed));
    float body = 1.0 - abs(x);
    a = smoothstep(0.0, 0.55, body) * smoothstep(0.0, 0.05, u) * (1.0 - smoothstep(0.88, 1.0, u));
    float glint = smoothstep(0.72, 0.95, n1) + smoothstep(0.8, 0.97, n2) * 0.8;
    col = mix(vec3(0.5, 0.82, 1.0), vec3(1.0), clamp(smoothstep(0.45, 1.0, body) * 0.7 + glint * 0.6, 0.0, 1.0));
    a *= (0.5 + 0.5 * body) * vPar.y;
    if (a < 0.004) discard;
    gl_FragColor = vec4(col * a, a * 0.55);
  } else {
    float n1 = vnoise(vec2(s * 1.2 - uTime * 11.0, x * 3.0 + seed * 5.0));
    float n2 = vnoise(vec2(s * 4.2 - uTime * 17.0, x * 6.5 - seed));
    float wob = (vnoise(vec2(s * 2.4 - uTime * 13.0, seed * 3.0)) - 0.5) * 0.45 * smoothstep(0.2, 1.0, u);
    float body = 1.0 - abs(x) - wob * sign(x);
    a = smoothstep(0.0, 0.3, body) * smoothstep(0.0, 0.05, u) * (1.0 - smoothstep(0.86, 1.0, u + (n1 - 0.5) * 0.2));
    float streak = smoothstep(0.55, 0.85, n1) * 0.7 + smoothstep(0.62, 0.9, n2) * 0.55;
    float core = smoothstep(0.5, 0.95, body);
    col = mix(vec3(0.1, 0.38, 0.82), vec3(0.5, 0.82, 1.0), smoothstep(0.1, 0.65, body));
    col = mix(col, vec3(0.96, 0.99, 1.0), clamp(core * 0.55 + streak * (0.35 + 0.65 * body), 0.0, 1.0));
    a *= (0.7 + 0.3 * core) * vPar.y;
    if (a < 0.004) discard;
    gl_FragColor = vec4(col * a, a);
  }
}`;

// Tornado funnel: an open cone (radius bottom -> top over the height) with noise bands rotating around it, the
// rim more opaque so it reads as a volume. aDim = (top radius, height, bottom radius, sway), aPar = (kind 0 dust /
// 1 fire / 2 water, alpha, seed, spin).
const TORNADO_VS = /* glsl */`
uniform float uTime;
attribute vec3 aPos; attribute vec4 aDim; attribute vec4 aPar;
varying vec2 vUv; varying vec4 vPar; varying float vRim;
void main() {
  vUv = uv; vPar = aPar;
  float y = position.y;
  float r = mix(aDim.z, aDim.x, pow(y, 1.35));
  vec3 p = vec3(position.x * r, y * aDim.y, position.z * r);
  p.x += sin(uTime * 2.3 + aPar.z + y * 2.5) * aDim.w * y;
  p.z += cos(uTime * 1.9 + aPar.z * 1.3 + y * 2.0) * aDim.w * y;
  vec3 wp = aPos + p;
  vec3 n = normalize(vec3(position.x, 0.2, position.z));
  vRim = 1.0 - abs(dot(n, normalize(cameraPosition - wp)));
  gl_Position = projectionMatrix * viewMatrix * vec4(wp, 1.0);
}`;
const TORNADO_FS = /* glsl */`
uniform float uTime;
varying vec2 vUv; varying vec4 vPar; varying float vRim;
${GLSL_NOISE}
void main() {
  float y = vUv.y, seed = vPar.z;
  float th = vUv.x * 6.2831853 - uTime * vPar.w;
  float n = fbm(vec2(cos(th) * 1.6 + y * 2.4, sin(th) * 1.6 - uTime * 1.3 + seed));
  float n2 = vnoise(vec2(cos(th * 2.0) * 2.5 + y * 6.0, sin(th * 2.0) * 2.5 - uTime * 2.0 + seed * 2.0));
  float band = smoothstep(0.3, 0.62, n) * (0.55 + 0.45 * n2);
  float a = min(1.0, 0.2 + 1.3 * band) * (0.35 + 0.65 * vRim) * smoothstep(0.0, 0.1, y) * (1.0 - smoothstep(0.8, 1.0, y)) * vPar.y;
  vec3 col; float keep;
  if (vPar.x < 0.5) { col = mix(vec3(0.42, 0.4, 0.37), vec3(0.98, 0.98, 0.96), band * 0.7 + n2 * 0.4); keep = 0.92; }
  else if (vPar.x < 1.5) { col = mix(vec3(0.95, 0.3, 0.04), vec3(1.0, 0.88, 0.45), band * n2 + 0.2 * (1.0 - y)); keep = 0.55; a *= 1.25; }
  else if (vPar.x < 2.5) { col = mix(vec3(0.1, 0.4, 0.82), vec3(0.86, 0.96, 1.0), n2 * (0.5 + 0.5 * vRim)); keep = 0.85; }
  else if (vPar.x < 3.5) {
    // storm: dark violet with white flashes that flicker with the noise
    float fl = step(0.82, fract(sin(floor(uTime * 14.0) * 12.9898 + seed * 78.233) * 43758.5453));
    col = mix(vec3(0.3, 0.2, 0.62), vec3(0.9, 0.92, 1.0), clamp(n2 * 0.8 + fl * band, 0.0, 1.0));
    keep = 0.8; a *= 1.1;
  }
  else { col = mix(vec3(0.72, 0.95, 0.88), vec3(1.0), n2); keep = 0.5; a *= 0.55; }
  if (a < 0.004) discard;
  gl_FragColor = vec4(col * a, a * keep);
}`;

const WATER_VS = /* glsl */`
attribute vec3 aPos; attribute vec4 aPar;
varying vec2 vUv; varying vec3 vWorld; varying vec4 vPar;
void main() {
  vUv = uv; vPar = aPar;
  vec3 w = aPos + vec3(position.x, 0.0, position.z);
  vWorld = w;
  gl_Position = projectionMatrix * viewMatrix * vec4(w, 1.0);
}`;
const WATER_FS = /* glsl */`
uniform float uTime; uniform vec3 uTint[4];
varying vec2 vUv; varying vec3 vWorld; varying vec4 vPar;
${GLSL_NOISE}
float bit(float m, float b) { return mod(floor(m / b), 2.0); }
void main() {
  vec2 p = vUv * 2.0 - 1.0;  // x east, y north
  float mask = vPar.y;
  float nN = bit(mask, 1.0), nE = bit(mask, 2.0), nS = bit(mask, 4.0), nW = bit(mask, 8.0);
  vec2 w = vWorld.xz;
  float t = uTime;
  float n = fbm(w * 1.25 + vec2(t * 0.22, -t * 0.17));
  float c1 = vnoise(w * 3.1 + vec2(t * 0.5, t * 0.32) + n * 2.0);
  float caust = pow(1.0 - abs(c1 * 2.0 - 1.0), 6.0);
  float puddle = step(0.5, vPar.x);
  float a; vec3 col;
  // distance to edges that border dry land
  float dE = (1.0 - p.x) + nE * 9.0, dW = (p.x + 1.0) + nW * 9.0, dN = (1.0 - p.y) + nN * 9.0, dS = (p.y + 1.0) + nS * 9.0;
  float edge = min(min(dE, dW), min(dN, dS));
  if (puddle < 0.5) {
    col = mix(uTint[0], uTint[1], n);
    col += vec3(0.55, 0.85, 0.95) * caust * 0.35;
    float foam = (1.0 - smoothstep(0.04, 0.22 + 0.12 * n, edge)) * (0.55 + 0.45 * vnoise(w * 9.0 + t * 1.3));
    col = mix(col, vec3(0.86, 0.96, 1.0), foam * 0.75);
    a = 0.84 + foam * 0.12;
  } else {
    float wob = (vnoise(w * 4.0 + vPar.z * 3.0) - 0.5) * 0.35;
    float inside = smoothstep(0.1, 0.32, edge + wob);
    col = mix(uTint[2], uTint[3], n);
    col += vec3(0.7, 0.9, 1.0) * caust * 0.3;
    float rim = (1.0 - smoothstep(0.1, 0.45, edge + wob)) * inside;
    col = mix(col, vec3(0.85, 0.95, 1.0), rim * 0.5);
    a = inside * 0.74;
  }
  float spec = pow(max(0.0, vnoise(w * 5.0 + vec2(-t * 0.6, t * 0.4)) - 0.62) * 2.6, 3.0);
  col += vec3(1.0) * spec * 0.6;
  if (a < 0.004) discard;
  gl_FragColor = vec4(col, a);
}`;

const MAGMA_VS = /* glsl */`
varying vec3 vWorld; varying vec3 vN;
void main() {
  mat4 m = modelMatrix;
  #ifdef USE_INSTANCING
  m = m * instanceMatrix;
  #endif
  vec4 wp = m * vec4(position, 1.0);
  vWorld = wp.xyz; vN = normalize(mat3(m) * normal);
  gl_Position = projectionMatrix * viewMatrix * wp;
}`;
const MAGMA_FS = /* glsl */`
uniform float uTime;
varying vec3 vWorld; varying vec3 vN;
${GLSL_NOISE}
void main() {
  vec2 w = vWorld.xz;
  float t = uTime;
  float n = fbm(w * 1.1 + vec2(t * 0.11, t * 0.07));
  float n2 = fbm(w * 2.7 - vec2(t * 0.16, -t * 0.05) + n * 1.6);
  float crack = 1.0 - smoothstep(0.02, 0.13, abs(n2 - 0.5));
  float heat = smoothstep(0.35, 0.75, n) * 0.7 + crack * 0.9;
  vec3 crust = vec3(0.16, 0.05, 0.03);
  vec3 lava = mix(vec3(0.95, 0.22, 0.03), vec3(1.0, 0.62, 0.12), smoothstep(0.4, 0.8, n));
  vec3 col = mix(crust, lava, clamp(heat, 0.0, 1.0));
  col += vec3(1.0, 0.85, 0.45) * crack * smoothstep(0.55, 0.9, n) * 0.8;
  col *= 0.85 + 0.25 * sin(t * 2.2 + w.x * 0.7 + w.y * 0.5);
  float top = smoothstep(0.5, 0.9, vN.y);
  col = mix(col * vec3(0.55, 0.32, 0.25), col, top);
  gl_FragColor = vec4(col, 1.0);
}`;

const RIBBON_VS = /* glsl */`
attribute vec4 aCol; attribute float aSide;
varying vec4 vCol; varying float vSide;
void main() { vCol = aCol; vSide = aSide; gl_Position = projectionMatrix * viewMatrix * vec4(position, 1.0); }`;
const RIBBON_FS = /* glsl */`
varying vec4 vCol; varying float vSide;
void main() { float a = (1.0 - vSide * vSide) * vCol.a; a *= a; gl_FragColor = vec4(mix(vCol.rgb, vec3(1.0), (1.0 - abs(vSide)) * 0.35), a); }`;

// ---------------------------------------------------------------------------------------------------------------
// Instanced pools (filled from scratch every draw)
// ---------------------------------------------------------------------------------------------------------------

function instAttr(geo, name, max, size) {
  const a = new THREE.InstancedBufferAttribute(new Float32Array(max * size), size);
  a.setUsage(THREE.DynamicDrawUsage);
  geo.setAttribute(name, a);
  return a;
}
function flushAttr(a, n) {
  a.clearUpdateRanges();
  a.addUpdateRange(0, Math.max(1, n) * a.itemSize);
  a.needsUpdate = true;
}

class SpritePool {
  constructor(max, blending, order) {
    const base = new THREE.PlaneGeometry(1, 1);
    const g = new THREE.InstancedBufferGeometry();
    g.index = base.index;
    g.setAttribute('position', base.attributes.position);
    g.setAttribute('uv', base.attributes.uv);
    this.pos = instAttr(g, 'aPos', max, 3);
    this.col = instAttr(g, 'aCol', max, 4);
    this.par = instAttr(g, 'aPar', max, 4);
    this.vel = instAttr(g, 'aVel', max, 3);
    g.instanceCount = 0;
    const m = new THREE.ShaderMaterial({ vertexShader: SPRITE_VS, fragmentShader: SPRITE_FS, transparent: true, depthWrite: false, blending });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = order;
    this.geo = g; this.max = max; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  add(x, y, z, size, r, g, b, a, kind = 0, rot = 0, stretch = 1, vx = 0, vy = 0, vz = 0) {
    if (this.n >= this.max || a <= 0.002 || size <= 0) return;
    const i = this.n++;
    const P = this.pos.array, C = this.col.array, Q = this.par.array, V = this.vel.array;
    P[i * 3] = x; P[i * 3 + 1] = y; P[i * 3 + 2] = z;
    C[i * 4] = r; C[i * 4 + 1] = g; C[i * 4 + 2] = b; C[i * 4 + 3] = a;
    Q[i * 4] = size; Q[i * 4 + 1] = kind; Q[i * 4 + 2] = rot; Q[i * 4 + 3] = stretch;
    V[i * 3] = vx; V[i * 3 + 1] = vy; V[i * 3 + 2] = vz;
  }
  end() {
    this.geo.instanceCount = this.n;
    for (const a of [this.pos, this.col, this.par, this.vel]) flushAttr(a, this.n);
  }
}

class DecalPool {
  constructor(max, blending, order) {
    const base = new THREE.PlaneGeometry(1, 1).rotateX(-Math.PI / 2);
    const g = new THREE.InstancedBufferGeometry();
    g.index = base.index;
    g.setAttribute('position', base.attributes.position);
    g.setAttribute('uv', base.attributes.uv);
    this.pos = instAttr(g, 'aPos', max, 3);
    this.size = instAttr(g, 'aSize', max, 2);
    this.col = instAttr(g, 'aCol', max, 4);
    this.par = instAttr(g, 'aPar', max, 4);
    g.instanceCount = 0;
    const m = new THREE.ShaderMaterial({
      vertexShader: DECAL_VS, fragmentShader: DECAL_FS, uniforms: { uTime: U_TIME, uLand: U_LAND, uLandSize: U_LAND_SIZE },
      transparent: true, depthWrite: false, blending, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2,
    });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = order;
    this.geo = g; this.max = max; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  add(x, y, z, sx, sz, r, g, b, a, kind = 0, p1 = 0, p2 = 0, rot = 0) {
    if (this.n >= this.max || a <= 0.002) return;
    const i = this.n++;
    const P = this.pos.array, S = this.size.array, C = this.col.array, Q = this.par.array;
    P[i * 3] = x; P[i * 3 + 1] = y; P[i * 3 + 2] = z;
    S[i * 2] = sx; S[i * 2 + 1] = sz;
    C[i * 4] = r; C[i * 4 + 1] = g; C[i * 4 + 2] = b; C[i * 4 + 3] = a;
    Q[i * 4] = kind; Q[i * 4 + 1] = p1; Q[i * 4 + 2] = p2; Q[i * 4 + 3] = rot;
  }
  end() {
    this.geo.instanceCount = this.n;
    for (const a of [this.pos, this.size, this.col, this.par]) flushAttr(a, this.n);
  }
}

class FlamePool {
  constructor(max) {
    const base = new THREE.PlaneGeometry(1, 1);
    const g = new THREE.InstancedBufferGeometry();
    g.index = base.index;
    g.setAttribute('position', base.attributes.position);
    g.setAttribute('uv', base.attributes.uv);
    this.pos = instAttr(g, 'aPos', max, 3);
    this.dim = instAttr(g, 'aDim', max, 2);
    this.par = instAttr(g, 'aPar', max, 3);
    g.instanceCount = 0;
    const m = new THREE.ShaderMaterial({
      vertexShader: FLAME_VS, fragmentShader: FLAME_FS, uniforms: { uTime: U_TIME },
      transparent: true, depthWrite: false, blending: THREE.CustomBlending,
      blendSrc: THREE.OneFactor, blendDst: THREE.OneMinusSrcAlphaFactor, blendEquation: THREE.AddEquation,
    });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = 6;
    this.geo = g; this.max = max; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  add(x, y, z, w, h, seed, stage, amp) {
    if (this.n >= this.max || amp <= 0.01) return;
    const i = this.n++;
    this.pos.array.set([x, y, z], i * 3);
    this.dim.array[i * 2] = w; this.dim.array[i * 2 + 1] = h;
    this.par.array[i * 3] = seed; this.par.array[i * 3 + 1] = stage; this.par.array[i * 3 + 2] = amp;
  }
  end() {
    this.geo.instanceCount = this.n;
    for (const a of [this.pos, this.dim, this.par]) flushAttr(a, this.n);
  }
}

class TornadoPool {
  constructor(max) {
    const base = new THREE.CylinderGeometry(1, 1, 1, 28, 10, true);
    base.translate(0, 0.5, 0);
    const g = new THREE.InstancedBufferGeometry();
    g.index = base.index;
    g.setAttribute('position', base.attributes.position);
    g.setAttribute('uv', base.attributes.uv);
    this.pos = instAttr(g, 'aPos', max, 3);
    this.dim = instAttr(g, 'aDim', max, 4);
    this.par = instAttr(g, 'aPar', max, 4);
    g.instanceCount = 0;
    const m = new THREE.ShaderMaterial({
      vertexShader: TORNADO_VS, fragmentShader: TORNADO_FS, uniforms: { uTime: U_TIME },
      transparent: true, depthWrite: false, side: THREE.DoubleSide, blending: THREE.CustomBlending,
      blendSrc: THREE.OneFactor, blendDst: THREE.OneMinusSrcAlphaFactor, blendEquation: THREE.AddEquation,
    });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = 6;
    this.geo = g; this.max = max; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  add(x, y, z, rTop, h, rBot, sway, kind, alpha, seed, spin) {
    if (this.n >= this.max || alpha <= 0.01 || h <= 0.01) return;
    const i = this.n++;
    this.pos.array.set([x, y, z], i * 3);
    this.dim.array.set([rTop, h, rBot, sway], i * 4);
    this.par.array.set([kind, alpha, seed, spin], i * 4);
  }
  end() {
    this.geo.instanceCount = this.n;
    for (const a of [this.pos, this.dim, this.par]) flushAttr(a, this.n);
  }
}

class StreamPool {
  constructor(max) {
    const base = new THREE.PlaneGeometry(1, 1, 1, 16);
    const g = new THREE.InstancedBufferGeometry();
    g.index = base.index;
    g.setAttribute('position', base.attributes.position);
    g.setAttribute('uv', base.attributes.uv);
    this.a = instAttr(g, 'aA', max, 3);
    this.b = instAttr(g, 'aB', max, 3);
    this.w = instAttr(g, 'aW', max, 4);
    this.par = instAttr(g, 'aPar', max, 4);
    g.instanceCount = 0;
    const m = new THREE.ShaderMaterial({
      vertexShader: STREAM_VS, fragmentShader: STREAM_FS, uniforms: { uTime: U_TIME },
      transparent: true, depthWrite: false, side: THREE.DoubleSide, blending: THREE.CustomBlending,
      blendSrc: THREE.OneFactor, blendDst: THREE.OneMinusSrcAlphaFactor, blendEquation: THREE.AddEquation,
    });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = 6;
    this.geo = g; this.max = max; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  add(ax, ay, az, bx, by, bz, w0, w1, curve, seed, alpha, mode, offset = 0) {
    if (this.n >= this.max || alpha <= 0.01) return;
    const i = this.n++;
    this.a.array.set([ax, ay, az], i * 3);
    this.b.array.set([bx, by, bz], i * 3);
    this.w.array.set([w0, w1, curve, 0], i * 4);
    this.par.array.set([seed, alpha, mode, offset], i * 4);
  }
  end() {
    this.geo.instanceCount = this.n;
    for (const a of [this.a, this.b, this.w, this.par]) flushAttr(a, this.n);
  }
}

// Lightning ribbons: each segment is its own quad, either lying flat (water arcs) or facing the camera (bolts).
class Ribbons {
  constructor(max) {
    this.max = max;
    const g = new THREE.BufferGeometry();
    this.p = new Float32Array(max * 4 * 3);
    this.c = new Float32Array(max * 4 * 4);
    this.s = new Float32Array(max * 4);
    const idx = new Uint32Array(max * 6);
    for (let i = 0; i < max; i++) {
      idx.set([i * 4, i * 4 + 1, i * 4 + 2, i * 4 + 2, i * 4 + 1, i * 4 + 3], i * 6);
      this.s.set([-1, 1, -1, 1], i * 4);
    }
    g.setIndex(new THREE.BufferAttribute(idx, 1));
    this.pa = new THREE.BufferAttribute(this.p, 3).setUsage(THREE.DynamicDrawUsage);
    this.ca = new THREE.BufferAttribute(this.c, 4).setUsage(THREE.DynamicDrawUsage);
    g.setAttribute('position', this.pa);
    g.setAttribute('aCol', this.ca);
    g.setAttribute('aSide', new THREE.BufferAttribute(this.s, 1));
    const m = new THREE.ShaderMaterial({ vertexShader: RIBBON_VS, fragmentShader: RIBBON_FS, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending, side: THREE.DoubleSide });
    this.mesh = new THREE.Mesh(g, m);
    this.mesh.frustumCulled = false;
    this.mesh.renderOrder = 7;
    this.geo = g; this.n = 0;
    scene.add(this.mesh);
  }
  begin() { this.n = 0; }
  seg(ax, ay, az, bx, by, bz, width, r, g, b, a, facing) {
    if (this.n >= this.max || a <= 0.003) return;
    let sx, sy, sz;
    const dx = bx - ax, dy = by - ay, dz = bz - az;
    if (facing) {
      const vx = camera.position.x - (ax + bx) / 2, vy = camera.position.y - (ay + by) / 2, vz = camera.position.z - (az + bz) / 2;
      sx = dy * vz - dz * vy; sy = dz * vx - dx * vz; sz = dx * vy - dy * vx;
    } else { sx = -dz; sy = 0; sz = dx; }
    const l = Math.hypot(sx, sy, sz) || 1;
    const k = (width * 0.5) / l;
    sx *= k; sy *= k; sz *= k;
    const i = this.n++;
    this.p.set([ax - sx, ay - sy, az - sz, ax + sx, ay + sy, az + sz, bx - sx, by - sy, bz - sz, bx + sx, by + sy, bz + sz], i * 12);
    for (let v = 0; v < 4; v++) this.c.set([r, g, b, a], i * 16 + v * 4);
  }
  // Jagged bolt between two points (deterministic for a given seed).
  bolt(ax, ay, az, bx, by, bz, segs, jitter, seed, width, r, g, b, a, facing, branchChance = 0) {
    let px = ax, py = ay, pz = az;
    const dx = bx - ax, dy = by - ay, dz = bz - az;
    for (let i = 1; i <= segs; i++) {
      const f = i / segs, env = i === segs ? 0 : Math.sin(Math.PI * f);
      const jx = (h2(seed, i * 3) - 0.5) * 2 * jitter * env;
      const jy = (h2(seed, i * 3 + 1) - 0.5) * 2 * jitter * env * (facing ? 0.3 : 0.4);
      const jz = (h2(seed, i * 3 + 2) - 0.5) * 2 * jitter * env;
      const nx = ax + dx * f + jx, ny = ay + dy * f + jy, nz = az + dz * f + jz;
      this.seg(px, py, pz, nx, ny, nz, width * 3.2, r * 0.5, g * 0.85, b, a * 0.35, facing);
      this.seg(px, py, pz, nx, ny, nz, width, r, g, b, a, facing);
      if (branchChance > 0 && h2(seed, i * 7 + 5) < branchChance && i < segs - 1) {
        const bl = 0.6 + h2(seed, i * 11) * 1.2;
        const ex = nx + (h2(seed, i * 13) - 0.5) * bl * 1.6, ey = ny - bl * (facing ? 0.9 : 0), ez = nz + (h2(seed, i * 17) - 0.5) * bl * 1.6;
        this.bolt(nx, ny, nz, ex, ey, ez, 3, jitter * 0.5, seed * 7 + i, width * 0.6, r, g, b, a * 0.7, facing, 0);
      }
      px = nx; py = ny; pz = nz;
    }
  }
  end() {
    this.geo.setDrawRange(0, this.n * 6);
    this.pa.clearUpdateRanges(); this.pa.addUpdateRange(0, Math.max(1, this.n) * 12); this.pa.needsUpdate = true;
    this.ca.clearUpdateRanges(); this.ca.addUpdateRange(0, Math.max(1, this.n) * 16); this.ca.needsUpdate = true;
  }
}

const decalN = new DecalPool(3000, THREE.NormalBlending, 2);
const decalA = new DecalPool(3000, THREE.AdditiveBlending, 4);
const flames = new FlamePool(2600);
const spritesN = new SpritePool(3000, THREE.NormalBlending, 8);
const spritesA = new SpritePool(6000, THREE.AdditiveBlending, 9);
const ribbons = new Ribbons(5000);
const streams = new StreamPool(64);
const funnels = new TornadoPool(48);

// ---------------------------------------------------------------------------------------------------------------
// Figures: posed directly from the replay time
// ---------------------------------------------------------------------------------------------------------------

// Fade a figure and light it up in a colour (a hit, a stun).
function setLook(rig, opacity, flash, flashColor) {
  if (opacity !== rig.opacity) {
    for (const m of rig.mats) {
      const tr = opacity < 0.999;
      if (m.transparent !== tr) { m.transparent = tr; m.needsUpdate = true; }
      m.opacity = opacity;
      m.depthWrite = !tr;
    }
    rig.opacity = opacity;
  }
  for (const m of rig.mats) {
    if (!m.emissive) continue;
    const b = m.userData.baseEmissive;
    m.emissive.setRGB(b.r + flashColor[0] * flash, b.g + flashColor[1] * flash, b.b + flashColor[2] * flash);
  }
}

// A contestant: a small round figure in the colour of its side.
class ChibiRig {
  constructor(color) {
    this.root = new THREE.Group();
    this.body = new THREE.Group();
    this.root.add(this.body);
    const team = new THREE.Color(color);
    const mk = (geo, col, x, y, z, sx, sy, sz) => {
      const m = new THREE.Mesh(geo, new THREE.MeshStandardMaterial({ color: col, roughness: 0.6 }));
      m.position.set(x, y, z); m.scale.set(sx, sy, sz); m.castShadow = true;
      this.body.add(m); return m;
    };
    const sph = new THREE.IcosahedronGeometry(1, 2);
    this.body.scale.setScalar(MODEL_HEIGHT / 0.95);
    mk(sph, team, 0, 0.3, 0, 0.24, 0.26, 0.2);
    this.head = mk(sph, 0xffe0c4, 0, 0.66, 0.02, 0.27, 0.25, 0.25);
    mk(sph, team.clone().lerp(new THREE.Color(0xffffff), 0.35), 0, 0.8, -0.03, 0.29, 0.15, 0.27);
    mk(sph, 0x1e2433, -0.09, 0.66, 0.24, 0.035, 0.05, 0.02);
    mk(sph, 0x1e2433, 0.09, 0.66, 0.24, 0.035, 0.05, 0.02);
    this.feet = [mk(sph, 0x2a3142, -0.1, 0.06, 0.02, 0.08, 0.07, 0.11), mk(sph, 0x2a3142, 0.1, 0.06, 0.02, 0.08, 0.07, 0.11)];
    this.mats = [];
    this.body.traverse((o) => { if (o.isMesh) { o.material.userData.baseEmissive = o.material.emissive.clone(); this.mats.push(o.material); } });
    this.handPos = new THREE.Vector3();
    this.opacity = 1;
  }
  duration() { return 1; }
  pose(A, B, w, t) {
    const sec = t / R.TR;
    this.body.position.set(0, 0, 0); this.body.rotation.set(0, 0, 0); this.body.scale.setScalar(MODEL_HEIGHT / 0.95);
    if (A.clip === 'run') { this.body.position.y = Math.abs(Math.sin(sec * 10)) * 0.08; this.body.rotation.x = 0.15; }
    else if (A.clip === 'stun') { this.body.rotation.z = Math.sin(sec * 22) * 0.18; }
    else if (A.clip === 'down') { const p = sat((t - A.start) / 6); this.body.rotation.x = -p * 1.45; this.body.position.y = p * 0.08; }
    else if (A.clip === 'hit') { this.body.rotation.x = -0.3 * (1 - sat((t - A.start) / HIT_TICKS)); }
    else if (A.clip === 'pickup') { this.body.rotation.x = 0.45; }
    else if (A.clip === 'throw') { this.body.rotation.x = -0.2 + 0.5 * sat((t - A.start) / 5); }
    else if (A.kind === 'flame') { this.body.rotation.x = 0.22 + Math.sin(sec * 30) * 0.03; }
    else if (A.kind === 'jet') { this.body.rotation.x = -0.15 + 0.4 * sat((t - A.start) / JET_LEAD); }
    else if (A.kind === 'charge') { this.body.rotation.x = -0.12; this.body.position.y = -0.04 + Math.sin(sec * 40) * 0.01; }
    else { this.body.scale.y *= 1 + Math.sin(sec * 3) * 0.02; }
    this.root.updateMatrixWorld(true);
    this.handPos.set(0.25, 0.55, 0.15).applyMatrix4(this.root.matrixWorld);
  }
  setLook(opacity, flash, flashColor) { setLook(this, opacity, flash, flashColor); }
}

// Training dummy for showcase replays: a post on a cross foot, a crossbar for arms, a straw body with a painted
// target and a band in the team colour, a sack head. It never walks; it rocks back when hit, shivers when stunned
// and topples when it is knocked out.
let dummyTex = null;
function dummyTextures() {
  if (dummyTex) return dummyTex;
  dummyTex = {
    straw: canvasTexture(128, 101, (g, s, r) => {
      g.fillStyle = '#d8b45a'; g.fillRect(0, 0, s, s);
      for (let i = 0; i < 260; i++) { g.strokeStyle = ['#b8923a', '#e9cc78', '#a07a2a'][Math.floor(r() * 3)]; g.globalAlpha = 0.6; g.lineWidth = 1.2; const x = r() * s, y = r() * s; g.beginPath(); g.moveTo(x, y); g.lineTo(x + (r() - 0.5) * 6, y + 10 + r() * 14); g.stroke(); }
      g.globalAlpha = 1;
    }),
    target: canvasTexture(128, 103, (g, s) => {
      g.fillStyle = '#d8b45a'; g.fillRect(0, 0, s, s);
      for (const [rr, c] of [[0.46, '#f4efe2'], [0.36, '#c8322a'], [0.26, '#f4efe2'], [0.15, '#c8322a']]) { g.fillStyle = c; g.beginPath(); g.arc(s / 2, s / 2, rr * s, 0, Math.PI * 2); g.fill(); }
    }),
  };
  return dummyTex;
}
class DummyRig {
  constructor(color) {
    const T = dummyTextures();
    this.root = new THREE.Group();
    this.body = new THREE.Group();
    this.root.add(this.body);
    const wood = new THREE.MeshStandardMaterial({ map: TEX.wood, roughness: 0.85 });
    const straw = new THREE.MeshStandardMaterial({ map: T.straw, roughness: 1 });
    const face = new THREE.MeshStandardMaterial({ map: T.target, roughness: 0.9 });
    const sack = new THREE.MeshStandardMaterial({ color: 0xc8b48a, roughness: 1 });
    const band = new THREE.MeshStandardMaterial({ color, roughness: 0.6, emissive: new THREE.Color(color).multiplyScalar(0.25) });
    const mk = (geo, mat, x, y, z, rx = 0, ry = 0, rz = 0) => {
      const m = new THREE.Mesh(geo, mat); m.position.set(x, y, z); m.rotation.set(rx, ry, rz); m.castShadow = true; this.body.add(m); return m;
    };
    mk(new THREE.BoxGeometry(0.62, 0.08, 0.12), wood, 0, 0.04, 0);
    mk(new THREE.BoxGeometry(0.12, 0.08, 0.62), wood, 0, 0.04, 0);
    mk(new THREE.CylinderGeometry(0.055, 0.065, 1.2, 8), wood, 0, 0.62, 0);
    mk(new THREE.CylinderGeometry(0.045, 0.045, 0.92, 8), wood, 0, 0.98, 0, 0, 0, Math.PI / 2);
    mk(new THREE.CylinderGeometry(0.25, 0.22, 0.56, 14), straw, 0, 0.76, 0);
    mk(new THREE.CylinderGeometry(0.255, 0.255, 0.09, 14), band, 0, 0.92, 0);
    mk(new THREE.CircleGeometry(0.2, 20), face, 0, 0.74, 0.255);
    mk(new THREE.SphereGeometry(0.17, 12, 10), sack, 0, 1.22, 0);
    mk(new THREE.TorusGeometry(0.08, 0.025, 6, 12), band, 0, 1.1, 0, Math.PI / 2);
    this.mats = [];
    this.body.traverse((o) => { if (o.isMesh) { o.material.userData.baseEmissive = o.material.emissive.clone(); if (!this.mats.includes(o.material)) this.mats.push(o.material); } });
    this.body.scale.setScalar(MODEL_HEIGHT / 1.4);
    this.handPos = new THREE.Vector3();
    this.opacity = 1;
    this.dummy = true;
  }
  duration() { return 1; }
  pose(A, B, w, t) {
    this.body.rotation.set(0, 0, 0);
    this.body.position.set(0, 0, 0);
    if (A.clip === 'down') { const p = smooth((t - A.start) / 6); this.body.rotation.x = -p * 1.45; }
    else if (A.clip === 'hit') { const a = t - A.start; this.body.rotation.x = -Math.sin(a * 1.5) * 0.32 * Math.exp(-a / 4); }
    else if (A.clip === 'stun') { this.body.rotation.z = Math.sin(t * 2.6) * 0.06; }
    this.root.updateMatrixWorld(true);
    this.handPos.set(0, 0.75, 0.25).applyMatrix4(this.root.matrixWorld);
  }
  setLook(opacity, flash, flashColor) { setLook(this, opacity, flash, flashColor); }
}

function clipTime(S, t, dur) {
  if (S.mode === 'loop') {
    const x = (t / R.TR) * S.speed + S.phase;
    return ((x % dur) + dur) % dur;
  }
  if (S.mode === 'span') return clamp(sat((t - S.start) / S.span) * dur * S.frac, 0, dur - 1e-3);
  if (S.mode === 'hold') {
    // play up to a key pose, then hold it with a small sway (sustained casts and channels)
    const x = ((t - S.start) / R.TR) * S.speed;
    const at = Math.min(S.hold * dur, x);
    const sway = x > S.hold * dur ? Math.sin((x - S.hold * dur) * (S.swayHz || 9)) * (S.sway || 0) * dur : 0;
    return clamp(at + sway, 0, dur - 1e-3);
  }
  return clamp(((t - S.start) / R.TR) * S.speed, 0, dur - 1e-3);
}

// ---------------------------------------------------------------------------------------------------------------
// Replay model
// ---------------------------------------------------------------------------------------------------------------

let R = null; // prepared replay

// "GPT-6.2 Sol" -> "Sol", "DeepSeek V4.1 Flash·第一轮" -> "DeepSeek·第一轮". Other names stay as they are.
const MODEL_NAME = /^(?:(?:GPT-\S+|Gemini \d+|Claude) (\w+)|(DeepSeek|GLM|MiniMax|Kimi|Step|Qwen|豆包) )[^·]*/;
function shortName(label) {
  return String(label).replace(MODEL_NAME, (all, variant, maker) => variant || maker);
}

// What a cell is in a frame, for "pushed into ..." texts: lake, puddle, fire or magma (null for plain ground).
function hazardAt(f, x, y, W) {
  if (!f || x < 0 || y < 0 || x >= W || y * W >= f.terrain.length) return null;
  const i = y * W + x, c = f.terrain[i], e = f.fx[i];
  if (c === 'M') return 'magma';
  if (e === '1' || e === '2' || e === '3') return 'fire';
  if (c === '~') return 'lake';
  if (c === 'o' || c === ';' || c === 'c' || c === 'r') return 'puddle';
  return null;
}

function modeLabel(teams, size) {
  if (size <= 1) return teams === 2 ? '单挑' : `${teams} 人混战`;
  if (teams === 2) return `${size}v${size}`;
  return `${teams} 队 × ${size} 人`;
}

function prepare(bundle) {
  if (!bundle || typeof bundle !== 'object') throw new Error('回放文件不是 JSON 对象。');
  const frames = bundle.FRAM || bundle.frames;
  if (!Array.isArray(frames) || !frames.length || typeof frames[0].terrain !== 'string') {
    throw new Error('这不是元素反应乱斗的回放（缺少 FRAM 帧或地形）。');
  }
  const f0 = frames[0];
  const W = f0.w, H = f0.h, N = W * H, TR = f0.tickRate || 10;
  const small = N < 200; // a hand-made little map (the skills gallery)
  const theme = themeFor(f0.map, f0.terrain, small);
  const ticks = frames.map((f) => f.tick);
  const sorted = (bundle.EVNT || []).map((e, i) => [e, i]).sort((a, b) => (a[0].tick - b[0].tick) || (a[1] - b[1])).map((x) => x[0]);
  // Keep high-frequency team traffic out of animation, sound and combat feed scans.
  const signals = sorted.filter((e) => e.type === 'team_signal');
  const events = signals.length ? sorted.filter((e) => e.type !== 'team_signal') : sorted;
  const evTicks = events.map((e) => e.tick);
  const endEv = events.find((e) => e.type === 'match_end') || null;
  const endTick = Math.max(ticks[ticks.length - 1], (bundle.RSLT && bundle.RSLT.tick) || 0, endEv ? endEv.tick : 0);
  const nSeats = f0.players.length;
  // elem-0.1 replays carried charges `c` = [fire, water, bolt] instead of element slots: show them as slots
  const v2 = Array.isArray(f0.players[0] && f0.players[0].sl);
  if (!v2) {
    for (const f of frames) for (const p of f.players) {
      if (!Array.isArray(p.sl)) p.sl = (Array.isArray(p.c) ? p.c : []).map((n, e) => [e, n]).filter((x) => x[1] > 0);
    }
  }
  const teams = f0.teams || (Math.max(...f0.players.map((p) => p.t)) + 1);
  const teamSize = f0.teamSize || 1;
  const meta = (bundle.META && bundle.META.seats) || [];

  const teamColors = Array.from({ length: teams }, (_, t) => TEAM_COLORS[((meta.find((m) => m && m.team === t && m.teamColor !== undefined) || { teamColor: t }).teamColor) % TEAM_COLORS.length]);
  const teamNames = Array.from({ length: teams }, (_, t) => (meta.find((m) => m && m.team === t && m.teamName) || {}).teamName || `${t + 1} 队`);

  // seat labels (bots in a free-for-all all share one label; add the seat number then)
  const fullNames = f0.players.map((p, s) => (meta[s] && meta[s].label) || `${s + 1} 号`);
  // the runner of the team season gives every seat a short name of its own: keep those
  const named = new Set(fullNames).size === nSeats && f0.players.every((p, s) => meta[s] && meta[s].teamName);
  const rawLabels = named ? fullNames : fullNames.map(shortName);
  const counts = {};
  for (const l of rawLabels) counts[l] = (counts[l] || 0) + 1;
  const isDummy = (s) => !!(meta[s] && meta[s].dummy === true);
  const seats = f0.players.map((p, s) => {
    const label = counts[rawLabels[s]] > 1 ? `${rawLabels[s]} ${s + 1}` : rawLabels[s];
    const color = teamColors[p.t];
    return {
      seat: s, team: p.t, label, full: fullNames[s], color, rgb: new THREE.Color(color), dummy: isDummy(s),
      casts: [], castTicks: [], hits: [], hitAnim: [], flameHitAnim: [], deathTick: -1, ko: null,
      draws: [], sprays: [], charges: [], jets: [], jetTicks: [], pushes: [], roots: [], shieldTicks: [], swaps: [], gustTicks: [], throws: [], status: [], falls: [],
    };
  });
  const frameAt = (tick) => Math.max(0, lowerBound(ticks, tick) - 1); // frame whose tick is the last <= tick
  const frameAfter = (tick) => Math.min(frames.length - 1, frameAt(tick) + 1);

  // The cast event precedes the first frame containing the lock. Movement and death never change it.
  const freezeWarnings = frames.map((f) => [...(f.pendingFreezes || [])]);
  for (const e of events) if (e.type === 'freeze_cast') {
    const list = freezeWarnings[frameAt(e.t0)];
    if (!list.some((f) => f.seat === e.seat && f.t0 === e.t0)) list.push(e);
  }

  // per-seat event lists. `hits` times hp drops and damage flashes; `hitAnim` starts the hit reaction (a long
  // flame spray counts once, not every tick)
  const lastFlameHit = {};
  for (const e of events) {
    const victims = Array.isArray(e.victims) ? e.victims : [];
    if ((e.type === 'cast' || e.type === 'freeze_cast' || (e.type === 'freeze' && !f0.freezeDelay)) && seats[e.seat]) { seats[e.seat].casts.push(e); seats[e.seat].castTicks.push(e.tick); }
    if (e.type === 'shield' && seats[e.seat]) seats[e.seat].shieldTicks.push(e.tick);
    if ((e.type === 'tornado' || e.type === 'rain' || e.type === 'chain') && seats[e.seat]) { seats[e.seat].casts.push(e); seats[e.seat].castTicks.push(e.tick); }
    if (e.type === 'chain') for (const [v] of e.hops || []) if (seats[v]) { seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick); }
    if (e.type === 'collapse') for (const v of victims) if (seats[v]) { seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick); }
    if (e.type === 'gust' && seats[e.seat]) {
      seats[e.seat].gustTicks.push(e.tick);
      e._dir = e.dir !== undefined ? DIR_IDX[e.dir] ?? 2 : -1; // elem-0.4 lanes had a direction; elem-0.5 bursts are radial
      for (const [v, fx, fy, tx, ty, impact] of e.pushed || []) {
        if (!seats[v]) continue;
        seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick);
        const ml = Math.max(Math.abs(tx - fx), Math.abs(ty - fy));
        let dv = e._dir >= 0 ? DIR4[e._dir] : [Math.sign(tx - fx), Math.sign(ty - fy)];
        if (!dv[0] && !dv[1]) dv = [Math.sign(fx - e.x0), Math.sign(fy - e.y0)];
        const dl = Math.hypot(dv[0], dv[1]) || 1;
        seats[v].pushes.push({ tick: e.tick, ml, from: [fx, fy], to: [tx, ty], dir: e._dir >= 0 ? e._dir : 2, dv: [dv[0] / dl, dv[1] / dl], by: e.seat, kind: 'gust', impact: impact || 0 });
      }
    }
    if (e.type === 'tornado_hit') {
      for (const [v, fx, fy, tx, ty] of e.thrown || []) {
        if (!seats[v]) continue;
        seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick);
        if (fx === tx && fy === ty) continue; // still hit, but no displacement or toss animation
        seats[v].throws.push({ tick: e.tick, from: [fx, fy], to: [tx, ty], id: e.id, kind: e.kind });
      }
    }
    if (e.type === 'swap' && seats[e.seat]) seats[e.seat].swaps.push(e);
    if (e.type === 'freeze' || e.type === 'ice_blast') {
      for (const v of victims) if (seats[v]) seats[v].hits.push(e.tick);
      if (e.type === 'ice_blast') for (const v of victims) if (seats[v]) seats[v].hitAnim.push(e.tick);
    }
    if (e.type === 'blast' || e.type === 'strike' || e.type === 'zap' || e.type === 'spear_hit') {
      for (const v of victims) if (seats[v]) { seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick); }
    }
    if (e.type === 'splash') {
      for (const v of victims) if (seats[v]) { seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick); }
      for (const [v, fx, fy, tx, ty, impact] of e.pushed || []) {
        if (!seats[v]) continue;
        const ml = Math.max(Math.abs(tx - fx), Math.abs(ty - fy));
        if (ml > 0 || impact > 0) {
          let dv = [Math.sign(tx - fx), Math.sign(ty - fy)];
          if (!dv[0] && !dv[1]) dv = [Math.sign(fx - e.x), Math.sign(fy - e.y)];
          const dl = Math.hypot(dv[0], dv[1]) || 1;
          seats[v].pushes.push({ tick: e.tick, ml, from: [fx, fy], to: [tx, ty], dir: 2, dv: [dv[0] / dl, dv[1] / dl], by: e.seat, kind: 'waterball', impact: impact || 0 });
        }
      }
    }
    if (e.type === 'shatter' && seats[e.victim]) {
      seats[e.victim].hits.push(e.tick);
      seats[e.victim].hitAnim.push(e.tick);
    }
    if (e.type === 'flame') {
      for (const v of victims) {
        if (!seats[v]) continue;
        seats[v].hits.push(e.tick);
        const key = `${e.seat}:${v}`;
        if (!(lastFlameHit[key] >= e.tick - 6)) seats[v].flameHitAnim.push(e.tick);
        lastFlameHit[key] = e.tick;
      }
    }
    if (e.type === 'jet' && seats[e.seat]) {
      seats[e.seat].jets.push(e); seats[e.seat].jetTicks.push(e.tick);
      e._dir = DIR_IDX[e.dir] ?? 2;
      const v = e.victim;
      if (v !== null && v !== undefined && seats[v]) {
        seats[v].hits.push(e.tick); seats[v].hitAnim.push(e.tick);
        const from = e.from || [0, 0], to = e.to || from;
        const ml = Math.max(Math.abs(to[0] - from[0]), Math.abs(to[1] - from[1]));
        seats[v].pushes.push({ tick: e.tick, ml, from, to, dir: e._dir, dv: DIR4[e._dir], by: e.seat, kind: 'jet', impact: e.impact || 0 });
      }
      for (const z of e.zapped || []) if (seats[z]) { seats[z].hits.push(e.tick); seats[z].hitAnim.push(e.tick); } // a surge's live water
      // cells on the jet's path whose fire it put out (steam bursts)
      const kb = frameAt(e.tick), ka = frameAfter(e.tick);
      e._doused = [];
      const d = DIR4[e._dir];
      for (let s = 1; s <= (e.len || 0); s++) {
        const x = e.x + d[0] * s, y = e.y + d[1] * s;
        if (x < 0 || y < 0 || x >= W || y >= H) break;
        const i = y * W + x, b = frames[kb].fx[i];
        if ((b === '1' || b === '2' || b === '3' || frames[kb].terrain[i] === 'M') && frames[ka].fx[i] === 's') e._doused.push([x, y]);
      }
    }
    if (e.type === 'fall' && seats[e.seat]) {
      const S = seats[e.seat];
      S.hits.push(e.tick); S.hitAnim.push(e.tick);
      S.falls.push({ tick: e.tick, e, pit: [e.x, e.y], to: e.to || [e.x, e.y], by: e.by, how: e.how, damage: e.damage || 0 });
    }
    if (e.type === 'ko' && seats[e.seat]) { seats[e.seat].ko = e; seats[e.seat].deathTick = e.tick; }
  }
  for (const s of seats) {
    s.hits.sort((a, b) => a - b);
    s.hitAnim.sort((a, b) => a - b);
    if (s.deathTick < 0) {
      for (const f of frames) { const p = f.players[s.seat]; if (p && p.dt >= 0) { s.deathTick = p.dt; break; } }
    }
  }
  // falls into a pit (elem-0.7): the engine puts the player on the climb-out cell in the same tick, so the slide to
  // the pit, the drop and the climb are laid out here, over the stun and up to the player's next own move or cast
  const PIT_STUN = f0.pitStun ?? 4;
  for (const S of seats) {
    for (const f of S.falls) {
      const shove = [...S.pushes, ...S.throws].find((p) => p.tick === f.tick && p.to[0] === f.pit[0] && p.to[1] === f.pit[1]);
      const p0 = frames[frameAt(f.tick)].players[S.seat];
      f.from = shove ? shove.from : [p0.x, p0.y];
      if (shove) shove.fell = f;
      const dx = f.pit[0] - f.from[0], dy = f.pit[1] - f.from[1], len = Math.max(Math.abs(dx), Math.abs(dy), 1), dl = Math.hypot(dx, dy) || 1;
      f.dv = [dx / dl, dy / dl];
      f.dead = S.deathTick === f.tick;
      if (f.dead && S.ko) S.ko._fall = f;
      let next = f.tick + PIT_STUN + 1.6;
      for (let k = frameAfter(f.tick); k < frames.length && ticks[k - 1] < next; k++) {
        const p = frames[k].players[S.seat];
        if (p.ms > f.tick) next = Math.min(next, p.ms);
        else if (ticks[k - 1] >= f.tick + PIT_STUN && !/^(idle|stunned|dead)$/.test(p.act)) next = Math.min(next, ticks[k - 1]);
      }
      f.end = Math.max(f.tick + 3, next + 1.4);
      const D = f.end - f.tick;
      f.brink = 1 - 0.45 / len;                                     // share of the way at which the ground ends
      f.over = f.tick + Math.min(0.5 + 0.4 * len, 0.28 * D);        // over the edge
      f.bottom = f.over + (theme.abyss ? Math.min(4.5, 0.42 * D) : Math.min(2, 0.3 * D)); // out of sight
      f.climb = f.bottom + (theme.abyss ? 0.02 : 0.08) * D;
    }
  }

  // per-seat sessions from the frames (frame k holds what happened between ticks[k-1] and ticks[k]):
  // draws (act "draw"), flame sprays (`fl` = [dir, len, last tick]) and spear charges (`cg` >= 0)
  for (let k = 1; k < frames.length; k++) {
    const t0 = ticks[k - 1], t1 = ticks[k];
    for (let s = 0; s < nSeats; s++) {
      const p = frames[k].players[s], S = seats[s];
      if (!p) continue;
      if (p.act === 'draw') {
        const el = typeof p.el === 'string' ? EL_KEYS.indexOf(p.el) : p.ch;
        const last = S.draws[S.draws.length - 1];
        if (last && last.el === el && last.end === t0 && !last.closed) last.end = t1;
        else S.draws.push({ start: t0, end: t1, el });
      }
      if (Array.isArray(p.fl) && p.fl.length >= 3) {
        // fl = [dir, len, last tick, first tick of the continuous stream (newer replays)]; without the first tick a
        // stream is the run of windows with the same direction and no gap
        const [dir, len, ft, first] = p.fl;
        const w0 = Math.max(Math.min(t0, ft), first ?? -Infinity), w1 = ft + 1;
        const last = S.sprays[S.sprays.length - 1];
        const cont = last && last.dir === dir && (first !== undefined ? last.start === first : last.end >= w0 - 0.01);
        if (last && w1 <= last.end) { /* already covered (short last frame) */ }
        else if (cont) { last.wins.push({ t0: Math.max(w0, last.end), t1: w1, len }); last.end = w1; }
        else S.sprays.push({ start: first ?? w0, end: w1, dir, wins: [{ t0: first ?? w0, t1: w1, len }] });
      }
      if (p.cg >= 0) {
        const last = S.charges[S.charges.length - 1];
        if (last && last.end === t0) last.end = t1;
        else S.charges.push({ start: t0, end: t1 });
      }
    }
  }
  // a draw ends exactly when its slot fills (`draw`) or its source is gone (`draw_fail`)
  for (const e of events) {
    if ((e.type !== 'draw' && e.type !== 'draw_fail') || !seats[e.seat]) continue;
    for (const d of seats[e.seat].draws) if (d.start <= e.tick && e.tick < d.end) { d.end = e.tick + 1; d.closed = true; }
  }

  // spears: built from the cast events (a short throw may start and end between two frames), matched to their
  // `spear_hit` by shot id when the shot shows up in a frame, else by thrower and time
  const spearShots = new Map(), shotById = new Map();
  for (const f of frames) for (const s of f.shots || []) {
    if (!shotById.has(s.id)) shotById.set(s.id, s);
    if (s.sk === 'spear' && !spearShots.has(s.id)) spearShots.set(s.id, s);
  }
  for (const e of events) {
    if (e.type !== 'cast' || e.id === undefined || shotById.has(e.id) || e.skill === 'spear') continue;
    const p0 = frames[frameAt(e.tick)].players[e.seat];
    shotById.set(e.id, { id: e.id, o: e.seat, sk: e.skill, el: e.el, x0: e.x0 ?? (p0 ? p0.x : e.x), y0: e.y0 ?? (p0 ? p0.y : e.y), x: e.x, y: e.y, t0: e.tick, t1: e.land ?? e.tick + 1 });
  }
  const spears = [];
  for (const e of events) {
    if (e.type !== 'cast' || e.skill !== 'spear' || !seats[e.seat]) continue;
    // newer replays put the shot id and origin on the cast; older ones are matched to a frame's shot or the
    // thrower's cell at the cast tick
    let shot = null;
    if (e.id !== undefined) shot = spearShots.get(e.id) || null;
    else for (const s of spearShots.values()) if (s.o === e.seat && s.t0 === e.tick) { shot = s; break; }
    const p0 = frames[frameAt(e.tick)].players[e.seat];
    const x0 = e.x0 ?? (shot ? shot.x0 : p0.x), y0 = e.y0 ?? (shot ? shot.y0 : p0.y);
    const n = Math.max(1, Math.max(Math.abs(e.x - x0), Math.abs(e.y - y0)));
    const sp = e.speed || (shot && shot.sp) || 1;
    spears.push({ id: e.id ?? (shot ? shot.id : null), seat: e.seat, cast: e, t0: e.tick, x0, y0, x: e.x, y: e.y, n, sp,
      charge: e.charge || 0, t1: shot ? shot.t1 : (e.land ?? e.tick + Math.ceil(n / sp)), hit: null });
  }
  for (const e of events) {
    if (e.type !== 'spear_hit') continue;
    let sp = spears.find((s) => !s.hit && s.id !== null && s.id === e.id);
    if (!sp) {
      for (const s of spears) if (!s.hit && s.id === null && s.seat === e.seat && s.t0 < e.tick && (!sp || s.t0 > sp.t0)) sp = s;
    }
    if (!sp) continue;
    sp.hit = e;
    e._spear = sp;
  }
  const rdiv = (a, b) => (a >= 0 ? Math.floor((2 * a + b) / (2 * b)) : -Math.floor((-2 * a + b) / (2 * b)));
  for (const s of spears) {
    // how far along its line (in cells) the spear stops: at a wall it flies up to the wall face
    let stop = s.n;
    const e = s.hit;
    if (e) {
      let idx = typeof e.pos === 'number' ? clamp(e.pos, 0, s.n) : -1; // newer replays: cells flown when it stopped
      for (let j = 0; idx < 0 && j <= s.n; j++) {
        const cx = s.x0 + rdiv(j * (s.x - s.x0), s.n), cy = s.y0 + rdiv(j * (s.y - s.y0), s.n);
        if (cx === e.x && cy === e.y) { idx = j; break; }
      }
      if (idx < 0) idx = clamp(Math.round((e.tick - s.t0) * s.sp), 0, s.n);
      stop = e.wall ? Math.min(s.n, idx + 0.5) : idx;
    }
    s.stop = Math.max(0.3, stop);
    s.tEnd = e ? e.tick : s.t1;
    // did it stop in someone's body (flies level) or on the ground / in water (dives in at the end)?
    const at = e ? frames[frameAt(e.tick)].players : null, at2 = e ? frames[frameAfter(e.tick)].players : null;
    const standsAt = (q) => q && q.x === e.x && q.y === e.y;
    s.body = !!(e && !e.wall && (e.victims || []).some((v) => standsAt(at[v]) || standsAt(at2[v])));
    s.dip = !!(e && !e.wall && !s.body);
    const c0 = frames[frameAt(s.t0)].terrain[s.y0 * W + s.x0];
    s.y0w = SPEAR_Y + (c0 === '~' ? -0.17 : 0);
    const c1 = e ? frames[frameAt(e.tick)].terrain[e.y * W + e.x] : '.';
    s.groundY = c1 === '~' ? LAKE_Y : isWaterCh(c1) ? PUDDLE_Y : 0.02;
    s.bodyY = (c1 === '~' ? -0.17 : 0) + 0.7;
  }

  // when each cell's terrain / effect started (frame resolution), for steam puffs, ash smoke and magma eruptions
  const fxSince = [], terSince = [];
  let prevFx = null, prevTer = null;
  for (let k = 0; k < frames.length; k++) {
    const fs = new Int32Array(N), ts = new Int32Array(N);
    const fx = frames[k].fx, ter = frames[k].terrain;
    for (let i = 0; i < N; i++) {
      fs[i] = prevFx && fx[i] === frames[k - 1].fx[i] ? prevFx[i] : (k ? ticks[k - 1] + 1 : -1000);
      ts[i] = prevTer && ter[i] === frames[k - 1].terrain[i] ? prevTer[i] : (k ? ticks[k - 1] + 1 : -1000);
    }
    fxSince.push(fs); terSince.push(ts);
    prevFx = fs; prevTer = ts;
  }

  // ice (elem-0.3): when each cell's current ice began. A freeze spreads over water cell by cell in the event's
  // BFS order, an ice ball freezes its 3 x 3 from the centre out, a shield's wall rises at once.
  const iceAppear = new Map(); // `${frame}:${cell}` -> tick, frame = the frame whose interval holds the event
  const iceBallAt = new Map(), iceBallBy = new Map();
  for (const e of events) {
    if (e.type !== 'freeze' && e.type !== 'ice_blast' && e.type !== 'shield') continue;
    const ka = frameAfter(e.tick);
    (e.cells || []).forEach(([x, y], j) => {
      const delay = e.type === 'freeze' ? (f0.freezeDelay ? 0 : j * FROST_STEP) : e.type === 'ice_blast' ? Math.max(Math.abs(x - e.x), Math.abs(y - e.y)) * 0.8 : 0;
      iceAppear.set(`${ka}:${y * W + x}`, e.tick + delay);
    });
    if (e.type === 'freeze') for (const id of e.balls || []) { iceBallAt.set(id, e.tick); iceBallBy.set(id, e.seat); }
    // Modern frames are pre-decision snapshots. The resolution event gives the exact start of each root.
    const rootTicks = f0.rootTicks ?? 10;
    const kf = frameAt(e.tick);
    const at = frames[kf].players;
    const exactFrame = ticks[kf] === e.tick;
    for (const v of e.type === 'shield' ? [] : e.victims || []) {
      if (!seats[v] || !at[v]) continue;
      if (!f0.freezeDelay && exactFrame && !(at[v].rt > 0)) continue;
      const vis = f0.freezeDelay ? e.tick : (iceAppear.get(`${ka}:${at[v].y * W + at[v].x}`) ?? e.tick);
      seats[v].roots.push({ tick: e.tick, start: Math.max(e.tick, vis), end: e.tick + rootTicks, by: e.seat });
    }
  }
  const iceCls = (ch) => (ch === 'w' || ch === 'x' ? 2 : ch === 'f' || ch === 'g' ? 1 : 0);
  const iceSince = [];
  if (typeof f0.ice === 'string') {
    for (let k = 0; k < frames.length; k++) {
      const arr = new Float32Array(N), ic = frames[k].ice || '', pc = k ? frames[k - 1].ice || '' : '';
      for (let i = 0; i < N; i++) {
        const c = iceCls(ic[i]);
        if (!c) { arr[i] = -1e9; continue; }
        const ev = iceAppear.get(`${k}:${i}`);
        if (ev !== undefined) arr[i] = ev;
        else if (k && iceCls(pc[i]) === c) arr[i] = iceSince[k - 1][i];
        else arr[i] = k ? ticks[k - 1] + 1 : -1000;
      }
      iceSince.push(arr);
    }
  }
  for (const s of seats) s.roots.sort((a, b) => a.start - b.start);
  // shatter (elem-0.12) breaks an active root immediately on its tick
  for (const e of events) {
    if (e.type !== 'shatter' || !seats[e.victim]) continue;
    for (const r of seats[e.victim].roots) {
      if (r.tick <= e.tick && r.end > e.tick) { r.end = e.tick; r.shattered = true; }
    }
  }

  // wind (elem-0.4): tornado lifetimes (spawn event to end event, last cell), kind changes between frames, shots
  // blown away by gusts
  const tornadoes = new Map();
  for (const e of events) {
    if (e.type === 'tornado') tornadoes.set(e.id, { id: e.id, o: e.seat, spawn: e.tick, end: Infinity, x: e.x, y: e.y, why: null });
    if (e.type === 'tornado_end' && tornadoes.has(e.id)) Object.assign(tornadoes.get(e.id), { end: e.tick, x: e.x, y: e.y, why: e.why });
  }
  // elem-0.7: gusts shove tornadoes and cut their time, a steer adds some (a frame's `end` minus the last one's)
  const tornadoTicks = f0.tornadoTicks ?? 60;
  const gustShoves = new Map(); // tornado id -> [{tick, from, to, cut, e}]
  for (const e of events) {
    if (e.type !== 'gust') continue;
    for (const [id, ax, ay, bx, by, cut] of e.tornadoes || []) {
      if (!gustShoves.has(id)) gustShoves.set(id, []);
      gustShoves.get(id).push({ tick: e.tick, from: [ax, ay], to: [bx, by], cut: cut || 0, e });
    }
  }
  const kindChanges = [];
  for (let k = 0; k < frames.length; k++) {
    for (const tn of frames[k].tornadoes || []) {
      let info = tornadoes.get(tn.id);
      if (!info) { info = { id: tn.id, o: tn.o, spawn: tn.t0, end: tn.end, x: tn.x, y: tn.y, why: null }; tornadoes.set(tn.id, info); }
      if (info.end === Infinity) info.end = Math.max(ticks[k], tn.end);
      info.lastX = tn.x; info.lastY = tn.y;
      const prev = k ? (frames[k - 1].tornadoes || []).find((x) => x.id === tn.id) : null;
      if (prev && prev.k !== tn.k) kindChanges.push({ tick: ticks[k - 1], id: tn.id, o: tn.o, from: prev.k, to: tn.k, x: tn.x, y: tn.y });
      else if (!prev && tn.k !== 'plain') kindChanges.push({ tick: info.spawn, id: tn.id, o: tn.o, from: 'plain', to: tn.k, x: tn.x, y: tn.y });
    }
  }
  for (const info of tornadoes.values()) {
    if (info.lastX === undefined) { info.lastX = info.x; info.lastY = info.y; }
    if (info.end === Infinity) info.end = endTick;
    info.shoves = gustShoves.get(info.id) || [];
    info.changes = info.shoves.filter((s) => s.cut > 0).map((s) => ({ tick: s.tick, d: -s.cut }));
  }
  for (let k = 1; k < frames.length; k++) {
    for (const tn of frames[k].tornadoes || []) {
      const info = tornadoes.get(tn.id), prev = (frames[k - 1].tornadoes || []).find((x) => x.id === tn.id);
      if (!prev) continue;
      const cut = info.shoves.reduce((n, s) => n + (s.tick >= ticks[k - 1] && s.tick < ticks[k] ? s.cut : 0), 0);
      const add = tn.end - prev.end + cut;
      if (add > 0) info.changes.push({ tick: ticks[k - 1], d: add });
    }
  }
  for (const info of tornadoes.values()) info.changes.sort((a, b) => a.tick - b.tick);
  const blownAt = new Map();
  for (const e of events) {
    if (e.type === 'gust') for (const id of e.blown || []) blownAt.set(id, e.tick);
    if (e.type === 'blown') for (const id of e.shots || []) blownAt.set(id, e.tick);
    if (e.type === 'shield_block' && e.id !== undefined) blownAt.set(e.id, e.tick);
  }
  // elem-0.5: rain clouds (like tornadoes: spawn event to end event), tower collapses by cell, storm tornadoes
  const rains = new Map();
  for (const e of events) {
    if (e.type === 'rain') rains.set(e.id, { id: e.id, o: e.seat, spawn: e.tick, start: e.start ?? e.tick, end: Infinity, x: e.x, y: e.y });
    if (e.type === 'rain_end' && rains.has(e.id)) rains.get(e.id).end = e.tick;
  }
  for (let k = 0; k < frames.length; k++) {
    for (const r of frames[k].rains || []) {
      let info = rains.get(r.id);
      if (!info) { info = { id: r.id, o: r.o, spawn: Math.min(r.t0, ticks[k]), start: r.t0, end: Infinity, x: r.x, y: r.y }; rains.set(r.id, info); }
      if (info.end === Infinity) info.end = Math.max(ticks[k], r.end);
    }
  }
  for (const info of rains.values()) if (info.end === Infinity) info.end = endTick;
  const collapses = new Map(), towerHits = [];
  for (const e of events) {
    if (e.type === 'collapse') collapses.set(e.y * W + e.x, e);
    if (e.type === 'tower_hit') towerHits.push(e);
  }

  // elem-0.6 statuses: wet (`wt`) and burning (`bn`) ticks left per player. The frames give the state; the moments
  // it changes (got wet, dried by fire, caught fire, put out) come from comparing frames, timed and attributed by
  // the events in between (splash, jet, rain, water tornado / fireball, flame, fire tornado); standing in water or
  // fire changes it with no event.
  const hasStatus = typeof (f0.players[0] || {}).wt === 'number';
  const WET = f0.wetTicks ?? 30, BURN = f0.burnTicks ?? 30;
  if (hasStatus) {
    const cheb2 = (ax, ay, bx, by) => Math.max(Math.abs(ax - bx), Math.abs(ay - by));
    const inWin = (t0, t1) => events.slice(lowerBound(evTicks, t0 - 0.5), lowerBound(evTicks, t1 - 0.5));
    const waterCause = (win, s, pos, k) => {
      for (const e of win) {
        if (e.type === 'jet' && e.victim === s) return { tick: e.tick, by: e.seat, how: 'jet' };
        if (e.type === 'splash' && ((e.victims || []).includes(s) || cheb2(e.x, e.y, pos.x, pos.y) <= (f0.waterRadius ?? 2))) return { tick: e.tick, by: e.seat, how: 'splash' };
        if (e.type === 'tornado_hit' && e.kind === 'water' && (e.thrown || []).some((x) => x[0] === s)) return { tick: e.tick, by: e.seat, how: 'tornado' };
      }
      for (const r of frames[k].rains || []) if (r.t0 <= ticks[k] && cheb2(r.x, r.y, pos.x, pos.y) <= (f0.rainRadius ?? 1)) return { tick: ticks[k - 1] + 1, by: r.o, how: 'rain' };
      return { tick: ticks[k - 1] + 1, by: null, how: 'water' };
    };
    const fireCause = (win, s) => {
      for (const e of win) {
        if (e.type === 'blast' && (e.victims || []).includes(s)) return { tick: e.tick, by: e.seat, how: 'fireball' };
        if (e.type === 'flame' && (e.victims || []).includes(s)) return { tick: e.tick, by: e.seat, how: 'flame' };
        if (e.type === 'tornado_hit' && e.kind === 'fire' && (e.thrown || []).some((x) => x[0] === s)) return { tick: e.tick, by: e.seat, how: 'tornado' };
      }
      return null;
    };
    // what dried a wet player: fire, the air of a gust (its caster too), fire or magma underfoot, or a brazier close by
    const braziers = [];
    for (let i = 0; i < N; i++) if (frames[0].terrain[i] === 'B') braziers.push([i % W, (i / W) | 0]);
    const dryCause = (win, s, a, q, k) => {
      const fire = fireCause(win, s);
      if (fire) return fire;
      for (const e of win) {
        if (e.type !== 'gust') continue;
        if (e.seat === s || (e.pushed || []).some((x) => x[0] === s)) return { tick: e.tick, by: e.seat, how: 'gust', at: [e.x0, e.y0] };
      }
      const tick = Math.max(ticks[k - 1] + 1, q.ms > ticks[k - 1] && q.ms < ticks[k] ? q.ms : 0), i = q.y * W + q.x;
      const hot = (f) => f.terrain[i] === 'M' || /[123]/.test(f.fx[i]);
      if (!hot(frames[k - 1]) && !hot(frames[k])) {
        const b = braziers.find(([x, y]) => cheb2(x, y, q.x, q.y) <= 1) || braziers.find(([x, y]) => cheb2(x, y, a.x, a.y) <= 1);
        if (b) return { tick, by: null, how: 'brazier', at: b };
      }
      return { tick, by: null, how: 'fire' };
    };
    for (let k = 1; k < frames.length; k++) {
      const T0 = ticks[k - 1], T1 = ticks[k], dt = T1 - T0, win = inWin(T0, T1);
      for (let s = 0; s < nSeats; s++) {
        const a = frames[k - 1].players[s], q = frames[k].players[s], S = seats[s];
        if (!q || !q.a) continue;
        const aw = a.wt || 0, qw = q.wt || 0, ab = a.bn || 0, qb = q.bn || 0;
        if (aw === 0 && qw > 0) S.status.push({ kind: 'wet', ...waterCause(win, s, a, k) });
        if (aw > dt && qw === 0) S.status.push({ kind: 'dry', ...dryCause(win, s, a, q, k) });
        if (qb > 0 && (ab === 0 || qb > ab - dt + 1)) S.status.push({ kind: 'ignite', ...(fireCause(win, s) || { tick: T0 + 1, by: null, how: 'fire' }) });
        if (ab > dt && qb === 0) S.status.push({ kind: 'douse', ...waterCause(win, s, a, k) });
      }
    }
    for (const S of seats) S.status.sort((x, y) => x.tick - y.tick);
  }
  for (const s of spears) {
    const b = s.id !== null ? blownAt.get(s.id) : undefined;
    if (b !== undefined && b < s.tEnd) { s.blown = b; s.tEnd = b; s.stop = clamp((b - s.t0) * s.sp, 0.3, s.n); s.dip = false; }
  }

  // damage numbers: hp drops of 8+ between two frames; a chain hop shows its own number instead
  // the orb in the middle (elem-0.10): when each one lay there and who took it
  const orbs = [];
  for (const e of events) {
    if (e.type === 'orb') orbs.push({ from: e.tick, to: Infinity, by: -1 });
    else if (e.type === 'orb_take' && orbs.length) Object.assign(orbs[orbs.length - 1], { to: e.tick, by: e.seat });
  }
  const floaters = [];
  for (const e of events) if (e.type === 'side_orb_take') floaters.push({ tick: e.tick + 0.5, seat: e.seat, text: '小珠 · 元素全满', cls: 'orb', life: 12, dy: -20 });
  for (const e of events) if (e.type === 'orb_take') floaters.push({ tick: e.tick + 0.5, seat: e.seat, text: `宝珠 +${e.hp}`, cls: 'orb', life: 16, dy: -20 });
  const chainHit = new Set();
  for (const e of events) {
    if (e.type !== 'chain') continue;
    (e.hops || []).forEach(([v, , , dmg], j) => {
      if (!seats[v]) return;
      chainHit.add(`${frameAt(e.tick)}:${v}`);
      floaters.push({ tick: e.tick + 0.6 * j, seat: v, text: `雷链 -${dmg}`, cls: 'dmg chain', life: 14 });
    });
  }
  for (const e of events) if (e.type === 'collapse') for (const v of e.victims || []) if (seats[v]) floaters.push({ tick: e.tick + 0.5, seat: v, text: '被砸中！', cls: 'ko', life: 16 });
  // Subtract separately labelled hits from the generic HP drop for this frame.
  const labelledHit = new Map();
  for (const e of events) if (e.type === 'shatter' && seats[e.victim]) {
    const damage = shatterDamage(e, f0);
    const key = `${frameAt(e.tick)}:${e.victim}`;
    labelledHit.set(key, (labelledHit.get(key) || 0) + (damage ?? 0));
    floaters.push({ tick: e.tick + 0.3, seat: e.victim, text: damage == null ? '碎冰' : `碎冰 -${damage}`, cls: 'freeze', life: 16, dy: -22 });
  }
  for (const s of seats) {
    for (const f of s.falls) {
      const key = `${frameAt(f.tick)}:${s.seat}`;
      labelledHit.set(key, (labelledHit.get(key) || 0) + f.damage);
      floaters.push({ tick: f.bottom, seat: s.seat, text: `${VOID_MAPS.includes(f0.map) ? '坠落' : '坠坑'} -${f.damage}`, cls: 'dmg big fall', life: 17 });
    }
  }
  for (let k = 0; k + 1 < frames.length; k++) {
    for (let s = 0; s < nSeats; s++) {
      if (chainHit.has(`${k}:${s}`)) continue;
      const a = frames[k].players[s], b = frames[k + 1].players[s];
      const drop = a.hp - b.hp - (labelledHit.get(`${k}:${s}`) || 0);
      if (drop >= 8) floaters.push({ tick: ticks[k + 1] - 1, seat: s, text: `-${drop}`, cls: drop >= 30 ? 'dmg big' : 'dmg' });
    }
  }
  for (const s of seats) if (s.ko) floaters.push({ tick: s.ko._fall ? s.ko._fall.bottom + 1 : s.ko.tick + 1, seat: s.seat, text: '倒下！', cls: 'ko', life: 16, dy: s.ko._fall ? 26 : 0 });
  for (const info of tornadoes.values()) {
    const text = { blown: '吹散！', pit: '掉进坑里！', magma: '被熔岩吞掉！' }[info.why];
    if (text) floaters.push({ tick: info.end + (info.why === 'blown' ? 0.5 : 2), at: [info.x, info.y, 1.5], text, cls: 'push big', life: 15 });
  }
  for (const s of seats) for (const r of s.roots) floaters.push({ tick: r.start, seat: s.seat, text: '冻住！', cls: 'freeze', life: 14 });
  for (const s of seats) {
    for (const c of s.status) {
      const text = { ignite: '着火！', douse: '熄灭', dry: { gust: '吹干', brazier: '烤干' }[c.how] || '蒸干', wet: c.how !== 'water' ? '湿身' : '' }[c.kind];
      if (text && !s.falls.some((f) => f.tick === c.tick)) floaters.push({ tick: c.tick + 0.3, seat: s.seat, text, cls: `st-${c.kind}`, life: 13, dy: c.how === 'gust' ? -22 : 0 }); // above a gust's own text
    }
  }
  for (const s of seats) {
    for (const p of s.pushes) {
      if (p.kind !== 'gust' && p.kind !== 'jet' && p.kind !== 'waterball') continue;
      if (p.kind === 'gust' && p.ml > 0 && !p.fell) floaters.push({ tick: p.tick + 0.5, seat: s.seat, text: '击飞！', cls: 'push big', life: 12 });
      if (p.impact > 0) floaters.push({ tick: p.tick + p.ml + 0.5, seat: s.seat, text: `撞墙 -${p.impact}`, cls: 'dmg big', life: 16, dy: p.kind === 'jet' ? -24 : 0 });
    }
  }
  // a jet that shoves someone into water, fire or magma
  for (const s of seats) {
    for (const p of s.pushes) {
      if (p.ml < 1 || p.kind === 'gust' || p.fell) continue;
      const hz = hazardAt(frames[frameAfter(p.tick)], p.to[0], p.to[1], W) || hazardAt(frames[frameAt(p.tick)], p.to[0], p.to[1], W);
      p.hazard = hz;
      const text = { lake: '落水！', puddle: '击退', fire: '推进火里！', magma: '推进熔岩！' }[hz] || '击退';
      floaters.push({ tick: p.tick + p.ml, seat: s.seat, text, cls: hz && hz !== 'puddle' ? 'push big' : 'push', life: 14 });
    }
  }
  floaters.sort((a, b) => a.tick - b.tick);

  const R0 = {
    bundle, frames, ticks, W, H, N, TR, signals, events, evTicks, endTick, tEnd: endTick + TAIL_TICKS, nSeats, teams, teamSize, teamNames, teamColors,
    seats, fxSince, terSince, floaters, endEv, spears, v2, iceSince, iceBallAt, iceBallBy, hasIce: iceSince.length > 0, shotById,
    freezeWarnings, freezeDelay: f0.freezeDelay, fireRadius: f0.fireRadius,
    tornadoes, kindChanges, blownAt, tornadoRadius: f0.tornadoRadius ?? 0, rainRadius: f0.rainRadius ?? 1, towerHp: f0.towerHp ?? 60,
    rains, collapses, towerHits, hasStatus, WET, BURN, tornadoTicks, pitStun: PIT_STUN, pitSafe: f0.pitSafeTicks ?? 20,
    frozenTicks: f0.frozenTicks ?? 60, wallTicks: f0.wallTicks ?? 60,
    rootSafe: f0.rootSafeTicks ?? 15,
    cx: (W - 1) / 2, cy: (H - 1) / 2, orbs, orbAt: f0.orbX === undefined ? null : [f0.orbX, f0.orbY],
    mapId: f0.map, ringStart: f0.ringStart ?? 700, ringEvery: f0.ringEvery ?? 60, maxHp: f0.hp || 100,
    slots: f0.slots || 3, energyCap: f0.energyCap || f0.chargeCap || 12, spearMax: f0.spearMax || 8,
    flameRange: f0.flameRange || 3, theme,
  };
  // the elements everybody starts with: shown only when they are the same for all
  const opening = f0.players.map((p) => (p.sl || []).map((x) => x[0]).join());
  R0.opening = !small && v2 && opening[0] && opening.every((o) => o === opening[0]) ? f0.players[0].sl.map((x) => x[0]) : [];
  // the opening card hangs over the middle of the board until 2.6 s, or until somebody gets near it
  const close = small ? null : frames.find((f) => f.players.some((p) => Math.abs(p.x - R0.cx) <= 5 && p.y - R0.cy >= -2 && p.y - R0.cy <= 5.3));
  R0.cardEnd = small ? 0 : Math.max(0.8, Math.min(2.6, close ? close.tick / TR : 2.6));
  R0.mapName = MAP_NAME[R0.mapId] || R0.mapId || '地图';
  R0.isVoid = VOID_MAPS.includes(R0.mapId);
  R0.pit = R0.isVoid ? '虚空' : '坑里';
  R0.layerCells = [];
  for (let i = 0; i < N; i++) {
    const x = i % W, y = (i / W) | 0;
    const L = Math.min(x, y, W - 1 - x, H - 1 - y);
    (R0.layerCells[L] ||= []).push(i);
  }
  R0.feed = buildFeed(R0);
  R0.teamOut = events.filter((e) => e.type === 'team_out');
  R0.floaterTicks = floaters.map((f) => f.tick);
  R0.feedTicks = R0.feed.map((f) => f.tick);
  return R0;
}

// A tower by where it stands on the map (the four towers sit in the four quarters).
function towerName(R0, x, y) {
  const ns = y < R0.cy - 0.5 ? '北' : y > R0.cy + 0.5 ? '南' : '';
  const ew = x < R0.cx - 0.5 ? '西' : x > R0.cx + 0.5 ? '东' : '';
  return `${ew}${ns}${ew || ns ? '的' : ''}塔`;
}

function teamName(R0, team) {
  if (R0.teamSize <= 1) {
    const s = R0.seats.find((x) => x.team === team);
    return s ? who(s) : `${team + 1} 队`;
  }
  return `<span class="who" style="--team:${R0.teamColors[team]}">${esc(R0.teamNames[team])}</span>`;
}
function who(s) { return s ? `<span class="who" style="--team:${s.color}">${esc(s.label)}</span>` : '?'; }

function frameIndexOf(R0, t) { return Math.max(0, lowerBound(R0.ticks, t) - 1); }

function shatterDamage(e, first) {
  return Number.isFinite(e.damage) ? e.damage : Number.isFinite(first?.shatterDamage) ? first.shatterDamage : null;
}

function ringSupplyNote(sources) {
  if (!Array.isArray(sources)) return '';
  const kinds = ['bolt', 'wind'].filter(kind => sources.some(s => s?.[2] === kind));
  return kinds.length ? '可取' + kinds.map(kind => kind === 'bolt' ? '雷' : '风').join('、') + '，踩上仍掉血' : '';
}

function buildFeed(R0) {
  const out = [];
  const S = (i) => R0.seats[i];
  const names = (arr) => arr.map((v) => who(S(v))).join('、');
  const fellAt = (v, t) => !!(S(v) && S(v).falls.some((f) => f.tick === t));
  const lastFlame = {};
  const zapLine = (e, what) => {
    const t = e.tick;
    const k = Math.min(R0.frames.length - 1, frameIndexOf(R0, t) + 1);
    const ch = R0.frames[k].terrain[e.y * R0.W + e.x];
    const where = ch === '~' ? '湖里' : '水洼';
    const v = e.victims || [];
    const self = v.includes(e.seat) ? '（连自己也电到了）' : '';
    const kos = R0.events.filter((x) => x.type === 'ko' && x.tick === t && x.cause === 'zap').length;
    e._kos = kos;
    const html = v.length
      ? `${who(S(e.seat))} 的${what}进${where}，电到 ${v.length} 人${kos ? `，${kos} 人倒下` : ''}${self}`
      : `${who(S(e.seat))} 的${what}进${where}，${e.cells} 格水带电`;
    out.push({ tick: t, kind: 'zap', icon: '电', html, marker: 'zap' });
  };
  for (const e of R0.events) {
    const t = e.tick;
    if (e.type === 'zap') {
      zapLine(e, '落雷劈');
    } else if (e.type === 'spear_hit') {
      if (e.zap) zapLine(e, '雷枪打');
      else if (e.victims && e.victims.length) {
        out.push({ tick: t, kind: 'bolt', icon: '枪', html: `${who(S(e.seat))} 的雷枪命中 ${names(e.victims)}${e.damage ? `（-${e.damage}）` : ''}`, marker: 'spear' });
      }
    } else if (e.type === 'jet') {
      const v = e.victim;
      if (v !== null && v !== undefined && S(v)) {
        const push = S(v).pushes.find((p) => p.tick === t);
        if (e.charge) {
          out.push({ tick: t, kind: 'zap', icon: '雷', html: `${who(S(e.seat))} 的雷水柱打中 ${who(S(v))}（雷 -${e.damage}${e.impact ? `，撞墙 -${e.impact}` : ''}）${(e.zapped || []).length ? `，水里还电到 ${names(e.zapped)}` : ''}`, marker: 'zap' });
          continue;
        }
        if (push && push.fell) continue; // the `fall` line says it
        const place = push && push.ml > 0 ? { lake: '湖里', puddle: '水洼里', fire: '火里', magma: '熔岩里' }[push.hazard] : null;
        const html = !push || push.ml < 1 ? `${who(S(e.seat))} 的水枪打中 ${who(S(v))}`
          : place ? `${who(S(e.seat))} 的水枪把 ${who(S(v))} 推进${place}`
            : `${who(S(e.seat))} 的水枪把 ${who(S(v))} 推开 ${push.ml} 格`;
        const big = push && (push.hazard === 'lake' || push.hazard === 'fire' || push.hazard === 'magma');
        out.push({ tick: t, kind: 'water', icon: '水', html: push && push.impact ? `${html}，撞墙 -${push.impact}` : html, marker: big ? 'jet' : undefined });
      } else if (e.charge) {
        out.push({ tick: t, kind: 'zap', icon: '雷', html: `${who(S(e.seat))} 的雷水柱${(e.zapped || []).length ? `让 ${e.cells} 格水带电，电到 ${names(e.zapped)}` : '打空了'}`, marker: 'zap' });
      } else if (e.doused >= 3) {
        out.push({ tick: t, kind: 'water', icon: '水', html: `${who(S(e.seat))} 的水枪浇灭 ${e.doused} 格火` });
      }
    } else if (e.type === 'flame') {
      // one line per spray: a victim is new when the same sprayer has not burnt them in the last 6 ticks
      const fresh = (e.victims || []).filter((v) => !(lastFlame[`${e.seat}:${v}`] >= t - 6));
      for (const v of e.victims || []) lastFlame[`${e.seat}:${v}`] = t;
      if (fresh.length) out.push({ tick: t, kind: 'fire', icon: '火', html: `${who(S(e.seat))} 喷火烧到 ${names(fresh)}` });
    } else if (e.type === 'freeze_cast') {
      out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 锁定 (${Number(e.x)}, ${Number(e.y)})，${Number(e.due) - t} tick 后冰冻` });
    } else if (e.type === 'freeze') {
      const kb = Math.max(0, lowerBound(R0.ticks, t) - 1);
      for (const id of e.balls || []) {
        // the thrower: the cast event (newer replays carry the shot id), else the ball's owner while still water
        const cast = R0.events.find((x) => x.type === 'cast' && x.id === id);
        const sh = R0.shotById.get(id);
        const owner = cast ? cast.seat : sh && sh.sk !== 'iceball' ? sh.o : null;
        const whose = owner === e.seat ? '自己的水球' : owner !== null && S(owner) ? `${who(S(owner))} 的水球` : '水球';
        out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 把${whose}冻成了冰球`, marker: 'freeze' });
      }
      const v = e.victims || [];
      if (v.length) out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 的冰冻冻住了 ${names(v)}`, marker: v.length >= 2 ? 'freeze' : undefined });
      else {
        const ter = R0.frames[kb].terrain;
        const water = (e.cells || []).filter(([x, y]) => isWaterCh(ter[y * R0.W + x])).length;
        const lake = (e.cells || []).some(([x, y]) => ter[y * R0.W + x] === '~');
        if (water >= 3) out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 冻住 ${water} 格${lake ? '湖面' : '水面'}` });
      }
    } else if (e.type === 'shield') {
      const n = (e.cells || []).length;
      out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 立起冰盾${n && n < 3 ? `（${n} 格冰墙）` : ''}` });
    } else if (e.type === 'shield_block') {
      const SK = { fireball: '火球', waterball: '水球', iceball: '冰球' };
      const whoCast = e.seat !== null && e.seat !== undefined && S(e.seat) ? `${who(S(e.seat))} 的` : '';
      const melted = e.skill === 'fireball' ? '，冰墙融化' : '';
      out.push({ tick: t, kind: 'ice', icon: '盾', html: `${whoCast}${SK[e.skill] || '投射物'}被冰墙挡住${melted}` });
    } else if (e.type === 'shatter' && S(e.victim)) {
      const by = e.by !== null && e.by !== undefined && S(e.by) ? `${who(S(e.by))} 打碎了 ` : '';
      const damage = shatterDamage(e, R0.frames[0]);
      const hit = damage == null ? '' : `（碎冰 -${damage}）`;
      const html = by ? `${by}${who(S(e.victim))} 身上的冰${hit}` : `${who(S(e.victim))} 冰碎受伤${hit}`;
      out.push({ tick: t, kind: 'ice', icon: '碎', html, marker: 'freeze' });
    } else if (e.type === 'ice_blast' && e.victims && e.victims.length) {
      out.push({ tick: t, kind: 'ice', icon: '冰', html: `${who(S(e.seat))} 的冰球砸中了 ${names(e.victims)}`, marker: 'freeze' });
    } else if (e.type === 'gust') {
      const flown = (e.pushed || []).filter((p) => (Math.max(Math.abs(p[3] - p[1]), Math.abs(p[4] - p[2])) > 0 || p[5] > 0) && !fellAt(p[0], t));
      if (flown.length) {
        const hit = flown.filter((p) => p[5] > 0);
        const slam = hit.map(([v, , , , , imp]) => (flown.length > 1 ? `${who(S(v))} ` : '') + `撞墙 -${imp}`).join('，');
        const big = hit.length > 0 || flown.length >= 2;
        out.push({ tick: t, kind: 'wind', icon: '风', html: `${who(S(e.seat))} 的风压把 ${names(flown.map((p) => p[0]))} 吹飞${slam ? `，${slam}` : ''}`, marker: big ? 'wind' : undefined });
      }
      if ((e.blown || []).length) {
        const SK = { fireball: '火球', waterball: '水球', iceball: '冰球', spear: '雷枪' };
        const what = e.blown.map((id) => {
          const sp = R0.spears.find((q) => q.id === id), sh = R0.shotById.get(id);
          const owner = sp ? sp.seat : sh ? sh.o : null, sk = sp ? 'spear' : sh ? sh.sk : '';
          return `${owner !== null && S(owner) ? `${who(S(owner))} 的` : ''}${SK[sk] || '投射物'}`;
        }).join('、');
        out.push({ tick: t, kind: 'wind', icon: '风', html: `${who(S(e.seat))} 的风压吹散了 ${what}` });
      }
      for (const [id, ax, ay, bx, by, cut] of e.tornadoes || []) {
        const info = R0.tornadoes.get(id);
        if (!info) continue;
        const own = info.o === e.seat, whose = own ? '自己的龙卷风' : `${who(S(info.o))} 的龙卷风`;
        const moved = ax !== bx || ay !== by, gone = info.end === t ? info.why : null;
        const html = gone === 'pit' ? `${who(S(e.seat))} 的风压把${own ? '' : ' '}${whose}推进${R0.pit}，散了`
          : gone === 'magma' ? `${who(S(e.seat))} 的风压把${own ? '' : ' '}${whose}推进熔岩，散了`
            : gone === 'blown' ? `${who(S(e.seat))} 的风压吹散了 ${whose}`
              : moved || cut ? `${who(S(e.seat))} 的风压${moved ? '推开' : '削弱'}${own ? '' : ' '}${whose}${cut ? `（少 ${+(cut / R0.TR).toFixed(1)} 秒）` : ''}` : '';
        if (html) out.push({ tick: t, kind: 'wind', icon: '风', html, marker: gone === 'pit' || gone === 'magma' || gone === 'blown' ? 'wind' : undefined });
      }
    } else if (e.type === 'fall') {
      const by = e.by === e.seat ? '自己' : e.by !== null && e.by !== undefined && S(e.by) ? `${who(S(e.by))} ` : '';
      const how = { jet: ['的水枪', '推'], waterball: ['的水球', '震'], gust: ['的风压', '吹'], tornado: ['的龙卷风', '甩'] }[e.how] || ['', '推'];
      const html = by && how[0]
        ? (e.by === e.seat ? `${who(S(e.seat))} 被自己${how[0]}${how[1]}进${R0.pit}（-${e.damage}）` : `${by}${how[0]}把 ${who(S(e.seat))} ${how[1]}进${R0.pit}（-${e.damage}）`)
        : `${who(S(e.seat))} 掉进${R0.pit}（-${e.damage}）`;
      out.push({ tick: t, kind: 'fall', icon: R0.isVoid ? '坠' : '坑', html, marker: 'fall' });
    } else if (e.type === 'tornado') {
      out.push({ tick: t, kind: 'wind', icon: '风', html: `${who(S(e.seat))} 召唤龙卷风` });
    } else if (e.type === 'tornado_hit' && (e.thrown || []).length) {
      const KN = { fire: '火龙卷', water: '水龙卷', plain: '龙卷风', storm: '雷暴龙卷' };
      const hit = e.thrown.filter((p) => !fellAt(p[0], t)); // those it threw into a pit have their own line
      const flown = hit.filter((p) => p[1] !== p[3] || p[2] !== p[4]).length;
      if (hit.length) out.push({ tick: t, kind: e.kind === 'fire' ? 'fire' : 'wind', icon: '风', html: `${who(S(e.seat))} 的${KN[e.kind] || '龙卷风'}${flown === hit.length ? '卷飞了' : '击中了'} ${names(hit.map((p) => p[0]))}（-${e.damage}）`, marker: e.kind === 'fire' ? 'wind' : undefined });
    } else if (e.type === 'chain') {
      const hops = e.hops || [];
      if (hops.length) {
        const first = hops[0], rest = hops.slice(1);
        const zap = hops.some((h) => h[4] > 0);
        let html = `${who(S(e.seat))} 的雷链打中 ${who(S(first[0]))}（-${first[3]}）`;
        if (rest.length) html += `，跳到 ${rest.map((h) => `${who(S(h[0]))}（-${h[3]}）`).join('、')}`;
        if (zap) html += '，打进水里电到一片';
        out.push({ tick: t, kind: 'bolt', icon: '链', html, marker: hops.length >= 3 || zap ? 'chain' : undefined });
      } else out.push({ tick: t, kind: 'bolt', icon: '链', html: `${who(S(e.seat))} 的雷链落空` });
    } else if (e.type === 'rain') {
      out.push({ tick: t, kind: 'water', icon: '雨', html: `${who(S(e.seat))} 召来雨云，降雨` });
    } else if (e.type === 'tower_hit' && e.damage >= 10) {
      out.push({ tick: t, kind: 'fire', icon: '塔', html: `${e.by !== null && e.by !== undefined && S(e.by) ? `${who(S(e.by))} 打中` : ''}${towerName(R0, e.x, e.y)}（-${e.damage}，剩 ${e.hp}）` });
    } else if (e.type === 'collapse') {
      const v = e.victims || [];
      const html = `${towerName(R0, e.x, e.y)}倒塌${e.by !== null && e.by !== undefined && S(e.by) ? `（${who(S(e.by))} 的最后一击）` : ''}${v.length ? `，砸中 ${names(v)}` : ''}${e.burning ? '，着火的木头散了一地' : ''}`;
      out.push({ tick: t, kind: 'ko', icon: '塌', html, marker: 'collapse' });
    } else if (e.type === 'storm') {
      out.push({ tick: t, kind: 'bolt', icon: '雷', html: `${who(S(e.seat))} 的落雷劈中 ${who(S(e.owner))} 的龙卷风，变成雷暴龙卷`, marker: 'chain' });
    } else if (e.type === 'blown' && (e.shots || []).length) {
      const SK = { fireball: '火球', waterball: '水球', iceball: '冰球', spear: '雷枪' };
      const what = e.shots.map((id) => { const sp = R0.spears.find((q) => q.id === id), sh = R0.shotById.get(id); const o = sp ? sp.seat : sh ? sh.o : null; return `${o !== null && S(o) ? `${who(S(o))} 的` : ''}${SK[sp ? 'spear' : sh ? sh.sk : ''] || '投射物'}`; }).join('、');
      out.push({ tick: t, kind: 'wind', icon: '风', html: `风压挡住，吹散了 ${what}` });
    } else if (e.type === 'jet' && e.wind && !(e.victim !== null && e.victim !== undefined)) {
      out.push({ tick: t, kind: 'wind', icon: '风', html: `${who(S(e.seat))} 的水枪被风压挡住` });
    } else if (e.type === 'swap') {
      const el = EL_CN[e.el] || e.el, lost = EL_CN[e.lost] || e.lost;
      out.push({ tick: t, kind: 'swap', icon: '换', html: `${who(S(e.seat))} 取${el}，挤掉了槽里的${lost}` });
    } else if (e.type === 'ko') {
      const cause = {
        fireball: '被火球砸倒', fire: '被火烧倒', zap: '被电倒', strike: '被落雷劈倒', magma: '掉进熔岩倒下',
        flame: '被喷火烧倒', waterball: '被水球砸倒', jet: '被水枪打倒', surge: '被雷水柱击倒', spear: '被雷枪射倒', freeze: '被冰冻击倒', shatter: '被碎冰击倒', iceball: '被冰球砸倒',
        gust: '被风压撞倒', tornado: '被龙卷风卷倒', chain: '被雷链打倒', collapse: '被倒塌的塔砸倒', burning: '被烧死',
        fall: R0.isVoid ? '坠入虚空' : '摔死在坑里',
      }[e.cause] || '倒下';
      let tail = '';
      if (e.kind === 'enemy' && e.by !== null && e.by !== undefined) tail = `（击杀者 ${who(S(e.by))}）`;
      else if (e.kind === 'self') tail = '（自己害的）';
      else if (e.kind === 'team') tail = '（被队友误伤）';
      else if (e.kind === 'env') tail = '（环境）';
      out.push({ tick: t, kind: 'ko', icon: 'KO', html: `${who(S(e.seat))} ${cause}${tail}`, marker: 'ko' });
    } else if (e.type === 'blast' && e.victims && e.victims.length) {
      out.push({ tick: t, kind: 'fire', icon: '火', html: `${who(S(e.seat))} 的火球砸中 ${names(e.victims)}` });
    } else if (e.type === 'strike' && e.victims && e.victims.length) {
      out.push({ tick: t, kind: 'bolt', icon: '雷', html: `${who(S(e.seat))} 的落雷劈中 ${names(e.victims)}` });
    } else if (e.type === 'splash') {
      const hit = (e.victims || []).filter((v) => !fellAt(v, t));
      const slam = (e.pushed || []).filter((p) => p[5] > 0 && !fellAt(p[0], t));
      if (hit.length) {
        const extra = slam.map(([v, , , , , imp]) => (hit.length > 1 ? `${who(S(v))} ` : '') + `撞墙 -${imp}`).join('，');
        out.push({ tick: t, kind: 'water', icon: '水', html: `${who(S(e.seat))} 的水球砸中 ${names(hit)}${extra ? `，${extra}` : ''}` });
      } else if (e.doused >= 3) {
        out.push({ tick: t, kind: 'water', icon: '水', html: `${who(S(e.seat))} 的水球浇灭 ${e.doused} 格火` });
      }
    } else if (e.type === 'side_orb_take') {
      out.push({ tick: t, kind: 'orb', icon: '珠', html: `${who(S(e.seat))} 拾取小珠，已有元素充满` });
    } else if (e.type === 'orb_take') {
      out.push({ tick: t, kind: 'orb', icon: '珠', html: `${who(S(e.seat))} 抢到宝珠：血量 +${e.hp}，元素全满`, marker: 'orb' });
    } else if (e.type === 'ring') {
      const note = ringSupplyNote(e.sources);
      out.push({ tick: t, kind: 'ring', icon: '圈', html: `熔岩圈第 ${e.layer + 1} 圈${note ? ' · ' + note : ''}`, marker: 'ring' });
    } else if (e.type === 'team_out') {
      out.push({ tick: t, kind: 'out', icon: '出', html: `${teamName(R0, e.team)} 出局，第 ${e.place} 名`, marker: 'team_out' });
    } else if (e.type === 'match_end') {
      const win = (e.ranks || [])[0];
      const reason = { last_team: '', all_out: '（同归于尽）', time: '（时间到）' }[e.reason] ?? '';
      const html = e.reason === 'all_out' && !(e.alive || []).some(Boolean)
        ? `全员倒下，比赛结束${reason}`
        : `${teamName(R0, win)} 获胜${reason}`;
      out.push({ tick: t, kind: 'end', icon: '胜', html });
    }
  }
  // statuses: caught fire, soaked by an attack, put out, dried (one line per seat and kind every 5 s)
  const HOW = { fireball: '火球', flame: '喷火', tornado: '龙卷风', jet: '水枪', splash: '水球', rain: '雨' };
  for (const S2 of R0.seats) {
    const last = {};
    for (const c of S2.status) {
      if (last[c.kind] !== undefined && c.tick - last[c.kind] < 50) continue;
      if (c.kind === 'wet' && c.how === 'water') continue; // walking into water: not news
      last[c.kind] = c.tick;
      const how = c.how === 'tornado' ? (c.kind === 'ignite' || c.kind === 'dry' ? '火龙卷' : '水龙卷') : HOW[c.how] || '';
      const by = c.by !== null && c.by !== undefined && S(c.by) ? `${who(S(c.by))} 的${how}` : '';
      const html = c.how === 'brazier' ? `${who(S2)} 在火盆边烤干了`
        : c.how === 'gust' ? (c.by === S2.seat ? `${who(S2)} 用风压吹干了自己` : `${who(S2)} 被 ${who(S(c.by))} 的风压吹干`)
        : c.kind === 'ignite' ? `${who(S2)} 着火了${by ? `（被${by}点着）` : ''}`
        : c.kind === 'wet' ? `${who(S2)} 湿身${by ? `（${by}）` : ''}`
          : c.kind === 'douse' ? `${who(S2)} 身上的火被浇灭${by ? `（${by}）` : c.how === 'water' ? '（跳进了水里）' : ''}`
            : `${who(S2)} 被蒸干${by ? `（${by}）` : '（踩到了火）'}`;
      out.push({ tick: c.tick, kind: c.how === 'gust' ? 'wind' : c.kind === 'ignite' || c.kind === 'dry' ? 'fire' : 'water', icon: c.kind === 'ignite' ? '燃' : c.kind === 'dry' ? (c.how === 'gust' || c.how === 'brazier' ? '干' : '蒸') : '湿', html });
    }
  }
  // tornadoes taking up fire or water
  for (const c of R0.kindChanges || []) {
    if (c.to === 'plain' || c.to === 'storm') continue;
    const html = `${who(S(c.o))} 的龙卷风${c.to === 'fire' ? '吸火变成火龙卷' : '吸水变成水龙卷'}`;
    out.push({ tick: c.tick, kind: c.to === 'fire' ? 'fire' : 'water', icon: '风', html, marker: c.to === 'fire' ? 'wind' : undefined });
  }
  out.sort((a, b) => a.tick - b.tick);
  return out;
}

const board = { group: null, owned: [], moving: [], finials: [], pits: [] };
const tmpM = new THREE.Matrix4();
const tmpQ = new THREE.Quaternion();
const tmpV = new THREE.Vector3();
const tmpS = new THREE.Vector3();
const tmpC = new THREE.Color();
const UP = new THREE.Vector3(0, 1, 0);

function wx(x) { return x - R.cx; }
function wz(y) { return y - R.cy; }

// ---------------------------------------------------------------------------------------------------------------
// Map themes: the same board in different places. A theme sets the palette, the floor, the walls, what the board stands in
// and the light. What matters for play (fire, puddles, ice, magma, team rings, warnings) looks the same everywhere,
// so a theme's ground has to stay calm: nothing on it glows orange and no line on it moves.
// ---------------------------------------------------------------------------------------------------------------

const BASE_THEME = {
  accent: '#9be37a',
  light: { sky: 0xc4d6ff, ground: 0x3b2c24, hemi: 1.05, key: 0xffe4c0, keyI: 2.3, rim: 0x86a8ff, rimI: 0.75 },
  floor: { cut: 'flag', base: '#a39b8a', spots: ['#8e8676', '#b5ad9c', '#968d7c', '#aaa292'], seam: 'rgba(60,52,44,0.55)', shine: 'rgba(255,250,235,0.18)', edge: 'rgba(40,30,20,0.35)' },
  grass: { base: '#5c9136', spots: ['#4d8030', '#6da345', '#78ae4c', '#568734'], blades: ['#88c94e', '#3f7a22', '#9ad45c', '#4f8c2a'], root: [0.2, 0.42, 0.1], tip: [0.5, 0.82, 0.22] },
  wall: { shape: 'block', base: '#7a8090', tint: [-6, 0, 14], bright: 1, spots: ['#5d6372', '#9298a8', '#6c7282'] },
  stone: 0xffffff, metal: 0x2b2d33, accentMetal: 0xc97a3a, roof: [0.54, 0.23, 0.16], ash: 1,
  water: [[0.05, 0.28, 0.42], [0.12, 0.5, 0.62], [0.22, 0.52, 0.72], [0.42, 0.72, 0.88]], // lake dark and light, puddle dark and light
};
// `sky`: backdrop shader and what stands around the board; `cliff`: what the land ends in (without it: the plain
// slab, and pits are holes in it); `abyss`: pits are one open space below the land; `ink`: lines inlaid in the floor
// across the whole board; `motes`: what drifts in the air; `mist`: cloud banks below the land; `bloom`: flowers.
const THEMES = {
  meadow: {
    sky: 'NIGHT', bloom: [0xfff2b0, 0xffb7d8, 0xd9c2ff],
    motes: { n: 30, rgb: [0.8, 1, 0.42], size: 0.17, y: [0.3, 1.7], speed: 0.09, sway: 0.7, a: 0.95, blink: 1 },
  },
  skyisles: {
    accent: '#8fd0ff', sky: 'CLOUDS', abyss: true, bloom: [0xffffff, 0xffc2d8, 0xffe9a0],
    light: { sky: 0xc4e2ff, ground: 0x7a78a8, hemi: 1.25, key: 0xffdcae, keyI: 2.5, rim: 0xa4c2ff, rimI: 0.8 },
    floor: { cut: 'flag', base: '#c0ab89', spots: ['#ad9875', '#d2bf9d', '#b7a381', '#c9b691'], seam: 'rgba(84,78,44,0.6)', shine: 'rgba(255,248,225,0.3)', edge: 'rgba(70,52,30,0.34)' },
    grass: { base: '#58a544', spots: ['#49923a', '#6bb84f', '#7cc65a', '#4f9b40'], blades: ['#95df62', '#3f8a2c', '#b2ec74', '#55a63a'], root: [0.16, 0.42, 0.1], tip: [0.55, 0.92, 0.28] },
    cliff: { rows: 'rock', deep: 3.6, gap: 0.62, trim: 0xfff0cc, top: 0x9c7f5c, low: 0x5c4a52, haze: 0x3a68a6, fog: [0.35, 3.4] },
    ink: { draw: 'sun', rgb: ['#8e5f30', '#2f8894'], a: 0.55, glow: 0 },
    motes: { n: 34, rgb: [1, 0.86, 0.9], size: 0.085, y: [1.9, -0.6], speed: 0.07, sway: 1.2, a: 0.9, kind: 4, solid: 1 },
    mist: { n: 9, y: -2.4, rgb: [0.86, 0.9, 1], a: 0.34 },
  },
  astral: {
    accent: '#e3a6ff', sky: 'ASTRAL', abyss: true, bloom: [0x9ffbff, 0xff9bea],
    light: { sky: 0xbdb8ff, ground: 0x35205c, hemi: 1.2, key: 0xe0d9ff, keyI: 2.0, rim: 0xff8ae0, rimI: 0.9 },
    floor: { cut: 'mosaic', base: '#615f90', spots: ['#555382', '#6f6d9f', '#5b598a', '#7775a8'], seam: 'rgba(22,16,50,0.75)', shine: 'rgba(246,214,146,0.4)', edge: 'rgba(20,12,48,0.4)' },
    grass: { base: '#2f7f84', spots: ['#276d74', '#3b9296', '#46a5a4', '#2b767c'], blades: ['#74e6d2', '#22616a', '#9af5de', '#389296'], root: [0.06, 0.28, 0.34], tip: [0.42, 0.95, 0.82] },
    cliff: { rows: 'shard', deep: 1.25, gap: 0.34, trim: 0xff9df0, trimGlow: 0.9, top: 0x7a54c8, low: 0x2a1766, haze: 0x2a1060, fog: [0.5, 1.6] },
    ink: { draw: 'stars', rgb: ['#f2cf86', '#9fe4ff'], a: 0.62, glow: 0.4 },
    stone: 0xb9b4e6, metal: 0x3a3560, accentMetal: 0xe2b45a,
    motes: { n: 44, rgb: [0.86, 0.62, 1], size: 0.15, y: [-0.8, 1.8], speed: 0.08, sway: 0.5, a: 0.8, blink: 1 },
  },
  frost: {
    accent: '#a5e8ff', sky: 'ICEFIELD',
    light: { sky: 0xcfe4ff, ground: 0x3c4c72, hemi: 1.0, key: 0xeaf1ff, keyI: 1.85, rim: 0x86ffd6, rimI: 0.8 },
    floor: { cut: 'marble', base: '#5d7695', spots: ['#536c8b', '#69829f', '#4f6786', '#728ba7'], seam: 'rgba(28,44,74,0.7)', shine: 'rgba(232,246,255,0.42)', edge: 'rgba(22,36,66,0.36)' },
    grass: { base: '#4f9486', spots: ['#458577', '#5ca595', '#6db5a4', '#4a8d7f'], blades: ['#b4ecd8', '#3d786b', '#e2fbf2', '#63ab98'], root: [0.14, 0.4, 0.34], tip: [0.78, 0.98, 0.92] },
    wall: { shape: 'column', base: '#a3b2c8', spots: ['#8f9fb8', '#b9c6d8', '#9aaac1'] },
    cliff: { rows: 'ice', deep: 2.3, foot: 2.3, gap: 1, flat: true, trim: 0xdfeefa, top: 0x9fd0ee, low: 0x3f78ac, haze: 0x2a5c88, fog: [0.8, 2.6] },
    ink: { draw: 'flake', rgb: ['#cfe6f7', '#a9d0ec'], a: 0.36, glow: 0.03 },
    stone: 0xd6e2f4, metal: 0x3a4a63, accentMetal: 0xb9c9de, roof: [0.2, 0.36, 0.62], water: [[0.015, 0.15, 0.36], [0.05, 0.34, 0.58], [0.03, 0.33, 0.68], [0.13, 0.56, 0.92]],
    motes: { n: 90, rgb: [0.95, 0.98, 1], size: 0.075, y: [5.5, 0], speed: 0.1, sway: 0.8, a: 0.85, solid: 1 },
  },
  ember: {
    accent: '#ffab5e', sky: 'LAVA',
    light: { sky: 0xd6d2dc, ground: 0x5a3028, hemi: 1.12, key: 0xffddba, keyI: 2.3, rim: 0xff7a3a, rimI: 0.9 },
    floor: { cut: 'plate', base: '#5b5b66', spots: ['#50505b', '#666672', '#555560', '#6d6d7a'], seam: 'rgba(14,10,14,0.85)', shine: 'rgba(255,232,214,0.16)', edge: 'rgba(12,8,12,0.42)', stud: '#b98245' },
    grass: { base: '#8c7c3c', spots: ['#7c6d33', '#9c8c48', '#a99852', '#837436'], blades: ['#d3bc62', '#6c5d29', '#e6d07c', '#95833d'], root: [0.34, 0.27, 0.08], tip: [0.86, 0.74, 0.34] },
    wall: { shape: 'forge', base: '#4a4550', tint: [4, -3, 2], bright: 0.8, spots: ['#3a3540', '#645d6a', '#524c57'] },
    cliff: { rows: 'basalt', deep: 2.4, foot: 2.4, gap: 1, flat: true, trim: 0x9a7f60, top: 0x554a50, low: 0x35282a, haze: 0xa83406, fog: [1.2, 2.6] },
    ink: { draw: 'sigil', rgb: ['#a5865c', '#84705c'], a: 0.55, glow: 0.02 },
    stone: 0x9a8e92, metal: 0x3a3034, accentMetal: 0xc98a44, roof: [0.2, 0.14, 0.16], ash: 1.35,
    motes: { n: 60, rgb: [1, 0.55, 0.16], size: 0.1, y: [-2.2, 3.2], speed: 0.13, sway: 0.9, a: 0.95, out: 1 },
  },
  twin: {
    accent: '#a3f2db', sky: 'NIGHT',
    light: { sky: 0xcdf6eb, ground: 0x304244, hemi: 1.1, key: 0xffefd0, keyI: 2.1, rim: 0x7affdd, rimI: 0.8 },
    floor: { cut: 'mosaic', base: '#63857a', spots: ['#58786e', '#769789', '#67887d', '#527569'], seam: 'rgba(24,56,47,0.65)', shine: 'rgba(248,230,174,0.26)', edge: 'rgba(14,32,28,0.32)' },
    wall: { shape: 'column', base: '#cdc6a4', spots: ['#b2ad8f', '#dfdab9', '#bdb89a'] },
    cliff: { rows: 'masonry', deep: 4, gap: 0.32, flat: true, ragged: 0.1, trim: 0xd8c48a, top: 0x41685f, low: 0x203d3b, haze: 0x102525, fog: [0.1, 2.4] },
    ink: { draw: 'twin', rgb: ['#ffe3a0', '#bdf7da'], a: 0.56, glow: 0.07 },
    stone: 0xeae3c9, metal: 0x234740, accentMetal: 0xd9b968, roof: [0.08, 0.42, 0.34],
    motes: { n: 16, rgb: [1, 0.92, 0.62], size: 0.14, y: [0.3, 1.5], speed: 0.08, sway: 0.5, a: 0.8, blink: 1 },
  },
  spire: {
    accent: '#8fb4ff', sky: 'STORM', abyss: true,
    light: { sky: 0xb9c8f0, ground: 0x2c2e4e, hemi: 1.15, key: 0xe2e8ff, keyI: 2.05, rim: 0xb08aff, rimI: 1.0 },
    floor: { cut: 'brick', base: '#566079', spots: ['#4c566e', '#616b85', '#515b73', '#68738d'], seam: 'rgba(20,24,44,0.75)', shine: 'rgba(214,226,255,0.22)', edge: 'rgba(16,20,40,0.36)' },
    grass: { base: '#4c7a5c', spots: ['#416c50', '#598a69', '#669a76', '#467357'], blades: ['#8cc79a', '#386349', '#a6dcb2', '#50886a'], root: [0.12, 0.32, 0.2], tip: [0.5, 0.84, 0.6] },
    wall: { shape: 'bastion', base: '#8f9ab4', tint: [-4, 4, 20], bright: 1.18, spots: ['#7a86a2', '#a7b2ca', '#8893ad'] },
    cliff: { rows: 'masonry', deep: 5, gap: 0.36, flat: true, ragged: 0.1, trim: 0xa4b0cc, top: 0x464e66, low: 0x2a3046, haze: 0x0d1120, fog: [0.1, 2.4] },
    ink: { draw: 'bolts', rgb: ['#8fd4ee', '#d9b562'], a: 0.46, glow: 0.14 },
    stone: 0xc2cbe4, metal: 0x2c3040, accentMetal: 0xd9a24a,
    motes: { n: 34, rgb: [0.62, 0.9, 1], size: 0.34, y: [0.1, 2.6], speed: 0.22, sway: 0.3, a: 0.75, kind: 3, blink: 1 },
    mist: { n: 8, y: -3.2, rgb: [0.42, 0.48, 0.64], a: 0.4 },
  },
};
// A map this viewer does not know: islands when it is mostly void, the meadow otherwise. Hand-made little maps (the
// skills gallery) stay bare: no backdrop, nothing in the air.
function themeFor(mapId, terrain, small) {
  if (small) return BASE_THEME;
  const pits = terrain.split('H').length - 1;
  return { ...BASE_THEME, ...(THEMES[mapId] || (pits * 6 > terrain.length ? THEMES.skyisles : THEMES.meadow)) };
}

// ---- floor and inlay painting ----

function polyline(g, pts, color, width, close = false) {
  g.strokeStyle = color; g.lineWidth = width; g.beginPath();
  pts.forEach(([x, y], i) => (i ? g.lineTo(x, y) : g.moveTo(x, y)));
  if (close) g.closePath();
  g.stroke();
}
// One floor tile (it is laid in four random rotations).
const FLOOR_CUTS = {
  flag(g, s, r, P) {
    polyline(g, [[0, s * 0.52], [s * 0.47, s * 0.5], [s * 0.5, 0]], P.seam, 3);
    polyline(g, [[s * 0.55, s], [s * 0.47, s * 0.5], [s, s * 0.47]], P.seam, 3);
    polyline(g, [[0, s * 0.54], [s * 0.46, s * 0.52]], P.shine, 2);
  },
  mosaic(g, s, r, P) { // an octagon between four corner squares, a gilt line round it
    const a = s * 0.3, oct = (k) => [[a, k], [s - a, k], [s - k, a], [s - k, s - a], [s - a, s - k], [a, s - k], [k, s - a], [k, a]];
    polyline(g, oct(0), P.seam, 6, true);
    polyline(g, oct(13), P.shine, 2.5, true);
    g.fillStyle = 'rgba(255,255,255,0.5)';
    for (let i = 0; i < 16; i++) g.fillRect(r() * s, r() * s, 2, 2);
  },
  marble(g, s, r, P) { // a polished slab with pale veins in a double frame
    for (let i = 0; i < 5; i++) {
      let x = r() * s, y = -10;
      const pts = [[x, y]];
      while (y < s) { x += (r() - 0.42) * 46; y += 18 + r() * 24; pts.push([x, y]); }
      polyline(g, pts, 'rgba(226,240,255,0.2)', 1 + r() * 3);
    }
    const q = (k) => [[k, k], [s - k, k], [s - k, s - k], [k, s - k]];
    polyline(g, q(3), P.seam, 6, true); polyline(g, q(9), P.shine, 2.5, true); polyline(g, q(26), 'rgba(30,50,84,0.28)', 3, true);
  },
  plate(g, s, r, P) { // one forged plate, its upper edge catching the light, a rivet in each corner
    const q = (k) => [[k, k], [s - k, k], [s - k, s - k], [k, s - k]];
    polyline(g, q(3), P.seam, 8, true); polyline(g, q(30), 'rgba(12,10,14,0.4)', 4, true); polyline(g, q(34), P.shine, 2, true);
    polyline(g, [[10, s - 12], [10, 10], [s - 12, 10]], P.shine, 4);
    for (let i = 0; i < 5; i++) { const x = r() * s, y = r() * s; polyline(g, [[x, y], [x + (r() - 0.5) * 70, y + (r() - 0.5) * 70]], 'rgba(255,240,230,0.07)', 2); }
    for (const [x, y] of q(19)) {
      g.fillStyle = 'rgba(8,6,10,0.8)'; g.beginPath(); g.arc(x, y, 8, 0, 7); g.fill();
      g.fillStyle = P.stud; g.beginPath(); g.arc(x - 1, y - 1, 5, 0, 7); g.fill();
    }
  },
  brick(g, s, r, P) { // running bond, three courses
    for (let y = 0; y < 3; y++) {
      const top = y * s / 3, off = (y % 2) * s / 4;
      for (let x = -1; x < 2; x++) { g.fillStyle = `rgba(${r() < 0.5 ? '255,255,255' : '10,14,34'},${0.03 + r() * 0.08})`; g.fillRect(x * s / 2 + off, top, s / 2, s / 3); }
      polyline(g, [[0, top], [s, top]], P.seam, 5); polyline(g, [[0, top + 5], [s, top + 5]], P.shine, 2);
      for (let x = 0; x < 2; x++) polyline(g, [[x * s / 2 + off, top], [x * s / 2 + off, top + s / 3]], P.seam, 5);
    }
  },
};
// Lines inlaid across the whole board, like the floor of an old observatory. c = pixels per cell, origin at the centre.
const around = (n, f) => { for (let i = 0; i < n; i++) f((i / n) * Math.PI * 2, i); };
const polar = (a, r) => [Math.cos(a) * r, Math.sin(a) * r];
function inkRing(g, c, r, w, col) { g.strokeStyle = col; g.lineWidth = w * c; g.beginPath(); g.arc(0, 0, r * c, 0, Math.PI * 2); g.stroke(); }
function inkStar(g, c, r, n, skip, w, col, turn = 0) { // the {n/skip} star polygon
  around(n, (a) => polyline(g, [polar(a + turn, r * c), polar(a + turn + (skip / n) * Math.PI * 2, r * c)], col, w * c));
}
function inkRunes(g, c, r, n, size, col, seed) { // made-up glyphs standing on a circle: a stem with two or three twigs
  around(n, (a, i) => {
    const q = size * c, w = 0.055 * c;
    g.save(); g.rotate(a); g.translate(0, -r * c);
    polyline(g, [[0, -q], [0, q]], col, w);
    for (let k = 0; k < 3; k++) {
      const y = (k - 1) * 0.75 * q, d = h3(seed, i, k) < 0.5 ? -1 : 1;
      if (h3(seed, i, k + 5) < 0.75) polyline(g, [[0, y], [d * 0.6 * q, y + (h3(seed, i, k + 9) < 0.5 ? -0.5 : 0.5) * q]], col, w);
    }
    g.restore();
  });
}
const INKS = {
  twin(g, c, gold, jade) {
    around(4, (a) => {
      g.save(); g.rotate(a); g.translate(3 * c, 0);
      inkRing(g, c, 3.18, 0.075, gold);
      inkRing(g, c, 2.97, 0.045, jade);
      g.restore();
    });
  },
  sun(g, c, a, b) {
    inkRing(g, c, 1.5, 0.12, a); inkRing(g, c, 4.3, 0.1, a); inkRing(g, c, 4.75, 0.05, b);
    around(16, (q, i) => polyline(g, [polar(q - 0.09, 1.75 * c), polar(q, (i % 2 ? 2.7 : 3.9) * c), polar(q + 0.09, 1.75 * c)], i % 2 ? b : a, 0.07 * c));
    inkRing(g, c, 8.4, 0.05, a); inkRunes(g, c, 8.9, 36, 0.28, b, 5); inkRing(g, c, 9.4, 0.09, a);
  },
  stars(g, c, a, b) {
    inkRing(g, c, 2.1, 0.07, a); inkRing(g, c, 2.5, 0.04, a); inkStar(g, c, 2.1, 8, 3, 0.04, a); inkRing(g, c, 4.15, 0.06, a);
    inkRing(g, c, 9.1, 0.08, a); inkRunes(g, c, 9.6, 40, 0.28, a, 7); inkRing(g, c, 10.1, 0.05, a);
    for (let k = 0; k < 14; k++) { // constellations
      const pts = [polar(h2(k, 61) * 6.28, (k % 3 ? 11 + h2(k, 62) * 2 : 5 + h2(k, 62) * 3) * c)];
      for (let j = 0; j < 4; j++) { const d = polar(h3(k, j, 63) * 6.28, 1.3 * c); pts.push([pts[j][0] + d[0], pts[j][1] + d[1]]); }
      polyline(g, pts, b, 0.03 * c);
      g.fillStyle = b;
      for (const [x, y] of pts) { g.beginPath(); g.arc(x, y, (0.06 + 0.06 * h2(x | 0, 64)) * c, 0, 7); g.fill(); }
    }
  },
  flake(g, c, a, b) {
    around(6, (q) => {
      const at = (r, d) => { const p = polar(q, r * c), o = polar(q + Math.PI / 2, d * c); return [p[0] + o[0], p[1] + o[1]]; };
      polyline(g, [at(1.4, 0), at(9.2, 0)], a, 0.1 * c);
      for (const [r, l] of [[2.6, 1], [4.4, 1.9], [6.2, 1.5], [7.8, 0.9]]) polyline(g, [at(r + l * 0.8, l), at(r, 0), at(r + l * 0.8, -l)], a, 0.08 * c);
    });
    inkStar(g, c, 1.4, 6, 1, 0.1, a); inkStar(g, c, 3.4, 6, 1, 0.05, b); inkRing(g, c, 9.7, 0.1, a); inkRing(g, c, 10.1, 0.04, b);
  },
  sigil(g, c, a, b) {
    inkRing(g, c, 2.4, 0.12, a); inkRing(g, c, 2.9, 0.05, b); inkStar(g, c, 8.1, 8, 3, 0.08, a, Math.PI / 8); inkRing(g, c, 8.3, 0.1, a);
    inkRunes(g, c, 8.9, 32, 0.34, a, 3); inkRing(g, c, 9.5, 0.14, a);
  },
  bolts(g, c, a, b) {
    inkRing(g, c, 1.6, 0.1, b); inkRing(g, c, 4.6, 0.1, b); inkRing(g, c, 5.2, 0.05, b); inkRing(g, c, 9.6, 0.12, b);
    around(72, (q, i) => polyline(g, [polar(q, 9.6 * c), polar(q, (i % 6 ? 9.3 : 8.9) * c)], b, 0.05 * c));
    around(8, (q, i) => { // forked lightning running out from the middle
      const pts = [polar(q, 1.6 * c)];
      for (let k = 1; k <= 9; k++) { const r = 1.6 + k * 0.82; pts.push(polar(q + (k < 9 ? (k % 2 ? 0.9 : -0.9) * (0.5 + 0.6 * h3(i, k, 71)) / r : 0), r * c)); }
      polyline(g, pts, a, 0.09 * c);
    });
  },
};
// The stone floor: its tile, the inlay across the board and broad light and dark patches, so no two tiles match.
function floorMaterial(theme, size) {
  const mat = new THREE.MeshStandardMaterial({ map: TEX.floor, roughness: 0.92 });
  if (!theme.ink) return mat;
  const S = 1344, tex = canvasTexture(S, 1, (g) => {
    g.translate(S / 2, S / 2); g.lineJoin = g.lineCap = 'round';
    INKS[theme.ink.draw](g, S / size, ...theme.ink.rgb);
  });
  board.owned.push(tex);
  mat.onBeforeCompile = (sh) => {
    Object.assign(sh.uniforms, { uInk: { value: tex }, uNoise: { value: noiseTexture() }, uBoard: { value: new THREE.Vector3(size, theme.ink.glow, theme.ink.a) } });
    sh.vertexShader = 'varying vec2 vBoard;\n' + sh.vertexShader.replace('#include <begin_vertex>', '#include <begin_vertex>\n  vBoard = (modelMatrix * instanceMatrix * vec4(transformed, 1.0)).xz;');
    sh.fragmentShader = 'uniform sampler2D uInk, uNoise; uniform vec3 uBoard; varying vec2 vBoard;\n' + sh.fragmentShader
      .replace('#include <map_fragment>', `#include <map_fragment>
        vec4 ink = texture2D(uInk, vec2(vBoard.x, -vBoard.y) / uBoard.x + 0.5);
        ink.a *= uBoard.z;
        diffuseColor.rgb *= 0.78 + 0.44 * texture2D(uNoise, vBoard * 0.045).r;
        diffuseColor.rgb = mix(diffuseColor.rgb, ink.rgb, ink.a);`)
      .replace('#include <emissivemap_fragment>', '#include <emissivemap_fragment>\n  totalEmissiveRadiance += ink.rgb * ink.a * uBoard.y;');
  };
  return mat;
}

// ---- the world around the board ----

// Tileable noise for the backdrops, so a full-screen sky costs a few texture reads: r, b soft clouds, g ridges.
let noiseTex = null;
function noiseTexture() {
  if (noiseTex) return noiseTex;
  const S = 256, data = new Uint8Array(S * S * 4).fill(255), rnd = seeded(977);
  for (let ch = 0; ch < 3; ch++) {
    const out = new Float32Array(S * S);
    for (let per = 4, amp = 1; per <= 128; per *= 2, amp *= 0.5) {
      const L = Float32Array.from({ length: per * per }, rnd), f = per / S;
      for (let y = 0, i = 0; y < S; y++) {
        const y0 = Math.floor(y * f), v = smooth(y * f - y0), r0 = y0 * per, r1 = ((y0 + 1) % per) * per;
        for (let x = 0; x < S; x++, i++) {
          const x0 = Math.floor(x * f), u = smooth(x * f - x0), x1 = (x0 + 1) % per;
          const n = lerp(lerp(L[r0 + x0], L[r0 + x1], u), lerp(L[r1 + x0], L[r1 + x1], u), v);
          out[i] += amp * (ch === 1 ? 1 - Math.abs(2 * n - 1) : n);
        }
      }
    }
    let lo = 1e9, hi = -1e9;
    for (const v of out) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
    for (let i = 0; i < out.length; i++) data[i * 4 + ch] = Math.round(((out[i] - lo) / (hi - lo)) * 255);
  }
  noiseTex = new THREE.DataTexture(data, S, S, THREE.RGBAFormat);
  noiseTex.wrapS = noiseTex.wrapT = THREE.RepeatWrapping;
  noiseTex.magFilter = THREE.LinearFilter; noiseTex.minFilter = THREE.LinearMipmapLinearFilter;
  noiseTex.generateMipmaps = true; noiseTex.needsUpdate = true;
  return noiseTex;
}

// A full-screen backdrop. Each one looks along the view ray to a surface below the land (clouds, ice, lava), so it
// lies at a real depth and shifts with the camera.
const SKY_VS = /* glsl */`
varying vec3 vRay; varying vec2 vScr;
void main() {
  vec4 p = inverse(projectionMatrix * viewMatrix) * vec4(position.xy, 1.0, 1.0);
  vRay = p.xyz / p.w - cameraPosition; vScr = position.xy;
  gl_Position = vec4(position.xy, 1.0, 1.0);
}`;
const SKY_FS = /* glsl */`
uniform float uTime; uniform sampler2D uNoise;
varying vec3 vRay; varying vec2 vScr;
vec3 N(vec2 p) { return texture2D(uNoise, p).rgb; }
float h21(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
vec2 at(float y) { return cameraPosition.xz + vRay.xz * ((y - cameraPosition.y) / min(vRay.y, -1.0)); }
mat2 turn(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }
float stars(vec2 p, float share) {
  vec2 g = floor(p), o = vec2(h21(g + 7.3), h21(g + 3.1)) * 0.7 - 0.35; float h = h21(g);
  return step(1.0 - share, h) * smoothstep(0.02 + 0.13 * h21(g + 1.7), 0.0, length(fract(p) - 0.5 - o)) * (0.65 + 0.35 * sin(uTime * (1.0 + 3.0 * h) + h * 40.0));
}
void main() {
  float t = uTime; vec3 col, far; // far: what it all fades to at the horizon (only seen when the camera is tipped down)
#if defined(NIGHT)
  far = vec3(0.045, 0.085, 0.140);
  // a quiet summer night: the old navy backdrop with low mist and a few stars
  col = mix(vec3(0.125, 0.185, 0.315), vec3(0.043, 0.063, 0.125), smoothstep(0.0, 1.15, length((vScr - vec2(0.0, 0.2)) * vec2(0.8, 0.9))));
  vec2 p = at(-8.0);
  col += vec3(0.05, 0.15, 0.13) * smoothstep(0.42, 0.85, N(p * 0.014 + vec2(t * 0.0016, 0.0)).r * 0.75 + N(p * 0.04 - vec2(t * 0.002, 0.0)).b * 0.25);
  col += vec3(0.8, 0.9, 1.0) * stars(at(-40.0) * 0.5, 0.16) * 0.7;
#elif defined(CLOUDS)
  far = vec3(0.60, 0.70, 0.88);
  // the open sky below the islands: blue depth, a lit sea of cloud far down and wisps closer by
  vec2 a = at(-30.0), b = at(-13.0);
  vec2 w = a * 0.0085 + vec2(t * 0.0011, t * 0.0004), w2 = w + vec2(-0.016, 0.011);
  float n = N(w).r * 0.72 + N(w * 3.1 + 0.4).b * 0.28, lit = n - (N(w2).r * 0.72 + N(w2 * 3.1 + 0.4).b * 0.28);
  float sun = smoothstep(26.0, -34.0, a.x + a.y * 0.5);
  col = mix(vec3(0.07, 0.22, 0.46), vec3(0.17, 0.42, 0.68), N(a * 0.005).b) + vec3(0.10, 0.06, 0.03) * sun;
  vec3 cloud = mix(vec3(0.33, 0.42, 0.67), mix(vec3(0.80, 0.82, 0.95), vec3(1.0, 0.83, 0.74), sun), smoothstep(-0.07, 0.10, lit));
  col = mix(col, cloud, smoothstep(0.46, 0.64, n) * 0.9);
  float m = N(b * 0.021 + vec2(t * 0.004, 0.0)).b * 0.7 + N(b * 0.07 + vec2(t * 0.006, 0.2)).r * 0.3;
  col = mix(col, vec3(0.80, 0.86, 0.98), smoothstep(0.60, 0.86, m) * 0.5);
#elif defined(ASTRAL)
  far = vec3(0.075, 0.035, 0.160);
  // deep space; under the broken ring the rift glows and turns
  vec2 a = at(-34.0), q = at(-3.0); float r = length(q), ring = exp(-pow((r - 6.8) / 2.6, 2.0));
  vec2 s = turn(0.35 * sin(r * 0.5) + t * 0.012) * q;
  vec3 n = N(a * 0.0072 + 0.2), f = N(a * 0.021 + n.r * 0.10), k = N(s * 0.052 + n.b * 0.12);
  col = mix(vec3(0.022, 0.016, 0.070), vec3(0.20, 0.07, 0.42), smoothstep(0.35, 0.80, n.r));
  col = mix(col, vec3(0.10, 0.34, 0.58), smoothstep(0.50, 0.86, n.b) * 0.65);
  col += vec3(0.60, 0.14, 0.46) * smoothstep(0.60, 0.95, f.g) * smoothstep(0.40, 0.75, n.r) * 0.5;
  col = mix(col, mix(vec3(0.20, 0.03, 0.42), vec3(0.05, 0.36, 0.60), smoothstep(0.4, 0.66, k.b)), ring * 0.85);
  col += ring * (vec3(0.85, 0.25, 0.75) * smoothstep(0.62, 0.94, k.g) * 0.62 + vec3(0.35, 0.75, 0.95) * smoothstep(0.50, 0.80, k.r) * 0.30);
  col += vec3(1.0, 0.95, 0.9) * (stars(a * 0.42, 0.30) + stars(a * 0.95 + 9.0, 0.22) * 0.6 + ring * stars(q * 2.4, 0.30));
#elif defined(ICEFIELD)
  far = vec3(0.070, 0.150, 0.280);
  // a frozen sea under the temple: dark ice, cracks, wind-blown snow, and the northern lights mirrored in it
  vec2 p = at(-2.3); vec3 n = N(p * 0.017), f = N(p * 0.06 + 0.3);
  col = mix(vec3(0.045, 0.14, 0.28), vec3(0.14, 0.36, 0.54), n.r);
  col = mix(col, vec3(0.62, 0.86, 0.96), smoothstep(0.84, 0.98, N(p * 0.026 + f.r * 0.03).g) * 0.55);
  float au = N(vec2(p.x * 0.010 + t * 0.0035, p.y * 0.0035)).b;
  float band = pow(0.5 + 0.5 * sin(p.x * 0.28 + p.y * 0.16 + au * 11.0 + t * 0.12), 4.0);
  col += mix(vec3(0.10, 0.85, 0.55), vec3(0.50, 0.28, 0.95), smoothstep(0.35, 0.7, au)) * band * 0.42;
  col = mix(col, vec3(0.70, 0.81, 0.93) * (0.72 + 0.28 * f.b), smoothstep(0.50, 0.66, n.b * 0.8 + f.r * 0.2) * 0.85);
  col = mix(col, vec3(0.045, 0.08, 0.18), smoothstep(16.0, 44.0, length(p)) * 0.85);
#elif defined(LAVA)
  far = vec3(0.150, 0.045, 0.030);
  // a lava lake: dark crust drifting over slow veins of heat, dimmer than the magma on the board
  vec2 p = at(-2.4); vec2 fl = vec2(t * 0.0032, t * 0.0021);
  float w = N(p * 0.016 + fl).r, v = N(p * 0.044 + w * 0.22 + fl).g, v2 = N(p * 0.10 - w * 0.3 - fl).g;
  float wide = smoothstep(0.40, 0.75, N(p * 0.011 - fl * 0.6).b);
  float heat = smoothstep(0.80, 0.93, v) * (0.45 + 0.55 * wide) + smoothstep(0.84, 0.95, v2) * 0.55 * wide;
  col = mix(vec3(0.060, 0.030, 0.036), vec3(0.165, 0.085, 0.078), N(p * 0.13).r);
  col += vec3(0.34, 0.07, 0.01) * smoothstep(0.55, 0.92, v) * (0.3 + 0.7 * wide); // the glow either side of a vein
  col = mix(col, mix(vec3(0.72, 0.15, 0.02), vec3(1.0, 0.60, 0.16), heat), clamp(heat, 0.0, 1.0) * 0.9);
  col += vec3(0.42, 0.11, 0.02) * smoothstep(13.5, 9.5, max(abs(p.x), abs(p.y))) * (0.5 + 0.7 * w);
  col = mix(col, vec3(0.055, 0.028, 0.040), smoothstep(20.0, 46.0, length(p)) * 0.8);
#elif defined(STORM)
  far = vec3(0.130, 0.150, 0.240);
  // the thunderhead the tower stands in: cloud wheeling round it, lit from inside now and then
  vec2 p = at(-15.0); float r = length(p);
  vec2 s = turn(7.0 / (1.0 + r * 0.11) + t * 0.010) * p;
  float n = N(s * 0.0125).r * 0.62 + N(s * 0.036 + 0.3).b * 0.38, lit = n - (N(s * 0.0125 + 0.013).r * 0.62 + N(s * 0.036 + 0.337).b * 0.38);
  col = mix(vec3(0.030, 0.042, 0.095), vec3(0.22, 0.28, 0.42), smoothstep(0.36, 0.68, n)) + vec3(0.24, 0.27, 0.38) * smoothstep(0.0, 0.11, lit) * smoothstep(0.34, 0.6, n);
  col = mix(col, vec3(0.24, 0.16, 0.42), 0.35 * smoothstep(0.4, 0.8, N(p * 0.008 + 0.5).g));
  float eye = smoothstep(19.0, 8.0, r); // what the holes in the floor look down on: dark, with a violet glow turning in it
  float wisp = N(turn(9.0 / (1.0 + r * 0.25) + t * 0.05) * p * 0.055).g;
  col = mix(col, vec3(0.012, 0.012, 0.045) + vec3(0.30, 0.24, 0.85) * smoothstep(0.72, 0.97, wisp) * 0.7 + vec3(0.05, 0.04, 0.16) * n, eye * 0.95);
  for (int i = 0; i < 2; i++) {
    float c = t * 0.31 + float(i) * 0.5, k = floor(c), e = fract(c) * 3.2;
    vec2 o = vec2(h21(vec2(k, 3.0 + float(i))), h21(vec2(k, 9.0 + float(i)))) * vec2(64.0, 46.0) - vec2(32.0, 30.0);
    float on = exp(-e * 7.0) + 0.7 * exp(-abs(e - 0.35) * 16.0);
    col += vec3(0.50, 0.58, 1.0) * on * exp(-dot(p - o, p - o) / 110.0) * (0.25 + 0.9 * n) * 0.85;
  }
#endif
  float up = vRay.y / length(vRay);
  col = mix(col, far * (1.0 - 0.65 * smoothstep(-0.05, 0.45, up)), smoothstep(-0.40, -0.10, up));
  col *= 1.0 - 0.16 * dot(vScr, vScr);
  gl_FragColor = vec4(col, 1.0);
}`;

// Where the land ends: rows of [depth, inset, roughness] from the tile's edge down, as shares of the corner's depth.
const CLIFF_ROWS = {
  rock: [[0.1, 0, 0.02], [0.2, 0.1, 0.07], [0.36, 0.16, 0.1], [0.56, 0.42, 0.12], [0.78, 0.7, 0.12], [1, 1, 0.3]],
  shard: [[0.24, 0.02, 0.02], [0.5, 0.35, 0.12], [1, 1, 0.5]],
  basalt: [[0.13, 0, 0.02], [0.34, 0.1, 0.06], [0.62, -0.3, 0.1], [1, -1.1, 0.2]],
  ice: [[0.14, -0.04, 0.03], [0.4, -0.1, 0.09], [0.7, -0.16, 0.12], [1, -0.5, 0.15]],
  masonry: [[0.055, 0.02, 0], [0.11, 0, 0], [0.17, 0.02, 0], [0.24, 0, 0], [0.34, 0.02, 0], [0.5, 0, 0], [1, 0, 0]],
};
// One mesh for every edge between land and void (or the world outside): a pale trim along the edge, so it is always
// plain where the ground stops, then rock that narrows as it goes down and is lost in the haze.
function buildCliffs(ter, theme) {
  const { W, H } = R, C = theme.cliff, rows = CLIFF_ROWS[C.rows], S = 3;
  const inside = (x, y) => x >= 0 && y >= 0 && x < W && y < H;
  const solid = (x, y) => inside(x, y) && ter[y * W + x] !== 'H';
  // how far the rock hangs down at a corner: deep under wide land, short where the gap in front of it is narrow (seen
  // from the south the far wall would otherwise fill the gap and hide the abyss)
  const depths = new Map();
  const depthAt = (px, py) => {
    const key = py * (W + 1) + px;
    if (depths.has(key)) return depths.get(key);
    let land = C.flat ? 14 : 0, gap = 9;
    if (!C.flat) for (let dy = -2; dy < 2; dy++) for (let dx = -2; dx < 2; dx++) if (solid(px + dx, py + dy)) land++;
    for (const x of [px - 1, px]) {
      if (!inside(x, py) || solid(x, py)) continue;
      let n = 1;
      while (n < 9 && inside(x, py + n) && !solid(x, py + n)) n++;
      if (inside(x, py + n)) gap = Math.min(gap, n);
    }
    const d = Math.min(C.deep * lerp(0.45, 1.1, land / 16) * (0.8 + 0.4 * h2(key, 301)), gap >= 9 ? 99 : 1.2 * gap * C.gap);
    depths.set(key, d);
    return d;
  };
  const pos = [], col = [], edge = []; // edge: glow, and where on the land mask the cell across the edge is
  const top = new THREE.Color(C.top), low = new THREE.Color(C.low), trim = new THREE.Color(C.trim), c = new THREE.Color();
  let across = [-1, -1];
  const quad = (a, b, d, e, g) => { pos.push(...a, ...d, ...b, ...b, ...d, ...e); for (let i = 0; i < 6; i++) { col.push(c.r, c.g, c.b); edge.push(g, ...across); } };
  for (let i = 0; i < R.N; i++) {
    if (ter[i] === 'H') continue;
    const x = i % W, y = (i / W) | 0, X = wx(x), Z = wz(y);
    // the dark bed the tiles lie on, so no sky shows through the joints
    c.copy(low).multiplyScalar(0.35); across = [-1, -1];
    quad([X - 0.5, -0.31, Z - 0.5], [X + 0.5, -0.31, Z - 0.5], [X - 0.5, -0.31, Z + 0.5], [X + 0.5, -0.31, Z + 0.5], 0);
    for (let d = 0; d < 4; d++) {
      const [nx, ny] = DIR4[d];
      if (solid(x + nx, y + ny)) continue;
      const ax = -ny, ay = nx; // along the edge
      across = [(x + nx + 0.5) / W, (y + ny + 0.5) / H];
      // outward normal at both ends: straight on, round an outer corner or into an inner one
      const ends = [-1, 1].map((s) => {
        if (!solid(x + ax * s, y + ay * s)) return [nx + ax * s, ny + ay * s];
        return solid(x + ax * s + nx, y + ay * s + ny) ? [nx - ax * s, ny - ay * s] : [nx, ny];
      });
      const at = (s, q) => { // point s of S along the edge, row q (-2 inner side of the trim, -1 the edge itself)
        const f = s / S, k = s === 0 ? ends[0] : s === S ? ends[1] : [nx, ny];
        const px = X + nx * 0.5 + ax * (f - 0.5), pz = Z + ny * 0.5 + ay * (f - 0.5);
        if (q < 0) { const o = q < -1 ? -0.085 - (inside(x + nx, y + ny) ? C.ragged || 0 : 0) * h2(Math.round(px * 6) * 4001 + Math.round(pz * 6), 306) : 0; return [px + k[0] * o, 0.006, pz + k[1] * o]; }
        const corner = (e) => depthAt(x + (nx + ax * e + 1) / 2, y + (ny + ay * e + 1) / 2);
        const D = lerp(corner(-1), corner(1), f), [u, inset, rough] = rows[q], key = Math.round(px * 6) * 4001 + Math.round(pz * 6);
        const o = -inset * Math.min(0.46, D * 0.2) + (h3(key, q, 302) - 0.5) * 2 * rough * Math.min(1, D);
        return [px + k[0] * o, -(C.foot ? Math.min(C.foot, u * C.foot * (q < rows.length - 1 ? D / C.deep : 1)) : Math.max(0.05, u * D * (1 + (h3(key, q, 303) - 0.5) * rough * 1.6))), pz + k[1] * o];
      };
      for (let s = 0; s < S; s++) {
        c.copy(trim).multiplyScalar(0.88 + 0.2 * h3(i, d * 4 + s, 304));
        quad(at(s, -2), at(s + 1, -2), at(s, -1), at(s + 1, -1), C.trimGlow || 0);
        for (let q = 0; q < rows.length; q++) {
          c.copy(top).lerp(low, q / (rows.length - 1)).multiplyScalar(0.78 + 0.44 * h3(i, d * 16 + s * 5 + q, 305));
          quad(at(s, q - 1), at(s + 1, q - 1), at(s, q), at(s + 1, q), q ? 0 : (C.trimGlow || 0) * 0.6);
        }
      }
    }
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  g.setAttribute('color', new THREE.Float32BufferAttribute(col, 3));
  g.setAttribute('aEdge', new THREE.Float32BufferAttribute(edge, 3));
  g.computeVertexNormals();
  return g;
}
// Rock that fades into the haze below; also what most things around the board are made of.
function hazeMaterial(theme, opts = {}, fog = [...theme.cliff.fog, 0.9]) {
  const { haze } = theme.cliff, mat = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.95, side: THREE.DoubleSide, ...opts });
  mat.onBeforeCompile = (sh) => {
    Object.assign(sh.uniforms, { uLand: U_LAND, uHaze: { value: new THREE.Color(haze) }, uFog: { value: new THREE.Vector3(fog[0], fog[1], fog[2]) } });
    sh.vertexShader = 'attribute vec3 aEdge; varying vec4 vDeep;\n' + sh.vertexShader.replace('#include <project_vertex>', `#include <project_vertex>
      vec4 deepP = vec4(transformed, 1.0);
      #ifdef USE_INSTANCING
      deepP = instanceMatrix * deepP;
      #endif
      vDeep = vec4((modelMatrix * deepP).y, aEdge);`);
    sh.fragmentShader = 'uniform sampler2D uLand; uniform vec3 uHaze; uniform vec3 uFog; varying vec4 vDeep;\n' + sh.fragmentShader.replace('#include <clipping_planes_fragment>', `#include <clipping_planes_fragment>
      if (min(vDeep.z, vDeep.w) > 0.0 && max(vDeep.z, vDeep.w) < 1.0 && texture2D(uLand, vDeep.zw).r > 0.5) discard;`).replace('#include <opaque_fragment>', `
      outgoingLight = mix(outgoingLight, uHaze, smoothstep(uFog.x, uFog.y, -vDeep.x) * uFog.z) + diffuseColor.rgb * vDeep.y;
      #include <opaque_fragment>`);
  };
  return mat;
}

// Water running off the edge of an island, and lava once the ring has reached one: a sheet hanging from each edge.
const POUR_VS = /* glsl */`
attribute vec3 aPos; attribute vec4 aPar;
varying vec2 vUv; varying float vLava; varying float vSeed;
void main() {
  float v = 0.5 - position.y; vUv = vec2(position.x + 0.5, v); vLava = aPar.z; vSeed = aPar.w;
  float H = mix(3.4, 2.2, vLava);
  vec2 n = aPar.xy;
  vec3 p = aPos + vec3(-n.y, 0.0, n.x) * position.x * mix(0.94, 0.62, v) + vec3(n.x, 0.0, n.y) * (0.03 + 0.28 * sqrt(v)) - vec3(0.0, v * H, 0.0);
  gl_Position = projectionMatrix * viewMatrix * vec4(p, 1.0);
}`;
const POUR_FS = /* glsl */`
uniform float uTime; uniform sampler2D uNoise;
varying vec2 vUv; varying float vLava; varying float vSeed;
void main() {
  float sp = mix(0.75, 0.16, vLava), side = abs(vUv.x - 0.5) * 2.0;
  float n = texture2D(uNoise, vec2(vUv.x * 0.22 + vSeed, pow(vUv.y, 0.7) * 0.16 - uTime * sp * 0.22)).r;
  float m = texture2D(uNoise, vec2(vUv.x * 0.6 - vSeed, pow(vUv.y, 0.7) * 0.10 - uTime * sp * 0.30)).g;
  float a = smoothstep(1.0, 0.72, side + (n - 0.5) * 0.7) * smoothstep(1.0, 0.25, vUv.y + (n - 0.5) * 0.35);
  vec3 col = mix(mix(vec3(0.22, 0.55, 0.80), vec3(0.93, 0.98, 1.0), smoothstep(0.45, 0.85, m) * 0.8 + vUv.y * 0.3),
                 mix(vec3(0.62, 0.10, 0.02), vec3(1.0, 0.66, 0.16), smoothstep(0.45, 0.8, n) * (1.0 - vUv.y * 0.6)), vLava);
  a *= mix(0.82, 0.96, vLava);
  if (a < 0.01) discard;
  gl_FragColor = vec4(col, a);
}`;
function buildPours() {
  const base = new THREE.PlaneGeometry(1, 1, 1, 6), g = new THREE.InstancedBufferGeometry(), max = R.N * 2;
  g.index = base.index; g.setAttribute('position', base.attributes.position);
  board.pourPos = instAttr(g, 'aPos', max, 3); board.pourPar = instAttr(g, 'aPar', max, 4);
  g.instanceCount = 0;
  board.pours = new THREE.Mesh(g, new THREE.ShaderMaterial({ vertexShader: POUR_VS, fragmentShader: POUR_FS, uniforms: { uTime: U_TIME, uNoise: { value: noiseTexture() } }, transparent: true, depthWrite: false, side: THREE.DoubleSide }));
  board.pours.frustumCulled = false; board.pours.renderOrder = 1;
  return board.pours;
}
function updatePours(ter) {
  const { W, H } = R, P = board.pourPos.array, Q = board.pourPar.array;
  let n = 0;
  for (let i = 0; i < R.N; i++) {
    const lava = ter[i] === 'M';
    if (!lava && ter[i] !== '~') continue;
    const x = i % W, y = (i / W) | 0;
    for (const [dx, dy] of [[1, 0], [0, 1], [-1, 0]]) { // the side away from the camera is never seen
      const nx = x + dx, ny = y + dy, out = nx < 0 || ny >= H || nx >= W;
      if (!(out || ter[ny * W + nx] === 'H') || (lava && h3(i, dx, dy) < 0.35)) continue;
      P.set([wx(x) + dx * 0.5, lava ? -0.06 : LAKE_Y, wz(y) + dy * 0.5], n * 3);
      Q.set([dx, dy, lava ? 1 : 0, h3(i, dx, 311)], n * 4);
      n++;
    }
  }
  board.pours.geometry.instanceCount = n;
  flushAttr(board.pourPos, n); flushAttr(board.pourPar, n);
}

// ---- what stands around the board (never on it) ----

// `paint(y, x, z)` gives each facet its colour; the geometry works with hazeMaterial.
function painted(geo, paint) {
  const g = geo.index ? geo.toNonIndexed() : geo, p = g.attributes.position, col = [], c = new THREE.Color();
  const mid = (i, f) => (p[f](i) + p[f](i + 1) + p[f](i + 2)) / 3;
  for (let i = 0; i < p.count; i += 3) {
    c.set(paint(mid(i, 'getY'), mid(i, 'getX'), mid(i, 'getZ'))).multiplyScalar(0.85 + 0.3 * h2(i, 321));
    for (let k = 0; k < 3; k++) col.push(c.r, c.g, c.b);
  }
  g.setAttribute('color', new THREE.Float32BufferAttribute(col, 3));
  g.setAttribute('aEdge', new THREE.Float32BufferAttribute(Array.from({ length: p.count * 3 }, (_, i) => (i % 3 ? -1 : 0)), 3));
  g.computeVertexNormals();
  return g;
}
// Instances from rows of [x, y, z, width, height, turn, tilt].
function scatter(parent, geo, mat, rows) {
  const m = new THREE.InstancedMesh(geo, mat, rows.length);
  rows.forEach(([x, y, z, w, h = w, turn = 0, tilt = 0], n) => {
    m.setMatrixAt(n, tmpM.compose(tmpV.set(x, y, z), tmpQ.setFromEuler(tmpE.set(tilt, turn, tilt * 0.6)), tmpS.set(w, h, w)));
  });
  m.frustumCulled = false;
  parent.add(m);
  return m;
}
// n places [x, z, 0..1] in a belt around the board, `from` to `to` cells out from its edge.
function belt(n, from, to, seed) {
  return Array.from({ length: n }, (_, i) => {
    const a = ((i + h2(seed, i) * 0.8) / n) * Math.PI * 2, o = lerp(from, to, h3(seed, i, 1)), c = Math.cos(a), s = Math.sin(a);
    const k = 1 / Math.max(Math.abs(c), Math.abs(s));
    return [c * (k * R.W / 2 + o), s * (k * R.H / 2 + o), h3(seed, i, 2)];
  });
}
const PROPS = {
  CLOUDS(g, theme) { // smaller islands adrift, with trees; they ride up and down a little
    const rock = new THREE.IcosahedronGeometry(1, 2), p = rock.attributes.position;
    for (let i = 0; i < p.count; i++) {
      const x = p.getX(i), y = p.getY(i), z = p.getZ(i), key = Math.round(x * 50) * 7 + Math.round(y * 50) * 131 + Math.round(z * 50) * 3001, j = 0.86 + 0.28 * h2(key, 331);
      p.setXYZ(i, x * j, y > 0 ? y * 0.16 : y * (1.5 + 0.9 * h2(key, 332)), z * j);
    }
    const isle = painted(rock, (y) => (y > -0.04 ? 0x63b04a : y > -0.3 ? 0xa4845e : 0x66525a));
    const pine = [[0, 0.3], [0.5, 0.3], [0.2, 0.78], [0.4, 0.72], [0.15, 1.2], [0.28, 1.14], [0, 1.7]].map(([x, y]) => new THREE.Vector2(x, y));
    const tree = painted(new THREE.LatheGeometry(pine, 7), (y) => (y > 1.1 ? 0x6cc05a : y > 0.6 ? 0x4fa050 : 0x3a8548)), trunk = painted(new THREE.CylinderGeometry(0.09, 0.12, 0.5, 5).translate(0, 0.2, 0), () => 0x6d4a30);
    const mat = hazeMaterial(theme, { flatShading: true }, [1.5, 11, 0.72]);
    [[[-17.5, -1.6, -8.5, 2.3], [17.5, -3.4, -2, 2.6], [-15.5, -4.6, 11, 2], [6.5, -5.5, -18.5, 2.6], [15.2, -1.2, 9.6, 1.1], [-14.2, -0.8, -14.5, 0.9]],
      [[-16.2, -3.8, 1.6, 1.5], [17.2, -1.4, -12, 1.8], [-6, -3.6, -17.5, 1.7], [18.5, -6, 8, 2.8], [-21, -5, -3, 2.4], [14.4, -2.2, 2.6, 0.7]]].forEach((list, k) => {
      const grp = new THREE.Group();
      scatter(grp, isle, mat, list.map(([x, y, z, s], n) => [x, y, z, s, s, n * 1.7 + k]));
      const spots = list.flatMap(([x, y, z, s], n) => [0, 1, 2].slice(0, s > 1.2 ? 3 : 1).map((j) => {
        const [ox, oz] = polar(h3(n, j, 341 + k) * 6.28, s * (0.15 + 0.4 * h3(n, j, 342)));
        return [x + ox, y + 0.1 * s, z + oz, 0.75 + 0.5 * h3(n, j, 343), 0.8 + 0.6 * h3(n, j, 344)];
      }));
      scatter(grp, tree, mat, spots); scatter(grp, trunk, mat, spots);
      g.add(grp);
      board.moving.push((sec) => { grp.position.y = 0.22 * Math.sin(sec * 0.6 + k * 2.2); });
    });
  },
  ASTRAL(g) { // gilt orbits turning round the board, two planets, splinters of floor hanging in the rift
    const gilt = new THREE.MeshStandardMaterial({ color: 0xe9bd68, emissive: 0x8a5a1c, emissiveIntensity: 0.55, roughness: 0.35, metalness: 0.6 });
    for (const [r, w, y, tilt, sp, n] of [[15.6, 0.075, -1.5, 0.05, 0.05, 12], [17.3, 0.05, -3, -0.09, -0.035, 7]]) {
      const o = new THREE.Group();
      o.add(new THREE.Mesh(new THREE.TorusGeometry(r, w, 6, 160).rotateX(Math.PI / 2), gilt));
      scatter(o, new THREE.OctahedronGeometry(1, 0), gilt, Array.from({ length: n }, (_, i) => { const a = (i / n) * 6.283, [x, z] = polar(a, r); return [x, 0, z, i % 3 ? 0.16 : 0.3, i % 3 ? 0.3 : 0.55, a]; }));
      o.position.y = y;
      g.add(o);
      board.moving.push((sec) => { o.rotation.set(tilt, sec * sp, tilt * 0.7); });
    }
    for (const [x, y, z, s, a, b, ring] of [[-19.5, -6, 6.5, 2.3, '#b0568e', '#ffc79a', 0xffd9a0], [20, -7, 2, 3, '#23578f', '#7fd6e0', 0]]) {
      const tex = canvasTexture(256, Math.round(s * 10), (c, S, r) => {
        c.fillStyle = a; c.fillRect(0, 0, S, S);
        for (let i = 0; i < 26; i++) { c.fillStyle = i % 2 ? b : a; c.globalAlpha = 0.12 + r() * 0.4; c.fillRect(0, r() * S, S, 4 + r() * 22); }
      });
      board.owned.push(tex);
      const p = new THREE.Group(), ball = new THREE.Mesh(new THREE.SphereGeometry(s, 28, 18), new THREE.MeshStandardMaterial({ map: tex, roughness: 0.9, emissiveMap: tex, emissive: 0xffffff, emissiveIntensity: 0.12 }));
      p.position.set(x, y, z); p.rotation.set(-0.45, 0, 0.35);
      p.add(ball);
      if (ring) p.add(new THREE.Mesh(new THREE.RingGeometry(s * 1.35, s * 1.95, 48).rotateX(-Math.PI / 2), new THREE.MeshBasicMaterial({ color: ring, transparent: true, opacity: 0.5, side: THREE.DoubleSide, depthWrite: false })));
      g.add(p);
      board.moving.push((sec) => { ball.rotation.y = sec * 0.05; });
    }
    const splinters = scatter(g, new THREE.TetrahedronGeometry(1.5, 0), new THREE.MeshStandardMaterial({ color: 0x8f86c8, emissive: 0x4a2a88, emissiveIntensity: 0.5, roughness: 0.8, flatShading: true }),
      board.pits.filter((p) => h2(p.i, 351) < 0.6).map((p) => [p.X + (h2(p.i, 352) - 0.5) * 0.6, -0.95 - 0.8 * h2(p.i, 353), p.Z + (h2(p.i, 354) - 0.5) * 0.6, 0.06 + 0.1 * h2(p.i, 355), 0.05 + 0.07 * h2(p.i, 356), p.i, h2(p.i, 357)]));
    board.moving.push((sec) => { splinters.position.y = 0.12 * Math.sin(sec * 0.8); });
  },
  ICEFIELD(g, theme) { // ice spires and drifts growing out of the frozen sea
    const shard = painted(new THREE.LatheGeometry([new THREE.Vector2(0, 0), new THREE.Vector2(0.5, 0.05), new THREE.Vector2(0.36, 0.66), new THREE.Vector2(0, 1)], 6), (y) => (y > 0.6 ? 0xe4f6ff : 0x8cc6ea));
    const spots = belt(22, 2.6, 8.5, 3);
    const rows = spots.flatMap(([x, z, h], n) => [0, 1, 2, 3].map((j) => {
      const s = 1 + 1.7 * h, a = j * 1.9 + h * 9, [ox, oz] = polar(a, j ? 0.55 * s : 0);
      return [x + ox, -2.35, z + oz, s * (j ? 0.45 : 0.75), s * (j ? 1.1 + 0.5 * h3(j, n, 361) : 2.3), a, j ? 0.22 * Math.sin(a) : 0.05];
    }));
    scatter(g, shard, hazeMaterial(theme, { flatShading: true, roughness: 0.25, emissive: 0x2f7fb8, emissiveIntensity: 0.2 }, [0.6, 2.6, 0.9]), rows);
    const snow = new THREE.MeshStandardMaterial({ color: 0xbfd2e8, roughness: 1 });
    scatter(g, new THREE.SphereGeometry(1, 22, 8, 0, Math.PI * 2, 0, Math.PI / 2), snow, spots.flatMap(([x, z, h], n) => [[x, -2.35, z, 1.1 + 1.2 * h, 0.28 + 0.2 * h], [x + (h2(n, 365) - 0.5) * 3, -2.35, z + (h2(n, 366) - 0.5) * 3, 0.7 + h, 0.22]]));
  },
  LAVA(g, theme) { // basalt columns standing in the lava
    const rows = belt(30, 2, 8, 7).flatMap(([x, z, h], n) => [0, 1, 2, 3, 4, 5].map((j) => {
      const [ox, oz] = polar((j / 6) * 6.283 + 0.52, j ? 0.78 : 0);
      return [x + ox, -2.4, z + oz, 0.47, 0.5 + 2.3 * h * (j ? h3(j, n, 371) : 1) + 0.5 * h3(j, n, 372), 0.52];
    }));
    const hot = new THREE.MeshBasicMaterial({ color: 0xe0480c, transparent: true, opacity: 0.8, depthWrite: false });
    scatter(g, new THREE.CylinderGeometry(0.58, 0.58, 0.02, 6), hot, rows.map(([x, y, z, , , turn]) => [x, y, z, 1, 1, turn]));
    scatter(g, painted(new THREE.CylinderGeometry(1, 1, 1, 6).translate(0, 0.5, 0), (y) => (y > 0.98 ? 0x5a4d50 : 0x3a3034)), hazeMaterial(theme, { flatShading: true }, [1.5, 2.6, 0.85]), rows);
  },
  STORM(g, theme) { // turrets at the corners, other towers of the same castle out in the cloud
    const stone = painted(new THREE.CylinderGeometry(0.8, 1, 1, 10, 8).translate(0, -0.5, 0), (y) => (Math.floor(-y * 16) % 2 ? 0x6b7590 : 0x59627c));
    const band = painted(new THREE.CylinderGeometry(1, 0.86, 0.34, 10).translate(0, -0.02, 0), () => 0xc9a35a), roof = painted(new THREE.ConeGeometry(1.02, 1.9, 10, 4).translate(0, 1.1, 0), (y) => (y > 1.7 ? 0xe0b765 : 0x3f5f8f));
    const mat = hazeMaterial(theme, { flatShading: true }, [1.5, 10, 0.88]), hx = R.W / 2 + 0.75, hz = R.H / 2 + 0.75;
    const all = [[-hx, 0.25, -hz, 0.72], [hx, 0.25, -hz, 0.72], [-hx, 0.25, hz, 0.72], [hx, 0.25, hz, 0.72],
      [-18, -2.6, -11, 1.9], [-20.5, -5, 1, 2.4], [19, -3.4, -7, 2.1], [-16.5, -6, 10, 1.7], [18, -6, 6, 2.3], [5, -5, -19, 2], [-8, -3.5, -18, 1.5]];
    scatter(g, stone, mat, all.map(([x, y, z, s]) => [x, y, z, s, 9])); scatter(g, band, mat, all); scatter(g, roof, mat, all);
    scatter(g, new THREE.DodecahedronGeometry(1, 0), new THREE.MeshStandardMaterial({ color: 0x8793b0, roughness: 0.95, flatShading: true }), board.pits.flatMap((p) => [0, 1, 2, 3, 4].map((n) => { // broken floor
      const a = (n + h3(p.i, n, 381) * 0.7) * 1.2566, k = 0.56 / Math.max(Math.abs(Math.cos(a)), Math.abs(Math.sin(a))), s = 0.045 + 0.06 * h3(p.i, n, 382);
      return [p.X + Math.cos(a) * k, 0.03, p.Z + Math.sin(a) * k, s * 1.3, s, a * 3, a];
    })));
    board.finials = all.map(([x, y, z, s]) => [x, y + 2.1 * s, z, s]);
  },
};
function buildWorld(g, theme) {
  const tri = new THREE.BufferGeometry();
  tri.setAttribute('position', new THREE.Float32BufferAttribute([-1, -1, 0, 3, -1, 0, -1, 3, 0], 3));
  const sky = new THREE.Mesh(tri, new THREE.ShaderMaterial({ vertexShader: SKY_VS, fragmentShader: SKY_FS, defines: { [theme.sky]: 1 }, uniforms: { uTime: U_TIME, uNoise: { value: noiseTexture() } }, depthTest: false, depthWrite: false }));
  sky.frustumCulled = false; sky.renderOrder = -100;
  g.add(sky);
  if (PROPS[theme.sky]) PROPS[theme.sky](g, theme);
}

// What drifts in the air and under the land, and the things around the board that move.
function drawWorld(sec) {
  const { motes: A, mist: M } = board.theme, hx = R.W / 2, hz = R.H / 2;
  for (const f of board.moving) f(sec);
  if (A) {
    const pool = A.solid ? spritesN : spritesA;
    for (let n = 0; n < A.n; n++) {
      const run = sec * A.speed * (0.7 + 0.6 * h2(n, 401)) + h2(n, 402), cyc = Math.floor(run), ph = run - cyc, p1 = h3(n, cyc, 403), p2 = h3(n, cyc, 404);
      let x = (p1 - 0.5) * 2.5 * hx, z = (p2 - 0.5) * 2.3 * hz;
      if (A.out) { const c = Math.cos(p1 * 6.283), s = Math.sin(p1 * 6.283), k = 1 / Math.max(Math.abs(c), Math.abs(s)), o = 1.4 + 7 * p2; x = c * (k * hx + o); z = s * (k * hz + o); }
      const a = A.a * Math.min(1, Math.sin(Math.PI * ph) * 1.8) * (A.blink ? 0.35 + 0.65 * Math.max(0, Math.sin(sec * 2.4 + n * 2.1)) : 1);
      pool.add(x + Math.sin(sec * 0.7 + n) * A.sway, lerp(A.y[0], A.y[1], ph), z + Math.cos(sec * 0.55 + n * 1.7) * A.sway, A.size * (0.7 + 0.6 * h2(n, 405)), ...A.rgb, a, A.kind ?? 1, n);
    }
  }
  if (M) for (let n = 0; n < M.n; n++) {
    const ph = (sec * 0.011 + h2(n, 411)) % 1;
    spritesN.add((ph - 0.5) * 3.4 * hx, M.y - 2.2 * h2(n, 413), ((n + 0.5) / M.n - 0.5) * 2.6 * hz, 6 + 4 * h2(n, 412), ...M.rgb, M.a * Math.sin(Math.PI * ph), 2, n * 1.3);
  }
  // sparks round the turrets' finials
  const step = Math.floor(sec * 9);
  board.finials.forEach(([x, y, z, s], n) => {
    const q = h3(n, step, 421);
    spritesA.add(x, y, z, 1.1 * s, 0.45, 0.75, 1, 0.4 + 0.3 * q, 0);
    spritesA.add(x, y, z, 0.5 * s, 0.85, 0.97, 1, 0.9, 3, 0);
    if (q < 0.16) ribbons.bolt(x, y, z, x + (h3(n, step, 422) - 0.5) * 2.4 * s, y + (0.6 + h3(n, step, 423)) * s, z + (h3(n, step, 424) - 0.5) * 1.4, 5, 0.22, n * 97 + step, 0.035, 0.7, 0.9, 1, 0.75, true);
  });
}

// ---------------------------------------------------------------------------------------------------------------
// Board
// ---------------------------------------------------------------------------------------------------------------

// The stone wall cell in each place: [geometry, material] layers, all about as tall as a player's chest.
const WALLS = {
  block(theme, hgt = 0.95) {
    const geo = roundedBlock(0.97, hgt + TILE_H, 0.08, 0.05); geo.translate(0, hgt, 0);
    return [[geo, new THREE.MeshStandardMaterial({ map: TEX.wall, roughness: 0.9 })]];
  },
  column() { // a fluted column on a plinth, snow on its capital
    const part = (size, h, top, r = 0.06) => roundedBlock(size, h, r, 0.03).translate(0, top, 0);
    const stone = new THREE.MeshStandardMaterial({ map: TEX.wall, roughness: 0.75 }), shaft = new THREE.CylinderGeometry(0.33, 0.37, 0.95, 12).translate(0, 0.62, 0);
    return [[part(0.95, 0.2 + TILE_H, 0.2), stone], [shaft, new THREE.MeshStandardMaterial({ map: TEX.wall, roughness: 0.75, flatShading: true })], [part(0.86, 0.17, 1.2), stone], [part(0.8, 0.1, 1.28, 0.2), new THREE.MeshStandardMaterial({ color: 0xdfe9f4, roughness: 1 })]];
  },
  forge(theme) { // a stepped block of black stone, a bronze band where it steps in
    const stone = WALLS.block(theme, 0.66);
    return [...stone, [roundedBlock(0.9, 0.08, 0.06, 0.02).translate(0, 0.73, 0), new THREE.MeshStandardMaterial({ color: theme.accentMetal, roughness: 0.45, metalness: 0.4 })], [roundedBlock(0.74, 0.34, 0.06, 0.04).translate(0, 1.04, 0), stone[0][1]]];
  },
  bastion(theme) { // tower stone with a brass band and a lightning finial
    const brass = new THREE.MeshStandardMaterial({ color: theme.accentMetal, roughness: 0.4, metalness: 0.5 });
    return [...WALLS.block(theme, 0.98), [roundedBlock(1.0, 0.07, 0.08, 0.02).translate(0, 0.78, 0), brass], [new THREE.ConeGeometry(0.1, 0.34, 6).translate(0, 1.14, 0), brass]];
  },
};

// Land with an edge of its own (see buildCliffs). Its pits are simply not there: one open space between the islands.
function buildLand(g, ter, theme) {
  for (let i = 0; i < R.N; i++) if (ter[i] === 'H') board.pits.push({ i, X: wx(i % R.W), Z: wz((i / R.W) | 0), open: true });
  g.add(new THREE.Mesh(buildCliffs(ter, theme), hazeMaterial(theme)), buildPours());
}

// A slab under the tiles, with a stone-lipped shaft for every pit.
function buildSlab(g, ter0) {
  const { W, H, N } = R;
  // base slab with a dark trim
  const slab = new THREE.Mesh(roundedBlock(Math.max(W, H) + 1.3, 1.5, 0.5, 0.12), new THREE.MeshStandardMaterial({ color: 0x2a3140, roughness: 0.85, metalness: 0.05 }));
  slab.scale.set((W + 1.3) / (Math.max(W, H) + 1.3), 1, (H + 1.3) / (Math.max(W, H) + 1.3));
  slab.position.y = -TILE_H + 0.001;
  slab.receiveShadow = true;
  g.add(slab);
  const trim = new THREE.Mesh(roundedBlock(Math.max(W, H) + 0.55, 0.1, 0.25, 0.03), new THREE.MeshStandardMaterial({ color: 0x1b202b, roughness: 0.9 }));
  trim.scale.set((W + 0.55) / (Math.max(W, H) + 0.55), 1, (H + 0.55) / (Math.max(W, H) + 0.55));
  trim.position.y = -TILE_H + 0.02;
  g.add(trim);

  // pits: the slab is cut open under the cells that are one
  if (ter0.includes('H')) {
    for (const m of [slab.material, trim.material]) {
      m.onBeforeCompile = (sh) => {
        sh.uniforms.uLand = U_LAND;
        sh.uniforms.uLandSize = U_LAND_SIZE;
        sh.vertexShader = 'varying vec2 vPitP;\n' + sh.vertexShader.replace('#include <begin_vertex>', '#include <begin_vertex>\n  vPitP = (modelMatrix * vec4(transformed, 1.0)).xz;');
        sh.fragmentShader = 'uniform sampler2D uLand; uniform vec3 uLandSize; varying vec2 vPitP;\n' + sh.fragmentShader.replace('#include <clipping_planes_fragment>', `#include <clipping_planes_fragment>
          vec2 pitUv = vPitP / uLandSize.xy + 0.5;
          if (pitUv.x > 0.0 && pitUv.x < 1.0 && pitUv.y > 0.0 && pitUv.y < 1.0 && texture2D(uLand, pitUv).r < 0.5) discard;`);
      };
    }
    const lipMat = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.95, flatShading: true, side: THREE.DoubleSide });
    const shaftMat = new THREE.MeshBasicMaterial({ vertexColors: true, side: THREE.DoubleSide });
    const rockMat = new THREE.MeshStandardMaterial({ color: 0xa89d8c, roughness: 0.95, flatShading: true });
    const rockGeo = new THREE.DodecahedronGeometry(1, 0);
    for (let i = 0; i < N; i++) {
      if (ter0[i] !== 'H') continue;
      const x = i % W, y = (i / W) | 0, pg = new THREE.Group();
      const geo = pitGeometry(i);
      pg.position.set(wx(x), 0, wz(y));
      const lip = new THREE.Mesh(geo.lip, lipMat);
      lip.receiveShadow = true;
      const rocks = new THREE.InstancedMesh(rockGeo, rockMat, 9);
      rocks.castShadow = true; rocks.receiveShadow = true;
      for (let n = 0; n < 9; n++) {
        const j = Math.floor(((n + h3(i, n, 31) * 0.8) / 9) * 30), a = (j / 30) * Math.PI * 2, r = geo.mouth(j) + 0.045, s = 0.04 + 0.05 * h3(i, n, 32);
        tmpQ.setFromEuler(tmpE.set(h3(i, n, 33) * 6, h3(i, n, 34) * 6, 0));
        rocks.setMatrixAt(n, tmpM.compose(tmpV.set(Math.cos(a) * r, 0.03 + s * 0.3, Math.sin(a) * r), tmpQ, tmpS.set(s * 1.4, s * 0.9, s)));
      }
      pg.add(lip, new THREE.Mesh(geo.shaft, shaftMat), rocks);
      g.add(pg);
      board.pits.push({ i, X: wx(x), Z: wz(y), open: true, group: pg });
    }
  }
}

function buildBoard() {
  const theme = R.theme, L = theme.light;
  buildTextures(theme);
  if (board.group) { world.remove(board.group); board.group.traverse((o) => { if (o.geometry) o.geometry.dispose(); }); }
  for (const tex of board.owned) tex.dispose();
  const g = new THREE.Group();
  Object.assign(board, { group: g, theme, owned: [], moving: [], finials: [], pits: [], pours: null, land: new Uint8Array(R.N).fill(255) });
  world.add(g);
  hemi.color.setHex(L.sky); hemi.groundColor.setHex(L.ground); hemi.intensity = L.hemi;
  keyLight.color.setHex(L.key); keyLight.intensity = L.keyI;
  rimLight.color.setHex(L.rim); rimLight.intensity = L.rimI;
  const { W, H, N } = R;
  const ter0 = R.frames[0].terrain;
  U_LAND.value = new THREE.DataTexture(board.land, W, H, THREE.RedFormat, THREE.UnsignedByteType);
  U_LAND.value.unpackAlignment = 1; U_LAND.value.needsUpdate = true;
  U_LAND_SIZE.value.set(W, H, theme.cliff ? 1 : 0);
  board.owned.push(U_LAND.value);
  board.orb = null;
  if (R.orbAt) {
    board.orb = new THREE.Mesh(new THREE.OctahedronGeometry(1, 0), new THREE.MeshStandardMaterial({ color: 0xd98bff, emissive: 0x9a1cff, emissiveIntensity: 0.55, roughness: 0.15, metalness: 0.1, flatShading: true }));
    board.orb.castShadow = true;
    board.orb.visible = false;
    g.add(board.orb);
  }
  board.sideOrbs = (R.frames[0].sideOrbs || []).map(() => {
    const gem = new THREE.Mesh(new THREE.OctahedronGeometry(0.22), new THREE.MeshStandardMaterial({
      color: 0xffe684, emissive: 0xffbf22, emissiveIntensity: 0.52, flatShading: true,
    }));
    gem.visible = false;
    g.add(gem);
    return gem;
  });
  if (theme.cliff) buildLand(g, ter0, theme); else buildSlab(g, ter0);
  if (theme.sky) buildWorld(g, theme);

  const tileGeo = roundedBlock(0.985, TILE_H, 0.07, 0.035);
  const mkInst = (geo, mat, count, cast = false) => {
    const m = new THREE.InstancedMesh(geo, mat, count);
    m.instanceMatrix.setUsage(THREE.DynamicDrawUsage);
    m.receiveShadow = true;
    m.castShadow = cast;
    m.count = 0;
    m.frustumCulled = false;
    g.add(m);
    return m;
  };
  board.floor = mkInst(tileGeo, floorMaterial(theme, Math.max(W, H)), N);
  board.grass = mkInst(tileGeo, new THREE.MeshStandardMaterial({ map: TEX.grass, roughness: 0.95 }), N);
  board.ash = mkInst(tileGeo, new THREE.MeshStandardMaterial({ map: TEX.ash, roughness: 1 }), N);
  board.bed = mkInst(roundedBlock(0.995, 0.1, 0.05, 0.02), new THREE.MeshStandardMaterial({ map: TEX.bed, roughness: 0.8 }), N);
  board.magma = mkInst(roundedBlock(0.985, TILE_H, 0.07, 0.035), new THREE.ShaderMaterial({ vertexShader: MAGMA_VS, fragmentShader: MAGMA_FS, uniforms: { uTime: U_TIME } }), N);
  board.rubble = mkInst(tileGeo, new THREE.MeshStandardMaterial({ map: TEX.rubble, roughness: 1 }), N);
  board.debris = mkInst(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ map: TEX.wood, roughness: 0.9 }), N * 3, true);
  board.magma.receiveShadow = false;
  const woodGeo = roundedBlock(0.84, 0.72, 0.06, 0.04); woodGeo.translate(0, 0.72, 0);
  board.wood = mkInst(woodGeo, new THREE.MeshStandardMaterial({ map: TEX.wood, roughness: 0.85 }), N, true);
  const tuftMat = new THREE.MeshLambertMaterial({ vertexColors: true, side: THREE.DoubleSide });
  tuftMat.onBeforeCompile = (sh) => {
    sh.uniforms.uTime = U_TIME;
    sh.vertexShader = 'uniform float uTime;\n' + sh.vertexShader.replace('#include <begin_vertex>', `#include <begin_vertex>
      #ifdef USE_INSTANCING
      vec3 ip = vec3(instanceMatrix[3][0], instanceMatrix[3][1], instanceMatrix[3][2]);
      #else
      vec3 ip = vec3(0.0);
      #endif
      float sway = sin(uTime * 1.6 + ip.x * 0.8 + ip.z * 0.55) * 0.6 + sin(uTime * 3.3 + ip.x * 2.1) * 0.25;
      transformed.x += sway * 0.22 * position.y;
      transformed.z += sway * 0.12 * position.y;
`);
  };
  board.tufts = mkInst(tuftGeometry(theme.grass), tuftMat, N * 5);
  board.blooms = theme.bloom ? mkInst(new THREE.IcosahedronGeometry(0.052, 0), new THREE.MeshStandardMaterial({ roughness: 0.6, emissive: 0xffffff, emissiveIntensity: 0.12 }), N * 2) : null;
  board.tufts.receiveShadow = false;
  board.tuftCells = new Int32Array(N * 5);
  for (const m of [board.floor, board.grass, board.ash, board.bed, board.wood, board.tufts, board.rubble, board.debris, ...(theme.bloom ? [board.blooms] : [])]) {
    m.setColorAt(0, tmpC.setRGB(1, 1, 1));
    m.instanceColor.setUsage(THREE.DynamicDrawUsage);
  }

  // water surfaces (lake + puddles)
  {
    const base = new THREE.PlaneGeometry(1, 1).rotateX(-Math.PI / 2);
    const wg = new THREE.InstancedBufferGeometry();
    wg.index = base.index;
    wg.setAttribute('position', base.attributes.position);
    wg.setAttribute('uv', base.attributes.uv);
    board.wPos = instAttr(wg, 'aPos', N, 3);
    board.wPar = instAttr(wg, 'aPar', N, 4);
    wg.instanceCount = 0;
    const wm = new THREE.ShaderMaterial({ vertexShader: WATER_VS, fragmentShader: WATER_FS, uniforms: { uTime: U_TIME, uTint: { value: theme.water.map((c) => new THREE.Vector3(...c)) } }, transparent: true, depthWrite: false });
    board.water = new THREE.Mesh(wg, wm);
    board.water.frustumCulled = false;
    board.water.renderOrder = 1;
    board.waterGeo = wg;
    g.add(board.water);
  }

  // static features from the first frame: stone walls, braziers, pylons (the engine never changes them)
  const wallCells = [], braziers = [], pylons = [];
  for (let i = 0; i < N; i++) {
    if (ter0[i] === '#') wallCells.push(i);
    if (ter0[i] === 'B') braziers.push(i);
    if (ter0[i] === 'P') pylons.push(i);
  }
  for (const [geo, mat] of WALLS[theme.wall.shape](theme)) {
    const walls = new THREE.InstancedMesh(geo, mat, Math.max(1, wallCells.length));
    walls.castShadow = true; walls.receiveShadow = true;
    wallCells.forEach((i, n) => {
      tmpM.compose(tmpV.set(wx(i % W), 0, wz((i / W) | 0)), tmpQ.identity(), tmpS.set(1, 0.92 + h2(i, 3) * 0.16, 1));
      walls.setMatrixAt(n, tmpM);
      const v = 0.9 + h2(i, 7) * 0.18;
      walls.setColorAt(n, tmpC.setRGB(v, v, v * 1.02));
    });
    walls.count = wallCells.length;
    g.add(walls);
  }

  board.braziers = braziers;
  board.pylons = pylons;
  const stoneMat = new THREE.MeshStandardMaterial({ map: TEX.stone, color: theme.stone, roughness: 0.9 });
  const ironMat = new THREE.MeshStandardMaterial({ color: theme.metal, roughness: 0.45, metalness: 0.7 });
  const coalMat = new THREE.MeshStandardMaterial({ color: 0x2a0d04, emissive: 0xff5a12, emissiveIntensity: 1.6, roughness: 1 });
  const bowlGeo = new THREE.LatheGeometry([new THREE.Vector2(0.0, 0.0), new THREE.Vector2(0.2, 0.01), new THREE.Vector2(0.33, 0.12), new THREE.Vector2(0.37, 0.2), new THREE.Vector2(0.34, 0.2), new THREE.Vector2(0.3, 0.13), new THREE.Vector2(0.0, 0.1)], 18);
  for (const i of braziers) {
    const x = i % W, y = (i / W) | 0;
    const b = new THREE.Group();
    b.position.set(wx(x), 0, wz(y));
    const ped = new THREE.Mesh(new THREE.CylinderGeometry(0.22, 0.3, 0.34, 8), stoneMat);
    ped.position.y = 0.17; ped.castShadow = true; ped.receiveShadow = true;
    const bowl = new THREE.Mesh(bowlGeo, ironMat);
    bowl.position.y = 0.33; bowl.castShadow = true;
    const coals = new THREE.Mesh(new THREE.CircleGeometry(0.29, 16).rotateX(-Math.PI / 2), coalMat);
    coals.position.y = 0.46;
    for (let k = 0; k < 4; k++) {
      const leg = new THREE.Mesh(new THREE.BoxGeometry(0.05, 0.22, 0.05), ironMat);
      const a = (k / 4) * Math.PI * 2 + Math.PI / 4;
      leg.position.set(Math.cos(a) * 0.27, 0.38, Math.sin(a) * 0.27);
      b.add(leg);
    }
    b.add(ped, bowl, coals);
    g.add(b);
  }
  board.pylonTops = [];
  const copper = new THREE.MeshStandardMaterial({ color: theme.accentMetal, roughness: 0.35, metalness: 0.85 });
  const poleMat = new THREE.MeshStandardMaterial({ color: 0x343a48, roughness: 0.5, metalness: 0.6 });
  for (const i of pylons) {
    const x = i % W, y = (i / W) | 0;
    const p = new THREE.Group();
    p.position.set(wx(x), 0, wz(y));
    const base = new THREE.Mesh(roundedBlock(0.62, 0.22, 0.08, 0.03), stoneMat);
    base.position.y = 0.22; base.castShadow = true; base.receiveShadow = true;
    const pole = new THREE.Mesh(new THREE.CylinderGeometry(0.06, 0.1, 1.5, 10), poleMat);
    pole.position.y = 0.95; pole.castShadow = true;
    p.add(base, pole);
    for (let k = 0; k < 3; k++) {
      const coil = new THREE.Mesh(new THREE.TorusGeometry(0.17 - k * 0.025, 0.035, 8, 20).rotateX(Math.PI / 2), copper);
      coil.position.y = 0.6 + k * 0.28; coil.castShadow = true;
      p.add(coil);
    }
    const orbMat = new THREE.MeshStandardMaterial({ color: 0xbffcff, emissive: 0x4fe6ff, emissiveIntensity: 1.8, roughness: 0.2 });
    const orb = new THREE.Mesh(new THREE.IcosahedronGeometry(0.15, 2), orbMat);
    orb.position.y = 1.78;
    const cap = new THREE.Mesh(new THREE.TorusGeometry(0.2, 0.025, 6, 24).rotateX(Math.PI / 2), copper);
    cap.position.y = 1.62;
    p.add(orb, cap);
    g.add(p);
    board.pylonTops.push({ i, x: wx(x), z: wz(y), mat: orbMat });
  }
  // ice materials get a cold fresnel rim so they read as ice, not glass or stone
  const icy = (m, k) => {
    m.onBeforeCompile = (sh) => {
      sh.fragmentShader = sh.fragmentShader.replace('#include <emissivemap_fragment>', `#include <emissivemap_fragment>
        float iceRim = pow(1.0 - abs(dot(normal, normalize(vViewPosition))), 2.0);
        totalEmissiveRadiance += vec3(0.55, 0.85, 1.0) * iceRim * ${k.toFixed(2)};`);
    };
    return m;
  };
  // ice crystals (ice sources, terrain 'I'): a stone base with a cluster of glowing shards
  const shardGeo = new THREE.LatheGeometry([new THREE.Vector2(0, 0), new THREE.Vector2(0.5, 0.07), new THREE.Vector2(0.4, 0.72), new THREE.Vector2(0, 1)], 5);
  const crystalMat = icy(new THREE.MeshStandardMaterial({ color: 0xc6efff, emissive: 0x4cc4ff, emissiveIntensity: 0.6, roughness: 0.08, metalness: 0.05, transparent: true, opacity: 0.92, flatShading: true }), 0.9);
  board.crystalMat = crystalMat;
  board.crystals = [];
  for (let i = 0; i < N; i++) {
    if (ter0[i] !== 'I') continue;
    const x = i % W, y = (i / W) | 0;
    const cg = new THREE.Group();
    cg.position.set(wx(x), 0, wz(y));
    const base = new THREE.Mesh(roundedBlock(0.68, 0.18, 0.08, 0.03), stoneMat);
    base.position.y = 0.18; base.castShadow = true; base.receiveShadow = true;
    cg.add(base);
    for (const [ox, oz, hgt, wid, tx, tz] of [[0, 0, 1.6, 0.21, 0, 0], [0.2, 0.08, 1.05, 0.15, 0.1, -0.38], [-0.19, 0.06, 0.95, 0.14, -0.05, 0.42], [0.04, -0.2, 0.8, 0.13, 0.36, 0.08], [-0.06, 0.21, 0.7, 0.12, -0.34, -0.1]]) {
      const m = new THREE.Mesh(shardGeo, crystalMat);
      m.position.set(ox, 0.16, oz);
      m.scale.set(wid, hgt, wid);
      m.rotation.set(tx, h2(i, Math.round(hgt * 10)) * 6, tz);
      m.castShadow = true;
      cg.add(m);
    }
    g.add(cg);
    board.crystals.push({ i, x: wx(x), z: wz(y) });
  }
  // wooden towers ('T'): legs, braces, a platform and a roof, each with its own materials so damage can char them;
  // the pivot sits at the base so a collapse can tip the whole tower over one edge
  board.towers = [];
  for (let i = 0; i < N; i++) {
    if (ter0[i] !== 'T') continue;
    const x = i % W, y = (i / W) | 0;
    const wood = new THREE.MeshStandardMaterial({ map: TEX.wood, roughness: 0.85 });
    const dark = new THREE.MeshStandardMaterial({ color: 0x5a3a22, roughness: 0.9 });
    const roofM = new THREE.MeshStandardMaterial({ roughness: 0.8 });
    const pivot = new THREE.Group();
    const body = new THREE.Group();
    pivot.add(body);
    const add = (geo, mat, px, py, pz, rx = 0, ry = 0, rz = 0, tag = '') => {
      const m = new THREE.Mesh(geo, mat);
      m.position.set(px, py, pz); m.rotation.set(rx, ry, rz); m.castShadow = true; m.receiveShadow = true; m.userData.tag = tag;
      body.add(m); return m;
    };
    const legGeo = new THREE.BoxGeometry(0.11, 1.8, 0.11);
    for (const [lx, lz] of [[-0.32, -0.32], [0.32, -0.32], [-0.32, 0.32], [0.32, 0.32]]) add(legGeo, dark, lx, 0.9, lz);
    const braceGeo = new THREE.BoxGeometry(0.06, 0.9, 0.06);
    const braces = [];
    for (const [bx, bz, ry] of [[0, -0.32, 0], [0, 0.32, 0], [-0.32, 0, Math.PI / 2], [0.32, 0, Math.PI / 2]]) {
      braces.push(add(braceGeo, dark, bx, 0.55, bz, 0, ry, 0.95, 'brace'));
      braces.push(add(braceGeo, dark, bx, 1.25, bz, 0, ry, -0.95, 'brace'));
    }
    add(new THREE.BoxGeometry(0.95, 0.12, 0.95), wood, 0, 1.86, 0);
    const rails = [];
    for (const [rx2, rz2, ry] of [[0, -0.44, 0], [0, 0.44, 0], [-0.44, 0, Math.PI / 2], [0.44, 0, Math.PI / 2]]) rails.push(add(new THREE.BoxGeometry(0.9, 0.22, 0.06), wood, rx2, 2.03, rz2, 0, ry, 0, 'rail'));
    const roof = add(new THREE.ConeGeometry(0.72, 0.6, 4), roofM, 0, 2.55, 0, 0, Math.PI / 4, 0, 'roof');
    for (const [px2, pz2] of [[-0.38, -0.38], [0.38, -0.38], [-0.38, 0.38], [0.38, 0.38]]) add(new THREE.BoxGeometry(0.06, 0.5, 0.06), dark, px2, 2.15, pz2);
    g.add(pivot);
    board.towers.push({ i, x, y, X: wx(x), Z: wz(y), pivot, body, braces, rails, roof, mats: [wood, dark, roofM], lean: h2(i, 5) * Math.PI * 2 });
  }
  // wind vents (wind sources, terrain 'V'): a stone ring over a dark shaft with an iron grate and fins
  board.vents = [];
  const ventMat = new THREE.MeshStandardMaterial({ color: 0x1d2a2a, roughness: 1 });
  const finMat = new THREE.MeshStandardMaterial({ color: 0x5f8f86, roughness: 0.5, metalness: 0.5 });
  for (let i = 0; i < N; i++) {
    if (ter0[i] !== 'V') continue;
    const x = i % W, y = (i / W) | 0;
    const vg = new THREE.Group();
    vg.position.set(wx(x), 0, wz(y));
    const ring = new THREE.Mesh(new THREE.CylinderGeometry(0.42, 0.46, 0.3, 16, 1, true), stoneMat);
    ring.position.y = 0.15; ring.castShadow = true; ring.receiveShadow = true;
    const rim = new THREE.Mesh(new THREE.TorusGeometry(0.42, 0.05, 6, 18).rotateX(Math.PI / 2), stoneMat);
    rim.position.y = 0.3; rim.castShadow = true;
    const hole = new THREE.Mesh(new THREE.CircleGeometry(0.4, 18).rotateX(-Math.PI / 2), ventMat);
    hole.position.y = 0.22;
    vg.add(ring, rim, hole);
    for (let k = 0; k < 4; k++) {
      const bar = new THREE.Mesh(new THREE.BoxGeometry(0.8, 0.04, 0.05), ironMat);
      bar.position.y = 0.28; bar.rotation.y = (k * Math.PI) / 4;
      vg.add(bar);
    }
    for (let k = 0; k < 3; k++) {
      const fin = new THREE.Mesh(new THREE.BoxGeometry(0.05, 0.22, 0.32), finMat);
      const a = (k / 3) * Math.PI * 2;
      fin.position.set(Math.cos(a) * 0.5, 0.2, Math.sin(a) * 0.5); fin.rotation.y = -a; fin.castShadow = true;
      vg.add(fin);
    }
    g.add(vg);
    board.vents.push({ i, x: wx(x), z: wz(y) });
  }
  // ice that comes and goes, filled every draw: shards (frost spikes, ice around frozen feet, wall tops) and
  // blocks (ice walls, the ice block around a frozen player's legs)
  board.iceMat = icy(new THREE.MeshStandardMaterial({ color: 0xc8eeff, emissive: 0x3aa8dd, emissiveIntensity: 0.45, roughness: 0.1, metalness: 0.02, transparent: true, opacity: 0.86, flatShading: true }), 1.0);
  board.shards = mkInst(shardGeo, board.iceMat, N * 6 + 128, true);
  const blockGeo = roundedBlock(0.9, 1.1, 0.13, 0.06); blockGeo.translate(0, 1.1, 0);
  board.wallMat = icy(new THREE.MeshStandardMaterial({ color: 0xa8e2ff, emissive: 0x3a9fd6, emissiveIntensity: 0.5, roughness: 0.05, metalness: 0.02, transparent: true, opacity: 0.7 }), 1.2);
  board.blocks = mkInst(blockGeo, board.wallMat, N + 32, true);
  for (const m of [board.shards, board.blocks]) {
    m.receiveShadow = false;
    m.setColorAt(0, tmpC.setRGB(1, 1, 1));
    m.instanceColor.setUsage(THREE.DynamicDrawUsage);
  }
  board.iceLevel = new Float32Array(N);

  board.lastTerrain = null;
  board.grassIdx = new Int32Array(N);
  board.woodIdx = new Int32Array(N);
  board.burnLevel = new Float32Array(N);
}

function isWaterCh(c) { return c === '~' || c === 'o' || c === ';' || c === 'c' || c === 'r'; }

function updateTerrain(ter) {
  if (ter === board.lastTerrain) return;
  board.lastTerrain = ter;
  const { W, N } = R;
  let nf = 0, ng = 0, na = 0, nb = 0, nm = 0, nw = 0, nt = 0, nwat = 0, nr = 0, nd = 0, nbl = 0;
  const { ash, bloom } = board.theme;
  const WP = board.wPos.array, WQ = board.wPar.array;
  for (let i = 0; i < N; i++) {
    const c = ter[i];
    const x = i % W, y = (i / W) | 0;
    const X = wx(x), Z = wz(y);
    const v = 0.9 + h2(i, 1) * 0.16;
    tmpQ.setFromAxisAngle(UP, (Math.floor(h2(i, 2) * 4)) * Math.PI / 2);
    if (c === 'R' || c === 'r') {
      // rubble of a fallen tower: broken stones and a few charred planks
      tmpM.compose(tmpV.set(X, 0, Z), tmpQ, tmpS.set(1, 1, 1));
      board.rubble.setMatrixAt(nr, tmpM); board.rubble.setColorAt(nr, tmpC.setRGB(v, v, v)); nr++;
      for (let k = 0; k < 3; k++) {
        if (h3(i, k, 91) < 0.25) continue;
        const ch = 0.45 + h3(i, k, 92) * 0.5;
        tmpQ.setFromEuler(tmpE.set((h3(i, k, 93) - 0.5) * 0.5, h3(i, k, 94) * 6.28, (h3(i, k, 95) - 0.5) * 0.4));
        tmpM.compose(tmpV.set(X + (h3(i, k, 96) - 0.5) * 0.6, 0.05, Z + (h3(i, k, 97) - 0.5) * 0.6), tmpQ, tmpS.set(0.7 * (0.6 + h3(i, k, 98) * 0.5), 0.08, 0.12));
        board.debris.setMatrixAt(nd, tmpM); board.debris.setColorAt(nd, tmpC.setRGB(ch, ch * 0.9, ch * 0.85)); nd++;
      }
    } else if (c === '.' || c === 'o' || c === '=' || c === 'B' || c === 'P' || c === 'I' || c === 'V' || c === 'T') {
      tmpM.compose(tmpV.set(X, 0, Z), tmpQ, tmpS.set(1, 1, 1));
      board.floor.setMatrixAt(nf, tmpM); board.floor.setColorAt(nf, tmpC.setRGB(v, v * 0.99, v * 0.96)); nf++;
    } else if (c === ',' || c === ';') {
      tmpM.compose(tmpV.set(X, 0, Z), tmpQ, tmpS.set(1, 1, 1));
      board.grass.setMatrixAt(ng, tmpM); board.grass.setColorAt(ng, tmpC.setRGB(v, v, v)); ng++;
      board.grassIdx[ng - 1] = i;
      for (let k = 0; k < 5; k++) {
        const ox = (h3(i, k, 1) - 0.5) * 0.78, oz = (h3(i, k, 2) - 0.5) * 0.78;
        const s = 0.75 + h3(i, k, 3) * 0.7;
        tmpQ.setFromAxisAngle(UP, h3(i, k, 4) * 6.28);
        tmpM.compose(tmpV.set(X + ox, 0, Z + oz), tmpQ, tmpS.set(s, s * (0.85 + h3(i, k, 5) * 0.5), s));
        board.tufts.setMatrixAt(nt, tmpM);
        board.tuftCells[nt] = i;
        nt++;
      }
      for (let k = 0; bloom && k < 2; k++) {
        if (h3(i, k, 6) > 0.3) continue;
        tmpM.compose(tmpV.set(X + (h3(i, k, 7) - 0.5) * 0.7, 0.17 + h3(i, k, 8) * 0.06, Z + (h3(i, k, 9) - 0.5) * 0.7), tmpQ, tmpS.setScalar(0.8 + 0.5 * h3(i, k, 10)));
        board.blooms.setMatrixAt(nbl, tmpM);
        board.blooms.setColorAt(nbl, tmpC.setHex(bloom[Math.floor(h3(i, k, 11) * bloom.length)]));
        nbl++;
      }
    } else if (c === '_' || c === 'c') {
      tmpM.compose(tmpV.set(X, 0, Z), tmpQ, tmpS.set(1, 1, 1));
      board.ash.setMatrixAt(na, tmpM); board.ash.setColorAt(na, tmpC.setRGB(v * ash, v * ash, v * ash)); na++;
    } else if (c === '~') {
      tmpM.compose(tmpV.set(X, -0.26, Z), tmpQ, tmpS.set(1, 1, 1));
      board.bed.setMatrixAt(nb, tmpM); board.bed.setColorAt(nb, tmpC.setRGB(v, v, v)); nb++;
    } else if (c === 'M') {
      tmpM.compose(tmpV.set(X, -0.04, Z), tmpQ.identity(), tmpS.set(1, 1, 1));
      board.magma.setMatrixAt(nm, tmpM); nm++;
    }
    if (c === '=') {
      tmpM.compose(tmpV.set(X, 0, Z), tmpQ.setFromAxisAngle(UP, (h2(i, 9) - 0.5) * 0.12), tmpS.set(1, 1, 1));
      board.wood.setMatrixAt(nw, tmpM);
      board.woodIdx[nw] = i;
      nw++;
    }
    if (isWaterCh(c)) {
      const lake = c === '~';
      const nb4 = (xx, yy) => (xx >= 0 && yy >= 0 && xx < W && yy < R.H && isWaterCh(ter[yy * W + xx]) ? 1 : 0);
      const mask = nb4(x, y - 1) * 1 + nb4(x + 1, y) * 2 + nb4(x, y + 1) * 4 + nb4(x - 1, y) * 8;
      WP[nwat * 3] = X; WP[nwat * 3 + 1] = lake ? LAKE_Y : PUDDLE_Y; WP[nwat * 3 + 2] = Z;
      WQ[nwat * 4] = lake ? 0 : 1; WQ[nwat * 4 + 1] = mask; WQ[nwat * 4 + 2] = h2(i, 11); WQ[nwat * 4 + 3] = 0;
      nwat++;
    }
  }
  const fin = (m, n) => { m.count = n; m.instanceMatrix.needsUpdate = true; if (m.instanceColor) m.instanceColor.needsUpdate = true; };
  fin(board.floor, nf); fin(board.grass, ng); fin(board.ash, na); fin(board.bed, nb); fin(board.magma, nm); fin(board.wood, nw); fin(board.tufts, nt);
  fin(board.rubble, nr); fin(board.debris, nd);
  if (bloom) fin(board.blooms, nbl);
  if (board.pours) updatePours(ter);
  // a pit filled by a fallen tower or taken by magma closes
  for (const p of board.pits) {
    p.open = ter[p.i] === 'H';
    if (p.group) p.group.visible = p.open;
    board.land[p.i] = p.open ? 0 : 255;
  }
  U_LAND.value.needsUpdate = true;
  board.nGrass = ng; board.nWood = nw; board.nTufts = nt;
  board.waterGeo.instanceCount = nwat;
  flushAttr(board.wPos, nwat); flushAttr(board.wPar, nwat);
}

// ---------------------------------------------------------------------------------------------------------------
// Seats: rigs, rings, labels
// ---------------------------------------------------------------------------------------------------------------

const rigs = [];

function buildRigs() {
  for (const r of rigs) world.remove(r.root);
  rigs.length = 0;
  for (const s of R.seats) {
    const rig = s.dummy ? new DummyRig(s.color) : new ChibiRig(s.color);
    world.add(rig.root);
    rigs.push(rig);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// HUD
// ---------------------------------------------------------------------------------------------------------------

const hud = { seats: [], labels: [], floaters: [], lastFeedKey: '', markers: [] };

// Index the history once. A seek and forward playback use the same lookup.
function buildChat() {
  const channel = $('chat-team');
  channel.replaceChildren();
  $('chat-log').replaceChildren();
  $('chat-toggle').hidden = true;
  $('chat-toggle').setAttribute('aria-expanded', 'false');
  $('chat').hidden = true;
  $('chat-bubbles').setAttribute('aria-pressed', 'true');
  $('chat-translated').setAttribute('aria-pressed', 'false');
  hud.chat = null;
  if (!R.signals.length) return;
  const stream = () => ({ ticks: [], rows: [] });
  const channelStream = () => ({ ...stream(), translated: stream() });
  const teams = R.teamNames.map(channelStream), seats = R.seats.map(stream), all = channelStream();
  for (const e of R.signals) {
    if (!Number.isInteger(e.seat) || !Number.isInteger(e.team) || !teams[e.team] ||
        R.seats[e.seat]?.team !== e.team || !Number.isInteger(e.tick) || e.tick < 0 ||
        !Number.isInteger(e.word) || e.word < 0 || e.word > 0xffffff) continue;
    const text = typeof e.text === 'string' ? e.text.trim() : '';
    const row = { ...e, text, bubble: e.word ? text || '#' + e.word : '' };
    const channels = [all, teams[e.team], seats[e.seat]];
    if (text) channels.push(all.translated, teams[e.team].translated);
    for (const list of channels) {
      list.ticks.push(e.tick);
      list.rows.push(row);
    }
  }
  if (!all.rows.length) return;
  channel.add(new Option('全部队聊', '-1'));
  R.teamNames.forEach((name, team) => channel.add(new Option(name, String(team))));
  hud.chat = { seats, teams, all, team: -1, bubbles: true, translated: false, key: '' };
  for (const L of hud.labels) {
    L.bubble = document.createElement('span');
    L.bubble.className = 'chat-bubble';
    L.bubble.hidden = true;
    L.el.appendChild(L.bubble);
  }
}

function updateChat(t) {
  const chat = hud.chat;
  if (!chat) return;
  const toggle = $('chat-toggle');
  const early = t < chat.all.ticks[0];
  if (toggle.hidden !== early) toggle.hidden = early;
  const closed = early || toggle.getAttribute('aria-expanded') !== 'true';
  if ($('chat').hidden !== closed) $('chat').hidden = closed;
  const log = $('chat-log');
  if (closed) {
    if (chat.key) { log.replaceChildren(); chat.key = ''; }
    return;
  }
  const channel = chat.teams[chat.team] || chat.all;
  const list = chat.translated ? channel.translated : channel;
  const count = lowerBound(list.ticks, t);
  const key = chat.team + '/' + chat.translated + '/' + count;
  if (chat.key === key) return;
  chat.key = key;
  // Keep at least one full decision visible, even when every seat sends at once.
  const start = Math.max(0, count - Math.max(16, R.seats.length));
  const rows = [];
  if (!count) rows.push(chat.translated ? '暂无已译消息' : '暂无消息');
  for (let i = count - 1; i >= start; i--) {
    const e = list.rows[i], s = R.seats[e.seat];
    const b = document.createElement('button');
    b.className = 'chat-row';
    b.style.setProperty('--team', s.color);
    b.title = '暂停并跳到 tick ' + e.tick;
    const sender = document.createElement('strong');
    sender.textContent = fmtClock(e.tick / R.TR) + ' · ' + R.teamNames[e.team] + ' · #' + (e.seat + 1) + ' ' + s.label;
    const code = document.createElement('code');
    code.textContent = '原码 ' + e.word;
    const body = document.createElement('bdi');
    body.textContent = e.word ? e.text || '未译' : e.text ? '清除 · ' + e.text : '清除';
    b.append(sender, code, body);
    if (e.text && (e.textSource === 'team' || e.textSource === 'teammate')) {
      const source = document.createElement('small');
      source.textContent = e.textSource === 'team' ? '全队码表' : '队友借译';
      b.append(source);
    }
    b.onclick = () => { setPlaying(false); seekTo(e.tick); };
    rows.push(b);
  }
  if (start) {
    const older = document.createElement('button');
    older.textContent = '跳到更早消息';
    older.onclick = () => { setPlaying(false); seekTo(list.ticks[start - 1]); };
    rows.push(older);
  }
  log.replaceChildren(...rows);
  log.scrollTop = 0;
}

function updateBubble(L, S, si, t) {
  const chat = hud.chat, list = chat.seats[si];
  const e = list.rows[lowerBound(list.ticks, t) - 1];
  const visible = chat.bubbles && (chat.team < 0 || chat.team === S.team) &&
    e && e.word && t - e.tick < 2 * R.TR && (S.deathTick < 0 || t < S.deathTick);
  const msg = visible && (!chat.translated || e.text) ? e.bubble : '';
  if (L.cache.message !== msg) {
    setText(L.bubble, L.cache, 'message', msg);
    L.bubble.hidden = !msg;
    L.cache.bubbleWidth = Math.min(140, labelWidth(msg) * 1.25 + 10);
  }
  if (msg) {
    L.h += 26;
    L.w = Math.max(L.w, L.cache.bubbleWidth);
  }
}

// Stop before a new decision can replace the row under a pointer or reset a scroll.
for (const kind of ['pointerdown', 'wheel', 'focusin']) {
  $('chat-log').addEventListener(kind, () => { if (playing) setPlaying(false); }, { passive: true });
}
$('chat-translated').onclick = () => {
  hud.chat.translated = !hud.chat.translated;
  $('chat-translated').setAttribute('aria-pressed', String(hud.chat.translated));
  updateChat(playT);
  requestDraw();
};
$('chat-toggle').onclick = () => {
  $('chat-toggle').setAttribute('aria-expanded', String($('chat').hidden));
  updateChat(playT);
};
$('chat-team').onchange = () => {
  hud.chat.team = Number($('chat-team').value);
  updateChat(playT);
  requestDraw();
};
$('chat-bubbles').onclick = () => {
  hud.chat.bubbles = !hud.chat.bubbles;
  $('chat-bubbles').setAttribute('aria-pressed', String(hud.chat.bubbles));
  requestDraw();
};

function buildHud() {
  const seatsEl = $('seats');
  seatsEl.innerHTML = '';
  hud.seats = [];
  hud.teams = []; // team mode: one line per team over its members
  seatsEl.classList.toggle('compact', R.nSeats > 8);
  $('labels').classList.toggle('teams', R.teamSize > 1);
  let lastTeam = -1;
  for (const s of R.seats) {
    if (R.teamSize > 1 && s.team !== lastTeam) {
      const h = document.createElement('div');
      h.className = 'team-head';
      h.style.setProperty('--team', s.color);
      h.innerHTML = `<i></i><b title="${esc(R.teamNames[s.team])}">${esc(R.teamNames[s.team])}</b><span class="team-state"></span><span class="seat-kills">击杀 <b>0</b></span>`;
      seatsEl.appendChild(h);
      hud.teams.push({ el: h, state: h.querySelector('.team-state'), kills: h.querySelector('.seat-kills b'), cache: {} });
      lastTeam = s.team;
    }
    const el = document.createElement('div');
    el.className = 'seat';
    el.style.setProperty('--team', s.color);
    const slotHtml = Array.from({ length: R.slots }, () => '<span class="slot empty"><em></em><span class="eb"><b></b></span><span class="en"></span><i class="lost"></i></span>').join('');
    el.innerHTML = `
      <div class="seat-top"><span class="seat-badge">${s.seat + 1}</span><span class="seat-name" title="${esc(s.full)}">${esc(s.label)}</span>
        <span class="seat-state"></span><span class="seat-kills">击杀 <b>0</b></span></div>
      <div class="seat-mid"><div class="hp"><i></i><b></b></div><span class="hp-num">100</span></div>
      <div class="slots" title="元素槽（最后一个是最近取的）">${slotHtml}</div>`;
    seatsEl.appendChild(el);
    const slotEls = [...el.querySelectorAll('.slot')];
    hud.seats.push({
      el, kills: el.querySelector('.seat-kills b'), hp: el.querySelector('.hp'), hpFill: el.querySelector('.hp b'), hpGhost: el.querySelector('.hp i'),
      hpNum: el.querySelector('.hp-num'), state: el.querySelector('.seat-state'), cache: {},
      slots: slotEls.map((x) => ({ el: x, icon: x.querySelector('em'), fill: x.querySelector('.eb b'), num: x.querySelector('.en'), lost: x.querySelector('.lost') })),
    });
  }

  const labelsEl = $('labels');
  labelsEl.innerHTML = '';
  hud.labels = R.seats.map((s) => {
    const el = document.createElement('div');
    el.className = 'tag';
    el.style.setProperty('--team', s.color);
    const orbs = Array.from({ length: R.slots }, () => '<span class="orb empty"><b></b><em></em></span>').join('');
    const badges = '<span class="sbadge wet" hidden><em>湿</em></span><span class="sbadge burn" hidden><em>燃</em></span><span class="sbadge safe" hidden><em>稳</em></span>';
    el.innerHTML = `<div class="orbs">${orbs}${badges}</div><div class="name"><i></i><span>${esc(s.label)}</span><em class="st"></em></div><div class="bar"><b></b></div>`;
    labelsEl.appendChild(el);
    return {
      el, bar: el.querySelector('.bar b'), st: el.querySelector('.st'), cache: {},
      orbs: [...el.querySelectorAll('.orb')].map((o) => ({ el: o, fill: o.querySelector('b'), txt: o.querySelector('em') })),
      wetB: el.querySelector('.sbadge.wet'), burnB: el.querySelector('.sbadge.burn'), safeB: el.querySelector('.sbadge.safe'),
    };
  });

  buildChat();
  // wind meters over the tornadoes: one segment per second a fresh one lasts (two tags per seat: its tornado and
  // the one before, still breaking up)
  hud.windTags = Array.from({ length: R.tornadoes.size ? R.nSeats * 2 : 0 }, () => {
    const el = document.createElement('div');
    el.className = 'wtag';
    el.style.setProperty('--n', String(Math.max(1, Math.round(R.tornadoTicks / R.TR))));
    el.innerHTML = '<em>风</em><div class="wbar"><i></i><b></b></div><span></span>';
    labelsEl.appendChild(el);
    return { el, fill: el.querySelector('b'), ghost: el.querySelector('i'), note: el.querySelector('span'), cache: {} };
  });

  hud.towerTags = (board.towers || []).map((tw) => {
    const el = document.createElement('div');
    el.className = 'ttag';
    el.innerHTML = '<div class="tbar"><b></b></div>';
    labelsEl.appendChild(el);
    return { el, fill: el.querySelector('b'), tw, cache: {} };
  });

  const flEl = $('floaters');
  flEl.innerHTML = '';
  hud.floaters = [];
  for (let i = 0; i < 24; i++) {
    const el = document.createElement('div');
    el.className = 'floater';
    flEl.appendChild(el);
    hud.floaters.push({ el, key: '' });
  }

  // timeline markers
  const mk = $('markers');
  mk.innerHTML = '';
  hud.markers = [];
  const koTicks = R.feed.filter((f) => f.marker === 'ko').map((f) => f.tick);
  const fallTicks = R.feed.filter((f) => f.marker === 'fall').map((f) => f.tick);
  for (const f of R.feed) {
    if (!f.marker) continue;
    if (f.marker === 'wind' && fallTicks.some((x) => Math.abs(x - f.tick) <= 3)) continue; // the gust or tornado behind a fall
    if ((f.marker === 'zap' || f.marker === 'spear' || f.marker === 'jet' || f.marker === 'freeze' || f.marker === 'fall') && koTicks.some((x) => Math.abs(x - f.tick) <= 3)) continue;
    if ((f.marker === 'freeze' || f.marker === 'wind' || f.marker === 'chain') && hud.markers.some((m) => m.kind === f.marker && Math.abs(m.tick - f.tick) <= 6)) continue;
    const b = document.createElement('button');
    b.type = 'button';
    const zapKo = f.marker === 'ko' && R.feed.some((g) => g.marker === 'zap' && Math.abs(g.tick - f.tick) <= 3);
    b.className = `mk ${f.marker}${zapKo ? ' zapko' : ''}`;
    b.style.left = `${(f.tick / R.tEnd) * 100}%`;
    b.textContent = { ko: '✕', zap: '电', spear: '枪', jet: '推', freeze: '冻', wind: '风', collapse: '塌', chain: '链', fall: R.isVoid ? '坠' : '坑', orb: '珠' }[f.marker] || '';
    b.title = `${fmtClock(f.tick / R.TR)}  ${f.html.replace(/<[^>]+>/g, '')}`;
    b.addEventListener('click', () => { seekTo(Math.max(0, f.tick - 1.5 * R.TR)); });
    mk.appendChild(b);
    hud.markers.push({ el: b, tick: f.tick, past: null, kind: f.marker });
  }
  $('t-end').textContent = fmtClock(R.endTick / R.TR, false);
  const mode = modeLabel(R.teams, R.teamSize);
  const chips = R.opening.map((e) => `<i class="el ${EL_KEYS[e]}">${EL_CN[EL_KEYS[e]]}</i>`).join('');
  hud.venue = `<b>${esc(R.mapName)}</b>${chips ? ` · 开局 ${chips}` : ''} · ${mode} · ${R.nSeats} 名选手`;
  $('venue').innerHTML = hud.venue;
  let card = $('opening');
  if (!card) { // made here, not in replay.html: a browser may still hold the page of an older viewer
    card = document.createElement('div');
    card.id = card.className = 'opening';
    card.hidden = true;
    card.setAttribute('aria-hidden', 'true');
    $('labels').before(card);
  }
  card.style.setProperty('--accent', R.theme.accent);
  card.innerHTML = `<h2>${esc(R.mapName)}</h2>${chips ? `<p><span>开局</span>${R.opening.map((e) => `<i class="${EL_KEYS[e]}"><svg viewBox="0 0 24 24">${EL_ICON[EL_KEYS[e]]}</svg>${EL_CN[EL_KEYS[e]]}</i>`).join('')}</p>` : ''}`;
  $('transport').hidden = false;
  hud.lastFeedKey = '';
}

function labelWidth(text) {
  let w = 18;
  for (const ch of String(text)) w += ch.charCodeAt(0) > 0x2e80 ? 11 : 6.2;
  return w;
}
// HP shown at t: discrete hits land at their event tick, steady fire / magma damage is spread over the interval.
function hpAt(si, t, k, u) {
  const S = R.seats[si];
  if (S.deathTick >= 0 && t >= S.deathTick) return 0;
  const p = R.frames[k].players[si];
  const nk = Math.min(R.frames.length - 1, k + 1);
  const q = R.frames[nk].players[si];
  const i = lowerBound(S.hits, t) - 1;
  if (i >= 0 && S.hits[i] >= R.ticks[k]) return q.hp;
  return Math.max(0, lerp(p.hp, q.hp, u));
}
function setText(el, cache, key, v) { if (cache[key] !== v) { cache[key] = v; el.textContent = v; } }

// ---------------------------------------------------------------------------------------------------------------
// Per-seat state at time t
// ---------------------------------------------------------------------------------------------------------------

const FACE_DIR = { N: [0, -1], E: [1, 0], S: [0, 1], W: [-1, 0] };
const faceYaw = (f) => { const d = FACE_DIR[f] || FACE_DIR.S; return Math.atan2(d[0], d[1]); };

function activeMove(si, t, k) {
  const p = R.frames[k].players[si];
  const nk = Math.min(R.frames.length - 1, k + 1);
  const q = R.frames[nk].players[si];
  if (q.ms !== p.ms && q.ms <= t) return q;
  return p;
}
function isRunning(si, t, k) {
  const mv = activeMove(si, t, k);
  if (mv.ml > 0 && t >= mv.ms - 0.01 && t < mv.ms + mv.ml + 0.8) return mv;
  // a move that starts within the next tick keeps the run cycle going
  for (let j = k + 1; j <= Math.min(R.frames.length - 1, k + 2); j++) {
    const q = R.frames[j].players[si];
    if (q.ml > 0 && q.ms > t && q.ms <= t + 1.0) return q;
  }
  return null;
}

// The fall into a pit a seat is in at t (from the shove until it has climbed out; the dead stay down), or null.
function fallAt(S, t) {
  for (let n = S.falls.length - 1; n >= 0; n--) {
    const f = S.falls[n];
    if (f.tick <= t) return f.dead || t < f.end ? f : null;
  }
  return null;
}

function seatPos(si, t, k, out) {
  const mv = activeMove(si, t, k);
  const u = mv.ml > 0 ? sat((t - mv.ms) / mv.ml) : 1;
  out.x = lerp(mv.ox, mv.x, u);
  out.y = lerp(mv.oy, mv.y, u);
  out.u = u;
  out.mv = mv;
  // down a pit: slide to its edge, drop in, then up the wall and over the edge to wherever the frames have them by
  // then. `depth` is 0 on the ground and 1 at the bottom, `over` 1 while over the hole.
  const f = fallAt(R.seats[si], t);
  out.fall = f; out.depth = 0; out.over = 0; out.hop = 0;
  if (f) {
    if (f.dead || t < f.climb) {
      const d = sat((t - f.over) / (f.bottom - f.over));
      const q = t < f.over ? f.brink * sat((t - f.tick) / (f.over - f.tick)) : lerp(f.brink, 1 - 0.3 * (1 - f.brink), easeOut(d * 1.4));
      out.x = lerp(f.from[0], f.pit[0], q);
      out.y = lerp(f.from[1], f.pit[1], q);
      out.depth = d * d;
      out.over = sat((t - f.over) / 0.5);
    } else {
      const c = sat((t - f.climb) / (f.end - f.climb)), q = smooth((c - 0.4) / 0.6);
      out.depth = 1 - easeOut(c / 0.62);
      out.over = 1 - sat((c - 0.55) / 0.3);
      out.hop = 0.22 * Math.sin(Math.PI * sat((c - 0.45) / 0.55));
      out.x = lerp(f.pit[0], out.x, q);
      out.y = lerp(f.pit[1], out.y, q);
    }
  }
  return out;
}

function seatYaw(si, t, k) {
  const p = R.frames[k].players[si];
  const nk = Math.min(R.frames.length - 1, k + 1);
  const q = R.frames[nk].players[si];
  let from, to, t0;
  if (q.ms !== p.ms && q.ms <= t) { from = p.face; to = q.face; t0 = q.ms; }
  else {
    const pk = Math.max(0, k - 1);
    from = R.frames[pk].players[si].face; to = p.face; t0 = R.ticks[k];
    if (p.ms > R.ticks[pk] && p.ms <= R.ticks[k]) t0 = p.ms;
  }
  return angleLerp(faceYaw(from), faceYaw(to), smooth((t - t0) / 1.4));
}

function lastAtOrBefore(arr, t) { const i = lowerBound(arr, t) - 1; return i >= 0 ? arr[i] : null; }
// The session (sorted, non-overlapping {start, end}) with start <= t < end + grace, or null.
function sessionAt(list, t, grace = 0) {
  let lo = 0, hi = list.length;
  while (lo < hi) { const mid = (lo + hi) >> 1; if (list[mid].start <= t) lo = mid + 1; else hi = mid; }
  const s = lo > 0 ? list[lo - 1] : null;
  return s && t < s.end + grace ? s : null;
}
// Spear charge level at t (fractional, -1 when not charging): it grows one step a tick from the tick after the
// charge starts; a charge that ends at a decision (the throw) ends at that frame's tick.
function chargeAt(si, t, k) {
  const nk = Math.min(R.frames.length - 1, k + 1);
  const a = R.frames[k].players[si].cg, b = R.frames[nk].players[si].cg;
  const u = nk === k ? 1 : sat((t - R.ticks[k]) / Math.max(1e-6, R.ticks[nk] - R.ticks[k]));
  if (a >= 0 && b >= 0) return lerp(a, b, u);
  if (b >= 0) return lerp(0, b, u);
  if (a >= 0 && nk === k) return a;
  return -1;
}
// Energy of each slot at t, in the order of frame k; energies glide toward the next frame's values.
function slotsAt(si, t, k, out) {
  out.length = 0;
  const nk = Math.min(R.frames.length - 1, k + 1);
  const a = R.frames[k].players[si].sl || [], b = R.frames[nk].players[si].sl || [];
  const u = nk === k ? 1 : sat((t - R.ticks[k]) / Math.max(1e-6, R.ticks[nk] - R.ticks[k]));
  for (const [el, en] of a) {
    let to = 0;
    for (const [el2, en2] of b) if (el2 === el) to = en2;
    out.push([el, lerp(en, to, u)]);
  }
  // a slot taken in this interval (a draw of a new element) shows from the start of the draw, filling from 0;
  // when it replaced the last slot (a swap) it takes that slot's place
  for (let i = 0; i < b.length; i++) {
    const [el2, en2] = b[i];
    if (a.some((x) => x[0] === el2)) continue;
    const j = i < out.length && !b.some((x) => x[0] === out[i][0]) ? i : -1;
    if (j >= 0) out[j] = [el2, lerp(0, en2, u)];
    else out.push([el2, lerp(0, en2, u)]);
  }
  return out;
}
// The jet push a seat is in at t (sliding or just stopped), or null.
function pushAt(S, t) {
  for (let i = S.pushes.length - 1; i >= 0; i--) {
    const p = S.pushes[i];
    if (p.tick > t) continue;
    return t < p.tick + p.ml + 4 ? p : null;
  }
  return null;
}

// Wet / burning at t as the fraction of the full duration left (0 = not), from the frames; a status that starts or
// ends between two frames does so at its transition (from prepare), or runs out on its own.
function statusAt(si, t, k) {
  if (!R.hasStatus) return { wet: 0, burn: 0 };
  const S = R.seats[si], nk = Math.min(R.frames.length - 1, k + 1);
  const p = R.frames[k].players[si], q = R.frames[nk].players[si];
  const T0 = R.ticks[k], T1 = R.ticks[nk];
  const tr = (kind) => { for (const c of S.status) { if (c.tick >= T1) break; if (c.tick >= T0 && c.kind === kind) return c.tick; } return null; };
  const one = (a, b, full, startKind, endKind) => {
    if (a > 0 && b > 0) return sat((b + (T1 - t)) / full);
    if (a > 0) { const end = tr(endKind) ?? Math.min(T1, T0 + a); return t < end ? sat((a - (t - T0)) / full) : 0; }
    if (b > 0) { const st = tr(startKind) ?? T0 + 1; return t >= st ? sat((b + (T1 - t)) / full) : 0; }
    return 0;
  };
  return { wet: one(p.wt || 0, q.wt || 0, R.WET, 'wet', 'dry'), burn: one(p.bn || 0, q.bn || 0, R.BURN, 'ignite', 'douse') };
}

// Share of the ticks left in which a seat that climbed out of a pit cannot be pushed into one again (`ps`).
function safeAt(si, t, k) {
  const nk = Math.min(R.frames.length - 1, k + 1), a = R.frames[k].players[si].ps || 0, b = R.frames[nk].players[si].ps || 0;
  const f = fallAt(R.seats[si], t);
  if (f && t < f.climb) return 0;
  return sat((a > 0 ? a - (t - R.ticks[k]) : b > 0 && f ? b + R.ticks[nk] - t : 0) / R.pitSafe);
}

function animState(si, t, k) {
  const S = R.seats[si];
  const TR = R.TR;
  // into a pit: flailing all the way down, then scrambling up the wall
  const fall = fallAt(S, t);
  if (fall && (fall.dead || t < fall.climb)) return { clip: 'hit', mode: 'once', start: fall.tick, speed: 1.25 };
  if (fall) return { clip: 'run', mode: 'loop', start: fall.climb, speed: 1.6, phase: 0 };
  if (S.deathTick >= 0 && t >= S.deathTick) return { clip: 'down', mode: 'once', start: S.deathTick, speed: 1.15 };
  // a hit reaction; flame hits do not interrupt one's own flame spray (two sprayers face off)
  let hit = lastAtOrBefore(S.hitAnim, t);
  const spray = sessionAt(S.sprays, t + 1, 1.5);
  if (!spray) { const fh = lastAtOrBefore(S.flameHitAnim, t); if (fh !== null && (hit === null || fh > hit)) hit = fh; }
  if (hit !== null && t - hit < HIT_TICKS) return { clip: 'hit', mode: 'once', start: hit, speed: 1.25 };
  const p = R.frames[k].players[si];
  if (p.st - (t - R.ticks[k]) > 0) return { clip: 'stun', mode: 'loop', start: hit !== null ? hit + HIT_TICKS : R.ticks[k], speed: 1, phase: si * 0.31 };
  // throw: the clip is shifted so its release lines up with the cast tick
  const lead = 4.2 / THROW_SPEED * 1.0;
  const ci = lowerBound(S.castTicks, t + lead) - 1;
  if (ci >= 0) {
    const c = S.castTicks[ci];
    const start = c - lead;
    if (t >= start && t < start + (1.05 / THROW_SPEED) * TR * 0.92) return { clip: 'throw', mode: 'once', start, speed: THROW_SPEED, cast: S.casts[ci] };
  }
  // gust: both hands thrust forward
  const gi = lowerBound(S.gustTicks, t + 1.5) - 1;
  if (gi >= 0 && t < S.gustTicks[gi] + 4) return { clip: SKILL_CLIP.flame, kind: 'shield', mode: 'hold', start: S.gustTicks[gi] - 1.5, speed: 2, hold: 0.55, sway: 0.01, swayHz: 8 };
  // ice shield: both hands pushed forward as the wall rises
  const shi = lowerBound(S.shieldTicks, t + 1.5) - 1;
  if (shi >= 0 && t < S.shieldTicks[shi] + 5) return { clip: SKILL_CLIP.flame, kind: 'shield', mode: 'hold', start: S.shieldTicks[shi] - 1.5, speed: 1.6, hold: 0.55, sway: 0.01, swayHz: 8 };
  // water jet: a thrust timed so it lands on the jet tick; back-to-back jets keep one thrust going
  const ji = lowerBound(S.jetTicks, t + JET_LEAD) - 1;
  if (ji >= 0 && t < S.jetTicks[ji] + 4) {
    let first = ji;
    while (first > 0 && S.jetTicks[first] - S.jetTicks[first - 1] <= 2) first--;
    const start = S.jetTicks[first] - JET_LEAD;
    return { clip: SKILL_CLIP.jet, kind: 'jet', mode: 'hold', start, speed: 1.6, hold: 0.42, sway: 0.03, swayHz: 16 };
  }
  // flame spray: arms out, held for the whole spray
  if (spray) return { clip: SKILL_CLIP.flame, kind: 'flame', mode: 'hold', start: spray.start - 1, speed: 1.4, hold: 0.5, sway: 0.025, swayHz: 22 };
  // spear charge: wind up and hold while the charge grows
  const chg = sessionAt(S.charges, t);
  if (chg) return { clip: SKILL_CLIP.charge, kind: 'charge', mode: 'hold', start: chg.start, speed: 1.3, hold: 0.42, sway: 0.012, swayHz: 30 };
  const run = isRunning(si, t, k);
  if (run) {
    const sp = clamp(0.667 / ((run.ml / TR) * 2), 0.55, 1.6);
    return { clip: 'run', mode: 'loop', start: run.ms, speed: sp, phase: si * 0.17 };
  }
  const d = sessionAt(S.draws, t);
  if (d) return { clip: 'pickup', mode: 'span', start: d.start, span: Math.max(8, d.end - d.start), frac: 0.95, el: d.el };
  return { clip: 'idle', mode: 'loop', start: -1e9, speed: 1, phase: si * 0.37 };
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------------------

const posTmp = { x: 0, y: 0, u: 0, mv: null };
const projV = new THREE.Vector3();
let viewW = 1, viewH = 1;
const state = { t: 0, k: 0, ready: false, ui: true };

function cellBase(c) {
  if (c === ',' || c === ';') return 'grass';
  if (c === '=') return 'wood';
  if (c === '_' || c === 'c') return 'ash';
  if (c === '~') return 'lake';
  if (c === 'M') return 'magma';
  if (c === 'H') return 'pit';
  if (c === 'T') return 'tower';
  if (c === 'R' || c === 'r') return 'rubble';
  return 'floor';
}
const stageOf = (c) => (c === '1' ? 1 : c === '2' ? 2 : c === '3' ? 3 : 0);

function drawAt(t) {
  if (!R) return;
  t = clamp(t, 0, R.tEnd);
  state.t = t;
  const TR = R.TR;
  const sec = t / TR;
  U_TIME.value = sec;
  const k = frameIndexOf(R, t);
  state.k = k;
  const F = R.frames[k];
  const nk = Math.min(R.frames.length - 1, k + 1);
  const Nf = R.frames[nk];
  const span = Math.max(1e-6, R.ticks[nk] - R.ticks[k]);
  const u = nk === k ? 1 : sat((t - R.ticks[k]) / span);
  const { W, N } = R;

  updateTerrain(F.terrain);
  decalN.begin(); decalA.begin(); flames.begin(); spritesN.begin(); spritesA.begin(); ribbons.begin(); streams.begin(); funnels.begin();
  skillLightN = 0;
  iceBegin();

  // ---- cells: fire, steam, electricity, magma glow, ring warning ----
  const fx = F.fx, fxN = Nf.fx, ter = F.terrain;
  const fxP1 = R.frames[Math.max(0, k - 1)].fx, fxP2 = R.frames[Math.max(0, k - 2)].fx;
  const fireSectors = new Float32Array(9 * 4);
  let zapCount = 0, zapX = 0, zapZ = 0;
  const ringLayer = F.ring, ringNext = F.ringNext;
  // first strike/zap event inside this frame interval: electrified cells of the next frame light up exactly then
  let zapStart = R.ticks[nk];
  for (let n = lowerBound(R.evTicks, R.ticks[k] - 0.5); n < R.events.length && R.events[n].tick < R.ticks[nk]; n++) {
    const ev = R.events[n];
    if (ev.type === 'zap' || ev.type === 'strike' || ev.type === 'chain' || (ev.type === 'spear_hit' && !ev.wall) || (ev.type === 'jet' && ev.charge)) { zapStart = Math.min(zapStart, ev.tick); }
  }
  const ringWarn = ringNext >= 0 ? sat(1 - (ringNext - t) / (t < R.ringStart ? 100 : R.ringEvery)) : 0;
  const ringShow = ringNext >= 0 && ringNext - t <= Math.max(100, R.ringEvery);
  const burnLevel = board.burnLevel;
  const iceF = R.hasIce ? F.ice : null, iceN = R.hasIce ? Nf.ice : null;

  for (let i = 0; i < N; i++) {
    const x = i % W, y = (i / W) | 0;
    const X = wx(x), Z = wz(y);
    const c = ter[i];
    const base = cellBase(c);
    const e0 = fx[i], e1 = fxN[i];
    burnLevel[i] = 0;
    board.iceLevel[i] = 0;
    if (iceF && iceN && (iceF[i] !== '0' || iceN[i] !== '0')) drawIceCell(i, X, Z, c, iceF[i] || '0', iceN[i] || '0', k, nk, t, u, sec);

    // fire with interpolation between the two surrounding frames (ignitions grow in, dying fires shrink out)
    let s0 = stageOf(e0), s1 = stageOf(e1);
    if (e0 === 'z' && s1) s0 = s1;
    if (e1 === 'z' && s0) s1 = s0;
    if (s0 || s1) {
      let amp, stage;
      if (!s0) { amp = smooth(u); stage = s1; }
      else if (!s1) { amp = 1 - smooth(u); stage = s0; }
      else { amp = 1; stage = lerp(s0, s1, smooth(u)); }
      burnLevel[i] = amp * (stage < 2 ? 0.5 : stage < 2.5 ? 1 : 1.4);
      drawFireCell(i, X, Z, base, stage, amp, sec);
      // catching fire from a burning neighbour: a few embers hop across during the interval
      if (!s0 && s1) {
        for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
          const nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= W || ny >= R.H) continue;
          const sj = stageOf(fx[ny * W + nx]);
          if (sj < 2) continue;
          for (let n = 0; n < 3; n++) {
            const q = sat(u * 1.25 - n * 0.12);
            if (q <= 0 || q >= 1) continue;
            const px = lerp(wx(nx), X, q) + (h3(i, n, 7) - 0.5) * 0.3, pz = lerp(wz(ny), Z, q) + (h3(i, n, 8) - 0.5) * 0.3;
            spritesA.add(px, 0.25 + Math.sin(q * Math.PI) * 0.6, pz, 0.16, 1, 0.65, 0.2, 1 - q * 0.5, 1, 0, 2.5, X - wx(nx), 0.6 - q * 1.2, Z - wz(ny));
          }
          break;
        }
      }
      const si = Math.min(2, (x * 3 / W) | 0) + Math.min(2, (y * 3 / R.H) | 0) * 3;
      const wgt = amp * (stage >= 1.5 && stage < 2.6 ? 1 : 0.5);
      fireSectors[si * 4] += X * wgt; fireSectors[si * 4 + 1] += Z * wgt; fireSectors[si * 4 + 2] += wgt;
    }

    // charred ground right after burning out
    if (base === 'ash') {
      const since = R.terSince[k][i];
      const age = (t - since) / TR;
      if (age >= 0 && age < 4) {
        const a = 1 - age / 4;
        if (h2(i, 77) < 0.7) {
          const ph = ((sec * 0.35 + h2(i, 5)) % 1 + 1) % 1;
          spritesN.add(X + (h2(i, 6) - 0.5) * 0.4, 0.15 + ph * 1.3, Z + (h2(i, 8) - 0.5) * 0.4, 0.45 + ph * 0.6, 0.28, 0.27, 0.27, 0.38 * a * Math.sin(ph * Math.PI), 2, h2(i, 9) * 6);
        }
        decalA.add(X, 0.012, Z, 0.9, 0.9, 1, 0.3, 0.05, 0.5 * a * a, 6, 0, h2(i, 3) * 9);
      }
    }

    // steam
    if (e0 === 's' || e1 === 's') {
      const since = e0 === 's' ? R.fxSince[k][i] : R.ticks[k];
      const amp = e0 === 's' ? (e1 === 's' ? 1 : 1 - smooth(u) * 0.6) : smooth(u);
      const yb = base === 'lake' ? LAKE_Y : 0.05;
      for (let p = 0; p < 5; p++) {
        const life = 11;
        const ph = (((t - since) / life + h3(i, p, 1)) % 1 + 1) % 1;
        const a = Math.sin(ph * Math.PI) * 0.42 * amp;
        const drift = Math.sin(sec * 1.7 + p * 2 + i) * 0.12 * ph;
        spritesN.add(X + (h3(i, p, 2) - 0.5) * 0.8 + drift, yb + 0.1 + ph * 1.6, Z + (h3(i, p, 3) - 0.5) * 0.8, 0.32 + ph * 0.75, 0.9, 0.95, 1.0, a, 2, h3(i, p, 4) * 6 + Math.floor(ph * 3));
      }
    }

    // electricity: z now, or fading for a few ticks afterwards
    let zA = 0;
    if (e0 === 'z') zA = 1;
    else if (e1 === 'z') zA = t >= zapStart ? 1 : 0;
    else if (fxP1[i] === 'z') zA = 0.45 * (1 - u);
    else if (fxP2[i] === 'z') zA = 0.15 * (1 - u);
    if (zA > 0) {
      const yb = base === 'lake' ? LAKE_Y + 0.015 : isWaterCh(c) ? PUDDLE_Y + 0.012 : 0.02;
      decalA.add(X, yb, Z, 1.02, 1.02, 0.15, 0.6, 1.0, zA, 3, 0, h2(i, 13));
      decalA.add(X, yb + 0.005, Z, 1.6, 1.6, 0.1, 0.55, 1.0, 0.1 * zA, 0);
      if (zA > 0.5) { zapCount++; zapX += X; zapZ += Z; }
      // arcs to electrified neighbours (re-rolled 20 times a second)
      const step = Math.floor(sec * 20);
      for (const [dx, dy] of [[1, 0], [0, 1]]) {
        const nx = x + dx, ny = y + dy;
        if (nx >= W || ny >= R.H) continue;
        const j = ny * W + nx;
        if (fx[j] !== 'z' && fxN[j] !== 'z') continue;
        if (h3(i, step, dx) > 0.55) continue;
        ribbons.bolt(X, yb + 0.06, Z, wx(nx), yb + 0.06, wz(ny), 4, 0.22, h3(i, step, 7 + dx) * 1e6 | 0, 0.07, 0.75, 0.97, 1, zA, false);
      }
      if (h3(i, step, 31) < 0.08) {
        const j = Math.floor(h3(i, step, 33) * N);
        if (fx[j] === 'z') {
          const jx = j % W, jy = (j / W) | 0;
          if (Math.abs(jx - x) + Math.abs(jy - y) <= 5) ribbons.bolt(X, yb + 0.12, Z, wx(jx), yb + 0.12, wz(jy), 8, 0.4, h3(i, step, 35) * 1e6 | 0, 0.075, 0.85, 0.98, 1, zA, false);
        }
      }
      if (h3(i, step, 41) < 0.25) spritesA.add(X + (h3(i, step, 42) - 0.5) * 0.8, yb + 0.15 + h3(i, step, 43) * 0.3, Z + (h3(i, step, 44) - 0.5) * 0.8, 0.3, 0.8, 1, 1, zA, 3, 0);
    }

    // magma: heat shimmer + embers + eruption when it just formed
    if (base === 'magma') {
      decalA.add(X, -0.02, Z, 1.25, 1.25, 1, 0.35, 0.06, 0.35, 0);
      const ph = ((sec * 0.4 + h2(i, 21)) % 1 + 1) % 1;
      if (h2(i, 22) < 0.45) spritesA.add(X + (h2(i, 23) - 0.5) * 0.7, 0.05 + ph * 1.4, Z + (h2(i, 24) - 0.5) * 0.7, 0.09, 1, 0.55, 0.15, Math.sin(ph * Math.PI) * 0.9, 1, 0, 2, 0, 1, 0);
      const age = (t - R.terSince[k][i]) / TR;
      if (age >= 0 && age < 1.6) {
        const a = 1 - age / 1.6;
        decalA.add(X, 0.01, Z, 1.6, 1.6, 1, 0.55, 0.1, a, 0);
        for (let p = 0; p < 3; p++) {
          const vy = 2.5 + h3(i, p, 51) * 2.5, vx = (h3(i, p, 52) - 0.5) * 1.6, vz = (h3(i, p, 53) - 0.5) * 1.6;
          const yy = 0.05 + vy * age - 4.9 * age * age;
          if (yy > 0) spritesA.add(X + vx * age, yy, Z + vz * age, 0.1, 1, 0.6, 0.15, a, 1, 0, 2.5, vx, vy - 9.8 * age, vz);
        }
      }
    }

    // next ring layer warning
    if (ringShow && c !== '#' && c !== 'B' && c !== 'P' && c !== 'M' && c !== 'H') {
      const L = Math.min(x, y, W - 1 - x, R.H - 1 - y);
      if (L === ringLayer) {
        const hot = ringWarn * ringWarn;
        const pulse = 0.7 + 0.3 * Math.sin(sec * (3 + hot * 14));
        const yb = c === '~' ? LAKE_Y + 0.02 : 0.016;
        decalN.add(X, yb, Z, 0.97, 0.97, 1, 0.42, 0.08, Math.min(1, 0.7 + 0.3 * hot) * pulse, 4);
        decalA.add(X, yb + 0.002, Z, 1.1, 1.1, 1, 0.38, 0.06, (0.18 + 0.35 * hot) * pulse, 5);
      }
    }
  }

  // grass tufts and tiles darken while burning; crates char
  if (board.nTufts) {
    for (let n = 0; n < board.nTufts; n++) {
      const b = burnLevel[board.tuftCells[n]];
      if (b > 0) board.tufts.setColorAt(n, tmpC.setRGB(lerp(1, 0.55, sat(b)), lerp(1, 0.3, sat(b)), lerp(1, 0.12, sat(b))));
      else board.tufts.setColorAt(n, tmpC.setRGB(1, 1, 1));
    }
    board.tufts.instanceColor.needsUpdate = true;
  }
  for (let n = 0; n < board.nGrass; n++) {
    const i = board.grassIdx[n];
    const b = sat(burnLevel[i]);
    const v = 0.9 + h2(i, 1) * 0.16;
    const ic = sat(board.iceLevel[i]);
    board.grass.setColorAt(n, tmpC.setRGB(v * lerp(1, 0.55, b) * lerp(1, 1.15, ic), v * lerp(1, 0.38, b) * lerp(1, 1.2, ic), v * lerp(1, 0.25, b) * lerp(1, 1.7, ic)));
  }
  if (board.nGrass) board.grass.instanceColor.needsUpdate = true;
  for (let n = 0; n < board.nWood; n++) {
    const i = board.woodIdx[n];
    const b = sat(burnLevel[i] * 0.8);
    const v = 0.92 + h2(i, 4) * 0.12;
    board.wood.setColorAt(n, tmpC.setRGB(v * lerp(1, 0.35, b), v * lerp(1, 0.25, b), v * lerp(1, 0.2, b)));
  }
  if (board.nWood) board.wood.instanceColor.needsUpdate = true;

  drawStaticFeatures(sec);
  drawWorld(sec);

  // fire lights: up to five busiest board sectors
  const order = [0, 1, 2, 3, 4, 5, 6, 7, 8].sort((a, b) => fireSectors[b * 4 + 2] - fireSectors[a * 4 + 2]);
  for (let n = 0; n < FIRE_LIGHTS.length; n++) {
    const s = order[n], w = fireSectors[s * 4 + 2];
    const L = FIRE_LIGHTS[n];
    if (w > 0.2) {
      L.position.set(fireSectors[s * 4] / w, 1.2, fireSectors[s * 4 + 1] / w);
      L.intensity = Math.min(9, 1.5 + w * 0.8) * (0.85 + 0.15 * Math.sin(sec * 13 + n * 2.1));
      L.distance = 4 + Math.min(6, Math.sqrt(w) * 1.6);
    } else { L.intensity = 0; L.position.y = -50; }
  }
  if (zapCount) {
    zapLight.position.set(zapX / zapCount, 1.6, zapZ / zapCount);
    zapLight.intensity = Math.min(40, 8 + zapCount * 1.2) * (0.7 + 0.3 * h2(Math.floor(sec * 24), 5));
  } else { zapLight.intensity = 0; zapLight.position.y = -50; }

  // ---- towers, tornadoes and rain clouds ----
  drawTowers(t, k, nk, u, sec);
  drawTornadoes(t, k, nk, u, sec);
  drawRains(t, k, nk, sec);
  if (F.sideOrbs?.length) drawSideOrbs(t, sec, F, Nf);
  drawOrb(t, sec);

  // ---- shots in flight ----
  for (const f of pendingFreezesAt(t, k)) drawFreezeWarning(f, t);
  drawShots(t, F, Nf);
  drawSpears(t, sec);

  // ---- event bursts ----
  boltLight.intensity = 0; boltLight.position.y = -50;
  let shake = 0, flash = 0;
  const e0i = lowerBound(R.evTicks, t - 35) ;
  const e1i = lowerBound(R.evTicks, t);
  for (let n = Math.max(0, e0i - 1); n < e1i; n++) {
    const e = R.events[n];
    const age = t - e.tick;
    if (age < 0) continue;
    const r = drawBurst(e, n, age, k);
    if (r) { shake = Math.max(shake, r.shake || 0); flash = Math.max(flash, r.flash || 0); }
  }

  // ---- players ----
  drawPlayers(t, k, sec);

  decalN.end(); decalA.end(); flames.end(); spritesN.end(); spritesA.end(); ribbons.end(); streams.end(); funnels.end();
  for (let i = skillLightN; i < SKILL_LIGHTS.length; i++) { SKILL_LIGHTS[i].intensity = 0; SKILL_LIGHTS[i].position.y = -50; }
  iceEnd();
  updateHud(t, k, u);

  // screen flash + camera shake are part of the picture, so they too come from t only
  $('flash').style.opacity = String(reducedMotion ? flash * 0.4 : flash);
  const shakeOn = !reducedMotion && query.get('shake') !== '0';
  const sx = shakeOn ? shake * (h2(Math.floor(sec * 40), 1) - 0.5) * 0.25 : 0;
  const sz = shakeOn ? shake * (h2(Math.floor(sec * 40), 2) - 0.5) * 0.25 : 0;
  camera.position.x += sx; camera.position.z += sz;
  renderer.render(scene, camera);
  updateRingSources(F);
  camera.position.x -= sx; camera.position.z -= sz;
}

function drawFireCell(i, X, Z, base, stage, amp, sec) {
  const big = stage >= 1.5 && stage < 2.6;
  const g = amp;
  // scorched, glowing ground under the flames
  decalN.add(X, 0.008, Z, 1.0, 1.0, 0.06, 0.03, 0.02, 0.55 * g, 6, 0, h2(i, 31) * 9);
  decalA.add(X, 0.014, Z, 1.7, 1.7, 1, 0.38, 0.06, (big ? 0.42 : 0.26) * g * (0.85 + 0.15 * Math.sin(sec * 9 + i)), 0);
  // stage 1: small bright tongues; stage 2: tall full fire; stage 3: low, dark red, smoky
  let H, Wd, count, y0 = 0;
  if (stage < 1.5) { H = lerp(0.42, 1.2, stage - 1); Wd = lerp(0.5, 0.85, stage - 1); }
  else if (stage < 2.5) { H = lerp(1.2, 1.1, stage - 2); Wd = 0.85; }
  else { H = lerp(1.1, 0.36, Math.min(1, (stage - 2.5) * 2.5)); Wd = lerp(0.85, 0.7, stage - 2.5); }
  if (base === 'wood') { y0 = 0.72; H *= 1.2; Wd *= 1.05; count = 3; }
  else if (base === 'grass') count = stage < 1.5 || stage > 2.6 ? 2 : 3;
  else { count = 2; H *= 0.7; Wd *= 0.8; }
  if (stage > 2.5) {
    // dying: glowing embers in the char
    const e = Math.min(1, (stage - 2.5) * 2) * g;
    decalA.add(X, 0.016, Z, 0.95, 0.95, 1, 0.25, 0.04, 0.55 * e * (0.8 + 0.2 * Math.sin(sec * 5 + i)), 6, 0, h2(i, 33) * 9);
  }
  const growH = 0.3 + 0.7 * g;
  for (let n = 0; n < count; n++) {
    const ox = (h3(i, n, 61) - 0.5) * 0.55, oz = (h3(i, n, 62) - 0.5) * 0.55;
    const hh = H * (0.65 + 0.5 * h3(i, n, 63)) * growH;
    flames.add(X + ox, y0 + 0.02, Z + oz, Wd * (0.75 + 0.4 * h3(i, n, 64)) * (0.6 + 0.4 * g), hh, h3(i, n, 65) * 10 + i * 0.13, stage, g);
  }
  if (base === 'wood') {
    for (const [dx, dz] of [[0.42, 0.1], [-0.4, -0.12]]) flames.add(X + dx, 0.2, Z + dz, Wd * 0.7, H * 0.6 * growH, h2(i, 71 + dx * 10), stage, g * 0.8);
  }
  // embers
  if (stage > 1.3) {
    const ne = stage < 2.6 ? 3 : 2;
    for (let n = 0; n < ne; n++) {
      const ph = ((sec * (0.55 + h3(i, n, 81) * 0.4) + h3(i, n, 82)) % 1 + 1) % 1;
      const ex = X + (h3(i, n, 83) - 0.5) * 0.6 + Math.sin(sec * 3 + n + i) * 0.12 * ph;
      const ez = Z + (h3(i, n, 84) - 0.5) * 0.6;
      spritesA.add(ex, y0 + 0.2 + ph * 2.2, ez, 0.07, 1, 0.62, 0.18, (1 - ph) * g, 1, 0, 2.2, 0, 1, 0);
    }
  }
  // smoke (mostly from dying fires)
  const ns = stage > 2.4 ? 3 : stage > 1.6 ? 1 : 0;
  for (let n = 0; n < ns; n++) {
    const ph = ((sec * 0.28 + h3(i, n, 91)) % 1 + 1) % 1;
    const dark = stage > 2.4 ? 0.1 : 0.2;
    const y1 = stage > 2.4 ? 0.35 : 0.8;
    spritesN.add(X + (h3(i, n, 92) - 0.5) * 0.5 + ph * 0.3, y0 + y1 + ph * 2.2, Z + (h3(i, n, 93) - 0.5) * 0.5 - ph * 0.2, 0.55 + ph * 1.1, dark, dark * 0.95, dark * 0.95, Math.sin(ph * Math.PI) * (stage > 2.4 ? 0.5 : 0.38) * g, 2, h3(i, n, 94) * 6);
  }
}

// ---- ice (elem-0.3) -------------------------------------------------------------------------------------------

const easeOutBack = (v) => { v = sat(v); const c1 = 1.70158; return 1 + (c1 + 1) * (v - 1) ** 3 + c1 * (v - 1) ** 2; };
const iceClassOf = (ch) => (ch === 'w' || ch === 'x' ? 2 : ch === 'f' || ch === 'g' ? 1 : 0);
const iceInst = { shard: 0, block: 0 };
const tmpE = new THREE.Euler();
function iceBegin() { iceInst.shard = 0; iceInst.block = 0; }
function iceEnd() {
  if (!board.shards) return;
  for (const [m, n] of [[board.shards, iceInst.shard], [board.blocks, iceInst.block]]) {
    m.count = n;
    m.instanceMatrix.needsUpdate = true;
    if (m.instanceColor) m.instanceColor.needsUpdate = true;
  }
}
// A crystal shard standing at (x, y, z), w wide and h tall, its top leaning `tilt` toward angle `dir`.
function addShard(x, y, z, w, h, dir, tilt, yaw, r = 1, g = 1, b = 1) {
  const m = board.shards;
  if (!m || iceInst.shard >= m.instanceMatrix.count || h <= 0.003 || w <= 0.003) return;
  tmpE.set(Math.sin(dir) * tilt, yaw, -Math.cos(dir) * tilt);
  tmpM.compose(tmpV.set(x, y, z), tmpQ.setFromEuler(tmpE), tmpS.set(w, h, w));
  m.setMatrixAt(iceInst.shard, tmpM);
  m.setColorAt(iceInst.shard, tmpC.setRGB(r, g, b));
  iceInst.shard++;
}
// An ice block standing at (x, y, z), sx by sz wide and h tall.
function addBlock(x, y, z, sx, h, sz, yaw, r = 1, g = 1, b = 1) {
  const m = board.blocks;
  if (!m || iceInst.block >= m.instanceMatrix.count || h <= 0.003) return;
  tmpM.compose(tmpV.set(x, y, z), tmpQ.setFromAxisAngle(UP, yaw), tmpS.set(sx / 0.9, h / 1.1, sz / 0.9));
  m.setMatrixAt(iceInst.block, tmpM);
  m.setColorAt(iceInst.block, tmpC.setRGB(r, g, b));
  iceInst.block++;
}

// One cell's ice at t: a frozen lake is a cracked sheet, frozen ground grows ice spikes over frost, an ice wall
// rises out of the ground; melting ice ('g' / 'x') darkens, drips and cracks, and fades out when it is gone.
function drawIceCell(i, X, Z, c, ic0, ic1, k, nk, t, u, sec) {
  const c0 = iceClassOf(ic0), c1 = iceClassOf(ic1);
  let cls = c0, ch = ic0, since = R.iceSince[k][i], amp = 1;
  if (c0) {
    if (c1 !== c0) amp = 1 - smooth(u);
    else { const s2 = R.iceSince[nk][i]; if (s2 > since + 0.01 && t >= s2) { since = s2; ch = ic1; } } // frozen again
  } else {
    cls = c1; ch = ic1; since = R.iceSince[nk][i];
    if (t < since) return;
  }
  if (amp <= 0.01) return;
  const age = t - since;
  const grow = sat(age / ICE_GROW);
  const left = since + (cls === 2 ? R.wallTicks : R.frozenTicks) - t;
  const melt = ch === 'g' || ch === 'x' ? (left <= 10 ? sat(1 - left / 10) : 0.5) : 0;
  const lake = c === '~';
  board.iceLevel[i] = cls === 1 && !lake ? amp * grow : 0;
  // fresh ice: a white flash, glints and a breath of cold mist
  if (age < 4) {
    const f = 1 - age / 4;
    decalA.add(X, (lake ? LAKE_Y : 0) + 0.045, Z, 1.7, 1.7, 0.7, 0.92, 1, 0.7 * f * f, 0);
    for (let n = 0; n < 3; n++) {
      spritesA.add(X + (h3(i, n, 71) - 0.5) * 0.8, 0.15 + h3(i, n, 72) * 0.5 + age * 0.05, Z + (h3(i, n, 73) - 0.5) * 0.8, 0.38 * f, 0.85, 0.97, 1, f, 3, h3(i, n, 74));
    }
    spritesN.add(X, 0.2 + age * 0.06, Z, 0.6 + age * 0.15, 0.93, 0.97, 1, 0.35 * f, 2, h2(i, 75) * 6);
  }
  if (cls === 1 && lake) {
    const sz = (0.4 + 0.6 * easeOut(grow)) * 1.03;
    decalN.add(X, LAKE_Y + 0.035, Z, sz, sz, 1, 1, 1, amp * (0.5 + 0.5 * grow), 10, melt, h2(i, 3));
    const step = Math.floor(sec * 3 + h2(i, 5) * 7);
    if (h2(i, step) < 0.22) spritesA.add(X + (h3(i, step, 1) - 0.5) * 0.7, LAKE_Y + 0.09, Z + (h3(i, step, 2) - 0.5) * 0.7, 0.3, 0.9, 0.98, 1, 0.85 * amp * (1 - melt), 3, h3(i, step, 3));
  } else {
    // frost on the ground (under spikes or a wall)
    const fs = 1.05 * (0.5 + 0.5 * grow);
    decalN.add(X, 0.018, Z, fs, fs, 1, 1, 1, amp * 0.95, 11, melt, h2(i, 9));
    const tr = lerp(1, 0.7, melt), tg = lerp(1, 0.85, melt);
    if (cls === 1) {
      // ice spikes jutting out of the ground (a frozen water line becomes a row of them)
      const n = 3 + (h2(i, 11) < 0.5 ? 1 : 0);
      for (let j = 0; j < n; j++) {
        const g = easeOutBack(sat((age - j * 0.35) / ICE_GROW));
        const hh = (j === 0 ? 0.62 : 0.3 + 0.32 * h3(i, j, 12)) * g * (1 - 0.5 * melt) * amp;
        const ox = j === 0 ? (h2(i, 13) - 0.5) * 0.15 : (h3(i, j, 14) - 0.5) * 0.66;
        const oz = j === 0 ? (h2(i, 15) - 0.5) * 0.15 : (h3(i, j, 16) - 0.5) * 0.66;
        const w = (j === 0 ? 0.22 : 0.15 + 0.06 * h3(i, j, 17)) * Math.max(0.35, Math.min(1, g)) * amp;
        addShard(X + ox, 0, Z + oz, w, hh, Math.atan2(ox, -oz), j === 0 ? 0.08 : 0.22 + 0.25 * h3(i, j, 18), h3(i, j, 19) * 6, tr, tg, 1);
      }
    } else {
      // an ice wall: a translucent block rising out of the ground with shards on top; cracks while melting
      const rise = easeOutBack(sat(age / 2.5));
      const hgt = 1.15 * rise * (1 - 0.2 * melt) * amp;
      const jit = left < 3 && left > 0 ? Math.sin(t * 9 + i) * 0.03 : 0;
      addBlock(X + jit, 0, Z, 0.96, hgt, 0.96, h2(i, 21) * 0.12 - 0.06, tr, tg, 1);
      addShard(X + 0.18 + jit, hgt - 0.05, Z - 0.1, 0.16 * amp, 0.42 * rise, 0.5, 0.25, h2(i, 22) * 6, tr, tg, 1);
      addShard(X - 0.2 + jit, hgt - 0.05, Z + 0.12, 0.13 * amp, 0.32 * rise, 2.5, 0.3, h2(i, 23) * 6, tr, tg, 1);
      if (melt > 0) {
        for (let n = 0; n < 2; n++) {
          ribbons.bolt(X - 0.28 + n * 0.5, hgt * 0.95, Z + 0.49, X - 0.18 + n * 0.42, 0.12, Z + 0.49, 4, 0.12, (i * 31 + n * 7) | 0, 0.03, 0.85, 0.97, 1, 0.35 + 0.55 * melt, true);
        }
      }
    }
  }
  if (melt > 0) {
    const top = cls === 2 ? 1.05 : lake ? 0 : 0.4;
    for (let n = 0; n < (lake ? 0 : 3); n++) {
      const ph = ((sec * 1.2 + h3(i, n, 31)) % 1 + 1) % 1;
      spritesN.add(X + (h3(i, n, 32) - 0.5) * 0.8, top * (1 - ph * ph) + 0.02, Z + (h3(i, n, 33) - 0.5) * 0.8, 0.08, 0.6, 0.85, 1, 0.8 * melt * (1 - ph * 0.5), 4, 0, 1.8, 0, -1, 0);
    }
  }
}

// Statuses on a body: wet = drips falling off it and a damp ring at the feet; burning = flames licking up the body,
// embers and a flickering light; the change between them = a burst of steam (put out / dried) or a flare (caught).
function drawStatus(si, S, t, X, Z, baseY, gy, sec) {
  const k = frameIndexOf(R, t);
  const st = statusAt(si, t, k);
  if (st.wet > 0) {
    // drips running off the body on the camera side, and a damp patch spreading under the feet
    const wf = Math.min(1, st.wet * 3);
    for (let n = 0; n < 9; n++) {
      const ph = ((sec * 1.4 + h2(si * 13 + n, 1)) % 1 + 1) % 1;
      const ang = Math.PI * (0.05 + 0.9 * h2(si * 13 + n, 2)), r = 0.3 + 0.08 * h2(si * 13 + n, 3);
      spritesN.add(X + Math.cos(ang) * r, baseY + (MODEL_HEIGHT * 0.85) * (1 - ph * ph), Z + Math.sin(ang) * r, 0.1, 0.45, 0.75, 1, wf * (1 - ph * 0.3), 4, 0, 2.2, 0, -1, 0);
    }
    decalN.add(X, gy + 0.002, Z, 1.25, 1.25, 0.06, 0.16, 0.3, 0.4 * wf, 0);
    decalA.add(X, gy + 0.003, Z, 1.15, 1.15, 0.35, 0.7, 1, 0.45 * wf, 1, 0.08);
  }
  if (st.burn > 0) {
    const f = Math.min(1, st.burn * 3);
    // tongues around the body (outside its silhouette, so the model does not hide them) and over the head
    for (let n = 0; n < 4; n++) {
      const ang = Math.PI * (0.1 + 0.27 * n) + Math.sin(sec * 1.7 + n) * 0.15; // the camera side
      flames.add(X + Math.cos(ang) * 0.36, baseY + 0.1 + (n % 2) * 0.3, Z + Math.sin(ang) * 0.36, 0.55, 1.0, si * 7 + n, 1.5, f);
    }
    flames.add(X, baseY + MODEL_HEIGHT * 0.82, Z, 0.45, 0.7, si * 7 + 9, 1.4, f);
    for (let n = 0; n < 5; n++) {
      const ph = ((sec * 0.9 + h2(si * 17 + n, 4)) % 1 + 1) % 1;
      spritesA.add(X + (h2(si * 17 + n, 5) - 0.5) * 0.5, baseY + 0.6 + ph * 1.4, Z + (h2(si * 17 + n, 6) - 0.5) * 0.5, 0.07, 1, 0.6, 0.15, (1 - ph) * f, 1, 0, 2.2, 0, 1, 0);
    }
    spritesA.add(X, baseY + 0.8, Z, 1.9, 1, 0.45, 0.1, 0.35 * f * (0.8 + 0.2 * Math.sin(sec * 19 + si)), 0);
    skillLight(X, baseY + 1, Z, 1, 0.5, 0.15, 5 * f, 3.5);
  }
  for (let n = S.status.length - 1; n >= 0; n--) {
    const c = S.status[n];
    if (c.tick > t) continue;
    const a = (t - c.tick) / R.TR;
    if (a > 1.2) break;
    if (c.kind === 'dry' && (c.how === 'gust' || c.how === 'brazier')) {
      // dried without harm: the water goes up as vapour, blown away from the gust's middle or warmed by the brazier
      if (a > 1) continue;
      const q = 1 - a, gust = c.how === 'gust';
      let dx = 0, dz = 0;
      if (c.at) { dx = X - wx(c.at[0]); dz = Z - wz(c.at[1]); const l = Math.hypot(dx, dz); if (l > 0.2) { dx /= l; dz /= l; } else { dx = 0; dz = 0; } }
      for (let n = 0; n < 12; n++) {
        const ph = sat(a / 0.9 - n * 0.025), ang = h2(si * 3 + n, c.tick) * Math.PI * 2, r = 0.22 + ph * (gust && !dx && !dz ? 0.9 : 0.2);
        const out = gust ? ph * (0.1 + 1.2 * h2(n, c.tick + 3)) : 0;
        spritesN.add(X + Math.cos(ang) * r + dx * out, baseY + 0.25 + 1.0 * h2(si * 5 + n, c.tick) + ph * (gust ? 0.5 : 1.3), Z + Math.sin(ang) * r + dz * out,
          0.4 + ph * 0.9, 0.96, 0.98, 1, 0.8 * Math.sin(Math.PI * Math.min(1, ph + 0.1)), 2, n + c.tick);
      }
      for (let n = 0; n < 10; n++) { // the last drops fly off
        const ang = h2(si * 7 + n, c.tick) * Math.PI * 2, sp = 0.8 + 1.4 * h2(si * 9 + n, c.tick), vx = Math.cos(ang) * sp + dx * (gust ? 2 : 0), vz = Math.sin(ang) * sp + dz * (gust ? 2 : 0);
        spritesN.add(X + vx * a * 0.6, baseY + 0.4 + 0.8 * h2(n, si) + a * 0.9, Z + vz * a * 0.6, 0.09 * q + 0.02, 0.62, 0.86, 1, q, 4);
      }
      if (a < 0.5) decalA.add(X, gy + 0.004, Z, 1.3 + a * 1.2, 1.3 + a * 1.2, gust ? 0.7 : 1, gust ? 1 : 0.72, gust ? 0.92 : 0.4, 0.8 * (1 - a / 0.5), 1, 0.1);
    } else if (c.kind === 'douse' || c.kind === 'dry') {
      // hiss: a column of steam
      for (let p2 = 0; p2 < 6; p2++) {
        const ph = sat(a / 1.2 - p2 * 0.05);
        spritesN.add(X + (h2(si * 3 + p2, c.tick) - 0.5) * 0.6, baseY + 0.4 + ph * 1.8, Z + (h2(si * 5 + p2, c.tick) - 0.5) * 0.6, 0.5 + ph * 1.2, 0.93, 0.95, 0.98, Math.sin(Math.PI * ph) * 0.6, 2, p2 + c.tick);
      }
    } else if (c.kind === 'ignite' && a < 0.5) {
      const q = 1 - a / 0.5;
      spritesA.add(X, baseY + 0.8, Z, 2.2 * q + 0.3, 1, 0.55, 0.12, q, 0);
      flames.add(X, baseY, Z, 0.9 * q, 1.4 * q, si * 11, 1.2, q);
    } else if (c.kind === 'wet' && c.how !== 'water' && a < 0.6) {
      const q = 1 - a / 0.6;
      for (let p2 = 0; p2 < 10; p2++) {
        const ang = (p2 / 10) * Math.PI * 2, sp = 1.2 + h2(si + p2, c.tick) * 1.2, vy = 1.5 + h2(si * 2 + p2, c.tick) * 2;
        const yy = baseY + 0.8 + vy * a - 4.9 * a * a;
        if (yy > 0) spritesN.add(X + Math.cos(ang) * sp * a, yy, Z + Math.sin(ang) * sp * a, 0.08, 0.6, 0.85, 1, q, 4);
      }
    }
  }
}

// The root (frozen in place) a seat is in at t: the started one that lasts longest, kept 5 ticks past its end
// for the shatter. Roots run from the freeze tick for rootTicks; the ice shows once the frost reaches the cell.
function rootAt(S, t) {
  let best = null;
  for (const r of S.roots) {
    if (r.start > t) break;
    if (t < r.end + 5 && (!best || r.end > best.end)) best = r;
  }
  return best;
}
function rootedAt(S, t) { const r = rootAt(S, t); return !!(r && t < r.end); }
function drawRootIce(si, r, t, X, Z, baseY, gy, sec) {
  const left = r.end - t;
  if (left > 0) {
    const g = easeOutBack(sat((t - r.start) / 2));
    const crack = sat(1 - left / 2);
    addBlock(X, baseY - 0.03, Z, 0.74 * Math.min(1, g), 0.52 * g * (1 - 0.12 * crack), 0.74 * Math.min(1, g), si * 0.7, 1, 1, 1);
    for (let n = 0; n < 6; n++) {
      const a = (n / 6) * Math.PI * 2 + si;
      addShard(X + Math.cos(a) * 0.36, baseY, Z + Math.sin(a) * 0.36, 0.13 * Math.min(1, g), (0.36 + 0.2 * h3(si, n, 3)) * g, Math.atan2(Math.cos(a), -Math.sin(a)), 0.5, h3(si, n, 4) * 6);
    }
    decalN.add(X, gy + 0.004, Z, 1.4 * Math.min(1, g), 1.4 * Math.min(1, g), 1, 1, 1, 0.9, 11, 0, si);
    if (crack > 0) {
      for (let n = 0; n < 2; n++) ribbons.bolt(X - 0.2 + n * 0.35, baseY + 0.5, Z + 0.38, X - 0.1 + n * 0.3, baseY + 0.05, Z + 0.38, 3, 0.1, (si * 17 + n) | 0, 0.03, 0.85, 0.97, 1, crack, true);
    }
    return 1;
  }
  // shatter
  const a = -left / R.TR;
  if (a < 0.6) {
    for (let n = 0; n < 14; n++) {
      const ang = h2(si * 7 + n, 81) * Math.PI * 2, sp = 1.2 + h2(si * 7 + n, 82) * 2, vy = 1.5 + h2(si * 7 + n, 83) * 2.5;
      const yy = baseY + 0.3 + vy * a - 4.9 * a * a;
      if (yy < 0) continue;
      const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
      spritesN.add(X + vx * a, yy, Z + vz * a, 0.12, 0.85, 0.96, 1, 1 - a / 0.6, 4, 0, 1.8, vx, vy - 9.8 * a, vz);
    }
    spritesN.add(X, baseY + 0.3 + a * 0.5, Z, 0.8 + a * 1.5, 0.92, 0.97, 1, 0.45 * (1 - a / 0.6), 2, si);
  }
  return 0;
}

// Where a lobbed ball (fire / water / ice) is at tick t.
function ballPoint(s, t, out) {
  const p = sat((t - s.t0) / Math.max(1e-6, s.t1 - s.t0));
  const ax = wx(s.x0), az = wz(s.y0), bx = wx(s.x), bz = wz(s.y);
  const arcH = 0.45 + Math.hypot(bx - ax, bz - az) * 0.13;
  out.x = lerp(ax, bx, p); out.z = lerp(az, bz, p);
  out.y = lerp(0.62, 0.25, p) + 4 * arcH * p * (1 - p);
  return out;
}

function pendingFreezesAt(t, k) {
  return R.freezeWarnings[k].filter((f) => f.t0 <= t && t < f.due);
}

function tornadoProtected(si, t, k) {
  const first = R.frames[0], frame = R.frames[k];
  if (!first.tornadoPushSafeTicks) return false;
  // A frame reports the pre-tick counter. Throws after it bridge the gap to the next snapshot.
  if (frame.players[si].tps > Math.floor(t - frame.tick) + 1) return true;
  return R.seats[si].throws.some((th) => th.tick >= frame.tick && th.tick <= t && t - th.tick < first.tornadoPushSafeTicks);
}

// Mark the locked cell, with the caster's colour at its centre. Never predict spread or victims.
function drawFreezeWarning(f, t) {
  const x = wx(f.x), z = wz(f.y), u = (t - f.t0) / (f.due - f.t0);
  const c = R.seats[f.seat].rgb;
  decalN.add(x, 0.06, z, 1, 1, 0.04, 0.28, 0.58, 0.85, 5);
  decalA.add(x, 0.07, z, 1.4, 1.4, 0.52, 0.93, 1, 1.25, 2, u, -u * Math.PI);
  decalA.add(x, 0.08, z, 0.55, 0.55, c.r, c.g, c.b, 1, 1, 0.35);
  const y = 1.8 - 1.45 * u;
  spritesA.add(x, y, z, 0.9, 0.65, 0.95, 1, 1, 3, u * Math.PI);
  ribbons.seg(x, 0.12, z, x, y, z, 0.065, 0.45, 0.9, 1, 0.9, true);
  ribbons.seg(wx(f.x0), 0.72, wz(f.y0), x, 0.12, z, 0.045, 0.55, 0.9, 1, 1 - u, true);
}

// Freeze: a cold ray from the caster to the target, a frost burst there (the cells themselves frost over one by
// one from the frames), and a flash on every water ball it turned to ice.
function drawFreezeBurst(e, a, age, k, seed) {
  if (a > 1.8) return null;
  const kb = frameIndexOf(R, e.tick);
  // the freezer's cell (newer replays carry it; older ones use where the caster stands at that tick)
  if (e.x0 !== undefined) { posTmp2.x = e.x0; posTmp2.y = e.y0; } else seatPos(e.seat, e.tick, kb, posTmp2);
  const ox = wx(posTmp2.x), oz = wz(posTmp2.y), oy = 0.72;
  const tx = wx(e.x), tz = wz(e.y);
  const lake = R.frames[kb].terrain[e.y * R.W + e.x] === '~';
  const ty = lake ? LAKE_Y + 0.12 : 0.18;
  const victims = (e.victims || []).length;
  if (!R.freezeDelay && a < 0.32) {
    const q = a < 0.18 ? 1 : 1 - (a - 0.18) / 0.14;
    const grow = easeOut(a / 0.06);
    const ex = lerp(ox, tx, grow), ey = lerp(oy, ty, grow), ez = lerp(oz, tz, grow);
    streams.add(ox, oy, oz, ex, ey, ez, 0.18, 0.5, 1, seed * 0.1, q, 2);
    ribbons.seg(ox, oy, oz, ex, ey, ez, 0.08, 0.85, 0.97, 1, 0.6 * q, true);
    for (let n = 0; n < 10; n++) {
      const ph = ((a * 5 + n / 10) % 1 + 1) % 1 * grow;
      spritesA.add(lerp(ox, tx, ph) + (h2(seed, n) - 0.5) * 0.2, lerp(oy, ty, ph) + (h2(seed, n + 20) - 0.5) * 0.2, lerp(oz, tz, ph), 0.32, 0.85, 0.97, 1, q, 3, h2(seed, n + 40) * 3);
    }
  }
  if (a < 0.6) {
    const r = 0.5 + (victims ? 3.2 : 2.4) * easeOut(a / 0.6);
    decalA.add(tx, ty + 0.01, tz, r, r, 0.75, 0.95, 1, 1 - a / 0.6, 1, 0.09);
  }
  if (a < 0.3) spritesA.add(tx, ty + 0.3, tz, (victims ? 3 : 2.2) * (1 - a / 0.3) + 0.4, 0.55, 0.88, 1, 0.75 * (1 - a / 0.3), 0);
  for (let p = 0; p < 7; p++) {
    const ph = a / 1.8;
    const ang = (p / 7) * Math.PI * 2 + h2(seed, p);
    const rr = 0.3 + ph * 1.1;
    spritesN.add(tx + Math.cos(ang) * rr, ty + 0.15 + ph * 0.5, tz + Math.sin(ang) * rr, 0.6 + ph * 1.1, 0.93, 0.97, 1, Math.sin(ph * Math.PI) * 0.45, 2, h2(seed, p + 9) * 6);
  }
  for (let p = 0; p < 12; p++) {
    const ph = sat(a / 1.4 - h2(seed, p + 60) * 0.3);
    if (ph <= 0 || ph >= 1) continue;
    spritesA.add(tx + (h2(seed, p + 61) - 0.5) * 2.2, ty + 1.4 * (1 - ph), tz + (h2(seed, p + 62) - 0.5) * 2.2, 0.18, 0.9, 0.98, 1, Math.sin(ph * Math.PI), 3, ph * 4 + p);
  }
  (e.balls || []).forEach((id, j) => {
    // where the ball froze: on its arc when the shot is known, else at the cell the event gives (newer replays)
    const s = R.shotById.get(id);
    const bc = Array.isArray(e.ballCells) ? e.ballCells.find((c) => c[0] === id) || e.ballCells[j] : null;
    if (a > 0.7) return;
    if (s) ballPoint(s, e.tick, spTmp);
    else if (bc) { spTmp.x = wx(bc[1]); spTmp.y = 0.9; spTmp.z = wz(bc[2]); }
    else return;
    const q = 1 - a / 0.7;
    spritesA.add(spTmp.x, spTmp.y, spTmp.z, 2.2 * q + 0.3, 0.6, 0.9, 1, q, 0);
    spritesA.add(spTmp.x, spTmp.y, spTmp.z, 1.4 * q + 0.2, 0.9, 0.98, 1, q, 3, a * 3);
    if (a < 0.25) ribbons.seg(tx, ty + 0.3, tz, spTmp.x, spTmp.y, spTmp.z, 0.07, 0.85, 0.97, 1, 1 - a / 0.25, true);
  });
  return { shake: victims ? 0.55 * (1 - a / 0.3) : 0.2 * (1 - a / 0.2) };
}

// Ice shield: shards burst out of the ground where the wall rises.
function drawShieldBurst(e, a, seed) {
  if (a > 0.9) return null;
  for (const [x, y] of e.cells || []) {
    const X = wx(x), Z = wz(y), sd = (seed + x * 31 + y * 17) | 0;
    for (let n = 0; n < 8; n++) {
      const ang = h2(sd, n) * Math.PI * 2, sp = 0.6 + h2(sd, n + 10) * 1.4, vy = 2 + h2(sd, n + 20) * 3;
      const yy = 0.1 + vy * a - 4.9 * a * a;
      if (yy < 0) continue;
      const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
      spritesN.add(X + vx * a, yy, Z + vz * a, 0.11, 0.85, 0.96, 1, 1 - a / 0.9, 4, 0, 1.8, vx, vy - 9.8 * a, vz);
    }
    spritesN.add(X, 0.3 + a * 0.6, Z, 0.8 + a * 1.4, 0.93, 0.97, 1, 0.5 * (1 - a / 0.9), 2, h2(sd, 3) * 6);
  }
  return { shake: 0.3 * (1 - a / 0.3) };
}

// Shatter (elem-0.12): crisp crystalline explosion when a direct/impact hit breaks a frozen player's ice.
function drawShatterBurst(e, a, seed) {
  if (a > 0.95) return null;
  const X = wx(e.x), Z = wz(e.y);
  if (a < 0.35) {
    const q = 1 - a / 0.35;
    spritesA.add(X, 0.65, Z, lerp(0.5, 2.8, easeOut(a / 0.2)), 0.78, 0.96, 1, q * 0.95, 0);
    spritesA.add(X, 0.65, Z, lerp(0.4, 1.8, easeOut(a / 0.18)), 1, 1, 1, q, 3, a * 5 + seed);
  }
  if (a < 0.5) {
    const r = 0.4 + 2.6 * easeOut(a / 0.5);
    decalA.add(X, 0.04, Z, r, r, 0.72, 0.95, 1, 1 - a / 0.5, 1, 0.1);
  }
  for (let n = 0; n < 20; n++) {
    const ang = h2(seed, n) * Math.PI * 2, sp = 1.6 + h2(seed, n + 30) * 3.0, vy = 1.8 + h2(seed, n + 60) * 3.2;
    const yy = 0.45 + vy * a - 4.9 * a * a;
    if (yy < 0 || a > 0.8) continue;
    const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
    const q = 1 - a / 0.8;
    spritesN.add(X + vx * a, yy, Z + vz * a, 0.14, 0.82, 0.96, 1, q, 4, 0, 2.1, vx, vy - 9.8 * a, vz);
    if (n % 3 === 0) spritesA.add(X + vx * a, yy, Z + vz * a, 0.22 * q, 0.88, 0.98, 1, q * 0.8, 3, a * 6 + n);
  }
  for (let n = 0; n < 5; n++) {
    const ph = a / 0.95;
    const ang = (n / 5) * Math.PI * 2 + h2(seed, n + 90);
    spritesN.add(X + Math.cos(ang) * (0.25 + ph * 0.8), 0.35 + ph * 0.6, Z + Math.sin(ang) * (0.25 + ph * 0.8), 0.6 + ph * 0.9, 0.92, 0.97, 1, Math.sin(ph * Math.PI) * 0.45, 2, n + seed);
  }
  return { shake: 0.48 * (1 - a / 0.3), flash: 0.16 * Math.max(0, 1 - a / 0.18) };
}

// Ice wall intercepting a flying fireball / waterball / iceball (elem-0.12): frost flash at the wall cell,
// plus steam and neutralized embers when a fireball melts the wall.
function drawShieldBlockBurst(e, a, seed) {
  if (a > 0.85) return null;
  const X = wx(e.x), Z = wz(e.y), fire = e.skill === 'fireball';
  if (a < 0.32) {
    const q = 1 - a / 0.32;
    spritesA.add(X, 0.75, Z, lerp(0.5, 2.2, easeOut(a / 0.18)), fire ? 0.95 : 0.72, fire ? 0.88 : 0.94, 1, q * 0.9, 0);
    spritesA.add(X, 0.75, Z, lerp(0.3, 1.5, easeOut(a / 0.2)), 0.9, 0.98, 1, q, 3, a * 4 + seed);
  }
  if (a < 0.45) {
    const r = 0.4 + 1.8 * easeOut(a / 0.45);
    decalA.add(X, 0.04, Z, r, r, 0.7, 0.95, 1, 0.85 * (1 - a / 0.45), 1, 0.09);
  }
  for (let n = 0; n < 12; n++) {
    const ang = h2(seed, n) * Math.PI * 2, sp = 1.0 + h2(seed, n + 20) * 2.0, vy = 1.2 + h2(seed, n + 40) * 2.4;
    const yy = 0.65 + vy * a - 4.9 * a * a;
    if (yy < 0 || a > 0.7) continue;
    const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp, q = 1 - a / 0.7;
    if (fire && n % 3 === 0) spritesA.add(X + vx * a, yy, Z + vz * a, 0.11, 1, 0.68, 0.25, q, 1, 0, 2.5, vx, vy - 9.8 * a, vz);
    else spritesN.add(X + vx * a, yy, Z + vz * a, 0.12, 0.84, 0.96, 1, q, 4, 0, 1.8, vx, vy - 9.8 * a, vz);
  }
  if (fire) {
    for (let n = 0; n < 6; n++) {
      const ph = a / 0.85;
      const ang = (n / 6) * Math.PI * 2 + h2(seed, n + 70);
      spritesN.add(X + Math.cos(ang) * (0.2 + ph * 0.6), 0.5 + ph * 1.1, Z + Math.sin(ang) * (0.2 + ph * 0.6), 0.55 + ph * 0.85, 0.94, 0.96, 0.99, Math.sin(ph * Math.PI) * 0.5, 2, n + seed);
    }
  }
  return { shake: 0.25 * (1 - a / 0.25) };
}

// Ice ball landing: it shatters, shards fly, a frost ring; its 3 x 3 cells frost over from the frames.
function drawIceBlast(e, a, seed) {
  if (a > 1.4) return null;
  const X = wx(e.x), Z = wz(e.y);
  if (a < 0.35) {
    const q = 1 - a / 0.35;
    spritesA.add(X, 0.45, Z, 2.6 * easeOut(a / 0.08) * q + 0.3, 0.6, 0.9, 1, q, 0);
    spritesA.add(X, 0.45, Z, 1.8 * q + 0.2, 0.9, 0.98, 1, q, 3, 0.4);
  }
  if (a < 0.6) decalA.add(X, 0.04, Z, 0.6 + 3.2 * easeOut(a / 0.6), 0.6 + 3.2 * easeOut(a / 0.6), 0.75, 0.95, 1, 1 - a / 0.6, 1, 0.09);
  for (let p = 0; p < 26; p++) {
    const ang = h2(seed, p) * Math.PI * 2, sp = 2 + h2(seed, p + 50) * 3.5, vy = 1.5 + h2(seed, p + 90) * 3;
    const yy = 0.35 + vy * a - 4.9 * a * a;
    if (yy < 0 || a > 0.9) continue;
    const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
    spritesN.add(X + vx * a, yy, Z + vz * a, 0.12, 0.85, 0.96, 1, 1 - a / 0.9, 4, 0, 2, vx, vy - 9.8 * a, vz);
  }
  for (let p = 0; p < 6; p++) {
    const ph = a / 1.4;
    const ang = (p / 6) * Math.PI * 2 + h2(seed, p + 3);
    spritesN.add(X + Math.cos(ang) * (0.5 + ph * 0.9), 0.2 + ph * 0.5, Z + Math.sin(ang) * (0.5 + ph * 0.9), 0.7 + ph * 0.9, 0.93, 0.97, 1, Math.sin(ph * Math.PI) * 0.5, 2, h2(seed, p) * 6);
  }
  return { shake: (e.victims || []).length ? 0.7 * (1 - a / 0.35) : 0.3 * (1 - a / 0.3) };
}

// ---- wind (elem-0.4) ------------------------------------------------------------------------------------------

const TORNADO_KIND = { plain: 0, fire: 1, water: 2, storm: 3 };
const KIND_RGB = { plain: [0.85, 0.88, 0.82], fire: [1, 0.45, 0.1], water: [0.35, 0.7, 1], storm: [0.7, 0.6, 1] };
const SHOVE_TICKS = 2; // a tornado shoved by a gust slides this long (at most one decision window, so it ends on a frame)
// Ticks a tornado has left at t, as the meter shows it: what the frames say, with a gust's cut or a steer's refill
// (both on a decision tick, the start of the interval) gliding in; a blown one runs out at once.
function tornadoLeft(info, a, b, t, k) {
  const g = easeOut((t - R.ticks[k]) / 1.6);
  if (a && b) return Math.max(0, lerp(a.end, b.end, g) - t);
  if (b) return Math.max(0, b.end - t);
  const last = a || (R.frames[Math.max(0, frameIndexOf(R, info.end - 0.5))].tornadoes || []).find((x) => x.id === info.id);
  const left = last ? Math.max(0, last.end - Math.min(t, info.end)) : 0;
  return info.why === 'blown' ? left * (1 - easeOut((t - info.end) / 1.6)) : left;
}
// Tornadoes: a swirling funnel per tornado, moving smoothly from one frame's cell to the next (shoved by a gust it
// shoots off and slows down); it grows in at its spawn, changes look when it takes up fire or water, and at its end
// spreads out and fades, is torn apart (blown), goes down the hole (pit) or burns up (magma). `hud.twisters` gets
// what the wind meters over them need.
function drawTornadoes(t, k, nk, u, sec) {
  const meters = hud.twisters || (hud.twisters = []);
  meters.length = 0;
  if (!R.tornadoes.size) return;
  const A = R.frames[k].tornadoes || [], B = R.frames[nk].tornadoes || [];
  for (const info of R.tornadoes.values()) {
    if (t < info.spawn || t > info.end + 8) continue;
    const a = A.find((x) => x.id === info.id), b = B.find((x) => x.id === info.id);
    let x, y, wFrom = 'plain', wTo = 'plain', mix = 1;
    if (a && b) { x = lerp(a.x, b.x, u); y = lerp(a.y, b.y, u); wFrom = a.k; wTo = b.k; mix = smooth(u * 1.5); }
    else if (b) { x = b.x; y = b.y; wFrom = wTo = b.k; }
    else if (a) { const q = info.why ? sat((t - R.ticks[k]) / Math.max(1, info.end - R.ticks[k])) : 0; x = lerp(a.x, info.x, q); y = lerp(a.y, info.y, q); wFrom = wTo = a.k; }
    else { x = info.why ? info.x : info.lastX; y = info.why ? info.y : info.lastY; const last = R.frames[frameIndexOf(R, Math.min(info.end, R.endTick) - 0.5)].tornadoes || []; const l = last.find((q) => q.id === info.id); wFrom = wTo = l ? l.k : 'plain'; }
    let shove = null;
    for (const s of info.shoves) if (s.tick <= t && t < s.tick + SHOVE_TICKS) shove = s;
    if (shove) {
      // slide from where it was; a step it takes in the same interval is added at the end of the slide
      const q = easeOut((t - shove.tick) / SHOVE_TICKS);
      x = lerp(shove.from[0], b ? b.x : shove.to[0], q); y = lerp(shove.from[1], b ? b.y : shove.to[1], q);
    }
    const X = wx(x), Z = wz(y);
    const grow = easeOutBack(sat((t - info.spawn) / 4));
    const why = t >= info.end ? info.why : null;
    // how it goes: sunk into a pit, burnt up in magma, torn apart by a gust, or just spreading out
    const gone = why === 'pit' ? sat((t - info.end - 1.5) / 5.5) : why === 'magma' ? sat((t - info.end - 1.5) / 6) : why === 'blown' ? sat((t - info.end) / 5) : sat((t - info.end) / 8);
    const sink = why === 'pit' ? gone * gone * 2.5 : 0;
    const fade = why === 'pit' ? 1 - smooth((gone - 0.6) / 0.4) : 1 - gone;
    const sc = grow * (why === 'pit' ? 1 - 0.55 * gone : why === 'magma' ? 1 - 0.25 * gone : why === 'blown' ? 1 + gone * 1.1 : 1 + gone * 0.6);
    const tall = why === 'blown' ? 1 - 0.55 * gone : why === 'magma' ? 1 - 0.4 * gone : 1;
    if (why === 'magma') { wFrom = wTo; wTo = 'fire'; mix = smooth(gone * 2.5); }
    const left = tornadoLeft(info, a, b, t, k), tagA = 1 - sat((t - info.end - (why === 'blown' ? 2 : 0)) / 3);
    if (tagA > 0.01) meters.push({ info, X, Z, left, a: tagA });
    const lake = R.frames[k].terrain[clamp(Math.round(y), 0, R.H - 1) * R.W + clamp(Math.round(x), 0, R.W - 1)] === '~';
    const by = (lake ? LAKE_Y : 0) - sink;
    const lift = why === 'pit' || why === 'magma' ? 0 : gone * 0.5;
    const seed = info.id * 3.7;
    for (const [kind, wgt] of wFrom === wTo ? [[wTo, 1]] : [[wFrom, 1 - mix], [wTo, mix]]) {
      if (wgt <= 0.01) continue;
      const kn = TORNADO_KIND[kind] ?? 0;
      const al = wgt * fade;
      const wide = R.tornadoRadius > 0 ? 1.3 : 1; // elem-0.5 tornadoes act on a 3 x 3
      funnels.add(X, by + lift, Z, 0.95 * sc * wide, 2.15 * grow * tall, 0.24 * sc * wide, 0.26, kn, al, seed, 2.4);
      funnels.add(X, by + lift, Z, 0.5 * sc * wide, 1.85 * grow * tall, 0.12 * sc * wide, 0.2, kn, 0.9 * al, seed + 1.3, 3.8);
      drawTornadoDebris(info.id, kind, X, by, Z, sc, al, sec);
    }
    // the ground it is tearing at
    const gy = by + sink, foot = why === 'pit' || why === 'magma' || why === 'blown' ? 1 - sat((t - info.end) / 3) : fade; // a tornado cut short lets go of the ground first
    decalN.add(X, gy + 0.02, Z, 1.5 * sc, 1.5 * sc, 0.08, 0.07, 0.06, 0.3 * foot, 0);
    const kc = KIND_RGB[wTo] || KIND_RGB.plain;
    decalA.add(X, gy + 0.03, Z, 1.2 * sc, 1.2 * sc, kc[0], kc[1], kc[2], 0.4 * foot, 1, 0.1);
    if (R.tornadoRadius > 0) {
      // the 3 x 3 it acts on: a whirling ring of dust at its edge and a faint disc
      const ar = (2 * R.tornadoRadius + 1) * sc;
      decalA.add(X, gy + 0.025, Z, ar + 0.2, ar + 0.2, kc[0], kc[1], kc[2], 0.3 * foot, 1, 0.06);
      decalN.add(X, gy + 0.015, Z, ar + 0.4, ar + 0.4, 0.1, 0.09, 0.08, 0.16 * foot, 0);
      for (let n = 0; n < 10; n++) {
        const ang = sec * 3.4 + (n / 10) * Math.PI * 2;
        spritesN.add(X + Math.cos(ang) * ar * 0.5, gy + 0.15, Z + Math.sin(ang) * ar * 0.5, 0.45 * sc, kc[0] * 0.8, kc[1] * 0.8, kc[2] * 0.8, 0.3 * foot, 2, ang);
      }
      // heading: where it is going (spinning in place has none)
      const hd = b ? b.hd : a ? a.hd : -1;
      if (hd >= 0 && fade > 0.5) {
        const d = DIR4[hd], S = R.seats[info.o], c = S ? S.rgb : tmpC.setRGB(1, 1, 1);
        decalA.add(X + d[0] * (ar * 0.5 + 0.45), by + 0.04, Z + d[1] * (ar * 0.5 + 0.45), 0.62, 0.62, c.r, c.g, c.b, 0.95, 7, 0, 0, Math.atan2(d[0], -d[1]));
      }
    }
    if (wTo === 'fire') skillLight(X, 1.0, Z, 1, 0.5, 0.15, 10 * fade, 5);
    if (wTo === 'storm') {
      const step = Math.floor(sec * 18);
      for (let n = 0; n < 4; n++) {
        if (h3(info.id, step, n) < 0.35) continue;
        const a1 = h3(info.id, step, n + 5) * Math.PI * 2, y1 = 0.3 + h3(info.id, step, n + 9) * 1.6;
        ribbons.bolt(X + Math.cos(a1) * 0.25, by + y1, Z + Math.sin(a1) * 0.25, X + Math.cos(a1) * 1.1, by + y1 - 0.3, Z + Math.sin(a1) * 1.1, 4, 0.18, (info.id * 997 + step * 7 + n) | 0, 0.05, 0.85, 0.8, 1, fade, true);
      }
      skillLight(X, 1.4, Z, 0.75, 0.65, 1, 14 * fade * (0.6 + 0.4 * h2(info.id, step)), 6);
    }
    // it just took up fire or water: a burst in the new colour
    if (a && b && a.k !== b.k) {
      const age = t - R.ticks[k];
      if (age < 4) {
        const q = 1 - age / 4;
        spritesA.add(X, 1.0, Z, 3.2 * q + 0.5, kc[0], kc[1], kc[2], 0.8 * q, 0);
        decalA.add(X, by + 0.04, Z, 0.6 + 2.6 * easeOut(age / 4), 0.6 + 2.6 * easeOut(age / 4), kc[0], kc[1], kc[2], q, 1, 0.1);
      }
    }
    // steered this window: an arrow from the owner to the funnel, pointing where it goes
    if (b && R.frames[nk].players[info.o] && R.frames[nk].players[info.o].act === 'steer' && fade > 0.5) {
      const S = R.seats[info.o];
      seatPos(info.o, t, k, posTmp2);
      const ox = wx(posTmp2.x), oz = wz(posTmp2.y);
      const len = Math.hypot(X - ox, Z - oz);
      const q = 1 - sat((t - R.ticks[k]) / 2.2);
      if (len > 0.3) decalA.add((ox + X) / 2, 0.035, (oz + Z) / 2, 0.12, len, S.rgb.r, S.rgb.g, S.rgb.b, 0.55 * q, 0, 0, 0, Math.atan2(-(X - ox), Z - oz));
      const d = DIR4[b.d] || DIR4[0];
      decalA.add(X + d[0] * 0.8, 0.04, Z + d[1] * 0.8, 0.5, 0.5, S.rgb.r, S.rgb.g, S.rgb.b, 0.95 * q, 7, 0, 0, Math.atan2(d[0], -d[1]));
    }
  }
}

// A tornado cut short: torn to shreds that fly off with the gust (blown), swallowed by a pit that coughs up its dust
// (pit), or burnt up in a burst of embers and smoke (magma).
function drawTornadoCut(e, age, X, Z, seed) {
  const info = R.tornadoes.get(e.id), shove = info && info.shoves.find((s) => s.tick === e.tick);
  if (e.why === 'blown') {
    const a = (age - 0.4) / R.TR;
    if (a < 0 || a > 1) return null;
    let dx = 0, dz = 0;
    if (shove) { dx = shove.from[0] - shove.e.x0; dz = shove.from[1] - shove.e.y0; const l = Math.hypot(dx, dz) || 1; dx /= l; dz /= l; }
    const q = 1 - a;
    for (let n = 0; n < 26; n++) {
      const ang = h2(seed, n) * Math.PI * 2, sp = 1.4 + 2.6 * h2(seed, n + 30), yy = 0.3 + 1.8 * h2(seed, n + 60) + a * 0.5;
      const vx = Math.cos(ang) * sp * 0.6 + dx * sp * 1.3, vz = Math.sin(ang) * sp * 0.6 + dz * sp * 1.3, d = easeOut(a);
      if (n % 2) spritesA.add(X + vx * d * 0.7, yy, Z + vz * d * 0.7, 0.2, 0.85, 1, 0.94, 0.95 * q, 1, 0, 7, vx, 0.2, vz);
      else spritesN.add(X + vx * d * 0.55, yy * 0.8, Z + vz * d * 0.55, 0.55 + a * 1.3, 0.88, 0.9, 0.86, 0.5 * q, 2, n + seed);
    }
    if (a < 0.5) decalA.add(X, 0.05, Z, 0.8 + 3.6 * easeOut(a / 0.5), 0.8 + 3.6 * easeOut(a / 0.5), 0.7, 1, 0.9, 1 - a / 0.5, 1, 0.08);
    return { shake: 0.5 * (1 - a / 0.4) };
  }
  const a = (age - 2) / R.TR; // it has slid there by now
  if (a < 0 || a > 1.8) return null;
  if (e.why === 'pit') {
    // dust dragged round and down the mouth, then one puff back up
    if (a < 0.75) {
      for (let n = 0; n < 16; n++) {
        const ph = ((a * 2.4 + n / 16) % 1 + 1) % 1, ang = n * 2.4 - a * 14 - ph * 3, r = 1.25 * (1 - ph) + 0.12;
        spritesN.add(X + Math.cos(ang) * r, 0.25 * (1 - ph) - 0.4 * ph * ph, Z + Math.sin(ang) * r, 0.34 * (1 - 0.5 * ph), 0.8, 0.76, 0.66, 0.6 * Math.sin(Math.PI * ph) * (1 - sat((a - 0.5) / 0.25)), 2, ang);
      }
    }
    const b = (a - 0.5) / 0.65;
    if (b > 0 && b < 1) for (let n = 0; n < 8; n++) {
      const ang = (n / 8) * Math.PI * 2 + h2(seed, n), r = 0.25 + easeOut(b) * (0.35 + 0.4 * h2(seed, n + 9));
      spritesN.add(X + Math.cos(ang) * r, -0.15 + easeOut(b) * (0.5 + 0.7 * h2(seed, n + 20)), Z + Math.sin(ang) * r * 0.8, 0.35 + b * 0.6, 0.78, 0.72, 0.62, 0.42 * Math.sin(Math.PI * Math.min(1, b + 0.1)), 2, n + seed);
    }
    return { shake: 0.4 * (1 - Math.abs(a - 0.6) / 0.2) };
  }
  const q = 1 - a / 1.8;
  if (a < 0.6) {
    spritesA.add(X, 0.6, Z, 3 * (1 - a / 0.6) + 0.4, 1, 0.5, 0.12, 0.9 * (1 - a / 0.6), 0);
    decalA.add(X, 0.03, Z, 0.8 + 2.8 * easeOut(a / 0.6), 0.8 + 2.8 * easeOut(a / 0.6), 1, 0.5, 0.12, 1 - a / 0.6, 1, 0.1);
  }
  for (let n = 0; n < 22; n++) {
    const ang = h2(seed, n) * Math.PI * 2 + a * 5, r = 0.2 + a * (0.5 + h2(seed, n + 30)), yy = 0.1 + a * (1.2 + 1.8 * h2(seed, n + 60));
    spritesA.add(X + Math.cos(ang) * r, yy, Z + Math.sin(ang) * r, 0.1, 1, 0.6, 0.18, q, 1, 0, 3, -Math.sin(ang), 1, Math.cos(ang));
  }
  for (let n = 0; n < 6; n++) spritesN.add(X + (h2(seed, n + 80) - 0.5) * 0.8, 0.5 + a * (0.9 + h2(seed, n + 85)), Z + (h2(seed, n + 90) - 0.5) * 0.6, 0.6 + a, 0.2, 0.16, 0.14, 0.5 * Math.sin(Math.PI * sat(a / 1.8)), 2, n + seed);
  return { shake: 0.5 * (1 - a / 0.4) };
}

function drawTornadoDebris(id, kind, X, by, Z, sc, al, sec) {
  for (let n = 0; n < 16; n++) {
    const hs = id * 41 + n;
    const ph = ((sec * (0.4 + h2(hs, 1) * 0.3) + h2(hs, 2)) % 1 + 1) % 1;
    const yy = ph * 1.8 * sc;
    const r = (0.2 + 0.68 * Math.pow(ph, 1.35)) * sc * 1.05;
    const ang = sec * (5 - 2 * ph) + h2(hs, 3) * Math.PI * 2;
    const px = X + Math.cos(ang) * r, pz = Z + Math.sin(ang) * r;
    const vx = -Math.sin(ang), vz = Math.cos(ang);
    const a2 = al * Math.sin(ph * Math.PI);
    if (kind === 'fire') spritesA.add(px, by + yy, pz, 0.1, 1, 0.6, 0.15, a2, 1, 0, 3, vx, 0.3, vz);
    else if (kind === 'storm') spritesA.add(px, by + yy, pz, 0.12, 0.85, 0.8, 1, a2, 3, ang);
    else if (kind === 'water') spritesN.add(px, by + yy, pz, 0.1, 0.6, 0.85, 1, a2, 4, 0, 2, vx, 0.3, vz);
    else spritesN.add(px, by + yy, pz, 0.08 + 0.05 * h2(hs, 4), 0.42, 0.36, 0.26, a2, 4, 0, 1.6, vx, 0.3, vz);
    if (n % 4 === 0) spritesA.add(px, by + yy, pz, 0.12, 0.95, 0.97, 1, 0.5 * a2, 1, 0, 6, vx, 0, vz);
  }
  // body puffs riding the funnel wall: dust, spray or smoke, so it reads as a volume from above
  for (let n = 0; n < 9; n++) {
    const hs = id * 29 + n;
    const ph = ((sec * 0.5 + n / 9 + h2(hs, 1) * 0.1) % 1 + 1) % 1;
    const yy = (0.15 + ph * 1.7) * sc;
    const r = (0.22 + 0.7 * Math.pow(ph, 1.35)) * sc;
    const ang = sec * (4.2 - 1.5 * ph) + n * 2.4;
    const cr = kind === 'fire' ? [0.3, 0.22, 0.18] : kind === 'water' ? [0.86, 0.94, 1] : kind === 'storm' ? [0.32, 0.28, 0.45] : [0.78, 0.76, 0.7];
    spritesN.add(X + Math.cos(ang) * r, by + yy, Z + Math.sin(ang) * r, (0.45 + 0.5 * ph) * sc, cr[0], cr[1], cr[2], (kind === 'fire' ? 0.25 : 0.4) * al * Math.sin(ph * Math.PI), 2, ang + n);
  }
  for (let n = 0; n < 3; n++) {
    const ph = ((sec * 0.9 + n / 3 + id * 0.17) % 1 + 1) % 1;
    const ang = sec * 3 + n * 2.1;
    const cr = kind === 'fire' ? [0.25, 0.18, 0.15] : kind === 'water' ? [0.85, 0.93, 1] : [0.72, 0.68, 0.6];
    spritesN.add(X + Math.cos(ang) * 0.35 * sc, by + 0.12 + ph * 0.25, Z + Math.sin(ang) * 0.35 * sc, (0.5 + ph * 0.6) * sc, cr[0], cr[1], cr[2], 0.4 * al * Math.sin(ph * Math.PI), 2, ang);
  }
  if (kind === 'fire') {
    for (let n = 0; n < 3; n++) {
      const ang = sec * 4 + n * 2.09;
      flames.add(X + Math.cos(ang) * 0.3 * sc, by, Z + Math.sin(ang) * 0.3 * sc, 0.5 * sc, 0.9 * sc, id * 5 + n, 1.6, al);
    }
  }
}

// Gust: a pressure front sweeping down the three lanes, streaks and dust where it passed, shots it blew away
// puffing out, and a slam where someone it shoved hit a wall or another player.
function drawGustBurst(e, a, age, k, seed) {
  if (a > 1.4) return null;
  const d = DIR4[e._dir] || DIR4[2], dx = d[0], dz = d[1], sx = -dz, sz = dx;
  const P = e.power || 1;
  const ox = wx(e.x0), oz = wz(e.y0);
  const sweep = 0.26;
  const front = sat(a / sweep) * (P + 0.5);
  let shake = 0;
  if (a < sweep + 0.12) {
    const q = 1 - sat((a - sweep) / 0.12);
    const fx = ox + dx * (front + 0.2), fz = oz + dz * (front + 0.2);
    let px = 0, pz = 0, py = 0;
    for (let j = 0; j <= 6; j++) {
      const s2 = (j / 6 - 0.5) * 3.3, bulge = (1 - Math.abs(j / 6 - 0.5) * 2) * 0.35;
      const nx = fx + sx * s2 + dx * bulge, nz = fz + sz * s2 + dz * bulge, ny = 0.55;
      if (j) {
        ribbons.seg(px, py, pz, nx, ny, nz, 0.36, 0.8, 1, 0.92, 0.85 * q, true);
        ribbons.seg(px, py + 0.4, pz, nx, ny + 0.4, nz, 0.22, 0.8, 1, 0.92, 0.55 * q, true);
        ribbons.seg(px, py - 0.3, pz, nx, ny - 0.3, nz, 0.2, 0.8, 1, 0.92, 0.5 * q, true);
      }
      spritesN.add(nx - dx * 0.2, 0.5, nz - dz * 0.2, 0.8, 0.94, 0.99, 0.97, 0.3 * q, 2, j + seed);
      px = nx; py = ny; pz = nz;
    }
  }
  if (a < 0.3) {
    const q = 1 - a / 0.3;
    spritesN.add(ox + dx * 0.5, 0.6, oz + dz * 0.5, 0.7 + a * 3, 0.92, 0.98, 0.96, 0.55 * q, 2, seed % 7);
    spritesA.add(ox + dx * 0.5, 0.6, oz + dz * 0.5, 1.2 * q + 0.3, 0.6, 1, 0.85, 0.5 * q, 0);
  }
  for (const [cx, cy] of e.cells || []) {
    const kk = Math.abs((cx - e.x0) * dx + (cy - e.y0) * dz);
    const la = a - sweep * kk / (P + 0.5);
    if (la < 0 || la > 0.55) continue;
    const q = 1 - la / 0.55;
    const X = wx(cx), Z = wz(cy), hs = (cx * 31 + cy * 17) | 0;
    decalA.add(X, 0.03, Z, 1.0, 1.0, 0.75, 0.95, 0.88, 0.22 * q, 0);
    for (let n = 0; n < 3; n++) {
      spritesA.add(X + sx * (h2(hs, n) - 0.5) * 0.8 + dx * la * 3, 0.2 + h2(hs, n + 5) * 1.0, Z + sz * (h2(hs, n) - 0.5) * 0.8 + dz * la * 3, 0.17, 0.85, 1, 0.92, 0.85 * q, 1, 0, 8, dx, 0, dz);
    }
    spritesN.add(X + dx * la * 1.5, 0.15 + la * 0.6, Z + dz * la * 1.5, 0.45 + la * 1.2, 0.78, 0.75, 0.68, 0.3 * q, 2, h2(hs, 9) * 6);
  }
  // shots blown away
  for (const id of e.blown || []) {
    if (a > 0.8) break;
    const s = R.shotById.get(id), sp = R.spears.find((q) => q.id === id);
    if (sp) spearPoint(sp, sp.stop, spTmp); else if (s) ballPoint(s, e.tick, spTmp); else continue;
    const q = 1 - a / 0.8, el = sp ? 'bolt' : s.el, rgb = EL_RGB[el] || [1, 1, 1];
    spritesN.add(spTmp.x + dx * a, spTmp.y + a * 0.5, spTmp.z + dz * a, 0.5 + a * 2, 0.9, 0.93, 0.92, 0.6 * q, 2, id);
    for (let n = 0; n < 8; n++) {
      const ang = h2(id, n) * Math.PI * 2, v = 1 + h2(id, n + 9) * 1.5;
      spritesA.add(spTmp.x + (Math.cos(ang) * v + dx * 2.5) * a, spTmp.y + Math.sin(ang) * v * a * 0.5, spTmp.z + (Math.sin(ang) * v + dz * 2.5) * a, 0.1, rgb[0], rgb[1], rgb[2], q, 1, 0, 3, dx, 0, dz);
    }
  }
  // slams: a shoved player stopped short by a wall or another player
  for (const [v, fx, fy, tx, ty, impact] of e.pushed || []) {
    if (!impact) continue;
    const moved = Math.max(Math.abs(tx - fx), Math.abs(ty - fy));
    const ia = (age - moved) / R.TR;
    if (ia < 0 || ia > 0.7) continue;
    const q = 1 - ia / 0.7;
    const X = wx(tx) + dx * 0.45, Z = wz(ty) + dz * 0.45;
    spritesA.add(X, 0.7, Z, 2.2 * q + 0.3, 1, 1, 0.95, q, 3, 0.7);
    spritesA.add(X, 0.7, Z, 1.6 * q, 1, 0.85, 0.6, 0.6 * q, 0);
    decalA.add(X, 0.04, Z, 0.5 + 2 * easeOut(ia / 0.7), 0.5 + 2 * easeOut(ia / 0.7), 1, 0.95, 0.85, q, 1, 0.1);
    for (let n = 0; n < 10; n++) {
      const ang = h2(v * 13 + n, 3) * Math.PI * 2, sp = 1 + h2(v * 13 + n, 4) * 2.5, vy = 1 + h2(v * 13 + n, 5) * 2.5;
      const yy = 0.5 + vy * ia - 4.9 * ia * ia;
      if (yy < 0) continue;
      spritesN.add(X + Math.cos(ang) * sp * ia - dx * sp * ia, yy, Z + Math.sin(ang) * sp * ia - dz * sp * ia, 0.09, 0.5, 0.45, 0.4, q, 4);
    }
    shake = Math.max(shake, 0.8 * (1 - ia / 0.35));
  }
  return { shake: Math.max(shake, (e.pushed || []).length ? 0.45 * (1 - a / 0.3) : 0.2 * (1 - a / 0.25)) };
}

// ---- step 4 (elem-0.5): radial gust, rain, chain lightning, towers ----------------------------------------------

// Shots blown away (by a gust or the lingering air of one): a puff where they were and sparks in their colour.
function drawBlownShots(ids, tick, a, dx, dz) {
  for (const id of ids || []) {
    if (a > 0.8) break;
    const s = R.shotById.get(id), sp = R.spears.find((q) => q.id === id);
    if (sp) spearPoint(sp, sp.stop, spTmp); else if (s) ballPoint(s, tick, spTmp); else continue;
    const q = 1 - a / 0.8, el = sp ? 'bolt' : s.el, rgb = EL_RGB[el] || [1, 1, 1];
    spritesN.add(spTmp.x + dx * a, spTmp.y + a * 0.5, spTmp.z + dz * a, 0.5 + a * 2, 0.9, 0.93, 0.92, 0.6 * q, 2, id);
    for (let n = 0; n < 8; n++) {
      const ang = h2(id, n) * Math.PI * 2, v = 1 + h2(id, n + 9) * 1.5;
      spritesA.add(spTmp.x + (Math.cos(ang) * v + dx * 2.5) * a, spTmp.y + Math.sin(ang) * v * a * 0.5, spTmp.z + (Math.sin(ang) * v + dz * 2.5) * a, 0.1, rgb[0], rgb[1], rgb[2], q, 1, 0, 3, dx, 0, dz);
    }
  }
}

// Gust (elem-0.5): a ring shockwave out to its radius, then a swirling dome of air that stays for the rest of
// the decision window; fire it fanned outward flares on the `lit` cells; slams where a shove was stopped short.
function drawGustRadial(e, a, age, k, seed) {
  if (a > 1.4) return null;
  const ox = wx(e.x0), oz = wz(e.y0);
  const R1 = (e.radius ?? 1) + 0.5;
  let shake = 0;
  if (a < 0.4) {
    const q = 1 - a / 0.4, rr = 0.4 + R1 * easeOut(a / 0.24);
    decalA.add(ox, 0.04, oz, 2 * rr, 2 * rr, 0.8, 1, 0.92, q, 1, 0.07);
    let px = 0, pz = 0;
    for (let j = 0; j <= 32; j++) {
      const ang = (j / 32) * Math.PI * 2, nx = ox + Math.cos(ang) * rr, nz = oz + Math.sin(ang) * rr;
      if (j) {
        ribbons.seg(px, 0.4, pz, nx, 0.4, nz, 0.34, 0.8, 1, 0.92, 0.75 * q, true);
        ribbons.seg(px, 0.95, pz, nx, 0.95, nz, 0.18, 0.8, 1, 0.92, 0.4 * q, true);
      }
      px = nx; pz = nz;
      if (j % 4 === 0) spritesN.add(nx, 0.2 + a * 0.6, nz, 0.6 + a * 1.4, 0.82, 0.8, 0.74, 0.35 * q, 2, j + seed);
    }
    spritesA.add(ox, 0.7, oz, 1.6 * q + 0.3, 0.6, 1, 0.85, 0.5 * q, 0);
  }
  // the air dome: up for the rest of the window (2 ticks), then gone
  const domeA = (age < 2 ? 1 : 1 - sat((age - 2) / 3)) * sat(a / 0.08);
  if (domeA > 0.01) funnels.add(ox, 0, oz, R1 * 0.3, R1 * 0.95, R1, 0.04, 4, 0.75 * domeA, seed * 0.13, 3.2);
  // fire fanned outward
  for (const [cx, cy] of e.lit || []) {
    if (a > 0.9) break;
    const X = wx(cx), Z = wz(cy), dl = Math.hypot(X - ox, Z - oz) || 1, dx = (X - ox) / dl, dz = (Z - oz) / dl;
    const q = 1 - a / 0.9;
    for (let n = 0; n < 5; n++) {
      const ph = sat(a / 0.5 - n * 0.08);
      spritesA.add(X - dx * (1 - ph) * 0.8, 0.3 + n * 0.08, Z - dz * (1 - ph) * 0.8, 0.3, 1, 0.55, 0.12, q, 2, n + cx);
    }
    spritesA.add(X, 0.4, Z, 1.2 * q, 1, 0.6, 0.15, 0.6 * q, 0);
  }
  drawBlownShots(e.blown, e.tick, a, 0, 0);
  for (const [v, fx, fy, tx, ty, impact] of e.pushed || []) {
    if (!impact) continue;
    const moved = Math.max(Math.abs(tx - fx), Math.abs(ty - fy));
    const ia = (age - moved) / R.TR;
    if (ia < 0 || ia > 0.7) continue;
    let dvx = Math.sign(fx - e.x0), dvz = Math.sign(fy - e.y0);
    const dl = Math.hypot(dvx, dvz) || 1; dvx /= dl; dvz /= dl;
    const q = 1 - ia / 0.7;
    const X = wx(tx) + dvx * 0.45, Z = wz(ty) + dvz * 0.45;
    spritesA.add(X, 0.7, Z, 2.2 * q + 0.3, 1, 1, 0.95, q, 3, 0.7);
    spritesA.add(X, 0.7, Z, 1.6 * q, 1, 0.85, 0.6, 0.6 * q, 0);
    decalA.add(X, 0.04, Z, 0.5 + 2 * easeOut(ia / 0.7), 0.5 + 2 * easeOut(ia / 0.7), 1, 0.95, 0.85, q, 1, 0.1);
    shake = Math.max(shake, 0.8 * (1 - ia / 0.35));
  }
  return { shake: Math.max(shake, (e.pushed || []).length ? 0.45 * (1 - a / 0.3) : 0.25 * (1 - a / 0.25)) };
}

// Rain clouds: a dark cloud over the recorded square with rain falling into it, splashes and wet ground; it gathers at
// its spawn and thins out after it ends.
function drawRains(t, k, nk, sec) {
  if (!R.rains.size) return;
  for (const info of R.rains.values()) {
    if (t < info.spawn || t > info.end + 10) continue;
    const fade = sat((t - info.spawn) / 5) * (1 - sat((t - info.end) / 10));
    if (fade <= 0.01) continue;
    const X = wx(info.x), Z = wz(info.y), rr = R.rainRadius + 0.5;
    const raining = t < info.start ? 0 : t < info.end ? 1 : 1 - sat((t - info.end) / 4);
    if (t < info.start) {  // gathering: the square it will rain on, filling up until the first drop
      const u = sat((t - info.spawn) / Math.max(1, info.start - info.spawn)), w = 2 * rr, e = 0.2;
      for (const [dx, dz, sx, sz] of [[0, -rr, w, e], [0, rr, w, e], [-rr, 0, e, w], [rr, 0, e, w]]) decalA.add(X + dx, 0.03, Z + dz, sx, sz, 0.3, 0.75, 1, 1.1 + 0.9 * u, 0);
      decalA.add(X, 0.028, Z, w * u, w * u, 0.2, 0.5, 1, 0.45, 0);
    }
    decalN.add(X, 0.016, Z, 2 * rr + 0.6, 2 * rr + 0.6, 0.02, 0.04, 0.08, 0.32 * fade, 0);
    decalN.add(X, 0.02, Z, 2 * rr, 2 * rr, 0.1, 0.22, 0.35, 0.22 * fade * raining, 5);
    for (let n = 0; n < 9; n++) {
      const ang = (n / 9) * Math.PI * 2 + sec * 0.15, r = n === 0 ? 0 : rr * (0.55 + 0.3 * h2(info.id * 7 + n, 1));
      const yy = 2.9 + Math.sin(sec * 0.8 + n) * 0.08 + (n === 0 ? 0.15 : 0);
      spritesN.add(X + Math.cos(ang) * r, yy, Z + Math.sin(ang) * r, (1.3 + 0.5 * h2(info.id * 7 + n, 2)) * (0.6 + 0.4 * fade), 0.3, 0.34, 0.42, 0.8 * fade, 2, n + info.id);
      spritesN.add(X + Math.cos(ang) * r * 0.8, yy + 0.3, Z + Math.sin(ang) * r * 0.8, 1.0, 0.55, 0.6, 0.68, 0.5 * fade, 2, n * 3 + info.id);
    }
    for (let n = 0; n < 46; n++) {
      const hs = info.id * 131 + n;
      const ph = ((sec * (1.7 + 0.4 * h2(hs, 1)) + h2(hs, 2)) % 1 + 1) % 1;
      const px = X + (h2(hs, 3 + Math.floor(sec * 1.7 + h2(hs, 2))) - 0.5) * 2 * rr, pz = Z + (h2(hs, 5 + Math.floor(sec * 1.7 + h2(hs, 2))) - 0.5) * 2 * rr;
      spritesN.add(px, 2.7 * (1 - ph), pz, 0.05, 0.65, 0.82, 1, 0.75 * fade * raining, 4, 0, 7, 0, -1, 0);
      if (ph > 0.85 && n % 3 === 0) decalA.add(px, 0.035, pz, 0.3, 0.3, 0.6, 0.85, 1, (1 - ph) * 4 * fade * raining, 1, 0.12);
    }
  }
}

// Wooden towers: upright with damage showing (charred, leaning, losing braces / rails / roof as hp drops);
// a collapse tips the tower over one edge so it lands exactly on the collapse tick, then it is gone under dust.
const FALL_LEAD = 6;
function drawTowers(t, k, nk, u, sec) {
  if (!board.towers || !board.towers.length) return;
  const A = R.frames[k].towers, B = R.frames[nk].towers;
  for (const tw of board.towers) {
    const col = R.collapses.get(tw.i);
    if (col && t >= col.tick + 4) { tw.pivot.visible = false; continue; }
    let hpA = R.towerHp, hpB = R.towerHp;
    if (Array.isArray(A)) { const e = A.find((q) => q[0] === tw.x && q[1] === tw.y); hpA = e ? e[2] : 0; }
    if (Array.isArray(B)) { const e = B.find((q) => q[0] === tw.x && q[1] === tw.y); hpB = e ? e[2] : 0; }
    if (R.frames[k].terrain[tw.i] !== 'T' && !(col && t < col.tick + 4)) { tw.pivot.visible = false; continue; }
    tw.pivot.visible = true;
    const hp = Math.max(0, lerp(hpA, hpB, u));
    const frac = sat(hp / R.towerHp);
    tw.hp = hp;
    // char and lose parts as it takes damage
    const ch = lerp(0.35, 1, frac);
    tw.mats[0].color.setRGB(ch, ch * 0.95, ch * 0.9); tw.mats[1].color.setRGB(0.35 * ch + 0.02, 0.23 * ch, 0.13 * ch); tw.mats[2].color.setRGB(...board.theme.roof.map((v) => v * ch));
    tw.braces.forEach((m, j) => { m.visible = frac > 0.66 || j % 2 === 0 && frac > 0.33 || j % 4 === 0; });
    tw.rails.forEach((m, j) => { m.visible = frac > 0.5 || j % 2 === 0; });
    tw.roof.visible = frac > 0.25;
    // a hit makes it shudder
    let jit = 0;
    for (let n = R.towerHits.length - 1; n >= 0; n--) {
      const e = R.towerHits[n];
      if (e.tick > t) continue;
      if (t - e.tick > 4) break;
      if (e.x === tw.x && e.y === tw.y) { jit = (1 - (t - e.tick) / 4) * 0.06; break; }
    }
    let ang = 0, dx = 0, dz = 1;
    if (col) {
      const d = DIR4[DIR_IDX[col.dir] ?? 2]; dx = d[0]; dz = d[1];
      const q = sat((t - (col.tick - FALL_LEAD)) / FALL_LEAD);
      ang = (Math.PI / 2) * q * q;
    }
    // a tower that hides a pit from the camera goes see-through while someone is at that pit
    let veil = 0;
    for (const p of board.pits) {
      const back = tw.Z - p.Z;
      if (!p.open || Math.abs(tw.X - p.X) > 0.5 || back < 0.5 || back > 3) continue;
      for (let si = 0; si < R.nSeats; si++) {
        const S = R.seats[si];
        seatPos(si, t, k, posTmp2);
        if (S.deathTick >= 0 && t >= S.deathTick && !(posTmp2.fall && t < posTmp2.fall.bottom + 16)) continue;
        veil = Math.max(veil, 1 - smooth((Math.hypot(wx(posTmp2.x) - p.X, wz(posTmp2.y) - p.Z) - 1.5) / 1.2));
      }
    }
    const solid = Math.round((1 - 0.72 * veil) * 50) / 50;
    if (tw.solid !== solid) {
      for (const m of tw.mats) {
        const tr = solid < 0.999;
        if (m.transparent !== tr) { m.transparent = tr; m.needsUpdate = true; }
        m.opacity = solid;
      }
      tw.solid = solid;
    }
    const lean = (1 - frac) * 0.12;
    if (ang === 0) { dx = Math.cos(tw.lean); dz = Math.sin(tw.lean); }
    tw.pivot.position.set(tw.X + dx * 0.4 + Math.sin(t * 7 + tw.i) * jit, 0, tw.Z + dz * 0.4);
    tw.body.position.set(-dx * 0.4, 0, -dz * 0.4);
    tw.pivot.quaternion.setFromAxisAngle(tmpV.set(dz, 0, -dx).normalize(), ang > 0 ? ang : lean);
    // a burning tower blazes up its whole height (falling with it)
    const burning = /[123]/.test(R.frames[k].fx[tw.i]) || (col && col.burning && t < col.tick);
    if (burning) {
      for (let n = 0; n < 4; n++) {
        const hgt = 0.2 + n * 0.6;
        const along = Math.sin(ang) * hgt, up = Math.cos(ang) * hgt;
        flames.add(tw.X + dx * along + (h2(tw.i, n) - 0.5) * 0.3, up, tw.Z + dz * along + (h2(tw.i, n + 4) - 0.5) * 0.3, 0.8, 1.0, tw.i * 3 + n, 1.8, 1);
      }
      skillLight(tw.X, 1.6, tw.Z, 1, 0.5, 0.15, 8, 6);
      for (let n = 0; n < 3; n++) {
        const ph = ((sec * 0.3 + h2(tw.i, n + 9)) % 1 + 1) % 1;
        spritesN.add(tw.X + ph * 0.4, 2.6 + ph * 2.2, tw.Z - ph * 0.3, 0.8 + ph * 1.4, 0.12, 0.11, 0.1, 0.45 * Math.sin(ph * Math.PI), 2, n + tw.i);
      }
    }
  }
}

// Collapse: dust rolling out along the fallen line, planks flying, the ground jolting; burning towers scatter
// embers over the rubble.
function drawCollapse(e, a, seed) {
  if (a > 2.2) return null;
  const d = DIR4[DIR_IDX[e.dir] ?? 2];
  (e.cells || []).forEach(([cx, cy], j) => {
    const X = wx(cx), Z = wz(cy), la = a - j * 0.04;
    if (la < 0) return;
    for (let n = 0; n < 5; n++) {
      const ph = sat(la / 2.0), ang = h3(seed, j, n) * Math.PI * 2;
      const rr = 0.2 + ph * (0.8 + h3(seed, j, n + 5) * 0.6);
      spritesN.add(X + Math.cos(ang) * rr, 0.3 + ph * (0.7 + n * 0.18), Z + Math.sin(ang) * rr, 1.2 + ph * 2.2, 0.62, 0.56, 0.48, 0.8 * Math.sin(Math.PI * Math.min(1, ph * 1.2 + 0.1)), 2, n + j * 5 + seed);
    }
    if (la < 0.8) {
      for (let n = 0; n < 6; n++) {
        const ang = h3(seed, j, n + 20) * Math.PI * 2, sp = 1 + h3(seed, j, n + 30) * 2.5, vy = 2 + h3(seed, j, n + 40) * 3;
        const yy = 0.3 + vy * la - 4.9 * la * la;
        if (yy < 0) continue;
        const vx = Math.cos(ang) * sp + d[0], vz = Math.sin(ang) * sp + d[1];
        spritesN.add(X + vx * la, yy, Z + vz * la, 0.14, 0.45, 0.3, 0.18, 1 - la / 0.8, 4, 0, 2.5, vx, vy - 9.8 * la, vz);
      }
      decalA.add(X, 0.04, Z, 0.6 + 1.6 * easeOut(la / 0.8), 0.6 + 1.6 * easeOut(la / 0.8), 1, 0.9, 0.75, 0.6 * (1 - la / 0.8), 1, 0.1);
    }
    if (e.burning && la < 1.5) {
      for (let n = 0; n < 4; n++) {
        const ph = ((la * 1.5 + h3(seed, j, n + 50)) % 1 + 1) % 1;
        spritesA.add(X + (h3(seed, j, n + 51) - 0.5) * 0.9, 0.2 + ph * 1.8, Z + (h3(seed, j, n + 52) - 0.5) * 0.9, 0.09, 1, 0.6, 0.15, (1 - ph) * (1 - la / 1.5), 1, 0, 2.5, 0, 1, 0);
      }
    }
  });
  return { shake: 1.6 * (1 - a / 0.6), flash: 0 };
}

// Chain lightning: jagged arcs from the caster to the first enemy and on to each next one, a quick cascade so
// the jumps read in order; a star flash on each one hit.
function drawChain(e, a, age, seed) {
  if (a > 0.9) return null;
  const hops = e.hops || [];
  let px = wx(e.x0), py = 0.95, pz = wz(e.y0);
  const step = Math.floor((e.tick + age) * 3);
  hops.forEach(([, x, y, , zc], j) => {
    const ha = age - j * 0.6;
    const X = wx(x), Z = wz(y), Y = 0.85;
    if (ha >= 0) {
      const q = 1 - sat(ha / (0.9 * R.TR));
      ribbons.bolt(px, py, pz, X, Y, Z, 9, 0.38, (seed * 7 + j * 131 + step) | 0, 0.075, 0.82, 0.78, 1, q, true, 0.25);
      ribbons.bolt(px, py, pz, X, Y, Z, 7, 0.5, (seed * 11 + j * 71 + step + 5) | 0, 0.035, 0.7, 0.9, 1, 0.7 * q, true);
      if (ha < 4) {
        const f = 1 - ha / 4;
        spritesA.add(X, Y, Z, (zc ? 3.2 : 2.2) * f + 0.3, 0.88, 0.85, 1, f, 3, j);
        spritesA.add(X, Y, Z, 1.6 * f, 0.6, 0.55, 1, 0.6 * f, 0);
      }
      if (j === 0 && ha < 3) { boltLight.position.set(X, 1.5, Z); boltLight.intensity = Math.max(boltLight.intensity, 30 * (1 - ha / 3)); }
    }
    px = X; py = Y; pz = Z;
  });
  return { shake: 0.5 * (1 - a / 0.3), flash: hops.some((h) => h[4] > 0) ? 0.4 * Math.max(0, 1 - a / 0.3) : 0.1 * Math.max(0, 1 - a / 0.2) };
}

function drawSideOrbs(t, sec, F, next) {
  // Decisions span multiple ticks. Apply events up to the playhead, starting from the frame snapshot.
  const start = lowerBound(R.evTicks, F.tick - 0.5);
  for (const [i, [x, y, present, due]] of F.sideOrbs.entries()) {
    const gem = board.sideOrbs[i];
    gem.visible = false;
    if (!present && due < 0) continue;
    let here = present;
    const [, , remains, nextDue] = next.sideOrbs[i];
    for (let j = start; j < R.events.length && R.events[j].tick <= t; j++) {
      const e = R.events[j];
      if (e.type === 'ring' && !remains && nextDue < 0) { here = false; break; }
      if (e.x !== x || e.y !== y) continue;
      if (e.type === 'side_orb') here = true;
      if (e.type === 'side_orb_take') here = false;
    }
    const X = wx(x), Z = wz(y);
    if (!here) {
      if (due > t && due - t < R.TR && (remains || nextDue >= 0)) {
        const q = (due - t) / R.TR;
        decalA.add(X, 0.02, Z, 1 + q, 1 + q, 1, 0.88, 0.42, 0.5 * (1 - q), 1, 0.07);
      }
      continue;
    }
    const h = 0.69 + Math.sin(sec * 2.6) * 0.06;
    gem.visible = true;
    gem.position.set(X, h, Z);
    gem.rotation.y = sec * 1.6;
    decalA.add(X, 0.02, Z, 0.95, 0.95, 1, 0.86, 0.37, 0.72, 1, 0.09);
    spritesA.add(X, h, Z, 1.1, 1, 0.86, 0.36, 0.48, 0);
  }
}

// The orb in the middle: a magic circle that tightens in the seconds before it appears, then a floating gem with one
// spark per element round it; whoever takes it draws it in.
const ORB_SPARKS = [[1, 0.45, 0.12], [0.25, 0.6, 1], [1, 0.9, 0.3], [0.65, 0.95, 1], [0.55, 1, 0.7]];
function drawOrb(t, sec) {
  if (!R.orbs.length) return; // a demo of one skill has none
  const [ox, oy] = R.orbAt, X = wx(ox), Z = wz(oy);
  let o = null, next = null;
  for (const q of R.orbs) { if (q.from <= t) o = q; else { next = q; break; } }
  const here = o && t < o.to;
  decalA.add(X, 0.018, Z, 1.5, 1.5, 0.85, 0.5, 1, here ? 0.5 : 0.22, 1, 0.07);
  decalA.add(X, 0.017, Z, 1.9, 1.9, 0.75, 0.35, 1, here ? 0.4 : 0.14, 0);
  for (let n = 0; n < 5; n++) { // the five elements on the circle
    const a = (n / 5) * Math.PI * 2 + sec * 0.4, c = ORB_SPARKS[n];
    decalA.add(X + Math.cos(a) * 0.62, 0.02, Z + Math.sin(a) * 0.62, 0.24, 0.24, c[0], c[1], c[2], here ? 0.95 : 0.5, 0);
  }
  if (!here && next && next.from - t < 20) {
    const q = 1 - (next.from - t) / 20;
    decalA.add(X, 0.021, Z, 4.2 - 2.7 * q, 4.2 - 2.7 * q, 1, 0.6, 1, 0.8 * q, 1, 0.05);
    spritesA.add(X, 0.9, Z, 1.3 * q, 0.9, 0.5, 1, 0.5 * q, 0);
  }
  if (board.orb) board.orb.visible = !!here;
  if (!here) return;
  const pop = easeOut(sat((t - o.from) / 4)), y = 0.95 + Math.sin(sec * 2.2) * 0.07, pulse = 0.85 + 0.15 * Math.sin(sec * 5);
  if (board.orb) {
    board.orb.position.set(X, y, Z);
    board.orb.rotation.set(0.35, sec * 1.3, 0.2);
    board.orb.scale.setScalar(0.3 * pop);
  }
  spritesA.add(X, y, Z, 1.9 * pop * pulse, 0.85, 0.4, 1, 0.55, 0);
  spritesA.add(X, y, Z, 0.75 * pop, 1, 0.85, 1, 0.75, 3, sec * 0.8);
  for (let n = 0; n < 5; n++) {
    const a = sec * 2 + (n / 5) * Math.PI * 2, r = 0.55 * pop, c = ORB_SPARKS[n];
    spritesA.add(X + Math.cos(a) * r, y + Math.sin(a * 2 + n) * 0.16, Z + Math.sin(a) * r, 0.3, c[0], c[1], c[2], 1, 0);
    spritesA.add(X + Math.cos(a) * r, y + Math.sin(a * 2 + n) * 0.16, Z + Math.sin(a) * r, 0.1, 1, 1, 1, 1, 1);
  }
  for (let n = 0; n < 7; n++) { // light rising from the circle
    const ph = ((sec * 0.6 + h2(n, 91)) % 1 + 1) % 1, a = h2(n, 92) * Math.PI * 2, c = ORB_SPARKS[n % 5];
    spritesA.add(X + Math.cos(a) * 0.6, 0.05 + ph * 1.7, Z + Math.sin(a) * 0.6, 0.08, c[0], c[1], c[2], Math.sin(ph * Math.PI), 1, 0, 3, 0, 1, 0);
  }
}

function drawStaticFeatures(sec) {
  for (const p of board.pits) if (p.open && p.group) decalN.add(p.X, -0.04, p.Z, 1.3, 1.3, 0, 0, 0, 0.5, 9); // darkens the mouth (the lip is above it)
  for (const v of board.vents || []) {
    decalA.add(v.x, 0.015, v.z, 1.6, 1.6, 0.45, 0.95, 0.8, 0.18, 0);
    for (let n = 0; n < 5; n++) {
      const ph = ((sec * 0.55 + n / 5 + h2(v.i, n)) % 1 + 1) % 1;
      const ang = sec * 3.2 + n * 1.26 + ph * 4;
      const r = 0.12 + ph * 0.35;
      spritesN.add(v.x + Math.cos(ang) * r, 0.3 + ph * 1.5, v.z + Math.sin(ang) * r, 0.35 + ph * 0.5, 0.9, 0.97, 0.95, 0.28 * Math.sin(ph * Math.PI), 2, ang);
      if (n < 3) spritesN.add(v.x + Math.cos(ang + 1) * r * 1.2, 0.35 + ph * 1.2, v.z + Math.sin(ang + 1) * r * 1.2, 0.07, 0.45, 0.75, 0.45, 0.9 * Math.sin(ph * Math.PI), 4);
    }
  }
  if (board.crystalMat) board.crystalMat.emissiveIntensity = 0.5 + 0.2 * Math.sin(sec * 2.5);
  for (const c of board.crystals || []) {
    const pulse = 0.8 + 0.2 * Math.sin(sec * 3 + c.i);
    spritesA.add(c.x, 1.0, c.z, 1.7, 0.45, 0.8, 1, 0.3 * pulse, 0);
    decalA.add(c.x, 0.015, c.z, 1.9, 1.9, 0.45, 0.8, 1, 0.22 * pulse, 0);
    decalN.add(c.x, 0.014, c.z, 1.5, 1.5, 1, 1, 1, 0.75, 11, 0, c.i * 0.1);
    for (let n = 0; n < 3; n++) {
      const ph = ((sec * 0.7 + h2(c.i, n + 5)) % 1 + 1) % 1;
      spritesA.add(c.x + (h3(c.i, n, Math.floor(sec * 0.7 + h2(c.i, n + 5))) - 0.5) * 0.6, 0.5 + h2(c.i, n + 7) * 1.2, c.z + (h2(c.i, n + 9) - 0.5) * 0.4, 0.32 * Math.sin(ph * Math.PI), 0.9, 0.98, 1, 1, 3, ph * 3);
    }
    const ph = ((sec * 0.25 + h2(c.i, 11)) % 1 + 1) % 1;
    spritesN.add(c.x + ph * 0.5, 0.25 + ph * 0.25, c.z + ph * 0.3, 0.6 + ph * 0.9, 0.9, 0.96, 1, Math.sin(ph * Math.PI) * 0.25, 2, c.i);
  }
  for (const i of board.braziers) {
    const X = wx(i % R.W), Z = wz((i / R.W) | 0);
    flames.add(X, 0.45, Z, 0.62, 0.95, h2(i, 1) * 10, 1.7, 1);
    flames.add(X + 0.08, 0.45, Z - 0.05, 0.45, 0.7, h2(i, 2) * 10, 1.3, 0.9);
    decalA.add(X, 0.015, Z, 2.2, 2.2, 1, 0.5, 0.15, 0.32 * (0.9 + 0.1 * Math.sin(sec * 7 + i)), 0);
    const ph = ((sec * 0.7 + h2(i, 3)) % 1 + 1) % 1;
    spritesA.add(X + Math.sin(sec * 2 + i) * 0.1, 0.9 + ph * 1.3, Z, 0.06, 1, 0.65, 0.2, 1 - ph, 1, 0, 2, 0, 1, 0);
  }
  const step = Math.floor(sec * 12);
  for (const p of board.pylonTops) {
    const pulse = 0.75 + 0.25 * Math.sin(sec * 5 + p.i);
    p.mat.emissiveIntensity = 1.2 + pulse;
    spritesA.add(p.x, 1.78, p.z, 0.9, 0.45, 0.9, 1, 0.45 * pulse, 0);
    spritesA.add(p.x, 1.78, p.z, 0.35, 0.85, 1, 1, 0.8, 3, 0);
    decalA.add(p.x, 0.015, p.z, 1.5, 1.5, 0.3, 0.85, 1, 0.18, 0);
    if (h2(p.i, step) < 0.45) {
      const yy = 0.6 + Math.floor(h2(p.i, step + 1) * 3) * 0.28;
      const a = h2(p.i, step + 2) * Math.PI * 2;
      ribbons.bolt(p.x, 1.74, p.z, p.x + Math.cos(a) * 0.16, yy, p.z + Math.sin(a) * 0.16, 4, 0.07, (p.i * 1000 + step) | 0, 0.03, 0.7, 0.97, 1, 0.9, true);
    }
  }
}

const shotSeen = new Set();
function drawShots(t, F, Nf) {
  shotSeen.clear();
  const list = [];
  for (const s of F.shots || []) { shotSeen.add(s.id); list.push(s); }
  for (const s of Nf.shots || []) if (!shotSeen.has(s.id)) list.push(s);
  const sec = t / R.TR;
  for (const s of list) {
    if (s.sk === 'spear') continue; // drawn by drawSpears from the cast / spear_hit events
    if (t < s.t0 || t > s.t1) continue;
    if (R.blownAt.has(s.id) && t >= R.blownAt.get(s.id)) continue; // blown away by a gust
    const p = sat((t - s.t0) / Math.max(1e-6, s.t1 - s.t0));
    const ax = wx(s.x0), az = wz(s.y0), bx = wx(s.x), bz = wz(s.y);
    // a water ball frozen in flight turns into an ice ball (same id) and belongs to the freezer from then on
    const frozeAt = R.iceBallAt.get(s.id);
    const ice = s.el === 'ice' || (frozeAt !== undefined && t >= frozeAt);
    const owner = R.seats[ice && R.iceBallBy.has(s.id) ? R.iceBallBy.get(s.id) : s.o];
    if (s.el === 'bolt') {
      // telegraph circle at the target, closing in until the strike
      const tc = owner ? owner.rgb : tmpC.setRGB(1, 1, 1);
      decalA.add(bx, 0.03, bz, 1.25, 1.25, 0.6, 0.95, 1, 0.75 + 0.25 * Math.sin(sec * 30), 2, p, sec * 2.5);
      decalA.add(bx, 0.032, bz, 0.42, 0.42, tc.r, tc.g, tc.b, 0.9, 1, 0.3);
      decalA.add(bx, 0.03, bz, 2.4, 2.4, 0.3, 0.8, 1, 0.25 * p, 0);
      // gathering charge in the sky
      const step = Math.floor(sec * 18);
      spritesA.add(bx, 5.6, bz, 1.2 + p * 1.6, 0.55, 0.85, 1, 0.2 + 0.5 * p * h2(s.id, step), 0);
      if (p > 0.4 && h2(s.id, step + 3) < p) ribbons.bolt(bx + (h2(s.id, step) - 0.5) * 1.5, 5.6, bz + (h2(s.id, step + 1) - 0.5) * 1.0, bx, 5.4, bz, 4, 0.25, (s.id * 977 + step) | 0, 0.04, 0.8, 0.97, 1, 0.6, true);
      continue;
    }
    const dist = Math.hypot(bx - ax, bz - az);
    const arcH = 0.45 + dist * 0.13;
    const pt = (q) => {
      const y = lerp(0.62, 0.25, q) + 4 * arcH * q * (1 - q);
      return [lerp(ax, bx, q), y, lerp(az, bz, q)];
    };
    const [x, y, z] = pt(p);
    // landing marker in the caster's colour and a shadow on the ground
    if (owner) decalA.add(bx, 0.03, bz, 0.9, 0.9, owner.rgb.r, owner.rgb.g, owner.rgb.b, 0.35 + 0.35 * p, 1, 0.12);
    decalN.add(x, 0.01, z, 0.5, 0.5, 0, 0, 0, 0.35, 9);
    if (ice) {
      // ice ball: a white-blue ball of ice with a glinting frost trail
      spritesA.add(x, y, z, 1.05, 0.45, 0.8, 1, 0.5, 0);
      spritesN.add(x, y, z, 0.46, 0.86, 0.96, 1, 0.97, 4);
      spritesA.add(x, y, z, 0.75, 0.9, 0.98, 1, 0.85, 3, sec * 4 + s.id);
      for (let n = 1; n <= 12; n++) {
        const q = p - n * 0.1 / Math.max(1, dist);
        if (q < 0) break;
        const [tx, ty, tz] = pt(q);
        const f = 1 - n / 13;
        spritesN.add(tx + (h3(s.id, n, 1) - 0.5) * 0.15, ty - n * 0.015, tz, 0.3 * f + 0.1, 0.92, 0.97, 1, 0.55 * f, 2, h3(s.id, n, 2) * 6);
        if (n % 3 === 0) spritesA.add(tx, ty + 0.05, tz, 0.22 * f, 0.9, 0.98, 1, f, 3, sec * 3 + n);
      }
    } else if (s.el === 'fire') {
      spritesA.add(x, y, z, 1.3, 1, 0.32, 0.04, 0.55, 0);
      spritesA.add(x, y, z, 0.62, 1, 0.62, 0.15, 1, 0);
      spritesA.add(x, y, z, 0.32, 1, 0.97, 0.75, 1, 0);
      flames.add(x, y - 0.12, z, 0.42, 0.55, s.id * 3.1, 1.6, 0.9);
      const trailStep = 0.09 / Math.max(1, dist);
      for (let n = 1; n <= 16; n++) {
        const q = p - n * trailStep;
        if (q < 0) break;
        const [tx, ty, tz] = pt(q);
        const f = 1 - n / 17;
        spritesA.add(tx, ty, tz, 0.62 * f + 0.12, 1, 0.42 * f + 0.12, 0.04, 0.7 * f, 0);
      }
      const ph = (sec * 3) % 1;
      const [sx, sy, sz] = pt(Math.max(0, p - 0.12));
      spritesN.add(sx, sy + ph * 0.2, sz, 0.45 + ph * 0.3, 0.2, 0.18, 0.17, 0.35 * (1 - ph), 2, s.id);
    } else {
      spritesA.add(x, y, z, 0.95, 0.25, 0.6, 1, 0.45, 0);
      spritesN.add(x, y, z, 0.42, 0.35, 0.7, 1, 0.92, 4);
      for (let n = 1; n <= 10; n++) {
        const q = p - n * 0.11 / Math.max(1, dist);
        if (q < 0) break;
        const [tx, ty, tz] = pt(q);
        const f = 1 - n / 8;
        spritesN.add(tx + (h3(s.id, n, 1) - 0.5) * 0.12, ty - n * 0.02, tz, 0.16 * f + 0.05, 0.55, 0.82, 1, 0.8 * f, 4);
      }
    }
  }
}

// Where a spear is `f` cells along its line (head position), in world space.
function spearPoint(s, f, out) {
  const ax = wx(s.x0), az = wz(s.y0), bx = wx(s.x), bz = wz(s.y);
  out.x = lerp(ax, bx, f / s.n);
  out.z = lerp(az, bz, f / s.n);
  let y = lerp(s.y0w, s.body ? s.bodyY : SPEAR_Y, f / Math.max(1, s.stop));
  if (s.dip) y = lerp(y, s.groundY + 0.04, smooth((f - (s.stop - 1.1)) / 1.1));
  out.y = y;
  return out;
}
const spTmp = { x: 0, y: 0, z: 0 }, spTmp2 = { x: 0, y: 0, z: 0 };

// Spears: a fast javelin of lightning flying its line, timed so it arrives exactly at its spear_hit tick.
function drawSpears(t, sec) {
  for (const s of R.spears) {
    if (t < s.t0 || t > s.tEnd) continue;
    const dur = Math.max(0.5, s.tEnd - s.t0);
    const f = s.stop * sat((t - s.t0) / dur);
    const ax = wx(s.x0), az = wz(s.y0), bx = wx(s.x), bz = wz(s.y);
    const L = Math.hypot(bx - ax, bz - az) || 1;
    const ux = (bx - ax) / L, uz = (bz - az) / L, cell = L / s.n;
    const h = spearPoint(s, f, spTmp);
    const step = Math.floor(sec * 30);
    const seed = (s.t0 * 977 + s.seat * 31 + step) | 0;
    const owner = R.seats[s.seat];
    // aim line on the ground up to where it will stop
    const stopL = s.stop * cell;
    decalA.add(ax + ux * stopL / 2, 0.03, az + uz * stopL / 2, 0.24, stopL + 0.6, 1, 0.88, 0.4, 0.3, 0, 0, 0, Math.atan2(-ux, uz));
    if (owner) decalA.add(wx(s.x), 0.03, wz(s.y), 0.7, 0.7, owner.rgb.r, owner.rgb.g, owner.rgb.b, 0.45, 1, 0.12);
    // trail: a jagged arc behind the head and fading streaks
    const tl = Math.min(f * cell, 1.6 + 0.4 * s.sp);
    const tx = h.x - ux * tl, tz = h.z - uz * tl;
    const ty = spearPoint(s, Math.max(0, f - tl / cell), spTmp2).y;
    ribbons.bolt(h.x, h.y, h.z, tx, ty, tz, 7, 0.16, seed, 0.06, 0.75, 0.97, 1, 0.9, true);
    ribbons.bolt(h.x, h.y, h.z, tx, ty, tz, 5, 0.3, seed + 11, 0.03, 0.6, 0.9, 1, 0.55, true);
    for (let n = 1; n <= 10; n++) {
      const q = n / 10;
      if (q * tl > f * cell) break;
      spritesA.add(h.x - ux * tl * q, lerp(h.y, ty, q), h.z - uz * tl * q, 0.32 * (1 - q) + 0.08, 0.55, 0.92, 1, 0.75 * (1 - q), 1, 0, 3, ux, 0, uz);
    }
    drawJavelin(h.x, h.y, h.z, ux, uz, 1.05, 1, seed, 1);
    spritesA.add(h.x + ux * 0.45, h.y, h.z + uz * 0.45, 0.3, 1, 1, 0.9, 0.9, 1, 0, 2.2, ux, 0, uz);
    decalN.add(h.x, 0.012, h.z, 0.55, 0.55, 0, 0, 0, 0.3, 9);
    decalA.add(h.x, 0.03, h.z, 1.6, 1.6, 0.3, 0.7, 1, 0.35, 0);
    skillLight(h.x, h.y + 0.25, h.z, 0.7, 0.95, 1, 12, 5);
  }
}

function drawBurst(e, n, age, k) {
  const TR = R.TR;
  const a = age / TR; // seconds
  const X = e.x !== undefined ? wx(e.x) : 0, Z = e.y !== undefined ? wz(e.y) : 0;
  const seed = (e.tick * 131 + n * 17) | 0;
  if (e.type === 'jet') return drawJetBurst(e, a, age, k, seed);
  if (e.type === 'spear_hit') return drawSpearHit(e, a, age, k, seed);
  if (e.type === 'freeze') return drawFreezeBurst(e, a, age, k, seed);
  if (e.type === 'shield') return drawShieldBurst(e, a, seed);
  if (e.type === 'shield_block') return drawShieldBlockBurst(e, a, seed);
  if (e.type === 'shatter') return drawShatterBurst(e, a, seed);
  if (e.type === 'ice_blast') return drawIceBlast(e, a, seed);
  if (e.type === 'gust') return e._dir >= 0 ? drawGustBurst(e, a, age, k, seed) : drawGustRadial(e, a, age, k, seed);
  if (e.type === 'blown') { drawBlownShots(e.shots, e.tick, a, 0, 0); return null; }
  if (e.type === 'chain') return drawChain(e, a, age, seed);
  if (e.type === 'collapse') return drawCollapse(e, a, seed);
  if (e.type === 'tower_hit') {
    // splinters off the tower
    if (a > 0.7) return null;
    for (let n = 0; n < 10; n++) {
      const ang = h2(seed, n) * Math.PI * 2, sp = 1 + h2(seed, n + 10) * 2, vy = 1 + h2(seed, n + 20) * 2.5;
      const yy = 1.0 + vy * a - 4.9 * a * a;
      if (yy < 0) continue;
      spritesN.add(X + Math.cos(ang) * sp * a, yy, Z + Math.sin(ang) * sp * a, 0.1, 0.5, 0.33, 0.2, 1 - a / 0.7, 4, 0, 2.2, Math.cos(ang), vy - 9.8 * a, Math.sin(ang));
    }
    return { shake: e.damage >= 20 ? 0.4 * (1 - a / 0.3) : 0 };
  }
  if (e.type === 'storm') {
    // lightning caught in a tornado: a violet flash and a ring
    if (a > 1) return null;
    const q = 1 - a;
    spritesA.add(X, 1.2, Z, 4 * q + 0.5, 0.75, 0.65, 1, q, 0);
    decalA.add(X, 0.05, Z, 0.6 + 3.5 * easeOut(a), 0.6 + 3.5 * easeOut(a), 0.75, 0.65, 1, q, 1, 0.08);
    return { shake: 0.6 * (1 - a / 0.4), flash: 0.3 * Math.max(0, 1 - a / 0.25) };
  }
  if (e.type === 'rain' || e.type === 'rain_end') {
    if (a > 0.8) return null;
    for (let n = 0; n < 6; n++) {
      const ang = (n / 6) * Math.PI * 2 + seed, r = 0.4 + a * 1.2;
      spritesN.add(X + Math.cos(ang) * r, 2.8, Z + Math.sin(ang) * r, 0.8 + a, 0.5, 0.55, 0.62, 0.4 * (1 - a / 0.8), 2, n);
    }
    return null;
  }
  if (e.type === 'tornado_end' && (e.why === 'blown' || e.why === 'pit' || e.why === 'magma')) return drawTornadoCut(e, age, X, Z, seed);
  if (e.type === 'tornado' || e.type === 'tornado_end' || e.type === 'tornado_hit') {
    // spawn: a ring of dust whirling out; end: the funnel's dust settles; hit: debris and a flash on the cell
    if (a > 0.9) return null;
    const q = 1 - a / 0.9;
    const kc = e.kind === 'fire' ? [1, 0.5, 0.12] : e.kind === 'water' ? [0.4, 0.75, 1] : [0.85, 0.88, 0.82];
    if (e.type === 'tornado_hit') {
      spritesA.add(X, 0.7, Z, 1.8 * q + 0.3, kc[0], kc[1], kc[2], 0.8 * q, 3, a * 4);
      return { shake: 0.45 * (1 - a / 0.3) };
    }
    for (let n = 0; n < 8; n++) {
      const ang = (n / 8) * Math.PI * 2 + a * 5, r = 0.3 + easeOut(a / 0.9) * 1.4;
      spritesN.add(X + Math.cos(ang) * r, 0.2 + (e.type === 'tornado_end' ? a * 0.8 : 0.1), Z + Math.sin(ang) * r, 0.5 + a, 0.8, 0.78, 0.72, 0.45 * q, 2, n + seed);
    }
    if (e.type === 'tornado') decalA.add(X, 0.04, Z, 0.5 + 2.2 * easeOut(a / 0.9), 0.5 + 2.2 * easeOut(a / 0.9), 0.6, 1, 0.85, q, 1, 0.1);
    return { shake: e.type === 'tornado' ? 0.25 * (1 - a / 0.3) : 0 };
  }
  if (e.type === 'swap') {
    // a slot swapped: the old element puffs away, a ring in the new one
    if (a > 0.7 || !rigs[e.seat]) return null;
    const rgbOld = EL_RGB[e.lost] || [1, 1, 1], rgbNew = EL_RGB[e.el] || [1, 1, 1];
    seatPos(e.seat, e.tick + age, k, posTmp2);
    const px = wx(posTmp2.x), pz = wz(posTmp2.y), q = a / 0.7;
    for (let n = 0; n < 8; n++) {
      const ang = (n / 8) * Math.PI * 2 + seed;
      spritesA.add(px + Math.cos(ang) * (0.3 + q * 0.9), MODEL_HEIGHT * 0.6 + q * 0.4, pz + Math.sin(ang) * (0.3 + q * 0.9), 0.3 * (1 - q), rgbOld[0], rgbOld[1], rgbOld[2], 1 - q, 1);
    }
    decalA.add(px, 0.04, pz, 0.6 + 1.2 * easeOut(q), 0.6 + 1.2 * easeOut(q), rgbNew[0], rgbNew[1], rgbNew[2], 1 - q, 1, 0.12);
    return null;
  }
  if (e.type === 'draw' && R.v2) {
    // a slot filled up: a quick ring in the element colour
    if (a > 0.5 || !rigs[e.seat]) return null;
    const rgb = EL_RGB[e.el] || [1, 1, 1];
    seatPos(e.seat, e.tick + age, k, posTmp2);
    const px = wx(posTmp2.x), pz = wz(posTmp2.y), q = a / 0.5;
    decalA.add(px, 0.04, pz, 0.8 + 1.4 * easeOut(q), 0.8 + 1.4 * easeOut(q), rgb[0], rgb[1], rgb[2], 1 - q, 1, 0.1);
    spritesA.add(px, MODEL_HEIGHT * 0.55, pz, 1.4 * (1 - q), rgb[0], rgb[1], rgb[2], 0.5 * (1 - q), 0);
    return null;
  }
  if (e.type === 'blast') {
    if (a > 1.6) return null;
    if (a < 0.5) {
      const f = 1 - a / 0.5;
      spritesA.add(X, 0.5, Z, lerp(0.8, 3.0, easeOut(a / 0.22)), 1, lerp(0.9, 0.45, a / 0.5), lerp(0.7, 0.1, a / 0.5), f * f, 0);
      spritesA.add(X, 0.4, Z, lerp(0.4, 1.4, easeOut(a / 0.15)), 1, 1, 0.9, f * f * f, 0);
    }
    if (a < 0.5) decalA.add(X, 0.03, Z, 0.6 + 3.6 * easeOut(a / 0.5), 0.6 + 3.6 * easeOut(a / 0.5), 1, 0.55, 0.15, 1 - a / 0.5, 1, 0.1);
    if (a < 0.35) {
      const r = R.fireRadius || 1;
      for (let dy = -r; dy <= r; dy++) for (let dx = -r; dx <= r; dx++) {
        if (!R.fireRadius && dx && dy) continue; // legacy cross
        decalA.add(X + dx, 0.03, Z + dy, 1, 1, 1, 0.5, 0.1, 0.6 * (1 - a / 0.35), 5);
      }
    }
    for (let p = 0; p < 18; p++) {
      const ang = h2(seed, p) * Math.PI * 2, sp = 2.5 + h2(seed, p + 50) * 3.5, vy = 1.5 + h2(seed, p + 90) * 3.5;
      const yy = 0.35 + vy * a - 4.9 * a * a;
      if (yy < 0 || a > 0.9) continue;
      const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
      spritesA.add(X + vx * a, yy, Z + vz * a, 0.1, 1, 0.7, 0.25, 1 - a / 0.9, 1, 0, 3, vx, vy - 9.8 * a, vz);
    }
    for (let p = 0; p < 4; p++) {
      const ph = (a - 0.08) / 1.5;
      if (ph < 0 || ph > 1) continue;
      spritesN.add(X + (h2(seed, p + 7) - 0.5) * 0.8, 0.4 + ph * 1.6, Z + (h2(seed, p + 9) - 0.5) * 0.8, 0.8 + ph * 1.2, 0.17, 0.15, 0.14, Math.sin(ph * Math.PI) * 0.5, 2, h2(seed, p) * 6);
    }
    return { shake: e.victims && e.victims.length ? 1 - a / 0.4 : 0.3 * (1 - a / 0.3) };
  }
  if (e.type === 'splash') {
    if (a > 1.3) return null;
    if (a < 0.6) {
      decalA.add(X, 0.035, Z, 0.6 + 2.8 * easeOut(a / 0.6), 0.6 + 2.8 * easeOut(a / 0.6), 0.6, 0.85, 1, 0.9 * (1 - a / 0.6), 1, 0.08);
      decalA.add(X, 0.035, Z, 3, 3, 0.35, 0.7, 1, 0.22 * (1 - a / 0.6), 5);
    }
    if (a > 0.12 && a < 0.7) decalA.add(X, 0.035, Z, 0.4 + 2 * easeOut((a - 0.12) / 0.58), 0.4 + 2 * easeOut((a - 0.12) / 0.58), 0.8, 0.95, 1, 0.7 * (1 - (a - 0.12) / 0.58), 1, 0.06);
    for (let p = 0; p < 24; p++) {
      const ang = h2(seed, p) * Math.PI * 2, sp = 1 + h2(seed, p + 50) * 2.6, vy = 2 + h2(seed, p + 90) * 3;
      const yy = 0.3 + vy * a - 4.9 * a * a;
      if (yy < 0) continue;
      spritesN.add(X + Math.cos(ang) * sp * a, yy, Z + Math.sin(ang) * sp * a, 0.11, 0.6, 0.85, 1, 0.9, 4);
    }
    for (let p = 0; p < 6; p++) {
      const ph = a / 1.3;
      const ang = (p / 6) * Math.PI * 2 + h2(seed, p + 3);
      const rr = 0.8 + ph * 0.6;
      spritesN.add(X + Math.cos(ang) * rr, 0.15 + ph * 0.5, Z + Math.sin(ang) * rr, 0.55 + ph * 0.5, 0.92, 0.97, 1, Math.sin(ph * Math.PI) * 0.35, 2, h2(seed, p) * 6);
    }
    return e.victims && e.victims.length ? { shake: 0.32 * (1 - a / 0.25) } : null;
  }
  if (e.type === 'strike' || e.type === 'zap') {
    const zap = e.type === 'zap';
    const fr = TR > 0 ? age : 0;
    const groundY = zap ? (R.frames[Math.min(R.frames.length - 1, k)].terrain[e.y * R.W + e.x] === '~' ? LAKE_Y : PUDDLE_Y) : 0.02;
    if (fr < 6) {
      const step = Math.floor(age * 2.5);
      const al = (1 - fr / 6) * (0.7 + 0.3 * h2(seed, step));
      const w0 = zap ? 0.26 : 0.2;
      ribbons.bolt(X + (h2(seed, 1) - 0.5) * 1.2, 9, Z - 1.5, X, groundY, Z, 14, 0.55, seed * 31 + step, w0, 0.88, 0.98, 1, al, true, 0.35);
      ribbons.bolt(X + (h2(seed, 2) - 0.5) * 1.5, 9, Z - 1.2, X, groundY, Z, 12, 0.7, seed * 37 + step + 9, w0 * 0.4, 0.6, 0.9, 1, al * 0.7, true, 0.2);
      spritesA.add(X, groundY + 0.3, Z, (zap ? 5.5 : 3.6) * (1 - fr / 8), 0.85, 0.97, 1, al, 0);
      spritesA.add(X, 4.5, Z - 0.75, 2.2, 0.75, 0.95, 1, 0.35 * al, 0);
      boltLight.position.set(X, 2, Z);
      boltLight.intensity = Math.max(boltLight.intensity, (zap ? 60 : 35) * al);
    }
    if (a < 0.6) decalA.add(X, groundY + 0.02, Z, 0.5 + 3.5 * easeOut(a / 0.6), 0.5 + 3.5 * easeOut(a / 0.6), 0.6, 0.95, 1, 1 - a / 0.6, 1, 0.08);
    if (!zap && a < 3) decalN.add(X, 0.01, Z, 1.2, 1.2, 0.05, 0.05, 0.07, 0.6 * (1 - a / 3), 6, 0, seed % 9);
    for (let p = 0; p < (zap ? 22 : 14); p++) {
      const ang = h2(seed, p) * Math.PI * 2, sp = 2 + h2(seed, p + 50) * 4, vy = 1 + h2(seed, p + 90) * 3;
      const yy = groundY + 0.2 + vy * a - 4.9 * a * a;
      if (yy < 0 || a > 0.7) continue;
      const vx = Math.cos(ang) * sp, vz = Math.sin(ang) * sp;
      spritesA.add(X + vx * a, yy, Z + vz * a, 0.08, 0.8, 0.97, 1, 1 - a / 0.7, 1, 0, 3, vx, vy - 9.8 * a, vz);
    }
    if (a > 1.2) return null;
    return { shake: zap ? 1.4 * (1 - a / 0.6) : 0.6 * (1 - a / 0.4), flash: zap ? 0.75 * Math.max(0, 1 - a / 0.35) : 0.25 * Math.max(0, 1 - a / 0.2) };
  }
  if (e.type === 'fall') return drawFall(e, age, seed);
  if (e.type === 'ko') {
    // killed by a fall: the burst comes up from the pit when the body hits the bottom
    const f = e._fall;
    if (f) return drawKo(e, (age - (f.bottom - f.tick)) / TR, wx(f.pit[0]), wz(f.pit[1]), seed);
    return drawKo(e, a, X, Z, seed);
  }
  if (e.type === 'side_orb_take') {
    if (a > 0.55) return null;
    const q = a / 0.55, s = 0.5 + 1.45 * easeOut(q);
    decalA.add(X, 0.03, Z, s, s, 1, 0.86, 0.35, 1 - q, 1, 0.08);
    spritesA.add(X, 0.65 + q, Z, 1.4 - q, 1, 0.92, 0.55, 1 - q, 0);
    return null;
  }
  if (e.type === 'orb_take') {
    if (a > 1.1) return null;
    const q = 1 - a / 1.1;
    for (let n = 0; n < 3; n++) {
      const s = 0.5 + 3.2 * easeOut(sat(a * 1.2 - n * 0.18));
      decalA.add(X, 0.03 + n * 0.002, Z, s, s, 0.9, 0.55, 1, 0.8 * q, 1, 0.06);
    }
    spritesA.add(X, 0.9, Z, 2.6 * q + 0.4, 0.95, 0.6, 1, q, 0);
    for (let n = 0; n < 30; n++) {
      const c = ORB_SPARKS[n % 5], ang = h2(seed, n) * Math.PI * 2 + a * 5, r = (0.9 - 0.7 * a) * (0.5 + 0.5 * h2(seed, n + 40)), yy = 0.2 + a * (1.2 + h2(seed, n + 80) * 1.6);
      spritesA.add(X + Math.cos(ang) * r, yy, Z + Math.sin(ang) * r, 0.15, c[0], c[1], c[2], q, 1, 0, 2, 0, 1, 0);
    }
    return { flash: 0.12 * Math.max(0, 1 - a / 0.2) };
  }
  if (e.type === 'ring') {
    if (a > 1.8) return null;
    const cells = R.layerCells[e.layer] || [];
    const kk = Math.min(R.frames.length - 1, frameIndexOf(R, e.tick) + 1);
    const ter = R.frames[kk].terrain;
    const f = 1 - a / 1.8;
    for (const i of cells) {
      if (ter[i] !== 'M') continue;
      const X2 = wx(i % R.W), Z2 = wz((i / R.W) | 0);
      decalA.add(X2, 0.02, Z2, 1.5, 1.5, 1, 0.5, 0.1, f * 0.8, 0);
      if (h2(i, 7) < 0.5) {
        const vy = 2 + h2(i, e.layer) * 3, yy = vy * a - 4.9 * a * a;
        if (yy > 0) spritesA.add(X2, yy, Z2, 0.14, 1, 0.6, 0.15, f, 1, 0, 2, 0, vy - 9.8 * a, 0);
      }
    }
    return { shake: 0.5 * (1 - a / 0.5) };
  }
  return null;
}

const posTmp2 = { x: 0, y: 0, u: 0, mv: null };

function drawKo(e, a, X, Z, seed) {
  if (a < 0 || a > 1.4) return null;
  const s = R.seats[e.seat];
  const c = s ? s.rgb : tmpC.setRGB(1, 1, 1);
  if (a < 0.6) {
    spritesA.add(X, 0.6, Z, 2.6 * easeOut(a / 0.25), 1, 1, 1, 0.8 * (1 - a / 0.6), 0);
    decalA.add(X, 0.04, Z, 0.5 + 3 * easeOut(a / 0.6), 0.5 + 3 * easeOut(a / 0.6), c.r, c.g, c.b, 1 - a / 0.6, 1, 0.12);
  }
  for (let p = 0; p < 16; p++) {
    const ang = h2(seed, p) * Math.PI * 2, sp = 1.5 + h2(seed, p + 50) * 2.5, vy = 2 + h2(seed, p + 90) * 3;
    const yy = 0.5 + vy * a - 4.9 * a * a;
    if (yy < 0) continue;
    spritesA.add(X + Math.cos(ang) * sp * a, yy, Z + Math.sin(ang) * sp * a, 0.16, c.r, c.g, c.b, 1 - a / 1.4, 3, 0);
  }
  return { shake: 0.8 * (1 - a / 0.5) };
}

// A fall off the edge of an island: crumbs break away and drop out of sight, a streak in the team's colour follows the
// body down, light opens in the cloud where it went through, and an updraft carries a survivor back to the edge.
function drawPlunge(f, t, ao, ab, X, Z, c, seed) {
  const crumb = tmpC.setHex(R.theme.cliff.top).convertLinearToSRGB().toArray(), rgb = [0.35 + 0.65 * c.r, 0.35 + 0.65 * c.g, 0.35 + 0.65 * c.b], b = ao + 0.05;
  if (b > 0 && b < 1.2) {
    const ex = X - f.dv[0] * 0.45, ez = Z - f.dv[1] * 0.45;
    for (let n = 0; n < 16; n++) {
      const side = (h2(seed, n) - 0.5) * 0.9, v = 0.3 + h2(seed, n + 20) * 1.2, yy = 0.05 + h2(seed, n + 40) * 1.2 * b - 5.5 * b * b;
      spritesN.add(ex - f.dv[1] * side + f.dv[0] * v * b, yy, ez + f.dv[0] * side + f.dv[1] * v * b, 0.08 + 0.1 * h2(seed, n + 60), ...crumb, 1 - sat(-yy / 6), 4);
    }
    for (let n = 0; n < 5; n++) spritesN.add(ex - f.dv[1] * (n - 2) * 0.2, 0.1 - b * 0.4, ez + f.dv[0] * (n - 2) * 0.2, 0.4 + b * 0.9, 0.9, 0.88, 0.86, 0.4 * (1 - b / 1.2), 2, n + seed % 7);
  }
  const down = sat((t - f.over) / (f.bottom - f.over)), y = -ABYSS_DEPTH * down * down, fade = 1 - sat(ab / 0.5);
  if (ao > 0 && fade > 0) {
    for (let n = 0; n < 14; n++) { const q = n / 13; spritesA.add(X, y * q + 0.4, Z, 0.75 * (0.35 + 0.65 * q), ...rgb, 0.6 * fade * q, 0, 0, 2.6, 0, 1, 0); }
    for (let n = 0; n < 6; n++) { const a = n * 1.047 + seed, v = h2(seed, n + 70); spritesA.add(X + Math.cos(a) * 0.5, y * v, Z + Math.sin(a) * 0.5, 0.07, 1, 1, 1, 0.7 * fade, 1, 0, 9, 0, 1, 0); }
  }
  if (ab >= 0 && ab < 0.8) {
    const q = ab / 0.8;
    spritesA.add(X, -ABYSS_DEPTH, Z, 1.6 + 5 * easeOut(q), ...rgb, 0.9 * (1 - q), 5);
    spritesA.add(X, -ABYSS_DEPTH, Z, 3.4 * (1 - 0.4 * q), ...rgb, 0.8 * (1 - q), 0);
    for (let n = 0; n < 9; n++) { const [px, pz] = polar(n * 0.698 + seed, 0.5 + 2 * easeOut(q)); spritesN.add(X + px, -ABYSS_DEPTH + 0.4, Z + pz, 1 + 1.4 * q, 0.93, 0.94, 1, 0.55 * (1 - q), 2, n + seed % 9); }
  }
  if (!f.dead && t > f.climb - 1) { // the way back up
    const end = f.end + 1.5, al = sat((t - f.climb + 1) / 1) * sat((end - t) / 1.5), sec = t / R.TR, tx = wx(lerp(f.pit[0], f.to[0], 0.35)), tz = wz(lerp(f.pit[1], f.to[1], 0.35));
    for (let n = 0; n < 16; n++) {
      const ph = ((sec * 1.6 + n / 16) % 1 + 1) % 1, a = n * 2.4 + ph * 7, r = 0.55 - 0.15 * ph;
      spritesA.add(tx + Math.cos(a) * r, -2.4 + ph * 3.4, tz + Math.sin(a) * r, 0.1, 0.8, 0.96, 1, 0.8 * al * Math.sin(Math.PI * ph), 1, 0, 4, 0, 1, 0);
    }
  }
  return { shake: ao >= 0 ? 0.5 * (1 - ao / 0.4) : 0 };
}

// A fall into a pit: the edge crumbles as the body goes over it, dust bursts out of the mouth when it hits the
// bottom, and a little more is kicked up where it climbs out.
function drawFall(e, age, seed) {
  const S = R.seats[e.seat], f = S && S.falls.find((q) => q.e === e);
  if (!f) return null;
  const TR = R.TR, X = wx(f.pit[0]), Z = wz(f.pit[1]), t = f.tick + age;
  const ao = (t - f.over) / TR, ab = (t - f.bottom) / TR, ac = (t - f.climb) / TR - 0.12;
  if (ab > 1) return null;
  if (R.theme.abyss) return drawPlunge(f, t, ao, ab, X, Z, S.rgb, seed);
  if (ao > -0.05 && ao < 0.7) {
    const b = ao + 0.05, ex = X - f.dv[0] * 0.42, ez = Z - f.dv[1] * 0.42;
    for (let n = 0; n < 12; n++) {
      const side = (h2(seed, n) - 0.5) * 0.8, v = 0.5 + h2(seed, n + 20) * 1.1, yy = 0.12 + h2(seed, n + 40) * 0.9 * b - 4.9 * b * b;
      if (yy < -PIT_DEPTH) continue;
      spritesN.add(ex - f.dv[1] * side + f.dv[0] * v * b, yy, ez + f.dv[0] * side + f.dv[1] * v * b, 0.07 + 0.07 * h2(seed, n + 60), 0.45, 0.38, 0.3, 1 - sat(-yy / PIT_DEPTH), 4);
    }
    spritesN.add(ex, 0.15 + b * 0.5, ez, 0.5 + b * 1.6, 0.72, 0.64, 0.52, 0.45 * (1 - b / 0.75), 2, seed % 7);
  }
  if (ab >= 0) {
    for (let n = 0; n < 12; n++) {
      // up and outwards, so the mouth is dark again within half a second
      const ang = (n / 12) * Math.PI * 2 + h2(seed, n + 80), ph = sat(ab / (0.6 + 0.35 * h2(seed, n + 90)));
      const r = 0.36 + easeOut(ph) * (0.5 + 0.55 * h2(seed, n + 100));
      spritesN.add(X + Math.cos(ang) * r, easeOut(ph) * (0.5 + 0.7 * h2(seed, n + 110)), Z + Math.sin(ang) * r * 0.9, 0.36 + ph * 0.5, 0.76, 0.67, 0.54, 0.6 * Math.sin(Math.PI * Math.min(1, ph + 0.15)), 2, n + seed);
    }
    if (ab < 0.8) {
      for (let n = 0; n < 12; n++) {
        const ang = h2(seed, n + 120) * Math.PI * 2, sp = 0.5 + h2(seed, n + 130) * 1.4, vy = 2.6 + h2(seed, n + 140) * 2.2, yy = -0.2 + vy * ab - 4.9 * ab * ab;
        if (yy > 0) spritesN.add(X + Math.cos(ang) * sp * ab, yy, Z + Math.sin(ang) * sp * ab, 0.09, 0.4, 0.33, 0.26, 1 - ab / 0.8, 4);
      }
    }
    if (ab < 0.55) {
      const g = ab / 0.55, sz = 0.9 + 1.9 * easeOut(g);
      decalA.add(X, 0.05, Z, sz, sz, 1, 0.42, 0.3, 0.95 * (1 - g), 1, 0.1);
    }
  }
  if (!f.dead && ac > 0 && ac < 0.6) {
    const ex = lerp(f.pit[0], f.to[0], 0.55), ez = lerp(f.pit[1], f.to[1], 0.55);
    for (let n = 0; n < 4; n++) spritesN.add(wx(ex) + (h2(seed, n + 150) - 0.5) * 0.7, 0.1 + ac * 0.6, wz(ez) + (h2(seed, n + 160) - 0.5) * 0.4, 0.35 + ac * 0.9, 0.74, 0.67, 0.55, 0.45 * (1 - ac / 0.6), 2, n + seed);
  }
  return { shake: ab >= 0 ? 0.9 * (1 - ab / 0.4) : 0 };
}

// Water jet: a high-pressure beam that snaps out to its full length, pushes the victim (the beam's end follows
// them while they slide), then breaks up into falling drops; splash at the impact, steam where it put out fire.
function drawJetBurst(e, a, age, k, seed) {
  if (a > 1.6) return null;
  const t = e.tick + age;
  const d = DIR4[e._dir] || DIR4[2], dx = d[0], dz = d[1], sx = -dz, sz = dx;
  const kb = frameIndexOf(R, e.tick);
  const sb = R.frames[kb].terrain[e.y * R.W + e.x] === '~' ? -0.17 : 0;
  const ox = wx(e.x) + dx * 0.4, oz = wz(e.y) + dz * 0.4, oy = sb + 0.66;
  const victim = e.victim !== null && e.victim !== undefined && R.seats[e.victim] ? e.victim : -1;
  let ex, ey, ez, ix, iy, iz;
  if (victim >= 0) {
    seatPos(victim, t, k, posTmp2);
    const vc = R.frames[k].terrain[clamp(Math.round(posTmp2.y), 0, R.H - 1) * R.W + clamp(Math.round(posTmp2.x), 0, R.W - 1)];
    ex = wx(posTmp2.x) - dx * 0.24; ez = wz(posTmp2.y) - dz * 0.24; ey = (vc === '~' ? -0.17 : 0) + 0.62;
    const fr = e.from || [e.x + dx * e.len, e.y + dz * e.len];
    ix = wx(fr[0]) - dx * 0.24; iz = wz(fr[1]) - dz * 0.24; iy = ey;
  } else {
    const reach = (e.len || 0) + 0.46;
    ex = wx(e.x) + dx * reach; ez = wz(e.y) + dz * reach; ey = 0.42;
    ix = ex; iy = ey; iz = ez;
  }
  const L = Math.hypot(ex - ox, ez - oz);
  const rot = Math.atan2(-dx, dz);
  const grow = easeOut(a / 0.05);
  const beamA = a < 0.22 ? 1 : 1 - sat((a - 0.22) / 0.2);
  const tail = sat((a - 0.18) / 0.24); // when the jet stops its back end leaves the nozzle
  if (beamA > 0.01 && tail < 1) {
    // a thick churning water beam with a faint glowing core so it reads from far away
    const ax = lerp(ox, ex, tail), ay = lerp(oy, ey, tail), az = lerp(oz, ez, tail);
    const bx = lerp(ox, ex, grow), by = lerp(oy, ey, grow), bz = lerp(oz, ez, grow);
    streams.add(ax, ay, az, bx + dx * 0.15, by, bz + dz * 0.15, 0.34, 0.66, 1.2, seed * 0.37, beamA, 1, tail * L);
    streams.add(ax, ay + 0.01, az, bx, by + 0.01, bz, 0.16, 0.3, 1, seed * 0.37 + 3.1, 0.9 * beamA, 1, tail * L);
    ribbons.seg(ax, ay, az, bx, by, bz, 0.5, 0.15, 0.45, 1, 0.22 * beamA, true);
    ribbons.seg(ax, ay, az, bx, by, bz, 0.07, 0.85, 0.97, 1, 0.5 * beamA, true);
  }
  // a surge: lightning wound round the beam, into whoever it hit and along the live water
  if (e.charge && a < 0.75) {
    const q = 1 - sat((a - 0.15) / 0.6), step = Math.floor(t * 3), thick = 0.05 + 0.006 * e.charge;
    for (let j = 0; j < 4; j++) {
      const off = (j - 1.5) * 0.1;
      ribbons.bolt(ox + sx * off, oy, oz + sz * off, lerp(ox, ex, grow) + sx * off, lerp(oy, ey, grow), lerp(oz, ez, grow) + sz * off,
        9, 0.34, (seed * 7 + j * 131 + step) | 0, j ? thick * 0.55 : thick, 0.8, 0.86, 1, q, true, 0.2);
    }
    spritesA.add(ix, iy, iz, (2 + 0.25 * e.charge) * q + 0.3, 0.82, 0.9, 1, q, 3, seed % 7);
    for (const z of e.zapped || []) {
      seatPos(z, t, k, posTmp2);
      ribbons.bolt(ix, 0.1, iz, wx(posTmp2.x), 0.6, wz(posTmp2.y), 8, 0.4, (seed * 13 + z * 71 + step) | 0, 0.05, 0.8, 0.86, 1, q, true);
      spritesA.add(wx(posTmp2.x), 0.7, wz(posTmp2.y), 2 * q + 0.2, 0.82, 0.9, 1, q, 3, z);
    }
    if (a < 0.3) { boltLight.position.set(ix, 1.5, iz); boltLight.intensity = Math.max(boltLight.intensity, 34 * (1 - a / 0.3)); }
  }
  // drops racing along the beam; once it stops they fall
  const dropA = a < 0.22 ? 1 : 1 - sat((a - 0.22) / 0.45);
  if (dropA > 0) {
    const fall = a > 0.22 ? 4.9 * (a - 0.22) * (a - 0.22) : 0;
    for (let j = 0; j < 32; j++) {
      const q = ((a * 6 + j / 32) % 1 + 1) % 1;
      if (q < tail * 0.8 || q > grow) continue;
      const spread = (h2(seed, j) - 0.5) * 0.16 * (1 + q) * (1 + 2 * tail);
      const lift = (h2(seed, j + 40) - 0.5) * 0.12;
      spritesN.add(lerp(ox, ex, q) + sx * spread, Math.max(0.02, lerp(oy, ey, q) + lift - fall), lerp(oz, ez, q) + sz * spread,
        0.1 + 0.06 * h2(seed, j + 80), 0.72, 0.9, 1, 0.9 * dropA, 4, 0, 2.2, dx, 0, dz);
    }
  }
  // nozzle burst
  if (a < 0.3) {
    const q = 1 - a / 0.3;
    spritesN.add(ox, oy, oz, 0.45 + a * 2.2, 0.92, 0.97, 1, 0.5 * q, 2, seed % 7);
    spritesA.add(ox, oy, oz, 0.9 * q + 0.2, 0.55, 0.85, 1, 0.6 * q, 0);
  }
  // impact splash, thrown back and to the sides off the target, from the moment the beam arrives
  const ai = a - 0.04;
  if (ai >= 0 && ai < 0.9 && (victim >= 0 || e.len > 0)) {
    const a = ai; // seconds since the beam arrived
    const big = victim >= 0;
    for (let j = 0; j < (big ? 28 : 14); j++) {
      const back = -(0.3 + h2(seed, j + 120) * 1.4), side = (h2(seed, j + 140) - 0.5) * 3.2, vy = 1.5 + h2(seed, j + 160) * 3;
      const vx = dx * back + sx * side, vz = dz * back + sz * side;
      const yy = iy + vy * a - 4.9 * a * a;
      if (yy < 0) continue;
      spritesN.add(ix + vx * a, yy, iz + vz * a, 0.1 + 0.04 * h2(seed, j + 180), 0.65, 0.88, 1, 1 - a / 0.9, 4, 0, 1.8, vx, vy - 9.8 * a, vz);
    }
    if (a < 0.45) {
      const q = 1 - a / 0.45;
      spritesN.add(ix, iy, iz, (big ? 0.8 : 0.5) + a * 3, 0.9, 0.97, 1, 0.6 * q, 2, (seed % 5) + 1);
      spritesA.add(ix, iy, iz, (big ? 1.6 : 0.9) * q + 0.3, 0.5, 0.82, 1, 0.65 * q, 0);
    }
    if (a < 0.6) decalA.add(ix, 0.04, iz, 0.5 + 2.2 * easeOut(a / 0.6), 0.5 + 2.2 * easeOut(a / 0.6), 0.6, 0.88, 1, 0.9 * (1 - a / 0.6), 1, 0.08);
  }
  // pushed against a wall or somebody else: the rest of the push lands as a slam
  if (e.impact) {
    const to = e.to || e.from, fr = e.from || to;
    const ia = a - Math.max(Math.abs(to[0] - fr[0]), Math.abs(to[1] - fr[1])) / R.TR;
    if (ia >= 0 && ia < 0.7) {
      const q = 1 - ia / 0.7, X = wx(to[0]) + dx * 0.45, Z = wz(to[1]) + dz * 0.45;
      spritesA.add(X, 0.7, Z, 2 * q + 0.3, 1, 1, 0.95, q, 3, 0.7);
      decalA.add(X, 0.04, Z, 0.5 + 2 * easeOut(ia / 0.7), 0.5 + 2 * easeOut(ia / 0.7), 1, 0.95, 0.85, q, 1, 0.1);
    }
  }
  // stopped by a gust's air: the water fans out against the dome
  if (e.wind && victim < 0 && a < 0.8) {
    const q = 1 - a / 0.8;
    for (let j = 0; j < 22; j++) {
      const side = (h2(seed, j + 200) - 0.5) * 4, back = -(0.2 + h2(seed, j + 220)), vy = 1 + h2(seed, j + 240) * 2.5;
      const vx = dx * back + sx * side, vz = dz * back + sz * side, yy = ey + vy * a - 4.9 * a * a;
      if (yy > 0) spritesN.add(ex + vx * a, yy, ez + vz * a, 0.1, 0.7, 0.9, 1, q, 4, 0, 1.8, vx, vy - 9.8 * a, vz);
    }
    spritesA.add(ex, ey, ez, 1.4 * q + 0.3, 0.75, 1, 0.9, 0.6 * q, 0);
    spritesN.add(ex, ey, ez, 0.8 + a * 2, 0.9, 0.97, 1, 0.5 * q, 2, seed % 7);
  }
  // wet streak along the beam
  const wet = 1 - sat(a / 1.6);
  decalN.add((ox + ix) / 2, 0.02, (oz + iz) / 2, 0.55, Math.hypot(ix - ox, iz - oz) + 0.5, 0.05, 0.13, 0.22, 0.3 * wet, 0, 0, 0, rot);
  if (a < 0.5) decalA.add((ox + ix) / 2, 0.03, (oz + iz) / 2, 0.8, Math.hypot(ix - ox, iz - oz) + 0.8, 0.3, 0.62, 1, 0.4 * (1 - a / 0.5), 0, 0, 0, rot);
  // steam bursting off the fires it put out
  for (const [cx, cy] of e._doused || []) {
    const X2 = wx(cx), Z2 = wz(cy), i = cy * R.W + cx;
    if (a < 0.25) spritesN.add(X2, 0.35, Z2, 1.0 + a * 3, 0.95, 0.97, 1, 0.55 * (1 - a / 0.25), 2, h2(i, 3) * 6);
    for (let p = 0; p < 5; p++) {
      const ph = a / 1.5 + h3(i, p, 9) * 0.2;
      if (ph > 1) continue;
      spritesN.add(X2 + (h3(i, p, 10) - 0.5) * 0.7, 0.15 + ph * 2.2, Z2 + (h3(i, p, 11) - 0.5) * 0.7, 0.45 + ph * 1.3, 0.9, 0.94, 1, Math.sin(ph * Math.PI) * 0.6, 2, h3(i, p, 12) * 6);
    }
  }
  return { shake: (e.charge ? 0.5 : 0) * (1 - a / 0.4) + (victim >= 0 ? 0.7 * (1 - a / 0.3) : 0.12 * (1 - a / 0.2)), flash: e.charge ? 0.35 * Math.max(0, 1 - a / 0.3) : 0 };
}

// Spear impact: spark and shock ring on a hit, the water zap (its cells light up from the frames), a fizzle at a wall.
function drawSpearHit(e, a, age, k, seed) {
  const s = e._spear;
  let hx = wx(e.x), hy = 0.6, hz = wz(e.y), ux = 0, uz = 1;
  if (s) {
    spearPoint(s, s.stop, spTmp);
    hx = spTmp.x; hy = spTmp.y; hz = spTmp.z;
    const L = Math.hypot(wx(s.x) - wx(s.x0), wz(s.y) - wz(s.y0)) || 1;
    ux = (wx(s.x) - wx(s.x0)) / L; uz = (wz(s.y) - wz(s.y0)) / L;
  }
  const sx = -uz, sz = ux;
  const step = Math.floor(((e.tick + age) / R.TR) * 25);
  if (e.wall) {
    if (a > 0.9) return null;
    if (a < 0.25) {
      const q = 1 - a / 0.25;
      spritesA.add(hx, hy, hz, 0.9 * q + 0.2, 0.7, 0.95, 1, q, 3, 0.4);
      spritesA.add(hx, hy, hz, 0.8 * q + 0.2, 0.35, 0.75, 1, 0.5 * q, 0);
    }
    if (a < 0.45) {
      for (let j = 0; j < 3; j++) {
        if (h3(seed, step, j) > 0.75) continue;
        ribbons.bolt(hx, hy, hz, hx + sx * (h3(seed, step, j + 5) - 0.5) * 1.0 - ux * 0.25, hy + (h3(seed, step, j + 9) - 0.5) * 0.8, hz + sz * (h3(seed, step, j + 5) - 0.5) * 1.0 - uz * 0.25,
          3, 0.1, (seed + step * 7 + j) | 0, 0.03, 0.75, 0.97, 1, 1 - a / 0.45, true);
      }
    }
    for (let j = 0; j < 12; j++) {
      const sp = 1 + h2(seed, j + 20) * 2.2, side = (h2(seed, j + 40) - 0.5) * 2.6, vy = 0.6 + h2(seed, j + 60) * 2.4;
      const vx = -ux * sp + sx * side, vz = -uz * sp + sz * side;
      const yy = hy + vy * a - 4.9 * a * a;
      if (yy < 0 || a > 0.6) continue;
      spritesA.add(hx + vx * a, yy, hz + vz * a, 0.07, 0.85, 0.97, 1, 1 - a / 0.6, 1, 0, 3, vx, vy - 9.8 * a, vz);
    }
    for (let p = 0; p < 2; p++) {
      const ph = a / 0.9;
      spritesN.add(hx - ux * 0.2 + (h2(seed, p) - 0.5) * 0.3, hy + ph * 0.8, hz - uz * 0.2, 0.35 + ph * 0.7, 0.35, 0.36, 0.4, Math.sin(ph * Math.PI) * 0.4, 2, h2(seed, p + 3) * 6);
    }
    return { shake: 0.15 * (1 - a / 0.2) };
  }
  if (a > 3) return null;
  const big = !!e.zap;
  const gy = s ? s.groundY : 0.02;
  const pop = 1 - sat(a / 0.3);
  if (pop > 0) {
    spritesA.add(hx, hy, hz, (big ? 4.4 : 3.0) * (0.45 + 0.55 * easeOut(a / 0.06)), 1, 1, 0.85, pop, 3, 0.3);
    spritesA.add(hx, hy, hz, (big ? 6 : 3.4) * pop + 0.5, 0.55, 0.92, 1, 0.65 * pop, 0);
    boltLight.position.set(hx, hy + 1, hz);
    boltLight.intensity = Math.max(boltLight.intensity, (big ? 55 : 28) * pop);
  }
  if (a < 0.6) {
    const r = 0.5 + (big ? 4.2 : 2.6) * easeOut(a / 0.6);
    decalA.add(hx, gy + 0.02, hz, r, r, 0.7, 0.95, 1, 1 - a / 0.6, 1, 0.08);
  }
  if (big && a > 0.1 && a < 0.8) {
    const r = 0.4 + 3 * easeOut((a - 0.1) / 0.7);
    decalA.add(hx, gy + 0.022, hz, r, r, 1, 0.9, 0.45, 0.8 * (1 - (a - 0.1) / 0.7), 1, 0.06);
  }
  for (let j = 0; j < (big ? 26 : 18); j++) {
    const ang = h2(seed, j) * Math.PI * 2, sp = 1.8 + h2(seed, j + 50) * 3.8, vy = 1 + h2(seed, j + 90) * 3.5;
    const vx = Math.cos(ang) * sp + ux * 1.6, vz = Math.sin(ang) * sp + uz * 1.6;
    const yy = hy + vy * a - 4.9 * a * a;
    if (yy < 0 || a > 0.75) continue;
    spritesA.add(hx + vx * a, yy, hz + vz * a, 0.08, 0.85, 0.97, 1, 1 - a / 0.75, 1, 0, 3, vx, vy - 9.8 * a, vz);
  }
  if (a < 0.5) {
    const n = big ? 7 : 4;
    for (let j = 0; j < n; j++) {
      if (h3(seed, step, j) < 0.3) continue;
      const ang = h3(seed, step, j + 11) * Math.PI * 2, r = 0.6 + h3(seed, step, j + 13) * (big ? 1.8 : 1.0);
      const flat = big;
      ribbons.bolt(hx, flat ? gy + 0.06 : hy, hz, hx + Math.cos(ang) * r, flat ? gy + 0.06 : hy + (h3(seed, step, j + 17) - 0.5) * 0.9, hz + Math.sin(ang) * r,
        4, 0.22, (seed * 3 + step * 11 + j) | 0, 0.05, 0.78, 0.97, 1, 1 - a / 0.5, !flat);
    }
  }
  if (s && s.dip && !big && a < 3) decalN.add(hx, 0.011, hz, 1.1, 1.1, 0.05, 0.05, 0.07, 0.6 * (1 - a / 3), 6, 0, seed % 9);
  const struck = (e.victims || []).length > 0;
  return {
    shake: big ? 1.3 * (1 - a / 0.5) : (struck ? 0.85 : 0.35) * (1 - a / 0.35),
    flash: big ? 0.6 * Math.max(0, 1 - a / 0.3) : struck ? 0.15 * Math.max(0, 1 - a / 0.15) : 0,
  };
}

const FLASH_RED = [1.0, 0.15, 0.1];
const FLASH_ZAP = [0.4, 0.95, 1.0];
const FLASH_ICE = [0.45, 0.78, 1.0];
const FLASH_FIRE = [1.0, 0.45, 0.08];
const FLASH_WET = [0.12, 0.38, 0.75];
function drawPlayers(t, k, sec) {
  const TR = R.TR;
  for (let si = 0; si < R.nSeats; si++) {
    const rig = rigs[si];
    if (!rig) continue;
    const S = R.seats[si];
    const p = R.frames[k].players[si];
    seatPos(si, t, k, posTmp);
    const X = wx(posTmp.x), Z = wz(posTmp.y);
    const cx = Math.round(posTmp.x), cy = Math.round(posTmp.y);
    const cellI = clamp(cy, 0, R.H - 1) * R.W + clamp(cx, 0, R.W - 1);
    const cellCh = R.frames[k].terrain[cellI];
    const onIce = cellCh === '~' && R.hasIce && iceClassOf((R.frames[k].ice || '')[cellI]) === 1; // a frozen lake carries you
    const wading = cellCh === '~' && !onIce ? 1 : 0;
    const baseY = onIce ? LAKE_Y + 0.05 : wading ? -0.17 : cellCh === 'M' ? -0.05 : 0;
    const dead = S.deathTick >= 0 && t >= S.deathTick;
    const deadAge = dead ? (t - S.deathTick) / TR : 0;

    // animation (with a short cross-fade into each new state)
    const A = animState(si, t, k);
    let B = null, w = 1;
    if (t - A.start < FADE_TICKS && A.start > -1e8) {
      const kb = frameIndexOf(R, A.start - 0.01);
      B = animState(si, A.start - 0.01, kb);
      w = smooth((t - A.start) / FADE_TICKS);
    }
    rig.root.position.set(X, baseY, Z);
    rig.root.rotation.set(0, seatYaw(si, t, k), 0);
    const stunned = !(S.deathTick >= 0 && t >= S.deathTick) && p.st - (t - R.ticks[k]) > 0;
    if (stunned) {
      rig.root.position.x += Math.sin(t * 9.1) * 0.035;
      rig.root.position.z += Math.cos(t * 7.3) * 0.025;
    }
    if (dead) rig.root.position.y -= sat((deadAge - 1.2) / 1.5) * 0.35;
    const fall = posTmp.fall, depth = posTmp.depth, over = posTmp.over;
    // thrown by a tornado: tossed up and spun round (a throw into a pit spins on the way down); a tornado throws
    // again before the last toss is over, so running tosses add up
    let toss = 0;
    if (!dead || fall) {
      for (let n = S.throws.length - 1; n >= 0 && t - S.throws[n].tick < 6; n--) {
        const th = S.throws[n], q = (t - th.tick) / 6;
        if (q < 0 || (th.fell && t >= th.fell.climb)) continue;
        rig.root.rotation.y += easeOut(q) * Math.PI * 4;
        if (!th.fell) toss = Math.max(toss, Math.sin(Math.PI * q) * 0.4);
      }
      rig.root.position.y += toss;
    }
    rig.tagY = rig.root.position.y; // what the name tag and the floating numbers hang on
    rig.root.scale.setScalar(1 - 0.4 * depth);
    if (fall) {
      // tumbling over the edge into the dark; the tag stays at the mouth. On the way out it faces where it climbs.
      rig.tagY = baseY - 0.35 * depth;
      rig.root.position.y = baseY - (R.theme.abyss && (fall.dead || t < fall.climb) ? ABYSS_DEPTH : PIT_DEPTH * 1.1) * depth + posTmp.hop + toss * (1 - over);
      if (fall.dead || t < fall.climb) {
        const roll = 0.45 * sat((t - fall.over) / (fall.bottom - fall.over));
        rig.root.quaternion.premultiply(tmpQ.setFromAxisAngle(tmpV.set(fall.dv[1], 0, -fall.dv[0]).normalize(), roll));
      } else {
        const ex = fall.to[0] - fall.pit[0], ez = fall.to[1] - fall.pit[1], c = sat((t - fall.climb) / (fall.end - fall.climb));
        if (ex || ez) rig.root.rotation.y = angleLerp(Math.atan2(ex, ez), seatYaw(si, t, k), smooth((c - 0.7) / 0.3));
      }
    }
    // shoved by a water jet or a gust: the body lags behind the push (head tips away from it), then rights itself
    let push = dead && !fall ? null : pushAt(S, t);
    if (push && push.ml > 0) {
      const d = push.dv || DIR4[push.dir];
      const tilt = 0.5 * Math.sin(Math.PI * sat((t - push.tick) / (push.ml + 3))) * (push.fell ? 1 - sat((t - push.fell.over) / 1.2) : 1);
      rig.root.quaternion.premultiply(tmpQ.setFromAxisAngle(tmpV.set(-d[1], 0, d[0]).normalize(), tilt));
    }
    if (push && push.fell && t >= push.fell.over) push = null; // no wake on the ground past the edge of the pit
    rig.pose(A, B, w, t);

    // look: damage flash, stun flicker, fade-out after a fall
    const hitT = lastAtOrBefore(S.hits, t);
    let flashA = hitT !== null ? Math.max(0, 1 - (t - hitT) / 4) * 0.9 : 0;
    const nk = Math.min(R.frames.length - 1, k + 1);
    const hpNext = R.frames[nk].players[si].hp;
    if (!dead && hpNext < p.hp) flashA = Math.max(flashA, 0.25 + 0.2 * Math.sin(sec * 18));
    let fc = FLASH_RED;
    if (stunned && !fall) { flashA = Math.max(flashA, 0.12 + 0.28 * h2(si, Math.floor(sec * 16))); fc = FLASH_ZAP; }
    const root = dead ? null : rootAt(S, t);
    const sts = dead ? { wet: 0, burn: 0 } : statusAt(si, t, k);
    if (sts.burn > 0 && !stunned) { flashA = Math.max(flashA, 0.5 + 0.2 * Math.sin(sec * 23 + si)); fc = FLASH_FIRE; }
    else if (sts.wet > 0 && flashA < 0.3) { flashA = 0.3; fc = FLASH_WET; }
    if (root && t < root.end && !stunned && !(hitT !== null && t - hitT < 3)) { flashA = Math.max(flashA, 0.22 * sat((t - root.start) / 2)); fc = FLASH_ICE; }
    // (down in a pit the dark swallows the body)
    const opacity = fall ? 1 - smooth((depth - (R.theme.abyss ? 0.72 : 0.5)) / (R.theme.abyss ? 0.28 : 0.5)) : dead ? 1 - sat((deadAge - 1.0) / 1.4) * 0.9 : 1;
    rig.root.visible = opacity > 0.02;
    rig.setLook(Math.round(opacity * 100) / 100, flashA, fc);

    // ground ring in the team colour, facing chevron, blob shadow
    const ringA = fall ? 1 - over : dead ? 0.6 * (1 - sat(deadAge / 2)) : 1;
    const gy = baseY + (wading ? 0.08 : 0.016);
    const c = S.rgb;
    decalN.add(X, gy - 0.004, Z, 0.95, 0.95, 0, 0, 0, 0.32 * ringA, 9);
    decalN.add(X, gy, Z, 1.04, 1.04, c.r * 0.3, c.g * 0.3, c.b * 0.3, 0.9 * ringA, 1, 0.26);
    decalA.add(X, gy + 0.002, Z, 0.98, 0.98, c.r, c.g, c.b, ringA, 1, 0.17);
    decalA.add(X, gy + 0.001, Z, 1.4, 1.4, c.r, c.g, c.b, 0.22 * ringA, 0);
    if (!dead && ringA > 0.5) {
      const yaw = rig.root.rotation.y;
      const dx = Math.sin(yaw), dz = Math.cos(yaw);
      decalA.add(X + dx * 0.6, gy + 0.003, Z + dz * 0.6, 0.24, 0.24, c.r, c.g, c.b, 0.95, 7, 0, 0, Math.atan2(dx, -dz));
    }
    if (wading && !dead) {
      const ph = (sec * 0.8 + si * 0.3) % 1;
      decalA.add(X, LAKE_Y + 0.01, Z, 0.7 + ph * 0.7, 0.7 + ph * 0.7, 0.75, 0.92, 1, 0.5 * (1 - ph), 1, 0.08);
    }

    if (dead || over > 0.5) continue; // nothing to show on a body that is down a pit
    // stunned: sparks around the body and dizzy stars over the head (only the stars after a fall)
    if (stunned) {
      const step = Math.floor(sec * 14);
      for (let n = 0; n < 3; n++) {
        const ang = sec * 4 + n * 2.094;
        spritesA.add(X + Math.cos(ang) * 0.42, baseY + MODEL_HEIGHT + 0.05 + Math.sin(sec * 8 + n) * 0.04, Z + Math.sin(ang) * 0.42, 0.55, 1, 0.85, 0.25, 1, 3, 0);
      }
    }
    if (stunned && !fall) {
      const step = Math.floor(sec * 14);
      const fl = 0.6 + 0.4 * h2(si, step);
      spritesA.add(X, baseY + MODEL_HEIGHT * 0.5, Z, 1.6, 0.3, 0.85, 1, 0.14 * fl, 0);
      decalA.add(X, gy + 0.006, Z, 1.25, 1.25, 0.3, 0.85, 1, 0.8 * fl, 3, 0, si);
      for (let n = 0; n < 5; n++) {
        if (h3(si, step, n) < 0.35) continue;
        const ang = h3(si, step, n + 10) * 6.28, yy = 0.25 + h3(si, step, n + 20) * 0.9;
        const ex = X + Math.cos(ang) * 0.62, ez = Z + Math.sin(ang) * 0.62;
        ribbons.bolt(X + Math.cos(ang) * 0.3, baseY + yy + 0.12, Z + Math.sin(ang) * 0.3, ex, baseY + yy, ez, 3, 0.12, (si * 9973 + step * 7 + n) | 0, 0.05, 0.7, 0.97, 1, 1, true);
        spritesA.add(ex, baseY + yy, ez, 0.25, 0.7, 0.97, 1, 0.8, 0);
      }
    }
    // drawing an element: particles stream from the source into the player
    if (A.clip === 'pickup' && A.el !== undefined && A.el >= 0) {
      const el = EL_KEYS[A.el];
      const src = findSource(A.el, cx, cy, k);
      const rgb = EL_RGB[el];
      // the ring fills with the slot being drawn
      let prog = 0;
      for (const [e2, en] of slotsAt(si, t, k, slotTmp)) if (e2 === A.el) prog = sat(en / R.energyCap);
      decalA.add(X, gy + 0.004, Z, 1.45, 1.45, rgb[0], rgb[1], rgb[2], 0.95, 8, prog);
      if (src) {
        const sx = wx(src[0]), sz = wz(src[1]), sy = src[2];
        const cy2 = baseY + MODEL_HEIGHT * 0.5;
        for (let n = 0; n < 14; n++) {
          const ph = ((sec * 1.5 + n / 14) % 1 + 1) % 1;
          const bend = Math.sin(ph * Math.PI) * 0.55;
          const wob = Math.sin(ph * 9 + n) * 0.08;
          const px = lerp(sx, X, ph) + (h3(si, n, 1) - 0.5) * 0.25 + wob, pz = lerp(sz, Z, ph) + (h3(si, n, 2) - 0.5) * 0.25;
          const py = lerp(sy, cy2, ph) + bend;
          const al = Math.sin(ph * Math.PI) * 0.9 + 0.1;
          if (el === 'water') spritesN.add(px, py, pz, 0.17, rgb[0], rgb[1], rgb[2], al, 4);
          else if (el === 'wind') spritesA.add(px, py, pz, 0.12, rgb[0], rgb[1], rgb[2], al, 1, 0, 5, X - sx, 0, Z - sz);
          else spritesA.add(px, py, pz, el === 'bolt' || el === 'ice' ? 0.26 : 0.3, rgb[0], rgb[1], rgb[2], al, el === 'bolt' || el === 'ice' ? 3 : 0);
        }
        if (el === 'bolt') ribbons.bolt(sx, sy, sz, X, cy2, Z, 6, 0.18, (si * 7919 + Math.floor(sec * 15)) | 0, 0.03, 0.75, 0.97, 1, 0.8, true);
        spritesA.add(X, cy2, Z, 0.9, rgb[0], rgb[1], rgb[2], 0.3 + 0.3 * prog, 0);
      }
    }
    // the element ball in hand during a throw, until release (a spear: a crackling javelin of light)
    if (A.clip === 'throw' && A.cast && t < A.cast.tick) {
      const el = A.cast.el, rgb = EL_RGB[el] || [1, 1, 1];
      // the ball sits at the hand, nudged toward the camera so the body does not hide it
      const hp = tmpV.copy(rig.handPos);
      hp.add(projV.copy(camera.position).sub(hp).normalize().multiplyScalar(0.35));
      const grow = sat((t - A.start) / 2);
      if (A.cast.type === 'rain') {
        spritesN.add(hp.x, hp.y, hp.z, 0.3 * grow, 0.4, 0.7, 1, 0.95, 4);
        spritesN.add(hp.x, hp.y + 0.25, hp.z, 0.6 * grow, 0.45, 0.5, 0.58, 0.6, 2, sec * 2);
      } else if (A.cast.type === 'chain') {
        spritesA.add(hp.x, hp.y, hp.z, 0.6 * grow, 0.85, 0.8, 1, 1, 3, sec * 9);
        spritesA.add(hp.x, hp.y, hp.z, 1.0 * grow, 0.6, 0.5, 1, 0.5, 0);
      } else if (A.cast.type === 'tornado') {
        spritesN.add(hp.x, hp.y, hp.z, 0.5 * grow, 0.85, 0.97, 0.93, 0.6, 2, sec * 6);
        spritesA.add(hp.x, hp.y, hp.z, 0.7 * grow, 0.55, 0.95, 0.8, 0.8, 5);
      } else if (A.cast.type === 'freeze' || A.cast.type === 'freeze_cast') {
        spritesN.add(hp.x, hp.y, hp.z, 0.3 * grow, 0.86, 0.96, 1, 0.95, 4);
        spritesA.add(hp.x, hp.y, hp.z, 0.9 * grow, 0.55, 0.88, 1, 0.55, 0);
        spritesA.add(hp.x, hp.y, hp.z, 0.6 * grow, 0.9, 0.98, 1, 0.9, 3, sec * 5);
      } else if (A.cast.skill === 'spear') {
        const f = clamp((A.cast.charge || 2) / R.spearMax, 0.25, 1);
        const ddx = A.cast.x - p.x, ddz = A.cast.y - p.y, dl = Math.hypot(ddx, ddz) || 1;
        drawJavelin(hp.x, hp.y + 0.15, hp.z, ddx / dl, ddz / dl, 0.5 + 0.6 * f, f, (si * 131 + Math.floor(sec * 25)) | 0, 1);
        decalA.add(X, gy + 0.005, Z, 1.7, 1.7, 1, 0.88, 0.3, 0.9, 8, f);
      } else {
        if (el === 'water') spritesN.add(hp.x, hp.y, hp.z, 0.26 * grow, 0.35, 0.7, 1, 0.95, 4);
        else spritesA.add(hp.x, hp.y, hp.z, (el === 'fire' ? 0.45 : 0.38) * grow, rgb[0], rgb[1], rgb[2], 1, el === 'bolt' ? 3 : 0);
        spritesA.add(hp.x, hp.y, hp.z, 0.8 * grow, rgb[0], rgb[1], rgb[2], 0.5, 0);
      }
    }
    // spear charge: a growing electric glow, crackle and a gauge ring that fills toward spearMax
    const lvl = chargeAt(si, t, k);
    if (lvl >= 0 && !stunned) drawCharge(si, lvl, X, Z, baseY, gy, sec, rig);
    // flame spray from the body along its direction
    const spray = sessionAt(S.sprays, t, 1.4);
    if (spray) drawFlameStream(si, spray, t, X, baseY, Z, sec);
    // shoved: water spray at the feet and a wet streak along the slide
    if (push && push.ml > 0) drawPushWake(si, push, t, X, Z, gy, sec);
    // frozen in place: an ice block around the legs, shattering when the root ends
    if (root) drawRootIce(si, root, t, X, Z, baseY, gy, sec);
    // statuses: dripping wet, on fire, and the moment one turns into the other
    if (R.hasStatus) drawStatus(si, S, t, X, Z, baseY, gy, sec);
  }
}

const slotTmp = [];

// A javelin of light pointing along (dx, dz) centred at (x, y, z): bright core, glow and crackling arcs.
function drawJavelin(x, y, z, dx, dz, len, f, seed, a) {
  const hx = dx * len * 0.5, hz = dz * len * 0.5;
  spritesA.add(x, y, z, 0.55 + 0.6 * f, 0.3, 0.7, 1, 0.5 * a, 0);
  spritesA.add(x, y, z, 0.22 + 0.08 * f, 1, 0.9, 0.45, a, 1, 0, len * 5 + 1, dx, 0, dz);
  spritesA.add(x + hx * 0.3, y, z + hz * 0.3, 0.12, 1, 1, 0.9, a, 1, 0, len * 7 + 1, dx, 0, dz);
  ribbons.bolt(x - hx, y, z - hz, x + hx, y, z + hz, 5, 0.09 + 0.05 * f, seed, 0.04, 0.45, 0.85, 1, 0.95 * a, true);
  if (h2(seed, 3) < 0.7) ribbons.bolt(x + hx * 0.3, y, z + hz * 0.3, x + hx * 0.3 + (h2(seed, 4) - 0.5) * 0.8, y + (h2(seed, 5) - 0.3) * 0.5, z + hz * 0.3 + (h2(seed, 6) - 0.5) * 0.8, 3, 0.08, seed + 7, 0.03, 0.45, 0.85, 1, 0.85 * a, true);
}

function drawCharge(si, lvl, X, Z, baseY, gy, sec, rig) {
  const f = clamp(lvl / R.spearMax, 0, 1);
  const ready = lvl >= 2;
  const step = Math.floor(sec * 18);
  const cy = baseY + MODEL_HEIGHT * 0.55;
  const pulse = 0.85 + 0.15 * Math.sin(sec * (12 + f * 20));
  // a darker pool under the charger so the arcs read on bright tiles, then the gauge: the ring fills one step per level
  decalN.add(X, gy + 0.003, Z, 2.2, 2.2, 0.02, 0.05, 0.16, 0.35 + 0.25 * f, 0);
  decalA.add(X, gy + 0.005, Z, 1.75, 1.75, 1, 0.88, 0.3, ready ? 1 : 0.7, 8, f);
  decalA.add(X, gy + 0.004, Z, 1.3 + 1.5 * f, 1.3 + 1.5 * f, 0.4, 0.85, 1, (0.25 + 0.35 * f) * pulse, 0);
  decalA.add(X, gy + 0.006, Z, 1.1 + 0.5 * f, 1.1 + 0.5 * f, 0.3, 0.85, 1, (0.35 + 0.5 * f) * pulse, 3, 0, si);
  // body glow
  spritesA.add(X, cy, Z, 1.1 + 1.8 * f, 0.45, 0.85, 1, (0.3 + 0.35 * f) * pulse, 0);
  // motes pulled in toward the body
  const motes = 8 + Math.round(f * 14);
  for (let n = 0; n < motes; n++) {
    const ph = ((sec * (1.6 + f * 1.4) + h2(si * 17 + n, 1)) % 1 + 1) % 1;
    const ang = h2(si * 17 + n, 2) * Math.PI * 2 + ph * 1.5;
    const r = (1 - ph) * (0.8 + 0.8 * f);
    const yy = cy + (h2(si * 17 + n, 3) - 0.5) * 0.9 * (1 - ph);
    spritesA.add(X + Math.cos(ang) * r, yy, Z + Math.sin(ang) * r, 0.16 + 0.06 * f, 0.8, 0.97, 1, Math.sin(ph * Math.PI), 1);
  }
  // crackle: more and longer arcs as the charge grows
  const arcs = 2 + Math.round(f * 6);
  for (let n = 0; n < arcs; n++) {
    if (h3(si, step, n) < 0.3) continue;
    const ang = h3(si, step, n + 10) * Math.PI * 2;
    const r0 = 0.2, r1 = 0.55 + 0.7 * f * h3(si, step, n + 30);
    const y0 = baseY + 0.3 + h3(si, step, n + 20) * 0.9;
    ribbons.bolt(X + Math.cos(ang) * r0, y0, Z + Math.sin(ang) * r0, X + Math.cos(ang) * r1, y0 + (h3(si, step, n + 40) - 0.5) * 0.5, Z + Math.sin(ang) * r1,
      3 + Math.round(f * 2), 0.12 + 0.1 * f, (si * 7717 + step * 13 + n) | 0, 0.055 + 0.035 * f, 0.5, 0.88, 1, 1, true);
  }
  // the spear forming beside the body (on the camera side), pointing where the thrower faces
  const yaw = rig.root.rotation.y;
  const dx = Math.sin(yaw), dz = Math.cos(yaw);
  let ssx = -dz, ssz = dx;
  if (ssz < -0.1 || (Math.abs(ssz) <= 0.1 && ssx < 0)) { ssx = -ssx; ssz = -ssz; }
  drawJavelin(X + ssx * 0.42, baseY + MODEL_HEIGHT * 0.72, Z + ssz * 0.42, dx, dz, 0.35 + 0.75 * f, Math.max(0.3, f), (si * 977 + step) | 0, 0.7 + 0.3 * f);
  skillLight(X, cy + 0.3, Z, 0.6, 0.95, 1, (4 + 10 * f) * pulse, 3.5 + 2 * f);
}

// Flame spray: a roaring stream of fire from the chest along its direction, `len` cells long.
function drawFlameStream(si, spray, t, X, baseY, Z, sec) {
  let win = spray.wins[0];
  for (const w of spray.wins) if (w.t0 <= t) win = w;
  const env = smooth((t - spray.start + 0.4) / 0.6) * (1 - smooth((t - spray.end) / 1.4));
  if (env <= 0.01) return;
  const d = DIR4[spray.dir] || DIR4[2], dx = d[0], dz = d[1], sx = -dz, sz = dx;
  const reachFull = Math.max(0.5, win.len + 0.45);
  const reach = reachFull * (0.3 + 0.7 * easeOut((t - spray.start + 0.3) / 0.9));
  const ox = X + dx * 0.36, oz = Z + dz * 0.36, oy = baseY + 0.64;
  // after the spray stops nothing new leaves the mouth: the stream drains outwards
  const cut = sat((t - spray.end) / 1.4);
  const rot = Math.atan2(-dx, dz);
  // ground glow under the stream
  decalA.add(ox + dx * reach * 0.5, 0.025, oz + dz * reach * 0.5, 1.25, reach + 1.0, 1, 0.42, 0.08, 0.6 * env, 0, 0, 0, rot);
  decalN.add(ox + dx * reach * 0.5, 0.012, oz + dz * reach * 0.5, 0.9, reach + 0.4, 0.08, 0.03, 0.02, 0.25 * env, 0, 0, 0, rot);
  // the stream itself: two layers of scrolling fire, a wide licking body and a hot inner jet; once the spray
  // stops its back end leaves the mouth
  const back = cut * reach;
  const lift = 0.35;
  streams.add(ox + dx * back, oy + lift * (back / reach) * 0.5, oz + dz * back, ox + dx * (reach + 0.35), oy + lift, oz + dz * (reach + 0.35),
    0.34, 1.5, 0.75, si * 1.7, env, 0, back);
  streams.add(ox + dx * back, oy + 0.02, oz + dz * back, ox + dx * reach * 0.85, oy + lift * 0.6, oz + dz * reach * 0.85,
    0.2, 0.75, 0.8, si * 1.7 + 4.3, env * 0.95, 0, back);
  // fire body: noisy puffs that leave the mouth, widen, rise and redden
  for (let n = 0; n < 18; n++) {
    const hs = si * 61 + n;
    const ph = ((sec * (2.5 + h2(hs, 3) * 0.9) + h2(hs, 5)) % 1 + 1) % 1;
    if (ph < cut) continue;
    const dist = ph * reach * (0.85 + 0.25 * h2(hs, 7));
    const spread = (h2(hs, 11) - 0.5) * (0.08 + ph * 0.95);
    const lift = ph * 0.15 + ph * ph * 0.5 + (h2(hs, 13) - 0.5) * 0.18 * ph;
    let r = 1, g, b;
    if (ph < 0.3) { g = lerp(0.92, 0.6, ph / 0.3); b = lerp(0.6, 0.14, ph / 0.3); }
    else { const q = (ph - 0.3) / 0.7; r = lerp(1, 0.8, q); g = lerp(0.6, 0.2, q); b = lerp(0.14, 0.03, q); }
    const al = env * Math.min(1, ph * 9) * (1 - ph * ph) * 0.4;
    spritesA.add(ox + dx * dist + sx * spread, oy + lift, oz + dz * dist + sz * spread, 0.26 + ph * 0.9, r, g, b, al, 2, h2(hs, 17) * 6 + Math.floor(sec * 9 + n) * 0.9);
  }
  // hot core: fast streaks along the stream
  for (let n = 0; n < 10; n++) {
    const hs = si * 37 + n;
    const ph = ((sec * 4.2 + h2(hs, 21)) % 1 + 1) % 1;
    if (ph < cut || ph > 0.8) continue;
    const dist = ph * reach;
    const spread = (h2(hs, 23) - 0.5) * 0.25 * ph;
    spritesA.add(ox + dx * dist + sx * spread, oy + ph * 0.2, oz + dz * dist + sz * spread, 0.16, 1, 0.9, 0.55, env * (1 - ph) * 0.9, 1, 0, 4.5, dx, 0, dz);
  }
  // mouth glow
  if (cut < 0.05) {
    spritesA.add(ox, oy, oz, 0.95, 1, 0.72, 0.3, 0.75 * env, 0);
    spritesA.add(ox, oy, oz, 0.42, 1, 0.97, 0.8, 0.9 * env, 0);
  }
  // smoke and embers off the tip
  const tx = ox + dx * reach, tz = oz + dz * reach;
  for (let n = 0; n < 4; n++) {
    const ph = ((sec * 0.9 + h2(si * 5 + n, 31)) % 1 + 1) % 1;
    spritesN.add(tx + sx * (h2(n, 33) - 0.5) * 0.8 + dx * ph * 0.3, oy + 0.4 + ph * 1.6, tz + sz * (h2(n, 35) - 0.5) * 0.8 + dz * ph * 0.3,
      0.6 + ph * 1.1, 0.16, 0.13, 0.12, Math.sin(ph * Math.PI) * 0.42 * env, 2, h2(n, 37) * 6);
  }
  for (let n = 0; n < 8; n++) {
    const ph = ((sec * 1.4 + h2(si * 9 + n, 41)) % 1 + 1) % 1;
    const ex = tx + dx * ph * 0.8 + sx * (h2(n, 43) - 0.5) * 1.4 * ph, ez = tz + dz * ph * 0.8 + sz * (h2(n, 45) - 0.5) * 1.4 * ph;
    spritesA.add(ex, oy + ph * 1.6, ez, 0.07, 1, 0.65, 0.2, (1 - ph) * env, 1, 0, 2.2, 0, 1, 0);
  }
  skillLight(ox + dx * reach * 0.5, oy + 0.4, oz + dz * reach * 0.5, 1, 0.55, 0.18, 9 * env * (0.85 + 0.15 * Math.sin(sec * 23 + si)), 5.5);
}

// A seat shoved by a water jet: spray kicked up at the feet while sliding, a wet streak where it slid.
function drawPushWake(si, push, t, X, Z, gy, sec) {
  const a = (t - push.tick) / R.TR;
  const sliding = t < push.tick + push.ml;
  if (push.kind === 'gust') {
    // blown back: speed lines streaming past and dust kicked up behind
    if (!sliding && t > push.tick + push.ml + 2) return;
    const d = push.dv || DIR4[push.dir], q = sliding ? 1 : 1 - (t - push.tick - push.ml) / 2;
    for (let n = 0; n < 8; n++) {
      const hs = si * 19 + n, ph = ((a * 4 + n / 8) % 1 + 1) % 1;
      spritesA.add(X - d[0] * (ph * 1.4 - 0.4) + -d[1] * (h2(hs, 1) - 0.5) * 0.8, 0.2 + h2(hs, 2) * 1.1, Z - d[1] * (ph * 1.4 - 0.4) + d[0] * (h2(hs, 1) - 0.5) * 0.8,
        0.12, 0.9, 1, 0.95, 0.8 * q * (1 - ph), 1, 0, 8, d[0], 0, d[1]);
    }
    spritesN.add(X - d[0] * 0.3, 0.15 + a * 0.4, Z - d[1] * 0.3, 0.6 + a * 1.5, 0.78, 0.75, 0.68, 0.4 * q, 2, si + a);
    return;
  }
  const fade = 1 - sat((t - push.tick - push.ml) / 4);
  const d = DIR4[push.dir], dx = d[0], dz = d[1], sx = -dz, sz = dx;
  const fx = wx(push.from[0]), fz = wz(push.from[1]);
  const len = Math.hypot(X - fx, Z - fz);
  if (len > 0.05) {
    const rot = Math.atan2(-dx, dz);
    decalA.add((fx + X) / 2, 0.03, (fz + Z) / 2, 0.55, len + 0.6, 0.45, 0.8, 1, 0.45 * fade, 0, 0, 0, rot);
    decalN.add((fx + X) / 2, 0.02, (fz + Z) / 2, 0.6, len + 0.5, 0.05, 0.12, 0.2, 0.3 * fade, 0, 0, 0, rot);
  }
  if (!sliding) return;
  for (let n = 0; n < 14; n++) {
    const ph = ((a * 3 + n / 14) % 1 + 1) % 1;
    const side = (h2(si * 3 + n, 51) - 0.5) * 2;
    const v = 1.6 + h2(n, 53) * 1.6;
    const yy = 0.1 + v * ph * 0.5 - 2.5 * ph * ph * 0.5;
    if (yy < 0) continue;
    spritesN.add(X + dx * 0.25 + sx * side * (0.2 + ph * 0.6), yy, Z + dz * 0.25 + sz * side * (0.2 + ph * 0.6), 0.12, 0.6, 0.85, 1, 0.9 * (1 - ph), 4);
  }
  spritesN.add(X - dx * 0.2, 0.35, Z - dz * 0.2, 0.9, 0.9, 0.96, 1, 0.35, 2, sec * 3);
}

function findSource(el, cx, cy, k) {
  const F = R.frames[k];
  let best = null, bd = 1e9;
  for (let dy = -1; dy <= 1; dy++) for (let dx = -1; dx <= 1; dx++) {
    const x = cx + dx, y = cy + dy;
    if (x < 0 || y < 0 || x >= R.W || y >= R.H) continue;
    const i = y * R.W + x, c = F.terrain[i], f = F.fx[i];
    let ok = false, h = 0.05;
    if (el === 0) { ok = c === 'B' || f === '1' || f === '2' || f === '3'; h = c === 'B' ? 0.75 : 0.4; }
    else if (el === 1) { ok = isWaterCh(c); h = c === '~' ? LAKE_Y : PUDDLE_Y; }
    else if (el === 2) { ok = c === 'P'; h = 1.78; }
    else if (el === 4) { ok = c === 'V'; h = 0.5; }
    else if (el === 3) { ok = c === 'I' || (!!F.ice && iceClassOf(F.ice[i]) > 0); h = c === 'I' ? 1.0 : F.ice && iceClassOf(F.ice[i]) === 2 ? 0.9 : c === '~' ? LAKE_Y + 0.1 : 0.3; }
    const d = dx * dx + dy * dy;
    if (ok && d < bd) { bd = d; best = [x, y, h]; }
  }
  return best;
}

// ---------------------------------------------------------------------------------------------------------------
// HUD update (DOM writes only when something changed)
// ---------------------------------------------------------------------------------------------------------------

// Match the exact terrain frame, including on rewind. Never infer supply from the map.
function updateRingSources(F) {
  const layer = $('ring-sources');
  let n = 0;
  if (Array.isArray(F.ringSources)) for (const row of F.ringSources) {
    if (!Array.isArray(row)) continue;
    const [x, y, kind] = row;
    if ((kind !== 'bolt' && kind !== 'wind') || !Number.isInteger(x) || !Number.isInteger(y) ||
        x < 0 || y < 0 || x >= R.W || y >= R.H || F.terrain[y * R.W + x] !== 'M') continue;
    projV.set(wx(x), 0.07, wz(y)).applyMatrix4(camera.matrixWorldInverse);
    if (-projV.z < camera.near) continue;
    const cellWidth = viewH * 0.5 * camera.projectionMatrix.elements[5] / -projV.z;
    projV.applyMatrix4(camera.projectionMatrix);
    const tag = layer.children[n++] || layer.appendChild(document.createElement('span'));
    if (tag.dataset.kind !== kind) {
      tag.dataset.kind = kind;
      tag.className = 'ring-source ' + kind;
      tag.textContent = kind === 'bolt' ? '雷' : '风';
    }
    const px = (projV.x * 0.5 + 0.5) * viewW, py = (0.5 - projV.y * 0.5) * viewH;
    tag.style.fontSize = clamp(cellWidth * 0.47, 10, 18).toFixed(1) + 'px';
    tag.style.transform = `translate3d(${px.toFixed(1)}px,${py.toFixed(1)}px,0) translate(-50%,-50%)`;
  }
  while (layer.childElementCount > n) layer.lastChild.remove();
}

function updateHud(t, k, u) {
  const TR = R.TR;
  const sec = t / TR;
  const F = R.frames[k];
  const nk = Math.min(R.frames.length - 1, k + 1);
  const Nf = R.frames[nk];
  setText($('clock'), hud, 'clock', fmtClock(Math.min(sec, R.endTick / TR)));
  setText($('t-cur'), hud, 'tcur', fmtClock(Math.min(sec, R.endTick / TR), false));

  // opening card
  const cardA = 1 - smooth((sec - R.cardEnd) / 0.5 + 1);
  if (hud.cardA !== cardA) {
    hud.cardA = cardA;
    $('opening').hidden = cardA <= 0;
    $('opening').style.opacity = cardA.toFixed(3);
  }
  if (cardA > 0) {
    const half = projV.set(R.W / 2, 0, 0).project(camera).x - projV.set(0, 0, 0).project(camera).x; // sized by the board
    $('opening').style.fontSize = `${clamp(half * viewW * 0.033, 9, 40).toFixed(2)}px`;
    $('opening').style.transform = `translate(-50%, -50%) translate(${((projV.x * 0.5 + 0.5) * viewW).toFixed(1)}px, ${((-projV.y * 0.5 + 0.5) * viewH).toFixed(1)}px) scale(${(1.05 - 0.05 * easeOut(sec / 0.6)).toFixed(4)})`;
  }

  // ring status
  let ringHtml = '', hot = false;
  if (F.ringNext >= 0) {
    const left = Math.max(0, (F.ringNext - t) / TR);
    if (t < R.ringStart) ringHtml = `熔岩圈 <b>${left.toFixed(1)}s</b> 后从最外圈开始`;
    else ringHtml = `熔岩圈第 ${F.ring + 1} 圈 · <b>${left.toFixed(1)}s</b> 后`;
    hot = left < 3;
  } else ringHtml = '熔岩圈已收到底';
  if (F.orb) ringHtml += ' · <em>宝珠在场</em>';
  else if (F.orbNext >= t && F.orbNext < R.endTick) ringHtml += ` · 宝珠 <em>${((F.orbNext - t) / TR).toFixed(0)}s</em>`;
  if (hud.ring !== ringHtml) { hud.ring = ringHtml; $('ring-status').innerHTML = ringHtml; }
  if (hud.ringHot !== hot) { hud.ringHot = hot; $('ring-status').classList.toggle('hot', hot); }

  // seat cards
  const placeOf = {};
  for (const e of R.teamOut) if (e.tick <= t) placeOf[e.team] = e.place;
  const ended = R.endEv && t >= R.endEv.tick;
  hud.teams.forEach((H, team) => {
    const members = R.seats.filter((S) => S.team === team);
    const up = members.filter((S) => S.deathTick < 0 || t < S.deathTick).length;
    const place = ended ? R.endEv.ranks.indexOf(team) + 1 : placeOf[team];
    setText(H.state, H.cache, 'st', place === 1 ? '胜利' : place ? `第 ${place} 名` : `存活 ${up}/${members.length}`);
    setText(H.kills, H.cache, 'k', String(members.reduce((n, S) => n + F.players[S.seat].k, 0)));
    if (H.cache.out !== !up) { H.cache.out = !up; H.el.classList.toggle('dead', !up); }
  });
  for (let si = 0; si < R.nSeats; si++) {
    const H = hud.seats[si], c = H.cache;
    const p = F.players[si], q = Nf.players[si];
    const hp = hpAt(si, t, k, u);
    const frac = Math.min(1, hp / R.maxHp), over = sat(hp / R.maxHp - 1).toFixed(3);
    const fw = frac.toFixed(3);
    if (c.over !== over) { c.over = over; H.hp.style.setProperty('--over', over); }
    if (c.fw !== fw) { c.fw = fw; H.hpFill.style.transform = `scaleX(${fw})`; H.hp.classList.toggle('low', frac < 0.35); }
    const ghost = Math.min(1, Math.max(hp, p.hp) / R.maxHp);
    const gw = ghost.toFixed(3);
    if (c.gw !== gw) { c.gw = gw; H.hpGhost.style.transform = `scaleX(${gw})`; }
    setText(H.hpNum, c, 'hp', String(Math.round(hp)));
    setText(H.kills, c, 'k', String(p.k));
    const S = R.seats[si];
    const dead = S.deathTick >= 0 && t >= S.deathTick;
    // element slots in slot order (the last one is the most recently drawn), the one being drawn highlighted
    const sl = dead ? [] : slotsAt(si, t, k, slotTmp);
    const drawing = dead ? -1 : (sessionAt(S.draws, t) || { el: -1 }).el;
    // a swap in the last 1.5 s: the new element's slot shows the element it pushed out, struck through
    let swap = null;
    for (let n = S.swaps.length - 1; n >= 0; n--) { const e = S.swaps[n]; if (e.tick <= t) { if (t - e.tick < 15) swap = e; break; } }
    for (let i = 0; i < H.slots.length; i++) {
      const D = H.slots[i], key = 's' + i;
      const el = i < sl.length ? sl[i][0] : -1;
      const en = i < sl.length ? sl[i][1] : 0;
      const name = EL_KEYS[el] || '';
      const swapped = !!(swap && name && swap.el === name);
      const cls = name ? `slot ${name}${drawing === el ? ' drawing' : ''}${en < 0.5 ? ' low' : ''}${swapped ? ` swapped lost-${swap.lost}` : ''}` : 'slot empty';
      if (c[key + 'c'] !== cls) {
        c[key + 'c'] = cls; D.el.className = cls; D.icon.textContent = name ? EL_CN[name] : '';
        D.lost.textContent = swapped ? EL_CN[swap.lost] || '' : '';
      }
      const lo = swapped ? (1 - sat((t - swap.tick - 10) / 5)).toFixed(2) : '0';
      if (c[key + 'o'] !== lo) { c[key + 'o'] = lo; D.lost.style.opacity = lo; }
      const fw = name ? sat(en / R.energyCap).toFixed(3) : '0';
      if (c[key + 'w'] !== fw) { c[key + 'w'] = fw; D.fill.style.transform = `scaleX(${fw})`; }
      setText(D.num, c, key + 'n', name ? String(Math.round(en)) : '');
    }
    let st = '', cls = '', stHtml = null;
    const rank = ended && R.endEv.ranks && !(dead && R.teamSize > 1) ? R.endEv.ranks.indexOf(S.team) + 1 : 0; // a team's place is on its own line
    const lvl = dead ? -1 : chargeAt(si, t, k);
    if (rank === 1) { st = '胜利'; cls = 'win'; }
    else if (rank > 1) { st = `第 ${rank} 名`; cls = 'dead'; }
    else if (dead) { st = placeOf[S.team] && R.teamSize <= 1 ? `第 ${placeOf[S.team]} 名` : '倒下'; cls = 'dead'; }
    else if (fallAt(S, t)) { st = R.isVoid ? '坠落' : '坠坑'; cls = 'fall'; }
    else if (p.st > 0) { st = p.pa > 0 ? '麻痹' : '眩晕'; cls = 'stun'; }
    else if (rootedAt(S, t)) { st = '冻住'; cls = 'ice'; }
    else if (lvl >= 0) {
      // spear charge: one pip per level up to spearMax
      const n = Math.floor(lvl + 1e-6);
      st = `雷枪 ${n}`; cls = `spear${n >= 2 ? ' ready' : ''}`;
      stHtml = `<b>雷枪</b>${Array.from({ length: R.spearMax }, (_, i) => `<i${i < n ? ' class="on"' : ''}></i>`).join('')}`;
    }
    else if (drawing >= 0) { st = `取${EL_CN[EL_KEYS[drawing]]}中`; }
    else if (sessionAt(S.sprays, t)) { st = '喷火'; cls = 'flame'; }
    else if (p.pas > 0) { st = '免麻痹'; }
    else if (tornadoProtected(si, t, k)) { st = '龙卷免推'; }
    if (c.st !== st) {
      c.st = st;
      if (stHtml !== null) H.state.innerHTML = stHtml; else H.state.textContent = st;
      H.state.className = `seat-state ${cls}`;
      H.el.classList.toggle('has-state', !!st);
    }
    if (c.dead !== dead) { c.dead = dead; H.el.classList.toggle('dead', dead); }
  }

  updateChat(t);
  // overhead labels; when two tags would overlap, the one further back moves up
  const showLabels = state.labels !== false;
  const placed = hud.placed || (hud.placed = []);
  placed.length = 0;
  const order = hud.labelOrder || (hud.labelOrder = []);
  order.length = 0;
  for (let si = 0; si < R.nSeats; si++) {
    const rig = rigs[si];
    if (!rig) continue;
    projV.set(rig.root.position.x, rig.tagY + MODEL_HEIGHT + 0.22, rig.root.position.z).project(camera);
    const L = hud.labels[si];
    L.px = (projV.x * 0.5 + 0.5) * viewW; L.py = (-projV.y * 0.5 + 0.5) * viewH;
    order.push(si);
  }
  order.sort((a, b) => hud.labels[b].py - hud.labels[a].py || a - b);
  for (const si of order) {
    const L = hud.labels[si];
    // width estimated from the text (not measured), so tag placement depends only on t
    const p0 = R.frames[state.k].players[si];
    L.w = Math.max(17 * R.slots + 6, labelWidth(R.seats[si].label) + (p0.st > 0 || p0.pas > 0 || p0.ch >= 0 || p0.cg >= 0 || sessionAt(R.seats[si].draws, t) || tornadoProtected(si, t, k) ? 22 : 0));
    L.h = 38;
    const S = R.seats[si];
    if (hud.chat) updateBubble(L, S, si, t);
    if (S.deathTick >= 0 && t >= S.deathTick + 2.5 * TR) continue;
    let py = L.py;
    for (let pass = 0; pass < 4; pass++) {
      let moved = false;
      for (const o of placed) {
        if (Math.abs(o.x - L.px) < (o.w + L.w) / 2 + 2 && py > o.y - o.h && py - L.h < o.y) { py = o.y - o.h; moved = true; }
      }
      if (!moved) break;
    }
    L.py = py;
    placed.push({ x: L.px, y: py, w: L.w, h: L.h });
  }
  for (let si = 0; si < R.nSeats; si++) {
    const L = hud.labels[si], c = L.cache;
    const rig = rigs[si];
    const S = R.seats[si];
    if (!rig || !showLabels) continue;
    const dead = S.deathTick >= 0 && t >= S.deathTick;
    const deadAge = dead ? (t - S.deathTick) / TR : 0;
    const op = dead ? Math.max(0, 1 - deadAge / 2.5) : 1;
    const px = L.px, py = L.py;
    const tr = `translate3d(${px.toFixed(1)}px, ${py.toFixed(1)}px, 0) translate(-50%, -100%)`;
    if (c.tr !== tr) { c.tr = tr; L.el.style.transform = tr; }
    const ops = op.toFixed(2);
    if (c.op !== ops) { c.op = ops; L.el.style.opacity = ops; }
    const p = F.players[si], q = Nf.players[si];
    const full = hpAt(si, t, k, u) / R.maxHp, hp = Math.min(1, full), over = sat(full - 1).toFixed(3);
    const hw = hp.toFixed(3);
    if (c.over !== over) { c.over = over; L.bar.parentElement.style.setProperty('--over', over); }
    if (c.hw !== hw) { c.hw = hw; L.bar.style.transform = `scaleX(${hw})`; L.el.classList.toggle('low', hp < 0.35); }
    let stt = '', scls = 'st';
    const lvl = dead ? -1 : chargeAt(si, t, k);
    if (dead) stt = '';
    else if (fallAt(S, t)) { stt = R.isVoid ? '坠' : '坑'; scls = 'st fall'; }
    else if (p.st > 0) { stt = p.pa > 0 ? '麻' : '晕'; scls = 'st stun'; }
    else if (rootedAt(S, t)) { stt = '冻'; scls = 'st ice'; }
    else if (lvl >= 0) { stt = '蓄' + Math.floor(lvl + 1e-6); scls = 'st charge'; }
    else {
      const dr = sessionAt(S.draws, t);
      if (dr && EL_KEYS[dr.el]) { stt = '取' + EL_CN[EL_KEYS[dr.el]]; scls = `st draw-${EL_KEYS[dr.el]}`; }
      else if (p.pas > 0) { stt = '免麻'; scls = 'st charge'; }
      else if (tornadoProtected(si, t, k)) { stt = '免甩'; scls = 'st wind'; }
    }
    if (c.stt !== stt || c.scls !== scls) { c.stt = stt; c.scls = scls; L.st.textContent = stt; L.st.className = scls; }
    if (c.dead !== dead) { c.dead = dead; L.el.classList.toggle('dead', dead); }
    // element orbs: the slots in order, each filled from the bottom with energy / energyCap; the one being drawn
    // glows, and a slot that just swapped pops and flashes
    if (!dead) {
      const sl = slotsAt(si, t, k, slotTmp);
      const drawing = (sessionAt(S.draws, t) || { el: -1 }).el;
      let swap = null;
      for (let n = S.swaps.length - 1; n >= 0; n--) { const e = S.swaps[n]; if (e.tick <= t) { if (t - e.tick < 6) swap = e; break; } }
      for (let i = 0; i < L.orbs.length; i++) {
        const O = L.orbs[i], key = 'o' + i;
        const el = i < sl.length ? sl[i][0] : -1, name = EL_KEYS[el] || '';
        const en = i < sl.length ? sl[i][1] : 0;
        const cls = name ? `orb ${name}${drawing === el ? ' drawing' : ''}${en >= R.energyCap - 0.01 ? ' full' : ''}` : 'orb empty';
        if (c[key + 'c'] !== cls) { c[key + 'c'] = cls; O.el.className = cls; O.txt.textContent = name ? EL_CN[name] : ''; }
        const f = name ? sat(en / R.energyCap).toFixed(3) : '0';
        if (c[key + 'f'] !== f) { c[key + 'f'] = f; O.fill.style.transform = `scaleY(${f})`; }
        const pop = swap && name && swap.el === name ? (1 - sat((t - swap.tick) / 6)).toFixed(2) : '0';
        if (c[key + 'p'] !== pop) { c[key + 'p'] = pop; O.el.style.setProperty('--pop', pop); }
      }
      // status badges with a ring counting down what is left
      if (R.hasStatus) {
        const st = statusAt(si, t, k);
        for (const [B, v, key] of [[L.wetB, st.wet, 'sw'], [L.burnB, st.burn, 'sb'], [L.safeB, safeAt(si, t, k), 'sp']]) {
          const on = v > 0;
          if (c[key] !== on) { c[key] = on; B.hidden = !on; }
          const pv = v.toFixed(2);
          if (on && c[key + 'v'] !== pv) { c[key + 'v'] = pv; B.style.setProperty('--p', pv); }
        }
      }
    }
  }

  // tower hp bars (only once a tower is damaged and while it stands)
  for (const T2 of hud.towerTags || []) {
    const tw = T2.tw, c = T2.cache;
    const col = R.collapses.get(tw.i);
    const show = showLabels && tw.pivot.visible && !(col && t >= col.tick - FALL_LEAD) && tw.hp !== undefined && tw.hp < R.towerHp - 0.5;
    if (c.show !== show) { c.show = show; T2.el.style.display = show ? '' : 'none'; }
    if (!show) continue;
    projV.set(tw.X, 3.0, tw.Z).project(camera);
    const tr = `translate3d(${((projV.x * 0.5 + 0.5) * viewW).toFixed(1)}px, ${((-projV.y * 0.5 + 0.5) * viewH).toFixed(1)}px, 0) translate(-50%, -100%)`;
    if (c.tr !== tr) { c.tr = tr; T2.el.style.transform = tr; }
    const f = sat(tw.hp / R.towerHp);
    const fw = f.toFixed(3);
    if (c.fw !== fw) { c.fw = fw; T2.fill.style.transform = `scaleX(${fw})`; T2.el.classList.toggle('low', f < 0.35); }
  }

  // wind meters: the time a tornado has left; a gust's cut stays as a pale stretch for a moment, with the seconds
  // it took (or a steer added) next to the bar
  const meters = showLabels ? hud.twisters || [] : [];
  (hud.windTags || []).forEach((T3, n) => {
    const m = meters[n], c = T3.cache;
    if (c.show !== !!m) { c.show = !!m; T3.el.style.display = m ? '' : 'none'; }
    if (!m) return;
    const S = R.seats[m.info.o];
    projV.set(m.X, 2.75, m.Z).project(camera);
    const px = (projV.x * 0.5 + 0.5) * viewW;
    let py = (-projV.y * 0.5 + 0.5) * viewH;
    for (let pass = 0; pass < 3; pass++) for (const o of placed) if (Math.abs(o.x - px) < (o.w + 78) / 2 && py > o.y - 45 && py - 18 < o.y) py = o.y - 47; // clear of the name tags
    const tr = `translate3d(${px.toFixed(1)}px, ${py.toFixed(1)}px, 0) translate(-50%, -100%)`;
    if (c.tr !== tr) { c.tr = tr; T3.el.style.transform = tr; }
    if (c.team !== S.color) { c.team = S.color; T3.el.style.setProperty('--team', S.color); }
    let ch = null;
    for (const x of m.info.changes) if (x.tick <= t && t < x.tick + 12) ch = x;
    const f = sat(m.left / R.tornadoTicks), age = ch ? t - ch.tick : 0;
    const gf = ch && ch.d < 0 ? Math.max(f, sat((m.left - ch.d * (1 - easeOut((age - 4) / 5)) * (age < 1.6 ? easeOut(age / 1.6) : 1)) / R.tornadoTicks)) : f;
    const fw = f.toFixed(3), gw = gf.toFixed(3), op = m.a.toFixed(2);
    if (c.fw !== fw) { c.fw = fw; T3.fill.style.transform = `scaleX(${fw})`; }
    if (c.gw !== gw) { c.gw = gw; T3.ghost.style.transform = `scaleX(${gw})`; }
    if (c.op !== op) { c.op = op; T3.el.style.opacity = op; }
    const cls = `wtag${f < 0.25 ? ' low' : ''}${ch ? (ch.d < 0 ? ' cut' : ' fed') : ''}`;
    if (c.cls !== cls) { c.cls = cls; T3.el.className = cls; }
    setText(T3.note, c, 'note', ch ? `${ch.d < 0 ? '−' : '+'}${+(Math.abs(ch.d) / TR).toFixed(1)}秒` : '');
  });

  // floating damage numbers / KO
  let fi = 0;
  if (showLabels) {
    const lo = lowerBound(R.floaterTicks, t - 18);
    for (let n = lo; n < R.floaters.length && fi < hud.floaters.length; n++) {
      const f = R.floaters[n];
      if (f.tick > t) break;
      const life = f.life || 10;
      const age = t - f.tick;
      if (age > life) continue;
      const rig = f.at ? null : rigs[f.seat];
      if (!rig && !f.at) continue;
      const H = hud.floaters[fi++];
      const rise = easeOut(age / life) * 0.55;
      if (rig) projV.set(rig.root.position.x, rig.tagY + MODEL_HEIGHT + 0.22 + rise, rig.root.position.z).project(camera);
      else projV.set(wx(f.at[0]), f.at[2] + rise, wz(f.at[1])).project(camera); // over a cell (a tornado that ended there)
      const px = (projV.x * 0.5 + 0.5) * viewW + (rig ? 34 : 0), py = (-projV.y * 0.5 + 0.5) * viewH - (rig ? 42 : 0) + (f.dy || 0); // above the element orbs
      const key = `${f.text}|${f.cls}`;
      if (H.key !== key) { H.key = key; H.el.textContent = f.text; H.el.className = `floater ${f.cls}`; }
      const sc = 0.8 + 0.4 * (1 - sat(age / 3));
      H.el.style.transform = `translate3d(${px.toFixed(1)}px, ${py.toFixed(1)}px, 0) translate(-50%, -100%) scale(${sc.toFixed(2)})`;
      H.el.style.opacity = (1 - sat((age - life * 0.6) / (life * 0.4))).toFixed(2);
    }
  }
  for (; fi < hud.floaters.length; fi++) {
    const H = hud.floaters[fi];
    if (H.key !== '') { H.key = ''; H.el.style.transform = 'translate3d(-9999px,0,0)'; }
  }

  // event feed: newest first, last 7 up to now
  const lastIdx = lowerBound(R.feedTicks, t);
  const firstIdx = Math.max(0, lastIdx - 5);
  const feedKey = `${firstIdx}-${lastIdx}`;
  if (hud.lastFeedKey !== feedKey) {
    hud.lastFeedKey = feedKey;
    const items = R.feed.slice(firstIdx, lastIdx).reverse();
    $('feed').innerHTML = items.map((f) => `<div class="feed-item ${f.kind}"><span class="ic ${f.kind}">${f.icon}</span><span>${f.html}</span><time>${fmtClock(f.tick / TR, false)}</time></div>`).join('');
    hud.feedEls = [...$('feed').children];
    hud.feedItems = items;
  }
  if (hud.feedEls) {
    hud.feedEls.forEach((el, i) => {
      const age = (t - hud.feedItems[i].tick) / TR;
      const op = (i === 0 ? 1 : 0.92 - i * 0.08) * (age > 12 ? 0.6 : 1);
      const s = op.toFixed(2);
      if (el.dataset.op !== s) { el.dataset.op = s; el.style.opacity = s; }
    });
  }

  // banner: ring layers and big zaps
  let banner = '', bop = 0, bcls = '';
  const recent = lowerBound(R.evTicks, t);
  for (const c of R.kindChanges) {
    const age = (t - c.tick) / TR;
    if (c.to !== 'fire' || age < 0 || age > 2.2) continue;
    banner = `火龙卷！<small>${esc(R.seats[c.o] ? R.seats[c.o].label : '')} 的龙卷风吸进了火</small>`;
    bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'fire';
  }
  for (let n = recent - 1; n >= 0 && !banner; n--) {
    const e = R.events[n];
    const age = (t - e.tick) / TR;
    if (age > 2.2) break;
    if (e.type === 'collapse') {
      const v = (e.victims || []).map((x) => R.seats[x] ? esc(R.seats[x].label) : '').filter(Boolean);
      banner = `塔倒了！<small>${towerName(R, e.x, e.y)}${v.length ? `砸中 ${v.join('、')}` : '倒向' + ({ N: '北', E: '东', S: '南', W: '西' }[e.dir] || '')}</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = e.burning ? 'fire' : ''; break;
    }
    if (e.type === 'fall') {
      const L = (i) => (R.seats[i] ? esc(R.seats[i].label) : '');
      const how = { jet: '的水枪推进', waterball: '的水球震进', gust: '的风压吹进', tornado: '的龙卷风甩进' }[e.how] || '推进';
      banner = `${R.isVoid ? '坠入虚空' : '坠坑'}！<small>${L(e.seat)} 被${e.by === e.seat || e.by === null || e.by === undefined ? '自己' : ` ${L(e.by)} `}${how}${R.pit}（-${e.damage}）</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'pit'; break;
    }
    if (e.type === 'storm') {
      banner = `雷暴龙卷！<small>${esc(R.seats[e.seat] ? R.seats[e.seat].label : '')} 的落雷劈进了龙卷风</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'zap'; break;
    }
    if (e.type === 'orb' && e.tick === R.orbs[0].from) { banner = '宝珠出现！<small>场地正中，先到先得</small>'; bop = age < 0.25 ? age / 0.25 : 1 - sat((age - 1.3) / 0.7); bcls = 'orb'; break; }
    if (e.type === 'ring') { banner = `熔岩圈 第 ${e.layer + 1} 圈<small>${ringSupplyNote(e.sources) || '边缘一圈变成熔岩'}</small>`; bop = age < 0.25 ? age / 0.25 : 1 - sat((age - 1.5) / 0.7); bcls = ''; break; }
    if ((e.type === 'freeze' || e.type === 'ice_blast') && e.victims && e.victims.length >= 2) {
      banner = `冰封！<small>${esc(R.seats[e.seat] ? R.seats[e.seat].label : '')} 一下冻住 ${e.victims.length} 人</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'ice'; break;
    }
    if (e.type === 'jet' && e.charge && ((e.victim !== null && e.victim !== undefined) || (e.zapped || []).length)) {
      const hit = [e.victim, ...(e.zapped || [])].filter((i) => R.seats[i]).map((i) => esc(R.seats[i].label)).join('、');
      banner = `雷水柱！<small>${esc(R.seats[e.seat] ? R.seats[e.seat].label : '')} 把蓄好的雷灌进水枪，打中 ${hit}</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'zap'; break;
    }
    if ((e.type === 'zap' || (e.type === 'spear_hit' && e.zap)) && e.victims && e.victims.length >= 2) {
      const what = e.type === 'zap' ? '落雷' : '雷枪';
      banner = `湖面导电！<small>${esc(R.seats[e.seat] ? R.seats[e.seat].label : '')} 的${what}电到 ${e.victims.length} 人${e._kos ? `，${e._kos} 人倒下` : ''}</small>`;
      bop = age < 0.15 ? age / 0.15 : 1 - sat((age - 1.4) / 0.8); bcls = 'zap'; break;
    }
  }
  if (hud.banner !== banner) { hud.banner = banner; $('banner').innerHTML = banner; $('banner').className = `banner ${bcls}`; }
  const bo = bop.toFixed(2);
  if (hud.bop !== bo) { hud.bop = bo; $('banner').style.opacity = bo; }

  // result card at the end
  const showResult = R.endEv && t >= R.endEv.tick + 8;
  if (hud.result !== showResult) {
    hud.result = showResult;
    $('result').hidden = !showResult;
    $('feed').style.visibility = showResult ? 'hidden' : '';
    if (showResult) $('result').innerHTML = resultHtml();
  }
  if (showResult) { const o = sat((t - R.endEv.tick - 8) / 8).toFixed(2); if (hud.rop !== o) { hud.rop = o; $('result').style.opacity = o; } }

  // transport
  const pr = (t / R.tEnd);
  const prs = pr.toFixed(4);
  if (hud.pr !== prs) {
    hud.pr = prs;
    $('progress').style.width = `${(pr * 100).toFixed(2)}%`;
    if (!hud.dragging) $('seek').value = String(pr);
    for (const m of hud.markers) { const past = m.tick <= t; if (m.past !== past) { m.past = past; m.el.classList.toggle('past', past); } }
  }
}

function resultHtml() {
  const e = R.endEv;
  const stats = Array.isArray(e.players) ? e.players : null;
  const rank = {};
  (e.ranks || []).forEach((team, i) => { rank[team] = i + 1; });
  const rows = R.seats.slice().sort((a, b) => ((rank[a.team] || 99) - (rank[b.team] || 99)) || (a.seat - b.seat));
  const winTeam = (e.ranks || [])[0];
  const reason = { last_team: '最后存活', all_out: '全员倒下', time: '时间到' }[e.reason] || e.reason || '';
  const title = e.reason === 'all_out' && !(e.alive || []).some(Boolean) ? '同归于尽'
    : `<b style="color:${R.teamColors[winTeam]}">${teamName(R, winTeam).replace(/<[^>]+>/g, '')}</b> 获胜`;
  const total = (team, key) => (stats || []).reduce((n, x) => n + (R.seats[x.seat].team === team ? Number(x[key]) : 0), 0);
  const body = rows.map((s, i) => {
    const st = stats ? stats.find((x) => x.seat === s.seat) : null;
    const head = R.teamSize > 1 && (!i || rows[i - 1].team !== s.team) // a team's own line over its members
      ? `<tr class="team${s.team === winTeam ? ' top' : ''}"><td>#${rank[s.team] || '-'}</td><td class="nm" style="--team:${s.color}"><i></i>${esc(R.teamNames[s.team])}</td>
      <td>${total(s.team, 'kills')}</td><td>${total(s.team, 'dealt')}</td><td>${total(s.team, 'taken')}</td><td>${total(s.team, 'team_dmg')}</td><td>${total(s.team, 'alive')} 人存活</td></tr>` : '';
    return `${head}<tr class="${s.team === winTeam ? 'top' : ''}"><td>${R.teamSize > 1 ? '' : `#${rank[s.team] || '-'}`}</td><td class="nm" style="--team:${s.color}">${R.teamSize > 1 ? '' : '<i></i>'}${esc(s.full)}</td>
      <td>${st ? st.kills : R.frames[R.frames.length - 1].players[s.seat].k}</td><td>${st ? st.dealt : '-'}</td><td>${st ? st.taken : '-'}</td>${R.teamSize > 1 ? `<td>${st ? st.team_dmg : '-'}</td>` : ''}<td>${st ? (st.alive ? st.hp : '倒下') : '-'}</td></tr>`;
  }).join('');
  return `<h2>${title}</h2><p class="sub">${reason} · ${fmtClock(e.tick / R.TR)}</p>
    <table><thead><tr><th>名次</th><th>选手</th><th>击杀</th><th>伤害</th><th>承伤</th>${R.teamSize > 1 ? '<th title="对队友造成的伤害">误伤队友</th>' : ''}<th>剩余血量</th></tr></thead><tbody>${body}</tbody></table>`;
}

// ---------------------------------------------------------------------------------------------------------------
// Camera framing
// ---------------------------------------------------------------------------------------------------------------

const CAM_DIR = new THREE.Vector3(0, 1.0, 0.84).normalize();
function safeRect() {
  const ui = state.ui;
  const narrow = viewW < 760;
  if (!ui) return { l: 16, r: 16, t: 16, b: 16 };
  if (narrow) return { l: 8, r: 8, t: 60, b: Math.min(viewH * 0.4, 260) };
  const css = getComputedStyle(document.documentElement);
  const rw = parseFloat(css.getPropertyValue('--right-w')) || 290;
  // Reserve the larger HD chat corner from the start to avoid moving the camera on open.
  const feedHeight = hud.chat && viewW >= 1540 && viewH >= 900 ? 0.34 * viewH : 5 * 44;
  return { l: (parseFloat(css.getPropertyValue('--left-w')) || 236) + 22, r: 22, t: 70, b: 92, feedLeft: viewW - rw - 22, feedBottom: 72 + feedHeight };
}
function fitCamera() {
  if (!R) return;
  const sr = safeRect();
  const hx = R.W / 2 + 0.6, hz = R.H / 2 + 0.6;
  // board outline (corners and points along the edges, top and bottom), so the edges also stay clear of the feed
  const pts = [];
  for (let i = 0; i <= 8; i++) {
    const fx = -hx + (2 * hx * i) / 8, fz = -hz + (2 * hz * i) / 8;
    for (const yy of [-0.45, 1.0]) {
      pts.push(new THREE.Vector3(-hx, yy, fz), new THREE.Vector3(hx, yy, fz), new THREE.Vector3(fx, yy, -hz), new THREE.Vector3(fx, yy, hz));
    }
  }
  if (Math.max(R.W, R.H) <= 12) for (const yy of [1.8]) for (const [x2, z2] of [[-hx, -hz], [hx, -hz], [-hx, hz], [hx, hz]]) pts.push(new THREE.Vector3(x2 * 0.8, yy, z2 * 0.8)); // keep tall things in view on small maps
  const v = new THREE.Vector3();
  const proj = () => {
    camera.updateMatrixWorld(); camera.updateProjectionMatrix();
    return pts.map((p) => { v.copy(p).project(camera); return [(v.x * 0.5 + 0.5) * viewW, (-v.y * 0.5 + 0.5) * viewH]; });
  };
  // Where the projected board should go: centred in the safe rect, but shifted left if its far corner would
  // otherwise sit under the event feed. Returns the screen shift, or null when the board does not fit.
  const placement = (sp) => {
    let minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const [x, y] of sp) { minX = Math.min(minX, x); maxX = Math.max(maxX, x); minY = Math.min(minY, y); maxY = Math.max(maxY, y); }
    if (maxX - minX > viewW - sr.l - sr.r || maxY - minY > viewH - sr.t - sr.b) return null;
    const dy = (sr.t + (viewH - sr.b)) / 2 - (minY + maxY) / 2;
    let dx = (sr.l + (viewW - sr.r)) / 2 - (minX + maxX) / 2;
    if (sr.feedLeft) {
      let topMax = -1e9;
      for (const [x, y] of sp) if (y + dy < sr.feedBottom) topMax = Math.max(topMax, x);
      if (topMax > -1e9) dx = Math.min(dx, sr.feedLeft - topMax);
      if (minX + dx < sr.l - 0.5) return null;
    }
    return { dx, dy };
  };
  const target = new THREE.Vector3(0, 0, 0);
  const place = (d) => { camera.position.copy(target).addScaledVector(CAM_DIR, d); camera.lookAt(target); };
  let lo = 8, hi = 140;
  for (let it = 0; it < 32; it++) {
    const d = (lo + hi) / 2;
    place(d);
    if (placement(proj())) hi = d; else lo = d;
  }
  place(hi);
  // pan in screen space to the chosen placement (a few passes, perspective makes one pass inexact)
  const right = new THREE.Vector3(), up = new THREE.Vector3();
  for (let it = 0; it < 4; it++) {
    const pl = placement(proj()) || { dx: 0, dy: 0 };
    const worldPerPx = (2 * hi * Math.tan(THREE.MathUtils.degToRad(camera.fov / 2))) / viewH;
    right.setFromMatrixColumn(camera.matrixWorld, 0);
    up.setFromMatrixColumn(camera.matrixWorld, 1);
    const shift = right.multiplyScalar(-pl.dx * worldPerPx).add(up.multiplyScalar(pl.dy * worldPerPx));
    camera.position.add(shift);
    target.add(shift);
  }
  controls.target.copy(target);
  camera.lookAt(target);
  controls.update();
}

function resize() {
  viewW = Math.max(1, canvas.clientWidth || window.innerWidth);
  viewH = Math.max(1, canvas.clientHeight || window.innerHeight);
  renderer.setSize(viewW, viewH, false);
  camera.aspect = viewW / viewH;
  camera.updateProjectionMatrix();
  if (!state.userCamera) fitCamera();
  requestDraw();
}
window.addEventListener('resize', resize);
controls.addEventListener('start', () => { state.userCamera = true; });
controls.addEventListener('change', () => requestDraw());

// ---------------------------------------------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------------------------------------------

// Sounds of the events the playhead passed in this frame. Off in the bare view of the skill demos.
const Sound = window.Sfx;
// Browsers allow sound once the visitor has clicked or typed, in this page.
function touched() {
  return !!(navigator.userActivation && navigator.userActivation.hasBeenActive);
}
function soundEvents(from, to) {
  if (!Sound || Sound.muted || !state.ui || query.get('sound') === '0') return;
  if (!Sound.running && touched()) Sound.unlock();
  for (let n = lowerBound(R.evTicks, from + 1e-6); n < R.events.length && R.events[n].tick <= to; n++) {
    const e = R.events[n], x = e.x ?? e.x0;
    Sound.play(e, (e.tick - from) / R.TR / speed, x === undefined ? 0 : clamp((x - R.cx) / R.cx, -1, 1) * 0.6);
  }
}
function setSound(on) {
  if (!Sound) return;
  Sound.muted = !on;
  if (on) Sound.unlock();
  $('sound').setAttribute('aria-pressed', String(on));
}

let playT = 0, playing = false, speed = 1, lastWall = 0, needDraw = true;
function requestDraw() { needDraw = true; }
function setPlaying(on) {
  if (!R) return;
  if (on && playT >= R.tEnd - 0.01) playT = 0;
  playing = on;
  $('play-icon').setAttribute('d', on ? 'M7 5h4v14H7zM13 5h4v14h-4z' : 'M8 5v14l11-7z');
  $('play').setAttribute('aria-label', on ? '暂停（空格）' : '播放（空格）');
  lastWall = performance.now();
}
function setSpeed(v) {
  speed = v;
  for (const b of $('speeds').querySelectorAll('button')) b.classList.toggle('on', Number(b.dataset.speed) === v);
}
function seekTo(t) {
  if (!R) return;
  playT = clamp(t, 0, R.tEnd);
  drawAt(playT);
  needDraw = false;
}
function loop(now) {
  requestAnimationFrame(loop);
  if (!R) return;
  if (playing) {
    const dt = Math.min(0.1, Math.max(0, (now - lastWall) / 1000));
    const before = playT;
    playT += dt * speed * R.TR;
    soundEvents(before, playT);
    if (playT >= R.tEnd) { playT = R.tEnd; setPlaying(false); }
    needDraw = true;
  }
  lastWall = now;
  if (needDraw) { drawAt(playT); needDraw = false; }
}

// ---------------------------------------------------------------------------------------------------------------
// Start / load
// ---------------------------------------------------------------------------------------------------------------

function tell(msg) { $('message').textContent = msg || ''; }

function readHash() {
  const h = new URLSearchParams(location.hash.replace(/^#/, ''));
  const ui = h.get('ui') ?? query.get('ui');
  const labels = h.get('labels') ?? query.get('labels');
  state.ui = ui !== '0';
  state.labels = labels !== '0';
  $('app').dataset.ui = state.ui ? '1' : '0';
  $('app').dataset.labels = state.labels ? '1' : '0';
  const tRaw = h.get('t') ?? query.get('t');
  return { t: tRaw !== null && tRaw !== '' ? Number(tRaw) : null, paused: (h.get('paused') ?? query.get('paused')) === '1' };
}

async function start(bundle) {
  R = prepare(bundle);
  state.ready = false;
  state.userCamera = false;
  buildBoard();
  buildHud();
  const opts = readHash();
  resize();
  buildRigs();
  if (opts.t !== null && Number.isFinite(opts.t)) { seekTo(opts.t * R.TR); setPlaying(false); }
  else { seekTo(0); setPlaying(!opts.paused && !reducedMotion); }
  tell('');
  drawAt(playT);
  state.ready = true;
}

async function fetchReplay(spec) {
  try {
    const res = await fetch(new URL(spec, location.href));
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    return await res.json();
  } catch (err) {
    throw new Error(`无法读取回放文件 ${spec}（${err.message}）`);
  }
}

async function loadFile(file) {
  try {
    tell('正在读取回放文件…');
    await start(JSON.parse(await file.text()));
  } catch (err) {
    console.error(err);
    tell(err instanceof SyntaxError ? '无法解析这个 JSON 文件。' : (err.message || String(err)));
  }
}

// UI wiring
$('file').addEventListener('change', (ev) => { const f = ev.target.files && ev.target.files[0]; ev.target.value = ''; if (f) loadFile(f); });
let dragDepth = 0;
window.addEventListener('dragenter', (ev) => { ev.preventDefault(); dragDepth++; $('drop').hidden = false; });
window.addEventListener('dragover', (ev) => { ev.preventDefault(); });
window.addEventListener('dragleave', () => { dragDepth = Math.max(0, dragDepth - 1); if (!dragDepth) $('drop').hidden = true; });
window.addEventListener('drop', (ev) => {
  ev.preventDefault(); dragDepth = 0; $('drop').hidden = true;
  const f = ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files[0];
  if (f) loadFile(f);
});
$('play').addEventListener('click', () => setPlaying(!playing));
if (Sound) {
  setSound(!Sound.muted);
  $('sound').addEventListener('click', () => setSound(Sound.muted));
  for (const kind of ['pointerdown', 'keydown']) window.addEventListener(kind, () => Sound.unlock()); // browsers start sound on a gesture only
}
for (const b of $('speeds').querySelectorAll('button')) b.addEventListener('click', () => setSpeed(Number(b.dataset.speed)));
$('seek').addEventListener('input', () => { if (!R) return; hud.dragging = true; seekTo(Number($('seek').value) * R.tEnd); });
$('seek').addEventListener('change', () => { hud.dragging = false; });
$('cam-reset').addEventListener('click', () => { state.userCamera = false; fitCamera(); requestDraw(); });
window.addEventListener('keydown', (ev) => {
  if (!R || ev.altKey || ev.ctrlKey || ev.metaKey) return;
  if (/^(INPUT|SELECT|TEXTAREA)$/.test(ev.target.tagName) && ev.target.type !== 'range') return;
  if (ev.code === 'Space' && ev.target.closest?.('#chat, #chat-toggle')) return;
  if (ev.code === 'KeyM') setSound(Sound.muted);
  if (ev.code === 'Space') { ev.preventDefault(); setPlaying(!playing); }
  else if (ev.key === 'ArrowLeft') { ev.preventDefault(); seekTo(playT - 5 * R.TR); }
  else if (ev.key === 'ArrowRight') { ev.preventDefault(); seekTo(playT + 5 * R.TR); }
  else if (ev.key === ',') seekTo(playT - 1);
  else if (ev.key === '.') seekTo(playT + 1);
  else if (ev.key === '1') setSpeed(0.5);
  else if (ev.key === '2') setSpeed(1);
  else if (ev.key === '3') setSpeed(2);
  else if (ev.key === '4') setSpeed(4);
});
window.addEventListener('hashchange', () => {
  if (!R) return;
  const o = readHash();
  state.userCamera = false;
  fitCamera();
  if (o.t !== null && Number.isFinite(o.t)) { setPlaying(false); seekTo(o.t * R.TR); } else requestDraw();
});

// Debug / capture hooks
window.__debug = {
  get ready() { return state.ready; },
  seek(secs) { if (!R) return null; setPlaying(false); seekTo(secs * R.TR); return this.state(); },
  play() { setPlaying(true); }, pause() { setPlaying(false); }, setSpeed,
  state() {
    if (!R) return null;
    const t = playT;
    return {
      t: t / R.TR, tick: t, frame: state.k, frameTick: R.ticks[state.k], end: R.endTick / R.TR, duration: R.tEnd / R.TR, playing, speed, ready: state.ready, w: R.W, h: R.H,
      pendingFreezes: pendingFreezesAt(t, state.k).map(({ seat, x, y, t0, due }) => ({ seat, x, y, t0, due })),
      players: R.seats.map((s, i) => {
        const p = R.frames[state.k].players[i];
        const A = animState(i, t, state.k);
        return {
          seat: i, label: s.label, dummy: !!s.dummy, x: p.x, y: p.y, hp: p.hp, alive: !!p.a, clip: A.clip,
          pos: rigs[i] ? rigs[i].root.position.toArray().map((v) => +v.toFixed(3)) : null, slots: p.sl || [], charge: p.cg ?? -1, act: p.act,
        };
      }),
      spears: R.spears.filter((s) => t >= s.t0 && t <= s.tEnd).length,
      fire: [...R.frames[state.k].fx].filter((c) => c === '1' || c === '2' || c === '3').length,
      zap: [...R.frames[state.k].fx].filter((c) => c === 'z').length,
      sprites: spritesA.n + spritesN.n, flames: flames.n, decals: decalA.n + decalN.n, ribbons: ribbons.n,
    };
  },
  // Render at t right now and return the canvas as a data URL (same task as the render, so no preserveDrawingBuffer).
  snapshot(secs) { if (secs !== undefined) seekTo(secs * R.TR); else drawAt(playT); return renderer.domElement.toDataURL('image/png'); },
  // Determinism self-test: seek straight to t, then "play" from 0 to t in uneven steps; both pictures must match.
  selfTest(secs) {
    const direct = this.snapshot(secs);
    let tt = 0;
    const target = secs * R.TR;
    let n = 0;
    while (tt < target) { tt = Math.min(target, tt + 0.37 + (n++ % 5) * 0.41); drawAt(tt); }
    playT = target;
    const played = renderer.domElement.toDataURL('image/png');
    return { same: direct === played, steps: n };
  },
  // Close-up camera on a seat (or a cell when given x, y) for inspecting models and effects.
  focus(seat, dist = 6, cellX, cellY) {
    if (!R) return null;
    const target = new THREE.Vector3();
    if (cellX !== undefined) target.set(wx(cellX), 0.4, wz(cellY));
    else if (rigs[seat]) target.copy(rigs[seat].root.position).add(new THREE.Vector3(0, 0.5, 0));
    state.userCamera = true;
    controls.target.copy(target);
    camera.position.copy(target).addScaledVector(CAM_DIR, dist);
    camera.lookAt(target);
    controls.update();
    drawAt(playT);
    return true;
  },
  resetCamera() { state.userCamera = false; fitCamera(); drawAt(playT); },
  // Moments worth a look: first ticks of flames, jets, spear throws and spear hits.
  moments() {
    if (!R) return null;
    const out = { flame: [], jet: [], spear: [], spear_hit: [], charge: [] };
    for (const s of R.seats) {
      for (const sp of s.sprays) out.flame.push([s.seat, sp.start / R.TR]);
      for (const c of s.charges) out.charge.push([s.seat, c.start / R.TR]);
    }
    for (const e of R.events) {
      if (e.type === 'jet') out.jet.push([e.seat, e.tick / R.TR, e.victim]);
      if (e.type === 'spear_hit') out.spear_hit.push([e.seat, e.tick / R.TR, e.wall ? 'wall' : e.zap ? 'zap' : (e.victims || []).length ? 'hit' : 'ground']);
    }
    for (const s of R.spears) out.spear.push([s.seat, s.t0 / R.TR]);
    return out;
  },
  fitInfo() {
    const hw = Math.max(R.W, R.H) / 2 + 0.6, v = new THREE.Vector3(), out = [];
    for (const sx of [-1, 1]) for (const sz of [-1, 1]) for (const yy of [-0.45, 1.0]) {
      v.set(sx * hw, yy, sz * hw).project(camera);
      out.push([Math.round((v.x * 0.5 + 0.5) * viewW), Math.round((-v.y * 0.5 + 0.5) * viewH)]);
    }
    return { safe: safeRect(), view: [viewW, viewH], corners: out };
  },
  checkInvariants() {
    const bad = [];
    for (let i = 0; i < R.nSeats; i++) {
      const r = rigs[i];
      if (!r) continue;
      const p = r.root.position;
      if (![p.x, p.y, p.z].every(Number.isFinite)) bad.push(`seat ${i}: NaN position`);
      if (Math.abs(p.x) > R.W / 2 + 0.6 || Math.abs(p.z) > R.H / 2 + 0.6) bad.push(`seat ${i}: off board ${p.x.toFixed(2)},${p.z.toFixed(2)}`);
    }
    // effect pools must not overflow (a full pool silently drops particles)
    for (const [name, pool] of [['spritesA', spritesA], ['spritesN', spritesN], ['decalA', decalA], ['decalN', decalN], ['flames', flames], ['ribbons', ribbons], ['streams', streams], ['funnels', funnels]]) {
      if (pool.n >= pool.max) bad.push(`${name} pool full (${pool.n})`);
    }
    for (const s of R.spears) {
      const q = spearPoint(s, s.stop, spTmp);
      if (![q.x, q.y, q.z].every(Number.isFinite)) bad.push(`spear of seat ${s.seat} at ${s.t0}: NaN`);
    }
    return { ok: bad.length === 0, bad };
  },
};

// boot
requestAnimationFrame(loop);
(async () => {
  readHash();
  const inline = document.getElementById('replay-data');
  const url = query.get('replay') || query.get('file');
  try {
    if (inline && inline.textContent.trim()) { tell('正在读取内嵌回放…'); await start(JSON.parse(inline.textContent)); }
    else if (url) { tell('正在读取对局回放…'); await start(await fetchReplay(url)); }
    else tell('把回放 JSON 拖进窗口，或点右上角「打开回放」。');
  } catch (err) {
    console.error(err);
    tell(err.message || String(err));
  }
})();
