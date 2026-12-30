// AI Siege 3D spectator: one replay clock and camera shared by all visible views.
import * as THREE from "three";
import { OrbitControls } from "./three/OrbitControls.js";
import { derive, directorAt, activeSays, finances, replayScores, frameIndex, NAMES, PHASES, SAY_TICKS } from "./data.js";
import { clearPolar } from "./terrain.js";
import { World } from "./world.js";
import { makeShowcase } from "./showcase.js";
import { renderScene } from "./finish.js";
import archipelago from "./styles/archipelago.js";
import frontline from "./styles/frontline.js";
import storybook from "./styles/storybook.js";
import orbit from "./styles/orbit.js";
import toy from "./styles/toy.js";
import military from "./styles/military.js";
import cel from "./styles/cel.js";
import holo from "./styles/holo.js";
import voxel from "./styles/voxel.js";

const FEATURED = [archipelago, frontline, storybook, orbit];
const STYLES = [...FEATURED, toy, military, cel, holo, voxel];
const HERO = { replay: "outpost", t: 161 };
const OPENING_TICK = 60;
const $ = (id) => document.getElementById(id);
const stage = $("stage"), cellsEl = $("cells"), canvas = $("gl");

const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: "high-performance" });
renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.setScissorTest(true);

const camera = new THREE.PerspectiveCamera(30, 1, 0.1, 1500);
const controls = new OrbitControls(camera, cellsEl);
controls.enableDamping = true;
controls.dampingFactor = 0.12;
controls.maxPolarAngle = 1.48;
controls.minDistance = 4;
controls.maxDistance = 160;

let REPLAYS = [];
let replayId = null;
let D = null;
const worlds = new Map();
let pending = null;
let t = 0, playing = false, speed = 1, last = null, dirty = true;
let view = archipelago.id, single = view;
let clean = false;
let shot = "overview";
const cells = new Map(); // style id -> {el, bubbles, pool}

// ------------------------------------------------------------------ cells and tabs

function buildCells() {
  for (const style of STYLES) {
    const name = style.name;
    const el = document.createElement("div");
    el.className = `cell st-${style.id}`;
    el.dataset.style = style.id;
    const label = document.createElement("button");
    label.className = "label";
    label.textContent = name;
    label.title = style.blurb;
    label.addEventListener("pointerdown", (e) => e.stopPropagation());
    label.addEventListener("click", () => setView(style.id));
    const bubbles = document.createElement("div");
    bubbles.className = "bubbles";
    el.append(label, bubbles);
    cellsEl.appendChild(el);
    cells.set(style.id, { el, bubbles, name, pool: [] });
    $("style").add(new Option(name, style.id));
  }
  $("style").add(new Option("同屏对比", "grid"));
  FEATURED.forEach(({ id }, index) => {
    const cell = cells.get(id);
    const button = document.createElement("button");
    const key = document.createElement("kbd");
    key.textContent = String(index + 1);
    button.append(key, cell.name);
    button.dataset.view = id;
    button.title = cell.name + "（" + key.textContent + "）";
    button.setAttribute("aria-label", cell.name);
    button.setAttribute("aria-keyshortcuts", key.textContent);
    button.addEventListener("click", () => setView(id));
    $("featured").appendChild(button);
    cell.button = button;
  });
}

function setView(v) {
  const previous = view;
  const wasGrid = view === "grid";
  view = v === "grid" || cells.has(v) ? v : archipelago.id;
  if (view !== previous) last = null;
  if (view !== "grid") single = view;
  cellsEl.classList.toggle("single", view !== "grid");
  cellsEl.classList.toggle("cells-small", view === "grid");
  for (const [id, c] of cells) {
    c.el.classList.toggle("on", view === "grid" ? !!c.button : id === view);
    c.button?.setAttribute("aria-pressed", String(id === view));
  }
  $("more-name").textContent = view === "grid" || cells.get(view)?.button ? "" : cells.get(view).name;
  $("style").value = view;
  $("grid").setAttribute("aria-pressed", String(view === "grid"));
  $("grid").title = view === "grid" ? "返回单场景" : "四种风格同屏对比";
  if (shot === "overview" && wasGrid !== (view === "grid")) fitView();
  writeHash();
  dirty = true;
}

