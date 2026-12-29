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
            _liveIds.insert(ref->GetFormID());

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
                    RE::NiUpdateData updateData{};
                    node->Update(updateData);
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
            const auto formID = refPtr->GetFormID();
            // Safety guard: NEVER disable or delete non-dynamic (vanilla/modded) references
            if ((formID & 0xFF000000u) != 0xFF000000u) {
                return;
            }
            _liveIds.erase(formID);
            refPtr->Disable();
            _pendingDelete.push_back(PendingDelete{
                a_handle,
                std::chrono::steady_clock::now()
            });
        }
    }

    void ReferencePool::UpdateFadeIns(float a_delta)
    {
        const float dt = std::clamp(a_delta, 0.001f, 0.05f);
        const auto now = std::chrono::steady_clock::now();

        // Catch newly loaded 3D on the very first frame, snap to exact target transform,
        // and start at 5% scale for a smooth pop-free emergence.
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
                    refPtr->SetScale(sit->scale);
                    if (auto* node = refPtr->Get3D()) {
                        node->local.scale = sit->scale;
                        RE::NiUpdateData updateData{};
                        node->Update(updateData);
                    }
                    refPtr->Update3DPosition(true);
                    sit = _pendingSync.erase(sit);
                } else {
                    ++sit;
                }
            }
        }

        if (!_fadeIns.empty()) {
            auto fit = _fadeIns.begin();
            while (fit != _fadeIns.end()) {
                auto refPtr = fit->handle.get();
                if (!refPtr || refPtr->IsDisabled()) {
                    fit = _fadeIns.erase(fit);
                    continue;
                }
                auto* node = refPtr->Get3D();
                if (!node) {
                    fit = _fadeIns.erase(fit);
                    continue;
                }

                fit->elapsed += dt;
                const float u = std::clamp(fit->elapsed / fit->duration, 0.0f, 1.0f);
                const float smooth = u * u * (3.0f - 2.0f * u);
                node->local.scale = fit->targetScale * (0.05f + 0.95f * smooth);
                RE::NiUpdateData updateData{};
                node->Update(updateData);

                if (u >= 1.0f) {
                    fit = _fadeIns.erase(fit);
                } else {
                    ++fit;
                }
            }
        }
    }

    void ReferencePool::TickCleanup()
    {
        const auto now = std::chrono::steady_clock::now();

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
        _liveIds.clear();
        _pendingSync.clear();
        _fadeIns.clear();
        _pendingDelete.clear();
    }

    void ReferencePool::OnSave(SKSE::SerializationInterface* a_intfc)
    {
        if (!a_intfc) return;
        const auto& pool = GetSingleton();
        const std::uint32_t count = static_cast<std::uint32_t>(pool._liveIds.size());
        if (!a_intfc->OpenRecord('REFS', 1)) {
            return;
        }
        a_intfc->WriteRecordData(&count, sizeof(count));
        for (const auto id : pool._liveIds) {
            a_intfc->WriteRecordData(&id, sizeof(id));
        }
    }

    void ReferencePool::OnLoad(SKSE::SerializationInterface* a_intfc)
    {
        if (!a_intfc) return;
        std::uint32_t type = 0;
        std::uint32_t version = 0;
        std::uint32_t length = 0;
        std::vector<RE::FormID> savedIds;

        while (a_intfc->GetNextRecordInfo(type, version, length)) {
            if (type != 'REFS' || version != 1 || length < sizeof(std::uint32_t)) {
                continue;
            }
            std::uint32_t count = 0;
            if (!a_intfc->ReadRecordData(&count, sizeof(count))) {
                continue;
            }
            savedIds.reserve(savedIds.size() + count);
            for (std::uint32_t i = 0; i < count; ++i) {
                RE::FormID oldId = 0;
                if (a_intfc->ReadRecordData(&oldId, sizeof(oldId))) {
                    // Only ever clean up dynamic 0xFFxxxxxx references
                    if ((oldId & 0xFF000000u) == 0xFF000000u) {
                        savedIds.push_back(oldId);
                    }
                }
            }
        }

        if (!savedIds.empty()) {
            logger::info("Cleaning up {} save-persisted Yngol's Wake references on load.", savedIds.size());
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([ids = std::move(savedIds)]() {
                    auto& pool = ReferencePool::GetSingleton();
                    for (const auto id : ids) {
                        if (auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id)) {
                            pool.QueueDespawn(ref->GetHandle());
                        }
                    }
                });
            }
        }
    }
}
