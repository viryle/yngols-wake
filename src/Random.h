#pragma once

#include <cstdint>

namespace YngolsWake
{
    class DeterministicRng
    {
    public:
        explicit DeterministicRng(std::uint64_t a_seed) noexcept : _state(a_seed ? a_seed : 0x9E3779B97F4A7C15ULL) {}

        static std::uint64_t HashTile(std::uint32_t a_worldFormID, std::int32_t a_tileX, std::int32_t a_tileY, std::uint32_t a_salt = 0) noexcept
        {
            std::uint64_t h = 0xCBF29CE484222325ULL;
            auto mix = [&](std::uint64_t v) noexcept {
                h ^= v;
                h *= 0x100000001B3ULL;
                h ^= (h >> 33);
            };
            mix(static_cast<std::uint64_t>(a_worldFormID));
            mix(static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_tileX)));
            mix(static_cast<std::uint64_t>(static_cast<std::uint32_t>(a_tileY)));
            mix(static_cast<std::uint64_t>(a_salt));
            return h;
        }

        std::uint64_t NextU64() noexcept
        {
            std::uint64_t z = (_state += 0x9E3779B97F4A7C15ULL);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
            return z ^ (z >> 31);
        }

        // Returns [0.0f, 1.0f)
        float NextFloat() noexcept
        {
            return static_cast<float>((NextU64() >> 40) & 0xFFFFFFULL) / static_cast<float>(0x1000000ULL);
        }

        float Range(float a_min, float a_max) noexcept
        {
            return a_min + (a_max - a_min) * NextFloat();
        }

        int RangeInt(int a_minInclusive, int a_maxInclusive) noexcept
        {
            if (a_maxInclusive <= a_minInclusive) {
                return a_minInclusive;
            }
            const std::uint64_t span = static_cast<std::uint64_t>(a_maxInclusive - a_minInclusive + 1);
            return a_minInclusive + static_cast<int>(NextU64() % span);
        }

        bool Chance(float a_probability) noexcept
        {
            return NextFloat() < a_probability;
        }

    private:
        std::uint64_t _state;
    };
}