function visibleStyles() {
  return view === "grid" ? FEATURED : STYLES.filter((s) => s.id === view);
}

// Drop hidden or stale worlds. A retained style can share geometry, textures and materials
// with another (e.g. cached driver models), so only release resources it no longer uses.
function resources(world) {
  const result = new Set();
  if (world.scene.background?.isTexture) result.add(world.scene.background);
  world.scene.traverse((o) => {
    if (o.isInstancedMesh) result.add(o);
    if (o.geometry) result.add(o.geometry);
    if (o.shadow) result.add(o.shadow);
    if (!o.material) return;
    for (const mat of [o.material].flat()) {
      if (result.has(mat)) continue;
      result.add(mat);
      for (const v of Object.values(mat)) if (v?.isTexture) result.add(v);
    }
  });
  return result;
}

function syncWorlds() {
  const released = new Set();
  for (const [id, w] of worlds) {
    if (w.D === D && (view === "grid" ? FEATURED.includes(w.style) : view === id)) continue;
    for (const obj of resources(w)) released.add(obj);
    worlds.delete(id);
  }
  if (released.size) {
    for (const w of worlds.values()) for (const obj of resources(w)) released.delete(obj);
    for (const obj of released) obj.dispose();
    renderer.renderLists.dispose();
  }
  for (const style of visibleStyles()) {
    if (worlds.has(style.id)) continue;
    worlds.set(style.id, new World(style, D));
    // Exclude scene construction and the first shader compilation from the replay clock.
    last = null;
  }
}

// ------------------------------------------------------------------ camera

const OVERVIEW_POLAR = 0.71;
const MIN_ASPECT = 1.8;

// Keep a minimum horizontal field of view. In portrait a fixed vertical FOV would
// push the camera past the fog cutoff to fit the far corners of the battlefield.
function adaptLens(aspect) {
  const scale = Math.max(1, MIN_ASPECT / aspect);
  camera.fov = THREE.MathUtils.radToDeg(2 * Math.atan(Math.tan(Math.PI / 12) * scale));
}

function cellAspect() {
  const c = cells.get(visibleStyles()[0].id).el;
  return Math.max(0.1, c.clientWidth / Math.max(1, c.clientHeight));
}

// Distance at which the whole map fits the view from the default angle.
function fitDistance(aspect, target, polar, az) {
  if (!D) return 60;
  const m = D.map;
  const pts = [[0, 0, 0], [m.w, 0, 0], [0, 0, m.h], [m.w, 0, m.h], [0, 2, 0], [m.w, 2, 0]];
  if (D.terrain) pts.push([0, 5, -2], [m.w, 5, -2]);
  const cam = new THREE.PerspectiveCamera(camera.fov, aspect, 0.1, camera.far);
  let lo = 5, hi = camera.far - 100;
  for (let it = 0; it < 30; it++) {
    const d = (lo + hi) / 2;
    placeCamera(cam, target, d, polar, az);
    cam.updateMatrixWorld();
    cam.updateProjectionMatrix();
    const ok = pts.every(([x, y, z]) => {
      const v = new THREE.Vector3(x, y, z).project(cam);
      return Math.abs(v.x) < 0.97 && Math.abs(v.y) < 0.93 && v.z < 1;
    });
    if (ok) hi = d; else lo = d;
  }
  return hi;
}

function placeCamera(cam, target, dist, polar, az) {
  const s = new THREE.Spherical(dist, polar, az);
  cam.position.setFromSpherical(s).add(target);
  cam.lookAt(target);
}

function fitView() {
  if (!D) return;
  // Shift the aim toward the near edge to balance the perspective foreshortening.
  const target = new THREE.Vector3(D.map.w / 2, 0, D.map.h * 0.55);
  // Narrow views (the grid) look down more steeply so the wide field fills them.
  const aspect = cellAspect();
  adaptLens(aspect);
  const polar = Math.min(OVERVIEW_POLAR, Math.max(0.42, 0.42 + (aspect - 1.35) * 0.50));
  const d = fitDistance(aspect, target, polar, 0) * 1.10;
  controls.maxDistance = Math.max(160, d * 1.3);
  controls.target.copy(target);
  placeCamera(camera, target, d, polar, 0);
  controls.update();
  dirty = true;
}

