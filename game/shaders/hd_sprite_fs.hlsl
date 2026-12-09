#ifdef __spirv__
[[vk::binding(0, 2)]]
#endif
Texture2D<float4> u_tex : register(t0, space2);
#ifdef __spirv__
[[vk::binding(1, 2)]]
#endif
Texture2D<uint4>  u_map : register(t1, space2);

#ifdef __spirv__
[[vk::binding(0, 3)]]
#endif
cbuffer SprFSParams : register(b0, space3) {
    int2 u_spr_size;
    int  u_link;
    int  _pad0;
};

float4 main(float4 sv_pos : SV_Position, float2 v_px : TEXCOORD0) : SV_Target0
{
    int2 op = int2(sv_pos.xy);
    uint4 m = u_map.Load(int3(op >> 2, 0));
    uint owner = m.a & 0xFFu;
    if (owner != uint(u_link))
        discard;
    int2 sp = clamp(int2(floor(v_px)), int2(0, 0), u_spr_size - int2(1, 1));
    float4 c = u_tex.Load(int3(sp, 0));
    if (c.a <= 0.01)
        discard;
    uint lv = (m.a >> 8) & 3u;
    if (lv == 1u) c.rgb *= 0.5;
    else if (lv == 2u) c.rgb = 0.5 + 0.5 * c.rgb;
    return c;
}
