#include <metal_stdlib>
using namespace metal;

struct LumaDownParams {
    int u_in_w;
    int u_in_h;
    int u_out_w;
    int u_out_h;
    int u_scale;
    int u_mode;
    int _pad0;
    int _pad1;
};

static inline float box_luma_rgba8(
    texture2d<float, access::read> u_in, constant LumaDownParams& p, int ox, int oy)
{
    int x0 = ox * p.u_scale;
    int y0 = oy * p.u_scale;
    int step = max(1, p.u_scale / 4);
    float acc = 0.0f;
    float cnt = 0.0f;
    for (int dy = 0; dy < 4; ++dy) {
        int off_y = dy * step;
        if (off_y >= p.u_scale) break;
        int cy = clamp(y0 + off_y, 0, p.u_in_h - 1);
        for (int dx = 0; dx < 4; ++dx) {
            int off_x = dx * step;
            if (off_x >= p.u_scale) break;
            int cx = clamp(x0 + off_x, 0, p.u_in_w - 1);
            float3 rgb = u_in.read(uint2(cx, cy)).xyz;
            acc += dot(rgb, float3(0.299f, 0.587f, 0.114f));
            cnt += 1.0f;
        }
    }
    return acc / max(cnt, 1.0f);
}

static inline float box_luma_f16(
    texture2d<float, access::read> u_in, constant LumaDownParams& p, int ox, int oy)
{
    int x0 = ox * 2;
    int y0 = oy * 2;
    int cx0 = clamp(x0,     0, p.u_in_w - 1);
    int cx1 = clamp(x0 + 1, 0, p.u_in_w - 1);
    int cy0 = clamp(y0,     0, p.u_in_h - 1);
    int cy1 = clamp(y0 + 1, 0, p.u_in_h - 1);
    float l00 = u_in.read(uint2(cx0, cy0)).x;
    float l10 = u_in.read(uint2(cx1, cy0)).x;
    float l01 = u_in.read(uint2(cx0, cy1)).x;
    float l11 = u_in.read(uint2(cx1, cy1)).x;
    return 0.25f * (l00 + l10 + l01 + l11);
}

static inline float eval_luma(
    texture2d<float, access::read> u_in, constant LumaDownParams& p, int ox, int oy)
{
    int cx = clamp(ox, 0, p.u_out_w - 1);
    int cy = clamp(oy, 0, p.u_out_h - 1);
    return (p.u_mode == 0) ? box_luma_rgba8(u_in, p, cx, cy) : box_luma_f16(u_in, p, cx, cy);
}

kernel void main0(
    constant LumaDownParams& p [[buffer(0)]],
    texture2d<float, access::read>  u_in  [[texture(0)]],
    texture2d<float, access::write> u_out [[texture(1)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    if (ox >= p.u_out_w || oy >= p.u_out_h) return;

    float lc = eval_luma(u_in, p, ox, oy);
    float ll = eval_luma(u_in, p, ox - 1, oy);
    float lr = eval_luma(u_in, p, ox + 1, oy);
    float lu = eval_luma(u_in, p, ox, oy - 1);
    float ld = eval_luma(u_in, p, ox, oy + 1);

    float gx = 0.5f * (lr - ll);
    float gy = 0.5f * (ld - lu);
    u_out.write(float4(lc, gx, gy, 1.0f), uint2(ox, oy));
}
