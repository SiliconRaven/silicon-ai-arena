// One baked albedo map for the entire airfield. Coordinates here are replay cells.
import { THREE, canvasTexture, clamp, noise2, rnd } from "../kit.js";

const TAU = 2 * Math.PI;
const BORDER = 14;

// Service routes and unpaved bypasses. The centre of the command post comes from
// the replay, as do the limits of the runway, perimeter markings and cuttings.
function roads(map, post) {
  const [x, z] = post;
  const exit = [map.w + BORDER, z];
  switch (map.id) {
    case "ridge": return [
      [[3, 12], [23, 12], [31, 12], [39, 19.5], post, exit],
      [[3, 28], [24, 28], [30, 28], [39, 19.5]],
      [[12, -5], [12, 12], [13, 23], [12, 28], [11, 42]],
      [[26, 3], [31, 12], [31, 28], [36, 34], [46, 35], [55, 29], post],
      [[35, 40], [40, 21], [40, 12], [46, 4], [53, 6], post],
    ];
    case "canyon": return [
      [[3, 13], [14, 13], [24, 10.5], [46, 10.5], [53, 12], post, exit],
      [[3, 27], [20, 27], [29, 30], [49, 30], [54, 28], post],
      [[8, -9], [9, 10], [8, 24], [13, 33], [21, 41]],
      [[23, 10], [23, 4], [15, 2], [6, 12]],
      [[40, 42], [42, 30], [33, 25], [22, 27]],
    ];
    case "outpost": return [
      [[3, 16], [19, 16], [25, 16], [36, z], post, exit],
      [[3, 28], [9, 28], [17, 23], [24, 23], [33, 27], [39, z]],
      [[9, -5], [12, 10], [19, 16], [32, 8], [39, 8], [47, 13], post],
      [[5, 39], [19, 35], [30, 34], [38, z], [39, 16], [47, 13]],
      [[45, 37], [55, 32], [56, 20], [48, 16]],
    ];
    case "corner": return [
      [[3, 11], [14, 11], [19, 11], [29, 21], [34, 26], [50, 26], post, exit],
      [[3, 24], [15, 24], [24, 30], [38, 31], [46, 26]],
      [[19, 11], [25, 7], [30, 11], [43, 16], [52, 16], post],
      [[12, -9], [9, 10], [10, 23], [7, 37], [21, 38], [24, 30]],
    ];
    case "fork": return [
      [[3, 11], [18, 9.5], [30, 9.5], [42, z], post, exit],
      [[3, 28], [24, 29], [50, 29], [58, 26], [58, 16], post],
      [[12, -5], [13, 10], [12, 28], [11, 42]],
      [[45, 42], [46, 34], [40, 29]], [[42, z], [46, 4], [54, 5], post],
    ];
    case "summits": return [
      [[3, 20], [20, 20], [22, 13.5], [33, 13.5], [36, 19], [43, 19], [48, 14.7], [55, 16], post, exit],
      [[3, 23], [9, 25], [10, 32], [19, 32], [24, 27], [33, 26], [38, 22.5], [50, 26], [55, 24], post],
      [[8, -9], [9, 6], [9, 25], [10, 42]],
      [[33, 13.5], [33, 5.5], [44, 5.5], [48, 14.7]], [[33, 26], [33, 35], [45, 35.5], [46, 28], [50, 26]],
    ];
    default: return [[[0, z], post, exit]];
  }
}

function stroke(g, points, width, color, dash = []) {
  g.beginPath();
  for (const [x, y] of points) g.lineTo(x, y);
  g.lineWidth = width;
  g.strokeStyle = color;
  g.setLineDash(dash);
  g.stroke();
  g.setLineDash([]);
}

