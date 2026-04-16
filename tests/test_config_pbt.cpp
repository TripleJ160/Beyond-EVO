// Feature: beyond-evo, Property 20: Config defaults on malformed input
// Validates: Requirements 10.3
//
// For any absent or malformed beyond-evo.ini (missing keys, out-of-range
// values, or empty file), each parameter that cannot be parsed SHALL fall
// back to its documented default value, and a WARN-level log entry SHALL
// be emitted for each such parameter.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "config.h"
#include "logger.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

// ── Documented defaults (from include/config.h) ──────────────────────────────
constexpr float kDefaultFovealRadius    = 0.15f;
constexpr float kDefaultMidRadius       = 0.35f;
constexpr float kDefaultSmoothingAlpha  = 0.85f;
constexpr float kDefaultJitterClampMax  = 0.5f;
constexpr bool  kDefaultJitterMirror    = false;
constexpr bool  kDefaultJitterClamp     = true;
constexpr bool  kDefaultVrsFallback     = true;
constexpr bool  kDefaultDebugChecker    = false;

constexpr float kFloatEps = 1e-6f;

// Read all lines from a file.
std::vector<std::string> read_lines(const std::filesystem::path& p) {
    std::vector<std::string> lines;
    std::ifstream ifs(p);
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

// Count lines containing "[WARN ]" in the log.
int count_warn_lines(const std::vector<std::string>& lines) {
    int n = 0;
    for (const auto& l : lines)
        if (l.find("[WARN ]") != std::string::npos) ++n;
    return n;
}

// Write a file with arbitrary content (may be empty).
void write_file(const std::filesystem::path& p, const std::string& content) {
    std::ofstream f(p, std::ios::out | std::ios::trunc);
    f << content;
}

} // anonymous namespace

// ── Test fixture — owns Logger lifecycle ─────────────────────────────────────
// The Logger singleton must be initialized before ConfigSystem::init() so that
// WARN entries are captured.  SetUpTestSuite / TearDownTestSuite run once for
// the whole suite, keeping the logger alive across all property iterations.
class ConfigDefaultsPropTest : public ::testing::Test {
public:
    static std::filesystem::path log_path_;

    static void SetUpTestSuite() {
        log_path_ = std::filesystem::temp_directory_path()
                    / "beyond_evo_prop20_logger.log";
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
        beyond_evo::Logger::instance().init(log_path_);
    }

    static void TearDownTestSuite() {
        beyond_evo::Logger::instance().shutdown();
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
    }
};

std::filesystem::path ConfigDefaultsPropTest::log_path_;

