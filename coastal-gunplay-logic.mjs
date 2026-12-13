// Pure coastal Battle Royale gunplay, ballistics, recoil, auto-exposure, hitmarker & XP state logic.
// Zero DOM dependencies so it runs deterministically in both Node unit tests and the live browser showcase.

export const COASTAL_WEAPONS = [
  {
    id: 'mcw',
    name: 'MCW 5.56',
    mode: 'AUTO',
    kind: 'rifle',
    mag: 30,
    reserve: 150,
    damage: 34,
    headDamage: 56,
    recoilPitch: 0.95,
    recoilYaw: 0.42,
    recoilBack: 1.0,
    fovPunch: 1.35,
    fireInterval: 0.088,
    reloadTime: 1.45,
    boltDuration: 0.075,
  },
  {
    id: 'striker9',
    name: 'STRIKER 9',
    mode: 'AUTO',
    kind: 'smg',
    mag: 30,
    reserve: 150,
    damage: 28,
    headDamage: 46,
    recoilPitch: 0.78,
    recoilYaw: 0.48,
    recoilBack: 0.85,
    fovPunch: 1.05,
    fireInterval: 0.072,
    reloadTime: 1.25,
    boltDuration: 0.065,
  },
  {
    id: 'cor45',
    name: 'COR-45',
    mode: 'SEMI',
    kind: 'pistol',
    mag: 15,
    reserve: 90,
    damage: 40,
    headDamage: 72,
    recoilPitch: 1.15,
    recoilYaw: 0.35,
    recoilBack: 1.18,
    fovPunch: 1.20,
    fireInterval: 0.145,
    reloadTime: 1.15,
    boltDuration: 0.11,
  },
  {
    id: 'kar98k',
    name: 'KAR98K',
    mode: 'BOLT',
    kind: 'sniper',
    mag: 5,
    reserve: 40,
    damage: 95,
    headDamage: 220,
    recoilPitch: 1.95,
    recoilYaw: 0.55,
    recoilBack: 1.65,
    fovPunch: 2.35,
    fireInterval: 0.78,
    reloadTime: 1.85,
    boltDuration: 0.62,
  },
];

// Normalized (0..1) coastal compound shootable zones
export const COASTAL_TARGETS = [
  { id: 'enemy_head',    surface: 'enemy_head', x0: 0.485, y0: 0.425, x1: 0.518, y1: 0.468 },
  { id: 'enemy_body',    surface: 'enemy_body', x0: 0.470, y0: 0.465, x1: 0.532, y1: 0.575 },
  { id: 'steel_tower',   surface: 'metal',      x0: 0.610, y0: 0.250, x1: 0.775, y1: 0.545 },
  { id: 'corrugated',    surface: 'metal',      x0: 0.175, y0: 0.390, x1: 0.345, y1: 0.555 },
  { id: 'wooden_crates', surface: 'wood',       x0: 0.345, y0: 0.495, x1: 0.445, y1: 0.605 },
  { id: 'concrete_wall', surface: 'concrete',   x0: 0.000, y0: 0.470, x1: 1.000, y1: 1.000 },
];

export function clampNum(v, lo, hi) {
  return Math.max(lo, Math.min(hi, v));
}

export function hitTestCoastalTarget(nx, ny, enemyAlive = true) {
  for (const t of COASTAL_TARGETS) {
    if ((t.surface === 'enemy_head' || t.surface === 'enemy_body') && !enemyAlive) {
      continue;
    }
    if (nx >= t.x0 && nx <= t.x1 && ny >= t.y0 && ny <= t.y1) {
      return t.surface;
    }
  }
  return 'sky';
}

