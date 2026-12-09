// =================================================================
// title_wipe_ps.hlsl
// 決定時の星形ワイプ（水色 → 黄色 → 濃紺の3枚の星が重なって画面を覆う）
// 5角星の距離関数で描くので、縁がなめらか・角が丸く、輪郭線・網点・影・光芒まで1回の描画で付けられる
// 画面全体を覆う三角形（postEffect_vs.cso, Draw(3)）で描く。
// STAR_INNER / STAR_ROUND は title_stage_fx.cpp の WIPE_INRADIUS と対応（星が画面を覆う大きさの計算に使う）
// =================================================================
cbuffer TitleWipeBuffer : register(b6)
{
    float4 P0;   // x,y,z: 水色/黄/濃紺の星の外半径(画面ピクセル。0=まだ出ていない), w: ワイプの進み 0〜1
    float4 P1;   // x,y: 星の中心(画面ピクセル), z: 画面倍率(高さ/900), w: 未使用
    float4 P2;   // x,y,z: 各星の回転(ラジアン), w: 未使用
}

struct PS_IN
{
    float4 Position : SV_POSITION;
    float2 TexCoord : TEXCOORD;
};

static const float  PI         = 3.14159265f;
static const float  STAR_INNER = 0.5f;     // 内側の頂点の半径 / 外側の頂点の半径
static const float  STAR_ROUND = 0.05f;    // 角の丸み（外半径に対する割合）
static const float3 INK        = float3(0.082f, 0.063f, 0.122f);   // ゲーム共通の黒インク(21,16,31)
static const float3 WHITE      = float3(1.0f, 1.0f, 1.0f);

// 通常のアルファ合成（premultiplied で蓄積）
void Over(inout float4 acc, float3 rgb, float a)
{
    a = saturate(a);
    acc.rgb = rgb * a + acc.rgb * (1.0f - a);
    acc.a   = a + acc.a * (1.0f - a);
}

// 5角星の符号付き距離（外側が正, 単位ピクセル）。q には星の1つの尖りに折り返した座標を返す
float sdStar(float2 p, float R, float rot, out float2 q)
{
    const float an = PI / 5.0f;                        // 外側の頂点と内側の頂点の角度差
    float a = atan2(p.y, p.x) - rot;
    a = a - (2.0f * an) * floor(a / (2.0f * an));      // 0〜2an
    a = an - abs(a - an);                              // 0=外側の頂点の向き, an=内側の頂点の向き
    q = length(p) * float2(cos(a), sin(a));

    const float rr = R * STAR_ROUND;
    const float Rp = R - rr;
    const float2 O = float2(Rp, 0.0f);                                        // 外側の頂点
    const float2 I = STAR_INNER * Rp * float2(cos(an), sin(an));              // 内側の頂点
    const float2 e = I - O;
    const float2 w = q - O;
    const float t  = saturate(dot(w, e) / dot(e, e));
    const float d  = length(w - e * t);                                       // 辺までの距離
    const float s  = (e.x * w.y - e.y * w.x) > 0.0f ? -1.0f : 1.0f;           // 辺の内側なら負
    return s * d - rr;                                                        // rr だけ膨らませて角を丸める
}

// 星1枚の見た目
//   sd: この星の縁までの距離(外が正), t: 縁(0)から上に重なる星の縁(1)までの位置, shadowD: 上に重なる星の縁までの距離
float4 ShadeStar(float sd, float t, float shadowD, float2 rel, float rot, float3 cLight, float3 cDeep, float3 cDots,
                 float rayAmt, float dotAmt, float unit)
{
    const float AA = 1.3f;
    const float cover = saturate(0.5f - sd / AA);
    if (cover <= 0.0f) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float depth = max(-sd, 0.0f);
    const float inkW  = 5.5f * unit;
    const float lineW = 2.4f * unit;

    // 縁は明るく、上の星に近づくほど深く
    float3 col = lerp(cLight, cDeep, smoothstep(0.0f, 1.0f, t));

    // 星の尖りに沿った放射状の縞
    const float len = max(length(rel), 1.0f);
    const float rx  = (atan2(rel.y, rel.x) - rot) * (20.0f / (2.0f * PI));
    const float tri = abs(frac(rx) - 0.5f) * 2.0f;
    const float rw  = min(0.5f, 1.5f * (20.0f / (2.0f * PI)) / len);
    col += rayAmt * (smoothstep(0.5f - rw, 0.5f + rw, tri) - 0.5f);

    // 網点（縁の近くは大きく、内側へ向かって小さく）。星と一緒に回る
    const float cell = 15.0f * unit;
    const float cr = cos(rot), sr = sin(rot);
    float2 gp = float2(cr * rel.x + sr * rel.y, -sr * rel.x + cr * rel.y) / cell;
    gp.x += frac(floor(gp.y) * 0.5f);                       // 1行おきに半分ずらす
    const float rad = 0.5f * saturate(1.15f - t * 1.5f);
    const float dm  = saturate((rad - length(frac(gp) - 0.5f)) * cell / 1.2f + 0.5f)
                    * dotAmt * saturate(0.5f + (depth - (inkW + lineW)) / AA);
    col = lerp(col, cDots, dm * 0.6f);

    // 上に重なる星が落とす影（紙を重ねたような段差）
    const float shade = exp(-shadowD / (16.0f * unit)) * 0.7f;
    col *= lerp(float3(1.0f, 1.0f, 1.0f), float3(0.62f, 0.68f, 0.88f), shade);

    // 縁: 黒インク → 内側に細い白線
    const float inkM  = saturate(0.5f + (inkW - depth) / AA);
    const float lineM = saturate(0.5f + (depth - inkW) / AA) * saturate(0.5f + (inkW + lineW - depth) / AA);
    col = lerp(col, WHITE, lineM);
    col = lerp(col, INK, inkM);
    return float4(col, cover);
}

