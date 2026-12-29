#include "AssetCatalog.h"
#include "Random.h"
#include "Settings.h"

namespace YngolsWake
{
    namespace
    {
        std::string ToLower(std::string_view a_str)
        {
            std::string out(a_str);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        bool MatchesAny(std::string_view a_haystack, const std::vector<std::string>& a_needles)
        {
            for (const auto& n : a_needles) {
                if (!n.empty() && a_haystack.find(n) != std::string_view::npos) {
                    return true;
                }
            }
            return false;
        }

        bool HasFormType(const std::vector<std::string>& a_types, std::string_view a_tag)
        {
            if (a_types.empty()) {
                return true;
            }
            for (const auto& t : a_types) {
                if (t == a_tag) {
                    return true;
                }
            }
            return false;
        }
    }

    AssetCatalog& AssetCatalog::GetSingleton()
    {
        static AssetCatalog instance;
        return instance;
    }

    const char* AssetCatalog::CategoryName(AssetCategory a_cat)
    {
        switch (a_cat) {
        case AssetCategory::PlantShallow:   return "PlantShallow";
        case AssetCategory::PlantDeep:      return "PlantDeep";
        case AssetCategory::PlantSea:       return "PlantSea";
        case AssetCategory::PlantCave:      return "PlantCave";
        case AssetCategory::PlantKelp:      return "PlantKelp";
        case AssetCategory::ClutterRock:     return "ClutterRock";
        case AssetCategory::ClutterDebris:   return "ClutterDebris";
        case AssetCategory::ClutterGlowing:  return "ClutterGlowing";
        case AssetCategory::HarvestClam:     return "HarvestClam";
        case AssetCategory::HarvestBarnacle: return "HarvestBarnacle";
        case AssetCategory::WreckBoat:       return "WreckBoat";
        case AssetCategory::WreckBarrel:    return "WreckBarrel";
        case AssetCategory::WreckCrate:     return "WreckCrate";
        case AssetCategory::WreckChest:      return "WreckChest";
        case AssetCategory::WreckSatchel:    return "WreckSatchel";
        case AssetCategory::FishCold:        return "FishCold";
        case AssetCategory::FishFreshwater: return "FishFreshwater";
        case AssetCategory::FishCave:       return "FishCave";
        default:                            return "Unknown";
        }
    }

    const char* AssetCatalog::BiomeName(BiomeType a_biome)
    {
        switch (a_biome) {
        case BiomeType::SeaOfGhosts:   return "SeaOfGhosts";
        case BiomeType::TemperateLake: return "TemperateLake";
        case BiomeType::River:         return "River";
        case BiomeType::HotSprings:    return "HotSprings";
        case BiomeType::Subterranean:  return "Subterranean";
        case BiomeType::Generic:       return "Generic";
        default:                       return "Unknown";
        }
    }

    std::optional<AssetCategory> AssetCatalog::ParseCategory(std::string_view a_name)
    {
        const auto lower = ToLower(a_name);
        for (std::size_t i = 0; i < static_cast<std::size_t>(AssetCategory::Count); ++i) {
            const auto cat = static_cast<AssetCategory>(i);
            if (ToLower(CategoryName(cat)) == lower) {
                return cat;
            }
        }
        return std::nullopt;
    }

    std::optional<BiomeType> AssetCatalog::ParseBiome(std::string_view a_name)
    {
        const auto lower = ToLower(a_name);
        if (lower == "seaofghosts" || lower == "sea") return BiomeType::SeaOfGhosts;
        if (lower == "temperatelake" || lower == "lake") return BiomeType::TemperateLake;
        if (lower == "river") return BiomeType::River;
        if (lower == "hotsprings" || lower == "springs") return BiomeType::HotSprings;
        if (lower == "subterranean" || lower == "cave" || lower == "blackreach") return BiomeType::Subterranean;
        if (lower == "generic" || lower == "any") return BiomeType::Generic;
        return std::nullopt;
    }

    RE::TESBoundObject* AssetCatalog::LookupBoundObject(std::string_view a_spec) const
    {
        const auto sep = a_spec.find('|');
        if (sep == std::string_view::npos) {
            return nullptr;
        }
        const std::string plugin(a_spec.substr(0, sep));
        const std::string idStr(a_spec.substr(sep + 1));
        std::uint32_t localId = 0;
        try {
            localId = static_cast<std::uint32_t>(std::stoul(idStr, nullptr, 16));
        } catch (...) {
            return nullptr;
        }

        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            return nullptr;
        }
        auto* form = dh->LookupForm(localId, plugin);
        return form ? form->As<RE::TESBoundObject>() : nullptr;
    }

