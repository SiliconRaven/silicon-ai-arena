// Painted in cell coordinates. The paths, flowers and courtyard all share the
// ground texture so none of them hides units, mines, effects or range circles.
import { THREE, clamp, canvasTexture, noise2, rnd } from "../kit.js";

const TAU = Math.PI * 2;
export const BORDER = 9;

function dab(g, x, z, rx, rz, color, tilt = 0) {
  g.fillStyle = color;
  g.beginPath();
  g.ellipse(x, z, rx, rz, tilt, 0, TAU);
  g.fill();
}

function wash(g, w, h) {
  // Large patches of sun and shadow broken up by streaks of dry brush.
  const res = 7, pixels = g.createImageData(w * res, h * res);
  const tones = [[34,122,105], [59,161,104], [113,189,90], [169,211,85], [223,226,116]];
  for (let j = 0, k = 0; j < pixels.height; j++) for (let i = 0; i < pixels.width; i++) {
    const x = i / res, z = j / res;
    const cloud = noise2((x - z * 0.4) / 9, z / 6.8, 41);
    const drift = noise2(x / 2.8, z / 1.6, 8);
    const stroke = noise2(x / 0.62, (z + x * 0.26) / 0.24, 73);
    const edge = clamp((BORDER + 4 - Math.min(x, w - x, z, h - z)) / 7, 0, 1);
    const t = clamp(3.5 * cloud + 1.5 * drift + stroke * 0.5 - 0.51 - 1.43 * edge, 0, 3.999);
    const l = Math.floor(t);
    for (let c = 0; c < 3; c++) pixels.data[k++] = tones[l][c] * (1 + l - t) + tones[l + 1][c] * (t - l);
    pixels.data[k++] = 255;
  }
  g.putImageData(pixels, 0, 0);
  g.drawImage(g.canvas, 0, 0, pixels.width, pixels.height, 0, 0, g.canvas.width, g.canvas.height);
}

function meadow(g, w, h) {
  const glazes = ["#f3ed8038", "#0c797336", "#ffed972c", "#22895c30"];
  const blades = ["#ecfb99a0", "#16695071", "#ffef7da6", "#076c5f78"];
  for (let i = 0; i < w * h * 1.28; i++) {
    const x = rnd(i, 2) * w - BORDER, z = rnd(i, 3) * h - BORDER;
    const length = 0.22 + 1.5 * rnd(i, 42);
    const a = -0.5 + noise2(x / 4, z / 3) * 0.8;
    if (i % 3) for (let j = 0; j < 3; j++) {
      dab(g, x + 0.18 * j, z + 0.14 * j, length * (0.36 + 0.58 * rnd(i, j, 1)), 0.06 + rnd(i, j, 2) * 0.12, glazes[i % 4], a);
    }
    // Grass in little gusts, with a bright tip along the sunlit edge.
    for (let j = 0; j < 3 + i % 4; j++) {
      const u = x + rnd(i, j, 3) * 0.88, v = z + 0.48 * rnd(i, j, 4);
      const d = 0.06 + rnd(i, j, 5) * 0.17, lean = (rnd(i, j, 6) - 0.34) * d;
      g.beginPath();
      g.moveTo(u, v);
      g.quadraticCurveTo(u, v - d * 0.7, u + lean, v - d);
      g.lineTo(u + 0.074, v);
      g.fillStyle = blades[i % 4];
      g.fill();
    }
  }
}

function flowers(g, x, z, n, seed, size) {
  const bloom = ["#fffaf1", "#ffe34a", "#ff9eb0", "#fffbe5", "#ff8561", "#afc1ff"][seed % 6];
  for (let i = 0; i < n; i++) {
    const u = x + (rnd(seed, i, 50) - 0.5) * 1.5, v = z + (rnd(seed, i, 51) - 0.5) * 1.2;
    const s = size * (0.28 + rnd(seed, i, 52) * 0.82);
    dab(g, u, v + s, s * 1.42, s * 0.61, "#11594492", -0.3);
    dab(g, u - s, v + s * 0.5, s * 0.86, s * 0.38, "#50963e", 0.6);
    dab(g, u + s * 0.78, v + s * 0.3, s, s * 0.38, "#c8e855", -0.65);
    if (s < 0.08) dab(g, u, v, s, s, bloom);
    else {
      for (let j = 0; j < 5; j++) {
        const a = j * TAU / 5 + i;
        dab(g, u + Math.cos(a) * s * 0.58, v + Math.sin(a) * s * 0.58, s * 0.62, s * 0.49, bloom, a);
      }
      dab(g, u, v, s * 0.42, s * 0.42, "#f5a328");
    }
  }
}

