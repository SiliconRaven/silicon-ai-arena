// Keep the shared blast timing, hit positions, debris and ground marks.
import { THREE, Particles, clamp, noise2, rnd } from "../kit.js";
import { JET_ALT, shotPos, unitPosAt } from "../data.js";
import * as fx from "../fxlib.js";
import toy from "./toy.js";

const palette = {
  fire: [0xfff9cd, 0xffc258, 0xff772c, 0xd43a1c], fireSize: 0.56,
  smoke: [0x654942, 0x645f62, 0xb4a89e, 0xe9dacc], smokeAlpha: 0.83, smokeSize: 0.84,
  mineSmoke: [0x896348, 0xb19473, 0xe4cca7], dust: 0xeaca9e,
  debris: [0x514b50, 0x897368, 0x342f3d, 0xe6a348], debrisSize: 0.11,
  flash: 0xffb536, flashAlpha: 0.87, flashSize: 1.72, muzzle: 0xffd98b, muzzleSize: 1.85,
  spark: 0xfff4a8, flak: [0x514d56, 0xb7b5b4], flakFlash: 0xffe6aa,
  ring: 0xffd393, ringAlpha: 0.17, scorch: 0x36292a, wreck: 0x383341, wreck2: 0x544d56,
};

// Soft, turbulent edges and a hot centre. The same density field lights
// the smoke from above and tints the cooler fringes of the flame orange.
function clouds() {
  const n = 128, smoke = new Uint8ClampedArray(n * n * 4), fire = new Uint8ClampedArray(smoke.length);
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
    const x = (2 * i + 1) / n - 1, y = (2 * j + 1) / n - 1, r = Math.hypot(x, y);
    const billow = noise2(4 * x, 4 * y, 81) * 0.51 + noise2(9 * x, 9 * y, 4) * 0.29 +
      noise2(21 * x, 21 * y, 73) * 0.14 + noise2(38 * x, 38 * y, 5) * 0.06;
    const d = clamp((0.82 - r + 0.94 * (billow - 0.5)) * 1.36, 0, 1);
    const alpha = d * d * (3 - 2 * d) * clamp(6 * (1 - r), 0, 1);
    const shade = 132 + 147 * billow + 64 * y;
    const k = (j * n + i) * 4;
    smoke[k] = smoke[k + 1] = smoke[k + 2] = shade;
    smoke[k + 3] = 224 * alpha;
    fire[k] = 255; fire[k + 1] = 68 + 194 * d; fire[k + 2] = 21 + 234 * d * d;
    fire[k + 3] = 246 * alpha;
  }
  function texture(pixels) {
    const map = new THREE.DataTexture(new Uint8Array(pixels.buffer), n, n);
    map.colorSpace = THREE.SRGBColorSpace;
    map.generateMipmaps = true;
    map.minFilter = THREE.LinearMipmapLinearFilter;
    map.magFilter = THREE.LinearFilter;
    map.needsUpdate = true;
    return map;
  }
  return { fire: texture(fire), smoke: texture(smoke) };
}

function layers(scene) {
  const { debris, decal, ring } = toy.layers(scene);
  const maps = clouds();
  ring.mesh.material.opacity = 0.55;
  function sprites(map, size, limit, order, blending = THREE.NormalBlending) {
    const material = new THREE.MeshBasicMaterial({ map, depthWrite: false, blending });
    return new Particles(new THREE.PlaneGeometry(size, size), material, limit, {
      alpha: true, billboard: true, renderOrder: order,
    });
  }
  return {
    debris, decal, ring,
    smoke: sprites(maps.smoke, 3.2, 900, 2),
    trail: sprites(decal.mesh.material.map, 2, 660, 3),
    fire: sprites(maps.fire, 3.1, 400, 4),
    flash: sprites(decal.mesh.material.map, 2, 950, 5, THREE.AdditiveBlending),
  };
}

// Project a world-space segment onto the camera plane. End-on, the streak
// contracts to a point. Neighbouring soft strokes overlap around bends.
const dir = new THREE.Vector3(), inverse = new THREE.Quaternion();
function streak(layer, x, y, z, dx, dy, dz, width, tint, alpha) {
  dir.set(dx, dy, dz).applyQuaternion(inverse.copy(layer.camQ).invert());
  const l = Math.hypot(dir.x, dir.y);
  layer.add(x + dx / 2, y + dy / 2, z + dz / 2, l * 0.86 + width, tint,
    0, 0, Math.atan2(dir.y, dir.x), width, 1, alpha);
}