function closeView() {
  const core = D.core;
  const x = core.x + core.size / 2, z = core.y + core.size / 2;
  controls.target.set(x - 3, 2, z - 0.5);
  camera.position.set(x - 13, 5.3, z + 14.7);
  if (D.terrain) {
    // Same side and distance, but high enough to look over the mountains.
    const s = new THREE.Spherical().setFromVector3(camera.position.clone().sub(controls.target));
    const polar = clearPolar(D.terrain, { x: x - 3, y: 2, z: z - 0.5, dist: s.radius, polar: s.phi, yaw: s.theta });
    placeCamera(camera, controls.target, s.radius, polar, s.theta);
  }
  controls.update();
}

function applyDirector() {
  const s = directorAt(D, t);
  const target = new THREE.Vector3(s.x, s.y, s.z);
  const dist = s.dist * 1.2;
  placeCamera(camera, target, dist, s.polar, s.yaw);
  controls.target.copy(target);
}

function setShot(mode) {
  shot = mode;
  $("director").checked = shot === "director";
  $("reset").setAttribute("aria-pressed", String(shot === "overview"));
  $("close").setAttribute("aria-pressed", String(shot === "close"));
  controls.enabled = shot !== "director";
  if (D && shot !== "free") {
    // Discard residual damping before moving to a preset.
    controls.enableDamping = false;
    controls.update();
    controls.enableDamping = true;
    if (shot === "overview") fitView();
    if (shot === "close") closeView();
  }
  writeHash();
  dirty = true;
}

function setDirector(on) {
  if (on || shot === "director") setShot(on ? "director" : "free");
}

let gesture = false;
controls.addEventListener("start", () => { gesture = true; });
controls.addEventListener("end", () => { gesture = false; });
controls.addEventListener("change", () => {
  if (gesture && shot !== "free") setShot("free");
  dirty = true;
});

// ------------------------------------------------------------------ loading

// The console opens this page as ?replay=/output/<series>/<match>.json. Without it the page shows its own gallery.
const MATCH = new URLSearchParams(location.search).get("replay");

async function readJson(path, signal) {
  const response = await fetch(path, { signal });
  if (!response.ok) throw new Error(`${path}: HTTP ${response.status}`);
  return response.json();
}

async function loadIndex() {
  REPLAYS = MATCH ? [{ id: "match", title: "本场比赛" }] : await readJson("data/index.json");
  REPLAYS.push({ id: "showcase", title: "模型展柜（合成演示）", note: "建筑、载具、弹道和爆炸特效演示。" });
  for (const r of REPLAYS) $("replay").add(new Option(r.title, r.id));
  $("replay").addEventListener("change", (e) => {
    if (shot !== "director") setShot("overview");
    loadReplay(e.target.value);
  });
}

async function loadReplay(id, tick) {
  pending?.abort();
  const request = pending = new AbortController();
  setPlaying(false);
  $("loading").hidden = false;
  $("loading").textContent = "正在载入战场…";
  const entry = REPLAYS.find((r) => r.id === id) || REPLAYS[0];
  $("replay").value = entry.id;
  try {
    const bundle = entry.id === "showcase" ? makeShowcase()
      : await readJson(MATCH ?? "data/" + entry.file, request.signal);
    if (pending !== request) return;
    D = derive(bundle);
    $("gun-key").hidden = ![...D.modules.values()].includes("autocannon") && ![...D.bStatic.values()].some(s => s.type === "autocannon");
    replayId = entry.id;
    pending = null;
    const focus = tick == null && (shot === "overview" || shot === "director") && (D.director.air || D.director.duel);
    const opening = focus ? D.director.air?.tick ?? focus.tick - Math.round(D.tickRate * 0.26) : D.meta.showcase ? 0 : OPENING_TICK;
    t = Math.max(0, Math.min(D.playEnd, Number(tick ?? opening) || 0));
    $("seek").max = String(D.playEnd);
    $("map-name").textContent = D.meta.showcase ? "展柜 · 演示" : D.map.name || entry.title;
    $("replay").title = entry.title;
    $("def-name").textContent = D.names.defense.join(" + ") || "防守方";
    $("atk-name").textContent = D.names.attack.join(" + ") || "进攻方";
    $("info-title").textContent = entry.title;
    $("info-note").textContent = entry.note || "";
    $("pair-rule").hidden = !D.percent;
    $("def-points").hidden = !D.percent;
    $("limit").textContent = timecode(D.battleTicks, false);
    drawMarks();
    $("loading").hidden = true;
    setShot(focus ? "director" : shot === "free" ? "overview" : shot);
    dirty = true;
  } catch (err) {
    if (request.signal.aborted) return;
    pending = null;
    if (replayId) $("replay").value = replayId;
    $("loading").textContent = "未能载入回放，请切换对局或刷新重试。";
    console.error(err);
  }
}

