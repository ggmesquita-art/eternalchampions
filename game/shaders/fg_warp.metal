#include <metal_stdlib>
using namespace metal;

struct WarpParams {
    int   u_out_w;
    int   u_out_h;
    int   u_l0_w;
    int   u_l0_h;
    float u_phase;
    float u_hud_top;
    float u_is_arena;
    float _pad0;
};

static inline float4 sample_bilerp(
    texture2d<float, access::read> tex, float2 uv, int w, int h)
{
    float2 sc = clamp(uv * float2((float)w, (float)h) - 0.5f,
                      float2(0.0f), float2((float)(w - 1), (float)(h - 1)));
    int2 p0 = int2(floor(sc));
    int2 p1 = min(p0 + int2(1, 1), int2(w - 1, h - 1));
    float2 f = sc - float2(p0);
    float4 c00 = tex.read(uint2(p0.x, p0.y));
    float4 c10 = tex.read(uint2(p1.x, p0.y));
    float4 c01 = tex.read(uint2(p0.x, p1.y));
    float4 c11 = tex.read(uint2(p1.x, p1.y));
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
}

static inline float rgb_diff(float3 a, float3 b) {
    float3 d = abs(a - b);
    return max(d.x, max(d.y, d.z));
}

kernel void main0(
    constant WarpParams& p [[buffer(0)]],
    texture2d<float, access::read>  u_prev     [[texture(0)]],
    texture2d<float, access::read>  u_curr     [[texture(1)]],
    texture2d<float, access::read>  u_flow_fwd [[texture(2)]],
    texture2d<float, access::read>  u_flow_bwd [[texture(3)]],
    texture2d<float, access::write> u_out      [[texture(4)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    if (ox >= p.u_out_w || oy >= p.u_out_h) return;

    float t = clamp(p.u_phase, 0.0f, 1.0f);
    float2 uv = (float2((float)ox, (float)oy) + 0.5f) / float2((float)p.u_out_w, (float)p.u_out_h);

    float4 prev0 = u_prev.read(uint2(ox, oy));
    float4 curr0 = u_curr.read(uint2(ox, oy));
    float err0 = rgb_diff(prev0.xyz, curr0.xyz);

    if (p.u_is_arena > 0.5f && uv.y < p.u_hud_top && err0 < 0.05f) {
        u_out.write(curr0, uint2(ox, oy));
        return;
    }

    float2 l0_scale = float2((float)p.u_l0_w, (float)p.u_l0_h);
    float2 fwd_l0 = sample_bilerp(u_flow_fwd, uv, p.u_l0_w, p.u_l0_h).xy;
    float2 bwd_l0 = sample_bilerp(u_flow_bwd, uv, p.u_l0_w, p.u_l0_h).xy;
    float2 v1_uv = fwd_l0 / l0_scale;
    float2 vb_uv = bwd_l0 / l0_scale;

    float4 p1 = sample_bilerp(u_prev, uv - v1_uv * t,          p.u_out_w, p.u_out_h);
    float4 c1 = sample_bilerp(u_curr, uv + v1_uv * (1.0f - t), p.u_out_w, p.u_out_h);
    float err1 = rgb_diff(p1.xyz, c1.xyz);

    float4 p2 = sample_bilerp(u_prev, uv + vb_uv * t,          p.u_out_w, p.u_out_h);
    float4 c2 = sample_bilerp(u_curr, uv - vb_uv * (1.0f - t), p.u_out_w, p.u_out_h);
    float err2 = rgb_diff(p2.xyz, c2.xyz);

    bool pick1 = (err1 <= err2);
    float2 v_best_l0 = pick1 ? fwd_l0 : -bwd_l0;
    float2 v_best_uv = pick1 ? v1_uv  : -vb_uv;
    float4 sp        = pick1 ? p1     : p2;
    float4 sc        = pick1 ? c1     : c2;
    float  best_err  = pick1 ? err1   : err2;

    if (err0 < 0.015f && length(v_best_l0) < 0.35f) {
        u_out.write(float4(mix(prev0.xyz, curr0.xyz, t), 1.0f), uint2(ox, oy));
        return;
    }

    float2 bwd_at_c = sample_bilerp(u_flow_bwd, uv + v_best_uv * (1.0f - t), p.u_l0_w, p.u_l0_h).xy;
    float  fb_err   = length(v_best_l0 + bwd_at_c);

    float3 out_rgb;
    if (best_err < 0.16f && fb_err < 2.0f) {
        out_rgb = mix(sp.xyz, sc.xyz, t);
    } else if (err0 <= best_err * 1.15f) {
        out_rgb = (t < 0.5f) ? prev0.xyz : curr0.xyz;
    } else {
        out_rgb = (t < 0.5f) ? sp.xyz : sc.xyz;
    }

    u_out.write(float4(saturate(out_rgb), 1.0f), uint2(ox, oy));
}
