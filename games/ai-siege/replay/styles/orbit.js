// The orbital outpost uses the same map, camera and clock as the ground battles.
import { THREE } from "../kit.js";
import { activeFx } from "../data.js";
import { addSky } from "./orbit-sky.js";
import { addGround } from "./orbit-ground.js";
import { wall, unit, building, mine, shot } from "./orbit-pieces.js";
import { effects } from "./orbit-fx.js";

function light(scene, D) {
  const { w, h } = D.map;
  const x = w / 2, z = h / 2;
  scene.background = new THREE.Color(0x475786);
  scene.fog = new THREE.Fog(scene.background, 25, 165);
  scene.onBeforeRender = (_, __, camera) => {
    // Let haze soften the ridgeline without hiding units in the map view.
    scene.fog.near = Math.max(25, Math.abs(camera.position.y) * 1.65);
    scene.fog.far = scene.fog.near + 140;
  };
  const sun = new THREE.DirectionalLight(0xffcbab, 3.15);
  sun.position.set(x - 42, 31, z - 26);
  sun.target.position.set(x, 0, z);
  sun.castShadow = true;
  sun.shadow.mapSize.set(3072, 3072);
  const r = Math.hypot(x, z) + 7;
  Object.assign(sun.shadow.camera, { left: -r, right: r, top: r, bottom: -r, near: 1, far: 145 });
  sun.shadow.camera.updateProjectionMatrix();
  sun.shadow.bias = -0.00014;
  sun.shadow.normalBias = 0.023;
  const rim = new THREE.DirectionalLight(0x66c4ff, 1.7);
  rim.position.set(x + 24, 10, z + 24);
  rim.target = sun.target;
  scene.add(sun, sun.target, rim, new THREE.HemisphereLight(0xa6c8ff, 0x705a9a, 1.02));

  const c = D.core;
  const reactor = new THREE.PointLight(0xff711e, 0, 6);
  reactor.position.set(c.x + c.size / 2, 2.69, c.y + c.size / 2);
  const blast = new THREE.PointLight(0xff8126, 0, 7);
  scene.add(reactor, blast);
  // Keep the light count constant. Reconstruct the brightest local flash on
  // every seek so scrubbing backwards never leaves a ghost behind.
  return (t, state) => {
    const active = state.buildings.some(b => b.id === c.id && b.hp > 0);
    reactor.intensity = active ? 16 + 2.5 * Math.sin(t * 0.11) : 0;
    blast.intensity = 0;
    for (const { e, k } of activeFx(D, t)) {
      const power = e.type === "breach" ? 96 : e.type === "bboom" || e.type === "uboom" ? 38
        : e.type === "mine" ? 24 : e.type === "impact" && e.kind !== "mg_bullet" ? 7 : 0;
      const intensity = power * Math.exp(-7 * k);
      if (intensity <= blast.intensity) continue;
      blast.intensity = intensity;
      blast.position.set(e.x, e.h + 0.75, e.z);
    }
  };
}

export default {
  id: "orbit",
  name: "环星要塞",
  blurb: "环星暮色 · 月面基地 · 聚变核心",
  toneMapping: THREE.ACESFilmicToneMapping,
  exposure: 1.02,
  bar: { coreY: 4.55, bgColor: 0x051123, bgOpacity: 0.9, good: 0x51e9b5, mid: 0xffc963, bad: 0xff4a4b },
  mountain: { ramp: [0x5a5f8c, 0x4a4f7d, 0x7278a6, 0xa0a8cf, 0xeaf0ff], base: -1 },
  labelColor: "#e5faff", labelStroke: "#08142b",
  wall, unit, building, mine, shot,
  ...effects,
  env(scene, D, ctx) {
    const lights = light(scene, D);
    const sky = addSky(scene, D);
    const ground = addGround(scene, D);
    return {
      update(t, state) {
        if (ctx.shieldTime) ctx.shieldTime.value = t;
        lights(t, state);
        sky?.(t);
        ground?.(t);
      },
    };
  },
};
