// =================================================================
// fx_common.hlsli
// タイトルの魔法演出(spell_fx_ps / impact_fx_ps)で使う色と距離関数
// =================================================================
struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD;
};

static const float PI  = 3.14159265f;
static const float TAU = 6.28318531f;

static const float3 CYAN   = float3(0.16f, 0.80f, 1.00f);
static const float3 VIOLET = float3(0.46f, 0.22f, 1.00f);
static const float3 PINK   = float3(1.00f, 0.26f, 0.70f);
static const float3 GOLD   = float3(1.00f, 0.62f, 0.16f);
static const float3 WHITE  = float3(1.00f, 1.00f, 1.00f);

static float U;   // 画面の高さ900を1とした長さの単位(main で設定する)

float Hash11(float n) { return frac(sin(n * 91.3458f) * 47453.5453f); }

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float Noise(float2 p)
{
    float2 i = floor(p), f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(Hash21(i), Hash21(i + float2(1, 0)), f.x),
                lerp(Hash21(i + float2(0, 1)), Hash21(i + float2(1, 1)), f.x), f.y);
}

float2 Dir(float a) { return float2(cos(a), sin(a)); }

float2 Rot(float2 p, float a)
{
    float s = sin(a), c = cos(a);
    return float2(c * p.x - s * p.y, s * p.x + c * p.y);
}

float Wrap(float a) { return a - TAU * floor((a + PI) / TAU); }

float EaseOut(float k) { k = saturate(k); return 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k); }

// 太さ w(ピクセル)のくっきりした線
float Line(float d, float w) { return saturate(w * 0.5f - abs(d) + 0.5f); }

// 中心が明るく遠くまで薄く残る光
float Glow(float d, float w) { return w * w / (d * d + w * w); }

// x 方向に長く伸びる光の針
float Needle(float2 q, float len, float w) { return Glow(q.y, w) * exp(-abs(q.x) / len); }

float Segment(float2 p, float2 a, float2 b)
{
    float2 pa = p - a, ba = b - a;
    float h = saturate(dot(pa, ba) / max(dot(ba, ba), 0.00001f));
    return length(pa - ba * h);
}

// 架空の文字1つ(3本の画と、ときどき小さな丸)までの距離。g は文字の中心からの位置
float Glyph(float2 g, float2 size, float seed)
{
    float d = 100000.0f;
    [unroll] for (int k = 0; k < 3; ++k) {
        float h1 = Hash11(seed * 7.13f + k * 3.71f + 1.0f);
        float h2 = Hash11(seed * 3.97f + k * 9.17f + 2.0f);
        float2 A = float2(floor(h1 * 3.0f) - 1.0f, floor(frac(h1 * 7.31f) * 3.0f) - 1.0f);
        float2 B = float2(floor(h2 * 3.0f) - 1.0f, floor(frac(h2 * 5.77f) * 3.0f) - 1.0f);
        if (all(A == B)) B = A + float2(0.0f, A.y > 0.0f ? -1.0f : 1.0f);
        d = min(d, Segment(g, A * size, B * size));
    }
    if (Hash11(seed + 5.5f) > 0.62f) d = min(d, abs(length(g - float2(0.0f, size.y * 0.45f)) - size.x * 0.55f));
    return d;
}
