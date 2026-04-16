// Foveation_Shader.hlsl — BEYOND-EVO foveated VRS shading rate image generator
// Requirements: 6.2, 6.3, 6.4
//
// Writes D3D12 VRS shading rate codes into a DXGI_FORMAT_R8_UINT SRI texture.
// Dispatched as ceil(sri_width/8) x ceil(sri_height/8) thread groups.

cbuffer FoveationCB : register(b0)
{
    float2 gaze_uv;        // normalised gaze position [0,1]x[0,1]
    float  foveal_radius;  // inner zone boundary (UV space)
    float  mid_radius;     // outer zone boundary (UV space)
    uint2  sri_dims;       // (sri_width, sri_height)
    uint   debug_mode;     // 0=normal, 1=checkerboard, 2=heatmap
    float  _pad;           // 32-byte alignment
};

RWTexture2D<uint> ShadingRateImage : register(u0);

// D3D12 VRS rate encoding (D3D12_SHADING_RATE)
static const uint RATE_1X1 = 0x00;  // D3D12_SHADING_RATE_1X1
static const uint RATE_2X2 = 0x55;  // D3D12_SHADING_RATE_2X2
static const uint RATE_4X4 = 0xAA;  // D3D12_SHADING_RATE_4X4

[numthreads(8, 8, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID)
{
    // Critical bounds check — prevents TDR on RTX 5090
    if (DTid.x >= sri_dims.x || DTid.y >= sri_dims.y)
        return;

    // ── Debug checkerboard mode ──────────────────────────────────────────────
    if (debug_mode == 1)
    {
        ShadingRateImage[DTid.xy] = ((DTid.x + DTid.y) % 2 == 0) ? RATE_1X1 : RATE_4X4;
        return;
    }

    // ── Compute tile center in UV space ──────────────────────────────────────
    float2 tile_center;
    tile_center.x = (float(DTid.x) + 0.5f) / float(sri_dims.x);
    tile_center.y = (float(DTid.y) + 0.5f) / float(sri_dims.y);

    // Euclidean distance from tile center to gaze point
    float2 delta = tile_center - gaze_uv;
    float  dist  = sqrt(dot(delta, delta));

    // ── Smooth foveal falloff (mimics human peripheral vision) ───────────────
    // t_inner blends 1x1 -> 2x2 over a 40% transition band centered on foveal_radius
    float t_inner = smoothstep(foveal_radius * 0.8f, foveal_radius * 1.2f, dist);
    // t_outer blends 2x2 -> 4x4 over a 30% transition band centered on mid_radius
    float t_outer = smoothstep(mid_radius * 0.85f, mid_radius * 1.15f, dist);

    // Continuous rate value: lerp between discrete VRS codes
    float rate_f = lerp(float(RATE_1X1), lerp(float(RATE_2X2), float(RATE_4X4), t_outer), t_inner);

    // Quantise to nearest valid VRS rate
    uint rate;
    if (rate_f < 0x2B)
        rate = RATE_1X1;
    else if (rate_f < 0x80)
        rate = RATE_2X2;
    else
        rate = RATE_4X4;

    // debug_mode == 2 (heatmap): same falloff logic, companion Heatmap_Overlay.hlsl
    // reads the SRI separately to produce the colour overlay.

    ShadingRateImage[DTid.xy] = rate;
}
