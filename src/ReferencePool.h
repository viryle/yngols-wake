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

        // Drops tracking state on save load / new game without touching stale refs.
        void ResetTracking();

        std::size_t PendingDespawnCount() const { return _pendingDelete.size(); }

    private:
        struct PendingDelete
        {
            RE::ObjectRefHandle handle;
            std::chrono::steady_clock::time_point disabledAt;
        };

        std::vector<PendingDelete> _pendingDelete;
    };
}
