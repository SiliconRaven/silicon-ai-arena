// A flat, painted height-zero surface, with one low mesh for the meadow details.
import { THREE, canvasTexture, clamp, noise2, rnd } from "../kit.js";
import { scatter, plant } from "./archipelago-meadow.js";

const TAU = Math.PI * 2;
const RES = 16; // samples per cell in the soil / road mask
const layouts = new WeakMap();

function smooth(a, b, x) {
  const t = clamp((x - a) / (b - a), 0, 1);
  return t * t * (3 - 2 * t);
}

// Art direction for the old cart tracks, in cells. These are never used for movement.
function tracks(m, cx, cz) {
  const end = [cx, cz];
  switch (m.id) {
    case "ridge": return [
      [[3, 19], [10, 17], [16, 13], [22, 12], [29, 13], [37, 17], [43, 16], [49, 18], end],
      [[3, 21], [11, 23], [17, 27.6], [22, 28], [28, 27], [38, 22], [46, 23], end],
      [[3, 6], [9, 8], [16, 13]],
      [[3, 34], [10, 32], [17, 27.6]],
      [[29, 13], [35, 8], [42, 5.7], [51, 9.5], [54, 15], end],
      [[28, 27], [36, 32], [41, 34], [49, 32], [54, 26], end],
    ];
    case "canyon": return [
      [[3, 18], [11, 13], [17, 11], [31, 12], [43, 10.5], [51, 12], end],
      [[3, 22], [11, 27], [17, 29], [29, 27], [40, 29], [50, 27], end],
      [[3, 5], [10, 7], [17, 11]], [[3, 35], [10, 33], [17, 29]],
      [[43, 10.5], [52, 6], [58, 10], end], [[40, 29], [50, 34], [57, 30], end],
    ];
    case "corner": return [
      [[3, 12], [11, 15], [20, 21], [29, 21], [40, 17], [48, 16], [55, 22], end],
      [[3, 25], [13, 23], [22, 24], [33, 30], [46, 29], [52, 33], end],
      [[3, 5], [10, 8], [18, 11], [28, 10.5], [36, 13], [40, 17]],
      [[3, 35], [9, 31], [13, 23]], [[20, 21], [22, 24]],
      [[29, 21], [37, 24], [46, 29]],
    ];
    case "outpost": return [
      [[3, 19], [11, 15], [21, 14], [28, 20], [34, 20], [42, 25], end],
      [[3, 21], [12, 24], [22, 23], [31, 25], [40, 29], end],
      [[3, 6], [11, 7], [16, 11.6], [21, 14]], [[3, 34], [10, 28], [12, 24]],
      [[21, 14], [30, 9], [40, 11], [46, 17], end], [[22, 23], [24, 31], [33, 34], [40, 29]],
    ];
    case "fork": return [
      [[3, 19], [9, 16], [16, 11], [24, 9.5], [32, 9.8], [41, 11.5], end],
      [[3, 21], [10, 25], [18, 29], [30, 29], [44, 28.3], [54, 28], [58.5, 23], [57, 15], end],
      [[3, 6], [9, 8], [16, 11]], [[3, 34], [10, 32], [18, 29]],
      [[30, 29], [39, 34], [50, 34], [58, 30], [58.5, 23]], [[32, 9.8], [36, 14], [44, 15.5], end],
    ];
    case "summits": return [
      [[3, 20], [12, 20], [19.5, 19.5], [22, 14], [28, 12.5], [33, 14.5], [36, 18.5], [43, 18.2], [48, 14.8], [53, 16.5], end],
      [[3, 21], [9, 24], [10, 31], [16, 33], [21, 30], [27, 27], [33, 24.5], [38, 22.5], [44, 24.5], [50, 26], [55, 23.5], end],
      [[3, 6], [9, 7], [15, 6], [21, 9], [22, 14]], [[3, 34], [7, 33], [10, 31]],
      [[33, 14.5], [32.8, 8], [38, 5], [44, 7], [49, 10], [54, 14], end],
      [[33, 24.5], [33.5, 33], [40, 35.3], [45, 33], [50, 30], [55, 23.5]],
    ];
    default: return [[[m.attack_w / 2, m.h / 2], [cx * 0.4, m.h * 0.54], [cx * 0.7, m.h * 0.44], end]];
  }
}