float4 main(PS_IN input) : SV_TARGET
{
    const float2 rel  = input.Position.xy - P1.xy;
    const float  unit = P1.z;
    const float  u    = P0.w;

    // 3枚の星の縁までの距離（まだ出ていない星は中心の点とみなす）
    float2 q0 = float2(0.0f, 0.0f), q1 = q0, q2 = q0;
    float sd0 = length(rel), sd1 = sd0, sd2 = sd0;
    if (P0.x > 0.01f) sd0 = sdStar(rel, P0.x, P2.x, q0);
    if (P0.y > 0.01f) sd1 = sdStar(rel, P0.y, P2.y, q1);
    if (P0.z > 0.01f) sd2 = sdStar(rel, P0.z, P2.z, q2);
    const bool on0 = P0.x > 0.5f, on1 = P0.y > 0.5f, on2 = P0.z > 0.5f;

    float4 acc = float4(0.0f, 0.0f, 0.0f, 0.0f);

    // 先頭の星の外へにじむ水色の光
    if (on0 && sd0 > 0.0f)
        Over(acc, float3(0.55f, 0.98f, 1.0f), exp(-sd0 / (26.0f * unit)) * 0.5f * (1.0f - smoothstep(0.55f, 0.95f, u)));

    // 水色の星（一番外側）
    if (on0)
    {
        const float d0 = max(-sd0, 0.0f);
        const float t0 = d0 / (d0 + (on1 ? max(sd1, 0.0f) : 1.0e4f) + 0.001f);
        const float4 l = ShadeStar(sd0, t0, on1 ? max(sd1, 0.0f) : 1.0e4f, rel, P2.x,
                                   float3(0.60f, 0.98f, 1.00f), float3(0.10f, 0.78f, 0.92f), float3(0.02f, 0.60f, 0.80f),
                                   0.045f, 1.0f, unit);
        Over(acc, l.rgb, l.a);
    }
    // 黄色の星
    if (on1)
    {
        const float d1 = max(-sd1, 0.0f);
        const float t1 = d1 / (d1 + (on2 ? max(sd2, 0.0f) : 1.0e4f) + 0.001f);
        const float4 l = ShadeStar(sd1, t1, on2 ? max(sd2, 0.0f) : 1.0e4f, rel, P2.y,
                                   float3(1.00f, 0.97f, 0.60f), float3(1.00f, 0.78f, 0.14f), float3(1.00f, 0.55f, 0.08f),
                                   0.045f, 1.0f, unit);
        Over(acc, l.rgb, l.a);
    }
    // 濃紺の星（最後は画面を一色で覆う）
    if (on2)
    {
        const float d2 = max(-sd2, 0.0f);
        const float t2 = saturate(d2 / (170.0f * unit));
        const float4 l = ShadeStar(sd2, t2, 1.0e4f, rel, P2.z,
                                   float3(0.22f, 0.15f, 0.36f), INK, float3(0.30f, 0.22f, 0.50f),
                                   0.04f * (1.0f - t2), 0.8f, unit);
        Over(acc, l.rgb, l.a);
    }

    // 先頭の星の尖りに走る光芒（4方向に伸びるきらめき）
    if (on0)
    {
        const float  Ls   = clamp(0.06f * P0.x, 9.0f * unit, 46.0f * unit) * (1.0f + 0.25f * sin(u * 70.0f));
        const float2 s    = q0 - float2(P0.x, 0.0f);
        const float2 sa   = abs(s) / Ls;
        const float  spk  = pow(saturate(1.0f - (sqrt(sa.x) + sqrt(sa.y))), 1.6f);
        const float  core = exp(-length(s) / (Ls * 0.22f));
        const float  fade = smoothstep(0.0f, 0.06f, u) * (1.0f - smoothstep(0.45f, 0.85f, u));
        Over(acc, WHITE, saturate(spk + core * 0.7f) * fade);
    }

    // 出だしの白い閃光（ロゴから弾けるように）
    const float fl = 1.0f - smoothstep(0.0f, 0.2f, u);
    Over(acc, WHITE, fl * fl * exp(-length(rel) / (110.0f * unit)) * 0.85f);

    if (acc.a < 0.002f) discard;
    return float4(acc.rgb / max(acc.a, 0.0001f), acc.a);
}
