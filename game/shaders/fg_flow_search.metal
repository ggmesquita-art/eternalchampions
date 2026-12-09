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

static inline float4 sample_dst_bilerp(
    texture2d<float, access::read> u_dst, int w, int h, float2 pos)
{
    float2 cl = clamp(pos, float2(0.0f), float2((float)(w - 1), (float)(h - 1)));
    int2 p0 = int2(floor(cl));
    int2 p1 = min(p0 + int2(1, 1), int2(w - 1, h - 1));
    float2 f = cl - float2(p0);
    float4 c00 = u_dst.read(uint2(p0.x, p0.y));
    float4 c10 = u_dst.read(uint2(p1.x, p0.y));
    float4 c01 = u_dst.read(uint2(p0.x, p1.y));
    float4 c11 = u_dst.read(uint2(p1.x, p1.y));
    return mix(mix(c00, c10, f.x), mix(c01, c11, f.x), f.y);
}

static inline float patch_cost(
    texture2d<float, access::read> u_src,
    texture2d<float, access::read> u_dst,
    int w, int h, int cx, int cy, float2 mv)
{
    float acc = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(cy + dy, 0, h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(cx + dx, 0, w - 1);
            float4 s = u_src.read(uint2(sx, sy));
            float4 d = sample_dst_bilerp(u_dst, w, h, float2((float)sx, (float)sy) + mv);
            acc += abs(s.x - d.x) + 0.45f * (abs(s.y - d.y) + abs(s.z - d.z));
        }
    }
    return acc / 9.0f;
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

    float2 best_pred = float2(0.0f);
    float best_pred_cost = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_pred);

    if (p.u_has_coarse != 0) {
        int2 cbase = int2(clamp(x >> 1, 0, p.u_cw - 1), clamp(y >> 1, 0, p.u_ch - 1));
        int2 offs[5] = {
            int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)
        };
        for (int k = 0; k < 5; ++k) {
            int2 cp = clamp(cbase + offs[k], int2(0, 0), int2(p.u_cw - 1, p.u_ch - 1));
            float2 cand = 2.0f * u_coarse.read(uint2(cp.x, cp.y)).xy;
            float c = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, cand) + p.u_reg * length(cand) * 0.25f;
            if (c < best_pred_cost) {
                best_pred_cost = c;
                best_pred = cand;
            }
        }
    }

    int2 center = int2((int)rint(best_pred.x), (int)rint(best_pred.y));
    float2 best_mv = best_pred;
    float best_raw = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_mv);
    float best_obj = best_raw + p.u_reg * length(best_mv - best_pred);

    for (int dy = -p.u_radius; dy <= p.u_radius; ++dy) {
        for (int dx = -p.u_radius; dx <= p.u_radius; ++dx) {
            float2 cand = float2((float)(center.x + dx), (float)(center.y + dy));
            float raw = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, cand);
            float obj = raw + p.u_reg * length(cand - best_pred);
            if (obj < best_obj) {
                best_obj = obj;
                best_raw = raw;
                best_mv = cand;
            }
        }
    }

    float cxm = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_mv + float2(-1.0f, 0.0f));
    float cxp = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_mv + float2( 1.0f, 0.0f));
    float dx_den = 2.0f * (cxm - 2.0f * best_raw + cxp);
    float sub_x = (dx_den > 1e-5f) ? clamp((cxm - cxp) / dx_den, -0.5f, 0.5f) : 0.0f;

    float cym = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_mv + float2(0.0f, -1.0f));
    float cyp = patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, best_mv + float2(0.0f,  1.0f));
    float dy_den = 2.0f * (cym - 2.0f * best_raw + cyp);
    float sub_y = (dy_den > 1e-5f) ? clamp((cym - cyp) / dy_den, -0.5f, 0.5f) : 0.0f;

    float2 final_mv = best_mv + float2(sub_x, sub_y);
    float final_cost = min(best_raw, patch_cost(u_src, u_dst, p.u_w, p.u_h, x, y, final_mv));
    u_out.write(float4(final_mv.x, final_mv.y, final_cost, 1.0f), uint2(x, y));
}