// All passes use the same irregular road widths. A distance field joins the
// branches without visible end caps and keeps plants off the compacted soil.
function layout(D) {
  if (layouts.has(D)) return layouts.get(D);
  const { w, h } = D.map, W = w * RES, H = h * RES;
  const cx = D.core.x + D.core.size / 2, cz = D.core.y + D.core.size / 2;
  const road = new Float32Array(W * H).fill(9);
  const routes = tracks(D.map, cx, cz).map((pts, i) => {
    const curve = new THREE.CatmullRomCurve3(pts.map(([x, z]) => new THREE.Vector3(x, 0, z)));
    const points = curve.getSpacedPoints(Math.ceil(curve.getLength() * 6));
    return points.map(({ x, z }, k) => {
      const a = points[Math.max(0, k - 1)], b = points[Math.min(points.length - 1, k + 1)];
      const d = a.distanceTo(b) || 1, nx = (a.z - b.z) / d, nz = (b.x - a.x) / d;
      const wobble = (noise2(k / 29, i, 75) - 0.5) * 0.47;
      x += nx * wobble;
      z += nz * wobble;
      const r = (i < 2 ? 1.08 : 0.64) * (0.72 + noise2(k / 21, i, 73) * 0.44 + noise2(k / 6, i, 77) * 0.13);
      const u = x * RES - 0.5, v = z * RES - 0.5, pad = r * RES * 2;
      const inv = 1 / (r * r * RES * RES);
      for (let j = Math.max(0, Math.ceil(v - pad)); j <= Math.min(H - 1, v + pad); j++) {
        const yy = (j - v) ** 2;
        for (let l = Math.max(0, Math.ceil(u - pad)); l <= Math.min(W - 1, u + pad); l++) {
          const at = j * W + l;
          road[at] = Math.min(road[at], ((l - u) ** 2 + yy) * inv);
        }
      }
      return { x, z, nx, nz, r };
    });
  });
  const distance = (x, z) => Math.sqrt(road[Math.floor(z * RES) * W + Math.floor(x * RES)]);
  const plants = scatter(D, distance, cx, cz);
  const data = { road, routes, cx, cz, plants };
  layouts.set(D, data);
  return data;
}

// Warped, overlapping washes of cool grass, straw, exposed loam and wheel-worn clay.
function soil(g, w, h, palette, road) {
  const W = w * RES, H = h * RES;
  const wash = g.createImageData(W, H), pixels = wash.data;
  const dark = [57, 118, 83].map((c, i) => c * 0.68 + palette.dark[i] * 0.32);
  const bright = [165, 186, 107].map((c, i) => c * 0.62 + palette.light[i] * 0.38);
  const rim = [palette.rim >> 16, (palette.rim >> 8) & 255, palette.rim & 255];
  const path = [203, 160, 114], loam = [154, 131, 86];
  for (let j = 0, p = 0; j < H; j++) for (let i = 0; i < W; i++, p++) {
    const x = (i + 0.5) / RES, z = (j + 0.5) / RES;
    const warp = noise2(x * 0.49, z * 0.45, 28);
    const u = x + 1.85 * warp + z * 0.31, v = z - 1.08 * warp - x * 0.24;
    const broad = noise2(u / 7, v / 5.3, 25);
    const patch = noise2(u / 1.95, v / 1.42, 16);
    const tuft = noise2(u * 1.77, v * 2.9, 49);
    const grit = noise2(x * 6.1, z * 8.3, 52);
    const fleck = rnd(i, j, 9);
    const dry = 0.48 * broad + 0.32 * patch + 0.2 * tuft;
    const grass = smooth(0.13, 0.88, dry);
    const bank = 0.9 * (1 - smooth(0, 1.4 + warp * 1.8, Math.min(w - x, z, h - z)));
    const edge = Math.sqrt(road[p]) + 0.41 * (tuft - 0.5) + 0.29 * (grit - 0.5) + 0.11 * (fleck - 0.5);
    const worn = 1 - smooth(0.63, 1.22, edge);
    const dust = (1 - smooth(0.86, 1.65, edge)) * 0.78;
    const dirt = Math.max(dust, 0.57 * smooth(0.7, 0.88, patch * 0.58 + tuft * 0.28 + grit * 0.14));
    const grain = 12 * (grit - 0.5) + 11 * (fleck - 0.5) + 9 * (tuft - 0.5);
    const clay = 21 * (patch - 0.5) + 13 * (tuft - 0.5) + 12 * (0.55 - edge);
    for (let c = 0; c < 3; c++) {
      const green = dark[c] + (bright[c] - dark[c]) * grass;
      const base = green + (loam[c] - green) * dirt;
      const soil = base + (path[c] + clay - base) * worn;
      pixels[p * 4 + c] = soil + (rim[c] - soil) * bank + grain;
    }
    pixels[p * 4 + 3] = 255;
  }
  g.putImageData(wash, 0, 0);
  g.drawImage(g.canvas, 0, 0, W, H, 0, 0, g.canvas.width, g.canvas.height);
}

