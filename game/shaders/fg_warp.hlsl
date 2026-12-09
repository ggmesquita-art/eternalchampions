Texture2D<float4> u_prev     : register(t0, space0);
Texture2D<float4> u_curr     : register(t1, space0);
Texture2D<float4> u_flow_fwd : register(t2, space0);
Texture2D<float4> u_flow_bwd : register(t3, space0);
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

float4 sample_bilerp(Texture2D<float4> tex, float2 uv, int w, int h) {
    float2 sc = clamp(uv * float2((float)w, (float)h) - 0.5,
                      float2(0.0, 0.0), float2((float)(w - 1), (float)(h - 1)));
    int2 p0 = int2(floor(sc));
    int2 p1 = min(p0 + int2(1, 1), int2(w - 1, h - 1));
    float2 f = sc - float2(p0);
    float4 c00 = tex.Load(int3(p0.x, p0.y, 0));
    float4 c10 = tex.Load(int3(p1.x, p0.y, 0));
    float4 c01 = tex.Load(int3(p0.x, p1.y, 0));
    float4 c11 = tex.Load(int3(p1.x, p1.y, 0));
    return lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
}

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

    float4 prev0 = u_prev.Load(int3(ox, oy, 0));
    float4 curr0 = u_curr.Load(int3(ox, oy, 0));
    float err0 = rgb_diff(prev0.rgb, curr0.rgb);

    if (u_is_arena > 0.5 && uv.y < u_hud_top && err0 < 0.05) {
        u_out[uint2(ox, oy)] = curr0;
        return;
    }

    float2 l0_scale = float2((float)u_l0_w, (float)u_l0_h);
    float2 fwd_l0 = sample_bilerp(u_flow_fwd, uv, u_l0_w, u_l0_h).xy;
    float2 bwd_l0 = sample_bilerp(u_flow_bwd, uv, u_l0_w, u_l0_h).xy;
    float2 v1_uv = fwd_l0 / l0_scale;
    float2 vb_uv = bwd_l0 / l0_scale;

    float4 p1 = sample_bilerp(u_prev, uv - v1_uv * t,         u_out_w, u_out_h);
    float4 c1 = sample_bilerp(u_curr, uv + v1_uv * (1.0 - t), u_out_w, u_out_h);
    float err1 = rgb_diff(p1.rgb, c1.rgb);

    float4 p2 = sample_bilerp(u_prev, uv + vb_uv * t,         u_out_w, u_out_h);
    float4 c2 = sample_bilerp(u_curr, uv - vb_uv * (1.0 - t), u_out_w, u_out_h);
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

    float2 bwd_at_c = sample_bilerp(u_flow_bwd, uv + v_best_uv * (1.0 - t), u_l0_w, u_l0_h).xy;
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
