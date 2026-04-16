// Feature: beyond-evo, Property 8: SRI dimension formula
// Validates: Requirements 6.1, 11.4
//
// For any render resolution (W, H) and tile size T, sri_w = ceil(W/T) and
// sri_h = ceil(H/T) using integer arithmetic (dim + T - 1) / T.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cmath>
#include <cstdint>

namespace {

// Replicate the SRI dimension formula used by VRSManager::init().
// Integer ceiling division: ceil(dim / tile) == (dim + tile - 1) / tile.
uint32_t sri_dim(uint32_t dim, uint32_t tile) {
    return (dim + tile - 1) / tile;
}

// Reference implementation using floating-point ceil for cross-check.
uint32_t sri_dim_ref(uint32_t dim, uint32_t tile) {
    return static_cast<uint32_t>(
        std::ceil(static_cast<double>(dim) / static_cast<double>(tile)));
}

} // anonymous namespace

// Property 8: The integer ceiling formula (dim + T - 1) / T SHALL produce the
// same result as the mathematical ceil(dim / T) for any valid render resolution
// and tile size.
RC_GTEST_PROP(SRIDimensionFormula, IntegerCeilMatchesMathCeil, ()) {
    // Render dimensions: 1–8192 (covers everything from tiny test buffers to 8K).
    const auto w = *rc::gen::inRange(1u, 8193u);
    const auto h = *rc::gen::inRange(1u, 8193u);

    // Tile sizes observed in practice: 8, 16, 32. Also test odd/unusual values.
    const auto t = *rc::gen::inRange(1u, 65u);

    const uint32_t sri_w = sri_dim(w, t);
    const uint32_t sri_h = sri_dim(h, t);

    const uint32_t ref_w = sri_dim_ref(w, t);
    const uint32_t ref_h = sri_dim_ref(h, t);

    // The integer formula must match the floating-point reference.
    RC_ASSERT(sri_w == ref_w);
    RC_ASSERT(sri_h == ref_h);

    // The SRI must cover the entire render target: sri_dim * tile >= dim.
    RC_ASSERT(sri_w * t >= w);
    RC_ASSERT(sri_h * t >= h);

    // The SRI must be minimal: (sri_dim - 1) * tile < dim (no wasted full row/col).
    RC_ASSERT((sri_w - 1) * t < w);
    RC_ASSERT((sri_h - 1) * t < h);
}

// Targeted sub-property: exact division produces no rounding.
RC_GTEST_PROP(SRIDimensionFormula, ExactDivisionNoRounding, ()) {
    const auto t = *rc::gen::inRange(1u, 65u);
    const auto multiplier = *rc::gen::inRange(1u, 513u);
    const uint32_t dim = multiplier * t; // guaranteed exact multiple

    RC_ASSERT(sri_dim(dim, t) == multiplier);
}

// Targeted sub-property: non-exact division always rounds up by exactly 1.
RC_GTEST_PROP(SRIDimensionFormula, NonExactDivisionRoundsUp, ()) {
    const auto t = *rc::gen::inRange(2u, 65u);
    const auto multiplier = *rc::gen::inRange(0u, 512u);
    const auto remainder = *rc::gen::inRange(1u, t); // 1..t-1
    const uint32_t dim = multiplier * t + remainder;

    RC_ASSERT(sri_dim(dim, t) == multiplier + 1);
}

// Concrete regression: RTX 5090 typical case — 2160×2160 @ 16-tile.
TEST(SRIDimensionFormula, RTX5090_2160x2160_Tile16) {
    EXPECT_EQ(sri_dim(2160, 16), 135u);
    EXPECT_EQ(sri_dim_ref(2160, 16), 135u);
}

// Concrete regression: non-aligned resolution.
TEST(SRIDimensionFormula, NonAligned_1920x1080_Tile16) {
    // 1920 / 16 = 120 exact, 1080 / 16 = 67.5 → 68
    EXPECT_EQ(sri_dim(1920, 16), 120u);
    EXPECT_EQ(sri_dim(1080, 16), 68u);
}
