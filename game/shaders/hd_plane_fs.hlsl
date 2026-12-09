#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
#endif
Texture2D<float4> u_base     : register(t0, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(0, 2)]]
#endif
SamplerState      u_base_smp : register(s0, space2);
#ifdef __spirv__
[[vk::binding(1, 2)]]
#endif
Texture2D<uint4>  u_map      : register(t1, space2);
#ifdef __spirv__
[[vk::binding(2, 2)]]
#endif
Texture2D<float4> u_plane_b  : register(t2, space2);
#ifdef __spirv__
[[vk::binding(3, 2)]]
#endif
Texture2D<float4> u_plane_a  : register(t3, space2);

#ifdef __spirv__
[[vk::binding(0, 3)]]
#endif
cbuffer PlaneParams : register(b0, space3) {
    int u_in_w;
    int u_in_h;
    int u_out_w;
    int u_out_h;
};

float3 apply_level(float3 c, uint lv)
{
    if (lv == 1u) return c * 0.5;
    if (lv == 2u) return 0.5 + 0.5 * c;
    return c;
}

float4 sample_plane(uint layer, int2 tc)
{
    return (layer == 1u) ? u_plane_b.Load(int3(tc, 0)) : u_plane_a.Load(int3(tc, 0));
}

float4 main(float4 sv_pos : SV_Position) : SV_Target0
{
    int2 op = int2(sv_pos.xy);
    float2 uv = (float2(op) + 0.5) / float2(u_out_w, u_out_h);
    float4 col = u_base.Sample(u_base_smp, uv);
    col.a = 1.0;

    int2 np = op >> 2;
    int2 sub = op & 3;
    uint4 m = u_map.Load(int3(np, 0));
    uint layer = m.b & 3u;
    uint lv = (m.b >> 2) & 3u;

    if (layer == 1u || layer == 2u) {
        int2 tc = int2(int(m.r) * 4 + sub.x, int(m.g) * 4 + sub.y);
        float4 hd = sample_plane(layer, tc);
        float3 rgb = apply_level(hd.rgb, lv);
        float a = hd.a;

        uint lr = (np.x + 1 < u_in_w) ? (u_map.Load(int3(np.x + 1, np.y, 0)).b & 3u) : 0u;
        uint ll = (np.x > 0)          ? (u_map.Load(int3(np.x - 1, np.y, 0)).b & 3u) : layer;
        uint lu = (np.y + 1 < u_in_h) ? (u_map.Load(int3(np.x, np.y + 1, 0)).b & 3u) : 0u;
        uint ld = (np.y > 0)          ? (u_map.Load(int3(np.x, np.y - 1, 0)).b & 3u) : layer;
        int ndiff = int(lr != layer) + int(ll != layer) + int(lu != layer) + int(ld != layer);
        if (ndiff >= 3) {
            uint other = 3u - layer;
            int2 d = (lr == other) ? int2(1, 0)
                   : (ll == other) ? int2(-1, 0)
                   : (lu == other) ? int2(0, 1)
                   : (ld == other) ? int2(0, -1) : int2(0, 0);
            if (d.x != 0 || d.y != 0) {
                uint4 mh = u_map.Load(int3(np + d, 0));
                int2 tc2 = int2(int(mh.r) * 4 + sub.x, int(mh.g) * 4 + sub.y);
                float4 hd2 = sample_plane(other, tc2);
                float3 rgb2 = apply_level(hd2.rgb, (mh.b >> 2) & 3u);
                rgb = (a > 0.01 && hd2.a > 0.01) ? 0.5 * (rgb + rgb2) : (a > 0.01 ? rgb : rgb2);
                a = max(a, hd2.a);
            } else {
                a = 0.0;
            }
        }
        if (a > 0.01)
            col.rgb = lerp(col.rgb, rgb, a);
    }
    return col;
}
