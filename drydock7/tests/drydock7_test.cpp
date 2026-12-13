#include "drydock7/CombatVFX.hpp"
#include "drydock7/MapLoader.hpp"
#include "drydock7/WeaponFeel.hpp"

#include <cassert>
#include <cmath>
#include <iostream>
#include <string>

using namespace drydock7;

static void testMapLoadAndInvariants() {
  DrydockMapData map;
  std::string err;
  const bool ok = MapLoader::loadFromFile("drydock7/assets/maps/drydock7_map.json", map, &err);
  if (!ok) {
    std::cerr << "Map load error: " << err << "\n";
  }
  assert(ok);
  assert(map.mapId == "drydock7");
  assert(std::fabs(map.bounds.widthMeters - 34.0f) < 0.01f);
  assert(std::fabs(map.bounds.lengthMeters - 54.0f) < 0.01f);
  assert(std::fabs(map.metrics.playerEyeHeight - 1.8f) < 0.01f);
  assert(std::fabs(map.metrics.crouchCoverHeight - 1.1f) < 0.01f);
  assert(std::fabs(map.metrics.catwalkDeckHeight - 3.4f) < 0.01f);
  assert(std::fabs(map.metrics.trenchFloorDepth - (-1.6f)) < 0.01f);
  assert(map.materials.size() == 13);
  assert(map.spawns.size() == 12);
  assert(map.navNodes.size() == 19);
  assert(!map.staticBatches.empty());
  assert(!map.instancedPropBatches.empty());
  assert(map.vistaGeometry.size() == 5);

  // Invariant 1: No direct eye-height spawn-to-spawn cross-map sniper LOS
  const float eyeH = map.metrics.playerEyeHeight;
  for (const auto& north : map.spawns) {
    if (north.team != 0) continue;
    for (const auto& south : map.spawns) {
      if (south.team != 1) continue;
      const Vec3 a = north.position + Vec3{0.0f, eyeH, 0.0f};
      const Vec3 b = south.position + Vec3{0.0f, eyeH, 0.0f};
      const bool los = map.hasLineOfSight(a, b);
      assert(!los && "Anti-spawn-trap failure: direct spawn-to-spawn LOS detected!");
    }
  }

  // Invariant 2: Pass-through shipping container interior is open along its 24-deg corridor,
  // while rays hitting its angled side walls are blocked.
  const float rad = degToRad(24.0f);
  const Vec3 containerForward = {std::sin(rad), 0.0f, std::cos(rad)};
  const Vec3 containerRight = {std::cos(rad), 0.0f, -std::sin(rad)};
  const Vec3 containerCenter = {-3.35f, eyeH, -6.09f};

  const Vec3 passStart = containerCenter - containerForward * 3.4f;
  const Vec3 passEnd = containerCenter + containerForward * 3.4f;
  assert(map.hasLineOfSight(passStart, passEnd) && "Pass-through container corridor must be open!");

  const Vec3 wallStart = containerCenter - containerRight * 2.4f;
  const Vec3 wallEnd = containerCenter + containerRight * 2.4f;
  assert(!map.hasLineOfSight(wallStart, wallEnd) && "Pass-through container side walls must block fire!");

  // Invariant 3: Closed shipping container blocks straight-through fire
  assert(!map.hasLineOfSight({1.0f, eyeH, 6.2f}, {5.2f, eyeH, 6.2f}) &&
         "Closed shipping container must block bullets!");

  std::cout << "[PASS] MapLoader + Anti-Spawn-Trap + OBB Container Invariants\n";
}

