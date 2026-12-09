#include <metal_stdlib>
using namespace metal;

struct SprVSParams {
    float4 u_rect;
    float2 u_out_size;
    int2   u_spr_size;
    int    u_hflip;
    int    _pad0;
    int    _pad1;
    int    _pad2;
};

struct VSOut {
    float4 pos  [[position]];
    float2 v_px;
};

vertex VSOut main0(
    uint vid [[vertex_id]],
    constant SprVSParams& u [[buffer(0)]])
{
    const float2 k[4] = {
        float2(0.0f, 0.0f),
        float2(1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(1.0f, 1.0f)
    };
    float2 c = k[vid];
    float2 pos = u.u_rect.xy + c * u.u_rect.zw;
    float2 ndc = float2((pos.x / u.u_out_size.x) * 2.0f - 1.0f,
                        1.0f - (pos.y / u.u_out_size.y) * 2.0f);
    VSOut o;
    o.pos = float4(ndc, 0.0f, 1.0f);
    float2 uv = float2(u.u_hflip != 0 ? (1.0f - c.x) : c.x, c.y);
    o.v_px = uv * float2(u.u_spr_size);
    return o;
}
