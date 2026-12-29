#pragma once

namespace YngolsWake
{
    struct Settings
    {
        // [General]
        bool enabled = true;
        bool logDiscovery = true;
        float updateIntervalSec = 0.12f;
        float spawnRadius = 3200.0f;
        float despawnRadius = 3700.0f;
        float minWaterDepth = 75.0f;

        // [Flora]
        bool enableFlora = true;
        float floraTileSize = 520.0f;
        int maxFloraPerTile = 12;
        float floraDensity = 1.0f;
        int maxActiveFlora = 2600;

        // [Clutter]
        bool enableClutter = true;
        int maxClutterPerTile = 4;
        float clutterDensity = 1.0f;
        int maxActiveClutter = 600;

        // [Wrecks]
        bool enableWrecks = true;
        float wreckTileSize = 2000.0f;
        float wreckChance = 0.38f;
        float wreckMinDepth = 165.0f;
        int maxActiveWrecks = 10;
        float lootRespawnDays = 10.0f;

        // [Fish]
        bool enableFishSchools = true;
        bool catchableFish = false;
        int maxSchools = 16;
        int fishPerSchoolMin = 8;
        int fishPerSchoolMax = 16;
        float fishSpawnRadius = 2300.0f;
        float fishDespawnRadius = 3000.0f;
        float fishScatterRadius = 200.0f;
        float fishSwimSpeed = 130.0f;
        float fishYawOffsetDeg = 0.0f;

        static Settings& GetSingleton();
        void Load();
    };
}
