#include "engine/EngineApp.hpp"
#include "engine/assets/ProceduralArena.hpp"
#include "drydock7/CombatVFX.hpp"
#include "drydock7/MapLoader.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace g68 {

bool EngineApp::init(const PlatformServices& platform, bool preferDiscreteGpu, bool preferFifo, bool isAndroid) {
    m_platform = &platform;
    m_isAndroid = isAndroid;

    if (!m_renderer.initDevice(platform, preferDiscreteGpu)) {
        return false;
    }

    m_hud.init();
    m_projHits.init(PhysicsWorld::kMaxProjectileHits);
    m_grenEvents.init(PhysicsWorld::kMaxGrenades);
    if (!m_renderer.initCore(platform, preferFifo, m_hud, isAndroid)) {
        return false;
    }
    m_unthrottledProfile = m_renderer.qualityProfile();
    m_thermalThrottleLevel = 0;

    m_audio.init(platform);

    m_playerHealth = kPlayerMaxHp;
    m_playerArmor = 100.0f;
    m_timeSinceLastHit = 10.0f;
    m_playerRespawnTimer = 0.0f;
    m_victoryResetTimer = 0.0f;
    m_damageVignettePulse = 0.0f;
    m_damageVignetteAngle = 0.0f;
    m_telemetryExpanded = false;
    m_settingsOpen = false;
    m_settingsFlashRow = -1;
    m_settingsFlashTimer = 0.0f;
    m_armoryOpen = false;
    m_armoryTargetSlot = 0;
    m_armoryClassFilter = 0;
    m_armoryFlashWeapon = -1;
    m_armoryFlashTimer = 0.0f;
    m_hitMarkerArmorBreakTimer = 0.0f;
    m_frontendFlashBtn = -1;
    m_frontendFlashTimer = 0.0f;
    m_hudEditorOpen = false;
    m_hudEditorSelected = HudWidgetId::RightFire;
    m_hudEditorDragging = false;
    m_hudEditorDragSlider = -1;
    m_playerCash = 16550u;
    m_pingFlash = 0.0f;
    m_uavFlash = 0.0f;
    m_uavSweepTimer = 0.0f;

    // Restore persisted customizable Warzone Mobile HUD layout (or default 1:1 WZM layout)
    m_hudConfig = HudCustomizationConfig::makePreset(HudPresetId::WarzoneMobileDefault);
    {
        std::vector<u8> savedHud;
        if (platform.readCacheFile("hud_custom_layout.cfg", savedHud) && !savedHud.empty()) {
            m_hudConfig.deserialize(savedHud.data(), savedHud.size());
        }
    }
    m_hudEditBackup = m_hudConfig;

    m_selectedMapId = GameMapId::Drydock7;
    m_loadedMapId = GameMapId::Drydock7;
    beginAsyncLoad(GameMapId::Drydock7, AppScreen::Lobby);

    m_initialized = true;
    return true;
}

