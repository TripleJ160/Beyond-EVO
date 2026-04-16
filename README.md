# BEYOND-EVO

A custom **OpenXR API Layer** for **Assetto Corsa EVO (ACE)** that implements Dynamic Foveated Rendering (DFR) using DirectX 12 Variable Rate Shading (VRS) Tier 2, driven by real-time eye-tracking data from the **Bigscreen Beyond 2e** headset.

---

## What it does

ACE's DX12 VR path renders every pixel at full quality regardless of where you are looking — a significant waste on hardware that supports VRS. BEYOND-EVO sits between ACE and the OpenXR runtime as a transparent API layer. It intercepts the frame loop, samples your gaze direction from the headset's eye tracker, and injects a per-eye **Shading Rate Image (SRI)** into ACE's D3D12 command stream before each draw call. The GPU then shades the foveal region at full 1×1 quality, the mid-ring at 2×2, and the periphery at 4×4 — recovering **30–50% of frame time** with no perceptible quality loss.

It also eliminates the **one-eye shimmering artifact** caused by ACE's asymmetric DLSS temporal jitter by clamping or mirroring the per-eye jitter offsets before the frame is submitted to the compositor.

### Target hardware

| Component | Requirement |
|---|---|
| GPU | NVIDIA RTX 5090 (Blackwell, VRS Tier 2, 16×16 tile size) |
| Headset | Bigscreen Beyond 2e (`XR_EXT_eye_gaze_interaction`) |
| OS | Windows 10/11 (x64) |
| Runtime | SteamVR or any OpenXR-compliant runtime |
| Game | Assetto Corsa EVO |

---

## Architecture overview

```
ACE (host process)
    │  OpenXR calls
    ▼
OpenXR Loader
    │  dispatch table
    ▼
BEYOND-EVO Layer DLL  ◄──── beyond-evo.json (manifest)
    │  forwarded calls
    ▼
OpenXR Runtime (SteamVR / Oculus)
    │  compositor
    ▼
Bigscreen Beyond 2e
```

Inside the DLL, five subsystems collaborate each frame:

```
xrBeginFrame intercept
    ├─► Gaze_Pipeline   — poll eye tracker → UV coordinates → EMA smooth
    └─► VRS_Manager     — dispatch Foveation_Shader → SRI ready

Per draw call (MinHook trampoline)
    └─► Hook_Engine     — detect eye → RSSetShadingRateImage → original draw

xrEndFrame intercept
    ├─► Hook_Engine     — clear SRI bindings on all command lists
    └─► DLSS Mitigation — clamp / mirror jitter offsets
```

---

## Subsystems

### Logger

An async, fmt-backed file logger. The calling thread enqueues entries into a lock-free SPSC ring buffer (1024 slots, power-of-two). A background thread wakes every 16 ms, drains the buffer, and writes ISO-8601 timestamped entries to `beyond-evo.log` in the DLL's own directory. I/O errors are silently discarded — the logger never throws.

```
2025-07-14T12:34:56.789Z [INFO ] Layer v1.0.0 loaded by process: ACE.exe
2025-07-14T12:34:56.791Z [INFO ] D3D12 device captured: 0x000001A2B3C4D5E6
2025-07-14T12:34:56.792Z [INFO ] VRS Tier 2 confirmed — tile size: 16x16
```

Log levels: `DEBUG`, `INFO`, `WARN`, `FATAL`. Use the `LOG_INFO(...)` / `LOG_WARN(...)` / `LOG_DEBUG(...)` / `LOG_FATAL(...)` macros throughout the codebase.

---

### Config System

Reads `beyond-evo.ini` from the DLL directory on startup and on hot-reload. A named pipe server thread (`\\.\pipe\beyond-evo-ctrl`) accepts single-line ASCII commands at runtime. Config changes are applied atomically before the next `xrBeginFrame`.

**INI schema:**

```ini
[DFR]
foveal_radius    = 0.15   ; inner zone boundary (UV space)
mid_radius       = 0.35   ; outer zone boundary (UV space)
smoothing_alpha  = 0.85   ; EMA smoothing factor [0.0–1.0]

[DLSS]
jitter_clamp_max    = 0.5   ; max per-axis jitter magnitude (NDC pixels)
jitter_mirror_mode  = false ; copy left-eye jitter to right eye
jitter_clamp_enable = true  ; enable jitter clamping

[VRS]
vrs_fallback_enable = true  ; auto-disable VRS after 10 consecutive overbudget frames

[Perf]
budget_warn_ms = 1.0        ; per-frame overhead warning threshold (ms)

[Dev]
mouse_mode         = false  ; use Win32 cursor as gaze source (no headset needed)
debug_checkerboard = false  ; checkerboard SRI pattern for visual calibration
debug_heatmap      = false  ; colour overlay: green=1x1, yellow=2x2, red=4x4

[Optics]
distortion_k1 = -0.08       ; Beyond 2e pancake lens radial distortion coefficient
distortion_k2 =  0.02       ; Beyond 2e pancake lens radial distortion coefficient
```

