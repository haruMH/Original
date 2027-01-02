// projectile_ps.hlsl
// 弾（敵の弾 / プレイヤーの回転投擲）専用ピクセルシェーダー。カメラ向きの板1枚に弾の見た目をプロシージャルに描く。
//   element 0 = 敵弾(プラズマ球: 白コア + 色付きハロー + 回転する棘/リング)
//   element 1 = 炎(上へ揺らめく炎 + 火の粉)
//   element 2 = 水(うねる水球 + ハイライト + 周回する水滴)
// 出力は通常アルファ合成。明るい部分のみHDRに持ち上げる（ブルーム対応）。

// マテリアル定数バッファ (b3: aura_ring_ps.hlsl と同じ割り当て。C++側 MATERIAL の空きフィールドで渡す)
struct MATERIAL_PROJ {
    float4 Ambient;
    float4 Diffuse;      // .a = 全体の濃さ
    float4 Specular;     // .x = element(0/1/2) / .y = スピン強度(0〜1)
    float4 Emission;     // .rgb = 弾の色(element 0 で使用)
    float  Shininess;    // 経過時間(秒)
    bool   TextureEnable;
    float  RimPower;     // 個体ごとの位相(乱数)
    float  Dummy;
};
cbuffer MaterialBuffer : register(b3) { MATERIAL_PROJ Material; }

// 頂点シェーダーからの入力（vertexShader.hlsl の出力と一致させる）
struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

static const float TWO_PI = 6.28318530718f;

float Band(float x, float w) { float k = x / w; return exp(-k * k); }

