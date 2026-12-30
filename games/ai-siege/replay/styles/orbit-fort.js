// Polar fusion station. Machinery is in cells, with Y up.
import { THREE, Model, mat } from "../kit.js";

export const TAU = Math.PI * 2, BOTH = [-1, 1];
export const DARK = 0x111a2b, STEEL = 0x38485e, RIM = 0x889ab4, WHITE = 0xe9f3ff;
export const ATTACK = { paint: 0x1375ee, dark: 0x113f9c, lamp: 0x37edff };
export const DEFENSE = { paint: 0xdd3037, dark: 0x852138, lamp: 0xff921f };
export const lit = (color, gain = 3.2) => new THREE.Color(color).multiplyScalar(gain);

// Keep light strips and ceramic panels in one draw. Only the signal colours
// exceed 1 in linear RGB, so they can be separated before lighting.
const armor = new THREE.MeshStandardMaterial({ vertexColors: true, roughness: 0.41, metalness: 0.29 });
armor.onBeforeCompile = shader => {
  shader.fragmentShader = shader.fragmentShader.replace("#include <emissivemap_fragment>", `
    #include <emissivemap_fragment>
    if (max(max(diffuseColor.r, diffuseColor.g), diffuseColor.b) > 1.01) {
      totalEmissiveRadiance += diffuseColor.rgb;
      diffuseColor.rgb *= 0.08;
    }`);
};

// Clipped corners, a sloping side wall and a narrow bevel to catch the sun.
export class Machine extends Model {
  plate(w, h, d, x, y, z, color, o = {}) {
    const cut = o.cut ?? Math.min(w, d) * 0.18;
    const bevel = Math.min(h * 0.24, 0.026, Math.min(w, d) * 0.08);
    const rim = (v, s, b) => {
      const a = w * s / 2 - b, c = d * s / 2 - b, k = cut * s;
      return [[-a + k, v, c], [a - k, v, c], [a, v, c - k], [a, v, -c + k],
        [a - k, v, -c], [-a + k, v, -c], [-a, v, -c + k], [-a, v, c - k]];
    };
    const lo = rim(-h / 2, 1, 0), mid = rim(h / 2 - bevel, o.top ?? 1, 0), hi = rim(h / 2, o.top ?? 1, bevel);
    const p = [];
    for (let i = 0; i < 8; i++) {
      const j = (i + 1) % 8;
      for (const [a, b] of [[lo, mid], [mid, hi]]) p.push(...a[i], ...a[j], ...b[j], ...a[i], ...b[j], ...b[i]);
      if (i > 0 && i < 7) p.push(...hi[0], ...hi[i], ...hi[j], ...lo[0], ...lo[j], ...lo[i]);
    }
    const g = new THREE.BufferGeometry().setAttribute("position", new THREE.Float32BufferAttribute(p, 3));
    this.add(g, color, mat(x, y, z, o.rx, o.ry, o.rz));
  }
  mesh() {
    const mesh = new THREE.Mesh(this.geometry(), armor);
    mesh.castShadow = mesh.receiveShadow = true;
    return mesh;
  }
}

