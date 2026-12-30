// A coastal battlefield for the toy army. X/Z coordinates are replay cells.
import { THREE, Model, noise2, rnd } from "../kit.js";
import toy, { mats } from "./toy.js";
import { groundMap, addMeadow } from "./archipelago-ground.js";
import { addSea } from "./archipelago-sea.js";
import { addSky } from "./archipelago-sky.js";
import { building, unit, wall } from "./archipelago-pieces.js";
import { effects } from "./archipelago-fx.js";

const TAU = Math.PI * 2, SEA = -0.85;
const PALETTES = {
  ridge:   { dark: [87, 152, 92], light: [172, 201, 111], rim: 0x8db952, rock: [0x67636a, 0x918583, 0xbcb09e] },
  canyon:  { dark: [160, 151, 74], light: [225, 201, 111], rim: 0xb5af4e, rock: [0x864744, 0xbd6546, 0xe9a961] },
  corner:  { dark: [95, 156, 107], light: [167, 210, 125], rim: 0x81b872, rock: [0x4c6069, 0x78949a, 0xa2bcb3] },
  outpost: { dark: [117, 153, 69], light: [206, 206, 104], rim: 0xa2b34e, rock: [0x5c5360, 0x8c797a, 0xb7968b] },
  fork:    { dark: [101, 150, 84], light: [190, 204, 112], rim: 0x95b750, rock: [0x5b5b6b, 0x83808d, 0xb0aab0] },
  summits: { dark: [82, 146, 104], light: [160, 200, 124], rim: 0x7fb263, rock: [0x4a4f60, 0x6d7383, 0x9d9fa2] },
};

function light(scene, w, h) {
  const horizon = 0xffe6c6;
  scene.background = new THREE.Color(horizon);
  scene.fog = new THREE.Fog(horizon, 27, 96);
  // Keep the entire field clear when looking down. Lower angles reveal sea haze.
  scene.onBeforeRender = (_, __, camera) => {
    const height = Math.abs(camera.position.y);
    scene.fog.near = Math.max(24, height * 1.65);
    scene.fog.far = scene.fog.near + 76;
  };
  scene.add(new THREE.HemisphereLight(0xd2e6ff, 0xe6bfa6, 1.34));
  const sun = new THREE.DirectionalLight(0xffe0b0, 3.55);
  sun.position.set(w / 2 - 34, 34, h / 2 - 30);
  sun.target.position.set(w / 2, 0, h / 2);
  sun.castShadow = true;
  sun.shadow.mapSize.set(3072, 3072);
  Object.assign(sun.shadow.camera, { left: -45, right: 45, top: 34, bottom: -34, near: 1, far: 130 });
  sun.shadow.camera.updateProjectionMatrix();
  sun.shadow.bias = -0.00016;
  sun.shadow.normalBias = 0.019;
  const sky = new THREE.DirectionalLight(0xd2e6ff, 0.84);
  sky.position.set(18, 19, 31);
  scene.add(sun, sun.target, sky);
  addSky(scene);
}

// Batch every terrain face, including foliage, with per-vertex ambient shading.
// Contours run clockwise in the XZ plane, from the summit out towards the foot.
class Strips {
  shorelines = [];
  positions = [];
  colors = [];
  face(a, b, c, color, sa = 1, sb = sa, sc = sa) {
    this.positions.push(...a, ...b, ...c);
    const { r, g, b: blue } = color;
    this.colors.push(r * sa, g * sa, blue * sa, r * sb, g * sb, blue * sb, r * sc, g * sc, blue * sc);
  }
  join(inner, outer, color, variation = 0.18, top = 1, foot = 0.87) {
    const base = new THREE.Color(color);
    for (let i = 0; i < inner.length; i++) {
      const j = (i + 1) % inner.length;
      const k = 1 + (rnd(i, inner.length, 38) - 0.5) * variation;
      // Several points on the curved shore fan out from one field corner.
      if (inner[i][0] !== inner[j][0] || inner[i][2] !== inner[j][2]) {
        this.face(inner[i], inner[j], outer[j], base, top * k, top * k, foot * k);
      }
      this.face(inner[i], outer[j], outer[i], base, top * k, foot * k, foot * k);
    }
  }
  // A local height query frozen before planting. Bin the triangles so a tuft
  // on one cliff won't raycast through the entire surrounding archipelago.
  surface(first) {
    const p = this.positions, bins = new Map();
    for (let i = first; i < p.length; i += 9) {
      const minX = Math.floor(Math.min(p[i], p[i + 3], p[i + 6])), maxX = Math.max(p[i], p[i + 3], p[i + 6]);
      const minZ = Math.floor(Math.min(p[i + 2], p[i + 5], p[i + 8])), maxZ = Math.max(p[i + 2], p[i + 5], p[i + 8]);
      for (let x = minX; x <= maxX; x++) for (let z = minZ; z <= maxZ; z++) {
        const key = x * 2048 + z;
        if (!bins.has(key)) bins.set(key, []);
        bins.get(key).push(i);
      }
    }
    const ray = new THREE.Ray(new THREE.Vector3(), new THREE.Vector3(0, -1, 0));
    const a = new THREE.Vector3(), b = new THREE.Vector3(), c = new THREE.Vector3(), hit = new THREE.Vector3();
    return (x, z) => {
      ray.origin.set(x, 100, z);
      let y = -Infinity;
      for (const i of bins.get(Math.floor(x) * 2048 + Math.floor(z)) || []) {
        if (ray.intersectTriangle(a.fromArray(p, i), b.fromArray(p, i + 3), c.fromArray(p, i + 6), true, hit)) y = Math.max(y, hit.y);
      }
      return Number.isFinite(y) ? y : SEA;
    };
  }
  geometry() {
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(this.positions, 3));
    g.setAttribute("color", new THREE.Float32BufferAttribute(this.colors, 3));
    g.computeVertexNormals();
    return g;
  }
}

