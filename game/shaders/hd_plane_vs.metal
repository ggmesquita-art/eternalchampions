#include <metal_stdlib>
using namespace metal;

struct VSOut {
    float4 pos [[position]];
};

vertex VSOut main0(uint vid [[vertex_id]])
{
    VSOut o;
    float2 p = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(p.x * 2.0f - 1.0f, 1.0f - p.y * 2.0f, 0.0f, 1.0f);
    return o;
}
