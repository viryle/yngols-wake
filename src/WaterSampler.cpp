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

        if (!cell->IsInteriorCell()) {
            // Exterior cells MUST have a valid terrain heightfield sample — never fall back to stray mid-water Havok hits
            if (!hasLandZ) {
                return result;
            }
            // If Havok hit something significantly above or below the terrain floor (docks, floating planes, cliffs), skip this point
            if (hasHavokZ && std::abs(havokZ - landZ) > 35.0f) {
                return result;
            }

            const float finalZ = hasHavokZ ? std::min(landZ, havokZ) : landZ;
            result.valid = true;
            result.waterZ = waterZ;
            result.landZ = landZ;
            result.havokZ = havokZ;
            result.seabedZ = finalZ;
            result.depth = waterZ - finalZ;
            result.normal = hasHavokZ ? havokNormal : landNormal;
            result.hitViaHavok = hasHavokZ;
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
                // Northern coastline & Sea of Ghosts (Solitude coast, Dawnstar, Winterhold, Windhelm northern sea)
                if (a_pos.y > 60000.0f) {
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

        // Also check 4 cardinal offsets at 3600 units so approaching a shoreline pre-populates well before you dive in
        constexpr std::array<std::pair<float, float>, 4> offsets = { {
            { 3600.0f, 0.0f },
            { -3600.0f, 0.0f },
            { 0.0f, 3600.0f },
            { 0.0f, -3600.0f }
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
        // Build a proper orthonormal basis aligned to the seabed normal (clamped to <= 28 deg tilt)
        // and rotated by a_yawRad, then extract exact Skyrim XYZ Euler angles.
        RE::NiPoint3 up = a_normal;
        if (up.z < 0.88f) {
            // Gently clamp steep normals toward +Z so props don't tip over awkwardly
            const float horizLen = std::sqrt(up.x * up.x + up.y * up.y);
            if (horizLen > 0.001f) {
                constexpr float maxSin = 0.47f; // ~28 deg
                constexpr float minCos = 0.8826f;
                up.x = (up.x / horizLen) * maxSin;
                up.y = (up.y / horizLen) * maxSin;
                up.z = minCos;
            } else {
                up = { 0.0f, 0.0f, 1.0f };
            }
        }

        // Desired horizontal forward vector from yaw (Skyrim +Y forward, clockwise yaw)
        RE::NiPoint3 fwd{ std::sin(a_yawRad), std::cos(a_yawRad), 0.0f };
        // Right = fwd x up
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
        // Re-orthogonalize forward = up x right
        fwd = {
            up.y * right.z - up.z * right.y,
            up.z * right.x - up.x * right.z,
            up.x * right.y - up.y * right.x
        };

        RE::NiMatrix3 mat;
        mat.entry[0][0] = right.x; mat.entry[0][1] = fwd.x; mat.entry[0][2] = up.x;
        mat.entry[1][0] = right.y; mat.entry[1][1] = fwd.y; mat.entry[1][2] = up.y;
        mat.entry[2][0] = right.z; mat.entry[2][1] = fwd.z; mat.entry[2][2] = up.z;

        float rx = 0.0f, ry = 0.0f, rz = a_yawRad;
        mat.ToEulerAnglesXYZ(rx, ry, rz);
        return { rx, ry, rz };
    }
}