// ------------------------------------------------------------------ HUD

function timecode(tick, tenths = true) {
  const ds = Math.floor(tick * 10 / D.tickRate);
  const two = (n) => String(n).padStart(2, "0");
  return `${two(Math.floor(ds / 600))}:${two(Math.floor(ds / 10) % 60)}` + (tenths ? `.${ds % 10}` : "");
}

function feedText(e) {
  const by = e.by === "missile" ? "导弹" : NAMES[e.by] || e.by;
  const kind = NAMES[e.kind] || e.kind;
  const side = (e.side || D.seatSide(e.seat)) === "defense" ? "守方" : "攻方";
  if (e.type === "bomb_drop") return side + "战机投弹";
  if (e.type === "bomb_blast") return side + "航弹爆炸";
  if (e.type === "intercept_hit") return side + "拦截" + ({ rocket: "火箭弹", missile: "导弹", bomb: "航弹" }[e.kind] || "来弹");
  if (e.type === "building_destroyed") return `${by}摧毁了${kind}`;
  if (e.type === "unit_destroyed" && e.by === "crash") return `${side}${kind}撞山坠毁`;
  if (e.type === "unit_destroyed") return `${side}${kind}被${by}击毁`;
  if (e.type === "hammer_hit") {
    const target = D.bStatic.get(e.target) || D.uStatic.get(e.target);
    return `${side}机甲锤击${NAMES[target?.type] || "目标"}${Number.isFinite(e.damage) ? " −" + e.damage : ""}`;
  }
  if (e.type === "mine_blast") return "地雷爆炸";
  if (e.type === "breach") return "主堡被打穿";
  if (e.type === "build_started") return `开始建造${kind}`;
  if (e.type === "reinforcement") return `${side}增援${kind}`;
  return null;
}

function drawFeed() {
  const lines = [];
  for (let i = D.events.length - 1; i >= 0 && lines.length < 8; i--) {
    const e = D.events[i];
    if (e.tick > t) continue;
    const txt = feedText(e);
    if (txt) lines.push(`${timecode(e.tick)}　${txt}`);
  }
  $("feed").textContent = lines.join("\n") || "暂无战报";
}

function drawMemory(f) {
  const panel = $("memory-panel");
  panel.hidden = !$("memory").checked;
  if (panel.hidden) return;
  if (!panel.children.length) {
    const title = document.createElement("strong");
    title.textContent = "记忆板　每方 4 KB · 64 槽 × 64 字节";
    panel.append(title);
    for (const side of ["attack", "defense"]) {
      const section = document.createElement("section");
      section.className = side;
      section.append(document.createElement("b"), document.createElement("div"));
      panel.append(section);
    }
  }
  for (const section of panel.querySelectorAll("section")) {
    const side = section.className, slots = f._memory[side];
    if (section.slots === slots) continue;
    section.slots = slots;
    const rows = slots.filter(Boolean);
    section.firstChild.textContent = (side === "attack" ? "攻方" : "守方") + "　" + rows.length + " / 64";
    section.lastChild.replaceChildren(...rows.map(w => {
      const row = document.createElement("div");
      const label = document.createElement("small");
      label.textContent = "槽 " + String(w.slot).padStart(2, "0") + "　#" + w.from + " · t=" + w.tick;
      const text = document.createElement("code");
      text.textContent = w.text;
      row.append(label, text);
      return row;
    }));
    if (!rows.length) section.lastChild.textContent = "暂无记忆";
  }
}

