// Coastal garrison. Toy owns the pivots, crew, silhouettes and animation.
import { THREE, Model, mat } from "../kit.js";
import toy from "./toy.js";
import { Facets, fortress } from "./archipelago-fort.js";
export { wall } from "./archipelago-fort.js";

const BLUE = { paint: 0x3889de, shade: 0x205999, tile: 0x336ec7, glaze: 0x67bcf6, light: 0xd8edff };
const RED = { paint: 0xef5740, shade: 0x9e393a, tile: 0xdf4539, glaze: 0xff8251, light: 0xffdbcb };
const INK = 0x30374d, STEEL = 0x626e83, ALLOY = 0xafbbc7;
const IVORY = 0xfff3d9, GOLD = 0xffbe42, GLASS = 0x236181;
const BOTH = [-1, 1], HALF_PI = Math.PI / 2;

// Reuse Toy's painted shell on each pivot, keeping the separate wheels,
// driver and animated groups intact even when the silhouette changes.
function finish(pivot, details, replace = false) {
  if (!details.parts.length) return;
  const shell = pivot.children.findLast(o => o.isMesh);
  if (!replace) details.parts.push(shell.geometry);
  shell.geometry = details.geometry();
}

function cannon(m, tip, y, radius, team) {
  const axis = { rz: HALF_PI, seg: 10 };
  m.cyl(radius, radius, radius * 0.55, tip - radius * 0.6, y, 0, team.paint, axis);
  m.cyl(radius * 0.63, radius * 0.63, 0.012, tip, y, 0, 0x151c2d, axis);
}

function antiTank(base, top, team) {
  const bevel = { seg: 8, ry: Math.PI / 8 };
  base.cyl(0.864, 0.91, 0.132, 0, 0.066, 0, INK, bevel);
  base.cyl(0.711, 0.886, 0.235, 0, 0.247, 0, team.paint, bevel);
  base.cyl(0.663, 0.709, 0.066, 0, 0.388, 0, STEEL, { seg: 24 });
  base.cyl(0.63, 0.655, 0.118, 0, 0.477, 0, team.shade, { seg: 24 });
  base.cyl(0.605, 0.631, 0.058, 0, 0.563, 0, team.paint, { seg: 24 });
  // Four canted braces bolted into the corners of the gun platform.
  for (let k = 0; k < 4; k++) {
    const a = (k + 0.5) * HALF_PI, x = Math.sin(a), z = Math.cos(a);
    base.box(0.343, 0.161, 0.493, 0.81 * x, 0.081, 0.81 * z, INK, { ry: a, r: 0.043 });
    base.box(0.264, 0.183, 0.476, 0.799 * x, 0.238, 0.799 * z, team.shade, { ry: a, rx: 0.44, r: 0.04 });
    base.box(0.192, 0.071, 0.334, 0.768 * x, 0.339, 0.768 * z, team.paint, { ry: a, rx: 0.44 });
    base.cyl(0.061, 0.068, 0.089, 0.927 * x, 0.271, 0.927 * z, ALLOY, { seg: 6 });
    const face = k * HALF_PI;
    for (let j = -1; j <= 1; j++) {
      base.box(0.059, 0.036, 0.172, 0.748 * Math.sin(face) + 0.107 * j * Math.cos(face),
        0.236, 0.748 * Math.cos(face) - 0.107 * j * Math.sin(face), INK, { ry: face, rx: 0.971 });
    }
  }
  for (let k = 0; k < 16; k++) {
    const a = k * Math.PI / 8;
    base.box(0.051, 0.069, 0.069, 0.564 * Math.sin(a), 0.586, 0.564 * Math.cos(a), k % 4 ? STEEL : GOLD, { ry: a });
  }
  // Stepped recoil jacket and brass ferrules. The bore ends at Toy's muzzle.
  cannon(top, 1.575, 0.8, 0.154, team);
  const axis = { rz: -HALF_PI };
  top.cyl(0.141, 0.192, 0.425, 0.603, 0.8, 0, STEEL, axis);
  for (const [x, r, length, tint] of [
    [0.488, 0.197, 0.071, INK], [0.708, 0.17, 0.044, ALLOY],
    [0.81, 0.156, 0.054, INK], [1.32, 0.119, 0.05, GOLD],
  ]) top.cyl(r, r, length, x, 0.8, 0, tint, axis);
  top.cyl(0.476, 0.516, 0.079, 0, 0.597, 0, INK, { seg: 18 });
  top.cyl(0.164, 0.176, 0.08, -0.1, 1.01, 0, team.shade);
  top.cyl(0.182, 0.195, 0.051, -0.1, 0.992, 0, STEEL);
  for (const i of BOTH) {
    top.box(0.472, 0.214, 0.099, -0.054, 0.784, i * 0.447, team.paint, { r: 0.043 });
    for (const x of [-0.191, -0.108]) top.box(0.034, 0.12, 0.036, x, 0.78, i * 0.493, team.shade, { rz: -0.25 });
    top.cyl(0.129, 0.129, 0.094, 0.169, 0.789, i * 0.464, STEEL, { rx: HALF_PI });
    top.cyl(0.071, 0.071, 0.052, 0.169, 0.789, i * 0.516, GOLD, { rx: HALF_PI, seg: 6 });
    top.box(0.206, 0.089, 0.125, 0.171, 0.985, i * 0.202, INK, { r: 0.025 });
    top.box(0.038, 0.049, 0.081, 0.268, 0.99, i * 0.202, 0x7be6ff);
  }
}

