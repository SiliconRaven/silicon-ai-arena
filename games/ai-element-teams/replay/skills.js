// Skill gallery: every attack, element reaction and combo as a short scripted replay against training dummies
// (showcase/index.json), a table of all numbers read from rules.json, the maps, and what the four practice bots do.
// The replay runs in viewer.html in an iframe, driven through its window.__debug hooks.

const SPARRING = {
  note: '元素大师是给参赛程序对标用的最高档：按固定工作量搜索，同一局面给出同一个动作（只有机器把进程卡住时才由时钟兜底截断）。纵火犯、雷雨和元素大师会用队内信号配合，回放里点“队聊”可以按队查看原码和译文；新手不看队友信号。',
  tiers: [
    {
      id: 'starter', name: '新手', level: 1, color: '#9aa6bd',
      team: '各自追击最近的敌人，不根据队友信号改变战术。',
      summary: '贪心，不往前看：走向最近的敌人，手上有什么能用就扔什么。',
      does: [
        '敌人在一条线上就喷火；能把人推进水或火里就用水枪',
        '蓄短雷枪；敌人站在水里就冰冻；敌人贴近又在一条线上就立冰盾',
        '敌人靠近就风压；在敌人身上放龙卷风',
        '火用完了去补，站在火里会走出来；不躲落雷，不管湿身和燃烧',
      ],
    },
    {
      id: 'pyro', name: '纵火犯', level: 2, color: '#ff7a2a',
      team: '选定集火目标，分工封路、放火，用风把敌人推向火场。',
      summary: '只玩火（加上风）：烧人、烧草、切退路，把人点着。',
      does: [
        '火球砸在敌人身上和周围（会提前量），也点敌人身边的草；火球直接砸中、喷火、火龙卷都会让敌人着火（持续掉血，跑过的草一路烧起来）',
        '凑到两三格外站成一条线喷火，或者喷敌人旁边的草断他退路；喷火融化敌人躲着的冰墙',
        '会预判火怎么蔓延绕着走，站在烧不起来的干地上打，躲落雷预警，雷和冰在附近时不进水；自己着火时附近有水就走进去',
        '拿风顶掉从不用的雷：在火上召唤龙卷风变火龙卷、操控它穿过敌人',
        '风压把敌人吹进火、熔岩、坑或撞墙，把身边的火吹向敌人，吹散快打到自己的火球和雷枪，把敌人的龙卷风顶开或吹散',
        '敌人站在坑边就用风压或龙卷风把他弄进去；火龙卷快到期又离敌人很近时继续操控给它续命；有人能推自己时不站坑边',
        '点着敌人身边的塔，再绕到塔倒向敌人的那一侧（着火的塔朝点火的人反方向倒）；一发火球就能打倒的塔直接推向敌人',
        '从不用水、雷、冰攻击',
      ],
    },
    {
      id: 'storm', name: '雷雨', level: 3, color: '#7df9ff',
      team: '根据状态与能量分配铺水、雷击和控制，看到队友准备出招时接上连击。',
      summary: '水 + 雷 + 风：先把人弄湿，再导电。',
      does: [
        '在敌人头上降雨（形成能导电的水洼），接雷链或落雷',
        '水枪、水球把敌人弄湿，再用雷链或雷枪打：湿身的人在干地上也会被麻痹；带着冰时把湿身的敌人直接冻住（不管脚下能不能结冰）',
        '雷链只要模拟一 tick 能打到人就放（会顺着水打进去）',
        '从湖边召唤水龙卷，短距离操控穿过敌人留下导电水线；龙卷风在敌人旁边打转时往中心劈雷，变雷暴龙卷',
        '水枪把人推进它的雷马上要劈的水里、火里或熔岩，或者顶在墙上连着打；蓄着雷枪时敌人站成一线就改放雷水柱；把飞过敌人头顶的水球冻成冰球',
        '自己着火时往脚下扔水球灭火；敌人的火龙卷靠近时往上面扔水球，火灭了它就变成水龙卷',
        '能把敌人推进坑就先推（水枪、连着两发水枪、风压、龙卷风），趁他爬出来眩晕时接冰冻或雷链；差几步时会走到能推的位置（最多 5 步）',
        '风压吹散飞来的球和雷枪，把敌人吹进水、熔岩、火或撞墙，把敌人的龙卷风顶开或吹散；自己从不站在要导电的水里，躲落雷预警，湿了又离火盆近就去烤干',
      ],
    },
    {
      id: 'sage', name: '元素大师', level: 4, color: '#ffd84a',
      team: '结合队友意图和预计走位推演，分配补给、控场和集火任务，尽量减少误伤。',
      summary: '搜索：把每个候选动作用裁判的规则往前推演 2 秒，再打分；按固定工作量搜索，结果可复现。',
      does: [
        '候选包括所有招式和组合：火球、水球（接落雷）、落雷、四个方向喷火、水枪（接推进水里的雷）、水枪或水球弄湿再接雷链（干地上也麻痹）、水球弄湿再冰冻（干地上也冻住）、雷枪蓄力和出手、冰冻（接火球或冷却期间蓄好的雷枪）、冰球、三档风压、推进坑（水枪、两连水枪、风压、龙卷风，按对方留在原地的可能性打折）、龙卷风（追人时会操控）、雷链、降雨接雷、推塔砸人、雷来之前冻住脚下的水、挡喷火/水枪/雷枪/龙卷风的冰盾、给自己灭火、浇灭敌人的火龙卷、取哪种元素、移动',
        '打分算自己的伤害、敌人躲得好或照常时受的伤（按每个敌人以前躲的频率加权）、位置、能量和危险（敌人站着或走一步就能用水枪、风压、龙卷风把自己推进熔岩火海或撞墙，身边要落的雷遇上降雨会变导电，雷链、塔的倒向、正在蓄的雷枪、被冻在火和雷要来的地方）',
        '状态：推演里着火算一半的烧伤，湿身挨雷链雷枪算麻痹、挨冰冻算冻住；自己着火时规划走进水里或往自己身上浇水，着火时不踩草；不会把正在烧的敌人浇灭；敌人手上有雷链、雷枪或冰时不让自己弄湿',
        '风：敌人离坑 2 格内时留着风等机会；风压能削掉或推开敌人的龙卷风就算进得分，对方有风能吹散时自己的龙卷风打折；附近有雷或冰时用 1 点风压把自己吹干',
        '用地形：敌人有雷时站干地；敌人能把自己推进坑的格子要扣分；有人能推自己时离熔岩圈留两层；不用冰墙把自己困死；靠着熔岩被水枪瞄着时把自己冻住推不动（对方能接落雷时不冻）；最后一格冻住脚下和周围的湖',
        '从不拿自己或队友的命赌；组队时和队友共享集火目标，伤到队友的代价远高于伤到敌人',
      ],
    },
  ],
};

