// 砂浜専用アニメ調ピクセルシェーダー（タイトルの砂浜用）
// SEA_SLOPE / SHORE_Z / ShoreZ(x) は beach.cpp / sea_ps.hlsl と一致させる
static const float SEA_SLOPE = 0.16f;
static const float SHORE_Z   = 12.0f;

Texture2D    g_Texture : register(t0);
SamplerState g_Sampler : register(s0);

cbuffer LightBuffer : register(b4) {
    int4   LightEnablePacked;
    float4 LightDirection;
    float4 LightDiffuse;
    float4 LightAmbient;
    float4 CameraPosition;
    float4 FogColor;
    float  FogStart;
    float  FogEnd;
    float2 FogDummy;
}

cbuffer SeaBuffer : register(b6) {
    float4 SeaParam;    // x: 経過秒
    float4 SunDir;      // xyz: 太陽の方向
    float4 SunCol;      // rgb: 太陽色
    float4 HorizonCol;  // rgb: 地平線色
    float4 ZenithCol;   // rgb: 天頂色
}

struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

float ShoreZ(float x)
{
    return SHORE_Z + 1.6f * sin(x * 0.13f) + 0.8f * sin(x * 0.31f + 1.3f);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    float4 tex = g_Texture.Sample(g_Sampler, input.TexCoord);
    float texLuma = dot(tex.rgb, float3(0.299f, 0.587f, 0.114f));

    // ザラザラ感を抑えたアニメ調の砂色（日向=クリームサンド, 影=温かみのあるコーラルラベンダー影）
    float3 N = normalize(input.Normal);
    float3 L = normalize(-LightDirection.xyz);
    float NdotL = dot(N, L);
    float toonBand = smoothstep(-0.08f, 0.15f, NdotL);

    float lum = dot(LightAmbient.rgb + LightDiffuse.rgb, float3(0.299f, 0.587f, 0.114f));
    float daylight = clamp(0.26f + 0.82f * lum, 0.26f, 1.15f);

    float3 litSand    = float3(0.98f, 0.89f, 0.72f);
    float3 shadowSand = float3(0.80f, 0.68f, 0.65f);
    float3 sandCol    = lerp(shadowSand, litSand, toonBand) * lerp(0.88f, 1.06f, texLuma);

    // 潮の満ち引きに連動した岸際の濡れ砂バンド（ShoreZ + tide から陸側 0〜2.4m）
    float t = SeaParam.x;
    float tide = 0.7f * sin(t * 0.55f);
    float shoreDist = (ShoreZ(input.WorldPos.x) + tide) - input.WorldPos.z;
    float wetBand = 1.0f - smoothstep(1.8f, 2.4f, shoreDist);
    wetBand *= step(-1.0f, shoreDist);

    float3 wetSand = sandCol * float3(0.68f, 0.64f, 0.68f);
    // 濡れ砂に空色（HorizonCol）の艶やかな反射を乗せる
    wetSand = lerp(wetSand, HorizonCol.rgb * 0.85f, 0.22f);
    sandCol = lerp(sandCol, wetSand, wetBand);

    // 手前〜中距離のみ控えめなアニメ調キラキラ粒（スパークル）
    float dist = distance(CameraPosition.xyz, input.WorldPos);
    if (dist < 26.0f)
    {
        float spark = smoothstep(0.84f, 0.90f, texLuma) * (1.0f - smoothstep(16.0f, 26.0f, dist));
        sandCol += float3(0.28f, 0.26f, 0.20f) * spark;
    }

    sandCol *= daylight * input.Diffuse.rgb;

    // 遠景はフォグへ滑らかに馴染ませる
    float fog = smoothstep(FogStart * 1.5f, FogEnd * 2.5f, dist);
    sandCol = lerp(sandCol, FogColor.rgb, fog);

    return float4(saturate(sandCol), 1.0f);
}
