#include <metal_stdlib>
using namespace metal;

struct FlowSmoothParams {
    int u_w;
    int u_h;
    int _pad0;
    int _pad1;
};

kernel void main0(
    constant FlowSmoothParams& p [[buffer(0)]],
    texture2d<float, access::read>  u_flow [[texture(0)]],
    texture2d<float, access::read>  u_luma [[texture(1)]],
    texture2d<float, access::write> u_out  [[texture(2)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= p.u_w || y >= p.u_h) return;

    float4 fc = u_flow.read(uint2(x, y));
    float  lc = u_luma.read(uint2(x, y)).x;

    float2 sum_mv = float2(0.0f);
    float  sum_w  = 0.0f;

    for (int dy = -1; dy <= 1; ++dy) {
        int qy = clamp(y + dy, 0, p.u_h - 1);
        for (int dx = -1; dx <= 1; ++dx) {
            int qx = clamp(x + dx, 0, p.u_w - 1);
            float4 fq = u_flow.read(uint2(qx, qy));
            float  lq = u_luma.read(uint2(qx, qy)).x;
            float  w  = exp(-abs(lc - lq) * 14.0f - length(fc.xy - fq.xy) * 0.15f)
                      / (0.02f + max(fq.z, 0.0f));
            sum_mv += fq.xy * w;
            sum_w  += w;
        }
    }

    float2 smoothed = (sum_w > 1e-6f) ? (sum_mv / sum_w) : fc.xy;
    u_out.write(float4(smoothed.x, smoothed.y, fc.z, 1.0f), uint2(x, y));
}