function station(team) {
  const m = new Machine(), oct = { seg: 8, ry: TAU / 16 };
  m.plate(2.98, 0.19, 2.98, 0, 0.095, 0, DARK, { cut: 0.43 });
  m.plate(2.94, 0.21, 2.94, 0, 0.28, 0, STEEL, { top: 0.92, cut: 0.49 });
  m.cyl(1.165, 1.399, 0.67, 0, 0.659, 0, DARK, oct);
  m.cyl(1.187, 1.264, 0.163, 0, 0.923, 0, team.paint, oct);
  m.cyl(1.124, 1.201, 0.14, 0, 1.054, 0, WHITE, { seg: 24 });
  m.cyl(0.926, 1.035, 0.11, 0, 1.18, 0, STEEL, { seg: 24 });
  m.cyl(0.817, 0.881, 0.091, 0, 1.266, 0, DARK, { seg: 24 });
  for (const r of [0.388, 0.572, 0.747]) m.torus(r, 0.027, 0, 1.32, 0, lit(team.lamp), { rx: TAU / 4, ts: 36, rs: 5 });
  m.cyl(0.303, 0.361, 0.045, 0, 1.32, 0, lit(0xffcb70, 5), { seg: 24 });

  // Four radial heat exchangers flanking recessed service bays.
  const bay = new Machine();
  bay.plate(1.06, 0.69, 0.53, 0, 0.65, 1.159, WHITE, { top: 0.84 });
  bay.box(0.698, 0.486, 0.173, 0, 0.59, 1.346, DARK, { rx: -0.069 });
  for (let i = 0; i < 5; i++) bay.box(0.541, 0.044, 0.081, 0, 0.402 + i * 0.08, 1.422, STEEL, { rx: 0.36 });
  bay.box(0.483, 0.042, 0.05, 0, 0.796, 1.423, lit(team.lamp));
  bay.plate(0.83, 0.121, 0.409, 0, 1.03, 1.16, team.paint);
  for (const side of BOTH) {
    const x = side * 0.586;
    bay.plate(0.264, 0.463, 0.553, x, 0.54, 1.125, team.dark, { top: 0.91 });
    for (const k of [-1, 0, 1]) bay.box(0.131, 0.041, 0.084, x, 0.558 + k * 0.084, 1.381, RIM);
  }
  const pod = new Machine();
  pod.plate(0.697, 0.936, 0.686, 0, 0.761, 1.387, STEEL, { top: 0.86 });
  pod.plate(0.659, 0.401, 0.595, 0, 1.286, 1.447, team.paint, { top: 0.891 });
  pod.plate(0.443, 0.092, 0.38, 0, 1.503, 1.451, DARK);
  for (let k = -2; k <= 2; k++) pod.box(0.292, 0.052, 0.031, 0, 1.552, 1.451 + k * 0.058, STEEL);
  for (const side of BOTH) {
    pod.plate(0.166, 0.876, 0.454, side * 0.217, 0.79, 1.59, WHITE, { rx: -0.151 });
    pod.box(0.039, 0.486, 0.053, side * 0.213, 0.813, 1.814, lit(team.lamp), { rx: -0.151 });
  }
  for (let j = 0; j < 5; j++) pod.box(0.259, 0.068, 0.159, 0, 0.48 + j * 0.135, 1.721, DARK, { rx: 0.41 });
  pod.box(0.222, 0.063, 0.104, 0, 1.262, 1.71, lit(team.lamp));
  const section = bay.geometry(), radiator = pod.geometry().translate(0, 0, -0.047);
  for (let i = 0; i < 4; i++) {
    m.parts.push(section.clone().rotateY(i * TAU / 4));
    m.parts.push(radiator.clone().rotateY((i + 0.5) * TAU / 4));
  }
  for (let i = 0; i < 16; i++) {
    const a = TAU * i / 16;
    m.plate(0.174, 0.151, 0.252, 0.922 * Math.sin(a), 1.233, 0.922 * Math.cos(a), i % 2 ? RIM : WHITE, { ry: a });
  }
  return m.mesh();
}

// Annular sectors lie in XY. Their local Z axis is the bearing.
function arc(m, r, w, depth, a, angle, z, color) {
  const count = Math.ceil(55 * angle / TAU);
  const pos = [];
  const at = (u, radius, dz) => [radius * Math.cos(u), radius * Math.sin(u), z + dz * depth / 2];
  const edge = u => [at(u, r, 1), at(u, r + w, 1), at(u, r + w, -1), at(u, r, -1)];
  const quad = (a, b, c, d) => pos.push(...a, ...b, ...c, ...a, ...c, ...d);
  let prev = edge(a);
  quad(...prev.slice().reverse());
  for (let j = 1; j <= count; j++) {
    const next = edge(a + angle * j / count);
    for (let k = 0; k < 4; k++) {
      const q = (k + 1) % 4;
      quad(prev[k], prev[q], next[q], next[k]);
    }
    prev = next;
  }
  quad(...prev);
  m.add(new THREE.BufferGeometry().setAttribute("position", new THREE.Float32BufferAttribute(pos, 3)), color);
}

