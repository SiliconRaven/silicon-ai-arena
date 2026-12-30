// Shared 3D helpers for the styles: merged vertex-coloured models, rounded boxes, canvas textures, outlines.
import * as THREE from "three";
import { mergeGeometries, mergeVertices } from "./vendor/BufferGeometryUtils.js";

export { THREE };
export const UI_FONT = '"Microsoft YaHei","PingFang SC","Noto Sans CJK SC",system-ui,sans-serif';

const _m = new THREE.Matrix4(), _q = new THREE.Quaternion(), _e = new THREE.Euler(), _v = new THREE.Vector3(), _s = new THREE.Vector3();

// Matrix from position, rotation (radians, XYZ) and scale.
export function mat(x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1) {
  _e.set(rx, ry, rz, "YXZ");
  _q.setFromEuler(_e);
  return new THREE.Matrix4().compose(_v.set(x, y, z), _q, _s.set(sx, sy, sz));
}

// A box whose edges are rounded by radius r (smooth normals).
export function roundedBox(w, h, d, r, seg = 4) {
  r = Math.min(r, w / 2, h / 2, d / 2);
  const g = new THREE.BoxGeometry(w, h, d, seg, seg, seg);
  const p = g.attributes.position, n = g.attributes.normal;
  const hx = w / 2 - r, hy = h / 2 - r, hz = d / 2 - r;
  const v = new THREE.Vector3(), c = new THREE.Vector3();
  for (let i = 0; i < p.count; i++) {
    v.fromBufferAttribute(p, i);
    // Spread the segments towards the edges so the rounding has vertices to bend.
    const sx = Math.sign(v.x), sy = Math.sign(v.y), sz = Math.sign(v.z);
    const ex = (q, half) => { const t = Math.abs(q) / half; return Math.sign(q) * half * Math.pow(t, 0.45); };
    v.set(ex(v.x, w / 2) || 0, ex(v.y, h / 2) || 0, ex(v.z, d / 2) || 0);
    c.set(Math.max(-hx, Math.min(hx, v.x)), Math.max(-hy, Math.min(hy, v.y)), Math.max(-hz, Math.min(hz, v.z)));
    const dv = v.clone().sub(c);
    if (dv.lengthSq() < 1e-12) dv.set(n.getX(i), n.getY(i), n.getZ(i));
    dv.normalize();
    p.setXYZ(i, c.x + dv.x * r, c.y + dv.y * r, c.z + dv.z * r);
    n.setXYZ(i, dv.x, dv.y, dv.z);
    void sx; void sy; void sz;
  }
  return g;
}

// Collects coloured parts and merges them into one geometry (one draw call per model piece).
export class Model {
  constructor() { this.parts = []; }
  add(geo, color, m) {
    let g = geo.index ? geo.toNonIndexed() : geo.clone();
    for (const k of Object.keys(g.attributes)) if (k !== "position" && k !== "normal") g.deleteAttribute(k);
    if (!g.attributes.normal) g.computeVertexNormals();
    if (m) g.applyMatrix4(m);
    const c = new THREE.Color(color);
    const arr = new Float32Array(g.attributes.position.count * 3);
    for (let i = 0; i < arr.length; i += 3) { arr[i] = c.r; arr[i + 1] = c.g; arr[i + 2] = c.b; }
    g.setAttribute("color", new THREE.BufferAttribute(arr, 3));
    this.parts.push(g);
    return this;
  }
  box(w, h, d, x, y, z, color, o = {}) {
    const g = o.r ? roundedBox(w, h, d, o.r, o.seg || 3) : new THREE.BoxGeometry(w, h, d);
    return this.add(g, color, mat(x, y, z, o.rx || 0, o.ry || 0, o.rz || 0));
  }
  cyl(rt, rb, h, x, y, z, color, o = {}) {
    const g = new THREE.CylinderGeometry(rt, rb, h, o.seg || 12, 1, !!o.open);
    return this.add(g, color, mat(x, y, z, o.rx || 0, o.ry || 0, o.rz || 0, o.sx || 1, 1, o.sz || 1));
  }
  sphere(r, x, y, z, color, o = {}) {
    const g = o.ico !== undefined ? new THREE.IcosahedronGeometry(r, o.ico) : new THREE.SphereGeometry(r, o.seg || 12, o.rings || 8);
    return this.add(g, color, mat(x, y, z, o.rx || 0, o.ry || 0, o.rz || 0, o.sx || 1, o.sy || 1, o.sz || 1));
  }
  cone(r, h, x, y, z, color, o = {}) {
    const g = new THREE.ConeGeometry(r, h, o.seg || 12);
    return this.add(g, color, mat(x, y, z, o.rx || 0, o.ry || 0, o.rz || 0, o.sx || 1, 1, o.sz || 1));
  }
  torus(r, t, x, y, z, color, o = {}) {
    const g = new THREE.TorusGeometry(r, t, o.rs || 6, o.ts || 16);
    return this.add(g, color, mat(x, y, z, o.rx || 0, o.ry || 0, o.rz || 0));
  }
  geometry() {
    if (!this.parts.length) return new THREE.BufferGeometry();
    const g = mergeGeometries(this.parts, false);
    g.computeBoundingSphere();
    return g;
  }
}