// Tufts are painted in broken, wind-combed groups. A few come up through
// the edge of the road, and gravel collects along the same shoulders.
function strokes(g, w, h, road) {
  const count = w * h;
  for (const [seed, color] of [[4, "#254a392b"], [9, "#edebb52e"], [22, "#f5de872d"]]) {
    g.fillStyle = color;
    for (let i = 0; i < count * 2; i++) {
      const x = rnd(i, seed, 7) * w, z = rnd(i, seed, 8) * h;
      const d = road[Math.floor(z * RES) * w * RES + Math.floor(x * RES)];
      if (d < 1.18) continue;
      const lean = 0.2 + 0.95 * noise2(x * 0.4, z * 0.55, 55);
      const n = 2 + Math.floor(rnd(i, seed, 13) * 6);
      // Fill locally. A single map-wide path of scattered blades is very
      // expensive for the browser to tessellate at full texture resolution.
      g.beginPath();
      for (let j = 0; j < n; j++) {
        const u = x + 0.6 * (rnd(i, j, seed + 6) - 0.5), v = z + 0.36 * (rnd(i, j, seed + 23) - 0.5);
        const b = 0.038 + rnd(i, j, seed + 2) * 0.093;
        g.moveTo(u, v);
        g.lineTo(u + 0.06, v + 0.009);
        g.lineTo(u + b * (lean + rnd(i, j, 53) - 0.6), v - b);
        g.closePath();
      }
      g.fill();
    }
  }
}

