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

float patch_cost_int(float3 src_p[9], int cx, int cy, int2 mv) {
    float acc = 0.0;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(clamp(cy + dy, 0, u_h - 1) + mv.y, 0, u_h - 1);
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(clamp(cx + dx, 0, u_w - 1) + mv.x, 0, u_w - 1);
            float3 s = src_p[(dy + 1) * 3 + (dx + 1)];
            float3 d = u_dst.Load(int3(sx, sy, 0)).rgb;
            acc += abs(s.x - d.x) + 0.45 * (abs(s.y - d.y) + abs(s.z - d.z));
        }
    }
    return acc * (1.0 / 9.0);
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= u_w || y >= u_h) return;

    float3 src_p[9];
    [unroll]
    for (int py = -1; py <= 1; ++py) {
        int sy = clamp(y + py, 0, u_h - 1);
        [unroll]
        for (int px = -1; px <= 1; ++px) {
            int sx = clamp(x + px, 0, u_w - 1);
            src_p[(py + 1) * 3 + (px + 1)] = u_src.Load(int3(sx, sy, 0)).rgb;
        }
    }

    int2 best_pred = int2(0, 0);
    float best_raw = patch_cost_int(src_p, x, y, best_pred);
    float best_pred_cost = best_raw;

    if (u_has_coarse != 0) {
        int2 cbase = int2(clamp(x >> 1, 0, u_cw - 1), clamp(y >> 1, 0, u_ch - 1));
        int2 offs[5] = {
            int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)
        };
        [unroll]
        for (int k = 0; k < 5; ++k) {
            int2 cp = clamp(cbase + offs[k], int2(0, 0), int2(u_cw - 1, u_ch - 1));
            float2 c_f = 2.0 * u_coarse.Load(int3(cp.x, cp.y, 0)).xy;
            int2 cand = int2((int)round(c_f.x), (int)round(c_f.y));
            if (cand.x == 0 && cand.y == 0) continue;
            float raw = patch_cost_int(src_p, x, y, cand);
            float c = raw + u_reg * length(float2(cand)) * 0.25;
            if (c < best_pred_cost) {
                best_pred_cost = c;
                best_pred = cand;
                best_raw = raw;
            }
        }
    }

    int2 center = best_pred;
    int2 best_mv = best_pred;
    float best_obj = best_raw;

    for (int dy = -u_radius; dy <= u_radius; ++dy) {
        for (int dx = -u_radius; dx <= u_radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int2 cand = center + int2(dx, dy);
            float raw = patch_cost_int(src_p, x, y, cand);
            float obj = raw + u_reg * length(float2(cand - best_pred));
            if (obj < best_obj) {
                best_obj = obj;
                best_raw = raw;
                best_mv = cand;
            }
        }
    }

    /* Parabolic sub-pixel refinement on X and Y */
    float cxm = patch_cost_int(src_p, x, y, best_mv + int2(-1, 0));
    float cxp = patch_cost_int(src_p, x, y, best_mv + int2( 1, 0));
    float dx_den = 2.0 * (cxm - 2.0 * best_raw + cxp);
    float sub_x = (dx_den > 1e-5) ? clamp((cxm - cxp) / dx_den, -0.5, 0.5) : 0.0;

    float cym = patch_cost_int(src_p, x, y, best_mv + int2(0, -1));
    float cyp = patch_cost_int(src_p, x, y, best_mv + int2(0,  1));
    float dy_den = 2.0 * (cym - 2.0 * best_raw + cyp);
    float sub_y = (dy_den > 1e-5) ? clamp((cym - cyp) / dy_den, -0.5, 0.5) : 0.0;

    float2 final_mv = float2(best_mv) + float2(sub_x, sub_y);
    u_out[uint2(x, y)] = float4(final_mv.x, final_mv.y, best_raw, 1.0);
}
