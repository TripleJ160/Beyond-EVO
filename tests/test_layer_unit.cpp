// test_layer_unit.cpp — Unit tests for OpenXR session interception
// Task 4.7: Validates Requirements 2.3, 2.4, 3.2, 3.3, 4.1, 4.2

// Must define XR_USE_GRAPHICS_API_D3D12 BEFORE any OpenXR platform header
// so that XrGraphicsBindingD3D12KHR is available.
#define XR_USE_GRAPHICS_API_D3D12

#include <windows.h>

#include <d3d12.h>
#include <dxgi.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <gtest/gtest.h>

#include "layer_state.h"
#include "logger.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "mock_openxr_runtime.h"

// ═══════════════════════════════════════════════════════════════════════════════
// Mock D3D12 Device
// ═══════════════════════════════════════════════════════════════════════════════
// Minimal COM object implementing ID3D12Device with configurable VRS tier.
// Only CheckFeatureSupport and the IUnknown methods are implemented.

namespace {

class MockD3D12Device : public ID3D12Device {
public:
    // Configurable VRS tier and tile size for tests.
    D3D12_VARIABLE_SHADING_RATE_TIER vrs_tier = D3D12_VARIABLE_SHADING_RATE_TIER_2;
    UINT tile_size = 16;

    // IUnknown
    ULONG ref_count_ = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override {
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_count_;
        if (r == 0) delete this;
        return r;
    }

    // ID3D12Object
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { return S_OK; }

    // ID3D12Device — only CheckFeatureSupport is meaningful for our tests.
    UINT STDMETHODCALLTYPE GetNodeCount() override { return 1; }

