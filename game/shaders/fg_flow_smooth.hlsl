Texture2D<float4> u_flow : register(t0, space0);
Texture2D<float4> u_luma : register(t1, space0);
#ifdef __spirv__
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer FlowSmoothParams : register(b0, space2) {
    int u_w;
    int u_h;
    int _pad0;
    int _pad1;
};

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= u_w || y >= u_h) return;

    float4 fc = u_flow.Load(int3(x, y, 0));
    float  lc = u_luma.Load(int3(x, y, 0)).r;

    float2 sum_mv = float2(0.0, 0.0);
    float  sum_w  = 0.0;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int qy = clamp(y + dy, 0, u_h - 1);
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int qx = clamp(x + dx, 0, u_w - 1);
            float4 fq = u_flow.Load(int3(qx, qy, 0));
            float  lq = u_luma.Load(int3(qx, qy, 0)).r;
            float  w  = exp(-abs(lc - lq) * 14.0 - length(fc.xy - fq.xy) * 0.15)
                      / (0.02 + max(fq.z, 0.0));
            sum_mv += fq.xy * w;
            sum_w  += w;
        }
    }

    float2 smoothed = (sum_w > 1e-6) ? (sum_mv / sum_w) : fc.xy;
    u_out[uint2(x, y)] = float4(smoothed.x, smoothed.y, fc.z, 1.0);
}