export function createCoastalCombatState() {
  return {
    time: 0,
    yawDeg: 315, // NW dead-center under gold caret matching Warzone Mobile HUD
    aimX: 0.50,
    aimY: 0.50,
    prevAimX: 0.50,
    rotBlurX: 0,
    indoorShade: false,
    autoExposure: 1.0,
    activeSlot: 1, // 0 = secondary (Kar98k / COR-45), 1 = primary (MCW / Striker 9)
    weapons: [
      { ...COASTAL_WEAPONS[3], ammo: COASTAL_WEAPONS[3].mag }, // Slot 0: KAR98K
      { ...COASTAL_WEAPONS[0], ammo: COASTAL_WEAPONS[0].mag }, // Slot 1: MCW 5.56
    ],
    allWeaponIndex: [3, 0],
    health: 100,
    armorPlates: 3,
    tempered: false,
    plateReserve: 3,
    tacticalCount: 1,
    lethalCount: 2,
    cash: 16550,
    kills: 2,
    gasSeconds: 33,

    // Stance & movement blends
    adsActive: false,
    adsBlend: 0,
    tacSprint: false,
    tacSprintBlend: 0,
    crouched: false,
    jumpOffset: 0,
    joyX: 0,
    joyY: 0,
    swayX: 0,
    swayY: 0,
    bobPhase: 0,

    // Weapon mechanical & recoil dynamics
    fireCooldown: 0,
    muzzleFlash: 0,
    muzzleLight: 0,
    recoilPitch: 0,
    recoilYaw: 0,
    recoilBack: 0,
    fovPunch: 0,
    cameraShake: 0,
    slideBlowback: 0,
    boltCycle: 0,
    reloading: false,
    reloadTimer: 0,
    reloadDuration: 1.35,
    inspectTimer: 0,
    uavTimer: 0,
    pingTimer: 0,
    toastText: '',
    toastTimer: 0,

    // Armored coastal enemy target (100 armor + 100 HP)
    enemy: {
      alive: true,
      armor: 100,
      maxArmor: 100,
      hp: 100,
      maxHp: 100,
      respawnTimer: 0,
      hitFlash: 0,
    },

    // Hitmarker & floating yellow XP text popups
    hitmarker: {
      active: false,
      type: 'flesh', // 'flesh' | 'armor_break' | 'elimination'
      timer: 0,
      duration: 0.24,
    },
    xpPopups: [],

    // Active VFX pools
    tracers: [],
    shells: [],
    smoke: [],
    impacts: [],
  };
}

export function pushXpPopup(state, text) {
  state.xpPopups.unshift({
    text,
    timer: 1.35,
    duration: 1.35,
  });
  if (state.xpPopups.length > 4) {
    state.xpPopups.length = 4;
  }
}

export function cycleLoadoutWeapon(state, slotIndex) {
  const s = slotIndex === 0 ? 0 : 1;
  const nextCatalogIdx = (state.allWeaponIndex[s] + 1) % COASTAL_WEAPONS.length;
  state.allWeaponIndex[s] = nextCatalogIdx;
  const spec = COASTAL_WEAPONS[nextCatalogIdx];
  state.weapons[s] = { ...spec, ammo: spec.mag };
  state.activeSlot = s;
  state.reloading = false;
  state.reloadTimer = 0;
  state.boltCycle = 0;
  state.slideBlowback = 0;
  return state.weapons[s];
}

export function beginReloadWeapon(state) {
  const wpn = state.weapons[state.activeSlot];
  if (state.reloading || wpn.ammo >= wpn.mag || wpn.reserve <= 0) {
    return false;
  }
  state.reloading = true;
  state.reloadDuration = wpn.reloadTime;
  state.reloadTimer = 0;
  state.adsActive = false;
  state.tacSprint = false;
  return true;
}