    void AssetCatalog::Initialize()
    {
        for (auto& pool : _pools) {
            pool.clear();
        }
        _rules.clear();
        _explicitSpecs.clear();
        _prefabs.clear();
        _fishRewardsCold.clear();
        _fishRewardsFresh.clear();

        ResolveFishRewards();
        LoadAssetsConfig();
        LoadPrefabsConfig();
        RunDiscovery();

        const bool logDetails = Settings::GetSingleton().logDiscovery;
        logger::info("=== Yngol's Wake Asset Catalog Summary ===");
        for (std::size_t i = 0; i < static_cast<std::size_t>(AssetCategory::Count); ++i) {
            const auto cat = static_cast<AssetCategory>(i);
            const auto& pool = _pools[i];
            logger::info("  {:16s}: {} forms", CategoryName(cat), pool.size());
            if (logDetails) {
                const std::size_t previewCount = std::min<std::size_t>(pool.size(), 24);
                for (std::size_t j = 0; j < previewCount; ++j) {
                    logger::info("      [0x{:08X}] {} (minZ={:.0f}, h={:.0f})",
                        pool[j].form->GetFormID(),
                        pool[j].modelPath,
                        pool[j].boundMinZ,
                        pool[j].boundHeight);
                }
            }
        }
        logger::info("  Loaded {} wreck prefabs.", _prefabs.size());
    }

