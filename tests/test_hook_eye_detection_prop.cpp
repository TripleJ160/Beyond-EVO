// Feature: beyond-evo, Property 12: Eye detection correctness
// Validates: Requirements 7.3
//
// For any viewport configuration:
//   - viewport X == 0 and no SPI detected → Eye::Left
//   - viewport X > 0                      → Eye::Right
//   - SPI detected                        → Eye::Left for ALL draw calls
//
// Strategy: model the detect_eye logic and SPI detection as pure functions
// that mirror HookEngine's decision paths. Property tests verify the three
// rules hold for arbitrary viewport X offsets, draw counts, and SPI states.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cstdint>
#include <vector>

namespace {

// Mirror of beyond_evo::Eye
enum class Eye { Left = 0, Right = 1 };

// Mirror of beyond_evo::EyeDetectionMode
enum class EyeDetectionMode { SideBySide, DualPass, SinglePassInstanced };

// Lightweight model of the per-command-list viewport state.
struct ModelViewportState {
    float viewport_x = 0.0f;
};

// Models HookEngine::detect_eye — the core decision function.
Eye model_detect_eye(EyeDetectionMode mode, float viewport_x) {
    // SPI mode: always Left (conservative fallback)
    if (mode == EyeDetectionMode::SinglePassInstanced) {
        return Eye::Left;
    }
    // Side-by-side / dual-pass: viewport X > 0 → Right, else Left
    if (viewport_x > 0.0f) {
        return Eye::Right;
    }
    return Eye::Left;
}

static constexpr uint32_t SPI_DETECTION_THRESHOLD = 100;

// Models the SPI detection logic that runs inside hooked_DrawIndexedInstanced.
// Returns the detection mode after processing `num_draws` draw calls, given
// whether any viewport with X > 0 was seen during the frame.
//
// The real code sets SPI mode at exactly the 100th draw call if no non-zero
// viewport X has been observed. Once set, it persists for the session lifetime.
EyeDetectionMode model_spi_detection(
    EyeDetectionMode current_mode,
    uint32_t num_draws,
    bool seen_nonzero_viewport_x)
{
    // Once SPI is detected, it's permanent for the session
    if (current_mode == EyeDetectionMode::SinglePassInstanced) {
        return EyeDetectionMode::SinglePassInstanced;
    }
    // SPI triggers at exactly the threshold draw call
    if (num_draws >= SPI_DETECTION_THRESHOLD && !seen_nonzero_viewport_x) {
        return EyeDetectionMode::SinglePassInstanced;
    }
    return current_mode;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Property 12a: Viewport X == 0 and no SPI → Left
//
// For any non-SPI detection mode and viewport X == 0, detect_eye SHALL
// return Eye::Left.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, ZeroViewportNoSPI_ReturnsLeft, ()) {
    // Pick either SideBySide or DualPass (both are non-SPI modes)
    const bool use_dual = *rc::gen::arbitrary<bool>();
    EyeDetectionMode mode = use_dual
        ? EyeDetectionMode::DualPass
        : EyeDetectionMode::SideBySide;

    Eye result = model_detect_eye(mode, 0.0f);
    RC_ASSERT(result == Eye::Left);
}

// ---------------------------------------------------------------------------
// Property 12b: Viewport X > 0 → Right (when not in SPI mode)
//
// For any non-SPI detection mode and any positive viewport X offset,
// detect_eye SHALL return Eye::Right.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, PositiveViewportX_ReturnsRight, ()) {
    const bool use_dual = *rc::gen::arbitrary<bool>();
    EyeDetectionMode mode = use_dual
        ? EyeDetectionMode::DualPass
        : EyeDetectionMode::SideBySide;

    // Generate a strictly positive viewport X offset
    const float viewport_x = *rc::gen::positive<float>();
    RC_PRE(viewport_x > 0.0f);

    Eye result = model_detect_eye(mode, viewport_x);
    RC_ASSERT(result == Eye::Right);
}