export function fireCoastalWeapon(state, aimNormX = 0.50, aimNormY = 0.50, rng = Math.random) {
  const wpn = state.weapons[state.activeSlot];
  if (state.reloading) {
    return { fired: false, reason: 'reloading' };
  }
  if (wpn.ammo <= 0) {
    return { fired: false, reason: 'empty' };
  }

  wpn.ammo -= 1;
  state.tacSprint = false;
  state.inspectTimer = 0;
  state.fireCooldown = wpn.fireInterval;

  // 1-2 frame high-intensity orange-yellow muzzle flash + dynamic barrel/geometry point light
  state.muzzleFlash = 1.0;
  state.muzzleLight = 1.0;

  // Responsive mechanical animations (pistol slide blowback / bolt-action cycling / carrier recoil)
  if (wpn.kind === 'pistol') {
    state.slideBlowback = 1.0;
  } else if (wpn.kind === 'sniper') {
    state.boltCycle = 1.0;
  } else {
    state.slideBlowback = 0.85;
  }

  // Punchy vertical kick, slight horizontal jitter, backward kick into camera, subtle FOV/camera shake
  const adsMult = 1.0 - state.adsBlend * 0.45;
  const jitter = (rng() - 0.5) * 2.0;
  state.recoilPitch = clampNum(state.recoilPitch + wpn.recoilPitch * adsMult, 0, 2.6);
  state.recoilYaw = clampNum(state.recoilYaw + jitter * wpn.recoilYaw * adsMult, -1.4, 1.4);
  state.recoilBack = clampNum(state.recoilBack + wpn.recoilBack * adsMult, 0, 2.2);
  state.fovPunch = clampNum(state.fovPunch + wpn.fovPunch * adsMult, 0, 3.6);
  state.cameraShake = clampNum(state.cameraShake + 0.85 * adsMult, 0, 1.6);
  state.yawDeg = (state.yawDeg + jitter * 1.15 + 360) % 360;

  // Fast, thin incandescent bullet tracer from muzzle to target
  const startX = state.adsBlend > 0.5 ? 0.50 : 0.605;
  const startY = state.adsBlend > 0.5 ? 0.545 : 0.605;
  state.tracers.push({
    x0: startX,
    y0: startY,
    x1: clampNum(aimNormX, 0.05, 0.95),
    y1: clampNum(aimNormY, 0.08, 0.92),
    life: 0.095,
    maxLife: 0.095,
  });
  if (state.tracers.length > 12) state.tracers.shift();

  // Spinning brass shell ejection arcing cleanly to the right
  state.shells.push({
    x: state.adsBlend > 0.5 ? 0.56 : 0.67,
    y: state.adsBlend > 0.5 ? 0.64 : 0.69,
    vx: 0.24 + rng() * 0.16,
    vy: -0.34 - rng() * 0.16,
    angle: rng() * Math.PI * 2,
    spin: 18 + rng() * 14,
    life: 0.72,
    maxLife: 0.72,
  });
  if (state.shells.length > 16) state.shells.shift();

  // Light dissipating barrel smoke drifting laterally (clear sightline!)
  const driftSign = rng() < 0.5 ? -1 : 1;
  state.smoke.push({
    x: startX,
    y: startY - 0.015,
    vx: driftSign * (0.045 + rng() * 0.035),
    vy: -0.025 - rng() * 0.02,
    size: 10 + rng() * 6,
    life: 0.42,
    maxLife: 0.42,
  });
  if (state.smoke.length > 14) state.smoke.shift();

  // Resolve target hit & surface-specific impacts
  const surface = hitTestCoastalTarget(aimNormX, aimNormY, state.enemy.alive);
  let hitResult = { surface, hitmarkerType: null, xpLabel: null, armorBroken: false, eliminated: false };

  if (surface === 'enemy_head' || surface === 'enemy_body') {
    const isHead = surface === 'enemy_head';
    const rawDmg = isHead ? wpn.headDamage : wpn.damage;
    state.enemy.hitFlash = 1.0;

    let armorBroken = false;
    let remaining = rawDmg;
    if (state.enemy.armor > 0) {
      const absorbed = Math.min(state.enemy.armor, remaining);
      state.enemy.armor -= absorbed;
      remaining -= absorbed;
      if (state.enemy.armor <= 0) {
        armorBroken = true;
      }
    }
    if (remaining > 0) {
      state.enemy.hp = Math.max(0, state.enemy.hp - remaining);
    }

    const eliminated = state.enemy.hp <= 0;
    if (eliminated) {
      state.enemy.alive = false;
      state.enemy.respawnTimer = 2.4;
      state.kills += 1;
      state.cash += 500;
      state.hitmarker = { active: true, type: 'elimination', timer: 0.34, duration: 0.34 };
      pushXpPopup(state, isHead ? '+125 HEADSHOT ELIM' : '+100 ELIMINATION');
      hitResult = { surface, hitmarkerType: 'elimination', xpLabel: isHead ? '+125 HEADSHOT ELIM' : '+100 ELIMINATION', armorBroken, eliminated: true };
    } else if (armorBroken) {
      state.hitmarker = { active: true, type: 'armor_break', timer: 0.30, duration: 0.30 };
      pushXpPopup(state, '+50 ARMOR BREAK');
      hitResult = { surface, hitmarkerType: 'armor_break', xpLabel: '+50 ARMOR BREAK', armorBroken: true, eliminated: false };
    } else {
      state.hitmarker = { active: true, type: 'flesh', timer: 0.22, duration: 0.22 };
      if (isHead) {
        pushXpPopup(state, '+25 HEADSHOT');
      }
      hitResult = { surface, hitmarkerType: 'flesh', xpLabel: isHead ? '+25 HEADSHOT' : null, armorBroken: false, eliminated: false };
    }

    // Subtle enemy hit mist (or cyan armor shard flash when breaking plates)
    state.impacts.push({
      x: aimNormX,
      y: aimNormY,
      surface: armorBroken ? 'armor_break' : 'enemy',
      life: 0.30,
      maxLife: 0.30,
      seed: rng() * 10,
    });
  } else if (surface !== 'sky') {
    state.impacts.push({
      x: aimNormX,
      y: aimNormY,
      surface,
      life: surface === 'metal' ? 0.24 : 0.38,
      maxLife: surface === 'metal' ? 0.24 : 0.38,
      seed: rng() * 10,
    });
  }
  if (state.impacts.length > 18) state.impacts.shift();

  return { fired: true, weapon: wpn, ...hitResult };
}

