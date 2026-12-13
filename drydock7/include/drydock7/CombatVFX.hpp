#pragma once

#include "MapLoader.hpp"
#include "Math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace drydock7 {

// Fast zero-allocation deterministic PRNG for mobile VFX pools.
struct DeterministicRng {
  uint32_t state = 0x7A4B9C1Du;

  explicit DeterministicRng(uint32_t seed = 0x7A4B9C1Du) noexcept : state(seed ? seed : 1u) {}

  uint32_t nextU32() noexcept {
    uint32_t x = state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
  }

  float next01() noexcept {
    return static_cast<float>(nextU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
  }

  float nextRange(float lo, float hi) noexcept {
    return lo + (hi - lo) * next01();
  }
};

// 1-2 frame dynamic muzzle flash point light matching coastal_pbr.frag uniforms.
struct MuzzlePointLight {
  Vec3 position;
  float radius = 6.5f;
  Vec3 color = {1.0f, 0.72f, 0.30f};
  float intensity = 0.0f;
  int framesRemaining = 0;

  bool active() const noexcept { return framesRemaining > 0 && intensity > 0.01f; }
  Vec4 posRadiusUniform() const noexcept { return {position.x, position.y, position.z, radius}; }
  Vec4 colorIntensityUniform() const noexcept { return {color.x, color.y, color.z, intensity}; }
};

struct SoftParticle {
  bool alive = false;
  Vec3 position;
  Vec3 velocity;
  float drag = 2.8f;
  float gravity = 0.0f;
  float radius = 0.14f;
  float growRate = 0.65f;
  Vec4 color = {0.85f, 0.84f, 0.80f, 0.55f};
  float age = 0.0f;
  float lifetime = 0.5f;
  float rotationRad = 0.0f;
  float spinRadPerSec = 0.0f;
};

struct TracerRibbon {
  bool alive = false;
  Vec3 headPos;
  Vec3 dir;
  float speed = 280.0f;
  float lengthMeters = 3.2f;
  float halfWidth = 0.018f;
  Vec3 color = {1.0f, 0.82f, 0.38f};
  float age = 0.0f;
  float maxTime = 0.25f;
};

struct BrassCasing {
  bool alive = false;
  Vec3 position;
  Vec3 velocity;
  Vec3 rotationDeg;
  Vec3 angularVelDeg;
  float age = 0.0f;
  float lifetime = 1.6f;
  uint8_t bounces = 0;
};

// Fixed-capacity zero-allocation combat VFX pool (particles, tracers, spinning brass, muzzle light).
class CombatVFXSystem {
 public:
  static constexpr size_t kMaxParticles = 192;
  static constexpr size_t kMaxTracers = 32;
  static constexpr size_t kMaxCasings = 48;

  void clear() noexcept {
    for (auto& p : particles_) p.alive = false;
    for (auto& t : tracers_) t.alive = false;
    for (auto& c : casings_) c.alive = false;
    muzzleLight_ = MuzzlePointLight{};
    particleCursor_ = 0;
    tracerCursor_ = 0;
    casingCursor_ = 0;
  }

