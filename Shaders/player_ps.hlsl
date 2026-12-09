Texture2D    g_Texture   : register(t0);
Texture2D    g_ShadowMap : register(t2);
SamplerState g_Sampler   : register(s0);
SamplerComparisonState g_ShadowSampler : register(s1);

struct MATERIAL {
    float4 Ambient; float4 Diffuse; float4 Specular; float4 Emission;
    float Shininess; bool TextureEnable; float RimPower; float Dummy;
};
cbuffer MaterialBuffer : register(b3) { MATERIAL Material; }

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

cbuffer PointLightBuffer : register(b7) {
    float4 PLPosRadius[4];   // xyz: 位置, w: 届く半径
    float4 PLColor[4];       // rgb: 色, w: 強さ(0で無効)
}

struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

static const float2 kPoissonDisk4[4] = {
    float2(-0.94201624, -0.39906216),
    float2( 0.97484398,  0.75648377),
    float2(-0.09418410, -0.92938870),
    float2(-0.24188840,  0.99706507)
};

float4 main(PS_INPUT input) : SV_TARGET
{
    float4 color = input.Diffuse;

    if (Material.TextureEnable)
    {
        float4 tex = g_Texture.Sample(g_Sampler, input.TexCoord);
        if (Material.Dummy > 0.0f && tex.a < Material.Dummy) discard;
        if (tex.r + tex.g + tex.b > 0.01f)
            color = tex * input.Diffuse;
    }

    // 白飛び防止・アニメ調の発色補正（コントラスト微増＋彩度1.12倍）
    float3 baseCol = pow(max(color.rgb, 1e-4f), 1.12f);
    float luma = dot(baseCol, float3(0.299f, 0.587f, 0.114f));
    baseCol = saturate(lerp(float3(luma, luma, luma), baseCol, 1.12f));

    if (LightEnablePacked.x != 0)
    {
        // 4点PCFソフトシャドウ
        float shadow = 1.0f;
        float3 proj = input.LightSpacePos.xyz / input.LightSpacePos.w;
        proj.x =  proj.x * 0.5f + 0.5f;
        proj.y = -proj.y * 0.5f + 0.5f;
        if (proj.x >= 0.0f && proj.x <= 1.0f &&
            proj.y >= 0.0f && proj.y <= 1.0f &&
            proj.z >= 0.0f && proj.z <= 1.0f)
        {
            float bias = 0.0025f;
            float filterRadius = 2.0f / 2048.0f;
            float sum = 0.0f;
            [unroll]
            for (int i = 0; i < 4; ++i) {
                sum += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler,
                           proj.xy + kPoissonDisk4[i] * filterRadius, proj.z - bias);
            }
            shadow = sum * 0.25f;
        }

        float3 N = normalize(input.Normal);
        float3 L = normalize(-LightDirection.xyz);
        float3 V = normalize(CameraPosition.xyz - input.WorldPos);

        // 柔らかい2段階アニメ調トゥーン（黒ずまない寒色寄りの影）
        float NdotL = dot(N, L);
        float toonBand = smoothstep(-0.10f, 0.18f, NdotL);
        float shadowFactor = lerp(0.78f, 1.0f, shadow);
        float lit = toonBand * shadowFactor;

        float3 shadowTint = float3(0.72f, 0.70f, 0.78f);
        float3 litColor   = lerp(shadowTint, float3(1.0f, 1.0f, 1.0f), lit);

        // 控えめなリムライト
        float rim = pow(1.0f - saturate(dot(N, V)), 3.2f) * 0.16f;
        float3 rimColor = float3(0.95f, 0.96f, 1.0f) * rim;

        // ポイントライト
        float3 plSum = float3(0.0f, 0.0f, 0.0f);
        [unroll]
        for (int p = 0; p < 4; ++p)
        {
            float strength = PLColor[p].w;
            if (strength <= 0.001f) continue;
            float3 toL = PLPosRadius[p].xyz - input.WorldPos;
            float d = length(toL);
            float radius = PLPosRadius[p].w;
            if (d < radius)
            {
                float att = 1.0f - saturate(d / radius);
                att = att * att;
                float ndl = saturate(dot(N, toL / max(d, 0.0001f))) * 0.6f + 0.4f;
                plSum += PLColor[p].rgb * (strength * att * ndl * 0.65f);
            }
        }

        float3 finalRgb = baseCol * litColor + rimColor + baseCol * plSum + Material.Emission.rgb;
        // ハイライトのソフト圧縮（白飛び防止）
        color.rgb = finalRgb / (1.0f + finalRgb * 0.12f);

        // フォグ
        float dist = distance(CameraPosition.xyz, input.WorldPos);
        float fogFactor = saturate((dist - FogStart) / max(FogEnd - FogStart, 0.001f));
        color.rgb = lerp(color.rgb, FogColor.rgb, fogFactor);
    }
    else
    {
        color.rgb = baseCol + Material.Emission.rgb;
    }

    color.rgb = saturate(color.rgb);
    return color;
}
