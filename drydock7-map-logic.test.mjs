import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {
  buildColliders,
  hasLineOfSight,
  scoreTeamSpawns,
} from './drydock7-map-logic.mjs';

const mapData = JSON.parse(
  fs.readFileSync(new URL('./drydock7/assets/maps/drydock7_map.json', import.meta.url), 'utf8')
);
const colliders = buildColliders(mapData);

test('DRYDOCK-7 dimensions and pro FPS metrics match specification', () => {
  assert.equal(mapData.bounds.widthMeters, 34);
  assert.equal(mapData.bounds.lengthMeters, 54);
  assert.equal(mapData.metrics.playerEyeHeight, 1.8);
  assert.equal(mapData.metrics.crouchCoverHeight, 1.1);
  assert.equal(mapData.metrics.fullCoverHeight, 2.2);
  assert.equal(mapData.metrics.catwalkDeckHeight, 3.4);
  assert.equal(mapData.metrics.trenchFloorDepth, -1.6);
  assert.equal(mapData.spawns.length, 12);
  assert.equal(mapData.navNodes.length, 19);
});

test('Anti-spawn-trap invariant: zero direct eye-height LOS between North and South spawns', () => {
  const eyeH = mapData.metrics.playerEyeHeight;
  const north = mapData.spawns.filter((s) => s.team === 0);
  const south = mapData.spawns.filter((s) => s.team === 1);
  for (const n of north) {
    for (const s of south) {
      const los = hasLineOfSight(
        colliders,
        [n.position[0], n.position[1] + eyeH, n.position[2]],
        [s.position[0], s.position[1] + eyeH, s.position[2]]
      );
      assert.equal(los, false, `Unexpected direct LOS from ${n.id} to ${s.id}`);
    }
  }
});

test('Mid pass-through container interior is open while its side walls block fire', () => {
  const rad = (24 * Math.PI) / 180;
  const fwd = [Math.sin(rad), 0, Math.cos(rad)];
  const right = [Math.cos(rad), 0, -Math.sin(rad)];
  const c = [-3.35, 1.8, -6.09];

  const passOpen = hasLineOfSight(
    colliders,
    [c[0] - fwd[0] * 3.4, c[1], c[2] - fwd[2] * 3.4],
    [c[0] + fwd[0] * 3.4, c[1], c[2] + fwd[2] * 3.4]
  );
  assert.equal(passOpen, true);

  const wallBlocked = hasLineOfSight(
    colliders,
    [c[0] - right[0] * 2.4, c[1], c[2] - right[2] * 2.4],
    [c[0] + right[0] * 2.4, c[1], c[2] + right[2] * 2.4]
  );
  assert.equal(wallBlocked, false);
});

test('SpawnScorer avoids camped North West flank and prefers protected East spawn', () => {
  const scores = scoreTeamSpawns(mapData, colliders, 0, [[-12.2, 0, -21.0]], []);
  assert.equal(scores.length, 6);
  assert.equal(scores[0].enemiesWithLOS, 0);
  assert.ok(scores[0].spawn.position[0] > 0);
  assert.ok(scores[scores.length - 1].enemiesWithLOS >= 1);
  assert.ok(scores[0].score > scores[scores.length - 1].score + 80);
});