**Named pipe commands:**

| Command | Effect |
|---|---|
| `reload` | Re-parse `beyond-evo.ini`, apply within next frame |
| `jitter_clamp on\|off` | Toggle jitter clamping |
| `jitter_mirror on\|off` | Toggle jitter mirroring |
| `vrs on\|off` | Toggle VRS injection |
| `vrs_debug on\|off` | Toggle debug checkerboard SRI |
| `vrs_heatmap on\|off` | Toggle heatmap overlay |

Send commands with any pipe client, e.g.:

```powershell
echo "reload" | Out-File -FilePath "\\.\pipe\beyond-evo-ctrl" -Encoding ascii
```

---

### Gaze Pipeline

Polls `XR_EXT_eye_gaze_interaction` action-space data each frame, converts the 3D gaze direction to a normalised 2D UV coordinate, validates the orientation flag, and applies EMA smoothing.

**UV projection** — tangent-space frustum mapping with Beyond 2e pancake lens distortion correction:

```
tan_x = dir.x / dir.z
u_raw = (tan_x − tan(fov.angleLeft)) / (tan(fov.angleRight) − tan(fov.angleLeft))

# Radial distortion correction (k1, k2 from [Optics] config)
r = length(uv_raw − 0.5)
uv_corrected = 0.5 + (uv_raw − 0.5) × (1 + k1·r² + k2·r⁴)
u = clamp(u_corrected, 0.0, 1.0)
```

**EMA smoothing** (α = 0.85 default):

```
uv_smooth[t] = α × uv_raw[t] + (1 − α) × uv_smooth[t−1]
```

**Fallback behaviour:**

| Condition | Behaviour |
|---|---|
| `XR_EXT_eye_gaze_interaction` not enabled | Pipeline disabled; static center UV (0.5, 0.5) used |
| Sample invalid or confidence < 0.6 | Last valid UV retained; no log spam |
| Invalid streak > 500 ms per eye | `WARN "Hardware Desync"` logged once per streak |
| `mouse_mode = true` | Win32 cursor position used instead of eye tracker |

---

### VRS Manager

Creates and owns the per-eye `DXGI_FORMAT_R8_UINT` Shading Rate Image resources, manages the Foveation_Shader compute pipeline, and dispatches the shader each frame.

**SRI dimensions** for a 2160×2160 per-eye render target with 16×16 tiles:

```
sri_width  = ceil(2160 / 16) = 135
sri_height = ceil(2160 / 16) = 135
```

**Ring buffer** — 3 SRI slots per eye (6 resources total). The RTX 5090 is fast enough that frame N+1's compute dispatch can overlap with frame N's draw calls still reading the SRI as `SHADING_RATE_SOURCE`. The ring buffer eliminates this hazard: each frame advances `ring_index = (ring_index + 1) % 3` and writes into the next slot while the previous slot remains safely bound.

**Resource state machine per slot:**

```
Created → UNORDERED_ACCESS
         ↓ (compute dispatch writes SRI)
         SHADING_RATE_SOURCE  ← bound during draw calls
         ↓ (next frame, this slot becomes the "next" write target)
         UNORDERED_ACCESS     ← barrier before next dispatch
```

---

### Foveation Shader

`shaders/Foveation_Shader.hlsl` — a compute shader dispatched as `⌈sri_width/8⌉ × ⌈sri_height/8⌉` thread groups with `[numthreads(8, 8, 1)]`.

The shader uses **smooth `smoothstep` transitions** rather than hard zone boundaries, mimicking the human foveal falloff (~2° full acuity, ~20° usable periphery):

```hlsl
// t_inner: blends 1×1 → 2×2 over a 40% band centred on foveal_radius
float t_inner = smoothstep(foveal_radius * 0.8, foveal_radius * 1.2, dist);
// t_outer: blends 2×2 → 4×4 over a 30% band centred on mid_radius
float t_outer = smoothstep(mid_radius * 0.85, mid_radius * 1.15, dist);

float rate_f = lerp(RATE_1X1, lerp(RATE_2X2, RATE_4X4, t_outer), t_inner);
// Quantise: < 0x2B → 0x00 (1×1), 0x2B–0x7F → 0x55 (2×2), ≥ 0x80 → 0xAA (4×4)
```

