// Local plasma and exhaust for the orbital base. All lengths are in replay cells.
import { THREE, Particles, clamp, rnd } from "../kit.js";
import { JET_ALT, frameIndex, shotPos, unitPosAt } from "../data.js";
import { effects as island } from "./archipelago-fx.js";
import * as fx from "../fxlib.js";

const TAU = Math.PI * 2;
const ion = new THREE.Color(0.025, 0.78, 3.8);
const white = new THREE.Color(0.82, 2.15, 3.5);
const gold = new THREE.Color(3.9, 1.18, 0.12);
const team = side => side === "attack" ? 0x25dfff : 0xff5d2f;
const palette = {
  fire: [0xfff9cd, 0xffc15a, 0xff6a26, 0xd33943], fireSize: 0.49,
  smoke: [0x6f546b, 0x625e7d, 0x908fa8], smokeSize: 0.68, smokeAlpha: 0.67,
  flash: gold, flashSize: 1.22, flashAlpha: 0.59, muzzle: white, spark: white,
  flak: [0x676889, 0x838fb6], flakFlash: ion, dust: 0xbca8cb,
  debris: [0x545e80, 0x263552, 0x8791ac, 0xe7d9d4], debrisSize: 0.095,
  scorch: 0x171327, rubble: [0x292d42, 0x525671, 0x9ca3c4], wreck: 0x2a2339,
  ring: 0xff913c, ringAlpha: 0.64,
};

// Two concentric wavefronts in the UV annulus of the shared ring mesh.
function pulseMap() {
  const n = 256, data = new Uint8ClampedArray(n * n * 4);
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
    const x = (2 * i + 1) / n - 1, y = (2 * j + 1) / n - 1;
    const r = Math.hypot(x, y), angle = Math.atan2(y, x);
    const outer = Math.max(0, 1 - 28 * Math.abs(r - 0.957));
    const inner = Math.max(0, 1 - 44 * Math.abs(r - 0.844)) * (0.32 + 0.28 * Math.cos(angle * 16));
    const k = (j * n + i) * 4;
    data[k] = data[k + 1] = data[k + 2] = 255;
    data[k + 3] = 255 * (outer + inner + Math.max(0, 0.19 - 2.1 * Math.abs(r - 0.914)));
  }
  const map = new THREE.DataTexture(new Uint8Array(data.buffer), n, n);
  map.magFilter = THREE.LinearFilter;
  map.minFilter = THREE.LinearMipmapLinearFilter;
  map.generateMipmaps = map.needsUpdate = true;
  return map;
}

function layers(scene) {
  const P = island.layers(scene);
  P.ring.mesh.material.map = pulseMap();
  P.ring.mesh.material.opacity = 0.96;
  P.ring.mesh.material.blending = P.trail.mesh.material.blending = THREE.AdditiveBlending;
  // The tapered jet is a world-space volume. Its optical halo faces the camera.
  const cone = new THREE.ConeGeometry(1, 1, 10, 1, true).rotateZ(Math.PI / 2);
  const hot = new THREE.MeshBasicMaterial({ depthWrite: false, blending: THREE.AdditiveBlending });
  P.plume = new Particles(cone, hot, 220, { alpha: true, renderOrder: 5 });
  return P;
}

const dir = new THREE.Vector3(), inverse = new THREE.Quaternion();
function line(layer, x, y, z, dx, dy, dz, width, tint, alpha) {
  dir.set(dx, dy, dz).applyQuaternion(inverse.copy(layer.camQ).invert());
  const length = Math.hypot(dir.x, dir.y);
  layer.add(x + dx / 2, y + dy / 2, z + dz / 2, length * 0.82 + width, tint,
    0, 0, Math.atan2(dir.y, dir.x), width, 1, alpha);
}

function exhaust(P, x, y, z, yaw, pitch, radius, length) {
  const dx = -Math.cos(yaw) * Math.cos(pitch) * length;
  const dy = -Math.sin(pitch) * length;
  const dz = -Math.sin(yaw) * Math.cos(pitch) * length;
  P.plume.add(x + dx / 2, y + dy / 2, z + dz / 2, length, ion, 0, -yaw, pitch, radius, radius, 0.74);
  P.plume.add(x + dx / 4, y + dy / 4, z + dz / 4, length / 2, white, 0, -yaw, pitch, radius * 0.64, radius * 0.64, 0.96);
  line(P.trail, x, y, z, dx, dy, dz, radius * 1.84, ion, 0.33);
  P.flash.add(x, y, z, radius * 1.55, white, 0, 0, 0, undefined, undefined, 0.68);
}

function drawUnit(u, P, t, { D }) {
  if (u.type !== "jet") return;
  const c = Math.cos(u.heading), s = Math.sin(u.heading);
  const h = u.alt + Math.sin(t * 0.07 + u.id) * 0.06;
  let length = 0.54 + 0.061 * Math.sin(t * 0.77 + u.id) + 0.036 * Math.sin(t * 1.33);
  // A short ion plume leaves a visible gap to a close wingman's nose.
  for (const [id, kind] of D.frames[frameIndex(D, t)].units) {
    if (id === u.id || D.kinds.units[kind] !== "jet") continue;
    const other = unitPosAt(D, id, t);
    if (!other) continue;
    const dx = u.x - other.x, dz = u.z - other.z, behind = dx * c + dz * s;
    if (behind > 0.5 && Math.abs(dx * s - dz * c) < 1.05) length = Math.min(length, Math.max(0.16, behind - 1.79));
  }
  // The two local nozzles are at (-0.82, 0, ±0.32) in the banking hull.
  for (const offset of [-0.32, 0.32]) {
    const y = h - Math.sin(u.bank) * offset, lateral = Math.cos(u.bank) * offset;
    exhaust(P, u.x - 0.82 * c - lateral * s, y, u.z - 0.82 * s + lateral * c, u.heading, 0, 0.093, length);
  }
}