function exhaust(P, x, y, z, dx, dy, dz, size, t) {
  const flame = size * (0.34 + 0.046 * Math.sin(t * 0.91 + x));
  streak(P.flash, x, y, z, dx * flame, dy * flame, dz * flame, size * 0.135, 0xff750e, 0.94);
  streak(P.flash, x, y, z, dx * flame * 0.56, dy * flame * 0.56, dz * flame * 0.56,
    size * 0.074, 0xfff5ac, 1);
}

function trail(P, t, step, x, y, z, sample) {
  for (let i = 1; i <= 12; i++) {
    const at = t - i * step;
    const p = at >= 0 && sample(at);
    if (!p) break;
    const k = (i - 1) / 12;
    const dx = p.x - x, dy = p.h - y, dz = p.z - z;
    if (dx * dx + dy * dy + dz * dz > 0.0001) {
      streak(P.trail, x, y, z, dx, dy, dz, 0.094 + k * 0.26, 0xf1f6ff, 0.6 * (1 - k) ** 2);
    }
    x = p.x; y = p.h; z = p.z;
  }
}

function drawUnit(u, P, t, { D }) {
  if (u.type !== "jet") return;
  const dx = -Math.cos(u.heading), dz = -Math.sin(u.heading);
  const x = u.x + dx * 0.62, z = u.z + dz * 0.62;
  const y = u.alt + Math.sin(t * 0.07 + u.id) * 0.06;
  exhaust(P, x, y, z, dx, 0, dz, 1, t);
  trail(P, t, 0.9, x, y, z, (at) => {
    const p = unitPosAt(D, u.id, at);
    return p && { x: p.x - Math.cos(p.heading) * 0.62, h: JET_ALT, z: p.z - Math.sin(p.heading) * 0.62 };
  });
}

function drawShot(s, P, t) {
  if (s.tr.kind !== "rocket" && s.tr.kind !== "missile") return;
  const back = 0.18 / Math.hypot(1, s.slope);
  const x = s.x - s.dx * back, h = s.h - s.slope * back, z = s.z - s.dz * back;
  exhaust(P, x, h, z, -s.dx, -s.slope, -s.dz, 0.67, t);
  trail(P, t, 0.86, x, h, z, (at) => at >= s.tr.t0 && shotPos(s.tr, at));
}

function drawFx(e, age, k, P, t, ctx) {
  fx.drawDefault(P, palette, e, age, k, ctx, side => side === "attack" ? 0x58a4ee : 0xf07a6c);
  const impact = e.type === "impact";
  if (!impact && !["uboom", "bboom", "breach", "mine"].includes(e.type)) return;
  const size = impact ? (e.kind === "mg_bullet" ? 0.23 : 0.48) :
    e.type === "breach" ? 2.45 : e.type === "bboom" ? 0.8 + 0.27 * e.size : 0.95;
  const sec = age / ctx.D.tickRate;
  if (k >= 0.7 || sec > 0.95) return;
  const heat = Math.max(0, 1 - k * 2.1);
  P.flash.add(e.x, e.h + size * 0.23, e.z, size * (0.48 + heat * 0.63),
    0xffdc72, 0, 0, 0, undefined, undefined, heat * 0.88);
  if (e.h < 1.2) P.decal.add(e.x, 0.04, e.z, size * 2.4, 0xff963c, -Math.PI / 2, 0, 0, undefined, 1, heat * 0.44);

  // Ballistic embers: shorten and cool each streak as it slows.
  for (let i = 0; i < Math.round(14 * size); i++) {
    const life = (0.2 + rnd(e.seed, i, 101) * 0.39) * Math.sqrt(size);
    if (sec >= life) continue;
    const angle = 2 * Math.PI * rnd(e.seed, i, 102);
    const v = (2.1 + 4.8 * rnd(e.seed, i, 103)) * Math.sqrt(size);
    const vx = Math.cos(angle) * v, vz = Math.sin(angle) * v;
    const vy = (e.h > 1.2 ? -3 : 1.1) + 6 * rnd(e.seed, i, 104);
    const y = e.h + 0.1 + (vy - 7 * sec) * sec;
    if (y < 0.04) continue;
    const fade = 1 - sec / life, tail = Math.min(sec, 0.042 * fade + 0.014);
    streak(P.flash, e.x + vx * sec, y, e.z + vz * sec, -vx * tail, (14 * sec - vy) * tail, -vz * tail,
      0.045 * Math.sqrt(size), fade > 0.48 ? 0xffe797 : 0xff7526, Math.min(1, 2 * fade, (0.7 - k) * 6));
  }
}

export const effects = { layers, drawFx, drawShot, drawUnit };
