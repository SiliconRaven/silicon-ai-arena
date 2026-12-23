// Sound effects of the replay: short recordings in sfx/, all CC0, see sfx/CREDITS.md.
// Sfx.play(event, delay, pan) sounds one replay event; the player calls it as the playhead passes the event.
window.Sfx = (() => {
  const KEY = 'element-arena-sound';
  // event -> [clips to alternate between, level in dB, shortest time between two of them in seconds]
  const THUNDER = [['thunder_1', 'thunder_2'], 3, 0.1];
  const SOUNDS = {
    'cast.fireball': [['fire_cast_1', 'fire_cast_2', 'fire_cast_3'], -10, 0.08],
    'cast.waterball': [['water_cast_1', 'water_cast_2'], -9, 0.08],
    'cast.strike': [['bolt_warn_1'], -12, 0.1],
    'cast.spear': [['spear_cast_1'], -6, 0.1],
    blast: [['fire_blast_1', 'fire_blast_2', 'fire_blast_3'], -2, 0.07],
    splash: [['splash_1', 'splash_2', 'splash_3'], -4, 0.07],
    jet: [['jet_1', 'jet_2'], -6, 0.12],
    'jet.hit': [['jet_wall_1'], -2, 0.1],
    strike: THUNDER, storm: THUNDER,
    zap: [['zap_1', 'zap_2'], -3, 0.15],
    chain: [['chain_1'], -2, 0.1],
    spear_hit: [['spear_hit_1'], 0, 0.1],
    freeze: [['freeze_1', 'freeze_2'], -4, 0.15],
    shatter: [['ice_break_1'], 0, 0.1],
    shield: [['ice_wall_1'], -3, 0.1],
    shield_block: [['ice_wall_1'], -4, 0.1],
    ice_blast: [['ice_break_1'], -1, 0.1],
    flame: [['flame_1'], -3, 0.6],
    gust: [['gust_1', 'gust_2'], -2, 0.1],
    tornado: [['tornado_1'], -3, 0.3],
    tornado_hit: [['tornado_hit_1'], -3, 0.8],
    rain: [['rain_1'], -13, 1],
    tower_hit: [['wood_hit_1'], -3, 0.1],
    collapse: [['tower_fall_1'], 1, 0.1],
    fall: [['fall_1'], -3, 0.1],
    ko: [['ko_1'], 5, 0.1],
    orb: [['orb_1'], -6, 0.2],
    orb_take: [['orb_take_1'], -3, 0.1],
    ring: [['ring_1'], -4, 0.5],
    match_end: [['win_1'], -4, 1],
  };
  const LATE = { match_end: 1 }; // seconds: the last knock-out is heard before the fanfare
  const clips = {}; // name -> decoded recording
  let ctx = null, out = null, muted = false;
  try { muted = localStorage.getItem(KEY) === 'off'; } catch { /* no storage: sound on */ }

  // Decoding needs no permission to make noise, so it starts with the page and the first event already has its sound.
  async function load(name, decoder) {
    try {
      const res = await fetch(`./sfx/${name}.mp3`);
      if (res.ok) clips[name] = await decoder.decodeAudioData(await res.arrayBuffer());
    } catch { /* a page opened from disk cannot fetch: this clip stays silent */ }
  }
  const Offline = window.OfflineAudioContext || window.webkitOfflineAudioContext;
  const loading = Offline ? Promise.all([...new Set(Object.values(SOUNDS).flatMap((s) => s[0]))].map((n) => load(n, new Offline(1, 1, 44100)))) : Promise.resolve();

  function unlock() {
    if (!ctx) {
      const Ctx = window.AudioContext || window.webkitAudioContext;
      if (!Ctx) return false;
      ctx = new Ctx();
      const limiter = ctx.createDynamicsCompressor(); // many sounds at once must not clip
      limiter.threshold.value = -10; limiter.ratio.value = 8; limiter.attack.value = 0.003; limiter.release.value = 0.2;
      out = ctx.createGain();
      out.gain.value = 0.8;
      out.connect(limiter).connect(ctx.destination);
    }
    if (ctx.state === 'suspended') ctx.resume();
    return ctx.state === 'running';
  }

  function nameOf(e) {
    if (e.type === 'cast') return `cast.${e.skill}`;
    if (e.type === 'jet') return e.charge ? 'zap' : e.impact > 0 ? 'jet.hit' : 'jet';
    return e.type;
  }
  const last = {}, takes = {};
  function play(e, delay = 0, pan = 0) {
    const name = nameOf(e);
    if (muted || !SOUNDS[name] || !ctx || ctx.state !== 'running') return;
    const [names, db, gap] = SOUNDS[name];
    const t = ctx.currentTime + 0.01 + Math.max(0, delay);
    if (t - (last[name] ?? -9) < gap) return;
    const take = (takes[name] ?? -1) + 1, clip = clips[names[take % names.length]];
    if (!clip) return;
    last[name] = t; takes[name] = take;
    const hit = (e.victims && e.victims.length) || (e.thrown && e.thrown.length) || (e.victim !== undefined && e.victim !== null);
    const vol = e.type === 'gust' ? 0.5 + 0.09 * (e.power || 1) : hit ? 1 : 0.75; // a hit is louder than a miss
    const s = ctx.createBufferSource(), g = ctx.createGain(), p = ctx.createStereoPanner();
    s.buffer = clip;
    s.playbackRate.value = name === 'match_end' ? 1 : 0.95 + 0.1 * Math.random(); // no two of them quite alike
    g.gain.value = vol * 10 ** (db / 20);
    p.pan.value = pan;
    s.connect(g).connect(p).connect(out);
    s.start(t + (LATE[name] ?? 0));
  }
  return {
    play, unlock, loading, clips, sounds: () => Object.keys(SOUNDS),
    get running() { return !!ctx && ctx.state === 'running'; },
    get muted() { return muted; },
    set muted(v) {
      muted = !!v;
      try { localStorage.setItem(KEY, muted ? 'off' : 'on'); } catch { /* not remembered */ }
    },
  };
})();
