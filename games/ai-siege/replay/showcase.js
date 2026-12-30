// A synthetic replay (not a match): every building, unit, projectile and effect kind on a small field, moving in
// loops, so each style's models can be checked side by side. It has the same shape as an aae.replay/1 bundle.
const W = 32, H = 20, CELL = 1000, END = 900, STEP = 3;
const KB = ["wall", "at_gun", "mg_tower", "aa_gun", "mine", "missile", "core", "interceptor", "autocannon"];
const KU = ["tank", "car", "jet", "gun_truck"];
const KP = ["tank_shell", "car_shell", "rocket", "at_shell", "mg_bullet", "aa_flak", "missile", "autocannon_shell"];
const TAU = Math.PI * 2;

// Unit paths in cells, as functions of the tick.
const PATHS = {
  1001: { type: "tank", seat: 1, hp: 300, at: (t) => [8.5 + 2.6 * Math.sin((TAU * t) / 600), 4.5] },
  1002: { type: "car", seat: 1, hp: 80, at: (t) => [8 + 2.4 * Math.cos((TAU * t) / 240), 10.5 + 2.4 * Math.sin((TAU * t) / 240)] },
  1003: { type: "jet", seat: 1, hp: 120, at: (t) => [11 + 7 * Math.cos((TAU * t) / 300), 10 + 6 * Math.sin((TAU * t) / 300)] },
  1004: { type: "gun_truck", seat: 1, hp: 150, at: (t) => [7 + 3.5 * Math.sin((TAU * t) / 500), 16.5] },
  1005: { type: "car", seat: 0, hp: 80, at: (t) => [24, 13.5 + 3.5 * Math.sin((TAU * t) / 400)] },
  1006: { type: "gun_truck", seat: 0, hp: 150, at: (t) => [14.5, 12 + 1.6 * Math.sin((TAU * t) / 360)] },
};
const BUILD = [
  [0, "core", 26, 8, 3, 2500, -1],
  [1, "at_gun", 19, 2, 2, 250, 0],
  [2, "mg_tower", 19, 6, 1, 160, 0],
  [3, "aa_gun", 19, 9, 2, 200, 0],
  [4, "missile", 19, 13, 2, 220, 0],
  [5, "at_gun", 23, 3, 2, 250, 0], // built during the loop
  [6, "autocannon", 14, 5, 2, 280, 0],
];
for (let y = 3, id = 10; y <= 16; y++) if (y !== 8 && y !== 12) BUILD.push([id++, "wall", 16, y, 1, 300, 0]);
const MINES = [[12, 5, 0], [12, 9, 0], [12, 13, 0]];

const center = (b) => [b[2] + b[4] / 2, b[3] + b[4] / 2];
const deg = (dx, dy) => Math.round(((Math.atan2(dy, dx) * 180) / Math.PI + 360) % 360);

