// Shared 1:1 pure logic mirroring engine/gameplay/HudCustomization.hpp/.cpp
// Used by both the live browser HUD Studio and node:test unit tests.

export const FORMAT_VERSION = 1;
export const MIN_NORM_X = 0.035;
export const MAX_NORM_X = 0.965;
export const MIN_NORM_Y = 0.045;
export const MAX_NORM_Y = 0.955;
export const MIN_SCALE = 0.55;
export const MAX_SCALE = 1.65;
export const MIN_OPACITY = 0.20;
export const MAX_OPACITY = 1.00;
export const GRID_STEP = 0.01;

export const HUD_WIDGETS = [
  { id: 'leftFire',     index: 0,  label: 'LEFT FIRE',          canHide: true,  kind: 'circle', baseR: 0.056 },
  { id: 'moveJoystick', index: 1,  label: 'MOVE JOYSTICK',      canHide: true,  kind: 'circle', baseR: 0.095 },
  { id: 'inspect',      index: 2,  label: 'WEAPON INSPECT',     canHide: true,  kind: 'circle', baseR: 0.044 },
  { id: 'backpack',     index: 3,  label: 'BACKPACK / ARMORY',  canHide: true,  kind: 'circle', baseR: 0.044 },
  { id: 'ping',         index: 4,  label: 'PING / MARKER',      canHide: true,  kind: 'circle', baseR: 0.040 },
  { id: 'weaponDock',   index: 5,  label: 'WEAPON & AMMO DOCK', canHide: false, kind: 'rect',   baseW: 0.370, baseH: 0.145 },
  { id: 'reload',       index: 6,  label: 'RELOAD',             canHide: true,  kind: 'circle', baseR: 0.043 },
  { id: 'armorPlate',   index: 7,  label: 'ARMOR PLATE',        canHide: true,  kind: 'circle', baseR: 0.039 },
  { id: 'rightFire',    index: 8,  label: 'RIGHT FIRE',         canHide: true,  kind: 'circle', baseR: 0.062 },
  { id: 'adsScope',     index: 9,  label: 'ADS / SCOPE',        canHide: true,  kind: 'circle', baseR: 0.062 },
  { id: 'scorestreak',  index: 10, label: 'UAV / TAC BOOST',    canHide: true,  kind: 'circle', baseR: 0.046 },
  { id: 'jump',         index: 11, label: 'JUMP / MANTLE',      canHide: true,  kind: 'circle', baseR: 0.048 },
  { id: 'crouch',       index: 12, label: 'CROUCH / SLIDE',     canHide: true,  kind: 'circle', baseR: 0.048 },
  { id: 'menuButton',   index: 13, label: 'MENU / SETTINGS',    canHide: false, kind: 'circle', baseR: 0.033 },
  { id: 'minimap',      index: 14, label: 'TACTICAL MINIMAP',   canHide: true,  kind: 'rect',   baseW: 0.156, baseH: 0.330 },
  { id: 'squadPanel',   index: 15, label: 'SQUAD & STATS',      canHide: true,  kind: 'rect',   baseW: 0.220, baseH: 0.275 },
  { id: 'compass',      index: 16, label: 'TOP COMPASS',        canHide: true,  kind: 'rect',   baseW: 0.340, baseH: 0.068 },
];

export const HUD_WIDGET_BY_ID = Object.fromEntries(HUD_WIDGETS.map((w) => [w.id, w]));

export const HUD_PRESETS = [
  { id: 'wzm_default',      index: 0, label: 'WZM 2-FINGER' },
  { id: 'four_finger_claw', index: 1, label: '4-FINGER CLAW' },
  { id: 'compact_edge',     index: 2, label: 'COMPACT EDGE' },
];

export function clamp(value, min, max) {
  return Math.max(min, Math.min(max, value));
}

export function snapCoord(value, snapEnabled) {
  if (!snapEnabled) return value;
  return Math.round(value / GRID_STEP) * GRID_STEP;
}

export function widgetCanHide(widgetId) {
  const def = HUD_WIDGET_BY_ID[widgetId];
  return def ? def.canHide : true;
}

