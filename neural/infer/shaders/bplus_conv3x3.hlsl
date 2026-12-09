#define GOK 2
#define TW  32
#define TH  8

Texture2D<float4> u_in : register(t0, space0);
Texture2D<float4> u_res : register(t1, space0);
StructuredBuffer<float4> w_cols : register(t2, space0);
StructuredBuffer<float4> b_vec  : register(t3, space0);

#ifdef __spirv__
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer ConvParams : register(b0, space2) {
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

groupshared half4 s_tile[10][TW + 2];

[numthreads(16, 4, 1)]
void main(
    uint3 gtid : SV_GroupThreadID,
    uint  gidx : SV_GroupIndex,
    uint3 gid  : SV_GroupID)
{
    int tid = (int)gidx;
    int lx  = (int)gtid.x;
    int ly  = (int)gtid.y;
    int bx  = (int)gid.x * TW;
    int by  = (int)gid.y * TH;
    int sx  = 2 * lx;
    int sy  = 2 * ly;
    int go0 = (int)gid.z * GOK;
    int nk  = min(GOK, u_g_out - go0);

    int2 tile_base = int2(bx - 1, by - 1);

    half4 acc[GOK * 4];
    [unroll]
    for (int k = 0; k < GOK; ++k) {
        half4 b = (k < nk) ? (half4)b_vec[u_b_offset + go0 + k] : half4(0.0, 0.0, 0.0, 0.0);
        acc[k * 4 + 0] = b;
        acc[k * 4 + 1] = b;
        acc[k * 4 + 2] = b;
        acc[k * 4 + 3] = b;
    }

    for (int gi = 0; gi < u_g_in; ++gi) {
        int gi_y = gi * u_height;
        for (int i = tid; i < 10 * (TW + 2); i += 64) {
            int ty = i / (TW + 2);
            int tx = i - ty * (TW + 2);
            int2 q = tile_base + int2(tx, ty);
            s_tile[ty][tx] = (q.x >= 0 && q.x < u_width && q.y >= 0 && q.y < u_height)
                ? (half4)u_in.Load(int3(q.x, gi_y + q.y, 0))
                : half4(0.0, 0.0, 0.0, 0.0);
        }
        GroupMemoryBarrierWithGroupSync();

        half4 rowA[4];
        rowA[0] = s_tile[sy + 0][sx + 0];
        rowA[1] = s_tile[sy + 0][sx + 1];
        rowA[2] = s_tile[sy + 0][sx + 2];
        rowA[3] = s_tile[sy + 0][sx + 3];

        [unroll]
        for (int ky = 0; ky < 3; ++ky) {
            half4 rowB[4];
            rowB[0] = s_tile[sy + ky + 1][sx + 0];
            rowB[1] = s_tile[sy + ky + 1][sx + 1];
            rowB[2] = s_tile[sy + ky + 1][sx + 2];
            rowB[3] = s_tile[sy + ky + 1][sx + 3];

            [unroll]
            for (int k = 0; k < GOK; ++k) {
                if (k >= nk) break;
                int wrow = u_w_offset + ((go0 + k) * u_g_in + gi) * 9 + ky * 3;
                [unroll]
                for (int kx = 0; kx < 3; ++kx) {
                    int wi = (wrow + kx) * 4;
                    half4 c0 = (half4)w_cols[wi + 0];
                    half4 c1 = (half4)w_cols[wi + 1];
                    half4 c2 = (half4)w_cols[wi + 2];
                    half4 c3 = (half4)w_cols[wi + 3];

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
        GroupMemoryBarrierWithGroupSync();
    }

    for (int k = 0; k < GOK; ++k) {
        if (k >= nk) break;
        [unroll]
        for (int py = 0; py < 2; ++py) {
            int gy = by + sy + py;
            if (gy >= u_height) continue;
            int out_y = (go0 + k) * u_height + gy;
            [unroll]
            for (int px = 0; px < 2; ++px) {
                int gx = bx + sx + px;
                if (gx >= u_width) continue;
                float4 a = float4(acc[k * 4 + py * 2 + px]);
                if (u_add_res != 0)
                    a += u_res.Load(int3(gx, out_y, 0));
                if (u_act != 0)
                    a = max(a, a * u_slope);
                u_out[uint2(gx, out_y)] = a;
            }
        }
    }
}