export function makeShowcase() {
  const pos = (id, t) => PATHS[id].at(t);
  const vel = (id, t) => { const a = pos(id, t - 0.5), b = pos(id, t + 0.5); return [(b[0] - a[0]) * CELL, (b[1] - a[1]) * CELL]; };
  const bc = Object.fromEntries(BUILD.map((b) => [b[0], center(b)]));
  // shots: {id, kind, side, t0, x, y, dx, dy, speed (cells/tick), life}
  const shots = [];
  let sid = 1;
  const fire = (kind, side, t0, from, to, speed, layer) => {
    const dx = to[0] - from[0], dy = to[1] - from[1], d = Math.hypot(dx, dy);
    shots.push({ id: sid++, kind, side, t0, x: from[0], y: from[1], dx: dx / d, dy: dy / d, speed, layer, life: Math.ceil(d / speed) });
  };
  const inRange = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]) <= 8;
  const towerTarget = t => inRange(bc[6], pos(1003, t + 3)) ? 1003 : 1001;
  for (let t = 0; t < END - 30; t++) {
    if (t % 6 === 0) {
      const target = towerTarget(t), to = pos(target, t + 3);
      if (inRange(bc[6], to)) fire("autocannon_shell", 0, t, bc[6], to, 1.5, target === 1003 ? 1 : 0);
      if (inRange(pos(1006, t), pos(1002, t + 3))) fire("autocannon_shell", 0, t, pos(1006, t), pos(1002, t + 3), 1.5, 0);
    }
    if (t % 60 === 20) fire("at_shell", 0, t, bc[1], pos(1001, t), 1.2);
    if (t % 45 === 8) fire("tank_shell", 1, t, pos(1001, t), bc[1], 0.8);
    if (t % 120 < 40 && t % 6 === 0) fire("mg_bullet", 0, t, bc[2], pos(1002, t), 1.5);
    if (t % 120 >= 60 && t % 120 < 100 && t % 9 === 0) fire("car_shell", 1, t, pos(1002, t), bc[2], 1.0);
    if (t % 12 === 0 && pos(1003, t)[0] > 9) fire("aa_flak", 0, t, bc[3], pos(1003, t + 6), 1.6);
    if (t % 30 === 15 && Math.cos((TAU * t) / 300) < -0.3) fire("rocket", 1, t, pos(1003, t), [16.5, pos(1003, t)[1]], 0.6);
    if (t % 150 === 70) fire("missile", 0, t, bc[4], pos(1003, t + 15), 0.9);
    if (t % 50 === 25) fire("car_shell", 1, t, pos(1004, t), bc[4], 1.0);
    if (t % 80 === 40) fire("tank_shell", 0, t, pos(1005, t), [16.5, 14.5], 0.8);
  }
  const events = [{ type: "score", tick: 0, values: [0, 0] }];
  for (const id of Object.keys(PATHS)) events.push({ type: "reinforcement", tick: 0, seat: PATHS[id].seat, id: Number(id), kind: PATHS[id].type, program: "demo" });
  events.push({ type: "unit_destroyed", tick: 110, id: 9001, kind: "tank", seat: 1, side: "attack", by: "at_shell", bySeat: 0, x: 4000, y: 13500 });
  events.push({ type: "build_started", tick: 200, seat: 0, kind: "at_gun", x: 23, y: 3, id: 5 });
  events.push({ type: "building_destroyed", tick: 260, id: 9002, kind: "wall", seat: 0, by: "rocket", bySeat: 1, x: 14500, y: 18500, size: 1 });
  events.push({ type: "unit_destroyed", tick: 380, id: 9003, kind: "car", seat: 1, side: "attack", by: "mg_bullet", bySeat: 0, x: 5000, y: 7500 });
  events.push({ type: "mine_blast", tick: 450, x: 12500, y: 9500 });
  events.push({ type: "building_destroyed", tick: 560, id: 9004, kind: "at_gun", seat: 0, by: "tank_shell", bySeat: 1, x: 14000, y: 1500, size: 2 });
  events.push({ type: "unit_destroyed", tick: 650, id: 9005, kind: "jet", seat: 1, side: "attack", by: "aa_flak", bySeat: 0, x: 15000, y: 4000 });
  events.push({ type: "building_destroyed", tick: 860, id: 0, kind: "core", seat: -1, by: "tank_shell", bySeat: 1, x: 27500, y: 9500, size: 3 });
  events.push({ type: "breach", tick: 860 });
  events.sort((a, b) => a.tick - b.tick);
  const says = {
    60: [[1001, "e 20000 3000"], [1002, "e 20000 3000"]],
    240: [[2, "e 8000 10000"]],
    420: [[1003, "冲啊，炸墙！"]],
    600: [[1004, "掩护我"], [3, "e 11000 4000"]],
    780: [[1005, "主堡告急"]],
  };
  const frames = [];
  const kinds = { buildings: KB, units: KU, projectiles: KP };
  const bStatic = BUILD.map((b) => [b[0], KB.indexOf(b[1]), b[2], b[3], b[4], b[5], 0, b[6]]);
  const ranges = { at_gun: 8000, mg_tower: 6000, aa_gun: 9000, missile: 12000, autocannon: 8000, tank: 6500, car: 5000, jet: 7000, gun_truck: 6000 };
  for (let t = 0; t <= END; t += STEP) {
    const f = { tick: t, phase: t >= END ? "end" : "battle" };
    if (t === 0) {
      Object.assign(f, {
        map: { id: "showcase", name: "展柜", w: W, h: H, attack_w: 4, build_zone: [14, 1, 31, 19], core: [26, 8], rocks: [[9, 0, 12, 2], [9, 18, 12, 20], [29, 0, 32, 3]] },
        roles: ["defense", "attack"], cell: CELL, tickRate: 30, battleTicks: END, kinds, ranges,
        buildTicks: { wall: 30, at_gun: 150, mg_tower: 90, aa_gun: 120, mine: 60, missile: 150, autocannon: 120 },
        buildingsStatic: bStatic,
        buildingPrograms: BUILD.filter((b) => b[1] !== "wall" && b[1] !== "core").map((b) => [b[0], "demo"]),
        minesStatic: MINES,
        unitsStatic: Object.entries(PATHS).map(([id, p]) => { const [x, y] = p.at(0); return [Number(id), KU.indexOf(p.type), 0, x * CELL, y * CELL, p.hp, p.seat]; }),
        unitPrograms: Object.keys(PATHS).map((id) => [Number(id), "demo"]),
        unitModules: [[1004, "aa_gun"], [1006, "autocannon"]],
      });
    }
    const coreHp = t < 700 ? 2500 - Math.round((t / 700) * 900) : Math.max(0, Math.round(1600 - ((t - 700) / 160) * 1600));
    f.score = [0, Math.round(t / 9) / 10];
    f.money = [300 + Math.floor(t / 30) * 10, 200 + Math.floor(t / 30) * 10];
    f.buildings = [];
    for (const b of BUILD) {
      const id = b[0];
      if (id === 0 && t >= 860) continue;
      if (id === 5 && t < 200) continue;
      let aim = 180, hp = b[5], left = 0, rep = 0;
      const c = center(b);
      const aimAt = (p) => deg(p[0] - c[0], p[1] - c[1]);
      if (id === 1) { aim = aimAt(pos(1001, t)); hp = t > 300 && t < 500 ? 150 : 250; rep = t >= 500 && t < 620 ? 1 : 0; if (rep) hp = 150 + Math.round(((t - 500) / 120) * 100); }
      if (id === 2) aim = aimAt(pos(1002, t));
      if (id === 3) aim = aimAt(pos(1003, t + 6));
      if (id === 4) aim = aimAt(pos(1003, t + 15));
      if (id === 6) aim = aimAt(pos(towerTarget(t), t + 3));
      if (id === 5) { left = Math.max(0, 150 - (t - 200)); aim = aimAt(pos(1001, t)); hp = left > 0 ? 25 + Math.round(((150 - left) / 150) * 225) : 250; }
      if (id === 0) hp = coreHp;
      if (b[1] === "wall" && b[3] === 10) hp = 140;
      f.buildings.push([id, hp, aim, left, rep]);
    }
    f.mines = t < 450 ? [0, 1, 2] : [0, 2];
    f.units = [];
    for (const [ids, p] of Object.entries(PATHS)) {
      const id = Number(ids);
      const [x, y] = p.at(t);
      const [vx, vy] = vel(id, t);
      let aim = -1, hp = p.hp;
      if (id === 1001) { aim = deg(bc[1][0] - x, bc[1][1] - y); hp = 300 - Math.round((t / END) * 160); }
      if (id === 1002) aim = deg(bc[2][0] - x, bc[2][1] - y);
      if (id === 1004) aim = deg(bc[4][0] - x, bc[4][1] - y);
      if (id === 1005) aim = deg(16.5 - x, 14.5 - y);
      if (id === 1006) { const [tx, ty] = pos(1002, t + 3); aim = deg(tx - x, ty - y); }
      f.units.push([id, KU.indexOf(p.type), Math.round(x * CELL), Math.round(y * CELL), Math.round(vx), Math.round(vy), hp, aim, p.seat]);
    }
    f.projectiles = [];
    for (const s of shots) {
      if (t < s.t0 || t >= s.t0 + s.life) continue;
      const d = (t - s.t0) * s.speed;
      f.projectiles.push([s.id, KP.indexOf(s.kind), Math.round((s.x + s.dx * d) * CELL), Math.round((s.y + s.dy * d) * CELL), Math.round(s.dx * s.speed * CELL), Math.round(s.dy * s.speed * CELL), s.side]);
      if (s.layer !== undefined) f.projectiles.at(-1).push(s.layer);
    }
    if (says[t]) f.say = says[t];
    frames.push(f);
  }
  const labels = [
    ["主堡", 27.5, 12.2], ["反坦克炮", 20, 1.2], ["机枪塔", 21.4, 6.5], ["防空炮", 22.2, 10], ["导弹发射架", 20, 15.8],
    ["机关炮", 15, 2.8], ["机关炮台车", 14, 15.2],
    ["墙", 16.5, 17.8], ["地雷", 12.5, 3.9], ["坦克", 8.5, 2.9], ["装甲车", 8, 7.3], ["战斗机", 3, 3], ["防空炮台车", 7, 18.6],
  ];
  return {
    schema: "aae.replay/1",
    META: { seats: [{ seat: 0, label: "展柜 · 守" }, { seat: 1, label: "展柜 · 攻" }], showcase: true },
    FRAM: frames,
    EVNT: events,
    RSLT: { tick: END, reason: "showcase" },
    labels,
  };
}