// Same geometry with shared corner vertices and smooth normals, for inverted-hull outlines.
export function outlineGeometry(geo) {
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", geo.attributes.position.clone());
  const m = mergeVertices(g, 1e-3);
  m.computeVertexNormals();
  return m;
}

// Black (or any colour) back faces pushed out along the smooth normals: a cartoon outline around a mesh.
export function outlineMaterial(color = 0x15121a, width = 0.04) {
  const m = new THREE.MeshBasicMaterial({ color, side: THREE.BackSide });
  m.onBeforeCompile = (sh) => {
    sh.vertexShader = sh.vertexShader.replace("#include <begin_vertex>", `#include <begin_vertex>\n transformed += normalize(normal) * ${width.toFixed(4)};`);
  };
  m.customProgramCacheKey = () => "outline" + width;
  return m;
}

export function canvasTexture(w, h, draw, opts = {}) {
  const c = document.createElement("canvas");
  c.width = w; c.height = h;
  const g = c.getContext("2d");
  draw(g, w, h);
  const t = new THREE.CanvasTexture(c);
  t.colorSpace = THREE.SRGBColorSpace;
  t.anisotropy = 4;
  if (opts.repeat) { t.wrapS = t.wrapT = THREE.RepeatWrapping; t.repeat.set(opts.repeat[0], opts.repeat[1]); }
  if (opts.nearest) { t.magFilter = THREE.NearestFilter; t.minFilter = THREE.NearestFilter; t.generateMipmaps = false; }
  return t;
}

// A flat label lying on the ground (canvas text on a plane), centred at (x, z).
export function groundText(text, x, z, size, color, o = {}) {
  const font = o.font || `bold 64px ${UI_FONT}`;
  const tmp = document.createElement("canvas").getContext("2d");
  tmp.font = font;
  const tw = Math.ceil(tmp.measureText(text).width) + 24;
  const tex = canvasTexture(tw, 96, (g, w, h) => {
    g.font = font;
    g.textAlign = "center";
    g.textBaseline = "middle";
    if (o.stroke) { g.lineWidth = 10; g.strokeStyle = o.stroke; g.lineJoin = "round"; g.strokeText(text, w / 2, h / 2); }
    g.fillStyle = color;
    g.fillText(text, w / 2, h / 2);
  });
  const mtl = new THREE.MeshBasicMaterial({ map: tex, transparent: true, depthWrite: false, opacity: o.opacity ?? 1, blending: o.additive ? THREE.AdditiveBlending : THREE.NormalBlending });
  const plane = new THREE.Mesh(new THREE.PlaneGeometry((size * tw) / 96, size), mtl);
  plane.rotation.set(-Math.PI / 2, 0, o.rot || 0);
  plane.position.set(x, o.y ?? 0.02, z);
  plane.renderOrder = 2;
  return plane;
}

// Radial soft blob texture (shadows, glows, puffs).
export function blobTexture(inner = "rgba(0,0,0,0.55)", outer = "rgba(0,0,0,0)") {
  return canvasTexture(64, 64, (g) => {
    const gr = g.createRadialGradient(32, 32, 2, 32, 32, 31);
    gr.addColorStop(0, inner);
    gr.addColorStop(1, outer);
    g.fillStyle = gr;
    g.fillRect(0, 0, 64, 64);
  });
}

// Deterministic pseudo-random in [0,1) from integers.
export function rnd(a, b = 0, c = 0) {
  let h = (a * 374761393 + b * 668265263 + c * 1440662683) | 0;
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  h = Math.imul(h ^ (h >>> 16), 2246822519);
  h ^= h >>> 13;
  return (h >>> 0) / 4294967296;
}