  // Trigger 1-2 frame muzzle flash light, lateral gunsmoke, bullet tracer, and brass ejection.
  void emitMuzzleShot(const Vec3& muzzlePos,
                      const Vec3& barrelDir,
                      const Vec3& impactPoint,
                      const Vec3& ejectPos,
                      const Vec3& camRight,
                      const Vec3& camUp,
                      DeterministicRng& rng) noexcept {
    const Vec3 fwd = normalize(barrelDir);

    // 1. 2-frame high-intensity orange-yellow muzzle flash point light
    muzzleLight_.position = muzzlePos + fwd * 0.14f;
    muzzleLight_.radius = 7.2f;
    muzzleLight_.color = {1.0f, 0.74f, 0.30f};
    muzzleLight_.intensity = 5.4f;
    muzzleLight_.framesRemaining = 2;

    // 2. Incandescent tracer ribbon flying from muzzle to impact point
    const float dist = std::max(1.5f, distance(muzzlePos, impactPoint));
    TracerRibbon& tr = tracers_[tracerCursor_];
    tracerCursor_ = (tracerCursor_ + 1) % kMaxTracers;
    tr.alive = true;
    tr.headPos = muzzlePos + fwd * 0.45f;
    tr.dir = fwd;
    tr.speed = 320.0f;
    tr.lengthMeters = clampf(dist * 0.16f, 1.8f, 4.8f);
    tr.halfWidth = 0.017f;
    tr.color = {1.0f, 0.85f, 0.42f};
    tr.age = 0.0f;
    tr.maxTime = std::min(0.22f, dist / tr.speed);

    // 3. Lateral gunsmoke expanding sideways from muzzle brake ports (Warzone-style)
    for (int i = 0; i < 4; ++i) {
      const float side = (i % 2 == 0) ? 1.0f : -1.0f;
      SoftParticle& p = allocParticle();
      p.position = muzzlePos + fwd * rng.nextRange(0.06f, 0.18f);
      p.velocity = camRight * (side * rng.nextRange(1.4f, 2.8f)) +
                   fwd * rng.nextRange(0.6f, 1.4f) +
                   camUp * rng.nextRange(-0.15f, 0.35f);
      p.drag = 4.6f;
      p.gravity = -0.18f;  // gentle residual thermal drift after lateral expansion
      p.radius = rng.nextRange(0.08f, 0.14f);
      p.growRate = 0.95f;
      p.color = {0.82f, 0.84f, 0.86f, 0.34f};
      p.age = 0.0f;
      p.lifetime = rng.nextRange(0.28f, 0.48f);
      p.rotationRad = rng.nextRange(0.0f, 6.283f);
      p.spinRadPerSec = side * rng.nextRange(1.5f, 3.6f);
    }

    // 4. Spinning brass shell casing ejected to the right-up
    BrassCasing& c = casings_[casingCursor_];
    casingCursor_ = (casingCursor_ + 1) % kMaxCasings;
    c.alive = true;
    c.position = ejectPos;
    c.velocity = camRight * rng.nextRange(1.9f, 2.8f) +
                 camUp * rng.nextRange(1.1f, 1.8f) -
                 fwd * rng.nextRange(0.2f, 0.7f);
    c.rotationDeg = {rng.nextRange(0.0f, 360.0f), rng.nextRange(0.0f, 360.0f), rng.nextRange(0.0f, 360.0f)};
    c.angularVelDeg = {rng.nextRange(420.0f, 880.0f), rng.nextRange(-600.0f, 600.0f), rng.nextRange(360.0f, 920.0f)};
    c.age = 0.0f;
    c.lifetime = 1.5f;
    c.bounces = 0;
  }

