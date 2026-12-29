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

    void BoidSchoolManager::Initialize()
    {
        if (_inputRegistered || !Settings::GetSingleton().catchableFish) {
            return;
        }
        if (auto* inputMgr = RE::BSInputDeviceManager::GetSingleton()) {
            inputMgr->AddEventSink(this);
            _inputRegistered = true;
            logger::info("BoidSchoolManager registered Activate input sink for crosshair fish catching.");
        }
    }

    void BoidSchoolManager::ManageSchools(
        RE::PlayerCharacter* a_player,
        std::uint32_t a_worldFormID,
        const std::vector<RE::NiPoint3>& a_coverPoints)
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

        // 2. Spawn new schools out in the underwater fog band (1150..fishSpawnRadius)
        //    and avoid spawning inside the player's close forward view cone so fish never pop in on top of you.
        DeterministicRng rng(DeterministicRng::HashTile(
            a_worldFormID,
            static_cast<std::int32_t>(playerPos.x / 256.0f),
            static_cast<std::int32_t>(playerPos.y / 256.0f),
            static_cast<std::uint32_t>(_spawnCounter++)));

        RE::NiPoint3 camForward{ 0.0f, 1.0f, 0.0f };
        bool hasCamForward = false;
        if (auto* camera = RE::PlayerCamera::GetSingleton(); camera && camera->cameraRoot) {
            const auto& r = camera->cameraRoot->world.rotate;
            const RE::NiPoint3 fwd{ r.entry[0][1], r.entry[1][1], 0.0f };
            const float len = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
            if (len > 0.01f) {
                camForward = { fwd.x / len, fwd.y / len, 0.0f };
                hasCamForward = true;
            }
        }

        const float maxDist = std::max(cfg.fishSpawnRadius, 2000.0f);
        int spawnedThisTick = 0;
        for (int attempt = 0; attempt < 20 && spawnedThisTick < 2 && static_cast<int>(_schools.size()) < cfg.maxSchools; ++attempt) {
            const bool allowCloserBehind = (attempt >= 15);
            const float minDist = allowCloserBehind ? 1050.0f : 1400.0f;

            RE::NiPoint3 candidate{};
            bool pickedCover = false;
            // ~45% of attempts congregate around nearby sunken wrecks or kelp groves (still respecting fog distance)
            if (!a_coverPoints.empty() && rng.Chance(0.45f)) {
                const auto& cp = a_coverPoints[static_cast<std::size_t>(rng.RangeInt(0, static_cast<int>(a_coverPoints.size()) - 1))];
                candidate = {
                    cp.x + rng.Range(-140.0f, 140.0f),
                    cp.y + rng.Range(-140.0f, 140.0f),
                    playerPos.z
                };
                const float cdx = candidate.x - playerPos.x;
                const float cdy = candidate.y - playerPos.y;
                const float cDist = std::sqrt(cdx * cdx + cdy * cdy);
                if (cDist >= minDist && cDist <= maxDist) {
                    bool viewOk = true;
                    if (hasCamForward && cDist > 1.0f) {
                        const float forwardDot = (cdx / cDist) * camForward.x + (cdy / cDist) * camForward.y;
                        if ((allowCloserBehind && forwardDot > -0.15f) || (forwardDot > 0.25f && cDist < 1650.0f)) {
                            viewOk = false;
                        }
                    }
                    pickedCover = viewOk;
                }
            }

            if (!pickedCover) {
                const float angle = rng.Range(0.0f, 2.0f * kPi);
                const float dist = rng.Range(minDist, maxDist);
                const float dirX = std::cos(angle);
                const float dirY = std::sin(angle);

                if (hasCamForward) {
                    const float forwardDot = dirX * camForward.x + dirY * camForward.y;
                    // Never spawn close in front of the player; in front, require deep fog distance (>= 1650u)
                    if (allowCloserBehind && forwardDot > -0.15f) {
                        continue;
                    }
                    if (forwardDot > 0.25f && dist < 1650.0f) {
                        continue;
                    }
                }

                candidate = {
                    playerPos.x + dirX * dist,
                    playerPos.y + dirY * dist,
                    playerPos.z
                };
            }

            // Keep schools spread out from each other
            bool tooClose = false;
            for (const auto& s : _schools) {
                const RE::NiPoint3 d{ s.anchor.x - candidate.x, s.anchor.y - candidate.y, 0.0f };
                if (LengthSq(d) < 380.0f * 380.0f) {
                    tooClose = true;
                    break;
                }
            }
            if (tooClose) {
                continue;
            }

            const auto sample = WaterSampler::SampleSeabed(candidate, cell);
            if (!sample.valid || sample.depth < std::max(cfg.minWaterDepth, 115.0f)) {
                continue;
            }

            const auto biome = WaterSampler::ClassifyBiome(cell, candidate, sample.depth);
            SpawnSchoolAt(candidate, sample.waterZ, sample.seabedZ, biome, rng.NextU64());
            ++spawnedThisTick;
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

        const float fullMinZ = a_seabedZ + 38.0f;
        const float fullMaxZ = std::max(fullMinZ + 20.0f, a_waterZ - 28.0f);
        const float colH = fullMaxZ - fullMinZ;
        const float depth = a_waterZ - a_seabedZ;

        // Depth stratification: nimble shallow fry, mid-water schoolers, and larger slow deep cruisers
        float scaleMult = 1.0f;
        float speedMult = 1.0f;
        float minZ = fullMinZ;
        float maxZ = fullMaxZ;
        int count = rng.RangeInt(cfg.fishPerSchoolMin, cfg.fishPerSchoolMax);

        if (depth >= 260.0f && rng.Chance(0.30f)) {
            // Deep cruisers: larger fish patrolling low near the seabed & wrecks
            scaleMult = 1.28f;
            speedMult = 0.78f;
            maxZ = fullMinZ + colH * 0.45f;
            count = rng.RangeInt(4, 7);
        } else if (depth < 210.0f || rng.Chance(0.28f)) {
            // Shallow / upper-water fry: smaller, quicker darting minnows
            scaleMult = 0.68f;
            speedMult = 1.18f;
            minZ = fullMinZ + colH * 0.45f;
            count = rng.RangeInt(cfg.fishPerSchoolMin + 2, cfg.fishPerSchoolMax + 3);
        }
        if (maxZ < minZ + 20.0f) {
            minZ = fullMinZ;
            maxZ = fullMaxZ;
        }
        const float midZ = 0.5f * (minZ + maxZ);

        FishSchool school;
        school.anchor = { a_anchor.x, a_anchor.y, midZ };
        school.waterZ = a_waterZ;
        school.minZ = minZ;
        school.maxZ = maxZ;
        school.speedMult = speedMult;
        school.biome = a_biome;
        school.fish.reserve(static_cast<std::size_t>(count));

        const float baseHeading = rng.Range(0.0f, 2.0f * kPi);
        const float yawOffset = cfg.fishYawOffsetDeg * kDegToRad;
        // Always block vanilla Havok activation so CritterFish.psc never creates ghost E prompts in empty water;
        // catching is handled directly against live boid positions via crosshair raycast on Activate.
        constexpr bool blockActivation = true;

        for (int i = 0; i < count; ++i) {
            const RE::NiPoint3 spawnPos{
                a_anchor.x + rng.Range(-110.0f, 110.0f),
                a_anchor.y + rng.Range(-110.0f, 110.0f),
                std::clamp(midZ + rng.Range(-35.0f, 35.0f), minZ, maxZ)
            };

            const float h = baseHeading + rng.Range(-0.4f, 0.4f);
            const RE::NiPoint3 vel{
                std::sin(h) * cfg.fishSwimSpeed * speedMult * 0.7f,
                std::cos(h) * cfg.fishSwimSpeed * speedMult * 0.7f,
                rng.Range(-8.0f, 8.0f)
            };

            const float scale = rng.Range(asset->minScale, asset->maxScale) * scaleMult;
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

                // 4. Soft anchor tether so school cruises a wide patrol loop
                const RE::NiPoint3 toAnchor{
                    school.anchor.x - f.pos.x,
                    school.anchor.y - f.pos.y,
                    0.0f
                };
                const float anchorDist = Length(toAnchor);
                if (anchorDist > 420.0f) {
                    const float pull = (anchorDist - 420.0f) * 0.95f;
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
                const float schoolMaxSpeed = maxSpeed * school.speedMult;
                const float schoolMinSpeed = minSpeed * school.speedMult;
                float speedCap = schoolMaxSpeed;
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
                    speedCap = schoolMaxSpeed * 1.45f;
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
                } else if (spd < schoolMinSpeed) {
                    const auto dir = NormalizeSafe(f.vel);
                    f.vel.x = dir.x * schoolMinSpeed;
                    f.vel.y = dir.y * schoolMinSpeed;
                    f.vel.z = dir.z * schoolMinSpeed;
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

                // Move visual 3D directly via NiAVObject (zero Havok stall, immune to CritterFish.psc drift)
                if (auto* node = refPtr->Get3D()) {
                    if (!f.collisionDisabled) {
                        node->SetCollisionLayer(RE::COL_LAYER::kNonCollidable);
                        f.collisionDisabled = true;
                    }
                    node->local.translate = f.pos;
                    node->local.rotate.SetEulerAnglesXYZ(pitch, 0.0f, yaw);
                    RE::NiUpdateData updateData{};
                    node->Update(updateData);
                }
            }
        }
    }

    RE::BSEventNotifyControl BoidSchoolManager::ProcessEvent(
        RE::InputEvent* const* a_event,
        RE::BSTEventSource<RE::InputEvent*>*)
    {
        if (!a_event || !Settings::GetSingleton().catchableFish || _schools.empty()) {
            return RE::BSEventNotifyControl::kContinue;
        }

        auto* ui = RE::UI::GetSingleton();
        if (ui && (ui->GameIsPaused() || ui->IsApplicationMenuOpen() || ui->IsItemMenuOpen())) {
            return RE::BSEventNotifyControl::kContinue;
        }

        auto* userEvents = RE::UserEvents::GetSingleton();
        if (!userEvents) {
            return RE::BSEventNotifyControl::kContinue;
        }

        for (auto* ev = *a_event; ev; ev = ev->next) {
            if (ev->eventType != RE::INPUT_EVENT_TYPE::kButton) {
                continue;
            }
            auto* btn = ev->AsButtonEvent();
            if (!btn || !btn->IsDown()) {
                continue;
            }
            if (btn->QUserEvent() == userEvents->activate) {
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask([this]() {
                        TryCatchFishUnderCrosshair();
                    });
                }
                break;
            }
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    void BoidSchoolManager::TryCatchFishUnderCrosshair()
    {
        if (_schools.empty() || !Settings::GetSingleton().catchableFish) {
            return;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* camera = RE::PlayerCamera::GetSingleton();
        if (!player || !camera || !camera->cameraRoot) {
            return;
        }

        // Only catch when player is in/near water
        if (!WaterSampler::IsPlayerNearWater(player, 260.0f)) {
            return;
        }

        const RE::NiPoint3 camPos = camera->cameraRoot->world.translate;
        const auto& rot = camera->cameraRoot->world.rotate;
        // Skyrim camera forward axis is column 1 (+Y)
        const RE::NiPoint3 camForward = NormalizeSafe({ rot.entry[0][1], rot.entry[1][1], rot.entry[2][1] });

        constexpr float maxCatchDist = 230.0f;
        constexpr float maxCatchDistSq = maxCatchDist * maxCatchDist;
        constexpr float minCosAngle = 0.91f; // ~24 degree cone around crosshair

        FishSchool* bestSchool = nullptr;
        std::size_t bestIndex = 0;
        float bestScore = 1e9f;

        for (auto& school : _schools) {
            for (std::size_t i = 0; i < school.fish.size(); ++i) {
                const auto& f = school.fish[i];
                const RE::NiPoint3 toFish{
                    f.pos.x - camPos.x,
                    f.pos.y - camPos.y,
                    f.pos.z - camPos.z
                };
                const float dSq = LengthSq(toFish);
                if (dSq < 1.0f || dSq > maxCatchDistSq) {
                    continue;
                }
                const float dist = std::sqrt(dSq);
                const float cosAng = (toFish.x * camForward.x + toFish.y * camForward.y + toFish.z * camForward.z) / dist;
                if (cosAng < minCosAngle) {
                    continue;
                }

                // Prefer fish closest to center of crosshair and nearest to player
                const float score = dist * (1.5f - cosAng);
                if (score < bestScore) {
                    bestScore = score;
                    bestSchool = &school;
                    bestIndex = i;
                }
            }
        }

        if (!bestSchool) {
            return;
        }

        const auto caught = bestSchool->fish[bestIndex];
        if (caught.catchReward) {
            player->AddObjectToContainer(caught.catchReward, nullptr, 1, nullptr);
        }

        ReferencePool::GetSingleton().QueueDespawn(caught.handle);
        bestSchool->fish.erase(bestSchool->fish.begin() + static_cast<std::ptrdiff_t>(bestIndex));
    }

    bool BoidSchoolManager::HandleActivate(RE::TESObjectREFR*, RE::TESObjectREFR*)
    {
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
