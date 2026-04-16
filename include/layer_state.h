#pragma once
// layer_state.h — BEYOND-EVO layer state singleton declaration
// Requirements: 2.1, 2.4, 3.1, 3.2, 3.3, 4.1, 11.1

#include <cstdint>
#include <mutex>

// Forward-declare D3D12 types to avoid pulling in heavy headers here.
struct ID3D12Device;

// OpenXR opaque handles — defined as uint64_t under the hood.
#include <openxr/openxr.h>

namespace beyond_evo {

/// Per-eye normalised UV coordinate produced by the Gaze_Pipeline.
struct GazeUV {
    float u     = 0.5f;
    float v     = 0.5f;
    bool  valid = false;
};

/// Global layer state — one instance per DLL lifetime.
/// Declaration lives here; the singleton itself is in src/layer.cpp.
struct LayerState {
    // ── OpenXR handles ───────────────────────────────────────────────────────
    XrSession   session   = XR_NULL_HANDLE;
    XrInstance  instance  = XR_NULL_HANDLE;

    // ── D3D12 device captured from XrGraphicsBindingD3D12KHR ─────────────────
    ID3D12Device* d3d12_device = nullptr;

    // ── Feature flags ────────────────────────────────────────────────────────
    bool gaze_enabled    = false;
    bool vrs_enabled     = false;
    bool fallback_active = false;

    // ── Session state (for gaze poll guard) ──────────────────────────────────
    XrSessionState session_state = XR_SESSION_STATE_UNKNOWN;

    // ── Subsystem instances ──────────────────────────────────────────────────
    // Logger and ConfigSystem are singletons / owned elsewhere.
    // GazePipeline, VRSManager, HookEngine, PerfBudget — TODO (tasks 5-11).

    // ── Per-frame gaze state ─────────────────────────────────────────────────
    GazeUV left_uv  = {0.5f, 0.5f, false};
    GazeUV right_uv = {0.5f, 0.5f, false};

    // ── VRS tile size (detected at session init) ─────────────────────────────
    uint32_t vrs_tile_size = 16;
};

/// Access the global LayerState singleton (thread-safe lazy init).
LayerState& get_layer_state();

} // namespace beyond_evo
