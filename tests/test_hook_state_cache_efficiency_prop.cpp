// Feature: beyond-evo, Property 13: State cache efficiency
// Validates: Requirements 7.5
//
// For any sequence of draw calls on a single command list, the number of
// RSSetShadingRateImage calls SHALL equal the number of SRI pointer changes
// across consecutive draw calls.
//
// Strategy: model the hooked_DrawIndexedInstanced state-cache logic as a pure
// function. Feed it arbitrary sequences of (target_sri) values and count both
// the actual RSSetShadingRateImage calls emitted and the number of times the
// target SRI differs from the previously bound SRI. The property asserts
// these two counts are always equal.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <cstdint>
#include <vector>

namespace {

// Operation log entries — mirrors the two D3D12 calls the hook can make.
enum class Op {
    RSSetShadingRateImage,
    DrawIndexedInstanced
};

// Lightweight model of the per-command-list state cache entry.
struct ModelCmdListState {
    uintptr_t bound_sri = 0;  // 0 == nullptr
};

// Models the core logic of HookEngine::hooked_DrawIndexedInstanced.
// Returns the ordered sequence of operations that would be issued.
//
// Parameters:
//   target_sri — the SRI resource for the detected eye (0 == not ready)
//   cache      — mutable per-command-list state (bound_sri)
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
// Property 13: State cache efficiency — RSSetShadingRateImage call count
// equals SRI pointer change count
//
// For any sequence of draw calls with arbitrary target SRI pointers on a
// single command list, the total number of RSSetShadingRateImage calls SHALL
// equal the number of times the target SRI differs from the previously bound
// SRI across consecutive draw calls (where "previously bound" starts as
// nullptr for a fresh cache).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(StateCacheEfficiency, CallCountEqualsChangeCount, ()) {
    // Generate 1–200 draw calls, each with a non-zero target SRI
    // (non-zero ensures SRI is "ready" so the cache logic is exercised)
    const auto num_draws = *rc::gen::inRange(1, 201);

    // Use a small pool of SRI pointers to create realistic change patterns
    // (many consecutive draws with the same SRI, occasional switches)
    const auto pool_size = *rc::gen::inRange(1, 6);
    std::vector<uintptr_t> sri_pool;
    sri_pool.reserve(pool_size);
    for (int i = 0; i < pool_size; ++i) {
        sri_pool.push_back(*rc::gen::nonZero<uintptr_t>());
    }

    // Generate the sequence of target SRIs by picking from the pool
    std::vector<uintptr_t> targets;
    targets.reserve(num_draws);
    for (int i = 0; i < num_draws; ++i) {
        auto idx = *rc::gen::inRange<size_t>(0, sri_pool.size());
        targets.push_back(sri_pool[idx]);
    }

    // Run the model and count RSSetShadingRateImage calls
    ModelCmdListState cache;
    size_t total_sri_calls = 0;

    for (int i = 0; i < num_draws; ++i) {
        auto ops = model_hooked_draw(targets[i], cache);
        total_sri_calls += count_op(ops, Op::RSSetShadingRateImage);
    }

    // Count the expected number of SRI pointer changes:
    // A change occurs when target[i] differs from the bound SRI before draw i.
    // The initial bound SRI is 0 (nullptr).
    size_t expected_changes = 0;
    uintptr_t prev_bound = 0;
    for (int i = 0; i < num_draws; ++i) {
        if (targets[i] != prev_bound) {
            ++expected_changes;
            prev_bound = targets[i];
        }
    }

    RC_ASSERT(total_sri_calls == expected_changes);
}

// ---------------------------------------------------------------------------
// Property 13 (variant): No redundant calls — consecutive draws with the
// same SRI produce zero RSSetShadingRateImage calls after the first bind.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(StateCacheEfficiency, NoRedundantCalls, ()) {
    const auto target_sri = *rc::gen::nonZero<uintptr_t>();
    const auto num_draws = *rc::gen::inRange(2, 201);

    ModelCmdListState cache;
    size_t total_sri_calls = 0;

    for (int i = 0; i < num_draws; ++i) {
        auto ops = model_hooked_draw(target_sri, cache);
        total_sri_calls += count_op(ops, Op::RSSetShadingRateImage);
    }

    // Only the first draw should trigger RSSetShadingRateImage (cache was empty)
    RC_ASSERT(total_sri_calls == 1u);
}

