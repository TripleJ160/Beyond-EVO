// hook_engine.cpp — BEYOND-EVO Hook Engine implementation
// Requirements: 7.1, 7.2, 7.3, 7.4, 7.5, 7.6

#include "hook_engine.h"
#include "logger.h"

#include <cassert>
#include <d3d12.h>
#include <wrl/client.h>

namespace beyond_evo {

// ═════════════════════════════════════════════════════════════════════════════
// Vtable indices for ID3D12GraphicsCommandList (COM layout)
//
// IUnknown(3) + ID3D12Object(4) + ID3D12DeviceChild(1) + ID3D12CommandList(1)
// = 9 base entries, then ID3D12GraphicsCommandList methods follow:
// ═════════════════════════════════════════════════════════════════════════════

static constexpr UINT kVtableIndex_Reset                = 10;
static constexpr UINT kVtableIndex_DrawIndexedInstanced  = 13;
static constexpr UINT kVtableIndex_RSSetViewports        = 21;
static constexpr UINT kVtableIndex_OMSetRenderTargets    = 46;

// ═════════════════════════════════════════════════════════════════════════════
// Public API
// ═════════════════════════════════════════════════════════════════════════════

void HookEngine::init(ID3D12Device* device, VRSManager* vrs_mgr) {
    device_     = device;
    vrs_mgr_    = vrs_mgr;
    s_instance_ = this;

    MH_STATUS status = MH_Initialize();
    if (status != MH_OK) {
        LOG_FATAL("HookEngine::init — MH_Initialize failed: {}", MH_StatusToString(status));
        return;
    }

    LOG_INFO("HookEngine::init — MinHook initialized, device={:#x}",
             reinterpret_cast<uintptr_t>(device));
}

void HookEngine::install_hooks() {
    // ── Create temporary D3D12 objects to obtain a real vtable ───────────────
    Microsoft::WRL::ComPtr<ID3D12CommandQueue>          tmp_queue;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator>      tmp_alloc;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList>   tmp_list;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5>  cmd_list5;

    D3D12_COMMAND_QUEUE_DESC queue_desc = {};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

    HRESULT hr = device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&tmp_queue));
    if (FAILED(hr)) {
        LOG_FATAL("HookEngine::install_hooks — CreateCommandQueue failed: {:#x}", static_cast<unsigned>(hr));
        return;
    }

    hr = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&tmp_alloc));
    if (FAILED(hr)) {
        LOG_FATAL("HookEngine::install_hooks — CreateCommandAllocator failed: {:#x}", static_cast<unsigned>(hr));
        return;
    }

    hr = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                    tmp_alloc.Get(), nullptr, IID_PPV_ARGS(&tmp_list));
    if (FAILED(hr)) {
        LOG_FATAL("HookEngine::install_hooks — CreateCommandList failed: {:#x}", static_cast<unsigned>(hr));
        return;
    }

    hr = tmp_list->QueryInterface(IID_PPV_ARGS(&cmd_list5));
    if (FAILED(hr)) {
        LOG_FATAL("HookEngine::install_hooks — QueryInterface for ID3D12GraphicsCommandList5 failed: {:#x}",
                  static_cast<unsigned>(hr));
        return;
    }

    // ── Read vtable from the live ID3D12GraphicsCommandList5 instance ────────
    void** vtable = *reinterpret_cast<void***>(cmd_list5.Get());

    void* target_DrawIndexedInstanced = vtable[kVtableIndex_DrawIndexedInstanced];
    void* target_Reset                = vtable[kVtableIndex_Reset];
    void* target_RSSetViewports       = vtable[kVtableIndex_RSSetViewports];
    void* target_OMSetRenderTargets   = vtable[kVtableIndex_OMSetRenderTargets];

    // ── Release temporary objects before installing hooks ─────────────────────
    cmd_list5.Reset();
    tmp_list.Reset();
    tmp_alloc.Reset();
    tmp_queue.Reset();

    // ── Install MinHook trampolines ──────────────────────────────────────────
    auto install_one = [](void* target, void* detour, void** original, const char* name) -> bool {
        MH_STATUS s = MH_CreateHook(target, detour, original);
        if (s != MH_OK) {
            LOG_FATAL("HookEngine — MH_CreateHook({}) failed: {}", name, MH_StatusToString(s));
            return false;
        }
        s = MH_EnableHook(target);
        if (s != MH_OK) {
            LOG_FATAL("HookEngine — MH_EnableHook({}) failed: {}", name, MH_StatusToString(s));
            return false;
        }
        LOG_INFO("HookEngine — hook installed: {}", name);
        return true;
    };

    if (!install_one(target_DrawIndexedInstanced,
                     reinterpret_cast<void*>(&hooked_DrawIndexedInstanced),
                     reinterpret_cast<void**>(&orig_DrawIndexedInstanced_),
                     "DrawIndexedInstanced"))
        return;

    if (!install_one(target_Reset,
                     reinterpret_cast<void*>(&hooked_Reset),
                     reinterpret_cast<void**>(&orig_Reset_),
                     "Reset"))
        return;

    if (!install_one(target_RSSetViewports,
                     reinterpret_cast<void*>(&hooked_RSSetViewports),
                     reinterpret_cast<void**>(&orig_RSSetViewports_),
                     "RSSetViewports"))
        return;

    if (!install_one(target_OMSetRenderTargets,
                     reinterpret_cast<void*>(&hooked_OMSetRenderTargets),
                     reinterpret_cast<void**>(&orig_OMSetRenderTargets_),
                     "OMSetRenderTargets"))
        return;

    LOG_INFO("HookEngine::install_hooks — all 4 hooks installed successfully");
}

