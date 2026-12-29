#include "EcosystemManager.h"
#include "BoidSchoolManager.h"
#include "LootStore.h"
#include "Random.h"
#include "ReferencePool.h"
#include "Settings.h"
#include "WaterSampler.h"

namespace YngolsWake
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kDegToRad = kPi / 180.0f;

        std::uint32_t GetLocationContextID(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell) noexcept
        {
            if (!a_cell) return 0;
            if (!a_cell->IsInteriorCell() && a_player) {
                if (auto* ws = a_player->GetWorldspace()) {
                    return ws->GetFormID();
                }
            }
            return a_cell->GetFormID();
        }

        void PopulateSunkenLoot(RE::TESObjectREFR* a_container, bool a_isChest, DeterministicRng& a_rng)
        {
            if (!a_container) {
                return;
            }
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) {
                return;
            }

            auto addVanillaItem = [&](std::uint32_t formID, std::int32_t count) {
                if (count <= 0) return;
                if (auto* f = dh->LookupForm(formID, "Skyrim.esm")) {
                    if (auto* bo = f->As<RE::TESBoundObject>()) {
                        a_container->AddObjectToContainer(bo, nullptr, count, nullptr);
                    }
                }
            };

            // Modest coin pouch
            const int gold = a_isChest ? a_rng.RangeInt(12, 42) : a_rng.RangeInt(5, 18);
            addVanillaItem(0x0000000F, gold); // Gold001

            // Lockpicks (50% chance)
            if (a_rng.Chance(0.50f)) {
                addVanillaItem(0x0000000A, a_rng.RangeInt(1, 2)); // Lockpick
            }

            // Common trade goods / provisions (60% chance)
            if (a_rng.Chance(0.60f)) {
                constexpr std::array<std::uint32_t, 4> supplies = {
                    0x00034C5E, // Nord Mead
                    0x00034C5D, // Ale
                    0x00034CDF, // Salt Pile
                    0x0003EADE  // Potion of Minor Healing
                };
                addVanillaItem(supplies[static_cast<std::size_t>(a_rng.RangeInt(0, 3))], 1);
            }

            // Occasional minor salvage trinket (35% chest, 15% satchel)
            if (a_rng.Chance(a_isChest ? 0.35f : 0.15f)) {
                constexpr std::array<std::uint32_t, 4> trinkets = {
                    0x00063B45, // Garnet
                    0x00063B46, // Amethyst
                    0x0003B97C, // Silver Ring
                    0x0005ACE3  // Silver Ingot
                };
                addVanillaItem(trinkets[static_cast<std::size_t>(a_rng.RangeInt(0, 3))], 1);
            }
        }
    }

    EcosystemManager& EcosystemManager::GetSingleton()
    {
        static EcosystemManager instance;
        return instance;
    }

    void EcosystemManager::Initialize()
    {
        if (_initialized) {
            return;
        }

        AssetCatalog::GetSingleton().Initialize();
        BoidSchoolManager::GetSingleton().Initialize();

        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            events->AddEventSink<RE::TESActivateEvent>(this);
        }

        _initialized = true;
        logger::info("Yngol's Wake EcosystemManager initialized.");
    }

    void EcosystemManager::OnPreLoadGame()
    {
        _floraTiles.clear();
        _wreckTiles.clear();
        _lootContainerKeys.clear();
        _activeFloraCount = 0;
        _activeClutterCount = 0;
        _lastWorldId = 0;
        _tickAccumulator = 0.0f;
        _tickScheduled.store(false);

        BoidSchoolManager::GetSingleton().ResetTracking();
        ReferencePool::GetSingleton().ResetTracking();
        LootStore::GetSingleton().Clear();
    }

    void EcosystemManager::OnPostLoadGame()
    {
        LootStore::GetSingleton().LoadForCurrentCharacter();
    }

    void EcosystemManager::OnFrameUpdate(float a_delta)
    {
        if (!_initialized || !Settings::GetSingleton().enabled) {
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }

        // Smooth per-frame 3D boids update, kelp current sway + parting, and 3D sync
        ReferencePool::GetSingleton().UpdateFadeIns(a_delta);
        UpdateKelpSway(a_delta, player);
        BoidSchoolManager::GetSingleton().UpdateBoids(a_delta, player);

        // Throttled tile/spawn/cleanup pass via SKSE main-thread task queue
        _tickAccumulator += a_delta;
        if (_tickAccumulator >= Settings::GetSingleton().updateIntervalSec && !_tickScheduled.exchange(true)) {
            _tickAccumulator = 0.0f;
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([this]() {
                    RunEcosystemTick();
                    _tickScheduled.store(false);
                });
            } else {
                _tickScheduled.store(false);
            }
        }
    }

    void EcosystemManager::RunEcosystemTick()
    {
        ReferencePool::GetSingleton().TickCleanup();

        const auto& cfg = Settings::GetSingleton();
        if (!cfg.enabled) {
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return;
        }
        auto* cell = player->GetParentCell();
        if (!cell) {
            return;
        }

        const auto worldId = GetLocationContextID(player, cell);
        if (_lastWorldId != 0 && _lastWorldId != worldId) {
            DespawnAll();
        }
        _lastWorldId = worldId;

        if (!WaterSampler::IsPlayerNearWater(player)) {
            // Player is far from any water body; keep despawning distant refs cleanly
            if (!_floraTiles.empty() || !_wreckTiles.empty() || BoidSchoolManager::GetSingleton().ActiveSchoolCount() > 0) {
                DespawnAll();
            }
            return;
        }

        UpdateFloraAndClutterTiles(player, cell, worldId);
        UpdateWreckTiles(player, cell, worldId);

        // Gather active wreck & kelp cover anchors so fish schools naturally congregate around cover
        std::vector<RE::NiPoint3> coverPoints;
        coverPoints.reserve(_wreckTiles.size() + 24);
        for (const auto& [k, wreck] : _wreckTiles) {
            if (!wreck.refs.empty()) {
                coverPoints.push_back(wreck.center);
            }
        }
        for (const auto& [k, tile] : _floraTiles) {
            if (!tile.kelpStalks.empty() && coverPoints.size() < 40) {
                coverPoints.push_back(tile.kelpStalks.front().pos);
            }
        }
        BoidSchoolManager::GetSingleton().ManageSchools(player, worldId, coverPoints);
    }

    void EcosystemManager::UpdateFloraAndClutterTiles(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell, std::uint32_t a_worldId)
    {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.enableFlora && !cfg.enableClutter) {
            return;
        }

        const auto playerPos = a_player->GetPosition();
        const float tileSize = cfg.floraTileSize;
        const float despawnSq = cfg.despawnRadius * cfg.despawnRadius;

        // 1. Despawn out-of-range tiles
        auto it = _floraTiles.begin();
        while (it != _floraTiles.end()) {
            const float dx = it->second.center.x - playerPos.x;
            const float dy = it->second.center.y - playerPos.y;
            if (it->first.worldFormID != a_worldId || (dx * dx + dy * dy) > despawnSq) {
                for (const auto& h : it->second.floraRefs) {
                    ReferencePool::GetSingleton().QueueDespawn(h);
                }
                for (const auto& h : it->second.clutterRefs) {
                    ReferencePool::GetSingleton().QueueDespawn(h);
                }
                _activeFloraCount = (_activeFloraCount >= it->second.floraRefs.size()) ? (_activeFloraCount - it->second.floraRefs.size()) : 0;
                _activeClutterCount = (_activeClutterCount >= it->second.clutterRefs.size()) ? (_activeClutterCount - it->second.clutterRefs.size()) : 0;
                it = _floraTiles.erase(it);
            } else {
                ++it;
            }
        }

        // 2. Collect unpopulated candidate tiles within spawnRadius and sort CLOSEST-FIRST
        //    so the lakebed immediately around the player is always populated first!
        const std::int32_t centerTX = static_cast<std::int32_t>(std::floor(playerPos.x / tileSize));
        const std::int32_t centerTY = static_cast<std::int32_t>(std::floor(playerPos.y / tileSize));
        const std::int32_t radiusTiles = static_cast<std::int32_t>(std::ceil(cfg.spawnRadius / tileSize));
        const float spawnSq = cfg.spawnRadius * cfg.spawnRadius;

        struct CandidateTile
        {
            TileKey key;
            float cx;
            float cy;
            float distSq;
        };
        std::vector<CandidateTile> candidates;
        candidates.reserve(64);

        for (std::int32_t dy = -radiusTiles; dy <= radiusTiles; ++dy) {
            for (std::int32_t dx = -radiusTiles; dx <= radiusTiles; ++dx) {
                const TileKey key{ a_worldId, centerTX + dx, centerTY + dy };
                if (_floraTiles.contains(key)) {
                    continue;
                }

                const float cx = (static_cast<float>(key.x) + 0.5f) * tileSize;
                const float cy = (static_cast<float>(key.y) + 0.5f) * tileSize;
                const float distSq = (cx - playerPos.x) * (cx - playerPos.x) + (cy - playerPos.y) * (cy - playerPos.y);
                if (distSq <= spawnSq) {
                    candidates.push_back({ key, cx, cy, distSq });
                }
            }
        }

        std::sort(candidates.begin(), candidates.end(), [](const CandidateTile& a, const CandidateTile& b) {
            return a.distSq < b.distSq;
        });

        const int maxTilesThisTick = WaterSampler::IsPlayerUnderwater(a_player) ? 4 : 6;
        const int tileFloraHeadroom = std::max(cfg.maxFloraPerTile + 8, 24);
        int spawnedTilesThisTick = 0;
        for (const auto& cand : candidates) {
            if (spawnedTilesThisTick >= maxTilesThisTick) {
                break;
            }

            // Guarantee a FULL tile's worth of flora headroom before populating so we NEVER cache
            // half-empty / kelp-less tiles when swimming across large lakes and returning!
            bool hasBudget = true;
            while (cfg.enableFlora && static_cast<int>(_activeFloraCount) + tileFloraHeadroom > cfg.maxActiveFlora) {
                auto farthestIt = _floraTiles.end();
                float farthestDistSq = cand.distSq + 100.0f;
                for (auto fit = _floraTiles.begin(); fit != _floraTiles.end(); ++fit) {
                    if (fit->second.floraRefs.empty()) {
                        continue;
                    }
                    const float fdx = fit->second.center.x - playerPos.x;
                    const float fdy = fit->second.center.y - playerPos.y;
                    const float fdSq = fdx * fdx + fdy * fdy;
                    if (fdSq > farthestDistSq) {
                        farthestDistSq = fdSq;
                        farthestIt = fit;
                    }
                }
                if (farthestIt != _floraTiles.end()) {
                    for (const auto& h : farthestIt->second.floraRefs) {
                        ReferencePool::GetSingleton().QueueDespawn(h);
                    }
                    for (const auto& h : farthestIt->second.clutterRefs) {
                        ReferencePool::GetSingleton().QueueDespawn(h);
                    }
                    _activeFloraCount = (_activeFloraCount >= farthestIt->second.floraRefs.size())
                                            ? (_activeFloraCount - farthestIt->second.floraRefs.size())
                                            : 0;
                    _activeClutterCount = (_activeClutterCount >= farthestIt->second.clutterRefs.size())
                                              ? (_activeClutterCount - farthestIt->second.clutterRefs.size())
                                              : 0;
                    _floraTiles.erase(farthestIt);
                } else {
                    hasBudget = false;
                    break;
                }
            }
            if (!hasBudget) {
                break;
            }

            ActiveTile tile;
            tile.center = { cand.cx, cand.cy, playerPos.z };
            PopulateFloraTile(cand.key, tile, a_cell);
            _floraTiles.emplace(cand.key, std::move(tile));
            ++spawnedTilesThisTick;
        }
    }

    void EcosystemManager::PopulateFloraTile(const TileKey& a_key, ActiveTile& a_tile, RE::TESObjectCELL* a_cell)
    {
        const auto& cfg = Settings::GetSingleton();
        auto& catalog = AssetCatalog::GetSingleton();
        const float tileSize = cfg.floraTileSize;

        DeterministicRng rng(DeterministicRng::HashTile(a_key.worldFormID, a_key.x, a_key.y, 0x51A7F10Au));

        // Quick center check — if center and 1 offset aren't underwater, skip dense sampling
        const float baseX = static_cast<float>(a_key.x) * tileSize;
        const float baseY = static_cast<float>(a_key.y) * tileSize;

        // Flora pass: spawn Tall Kelp Groves FIRST so kelp is never starved, then lush seabed floor plants
        if (cfg.enableFlora && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora) {
            if (!catalog.GetPool(AssetCategory::PlantKelp).empty()) {
                // Sea of Ghosts grows richer oceanic kelp forests (2-3 clusters); temperate lakes grow 1-2
                const auto centerBiome = WaterSampler::ClassifyBiome(a_cell, a_tile.center, 250.0f);
                const int kelpGroves = (centerBiome == BiomeType::SeaOfGhosts)
                                           ? rng.RangeInt(2, 3)
                                           : (rng.Chance(0.60f) ? 2 : 1);
                for (int g = 0; g < kelpGroves && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora; ++g) {
                    const float groveX = baseX + rng.Range(64.0f, tileSize - 64.0f);
                    const float groveY = baseY + rng.Range(64.0f, tileSize - 64.0f);
                    const int stalksInGrove = (centerBiome == BiomeType::SeaOfGhosts) ? rng.RangeInt(2, 3) : rng.RangeInt(1, 2);

                    for (int k = 0; k < stalksInGrove && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora; ++k) {
                        const RE::NiPoint3 probe{
                            groveX + rng.Range(-55.0f, 55.0f),
                            groveY + rng.Range(-55.0f, 55.0f),
                            a_tile.center.z
                        };
                        const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
                        if (!sample.valid || sample.depth < 135.0f || sample.normal.z < 0.65f) {
                            continue;
                        }
                        const auto kelpBiome = WaterSampler::ClassifyBiome(a_cell, probe, sample.depth);
                        if (kelpBiome == BiomeType::Subterranean || kelpBiome == BiomeType::HotSprings) {
                            continue; // No outdoor kelp in caves or Eastmarch volcanic hot springs
                        }

                        const auto* kelp = catalog.PickRandom(AssetCategory::PlantKelp, rng);
                        if (!kelp || !kelp->form) {
                            continue;
                        }

                        const float rawH = std::max(kelp->boundHeight, 80.0f);
                        const float maxTopZ = sample.waterZ - 36.0f;
                        const float usableColumn = maxTopZ - sample.seabedZ;

                        const float baseScale = (rawH >= 180.0f)
                                                    ? rng.Range(kelp->minScale, kelp->maxScale * 1.30f)
                                                    : rng.Range(kelp->minScale * 1.25f, kelp->maxScale * 1.45f);
                        const int segments = (rawH >= 180.0f) ? 1 : (usableColumn > rawH * baseScale * 1.15f ? 2 : 1);

                        float curX = probe.x;
                        float curY = probe.y;
                        float curZ = sample.seabedZ + kelp->zOffset - (1.0f - sample.normal.z) * 32.0f;
                        for (int s = 0; s < segments && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora; ++s) {
                            const float segScale = baseScale * (1.0f - 0.12f * static_cast<float>(s));
                            const float effectiveScale = std::min(segScale, (maxTopZ - curZ) / rawH);
                            if (effectiveScale < 0.45f) {
                                break;
                            }
                            const RE::NiPoint3 segPos{ curX, curY, curZ };
                            const float yaw = rng.Range(0.0f, 2.0f * kPi);
                            const RE::NiPoint3 segRot{
                                rng.Range(-0.08f, 0.08f),
                                rng.Range(-0.08f, 0.08f),
                                yaw
                            };
                            if (auto handle = ReferencePool::GetSingleton().Spawn(kelp->form, segPos, segRot, effectiveScale)) {
                                a_tile.floraRefs.push_back(handle);
                                a_tile.kelpStalks.push_back(KelpStalk{
                                    handle,
                                    segPos,
                                    rawH * effectiveScale,
                                    yaw,
                                    rng.Range(0.0f, 2.0f * kPi),
                                    0.0f,
                                    0.0f
                                });
                                ++_activeFloraCount;
                            }
                            curX += rng.Range(-10.0f, 10.0f);
                            curY += rng.Range(-10.0f, 10.0f);
                            curZ += rawH * effectiveScale * 0.62f;
                        }
                    }
                }
            }

            const auto tileFloorBiome = WaterSampler::ClassifyBiome(a_cell, a_tile.center, 250.0f);
            const float caveBoost = (tileFloorBiome == BiomeType::Subterranean) ? 1.55f : 1.0f;
            const int targetFlora = static_cast<int>(std::round(cfg.maxFloraPerTile * cfg.floraDensity * caveBoost));
            for (int i = 0; i < targetFlora && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora; ++i) {
                const RE::NiPoint3 probe{
                    baseX + rng.Range(24.0f, tileSize - 24.0f),
                    baseY + rng.Range(24.0f, tileSize - 24.0f),
                    a_tile.center.z
                };
                const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
                if (!sample.valid || sample.depth < cfg.minWaterDepth || sample.normal.z < 0.55f) {
                    continue;
                }

                const auto biome = WaterSampler::ClassifyBiome(a_cell, probe, sample.depth);
                if (biome == BiomeType::HotSprings) {
                    continue; // Leave Eastmarch volcanic hot springs untouched
                }
                AssetCategory cat = AssetCategory::PlantDeep;
                if (biome == BiomeType::Subterranean) {
                    cat = AssetCategory::PlantCave;
                } else if (biome == BiomeType::SeaOfGhosts) {
                    cat = AssetCategory::PlantSea;
                } else if (sample.depth < 220.0f) {
                    cat = AssetCategory::PlantShallow;
                }

                const auto* asset = catalog.PickRandom(cat, rng);
                if (!asset || !asset->form) {
                    continue;
                }

                const float scale = rng.Range(asset->minScale, asset->maxScale);
                const float bottomComp = (asset->boundMinZ > 0.0f) ? (-asset->boundMinZ * scale) : 0.0f;
                const float slopeSink = -(1.0f - std::clamp(sample.normal.z, 0.55f, 1.0f)) * 48.0f;
                const RE::NiPoint3 pos{ probe.x, probe.y, sample.seabedZ + bottomComp + asset->zOffset + slopeSink };
                if (pos.z + asset->boundHeight * scale > sample.waterZ - 24.0f) {
                    continue;
                }
                const RE::NiPoint3 rot{
                    rng.Range(-0.07f, 0.07f),
                    rng.Range(-0.07f, 0.07f),
                    rng.Range(0.0f, 2.0f * kPi)
                };

                if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, pos, rot, scale)) {
                    a_tile.floraRefs.push_back(handle);
                    ++_activeFloraCount;
                }
            }
        }

        // Seabed clutter pass
        if (cfg.enableClutter && static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter) {
            const auto tileBiome = WaterSampler::ClassifyBiome(a_cell, a_tile.center, 250.0f);
            const int extraClutter = (tileBiome == BiomeType::SeaOfGhosts) ? 3 : 0;
            const int targetClutter = static_cast<int>(std::round((cfg.maxClutterPerTile + extraClutter) * cfg.clutterDensity));
            for (int i = 0; i < targetClutter && static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter; ++i) {
                const RE::NiPoint3 probe{
                    baseX + rng.Range(32.0f, tileSize - 32.0f),
                    baseY + rng.Range(32.0f, tileSize - 32.0f),
                    a_tile.center.z
                };
                const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
                const auto biome = WaterSampler::ClassifyBiome(a_cell, probe, sample.depth);
                if (biome == BiomeType::HotSprings || !sample.valid || sample.depth < cfg.minWaterDepth || sample.normal.z < 0.65f) {
                    continue;
                }

                AssetCategory cat = rng.Chance(0.65f) ? AssetCategory::ClutterRock : AssetCategory::ClutterDebris;
                if (biome == BiomeType::Subterranean) {
                    if (rng.Chance(0.55f)) {
                        cat = AssetCategory::ClutterGlowing;
                    }
                }

                if (cat == AssetCategory::ClutterDebris && sample.normal.z < 0.85f) {
                    continue; // Driftwood/debris only on flat seabeds so branches never jut out into mid-water
                }
                if (cat == AssetCategory::ClutterRock && sample.normal.z < 0.80f) {
                    continue; // Rocks only on gentle/flat seabeds so rock edges never jut out of steep banks
                }

                const auto* asset = catalog.PickRandom(cat, rng);
                if (!asset || !asset->form) {
                    continue;
                }

                float scale = rng.Range(asset->minScale, asset->maxScale);
                if (biome == BiomeType::SeaOfGhosts && cat == AssetCategory::ClutterRock) {
                    scale *= 1.55f; // Larger, bolder coastal boulders in the Sea of Ghosts
                }
                const float bottomComp = (asset->boundMinZ > 0.0f) ? (-asset->boundMinZ * scale) : 0.0f;
                const float slopeSink = -(1.0f - std::clamp(sample.normal.z, 0.75f, 1.0f)) * 45.0f;
                const RE::NiPoint3 pos{ probe.x, probe.y, sample.seabedZ + bottomComp + asset->zOffset + slopeSink };
                if (pos.z + asset->boundHeight * scale > sample.waterZ - 28.0f) {
                    continue; // Keep seabed clutter fully submerged
                }
                const RE::NiPoint3 rot = WaterSampler::NormalToEulerAngles(sample.normal, rng.Range(0.0f, 2.0f * kPi));

                if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, pos, rot, scale)) {
                    a_tile.clutterRefs.push_back(handle);
                    ++_activeClutterCount;

                    // Grow harvestable Nordic Barnacles embedded into flat submerged rocks
                    // (richer 55% barnacle reefs in the icy Sea of Ghosts, 30% in temperate lakes/rivers)
                    const float barnacleChance = (biome == BiomeType::SeaOfGhosts) ? 0.55f : 0.30f;
                    if (cat == AssetCategory::ClutterRock && sample.normal.z >= 0.85f && rng.Chance(barnacleChance) &&
                        static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter) {
                        if (const auto* barnacle = catalog.PickRandom(AssetCategory::HarvestBarnacle, rng);
                            barnacle && barnacle->form) {
                            const float bScale = rng.Range(barnacle->minScale, barnacle->maxScale);
                            const RE::NiPoint3 bPos{
                                pos.x + rng.Range(-8.0f, 8.0f),
                                pos.y + rng.Range(-8.0f, 8.0f),
                                pos.z + asset->boundHeight * scale * 0.36f + barnacle->zOffset
                            };
                            if (bPos.z + barnacle->boundHeight * bScale < sample.waterZ - 24.0f) {
                                const RE::NiPoint3 bRot = WaterSampler::NormalToEulerAngles(sample.normal, rng.Range(0.0f, 2.0f * kPi));
                                if (auto bHandle = ReferencePool::GetSingleton().Spawn(barnacle->form, bPos, bRot, bScale)) {
                                    a_tile.clutterRefs.push_back(bHandle);
                                    ++_activeClutterCount;
                                }
                            }
                        }
                    }
                }
            }

            // Sparse harvestable Clams on flat riverbeds, lakebeds, and coastlines (~1 every 10 tiles)
            if (!catalog.GetPool(AssetCategory::HarvestClam).empty() &&
                static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter &&
                rng.Chance(0.10f)) {
                const RE::NiPoint3 probe{
                    baseX + rng.Range(48.0f, tileSize - 48.0f),
                    baseY + rng.Range(48.0f, tileSize - 48.0f),
                    a_tile.center.z
                };
                const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
                if (sample.valid && sample.depth >= cfg.minWaterDepth && sample.normal.z >= 0.80f) {
                    const auto biome = WaterSampler::ClassifyBiome(a_cell, probe, sample.depth);
                    if (biome == BiomeType::River || biome == BiomeType::TemperateLake || biome == BiomeType::SeaOfGhosts) {
                        if (const auto* clam = catalog.PickRandom(AssetCategory::HarvestClam, rng);
                            clam && clam->form) {
                            const float cScale = rng.Range(clam->minScale, clam->maxScale);
                            const float cBottom = (clam->boundMinZ > 0.0f) ? (-clam->boundMinZ * cScale) : 0.0f;
                            const RE::NiPoint3 cPos{ probe.x, probe.y, sample.seabedZ + cBottom + clam->zOffset };
                            const RE::NiPoint3 cRot = WaterSampler::NormalToEulerAngles(sample.normal, rng.Range(0.0f, 2.0f * kPi));
                            if (auto cHandle = ReferencePool::GetSingleton().Spawn(clam->form, cPos, cRot, cScale)) {
                                a_tile.clutterRefs.push_back(cHandle);
                                ++_activeClutterCount;
                            }
                        }
                    }
                }
            }
        }
    }

    void EcosystemManager::UpdateWreckTiles(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell, std::uint32_t a_worldId)
    {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.enableWrecks || cfg.maxActiveWrecks <= 0) {
            return;
        }

        const auto playerPos = a_player->GetPosition();
        const float tileSize = cfg.wreckTileSize;
        const float despawnSq = (cfg.despawnRadius + 800.0f) * (cfg.despawnRadius + 800.0f);

        // 1. Despawn distant wrecks
        auto it = _wreckTiles.begin();
        while (it != _wreckTiles.end()) {
            const float dx = it->second.center.x - playerPos.x;
            const float dy = it->second.center.y - playerPos.y;
            if (it->first.worldFormID != a_worldId || (dx * dx + dy * dy) > despawnSq) {
                for (const auto& h : it->second.refs) {
                    ReferencePool::GetSingleton().QueueDespawn(h);
                }
                for (auto cid : it->second.lootContainerIds) {
                    _lootContainerKeys.erase(cid);
                }
                it = _wreckTiles.erase(it);
            } else {
                ++it;
            }
        }

        if (static_cast<int>(_wreckTiles.size()) >= cfg.maxActiveWrecks) {
            return;
        }

        // 2. Check nearby wreck tiles up to ~3600u out (never spawning within 1600u underwater!)
        const std::int32_t centerTX = static_cast<std::int32_t>(std::floor(playerPos.x / tileSize));
        const std::int32_t centerTY = static_cast<std::int32_t>(std::floor(playerPos.y / tileSize));
        const float minWreckDist = WaterSampler::IsPlayerUnderwater(a_player) ? 1600.0f : 700.0f;

        for (std::int32_t dy = -2; dy <= 2; ++dy) {
            for (std::int32_t dx = -2; dx <= 2; ++dx) {
                const TileKey key{ a_worldId, centerTX + dx, centerTY + dy };
                if (_wreckTiles.contains(key)) {
                    continue;
                }

                const float wcx = (static_cast<float>(key.x) + 0.5f) * tileSize;
                const float wcy = (static_cast<float>(key.y) + 0.5f) * tileSize;
                const float wdSq = (wcx - playerPos.x) * (wcx - playerPos.x) + (wcy - playerPos.y) * (wcy - playerPos.y);
                if (wdSq > (cfg.spawnRadius + 600.0f) * (cfg.spawnRadius + 600.0f)) {
                    continue;
                }

                ActiveWreck wreck;
                wreck.center = { wcx, wcy, playerPos.z };
                PopulateWreckTile(key, wreck, a_cell, playerPos, minWreckDist);
                const bool spawnedAny = !wreck.refs.empty();
                _wreckTiles.emplace(key, std::move(wreck));
                if (spawnedAny) {
                    return;
                }
            }
        }
    }

    void EcosystemManager::PopulateWreckTile(
        const TileKey& a_key,
        ActiveWreck& a_wreck,
        RE::TESObjectCELL* a_cell,
        const RE::NiPoint3& a_playerPos,
        float a_minPlayerDist)
    {
        const auto& cfg = Settings::GetSingleton();
        auto& catalog = AssetCatalog::GetSingleton();
        const auto& prefabs = catalog.GetPrefabs();
        if (prefabs.empty()) {
            return;
        }

        DeterministicRng rng(DeterministicRng::HashTile(a_key.worldFormID, a_key.x, a_key.y, 0x9E37B0A7u));
        if (!rng.Chance(cfg.wreckChance)) {
            return;
        }

        const float tileSize = cfg.wreckTileSize;
        RE::NiPoint3 anchorProbe{};
        SeabedSample anchorSample{};
        float minFootprintDepth = 0.0f;
        bool foundSpot = false;

        constexpr std::array<std::pair<float, float>, 4> perimeter = { {
            { 110.0f, 0.0f },
            { -110.0f, 0.0f },
            { 0.0f, 110.0f },
            { 0.0f, -110.0f }
        } };

        const float minPlayerDistSq = a_minPlayerDist * a_minPlayerDist;
        for (int attempt = 0; attempt < 6; ++attempt) {
            const RE::NiPoint3 probe{
                static_cast<float>(a_key.x) * tileSize + rng.Range(tileSize * 0.15f, tileSize * 0.85f),
                static_cast<float>(a_key.y) * tileSize + rng.Range(tileSize * 0.15f, tileSize * 0.85f),
                a_wreck.center.z
            };
            const float pdx = probe.x - a_playerPos.x;
            const float pdy = probe.y - a_playerPos.y;
            if ((pdx * pdx + pdy * pdy) < minPlayerDistSq) {
                continue; // Never materialize a boat/wreck right on top of the player!
            }
            const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
            if (!sample.valid || sample.depth < cfg.wreckMinDepth) {
                continue;
            }

            float minDepth = sample.depth;
            bool footprintOk = true;
            for (const auto& [ox, oy] : perimeter) {
                const auto s = WaterSampler::SampleSeabed({ probe.x + ox, probe.y + oy, probe.z }, a_cell);
                if (!s.valid || s.depth < cfg.wreckMinDepth * 0.75f) {
                    footprintOk = false;
                    break;
                }
                minDepth = std::min(minDepth, s.depth);
            }
            if (footprintOk) {
                anchorProbe = probe;
                anchorSample = sample;
                minFootprintDepth = minDepth;
                foundSpot = true;
                break;
            }
        }

        if (!foundSpot) {
            return;
        }

        const auto biome = WaterSampler::ClassifyBiome(a_cell, anchorProbe, minFootprintDepth);
        if (biome == BiomeType::HotSprings || biome == BiomeType::Subterranean) {
            return; // Wrecks & sunken loot only in overland lakes, rivers, and oceans
        }

        // Filter prefabs matching biome, depth, and slope
        std::vector<const WreckPrefab*> eligible;
        for (const auto& p : prefabs) {
            if (minFootprintDepth < p.minDepth) continue;
            const float minNormalZ = std::cos(p.maxSlopeDeg * kDegToRad);
            if (anchorSample.normal.z < minNormalZ) continue;

            const bool biomeOk = std::any_of(p.allowedBiomes.begin(), p.allowedBiomes.end(), [&](BiomeType b) {
                return b == biome || b == BiomeType::Generic;
            });
            if (biomeOk) {
                eligible.push_back(&p);
            }
        }
        if (eligible.empty()) {
            return;
        }

        const auto* chosen = eligible[static_cast<std::size_t>(rng.RangeInt(0, static_cast<int>(eligible.size()) - 1))];
        const float clusterYaw = rng.Range(0.0f, 2.0f * kPi);
        const float cosY = std::cos(clusterYaw);
        const float sinY = std::sin(clusterYaw);

        a_wreck.center = { anchorProbe.x, anchorProbe.y, anchorSample.seabedZ };

        for (std::size_t idx = 0; idx < chosen->pieces.size(); ++idx) {
            const auto& piece = chosen->pieces[idx];

            const std::string lootKey = std::format("{}:{}:{}:{}", a_key.worldFormID, a_key.x, a_key.y, idx);
            if (piece.isLootContainer && LootStore::GetSingleton().IsLooted(lootKey)) {
                continue; // Already looted within respawn window
            }

            const auto* asset = catalog.PickRandom(piece.category, rng);
            if (!asset || !asset->form) {
                continue;
            }

            // Rotate piece local offset by clusterYaw
            const float wx = anchorProbe.x + (piece.localOffset.x * cosY - piece.localOffset.y * sinY);
            const float wy = anchorProbe.y + (piece.localOffset.x * sinY + piece.localOffset.y * cosY);
            float wz = anchorSample.seabedZ + piece.localOffset.z + asset->zOffset;
            float pieceWaterZ = anchorSample.waterZ;
            RE::NiPoint3 normal = anchorSample.normal;

            if (piece.snapToSeabed) {
                const auto pSample = WaterSampler::SampleSeabed({ wx, wy, anchorProbe.z }, a_cell);
                if (!pSample.valid) {
                    continue;
                }
                wz = pSample.seabedZ + piece.localOffset.z + asset->zOffset;
                pieceWaterZ = pSample.waterZ;
                normal = pSample.normal;
            }

            // Guarantee every wreck piece stays comfortably submerged below the surface
            if (wz + asset->boundHeight * piece.scale > pieceWaterZ - 40.0f) {
                continue;
            }

            RE::NiPoint3 rot = WaterSampler::NormalToEulerAngles(normal, clusterYaw + piece.localRotationDeg.z * kDegToRad);
            rot.x += piece.localRotationDeg.x * kDegToRad;
            rot.y += piece.localRotationDeg.y * kDegToRad;

            if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, { wx, wy, wz }, rot, piece.scale)) {
                a_wreck.refs.push_back(handle);
                if (piece.isLootContainer) {
                    if (auto refPtr = handle.get()) {
                        const bool isChest = (piece.category == AssetCategory::WreckChest);
                        PopulateSunkenLoot(refPtr.get(), isChest, rng);
                        const auto cid = refPtr->GetFormID();
                        a_wreck.lootContainerIds.push_back(cid);
                        _lootContainerKeys[cid] = lootKey;
                    }
                }
            }
        }

        if (!a_wreck.refs.empty()) {
            logger::info("Spawned wreck '{}' ({} pieces) at ({:.0f}, {:.0f}, {:.0f}), depth={:.0f}",
                chosen->name, a_wreck.refs.size(), anchorProbe.x, anchorProbe.y, anchorSample.seabedZ, anchorSample.depth);
        }
    }

    void EcosystemManager::UpdateKelpSway(float a_delta, RE::PlayerCharacter* a_player)
    {
        if (_floraTiles.empty() || !a_player) {
            return;
        }
        if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
            return;
        }

        const float dt = std::clamp(a_delta, 0.001f, 0.05f);
        _swayTime += dt;

        const auto playerPos = a_player->GetPosition();
        const RE::NiPoint3 playerTorso{ playerPos.x, playerPos.y, playerPos.z + 55.0f };
        constexpr float maxTileDistSq = 1900.0f * 1900.0f;
        constexpr float partRadius = 95.0f;
        constexpr float partRadiusSq = partRadius * partRadius;

        for (auto& [key, tile] : _floraTiles) {
            if (tile.kelpStalks.empty()) {
                continue;
            }
            const float tdx = tile.center.x - playerPos.x;
            const float tdy = tile.center.y - playerPos.y;
            if ((tdx * tdx + tdy * tdy) > maxTileDistSq) {
                continue;
            }

            for (auto& stalk : tile.kelpStalks) {
                auto refPtr = stalk.handle.get();
                if (!refPtr || refPtr->IsDisabled()) {
                    continue;
                }
                auto* node = refPtr->Get3D();
                if (!node) {
                    continue;
                }

                // Gentle organic underwater current sway
                const float waveX =
                    std::sin(_swayTime * 1.15f + stalk.phase + stalk.pos.x * 0.0035f) * 0.085f +
                    std::sin(_swayTime * 0.52f + stalk.phase * 1.7f) * 0.035f;
                const float waveY =
                    std::cos(_swayTime * 0.92f + stalk.phase + stalk.pos.y * 0.0035f) * 0.065f;

                // Player swim-through parting: gently part kelp away from your body, then float back upright
                float targetBendX = 0.0f;
                float targetBendY = 0.0f;
                if (playerTorso.z >= stalk.pos.z - 25.0f && playerTorso.z <= stalk.pos.z + stalk.height + 40.0f) {
                    const float dx = stalk.pos.x - playerTorso.x;
                    const float dy = stalk.pos.y - playerTorso.y;
                    const float dSq = dx * dx + dy * dy;
                    if (dSq < partRadiusSq) {
                        const float d = std::max(std::sqrt(dSq), 12.0f);
                        const float u = 1.0f - (d / partRadius);
                        const float push = (u * u) * 0.28f; // Soft quadratic parting up to ~15 deg
                        targetBendX = (dx / d) * push;
                        targetBendY = (dy / d) * push;
                    }
                }

                const bool pushing = (targetBendX * targetBendX + targetBendY * targetBendY) >
                                     (stalk.bendX * stalk.bendX + stalk.bendY * stalk.bendY);
                const float blend = std::clamp((pushing ? 4.5f : 2.2f) * dt, 0.0f, 1.0f);
                stalk.bendX += (targetBendX - stalk.bendX) * blend;
                stalk.bendY += (targetBendY - stalk.bendY) * blend;

                // Build orthonormal basis directly from tilted up vector + baseYaw (zero gimbal lock)
                RE::NiPoint3 up{ waveX + stalk.bendX, waveY + stalk.bendY, 1.0f };
                const float uLen = std::sqrt(up.x * up.x + up.y * up.y + up.z * up.z);
                up.x /= uLen;
                up.y /= uLen;
                up.z /= uLen;

                RE::NiPoint3 fwd{ std::sin(stalk.baseYaw), std::cos(stalk.baseYaw), 0.0f };
                RE::NiPoint3 right{
                    fwd.y * up.z - fwd.z * up.y,
                    fwd.z * up.x - fwd.x * up.z,
                    fwd.x * up.y - fwd.y * up.x
                };
                const float rLen = std::sqrt(right.x * right.x + right.y * right.y + right.z * right.z);
                if (rLen > 0.001f) {
                    right.x /= rLen;
                    right.y /= rLen;
                    right.z /= rLen;
                } else {
                    right = { 1.0f, 0.0f, 0.0f };
                }
                fwd = {
                    up.y * right.z - up.z * right.y,
                    up.z * right.x - up.x * right.z,
                    up.x * right.y - up.y * right.x
                };

                RE::NiMatrix3 mat;
                mat.entry[0][0] = right.x; mat.entry[0][1] = fwd.x; mat.entry[0][2] = up.x;
                mat.entry[1][0] = right.y; mat.entry[1][1] = fwd.y; mat.entry[1][2] = up.y;
                mat.entry[2][0] = right.z; mat.entry[2][1] = fwd.z; mat.entry[2][2] = up.z;

                node->local.rotate = mat;
                RE::NiUpdateData updateData{};
                node->Update(updateData);
            }
        }
    }

    void EcosystemManager::DespawnAll()
    {
        for (const auto& [k, tile] : _floraTiles) {
            for (const auto& h : tile.floraRefs) ReferencePool::GetSingleton().QueueDespawn(h);
            for (const auto& h : tile.clutterRefs) ReferencePool::GetSingleton().QueueDespawn(h);
        }
        _floraTiles.clear();
        _activeFloraCount = 0;
        _activeClutterCount = 0;

        for (const auto& [k, wreck] : _wreckTiles) {
            for (const auto& h : wreck.refs) ReferencePool::GetSingleton().QueueDespawn(h);
        }
        _wreckTiles.clear();
        _lootContainerKeys.clear();

        BoidSchoolManager::GetSingleton().DespawnAll();
    }

    RE::BSEventNotifyControl EcosystemManager::ProcessEvent(
        const RE::TESActivateEvent* a_event,
        RE::BSTEventSource<RE::TESActivateEvent>*)
    {
        if (!a_event || !a_event->objectActivated || !a_event->actionRef) {
            return RE::BSEventNotifyControl::kContinue;
        }

        auto* activated = a_event->objectActivated.get();
        auto* activator = a_event->actionRef.get();

        // 1. Check if player caught a boid fish
        if (BoidSchoolManager::GetSingleton().HandleActivate(activated, activator)) {
            return RE::BSEventNotifyControl::kContinue;
        }

        // 2. Check if player opened a sunken wreck loot container
        if (auto* player = RE::PlayerCharacter::GetSingleton(); player && activator == player) {
            const auto it = _lootContainerKeys.find(activated->GetFormID());
            if (it != _lootContainerKeys.end()) {
                LootStore::GetSingleton().MarkLooted(it->second);
            }
        }

        return RE::BSEventNotifyControl::kContinue;
    }
}
