// Feature: beyond-evo, Property 23: SPI fallback applies left-eye SRI to all draw calls
// Validates: Requirements 7.2, 7.3
//
// For any frame after SPI detection, every intercepted draw call SHALL have
// the left-eye SRI bound regardless of viewport state.
//
// Strategy: model the HookEngine's SPI detection + draw interception as pure
// functions. Once SPI mode is active, every draw call must bind the left-eye
// SRI — never the right-eye SRI, never nullptr (when SRI is ready), and the
// viewport X offset must be irrelevant to the SRI selection.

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

static constexpr uint32_t SPI_DETECTION_THRESHOLD = 100;

// Per-command-list cached state (mirrors CmdListState).
struct ModelCmdListState {
    uintptr_t bound_sri  = 0;  // 0 == nullptr
    Eye       current_eye = Eye::Left;
    float     viewport_x  = 0.0f;
};

// Models HookEngine::detect_eye.
Eye model_detect_eye(EyeDetectionMode mode, float viewport_x) {
    if (mode == EyeDetectionMode::SinglePassInstanced)
        return Eye::Left;
    if (viewport_x > 0.0f)
        return Eye::Right;
    return Eye::Left;
}

// Models SPI detection logic.
EyeDetectionMode model_spi_detection(
    EyeDetectionMode current_mode,
    uint32_t num_draws,
    bool seen_nonzero_viewport_x)
{
    if (current_mode == EyeDetectionMode::SinglePassInstanced)
        return EyeDetectionMode::SinglePassInstanced;
    if (num_draws >= SPI_DETECTION_THRESHOLD && !seen_nonzero_viewport_x)
        return EyeDetectionMode::SinglePassInstanced;
    return current_mode;
}

// Record of what SRI was bound for a draw call.
struct DrawRecord {
    uintptr_t sri_bound;   // SRI pointer that was set (or already cached)
    Eye       detected_eye;
    float     viewport_x;
};

// Models the full hooked_DrawIndexedInstanced logic including SRI selection.
// left_sri / right_sri are the per-eye SRI resource pointers from VRSManager.
DrawRecord model_hooked_draw(
    EyeDetectionMode mode,
    float viewport_x,
    uintptr_t left_sri,
    uintptr_t right_sri,
    ModelCmdListState& cache)
{
    Eye eye = model_detect_eye(mode, viewport_x);
    uintptr_t target_sri = (eye == Eye::Left) ? left_sri : right_sri;

    // If SRI not ready, skip bind — draw unchanged
    if (target_sri == 0) {
        return {cache.bound_sri, eye, viewport_x};
    }

    // State cache: only call RSSetShadingRateImage when SRI changes
    if (cache.bound_sri != target_sri) {
        cache.bound_sri = target_sri;
    }
    cache.current_eye = eye;
    cache.viewport_x  = viewport_x;

    return {cache.bound_sri, eye, viewport_x};
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Property 23a: After SPI detection, every draw call binds the left-eye SRI
//
// For any non-zero left-eye SRI, any viewport X offset, and SPI mode active,
// the SRI bound after the draw SHALL equal the left-eye SRI.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, AlwaysBindsLeftEyeSRI, ()) {
    const auto left_sri  = *rc::gen::nonZero<uintptr_t>();
    const auto right_sri = *rc::gen::nonZero<uintptr_t>();
    RC_PRE(left_sri != right_sri);

    // Any viewport X — positive, zero, or negative
    const float viewport_x = *rc::gen::arbitrary<float>();

    ModelCmdListState cache;
    auto record = model_hooked_draw(
        EyeDetectionMode::SinglePassInstanced,
        viewport_x, left_sri, right_sri, cache);

    RC_ASSERT(record.sri_bound == left_sri);
}

// ---------------------------------------------------------------------------
// Property 23b: After SPI detection, detected eye is always Left
//
// For any viewport X offset, when SPI mode is active, the detected eye
// SHALL be Eye::Left.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, DetectedEyeAlwaysLeft, ()) {
    const float viewport_x = *rc::gen::arbitrary<float>();

    Eye eye = model_detect_eye(EyeDetectionMode::SinglePassInstanced, viewport_x);
    RC_ASSERT(eye == Eye::Left);
}

