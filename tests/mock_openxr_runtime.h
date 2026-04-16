// mock_openxr_runtime.h — Shared mock OpenXR runtime for tests
// Provides configurable return values and mock function implementations
// that multiple test files can reference.

#pragma once

#ifndef XR_USE_GRAPHICS_API_D3D12
#define XR_USE_GRAPHICS_API_D3D12
#endif

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <atomic>
#include <cstring>

namespace beyond_evo_test {

// ── Configurable mock state ──────────────────────────────────────────────────

inline std::atomic<XrResult> g_mock_begin_frame_result{XR_SUCCESS};
inline std::atomic<XrResult> g_mock_end_frame_result{XR_SUCCESS};

inline std::atomic<bool> g_mock_begin_frame_called{false};
inline std::atomic<bool> g_mock_end_frame_called{false};

inline std::atomic<bool> g_mock_create_session_called{false};
inline XrSession g_mock_session_handle = reinterpret_cast<XrSession>(static_cast<uintptr_t>(0xDEAD));

inline bool g_mock_eye_gaze_supported = false;

// ── Mock OpenXR runtime functions ────────────────────────────────────────────

inline XrResult XRAPI_CALL mock_xrCreateSession(
    XrInstance, const XrSessionCreateInfo*, XrSession* session) {
    g_mock_create_session_called = true;
    *session = g_mock_session_handle;
    return XR_SUCCESS;
}

inline XrResult XRAPI_CALL mock_xrBeginFrame(
    XrSession, const XrFrameBeginInfo*) {
    g_mock_begin_frame_called = true;
    return g_mock_begin_frame_result;
}

inline XrResult XRAPI_CALL mock_xrEndFrame(
    XrSession, const XrFrameEndInfo*) {
    g_mock_end_frame_called = true;
    return g_mock_end_frame_result;
}

inline XrResult XRAPI_CALL mock_xrEnumerateInstanceExtensionProperties(
    const char*, uint32_t propertyCapacityInput,
    uint32_t* propertyCountOutput, XrExtensionProperties* properties) {
    if (!g_mock_eye_gaze_supported) {
        *propertyCountOutput = 0;
        return XR_SUCCESS;
    }
    *propertyCountOutput = 1;
    if (propertyCapacityInput == 0 || !properties) {
        return XR_SUCCESS;
    }
    properties[0].type = XR_TYPE_EXTENSION_PROPERTIES;
    properties[0].next = nullptr;
    std::strncpy(properties[0].extensionName,
                 XR_EXT_EYE_GAZE_INTERACTION_EXTENSION_NAME,
                 XR_MAX_EXTENSION_NAME_SIZE - 1);
    properties[0].extensionName[XR_MAX_EXTENSION_NAME_SIZE - 1] = '\0';
    properties[0].extensionVersion = 1;
    return XR_SUCCESS;
}

inline XrResult XRAPI_CALL mock_xrGetInstanceProcAddr(
    XrInstance, const char* name, PFN_xrVoidFunction* function) {
    if (std::strcmp(name, "xrCreateSession") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(mock_xrCreateSession);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrBeginFrame") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(mock_xrBeginFrame);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrEndFrame") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(mock_xrEndFrame);
        return XR_SUCCESS;
    }
    if (std::strcmp(name, "xrEnumerateInstanceExtensionProperties") == 0) {
        *function = reinterpret_cast<PFN_xrVoidFunction>(mock_xrEnumerateInstanceExtensionProperties);
        return XR_SUCCESS;
    }
    *function = nullptr;
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

} // namespace beyond_evo_test
