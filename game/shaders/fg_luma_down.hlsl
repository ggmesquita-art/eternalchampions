Texture2D<float4> u_in : register(t0, space0);
#ifdef __spirv__
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer LumaDownParams : register(b0, space2) {
    int u_in_w;
    int u_in_h;
    int u_out_w;
    int u_out_h;
    int u_scale;
    int u_mode;
    int _pad0;
    int _pad1;
};

float box_luma_rgba8(int ox, int oy) {
    int x0 = ox * u_scale;
    int y0 = oy * u_scale;
    int step = max(1, u_scale / 4);
    float acc = 0.0;
    float cnt = 0.0;
    [unroll]
    for (int dy = 0; dy < 4; ++dy) {
        int off_y = dy * step;
        if (off_y >= u_scale) break;
        int cy = clamp(y0 + off_y, 0, u_in_h - 1);
        [unroll]
        for (int dx = 0; dx < 4; ++dx) {
            int off_x = dx * step;
            if (off_x >= u_scale) break;
            int cx = clamp(x0 + off_x, 0, u_in_w - 1);
            float3 rgb = u_in.Load(int3(cx, cy, 0)).rgb;
            acc += dot(rgb, float3(0.299, 0.587, 0.114));
            cnt += 1.0;
        }
    }
    return acc / max(cnt, 1.0);
}

float box_luma_f16(int ox, int oy) {
    int x0 = ox * 2;
    int y0 = oy * 2;
    int cx0 = clamp(x0,     0, u_in_w - 1);
    int cx1 = clamp(x0 + 1, 0, u_in_w - 1);
    int cy0 = clamp(y0,     0, u_in_h - 1);
    int cy1 = clamp(y0 + 1, 0, u_in_h - 1);
    float l00 = u_in.Load(int3(cx0, cy0, 0)).r;
    float l10 = u_in.Load(int3(cx1, cy0, 0)).r;
    float l01 = u_in.Load(int3(cx0, cy1, 0)).r;
    float l11 = u_in.Load(int3(cx1, cy1, 0)).r;
    return 0.25 * (l00 + l10 + l01 + l11);
}

float eval_luma(int ox, int oy) {
    int cx = clamp(ox, 0, u_out_w - 1);
    int cy = clamp(oy, 0, u_out_h - 1);
    return (u_mode == 0) ? box_luma_rgba8(cx, cy) : box_luma_f16(cx, cy);
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    if (ox >= u_out_w || oy >= u_out_h) return;

    float lc = eval_luma(ox, oy);
    float ll = eval_luma(ox - 1, oy);
    float lr = eval_luma(ox + 1, oy);
    float lu = eval_luma(ox, oy - 1);
    float ld = eval_luma(ox, oy + 1);

    float gx = 0.5 * (lr - ll);
    float gy = 0.5 * (ld - lu);
    u_out[uint2(ox, oy)] = float4(lc, gx, gy, 1.0);
}
