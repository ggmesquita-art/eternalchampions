#include <metal_stdlib>
using namespace metal;

struct UpscaleParams {
    int   u_in_w;
    int   u_in_h;
    int   u_scale;
    float u_intensity;
};

static inline float pick_comp(float4 v, int c) {
    if (c == 0) return v.x;
    if (c == 1) return v.y;
    if (c == 2) return v.z;
    return v.w;
}

kernel void main0(
    constant UpscaleParams& u [[buffer(0)]],
    texture2d<float, access::read>  u_in   [[texture(0)]],
    texture2d<float, access::read>  u_tail [[texture(1)]],
    texture2d<float, access::write> u_out  [[texture(2)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    int out_w = u.u_in_w * u.u_scale;
    int out_h = u.u_in_h * u.u_scale;
    if (ox >= out_w || oy >= out_h) return;

    int2 op = int2(ox, oy);
    float2 src = (float2(op) + 0.5f) / (float)u.u_scale - 0.5f;
    float2 sc = clamp(src, float2(0.0f), float2((float)(u.u_in_w - 1), (float)(u.u_in_h - 1)));
    int2 p0 = int2(floor(sc));
    int2 p1 = min(p0 + int2(1, 1), int2(u.u_in_w - 1, u.u_in_h - 1));
    float2 f = sc - float2(p0);

    float4 c00 = u_in.read(uint2(p0.x, p0.y));
    float4 c10 = u_in.read(uint2(p1.x, p0.y));
    float4 c01 = u_in.read(uint2(p0.x, p1.y));
    float4 c11 = u_in.read(uint2(p1.x, p1.y));
    float4 base = mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);

    int2 lp = op / u.u_scale;
    int sx = op.x - lp.x * u.u_scale;
    int sy = op.y - lp.y * u.u_scale;
    int s2 = u.u_scale * u.u_scale;
    int sub = sy * u.u_scale + sx;

    int c0 = 0 * s2 + sub;
    int c1 = 1 * s2 + sub;
    int c2 = 2 * s2 + sub;
    int c3 = 3 * s2 + sub;

    float4 t0 = u_tail.read(uint2(lp.x, (c0 >> 2) * u.u_in_h + lp.y));
    float4 t1 = u_tail.read(uint2(lp.x, (c1 >> 2) * u.u_in_h + lp.y));
    float4 t2 = u_tail.read(uint2(lp.x, (c2 >> 2) * u.u_in_h + lp.y));
    float4 t3 = u_tail.read(uint2(lp.x, (c3 >> 2) * u.u_in_h + lp.y));

    float4 delta = float4(
        pick_comp(t0, c0 & 3),
        pick_comp(t1, c1 & 3),
        pick_comp(t2, c2 & 3),
        pick_comp(t3, c3 & 3)
    );
    u_out.write(saturate(base + delta * u.u_intensity), uint2(ox, oy));
}