    HRESULT STDMETHODCALLTYPE CreateCommandQueue(const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateGraphicsPipelineState(const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateComputePipelineState(const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateCommandList(UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE CheckFeatureSupport(
        D3D12_FEATURE feature, void* pData, UINT dataSize) override
    {
        if (feature == D3D12_FEATURE_D3D12_OPTIONS6 &&
            dataSize >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS6)) {
            auto* opts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS6*>(pData);
            opts->VariableShadingRateTier = vrs_tier;
            opts->ShadingRateImageTileSize = tile_size;
            opts->AdditionalShadingRatesSupported = FALSE;
            opts->PerPrimitiveShadingRateSupportedWithViewportIndexing = FALSE;
            return S_OK;
        }
        return E_INVALIDARG;
    }

    HRESULT STDMETHODCALLTYPE CreateDescriptorHeap(const D3D12_DESCRIPTOR_HEAP_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    UINT STDMETHODCALLTYPE GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE) override { return 0; }
    HRESULT STDMETHODCALLTYPE CreateRootSignature(UINT, const void*, SIZE_T, REFIID, void**) override { return E_NOTIMPL; }
    void STDMETHODCALLTYPE CreateConstantBufferView(const D3D12_CONSTANT_BUFFER_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CreateShaderResourceView(ID3D12Resource*, const D3D12_SHADER_RESOURCE_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CreateUnorderedAccessView(ID3D12Resource*, ID3D12Resource*, const D3D12_UNORDERED_ACCESS_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CreateRenderTargetView(ID3D12Resource*, const D3D12_RENDER_TARGET_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CreateDepthStencilView(ID3D12Resource*, const D3D12_DEPTH_STENCIL_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CreateSampler(const D3D12_SAMPLER_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE) override {}
    void STDMETHODCALLTYPE CopyDescriptors(UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, const UINT*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, const UINT*, D3D12_DESCRIPTOR_HEAP_TYPE) override {}
    void STDMETHODCALLTYPE CopyDescriptorsSimple(UINT, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_DESCRIPTOR_HEAP_TYPE) override {}
    D3D12_RESOURCE_ALLOCATION_INFO STDMETHODCALLTYPE GetResourceAllocationInfo(UINT, UINT, const D3D12_RESOURCE_DESC*) override { return {}; }
    D3D12_HEAP_PROPERTIES STDMETHODCALLTYPE GetCustomHeapProperties(UINT, D3D12_HEAP_TYPE) override { return {}; }
    HRESULT STDMETHODCALLTYPE CreateCommittedResource(const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateHeap(const D3D12_HEAP_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreatePlacedResource(ID3D12Heap*, UINT64, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateReservedResource(const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateSharedHandle(ID3D12DeviceChild*, const SECURITY_ATTRIBUTES*, DWORD, LPCWSTR, HANDLE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OpenSharedHandle(HANDLE, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OpenSharedHandleByName(LPCWSTR, DWORD, HANDLE*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE MakeResident(UINT, ID3D12Pageable* const*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Evict(UINT, ID3D12Pageable* const*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateFence(UINT64, D3D12_FENCE_FLAGS, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDeviceRemovedReason() override { return S_OK; }
    void STDMETHODCALLTYPE GetCopyableFootprints(const D3D12_RESOURCE_DESC*, UINT, UINT, UINT64, D3D12_PLACED_SUBRESOURCE_FOOTPRINT*, UINT*, UINT64*, UINT64*) override {}
    HRESULT STDMETHODCALLTYPE CreateQueryHeap(const D3D12_QUERY_HEAP_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetStablePowerState(BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateCommandSignature(const D3D12_COMMAND_SIGNATURE_DESC*, ID3D12RootSignature*, REFIID, void**) override { return E_NOTIMPL; }
    void STDMETHODCALLTYPE GetResourceTiling(ID3D12Resource*, UINT*, D3D12_PACKED_MIP_INFO*, D3D12_TILE_SHAPE*, UINT*, UINT, D3D12_SUBRESOURCE_TILING*) override {}
    LUID STDMETHODCALLTYPE GetAdapterLuid() override { return {}; }
};


// ═══════════════════════════════════════════════════════════════════════════════
// Mock OpenXR runtime — shared implementation from mock_openxr_runtime.h
// ═══════════════════════════════════════════════════════════════════════════════

using beyond_evo_test::g_mock_create_session_called;
using beyond_evo_test::g_mock_session_handle;
using beyond_evo_test::g_mock_eye_gaze_supported;
using beyond_evo_test::g_mock_begin_frame_result;
using beyond_evo_test::g_mock_end_frame_result;
using beyond_evo_test::g_mock_begin_frame_called;
using beyond_evo_test::g_mock_end_frame_called;
using beyond_evo_test::mock_xrGetInstanceProcAddr;

// ═══════════════════════════════════════════════════════════════════════════════
// Helper: read all non-empty lines from a file.
// ═══════════════════════════════════════════════════════════════════════════════
static std::vector<std::string> read_all_lines(const std::filesystem::path& path) {
    std::vector<std::string> lines;
    std::ifstream ifs(path, std::ios::in);
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test Fixture
// ═══════════════════════════════════════════════════════════════════════════════

// The layer's exported negotiation entry point.
extern "C" XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo*,
    const char*,
    XrNegotiateApiLayerRequest*);

class LayerInterceptTest : public ::testing::Test {
protected:
    static std::filesystem::path log_path_;
    static PFN_xrCreateSession   pfn_create_session_;
    static PFN_xrBeginFrame      pfn_begin_frame_;
    static PFN_xrEndFrame        pfn_end_frame_;
    static bool                  negotiated_;

    static void SetUpTestSuite() {
        // Init logger to a temp file so we can inspect log output.
        log_path_ = std::filesystem::temp_directory_path() / "beyond-evo-layer-test.log";
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
        beyond_evo::Logger::instance().init(log_path_);

        // Negotiate with the layer, providing our mock runtime as the "next" chain.
        XrNegotiateLoaderInfo loaderInfo{};
        loaderInfo.structType = XR_LOADER_INTERFACE_STRUCT_LOADER_INFO;
        loaderInfo.structVersion = XR_LOADER_INFO_STRUCT_VERSION;
        loaderInfo.structSize = sizeof(loaderInfo);
        loaderInfo.minInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
        loaderInfo.maxInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
        loaderInfo.minApiVersion = XR_CURRENT_API_VERSION;
        loaderInfo.maxApiVersion = XR_CURRENT_API_VERSION;

        XrNegotiateApiLayerRequest request{};
        request.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST;
        request.structVersion = XR_API_LAYER_INFO_STRUCT_VERSION;
        request.structSize = sizeof(request);
        // Pre-populate with our mock so the layer stores it as the downstream.
        request.getInstanceProcAddr = mock_xrGetInstanceProcAddr;

        XrResult nr = xrNegotiateLoaderApiLayerInterface(&loaderInfo, "BEYOND-EVO", &request);
        ASSERT_EQ(nr, XR_SUCCESS) << "Layer negotiation failed";

        // The layer replaced getInstanceProcAddr with its own override.
        // Use it to resolve the intercepted functions.
        PFN_xrVoidFunction fn = nullptr;
        XrInstance dummy_instance = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

        request.getInstanceProcAddr(dummy_instance, "xrCreateSession", &fn);
        pfn_create_session_ = reinterpret_cast<PFN_xrCreateSession>(fn);

        fn = nullptr;
        request.getInstanceProcAddr(dummy_instance, "xrBeginFrame", &fn);
        pfn_begin_frame_ = reinterpret_cast<PFN_xrBeginFrame>(fn);

        fn = nullptr;
        request.getInstanceProcAddr(dummy_instance, "xrEndFrame", &fn);
        pfn_end_frame_ = reinterpret_cast<PFN_xrEndFrame>(fn);

        negotiated_ = true;
    }

    static void TearDownTestSuite() {
        beyond_evo::Logger::instance().shutdown();
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
    }

    void SetUp() override {
        ASSERT_TRUE(negotiated_) << "Layer negotiation must succeed before tests run";

        // Reset mock state.
        g_mock_create_session_called = false;
        g_mock_begin_frame_called    = false;
        g_mock_end_frame_called      = false;
        g_mock_begin_frame_result    = XR_SUCCESS;
        g_mock_end_frame_result      = XR_SUCCESS;
        g_mock_eye_gaze_supported    = false;

        // Reset LayerState fields that tests inspect.
        auto& state = beyond_evo::get_layer_state();
        state.d3d12_device   = nullptr;
        state.gaze_enabled   = false;
        state.vrs_enabled    = false;
        state.fallback_active = false;
        state.session        = XR_NULL_HANDLE;
        state.instance       = XR_NULL_HANDLE;
        state.session_state  = XR_SESSION_STATE_UNKNOWN;
        state.vrs_tile_size  = 16;
        state.left_uv        = {0.5f, 0.5f, false};
        state.right_uv       = {0.5f, 0.5f, false};
    }

    // Helper: build a valid XrSessionCreateInfo with a D3D12 binding.
    struct SessionCreateHelper {
        MockD3D12Device                mock_device;
        XrGraphicsBindingD3D12KHR      binding{};
        XrSessionCreateInfo            create_info{};

        SessionCreateHelper() {
            binding.type = XR_TYPE_GRAPHICS_BINDING_D3D12_KHR;
            binding.next = nullptr;
            binding.device = &mock_device;
            binding.queue  = nullptr; // not inspected by the layer

            create_info.type = XR_TYPE_SESSION_CREATE_INFO;
            create_info.next = &binding;
            create_info.createFlags = 0;
            create_info.systemId = 1;
        }
    };

    // Helper: build an XrSessionCreateInfo with NO D3D12 binding in the chain.
    struct SessionCreateNoBindingHelper {
        XrSessionCreateInfo create_info{};

        SessionCreateNoBindingHelper() {
            create_info.type = XR_TYPE_SESSION_CREATE_INFO;
            create_info.next = nullptr;
            create_info.createFlags = 0;
            create_info.systemId = 1;
        }
    };

    // Helper: check if any log line contains a substring.
    bool log_contains(const std::string& substr) {
        beyond_evo::Logger::instance().flush();
        auto lines = read_all_lines(log_path_);
        for (const auto& line : lines) {
            if (line.find(substr) != std::string::npos) return true;
        }
        return false;
    }
};

std::filesystem::path LayerInterceptTest::log_path_;
PFN_xrCreateSession   LayerInterceptTest::pfn_create_session_  = nullptr;
PFN_xrBeginFrame      LayerInterceptTest::pfn_begin_frame_     = nullptr;
PFN_xrEndFrame        LayerInterceptTest::pfn_end_frame_       = nullptr;
bool                  LayerInterceptTest::negotiated_           = false;


// ═══════════════════════════════════════════════════════════════════════════════
// Test 1: xrCreateSession with missing XrGraphicsBindingD3D12KHR returns
//         XR_ERROR_GRAPHICS_DEVICE_INVALID and logs FATAL — Requirement 2.3
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, CreateSession_MissingBinding_ReturnsGraphicsDeviceInvalid) {
    SessionCreateNoBindingHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    XrResult result = pfn_create_session_(dummy, &helper.create_info, &session);

    EXPECT_EQ(result, XR_ERROR_GRAPHICS_DEVICE_INVALID)
        << "Missing D3D12 binding should return XR_ERROR_GRAPHICS_DEVICE_INVALID";

    // The mock runtime's xrCreateSession should NOT have been called.
    EXPECT_FALSE(g_mock_create_session_called)
        << "Layer should not forward to runtime when binding is missing";

    // Verify FATAL log entry.
    EXPECT_TRUE(log_contains("FATAL"))
        << "Layer should log a FATAL message when D3D12 binding is missing";
    EXPECT_TRUE(log_contains("XrGraphicsBindingD3D12KHR"))
        << "FATAL log should mention the missing binding type";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 2: xrCreateSession with valid binding stores device pointer — Req 2.4
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, CreateSession_ValidBinding_StoresDevicePointer) {
    SessionCreateHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    XrResult result = pfn_create_session_(dummy, &helper.create_info, &session);

    EXPECT_EQ(result, XR_SUCCESS)
        << "Valid D3D12 binding should result in XR_SUCCESS";

    auto& state = beyond_evo::get_layer_state();
    EXPECT_EQ(state.d3d12_device, static_cast<ID3D12Device*>(&helper.mock_device))
        << "Layer should store the D3D12 device pointer from the binding";

    // The mock runtime's xrCreateSession should have been called (forwarded).
    EXPECT_TRUE(g_mock_create_session_called)
        << "Layer should forward xrCreateSession to the runtime";

    // Session handle should be the one returned by the mock runtime.
    EXPECT_EQ(session, g_mock_session_handle)
        << "Layer should return the session handle from the runtime";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 3: Eye-gaze extension absent → gaze_enabled = false — Requirement 3.2
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, CreateSession_EyeGazeAbsent_GazeDisabled) {
    g_mock_eye_gaze_supported = false;

    SessionCreateHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    pfn_create_session_(dummy, &helper.create_info, &session);

    auto& state = beyond_evo::get_layer_state();
    EXPECT_FALSE(state.gaze_enabled)
        << "gaze_enabled should be false when XR_EXT_eye_gaze_interaction is not supported";

    EXPECT_TRUE(log_contains("NOT available"))
        << "Layer should log a warning when eye-gaze extension is not available";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 4: Eye-gaze extension present → gaze_enabled = true — Requirement 3.3
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, CreateSession_EyeGazePresent_GazeEnabled) {
    g_mock_eye_gaze_supported = true;

    SessionCreateHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    pfn_create_session_(dummy, &helper.create_info, &session);

    auto& state = beyond_evo::get_layer_state();
    EXPECT_TRUE(state.gaze_enabled)
        << "gaze_enabled should be true when XR_EXT_eye_gaze_interaction is supported";

    EXPECT_TRUE(log_contains("eye_gaze_interaction supported"))
        << "Layer should log confirmation when eye-gaze extension is available";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 5: xrBeginFrame triggers gaze poll (via forwarding) — Requirement 4.1
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, BeginFrame_ForwardsToRuntime) {
    // First, create a valid session so the layer state is populated.
    g_mock_eye_gaze_supported = true;
    SessionCreateHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));
    pfn_create_session_(dummy, &helper.create_info, &session);

    // Set session state to FOCUSED so gaze poll would be triggered.
    auto& state = beyond_evo::get_layer_state();
    state.session_state = XR_SESSION_STATE_FOCUSED;

    // Call xrBeginFrame through the layer.
    XrFrameBeginInfo beginInfo{};
    beginInfo.type = XR_TYPE_FRAME_BEGIN_INFO;
    beginInfo.next = nullptr;

    XrResult result = pfn_begin_frame_(session, &beginInfo);

    EXPECT_EQ(result, XR_SUCCESS)
        << "xrBeginFrame should return XR_SUCCESS when runtime succeeds";

    // The mock runtime's xrBeginFrame should have been called (forwarded).
    EXPECT_TRUE(g_mock_begin_frame_called)
        << "Layer should forward xrBeginFrame to the runtime";

    // Note: The actual gaze poll is a TODO stub (task 7), but the layer
    // does enter the gaze_enabled && FOCUSED branch. We verify the forward
    // path works and the layer doesn't crash with gaze_enabled=true.
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 6: xrEndFrame finalizes SRI and forwards — Requirement 4.2
// ═══════════════════════════════════════════════════════════════════════════════
TEST_F(LayerInterceptTest, EndFrame_ForwardsToRuntime) {
    // Create a valid session first.
    SessionCreateHelper helper;
    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));
    pfn_create_session_(dummy, &helper.create_info, &session);

    // Call xrEndFrame through the layer.
    XrFrameEndInfo endInfo{};
    endInfo.type = XR_TYPE_FRAME_END_INFO;
    endInfo.next = nullptr;
    endInfo.displayTime = 12345;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = 0;
    endInfo.layers = nullptr;

    XrResult result = pfn_end_frame_(session, &endInfo);

    EXPECT_EQ(result, XR_SUCCESS)
        << "xrEndFrame should return XR_SUCCESS when runtime succeeds";

    // The mock runtime's xrEndFrame should have been called (forwarded).
    EXPECT_TRUE(g_mock_end_frame_called)
        << "Layer should forward xrEndFrame to the runtime";

    // Note: HookEngine::clear_all_sri() and DLSS jitter mitigation are TODO
    // stubs (tasks 8, 10). We verify the forward path works correctly.
}

} // anonymous namespace