const lerp = (a, b, t) => a + (b - a) * t;
const sweep = (n, fn) => Array.from({ length: n }, (_, i) => fn(i * TAU / n, i));

// A tilted fracture with a broad face, chipped shoulder and darker broken base.
// Local radii bound every point, even when the peak leans away from the foot.
function crag(land, x, z, bottom, peak, rx, rz, color, seed) {
  const count = 6 + seed % 3, angle = TAU * rnd(seed, 73);
  const tilt = rnd(seed, 46) * 0.3 + 0.14;
  const height = peak - bottom;
  const top = [], bevel = [], base = [];
  const leanX = Math.cos(angle), leanZ = Math.sin(angle);
  const scale = 0.28 + rnd(seed, 38) * 0.43;
  for (let i = 0; i < count; i++) {
    const a = i * TAU / count + angle + rnd(i, seed, 12) * 0.29;
    const u = Math.cos(a), v = Math.sin(a);
    const r = 0.76 + rnd(i, seed, 53) * 0.24;
    const cut = (1 - Math.cos(a - angle)) * 0.5;
    const h = 1 - cut * tilt - rnd(i, seed, 42) * 0.07;
    const point = (s, lean, t) => [x + rx * (u * r * s + leanX * lean), bottom + t * height, z + rz * (v * r * s + leanZ * lean)];
    top.push(point(scale, 0.16, h));
    bevel.push(point(scale + 0.16, 0.11, h - 0.08 - rnd(i, seed, 39) * 0.2));
    base.push(point(1, 0, 0));
  }
  const cap = [x + rx * leanX * 0.17, peak - height * tilt * 0.36, z + rz * leanZ * 0.17];
  land.join(Array(count).fill(cap), top, color, 0.16, 1.15, 1.07);
  land.join(top, bevel, color, 0.32, 1.04, 0.92);
  land.join(bevel, base, color, 0.37, 0.94, 0.31);
}

function trunk(land, x, y, z, h, dx, dz, r) {
  const ring = k => sweep(5, a => [x + k * dx + Math.cos(a) * r * (1 - 0.67 * k),
    y + (k - 0.07) * h, z + k * dz + Math.sin(a) * r * (1 - 0.67 * k)]);
  land.join(ring(1), ring(0), 0x68462c, 0.4, 1, 0.48);
}

function pine(land, x, y, z, s, seed, distant = false) {
  const slope = 0.034 * Math.sin(seed), breadth = 0.18 + rnd(seed, 23) * 0.11;
  const low = new THREE.Color([0x183f34, 0x254735, 0x214635][seed % 3]);
  const high = new THREE.Color([0x67934f, 0x91aa43, 0x568963, 0x7ca049][seed % 4]);
  const levels = distant ? 3 : 5, n = distant ? 8 : 14;
  if (!distant) trunk(land, x, y, z, 0.64 * s, slope * s, 0, s * 0.043);
  // Drooping fans of branches, with the angular offset changing in each whorl.
  for (let j = 0; j < levels; j++) {
    const t = j / levels;
    const radius = s * breadth * (1 - 0.71 * t);
    const base = y + s * (0.18 + 0.69 * t);
    const top = [x + slope * s, Math.min(y + s, base + s * (distant ? 0.5 : 0.37)), z];
    const fans = sweep(n, (a, i) => {
      const r = radius * (i % 2 ? 0.39 : 0.77 + 0.23 * rnd(i, seed, j));
      const b = a + j * 2.4 + seed;
      const h = base + s * (rnd(seed, i, j) * 0.087 - (i % 2 ? -0.035 : 0.07));
      return [x + r * Math.cos(b) + slope * t * s, h, z + r * Math.sin(b)];
    });
    const color = low.clone().lerp(high, t * t);
    const root = [x + slope * t * s, base - s * (distant ? 0.27 : 0.095), z];
    for (let i = 0; i < n; i++) {
      const u = fans[i], v = fans[(i + 1) % n];
      land.face(top, v, u, color, 1.51, 0.85, 0.9);
      land.face(root, u, v, color, 0.35, 0.72, 0.69);
    }
  }
}

