// layer.cpp — BEYOND-EVO OpenXR API Layer dispatch table and entry points
// Requirements: 1.5, 2.1–2.6, 3.1–3.5, 4.1–4.5, 11.1–11.5

// Must define XR_USE_GRAPHICS_API_D3D12 BEFORE any OpenXR platform header
// so that XrGraphicsBindingD3D12KHR is available.
#define XR_USE_GRAPHICS_API_D3D12

#include <windows.h>

#include <d3d12.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include "layer_state.h"
#include "logger.h"
#include "config.h"

#include <cstring>
#include <mutex>
#include <string>

#include <fmt/format.h>

namespace beyond_evo {

// ── LayerState singleton ─────────────────────────────────────────────────────
// Task 4.2 — thread-safe lazy initialisation via std::once_flag.

static std::once_flag  g_state_init_flag;
static LayerState*     g_state_ptr = nullptr;

LayerState& get_layer_state() {
    std::call_once(g_state_init_flag, []() {
        static LayerState s_state;
        g_state_ptr = &s_state;
    });
    return *g_state_ptr;
}

// ── Stored next-chain dispatch pointer ───────────────────────────────────────
// The loader gives us the next layer's (or runtime's) xrGetInstanceProcAddr
// during negotiation.  We use it to forward any calls we don't intercept.

static PFN_xrGetInstanceProcAddr g_next_xrGetInstanceProcAddr = nullptr;

// Cached downstream function pointers for the three intercepted calls.
static PFN_xrCreateSession  g_next_xrCreateSession  = nullptr;
static PFN_xrBeginFrame     g_next_xrBeginFrame      = nullptr;
static PFN_xrEndFrame       g_next_xrEndFrame        = nullptr;

// Forward declaration — defined below, called lazily from xrGetInstanceProcAddr.
static void resolve_dispatch_table(XrInstance instance);

// ── Helper: resolve a downstream function pointer ────────────────────────────
template <typename PFN>
static bool resolve_next(XrInstance inst, const char* name, PFN& out) {
    PFN_xrVoidFunction fn = nullptr;
    if (g_next_xrGetInstanceProcAddr &&
        g_next_xrGetInstanceProcAddr(inst, name, &fn) == XR_SUCCESS && fn) {
        out = reinterpret_cast<PFN>(fn);
        return true;
    }
    return false;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Task 4.3 — xrCreateSession intercept
// Requirements: 2.1–2.6, 3.1–3.5, 11.1–11.5
// ═══════════════════════════════════════════════════════════════════════════════

static XrResult XRAPI_CALL beyond_evo_xrCreateSession(
    XrInstance                  instance,
    const XrSessionCreateInfo*  createInfo,
    XrSession*                  session)
{
    LayerState& state = get_layer_state();
    state.instance = instance;

    // ── Walk the next-chain for XrGraphicsBindingD3D12KHR ────────────────────
    const XrGraphicsBindingD3D12KHR* d3d12_binding = nullptr;
    {
        const XrBaseInStructure* entry =
            reinterpret_cast<const XrBaseInStructure*>(createInfo->next);
        while (entry) {
            if (entry->type == XR_TYPE_GRAPHICS_BINDING_D3D12_KHR) {
                d3d12_binding =
                    reinterpret_cast<const XrGraphicsBindingD3D12KHR*>(entry);
                break;
            }
            entry = entry->next;
        }
    }

    if (!d3d12_binding || !d3d12_binding->device) {
        LOG_FATAL("xrCreateSession: XrGraphicsBindingD3D12KHR missing or device is null — "
                  "cannot proceed without a D3D12 device");
        return XR_ERROR_GRAPHICS_DEVICE_INVALID;
    }

    // Store the D3D12 device pointer — Requirement 2.4
    state.d3d12_device = d3d12_binding->device;
    LOG_INFO("xrCreateSession: D3D12 device captured: 0x{:016X}",
             reinterpret_cast<uintptr_t>(state.d3d12_device));

    // ── Check enabled extensions for XR_EXT_eye_gaze_interaction ─────────────
    // Requirement 3.1, 3.2, 3.3
    // NOTE: The extension list is on XrInstanceCreateInfo, not XrSessionCreateInfo.
    // At session-creation time we don't have the original instance create info,
    // so we enumerate instance extensions to check runtime support instead.
    state.gaze_enabled = false; // default off

    // Enumerate instance extensions to check runtime support — Requirement 3.5
    {
        PFN_xrEnumerateInstanceExtensionProperties pfnEnumExt = nullptr;
        resolve_next(instance, "xrEnumerateInstanceExtensionProperties", pfnEnumExt);
        if (pfnEnumExt) {
            uint32_t ext_count = 0;
            pfnEnumExt(nullptr, 0, &ext_count, nullptr);
            if (ext_count > 0) {
                std::vector<XrExtensionProperties> exts(ext_count,
                    {XR_TYPE_EXTENSION_PROPERTIES, nullptr, {}, 0});
                pfnEnumExt(nullptr, ext_count, &ext_count, exts.data());
                for (const auto& ext : exts) {
                    if (std::strcmp(ext.extensionName,
                                   XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME) == 0) {
                        state.gaze_enabled = true;
                        LOG_INFO("xrCreateSession: XR_EXT_eye_gaze_interaction supported by runtime");
                        break;
                    }
                }
            }
        }
        if (!state.gaze_enabled) {
            LOG_WARN("xrCreateSession: XR_EXT_eye_gaze_interaction NOT available — "
                     "Gaze_Pipeline disabled, using static center UV (0.5, 0.5)");
        }
    }

    // ── VRS Tier 2 capability guard ──────────────────────────────────────────
    // Requirements: 11.1–11.5
    {
        D3D12_FEATURE_DATA_D3D12_OPTIONS6 opts6{};
        HRESULT hr = state.d3d12_device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS6, &opts6, sizeof(opts6));

        if (SUCCEEDED(hr)) {
            LOG_INFO("xrCreateSession: VRS Tier={}, tile size={}",
                     static_cast<int>(opts6.VariableShadingRateTier),
                     opts6.ShadingRateImageTileSize);

            if (opts6.VariableShadingRateTier < D3D12_VARIABLE_SHADING_RATE_TIER_2) {
                LOG_FATAL("xrCreateSession: VRS Tier {} < Tier 2 — VRS injection disabled",
                          static_cast<int>(opts6.VariableShadingRateTier));
                state.vrs_enabled = false;
                return XR_ERROR_FEATURE_UNSUPPORTED;
            }

            state.vrs_enabled = true;
            state.vrs_tile_size = opts6.ShadingRateImageTileSize;

            if (opts6.ShadingRateImageTileSize != 16) {
                LOG_WARN("xrCreateSession: VRS tile size {} differs from expected 16 — "
                         "SRI dimensions will be adjusted",
                         opts6.ShadingRateImageTileSize);
            }
        } else {
            LOG_FATAL("xrCreateSession: CheckFeatureSupport(D3D12_OPTIONS6) failed "
                      "(HRESULT 0x{:08X}) — VRS injection disabled",
                      static_cast<unsigned>(hr));
            state.vrs_enabled = false;
            return XR_ERROR_FEATURE_UNSUPPORTED;
        }
    }

    // ── Forward to runtime ───────────────────────────────────────────────────
    if (!g_next_xrCreateSession) {
        LOG_FATAL("xrCreateSession: next xrCreateSession not resolved — cannot forward");
        return XR_ERROR_RUNTIME_FAILURE;
    }

    XrResult result = g_next_xrCreateSession(instance, createInfo, session);
    if (XR_SUCCEEDED(result)) {
        state.session = *session;
        LOG_INFO("xrCreateSession: session created successfully (handle 0x{:016X})",
                 reinterpret_cast<uintptr_t>(*session));
    } else {
        LOG_WARN("xrCreateSession: runtime returned error {}", static_cast<int>(result));
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Task 4.4 — xrBeginFrame intercept
// Requirements: 4.1, 4.3, 4.5
// ═══════════════════════════════════════════════════════════════════════════════

static XrResult XRAPI_CALL beyond_evo_xrBeginFrame(
    XrSession                   session,
    const XrFrameBeginInfo*     frameBeginInfo)
{
    LayerState& state = get_layer_state();

    // ── Gaze_Pipeline poll (guarded by FOCUSED state) ────────────────────────
    // SAFETY: Do NOT poll eye-gaze data until XR_SESSION_STATE_FOCUSED.
    if (state.gaze_enabled &&
        state.session_state == XR_SESSION_STATE_FOCUSED) {
        // TODO (task 7): GazePipeline::poll(predicted_display_time)
        // state.gaze.poll(predicted_display_time);
        // state.left_uv  = state.gaze.get_left();
        // state.right_uv = state.gaze.get_right();
    }

    // ── VRS_Manager dispatch ─────────────────────────────────────────────────
    if (state.vrs_enabled && !state.fallback_active) {
        // TODO (task 5): VRSManager::dispatch() for both eyes
        // state.vrs.dispatch(Eye::Left,  state.left_uv.u,  state.left_uv.v,  cmd_list);
        // state.vrs.dispatch(Eye::Right, state.right_uv.u, state.right_uv.v, cmd_list);
    }

    // ── Perf timer start ─────────────────────────────────────────────────────
    // TODO (task 11): PerfBudget::begin("frame")

    // ── Forward to runtime ───────────────────────────────────────────────────
    if (!g_next_xrBeginFrame) {
        LOG_FATAL("xrBeginFrame: next xrBeginFrame not resolved");
        return XR_ERROR_RUNTIME_FAILURE;
    }

    XrResult result = g_next_xrBeginFrame(session, frameBeginInfo);

    // Propagate any XrResult error unchanged — Requirement 4.5
    if (XR_FAILED(result)) {
        LOG_WARN("xrBeginFrame: runtime returned error {}", static_cast<int>(result));
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Task 4.5 — xrEndFrame intercept
// Requirements: 4.2, 4.4, 4.5
// ═══════════════════════════════════════════════════════════════════════════════

static XrResult XRAPI_CALL beyond_evo_xrEndFrame(
    XrSession                   session,
    const XrFrameEndInfo*       frameEndInfo)
{
    // ── HookEngine: clear all SRI bindings ───────────────────────────────────
    // TODO (task 8): HookEngine::clear_all_sri()
    // state.hooks.clear_all_sri(frameEndInfo->displayTime);

    // ── DLSS jitter mitigation ───────────────────────────────────────────────
    // TODO (task 10): Apply jitter clamping / mirroring on
    //                 XrCompositionLayerProjectionView projection matrices.

    // ── Perf timer stop ──────────────────────────────────────────────────────
    // TODO (task 11): PerfBudget::end("frame")

    // ── Forward to runtime ───────────────────────────────────────────────────
    if (!g_next_xrEndFrame) {
        LOG_FATAL("xrEndFrame: next xrEndFrame not resolved");
        return XR_ERROR_RUNTIME_FAILURE;
    }

    XrResult result = g_next_xrEndFrame(session, frameEndInfo);

    // Propagate any XrResult error unchanged — Requirement 4.5
    if (XR_FAILED(result)) {
        LOG_WARN("xrEndFrame: runtime returned error {}", static_cast<int>(result));
    }
    return result;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Task 4.1 — Layer xrGetInstanceProcAddr override and negotiation entry point
// ═══════════════════════════════════════════════════════════════════════════════

/// The layer's xrGetInstanceProcAddr — returns our overrides for intercepted
/// functions, and forwards everything else to the next layer / runtime.
static XrResult XRAPI_CALL beyond_evo_xrGetInstanceProcAddr(
    XrInstance          instance,
    const char*         name,
    PFN_xrVoidFunction* function)
{
    // Lazily resolve downstream function pointers on first call with a valid instance.
    static std::once_flag s_dispatch_resolved;
    if (instance != XR_NULL_HANDLE) {
        std::call_once(s_dispatch_resolved, [instance]() {
            resolve_dispatch_table(instance);
        });
    }

    // Intercept the three functions we care about.
    if (std::strcmp(name, "xrCreateSession") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(beyond_evo_xrCreateSession);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrBeginFrame") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(beyond_evo_xrBeginFrame);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrEndFrame") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(beyond_evo_xrEndFrame);
        return XR_SUCCESS;
    }

    // Forward to the next layer / runtime.
    if (g_next_xrGetInstanceProcAddr) {
        return g_next_xrGetInstanceProcAddr(instance, name, function);
    }
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

/// Resolve downstream function pointers for the calls we intercept.
/// Called once after negotiation when we first get an instance.
static void resolve_dispatch_table(XrInstance instance) {
    resolve_next(instance, "xrCreateSession",  g_next_xrCreateSession);
    resolve_next(instance, "xrBeginFrame",     g_next_xrBeginFrame);
    resolve_next(instance, "xrEndFrame",       g_next_xrEndFrame);
}

} // namespace beyond_evo

// ═══════════════════════════════════════════════════════════════════════════════
// Exported C entry point — called by the OpenXR loader during layer discovery.
// Task 4.1 — xrNegotiateLoaderApiLayerInterface
// ═══════════════════════════════════════════════════════════════════════════════

extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo*    loaderInfo,
    const char*                     layerName,
    XrNegotiateApiLayerRequest*     apiLayerRequest)
{
    if (!loaderInfo || !apiLayerRequest) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }

    // Validate struct types.
    if (loaderInfo->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
        apiLayerRequest->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }

    // Check that the loader's requested interface version range includes ours.
    if (loaderInfo->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION ||
        loaderInfo->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }

    // Store the loader's next xrGetInstanceProcAddr for downstream forwarding
    // BEFORE we overwrite the request's getInstanceProcAddr with our own.
    if (apiLayerRequest->getInstanceProcAddr) {
        beyond_evo::g_next_xrGetInstanceProcAddr = apiLayerRequest->getInstanceProcAddr;
    }

    // Populate the layer's response.
    apiLayerRequest->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    apiLayerRequest->layerApiVersion       = XR_CURRENT_API_VERSION;
    apiLayerRequest->getInstanceProcAddr   = beyond_evo::beyond_evo_xrGetInstanceProcAddr;
    // createApiLayerInstance is optional for implicit layers; set to nullptr.
    apiLayerRequest->createApiLayerInstance = nullptr;

    LOG_INFO("xrNegotiateLoaderApiLayerInterface: negotiation complete for '{}'", layerName);
    return XR_SUCCESS;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Task 4.6 — DllMain: log version string and host process name
// Requirement 1.5
// ═══════════════════════════════════════════════════════════════════════════════

/// Extract the host process executable name from GetModuleFileNameW(nullptr).
static std::string get_host_process_name() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0) return "<unknown>";

    // Find the last backslash to extract just the filename.
    std::wstring ws(buf, len);
    auto pos = ws.find_last_of(L"\\/");
    if (pos != std::wstring::npos) {
        ws = ws.substr(pos + 1);
    }

    // Convert wide string to narrow (ASCII-safe for process names).
    std::string result;
    result.reserve(ws.size());
    for (wchar_t wc : ws) {
        result.push_back(static_cast<char>(wc & 0x7F));
    }
    return result;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        // Initialise the logger first so all subsequent subsystems can log.
        beyond_evo::Logger::instance().init();

        // Requirement 1.5 — first two log entries: version string + host process.
        LOG_INFO("BEYOND-EVO v{} loaded", BEYOND_EVO_VERSION_STRING);
        LOG_INFO("Host process: {}", get_host_process_name());
    } else if (reason == DLL_PROCESS_DETACH) {
        beyond_evo::Logger::instance().shutdown();
    }
    return TRUE;
}