function ruts(g, routes) {
  g.save();
  g.lineCap = "round";
  for (const [i, row] of routes.entries()) {
    // Wandering pairs of worn grooves, interrupted by rough ground and junctions.
    const spacing = i < 2 ? 0.39 : 0.26;
    for (const sign of [-1, 1]) {
      let prev;
      for (const [k, { x, z, nx, nz }] of row.entries()) {
        const d = sign * spacing + (noise2(k / 14, i, 11) - 0.5) * 0.26 + (rnd(i, k, sign) - 0.5) * 0.052;
        const u = x + d * nx, v = z + d * nz;
        const wear = smooth(0.12, 0.78, noise2(k / 13, i, 89)) * smooth(0, 14, Math.min(k, row.length - k));
        if (prev && wear > 0.05) {
          const a = 0.08 + 0.048 * rnd(k, i, 44);
          g.globalAlpha = wear * (i < 2 ? 0.84 : 0.54) * (0.63 + 0.37 * rnd(k, i, 991));
          g.beginPath();
          g.moveTo(...prev);
          g.lineTo(u, v);
          g.strokeStyle = "#8453374d";
          g.lineWidth = a * 2;
          g.stroke();
          if (rnd(k, sign, i) < 0.84) {
            // Alternating grouser marks with a sunlit lip of crushed dirt.
            g.lineWidth = 0.045 + 0.024 * rnd(k, i, 76);
            for (const side of [-1, 1]) {
              g.strokeStyle = side < 0 ? "#71442f8f" : "#f6d39a89";
              const t = side * 0.028;
              g.beginPath();
              g.moveTo(u - a * nx - t * nz, v - a * nz + t * nx);
              g.lineTo(u - (t + 0.034) * nz, v + (t + 0.034) * nx);
              g.lineTo(u + a * nx - t * nz, v + a * nz + t * nx);
              g.stroke();
            }
          }
        }
        prev = [u, v];
      }
    }
    g.globalAlpha = 1;
    row.forEach(({ x, z, nx, nz, r }, k) => {
      for (let j = 0; j < 5; j++) {
        const d = (rnd(k, j, i + 30) - 0.5) * 2.78 * r;
        const u = x + nx * d, v = z + nz * d, l = 0.02 + 0.11 * rnd(k, j, 11);
        g.fillStyle = j < 3 ? "#80533950" : "#fff3c880";
        g.beginPath();
        g.moveTo(u - l, v);
        g.lineTo(u - l * 0.47, v - l * 0.42);
        g.lineTo(u + l * 0.45, v - l * 0.37);
        g.lineTo(u + l * 0.24, v + l * 0.23);
        g.fill();
      }
    });
  }
  g.restore();
}

// Broken field paint. The four short brackets are stronger than the long perimeter.
function boundary(g, [x, z, right, bottom], color) {
  g.save();
  g.strokeStyle = color;
  g.setLineDash([0.55, 0.22, 0.18, 0.22]);
  g.lineWidth = 0.083;
  g.globalAlpha = 0.5;
  g.strokeRect(x + 0.05, z + 0.05, right - x - 0.1, bottom - z - 0.1);
  g.setLineDash([]);
  for (const a of [x, right]) for (const b of [z, bottom]) {
    const u = a === x ? 1 : -1, v = b === z ? 1 : -1;
    g.beginPath();
    g.moveTo(a + u * 1.24, b + v * 0.09);
    g.lineTo(a + u * 0.09, b + v * 0.09);
    g.lineTo(a + u * 0.09, b + v * 1.24);
    g.lineWidth = 0.15;
    g.globalAlpha = 0.82;
    g.stroke();
  }
  g.restore();
}

// Hand-set stones and concrete slabs, with varied cut corners and recessed joints.
function paving(g, w, h, dx, dz, shades, stagger) {
  g.fillStyle = "#6b655a";
  g.fillRect(0, 0, w, h);
  for (let j = 0; j * dz < h; j++) for (let i = 0; i * dx < w + dx; i++) {
    const x = (i - (stagger && j % 2 ? 0.5 : 0)) * dx + 0.014;
    const z = j * dz + 0.014;
    const cut = 0.025 + 0.056 * rnd(i, j, 20);
    const c = shades[Math.floor(rnd(i, j, 69) * shades.length)];
    g.fillStyle = c;
    g.beginPath();
    g.roundRect(x, z, dx - 0.028, dz - 0.028, cut);
    g.fill();
    g.lineWidth = 0.034;
    g.strokeStyle = "#362e312f";
    g.beginPath();
    g.moveTo(x + cut, z + 0.017);
    g.lineTo(x + dx - 0.05, z + 0.017);
    g.lineTo(x + dx - 0.05, z + dz - cut);
    g.stroke();
    g.strokeStyle = "#fffce86e";
    g.beginPath();
    g.moveTo(x + 0.018, z + cut);
    g.lineTo(x + 0.018, z + dz - 0.05);
    g.lineTo(x + dx - cut, z + dz - 0.05);
    g.stroke();
    for (let l = 0; l < 10; l++) {
      const px = x + rnd(i + j * 13, l, 14) * (dx - 0.14);
      const py = z + rnd(i + j * 13, l, 29) * (dz - 0.085);
      g.fillStyle = l % 2 ? "#e8d5a41c" : "#6e56331d";
      g.fillRect(px, py, 0.018 + rnd(i + j * 13, l, 8) * 0.13, 0.018 + 0.027 * rnd(l, i, 28));
    }
  }
}