function drawShot(s, P, t) {
  const tr = s.tr, missile = tr.kind === "missile", guided = missile || tr.kind === "rocket";
  const tint = team(tr.side);
  if (guided) {
    const back = (missile ? 0.276 : 0.205) / Math.hypot(1, s.slope);
    exhaust(P, s.x - s.dx * back, s.h - s.slope * back, s.z - s.dz * back,
      Math.atan2(s.dz, s.dx), Math.atan(s.slope), 0.055, 0.29);
  }
  // Re-sample the recorded track, including bends in guided shots.
  let prev = s;
  const count = guided ? 7 : 3;
  for (let i = 0; i < count; i++) {
    const at = Math.max(tr.t0, t - (i + 1) * 0.62);
    const p = shotPos(tr, at);
    const dx = p.x - prev.x, dy = p.h - prev.h, dz = p.z - prev.z;
    const fade = (1 - i / count) ** 2;
    if (dx * dx + dy * dy + dz * dz > 0.0001) {
      line(P.trail, prev.x, prev.h, prev.z, dx, dy, dz, 0.086, tint, 0.58 * fade);
      line(P.trail, prev.x, prev.h, prev.z, dx, dy, dz, 0.026, white, 0.83 * fade);
    }
    if (at === tr.t0) break;
    prev = p;
  }
}

// Electric branches race outwards, then leave cooling ballistic fragments.
function discharge(P, e, sec, size) {
  const reach = Math.min(1, sec * 5.2) * size;
  const fade = clamp(1 - sec * 2.4, 0, 1);
  for (let i = 0; i < Math.round(14 * size); i++) {
    const angle = TAU * rnd(e.seed, i, 153), c = Math.cos(angle), s = Math.sin(angle);
    const lift = rnd(e.seed, i, 154), speed = 2.8 + 4.3 * rnd(e.seed, i, 155);
    if (i % 3 === 0 && fade > 0 && reach > 0) {
      let x = e.x, y = e.h + size * 0.21, z = e.z;
      for (let j = 1; j <= 5; j++) {
        const r = reach * (j / 5) * (0.8 + speed * 0.14);
        const kink = (rnd(e.seed, i, 161 + j) - 0.5) * reach * 0.34;
        const px = e.x + c * r + s * kink, pz = e.z + s * r - c * kink;
        const py = e.h + size * 0.21 + r * lift * 0.79 + kink;
        line(P.trail, x, y, z, px - x, py - y, pz - z, 0.031, i % 2 ? white : gold, fade);
        x = px; y = py; z = pz;
      }
    }
    const life = 0.28 + 0.52 * rnd(e.seed, i, 172);
    if (sec >= life) continue;
    const v = speed * Math.sqrt(size), vy = 0.64 + 5.4 * lift;
    const y = e.h + 0.1 + (vy - 6 * sec) * sec;
    if (y < 0.04) continue;
    const tail = Math.min(sec, 0.048 * (1 - sec / life));
    line(P.flash, e.x + c * v * sec, y, e.z + s * v * sec, -c * v * tail, (12 * sec - vy) * tail,
      -s * v * tail, 0.036, i % 4 ? gold : ion, 1 - (sec / life) ** 2);
  }
}

function drawFx(e, age, k, P, t, ctx) {
  if (e.type === "muzzle") {
    P.flash.add(e.x, e.h, e.z, 0.22 * (1 - k), team(e.side), 0, 0, 0, undefined, undefined, 0.74 * (1 - k));
    return;
  }
  fx.drawDefault(P, palette, e, age, k, ctx, team);
  if (e.type !== "breach" && e.type !== "bboom" && e.type !== "uboom" && e.type !== "mine") return;
  const size = e.type === "breach" ? 2.4 : e.type === "bboom" ? 0.78 + e.size * 0.23 : 0.91;
  const sec = age / ctx.D.tickRate;
  if (sec > 0.8) return;
  const heat = Math.max(0, 1 - sec * 1.84);
  P.flash.add(e.x, e.h + 0.33 * size, e.z, size * 0.93, gold, 0, 0, 0, undefined, undefined, heat * 0.85);
  line(P.flash, e.x - size, e.h + 0.32, e.z, size * 2, 0, 0, 0.073 * size, gold, heat * 0.52);
  discharge(P, e, sec, size);
}

function drawPersist(e, age, P) {
  if (e.type === "rubble") fx.rubble(P, palette, e);
  else if (e.type === "crater") fx.crater(P, palette, e);
}

function drawPing(p, k, side, P) {
  fx.ping(P, palette, p, k, team(side));
}

export const effects = { layers, drawFx, drawShot, drawUnit, drawPersist, drawPing };
