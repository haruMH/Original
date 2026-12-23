// fx_flash_ps.hlsl
// 白熱した芯と、色の付いた広い光
#include "fx_element.hlsli"

cbuffer FxParams : register(b9)
{
    float CoreSharpness = 14.0f;  // @range(1, 60)   大きいほど芯が小さい
    float CoreStrength  = 1.6f;   // @range(0, 4)
    float CoreWhite     = 1.2f;   // @range(0, 2)    芯をどれだけ白くするか
    float GlowPower     = 2.0f;   // @range(0.5, 8)  大きいほど周りの光が早く消える
    float GlowStrength  = 0.9f;   // @range(0, 2)
};

float4 main(FX_INPUT input) : SV_TARGET
{
    float  r    = length(input.Local);
    float3 col  = NormalizeColor(input.Color.rgb);
    float  core = exp(-r * r * CoreSharpness);
    float  glow = pow(saturate(1.0f - r), GlowPower);
    float3 rgb  = lerp(col, float3(1.0f, 1.0f, 1.0f), saturate(core * CoreWhite));
    float  a    = saturate(core * CoreStrength + glow * GlowStrength);
    return float4(rgb, a * EdgeFade(r) * input.Color.a);
}
