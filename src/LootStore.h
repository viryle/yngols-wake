#pragma once

namespace YngolsWake
{
    class LootStore
    {
    public:
        static LootStore& GetSingleton();

        void LoadForCurrentCharacter();
        void Clear();

        bool IsLooted(const std::string& a_key) const;
        void MarkLooted(const std::string& a_key);

    private:
        std::filesystem::path GetStorePath() const;
        void Save() const;
        static float GetCurrentGameDays();

        mutable std::mutex _mutex;
        std::string _characterName;
        std::unordered_map<std::string, float> _lootedDays;
    };
}
