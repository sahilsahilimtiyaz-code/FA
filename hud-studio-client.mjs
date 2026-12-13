import {
  HUD_WIDGETS,
  HUD_WIDGET_BY_ID,
  HUD_PRESETS,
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

export function initHudStudio() {
  const stage = document.getElementById('hudStudioStage');
  const canvas = document.getElementById('hudCanvas');
  if (!stage || !canvas) return;
  const ctx = canvas.getContext('2d');

  // Accessible DOM controls
  const btnCustomize = document.getElementById('btnCustomizeHud');
  const btnToggleTempered = document.getElementById('btnToggleTempered');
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

  // Live tactical combat preview state
  const combat = {
    yawDeg: 315, // NW dead-center under gold caret just like reference screenshot
    activeSlot: 1, // 0 = secondary sniper, 1 = primary SMG/AR (active olive green)
    weapons: [
      { name: 'KAR98K', mode: 'SEMI', ammo: 5, mag: 5, reserve: 40, kind: 'sniper' },
      { name: 'STRIKER 9', mode: 'AUTO', ammo: 30, mag: 30, reserve: 150, kind: 'smg' },
    ],
    health: 100,
    armorPlates: 3, // 3 cyan segments (or 2 orange tempered)
    tempered: false,
    plateReserve: 3,
    tacticalCount: 1,
    lethalCount: 2,
    cash: 16550,
    gasSeconds: 33,
    adsActive: false,
    crouched: false,
    muzzleFlash: 0,
    recoilKick: 0,
    inspectTimer: 0,
    uavTimer: 0,
    pingTimer: 0,
    jumpOffset: 0,
    joyX: 0,
    joyY: 0,
    toastText: '',
    toastTimer: 0,
  };

  let rafId = 0;
  let lastTime = 0;

  function showToast(msg) {
    combat.toastText = msg;
    combat.toastTimer = 1.6;
    if (statusBanner) statusBanner.textContent = msg;
    scheduleAnim();
  }

  function syncAttributesAndInspector() {
    stage.dataset.mode = mode;
    stage.dataset.preset = config.activePreset;
    stage.dataset.selectedWidget = selectedId;

    inspector.hidden = mode !== 'customizing';
    btnCustomize.setAttribute('aria-pressed', mode === 'customizing' ? 'true' : 'false');
    btnCustomize.textContent = mode === 'customizing' ? 'Editing HUD Layout' : 'Customize HUD';

    if (btnToggleTempered) {
      btnToggleTempered.setAttribute('aria-pressed', combat.tempered ? 'true' : 'false');
      btnToggleTempered.textContent = combat.tempered ? 'Armor: Tempered (2 Orange)' : 'Armor: Standard (3 Cyan)';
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

  function isAnimating() {
    return (
      combat.muzzleFlash > 0.005 ||
      combat.recoilKick > 0.005 ||
      combat.inspectTimer > 0.005 ||
      combat.uavTimer > 0.005 ||
      combat.pingTimer > 0.005 ||
      combat.jumpOffset > 0.005 ||
      combat.toastTimer > 0.005
    );
  }

  function scheduleAnim() {
    if (rafId) return;
    lastTime = performance.now();
    rafId = requestAnimationFrame(tick);
  }

  function tick(now) {
    rafId = 0;
    const dt = Math.min(0.05, Math.max(0.001, (now - lastTime) / 1000));
    lastTime = now;

    combat.muzzleFlash = Math.max(0, combat.muzzleFlash - dt * 9.0);
    combat.recoilKick = Math.max(0, combat.recoilKick - dt * 5.5);
    combat.inspectTimer = Math.max(0, combat.inspectTimer - dt);
    combat.uavTimer = Math.max(0, combat.uavTimer - dt);
    combat.pingTimer = Math.max(0, combat.pingTimer - dt);
    combat.jumpOffset = Math.max(0, combat.jumpOffset - dt * 3.8);
    combat.toastTimer = Math.max(0, combat.toastTimer - dt);

    render();
    if (isAnimating()) {
      rafId = requestAnimationFrame(tick);
    }
  }

  // ---------------------------------------------------------------------------
  // Scene backdrop: Snowy alpine mountain, dam, industrial silos, concrete roof
  // + 1P dark tactical rifle with holo-sight (matching reference screenshot)
  // ---------------------------------------------------------------------------
  function drawBackdrop(w, h) {
    const horizon = h * 0.43 + combat.jumpOffset * 18 - combat.recoilKick * 8;

    // Crisp alpine winter sky
    const sky = ctx.createLinearGradient(0, 0, 0, horizon + h * 0.15);
    sky.addColorStop(0.0, '#778ea5');
    sky.addColorStop(0.38, '#a8b9cb');
    sky.addColorStop(0.72, '#d4dde8');
    sky.addColorStop(1.0, '#9aa4ae');
    ctx.fillStyle = sky;
    ctx.fillRect(0, 0, w, horizon + h * 0.15);

    // Distant snowy alpine mountain ridge
    ctx.beginPath();
    ctx.moveTo(0, horizon);
    ctx.lineTo(w * 0.08, horizon - h * 0.07);
    ctx.lineTo(w * 0.22, horizon - h * 0.09);
    ctx.lineTo(w * 0.34, horizon - h * 0.14);
    ctx.lineTo(w * 0.45, horizon - h * 0.19);
    ctx.lineTo(w * 0.56, horizon - h * 0.12);
    ctx.lineTo(w * 0.70, horizon - h * 0.08);
    ctx.lineTo(w * 0.85, horizon - h * 0.13);
    ctx.lineTo(w, horizon - h * 0.09);
    ctx.lineTo(w, horizon + 8);
    ctx.closePath();
    const mtn = ctx.createLinearGradient(0, horizon - h * 0.2, 0, horizon);
    mtn.addColorStop(0, '#eef3f8');
    mtn.addColorStop(0.55, '#b6c2cf');
    mtn.addColorStop(1, '#798591');
    ctx.fillStyle = mtn;
    ctx.fill();

    // Subtle rock ridge shadow strokes on mountain
    ctx.fillStyle = 'rgba(54, 66, 80, 0.42)';
    ctx.beginPath();
    ctx.moveTo(w * 0.45, horizon - h * 0.19);
    ctx.lineTo(w * 0.49, horizon - h * 0.10);
    ctx.lineTo(w * 0.42, horizon - h * 0.08);
    ctx.closePath();
    ctx.fill();

    // Concrete dam wall & hangars on midground
    ctx.fillStyle = '#6c747e';
    ctx.fillRect(w * 0.55, horizon - h * 0.04, w * 0.20, h * 0.09);
    ctx.fillStyle = '#535b64';
    for (let i = 0; i < 6; i++) {
      ctx.fillRect(w * (0.565 + i * 0.028), horizon - h * 0.032, w * 0.011, h * 0.075);
    }

    // Quonset hangar dome + industrial silos on left-center
    ctx.fillStyle = '#adb5be';
    ctx.beginPath();
    ctx.ellipse(w * 0.44, horizon + h * 0.04, w * 0.085, h * 0.075, 0, Math.PI, 0);
    ctx.fill();
    ctx.fillStyle = '#8d969f';
    ctx.fillRect(w * 0.23, horizon - h * 0.01, w * 0.075, h * 0.10);
    ctx.fillRect(w * 0.315, horizon + h * 0.015, w * 0.06, h * 0.075);

    // Left perimeter concrete compound wall
    ctx.fillStyle = '#8b8d8a';
    ctx.fillRect(0, horizon + h * 0.02, w * 0.33, h * 0.13);
    ctx.strokeStyle = 'rgba(40,44,48,0.35)';
    ctx.lineWidth = 1.5;
    for (let x = 0; x < w * 0.33; x += w * 0.04) {
      ctx.beginPath();
      ctx.moveTo(x, horizon + h * 0.02);
      ctx.lineTo(x, horizon + h * 0.15);
      ctx.stroke();
    }

    // Center dark parapet ledge
    ctx.fillStyle = '#24272b';
    ctx.fillRect(w * 0.33, horizon + h * 0.085, w * 0.37, h * 0.055);
    ctx.fillStyle = '#383d44';
    ctx.fillRect(w * 0.33, horizon + h * 0.085, w * 0.37, 4);

    // Concrete rooftop slab foreground
    const floor = ctx.createLinearGradient(0, horizon + h * 0.12, 0, h);
    floor.addColorStop(0, '#899096');
    floor.addColorStop(0.55, '#686f75');
    floor.addColorStop(1, '#4b5055');
    ctx.fillStyle = floor;
    ctx.fillRect(0, horizon + h * 0.12, w, h - (horizon + h * 0.12));

    // Rooftop expansion joint perspective lines
    ctx.strokeStyle = 'rgba(35, 38, 43, 0.35)';
    ctx.lineWidth = 1.5;
    for (let i = -2; i <= 5; i++) {
      ctx.beginPath();
      ctx.moveTo(w * (0.15 + i * 0.14), horizon + h * 0.12);
      ctx.lineTo(w * (-0.05 + i * 0.24), h);
      ctx.stroke();
    }

    // Right foreground brick pillar (like right side of screenshot)
    ctx.fillStyle = '#4e413b';
    ctx.fillRect(w * 0.88, horizon + h * 0.02, w * 0.075, h * 0.31);
    ctx.fillStyle = 'rgba(20, 16, 14, 0.35)';
    for (let y = horizon + h * 0.03; y < horizon + h * 0.32; y += 9) {
      ctx.fillRect(w * 0.88, y, w * 0.075, 2);
    }

    // Subtle teammate world tags on left midground (`1` green, `3` cyan)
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

    // 1P Tactical Rifle + Holo-Sight viewmodel silhouette (bottom right-center)
    ctx.save();
    const adsShiftX = combat.adsActive ? -w * 0.105 : 0;
    const adsShiftY = combat.adsActive ? -h * 0.075 : 0;
    const inspectTilt = combat.inspectTimer > 0 ? Math.sin(combat.inspectTimer * 4.2) * 0.22 : 0;
    const recoilY = combat.recoilKick * 16;
    const crouchY = combat.crouched ? 14 : 0;

    ctx.translate(w * 0.64 + adsShiftX, h * 0.72 + adsShiftY + recoilY + crouchY);
    ctx.rotate(inspectTilt);

    // Muzzle flash bloom
    if (combat.muzzleFlash > 0.05) {
      const fg = ctx.createRadialGradient(-w * 0.05, -h * 0.22, 4, -w * 0.05, -h * 0.22, 85 * combat.muzzleFlash);
      fg.addColorStop(0, `rgba(255, 240, 180, ${0.95 * combat.muzzleFlash})`);
      fg.addColorStop(0.45, `rgba(255, 155, 45, ${0.55 * combat.muzzleFlash})`);
      fg.addColorStop(1, 'rgba(255, 110, 20, 0)');
      ctx.fillStyle = fg;
      ctx.beginPath();
      ctx.arc(-w * 0.05, -h * 0.22, 85 * combat.muzzleFlash, 0, Math.PI * 2);
      ctx.fill();
    }

    // Left gloved support sleeve & hand under handguard
    ctx.fillStyle = '#20242a';
    ctx.beginPath();
    ctx.moveTo(-w * 0.16, h * 0.28);
    ctx.quadraticCurveTo(-w * 0.15, -h * 0.06, -w * 0.06, -h * 0.11);
    ctx.lineTo(w * 0.02, -h * 0.05);
    ctx.lineTo(-w * 0.05, h * 0.28);
    ctx.closePath();
    ctx.fill();

    // Receiver + upper handguard + stock
    const gunGrad = ctx.createLinearGradient(-w * 0.08, -h * 0.22, w * 0.16, h * 0.26);
    gunGrad.addColorStop(0, '#272c33');
    gunGrad.addColorStop(0.45, '#191c21');
    gunGrad.addColorStop(1, '#0e1014');
    ctx.fillStyle = gunGrad;
    ctx.beginPath();
    ctx.moveTo(-w * 0.06, -h * 0.16);
    ctx.lineTo(w * 0.05, -h * 0.14);
    ctx.lineTo(w * 0.22, h * 0.29);
    ctx.lineTo(w * 0.02, h * 0.29);
    ctx.lineTo(-w * 0.08, -h * 0.02);
    ctx.closePath();
    ctx.fill();

    // EOTech Holographic Sight housing
    const sightX = -w * 0.048;
    const sightY = -h * 0.255;
    const sightW = w * 0.088;
    const sightH = h * 0.125;
    ctx.fillStyle = '#17191d';
    roundRectPath(ctx, sightX, sightY, sightW, sightH, 12);
    ctx.fill();
    ctx.strokeStyle = 'rgba(255,255,255,0.14)';
    ctx.lineWidth = 1.5;
    ctx.stroke();

    // Holo-sight inner glass window + crisp red holographic reticle
    ctx.fillStyle = 'rgba(26, 38, 42, 0.42)';
    roundRectPath(ctx, sightX + sightW * 0.18, sightY + sightH * 0.14, sightW * 0.64, sightH * 0.62, 6);
    ctx.fill();
    const rcx = sightX + sightW * 0.5;
    const rcy = sightY + sightH * 0.45;
    ctx.strokeStyle = 'rgba(255, 62, 52, 0.85)';
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    ctx.arc(rcx, rcy, 8, 0, Math.PI * 2);
    ctx.stroke();
    ctx.fillStyle = '#ff4b40';
    ctx.beginPath();
    ctx.arc(rcx, rcy, 2, 0, Math.PI * 2);
    ctx.fill();

    ctx.restore();

    // Subtle dark bottom vignette so HUD bars stay razor legible
    const vig = ctx.createLinearGradient(0, h * 0.82, 0, h);
    vig.addColorStop(0, 'rgba(0,0,0,0)');
    vig.addColorStop(1, 'rgba(0,0,0,0.34)');
    ctx.fillStyle = vig;
    ctx.fillRect(0, h * 0.82, w, h * 0.18);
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

    // Crisp outer glass ring
    ctx.strokeStyle = active ? 'rgba(255, 214, 102, 0.92)' : 'rgba(255, 255, 255, 0.34)';
    ctx.lineWidth = Math.max(1.4, r.r * 0.045);
    ctx.stroke();

    // Subtle inner specular rim
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.12)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.arc(r.cx, r.cy, r.r * 0.88, 0, Math.PI * 2);
    ctx.stroke();
    ctx.restore();
  }

  // ---------------------------------------------------------------------------
  // Vector Icons Matching Screenshot 100%
  // ---------------------------------------------------------------------------
  function drawBulletIcon(cx, cy, s, alpha) {
    ctx.save();
    ctx.translate(cx, cy);
    ctx.rotate(Math.PI * 0.21);
    ctx.globalAlpha = alpha;
    ctx.fillStyle = '#f8fafc';
    // Casing
    roundRectPath(ctx, -s * 0.52, -s * 0.15, s * 0.66, s * 0.30, s * 0.06);
    ctx.fill();
    // Pointed tip
    ctx.beginPath();
    ctx.moveTo(s * 0.14, -s * 0.15);
    ctx.quadraticCurveTo(s * 0.46, -s * 0.12, s * 0.64, 0);
    ctx.quadraticCurveTo(s * 0.46, s * 0.12, s * 0.14, s * 0.15);
    ctx.closePath();
    ctx.fill();
    // Rim groove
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
    // 4 inward ticks
    const tIn = s * 0.24;
    const tOut = s * 0.72;
    const dirs = [[1, 0], [-1, 0], [0, 1], [0, -1]];
    for (const [dx, dy] of dirs) {
      ctx.beginPath();
      ctx.moveTo(dx * tIn, dy * tIn);
      ctx.lineTo(dx * tOut, dy * tOut);
      ctx.stroke();
    }
    // Center dot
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
    // Fuselage
    ctx.beginPath();
    ctx.moveTo(-s * 0.52, 0);
    ctx.lineTo(s * 0.54, -s * 0.06);
    ctx.lineTo(s * 0.54, s * 0.06);
    ctx.closePath();
    ctx.fill();
    // Swept wings
    ctx.beginPath();
    ctx.moveTo(-s * 0.04, 0);
    ctx.lineTo(s * 0.18, -s * 0.56);
    ctx.lineTo(s * 0.28, -s * 0.52);
    ctx.lineTo(s * 0.12, 0);
    ctx.lineTo(s * 0.28, s * 0.52);
    ctx.lineTo(s * 0.18, s * 0.56);
    ctx.closePath();
    ctx.fill();
    // V-Tail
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
    // Head
    ctx.beginPath();
    ctx.arc(s * 0.04, -s * 0.38, s * 0.13, 0, Math.PI * 2);
    ctx.fill();
    // Torso & legs (mid-air vault silhouette)
    ctx.beginPath();
    ctx.moveTo(s * 0.02, -s * 0.24);
    ctx.lineTo(-s * 0.06, s * 0.12);
    ctx.lineTo(s * 0.24, s * 0.26);
    ctx.lineTo(s * 0.16, s * 0.50);
    ctx.moveTo(-s * 0.06, s * 0.12);
    ctx.lineTo(-s * 0.30, s * 0.36);
    ctx.stroke();
    // Arms holding rifle forward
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
    // Head
    ctx.beginPath();
    ctx.arc(s * 0.08, -s * 0.30, s * 0.13, 0, Math.PI * 2);
    ctx.fill();
    // Kneeling torso + bent knee
    ctx.beginPath();
    ctx.moveTo(s * 0.06, -s * 0.16);
    ctx.lineTo(s * 0.06, s * 0.18);
    ctx.lineTo(-s * 0.22, s * 0.20);
    ctx.lineTo(-s * 0.22, s * 0.46);
    ctx.moveTo(s * 0.06, s * 0.18);
    ctx.lineTo(s * 0.24, s * 0.46);
    ctx.lineTo(s * 0.40, s * 0.46);
    ctx.stroke();
    // Aimed rifle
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
    // Small rifle top
    ctx.fillRect(-s * 0.36, -s * 0.32, s * 0.68, s * 0.14);
    ctx.fillRect(s * 0.12, -s * 0.18, s * 0.10, s * 0.16);
    // Eye underneath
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
    // Top handle
    ctx.beginPath();
    ctx.arc(0, -s * 0.36, s * 0.16, Math.PI, 0);
    ctx.stroke();
    // Main pack body
    roundRectPath(ctx, -s * 0.36, -s * 0.32, s * 0.72, s * 0.76, s * 0.14);
    ctx.stroke();
    // Front pocket + buckle straps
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
    // Circular reload arrow arc
    ctx.beginPath();
    ctx.arc(0, 0, s * 0.64, -Math.PI * 0.72, Math.PI * 0.62);
    ctx.stroke();
    // Arrowhead
    ctx.fillStyle = '#ffffff';
    ctx.beginPath();
    ctx.moveTo(s * 0.30, s * 0.56);
    ctx.lineTo(s * 0.10, s * 0.50);
    ctx.lineTo(s * 0.24, s * 0.72);
    ctx.closePath();
    ctx.fill();
    // Crisp double angled rounds inside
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
    // Plate rectangle inside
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
      // Long barrel + scope + stock
      ctx.fillRect(-w * 0.46, -h * 0.08, w * 0.92, h * 0.13);
      ctx.fillRect(-w * 0.16, -h * 0.28, w * 0.34, h * 0.14); // Scope
      ctx.fillRect(-w * 0.48, -h * 0.08, w * 0.22, h * 0.28); // Stock
      ctx.fillRect(-w * 0.06, h * 0.05, w * 0.08, h * 0.24);  // Mag
    } else {
      // Compact SMG / AR with optic + angled mag + stock
      ctx.fillRect(-w * 0.38, -h * 0.12, w * 0.72, h * 0.20);
      ctx.fillRect(w * 0.30, -h * 0.06, w * 0.16, h * 0.09);  // Barrel/muzzle
      ctx.fillRect(-w * 0.08, -h * 0.27, w * 0.18, h * 0.13); // Holo sight
      ctx.beginPath();
      ctx.moveTo(w * 0.04, h * 0.08);
      ctx.lineTo(w * 0.16, h * 0.08);
      ctx.lineTo(w * 0.22, h * 0.44);
      ctx.lineTo(w * 0.10, h * 0.44);
      ctx.closePath();
      ctx.fill();
      // Grip & Stock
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

    // Row 1: Match Stats Pill Row (Red parachute badge + Alive 9 · Teams 8 · Kills 2 · Spec 1)
    const rowH = 26 * sc;
    // Red parachute badge
    ctx.fillStyle = 'rgba(28, 32, 38, 0.72)';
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

    // Compact frosted stat counters
    const stats = [
      { icon: 'PAR', val: '9', x: 34 * sc },
      { icon: 'GRP', val: '8', x: 80 * sc },
      { icon: 'KIL', val: '2', x: 126 * sc },
      { icon: 'EYE', val: '1', x: 170 * sc },
    ];
    ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
    ctx.textBaseline = 'middle';
    for (const st of stats) {
      ctx.fillStyle = 'rgba(235, 242, 250, 0.22)';
      roundRectPath(ctx, x0 + st.x, y0 + 2 * sc, 38 * sc, 22 * sc, 10 * sc);
      ctx.fill();
      ctx.fillStyle = '#20262e';
      ctx.textAlign = 'right';
      ctx.fillText(st.val, x0 + st.x + 31 * sc, y0 + 13 * sc);
      ctx.fillStyle = '#ffffff';
      ctx.fillText(st.val, x0 + st.x + 30 * sc, y0 + 12 * sc);
      // Tiny white glyph on left of pill
      ctx.fillStyle = 'rgba(255,255,255,0.88)';
      ctx.beginPath();
      ctx.arc(x0 + st.x + 11 * sc, y0 + 12 * sc, 3.8 * sc, 0, Math.PI * 2);
      ctx.fill();
    }

    // 3 Squad Member Rows (exact match to uploaded screenshot)
    const squad = [
      { num: '2', color: '#e8d742', name: 'Antechx',    cash: `$${combat.cash}`, hp: combat.health / 100 },
      { num: '1', color: '#53d85d', name: 'Jassreet05', cash: '$14040',          hp: 0.94 },
      { num: '3', color: '#4ac6eb', name: 'Anurag',     cash: '$7700',           hp: 0.88 },
    ];
    let ry = y0 + 36 * sc;
    for (const m of squad) {
      // Soft frosted backdrop behind name + bar
      ctx.fillStyle = 'rgba(240, 246, 255, 0.24)';
      roundRectPath(ctx, x0 + 2 * sc, ry - 4 * sc, 198 * sc, 30 * sc, 8 * sc);
      ctx.fill();

      // Colored squad number circle
      ctx.fillStyle = m.color;
      ctx.beginPath();
      ctx.arc(x0 + 12 * sc, ry + 7 * sc, 8.5 * sc, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#111518';
      ctx.font = `800 ${Math.round(11 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'center';
      ctx.fillText(m.num, x0 + 12 * sc, ry + 7.5 * sc);

      // Player name
      ctx.font = `700 ${Math.round(13 * sc)}px system-ui, sans-serif`;
      ctx.textAlign = 'left';
      ctx.fillStyle = 'rgba(10,14,18,0.65)';
      ctx.fillText(m.name, x0 + 26 * sc + 1, ry + 8 * sc + 1);
      ctx.fillStyle = '#ffffff';
      ctx.fillText(m.name, x0 + 26 * sc, ry + 7.5 * sc);

      // Self-revive (+) icon under badge
      ctx.fillStyle = 'rgba(20,24,28,0.75)';
      ctx.beginPath();
      ctx.arc(x0 + 12 * sc, ry + 20 * sc, 5 * sc, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(x0 + 9.5 * sc, ry + 19 * sc, 5 * sc, 1.8 * sc);
      ctx.fillRect(x0 + 11.1 * sc, ry + 17.5 * sc, 1.8 * sc, 5 * sc);

      // Sleek white health bar
      const barW = 82 * sc;
      ctx.fillStyle = 'rgba(25, 30, 36, 0.55)';
      ctx.fillRect(x0 + 26 * sc, ry + 18 * sc, barW, 4.5 * sc);
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(x0 + 26 * sc, ry + 18 * sc, barW * m.hp, 4.5 * sc);

      // Cash amount on right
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

    // Borderless subtle gradient haze (no heavy box border, matching screenshot)
    const cg = ctx.createLinearGradient(r.x, r.cy, r.x + r.w, r.cy);
    cg.addColorStop(0, 'rgba(15, 20, 26, 0)');
    cg.addColorStop(0.25, 'rgba(15, 20, 26, 0.16)');
    cg.addColorStop(0.5, 'rgba(15, 20, 26, 0.22)');
    cg.addColorStop(0.75, 'rgba(15, 20, 26, 0.16)');
    cg.addColorStop(1, 'rgba(15, 20, 26, 0)');
    ctx.fillStyle = cg;
    ctx.fillRect(r.x, r.y, r.w, r.h);

    // Top gold caret
    ctx.fillStyle = '#e5bd36';
    ctx.beginPath();
    ctx.moveTo(r.cx, r.y + 8 * sc);
    ctx.lineTo(r.cx - 5 * sc, r.y + 1 * sc);
    ctx.lineTo(r.cx + 5 * sc, r.y + 1 * sc);
    ctx.closePath();
    ctx.fill();

    // Scrolling bearings (`W · 295 · NW [gold] · 335 · N · 20`) — evenly spaced with zero overlap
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
      let diff = ((m.deg - combat.yawDeg + 540) % 360) - 180;
      if (Math.abs(diff) > 56) continue;
      const mx = r.cx + diff * pxPerDeg;
      const isCenter = Math.abs(diff) < 8;
      const edgeFade = clamp(1 - Math.abs(diff) / 56, 0.15, 1);

      ctx.save();
      ctx.globalAlpha = r.opacity * edgeFade;
      if (isCenter) {
        ctx.font = `900 ${Math.round(24 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(20, 15, 5, 0.65)';
        ctx.fillText(m.label, mx + 1, r.cy + 4 * sc + 1);
        ctx.fillStyle = '#e2bb34';
        ctx.fillText(m.label, mx, r.cy + 4 * sc);
      } else if (m.cardinal) {
        ctx.font = `800 ${Math.round(16 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(15, 20, 26, 0.55)';
        ctx.fillText(m.label, mx + 1, r.cy + 4 * sc + 1);
        ctx.fillStyle = '#f1f5f9';
        ctx.fillText(m.label, mx, r.cy + 4 * sc);
      } else {
        ctx.font = `600 ${Math.round(12 * sc)}px system-ui, sans-serif`;
        ctx.fillStyle = 'rgba(240, 245, 250, 0.85)';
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

    // Square tactical map base
    ctx.save();
    ctx.beginPath();
    ctx.rect(mx, my, mapSide, mapSide);
    ctx.clip();

    ctx.fillStyle = '#737673';
    ctx.fillRect(mx, my, mapSide, mapSide);

    // Tactical roads & paved streets
    ctx.strokeStyle = '#9b9e99';
    ctx.lineWidth = mapSide * 0.085;
    ctx.beginPath();
    ctx.moveTo(mx + mapSide * 0.12, my + mapSide);
    ctx.lineTo(mx + mapSide * 0.55, my + mapSide * 0.42);
    ctx.lineTo(mx + mapSide * 0.92, my + mapSide * 0.02);
    ctx.stroke();

    ctx.beginPath();
    ctx.moveTo(mx, my + mapSide * 0.30);
    ctx.lineTo(mx + mapSide * 0.72, my + mapSide * 0.76);
    ctx.stroke();

    // Compound building footprints
    ctx.fillStyle = '#505350';
    ctx.fillRect(mx + mapSide * 0.14, my + mapSide * 0.10, mapSide * 0.24, mapSide * 0.16);
    ctx.fillRect(mx + mapSide * 0.10, my + mapSide * 0.52, mapSide * 0.26, mapSide * 0.22);
    ctx.fillRect(mx + mapSide * 0.45, my + mapSide * 0.62, mapSide * 0.20, mapSide * 0.18);
    ctx.fillRect(mx + mapSide * 0.62, my + mapSide * 0.22, mapSide * 0.18, mapSide * 0.14);

    // Translucent orange-red Gas Zone along outer right/bottom-right edge (exact screenshot look!)
    ctx.fillStyle = 'rgba(222, 74, 42, 0.62)';
    ctx.beginPath();
    ctx.moveTo(mx + mapSide * 0.96, my);
    ctx.lineTo(mx + mapSide, my);
    ctx.lineTo(mx + mapSide, my + mapSide);
    ctx.lineTo(mx + mapSide * 0.58, my + mapSide);
    ctx.quadraticCurveTo(mx + mapSide * 0.86, my + mapSide * 0.58, mx + mapSide * 0.96, my);
    ctx.closePath();
    ctx.fill();

    // White safe-zone boundary arc
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.82)';
    ctx.lineWidth = 1.6;
    ctx.beginPath();
    ctx.arc(mx + mapSide * 0.18, my + mapSide * 0.44, mapSide * 0.54, -Math.PI * 0.42, Math.PI * 0.46);
    ctx.stroke();

    // UAV sweep line if active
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

    // Enemy red UAV blips
    ctx.fillStyle = '#e83e32';
    ctx.beginPath();
    ctx.arc(mx + mapSide * 0.28, my + mapSide * 0.34, 4.2 * sc, 0, Math.PI * 2);
    ctx.fill();
    if (combat.uavTimer > 0) {
      ctx.beginPath();
      ctx.arc(mx + mapSide * 0.72, my + mapSide * 0.30, 4.5 * sc, 0, Math.PI * 2);
      ctx.fill();
    }

    // Teammate green `1` marker
    ctx.fillStyle = '#53d85d';
    ctx.beginPath();
    ctx.arc(mx + mapSide * 0.34, my + mapSide * 0.58, 7.5 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#0e140e';
    ctx.font = `800 ${Math.round(10 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText('1', mx + mapSide * 0.34, my + mapSide * 0.585);

    // Player yellow `2` arrow + FOV cone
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

    // Crisp subtle border around square map
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.34)';
    ctx.lineWidth = 1.2;
    ctx.strokeRect(mx, my, mapSide, mapSide);

    // Gas Zone Phase Badge (`2`) + Countdown (`0:33`) centered underneath map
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

    // 1) Left micro-stack: Armor/Self-Revive + Cash pill (`$16550`) above Ping area
    const cashX = x0 - 66 * sc;
    const cashY = y0 + 24 * sc;
    ctx.fillStyle = 'rgba(20, 24, 30, 0.58)';
    roundRectPath(ctx, cashX, cashY, 60 * sc, 21 * sc, 10 * sc);
    ctx.fill();
    ctx.fillStyle = '#ffffff';
    ctx.font = `800 ${Math.round(11 * sc)}px system-ui, sans-serif`;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`$${combat.cash}`, cashX + 30 * sc, cashY + 11 * sc);

    // Self-revive (+) mini icon above cash pill
    ctx.fillStyle = 'rgba(20,24,30,0.62)';
    ctx.beginPath();
    ctx.arc(cashX + 44 * sc, cashY - 12 * sc, 8 * sc, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(cashX + 40 * sc, cashY - 13 * sc, 8 * sc, 2 * sc);
    ctx.fillRect(cashX + 43 * sc, cashY - 16 * sc, 2 * sc, 8 * sc);

    // 2) Tactical (`1`) & Lethal (`2`) dark frosted square tiles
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

      // Grenade silhouette
      ctx.fillStyle = 'rgba(235, 240, 246, 0.88)';
      if (tile.kind === 'tac') {
        // Smoke / flash cylinder canister
        roundRectPath(ctx, tile.x + tileW * 0.34, tileY + tileH * 0.24, tileW * 0.28, tileH * 0.50, 3 * sc);
        ctx.fill();
        ctx.fillRect(tile.x + tileW * 0.40, tileY + tileH * 0.14, tileW * 0.16, tileH * 0.12);
      } else {
        // Frag / Semtex bulb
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

    // 3) Dual Weapon Slot Cards (Slot 0 dark w/ orange ticks | Slot 1 active olive-emerald w/ AUTO badge)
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
        g.addColorStop(0, 'rgba(84, 114, 72, 0.78)');
        g.addColorStop(1, 'rgba(54, 78, 48, 0.82)');
        ctx.fillStyle = g;
      } else {
        ctx.fillStyle = 'rgba(24, 28, 34, 0.74)';
      }
      roundRectPath(ctx, sx, slotY, slotW, slotH, 3 * sc);
      ctx.fill();
      ctx.strokeStyle = isAct ? 'rgba(218, 240, 198, 0.75)' : 'rgba(255, 255, 255, 0.22)';
      ctx.lineWidth = isAct ? 1.5 : 1;
      ctx.stroke();

      // Attachment rarity ticks on left edge of weapon card
      for (let t = 0; t < 5; t++) {
        ctx.fillStyle = isAct ? '#9ae67e' : '#e29832';
        ctx.fillRect(sx + 4 * sc, slotY + (6 + t * 7) * sc, 3.5 * sc, 4 * sc);
      }

      drawWeaponSilhouette(sx + slotW * 0.54, slotY + slotH * 0.50, slotW * 0.68, slotH * 0.72, wpn.kind, isAct);

      // AUTO / SEMI fire mode badge directly above active slot
      if (isAct) {
        ctx.fillStyle = 'rgba(22, 26, 32, 0.74)';
        roundRectPath(ctx, sx + 12 * sc, slotY - 19 * sc, 64 * sc, 16 * sc, 3 * sc);
        ctx.fill();
        ctx.fillStyle = '#ffffff';
        ctx.font = `800 ${Math.round(10 * sc)}px system-ui, sans-serif`;
        ctx.textAlign = 'center';
        ctx.fillText(wpn.mode, sx + 44 * sc, slotY - 10.5 * sc);
      }
    });

    // 4) Stacked Ammo Counter (`30` bold over `/150`) cleanly inside right edge of weaponDock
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

    // 5) Unified Bottom Health (White) & Armor Plates (3 Cyan or 2 Orange Tempered) Strip
    const barY = y0 + h - 10 * sc;
    const barH = 6.5 * sc;
    const hpW = w * 0.48;
    const armX = x0 + hpW + 8 * sc;
    const armTotalW = w * 0.49;

    // White Health Bar
    ctx.fillStyle = 'rgba(15, 18, 24, 0.58)';
    ctx.fillRect(x0 + 2 * sc, barY, hpW, barH);
    ctx.fillStyle = '#ffffff';
    ctx.fillRect(x0 + 2 * sc, barY, hpW * clamp(combat.health / 100, 0, 1), barH);

    // Segmented Armor Bar (3 Cyan Plates OR 2 Orange Tempered Plates)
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
    // Subtle dark veil to separate editable controls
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

    // Draw selection frames for all 17 widgets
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
        // Floating gold label badge above selected widget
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

    // Top HUD clusters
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

    // Left controls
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

      // Inner thumb knob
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

    // Bottom-center unified Warzone Mobile dock + Ping, Reload, Armor Plate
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
      drawFrostedButton(r, effOpacity(r), activePressId === 'reload', false);
      drawReloadIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
    }
    if (rects.armorPlate.visible || showHidden) {
      const r = rects.armorPlate;
      drawFrostedButton(r, effOpacity(r), activePressId === 'armorPlate', false);
      drawArmorVestIcon(r.cx, r.cy, r.r * 0.95, effOpacity(r));
      // Reserve plate count pill
      ctx.save();
      ctx.globalAlpha = effOpacity(r);
      ctx.fillStyle = '#ffffff';
      ctx.font = `800 ${Math.round(10 * r.scale)}px system-ui, sans-serif`;
      ctx.textAlign = 'center';
      ctx.fillText(String(combat.plateReserve), r.cx + r.r * 0.56, r.cy + r.r * 0.62);
      ctx.restore();
    }

    // Right controls (ADS, Right Fire, UAV, Jump, Crouch)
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

    // Live combat action toast (center upper-mid, subtle)
    if (combat.toastTimer > 0 && combat.toastText && mode === 'playing') {
      const alpha = clamp(combat.toastTimer * 1.4, 0, 1);
      ctx.save();
      ctx.globalAlpha = alpha;
      ctx.font = '700 12px system-ui, sans-serif';
      const tw = ctx.measureText(combat.toastText).width + 24;
      const tx = w * 0.5 - tw * 0.5;
      const ty = h * 0.125;
      ctx.fillStyle = 'rgba(16, 20, 26, 0.78)';
      roundRectPath(ctx, tx, ty, tw, 26, 4);
      ctx.fill();
      ctx.strokeStyle = 'rgba(242, 193, 68, 0.75)';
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
  // Play-Mode Interactive Actions when Clicking HUD Controls
  // ---------------------------------------------------------------------------
  function triggerPlayAction(widgetId, px) {
    const activeWpn = combat.weapons[combat.activeSlot];
    switch (widgetId) {
      case 'menuButton':
        enterCustomizer();
        break;
      case 'leftFire':
      case 'rightFire':
        if (activeWpn.ammo > 0) {
          activeWpn.ammo -= 1;
          combat.muzzleFlash = 1.0;
          combat.recoilKick = 1.0;
          combat.yawDeg = (combat.yawDeg + (Math.random() - 0.5) * 2.2 + 360) % 360;
          showToast(`${activeWpn.name} Fired (${activeWpn.ammo}/${activeWpn.reserve})`);
        } else {
          showToast('Magazine Empty — Tap Reload');
        }
        break;
      case 'adsScope':
        combat.adsActive = !combat.adsActive;
        showToast(combat.adsActive ? 'ADS Scope Engaged' : 'Hip-Fire Stance');
        break;
      case 'reload':
        if (activeWpn.ammo < activeWpn.mag && activeWpn.reserve > 0) {
          const need = Math.min(activeWpn.mag - activeWpn.ammo, activeWpn.reserve);
          activeWpn.ammo += need;
          activeWpn.reserve -= need;
          showToast(`Reloaded ${activeWpn.name} (${activeWpn.ammo}/${activeWpn.reserve})`);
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
        if (px < r.cx) {
          combat.activeSlot = combat.activeSlot === 0 ? 1 : 0;
          showToast(`Switched to ${combat.weapons[combat.activeSlot].name}`);
        } else {
          combat.activeSlot = combat.activeSlot === 0 ? 1 : 0;
          showToast(`Switched to ${combat.weapons[combat.activeSlot].name}`);
        }
        break;
      }
      case 'scorestreak':
        combat.uavTimer = 5.0;
        showToast('UAV Online — Sweeping Tactical Minimap');
        break;
      case 'jump':
        combat.jumpOffset = 1.0;
        showToast('Jump / Mantle');
        break;
      case 'crouch':
        combat.crouched = !combat.crouched;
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
  // Pointer Handling on Canvas (Drag-to-Move in Customizer | Interactive Play)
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
    }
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
    if (mode === 'playing' && activePressId === 'moveJoystick' && rects.moveJoystick) {
      const r = rects.moveJoystick;
      combat.joyX = clamp((x - r.cx) / r.r, -1, 1);
      combat.joyY = clamp((y - r.cy) / r.r, -1, 1);
      combat.yawDeg = (combat.yawDeg + combat.joyX * 1.4 + 360) % 360;
      render();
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

  // Keyboard shortcuts matching desktop C++ engine (H = Customizer, Esc = Cancel)
  window.addEventListener('keydown', (e) => {
    if (e.target && ['INPUT', 'SELECT', 'TEXTAREA'].includes(e.target.tagName)) return;
    if (e.key === 'h' || e.key === 'H') {
      if (mode === 'customizing') saveAndExitCustomizer();
      else enterCustomizer();
    } else if (e.key === 'Escape' && mode === 'customizing') {
      cancelCustomizer();
    }
  });

  const ro = new ResizeObserver(() => resizeCanvas());
  ro.observe(stage);

  syncAttributesAndInspector();
  resizeCanvas();
}
