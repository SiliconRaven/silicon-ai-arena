// Lunar regolith, the launch cradles and an inset reactor platform.
// The painted surface never changes the motion or height of a replay unit.
import { THREE, canvasTexture, clamp, noise2, rnd } from "../kit.js";
import { outpost, rim } from "./orbit-outpost.js";

const TAU = Math.PI * 2;
const MARGIN = 9;
const BLUE = "#65f6ff", EMBER = "#ff693c", GOLD = "#ffc071", FROST = "#b5c9e8";

function line(g, pts, width, color, dash = []) {
  g.beginPath();
  for (const [x, y] of pts) g.lineTo(x, y);
  g.strokeStyle = color;
  g.lineWidth = width;
  g.setLineDash(dash);
  g.stroke();
  g.setLineDash([]);
}

function disc(g, r, color) {
  g.fillStyle = color;
  g.beginPath();
  g.arc(0, 0, r, 0, TAU);
  g.fill();
}

function arc(g, r, width, color, start = 0, end = TAU, dash = []) {
  g.strokeStyle = color;
  g.lineWidth = width;
  g.beginPath();
  g.arc(0, 0, r, start, end);
  g.setLineDash(dash);
  g.stroke();
  g.setLineDash([]);
}

function cutPanel(g, x, z, w, h, cut, color) {
  g.beginPath();
  for (const [u, v] of [[cut, 0], [w - cut, 0], [w, cut], [w, h - cut], [w - cut, h], [cut, h], [0, h - cut], [0, cut]]) {
    g.lineTo(x + u, z + v);
  }
  g.closePath();
  g.fillStyle = color;
  g.fill();
}

// Scoured lava flows with a fine, strongly directional dust grain.
function basalt(g, width, height, seed) {
  const w = width / 4, h = height / 4, img = g.createImageData(w, h);
  for (let j = 0, p = 0; j < h; j++) for (let i = 0; i < w; i++) {
    const x = i / 8, y = j / 8;
    const n = noise2(x / 8, y / 6, seed);
    const vein = noise2(x / 2.8 + n, y / 2.7 + 1.5 * n, 143);
    const drift = noise2(x / 1.9, y / 0.57 + 3 * n, seed + 2);
    const grain = 0.56 * n + 0.24 * vein + 0.12 * drift + 0.08 * rnd(i, j, seed);
    const mare = clamp((grain - 0.25) * 2, 0, 1);
    const striation = Math.sin(n * 24 + drift * 1.4 + y * 4.5) * 3.5;
    img.data[p++] = 59 + 61 * mare + striation + 13 * vein;
    img.data[p++] = 66 + 67 * mare + striation;
    img.data[p++] = 94 + 63 * mare + striation + 10 * vein;
    img.data[p++] = 255;
  }
  g.putImageData(img, 0, 0);
  g.drawImage(g.canvas, 0, 0, w, h, 0, 0, width, height);
}

function grain(g, w, h) {
  const tile = document.createElement("canvas");
  tile.width = tile.height = 384;
  const c = tile.getContext("2d"), img = c.createImageData(384, 384);
  for (let j = 0, p = 0; j < 384; j++) for (let i = 0; i < 384; i++) {
    const dust = rnd(i, j, 19) * 36 + noise2(i / 5, j / 6, 21) * 24;
    const chip = rnd(i, j, 40) > 0.95 ? 35 : rnd(i - 1, j - 1, 40) > 0.95 ? -42 : 0;
    const v = 98 + dust + chip;
    img.data[p++] = v;
    img.data[p++] = v;
    img.data[p++] = v;
    img.data[p++] = 255;
  }
  c.putImageData(img, 0, 0);
  g.save();
  g.fillStyle = g.createPattern(tile, "repeat");
  g.globalCompositeOperation = "overlay";
  g.fillRect(0, 0, w, h);
  g.restore();
}

