// fx_puff_ps.hlsl
// 輪郭の柔らかい丸(砂埃や煙)
#include "fx_element.hlsli"

cbuffer FxParams : register(b9)
{
    float InnerRadius = 0.56f;   // @range(0, 1)   ここまでは一番濃い
    float OuterRadius = 0.92f;   // @range(0, 1)   ここで完全に消える
};

float4 main(FX_INPUT input) : SV_TARGET
{
    float t = saturate((length(input.Local) - InnerRadius) / max(OuterRadius - InnerRadius, 1e-3f));
    float a = 0.5f * (1.0f + cos(t * 3.14159265f));
    return float4(input.Color.rgb, a * input.Color.a);
}