    void AssetCatalog::ResolveFishRewards()
    {
        // Verified vanilla Skyrim.esm fish ingredient FormIDs
        constexpr std::array<std::uint32_t, 3> freshIds = {
            0x00106E18, // Histcarp
            0x00106E1A, // River Betty
            0x00106E1C  // Silverside Perch
        };
        constexpr std::array<std::uint32_t, 3> coldIds = {
            0x00106E1B, // Abecean Longfin
            0x00106E19, // Cyrodilic Spadetail
            0x00106E1C  // Silverside Perch
        };

        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            return;
        }
        for (auto id : freshIds) {
            if (auto* f = dh->LookupForm(id, "Skyrim.esm")) {
                if (auto* bo = f->As<RE::TESBoundObject>()) {
                    _fishRewardsFresh.push_back(bo);
                }
            }
        }
        for (auto id : coldIds) {
            if (auto* f = dh->LookupForm(id, "Skyrim.esm")) {
                if (auto* bo = f->As<RE::TESBoundObject>()) {
                    _fishRewardsCold.push_back(bo);
                }
            }
        }
    }

    void AssetCatalog::PopulateDefaultRules()
    {
        auto addRule = [&](AssetCategory cat,
                           std::vector<std::string> types,
                           std::vector<std::string> inc,
                           std::vector<std::string> exc,
                           float minS,
                           float maxS,
                           float zOff,
                           float maxBound,
                           std::size_t maxM) {
            DiscoveryRule r;
            r.category = cat;
            r.formTypes = std::move(types);
            r.include = std::move(inc);
            r.exclude = std::move(exc);
            r.minScale = minS;
            r.maxScale = maxS;
            r.zOffset = zOff;
            r.maxBoundSize = maxBound;
            r.maxMatches = maxM;
            _rules.push_back(std::move(r));
        };

        addRule(AssetCategory::PlantShallow, { "STAT", "FLOR" }, { "kelp", "seaweed", "waterplant", "landscape\\plants\\swordfern", "landscape\\plants\\fern", "plants\\nordicbarnacle", "swampfungal" }, { "basket", "pot", "planter", "vine", "wall", "quest", "giant", "epic", "sun", "flame", "creationclub", "dead", "snow", "burnt", "lod" }, 0.45f, 0.80f, -5.0f, 145.0f, 16);
        addRule(AssetCategory::PlantDeep, { "STAT", "FLOR" }, { "kelp", "seaweed", "waterplant", "plants\\nordicbarnacle", "landscape\\plants\\swordfern", "landscape\\plants\\fern" }, { "basket", "pot", "planter", "vine", "wall", "quest", "giant", "epic", "sun", "flame", "creationclub", "dead", "snow", "burnt", "lod" }, 0.50f, 0.85f, -5.0f, 155.0f, 16);
        addRule(AssetCategory::PlantSea, { "STAT", "FLOR" }, { "kelp", "seaweed", "waterplant", "plants\\nordicbarnacle", "coral", "landscape\\plants\\swordfern" }, { "basket", "pot", "planter", "vine", "wall", "quest", "creationclub", "lod" }, 0.55f, 0.90f, -5.0f, 165.0f, 16);
        addRule(AssetCategory::PlantCave, { "STAT", "FLOR" }, { "glowingmushroom", "blackreachtinymushroom", "plants\\nordicbarnacle", "caveworm" }, { "giant", "epic", "sun", "flame", "large", "lg", "pot", "planter", "lod" }, 0.50f, 0.85f, -4.0f, 130.0f, 14);
        addRule(AssetCategory::PlantKelp, { "STAT", "TREE", "FLOR" }, { "kelp", "seaweed", "waterplant" }, { "basket", "pot", "planter", "wall", "quest", "lod", "creationclub", "plaque" }, 1.25f, 1.85f, -10.0f, 650.0f, 12);

        addRule(AssetCategory::ClutterRock, { "STAT" }, { "rockpiles", "caverockpiles", "caveirockpiles", "riverrock", "rocksmall" }, { "cliff", "rockpilel", "rockpilem", "huge", "large", "mountain", "wall", "snow", "lod" }, 0.30f, 0.60f, -10.0f, 160.0f, 12);
        addRule(AssetCategory::ClutterDebris, { "STAT" }, { "driftwood", "shipplank", "treepineforestlog", "fallenlog", "clam" }, { "firewood", "huge", "large", "snow", "burnt", "lod" }, 0.45f, 0.80f, -5.0f, 190.0f, 14);
        addRule(AssetCategory::ClutterGlowing, { "STAT", "FLOR" }, { "blackreachcrystalpiles", "glowingmushroom", "nirnroot" }, { "large", "lg", "giant", "epic", "sun", "flame", "pot", "planter", "lod" }, 0.45f, 0.80f, -3.0f, 120.0f, 10);

        addRule(AssetCategory::WreckBoat, { "STAT" }, { "rowboat" }, { "shipwreck", "longboat", "anim", "large", "lg", "galley", "lod", "sail", "mast", "dock" }, 0.85f, 0.95f, -8.0f, 420.0f, 8);
        addRule(AssetCategory::WreckBarrel, { "STAT", "CONT" }, { "clutter\\barrel01", "clutter\\barrel02" }, { "large", "dwemer", "snow", "lod", "burning", "explod" }, 0.85f, 0.95f, -4.0f, 130.0f, 8);
        addRule(AssetCategory::WreckCrate, { "STAT", "CONT" }, { "cratesmall" }, { "large", "snow", "lod" }, 0.80f, 0.95f, -4.0f, 140.0f, 8);
        addRule(AssetCategory::WreckChest, { "CONT" }, { "chest01", "chest02", "nordicchest" }, { "display", "merchant", "vendor", "quest", "test", "dwemer" }, 0.85f, 0.95f, -2.0f, 140.0f, 6);
        addRule(AssetCategory::WreckSatchel, { "CONT" }, { "satchel", "knapsack", "strongbox" }, { "merchant", "vendor", "quest", "test" }, 0.90f, 1.00f, -2.0f, 95.0f, 6);

        // Fish (scan ACTI + STAT for animated fish NIFs; works with vanilla + AE Fishing CC!)
        addRule(AssetCategory::FishFreshwater, { "ACTI", "STAT" }, { "critters\\fish\\", "critters\\salmon", "fish\\salmon", "fish\\riverbetty", "fish\\histcarp", "fish\\silverside" }, { "dead", "rack", "mount", "trophy", "plaque", "meat", "spawner" }, 0.85f, 1.15f, 0.0f, 120.0f, 16);
        addRule(AssetCategory::FishCold, { "ACTI", "STAT" }, { "critters\\fish\\", "critters\\salmon", "fish\\cod", "fish\\arctic", "fish\\abecean", "fish\\spadetail" }, { "dead", "rack", "mount", "trophy", "plaque", "meat", "spawner" }, 0.90f, 1.25f, 0.0f, 120.0f, 16);
        addRule(AssetCategory::FishCave, { "ACTI", "STAT" }, { "critters\\fish\\", "fish\\glass", "fish\\vampire", "fish\\cave", "fish\\lyretail" }, { "dead", "rack", "mount", "trophy", "plaque", "meat", "spawner" }, 0.80f, 1.10f, 0.0f, 120.0f, 12);
    }

    void AssetCatalog::LoadAssetsConfig()
    {
        const std::filesystem::path path = "Data/SKSE/Plugins/YngolsWake/assets.json";
        if (!std::filesystem::exists(path)) {
            logger::info("assets.json not found; using built-in discovery rules.");
            PopulateDefaultRules();
            return;
        }

        try {
            std::ifstream in(path);
            nlohmann::json j;
            in >> j;

            if (j.contains("discovery_rules") && j["discovery_rules"].is_array()) {
                for (const auto& item : j["discovery_rules"]) {
                    auto catOpt = ParseCategory(item.value("category", ""));
                    if (!catOpt) continue;

                    DiscoveryRule r;
                    r.category = *catOpt;
                    if (item.contains("form_types") && item["form_types"].is_array()) {
                        for (const auto& t : item["form_types"]) {
                            r.formTypes.push_back(t.get<std::string>());
                        }
                    }
                    if (item.contains("include") && item["include"].is_array()) {
                        for (const auto& s : item["include"]) {
                            r.include.push_back(ToLower(s.get<std::string>()));
                        }
                    }
                    if (item.contains("exclude") && item["exclude"].is_array()) {
                        for (const auto& s : item["exclude"]) {
                            r.exclude.push_back(ToLower(s.get<std::string>()));
                        }
                    }
                    r.minScale = item.value("min_scale", 0.50f);
                    r.maxScale = item.value("max_scale", 0.85f);
                    r.zOffset = item.value("z_offset", 0.0f);
                    r.maxBoundSize = item.value("max_bound_size", 220.0f);
                    r.maxMatches = item.value("max_matches", static_cast<std::size_t>(16));
                    _rules.push_back(std::move(r));
                }
            }

            if (j.contains("explicit_forms") && j["explicit_forms"].is_object()) {
                for (auto& [catKey, arr] : j["explicit_forms"].items()) {
                    auto catOpt = ParseCategory(catKey);
                    if (!catOpt || !arr.is_array()) continue;
                    for (const auto& spec : arr) {
                        if (spec.is_string()) {
                            _explicitSpecs.emplace_back(*catOpt, spec.get<std::string>());
                        }
                    }
                }
            }

            if (_rules.empty() && _explicitSpecs.empty()) {
                PopulateDefaultRules();
            }
        } catch (const std::exception& e) {
            logger::warn("Failed to parse assets.json ({}); falling back to defaults.", e.what());
            PopulateDefaultRules();
        }
    }

    void AssetCatalog::PopulateDefaultPrefabs()
    {
        // 1. Sunken Rowboat & Smuggler's Satchel
        {
            WreckPrefab p;
            p.name = "SunkenRowboat";
            p.allowedBiomes = { BiomeType::SeaOfGhosts, BiomeType::TemperateLake, BiomeType::River, BiomeType::Generic };
            p.minDepth = 260.0f;
            p.maxSlopeDeg = 28.0f;
            p.pieces = {
                { AssetCategory::WreckBoat,    { 0.0f, 0.0f, 0.0f },     { 8.0f, -14.0f, 0.0f },  1.0f, false, true },
                { AssetCategory::WreckBarrel,  { 95.0f, 40.0f, 0.0f },   { 72.0f, 15.0f, 25.0f }, 0.95f, false, true },
                { AssetCategory::WreckCrate,   { -80.0f, 55.0f, 0.0f },  { 12.0f, 8.0f, 40.0f },  0.90f, false, true },
                { AssetCategory::WreckSatchel, { 35.0f, -50.0f, 4.0f },  { 0.0f, 0.0f, 15.0f },   1.0f, true, true },
                { AssetCategory::PlantDeep,    { -60.0f, -45.0f, 0.0f }, { 0.0f, 0.0f, 0.0f },    1.15f, false, true },
                { AssetCategory::PlantDeep,    { 75.0f, -20.0f, 0.0f },  { 0.0f, 0.0f, 90.0f },   1.05f, false, true }
            };
            _prefabs.push_back(std::move(p));
        }

        // 2. Lost Merchant Cargo
        {
            WreckPrefab p;
            p.name = "SunkenCargo";
            p.allowedBiomes = { BiomeType::SeaOfGhosts, BiomeType::TemperateLake, BiomeType::Generic };
            p.minDepth = 300.0f;
            p.maxSlopeDeg = 30.0f;
            p.pieces = {
                { AssetCategory::WreckChest,   { 0.0f, 0.0f, 0.0f },     { 0.0f, 6.0f, 0.0f },    0.95f, true, true },
                { AssetCategory::WreckBarrel,  { 70.0f, 30.0f, 0.0f },   { 82.0f, 0.0f, 50.0f },  1.0f, false, true },
                { AssetCategory::WreckBarrel,  { -65.0f, -25.0f, 0.0f }, { 10.0f, 12.0f, 110.0f },0.95f, false, true },
                { AssetCategory::WreckCrate,   { 20.0f, -75.0f, 0.0f },  { 6.0f, -10.0f, 20.0f }, 0.90f, false, true },
                { AssetCategory::ClutterDebris,{ -50.0f, 65.0f, 0.0f },  { 0.0f, 0.0f, 35.0f },   1.0f, false, true }
            };
            _prefabs.push_back(std::move(p));
        }
    }

    void AssetCatalog::LoadPrefabsConfig()
    {
        const std::filesystem::path path = "Data/SKSE/Plugins/YngolsWake/prefabs.json";
        if (!std::filesystem::exists(path)) {
            PopulateDefaultPrefabs();
            return;
        }

        try {
            std::ifstream in(path);
            nlohmann::json j;
            in >> j;

            if (j.contains("prefabs") && j["prefabs"].is_array()) {
                for (const auto& pj : j["prefabs"]) {
                    WreckPrefab p;
                    p.name = pj.value("name", "UnnamedWreck");
                    p.minDepth = pj.value("min_depth", 280.0f);
                    p.maxSlopeDeg = pj.value("max_slope_deg", 28.0f);

                    if (pj.contains("biomes") && pj["biomes"].is_array()) {
                        for (const auto& bj : pj["biomes"]) {
                            if (auto b = ParseBiome(bj.get<std::string>())) {
                                p.allowedBiomes.push_back(*b);
                            }
                        }
                    }
                    if (p.allowedBiomes.empty()) {
                        p.allowedBiomes.push_back(BiomeType::Generic);
                    }

                    if (pj.contains("pieces") && pj["pieces"].is_array()) {
                        for (const auto& pieceJ : pj["pieces"]) {
                            auto catOpt = ParseCategory(pieceJ.value("category", ""));
                            if (!catOpt) continue;

                            PrefabPiece piece;
                            piece.category = *catOpt;
                            if (pieceJ.contains("offset") && pieceJ["offset"].is_array() && pieceJ["offset"].size() == 3) {
                                piece.localOffset = {
                                    pieceJ["offset"][0].get<float>(),
                                    pieceJ["offset"][1].get<float>(),
                                    pieceJ["offset"][2].get<float>()
                                };
                            }
                            if (pieceJ.contains("rotation_deg") && pieceJ["rotation_deg"].is_array() && pieceJ["rotation_deg"].size() == 3) {
                                piece.localRotationDeg = {
                                    pieceJ["rotation_deg"][0].get<float>(),
                                    pieceJ["rotation_deg"][1].get<float>(),
                                    pieceJ["rotation_deg"][2].get<float>()
                                };
                            }
                            piece.scale = pieceJ.value("scale", 1.0f);
                            piece.isLootContainer = pieceJ.value("is_loot_container", false);
                            piece.snapToSeabed = pieceJ.value("snap_to_seabed", true);
                            p.pieces.push_back(piece);
                        }
                    }

                    if (!p.pieces.empty()) {
                        _prefabs.push_back(std::move(p));
                    }
                }
            }

            if (_prefabs.empty()) {
                PopulateDefaultPrefabs();
            }
        } catch (const std::exception& e) {
            logger::warn("Failed to parse prefabs.json ({}); falling back to defaults.", e.what());
            PopulateDefaultPrefabs();
        }
    }

    void AssetCatalog::RunDiscovery()
    {
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            return;
        }

        // 1. Add explicit FormID entries first (e.g., script-free STAT fish from YngolsWake.esl)
        std::array<bool, static_cast<std::size_t>(AssetCategory::Count)> hasExplicit{};
        for (const auto& [cat, spec] : _explicitSpecs) {
            if (auto* bo = LookupBoundObject(spec)) {
                if (auto* stat = bo->As<RE::TESObjectSTAT>()) {
                    stat->formFlags |= RE::TESObjectSTAT::RecordFlags::kNeverFades;
                }
                AssetEntry entry;
                entry.form = bo;
                if (auto* model = bo->As<RE::TESModel>(); model && model->GetModel()) {
                    entry.modelPath = model->GetModel();
                }
                entry.minScale = 0.85f;
                entry.maxScale = 1.20f;
                _pools[static_cast<std::size_t>(cat)].push_back(std::move(entry));
                hasExplicit[static_cast<std::size_t>(cat)] = true;
            } else {
                logger::debug("Explicit form '{}' not found (optional plugin missing?).", spec);
            }
        }

        auto isFishCategory = [](AssetCategory c) noexcept {
            return c == AssetCategory::FishCold || c == AssetCategory::FishFreshwater || c == AssetCategory::FishCave;
        };

        // 2. Scan loaded forms by model path against discovery rules
        auto tryAddForm = [&](RE::TESBoundObject* bo, std::string_view typeTag, const char* rawModel) {
            if (!bo || !rawModel || rawModel[0] == '\0') {
                return;
            }
            const std::string lowerModel = ToLower(rawModel);
            // Skip markers / invisible collision boxes
            if (lowerModel.find("marker") != std::string::npos || lowerModel.find("dummy") != std::string::npos) {
                return;
            }

            // Compute 3D bounding-box extents from OBND to reject oversized cliffs/trees/galleons
            // AND reject zeroed-out OBND meshes (e.g. CaveIRock* ice sheets with 0,0,0 bounds!)
            const float bx = static_cast<float>(std::abs(bo->boundData.boundMax.x - bo->boundData.boundMin.x));
            const float by = static_cast<float>(std::abs(bo->boundData.boundMax.y - bo->boundData.boundMin.y));
            const float bz = static_cast<float>(std::abs(bo->boundData.boundMax.z - bo->boundData.boundMin.z));
            const float maxExtent = std::max({ bx, by, bz });

            for (const auto& rule : _rules) {
                // Never mix scripted CritterFish ACTIs into fish pools when clean STAT fish are loaded
                if (isFishCategory(rule.category) && hasExplicit[static_cast<std::size_t>(rule.category)]) {
                    continue;
                }
                auto& pool = _pools[static_cast<std::size_t>(rule.category)];
                if (pool.size() >= rule.maxMatches) {
                    continue;
                }
                if (!HasFormType(rule.formTypes, typeTag)) {
                    continue;
                }
                // Reject directional-material (snow/ash-coated) statics across ALL underwater categories
                if (auto* st = bo->As<RE::TESObjectSTAT>();
                    st && (st->data.materialObj != nullptr || st->data.flags.any(RE::TESObjectSTATData::Flag::kConsideredSnow))) {
                    continue;
                }
                if (rule.maxBoundSize > 0.0f) {
                    const bool allowZeroBound = (rule.category == AssetCategory::WreckBoat);
                    if ((!allowZeroBound && maxExtent < 1.0f) || maxExtent > rule.maxBoundSize) {
                        continue;
                    }
                }
                if (!MatchesAny(lowerModel, rule.include)) {
                    continue;
                }
                if (MatchesAny(lowerModel, rule.exclude)) {
                    continue;
                }

                // Avoid duplicate forms AND avoid letting 14 texture variants of one NIF crowd out variety
                const bool dupForm = std::any_of(pool.begin(), pool.end(), [&](const AssetEntry& e) {
                    return e.form == bo;
                });
                if (dupForm) {
                    continue;
                }
                const auto sameModelCount = std::count_if(pool.begin(), pool.end(), [&](const AssetEntry& e) {
                    return ToLower(e.modelPath) == lowerModel;
                });
                if (sameModelCount >= 2) {
                    continue;
                }

                if (auto* stat = bo->As<RE::TESObjectSTAT>()) {
                    // Prevent Skyrim's BSFadeNode distance culling from snapping alpha-tested kelp/plants/fish
                    // in/out right at the edge of underwater fog; let depth fog blend them smoothly instead.
                    stat->formFlags |= RE::TESObjectSTAT::RecordFlags::kNeverFades;
                }

                AssetEntry entry;
                entry.form = bo;
                entry.modelPath = rawModel;
                entry.minScale = rule.minScale;
                entry.maxScale = rule.maxScale;
                entry.zOffset = rule.zOffset;
                entry.boundMinZ = static_cast<float>(bo->boundData.boundMin.z);
                entry.boundHeight = std::max(bz, 40.0f);
                pool.push_back(std::move(entry));
            }
        };

        for (auto* stat : dh->GetFormArray<RE::TESObjectSTAT>()) {
            if (stat) {
                tryAddForm(stat, "STAT", stat->GetModel());
            }
        }
        for (auto* tree : dh->GetFormArray<RE::TESObjectTREE>()) {
            if (tree) {
                tryAddForm(tree, "TREE", tree->GetModel());
            }
        }
        for (auto* flora : dh->GetFormArray<RE::TESFlora>()) {
            if (flora) {
                tryAddForm(flora, "FLOR", flora->GetModel());
            }
        }
        for (auto* acti : dh->GetFormArray<RE::TESObjectACTI>()) {
            if (acti) {
                tryAddForm(acti, "ACTI", acti->GetModel());
            }
        }
        for (auto* cont : dh->GetFormArray<RE::TESObjectCONT>()) {
            if (cont) {
                // Only use empty, generically-named base containers (never "Invisible Chest", "Wylandriah's Satchel", etc.)
                if (cont->numContainerObjects > 0) {
                    continue;
                }
                const char* rawName = cont->GetFullName();
                if (!rawName || rawName[0] == '\0') {
                    continue;
                }
                const std::string lowerName = ToLower(rawName);
                const bool genericName =
                    lowerName == "chest" ||
                    lowerName == "satchel" ||
                    lowerName == "knapsack" ||
                    lowerName == "strongbox" ||
                    lowerName == "barrel" ||
                    lowerName == "crate" ||
                    lowerName == "small crate";
                if (!genericName) {
                    continue;
                }
                tryAddForm(cont, "CONT", cont->GetModel());
            }
        }

        if (!hasExplicit[static_cast<std::size_t>(AssetCategory::FishFreshwater)]) {
            logger::warn("YngolsWake.esl is not enabled! Enable YngolsWake.esl in MO2/Vortex Plugins tab for script-free fish schools.");
        }

        // Cross-populate fallbacks so no category is completely starved on minimal load orders
        auto fallbackIfEmpty = [&](AssetCategory target, AssetCategory source) {
            auto& dst = _pools[static_cast<std::size_t>(target)];
            const auto& src = _pools[static_cast<std::size_t>(source)];
            if (dst.empty() && !src.empty()) {
                dst = src;
            }
        };
        fallbackIfEmpty(AssetCategory::PlantSea, AssetCategory::PlantDeep);
        fallbackIfEmpty(AssetCategory::PlantDeep, AssetCategory::PlantShallow);
        fallbackIfEmpty(AssetCategory::PlantCave, AssetCategory::PlantDeep);
        fallbackIfEmpty(AssetCategory::PlantKelp, AssetCategory::PlantDeep);
        fallbackIfEmpty(AssetCategory::FishCold, AssetCategory::FishFreshwater);
        fallbackIfEmpty(AssetCategory::FishCave, AssetCategory::FishFreshwater);
        fallbackIfEmpty(AssetCategory::FishFreshwater, AssetCategory::FishCold);
    }

    const std::vector<AssetEntry>& AssetCatalog::GetPool(AssetCategory a_cat) const
    {
        return _pools[static_cast<std::size_t>(a_cat)];
    }

    const AssetEntry* AssetCatalog::PickRandom(AssetCategory a_cat, DeterministicRng& a_rng) const
    {
        const auto& pool = GetPool(a_cat);
        if (pool.empty()) {
            return nullptr;
        }
        const int idx = a_rng.RangeInt(0, static_cast<int>(pool.size()) - 1);
        return &pool[static_cast<std::size_t>(idx)];
    }

    RE::TESBoundObject* AssetCatalog::GetDefaultFishReward(BiomeType a_biome, DeterministicRng& a_rng) const
    {
        const auto& list = (a_biome == BiomeType::SeaOfGhosts) ? _fishRewardsCold : _fishRewardsFresh;
        if (!list.empty()) {
            return list[static_cast<std::size_t>(a_rng.RangeInt(0, static_cast<int>(list.size()) - 1))];
        }
        if (!_fishRewardsFresh.empty()) {
            return _fishRewardsFresh[0];
        }
        return nullptr;
    }
}
