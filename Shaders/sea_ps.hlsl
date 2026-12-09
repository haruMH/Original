// 海面ピクセルシェーダー（タイトルの砂浜用）。波の揺れ・水深の色・波打ち際の泡・太陽の反射・遠景のフォグ馴染み。
// 水面は y=-1 の平面。海底は岸から沖へ SEA_SLOPE の傾きで深くなる(砂浜メッシュ=beach.cpp と同じ式)。
// 調整用: SEA_SLOPE/SHORE_Z は beach.cpp の定数と必ず揃える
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

// 岸線のZ座標(x によってうねる)。beach.cpp の ShoreZ と同じ式
float ShoreZ(float x)
{
    return SHORE_Z + 1.6f * sin(x * 0.13f) + 0.8f * sin(x * 0.31f + 1.3f);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    const float t = SeaParam.x;
    const float2 p = input.WorldPos.xz;

    // 波打ち際は潮の満ち引きで少し前後する
    const float tide = 0.7f * sin(t * 0.55f);
    float depth = (p.y - (ShoreZ(p.x) + tide)) * SEA_SLOPE;
    if (depth <= 0.0f) discard;

    // 大きなうねりは頂点シェーダー(sea_vs)が作った法線を使い、細かい波紋は控えめにしてセル調の面を保つ
    float2 d3 = normalize(float2( 0.9f, 0.4f));
    float2 d4 = normalize(float2(-0.2f, 0.8f));
    float2 g = 0.0f;
    g += d3 * cos(dot(p, d3) * 1.40f + t * 1.8f) * 1.40f * 0.008f;
    g += d4 * cos(dot(p, d4) * 2.40f + t * 2.4f) * 2.40f * 0.004f;
    float3 Nb = normalize(input.Normal);
    float3 N = normalize(float3(Nb.x - g.x, Nb.y, Nb.z - g.y));

    float3 V = normalize(CameraPosition.xyz - input.WorldPos);
    float fresRaw = pow(saturate(1.0f - dot(N, V)), 3.5f);
    float fres = lerp(0.06f, 0.85f, smoothstep(0.18f, 0.42f, fresRaw));

    // 昼夜の明るさ(空・光の強さに追従)
    float lum = dot(LightAmbient.rgb + LightDiffuse.rgb, float3(0.299f, 0.587f, 0.114f));
    float daylight = clamp(0.26f + 0.82f * lum, 0.26f, 1.15f);

    // セル調3トーン水深カラー: 浅瀬エメラルド → 中間セルリアン → 沖コバルト
    float3 shallow  = float3(0.32f, 0.90f, 0.88f);
    float3 midSea   = float3(0.10f, 0.62f, 0.90f);
    float3 deep     = float3(0.06f, 0.34f, 0.72f);
    float  band1    = smoothstep(0.35f, 0.55f, depth);
    float  band2    = smoothstep(1.60f, 2.20f, depth);
    float3 body     = lerp(shallow, midSea, band1);
    body            = lerp(body, deep, band2) * daylight;

    // トゥーン空反射(視線が低いほど地平線の色)
    float3 R = reflect(-V, N);
    float3 sky = lerp(HorizonCol.rgb, ZenithCol.rgb, smoothstep(0.05f, 0.55f, R.y));
    float3 col = lerp(body, sky, fres);

    // 太陽の反射(パキッと切り抜いたアニメ調のきらめき・帯)
    float3 L = normalize(SunDir.xyz);
    float rdl = saturate(dot(R, L));
    float spec = smoothstep(0.985f, 0.992f, rdl) * 1.4f + smoothstep(0.88f, 0.92f, rdl) * 0.18f;
    col += SunCol.rgb * spec * step(0.0f, L.y);

    // エッジの立った真っ白なセル調白波（フォーム）
    float edge = depth / SEA_SLOPE;                           // 岸からの距離(m)
    float sweep = sin(edge * 1.8f - t * 1.6f + sin(p.x * 0.7f) * 1.5f);
    float lines = smoothstep(0.68f, 0.78f, sweep) * (1.0f - smoothstep(1.2f, 5.2f, edge));
    float rim   = 1.0f - smoothstep(0.35f, 0.48f, edge);
    float crest = input.TexCoord.x;
    float calm  = input.TexCoord.y;
    float n1 = 0.5f + 0.5f * sin(p.x * 2.3f + t * 0.9f) * sin(p.y * 1.9f - t * 1.3f);
    float n2 = 0.5f + 0.5f * sin(p.x * 5.7f - t * 1.7f + p.y * 1.1f) * sin(p.y * 4.9f + t * 1.1f);
    float crestFoam = smoothstep(0.58f, 0.72f, crest) * smoothstep(0.42f, 0.56f, n1 * 0.6f + n2 * 0.4f) * calm;
    float foam  = saturate(max(max(lines, rim), crestFoam));
    col = lerp(col, float3(0.96f, 0.99f, 1.0f) * daylight, foam);

    // セル調コースティクス(浅瀬の光の網目)
    {
        float2 q = p * 0.55f;
        float2 ii = q;
        float c = 1.0f;
        float tt = t * 0.5f;
        [unroll]
        for (int n = 0; n < 3; ++n)
        {
            float t2 = tt * (1.0f - 3.5f / (n + 1.0f));
            ii = q + float2(cos(t2 - ii.x) + sin(t2 + ii.y), sin(t2 - ii.y) + cos(t2 + ii.x));
            c += 1.0f / length(float2(q.x / (sin(ii.x + t2) / 0.005f), q.y / (cos(ii.y + t2) / 0.005f)));
        }
        c = c / 3.0f;
        c = 1.17f - pow(abs(c), 1.4f);
        float caus = smoothstep(0.28f, 0.40f, saturate(pow(abs(c), 8.0f)));
        float shallowW = (1.0f - smoothstep(0.25f, 1.9f, depth)) * smoothstep(0.02f, 0.25f, depth);
        col += float3(0.82f, 1.0f, 0.95f) * caus * shallowW * 0.45f * daylight;
    }

    // 透明度: 岸際ほど透けて砂が見える。沖ほど不透明
    float alpha = smoothstep(0.0f, 0.12f, depth) * lerp(0.50f, 0.97f, saturate(depth / 2.5f));
    alpha = max(alpha, foam * 0.9f);

    // 遠景は地平線の色へ溶かす(水平線をなじませる)
    float dist = distance(CameraPosition.xyz, input.WorldPos);
    float fog = smoothstep(FogStart * 2.0f, FogEnd * 4.5f, dist);
    col = lerp(col, FogColor.rgb, fog);
    alpha = lerp(alpha, 1.0f, fog);

    return float4(col, alpha);
}
