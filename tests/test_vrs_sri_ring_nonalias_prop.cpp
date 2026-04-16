// Feature: beyond-evo, Property 22: SRI ring buffer non-aliasing
// Validates: Requirements 6.5, 6.6
//
// For any two consecutive frames, the resource written by the compute dispatch
// for frame N+1 SHALL differ from the resource bound as SHADING_RATE_SOURCE
// during frame N's draw calls.
//
// Strategy: model the VRSManager ring buffer logic in isolation. Each eye has
// its own ring_[eye][3] array of distinct resource IDs (standing in for
// ID3D12Resource* pointers). After advance(), get_sri() returns the current
// slot. The next advance() moves to a different slot. The property asserts
// that consecutive get_sri() values always differ for the same eye.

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

// ---------------------------------------------------------------------------
// Property 22: Consecutive frame non-aliasing (random per-eye dispatch order)
//
// For any random sequence of per-eye dispatches, the resource written in
// frame N+1 (after advance) SHALL differ from the resource that was current
// in frame N (before advance). Checked per eye independently.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SRIRingNonAliasing, ConsecutiveFrameNonAliasing, ()) {
    RingBufferModel model;

    // Generate a random sequence of 2–200 dispatch operations.
    const auto num_ops = *rc::gen::inRange(2, 201);

    // Track the previous SRI per eye so we can compare across advances.
    // Initial state: both eyes at slot 0.
    std::array<uint32_t, 2> prev_sri = {model.get_sri(0), model.get_sri(1)};

    for (int i = 0; i < num_ops; ++i) {
        const auto eye = *rc::gen::inRange(0u, 2u);

        // Record what was bound as SHADING_RATE_SOURCE before this advance.
        uint32_t sri_before = model.get_sri(eye);

        // Advance — this is the "frame N+1 dispatch" for this eye.
        model.advance(eye);

        // The newly written slot must differ from the previous frame's slot.
        RC_ASSERT(model.get_sri(eye) != sri_before);

        prev_sri[eye] = model.get_sri(eye);
    }
}

// ---------------------------------------------------------------------------
// Property 22 (targeted): Lockstep non-aliasing
//
// Both eyes advanced in lockstep each frame — verify non-aliasing per eye
// across consecutive frames.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SRIRingNonAliasing, LockstepNonAliasing, ()) {
    RingBufferModel model;

    const auto num_frames = *rc::gen::inRange(1, 201);

    // Do an initial advance for both eyes to establish "frame 0" state.
    model.advance(0);
    model.advance(1);

    for (int f = 1; f < num_frames; ++f) {
        uint32_t left_before  = model.get_sri(0);
        uint32_t right_before = model.get_sri(1);

        model.advance(0);
        model.advance(1);

        // Frame f's written slot must differ from frame f-1's bound slot.
        RC_ASSERT(model.get_sri(0) != left_before);
        RC_ASSERT(model.get_sri(1) != right_before);
    }
}

// ---------------------------------------------------------------------------
// Property 22 (targeted): Single eye non-aliasing
//
// Only one eye advances repeatedly — verify the newly written slot always
// differs from the previous frame's slot.
// ---------------------------------------------------------------------------
RC_GTEST_PROP(SRIRingNonAliasing, SingleEyeNonAliasing, ()) {
    RingBufferModel model;

    const auto eye = *rc::gen::inRange(0u, 2u);
    const auto num_advances = *rc::gen::inRange(2, 201);

    // Initial advance to establish first frame.
    model.advance(eye);

    for (int i = 1; i < num_advances; ++i) {
        uint32_t sri_before = model.get_sri(eye);
        model.advance(eye);
        RC_ASSERT(model.get_sri(eye) != sri_before);
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: WrapAroundNonAlias
//
// After exactly 3 advances (full wrap), the new slot still differs from the
// previous.
// ---------------------------------------------------------------------------
TEST(SRIRingNonAliasing, WrapAroundNonAlias) {
    RingBufferModel model;

    for (uint32_t eye = 0; eye < 2; ++eye) {
        // Advance 3 times — wraps back to slot 0.
        for (int i = 0; i < 3; ++i) {
            uint32_t sri_before = model.get_sri(eye);
            model.advance(eye);
            EXPECT_NE(model.get_sri(eye), sri_before)
                << "Eye " << eye << " aliased after advance " << (i + 1);
        }
    }
}

// ---------------------------------------------------------------------------
// Concrete regression: InitialAdvanceNonAlias
//
// The very first advance produces a different slot than the initial state.
// ---------------------------------------------------------------------------
TEST(SRIRingNonAliasing, InitialAdvanceNonAlias) {
    RingBufferModel model;

    for (uint32_t eye = 0; eye < 2; ++eye) {
        uint32_t initial_sri = model.get_sri(eye);
        model.advance(eye);
        EXPECT_NE(model.get_sri(eye), initial_sri)
            << "Eye " << eye << " first advance returned same slot as initial state";
    }
}