// ---------------------------------------------------------------------------
// Property 23c: Right-eye SRI is never selected in SPI mode
//
// For any distinct left/right SRI pointers and any sequence of draw calls
// with arbitrary viewport offsets, the right-eye SRI SHALL never be bound.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, RightEyeSRINeverBound, ()) {
    const auto left_sri  = *rc::gen::nonZero<uintptr_t>();
    const auto right_sri = *rc::gen::nonZero<uintptr_t>();
    RC_PRE(left_sri != right_sri);

    const int num_draws = *rc::gen::inRange(1, 201);
    ModelCmdListState cache;

    for (int i = 0; i < num_draws; ++i) {
        const float vx = *rc::gen::arbitrary<float>();
        auto record = model_hooked_draw(
            EyeDetectionMode::SinglePassInstanced,
            vx, left_sri, right_sri, cache);

        RC_ASSERT(record.sri_bound != right_sri);
    }
}

// ---------------------------------------------------------------------------
// Property 23d: Full frame simulation — SPI triggers mid-frame, all
// subsequent draws use left-eye SRI
//
// Simulate a frame where SPI detection triggers at draw 100. Every draw
// call from that point onward SHALL bind the left-eye SRI regardless of
// viewport state.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, MidFrameTransitionToSPI, ()) {
    const auto left_sri  = *rc::gen::nonZero<uintptr_t>();
    const auto right_sri = *rc::gen::nonZero<uintptr_t>();
    RC_PRE(left_sri != right_sri);

    // Generate 101–300 draw calls (enough to trigger SPI at draw 100)
    const int num_draws = *rc::gen::inRange(
        static_cast<int>(SPI_DETECTION_THRESHOLD + 1), 301);

    EyeDetectionMode mode = EyeDetectionMode::SideBySide;
    bool seen_nonzero = false;
    uint32_t draw_counter = 0;
    ModelCmdListState cache;

    for (int i = 0; i < num_draws; ++i) {
        // All viewport X == 0 (no non-zero seen → SPI will trigger)
        const float vx = 0.0f;
        draw_counter++;

        mode = model_spi_detection(mode, draw_counter, seen_nonzero);

        auto record = model_hooked_draw(
            mode, vx, left_sri, right_sri, cache);

        // After SPI triggers, every draw must use left-eye SRI
        if (mode == EyeDetectionMode::SinglePassInstanced) {
            RC_ASSERT(record.sri_bound == left_sri);
            RC_ASSERT(record.detected_eye == Eye::Left);
        }
    }
}

// ---------------------------------------------------------------------------
// Property 23e: SPI mode persists across frames — once detected, all draws
// in subsequent frames also use left-eye SRI
//
// For any number of frames after SPI detection, every draw call SHALL bind
// the left-eye SRI.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, PersistsAcrossFrames, ()) {
    const auto left_sri  = *rc::gen::nonZero<uintptr_t>();
    const auto right_sri = *rc::gen::nonZero<uintptr_t>();
    RC_PRE(left_sri != right_sri);

    const int num_frames = *rc::gen::inRange(2, 11);

    // SPI already detected from a previous frame
    EyeDetectionMode mode = EyeDetectionMode::SinglePassInstanced;

    for (int frame = 0; frame < num_frames; ++frame) {
        ModelCmdListState cache;  // fresh cache per frame (after Reset)
        const int draws_per_frame = *rc::gen::inRange(1, 101);

        for (int d = 0; d < draws_per_frame; ++d) {
            // Mix of viewport offsets — should be irrelevant in SPI mode
            const float vx = *rc::gen::element(0.0f, 960.0f, 1920.0f, -100.0f);

            auto record = model_hooked_draw(
                mode, vx, left_sri, right_sri, cache);

            RC_ASSERT(record.sri_bound == left_sri);
            RC_ASSERT(record.detected_eye == Eye::Left);
        }
    }
}

