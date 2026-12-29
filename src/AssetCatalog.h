#pragma once

namespace YngolsWake
{
    enum class BiomeType : std::uint8_t
    {
        SeaOfGhosts = 0,
        TemperateLake,
        River,
        HotSprings,
        Subterranean,
        Generic
    };

    enum class AssetCategory : std::uint8_t
    {
        PlantShallow = 0,
        PlantDeep,
        PlantSea,
        PlantCave,
        PlantKelp,
        ClutterRock,
        ClutterDebris,
        ClutterGlowing,
        HarvestClam,
        HarvestBarnacle,
        WreckBoat,
        WreckBarrel,
        WreckCrate,
        WreckChest,
        WreckSatchel,
        FishCold,
        FishFreshwater,
        FishCave,
        Count
    };

    struct AssetEntry
    {
        RE::TESBoundObject* form = nullptr;
        std::string modelPath;
        float minScale = 0.85f;
        float maxScale = 1.25f;
        float zOffset = 0.0f;
        float boundMinZ = 0.0f;
        float boundHeight = 60.0f;
        RE::TESBoundObject* catchReward = nullptr; // Used for fish categories
    };

    struct PrefabPiece
    {
        AssetCategory category = AssetCategory::ClutterDebris;
        RE::NiPoint3 localOffset{ 0.0f, 0.0f, 0.0f };
        RE::NiPoint3 localRotationDeg{ 0.0f, 0.0f, 0.0f };
        float scale = 1.0f;
        bool isLootContainer = false;
        bool snapToSeabed = true;
    };

    struct WreckPrefab
    {
        std::string name;
        std::vector<BiomeType> allowedBiomes;
        float minDepth = 420.0f;
        float maxSlopeDeg = 25.0f;
        std::vector<PrefabPiece> pieces;
    };

    class AssetCatalog
    {
    public:
        static AssetCatalog& GetSingleton();

        void Initialize();

        const std::vector<AssetEntry>& GetPool(AssetCategory a_cat) const;
        const AssetEntry* PickRandom(AssetCategory a_cat, class DeterministicRng& a_rng) const;
        const std::vector<WreckPrefab>& GetPrefabs() const { return _prefabs; }
        RE::TESBoundObject* GetDefaultFishReward(BiomeType a_biome, class DeterministicRng& a_rng) const;

        static std::optional<AssetCategory> ParseCategory(std::string_view a_name);
        static std::optional<BiomeType> ParseBiome(std::string_view a_name);
        static const char* CategoryName(AssetCategory a_cat);
        static const char* BiomeName(BiomeType a_biome);

    private:
        struct DiscoveryRule
        {
            AssetCategory category = AssetCategory::PlantShallow;
            std::vector<std::string> formTypes; // "STAT", "FLOR", "ACTI", "CONT"
            std::vector<std::string> include;
            std::vector<std::string> exclude;
            float minScale = 0.50f;
            float maxScale = 0.85f;
            float zOffset = 0.0f;
            float maxBoundSize = 220.0f;
            std::size_t maxMatches = 16;
        };

        void LoadAssetsConfig();
        void LoadPrefabsConfig();
        void PopulateDefaultRules();
        void PopulateDefaultPrefabs();
        void RunDiscovery();
        void ResolveFishRewards();
        RE::TESBoundObject* LookupBoundObject(std::string_view a_spec) const;

        std::array<std::vector<AssetEntry>, static_cast<std::size_t>(AssetCategory::Count)> _pools;
        std::vector<DiscoveryRule> _rules;
        std::vector<std::pair<AssetCategory, std::string>> _explicitSpecs;
        std::vector<WreckPrefab> _prefabs;
        std::vector<RE::TESBoundObject*> _fishRewardsCold;
        std::vector<RE::TESBoundObject*> _fishRewardsFresh;
    };
}