function apron(g, w, h) {
  g.save();
  g.beginPath();
  g.rect(0, 0, w, h);
  g.clip();
  paving(g, w, h, w / 3, 2.5, ["#8295a1", "#899ea9", "#8298a7", "#8999a5", "#83939d"], false);
  g.fillStyle = "#236ba8bd";
  g.fillRect(0, 0, 0.73, h);
  g.fillRect(0, h / 2 - 1.48, w, 2.96);
  g.fillStyle = "#e7f2e7ac";
  g.fillRect(0.73, 0, 0.075, h);
  for (const dir of [-1, 1]) {
    g.save();
    g.translate(0, h / 2);
    g.scale(1, dir);
    g.fillRect(0, 1.48, w, 0.075);
    g.fillStyle = "#263f54";
    g.fillRect(0, h / 2 - 0.55, w, 0.55);
    g.strokeStyle = "#eac680";
    g.lineWidth = 0.27;
    g.beginPath();
    for (let x = 0; x < w + 1; x += 0.66) {
      g.moveTo(x, h / 2 - 0.55);
      g.lineTo(x - 0.43, h / 2);
    }
    g.stroke();
    for (let y = 2.45; y < h / 2 - 1; y += 5) {
      g.strokeStyle = "#effdecaf";
      g.lineWidth = 0.088;
      g.beginPath();
      g.moveTo(1.43, y - 0.8);
      g.lineTo(1.43, y + 0.8);
      g.moveTo(1.43, y);
      g.lineTo(w - 0.6, y);
      g.stroke();
      g.fillStyle = "#253949a5";
      for (let l = 0; l < 5; l++) g.fillRect(0.12, y + l * 0.135, 0.46, 0.076);
      g.fillStyle = "#fcda94ca";
      g.fillRect(w - 0.36, y - 0.19, 0.15, 0.38);
    }
    g.restore();
  }
  // Winged roundel on the pier access lane.
  g.save();
  g.translate(w * 0.51, h / 2);
  g.scale(w / 6, w / 6);
  g.fillStyle = "#255c98";
  g.strokeStyle = "#fff9db";
  g.lineWidth = 0.15;
  for (const k of [-1, 1]) {
    for (let i = 0; i < 3; i++) g.fillRect(k, i * 0.31 - 0.44, k * (1.25 - i * 0.26), 0.22);
  }
  g.beginPath();
  g.arc(0, 0, 1.25, 0, 2 * Math.PI);
  g.fill();
  g.stroke();
  g.fillStyle = "#fff9db";
  g.beginPath();
  for (let i = 0; i < 8; i++) {
    const r = i % 2 ? 0.44 : 0.99, a = i * Math.PI / 4;
    g.lineTo(r * Math.cos(a), r * Math.sin(a));
  }
  g.fill();
  g.restore();
  for (let i = 0; i < 8; i++) {
    const z = rnd(i, 17) * h;
    for (const lane of [-1, 1]) {
      g.strokeStyle = "#1630401d";
      g.lineWidth = 0.15;
      g.beginPath();
      g.moveTo(w + 0.2, z + lane * 0.43);
      g.quadraticCurveTo(w - 1, z + lane * 0.43, 2 + rnd(i, 32), z + lane * 0.43 + rnd(i, 22) * 1.5 - 0.75);
      g.stroke();
    }
  }
  g.restore();
  boundary(g, [0, 0, w, h], "#315f84");
}

