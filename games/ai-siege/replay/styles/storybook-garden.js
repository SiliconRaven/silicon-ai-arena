// The floating orchard. Scatter is generated once per map, with one instanced
// draw per kind of plant, including the individual petals on each canopy.
import { THREE, Model, mat, noise2, rnd } from "../kit.js";
import { BORDER, paintMeadow } from "./storybook-meadow.js";

const TAU = Math.PI * 2;
const TREES = [
  [0x9a3e65, 0xe66986, 0xff9ca7, 0xffcfbb, 0xfff3dd],
  [0x105656, 0x228566, 0x6bb43f, 0xbada46, 0xecf897],
  [0x185155, 0x157665, 0x35a66d, 0x73cc70, 0xd5ef70],
  [0xaa4925, 0xe67325, 0xffb536, 0xffd954, 0xfff599],
];

function plant(palette, shrub) {
  const tree = new Model();
  const bud = new THREE.OctahedronGeometry(1);
  const base = shrub ? 0.06 : 1.15;
  if (!shrub) {
    tree.cyl(0.109, 0.19, 1.39, 0, 0.66, 0, 0x673a3b, { seg: 7, rz: -0.07 });
    for (let i = 0; i < 3; i++) {
      const a = i * TAU / 3;
      tree.cyl(0.065, 0.099, 0.76, 0.27 * Math.cos(a), 0.94, -0.27 * Math.sin(a), 0x71393c,
        { seg: 6, ry: a, rz: -0.9 });
    }
  }
  // Overlapping banks of flowers, graded from cool inner shapes to warm tips.
  const n = shrub ? 4 : 12;
  for (let i = 0; i < n; i++) {
    const level = Math.floor(i / (shrub ? 3 : 5));
    const a = i * 2.4, d = (level === 0 ? 0.56 : shrub ? 0 : level === 1 ? 0.37 : 0.12);
    const r = 0.48 + 0.23 * rnd(i, 2) - level * 0.04;
    const x = d * Math.cos(a), z = d * Math.sin(a);
    const y = base + level * 0.39 + 0.24 * rnd(i, 1);
    const geo = new THREE.SphereGeometry(r, shrub ? 5 : 7, shrub ? 3 : 5);
    tree.add(geo, palette[level + 1], mat(x, y, z, 0, a, 0, 1, 0.8, 1));
    const { color, position } = tree.parts.at(-1).attributes;
    const dark = new THREE.Color(palette[level]), light = new THREE.Color(palette[level + 2]);
    for (let v = 0; v < position.count; v++) {
      const f = (position.getY(v) - y) / r;
      if (f > 0.38 || f < -0.16) {
        const c = f > 0 ? light : dark;
        color.setXYZ(v, c.r, c.g, c.b);
      }
    }
    for (let j = 0; j < (shrub ? 2 : 5); j++) {
      const b = j * 2.4 + i, t = 0.2 + 0.95 * rnd(i, j, 9);
      const radius = r * 0.99 * Math.cos(t);
      // Tiny contrasting blossom clusters break up the round silhouette.
      const s = r * (0.09 + 0.14 * rnd(i,j,10));
      tree.add(bud, palette[j % 3 ? 3 : 4], mat(x + radius * Math.cos(b),
        y + r * 0.79 * Math.sin(t), z + radius * Math.sin(b), 0, b, -0.4, s, s * 0.72, s));
    }
  }
  return tree.geometry();
}

function flowerBed() {
  const bed = new Model();
  const leaf = new THREE.TetrahedronGeometry(1);
  for (let i = 0; i < 5; i++) {
    const a = i * 2.4, d = 0.62 * rnd(i, 1), x = d * Math.cos(a), z = d * Math.sin(a);
    const y = 0.28 + rnd(i, 2) * 0.33;
    bed.cyl(0.035, 0.05, y, x, y * 0.5, z, 0x429249, { seg: 3, open: true });
    for (const dir of [-1, 1]) {
      bed.add(leaf, dir < 0 ? 0x81b93e : 0xc3de47, mat(x + dir * 0.09, y * 0.4, z, 0, 0, dir * 0.76, 0.23, 0.095, 0.09));
    }
    bed.cyl(0.14, 0, 0.14, x, y, z, i % 2 ? 0xff633f : 0xffec6a, { seg: 5 });
    bed.add(leaf, 0xfffcdb, mat(x, y + 0.071, z, 0, 0, 0, 0.1, 0.07, 0.09));
  }
  return bed.geometry();
}

