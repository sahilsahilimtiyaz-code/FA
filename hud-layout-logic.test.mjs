import test from 'node:test';
import assert from 'node:assert/strict';
import {
  HUD_WIDGETS,
  HUD_PRESETS,
  MIN_NORM_X,
  MAX_NORM_X,
  MIN_NORM_Y,
  MAX_NORM_Y,
  MIN_SCALE,
  MAX_SCALE,
  MIN_OPACITY,
  MAX_OPACITY,
  createPresetConfig,
  applyPreset,
  setWidgetPosition,
  setWidgetScale,
  setWidgetOpacity,
  toggleWidgetVisible,
  serializeG68HudCfg,
  deserializeG68HudCfg,
  computeWidgetRects,
  hitTestWidget,
} from './hud-layout-logic.mjs';

test('default WZM preset initializes all 17 widgets with valid bounds', () => {
  assert.equal(HUD_WIDGETS.length, 17);
  assert.equal(HUD_PRESETS.length, 3);
  const cfg = createPresetConfig('wzm_default');
  assert.equal(cfg.activePreset, 'wzm_default');
  for (const def of HUD_WIDGETS) {
    const w = cfg.widgets[def.id];
    assert.ok(w, `missing widget ${def.id}`);
    assert.ok(w.posX >= MIN_NORM_X && w.posX <= MAX_NORM_X);
    assert.ok(w.posY >= MIN_NORM_Y && w.posY <= MAX_NORM_Y);
    assert.ok(w.scale >= MIN_SCALE && w.scale <= MAX_SCALE);
    assert.ok(w.opacity >= MIN_OPACITY && w.opacity <= MAX_OPACITY);
    assert.equal(w.visible, true);
  }
});

test('all 3 presets reposition controls distinctly while preserving toggles', () => {
  let cfg = createPresetConfig('wzm_default');
  cfg.snapToGrid = false;
  const claw = applyPreset(cfg, 'four_finger_claw');
  assert.equal(claw.activePreset, 'four_finger_claw');
  assert.equal(claw.snapToGrid, false);
  // In 4-finger claw, Left Fire moves up into top-left claw zone
  assert.ok(claw.widgets.leftFire.posY < cfg.widgets.leftFire.posY - 0.25);

  const compact = applyPreset(claw, 'compact_edge');
  assert.equal(compact.activePreset, 'compact_edge');
  assert.ok(compact.widgets.weaponDock.scale < 1.0);
});

test('position clamping, grid snapping, scale, and opacity limits hold', () => {
  let cfg = createPresetConfig('wzm_default');
  cfg = setWidgetPosition(cfg, 'rightFire', 1.5, -0.4);
  assert.equal(cfg.widgets.rightFire.posX, MAX_NORM_X);
  assert.equal(cfg.widgets.rightFire.posY, MIN_NORM_Y);

  cfg = setWidgetPosition(cfg, 'rightFire', 0.456, 0.723);
  assert.ok(Math.abs(cfg.widgets.rightFire.posX - 0.46) < 1e-6);
  assert.ok(Math.abs(cfg.widgets.rightFire.posY - 0.72) < 1e-6);

  cfg = setWidgetScale(cfg, 'rightFire', 5.0);
  assert.equal(cfg.widgets.rightFire.scale, MAX_SCALE);
  cfg = setWidgetScale(cfg, 'rightFire', 0.1);
  assert.equal(cfg.widgets.rightFire.scale, MIN_SCALE);

  cfg = setWidgetOpacity(cfg, 'rightFire', 0.05);
  assert.equal(cfg.widgets.rightFire.opacity, MIN_OPACITY);
  cfg = setWidgetOpacity(cfg, 'rightFire', 1.5);
  assert.equal(cfg.widgets.rightFire.opacity, MAX_OPACITY);
});

test('MenuButton and WeaponDock cannot be hidden to prevent soft-lock', () => {
  let cfg = createPresetConfig('wzm_default');
  cfg = toggleWidgetVisible(cfg, 'menuButton');
  assert.equal(cfg.widgets.menuButton.visible, true);
  cfg = toggleWidgetVisible(cfg, 'weaponDock');
  assert.equal(cfg.widgets.weaponDock.visible, true);

  cfg = toggleWidgetVisible(cfg, 'scorestreak');
  assert.equal(cfg.widgets.scorestreak.visible, false);
  cfg = toggleWidgetVisible(cfg, 'scorestreak');
  assert.equal(cfg.widgets.scorestreak.visible, true);
});

test('G68HUD ASCII serialization roundtrips identically with C++ format', () => {
  let cfg = createPresetConfig('four_finger_claw');
  cfg = setWidgetPosition(cfg, 'adsScope', 0.88, 0.44);
  cfg = setWidgetScale(cfg, 'adsScope', 1.35);
  cfg = setWidgetOpacity(cfg, 'adsScope', 0.65);
  cfg = toggleWidgetVisible(cfg, 'inspect');

  const raw = serializeG68HudCfg(cfg);
  assert.ok(raw.startsWith('G68HUD 1 1 1 1\n'));
  const parsed = deserializeG68HudCfg(raw);
  assert.ok(parsed);
  assert.equal(parsed.activePreset, 'four_finger_claw');
  assert.ok(Math.abs(parsed.widgets.adsScope.posX - 0.88) < 1e-3);
  assert.ok(Math.abs(parsed.widgets.adsScope.scale - 1.35) < 1e-3);
  assert.ok(Math.abs(parsed.widgets.adsScope.opacity - 0.65) < 1e-3);
  assert.equal(parsed.widgets.inspect.visible, false);

  assert.equal(deserializeG68HudCfg('INVALID DATA'), null);
});

test('computeWidgetRects and hitTestWidget resolve touch targets accurately', () => {
  const cfg = createPresetConfig('wzm_default');
  const rects = computeWidgetRects(1440, 848, cfg);
  assert.equal(hitTestWidget(rects.rightFire.cx, rects.rightFire.cy, rects), 'rightFire');
  assert.equal(hitTestWidget(rects.menuButton.cx, rects.menuButton.cy, rects), 'menuButton');
  assert.equal(hitTestWidget(rects.weaponDock.cx, rects.weaponDock.cy, rects), 'weaponDock');
});
