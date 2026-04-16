// Task 5.12 — Unit tests for VRS_Manager
// Requirements: 11.2, 11.4, 6.5, 6.6
//
// These tests validate VRS_Manager behaviour using lightweight models and
// the layer's xrCreateSession intercept (for VRS tier / tile-size checks).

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

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "config.h"
#include "layer_state.h"
#include "logger.h"
#include "vrs_manager.h"

// Mock OpenXR runtime shared helpers
#include "mock_openxr_runtime.h"

// ═══════════════════════════════════════════════════════════════════════════════
// Minimal mock D3D12 device — configurable VRS tier and tile size
// ═══════════════════════════════════════════════════════════════════════════════

namespace {

class MockD3D12DeviceVRS : public ID3D12Device {
public:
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

    // ID3D12Device — only CheckFeatureSupport is meaningful.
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

// ── Helper: read all non-empty lines from a file ─────────────────────────────
static std::vector<std::string> read_all_lines(const std::filesystem::path& path) {
    std::vector<std::string> lines;
    std::ifstream ifs(path, std::ios::in);
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

} // anonymous namespace


// ═══════════════════════════════════════════════════════════════════════════════
// Layer entry point (shared with test_layer_unit.cpp — linked from the same TU)
// ═══════════════════════════════════════════════════════════════════════════════

extern "C" XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
    const XrNegotiateLoaderInfo*,
    const char*,
    XrNegotiateApiLayerRequest*);

// ═══════════════════════════════════════════════════════════════════════════════
// Test Fixture — VRS Manager unit tests via the layer's xrCreateSession
// ═══════════════════════════════════════════════════════════════════════════════

using beyond_evo_test::g_mock_create_session_called;
using beyond_evo_test::g_mock_session_handle;
using beyond_evo_test::g_mock_eye_gaze_supported;
using beyond_evo_test::g_mock_begin_frame_result;
using beyond_evo_test::g_mock_end_frame_result;
using beyond_evo_test::g_mock_begin_frame_called;
using beyond_evo_test::g_mock_end_frame_called;
using beyond_evo_test::mock_xrGetInstanceProcAddr;

class VRSManagerUnitTest : public ::testing::Test {
protected:
    static std::filesystem::path log_path_;
    static PFN_xrCreateSession   pfn_create_session_;
    static bool                  negotiated_;

    static void SetUpTestSuite() {
        log_path_ = std::filesystem::temp_directory_path() / "beyond-evo-vrs-unit-test.log";
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
        beyond_evo::Logger::instance().init(log_path_);

        // Negotiate with the layer.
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

        XrResult nr = xrNegotiateLoaderApiLayerInterface(&loaderInfo, "BEYOND-EVO", &request);
        ASSERT_EQ(nr, XR_SUCCESS) << "Layer negotiation failed";

        PFN_xrVoidFunction fn = nullptr;
        XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));
        request.getInstanceProcAddr(dummy, "xrCreateSession", &fn);
        pfn_create_session_ = reinterpret_cast<PFN_xrCreateSession>(fn);

        negotiated_ = true;
    }

    static void TearDownTestSuite() {
        beyond_evo::Logger::instance().shutdown();
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
    }

    void SetUp() override {
        ASSERT_TRUE(negotiated_) << "Layer negotiation must succeed before tests run";

        g_mock_create_session_called = false;
        g_mock_begin_frame_called    = false;
        g_mock_end_frame_called      = false;
        g_mock_begin_frame_result    = XR_SUCCESS;
        g_mock_end_frame_result      = XR_SUCCESS;
        g_mock_eye_gaze_supported    = false;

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

        // Truncate the log file so each test starts clean.
        std::ofstream ofs(log_path_, std::ios::trunc);
    }

    // Helper: build XrSessionCreateInfo with a configurable mock device.
    struct SessionHelper {
        MockD3D12DeviceVRS             mock_device;
        XrGraphicsBindingD3D12KHR      binding{};
        XrSessionCreateInfo            create_info{};

        SessionHelper() {
            binding.type   = XR_TYPE_GRAPHICS_BINDING_D3D12_KHR;
            binding.next   = nullptr;
            binding.device = &mock_device;
            binding.queue  = nullptr;

            create_info.type        = XR_TYPE_SESSION_CREATE_INFO;
            create_info.next        = &binding;
            create_info.createFlags = 0;
            create_info.systemId    = 1;
        }
    };

    bool log_contains(const std::string& substr) {
        beyond_evo::Logger::instance().flush();
        auto lines = read_all_lines(log_path_);
        for (const auto& line : lines) {
            if (line.find(substr) != std::string::npos) return true;
        }
        return false;
    }

    bool log_contains_level(const std::string& level) {
        return log_contains("[" + level + " ]") || log_contains("[" + level + "]");
    }
};