static void testWeaponFeelSpringDamper() {
  WeaponFeelController ctrl(WeaponFeelSpec::makeCoastalAR());

  // Idle frame
  WeaponFeelInput idle{};
  WeaponFeelOutput out0 = ctrl.update(1.0f / 60.0f, idle);
  assert(std::fabs(out0.fovDeg - 82.0f) < 0.2f);
  assert(out0.adsBlend < 0.01f);

  // Trigger shot -> recoil kicks upward and weapon kicks back along +Z
  ctrl.triggerShot(0.6f);
  WeaponFeelOutput kick = ctrl.update(1.0f / 60.0f, idle);
  assert(kick.cameraPitchRecoilDeg > 0.05f);
  assert(kick.cameraYawRecoilDeg > 0.01f);
  assert(kick.viewmodelPosition.z > out0.viewmodelPosition.z);
  assert(kick.boltBlowback01 > 0.5f);

  // Let spring settle over 1.2s
  WeaponFeelOutput settled = kick;
  for (int i = 0; i < 72; ++i) {
    settled = ctrl.update(1.0f / 60.0f, idle);
  }
  assert(std::fabs(settled.cameraPitchRecoilDeg) < 0.05f);
  assert(std::fabs(settled.cameraYawRecoilDeg) < 0.05f);

  // ADS interpolation reduces FOV and centers weapon
  WeaponFeelInput adsIn{};
  adsIn.adsHeld = true;
  WeaponFeelOutput adsOut = settled;
  for (int i = 0; i < 30; ++i) {
    adsOut = ctrl.update(1.0f / 60.0f, adsIn);
  }
  assert(adsOut.adsBlend > 0.95f);
  assert(adsOut.fovDeg < 60.0f);
  assert(std::fabs(adsOut.viewmodelPosition.x) < 0.02f);
  assert(adsOut.adsVignette > 0.15f);

  // Tactical sprint tilts weapon upward/inward and cancels ADS
  WeaponFeelInput sprintIn{};
  sprintIn.sprintHeld = true;
  sprintIn.moveSpeed01 = 1.0f;
  sprintIn.grounded = true;
  WeaponFeelOutput sprintOut = adsOut;
  for (int i = 0; i < 30; ++i) {
    sprintOut = ctrl.update(1.0f / 60.0f, sprintIn);
  }
  assert(sprintOut.tacSprintBlend > 0.9f);
  assert(sprintOut.viewmodelRotationDeg.x > 15.0f);
  assert(sprintOut.viewmodelRotationDeg.z < -15.0f);

  std::cout << "[PASS] WeaponFeel Spring-Damper Recoil, ADS & Tactical Sprint\n";
}

static void testCombatVfxAndSpawnScorer() {
  DrydockMapData map;
  assert(MapLoader::loadFromFile("drydock7/assets/maps/drydock7_map.json", map));

  CombatVFXSystem vfx;
  DeterministicRng rng(42u);
  vfx.emitMuzzleShot({0.0f, 1.7f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, 1.7f, -14.0f},
                     {0.18f, 1.65f, -0.2f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, rng);
  vfx.emitSurfaceImpact({0.0f, 1.7f, -14.0f}, {0.0f, 0.0f, 1.0f}, SurfaceType::Metal, rng);

  // Muzzle light is active immediately for 1-2 frames, then extinguishes
  assert(vfx.muzzleLight().active());
  assert(vfx.activeTracerCount() == 1);
  assert(vfx.activeCasingCount() == 1);
  assert(vfx.activeParticleCount() >= 8);

  vfx.update(1.0f / 60.0f);
  assert(vfx.muzzleLight().active());  // Frame 2 dimmed glow
  vfx.update(1.0f / 60.0f);
  assert(!vfx.muzzleLight().active()); // Extinguished after 2 frames

  // Anti-spawn-trap scorer: place hostile right outside North West spawn
  const Vec3 enemyPos[1] = {{-12.2f, 0.0f, -21.0f}};
  SpawnScore scores[8];
  const size_t count = SpawnScorer::scoreTeamSpawns(map, 0, enemyPos, 1, nullptr, 0, scores, 8);
  assert(count == 6);

  // Best spawn must NOT be exposed to the North West flanker (should pick East side of North base)
  const SpawnPoint& best = map.spawns[static_cast<size_t>(scores[0].spawnIndex)];
  assert(scores[0].enemiesWithLOS == 0);
  assert(best.position.x > 0.0f);

  // Worst spawn must be the directly camped West spawn with LOS > 0
  const SpawnScore& worst = scores[count - 1];
  assert(worst.enemiesWithLOS >= 1);
  assert(scores[0].score > worst.score + 80.0f);

  std::cout << "[PASS] CombatVFX Pools (2-Frame Muzzle Light) + Anti-Spawn-Trap SpawnScorer\n";
}

int main() {
  testMapLoadAndInvariants();
  testWeaponFeelSpringDamper();
  testCombatVfxAndSpawnScorer();
  std::cout << "ALL DRYDOCK-7 C++17 TESTS PASSED!\n";
  return 0;
}
