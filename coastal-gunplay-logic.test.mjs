import test from 'node:test';
import assert from 'node:assert/strict';
import {
  COASTAL_WEAPONS,
  createCoastalCombatState,
  hitTestCoastalTarget,
  fireCoastalWeapon,
  stepCoastalCombat,
  cycleLoadoutWeapon,
  beginReloadWeapon,
} from './coastal-gunplay-logic.mjs';

test('hitTestCoastalTarget distinguishes enemy head/body, painted metal, wooden crates, and concrete', () => {
  assert.equal(hitTestCoastalTarget(0.50, 0.445, true), 'enemy_head');
  assert.equal(hitTestCoastalTarget(0.50, 0.52, true), 'enemy_body');
  assert.equal(hitTestCoastalTarget(0.50, 0.52, false), 'concrete');
  assert.equal(hitTestCoastalTarget(0.68, 0.38, true), 'metal');
  assert.equal(hitTestCoastalTarget(0.39, 0.55, true), 'wood');
  assert.equal(hitTestCoastalTarget(0.10, 0.72, true), 'concrete');
  assert.equal(hitTestCoastalTarget(0.20, 0.15, true), 'sky');
});

test('firing spawns 1-2 frame muzzle flash, tracer, spinning brass shell, barrel smoke, and recoil/FOV punch', () => {
  const st = createCoastalCombatState();
  const res = fireCoastalWeapon(st, 0.68, 0.38, () => 0.75);
  assert.equal(res.fired, true);
  assert.equal(res.surface, 'metal');
  assert.equal(st.muzzleFlash, 1.0);
  assert.equal(st.muzzleLight, 1.0);
  assert.ok(st.recoilPitch > 0.5);
  assert.ok(st.recoilBack > 0.5);
  assert.ok(st.fovPunch > 0.5);
  assert.equal(st.tracers.length, 1);
  assert.equal(st.shells.length, 1);
  assert.equal(st.smoke.length, 1);
  assert.equal(st.impacts[0].surface, 'metal');

  // 1-2 frame muzzle flash decays quickly (~35ms)
  stepCoastalCombat(st, 0.04);
  assert.equal(st.muzzleFlash, 0);
});

test('armored enemy transitions from flesh/armor hit -> blue shattered shield armor break -> red elimination with floating yellow XP', () => {
  const st = createCoastalCombatState();
  // MCW body damage = 34; Enemy starts at 100 armor + 100 hp
  const s1 = fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  assert.equal(s1.hitmarkerType, 'flesh');
  assert.equal(st.enemy.armor, 66);

  fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  assert.equal(st.enemy.armor, 32);

  // 3rd shot breaks armor -> Blue X + shattered shield + +50 ARMOR BREAK
  const s3 = fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  assert.equal(s3.armorBroken, true);
  assert.equal(s3.hitmarkerType, 'armor_break');
  assert.equal(st.hitmarker.type, 'armor_break');
  assert.equal(st.xpPopups[0].text, '+50 ARMOR BREAK');

  // Subsequent flesh shots eliminate enemy -> Red X + +100 ELIMINATION
  fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  const killShot = fireCoastalWeapon(st, 0.50, 0.52, () => 0.5);
  assert.equal(killShot.eliminated, true);
  assert.equal(killShot.hitmarkerType, 'elimination');
  assert.equal(st.hitmarker.type, 'elimination');
  assert.equal(st.xpPopups[0].text, '+100 ELIMINATION');
  assert.equal(st.enemy.alive, false);

  // Enemy respawns cleanly after 2.5s
  for (let i = 0; i < 60; i++) stepCoastalCombat(st, 0.05);
  assert.equal(st.enemy.alive, true);
  assert.equal(st.enemy.armor, 100);
});

test('indoor/outdoor auto-exposure adapts smoothly and reload/weapon cycling update mechanical states', () => {
  const st = createCoastalCombatState();
  assert.equal(st.autoExposure, 1.0);
  st.indoorShade = true;
  for (let i = 0; i < 20; i++) stepCoastalCombat(st, 0.05);
  assert.ok(st.autoExposure > 1.25 && st.autoExposure <= 1.35);

  const pistol = cycleLoadoutWeapon(st, 0); // wraps from Kar98k (3) -> MCW (0), let's cycle to COR-45
  assert.ok(COASTAL_WEAPONS.some((w) => w.id === pistol.id));
  fireCoastalWeapon(st, 0.15, 0.72, () => 0.5);
  const started = beginReloadWeapon(st);
  assert.equal(started, true);
  for (let i = 0; i < 40; i++) stepCoastalCombat(st, 0.05);
  assert.equal(st.reloading, false);
  assert.equal(st.weapons[st.activeSlot].ammo, st.weapons[st.activeSlot].mag);
});