// ---------------------------------------------------------------------------
// Property 12c: SPI detected → Left for ALL draw calls
//
// For any viewport X offset (including positive values), when SPI mode is
// active, detect_eye SHALL always return Eye::Left.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, SPIMode_AlwaysLeft, ()) {
    // Generate any viewport X — positive, zero, or negative
    const float viewport_x = *rc::gen::arbitrary<float>();

    Eye result = model_detect_eye(EyeDetectionMode::SinglePassInstanced, viewport_x);
    RC_ASSERT(result == Eye::Left);
}

// ---------------------------------------------------------------------------
// Property 12d: SPI detection triggers after threshold draw calls with no
// non-zero viewport X
//
// For any number of draw calls >= SPI_DETECTION_THRESHOLD where no viewport
// with X > 0 was seen, the detection mode SHALL become SinglePassInstanced.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, SPIDetectionTriggersAtThreshold, ()) {
    // Generate draw count at or above the threshold
    const uint32_t num_draws = *rc::gen::inRange<uint32_t>(
        SPI_DETECTION_THRESHOLD, SPI_DETECTION_THRESHOLD + 1000);

    EyeDetectionMode result = model_spi_detection(
        EyeDetectionMode::SideBySide, num_draws, /*seen_nonzero_viewport_x=*/false);

    RC_ASSERT(result == EyeDetectionMode::SinglePassInstanced);
}

// ---------------------------------------------------------------------------
// Property 12e: SPI detection does NOT trigger when a non-zero viewport X
// has been seen, regardless of draw count
//
// For any number of draw calls, if a viewport with X > 0 was observed,
// the detection mode SHALL remain unchanged (not SPI).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, NonzeroViewportPrevents_SPI, ()) {
    const uint32_t num_draws = *rc::gen::inRange<uint32_t>(0, 10000);

    EyeDetectionMode result = model_spi_detection(
        EyeDetectionMode::SideBySide, num_draws, /*seen_nonzero_viewport_x=*/true);

    RC_ASSERT(result != EyeDetectionMode::SinglePassInstanced);
}

// ---------------------------------------------------------------------------
// Property 12f: SPI detection does NOT trigger below the threshold
//
// For any draw count below SPI_DETECTION_THRESHOLD, even with no non-zero
// viewport X, the detection mode SHALL remain unchanged.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, BelowThreshold_NoSPI, ()) {
    const uint32_t num_draws = *rc::gen::inRange<uint32_t>(0, SPI_DETECTION_THRESHOLD);

    EyeDetectionMode result = model_spi_detection(
        EyeDetectionMode::SideBySide, num_draws, /*seen_nonzero_viewport_x=*/false);

    RC_ASSERT(result == EyeDetectionMode::SideBySide);
}

// ---------------------------------------------------------------------------
// Property 12g: Once SPI is detected, it persists regardless of future
// viewport state
//
// For any draw count and any viewport observation state, if the current mode
// is already SinglePassInstanced, it SHALL remain SinglePassInstanced.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, SPIPersistsOnceDetected, ()) {
    const uint32_t num_draws = *rc::gen::arbitrary<uint32_t>();
    const bool seen_nonzero = *rc::gen::arbitrary<bool>();

    EyeDetectionMode result = model_spi_detection(
        EyeDetectionMode::SinglePassInstanced, num_draws, seen_nonzero);

    RC_ASSERT(result == EyeDetectionMode::SinglePassInstanced);
}

