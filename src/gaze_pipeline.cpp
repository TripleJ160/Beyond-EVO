// gaze_pipeline.cpp — BEYOND-EVO Gaze Pipeline implementation
// Requirements: 3.3, 3.4, 5.1, 5.2, 5.3, 5.4, 5.6, 5.7, 5.8, 5.9

// Must define XR_USE_GRAPHICS_API_D3D12 BEFORE any OpenXR platform header
// so that XrGraphicsBindingD3D12KHR is available.
#define XR_USE_GRAPHICS_API_D3D12

#include <windows.h>
#include <d3d12.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include "gaze_pipeline.h"
#include "logger.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace beyond_evo {

// ═════════════════════════════════════════════════════════════════════════════
// Task 7.2 — GazePipeline::init()
// ═════════════════════════════════════════════════════════════════════════════

void GazePipeline::init(XrSession session, XrInstance instance, const LayerConfig& cfg) {
    session_  = session;
    instance_ = instance;
    cfg_      = cfg;

    // Initialise per-eye state to center UV
    for (int i = 0; i < 2; ++i) {
        uv_smooth_[i]     = {0.5f, 0.5f, false};
        uv_last_valid_[i] = {0.5f, 0.5f, false};
    }
    first_frame_ = true;

    // Initialise desync state
    desync_state_ = {};

    // ── Mouse-as-Eye dev mode ────────────────────────────────────────────────
    if (cfg_.mouse_mode) {
        mouse_mode_ = true;
        enabled_    = true;
        LOG_INFO("Mouse-as-Eye dev mode enabled");
        return; // Skip OpenXR action setup
    }

    mouse_mode_ = false;

    // ── OpenXR action set and actions for eye gaze ───────────────────────────

    // Create action set
    XrActionSetCreateInfo action_set_ci = {XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strncpy(action_set_ci.actionSetName, "beyond_evo_gaze",
                 XR_MAX_ACTION_SET_NAME_SIZE - 1);
    std::strncpy(action_set_ci.localizedActionSetName, "BEYOND-EVO Gaze",
                 XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    action_set_ci.priority = 0;

    XrResult result = xrCreateActionSet(instance_, &action_set_ci, &action_set_);
    if (XR_FAILED(result)) {
        LOG_WARN("GazePipeline: xrCreateActionSet failed ({})", static_cast<int>(result));
        enabled_ = false;
        return;
    }

    // Create gaze actions for both eyes
    const char* action_names[2]     = {"gaze_left", "gaze_right"};
    const char* localized_names[2]  = {"Gaze Left Eye", "Gaze Right Eye"};
    const char* subaction_paths[2]  = {"/user/eyes_ext/left", "/user/eyes_ext/right"};

    for (int eye = 0; eye < 2; ++eye) {
        XrPath subaction_path = XR_NULL_PATH;
        xrStringToPath(instance_, subaction_paths[eye], &subaction_path);

        XrActionCreateInfo action_ci = {XR_TYPE_ACTION_CREATE_INFO};
        action_ci.actionType = XR_ACTION_TYPE_POSE_INPUT;
        std::strncpy(action_ci.actionName, action_names[eye],
                     XR_MAX_ACTION_NAME_SIZE - 1);
        std::strncpy(action_ci.localizedActionName, localized_names[eye],
                     XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        action_ci.countSubactionPaths = 1;
        action_ci.subactionPaths      = &subaction_path;

        result = xrCreateAction(action_set_, &action_ci, &gaze_action_[eye]);
        if (XR_FAILED(result)) {
            LOG_WARN("GazePipeline: xrCreateAction '{}' failed ({})",
                     action_names[eye], static_cast<int>(result));
            enabled_ = false;
            return;
        }

        // Create action space for this eye's gaze
        XrActionSpaceCreateInfo space_ci = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        space_ci.action            = gaze_action_[eye];
        space_ci.subactionPath     = subaction_path;
        space_ci.poseInActionSpace = {{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};

        result = xrCreateActionSpace(session_, &space_ci, &gaze_space_[eye]);
        if (XR_FAILED(result)) {
            LOG_WARN("GazePipeline: xrCreateActionSpace eye={} failed ({})",
                     eye, static_cast<int>(result));
            enabled_ = false;
            return;
        }
    }

    // Attach action set to session
    XrSessionActionSetsAttachInfo attach_info = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach_info.countActionSets = 1;
    attach_info.actionSets      = &action_set_;

    result = xrAttachSessionActionSets(session_, &attach_info);
    if (XR_FAILED(result)) {
        LOG_WARN("GazePipeline: xrAttachSessionActionSets failed ({})",
                 static_cast<int>(result));
        enabled_ = false;
        return;
    }

    enabled_ = true;
    LOG_INFO("GazePipeline: initialised with OpenXR eye gaze actions");
}

// ═════════════════════════════════════════════════════════════════════════════
// Task 7.3 — GazePipeline::poll()
// ═════════════════════════════════════════════════════════════════════════════

void GazePipeline::poll(XrTime predicted_display_time) {
    if (!enabled_) return;

    if (mouse_mode_) {
        poll_mouse();
    } else {
        poll_openxr(predicted_display_time);
    }
}

void GazePipeline::poll_openxr(XrTime predicted_display_time) {
    // Sync actions
    XrActiveActionSet active_set = {};
    active_set.actionSet     = action_set_;
    active_set.subactionPath = XR_NULL_PATH;

    XrActionsSyncInfo sync_info = {XR_TYPE_ACTIONS_SYNC_INFO};
    sync_info.countActiveActionSets = 1;
    sync_info.activeActionSets      = &active_set;

    XrResult result = xrSyncActions(session_, &sync_info);
    if (XR_FAILED(result)) {
        LOG_WARN("GazePipeline: xrSyncActions failed ({})", static_cast<int>(result));
        return;
    }

    auto now = std::chrono::steady_clock::now();

    for (int eye = 0; eye < 2; ++eye) {
        // Locate the gaze space to get the pose (orientation = gaze direction)
        XrSpaceLocation location = {XR_TYPE_SPACE_LOCATION};

        // We need a reference space — use the gaze space itself relative to
        // the session's reference space. For eye gaze, the orientation of the
        // action space IS the gaze direction in the eye's local frame.
        // We locate relative to XR_NULL_HANDLE which the runtime interprets
        // as the stage/local reference space.
        // NOTE: In a real integration, we'd use the view space. For now we
        // query the pose and extract the forward direction from the orientation.

        result = xrLocateSpace(gaze_space_[eye], gaze_space_[eye],
                               predicted_display_time, &location);

        bool orientation_valid = (location.locationFlags &
                                  XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0;

        if (!orientation_valid) {
            // Invalid sample — retain last valid UV
            if (!desync_state_.desync_logged[eye]) {
                // Start or continue invalid streak
                if (desync_state_.invalid_since[eye] == std::chrono::steady_clock::time_point{}) {
                    desync_state_.invalid_since[eye] = now;
                }

                auto elapsed = now - desync_state_.invalid_since[eye];
                if (elapsed > GazeDesyncState::DESYNC_THRESHOLD) {
                    const char* eye_name = (eye == 0) ? "left" : "right";
                    LOG_WARN("Hardware Desync: eye {} invalid for >500ms", eye_name);
                    desync_state_.desync_logged[eye] = true;
                }
            }
            // Keep uv_smooth_[eye] unchanged (last valid)
            continue;
        }

        // Valid sample received — reset desync state for this eye
        desync_state_.invalid_since[eye] = {};
        desync_state_.desync_logged[eye] = false;

        // Extract gaze direction from the orientation quaternion
        // The forward direction (-Z in OpenXR convention) rotated by the quaternion
        const XrQuaternionf& q = location.pose.orientation;
        XrVector3f dir;
        dir.x = 2.0f * (q.x * q.z + q.w * q.y);
        dir.y = 2.0f * (q.y * q.z - q.w * q.x);
        dir.z = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);

        // We need an XrFovf for projection — this would come from the view
        // configuration in a real integration. Use a reasonable default FOV
        // for the Beyond 2e (~96° horizontal, ~96° vertical).
        // In production, this would be passed in or queried from the runtime.
        XrFovf fov;
        fov.angleLeft  = -0.8378f; // ~-48°
        fov.angleRight =  0.8378f; // ~+48°
        fov.angleUp    =  0.8378f; // ~+48°
        fov.angleDown  = -0.8378f; // ~-48°

        GazeUV raw = project(dir, fov, cfg_.distortion_k1, cfg_.distortion_k2, false);

        if (first_frame_) {
            LOG_DEBUG("GazePipeline: eye={} raw_uv=({:.4f}, {:.4f})", eye, raw.u, raw.v);
        }

        uv_last_valid_[eye] = raw;
        uv_smooth_[eye] = smooth(uv_smooth_[eye], raw, cfg_.smoothing_alpha);
    }

    first_frame_ = false;
}

// ── Mouse-as-Eye dev mode polling ────────────────────────────────────────────

void GazePipeline::poll_mouse() {
    POINT cursor;
    if (!GetCursorPos(&cursor)) return;

    HWND fg = GetForegroundWindow();
    if (!fg) return;

    if (!ScreenToClient(fg, &cursor)) return;

    RECT client_rect;
    if (!GetClientRect(fg, &client_rect)) return;

    float width  = static_cast<float>(client_rect.right  - client_rect.left);
    float height = static_cast<float>(client_rect.bottom - client_rect.top);

    if (width <= 0.0f || height <= 0.0f) return;

    float u = static_cast<float>(cursor.x - client_rect.left) / width;
    float v = static_cast<float>(cursor.y - client_rect.top)  / height;

    // Clamp to [0, 1]
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);

    GazeUV raw = {u, v, true};

    if (first_frame_) {
        LOG_DEBUG("GazePipeline: mouse_mode raw_uv=({:.4f}, {:.4f})", raw.u, raw.v);
        first_frame_ = false;
    }

    // Apply EMA smoothing — same UV for both eyes
    // Skip distortion correction (cursor is already in screen UV space)
    for (int eye = 0; eye < 2; ++eye) {
        uv_last_valid_[eye] = raw;
        uv_smooth_[eye] = smooth(uv_smooth_[eye], raw, cfg_.smoothing_alpha);
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// Task 7.4 — GazePipeline::project()
// ═════════════════════════════════════════════════════════════════════════════

GazeUV GazePipeline::project(const XrVector3f& dir, const XrFovf& fov,
                              float k1, float k2, bool skip_distortion) {
    // Base tangent-space projection (frustum → flat grid)
    float tan_x = dir.x / dir.z;
    float tan_y = dir.y / dir.z;

    float tan_left  = std::tan(fov.angleLeft);
    float tan_right = std::tan(fov.angleRight);
    float tan_down  = std::tan(fov.angleDown);
    float tan_up    = std::tan(fov.angleUp);

    float u = (tan_x - tan_left)  / (tan_right - tan_left);
    float v = (tan_y - tan_down)  / (tan_up    - tan_down);

    // Pancake lens distortion correction (Beyond 2e specific)
    if (!skip_distortion) {
        float du = u - 0.5f;
        float dv = v - 0.5f;
        float r2 = du * du + dv * dv;
        float r4 = r2 * r2;
        float scale = 1.0f + k1 * r2 + k2 * r4;
        u = 0.5f + du * scale;
        v = 0.5f + dv * scale;
    }

    // Clamp to [0.0, 1.0]
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);

    return {u, v, true};
}

// ═════════════════════════════════════════════════════════════════════════════
// Task 7.5 — GazePipeline::smooth() and disabled fallback
// ═════════════════════════════════════════════════════════════════════════════

GazeUV GazePipeline::smooth(GazeUV prev, GazeUV next, float alpha) {
    GazeUV out;
    out.u = alpha * next.u + (1.0f - alpha) * prev.u;
    out.v = alpha * next.v + (1.0f - alpha) * prev.v;

    // Clamp output to [0, 1]
    out.u = std::clamp(out.u, 0.0f, 1.0f);
    out.v = std::clamp(out.v, 0.0f, 1.0f);
    out.valid = true;

    return out;
}

GazeUV GazePipeline::get_left() const {
    if (!enabled_) return {0.5f, 0.5f, false};
    return uv_smooth_[0];
}

GazeUV GazePipeline::get_right() const {
    if (!enabled_) return {0.5f, 0.5f, false};
    return uv_smooth_[1];
}

bool GazePipeline::is_enabled() const {
    return enabled_;
}

} // namespace beyond_evo
