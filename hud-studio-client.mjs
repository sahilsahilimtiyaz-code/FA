import {
  HUD_WIDGETS,
  HUD_WIDGET_BY_ID,
  createPresetConfig,
  cloneConfig,
  applyPreset,
  setWidgetPosition,
  setWidgetScale,
  setWidgetOpacity,
  toggleWidgetVisible,
  serializeG68HudCfg,
  deserializeG68HudCfg,
  computeWidgetRects,
  hitTestWidget,
  clamp,
} from '/api/hud-layout-logic.mjs';

import {
  createCoastalCombatState,
  fireCoastalWeapon,
  stepCoastalCombat,
  cycleLoadoutWeapon,
  beginReloadWeapon,
} from '/api/coastal-gunplay-logic.mjs';

const STORAGE_KEY = 'g68_wzm_hud_v1';

function loadSavedConfig() {
  try {
    const raw = window.localStorage.getItem(STORAGE_KEY);
    if (raw) {
      const parsed = deserializeG68HudCfg(raw);
      if (parsed) return parsed;
    }
  } catch {
    // Ignore storage errors in restricted environments
  }
  return createPresetConfig('wzm_default');
}

function persistConfig(cfg) {
  try {
    window.localStorage.setItem(STORAGE_KEY, serializeG68HudCfg(cfg));
  } catch {
    // Ignore storage errors
  }
}

function roundRectPath(ctx, x, y, w, h, r) {
  const rad = Math.min(r, w * 0.5, h * 0.5);
  ctx.beginPath();
  ctx.moveTo(x + rad, y);
  ctx.lineTo(x + w - rad, y);
  ctx.quadraticCurveTo(x + w, y, x + w, y + rad);
  ctx.lineTo(x + w, y + h - rad);
  ctx.quadraticCurveTo(x + w, y + h, x + w - rad, y + h);
  ctx.lineTo(x + rad, y + h);
  ctx.quadraticCurveTo(x, y + h, x, y + h - rad);
  ctx.lineTo(x, y + rad);
  ctx.quadraticCurveTo(x, y, x + rad, y);
  ctx.closePath();
}

// -----------------------------------------------------------------------------
// Procedural Web Audio Synthesizer: Punchy Gunfire, Brass Casings & Hitmarkers
// Lazily initialized on first user gesture so browsers emit zero autoplay warnings.
// -----------------------------------------------------------------------------
function createCoastalSoundEngine() {
  let ac = null;
  let noiseBuf = null;

  function ensureContext() {
    if (typeof window === 'undefined') return null;
    const Ctx = window.AudioContext || window.webkitAudioContext;
    if (!Ctx) return null;
    if (!ac) {
      ac = new Ctx();
      const len = Math.floor(ac.sampleRate * 0.35);
      noiseBuf = ac.createBuffer(1, len, ac.sampleRate);
      const ch = noiseBuf.getChannelData(0);
      for (let i = 0; i < len; i++) {
        ch[i] = Math.random() * 2 - 1;
      }
    }
    if (ac.state === 'suspended') {
      ac.resume().catch(() => {});
    }
    return ac;
  }

  function playShot(kind) {
    const c = ensureContext();
    if (!c || !noiseBuf) return;
    const t = c.currentTime;

    // 1) Sub-bass punchy chamber thump
    const sub = c.createOscillator();
    const subGain = c.createGain();
    sub.type = 'triangle';
    const startHz = kind === 'sniper' ? 145 : kind === 'rifle' ? 165 : kind === 'pistol' ? 195 : 185;
    const endHz = kind === 'sniper' ? 32 : kind === 'rifle' ? 42 : 56;
    const dur = kind === 'sniper' ? 0.24 : kind === 'rifle' ? 0.16 : 0.12;
    sub.frequency.setValueAtTime(startHz, t);
    sub.frequency.exponentialRampToValueAtTime(endHz, t + dur);
    subGain.gain.setValueAtTime(kind === 'sniper' ? 0.42 : 0.30, t);
    subGain.gain.exponentialRampToValueAtTime(0.001, t + dur);
    sub.connect(subGain).connect(c.destination);
    sub.start(t);
    sub.stop(t + dur + 0.01);

    // 2) Supersonic muzzle crack (bandpass-shaped noise burst)
    const crack = c.createBufferSource();
    crack.buffer = noiseBuf;
    const filter = c.createBiquadFilter();
    filter.type = 'bandpass';
    filter.frequency.setValueAtTime(kind === 'sniper' ? 1450 : kind === 'smg' ? 2100 : 1750, t);
    filter.Q.setValueAtTime(0.85, t);
    const crackGain = c.createGain();
    crackGain.gain.setValueAtTime(kind === 'sniper' ? 0.36 : 0.25, t);
    crackGain.gain.exponentialRampToValueAtTime(0.001, t + (kind === 'sniper' ? 0.22 : 0.11));
    crack.connect(filter).connect(crackGain).connect(c.destination);
    crack.start(t);
    crack.stop(t + 0.26);

    // 3) Multi-bounce metallic brass casing clatter
    const bounces = [0.24, 0.33, 0.39];
    bounces.forEach((delay, idx) => {
      const ping = c.createOscillator();
      const pg = c.createGain();
      ping.type = 'sine';
      ping.frequency.setValueAtTime(4300 + idx * 720 + Math.random() * 450, t + delay);
      pg.gain.setValueAtTime(0.028 / (idx + 1), t + delay);
      pg.gain.exponentialRampToValueAtTime(0.0005, t + delay + 0.045);
      ping.connect(pg).connect(c.destination);
      ping.start(t + delay);
      ping.stop(t + delay + 0.05);
    });
  }

  function playHitmarker(type) {
    const c = ensureContext();
    if (!c || !noiseBuf) return;
    const t = c.currentTime;

    if (type === 'armor_break') {
      // Ceramic plate shatter + crisp high-frequency crystalline burst
      const src = c.createBufferSource();
      src.buffer = noiseBuf;
      const hp = c.createBiquadFilter();
      hp.type = 'highpass';
      hp.frequency.setValueAtTime(2600, t);
      const g = c.createGain();
      g.gain.setValueAtTime(0.22, t);
      g.gain.exponentialRampToValueAtTime(0.001, t + 0.14);
      src.connect(hp).connect(g).connect(c.destination);
      src.start(t);
      src.stop(t + 0.15);

      [3100, 4450, 5600].forEach((hz, i) => {
        const o = c.createOscillator();
        const og = c.createGain();
        o.type = 'triangle';
        o.frequency.setValueAtTime(hz, t + i * 0.012);
        o.frequency.exponentialRampToValueAtTime(hz * 0.72, t + 0.09 + i * 0.012);
        og.gain.setValueAtTime(0.075, t + i * 0.012);
        og.gain.exponentialRampToValueAtTime(0.001, t + 0.10 + i * 0.012);
        o.connect(og).connect(c.destination);
        o.start(t + i * 0.012);
        o.stop(t + 0.12 + i * 0.012);
      });
      return;
    }

    // Crisp Warzone hitmarker tick (double chime for elimination)
    const count = type === 'elimination' ? 2 : 1;
    for (let i = 0; i < count; i++) {
      const o = c.createOscillator();
      const g = c.createGain();
      o.type = 'triangle';
      const st = t + i * 0.055;
      o.frequency.setValueAtTime(type === 'elimination' ? 2350 + i * 480 : 1850, st);
      o.frequency.exponentialRampToValueAtTime(1180, st + 0.042);
      g.gain.setValueAtTime(0.14, st);
      g.gain.exponentialRampToValueAtTime(0.001, st + 0.045);
      o.connect(g).connect(c.destination);
      o.start(st);
      o.stop(st + 0.05);
    }
  }

  function playMechanicalClick() {
    const c = ensureContext();
    if (!c) return;
    const t = c.currentTime;
    const o = c.createOscillator();
    const g = c.createGain();
    o.type = 'square';
    o.frequency.setValueAtTime(760, t);
    o.frequency.exponentialRampToValueAtTime(240, t + 0.04);
    g.gain.setValueAtTime(0.07, t);
    g.gain.exponentialRampToValueAtTime(0.001, t + 0.045);
    o.connect(g).connect(c.destination);
    o.start(t);
    o.stop(t + 0.05);
  }

  return { playShot, playHitmarker, playMechanicalClick };
}