// Two windmills and the cottages by the north wood, moved aside where a mountain reaches the wood.
export function homes({ map, settle }) {
  return [[0.2, 2.4], [0.47, 1.6], [0.78, 2.4]].map(([p, half]) => settle(map.w * p, -2.7, half, 1.4));
}

function orchard(terrain, D) {
  const { map, lowRocks } = D, built = homes(D);
  const patches = Array.from({ length: 8 }, () => []);
  function grow(type, x, y, z, r) {
    const list = patches[type];
    list.push(mat(x, y, z, 0, list.length * 2.4, 0, r, r, r));
  }
  // Stand woody plants beyond the field line. At the near edge keep the
  // silhouettes low so that even the corner fortress is always readable.
  for (let side = 0; side < 4; side++) {
    const length = side < 2 ? map.w : map.h;
    for (let i = 0; i < length * 1.9; i++) {
      const seed = i + side * 251, d = 0.45 + rnd(seed, 1) * 3.19;
      const t = i / 1.9 + rnd(seed, 2) * 0.68;
      const x = [t, t, -d, map.w + d][side], z = [-d, map.h + d, t, t][side];
      if (side >= 2 && Math.abs(z - map.h / 2) < 2.48) continue;
      if (side === 0 && built.some((at) => at !== null && Math.abs(x - at) < 2.6)) continue;
      if (!D.fits(x, z, 0.8)) continue;
      if (i % 3 === 0 && d > 1.73 && side !== 1 && noise2(t / 6, side, 7) > 0.19) {
        grow([0,2,1,1,0,3,2][Math.floor(rnd(seed, 3) * 7)], x, 0, z, 0.76 + rnd(seed, 4) * 0.57);
      } else if (i % 2) {
        grow(4 + seed % 3, x, 0, z, Math.min(d * 0.75, 0.48 + rnd(seed, 5) * 0.49));
      } else {
        grow(7, x, 0, z, Math.min(d, 0.64 + rnd(seed, 7) * 0.77));
      }
    }
  }
  // Divide each rock's footprint into limestone columns with a common base.
  // All columns and every tree trunk stay inside the supplied rectangle.
  for (const [left, near, right, far] of lowRocks) {
    const w = right - left, h = far - near;
    terrain.box(w, 0.29, h, left + w / 2, 0.14, near + h / 2, 0x604e6c, { r: 0.11, seg: 3 });
    const nx = Math.max(1, Math.round(w / 2.5)), nz = Math.max(1, Math.round(h / 2.5));
    const dx = w / nx, dz = h / nz;
    for (let i = 0; i < nx; i++) for (let j = 0; j < nz; j++) {
      const seed = left + near * 117 + i * 31 + j * 101;
      const x = left + dx * (i + 0.5), z = near + dz * (j + 0.5);
      const rise = 0.72 + rnd(seed, 23) * 0.48;
      const layers = [
        [1.01, 0.54, 0.23, 0x8e7893], [0.95, 0.3, 0.54, 0xc19d96],
        [0.88, 0.42, 0.73, 0xe3bd9e], [0.91, 0.17, 0.96, 0x61884a],
        [0.84, 0.15, 1.05, 0xaece44],
      ];
      for (const [s, thickness, y, c] of layers) {
        terrain.box(dx * s, rise * thickness, dz * s, x, y * rise, z, c,
          { r: Math.min(0.24, rise * thickness * 0.48), seg: 3 });
      }
      const radius = Math.min(dx, dz) * 0.31;
      if (rnd(seed, 24) > 0.24) grow(seed % 3 ? 0 : 1, x, 1.09 * rise, z, Math.min(0.77, radius));
      for (let k = 0; k < 5; k++) {
        const a = k * 2.4 + seed;
        const u = x + 0.31 * dx * Math.cos(a), v = z + 0.31 * dz * Math.sin(a);
        grow(k % 2 ? 7 : 4 + seed % 3, u, 1.04 * rise, v, k % 2 ? 0.59 : 0.39);
      }
    }
  }
  return patches;
}

