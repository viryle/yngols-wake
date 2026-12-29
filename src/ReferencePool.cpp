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

        auto* dh = RE::TESDataHandler::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!dh || !player) {
            return {};
        }

        RE::TESObjectCELL* targetCell = player->GetParentCell();
        RE::TESWorldSpace* targetWS = nullptr;
        if (targetCell && !targetCell->IsInteriorCell()) {
            targetWS = player->GetWorldspace();
            if (auto* tes = RE::TES::GetSingleton()) {
                if (auto* posCell = tes->GetCell(a_position)) {
                    targetCell = posCell;
                }
            }
        }
        if (!targetCell) {
            return {};
        }

        // Spawn directly at the target seabed/underwater coordinates inside the exact target cell
        // (never at the player's position in mid-air!)
        auto handle = dh->CreateReferenceAtLocation(
            a_base,
            a_position,
            a_rotationRad,
            targetCell,
            targetWS,
            nullptr,
            nullptr,
            {},
            false,
            false);

        if (!handle) {
            return {};
        }

        if (auto refPtr = handle.get()) {
            auto* ref = refPtr.get();
            const float clampedScale = std::clamp(a_scale, 0.25f, 3.0f);
            ref->SetPosition(a_position);
            ref->SetAngle(a_rotationRad);
            ref->SetScale(clampedScale);

            if (a_blockActivation) {
                ref->SetActivationBlocked(true);
            }

            if (ref->Is3DLoaded()) {
                if (auto* node = ref->Get3D()) {
                    node->local.scale = clampedScale;
                }
                ref->Update3DPosition(true);
            } else {
                _pendingSync.push_back(PendingSync{
                    handle,
                    a_position,
                    a_rotationRad,
                    clampedScale,
                    std::chrono::steady_clock::now()
                });
            }
        }

        return handle;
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
        const auto now = std::chrono::steady_clock::now();

        // Flush pending async-3D ground snaps once 3D finishes loading
        if (!_pendingSync.empty()) {
            auto sit = _pendingSync.begin();
            while (sit != _pendingSync.end()) {
                const float ageSec = std::chrono::duration<float>(now - sit->spawnedAt).count();
                auto refPtr = sit->handle.get();
                if (!refPtr || refPtr->IsDisabled() || ageSec > 10.0f) {
                    sit = _pendingSync.erase(sit);
                    continue;
                }
                if (refPtr->Is3DLoaded()) {
                    refPtr->SetPosition(sit->pos);
                    refPtr->SetAngle(sit->rot);
                    refPtr->SetScale(sit->scale);
                    if (auto* node = refPtr->Get3D()) {
                        node->local.translate = sit->pos;
                        node->local.scale = sit->scale;
                        RE::NiUpdateData updateData{};
                        node->Update(updateData);
                    }
                    refPtr->Update3DPosition(true);
                    refPtr->MoveHavok(false);
                    sit = _pendingSync.erase(sit);
                } else {
                    ++sit;
                }
            }
        }

        if (_pendingDelete.empty()) {
            return;
        }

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
        _pendingSync.clear();
        _pendingDelete.clear();
    }
}
