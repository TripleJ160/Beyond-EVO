// Heatmap_Overlay.hlsl — BEYOND-EVO heatmap debug overlay
// Requirements: 6.2, 6.3, 6.4
//
// Reads the SRI (DXGI_FORMAT_R8_UINT) and writes a colour-coded overlay
// into a DXGI_FORMAT_R8G8B8A8_UNORM texture for visual debugging.
//   0x00 (1x1) → green  (0, 255, 0, 128)
//   0x55 (2x2) → yellow (255, 255, 0, 128)
//   0xAA (4x4) → red    (255, 0, 0, 128)

cbuffer HeatmapCB : register(b0)
{
    uint2 sri_dims;  // (sri_width, sri_height)
    uint2 _pad;      // 16-byte alignment
};

Texture2D<uint>          SRIInput     : register(t0);
RWTexture2D<unorm float4> HeatmapOut  : register(u0);

static const float4 COLOR_GREEN  = float4(0.0f, 1.0f, 0.0f, 0.5f);  // 1x1
static const float4 COLOR_YELLOW = float4(1.0f, 1.0f, 0.0f, 0.5f);  // 2x2
static const float4 COLOR_RED    = float4(1.0f, 0.0f, 0.0f, 0.5f);  // 4x4

[numthreads(8, 8, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID)
{
    // Bounds check — same pattern as Foveation_Shader
    if (DTid.x >= sri_dims.x || DTid.y >= sri_dims.y)
        return;

    uint rate = SRIInput.Load(int3(DTid.xy, 0));

    float4 color;
    if (rate == 0x00)
        color = COLOR_GREEN;
    else if (rate == 0x55)
        color = COLOR_YELLOW;
    else
        color = COLOR_RED;

    HeatmapOut[DTid.xy] = color;
}
