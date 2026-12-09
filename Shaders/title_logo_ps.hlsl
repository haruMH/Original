// =================================================================
// title_logo_ps.hlsl
// タイトルロゴの登場アニメーション（白と黄＋黒の太縁）
//   輪郭が左から描かれ → 色が塗られ黒縁が付き → 光が時々走る
// 文字の形は距離場テクスチャ（R8: 0.5 が文字の縁、>0.5 が文字の外側）から求める
// =================================================================
cbuffer TitleLogoBuffer : register(b6)
{
    float4 P0;   // x: 経過秒, y: 全体アルファ, z/w: 未使用
    float4 P1;   // ロゴ矩形(画面ピクセル): x, y, 幅, 高さ
    float4 P2;   // x: マスク幅, y: マスク高さ, z: 距離場の最大距離(マスク画素), w: 未使用
}

Texture2D    g_Sdf     : register(t0);
SamplerState g_Sampler : register(s0);

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD;
};

// 文字の縁までの距離（マスク画素単位。外側が正）
float Sdf(float2 uv)
{
    return (g_Sdf.SampleLevel(g_Sampler, uv, 0).r - 0.5f) * 2.0f * P2.z;
}

// 通常のアルファ合成（premultiplied で蓄積）
void Over(inout float4 acc, float3 rgb, float a)
{
    a = saturate(a);
    acc.rgb = rgb * a + acc.rgb * (1.0f - a);
    acc.a   = a + acc.a * (1.0f - a);
}

float4 main(PS_IN input) : SV_TARGET
{
    float t = P0.x;
    float2 uv = (input.Position.xy - P1.xy) / P1.zw;
    float scale = P1.z / P2.x;              // 画面ピクセル / マスク画素
    float aa = 1.0f / max(scale, 0.1f);     // 縁のぼかし幅（マスク画素）

    float d = Sdf(uv);
    float4 acc = float4(0, 0, 0, 0);

    // ---- 進行度 ----
    // 輪郭: 0.0〜1.3秒で左から右へ描かれる
    float xr = saturate(t / 1.3f) * 1.25f - 0.12f;
    float revealOut = smoothstep(xr, xr - 0.05f, uv.x);
    // 塗り: 0.9〜2.2秒で左上から斜めに
    float fs = saturate((t - 0.9f) / 1.3f);
    float c  = fs * 1.4f - 0.2f;
    float s  = uv.x * 0.85f + (1.0f - uv.y) * 0.15f;
    float fillAmt = smoothstep(c, c - 0.12f, s) * step(0.001f, fs);

    // ---- 影（右下へずらした暗いにじみ）----
    float2 shOff = float2(5.0f / P2.x, 7.0f / P2.y);
    float dS = Sdf(uv - shOff);
    float shadow = (1.0f - smoothstep(6.0f, 18.0f, dS)) * 0.50f * fillAmt;
    Over(acc, float3(0, 0, 0), shadow);

    // ---- 輪郭線（白い細線＋暗いにじみで明るい背景でも見える）----
    float lineD = abs(d);
    float outlineHalo = (1.0f - smoothstep(1.6f, 3.6f + aa, lineD)) * revealOut * 0.45f;
    Over(acc, float3(0, 0, 0), outlineHalo);

    // ---- 黒い太縁 ----
    const float R = 18.0f;
    float inkBase = (1.0f - smoothstep(R, R + aa, d)) * fillAmt;
    Over(acc, float3(0.08f, 0.06f, 0.12f), inkBase);

    // ---- 塗り（上の行は白、下の行は黄）----
    float inside = 1.0f - smoothstep(-aa, aa, d);
    float3 fillRgb = (uv.y < 0.5f) ? float3(1.0f, 1.0f, 1.0f) : float3(1.0f, 0.886f, 0.239f);
    Over(acc, fillRgb, inside * fillAmt);

    // ---- 内側の水色の線 ----
    float hl = (1.0f - smoothstep(1.2f, 1.2f + aa, abs(d + 8.0f))) * fillAmt * 0.80f * inside;
    Over(acc, float3(0.21f, 0.90f, 0.95f), hl);

    // ---- 輪郭の白線（描かれている間だけ。塗りが来ると消える）----
    float ow = (1.0f - smoothstep(1.5f, 1.5f + aa, lineD)) * revealOut * (1.0f - fillAmt);
    Over(acc, float3(1, 1, 1), ow);

    // 輪郭を描いている先端の光
    float head = exp(-pow((uv.x - xr) * 38.0f, 2.0f)) * exp(-lineD * 0.30f) * step(t, 1.5f) * step(0.0f, t);
    Over(acc, float3(1, 1, 1), head * 0.9f * smoothstep(-0.12f, 0.0f, xr));

    // ---- 光の走り（塗り完了後、数秒おきに斜めの帯が文字をなぞる）----
    float tt = t - 3.0f;
    if (tt > 0.0f)
    {
        float ph = frac(tt / 5.0f);
        float bandPos = ph * 2.4f - 0.7f;
        float coord = uv.x + uv.y * 0.35f;
        float band = exp(-pow((coord - bandPos) * 8.0f, 2.0f));
        Over(acc, float3(1, 1, 1), band * 0.55f * inside * fillAmt);
    }

    float a = acc.a * P0.y;
    if (a <= 0.001f) discard;
    return float4(acc.rgb / max(acc.a, 0.0001f), a);
}
