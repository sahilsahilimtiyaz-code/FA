#include "engine/EngineApp.hpp"
#include "engine/assets/ProceduralArena.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace g68 {

bool EngineApp::init(const PlatformServices& platform, bool preferDiscreteGpu, bool preferFifo, bool isAndroid) {
    m_isAndroid = isAndroid;

    if (!m_renderer.initDevice(platform, preferDiscreteGpu)) {
        return false;
    }
    const bool astc = m_renderer.supportsAstcLdr();

    LoadedSceneData scene;
    i32 lightmapTexIdx = -1;
    // Build default white/normal/black textures, procedural lightmap, and brass shell casing mesh
    ProceduralArena::buildEnvironment(false, false, scene, lightmapTexIdx);

    // Milestone 3.1: Load urban_district GLB + manifest or upgraded 3-lane tactical urban district
    MapLoader::loadUrbanDistrict(platform, astc, lightmapTexIdx, scene, m_manifest);

    // Milestone 3.0: Load verified PBR-textured Primary Rifle (slot 0) and Secondary SMG/Pistol (slot 1)
    const bool loadedPrimary = GltfLoader::loadFromAsset(
        platform, "weapons/rifle.glb", astc, true, -1, scene, 0u, 0.80f);
    if (!loadedPrimary) {
        ProceduralArena::buildFallbackWeaponSlot(0u, scene);
    }
    scene.weaponSlots[0].displayName = "M4A1";

    bool loadedSecondary = GltfLoader::loadFromAsset(
        platform, "weapons/smg.glb", astc, true, -1, scene, 1u, 0.62f);
    if (loadedSecondary) {
        scene.weaponSlots[1].displayName = "MP5-9MM";
    } else if (GltfLoader::loadFromAsset(platform, "weapons/pistol.glb", astc, true, -1, scene, 1u, 0.34f)) {
        loadedSecondary = true;
        scene.weaponSlots[1].displayName = "GLOCK-19";
    } else {
        ProceduralArena::buildFallbackWeaponSlot(1u, scene);
        scene.weaponSlots[1].displayName = "MP5-9MM";
    }

    // Attach holographic red-dot optic + sculpted tactical gloved hands to both weapon slots
    ProceduralArena::buildWeaponAttachments(scene, 0u);
    ProceduralArena::buildWeaponAttachments(scene, 1u);

    // Build TBDR-friendly hierarchical tactical operator submeshes for AI bots
    ProceduralArena::buildBotOperatorMeshes(scene);

    if (!m_physics.init(scene.collisionTriangles, m_manifest.playerSpawn)) {
        platform.logError("EngineApp", "Failed to initialize Jolt PhysicsWorld");
        return false;
    }

    m_audio.init(platform);
    m_hud.init();
    m_fps.reset(m_manifest.playerSpawn, m_manifest.playerSpawnYaw);
    m_viewmodel.configureSlot(0u, scene.weaponSlots[0]);
    m_viewmodel.configureSlot(1u, scene.weaponSlots[1]);
    m_bots.init(m_manifest, scene.botMeshes, m_physics, BotSystem::kDefaultActiveBots);
    m_br.init(m_manifest);

    m_playerHealth = kPlayerMaxHp;
    m_playerArmor = 50.0f;
    m_timeSinceLastHit = 10.0f;
    m_playerRespawnTimer = 0.0f;
    m_victoryResetTimer = 0.0f;
    m_damageVignettePulse = 0.0f;
    m_damageVignetteAngle = 0.0f;
    m_telemetryExpanded = false;
    m_settingsOpen = false;
    m_settingsFlashRow = -1;
    m_settingsFlashTimer = 0.0f;

    if (!m_renderer.initScene(platform, preferFifo, scene, m_manifest, m_hud)) {
        m_audio.shutdown();
        m_physics.shutdown();
        return false;
    }

    m_initialized = true;
    return true;
}

void EngineApp::shutdown(const PlatformServices& platform) {
    if (!m_initialized) {
        return;
    }
    m_audio.shutdown();
    m_physics.shutdown();
    m_renderer.shutdown(platform);
    m_initialized = false;
}

void EngineApp::onResize(Extent2D extent) {
    if (m_initialized) {
        m_renderer.onWindowResized(extent);
    }
}

void EngineApp::onPause() {
    if (m_initialized) {
        m_audio.onPause();
    }
}

