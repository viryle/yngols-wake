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

        // Smooth per-frame 3D boids update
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
        BoidSchoolManager::GetSingleton().ManageSchools(player, worldId);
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

        // 2. Populate at most 1 new tile per tick within spawnRadius (prevents frame hitching)
        const std::int32_t centerTX = static_cast<std::int32_t>(std::floor(playerPos.x / tileSize));
        const std::int32_t centerTY = static_cast<std::int32_t>(std::floor(playerPos.y / tileSize));
        const std::int32_t radiusTiles = static_cast<std::int32_t>(std::ceil(cfg.spawnRadius / tileSize));
        const float spawnSq = cfg.spawnRadius * cfg.spawnRadius;

        int spawnedTilesThisTick = 0;
        for (std::int32_t dy = -radiusTiles; dy <= radiusTiles && spawnedTilesThisTick < 1; ++dy) {
            for (std::int32_t dx = -radiusTiles; dx <= radiusTiles && spawnedTilesThisTick < 1; ++dx) {
                const TileKey key{ a_worldId, centerTX + dx, centerTY + dy };
                if (_floraTiles.contains(key)) {
                    continue;
                }

                const float cx = (static_cast<float>(key.x) + 0.5f) * tileSize;
                const float cy = (static_cast<float>(key.y) + 0.5f) * tileSize;
                const float distSq = (cx - playerPos.x) * (cx - playerPos.x) + (cy - playerPos.y) * (cy - playerPos.y);
                if (distSq > spawnSq) {
                    continue;
                }

                ActiveTile tile;
                tile.center = { cx, cy, playerPos.z };
                PopulateFloraTile(key, tile, a_cell);
                _floraTiles.emplace(key, std::move(tile));
                ++spawnedTilesThisTick;
            }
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

        // Flora pass
        if (cfg.enableFlora && static_cast<int>(_activeFloraCount) < cfg.maxActiveFlora) {
            const int targetFlora = static_cast<int>(std::round(cfg.maxFloraPerTile * cfg.floraDensity));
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

                const RE::NiPoint3 pos{ probe.x, probe.y, sample.seabedZ + asset->zOffset };
                const float scale = rng.Range(asset->minScale, asset->maxScale);
                if (pos.z + asset->boundHeight * scale > sample.waterZ - 24.0f) {
                    continue; // Never poke out above the water surface
                }
                const RE::NiPoint3 rot = WaterSampler::NormalToEulerAngles(sample.normal, rng.Range(0.0f, 2.0f * kPi));

                if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, pos, rot, scale)) {
                    a_tile.floraRefs.push_back(handle);
                    ++_activeFloraCount;

                    static int loggedSpawns = 0;
                    if (loggedSpawns < 8) {
                        ++loggedSpawns;
                        float refZ = pos.z;
                        float nodeZ = 0.0f;
                        if (auto r = handle.get()) {
                            refZ = r->GetPosition().z;
                            if (auto* n = r->Get3D()) {
                                nodeZ = n->world.translate.z;
                            }
                        }
                        const auto* p = RE::PlayerCharacter::GetSingleton();
                        const float playerZ = p ? p->GetPosition().z : 0.0f;
                        logger::info(
                            "FloraSpawn #{}: playerZ={:.1f} waterZ={:.1f} landZ={:.1f} havokZ={:.1f} usedHavok={} spawnZ={:.1f} refZ={:.1f} nodeZ={:.1f} model={}",
                            loggedSpawns,
                            playerZ,
                            sample.waterZ,
                            sample.landZ,
                            sample.havokZ,
                            sample.hitViaHavok,
                            pos.z,
                            refZ,
                            nodeZ,
                            asset->modelPath);
                    }
                }
            }
        }

        // Seabed clutter pass
        if (cfg.enableClutter && static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter) {
            const int targetClutter = static_cast<int>(std::round(cfg.maxClutterPerTile * cfg.clutterDensity));
            for (int i = 0; i < targetClutter && static_cast<int>(_activeClutterCount) < cfg.maxActiveClutter; ++i) {
                const RE::NiPoint3 probe{
                    baseX + rng.Range(32.0f, tileSize - 32.0f),
                    baseY + rng.Range(32.0f, tileSize - 32.0f),
                    a_tile.center.z
                };
                const auto sample = WaterSampler::SampleSeabed(probe, a_cell);
                if (!sample.valid || sample.depth < cfg.minWaterDepth || sample.normal.z < 0.65f) {
                    continue;
                }

                const auto biome = WaterSampler::ClassifyBiome(a_cell, probe, sample.depth);
                AssetCategory cat = rng.Chance(0.55f) ? AssetCategory::ClutterRock : AssetCategory::ClutterDebris;
                if (biome == BiomeType::Subterranean || biome == BiomeType::HotSprings) {
                    if (rng.Chance(0.5f)) {
                        cat = AssetCategory::ClutterGlowing;
                    }
                }

                const auto* asset = catalog.PickRandom(cat, rng);
                if (!asset || !asset->form) {
                    continue;
                }

                const RE::NiPoint3 pos{ probe.x, probe.y, sample.seabedZ + asset->zOffset };
                const float scale = rng.Range(asset->minScale, asset->maxScale);
                if (pos.z + asset->boundHeight * scale > sample.waterZ - 28.0f) {
                    continue; // Keep seabed clutter fully submerged
                }
                const RE::NiPoint3 rot = WaterSampler::NormalToEulerAngles(sample.normal, rng.Range(0.0f, 2.0f * kPi));

                if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, pos, rot, scale)) {
                    a_tile.clutterRefs.push_back(handle);
                    ++_activeClutterCount;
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

        // 2. Check nearby wreck tiles (at most 1 new wreck per tick)
        const std::int32_t centerTX = static_cast<std::int32_t>(std::floor(playerPos.x / tileSize));
        const std::int32_t centerTY = static_cast<std::int32_t>(std::floor(playerPos.y / tileSize));

        for (std::int32_t dy = -1; dy <= 1; ++dy) {
            for (std::int32_t dx = -1; dx <= 1; ++dx) {
                const TileKey key{ a_worldId, centerTX + dx, centerTY + dy };
                if (_wreckTiles.contains(key)) {
                    continue;
                }

                ActiveWreck wreck;
                wreck.center = {
                    (static_cast<float>(key.x) + 0.5f) * tileSize,
                    (static_cast<float>(key.y) + 0.5f) * tileSize,
                    playerPos.z
                };
                PopulateWreckTile(key, wreck, a_cell);
                const bool spawnedAny = !wreck.refs.empty();
                _wreckTiles.emplace(key, std::move(wreck));
                if (spawnedAny) {
                    return;
                }
            }
        }
    }

    void EcosystemManager::PopulateWreckTile(const TileKey& a_key, ActiveWreck& a_wreck, RE::TESObjectCELL* a_cell)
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
        const RE::NiPoint3 anchorProbe{
            static_cast<float>(a_key.x) * tileSize + rng.Range(tileSize * 0.2f, tileSize * 0.8f),
            static_cast<float>(a_key.y) * tileSize + rng.Range(tileSize * 0.2f, tileSize * 0.8f),
            a_wreck.center.z
        };

        const auto anchorSample = WaterSampler::SampleSeabed(anchorProbe, a_cell);
        if (!anchorSample.valid || anchorSample.depth < cfg.wreckMinDepth) {
            return;
        }

        // Verify a 5-point deep-water footprint so wrecks never spawn near shallow shorelines
        constexpr std::array<std::pair<float, float>, 4> perimeter = { {
            { 180.0f, 0.0f },
            { -180.0f, 0.0f },
            { 0.0f, 180.0f },
            { 0.0f, -180.0f }
        } };
        float minFootprintDepth = anchorSample.depth;
        for (const auto& [ox, oy] : perimeter) {
            const auto s = WaterSampler::SampleSeabed({ anchorProbe.x + ox, anchorProbe.y + oy, anchorProbe.z }, a_cell);
            if (!s.valid || s.depth < cfg.wreckMinDepth * 0.85f) {
                return;
            }
            minFootprintDepth = std::min(minFootprintDepth, s.depth);
        }

        const auto biome = WaterSampler::ClassifyBiome(a_cell, anchorProbe, minFootprintDepth);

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
            if (wz + asset->boundHeight * piece.scale > pieceWaterZ - 90.0f) {
                continue;
            }

            RE::NiPoint3 rot = WaterSampler::NormalToEulerAngles(normal, clusterYaw + piece.localRotationDeg.z * kDegToRad);
            rot.x += piece.localRotationDeg.x * kDegToRad;
            rot.y += piece.localRotationDeg.y * kDegToRad;

            if (auto handle = ReferencePool::GetSingleton().Spawn(asset->form, { wx, wy, wz }, rot, piece.scale)) {
                a_wreck.refs.push_back(handle);
                if (piece.isLootContainer) {
                    if (auto refPtr = handle.get()) {
                        const auto cid = refPtr->GetFormID();
                        a_wreck.lootContainerIds.push_back(cid);
                        _lootContainerKeys[cid] = lootKey;
                    }
                }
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