function bearing(team, outer) {
  const m = new Machine(), r = outer ? 1.205 : 0.88, n = outer ? 8 : 5, step = TAU / n;
  m.torus(r + 0.051, 0.043, 0, 0, 0, STEEL, { ts: 64, rs: 6 });
  m.torus(r - 0.012, 0.014, 0, 0, 0, lit(team.lamp), { ts: 64, rs: 5 });
  for (let k = 0; k < n; k++) {
    const a = k * step;
    arc(m, r, outer ? 0.165 : 0.091, 0.147, a, step * 0.829, 0, DARK);
    arc(m, r + 0.018, outer ? 0.173 : 0.093, 0.181, a + 0.024, step * 0.63, 0, outer ? WHITE : RIM);
    arc(m, r + 0.01, outer ? 0.182 : 0.097, 0.195, a + step * 0.639, step * 0.132, 0, team.paint);
    for (const side of BOTH) {
      arc(m, r + 0.04, 0.028, 0.024, a + 0.061, step * 0.343, side * 0.094, lit(team.lamp));
      if (outer) arc(m, r + 0.096, 0.042, 0.018, a + 0.092, step * 0.431, side * 0.094, STEEL);
    }
    if (outer) {
      const u = a + step * 0.88, x = Math.cos(u), y = Math.sin(u);
      m.box(0.279, 0.075, 0.221, x * 1.303, y * 1.303, 0, STEEL, { rz: u });
      m.box(0.072, 0.081, 0.237, x * 1.4, y * 1.4, 0, lit(0xffbc47), { rz: u });
    }
  }
  return m.mesh();
}

function plasma() {
  const material = new THREE.ShaderMaterial({
    uniforms: { phase: { value: 0 } },
    vertexShader: `
      varying vec3 p, viewNormal, eye;
      void main() {
        p = normalize(position);
        viewNormal = normalMatrix * normal;
        vec4 mv = modelViewMatrix * vec4(position, 1.);
        eye = -mv.xyz;
        gl_Position = projectionMatrix * mv;
      }`,
    fragmentShader: `
      uniform float phase;
      varying vec3 p, viewNormal, eye;
      void main() {
        vec3 q = p * 3.2;
        float heat = 0.;
        for (int i = 0; i < 4; ++i) {
          q = q.yzx * 1.57 + 1.3 * sin(q.zxy + phase * .71);
          heat += abs(dot(sin(q + phase), cos(q.zxy - phase))) * .23;
        }
        float rim = pow(1. - clamp(dot(normalize(viewNormal), normalize(eye)), 0., 1.), 1.6);
        vec3 fire = mix(vec3(2.7,.095,.006), vec3(5.,2.85,.3), smoothstep(.19,1.14,heat));
        gl_FragColor = vec4(fire + (rim * rim) * vec3(6.,3.55,1.2), 1.);
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }`,
  });
  return new THREE.Mesh(new THREE.SphereGeometry(0.625, 48, 28), material);
}

function corona() {
  const n = 96, pixels = new Uint8Array(4 * n * n);
  for (let j = 0; j < n; j++) for (let i = 0; i < n; i++) {
    const r = Math.hypot(i + 0.5 - n / 2, j + 0.5 - n / 2) * 2 / n;
    const v = Math.max(0, 1 - r) ** 2.8;
    pixels.set([255, 255, 255, Math.round(v * 255)], 4 * (j * n + i));
  }
  const map = new THREE.DataTexture(pixels, n, n);
  map.magFilter = map.minFilter = THREE.LinearFilter;
  map.needsUpdate = true;
  return new THREE.Sprite(new THREE.SpriteMaterial({
    map, color: lit(0xff7617, 3.27), blending: THREE.AdditiveBlending, depthWrite: false, transparent: true,
  }));
}

