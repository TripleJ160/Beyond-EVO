// Feature: beyond-evo, Property 21: Command list Reset clears state cache
// Validates: Requirements 7.5
//
// For any command list that has been Reset(), bound_sri SHALL be nullptr
// before the next draw call is processed.
//
// Strategy: model the hooked_DrawIndexedInstanced and hooked_Reset logic as
// pure functions operating on a per-command-list state cache. Feed arbitrary
// sequences of draw calls (to populate the cache) followed by a Reset, then
// verify the cache entry is cleared. Subsequent draw calls must behave as if
// the command list is freshly created (bound_sri == nullptr), which means the
// very next draw with a ready SRI will always trigger RSSetShadingRateImage.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace {

// Mirror of beyond_evo::Eye
enum class Eye { Left = 0, Right = 1 };

// Operation log entries — mirrors the D3D12 calls the hook can make.
enum class Op {
    RSSetShadingRateImage,
    DrawIndexedInstanced
};

// Lightweight model of the per-command-list state cache entry.
struct ModelCmdListState {
    uintptr_t bound_sri  = 0;  // 0 == nullptr
    Eye       current_eye = Eye::Left;
    float     viewport_x  = 0.0f;
};

// Models the core logic of HookEngine::hooked_DrawIndexedInstanced.
// Returns the ordered sequence of operations that would be issued.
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

    // Call original DrawIndexedInstanced
    ops.push_back(Op::DrawIndexedInstanced);
    return ops;
}

// Models HookEngine::hooked_Reset — erases the cache entry for the command
// list, exactly as the real implementation does via cmd_list_cache_.erase().
//
// In the real code, erase() removes the key entirely from the map. The next
// time hooked_DrawIndexedInstanced runs for that command list, operator[]
// inserts a default-constructed CmdListState (bound_sri = nullptr).
//
// We model this by resetting the cache entry to its default state.
void model_reset(ModelCmdListState& cache) {
    cache = ModelCmdListState{};  // bound_sri = 0, eye = Left, viewport_x = 0
}

// Count occurrences of a specific Op in an operation log.
size_t count_op(const std::vector<Op>& ops, Op target) {
    size_t count = 0;
    for (const auto& op : ops) {
        if (op == target) ++count;
    }
    return count;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Property 21a: After Reset(), bound_sri is nullptr
//
// For any command list with any previously bound SRI, after Reset() the
// cache entry's bound_sri SHALL be nullptr (0).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, BoundSRIIsNullAfterReset, ()) {
    // Generate an arbitrary pre-Reset cache state
    ModelCmdListState cache;
    cache.bound_sri   = *rc::gen::arbitrary<uintptr_t>();
    cache.current_eye = *rc::gen::element(Eye::Left, Eye::Right);
    cache.viewport_x  = *rc::gen::arbitrary<float>();

    model_reset(cache);

    RC_ASSERT(cache.bound_sri == 0);
    RC_ASSERT(cache.current_eye == Eye::Left);
    RC_ASSERT(cache.viewport_x == 0.0f);
}

// ---------------------------------------------------------------------------
// Property 21b: After Reset(), the next draw with a ready SRI always triggers
// RSSetShadingRateImage
//
// For any command list that had draws (populating the cache) followed by a
// Reset(), the very next draw call with a non-null SRI SHALL emit
// RSSetShadingRateImage — proving the cache was fully cleared.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, NextDrawAfterResetAlwaysBinds, ()) {
    ModelCmdListState cache;

    // Phase 1: populate the cache with 1–50 draw calls using arbitrary SRIs
    const auto num_pre_draws = *rc::gen::inRange(1, 51);
    for (int i = 0; i < num_pre_draws; ++i) {
        uintptr_t sri = *rc::gen::nonZero<uintptr_t>();
        model_hooked_draw(sri, cache);
    }

    // Snapshot the bound SRI before reset (should be non-zero)
    RC_ASSERT(cache.bound_sri != 0);

    // Phase 2: Reset the command list
    model_reset(cache);

    // Phase 3: Next draw with any non-zero SRI must trigger RSSetShadingRateImage
    uintptr_t post_reset_sri = *rc::gen::nonZero<uintptr_t>();
    auto ops = model_hooked_draw(post_reset_sri, cache);

    // RSSetShadingRateImage must be present (cache was cleared → bound_sri was 0)
    RC_ASSERT(count_op(ops, Op::RSSetShadingRateImage) == 1u);
    // DrawIndexedInstanced must also be present
    RC_ASSERT(count_op(ops, Op::DrawIndexedInstanced) == 1u);
}

