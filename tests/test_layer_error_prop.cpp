// Feature: beyond-evo, Property 3: XrResult error propagation
// Validates: Requirements 4.5
//
// For any XrResult error returned by the runtime from xrBeginFrame or
// xrEndFrame, the Layer SHALL return that exact value to ACE unchanged.

#define XR_USE_GRAPHICS_API_D3D12

#include <windows.h>

#include <d3d12.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "layer_state.h"
#include "logger.h"
#include "mock_openxr_runtime.h"

#include <cstring>
#include <filesystem>

using beyond_evo_test::g_mock_begin_frame_result;
using beyond_evo_test::g_mock_end_frame_result;
using beyond_evo_test::g_mock_begin_frame_called;
using beyond_evo_test::g_mock_end_frame_called;
using beyond_evo_test::g_mock_eye_gaze_supported;
using beyond_evo_test::mock_xrGetInstanceProcAddr;

// ═══════════════════════════════════════════════════════════════════════════════
// Minimal mock D3D12 device for session creation
// ═══════════════════════════════════════════════════════════════════════════════

namespace {

class PropMockD3D12Device : public ID3D12Device {
public:
    ULONG ref_count_ = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override { *ppv = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }
    ULONG STDMETHODCALLTYPE Release() override { auto r = --ref_count_; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { return S_OK; }
    UINT STDMETHODCALLTYPE GetNodeCount() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateCommandQueue(const D3D12_COMMAND_QUEUE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateGraphicsPipelineState(const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateComputePipelineState(const D3D12_COMPUTE_PIPELINE_STATE_DESC*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CreateCommandList(UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator*, ID3D12PipelineState*, REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CheckFeatureSupport(D3D12_FEATURE feature, void* pData, UINT dataSize) override {
        if (feature == D3D12_FEATURE_D3D12_OPTIONS6 && dataSize >= sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS6)) {
            auto* opts = static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS6*>(pData);
            opts->VariableShadingRateTier = D3D12_VARIABLE_SHADING_RATE_TIER_2;
            opts->ShadingRateImageTileSize = 16;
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

} // anonymous namespace

// ═══════════════════════════════════════════════════════════════════════════════
// Known XrResult error codes to sample from
// ═══════════════════════════════════════════════════════════════════════════════

static constexpr XrResult kXrErrors[] = {
    XR_ERROR_VALIDATION_FAILURE,
    XR_ERROR_RUNTIME_FAILURE,
    XR_ERROR_OUT_OF_MEMORY,
    XR_ERROR_API_VERSION_UNSUPPORTED,
    XR_ERROR_INITIALIZATION_FAILED,
    XR_ERROR_FUNCTION_UNSUPPORTED,
    XR_ERROR_FEATURE_UNSUPPORTED,
    XR_ERROR_LIMIT_REACHED,
    XR_ERROR_SIZE_INSUFFICIENT,
    XR_ERROR_HANDLE_INVALID,
    XR_ERROR_INSTANCE_LOST,
    XR_ERROR_SESSION_RUNNING,
    XR_ERROR_SESSION_NOT_RUNNING,
    XR_ERROR_SESSION_LOST,
    XR_ERROR_SYSTEM_INVALID,
    XR_ERROR_PATH_INVALID,
    XR_ERROR_PATH_COUNT_EXCEEDED,
    XR_ERROR_PATH_FORMAT_INVALID,
    XR_ERROR_PATH_UNSUPPORTED,
    XR_ERROR_LAYER_INVALID,
    XR_ERROR_LAYER_LIMIT_EXCEEDED,
    XR_ERROR_SWAPCHAIN_RECT_INVALID,
    XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED,
    XR_ERROR_ACTION_TYPE_MISMATCH,
    XR_ERROR_SESSION_NOT_READY,
    XR_ERROR_SESSION_NOT_STOPPING,
    XR_ERROR_TIME_INVALID,
    XR_ERROR_CALL_ORDER_INVALID,
    XR_ERROR_GRAPHICS_DEVICE_INVALID,
    XR_ERROR_POSE_INVALID,
    XR_ERROR_INDEX_OUT_OF_RANGE,
    XR_ERROR_ENVIRONMENT_BLEND_MODE_UNSUPPORTED,
    XR_ERROR_RUNTIME_UNAVAILABLE,
};

static constexpr size_t kXrErrorCount = sizeof(kXrErrors) / sizeof(kXrErrors[0]);

// ═══════════════════════════════════════════════════════════════════════════════
// Test Fixture
// ═══════════════════════════════════════════════════════════════════════════════
// RC_GTEST_FIXTURE_PROP generates TEST(Fixture_RapidCheck, Name) which does
// NOT call SetUpTestSuite. All one-time init is done lazily in SetUp().

extern "C" XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo*,
    const char*,
    XrNegotiateApiLayerRequest*);

class XrResultPropagationPropTest : public ::testing::Test {
protected:
    static PFN_xrBeginFrame    pfn_begin_frame_;
    static PFN_xrEndFrame      pfn_end_frame_;
    static PFN_xrCreateSession pfn_create_session_;
    static bool                resolved_;

    static void ensure_negotiated() {
        if (resolved_) return;

        beyond_evo::Logger::instance().init();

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
        request.getInstanceProcAddr = mock_xrGetInstanceProcAddr;

        XrResult nr = xrNegotiateLoaderApiLayerInterface(
            &loaderInfo, "BEYOND-EVO", &request);
        if (nr != XR_SUCCESS || !request.getInstanceProcAddr) return;

        XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));
        PFN_xrVoidFunction fn = nullptr;

        request.getInstanceProcAddr(dummy, "xrCreateSession", &fn);
        pfn_create_session_ = reinterpret_cast<PFN_xrCreateSession>(fn);

        fn = nullptr;
        request.getInstanceProcAddr(dummy, "xrBeginFrame", &fn);
        pfn_begin_frame_ = reinterpret_cast<PFN_xrBeginFrame>(fn);

        fn = nullptr;
        request.getInstanceProcAddr(dummy, "xrEndFrame", &fn);
        pfn_end_frame_ = reinterpret_cast<PFN_xrEndFrame>(fn);

        resolved_ = (pfn_create_session_ && pfn_begin_frame_ && pfn_end_frame_);
    }

    void SetUp() override {
        ensure_negotiated();
        ASSERT_TRUE(resolved_) << "Layer negotiation must succeed";

        g_mock_begin_frame_result = XR_SUCCESS;
        g_mock_end_frame_result   = XR_SUCCESS;
        g_mock_begin_frame_called = false;
        g_mock_end_frame_called   = false;
        g_mock_eye_gaze_supported = false;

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

    void create_session() {
        PropMockD3D12Device mock_device;
        XrGraphicsBindingD3D12KHR binding{};
        binding.type = XR_TYPE_GRAPHICS_BINDING_D3D12_KHR;
        binding.next = nullptr;
        binding.device = &mock_device;
        binding.queue = nullptr;

        XrSessionCreateInfo ci{};
        ci.type = XR_TYPE_SESSION_CREATE_INFO;
        ci.next = &binding;
        ci.createFlags = 0;
        ci.systemId = 1;

        XrSession session = XR_NULL_HANDLE;
        XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));
        pfn_create_session_(dummy, &ci, &session);
    }
};

PFN_xrBeginFrame    XrResultPropagationPropTest::pfn_begin_frame_    = nullptr;
PFN_xrEndFrame      XrResultPropagationPropTest::pfn_end_frame_      = nullptr;
PFN_xrCreateSession XrResultPropagationPropTest::pfn_create_session_ = nullptr;
bool                XrResultPropagationPropTest::resolved_            = false;

// ═══════════════════════════════════════════════════════════════════════════════
// Property 3: xrBeginFrame error propagation
// For any XrResult error returned by the runtime, the layer returns it unchanged.
// ═══════════════════════════════════════════════════════════════════════════════

RC_GTEST_FIXTURE_PROP(XrResultPropagationPropTest, BeginFrameErrorPropagation, ()) {
    create_session();

    const auto idx = *rc::gen::inRange<size_t>(0, kXrErrorCount);
    const XrResult injected_error = kXrErrors[idx];

    g_mock_begin_frame_result = injected_error;

    XrFrameBeginInfo beginInfo{};
    beginInfo.type = XR_TYPE_FRAME_BEGIN_INFO;
    beginInfo.next = nullptr;

    auto& state = beyond_evo::get_layer_state();
    XrResult result = pfn_begin_frame_(state.session, &beginInfo);

    RC_ASSERT(result == injected_error);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Property 3: xrEndFrame error propagation
// For any XrResult error returned by the runtime, the layer returns it unchanged.
// ═══════════════════════════════════════════════════════════════════════════════

RC_GTEST_FIXTURE_PROP(XrResultPropagationPropTest, EndFrameErrorPropagation, ()) {
    create_session();

    const auto idx = *rc::gen::inRange<size_t>(0, kXrErrorCount);
    const XrResult injected_error = kXrErrors[idx];

    g_mock_end_frame_result = injected_error;

    XrFrameEndInfo endInfo{};
    endInfo.type = XR_TYPE_FRAME_END_INFO;
    endInfo.next = nullptr;
    endInfo.displayTime = 12345;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = 0;
    endInfo.layers = nullptr;

    auto& state = beyond_evo::get_layer_state();
    XrResult result = pfn_end_frame_(state.session, &endInfo);

    RC_ASSERT(result == injected_error);
}
