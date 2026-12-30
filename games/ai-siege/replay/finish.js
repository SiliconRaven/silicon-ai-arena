// Single-view replay finish. Distances (including the AO radius) are in replay cells.
import * as THREE from "three";

const looks = {
  archipelago: { radius: 1.05, shadow: 3.6, glow: 0.075, grade: 0.85, vignette: 0.22, aperture: 1.9 },
  frontline:   { radius: 1.25, shadow: 3.2, glow: 0.065, grade: 1.10, vignette: 0.26, aperture: 0 },
  storybook:   { radius: 0.62, shadow: 1.1, glow: 0.000, grade: 0.09, vignette: 0.06, aperture: 0 },
  orbit:       { radius: 0.95, shadow: 3.1, glow: 0.155, grade: 0.74, vignette: 0.28, aperture: 0 },
};

const common = `
  varying vec2 vUv;
  uniform sampler2D beauty, zBuffer;
  uniform vec2 size;
  uniform vec4 lens; // view space pixel pitch at unit distance, near, near/far
  const vec3 luma = vec3(0.2126, 0.7152, 0.0722);
  float distanceAt(vec2 uv) {
    float z = texture2D(zBuffer, uv).x;
    return lens.z / ((1.0 - z) + z * lens.w);
  }
`;

// Evaluate one spiral per 2x2 block. Use the shallower change on each axis
// so silhouettes don't tilt the reconstructed normal towards the background.
const gather = common + `
  uniform float radius;
  uniform vec2 mist;
  vec3 positionAt(vec2 pixel) {
    pixel = clamp(pixel, vec2(0.5), size - 0.5);
    return vec3((pixel - 0.5 * size) * lens.xy, -1.0) * distanceAt(pixel / size);
  }
  vec3 slope(vec2 pixel, vec3 p, vec2 stepPx) {
    vec3 a = positionAt(pixel + stepPx) - p, b = p - positionAt(pixel - stepPx);
    return abs(a.z) < abs(b.z) ? a : b;
  }
  float occlusion(vec2 pixel, vec3 p) {
    vec3 n = cross(slope(pixel, p, vec2(2, 0)), slope(pixel, p, vec2(0, 2)));
    n *= inversesqrt(max(dot(n, n), 1e-20));
    float bias = 0.003 + 0.0000008 * p.z * p.z;
    float reach = min(52.0, radius / (-p.z * lens.y));
    float angle = 6.2831853 * fract(dot(gl_FragCoord.xy, vec2(0.754878, 0.569840)));
    vec2 dir = vec2(cos(angle), sin(angle));
    float sum = 0.0;
    for (int i = 0; i < 16; ++i) {
      float t = (float(i) + 0.5) / 16.0;
      vec2 offset = round(dir * (1.0 + reach * t * (0.45 + 0.55 * t)));
      vec3 v = positionAt(pixel + offset) - p;
      float d2 = dot(v, v);
      float horizon = (dot(n, v) - bias) * inversesqrt(d2 + 1e-8);
      sum += max(0.0, horizon - 0.085) * max(0.0, 1.0 - d2 / (radius * radius));
      dir = mat2(-0.737369, 0.675490, -0.675490, -0.737369) * dir;
    }
    return sum / 16.0;
  }
  void main() {
    vec2 pixel = floor(gl_FragCoord.xy) * 2.0 + 0.5;
    vec3 p = positionAt(pixel);
    float visibility = 1.0 - smoothstep(mist.x, mist.y, -p.z);
    float ao = visibility > 0.02 ? visibility * visibility * occlusion(pixel, p) : 0.0;
    vec3 light = texture2D(beauty, (pixel + 0.5) / size).rgb;
    float bright = smoothstep(0.68, 1.35, dot(light, luma));
    // Pack view depth into the two spare RGBA8 channels for edge-aware upsampling.
    float z = min(-p.z, 255.0);
    gl_FragColor = vec4(ao, bright, floor(z) / 255.0, fract(z));
  }
`;

