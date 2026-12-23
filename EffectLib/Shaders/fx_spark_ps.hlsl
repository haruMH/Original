// fx_spark_ps.hlsl
// 火花の粒。柔らかい点と白熱した芯
#include "fx_element.hlsli"

cbuffer FxParams : register(b9)
{
    float CoreSharpness = 22.0f;  // @range(1, 80)
    float SoftSharpness = 6.0f;   // @range(1, 30)
    float SoftStrength  = 0.8f;   // @range(0, 2)
    float CoreStrength  = 1.0f;   // @range(0, 2)
};

float4 main(FX_INPUT input) : SV_TARGET
{
    float  r    = length(input.Local);
    float3 col  = NormalizeColor(input.Color.rgb);
    float  hot  = exp(-r * r * CoreSharpness);
    float  soft = exp(-r * r * SoftSharpness);
    float3 rgb  = lerp(col, float3(1.0f, 1.0f, 1.0f), hot);
    float  a    = saturate(soft * SoftStrength + hot * CoreStrength);
    return float4(rgb, a * EdgeFade(r) * input.Color.a);
}