// ---------------------------------------------------------------------------
// Property 23f: Viewport X > 0 appearing AFTER SPI detection does not
// revert to side-by-side mode
//
// Once SPI is detected, even if a viewport with X > 0 appears later,
// the mode SHALL remain SinglePassInstanced and left-eye SRI SHALL be used.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SPIFallback, LateNonzeroViewportDoesNotRevert, ()) {
    const auto left_sri  = *rc::gen::nonZero<uintptr_t>();
    const auto right_sri = *rc::gen::nonZero<uintptr_t>();
    RC_PRE(left_sri != right_sri);

    // SPI already active
    EyeDetectionMode mode = EyeDetectionMode::SinglePassInstanced;

    // Generate a positive viewport X
    const float positive_vx = *rc::gen::positive<float>();
    RC_PRE(positive_vx > 0.0f);

    // Even with seen_nonzero = true, SPI persists
    mode = model_spi_detection(mode, 200, /*seen_nonzero_viewport_x=*/true);
    RC_ASSERT(mode == EyeDetectionMode::SinglePassInstanced);

    ModelCmdListState cache;
    auto record = model_hooked_draw(
        mode, positive_vx, left_sri, right_sri, cache);

    RC_ASSERT(record.sri_bound == left_sri);
    RC_ASSERT(record.detected_eye == Eye::Left);
}

// ---------------------------------------------------------------------------
// Concrete regression: SPI mode — 50 draws with mixed viewports
// ---------------------------------------------------------------------------
TEST(SPIFallback, MixedViewports_AllBindLeftSRI) {
    constexpr uintptr_t left_sri  = 0xAAAA0001;
    constexpr uintptr_t right_sri = 0xBBBB0002;

    ModelCmdListState cache;
    const float viewports[] = {0.0f, 960.0f, 0.0f, 1920.0f, -50.0f};

    for (int i = 0; i < 50; ++i) {
        float vx = viewports[i % 5];
        auto record = model_hooked_draw(
            EyeDetectionMode::SinglePassInstanced,
            vx, left_sri, right_sri, cache);

        EXPECT_EQ(record.sri_bound, left_sri)
            << "Draw " << i << " with viewport_x=" << vx
            << " should bind left-eye SRI in SPI mode";
        EXPECT_EQ(record.detected_eye, Eye::Left);
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: SPI triggers at draw 100, draw 101+ uses left SRI
// ---------------------------------------------------------------------------
TEST(SPIFallback, TransitionAtExactThreshold) {
    constexpr uintptr_t left_sri  = 0x1111;
    constexpr uintptr_t right_sri = 0x2222;

    EyeDetectionMode mode = EyeDetectionMode::SideBySide;
    ModelCmdListState cache;

    // Draws 1–99: no SPI yet, viewport X == 0 → left eye anyway
    for (uint32_t d = 1; d < SPI_DETECTION_THRESHOLD; ++d) {
        mode = model_spi_detection(mode, d, false);
        EXPECT_NE(mode, EyeDetectionMode::SinglePassInstanced);
    }

    // Draw 100: SPI triggers
    mode = model_spi_detection(mode, SPI_DETECTION_THRESHOLD, false);
    EXPECT_EQ(mode, EyeDetectionMode::SinglePassInstanced);

    // Draws 101–150: all must use left-eye SRI even with positive viewport X
    for (int d = 0; d < 50; ++d) {
        float vx = (d % 2 == 0) ? 0.0f : 1920.0f;
        auto record = model_hooked_draw(
            mode, vx, left_sri, right_sri, cache);

        EXPECT_EQ(record.sri_bound, left_sri);
        EXPECT_EQ(record.detected_eye, Eye::Left);
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: SRI not ready in SPI mode — draw still fires, no bind
// ---------------------------------------------------------------------------
TEST(SPIFallback, SRINotReady_NoBind) {
    ModelCmdListState cache;

    // left_sri == 0 means not ready
    auto record = model_hooked_draw(
        EyeDetectionMode::SinglePassInstanced,
        960.0f, /*left_sri=*/0, /*right_sri=*/0xBBBB, cache);

    // Eye detection still returns Left in SPI mode
    EXPECT_EQ(record.detected_eye, Eye::Left);
    // No SRI bound (left SRI was not ready)
    EXPECT_EQ(record.sri_bound, static_cast<uintptr_t>(0));
}
