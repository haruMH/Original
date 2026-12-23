// fx_ring_ps.hlsl
// 衝撃リング。板の中での半径は固定で、板を大きくすることで広がる。進むほど細く、途切れる
#include "fx_element.hlsli"

cbuffer FxParams : register(b9)
{
    float RingRadius    = 0.82f;   // @range(0.2, 0.9)   板の中での輪の半径
    float WidthStart    = 0.12f;   // @range(0.01, 0.4)
    float WidthEnd      = 0.035f;  // @range(0.01, 0.4)
    float WidthByPower  = 0.4f;    // @range(0, 2)       威力で太くなる割合
    float RingStrength  = 1.3f;    // @range(0, 4)
    float WhiteAmount   = 0.35f;   // @range(0, 1)
    float InnerStrength = 0.18f;   // @range(0, 1)       輪の内側の薄い光
    float NoiseScale    = 3.0f;    // @range(0, 12)      途切れの細かさ
    float NoiseSpeed    = 2.0f;    // @range(0, 10)
    float BreakupMin    = 0.35f;   // @range(0, 1)       途切れた所に残る濃さ
    float BreakupRange  = 1.1f;    // @range(0, 2)
};

float4 main(FX_INPUT input) : SV_TARGET
{
    float  r    = length(input.Local);
    float2 dir  = input.Local / max(r, 1e-4f);
    float  t    = input.Info.x;
    float  pw   = input.Info.y;
    float  seed = input.Info.w;
    float3 col  = NormalizeColor(input.Color.rgb);

    float w       = lerp(WidthStart, WidthEnd, t) * (1.0f + WidthByPower * pw);
    float n       = VNoise(dir * NoiseScale + seed * 7.0f + t * NoiseSpeed);
    float breakup = lerp(1.0f, BreakupMin + BreakupRange * n, t);
    float ring    = Band(r - RingRadius, w) * breakup;
    float inner   = saturate(1.0f - r / RingRadius) * InnerStrength * (1.0f - t);
    float3 rgb    = lerp(col, float3(1.0f, 1.0f, 1.0f), WhiteAmount * ring * (1.0f - t));
    float  a      = saturate(ring * RingStrength + inner);
    return float4(rgb, a * EdgeFade(r) * input.Color.a);
}