// An impact basin has a pale ejecta fan, a broken sunlit lip, an occluded
// inner slope and a cooler, almost level floor. All of it lies below the units.
function crater(g, x, z, size, seed) {
  g.save();
  g.translate(x, z);
  g.scale(size, size * (0.89 + 0.15 * rnd(seed, 24)));
  const halo = g.createRadialGradient(0, 0, 0.38, 0, 0, 1.95);
  halo.addColorStop(0, "#161935c4");
  halo.addColorStop(0.30, "#909ab996");
  halo.addColorStop(0.42, "#c5d5ef52");
  halo.addColorStop(1, "#7b93bd00");
  disc(g, 2, halo);
  if (size > 0.65) for (let i = 0; i < 132; i++) {
    const a = i * 2.4, u = Math.cos(a), v = Math.sin(a);
    const radius = 1.06 + rnd(i, seed, 36) ** 3 * 1.23;
    line(g, [[u * 0.91, v * 0.91], [u * radius, v * radius]], 0.014 + 0.071 * rnd(i, seed), i % 4 ? "#dce9ff32" : "#1821392c");
  }
  // The highlights on the inside of a crater face away from the Sun.
  const rim = g.createLinearGradient(-0.74, -0.65, 0.75, 0.62);
  rim.addColorStop(0, "#dfebffe0");
  rim.addColorStop(0.55, "#8291afba");
  rim.addColorStop(1, "#171736d7");
  arc(g, 0.93, 0.24, rim);
  const basin = g.createRadialGradient(-0.19, -0.16, 0.28, 0.14, 0.13, 1.02);
  basin.addColorStop(0, "#232d4a9d");
  basin.addColorStop(0.57, "#4a5775ca");
  basin.addColorStop(1, "#dce7ffc1");
  disc(g, 0.83, basin);
  arc(g, 0.79, 0.12, "#1c203c86", 2.93, 5.12);
  for (let i = 0; i < (size > 0.75 ? 74 : 18); i++) {
    const a = i * 2.4, r = 0.67 + 0.57 * rnd(i, seed, 59);
    const u = r * Math.cos(a), v = r * Math.sin(a);
    const d = 0.02 + rnd(i, seed, 91) ** 2 * 0.09;
    g.fillStyle = "#141a3368";
    g.fillRect(u, v, d, d * 0.77);
    g.fillStyle = "#dfe6fe85";
    g.fillRect(u - d * 0.37, v - d * 0.43, d, d * 0.61);
  }
  g.restore();
}

function launchZone(g, w, h) {
  cutPanel(g, -1.05, -0.2, w + 1.25, h + 0.4, 0.83, "#151f36");
  cutPanel(g, 0, 0, w, h, 0.63, "#384e6f");
  const count = Math.max(2, Math.floor(h / (w + 0.15))), slot = h / count;
  for (let i = 0; i < count; i++) {
    g.save();
    g.translate(w * 0.5, (i + 0.5) * slot);
    const radius = Math.min(w * 0.42, slot * 0.42);
    cutPanel(g, -w * 0.47, -slot * 0.488, w * 0.94, slot * 0.976, 0.77, "#1b2942");
    cutPanel(g, -w * 0.44, -slot * 0.46, w * 0.88, slot * 0.92, 0.68, "#52688a");
    disc(g, radius, "#21364f");
    arc(g, radius * 0.81, radius * 0.24, "#405b7a");
    arc(g, radius * 0.86, 0.052, FROST);
    arc(g, radius * 0.73, 0.091, "#8da6c9", 0, TAU, [0.052, 0.136]);
    arc(g, radius * 0.57, 0.078, BLUE, 0.25, TAU - 0.25);
    for (const x of [-0.38, 0.16]) {
      line(g, [[x - 0.16, -0.68], [x + 0.37, 0], [x - 0.16, 0.68]], 0.24, BLUE);
    }
    for (let j = 0; j < 4; j++) {
      g.rotate(TAU / 4);
      cutPanel(g, -0.45, radius * 0.72, 0.9, radius * 0.34, 0.14, "#202b45");
      line(g, [[-0.29, radius * 0.92], [0.29, radius * 0.92]], 0.11, "#89b2da");
    }
    g.restore();
  }
  for (const x of [0.035,w - 0.035]) {
    line(g, [[x, 0], [x, h]], 0.19, "#2157bc");
    line(g, [[x, 0], [x, h]], 0.085, BLUE, [1.73, 0.26]);
  }
}