function island(scene, D, material) {
  const { w, h } = D.map;
  // Rounded headlands joined by a scalloped lip. ShapeGeometry triangulates
  // the top, then the rocks and trailing vines start on that same contour.
  const rim = [];
  for (const [cx, cz, dx, dz, length] of [[0,0,1,0,w], [w,0,0,1,h], [w,h,-1,0,w], [0,h,0,-1,h]]) {
    for (let i = 0; i < 8; i++) {
      const a = (i / 8 - 1) * Math.PI / 2;
      const u = Math.cos(a) * 5, v = Math.sin(a) * 5;
      rim.push([cx + u * dz + v * dx, cz - u * dx + v * dz]);
    }
    for (let i = 0; i < length; i++) {
      const d = 4.65 + 1.71 * noise2(i / 3, cx + cz, 3) + 0.35 * rnd(i, length);
      rim.push([cx + i * dx + d * dz, cz + i * dz - d * dx]);
    }
  }
  const top = new THREE.ShapeGeometry(new THREE.Shape(rim.map(([x, z]) => new THREE.Vector2(x, -z))));
  top.rotateX(-Math.PI / 2);
  const { position, uv } = top.attributes;
  for (let i = 0; i < position.count; i++) {
    uv.setXY(i, (position.getX(i) + BORDER) / (w + 2 * BORDER), 1 - (position.getZ(i) + BORDER) / (h + 2 * BORDER));
  }
  const field = new THREE.Mesh(top, new THREE.MeshLambertMaterial({ map: paintMeadow(D) }));
  field.receiveShadow = true;
  scene.add(field);
  // A continuous skin, two triangles per edge and stratum.
  const earth = new Model(), sides = [];
  for (let i = 0; i < rim.length; i++) {
    const [x,z] = rim[i], depth = 4.6 + 1.52 * noise2(i / 4, 8);
    const levels = [[0,0], [0.09,-0.28], [0.02,-0.61], [-0.13,-1.42], [-0.24,-1.64], [-2,-depth]];
    const a = Math.atan2(z - h / 2, x - w / 2);
    sides.push(levels.map(([d,y]) => [x + d * Math.cos(a), y, z + d * Math.sin(a)]));
  }
  const colors = [0x609838, 0x465b42, 0xb07767, 0xdd9c76, 0x745776];
  colors.forEach((color, level) => {
    const points = [];
    for (let i = 0; i < sides.length; i++) {
      const a = sides[i], b = sides[(i + 1) % sides.length];
      points.push(...a[level], ...b[level], ...a[level + 1], ...b[level], ...b[level + 1], ...a[level + 1]);
    }
    const skin = new THREE.BufferGeometry();
    skin.setAttribute("position", new THREE.Float32BufferAttribute(points, 3));
    earth.add(skin, color);
  });
  for (let i = 0; i < rim.length; i++) {
    const [x,z] = rim[i];
    if (i % 2 === 0) earth.sphere(0.28 + rnd(i, 57) * 0.32, x, -0.22, z,
      i % 3 ? 0x599a43 : 0x93bd37, { ico: 0, sy: 1.5 + rnd(i, 21), ry: i });
  }
  const soil = new THREE.Mesh(earth.geometry(), material);
  soil.receiveShadow = true;
  scene.add(soil);
}

export function garden(scene, D, material) {
  island(scene, D, material);
  const stone = new Model();
  const groups = orchard(stone, D);
  if (stone.parts.length) {
    const outcrops = new THREE.Mesh(stone.geometry(), material);
    outcrops.castShadow = outcrops.receiveShadow = true;
    scene.add(outcrops);
  }
  groups.forEach((instances, i) => {
    if (!instances.length) return;
    const geo = i === 7 ? flowerBed() : plant(TREES[i % 4], i >= 4);
    const trees = new THREE.InstancedMesh(geo, material, instances.length);
    instances.forEach((transform, j) => trees.setMatrixAt(j, transform));
    trees.castShadow = trees.receiveShadow = true;
    scene.add(trees);
  });
}