// ---------------------------------------------------------------------------------------------------------------

const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const query = new URLSearchParams(location.search);
const indexUrl = new URL(query.get('index') || 'showcase/index.json', location.href);
const GROUP_ORDER = ['基础招式', '元素反应', '组合技', '地形与塔', '防守', '状态'];
const EL_ICON = { fire: '火', water: '水', bolt: '雷', ice: '冰', wind: '风', tower: '塔', combo: '合' };

let items = [];
let current = -1;
let speed = 1;
let loop = true;
let paused = false;
let started = false; // the current demo has been started in its iframe
let startAt = query.get('t') !== null && query.get('t') !== '' ? Number(query.get('t')) : null; // ?t=: open paused at that second

// Element of an item for its icon: an explicit `el`, else guessed from the title.
function elementOf(it) {
  if (it.el && EL_ICON[it.el]) return it.el;
  const t = `${it.title || ''}${it.id || ''}`;
  if (it.group === '组合技') return 'combo';
  if (/塔|废墟/.test(t)) return 'tower';
  if (/风|龙卷/.test(t)) return 'wind';
  if (/冰|冻/.test(t)) return 'ice';
  if (/雷|电|链/.test(t)) return 'bolt';
  if (/水|雨/.test(t)) return 'water';
  if (/火|焰/.test(t)) return 'fire';
  return 'combo';
}

// ---------------------------------------------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------------------------------------------

function showTab(name) {
  for (const b of document.querySelectorAll('.tabs button')) b.classList.toggle('on', b.dataset.tab === name);
  for (const s of document.querySelectorAll('.tab')) s.classList.toggle('on', s.id === `tab-${name}`);
  const url = new URL(location.href);
  url.searchParams.set('tab', name);
  history.replaceState(null, '', url);
}
for (const b of document.querySelectorAll('.tabs button')) b.addEventListener('click', () => showTab(b.dataset.tab));

// ---------------------------------------------------------------------------------------------------------------
// Demo tab
// ---------------------------------------------------------------------------------------------------------------

function buildList() {
  const list = $('list');
  list.innerHTML = '';
  const groups = [...new Set([...GROUP_ORDER, ...items.map((it) => it.group || '其他')])];
  for (const g of groups) {
    const members = items.map((it, i) => [it, i]).filter(([it]) => (it.group || '其他') === g);
    if (!members.length) continue;
    const h = document.createElement('div');
    h.className = 'group';
    h.textContent = `${g} · ${members.length}`;
    list.appendChild(h);
    for (const [it, i] of members) {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'item';
      b.dataset.i = String(i);
      const el = elementOf(it);
      b.innerHTML = `<span class="ic ${el}">${EL_ICON[el]}</span><span class="nm">${esc(it.title)}</span><span class="len">${it.seconds ? `${(+it.seconds).toFixed(1)}s` : ''}</span>`;
      b.addEventListener('click', () => select(i));
      list.appendChild(b);
    }
  }
}