function commandDeck(g, x, z) {
  g.save();
  g.translate(x, z);
  disc(g, 5.85, "#15192f79");
  disc(g, 5.65, "#131b2d");
  disc(g, 5.54, "#717f9a");
  arc(g, 5.37, 0.21, "#283249");
  arc(g, 4.88, 0.63, "#3b4a65");
  arc(g, 4.39, 0.09, "#25304a");
  disc(g, 4.26, "#8190ab");
  arc(g, 3.06, 0.15, "#1e2941");
  arc(g, 2.69, 0.32, "#5e6b83");
  for (let i = 0; i < 16; i++) {
    const step = TAU / 16;
    g.rotate(step);
    // Interlocking heat shields, radial expansion joints and recessed vents.
    arc(g, 3.72, 0.99, i % 4 === 1 ? "#566883" : i % 2 ? "#96a4b9" : "#75839e", 0.014, step - 0.014);
    arc(g, 4.82, 0.33, i % 2 ? "#22304c" : "#71849f", 0.014, step - 0.014);
    arc(g, 4.82, 0.24, i % 2 ? "#647694" : "#9eafbf", 0.04, step - 0.04, [0.047, 0.09]);
    arc(g, 5.36, 0.115, i % 4 ? EMBER : GOLD, 0.038, step - 0.038);
    line(g, [[2.27, 0], [4.57, 0]], 0.041, "#212c46");
    line(g, [[3.82, 0.071], [4.19, 0.071]], 0.04, "#c5d0e3");
    if (i % 4 === 3) {
      cutPanel(g, 3.99, -0.64, 2.52, 1.28, 0.27, "#172338");
      cutPanel(g, 4.1, -0.53, 2.26, 1.06, 0.19, "#7a87a1");
      for (let j = 0; j < 4; j++) {
        const x = 4.53 + j * 0.41;
        line(g, [[x, -0.32], [x - 0.22, 0], [x, 0.32]], 0.121, i % 8 === 3 ? EMBER : GOLD);
      }
    }
  }
  g.restore();
}

function border(g, [x, z, x1, z1]) {
  const loop = [[x, z], [x1, z], [x1, z1], [x, z1], [x, z]];
  line(g, loop, 0.214, "#26193095");
  line(g, loop, 0.084, EMBER, [1.18, 0.32]);
  for (const u of [x, x1]) for (const v of [z, z1]) {
    const dx = u === x ? 1 : -1, dz = v === z ? 1 : -1;
    for (const d of [0, 0.29]) line(g, [[u + dx * (2 - 2 * d), v + dz * d],
      [u + dx * d, v + dz * d], [u + dx * d, v + dz * (2 - 2 * d)]], d ? 0.087 : 0.19, d ? GOLD : EMBER);
  }
}

// Embedded power conduits connect the command deck to the side of the mesa.
// Their elbows follow the angle of the launch deck's panel cuts.
function conduits(g, map, cx, cz) {
  const { w, h, attack_w: lane } = map;
  for (const s of [-1, 1]) {
    const z = cz + s * 3.1;
    const path = [[cx + 2, z], [cx + 6.3, z], [cx + 9.2, z + s * 2.9], [w + MARGIN, z + s * 2.9]];
    line(g, path, 0.88, "#1c2338cc");
    line(g, path, 0.65, "#60718c");
    line(g, path, 0.4, "#242d44");
    line(g, path, 0.099, GOLD, [1.06, 0.28]);
    const u = h / 2 + s * h * 0.29;
    const approach = [[lane, u], [lane + 2, u], [lane + 4.5, u - 2.5 * s], [lane + 7, u - 2.5 * s]];
    line(g, approach, 0.48, "#2227418c");
    line(g, approach, 0.1, BLUE, [0.49, 0.22]);
  }
}

