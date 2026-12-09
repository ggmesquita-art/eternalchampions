#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(0, 0)]]
#endif
Texture2D<float4> u_prev : register(t0, space0);
#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(0, 0)]]
#endif
SamplerState s_prev : register(s0, space0);

#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(1, 0)]]
#endif
Texture2D<float4> u_curr : register(t1, space0);
#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(1, 0)]]
#endif
SamplerState s_curr : register(s1, space0);

#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(2, 0)]]
#endif
Texture2D<float4> u_flow_fwd : register(t2, space0);
#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(2, 0)]]
#endif
SamplerState s_flow_fwd : register(s2, space0);

#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(3, 0)]]
#endif
Texture2D<float4> u_flow_bwd : register(t3, space0);
#ifdef __spirv__
[[vk::combinedImageSampler]] [[vk::binding(3, 0)]]
#endif
SamplerState s_flow_bwd : register(s3, space0);

#ifdef __spirv__
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer WarpParams : register(b0, space2) {
    int   u_out_w;
    int   u_out_h;
    int   u_l0_w;
    int   u_l0_h;
    float u_phase;
    float u_hud_top;
    float u_is_arena;
    float _pad0;
};

float rgb_diff(float3 a, float3 b) {
    float3 d = abs(a - b);
    return max(d.r, max(d.g, d.b));
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    if (ox >= u_out_w || oy >= u_out_h) return;

    float t = clamp(u_phase, 0.0, 1.0);
    float2 uv = (float2((float)ox, (float)oy) + 0.5) / float2((float)u_out_w, (float)u_out_h);

    float4 prev0 = u_prev.SampleLevel(s_prev, uv, 0.0);
    float4 curr0 = u_curr.SampleLevel(s_curr, uv, 0.0);
    float err0 = rgb_diff(prev0.rgb, curr0.rgb);

    if (u_is_arena > 0.5 && uv.y < u_hud_top && err0 < 0.05) {
        u_out[uint2(ox, oy)] = curr0;
        return;
    }

    float2 l0_scale = float2((float)u_l0_w, (float)u_l0_h);
    float2 fwd_l0 = u_flow_fwd.SampleLevel(s_flow_fwd, uv, 0.0).xy;
    float2 bwd_l0 = u_flow_bwd.SampleLevel(s_flow_bwd, uv, 0.0).xy;
    float2 v1_uv = fwd_l0 / l0_scale;
    float2 vb_uv = bwd_l0 / l0_scale;

    float4 p1 = u_prev.SampleLevel(s_prev, uv - v1_uv * t,         0.0);
    float4 c1 = u_curr.SampleLevel(s_curr, uv + v1_uv * (1.0 - t), 0.0);
    float err1 = rgb_diff(p1.rgb, c1.rgb);

    float4 p2 = u_prev.SampleLevel(s_prev, uv + vb_uv * t,         0.0);
    float4 c2 = u_curr.SampleLevel(s_curr, uv - vb_uv * (1.0 - t), 0.0);
    float err2 = rgb_diff(p2.rgb, c2.rgb);

    bool pick1 = (err1 <= err2);
    float2 v_best_l0 = pick1 ? fwd_l0 : -bwd_l0;
    float2 v_best_uv = pick1 ? v1_uv  : -vb_uv;
    float4 sp        = pick1 ? p1     : p2;
    float4 sc        = pick1 ? c1     : c2;
    float  best_err  = pick1 ? err1   : err2;

    if (err0 < 0.015 && length(v_best_l0) < 0.35) {
        u_out[uint2(ox, oy)] = float4(lerp(prev0.rgb, curr0.rgb, t), 1.0);
        return;
    }

    float2 bwd_at_c = u_flow_bwd.SampleLevel(s_flow_bwd, uv + v_best_uv * (1.0 - t), 0.0).xy;
    float  fb_err   = length(v_best_l0 + bwd_at_c);

    float3 out_rgb;
    if (best_err < 0.16 && fb_err < 2.0) {
        out_rgb = lerp(sp.rgb, sc.rgb, t);
    } else if (err0 <= best_err * 1.15) {
        out_rgb = (t < 0.5) ? prev0.rgb : curr0.rgb;
    } else {
        out_rgb = (t < 0.5) ? sp.rgb : sc.rgb;
    }

    u_out[uint2(ox, oy)] = float4(saturate(out_rgb), 1.0);
}