export function initHudStudio() {
  const stage = document.getElementById('hudStudioStage');
  const canvas = document.getElementById('hudCanvas');
  if (!stage || !canvas) return;
  const ctx = canvas.getContext('2d');
  const audio = createCoastalSoundEngine();

  // Accessible DOM controls
  const btnCustomize = document.getElementById('btnCustomizeHud');
  const btnToggleTempered = document.getElementById('btnToggleTempered');
  const btnToggleExposure = document.getElementById('btnToggleExposure');
  const btnToggleTacSprint = document.getElementById('btnToggleTacSprint');
  const btnExportCfg = document.getElementById('btnExportCfg');
  const inspector = document.getElementById('hudInspector');
  const selWidget = document.getElementById('inspWidgetSelect');
  const lblCoords = document.getElementById('inspCoords');
  const rngScale = document.getElementById('inspScale');
  const valScale = document.getElementById('inspScaleVal');
  const rngOpacity = document.getElementById('inspOpacity');
  const valOpacity = document.getElementById('inspOpacityVal');
  const btnVisible = document.getElementById('inspVisibleBtn');
  const btnGrid = document.getElementById('inspGridBtn');
  const btnReset = document.getElementById('inspResetBtn');
  const btnCancel = document.getElementById('inspCancelBtn');
  const btnSave = document.getElementById('inspSaveBtn');
  const presetBtns = Array.from(document.querySelectorAll('[data-preset-id]'));
  const statusBanner = document.getElementById('hudLiveStatus');

  // Populate widget selector
  selWidget.textContent = '';
  for (const def of HUD_WIDGETS) {
    const opt = document.createElement('option');
    opt.value = def.id;
    opt.textContent = def.label;
    selWidget.appendChild(opt);
  }

  let savedConfig = loadSavedConfig();
  let config = cloneConfig(savedConfig);
  let mode = 'playing'; // 'playing' | 'customizing'
  let selectedId = 'rightFire';
  let draggingId = null;
  let dragOffsetX = 0;
  let dragOffsetY = 0;
  let activePressId = null;
  let rects = {};

  // Live Coastal Battle Royale gunplay state
  const combat = createCoastalCombatState();

  let rafId = 0;
  let lastTime = 0;

  function showToast(msg) {
    combat.toastText = msg;
    combat.toastTimer = 1.6;
    if (statusBanner) statusBanner.textContent = msg;
  }

  function syncStageDataset() {
    const activeWpn = combat.weapons[combat.activeSlot];
    stage.dataset.mode = mode;
    stage.dataset.preset = config.activePreset;
    stage.dataset.selectedWidget = selectedId;
    stage.dataset.weapon = activeWpn.name;
    stage.dataset.exposure = combat.autoExposure.toFixed(2);
    stage.dataset.indoor = combat.indoorShade ? 'true' : 'false';
    stage.dataset.tacsprint = combat.tacSprint ? 'true' : 'false';
    stage.dataset.ads = combat.adsActive ? 'true' : 'false';
    stage.dataset.enemyArmor = String(Math.round(combat.enemy.armor));
    stage.dataset.enemyHp = String(Math.round(combat.enemy.hp));
    stage.dataset.hitmarker = combat.hitmarker.active ? combat.hitmarker.type : 'none';
  }

  function syncAttributesAndInspector() {
    syncStageDataset();

    inspector.hidden = mode !== 'customizing';
    btnCustomize.setAttribute('aria-pressed', mode === 'customizing' ? 'true' : 'false');
    btnCustomize.textContent = mode === 'customizing' ? 'Editing HUD Layout' : 'Customize HUD';

    if (btnToggleTempered) {
      btnToggleTempered.setAttribute('aria-pressed', combat.tempered ? 'true' : 'false');
      btnToggleTempered.textContent = combat.tempered ? 'Armor: Tempered (2 Orange)' : 'Armor: Standard (3 Cyan)';
    }
    if (btnToggleExposure) {
      btnToggleExposure.setAttribute('aria-pressed', combat.indoorShade ? 'true' : 'false');
      btnToggleExposure.textContent = combat.indoorShade ? 'Lighting: Shaded Interior' : 'Lighting: Coastal Sun';
    }
    if (btnToggleTacSprint) {
      btnToggleTacSprint.setAttribute('aria-pressed', combat.tacSprint ? 'true' : 'false');
      btnToggleTacSprint.textContent = combat.tacSprint ? 'Tac Sprint: ON' : 'Tac Sprint';
    }

    const w = config.widgets[selectedId];
    const def = HUD_WIDGET_BY_ID[selectedId];
    if (w && def) {
      selWidget.value = selectedId;
      lblCoords.textContent = `X ${Math.round(w.posX * 100)}% · Y ${Math.round(w.posY * 100)}%`;
      const scalePct = Math.round(w.scale * 100);
      rngScale.value = String(scalePct);
      valScale.textContent = `${scalePct}%`;
      const opPct = Math.round(w.opacity * 100);
      rngOpacity.value = String(opPct);
      valOpacity.textContent = `${opPct}%`;

      if (!def.canHide) {
        btnVisible.disabled = true;
        btnVisible.textContent = 'Visibility: Always On';
      } else {
        btnVisible.disabled = false;
        btnVisible.textContent = w.visible ? 'Visibility: Shown' : 'Visibility: Hidden';
      }
    }

    btnGrid.textContent = config.snapToGrid ? 'Snap Grid: ON' : 'Snap Grid: OFF';
    btnGrid.setAttribute('aria-pressed', config.snapToGrid ? 'true' : 'false');

    for (const pb of presetBtns) {
      const isAct = pb.dataset.presetId === config.activePreset;
      pb.classList.toggle('active', isAct);
      pb.setAttribute('aria-pressed', isAct ? 'true' : 'false');
    }
  }

  function enterCustomizer() {
    savedConfig = cloneConfig(config);
    mode = 'customizing';
    syncAttributesAndInspector();
    render();
  }

  function saveAndExitCustomizer() {
    savedConfig = cloneConfig(config);
    persistConfig(savedConfig);
    mode = 'playing';
    draggingId = null;
    syncAttributesAndInspector();
    showToast('HUD layout saved');
    render();
  }

  function cancelCustomizer() {
    config = cloneConfig(savedConfig);
    mode = 'playing';
    draggingId = null;
    syncAttributesAndInspector();
    showToast('HUD edits discarded');
    render();
  }

  function resizeCanvas() {
    const rect = stage.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const targetW = Math.round(rect.width * dpr);
    const targetH = Math.round(rect.height * dpr);
    if (canvas.width !== targetW || canvas.height !== targetH) {
      canvas.width = targetW;
      canvas.height = targetH;
    }
    render();
  }

  const hudViewEl = document.getElementById('hudStudioView');

  function stopLoop() {
    if (rafId) {
      cancelAnimationFrame(rafId);
      rafId = 0;
    }
  }

  function tick(now) {
    if (hudViewEl && hudViewEl.hidden) {
      rafId = 0;
      return;
    }
    rafId = requestAnimationFrame(tick);
    const dt = lastTime ? Math.min(0.05, Math.max(0.001, (now - lastTime) / 1000)) : 0.016;
    lastTime = now;
    stepCoastalCombat(combat, dt);
    syncStageDataset();
    render();
  }

  function startLoop() {
    if (rafId) return;
    if (hudViewEl && hudViewEl.hidden) return;
    lastTime = performance.now();
    rafId = requestAnimationFrame(tick);
  }

  // ---------------------------------------------------------------------------
  // 1. Bright Coastal Battle Royale World (Warzone Mobile / Rebirth Island)
  // ---------------------------------------------------------------------------
  function drawCumulusCloud(cx, cy, scale, drift) {
    const x = cx + drift;
    ctx.save();
    // Soft multi-layer radial feathered cumulus puffs (no hard cartoon ellipses!)
    const basePuffs = [
      [-58, 12, 54, 18],
      [-22, 14, 62, 20],
      [26, 13, 60, 19],
      [62, 11, 46, 16],
    ];
    for (const [ox, oy, rx, ry] of basePuffs) {
      const px = x + ox * scale;
      const py = cy + oy * scale;
      const g = ctx.createRadialGradient(px, py - ry * 0.25 * scale, 2, px, py, rx * scale);
      g.addColorStop(0.0, 'rgba(130, 174, 218, 0.42)');
      g.addColorStop(0.55, 'rgba(148, 188, 226, 0.22)');
      g.addColorStop(1.0, 'rgba(165, 204, 238, 0)');
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.ellipse(px, py, rx * scale, ry * scale, 0, 0, Math.PI * 2);
      ctx.fill();
    }

    const sunlitPuffs = [
      [-48, 2, 42, 26],
      [-18, -11, 52, 34],
      [18, -14, 56, 36],
      [50, -2, 44, 26],
      [4, 4, 64, 26],
    ];
    for (const [ox, oy, rx, ry] of sunlitPuffs) {
      const px = x + ox * scale;
      const py = cy + oy * scale;
      const g = ctx.createRadialGradient(
        px - rx * 0.16 * scale,
        py - ry * 0.34 * scale,
        3 * scale,
        px,
        py,
        rx * scale
      );
      g.addColorStop(0.0, 'rgba(255, 254, 248, 0.90)');
      g.addColorStop(0.45, 'rgba(244, 249, 255, 0.62)');
      g.addColorStop(0.80, 'rgba(210, 230, 248, 0.20)');
      g.addColorStop(1.0, 'rgba(195, 222, 246, 0)');
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.ellipse(px, py, rx * scale, ry * scale, 0, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
  }

  function drawCoastalOcean(w, h, horizon) {
    const oceanTop = horizon - h * 0.004;
    const oceanH = h * 0.16;

    // Seamless coastal ocean spanning the entire horizon (masked naturally by left island structures)
    const water = ctx.createLinearGradient(0, oceanTop, 0, oceanTop + oceanH);
    water.addColorStop(0.0, '#b5ddf2'); // Soft atmospheric sea-mist horizon blend
    water.addColorStop(0.14, '#5faad6');
    water.addColorStop(0.42, '#287fb8');
    water.addColorStop(0.78, '#196597');
    water.addColorStop(1.0, '#165278');
    ctx.fillStyle = water;
    ctx.fillRect(0, oceanTop, w, oceanH);

    // Animated coastal swells & shimmering midday sun glints
    ctx.save();
    for (let i = 0; i < 36; i++) {
      const f = i / 36;
      const wy = oceanTop + 4 + f * oceanH * 0.88;
      const waveShift = Math.sin(combat.time * 1.7 + i * 0.85) * (5 + f * 12);
      const wx = ((i * 0.23) % 0.92) * w + waveShift;
      const wl = (12 + f * 40) * (0.65 + 0.35 * Math.sin(combat.time * 2.2 + i * 1.3));
      ctx.fillStyle = i % 3 === 0 ? 'rgba(255, 252, 232, 0.50)' : 'rgba(165, 224, 248, 0.24)';
      ctx.fillRect(wx, wy, wl, 1.2 + f * 1.5);
    }

    // Specular sun reflection shimmer path across coastal bay
    const glitterX = w * 0.52;
    const gl = ctx.createRadialGradient(glitterX, oceanTop + 12, 6, glitterX, oceanTop + 28, w * 0.28);
    gl.addColorStop(0, 'rgba(255, 250, 226, 0.42)');
    gl.addColorStop(0.45, 'rgba(168, 228, 252, 0.18)');
    gl.addColorStop(1, 'rgba(168, 228, 252, 0)');
    ctx.fillStyle = gl;
    ctx.fillRect(0, oceanTop, w, oceanH);
    ctx.restore();
  }

  function drawArmoredEnemyOperator(w, h, horizon) {
    if (!combat.enemy.alive) return;
    const ex = w * 0.501;
    const ey = horizon + h * 0.088;
    const sc = Math.min(w, h) / 760;

    ctx.save();
    ctx.translate(ex, ey);

    // Directional ground/parapet contact shadow
    ctx.fillStyle = 'rgba(24, 40, 62, 0.36)';
    ctx.beginPath();
    ctx.ellipse(8 * sc, 2 * sc, 24 * sc, 6 * sc, 0, 0, Math.PI * 2);
    ctx.fill();

    // Tactical plate carrier torso (matte charcoal-olive with armored front plate)
    ctx.fillStyle = '#2d353a';
    roundRectPath(ctx, -18 * sc, -48 * sc, 36 * sc, 50 * sc, 7 * sc);
    ctx.fill();

    // Sunlit left shoulder highlight & cool shaded right flank
    ctx.fillStyle = '#475257';
    roundRectPath(ctx, -18 * sc, -48 * sc, 15 * sc, 46 * sc, 6 * sc);
    ctx.fill();

    // Armor chest plate rig + tactical mag pouches
    ctx.fillStyle = '#3e473b';
    roundRectPath(ctx, -12 * sc, -40 * sc, 24 * sc, 30 * sc, 3 * sc);
    ctx.fill();
    ctx.strokeStyle = 'rgba(218, 228, 236, 0.25)';
    ctx.lineWidth = 1;
    ctx.stroke();
    ctx.fillStyle = '#252c26';
    for (let p = -1; p <= 1; p++) {
      ctx.fillRect((p * 7.5 - 2.6) * sc, -24 * sc, 5.2 * sc, 11 * sc);
    }

    // Operator weapon silhouette across chest
    ctx.fillStyle = '#181b1f';
    ctx.fillRect(-24 * sc, -30 * sc, 44 * sc, 5.5 * sc);
    ctx.fillStyle = '#3b4249';
    ctx.fillRect(-16 * sc, -30 * sc, 18 * sc, 2 * sc);

    // Ballistic helmet + tactical headset + dark amber goggles
    ctx.fillStyle = '#4c5446';
    ctx.beginPath();
    ctx.arc(0, -60 * sc, 11.5 * sc, Math.PI, 0);
    ctx.lineTo(11.5 * sc, -54 * sc);
    ctx.lineTo(-11.5 * sc, -54 * sc);
    ctx.closePath();
    ctx.fill();
    // Sunlit helmet rim
    ctx.fillStyle = '#6f7965';
    ctx.beginPath();
    ctx.arc(-3 * sc, -62 * sc, 6.5 * sc, Math.PI * 1.05, Math.PI * 1.85);
    ctx.fill();

    // Face / balaclava + visor
    ctx.fillStyle = '#23262a';
    roundRectPath(ctx, -8 * sc, -55 * sc, 16 * sc, 11 * sc, 4 * sc);
    ctx.fill();
    ctx.fillStyle = '#a86f2c';
    ctx.fillRect(-6 * sc, -54 * sc, 12 * sc, 3.6 * sc);

    // Hit flash highlight when struck
    if (combat.enemy.hitFlash > 0.05) {
      ctx.fillStyle =
        combat.enemy.armor > 0
          ? `rgba(74, 206, 255, ${0.42 * combat.enemy.hitFlash})`
          : `rgba(255, 240, 210, ${0.42 * combat.enemy.hitFlash})`;
      roundRectPath(ctx, -19 * sc, -71 * sc, 38 * sc, 72 * sc, 8 * sc);
      ctx.fill();
    }

    // Overhead compact Armor + HP bar when enemy is engaged/damaged
    if (combat.enemy.armor < combat.enemy.maxArmor || combat.enemy.hp < combat.enemy.maxHp) {
      const bw = 46 * sc;
      const bx = -bw * 0.5;
      const by = -86 * sc;
      ctx.fillStyle = 'rgba(12, 16, 22, 0.72)';
      roundRectPath(ctx, bx - 3, by - 3, bw + 6, 13 * sc, 3);
      ctx.fill();
      // Armor (cyan)
      ctx.fillStyle = 'rgba(255,255,255,0.16)';
      ctx.fillRect(bx, by, bw, 3.2 * sc);
      ctx.fillStyle = '#38c8ff';
      ctx.fillRect(bx, by, bw * clamp(combat.enemy.armor / combat.enemy.maxArmor, 0, 1), 3.2 * sc);
      // Flesh HP (red-white)
      ctx.fillStyle = 'rgba(255,255,255,0.16)';
      ctx.fillRect(bx, by + 4.8 * sc, bw, 3.2 * sc);
      ctx.fillStyle = '#ff4b42';
      ctx.fillRect(bx, by + 4.8 * sc, bw * clamp(combat.enemy.hp / combat.enemy.maxHp, 0, 1), 3.2 * sc);
    }

    ctx.restore();
  }

  function drawWorldImpactsAndTracers(w, h) {
    // 1) Fast, thin incandescent bullet tracers with HDR bloom halo
    ctx.save();
    for (const tr of combat.tracers) {
      const t = clamp(tr.life / tr.maxLife, 0, 1);
      const x0 = tr.x0 * w;
      const y0 = tr.y0 * h;
      const x1 = tr.x1 * w;
      const y1 = tr.y1 * h;
      // Trail stretches quickly from barrel toward impact
      const head = clamp(1 - t * 0.72, 0.28, 1);
      const tail = clamp(head - 0.55, 0, 0.75);
      const sx = x0 + (x1 - x0) * tail;
      const sy = y0 + (y1 - y0) * tail;
      const ex = x0 + (x1 - x0) * head;
      const ey = y0 + (y1 - y0) * head;

      // Outer golden-orange bloom
      ctx.strokeStyle = `rgba(255, 178, 56, ${0.58 * t})`;
      ctx.lineWidth = 4.2;
      ctx.lineCap = 'round';
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(ex, ey);
      ctx.stroke();

      // Razor-thin incandescent white-yellow core
      ctx.strokeStyle = `rgba(255, 252, 232, ${0.96 * t})`;
      ctx.lineWidth = 1.6;
      ctx.beginPath();
      ctx.moveTo(sx, sy);
      ctx.lineTo(ex, ey);
      ctx.stroke();
    }
    ctx.restore();

    // 2) Surface-specific impacts: concrete dust, metal sparks, wood chips, enemy mist/armor shards
    ctx.save();
    for (const imp of combat.impacts) {
      const p = 1 - clamp(imp.life / imp.maxLife, 0, 1);
      const alpha = clamp(imp.life / imp.maxLife, 0, 1);
      const ix = imp.x * w;
      const iy = imp.y * h;

      if (imp.surface === 'metal') {
        // Hot radial metal ricochet sparks
        const flashR = (12 + p * 8) * alpha;
        const sg = ctx.createRadialGradient(ix, iy, 1, ix, iy, Math.max(2, flashR));
        sg.addColorStop(0, `rgba(255, 250, 215, ${0.95 * alpha})`);
        sg.addColorStop(0.5, `rgba(255, 168, 42, ${0.65 * alpha})`);
        sg.addColorStop(1, 'rgba(255, 120, 20, 0)');
        ctx.fillStyle = sg;
        ctx.beginPath();
        ctx.arc(ix, iy, Math.max(2, flashR), 0, Math.PI * 2);
        ctx.fill();

        ctx.strokeStyle = `rgba(255, 224, 130, ${0.92 * alpha})`;
        ctx.lineWidth = 1.5;
        for (let k = 0; k < 9; k++) {
          const ang = imp.seed + k * 0.72;
          const dist0 = 4 + p * 18;
          const dist1 = 10 + p * 34;
          ctx.beginPath();
          ctx.moveTo(ix + Math.cos(ang) * dist0, iy + Math.sin(ang) * dist0 + p * 6);
          ctx.lineTo(ix + Math.cos(ang) * dist1, iy + Math.sin(ang) * dist1 + p * 14);
          ctx.stroke();
        }
      } else if (imp.surface === 'armor_break') {
        // Electric cyan armor shards burst
        ctx.fillStyle = `rgba(74, 208, 255, ${0.92 * alpha})`;
        for (let k = 0; k < 8; k++) {
          const ang = imp.seed + k * 0.82;
          const r = 6 + p * 32;
          ctx.save();
          ctx.translate(ix + Math.cos(ang) * r, iy + Math.sin(ang) * r + p * 10);
          ctx.rotate(ang + p * 4);
          ctx.fillRect(-3.5, -1.8, 7, 3.6);
          ctx.restore();
        }
      } else if (imp.surface === 'enemy') {
        // Subtle crimson hit mist
        const mg = ctx.createRadialGradient(ix, iy, 2, ix, iy, 12 + p * 18);
        mg.addColorStop(0, `rgba(175, 28, 26, ${0.52 * alpha})`);
        mg.addColorStop(1, 'rgba(130, 18, 18, 0)');
        ctx.fillStyle = mg;
        ctx.beginPath();
        ctx.arc(ix, iy, 12 + p * 18, 0, Math.PI * 2);
        ctx.fill();
      } else if (imp.surface === 'wood') {
        // Warm wooden splinters + sawdust puff
        const wg = ctx.createRadialGradient(ix, iy, 2, ix, iy, 10 + p * 18);
        wg.addColorStop(0, `rgba(196, 158, 108, ${0.55 * alpha})`);
        wg.addColorStop(1, 'rgba(165, 128, 86, 0)');
        ctx.fillStyle = wg;
        ctx.beginPath();
        ctx.arc(ix, iy, 10 + p * 18, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillStyle = `rgba(145, 98, 52, ${0.9 * alpha})`;
        for (let k = 0; k < 6; k++) {
          const ang = imp.seed + k * 1.05;
          const r = 4 + p * 22;
          ctx.fillRect(ix + Math.cos(ang) * r, iy + Math.sin(ang) * r + p * 8, 4.5, 2);
        }
      } else {
        // Concrete/dirt dust puff + flying concrete grit
        const dg = ctx.createRadialGradient(ix, iy, 2, ix, iy, 12 + p * 26);
        dg.addColorStop(0, `rgba(218, 212, 198, ${0.65 * alpha})`);
        dg.addColorStop(0.55, `rgba(182, 178, 168, ${0.36 * alpha})`);
        dg.addColorStop(1, 'rgba(170, 166, 156, 0)');
        ctx.fillStyle = dg;
        ctx.beginPath();
        ctx.arc(ix, iy, 12 + p * 26, 0, Math.PI * 2);
        ctx.fill();
      }
    }
    ctx.restore();
  }

  function drawViewmodelAndMuzzleVfx(w, h) {
    const activeWpn = combat.weapons[combat.activeSlot];
    const ads = combat.adsBlend;
    const tac = combat.tacSprintBlend;
    const reloadT = combat.reloading ? clamp(combat.reloadTimer / Math.max(0.1, combat.reloadDuration), 0, 1) : 0;
    const reloadDip = combat.reloading ? Math.sin(reloadT * Math.PI) * h * 0.14 : 0;

    // Weapon bob + sway + punchy recoil kick (vertical pitch + horizontal jitter + backward kick into camera)
    const bobX = Math.cos(combat.bobPhase) * (4.5 + tac * 7.0) * (1 - ads * 0.78);
    const bobY = Math.abs(Math.sin(combat.bobPhase)) * (5.5 + tac * 8.5) * (1 - ads * 0.78);
    const swayX = combat.swayX * (1 - ads * 0.72);
    const swayY = combat.swayY * (1 - ads * 0.72);
    const kickBackScale = 1 + combat.recoilBack * 0.048;
    const kickY = combat.recoilPitch * 14 + combat.recoilBack * 12;
    const kickX = combat.recoilYaw * 15;
    const crouchY = combat.crouched ? 12 : 0;
    const inspectRot = combat.inspectTimer > 0 ? Math.sin(combat.inspectTimer * 4.4) * 0.24 : 0;

    // 1) Spinning brass shell casings (in front of world, behind close stock)
    ctx.save();
    for (const sh of combat.shells) {
      const a = clamp(sh.life / sh.maxLife, 0, 1);
      ctx.save();
      ctx.translate(sh.x * w, sh.y * h);
      ctx.rotate(sh.angle);
      ctx.globalAlpha = a;
      ctx.fillStyle = '#d4a644';
      roundRectPath(ctx, -6, -2.4, 12, 4.8, 1.4);
      ctx.fill();
      ctx.fillStyle = '#fff1b3';
      ctx.fillRect(-4, -1.8, 8, 1.4);
      ctx.restore();
    }
    ctx.restore();

    // 2) Light dissipating barrel smoke drifting laterally (keeps sightline clear)
    ctx.save();
    for (const sm of combat.smoke) {
      const a = clamp(sm.life / sm.maxLife, 0, 1);
      const sx = sm.x * w;
      const sy = sm.y * h;
      const g = ctx.createRadialGradient(sx, sy, 2, sx, sy, sm.size);
      g.addColorStop(0, `rgba(222, 232, 240, ${0.22 * a})`);
      g.addColorStop(0.6, `rgba(188, 200, 212, ${0.10 * a})`);
      g.addColorStop(1, 'rgba(170, 185, 200, 0)');
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.arc(sx, sy, sm.size, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();

    // 3) First-Person Weapon Viewmodel + Warm-Shaded Tactical Hands/Sleeves
    ctx.save();
    const baseX = w * (0.635 - ads * 0.135 - tac * 0.055) + bobX + swayX + kickX;
    const baseY = h * (0.725 - ads * 0.085 + tac * 0.03) + bobY + swayY + kickY + crouchY + reloadDip;
    ctx.translate(baseX, baseY);
    ctx.scale(kickBackScale * (1 + ads * 0.14), kickBackScale * (1 + ads * 0.14));
    ctx.rotate(-tac * 0.42 + inspectRot - combat.recoilPitch * 0.035 + combat.recoilYaw * 0.025);

    const muzzleX = -w * 0.048;
    const muzzleY = -h * 0.215;

    // 1–2 frame intense orange-yellow radial/cone muzzle flash + dynamic barrel point light
    if (combat.muzzleFlash > 0.06) {
      const f = combat.muzzleFlash;
      ctx.save();
      ctx.translate(muzzleX, muzzleY);
      // Radial outer orange-yellow flash glow
      const mg = ctx.createRadialGradient(0, 0, 4, 0, 0, 118 * f);
      mg.addColorStop(0.0, `rgba(255, 254, 230, ${0.98 * f})`);
      mg.addColorStop(0.28, `rgba(255, 205, 84, ${0.86 * f})`);
      mg.addColorStop(0.62, `rgba(255, 128, 28, ${0.42 * f})`);
      mg.addColorStop(1.0, 'rgba(255, 90, 10, 0)');
      ctx.fillStyle = mg;
      ctx.beginPath();
      ctx.arc(0, 0, 118 * f, 0, Math.PI * 2);
      ctx.fill();

      // Sharp star/cone muzzle brake prongs (directional Warzone flash silhouette)
      ctx.fillStyle = `rgba(255, 245, 198, ${0.94 * f})`;
      const prongs = 6;
      for (let i = 0; i < prongs; i++) {
        const ang = (i / prongs) * Math.PI * 2 + 0.35;
        const len = (i % 2 === 0 ? 78 : 54) * f;
        ctx.beginPath();
        ctx.moveTo(0, 0);
        ctx.lineTo(Math.cos(ang - 0.12) * 14 * f, Math.sin(ang - 0.12) * 14 * f);
        ctx.lineTo(Math.cos(ang) * len, Math.sin(ang) * len);
        ctx.lineTo(Math.cos(ang + 0.12) * 14 * f, Math.sin(ang + 0.12) * 14 * f);
        ctx.closePath();
        ctx.fill();
      }
      ctx.restore();
    }

    // Left warm-shaded tactical sleeve + skin wrist + articulated matte tactical glove
    const lightTint = combat.muzzleLight;
    const sleeveGrad = ctx.createLinearGradient(-w * 0.17, -h * 0.08, -w * 0.04, h * 0.26);
    sleeveGrad.addColorStop(0.0, '#786c54'); // Sunlit warm khaki-olive fabric
    sleeveGrad.addColorStop(0.5, '#544c3d');
    sleeveGrad.addColorStop(1.0, '#322f28');
    ctx.fillStyle = sleeveGrad;
    ctx.beginPath();
    ctx.moveTo(-w * 0.165, h * 0.30);
    ctx.quadraticCurveTo(-w * 0.145, h * 0.02, -w * 0.082, -h * 0.055);
    ctx.lineTo(-w * 0.032, -h * 0.005);
    ctx.quadraticCurveTo(-w * 0.052, h * 0.14, -w * 0.068, h * 0.30);
    ctx.closePath();
    ctx.fill();
    // Subtle rolled-cuff fabric creases
    ctx.strokeStyle = 'rgba(232, 212, 178, 0.36)';
    ctx.lineWidth = 2;
    ctx.beginPath();
    ctx.moveTo(-w * 0.135, h * 0.09);
    ctx.quadraticCurveTo(-w * 0.10, h * 0.06, -w * 0.055, h * 0.085);
    ctx.moveTo(-w * 0.125, h * 0.02);
    ctx.quadraticCurveTo(-w * 0.09, -h * 0.01, -w * 0.045, h * 0.02);
    ctx.stroke();

    // Warm-shaded forearm skin cuff & tactical watch band
    ctx.fillStyle = '#bc8a67';
    ctx.beginPath();
    ctx.ellipse(-w * 0.072, -h * 0.038, w * 0.024, h * 0.020, -0.45, 0, Math.PI * 2);
    ctx.fill();
    // Matte charcoal-tan tactical glove wrapping handguard with carbon knuckle ridge
    ctx.fillStyle = '#2a2d31';
    roundRectPath(ctx, -w * 0.084, -h * 0.102, w * 0.058, h * 0.072, 10);
    ctx.fill();
    ctx.fillStyle = '#484e55';
    roundRectPath(ctx, -w * 0.080, -h * 0.095, w * 0.038, h * 0.019, 5);
    ctx.fill();
    ctx.fillStyle = '#202226';
    roundRectPath(ctx, -w * 0.064, -h * 0.118, w * 0.018, h * 0.036, 4); // C-clamp thumb
    ctx.fill();

    // Weapon body tailored to active weapon archetype (Matte Polymer + Brushed Gunmetal + Metallic Bolt/Slide)
    if (activeWpn.kind === 'pistol') {
      // COR-45 Tactical Pistol with reciprocating brushed-steel top slide blowback
      const slideBack = combat.slideBlowback * 26;
      ctx.fillStyle = '#24282e';
      roundRectPath(ctx, -w * 0.042, -h * 0.145, w * 0.084, h * 0.25, 8);
      ctx.fill();
      const slideGrad = ctx.createLinearGradient(-w * 0.044, -h * 0.19, w * 0.044, -h * 0.12);
      slideGrad.addColorStop(0, '#6a7480');
      slideGrad.addColorStop(0.5, '#3a4149');
      slideGrad.addColorStop(1, '#1b1f25');
      ctx.fillStyle = slideGrad;
      roundRectPath(ctx, -w * 0.044, -h * 0.185 + slideBack * 0.45, w * 0.088, h * 0.105, 6);
      ctx.fill();
      if (slideBack > 2) {
        ctx.fillStyle = '#cfd7df';
        ctx.fillRect(-w * 0.022, -h * 0.178, w * 0.044, h * 0.032);
      }
      ctx.fillStyle = '#191d22';
      roundRectPath(ctx, -w * 0.030, -h * 0.242 + slideBack * 0.45, w * 0.060, h * 0.064, 8);
      ctx.fill();
      ctx.fillStyle = 'rgba(42, 74, 88, 0.34)';
      roundRectPath(ctx, -w * 0.022, -h * 0.233 + slideBack * 0.45, w * 0.044, h * 0.044, 5);
      ctx.fill();
      ctx.fillStyle = 'rgba(255, 62, 52, 0.36)';
      ctx.beginPath();
      ctx.arc(0, -h * 0.212 + slideBack * 0.45, 7, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#ff3b30';
      ctx.beginPath();
      ctx.arc(0, -h * 0.212 + slideBack * 0.45, 2.3, 0, Math.PI * 2);
      ctx.fill();
    } else {
      // Sculpted First-Person Tactical Rifle / SMG / Sniper
      // 1) Tapered steel barrel + flash hider + slim M-LOK vented handguard extending forward
      ctx.fillStyle = '#252a30';
      ctx.beginPath();
      ctx.moveTo(-w * 0.056, -h * 0.220);
      ctx.lineTo(-w * 0.034, -h * 0.220);
      ctx.lineTo(-w * 0.022, -h * 0.145);
      ctx.lineTo(-w * 0.062, -h * 0.145);
      ctx.closePath();
      ctx.fill();
      // M-LOK handguard sunlit top bevel & cooling vents
      ctx.fillStyle = '#4f5864';
      ctx.beginPath();
      ctx.moveTo(-w * 0.054, -h * 0.205);
      ctx.lineTo(-w * 0.038, -h * 0.205);
      ctx.lineTo(-w * 0.030, -h * 0.142);
      ctx.lineTo(-w * 0.058, -h * 0.142);
      ctx.closePath();
      ctx.fill();
      // Side PEQ-15 tactical laser unit (tan-olive accent)
      ctx.fillStyle = '#6c634f';
      roundRectPath(ctx, -w * 0.068, -h * 0.172, w * 0.026, h * 0.034, 3);
      ctx.fill();
      ctx.fillStyle = '#2b2822';
      ctx.fillRect(-w * 0.064, -h * 0.168, w * 0.008, h * 0.010);

      // 2) Tapered upper & lower receiver + stock/cheek rest (sleek authentic angle, never chunky)
      const upperGrad = ctx.createLinearGradient(-w * 0.06, -h * 0.16, w * 0.11, h * 0.24);
      upperGrad.addColorStop(0.0, activeWpn.kind === 'sniper' ? '#5e4c3c' : '#434b56');
      upperGrad.addColorStop(0.32, activeWpn.kind === 'sniper' ? '#42362c' : '#2a3038');
      upperGrad.addColorStop(0.70, '#1a1e24');
      upperGrad.addColorStop(1.0, '#101318');
      ctx.fillStyle = upperGrad;
      ctx.beginPath();
      ctx.moveTo(-w * 0.060, -h * 0.148);
      ctx.lineTo(w * 0.032, -h * 0.132);
      ctx.lineTo(w * 0.145, h * 0.285);
      ctx.lineTo(w * 0.022, h * 0.285);
      ctx.lineTo(-w * 0.056, h * 0.015);
      ctx.closePath();
      ctx.fill();

      // Matte polymer lower receiver & pistol grip shadow contour
      ctx.fillStyle = '#181c22';
      ctx.beginPath();
      ctx.moveTo(-w * 0.056, -h * 0.045);
      ctx.lineTo(w * 0.042, -h * 0.020);
      ctx.lineTo(w * 0.092, h * 0.285);
      ctx.lineTo(w * 0.010, h * 0.285);
      ctx.closePath();
      ctx.fill();

      // Brushed gunmetal upper receiver chamfer & Picatinny rail ridge
      ctx.fillStyle = '#6c7785';
      ctx.beginPath();
      ctx.moveTo(-w * 0.056, -h * 0.146);
      ctx.lineTo(w * 0.030, -h * 0.130);
      ctx.lineTo(w * 0.024, -h * 0.118);
      ctx.lineTo(-w * 0.058, -h * 0.134);
      ctx.closePath();
      ctx.fill();
      // Crisp Picatinny rail notches along top ridge
      ctx.fillStyle = '#20252c';
      for (let i = 0; i < 6; i++) {
        ctx.fillRect(-w * 0.048 + i * w * 0.012, -h * 0.142 + i * h * 0.0022, w * 0.005, h * 0.008);
      }

      // Recessed Ejection Port + Brushed Steel Reciprocating Bolt Carrier (or Sniper Bolt Action)
      const boltShift = activeWpn.kind === 'sniper' ? Math.sin(combat.boltCycle * Math.PI) * 26 : combat.slideBlowback * 14;
      ctx.save();
      ctx.translate(w * 0.028, -h * 0.062);
      ctx.rotate(0.42);
      // Dark recessed ejection port cutout
      ctx.fillStyle = '#0e1116';
      roundRectPath(ctx, -w * 0.014, -h * 0.036, w * 0.028, h * 0.072, 3);
      ctx.fill();
      // Chamfered brushed metallic bolt carrier inside port
      const boltGrad = ctx.createLinearGradient(-w * 0.012, 0, w * 0.012, 0);
      boltGrad.addColorStop(0, '#d8e0e8');
      boltGrad.addColorStop(0.55, '#9aa5b2');
      boltGrad.addColorStop(1, '#58626e');
      ctx.fillStyle = boltGrad;
      roundRectPath(ctx, -w * 0.011, -h * 0.030 + boltShift * 0.45, w * 0.022, h * 0.050, 2);
      ctx.fill();
      ctx.restore();

      if (activeWpn.kind === 'sniper') {
        const boltLift = Math.sin(combat.boltCycle * Math.PI) * 22;
        ctx.strokeStyle = '#d4dce6';
        ctx.lineWidth = 4;
        ctx.beginPath();
        ctx.moveTo(w * 0.038, -h * 0.055 + boltShift * 0.4);
        ctx.lineTo(w * 0.082, -h * 0.040 - boltLift + boltShift * 0.4);
        ctx.stroke();
        ctx.fillStyle = '#e5ecf4';
        ctx.beginPath();
        ctx.arc(w * 0.084, -h * 0.040 - boltLift + boltShift * 0.4, 5.5, 0, Math.PI * 2);
        ctx.fill();
      }

      // Charging handle T-latch + receiver pins
      ctx.fillStyle = '#48515c';
      roundRectPath(ctx, -w * 0.006, -h * 0.078, w * 0.026, h * 0.014, 3);
      ctx.fill();
      ctx.fillStyle = '#75808e';
      ctx.beginPath();
      ctx.arc(w * 0.016, h * 0.015, 3, 0, Math.PI * 2);
      ctx.arc(w * 0.044, h * 0.095, 3, 0, Math.PI * 2);
      ctx.fill();

      // EOTech / Reflex Optic housing with anti-reflective tinted glass & crisp red-dot bloom
      const sightX = -w * 0.046;
      const sightY = -h * 0.252;
      const sightW = w * 0.084;
      const sightH = h * 0.114;
      // Riser mount base clamping onto rail
      ctx.fillStyle = '#1b2026';
      ctx.fillRect(sightX + sightW * 0.14, sightY + sightH - 4, sightW * 0.72, 16);
      // Hood outer shell
      const hoodGrad = ctx.createLinearGradient(sightX, sightY, sightX + sightW, sightY + sightH);
      hoodGrad.addColorStop(0, '#444c56');
      hoodGrad.addColorStop(0.45, '#20252c');
      hoodGrad.addColorStop(1, '#12151a');
      ctx.fillStyle = hoodGrad;
      roundRectPath(ctx, sightX, sightY, sightW, sightH, 11);
      ctx.fill();
      ctx.strokeStyle = 'rgba(220, 232, 245, 0.30)';
      ctx.lineWidth = 1.4;
      ctx.stroke();

      // Anti-reflective optic glass lens with subtle sky reflection diagonal
      const glassX = sightX + sightW * 0.15;
      const glassY = sightY + sightH * 0.14;
      const glassW = sightW * 0.70;
      const glassH = sightH * 0.64;
      const glassGrad = ctx.createLinearGradient(glassX, glassY, glassX + glassW, glassY + glassH);
      glassGrad.addColorStop(0, 'rgba(110, 182, 230, 0.28)');
      glassGrad.addColorStop(0.5, 'rgba(48, 86, 112, 0.18)');
      glassGrad.addColorStop(1, 'rgba(18, 32, 46, 0.28)');
      ctx.fillStyle = glassGrad;
      roundRectPath(ctx, glassX, glassY, glassW, glassH, 5);
      ctx.fill();

      // Illuminated Crimson Red-Dot / Holo Reticle with subtle HDR bloom
      const rcx = glassX + glassW * 0.50;
      const rcy = glassY + glassH * 0.50;
      const glow = ctx.createRadialGradient(rcx, rcy, 1, rcx, rcy, 16);
      glow.addColorStop(0, 'rgba(255, 76, 62, 0.55)');
      glow.addColorStop(1, 'rgba(255, 42, 36, 0)');
      ctx.fillStyle = glow;
      ctx.beginPath();
      ctx.arc(rcx, rcy, 16, 0, Math.PI * 2);
      ctx.fill();

      ctx.strokeStyle = 'rgba(255, 68, 56, 0.94)';
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.arc(rcx, rcy, activeWpn.kind === 'sniper' ? 11 : 7.5, 0, Math.PI * 2);
      ctx.stroke();
      ctx.fillStyle = '#ff4b40';
      ctx.beginPath();
      ctx.arc(rcx, rcy, 2.2, 0, Math.PI * 2);
      ctx.fill();
    }

    // Dynamic 1–2 frame orange-yellow muzzle point light rim cast across receiver & glove
    if (lightTint > 0.04) {
      const pl = ctx.createRadialGradient(muzzleX, muzzleY + h * 0.06, 6, muzzleX + w * 0.03, muzzleY + h * 0.14, w * 0.24);
      pl.addColorStop(0, `rgba(255, 198, 92, ${0.42 * lightTint})`);
      pl.addColorStop(0.55, `rgba(255, 136, 42, ${0.18 * lightTint})`);
      pl.addColorStop(1, 'rgba(255, 110, 20, 0)');
      ctx.fillStyle = pl;
      ctx.fillRect(-w * 0.20, -h * 0.28, w * 0.45, h * 0.56);
    }

    ctx.restore();
  }

  function drawReticleHitmarkerAndXp(w, h) {
    const cx = w * combat.aimX;
    const cy = h * combat.aimY;

    // 1) Crisp tactical hip-fire crosshair (fades smoothly into red-dot during ADS)
    const hipAlpha = clamp(1 - combat.adsBlend * 0.85, 0, 1);
    if (hipAlpha > 0.05 && mode === 'playing') {
      const gap = 8 + combat.recoilPitch * 7 + combat.tacSprintBlend * 12;
      const len = 8;
      ctx.save();
      ctx.globalAlpha = hipAlpha * 0.86;
      ctx.strokeStyle = 'rgba(12, 16, 22, 0.65)';
      ctx.lineWidth = 3.2;
      for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
        ctx.beginPath();
        ctx.moveTo(cx + dx * gap, cy + dy * gap);
        ctx.lineTo(cx + dx * (gap + len), cy + dy * (gap + len));
        ctx.stroke();
      }
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = 1.6;
      for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
        ctx.beginPath();
        ctx.moveTo(cx + dx * gap, cy + dy * gap);
        ctx.lineTo(cx + dx * (gap + len), cy + dy * (gap + len));
        ctx.stroke();
      }
      // Subtle center dot
      ctx.fillStyle = '#ffffff';
      ctx.beginPath();
      ctx.arc(cx, cy, 1.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
    }

    // 2) Crisp X-Shaped Hitmarker (White Flesh | Blue + Shattered Shield Armor Break | Red Elimination)
    if (combat.hitmarker.active && combat.hitmarker.timer > 0) {
      const a = clamp(combat.hitmarker.timer / Math.max(0.05, combat.hitmarker.duration), 0, 1);
      const isElim = combat.hitmarker.type === 'elimination';
      const isBreak = combat.hitmarker.type === 'armor_break';
      const hmColor = isElim ? '#ff3b34' : isBreak ? '#38c8ff' : '#ffffff';
      const inner = 6;
      const outer = isElim ? 19 : isBreak ? 17 : 14;

      ctx.save();
      ctx.globalAlpha = a;
      ctx.lineCap = 'round';
      // Dark outline for high-contrast readability against bright coastal sky
      ctx.strokeStyle = 'rgba(10, 14, 20, 0.72)';
      ctx.lineWidth = isElim ? 5.2 : 4.2;
      for (const [sx, sy] of [[1, 1], [-1, 1], [1, -1], [-1, -1]]) {
        ctx.beginPath();
        ctx.moveTo(cx + sx * inner, cy + sy * inner);
        ctx.lineTo(cx + sx * outer, cy + sy * outer);
        ctx.stroke();
      }
      ctx.strokeStyle = hmColor;
      ctx.lineWidth = isElim ? 3.0 : 2.2;
      for (const [sx, sy] of [[1, 1], [-1, 1], [1, -1], [-1, -1]]) {
        ctx.beginPath();
        ctx.moveTo(cx + sx * inner, cy + sy * inner);
        ctx.lineTo(cx + sx * outer, cy + sy * outer);
        ctx.stroke();
      }
      // Elimination outer double-tick marks
      if (isElim) {
        ctx.lineWidth = 2.0;
        for (const [sx, sy] of [[1, 1], [-1, 1], [1, -1], [-1, -1]]) {
          ctx.beginPath();
          ctx.moveTo(cx + sx * (outer + 4), cy + sy * (outer + 4));
          ctx.lineTo(cx + sx * (outer + 9), cy + sy * (outer + 9));
          ctx.stroke();
        }
      }
      // Shattered Blue Shield icon beside crosshair on Armor Break
      if (isBreak) {
        const sx = cx + 28;
        const sy = cy - 2;
        ctx.save();
        ctx.translate(sx, sy);
        ctx.fillStyle = 'rgba(56, 200, 255, 0.92)';
        ctx.strokeStyle = '#091824';
        ctx.lineWidth = 1.6;
        // Left cracked half of shield
        ctx.beginPath();
        ctx.moveTo(-10, -10);
        ctx.lineTo(-1, -12);
        ctx.lineTo(-3, -2);
        ctx.lineTo(0, 4);
        ctx.lineTo(-3, 12);
        ctx.lineTo(-10, 4);
        ctx.closePath();
        ctx.fill();
        ctx.stroke();
        // Right cracked half of shield (slightly offset outward to read as shattered!)
        ctx.beginPath();
        ctx.moveTo(3, -12);
        ctx.lineTo(12, -9);
        ctx.lineTo(11, 5);
        ctx.lineTo(3, 12);
        ctx.lineTo(4, 3);
        ctx.lineTo(1, -3);
        ctx.closePath();
        ctx.fill();
        ctx.stroke();
        ctx.restore();
      }
      ctx.restore();
    }

    // 3) Rising Floating Yellow XP Text (`+50 ARMOR BREAK`, `+100 ELIMINATION`, `+25 HEADSHOT`)
    if (combat.xpPopups.length > 0) {
      ctx.save();
      ctx.textAlign = 'left';
      ctx.textBaseline = 'middle';
      ctx.font = '800 14px system-ui, sans-serif';
      combat.xpPopups.forEach((xp, idx) => {
        const p = 1 - clamp(xp.timer / xp.duration, 0, 1);
        const alpha = clamp(xp.timer / 0.35, 0, 1);
        const px = cx + 34;
        const py = cy + 16 + idx * 20 - p * 26;
        ctx.globalAlpha = alpha;
        ctx.fillStyle = 'rgba(10, 14, 18, 0.80)';
        ctx.fillText(xp.text, px + 1.5, py + 1.5);
        ctx.fillStyle = '#ffd53d';
        ctx.fillText(xp.text, px, py);
      });
      ctx.restore();
    }
  }

  function drawBackdrop(w, h) {
    const shakeX = combat.cameraShake > 0.02 ? Math.sin(combat.time * 74) * combat.cameraShake * 4.5 : 0;
    const shakeY = combat.cameraShake > 0.02 ? Math.cos(combat.time * 63) * combat.cameraShake * 3.8 : 0;
    const fovScale = 1 + combat.adsBlend * 0.075 - combat.fovPunch * 0.008;
    const horizon = h * 0.44 + combat.jumpOffset * 18 - combat.recoilPitch * 7;

    ctx.save();
    // Apply subtle ADS zoom + per-shot FOV punch + camera shake to the world layer
    ctx.translate(w * 0.5 + shakeX, h * 0.5 + shakeY);
    ctx.scale(fovScale, fovScale);
    ctx.translate(-w * 0.5, -h * 0.5);

    // 1) Vibrant Coastal Midday Azure Sky
    const sky = ctx.createLinearGradient(0, 0, 0, horizon + h * 0.08);
    sky.addColorStop(0.0, '#1e6ec0');
    sky.addColorStop(0.36, '#4ca3e6');
    sky.addColorStop(0.76, '#9cd4f5');
    sky.addColorStop(1.0, '#d8eefc');
    ctx.fillStyle = sky;
    ctx.fillRect(0, 0, w, horizon + h * 0.08);

    // Bright Midday Coastal Sun + Subtle Bloom Halo
    const sunX = w * 0.23;
    const sunY = h * 0.135;
    const sunBloom = ctx.createRadialGradient(sunX, sunY, 6, sunX, sunY, w * 0.22);
    sunBloom.addColorStop(0.0, 'rgba(255, 254, 240, 0.98)');
    sunBloom.addColorStop(0.08, 'rgba(255, 244, 200, 0.72)');
    sunBloom.addColorStop(0.32, 'rgba(255, 236, 180, 0.20)');
    sunBloom.addColorStop(1.0, 'rgba(255, 236, 180, 0)');
    ctx.fillStyle = sunBloom;
    ctx.fillRect(0, 0, w, horizon + h * 0.1);

    // Soft Sunlit Cumulus Clouds drifting across coastal sky
    const drift = Math.sin(combat.time * 0.12) * 14;
    drawCumulusCloud(w * 0.14, h * 0.20, 1.05, drift);
    drawCumulusCloud(w * 0.39, h * 0.16, 1.25, -drift * 0.8);
    drawCumulusCloud(w * 0.64, h * 0.22, 1.15, drift * 0.6);
    drawCumulusCloud(w * 0.87, h * 0.17, 0.95, -drift * 0.5);

    // Distant Rebirth Island coastal headland & lighthouse silhouette in coastal sea haze
    ctx.fillStyle = '#89aec7';
    ctx.beginPath();
    ctx.moveTo(0, horizon + 2);
    ctx.lineTo(w * 0.10, horizon - h * 0.055);
    ctx.lineTo(w * 0.24, horizon - h * 0.082);
    ctx.lineTo(w * 0.38, horizon - h * 0.048);
    ctx.lineTo(w * 0.52, horizon - h * 0.025);
    ctx.lineTo(w * 0.62, horizon + 2);
    ctx.closePath();
    ctx.fill();

    // Subtle coastal sea-mist haze band along far water/structures
    const haze = ctx.createLinearGradient(0, horizon - h * 0.07, 0, horizon + h * 0.03);
    haze.addColorStop(0, 'rgba(216, 238, 252, 0)');
    haze.addColorStop(0.75, 'rgba(214, 236, 250, 0.52)');
    haze.addColorStop(1, 'rgba(202, 228, 246, 0.18)');
    ctx.fillStyle = haze;
    ctx.fillRect(0, horizon - h * 0.07, w, h * 0.10);

    // 2) Reflective Sparkling Coastal Ocean (Right / Horizon)
    drawCoastalOcean(w, h, horizon);

    // 3) Painted Industrial Steel Watchtower & Coastal Container (Right-Center Midground)
    const tx = w * 0.615;
    const ty = horizon - h * 0.17;
    const tw = w * 0.155;
    const th = h * 0.29;
    // Cool shaded right wall + warm sunlit weathered painted industrial steel
    const steelGrad = ctx.createLinearGradient(tx, ty, tx + tw * 0.72, ty + th);
    steelGrad.addColorStop(0, '#36758c');
    steelGrad.addColorStop(0.65, '#2b6175');
    steelGrad.addColorStop(1, '#224c5c');
    ctx.fillStyle = steelGrad;
    ctx.fillRect(tx, ty, tw * 0.72, th);
    ctx.fillStyle = '#1b3f50'; // Cool azure shadow fill on right face
    ctx.fillRect(tx + tw * 0.72, ty, tw * 0.28, th);
    // Recessed coastal watchtower windows + weathered industrial yellow stripe
    ctx.fillStyle = '#132833';
    ctx.fillRect(tx + tw * 0.08, ty + th * 0.20, tw * 0.56, th * 0.13);
    ctx.fillStyle = 'rgba(130, 198, 232, 0.35)'; // Sky reflection on glass
    ctx.fillRect(tx + tw * 0.09, ty + th * 0.21, tw * 0.22, th * 0.06);
    ctx.fillStyle = '#d89f38';
    ctx.fillRect(tx, ty + th * 0.12, tw * 0.72, 6);
    ctx.fillStyle = 'rgba(255, 255, 255, 0.09)';
    for (let rx = tx + 8; rx < tx + tw * 0.70; rx += 11) {
      ctx.fillRect(rx, ty + th * 0.36, 2, th * 0.60);
    }
    // Roof guardrail, safety railing posts & comms mast
    ctx.fillStyle = '#475561';
    ctx.fillRect(tx - 4, ty - 5, tw + 8, 6);
    ctx.fillRect(tx + tw * 0.22, ty - 42, 3, 38);
    ctx.strokeStyle = '#5f6f7c';
    ctx.lineWidth = 1.5;
    ctx.strokeRect(tx, ty - 18, tw * 0.72, 13);

    // 4) Corrugated Galvanized Metal Shed (Left-Center Midground)
    const cx = w * 0.175;
    const cy = horizon - h * 0.05;
    const cw = w * 0.17;
    const ch = h * 0.16;
    ctx.fillStyle = '#8b99a3';
    ctx.fillRect(cx, cy, cw, ch);
    for (let rx = cx; rx < cx + cw; rx += 7) {
      ctx.fillStyle = 'rgba(255, 252, 245, 0.28)';
      ctx.fillRect(rx, cy, 2, ch);
      ctx.fillStyle = 'rgba(38, 60, 84, 0.28)';
      ctx.fillRect(rx + 3, cy, 2.5, ch);
    }
    // Weathered base sea-salt grime + sloped corrugated roof lip with crisp overhang shadow
    const rustBand = ctx.createLinearGradient(0, cy + ch - 18, 0, cy + ch);
    rustBand.addColorStop(0, 'rgba(92, 68, 52, 0)');
    rustBand.addColorStop(1, 'rgba(92, 68, 52, 0.42)');
    ctx.fillStyle = rustBand;
    ctx.fillRect(cx, cy + ch - 18, cw, 18);
    ctx.fillStyle = '#606d77';
    ctx.fillRect(cx - 5, cy - 6, cw + 10, 8);
    ctx.fillStyle = 'rgba(32, 54, 82, 0.36)';
    ctx.fillRect(cx, cy + 2, cw, 9);

    // 5) Olive-Drab Military Canvas Tent with catenary roof & tension guy ropes (Far Left Midground)
    ctx.fillStyle = '#5e6b45';
    ctx.beginPath();
    ctx.moveTo(0, horizon + h * 0.11);
    ctx.lineTo(w * 0.02, horizon - h * 0.045);
    ctx.quadraticCurveTo(w * 0.08, horizon - h * 0.052, w * 0.135, horizon - h * 0.072);
    ctx.lineTo(w * 0.18, horizon - h * 0.015);
    ctx.lineTo(w * 0.18, horizon + h * 0.11);
    ctx.closePath();
    ctx.fill();
    ctx.fillStyle = '#3f4b34';
    ctx.beginPath();
    ctx.moveTo(w * 0.135, horizon - h * 0.072);
    ctx.lineTo(w * 0.18, horizon - h * 0.015);
    ctx.lineTo(w * 0.18, horizon + h * 0.11);
    ctx.lineTo(w * 0.125, horizon + h * 0.11);
    ctx.closePath();
    ctx.fill();
    ctx.fillStyle = '#1b262a';
    ctx.fillRect(w * 0.058, horizon + h * 0.01, w * 0.055, h * 0.10);
    // Tent ridge guy rope
    ctx.strokeStyle = 'rgba(218, 208, 182, 0.55)';
    ctx.lineWidth = 1.2;
    ctx.beginPath();
    ctx.moveTo(w * 0.18, horizon - h * 0.015);
    ctx.lineTo(w * 0.215, horizon + h * 0.105);
    ctx.stroke();

    // 6) Weathered Concrete Courtyard Deck & Center Tactical Parapet
    const deckY = horizon + h * 0.105;
    const deckGrad = ctx.createLinearGradient(0, deckY, 0, h);
    deckGrad.addColorStop(0.0, '#c2beb2');
    deckGrad.addColorStop(0.45, '#a8a59b');
    deckGrad.addColorStop(1.0, '#85847d');
    ctx.fillStyle = deckGrad;
    ctx.fillRect(0, deckY, w, h - deckY);

    // Crisp angled midday sun cast shadows on concrete deck (cool azure shadow fill)
    ctx.fillStyle = 'rgba(46, 78, 114, 0.28)';
    ctx.beginPath();
    ctx.moveTo(w * 0.615, deckY);
    ctx.lineTo(w * 0.85, deckY);
    ctx.lineTo(w * 0.96, deckY + h * 0.12);
    ctx.lineTo(w * 0.68, deckY + h * 0.12);
    ctx.closePath();
    ctx.fill();

    // Concrete slab expansion joints & subtle surface weathering patches
    ctx.strokeStyle = 'rgba(58, 62, 66, 0.28)';
    ctx.lineWidth = 1.4;
    for (let i = -2; i <= 5; i++) {
      ctx.beginPath();
      ctx.moveTo(w * (0.14 + i * 0.15), deckY);
      ctx.lineTo(w * (-0.08 + i * 0.25), h);
      ctx.stroke();
    }
    ctx.fillStyle = 'rgba(72, 76, 80, 0.10)';
    ctx.beginPath();
    ctx.ellipse(w * 0.26, deckY + h * 0.18, w * 0.09, h * 0.026, 0.08, 0, Math.PI * 2);
    ctx.ellipse(w * 0.44, deckY + h * 0.28, w * 0.11, h * 0.032, -0.05, 0, Math.PI * 2);
    ctx.fill();

    // 7) Red-Brick Coastal Promenade Walkway (Running-bond brick courses + curb)
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(w * 0.66, deckY + h * 0.02);
    ctx.lineTo(w, deckY + h * 0.02);
    ctx.lineTo(w, h);
    ctx.lineTo(w * 0.56, h);
    ctx.closePath();
    ctx.clip();
    const brickGrad = ctx.createLinearGradient(w * 0.6, deckY, w, h);
    brickGrad.addColorStop(0, '#aa6852');
    brickGrad.addColorStop(0.55, '#915442');
    brickGrad.addColorStop(1, '#714032');
    ctx.fillStyle = brickGrad;
    ctx.fillRect(w * 0.55, deckY, w * 0.45, h - deckY);
    // Staggered running-bond brick mortar lines
    ctx.strokeStyle = 'rgba(226, 212, 194, 0.30)';
    ctx.lineWidth = 1.2;
    for (let row = 0; row < 18; row++) {
      const by = deckY + h * 0.02 + row * 22;
      ctx.beginPath();
      ctx.moveTo(w * 0.55, by);
      ctx.lineTo(w, by);
      ctx.stroke();
      const offset = (row % 2) * 26;
      for (let bx = w * 0.55 + offset; bx < w; bx += 52) {
        ctx.beginPath();
        ctx.moveTo(bx, by);
        ctx.lineTo(bx, by + 22);
        ctx.stroke();
      }
    }
    ctx.restore();
    // Sunlit concrete promenade curb stone along brick edge
    ctx.strokeStyle = '#d4cfc2';
    ctx.lineWidth = 4;
    ctx.beginPath();
    ctx.moveTo(w * 0.66, deckY + h * 0.02);
    ctx.lineTo(w * 0.56, h);
    ctx.stroke();

    // 8) Stacked Wooden Supply Crates (Mid-Left Courtyard)
    const wx = w * 0.348;
    const wy = horizon + h * 0.055;
    const ww = w * 0.095;
    const wh = h * 0.11;
    ctx.fillStyle = 'rgba(42, 70, 102, 0.34)';
    ctx.fillRect(wx + 12, wy + wh - 4, ww + 18, 12);
    ctx.fillStyle = '#a2784c';
    ctx.fillRect(wx, wy, ww, wh);
    ctx.fillStyle = '#785432';
    ctx.fillRect(wx + ww * 0.72, wy, ww * 0.28, wh);
    // Horizontal plank seams & stenciled supply stripe
    ctx.strokeStyle = 'rgba(66, 44, 22, 0.45)';
    ctx.lineWidth = 1;
    for (let py = wy + 16; py < wy + wh - 6; py += 16) {
      ctx.beginPath();
      ctx.moveTo(wx, py);
      ctx.lineTo(wx + ww, py);
      ctx.stroke();
    }
    ctx.strokeStyle = '#573b20';
    ctx.lineWidth = 2.2;
    ctx.strokeRect(wx, wy, ww, wh);
    ctx.beginPath();
    ctx.moveTo(wx, wy);
    ctx.lineTo(wx + ww * 0.72, wy + wh);
    ctx.moveTo(wx + ww * 0.72, wy);
    ctx.lineTo(wx, wy + wh);
    ctx.stroke();

    // 9) Armored Hostile Operator standing behind center coastal cover
    drawArmoredEnemyOperator(w, h, horizon);

    // 10) Center Weathered Concrete Cover Parapet (in front of enemy waist)
    ctx.fillStyle = '#9f9d94';
    ctx.fillRect(w * 0.43, horizon + h * 0.088, w * 0.18, h * 0.052);
    ctx.fillStyle = '#d3cdc0';
    ctx.fillRect(w * 0.43, horizon + h * 0.086, w * 0.18, 4);
    ctx.fillStyle = 'rgba(42, 68, 98, 0.30)';
    ctx.fillRect(w * 0.43, horizon + h * 0.125, w * 0.18, h * 0.015);

    // Right foreground weathered red-brick coastal seawall pillar
    ctx.fillStyle = '#8b513f';
    ctx.fillRect(w * 0.895, horizon + h * 0.015, w * 0.068, h * 0.30);
    ctx.fillStyle = '#65382c';
    ctx.fillRect(w * 0.895, horizon + h * 0.015, w * 0.014, h * 0.30);
    ctx.fillStyle = 'rgba(232, 218, 200, 0.28)';
    for (let y = horizon + h * 0.025; y < horizon + h * 0.31; y += 10) {
      ctx.fillRect(w * 0.895, y, w * 0.068, 1.5);
    }

    // Teammate world tags (`1` green, `3` cyan)
    ctx.font = '700 11px system-ui, sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillStyle = '#53d85d';
    ctx.beginPath();
    ctx.arc(w * 0.048, horizon + h * 0.085, 8, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#0c120d';
    ctx.fillText('1', w * 0.048, horizon + h * 0.086);

    ctx.fillStyle = '#4ac6eb';
    ctx.beginPath();
    ctx.arc(w * 0.072, horizon + h * 0.085, 8, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#091318';
    ctx.fillText('3', w * 0.072, horizon + h * 0.086);

    // World impacts & incandescent bullet tracers
    drawWorldImpactsAndTracers(w, h);

    // Light horizontal rotational motion blur streaks during fast aim sweeps (world-only!)
    if (Math.abs(combat.rotBlurX) > 0.05) {
      const mbAlpha = clamp(Math.abs(combat.rotBlurX) * 0.24, 0, 0.22);
      const streakLen = combat.rotBlurX * 52;
      ctx.save();
      ctx.strokeStyle = `rgba(225, 240, 255, ${mbAlpha})`;
      ctx.lineWidth = 2;
      for (let i = 0; i < 16; i++) {
        const sy = h * (0.08 + i * 0.055);
        const sx = ((i * 197 + combat.time * 240) % (w * 0.9)) + w * 0.05;
        ctx.beginPath();
        ctx.moveTo(sx, sy);
        ctx.lineTo(sx + streakLen, sy);
        ctx.stroke();
      }
      ctx.restore();
    }

    ctx.restore(); // End world camera transform

    // Smooth Indoor/Outdoor Auto-Exposure Adaptation & Perspective Concrete Bunker Overhang
    const indoorAlpha = clamp((combat.autoExposure - 1.0) / 0.34, 0, 1);
    if (indoorAlpha > 0.01) {
      // Bright exterior exposure bloom lift as eyes adapt inside shaded coastal bunker
      ctx.fillStyle = `rgba(255, 250, 228, ${0.15 * indoorAlpha})`;
      ctx.fillRect(0, 0, w, h);

      // Perspective overhead reinforced concrete roof slab & angled side piers
      ctx.save();
      ctx.globalAlpha = indoorAlpha;
      const ceilGrad = ctx.createLinearGradient(0, 0, 0, h * 0.13);
      ceilGrad.addColorStop(0, '#1a2533');
      ceilGrad.addColorStop(1, '#2b3c4f');
      ctx.fillStyle = ceilGrad;
      ctx.beginPath();
      ctx.moveTo(0, 0);
      ctx.lineTo(w, 0);
      ctx.lineTo(w * 0.92, h * 0.115);
      ctx.lineTo(w * 0.08, h * 0.115);
      ctx.closePath();
      ctx.fill();
      // Left & right angled concrete bunker pillars
      ctx.fillStyle = '#202e3e';
      ctx.beginPath();
      ctx.moveTo(0, 0);
      ctx.lineTo(w * 0.08, h * 0.115);
      ctx.lineTo(w * 0.05, h);
      ctx.lineTo(0, h);
      ctx.closePath();
      ctx.fill();
      ctx.beginPath();
      ctx.moveTo(w, 0);
      ctx.lineTo(w * 0.92, h * 0.115);
      ctx.lineTo(w * 0.95, h);
      ctx.lineTo(w, h);
      ctx.closePath();
      ctx.fill();
      // Cool interior ambient shadow fill
      const coolGrad = ctx.createRadialGradient(w * 0.5, h * 0.45, w * 0.24, w * 0.5, h * 0.5, w * 0.68);
      coolGrad.addColorStop(0, 'rgba(36, 78, 128, 0)');
      coolGrad.addColorStop(1, 'rgba(20, 44, 74, 0.44)');
      ctx.fillStyle = coolGrad;
      ctx.fillRect(0, 0, w, h);
      ctx.restore();
    }

    // 4) First-Person Weapon Viewmodel, Hands, Muzzle Flash, Brass Casings & Barrel Smoke
    drawViewmodelAndMuzzleVfx(w, h);

    // 5) Snappy ADS Subtle Edge Vignette + Bottom HUD Legibility Shadow
    if (combat.adsBlend > 0.02) {
      const adsVig = ctx.createRadialGradient(w * 0.5, h * 0.5, w * 0.26, w * 0.5, h * 0.5, w * 0.66);
      adsVig.addColorStop(0, 'rgba(0, 0, 0, 0)');
      adsVig.addColorStop(1, `rgba(6, 12, 20, ${0.46 * combat.adsBlend})`);
      ctx.fillStyle = adsVig;
      ctx.fillRect(0, 0, w, h);
    }

    const bottomVig = ctx.createLinearGradient(0, h * 0.80, 0, h);
    bottomVig.addColorStop(0, 'rgba(0,0,0,0)');
    bottomVig.addColorStop(1, 'rgba(8,14,22,0.36)');
    ctx.fillStyle = bottomVig;
    ctx.fillRect(0, h * 0.80, w, h * 0.20);

    // 6) Crisp Crosshair, X-Shaped Hitmarkers (White / Blue + Shattered Shield / Red) & Floating Yellow XP
    drawReticleHitmarkerAndXp(w, h);
  }

  // ---------------------------------------------------------------------------
  // Warzone Mobile Frosted Circular Button Shell
  // ---------------------------------------------------------------------------
  function drawFrostedButton(r, opacity, active, highlighted) {
    ctx.save();
    ctx.globalAlpha = opacity;
    const g = ctx.createRadialGradient(r.cx - r.r * 0.22, r.cy - r.r * 0.28, r.r * 0.1, r.cx, r.cy, r.r);
    if (active) {
      g.addColorStop(0, 'rgba(230, 178, 72, 0.58)');
      g.addColorStop(1, 'rgba(35, 32, 24, 0.78)');
    } else if (highlighted) {
      g.addColorStop(0, 'rgba(72, 130, 185, 0.45)');
      g.addColorStop(1, 'rgba(18, 28, 38, 0.68)');
    } else {
      g.addColorStop(0, 'rgba(54, 58, 65, 0.52)');
      g.addColorStop(1, 'rgba(20, 23, 28, 0.68)');
    }
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(r.cx, r.cy, r.r, 0, Math.PI * 2);
    ctx.fill();

    ctx.strokeStyle = active ? 'rgba(255, 214, 102, 0.92)' : 'rgba(255, 255, 255, 0.34)';
    ctx.lineWidth = Math.max(1.4, r.r * 0.045);
    ctx.stroke();

    ctx.strokeStyle = 'rgba(255, 255, 255, 0.12)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.arc(r.cx, r.cy, r.r * 0.88, 0, Math.PI * 2);
    ctx.stroke();
    ctx.restore();
  }

  // ---------------------------------------------------------------------------
  // Vector Icons Matching Warzone Mobile HUD 100%
  // ---------------------------------------------------------------------------
  function drawBulletIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.rotate(Math.PI * 0.21);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#f8fafc';
    roundRectPath(ctx, -s * 0.52, -s * 0.15, s * 0.66, s * 0.30, s * 0.06);
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(s * 0.14, -s * 0.15);
    ctx.quadraticCurveTo(s * 0.46, -s * 0.12, s * 0.64, 0);
    ctx.quadraticCurveTo(s * 0.46, s * 0.12, s * 0.14, s * 0.15);
    ctx.closePath();
    ctx.fill();
    ctx.fillStyle = 'rgba(20, 24, 30, 0.72)';
    ctx.fillRect(-s * 0.38, -s * 0.16, s * 0.07, s * 0.32);
    ctx.restore();
  }

  function drawAdsCrosshairIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(2.2, s * 0.095);
    ctx.lineCap = 'round';
    const r = s * 0.52;
    const gap = 0.24;
    for (let i = 0; i < 4; i++) {
      const a0 = i * Math.PI * 0.5 + gap;
      const a1 = (i + 1) * Math.PI * 0.5 - gap;
      ctx.beginPath();
      ctx.arc(0, 0, r, a0, a1);
      ctx.stroke();
    }
    const tIn = s * 0.24;
    const tOut = s * 0.72;
    for (const [dx, dy] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
      ctx.beginPath();
      ctx.moveTo(dx * tIn, dy * tIn);
      ctx.lineTo(dx * tOut, dy * tOut);
      ctx.stroke();
    }
    ctx.fillStyle = '#ffffff';
    ctx.beginPath();
    ctx.arc(0, 0, s * 0.08, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }

  function drawUavPlaneIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.rotate(-Math.PI * 0.16);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#f4f7fb';
    ctx.beginPath();
    ctx.moveTo(-s * 0.52, 0);
    ctx.lineTo(s * 0.54, -s * 0.06);
    ctx.lineTo(s * 0.54, s * 0.06);
    ctx.closePath();
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(-s * 0.04, 0);
    ctx.lineTo(s * 0.18, -s * 0.56);
    ctx.lineTo(s * 0.28, -s * 0.52);
    ctx.lineTo(s * 0.12, 0);
    ctx.lineTo(s * 0.28, s * 0.52);
    ctx.lineTo(s * 0.18, s * 0.56);
    ctx.closePath();
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(-s * 0.34, 0);
    ctx.lineTo(-s * 0.52, -s * 0.22);
    ctx.lineTo(-s * 0.44, 0);
    ctx.lineTo(-s * 0.52, s * 0.22);
    ctx.closePath();
    ctx.fill();
    ctx.restore();
  }

  function drawJumpIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#ffffff';
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(2.2, s * 0.11);
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.beginPath();
    ctx.arc(s * 0.04, -s * 0.38, s * 0.13, 0, Math.PI * 2);
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(s * 0.02, -s * 0.24);
    ctx.lineTo(-s * 0.06, s * 0.12);
    ctx.lineTo(s * 0.24, s * 0.26);
    ctx.lineTo(s * 0.16, s * 0.50);
    ctx.moveTo(-s * 0.06, s * 0.12);
    ctx.lineTo(-s * 0.30, s * 0.36);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(-s * 0.02, -s * 0.12);
    ctx.lineTo(-s * 0.32, -s * 0.08);
    ctx.moveTo(-s * 0.48, -s * 0.10);
    ctx.lineTo(s * 0.06, -s * 0.10);
    ctx.stroke();
    ctx.restore();
  }

  function drawCrouchIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#ffffff';
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(2.2, s * 0.11);
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.beginPath();
    ctx.arc(s * 0.08, -s * 0.30, s * 0.13, 0, Math.PI * 2);
    ctx.fill();
    ctx.beginPath();
    ctx.moveTo(s * 0.06, -s * 0.16);
    ctx.lineTo(s * 0.06, s * 0.18);
    ctx.lineTo(-s * 0.22, s * 0.20);
    ctx.lineTo(-s * 0.22, s * 0.46);
    ctx.moveTo(s * 0.06, s * 0.18);
    ctx.lineTo(s * 0.24, s * 0.46);
    ctx.lineTo(s * 0.40, s * 0.46);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(-s * 0.46, -s * 0.06);
    ctx.lineTo(s * 0.14, -s * 0.06);
    ctx.stroke();
    ctx.restore();
  }

  function drawInspectIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#ffffff';
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(1.8, s * 0.085);
    ctx.fillRect(-s * 0.36, -s * 0.32, s * 0.68, s * 0.14);
    ctx.fillRect(s * 0.12, -s * 0.18, s * 0.10, s * 0.16);
    ctx.beginPath();
    ctx.moveTo(-s * 0.44, s * 0.18);
    ctx.quadraticCurveTo(0, -s * 0.08, s * 0.44, s * 0.18);
    ctx.quadraticCurveTo(0, s * 0.44, -s * 0.44, s * 0.18);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(0, s * 0.18, s * 0.12, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }

  function drawBackpackIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.strokeStyle = '#ffffff';
    ctx.fillStyle = '#ffffff';
    ctx.lineWidth = Math.max(1.8, s * 0.085);
    ctx.beginPath();
    ctx.arc(0, -s * 0.36, s * 0.16, Math.PI, 0);
    ctx.stroke();
    roundRectPath(ctx, -s * 0.36, -s * 0.32, s * 0.72, s * 0.76, s * 0.14);
    ctx.stroke();
    ctx.strokeRect(-s * 0.24, s * 0.02, s * 0.48, s * 0.32);
    ctx.fillRect(-s * 0.18, -s * 0.20, s * 0.08, s * 0.24);
    ctx.fillRect(s * 0.10, -s * 0.20, s * 0.08, s * 0.24);
    ctx.restore();
  }

  function drawPingIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#ffffff';
    ctx.beginPath();
    ctx.arc(0, -s * 0.14, s * 0.34, Math.PI, 0);
    ctx.lineTo(0, s * 0.48);
    ctx.closePath();
    ctx.fill();
    ctx.fillStyle = 'rgba(22, 26, 32, 0.85)';
    ctx.beginPath();
    ctx.arc(0, -s * 0.14, s * 0.14, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }

  function drawReloadIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(2.0, s * 0.085);
    ctx.lineCap = 'round';
    ctx.beginPath();
    ctx.arc(0, 0, s * 0.64, -Math.PI * 0.72, Math.PI * 0.62);
    ctx.stroke();
    ctx.fillStyle = '#ffffff';
    ctx.beginPath();
    ctx.moveTo(s * 0.30, s * 0.56);
    ctx.lineTo(s * 0.10, s * 0.50);
    ctx.lineTo(s * 0.24, s * 0.72);
    ctx.closePath();
    ctx.fill();
    drawBulletIcon(-s * 0.10, -s * 0.10, s * 0.54, alpha);
    drawBulletIcon(s * 0.12, s * 0.14, s * 0.54, alpha);
    ctx.restore();
  }

  function drawArmorVestIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.strokeStyle = '#ffffff';
    ctx.lineWidth = Math.max(1.8, s * 0.085);
    ctx.beginPath();
    ctx.moveTo(-s * 0.26, -s * 0.44);
    ctx.lineTo(-s * 0.12, -s * 0.44);
    ctx.lineTo(0, -s * 0.26);
    ctx.lineTo(s * 0.12, -s * 0.44);
    ctx.lineTo(s * 0.26, -s * 0.44);
    ctx.lineTo(s * 0.40, -s * 0.14);
    ctx.lineTo(s * 0.36, s * 0.44);
    ctx.lineTo(-s * 0.36, s * 0.44);
    ctx.lineTo(-s * 0.40, -s * 0.14);
    ctx.closePath();
    ctx.stroke();
    ctx.fillStyle = 'rgba(255, 255, 255, 0.28)';
    ctx.fillRect(-s * 0.20, -s * 0.06, s * 0.40, s * 0.36);
    ctx.restore();
  }

  function drawMenuHamburgerIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#ffffff';
    const bw = s * 0.92;
    const bh = Math.max(2.2, s * 0.14);
    const gap = s * 0.30;
    roundRectPath(ctx, -bw * 0.5, -gap - bh * 0.5, bw, bh, 2);
    ctx.fill();
    roundRectPath(ctx, -bw * 0.5, -bh * 0.5, bw, bh, 2);
    ctx.fill();
    roundRectPath(ctx, -bw * 0.5, gap - bh * 0.5, bw, bh, 2);
    ctx.fill();
    ctx.restore();
  }

  function drawWeaponSilhouette(cx, cy, w, h, kind, bright) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.fillStyle = bright ? '#ffffff' : 'rgba(218, 224, 232, 0.68)';
    if (kind === 'sniper') {
      ctx.fillRect(-w * 0.46, -h * 0.08, w * 0.92, h * 0.13);
      ctx.fillRect(-w * 0.16, -h * 0.28, w * 0.34, h * 0.14);
      ctx.fillRect(-w * 0.48, -h * 0.08, w * 0.22, h * 0.28);
      ctx.fillRect(-w * 0.06, h * 0.05, w * 0.08, h * 0.24);
    } else if (kind === 'pistol') {
      ctx.fillRect(-w * 0.24, -h * 0.14, w * 0.48, h * 0.18);
      ctx.fillRect(-w * 0.20, h * 0.04, w * 0.14, h * 0.30);
    } else {
      ctx.fillRect(-w * 0.38, -h * 0.12, w * 0.72, h * 0.20);
      ctx.fillRect(w * 0.30, -h * 0.06, w * 0.16, h * 0.09);
      ctx.fillRect(-w * 0.08, -h * 0.27, w * 0.18, h * 0.13);
      ctx.beginPath();
      ctx.moveTo(w * 0.04, h * 0.08);
      ctx.lineTo(w * 0.16, h * 0.08);
      ctx.lineTo(w * 0.22, h * 0.44);
      ctx.lineTo(w * 0.10, h * 0.44);
      ctx.closePath();
      ctx.fill();
      ctx.fillRect(-w * 0.14, h * 0.08, w * 0.09, h * 0.30);
      ctx.fillRect(-w * 0.46, -h * 0.12, w * 0.14, h * 0.32);
    }
    ctx.restore();
  }

  // ---------------------------------------------------------------------------
  // Complex Composite HUD Widgets (Squad, Compass, Minimap, Weapon Dock)
  // ---------------------------------------------------------------------------
  function drawSquadPanel(r) {
    ctx.save();
    ctx.globalAlpha = r.opacity;
    const sc = r.scale;
    const x0 = r.x;
    const y0 = r.y;

    const rowH = 26 * sc;
    ctx.fillStyle = 'rgba(22, 28, 36, 0.74)';
    ctx.beginPath();
    ctx.arc(x0 + 14 * sc, y0 + rowH * 0.5, 13 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = 'rgba(235, 65, 58, 0.85)';
    ctx.lineWidth = 1.6;
    ctx.stroke();
    ctx.fillStyle = '#eb413a';
    ctx.beginPath();
    ctx.arc(x0 + 14 * sc, y0 + rowH * 0.45, 7 * sc, Math.PI, 0);
    ctx.fill();
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(x0 + 12.5 * sc, y0 + rowH * 0.54, 3 * sc, 6 * sc);

    const stats = [
      { val: '9', x: 34 * sc },
      { val: '8', x: 80 * sc },
      { val: String(combat.kills), x: 126 * sc },
      { val: '1', x: 170 * sc },
    ];
    ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
    ctx.textBaseline = 'middle';
    for (const st of stats) {
      ctx.fillStyle = 'rgba(18, 26, 36, 0.42)';
      roundRectPath(ctx, x0 + st.x, y0 + 2 * sc, 38 * sc, 22 * sc, 10 * sc);
      ctx.fill();
      ctx.fillStyle = '#141920';
      ctx.textAlign = 'right';
      ctx.fillText(st.val, x0 + st.x + 31 * sc, y0 + 13 * sc);
      ctx.fillStyle = '#ffffff';
      ctx.fillText(st.val, x0 + st.x + 30 * sc, y0 + 12 * sc);
      ctx.fillStyle = 'rgba(255,255,255,0.88)';
      ctx.beginPath();
      ctx.arc(x0 + st.x + 11 * sc, y0 + 12 * sc, 3.8 * sc, 0, Math.PI * 2);
      ctx.fill();
    }

    const squad = [
      { num: '2', color: '#e8d742', name: 'Antechx',    cash: `$${combat.cash}`, hp: combat.health / 100 },
      { num: '1', color: '#53d85d', name: 'Jassreet05', cash: '$14040',          hp: 0.94 },
      { num: '3', color: '#4ac6eb', name: 'Anurag',     cash: '$7700',           hp: 0.88 },
    ];
    let ry = y0 + 36 * sc;
    for (const m of squad) {
      ctx.fillStyle = 'rgba(18, 28, 40, 0.40)';
      roundRectPath(ctx, x0 + 2 * sc, ry - 4 * sc, 198 * sc, 30 * sc, 8 * sc);
      ctx.fill();

      ctx.fillStyle = m.color;
      ctx.beginPath();
      ctx.arc(x0 + 12 * sc, ry + 7 * sc, 8.5 * sc, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#111518';
      ctx.font = `800 ${Math.round(11 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'center';
      ctx.fillText(m.num, x0 + 12 * sc, ry + 7.5 * sc);

      ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'left';
      ctx.fillStyle = 'rgba(10,14,18,0.65)';
      ctx.fillText(m.name, x0 + 26 * sc + 1, ry + 8 * sc + 1);
      ctx.fillStyle = '#ffffff';
      ctx.fillText(m.name, x0 + 26 * sc, ry + 7.5 * sc);

      ctx.fillStyle = 'rgba(20,24,28,0.75)';
      ctx.beginPath();
      ctx.arc(x0 + 12 * sc, ry + 20 * sc, 5 * sc, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(x0 + 9.5 * sc, ry + 19 * sc, 5 * sc, 1.8 * sc);
      ctx.fillRect(x0 + 11.1 * sc, ry + 17.5 * sc, 1.8 * sc, 5 * sc);

      const barW = 82 * sc;
      ctx.fillStyle = 'rgba(25, 30, 36, 0.55)';
      ctx.fillRect(x0 + 26 * sc, ry + 18 * sc, barW, 4.5 * sc);
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(x0 + 26 * sc, ry + 18 * sc, barW * m.hp, 4.5 * sc);

      ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'right';
      ctx.fillStyle = 'rgba(12,16,20,0.65)';
      ctx.fillText(m.cash, x0 + 194 * sc + 1, ry + 20 * sc + 1);
      ctx.fillStyle = '#f2f6fa';
      ctx.fillText(m.cash, x0 + 194 * sc, ry + 19 * sc);

      ry += 35 * sc;
    }
    ctx.restore();
  }

  function drawCompass(r) {
    ctx.save();
    ctx.globalAlpha = r.opacity;
    const sc = r.scale;

    const cg = ctx.createLinearGradient(r.x, r.cy, r.x + r.w, r.cy);
    cg.addColorStop(0, 'rgba(12, 20, 30, 0)');
    cg.addColorStop(0.25, 'rgba(12, 20, 30, 0.24)');
    cg.addColorStop(0.5, 'rgba(12, 20, 30, 0.30)');
    cg.addColorStop(0.75, 'rgba(12, 20, 30, 0.24)');
    cg.addColorStop(1, 'rgba(12, 20, 30, 0)');
    ctx.fillStyle = cg;
    ctx.fillRect(r.x, r.y, r.w, r.h);

    ctx.fillStyle = '#f0c840';
    ctx.beginPath();
    ctx.moveTo(r.cx, r.y + 8 * sc);
    ctx.lineTo(r.cx - 5 * sc, r.y + 1 * sc);
    ctx.lineTo(r.cx + 5 * sc, r.y + 1 * sc);
    ctx.closePath();
    ctx.fill();

    const pxPerDeg = r.w / 116;
    const markers = [
      { deg: 225, label: 'SW', cardinal: true },
      { deg: 250, label: '250', cardinal: false },
      { deg: 270, label: 'W', cardinal: true },
      { deg: 295, label: '295', cardinal: false },
      { deg: 315, label: 'NW', cardinal: true },
      { deg: 335, label: '335', cardinal: false },
      { deg: 360, label: 'N', cardinal: true },
      { deg: 20,  label: '20', cardinal: false },
      { deg: 45,  label: 'NE', cardinal: true },
      { deg: 90,  label: 'E', cardinal: true },
    ];
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';

    for (const m of markers) {
      const diff = ((m.deg - combat.yawDeg + 540) % 360) - 180;
      if (Math.abs(diff) > 56) continue;
      const mx = r.cx + diff * pxPerDeg;
      const isCenter = Math.abs(diff) < 8;
      const edgeFade = clamp(1 - Math.abs(diff) / 56, 0.15, 1);

      ctx.save();
      ctx.globalAlpha = r.opacity * edgeFade;
      if (isCenter) {
        ctx.font = `900 ${Math.round(24 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(20, 15, 5, 0.72)';
        ctx.fillText(m.label, mx + 1, r.cy + 4 * sc + 1);
        ctx.fillStyle = '#f2c842';
        ctx.fillText(m.label, mx, r.cy + 4 * sc);
      } else if (m.cardinal) {
        ctx.font = `800 ${Math.round(16 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(15, 20, 26, 0.65)';
        ctx.fillText(m.label, mx + 1, r.cy + 4 * sc + 1);
        ctx.fillStyle = '#f8fbff';
        ctx.fillText(m.label, mx, r.cy + 4 * sc);
      } else {
        ctx.font = `600 ${Math.round(12 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(240, 248, 255, 0.90)';
        ctx.fillText(m.label, mx, r.cy + 4 * sc);
      }
      ctx.restore();
    }
    ctx.restore();
  }

  function drawMinimap(r) {
    ctx.save();
    ctx.globalAlpha = r.opacity;
    const sc = r.scale;
    const mapSide = r.w;
    const mx = r.x;
    const my = r.y;

    ctx.save();
    ctx.beginPath();
    ctx.rect(mx, my, mapSide, mapSide);
    ctx.clip();

    // Coastal Rebirth Island minimap (ocean right, concrete compound left)
    ctx.fillStyle = '#2a6b8c';
    ctx.fillRect(mx, my, mapSide, mapSide);
    ctx.fillStyle = '#787e76';
    ctx.beginPath();
    ctx.moveTo(mx, my);
    ctx.lineTo(mx + mapSide * 0.76, my);
    ctx.quadraticCurveTo(mx + mapSide * 0.88, my + mapSide * 0.52, mx + mapSide * 0.68, my + mapSide);
    ctx.lineTo(mx, my + mapSide);
    ctx.closePath();
    ctx.fill();

    ctx.strokeStyle = '#9fa39a';
    ctx.lineWidth = mapSide * 0.08;
    ctx.beginPath();
    ctx.moveTo(mx + mapSide * 0.12, my + mapSide);
    ctx.lineTo(mx + mapSide * 0.50, my + mapSide * 0.42);
    ctx.lineTo(mx + mapSide * 0.76, my + mapSide * 0.06);
    ctx.stroke();

    ctx.fillStyle = '#4e5552';
    ctx.fillRect(mx + mapSide * 0.14, my + mapSide * 0.10, mapSide * 0.24, mapSide * 0.16);
    ctx.fillRect(mx + mapSide * 0.10, my + mapSide * 0.52, mapSide * 0.26, mapSide * 0.22);
    ctx.fillRect(mx + mapSide * 0.42, my + mapSide * 0.62, mapSide * 0.20, mapSide * 0.18);
    ctx.fillRect(mx + mapSide * 0.58, my + mapSide * 0.22, mapSide * 0.16, mapSide * 0.14);

    // Translucent orange-red Gas Zone along outer right edge
    ctx.fillStyle = 'rgba(222, 74, 42, 0.62)';
    ctx.beginPath();
    ctx.moveTo(mx + mapSide * 0.96, my);
    ctx.lineTo(mx + mapSide, my);
    ctx.lineTo(mx + mapSide, my + mapSide);
    ctx.lineTo(mx + mapSide * 0.58, my + mapSide);
    ctx.quadraticCurveTo(mx + mapSide * 0.86, my + mapSide * 0.58, mx + mapSide * 0.96, my);
    ctx.closePath();
    ctx.fill();

    ctx.strokeStyle = 'rgba(255, 255, 255, 0.82)';
    ctx.lineWidth = 1.6;
    ctx.beginPath();
    ctx.arc(mx + mapSide * 0.18, my + mapSide * 0.44, mapSide * 0.54, -Math.PI * 0.42, Math.PI * 0.46);
    ctx.stroke();

    if (combat.uavTimer > 0) {
      const p = 1 - ((combat.uavTimer % 1.4) / 1.4);
      const sy = my + mapSide * p;
      ctx.strokeStyle = 'rgba(255, 78, 66, 0.72)';
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(mx, sy);
      ctx.lineTo(mx + mapSide, sy);
      ctx.stroke();
    }

    if (combat.enemy.alive) {
      ctx.fillStyle = '#e83e32';
      ctx.beginPath();
      ctx.arc(mx + mapSide * 0.54, my + mapSide * 0.28, 4.2 * sc, 0, Math.PI * 2);
      ctx.fill();
    }
    if (combat.uavTimer > 0) {
      ctx.fillStyle = '#e83e32';
      ctx.beginPath();
      ctx.arc(mx + mapSide * 0.28, my + mapSide * 0.34, 4.5 * sc, 0, Math.PI * 2);
      ctx.fill();
    }

    ctx.fillStyle = '#53d85d';
    ctx.beginPath();
    ctx.arc(mx + mapSide * 0.34, my + mapSide * 0.58, 7.5 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#0e140e';
    ctx.font = `800 ${Math.round(10 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText('1', mx + mapSide * 0.34, my + mapSide * 0.585);

    const px = mx + mapSide * 0.54;
    const py = my + mapSide * 0.50;
    ctx.fillStyle = 'rgba(232, 215, 66, 0.25)';
    ctx.beginPath();
    ctx.moveTo(px, py);
    ctx.lineTo(px - 18 * sc, py - 24 * sc);
    ctx.lineTo(px + 18 * sc, py - 24 * sc);
    ctx.closePath();
    ctx.fill();

    ctx.fillStyle = '#e8d742';
    ctx.beginPath();
    ctx.arc(px, py, 8.5 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#121310';
    ctx.font = `800 ${Math.round(11 * sc)}px system-ui, sans-serif`;
    ctx.fillText('2', px, py + 0.5);

    ctx.restore();

    ctx.strokeStyle = 'rgba(255, 255, 255, 0.38)';
    ctx.lineWidth = 1.2;
    ctx.strokeRect(mx, my, mapSide, mapSide);

    const ty = my + mapSide + 17 * sc;
    const tcx = mx + mapSide * 0.5;
    ctx.fillStyle = '#8b2429';
    ctx.beginPath();
    ctx.arc(tcx - 22 * sc, ty, 11.5 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.strokeStyle = 'rgba(255, 195, 195, 0.55)';
    ctx.lineWidth = 1.2;
    ctx.stroke();
    ctx.fillStyle = '#ffffff';
    ctx.font = `800 ${Math.round(12 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText('2', tcx - 22 * sc, ty + 0.5);

    const mins = Math.floor(combat.gasSeconds / 60);
    const secs = String(combat.gasSeconds % 60).padStart(2, '0');
    ctx.font = `800 ${Math.round(15 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'left';
    ctx.fillStyle = 'rgba(15, 18, 22, 0.68)';
    ctx.fillText(`${mins}:${secs}`, tcx - 4 * sc + 1, ty + 1.5);
    ctx.fillStyle = '#ffffff';
    ctx.fillText(`${mins}:${secs}`, tcx - 4 * sc, ty + 0.5);

    ctx.restore();
  }

  function drawWeaponDock(r) {
    ctx.save();
    ctx.globalAlpha = r.opacity;
    const sc = r.scale;
    const x0 = r.x;
    const y0 = r.y;
    const w = r.w;
    const h = r.h;

    const cashX = x0 - 66 * sc;
    const cashY = y0 + 24 * sc;
    ctx.fillStyle = 'rgba(20, 24, 30, 0.62)';
    roundRectPath(ctx, cashX, cashY, 60 * sc, 21 * sc, 10 * sc);
    ctx.fill();
    ctx.fillStyle = '#ffffff';
    ctx.font = `800 ${Math.round(11 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`$${combat.cash}`, cashX + 30 * sc, cashY + 11 * sc);

    ctx.fillStyle = 'rgba(20,24,30,0.65)';
    ctx.beginPath();
    ctx.arc(cashX + 44 * sc, cashY - 12 * sc, 8 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(cashX + 40 * sc, cashY - 13 * sc, 8 * sc, 2 * sc);
    ctx.fillRect(cashX + 43 * sc, cashY - 16 * sc, 2 * sc, 8 * sc);

    const tileY = y0 + 18 * sc;
    const tileW = 46 * sc;
    const tileH = 52 * sc;
    const tacX = x0 + 2 * sc;
    const letX = tacX + tileW + 6 * sc;

    for (const tile of [
      { x: tacX, count: combat.tacticalCount, kind: 'tac' },
      { x: letX, count: combat.lethalCount, kind: 'let' },
    ]) {
      ctx.fillStyle = 'rgba(22, 26, 32, 0.68)';
      roundRectPath(ctx, tile.x, tileY, tileW, tileH, 4 * sc);
      ctx.fill();
      ctx.strokeStyle = 'rgba(255,255,255,0.18)';
      ctx.lineWidth = 1;
      ctx.stroke();

      ctx.fillStyle = 'rgba(235, 240, 246, 0.88)';
      if (tile.kind === 'tac') {
        roundRectPath(ctx, tile.x + tileW * 0.34, tileY + tileH * 0.24, tileW * 0.28, tileH * 0.50, 3 * sc);
        ctx.fill();
        ctx.fillRect(tile.x + tileW * 0.40, tileY + tileH * 0.14, tileW * 0.16, tileH * 0.12);
      } else {
        ctx.beginPath();
        ctx.ellipse(tile.x + tileW * 0.46, tileY + tileH * 0.56, tileW * 0.17, tileH * 0.22, 0, 0, Math.PI * 2);
        ctx.fill();
        ctx.fillRect(tile.x + tileW * 0.41, tileY + tileH * 0.20, tileW * 0.10, tileH * 0.18);
      }
      ctx.fillStyle = '#ffffff';
      ctx.font = `700 ${Math.round(11 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'right';
      ctx.fillText(String(tile.count), tile.x + tileW - 5 * sc, tileY + tileH - 8 * sc);
    }

    const slotW = Math.max(76 * sc, (w - 172 * sc) * 0.5);
    const slotH = 44 * sc;
    const slotY = tileY + 8 * sc;
    const slot0X = letX + tileW + 7 * sc;
    const slot1X = slot0X + slotW + 5 * sc;

    combat.weapons.forEach((wpn, idx) => {
      const sx = idx === 0 ? slot0X : slot1X;
      const isAct = combat.activeSlot === idx;

      if (isAct) {
        const g = ctx.createLinearGradient(sx, slotY, sx, slotY + slotH);
        g.addColorStop(0, 'rgba(84, 114, 72, 0.82)');
        g.addColorStop(1, 'rgba(54, 78, 48, 0.86)');
        ctx.fillStyle = g;
      } else {
        ctx.fillStyle = 'rgba(24, 28, 34, 0.74)';
      }
      roundRectPath(ctx, sx, slotY, slotW, slotH, 3 * sc);
      ctx.fill();
      ctx.strokeStyle = isAct ? 'rgba(218, 240, 198, 0.78)' : 'rgba(255, 255, 255, 0.22)';
      ctx.lineWidth = isAct ? 1.5 : 1;
      ctx.stroke();

      for (let t = 0; t < 5; t++) {
        ctx.fillStyle = isAct ? '#9ae67e' : '#e29832';
        ctx.fillRect(sx + 4 * sc, slotY + (6 + t * 7) * sc, 3.5 * sc, 4 * sc);
      }

      drawWeaponSilhouette(sx + slotW * 0.54, slotY + slotH * 0.44, slotW * 0.66, slotH * 0.68, wpn.kind, isAct);

      // Compact weapon label on card bottom
      ctx.fillStyle = isAct ? 'rgba(240, 252, 236, 0.92)' : 'rgba(210, 218, 228, 0.70)';
      ctx.font = `700 ${Math.round(8.5 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'right';
      ctx.fillText(wpn.name, sx + slotW - 5 * sc, slotY + slotH - 6 * sc);

      if (isAct) {
        ctx.fillStyle = 'rgba(22, 26, 32, 0.78)';
        roundRectPath(ctx, sx + 10 * sc, slotY - 19 * sc, 68 * sc, 16 * sc, 3 * sc);
        ctx.fill();
        ctx.fillStyle = '#ffffff';
        ctx.font = `800 ${Math.round(10 * sc)}px system-ui, sans-serif`;
        ctx.textAlign = 'center';
        ctx.fillText(combat.reloading ? 'RELOAD' : wpn.mode, sx + 44 * sc, slotY - 10.5 * sc);
      }
    });

    const activeWpn = combat.weapons[combat.activeSlot];
    const ammoX = x0 + w - 26 * sc;
    ctx.textAlign = 'center';
    ctx.font = `900 ${Math.round(24 * sc)}px system-ui, sans-serif`;
    ctx.fillStyle = 'rgba(0,0,0,0.55)';
    ctx.fillText(String(activeWpn.ammo), ammoX + 1, slotY + 15 * sc + 1);
    ctx.fillStyle = activeWpn.ammo <= 5 ? '#ff5c4d' : '#ffffff';
    ctx.fillText(String(activeWpn.ammo), ammoX, slotY + 14 * sc);

    ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
    ctx.fillStyle = 'rgba(235, 240, 246, 0.85)';
    ctx.fillText(`/${activeWpn.reserve}`, ammoX, slotY + 34 * sc);

    const barY = y0 + h - 10 * sc;
    const barH = 6.5 * sc;
    const hpW = w * 0.48;
    const armX = x0 + hpW + 8 * sc;
    const armTotalW = w * 0.49;

    ctx.fillStyle = 'rgba(15, 18, 24, 0.58)';
    ctx.fillRect(x0 + 2 * sc, barY, hpW, barH);
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(x0 + 2 * sc, barY, hpW * clamp(combat.health / 100, 0, 1), barH);

    const segCount = combat.tempered ? 2 : 3;
    const segGap = 4 * sc;
    const segW = (armTotalW - segGap * (segCount - 1)) / segCount;
    const armColor = combat.tempered ? '#f2992e' : '#3ac0f0';

    for (let i = 0; i < segCount; i++) {
      const sx = armX + i * (segW + segGap);
      ctx.fillStyle = 'rgba(15, 18, 24, 0.58)';
      ctx.fillRect(sx, barY, segW, barH);
      if (i < combat.armorPlates) {
        ctx.fillStyle = armColor;
        ctx.fillRect(sx, barY, segW, barH);
      }
    }

    ctx.restore();
  }

  // ---------------------------------------------------------------------------
  // Customize HUD Overlay (Grid, Outlines, Golden Selection Handles)
  // ---------------------------------------------------------------------------
  function drawCustomizationOverlay(w, h) {
    ctx.fillStyle = 'rgba(8, 12, 18, 0.28)';
    ctx.fillRect(0, 0, w, h);

    if (config.snapToGrid) {
      ctx.save();
      ctx.strokeStyle = 'rgba(255, 255, 255, 0.09)';
      ctx.lineWidth = 1;
      for (let i = 1; i < 20; i++) {
        const gx = (w * i) / 20;
        ctx.beginPath();
        ctx.moveTo(gx, 0);
        ctx.lineTo(gx, h);
        ctx.stroke();
      }
      for (let j = 1; j < 12; j++) {
        const gy = (h * j) / 12;
        ctx.beginPath();
        ctx.moveTo(0, gy);
        ctx.lineTo(w, gy);
        ctx.stroke();
      }
      ctx.restore();
    }

    for (const def of HUD_WIDGETS) {
      const r = rects[def.id];
      if (!r) continue;
      const isSel = def.id === selectedId;
      ctx.save();
      if (!r.visible) {
        ctx.setLineDash([4, 4]);
      }
      ctx.strokeStyle = isSel
        ? '#f2c144'
        : r.visible
          ? 'rgba(255, 255, 255, 0.35)'
          : 'rgba(255, 120, 100, 0.50)';
      ctx.lineWidth = isSel ? 2.2 : 1;
      ctx.strokeRect(r.x - 3, r.y - 3, r.w + 6, r.h + 6);

      if (isSel) {
        ctx.setLineDash([]);
        ctx.fillStyle = '#f2c144';
        const hs = 6;
        const corners = [
          [r.x - 3, r.y - 3],
          [r.x + r.w + 3 - hs, r.y - 3],
          [r.x - 3, r.y + r.h + 3 - hs],
          [r.x + r.w + 3 - hs, r.y + r.h + 3 - hs],
        ];
        for (const [cx, cy] of corners) {
          ctx.fillRect(cx, cy, hs, hs);
        }
        const label = `${def.label}${r.visible ? '' : ' (HIDDEN)'}`;
        ctx.font = '700 11px ui-monospace, SFMono-Regular, monospace';
        const tw = ctx.measureText(label).width + 14;
        const bx = clamp(r.cx - tw * 0.5, 8, w - tw - 8);
        const by = r.y > 28 ? r.y - 24 : r.y + r.h + 8;
        ctx.fillStyle = 'rgba(18, 22, 28, 0.90)';
        roundRectPath(ctx, bx, by, tw, 18, 4);
        ctx.fill();
        ctx.strokeStyle = '#f2c144';
        ctx.lineWidth = 1;
        ctx.stroke();
        ctx.fillStyle = '#f7d877';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'middle';
        ctx.fillText(label, bx + tw * 0.5, by + 9.5);
      }
      ctx.restore();
    }
  }

  // ---------------------------------------------------------------------------
  // Master Render Frame
  // ---------------------------------------------------------------------------
  function render() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = canvas.width / dpr;
    const h = canvas.height / dpr;
    if (w <= 0 || h <= 0) return;

    ctx.save();
    ctx.scale(dpr, dpr);
    ctx.clearRect(0, 0, w, h);

    drawBackdrop(w, h);
    rects = computeWidgetRects(w, h, config);

    const showHidden = mode === 'customizing';
    const effOpacity = (r) => (r.visible ? r.opacity : 0.25);

    if (rects.squadPanel.visible || showHidden) {
      drawSquadPanel({ ...rects.squadPanel, opacity: effOpacity(rects.squadPanel) });
    }
    if (rects.compass.visible || showHidden) {
      drawCompass({ ...rects.compass, opacity: effOpacity(rects.compass) });
    }
    if (rects.minimap.visible || showHidden) {
      drawMinimap({ ...rects.minimap, opacity: effOpacity(rects.minimap) });
    }
    if (rects.menuButton.visible || showHidden) {
      const r = rects.menuButton;
      drawFrostedButton(r, effOpacity(r), mode === 'customizing', false);
      drawMenuHamburgerIcon(r.cx, r.cy, r.r * 0.9, effOpacity(r));
    }

    if (rects.leftFire.visible || showHidden) {
      const r = rects.leftFire;
      drawFrostedButton(r, effOpacity(r), activePressId === 'leftFire', false);
      drawBulletIcon(r.cx, r.cy, r.r * 1.15, effOpacity(r));
    }
    if (rects.moveJoystick.visible || showHidden) {
      const r = rects.moveJoystick;
      const op = effOpacity(r);
      ctx.save();
      ctx.globalAlpha = op;
      const jg = ctx.createRadialGradient(r.cx, r.cy, r.r * 0.08, r.cx, r.cy, r.r);
      jg.addColorStop(0, 'rgba(255, 255, 255, 0.55)');
      jg.addColorStop(0.35, 'rgba(235, 240, 248, 0.24)');
      jg.addColorStop(1, 'rgba(220, 228, 240, 0.02)');
      ctx.fillStyle = jg;
      ctx.beginPath();
      ctx.arc(r.cx, r.cy, r.r, 0, Math.PI * 2);
      ctx.fill();
      ctx.strokeStyle = 'rgba(255,255,255,0.22)';
      ctx.lineWidth = 1.2;
      ctx.stroke();

      const kx = r.cx + combat.joyX * r.r * 0.45;
      const ky = r.cy + combat.joyY * r.r * 0.45;
      ctx.fillStyle = 'rgba(255, 255, 255, 0.46)';
      ctx.beginPath();
      ctx.arc(kx, ky, r.r * 0.28, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
    }
    if (rects.inspect.visible || showHidden) {
      const r = rects.inspect;
      drawFrostedButton(r, effOpacity(r), combat.inspectTimer > 0, false);
      drawInspectIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }
    if (rects.backpack.visible || showHidden) {
      const r = rects.backpack;
      drawFrostedButton(r, effOpacity(r), activePressId === 'backpack', false);
      drawBackpackIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }

    if (rects.ping.visible || showHidden) {
      const r = rects.ping;
      drawFrostedButton(r, effOpacity(r), combat.pingTimer > 0, false);
      drawPingIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }
    if (rects.weaponDock.visible || showHidden) {
      drawWeaponDock({ ...rects.weaponDock, opacity: effOpacity(rects.weaponDock) });
    }
    if (rects.reload.visible || showHidden) {
      const r = rects.reload;
      drawFrostedButton(r, effOpacity(r), combat.reloading || activePressId === 'reload', false);
      drawReloadIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }
    if (rects.armorPlate.visible || showHidden) {
      const r = rects.armorPlate;
      drawFrostedButton(r, effOpacity(r), activePressId === 'armorPlate', false);
      drawArmorVestIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
      ctx.save();
      ctx.globalAlpha = effOpacity(r);
      ctx.fillStyle = '#ffffff';
      ctx.font = `800 ${Math.round(10 * r.scale)}px system-ui, sans-serif`;
      ctx.textAlign = 'center';
      ctx.fillText(String(combat.plateReserve), r.cx + r.r * 0.56, r.cy + r.r * 0.62);
      ctx.restore();
    }

    if (rects.adsScope.visible || showHidden) {
      const r = rects.adsScope;
      drawFrostedButton(r, effOpacity(r), combat.adsActive, false);
      drawAdsCrosshairIcon(r.cx, r.cy, r.r * 0.96, effOpacity(r));
    }
    if (rects.rightFire.visible || showHidden) {
      const r = rects.rightFire;
      drawFrostedButton(r, effOpacity(r), activePressId === 'rightFire', false);
      drawBulletIcon(r.cx, r.cy, r.r * 1.15, effOpacity(r));
    }
    if (rects.scorestreak.visible || showHidden) {
      const r = rects.scorestreak;
      drawFrostedButton(r, effOpacity(r), combat.uavTimer > 0, false);
      drawUavPlaneIcon(r.cx, r.cy, r.r * 1.0, effOpacity(r));
    }
    if (rects.jump.visible || showHidden) {
      const r = rects.jump;
      drawFrostedButton(r, effOpacity(r), combat.jumpOffset > 0.1, false);
      drawJumpIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }
    if (rects.crouch.visible || showHidden) {
      const r = rects.crouch;
      drawFrostedButton(r, effOpacity(r), combat.crouched, false);
      drawCrouchIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }

    if (combat.toastTimer > 0 && combat.toastText && mode === 'playing') {
      const alpha = clamp(combat.toastTimer * 1.4, 0, 1);
      ctx.save();
      ctx.globalAlpha = alpha;
      ctx.font = '700 12px system-ui, sans-serif';
      const tw = ctx.measureText(combat.toastText).width + 24;
      const tx = w * 0.5 - tw * 0.5;
      const ty = h * 0.125;
      ctx.fillStyle = 'rgba(16, 20, 26, 0.80)';
      roundRectPath(ctx, tx, ty, tw, 26, 4);
      ctx.fill();
      ctx.strokeStyle = 'rgba(242, 193, 68, 0.78)';
      ctx.lineWidth = 1;
      ctx.stroke();
      ctx.fillStyle = '#f8fafc';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(combat.toastText, w * 0.5, ty + 13.5);
      ctx.restore();
    }

    if (mode === 'customizing') {
      drawCustomizationOverlay(w, h);
    }

    ctx.restore();
  }

  // ---------------------------------------------------------------------------
  // Play-Mode Interactive Gunplay & HUD Controls
  // ---------------------------------------------------------------------------
  function executeShot(aimNormX, aimNormY) {
    const res = fireCoastalWeapon(combat, aimNormX, aimNormY);
    if (!res.fired) {
      if (res.reason === 'empty') {
        beginReloadWeapon(combat);
        audio.playMechanicalClick();
        showToast('Reloading...');
      }
      return;
    }
    audio.playShot(res.weapon.kind);
    if (res.hitmarkerType) {
      audio.playHitmarker(res.hitmarkerType);
    }
    syncAttributesAndInspector();
  }

  function triggerPlayAction(widgetId, px) {
    const activeWpn = combat.weapons[combat.activeSlot];
    switch (widgetId) {
      case 'menuButton':
        enterCustomizer();
        break;
      case 'leftFire':
      case 'rightFire':
        executeShot(combat.aimX, combat.aimY);
        break;
      case 'adsScope':
        combat.adsActive = !combat.adsActive;
        if (combat.adsActive) combat.tacSprint = false;
        audio.playMechanicalClick();
        syncAttributesAndInspector();
        showToast(combat.adsActive ? 'ADS Reflex Zoom Engaged' : 'Hip-Fire Stance');
        break;
      case 'reload':
        if (beginReloadWeapon(combat)) {
          audio.playMechanicalClick();
          showToast(`Reloading ${activeWpn.name}...`);
        } else {
          showToast('Magazine Full');
        }
        break;
      case 'armorPlate': {
        const maxPlates = combat.tempered ? 2 : 3;
        if (combat.armorPlates < maxPlates) {
          combat.armorPlates += 1;
          showToast(`Armor Plate Inserted (${combat.armorPlates}/${maxPlates})`);
        } else {
          combat.armorPlates = Math.max(0, combat.armorPlates - 1);
          showToast(`Armor Damaged Preview (${combat.armorPlates}/${maxPlates})`);
        }
        break;
      }
      case 'weaponDock': {
        const r = rects.weaponDock;
        const clickedSlot = px < r.cx ? 0 : 1;
        if (combat.activeSlot === clickedSlot) {
          const next = cycleLoadoutWeapon(combat, clickedSlot);
          audio.playMechanicalClick();
          showToast(`Equipped ${next.name} (${next.mode})`);
        } else {
          combat.activeSlot = clickedSlot;
          combat.reloading = false;
          audio.playMechanicalClick();
          showToast(`Switched to ${combat.weapons[combat.activeSlot].name}`);
        }
        syncAttributesAndInspector();
        break;
      }
      case 'scorestreak':
        combat.uavTimer = 5.0;
        showToast('UAV Online — Sweeping Coastal Sector');
        break;
      case 'jump':
        combat.jumpOffset = 1.0;
        showToast('Jump / Mantle');
        break;
      case 'crouch':
        combat.crouched = !combat.crouched;
        if (combat.crouched) combat.tacSprint = false;
        syncAttributesAndInspector();
        showToast(combat.crouched ? 'Crouch / Tactical Slide' : 'Standing Stance');
        break;
      case 'inspect':
        combat.inspectTimer = 2.4;
        showToast(`Inspecting ${activeWpn.name}`);
        break;
      case 'ping':
        combat.pingTimer = 2.0;
        showToast('Live Tactical Ping Placed');
        break;
      case 'backpack':
        showToast(`Armory & Backpack ($${combat.cash})`);
        break;
      default:
        break;
    }
    render();
  }

  // ---------------------------------------------------------------------------
  // Pointer Handling on Canvas (Drag in Customizer | Aim & Shoot in Play Mode)
  // ---------------------------------------------------------------------------
  function getCanvasCoords(e) {
    const br = canvas.getBoundingClientRect();
    return { x: e.clientX - br.left, y: e.clientY - br.top, w: br.width, h: br.height };
  }

  canvas.addEventListener('pointerdown', (e) => {
    const { x, y, w, h } = getCanvasCoords(e);
    rects = computeWidgetRects(w, h, config);
    const hit = hitTestWidget(x, y, rects, mode === 'customizing');

    if (mode === 'customizing') {
      if (hit) {
        selectedId = hit;
        draggingId = hit;
        dragOffsetX = x - rects[hit].cx;
        dragOffsetY = y - rects[hit].cy;
        canvas.setPointerCapture(e.pointerId);
        syncAttributesAndInspector();
        render();
      }
      return;
    }

    if (hit) {
      activePressId = hit;
      if (hit === 'moveJoystick') {
        const r = rects.moveJoystick;
        combat.joyX = clamp((x - r.cx) / r.r, -1, 1);
        combat.joyY = clamp((y - r.cy) / r.r, -1, 1);
        canvas.setPointerCapture(e.pointerId);
        render();
      } else {
        triggerPlayAction(hit, x);
      }
      return;
    }

    // Clicked open coastal viewport: aim & fire directly at the clicked world point!
    const nx = clamp(x / Math.max(1, w), 0.05, 0.95);
    const ny = clamp(y / Math.max(1, h), 0.08, 0.92);
    combat.aimX = nx;
    combat.aimY = ny;
    executeShot(nx, ny);
    render();
  });

  canvas.addEventListener('pointermove', (e) => {
    const { x, y, w, h } = getCanvasCoords(e);
    if (mode === 'customizing' && draggingId) {
      const nx = (x - dragOffsetX) / Math.max(1, w);
      const ny = (y - dragOffsetY) / Math.max(1, h);
      config = setWidgetPosition(config, draggingId, nx, ny);
      syncAttributesAndInspector();
      render();
      return;
    }
    if (mode === 'playing') {
      if (activePressId === 'moveJoystick' && rects.moveJoystick) {
        const r = rects.moveJoystick;
        combat.joyX = clamp((x - r.cx) / r.r, -1, 1);
        combat.joyY = clamp((y - r.cy) / r.r, -1, 1);
        combat.yawDeg = (combat.yawDeg + combat.joyX * 1.4 + 360) % 360;
        render();
      } else {
        // Subtle aim tracking for weapon sway + rotational motion blur on fast sweeps
        combat.aimX = clamp(x / Math.max(1, w), 0.06, 0.94);
        combat.aimY = clamp(y / Math.max(1, h), 0.10, 0.88);
      }
    }
  });

  function endPointer() {
    draggingId = null;
    if (activePressId === 'moveJoystick') {
      combat.joyX = 0;
      combat.joyY = 0;
    }
    activePressId = null;
    render();
  }
  canvas.addEventListener('pointerup', endPointer);
  canvas.addEventListener('pointercancel', endPointer);

  // ---------------------------------------------------------------------------
  // Accessible HTML Inspector & Toolbar Bindings
  // ---------------------------------------------------------------------------
  btnCustomize.addEventListener('click', () => {
    if (mode === 'customizing') {
      saveAndExitCustomizer();
    } else {
      enterCustomizer();
    }
  });

  if (btnToggleExposure) {
    btnToggleExposure.addEventListener('click', () => {
      combat.indoorShade = !combat.indoorShade;
      syncAttributesAndInspector();
      showToast(
        combat.indoorShade
          ? 'Shaded Interior — Auto-Exposure Adapting'
          : 'Bright Coastal Midday Sun'
      );
      render();
    });
  }

  if (btnToggleTacSprint) {
    btnToggleTacSprint.addEventListener('click', () => {
      combat.tacSprint = !combat.tacSprint;
      if (combat.tacSprint) {
        combat.adsActive = false;
        combat.crouched = false;
      }
      syncAttributesAndInspector();
      showToast(combat.tacSprint ? 'Tactical Sprint Engaged' : 'Combat Ready Stance');
      render();
    });
  }

  if (btnToggleTempered) {
    btnToggleTempered.addEventListener('click', () => {
      combat.tempered = !combat.tempered;
      combat.armorPlates = combat.tempered ? 2 : 3;
      syncAttributesAndInspector();
      showToast(combat.tempered ? 'Tempered Perk: 2 Orange Armor Plates' : 'Standard Armor: 3 Cyan Plates');
      render();
    });
  }

  if (btnExportCfg) {
    btnExportCfg.addEventListener('click', () => {
      const cfgText = serializeG68HudCfg(config);
      const blob = new Blob([cfgText], { type: 'text/plain;charset=utf-8' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = 'hud_custom_layout.cfg';
      document.body.appendChild(a);
      a.click();
      a.remove();
      URL.revokeObjectURL(url);
      showToast('Exported hud_custom_layout.cfg');
    });
  }

  selWidget.addEventListener('change', (e) => {
    selectedId = e.target.value;
    syncAttributesAndInspector();
    render();
  });

  rngScale.addEventListener('input', (e) => {
    const val = Number(e.target.value) / 100;
    config = setWidgetScale(config, selectedId, val);
    syncAttributesAndInspector();
    render();
  });

  rngOpacity.addEventListener('input', (e) => {
    const val = Number(e.target.value) / 100;
    config = setWidgetOpacity(config, selectedId, val);
    syncAttributesAndInspector();
    render();
  });

  btnVisible.addEventListener('click', () => {
    config = toggleWidgetVisible(config, selectedId);
    syncAttributesAndInspector();
    render();
  });

  btnGrid.addEventListener('click', () => {
    config = cloneConfig(config);
    config.snapToGrid = !config.snapToGrid;
    syncAttributesAndInspector();
    render();
  });

  for (const pb of presetBtns) {
    pb.addEventListener('click', () => {
      config = applyPreset(config, pb.dataset.presetId);
      syncAttributesAndInspector();
      render();
    });
  }

  btnReset.addEventListener('click', () => {
    config = applyPreset(config, 'wzm_default');
    syncAttributesAndInspector();
    render();
  });

  btnCancel.addEventListener('click', cancelCustomizer);
  btnSave.addEventListener('click', saveAndExitCustomizer);

  // Keyboard shortcuts matching desktop C++ engine (H = Customizer, R = Reload, Shift = Tac Sprint, Esc = Cancel)
  window.addEventListener('keydown', (e) => {
    if (e.target && ['INPUT', 'SELECT', 'TEXTAREA'].includes(e.target.tagName)) return;
    if (e.key === 'h' || e.key === 'H') {
      if (mode === 'customizing') saveAndExitCustomizer();
      else enterCustomizer();
    } else if (e.key === 'Escape' && mode === 'customizing') {
      cancelCustomizer();
    } else if ((e.key === 'r' || e.key === 'R') && mode === 'playing') {
      triggerPlayAction('reload', 0);
    } else if (e.key === 'Shift' && mode === 'playing') {
      combat.tacSprint = !combat.tacSprint;
      if (combat.tacSprint) combat.adsActive = false;
      syncAttributesAndInspector();
    }
  });

  const ro = new ResizeObserver(() => resizeCanvas());
  ro.observe(stage);

  syncAttributesAndInspector();
  resizeCanvas();
  startLoop();

  return {
    setActive(active) {
      if (active) {
        resizeCanvas();
        startLoop();
      } else {
        stopLoop();
      }
    },
  };
}