function leaves(land, x, y, z, r, color, seed) {
  const crown = [x, y + 0.93 * r, z], foot = [x, y - 0.64 * r, z];
  const rim = sweep(7, (a, i) => {
    const s = r * (0.81 + 0.19 * rnd(seed, i, 17));
    return [x + Math.cos(a + seed) * s, y + r * (rnd(seed, i, 32) - 0.41) * 0.52, z + Math.sin(a + seed) * s];
  });
  const upper = sweep(7, a => [x + Math.cos(a + seed + 0.2) * r * 0.72, y + r * 0.63, z + Math.sin(a + seed + 0.2) * r * 0.72]);
  land.join(Array(7).fill(crown), upper, color, 0.3, 1.45, 1.14);
  land.join(upper, rim, color, 0.44, 1.14, 0.63);
  for (let i = 0; i < rim.length; i++) land.face(foot, rim[i], rim[(i + 1) % 7], color, 0.19, 0.62, 0.62);
}

function grove(land, x, y, z, size, seed) {
  if (rnd(seed, 72) < 0.65) {
    pine(land, x, y, z, size, seed);
    return;
  }
  const color = [0x7a9e3f, 0x67923c, 0x87a23a, 0x619354, 0xa2ab37][seed % 5];
  trunk(land, x, y, z, size * 0.62, 0, 0, size * 0.06);
  for (let j = 0; j < 4; j++) {
    const a = 2.39 * j + seed, d = (0.14 + 0.081 * rnd(j, seed, 21)) * size;
    const dx = Math.cos(a) * d, dz = Math.sin(a) * d;
    const h = size * (0.2 + j * 0.045 + 0.08 * rnd(seed, j, 9));
    trunk(land, x, y + 0.21 * size, z, h, dx, dz, size * 0.034);
    leaves(land, x + dx, y + h + 0.23 * size, z + dz, size * 0.212, new THREE.Color(color), seed + j);
  }
  leaves(land, x, y + size * 0.73, z, size * 0.27, new THREE.Color(color), seed);
}

function tuft(land, x, y, z, height, seed, dry = false) {
  const green = new THREE.Color(dry ? 0xd7b059 : [0x7eaa39, 0x9ea93d, 0xaeb848][seed % 3]);
  for (let i = 0; i < 6; i++) {
    const a = 2.39 * i + seed;
    const dx = height * Math.cos(a), dz = height * Math.sin(a);
    const s = 0.19 + rnd(seed, i, 16) * 0.7;
    const p = [x + dx * 0.1 - dz * 0.13, y - 0.02, z + dz * 0.1 + dx * 0.13];
    const q = [x + dx * 0.1 + dz * 0.13, y - 0.02, z + dz * 0.1 - dx * 0.13];
    const tip = [x + dx * s, y + height * (1 - s * 0.47), z + dz * s];
    land.face(p, q, tip, green, 0.32, 0.39, 1.6);
    land.face(q, p, tip, green, 0.34, 0.42, 1.57);
  }
}