// ---------------------------------------------------------------------------
// Property 13 (variant): Every SRI change triggers exactly one call
//
// For a sequence where the SRI alternates between two distinct values on
// every draw call, the number of RSSetShadingRateImage calls SHALL equal
// the number of draw calls (every draw is a change).
// ---------------------------------------------------------------------------
RC_GTEST_PROP(StateCacheEfficiency, AlternatingAlwaysCalls, ()) {
    auto sri_a = *rc::gen::nonZero<uintptr_t>();
    auto sri_b = *rc::gen::suchThat<uintptr_t>(
        [&](uintptr_t v) { return v != 0 && v != sri_a; });

    const auto num_draws = *rc::gen::inRange(2, 101);

    ModelCmdListState cache;
    size_t total_sri_calls = 0;

    for (int i = 0; i < num_draws; ++i) {
        uintptr_t target = (i % 2 == 0) ? sri_a : sri_b;
        auto ops = model_hooked_draw(target, cache);
        total_sri_calls += count_op(ops, Op::RSSetShadingRateImage);
    }

    // Every draw switches SRI, so every draw triggers a call.
    // First draw: cache is 0 (nullptr) != sri_a → call.
    // Second draw: cache is sri_a != sri_b → call. And so on.
    RC_ASSERT(total_sri_calls == static_cast<size_t>(num_draws));
}

// ---------------------------------------------------------------------------
// Property 13 (variant): Mixed ready/not-ready SRI — null targets never
// trigger RSSetShadingRateImage and never update the cache
// ---------------------------------------------------------------------------
RC_GTEST_PROP(StateCacheEfficiency, NullTargetNeverCounts, ()) {
    const auto num_draws = *rc::gen::inRange(1, 201);

    ModelCmdListState cache;
    size_t total_sri_calls = 0;
    size_t expected_changes = 0;
    uintptr_t prev_bound = 0;

    for (int i = 0; i < num_draws; ++i) {
        // 30% chance of null (not ready), 70% chance of a real SRI
        bool ready = *rc::gen::weightedElement<bool>({{70, true}, {30, false}});
        uintptr_t target = ready ? *rc::gen::nonZero<uintptr_t>() : 0;

        auto ops = model_hooked_draw(target, cache);
        total_sri_calls += count_op(ops, Op::RSSetShadingRateImage);

        // Track expected changes: null targets don't change the bound SRI
        if (target != 0 && target != prev_bound) {
            ++expected_changes;
            prev_bound = target;
        }
    }

    RC_ASSERT(total_sri_calls == expected_changes);
}

// ---------------------------------------------------------------------------
// Concrete regression: Fresh cache, three draws with same SRI
// ---------------------------------------------------------------------------
TEST(StateCacheEfficiency, FreshCache_ThreeIdenticalDraws) {
    ModelCmdListState cache;
    uintptr_t sri = 0xCAFE;

    auto ops1 = model_hooked_draw(sri, cache);
    auto ops2 = model_hooked_draw(sri, cache);
    auto ops3 = model_hooked_draw(sri, cache);

    // Only the first draw triggers RSSetShadingRateImage
    EXPECT_EQ(count_op(ops1, Op::RSSetShadingRateImage), 1u);
    EXPECT_EQ(count_op(ops2, Op::RSSetShadingRateImage), 0u);
    EXPECT_EQ(count_op(ops3, Op::RSSetShadingRateImage), 0u);
}

// ---------------------------------------------------------------------------
// Concrete regression: SRI changes A → B → A
// ---------------------------------------------------------------------------
TEST(StateCacheEfficiency, SRIChange_ABA) {
    ModelCmdListState cache;

    auto ops1 = model_hooked_draw(0xAAAA, cache);
    auto ops2 = model_hooked_draw(0xBBBB, cache);
    auto ops3 = model_hooked_draw(0xAAAA, cache);

    // Each draw has a different SRI from the previous bound → 3 calls total
    EXPECT_EQ(count_op(ops1, Op::RSSetShadingRateImage), 1u);
    EXPECT_EQ(count_op(ops2, Op::RSSetShadingRateImage), 1u);
    EXPECT_EQ(count_op(ops3, Op::RSSetShadingRateImage), 1u);
}

// ---------------------------------------------------------------------------
// Concrete regression: Null SRI interspersed — no calls, cache unchanged
// ---------------------------------------------------------------------------
TEST(StateCacheEfficiency, NullSRI_NoCallNoCacheUpdate) {
    ModelCmdListState cache;

    // First draw binds SRI_A
    auto ops1 = model_hooked_draw(0xAAAA, cache);
    EXPECT_EQ(count_op(ops1, Op::RSSetShadingRateImage), 1u);
    EXPECT_EQ(cache.bound_sri, uintptr_t(0xAAAA));

    // Null SRI — no call, cache stays at SRI_A
    auto ops2 = model_hooked_draw(0, cache);
    EXPECT_EQ(count_op(ops2, Op::RSSetShadingRateImage), 0u);
    EXPECT_EQ(cache.bound_sri, uintptr_t(0xAAAA));

    // Same SRI_A again — cache hit, no call
    auto ops3 = model_hooked_draw(0xAAAA, cache);
    EXPECT_EQ(count_op(ops3, Op::RSSetShadingRateImage), 0u);
}