function select(i) {
  if (i < 0 || i >= items.length) return;
  current = i;
  const it = items[i];
  for (const b of document.querySelectorAll('.item')) b.classList.toggle('on', Number(b.dataset.i) === i);
  const on = document.querySelector('.item.on');
  if (on) on.scrollIntoView({ block: 'nearest' });
  const url = new URL(location.href);
  url.searchParams.set('item', it.id);
  history.replaceState(null, '', url);
  renderCard(it);
  started = false;
  paused = false;
  $('pause').textContent = '暂停';
  const p = new URLSearchParams({ replay: new URL(it.replay, indexUrl).href, paused: '1', ui: '0' });
  $('frame').src = `viewer.html?${p}`;
  $('stage-note').hidden = true;
}

function dbg() {
  try { return $('frame').contentWindow.__debug || null; } catch { return null; }
}

function renderCard(it) {
  const card = $('card');
  const el = elementOf(it);
  const nums = (it.numbers || []).map(([k, v]) => `<tr><th>${esc(k)}</th><td>${esc(v)}</td></tr>`).join('');
  const res = (it.results || []).map((r) => `<tr><td class="lb">${esc(r.label)}</td><td class="dmg">${r.damage ? `-${esc(r.damage)}` : '0'}</td><td>${esc(r.cause || '')}</td><td class="note">${esc(r.note || '')}</td></tr>`).join('');
  const evs = (it.events || []).map((e, j) => `<li><button type="button" class="ev" data-j="${j}" data-t="${Number(e.t) || 0}"><b>${(Number(e.t) || 0).toFixed(1)}s</b><span>${esc(e.text)}</span></button></li>`).join('');
  card.innerHTML = `
    <div class="card-head"><span class="ic big ${el}">${EL_ICON[el]}</span><div><div class="grp">${esc(it.group || '')}</div><h2>${esc(it.title)}</h2></div></div>
    <p class="text">${esc(it.text || '')}</p>
    ${nums ? `<h3>数值</h3><table class="nums"><tbody>${nums}</tbody></table>` : ''}
    ${res ? `<h3>这次演示</h3><table class="res"><thead><tr><th>目标</th><th>伤害</th><th>原因</th><th>说明</th></tr></thead><tbody>${res}</tbody></table>` : ''}
    ${evs ? `<h3>关键时刻 <small>点时间跳过去</small></h3><ol class="evs">${evs}</ol>` : ''}`;
  for (const b of card.querySelectorAll('.ev')) b.addEventListener('click', () => jump(Number(b.dataset.t)));
  // event ticks on the track under the stage
  const marks = $('track-marks');
  marks.innerHTML = '';
  const dur = Number(it.seconds) || 0;
  if (dur > 0) {
    for (const e of it.events || []) {
      const m = document.createElement('i');
      m.style.left = `${Math.min(100, (Number(e.t) / dur) * 100)}%`;
      m.title = `${(Number(e.t) || 0).toFixed(1)}s ${e.text}`;
      marks.appendChild(m);
    }
  }
}

function jump(t) {
  const d = dbg();
  if (!d || !d.ready) return;
  d.seek(Math.max(0, t - 0.4));
  if (!paused) d.play();
}

function restart() {
  const d = dbg();
  if (!d || !d.ready) return;
  d.setSpeed(speed);
  d.seek(0);
  paused = false;
  $('pause').textContent = '暂停';
  d.play();
}

// Poll the iframe: start the demo once it is ready, loop it at its end, keep the clock and track up to date.
function tick() {
  const it = items[current];
  const d = dbg();
  if (it && d) {
    let st = null;
    try { st = d.state(); } catch { st = null; }
    if (st && st.ready) {
      if (!started) {
        started = true;
        // a big map: look at where the demo happens (small showcase maps are framed whole)
        if (Array.isArray(it.focus) && Math.max(st.w || 0, st.h || 0) > 13) d.focus(undefined, 13, it.focus[0], it.focus[1]);
        d.setSpeed(speed);
        if (startAt !== null) { d.seek(startAt); startAt = null; paused = true; $('pause').textContent = '继续'; } // ?t= opens a still
        else { d.seek(0); d.play(); }
      }
      const end = Number(it.seconds) || st.end || st.duration;
      if (!paused && (st.t >= end + 0.8 || (!st.playing && st.t >= end - 0.05))) {
        if (loop) { d.seek(0); d.play(); } else if (st.playing) d.pause();
      }
      $('clock').textContent = `${Math.min(st.t, end).toFixed(1)} / ${end.toFixed(1)} 秒`;
      $('track-fill').style.width = `${Math.min(100, (st.t / end) * 100).toFixed(2)}%`;
    } else if (st === null && $('frame').contentDocument) {
      const msg = $('frame').contentDocument.getElementById('message');
      if (msg && msg.textContent && /无法|不是|失败/.test(msg.textContent)) { $('stage-note').hidden = false; $('stage-note').textContent = msg.textContent; }
    }
  }
  setTimeout(tick, 120);
}

