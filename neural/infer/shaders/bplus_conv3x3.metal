#include <metal_stdlib>
using namespace metal;

#define GOK 2
#define TW  32
#define TH  8

struct ConvParams {
    int   u_width;
    int   u_height;
    int   u_g_in;
    int   u_g_out;
    int   u_w_offset;
    int   u_b_offset;
    int   u_act;
    int   u_add_res;
    float u_slope;
    float _pad0;
    float _pad1;
    float _pad2;
};

kernel void main0(
    constant ConvParams& params [[buffer(0)]],
    device const float4* w_cols [[buffer(1)]],
    device const float4* b_vec  [[buffer(2)]],
    texture2d<float, access::read>  u_in  [[texture(0)]],
    texture2d<float, access::read>  u_res [[texture(1)]],
    texture2d<float, access::write> u_out [[texture(2)]],
    uint3 gtid [[thread_position_in_threadgroup]],
    uint  gidx [[thread_index_in_threadgroup]],
    uint3 gid  [[threadgroup_position_in_grid]])
{
    threadgroup half4 s_tile[10][TW + 2];

    int tid = (int)gidx;
    int lx  = (int)gtid.x;
    int ly  = (int)gtid.y;
    int bx  = (int)gid.x * TW;
    int by  = (int)gid.y * TH;
    int sx  = 2 * lx;
    int sy  = 2 * ly;
    int go0 = (int)gid.z * GOK;
    int nk  = min(GOK, params.u_g_out - go0);

    int2 tile_base = int2(bx - 1, by - 1);

    half4 acc[GOK * 4];
    for (int k = 0; k < GOK; ++k) {
        half4 b = (k < nk) ? half4(b_vec[params.u_b_offset + go0 + k]) : half4(0.0h);
        acc[k * 4 + 0] = b;
        acc[k * 4 + 1] = b;
        acc[k * 4 + 2] = b;
        acc[k * 4 + 3] = b;
    }

    for (int gi = 0; gi < params.u_g_in; ++gi) {
        int gi_y = gi * params.u_height;
        for (int i = tid; i < 10 * (TW + 2); i += 64) {
            int ty = i / (TW + 2);
            int tx = i - ty * (TW + 2);
            int2 q = tile_base + int2(tx, ty);
            s_tile[ty][tx] = (q.x >= 0 && q.x < params.u_width && q.y >= 0 && q.y < params.u_height)
                ? half4(u_in.read(uint2(q.x, gi_y + q.y)))
                : half4(0.0h);
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);

        half4 rowA[4];
        rowA[0] = s_tile[sy + 0][sx + 0];
        rowA[1] = s_tile[sy + 0][sx + 1];
        rowA[2] = s_tile[sy + 0][sx + 2];
        rowA[3] = s_tile[sy + 0][sx + 3];

        for (int ky = 0; ky < 3; ++ky) {
            half4 rowB[4];
            rowB[0] = s_tile[sy + ky + 1][sx + 0];
            rowB[1] = s_tile[sy + ky + 1][sx + 1];
            rowB[2] = s_tile[sy + ky + 1][sx + 2];
            rowB[3] = s_tile[sy + ky + 1][sx + 3];

            for (int k = 0; k < GOK; ++k) {
                if (k >= nk) break;
                int wrow = params.u_w_offset + ((go0 + k) * params.u_g_in + gi) * 9 + ky * 3;
                for (int kx = 0; kx < 3; ++kx) {
                    int wi = (wrow + kx) * 4;
                    half4 c0 = half4(w_cols[wi + 0]);
                    half4 c1 = half4(w_cols[wi + 1]);
                    half4 c2 = half4(w_cols[wi + 2]);
                    half4 c3 = half4(w_cols[wi + 3]);

                    half4 a0 = rowA[kx];
                    half4 a1 = rowA[kx + 1];
                    half4 b0 = rowB[kx];
                    half4 b1 = rowB[kx + 1];

                    acc[k * 4 + 0] += c0 * a0.x + c1 * a0.y + c2 * a0.z + c3 * a0.w;
                    acc[k * 4 + 1] += c0 * a1.x + c1 * a1.y + c2 * a1.z + c3 * a1.w;
                    acc[k * 4 + 2] += c0 * b0.x + c1 * b0.y + c2 * b0.z + c3 * b0.w;
                    acc[k * 4 + 3] += c0 * b1.x + c1 * b1.y + c2 * b1.z + c3 * b1.w;
                }
            }

            rowA[0] = rowB[0];
            rowA[1] = rowB[1];
            rowA[2] = rowB[2];
            rowA[3] = rowB[3];
        }
        threadgroup_barrier(mem_flags::mem_threadgroup);
    }

    for (int k = 0; k < GOK; ++k) {
        if (k >= nk) break;
        for (int py = 0; py < 2; ++py) {
            int gy = by + sy + py;
            if (gy >= params.u_height) continue;
            int out_y = (go0 + k) * params.u_height + gy;
            for (int px = 0; px < 2; ++px) {
                int gx = bx + sx + px;
                if (gx >= params.u_width) continue;
                float4 a = float4(acc[k * 4 + py * 2 + px]);
                if (params.u_add_res != 0)
                    a += u_res.read(uint2(gx, out_y));
                if (params.u_act != 0)
                    a = max(a, a * params.u_slope);
                u_out.write(a, uint2(gx, out_y));
            }
        }
    }
}