function drawHud() {
  const f = D.frames[frameIndex(D, t)];
  drawMemory(f);
  const { attack, defense } = replayScores(D, f);
  $("score").textContent = Number.isFinite(attack) ? attack.toFixed(D.percent ? 3 : 1) : "–";
  $("def-score").textContent = Number.isFinite(defense) ? defense.toFixed(3) : "–";
  const amounts = [];
  for (const [prefix, side, label] of [["def", "defense", "守方"], ["atk", "attack", "攻方"]]) {
    const { money, spent } = finances(D, f, side);
    const balance = money == null ? "" : `资金 ${money}`, cost = spent == null ? "" : `花费 ${spent}`;
    $(prefix + "-money").textContent = cost || balance;
    $(prefix + "-balance").textContent = cost ? balance : "";
    if (cost || balance) amounts.push([label, cost, balance].filter(Boolean).join(" "));
  }
  $("funds").textContent = amounts.reverse().join("　");
  $("clock").textContent = timecode(Math.min(t, D.endTick));
  const hp = f.buildings.find((b) => b[0] === D.core.id)?.[1] || 0;
  const max = D.core.maxHp || 1;
  $("core-fill").style.width = `${(100 * hp) / max}%`;
  $("core-text").textContent = `${hp} / ${max}`;
  const result = f.phase === "end" && ({ breach: "主堡告破", time: "守住主堡" })[D.result?.reason];
  $("phase").textContent = result || PHASES[f.phase] || f.phase;
  $("limit").hidden = !!result;
  $("seek").value = String(Math.floor(t));
  $("seek").style.setProperty("--progress", `${100 * t / D.playEnd}%`);
  $("seek").setAttribute("aria-valuetext", timecode(t));
  $("tick").textContent = `t=${Math.floor(t)}`;
  if ($("report").matches(":popover-open")) drawFeed();
}

function drawMarks() {
  const c = $("marks");
  const r = c.getBoundingClientRect();
  c.width = Math.max(1, Math.round(r.width));
  c.height = 6;
  const g = c.getContext("2d");
  g.clearRect(0, 0, c.width, c.height);
  const COL = { building_destroyed: "#ff9f43", unit_destroyed: "#7cc4f0", mine_blast: "#ff5d5d", hammer_hit: "#f4ce63", breach: "#ffffff",
    bomb_blast: "#ffcc41", intercept_hit: "#71ffdc" };
  for (const e of D.events) {
    const col = COL[e.type];
    if (!col) continue;
    g.fillStyle = col;
    g.fillRect(Math.round((e.tick / Math.max(1, D.playEnd)) * (c.width - 2)), 0, e.type === "breach" ? 3 : 2, 6);
  }
}

// ------------------------------------------------------------------ speech bubbles (HTML over each view)

const _p = new THREE.Vector3();
function textWidth(s, size) {
  let w = 0;
  for (const ch of s) w += ch.charCodeAt(0) > 255 ? size : size * 0.58;
  return w;
}

function drawBubbles(styleId, world, says) {
  const c = cells.get(styleId);
  const W = c.el.clientWidth, H = c.el.clientHeight;
  const small = view === "grid";
  const out = [], sides = new Set();
  for (const m of says) {
    // When multiple units relay a sighting, keep only the latest visible report for that side.
    if (sides.has(m.side)) continue;
    const a = world.anchor(m);
    if (!a) continue;
    _p.copy(a).project(camera);
    if (Math.abs(_p.z) > 1 || Math.abs(_p.x) > 1) continue;
    const x = ((_p.x + 1) / 2) * W, y = ((1 - _p.y) / 2) * H - (W < 600 ? 23 : 9);
    const w = textWidth(m.text, small ? 12 : 14) + 26;
    if (w > W || y < (small ? 65 : 32) || y > H - 4) continue;
    const left = Math.max(0, Math.min(W - w, x - w / 2));
    if (out.some((o) => Math.abs(o.y - y) < 34 && left < o.left + o.w && left + w > o.left)) continue;
    out.push({ m, x, y, w, left });
    sides.add(m.side);
    if (small || out.length >= 2) break;
  }
  while (c.pool.length < out.length) {
    const d = document.createElement("div");
    c.bubbles.appendChild(d);
    c.pool.push(d);
  }
  c.pool.forEach((d, i) => {
    const o = out[i];
    d.hidden = !o;
    if (!o) return;
    const center = o.left + o.w / 2;
    d.className = `bub ${o.m.side || ""}`;
    d.textContent = o.m.text;
    d.style.left = `${center}px`;
    d.style.top = `${o.y}px`;
    d.style.opacity = String(Math.min(1, (SAY_TICKS - (t - o.m.tick)) / 8));
    d.style.setProperty("--tail", `clamp(10px, calc(50% + ${o.x - center}px), 100% - 10px)`);
  });
}