$('replay').addEventListener('click', restart);
$('pause').addEventListener('click', () => {
  const d = dbg();
  if (!d || !d.ready) return;
  paused = !paused;
  if (paused) d.pause(); else d.play();
  $('pause').textContent = paused ? '继续' : '暂停';
});
for (const b of document.querySelectorAll('#speeds button')) {
  b.addEventListener('click', () => {
    speed = Number(b.dataset.speed);
    for (const x of document.querySelectorAll('#speeds button')) x.classList.toggle('on', x === b);
    const d = dbg();
    if (d && d.ready) d.setSpeed(speed);
  });
}
$('loop').addEventListener('change', () => { loop = $('loop').checked; });
$('track').addEventListener('click', (ev) => {
  const it = items[current], d = dbg();
  if (!it || !d || !d.ready) return;
  const r = $('track').getBoundingClientRect();
  const end = Number(it.seconds) || d.state().end;
  d.seek(Math.max(0, ((ev.clientX - r.left) / r.width) * end));
  if (!paused) d.play();
});
window.addEventListener('keydown', (ev) => {
  if (!$('tab-demo').classList.contains('on') || ev.altKey || ev.ctrlKey || ev.metaKey) return;
  if (ev.key === 'ArrowDown' || ev.key === 'j') { ev.preventDefault(); select(Math.min(items.length - 1, current + 1)); }
  else if (ev.key === 'ArrowUp' || ev.key === 'k') { ev.preventDefault(); select(Math.max(0, current - 1)); }
  else if (ev.key === 'r' || ev.key === 'R') restart();
  else if (ev.code === 'Space') { ev.preventDefault(); $('pause').click(); }
});

// ---------------------------------------------------------------------------------------------------------------
// Numbers tab: everything straight from rules.json
// ---------------------------------------------------------------------------------------------------------------

