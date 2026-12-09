// 海面ピクセルシェーダー（タイトルの砂浜用）。アニメ調の鮮やかな海:
//   水深の4段グラデーション / 空と雲の反射(環境マッピング) / 細かい波の法線 / 波頭の透け光(サブサーフェス風)
//   / 太陽のきらめきと星形の光芒 / レース状の泡 / 着水の波紋(最大8か所)
// 水面は beach.cpp の WATER_Y 付近の平面。海底は岸から沖へ SEA_SLOPE の傾きで深くなる(砂浜メッシュと同じ式)。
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
    float4 Ripple[8];   // xy: 波紋の中心(x,z), z: 経過秒, w: 有効なら1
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

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1, 0));
    float c = Hash21(i + float2(0, 1));
    float d = Hash21(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// ノイズの傾き(細かい波の法線用)
float2 NoiseGrad(float2 p)
{
    const float e = 0.35f;
    float n0 = ValueNoise(p);
    return float2(ValueNoise(p + float2(e, 0.0f)) - n0, ValueNoise(p + float2(0.0f, e)) - n0) / e;
}

float Fbm3(float2 p)
{
    float v = 0.5f * ValueNoise(p);
    p = p * 2.03f + 17.1f;
    v += 0.25f * ValueNoise(p);
    p = p * 2.03f + 17.1f;
    v += 0.125f * ValueNoise(p);
    return v / 0.875f;
}

// 水面に映る空と雲。sky_ps.hlsl の空と同じ作りの軽量版（雲の縁はくっきりさせてアニメ調に）
float3 SkyColor(float3 R, float3 L, float t, float cloudLight)
{
    float up = saturate(R.y);
    float3 sky = lerp(HorizonCol.rgb, ZenithCol.rgb, pow(up, 0.45f));
    float sd = saturate(dot(R, L));
    sky += SunCol.rgb * pow(sd, 5.0f) * 0.35f;

    if (R.y > 0.0f)
    {
        float2 uv = R.xz / (R.y + 0.14f) * 0.85f + float2(t * 0.012f, t * 0.005f);
        float n = Fbm3(uv);
        float cover = smoothstep(0.50f, 0.64f, n) * smoothstep(0.0f, 0.18f, R.y);
        float shade = lerp(1.0f, 0.80f, smoothstep(0.62f, 0.85f, n));
        float3 cloud = float3(1.0f, 0.99f, 0.97f) * cloudLight * shade + SunCol.rgb * pow(sd, 8.0f) * 0.45f;
        sky = lerp(sky, cloud, cover * 0.95f);
    }
    return sky;
}

float4 main(PS_INPUT input) : SV_TARGET
{
    const float t = SeaParam.x;
    const float2 p = input.WorldPos.xz;

    // 波打ち際は潮の満ち引きで少し前後する
    const float tide = 0.7f * sin(t * 0.55f);
    float depth = (p.y - (ShoreZ(p.x) + tide)) * SEA_SLOPE;
    if (depth <= 0.0f) discard;

    const float dist = distance(CameraPosition.xyz, input.WorldPos);
    const float detailFade = 1.0f - smoothstep(25.0f, 80.0f, dist);

    // 大きなうねりは頂点シェーダー(sea_vs)の法線。細かい波はノイズの傾きを2層、別方向へ流して足す
    float3 Nb = normalize(input.Normal);
    float2 g = NoiseGrad(p * 0.9f + float2(t * 0.35f, t * 0.22f)) * 0.07f
             + NoiseGrad(p * 2.1f + float2(-t * 0.5f, t * 0.31f)) * 0.045f;
    g *= detailFade;
    float3 N = normalize(float3(Nb.x - g.x, Nb.y, Nb.z - g.y));

    float3 V = normalize(CameraPosition.xyz - input.WorldPos);
    float fresRaw = pow(saturate(1.0f - dot(N, V)), 3.5f);
    float fres = lerp(0.08f, 0.70f, smoothstep(0.15f, 0.55f, fresRaw));

    // 昼夜の明るさ(空・光の強さに追従)。下限を上げて、暗い時間でも海が沈みすぎないようにする
    float lum = dot(LightAmbient.rgb + LightDiffuse.rgb, float3(0.299f, 0.587f, 0.114f));
    float daylight = clamp(0.40f + 0.80f * lum, 0.40f, 1.15f);

    // ---- 水深の色: 浅瀬エメラルド → セルリアン → コバルト → 沖の深い青 ----
    float3 shallow = float3(0.42f, 0.98f, 0.84f);
    float3 mid     = float3(0.06f, 0.70f, 0.96f);
    float3 deep    = float3(0.03f, 0.36f, 0.82f);
    float3 abyss   = float3(0.02f, 0.20f, 0.62f);
    float3 body = lerp(shallow, mid, smoothstep(0.25f, 0.95f, depth));
    body = lerp(body, deep, smoothstep(1.3f, 2.8f, depth));
    body = lerp(body, abyss, smoothstep(3.8f, 6.5f, depth));
    // 色の切り替わりに薄い明るい帯（アニメの塗り分け）。ノイズで途切れさせて不自然な直線を避ける
    float bandMask = 0.5f + 0.5f * ValueNoise(p * 0.6f + float2(t * 0.10f, 0.0f));
    float band = (1.0f - smoothstep(0.0f, 0.06f, abs(depth - 0.95f))) + 0.6f * (1.0f - smoothstep(0.0f, 0.08f, abs(depth - 2.8f)));
    body += float3(0.25f, 0.45f, 0.40f) * band * bandMask * 0.22f;
    body *= daylight;

    // ---- 波頭の透け光（波の山に光が通って明るいターコイズになる）----
    float crest = input.TexCoord.x;
    float calm  = input.TexCoord.y;
    float sss = smoothstep(0.10f, 0.70f, crest) * calm;
    body += float3(0.12f, 0.95f, 0.78f) * sss * 0.40f * daylight;

    // ---- 空と雲の反射（環境マッピング）----
    float3 R = reflect(-V, N);
    R.y = abs(R.y);   // 波の傾きで下向きになった反射も空側へ折り返す
    float3 L = normalize(SunDir.xyz);
    float cloudLight = clamp(0.55f + 0.70f * lum, 0.60f, 1.25f);
    float3 sky = SkyColor(R, L, t, cloudLight);
    float3 col = lerp(body, sky, fres);

    // ---- 太陽のきらめき: 反射の通り道に、ノイズで切り抜いた粒と、瞬く十字の光芒 ----
    float rdl = saturate(dot(R, L));
    float sunPath = smoothstep(0.82f, 0.975f, rdl);
    float n3 = ValueNoise(p * 3.2f + float2(t * 0.9f, -t * 0.6f));
    float n4 = ValueNoise(p * 5.7f + float2(-t * 0.7f, t * 0.8f));
    float glint = smoothstep(0.60f, 0.76f, n3 * 0.6f + n4 * 0.4f) * sunPath;
    float sunDisk = smoothstep(0.9930f, 0.9975f, rdl);
    float2 sc = p * 1.8f;
    float2 cid = floor(sc);
    float2 cf = frac(sc) - 0.5f;
    float hh = Hash21(cid);
    float tw = pow(saturate(sin(t * (1.4f + hh * 2.2f) + hh * 40.0f)), 6.0f);
    float star = (exp(-abs(cf.x) * 24.0f) * exp(-abs(cf.y) * 4.5f) + exp(-abs(cf.y) * 24.0f) * exp(-abs(cf.x) * 4.5f))
               * step(0.62f, hh) * tw * detailFade;
    col += SunCol.rgb * (glint * 1.8f + sunDisk * 1.2f + star * sunPath * 1.6f) * step(0.0f, L.y);

    // ---- 泡: 波頭と岸の白い線。縁をノイズでレース状に崩す ----
    float edge = depth / SEA_SLOPE;                                      // 岸からの距離(m)
    float wob = sin(p.x * 0.7f + t * 0.5f) * 0.35f + sin(p.x * 1.9f - t * 0.8f) * 0.15f;
    float sweep = sin((edge + wob) * 1.6f - t * 1.4f);
    float lace = ValueNoise(p * 2.5f + float2(t * 0.2f, 0.0f));
    float lines = smoothstep(0.62f, 0.74f, sweep) * (1.0f - smoothstep(1.5f, 6.5f, edge)) * smoothstep(0.22f, 0.45f, lace + 0.25f);
    float rim   = 1.0f - smoothstep(0.30f, 0.55f, edge + wob * 0.3f);
    float lacec = ValueNoise(p * 1.8f + float2(t * 0.3f, -t * 0.2f)) * 0.6f + ValueNoise(p * 4.6f - t * 0.5f) * 0.4f;
    float crestFoam = smoothstep(0.55f, 0.70f, crest) * smoothstep(0.38f, 0.55f, lacec) * calm;
    float foam = saturate(max(max(lines, rim), crestFoam));
    float3 foamCol = float3(0.97f, 1.0f, 1.0f) * daylight;
    col = lerp(col, foamCol, foam);

    // ---- セル調コースティクス(浅瀬の光の網目) ----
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
    float alpha = smoothstep(0.0f, 0.12f, depth) * lerp(0.55f, 0.97f, saturate(depth / 2.5f));
    alpha = max(alpha, foam * 0.9f);

    // ---- 着水の波紋: 中心の白いしぶき跡・広がる3重の輪(縁は揺らす)・輪の内側の水色の水の輪（最大8か所）----
    [unroll]
    for (int ri = 0; ri < 8; ++ri)
    {
        float4 rp = Ripple[ri];
        if (rp.w > 0.5f)
        {
            float age = rp.z;
            float r = distance(p, rp.xy);
            float edgeN = ValueNoise(p * 3.0f + age * 2.0f) * 0.14f;
            float ring = 0.0f;
            float wash = 0.0f;
            [unroll]
            for (int k = 0; k < 3; ++k)
            {
                float radius = age * 5.5f - k * 1.4f;
                if (radius > 0.0f)
                {
                    ring = max(ring, 1.0f - smoothstep(0.14f, 0.45f, abs(r - radius + edgeN)));
                    ring = max(ring, 0.7f * (1.0f - smoothstep(0.03f, 0.10f, abs(r - (radius - 0.45f)))));
                    wash = max(wash, smoothstep(radius, radius - 1.2f, r));
                }
            }
            float fade = saturate(1.0f - age / 3.2f);
            float disc = (1.0f - smoothstep(0.0f, 0.8f + age * 2.5f, r)) * saturate(1.0f - age * 2.5f);
            ring = saturate(ring * fade + disc);
            col = lerp(col, float3(0.55f, 1.0f, 0.98f) * daylight, wash * fade * 0.30f);
            col = lerp(col, foamCol, ring);
            alpha = max(alpha, max(ring, wash * fade * 0.55f));
        }
    }

    // ---- 遠景は地平線の色へ溶かす（水平線をなじませる）。太陽側は水平線がほんのり光る ----
    float fog = smoothstep(FogStart * 2.0f, FogEnd * 4.5f, dist);
    col = lerp(col, FogColor.rgb, fog);
    col += SunCol.rgb * 0.06f * fog * step(0.0f, L.y);
    alpha = lerp(alpha, 1.0f, fog);

    return float4(col, alpha);
}
