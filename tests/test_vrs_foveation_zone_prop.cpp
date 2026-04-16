// Feature: beyond-evo, Property 9: Foveation shader zone correctness
// Validates: Requirements 6.2, 6.3, 6.4
//
// For any gaze UV, foveal radius, mid-ring radius, and SRI dimensions, every
// tile SHALL receive exactly one of 0x00 / 0x55 / 0xAA according to its
// distance from the gaze point.
//
// This test implements a CPU-side reference of the HLSL Foveation_Shader's
// smooth-falloff zone logic and verifies the zone assignment invariants via
// RapidCheck property-based testing.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cmath>
#include <cstdint>
#include <algorithm>

namespace {

// D3D12 VRS rate encoding constants (must match Foveation_Shader.hlsl)
static constexpr uint32_t RATE_1X1 = 0x00;
static constexpr uint32_t RATE_2X2 = 0x55;
static constexpr uint32_t RATE_4X4 = 0xAA;

// CPU-side smoothstep matching HLSL intrinsic: clamp((x-edge0)/(edge1-edge0), 0, 1)
// then Hermite interpolation 3t^2 - 2t^3.
float smoothstep(float edge0, float edge1, float x) {
    if (edge1 <= edge0) return (x < edge0) ? 0.0f : 1.0f;
    float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// CPU reference of the Foveation_Shader zone logic (normal mode, debug_mode == 0).
// Returns the VRS rate code for a single tile at (tile_x, tile_y).
uint32_t foveation_zone(uint32_t tile_x, uint32_t tile_y,
                        float gaze_u, float gaze_v,
                        float foveal_radius, float mid_radius,
                        uint32_t sri_w, uint32_t sri_h) {
    // Tile center in UV space
    float cx = (static_cast<float>(tile_x) + 0.5f) / static_cast<float>(sri_w);
    float cy = (static_cast<float>(tile_y) + 0.5f) / static_cast<float>(sri_h);

    float dx = cx - gaze_u;
    float dy = cy - gaze_v;
    float dist = std::sqrt(dx * dx + dy * dy);

    // Smooth falloff bands (must match HLSL exactly)
    float t_inner = smoothstep(foveal_radius * 0.8f, foveal_radius * 1.2f, dist);
    float t_outer = smoothstep(mid_radius * 0.85f, mid_radius * 1.15f, dist);

    // Continuous rate: lerp(RATE_1X1, lerp(RATE_2X2, RATE_4X4, t_outer), t_inner)
    float inner_lerp = static_cast<float>(RATE_2X2)
                     + (static_cast<float>(RATE_4X4) - static_cast<float>(RATE_2X2)) * t_outer;
    float rate_f = static_cast<float>(RATE_1X1)
                 + (inner_lerp - static_cast<float>(RATE_1X1)) * t_inner;

    // Quantise to nearest valid VRS rate (must match HLSL thresholds)
    if (rate_f < 0x2B)
        return RATE_1X1;
    else if (rate_f < 0x80)
        return RATE_2X2;
    else
        return RATE_4X4;
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// Property 9a: Every tile receives exactly one of the three valid VRS rates.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(FoveationZone, AllTilesReceiveValidRate, ()) {
    // SRI dimensions: 1–256 (covers small debug buffers to 4K+ resolutions)
    const auto sri_w = *rc::gen::inRange(1u, 257u);
    const auto sri_h = *rc::gen::inRange(1u, 257u);

    // Gaze UV in [0, 1]
    const auto gaze_u = *rc::gen::map(rc::gen::inRange(0, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto gaze_v = *rc::gen::map(rc::gen::inRange(0, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    // Radii: foveal in (0, 0.5], mid in (foveal, 1.0] — ensures foveal < mid
    const auto foveal_r = *rc::gen::map(rc::gen::inRange(1, 501), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto mid_r = *rc::gen::map(rc::gen::inRange(
        static_cast<int>(foveal_r * 1000.0f) + 1, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    // Sample a random tile within the SRI
    const auto tx = *rc::gen::inRange(0u, sri_w);
    const auto ty = *rc::gen::inRange(0u, sri_h);

    uint32_t rate = foveation_zone(tx, ty, gaze_u, gaze_v, foveal_r, mid_r, sri_w, sri_h);

    RC_ASSERT(rate == RATE_1X1 || rate == RATE_2X2 || rate == RATE_4X4);
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 9b: Tiles well inside the foveal zone receive RATE_1X1.
// "Well inside" means distance < foveal_radius * 0.8 (below the smoothstep
// transition band), guaranteeing t_inner == 0 → rate == RATE_1X1.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(FoveationZone, DeepFovealTilesAre1x1, ()) {
    const auto sri_w = *rc::gen::inRange(4u, 257u);
    const auto sri_h = *rc::gen::inRange(4u, 257u);

    const auto gaze_u = *rc::gen::map(rc::gen::inRange(200, 801), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto gaze_v = *rc::gen::map(rc::gen::inRange(200, 801), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    const auto foveal_r = *rc::gen::map(rc::gen::inRange(50, 401), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto mid_r = *rc::gen::map(rc::gen::inRange(
        static_cast<int>(foveal_r * 1000.0f) + 50, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    // Find a tile whose center is well inside the foveal zone
    // (distance < foveal_radius * 0.8, i.e. below the smoothstep lower edge)
    float threshold = foveal_r * 0.8f;

    for (uint32_t ty = 0; ty < sri_h; ++ty) {
        for (uint32_t tx = 0; tx < sri_w; ++tx) {
            float cx = (static_cast<float>(tx) + 0.5f) / static_cast<float>(sri_w);
            float cy = (static_cast<float>(ty) + 0.5f) / static_cast<float>(sri_h);
            float dx = cx - gaze_u;
            float dy = cy - gaze_v;
            float dist = std::sqrt(dx * dx + dy * dy);

            if (dist < threshold) {
                uint32_t rate = foveation_zone(tx, ty, gaze_u, gaze_v,
                                               foveal_r, mid_r, sri_w, sri_h);
                RC_ASSERT(rate == RATE_1X1);
                return; // one witness is sufficient per iteration
            }
        }
    }
    // If no tile center falls inside the deep foveal zone (very small SRI or
    // very small radius), discard this test case — it's not a failure.
    RC_DISCARD("No tile center within deep foveal zone for this configuration");
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 9c: Tiles well outside the mid-ring receive RATE_4X4.
// "Well outside" means distance > mid_radius * 1.15 (above the smoothstep
// upper edge), guaranteeing t_outer == 1 and t_inner == 1 → rate == RATE_4X4.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(FoveationZone, DeepPeripheryTilesAre4x4, ()) {
    const auto sri_w = *rc::gen::inRange(4u, 257u);
    const auto sri_h = *rc::gen::inRange(4u, 257u);

    // Gaze near center so periphery tiles exist at edges
    const auto gaze_u = *rc::gen::map(rc::gen::inRange(300, 701), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto gaze_v = *rc::gen::map(rc::gen::inRange(300, 701), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    const auto foveal_r = *rc::gen::map(rc::gen::inRange(30, 151), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto mid_r = *rc::gen::map(rc::gen::inRange(
        static_cast<int>(foveal_r * 1000.0f) + 30, 401), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    float threshold = mid_r * 1.15f;

    for (uint32_t ty = 0; ty < sri_h; ++ty) {
        for (uint32_t tx = 0; tx < sri_w; ++tx) {
            float cx = (static_cast<float>(tx) + 0.5f) / static_cast<float>(sri_w);
            float cy = (static_cast<float>(ty) + 0.5f) / static_cast<float>(sri_h);
            float dx = cx - gaze_u;
            float dy = cy - gaze_v;
            float dist = std::sqrt(dx * dx + dy * dy);

            if (dist > threshold) {
                uint32_t rate = foveation_zone(tx, ty, gaze_u, gaze_v,
                                               foveal_r, mid_r, sri_w, sri_h);
                RC_ASSERT(rate == RATE_4X4);
                return; // one witness is sufficient
            }
        }
    }
    RC_DISCARD("No tile center in deep periphery for this configuration");
}


// ─────────────────────────────────────────────────────────────────────────────
// Property 9d: Tiles in the stable mid-ring zone receive RATE_2X2.
// "Stable mid-ring" means distance > foveal_radius * 1.2 (past the inner
// transition) AND distance < mid_radius * 0.85 (before the outer transition),
// guaranteeing t_inner == 1 and t_outer == 0 → rate == RATE_2X2.
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(FoveationZone, StableMidRingTilesAre2x2, ()) {
    const auto sri_w = *rc::gen::inRange(16u, 257u);
    const auto sri_h = *rc::gen::inRange(16u, 257u);

    const auto gaze_u = *rc::gen::map(rc::gen::inRange(300, 701), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto gaze_v = *rc::gen::map(rc::gen::inRange(300, 701), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    // Need enough gap between foveal*1.2 and mid*0.85 for a stable mid-ring
    const auto foveal_r = *rc::gen::map(rc::gen::inRange(50, 201), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    // Ensure mid_radius * 0.85 > foveal_radius * 1.2 → mid > foveal * 1.2 / 0.85
    int min_mid = static_cast<int>(std::ceil(foveal_r * 1200.0f / 0.85f)) + 1;
    if (min_mid > 900) {
        RC_DISCARD("Cannot form stable mid-ring with these radii");
    }
    const auto mid_r = *rc::gen::map(rc::gen::inRange(
        std::max(min_mid, static_cast<int>(foveal_r * 1000.0f) + 50), 901), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    float inner_edge = foveal_r * 1.2f;
    float outer_edge = mid_r * 0.85f;

    // inner_edge must be strictly less than outer_edge for a stable band to exist
    if (inner_edge >= outer_edge) {
        RC_DISCARD("No stable mid-ring band exists for these radii");
    }

    for (uint32_t ty = 0; ty < sri_h; ++ty) {
        for (uint32_t tx = 0; tx < sri_w; ++tx) {
            float cx = (static_cast<float>(tx) + 0.5f) / static_cast<float>(sri_w);
            float cy = (static_cast<float>(ty) + 0.5f) / static_cast<float>(sri_h);
            float dx = cx - gaze_u;
            float dy = cy - gaze_v;
            float dist = std::sqrt(dx * dx + dy * dy);

            if (dist > inner_edge && dist < outer_edge) {
                uint32_t rate = foveation_zone(tx, ty, gaze_u, gaze_v,
                                               foveal_r, mid_r, sri_w, sri_h);
                RC_ASSERT(rate == RATE_2X2);
                return; // one witness is sufficient
            }
        }
    }
    RC_DISCARD("No tile center in stable mid-ring for this configuration");
}

// ─────────────────────────────────────────────────────────────────────────────
// Property 9e: Monotonicity — as distance from gaze increases, the VRS rate
// never decreases (i.e., quality never improves moving away from gaze).
// Rate ordering: RATE_1X1 (0x00) ≤ RATE_2X2 (0x55) ≤ RATE_4X4 (0xAA).
// ─────────────────────────────────────────────────────────────────────────────
RC_GTEST_PROP(FoveationZone, RateMonotonicallyIncreasesWithDistance, ()) {
    const auto sri_w = *rc::gen::inRange(8u, 129u);
    const auto sri_h = *rc::gen::inRange(8u, 129u);

    const auto gaze_u = *rc::gen::map(rc::gen::inRange(0, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto gaze_v = *rc::gen::map(rc::gen::inRange(0, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    const auto foveal_r = *rc::gen::map(rc::gen::inRange(10, 401), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });
    const auto mid_r = *rc::gen::map(rc::gen::inRange(
        static_cast<int>(foveal_r * 1000.0f) + 10, 1001), [](int v) {
        return static_cast<float>(v) / 1000.0f;
    });

    // Pick two random tiles and verify monotonicity
    const auto tx1 = *rc::gen::inRange(0u, sri_w);
    const auto ty1 = *rc::gen::inRange(0u, sri_h);
    const auto tx2 = *rc::gen::inRange(0u, sri_w);
    const auto ty2 = *rc::gen::inRange(0u, sri_h);

    auto tile_dist = [&](uint32_t tx, uint32_t ty) -> float {
        float cx = (static_cast<float>(tx) + 0.5f) / static_cast<float>(sri_w);
        float cy = (static_cast<float>(ty) + 0.5f) / static_cast<float>(sri_h);
        float dx = cx - gaze_u;
        float dy = cy - gaze_v;
        return std::sqrt(dx * dx + dy * dy);
    };

    float d1 = tile_dist(tx1, ty1);
    float d2 = tile_dist(tx2, ty2);

    uint32_t r1 = foveation_zone(tx1, ty1, gaze_u, gaze_v, foveal_r, mid_r, sri_w, sri_h);
    uint32_t r2 = foveation_zone(tx2, ty2, gaze_u, gaze_v, foveal_r, mid_r, sri_w, sri_h);

    // If tile 1 is closer to gaze than tile 2, its rate should be ≤ tile 2's rate
    if (d1 < d2) {
        RC_ASSERT(r1 <= r2);
    } else if (d2 < d1) {
        RC_ASSERT(r2 <= r1);
    }
    // If d1 == d2 (same distance), rates should be equal
    // (floating point equality is unlikely but handled gracefully)
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete regression: RTX 5090 typical case — 135×135 SRI, gaze at center,
// default radii. Verify the gaze-center tile is 1×1 and a corner tile is 4×4.
// ─────────────────────────────────────────────────────────────────────────────
TEST(FoveationZone, RTX5090_DefaultConfig_CenterAndCorner) {
    constexpr uint32_t sri_w = 135;
    constexpr uint32_t sri_h = 135;
    constexpr float gaze_u = 0.5f;
    constexpr float gaze_v = 0.5f;
    constexpr float foveal_r = 0.15f;
    constexpr float mid_r = 0.35f;

    // Center tile (67, 67) — distance ≈ 0.0037, well within foveal zone
    uint32_t center_rate = foveation_zone(67, 67, gaze_u, gaze_v,
                                          foveal_r, mid_r, sri_w, sri_h);
    EXPECT_EQ(center_rate, RATE_1X1);

    // Corner tile (0, 0) — distance ≈ 0.704, well outside mid-ring
    uint32_t corner_rate = foveation_zone(0, 0, gaze_u, gaze_v,
                                          foveal_r, mid_r, sri_w, sri_h);
    EXPECT_EQ(corner_rate, RATE_4X4);

    // Mid-ring tile — pick one at ~0.25 UV distance from center
    // Tile at (101, 67): cx ≈ 0.752, cy ≈ 0.500, dist ≈ 0.252
    // This is between foveal*1.2 = 0.18 and mid*0.85 = 0.2975 → stable 2×2
    uint32_t mid_rate = foveation_zone(101, 67, gaze_u, gaze_v,
                                       foveal_r, mid_r, sri_w, sri_h);
    EXPECT_EQ(mid_rate, RATE_2X2);
}

// ─────────────────────────────────────────────────────────────────────────────
// Concrete regression: gaze at edge (0, 0) — all tiles should be at or beyond
// the foveal zone, with the far corner at 4×4.
// ─────────────────────────────────────────────────────────────────────────────
TEST(FoveationZone, GazeAtOrigin_FarCornerIs4x4) {
    constexpr uint32_t sri_w = 64;
    constexpr uint32_t sri_h = 64;
    constexpr float gaze_u = 0.0f;
    constexpr float gaze_v = 0.0f;
    constexpr float foveal_r = 0.15f;
    constexpr float mid_r = 0.35f;

    // Tile (0, 0): center at (0.0078, 0.0078), dist ≈ 0.011 → deep foveal
    uint32_t near_rate = foveation_zone(0, 0, gaze_u, gaze_v,
                                        foveal_r, mid_r, sri_w, sri_h);
    EXPECT_EQ(near_rate, RATE_1X1);

    // Tile (63, 63): center at (0.992, 0.992), dist ≈ 1.403 → deep periphery
    uint32_t far_rate = foveation_zone(63, 63, gaze_u, gaze_v,
                                       foveal_r, mid_r, sri_w, sri_h);
    EXPECT_EQ(far_rate, RATE_4X4);
}
