// One opaque surface, in replay cells. The islands occlude the water and cast
// real shadows on it. No previous frame or offscreen render is needed.
import { THREE, rnd } from "../kit.js";

const REACH = 10;
// The sample maps share their coastline. Keep the CPU pixels for the last
// layout only, with each world still owning and disposing its own GPU textures.
let lastShelf, wavePixels;

// For each stretch of coastline visit only its local shelf. The nearest edge
// wins in channels between islands. Square-root encoding reserves precision
// for the last few centimetres of swash without requiring float filtering.
function shelfData(loops, w, h) {
  const key = JSON.stringify([w, h, loops]);
  if (lastShelf?.key === key) return lastShelf;
  let left = 0, top = 0, right = w, bottom = h;
  for (const loop of loops) for (const [x, , z] of loop) {
    left = Math.min(left, x); top = Math.min(top, z);
    right = Math.max(right, x); bottom = Math.max(bottom, z);
  }
  const pad = REACH + 1;
  left -= pad; top -= pad;
  const scale = Math.min(10, 2048 / Math.max(right + pad - left, bottom + pad - top));
  const nx = Math.ceil((right + pad - left) * scale), nz = Math.ceil((bottom + pad - top) * scale);
  const extent = new THREE.Vector4(left, top, scale / nx, scale / nz);
  const radius = REACH * scale;
  const nearest = new Float32Array(nx * nz).fill(radius * radius);
  for (const loop of loops) for (let i = 0; i < loop.length; i++) {
    const a = loop[i], b = loop[(i + 1) % loop.length];
    const x0 = (a[0] - left) * scale - 0.5, z0 = (a[2] - top) * scale - 0.5;
    const dx = (b[0] - a[0]) * scale, dz = (b[2] - a[2]) * scale;
    const inv = 1 / (dx * dx + dz * dz || 1);
    const xMin = Math.ceil(x0 + Math.min(dx, 0) - radius), xMax = x0 + Math.max(dx, 0) + radius;
    const zMin = Math.ceil(z0 + Math.min(dz, 0) - radius), zMax = z0 + Math.max(dz, 0) + radius;
    for (let z = zMin; z <= zMax; z++) {
      for (let x = xMin, j = z * nx + x; x <= xMax; x++, j++) {
        const u = x - x0, v = z - z0;
        const t = Math.max(0, Math.min(1, (u * dx + v * dz) * inv));
        const ex = u - dx * t, ez = v - dz * t, d2 = ex * ex + ez * ez;
        if (d2 < nearest[j]) nearest[j] = d2;
      }
    }
  }
  const pixels = new Uint8Array(nearest.length);
  for (let i = 0; i < pixels.length; i++) pixels[i] = Math.round(255 * Math.sqrt(Math.sqrt(nearest[i]) / radius));
  lastShelf = { key, pixels, nx, nz, extent };
  return lastShelf;
}

// A seamless tile of crossing waves: RG = surface slope, A = height. Store
// cellular edges in B for the light focused on the sand and the foam filaments.
function waveData() {
  const n = 256, cells = 12;
  const pixels = new Uint8ClampedArray(n * n * 4);
  const sine = Float32Array.from({ length: n }, (_, i) => Math.sin(i * 2 * Math.PI / n));
  const waves = Array.from({ length: 24 }, (_, i) => {
    const angle = rnd(i, 814) * Math.PI, freq = 5 + rnd(i, 52) ** 2 * 22;
    const x = Math.round(freq * Math.cos(angle)), z = Math.round(freq * Math.sin(angle));
    return { x, z, nx: x / freq, nz: z / freq, phase: Math.floor(rnd(i, 32) * n) };
  });
  const offsets = Array.from({ length: cells * cells }, (_, i) => [rnd(i, 45), rnd(i, 73)]);
  for (let z = 0; z < n; z++) for (let x = 0; x < n; x++) {
    let sx = 0, sz = 0, height = 0;
    for (const wave of waves) {
      const k = (wave.x * x + wave.z * z + wave.phase) & 255;
      sx += sine[k] * wave.nx;
      sz += sine[k] * wave.nz;
      height += sine[(k + 64) & 255];
    }
    const u = x * cells / n, v = z * cells / n;
    let first = 8, second = 8;
    for (let j = Math.floor(v) - 1; j <= v + 1; j++) for (let i = Math.floor(u) - 1; i <= u + 1; i++) {
      const offset = offsets[(j + cells) % cells * cells + (i + cells) % cells];
      const d = (u - i - offset[0]) ** 2 + (v - j - offset[1]) ** 2;
      if (d < first) { second = first; first = d; } else if (d < second) second = d;
    }
    const k = (z * n + x) * 4;
    pixels[k] = 128 + sx * 20;
    pixels[k + 1] = 128 + sz * 20;
    pixels[k + 2] = 255 * (1 - 4.5 * (Math.sqrt(second) - Math.sqrt(first)));
    pixels[k + 3] = 128 + height * 14;
  }
  return { pixels: new Uint8Array(pixels.buffer), n };
}

