#include "ReferencePool.h"

namespace YngolsWake
{
    ReferencePool& ReferencePool::GetSingleton()
    {
        static ReferencePool instance;
        return instance;
    }

    RE::ObjectRefHandle ReferencePool::Spawn(
        RE::TESBoundObject* a_base,
        const RE::NiPoint3& a_position,
        const RE::NiPoint3& a_rotationRad,
        float a_scale,
        bool a_blockActivation)
    {
        if (!a_base) {
            return {};
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) {
            return {};
        }

        // PlaceObjectAtMe with forcePersist = false creates clean non-persistent dynamic refs with zero save bloat.
        auto refPtr = player->PlaceObjectAtMe(a_base, false);
        if (!refPtr) {
            return {};
        }

        auto* ref = refPtr.get();
        ref->SetPosition(a_position);
        ref->SetAngle(a_rotationRad);

        const float clampedScale = std::clamp(a_scale, 0.25f, 3.0f);
        ref->SetScale(clampedScale);
        if (auto* node = ref->Get3D()) {
            node->local.scale = clampedScale;
        }

        if (a_blockActivation) {
            ref->SetActivationBlocked(true);
        }

        // Immediately sync loaded 3D and Havok collision to the seabed position
        // so PlaceObjectAtMe never leaves the mesh floating at the player's position.
        if (ref->Is3DLoaded()) {
            ref->Update3DPosition(true);
            ref->MoveHavok(false);
        }

        return ref->GetHandle();
    }

    void ReferencePool::QueueDespawn(RE::ObjectRefHandle a_handle)
    {
        if (!a_handle) {
            return;
        }

        if (auto refPtr = a_handle.get()) {
            refPtr->Disable();
            _pendingDelete.push_back(PendingDelete{
                a_handle,
                std::chrono::steady_clock::now()
            });
        }
    }

    void ReferencePool::TickCleanup()
    {
        if (_pendingDelete.empty()) {
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        auto it = _pendingDelete.begin();
        while (it != _pendingDelete.end()) {
            const float elapsedSec = std::chrono::duration<float>(now - it->disabledAt).count();
            auto refPtr = it->handle.get();
            if (!refPtr) {
                it = _pendingDelete.erase(it);
                continue;
            }

            // Wait at least 6 seconds AND confirm 3D is detached (or 15s hard timeout) before marking for deletion.
            const bool ready = (elapsedSec >= 6.0f && !refPtr->Is3DLoaded()) || (elapsedSec >= 15.0f);
            if (ready) {
                refPtr->SetDelete(true);
                it = _pendingDelete.erase(it);
            } else {
                ++it;
            }
        }
    }

    void ReferencePool::ResetTracking()
    {
        _pendingDelete.clear();
    }
}
