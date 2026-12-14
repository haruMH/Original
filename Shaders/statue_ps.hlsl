// 鍛冶場の像専用。光・影・点光源・フォグの考え方は pixelShader.hlsl と合わせ、
// テクスチャの色で「石 / 金 / 魔法文字(水色)」を見分けて質感を変える。
// 調整用の値は下の定数。Material.Dummy には明滅用の経過秒数が入る。
static const float STONE_RIM     = 0.35f;   // 石の縁の光の強さ
static const float GOLD_SPECULAR = 1.6f;    // 金の照り返しの強さ
static const float RUNE_GLOW     = 1.1f;    // 魔法文字の発光の強さ(1を超える分はブルームに乗る)
static const float RUNE_SPEED    = 1.6f;    // 明滅の速さ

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
    float4 PLPosRadius[4];
    float4 PLColor[4];
}

struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

static const float2 kShadowOffsets[8] = {
    float2(-0.942f, -0.399f), float2( 0.975f,  0.756f), float2(-0.094f, -0.929f), float2(-0.242f,  0.997f),
    float2( 0.946f, -0.769f), float2( 0.345f,  0.294f), float2(-0.916f,  0.458f), float2( 0.144f, -0.141f)
};

float SampleShadow(float4 lightSpacePos)
{
    float3 proj = lightSpacePos.xyz / lightSpacePos.w;
    proj.x =  proj.x * 0.5f + 0.5f;
    proj.y = -proj.y * 0.5f + 0.5f;

    float result = 1.0f;   // 影の地図の外は日向
    if (all(proj >= 0.0f) && all(proj <= 1.0f))
    {
        float sum = 0.0f;
        [unroll]
        for (int i = 0; i < 8; ++i)
            sum += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler, proj.xy + kShadowOffsets[i] * (2.2f / 2048.0f), proj.z - 0.0025f);
        result = smoothstep(0.1f, 0.9f, sum / 8.0f);
    }
    return result;
}

float4 main(PS_INPUT input) : SV_TARGET
{
    float3 albedo = input.Diffuse.rgb;
    if (Material.TextureEnable)
        albedo *= g_Texture.Sample(g_Sampler, input.TexCoord).rgb;

    // 素材の見分け: 水色は魔法文字、赤みが青よりはっきり強ければ金、それ以外は石
    float rune = smoothstep(0.07f, 0.24f, min(albedo.g, albedo.b) - albedo.r);
    float warm = (albedo.r - albedo.b) / max(albedo.r, 0.001f);
    float gold = smoothstep(0.22f, 0.36f, warm) * (1.0f - rune);

    if (LightEnablePacked.x == 0)
        return float4(albedo, 1.0f);

    float3 N = normalize(input.Normal);
    float3 L = normalize(-LightDirection.xyz);
    float3 V = normalize(CameraPosition.xyz - input.WorldPos);
    float3 H = normalize(L + V);
    float shadow = SampleShadow(input.LightSpacePos);

    float NdotL = dot(N, L);
    float NdotV = saturate(dot(N, V));
    float NdotH = saturate(dot(N, H));

    // なめらかな2階調。影の境目は少し暖色にして石の硬さを和らげる
    float lit = smoothstep(-0.15f, 0.65f, NdotL) * shadow;
    float terminator = saturate(1.0f - abs(NdotL - 0.2f) * 3.5f) * shadow;

    float up = N.y * 0.5f + 0.5f;
    float3 ambient = LightAmbient.rgb * lerp(float3(1.00f, 0.90f, 0.80f), float3(0.90f, 1.00f, 1.22f), up);
    // 足元ほど少し暗くして、地面に据わって見えるようにする
    float baseAo = lerp(0.78f, 1.0f, saturate((input.WorldPos.y + 0.8f) / 1.6f));

    float3 lighting = saturate(ambient * lerp(0.85f, 1.0f, up)
                             + LightDiffuse.rgb * lit * 0.78f
                             + float3(0.10f, 0.05f, 0.02f) * terminator) * baseAo;

    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        if (PLColor[i].w <= 0.001f) continue;
        float3 toP = PLPosRadius[i].xyz - input.WorldPos;
        float d = length(toP);
        float att = saturate(1.0f - d / PLPosRadius[i].w);
        lighting += PLColor[i].rgb * PLColor[i].w * att * att * (saturate(dot(N, toP / max(d, 0.001f))) * 0.75f + 0.25f);
    }

    float3 color = albedo * lighting;

    // 石: 弱い艶 / 金: 色の付いた鋭い照り返しと、空と地面の映り込み
    float stone = (1.0f - gold) * (1.0f - rune);
    color += LightDiffuse.rgb * pow(NdotH, 40.0f) * 0.18f * stone * shadow;

    float3 R = reflect(-V, N);
    float3 env = lerp(float3(0.30f, 0.20f, 0.10f), float3(0.75f, 0.85f, 1.05f), smoothstep(-0.3f, 0.6f, R.y));
    float3 goldTint = albedo * 1.35f;
    float3 goldSpec = goldTint * LightDiffuse.rgb * pow(NdotH, 48.0f) * GOLD_SPECULAR * shadow
                    + goldTint * env * LightAmbient.rgb * 0.45f;
    color += goldSpec * gold;

    // 縁の光: 空側は冷たく、太陽側は暖かく
    float rim = pow(1.0f - NdotV, 3.0f);
    float3 rimColor = lerp(float3(0.45f, 0.62f, 0.95f), float3(1.0f, 0.82f, 0.55f), saturate(NdotL));
    color += rimColor * rim * STONE_RIM * saturate(LightDiffuse.rgb + LightAmbient.rgb) * (0.4f + 0.6f * up) * (1.0f - rune);

    // フォグ(本体だけ。発光は後から足して遠くでも見えるようにする)
    float dist = distance(CameraPosition.xyz, input.WorldPos);
    float fog = saturate((dist - FogStart) / max(FogEnd - FogStart, 0.001f));
    color = lerp(color, FogColor.rgb, fog);

    // 魔法文字: 下から上へ光が流れるように明滅する
    float wave = 0.5f + 0.5f * sin(Material.Dummy * RUNE_SPEED - input.WorldPos.y * 1.7f);
    float3 runeColor = lerp(float3(0.15f, 0.75f, 1.0f), albedo, 0.35f);
    color = lerp(color, albedo, rune);
    color += runeColor * rune * RUNE_GLOW * (0.35f + 0.65f * wave) * (1.0f - fog * 0.6f);

    return float4(color, 1.0f);
}
