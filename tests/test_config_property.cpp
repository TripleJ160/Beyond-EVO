// Feature: beyond-evo, Property 19: Config parameter parsing completeness
// Validates: Requirements 10.2
//
// For any well-formed INI with valid values, all parameters SHALL be parsed
// and stored matching file contents.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "config.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

// Write a complete INI file with all supported parameters set to the given values.
void write_ini(const std::filesystem::path& path,
               float foveal_radius,
               float mid_radius,
               float smoothing_alpha,
               float jitter_clamp_max,
               bool  jitter_mirror_mode,
               bool  jitter_clamp_enable,
               bool  vrs_fallback_enable,
               float budget_warn_ms)
{
    std::ofstream f(path, std::ios::out | std::ios::trunc);

    auto bool_str = [](bool b) { return b ? "true" : "false"; };

    f << "[DFR]\n";
    f << "foveal_radius = "   << foveal_radius   << "\n";
    f << "mid_radius = "      << mid_radius       << "\n";
    f << "smoothing_alpha = " << smoothing_alpha  << "\n";
    f << "\n";
    f << "[DLSS]\n";
    f << "jitter_clamp_max = "    << jitter_clamp_max              << "\n";
    f << "jitter_mirror_mode = "  << bool_str(jitter_mirror_mode)  << "\n";
    f << "jitter_clamp_enable = " << bool_str(jitter_clamp_enable) << "\n";
    f << "\n";
    f << "[VRS]\n";
    f << "vrs_fallback_enable = " << bool_str(vrs_fallback_enable) << "\n";
    f << "\n";
    f << "[Perf]\n";
    f << "budget_warn_ms = " << budget_warn_ms << "\n";
}

} // anonymous namespace

class ConfigParsingPropTest : public ::testing::Test {};

RC_GTEST_FIXTURE_PROP(ConfigParsingPropTest, ConfigParameterParsingCompleteness, ())
{
    // ── Generate valid parameter values ──────────────────────────────────────

    // foveal_radius: [0.01, 0.49] — must stay below mid_radius
    const float foveal_radius = *rc::gen::map(
        rc::gen::inRange(1, 49),
        [](int v) { return static_cast<float>(v) / 100.0f; });

    // mid_radius: [foveal_radius + 0.01, 0.99]
    const int foveal_int = static_cast<int>(foveal_radius * 100.0f + 0.5f);
    const int mid_lo = foveal_int + 1;   // at least one step above foveal
    RC_PRE(mid_lo <= 99);
    const float mid_radius = *rc::gen::map(
        rc::gen::inRange(mid_lo, 100),
        [](int v) { return static_cast<float>(v) / 100.0f; });

    // smoothing_alpha: [0.0, 1.0] — 101 discrete steps
    const float smoothing_alpha = *rc::gen::map(
        rc::gen::inRange(0, 101),
        [](int v) { return static_cast<float>(v) / 100.0f; });

    // jitter_clamp_max: [0.0, 10.0] — 1001 discrete steps
    const float jitter_clamp_max = *rc::gen::map(
        rc::gen::inRange(0, 1001),
        [](int v) { return static_cast<float>(v) / 100.0f; });

    // bools: arbitrary
    const bool jitter_mirror_mode  = *rc::gen::arbitrary<bool>();
    const bool jitter_clamp_enable = *rc::gen::arbitrary<bool>();
    const bool vrs_fallback_enable = *rc::gen::arbitrary<bool>();

    // budget_warn_ms: [0.0, 100.0] — 10001 discrete steps
    const float budget_warn_ms = *rc::gen::map(
        rc::gen::inRange(0, 10001),
        [](int v) { return static_cast<float>(v) / 100.0f; });

    // ── Write INI to a temp file ──────────────────────────────────────────────
    const auto tmp_path = std::filesystem::temp_directory_path()
                          / "beyond_evo_config_prop_test.ini";

    write_ini(tmp_path,
              foveal_radius, mid_radius, smoothing_alpha,
              jitter_clamp_max, jitter_mirror_mode, jitter_clamp_enable,
              vrs_fallback_enable, budget_warn_ms);

    // ── Parse via ConfigSystem ────────────────────────────────────────────────
    beyond_evo::ConfigSystem cfg_sys;
    cfg_sys.init(tmp_path);
    const beyond_evo::LayerConfig cfg = cfg_sys.get();

    // ── Clean up temp file ────────────────────────────────────────────────────
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);

    // ── Assert every parameter matches what was written ───────────────────────
    // Use a small epsilon for float comparisons to account for round-trip
    // through text (sprintf / from_chars).
    constexpr float kEps = 1e-4f;

    RC_ASSERT(std::abs(cfg.foveal_radius   - foveal_radius)   < kEps);
    RC_ASSERT(std::abs(cfg.mid_radius      - mid_radius)      < kEps);
    RC_ASSERT(std::abs(cfg.smoothing_alpha - smoothing_alpha) < kEps);
    RC_ASSERT(std::abs(cfg.jitter_clamp_max - jitter_clamp_max) < kEps);
    RC_ASSERT(cfg.jitter_mirror_mode  == jitter_mirror_mode);
    RC_ASSERT(cfg.jitter_clamp_enable == jitter_clamp_enable);
    RC_ASSERT(cfg.vrs_fallback_enable == vrs_fallback_enable);
    RC_ASSERT(std::abs(cfg.budget_warn_ms - budget_warn_ms) < kEps);
}