// Smooth value noise in 2D (deterministic), 0..1.
export function noise2(x, y, seed = 0) {
  const xi = Math.floor(x), yi = Math.floor(y), xf = x - xi, yf = y - yi;
  const s = (t) => t * t * (3 - 2 * t);
  const a = rnd(xi, yi, seed), b = rnd(xi + 1, yi, seed), c = rnd(xi, yi + 1, seed), d = rnd(xi + 1, yi + 1, seed);
  const u = s(xf), v = s(yf);
  return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

// Per-instance opacity for a material used by an InstancedMesh (attribute instanceAlpha).
export function withInstanceAlpha(material) {
  material.transparent = true;
  const prev = material.onBeforeCompile;
  material.onBeforeCompile = (sh, r) => {
    if (prev) prev(sh, r);
    sh.vertexShader = "attribute float instanceAlpha;\nvarying float vIAlpha;\n" + sh.vertexShader.replace("#include <begin_vertex>", "#include <begin_vertex>\n vIAlpha = instanceAlpha;");
    sh.fragmentShader = "varying float vIAlpha;\n" + sh.fragmentShader
      .replace("vec4 diffuseColor = vec4( diffuse, opacity );", "vec4 diffuseColor = vec4( diffuse, opacity * vIAlpha );");
  };
  const key = material.customProgramCacheKey ? material.customProgramCacheKey.bind(material) : () => "";
  material.customProgramCacheKey = () => key() + "|ialpha";
  return material;
}

const _qz = new THREE.Quaternion(), _zAxis = new THREE.Vector3(0, 0, 1);

// Instanced particle layer: the world fills it from scratch every frame (count, matrices, colours, opacity).
// opts: billboard (face the camera), alpha (per-instance opacity), outline (material for a twin mesh drawn with the
// same matrices, e.g. a cartoon outline), castShadow, renderOrder.
export class Particles {
  constructor(geometry, material, max, opts = {}) {
    if (opts.alpha) withInstanceAlpha(material);
    this.mesh = new THREE.InstancedMesh(geometry, material, max);
    this.mesh.instanceMatrix.setUsage(THREE.DynamicDrawUsage);
    this.mesh.frustumCulled = false;
    this.mesh.castShadow = !!opts.castShadow;
    this.mesh.receiveShadow = !!opts.receiveShadow;
    this.mesh.renderOrder = opts.renderOrder || 0;
    if (opts.colors !== false) {
      this.mesh.instanceColor = new THREE.InstancedBufferAttribute(new Float32Array(max * 3).fill(1), 3);
      this.mesh.instanceColor.setUsage(THREE.DynamicDrawUsage);
    }
    if (opts.alpha) {
      this.alphaAttr = new THREE.InstancedBufferAttribute(new Float32Array(max).fill(1), 1);
      this.alphaAttr.setUsage(THREE.DynamicDrawUsage);
      geometry.setAttribute("instanceAlpha", this.alphaAttr);
    }
    if (opts.outline) {
      this.twin = new THREE.InstancedMesh(opts.outlineGeometry || geometry, opts.outline, max);
      this.twin.instanceMatrix = this.mesh.instanceMatrix;
      this.twin.frustumCulled = false;
      this.twin.renderOrder = this.mesh.renderOrder;
      this.mesh.add(this.twin);
    }
    this.max = max;
    this.n = 0;
    this.billboard = !!opts.billboard;
    this._c = new THREE.Color();
  }
  reset() { this.n = 0; }
  // Position, uniform or per-axis scale, rotation (YXZ), colour and opacity.
  add(x, y, z, s, color, rx = 0, ry = 0, rz = 0, sy, sz, alpha = 1) {
    if (this.n >= this.max || !(s > 0.0001) || alpha <= 0.002) return;
    if (this.billboard && this.camQ) _q.copy(this.camQ).multiply(_qz.setFromAxisAngle(_zAxis, rz));
    else { _e.set(rx, ry, rz, "YXZ"); _q.setFromEuler(_e); }
    _m.compose(_v.set(x, y, z), _q, _s.set(s, sy ?? s, sz ?? s));
    this.mesh.setMatrixAt(this.n, _m);
    if (this.mesh.instanceColor && color !== undefined && color !== null) {
      if (typeof color === "number" || typeof color === "string") this._c.set(color); else this._c.copy(color);
      this.mesh.setColorAt(this.n, this._c);
    }
    if (this.alphaAttr) this.alphaAttr.setX(this.n, alpha);
    this.n++;
  }
  commit() {
    this.mesh.count = this.n;
    this.mesh.visible = this.n > 0;
    this.mesh.instanceMatrix.needsUpdate = true;
    if (this.mesh.instanceColor) this.mesh.instanceColor.needsUpdate = true;
    if (this.alphaAttr) this.alphaAttr.needsUpdate = true;
    if (this.twin) this.twin.count = this.n;
  }
}

export const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
export const ease = { out: (k) => 1 - (1 - k) * (1 - k), in: (k) => k * k, outCubic: (k) => 1 - Math.pow(1 - k, 3) };
export const lerp = (a, b, k) => a + (b - a) * k;
export function mixColor(a, b, k) { return new THREE.Color(a).lerp(new THREE.Color(b), k); }