function buildTable(rules) {
  const get = (path, d = undefined) => path.split('.').reduce((o, k) => (o && o[k] !== undefined ? o[k] : undefined), rules) ?? d;
  const TR = get('match.tick_rate', 10);
  const tk = (n) => (n === undefined ? '—' : `${n} tick<small>（${(n / TR).toFixed(1).replace(/\.0$/, '')} 秒）</small>`);
  const v = (n, unit = '') => (n === undefined ? '—' : `${n}${unit}`);
  const cd = get('cast.cooldown_ticks');
  const supply = get('ring.gap_supply');
  const sp = get('bolt.spear', {}), ch = get('bolt.chain', {}), gu = get('wind.gust', {}), to = get('wind.tornado', {});
  const chainSeq = [];
  for (let d = ch.damage, i = 0; i <= (ch.hops ?? 0) && d > 0; i++, d = Math.floor((d * (ch.decay_percent ?? 100)) / 100)) chainSeq.push(d);
  const gustR = (p) => (gu.radius_base ?? 1) + Math.floor(p / (gu.radius_step || 3));
  const area = (r) => (r === undefined ? '—' : `${2 * r + 1} × ${2 * r + 1}`);
  const rows = [
    ['通用', [
      ['生命', '', '', '', v(get('player.hp')), '', '倒下就出局'],
      ['元素槽', '', '', '', '', '', `${v(get('player.slots'))} 个槽，每条 ${v(get('player.energy_cap'))} 点；开局从 ${(get('player.start_slots', [])).map(([e, n]) => `${{ fire: '火', water: '水', bolt: '雷', ice: '冰', wind: '风' }[e] || e} ${n}`).join('、')} 里按种子抽 ${v(get('player.start_draw'))} 种，同一局所有人一样`],
      ['取元素', '', '', `源在 ${v(get('draw.reach'))} 格内`, '', '', `每 tick 回 ${v(get('draw.per_tick'))} 点，取满或源没了就停`],
      ['移动', '', '', '', '', '', `地面每格 ${tk(get('player.move_ticks'))}，水里 ${tk(get('player.water_move_ticks'))}`],
      ['施法冷却', '', '', '', '', tk(cd), `火球、水球、落雷、雷枪、雷链、冰冻、冰盾、龙卷风、降雨共用；风压独立 ${tk(gu.cooldown_ticks ?? cd)}；每 ${tk(get('match.decision_ticks'))} 决策一次`],
    ]],
    ['火', [
      ['火球', 'fire', v(get('fire.cost'), ' 点'), v(get('fire.range'), ' 格'), `${v(get('fire.hit_damage'))}（落点）`, tk(cd), `每 tick 飞 ${v(get('fire.speed'))} 格，${get('fire.radius') ? `点燃落点周围 ${area(get('fire.radius'))}，仅中心有直接伤害` : '落点和上下左右点着'}`],
      ['喷火', 'fire', `每 tick ${v(get('fire.flame.cost_per_tick'))} 点`, `${v(get('fire.flame.range'))} 格直线`, `每 tick ${v(get('fire.flame.damage_per_tick'))}`, tk(get('fire.flame.cooldown_ticks')), '线上的格子也被点着；可附带 move 边走边喷'],
      ['站在火里', 'fire', '', '', `每 tick ${v(get('fire.damage_per_tick'))}`, '', `草烧 ${tk(get('fire.grass_burn_ticks'))}、木墙 ${tk(get('fire.wood_burn_ticks'))}、地面 ${tk(get('fire.floor_burn_ticks'))}；着火 ${tk(get('fire.spread_after_ticks'))} 后蔓延`],
    ]],
    ['水', [
      ['水球', 'water', v(get('water.cost'), ' 点'), v(get('water.range'), ' 格'), get('water.hit_damage') !== undefined ? `落点 ${v(get('water.hit_damage'))} / 溅射 ${v(get('water.splash_damage'))}` : '—', tk(cd), `落点 ${area(get('water.radius'))} 灭火、留水洼 ${tk(get('water.puddle_ticks'))}${get('water.push') ? `；周围 ${v(get('water.push_radius'))} 格推开 ${v(get('water.push'))} 格（撞墙每格 ${v(get('water.impact_per_cell'))}），落点伤塔` : ''}`],
      ['高压水枪', 'water', v(get('water.jet.cost'), ' 点'), `${v(get('water.jet.range'))} 格直线`, v(get('water.jet.damage')), tk(get('water.jet.cooldown_ticks')), `推开 ${v(get('water.jet.push'))} 格，撞墙每格 ${v(get('water.jet.impact_per_cell'))}；经过的地上留水洼 ${tk(get('water.jet.wet_ticks'))}`],
      ['降雨', 'water', v(get('water.rain.cost'), ' 点'), v(get('water.rain.range'), ' 格'), '—', tk(cd), `${area(get('water.rain.radius'))} ${get('water.rain.delay_ticks') ? `聚云 ${tk(get('water.rain.delay_ticks'))} 后` : ''}下雨 ${tk(get('water.rain.ticks'))}，灭火、保持水洼（能导电）`],
    ]],
    ['雷', [
      ...(get('bolt.paralysis_safe_ticks') ? [['麻痹保护', 'bolt', '', '所有雷系', '麻痹期间不可续时', '', `麻痹结束后 ${tk(get('bolt.paralysis_safe_ticks'))} 内免麻痹，照常受伤和被推`]] : []),
      ['落雷', 'bolt', v(get('bolt.cost'), ' 点'), v(get('bolt.range'), ' 格'), `${v(get('bolt.strike_damage'))}${get('bolt.strike_stun_ticks') ? `，麻痹 ${tk(get('bolt.strike_stun_ticks'))}` : ''}`, tk(cd), `预警 ${tk(get('bolt.delay_ticks'))} 后劈下，不看视线`],
      ['导电', 'bolt', '', '整片相连的水', `${v(get('bolt.zap_damage'))}（按水路距离衰减）${get('bolt.zap_stun_ticks') ? `，近处麻痹 ${tk(get('bolt.zap_stun_ticks'))}` : ''}`, '', `落雷/雷枪/雷链/雷水柱打进水里：水路 0–3 格 100%、4–6 格 80%、7–9 格 60%、10–12 格 40%、13+ 格 20%（至少 1）${get('bolt.zap_stun_ticks') ? `；仅 ≤ ${v(get('bolt.zap_stun_max_dist', 6))} 格麻痹` : ''}；含自己和队友`],
      ['雷枪', 'bolt', `蓄力每 tick ${v(sp.cost_per_charge)} 点`, `${v(sp.range_base)} + 蓄力（${(sp.range_base ?? 0) + (sp.range_per_charge ?? 0) * (sp.min_charge ?? 0)}–${(sp.range_base ?? 0) + (sp.range_per_charge ?? 0) * (sp.max_charge ?? 0)} 格）`, `${v(sp.damage_base)} + ${v(sp.damage_per_charge)} × 蓄力（${(sp.damage_base ?? 0) + (sp.damage_per_charge ?? 0) * (sp.min_charge ?? 0)}–${(sp.damage_base ?? 0) + (sp.damage_per_charge ?? 0) * (sp.max_charge ?? 0)}）`, tk(cd), `蓄力 ${v(sp.min_charge)}–${v(sp.max_charge)}；速度 ${v(sp.speed_base)} + 蓄力 ÷ ${v(sp.speed_charge_step)} 格/tick；停在水上就导电${get('bolt.zap_stun_ticks') ? `；在干地命中湿身目标麻痹 ${tk(get('bolt.zap_stun_ticks'))}` : ''}`],
      ['雷链', 'bolt', v(ch.cost, ' 点'), v(ch.range, ' 格'), `${chainSeq.join(' → ') || '—'}（每跳 ×${v(ch.decay_percent)}%）`, tk(cd), `跳到 ${v(ch.jump)} 格内最近的敌人，最多再跳 ${v(ch.hops)} 次；打到水里的人就导电${get('bolt.zap_stun_ticks') ? `；在干地命中湿身目标麻痹 ${tk(get('bolt.zap_stun_ticks'))}` : ''}`],
    ]],
    ['冰', [
      ['冰冻', 'ice', 'P 点（1 起）', v(get('ice.freeze.range'), ' 格'), `${v(get('ice.freeze_damage'))}，定身 ${tk(get('ice.root_ticks'))}${get('ice.shatter_damage') ? `，碎冰 +${v(get('ice.shatter_damage'))}` : ''}`, tk(cd), `${get('ice.freeze.delay_ticks') ? `出手锁定目标格，公开预警 ${tk(get('ice.freeze.delay_ticks'))}，按生效时的地形、水球和人物结算。施法者移动或倒下仍生效。` : ''}水上最多冻住 P × ${v(get('ice.freeze.cells_per_energy'))} 格；地面只冻目标格。冰面 ${tk(get('ice.frozen_ticks'))}，化成水洼 ${tk(get('ice.melt_puddle_ticks'))}${get('ice.root_safe_ticks') ? `；不可续冻，解冻后防冻住 ${tk(get('ice.root_safe_ticks'))}；受直接/冲击/爆发伤害触发碎冰并解冻` : ''}`],
      ['冰球', 'ice', '（冻住飞行中的水球）', '', `${v(get('ice.ball_damage'))}（落点）`, '', `落点 ${area(get('ice.ball_radius') ?? get('water.radius'))} 结冰，上面的人定身`],
      ['冰盾', 'ice', v(get('ice.shield.cost'), ' 点'), '面前 3 格', '—', tk(cd), `冰墙 ${tk(get('ice.shield.wall_ticks'))}；挡水枪、喷火、雷枪、龙卷风${get('ice.shield.blocks_balls') ? '，也拦飞行中的火球（融化该格冰墙并消散）、水球和冰球（吸收不融墙）' : ''}；挡不住落雷`],
    ]],
    ['风', [
      ['风压', 'wind', `P 点（1–${v(gu.max_power)}）`, `半径 ${v(gu.radius_base)} + P ÷ ${v(gu.radius_step)}（${gustR(1)}–${gustR(gu.max_power ?? 6)}）`, `撞墙每格 ${v(gu.impact_per_cell)}`, tk(gu.cooldown_ticks ?? cd), `推开 r + 1 − d 格（推到坑格就掉进去）；吹干圈里所有人；留下的风吹散火球（P ≥ ${v(gu.block_fireball ?? get('fire.cost'))}）、水/冰球（P ≥ ${v(gu.block_waterball ?? get('water.cost'))}）、雷枪（P ≥ 蓄力），挡水枪（P ≥ ${v(gu.block_jet ?? get('water.jet.cost'))}）和喷火（P ≥ ${v(gu.block_flame ?? 2)}）；把火往外吹；推开圈里的龙卷风，敌人的风压每点风还削它 ${tk(to.gust_cut_ticks_per_power)}`],
      ['龙卷风', 'wind', v(to.cost, ' 点'), v(to.range, ' 格'), `${v(to.damage)}；火龙卷 ${v(to.fire_damage)}；雷暴龙卷 ${v(to.storm_damage)}（不麻痹）`, tk(cd), `持续 ${tk(to.ticks)}，作用 ${area(to.radius)}，每 ${tk(to.move_ticks)} 走一格；落雷劈在中心 ${area(to.storm_radius ?? 0)} 变雷暴龙卷，仍会推人和打断动作，不触发麻痹保护；${to.steer_range >= 0 ? `限 ${v(to.steer_range)} 格内` : ''}操控每次 ${v(to.steer_cost)} 点，补 ${tk(to.steer_refill_ticks)}（剩余最多 ${v(to.ticks)} tick）；推进坑或熔岩就消散${to.push_safe_ticks ? `。实际推移后 ${tk(to.push_safe_ticks)} 内免疫所有龙卷的推移，仍受伤害和打断` : ''}`],
    ]],
    ['塔、坑与熔岩圈', [
      ['塔', 'tower', '', '', `倒下砸中 ${v(get('tower.collapse_damage'))}，眩晕 ${tk(get('tower.collapse_stun_ticks'))}`, '', `血量 ${v(get('tower.hp'))}；着火每 tick 掉 ${v(get('tower.burn_damage_per_tick'))}；倒下压宽 ${v(get('tower.fall_width', 1))} × 长 ${v(get('tower.fall_length'))} 格成废墟`],
      ['坑', 'tower', '', '', `掉进去 ${v(get('pit.damage'))}，眩晕 ${tk(get('pit.stun_ticks'))}`, '', `被水枪、水球、风压、龙卷风推到坑格才掉，自己走不进去；掉下去的同一 tick 回到原来站的那一格（坑边），${tk(get('pit.safe_ticks'))} 内推到坑边就停；塔倒下把坑填平`],
      ['火盆', 'fire', '', '', '', '', `站在火盆 ${v(get('status.brazier_dry_reach'))} 格内湿身立刻没了，不掉血`],
      ['熔岩圈', 'fire', '', '', `每 tick ${v(get('ring.damage_per_tick'))}`, '', `${tk(get('ring.start_tick'))} 起，每 ${tk(get('ring.every_ticks'))} 最外一圈变熔岩`],
      ...(supply ? [['熔岩补给', 'wind', '', `源在 ${v(get('draw.reach'))} 格内`, `每 tick 仍扣 ${v(get('ring.damage_per_tick'))} 血`, '', `第 ${supply.first}～${supply.last} 次缩圈时，若雷柱或风口周围已无非熔岩取用格，最新一圈只补断供的元素。黄方标取雷，绿圆标取风。下一次缩圈时旧标记消失，旧点恢复供火`]] : []),
      ['宝珠', 'wind', '', '', `回血 ${v(get('orb.hp'))}，可超过开局血量，最多 ${v(get('orb.max_hp'))}`, '', `${tk(get('orb.first_tick'))} 起在场地正中出现，走上去就捡到，补满已有元素槽；捡走 ${tk(get('orb.every_ticks'))} 后再出现`],
    ]],
  ];
  const head = '<tr><th>招式</th><th>花费</th><th>射程 / 范围</th><th>伤害</th><th>冷却</th><th>说明</th></tr>';
  const body = rows.map(([g, list]) => `<tr class="gh"><td colspan="6">${esc(g)}</td></tr>` + list.map(([name, el, cost, range, dmg, cool, more]) =>
    `<tr><td class="nm">${el ? `<span class="ic ${el}">${EL_ICON[el]}</span>` : ''}${esc(name)}</td><td>${cost || ''}</td><td>${range || ''}</td><td class="dmg">${dmg || ''}</td><td>${cool || ''}</td><td class="more">${more || ''}</td></tr>`).join('')).join('');
  $('table').innerHTML = `<div class="table-head"><h2>数值总表</h2><p>直接读 <code>rules.json</code>（规则 ${esc(get('version', '?'))}）。1 tick = ${(1 / TR).toFixed(1)} 秒。</p></div>
    <table class="all"><thead>${head}</thead><tbody>${body}</tbody></table>`;
}

