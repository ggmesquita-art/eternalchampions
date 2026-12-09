Texture2D<float4> u_in : register(t0, space0);
#ifdef __spirv__
[[vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> u_out : register(u0, space1);

cbuffer DeditherParams : register(b0, space2) {
    int u_width;
    int u_height;
    int u_mode;
    int _pad0;
};

float4 fetch_clamped(int x, int y) {
    int cx = clamp(x, 0, u_width - 1);
    int cy = clamp(y, 0, u_height - 1);
    return u_in.Load(int3(cx, cy, 0));
}

float cdist(float3 a, float3 b) {
    float3 d = abs(a - b);
    return max(d.r, max(d.g, d.b));
}

bool ceq(float3 a, float3 b)  { return cdist(a, b) <= 0.035; }
bool cneq(float3 a, float3 b) { return cdist(a, b) >  0.045; }

[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= u_width || y >= u_height) return;

    float4 c4 = fetch_clamped(x, y);
    float3 C  = c4.rgb;
    float3 L  = fetch_clamped(x - 1, y).rgb;
    float3 R  = fetch_clamped(x + 1, y).rgb;
    float3 U  = fetch_clamped(x, y - 1).rgb;
    float3 D  = fetch_clamped(x, y + 1).rgb;
    float3 UL = fetch_clamped(x - 1, y - 1).rgb;
    float3 UR = fetch_clamped(x + 1, y - 1).rgb;
    float3 DL = fetch_clamped(x - 1, y + 1).rgb;
    float3 DR = fetch_clamped(x + 1, y + 1).rgb;

    float3 out_rgb = C;
    bool blended = false;

    bool q_ul = ceq(C, UL) && ceq(L, U) && cneq(C, L);
    bool q_ur = ceq(C, UR) && ceq(R, U) && cneq(C, R);
    bool q_dl = ceq(C, DL) && ceq(L, D) && cneq(C, L);
    bool q_dr = ceq(C, DR) && ceq(R, D) && cneq(C, R);
    int q_cnt = (int)q_ul + (int)q_ur + (int)q_dl + (int)q_dr;

    if (q_cnt >= 2) {
        float3 acc = float3(0.0, 0.0, 0.0);
        if (q_ul) acc += 0.5 * (L + U);
        if (q_ur) acc += 0.5 * (R + U);
        if (q_dl) acc += 0.5 * (L + D);
        if (q_dr) acc += 0.5 * (R + D);
        out_rgb = 0.5 * C + 0.5 * (acc / (float)q_cnt);
        blended = true;
    }

    if (!blended) {
        bool eq_ul = ceq(C, UL);
        bool eq_ur = ceq(C, UR);
        bool eq_dl = ceq(C, DL);
        bool eq_dr = ceq(C, DR);
        bool adj_diag = (eq_ul && eq_ur) || (eq_dl && eq_dr) ||
                        (eq_ul && eq_dl) || (eq_ur && eq_dr);
        if (adj_diag && cneq(C, L) && cneq(C, R) && cneq(C, U) && cneq(C, D)) {
            float3 acc = float3(0.0, 0.0, 0.0);
            float wsum = 0.0;
            if (eq_ul && eq_ur) { acc += U; wsum += 1.0; }
            if (eq_dl && eq_dr) { acc += D; wsum += 1.0; }
            if (eq_ul && eq_dl) { acc += L; wsum += 1.0; }
            if (eq_ur && eq_dr) { acc += R; wsum += 1.0; }
            out_rgb = 0.5 * C + 0.5 * (acc / wsum);
            blended = true;
        } else if (cneq(C, L) && ceq(L, R) && ceq(U, D) && ceq(L, U)) {
            int d_not_b = (int)cneq(UL, L) + (int)cneq(UR, L) +
                          (int)cneq(DL, L) + (int)cneq(DR, L);
            if (d_not_b >= 2) {
                float3 B = 0.25 * (L + R + U + D);
                out_rgb = 0.5 * C + 0.5 * B;
                blended = true;
            }
        }
    }

    if (!blended && u_mode >= 2) {
        if (ceq(L, R) && cneq(C, L)) {
            bool vc = ceq(U, C) || ceq(D, C);
            bool vl = ceq(UL, L) || ceq(DL, L);
            bool vr = ceq(UR, R) || ceq(DR, R);
            if (vc && vl && vr) {
                float3 L2 = fetch_clamped(x - 2, y).rgb;
                float3 R2 = fetch_clamped(x + 2, y).rgb;
                if (ceq(C, L2) || ceq(C, R2)) {
                    out_rgb = 0.5 * C + 0.25 * (L + R);
                    blended = true;
                }
            }
        }
    }

    u_out[uint2(x, y)] = float4(out_rgb, c4.a);
}