export function building(type, side, size, s, ctx) {
  const piece = toy.building(type, side, size, s, ctx);
  const base = new Model(), top = new Model(), team = side === "attack" ? BLUE : RED;
  if (type === "core") return fortress(piece, team);
  if (type === "mg_tower") {
    base.cyl(0.44, 0.46, 0.16, 0, 0.09, 0, STEEL);
    base.cyl(0.414, 0.38, 0.07, 0, 1.017, 0, team.shade);
    base.cyl(0.435, 0.435, 0.046, 0, 1.189, 0, GOLD);
    for (const i of BOTH) {
      base.box(0.11, 0.26, 0.07, 0, 0.77, i * 0.4, INK);
      base.box(0.07, 0.26, 0.11, i * 0.4, 0.77, 0, INK);
      base.box(0.195, 0.056, 0.135, 0, 0.618, i * 0.39, ALLOY);
      base.box(0.135, 0.056, 0.195, i * 0.39, 0.618, 0, ALLOY);
      top.cyl(0.057, 0.057, 0.119, 0.417, 1.34, i * 0.08, STEEL, { rz: HALF_PI, seg: 8 });
    }
    top.cyl(0.33, 0.33, 0.085, 0, 1.26, 0, STEEL);
    top.box(0.16, 0.14, 0.32, 0.26, 1.35, 0, team.shade, { r: 0.03 });
  } else if (type === "aa_gun") {
    base.cyl(0.9, 0.91, 0.09, 0, 0.055, 0, STEEL, { seg: 24 });
    base.cyl(0.567, 0.606, 0.08, 0, 0.37, 0, team.shade, { seg: 18 });
    for (let k = 0; k < 8; k++) {
      const a = (k + 0.5) * Math.PI / 4;
      base.cyl(0.055, 0.064, 0.04, 0.74 * Math.cos(a), 0.354, 0.74 * Math.sin(a), STEEL, { seg: 6 });
    }
    top.cyl(0.25, 0.25, 0.86, 0, 0.67, 0, team.shade, { rx: HALF_PI });
    for (const i of BOTH) {
      top.cyl(0.14, 0.14, 0.06, 0, 0.67, i * 0.44, ALLOY, { rx: HALF_PI });
      top.cyl(0.077, 0.077, 0.05, 0, 0.67, i * 0.464, INK, { rx: HALF_PI, seg: 6 });
      top.cyl(0.09, 0.09, 0.32, 0.29, 0.94, i * 0.2, STEEL, { rz: 0.75 - HALF_PI });
      top.cyl(0.075, 0.075, 0.058, 0.63, 1.26, i * 0.2, GOLD, { rz: 0.75 - HALF_PI });
      base.box(0.17, 0.04, 0.25, i * 0.69, 0.34, 0, IVORY);
    }
  } else if (type === "at_gun") {
    antiTank(base, top, team);
  } else if (type === "missile") {
    base.box(1.73, 0.12, 1.73, 0, 0.08, 0, team.shade, { r: 0.06 });
    for (const i of BOTH) for (const j of BOTH) {
      base.cyl(0.106, 0.116, 0.077, i * 0.598, 0.325, j * 0.598, STEEL, { seg: 10 });
      base.cyl(0.064, 0.066, 0.044, i * 0.598, 0.381, j * 0.598, ALLOY, { seg: 6 });
    }
    for (const i of BOTH) {
      base.box(0.388, 0.102, 0.084, 0, 0.216, i * 0.835, team.shade);
      base.box(0.084, 0.102, 0.388, i * 0.835, 0.216, 0, team.shade);
      for (const j of [-1, 0, 1]) {
        base.box(0.055, 0.078, 0.04, j * 0.106, 0.216, i * 0.874, INK, { rz: 0.22 });
        base.box(0.04, 0.078, 0.055, i * 0.874, 0.216, j * 0.106, INK, { rx: 0.22 });
      }
    }
    base.cyl(0.54, 0.57, 0.16, 0, 0.4, 0, STEEL);
    for (const i of BOTH) top.box(0.105, 0.59, 1.03, i * 0.24, 0.7 + i * 0.088, 0, team.shade, { rz: 0.35 });
  }
  finish(piece.root, base, type === "at_gun");
  finish(piece.turret, top);
  return piece;
}

