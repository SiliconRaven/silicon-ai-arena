// One style's scene of one replay. update(t) places every object for tick t; preRender(camera) fills the particle
// layers (effects, trails, bars), which also depend on where the camera looks. Both are pure functions of their
// arguments: nothing accumulates between calls.
import * as THREE from "three";
import { stateAt, activeFx, activePersist, activeSays, JET_ALT, SAY_TICKS } from "./data.js";
import * as kit from "./kit.js";
import { addMountains } from "./mountains.js";
import { mech } from "./styles/mech.js";
import { addAutocannon, addOrdnance, defenceGun, drawAutocannonFlash, drawAutocannonShot, drawOrdnance, payload } from "./styles/ordnance.js";

const _v = new THREE.Vector3(), _r = new THREE.Vector3(), _m = new THREE.Matrix4(), _q = new THREE.Quaternion();

export class World {
  constructor(style, D) {
    this.style = style;
    this.D = D;
    this.scene = new THREE.Scene();
    this.ctx = { D, kit, THREE, JET_ALT, scene: this.scene };
    this.env = style.env(this.scene, D, this.ctx) || {};
    addMountains(this.scene, D, style.mountain);
    this.layers = style.layers(this.scene, this.ctx) || {};
    if (D.autocannonPeak) addAutocannon(this.layers, D.autocannonPeak);
    if (D.frames.some(f => f.loadedJets?.length) || D.events.some(e => e.type.startsWith("intercept_") || e.type.startsWith("bomb_"))) {
      addOrdnance(this.layers, D);
    }
    // Name tags on the ground, for the synthetic showcase only.
    for (const [text, x, z] of D.labels || []) {
      this.scene.add(kit.groundText(text, x, z, 0.75, style.labelColor || "#ffffff", { stroke: style.labelStroke || "rgba(0,0,0,0.65)", y: 0.035 }));
    }
    for (const p of Object.values(this.layers)) this.scene.add(p.mesh);
    this.buildBars();
    this.showBars = true;
    this.showPings = false;
    this.rangesEnabled = false;
    // Buildings (walls are instanced, the rest are objects).
    this.bH = new Map();
    const walls = [];
    for (const s of D.bStatic.values()) {
      if (s.type === "wall" && style.wall) { walls.push(s); continue; }
      const h = s.type === "interceptor" || s.type === "autocannon" ? defenceGun(this.ctx, s.type, s.side)
        : style.building(s.type, s.side, s.size, s, this.ctx);
      h.root.position.set(s.x + s.size / 2, 0, s.y + s.size / 2);
      h.root.visible = false;
      this.scene.add(h.root);
      this.bH.set(s.id, h);
    }
    this.walls = walls;
    this.wallIndex = new Map(walls.map((w, i) => [w.id, i]));
    this.wallMeshes = [];
    if (walls.length) {
      for (const part of style.wall(this.ctx)) {
        const im = new THREE.InstancedMesh(part.geometry, part.material, walls.length);
        im.castShadow = part.castShadow !== false;
        im.receiveShadow = part.receiveShadow !== false;
        im.frustumCulled = false;
        if (part.renderOrder) im.renderOrder = part.renderOrder;
        this.scene.add(im);
        this.wallMeshes.push(im);
      }
    }
    // Units.
    this.uH = new Map();
    for (const s of D.uStatic.values()) {
      const module = D.modules.get(s.id);
      const h = s.type === "mech" ? mech(style.id, s.side, this.ctx) : style.unit(s.type, s.side, s, this.ctx, module);
      if (module === "interceptor" || module === "autocannon") defenceGun(this.ctx, module, s.side, h);
      h.root.visible = false;
      this.scene.add(h.root);
      this.uH.set(s.id, h);
    }
    // Mines.
    this.mineH = D.mines.map((m) => {
      const o = style.mine(m.side, this.ctx);
      o.position.set(m.x + 0.5, 0, m.y + 0.5);
      o.visible = false;
      this.scene.add(o);
      return o;
    });
    this.shotPools = new Map();
    this.t = -1;
    this.st = null;
  }