// ------------------------------------------------------------------ render loop

let lastSize = "";
function render() {
  const W = stage.clientWidth, H = stage.clientHeight;
  // Four simultaneous views share the same canvas. Limit high-DPI fill cost.
  const pr = Math.min(window.devicePixelRatio || 1, view === "grid" ? 1.25 : 2);
  if (renderer.getPixelRatio() !== pr) renderer.setPixelRatio(pr);
  const key = `${W}x${H}x${pr}`;
  if (key !== lastSize) {
    lastSize = key;
    renderer.setSize(W, H, false);
  }
  if (!D) return;
  syncWorlds();
  adaptLens(cellAspect());
  if (shot === "director") applyDirector();
  renderer.info.reset();
  renderer.setScissor(0, 0, W, H);
  renderer.setViewport(0, 0, W, H);
  renderer.setClearColor(0x111318, 1);
  renderer.clear();
  const sr = stage.getBoundingClientRect();
  const says = !clean && $("chat").checked ? activeSays(D, t).sort((a, b) => b.tick - a.tick) : [];
  for (const s of visibleStyles()) {
    const c = cells.get(s.id);
    const r = c.el.getBoundingClientRect();
    const x = r.left - sr.left, y = r.top - sr.top, w = r.width, h = r.height;
    if (w < 2 || h < 2) continue;
    const world = worlds.get(s.id);
    world.update(t);
    world.showBars = !clean;
    world.showPings = !clean && $("chat").checked;
    world.showRanges(!clean && $("ranges").checked);
    camera.aspect = w / h;
    camera.updateProjectionMatrix();
    camera.updateMatrixWorld();
    world.preRender(camera);
    renderer.toneMapping = s.toneMapping ?? THREE.NoToneMapping;
    renderer.toneMappingExposure = s.exposure ?? 1;
    renderer.setViewport(x, H - y - h, w, h);
    renderer.setScissor(x, H - y - h, w, h);
    if (view !== "grid" && FEATURED.includes(s)) renderScene(renderer, world.scene, camera, s.id);
    else renderer.render(world.scene, camera);
    drawBubbles(s.id, world, says);
  }
  drawHud();
}

function loop(now) {
  requestAnimationFrame(loop);
  if (playing && D) {
    if (last !== null) {
      t += ((now - last) / 1000) * D.tickRate * speed;
      if (t >= D.playEnd) { t = D.playEnd; setPlaying(false); }
    }
    last = now;
    dirty = true;
  }
  if (shot !== "director") controls.update();
  if (!dirty) return;
  dirty = false;
  render();
}

function setPlaying(p) {
  playing = !!p && !!D && !pending;
  $("play").classList.toggle("playing", playing);
  $("play").setAttribute("aria-label", playing ? "暂停" : "播放");
  last = null;
  if (!playing) writeHash();
}

function seek(tick) {
  if (!D) return t;
  t = Math.max(0, Math.min(D.playEnd, Number(tick) || 0));
  dirty = true;
  if (!playing) writeHash();
  return t;
}

// ------------------------------------------------------------------ hash

function readHash() {
  const h = new URLSearchParams(location.hash.slice(1));
  const landing = !location.hash && REPLAYS.some((r) => r.id === HERO.replay);
  return {
    replay: h.get("replay") || (landing ? HERO.replay : REPLAYS[0].id),
    t: h.has("t") ? Number(h.get("t")) : landing ? HERO.t : undefined,
    view: h.get("view") || h.get("style") || document.body.dataset.view || archipelago.id,
    shot: h.get("dir") === "1" ? "director" : landing || h.get("cam") === "close" ? "close" : "overview",
    ranges: h.get("ranges") === "1",
    chat: h.get("chat") === "1",
    memory: h.get("memory") === "1",
    clean: h.get("clean") === "1",
  };
}