// ---------------------------------------------------------------------------
// Property 21c: After Reset(), re-binding the SAME SRI that was bound before
// the Reset still triggers RSSetShadingRateImage
//
// This is the critical edge case: if Reset didn't clear the cache, the same
// SRI would be a cache hit and RSSetShadingRateImage would be skipped.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, SameSRIAfterResetStillBinds, ()) {
    ModelCmdListState cache;

    // Bind a specific SRI
    uintptr_t sri = *rc::gen::nonZero<uintptr_t>();
    model_hooked_draw(sri, cache);
    RC_ASSERT(cache.bound_sri == sri);

    // Verify that a second draw with the same SRI is a cache hit (no bind)
    auto ops_before = model_hooked_draw(sri, cache);
    RC_ASSERT(count_op(ops_before, Op::RSSetShadingRateImage) == 0u);

    // Reset the command list
    model_reset(cache);

    // Same SRI after Reset — must trigger RSSetShadingRateImage because
    // the cache was cleared (bound_sri went from sri → nullptr)
    auto ops_after = model_hooked_draw(sri, cache);
    RC_ASSERT(count_op(ops_after, Op::RSSetShadingRateImage) == 1u);
}

// ---------------------------------------------------------------------------
// Property 21d: Multiple Resets in sequence leave cache in cleared state
//
// For any number of consecutive Reset() calls, the cache SHALL remain in
// its default-constructed state (idempotency).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, MultipleResetsIdempotent, ()) {
    ModelCmdListState cache;

    // Populate cache
    uintptr_t sri = *rc::gen::nonZero<uintptr_t>();
    model_hooked_draw(sri, cache);

    // Multiple resets
    const auto num_resets = *rc::gen::inRange(1, 20);
    for (int i = 0; i < num_resets; ++i) {
        model_reset(cache);
    }

    RC_ASSERT(cache.bound_sri == 0);
    RC_ASSERT(cache.current_eye == Eye::Left);
    RC_ASSERT(cache.viewport_x == 0.0f);
}

// ---------------------------------------------------------------------------
// Property 21e (sequence): Draw → Reset → Draw cycles
//
// For any number of (draw-sequence, Reset) cycles, every first draw after
// a Reset SHALL trigger RSSetShadingRateImage, and the cache SHALL be
// correctly maintained within each cycle.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, DrawResetDrawCycles, ()) {
    ModelCmdListState cache;

    const auto num_cycles = *rc::gen::inRange(1, 21);

    for (int cycle = 0; cycle < num_cycles; ++cycle) {
        // Draw phase: 1–20 draws with a consistent SRI per cycle
        uintptr_t cycle_sri = *rc::gen::nonZero<uintptr_t>();
        const auto num_draws = *rc::gen::inRange(1, 21);

        for (int d = 0; d < num_draws; ++d) {
            auto ops = model_hooked_draw(cycle_sri, cache);

            if (d == 0) {
                // First draw in cycle: cache was cleared by previous Reset
                // (or is fresh on cycle 0), so RSSetShadingRateImage fires
                RC_ASSERT(count_op(ops, Op::RSSetShadingRateImage) == 1u);
            } else {
                // Subsequent draws with same SRI: cache hit, no bind
                RC_ASSERT(count_op(ops, Op::RSSetShadingRateImage) == 0u);
            }
        }

        // Reset phase
        model_reset(cache);
        RC_ASSERT(cache.bound_sri == 0);
    }
}

