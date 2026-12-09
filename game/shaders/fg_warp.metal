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

static inline float rgb_diff(float3 a, float3 b) {
    float3 d = abs(a - b);
    return max(d.x, max(d.y, d.z));
}

kernel void main0(
    constant WarpParams& p [[buffer(0)]],
    texture2d<float, access::sample> u_prev     [[texture(0)]],
    texture2d<float, access::sample> u_curr     [[texture(1)]],
    texture2d<float, access::sample> u_flow_fwd [[texture(2)]],
    texture2d<float, access::sample> u_flow_bwd [[texture(3)]],
    sampler s_prev     [[sampler(0)]],
    sampler s_curr     [[sampler(1)]],
    sampler s_flow_fwd [[sampler(2)]],
    sampler s_flow_bwd [[sampler(3)]],
    texture2d<float, access::write>  u_out      [[texture(4)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    if (ox >= p.u_out_w || oy >= p.u_out_h) return;

    float t = clamp(p.u_phase, 0.0f, 1.0f);
    float2 uv = (float2((float)ox, (float)oy) + 0.5f) / float2((float)p.u_out_w, (float)p.u_out_h);

    float4 prev0 = u_prev.sample(s_prev, uv, level(0.0f));
    float4 curr0 = u_curr.sample(s_curr, uv, level(0.0f));
    float err0 = rgb_diff(prev0.xyz, curr0.xyz);

    if (p.u_is_arena > 0.5f && uv.y < p.u_hud_top && err0 < 0.05f) {
        u_out.write(curr0, uint2(ox, oy));
        return;
    }

    float2 l0_scale = float2((float)p.u_l0_w, (float)p.u_l0_h);
    float2 fwd_l0 = u_flow_fwd.sample(s_flow_fwd, uv, level(0.0f)).xy;
    float2 bwd_l0 = u_flow_bwd.sample(s_flow_bwd, uv, level(0.0f)).xy;
    float2 v1_uv = fwd_l0 / l0_scale;
    float2 vb_uv = bwd_l0 / l0_scale;

    float4 p1 = u_prev.sample(s_prev, uv - v1_uv * t,          level(0.0f));
    float4 c1 = u_curr.sample(s_curr, uv + v1_uv * (1.0f - t), level(0.0f));
    float err1 = rgb_diff(p1.xyz, c1.xyz);

    float4 p2 = u_prev.sample(s_prev, uv + vb_uv * t,          level(0.0f));
    float4 c2 = u_curr.sample(s_curr, uv - vb_uv * (1.0f - t), level(0.0f));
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

    float2 bwd_at_c = u_flow_bwd.sample(s_flow_bwd, uv + v_best_uv * (1.0f - t), level(0.0f)).xy;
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