export function createPresetConfig(presetId = 'wzm_default') {
  const validPreset = HUD_PRESETS.some((p) => p.id === presetId) ? presetId : 'wzm_default';
  const widgets = {
    squadPanel:   { posX: 0.135, posY: 0.145, scale: 1.00, opacity: 0.94, visible: true },
    compass:      { posX: 0.495, posY: 0.042, scale: 1.00, opacity: 0.94, visible: true },
    menuButton:   { posX: 0.782, posY: 0.048, scale: 1.00, opacity: 0.90, visible: true },
    minimap:      { posX: 0.880, posY: 0.175, scale: 1.00, opacity: 0.94, visible: true },

    leftFire:     { posX: 0.075, posY: 0.565, scale: 1.00, opacity: 0.88, visible: true },
    moveJoystick: { posX: 0.155, posY: 0.745, scale: 1.00, opacity: 0.78, visible: true },
    inspect:      { posX: 0.068, posY: 0.835, scale: 1.00, opacity: 0.88, visible: true },
    backpack:     { posX: 0.068, posY: 0.945, scale: 1.00, opacity: 0.90, visible: true },

    ping:         { posX: 0.282, posY: 0.945, scale: 0.96, opacity: 0.90, visible: true },
    weaponDock:   { posX: 0.488, posY: 0.918, scale: 1.00, opacity: 0.94, visible: true },
    reload:       { posX: 0.668, posY: 0.922, scale: 0.98, opacity: 0.90, visible: true },
    armorPlate:   { posX: 0.718, posY: 0.942, scale: 0.92, opacity: 0.90, visible: true },

    adsScope:     { posX: 0.854, posY: 0.525, scale: 1.08, opacity: 0.90, visible: true },
    rightFire:    { posX: 0.838, posY: 0.742, scale: 1.10, opacity: 0.90, visible: true },
    scorestreak:  { posX: 0.926, posY: 0.488, scale: 0.96, opacity: 0.86, visible: true },
    jump:         { posX: 0.926, posY: 0.752, scale: 0.98, opacity: 0.90, visible: true },
    crouch:       { posX: 0.926, posY: 0.892, scale: 0.98, opacity: 0.90, visible: true },
  };

  if (validPreset === 'four_finger_claw') {
    Object.assign(widgets, {
      squadPanel:   { posX: 0.235, posY: 0.145, scale: 0.88, opacity: 0.86, visible: true },
      leftFire:     { posX: 0.088, posY: 0.245, scale: 1.24, opacity: 0.92, visible: true },
      moveJoystick: { posX: 0.135, posY: 0.755, scale: 1.00, opacity: 0.76, visible: true },
      inspect:      { posX: 0.062, posY: 0.840, scale: 0.90, opacity: 0.84, visible: true },
      backpack:     { posX: 0.062, posY: 0.942, scale: 0.92, opacity: 0.88, visible: true },
      adsScope:     { posX: 0.915, posY: 0.435, scale: 1.18, opacity: 0.92, visible: true },
      jump:         { posX: 0.842, posY: 0.435, scale: 1.06, opacity: 0.90, visible: true },
      crouch:       { posX: 0.915, posY: 0.625, scale: 1.06, opacity: 0.90, visible: true },
      rightFire:    { posX: 0.835, posY: 0.765, scale: 1.04, opacity: 0.86, visible: true },
      reload:       { posX: 0.915, posY: 0.805, scale: 1.00, opacity: 0.90, visible: true },
      armorPlate:   { posX: 0.755, posY: 0.922, scale: 0.94, opacity: 0.90, visible: true },
      scorestreak:  { posX: 0.768, posY: 0.560, scale: 0.88, opacity: 0.84, visible: true },
    });
  } else if (validPreset === 'compact_edge') {
    Object.assign(widgets, {
      squadPanel:   { posX: 0.125, posY: 0.135, scale: 0.86, opacity: 0.84, visible: true },
      minimap:      { posX: 0.892, posY: 0.160, scale: 0.88, opacity: 0.88, visible: true },
      menuButton:   { posX: 0.804, posY: 0.048, scale: 0.92, opacity: 0.86, visible: true },
      leftFire:     { posX: 0.066, posY: 0.585, scale: 0.92, opacity: 0.82, visible: true },
      moveJoystick: { posX: 0.145, posY: 0.770, scale: 0.92, opacity: 0.70, visible: true },
      inspect:      { posX: 0.060, posY: 0.845, scale: 0.86, opacity: 0.82, visible: true },
      backpack:     { posX: 0.060, posY: 0.945, scale: 0.88, opacity: 0.84, visible: true },
      weaponDock:   { posX: 0.488, posY: 0.926, scale: 0.92, opacity: 0.90, visible: true },
      ping:         { posX: 0.296, posY: 0.945, scale: 0.88, opacity: 0.84, visible: true },
      reload:       { posX: 0.658, posY: 0.926, scale: 0.90, opacity: 0.86, visible: true },
      armorPlate:   { posX: 0.706, posY: 0.944, scale: 0.86, opacity: 0.86, visible: true },
      adsScope:     { posX: 0.862, posY: 0.560, scale: 0.96, opacity: 0.84, visible: true },
      rightFire:    { posX: 0.848, posY: 0.765, scale: 1.00, opacity: 0.86, visible: true },
      scorestreak:  { posX: 0.935, posY: 0.520, scale: 0.86, opacity: 0.80, visible: true },
      jump:         { posX: 0.935, posY: 0.770, scale: 0.90, opacity: 0.84, visible: true },
      crouch:       { posX: 0.935, posY: 0.900, scale: 0.90, opacity: 0.84, visible: true },
    });
  }

  return clampConfig({
    activePreset: validPreset,
    snapToGrid: true,
    showTouchOnDesktop: true,
    widgets,
  });
}