function writeHash() {
  if (!D || pending) return;
  const h = new URLSearchParams({ t: Math.floor(t), replay: replayId, view });
  if (shot === "director") h.set("dir", "1");
  if (shot === "close") h.set("cam", "close");
  if ($("ranges").checked) h.set("ranges", "1");
  if ($("chat").checked) h.set("chat", "1");
  if ($("memory").checked) h.set("memory", "1");
  if (clean) h.set("clean", "1");
  const hash = "#" + h.toString();
  if (location.hash !== hash) history.replaceState(null, "", hash);
}

function applyHash() {
  const h = readHash();
  $("ranges").checked = h.ranges;
  $("chat").checked = h.chat;
  $("memory").checked = h.memory;
  setClean(h.clean);
  setView(h.view);
  setShot(h.shot);
  if (pending || h.replay !== replayId) return loadReplay(h.replay, h.t);
  setPlaying(false);
  seek(h.t ?? (D.meta.showcase ? 0 : OPENING_TICK));
}

// ------------------------------------------------------------------ controls

function setClean(on) {
  clean = !!on;
  if (clean) $("report").hidePopover();
  document.body.classList.toggle("clean", clean);
  if (D && !clean) drawMarks();
  if (shot === "overview") fitView();
  dirty = true;
  writeHash();
}

$("style").addEventListener("change", (e) => setView(e.target.value));
$("grid").addEventListener("click", () => setView(view === "grid" ? single : "grid"));
$("clean").addEventListener("click", () => setClean(true));
$("restart").addEventListener("click", () => seek(0));
$("play").addEventListener("click", () => {
  if (D && t >= D.playEnd) t = 0;
  setPlaying(!playing);
});
$("speed").addEventListener("change", (e) => { speed = Number(e.target.value) || 1; });
$("seek").addEventListener("input", (e) => seek(e.target.value));
$("seek").addEventListener("pointermove", (e) => {
  if (!D) return;
  const r = e.target.getBoundingClientRect();
  const fraction = Math.max(0, Math.min(1, (e.clientX - r.left - 6) / Math.max(1, r.width - 12)));
  const preview = $("preview");
  preview.textContent = timecode(Math.round(D.playEnd * fraction));
  preview.style.left = `${fraction * 100}%`;
  preview.hidden = false;
});
$("seek").addEventListener("pointerleave", () => { $("preview").hidden = true; });
$("director").addEventListener("change", (e) => setDirector(e.target.checked));
$("reset").addEventListener("click", () => setShot("overview"));
$("close").addEventListener("click", () => setShot("close"));
for (const id of ["ranges", "chat", "memory"]) {
  $(id).addEventListener("change", () => { dirty = true; writeHash(); });
}
$("report").addEventListener("toggle", () => { if (D) drawFeed(); });
// OrbitControls captures the pointer on the parent. Remember the original cell
// for double clicks, and let a manual gesture take over from the director.
let down;
cellsEl.addEventListener("pointerdown", (e) => {
  down = { x: e.clientX, y: e.clientY, style: e.target.closest(".cell")?.dataset.style, director: shot === "director" };
  if (!e.target.closest("button")) setDirector(false);
}, { capture: true });
cellsEl.addEventListener("wheel", () => setDirector(false), { capture: true });
cellsEl.addEventListener("click", (e) => {
  if (clean && down && Math.hypot(e.clientX - down.x, e.clientY - down.y) < 5) {
    if (down.director) setDirector(true);
    setClean(false);
  }
});
cellsEl.addEventListener("dblclick", () => {
  if (!clean && down?.style) setView(view === "grid" ? down.style : "grid");
});
window.addEventListener("keydown", (e) => {
  if (e.altKey || e.ctrlKey || e.metaKey || e.isComposing) return;
  if (e.code === "KeyH" && !e.repeat) return setClean(!clean);
  if (e.code === "Escape" && clean) return setClean(false);
  if (e.code === "KeyF" || e.code === "KeyC") {
    e.preventDefault();
    if (!e.repeat) setShot(e.code === "KeyF" ? "overview" : "close");
    return;
  }
  if (/^(Digit|Numpad)[1-4]$/.test(e.code)) {
    e.preventDefault();
    if (!e.repeat) setView(FEATURED[Number(e.code.at(-1)) - 1].id);
    return;
  }
  if (e.target.tagName === "SELECT") return;
  if (e.code === "Space") { e.preventDefault(); if (!e.repeat) $("play").click(); }
  if (e.code === "ArrowRight" && D) { e.preventDefault(); seek(t + D.tickRate); }
  if (e.code === "ArrowLeft" && D) { e.preventDefault(); seek(t - D.tickRate); }
  if (e.code === "Home") { e.preventDefault(); seek(0); }
});
window.addEventListener("resize", () => {
  if (D) {
    drawMarks();
    if (shot === "overview") fitView();
  }
  dirty = true;
});