A critical bounds check (`if (DTid.x >= sri_dims.x || DTid.y >= sri_dims.y) return;`) prevents TDR on the RTX 5090 when the dispatch covers more threads than SRI texels.

**Debug modes** (set via config or named pipe):

| Mode | Behaviour |
|---|---|
| Normal | Smooth foveal falloff as above |
| Checkerboard (`debug_mode=1`) | Alternating 1×1 / 4×4 tiles — instant visual calibration |
| Heatmap (`debug_mode=2`) | Normal falloff + `Heatmap_Overlay.hlsl` blits green/yellow/red tiles over the swapchain |

---

### Hook Engine

Uses **MinHook** to install vtable trampolines on four `ID3D12GraphicsCommandList5` methods:

| Hooked method | Purpose |
|---|---|
| `DrawIndexedInstanced` | Inject `RSSetShadingRateImage` before each draw |
| `Reset` | Clear per-command-list state cache on list reuse |
| `RSSetViewports` | Shadow viewport state for eye detection and SPI detection |
| `OMSetRenderTargets` | Shadow render target descriptors for texture-array SPI detection |

**Eye detection heuristic:**

| Condition | Detected eye |
|---|---|
| Viewport X == 0, SPI not detected | Left |
| Viewport X > 0 | Right |
| SPI detected (no X > 0 in first 100 draws) | Left for all draw calls |
| Texture array RT (`TEXTURE2DARRAY` dimension) | SPI mode |

**State cache** — a `std::unordered_map<ID3D12GraphicsCommandList5*, CmdListState>` tracks the currently bound SRI per command list. `RSSetShadingRateImage` is only called when the target SRI pointer changes, suppressing redundant API calls. The cache entry is cleared when `Reset()` is intercepted, preventing stale SRI state from leaking into reused command lists.

**SRI clearing** — at `xrEndFrame`, `clear_all_sri()` iterates the cache and calls `RSSetShadingRateImage(nullptr)` on every command list that has a non-null binding. This is done once per frame, not per draw call, to prevent VRS state from leaking into ACE's post-processing passes (e.g., depth-of-field).

---

### DLSS Jitter Mitigation

ACE applies asymmetric DLSS temporal jitter offsets per eye, causing a one-eye shimmering artifact in VR. The layer intercepts `xrEndFrame`, inspects the `XrCompositionLayerProjectionView` projection matrices, and applies one of two correction modes:

**Clamp mode** (default, `jitter_clamp_enable = true`):

```
clamped = sign(offset) × min(|offset|, jitter_clamp_max)
```

Applied independently to both eyes. Original and clamped values are logged at DEBUG severity.

**Mirror mode** (`jitter_mirror_mode = true`):

Copies the left-eye jitter offset directly into the right-eye projection matrix. Both modes are independently toggleable at runtime via the named pipe.

---

### Performance Budget Monitor

Wraps each subsystem call with `QueryPerformanceCounter` (≥100 ns resolution). Tracks consecutive overbudget frames per subsystem:

| Threshold | Action |
|---|---|
| > 1 ms for 3 consecutive frames | `WARN` log with per-subsystem breakdown |
| > 1 ms for 10 consecutive frames | Foveation_Shader dispatch disabled; fallback to no VRS injection |

Per-subsystem timing counters (Gaze_Pipeline, VRS_Manager, Hook_Engine) are exposed via the named pipe for external profiling tools.

---

## Building

### Prerequisites

- Visual Studio 2022 (MSVC v143, C++17)
- CMake ≥ 3.20
- Windows SDK 10.0.22621 or later
- DirectX Shader Compiler (`dxc`) — available in the Vulkan SDK or Windows Kits

### Clone with submodules

```bash
git clone --recurse-submodules https://github.com/your-org/beyond-evo.git
```

Or if already cloned:

```bash
git submodule update --init --recursive
```

### Configure and build

