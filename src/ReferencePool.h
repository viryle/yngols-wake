#pragma once

namespace YngolsWake
{
    class ReferencePool
    {
    public:
        static ReferencePool& GetSingleton();

        // Spawns a non-persistent reference at the requested transform. Must be called on the main thread.
        RE::ObjectRefHandle Spawn(
            RE::TESBoundObject* a_base,
            const RE::NiPoint3& a_position,
            const RE::NiPoint3& a_rotationRad,
            float a_scale = 1.0f,
            bool a_blockActivation = false);

        // Two-stage deferred despawn: disables immediately, marks for deletion once 3D is unloaded + grace window.
        void QueueDespawn(RE::ObjectRefHandle a_handle);

        // Advances Stage 2 deletions. Must be called on the main thread.
        void TickCleanup();

        // Per-frame 3D sync and smooth scale-in to eliminate harsh pop-in. Must be called on the main thread.
        void UpdateFadeIns(float a_delta);

        // Drops tracking state on save load / new game without touching stale refs.
        void ResetTracking();

        // SKSE cosave callbacks: saves active FFxxxxxx IDs and deletes them cleanly on reload.
        static void OnSave(SKSE::SerializationInterface* a_intfc);
        static void OnLoad(SKSE::SerializationInterface* a_intfc);

        std::size_t PendingDespawnCount() const { return _pendingDelete.size(); }

    private:
        struct PendingSync
        {
            RE::ObjectRefHandle handle;
            RE::NiPoint3 pos;
            RE::NiPoint3 rot;
            float scale = 1.0f;
            std::chrono::steady_clock::time_point spawnedAt;
        };

        struct FadeInEntry
        {
            RE::ObjectRefHandle handle;
            float targetScale = 1.0f;
            float elapsed = 0.0f;
            float duration = 0.45f;
        };

        struct PendingDelete
        {
            RE::ObjectRefHandle handle;
            std::chrono::steady_clock::time_point disabledAt;
        };

        std::unordered_set<RE::FormID> _liveIds;
        std::vector<PendingSync> _pendingSync;
        std::vector<FadeInEntry> _fadeIns;
        std::vector<PendingDelete> _pendingDelete;
    };
}