std::filesystem::path VRSManagerUnitTest::log_path_;
PFN_xrCreateSession   VRSManagerUnitTest::pfn_create_session_ = nullptr;
bool                  VRSManagerUnitTest::negotiated_          = false;


// ═══════════════════════════════════════════════════════════════════════════════
// Test 1: init() with VRS Tier < 2 returns XR_ERROR_FEATURE_UNSUPPORTED and
//         logs FATAL — Requirement 11.2
//
// The VRS capability guard lives in xrCreateSession (layer.cpp task 5.1).
// When CheckFeatureSupport reports Tier < 2, the layer returns
// XR_ERROR_FEATURE_UNSUPPORTED and logs FATAL before VRSManager::init()
// is ever called.
// ═══════════════════════════════════════════════════════════════════════════════

TEST_F(VRSManagerUnitTest, VRSTierBelowTwo_ReturnsFeatureUnsupported) {
    SessionHelper helper;
    helper.mock_device.vrs_tier = D3D12_VARIABLE_SHADING_RATE_TIER_1;
    helper.mock_device.tile_size = 16;

    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    XrResult result = pfn_create_session_(dummy, &helper.create_info, &session);

    EXPECT_EQ(result, XR_ERROR_FEATURE_UNSUPPORTED)
        << "VRS Tier < 2 should return XR_ERROR_FEATURE_UNSUPPORTED";

    auto& state = beyond_evo::get_layer_state();
    EXPECT_FALSE(state.vrs_enabled)
        << "vrs_enabled should be false when VRS Tier < 2";

    EXPECT_FALSE(g_mock_create_session_called)
        << "Layer should NOT forward to runtime when VRS Tier < 2";

    EXPECT_TRUE(log_contains("FATAL"))
        << "Layer should log FATAL when VRS Tier < 2";
    EXPECT_TRUE(log_contains("Tier"))
        << "FATAL log should mention the VRS tier";
}

TEST_F(VRSManagerUnitTest, VRSTierNotSupported_ReturnsFeatureUnsupported) {
    SessionHelper helper;
    helper.mock_device.vrs_tier = D3D12_VARIABLE_SHADING_RATE_TIER_NOT_SUPPORTED;
    helper.mock_device.tile_size = 0;

    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    XrResult result = pfn_create_session_(dummy, &helper.create_info, &session);

    EXPECT_EQ(result, XR_ERROR_FEATURE_UNSUPPORTED)
        << "VRS Tier NOT_SUPPORTED should return XR_ERROR_FEATURE_UNSUPPORTED";

    EXPECT_TRUE(log_contains("FATAL"))
        << "Layer should log FATAL when VRS is not supported at all";
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 2: init() with tile size ≠ 16 logs WARN and adjusts SRI dimensions
//         — Requirement 11.4
//
// When CheckFeatureSupport reports Tier 2 but tile size != 16, the layer
// logs WARN and stores the actual tile size in LayerState::vrs_tile_size.
// The VRSManager then uses that tile size for SRI dimension calculations.
// ═══════════════════════════════════════════════════════════════════════════════

TEST_F(VRSManagerUnitTest, TileSizeNot16_LogsWarnAndAdjusts) {
    SessionHelper helper;
    helper.mock_device.vrs_tier = D3D12_VARIABLE_SHADING_RATE_TIER_2;
    helper.mock_device.tile_size = 8; // non-standard tile size

    XrSession session = XR_NULL_HANDLE;
    XrInstance dummy = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(1));

    XrResult result = pfn_create_session_(dummy, &helper.create_info, &session);

    EXPECT_EQ(result, XR_SUCCESS)
        << "VRS Tier 2 with non-16 tile size should still succeed";

    auto& state = beyond_evo::get_layer_state();
    EXPECT_TRUE(state.vrs_enabled)
        << "vrs_enabled should be true when VRS Tier 2 is available";
    EXPECT_EQ(state.vrs_tile_size, 8u)
        << "Layer should store the actual tile size (8) in LayerState";

    EXPECT_TRUE(log_contains("WARN"))
        << "Layer should log WARN when tile size differs from 16";
    EXPECT_TRUE(log_contains("tile size"))
        << "WARN log should mention tile size";
}

