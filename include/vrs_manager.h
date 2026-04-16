#pragma once
// vrs_manager.h — BEYOND-EVO VRS Manager subsystem
// Requirements: 6.1, 6.2, 6.3, 6.4, 6.5, 6.6, 6.7, 11.4

#include <cstdint>
#include <d3d12.h>
#include <wrl/client.h>

namespace beyond_evo {

struct LayerConfig; // forward declaration

/// Per-eye identifier used by VRS_Manager and Hook_Engine.
enum class Eye { Left = 0, Right = 1 };

/// A single Shading Rate Image resource slot within the per-eye ring buffer.
struct SRIResource {
    Microsoft::WRL::ComPtr<ID3D12Resource> texture;
    D3D12_CPU_DESCRIPTOR_HANDLE            uav_cpu  = {};
    D3D12_GPU_DESCRIPTOR_HANDLE            uav_gpu  = {};
    UINT                                   width    = 0;
    UINT                                   height   = 0;
    D3D12_RESOURCE_STATES                  current_state = D3D12_RESOURCE_STATE_COMMON;
    UINT                                   ring_index    = 0;
};

/// Constants uploaded to the Foveation_Shader compute pipeline (must match HLSL cbuffer).
struct FoveationConstants {
    float gaze_u;         // [0,1]
    float gaze_v;         // [0,1]
    float foveal_radius;  // UV space
    float mid_radius;     // UV space
    UINT  sri_width;
    UINT  sri_height;
    UINT  debug_mode;     // 0=normal, 1=checkerboard, 2=heatmap
    float _pad;           // 32-byte alignment
};

/// Manages per-eye Shading Rate Image resources, the Foveation_Shader compute
/// pipeline, and per-frame dispatch with a 3-slot ring buffer per eye.
class VRSManager {
public:
    /// Initialise SRI resources and compute pipeline.
    /// @param device       The D3D12 device captured from ACE's session binding.
    /// @param render_width  Per-eye render target width in pixels.
    /// @param render_height Per-eye render target height in pixels.
    /// @param tile_size     VRS tile size (16 for RTX 5090 Blackwell).
    /// @param cfg           Current layer configuration snapshot.
    void init(ID3D12Device* device, UINT render_width, UINT render_height,
              UINT tile_size, const LayerConfig& cfg);

    /// Dispatch the Foveation_Shader for one eye, advancing the ring buffer.
    /// @param eye     Which eye to generate the SRI for.
    /// @param gaze_u  Normalised horizontal gaze coordinate [0,1].
    /// @param gaze_v  Normalised vertical gaze coordinate [0,1].
    /// @param cmd_list Command list to record compute dispatch + barriers on.
    void dispatch(Eye eye, float gaze_u, float gaze_v,
                  ID3D12GraphicsCommandList5* cmd_list);

    /// Returns the current ring slot's SRI texture for the given eye.
    ID3D12Resource* get_sri(Eye eye) const;

    /// Returns the heatmap overlay texture for the given eye (nullptr if disabled).
    ID3D12Resource* get_heatmap_overlay(Eye eye) const;

    /// Release all D3D12 resources.
    void shutdown();

    /// SRI dimensions (public for tests / external queries).
    UINT sri_width()  const { return sri_w_; }
    UINT sri_height() const { return sri_h_; }

private:
    void create_sri_resources();
    void create_compute_pipeline();
    void create_heatmap_resources();
    void create_heatmap_pipeline();

    // ── Device & config ──────────────────────────────────────────────────────
    ID3D12Device* device_     = nullptr;
    UINT          render_w_   = 0;
    UINT          render_h_   = 0;
    UINT          tile_size_  = 16;
    UINT          sri_w_      = 0;
    UINT          sri_h_      = 0;

    // Cached config values
    float foveal_radius_     = 0.15f;
    float mid_radius_        = 0.35f;
    bool  debug_checkerboard_= false;
    bool  debug_heatmap_     = false;

    // ── Ring buffer: [eye][slot] ─────────────────────────────────────────────
    static constexpr UINT RING_SLOTS = 3;
    SRIResource ring_[2][RING_SLOTS] = {};
    UINT        current_ring_[2]     = {0, 0};

    // ── Descriptor heap for UAVs (6 SRI + 2 heatmap overlay) ─────────────────
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> uav_heap_;
    UINT uav_descriptor_size_ = 0;

    // ── Foveation compute pipeline ───────────────────────────────────────────
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root_signature_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> pso_;

    // ── Heatmap overlay resources ────────────────────────────────────────────
    Microsoft::WRL::ComPtr<ID3D12Resource> heatmap_overlay_[2]; // per-eye
    D3D12_CPU_DESCRIPTOR_HANDLE            heatmap_uav_cpu_[2] = {};
    D3D12_GPU_DESCRIPTOR_HANDLE            heatmap_uav_gpu_[2] = {};
    D3D12_RESOURCE_STATES                  heatmap_state_[2]   = {
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS
    };

    // ── Heatmap compute pipeline ─────────────────────────────────────────────
    Microsoft::WRL::ComPtr<ID3D12RootSignature> heatmap_root_signature_;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> heatmap_pso_;

    // ── Upload buffer for FoveationConstants CBV ─────────────────────────────
    Microsoft::WRL::ComPtr<ID3D12Resource> upload_buffer_;
    void*                                  upload_mapped_ = nullptr;
};

} // namespace beyond_evo
