#include "Settings.h"

namespace YngolsWake
{
    Settings& Settings::GetSingleton()
    {
        static Settings instance;
        return instance;
    }

    void Settings::Load()
    {
        CSimpleIniA ini;
        ini.SetUnicode();

        const std::filesystem::path iniPath = "Data/SKSE/Plugins/YngolsWake.ini";
        if (!std::filesystem::exists(iniPath)) {
            logger::info("YngolsWake.ini not found at '{}'; using built-in defaults.", iniPath.string());
            return;
        }

        if (ini.LoadFile(iniPath.c_str()) < 0) {
            logger::warn("Failed to parse '{}'; using built-in defaults.", iniPath.string());
            return;
        }

        auto getBool = [&](const char* sec, const char* key, bool def) {
            return ini.GetBoolValue(sec, key, def);
        };
        auto getFloat = [&](const char* sec, const char* key, float def) {
            return static_cast<float>(ini.GetDoubleValue(sec, key, def));
        };
        auto getInt = [&](const char* sec, const char* key, int def) {
            return static_cast<int>(ini.GetLongValue(sec, key, def));
        };

        // [General]
        enabled = getBool("General", "bEnabled", enabled);
        logDiscovery = getBool("General", "bLogDiscovery", logDiscovery);
        updateIntervalSec = std::clamp(getFloat("General", "fUpdateIntervalSec", updateIntervalSec), 0.1f, 5.0f);
        spawnRadius = std::clamp(getFloat("General", "fSpawnRadius", spawnRadius), 800.0f, 8000.0f);
        despawnRadius = std::max(spawnRadius + 600.0f, getFloat("General", "fDespawnRadius", despawnRadius));
        minWaterDepth = std::clamp(getFloat("General", "fMinWaterDepth", minWaterDepth), 40.0f, 500.0f);

        // [Flora]
        enableFlora = getBool("Flora", "bEnableFlora", enableFlora);
        floraTileSize = std::clamp(getFloat("Flora", "fFloraTileSize", floraTileSize), 256.0f, 2048.0f);
        maxFloraPerTile = std::clamp(getInt("Flora", "iMaxFloraPerTile", maxFloraPerTile), 0, 48);
        floraDensity = std::clamp(getFloat("Flora", "fFloraDensity", floraDensity), 0.0f, 3.0f);
        maxActiveFlora = std::clamp(getInt("Flora", "iMaxActiveFlora", maxActiveFlora), 0, 6000);

        // [Clutter]
        enableClutter = getBool("Clutter", "bEnableClutter", enableClutter);
        maxClutterPerTile = std::clamp(getInt("Clutter", "iMaxClutterPerTile", maxClutterPerTile), 0, 24);
        clutterDensity = std::clamp(getFloat("Clutter", "fClutterDensity", clutterDensity), 0.0f, 3.0f);
        maxActiveClutter = std::clamp(getInt("Clutter", "iMaxActiveClutter", maxActiveClutter), 0, 1500);

        // [Wrecks]
        enableWrecks = getBool("Wrecks", "bEnableWrecks", enableWrecks);
        wreckTileSize = std::clamp(getFloat("Wrecks", "fWreckTileSize", wreckTileSize), 1024.0f, 8192.0f);
        wreckChance = std::clamp(getFloat("Wrecks", "fWreckChance", wreckChance), 0.0f, 1.0f);
        wreckMinDepth = std::clamp(getFloat("Wrecks", "fWreckMinDepth", wreckMinDepth), 120.0f, 1500.0f);
        maxActiveWrecks = std::clamp(getInt("Wrecks", "iMaxActiveWrecks", maxActiveWrecks), 0, 20);
        lootRespawnDays = std::clamp(getFloat("Wrecks", "fLootRespawnDays", lootRespawnDays), 0.0f, 365.0f);

        // [Fish]
        enableFishSchools = getBool("Fish", "bEnableFishSchools", enableFishSchools);
        catchableFish = getBool("Fish", "bCatchableFish", catchableFish);
        maxSchools = std::clamp(getInt("Fish", "iMaxSchools", maxSchools), 0, 32);
        fishPerSchoolMin = std::clamp(getInt("Fish", "iFishPerSchoolMin", fishPerSchoolMin), 2, 30);
        fishPerSchoolMax = std::clamp(getInt("Fish", "iFishPerSchoolMax", fishPerSchoolMax), fishPerSchoolMin, 40);
        fishSpawnRadius = std::clamp(getFloat("Fish", "fFishSpawnRadius", fishSpawnRadius), 600.0f, 5000.0f);
        fishDespawnRadius = std::max(fishSpawnRadius + 500.0f, getFloat("Fish", "fFishDespawnRadius", fishDespawnRadius));
        fishScatterRadius = std::clamp(getFloat("Fish", "fFishScatterRadius", fishScatterRadius), 80.0f, 800.0f);
        fishSwimSpeed = std::clamp(getFloat("Fish", "fFishSwimSpeed", fishSwimSpeed), 30.0f, 400.0f);
        fishYawOffsetDeg = getFloat("Fish", "fFishYawOffsetDeg", fishYawOffsetDeg);

        logger::info(
            "Loaded YngolsWake.ini: enabled={}, flora={}, clutter={}, wrecks={}, fish={} (catchable={})",
            enabled,
            enableFlora,
            enableClutter,
            enableWrecks,
            enableFishSchools,
            catchableFish);
    }
}