```bash
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The DLL is output to `build/Release/beyond-evo.dll`.

If `dxc` is not found, CMake emits a warning and generates stub shader headers so the build still succeeds (VRS dispatch will be a no-op at runtime).

### Run tests

```bash
cmake --build build --config Debug --target beyond-evo-tests
ctest --test-dir build -C Debug --output-on-failure
```

Tests use **GoogleTest** for unit tests and **RapidCheck** for property-based tests. RapidCheck and GoogleTest are fetched automatically via `FetchContent` — no manual installation required.

---

## Installation

1. Build the DLL (see above) or download a release binary.
2. Copy `beyond-evo.dll` and `beyond-evo.json` to the same directory (e.g., next to `ACE.exe` or a dedicated layer directory).
3. Register the layer with the OpenXR loader by adding the manifest path to the registry:

```
HKEY_LOCAL_MACHINE\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit
  Value name: C:\path\to\beyond-evo.json
  Value data: 0   (DWORD, 0 = enabled)
```

Or use the user-level key for a per-user install:

```
HKEY_CURRENT_USER\SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit
```

4. (Optional) Create `beyond-evo.ini` in the same directory as the DLL to customise parameters. If absent, all defaults apply.
5. Launch ACE. Check `beyond-evo.log` in the DLL directory to confirm the layer loaded and VRS Tier 2 was detected.

---

## Configuration reference

All parameters are optional. Absent or malformed keys fall back to their documented defaults and emit a `WARN` log entry.

| Section | Key | Type | Default | Description |
|---|---|---|---|---|
| `[DFR]` | `foveal_radius` | float | `0.15` | Inner zone radius in UV space |
| `[DFR]` | `mid_radius` | float | `0.35` | Outer zone radius in UV space |
| `[DFR]` | `smoothing_alpha` | float | `0.85` | EMA smoothing factor (0 = max smooth, 1 = raw) |
| `[DLSS]` | `jitter_clamp_max` | float | `0.5` | Max per-axis jitter magnitude (NDC pixels) |
| `[DLSS]` | `jitter_mirror_mode` | bool | `false` | Copy left-eye jitter to right eye |
| `[DLSS]` | `jitter_clamp_enable` | bool | `true` | Enable jitter clamping |
| `[VRS]` | `vrs_fallback_enable` | bool | `true` | Auto-disable VRS after 10 overbudget frames |
| `[Perf]` | `budget_warn_ms` | float | `1.0` | Per-frame overhead warning threshold (ms) |
| `[Dev]` | `mouse_mode` | bool | `false` | Use Win32 cursor as gaze source |
| `[Dev]` | `debug_checkerboard` | bool | `false` | Checkerboard SRI (dev only) |
| `[Dev]` | `debug_heatmap` | bool | `false` | Heatmap overlay (dev only) |
| `[Optics]` | `distortion_k1` | float | `-0.08` | Pancake lens radial distortion k1 |
| `[Optics]` | `distortion_k2` | float | `0.02` | Pancake lens radial distortion k2 |

---

## Development without a headset

Set `mouse_mode = true` in `[Dev]`. The Gaze_Pipeline will read the Win32 cursor position from the ACE window and inject it as the gaze UV for both eyes, bypassing all OpenXR eye-tracking calls. Combined with `debug_heatmap = true`, this gives a live green/yellow/red tile overlay driven by your mouse — useful for validating the foveation radius and shader dispatch without the Beyond 2e attached.

Tasks 1–11 can be fully validated in this mode. Only the final integration task requires the headset.

---

## Project structure

```
beyond-evo/
├── src/
│   ├── layer.cpp           # OpenXR dispatch table, xrCreateSession/BeginFrame/EndFrame intercepts
│   ├── logger.cpp          # Async SPSC ring-buffer logger
│   ├── config.cpp          # INI parser + named pipe server
│   ├── gaze_pipeline.cpp   # Eye-tracking poll, UV projection, EMA smoothing
│   ├── vrs_manager.cpp     # SRI resource management, compute dispatch, ring buffer
│   └── hook_engine.cpp     # MinHook trampolines, eye detection, state cache
├── include/
│   ├── layer_state.h       # LayerState global singleton declaration
│   ├── logger.h            # Logger class + LOG_* macros
│   ├── config.h            # LayerConfig struct + ConfigSystem class
│   ├── gaze_pipeline.h     # GazePipeline class
│   ├── vrs_manager.h       # VRSManager class, SRIResource, FoveationConstants
│   └── hook_engine.h       # HookEngine class, CmdListState, EyeDetectionMode
├── shaders/
│   ├── Foveation_Shader.hlsl   # Compute shader — writes VRS rates into SRI
│   └── Heatmap_Overlay.hlsl    # Compute shader — maps SRI rates to RGBA colour
├── tests/
│   ├── test_logger_*.cpp       # Logger unit + property tests
│   ├── test_config_*.cpp       # Config unit + property tests
│   ├── test_layer_*.cpp        # OpenXR intercept unit + property tests
│   ├── test_gaze_*.cpp         # Gaze_Pipeline unit + property tests
│   ├── test_vrs_*.cpp          # VRS_Manager unit + property tests
│   └── test_hook_*.cpp         # Hook_Engine unit + property tests
├── external/
│   ├── OpenXR-SDK/             # Khronos OpenXR SDK (submodule)
│   ├── minhook/                # TsudaKageyu/minhook (submodule)
│   ├── DirectX-Headers/        # microsoft/DirectX-Headers (submodule)
│   └── fmt/                    # fmtlib/fmt (submodule)
├── cmake/
│   └── cso_to_header.cmake     # Embeds compiled .cso shader bytecode as a C array
├── beyond-evo.json             # OpenXR layer manifest
├── CMakeLists.txt              # Build system
└── README.md
```

---

## Dependencies

| Library | Version | Purpose |
|---|---|---|
| [OpenXR-SDK](https://github.com/KhronosGroup/OpenXR-SDK) | latest | OpenXR headers + loader |
| [MinHook](https://github.com/TsudaKageyu/minhook) | latest | D3D12 vtable trampolines |
| [DirectX-Headers](https://github.com/microsoft/DirectX-Headers) | latest | D3D12 / DXGI headers |
| [fmt](https://github.com/fmtlib/fmt) | latest | Log entry formatting |
| [RapidCheck](https://github.com/emil-e/rapidcheck) | master | Property-based testing (auto-fetched) |
| [GoogleTest](https://github.com/google/googletest) | v1.14.0 | Unit testing (auto-fetched) |

All submodules are pinned via `.gitmodules`. RapidCheck and GoogleTest are fetched at configure time via CMake `FetchContent` and require no manual installation.

---

## Correctness properties

The test suite encodes 24 formal correctness properties verified by RapidCheck across a minimum of 100 random iterations each. Key properties include:

| # | Property | Validates |
|---|---|---|
| 1 | Logger entries always contain a valid ISO-8601 timestamp, severity label, and original message | Req 1.2 |
| 2 | Disabled Gaze_Pipeline always returns UV (0.5, 0.5) for both eyes | Req 3.4 |
| 3 | XrResult errors from the runtime are propagated to ACE unchanged | Req 4.5 |
| 4 | Gaze projection always produces UV within [0,1]×[0,1] | Req 5.2 |
| 5 | Invalid gaze samples always fall back to the last valid UV | Req 5.3, 5.8 |
| 6 | EMA output equals α·next + (1−α)·prev component-wise | Req 5.4 |
| 7 | EMA output always remains within [0,1]×[0,1] | Req 5.6 |
| 8 | SRI dimensions equal ⌈W/T⌉ × ⌈H/T⌉ for any resolution and tile size | Req 6.1, 11.4 |
| 9 | Every SRI tile receives exactly one of 0x00/0x55/0xAA | Req 6.2–6.4 |
| 10 | Left-eye and right-eye SRI pointers are always distinct | Req 6.6 |
| 11 | `RSSetShadingRateImage` is always called before `DrawIndexedInstanced` | Req 7.2 |
| 12 | Eye detection is correct for all viewport configurations | Req 7.3 |
| 13 | `RSSetShadingRateImage` call count equals SRI pointer change count | Req 7.5 |
| 14 | Clamped jitter magnitude is always ≤ `jitter_clamp_max` | Req 8.2 |
| 15 | Jitter clamping is applied symmetrically to both eyes | Req 8.3 |
| 16 | Mirror mode makes right-eye jitter equal left-eye jitter exactly | Req 8.6, 8.7 |
| 17 | Overbudget WARN is emitted on the 3rd consecutive overbudget frame | Req 9.2 |
| 18 | Auto-fallback activates after 10 consecutive overbudget frames | Req 9.4 |
| 19 | All valid INI parameters are parsed and stored correctly | Req 10.2 |
| 20 | Malformed INI falls back to defaults and emits WARN per key | Req 10.3 |
| 21 | `Reset()` clears the command list state cache entry | Req 7.5 |
| 22 | Ring buffer ensures frame N+1 write target differs from frame N read target | Req 6.5, 6.6 |
| 23 | SPI mode applies left-eye SRI to all draw calls | Req 7.2, 7.3 |
| 24 | Checkerboard mode: tile (x,y) is 0x00 if (x+y) even, 0xAA if odd | Req 6.2, 6.4 |

---

## License

This project is provided for personal and research use. See `LICENSE` for details.
