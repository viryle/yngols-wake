#pragma once

#include "AssetCatalog.h"

namespace YngolsWake
{
    struct SeabedSample
    {
        bool valid = false;
        float waterZ = 0.0f;
        float seabedZ = 0.0f;
        float landZ = 0.0f;
        float havokZ = 0.0f;
        float depth = 0.0f;
        RE::NiPoint3 normal{ 0.0f, 0.0f, 1.0f };
        bool hitViaHavok = false;
    };

    class WaterSampler
    {
    public:
        static bool GetWaterHeightAt(const RE::NiPoint3& a_pos, RE::TESObjectCELL* a_fallbackCell, float& a_outWaterZ);
        static SeabedSample SampleSeabed(const RE::NiPoint3& a_xyPos, RE::TESObjectCELL* a_fallbackCell, float a_maxDepth = 4000.0f);
        static BiomeType ClassifyBiome(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_pos, float a_depth);
        static bool IsPlayerNearWater(RE::PlayerCharacter* a_player, float a_maxHeightAboveWater = 1800.0f);
        static bool IsPlayerUnderwater(RE::PlayerCharacter* a_player);
        static RE::NiPoint3 NormalToEulerAngles(const RE::NiPoint3& a_normal, float a_yawRad);
    };
}
