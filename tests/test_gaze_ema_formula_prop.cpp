// Feature: beyond-evo, Property 6: EMA formula correctness
// Validates: Requirements 5.4
//
// For any prev UV, next UV, and α ∈ [0.0, 1.0], the smoothed output SHALL
// equal α * next + (1 − α) * prev component-wise.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "gaze_pipeline.h"

#include <cmath>

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;

// ─────────────────────────────────────────────────────────────────────────────
// Property 6a: For any prev, next UV in [0,1] and α in [0,1], the smoothed
// output SHALL equal α * next + (1 − α) * prev component-wise within float
// epsilon (~1e-5).
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAFormulaCorrectness, MatchesAlphaBlend, ()) {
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

    float expected_u = alpha * next_u + (1.0f - alpha) * prev_u;
    float expected_v = alpha * next_v + (1.0f - alpha) * prev_v;

    // Since inputs are in [0,1], the expected output is also in [0,1],
    // so clamping should not alter the result.
    RC_ASSERT(std::abs(result.u - expected_u) < 1e-5f);
    RC_ASSERT(std::abs(result.v - expected_v) < 1e-5f);
    RC_ASSERT(result.valid == true);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 6b: α = 1.0 SHALL return next exactly (full weight on new sample).
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAFormulaCorrectness, AlphaOneReturnsNext, ()) {
    const auto prev_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto prev_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV prev = {prev_u, prev_v, true};
    GazeUV next = {next_u, next_v, true};

    GazeUV result = GazePipeline::smooth(prev, next, 1.0f);

    RC_ASSERT(std::abs(result.u - next_u) < 1e-5f);
    RC_ASSERT(std::abs(result.v - next_v) < 1e-5f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 6c: α = 0.0 SHALL return prev exactly (zero weight on new sample).
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAFormulaCorrectness, AlphaZeroReturnsPrev, ()) {
    const auto prev_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto prev_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV prev = {prev_u, prev_v, true};
    GazeUV next = {next_u, next_v, true};

    GazeUV result = GazePipeline::smooth(prev, next, 0.0f);

    RC_ASSERT(std::abs(result.u - prev_u) < 1e-5f);
    RC_ASSERT(std::abs(result.v - prev_v) < 1e-5f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 6d: smooth() output SHALL always have valid == true.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(EMAFormulaCorrectness, OutputAlwaysValid, ()) {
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

    GazeUV prev = {prev_u, prev_v, false}; // even if prev is invalid
    GazeUV next = {next_u, next_v, true};

    GazeUV result = GazePipeline::smooth(prev, next, alpha);
    RC_ASSERT(result.valid == true);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete unit test: verify with known values.
// ─────────────────────────────────────────────────────────────────────────────
TEST(EMAFormulaCorrectness, ConcreteValues) {
    GazeUV prev = {0.3f, 0.7f, true};
    GazeUV next = {0.8f, 0.2f, true};
    float alpha = 0.85f;

    GazeUV result = GazePipeline::smooth(prev, next, alpha);

    float expected_u = 0.85f * 0.8f + 0.15f * 0.3f; // 0.68 + 0.045 = 0.725
    float expected_v = 0.85f * 0.2f + 0.15f * 0.7f; // 0.17 + 0.105 = 0.275

    EXPECT_NEAR(result.u, expected_u, 1e-5f);
    EXPECT_NEAR(result.v, expected_v, 1e-5f);
    EXPECT_TRUE(result.valid);
}

TEST(EMAFormulaCorrectness, IdenticalPrevAndNext) {
    GazeUV prev = {0.42f, 0.58f, true};
    GazeUV next = {0.42f, 0.58f, true};

    GazeUV result = GazePipeline::smooth(prev, next, 0.85f);

    // When prev == next, output should equal both regardless of alpha
    EXPECT_NEAR(result.u, 0.42f, 1e-5f);
    EXPECT_NEAR(result.v, 0.58f, 1e-5f);
}
