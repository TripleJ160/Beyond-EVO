// config.cpp — BEYOND-EVO configuration subsystem implementation
// Requirements: 10.1, 10.2, 10.3, 10.4, 10.5, 8.5, 8.8

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "config.h"
#include "logger.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

namespace beyond_evo {

// ── Internal helpers ─────────────────────────────────────────────────────────

namespace {

// Trim leading/trailing ASCII whitespace in-place.
static std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
        ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
        --end;
    return std::string(sv.substr(start, end - start));
}

// Convert string to lowercase copy.
static std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Parse a float from a string; returns false if conversion fails.
static bool parse_float(const std::string& s, float& out) {
    auto result = std::from_chars(s.data(), s.data() + s.size(), out);
    return result.ec == std::errc{};
}

// Parse a bool from "true"/"false"/"1"/"0"; returns false if unrecognised.
static bool parse_bool(const std::string& s, bool& out) {
    std::string lower = to_lower(s);
    if (lower == "true" || lower == "1") { out = true;  return true; }
    if (lower == "false"|| lower == "0") { out = false; return true; }
    return false;
}

// Validate float is within [lo, hi]; logs WARN and returns false if not.
static bool validate_float(const char* key, float val, float lo, float hi) {
    if (val < lo || val > hi) {
        LOG_WARN("Config: '{}' value {:.4f} out of range [{:.4f}, {:.4f}] — using default",
                 key, val, lo, hi);
        return false;
    }
    return true;
}

} // anonymous namespace

// ── INI parser ───────────────────────────────────────────────────────────────
// Requirements: 10.2, 10.3

LayerConfig ConfigSystem::parse_ini() const {
    LayerConfig cfg; // starts with all defaults

    std::ifstream file(ini_path_);
    if (!file.is_open()) {
        LOG_WARN("Config: '{}' not found — using all defaults", ini_path_.string());
        return cfg;
    }

    std::string current_section;
    std::string line;
    int line_num = 0;

    while (std::getline(file, line)) {
        ++line_num;
        std::string trimmed = trim(line);

        // Skip blank lines and comments
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#')
            continue;

        // Section header
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            current_section = to_lower(trim(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }

        // Key = value
        auto eq = trimmed.find('=');
        if (eq == std::string::npos)
            continue;

        std::string key   = to_lower(trim(trimmed.substr(0, eq)));
        std::string value = trim(trimmed.substr(eq + 1));

        // Strip inline comment
        auto comment_pos = value.find(';');
        if (comment_pos != std::string::npos)
            value = trim(value.substr(0, comment_pos));

        // ── [DFR] ────────────────────────────────────────────────────────────
        if (current_section == "dfr") {
            if (key == "foveal_radius") {
                float v{};
                if (parse_float(value, v) && validate_float("foveal_radius", v, 0.0f, 1.0f))
                    cfg.foveal_radius = v;
                else if (!parse_float(value, v))
                    LOG_WARN("Config: 'foveal_radius' malformed ('{}') — using default {:.2f}",
                             value, cfg.foveal_radius);
            } else if (key == "mid_radius") {
                float v{};
                if (parse_float(value, v) && validate_float("mid_radius", v, 0.0f, 1.0f))
                    cfg.mid_radius = v;
                else if (!parse_float(value, v))
                    LOG_WARN("Config: 'mid_radius' malformed ('{}') — using default {:.2f}",
                             value, cfg.mid_radius);
            } else if (key == "smoothing_alpha") {
                float v{};
                if (parse_float(value, v) && validate_float("smoothing_alpha", v, 0.0f, 1.0f))
                    cfg.smoothing_alpha = v;
                else if (!parse_float(value, v))
                    LOG_WARN("Config: 'smoothing_alpha' malformed ('{}') — using default {:.2f}",
                             value, cfg.smoothing_alpha);
            }
        }
        // ── [DLSS] ───────────────────────────────────────────────────────────
        else if (current_section == "dlss") {
            if (key == "jitter_clamp_max") {
                float v{};
                if (parse_float(value, v) && validate_float("jitter_clamp_max", v, 0.0f, 10.0f))
                    cfg.jitter_clamp_max = v;
                else if (!parse_float(value, v))
                    LOG_WARN("Config: 'jitter_clamp_max' malformed ('{}') — using default {:.2f}",
                             value, cfg.jitter_clamp_max);
            } else if (key == "jitter_mirror_mode") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.jitter_mirror_mode = v;
                else
                    LOG_WARN("Config: 'jitter_mirror_mode' malformed ('{}') — using default {}",
                             value, cfg.jitter_mirror_mode);
            } else if (key == "jitter_clamp_enable") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.jitter_clamp_enable = v;
                else
                    LOG_WARN("Config: 'jitter_clamp_enable' malformed ('{}') — using default {}",
                             value, cfg.jitter_clamp_enable);
            }
        }
        // ── [VRS] ────────────────────────────────────────────────────────────
        else if (current_section == "vrs") {
            if (key == "vrs_fallback_enable") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.vrs_fallback_enable = v;
                else
                    LOG_WARN("Config: 'vrs_fallback_enable' malformed ('{}') — using default {}",
                             value, cfg.vrs_fallback_enable);
            }
        }
        // ── [Perf] ───────────────────────────────────────────────────────────
        else if (current_section == "perf") {
            if (key == "budget_warn_ms") {
                float v{};
                if (parse_float(value, v) && validate_float("budget_warn_ms", v, 0.0f, 100.0f))
                    cfg.budget_warn_ms = v;
                else if (!parse_float(value, v))
                    LOG_WARN("Config: 'budget_warn_ms' malformed ('{}') — using default {:.2f}",
                             value, cfg.budget_warn_ms);
            }
        }
        // ── [Dev] ────────────────────────────────────────────────────────────
        else if (current_section == "dev") {
            if (key == "debug_checkerboard") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.debug_checkerboard = v;
                else
                    LOG_WARN("Config: 'debug_checkerboard' malformed ('{}') — using default {}",
                             value, cfg.debug_checkerboard);
            } else if (key == "debug_heatmap") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.debug_heatmap = v;
                else
                    LOG_WARN("Config: 'debug_heatmap' malformed ('{}') — using default {}",
                             value, cfg.debug_heatmap);
            } else if (key == "mouse_mode") {
                bool v{};
                if (parse_bool(value, v))
                    cfg.mouse_mode = v;
                else
                    LOG_WARN("Config: 'mouse_mode' malformed ('{}') — using default {}",
                             value, cfg.mouse_mode);
            }
        }
        // ── [Optics] ─────────────────────────────────────────────────────────
        else if (current_section == "optics") {
            if (key == "distortion_k1") {
                float v{};
                if (parse_float(value, v))
                    cfg.distortion_k1 = v;
                else
                    LOG_WARN("Config: 'distortion_k1' malformed ('{}') — using default {:.4f}",
                             value, cfg.distortion_k1);
            } else if (key == "distortion_k2") {
                float v{};
                if (parse_float(value, v))
                    cfg.distortion_k2 = v;
                else
                    LOG_WARN("Config: 'distortion_k2' malformed ('{}') — using default {:.4f}",
                             value, cfg.distortion_k2);
            }
        }
    }

    return cfg;
}