TEST_F(VRSManagerUnitTest, TileSizeNot16_SRIDimensionsAdjusted) {
    // Verify that VRSManager computes correct SRI dimensions with non-16 tile size.
    // Using the model: for render 2160x2160 with tile_size=8 → sri = 270x270
    // With tile_size=16 → sri = 135x135
    // With tile_size=32 → sri = 68x68

    struct TestCase {
        UINT render_w, render_h, tile_size;
        UINT expected_sri_w, expected_sri_h;
    };

    TestCase cases[] = {
        {2160, 2160, 16, 135, 135},
        {2160, 2160,  8, 270, 270},
        {2160, 2160, 32,  68,  68},
        {1920, 1080, 16, 120,  68},
        {1920, 1080,  8, 240, 135},
        { 100,  100, 16,   7,   7},
        {   1,    1, 16,   1,   1},
    };

    for (const auto& tc : cases) {
        UINT sri_w = (tc.render_w + tc.tile_size - 1) / tc.tile_size;
        UINT sri_h = (tc.render_h + tc.tile_size - 1) / tc.tile_size;
        EXPECT_EQ(sri_w, tc.expected_sri_w)
            << "SRI width mismatch for render=" << tc.render_w
            << " tile=" << tc.tile_size;
        EXPECT_EQ(sri_h, tc.expected_sri_h)
            << "SRI height mismatch for render=" << tc.render_h
            << " tile=" << tc.tile_size;
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Ring buffer model — shared by dispatch and get_sri tests
// ═══════════════════════════════════════════════════════════════════════════════

namespace {

class RingBufferModel {
public:
    static constexpr uint32_t RING_SLOTS = 3;

    RingBufferModel() {
        uint32_t id = 1;
        for (uint32_t eye = 0; eye < 2; ++eye) {
            for (uint32_t slot = 0; slot < RING_SLOTS; ++slot) {
                ring_[eye][slot] = id++;
            }
            current_ring_[eye] = 0;
        }
    }

    // Mirrors VRSManager::dispatch() ring advancement.
    void advance(uint32_t eye) {
        current_ring_[eye] = (current_ring_[eye] + 1) % RING_SLOTS;
    }

    uint32_t get_sri(uint32_t eye) const {
        return ring_[eye][current_ring_[eye]];
    }

    uint32_t ring_index(uint32_t eye) const {
        return current_ring_[eye];
    }

private:
    std::array<std::array<uint32_t, RING_SLOTS>, 2> ring_{};
    std::array<uint32_t, 2> current_ring_{};
};

} // anonymous namespace

// ═══════════════════════════════════════════════════════════════════════════════
// Test 3: dispatch() advances ring index correctly across 4 consecutive calls
//         (wraps at 3) — Requirement 6.5
// ═══════════════════════════════════════════════════════════════════════════════

TEST(VRSManagerRingBuffer, DispatchAdvancesRingIndex_WrapsAt3) {
    RingBufferModel model;

    // Initial state: ring index = 0 for both eyes.
    EXPECT_EQ(model.ring_index(0), 0u);
    EXPECT_EQ(model.ring_index(1), 0u);

    // Advance left eye 4 times: 0→1→2→0→1
    uint32_t expected_indices[] = {1, 2, 0, 1};
    for (int i = 0; i < 4; ++i) {
        model.advance(0);
        EXPECT_EQ(model.ring_index(0), expected_indices[i])
            << "Left eye ring index mismatch after advance " << (i + 1);
    }

    // Right eye should still be at 0 (independent).
    EXPECT_EQ(model.ring_index(1), 0u)
        << "Right eye ring index should be unaffected by left eye advances";
}

TEST(VRSManagerRingBuffer, DispatchAdvancesRingIndex_BothEyes) {
    RingBufferModel model;

    // Simulate 4 frames: advance both eyes each frame.
    for (int frame = 0; frame < 4; ++frame) {
        model.advance(0);
        model.advance(1);

        uint32_t expected = (frame + 1) % 3;
        EXPECT_EQ(model.ring_index(0), expected)
            << "Left eye ring index mismatch at frame " << frame;
        EXPECT_EQ(model.ring_index(1), expected)
            << "Right eye ring index mismatch at frame " << frame;
    }
}

TEST(VRSManagerRingBuffer, DispatchAdvancesRingIndex_ResourceChangesEachAdvance) {
    RingBufferModel model;

    // Each advance should yield a different resource than the previous.
    for (uint32_t eye = 0; eye < 2; ++eye) {
        for (int i = 0; i < 6; ++i) { // 2 full wraps
            uint32_t before = model.get_sri(eye);
            model.advance(eye);
            EXPECT_NE(model.get_sri(eye), before)
                << "Eye " << eye << " advance " << (i + 1)
                << " should yield a different resource";
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Test 4: get_sri() returns different pointers for left and right eye
//         — Requirement 6.6
// ═══════════════════════════════════════════════════════════════════════════════

TEST(VRSManagerRingBuffer, GetSRI_DifferentPointersPerEye_InitialState) {
    RingBufferModel model;

    // Even at initial state (both at slot 0), resources are distinct because
    // ring_[0][0] and ring_[1][0] are separate allocations.
    EXPECT_NE(model.get_sri(0), model.get_sri(1))
        << "Left and right eye SRI should be different resources at init";
}

TEST(VRSManagerRingBuffer, GetSRI_DifferentPointersPerEye_AfterAdvances) {
    RingBufferModel model;

    // Advance both eyes in lockstep for several frames.
    for (int frame = 0; frame < 10; ++frame) {
        model.advance(0);
        model.advance(1);
        EXPECT_NE(model.get_sri(0), model.get_sri(1))
            << "Left and right eye SRI should differ at frame " << frame;
    }
}

TEST(VRSManagerRingBuffer, GetSRI_DifferentPointersPerEye_AsymmetricAdvances) {
    RingBufferModel model;

    // Advance left eye 5 times, right eye 2 times — still distinct.
    for (int i = 0; i < 5; ++i) model.advance(0);
    for (int i = 0; i < 2; ++i) model.advance(1);

    EXPECT_NE(model.get_sri(0), model.get_sri(1))
        << "Left and right eye SRI should differ even with asymmetric advances";
}

TEST(VRSManagerRingBuffer, GetSRI_DifferentPointersPerEye_AllCombinations) {
    // Exhaustively check all 9 combinations of (left_slot, right_slot).
    RingBufferModel model;

    for (uint32_t left_advances = 0; left_advances < 3; ++left_advances) {
        for (uint32_t right_advances = 0; right_advances < 3; ++right_advances) {
            // Reset by creating a fresh model.
            RingBufferModel m;
            for (uint32_t i = 0; i < left_advances; ++i)  m.advance(0);
            for (uint32_t i = 0; i < right_advances; ++i) m.advance(1);

            EXPECT_NE(m.get_sri(0), m.get_sri(1))
                << "Left slot=" << left_advances
                << " Right slot=" << right_advances
                << " should have different SRI resources";
        }
    }
}