function tank(body, top, team) {
  for (const i of BOTH) {
    for (let k = -2; k <= 2; k++) {
      body.cyl(0.094, 0.094, 0.04, k * 0.205, 0.145, i * 0.438, INK, { rx: HALF_PI, seg: 10 });
      body.cyl(0.052, 0.052, 0.02, k * 0.205, 0.145, i * 0.46, ALLOY, { rx: HALF_PI, seg: 8 });
    }
    body.box(1.065, 0.105, 0.21, 0, 0.306, i * 0.36, team.paint, { r: 0.035 });
    // Break the track run into shoes at the exposed ends. The raised armour
    // plates leave room for the hatch and the original commander.
    for (const x of BOTH) for (let k = 0; k < 3; k++) {
      const a = (k - 1) * 0.651;
      body.box(0.035, 0.054, 0.172, x * (0.442 + 0.111 * Math.cos(a)), 0.15 + 0.105 * Math.sin(a),
        i * 0.356, INK, { rz: x * a });
    }
    for (let k = -1; k <= 1; k++) {
      body.box(0.187, 0.093, 0.116, 0.222 * k - 0.132, 0.352, i * 0.398, k === 0 ? team.tile : team.paint, { r: 0.017, seg: 2 });
    }
    body.box(0.095, 0.113, 0.218, 0.29, 0.308, i * 0.36, IVORY);
    body.cyl(0.059, 0.065, 0.064, 0.503, 0.365, i * 0.165, STEEL, { rz: -HALF_PI, seg: 8 });
    body.cyl(0.041, 0.041, 0.027, 0.541, 0.365, i * 0.165, GOLD, { rz: -HALF_PI, seg: 8 });
    body.box(0.053, 0.061, 0.086, -0.51, 0.302, i * 0.179, 0xff6945);
    top.box(0.24, 0.1, 0.05, -0.02, 0.56, i * 0.22, team.shade, { r: 0.02 });
    top.box(0.066, 0.066, 0.024, -0.02, 0.56, i * 0.244, IVORY, { rz: Math.PI / 4 });
  }
  for (const x of [-0.44, -0.38, -0.32]) body.box(0.033, 0.04, 0.33, x, 0.447, 0, team.shade);
  top.torus(0.135, 0.029, -0.09, 0.676, 0, team.shade, { rx: HALF_PI, rs: 5, ts: 12 });
  top.cyl(0.088, 0.098, 0.17, 0.27, 0.58, 0, STEEL, { rz: -HALF_PI });
  top.cyl(0.074, 0.074, 0.037, 0.36, 0.58, 0, ALLOY, { rz: -HALF_PI, seg: 10 });
  cannon(top, 0.792, 0.58, 0.086, team);
}

