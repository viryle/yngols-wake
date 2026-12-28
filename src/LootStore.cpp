#include "LootStore.h"
#include "Settings.h"

namespace YngolsWake
{
    namespace
    {
        std::string SanitizeName(std::string_view a_name)
        {
            std::string out;
            out.reserve(a_name.size());
            for (unsigned char c : a_name) {
                if (std::isalnum(c) || c == '_' || c == '-') {
                    out.push_back(static_cast<char>(c));
                } else if (c == ' ') {
                    out.push_back('_');
                }
            }
            return out.empty() ? "default" : out;
        }
    }

    LootStore& LootStore::GetSingleton()
    {
        static LootStore instance;
        return instance;
    }

    float LootStore::GetCurrentGameDays()
    {
        if (auto* cal = RE::Calendar::GetSingleton()) {
            return cal->GetDaysPassed();
        }
        return 0.0f;
    }

    std::filesystem::path LootStore::GetStorePath() const
    {
        return std::filesystem::path("Data/SKSE/Plugins/YngolsWake") / ("loot_" + _characterName + ".json");
    }

    void LootStore::Clear()
    {
        std::scoped_lock lock(_mutex);
        _lootedDays.clear();
        _characterName.clear();
    }

    void LootStore::LoadForCurrentCharacter()
    {
        std::scoped_lock lock(_mutex);
        _lootedDays.clear();

        auto* player = RE::PlayerCharacter::GetSingleton();
        const char* rawName = player ? player->GetName() : nullptr;
        _characterName = SanitizeName(rawName ? rawName : "default");

        const auto path = GetStorePath();
        if (!std::filesystem::exists(path)) {
            return;
        }

        try {
            std::ifstream in(path);
            nlohmann::json j;
            in >> j;
            if (j.is_object()) {
                for (auto& [k, v] : j.items()) {
                    if (v.is_number()) {
                        _lootedDays[k] = v.get<float>();
                    }
                }
            }
            logger::info("Loaded {} looted wreck records for '{}'.", _lootedDays.size(), _characterName);
        } catch (const std::exception& e) {
            logger::warn("Failed to load loot store '{}': {}", path.string(), e.what());
        }
    }

    bool LootStore::IsLooted(const std::string& a_key) const
    {
        std::scoped_lock lock(_mutex);
        const auto it = _lootedDays.find(a_key);
        if (it == _lootedDays.end()) {
            return false;
        }
        const float respawnDays = Settings::GetSingleton().lootRespawnDays;
        if (respawnDays <= 0.0f) {
            return true;
        }
        const float elapsed = GetCurrentGameDays() - it->second;
        return elapsed < respawnDays;
    }

    void LootStore::MarkLooted(const std::string& a_key)
    {
        std::scoped_lock lock(_mutex);
        _lootedDays[a_key] = GetCurrentGameDays();
        Save();
    }

    void LootStore::Save() const
    {
        if (_characterName.empty()) {
            return;
        }
        try {
            const auto path = GetStorePath();
            std::filesystem::create_directories(path.parent_path());
            nlohmann::json j = nlohmann::json::object();
            for (const auto& [k, day] : _lootedDays) {
                j[k] = day;
            }
            std::ofstream out(path);
            out << j.dump(2);
        } catch (const std::exception& e) {
            logger::warn("Failed to save loot store: {}", e.what());
        }
    }
}
