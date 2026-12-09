#include <metal_stdlib>
using namespace metal;

struct PlaneParams {
    int u_in_w;
    int u_in_h;
    int u_out_w;
    int u_out_h;
};

static inline float3 apply_level(float3 c, uint lv)
{
    if (lv == 1u) return c * 0.5f;
    if (lv == 2u) return 0.5f + 0.5f * c;
    return c;
}

static inline float4 sample_plane(
    uint layer, int2 tc,
    texture2d<float, access::read> u_plane_b,
    texture2d<float, access::read> u_plane_a)
{
    return (layer == 1u) ? u_plane_b.read(uint2(tc)) : u_plane_a.read(uint2(tc));
}

fragment float4 main0(
    float4 sv_pos [[position]],
    constant PlaneParams& u [[buffer(0)]],
    texture2d<float, access::sample> u_base    [[texture(0)]],
    sampler                          u_base_smp [[sampler(0)]],
    texture2d<uint,  access::read>   u_map     [[texture(1)]],
    texture2d<float, access::read>   u_plane_b [[texture(2)]],
    texture2d<float, access::read>   u_plane_a [[texture(3)]])
{
    int2 op = int2(sv_pos.xy);
    float2 uv = (float2(op) + 0.5f) / float2(u.u_out_w, u.u_out_h);
    float4 col = u_base.sample(u_base_smp, uv);
    col.a = 1.0f;

    int2 np = op >> 2;
    int2 sub = op & 3;
    uint4 m = u_map.read(uint2(np));
    uint layer = m.z & 3u;
    uint lv = (m.z >> 2) & 3u;

    if (layer == 1u || layer == 2u) {
        int2 tc = int2(int(m.x) * 4 + sub.x, int(m.y) * 4 + sub.y);
        float4 hd = sample_plane(layer, tc, u_plane_b, u_plane_a);
        float3 rgb = apply_level(hd.rgb, lv);
        float a = hd.a;

        uint lr = (np.x + 1 < u.u_in_w) ? (u_map.read(uint2(np.x + 1, np.y)).z & 3u) : 0u;
        uint ll = (np.x > 0)            ? (u_map.read(uint2(np.x - 1, np.y)).z & 3u) : layer;
        uint lu = (np.y + 1 < u.u_in_h) ? (u_map.read(uint2(np.x, np.y + 1)).z & 3u) : 0u;
        uint ld = (np.y > 0)            ? (u_map.read(uint2(np.x, np.y - 1)).z & 3u) : layer;
        int ndiff = int(lr != layer) + int(ll != layer) + int(lu != layer) + int(ld != layer);
        if (ndiff >= 3) {
            uint other = 3u - layer;
            int2 d = (lr == other) ? int2(1, 0)
                   : (ll == other) ? int2(-1, 0)
                   : (lu == other) ? int2(0, 1)
                   : (ld == other) ? int2(0, -1) : int2(0, 0);
            if (d.x != 0 || d.y != 0) {
                uint4 mh = u_map.read(uint2(np + d));
                int2 tc2 = int2(int(mh.x) * 4 + sub.x, int(mh.y) * 4 + sub.y);
                float4 hd2 = sample_plane(other, tc2, u_plane_b, u_plane_a);
                float3 rgb2 = apply_level(hd2.rgb, (mh.z >> 2) & 3u);
                rgb = (a > 0.01f && hd2.a > 0.01f) ? 0.5f * (rgb + rgb2) : (a > 0.01f ? rgb : rgb2);
                a = max(a, hd2.a);
            } else {
                a = 0.0f;
            }
        }
        if (a > 0.01f)
            col.rgb = mix(col.rgb, rgb, a);
    }
    return col;
}