// ── ConfigSystem public API ──────────────────────────────────────────────────

void ConfigSystem::init(std::filesystem::path ini_path) {
    ini_path_ = std::move(ini_path);
    LOG_INFO("Config: loading '{}'", ini_path_.string());

    LayerConfig parsed = parse_ini();
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_ = parsed;
    }

    LOG_INFO("Config: loaded — foveal_radius={:.2f} mid_radius={:.2f} "
             "smoothing_alpha={:.2f} jitter_clamp_max={:.2f} "
             "jitter_clamp_enable={} jitter_mirror_mode={} vrs_fallback_enable={}",
             parsed.foveal_radius, parsed.mid_radius, parsed.smoothing_alpha,
             parsed.jitter_clamp_max,
             parsed.jitter_clamp_enable, parsed.jitter_mirror_mode,
             parsed.vrs_fallback_enable);
}

LayerConfig ConfigSystem::get() const {
    std::lock_guard<std::mutex> lock(config_mutex_);
    return config_;
}

void ConfigSystem::reload() {
    LOG_INFO("Config: reloading '{}'", ini_path_.string());
    LayerConfig parsed = parse_ini();
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_ = parsed;
    }
    LOG_INFO("Config: reload complete");
}

// ── Named pipe command handler ───────────────────────────────────────────────
// Requirements: 10.4, 8.5, 8.8

