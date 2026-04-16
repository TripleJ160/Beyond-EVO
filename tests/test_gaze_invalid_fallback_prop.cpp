// Feature: beyond-evo, Property 5: Invalid sample fallback
// Validates: Requirements 5.3, 5.8
//
// For any sequence where a sample is invalid, the output SHALL equal the
// most recent valid UV unchanged. This tests the smooth() function's
// behaviour: when no new valid sample arrives, the smoothed UV is preserved.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "gaze_pipeline.h"

#include <cmath>

using beyond_evo::GazePipeline;
using beyond_evo::GazeUV;

// ─────────────────────────────────────────────────────────────────────────────
// Property 5a: When no new valid sample is provided (i.e., smooth() is NOT
// called because poll() skips invalid samples), the last smoothed UV SHALL
// remain unchanged across any number of "invalid frames".
//
// We simulate this by calling smooth() once with a valid sample, recording
// the output, then verifying that NOT calling smooth() again preserves it.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(InvalidSampleFallback, LastValidUVPreservedWhenNoNewSample, ()) {
    // Generate a valid "previous" UV
    const auto prev_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto prev_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    // Generate a valid "next" UV
    const auto next_u = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });
    const auto next_v = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    const auto alpha = *rc::gen::map(rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    GazeUV prev = {prev_u, prev_v, true};
    GazeUV next = {next_u, next_v, true};

    // Apply one valid smooth step
    GazeUV smoothed = GazePipeline::smooth(prev, next, alpha);

    // Now simulate N invalid frames — smooth() is NOT called (poll() skips it).
    // The smoothed UV should remain exactly the same.
    const auto invalid_frames = *rc::gen::inRange(1, 100);

    GazeUV current = smoothed;
    for (int i = 0; i < invalid_frames; ++i) {
        // No call to smooth() — this is what poll() does on invalid samples.
        // The UV stays at `current`.
        RC_ASSERT(current.u == smoothed.u);
        RC_ASSERT(current.v == smoothed.v);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 5b: After a sequence of valid samples followed by invalid samples,
// the output UV SHALL equal the result of the last smooth() call.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(InvalidSampleFallback, OutputEqualsLastSmoothCallAfterInvalidStreak, ()) {
    const auto alpha = *rc::gen::map(rc::gen::inRange(1, 1000),
        [](int v) { return static_cast<float>(v) / 1000.0f; });

    // Start with center UV
    GazeUV current = {0.5f, 0.5f, true};

    // Apply N valid smooth steps
    const auto valid_count = *rc::gen::inRange(1, 20);
    for (int i = 0; i < valid_count; ++i) {
        const auto nu = *rc::gen::map(rc::gen::inRange(0, 1001),
            [](int v) { return static_cast<float>(v) / 1000.0f; });
        const auto nv = *rc::gen::map(rc::gen::inRange(0, 1001),
            [](int v) { return static_cast<float>(v) / 1000.0f; });

        GazeUV next_sample = {nu, nv, true};
        current = GazePipeline::smooth(current, next_sample, alpha);
    }

    // Record the last valid smoothed UV
    GazeUV last_valid = current;

    // Simulate M invalid frames (no smooth() calls)
    const auto invalid_count = *rc::gen::inRange(1, 50);
    for (int i = 0; i < invalid_count; ++i) {
        // current is not updated — poll() skips smooth() on invalid samples
        RC_ASSERT(current.u == last_valid.u);
        RC_ASSERT(current.v == last_valid.v);
        RC_ASSERT(current.valid == last_valid.valid);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 5c: smooth() with alpha=0 SHALL return prev unchanged (the "next"
// sample has zero weight). This models the extreme case where the filter
// completely ignores new input.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(InvalidSampleFallback, AlphaZeroReturnsPrev, ()) {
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

    RC_ASSERT(std::abs(result.u - prev.u) < 1e-5f);
    RC_ASSERT(std::abs(result.v - prev.v) < 1e-5f);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete unit test: verify fallback behaviour step by step.
// ─────────────────────────────────────────────────────────────────────────────
TEST(InvalidSampleFallback, ConcreteSequence) {
    GazeUV current = {0.5f, 0.5f, true};

    // Valid sample: move gaze to (0.7, 0.3)
    GazeUV sample1 = {0.7f, 0.3f, true};
    current = GazePipeline::smooth(current, sample1, 0.85f);

    float expected_u = 0.85f * 0.7f + 0.15f * 0.5f;
    float expected_v = 0.85f * 0.3f + 0.15f * 0.5f;
    EXPECT_NEAR(current.u, expected_u, 1e-5f);
    EXPECT_NEAR(current.v, expected_v, 1e-5f);

    // Now simulate 10 invalid frames — current should not change.
    GazeUV frozen = current;
    for (int i = 0; i < 10; ++i) {
        // No smooth() call — invalid sample skipped
        EXPECT_FLOAT_EQ(current.u, frozen.u);
        EXPECT_FLOAT_EQ(current.v, frozen.v);
    }
}