function courtyard(g, cx, cz) {
  g.save();
  g.translate(cx, cz);
  const octagon = (r) => {
    g.beginPath();
    for (let i = 0; i < 8; i++) {
      const a = (i + 0.5) * TAU / 8;
      g.lineTo(r * Math.cos(a), r * Math.sin(a));
    }
    g.closePath();
  };
  octagon(3.84);
  g.lineJoin = "round";
  for (const [width, color] of [[0.56, "#5f543326"], [0.33, "#5440315e"], [0.15, "#554436ac"]]) {
    g.strokeStyle = color;
    g.lineWidth = width;
    g.stroke();
  }
  g.save();
  g.clip();
  g.translate(-3.55, -3.55);
  paving(g, 7.1, 7.1, 0.79, 0.47, ["#c2af91", "#d4c09c", "#c8b491", "#dfc7a6", "#c3ae93", "#ccbaa2"], true);
  g.restore();
  // Dark sandstone border with brass inlays and a small shield facing the camera.
  octagon(3.68);
  g.strokeStyle = "#7e6351";
  g.lineWidth = 0.31;
  g.stroke();
  g.setLineDash([0.655, 0.049]);
  g.lineWidth = 0.247;
  g.strokeStyle = "#b5977c";
  g.stroke();
  g.setLineDash([]);
  octagon(3.47);
  g.strokeStyle = "#ffedbad9";
  g.lineWidth = 0.052;
  g.stroke();
  for (const sign of [-1, 1]) {
    g.fillStyle = "#b7523db5";
    g.fillRect(-1.25, sign * 2.94 - 0.052, 2.5, 0.104);
    for (const x of [-1.4, 1.4]) {
      g.save();
      g.translate(x, sign * 2.94);
      g.rotate(Math.PI / 4);
      g.fillStyle = "#b25238";
      g.fillRect(-0.09, -0.09, 0.18, 0.18);
      g.restore();
    }
  }
  g.translate(0, 2.61);
  g.fillStyle = "#b74934";
  g.strokeStyle = "#ffecbd";
  g.lineWidth = 0.06;
  g.beginPath();
  g.moveTo(-0.49, -0.47);
  g.lineTo(0.49, -0.47);
  g.lineTo(0.43, 0.18);
  g.lineTo(0, 0.52);
  g.lineTo(-0.43, 0.18);
  g.closePath();
  g.fill();
  g.stroke();
  g.fillStyle = "#ffedc4";
  g.fillRect(-0.18, -0.18, 0.36, 0.32);
  for (const x of [-0.18, -0.04, 0.10]) g.fillRect(x, -0.27, 0.08, 0.11);
  g.restore();
}

export function groundMap(D, palette) {
  const { w, h, rocks, attack_w, build_zone } = D.map;
  const { road, routes, cx, cz, plants } = layout(D);
  const px = 48;
  return canvasTexture(w * px, h * px, (g) => {
    soil(g, w, h, palette, road);
    g.scale(px, px);
    strokes(g, w, h, road);
    ruts(g, routes);
    apron(g, attack_w, h);
    courtyard(g, cx, cz);
    // One path per layer: the rects of a mountain touch, and their shadows must not add up.
    for (let i = 0; i < 12; i++) {
      const pad = 0.02 + 0.74 * (i / 12) ** 2;
      g.fillStyle = "#352d260b";
      g.beginPath();
      for (const [x0, z0, x1, z1] of rocks) g.roundRect(x0 - pad, z0 - pad, x1 - x0 + pad * 2, z1 - z0 + pad * 2, pad + 0.12);
      g.fill();
    }
    // Local contact shadows tie the tiny stems to the paint without shadow-map shimmer.
    g.fillStyle = "#24382041";
    for (const { x, z, size } of plants) {
      g.beginPath();
      g.ellipse(x + size * 0.28, z + size * 0.2, size, size * 0.53, 0.32, 0, TAU);
      g.fill();
    }
    boundary(g, build_zone, "#b24a3b");
  });
}

export function addMeadow(scene, D, palette) {
  plant(scene, layout(D).plants, palette);
}