export function stepCoastalCombat(state, dt) {
  const step = clampNum(dt, 0.0005, 0.05);
  state.time += step;

  // Smooth indoor/outdoor auto-exposure adaptation
  const targetExposure = state.indoorShade ? 1.34 : 1.00;
  const adaptRate = targetExposure > state.autoExposure ? 2.2 : 3.5;
  state.autoExposure += (targetExposure - state.autoExposure) * (1 - Math.exp(-adaptRate * step));

  // Snappy ADS zoom & angled Tac-Sprint pose transitions
  const targetAds = state.adsActive && !state.reloading && !state.tacSprint ? 1.0 : 0.0;
  state.adsBlend += (targetAds - state.adsBlend) * (1 - Math.exp(-16.0 * step));

  const targetTac = state.tacSprint && !state.reloading && !state.adsActive ? 1.0 : 0.0;
  state.tacSprintBlend += (targetTac - state.tacSprintBlend) * (1 - Math.exp(-13.0 * step));

  // Rotational motion blur decay from aim pan velocity
  const aimDx = state.aimX - state.prevAimX;
  state.prevAimX = state.aimX;
  const instRot = clampNum((aimDx / step) * 0.45, -1.0, 1.0);
  state.rotBlurX += (instRot - state.rotBlurX) * (1 - Math.exp(-14.0 * step));

  // Weapon sway & walk/sprint bob
  const moveSpeed = state.tacSprint ? 1.0 : Math.min(1, Math.hypot(state.joyX, state.joyY) + 0.14);
  state.bobPhase += step * (state.tacSprint ? 11.5 : 5.2) * moveSpeed;
  state.swayX += (clampNum((state.aimX - 0.5) * -18, -14, 14) - state.swayX) * (1 - Math.exp(-10.0 * step));
  state.swayY += (clampNum((state.aimY - 0.5) * -12, -10, 10) - state.swayY) * (1 - Math.exp(-10.0 * step));

  // Fast 1-2 frame muzzle flash & point light decay
  state.muzzleFlash = Math.max(0, state.muzzleFlash - step * 32.0);
  state.muzzleLight = Math.max(0, state.muzzleLight - step * 26.0);
  state.fireCooldown = Math.max(0, state.fireCooldown - step);

  // Recoil & FOV shake spring recovery
  state.recoilPitch *= Math.exp(-13.5 * step);
  state.recoilYaw *= Math.exp(-15.0 * step);
  state.recoilBack *= Math.exp(-14.0 * step);
  state.fovPunch *= Math.exp(-18.0 * step);
  state.cameraShake = Math.max(0, state.cameraShake - step * 8.5);
  state.slideBlowback = Math.max(0, state.slideBlowback - step * 11.0);
  state.boltCycle = Math.max(0, state.boltCycle - step * 1.9);

  // Reload timer completion
  if (state.reloading) {
    state.reloadTimer += step;
    if (state.reloadTimer >= state.reloadDuration) {
      const wpn = state.weapons[state.activeSlot];
      const need = Math.min(wpn.mag - wpn.ammo, wpn.reserve);
      wpn.ammo += need;
      wpn.reserve -= need;
      state.reloading = false;
      state.reloadTimer = 0;
    }
  }

  state.inspectTimer = Math.max(0, state.inspectTimer - step);
  state.uavTimer = Math.max(0, state.uavTimer - step);
  state.pingTimer = Math.max(0, state.pingTimer - step);
  state.jumpOffset = Math.max(0, state.jumpOffset - step * 3.8);
  state.toastTimer = Math.max(0, state.toastTimer - step);

  // Enemy flash & respawn
  state.enemy.hitFlash = Math.max(0, state.enemy.hitFlash - step * 7.5);
  if (!state.enemy.alive) {
    state.enemy.respawnTimer -= step;
    if (state.enemy.respawnTimer <= 0) {
      state.enemy.alive = true;
      state.enemy.armor = state.enemy.maxArmor;
      state.enemy.hp = state.enemy.maxHp;
    }
  }

  // Hitmarker & floating yellow XP popups
  if (state.hitmarker.active) {
    state.hitmarker.timer -= step;
    if (state.hitmarker.timer <= 0) {
      state.hitmarker.active = false;
      state.hitmarker.timer = 0;
    }
  }
  for (let i = state.xpPopups.length - 1; i >= 0; i--) {
    state.xpPopups[i].timer -= step;
    if (state.xpPopups[i].timer <= 0) {
      state.xpPopups.splice(i, 1);
    }
  }

  // Step tracers, spinning brass shells, barrel smoke, and surface impacts
  for (let i = state.tracers.length - 1; i >= 0; i--) {
    state.tracers[i].life -= step;
    if (state.tracers[i].life <= 0) state.tracers.splice(i, 1);
  }
  for (let i = state.shells.length - 1; i >= 0; i--) {
    const sh = state.shells[i];
    sh.life -= step;
    sh.x += sh.vx * step;
    sh.y += sh.vy * step;
    sh.vy += 1.45 * step; // gravity arc
    sh.angle += sh.spin * step;
    if (sh.life <= 0) state.shells.splice(i, 1);
  }
  for (let i = state.smoke.length - 1; i >= 0; i--) {
    const sm = state.smoke[i];
    sm.life -= step;
    sm.x += sm.vx * step;
    sm.y += sm.vy * step;
    sm.size += 26 * step;
    if (sm.life <= 0) state.smoke.splice(i, 1);
  }
  for (let i = state.impacts.length - 1; i >= 0; i--) {
    state.impacts[i].life -= step;
    if (state.impacts[i].life <= 0) state.impacts.splice(i, 1);
  }
}