// ---------------------------------------------------------------------------------------------------------------
// Sparring tab
// ---------------------------------------------------------------------------------------------------------------

function buildBots() {
  const S = SPARRING;
  const cards = S.tiers.map((t) => `
    <article class="tier" style="--tier:${t.color}">
      <header><span class="lv">${'★'.repeat(t.level)}<i>${'★'.repeat(4 - t.level)}</i></span><h3>${esc(t.name)}</h3><code>${esc(t.id)}</code></header>
      <p class="sum">${esc(t.summary)}</p>
      <p><b>组队</b> · ${esc(t.team)}</p>
      <ul>${t.does.map((d) => `<li>${esc(d)}</li>`).join('')}</ul>
    </article>`).join('');
  $('bots').innerHTML = `
    <div class="table-head"><h2>陪练 4 档</h2><p>从弱到强。程序在 <code>native/bot_sparring.cpp</code>，在仓库根目录用 <code>python -m arena.public_match --game element-teams --team0 starter --team1 pyro --team2 storm --team3 sage</code> 让四档各出一队对打。${esc(S.note)}</p></div>
    <div class="tiers">${cards}</div>`;
}

// ---------------------------------------------------------------------------------------------------------------
// Maps tab: every map of game/maps.json from above
// ---------------------------------------------------------------------------------------------------------------

