#pragma once
// gaze_pipeline.h — BEYOND-EVO Gaze Pipeline subsystem
// Requirements: 3.3, 3.4, 5.1, 5.2, 5.3, 5.4, 5.6, 5.7, 5.8, 5.9

#include <openxr/openxr.h>

#include "layer_state.h"
#include "config.h"

#include <chrono>

namespace beyond_evo {

/// Polls eye-tracking data from XR_EXT_eye_gaze_interaction (or Win32 cursor
/// in mouse-as-eye dev mode), projects gaze vectors to normalised UV, applies
/// EMA smoothing, and exposes per-eye GazeUV for the VRS_Manager.
class GazePipeline {
public:
    /// Initialise the pipeline: create OpenXR action set / actions / spaces,
    /// or enable mouse-as-eye dev mode if cfg.mouse_mode is true.
    void init(XrSession session, XrInstance instance, const LayerConfig& cfg);

    /// Poll gaze data for the current frame.
    /// In OpenXR mode: queries action-space poses at predicted_display_time.
    /// In mouse mode: reads Win32 cursor position.
    void poll(XrTime predicted_display_time);

    /// Get the smoothed UV for the left eye.
    GazeUV get_left() const;

    /// Get the smoothed UV for the right eye.
    GazeUV get_right() const;

    /// Whether the pipeline is enabled and producing valid data.
    bool is_enabled() const;

    // ── Public for testability ───────────────────────────────────────────────

    /// EMA smoothing: uv_out = α * next + (1 − α) * prev, clamped to [0,1].
    static GazeUV smooth(GazeUV prev, GazeUV next, float alpha);

    /// Project a 3D gaze direction onto the eye's view plane as normalised UV.
    /// Applies pancake lens distortion correction using k1/k2 coefficients.
    /// When skip_distortion is true, distortion correction is bypassed.
    static GazeUV project(const XrVector3f& dir, const XrFovf& fov,
                          float k1, float k2, bool skip_distortion);

private:
    // ── Desync detection ─────────────────────────────────────────────────────

    struct GazeDesyncState {
        std::chrono::steady_clock::time_point invalid_since[2]; // [Left, Right]
        bool desync_logged[2] = {false, false};
        static constexpr auto DESYNC_THRESHOLD = std::chrono::milliseconds(500);
    };

    // ── Per-eye smoothed UV ──────────────────────────────────────────────────
    GazeUV uv_smooth_[2]     = {{0.5f, 0.5f, false}, {0.5f, 0.5f, false}};
    GazeUV uv_last_valid_[2] = {{0.5f, 0.5f, false}, {0.5f, 0.5f, false}};

    bool enabled_     = false;
    bool first_frame_ = true;
    bool mouse_mode_  = false;

    GazeDesyncState desync_state_ = {};
    LayerConfig     cfg_          = {};

    // ── OpenXR handles ───────────────────────────────────────────────────────
    XrSession  session_  = XR_NULL_HANDLE;
    XrInstance instance_ = XR_NULL_HANDLE;

    XrActionSet action_set_     = XR_NULL_HANDLE;
    XrAction    gaze_action_[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE}; // [Left, Right]
    XrSpace     gaze_space_[2]  = {XR_NULL_HANDLE, XR_NULL_HANDLE}; // [Left, Right]

    // ── Internal helpers ─────────────────────────────────────────────────────
    void poll_openxr(XrTime predicted_display_time);
    void poll_mouse();
};

} // namespace beyond_evo