float Hash(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float VNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = Hash(i);
    float b = Hash(i + float2(1, 0));
    float c = Hash(i + float2(0, 1));
    float d = Hash(i + float2(1, 1));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float Fbm(float2 p)
{
    float v = 0.0f;
    float a = 0.5f;
    [unroll]
    for (int i = 0; i < 3; ++i) {
        v += VNoise(p) * a;
        p = p * 2.03f + 17.1f;
        a *= 0.5f;
    }
    return v;
}

// ---- 敵弾: プラズマ球 ----
float4 Bolt(float2 p, float r, float t, float spin)
{
    float ang = atan2(p.y, p.x);
    float3 col = Material.Emission.rgb / max(max(Material.Emission.r, max(Material.Emission.g, Material.Emission.b)), 1e-3f);

    float core  = exp(-r * r * 22.0f);
    float body  = exp(-r * r * 6.0f);
    float halo  = exp(-r * 3.2f) * 0.45f;
    float wob   = (Fbm(float2(ang * 1.5f + t * 3.0f, t * 2.0f)) - 0.5f) * 0.10f;
    float ring  = Band(r - 0.46f + wob, 0.035f) * 0.9f;
    float spike = pow(abs(cos(ang * 3.0f + t * 7.0f)), 14.0f) * exp(-r * 4.5f) * 0.9f;

    float v = body * 0.9f + halo + ring + spike;
    float3 rgb = col * (1.0f + 0.8f * saturate(v - 0.8f)) * saturate(v) * 1.6f + float3(1, 1, 1) * core * 1.2f;
    float a = saturate(max(v, core)) * smoothstep(1.0f, 0.82f, r);
    return float4(rgb, a);
}

// ---- 炎 ----
float4 Fire(float2 p, float r, float t, float spin, float seed)
{
    // 上へ細くなる炎の形。下側は丸い火の玉
    float2 s = p;
    s.y += 0.15f;
    float up = saturate(s.y);
    s.x *= 1.0f + up * 1.7f;
    s.y *= (s.y > 0.0f) ? (0.85f - 0.35f * spin) : 1.0f;

    float n  = Fbm(float2(p.x * 2.6f + seed * 7.0f, p.y * 1.7f - t * 3.2f));
    float n2 = Fbm(float2(p.x * 5.0f - seed, p.y * 3.4f - t * 5.5f));
    float rr = length(s);
    float d  = 1.0f - rr / 0.78f + (n - 0.5f) * 0.95f * (0.35f + up) + (n2 - 0.5f) * 0.25f;

    float dens = saturate(d);
    float3 cRed    = float3(1.7f, 0.18f, 0.02f);
    float3 cOrange = float3(2.6f, 1.05f, 0.08f);
    float3 cYellow = float3(3.0f, 2.2f, 0.55f);
    float3 rgb = lerp(cRed, cOrange, smoothstep(0.10f, 0.40f, dens));
    rgb = lerp(rgb, cYellow, smoothstep(0.40f, 0.72f, dens));
    rgb = lerp(rgb, float3(3.0f, 2.8f, 2.2f), smoothstep(0.78f, 1.0f, dens));

    float a = smoothstep(0.02f, 0.22f, d);

    // 火の粉: 下から上へ昇る小さな点
    [unroll]
    for (int k = 0; k < 5; ++k) {
        float ph   = frac(t * (0.7f + 0.15f * k) + Hash(float2(k, seed)));
        float2 sp  = float2((Hash(float2(k * 3.1f, seed)) - 0.5f) * 0.9f + sin(t * 4.0f + k) * 0.06f, -0.2f + ph * 1.1f);
        float  d2  = dot(p - sp, p - sp);
        float  sa  = exp(-d2 / 0.0007f) * (1.0f - ph);
        rgb += float3(2.4f, 1.1f, 0.2f) * sa;
        a = max(a, sa);
    }
    a *= smoothstep(1.0f, 0.8f, r);
    return float4(rgb, saturate(a));
}

// ---- 水 ----
float4 Water(float2 p, float r, float t, float spin, float seed)
{
    float ang = atan2(p.y, p.x);
    // atan2 の継ぎ目(左側 ±π)で値が飛んで横線が出ないよう、ノイズは角度ではなく単位方向ベクトルで引く
    float2 dir = p / max(r, 1e-4f);
    float R = 0.52f + (Fbm(dir * 1.5f + float2(t * 1.6f, seed * 5.0f + t * 0.7f)) - 0.5f) * 0.14f + sin(ang * 3.0f + t * 5.0f) * 0.02f;

    float body = smoothstep(R, R - 0.05f, r);
    float z  = sqrt(saturate(1.0f - (r / R) * (r / R)));      // 球の法線z
    float fr = pow(1.0f - z, 2.3f);                             // フレネル(縁ほど明るい)

    // 内部の流れ（水流の筋）
    float flow = Fbm(dir * 1.6f + float2(t * 2.0f, r * 4.0f - t * 2.4f));
    float3 deep  = float3(0.03f, 0.28f, 0.95f);
    float3 shall = float3(0.35f, 1.15f, 1.9f);
    float3 rgb = lerp(deep, shall, saturate(fr * 1.2f + flow * 0.45f));

    // ハイライト（左上）と小さな反射
    float hl  = exp(-dot(p - float2(-0.20f, 0.22f), p - float2(-0.20f, 0.22f)) / 0.010f);
    float hl2 = exp(-dot(p - float2(0.18f, -0.22f), p - float2(0.18f, -0.22f)) / 0.004f) * 0.5f;
    rgb += float3(1, 1, 1) * (hl * 1.6f + hl2) + shall * fr * 0.8f;

    float a = body * (0.62f + 0.38f * fr);

    // 周回する水滴
    [unroll]
    for (int k = 0; k < 4; ++k) {
        float ph = t * (2.2f + 0.4f * k) + k * (TWO_PI / 4.0f) + seed * 6.0f;
        float rad = R + 0.17f + 0.04f * sin(t * 3.0f + k);
        float2 dp = float2(cos(ph), sin(ph)) * rad;
        float dd = dot(p - dp, p - dp);
        float da = smoothstep(0.0030f + 0.0012f * spin, 0.0006f, dd);
        rgb = lerp(rgb, shall + 0.4f, da);
        a = max(a, da * 0.9f);
    }

    // 外側のうっすらした水しぶき光
    float glow = exp(-max(r - R, 0.0f) * 9.0f) * 0.28f * (1.0f - body);
    rgb = lerp(rgb, float3(0.3f, 0.9f, 1.8f), glow / max(a + glow, 1e-3f));
    a = saturate(a + glow);
    a *= smoothstep(1.0f, 0.82f, r);
    return float4(rgb, a);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    float2 p = input.TexCoord * 2.0f - 1.0f;
    p.y = -p.y;                                   // 上が+
    float r = length(p);
    float t = Material.Shininess;
    float element = Material.Specular.x;
    float spin = Material.Specular.y;
    float seed = Material.RimPower;

    float4 o;
    if (element < 0.5f)      o = Bolt(p, r, t, spin);
    else if (element < 1.5f) o = Fire(p, r, t, spin, seed);
    else                     o = Water(p, r, t, spin, seed);

    o.a *= Material.Diffuse.a;
    return o;
}