function wing(f, team, side, tail) {
  // The leading edge sweeps back faster than the trailing edge. Both
  // halves have their own cambered top, underside and separate flaps.
  const p = (span, chord, dy) => {
    const front = tail ? -0.267 - 0.219 * span : 0.34 - 0.422 * span;
    const back = tail ? -0.534 - 0.087 * span : -0.318 - 0.033 * span;
    return [front + (back - front) * chord, (tail ? 0.059 : 0) + dy, side * (0.092 + span * (tail ? 0.244 : 0.557))];
  };
  const panel = (color, a, b, c, d) => side > 0 ? f.face(color, a, b, c, d) : f.face(color, d, c, b, a);
  const chords = [0, 0.131, 0.718, 0.757, 1], heights = [0, 0.021, 0.021, 0.018, 0.002];
  const sections = [0, 0.775, 0.884, 1];
  for (let k = 0; k < sections.length - 1; k++) {
    const u = sections[k], v = sections[k + 1];
    for (let j = 0; j < chords.length - 1; j++) {
      const a = chords[j], b = chords[j + 1], y = heights[j], h = heights[j + 1];
      const tint = k === 1 ? IVORY : [team.glaze, team.paint, team.shade, team.tile][j];
      panel(tint, p(u, a, y), p(u, b, h), p(v, b, h), p(v, a, y));
      if (v === 1) panel(team.shade, p(v, a, y), p(v, b, h), p(v, b, -0.025), p(v, a, -0.025));
    }
    panel(team.shade, p(u, 0, -0.025), p(v, 0, -0.025), p(v, 1, -0.025), p(u, 1, -0.025));
    panel(ALLOY, p(u, 0, -0.025), p(u, 0, 0), p(v, 0, 0), p(v, 0, -0.025));
    panel(team.shade, p(u, 1, 0.002), p(u, 1, -0.025), p(v, 1, -0.025), p(v, 1, 0.002));
  }
}