void EngineApp::onResume() {
    if (m_initialized) {
        m_audio.onResume();
    }
}

void EngineApp::tick(f32 dt, InputState& input) {
    if (!m_initialized) {
        return;
    }

    dt = std::clamp(dt, 0.0001f, 0.1f);
    m_totalTime += dt;
    m_fpsAccumTime += dt;
    ++m_fpsAccumFrames;
    if (m_fpsAccumTime >= 0.25f) {
        m_smoothedFps = static_cast<f32>(m_fpsAccumFrames) / m_fpsAccumTime;
        m_smoothedFrameMs = (m_fpsAccumTime / static_cast<f32>(m_fpsAccumFrames)) * 1000.0f;
        m_fpsAccumTime = 0.0f;
        m_fpsAccumFrames = 0;
    }

    if (input.cycleQualityPressed) {
        m_renderer.setQualityTier(GraphicsQualityProfile::nextTier(m_renderer.qualityTier()));
        input.cycleQualityPressed = false;
        m_qualityFlash = 1.0f;
    }
    if (input.toggleTelemetryPressed) {
        m_telemetryExpanded = !m_telemetryExpanded;
        input.toggleTelemetryPressed = false;
    }
    if (input.toggleSettingsPressed) {
        m_settingsOpen = !m_settingsOpen;
        input.toggleSettingsPressed = false;
        m_qualityFlash = 1.0f;
        m_audio.play(SoundId::AdsClick, 0.42f, m_settingsOpen ? 1.08f : 0.90f);
    }

    const Extent2D logExt = m_renderer.logicalExtent();
    input.screenWidth = static_cast<f32>(logExt.width);
    input.screenHeight = static_cast<f32>(logExt.height);

    m_settingsFlashTimer = std::max(0.0f, m_settingsFlashTimer - dt);
    if (m_settingsFlashTimer <= 0.0f) {
        m_settingsFlashRow = -1;
    }

    // Handle live taps/clicks on the interactive Graphics Settings modal
    if (m_settingsOpen && input.uiTapJustPressed) {
        const HudLayout L = TelemetryHud::computeLayout(input.screenWidth, input.screenHeight);
        const f32 tx = input.uiTapX;
        const f32 ty = input.uiTapY;

        if (L.settingsCloseBtn.contains(tx, ty) || L.qualityBtn.contains(tx, ty) || !L.settingsModal.contains(tx, ty)) {
            m_settingsOpen = false;
            m_qualityFlash = 0.8f;
            m_audio.play(SoundId::AdsClick, 0.42f, 0.90f);
        } else {
            for (u32 row = 0; row < HudLayout::kSettingsRowCount; ++row) {
                if (L.settingsRows[row].contains(tx, ty)) {
                    GraphicsQualityProfile p = m_renderer.qualityProfile();
                    switch (row) {
                        case 0u: // Quality Preset
                            p = GraphicsQualityProfile::fromTier(GraphicsQualityProfile::nextTier(p.tier));
                            break;
                        case 1u: // Render Scale: 100% -> 85% -> 70% -> 100%
                            if (p.resolutionScale >= 0.95f) {
                                p.resolutionScale = 0.85f;
                            } else if (p.resolutionScale >= 0.78f) {
                                p.resolutionScale = 0.70f;
                            } else {
                                p.resolutionScale = 1.00f;
                            }
                            p.isCustom = true;
                            break;
                        case 2u: // Shadow Map: 2048 -> 1024 -> 512 -> 2048
                            if (p.shadowMapResolution >= 2048u) {
                                p.shadowMapResolution = 1024u;
                            } else if (p.shadowMapResolution >= 1024u) {
                                p.shadowMapResolution = 512u;
                            } else {
                                p.shadowMapResolution = 2048u;
                            }
                            p.isCustom = true;
                            break;
                        case 3u: // Half-Res Horizon SSAO
                            p.ssaoEnabled = !p.ssaoEnabled;
                            p.isCustom = true;
                            break;
                        case 4u: // Quarter-Res HDR Bloom
                            p.bloomEnabled = !p.bloomEnabled;
                            p.isCustom = true;
                            break;
                        case 5u: // Single-pass FXAA 3.11
                            p.fxaaEnabled = !p.fxaaEnabled;
                            p.isCustom = true;
                            break;
                        case 6u: // Military Tactical Color Grade
                            p.colorGradeEnabled = !p.colorGradeEnabled;
                            p.isCustom = true;
                            break;
                        case 7u: // Target FPS: 120 <-> 60
                            p.targetFrameRate = (p.targetFrameRate >= 90u) ? 60u : 120u;
                            p.isCustom = true;
                            break;
                        default:
                            break;
                    }
                    m_renderer.setGraphicsProfile(p);
                    m_settingsFlashRow = static_cast<i32>(row);
                    m_settingsFlashTimer = 0.28f;
                    m_audio.play(SoundId::AdsClick, 0.45f, 1.06f);
                    break;
                }
            }
        }
    }

    // Match reset on elimination or after celebrating Battle Royale Victory
    auto resetBrMatch = [&]() {
        m_playerHealth = kPlayerMaxHp;
        m_playerArmor = 50.0f;
        m_timeSinceLastHit = 10.0f;
        m_playerRespawnTimer = 0.0f;
        m_victoryResetTimer = 0.0f;
        m_damageVignettePulse = 0.0f;
        m_physics.teleportCharacter(m_manifest.playerSpawn);
        m_fps.reset(m_manifest.playerSpawn, m_manifest.playerSpawnYaw);
        m_viewmodel.refillAllAmmo();
        m_br.resetMatch();
        m_bots.resetMatch(m_physics);
    };

    const bool playerAlive = (m_playerHealth > 0.0f);
    if (!playerAlive) {
        m_playerRespawnTimer -= dt;
        if (m_playerRespawnTimer <= 0.0f) {
            resetBrMatch();
        }
    } else {
        if (m_br.isVictory()) {
            m_victoryResetTimer += dt;
            if (m_victoryResetTimer >= 5.5f) {
                resetBrMatch();
            }
        }
        m_timeSinceLastHit += dt;
        if (m_timeSinceLastHit >= kRegenDelaySec && !m_br.isPlayerInStorm() && m_playerHealth < kPlayerMaxHp) {
            m_playerHealth = std::min(kPlayerMaxHp, m_playerHealth + 18.0f * dt);
        }
    }

    // Freeze combat inputs during respawn transition or while Settings modal is open
    InputState effectiveInput = input;
    if (!playerAlive || m_settingsOpen) {
        effectiveInput.moveX = 0.0f;
        effectiveInput.moveY = 0.0f;
        effectiveInput.lookDeltaX = 0.0f;
        effectiveInput.lookDeltaY = 0.0f;
        effectiveInput.sprint = false;
        effectiveInput.crouchOrSlide = false;
        effectiveInput.jumpPressed = false;
        effectiveInput.fireHeld = false;
        effectiveInput.fireJustPressed = false;
        effectiveInput.adsHeld = false;
        effectiveInput.reloadPressed = false;
        effectiveInput.swapWeaponPressed = false;
        effectiveInput.selectWeaponSlot = -1;
    }

    m_fps.update(dt, effectiveInput, m_physics);
    m_viewmodel.update(dt, effectiveInput, m_fps);

    m_fireFlash = std::max(0.0f, m_fireFlash - dt * 7.0f);
    m_reloadFlash = std::max(0.0f, m_reloadFlash - dt * 6.0f);
    m_swapFlash = std::max(0.0f, m_swapFlash - dt * 5.0f);
    m_qualityFlash = std::max(0.0f, m_qualityFlash - dt * 6.0f);
    m_damageVignettePulse = std::max(0.0f, m_damageVignettePulse - dt * 2.2f);

    if (effectiveInput.reloadPressed) {
        m_reloadFlash = 1.0f;
    }
    if (m_viewmodel.weaponSwapJustTriggered()) {
        m_swapFlash = 1.0f;
        m_audio.play(SoundId::WeaponSwap, 0.78f, 1.0f);
    }
    if (m_viewmodel.firedThisFrame()) {
        m_fireFlash = 1.0f;
    }

    // Movement, ADS & reload audio events
    if (m_fps.adsJustToggled()) {
        m_audio.play(SoundId::AdsClick, 0.45f, effectiveInput.adsHeld ? 1.05f : 0.92f);
    }
    if (m_fps.slideJustStarted()) {
        m_audio.play(SoundId::SlideWhoosh, 0.65f, 1.0f);
    }
    if (m_fps.footstepJustTriggered()) {
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 p = 0.92f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.16f;
        m_audio.play(SoundId::Footstep, effectiveInput.sprint ? 0.50f : 0.34f, p);
    }
    if (m_viewmodel.dryFireJustTriggered()) {
        m_audio.play(SoundId::EmptyClick, 0.72f, 1.0f);
    }
    if (m_viewmodel.reloadMagOutJustTriggered()) {
        m_audio.play(SoundId::ReloadMagOut, 0.85f, 1.0f);
    }
    if (m_viewmodel.reloadMagInJustTriggered()) {
        m_audio.play(SoundId::ReloadMagIn, 0.92f, 1.0f);
    }
    if (m_viewmodel.reloadBoltJustTriggered()) {
        m_audio.play(SoundId::ReloadBolt, 0.90f, 1.0f);
    }
    if (m_physics.consumeShellClinkEvent()) {
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 cp = 0.92f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.18f;
        m_audio.play(SoundId::ShellClink, 0.42f, cp);
    }

    // Hitscan raycast against per-surface map geometry + bone-attached bot hitboxes
    if (m_viewmodel.firedThisFrame()) {
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 pitchJitter = 0.94f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.12f;
        const f32 volJitter = 0.88f + static_cast<f32>((m_audioRng >> 16) & 0xFFu) / 255.0f * 0.14f;
        const SoundId shotSfx = (m_viewmodel.activeSlot() == 0u) ? SoundId::RifleShot : SoundId::SmgShot;
        m_audio.play(shotSfx, volJitter, pitchJitter);

        const glm::vec3 camOrigin = m_fps.eyePosition();
        const glm::vec3 camDir = m_fps.forwardDir();
        const glm::vec3 rightDir = m_fps.rightDir();
        const glm::vec3 upDir = glm::normalize(glm::cross(rightDir, camDir));

        const f32 aspect = static_cast<f32>(std::max(1u, logExt.width)) / static_cast<f32>(std::max(1u, logExt.height));
        glm::mat4 worldProj = glm::perspective(glm::radians(m_fps.currentFovDegrees()), aspect, 0.10f, 560.0f);
        worldProj[1][1] *= -1.0f;
        const glm::mat4 invWorldViewProj = glm::inverse(worldProj * m_fps.viewMatrix());
        const glm::mat4 vmViewProj = m_viewmodel.weaponViewProjMatrix(m_fps, aspect);

        auto alignVmWorld = [&](glm::vec3 vmWorld) -> glm::vec3 {
            const glm::vec4 clip = vmViewProj * glm::vec4(vmWorld, 1.0f);
            if (clip.w <= 1e-4f) {
                return vmWorld;
            }
            const glm::vec2 ndc(clip.x / clip.w, clip.y / clip.w);
            const glm::vec4 farWorld = invWorldViewProj * glm::vec4(ndc, 1.0f, 1.0f);
            const glm::vec3 rayDir = glm::normalize(glm::vec3(farWorld) / farWorld.w - camOrigin);
            const f32 dist = std::max(0.18f, glm::length(vmWorld - camOrigin));
            return camOrigin + rayDir * dist;
        };

        const glm::vec3 muzzlePos = alignVmWorld(m_viewmodel.muzzleWorldPos(m_fps));
        const glm::vec3 portPos = alignVmWorld(m_viewmodel.ejectionPortWorldPos(m_fps));

        m_physics.spawnMuzzleFlash(muzzlePos, camDir, rightDir, upDir);
        m_physics.spawnGunSmoke(muzzlePos, camDir * 0.55f, 0.055f);
        m_physics.spawnGunSmoke(portPos, rightDir * 0.35f, 0.036f);
        m_physics.spawnEjectedShell(portPos, camDir, rightDir, upDir);

        RayHitResult hit;
        if (m_physics.castBulletRay(camOrigin, camDir, 280.0f, hit, true)) {
            m_physics.spawnTracer(muzzlePos, hit.point);

            if (hit.botId >= 0) {
                const ShotImpactOutcome res = m_bots.applyPlayerShotHit(
                    hit.botId, hit.hitZone, hit.distance,
                    m_viewmodel.activeSpec(), m_viewmodel.activeWeaponName(),
                    m_physics.characterPosition());
                if (res.hitBot) {
                    m_physics.spawnBotHitSparks(hit.point, hit.normal, res.headshot);
                    if (res.headshot) {
                        m_audio.play(SoundId::HitHeadshot, 0.92f, 1.0f);
                    } else {
                        m_audio.play(SoundId::HitBody, 0.78f, pitchJitter);
                    }
                    if (res.lethal) {
                        m_audio.play(SoundId::KillConfirm, 0.85f, 1.0f);
                    }
                }
            } else {
                m_physics.spawnImpactSparks(hit.point, hit.normal, hit.surfaceMaterial);
                m_physics.spawnImpactDecal(hit.point, hit.normal, hit.surfaceMaterial);

                SoundId impSfx = SoundId::ImpactConcrete;
                switch (hit.surfaceMaterial) {
                    case SurfaceMaterial::Metal:    impSfx = SoundId::ImpactMetal; break;
                    case SurfaceMaterial::Wood:     impSfx = SoundId::ImpactWood; break;
                    case SurfaceMaterial::Dirt:     impSfx = SoundId::ImpactDirt; break;
                    case SurfaceMaterial::Concrete:
                    default:                        impSfx = SoundId::ImpactConcrete; break;
                }
                m_audio.play(impSfx, 0.46f, pitchJitter);
            }
        } else {
            m_physics.spawnTracer(muzzlePos, camOrigin + camDir * 140.0f);
        }
    }

    // Keep player safely on Arbor Vale island if they wade past the deep ocean shelf
    glm::vec3 playerPos = m_physics.characterPosition();
    if (playerPos.y < -1.85f) {
        const f32 clampedX = std::clamp(playerPos.x, -m_manifest.worldHalfExtent + 22.0f, m_manifest.worldHalfExtent - 22.0f);
        const f32 clampedZ = std::clamp(playerPos.z, -m_manifest.worldHalfExtent + 22.0f, m_manifest.worldHalfExtent - 22.0f);
        const f32 landY = std::max(0.4f, MapLoader::sampleArborValeHeight(clampedX, clampedZ)) + 1.2f;
        m_physics.teleportCharacter(glm::vec3(clampedX, landY, clampedZ));
        playerPos = m_physics.characterPosition();
    }

    // Update staggered 20 Hz tactical AI bots with Safe Zone inward rotation
    const glm::vec3 playerEye = m_fps.eyePosition();
    m_bots.update(dt, playerPos, playerEye, m_playerHealth > 0.0f,
                  m_br.currentZoneCenter(), m_br.currentZoneRadius(), m_physics);

    const u32 botShots = m_bots.shotEventCount();
    const BotShotEvent* events = m_bots.shotEvents();
    for (u32 s = 0; s < botShots; ++s) {
        const BotShotEvent& ev = events[s];
        const glm::vec3 shotVec = ev.targetPos - ev.muzzlePos;
        const f32 shotLen = glm::length(shotVec);
        const glm::vec3 shotDir = (shotLen > 1e-4f) ? (shotVec / shotLen) : glm::vec3(0.0f, 0.0f, -1.0f);
        const glm::vec3 side = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), shotDir) + glm::vec3(1e-4f, 0.0f, 0.0f));
        const glm::vec3 up = glm::cross(shotDir, side);

        m_physics.spawnMuzzleFlash(ev.muzzlePos, shotDir, side, up);
        m_physics.spawnTracer(ev.muzzlePos, ev.targetPos, {1.0f, 0.36f, 0.14f, 0.92f});

        // Distance-attenuated hostile gunfire crack across open island terrain
        const f32 dist = glm::length(ev.attackerPos - playerEye);
        const f32 atten = std::clamp(1.0f - dist / 95.0f, 0.16f, 0.85f);
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 bp = 0.90f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.20f;
        m_audio.play(SoundId::BotShot, atten * 0.68f, bp);

        if (ev.hitPlayer && m_playerHealth > 0.0f) {
            // Armor shield plates absorb incoming ballistic damage before HP
            const f32 armorAbsorb = std::min(m_playerArmor, ev.damage);
            m_playerArmor -= armorAbsorb;
            const f32 hpDamage = ev.damage - armorAbsorb;
            m_playerHealth = std::max(0.0f, m_playerHealth - hpDamage);
            m_timeSinceLastHit = 0.0f;
            m_damageVignettePulse = std::min(1.0f, m_damageVignettePulse + (hpDamage > 0.0f ? 0.72f : 0.42f));

            const glm::vec3 toAtt = ev.attackerPos - playerEye;
            const glm::vec3 fwdH = glm::normalize(glm::vec3(m_fps.forwardDir().x, 0.0f, m_fps.forwardDir().z) + glm::vec3(1e-5f, 0.0f, 0.0f));
            const glm::vec3 rightH = glm::normalize(glm::vec3(m_fps.rightDir().x, 0.0f, m_fps.rightDir().z) + glm::vec3(1e-5f, 0.0f, 0.0f));
            m_damageVignetteAngle = std::atan2(glm::dot(toAtt, rightH), glm::dot(toAtt, fwdH));

            m_fps.addCameraKick(0.008f, (bp - 1.0f) * 0.04f, (bp - 1.0f) * 0.06f);
            m_audio.play(SoundId::PlayerHurt, 0.85f, bp);

            if (m_playerHealth <= 0.0f) {
                m_bots.notifyPlayerEliminated("HOSTILE");
                m_playerRespawnTimer = 2.0f;
                m_damageVignettePulse = 1.0f;
            }
        }
    }

    // Update Battle Royale Safe Zone, POI discovery, supply caches, and Recon Contracts
    f32 stormDmg = 0.0f;
    const BrPickupOutcome brPick = m_br.update(
        dt, playerPos, m_playerHealth > 0.0f, m_bots.aliveBotCount(),
        m_playerHealth, kPlayerMaxHp, m_playerArmor, stormDmg);
    if (brPick.refillAmmo) {
        m_viewmodel.refillAllAmmo();
    }
    if (brPick.pickedUp) {
        m_audio.play(brPick.contractCompleted ? SoundId::KillConfirm : SoundId::ReloadMagIn,
                     0.82f, brPick.contractCompleted ? 1.04f : 1.12f);
    }
    if (stormDmg > 0.0f) {
        m_timeSinceLastHit = 0.0f;
        m_damageVignettePulse = std::min(1.0f, m_damageVignettePulse + 0.48f);
        m_audio.play(SoundId::PlayerHurt, 0.50f, 0.88f);
        if (m_playerHealth <= 0.0f) {
            m_bots.notifyPlayerEliminated("STORM");
            m_playerRespawnTimer = 2.0f;
            m_damageVignettePulse = 1.0f;
        }
    }

    m_physics.updateEffects(dt, playerEye);

    // Compute combined damage vignette (directional hit pulse + subtle low-HP crimson edge heartbeat)
    f32 lowHpVignette = 0.0f;
    if (m_playerHealth < 35.0f) {
        const f32 severity = std::clamp((35.0f - m_playerHealth) / 35.0f, 0.0f, 1.0f);
        lowHpVignette = severity * (0.28f + 0.16f * (0.5f + 0.5f * std::sin(m_totalTime * 7.5f)));
    }
    if (m_br.isPlayerInStorm()) {
        lowHpVignette = std::max(lowHpVignette, 0.22f + 0.12f * (0.5f + 0.5f * std::sin(m_totalTime * 6.0f)));
    }

    CombatRenderState combat{};
    combat.playerHealth = m_playerHealth;
    combat.playerMaxHealth = kPlayerMaxHp;
    combat.playerArmor = m_playerArmor;
    combat.playerMaxArmor = kPlayerMaxArmor;
    combat.damageVignetteIntensity = std::clamp(std::max(m_damageVignettePulse, lowHpVignette), 0.0f, 1.0f);
    combat.damageVignetteAngleRad = m_damageVignetteAngle;
    combat.fireFlash = m_fireFlash;
    combat.reloadFlash = m_reloadFlash;
    combat.swapFlash = m_swapFlash;
    combat.qualityFlash = m_qualityFlash;
    combat.telemetryExpanded = m_telemetryExpanded;
    combat.settingsOpen = m_settingsOpen;
    combat.settingsFlashRow = m_settingsFlashRow;
    combat.settingsFlashTimer = m_settingsFlashTimer;

    // Consume single-frame input edges
    input.lookDeltaX = 0.0f;
    input.lookDeltaY = 0.0f;
    input.fireJustPressed = false;
    input.jumpPressed = false;
    input.reloadPressed = false;
    input.swapWeaponPressed = false;
    input.selectWeaponSlot = -1;
    input.toggleTelemetryPressed = false;
    input.toggleSettingsPressed = false;
    input.uiTapJustPressed = false;

    m_renderer.renderFrame(m_fps, m_viewmodel, m_physics, m_bots, m_br, m_hud, input, combat,
                           m_totalTime, m_smoothedFps, m_smoothedFrameMs,
                           m_audio.statusText(), m_isAndroid);
}

} // namespace g68
