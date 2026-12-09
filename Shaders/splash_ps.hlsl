// 水しぶき専用ピクセルシェーダー（SplashSystem 用）。マテリアルの値で描くものを切り替える:
//   Shininess = 種類 (0=しずく / 1=霧 / 2=水柱 / 3=王冠 / 4=水の筋)
//   Diffuse.rgb = 色(しずく・霧), Diffuse.a = 全体の不透明度
//   Specular.x = 進み具合(0〜1), Specular.y = 個体ごとの乱数, Specular.z = 水の筋の根元から消えていく位置(0〜1)
// 頂点は vertexShader.cso を使う（TexCoord は しずく/霧=板の0〜1, 水柱/王冠/筋=横(角度)×縦(根元0→先端1)）
// 絵づくり: アニメ調の水。半透明の青い体 + 2段のセル陰影 + 縁と縦筋の白線 + 千切れる縁の白

struct MATERIAL_S {
    float4 Ambient;
    float4 Diffuse;
    float4 Specular;
    float4 Emission;
    float  Shininess;
    bool   TextureEnable;
    float  RimPower;
    float  Dummy;
};
cbuffer MaterialBuffer : register(b3) { MATERIAL_S Material; }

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

struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

// x 方向に period で繋がる値ノイズ（筒の継ぎ目が出ないように）
float PNoise(float2 p, float period)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float x0 = fmod(i.x, period), x1 = fmod(i.x + 1.0f, period);
    float a = Hash21(float2(x0, i.y));
    float b = Hash21(float2(x1, i.y));
    float c = Hash21(float2(x0, i.y + 1.0f));
    float d = Hash21(float2(x1, i.y + 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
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

// アニメ調の水の体の色: 影(濃い青) → 中間(水色) → 日向(ほぼ白)。段の境目はくっきり
float3 CelWater(float lit, float v)
{
    const float3 deep  = float3(0.10f, 0.46f, 0.85f);
    const float3 mid   = float3(0.34f, 0.82f, 1.00f);
    const float3 light = float3(0.88f, 0.99f, 1.00f);
    float3 c = lerp(deep, mid, smoothstep(0.34f, 0.42f, lit));
    c = lerp(c, light, smoothstep(0.72f, 0.78f, lit));
    return lerp(c, light, v * 0.22f);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    const float mode     = Material.Shininess;
    const float alphaMul = Material.Diffuse.a;
    const float prog     = Material.Specular.x;
    const float seed     = Material.Specular.y;
    const float tail     = Material.Specular.z;
    const float2 uv      = input.TexCoord;
    const float3 WHITE   = float3(1.0f, 1.0f, 1.0f);

    // ---- しずく: 涙形の水の玉。頭(+x)は丸く尾は尖る。縁が白く、中は透け、ハイライトが乗る ----
    if (mode < 0.5f)
    {
        const float2 c = uv * 2.0f - 1.0f;
        const float x = c.x;
        const float hx = saturate((x - 0.15f) / 0.85f);
        const float w = (x > 0.15f) ? sqrt(saturate(1.0f - hx * hx))
                                    : pow(saturate((x + 1.0f) / 1.15f), 1.3f);
        const float d = w * 0.92f - abs(c.y);
        if (d <= 0.0f) discard;
        const float edge = smoothstep(0.0f, 0.10f, d);
        const float rim  = 1.0f - smoothstep(0.0f, 0.42f, d);
        float3 body = lerp(Material.Diffuse.rgb, WHITE, rim * 0.92f);
        const float hl = 1.0f - smoothstep(0.0f, 0.30f, length((c - float2(0.30f, -0.34f)) * float2(0.8f, 1.0f)));
        body = lerp(body, WHITE, hl);
        float a = edge * lerp(0.50f, 0.98f, rim);
        a = max(a, hl * edge);
        return float4(body, a * alphaMul);
    }

    // ---- 霧: 柔らかく広がる白いしぶき ----
    if (mode < 1.5f)
    {
        const float2 c = uv * 2.0f - 1.0f;
        const float r = length(c);
        const float soft = pow(saturate(1.0f - r), 1.6f);
        const float n = ValueNoise(c * 2.5f + seed * 7.0f);
        const float a = soft * (0.6f + 0.6f * n) * alphaMul;
        return float4(lerp(float3(0.82f, 0.94f, 1.0f), WHITE, n), a);
    }

    // ---- 水柱 / 王冠 / 水の筋: 共通の下ごしらえ ----
    float3 N = normalize(input.Normal);
    const float3 V = normalize(CameraPosition.xyz - input.WorldPos);
    const float3 L = normalize(-LightDirection.xyz);
    if (dot(N, V) < 0.0f) N = -N;                       // 裏面は手前向きの法線として扱う
    const float fres = 1.0f - saturate(dot(N, V));      // 輪郭ほど大きい
    const float lit  = dot(N, L) * 0.5f + 0.5f;
    const float v    = uv.y;
    const float2 q   = float2(uv.x * 14.0f + seed * 5.0f, v * 2.2f - prog * 5.0f);
    const float streak = PNoise(q, 14.0f) * 0.6f + PNoise(float2(q.x * 2.0f, q.y * 2.3f + 9.0f), 28.0f) * 0.4f;
    const float lines   = smoothstep(0.70f, 0.76f, streak);      // 縦に走る白い筋
    const float outline = smoothstep(0.60f, 0.74f, fres);        // 輪郭の白
    float3 col = CelWater(lit, v);
    float a;

    if (mode < 2.5f)
    {
        // 水柱: 上の方は千切れて飛沫になっていく。切れ目は白く光る
        const float n   = PNoise(float2(uv.x * 9.0f + seed * 3.0f, v * 7.0f - prog * 4.0f), 9.0f);
        const float thr = smoothstep(0.45f, 1.0f, v) * (0.60f + 0.50f * prog);
        if (n < thr) discard;
        const float edge = (1.0f - smoothstep(0.0f, 0.10f, n - thr)) * saturate(thr * 8.0f);
        col = lerp(col, WHITE, saturate(outline + lines * 0.65f + edge));
        a = 0.40f + 0.25f * streak;
        a = lerp(a, 1.0f, saturate(outline + lines * 0.55f + edge));
        a *= smoothstep(0.0f, 0.05f, v);
    }
    else if (mode < 3.5f)
    {
        // 王冠: 縁がギザギザの「指」になって立ち上がる薄い水の膜。指先は白く光る
        const float NF  = 13.0f;
        const float t   = uv.x * NF + seed;
        const float tri = 1.0f - abs(frac(t) * 2.0f - 1.0f);
        const float hR  = 0.55f + 0.45f * Hash21(float2(fmod(floor(t), NF), seed));
        const float thr = (0.34f + 0.66f * pow(tri, 1.3f)) * hR * (1.0f - 0.5f * prog);
        if (v > thr) discard;
        const float edge = 1.0f - smoothstep(0.0f, 0.11f, thr - v);
        col = lerp(col, WHITE, saturate(edge + lines * 0.45f + smoothstep(0.55f, 1.0f, v) * 0.35f));
        a = 0.52f + 0.20f * streak;
        a = lerp(a, 1.0f, edge);
        a *= smoothstep(0.0f, 0.06f, v);
    }
    else
    {
        // 水の筋: 根元(v=0)から先端(v=1)へ細る。時間がたつと根元から消え、先端だけが飛んでいく
        const float t0  = tail * 0.92f;
        const float vis = smoothstep(t0 - 0.22f, t0, v);
        if (vis < 0.03f) discard;
        col = lerp(col, WHITE, saturate(outline + lines * 0.6f + smoothstep(0.65f, 1.0f, v) * 0.55f));
        a = 0.62f + 0.20f * streak;
        a = lerp(a, 1.0f, saturate(outline + lines * 0.5f));
        a *= vis;
    }
    return float4(col * 1.03f, saturate(a) * alphaMul);
}
