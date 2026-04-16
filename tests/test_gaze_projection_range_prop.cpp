// Feature: beyond-evo, Property 4: Gaze projection range
// Validates: Requirements 5.2
//
// For any valid gaze direction within the eye's FOV and any valid XrFovf,
// the projected UV SHALL lie within [0.0, 1.0] × [0.0, 1.0].

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "gaze_pipeline.h"

#include <cmath>

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;

// ─────────────────────────────────────────────────────────────────────────────
// Property 4a: For any forward-facing gaze direction within the FOV and any
// valid XrFovf, the projected UV SHALL lie within [0.0, 1.0] × [0.0, 1.0]
// with distortion correction enabled.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeProjectionRange, WithinFOV_WithDistortion_UVInRange, ()) {
    // Generate a valid asymmetric FOV with reasonable angles (radians).
    // angleLeft < 0, angleRight > 0, angleDown < 0, angleUp > 0.
    const auto angle_left  = *rc::gen::map(rc::gen::inRange(-1200, -100),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_right = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_down  = *rc::gen::map(rc::gen::inRange(-1200, -100),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_up    = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    XrFovf fov;
    fov.angleLeft  = angle_left;
    fov.angleRight = angle_right;
    fov.angleDown  = angle_down;
    fov.angleUp    = angle_up;

    // Generate a direction WITHIN the FOV.
    // dir.z > 0 (forward-facing), and dir.x/dir.z and dir.y/dir.z within
    // the tangent bounds of the FOV.
    const float tan_left  = std::tan(fov.angleLeft);
    const float tan_right = std::tan(fov.angleRight);
    const float tan_down  = std::tan(fov.angleDown);
    const float tan_up    = std::tan(fov.angleUp);

    // Generate t parameters in [0, 1] to interpolate within the FOV.
    const auto tx = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto ty = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    // Construct direction within FOV bounds.
    XrVector3f dir;
    dir.z = 1.0f; // forward
    dir.x = tan_left + tx * (tan_right - tan_left);
    dir.y = tan_down + ty * (tan_up    - tan_down);

    // Reasonable distortion coefficients for Beyond 2e pancake lens.
    const auto k1 = *rc::gen::map(rc::gen::inRange(-200, 0),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto k2 = *rc::gen::map(rc::gen::inRange(0, 100),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV result = GazePipeline::project(dir, fov, k1, k2, false);

    RC_ASSERT(result.u >= 0.0f);
    RC_ASSERT(result.u <= 1.0f);
    RC_ASSERT(result.v >= 0.0f);
    RC_ASSERT(result.v <= 1.0f);
    RC_ASSERT(result.valid == true);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 4b: Same as 4a but with skip_distortion = true.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeProjectionRange, WithinFOV_NoDistortion_UVInRange, ()) {
    const auto angle_left  = *rc::gen::map(rc::gen::inRange(-1200, -100),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_right = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_down  = *rc::gen::map(rc::gen::inRange(-1200, -100),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto angle_up    = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    XrFovf fov;
    fov.angleLeft  = angle_left;
    fov.angleRight = angle_right;
    fov.angleDown  = angle_down;
    fov.angleUp    = angle_up;

    const float tan_left  = std::tan(fov.angleLeft);
    const float tan_right = std::tan(fov.angleRight);
    const float tan_down  = std::tan(fov.angleDown);
    const float tan_up    = std::tan(fov.angleUp);

    const auto tx = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto ty = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    XrVector3f dir;
    dir.z = 1.0f;
    dir.x = tan_left + tx * (tan_right - tan_left);
    dir.y = tan_down + ty * (tan_up    - tan_down);

    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    RC_ASSERT(result.u >= 0.0f);
    RC_ASSERT(result.u <= 1.0f);
    RC_ASSERT(result.v >= 0.0f);
    RC_ASSERT(result.v <= 1.0f);
    RC_ASSERT(result.valid == true);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 4c: Center gaze direction (straight ahead) SHALL project to
// approximately (0.5, 0.5) for any symmetric FOV with skip_distortion.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeProjectionRange, CenterGazeProjectsToCenter_SymmetricFOV, ()) {
    // Symmetric FOV: angleLeft == -angleRight, angleDown == -angleUp
    const auto half_h = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto half_v = *rc::gen::map(rc::gen::inRange(100, 1200),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    XrFovf fov;
    fov.angleLeft  = -half_h;
    fov.angleRight =  half_h;
    fov.angleDown  = -half_v;
    fov.angleUp    =  half_v;

    // Straight-ahead direction
    XrVector3f dir = {0.0f, 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, 0.0f, 0.0f, true);

    // Should be exactly 0.5 for symmetric FOV with center gaze
    RC_ASSERT(std::abs(result.u - 0.5f) < 1e-5f);
    RC_ASSERT(std::abs(result.v - 0.5f) < 1e-5f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete unit test: Beyond 2e typical FOV (~96° symmetric).
// ─────────────────────────────────────────────────────────────────────────────
TEST(GazeProjectionRange, Beyond2e_CenterGaze) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    XrVector3f dir = {0.0f, 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, -0.08f, 0.02f, false);

    EXPECT_GE(result.u, 0.0f);
    EXPECT_LE(result.u, 1.0f);
    EXPECT_GE(result.v, 0.0f);
    EXPECT_LE(result.v, 1.0f);
    EXPECT_NEAR(result.u, 0.5f, 0.01f);
    EXPECT_NEAR(result.v, 0.5f, 0.01f);
    EXPECT_TRUE(result.valid);
}

TEST(GazeProjectionRange, Beyond2e_CornerGaze) {
    XrFovf fov;
    fov.angleLeft  = -0.8378f;
    fov.angleRight =  0.8378f;
    fov.angleDown  = -0.8378f;
    fov.angleUp    =  0.8378f;

    // Gaze at the right edge of the FOV
    XrVector3f dir = {std::tan(0.8378f), 0.0f, 1.0f};

    GazeUV result = GazePipeline::project(dir, fov, -0.08f, 0.02f, false);

    EXPECT_GE(result.u, 0.0f);
    EXPECT_LE(result.u, 1.0f);
    EXPECT_GE(result.v, 0.0f);
    EXPECT_LE(result.v, 1.0f);
    EXPECT_TRUE(result.valid);
}