// Each village road leads off the island through an opening in the wood.
function paths({ id, w, h }, end) {
  const west = [-8, h / 2];
  switch (id) {
    case "ridge": return [
      [west, [5,20], [13,15], [21,12], [30,13], [40,19], [49,17], end, [70,23]],
      [[5,20], [15,25], [22,28], [30,27], [40,19]],
      [[49,17], [52,9], [48,-8]], [[22,28], [37,34], [46,35], end],
      [[13,15], [11,7], [15,-8]], [[15,25], [9,33], [12,47]],
    ];
    case "canyon": return [
      [west, [4,20], [14,12], [23,11], [40,13], [51,13], end, [70,23]],
      [[4,20], [13,28], [22,30], [40,27], [50,28], end],
      [[14,12], [12,5], [15,-8]], [[40,13], [50,6], [48,-8]], [[22,30], [10,37], [12,47]],
    ];
    case "corner": return [
      [west, [9,20], [20,23], [32,29], [46,29], end, [71,31]],
      [[9,20], [20,11], [31,11], [42,16], [54,22], end],
      [[32,29], [39,23], [42,16], [49,7], [48,-8]],
      [[20,11], [21,3], [15,-8]], [[20,23], [11,32], [12,47]],
    ];
    case "outpost": return [
      [west, [6,20], [19,16], [26,19], [34,20], [41,25], end, [59,24], [71,27]],
      [[6,20], [17,25], [22,31], [33,33], [41,31], end],
      [[19,16], [30,10], [41,12], [47,18], end],
      [[41,12], [48,5], [48,-8]], [[22,31], [13,38], [12,47]], [[6,20], [10,9], [15,-8]],
    ];
    case "fork": return [
      [west, [5,18], [14,11], [24,9.5], [34,9.5], [43,12], end, [59,12], [71,17]],
      [[5,18], [10,26], [20,29.5], [36,28.5], [52,28.5], [58.5,23], [58,15], end],
      [[36,28.5], [41,35], [48,47]], [[14,11], [12,4], [15,-8]], [[10,26], [9,35], [12,47]],
    ];
    case "summits": return [
      [west, [5,20], [13,20], [20,19.5], [22,14], [28,12.5], [33,14.5], [36,18.5], [43,18.2], [48,14.5], [53,16], end, [70,23]],
      [[5,20], [9.5,25], [10,31.5], [17,33], [22,29.5], [33,25], [38,22.5], [44,24.5], [50,26.5], [55,24], end],
      [[33,14.5], [32.8,8], [38,5], [44,6], [44.5,-8]], [[9.5,25], [9,35], [10,47]], [[44,24.5], [44.5,35], [44.7,47]],
    ];
    default: return [[west, [w * 0.31,h * 0.47], [w * 0.6,h * 0.56], end, [w + 7,h * 0.52]]];
  }
}

function roads(g, map, end) {
  const routes = paths(map, end).map((pts, i) => {
    const line = new THREE.CatmullRomCurve3(pts.map(([x, z]) => new THREE.Vector3(x, 0, z)));
    const n = Math.ceil(8 * line.getLength());
    const points = line.getSpacedPoints(n);
    return points.map(({ x, z }, k) => {
      const p = points[Math.max(0, k - 1)], q = points[Math.min(n, k + 1)];
      const angle = Math.atan2(q.z - p.z, q.x - p.x);
      const width = (i === 0 ? 1.16 : i === 1 ? 0.93 : 0.65) * (0.81 + 0.45 * noise2(k / 13, i, 4));
      return { x, z, angle, width, dx: -Math.sin(angle), dz: Math.cos(angle) };
    });
  });
  // Stagger the edges of the washes independently so that trails bleed into the grass.
  for (const [radius, color] of [[1.63,"#ffc46761"], [1.32,"#d69b58aa"], [1.05,"#ecb86d"], [0.85,"#f7cd84"]]) {
    for (const row of routes) {
      g.beginPath();
      for (const dir of [-1, 1]) for (let j = 0; j < row.length; j++) {
        const { x, z, dx, dz, width } = row[dir === 1 ? j : row.length - j - 1];
        const d = dir * (radius * width + (rnd(j, dir, radius) - 0.5) * 0.22);
        g.lineTo(x + dx * d, z + dz * d);
      }
      g.fillStyle = color;
      g.fill();
    }
  }
  routes.forEach((row, i) => row.forEach(({ x, z, dx, dz, width, angle }, j) => {
    const d = (rnd(i, j, 70) - 0.5) * width * 2.6;
    const u = x + dx * d, v = z + dz * d;
    dab(g, u, v, 0.1 + 0.46 * rnd(i, j, 71), 0.06, j % 3 ? "#fff3b352" : "#c77e3e39", angle);
    if (j % 13 === 1 || j % 13 === 5 || j % 13 === 6) {
      // Worn chalk paving stones. Small breaks let the clay show through.
      const r = 0.07 + 0.24 * rnd(i, j, 72);
      g.save();
      g.translate(u, v);
      g.rotate(angle + rnd(i, j, 73) * 0.6);
      g.beginPath();
      g.roundRect(-r, -0.66 * r, 2 * r, 1.32 * r, r * 0.47);
      g.fillStyle = "#b36b447a";
      g.fill();
      g.beginPath();
      g.roundRect(-r, -0.83 * r, 1.98 * r, 1.27 * r, r * 0.45);
      g.fillStyle = j % 2 ? "#ffe5a9" : "#ffda8d";
      g.fill();
      g.restore();
    }
    if (j % 22 === 0) {
      const r = (rnd(i, j, 74) < 0.5 ? -1 : 1) * (width + 0.88);
      flowers(g, x + dx * r, z + dz * r, 5, i + j, 0.14);
    }
  }));
}

