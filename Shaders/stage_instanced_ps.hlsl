// =================================================================
// stage_instanced_ps.hlsl
// 拠点外（ステージ・戦闘側）のインスタンス描画用ピクセルシェーダー。
// instanced_ps.hlsl と同じ入力・定数で、テクスチャ番号（TextureIndex）から物体の種類を判別して専用の表現を足す:
//   敵(0)      … 内側のフレネル発光・足元ほど暗い立体感
//   壁/柵(2-8) … ワールド座標ノイズの汚れ・足元の湿り・上面の苔
//   地面(9)    … 石畳の色むら・上面のざらつき
// 値は TextureIndex だけで決まり C++ 側の変更は不要（描画側は拠点以外のシーンでのみこのシェーダーに差し替える）。
// 次世代グラフィック（Poissonソフトシャドウ、PBRフレネル、ハイトフォグ）統合版
// =================================================================

Texture2DArray g_TextureArray : register(t0);
Texture2D      g_ShadowMap    : register(t2);
SamplerState   g_Sampler      : register(s0);
SamplerComparisonState g_ShadowSampler : register(s1);

struct MATERIAL {
    float4 Ambient;
    float4 Diffuse;
    float4 Specular;
    float4 Emission;
    float  Shininess;
    bool   TextureEnable;
    float  RimPower;
    float  Dummy;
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
    float  TextureIndex  : TEXCOORD3; // 頂点シェーダーから渡されるテクスチャ配列インデックス
    float3 Emissive      : TEXCOORD4; // 頂点シェーダーから渡される自発光
};

// Poisson Disk 16点サンプリング定数
// 先頭4点は上下左右に散らした「下見用」。半影判定の早期打ち切りに使う
static const float2 kPoissonDisk[16] = {
    float2(-0.94201624, -0.39906216),
    float2( 0.97484398,  0.75648377),
    float2(-0.09418410, -0.92938870),
    float2(-0.24188840,  0.99706507),
    float2( 0.94558609, -0.76890725),
    float2( 0.34495938,  0.29387760),
    float2(-0.91588581,  0.45771432),
    float2(-0.81544232, -0.87912464),
    float2(-0.38277543,  0.27676845),
    float2( 0.44323325, -0.97511554),
    float2( 0.53742981, -0.47373420),
    float2(-0.26496911, -0.41893023),
    float2( 0.79197514,  0.19090188),
    float2(-0.81409955,  0.91437590),
    float2( 0.19984126,  0.78641367),
    float2( 0.14383161, -0.14100790)
};

// ワールド座標のバリューノイズ（0〜1）。壁の汚れ・苔・地面の色むらに使う
float Hash3(float3 p)
{
    p = frac(p * 0.3183099f + 0.1f);
    p *= 17.0f;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}