// Cut each obstacle from a low, irregular mound with its four outside edges
// pinned to the collision rectangle. Only the toe follows the full rectangle.
function cliffs(land, props, { map, lowRocks }, palette) {
  const dry = map.id === "canyon";
  const rock = dry ? [0x904637, 0xbc6042, 0xcf794e, 0xe7a362] :
    [0x55535a, 0x767276, 0x908679, 0xaaa18e];
  lowRocks.forEach(([x0, z0, x1, z1], index) => {
    const w = x1 - x0, h = z1 - z0, first = land.positions.length;
    const nx = Math.ceil(w / 0.48), nz = Math.ceil(h / 0.48);
    const margin = (x, z) => Math.min(x - x0, x1 - x, z - z0, z1 - z);
    const grid = [];
    const soil = new THREE.Color(rock[0]), grass = new THREE.Color(dry ? 0xb3924a : 0x829c47);
    for (let j = 0; j <= nz; j++) {
      const row = [];
      for (let i = 0; i <= nx; i++) {
        const x = x0 + (i + (i && i < nx ? (rnd(i, j, 3) - 0.5) * 0.65 : 0)) * w / nx;
        const z = z0 + (j + (j && j < nz ? (rnd(i, j, 8) - 0.5) * 0.65 : 0)) * h / nz;
        const d = margin(x, z);
        const y = 0.009 + Math.min(1, d * 1.18) * (0.25 + 0.45 * noise2(x, z, 17) + rnd(i, j, 86) * 0.28);
        row.push([x, y, z]);
        if (j && i) {
          const a = grid[j - 1][i - 1], b = grid[j - 1][i], c = row[i], prev = row[i - 1];
          const color = soil.clone().lerp(grass, noise2(x * 0.8, z * 0.8, 3));
          const tone = p => 0.55 + p[1] * 0.69;
          land.face(a, c, b, color, tone(a), tone(c), tone(b));
          land.face(a, prev, c, color, tone(a), tone(prev), tone(c));
        }
      }
      grid.push(row);
    }
    const length = Math.max(w, h), width = Math.min(w, h);
    const local = (u, v) => w > h ? [x0 + v, z0 + u] : [x0 + u, z0 + v];
    const peak = (x, z, height, size, seed) => {
      const rx = Math.min(size, x - x0, x1 - x), rz = Math.min(size, z - z0, z1 - z);
      crag(land, x, z, -0.02, height, rx, rz, rock[1 + seed % 3], seed);
    };
    // Offset, leaning stacks of rock. Break long formations with saddles of
    // exposed turf and rotate the ledges within each group independently.
    const groups = Math.ceil(length / 3.15);
    for (let j = 0; j < groups; j++) {
      const seed = j + 31 * index;
      const v = (0.35 + j + 0.3 * rnd(seed, 25)) * length / groups;
      const u = width * (0.27 + 0.46 * rnd(seed, 61));
      const [x, z] = local(u, v);
      const height = 1.23 + 0.93 * rnd(seed, 42);
      const r = Math.min(width * 0.59, 1.24 + 0.8 * rnd(seed, 92));
      peak(x, z, height, r, seed + 3);
      for (let k = 0; k < 7; k++) {
        const a = seed + k * 2.4, d = (0.46 + rnd(seed, k, 19) * 0.66) * r;
        const cx = x + d * Math.cos(a), cz = z + d * Math.sin(a);
        if (margin(cx, cz) < 0.28) continue;
        peak(cx, cz, height * (0.46 + 0.56 * rnd(seed, k, 61)), r * (0.45 + 0.37 * rnd(seed, k, 60)), k + seed);
      }
    }
    // Smaller fractured stone at the base reaches the exact edge in places.
    const soilAt = land.surface(first);
    for (let i = 0; i < w * h * 2.4; i++) {
      const x = x0 + rnd(i, index, 15) * w, z = z0 + rnd(i, index, 16) * h;
      const r = Math.min(margin(x, z), 0.08 + 0.6 * rnd(i, index, 33) ** 2);
      const y = soilAt(x, z);
      if (r < 0.07 || y > 1 || !Number.isFinite(y)) continue;
      crag(land, x, z, y - r * 0.72, y + r * 0.88, r, r * 0.85, rock[i % 4], i + 65);
    }
    const at = land.surface(first);
    for (let i = 0; i < w * h * 3.5; i++) {
      const seed = 113 * index + i;
      const x = x0 + rnd(seed, 13) * w, z = z0 + rnd(seed, 86) * h;
      const y = at(x, z), d = margin(x, z);
      if (!Number.isFinite(y) || y > 1.74 || d < 0.1) continue;
      const fertile = noise2(x / 2.6, z / 2.6, 48) > (dry ? 0.59 : 0.43);
      if (fertile && y < 1.18 && i % 9 === 0 && d > 0.37) {
        const size = Math.min(2.28 - y, 2.14 * d, 0.92 + 1.08 * rnd(seed, 45));
        grove(land, x, y - 0.03, z, size, seed);
      } else if (fertile && i % 7 === 0 && y < 1.1) {
        leaves(land, x, y, z, Math.min(d, 0.15 + 0.26 * rnd(seed, 55)), new THREE.Color(0x799533), seed);
      } else if (y < 0.85 || (fertile && i % 3 === 0)) {
        tuft(land, x, y, z, Math.min(d, 0.11 + 0.22 * rnd(seed, 80)), seed, dry || seed % 5 === 1);
      }
    }
  });
}