export function cloneConfig(cfg) {
  const widgets = {};
  for (const def of HUD_WIDGETS) {
    const src = cfg?.widgets?.[def.id];
    widgets[def.id] = src
      ? { posX: src.posX, posY: src.posY, scale: src.scale, opacity: src.opacity, visible: Boolean(src.visible) }
      : { posX: 0.5, posY: 0.5, scale: 1.0, opacity: 0.9, visible: true };
  }
  return clampConfig({
    activePreset: cfg?.activePreset || 'wzm_default',
    snapToGrid: cfg?.snapToGrid !== false,
    showTouchOnDesktop: cfg?.showTouchOnDesktop !== false,
    widgets,
  });
}

export function clampConfig(cfg) {
  const validPreset = HUD_PRESETS.some((p) => p.id === cfg.activePreset)
    ? cfg.activePreset
    : 'wzm_default';
  const fallback = validPreset === 'wzm_default' ? null : null;
  const outWidgets = {};
  for (const def of HUD_WIDGETS) {
    const w = cfg.widgets?.[def.id] || { posX: 0.5, posY: 0.5, scale: 1.0, opacity: 0.9, visible: true };
    outWidgets[def.id] = {
      posX: clamp(Number.isFinite(w.posX) ? w.posX : 0.5, MIN_NORM_X, MAX_NORM_X),
      posY: clamp(Number.isFinite(w.posY) ? w.posY : 0.5, MIN_NORM_Y, MAX_NORM_Y),
      scale: clamp(Number.isFinite(w.scale) ? w.scale : 1.0, MIN_SCALE, MAX_SCALE),
      opacity: clamp(Number.isFinite(w.opacity) ? w.opacity : 0.9, MIN_OPACITY, MAX_OPACITY),
      visible: def.canHide ? Boolean(w.visible) : true,
    };
  }
  void fallback;
  return {
    activePreset: validPreset,
    snapToGrid: Boolean(cfg.snapToGrid),
    showTouchOnDesktop: Boolean(cfg.showTouchOnDesktop),
    widgets: outWidgets,
  };
}

export function applyPreset(cfg, presetId) {
  const next = createPresetConfig(presetId);
  next.snapToGrid = Boolean(cfg.snapToGrid);
  next.showTouchOnDesktop = Boolean(cfg.showTouchOnDesktop);
  return next;
}

export function setWidgetPosition(cfg, widgetId, normX, normY) {
  if (!HUD_WIDGET_BY_ID[widgetId]) return cfg;
  const next = cloneConfig(cfg);
  next.widgets[widgetId].posX = clamp(snapCoord(normX, next.snapToGrid), MIN_NORM_X, MAX_NORM_X);
  next.widgets[widgetId].posY = clamp(snapCoord(normY, next.snapToGrid), MIN_NORM_Y, MAX_NORM_Y);
  return next;
}

export function setWidgetScale(cfg, widgetId, scale) {
  if (!HUD_WIDGET_BY_ID[widgetId]) return cfg;
  const next = cloneConfig(cfg);
  next.widgets[widgetId].scale = clamp(Math.round(scale * 20) / 20, MIN_SCALE, MAX_SCALE);
  return next;
}

export function setWidgetOpacity(cfg, widgetId, opacity) {
  if (!HUD_WIDGET_BY_ID[widgetId]) return cfg;
  const next = cloneConfig(cfg);
  next.widgets[widgetId].opacity = clamp(Math.round(opacity * 20) / 20, MIN_OPACITY, MAX_OPACITY);
  return next;
}

export function toggleWidgetVisible(cfg, widgetId) {
  const def = HUD_WIDGET_BY_ID[widgetId];
  if (!def) return cfg;
  const next = cloneConfig(cfg);
  next.widgets[widgetId].visible = def.canHide ? !next.widgets[widgetId].visible : true;
  return next;
}

export function serializeG68HudCfg(cfg) {
  const c = clampConfig(cfg);
  const presetObj = HUD_PRESETS.find((p) => p.id === c.activePreset) || HUD_PRESETS[0];
  const lines = [
    `G68HUD ${FORMAT_VERSION} ${presetObj.index} ${c.snapToGrid ? 1 : 0} ${c.showTouchOnDesktop ? 1 : 0}`,
  ];
  for (const def of HUD_WIDGETS) {
    const w = c.widgets[def.id];
    lines.push(
      `W ${def.index} ${w.posX.toFixed(4)} ${w.posY.toFixed(4)} ${w.scale.toFixed(3)} ${w.opacity.toFixed(3)} ${w.visible ? 1 : 0}`
    );
  }
  return lines.join('\n') + '\n';
}

