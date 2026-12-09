#include <metal_stdlib>
using namespace metal;

struct FlowSearchParams {
    int   u_w;
    int   u_h;
    int   u_cw;
    int   u_ch;
    int   u_radius;
    int   u_has_coarse;
    float u_reg;
    float _pad0;
};

static inline float patch_cost_int(
    const thread float3 *src_p,
    texture2d<float, access::read> u_dst,
    int w, int h, int cx, int cy, int2 mv)
{
    float acc = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(clamp(cy + dy, 0, h - 1) + mv.y, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(clamp(cx + dx, 0, w - 1) + mv.x, 0, w - 1);
            float3 s = src_p[(dy + 1) * 3 + (dx + 1)];
            float3 d = u_dst.read(uint2(sx, sy)).xyz;
            acc += abs(s.x - d.x) + 0.45f * (abs(s.y - d.y) + abs(s.z - d.z));
        }
    }
    return acc * (1.0f / 9.0f);
}

kernel void main0(
    constant FlowSearchParams& p [[buffer(0)]],
    texture2d<float, access::read>  u_src    [[texture(0)]],
    texture2d<float, access::read>  u_dst    [[texture(1)]],
    texture2d<float, access::read>  u_coarse [[texture(2)]],
    texture2d<float, access::write> u_out    [[texture(3)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= p.u_w || y >= p.u_h) return;

    float3 src_p[9];
    for (int py = -1; py <= 1; ++py) {
        int sy = clamp(y + py, 0, p.u_h - 1);
        for (int px = -1; px <= 1; ++px) {
            int sx = clamp(x + px, 0, p.u_w - 1);
            src_p[(py + 1) * 3 + (px + 1)] = u_src.read(uint2(sx, sy)).xyz;
        }
    }

    int2 best_pred = int2(0, 0);
    float best_raw = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, best_pred);
    float best_pred_cost = best_raw;

    if (p.u_has_coarse != 0) {
        int2 cbase = int2(clamp(x >> 1, 0, p.u_cw - 1), clamp(y >> 1, 0, p.u_ch - 1));
        int2 offs[5] = {
            int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)
        };
        for (int k = 0; k < 5; ++k) {
            int2 cp = clamp(cbase + offs[k], int2(0, 0), int2(p.u_cw - 1, p.u_ch - 1));
            float2 c_f = 2.0f * u_coarse.read(uint2(cp.x, cp.y)).xy;
            int2 cand = int2((int)rint(c_f.x), (int)rint(c_f.y));
            if (cand.x == 0 && cand.y == 0) continue;
            float raw = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, cand);
            float c = raw + p.u_reg * length(float2(cand)) * 0.25f;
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

    for (int dy = -p.u_radius; dy <= p.u_radius; ++dy) {
        for (int dx = -p.u_radius; dx <= p.u_radius; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int2 cand = center + int2(dx, dy);
            float raw = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, cand);
            float obj = raw + p.u_reg * length(float2(cand - best_pred));
            if (obj < best_obj) {
                best_obj = obj;
                best_raw = raw;
                best_mv = cand;
            }
        }
    }

    float cxm = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, best_mv + int2(-1, 0));
    float cxp = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, best_mv + int2( 1, 0));
    float dx_den = 2.0f * (cxm - 2.0f * best_raw + cxp);
    float sub_x = (dx_den > 1e-5f) ? clamp((cxm - cxp) / dx_den, -0.5f, 0.5f) : 0.0f;

    float cym = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, best_mv + int2(0, -1));
    float cyp = patch_cost_int(src_p, u_dst, p.u_w, p.u_h, x, y, best_mv + int2(0,  1));
    float dy_den = 2.0f * (cym - 2.0f * best_raw + cyp);
    float sub_y = (dy_den > 1e-5f) ? clamp((cym - cyp) / dy_den, -0.5f, 0.5f) : 0.0f;

    float2 final_mv = float2(best_mv) + float2(sub_x, sub_y);
    u_out.write(float4(final_mv.x, final_mv.y, best_raw, 1.0f), uint2(x, y));
}