export function reactor(team) {
  const root = new THREE.Group(), orb = plasma(), glow = corona();
  const outer = bearing(team, true), inner = bearing(team, false);
  outer.position.y = inner.position.y = 2.69;
  root.add(station(team), outer, inner, orb, glow);
  function update(tick) {
    orb.material.uniforms.phase.value = tick * 0.021;
    orb.position.y = glow.position.y = 2.69 + 0.045 * Math.sin(tick * 0.073);
    glow.scale.setScalar(2.897 + 0.091 * Math.sin(tick * 0.143));
    outer.rotation.set(-0.31, -0.431 + 0.17 * Math.sin(tick * 0.011), tick * 0.009, "YXZ");
    inner.rotation.set(0.874, -0.763 + 0.18 * Math.cos(tick * 0.013), -tick * 0.023, "YXZ");
  }
  update(0);
  return { root, turret: null, update };
}

// Both axes may adjoin another cell. Project a hex field on the side faces,
// fading out the fine lines once they become smaller than the pixel grid.
function shield(time) {
  return new THREE.ShaderMaterial({
    uniforms: { tick: time }, transparent: true, depthWrite: false,
    vertexShader: `
      varying vec2 st;
      varying float topFace, offset;
      void main() {
        st = uv;
        topFace = abs(normal.y);
        offset = dot(instanceMatrix[3].xz, vec2(.93, .66));
        gl_Position = projectionMatrix * modelViewMatrix * instanceMatrix * vec4(position, 1.);
      }`,
    fragmentShader: `
      varying vec2 st;
      varying float topFace, offset;
      uniform float tick;
      void main() {
        vec2 p = (st - .5) * vec2(4., 3.1 + .9 * topFace);
        vec2 pitch = vec2(1., 1.73205);
        vec2 a = mod(p, pitch) - .5 * pitch;
        vec2 b = mod(p + .5 * pitch, pitch) - .5 * pitch;
        vec2 cell = abs(dot(a,a) < dot(b,b) ? a : b);
        float edge = .5 - max(cell.x, dot(cell, vec2(.5, .866025)));
        float px = max(fwidth(p.x), fwidth(p.y));
        float fade = 1. - smoothstep(.16, .45, px);
        float grid = (1. - smoothstep(.013, .036 + .41 * px, edge)) * fade;
        float pulse = pow(.5 + .5 * cos(5.2 * st.y + offset - tick * .066), 6.);
        float rim = pow(abs(st.x - .5) * 2., 4.) + .47 * pow(1. - st.y, 3.);
        float intensity = .64 * grid + .32 * pulse + .47 * rim;
        vec3 amber = mix(vec3(1.18, .046, .008), vec3(1.86, .43, .033), min(1., intensity));
        float alpha = (.32 + .45 * intensity) * (1. - .67 * topFace);
        gl_FragColor = vec4(amber, alpha);
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }`,
  });
}

export function wall(ctx) {
  const m = new Machine();
  m.plate(0.991, 0.137, 0.991, 0, 0.069, 0, DARK);
  m.plate(0.988, 0.212, 0.988, 0, 0.236, 0, STEEL, { top: 0.902 });
  m.plate(0.896, 0.102, 0.896, 0, 0.349, 0, DEFENSE.paint);
  for (const i of BOTH) for (const j of BOTH) {
    const x = i * 0.39, z = j * 0.39;
    m.plate(0.216, 0.266, 0.216, x, 0.462, z, WHITE, { top: 0.692 });
    m.box(0.102, 0.413, 0.102, x, 0.746, z, STEEL);
    m.box(0.145, 0.074, 0.145, x, 0.886, z, lit(0xff6317, 1.59));
    m.box(0.163, 0.075, 0.163, x, 0.963, z, DARK);
    m.box(0.081, 0.019, 0.081, x, 1.002, z, RIM);
  }
  const shell = m.mesh();
  const field = new THREE.BoxGeometry(0.78, 0.532, 0.78).translate(0, 0.643, 0);
  ctx.shieldTime = { value: 0 };
  return [
    { geometry: shell.geometry, material: shell.material },
    { geometry: field, material: shield(ctx.shieldTime), castShadow: false },
  ];
}