const vertexShader = `
  #include <common>
  #include <fog_pars_vertex>
  #include <shadowmap_pars_vertex>
  varying vec3 vSea;
  void main() {
    vec4 worldPosition = modelMatrix * vec4(position, 1.);
    vec4 mvPosition = viewMatrix * worldPosition;
    vec3 transformedNormal = normalMatrix * normal;
    vSea = worldPosition.xyz;
    gl_Position = projectionMatrix * mvPosition;
    #include <shadowmap_vertex>
    #include <fog_vertex>
  }
`;

const fragmentShader = `
  #include <common>
  #include <packing>
  #include <fog_pars_fragment>
  #include <bsdfs>
  #include <lights_pars_begin>
  #include <shadowmap_pars_fragment>
  #include <shadowmask_pars_fragment>
  uniform sampler2D shelf, waves;
  uniform vec4 extent;
  uniform float seconds;
  varying vec3 vSea;

  void main() {
    vec2 p = vSea.xz;
    float t = seconds;
    float shore = pow2(texture2D(shelf, (p - extent.xy) * extent.zw).r) * ${REACH}.0;
    float sun = getShadowMask();
    vec3 eye = normalize(cameraPosition - vSea);

    // Sandbars stay fixed under three moving wave trains. Tilt and distort
    // each one differently so the highlights split as they travel.
    mat2 turn = mat2(.87, .49, -.49, .87);
    vec4 bank = texture2D(waves, p * .0087);
    vec4 reef = texture2D(waves, turn * p * .031 + bank.rg * .058);
    vec4 a = texture2D(waves, p * vec2(.032, .086) + bank.gr * .037 + vec2(.007, .019) * t);
    vec4 b = texture2D(waves, turn * p * vec2(.079, .145) + a.rg * .025 + vec2(-.011, .026) * t);
    vec4 c = texture2D(waves, p * vec2(.159, .28) + b.gr * .042 - vec2(.017, .031) * t);
    vec2 slope = (.32 * (a.rg - .5) + .26 * (b.rg - .5) + .22 * (c.rg - .5)) * vec2(.68, 1.18);
    vec3 n = normalize(vec3(slope.x, 1., slope.y));
    vec3 skyRay = reflect(-eye, n);

    // Warm sand, aquamarine shelf, turquoise channel, blue open sea.
    float depth = shore * (.59 + bank.a * .61 + reef.a * .21) + min(shore, 1.) * slope.y * .64;
    vec3 color = mix(vec3(.48, .85, .62), vec3(.047, .68, .557), smoothstep(.04, 1.6, depth));
    color = mix(color, vec3(.003, .377, .47), smoothstep(.82, 4.2, depth));
    color = mix(color, vec3(.003, .128, .333), smoothstep(2.4, 9.7, depth));
    color *= .79 + bank.g * .21 + reef.r * .15 + a.a * .06;
    vec4 focus = texture2D(waves, turn * p * .085 + slope * .073 + a.gr * .033);
    vec4 lace = texture2D(waves, p * .31 + b.rg * .087 - vec2(.008, .016) * t);
    float caustics = pow2(focus.b) * (.20 + a.b * .75) + pow2(b.b) * .17;
    color += vec3(.115, .265, .206) * caustics * (1. - smoothstep(1., 5., depth)) * sun;

    // Sky reflection and sharp light scattered by the smallest wavelets.
    vec3 sky = mix(vec3(.86, .98, 1.), vec3(.09, .43, .81), smoothstep(-.1, .95, skyRay.y));
    color = mix(color, sky, .032 + .56 * pow(1. - saturate(dot(eye, n)), 2.45));
    float glitter = smoothstep(.73, .94, .42 * b.a + .42 * c.a + .16 * a.g);
    float glint = glitter * (.18 + .86 * smoothstep(.4, .94, skyRay.y));
    #if NUM_DIR_LIGHTS > 0
      vec3 lightDir = inverseTransformDirection(directionalLights[0].direction, viewMatrix);
      float alignment = saturate(dot(lightDir, skyRay));
      glint += .095 * pow(alignment, 8.) + 2.4 * pow(alignment, 250.);
    #endif
    color += vec3(1., .974, .87) * glint * sun;

    // Incoming crests fragment into patches, with a much finer layer of
    // bubbles clinging to the actual edge as the next wave rolls in.
    float aa = min(.16, .026 + .58 * fwidth(shore));
    float spread = .23 + .11 * sin(1.68 * t + bank.a * 7. + reef.g * 3.) + .19 * (a.g - .5);
    float edge = shore + .10 * (c.g - .5) + .13 * (b.r - .5);
    float wash = 1. - smoothstep(spread - aa, spread + aa, edge);
    float front = 1. - smoothstep(.014, .065 + aa, abs(edge - spread));
    float swell = sin(4.3 * edge + t * 1.63 + reef.a * 2.4 + bank.r * 4. + a.g);
    float breaker = smoothstep(.72, .99, swell) * smoothstep(.27, .7, a.a) * (1. - smoothstep(.25, 2.1, shore));
    float froth = smoothstep(.31, .75, .53 * lace.b + .35 * lace.a + .28 * c.b + .15 * b.a);
    float foam = wash * (.45 + .62 * froth) + front * .56 + breaker * (.16 + .87 * froth);
    color = mix(color, vec3(.937, 1., .977), saturate(foam));
    color *= mix(vec3(.41, .61, .77), vec3(1.), sun);

    gl_FragColor = vec4(color, 1.);
    #include <tonemapping_fragment>
    #include <colorspace_fragment>
    #include <fog_fragment>
  }
`;

