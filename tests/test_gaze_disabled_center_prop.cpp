// Feature: beyond-evo, Property 2: Gaze-disabled static center UV
// Validates: Requirements 3.4
//
// For any frame processed while the Gaze_Pipeline is disabled, the UV
// coordinate delivered to the VRS_Manager SHALL equal exactly (0.5, 0.5)
// for both eyes.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "gaze_pipeline.h"

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;

// ─────────────────────────────────────────────────────────────────────────────
// Property 2a: An uninitialised GazePipeline (init() never called) SHALL
// return center UV (0.5, 0.5) with valid == false for both eyes, regardless
// of how many "frames" are simulated.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeDisabledCenterUV, UninitPipelineReturnsCenterUV, ()) {
    const auto frame_count = *rc::gen::inRange(1, 200);

    GazePipeline pipeline;
    // Do NOT call init() — pipeline stays disabled.

    for (int i = 0; i < frame_count; ++i) {
        GazeUV left  = pipeline.get_left();
        GazeUV right = pipeline.get_right();

        RC_ASSERT(left.u  == 0.5f);
        RC_ASSERT(left.v  == 0.5f);
        RC_ASSERT(left.valid == false);

        RC_ASSERT(right.u == 0.5f);
        RC_ASSERT(right.v == 0.5f);
        RC_ASSERT(right.valid == false);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 2b: is_enabled() SHALL return false when init() has not been called.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeDisabledCenterUV, IsEnabledFalseWhenNotInitialised, ()) {
    // Generate a random "query count" to show the invariant holds at any point.
    const auto queries = *rc::gen::inRange(1, 50);

    GazePipeline pipeline;

    for (int i = 0; i < queries; ++i) {
        RC_ASSERT(pipeline.is_enabled() == false);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 2c: Left and right eyes SHALL return identical center UV when
// disabled — there must be no asymmetry.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(GazeDisabledCenterUV, LeftAndRightAreIdenticalWhenDisabled, ()) {
    const auto frame_count = *rc::gen::inRange(1, 100);

    GazePipeline pipeline;

    for (int i = 0; i < frame_count; ++i) {
        GazeUV left  = pipeline.get_left();
        GazeUV right = pipeline.get_right();

        RC_ASSERT(left.u == right.u);
        RC_ASSERT(left.v == right.v);
        RC_ASSERT(left.valid == right.valid);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete unit test: verify exact values once.
// ─────────────────────────────────────────────────────────────────────────────
TEST(GazeDisabledCenterUV, ExactCenterValues) {
    GazePipeline pipeline;

    GazeUV left  = pipeline.get_left();
    GazeUV right = pipeline.get_right();

    EXPECT_FLOAT_EQ(left.u,  0.5f);
    EXPECT_FLOAT_EQ(left.v,  0.5f);
    EXPECT_FALSE(left.valid);

    EXPECT_FLOAT_EQ(right.u, 0.5f);
    EXPECT_FLOAT_EQ(right.v, 0.5f);
    EXPECT_FALSE(right.valid);

    EXPECT_FALSE(pipeline.is_enabled());
}
