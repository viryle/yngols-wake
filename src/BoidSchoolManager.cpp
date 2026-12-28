#include "BoidSchoolManager.h"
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

        float LengthSq(const RE::NiPoint3& v) noexcept
        {
            return v.x * v.x + v.y * v.y + v.z * v.z;
        }

        float Length(const RE::NiPoint3& v) noexcept
        {
            return std::sqrt(LengthSq(v));
        }

        RE::NiPoint3 NormalizeSafe(const RE::NiPoint3& v) noexcept
        {
            const float len = Length(v);
            if (len < 0.0001f) {
                return { 0.0f, 1.0f, 0.0f };
            }
            return { v.x / len, v.y / len, v.z / len };
        }

        bool IsArgonian(RE::PlayerCharacter* a_player) noexcept
        {
            if (!a_player) return false;
            if (auto* race = a_player->GetRace()) {
                const auto id = race->GetFormID();
                return id == 0x00013740 || id == 0x0008883A; // Argonian & ArgonianVampire
            }
            return false;
        }
    }

    BoidSchoolManager& BoidSchoolManager::GetSingleton()
    {
        static BoidSchoolManager instance;
        return instance;
    }

    void BoidSchoolManager::ManageSchools(RE::PlayerCharacter* a_player, std::uint32_t a_worldFormID)
    {
        const auto& cfg = Settings::GetSingleton();
        if (!cfg.enableFishSchools || cfg.maxSchools <= 0 || !a_player) {
            return;
        }

        const auto playerPos = a_player->GetPosition();
        const float despawnSq = cfg.fishDespawnRadius * cfg.fishDespawnRadius;

        // 1. Despawn distant or empty schools
        auto it = _schools.begin();
        while (it != _schools.end()) {
            const RE::NiPoint3 diff{ it->anchor.x - playerPos.x, it->anchor.y - playerPos.y, 0.0f };
            if (it->fish.empty() || LengthSq(diff) > despawnSq) {
                for (const auto& f : it->fish) {
                    ReferencePool::GetSingleton().QueueDespawn(f.handle);
                }
                it = _schools.erase(it);
            } else {
                ++it;
            }
        }

        if (static_cast<int>(_schools.size()) >= cfg.maxSchools) {
            return;
        }

        auto* cell = a_player->GetParentCell();
        if (!cell) {
            return;
        }

        // 2. Try a few candidate points in the water around the player to spawn 1 new school per tick
        DeterministicRng rng(DeterministicRng::HashTile(
            a_worldFormID,
            static_cast<std::int32_t>(playerPos.x / 256.0f),
            static_cast<std::int32_t>(playerPos.y / 256.0f),
            static_cast<std::uint32_t>(_spawnCounter++)));

        for (int attempt = 0; attempt < 6; ++attempt) {
            const float angle = rng.Range(0.0f, 2.0f * kPi);
            const float dist = rng.Range(350.0f, cfg.fishSpawnRadius);
            const RE::NiPoint3 candidate{
                playerPos.x + std::cos(angle) * dist,
                playerPos.y + std::sin(angle) * dist,
                playerPos.z
            };

            // Keep schools spread out from each other
            bool tooClose = false;
            for (const auto& s : _schools) {
                const RE::NiPoint3 d{ s.anchor.x - candidate.x, s.anchor.y - candidate.y, 0.0f };
                if (LengthSq(d) < 550.0f * 550.0f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) {
                continue;
            }

            const auto sample = WaterSampler::SampleSeabed(candidate, cell);
            if (!sample.valid || sample.depth < std::max(cfg.minWaterDepth, 130.0f)) {
                continue;
            }

            const auto biome = WaterSampler::ClassifyBiome(cell, candidate, sample.depth);
            SpawnSchoolAt(candidate, sample.waterZ, sample.seabedZ, biome, rng.NextU64());
            break;
        }
    }

    void BoidSchoolManager::SpawnSchoolAt(
        const RE::NiPoint3& a_anchor,
        float a_waterZ,
        float a_seabedZ,
        BiomeType a_biome,
        std::uint64_t a_seed)
    {
        const auto& cfg = Settings::GetSingleton();
        auto& catalog = AssetCatalog::GetSingleton();
        DeterministicRng rng(a_seed);

        AssetCategory fishCat = AssetCategory::FishFreshwater;
        if (a_biome == BiomeType::SeaOfGhosts) {
            fishCat = AssetCategory::FishCold;
        } else if (a_biome == BiomeType::Subterranean) {
            fishCat = AssetCategory::FishCave;
        }

        const auto* asset = catalog.PickRandom(fishCat, rng);
        if (!asset || !asset->form) {
            return;
        }

        const int count = rng.RangeInt(cfg.fishPerSchoolMin, cfg.fishPerSchoolMax);
        const float minZ = a_seabedZ + 38.0f;
        const float maxZ = std::max(minZ + 20.0f, a_waterZ - 28.0f);
        const float midZ = 0.5f * (minZ + maxZ);

        FishSchool school;
        school.anchor = { a_anchor.x, a_anchor.y, midZ };
        school.waterZ = a_waterZ;
        school.minZ = minZ;
        school.maxZ = maxZ;
        school.biome = a_biome;
        school.fish.reserve(static_cast<std::size_t>(count));

        const float baseHeading = rng.Range(0.0f, 2.0f * kPi);
        const float yawOffset = cfg.fishYawOffsetDeg * kDegToRad;
        const bool blockActivation = !cfg.catchableFish;

        for (int i = 0; i < count; ++i) {
            const RE::NiPoint3 spawnPos{
                a_anchor.x + rng.Range(-110.0f, 110.0f),
                a_anchor.y + rng.Range(-110.0f, 110.0f),
                std::clamp(midZ + rng.Range(-35.0f, 35.0f), minZ, maxZ)
            };

            const float h = baseHeading + rng.Range(-0.4f, 0.4f);
            const RE::NiPoint3 vel{
                std::sin(h) * cfg.fishSwimSpeed * 0.7f,
                std::cos(h) * cfg.fishSwimSpeed * 0.7f,
                rng.Range(-8.0f, 8.0f)
            };

            const float scale = rng.Range(asset->minScale, asset->maxScale);
            const RE::NiPoint3 rot{ 0.0f, 0.0f, h + yawOffset };

            auto handle = ReferencePool::GetSingleton().Spawn(asset->form, spawnPos, rot, scale, blockActivation);
            if (!handle) {
                continue;
            }

            RE::FormID refId = 0;
            if (auto refPtr = handle.get()) {
                refId = refPtr->GetFormID();
            }

            FishBoid boid;
            boid.handle = handle;
            boid.refFormID = refId;
            boid.pos = spawnPos;
            boid.vel = vel;
            boid.swimPhase = rng.Range(0.0f, 2.0f * kPi);
            boid.catchReward = asset->catchReward ? asset->catchReward : catalog.GetDefaultFishReward(a_biome, rng);
            school.fish.push_back(boid);
        }

        if (!school.fish.empty()) {
            _schools.push_back(std::move(school));
        }
    }

    void BoidSchoolManager::UpdateBoids(float a_delta, RE::PlayerCharacter* a_player)
    {
        if (_schools.empty() || !a_player) {
            return;
        }

        if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
            return;
        }

        const float dt = std::clamp(a_delta, 0.001f, 0.05f);
        const auto& cfg = Settings::GetSingleton();
        const auto playerPos = a_player->GetPosition();
        const RE::NiPoint3 playerCenter{ playerPos.x, playerPos.y, playerPos.z + 65.0f };

        const float scatterRadius = IsArgonian(a_player) ? (cfg.fishScatterRadius * 0.5f) : cfg.fishScatterRadius;
        const float scatterSq = scatterRadius * scatterRadius;
        const float maxSpeed = cfg.fishSwimSpeed;
        const float minSpeed = cfg.fishSwimSpeed * 0.45f;
        const float yawOffsetRad = cfg.fishYawOffsetDeg * kDegToRad;

        for (auto& school : _schools) {
            const std::size_t n = school.fish.size();
            if (n == 0) continue;

            // Compute school centroid & average velocity
            RE::NiPoint3 centroid{ 0.0f, 0.0f, 0.0f };
            RE::NiPoint3 avgVel{ 0.0f, 0.0f, 0.0f };
            for (const auto& f : school.fish) {
                centroid.x += f.pos.x;
                centroid.y += f.pos.y;
                centroid.z += f.pos.z;
                avgVel.x += f.vel.x;
                avgVel.y += f.vel.y;
                avgVel.z += f.vel.z;
            }
            const float invN = 1.0f / static_cast<float>(n);
            centroid.x *= invN;
            centroid.y *= invN;
            centroid.z *= invN;
            avgVel.x *= invN;
            avgVel.y *= invN;
            avgVel.z *= invN;

            for (std::size_t i = 0; i < n; ++i) {
                auto& f = school.fish[i];
                auto refPtr = f.handle.get();
                if (!refPtr || refPtr->IsDisabled()) {
                    continue;
                }

                RE::NiPoint3 steer{ 0.0f, 0.0f, 0.0f };

                // 1. Cohesion toward school center
                steer.x += (centroid.x - f.pos.x) * 0.65f;
                steer.y += (centroid.y - f.pos.y) * 0.65f;
                steer.z += (centroid.z - f.pos.z) * 0.45f;

                // 2. Alignment with school heading
                steer.x += (avgVel.x - f.vel.x) * 1.25f;
                steer.y += (avgVel.y - f.vel.y) * 1.25f;
                steer.z += (avgVel.z - f.vel.z) * 0.85f;

                // 3. Separation from close neighbors
                constexpr float sepDist = 48.0f;
                constexpr float sepDistSq = sepDist * sepDist;
                for (std::size_t j = 0; j < n; ++j) {
                    if (i == j) continue;
                    const RE::NiPoint3 d{
                        f.pos.x - school.fish[j].pos.x,
                        f.pos.y - school.fish[j].pos.y,
                        f.pos.z - school.fish[j].pos.z
                    };
                    const float dSq = LengthSq(d);
                    if (dSq > 0.01f && dSq < sepDistSq) {
                        const float invD = 1.0f / std::sqrt(dSq);
                        const float push = (sepDist - 1.0f / invD) * 4.8f;
                        steer.x += d.x * invD * push;
                        steer.y += d.y * invD * push;
                        steer.z += d.z * invD * push;
                    }
                }

                // 4. Soft anchor tether so school orbits its home water patch
                const RE::NiPoint3 toAnchor{
                    school.anchor.x - f.pos.x,
                    school.anchor.y - f.pos.y,
                    0.0f
                };
                const float anchorDist = Length(toAnchor);
                if (anchorDist > 260.0f) {
                    const float pull = (anchorDist - 260.0f) * 1.05f;
                    steer.x += (toAnchor.x / anchorDist) * pull;
                    steer.y += (toAnchor.y / anchorDist) * pull;
                }

                // 5. Water column vertical bounds
                if (f.pos.z < school.minZ) {
                    steer.z += (school.minZ - f.pos.z) * 6.5f;
                } else if (f.pos.z > school.maxZ) {
                    steer.z -= (f.pos.z - school.maxZ) * 6.5f;
                }

                // 6. Player scatter impulse (lively but still catchable if you chase)
                float speedCap = maxSpeed;
                const RE::NiPoint3 away{
                    f.pos.x - playerCenter.x,
                    f.pos.y - playerCenter.y,
                    f.pos.z - playerCenter.z
                };
                const float pDistSq = LengthSq(away);
                if (pDistSq > 0.01f && pDistSq < scatterSq) {
                    const float pDist = std::sqrt(pDistSq);
                    const float urgency = 1.0f - (pDist / scatterRadius);
                    const float fleeForce = urgency * 420.0f;
                    steer.x += (away.x / pDist) * fleeForce;
                    steer.y += (away.y / pDist) * fleeForce;
                    steer.z += (away.z / pDist) * fleeForce * 0.35f;
                    speedCap = maxSpeed * 1.45f;
                }

                // Integrate velocity
                f.vel.x += steer.x * dt;
                f.vel.y += steer.y * dt;
                f.vel.z += steer.z * dt;
                f.vel.z *= (1.0f - 1.5f * dt);

                const float spd = Length(f.vel);
                if (spd > speedCap) {
                    const float s = speedCap / spd;
                    f.vel.x *= s;
                    f.vel.y *= s;
                    f.vel.z *= s;
                } else if (spd < minSpeed) {
                    const auto dir = NormalizeSafe(f.vel);
                    f.vel.x = dir.x * minSpeed;
                    f.vel.y = dir.y * minSpeed;
                    f.vel.z = dir.z * minSpeed;
                }

                // Integrate position and hard-clamp Z inside water column
                f.pos.x += f.vel.x * dt;
                f.pos.y += f.vel.y * dt;
                f.pos.z = std::clamp(f.pos.z + f.vel.z * dt, school.minZ - 8.0f, school.maxZ + 6.0f);

                // Procedural swim tail-wiggle oscillation scaled by speed
                const float speedRatio = std::clamp(spd / std::max(maxSpeed, 1.0f), 0.3f, 2.0f);
                f.swimPhase += dt * (5.5f + speedRatio * 4.5f);
                const float wiggle = std::sin(f.swimPhase) * (0.12f + 0.04f * speedRatio);

                // Orientation: Skyrim +Y forward -> yaw = atan2(vx, vy)
                const float horizSpeed = std::sqrt(f.vel.x * f.vel.x + f.vel.y * f.vel.y);
                const float yaw = std::atan2(f.vel.x, f.vel.y) + yawOffsetRad + wiggle;
                const float pitch = std::clamp(-std::atan2(f.vel.z, std::max(horizSpeed, 1.0f)), -0.45f, 0.45f);

                // Update form data (cheap) + direct NiAVObject transform (zero Havok stall)
                refPtr->SetPosition(f.pos);
                refPtr->SetAngle({ pitch, 0.0f, yaw });

                if (auto* node = refPtr->Get3D()) {
                    node->local.translate = f.pos;
                    node->local.rotate.SetEulerAnglesXYZ(pitch, 0.0f, yaw);
                    RE::NiUpdateData updateData{};
                    node->Update(updateData);
                }
            }
        }

        // Round-robin Havok activation hitbox sync for nearby fish (max 2 per frame = zero lag spikes)
        if (cfg.catchableFish) {
            constexpr float syncRadiusSq = 480.0f * 480.0f;
            std::vector<RE::TESObjectREFR*> nearbyRefs;
            nearbyRefs.reserve(24);
            for (const auto& school : _schools) {
                for (const auto& f : school.fish) {
                    const RE::NiPoint3 d{ f.pos.x - playerCenter.x, f.pos.y - playerCenter.y, f.pos.z - playerCenter.z };
                    if (LengthSq(d) <= syncRadiusSq) {
                        if (auto refPtr = f.handle.get(); refPtr && !refPtr->IsDisabled() && refPtr->Is3DLoaded()) {
                            nearbyRefs.push_back(refPtr.get());
                        }
                    }
                }
            }

            if (!nearbyRefs.empty()) {
                const std::size_t budget = std::min<std::size_t>(2, nearbyRefs.size());
                for (std::size_t k = 0; k < budget; ++k) {
                    const std::size_t idx = (_havokSyncCursor++) % nearbyRefs.size();
                    nearbyRefs[idx]->MoveHavok(false);
                }
            }
        }
    }

    bool BoidSchoolManager::HandleActivate(RE::TESObjectREFR* a_activated, RE::TESObjectREFR* a_activator)
    {
        if (!a_activated || !a_activator || !Settings::GetSingleton().catchableFish) {
            return false;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || a_activator != player) {
            return false;
        }

        const auto targetId = a_activated->GetFormID();
        for (auto& school : _schools) {
            for (auto it = school.fish.begin(); it != school.fish.end(); ++it) {
                if (it->refFormID == targetId) {
                    if (it->catchReward) {
                        player->AddObjectToContainer(it->catchReward, nullptr, 1, nullptr);
                    }
                    ReferencePool::GetSingleton().QueueDespawn(it->handle);
                    school.fish.erase(it);
                    return true;
                }
            }
        }
        return false;
    }

    void BoidSchoolManager::DespawnAll()
    {
        for (const auto& school : _schools) {
            for (const auto& f : school.fish) {
                ReferencePool::GetSingleton().QueueDespawn(f.handle);
            }
        }
        _schools.clear();
    }

    void BoidSchoolManager::ResetTracking()
    {
        _schools.clear();
    }
}