// Sample the four sides and round the corners outwards. All bands, trees and
// surf use this one shoreline so the edge of the playable field stays intact.
function coast(land, water, props, { map: { w, h }, fits }, palette) {
  const edge = [], first = land.positions.length;
  for (const [x, z, u, v, length] of [[0, 0, 1, 0, w], [w, 0, 0, 1, h], [w, h, -1, 0, w], [0, h, 0, -1, h]]) {
    for (let i = 0; i < length * 2; i++) edge.push([x + u * i / 2, z + v * i / 2, v, -u]);
    for (let i = 0; i < 10; i++) {
      const a = TAU * i / 40;
      edge.push([x + u * length, z + v * length, v * Math.cos(a) + u * Math.sin(a), -u * Math.cos(a) + v * Math.sin(a)]);
    }
  }
  const points = edge.map(([x, z, u, v], i) => {
    const dock = x === 0 && Math.abs(z - h / 2) < 4.5;
    const bluff = dock ? 0 : noise2((x + u * 3) / 5, (z + v * 3) / 4.6, 74);
    const b = (dock ? 1.18 : 0.9 + 2.92 * bluff) + rnd(i, 2) * 0.27;
    const s = 0.58 + 1.37 * noise2(x / 4, z / 4, 18);
    const hill = (v < 0 ? 1.6 : 0.7) * bluff ** 2 + rnd(i, 10) * 0.06;
    const point = (r, y) => [x + u * r, y, z + v * r];
    const clear = dock || (x === w && Math.abs(z - h / 2) < 1.8);
    return { point, b, s, hill, clear, v, bluff };
  });
  const ring = fn => points.map(({ point, b, s, hill }, i) => point(...fn(b, s, hill, i)));
  const field = ring(() => [0, 0]);
  const crown = ring((b, s, y) => [b * 0.45, y - 0.08]);
  const turf = ring((b, s, y) => [b * 0.78, y * 0.63 - 0.17]);
  const bank = ring((b, s, y) => [b, -0.37 + Math.min(0.13, y)]);
  const beach = ring((b, s) => [b + s * 0.79, -0.7]);
  const line = ring((b, s) => [b + s, SEA]);
  land.join(field, crown, palette.rim, 0.28, 1, 0.83);
  land.join(crown, turf, 0x7d9c44, 0.41, 0.89, 1);
  land.join(turf, bank, 0xbaa962, 0.26, 0.71, 1);
  land.join(bank, beach, 0xf3ce8e, 0.17, 0.92, 1.09);
  land.join(beach, line, 0xedc687, 0.12, 1, 0.75);
  land.join(line, ring((b, s) => [b + s + 0.41, SEA - 0.48]), 0xb39255, 0.16);
  water.shorelines.push(line);
  const surface = land.surface(first);
  points.forEach(({ point, b, s, clear, v, bluff }, i) => {
    if (clear || !fits(point(b, 0)[0], point(b, 0)[2], 1.2)) return;
    const wood = noise2(i / 11, bluff * 2.7, 86);
    if (wood > 0.41 && b > 1.52 && i % 2 === 0) {
      const distance = b * (0.32 + 0.35 * rnd(i, 52));
      const [x, , z] = point(distance, 0);
      const size = Math.min(distance * 2, v > 0 ? 1.68 : 4.35, 0.75 + 3.89 * rnd(i, 31) * bluff);
      grove(land, x, surface(x, z) - 0.055, z, size, i);
    }
    const distance = b * (0.17 + rnd(i, 9) * 0.62);
    const [x, , z] = point(distance, 0);
    const y = surface(x, z);
    if (rnd(i, 16) < 0.29) {
      leaves(land, x, y, z, Math.min(0.44 * b, 0.26 + rnd(i, 19) * 0.38, distance),
        new THREE.Color(i % 2 ? 0x829c2b : 0x577d34), i);
    }
    if (wood > 0.26) tuft(land, x, y, z, Math.min(b * 0.16, 0.13 + rnd(i, 12) * 0.36), i);
    if (noise2(i / 4, 5, 37) > 0.52) {
      const radius = 0.19 + rnd(i, 35) ** 2 * 0.93;
      const [sx, , sz] = point(b + s * rnd(i, 4), 0);
      const sy = surface(sx, sz);
      crag(land, sx, sz, sy - radius, sy + radius * (0.39 + 0.52 * bluff), radius, radius * 0.82, palette.rock[i % 3], i);
    } else if (rnd(i, 82) > 0.48) {
      const [tx, , tz] = point(b + s * rnd(i, 15) * 0.53, 0);
      tuft(land, tx, surface(tx, tz), tz, 0.14 + rnd(i, 21) * 0.22, i, true);
    }
  });
}

