// The mountains of a map, built once from terrain.js for whichever style asks. A style gives its look in `mountain`:
//   ramp      colours from the foot to the summit: [foot, dark rock, rock, light rock, cap]
//   cap       height where the cap colour starts on gentle slopes (default 5.6)
//   material  () => material taking vertex colours; default is a faceted Lambert
//   outline   material of an ink outline around the mesh
//   base      how far down the mountain reaches where it stands outside the map (default -0.2)
//   detail    (land) => Object3D laid over the mesh
//   build     (land) => Object3D instead of the mesh
import { THREE, noise2, outlineGeometry, rnd } from "./kit.js";

export function mountainGeometry(land, look, map) {
  const { x0, z0, nx, nz, step, at, filled } = land.lattice;
  const ramp = look.ramp.map((c) => new THREE.Color(c)), snow = look.cap ?? 5.6, base = look.base ?? -0.2;
  const pos = [], col = [], c = new THREE.Color();
  const ab = new THREE.Vector3(), ac = new THREE.Vector3(), n = new THREE.Vector3();
  const open = (i, j) => !filled(i, j);
  // Shake the vertices sideways so that the lattice does not show. On the outline they only move inwards: the foot
  // rounds off the corners of the blocked cells and never lies on ground a unit can use.
  const point = (i, j) => {
    const sw = filled(i - 1, j), se = filled(i, j), nw = filled(i - 1, j - 1), ne = filled(i, j - 1);
    const u = rnd(i, j, 7), v = rnd(i, j, 9), x = x0 + i * step, z = z0 + j * step;
    if (sw && se && nw && ne) return [x + (u - 0.5) * 0.6 * step, at(i, j), z + (v - 0.5) * 0.6 * step];
    const dx = se + ne - sw - nw, dz = sw + se - nw - ne, corner = sw + se + nw + ne === 1 ? 0.2 : 0;
    return [x + Math.sign(dx) * (corner + 0.13 * u), at(i, j), z + Math.sign(dz) * (corner + 0.13 * v)];
  };
  const face = (a, b, d, seed) => {
    ab.set(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
    ac.set(d[0] - a[0], d[1] - a[1], d[2] - a[2]);
    n.crossVectors(ab, ac).normalize();
    const y = (a[1] + b[1] + d[1]) / 3, x = (a[0] + b[0] + d[0]) / 3, z = (a[2] + b[2] + d[2]) / 3;
    // Tilted beds of rock, lighter towards the top; the cap lies where the slope can hold it.
    const bed = Math.sin((y + 0.22 * x - 0.13 * z) * 3.1 + 2.5 * noise2(x / 2, z / 2, 12));
    const k = Math.max(0, Math.min(2, y / 3.1 + 0.42 * bed + 0.5 * (noise2(x, z, 3) - 0.5)));
    if (y < 0.4 + 1.5 * noise2(x / 0.8, z / 0.8, 8) && n.y > 0.2) c.copy(ramp[0]);
    else if (k < 1) c.copy(ramp[1]).lerp(ramp[2], k);
    else c.copy(ramp[2]).lerp(ramp[3], k - 1);
    const hold = y - snow - 1.6 * (0.62 - n.y) + 0.7 * (noise2(x * 0.9, z * 0.9, 21) - 0.5);
    if (hold > 0) c.copy(ramp[4]).lerp(ramp[3], Math.max(0, 0.28 - hold));
    c.multiplyScalar(0.93 + 0.14 * rnd(seed, 3, 5));
    pos.push(...a, ...b, ...d);
    for (let q = 0; q < 3; q++) col.push(c.r, c.g, c.b);
  };
  const wall = (a, b, seed) => {
    const out = (p) => p[0] < 0 || p[0] > map.w || p[2] < 0 || p[2] > map.h;
    const y = out(a) || out(b) ? base : -0.05;
    const p = [a[0], y, a[2]], q = [b[0], y, b[2]];
    face(a, p, b, seed);
    face(b, p, q, seed + 1);
  };
  for (let j = 0; j < nz; j++) for (let i = 0; i < nx; i++) {
    if (open(i, j)) continue;
    const a = point(i, j), b = point(i + 1, j), p = point(i, j + 1), q = point(i + 1, j + 1), seed = j * nx + i;
    // Split along the ridge or the gully, whichever the corners form.
    if (Math.abs(a[1] - q[1]) < Math.abs(b[1] - p[1])) { face(a, p, q, seed); face(a, q, b, seed + 7919); }
    else { face(a, p, b, seed); face(b, p, q, seed + 7919); }
    if (open(i, j - 1)) wall(b, a, seed);
    if (open(i, j + 1)) wall(p, q, seed);
    if (open(i - 1, j)) wall(a, p, seed);
    if (open(i + 1, j)) wall(q, b, seed);
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.Float32BufferAttribute(pos, 3));
  g.setAttribute("color", new THREE.Float32BufferAttribute(col, 3));
  g.computeVertexNormals();
  return g;
}

export function addMountains(scene, D, look) {
  const land = D.terrain;
  if (!land) return;
  if (look.build) { scene.add(look.build(land)); return; }
  const geometry = mountainGeometry(land, look, D.map);
  const material = look.material ? look.material() : new THREE.MeshLambertMaterial({ vertexColors: true, flatShading: true });
  const mesh = new THREE.Mesh(geometry, material);
  mesh.name = "mountains";
  mesh.receiveShadow = true;
  scene.add(mesh);
  // The low sun of some styles would lay the full shadow over ten cells of battlefield: a lower twin casts it.
  const twin = new THREE.Mesh(geometry, new THREE.MeshBasicMaterial({ colorWrite: false, depthWrite: false }));
  twin.scale.y = 0.6;
  twin.castShadow = true;
  scene.add(twin);
  if (look.detail) scene.add(look.detail(land));
  if (look.outline) mesh.add(new THREE.Mesh(outlineGeometry(geometry), look.outline));
}
