const DEG_TO_RAD = Math.PI / 180;

function sub3(a, b) {
  return [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
}

function dot3(a, b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

function len3(v) {
  return Math.hypot(v[0], v[1], v[2]);
}

function norm3(v) {
  const l = len3(v);
  return l > 1e-6 ? [v[0] / l, v[1] / l, v[2] / l] : [0, 0, 0];
}

export function rotationAxesYXZ(rotDeg = [0, 0, 0]) {
  const rx = (rotDeg[0] || 0) * DEG_TO_RAD;
  const ry = (rotDeg[1] || 0) * DEG_TO_RAD;
  const rz = (rotDeg[2] || 0) * DEG_TO_RAD;

  const cx = Math.cos(rx), sx = Math.sin(rx);
  const cy = Math.cos(ry), sy = Math.sin(ry);
  const cz = Math.cos(rz), sz = Math.sin(rz);

  const axisX = norm3([cy * cz + sy * sx * sz, cx * sz, -sy * cz + cy * sx * sz]);
  const axisY = norm3([-cy * sz + sy * sx * cz, cx * cz, sy * sz + cy * sx * cz]);
  const axisZ = norm3([sy * cx, -sx, cy * cx]);
  return [axisX, axisY, axisZ];
}

export function createOBB(position, size, rotationDeg = [0, 0, 0]) {
  const axes = rotationAxesYXZ(rotationDeg);
  const half = [size[0] * 0.5, size[1] * 0.5, size[2] * 0.5];
  const ext = [
    Math.abs(axes[0][0]) * half[0] + Math.abs(axes[1][0]) * half[1] + Math.abs(axes[2][0]) * half[2],
    Math.abs(axes[0][1]) * half[0] + Math.abs(axes[1][1]) * half[1] + Math.abs(axes[2][1]) * half[2],
    Math.abs(axes[0][2]) * half[0] + Math.abs(axes[1][2]) * half[1] + Math.abs(axes[2][2]) * half[2],
  ];
  return {
    center: [position[0], position[1], position[2]],
    half,
    axes,
    aabbMin: [position[0] - ext[0], position[1] - ext[1], position[2] - ext[2]],
    aabbMax: [position[0] + ext[0], position[1] + ext[1], position[2] + ext[2]],
  };
}

export function classifyCoverRole(piece) {
  const id = piece.id || '';
  const zone = piece.zone || '';
  if (id.startsWith('deck_') || id === 'trench_floor_main') return 'deck';
  if (piece.shape === 'ramp') return 'ramp';
  if (piece.shape === 'ladder') return 'ladder';
  if (zone === 'north_high_ground' || zone === 'south_high_ground') return 'high_ground';
  const topY = piece.position[1] + piece.size[1] * 0.5;
  if (topY >= 2.0) return 'full_cover';
  if (topY >= 0.9) return 'crouch_cover';
  return 'trench_wall';
}

export function buildColliders(mapData) {
  const colliders = [];
  const pushItem = (item) => {
    if (item.collidable === false) return;
    colliders.push({
      id: item.id,
      zone: item.zone || '',
      materialId: item.materialId || '',
      role: classifyCoverRole(item),
      obb: createOBB(item.position, item.size, item.rotationDeg || [0, 0, 0]),
    });
  };
  for (const s of mapData.staticGeometry || []) pushItem(s);
  for (const p of mapData.instancedProps || []) pushItem(p);
  return colliders;
}

export function rayIntersectsOBB(origin, dir, obb, maxDist) {
  const delta = sub3(obb.center, origin);
  let tMin = 0;
  let tMax = maxDist;

  for (let i = 0; i < 3; i++) {
    const axis = obb.axes[i];
    const e = dot3(axis, delta);
    const f = dot3(axis, dir);
    if (Math.abs(f) > 1e-7) {
      let t1 = (e - obb.half[i]) / f;
      let t2 = (e + obb.half[i]) / f;
      if (t1 > t2) {
        const tmp = t1;
        t1 = t2;
        t2 = tmp;
      }
      if (t1 > tMin) tMin = t1;
      if (t2 < tMax) tMax = t2;
      if (tMin > tMax || tMax < 0) return null;
    } else if (-e - obb.half[i] > 0 || -e + obb.half[i] < 0) {
      return null;
    }
  }
  if (tMin < 0 || tMin > maxDist) return null;
  return tMin;
}

export function raycastColliders(colliders, from, to) {
  const delta = sub3(to, from);
  const dist = len3(delta);
  if (dist <= 1e-4) return { hit: false, distance: 0, point: to, colliderId: null };
  const dir = [delta[0] / dist, delta[1] / dist, delta[2] / dist];
  const maxDist = Math.max(0, dist - 0.05);

  let bestT = Infinity;
  let bestId = null;

  for (const col of colliders) {
    const t = rayIntersectsOBB(from, dir, col.obb, Math.min(maxDist, bestT));
    if (t !== null && t < bestT) {
      bestT = t;
      bestId = col.id;
    }
  }

  if (bestId !== null) {
    return {
      hit: true,
      distance: bestT,
      point: [from[0] + dir[0] * bestT, from[1] + dir[1] * bestT, from[2] + dir[2] * bestT],
      colliderId: bestId,
    };
  }
  return { hit: false, distance: dist, point: to, colliderId: null };
}

export function hasLineOfSight(colliders, from, to) {
  return !raycastColliders(colliders, from, to).hit;
}

export function scoreTeamSpawns(mapData, colliders, team, enemies = [], allies = []) {
  const eyeH = mapData.metrics?.playerEyeHeight ?? 1.8;
  const navById = new Map((mapData.navNodes || []).map((n) => [n.id, n]));
  const results = [];

  for (const sp of mapData.spawns || []) {
    if (sp.team !== team) continue;
    let score = 100;
    let nearestEnemyMeters = 999;
    let enemiesWithLOS = 0;
    const sightlines = [];
    const spEye = [sp.position[0], sp.position[1] + eyeH, sp.position[2]];

    for (const enemy of enemies) {
      const enemyEye = [enemy[0], enemy[1] + eyeH, enemy[2]];
      const dist = len3(sub3(sp.position, enemy));
      if (dist < nearestEnemyMeters) nearestEnemyMeters = dist;
      if (dist < 22) {
        const threat = (22 - dist) / 22;
        score -= threat * threat * 65;
      }
      const rayRes = raycastColliders(colliders, enemyEye, spEye);
      if (!rayRes.hit) {
        enemiesWithLOS += 1;
        score -= 95;
      }
      sightlines.push({
        from: enemyEye,
        to: spEye,
        blocked: rayRes.hit,
        hitPoint: rayRes.point,
        blockerId: rayRes.colliderId,
      });
    }

    let protectedExitsClear = 0;
    for (const exitId of sp.exits || []) {
      const exitNode = navById.get(exitId);
      if (!exitNode) continue;
      const exitEye = [exitNode.position[0], exitNode.position[1] + eyeH, exitNode.position[2]];
      const exposed = enemies.some((e) =>
        hasLineOfSight(colliders, [e[0], e[1] + eyeH, e[2]], exitEye)
      );
      if (!exposed) {
        protectedExitsClear += 1;
        score += 9;
      }
    }

    for (const ally of allies) {
      const d = len3(sub3(sp.position, ally));
      if (d < 2.2) score -= 22;
      else if (d >= 4 && d <= 12) score += 5;
    }

    results.push({
      spawn: sp,
      score: Math.round(score * 10) / 10,
      nearestEnemyMeters: Math.round(nearestEnemyMeters * 10) / 10,
      enemiesWithLOS,
      protectedExitsClear,
      sightlines,
    });
  }

  results.sort((a, b) => b.score - a.score);
  return results;
}
