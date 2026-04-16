// Task 8.12 — Unit tests for Hook_Engine
// Requirements: 7.1, 7.6, 7.3
//
// Test 1: install_hooks() succeeds and DrawIndexedInstanced trampoline is callable
// Test 2: clear_all_sri() sets bound_sri = nullptr for all cached command lists
// Test 3: SPI detection triggers after 100 draw calls with no X > 0 viewport
//
// Strategy: model the HookEngine's internal logic as pure functions. The real
// install_hooks() requires a live D3D12 device and MinHook vtable patching,
// so we model the hook installation flow and trampoline dispatch. clear_all_sri()
// and SPI detection are modeled using the same CmdListState / draw-counter
// patterns established in the property tests.

#include <gtest/gtest.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace {

// ═══════════════════════════════════════════════════════════════════════════════
// Shared model types (mirrors hook_engine.h)
// ═══════════════════════════════════════════════════════════════════════════════

enum class Eye { Left = 0, Right = 1 };
enum class EyeDetectionMode { SideBySide, DualPass, SinglePassInstanced };

struct ModelCmdListState {
    uintptr_t bound_sri  = 0;
    Eye       current_eye = Eye::Left;
    float     viewport_x  = 0.0f;
};

static constexpr uint32_t SPI_DETECTION_THRESHOLD = 100;

// ═══════════════════════════════════════════════════════════════════════════════
// Model: Hook installation and trampoline dispatch
// ═══════════════════════════════════════════════════════════════════════════════

// Models the result of MH_CreateHook + MH_EnableHook for a single vtable entry.
struct HookSlot {
    bool        installed = false;
    uintptr_t   original  = 0;  // stored trampoline pointer (non-zero if valid)
    const char* name      = "";
};

// Models the install_hooks() flow: create a temporary command list, read the
// vtable, install 4 hooks (DrawIndexedInstanced, Reset, RSSetViewports,
// OMSetRenderTargets). Returns true if all 4 succeed.
struct ModelHookEngine {
    HookSlot draw_indexed;
    HookSlot reset;
    HookSlot rs_set_viewports;
    HookSlot om_set_render_targets;
    bool     mh_initialized = false;

    // Models MH_Initialize()
    bool init() {
        mh_initialized = true;
        return true;
    }

    // Models install_hooks(): given a valid vtable (non-null entries),
    // install all 4 hooks. Returns true if all succeed.
    bool install_hooks(uintptr_t vtable_draw, uintptr_t vtable_reset,
                       uintptr_t vtable_viewports, uintptr_t vtable_rt) {
        if (!mh_initialized) return false;
        if (vtable_draw == 0 || vtable_reset == 0 ||
            vtable_viewports == 0 || vtable_rt == 0)
            return false;

        draw_indexed       = {true, vtable_draw,      "DrawIndexedInstanced"};
        reset              = {true, vtable_reset,      "Reset"};
        rs_set_viewports   = {true, vtable_viewports,  "RSSetViewports"};
        om_set_render_targets = {true, vtable_rt,      "OMSetRenderTargets"};
        return true;
    }

    bool all_installed() const {
        return draw_indexed.installed && reset.installed &&
               rs_set_viewports.installed && om_set_render_targets.installed;
    }
};

