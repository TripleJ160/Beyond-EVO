#pragma once
// config.h — BEYOND-EVO configuration subsystem
// Requirements: 10.1, 10.2, 10.3, 10.4, 10.5, 8.5, 8.8

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace beyond_evo {

// All configurable layer parameters with documented defaults.
// Requirements: 10.2
struct LayerConfig {
    // [DFR]
    float foveal_radius   = 0.15f;  // UV space inner zone boundary
    float mid_radius      = 0.35f;  // UV space outer zone boundary
    float smoothing_alpha = 0.85f;  // EMA factor [0.0, 1.0]

    // [DLSS]
    float jitter_clamp_max    = 0.5f;   // NDC pixels
    bool  jitter_mirror_mode  = false;  // copy left jitter to right eye
    bool  jitter_clamp_enable = true;   // clamp jitter magnitude

    // [VRS]
    bool vrs_fallback_enable = true;   // auto-fallback when overbudget

    // [Dev]
    bool debug_checkerboard = false;  // checkerboard SRI pattern (dev only)
    bool debug_heatmap      = false;  // heatmap overlay (dev only)
    bool mouse_mode         = false;  // use Win32 cursor as gaze source

    // [Optics]
    float distortion_k1 = -0.08f;  // Beyond 2e pancake lens radial k1
    float distortion_k2 =  0.02f;  // Beyond 2e pancake lens radial k2

    // [Perf]
    float budget_warn_ms = 1.0f;  // per-frame overhead warning threshold
};

// Thread-safe configuration system.
// Reads beyond-evo.ini on init() and on reload().
// Accepts runtime commands over \\.\pipe\beyond-evo-ctrl.
// Requirements: 10.1, 10.4, 10.5
class ConfigSystem {
public:
    // Initialize: locate beyond-evo.ini next to the DLL, parse it, start pipe server.
    void init(std::filesystem::path ini_path);

    // Return an atomic snapshot of the current config.
    // Requirements: 10.5 — callers always see a consistent view.
    LayerConfig get() const;

    // Re-parse beyond-evo.ini and apply new values atomically.
    // Requirements: 10.4, 10.5
    void reload();

    // Start the named pipe server thread (\\.\pipe\beyond-evo-ctrl).
    // Requirements: 10.4, 8.5, 8.8
    void start_pipe_server();

    // Stop the pipe server and join the background thread.
    void shutdown();

private:
    // Parse ini file at ini_path_ into a LayerConfig.
    // Logs WARN for each missing or out-of-range key and falls back to default.
    LayerConfig parse_ini() const;

    // Apply a single named-pipe command string atomically.
    // Returns false and logs WARN if the command is unrecognised.
    bool apply_command(const std::string& cmd);

    std::filesystem::path ini_path_;

    mutable std::mutex config_mutex_;
    LayerConfig        config_;          // guarded by config_mutex_

    std::thread        pipe_thread_;
    std::atomic<bool>  pipe_running_{false};

    void pipe_server_loop();
};

} // namespace beyond_evo