export function addSea(scene, w, h, seaLevel, shorelines) {
  const { pixels, nx, nz, extent } = shelfData(shorelines, w, h);
  const map = new THREE.DataTexture(pixels, nx, nz, THREE.RedFormat);
  map.magFilter = map.minFilter = THREE.LinearFilter;
  map.needsUpdate = true;
  wavePixels ??= waveData();
  const waves = new THREE.DataTexture(wavePixels.pixels, wavePixels.n, wavePixels.n);
  waves.wrapS = waves.wrapT = THREE.RepeatWrapping;
  waves.generateMipmaps = true;
  waves.minFilter = THREE.LinearMipmapLinearFilter;
  waves.magFilter = THREE.LinearFilter;
  waves.needsUpdate = true;
  const uniforms = THREE.UniformsUtils.merge([THREE.UniformsLib.fog, THREE.UniformsLib.lights]);
  Object.assign(uniforms, {
    shelf: { value: map }, waves: { value: waves }, extent: { value: extent }, seconds: { value: 0 },
  });
  const material = new THREE.ShaderMaterial({ vertexShader, fragmentShader, uniforms, fog: true, lights: true });
  material.addEventListener("dispose", () => { map.dispose(); waves.dispose(); });
  const sea = new THREE.Mesh(new THREE.PlaneGeometry(800, 800), material);
  sea.rotation.x = -Math.PI / 2;
  sea.position.set(w / 2, seaLevel, h / 2);
  sea.receiveShadow = true;
  sea.renderOrder = 1; // Draw after land so it can reject covered fragments early.
  scene.add(sea);
  return (time) => { uniforms.seconds.value = time; };
}