const compose = common + `
  uniform sampler2D effects;
  uniform float shadow, glow, grade, vignette, aperture, focus;
  void main() {
    float z = distanceAt(vUv);
    vec2 at = (vUv * size - 0.5) * 0.5;
    float ao = 0.0, weight = 0.0, halo = 0.0, area = 0.0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
      vec2 tap = floor(at + 0.5) + vec2(x, y);
      vec4 data = texture2D(effects, (tap + 0.5) / ceil(size * 0.5));
      float dz = (dot(data.ba, vec2(255.0, 1.0)) - z) / (0.014 + 2.7 * z * lens.y);
      float spatial = exp2(-dot(tap - at, tap - at));
      float w = spatial / (1.0 + dz * dz);
      ao += data.r * w;
      weight += w;
      halo += spatial * data.g;
      area += spatial;
    }
    vec3 c = texture2D(beauty, vUv).rgb;
    float blur = smoothstep(0.33, 0.53, abs(vUv.y - 0.49)) * smoothstep(0.05, 0.23, abs(z / focus - 1.0));
    if (blur * aperture > 0.01) {
      vec2 s = aperture * blur * min(2.0, size.y / 900.0) / size;
      vec3 soft = texture2D(beauty, vUv + s).rgb + texture2D(beauty, vUv - s).rgb
                + texture2D(beauty, vUv + vec2(s.x, -s.y)).rgb + texture2D(beauty, vUv - vec2(s.x, -s.y)).rgb;
      c = mix(c, soft * 0.25, 0.68 * blur);
    }
    c *= exp2(-shadow * ao / max(weight, 0.2));
    c += vec3(1.0, 0.83, 0.61) * (glow * halo / area);
    gl_FragColor = vec4(c, 1.0);
    #include <tonemapping_fragment>
    float sun = smoothstep(0.05, 0.56, dot(gl_FragColor.rgb, luma));
    gl_FragColor.rgb *= 1.0 + grade * mix(vec3(-0.12, -0.035, 0.08), vec3(0.055, 0.01, -0.028), sun);
    gl_FragColor.rgb *= 1.0 - vignette * smoothstep(0.12, 0.50, dot(vUv - 0.5, vUv - 0.5));
    #include <colorspace_fragment>
  }
`;

const passes = new WeakMap();
function setup(renderer) {
  // Keep the original antialiased path on devices without multisampled HDR.
  if (!renderer.extensions.has("EXT_color_buffer_float")) return null;
  const gl = renderer.getContext();
  const counts = format => gl.getInternalformatParameter(gl.RENDERBUFFER, format, gl.SAMPLES) || [];
  const depthCounts = counts(gl.DEPTH_COMPONENT24);
  const samples = counts(gl.RGBA16F).find(n => n > 1 && n <= 4 && depthCounts.includes(n));
  if (!samples) return null;
  const frame = new THREE.WebGLRenderTarget(1, 1, {
    type: THREE.HalfFloatType, samples, depthTexture: new THREE.DepthTexture(1, 1),
  });
  const map = new THREE.WebGLRenderTarget(1, 1, {
    depthBuffer: false, minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter,
  });
  const uniforms = {
    beauty: { value: frame.texture }, zBuffer: { value: frame.depthTexture }, effects: { value: map.texture },
    lens: { value: new THREE.Vector4() }, size: { value: new THREE.Vector2() },
    mist: { value: new THREE.Vector2() }, focus: { value: 1 },
  };
  for (const name of Object.keys(looks.archipelago)) uniforms[name] = { value: 0 };
  const plane = new THREE.PlaneGeometry(2, 2);
  function pass(fragmentShader) {
    const material = new THREE.ShaderMaterial({
      uniforms, fragmentShader, depthTest: false, depthWrite: false,
      vertexShader: "varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position, 1.0); }",
    });
    const mesh = new THREE.Mesh(plane, material);
    mesh.frustumCulled = false;
    return mesh;
  }
  return {
    frame, map, uniforms, gather: pass(gather), compose: pass(compose),
    camera: new THREE.Camera(), bounds: new THREE.Vector4(),
  };
}

export function renderScene(renderer, scene, camera, styleId) {
  if (!passes.has(renderer)) passes.set(renderer, setup(renderer));
  const post = passes.get(renderer);
  if (!post || !looks[styleId] || renderer.getRenderTarget()) return renderer.render(scene, camera);
  const { frame, map, uniforms } = post;
  const size = renderer.getDrawingBufferSize(uniforms.size.value);
  // Bound the memory cost of four half-float samples on high-DPI displays.
  if (size.x * size.y > 4194304) size.multiplyScalar(Math.sqrt(4194304 / (size.x * size.y))).floor();
  frame.setSize(size.x, size.y);
  map.setSize(Math.ceil(size.x / 2), Math.ceil(size.y / 2));
  const m = camera.projectionMatrix.elements;
  uniforms.lens.value.set(2 / (m[0] * size.x), 2 / (m[5] * size.y), camera.near, camera.near / camera.far);
  uniforms.focus.value = Math.max(1, camera.position.y / Math.max(0.01, camera.matrixWorld.elements[9]));
  for (const [key, value] of Object.entries(looks[styleId])) uniforms[key].value = value;
  // Three renders offscreen targets in linear light. Only the screen pass
  // uses the current tone mapping, exposure and output color space.
  try {
    renderer.setRenderTarget(frame);
    renderer.render(scene, camera);
    // The island updates its sea haze in scene.onBeforeRender.
    uniforms.mist.value.set(scene.fog?.near ?? 150, scene.fog?.far ?? 200);
    renderer.setRenderTarget(map);
    renderer.render(post.gather, post.camera);
  } finally {
    renderer.setRenderTarget(null);
    // At fractional DPR r180 floors bounds on target changes, while the
    // caller's viewport and scissor setters round to the nearest pixel.
    renderer.setViewport(renderer.getViewport(post.bounds));
    renderer.setScissor(renderer.getScissor(post.bounds));
  }
  renderer.render(post.compose, post.camera);
}