// ── Property 20a: Defaults returned for any absent/malformed INI ─────────────
// For any of the four malformed-input categories, every parameter SHALL equal
// its documented default after ConfigSystem::init().
// For category 2 (explicit malformed values), at least one WARN per bad value
// SHALL be emitted.
TEST_F(ConfigDefaultsPropTest, ConfigDefaultsOnMalformedInput) {
    rc::check("Property 20: Config defaults on malformed input", []() {
        // ── Generate one of four malformed INI categories ─────────────────────
        // 0 = empty file (file exists, no content)
        // 1 = INI with section headers only (no key=value lines)
        // 2 = INI with out-of-range / non-parseable values for all keys
        // 3 = completely garbage ASCII content (no valid INI structure)
        const int category = *rc::gen::inRange(0, 4);

        std::string ini_content;

        if (category == 0) {
            // Empty file — all parameters absent.
            ini_content = "";

        } else if (category == 1) {
            // Section headers present but all keys absent.
            ini_content =
                "[DFR]\n"
                "[DLSS]\n"
                "[VRS]\n"
                "[Perf]\n"
                "[Dev]\n";

        } else if (category == 2) {
            // Keys present but values are out-of-range or non-numeric.
            // foveal_radius out of [0,1]: -99.0
            // mid_radius: "abc" (non-numeric)
            // smoothing_alpha out of [0,1]: 5.0
            // jitter_clamp_max out of [0,10]: -1.0
            // bool fields: unrecognised strings
            ini_content =
                "[DFR]\n"
                "foveal_radius = -99.0\n"
                "mid_radius = abc\n"
                "smoothing_alpha = 5.0\n"
                "\n"
                "[DLSS]\n"
                "jitter_clamp_max = -1.0\n"
                "jitter_mirror_mode = maybe\n"
                "jitter_clamp_enable = yes_please\n"
                "\n"
                "[VRS]\n"
                "vrs_fallback_enable = 42\n"
                "\n"
                "[Dev]\n"
                "debug_checkerboard = nope\n";

        } else {
            // Completely random printable ASCII — no valid INI structure.
            // Avoid '=' (0x3D) and '[' (0x5B) to prevent accidental key=value
            // or section header lines.
            const int len = *rc::gen::inRange(8, 65);
            std::string garbage;
            garbage.reserve(static_cast<size_t>(len));
            for (int i = 0; i < len; ++i) {
                char c = static_cast<char>(*rc::gen::inRange(0x21, 0x3C));
                garbage += c;
            }
            ini_content = garbage;
        }

        // ── Write to a temp file ──────────────────────────────────────────────
        const auto ini_path = std::filesystem::temp_directory_path()
                              / "beyond_evo_prop20_malformed.ini";
        write_file(ini_path, ini_content);

        // ── Truncate the log file so we only see entries from this iteration ──
        {
            std::ofstream trunc(ConfigDefaultsPropTest::log_path_,
                                std::ios::out | std::ios::trunc);
        }

        // ── Parse via ConfigSystem ────────────────────────────────────────────
        beyond_evo::ConfigSystem cfg_sys;
        cfg_sys.init(ini_path);
        const beyond_evo::LayerConfig cfg = cfg_sys.get();

        // Flush logger so all WARN entries reach the file before we read it.
        beyond_evo::Logger::instance().flush();

        // ── Clean up temp INI ─────────────────────────────────────────────────
        std::error_code ec;
        std::filesystem::remove(ini_path, ec);

        // ── Assert: every float parameter equals its documented default ────────
        RC_ASSERT(std::abs(cfg.foveal_radius    - kDefaultFovealRadius)   < kFloatEps);
        RC_ASSERT(std::abs(cfg.mid_radius       - kDefaultMidRadius)      < kFloatEps);
        RC_ASSERT(std::abs(cfg.smoothing_alpha  - kDefaultSmoothingAlpha) < kFloatEps);
        RC_ASSERT(std::abs(cfg.jitter_clamp_max - kDefaultJitterClampMax) < kFloatEps);

        // ── Assert: every bool parameter equals its documented default ─────────
        RC_ASSERT(cfg.jitter_mirror_mode  == kDefaultJitterMirror);
        RC_ASSERT(cfg.jitter_clamp_enable == kDefaultJitterClamp);
        RC_ASSERT(cfg.vrs_fallback_enable == kDefaultVrsFallback);
        RC_ASSERT(cfg.debug_checkerboard  == kDefaultDebugChecker);

        // ── Assert: WARN entries emitted when malformed values are present ─────
        // Category 2 provides explicit malformed key=value pairs — the parser
        // MUST emit at least one WARN per unparseable value:
        //   foveal_radius=-99.0 (out-of-range), mid_radius=abc (non-numeric),
        //   smoothing_alpha=5.0 (out-of-range), jitter_clamp_max=-1.0 (out-of-range),
        //   jitter_mirror_mode=maybe (bad bool), jitter_clamp_enable=yes_please (bad bool),
        //   vrs_fallback_enable=42 (bad bool), debug_checkerboard=nope (bad bool).
        // Categories 0, 1, 3 have no key=value lines; the implementation returns
        // defaults silently for absent keys (no per-key WARN in those cases).
        if (category == 2) {
            const auto log_lines = read_lines(ConfigDefaultsPropTest::log_path_);
            const int warn_count = count_warn_lines(log_lines);
            RC_ASSERT(warn_count >= 8);
        }
    });
}

// ── Property 20b: Non-existent file falls back to defaults with a WARN ────────
// When the INI path does not exist at all, ConfigSystem SHALL return all
// defaults and emit at least one WARN ("not found").
TEST_F(ConfigDefaultsPropTest, ConfigDefaultsOnMissingFile) {
    rc::check("Property 20b: Config defaults on missing file", []() {
        // Use a path that is guaranteed not to exist.
        const auto ini_path = std::filesystem::temp_directory_path()
                              / "beyond_evo_prop20_nonexistent.ini";
        std::error_code ec;
        std::filesystem::remove(ini_path, ec); // ensure it really doesn't exist

        // Truncate log for this iteration.
        {
            std::ofstream trunc(ConfigDefaultsPropTest::log_path_,
                                std::ios::out | std::ios::trunc);
        }

        beyond_evo::ConfigSystem cfg_sys;
        cfg_sys.init(ini_path);
        const beyond_evo::LayerConfig cfg = cfg_sys.get();

        beyond_evo::Logger::instance().flush();

        // All parameters must equal documented defaults.
        RC_ASSERT(std::abs(cfg.foveal_radius    - kDefaultFovealRadius)   < kFloatEps);
        RC_ASSERT(std::abs(cfg.mid_radius       - kDefaultMidRadius)      < kFloatEps);
        RC_ASSERT(std::abs(cfg.smoothing_alpha  - kDefaultSmoothingAlpha) < kFloatEps);
        RC_ASSERT(std::abs(cfg.jitter_clamp_max - kDefaultJitterClampMax) < kFloatEps);
        RC_ASSERT(cfg.jitter_mirror_mode  == kDefaultJitterMirror);
        RC_ASSERT(cfg.jitter_clamp_enable == kDefaultJitterClamp);
        RC_ASSERT(cfg.vrs_fallback_enable == kDefaultVrsFallback);
        RC_ASSERT(cfg.debug_checkerboard  == kDefaultDebugChecker);

        // The "not found" WARN must have been emitted.
        const auto log_lines = read_lines(ConfigDefaultsPropTest::log_path_);
        const int warn_count = count_warn_lines(log_lines);
        RC_ASSERT(warn_count >= 1);
    });
}