  buildBars() {
    const bar = this.style.bar || {};
    const geo = new THREE.PlaneGeometry(1, 1);
    const mk = (opacity) => new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, opacity, depthWrite: false, depthTest: bar.depthTest !== false, blending: bar.additive ? THREE.AdditiveBlending : THREE.NormalBlending });
    const capacity = Math.max(1, this.D.uStatic.size + this.D.bStatic.size);
    this.barBg = new kit.Particles(geo, mk(bar.bgOpacity ?? 0.8), capacity, { renderOrder: 10 });
    this.barFg = new kit.Particles(geo, mk(1), capacity, { renderOrder: 11 });
    this.scene.add(this.barBg.mesh, this.barFg.mesh);
  }

  shotObj(kind, side, i) {
    const key = kind + ":" + side;
    let pool = this.shotPools.get(key);
    if (!pool) { pool = []; this.shotPools.set(key, pool); }
    while (pool.length <= i) {
      const o = this.style.shot(kind, side, this.ctx);
      o.visible = false;
      this.scene.add(o);
      pool.push(o);
    }
    return pool[i];
  }

  update(t) {
    if (t === this.t) return;
    this.t = t;
    const D = this.D, st = stateAt(D, t);
    this.st = st;
    // buildings
    for (const h of this.bH.values()) h.root.visible = false;
    const wallMat = new Array(this.walls.length).fill(null);
    for (const b of st.buildings) {
      const s = b.s;
      if (!s) continue;
      const total = D.buildTicks[s.type] || 1;
      const k = b.buildLeft > 0 ? 1 - b.buildLeft / total : 1;
      if (this.wallIndex.has(b.id)) {
        const sy = 0.12 + 0.88 * k;
        wallMat[this.wallIndex.get(b.id)] = kit.mat(s.x + 0.5, 0, s.y + 0.5, 0, 0, 0, 1, sy, 1);
        continue;
      }
      const h = this.bH.get(b.id);
      if (!h) continue;
      h.root.visible = true;
      h.root.scale.set(1, 0.12 + 0.88 * k, 1);
      if (h.turret) h.turret.rotation.y = -b.aim;
      if (h.setBuild) h.setBuild(k);
      if (h.update) h.update(t, b);
    }
    const zero = kit.mat(0, -50, 0, 0, 0, 0, 0.0001, 0.0001, 0.0001);
    for (const im of this.wallMeshes) {
      wallMat.forEach((m, i) => im.setMatrixAt(i, m || zero));
      im.instanceMatrix.needsUpdate = true;
    }
    // units
    for (const h of this.uH.values()) h.root.visible = false;
    for (const u of st.units) {
      const h = this.uH.get(u.id);
      if (!h) continue;
      h.root.visible = true;
      const jet = u.type === "jet";
      const bob = jet ? Math.sin(t * 0.07 + u.id) * 0.06 : 0;
      h.root.position.set(u.x, jet ? u.alt + bob : 0, u.z);
      h.hull.rotation.set(jet ? u.bank : 0, -u.heading, 0, "YXZ");
      if (h.turret) h.turret.rotation.y = u.heading - u.aim;
      if (h.update) h.update(t, u);
    }
    // mines
    this.mineH.forEach((o, i) => {
      o.visible = st.mines.has(i);
      if (o.visible && o.userData.update) o.userData.update(t);
    });
    // shots
    for (const pool of this.shotPools.values()) for (const o of pool) o.visible = false;
    const used = new Map();
    for (const s of st.shots) {
      if (s.tr.kind === "autocannon_shell" || t < s.tr.t0 || t > s.tr.t1) continue;
      const key = s.tr.kind + ":" + s.tr.side;
      const i = used.get(key) || 0;
      used.set(key, i + 1);
      const o = this.shotObj(s.tr.kind, s.tr.side, i);
      o.visible = true;
      o.position.set(s.x, s.h, s.z);
      o.rotation.set(0, -Math.atan2(s.dz, s.dx), Math.atan(s.slope), "YXZ");
    }
    if (this.env.update) this.env.update(t, st);
  }

  // Where a speech bubble hangs from: above the unit or building that said it, or where it stood when it spoke.
  anchor(m) {
    const st = this.st;
    if (!st) return null;
    const bs = this.D.bStatic.get(m.id);
    if (bs && !this.D.uStatic.has(m.id)) {
      const h = bs.type === "mg_tower" || bs.type === "autocannon" ? 2.1 : bs.type === "core" ? 3.2 : 1.6;
      return _v.set(bs.x + bs.size / 2, h, bs.y + bs.size / 2).clone();
    }
    const u = st.units.find((q) => q.id === m.id);
    if (u) return new THREE.Vector3(u.x, u.type === "jet" ? JET_ALT + 1.05 : u.type === "mech" ? 2.43 : 1.55, u.z);
    if (m.fx !== null) return new THREE.Vector3(m.fx, 1.55, m.fz);
    return null;
  }

  preRender(camera) {
    const t = this.t, D = this.D, st = this.st;
    if (!st) return;
    const P = this.layers;
    for (const p of Object.values(P)) { p.reset(); p.camQ = camera.quaternion; }
    const style = this.style;
    if (P.bombs) for (const u of st.units) if (u.loaded) payload(P, this.uH.get(u.id));
    for (const a of activePersist(D, t)) style.drawPersist && style.drawPersist(a.e, a.age, P, t, this.ctx);
    for (const a of activeFx(D, t)) {
      if (P.bombs && drawOrdnance(P, a, t)) continue;
      if (a.e.kind === "autocannon_shell" && (a.e.type === "muzzle" || a.e.type === "impact")) {
        drawAutocannonFlash(P, a);
        continue;
      }
      if (a.e.type === "spawn") {
        const u = st.units.find((q) => q.id === a.e.unit);
        if (!u) continue;
        style.drawFx({ ...a.e, x: u.x, z: u.z, h: u.type === "jet" ? JET_ALT : 0 }, a.age, a.k, P, t, this.ctx);
        continue;
      }
      style.drawFx(a.e, a.age, a.k, P, t, this.ctx);
    }
    for (const s of st.shots) {
      if (t < s.tr.t0 || t > s.tr.t1) continue;
      if (s.tr.kind === "autocannon_shell") drawAutocannonShot(P, s);
      else style.drawShot?.(s, P, t, this.ctx);
    }
    if (style.drawUnit) for (const u of st.units) style.drawUnit(u, P, t, this.ctx);
    if (style.drawBuilding) for (const b of st.buildings) style.drawBuilding(b, P, t, this.ctx);
    // enemy sightings: one ring per reported spot
    if (this.showPings && style.drawPing) {
      const seen = new Set();
      for (const m of activeSays(D, t)) {
        if (!m.ping) continue;
        const key = `${m.side}:${m.ping.x}:${m.ping.z}`;
        if (seen.has(key)) continue;
        seen.add(key);
        style.drawPing(m.ping, Math.min(1, Math.max(0, (t - m.tick) / SAY_TICKS)), m.side, P, t, this.ctx);
      }
    }
    this.drawRanges();
    if (this.showBars) this.drawBars(camera);
    else this.barBg.mesh.visible = this.barFg.mesh.visible = false;
    for (const p of Object.values(P)) p.commit();
  }

  showRanges(on) {
    this.rangesEnabled = on;
  }

  // Weapon reach from the replay, in map cells. A truck uses its fitted module.
  drawRanges() {
    if (!this.rangesEnabled) {
      if (this.rings) this.rings.mesh.visible = false;
      return;
    }
    const D = this.D;
    if (!this.rings) {
      const material = new THREE.MeshBasicMaterial({ transparent: true, opacity: 0.72, depthWrite: false });
      this.rings = new kit.Particles(new THREE.RingGeometry(0.984, 1, 96), material,
        Math.max(1, D.bStatic.size + D.uStatic.size), { renderOrder: 3 });
      this.scene.add(this.rings.mesh);
    }
    const rings = this.rings;
    rings.reset();
    const add = (kind, side, x, z) => {
      const radius = D.ranges[kind] / D.cell;
      if (radius > 0) rings.add(x, 0.045, z, radius, side === "attack" ? 0x167bff : 0xf44b3f, -Math.PI / 2);
    };
    for (const b of this.st.buildings) {
      const s = b.s;
      if (s && b.buildLeft <= 0) add(s.type, s.side, s.x + s.size / 2, s.y + s.size / 2);
    }
    for (const u of this.st.units) add(D.modules.get(u.id) || u.type, u.side, u.x, u.z);
    rings.commit();
  }

  // The HUD already has the core's exact HP. Avoid covering the roof in close shots.
  drawBars(camera) {
    const st = this.st, bar = this.style.bar || {};
    this.barBg.reset();
    this.barFg.reset();
    _q.copy(camera.quaternion);
    _r.set(1, 0, 0).applyQuaternion(_q);
    const e = new THREE.Euler().setFromQuaternion(_q, "YXZ");
    const put = (x, y, z, w, h, frac, color) => {
      const size = kit.clamp(camera.position.distanceTo(_v.set(x, y, z)) / 42, 0.35, 1);
      w *= Math.sqrt(size);
      h *= size;
      this.barBg.add(x, y, z, w + 0.07 * size, bar.bgColor ?? 0x101216, e.x, e.y, e.z, h + 0.07 * size, 1);
      const fw = Math.max(0.001, w * frac);
      const off = -(w - fw) / 2;
      this.barFg.add(x + _r.x * off, y + _r.y * off + 0.001, z + _r.z * off, fw, color, e.x, e.y, e.z, h, 1);
    };
    const col = (f) => (f > 0.5 ? bar.good ?? 0x67d67f : f > 0.25 ? bar.mid ?? 0xf2c14e : bar.bad ?? 0xe0504a);
    for (const b of st.buildings) {
      const s = b.s;
      if (!s) continue;
      const frac = Math.max(0, b.hp / s.maxHp);
      if (s.type === "core") {
        if (frac < 1) put(s.x + s.size / 2, (bar.coreY ?? 3.6), s.y + s.size / 2, 2.8, 0.21, frac, bar.core ?? col(frac));
      } else if (frac < (s.type === "wall" ? 0.7 : 0.999) && b.buildLeft <= 0) {
        put(s.x + s.size / 2, s.type === "mg_tower" || s.type === "autocannon" ? 2.0 : s.type === "wall" ? 1.25 : 1.45, s.y + s.size / 2, 0.7 * Math.max(1, s.size * 0.8), 0.12, frac, col(frac));
      }
    }
    for (const u of st.units) {
      const frac = Math.max(0, u.hp / u.maxHp);
      if (frac >= 0.999) continue;
      put(u.x, (u.type === "jet" ? JET_ALT + 0.8 : u.type === "mech" ? 2.14 : 1.3), u.z, 0.8, 0.11, frac, col(frac));
    }
    this.barBg.commit();
    this.barFg.commit();
  }

  counts() {
    const st = this.st;
    let parts = 0;
    for (const p of Object.values(this.layers)) parts += p.n;
    return st ? { units: st.units.length, buildings: st.buildings.length, shots: st.shots.length, particles: parts } : null;
  }
}
