// Feature: beyond-evo, Property 11: RSSetShadingRateImage call ordering
// Validates: Requirements 7.2
//
// For any intercepted draw call when SRI is ready, RSSetShadingRateImage
// SHALL be called before the original DrawIndexedInstanced.
//
// Strategy: model the hooked_DrawIndexedInstanced logic as a pure function
// that records the sequence of operations (RSSetShadingRateImage, then
// DrawIndexedInstanced) into an ordered log. The property asserts that
// whenever an SRI bind occurs, it always precedes the draw call in the log.
// We also verify that when SRI is NOT ready (nullptr), no RSSetShadingRateImage
// is emitted and the draw still fires.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace {

// Operation log entries — mirrors the two D3D12 calls the hook can make.
enum class Op {
    RSSetShadingRateImage,   // VRS bind
    DrawIndexedInstanced     // original draw forwarded
};

// Lightweight model of the per-command-list state cache entry.
struct ModelCmdListState {
    uintptr_t bound_sri = 0;  // 0 == nullptr
};

// Models the core logic of HookEngine::hooked_DrawIndexedInstanced.
// Returns the ordered sequence of operations that would be issued.
//
// Parameters mirror the real hook's decision points:
//   target_sri   — the SRI resource for the detected eye (0 == not ready)
//   cache        — mutable per-command-list state (bound_sri)
std::vector<Op> model_hooked_draw(uintptr_t target_sri,
                                  ModelCmdListState& cache) {
    std::vector<Op> ops;

    // If SRI not ready: skip RSSetShadingRateImage, call original draw unchanged
    if (target_sri == 0) {
        ops.push_back(Op::DrawIndexedInstanced);
        return ops;
    }

    // State cache check — only call RSSetShadingRateImage when the SRI changes
    if (cache.bound_sri != target_sri) {
        ops.push_back(Op::RSSetShadingRateImage);
        cache.bound_sri = target_sri;
    }

    // Call original DrawIndexedInstanced via stored trampoline
    ops.push_back(Op::DrawIndexedInstanced);
    return ops;
}

// Helper: find the index of the first occurrence of an Op in the log.
// Returns -1 if not found.
int find_op(const std::vector<Op>& ops, Op target) {
    for (int i = 0; i < static_cast<int>(ops.size()); ++i) {
        if (ops[i] == target) return i;
    }
    return -1;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Property 11: RSSetShadingRateImage precedes DrawIndexedInstanced
//
// For any non-null target SRI that differs from the cached SRI, the operation
// log SHALL contain RSSetShadingRateImage at an index strictly less than
// DrawIndexedInstanced.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(HookSRIOrdering, SRIBindPrecedesDraw, ()) {
    // Generate a non-zero target SRI (simulates SRI being ready)
    const auto target_sri = *rc::gen::nonZero<uintptr_t>();

    // Generate a cached SRI that differs from target (forces a bind)
    auto cached_sri = *rc::gen::suchThat<uintptr_t>(
        [&](uintptr_t v) { return v != target_sri; });

    ModelCmdListState cache;
    cache.bound_sri = cached_sri;

    auto ops = model_hooked_draw(target_sri, cache);

    int sri_idx  = find_op(ops, Op::RSSetShadingRateImage);
    int draw_idx = find_op(ops, Op::DrawIndexedInstanced);

    // RSSetShadingRateImage must be present
    RC_ASSERT(sri_idx >= 0);
    // DrawIndexedInstanced must be present
    RC_ASSERT(draw_idx >= 0);
    // RSSetShadingRateImage must come BEFORE DrawIndexedInstanced
    RC_ASSERT(sri_idx < draw_idx);
}

// ---------------------------------------------------------------------------
// Property 11 (variant): When SRI is ready and cache already matches,
// DrawIndexedInstanced still fires (no RSSetShadingRateImage needed, but
// draw must always happen).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(HookSRIOrdering, CacheHitStillDraws, ()) {
    const auto target_sri = *rc::gen::nonZero<uintptr_t>();

    // Cache already has the correct SRI — no bind needed
    ModelCmdListState cache;
    cache.bound_sri = target_sri;

    auto ops = model_hooked_draw(target_sri, cache);

    // No RSSetShadingRateImage should be emitted (cache hit)
    RC_ASSERT(find_op(ops, Op::RSSetShadingRateImage) == -1);
    // DrawIndexedInstanced must still fire
    RC_ASSERT(find_op(ops, Op::DrawIndexedInstanced) >= 0);
}

