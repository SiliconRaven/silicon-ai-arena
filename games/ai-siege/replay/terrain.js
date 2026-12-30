// High mountains (`peaks` in the map): one height function behind the models, the crash points, the arcs of the shots
// that fly over them and the camera. No three.js here, so data.js and the tests can use it. X/Z are replay cells.
const STEP = 0.5; // lattice pitch in cells: four quads to a cell
const TOP = 9; // height of a broad summit; a jet at cruise height (JET_ALT, 4.95) meets the slope well below it

function rnd(a, b, c) {
  let h = (a * 374761393 + b * 668265263 + c * 1440662683) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  h ^= h >>> 16;
  return (h >>> 0) / 4294967296;
}
function noise(x, y, seed) {
  const i = Math.floor(x), j = Math.floor(y), s = (t) => t * t * (3 - 2 * t), u = s(x - i), v = s(y - j);
  const a = rnd(i, j, seed), b = rnd(i + 1, j, seed), c = rnd(i, j + 1, seed), d = rnd(i + 1, j + 1, seed);
  return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

// Null for maps without mountains. Otherwise:
//   rocks              the ordinary low rocks: every rock rect that is not part of a mountain
//   solid(x, z)        is this cell mountain?
//   height(x, z)       surface height in cells, 0 off the mountains
//   clear(x0, z0, x1, z1)  no mountain in this rectangle (scenery off the field asks before it settles)
//   lattice            {x0, z0, nx, nz, step, at(i, j), filled(i, j)} for building models
export function terrain(map) {
  if (!map.peaks?.length) return null;
  const x0 = Math.min(...map.peaks.map((r) => r[0])), x1 = Math.max(...map.peaks.map((r) => r[2]));
  const z0 = Math.min(...map.peaks.map((r) => r[1])), z1 = Math.max(...map.peaks.map((r) => r[3]));
  const W = x1 - x0, H = z1 - z0, cells = new Uint8Array(W * H);
  for (const [a, b, c, d] of map.peaks) for (let z = b; z < d; z++) cells.fill(1, (z - z0) * W + a - x0, (z - z0) * W + c - x0);
  const solid = (x, z) => x >= x0 && x < x1 && z >= z0 && z < z1 && !!cells[(Math.floor(z) - z0) * W + Math.floor(x) - x0];
  const clear = (a, b, c, d) => {
    for (let z = Math.floor(b); z < d; z++) for (let x = Math.floor(a); x < c; x++) if (solid(x, z)) return false;
    return true;
  };

  const nx = W / STEP, nz = H / STEP, heights = new Float32Array((nx + 1) * (nz + 1));
  // Distance from a point to the nearest open cell, up to 4 cells.
  const depth = (x, z) => {
    let best = 4;
    for (let v = Math.floor(z) - 4; v <= z + 4; v++) for (let u = Math.floor(x) - 4; u <= x + 4; u++) {
      if (solid(u, v)) continue;
      best = Math.min(best, Math.hypot(x - Math.max(u, Math.min(u + 1, x)), z - Math.max(v, Math.min(v + 1, z))));
    }
    return best;
  };
  for (let j = 0; j <= nz; j++) for (let i = 0; i <= nx; i++) {
    const x = x0 + i * STEP, z = z0 + j * STEP, d = depth(x, z);
    if (d === 0) {
      const touches = [[-0.1, -0.1], [0.1, -0.1], [-0.1, 0.1], [0.1, 0.1]].some(([u, v]) => solid(x + u, z + v));
      if (touches) heights[j * (nx + 1) + i] = 0.15 + 0.45 * noise(x, z, 5);
      continue;
    }
    // A foot of scree half a cell wide, then steep to well above the jets, then gentler up to the summit.
    const crag = 0.5 * noise(x / 1.9, z / 1.9, 31) + 0.5 * (1 - Math.abs(2 * noise(x / 1.1, z / 1.1, 17) - 1));
    let y = d < 1 ? 5.2 * d ** 1.35 : TOP - (TOP - 5.2) * Math.exp(-(d - 1) / 1.1);
    y *= 0.78 + 0.44 * crag;
    // The usual camera looks north and down at about 45 degrees. Lean the summit towards it and let the far side
    // fall away, so that little ground is hidden. Beyond the edge of the map there is nothing to hide.
    let open = 0;
    while (open < 9 && solid(x - 0.01, z - open - 0.01) && solid(x + 0.01, z - open - 0.01)) open += STEP;
    if (z - open > 0) y = Math.min(y, open + 1.2 + 0.7 * noise(x / 1.3, z / 1.3, 47));
    heights[j * (nx + 1) + i] = Math.max(0.6, y);
  }
  const at = (i, j) => heights[j * (nx + 1) + i];
  const height = (x, z) => {
    if (!solid(x, z)) return 0;
    const u = (x - x0) / STEP, v = (z - z0) / STEP, i = Math.floor(u), j = Math.floor(v), a = u - i, b = v - j;
    return (at(i, j) * (1 - a) + at(i + 1, j) * a) * (1 - b) + (at(i, j + 1) * (1 - a) + at(i + 1, j + 1) * a) * b;
  };
  return {
    rocks: map.rocks.filter(([a, b, c, d]) => {
      for (let z = b; z < d; z++) for (let x = a; x < c; x++) if (!solid(x, z)) return true;
      return false;
    }),
    solid, clear, height,
    lattice: { x0, z0, nx, nz, step: STEP, at, filled: (i, j) => solid(x0 + (i + 0.5) * STEP, z0 + (j + 0.5) * STEP) },
  };
}

// Where a jet lost at (x, z) meets the mountain: the nearest place where the slope is about as high as the jet flies.
// The recorded point is the middle of the jet, just short of the blocked cells.
export function crashPoint(land, x, z, altitude) {
  let best = null, cost = Infinity;
  for (let dz = -1.6; dz <= 1.6; dz += 0.1) for (let dx = -1.6; dx <= 1.6; dx += 0.1) {
    const d = Math.hypot(dx, dz), y = land.height(x + dx, z + dz);
    if (d > 1.6 || y < 0.5) continue;
    const c = d + 0.5 * Math.max(0, altitude - 0.35 - y);
    if (c < cost) { cost = c; best = { x: x + dx, z: z + dz, y: Math.min(altitude - 0.15, y) }; }
  }
  return best;
}

// The flattest camera angle, starting from `polar`, that sees past the mountains to the target and to all but one of
// the points around it. The camera orbits the target at a fixed distance, as in three.js spherical coordinates.
export function clearPolar(land, { x, y, z, dist, polar, yaw }, reach = 3) {
  const points = [[0, 0], [reach, 0], [-reach, 0], [0, reach], [0, -reach]].filter(([u, v]) => !land.solid(x + u, z + v));
  for (let p = polar; p > 0.25; p -= 0.05) {
    const cx = x + dist * Math.sin(p) * Math.sin(yaw), cy = y + dist * Math.cos(p), cz = z + dist * Math.sin(p) * Math.cos(yaw);
    // Nor should a summit fill the picture from right beside the camera.
    let hidden = 0;
    for (let i = 0; i < 8; i++) if (land.height(cx + 3 * Math.cos(i * Math.PI / 4), cz + 3 * Math.sin(i * Math.PI / 4)) > cy - 1) hidden = 2;
    if (hidden) continue;
    for (const [u, v] of points) {
      const dx = cx - x - u, dz = cz - z - v, dy = cy - 0.6, n = Math.ceil(Math.hypot(dx, dz) / 0.4);
      for (let i = 1; i <= n && 0.6 + (dy * i) / n < 12; i++) {
        if (land.height(x + u + (dx * i) / n, z + v + (dz * i) / n) < 0.6 + (dy * i) / n) continue;
        hidden += u || v ? 1 : 2;
        break;
      }
    }
    if (hidden < 2) return p;
  }
  return Math.min(polar, 0.25);
}

// Room for scenery beside the mountains. `fits` tests a footprint of half-widths rx, rz; `settle` moves it sideways to
// the nearest free x, or gives null. Without mountains everything stays where it is.
export function room(land) {
  const fits = (x, z, rx, rz = rx) => !land || land.clear(x - rx, z - rz, x + rx, z + rz);
  const settle = (x, z, rx, rz = rx, far = 6) => {
    for (let d = 0; d <= far; d += 0.25) for (const s of [-1, 1]) if (fits(x + s * d, z, rx, rz)) return x + s * d;
    return null;
  };
  return { fits, settle };
}
