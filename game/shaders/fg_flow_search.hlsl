Texture2D<float4> u_src    : register(t0, space0);
Texture2D<float4> u_dst    : register(t1, space0);
Texture2D<float4> u_coarse : register(t2, space0);
#ifdef __spirv__
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer FlowSearchParams : register(b0, space2) {
    int   u_w;
    int   u_h;
    int   u_cw;
    int   u_ch;
    int   u_radius;
    int   u_has_coarse;
    float u_reg;
    float _pad0;
};

float4 load_clamped(Texture2D<float4> tex, int x, int y, int w, int h) {
    int cx = clamp(x, 0, w - 1);
    int cy = clamp(y, 0, h - 1);
    return tex.Load(int3(cx, cy, 0));
}

float4 sample_dst_bilerp(float2 pos) {
    float2 cl = clamp(pos, float2(0.0, 0.0), float2((float)(u_w - 1), (float)(u_h - 1)));
    int2 p0 = int2(floor(cl));
    int2 p1 = min(p0 + int2(1, 1), int2(u_w - 1, u_h - 1));
    float2 f = cl - float2(p0);
    float4 c00 = u_dst.Load(int3(p0.x, p0.y, 0));
    float4 c10 = u_dst.Load(int3(p1.x, p0.y, 0));
    float4 c01 = u_dst.Load(int3(p0.x, p1.y, 0));
    float4 c11 = u_dst.Load(int3(p1.x, p1.y, 0));
    return lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
}

float patch_cost(int cx, int cy, float2 mv) {
    float acc = 0.0;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(cy + dy, 0, u_h - 1);
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(cx + dx, 0, u_w - 1);
            float4 s = u_src.Load(int3(sx, sy, 0));
            float4 d = sample_dst_bilerp(float2((float)sx, (float)sy) + mv);
            acc += abs(s.r - d.r) + 0.45 * (abs(s.g - d.g) + abs(s.b - d.b));
        }
    }
    return acc / 9.0;
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= u_w || y >= u_h) return;

    float2 best_pred = float2(0.0, 0.0);
    float best_pred_cost = patch_cost(x, y, best_pred);

    if (u_has_coarse != 0) {
        int2 cbase = int2(clamp(x >> 1, 0, u_cw - 1), clamp(y >> 1, 0, u_ch - 1));
        int2 offs[5] = {
            int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)
        };
        [unroll]
        for (int k = 0; k < 5; ++k) {
            int2 cp = clamp(cbase + offs[k], int2(0, 0), int2(u_cw - 1, u_ch - 1));
            float2 cand = 2.0 * u_coarse.Load(int3(cp.x, cp.y, 0)).xy;
            float c = patch_cost(x, y, cand) + u_reg * length(cand) * 0.25;
            if (c < best_pred_cost) {
                best_pred_cost = c;
                best_pred = cand;
            }
        }
    }

    int2 center = int2((int)round(best_pred.x), (int)round(best_pred.y));
    float2 best_mv = best_pred;
    float best_raw = patch_cost(x, y, best_mv);
    float best_obj = best_raw + u_reg * length(best_mv - best_pred);

    for (int dy = -u_radius; dy <= u_radius; ++dy) {
        for (int dx = -u_radius; dx <= u_radius; ++dx) {
            float2 cand = float2((float)(center.x + dx), (float)(center.y + dy));
            float raw = patch_cost(x, y, cand);
            float obj = raw + u_reg * length(cand - best_pred);
            if (obj < best_obj) {
                best_obj = obj;
                best_raw = raw;
                best_mv = cand;
            }
        }
    }

    /* Parabolic sub-pixel refinement on X and Y */
    float cxm = patch_cost(x, y, best_mv + float2(-1.0, 0.0));
    float cxp = patch_cost(x, y, best_mv + float2( 1.0, 0.0));
    float dx_den = 2.0 * (cxm - 2.0 * best_raw + cxp);
    float sub_x = (dx_den > 1e-5) ? clamp((cxm - cxp) / dx_den, -0.5, 0.5) : 0.0;

    float cym = patch_cost(x, y, best_mv + float2(0.0, -1.0));
    float cyp = patch_cost(x, y, best_mv + float2(0.0,  1.0));
    float dy_den = 2.0 * (cym - 2.0 * best_raw + cyp);
    float sub_y = (dy_den > 1e-5) ? clamp((cym - cyp) / dy_den, -0.5, 0.5) : 0.0;

    float2 final_mv = best_mv + float2(sub_x, sub_y);
    float final_cost = min(best_raw, patch_cost(x, y, final_mv));
    u_out[uint2(x, y)] = float4(final_mv.x, final_mv.y, final_cost, 1.0);
}
