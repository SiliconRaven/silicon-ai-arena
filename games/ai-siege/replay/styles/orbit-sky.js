// Infinite sky. Reconstruct the direction from the lens and camera rotation
// only, so the planet stays fixed in the sky during a dolly or a replay seek.
import { THREE } from "../kit.js";

const vertexShader = `
  varying vec3 vRay;
  void main() {
    vec2 lens = vec2(projectionMatrix[0][0], projectionMatrix[1][1]);
    vec3 up = viewMatrix[1].xyz;
    // Clip the bottom edge to just below the horizon. Overhead, the entire
    // plane has zero area and the fragment shader does no work.
    float lower = (up.z - abs(up.x) / lens.x - 0.045) * lens.y / max(0.001, up.y);
    vec2 screen = vec2(position.x, mix(clamp(lower, -1.0, 1.0), 1.0, uv.y));
    vRay = (vec4(screen / lens, -1.0, 0.0) * viewMatrix).xyz;
    gl_Position = vec4(screen, 1.0, 1.0);
  }
`;

const fragmentShader = `
  uniform vec3 horizon;
  varying vec3 vRay;

  float hash(vec2 p) {
    vec3 a = fract(p.xyx * vec3(0.1031, 0.1030, 0.0973));
    a += dot(a, a.yzx + 33.33);
    return fract((a.x + a.y) * a.z);
  }
  float mist(vec2 p) {
    vec2 a = floor(p), s = fract(p);
    s = s * s * (3.0 - 2.0 * s);
    return mix(mix(hash(a), hash(a + vec2(1,0)), s.x),
               mix(hash(a + vec2(0,1)), hash(a + vec2(1)), s.x), s.y);
  }
  float stars(vec2 uv, float steps, float pitch) {
    vec2 p = uv * steps, cell = floor(p);
    cell.x = mod(cell.x, steps);
    float seed = hash(cell);
    vec2 d = fract(p) - 0.14 - 0.72 * fract(vec2(31.7, 53.9) * seed);
    float r = length(d);
    float size = max(0.031, steps * pitch * 0.14);
    float bright = smoothstep(0.78, 0.998, seed);
    return bright * (exp(-r*r / (size*size)) + 0.12 * bright * exp(-95.0 * r*r));
  }
  vec3 space(vec3 ray, float pitch) {
    float h = max(0.0, ray.y);
    vec2 uv = vec2(atan(ray.x, -ray.z), asin(clamp(ray.y, -1.0, 1.0))) / 6.2831853;
    vec2 p = ray.xz * 7.0 + vec2(2.0, 13.0) * h;
    float gas = mist(p) * 0.54 + mist(p * 2.41) * 0.27 + mist(p * 5.2) * 0.13 + mist(p * 11.6) * 0.06;
    float arc = h - 0.16 + 0.14 * ray.x + 0.15 * (gas - 0.5);
    float dust = exp(-85.0 * arc * arc) * smoothstep(0.2, 0.78, gas);
    vec3 nebula = mix(vec3(0.012,0.07,0.19), vec3(0.145,0.028,0.19), mist(p * 0.49));
    vec3 sky = vec3(0.003,0.007,0.034) + dust * nebula;
    float sparks = 0.36 * stars(uv, 822.0, pitch) + 1.46 * stars(uv + 0.015, 373.0, pitch);
    sky += mix(vec3(0.55,0.75,1.0), vec3(1.0,0.82,0.58), smoothstep(0.55,0.76,gas)) * sparks;
    float sunset = exp(-3.2 * (1.0 - dot(ray.xz, vec2(0.54,-0.842))));
    sky += vec3(0.29,0.078,0.038) * exp(-h * 52.0) * sunset;
    return sky;
  }

  // The planet is a unit sphere in local space, with the observer on -Z.
  // Latitude and the annulus share the same slightly inclined polar axis.
  const vec3 axis = vec3(-0.272, 0.942, 0.198);
  const vec3 sun = vec3(-0.837, 0.474, -0.274);
  float band(float r, float start, float end, float aa) {
    return smoothstep(start-aa, start+aa, r) * (1.0-smoothstep(end-aa, end+aa, r));
  }
  float ice(float r, float aa) {
    float bands = 0.34 * band(r,1.17,1.38,aa) + 0.86 * band(r,1.39,1.82,aa)
                + 0.69 * band(r,1.91,2.19,aa) + 0.33 * band(r,2.23,2.32,aa)
                + 0.68 * band(r,2.407,2.433,aa);
    float lines = 0.12 * sin(r*51.0) + 0.07 * sin(r*117.0) + 0.055 * sin(r*202.0);
    return bands * (1.0 + lines * (1.0-smoothstep(0.012,0.049,aa)));
  }
  vec3 atmosphere(vec3 n) {
    vec2 p = vec2(dot(n,vec3(0.961,0.278,0.0)), dot(n,axis));
    float storm = mist(p*vec2(5.1,14.4)) + 0.43 * mist(p*vec2(14.0,38.0));
    float lat = p.y + 0.028 * (storm - 0.71);
    float threads = mist(vec2(p.x*3.7, lat*73.0));
    float belt = 0.46 + 0.29*sin(lat*19.0 + 1.25*sin(lat*8.6))
               + 0.13*sin(lat*52.0) + 0.21*(threads-0.5) + 0.12*(storm-0.71);
    vec3 cloud = mix(vec3(0.32,0.19,0.32), vec3(0.99,0.47,0.24), smoothstep(0.07,0.51,belt));
    cloud = mix(cloud,vec3(1.25,1.01,0.76),smoothstep(0.48,0.86,belt));
    // A shadow from the equatorial ice on the lit face of the globe.
    float hit = -dot(n,axis) / dot(sun,axis);
    float shadow = hit > 0.0 ? ice(length(n + sun*hit),0.032) : 0.0;
    float light = dot(n,sun);
    float day = smoothstep(-0.18,0.16,light);
    float limb = pow(1.0-clamp(-n.z,0.0,1.0),3.0);
    vec3 gas = cloud * (0.055 + max(0.0,light) * 1.26) * (1.0-0.57*shadow);
    vec3 night = vec3(0.012,0.021,0.068) + cloud * vec3(0.022,0.035,0.083);
    return mix(night,gas,day) + limb * mix(vec3(0.13,0.25,0.66), vec3(1.44,0.72,0.32), day);
  }

  vec3 giant(vec3 background, vec3 ray, float pitch) {
    // Bearing 44.6 degrees east of north, with the equator low over the rim.
    vec3 east = vec3(0.712,0.0,0.702);
    vec3 front = normalize(vec3(0.702,0.0105,-0.712));
    vec3 d = vec3(dot(ray,east), dot(ray,cross(east,front)), dot(ray,front));
    if (d.z < 0.974) return background;
    const vec3 centre = vec3(0.0,0.0,15.65);
    float aa = max(0.001, pitch*centre.z*0.68);
    float radial = length(d.xy)*centre.z;
    float entry = dot(d,centre) - sqrt(max(0.0,1.0-radial*radial));
    vec3 n = normalize(d*entry-centre);
    vec3 sky = background + mix(vec3(0.065,0.12,0.42),vec3(0.86,0.43,0.22),
      smoothstep(-0.1,0.76,dot(n,sun))) * exp(-24.0*abs(radial-1.0));
    float disk = 1.0 - smoothstep(1.0-aa,1.0+aa,radial);
    if (disk > 0.0) sky = mix(sky,atmosphere(n),disk);

    // Intersect the actual ring plane. The far arc disappears behind the
    // sphere while the near arc obscures the bands on its visible hemisphere.
    float nd = dot(axis,d);
    float travel = dot(axis,centre) / max(0.001,nd);
    vec3 point = travel*d-centre;
    float r = length(point);
    if (r > 1.07 && r < 2.62) {
      float width = aa * (1.0 + abs(dot(point,d)) / (r * max(0.01,nd)));
      float depth = ice(r,width) * (travel < entry ? 1.0 : 1.0-disk);
      float closest = max(0.0,-dot(point,sun));
      float lit = smoothstep(0.92,1.06,length(point+sun*closest));
      vec3 tint = mix(vec3(1.34,0.84,0.46),vec3(0.74,0.82,1.0),smoothstep(1.42,2.34,r));
      tint = mix(vec3(0.084,0.11,0.24),tint,lit);
      sky = mix(sky,tint,clamp(depth,0.0,1.0));
    }
    return sky;
  }
  void main() {
    vec3 ray = normalize(vRay);
    float pitch = length(dFdy(ray));
    vec3 sky = giant(space(ray,pitch), ray, pitch);
    float haze = smoothstep(-0.027,0.014,ray.y);
    gl_FragColor = vec4(mix(horizon,sky,haze),1.0);
    #include <tonemapping_fragment>
    gl_FragColor.rgb = mix(horizon,gl_FragColor.rgb,smoothstep(-0.042,-0.022,ray.y));
    #include <colorspace_fragment>
  }
`;

export function addSky(scene, D) {
  const material = new THREE.ShaderMaterial({
    uniforms: { horizon: { value: scene.fog.color } },
    vertexShader, fragmentShader, depthWrite: false,
  });
  const sky = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), material);
  sky.frustumCulled = false;
  sky.renderOrder = 2;
  scene.add(sky);
}