// ---------------------------------------------------------------------------
// Property 11 (variant): When SRI is not ready (nullptr), no
// RSSetShadingRateImage is emitted but DrawIndexedInstanced still fires.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(HookSRIOrdering, NullSRISkipsBind, ()) {
    // Generate any cached state — doesn't matter when target is null
    const auto cached_sri = *rc::gen::arbitrary<uintptr_t>();

    ModelCmdListState cache;
    cache.bound_sri = cached_sri;

    auto ops = model_hooked_draw(0, cache);

    // No RSSetShadingRateImage
    RC_ASSERT(find_op(ops, Op::RSSetShadingRateImage) == -1);
    // DrawIndexedInstanced must still fire
    RC_ASSERT(find_op(ops, Op::DrawIndexedInstanced) >= 0);
    // Cache must be unchanged (null SRI doesn't update cache)
    RC_ASSERT(cache.bound_sri == cached_sri);
}

// ---------------------------------------------------------------------------
// Property 11 (sequence): For any random sequence of draw calls with varying
// SRI readiness, every draw that triggers an SRI bind has the bind BEFORE
// the draw in the operation log.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(HookSRIOrdering, SequenceOrderingInvariant, ()) {
    ModelCmdListState cache;

    // Generate 1–100 draw calls, each with a random target SRI (0 = not ready)
    const auto num_draws = *rc::gen::inRange(1, 101);

    for (int i = 0; i < num_draws; ++i) {
        // 80% chance SRI is ready (non-zero), 20% chance not ready
        bool sri_ready = *rc::gen::weightedElement<bool>(
            {{80, true}, {20, false}});
        uintptr_t target_sri = sri_ready
            ? *rc::gen::nonZero<uintptr_t>()
            : 0;

        auto ops = model_hooked_draw(target_sri, cache);

        int sri_idx  = find_op(ops, Op::RSSetShadingRateImage);
        int draw_idx = find_op(ops, Op::DrawIndexedInstanced);

        // DrawIndexedInstanced must ALWAYS be present
        RC_ASSERT(draw_idx >= 0);

        // If RSSetShadingRateImage is present, it must precede the draw
        if (sri_idx >= 0) {
            RC_ASSERT(sri_idx < draw_idx);
        }
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: First draw with ready SRI on a fresh cache
// ---------------------------------------------------------------------------
TEST(HookSRIOrdering, FirstDrawFreshCache) {
    ModelCmdListState cache;  // bound_sri = 0 (nullptr)
    uintptr_t target_sri = 0xDEADBEEF;

    auto ops = model_hooked_draw(target_sri, cache);

    ASSERT_EQ(ops.size(), 2u);
    EXPECT_EQ(ops[0], Op::RSSetShadingRateImage);
    EXPECT_EQ(ops[1], Op::DrawIndexedInstanced);
    EXPECT_EQ(cache.bound_sri, target_sri);
}

// ---------------------------------------------------------------------------
// Concrete regression: SRI changes mid-sequence
// ---------------------------------------------------------------------------
TEST(HookSRIOrdering, SRIChangeMidSequence) {
    ModelCmdListState cache;

    // First draw — binds SRI_A
    uintptr_t sri_a = 0xAAAA;
    auto ops1 = model_hooked_draw(sri_a, cache);
    ASSERT_EQ(ops1.size(), 2u);
    EXPECT_EQ(ops1[0], Op::RSSetShadingRateImage);
    EXPECT_EQ(ops1[1], Op::DrawIndexedInstanced);

    // Second draw — same SRI, cache hit
    auto ops2 = model_hooked_draw(sri_a, cache);
    ASSERT_EQ(ops2.size(), 1u);
    EXPECT_EQ(ops2[0], Op::DrawIndexedInstanced);

    // Third draw — different SRI, must rebind before draw
    uintptr_t sri_b = 0xBBBB;
    auto ops3 = model_hooked_draw(sri_b, cache);
    ASSERT_EQ(ops3.size(), 2u);
    EXPECT_EQ(ops3[0], Op::RSSetShadingRateImage);
    EXPECT_EQ(ops3[1], Op::DrawIndexedInstanced);
}