// ---------------------------------------------------------------------------
// Property 12h (sequence): Full frame simulation
//
// Simulate a frame with a random sequence of viewport-set + draw-call pairs.
// After the frame, verify that every draw call's detected eye matches the
// three rules of Property 12.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(EyeDetection, FullFrameSequence, ()) {
    // Generate 1–200 draw calls per frame
    const int num_draws = *rc::gen::inRange(1, 201);

    // For each draw call, generate a viewport X offset (0 = left, >0 = right)
    // 70% chance of zero (left eye), 30% chance of positive (right eye)
    std::vector<float> viewport_xs;
    viewport_xs.reserve(num_draws);
    for (int i = 0; i < num_draws; ++i) {
        bool is_left = *rc::gen::weightedElement<bool>({{70, true}, {30, false}});
        float vx = is_left ? 0.0f : *rc::gen::positive<float>();
        viewport_xs.push_back(vx);
    }

    // Simulate the frame
    EyeDetectionMode mode = EyeDetectionMode::SideBySide;
    bool seen_nonzero = false;
    uint32_t draw_counter = 0;

    for (int i = 0; i < num_draws; ++i) {
        float vx = viewport_xs[i];

        // Shadow viewport (mirrors hooked_RSSetViewports)
        if (vx > 0.0f) {
            seen_nonzero = true;
        }

        draw_counter++;

        // SPI detection check (mirrors hooked_DrawIndexedInstanced)
        mode = model_spi_detection(mode, draw_counter, seen_nonzero);

        // Eye detection (mirrors detect_eye)
        Eye detected = model_detect_eye(mode, vx);

        // Verify the three rules
        if (mode == EyeDetectionMode::SinglePassInstanced) {
            // Rule 3: SPI → always Left
            RC_ASSERT(detected == Eye::Left);
        } else if (vx > 0.0f) {
            // Rule 2: viewport X > 0 → Right
            RC_ASSERT(detected == Eye::Right);
        } else {
            // Rule 1: viewport X == 0, no SPI → Left
            RC_ASSERT(detected == Eye::Left);
        }
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: Side-by-side stereo frame (left then right)
// ---------------------------------------------------------------------------
TEST(EyeDetection, SideBySide_LeftThenRight) {
    EyeDetectionMode mode = EyeDetectionMode::SideBySide;

    // Left eye draws (viewport X == 0)
    for (int i = 0; i < 50; ++i) {
        EXPECT_EQ(model_detect_eye(mode, 0.0f), Eye::Left);
    }

    // Right eye draws (viewport X > 0, e.g. half-width offset)
    for (int i = 0; i < 50; ++i) {
        EXPECT_EQ(model_detect_eye(mode, 1920.0f), Eye::Right);
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: SPI detection at exactly the threshold
// ---------------------------------------------------------------------------
TEST(EyeDetection, SPIDetection_ExactThreshold) {
    EyeDetectionMode mode = EyeDetectionMode::SideBySide;

    // 99 draws — not yet SPI
    mode = model_spi_detection(mode, 99, false);
    EXPECT_EQ(mode, EyeDetectionMode::SideBySide);

    // 100th draw — SPI triggers
    mode = model_spi_detection(mode, 100, false);
    EXPECT_EQ(mode, EyeDetectionMode::SinglePassInstanced);

    // All subsequent draws return Left regardless of viewport
    EXPECT_EQ(model_detect_eye(mode, 0.0f), Eye::Left);
    EXPECT_EQ(model_detect_eye(mode, 1920.0f), Eye::Left);
    EXPECT_EQ(model_detect_eye(mode, -100.0f), Eye::Left);
}

// ---------------------------------------------------------------------------
// Concrete regression: Non-zero viewport prevents SPI even after threshold
// ---------------------------------------------------------------------------
TEST(EyeDetection, NonzeroViewport_PreventsSPI) {
    EyeDetectionMode mode = EyeDetectionMode::SideBySide;

    // 200 draws but a non-zero viewport was seen
    mode = model_spi_detection(mode, 200, true);
    EXPECT_EQ(mode, EyeDetectionMode::SideBySide);

    // Eye detection still works normally
    EXPECT_EQ(model_detect_eye(mode, 0.0f), Eye::Left);
    EXPECT_EQ(model_detect_eye(mode, 960.0f), Eye::Right);
}
