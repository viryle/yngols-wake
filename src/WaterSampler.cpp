#include "WaterSampler.h"

namespace YngolsWake
{
    namespace
    {
        bool IsValidWaterHeight(float a_z) noexcept
        {
            return std::isfinite(a_z) && a_z > -100000.0f && a_z < 100000.0f;
        }

        std::string ToLowerStr(std::string_view a_s)
        {
            std::string out(a_s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }
    }

    bool WaterSampler::GetWaterHeightAt(const RE::NiPoint3& a_pos, RE::TESObjectCELL* a_fallbackCell, float& a_outWaterZ)
    {
        RE::TESObjectCELL* cell = a_fallbackCell;
        if (auto* tes = RE::TES::GetSingleton()) {
            if (auto* posCell = tes->GetCell(a_pos)) {
                cell = posCell;
            }
        }

        if (!cell) {
            return false;
        }

        float wh = 0.0f;
        if (cell->GetWaterHeight(a_pos, wh) && IsValidWaterHeight(wh)) {
            a_outWaterZ = wh;
            return true;
        }

        if (!cell->IsInteriorCell()) {
            wh = cell->GetExteriorWaterHeight();
            if (IsValidWaterHeight(wh)) {
                a_outWaterZ = wh;
                return true;
            }
        }

        return false;
    }

    SeabedSample WaterSampler::SampleSeabed(const RE::NiPoint3& a_xyPos, RE::TESObjectCELL* a_fallbackCell, float a_maxDepth)
    {
        SeabedSample result;

        float waterZ = 0.0f;
        if (!GetWaterHeightAt(a_xyPos, a_fallbackCell, waterZ)) {
            return result;
        }

        RE::TESObjectCELL* cell = a_fallbackCell;
        auto* tes = RE::TES::GetSingleton();
        if (tes) {
            if (auto* posCell = tes->GetCell(a_xyPos)) {
                cell = posCell;
            }
        }
        if (!cell) {
            return result;
        }

        float landZ = 0.0f;
        bool hasLandZ = false;
        RE::NiPoint3 landNormal{ 0.0f, 0.0f, 1.0f };

        if (!cell->IsInteriorCell() && tes) {
            hasLandZ = tes->GetLandHeight(a_xyPos, landZ);
            if (hasLandZ && landZ >= waterZ - 20.0f) {
                return result;
            }

            if (hasLandZ) {
                float zX = landZ;
                float zY = landZ;
                constexpr float eps = 24.0f;
                if (tes->GetLandHeight({ a_xyPos.x + eps, a_xyPos.y, landZ }, zX) &&
                    tes->GetLandHeight({ a_xyPos.x, a_xyPos.y + eps, landZ }, zY)) {
                    const float dzdx = (zX - landZ) / eps;
                    const float dzdy = (zY - landZ) / eps;
                    landNormal = { -dzdx, -dzdy, 1.0f };
                    const float len = std::sqrt(landNormal.x * landNormal.x + landNormal.y * landNormal.y + landNormal.z * landNormal.z);
                    if (len > 0.001f) {
                        landNormal.x /= len;
                        landNormal.y /= len;
                        landNormal.z /= len;
                    }
                }
            }
        }

        // Also fire downward Havok raycast (required for interiors, and cross-checks exterior seabed floor)
        float havokZ = 0.0f;
        bool hasHavokZ = false;
        RE::NiPoint3 havokNormal{ 0.0f, 0.0f, 1.0f };

        if (auto* bhkWorld = cell->GetbhkWorld()) {
            const float scale = RE::bhkWorld::GetWorldScale();
            const float startZ = waterZ - 12.0f;
            const float endZ = waterZ - a_maxDepth;

            RE::bhkPickData pick;
            pick.rayInput.from = RE::hkVector4(a_xyPos.x * scale, a_xyPos.y * scale, startZ * scale, 0.0f);
            pick.rayInput.to = RE::hkVector4(a_xyPos.x * scale, a_xyPos.y * scale, endZ * scale, 0.0f);
            pick.rayInput.enableShapeCollectionFilter = false;
            pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kLOS);

            bool hit = false;
            {
                RE::BSReadLockGuard lock(bhkWorld->worldLock);
                hit = bhkWorld->PickObject(pick) && pick.rayOutput.HasHit();
            }

            if (hit) {
                const float hitZ = startZ + (endZ - startZ) * pick.rayOutput.hitFraction;
                if (hitZ < waterZ - 20.0f) {
                    float n[4]{ 0.0f, 0.0f, 1.0f, 0.0f };
                    _mm_storeu_ps(n, pick.rayOutput.normal.quad);
                    RE::NiPoint3 normal{ n[0], n[1], n[2] };
                    const float len = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
                    if (len > 0.001f) {
                        normal.x /= len;
                        normal.y /= len;
                        normal.z /= len;
                    } else {
                        normal = { 0.0f, 0.0f, 1.0f };
                    }
                    if (normal.z < 0.0f) {
                        normal = { -normal.x, -normal.y, -normal.z };
                    }
                    havokZ = hitZ;
                    havokNormal = normal;
                    hasHavokZ = true;
                }
            }
        }