function surface(D) {
  const { w, h, attack_w, rocks, build_zone } = D.map;
  const cx = D.core.x + D.core.size / 2, cz = D.core.y + D.core.size / 2;
  const width = w + MARGIN * 2, height = h + MARGIN * 2, px = 32;
  const seed = D.core.x * 17 + D.core.y;
  const tex = canvasTexture(width * px, height * px, (g, tw, th) => {
    basalt(g, tw, th, seed);
    g.save();
    g.scale(px, px);
    g.translate(MARGIN, MARGIN);
    g.globalAlpha = 0.61;
    for (let i = 0; i < w * h / 13; i++) {
      const x = rnd(i, seed, 5) * (w + 12) - 6, z = rnd(i, seed, 19) * (h + 12) - 6;
      const r = 0.11 + 0.72 * rnd(i, seed, 43) ** 3;
      crater(g, x, z, r, i);
    }
    g.globalAlpha = 0.73;
    const large = [];
    for (let i = 0; i < 80 && large.length < w * h / 207; i++) {
      const x = attack_w + 2 + rnd(seed, i, 79) * (w - attack_w - 3);
      const z = rnd(seed, i, 77) * h, r = 0.94 + rnd(seed, i, 71) ** 2 * 2.96;
      if (Math.hypot(x - cx, z - cz) < 6 + r) continue;
      if (large.some(([u, v, d]) => Math.hypot(x - u, z - v) < 1.19 * (d + r))) continue;
      if (rocks.some(([a,b,c,d]) => Math.hypot(x - clamp(x,a,c), z - clamp(z,b,d)) < r)) continue;
      crater(g, x, z, r, i);
      large.push([x, z, r]);
    }
    g.globalAlpha = 1;
    conduits(g, D.map, cx, cz);
    launchZone(g, attack_w, h);
    commandDeck(g, cx, cz);
    border(g, build_zone);
    for (const d of [0.73, 0.54, 0.36, 0.24, 0.11]) {
      g.fillStyle = "#0e132b38";
      g.beginPath();
      for (const [x, z, x1, z1] of rocks) g.roundRect(x - d, z - d, x1 - x + 2 * d, z1 - z + 2 * d, d + 0.29);
      g.fill();
    }
    g.restore();
    grain(g, tw, th);
  });
  const material = new THREE.MeshStandardMaterial({ map: tex, roughness: 0.89, metalness: 0.05 });
  // Only saturated guide paint emits. Keep the silicate dust and metal seams matte.
  material.onBeforeCompile = shader => {
    shader.fragmentShader = shader.fragmentShader.replace("#include <emissivemap_fragment>", `
      #include <emissivemap_fragment>
      float phosphor = smoothstep(0.28, 0.58, max(diffuseColor.r - diffuseColor.b, diffuseColor.g - diffuseColor.r));
      totalEmissiveRadiance += phosphor * diffuseColor.rgb * 1.25;
    `);
  };
  // The cut edge shares its exact vertices with the cliff face below.
  const edge = rim(w, h, MARGIN);
  const geom = new THREE.BufferGeometry(), v = [], uv = [];
  for (const [x, z] of edge) {
    v.push(x, 0, z);
    uv.push((x + MARGIN) / width, 1 - (z + MARGIN) / height);
  }
  const faces = THREE.ShapeUtils.triangulateShape(edge.map(([x, z]) => new THREE.Vector2(x, -z)), []);
  geom.setIndex(faces.flat());
  geom.setAttribute("position", new THREE.Float32BufferAttribute(v, 3));
  geom.setAttribute("uv", new THREE.Float32BufferAttribute(uv, 2));
  geom.computeVertexNormals();
  const mesh = new THREE.Mesh(geom, material);
  mesh.receiveShadow = true;
  return mesh;
}

export function addGround(scene, D) {
  scene.add(surface(D));
  return outpost(scene, D, MARGIN);
}