function lighthouse(m, x, z) {
  const white = 0xfff1cd, iron = 0x354356, coral = 0xdb4836;
  const drum = (top, foot, h, y, color) => m.cyl(top, foot, h, x, y, z, color, { seg: 18 });
  drum(0.74, 0.91, 0.44, 0.32, iron);
  drum(0.42, 0.62, 2.38, 1.7, white);
  drum(0.51, 0.56, 0.58, 1.63, coral);
  drum(0.68, 0.5, 0.16, 2.85, iron);
  drum(0.37, 0.37, 0.6, 3.23, 0xffd469);
  m.torus(0.65, 0.031, x, 3.18, z, iron, { rx: Math.PI / 2, ts: 16, rs: 4 });
  for (const a of [0, 1, 2, 3, 4, 5, 6, 7]) {
    const u = Math.cos(a * TAU / 8), v = Math.sin(a * TAU / 8);
    m.cyl(0.021, 0.021, 0.32, x + u * 0.65, 3.04, z + v * 0.65, iron, { seg: 5 });
    m.cyl(0.03, 0.03, 0.62, x + u * 0.37, 3.23, z + v * 0.37, iron, { seg: 5 });
  }
  drum(0.59, 0.59, 0.085, 3.53, iron);
  m.cone(0.61, 0.51, x, 3.82, z, coral, { seg: 14 });
  drum(0.025, 0.039, 0.4, 4.16, iron);
  m.sphere(0.075, x, 4.38, z, 0xffbe56, { ico: 1 });
  m.box(0.28, 0.51, 0.13, x, 0.76, z + 0.57, 0x634932);
  for (let i = 0; i < 4; i++) {
    m.box(0.14, 0.29, 0.14, x + 0.46 * Math.cos(i * TAU / 4), 2.34, z + 0.46 * Math.sin(i * TAU / 4), iron);
  }
  for (let j = 0; j < 3; j++) m.box(0.64, 0.14, 0.27, x, 0.47 - j * 0.14, z + 0.8 + j * 0.18, 0xa39c8b);
}

