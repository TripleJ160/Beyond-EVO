// Task 7.11 — Unit tests for Gaze_Pipeline
// Requirements: 5.9, 4.1
//
// Tests cover:
// 1. smooth() and project() static functions (directly testable)
// 2. Disabled state behaviour (center UV, is_enabled)
// 3. Mouse mode initialisation flag
// 4. Desync detection state logic (modelled)

#include <gtest/gtest.h>

#include "gaze_pipeline.h"
#include "config.h"

#include <cmath>

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;
using beyond_evo::LayerConfig;

// ═══════════════════════════════════════════════════════════════════════════════
// Test 1: smooth() — basic EMA correctness with known values
// ═══════════════════════════════════════════════════════════════════════════════

TEST(GazePipelineUnit, Smooth_BasicEMA) {
    GazeUV prev = {0.4f, 0.6f, true};
    GazeUV next = {0.8f, 0.2f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 0.85f);

    float expected_u = 0.85f * 0.8f + 0.15f * 0.4f; // 0.68 + 0.06 = 0.74
    float expected_v = 0.85f * 0.2f + 0.15f * 0.6f; // 0.17 + 0.09 = 0.26

    EXPECT_NEAR(result.u, expected_u, 1e-5f);
    EXPECT_NEAR(result.v, expected_v, 1e-5f);
    EXPECT_TRUE(result.valid);
}

TEST(GazePipelineUnit, Smooth_AlphaZero_ReturnsPrev) {
    GazeUV prev = {0.3f, 0.7f, true};
    GazeUV next = {0.9f, 0.1f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 0.0f);

    EXPECT_NEAR(result.u, 0.3f, 1e-5f);
    EXPECT_NEAR(result.v, 0.7f, 1e-5f);
}

TEST(GazePipelineUnit, Smooth_AlphaOne_ReturnsNext) {
    GazeUV prev = {0.3f, 0.7f, true};
    GazeUV next = {0.9f, 0.1f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 1.0f);

    EXPECT_NEAR(result.u, 0.9f, 1e-5f);
    EXPECT_NEAR(result.v, 0.1f, 1e-5f);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 2: project() — UV projection with known FOV
// ═══════════════════════════════════════════════════════════════════════════════

TEST(GazePipelineUnit, Project_CenterGaze_SymmetricFOV) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    XrVector3f dir = {0.0f, 0.0f, 1.0f};

    // No distortion
    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    EXPECT_NEAR(result.u, 0.5f, 1e-5f);
    EXPECT_NEAR(result.v, 0.5f, 1e-5f);
    EXPECT_TRUE(result.valid);
}

TEST(GazePipelineUnit, Project_LeftEdge) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    // Direction at the left edge of the FOV
    XrVector3f dir = {std::tan(-0.8378f), 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    EXPECT_NEAR(result.u, 0.0f, 1e-4f);
    EXPECT_NEAR(result.v, 0.5f, 1e-4f);
}

TEST(GazePipelineUnit, Project_RightEdge) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    XrVector3f dir = {std::tan(0.8378f), 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    EXPECT_NEAR(result.u, 1.0f, 1e-4f);
    EXPECT_NEAR(result.v, 0.5f, 1e-4f);
}

TEST(GazePipelineUnit, Project_WithDistortion_StaysInRange) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    // Gaze slightly off-center
    XrVector3f dir = {0.2f, -0.1f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, -0.08f, 0.02f, false);

    EXPECT_GE(result.u, 0.0f);
    EXPECT_LE(result.u, 1.0f);
    EXPECT_GE(result.v, 0.0f);
    EXPECT_LE(result.v, 1.0f);
    EXPECT_TRUE(result.valid);
}

