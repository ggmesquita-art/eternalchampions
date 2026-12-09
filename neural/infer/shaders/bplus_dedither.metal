#include <metal_stdlib>
using namespace metal;

struct DeditherParams {
    int u_width;
    int u_height;
    int u_mode;
    int _pad0;
};

static inline float4 fetch_clamped(texture2d<float, access::read> u_in, int w, int h, int x, int y) {
    int cx = clamp(x, 0, w - 1);
    int cy = clamp(y, 0, h - 1);
    return u_in.read(uint2(cx, cy));
}

static inline float cdist(float3 a, float3 b) {
    float3 d = abs(a - b);
    return max(d.x, max(d.y, d.z));
}

static inline bool ceq(float3 a, float3 b)  { return cdist(a, b) <= 0.035f; }
static inline bool cneq(float3 a, float3 b) { return cdist(a, b) >  0.045f; }

kernel void main0(
    constant DeditherParams& p [[buffer(0)]],
    texture2d<float, access::read>  u_in  [[texture(0)]],
    texture2d<float, access::write> u_out [[texture(1)]],
    uint3 dtid [[thread_position_in_grid]])
{
    int x = (int)dtid.x;
    int y = (int)dtid.y;
    if (x >= p.u_width || y >= p.u_height) return;

    float4 c4 = fetch_clamped(u_in, p.u_width, p.u_height, x, y);
    float3 C  = c4.xyz;
    float3 L  = fetch_clamped(u_in, p.u_width, p.u_height, x - 1, y).xyz;
    float3 R  = fetch_clamped(u_in, p.u_width, p.u_height, x + 1, y).xyz;
    float3 U  = fetch_clamped(u_in, p.u_width, p.u_height, x, y - 1).xyz;
    float3 D  = fetch_clamped(u_in, p.u_width, p.u_height, x, y + 1).xyz;
    float3 UL = fetch_clamped(u_in, p.u_width, p.u_height, x - 1, y - 1).xyz;
    float3 UR = fetch_clamped(u_in, p.u_width, p.u_height, x + 1, y - 1).xyz;
    float3 DL = fetch_clamped(u_in, p.u_width, p.u_height, x - 1, y + 1).xyz;
    float3 DR = fetch_clamped(u_in, p.u_width, p.u_height, x + 1, y + 1).xyz;

    float3 out_rgb = C;
    bool blended = false;

    bool q_ul = ceq(C, UL) && ceq(L, U) && cneq(C, L);
    bool q_ur = ceq(C, UR) && ceq(R, U) && cneq(C, R);
    bool q_dl = ceq(C, DL) && ceq(L, D) && cneq(C, L);
    bool q_dr = ceq(C, DR) && ceq(R, D) && cneq(C, R);
    int q_cnt = (int)q_ul + (int)q_ur + (int)q_dl + (int)q_dr;

    if (q_cnt >= 2) {
        float3 acc = float3(0.0f);
        if (q_ul) acc += 0.5f * (L + U);
        if (q_ur) acc += 0.5f * (R + U);
        if (q_dl) acc += 0.5f * (L + D);
        if (q_dr) acc += 0.5f * (R + D);
        out_rgb = 0.5f * C + 0.5f * (acc / (float)q_cnt);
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
            float3 acc = float3(0.0f);
            float wsum = 0.0f;
            if (eq_ul && eq_ur) { acc += U; wsum += 1.0f; }
            if (eq_dl && eq_dr) { acc += D; wsum += 1.0f; }
            if (eq_ul && eq_dl) { acc += L; wsum += 1.0f; }
            if (eq_ur && eq_dr) { acc += R; wsum += 1.0f; }
            out_rgb = 0.5f * C + 0.5f * (acc / wsum);
            blended = true;
        } else if (cneq(C, L) && ceq(L, R) && ceq(U, D) && ceq(L, U)) {
            int d_not_b = (int)cneq(UL, L) + (int)cneq(UR, L) +
                          (int)cneq(DL, L) + (int)cneq(DR, L);
            if (d_not_b >= 2) {
                float3 B = 0.25f * (L + R + U + D);
                out_rgb = 0.5f * C + 0.5f * B;
                blended = true;
            }
        }
    }

    if (!blended && p.u_mode >= 2) {
        if (ceq(L, R) && cneq(C, L)) {
            bool vc = ceq(U, C) || ceq(D, C);
            bool vl = ceq(UL, L) || ceq(DL, L);
            bool vr = ceq(UR, R) || ceq(DR, R);
            if (vc && vl && vr) {
                float3 L2 = fetch_clamped(u_in, p.u_width, p.u_height, x - 2, y).xyz;
                float3 R2 = fetch_clamped(u_in, p.u_width, p.u_height, x + 2, y).xyz;
                if (ceq(C, L2) || ceq(C, R2)) {
                    out_rgb = 0.5f * C + 0.25f * (L + R);
                    blended = true;
                }
            }
        }
    }

    u_out.write(float4(out_rgb, c4.w), uint2(x, y));
}
