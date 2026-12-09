Texture2D<float4> u_in   : register(t0, space0);
Texture2D<float4> u_tail : register(t1, space0);
#ifdef __spirv__
[[vk::image_format("rgba8")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer UpscaleParams : register(b0, space2) {
    int   u_in_w;
    int   u_in_h;
    int   u_scale;
    float u_intensity;
};

float pick_comp(float4 v, int c) {
    if (c == 0) return v.x;
    if (c == 1) return v.y;
    if (c == 2) return v.z;
    return v.w;
}

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int ox = (int)dtid.x;
    int oy = (int)dtid.y;
    int out_w = u_in_w * u_scale;
    int out_h = u_in_h * u_scale;
    if (ox >= out_w || oy >= out_h) return;

    int2 op = int2(ox, oy);
    float2 src = (float2(op) + 0.5) / (float)u_scale - 0.5;
    float2 sc = clamp(src, float2(0.0, 0.0), float2((float)(u_in_w - 1), (float)(u_in_h - 1)));
    int2 p0 = int2(floor(sc));
    int2 p1 = min(p0 + int2(1, 1), int2(u_in_w - 1, u_in_h - 1));
    float2 f = sc - float2(p0);

    float4 c00 = u_in.Load(int3(p0.x, p0.y, 0));
    float4 c10 = u_in.Load(int3(p1.x, p0.y, 0));
    float4 c01 = u_in.Load(int3(p0.x, p1.y, 0));
    float4 c11 = u_in.Load(int3(p1.x, p1.y, 0));
    float4 base = lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);

    int2 lp = op / u_scale;
    int sx = op.x - lp.x * u_scale;
    int sy = op.y - lp.y * u_scale;
    int s2 = u_scale * u_scale;
    int sub = sy * u_scale + sx;

    int c0 = 0 * s2 + sub;
    int c1 = 1 * s2 + sub;
    int c2 = 2 * s2 + sub;
    int c3 = 3 * s2 + sub;

    float4 t0 = u_tail.Load(int3(lp.x, (c0 >> 2) * u_in_h + lp.y, 0));
    float4 t1 = u_tail.Load(int3(lp.x, (c1 >> 2) * u_in_h + lp.y, 0));
    float4 t2 = u_tail.Load(int3(lp.x, (c2 >> 2) * u_in_h + lp.y, 0));
    float4 t3 = u_tail.Load(int3(lp.x, (c3 >> 2) * u_in_h + lp.y, 0));

    float4 delta = float4(
        pick_comp(t0, c0 & 3),
        pick_comp(t1, c1 & 3),
        pick_comp(t2, c2 & 3),
        pick_comp(t3, c3 & 3)
    );
    u_out[uint2(ox, oy)] = saturate(base + delta * u_intensity);
}
