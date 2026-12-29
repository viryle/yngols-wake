#include "EcosystemManager.h"
#include "ReferencePool.h"
#include "Settings.h"

namespace
{
    void InitializeLogging()
    {
        auto path = logger::log_directory();
        if (!path) {
            return;
        }
        *path /= "YngolsWake.log"sv;
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
        auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(log));
        spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v"s);
    }

    struct PlayerUpdateHook
    {
        static void Thunk(RE::PlayerCharacter* a_this, float a_delta)
        {
            func(a_this, a_delta);
            YngolsWake::EcosystemManager::GetSingleton().OnFrameUpdate(a_delta);
        }

        static inline REL::Relocation<decltype(Thunk)> func;

        static void Install()
        {
            REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
            func = vtbl.write_vfunc(0xAD, Thunk);
            logger::info("Installed PlayerCharacter::Update vtable hook.");
        }
    };

    void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
    {
        if (!a_msg) {
            return;
        }

        switch (a_msg->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            YngolsWake::Settings::GetSingleton().Load();
            YngolsWake::EcosystemManager::GetSingleton().Initialize();
            PlayerUpdateHook::Install();
            break;

        case SKSE::MessagingInterface::kPreLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            YngolsWake::EcosystemManager::GetSingleton().OnPreLoadGame();
            break;

        case SKSE::MessagingInterface::kPostLoadGame:
            YngolsWake::EcosystemManager::GetSingleton().OnPostLoadGame();
            break;

        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);
    InitializeLogging();
    logger::info("Yngol's Wake SKSE plugin loading...");

    if (auto* messaging = SKSE::GetMessagingInterface()) {
        messaging->RegisterListener(MessageHandler);
    }

    if (auto* ser = SKSE::GetSerializationInterface()) {
        ser->SetUniqueID('YNGW');
        ser->SetSaveCallback(YngolsWake::ReferencePool::OnSave);
        ser->SetLoadCallback(YngolsWake::ReferencePool::OnLoad);
    }

    return true;
}