// The nearer outcrops have trees and talus. Behind them, offset groups of
// mountains frame the horizon from either side of the battlefield.
function islands(land, water, props, w, h, palette) {
  const formations = [
    // centre X/Z, shoreline radii, peak above sea level
    [w * 0.78, -7.3, 3.2, 2.15, 1.05], [w * 0.16, -9, 4.65, 3.03, 3.75],
    [w * 0.07 - 1.7, -7.8, 1.53, 1.39, 1.36], [w * 0.41, -15.6, 8.6, 5.2, 5.45],
    [w + 10, h * 0.67, 4.9, 6.7, 5.4], [-10.36, h * 0.88, 3.85, 3.85, 3.5],
    [w * 0.37, h + 10.2, 3.5, 2.1, 1.84], [w + 5.8, -9.75, 5.8, 3.2, 3.8],
    [-11.6, 2, 4.8, 8.2, 5.2], [w * 0.9, h + 15.3, 5.4, 3.8, 3.48],
    [-14, -21, 17, 10.6, 12], [w * 0.59, -35, 29, 12, 17.4],
    [w + 17, -23.6, 16, 11, 12.7], [-32, h * 0.53, 12.7, 23.6, 15.6],
    [w + 34, h * 0.6, 15.4, 27.1, 16.4], [-12, h + 22, 16, 11, 12],
    [w * 0.48, h + 34, 20, 13.2, 14], [w + 18, h + 23.5, 18, 12, 10],
  ];
  formations.forEach(([x, z, rx, rz, height], seed) => {
    const first = land.positions.length;
    const distant = height > 8, beacon = seed === 0;
    const n = distant ? 36 : 24;
    const ridge = TAU * rnd(seed, 36);
    function contour(t) {
      return sweep(n, (a, i) => {
        const u = Math.cos(a), v = Math.sin(a);
        const length = 0.93 + 0.13 * Math.sin(3 * a + ridge) + 0.14 * Math.sin(5 * a + seed) + 0.12 * rnd(i, seed, 39);
        const d = t * length;
        const px = x + rx * (d * u + Math.cos(ridge) * (1 - t) * 0.26);
        const pz = z + rz * (d * v + Math.sin(ridge) * (1 - t) * 0.23);
        const erosion = (1 - t) * (1 - 0.6 * t * Math.cos(a * 3 + seed)) + 0.33 * t * (1 - t) * (rnd(seed, i, 19) - 0.5);
        const y = beacon && t < 0.6 ? 0.14 : SEA + erosion * height;
        return [px, y, pz];
      });
    }
    const summit = contour(0)[0];
    let last = Array(n).fill(summit);
    for (const [t, close, far] of [
      [0.19, 0x8c9762, 0x9ca6a3], [0.46, 0x788e44, 0x778484],
      [0.67, 0x5c7448, 0x465f54], [0.85, palette.rock[1], 0x3f6658],
      [0.94, palette.rock[2], 0x576f69], [1, 0xe9c887, 0x67807d], [1.12, 0xb99661, 0x4a7473],
    ]) {
      const row = contour(t);
      land.join(last, row, distant ? far : close, 0.43, 1, 0.76);
      if (t === 1) water.shorelines.push(row);
      last = row;
    }
    const base = land.surface(first);
    for (let j = 0; j < (distant ? 18 : 13); j++) {
      const a = j * 2.39 + seed, d = (beacon ? 0.68 : 0.2) + (beacon ? 0.24 : 0.62) * rnd(j, seed, 8);
      const px = x + rx * d * Math.cos(a), pz = z + rz * d * Math.sin(a);
      const y = base(px, pz);
      if (!Number.isFinite(y)) continue;
      const r = Math.min(rx, rz) * (0.13 + rnd(j, seed, 27) * 0.24);
      const peak = y + (distant ? height * 0.15 : r) * (0.68 + rnd(seed, j, 4) * 0.68);
      crag(land, px, pz, SEA - 0.2, peak, r, r * 0.75, distant ? 0x637578 : palette.rock[j % 3], j + seed);
    }
    const at = land.surface(first);
    if (beacon) lighthouse(props, x, z);
    const trees = distant ? 12 : Math.ceil(Math.min(42, rx * rz * 1.93));
    for (let j = 0; j < trees; j++) {
      const a = j * 2.39 + ridge, d = (beacon ? 0.4 : 0.12) + (beacon ? 0.27 : 0.7) * rnd(seed, j, 7);
      const px = x + Math.cos(a) * rx * d, pz = z + Math.sin(a) * rz * d;
      if (beacon && pz > z + 0.1) continue;
      if (distant) {
        // Sheltered pockets of spruce, never a lone spear on a vertical face.
        for (let k = 0; k < 6; k++) {
          const b = k * 2.4 + seed;
          const u = px + Math.cos(b) * k * 0.37, v = pz + Math.sin(b) * k * 0.37;
          const y = at(u, v);
          if (y < SEA + 0.35 || y > height * 0.67) continue;
          const rise = Math.max(Math.abs(at(u + 0.4, v) - at(u - 0.4, v)), Math.abs(at(u, v + 0.4) - at(u, v - 0.4)));
          if (rise > 1.1) continue;
          const size = 1.76 + 2.18 * rnd(seed, j, k) - 0.17 * k;
          pine(land, u, y - size * 0.13, v, size, j * 7 + k, true);
        }
      } else {
        const y = at(px, pz);
        if (y > SEA + 0.18) grove(land, px, y - 0.08, pz, 0.67 + rnd(seed, j, 13) * Math.min(height * 0.47, 1.96), j + seed * 31);
      }
    }
  });
}

function signal(m, x, z, direction, color) {
  m.cyl(0.06, 0.07, 2.67, x, 1.22, z, 0x564756, { seg: 7 });
  m.sphere(0.105, x, 2.56, z, 0xffc859, { ico: 0 });
  for (let i = 0; i < 4; i++) {
    m.box(0.34, 0.83 - i * 0.1, 0.065, x + direction * (0.18 + i * 0.3), 2.05 - i * 0.07,
      z + (i % 3) * 0.07, i === 1 ? 0xffeee0 : color, { ry: i < 3 ? -0.22 * direction : 0.42 * direction });
  }
}

function pier(m, z) {
  for (let i = 0; i < 21; i++) {
    m.box(0.35, 0.17, 3.15 + rnd(i, 62) * 0.15, -0.19 - i * 0.38, -0.08, z, [0xb57443, 0xce965b, 0xe3ad6d][i % 3]);
  }
  for (const side of [-1, 1]) {
    for (const x of [-0.5, -2.7, -5, -7.7]) {
      m.cyl(0.14, 0.18, 1.36, x, -0.33, z + side * 1.58, 0x674537, { seg: 8 });
      m.cyl(0.16, 0.16, 0.15, x, 0.25, z + side * 1.58, 0xffe6aa, { seg: 8 });
    }
    for (const x of [-6.9, -6.1]) {
      m.box(0.74, 0.7, 0.74, x, 0.35, z + side * 0.97, 0xbd7542);
      for (const dx of [-0.23, 0.23]) m.box(0.075, 0.73, 0.77, x + dx, 0.36, z + side * 0.97, 0xffd184);
    }
  }
  signal(m, -0.5, z - 1.58, -1, 0x397dea);
}