float VNoise(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float n000 = Hash3(i),                    n100 = Hash3(i + float3(1, 0, 0));
    float n010 = Hash3(i + float3(0, 1, 0)),  n110 = Hash3(i + float3(1, 1, 0));
    float n001 = Hash3(i + float3(0, 0, 1)),  n101 = Hash3(i + float3(1, 0, 1));
    float n011 = Hash3(i + float3(0, 1, 1)),  n111 = Hash3(i + float3(1, 1, 1));
    return lerp(lerp(lerp(n000, n100, f.x), lerp(n010, n110, f.x), f.y),
                lerp(lerp(n001, n101, f.x), lerp(n011, n111, f.x), f.y), f.z);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    // 物体の種類（TextureIndex は インスタンスごとに一定なので分岐は画素間で揃う）
    const bool isEnemy  = input.TextureIndex < 0.5f;
    const bool isWall   = input.TextureIndex > 1.5f && input.TextureIndex < 8.5f;
    const bool isGround = input.TextureIndex > 8.5f;
    float3 nrm = normalize(input.Normal);

    float4 color = float4(1.0f, 1.0f, 1.0f, 1.0f);

    if (Material.TextureEnable)
    {
        // Texture2DArray から指定のスライス番号（input.TextureIndex）をサンプリング
        float4 tex = g_TextureArray.Sample(g_Sampler, float3(input.TexCoord, input.TextureIndex));
        if (tex.r + tex.g + tex.b > 0.01f)
            color = tex;
    }

    // ── 種類別の素材表現（ライティング前のアルベド色を加工） ──
    float surfDetail = 0.0f;   // 壁・地面のざらつき量（後のスペキュラ抑制に使う）
    if (isWall || isGround)
    {
        float nLarge = VNoise(input.WorldPos * 0.45f);
        float nFine  = VNoise(input.WorldPos * 3.2f);
        float nGrain = VNoise(input.WorldPos * 11.0f);
        float tone = lerp(0.84f, 1.10f, nFine) * lerp(0.92f, 1.06f, nGrain);
        color.rgb *= tone;
        surfDetail = nFine;
        if (isWall)
        {
            // 足元ほど湿って暗く、緑がかる
            float damp = saturate(1.0f - (input.WorldPos.y + 1.0f) * 0.55f);
            color.rgb = lerp(color.rgb, color.rgb * float3(0.62f, 0.74f, 0.58f), damp * smoothstep(0.25f, 0.75f, nLarge));
            // 上向きの面に苔
            float moss = smoothstep(0.55f, 0.90f, nrm.y) * smoothstep(0.40f, 0.70f, nLarge);
            color.rgb = lerp(color.rgb, float3(0.20f, 0.34f, 0.14f) * (0.8f + 0.5f * nGrain), moss * 0.55f);
        }
        else
        {
            // 地面: 広い範囲の色むら（砂利・土の混じり）
            color.rgb = lerp(color.rgb, color.rgb * float3(0.86f, 0.80f, 0.70f), smoothstep(0.35f, 0.75f, nLarge) * 0.45f);
        }
    }
    else if (isEnemy)
    {
        // 下側ほど少し暗くして立体感を出す
        color.rgb *= lerp(0.80f, 1.0f, nrm.y * 0.5f + 0.5f);
    }

    bool LightEnable = (LightEnablePacked.x != 0);

    if (LightEnable)
    {
        // ── 1. Poisson Disk 高品質ソフトシャドウ ──
        float shadow = 1.0f;
        float3 proj = input.LightSpacePos.xyz / input.LightSpacePos.w;
        proj.x =  proj.x * 0.5f + 0.5f;
        proj.y = -proj.y * 0.5f + 0.5f;

        if (proj.x >= 0.0f && proj.x <= 1.0f &&
            proj.y >= 0.0f && proj.y <= 1.0f &&
            proj.z >= 0.0f && proj.z <= 1.0f)
        {
            float bias = 0.0025f;
            float filterRadius = 2.2f / 2048.0f;
            float sum = 0.0f;

            // まず4点だけ見て、全部影/全部日向なら半影ではないので残り12点を省略（大半の画素はここで終わる）
            [unroll]
            for (int i = 0; i < 4; ++i) {
                sum += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler,
                           proj.xy + kPoissonDisk[i] * filterRadius, proj.z - bias);
            }
            float rawShadow = sum * 0.25f;
            if (sum > 0.001f && sum < 3.999f)
            {
                [unroll]
                for (int j = 4; j < 16; ++j) {
                    sum += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler,
                               proj.xy + kPoissonDisk[j] * filterRadius, proj.z - bias);
                }
                rawShadow = sum / 16.0f;
            }
            shadow = lerp(0.28f, 1.0f, smoothstep(0.15f, 0.85f, rawShadow));
        }

        // ── 2. ベクトル定義 ──
        float3 N = nrm;
        float3 L = normalize(-LightDirection.xyz);
        float3 viewDir = normalize(CameraPosition.xyz - input.WorldPos);
        
        // ── 3. トゥーン階調ライティング & 擬似GI（半球アンビエント） ──
        float rawNdotL = dot(N, L);
        float diffuse = max(rawNdotL, 0.0f);
        
        // 滑らかでジャギーのないトゥーン階調化 (smoothstep補間)
        float toonDiff;
        if (diffuse > 0.35f) {
            toonDiff = lerp(0.65f, 1.00f, smoothstep(0.76f, 0.82f, diffuse));
        } else {
            toonDiff = lerp(0.28f, 0.65f, smoothstep(0.33f, 0.38f, diffuse));
        }

        // サブサーフェイス・スキャッタリング（SSS）風の明暗境界の血色感（ターミネーターラインの温かみ）
        float sssMask = smoothstep(0.26f, 0.35f, diffuse) * (1.0f - smoothstep(0.35f, 0.45f, diffuse));
        float3 sssColor = float3(1.0f, 0.38f, 0.20f) * sssMask * 0.28f;

        // 半球ライティング（天空光＋地面照り返し擬似GI）
        float hemiFactor = N.y * 0.5f + 0.5f; // 0.0(真下) 〜 1.0(真上)
        // 天空光の色味を空(フォグ)の色相へ少し寄せ、空色が物体にかかるようにする
        float3 fogHue = FogColor.rgb / max(max(FogColor.r, max(FogColor.g, FogColor.b)), 0.001f);
        float3 skyLight    = LightAmbient.rgb * lerp(float3(0.95f, 1.05f, 1.30f), 0.55f + 0.9f * fogHue, 0.30f);
        float3 groundLight = LightAmbient.rgb * float3(1.20f, 1.05f, 0.85f); // 暖かみのある地面バウンス光
        float3 hemiAmbient = lerp(groundLight, skyLight, hemiFactor);

        // 影面の色彩補正（濁った黒を解消し、青紫がかったリッチなセル影に）
        float3 shadowTint = float3(0.70f, 0.75f, 0.95f);
        float4 diffC = toonDiff * LightDiffuse * Material.Diffuse;
        float4 ambC  = float4(hemiAmbient, 1.0f) * Material.Ambient;
        
        // 影が落ちている部分にもアンビエント照り返しを反映
        float3 shadowFinal = lerp(shadowTint * 0.32f, float3(1.0f, 1.0f, 1.0f), shadow);
        float4 lighting = saturate(diffC * float4(shadowFinal, 1.0f) + ambC + float4(sssColor * shadow, 0.0f));

        // ── 点光源（焚き火など）。saturate の後に足すのでHDRとしてブルームにも乗る ──
        [unroll]
        for (int pli = 0; pli < 4; ++pli)
        {
            if (PLColor[pli].w <= 0.001f) continue;
            float3 toP = PLPosRadius[pli].xyz - input.WorldPos;
            float pd2 = dot(toP, toP);
            if (pd2 >= PLPosRadius[pli].w * PLPosRadius[pli].w) continue; // 届かない画素は sqrt 以降を省略
            float pd = sqrt(pd2);
            float att = saturate(1.0f - pd / PLPosRadius[pli].w);
            att *= att;
            float ndlP = saturate(dot(N, toP / max(pd, 0.001f))) * 0.75f + 0.25f;
            lighting.rgb += PLColor[pli].rgb * PLColor[pli].w * att * ndlP;
        }

        // ── 4. PBR調 GGX & フレネルハイライト & 床面光沢 ──
        float NdotV = saturate(dot(N, viewDir));
        float fresnel = pow(1.0f - NdotV, 3.5f) * 0.5f;

        // 床面（上向き平面 N.y > 0.7）のフレネル光沢・ツルツル反射
        if (N.y > 0.70f) {
            float floorFresnel = pow(1.0f - NdotV, 3.5f);
            float3 floorGazeLight = skyLight * floorFresnel * 0.40f;
            lighting.rgb += floorGazeLight * shadow;
        }

        float4 specC = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (Material.Shininess > 0.1f) {
            float3 H = normalize(L + viewDir);
            float NdotH = saturate(dot(N, H));
            float spec = pow(NdotH, Material.Shininess * 1.5f);
            spec = smoothstep(0.08f, 0.70f, spec);
            specC = spec * Material.Specular * (1.0f + fresnel);
            if (isWall || isGround) specC *= lerp(0.35f, 0.75f, surfDetail);   // 石はつや消し寄り
        }

        // リムライティング（シネマティックな輪郭バックライト ＆ 属性オーラグロー）
        float4 rimC = float4(0.0f, 0.0f, 0.0f, 0.0f);
        if (Material.RimPower > 0.1f) {
            float rim = 1.0f - max(dot(viewDir, N), 0.0f);
            rim = pow(saturate(rim), Material.RimPower);
            rim = smoothstep(0.35f, 0.80f, rim);
            
            float3 rimColor = (Material.Emission.r + Material.Emission.g + Material.Emission.b > 0.1f)
                            ? Material.Emission.rgb * 1.4f
                            : Material.Specular.rgb * 0.8f + float3(0.20f, 0.25f, 0.35f);
            rimC = float4(rimColor * rim, 1.0f);
        }

        color = (color * lighting) + (specC * shadow);

        // 暗所の脱色＋青寄せ（光量が少ないほど素材の彩度が落ちる）
        float lightLum = dot(LightAmbient.rgb + LightDiffuse.rgb, float3(0.299f, 0.587f, 0.114f));
        float nightAmt = 1.0f - smoothstep(0.30f, 0.90f, lightLum);
        float colLum = dot(color.rgb, float3(0.299f, 0.587f, 0.114f));
        color.rgb = lerp(color.rgb, colLum * float3(0.80f, 0.92f, 1.25f), nightAmt * 0.55f);
        color.rgb += (rimC * shadow).rgb;

        // 敵: 輪郭沿いに本体色が内側から光るフレネル発光（背景に埋もれず読み取りやすい）
        if (isEnemy)
        {
            float3 hue = color.rgb / max(max(color.r, max(color.g, color.b)), 0.001f);
            color.rgb += hue * fresnel * 0.55f * lerp(0.4f, 1.0f, shadow);
        }

        // ── 5. ボリュメトリック調ハイトフォグ & 大気散乱 ──
        float dist = distance(CameraPosition.xyz, input.WorldPos);
        float distFog = saturate((dist - FogStart) / max(FogEnd - FogStart, 0.001f));

        float heightAboveGround = max(0.0f, input.WorldPos.y - (-1.0f));
        float heightFog = exp(-heightAboveGround * 0.20f);
        float totalFog = saturate(distFog * 0.65f + distFog * heightFog * 0.55f);

        float sunScatter = pow(max(dot(viewDir, L), 0.0f), 6.0f);
        float3 finalFogColor = lerp(FogColor.rgb, LightDiffuse.rgb * 1.15f, sunScatter * 0.35f);

        color.rgb = lerp(color.rgb, finalFogColor, totalFog);
    }

    color.rgb += input.Emissive;
    color += Material.Emission;
    color.a = 1.0f;
    return color;
}