bool ConfigSystem::apply_command(const std::string& raw_cmd) {
    std::string cmd = trim(raw_cmd);
    if (cmd.empty()) return true;

    // Helper: parse "on" / "off" suffix
    auto parse_on_off = [](const std::string& token, bool& out) -> bool {
        std::string t = to_lower(token);
        if (t == "on")  { out = true;  return true; }
        if (t == "off") { out = false; return true; }
        return false;
    };

    // Tokenise on whitespace
    std::istringstream ss(cmd);
    std::string verb;
    ss >> verb;
    verb = to_lower(verb);

    if (verb == "reload") {
        reload();
        return true;
    }

    std::string arg;
    ss >> arg;

    if (verb == "jitter_clamp") {
        bool val{};
        if (!parse_on_off(arg, val)) {
            LOG_WARN("Config pipe: unrecognised argument '{}' for 'jitter_clamp'", arg);
            return false;
        }
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.jitter_clamp_enable = val;
        LOG_INFO("Config pipe: jitter_clamp_enable = {}", val);
        return true;
    }

    if (verb == "jitter_mirror") {
        bool val{};
        if (!parse_on_off(arg, val)) {
            LOG_WARN("Config pipe: unrecognised argument '{}' for 'jitter_mirror'", arg);
            return false;
        }
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.jitter_mirror_mode = val;
        LOG_INFO("Config pipe: jitter_mirror_mode = {}", val);
        return true;
    }

    if (verb == "vrs") {
        bool val{};
        if (!parse_on_off(arg, val)) {
            LOG_WARN("Config pipe: unrecognised argument '{}' for 'vrs'", arg);
            return false;
        }
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.vrs_fallback_enable = val;
        LOG_INFO("Config pipe: vrs_fallback_enable = {}", val);
        return true;
    }

    if (verb == "vrs_debug") {
        bool val{};
        if (!parse_on_off(arg, val)) {
            LOG_WARN("Config pipe: unrecognised argument '{}' for 'vrs_debug'", arg);
            return false;
        }
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.debug_checkerboard = val;
        LOG_INFO("Config pipe: debug_checkerboard = {}", val);
        return true;
    }

    if (verb == "vrs_heatmap") {
        bool val{};
        if (!parse_on_off(arg, val)) {
            LOG_WARN("Config pipe: unrecognised argument '{}' for 'vrs_heatmap'", arg);
            return false;
        }
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.debug_heatmap = val;
        LOG_INFO("Config pipe: debug_heatmap = {}", val);
        return true;
    }

    LOG_WARN("Config pipe: unrecognised command '{}'", cmd);
    return false;
}

// ── Named pipe server thread ─────────────────────────────────────────────────
// Requirements: 10.4, 8.5, 8.8

void ConfigSystem::pipe_server_loop() {
    constexpr DWORD PIPE_BUF = 512;
    constexpr LPCSTR PIPE_NAME = R"(\\.\pipe\beyond-evo-ctrl)";

    LOG_INFO("Config pipe: server started on '{}'", PIPE_NAME);

    while (pipe_running_.load(std::memory_order_relaxed)) {
        HANDLE pipe = CreateNamedPipeA(
            PIPE_NAME,
            PIPE_ACCESS_INBOUND,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            1,          // max instances
            0,          // out buffer (not used — inbound only)
            PIPE_BUF,   // in buffer
            0,          // default timeout
            nullptr);   // default security

        if (pipe == INVALID_HANDLE_VALUE) {
            LOG_WARN("Config pipe: CreateNamedPipe failed ({})", GetLastError());
            // Back off briefly before retrying so we don't spin on a persistent error.
            Sleep(500);
            continue;
        }

        // Wait for a client to connect (blocking).
        // We use a short timeout via ConnectNamedPipe + overlapped so the loop
        // can check pipe_running_ periodically.
        OVERLAPPED ov{};
        ov.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (!ov.hEvent) {
            CloseHandle(pipe);
            continue;
        }

        BOOL connected = ConnectNamedPipe(pipe, &ov);
        DWORD err = GetLastError();

        if (!connected && err == ERROR_IO_PENDING) {
            // Wait up to 500ms so we can check pipe_running_ regularly.
            DWORD wait = WaitForSingleObject(ov.hEvent, 500);
            if (wait == WAIT_TIMEOUT) {
                CancelIo(pipe);
                CloseHandle(ov.hEvent);
                CloseHandle(pipe);
                continue;
            }
            DWORD transferred{};
            GetOverlappedResult(pipe, &ov, &transferred, FALSE);
        } else if (!connected && err != ERROR_PIPE_CONNECTED) {
            LOG_WARN("Config pipe: ConnectNamedPipe failed ({})", err);
            CloseHandle(ov.hEvent);
            CloseHandle(pipe);
            continue;
        }
        CloseHandle(ov.hEvent);

        // Read one line from the client.
        char buf[PIPE_BUF]{};
        DWORD bytes_read = 0;
        BOOL ok = ReadFile(pipe, buf, sizeof(buf) - 1, &bytes_read, nullptr);
        if (ok && bytes_read > 0) {
            buf[bytes_read] = '\0';
            // Strip trailing CR/LF
            std::string cmd(buf);
            while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == '\n'))
                cmd.pop_back();

            LOG_DEBUG("Config pipe: received command '{}'", cmd);
            apply_command(cmd);
        }

        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }

    LOG_INFO("Config pipe: server stopped");
}

void ConfigSystem::start_pipe_server() {
    pipe_running_.store(true, std::memory_order_relaxed);
    pipe_thread_ = std::thread(&ConfigSystem::pipe_server_loop, this);
}

void ConfigSystem::shutdown() {
    pipe_running_.store(false, std::memory_order_relaxed);
    // Wake the pipe thread if it is blocked in ConnectNamedPipe by opening a
    // transient client connection.
    HANDLE h = CreateFileA(R"(\\.\pipe\beyond-evo-ctrl)",
                           GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);

    if (pipe_thread_.joinable())
        pipe_thread_.join();
}

} // namespace beyond_evo