function transport(g, routes) {
  const paths = routes.map((pts, i) => {
    const curve = new THREE.CatmullRomCurve3(pts.map(([x, z]) => new THREE.Vector3(x, 0, z)));
    const points = curve.getSpacedPoints(Math.ceil(curve.getLength() * 4));
    return (offset) => points.map(({ x, z }, k) => {
      const a = points[Math.max(0, k - 1)], b = points[Math.min(k + 1, points.length - 1)];
      const d = (offset + Math.sin(k / 13 + i) * (i > 1 ? 0.11 : 0)) / (a.distanceTo(b) || 1);
      return [x + (a.z - b.z) * d, z + (b.x - a.x) * d];
    });
  });
  g.lineJoin = "round";
  // Soft sand shoulders and rutted service roads.
  for (const [i, path] of paths.entries()) {
    const w = i === 0 ? 3.4 : i === 1 ? 2.45 : 1.15;
    for (const [scale, color] of [[1.75, "#59362017"], [1.32, "#693a281f"], [1.12, "#d0a27657"], [0.85, "#ecd09e60"]]) {
      stroke(g, path(0), w * scale, color);
    }
    if (i === 0) continue;
    for (const s of [-1, 1]) {
      const rut = path(s * 0.38);
      stroke(g, rut, 0.29, "#68422639");
      stroke(g, rut, 0.21, "#53362451", [0.062, 0.07]);
      stroke(g, path(s * 0.52), 0.05, "#ffe6b270");
      if (i === 1) stroke(g, path(s * 0.4 + 0.43), 0.21, "#60402034");
    }
  }
  const road = paths[0];
  // Faded bitumen, patched edges and two worn lanes.
  stroke(g, road(0), 2.92, "#39333078");
  stroke(g, road(0), 2.76, "#706e67e0");
  for (const s of [-1, 1]) {
    stroke(g, road(1.25 * s), 0.053, "#f5e4bdaf");
    for (const off of [0.36, 0.97]) stroke(g, road(off * s), 0.24, "#37333636");
  }
  stroke(g, road(0), 0.065, "#f3bb62ef", [1.05, 0.81]);
  // Repairs crossing both lanes.
  stroke(g, road(0), 2.7, "#27212054", [0.03, 2.93]);
}

function slabs(g, x, z, w, h, tile, color) {
  g.save();
  g.beginPath();
  g.rect(x, z, w, h);
  g.clip();
  g.fillStyle = color;
  g.fillRect(x, z, w, h);
  for (let i = 0; i < w; i += tile) for (let j = 0; j < h; j += tile) {
    g.fillStyle = rnd(i, j) > 0.5 ? "#fff3ce12" : "#161c2110";
    g.fillRect(x + i, z + j, tile, tile);
    const line = [[x + i, z + j + tile], [x + i, z + j], [x + i + tile, z + j]];
    stroke(g, line, 0.026, "#221e19a8");
    if (rnd(i, j, 1) < 0.36) {
      const p = [[x + i, z + j + tile * 0.7]];
      for (let k = 1; k < 10; k++) p.push([x + i + k * tile / 12, z + j + tile * (0.67 - k / 13) + rnd(i + j, k) * 0.27]);
      stroke(g, p, 0.027, "#2a25227f");
    }
  }
  g.restore();
}