void HookEngine::remove_hooks() {
    MH_STATUS status = MH_DisableHook(MH_ALL_HOOKS);
    if (status != MH_OK) {
        LOG_WARN("HookEngine::remove_hooks — MH_DisableHook(MH_ALL_HOOKS) failed: {}",
                 MH_StatusToString(status));
    }

    status = MH_Uninitialize();
    if (status != MH_OK) {
        LOG_WARN("HookEngine::remove_hooks — MH_Uninitialize failed: {}",
                 MH_StatusToString(status));
    }

    orig_DrawIndexedInstanced_ = nullptr;
    orig_Reset_                = nullptr;
    orig_RSSetViewports_       = nullptr;
    orig_OMSetRenderTargets_   = nullptr;

    s_instance_ = nullptr;

    LOG_INFO("HookEngine::remove_hooks — all hooks removed, MinHook uninitialized");
}

void HookEngine::clear_all_sri() {
    std::lock_guard<std::mutex> lock(cache_mutex_);

    size_t cleared_count = 0;

    for (auto& [cmd_list, state] : cmd_list_cache_) {
        if (state.bound_sri != nullptr) {
            cmd_list->RSSetShadingRateImage(nullptr);
            state.bound_sri = nullptr;
            ++cleared_count;
        }
    }

    LOG_DEBUG("HookEngine::clear_all_sri — cleared {} command lists", cleared_count);
}

void HookEngine::reset_frame_counter() {
    frame_draw_counter_      = 0;
    seen_nonzero_viewport_x_ = false;
}

// ═════════════════════════════════════════════════════════════════════════════
// Eye detection
// ═════════════════════════════════════════════════════════════════════════════

Eye HookEngine::detect_eye(ID3D12GraphicsCommandList5* cmd_list) {
    // SPI mode: always return Left (conservative fallback — left-eye SRI for all draws)
    if (detection_mode_ == EyeDetectionMode::SinglePassInstanced) {
        return Eye::Left;
    }

    // Side-by-side / dual-pass: use cached viewport X offset
    std::lock_guard<std::mutex> lock(cache_mutex_);
    auto it = cmd_list_cache_.find(cmd_list);
    if (it != cmd_list_cache_.end() && it->second.viewport_x > 0.0f) {
        return Eye::Right;
    }
    return Eye::Left;
}

// ═════════════════════════════════════════════════════════════════════════════
// Static hook trampolines (stubs — tasks 8.3–8.5 fill these in)
// ═════════════════════════════════════════════════════════════════════════════