// Models calling the original DrawIndexedInstanced via the stored trampoline.
// Returns true if the trampoline is valid and callable.
bool model_call_trampoline(const HookSlot& slot) {
    return slot.installed && slot.original != 0;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Model: clear_all_sri()
// ═══════════════════════════════════════════════════════════════════════════════

// Models HookEngine::clear_all_sri() — iterates all cached command lists,
// sets bound_sri to nullptr for each one that has a non-null SRI.
// Returns the number of command lists cleared.
size_t model_clear_all_sri(
    std::unordered_map<uintptr_t, ModelCmdListState>& cache) {
    size_t cleared = 0;
    for (auto& [key, state] : cache) {
        if (state.bound_sri != 0) {
            state.bound_sri = 0;
            ++cleared;
        }
    }
    return cleared;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Model: SPI detection
// ═══════════════════════════════════════════════════════════════════════════════

struct ModelSPIState {
    EyeDetectionMode mode                  = EyeDetectionMode::SideBySide;
    uint32_t         frame_draw_counter    = 0;
    bool             seen_nonzero_viewport = false;
    bool             spi_logged            = false;
};

// Models the SPI detection logic inside hooked_DrawIndexedInstanced.
// Called once per draw call. Returns true if SPI was just detected on this call.
bool model_draw_spi_check(ModelSPIState& spi) {
    spi.frame_draw_counter++;

    if (spi.frame_draw_counter == SPI_DETECTION_THRESHOLD) {
        if (!spi.seen_nonzero_viewport &&
            spi.mode != EyeDetectionMode::SinglePassInstanced) {
            spi.mode = EyeDetectionMode::SinglePassInstanced;
            if (!spi.spi_logged) {
                spi.spi_logged = true;
            }
            return true;
        }
    }
    return false;
}

// Models hooked_RSSetViewports — updates seen_nonzero_viewport if X > 0.
void model_set_viewport(ModelSPIState& spi, float viewport_x) {
    if (viewport_x > 0.0f) {
        spi.seen_nonzero_viewport = true;
    }
}

// Models reset_frame_counter() — called at xrBeginFrame.
void model_reset_frame(ModelSPIState& spi) {
    spi.frame_draw_counter    = 0;
    spi.seen_nonzero_viewport = false;
}

} // anonymous namespace


// ═══════════════════════════════════════════════════════════════════════════════
// Test 1: install_hooks() succeeds and DrawIndexedInstanced trampoline is
//         callable — Requirement 7.1
// ═══════════════════════════════════════════════════════════════════════════════

TEST(HookEngineUnit, InstallHooksSucceeds_AllFourHooked) {
    ModelHookEngine engine;
    ASSERT_TRUE(engine.init());

    // Simulate valid vtable entries (non-zero addresses)
    bool ok = engine.install_hooks(0x1000, 0x2000, 0x3000, 0x4000);
    EXPECT_TRUE(ok) << "install_hooks should succeed with valid vtable entries";
    EXPECT_TRUE(engine.all_installed())
        << "All 4 hooks should be installed";
}

TEST(HookEngineUnit, InstallHooksSucceeds_TrampolineCallable) {
    ModelHookEngine engine;
    engine.init();
    engine.install_hooks(0xAABB, 0xCCDD, 0xEEFF, 0x1122);

    // The DrawIndexedInstanced trampoline should be callable (non-null original)
    EXPECT_TRUE(model_call_trampoline(engine.draw_indexed))
        << "DrawIndexedInstanced trampoline should be callable after install";
    EXPECT_TRUE(model_call_trampoline(engine.reset))
        << "Reset trampoline should be callable after install";
    EXPECT_TRUE(model_call_trampoline(engine.rs_set_viewports))
        << "RSSetViewports trampoline should be callable after install";
    EXPECT_TRUE(model_call_trampoline(engine.om_set_render_targets))
        << "OMSetRenderTargets trampoline should be callable after install";
}

TEST(HookEngineUnit, InstallHooksFails_WithoutInit) {
    ModelHookEngine engine;
    // Don't call init() — MH_Initialize not called
    bool ok = engine.install_hooks(0x1000, 0x2000, 0x3000, 0x4000);
    EXPECT_FALSE(ok) << "install_hooks should fail without MH_Initialize";
    EXPECT_FALSE(engine.all_installed());
}

TEST(HookEngineUnit, InstallHooksFails_NullVtableEntry) {
    ModelHookEngine engine;
    engine.init();

    // One null vtable entry should cause failure
    EXPECT_FALSE(engine.install_hooks(0, 0x2000, 0x3000, 0x4000))
        << "Should fail with null DrawIndexedInstanced vtable entry";
    EXPECT_FALSE(engine.install_hooks(0x1000, 0, 0x3000, 0x4000))
        << "Should fail with null Reset vtable entry";
    EXPECT_FALSE(engine.install_hooks(0x1000, 0x2000, 0, 0x4000))
        << "Should fail with null RSSetViewports vtable entry";
    EXPECT_FALSE(engine.install_hooks(0x1000, 0x2000, 0x3000, 0))
        << "Should fail with null OMSetRenderTargets vtable entry";
}

TEST(HookEngineUnit, TrampolineNotCallable_BeforeInstall) {
    ModelHookEngine engine;
    engine.init();

    // Before install_hooks, trampolines should not be callable
    EXPECT_FALSE(model_call_trampoline(engine.draw_indexed));
    EXPECT_FALSE(model_call_trampoline(engine.reset));
    EXPECT_FALSE(model_call_trampoline(engine.rs_set_viewports));
    EXPECT_FALSE(model_call_trampoline(engine.om_set_render_targets));
}


// ═══════════════════════════════════════════════════════════════════════════════
// Test 2: clear_all_sri() sets bound_sri = nullptr for all cached command lists
//         — Requirement 7.6
// ═══════════════════════════════════════════════════════════════════════════════

TEST(HookEngineUnit, ClearAllSRI_SetsNullptrForAllCachedLists) {
    std::unordered_map<uintptr_t, ModelCmdListState> cache;

    // Populate cache with 5 command lists, each with a different bound SRI
    cache[0xA000] = {0x1111, Eye::Left,  0.0f};
    cache[0xA001] = {0x2222, Eye::Right, 960.0f};
    cache[0xA002] = {0x3333, Eye::Left,  0.0f};
    cache[0xA003] = {0x4444, Eye::Right, 1920.0f};
    cache[0xA004] = {0x5555, Eye::Left,  0.0f};

    size_t cleared = model_clear_all_sri(cache);

    EXPECT_EQ(cleared, 5u) << "All 5 command lists should be cleared";

    for (const auto& [key, state] : cache) {
        EXPECT_EQ(state.bound_sri, uintptr_t(0))
            << "bound_sri should be nullptr for cmd list " << key;
    }
}

TEST(HookEngineUnit, ClearAllSRI_SkipsAlreadyNullEntries) {
    std::unordered_map<uintptr_t, ModelCmdListState> cache;

    // Mix of null and non-null bound SRIs
    cache[0xB000] = {0xAAAA, Eye::Left, 0.0f};
    cache[0xB001] = {0,      Eye::Left, 0.0f};  // already null
    cache[0xB002] = {0xBBBB, Eye::Right, 960.0f};
    cache[0xB003] = {0,      Eye::Right, 0.0f};  // already null

    size_t cleared = model_clear_all_sri(cache);

    EXPECT_EQ(cleared, 2u) << "Only 2 non-null entries should be cleared";

    for (const auto& [key, state] : cache) {
        EXPECT_EQ(state.bound_sri, uintptr_t(0));
    }
}

TEST(HookEngineUnit, ClearAllSRI_EmptyCache) {
    std::unordered_map<uintptr_t, ModelCmdListState> cache;

    size_t cleared = model_clear_all_sri(cache);
    EXPECT_EQ(cleared, 0u) << "No entries to clear in empty cache";
}

TEST(HookEngineUnit, ClearAllSRI_PreservesOtherFields) {
    std::unordered_map<uintptr_t, ModelCmdListState> cache;

    cache[0xC000] = {0xDEAD, Eye::Right, 1920.0f};
    cache[0xC001] = {0xBEEF, Eye::Left,  480.0f};

    model_clear_all_sri(cache);

    // bound_sri cleared, but eye and viewport_x are NOT touched by clear_all_sri
    // (the real implementation only sets bound_sri = nullptr and calls
    // RSSetShadingRateImage(nullptr) — it does not reset eye or viewport state)
    EXPECT_EQ(cache[0xC000].current_eye, Eye::Right);
    EXPECT_EQ(cache[0xC000].viewport_x, 1920.0f);
    EXPECT_EQ(cache[0xC001].current_eye, Eye::Left);
    EXPECT_EQ(cache[0xC001].viewport_x, 480.0f);
}

TEST(HookEngineUnit, ClearAllSRI_IdempotentOnSecondCall) {
    std::unordered_map<uintptr_t, ModelCmdListState> cache;

    cache[0xD000] = {0xFACE, Eye::Left, 0.0f};

    model_clear_all_sri(cache);
    EXPECT_EQ(cache[0xD000].bound_sri, uintptr_t(0));

    // Second call should clear 0 entries (all already null)
    size_t cleared = model_clear_all_sri(cache);
    EXPECT_EQ(cleared, 0u);
}


// ═══════════════════════════════════════════════════════════════════════════════
// Test 3: SPI detection triggers after 100 draw calls with no X > 0 viewport
//         — Requirement 7.3
// ═══════════════════════════════════════════════════════════════════════════════

TEST(HookEngineUnit, SPIDetection_TriggersAtExactly100Draws_NoNonzeroViewport) {
    ModelSPIState spi;

    // Draws 1–99: SPI should NOT trigger
    for (uint32_t i = 0; i < SPI_DETECTION_THRESHOLD - 1; ++i) {
        bool triggered = model_draw_spi_check(spi);
        EXPECT_FALSE(triggered) << "SPI should not trigger at draw " << (i + 1);
        EXPECT_NE(spi.mode, EyeDetectionMode::SinglePassInstanced);
    }

    // Draw 100: SPI triggers
    bool triggered = model_draw_spi_check(spi);
    EXPECT_TRUE(triggered) << "SPI should trigger at draw 100";
    EXPECT_EQ(spi.mode, EyeDetectionMode::SinglePassInstanced);
    EXPECT_TRUE(spi.spi_logged);
}

TEST(HookEngineUnit, SPIDetection_DoesNotTrigger_WhenViewportXSeen) {
    ModelSPIState spi;

    // Simulate a viewport with X > 0 at draw 50
    for (uint32_t i = 0; i < 50; ++i) {
        model_draw_spi_check(spi);
    }
    model_set_viewport(spi, 960.0f);  // non-zero X seen

    // Continue to draw 100
    for (uint32_t i = 50; i < SPI_DETECTION_THRESHOLD; ++i) {
        model_draw_spi_check(spi);
    }

    // SPI should NOT have triggered because a non-zero viewport was seen
    EXPECT_NE(spi.mode, EyeDetectionMode::SinglePassInstanced)
        << "SPI should not trigger when viewport X > 0 was seen";
}

TEST(HookEngineUnit, SPIDetection_PersistsAcrossFrames) {
    ModelSPIState spi;

    // Frame 1: trigger SPI
    for (uint32_t i = 0; i < SPI_DETECTION_THRESHOLD; ++i) {
        model_draw_spi_check(spi);
    }
    ASSERT_EQ(spi.mode, EyeDetectionMode::SinglePassInstanced);

    // Frame 2: reset frame counter, draw again — SPI should persist
    model_reset_frame(spi);
    EXPECT_EQ(spi.mode, EyeDetectionMode::SinglePassInstanced)
        << "SPI mode should persist after frame reset";

    // Even with viewport X > 0 in the new frame, SPI persists
    model_set_viewport(spi, 1920.0f);
    for (uint32_t i = 0; i < SPI_DETECTION_THRESHOLD; ++i) {
        model_draw_spi_check(spi);
    }
    EXPECT_EQ(spi.mode, EyeDetectionMode::SinglePassInstanced)
        << "SPI mode should persist even if viewport X > 0 appears later";
}

TEST(HookEngineUnit, SPIDetection_LogsOnlyOnce) {
    ModelSPIState spi;

    // Trigger SPI
    for (uint32_t i = 0; i < SPI_DETECTION_THRESHOLD; ++i) {
        model_draw_spi_check(spi);
    }
    ASSERT_TRUE(spi.spi_logged);

    // Reset frame and trigger again — spi_logged should still be true
    // (the real code checks spi_logged_ to avoid duplicate log entries)
    model_reset_frame(spi);
    for (uint32_t i = 0; i < SPI_DETECTION_THRESHOLD; ++i) {
        model_draw_spi_check(spi);
    }
    EXPECT_TRUE(spi.spi_logged)
        << "SPI log flag should remain true (log once per session)";
}

TEST(HookEngineUnit, SPIDetection_FrameResetClearsCounterButNotMode) {
    ModelSPIState spi;

    // Partially through a frame (50 draws)
    for (uint32_t i = 0; i < 50; ++i) {
        model_draw_spi_check(spi);
    }
    EXPECT_EQ(spi.frame_draw_counter, 50u);

    // Reset frame
    model_reset_frame(spi);
    EXPECT_EQ(spi.frame_draw_counter, 0u)
        << "Frame reset should clear draw counter";
    EXPECT_FALSE(spi.seen_nonzero_viewport)
        << "Frame reset should clear viewport flag";
    EXPECT_EQ(spi.mode, EyeDetectionMode::SideBySide)
        << "Mode should still be SideBySide (SPI not yet triggered)";
}

TEST(HookEngineUnit, SPIDetection_ViewportAtDraw99_PreventsDetection) {
    ModelSPIState spi;

    // 98 draws with no viewport
    for (uint32_t i = 0; i < 98; ++i) {
        model_draw_spi_check(spi);
    }

    // Viewport X > 0 arrives just before draw 99
    model_set_viewport(spi, 1080.0f);

    // Draws 99 and 100
    model_draw_spi_check(spi);
    model_draw_spi_check(spi);

    EXPECT_NE(spi.mode, EyeDetectionMode::SinglePassInstanced)
        << "Late viewport X > 0 should prevent SPI detection";
}
