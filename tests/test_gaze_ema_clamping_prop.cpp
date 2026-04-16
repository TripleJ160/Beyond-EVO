// Feature: beyond-evo, Property 7: EMA clamping invariant
// Validates: Requirements 5.6
//
// For any valid input UV u, v ∈ [0.0, 1.0] and any α ∈ [0.0, 1.0], the
// EMA-smoothed output UV SHALL remain within [0.0, 1.0] × [0.0, 1.0].

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "gaze_pipeline.h"

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;

// ─────────────────────────────────────────────────────────────────────────────
// Property 7a: For any prev UV in [0,1], next UV in [0,1], and α in [0,1],
// the smoothed output SHALL remain within [0.0, 1.0] × [0.0, 1.0].
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAClampingInvariant, OutputWithinUnitSquare, ()) {
    const auto prev_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto prev_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto alpha = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV prev = {prev_u, prev_v, true};
    GazeUV next = {next_u, next_v, true};

    GazeUV result = GazePipeline::smooth(prev, next, alpha);

    RC_ASSERT(result.u >= 0.0f);
    RC_ASSERT(result.u <= 1.0f);
    RC_ASSERT(result.v >= 0.0f);
    RC_ASSERT(result.v <= 1.0f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 7b: Repeated EMA application (chained smooth calls) SHALL keep
// the output within [0,1] across any number of iterations.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAClampingInvariant, ChainedSmoothStaysInRange, ()) {
    const auto alpha = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto iterations = *rc::gen::inRange(1, 50);

    GazeUV current = {0.5f, 0.5f, true};

    for (int i = 0; i < iterations; ++i) {
        const auto nu = *rc::gen::map(rc::gen::inRange(0, 1001),
            [](int v) { return static_cast<float>(v) / 1000.0f; });
        const auto nv = *rc::gen::map(rc::gen::inRange(0, 1001),
            [](int v) { return static_cast<float>(v) / 1000.0f; });

        GazeUV next = {nu, nv, true};
        current = GazePipeline::smooth(current, next, alpha);

        RC_ASSERT(current.u >= 0.0f);
        RC_ASSERT(current.u <= 1.0f);
        RC_ASSERT(current.v >= 0.0f);
        RC_ASSERT(current.v <= 1.0f);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 7c: Boundary inputs (0.0 and 1.0) SHALL produce output in [0,1].
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAClampingInvariant, BoundaryInputsStayInRange, ()) {
    // Pick boundary values for prev and next
    const auto prev_u = *rc::gen::element(0.0f, 1.0f);
    const auto prev_v = *rc::gen::element(0.0f, 1.0f);
    const auto next_u = *rc::gen::element(0.0f, 1.0f);
    const auto next_v = *rc::gen::element(0.0f, 1.0f);
    const auto alpha = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV prev = {prev_u, prev_v, true};
    GazeUV next = {next_u, next_v, true};

    GazeUV result = GazePipeline::smooth(prev, next, alpha);

    RC_ASSERT(result.u >= 0.0f);
    RC_ASSERT(result.u <= 1.0f);
    RC_ASSERT(result.v >= 0.0f);
    RC_ASSERT(result.v <= 1.0f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete unit test: extreme corners.
// ─────────────────────────────────────────────────────────────────────────────
TEST(EMAClampingInvariant, ExtremeCorners) {
    // prev at (0,0), next at (1,1), alpha = 0.5
    GazeUV prev = {0.0f, 0.0f, true};
    GazeUV next = {1.0f, 1.0f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 0.5f);
    EXPECT_GE(result.u, 0.0f);
    EXPECT_LE(result.u, 1.0f);
    EXPECT_GE(result.v, 0.0f);
    EXPECT_LE(result.v, 1.0f);
    EXPECT_NEAR(result.u, 0.5f, 1e-5f);
    EXPECT_NEAR(result.v, 0.5f, 1e-5f);
}

TEST(EMAClampingInvariant, OppositeCorners) {
    // prev at (1,0), next at (0,1), alpha = 1.0
    GazeUV prev = {1.0f, 0.0f, true};
    GazeUV next = {0.0f, 1.0f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 1.0f);
    EXPECT_NEAR(result.u, 0.0f, 1e-5f);
    EXPECT_NEAR(result.v, 1.0f, 1e-5f);
}