void EngineApp::shutdown(const PlatformServices& platform) {
    if (!m_initialized) {
        return;
    }
    m_pendingScene.reset();
    m_audio.shutdown();
    m_physics.shutdown();
    m_renderer.shutdown(platform);
    m_platform = nullptr;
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

void EngineApp::setAdpfThermalHeadroom(f32 headroom) noexcept {
    if (!m_initialized || std::isnan(headroom)) {
        return;
    }
    u32 nextLevel = 0;
    if (headroom >= 0.95f) {
        nextLevel = 3;
    } else if (headroom >= 0.85f) {
        nextLevel = 2;
    } else if (headroom >= 0.75f) {
        nextLevel = 1;
    }
    if (nextLevel == m_thermalThrottleLevel) {
        return;
    }
    m_thermalThrottleLevel = nextLevel;

    GraphicsQualityProfile scaled = m_unthrottledProfile;
    if (nextLevel == 1u) {
        scaled.resolutionScale = std::min(scaled.resolutionScale, 0.72f);
        scaled.isCustom = true;
    } else if (nextLevel == 2u) {
        scaled.resolutionScale = std::min(scaled.resolutionScale, 0.65f);
        scaled.ssaoEnabled = false;
        scaled.targetFrameRate = std::min(scaled.targetFrameRate, 60u);
        scaled.isCustom = true;
    } else if (nextLevel >= 3u) {
        scaled.resolutionScale = std::min(scaled.resolutionScale, 0.58f);
        scaled.ssaoEnabled = false;
        scaled.bloomEnabled = false;
        scaled.targetFrameRate = std::min(scaled.targetFrameRate, 45u);
        scaled.isCustom = true;
    }

    m_renderer.setGraphicsProfile(scaled);
    if (m_platform) {
        m_platform->logInfo("ADPF", "Thermal headroom=%.2f -> throttle level %u (scale=%.0f%%, ssao=%d, bloom=%d, fps=%u)",
                            headroom, nextLevel, scaled.resolutionScale * 100.0f,
                            scaled.ssaoEnabled ? 1 : 0, scaled.bloomEnabled ? 1 : 0, scaled.targetFrameRate);
    }
}

void EngineApp::beginAsyncLoad(GameMapId mapId, AppScreen targetScreen) {
    m_pendingScene.reset();
    m_pendingMapId = mapId;
    m_selectedMapId = mapId;
    m_loadingTargetScreen = targetScreen;
    m_screen = AppScreen::Loading;
    m_settingsOpen = false;
    m_armoryOpen = false;
    m_hudEditorOpen = false;
    m_hudEditorDragging = false;
    m_hudEditorDragSlider = -1;
    m_loadStage = 0;
    m_pendingLightmapIdx = -1;
    m_loadTargetProgress = 0.12f;
    m_loadVisualProgress = 0.05f;
    m_loadStageText = "PREPARING ENGINE & AUDIO CORE...";
    m_loadReady = false;
    m_loadReadyHoldTimer = 0.0f;
}

void EngineApp::resetMatchForCurrentMap() {
    m_playerHealth = kPlayerMaxHp;
    m_playerArmor = 100.0f;
    m_armorPlatesReserve = 2u;
    m_fragCount = 2u;
    m_smokeCount = 1u;
    m_flashCount = 1u;
    m_flashbangBlind = 0.0f;
    m_fragFlash = 0.0f;
    m_plateFlash = 0.0f;
    m_timeSinceLastHit = 10.0f;
    m_playerRespawnTimer = 0.0f;
    m_victoryResetTimer = 0.0f;
    m_damageVignettePulse = 0.0f;
    m_damageVignetteAngle = 0.0f;
    m_armorBrokenBannerTimer = 0.0f;
    m_hitMarkerArmorBreakTimer = 0.0f;
    m_hudToastTimer = 0.0f;
    m_damageIndicators.clear();
    m_physics.teleportCharacter(m_manifest.playerSpawn);
    m_fps.reset(m_manifest.playerSpawn, m_manifest.playerSpawnYaw);
    m_viewmodel.setUnlimitedReserveAmmo(m_manifest.isFiringRange);
    m_viewmodel.refillAllAmmo();
    m_br.resetMatch();
    m_bots.resetMatch(m_physics);
    m_range.setEnabled(m_manifest.isFiringRange);
}

void EngineApp::computeLobbyCamera(glm::vec3& outPos, glm::vec3& outTarget) const noexcept {
    const f32 ang = m_totalTime * 0.14f;
    switch (m_loadedMapId) {
        case GameMapId::DeltaFiringRange:
            outTarget = glm::vec3(0.0f, 1.55f, -24.0f);
            outPos = glm::vec3(std::sin(ang) * 7.2f, 3.25f, 4.2f);
            break;
        case GameMapId::BlacksiteArena:
            outTarget = glm::vec3(0.0f, 3.0f, 0.0f);
            outPos = outTarget + glm::vec3(std::cos(ang) * 32.0f, 12.5f, std::sin(ang) * 32.0f);
            break;
        case GameMapId::PortTemperaBlitz:
            outTarget = glm::vec3(4.0f, 4.0f, 62.0f);
            outPos = outTarget + glm::vec3(std::cos(ang) * 42.0f, 16.0f, std::sin(ang) * 42.0f);
            break;
        case GameMapId::Drydock7:
            outTarget = glm::vec3(0.0f, 1.4f, 0.0f);
            outPos = glm::vec3(std::cos(ang) * 28.0f, 11.5f, std::sin(ang) * 28.0f);
            break;
        case GameMapId::ArborValeBr:
        default:
            outTarget = glm::vec3(0.0f, 4.5f, 14.0f);
            outPos = outTarget + glm::vec3(std::cos(ang) * 64.0f, 22.0f, std::sin(ang) * 64.0f);
            break;
    }
}

void EngineApp::stepLoadingStage(f32 dt) {
    if (!m_platform) {
        return;
    }
    const bool astc = m_renderer.supportsAstcLdr();

    switch (m_loadStage) {
        case 0u: {
            m_pendingScene = std::make_unique<LoadedSceneData>();
            m_pendingLightmapIdx = -1;
            ProceduralArena::buildEnvironment(false, false, *m_pendingScene, m_pendingLightmapIdx);
            m_loadStage = 1u;
            m_loadWeaponCursor = 0u;
            m_loadTargetProgress = 0.30f;
            m_loadStageText = "LOADING PBR WEAPONRY...";
            break;
        }
        case 1u: {
            if (m_loadWeaponCursor < kWarzoneArsenalCount) {
                const u32 i = m_loadWeaponCursor;
                const WarzoneWeaponDef& def = WarzoneArsenal::getByIndex(i);
                i32 reusedSrc = -1;
                if (!def.preferProceduralSilhouette && def.glbAssetPath && def.glbAssetPath[0] != '\0') {
                    for (u32 j = 0; j < i; ++j) {
                        const WarzoneWeaponDef& prevDef = WarzoneArsenal::getByIndex(j);
                        if (!prevDef.preferProceduralSilhouette && prevDef.glbAssetPath &&
                            std::strcmp(prevDef.glbAssetPath, def.glbAssetPath) == 0 &&
                            !m_pendingScene->weaponSlots[j].isProceduralFallback &&
                            !m_pendingScene->weaponSlots[j].parts.empty()) {
                            reusedSrc = static_cast<i32>(j);
                            break;
                        }
                    }
                }

                if (reusedSrc >= 0) {
                    const WarzoneWeaponDef& prevDef = WarzoneArsenal::getByIndex(static_cast<u32>(reusedSrc));
                    const WeaponModelData& srcSlot = m_pendingScene->weaponSlots[static_cast<u32>(reusedSrc)];
                    WeaponModelData& dstSlot = m_pendingScene->weaponSlots[i];
                    dstSlot = srcSlot;
                    const f32 ratio = (prevDef.targetLengthMeters > 0.05f)
                        ? (def.targetLengthMeters / prevDef.targetLengthMeters)
                        : 1.0f;
                    if (std::abs(ratio - 1.0f) > 1e-3f) {
                        const glm::mat4 sMat = glm::scale(glm::mat4(1.0f), glm::vec3(ratio));
                        for (auto& part : dstSlot.parts) {
                            part.model = sMat * part.model;
                            part.worldBounds.min[0] *= ratio; part.worldBounds.min[1] *= ratio; part.worldBounds.min[2] *= ratio;
                            part.worldBounds.max[0] *= ratio; part.worldBounds.max[1] *= ratio; part.worldBounds.max[2] *= ratio;
                        }
                        dstSlot.muzzleLocalPos *= ratio;
                        dstSlot.ejectionPortLocalPos *= ratio;
                        dstSlot.opticMountLocalPos *= ratio;
                        dstSlot.rightHandAnchor *= ratio;
                        dstSlot.leftHandAnchor *= ratio;
                        dstSlot.magAnchor *= ratio;
                        dstSlot.chargingHandleAnchor *= ratio;
                        if (dstSlot.hasCustomAdsPose) {
                            dstSlot.adsPose = dstSlot.hasAuthoredScope
                                ? glm::vec3{-dstSlot.opticMountLocalPos.x, -dstSlot.opticMountLocalPos.y, -0.235f - dstSlot.opticMountLocalPos.z}
                                : glm::vec3{-dstSlot.opticMountLocalPos.x, -dstSlot.opticMountLocalPos.y - 0.006f, -0.220f - dstSlot.opticMountLocalPos.z};
                        }
                    }
                } else {
                    bool loadedGlb = false;
                    if (!def.preferProceduralSilhouette && def.glbAssetPath && def.glbAssetPath[0] != '\0') {
                        loadedGlb = GltfLoader::loadFromAsset(
                            *m_platform, def.glbAssetPath, astc, true, -1, *m_pendingScene, i, def.targetLengthMeters);
                    }
                    if (!loadedGlb) {
                        ProceduralArena::buildWarzoneWeaponSilhouette(i, def, *m_pendingScene);
                    }
                }
                m_pendingScene->weaponSlots[i].displayName = def.displayName;
                ++m_loadWeaponCursor;
                m_loadTargetProgress = 0.30f + 0.22f * (static_cast<f32>(m_loadWeaponCursor) / static_cast<f32>(std::max(1u, kWarzoneArsenalCount)));
                m_loadStageText = "LOADING PBR WEAPONRY...";
                break;
            }

            // Pass 2: Load permanent Master First-Person Arms & third-person Tactical Operator character
            GltfLoader::loadMasterFpArmsFromAsset(*m_platform, "characters/master_fp_arms.glb", astc, *m_pendingScene);
            for (u32 i = 0; i < kWarzoneArsenalCount; ++i) {
                ProceduralArena::buildWeaponAttachments(*m_pendingScene, i);
            }
            std::snprintf(m_primaryWeaponName, sizeof(m_primaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(0u));
            std::snprintf(m_secondaryWeaponName, sizeof(m_secondaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(1u));

            GltfLoader::loadBotOperatorFromAsset(*m_platform, "characters/operator.glb", astc, *m_pendingScene);
            ProceduralArena::buildBotOperatorMeshes(*m_pendingScene);

            m_loadStage = 2u;
            m_loadTargetProgress = 0.56f;
            m_loadStageText = "BUILDING DEPLOYMENT SECTOR...";
            break;
        }
        case 2u: {
            MapLoader::loadMap(m_pendingMapId, *m_platform, astc, m_pendingLightmapIdx, *m_pendingScene, m_manifest);
            m_loadStage = 3u;
            m_loadTargetProgress = 0.78f;
            m_loadStageText = "INITIALIZING JOLT PHYSICS & AI...";
            break;
        }
        case 3u: {
            m_physics.shutdown();
            m_physics.clearLadders();
            if (!m_physics.init(m_pendingScene->collisionTriangles, m_manifest.playerSpawn)) {
                m_platform->logError("EngineApp", "Failed to initialize Jolt PhysicsWorld");
            }
            if (m_manifest.drydockData) {
                for (const auto& col : m_manifest.drydockData->colliders) {
                    if (col.isLadder) {
                        m_physics.addLadderVolume({
                            {col.aabb.min.x, col.aabb.min.y, col.aabb.min.z},
                            {col.aabb.max.x, col.aabb.max.y, col.aabb.max.z}
                        });
                    }
                }
            }
            m_fps.setBaseEyeHeight(m_manifest.playerEyeHeight);
            m_fps.reset(m_manifest.playerSpawn, m_manifest.playerSpawnYaw);

            std::string rifleInspectJson;
            std::string smgInspectJson;
            {
                std::vector<u8> bytes;
                if (m_platform->readBinaryAsset("animations/m4a1_inspect.notetracks.json", bytes) && !bytes.empty()) {
                    rifleInspectJson.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                }
                bytes.clear();
                if (m_platform->readBinaryAsset("animations/mp5_inspect.notetracks.json", bytes) && !bytes.empty()) {
                    smgInspectJson.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                }
            }
            for (u32 i = 0; i < kWarzoneArsenalCount; ++i) {
                const WarzoneWeaponDef& def = WarzoneArsenal::getByIndex(i);
                m_viewmodel.configureArsenalSlot(i, def, m_pendingScene->weaponSlots[i]);
                if (def.usesSmgInspectRig && !smgInspectJson.empty()) {
                    m_viewmodel.loadInspectNotetracksJson(i, smgInspectJson);
                } else if (!rifleInspectJson.empty()) {
                    m_viewmodel.loadInspectNotetracksJson(i, rifleInspectJson);
                }
            }
            std::snprintf(m_primaryWeaponName, sizeof(m_primaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(0u));
            std::snprintf(m_secondaryWeaponName, sizeof(m_secondaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(1u));
            m_viewmodel.configureMasterArms(m_pendingScene->masterFpArms);
            m_viewmodel.setUnlimitedReserveAmmo(m_manifest.isFiringRange);
            m_viewmodel.refillAllAmmo();
            m_bots.init(m_manifest, m_pendingScene->botMeshes, m_physics, m_manifest.recommendedBotCount);
            m_range.setEnabled(m_manifest.isFiringRange);

            const char* introBanner = nullptr;
            if (m_pendingMapId == GameMapId::DeltaFiringRange) {
                introBanner = "BLACK SITE RANGE - 10M-100M";
            } else if (m_pendingMapId == GameMapId::PortTemperaBlitz) {
                introBanner = "PORT TEMPERA BLITZ - FAST ZONE";
            } else if (m_pendingMapId == GameMapId::BlacksiteArena) {
                introBanner = "BLACKSITE ARENA - CQB SKIRMISH";
            } else if (m_pendingMapId == GameMapId::Drydock7) {
                introBanner = "DRYDOCK-7 - COASTAL BATTLEGROUND";
            }
            m_br.init(m_manifest, introBanner);

            m_loadStage = 4u;
            m_loadTargetProgress = 0.94f;
            m_loadStageText = "UPLOADING PBR SCENE & HDRI SKY...";
            break;
        }
        case 4u: {
            if (!m_renderer.uploadWorldScene(*m_pendingScene, m_manifest)) {
                m_platform->logError("EngineApp", "Failed to upload world scene to GPU");
            }
            m_pendingScene.reset();
            m_loadedMapId = m_pendingMapId;
            m_selectedMapId = m_pendingMapId;
            resetMatchForCurrentMap();

            m_loadStage = 5u;
            m_loadTargetProgress = 1.0f;
            m_loadStageText = "DEPLOYMENT READY";
            m_loadReady = true;
            m_loadReadyHoldTimer = 0.25f;
            break;
        }
        default: {
            if (m_loadVisualProgress >= 0.995f) {
                m_loadReadyHoldTimer -= dt;
                if (m_loadReadyHoldTimer <= 0.0f) {
                    if (m_loadingTargetScreen == AppScreen::Playing) {
                        resetMatchForCurrentMap();
                    }
                    m_screen = m_loadingTargetScreen;
                }
            }
            break;
        }
    }

    const f32 stepSpeed = (m_loadStage >= 5u) ? 4.5f : 3.2f;
    m_loadVisualProgress = std::min(m_loadTargetProgress, m_loadVisualProgress + dt * stepSpeed);
}

void EngineApp::handleArmoryTap(f32 tx, f32 ty, f32 screenW, f32 screenH) {
    const HudLayout L = TelemetryHud::computeLayout(screenW, screenH, &m_hudConfig);
    if (L.armoryCloseBtn.contains(tx, ty) || L.hudArmoryBtn.contains(tx, ty) || !L.armoryModal.contains(tx, ty)) {
        m_armoryOpen = false;
        m_audio.play(SoundId::AdsClick, 0.42f, 0.90f);
        return;
    }
    for (u32 s = 0; s < 2u; ++s) {
        if (L.armorySlotTabs[s].contains(tx, ty)) {
            m_armoryTargetSlot = s;
            m_audio.play(SoundId::AdsClick, 0.45f, 1.06f);
            return;
        }
    }
    for (u32 c = 0; c < HudLayout::kArmoryClassTabCount; ++c) {
        if (L.armoryClassTabs[c].contains(tx, ty)) {
            m_armoryClassFilter = c;
            m_audio.play(SoundId::AdsClick, 0.45f, 1.02f);
            return;
        }
    }
    for (u32 i = 0; i < kWarzoneArsenalCount; ++i) {
        if (L.armoryCards[i].contains(tx, ty)) {
            const WarzoneWeaponDef& def = WarzoneArsenal::getByIndex(i);
            m_viewmodel.equipLoadoutWeapon(m_armoryTargetSlot, def.id);
            std::snprintf(m_primaryWeaponName, sizeof(m_primaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(0u));
            std::snprintf(m_secondaryWeaponName, sizeof(m_secondaryWeaponName), "%s", m_viewmodel.loadoutWeaponName(1u));
            m_armoryFlashWeapon = static_cast<i32>(i);
            m_armoryFlashTimer = 0.30f;
            m_swapFlash = 1.0f;
            m_audio.play(SoundId::WeaponSwap, 0.78f, 1.04f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "EQUIPPED %s [%s]",
                          def.displayName, m_armoryTargetSlot == 0u ? "PRIMARY" : "SECONDARY");
            m_hudToastTimer = 1.8f;
            return;
        }
    }
}

void EngineApp::openHudEditor() {
    m_hudEditBackup = m_hudConfig;
    m_hudEditorOpen = true;
    m_hudEditorDragging = false;
    m_hudEditorDragSlider = -1;
    m_settingsOpen = false;
    m_armoryOpen = false;
    if (m_screen != AppScreen::Playing) {
        m_screen = AppScreen::Playing;
    }
    m_audio.play(SoundId::AdsClick, 0.46f, 1.12f);
}

void EngineApp::saveHudConfig() const {
    if (!m_platform) {
        return;
    }
    const std::vector<u8> bytes = m_hudConfig.serialize();
    if (!bytes.empty()) {
        m_platform->writeCacheFile("hud_custom_layout.cfg", bytes.data(), bytes.size());
    }
}

void EngineApp::handleHudEditorInput(const InputState& input) {
    const f32 W = std::max(1.0f, input.screenWidth);
    const f32 H = std::max(1.0f, input.screenHeight);
    const HudLayout L = TelemetryHud::computeLayout(W, H, &m_hudConfig);

    if (input.uiPointerJustReleased) {
        m_hudEditorDragging = false;
        m_hudEditorDragSlider = -1;
    }

    if (input.uiTapJustPressed) {
        const f32 tx = input.uiTapX;
        const f32 ty = input.uiTapY;

        if (L.hudEditorPanel.contains(tx, ty)) {
            if (L.hudEditorScaleMinus.contains(tx, ty)) {
                m_hudConfig.adjustWidgetScale(m_hudEditorSelected, -0.05f);
                m_audio.play(SoundId::AdsClick, 0.40f, 0.94f);
            } else if (L.hudEditorScalePlus.contains(tx, ty)) {
                m_hudConfig.adjustWidgetScale(m_hudEditorSelected, +0.05f);
                m_audio.play(SoundId::AdsClick, 0.40f, 1.08f);
            } else if (L.hudEditorScaleTrack.contains(tx, ty)) {
                m_hudEditorDragSlider = 0;
                const f32 t = std::clamp((tx - L.hudEditorScaleTrack.x) / std::max(1.0f, L.hudEditorScaleTrack.w), 0.0f, 1.0f);
                m_hudConfig.setWidgetScale(m_hudEditorSelected, 0.55f + t * (1.65f - 0.55f));
                m_audio.play(SoundId::AdsClick, 0.38f, 1.04f);
            } else if (L.hudEditorAlphaMinus.contains(tx, ty)) {
                m_hudConfig.adjustWidgetOpacity(m_hudEditorSelected, -0.05f);
                m_audio.play(SoundId::AdsClick, 0.40f, 0.94f);
            } else if (L.hudEditorAlphaPlus.contains(tx, ty)) {
                m_hudConfig.adjustWidgetOpacity(m_hudEditorSelected, +0.05f);
                m_audio.play(SoundId::AdsClick, 0.40f, 1.08f);
            } else if (L.hudEditorAlphaTrack.contains(tx, ty)) {
                m_hudEditorDragSlider = 1;
                const f32 t = std::clamp((tx - L.hudEditorAlphaTrack.x) / std::max(1.0f, L.hudEditorAlphaTrack.w), 0.0f, 1.0f);
                m_hudConfig.setWidgetOpacity(m_hudEditorSelected, 0.20f + t * (1.00f - 0.20f));
                m_audio.play(SoundId::AdsClick, 0.38f, 1.04f);
            } else if (L.hudEditorVisBtn.contains(tx, ty)) {
                m_hudConfig.toggleWidgetVisible(m_hudEditorSelected);
                m_audio.play(SoundId::AdsClick, 0.42f, 1.02f);
            } else if (L.hudEditorGridBtn.contains(tx, ty)) {
                m_hudConfig.snapToGrid = !m_hudConfig.snapToGrid;
                m_audio.play(SoundId::AdsClick, 0.42f, m_hudConfig.snapToGrid ? 1.10f : 0.92f);
            } else if (L.hudEditorResetBtn.contains(tx, ty)) {
                m_hudConfig.applyPreset(HudPresetId::WarzoneMobileDefault);
                m_audio.play(SoundId::ReloadBolt, 0.50f, 1.04f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "HUD RESET TO WZM DEFAULT");
                m_hudToastTimer = 1.4f;
            } else if (L.hudEditorCancelBtn.contains(tx, ty)) {
                m_hudConfig = m_hudEditBackup;
                m_hudEditorOpen = false;
                m_hudEditorDragging = false;
                m_hudEditorDragSlider = -1;
                m_audio.play(SoundId::AdsClick, 0.42f, 0.88f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "HUD CHANGES DISCARDED");
                m_hudToastTimer = 1.4f;
            } else if (L.hudEditorSaveBtn.contains(tx, ty)) {
                m_hudConfig.clampAll();
                saveHudConfig();
                m_hudEditorOpen = false;
                m_hudEditorDragging = false;
                m_hudEditorDragSlider = -1;
                m_audio.play(SoundId::KillConfirm, 0.54f, 1.08f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "CUSTOM HUD LAYOUT SAVED");
                m_hudToastTimer = 1.8f;
            } else {
                for (u32 p = 0; p < static_cast<u32>(HudPresetId::Count); ++p) {
                    if (L.hudEditorPresetBtns[p].contains(tx, ty)) {
                        const auto pid = static_cast<HudPresetId>(p);
                        m_hudConfig.applyPreset(pid);
                        m_audio.play(SoundId::WeaponSwap, 0.54f, 1.06f);
                        std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "PRESET: %s",
                                      HudCustomizationConfig::presetLabel(pid));
                        m_hudToastTimer = 1.4f;
                        break;
                    }
                }
            }
            return;
        }

        // Hit-test all 17 HUD widgets (prioritize smaller buttons if overlapping larger dock)
        i32 bestIdx = -1;
        f32 bestArea = 1e12f;
        for (u32 i = 0; i < kHudWidgetCount; ++i) {
            const HudRect& wr = L.widgetRects[i];
            if (wr.contains(tx, ty)) {
                const f32 area = wr.w * wr.h;
                if (area < bestArea) {
                    bestArea = area;
                    bestIdx = static_cast<i32>(i);
                }
            }
        }
        if (bestIdx >= 0) {
            m_hudEditorSelected = static_cast<HudWidgetId>(bestIdx);
            const HudRect& wr = L.widgetRects[bestIdx];
            m_hudDragOffsetPx = {wr.centerX() - tx, wr.centerY() - ty};
            m_hudEditorDragging = true;
            m_hudEditorDragSlider = -1;
            m_audio.play(SoundId::AdsClick, 0.36f, 1.10f);
        }
    }

    // Continuous drag update for sliders or selected HUD widget
    if (input.uiPointerDown) {
        if (m_hudEditorDragSlider == 0) {
            const f32 t = std::clamp((input.uiPointerX - L.hudEditorScaleTrack.x) /
                                     std::max(1.0f, L.hudEditorScaleTrack.w), 0.0f, 1.0f);
            m_hudConfig.setWidgetScale(m_hudEditorSelected, 0.55f + t * (1.65f - 0.55f));
        } else if (m_hudEditorDragSlider == 1) {
            const f32 t = std::clamp((input.uiPointerX - L.hudEditorAlphaTrack.x) /
                                     std::max(1.0f, L.hudEditorAlphaTrack.w), 0.0f, 1.0f);
            m_hudConfig.setWidgetOpacity(m_hudEditorSelected, 0.20f + t * (1.00f - 0.20f));
        } else if (m_hudEditorDragging) {
            const f32 nx = (input.uiPointerX + m_hudDragOffsetPx.x) / W;
            const f32 ny = (input.uiPointerY + m_hudDragOffsetPx.y) / H;
            m_hudConfig.setWidgetPosition(m_hudEditorSelected, nx, ny);
        }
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

    const Extent2D logExt = m_renderer.logicalExtent();
    input.screenWidth = static_cast<f32>(logExt.width);
    input.screenHeight = static_cast<f32>(logExt.height);

    // -------------------------------------------------------------------------
    // Main Loading Screen State
    // -------------------------------------------------------------------------
    if (m_screen == AppScreen::Loading) {
        stepLoadingStage(dt);

        CombatRenderState combat{};
        combat.screen = AppScreen::Loading;
        combat.loadProgress = m_loadVisualProgress;
        combat.loadStageText = m_loadStageText;
        combat.loadReady = m_loadReady;
        combat.selectedMapId = m_selectedMapId;
        combat.loadedMapId = m_loadedMapId;
        combat.primaryWeaponName = m_primaryWeaponName;
        combat.secondaryWeaponName = m_secondaryWeaponName;

        input.lookDeltaX = 0.0f;
        input.lookDeltaY = 0.0f;
        input.fireJustPressed = false;
        input.jumpPressed = false;
        input.reloadPressed = false;
        input.swapWeaponPressed = false;
        input.inspectPressed = false;
        input.selectWeaponSlot = -1;
        input.toggleTelemetryPressed = false;
        input.toggleSettingsPressed = false;
        input.toggleArmoryPressed = false;
        input.toggleHudEditorPressed = false;
        input.pingPressed = false;
        input.scorestreakPressed = false;
        input.uiTapJustPressed = false;
        input.uiPointerJustReleased = false;
        input.uiConfirmPressed = false;
        input.uiBackPressed = false;
        input.rangeCycleArmorPressed = false;
        input.rangeCycleMovePressed = false;
        input.rangeToggleDrillPressed = false;
        input.rangeResetPressed = false;

        m_renderer.renderFrame(m_fps, m_viewmodel, m_physics, m_bots, m_br, m_range, m_hud, input, combat,
                               m_totalTime, m_smoothedFps, m_smoothedFrameMs,
                               m_audio.statusText(), m_isAndroid);
        return;
    }

    if (input.cycleQualityPressed) {
        m_renderer.setQualityTier(GraphicsQualityProfile::nextTier(m_renderer.qualityTier()));
        m_unthrottledProfile = m_renderer.qualityProfile();
        m_thermalThrottleLevel = 0;
        input.cycleQualityPressed = false;
        m_qualityFlash = 1.0f;
    }
    if (input.toggleTelemetryPressed) {
        m_telemetryExpanded = !m_telemetryExpanded;
        input.toggleTelemetryPressed = false;
    }
    if (input.toggleHudEditorPressed) {
        if (m_hudEditorOpen) {
            m_hudConfig.clampAll();
            saveHudConfig();
            m_hudEditorOpen = false;
            m_hudEditorDragging = false;
            m_hudEditorDragSlider = -1;
            m_audio.play(SoundId::AdsClick, 0.42f, 0.92f);
        } else {
            openHudEditor();
        }
        input.toggleHudEditorPressed = false;
    }
    if (input.toggleArmoryPressed) {
        m_armoryOpen = !m_armoryOpen;
        if (m_armoryOpen) {
            m_settingsOpen = false;
            m_hudEditorOpen = false;
            m_armoryTargetSlot = m_viewmodel.activeLoadoutSlot();
        }
        input.toggleArmoryPressed = false;
        m_audio.play(SoundId::AdsClick, 0.45f, m_armoryOpen ? 1.10f : 0.90f);
    }
    if (input.toggleSettingsPressed) {
        m_settingsOpen = !m_settingsOpen;
        if (m_settingsOpen) {
            m_armoryOpen = false;
            m_hudEditorOpen = false;
        }
        input.toggleSettingsPressed = false;
        m_qualityFlash = 1.0f;
        m_audio.play(SoundId::AdsClick, 0.42f, m_settingsOpen ? 1.08f : 0.90f);
    }

    m_settingsFlashTimer = std::max(0.0f, m_settingsFlashTimer - dt);
    if (m_settingsFlashTimer <= 0.0f) {
        m_settingsFlashRow = -1;
    }
    m_armoryFlashTimer = std::max(0.0f, m_armoryFlashTimer - dt);
    if (m_armoryFlashTimer <= 0.0f) {
        m_armoryFlashWeapon = -1;
    }
    m_frontendFlashTimer = std::max(0.0f, m_frontendFlashTimer - dt);
    if (m_frontendFlashTimer <= 0.0f) {
        m_frontendFlashBtn = -1;
    }

    // Handle live drag/scale/opacity/preset interactions when HUD Customizer is open
    if (m_hudEditorOpen) {
        handleHudEditorInput(input);
    }

    // Handle live taps/clicks on the interactive 12-gun Warzone Mobile Armory modal
    if (m_armoryOpen && input.uiTapJustPressed) {
        handleArmoryTap(input.uiTapX, input.uiTapY, input.screenWidth, input.screenHeight);
    }

    // Handle live taps/clicks on the interactive Graphics & HUD Settings modal
    if (m_settingsOpen && input.uiTapJustPressed) {
        const HudLayout L = TelemetryHud::computeLayout(input.screenWidth, input.screenHeight, &m_hudConfig);
        const f32 tx = input.uiTapX;
        const f32 ty = input.uiTapY;

        if (L.settingsLobbyBtn.contains(tx, ty)) {
            m_settingsOpen = false;
            m_qualityFlash = 0.8f;
            if (m_screen == AppScreen::Playing) {
                m_screen = AppScreen::Lobby;
                m_playerRespawnTimer = 0.0f;
                m_victoryResetTimer = 0.0f;
                m_damageVignettePulse = 0.0f;
            }
            m_audio.play(SoundId::AdsClick, 0.45f, 0.94f);
        } else if (L.settingsCloseBtn.contains(tx, ty) || L.qualityBtn.contains(tx, ty) || !L.settingsModal.contains(tx, ty)) {
            m_settingsOpen = false;
            m_qualityFlash = 0.8f;
            m_audio.play(SoundId::AdsClick, 0.42f, 0.90f);
        } else {
            for (u32 row = 0; row < HudLayout::kSettingsRowCount; ++row) {
                if (L.settingsRows[row].contains(tx, ty)) {
                    GraphicsQualityProfile p = m_renderer.qualityProfile();
                    switch (row) {
                        case 0u:
                            p = GraphicsQualityProfile::fromTier(GraphicsQualityProfile::nextTier(p.tier));
                            break;
                        case 1u:
                            if (p.resolutionScale >= 0.95f) {
                                p.resolutionScale = 0.88f;
                            } else if (p.resolutionScale >= 0.83f) {
                                p.resolutionScale = 0.78f;
                            } else if (p.resolutionScale >= 0.73f) {
                                p.resolutionScale = 0.68f;
                            } else {
                                p.resolutionScale = 1.00f;
                            }
                            p.isCustom = true;
                            break;
                        case 2u:
                            if (p.shadowMapResolution >= 2048u) {
                                p.shadowMapResolution = 1024u;
                            } else if (p.shadowMapResolution >= 1024u) {
                                p.shadowMapResolution = 512u;
                            } else {
                                p.shadowMapResolution = 2048u;
                            }
                            p.isCustom = true;
                            break;
                        case 3u:
                            p.ssaoEnabled = !p.ssaoEnabled;
                            p.isCustom = true;
                            break;
                        case 4u:
                            p.bloomEnabled = !p.bloomEnabled;
                            p.isCustom = true;
                            break;
                        case 5u:
                            p.fxaaEnabled = !p.fxaaEnabled;
                            p.isCustom = true;
                            break;
                        case 6u:
                            p.colorGradeEnabled = !p.colorGradeEnabled;
                            p.isCustom = true;
                            break;
                        case 7u:
                            p.targetFrameRate = (p.targetFrameRate >= 90u) ? 60u : 120u;
                            p.isCustom = true;
                            break;
                        case 8u:
                            m_temperedPerkEnabled = !m_temperedPerkEnabled;
                            break;
                        case 9u:
                            m_damageIndicatorMode = nextDamageIndicatorMode(m_damageIndicatorMode);
                            break;
                        case 10u:
                            m_hudConfig.showTouchOnDesktop = !m_hudConfig.showTouchOnDesktop;
                            saveHudConfig();
                            break;
                        case 11u:
                            openHudEditor();
                            break;
                        default:
                            break;
                    }
                    if (row < 8u) {
                        m_unthrottledProfile = p;
                        m_thermalThrottleLevel = 0;
                        m_renderer.setGraphicsProfile(p);
                    }
                    if (row != 11u) {
                        m_settingsFlashRow = static_cast<i32>(row);
                        m_settingsFlashTimer = 0.28f;
                        m_audio.play(SoundId::AdsClick, 0.45f, 1.06f);
                    }
                    break;
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // Frontend Screens: Lobby & Select Map (live orbital 3D scene behind HUD)
    // -------------------------------------------------------------------------
    if (m_screen == AppScreen::Lobby || m_screen == AppScreen::MapSelect) {
        InputState uiInput{};
        uiInput.screenWidth = input.screenWidth;
        uiInput.screenHeight = input.screenHeight;

        if (!m_settingsOpen && !m_armoryOpen) {
            if (input.swapWeaponPressed || input.selectWeaponSlot >= 0) {
                uiInput.swapWeaponPressed = input.swapWeaponPressed;
                uiInput.selectWeaponSlot = input.selectWeaponSlot;
            }

            if (input.uiTapJustPressed) {
                const HudLayout L = TelemetryHud::computeLayout(input.screenWidth, input.screenHeight, &m_hudConfig);
                const f32 tx = input.uiTapX;
                const f32 ty = input.uiTapY;

                if (L.telemetryPill.contains(tx, ty)) {
                    m_telemetryExpanded = !m_telemetryExpanded;
                    m_audio.play(SoundId::AdsClick, 0.42f, 1.0f);
                } else if (L.qualityBtn.contains(tx, ty)) {
                    m_settingsOpen = true;
                    m_qualityFlash = 1.0f;
                    m_audio.play(SoundId::AdsClick, 0.42f, 1.08f);
                } else if (m_screen == AppScreen::Lobby) {
                    if (L.lobbyArmoryBtn.contains(tx, ty)) {
                        m_armoryOpen = true;
                        m_armoryTargetSlot = m_viewmodel.activeLoadoutSlot();
                        m_audio.play(SoundId::AdsClick, 0.48f, 1.10f);
                    } else if (L.lobbyWeaponBtn.contains(tx, ty)) {
                        uiInput.swapWeaponPressed = true;
                        m_frontendFlashBtn = 0;
                        m_frontendFlashTimer = 0.28f;
                    } else if (L.lobbySelectMapBtn.contains(tx, ty)) {
                        m_screen = AppScreen::MapSelect;
                        m_frontendFlashBtn = 1;
                        m_frontendFlashTimer = 0.28f;
                        m_audio.play(SoundId::AdsClick, 0.45f, 1.08f);
                    } else if (L.lobbyRangeBtn.contains(tx, ty)) {
                        m_frontendFlashBtn = 3;
                        m_frontendFlashTimer = 0.28f;
                        m_selectedMapId = GameMapId::DeltaFiringRange;
                        m_audio.play(SoundId::KillConfirm, 0.52f, 1.08f);
                        if (m_loadedMapId == GameMapId::DeltaFiringRange) {
                            resetMatchForCurrentMap();
                            m_screen = AppScreen::Playing;
                        } else {
                            beginAsyncLoad(GameMapId::DeltaFiringRange, AppScreen::Playing);
                        }
                    } else if (L.lobbyStartBtn.contains(tx, ty)) {
                        m_frontendFlashBtn = 2;
                        m_frontendFlashTimer = 0.28f;
                        m_audio.play(SoundId::KillConfirm, 0.52f, 1.04f);
                        if (m_selectedMapId == m_loadedMapId) {
                            resetMatchForCurrentMap();
                            m_screen = AppScreen::Playing;
                        } else {
                            beginAsyncLoad(m_selectedMapId, AppScreen::Playing);
                        }
                    }
                } else {
                    // MapSelect screen
                    bool cardTapped = false;
                    for (u32 i = 0; i < kGameMapCount; ++i) {
                        if (L.mapCards[i].contains(tx, ty)) {
                            m_selectedMapId = static_cast<GameMapId>(i);
                            m_audio.play(SoundId::AdsClick, 0.45f, 1.06f);
                            cardTapped = true;
                            break;
                        }
                    }
                    if (!cardTapped) {
                        if (L.mapBackBtn.contains(tx, ty)) {
                            m_screen = AppScreen::Lobby;
                            m_audio.play(SoundId::AdsClick, 0.42f, 0.92f);
                        } else if (L.mapStartBtn.contains(tx, ty)) {
                            m_audio.play(SoundId::KillConfirm, 0.52f, 1.04f);
                            if (m_selectedMapId == m_loadedMapId) {
                                resetMatchForCurrentMap();
                                m_screen = AppScreen::Playing;
                            } else {
                                beginAsyncLoad(m_selectedMapId, AppScreen::Playing);
                            }
                        }
                    }
                }
            }

            if (input.uiBackPressed && m_screen == AppScreen::MapSelect) {
                m_screen = AppScreen::Lobby;
                m_audio.play(SoundId::AdsClick, 0.42f, 0.92f);
            } else if (input.uiConfirmPressed) {
                m_audio.play(SoundId::KillConfirm, 0.52f, 1.04f);
                if (m_selectedMapId == m_loadedMapId) {
                    resetMatchForCurrentMap();
                    m_screen = AppScreen::Playing;
                } else {
                    beginAsyncLoad(m_selectedMapId, AppScreen::Playing);
                }
            }
        }

        // Advance weapon slot swap state cleanly while in Lobby/MapSelect
        m_viewmodel.update(dt, uiInput, m_fps);
        if (m_viewmodel.weaponSwapJustTriggered()) {
            m_swapFlash = 1.0f;
            m_audio.play(SoundId::WeaponSwap, 0.72f, 1.0f);
        }

        m_qualityFlash = std::max(0.0f, m_qualityFlash - dt * 6.0f);
        m_swapFlash = std::max(0.0f, m_swapFlash - dt * 5.0f);

        CombatRenderState combat{};
        combat.screen = m_screen;
        combat.loadProgress = 1.0f;
        combat.loadStageText = "READY";
        combat.loadReady = true;
        combat.selectedMapId = m_selectedMapId;
        combat.loadedMapId = m_loadedMapId;
        combat.primaryWeaponName = m_primaryWeaponName;
        combat.secondaryWeaponName = m_secondaryWeaponName;
        combat.primaryWeaponId = m_viewmodel.loadoutWeaponId(0u);
        combat.secondaryWeaponId = m_viewmodel.loadoutWeaponId(1u);
        combat.frontendFlashBtn = m_frontendFlashBtn;
        combat.frontendFlashTimer = m_frontendFlashTimer;
        combat.useCameraOverride = true;
        computeLobbyCamera(combat.overrideCamPos, combat.overrideCamTarget);
        combat.overrideFovDeg = 64.0f;
        combat.qualityFlash = m_qualityFlash;
        combat.temperedPerkEnabled = m_temperedPerkEnabled;
        combat.damageIndicatorMode = m_damageIndicatorMode;
        combat.telemetryExpanded = m_telemetryExpanded;
        combat.settingsOpen = m_settingsOpen;
        combat.settingsFlashRow = m_settingsFlashRow;
        combat.settingsFlashTimer = m_settingsFlashTimer;
        combat.armoryOpen = m_armoryOpen;
        combat.armoryTargetSlot = m_armoryTargetSlot;
        combat.armoryClassFilter = m_armoryClassFilter;
        combat.armoryFlashWeapon = m_armoryFlashWeapon;
        combat.armoryFlashTimer = m_armoryFlashTimer;
        combat.playerCash = m_playerCash;
        combat.hudConfig = &m_hudConfig;
        combat.hudEditorOpen = m_hudEditorOpen;
        combat.hudEditorSelected = m_hudEditorSelected;
        combat.hudEditorDragging = m_hudEditorDragging;

        input.lookDeltaX = 0.0f;
        input.lookDeltaY = 0.0f;
        input.fireJustPressed = false;
        input.jumpPressed = false;
        input.reloadPressed = false;
        input.swapWeaponPressed = false;
        input.inspectPressed = false;
        input.selectWeaponSlot = -1;
        input.toggleTelemetryPressed = false;
        input.toggleSettingsPressed = false;
        input.toggleArmoryPressed = false;
        input.toggleHudEditorPressed = false;
        input.pingPressed = false;
        input.scorestreakPressed = false;
        input.uiTapJustPressed = false;
        input.uiPointerJustReleased = false;
        input.uiConfirmPressed = false;
        input.uiBackPressed = false;
        input.rangeCycleArmorPressed = false;
        input.rangeCycleMovePressed = false;
        input.rangeToggleDrillPressed = false;
        input.rangeResetPressed = false;

        m_renderer.renderFrame(m_fps, m_viewmodel, m_physics, m_bots, m_br, m_range, m_hud, input, combat,
                               m_totalTime, m_smoothedFps, m_smoothedFrameMs,
                               m_audio.statusText(), m_isAndroid);
        return;
    }

    // -------------------------------------------------------------------------
    // Playing State (Active FPS & Battle Royale Simulation)
    // -------------------------------------------------------------------------
    const bool playerAlive = (m_playerHealth > 0.0f);
    if (!playerAlive) {
        m_playerRespawnTimer -= dt;
        if (m_playerRespawnTimer <= 0.0f) {
            if (m_manifest.useAntiSpawnTrap && m_manifest.drydockData && !m_manifest.drydockData->spawns.empty()) {
                glm::vec3 aliveBots[BotSystem::kMaxBots]{};
                const size_t botCnt = m_bots.copyAlivePositions(aliveBots, BotSystem::kMaxBots);
                std::array<drydock7::Vec3, BotSystem::kMaxBots> enemyPos{};
                for (size_t i = 0; i < botCnt; ++i) {
                    enemyPos[i] = {aliveBots[i].x, aliveBots[i].y, aliveBots[i].z};
                }
                drydock7::SpawnScore scores[8]{};
                const size_t n = drydock7::SpawnScorer::scoreTeamSpawns(
                    *m_manifest.drydockData, 1, enemyPos.data(), botCnt, nullptr, 0, scores, 8);
                if (n > 0 && scores[0].spawnIndex >= 0) {
                    const auto& sp = m_manifest.drydockData->spawns[static_cast<size_t>(scores[0].spawnIndex)];
                    m_manifest.playerSpawn = {sp.position.x, sp.position.y + 0.10f, sp.position.z};
                    m_manifest.playerSpawnYaw = std::atan2(m_manifest.playerSpawn.x, m_manifest.playerSpawn.z);
                }
            }
            if (m_manifest.isTeamSkirmish) {
                m_playerHealth = kPlayerMaxHp;
                m_playerArmor = 100.0f;
                m_armorPlatesReserve = 2u;
                m_timeSinceLastHit = 10.0f;
                m_damageVignettePulse = 0.0f;
                m_armorBrokenBannerTimer = 0.0f;
                m_damageIndicators.clear();
                m_physics.teleportCharacter(m_manifest.playerSpawn);
                m_fps.reset(m_manifest.playerSpawn, m_manifest.playerSpawnYaw);
                m_viewmodel.refillAllAmmo();
            } else {
                resetMatchForCurrentMap();
            }
        }
    } else {
        if (m_br.isVictory()) {
            m_victoryResetTimer += dt;
            if (m_victoryResetTimer >= 5.5f) {
                resetMatchForCurrentMap();
            }
        }
        m_timeSinceLastHit += dt;
        if (m_timeSinceLastHit >= kRegenDelaySec && !m_br.isPlayerInStorm() && m_playerHealth < kPlayerMaxHp) {
            m_playerHealth = std::min(kPlayerMaxHp, m_playerHealth + 18.0f * dt);
        }
    }

    // Freeze combat inputs during respawn transition or while Settings / Armory / HUD Customizer is open
    InputState effectiveInput = input;
    if (!playerAlive || m_settingsOpen || m_armoryOpen || m_hudEditorOpen) {
        effectiveInput.moveX = 0.0f;
        effectiveInput.moveY = 0.0f;
        effectiveInput.lookDeltaX = 0.0f;
        effectiveInput.lookDeltaY = 0.0f;
        effectiveInput.sprint = false;
        effectiveInput.tacSprint = false;
        effectiveInput.crouchOrSlide = false;
        effectiveInput.pronePressed = false;
        effectiveInput.divePressed = false;
        effectiveInput.jumpPressed = false;
        effectiveInput.jumpHeld = false;
        effectiveInput.fireHeld = false;
        effectiveInput.leftFireHeld = false;
        effectiveInput.rightFireHeld = false;
        effectiveInput.fireJustPressed = false;
        effectiveInput.adsHeld = false;
        effectiveInput.reloadPressed = false;
        effectiveInput.swapWeaponPressed = false;
        effectiveInput.inspectPressed = false;
        effectiveInput.inspectHeld = false;
        effectiveInput.plateArmorPressed = false;
        effectiveInput.plateArmorHeld = false;
        effectiveInput.throwFragPressed = false;
        effectiveInput.throwSmokePressed = false;
        effectiveInput.throwFlashPressed = false;
        effectiveInput.pingPressed = false;
        effectiveInput.scorestreakPressed = false;
        effectiveInput.selectWeaponSlot = -1;
        effectiveInput.rangeCycleArmorPressed = false;
        effectiveInput.rangeCycleMovePressed = false;
        effectiveInput.rangeToggleDrillPressed = false;
        effectiveInput.rangeResetPressed = false;
    }

    m_damageIndicators.update(dt);
    m_armorBrokenBannerTimer = std::max(0.0f, m_armorBrokenBannerTimer - dt);
    m_hitMarkerArmorBreakTimer = std::max(0.0f, m_hitMarkerArmorBreakTimer - dt);
    for (u32 xi = 0u; xi < kMaxXpPopups; ++xi) {
        if (m_xpPopups[xi].active) {
            m_xpPopups[xi].timer -= dt;
            if (m_xpPopups[xi].timer <= 0.0f) {
                m_xpPopups[xi].active = false;
                m_xpPopups[xi].timer = 0.0f;
            }
        }
    }
    m_hudToastTimer = std::max(0.0f, m_hudToastTimer - dt);
    m_flashbangBlind = std::max(0.0f, m_flashbangBlind - dt * 0.42f);
    m_fragFlash = std::max(0.0f, m_fragFlash - dt * 5.0f);
    m_plateFlash = std::max(0.0f, m_plateFlash - dt * 5.0f);
    m_pingFlash = std::max(0.0f, m_pingFlash - dt * 4.0f);
    m_uavFlash = std::max(0.0f, m_uavFlash - dt * 4.0f);
    m_uavSweepTimer = std::max(0.0f, m_uavSweepTimer - dt);

    if (effectiveInput.pingPressed) {
        m_pingFlash = 1.0f;
        m_audio.play(SoundId::AdsClick, 0.56f, 1.24f);
        std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "TACTICAL PING MARKED");
        m_hudToastTimer = 1.3f;
    }
    if (effectiveInput.scorestreakPressed) {
        m_uavFlash = 1.0f;
        m_uavSweepTimer = 12.0f;
        m_audio.play(SoundId::KillConfirm, 0.65f, 1.14f);
        std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "UAV ONLINE // RADAR SWEEP ACTIVE");
        m_hudToastTimer = 1.8f;
    }

    if (m_range.isEnabled()) {
        if (effectiveInput.rangeCycleArmorPressed) {
            m_range.cycleArmorTier();
            m_audio.play(SoundId::AdsClick, 0.50f, 1.06f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "TARGET ARMOR: %s",
                          FiringRangeSystem::armorTierLabel(m_range.telemetry().armorTier));
            m_hudToastTimer = 1.6f;
        }
        if (effectiveInput.rangeCycleMovePressed) {
            m_range.cycleMoveMode();
            m_audio.play(SoundId::AdsClick, 0.50f, 1.02f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "RAIL TARGETS: %s",
                          FiringRangeSystem::moveModeLabel(m_range.telemetry().moveMode));
            m_hudToastTimer = 1.6f;
        }
        if (effectiveInput.rangeToggleDrillPressed) {
            m_range.toggleTimedDrill();
            const bool active = m_range.telemetry().drillActive;
            m_audio.play(SoundId::KillConfirm, 0.60f, active ? 1.12f : 0.88f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s",
                          active ? "30S TARGET DRILL STARTED" : "DRILL STOPPED");
            m_hudToastTimer = 1.8f;
        }
        if (effectiveInput.rangeResetPressed) {
            m_range.resetAll();
            m_viewmodel.refillAllAmmo();
            m_audio.play(SoundId::ReloadBolt, 0.55f, 1.08f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s", "RANGE TARGETS & STATS RESET");
            m_hudToastTimer = 1.5f;
        }
        m_range.update(dt);
    }

    m_fps.setAdsFovTarget(m_viewmodel.adsFovDegrees());
    m_fps.update(dt, effectiveInput, m_physics);

    // Manual 3-plate Warzone Armor Plating trigger & hold-to-chain
    if ((effectiveInput.plateArmorPressed || (effectiveInput.plateArmorHeld && !m_viewmodel.isPlating())) &&
        playerAlive && !m_viewmodel.isPlating() && !m_viewmodel.isSwapping()) {
        if (m_playerArmor < kPlayerMaxArmor - 0.5f && m_armorPlatesReserve > 0u) {
            if (m_viewmodel.beginPlateUp()) {
                m_plateFlash = 1.0f;
                m_audio.play(SoundId::InspectLift, 0.55f, 1.08f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "APPLYING ARMOR PLATE (%u LEFT)", m_armorPlatesReserve);
                m_hudToastTimer = 1.35f;
            }
        } else if (effectiveInput.plateArmorPressed) {
            m_audio.play(SoundId::EmptyClick, 0.60f, 1.0f);
            std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "%s",
                          m_armorPlatesReserve == 0u ? "NO ARMOR PLATES IN RESERVE" : "ARMOR PLATES FULL (150)");
            m_hudToastTimer = 1.3f;
        }
    }

    m_viewmodel.update(dt, effectiveInput, m_fps);

    if (m_viewmodel.plateInsertJustTriggered()) {
        if (m_armorPlatesReserve > 0u && m_playerArmor < kPlayerMaxArmor - 0.5f) {
            --m_armorPlatesReserve;
            m_playerArmor = std::min(kPlayerMaxArmor, m_playerArmor + 50.0f);
            m_plateFlash = 1.0f;
            m_audio.play(SoundId::ReloadMagIn, 0.92f, 1.18f);
        }
    }

    m_fireFlash = std::max(0.0f, m_fireFlash - dt * 7.0f);
    m_reloadFlash = std::max(0.0f, m_reloadFlash - dt * 6.0f);
    m_swapFlash = std::max(0.0f, m_swapFlash - dt * 5.0f);
    m_inspectFlash = std::max(0.0f, m_inspectFlash - dt * 5.0f);
    m_qualityFlash = std::max(0.0f, m_qualityFlash - dt * 6.0f);
    m_damageVignettePulse = std::max(0.0f, m_damageVignettePulse - dt * 2.2f);

    if (effectiveInput.reloadPressed) {
        m_reloadFlash = 1.0f;
    }
    if (m_viewmodel.weaponSwapJustTriggered()) {
        m_swapFlash = 1.0f;
        m_audio.play(SoundId::WeaponSwap, 0.78f, 1.0f);
    }

    // Frame-exact SkeletalAnimator JSON foley notetracks (inspect lift, mag check, press-check, HK slap, settle)
    const u32 foleyCount = m_viewmodel.triggeredFoleyCount();
    for (u32 fIdx = 0; fIdx < foleyCount; ++fIdx) {
        const FoleyTrigger& ft = m_viewmodel.triggeredFoley(fIdx);
        m_audio.play(ft.sound, ft.gain, ft.pitch);
        if (ft.sound == SoundId::InspectLift) {
            m_inspectFlash = 1.0f;
        }
    }

    if (m_viewmodel.firedThisFrame()) {
        m_fireFlash = 1.0f;
    }

    if (m_fps.adsJustToggled()) {
        m_audio.play(SoundId::AdsClick, 0.45f, effectiveInput.adsHeld ? 1.05f : 0.92f);
    }
    if (m_fps.slideJustStarted()) {
        m_audio.play(SoundId::SlideWhoosh, 0.65f, 1.0f);
    }
    if (m_fps.diveJustStarted()) {
        m_audio.play(SoundId::SlideWhoosh, 0.78f, 0.84f);
    }
    if (m_fps.mantleJustStarted()) {
        m_audio.play(SoundId::SlideWhoosh, 0.55f, 1.24f);
    }
    if (m_fps.footstepJustTriggered()) {
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 p = 0.92f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.16f;
        m_audio.play(SoundId::Footstep, effectiveInput.sprint ? 0.50f : 0.34f, p);
    }
    if (m_viewmodel.dryFireJustTriggered()) {
        m_audio.play(SoundId::EmptyClick, 0.72f, 1.0f);
    }
    // Reload foley triggers (skip during inspect so SkeletalAnimator notetracks never double-fire)
    if (!m_viewmodel.isInspecting()) {
        if (m_viewmodel.reloadMagOutJustTriggered()) {
            m_audio.play(SoundId::ReloadMagOut, 0.85f, 1.0f);
        }
        if (m_viewmodel.reloadMagInJustTriggered()) {
            m_audio.play(SoundId::ReloadMagIn, 0.92f, 1.0f);
        }
        if (m_viewmodel.reloadBoltJustTriggered()) {
            m_audio.play(SoundId::ReloadBolt, 0.90f, 1.0f);
        }
    }
    if (m_physics.consumeShellClinkEvent()) {
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 cp = 0.92f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.18f;
        m_audio.play(SoundId::ShellClink, 0.42f, cp);
    }

    // Viewmodel -> World alignment projection helper (shared by shot VFX + lingering barrel/pipe smoke)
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

        // Throw Frag / Smoke / Flashbang tactical & lethal ordnance
        const glm::vec3 grenStart = camOrigin + camDir * 0.45f + rightDir * 0.14f - upDir * 0.10f;
        const glm::vec3 grenVel = camDir * 21.5f + upDir * 4.2f;
        if (effectiveInput.throwFragPressed) {
            if (m_fragCount > 0u) {
                --m_fragCount;
                m_fragFlash = 1.0f;
                m_physics.spawnGrenade(GrenadeType::Frag, grenStart, grenVel, 2.4f);
                m_audio.play(SoundId::SlideWhoosh, 0.72f, 1.26f);
                m_fps.addCameraKick(-0.04f, 0.01f, -0.04f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "FRAG OUT! (%u LEFT)", m_fragCount);
                m_hudToastTimer = 1.2f;
            } else {
                m_audio.play(SoundId::EmptyClick, 0.55f, 1.0f);
            }
        }
        if (effectiveInput.throwSmokePressed) {
            if (m_smokeCount > 0u) {
                --m_smokeCount;
                m_physics.spawnGrenade(GrenadeType::Smoke, grenStart, grenVel * 0.92f, 1.5f);
                m_audio.play(SoundId::SlideWhoosh, 0.68f, 1.18f);
                m_fps.addCameraKick(-0.03f, 0.01f, -0.03f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "SMOKE DEPLOYED! (%u LEFT)", m_smokeCount);
                m_hudToastTimer = 1.2f;
            } else {
                m_audio.play(SoundId::EmptyClick, 0.55f, 1.0f);
            }
        }
        if (effectiveInput.throwFlashPressed) {
            if (m_flashCount > 0u) {
                --m_flashCount;
                m_physics.spawnGrenade(GrenadeType::Flashbang, grenStart, grenVel, 1.35f);
                m_audio.play(SoundId::SlideWhoosh, 0.70f, 1.30f);
                m_fps.addCameraKick(-0.03f, 0.01f, -0.03f);
                std::snprintf(m_hudToastBuf, sizeof(m_hudToastBuf), "FLASH OUT! (%u LEFT)", m_flashCount);
                m_hudToastTimer = 1.2f;
            } else {
                m_audio.play(SoundId::EmptyClick, 0.55f, 1.0f);
            }
        }

        if (m_viewmodel.firedThisFrame()) {
        const WarzoneWeaponDef& wdef = m_viewmodel.activeWeaponDef();
        const WeaponSpec& spec = m_viewmodel.activeSpec();

        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 pitchJitter = 0.95f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.10f;
        const f32 volJitter = 0.90f + static_cast<f32>((m_audioRng >> 16) & 0xFFu) / 255.0f * 0.12f;
        // Dedicated realistic per-gun recorded audio sample for every Warzone Mobile weapon
        m_audio.play(wdef.shotSound, volJitter, pitchJitter);

        const glm::vec3 muzzlePos = alignVmWorld(m_viewmodel.muzzleWorldPos(m_fps));
        const glm::vec3 portPos = alignVmWorld(m_viewmodel.ejectionPortWorldPos(m_fps));

        m_physics.spawnMuzzleFlash(muzzlePos, camDir, rightDir, upDir);

        if (m_viewmodel.shouldSpawnShotSmoke()) {
            const f32 adsBlend = m_viewmodel.adsBlend();
            const f32 sideSign = ((m_viewmodel.shotsFiredInBurst() & 1u) != 0u) ? 1.0f : -1.0f;
            const f32 adsOpacityScale = 1.0f - adsBlend * 0.58f;
            const f32 lateralPush = (adsBlend > 0.35f) ? 0.072f : 0.032f;
            const f32 sideSpeed = 2.05f + (pitchJitter - 0.95f) * 3.1f;
            const f32 smokeHeat = std::clamp(
                (0.38f + m_viewmodel.barrelHeat() * 0.44f) * wdef.smokeIntensity * 2.8f * adsOpacityScale,
                0.18f, 0.95f);

            // Primary asymmetric compensator / muzzle baffle gas jet
            m_physics.spawnGunSmoke(muzzlePos + rightDir * (sideSign * lateralPush),
                                    rightDir * (sideSign * sideSpeed) + camDir * 0.56f + upDir * 0.04f,
                                    0.036f + wdef.smokeIntensity * 0.030f, smokeHeat);

            // Secondary opposing port jet + forward barrel propellant bloom (warmer core on first expansion)
            m_physics.spawnGunSmoke(muzzlePos - rightDir * (sideSign * lateralPush * 0.75f) + upDir * 0.008f,
                                    -rightDir * (sideSign * sideSpeed * 0.72f) + camDir * 0.72f + upDir * 0.07f,
                                    0.028f + wdef.smokeIntensity * 0.024f, smokeHeat * 0.84f);

            if (adsBlend < 0.55f) {
                m_physics.spawnGunSmoke(muzzlePos + camDir * 0.045f,
                                        camDir * (1.35f - adsBlend * 0.55f) + upDir * 0.12f + rightDir * (sideSign * 0.25f),
                                        0.042f + wdef.smokeIntensity * 0.034f, smokeHeat * 1.05f);
            }

            // Chamber / ejection-port gas wisp on hipfire & semi-auto shots
            if (adsBlend < 0.45f) {
                m_physics.spawnGunSmoke(portPos + rightDir * 0.028f + upDir * 0.006f,
                                        rightDir * 1.15f - camDir * 0.08f + upDir * 0.14f,
                                        0.026f + wdef.smokeIntensity * 0.014f, smokeHeat * 0.72f);
            }
        }
        m_physics.spawnEjectedShell(portPos, camDir, rightDir, upDir);

        // Multi-pellet ballistic simulation (1 round for rifles/SMGs/snipers/LMG/pistol; 8 pellets for Lockwood 680)
        const u32 pelletCount = std::max(1u, wdef.pelletsPerShot);
        const f32 spreadRad = glm::radians(wdef.pelletSpreadDeg * (1.0f - m_viewmodel.adsBlend() * 0.32f));
        bool playedHeadSfx = false;
        bool playedArmorBreakSfx = false;
        bool playedBodySfx = false;
        bool playedKillSfx = false;
        bool playedSurfaceSfx = false;

        for (u32 p = 0; p < pelletCount; ++p) {
            glm::vec3 rayDir = camDir;
            if (pelletCount > 1u && spreadRad > 1e-5f && p > 0u) {
                m_audioRng = m_audioRng * 1664525u + 1013904223u;
                const f32 ang = (static_cast<f32>(p - 1u) / static_cast<f32>(pelletCount - 1u)) * 6.2831853f
                              + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.35f;
                const f32 rad = spreadRad * (0.45f + 0.55f * (static_cast<f32>((m_audioRng >> 16) & 0xFFu) / 255.0f));
                rayDir = glm::normalize(camDir + rightDir * (std::cos(ang) * rad) + upDir * (std::sin(ang) * rad));
            }

            bool handledByRange = false;
            if (m_range.isEnabled()) {
                const RangeShotOutcome rr = m_range.processShot(
                    camOrigin, rayDir, 280.0f,
                    spec.bodyDamage, spec.headDamage, spec.limbDamage,
                    spec.falloffStartDist, spec.falloffEndDist,
                    wdef.ammoPenTier);
                if (rr.hit) {
                    handledByRange = true;
                    if (p < 3u) {
                        m_physics.spawnTracer(muzzlePos, rr.hitPos);
                    }
                    if (rr.hitSprayBoard) {
                        m_physics.spawnImpactSparks(rr.hitPos, rr.hitNormal, SurfaceMaterial::Wood);
                        if (!playedSurfaceSfx) {
                            m_audio.play(SoundId::ImpactWood, 0.50f, pitchJitter);
                            playedSurfaceSfx = true;
                        }
                    } else {
                        const bool isHead = (rr.zone == RangeHitZone::Head);
                        m_physics.spawnBotHitSparks(rr.hitPos, rr.hitNormal, isHead);
                        if (rr.armorBroken && !playedArmorBreakSfx) {
                            m_audio.play(SoundId::ArmorCrack, 0.94f, 1.0f);
                            m_hitMarkerArmorBreakTimer = 0.28f;
                            pushXpPopup("+50 ARMOR BREAK");
                            playedArmorBreakSfx = true;
                        }
                        if (isHead && !playedHeadSfx) {
                            m_audio.play(SoundId::HitHeadshot, 0.92f, 1.0f);
                            pushXpPopup("+25 HEADSHOT");
                            playedHeadSfx = true;
                        } else if (!playedBodySfx) {
                            if (rr.armorDamage > 0.5f) {
                                m_audio.play(SoundId::ImpactMetal, 0.58f, rr.armorBroken ? 1.18f : pitchJitter);
                            }
                            m_audio.play(SoundId::HitBody, 0.78f, pitchJitter);
                            playedBodySfx = true;
                        }
                        if (rr.targetDowned && !playedKillSfx) {
                            m_audio.play(SoundId::KillConfirm, 0.86f, 1.0f);
                            pushXpPopup("+250 XP ELIMINATION");
                            playedKillSfx = true;
                        }
                    }
                }
            }

            if (!handledByRange) {
                // Spawn real ballistic stepped projectile with muzzle velocity, gravity drop & material penetration!
                m_physics.spawnProjectile(
                    true,
                    camOrigin + rayDir * 0.28f,
                    rayDir * wdef.muzzleVelocityMps,
                    spec.bodyDamage, spec.headDamage, spec.limbDamage,
                    spec.falloffStartDist, spec.falloffEndDist,
                    wdef.ammoPenTier,
                    m_viewmodel.activeWeaponName());
                if (p < 2u) {
                    m_physics.spawnTracer(muzzlePos, camOrigin + rayDir * 12.0f);
                }
            }
        }
    }

    // Step active ballistic projectiles (bullet drop, wall penetration, bot impacts, supersonic whizby)
    {
        bool whizby = false;
        m_physics.stepProjectiles(dt, camOrigin, m_projHits, whizby);
        if (whizby) {
            m_audio.play(SoundId::RifleShot, 0.22f, 1.72f);
        }
        bool playedHead = false, playedBody = false, playedKill = false, playedSurf = false;
        for (size_t i = 0; i < m_projHits.size(); ++i) {
            const ProjectileHitEvent& ev = m_projHits[i];
            if (ev.hitBot && ev.botId >= 0) {
                WeaponSpec tmpSpec = m_viewmodel.activeSpec();
                tmpSpec.bodyDamage = ev.bodyDmg;
                tmpSpec.headDamage = ev.headDmg;
                tmpSpec.limbDamage = ev.limbDmg;
                tmpSpec.falloffStartDist = ev.falloffStart;
                tmpSpec.falloffEndDist = ev.falloffEnd;
                const ShotImpactOutcome res = m_bots.applyPlayerShotHit(
                    ev.botId, ev.zone, ev.distanceTraveled,
                    tmpSpec, ev.weaponName, m_physics.characterPosition(), ev.shotDir);
                if (res.hitBot) {
                    m_physics.spawnBotHitSparks(ev.hitPos, ev.hitNormal, res.headshot);
                    if (res.armorBroken) {
                        m_audio.play(SoundId::ArmorCrack, 0.94f, 1.0f);
                        m_hitMarkerArmorBreakTimer = 0.30f;
                        pushXpPopup("+50 XP ARMOR BREAK");
                    }
                    if (res.headshot && !playedHead) {
                        m_audio.play(SoundId::HitHeadshot, 0.92f, 1.0f);
                        pushXpPopup("+25 XP HEADSHOT");
                        playedHead = true;
                    } else if (!playedBody && !res.armorBroken) {
                        m_audio.play(SoundId::HitBody, 0.78f, 1.0f);
                        playedBody = true;
                    }
                    if (res.lethal && !playedKill) {
                        m_audio.play(SoundId::KillConfirm, 0.85f, 1.0f);
                        pushXpPopup("+250 XP ELIMINATION");
                        playedKill = true;
                    }
                }
            } else {
                m_physics.spawnImpactSparks(ev.hitPos, ev.hitNormal, ev.surface);
                m_physics.spawnImpactDecal(ev.hitPos, ev.hitNormal, ev.surface);
                if (!playedSurf) {
                    SoundId impSfx = SoundId::ImpactConcrete;
                    switch (ev.surface) {
                        case SurfaceMaterial::Metal:    impSfx = SoundId::ImpactMetal; break;
                        case SurfaceMaterial::Wood:     impSfx = SoundId::ImpactWood; break;
                        case SurfaceMaterial::Dirt:     impSfx = SoundId::ImpactDirt; break;
                        case SurfaceMaterial::Concrete:
                        default:                        impSfx = SoundId::ImpactConcrete; break;
                    }
                    m_audio.play(impSfx, 0.44f, 1.0f);
                    playedSurf = true;
                }
            }
        }
    }

    // Lingering barrel heat wisps after firing or when barrel is warm (suppressed cleanly during ADS)
    {
        u32 lingerCount = 0;
        f32 lingerHeat = 0.0f;
        if (m_viewmodel.sampleLingeringSmoke(dt, lingerCount, lingerHeat)) {
            const glm::vec3 muzzlePos = alignVmWorld(m_viewmodel.muzzleWorldPos(m_fps));
            for (u32 w = 0; w < lingerCount; ++w) {
                m_audioRng = m_audioRng * 1664525u + 1013904223u;
                const f32 sideSign = ((m_audioRng & 1u) != 0u) ? 1.0f : -1.0f;
                const f32 latSpeed = 0.24f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.22f;
                const glm::vec3 driftVel = rightDir * (sideSign * latSpeed) + camDir * 0.10f + upDir * 0.18f;
                m_physics.spawnGunSmoke(muzzlePos + rightDir * (sideSign * 0.014f), driftVel, 0.024f, std::max(0.32f, lingerHeat * 0.85f));
            }
        }
    }

    // Keep player safely inside island terrain bounds on coastal/island maps
    glm::vec3 playerPos = m_physics.characterPosition();
    if (playerPos.y < -1.85f) {
        const f32 clampedX = std::clamp(playerPos.x, -m_manifest.worldHalfExtent + 22.0f, m_manifest.worldHalfExtent - 22.0f);
        const f32 clampedZ = std::clamp(playerPos.z, -m_manifest.worldHalfExtent + 22.0f, m_manifest.worldHalfExtent - 22.0f);
        const f32 landY = m_manifest.hasStormZone
            ? (std::max(0.4f, MapLoader::sampleArborValeHeight(clampedX, clampedZ)) + 1.2f)
            : 1.5f;
        m_physics.teleportCharacter(glm::vec3(clampedX, landY, clampedZ));
        playerPos = m_physics.characterPosition();
    }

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
        if (ev.hitPlayer) {
            m_physics.spawnTracer(ev.muzzlePos, ev.targetPos, {1.0f, 0.36f, 0.14f, 0.92f});
        } else {
            m_physics.spawnProjectile(false, ev.muzzlePos, shotDir * 620.0f, 0.0f, 0.0f, 0.0f, 30.0f, 80.0f, 3u, "KASTOV");
        }

        const f32 dist = glm::length(ev.attackerPos - playerEye);
        const f32 atten = std::clamp(1.0f - dist / 95.0f, 0.16f, 0.85f);
        m_audioRng = m_audioRng * 1664525u + 1013904223u;
        const f32 bp = 0.90f + static_cast<f32>((m_audioRng >> 8) & 0xFFu) / 255.0f * 0.20f;
        m_audio.play(SoundId::BotShot, atten * 0.68f, bp);

        if (ev.hitPlayer && m_playerHealth > 0.0f) {
            const f32 armorBefore = m_playerArmor;
            const f32 armorAbsorb = std::min(m_playerArmor, ev.damage);
            m_playerArmor -= armorAbsorb;
            const f32 hpDamage = ev.damage - armorAbsorb;
            m_playerHealth = std::max(0.0f, m_playerHealth - hpDamage);
            m_timeSinceLastHit = 0.0f;
            m_damageVignettePulse = std::min(1.0f, m_damageVignettePulse + (hpDamage > 0.0f ? 0.72f : 0.42f));

            const DamageHitClassification hitCls = classifyDamageHit(
                armorBefore, armorAbsorb, hpDamage, m_temperedPerkEnabled);
            const glm::vec3 toAtt = ev.attackerPos - playerEye;
            m_damageIndicators.addHit(toAtt.x, toAtt.z, hitCls.hitType, ev.damage, hitCls.armorBroken);
            if (hitCls.armorBroken) {
                m_armorBrokenBannerTimer = 1.6f;
            }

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

    // Step active Jolt rigid-body grenades (Frag / Smoke / Flashbang)
    {
        bool bounceSfx = false;
        m_physics.stepGrenades(dt, m_grenEvents, bounceSfx);
        if (bounceSfx) {
            m_audio.play(SoundId::ShellClink, 0.65f, 0.72f);
        }
        for (size_t g = 0; g < m_grenEvents.size(); ++g) {
            const GrenadeExplosionEvent& ge = m_grenEvents[g];
            if (ge.type == GrenadeType::Smoke) {
                m_audio.play(SoundId::SlideWhoosh, 0.70f, 0.65f);
            } else if (ge.type == GrenadeType::Frag) {
                m_audio.play(SoundId::ShotKattAmr, 1.00f, 0.56f);
                const u32 fragKills = m_bots.applyExplosionDamage(ge.pos, ge.radius, 170.0f, "FRAG", m_physics);
                if (fragKills > 0u) {
                    m_audio.play(SoundId::KillConfirm, 0.90f, 1.0f);
                }
                const f32 pDist = glm::length(playerEye - ge.pos);
                if (pDist < ge.radius) {
                    const f32 falloff = std::clamp(1.0f - (pDist / ge.radius), 0.0f, 1.0f);
                    m_fps.addCameraKick(-0.08f * falloff, 0.04f * falloff, 0.09f * falloff);
                    if (m_physics.castLineOfSight(ge.pos + glm::vec3(0.0f, 0.35f, 0.0f), playerEye) && m_playerHealth > 0.0f) {
                        const f32 selfDmg = 95.0f * falloff;
                        const f32 armAbsorb = std::min(m_playerArmor, selfDmg);
                        m_playerArmor -= armAbsorb;
                        m_playerHealth = std::max(0.0f, m_playerHealth - (selfDmg - armAbsorb));
                        m_timeSinceLastHit = 0.0f;
                        m_damageVignettePulse = std::min(1.0f, m_damageVignettePulse + 0.75f * falloff);
                        if (m_playerHealth <= 0.0f) {
                            m_bots.notifyPlayerEliminated("FRAG");
                            m_playerRespawnTimer = 2.0f;
                        }
                    }
                }
            } else if (ge.type == GrenadeType::Flashbang) {
                m_audio.play(SoundId::ArmorCrack, 0.95f, 1.25f);
                m_bots.stunBotsInRadius(ge.pos, 15.0f, 3.8f, m_physics);
                const f32 pDist = glm::length(playerEye - ge.pos);
                if (pDist < ge.radius && m_physics.castLineOfSight(ge.pos + glm::vec3(0.0f, 0.35f, 0.0f), playerEye)) {
                    const glm::vec3 toFlash = glm::normalize(ge.pos - playerEye);
                    const f32 facing = std::clamp(glm::dot(camDir, toFlash), -1.0f, 1.0f);
                    const f32 distFactor = std::clamp(1.0f - pDist / ge.radius, 0.0f, 1.0f);
                    const f32 lookWeight = 0.35f + 0.65f * std::max(0.0f, facing);
                    m_flashbangBlind = std::min(1.0f, std::max(m_flashbangBlind, distFactor * lookWeight * 1.15f));
                }
            }
        }
    }

    f32 stormDmg = 0.0f;
    const BrPickupOutcome brPick = m_br.update(
        dt, playerPos, m_playerHealth > 0.0f, m_bots.aliveBotCount(),
        m_playerHealth, kPlayerMaxHp, m_playerArmor, kPlayerMaxArmor,
        m_armorPlatesReserve < kMaxReservePlates, stormDmg);
    if (brPick.refillAmmo) {
        m_viewmodel.refillAllAmmo();
        m_fragCount = std::min(2u, m_fragCount + 1u);
        m_smokeCount = std::min(2u, m_smokeCount + 1u);
        m_flashCount = std::min(2u, m_flashCount + 1u);
    }
    if (brPick.pickedUp && brPick.type == LootType::ArmorPlate && brPick.armorAdded < 1.0f &&
        m_armorPlatesReserve < kMaxReservePlates) {
        ++m_armorPlatesReserve;
    }
    if (brPick.pickedUp) {
        m_playerCash += brPick.contractCompleted ? 1500u : 500u;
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

    f32 lowHpVignette = 0.0f;
    if (m_playerHealth < 35.0f) {
        const f32 severity = std::clamp((35.0f - m_playerHealth) / 35.0f, 0.0f, 1.0f);
        lowHpVignette = severity * (0.28f + 0.16f * (0.5f + 0.5f * std::sin(m_totalTime * 7.5f)));
    }
    if (m_br.isPlayerInStorm()) {
        lowHpVignette = std::max(lowHpVignette, 0.22f + 0.12f * (0.5f + 0.5f * std::sin(m_totalTime * 6.0f)));
    }

    CombatRenderState combat{};
    combat.screen = AppScreen::Playing;
    combat.loadProgress = 1.0f;
    combat.loadStageText = "READY";
    combat.loadReady = true;
    combat.selectedMapId = m_selectedMapId;
    combat.loadedMapId = m_loadedMapId;
    combat.primaryWeaponName = m_primaryWeaponName;
    combat.secondaryWeaponName = m_secondaryWeaponName;
    combat.primaryWeaponId = m_viewmodel.loadoutWeaponId(0u);
    combat.secondaryWeaponId = m_viewmodel.loadoutWeaponId(1u);
    combat.playerHealth = m_playerHealth;
    combat.playerMaxHealth = kPlayerMaxHp;
    combat.playerArmor = m_playerArmor;
    combat.playerMaxArmor = kPlayerMaxArmor;
    combat.damageVignetteIntensity = std::clamp(std::max(m_damageVignettePulse, lowHpVignette), 0.0f, 1.0f);
    combat.damageVignetteAngleRad = m_damageVignetteAngle;
    combat.fireFlash = m_fireFlash;
    combat.reloadFlash = m_reloadFlash;
    combat.swapFlash = m_swapFlash;
    combat.inspectFlash = m_inspectFlash;
    combat.qualityFlash = m_qualityFlash;
    combat.hitMarkerArmorBreak = (m_hitMarkerArmorBreakTimer > 0.0f) || m_bots.hitConfirm().armorBreak;
    combat.xpPopups = m_xpPopups;
    combat.xpPopupCount = kMaxXpPopups;
    combat.damageArcs = m_damageIndicators.data();
    combat.damageArcCount = DamageIndicatorPool::capacity();
    combat.temperedPerkEnabled = m_temperedPerkEnabled;
    combat.damageIndicatorMode = m_damageIndicatorMode;
    combat.armorBrokenBannerAlpha = std::clamp(m_armorBrokenBannerTimer / 0.45f, 0.0f, 1.0f);
    combat.hudToastText = (m_hudToastTimer > 0.0f && m_hudToastBuf[0] != '\0') ? m_hudToastBuf : nullptr;
    combat.hudToastAlpha = std::clamp(m_hudToastTimer / 0.40f, 0.0f, 1.0f);
    combat.telemetryExpanded = m_telemetryExpanded;
    combat.settingsOpen = m_settingsOpen;
    combat.settingsFlashRow = m_settingsFlashRow;
    combat.settingsFlashTimer = m_settingsFlashTimer;
    combat.armoryOpen = m_armoryOpen;
    combat.armoryTargetSlot = m_armoryTargetSlot;
    combat.armoryClassFilter = m_armoryClassFilter;
    combat.armoryFlashWeapon = m_armoryFlashWeapon;
    combat.armoryFlashTimer = m_armoryFlashTimer;
    combat.flashbangBlind = m_flashbangBlind;
    combat.armorPlatesReserve = m_armorPlatesReserve;
    combat.fragCount = m_fragCount;
    combat.smokeCount = m_smokeCount;
    combat.flashCount = m_flashCount;
    combat.fragFlash = m_fragFlash;
    combat.plateFlash = m_plateFlash;
    combat.pingFlash = m_pingFlash;
    combat.uavFlash = m_uavFlash;
    combat.uavSweepActive = (m_uavSweepTimer > 0.0f);
    combat.playerCash = m_playerCash;
    combat.hudConfig = &m_hudConfig;
    combat.hudEditorOpen = m_hudEditorOpen;
    combat.hudEditorSelected = m_hudEditorSelected;
    combat.hudEditorDragging = m_hudEditorDragging;

    input.lookDeltaX = 0.0f;
    input.lookDeltaY = 0.0f;
    input.fireJustPressed = false;
    input.jumpPressed = false;
    input.pronePressed = false;
    input.divePressed = false;
    input.reloadPressed = false;
    input.swapWeaponPressed = false;
    input.inspectPressed = false;
    input.plateArmorPressed = false;
    input.throwFragPressed = false;
    input.throwSmokePressed = false;
    input.throwFlashPressed = false;
    input.pingPressed = false;
    input.scorestreakPressed = false;
    input.selectWeaponSlot = -1;
    input.toggleTelemetryPressed = false;
    input.toggleSettingsPressed = false;
    input.toggleArmoryPressed = false;
    input.toggleHudEditorPressed = false;
    input.uiTapJustPressed = false;
    input.uiPointerJustReleased = false;
    input.uiConfirmPressed = false;
    input.uiBackPressed = false;
    input.rangeCycleArmorPressed = false;
    input.rangeCycleMovePressed = false;
    input.rangeToggleDrillPressed = false;
    input.rangeResetPressed = false;

    m_renderer.renderFrame(m_fps, m_viewmodel, m_physics, m_bots, m_br, m_range, m_hud, input, combat,
                           m_totalTime, m_smoothedFps, m_smoothedFrameMs,
                           m_audio.statusText(), m_isAndroid);
}

void EngineApp::pushXpPopup(const char* label) noexcept {
    if (!label || label[0] == '\0') {
        return;
    }
    for (u32 i = kMaxXpPopups - 1u; i > 0u; --i) {
        m_xpPopups[i] = m_xpPopups[i - 1u];
    }
    std::snprintf(m_xpPopups[0].text, sizeof(m_xpPopups[0].text), "%s", label);
    m_xpPopups[0].duration = 1.25f;
    m_xpPopups[0].timer = 1.25f;
    m_xpPopups[0].active = true;
}

} // namespace g68