function landingCraft(material, z) {
  const m = new Model();
  const blue = 0x3175cd, navy = 0x26415d, white = 0xfff5dc, glass = 0x245171;
  m.box(4.75, 0.66, 1.99, 0, 0.04, 0, navy, { r: 0.25 });
  m.box(4.86, 0.33, 2.06, 0, 0.38, 0, blue, { r: 0.13 });
  m.box(4.65, 0.09, 1.92, 0, 0.55, 0, 0x9ca9aa);
  for (const side of [-1, 1]) {
    m.box(4.55, 0.24, 0.12, -0.08, 0.66, side * 0.96, white);
    for (const x of [-1.57, 0, 1.44]) {
      m.torus(0.18, 0.081, x, 0.39, side * 1.04, 0x343646, { ts: 9, rs: 4 });
    }
    m.box(0.95, 0.45, 0.62, 0.79, 0.82, side * 0.37, 0xaf7541);
    for (const x of [0.53, 1.04]) m.box(0.08, 0.47, 0.63, x, 0.82, side * 0.37, 0xffc962);
  }
  m.box(0.18, 0.71, 1.97, 2.27, 0.71, 0, blue, { rz: -0.34 });
  m.box(1.37, 0.46, 1.61, -1.25, 0.79, 0, white, { r: 0.08 });
  m.box(1.11, 0.4, 1.39, -1.25, 1.21, 0, glass, { r: 0.06 });
  m.box(1.28, 0.16, 1.56, -1.25, 1.47, 0, white, { r: 0.07 });
  m.box(1.13, 0.38, 0.075, -1.25, 1.22, 0, white);
  m.cyl(0.05, 0.06, 0.54, -1.38, 1.76, 0, navy, { seg: 6 });
  m.sphere(0.12, -1.38, 2.02, 0, 0xffb051, { ico: 1 });
  m.torus(0.24, 0.08, -0.22, 0.7, 0.45, 0xff6935, { rx: Math.PI / 2, ts: 12, rs: 5 });
  const boat = new THREE.Mesh(m.geometry(), material);
  boat.castShadow = boat.receiveShadow = true;
  boat.position.set(-5.71, SEA, z + 2.92);
  return boat;
}

export default {
  ...toy,
  ...effects,
  id: "archipelago",
  name: "微缩海岛",
  blurb: "浅滩 · 松林 · 海岸要塞",
  exposure: 1.05,
  bar: { ...toy.bar, coreY: 4.55, bgColor: 0x2d2330 },
  building,
  unit,
  wall,
  mountain: { ramp: [0x74863f, 0x4a4f60, 0x6d7383, 0x9d9fa2, 0xf6f1e6], base: -1.4 },

  env(scene, D) {
    mats();
    const { w, h, id } = D.map;
    const palette = PALETTES[id] || PALETTES.ridge;
    light(scene, w, h);
    const field = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshLambertMaterial({ map: groundMap(D, palette) }));
    field.rotation.x = -Math.PI / 2;
    field.position.set(w / 2, 0, h / 2);
    field.receiveShadow = true;
    addMeadow(scene, D, palette);
    const land = new Strips(), water = new Strips(), props = new Model();
    coast(land, water, props, D, palette);
    islands(land, water, props, w, h, palette);
    pier(props, h / 2);
    signal(props, w + 0.48, h / 2, 1, 0xe94e3e);
    cliffs(land, props, D, palette);
    const stone = new THREE.MeshLambertMaterial({ vertexColors: true, flatShading: true });
    const beach = new THREE.Mesh(land.geometry(), stone), details = new THREE.Mesh(props.geometry(), stone);
    beach.castShadow = beach.receiveShadow = details.castShadow = details.receiveShadow = true;
    const boat = landingCraft(stone, h / 2);
    scene.add(field, beach, details, boat);
    const animate = addSea(scene, w, h, SEA, water.shorelines);
    return {
      update(t) {
        const time = t / D.tickRate;
        boat.position.y = SEA + Math.sin(time * 1.4) * 0.039 + Math.sin(time * 2.24) * 0.023;
        boat.rotation.x = Math.cos(time * 1.32) * 0.036;
        animate(time);
      },
    };
  },
};
