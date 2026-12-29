#pragma once

namespace YngolsWake
{
    struct Settings
    {
        // [General]
        bool enabled = true;
        bool logDiscovery = true;
        float updateIntervalSec = 0.35f;
        float spawnRadius = 3200.0f;
        float despawnRadius = 4200.0f;
        float minWaterDepth = 110.0f;

        // [Flora]
        bool enableFlora = true;
        float floraTileSize = 640.0f;
        int maxFloraPerTile = 12;
        float floraDensity = 1.0f;
        int maxActiveFlora = 240;

        // [Clutter]
        bool enableClutter = true;
        int maxClutterPerTile = 6;
        float clutterDensity = 1.0f;
        int maxActiveClutter = 110;

        // [Wrecks]
        bool enableWrecks = true;
        float wreckTileSize = 2400.0f;
        float wreckChance = 0.28f;
        float wreckMinDepth = 420.0f;
        int maxActiveWrecks = 6;
        float lootRespawnDays = 10.0f;

        // [Fish]
        bool enableFishSchools = true;
        bool catchableFish = true;
        int maxSchools = 5;
        int fishPerSchoolMin = 6;
        int fishPerSchoolMax = 12;
        float fishSpawnRadius = 2200.0f;
        float fishDespawnRadius = 3200.0f;
        float fishScatterRadius = 200.0f;
        float fishSwimSpeed = 130.0f;
        float fishYawOffsetDeg = 0.0f;

        static Settings& GetSingleton();
        void Load();
    };
}