        if (hasLandZ && hasHavokZ) {
            // If Havok hits lower than or within 15u of terrain, trust Havok; otherwise trust terrain heightfield
            const bool useHavok = (havokZ <= landZ + 15.0f);
            result.valid = true;
            result.waterZ = waterZ;
            result.landZ = landZ;
            result.havokZ = havokZ;
            result.seabedZ = useHavok ? havokZ : landZ;
            result.depth = waterZ - result.seabedZ;
            result.normal = useHavok ? havokNormal : landNormal;
            result.hitViaHavok = useHavok;
            return result;
        }

        if (hasLandZ) {
            result.valid = true;
            result.waterZ = waterZ;
            result.landZ = landZ;
            result.seabedZ = landZ;
            result.depth = waterZ - landZ;
            result.normal = landNormal;
            result.hitViaHavok = false;
            return result;
        }

        if (hasHavokZ) {
            result.valid = true;
            result.waterZ = waterZ;
            result.havokZ = havokZ;
            result.seabedZ = havokZ;
            result.depth = waterZ - havokZ;
            result.normal = havokNormal;
            result.hitViaHavok = true;
            return result;
        }

        return result;
    }

    BiomeType WaterSampler::ClassifyBiome(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_pos, float a_depth)
    {
        if (!a_cell) {
            return BiomeType::Generic;
        }

        if (a_cell->IsInteriorCell()) {
            return BiomeType::Subterranean;
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (auto* ws = player ? player->GetWorldspace() : nullptr) {
            const char* wsName = ws->GetFullName();
            if (wsName) {
                const auto lower = ToLowerStr(wsName);
                if (lower.find("blackreach") != std::string::npos || lower.find("soul cairn") != std::string::npos) {
                    return BiomeType::Subterranean;
                }
                if (lower.find("solstheim") != std::string::npos) {
                    return (a_depth > 260.0f) ? BiomeType::SeaOfGhosts : BiomeType::River;
                }
            }

            // Tamriel coordinate heuristics (works reliably across all localizations)
            if (ws->GetFormID() == 0x0000003C) {
                // Northern coastline & Sea of Ghosts
                if (a_pos.y > 72000.0f) {
                    return BiomeType::SeaOfGhosts;
                }
                // Eastmarch geothermal volcanic springs
                if (a_pos.x > 38000.0f && a_pos.x < 135000.0f && a_pos.y > -48000.0f && a_pos.y < 32000.0f) {
                    return BiomeType::HotSprings;
                }
            }
        }

        return (a_depth > 300.0f) ? BiomeType::TemperateLake : BiomeType::River;
    }

    bool WaterSampler::IsPlayerNearWater(RE::PlayerCharacter* a_player, float a_maxHeightAboveWater)
    {
        if (!a_player) {
            return false;
        }
        auto* cell = a_player->GetParentCell();
        if (!cell) {
            return false;
        }

        float waterZ = 0.0f;
        const auto pos = a_player->GetPosition();
        if (GetWaterHeightAt(pos, cell, waterZ)) {
            if (pos.z <= waterZ + a_maxHeightAboveWater) {
                return true;
            }
        }

        // Also check 4 cardinal offsets at 1400 units so approaching a shoreline starts populating smoothly
        constexpr std::array<std::pair<float, float>, 4> offsets = { {
            { 1400.0f, 0.0f },
            { -1400.0f, 0.0f },
            { 0.0f, 1400.0f },
            { 0.0f, -1400.0f }
        } };
        for (const auto& [dx, dy] : offsets) {
            RE::NiPoint3 probe{ pos.x + dx, pos.y + dy, pos.z };
            if (GetWaterHeightAt(probe, cell, waterZ) && pos.z <= waterZ + a_maxHeightAboveWater) {
                return true;
            }
        }

        return false;
    }

    bool WaterSampler::IsPlayerUnderwater(RE::PlayerCharacter* a_player)
    {
        if (!a_player) {
            return false;
        }
        auto* cell = a_player->GetParentCell();
        if (!cell) {
            return false;
        }
        float waterZ = 0.0f;
        const auto pos = a_player->GetPosition();
        if (!GetWaterHeightAt(pos, cell, waterZ)) {
            return false;
        }
        // Player eyes are ~110 units above feet
        return (pos.z + 95.0f) < waterZ;
    }

    RE::NiPoint3 WaterSampler::NormalToEulerAngles(const RE::NiPoint3& a_normal, float a_yawRad)
    {
        // Tilt object gently to follow seabed slope while preserving yaw
        const float pitch = std::asin(std::clamp(-a_normal.y, -0.7f, 0.7f));
        const float roll = std::asin(std::clamp(a_normal.x, -0.7f, 0.7f));
        return { pitch, roll, a_yawRad };
    }
}