void STDMETHODCALLTYPE HookEngine::hooked_DrawIndexedInstanced(
    ID3D12GraphicsCommandList5* self,
    UINT IndexCountPerInstance, UINT InstanceCount,
    UINT StartIndexLocation, INT BaseVertexLocation,
    UINT StartInstanceLocation)
{
    // Early-out: no instance or VRS manager — just forward the draw call
    if (!s_instance_ || !s_instance_->vrs_mgr_) {
        if (orig_DrawIndexedInstanced_) {
            orig_DrawIndexedInstanced_(self,
                IndexCountPerInstance, InstanceCount,
                StartIndexLocation, BaseVertexLocation,
                StartInstanceLocation);
        }
        return;
    }

    HookEngine* inst = s_instance_;

    // Increment per-frame draw counter (used by SPI detection)
    inst->frame_draw_counter_++;

    // SPI detection: after SPI_DETECTION_THRESHOLD draw calls, if no viewport
    // with X > 0 has been seen, assume Single Pass Instanced rendering.
    if (inst->frame_draw_counter_ == SPI_DETECTION_THRESHOLD) {
        if (!inst->seen_nonzero_viewport_x_ &&
            inst->detection_mode_ != EyeDetectionMode::SinglePassInstanced) {
            inst->detection_mode_ = EyeDetectionMode::SinglePassInstanced;
            if (!inst->spi_logged_) {
                LOG_INFO("SPI rendering detected — applying left-eye SRI to all draw calls");
                inst->spi_logged_ = true;
            }
        }
    }

    // Determine which eye this draw call belongs to
    Eye eye = inst->detect_eye(self);

    // Get the target SRI for this eye
    ID3D12Resource* target_sri = inst->vrs_mgr_->get_sri(eye);

    // If SRI not ready: skip VRS injection, call original draw unchanged
    if (target_sri == nullptr) {
        if (orig_DrawIndexedInstanced_) {
            orig_DrawIndexedInstanced_(self,
                IndexCountPerInstance, InstanceCount,
                StartIndexLocation, BaseVertexLocation,
                StartInstanceLocation);
        }
        return;
    }

    // State cache check — only call RSSetShadingRateImage when the SRI changes
    {
        std::lock_guard<std::mutex> lock(inst->cache_mutex_);
        CmdListState& state = inst->cmd_list_cache_[self];

        if (state.bound_sri != target_sri) {
            // VRS injection: RSSetShadingRateImage BEFORE the original draw (Property 11)
            self->RSSetShadingRateImage(target_sri);
            self->RSSetShadingRate(D3D12_SHADING_RATE_1X1, nullptr);
            state.bound_sri = target_sri;
            state.current_eye = eye;
        }
    }

    // Call original DrawIndexedInstanced via stored trampoline
    if (orig_DrawIndexedInstanced_) {
        orig_DrawIndexedInstanced_(self,
            IndexCountPerInstance, InstanceCount,
            StartIndexLocation, BaseVertexLocation,
            StartInstanceLocation);
    }
}

HRESULT STDMETHODCALLTYPE HookEngine::hooked_Reset(
    ID3D12GraphicsCommandList5* self,
    ID3D12CommandAllocator* pAllocator,
    ID3D12PipelineState* pInitialState)
{
    if (s_instance_) {
        std::lock_guard<std::mutex> lock(s_instance_->cache_mutex_);
        s_instance_->cmd_list_cache_.erase(self);
        LOG_DEBUG("HookEngine::hooked_Reset — cache entry cleared for cmd list {:#x}",
                  reinterpret_cast<uintptr_t>(self));
    }

    if (orig_Reset_) {
        return orig_Reset_(self, pAllocator, pInitialState);
    }
    return E_FAIL;
}

void STDMETHODCALLTYPE HookEngine::hooked_RSSetViewports(
    ID3D12GraphicsCommandList5* self,
    UINT NumViewports,
    const D3D12_VIEWPORT* pViewports)
{
    if (s_instance_ && pViewports) {
        HookEngine* inst = s_instance_;

        // Check each viewport for non-zero X offset (indicates side-by-side stereo)
        for (UINT i = 0; i < NumViewports; ++i) {
            if (pViewports[i].TopLeftX > 0.0f) {
                inst->seen_nonzero_viewport_x_ = true;
                break;
            }
        }

        // Shadow the first viewport's X offset in the per-command-list cache
        {
            std::lock_guard<std::mutex> lock(inst->cache_mutex_);
            CmdListState& state = inst->cmd_list_cache_[self];
            state.viewport_x = pViewports[0].TopLeftX;
        }
    }

    // Always forward to the original
    if (orig_RSSetViewports_) {
        orig_RSSetViewports_(self, NumViewports, pViewports);
    }
}

void STDMETHODCALLTYPE HookEngine::hooked_OMSetRenderTargets(
    ID3D12GraphicsCommandList5* self,
    UINT NumRenderTargetDescriptors,
    const D3D12_CPU_DESCRIPTOR_HANDLE* pRenderTargetDescriptors,
    BOOL RTsSingleHandleToDescriptorRange,
    const D3D12_CPU_DESCRIPTOR_HANDLE* pDepthStencilDescriptor)
{
    // Texture-array SPI detection is a secondary path. In DX12, we cannot
    // resolve a CPU descriptor handle to an ID3D12Resource* without access to
    // ACE's descriptor heap internals. The viewport-based heuristic (no X > 0
    // after 100 draw calls) is the primary SPI detection mechanism.
    //
    // Forward the call unchanged — the viewport path handles SPI detection.

    if (orig_OMSetRenderTargets_) {
        orig_OMSetRenderTargets_(self,
            NumRenderTargetDescriptors, pRenderTargetDescriptors,
            RTsSingleHandleToDescriptorRange, pDepthStencilDescriptor);
    }
}

} // namespace beyond_evo
