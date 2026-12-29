#pragma once

#include "AssetCatalog.h"

namespace YngolsWake
{
    class EcosystemManager : public RE::BSTEventSink<RE::TESActivateEvent>
    {
    public:
        static EcosystemManager& GetSingleton();

        void Initialize();
        void OnPreLoadGame();
        void OnPostLoadGame();

        // Called every frame from PlayerCharacter::Update hook (main thread).
        void OnFrameUpdate(float a_delta);

        RE::BSEventNotifyControl ProcessEvent(
            const RE::TESActivateEvent* a_event,
            RE::BSTEventSource<RE::TESActivateEvent>*) override;

    private:
        struct TileKey
        {
            std::uint32_t worldFormID = 0;
            std::int32_t x = 0;
            std::int32_t y = 0;

            bool operator==(const TileKey& o) const noexcept
            {
                return worldFormID == o.worldFormID && x == o.x && y == o.y;
            }
        };

        struct TileKeyHash
        {
            std::size_t operator()(const TileKey& k) const noexcept
            {
                std::size_t h = std::hash<std::uint32_t>{}(k.worldFormID);
                h ^= (std::hash<std::int32_t>{}(k.x) + 0x9e3779b9 + (h << 6) + (h >> 2));
                h ^= (std::hash<std::int32_t>{}(k.y) + 0x9e3779b9 + (h << 6) + (h >> 2));
                return h;
            }
        };

        struct KelpStalk
        {
            RE::ObjectRefHandle handle;
            RE::NiPoint3 pos{ 0.0f, 0.0f, 0.0f };
            float height = 220.0f;
            float baseYaw = 0.0f;
            float phase = 0.0f;
            float bendX = 0.0f;
            float bendY = 0.0f;
        };

        struct ActiveTile
        {
            RE::NiPoint3 center{ 0.0f, 0.0f, 0.0f };
            std::vector<RE::ObjectRefHandle> floraRefs;
            std::vector<RE::ObjectRefHandle> clutterRefs;
            std::vector<KelpStalk> kelpStalks;
        };

        struct ActiveWreck
        {
            RE::NiPoint3 center{ 0.0f, 0.0f, 0.0f };
            std::vector<RE::ObjectRefHandle> refs;
            std::vector<RE::FormID> lootContainerIds;
        };

        void RunEcosystemTick();
        void UpdateKelpSway(float a_delta, RE::PlayerCharacter* a_player);
        void UpdateFloraAndClutterTiles(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell, std::uint32_t a_worldId);
        void UpdateWreckTiles(RE::PlayerCharacter* a_player, RE::TESObjectCELL* a_cell, std::uint32_t a_worldId);
        void PopulateFloraTile(const TileKey& a_key, ActiveTile& a_tile, RE::TESObjectCELL* a_cell);
        void PopulateWreckTile(const TileKey& a_key, ActiveWreck& a_wreck, RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_playerPos, float a_minPlayerDist);
        void DespawnAll();

        std::unordered_map<TileKey, ActiveTile, TileKeyHash> _floraTiles;
        std::unordered_map<TileKey, ActiveWreck, TileKeyHash> _wreckTiles;
        std::unordered_map<RE::FormID, std::string> _lootContainerKeys;

        std::size_t _activeFloraCount = 0;
        std::size_t _activeClutterCount = 0;
        std::uint32_t _lastWorldId = 0;
        float _tickAccumulator = 0.0f;
        float _swayTime = 0.0f;
        std::atomic<bool> _tickScheduled{ false };
        bool _initialized = false;
    };
}