function jet(body, team) {
  const f = new Facets(), axis = { rz: -HALF_PI, seg: 14, sx: 0.916 };
  // A continuous fuselage from the exhaust shroud to the painted radome.
  const profile = [
    [-0.642, 0.098], [-0.556, 0.13, STEEL], [-0.507, 0.145, INK],
    [-0.26, 0.159, team.light], [-0.224, 0.163, team.shade], [0.287, 0.163, team.light],
    [0.453, 0.138, team.light], [0.506, 0.128, team.paint], [0.538, 0.12, GOLD],
    [0.744, 0.051, team.shade], [0.803, 0.009, INK],
  ];
  for (let k = 1; k < profile.length; k++) {
    const [xa, ra] = profile[k - 1], [xb, rb, color] = profile[k];
    body.cyl(rb, ra, xb - xa, (xa + xb) / 2, 0, 0, color, axis);
  }
  body.cyl(0.07, 0.07, 0.023, -0.641, 0, 0, GOLD, axis);
  // Tint the upper canopy to catch a broad sky reflection, with two ribs.
  const dome = new THREE.SphereGeometry(1, 16, 10).toNonIndexed();
  const colors = [], deep = new THREE.Color(0x102e52), sky = new THREE.Color(0x80eaff);
  const normals = dome.attributes.normal;
  for (let k = 0; k < normals.count; k++) {
    const shine = Math.max(0, normals.getY(k) - 0.19 * normals.getX(k)) ** 4;
    colors.push(...deep.clone().lerp(sky, Math.min(1, shine)).toArray());
  }
  dome.deleteAttribute("uv");
  dome.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
  body.parts.push(dome.applyMatrix4(mat(0.209, 0.107, 0, 0, 0, 0, 0.255, 0.149, 0.131)));
  for (const x of [0.064, 0.308]) {
    const r = 0.134 * Math.sqrt(1 - ((x - 0.209) / 0.255) ** 2);
    body.add(new THREE.TorusGeometry(r, 0.009, 4, 14, Math.PI), INK, mat(x, 0.107, 0, 0, HALF_PI, 0, 1, 1.135, 1));
  }
  for (const i of BOTH) {
    wing(f, team, i, false);
    wing(f, team, i, true);
    body.cyl(0.093, 0.057, 0.429, -0.045, -0.006, i * 0.164, team.paint, axis);
    body.cyl(0.094, 0.092, 0.044, 0.188, -0.006, i * 0.164, ALLOY, axis);
    body.cyl(0.066, 0.066, 0.017, 0.214, -0.006, i * 0.164, INK, axis);
    body.cyl(0.087, 0.087, 0.008, -0.074, 0.023, i * 0.405, IVORY);
    body.cyl(0.047, 0.047, 0.008, -0.074, 0.03, i * 0.405, team.shade);
    body.cyl(0.028, 0.026, 0.309, -0.211, -0.004, i * 0.644, team.shade, axis);
    body.sphere(0.031, -0.05, 0, i * 0.644, GOLD, { seg: 8, rings: 4 });
  }
  // Swept vertical stabilizer with a contrasting cap.
  const fin = (t, front, i) => [(front ? -0.219 - 0.247 * t : -0.537 - 0.058 * t), 0.1 + 0.271 * t, i * (0.036 - 0.021 * t)];
  for (const [a, b, color] of [[0, 0.611, team.paint], [0.611, 0.797, IVORY], [0.797, 1, team.shade]]) {
    for (const i of BOTH) {
      f.face(color, fin(a, i < 0, i), fin(a, i > 0, i), fin(b, i > 0, i), fin(b, i < 0, i));
      f.face(color, fin(a, i > 0, i), fin(a, i > 0, -i), fin(b, i > 0, -i), fin(b, i > 0, i));
    }
  }
  f.face(GOLD, fin(1, false, 1), fin(1, true, 1), fin(1, true, -1), fin(1, false, -1));
  body.parts.push(f.geometry());
}

export function unit(type, side, s, ctx, module) {
  const piece = toy.unit(type, side, s, ctx, module);
  const body = new Model(), top = new Model(), team = side === "defense" ? RED : BLUE;
  if (type === "tank") tank(body, top, team);
  else if (type === "jet") jet(body, team);
  else if (type === "gun_truck" || type === "car") {
    const truck = type === "gun_truck";
    for (const i of BOTH) {
      for (const x of truck ? [-0.32, 0, 0.32] : [-0.28, 0.28]) {
        body.cyl(0.077, 0.077, 0.02, x, 0.135, i * (truck ? 0.36 : 0.34), ALLOY, { rx: HALF_PI, seg: 8 });
      }
      body.box(0.055, 0.07, 0.085, truck ? 0.493 : 0.411, 0.33, i * 0.146, GOLD);
      body.box(0.18, 0.1, 0.035, truck ? 0.36 : 0.2, truck ? 0.605 : 0.514, i * (truck ? 0.25 : 0.213), GLASS);
    }
    body.box(0.04, 0.102, 0.37, truck ? 0.504 : 0.344, truck ? 0.605 : 0.514, 0, GLASS);
    body.box(0.84, 0.08, truck ? 0.606 : 0.553, 0, 0.318, 0, truck ? team.shade : team.paint);
    if (truck) top.cyl(0.209, 0.213, 0.055, -0.15, 0.52, 0, team.shade);
  }
  finish(piece.hull, body, type === "jet");
  finish(piece.turret, top);
  return piece;
}
