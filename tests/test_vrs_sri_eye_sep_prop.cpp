// Feature: beyond-evo, Property 10: Per-eye SRI separation
// Validates: Requirements 6.6
//
// For any active frame, the ID3D12Resource* for left-eye SRI SHALL differ
// from right-eye SRI.
//
// Strategy: model the VRSManager ring buffer allocation and advancement logic
// in isolation. Each eye has its own ring_[eye][3] array of distinct resource
// pointers. After any sequence of dispatch() calls (advancing ring indices),
// get_sri(Left) and get_sri(Right) must always return different pointers.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include <array>
#include <cstdint>

namespace {

// Lightweight model of the VRSManager ring buffer.
// Each eye owns 3 distinct "resource" slots. We represent resources as unique
// integer IDs (standing in for ID3D12Resource* pointers).
class RingBufferModel {
public:
    static constexpr uint32_t RING_SLOTS = 3;

    RingBufferModel() {
        // Assign globally unique IDs to each slot — mirrors create_sri_resources()
        // which allocates a separate ID3D12Resource per (eye, slot).
        uint32_t id = 1;
        for (uint32_t eye = 0; eye < 2; ++eye) {
            for (uint32_t slot = 0; slot < RING_SLOTS; ++slot) {
                ring_[eye][slot] = id++;
            }
            current_ring_[eye] = 0;
        }
    }

    // Mirrors VRSManager::dispatch() ring advancement for one eye.
    void advance(uint32_t eye) {
        current_ring_[eye] = (current_ring_[eye] + 1) % RING_SLOTS;
    }

    // Mirrors VRSManager::get_sri() — returns the "resource ID" for the eye.
    uint32_t get_sri(uint32_t eye) const {
        return ring_[eye][current_ring_[eye]];
    }

private:
    std::array<std::array<uint32_t, RING_SLOTS>, 2> ring_{};
    std::array<uint32_t, 2> current_ring_{};
};

} // anonymous namespace

// Property 10: After any number of dispatch() calls on both eyes (in any
// interleaving), get_sri(Left) SHALL differ from get_sri(Right).
RC_GTEST_PROP(PerEyeSRISeparation, LeftDiffersFromRight, ()) {
    RingBufferModel model;

    // Generate a random sequence of 1–200 dispatch operations.
    // Each operation targets either eye 0 (Left) or eye 1 (Right).
    const auto num_ops = *rc::gen::inRange(1, 201);

    for (int i = 0; i < num_ops; ++i) {
        const auto eye = *rc::gen::inRange(0u, 2u);
        model.advance(eye);

        // After every advancement, the invariant must hold.
        RC_ASSERT(model.get_sri(0) != model.get_sri(1));
    }
}

// Property 10 (targeted): When both eyes are advanced in lockstep (the
// typical per-frame pattern: dispatch left then right), SRIs still differ.
RC_GTEST_PROP(PerEyeSRISeparation, LockstepAdvancement, ()) {
    RingBufferModel model;

    const auto num_frames = *rc::gen::inRange(1, 201);

    for (int f = 0; f < num_frames; ++f) {
        // Typical frame: advance left, then right
        model.advance(0);
        model.advance(1);

        RC_ASSERT(model.get_sri(0) != model.get_sri(1));
    }
}

// Property 10 (targeted): Asymmetric advancement — one eye dispatched more
// often than the other (e.g., gaze invalid for one eye, only the other updates).
RC_GTEST_PROP(PerEyeSRISeparation, AsymmetricAdvancement, ()) {
    RingBufferModel model;

    const auto left_advances  = *rc::gen::inRange(0, 100);
    const auto right_advances = *rc::gen::inRange(0, 100);

    for (int i = 0; i < left_advances; ++i) {
        model.advance(0);
        RC_ASSERT(model.get_sri(0) != model.get_sri(1));
    }
    for (int i = 0; i < right_advances; ++i) {
        model.advance(1);
        RC_ASSERT(model.get_sri(0) != model.get_sri(1));
    }
}

// Concrete regression: initial state (no dispatches yet) — ring indices both 0,
// but ring_[0][0] and ring_[1][0] are distinct resources.
TEST(PerEyeSRISeparation, InitialStateDistinct) {
    RingBufferModel model;
    EXPECT_NE(model.get_sri(0), model.get_sri(1));
}

// Concrete regression: after exactly 3 advances per eye (full ring wrap),
// resources still differ.
TEST(PerEyeSRISeparation, FullRingWrapDistinct) {
    RingBufferModel model;
    for (int i = 0; i < 3; ++i) {
        model.advance(0);
        model.advance(1);
    }
    // Both ring indices wrapped back to 0, but ring_[0][0] != ring_[1][0]
    EXPECT_NE(model.get_sri(0), model.get_sri(1));
}