const MAP_TEXT = {
  meadow: '草地被土路隔开，中央一片大湖，湖边有塔和坑。',
  skyisles: '几座岛浮在虚空里，由加宽的桥面相连，各种源分散在不同的岛上。',
  astral: '虚空围成一圈断环，四面各有开口，雷柱和风口都在最外层。',
  frost: '四片分开的水域，到处是冰晶，很少有东西能烧。',
  ember: '四周长草，火盆、木墙和塔围着中央，水很少。',
  spire: '石墙隔成通道，雷柱林立，墙边有小坑，通往中央的四条路有 3 格宽。',
  twin: '四座塔、四片水池，没有坑。除中央宝珠外还有四颗侧珠。',
};
const CELL = { '.': '#5a6380', ',': '#4e9a4a', '~': '#2f86e0', '#': '#a3abc0', '=': '#9a6a3c', B: '#ff7a2a', P: '#7df9ff', I: '#d4f1ff', V: '#7fe6b8', T: '#d9a860', H: '#07080f' };
const CELL_NAME = { ',': '草', '~': '水', '#': '石墙', '=': '木墙', B: '火盆', P: '雷柱', I: '冰晶', V: '风口', T: '塔', H: '虚空或坑' };

function buildMaps(data) {
  const swatch = (c) => `<span><i style="background:${CELL[c]}"></i>${CELL_NAME[c]}</span>`;
  $('maps').innerHTML = `<div class="table-head"><h2>地图 ${data.order.length} 张</h2><p>直接读 <code>game/maps.json</code>，白圈是 8 个出生点。</p></div>
    <div class="legend">${Object.keys(CELL_NAME).map(swatch).join('')}</div>
    <div class="map-grid">${data.order.map((id) => {
    const m = data.maps[id];
    const pits = m.rows.join('').split('H').length - 1;
    return `<article class="map"><canvas data-map="${esc(id)}" width="${m.w * 16}" height="${m.h * 16}"></canvas>
      <header><h3>${esc(m.name)}</h3><code>${esc(id)}</code></header><p>${esc(MAP_TEXT[id])}</p>
      <dl><dt>虚空</dt><dd>${pits ? `${pits} 格（${((pits / (m.w * m.h)) * 100).toFixed(0)}%）` : '没有'}</dd></dl></article>`;
  }).join('')}</div>`;
  for (const canvas of $('maps').querySelectorAll('canvas')) {
    const m = data.maps[canvas.dataset.map];
    const g = canvas.getContext('2d');
    m.rows.forEach((row, y) => [...row].forEach((c, x) => {
      g.fillStyle = CELL[c] || '#f0f';
      if (c === 'H' || c === '.' || c === ',' || c === '~') g.fillRect(x * 16, y * 16, 16, 16);
      else { // a thing standing on the floor
        g.fillStyle = CELL['.']; g.fillRect(x * 16, y * 16, 16, 16);
        g.fillStyle = CELL[c]; g.fillRect(x * 16 + 2, y * 16 + 2, 12, 12);
      }
    }));
    g.strokeStyle = '#fff'; g.lineWidth = 2;
    for (const [x, y] of m.anchors) { g.beginPath(); g.arc(x * 16 + 8, y * 16 + 8, 5, 0, 7); g.stroke(); }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Boot
// ---------------------------------------------------------------------------------------------------------------

(async () => {
  buildBots();
  try {
    const rules = await (await fetch(new URL('rules.json', location.href), { cache: 'no-store' })).json();
    buildTable(rules);
  } catch (err) {
    $('table').innerHTML = `<p class="empty">读不到 rules.json（${esc(err.message)}）</p>`;
  }
  try {
    buildMaps(await (await fetch(new URL('maps.json', location.href), { cache: 'no-store' })).json());
  } catch (err) {
    $('maps').innerHTML = `<p class="empty">读不到 maps.json（${esc(err.message)}）</p>`;
  }
  try {
    const res = await fetch(indexUrl, { cache: 'no-store' });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    const index = await res.json();
    items = Array.isArray(index.items) ? index.items : [];
    $('sub').textContent = `元素反应乱斗 · 规则 ${index.rules || '?'} · ${items.length} 个演示`;
    buildList();
    const want = query.get('item');
    const i = Math.max(0, items.findIndex((it) => it.id === want));
    if (items.length) select(i);
  } catch (err) {
    $('sub').textContent = '元素反应乱斗 · 没有演示数据';
    $('list').innerHTML = `<p class="empty">读不到演示列表 <code>${esc(indexUrl.pathname)}</code>（${esc(err.message)}）。请在仓库根目录运行 <code>python server.py</code> 后打开本页。</p>`;
    $('card').innerHTML = '';
  }
  const tab = query.get('tab');
  if (tab && $(`tab-${tab}`)) showTab(tab);
  tick();
})();
