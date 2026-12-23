// =================================================================
// fx_element.hlsli
// EffectLib の部品シェーダー(fx_*_ps)で共通に使う入力と関数
// =================================================================
// 各シェーダーは調整値を cbuffer FxParams(b9) に「初期値付き」で書く。
// 変数名・型・初期値は EffectLib がリフレクションで読み、JSON とエディタの項目名になる。
// 行末の // @range(最小, 最大) はエディタのスライダーの範囲。

struct FX_INPUT
{
    float4 Position : SV_POSITION;
    float2 Local    : TEXCOORD0;                  // 板の中の位置(-1〜1。右と下が正)
    nointerpolation float4 Color : COLOR0;        // rgb = 色 / a = 濃さ
    nointerpolation float4 Info  : TEXCOORD1;     // x = 進行度(0〜1) / y = 威力(0〜1) / z = 段階 / w = 乱数シード
};

// 一番明るい成分が 1 になるように色を揃える
float3 NormalizeColor(float3 c)
{
    return c / max(max(c.r, max(c.g, c.b)), 1e-3f);
}

// 板の端が四角く見えないように、外周を消す
float EdgeFade(float r)
{
    return smoothstep(1.0f, 0.85f, r);
}

float Band(float x, float w)
{
    float k = x / w;
    return exp(-k * k);
}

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
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x),
                lerp(Hash(i + float2(0, 1)), Hash(i + float2(1, 1)), f.x), f.y);
}
