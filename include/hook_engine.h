#pragma once
// hook_engine.h — BEYOND-EVO Hook Engine subsystem
// Requirements: 7.1, 7.2, 7.3, 7.4, 7.5, 7.6

#include <d3d12.h>
#include <MinHook.h>

#include "vrs_manager.h"  // Eye enum, VRSManager class

#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace beyond_evo {

/// Eye detection strategy determined at runtime.
enum class EyeDetectionMode {
    SideBySide,            // Viewport X offset distinguishes left/right
    DualPass,              // Separate render targets per eye
    SinglePassInstanced    // Both eyes in one draw call (texture array / SPI)
};

/// Per-command-list cached state to avoid redundant RSSetShadingRateImage calls.
struct CmdListState {
    ID3D12Resource* bound_sri  = nullptr;     // currently set SRI
    Eye             current_eye = Eye::Left;
    float           viewport_x  = 0.0f;
};

/// Installs MinHook vtable trampolines on ID3D12GraphicsCommandList5 methods
/// (DrawIndexedInstanced, Reset, RSSetViewports, OMSetRenderTargets) to inject
/// per-eye VRS shading rate images before each draw call.
class HookEngine {
public:
    /// Initialise the hook engine with the D3D12 device and VRS manager.
    void init(ID3D12Device* device, VRSManager* vrs_mgr);

    /// Install MinHook trampolines on the target vtable methods.
    void install_hooks();

    /// Remove all installed hooks and uninitialise MinHook.
    void remove_hooks();

    /// Clear SRI bindings on all cached command lists (called at xrEndFrame).
    void clear_all_sri();

    /// Reset the per-frame draw counter for SPI detection (called at xrBeginFrame).
    void reset_frame_counter();

    // ── Per-command-list state cache (mutex-protected) ─────────────────────
    std::mutex                                                   cache_mutex_;
    std::unordered_map<ID3D12GraphicsCommandList5*, CmdListState> cmd_list_cache_;

private:
    // ── Hooked function signatures (static, called via vtable trampoline) ────

    static void STDMETHODCALLTYPE hooked_DrawIndexedInstanced(
        ID3D12GraphicsCommandList5* self,
        UINT IndexCountPerInstance, UINT InstanceCount,
        UINT StartIndexLocation, INT BaseVertexLocation,
        UINT StartInstanceLocation);

    static HRESULT STDMETHODCALLTYPE hooked_Reset(
        ID3D12GraphicsCommandList5* self,
        ID3D12CommandAllocator* pAllocator,
        ID3D12PipelineState* pInitialState);

    static void STDMETHODCALLTYPE hooked_RSSetViewports(
        ID3D12GraphicsCommandList5* self,
        UINT NumViewports,
        const D3D12_VIEWPORT* pViewports);

    static void STDMETHODCALLTYPE hooked_OMSetRenderTargets(
        ID3D12GraphicsCommandList5* self,
        UINT NumRenderTargetDescriptors,
        const D3D12_CPU_DESCRIPTOR_HANDLE* pRenderTargetDescriptors,
        BOOL RTsSingleHandleToDescriptorRange,
        const D3D12_CPU_DESCRIPTOR_HANDLE* pDepthStencilDescriptor);

    // ── Original trampoline function pointer types ───────────────────────────

    using PFN_DrawIndexedInstanced = void(STDMETHODCALLTYPE*)(
        ID3D12GraphicsCommandList5* self,
        UINT IndexCountPerInstance, UINT InstanceCount,
        UINT StartIndexLocation, INT BaseVertexLocation,
        UINT StartInstanceLocation);

    using PFN_Reset = HRESULT(STDMETHODCALLTYPE*)(
        ID3D12GraphicsCommandList5* self,
        ID3D12CommandAllocator* pAllocator,
        ID3D12PipelineState* pInitialState);

    using PFN_RSSetViewports = void(STDMETHODCALLTYPE*)(
        ID3D12GraphicsCommandList5* self,
        UINT NumViewports,
        const D3D12_VIEWPORT* pViewports);

    using PFN_OMSetRenderTargets = void(STDMETHODCALLTYPE*)(
        ID3D12GraphicsCommandList5* self,
        UINT NumRenderTargetDescriptors,
        const D3D12_CPU_DESCRIPTOR_HANDLE* pRenderTargetDescriptors,
        BOOL RTsSingleHandleToDescriptorRange,
        const D3D12_CPU_DESCRIPTOR_HANDLE* pDepthStencilDescriptor);

    // ── Stored original trampolines (populated by MH_CreateHook) ─────────────

    static inline PFN_DrawIndexedInstanced orig_DrawIndexedInstanced_ = nullptr;
    static inline PFN_Reset                orig_Reset_                = nullptr;
    static inline PFN_RSSetViewports       orig_RSSetViewports_       = nullptr;
    static inline PFN_OMSetRenderTargets   orig_OMSetRenderTargets_   = nullptr;

    // ── Eye detection ────────────────────────────────────────────────────────

    Eye detect_eye(ID3D12GraphicsCommandList5* cmd_list);

    EyeDetectionMode detection_mode_ = EyeDetectionMode::SideBySide;

    // ── SPI detection state ──────────────────────────────────────────────────

    uint32_t frame_draw_counter_       = 0;
    bool     seen_nonzero_viewport_x_  = false;
    bool     spi_logged_               = false;

    static constexpr uint32_t SPI_DETECTION_THRESHOLD = 100;

    // ── Device & VRS manager ─────────────────────────────────────────────────

    ID3D12Device* device_   = nullptr;
    VRSManager*   vrs_mgr_  = nullptr;

    // ── Static back-pointer so static hooks can reach instance state ─────────
    static inline HookEngine* s_instance_ = nullptr;
};

} // namespace beyond_evo