function tarmac(g, map, cx, cz) {
  const { w, h, attack_w: lane } = map;
  slabs(g, -10, -10, w + 20, 9.2, 3, "#989285dd");
  slabs(g, -8, 0, lane + 8, h, 2, "#686b6b");
  slabs(g, w + 1, 2, 9, h - 4, 3, "#a29b8ddd");
  // White runway numbers and threshold stripes painted onto the blue staging area.
  g.save();
  for (const s of [1, -1]) {
    g.save();
    g.translate(lane / 2, s < 0 ? h : 0);
    g.scale(1, s);
    g.fillStyle = "#ede6cdd6";
    for (let i = 0; i < 10; i++) g.fillRect((i - 4.82) * lane * 0.08, 0.65, lane * 0.051, 1.9);
    g.textAlign = "center";
    g.font = "900 1.85px Arial";
    g.fillText("27", 0, 4.64);
    stroke(g, [[0, 5.2], [0, h * 0.5]], 0.13, "#fff3d4d0", [1.54, 1.22]);
    g.restore();
  }
  for (const x of [0.16, lane - 0.16]) {
    stroke(g, [[x, 0], [x, h]], 0.32, "#176ecc");
    stroke(g, [[x, 0], [x, h]], 0.08, "#e1eee9", [0.7, 0.27]);
  }
  for (let i = 0; i < 22; i++) {
    const v = rnd(i, 2) * h, x = lane / 2 + rnd(i, 4) * 2 - 1;
    stroke(g, [[x, v], [x + 0.22, v + 3 + rnd(i, 2) * 4]], 0.14, "#14151a2c");
  }
  g.restore();
  // Splayed corners of the apron, loading lines and painted warning bands.
  g.save();
  g.translate(cx, cz);
  g.beginPath();
  const apron = [[-4,-5.1],[4,-5.1],[5.3,-3.8],[5.3,3.8],[4,5.1],[-4,5.1],[-5.3,3.8],[-5.3,-3.8],[-4,-5.1]];
  stroke(g, apron, 0.48, "#513c2e55");
  g.clip();
  slabs(g, -5.35, -5.2, 10.7, 10.5, 1.78, "#a29b89");
  stroke(g, apron, 0.26, "#e3d7ac");
  for (const s of [-1, 1]) {
    stroke(g, [[4.8 * s, -3.2], [4.8 * s, 3.2]], 0.25, "#3b3531");
    stroke(g, [[4.8 * s, -3.2], [4.8 * s, 3.2]], 0.25, "#efb344", [0.24, 0.28]);
    for (let j = -3; j <= 3; j++) stroke(g, [[j, s * 4.86], [j, s * 4.34]], 0.045, "#fff1cada");
  }
  g.restore();
}

function blast(g, x, z, r, seed) {
  g.save();
  g.translate(x, z);
  g.scale(r, r);
  const ring = g.createRadialGradient(-0.09, -0.07, 0, 0, 0, 1.6);
  ring.addColorStop(0, "#1c1817dc");
  ring.addColorStop(0.26, "#302821ba");
  ring.addColorStop(0.44, "#463225ab");
  ring.addColorStop(0.53, "#76533a80");
  ring.addColorStop(0.60, "#ffdfaa68");
  ring.addColorStop(0.71, "#462c1c38");
  ring.addColorStop(1, "#38291e00");
  g.fillStyle = ring;
  g.fillRect(-2, -2, 4, 4);
  for (let i = 0; i < 70; i++) {
    const a = i * 2.4, c = Math.cos(a), s = Math.sin(a);
    const d = 0.61 + rnd(i, seed) * 0.52, u = 0.5 + rnd(seed, i, 2) * 1.5;
    stroke(g, [[d * c, d * s], [u * c, u * s]], 0.013 + rnd(seed, i) * 0.064, i % 4 ? "#392b1b42" : "#ffeab453");
    g.fillStyle = i % 5 ? "#3829199e" : "#e2d0b680";
    g.fillRect(c * d, s * d, 0.026 + rnd(i, 2) * 0.1, 0.07);
  }
  g.restore();
}

// Multi-scale wind-scoured soil plus directionally lit grit. Only the wash needs
// unique low-frequency noise over the whole scene. Reuse the high-frequency tile.
function wash(g, w, h) {
  const sw = w / 4, sh = h / 4, img = g.createImageData(sw, sh);
  for (let j = 0, p = 0; j < sh; j++) for (let i = 0; i < sw; i++) {
    const x = i / 7, y = j / 7;
    const clay = noise2(x / 8, y / 6, 7), gravel = noise2(x / 2.24, y / 1.85, 6);
    const drift = noise2(x * 0.96 + gravel, y * 1.94 - clay, 15);
    const n = 0.48 * clay + 0.31 * gravel + 0.15 * drift + 0.06 * rnd(i, j, 9);
    const soil = clamp((n - 0.27) * 2.1, 0, 1), red = clay * 23;
    img.data[p++] = 109 + soil * 89 + red;
    img.data[p++] = 95 + soil * 77 + red * 0.37;
    img.data[p++] = 74 + soil * 56;
    img.data[p++] = 255;
  }
  g.putImageData(img, 0, 0);
  g.drawImage(g.canvas, 0, 0, sw, sh, 0, 0, w, h);
}

