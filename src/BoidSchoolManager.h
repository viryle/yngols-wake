#pragma once

#include "AssetCatalog.h"

namespace YngolsWake
{
    class BoidSchoolManager
    {
    public:
        static BoidSchoolManager& GetSingleton();

        // Spawns new fish schools around valid underwater points and despawns distant ones. Main thread only.
        void ManageSchools(RE::PlayerCharacter* a_player, std::uint32_t a_worldFormID);

        // Per-frame 3D boids steering update. Main thread only.
        void UpdateBoids(float a_delta, RE::PlayerCharacter* a_player);

        // Handles player activating a boid fish when bCatchableFish is enabled. Returns true if handled.
        bool HandleActivate(RE::TESObjectREFR* a_activated, RE::TESObjectREFR* a_activator);

        void DespawnAll();
        void ResetTracking();

        std::size_t ActiveSchoolCount() const { return _schools.size(); }

    private:
        struct FishBoid
        {
            RE::ObjectRefHandle handle;
            RE::FormID refFormID = 0;
            RE::NiPoint3 pos{ 0.0f, 0.0f, 0.0f };
            RE::NiPoint3 vel{ 40.0f, 0.0f, 0.0f };
            float swimPhase = 0.0f;
            RE::TESBoundObject* catchReward = nullptr;
        };

        struct FishSchool
        {
            RE::NiPoint3 anchor{ 0.0f, 0.0f, 0.0f };
            float waterZ = 0.0f;
            float minZ = 0.0f;
            float maxZ = 0.0f;
            BiomeType biome = BiomeType::Generic;
            std::vector<FishBoid> fish;
        };

        void SpawnSchoolAt(
            const RE::NiPoint3& a_anchor,
            float a_waterZ,
            float a_seabedZ,
            BiomeType a_biome,
            std::uint64_t a_seed);

        std::vector<FishSchool> _schools;
        std::uint64_t _spawnCounter = 1;
        std::size_t _havokSyncCursor = 0;
    };
}
