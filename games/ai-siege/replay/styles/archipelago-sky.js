// The sea and mountains already write depth. Draw only the uncovered sky,
// leaving the far depth value alone for the replay's focus and occlusion pass.
import { THREE } from "../kit.js";

const vertexShader = `
  varying vec3 vRay;
  void main() {
    vec2 lens = vec2(projectionMatrix[0][0], projectionMatrix[1][1]);
    vec3 up = viewMatrix[1].xyz;
    // Include a little haze below the horizon. For the overhead view both
    // edges meet at the top of the screen and no fragments are generated.
    float lower = (up.z - abs(up.x) / lens.x - 0.045) * lens.y / max(0.001, up.y);
    vec2 screen = vec2(position.x, mix(clamp(lower, -1.0, 1.0), 1.0, uv.y));
    vRay = (vec4(screen / lens, -1.0, 0.0) * viewMatrix).xyz;
    gl_Position = vec4(screen, 1.0, 1.0);
  }
`;

const fragmentShader = `
  uniform vec3 horizon;
  varying vec3 vRay;

  // Wrap the cloud lattice in azimuth so a full orbit has no seam.
  float grain(vec2 p) {
    p.x = mod(p.x, 32.0);
    vec3 q = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
  }
  float layer(vec2 p) {
    vec2 cell = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(grain(cell), grain(cell + vec2(1, 0)), f.x),
               mix(grain(cell + vec2(0, 1)), grain(cell + vec2(1)), f.x), f.y);
  }
  void main() {
    vec3 ray = normalize(vRay);
    float h = max(0.0, ray.y);
    float clear = smoothstep(0.0, 0.085, h);
    // Follow the key light's bearing, letting the lowest rays diffuse in haze.
    vec3 sun = normalize(vec3(-0.75, 0.19, -0.66));
    float separation = max(0.0, 1.0 - dot(ray, sun));
    float warm = exp(-1.65 * separation);
    vec3 dusk = mix(vec3(0.96, 0.465, 0.31), vec3(1.35, 0.72, 0.34), warm);
    vec3 sky = mix(horizon, dusk, smoothstep(0.0, 0.13, h));
    sky = mix(sky, vec3(0.26, 0.50, 0.76), smoothstep(0.058, 0.39, h));
    sky = mix(sky, vec3(0.055, 0.19, 0.46), smoothstep(0.32, 0.93, h));
    sky += clear * vec3(1.0, 0.67, 0.29) * (0.53 * exp(-6.0 * separation)
      + 0.9 * exp(-74.0 * separation) + 2.4 * exp(-2400.0 * separation));

    vec2 p = vec2(atan(ray.x, -ray.z) * 5.092958, h * 15.0) + vec2(3.2, 4.7);
    float density = 0.51 * layer(p) + 0.27 * layer(2.0 * p + 1.6)
                  + 0.15 * layer(4.0 * p) + 0.07 * layer(8.0 * p + 3.2);
    float wisps = smoothstep(0.49, 0.70, density) * clear * (1.0 - smoothstep(0.36, 0.78, h));
    vec3 cloud = mix(vec3(1.28, 0.86, 0.58), vec3(0.79, 0.68, 0.69), smoothstep(0.52, 0.72, density));
    sky = mix(sky, cloud + warm * vec3(0.36, 0.17, 0.06), 0.68 * wisps);
    gl_FragColor = vec4(sky, 1.0);
    #include <tonemapping_fragment>
    // Direct rendering applies fog after tone mapping. For an HDR target this
    // mix is still in linear light and the finish pass grades both together.
    gl_FragColor.rgb = mix(horizon, gl_FragColor.rgb, smoothstep(0.0, 0.055, h));
    #include <colorspace_fragment>
  }
`;

export function addSky(scene) {
  const material = new THREE.ShaderMaterial({
    uniforms: { horizon: { value: scene.fog.color } },
    vertexShader, fragmentShader, depthWrite: false,
  });
  const sky = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), material);
  sky.frustumCulled = false;
  sky.renderOrder = 2;
  scene.add(sky);
}