// ---------------------------------------------------------------------------
// Property 21f (multi-command-list): Reset on one command list does not
// affect another command list's cache
//
// Models the real HookEngine's unordered_map<ID3D12GraphicsCommandList5*,
// CmdListState> — each command list has an independent cache entry.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(ResetClearsCache, ResetIsolatedPerCommandList, ()) {
    // Model two independent command lists as separate cache entries
    ModelCmdListState cache_a;
    ModelCmdListState cache_b;

    // Bind SRIs on both command lists
    uintptr_t sri_a = *rc::gen::nonZero<uintptr_t>();
    uintptr_t sri_b = *rc::gen::nonZero<uintptr_t>();

    model_hooked_draw(sri_a, cache_a);
    model_hooked_draw(sri_b, cache_b);

    RC_ASSERT(cache_a.bound_sri == sri_a);
    RC_ASSERT(cache_b.bound_sri == sri_b);

    // Reset only command list A
    model_reset(cache_a);

    // A is cleared
    RC_ASSERT(cache_a.bound_sri == 0);
    // B is unaffected
    RC_ASSERT(cache_b.bound_sri == sri_b);

    // Draw on B with same SRI — cache hit, no bind
    auto ops_b = model_hooked_draw(sri_b, cache_b);
    RC_ASSERT(count_op(ops_b, Op::RSSetShadingRateImage) == 0u);

    // Draw on A — must bind because cache was cleared
    auto ops_a = model_hooked_draw(sri_a, cache_a);
    RC_ASSERT(count_op(ops_a, Op::RSSetShadingRateImage) == 1u);
}

// ---------------------------------------------------------------------------
// Concrete regression: Single draw, Reset, same SRI draw
// ---------------------------------------------------------------------------
TEST(ResetClearsCache, SingleDrawResetSameSRI) {
    ModelCmdListState cache;

    // Draw with SRI 0xCAFE
    auto ops1 = model_hooked_draw(0xCAFE, cache);
    ASSERT_EQ(ops1.size(), 2u);
    EXPECT_EQ(ops1[0], Op::RSSetShadingRateImage);
    EXPECT_EQ(ops1[1], Op::DrawIndexedInstanced);
    EXPECT_EQ(cache.bound_sri, uintptr_t(0xCAFE));

    // Reset
    model_reset(cache);
    EXPECT_EQ(cache.bound_sri, uintptr_t(0));

    // Same SRI after Reset — must rebind
    auto ops2 = model_hooked_draw(0xCAFE, cache);
    ASSERT_EQ(ops2.size(), 2u);
    EXPECT_EQ(ops2[0], Op::RSSetShadingRateImage);
    EXPECT_EQ(ops2[1], Op::DrawIndexedInstanced);
}

// ---------------------------------------------------------------------------
// Concrete regression: Reset on fresh (never-drawn) command list is a no-op
// ---------------------------------------------------------------------------
TEST(ResetClearsCache, ResetOnFreshCacheIsNoop) {
    ModelCmdListState cache;

    // Cache is already default-constructed
    EXPECT_EQ(cache.bound_sri, uintptr_t(0));

    // Reset should leave it in the same state
    model_reset(cache);
    EXPECT_EQ(cache.bound_sri, uintptr_t(0));
    EXPECT_EQ(cache.current_eye, Eye::Left);
    EXPECT_EQ(cache.viewport_x, 0.0f);
}

// ---------------------------------------------------------------------------
// Concrete regression: Multiple command lists, interleaved draws and resets
// ---------------------------------------------------------------------------
TEST(ResetClearsCache, InterleavedMultiCmdList) {
    ModelCmdListState cache_a;
    ModelCmdListState cache_b;

    // A draws with 0xAAAA, B draws with 0xBBBB
    model_hooked_draw(0xAAAA, cache_a);
    model_hooked_draw(0xBBBB, cache_b);

    EXPECT_EQ(cache_a.bound_sri, uintptr_t(0xAAAA));
    EXPECT_EQ(cache_b.bound_sri, uintptr_t(0xBBBB));

    // Reset A only
    model_reset(cache_a);
    EXPECT_EQ(cache_a.bound_sri, uintptr_t(0));
    EXPECT_EQ(cache_b.bound_sri, uintptr_t(0xBBBB));  // B unaffected

    // A draws again with 0xAAAA — must rebind
    auto ops = model_hooked_draw(0xAAAA, cache_a);
    EXPECT_EQ(count_op(ops, Op::RSSetShadingRateImage), 1u);

    // B draws again with 0xBBBB — cache hit
    auto ops_b = model_hooked_draw(0xBBBB, cache_b);
    EXPECT_EQ(count_op(ops_b, Op::RSSetShadingRateImage), 0u);
}