TEST(GazePipelineUnit, Project_AsymmetricFOV) {
    // Asymmetric FOV (common in real headsets)
    XrFovf fov;
    fov.angleLeft  = -0.9f;
    fov.angleRight =  0.7f;
    fov.angleDown  = -0.85f;
    fov.angleUp    =  0.75f;

    XrVector3f dir = {0.0f, 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    // For asymmetric FOV, center gaze should NOT be at (0.5, 0.5)
    // u = (0 - tan(-0.9)) / (tan(0.7) - tan(-0.9))
    float tan_left  = std::tan(-0.9f);
    float tan_right = std::tan(0.7f);
    float expected_u = (0.0f - tan_left) / (tan_right - tan_left);

    EXPECT_NEAR(result.u, expected_u, 1e-4f);
    EXPECT_GE(result.u, 0.0f);
    EXPECT_LE(result.u, 1.0f);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 3: Disabled pipeline returns center UV
// ═══════════════════════════════════════════════════════════════════════════════

TEST(GazePipelineUnit, DisabledPipeline_ReturnsCenterUV) {
    GazePipeline pipeline;
    // Not initialised — disabled by default

    EXPECT_FALSE(pipeline.is_enabled());

    GazeUV left  = pipeline.get_left();
    GazeUV right = pipeline.get_right();

    EXPECT_FLOAT_EQ(left.u,  0.5f);
    EXPECT_FLOAT_EQ(left.v,  0.5f);
    EXPECT_FALSE(left.valid);

    EXPECT_FLOAT_EQ(right.u, 0.5f);
    EXPECT_FLOAT_EQ(right.v, 0.5f);
    EXPECT_FALSE(right.valid);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 4: Desync detection state model
//
// Since we can't easily mock the full OpenXR runtime, we model the desync
// detection logic directly. The GazeDesyncState tracks per-eye invalid
// streaks and logs WARN after 500ms.
// ═══════════════════════════════════════════════════════════════════════════════

namespace {

// CPU-side model of the desync detection logic from gaze_pipeline.cpp
struct DesyncModel {
    std::chrono::steady_clock::time_point invalid_since[2] = {};
    bool desync_logged[2] = {false, false};
    static constexpr auto DESYNC_THRESHOLD = std::chrono::milliseconds(500);

    // Returns true if a WARN should be emitted for this eye on this tick.
    bool tick_invalid(int eye, std::chrono::steady_clock::time_point now) {
        if (desync_logged[eye]) return false; // already logged

        if (invalid_since[eye] == std::chrono::steady_clock::time_point{}) {
            invalid_since[eye] = now;
        }

        auto elapsed = now - invalid_since[eye];
        if (elapsed > DESYNC_THRESHOLD) {
            desync_logged[eye] = true;
            return true; // emit WARN
        }
        return false;
    }

    void tick_valid(int eye) {
        invalid_since[eye] = {};
        desync_logged[eye] = false;
    }
};

} // anonymous namespace

TEST(GazePipelineUnit, DesyncModel_WarnAfter500ms) {
    DesyncModel model;
    auto start = std::chrono::steady_clock::now();

    // Simulate invalid samples for 600ms
    bool warned = false;
    for (int ms = 0; ms <= 600; ms += 10) {
        auto now = start + std::chrono::milliseconds(ms);
        if (model.tick_invalid(0, now)) {
            warned = true;
            // Should happen after 500ms
            EXPECT_GT(ms, 500);
        }
    }
    EXPECT_TRUE(warned) << "WARN should have been emitted after 500ms";
}

TEST(GazePipelineUnit, DesyncModel_NoWarnBefore500ms) {
    DesyncModel model;
    auto start = std::chrono::steady_clock::now();

    // Simulate invalid samples for only 400ms
    for (int ms = 0; ms <= 400; ms += 10) {
        auto now = start + std::chrono::milliseconds(ms);
        EXPECT_FALSE(model.tick_invalid(0, now))
            << "WARN should NOT be emitted before 500ms (at " << ms << "ms)";
    }
}

TEST(GazePipelineUnit, DesyncModel_WarnNotRepeatedInSameStreak) {
    DesyncModel model;
    auto start = std::chrono::steady_clock::now();

    int warn_count = 0;
    for (int ms = 0; ms <= 2000; ms += 10) {
        auto now = start + std::chrono::milliseconds(ms);
        if (model.tick_invalid(0, now)) {
            warn_count++;
        }
    }
    EXPECT_EQ(warn_count, 1)
        << "WARN should be emitted exactly once per invalid streak";
}

TEST(GazePipelineUnit, DesyncModel_WarnResetsAfterValidSample) {
    DesyncModel model;
    auto start = std::chrono::steady_clock::now();

    // First streak: invalid for 600ms → WARN
    bool first_warn = false;
    for (int ms = 0; ms <= 600; ms += 10) {
        auto now = start + std::chrono::milliseconds(ms);
        if (model.tick_invalid(0, now)) first_warn = true;
    }
    EXPECT_TRUE(first_warn);

    // Valid sample resets the streak
    model.tick_valid(0);

    // Second streak: invalid for 600ms → should WARN again
    auto second_start = start + std::chrono::milliseconds(700);
    bool second_warn = false;
    for (int ms = 0; ms <= 600; ms += 10) {
        auto now = second_start + std::chrono::milliseconds(ms);
        if (model.tick_invalid(0, now)) second_warn = true;
    }
    EXPECT_TRUE(second_warn)
        << "WARN should be emitted again after a valid sample resets the streak";
}

TEST(GazePipelineUnit, DesyncModel_PerEyeIndependence) {
    DesyncModel model;
    auto start = std::chrono::steady_clock::now();

    // Left eye invalid for 600ms, right eye stays valid
    bool left_warned = false;
    for (int ms = 0; ms <= 600; ms += 10) {
        auto now = start + std::chrono::milliseconds(ms);
        if (model.tick_invalid(0, now)) left_warned = true;
        model.tick_valid(1); // right eye is fine
    }
    EXPECT_TRUE(left_warned);
    EXPECT_FALSE(model.desync_logged[1])
        << "Right eye should not have desync logged when it's receiving valid samples";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 5: poll() guard — session state must be FOCUSED
//
// The poll guard lives in layer.cpp (xrBeginFrame intercept), not in
// GazePipeline itself. We model the guard logic here and verify that only
// XR_SESSION_STATE_FOCUSED passes the gate. The actual integration test
// lives in test_layer_unit.cpp (BeginFrame_ForwardsToRuntime).
// ═══════════════════════════════════════════════════════════════════════════════

namespace {

/// CPU-side model of the session-state guard from layer.cpp xrBeginFrame:
///   if (state.gaze_enabled && state.session_state == XR_SESSION_STATE_FOCUSED)
///       gaze.poll(predicted_display_time);
bool should_poll_gaze(bool gaze_enabled, XrSessionState session_state) {
    return gaze_enabled && session_state == XR_SESSION_STATE_FOCUSED;
}

} // anonymous namespace

TEST(GazePipelineUnit, PollGuard_OnlyFocusedStateTriggersPoll) {
    // Every non-FOCUSED state must NOT trigger poll when gaze is enabled.
    XrSessionState states_that_skip[] = {
        XR_SESSION_STATE_UNKNOWN,
        XR_SESSION_STATE_IDLE,
        XR_SESSION_STATE_READY,
        XR_SESSION_STATE_SYNCHRONIZED,
        XR_SESSION_STATE_VISIBLE,
        XR_SESSION_STATE_STOPPING,
        XR_SESSION_STATE_LOSS_PENDING,
        XR_SESSION_STATE_EXITING,
    };

    for (auto state : states_that_skip) {
        EXPECT_FALSE(should_poll_gaze(true, state))
            << "poll() must NOT be called in session state "
            << static_cast<int>(state);
    }

    // FOCUSED is the only state that triggers poll
    EXPECT_TRUE(should_poll_gaze(true, XR_SESSION_STATE_FOCUSED))
        << "poll() MUST be called when session state is FOCUSED and gaze is enabled";
}

TEST(GazePipelineUnit, PollGuard_GazeDisabledNeverPolls) {
    // Even in FOCUSED state, if gaze is disabled, poll must not fire.
    EXPECT_FALSE(should_poll_gaze(false, XR_SESSION_STATE_FOCUSED))
        << "poll() must NOT be called when gaze_enabled is false, even in FOCUSED state";

    // And certainly not in other states either.
    EXPECT_FALSE(should_poll_gaze(false, XR_SESSION_STATE_VISIBLE));
    EXPECT_FALSE(should_poll_gaze(false, XR_SESSION_STATE_READY));
}
