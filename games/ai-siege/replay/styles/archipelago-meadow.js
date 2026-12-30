// Short bent blades, scattered flowers and chips of stone. All static, one draw.
import { THREE, noise2, rnd } from "../kit.js";

const TAU = Math.PI * 2;

export function scatter(D, distance, cx, cz) {
  const { w, h, attack_w, rocks } = D.map;
  const blocked = [...rocks];
  for (const { x, y, size } of D.bStatic.values()) blocked.push([x, y, x + size, y + size]);
  for (const { x, y } of D.mines) blocked.push([x, y, x + 1, y + 1]);
  // Keep the taller details out of the replay's actual vehicle paths, even
  // where a tank strays from the painted trails. Aircraft don't flatten grass.
  const scale = 4, stride = w * scale;
  const swept = new Uint8Array(stride * h * scale);
  for (const f of D.frames) for (const u of f.units) {
    if (D.kinds.units[u[1]] === "jet") continue;
    const x = Math.floor(u[2] * scale / D.cell), y = Math.floor(u[3] * scale / D.cell);
    for (let j = Math.max(0, y - 3); j <= Math.min(y + 3, h * scale - 1); j++) {
      swept.fill(1, j * stride + Math.max(0, x - 3), j * stride + Math.min(stride, x + 4));
    }
  }
  const plants = [];
  for (let i = 0; i < w * h * 0.83; i++) {
    const u = rnd(i, 2, 45) * w, v = rnd(i, 2, 47) * h;
    const green = noise2(u / 3.2, v / 2.8, 59);
    const kind = rnd(i, 96) < 0.24 ? "chip" : green > 0.46 && rnd(i, 67) < 0.22 ? "bloom" : "tuft";
    const count = 2 + Math.floor(green * 4);
    for (let k = 0; k < count; k++) {
      const x = u + 1.18 * (rnd(i, k, 58) - 0.5), z = v + 0.78 * (rnd(i, k, 53) - 0.5);
      if (x < attack_w + 0.22 || x > w - 0.22 || z < 0.22 || z > h - 0.22) continue;
      if (Math.hypot(x - cx, z - cz) < 4.12 || distance(x, z) < 1.56) continue;
      if (swept[Math.floor(z * scale) * stride + Math.floor(x * scale)]) continue;
      if (blocked.some(([a, b, c, d]) => x >= a - 0.22 && x < c + 0.22 && z >= b - 0.22 && z < d + 0.22)) continue;
      if (kind === "chip" && distance(x, z) > 1.96 && green > 0.32) continue;
      const size = 0.065 + 0.092 * rnd(i, k, 76);
      plants.push({ x, z, kind, size, seed: i * 7 + k, group: i });
    }
  }
  return plants;
}

export function plant(scene, plants, palette) {
  const pos = [], col = [];
  const color = (c) => new THREE.Color(c);
  const greens = [0x537940, 0x98b74f, 0xd8cd71, 0x72954c, 0xb5ca63, 0x72a959].map(color);
  const root = color(0x355d38), heart = color(0xec9227);
  const petals = [0xffe399, 0xffc539, 0xfff9d1, 0xfff8e6, 0xd3cafe].map(color);
  const stones = [...palette.rock, 0xc3b38f, 0xc9ae8c].map(color);
  function face(a, b, c, ca, cb = ca, cc = ca) {
    pos.push(...a, ...b, ...c);
    col.push(ca.r, ca.g, ca.b, cb.r, cb.g, cb.b, cc.r, cc.g, cc.b);
  }
  for (const { x, z, kind, size: r, seed, group } of plants) {
    const angle = TAU * rnd(seed, 23);
    if (kind === "chip") {
      const shade = stones[seed % stones.length];
      const at = (i) => {
        const a = i * TAU / 5 + angle, d = (0.45 + 0.33 * rnd(seed, i % 5)) * r;
        return [x + Math.cos(a) * d, 0, z + Math.sin(a) * d * 0.74];
      };
      for (let i = 0; i < 5; i++) face(at(i), [x - r * 0.11, r * 0.32, z], at(i + 1), shade);
      continue;
    }
    const leaves = 3 + seed % 3;
    for (let j = 0; j < leaves; j++) {
      const a = angle + j * 2.4, u = Math.cos(a), v = Math.sin(a);
      const h = (0.45 + rnd(seed, j, 17) * 0.53) * r;
      const span = (0.3 + rnd(seed, j, 7) * 0.64) * r;
      const m = [x + u * span * 0.44 - v * r * 0.21, h * 0.72, z + v * span * 0.44 + u * r * 0.21];
      const n = [x + u * span * 0.44 + v * r * 0.21, h * 0.72, z + v * span * 0.44 - u * r * 0.21];
      const tip = [x + u * span + 0.022, h, z + v * span];
      const green = greens[(group + j) % greens.length];
      face([x, 0, z], m, n, root, green, green);
      face(n, m, tip, green, green, greens[(seed + j) % greens.length]);
    }
    if (kind !== "bloom") continue;
    const y = r * 1.21;
    const petal = petals[group % petals.length];
    const center = [x, y, z];
    face([x - 0.013, 0, z], center, [x + 0.013, 0, z], root);
    for (let k = 0; k < 5; k++) {
      const a = angle + k * TAU / 5;
      const leaf = (b) => [x + Math.cos(b) * r * 0.4, y + r * 0.15, z + Math.sin(b) * r * 0.4];
      face(center, leaf(a + 0.51), leaf(a - 0.51), heart, petal, petal);
    }
  }
  if (!pos.length) return;
  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(pos, 3));
  geo.setAttribute("color", new THREE.Float32BufferAttribute(col, 3));
  geo.computeVertexNormals();
  const mesh = new THREE.Mesh(geo, new THREE.MeshLambertMaterial({ vertexColors: true, side: THREE.DoubleSide }));
  mesh.name = "meadow";
  mesh.receiveShadow = true;
  scene.add(mesh);
}