function courtyard(g, x, z, r, attack) {
  g.save();
  g.translate(x, z);
  g.scale(r, r);
  const trim = attack ? "#255dbe" : "#ca5146";
  dab(g, 0, 0, 1.12, 1.12, "#8f603936");
  dab(g, 0, 0, 1.04, 1.04, "#fdf1ae");
  dab(g, 0, 0, 1.01, 1.01, trim);
  dab(g, 0, 0, 0.95, 0.95, "#a3725c");
  for (let k = 0; k < 32; k++) {
    g.rotate(TAU / 32);
    g.fillStyle = ["#fff0c7", "#ffe1ad", "#eeba85", "#ffdda0"][Math.floor(rnd(k, 2) * 4)];
    g.beginPath();
    g.arc(0, 0, 0.945, 0, 0.185);
    g.arc(0, 0, 0.665, 0.185, 0, true);
    g.fill();
    if (k % 4 === 0) {
      for (const sign of [-1, 1]) dab(g, 0.8, sign * 0.095, 0.03, 0.08, trim, -0.86 * sign);
      dab(g, 0.85, 0, 0.085, 0.039, trim);
    }
  }
  dab(g, 0, 0, 0.68, 0.68, "#ffe178");
  dab(g, 0, 0, 0.656, 0.656, trim);
  for (let i = 0; i < 8; i++) {
    g.rotate(TAU / 8);
    dab(g, 0.35, 0, 0.22, 0.094, "#fff6cb");
  }
  dab(g, 0, 0, 0.19, 0.19, "#ffbd37");
  g.restore();
}

// Fine painted ribbon and leaves mark the two replay zones without a tile grid.
function ribbon(g, [x, z, x1, z1], color) {
  g.save();
  g.fillStyle = color + "15";
  g.fillRect(x, z, x1 - x, z1 - z);
  const corners = [[x,z], [x1,z], [x1,z1], [x,z1]];
  for (let i = 0; i < 4; i++) {
    const [u,v] = corners[i], [a,b] = corners[(i + 1) % 4];
    const length = Math.hypot(a - u, b - v);
    g.save();
    g.translate(u, v);
    g.rotate(i * TAU / 4);
    g.fillStyle = "#fff4b7";
    g.fillRect(0, 0, length, 0.18);
    g.fillStyle = color;
    g.fillRect(0, 0, length, 0.114);
    for (let j = 0; j < length; j += 2.4) {
      dab(g, j + 0.11, 0.09, 0.24, 0.17, color, 0.75);
      dab(g, j + 0.11, 0.09, 0.12, 0.08, "#fff4b7", 0.75);
      if (j + 0.8 < length) dab(g, j + 0.52, 0.24, 0.21, 0.072, color, -0.48);
    }
    g.restore();
  }
  g.restore();
}

export function paintMeadow({ map, core }) {
  const w = map.w + BORDER * 2, h = map.h + BORDER * 2;
  const x = core.x + core.size / 2, z = core.y + core.size / 2;
  const px = 36;
  return canvasTexture(w * px, h * px, (g) => {
    wash(g, w, h);
    g.scale(px, px);
    g.translate(BORDER, BORDER);
    meadow(g, w, h);
    for (let i = 0; i < w * h / 10; i++) {
      const u = rnd(i, 9) * w - BORDER, v = rnd(i, 11) * h - BORDER;
      const dense = Math.min(u, v, map.w - u, map.h - v) < 2;
      flowers(g, u, v, dense ? 13 : 7, i, dense ? 0.195 : 0.14);
    }
    roads(g, map, [x,z]);
    // A soft violet contact shadow under each outcrop.
    for (let i = 10; i > 0; i--) {
      const d = i * 0.11;
      g.fillStyle = "#212c5812";
      g.beginPath();
      for (const [x0,z0,x1,z1] of map.rocks) g.roundRect(x0 - d, z0 - d, x1 - x0 + 2 * d, z1 - z0 + 2 * d, d + 0.2);
      g.fill();
    }
    courtyard(g, x, z, 4.12, false);
    courtyard(g, map.attack_w * 0.5, map.h * 0.5, map.attack_w * 0.415, true);
    ribbon(g, [0, 0, map.attack_w, map.h], "#2163c7");
    ribbon(g, map.build_zone, "#c53d42");
    g.strokeStyle = "#fff9caba";
    g.lineWidth = 0.065;
    g.setLineDash([0.38, 0.22]);
    g.strokeRect(0, 0, map.w, map.h);
  });
}