export function deserializeG68HudCfg(text) {
  if (typeof text !== 'string' || text.length < 8 || text.length > 16384) return null;
  const lines = text.split(/\r?\n/).map((l) => l.trim()).filter(Boolean);
  if (lines.length === 0) return null;
  const header = lines[0].split(/\s+/);
  if (header[0] !== 'G68HUD' || header.length < 4) return null;
  const ver = Number(header[1]);
  const presetIdx = Number(header[2]);
  const snap = Number(header[3]);
  const showDesk = header.length >= 5 ? Number(header[4]) : 1;
  if (ver !== FORMAT_VERSION) return null;

  const presetObj = HUD_PRESETS[presetIdx] || HUD_PRESETS[0];
  const loaded = createPresetConfig(presetObj.id);
  loaded.snapToGrid = snap !== 0;
  loaded.showTouchOnDesktop = showDesk !== 0;

  let parsed = 0;
  for (let i = 1; i < lines.length; i++) {
    const parts = lines[i].split(/\s+/);
    if (parts[0] !== 'W' || parts.length < 7) continue;
    const idx = Number(parts[1]);
    const def = HUD_WIDGETS[idx];
    if (!def) continue;
    const px = Number(parts[2]);
    const py = Number(parts[3]);
    const sc = Number(parts[4]);
    const op = Number(parts[5]);
    const vis = Number(parts[6]);
    if (![px, py, sc, op].every(Number.isFinite)) continue;
    loaded.widgets[def.id] = { posX: px, posY: py, scale: sc, opacity: op, visible: vis !== 0 };
    parsed++;
  }
  if (parsed === 0) return null;
  return clampConfig(loaded);
}

export function computeWidgetRects(width, height, cfg) {
  const c = clampConfig(cfg);
  const minDim = Math.min(width, height);
  const rects = {};
  for (const def of HUD_WIDGETS) {
    const w = c.widgets[def.id];
    const cx = w.posX * width;
    const cy = w.posY * height;
    if (def.kind === 'circle') {
      const r = def.baseR * minDim * w.scale;
      rects[def.id] = {
        id: def.id,
        kind: 'circle',
        cx,
        cy,
        r,
        x: cx - r,
        y: cy - r,
        w: r * 2,
        h: r * 2,
        scale: w.scale,
        opacity: w.opacity,
        visible: w.visible,
      };
    } else {
      let rw = def.baseW * width * w.scale;
      let rh = def.baseH * height * w.scale;
      if (def.id === 'minimap') {
        const mapSide = clamp(minDim * 0.255 * w.scale, 108, 224);
        rw = mapSide;
        rh = mapSide + 32 * w.scale;
      } else if (def.id === 'weaponDock') {
        rw = clamp(width * 0.305 * w.scale, 285 * w.scale, 435 * w.scale);
        rh = clamp(height * 0.140 * w.scale, 86 * w.scale, 124 * w.scale);
      } else if (def.id === 'squadPanel') {
        rw = clamp(width * 0.205 * w.scale, 200 * w.scale, 310 * w.scale);
        rh = clamp(height * 0.255 * w.scale, 145 * w.scale, 225 * w.scale);
      } else if (def.id === 'compass') {
        rw = clamp(width * 0.330 * w.scale, 240 * w.scale, 460 * w.scale);
        rh = clamp(height * 0.064 * w.scale, 34 * w.scale, 56 * w.scale);
      }
      rects[def.id] = {
        id: def.id,
        kind: 'rect',
        cx,
        cy,
        r: 0,
        x: cx - rw * 0.5,
        y: cy - rh * 0.5,
        w: rw,
        h: rh,
        scale: w.scale,
        opacity: w.opacity,
        visible: w.visible,
      };
    }
  }
  return rects;
}

export function hitTestWidget(px, py, rects, includeHidden = false) {
  // Prioritize smaller circular controls over large rectangular docks when overlapping
  const order = [...HUD_WIDGETS].sort((a, b) => {
    if (a.kind !== b.kind) return a.kind === 'circle' ? -1 : 1;
    return 0;
  });
  for (const def of order) {
    const r = rects[def.id];
    if (!r) continue;
    if (!includeHidden && !r.visible) continue;
    if (r.kind === 'circle') {
      const dx = px - r.cx;
      const dy = py - r.cy;
      if (dx * dx + dy * dy <= (r.r + 6) * (r.r + 6)) return def.id;
    } else {
      if (px >= r.x - 4 && px <= r.x + r.w + 4 && py >= r.y - 4 && py <= r.y + r.h + 4) {
        return def.id;
      }
    }
  }
  return null;
}
