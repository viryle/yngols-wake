# Yngol's Wake — Dynamic Underwater Life for Skyrim SE / AE

**Yngol's Wake** is a zero-conflict, pure-SKSE (CommonLibSSE-NG) dynamic underwater ecosystem mod for **The Elder Scrolls V: Skyrim (SE 1.5.97 / AE 1.6+ / VR)**.

No `.esp` slot. No worldspace cell edits. No patches required for water or landscape overhauls.

## Features
- **Deterministic Seabed Flora & Clutter:** Uses Havok seabed raycasting (`bhkWorld::PickObject`) and spatial-tile hashing so every lakebed, river, coast, and cavern pool generates consistent underwater plants, barnacles, mossy rocks, and driftwood aligned to the seabed slope—with zero save bloat.
- **Biome-Aware Ecosystems:** Distinguishes the **Sea of Ghosts**, **Temperate Lakes**, **Rivers**, **Eastmarch Hot Springs**, and **Subterranean / Blackreach** waters.
- **3D Boid Fish Schools:** Real cohesive fish schools driven in C++ (cohesion, alignment, separation, strict water-column clamping) that scatter smoothly when you dive into them. Argonians naturally startle fish less (50% smaller scatter radius).
- **Catchable Schools (Configurable):** Press `E` to grab a fish right out of a school, or set `bCatchableFish = false` in `YngolsWake.ini` for pure visual schools with no prompt clutter.
- **Dynamic Sunken Wrecks & Salvage:** JSON-driven sunken rowboats, lost cargo, and subterranean caches spawned on flat, deep seabeds with per-character loot tracking (`loot_<Character>.json`) and configurable in-game-day respawns.
- **Auto-Discovers Vanilla, AE Fishing & Modded Assets:** Scans loaded forms by model path at startup (`assets.json`) and supports explicit `Plugin.esp|0xFormID` overrides.
- **Crash-Safe Two-Stage Cleanup:** Non-persistent dynamic references are disabled first and only marked for deletion after 3D/Havok teardown finishes.

## Requirements
- **SKSE64** (matching your Skyrim SE/AE version)
- **Address Library for SKSE Plugins**

## Installation (MO2 / Vortex)
1. Download **`YngolsWake-SkyrimSE-AE.zip`** from the latest successful run under the **Actions** tab.
2. Install the archive in **Mod Organizer 2** or **Vortex**.
3. Optional: tune density, distances, wreck frequency, or fish catchability in `SKSE/Plugins/YngolsWake.ini`.

## Testing & Diagnostics
Check `Documents/My Games/Skyrim Special Edition/SKSE/YngolsWake.log` after launching to see all auto-discovered underwater forms per category.
