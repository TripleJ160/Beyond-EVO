// test_config_unit.cpp — Unit tests for the Config subsystem
// Task 3.6: Validates Requirements 10.5, 8.8

#include <windows.h>

#include <gtest/gtest.h>

#include "config.h"
#include "logger.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <chrono>

namespace {

// Write content to a file, truncating if it already exists.
void write_ini(const std::filesystem::path& p, const std::string& content) {
    std::ofstream f(p, std::ios::out | std::ios::trunc);
    f << content;
}

// Send a command string to the named pipe. Returns true on success.
bool send_pipe_command(const std::string& cmd) {
    constexpr LPCSTR PIPE_NAME = R"(\\.\pipe\beyond-evo-ctrl)";

    // Retry briefly — the pipe server thread may not have created the pipe yet.
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 20 && h == INVALID_HANDLE_VALUE; ++attempt) {
        h = CreateFileA(
            PIPE_NAME,
            GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE)
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }

    if (h == INVALID_HANDLE_VALUE)
        return false;

    DWORD written = 0;
    BOOL ok = WriteFile(h, cmd.data(), static_cast<DWORD>(cmd.size()), &written, nullptr);
    CloseHandle(h);
    return ok && written == static_cast<DWORD>(cmd.size());
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// Fixture — owns Logger lifecycle and temp file cleanup.
// ---------------------------------------------------------------------------
class ConfigUnitTest : public ::testing::Test {
protected:
    std::filesystem::path ini_path_;
    std::filesystem::path log_path_;

    void SetUp() override {
        auto tmp = std::filesystem::temp_directory_path();
        ini_path_ = tmp / "beyond_evo_unit_test.ini";
        log_path_ = tmp / "beyond_evo_unit_test.log";

        std::error_code ec;
        std::filesystem::remove(ini_path_, ec);
        std::filesystem::remove(log_path_, ec);

        beyond_evo::Logger::instance().init(log_path_);
    }

    void TearDown() override {
        beyond_evo::Logger::instance().shutdown();

        std::error_code ec;
        std::filesystem::remove(ini_path_, ec);
        std::filesystem::remove(log_path_, ec);
    }
};

// ---------------------------------------------------------------------------
// Test 1 — Config reload applies new values within one frame boundary
// Validates: Requirement 10.5
//
// "Within one frame boundary" means synchronously: get() called immediately
// after reload() must return the updated values without any additional wait.
// ---------------------------------------------------------------------------
TEST_F(ConfigUnitTest, ReloadAppliesNewValuesWithinOneFrameBoundary) {
    // Write initial INI.
    write_ini(ini_path_,
        "[DFR]\n"
        "foveal_radius   = 0.20\n"
        "mid_radius      = 0.40\n"
        "smoothing_alpha = 0.70\n"
        "\n"
        "[DLSS]\n"
        "jitter_clamp_max    = 0.3\n"
        "jitter_clamp_enable = true\n"
        "jitter_mirror_mode  = false\n"
        "\n"
        "[VRS]\n"
        "vrs_fallback_enable = true\n");

    beyond_evo::ConfigSystem cfg;
    cfg.init(ini_path_);

    // Verify initial values.
    {
        auto c = cfg.get();
        EXPECT_FLOAT_EQ(c.foveal_radius,   0.20f);
        EXPECT_FLOAT_EQ(c.mid_radius,      0.40f);
        EXPECT_FLOAT_EQ(c.smoothing_alpha, 0.70f);
        EXPECT_FLOAT_EQ(c.jitter_clamp_max, 0.3f);
        EXPECT_TRUE(c.jitter_clamp_enable);
        EXPECT_FALSE(c.jitter_mirror_mode);
        EXPECT_TRUE(c.vrs_fallback_enable);
    }

    // Overwrite INI with new values.
    write_ini(ini_path_,
        "[DFR]\n"
        "foveal_radius   = 0.10\n"
        "mid_radius      = 0.25\n"
        "smoothing_alpha = 0.90\n"
        "\n"
        "[DLSS]\n"
        "jitter_clamp_max    = 0.8\n"
        "jitter_clamp_enable = false\n"
        "jitter_mirror_mode  = true\n"
        "\n"
        "[VRS]\n"
        "vrs_fallback_enable = false\n");

    // reload() must apply new values synchronously — no sleep required.
    cfg.reload();

    // Immediately verify new values are visible (within one frame boundary).
    {
        auto c = cfg.get();
        EXPECT_FLOAT_EQ(c.foveal_radius,   0.10f)
            << "foveal_radius must reflect new INI value after reload()";
        EXPECT_FLOAT_EQ(c.mid_radius,      0.25f)
            << "mid_radius must reflect new INI value after reload()";
        EXPECT_FLOAT_EQ(c.smoothing_alpha, 0.90f)
            << "smoothing_alpha must reflect new INI value after reload()";
        EXPECT_FLOAT_EQ(c.jitter_clamp_max, 0.8f)
            << "jitter_clamp_max must reflect new INI value after reload()";
        EXPECT_FALSE(c.jitter_clamp_enable)
            << "jitter_clamp_enable must reflect new INI value after reload()";
        EXPECT_TRUE(c.jitter_mirror_mode)
            << "jitter_mirror_mode must reflect new INI value after reload()";
        EXPECT_FALSE(c.vrs_fallback_enable)
            << "vrs_fallback_enable must reflect new INI value after reload()";
    }
}

// ---------------------------------------------------------------------------
// Test 2 — Independent toggle of jitter_clamp and jitter_mirror via named pipe
// Validates: Requirement 8.8
//
// Toggling one flag via the pipe must not affect the other.
// ---------------------------------------------------------------------------
TEST_F(ConfigUnitTest, IndependentJitterToggleViaPipe) {
    // Initial state: jitter_clamp_enable=true, jitter_mirror_mode=false.
    write_ini(ini_path_,
        "[DLSS]\n"
        "jitter_clamp_enable = true\n"
        "jitter_mirror_mode  = false\n");

    beyond_evo::ConfigSystem cfg;
    cfg.init(ini_path_);
    cfg.start_pipe_server();

    // ── Step 1: disable jitter_clamp only ────────────────────────────────────
    ASSERT_TRUE(send_pipe_command("jitter_clamp off"))
        << "Failed to send 'jitter_clamp off' to named pipe";

    // Allow the pipe server thread to process the command.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    {
        auto c = cfg.get();
        EXPECT_FALSE(c.jitter_clamp_enable)
            << "jitter_clamp_enable must be false after 'jitter_clamp off'";
        EXPECT_FALSE(c.jitter_mirror_mode)
            << "jitter_mirror_mode must remain false (unchanged) after 'jitter_clamp off'";
    }

    // ── Step 2: enable jitter_mirror only ────────────────────────────────────
    ASSERT_TRUE(send_pipe_command("jitter_mirror on"))
        << "Failed to send 'jitter_mirror on' to named pipe";

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    {
        auto c = cfg.get();
        EXPECT_FALSE(c.jitter_clamp_enable)
            << "jitter_clamp_enable must still be false after 'jitter_mirror on'";
        EXPECT_TRUE(c.jitter_mirror_mode)
            << "jitter_mirror_mode must be true after 'jitter_mirror on'";
    }

    cfg.shutdown();
}
