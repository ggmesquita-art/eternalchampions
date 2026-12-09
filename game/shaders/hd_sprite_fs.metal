#include <metal_stdlib>
using namespace metal;

struct SprFSParams {
    int2 u_spr_size;
    int  u_link;
    int  _pad0;
};

struct VSOut {
    float4 pos [[position]];
    float2 v_px;
};

fragment float4 main0(
    VSOut in [[stage_in]],
    constant SprFSParams& u [[buffer(0)]],
    texture2d<float, access::read> u_tex [[texture(0)]],
    texture2d<uint,  access::read> u_map [[texture(1)]])
{
    int2 op = int2(in.pos.xy);
    uint4 m = u_map.read(uint2(op >> 2));
    uint owner = m.w & 0xFFu;
    if (owner != uint(u.u_link))
        discard_fragment();
    int2 sp = clamp(int2(floor(in.v_px)), int2(0, 0), u.u_spr_size - int2(1, 1));
    float4 c = u_tex.read(uint2(sp));
    if (c.a <= 0.01f)
        discard_fragment();
    uint lv = (m.w >> 8) & 3u;
    if (lv == 1u) c.rgb *= 0.5f;
    else if (lv == 2u) c.rgb = 0.5f + 0.5f * c.rgb;
    return c;
}
