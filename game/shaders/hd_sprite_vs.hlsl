#ifdef __spirv__
[[vk::binding(0, 1)]]
#endif
cbuffer SprVSParams : register(b0, space1) {
    float4 u_rect;
    float2 u_out_size;
    int2   u_spr_size;
    int    u_hflip;
    int    _pad0;
    int    _pad1;
    int    _pad2;
};

struct VSOut {
    float4 pos  : SV_Position;
    float2 v_px : TEXCOORD0;
};

VSOut main(uint vid : SV_VertexID)
{
    static const float2 k[4] = {
        float2(0.0, 0.0),
        float2(1.0, 0.0),
        float2(0.0, 1.0),
        float2(1.0, 1.0)
    };
    float2 c = k[vid];
    float2 pos = u_rect.xy + c * u_rect.zw;
    float2 ndc = float2((pos.x / u_out_size.x) * 2.0 - 1.0,
                        1.0 - (pos.y / u_out_size.y) * 2.0);
    VSOut o;
    o.pos = float4(ndc, 0.0, 1.0);
    float2 uv = float2(u_hflip != 0 ? (1.0 - c.x) : c.x, c.y);
    o.v_px = uv * float2(u_spr_size);
    return o;
}