function weather(g, width, height) {
  const tile = document.createElement("canvas");
  tile.width = tile.height = 384;
  const c = tile.getContext("2d"), img = c.createImageData(384, 384);
  for (let y = 0, p = 0; y < 384; y++) for (let x = 0; x < 384; x++) {
    const grain = (rnd(x, y, 80) - 0.5) * 49;
    const coarse = noise2(x * 0.17, y * 0.23, 19) * 33 + noise2(x / 22, y / 17, 24) * 29;
    const stone = rnd(x, y, 88) > 0.97 ? -39 : rnd(x + 1, y + 1, 88) > 0.97 ? 39 : 0;
    const light = 97 + coarse + grain + stone;
    img.data[p++] = light;
    img.data[p++] = light;
    img.data[p++] = light;
    img.data[p++] = 255;
  }
  c.putImageData(img, 0, 0);
  g.globalCompositeOperation = "overlay";
  g.fillStyle = g.createPattern(tile, "repeat");
  g.fillRect(0, 0, width, height);
}

export function airfield(D) {
  const { w, h, attack_w, rocks, build_zone: zone } = D.map;
  const cx = D.core.x + D.core.size / 2, cz = D.core.y + D.core.size / 2;
  const width = w + BORDER * 2, height = h + BORDER * 2, px = 28;
  const tex = canvasTexture(width * px, height * px, (g, tw, th) => {
    wash(g, tw, th);
    g.save();
    g.scale(px, px);
    g.translate(BORDER, BORDER);
    transport(g, roads(D.map, [cx, cz]));
    tarmac(g, D.map, cx, cz);
    for (let i = 0; i < 53; i++) {
      const x = attack_w + rnd(i, 21) * (w - attack_w), z = rnd(i, 18) * h;
      if (Math.hypot(x - cx, z - cz) < 5) continue;
      blast(g, x, z, 0.22 + rnd(i, 98) ** 2 * 1.26, i);
      if (i % 3 === 1) blast(g, x + 1.6, z - 1, 0.46, i + 34);
    }
    // Grime and chips on the command apron survive even in close-up.
    for (const [x, z, r] of [[-4, -2.6, 0.92], [1.7, 4.1, 0.54], [4, 2.2, 0.42], [-6.5, 2, 1.33]]) {
      blast(g, cx + x, cz + z, r, 104);
    }
    for (let i = 0; i < 8400; i++) {
      const x = rnd(i, 34) * (w + 10) - 5, z = rnd(i, 35) * (h + 8) - 4;
      const s = 0.022 + rnd(i, 36) ** 4 * 0.102;
      g.fillStyle = "#21170f6b";
      g.fillRect(x, z, s * 1.2, s * 0.68);
      g.fillStyle = "#f4dcb080";
      g.fillRect(x - s * 0.43, z - s * 0.43, s, s * 0.62);
    }
    for (const d of [0.81, 0.54, 0.33, 0.19, 0.085]) {
      g.fillStyle = "#281b1526";
      g.beginPath();
      for (const [x, z, x1, z1] of rocks) g.roundRect(x - d, z - d, x1 - x + 2 * d, z1 - z + 2 * d, d + 0.24);
      g.fill();
    }
    const [x, z, x1, z1] = zone;
    const stripe = [[x, z], [x1, z], [x1, z1], [x, z1], [x, z]];
    stroke(g, stripe, 0.19, "#f9d8b3c2");
    stroke(g, stripe, 0.18, "#b23021e6", [0.95, 0.32]);
    for (const a of [x, x1]) for (const b of [z, z1]) {
      stroke(g, [[a + Math.sign(x + x1 - 2 * a) * 1.85, b], [a, b], [a, b + Math.sign(z + z1 - 2 * b) * 1.85]], 0.31, "#bf2d1f");
    }
    g.restore();
    weather(g, tw, th);
  });
  const surface = new THREE.Mesh(new THREE.PlaneGeometry(width, height),
    new THREE.MeshStandardMaterial({ map: tex, roughness: 0.97 }));
  surface.position.set(w / 2, 0, h / 2);
  surface.rotation.x = -Math.PI / 2;
  surface.receiveShadow = true;
  return surface;
}