window.__debug = {
  seek(tick) { seek(tick); render(); return t; },
  state() {
    if (!D) return null;
    const out = { t, endTick: D.endTick, playEnd: D.playEnd, replay: replayId, view, shot, director: shot === "director", playing, speed, clean, ranges: $("ranges").checked, chat: $("chat").checked, frames: D.frames.length, events: D.events.length, says: D.says.length, worlds: {} };
    for (const [id, w] of worlds) out.worlds[id] = w.counts();
    out.camera = { pos: camera.position.toArray().map((v) => +v.toFixed(2)), target: controls.target.toArray().map((v) => +v.toFixed(2)) };
    out.bubbles = activeSays(D, t).map((m) => m.text);
    out.renderInfo = { calls: renderer.info.render.calls, triangles: renderer.info.render.triangles, programs: renderer.info.programs.length };
    return out;
  },
  setView(v) { setView(v); render(); return view; },
  setDirector(on) { setDirector(on); render(); return shot === "director"; },
  setShot(mode) { if (["overview", "close", "director"].includes(mode)) setShot(mode); render(); return shot; },
  setClean(on) { setClean(on); render(); return clean; },
  // Put the camera somewhere by hand (turns the director off): positions in cells.
  setCamera(pos, target) {
    setShot("free");
    controls.target.set(...target);
    camera.position.set(...pos);
    controls.update();
    render();
  },
  async setReplay(id, tick = 0) { await loadReplay(id, tick); render(); return replayId; },
  // Render n frames while stepping the clock and return the average time per frame (GPU included: each frame
  // waits for a 1-pixel read). For a quick smoothness check; works even when the tab is in the background.
  bench(n = 60, step = 2) {
    const gl = renderer.getContext(), px = new Uint8Array(4), t0 = t, times = [];
    for (let i = 0; i < n; i++) {
      const a = performance.now();
      t = Math.min(D.playEnd, t0 + i * step);
      render();
      gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
      times.push(performance.now() - a);
    }
    t = t0;
    render();
    times.sort((x, y) => x - y);
    const avg = times.reduce((s, x) => s + x, 0) / n;
    return { avgMs: +avg.toFixed(2), p90Ms: +times[Math.floor(n * 0.9)].toFixed(2), calls: renderer.info.render.calls, triangles: renderer.info.render.triangles };
  },
  play() { setPlaying(true); },
  pause() { setPlaying(false); },
  styles: STYLES.map((s) => s.id),
  // Positions are finite and units sit on the ground or at cruise height; returns problems found.
  checkInvariants() {
    const bad = [];
    for (const [id, w] of worlds) {
      w.update(t);
      for (const u of w.st.units) {
        const h = w.uH.get(u.id);
        const p = h.root.position;
        if (![p.x, p.y, p.z].every(Number.isFinite)) bad.push(`${id} unit ${u.id} NaN`);
        if (u.type !== "jet" && Math.abs(p.y) > 1e-6) bad.push(`${id} unit ${u.id} y=${p.y}`);
        const m = u.type === "jet" ? 3.5 : 1; // jets may fly a little past the edge (air margin)
        if (p.x < -m || p.x > D.map.w + m || p.z < -m || p.z > D.map.h + m) bad.push(`${id} unit ${u.id} off map`);
      }
    }
    return { ok: bad.length === 0, bad };
  },
};

// ------------------------------------------------------------------ boot

renderer.info.autoReset = false; // count every view of a frame together
buildCells();
loadIndex()
  .then(() => {
    window.addEventListener("hashchange", applyHash);
    return applyHash();
  })
  .catch((err) => { $("loading").textContent = "未能读取对局列表，请检查回放文件。"; console.error(err); });
requestAnimationFrame(loop);