  // Emit surface-reactive impact puffs, sparks, splinters, or debris bursts.
  void emitSurfaceImpact(const Vec3& hitPos,
                         const Vec3& hitNormal,
                         SurfaceType surface,
                         DeterministicRng& rng) noexcept {
    const Vec3 n = normalize(hitNormal);
    const Vec3 helper = (std::fabs(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 tangent = normalize(cross(helper, n));
    const Vec3 bitangent = cross(n, tangent);

    if (surface == SurfaceType::Metal) {
      // Bright ballistic metal sparks + compact scorch puff
      for (int i = 0; i < 6; ++i) {
        SoftParticle& p = allocParticle();
        p.position = hitPos + n * 0.03f;
        p.velocity = n * rng.nextRange(2.4f, 5.4f) +
                     tangent * rng.nextRange(-2.6f, 2.6f) +
                     bitangent * rng.nextRange(-2.6f, 2.6f);
        p.drag = 1.4f;
        p.gravity = 9.8f;
        p.radius = rng.nextRange(0.03f, 0.06f);
        p.growRate = -0.05f;
        p.color = {1.0f, 0.80f, 0.34f, 0.95f};
        p.age = 0.0f;
        p.lifetime = rng.nextRange(0.16f, 0.32f);
        p.rotationRad = 0.0f;
        p.spinRadPerSec = 0.0f;
      }
      return;
    }

    // Concrete / brick / wood / dirt / fabric dust & debris puffs
    Vec4 dustColor = {0.78f, 0.76f, 0.71f, 0.65f};
    if (surface == SurfaceType::Brick) dustColor = {0.68f, 0.42f, 0.34f, 0.68f};
    else if (surface == SurfaceType::Wood) dustColor = {0.66f, 0.50f, 0.30f, 0.72f};
    else if (surface == SurfaceType::Dirt) dustColor = {0.64f, 0.58f, 0.45f, 0.68f};
    else if (surface == SurfaceType::Fabric) dustColor = {0.42f, 0.46f, 0.32f, 0.58f};

    for (int i = 0; i < 5; ++i) {
      SoftParticle& p = allocParticle();
      p.position = hitPos + n * 0.05f;
      p.velocity = n * rng.nextRange(1.2f, 3.0f) +
                   tangent * rng.nextRange(-1.4f, 1.4f) +
                   bitangent * rng.nextRange(-1.4f, 1.4f);
      p.drag = 3.6f;
      p.gravity = (i < 2) ? 6.5f : 0.5f;  // mix of falling chips and lingering dust puff
      p.radius = (i < 2) ? rng.nextRange(0.05f, 0.08f) : rng.nextRange(0.14f, 0.24f);
      p.growRate = (i < 2) ? 0.0f : 0.75f;
      p.color = dustColor;
      p.age = 0.0f;
      p.lifetime = rng.nextRange(0.32f, 0.65f);
      p.rotationRad = rng.nextRange(0.0f, 6.283f);
      p.spinRadPerSec = rng.nextRange(-2.5f, 2.5f);
    }
  }

  void update(float rawDt, float floorY = 0.0f) noexcept {
    const float dt = clampf(rawDt, 0.0f, 0.05f);

    // 1-2 frame dynamic muzzle flash light lifecycle
    if (muzzleLight_.framesRemaining > 0) {
      --muzzleLight_.framesRemaining;
      if (muzzleLight_.framesRemaining == 1) {
        muzzleLight_.intensity *= 0.52f;
      } else if (muzzleLight_.framesRemaining <= 0) {
        muzzleLight_.intensity = 0.0f;
      }
    }

    // Update particles
    for (auto& p : particles_) {
      if (!p.alive) continue;
      p.age += dt;
      if (p.age >= p.lifetime) {
        p.alive = false;
        continue;
      }
      const float damp = std::exp(-p.drag * dt);
      p.velocity.x *= damp;
      p.velocity.z *= damp;
      p.velocity.y = p.velocity.y * damp - p.gravity * dt;
      p.position += p.velocity * dt;
      p.radius = std::max(0.01f, p.radius + p.growRate * dt);
      p.rotationRad += p.spinRadPerSec * dt;
    }

    // Update tracers
    for (auto& tr : tracers_) {
      if (!tr.alive) continue;
      tr.age += dt;
      if (tr.age >= tr.maxTime) {
        tr.alive = false;
        continue;
      }
      tr.headPos += tr.dir * (tr.speed * dt);
    }

    // Update brass casings with floor bounce
    for (auto& c : casings_) {
      if (!c.alive) continue;
      c.age += dt;
      if (c.age >= c.lifetime) {
        c.alive = false;
        continue;
      }
      c.velocity.y -= 9.81f * dt;
      c.position += c.velocity * dt;
      c.rotationDeg += c.angularVelDeg * dt;
      if (c.position.y < floorY + 0.02f) {
        c.position.y = floorY + 0.02f;
        c.velocity.y = -c.velocity.y * 0.36f;
        c.velocity.x *= 0.65f;
        c.velocity.z *= 0.65f;
        c.angularVelDeg *= 0.55f;
        ++c.bounces;
      }
    }
  }

  const MuzzlePointLight& muzzleLight() const noexcept { return muzzleLight_; }

  size_t activeParticleCount() const noexcept {
    size_t n = 0;
    for (const auto& p : particles_) if (p.alive) ++n;
    return n;
  }

  size_t activeTracerCount() const noexcept {
    size_t n = 0;
    for (const auto& t : tracers_) if (t.alive) ++n;
    return n;
  }

  size_t activeCasingCount() const noexcept {
    size_t n = 0;
    for (const auto& c : casings_) if (c.alive) ++n;
    return n;
  }

  const std::array<SoftParticle, kMaxParticles>& particles() const noexcept { return particles_; }
  const std::array<TracerRibbon, kMaxTracers>& tracers() const noexcept { return tracers_; }
  const std::array<BrassCasing, kMaxCasings>& casings() const noexcept { return casings_; }

 private:
  SoftParticle& allocParticle() noexcept {
    SoftParticle& p = particles_[particleCursor_];
    particleCursor_ = (particleCursor_ + 1) % kMaxParticles;
    p.alive = true;
    return p;
  }

  std::array<SoftParticle, kMaxParticles> particles_{};
  std::array<TracerRibbon, kMaxTracers> tracers_{};
  std::array<BrassCasing, kMaxCasings> casings_{};
  MuzzlePointLight muzzleLight_{};
  size_t particleCursor_ = 0;
  size_t tracerCursor_ = 0;
  size_t casingCursor_ = 0;
};

struct SpawnScore {
  int spawnIndex = -1;
  float score = 0.0f;
  float nearestEnemyMeters = 999.0f;
  int enemiesWithLOS = 0;
  int protectedExitsClear = 0;
};

// Zero-allocation anti-spawn-trap scorer using OBB-accurate eye-height LOS rays.
class SpawnScorer {
 public:
  static size_t scoreTeamSpawns(const DrydockMapData& map,
                                int team,
                                const Vec3* enemyPositions,
                                size_t enemyCount,
                                const Vec3* allyPositions,
                                size_t allyCount,
                                SpawnScore* outScores,
                                size_t maxOut) noexcept {
    const float eyeH = map.metrics.playerEyeHeight;
    size_t written = 0;

    for (size_t i = 0; i < map.spawns.size() && written < maxOut; ++i) {
      const SpawnPoint& sp = map.spawns[i];
      if (sp.team != team) continue;

      SpawnScore entry;
      entry.spawnIndex = static_cast<int>(i);
      float score = 100.0f;
      const Vec3 spEye = sp.position + Vec3{0.0f, eyeH, 0.0f};

      // 1. Evaluate enemy proximity and direct eye-height sightlines
      for (size_t e = 0; e < enemyCount; ++e) {
        const Vec3 enemyEye = enemyPositions[e] + Vec3{0.0f, eyeH, 0.0f};
        const float dist = distance(sp.position, enemyPositions[e]);
        entry.nearestEnemyMeters = std::min(entry.nearestEnemyMeters, dist);

        // Penalize enemies pushing within 22m of spawn
        if (dist < 22.0f) {
          const float threat = (22.0f - dist) / 22.0f;
          score -= threat * threat * 65.0f;
        }
        // Heavy anti-spawn-trap penalty if enemy has direct eye-height LOS to spawn
        if (map.hasLineOfSight(enemyEye, spEye)) {
          ++entry.enemiesWithLOS;
          score -= 95.0f;
        }
      }

      // 2. Check how many linked base exits are free of enemy LOS
      for (const auto& exitId : sp.exits) {
        auto it = map.navLookup.find(exitId);
        if (it == map.navLookup.end()) continue;
        const Vec3 exitEye = map.navNodes[static_cast<size_t>(it->second)].position + Vec3{0.0f, eyeH, 0.0f};
        bool exitExposed = false;
        for (size_t e = 0; e < enemyCount; ++e) {
          if (map.hasLineOfSight(enemyPositions[e] + Vec3{0.0f, eyeH, 0.0f}, exitEye)) {
            exitExposed = true;
            break;
          }
        }
        if (!exitExposed) {
          ++entry.protectedExitsClear;
          score += 9.0f;
        }
      }

      // 3. Encourage friendly spacing without spawning on top of an ally
      for (size_t a = 0; a < allyCount; ++a) {
        const float d = distance(sp.position, allyPositions[a]);
        if (d < 2.2f) score -= 22.0f;
        else if (d >= 4.0f && d <= 12.0f) score += 5.0f;
      }

      entry.score = score;
      outScores[written++] = entry;
    }

    // Sort descending by score (best safe spawn first)
    std::sort(outScores, outScores + written, [](const SpawnScore& a, const SpawnScore& b) {
      return a.score > b.score;
    });
    return written;
  }
};

}  // namespace drydock7
