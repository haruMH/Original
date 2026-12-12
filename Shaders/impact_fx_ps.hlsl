// =================================================================
// impact_fx_ps.hlsl
// タイトルの着弾演出: 魔法の刻印 → 閃光と衝撃波 → 光の柱と地面の陣 → 彗星の尾と光の破片
// 乗算済みアルファで出力し、背景を沈める(a)のと光を足す(rgb)のを1回で行う
// =================================================================
cbuffer ImpactFxBuffer : register(b6)
{
    float4 Viewport;    // x, y, w, h (描画先ピクセル)
    float4 Screen;      // 画面幅, 画面高さ, 着弾からの秒(<0=未着弾), 止まる長さ
    float4 Center;      // 着弾点の画面 x, y, 1mのピクセル数, 画面の前=1
    float4 Pillar;      // 柱の上端 x, y, 発射からの秒, 軌跡の濃さ
    float4 Eye;         // 視点, 地面の高さ
    float4 Right;       // カメラの右, tan(横の半画角)
    float4 Up;          // カメラの上, tan(縦の半画角)
    float4 Front;       // カメラの前, 地面の傾き
    float4 HitPos;      // 着弾点(ワールド)
    float4 Trail[63];   // x, y, 太さ, 濃さ (9本 × 7点)
    float4 Box[9];      // 軌跡を囲む範囲
    float4 Spark[10];   // x, y, 経過秒, 大きさ(負=水)
}

#include "fx_common.hlsli"

static const float LIFE = 2.5f;   // impact_fx_params.h と合わせる

float3 Palette(int i)
{
    uint k = (uint)i % 4u;
    return k == 0 ? CYAN : (k == 1 ? PINK : (k == 2 ? GOLD : VIOLET));
}

// 4方向に針が伸びる星
float Star(float2 h, float len, float w)
{
    return Glow(length(h), w * 2.2f) + Needle(h, len, w) + Needle(h.yx, len, w);
}

// ---------------------------------------------------------------
// 3つの弧の紋(詠唱で描いた図形と同じ形)までの距離
// ---------------------------------------------------------------
float Triquetra(float2 p, float Rv)
{
    float d = 100000.0f;
    [unroll] for (int i = 0; i < 3; ++i) {
        float mid = -PI * 0.5f + TAU / 3.0f * ((i + 2) % 3);
        float2 O = -Dir(mid) * 0.375f * Rv;
        float2 v0 = Dir(-PI * 0.5f + TAU / 3.0f * i) * Rv;
        float2 v1 = Dir(-PI * 0.5f + TAU / 3.0f * ((i + 1) % 3)) * Rv;
        float2 e = p - O;
        float span = abs(Wrap(atan2(v0.y - O.y, v0.x - O.x) - mid));
        float a = abs(Wrap(atan2(e.y, e.x) - mid));
        float da = a <= span ? abs(length(e) - 0.875f * Rv) : min(length(p - v0), length(p - v1));
        d = min(d, da);
    }
    return d;
}

// 着弾の瞬間に打ち込まれる刻印
float3 Stamp(float2 v, float R, float spin, float3 col, float width)
{
    float r = length(v);
    if (r > R * 1.45f) return 0.0f;
    float a = atan2(v.y, v.x);
    float2 q = Rot(v, -spin);

    float tri = Triquetra(q, R * 0.74f);
    float3 L = WHITE * Line(tri, 3.6f * U * width) + col * (Glow(tri, 7.0f * U * width) * 1.2f + exp(-tri / (26.0f * U)) * 0.16f);

    float ring = r - R;
    L += col * (Line(ring, 2.6f * U * width) + Glow(ring, 8.0f * U) * 0.35f);
    L += col * Line(r - R * 1.09f, 1.2f * U * width);
    L += col * Line(r - R * 0.82f, 1.0f * U * width) * 0.8f;

    float band = r - R * 0.91f;
    if (abs(band) < R * 0.06f) {
        const float N = 24.0f;
        float ra = (a + spin * 1.7f) / TAU * N;
        float cell = floor(ra);
        float local = frac(ra) - 0.5f;
        float g = Glyph(float2(local * TAU / N * r, band), float2(R * 0.026f, R * 0.038f), cell - N * floor(cell / N) + 40.0f);
        L += lerp(col, WHITE, 0.4f) * (Line(g, 2.0f * U) + Glow(g, 2.6f * U) * 0.2f);
    }
    // 外周の目盛り
    float tick = abs(frac((a - spin) / TAU * 72.0f) - 0.5f) * TAU / 72.0f * r;
    L += col * Line(tick, 1.6f * U) * saturate(R * 0.05f - abs(r - R * 1.18f));
    return L;
}

// ---------------------------------------------------------------
// 彗星の尾
// ---------------------------------------------------------------
float3 Trails(float2 p, float t)
{
    float3 L = 0.0f;
    [loop] for (int i = 0; i < 9; ++i) {
        if (p.x < Box[i].x || p.y < Box[i].y || p.x > Box[i].z || p.y > Box[i].w) continue;
        float4 head = Trail[i * 7];
        if (head.w <= 0.0f) continue;

        float best = 100000.0f, s = 1.0f, side = 0.0f, width = head.z, walked = 0.0f, at = 0.0f;
        [unroll] for (int j = 0; j < 6; ++j) {
            float4 a = Trail[i * 7 + j], b = Trail[i * 7 + j + 1];
            float2 pa = p - a.xy, ba = b.xy - a.xy;
            float len = length(ba);
            if (a.w > 0.0f && b.w > 0.0f) {
                float h = saturate(dot(pa, ba) / max(len * len, 0.0001f));
                float d = length(pa - ba * h);
                if (d < best) {
                    best = d;
                    s = (j + h) / 6.0f;
                    width = lerp(a.z, b.z, h);
                    side = (ba.x * pa.y - ba.y * pa.x) / max(len, 0.001f);
                    at = walked + len * h;
                }
            }
            walked += len;
        }
        float moving = saturate(walked / (30.0f * U));   // 止まっている球には尾を出さない
        float w = max(width, 3.0f * U) * (1.0f - 0.75f * s);
        float tail = (1.0f - s) * moving * head.w * (1.0f - smoothstep(width * 1.5f + 18.0f * U, width * 3.0f + 55.0f * U, best));

        float3 base = i == 0 ? CYAN : Palette(i);
        float3 col = lerp(base, VIOLET, saturate(s * 1.1f - 0.1f));
        float flow = 0.55f + 0.9f * Noise(float2(at / (22.0f * U) - t * 14.0f, i * 3.7f + side / (9.0f * U)));

        L += col * Glow(best, w * 0.55f) * tail * 1.15f * flow;
        L += WHITE * Line(best, w * 0.22f) * tail * tail * 1.3f;
        L += col * exp(-best / (w * 1.5f + 6.0f * U)) * tail * 0.22f;

        // 投げた敵には2本の光の糸が絡む
        if (i == 0 && best < w * 3.5f + 20.0f * U) {
            float amp = (w * 0.9f + 9.0f * U) * sin(PI * saturate(s * 0.9f + 0.05f));
            float ph = at / (19.0f * U) - t * 22.0f;
            L += GOLD * (Line(side - sin(ph) * amp, 2.0f * U) + Glow(side - sin(ph) * amp, 3.0f * U) * 0.4f) * tail * 1.4f;
            L += PINK * (Line(side + sin(ph) * amp, 2.0f * U) + Glow(side + sin(ph) * amp, 3.0f * U) * 0.4f) * tail * 1.4f;
        }
        // こぼれる星屑
        float cell = 15.0f * U;
        float2 id = floor(p / cell);
        float rnd = Hash21(id + i * 31.0f);
        if (rnd > 0.80f && best < w + 14.0f * U) {
            float2 e = p - (id + 0.3f + 0.4f * float2(Hash21(id + 3.1f), Hash21(id + 8.7f))) * cell;
            float tw = pow(0.5f + 0.5f * sin(t * 16.0f + rnd * 120.0f), 4.0f);
            L += lerp(base, WHITE, 0.5f) * Star(e, 3.0f * U, 0.6f * U) * (1.0f - smoothstep(3.0f * U, 6.0f * U, length(e))) * tw * tail * 2.0f;
        }
        // 先頭: 魔力をまとった光
        float2 h = p - head.xy;
        float hr = length(h);
        float amount = head.w * (i == 0 ? 1.0f : 0.55f * moving) * (1.0f - smoothstep(head.z * 1.5f + 20.0f * U, head.z * 3.0f + 55.0f * U, hr));
        L += base * Glow(hr, head.z * 1.1f) * 0.55f * amount;
        L += WHITE * (Needle(h, head.z * 2.4f, 1.3f * U) + Needle(h.yx, head.z * 1.5f, 1.3f * U)) * 0.9f * amount;
    }
    return L * Pillar.w;
}

// ---------------------------------------------------------------
// 止まっている一瞬: 紋が打ち込まれ、光が一点へ集まる
// ---------------------------------------------------------------
float3 HoldFx(float2 p, float age)
{
    float k = saturate(age / Screen.w);
    float2 h = p - Center.xy;
    float hd = length(h);
    float a = atan2(h.y, h.x);

    float land = EaseOut(k * 1.7f);
    float R = Screen.y * 0.23f * (2.3f - 1.3f * land);
    float3 L = Stamp(h, R, 0.5f * (1.0f - land), lerp(GOLD, PINK, 0.15f), 1.0f + 1.2f * (1.0f - land)) * saturate(k * 5.0f) * 1.15f;

    // 芯の光と横に長いレンズ光
    float pulse = 0.8f + 0.2f * sin(age * 190.0f);
    L += WHITE * Glow(hd, (13.0f + 15.0f * k) * U) * 2.0f * pulse;
    L += float3(0.55f, 0.80f, 1.0f) * Needle(h, 620.0f * U, 3.0f * U) * 2.4f;
    L += float3(1.0f, 0.75f, 0.55f) * Needle(h.yx, 210.0f * U, 2.4f * U) * 1.6f;
    float2 q = Rot(h, PI * 0.25f);
    L += VIOLET * (Needle(q, 150.0f * U, 1.6f * U) + Needle(q.yx, 150.0f * U, 1.6f * U));

    // 吸い込まれる集中線
    const float N = 56.0f;
    float sa = (a + PI) / TAU * N;
    float cell = floor(sa);
    float rnd = Hash11(cell + 11.0f);
    float mid = Screen.y * lerp(0.80f + 0.35f * rnd, 0.30f + 0.22f * rnd, EaseOut(k));
    float len = Screen.y * (0.08f + 0.16f * rnd);
    float tang = abs(frac(sa) - 0.5f) * TAU / N * hd;
    L += lerp(Palette((int)cell), WHITE, 0.5f) * Line(tang, (1.0f + 2.5f * Hash11(cell + 3.0f)) * U)
         * saturate(1.0f - abs(hd - mid) / len) * 1.6f;
    return L;
}

// ---------------------------------------------------------------
// 弾けた後: 砕ける紋・虹の衝撃波・放射する光
// ---------------------------------------------------------------
float Wave(float hd, float b, float delay, float reach, float time, float thick)
{
    float x = (b - delay) / time;
    if (x <= 0.0f || x >= 1.0f) return 0.0f;
    float ring = hd - reach * EaseOut(x);
    float f = (1.0f - x) * (1.0f - x);
    return (Line(ring, thick * (1.0f - x) * U + U) + Glow(ring, (3.0f + 18.0f * x) * U) * 0.7f) * f;
}

float3 BurstFx(float2 p, float b, float t)
{
    float2 h = p - Center.xy;
    float hd = length(h);
    float a = atan2(h.y, h.x);
    float H = Screen.y;
    float3 L = 0.0f;

    // 砕けながら広がる紋
    if (b < 0.55f) {
        float x = b / 0.55f;
        float R = H * 0.23f * (1.0f + 2.2f * EaseOut(x));
        float shard = smoothstep(0.15f, 0.45f, Noise(Dir(a) * 9.0f + hd / (60.0f * U)) + 0.7f - x);
        L += Stamp(h, R, -0.9f * EaseOut(x), lerp(GOLD, VIOLET, x), 1.0f) * (1.0f - x) * (1.0f - x) * shard * 1.2f;
    }

    // 色がにじむ衝撃波(赤と青を少しずらす)
    float3 prism = float3(Wave(hd * 0.972f, b, 0.0f, H * 1.05f, 0.75f, 9.0f),
                          Wave(hd, b, 0.0f, H * 1.05f, 0.75f, 9.0f),
                          Wave(hd * 1.028f, b, 0.0f, H * 1.05f, 0.75f, 9.0f));
    L += prism * 1.9f;
    L += GOLD * Wave(hd, b, 0.07f, H * 0.72f, 0.65f, 7.0f) * 1.5f;
    L += PINK * Wave(hd, b, 0.16f, H * 0.46f, 0.50f, 5.0f) * 0.9f;

    // 長短の光の針
    if (b < 0.6f) {
        float fade = 1.0f - b / 0.6f;
        const float N = 40.0f;
        float sa = (a + PI) / TAU * N;
        float cell = floor(sa);
        float rnd = Hash11(cell + 71.0f);
        float len = H * (0.10f + 0.62f * rnd * rnd) * EaseOut(b / 0.14f);
        float tang = abs(frac(sa) - 0.5f - (Hash11(cell + 9.0f) - 0.5f) * 0.5f) * TAU / N * hd;
        float along = saturate(1.0f - hd / max(len, 1.0f));
        float w = (1.4f + 5.0f * Hash11(cell + 5.0f)) * U * along * fade;
        float3 col = lerp(Palette((int)cell), WHITE, 0.25f);
        L += (WHITE * Line(tang, w) + col * Glow(tang, w * 1.8f + 0.5f * U) * 0.8f) * saturate(along * 2.5f) * fade * 1.7f * smoothstep(24.0f * U, 120.0f * U, hd);
    }

    // ゆっくり回る後光
    float2 d1 = Dir(a + b * 0.35f), d2 = Dir(a - b * 0.55f);
    float ray = pow(Noise(d1 * 8.0f + 2.0f), 4.0f) + pow(Noise(d2 * 15.0f + 9.0f), 5.0f);
    L += lerp(VIOLET, GOLD, Noise(d1 * 3.0f)) * ray * exp(-b * 3.2f) * 1.0f
         * smoothstep(20.0f * U, 140.0f * U, hd) * (1.0f - smoothstep(H * 0.25f, H * 0.95f, hd));

    // 中心の輝き
    L += WHITE * Glow(hd, 34.0f * U) * 2.2f * exp(-b * 10.0f);
    L += float3(1.0f, 0.62f, 0.75f) * Glow(hd, 90.0f * U) * 0.45f * exp(-b * 5.0f);
    L += float3(0.55f, 0.80f, 1.0f) * Needle(h, 760.0f * U, 3.0f * U) * 2.6f * exp(-b * 5.5f);
    L += WHITE * Star(Rot(h, b * 0.8f), 130.0f * U, 1.6f * U) * 0.8f * exp(-b * 6.0f);
    return L;
}

// 天へ昇る光の柱
float3 PillarFx(float2 p, float b)
{
    if (b > 1.6f) return 0.0f;
    float2 A = Center.xy, ab = Pillar.xy - A;
    float len = max(length(ab), 1.0f);
    float2 up = ab / len;
    float2 rel = p - A;
    float along = dot(rel, up) / len;
    float side = rel.x * up.y - rel.y * up.x;
    float grow = EaseOut(b / 0.20f);
    float fade = saturate(b / 0.04f) * (1.0f - smoothstep(0.45f, 1.6f, b));
    float w = Center.z * (0.11f * exp(-b * 2.4f) + 0.038f);
    if (abs(side) > w * 10.0f + 120.0f * U) return 0.0f;

    float reach = saturate((grow - along) * 8.0f) * saturate(along * 14.0f + 0.35f) * (1.0f - 0.6f * saturate(along));
    float streak = 0.55f + 0.9f * Noise(float2(side / (7.0f * U), along * len / (90.0f * U) - b * 16.0f));

    float3 L = WHITE * Glow(side, w * 0.30f) * 1.1f;
    L += lerp(CYAN, VIOLET, saturate(along * 1.4f)) * Glow(side, w * 1.1f) * 0.85f * streak;
    L += VIOLET * exp(-abs(side) / (w * 3.0f + 8.0f * U)) * 0.20f;

    // らせんの光
    float ph = along * len / (46.0f * U) - b * 17.0f;
    float amp = w * 1.7f;
    L += GOLD * (Line(side - sin(ph) * amp, 2.2f * U) + Glow(side - sin(ph) * amp, 4.0f * U) * 0.4f) * (0.75f + 0.45f * cos(ph));
    L += CYAN * (Line(side + sin(ph) * amp, 2.2f * U) + Glow(side + sin(ph) * amp, 4.0f * U) * 0.4f) * (0.75f - 0.45f * cos(ph));
    L *= reach;

    // 柱を昇っていく輪
    [unroll] for (int k = 0; k < 3; ++k) {
        float x = frac(b * 1.3f + k / 3.0f);
        float2 e = rel - ab * x * 0.55f;
        float2 q = float2(e.x * up.y - e.y * up.x, dot(e, up));
        float rx = w * 2.6f + 26.0f * U;
        float d = (length(float2(q.x / rx, q.y / (rx * 0.28f))) - 1.0f) * rx * 0.28f;
        L += lerp(GOLD, PINK, k * 0.5f) * (Line(d, 1.8f * U) + Glow(d, 3.5f * U) * 0.3f) * sin(PI * x) * step(x * 0.55f, grow);
    }
    return L * fade;
}

// ---------------------------------------------------------------
// 地面の魔法陣・ひび割れる光・広がる波紋(遠近は実際の地面の位置で出す)
// ---------------------------------------------------------------
float GroundLine(float d, float w, float fw) { return saturate((w * 0.5f - abs(d)) / fw + 0.5f) * saturate(w / fw * 1.6f); }

float3 GroundFx(float2 p, float b)
{
    float2 ndc = float2(p.x / Screen.x * 2.0f - 1.0f, 1.0f - p.y / Screen.y * 2.0f);
    float3 dir = Front.xyz + Right.xyz * ndc.x * Right.w + Up.xyz * ndc.y * Up.w;
    float slope = Front.w;
    float denom = dir.y - slope * dir.z;
    if (denom > -0.02f) return 0.0f;
    float th = (Eye.w + slope * (Eye.z - HitPos.z) - Eye.y) / denom;
    if (th <= 0.0f || th > 60.0f) return 0.0f;

    float3 g = Eye.xyz + dir * th;
    float2 rel = g.xz - HitPos.xz;
    float d = length(rel);
    if (d > 17.0f) return 0.0f;
    float ang = atan2(rel.y, rel.x);
    float fw = max(th * 2.0f * Up.w / Screen.y / max(-denom / length(dir), 0.12f), 0.004f);
    float3 L = 0.0f;

    // 広がる波紋
    [unroll] for (int k = 0; k < 2; ++k) {
        float x = (b - 0.13f * k) / 1.0f;
        if (x > 0.0f && x < 1.0f) {
            float ring = d - (13.0f - 2.5f * k) * EaseOut(x);
            float f = (1.0f - x) * (1.0f - x);
            float3 col = k == 0 ? CYAN : (k == 1 ? VIOLET : PINK);
            L += col * (Glow(ring, 0.10f + 0.45f * x) * 1.1f + exp(-max(-ring, 0.0f) * 2.2f) * step(ring, 0.0f) * 0.35f) * f;
            L += WHITE * GroundLine(ring, 0.07f, fw) * f;
        }
    }

    float fade = 1.0f - smoothstep(0.7f, 1.6f, b);
    if (fade > 0.0f && d < 6.5f) {
        float open = EaseOut(b / 0.22f);
        float R = 3.0f * open + 0.01f;
        float spin = b * 0.9f;
        float3 col = lerp(GOLD, PINK, 0.5f + 0.5f * sin(ang * 2.0f - b * 4.0f));

        float c = GroundLine(d - R, 0.075f, fw) + GroundLine(d - R * 0.93f, 0.03f, fw) + GroundLine(d - R * 0.70f, 0.045f, fw)
                + GroundLine(d - R * 0.30f, 0.03f, fw);
        // 2つの三角(六芒星)
        float2 q = Rot(rel, -spin);
        float tri = 100.0f;
        [unroll] for (int k = 0; k < 6; ++k) {
            float a0 = TAU / 6.0f * k;
            tri = min(tri, Segment(q, Dir(a0) * R * 0.70f, Dir(a0 + TAU / 3.0f) * R * 0.70f));
        }
        c += GroundLine(tri, 0.035f, fw);
        float glyph = 100.0f;
        if (d > R * 0.70f && d < R * 0.93f) {
            const float N = 22.0f;
            float ra = (ang + spin * 1.3f) / TAU * N;
            float cell = floor(ra);
            float2 gp = float2((frac(ra) - 0.5f) * TAU / N * d, d - R * 0.815f);
            glyph = Glyph(gp, float2(0.10f, 0.15f) * open, cell - N * floor(cell / N) + 80.0f);
            c += GroundLine(glyph, 0.04f, fw);
        }
        L += col * c * 1.15f * fade;
        L += col * (Glow(d - R, 0.14f) * 0.5f + Glow(tri, 0.08f) * 0.3f + Glow(glyph, 0.05f) * 0.25f) * fade;

        // 地面を走る光のひび
        const float N = 13.0f;
        float sa = (ang + PI) / TAU * N;
        float cell = floor(sa);
        float wob = (Noise(float2(d * 2.6f, cell * 7.3f)) - 0.5f) * 0.55f + (Noise(float2(d * 7.0f, cell * 3.1f)) - 0.5f) * 0.20f;
        float perp = d * (frac(sa) - 0.5f) * TAU / N - wob;
        float reach = (2.2f + 4.0f * Hash11(cell + 17.0f)) * EaseOut(b / 0.16f);
        float taper = saturate(1.0f - d / max(reach, 0.01f));
        float3 crack = lerp(GOLD, WHITE, exp(-b * 4.0f));
        L += crack * (GroundLine(perp, 0.11f * taper, fw) * 1.0f + Glow(perp, 0.09f) * taper * 0.4f) * fade * saturate(d / 0.8f);
    }
    // 着弾点の照り返し
    L += float3(1.0f, 0.55f, 0.75f) * exp(-d / 1.8f) * exp(-b * 2.8f) * 0.28f;
    return L * smoothstep(0.02f, 0.16f, b) * (0.50f + 0.50f * smoothstep(0.12f, 0.55f, b));
}

// ---------------------------------------------------------------
// 飛び散る光の結晶(重力で落ちる)
// ---------------------------------------------------------------
float3 Shards(float2 p, float b)
{
    if (b > 1.7f) return 0.0f;
    float ppm = max(Center.z, 40.0f * U);
    float3 L = 0.0f;
    float2 q = p - Center.xy - float2(0.0f, 0.5f * 5.5f * b * b * ppm);
    float qr = length(q);
    float qa = atan2(q.y, q.x) + PI;
    float travel = (1.0f - exp(-b * 3.2f)) / 3.2f;

    [unroll] for (int l = 0; l < 3; ++l) {
        float N = 16.0f + 9.0f * l;
        float speed = (4.5f + 4.5f * l) * ppm;
        if (qr > speed * travel * 1.5f + 150.0f * U) continue;
        float base = floor(qa / TAU * N);
        [unroll] for (int n = -1; n <= 1; ++n) {
            float id = base + n;
            id -= N * floor(id / N);
            float seed = id + l * 101.0f;
            float ang = (id + 0.5f + (Hash11(seed + 0.3f) - 0.5f) * 0.9f) / N * TAU - PI;
            float rr = (35.0f + 75.0f * Hash11(seed + 8.3f)) * U + speed * travel * (0.40f + 0.95f * Hash11(seed + 1.7f));
            float2 e = q - Dir(ang) * rr;
            float2 lc = Rot(e, -ang);
            float size = (4.0f + 9.0f * Hash11(seed + 2.9f)) * U * (1.0f - 0.4f * l / 2.0f);
            float stretch = 1.0f + 3.5f * exp(-b * 5.0f);
            float spin = abs(cos(b * (7.0f + 9.0f * Hash11(seed + 4.1f)) + seed));
            float dia = abs(lc.x) / (size * stretch) + abs(lc.y) / (size * (0.18f + 0.34f * spin));
            float body = saturate((1.0f - dia) * size * 0.35f);
            float life = 1.0f - smoothstep(0.45f, 1.0f, b / (0.9f + 0.8f * Hash11(seed + 6.6f)));
            float3 col = Palette((int)seed);
            float flash = pow(spin, 12.0f);
            L += (lerp(col, WHITE, 0.25f + 0.75f * flash) * body * 1.3f + col * Glow(length(e), size * 0.55f) * 0.55f
                  + WHITE * Star(e, size * 1.6f, 0.7f * U) * flash * 0.6f * (1.0f - smoothstep(size * 2.0f, size * 4.0f, length(e)))) * life;
        }
    }
    return L;
}

// 後に残って瞬きながら昇る光の粒
float3 Motes(float2 p, float b)
{
    if (b < 0.1f) return 0.0f;
    float2 h = p - Center.xy;
    float spread = Screen.y * (0.10f + 0.85f * EaseOut(b / 0.9f));
    float mask = (1.0f - smoothstep(spread * 0.35f, spread, length(h * float2(0.8f, 1.0f))))
                 * saturate((b - 0.1f) / 0.25f) * (1.0f - smoothstep(1.2f, LIFE, b));
    if (mask <= 0.0f) return 0.0f;

    float3 L = 0.0f;
    [unroll] for (int l = 0; l < 2; ++l) {
        float cell = (58.0f - 22.0f * l) * U;
        float2 q = p + float2(sin(b * 1.7f + l * 2.0f) * 12.0f * U, b * (46.0f - 16.0f * l) * U);
        float2 id = floor(q / cell);
        float rnd = Hash21(id + l * 57.0f);
        if (rnd < 0.74f) continue;
        float2 e = q - (id + 0.3f + 0.4f * float2(Hash21(id + 7.7f), Hash21(id + 3.3f))) * cell;
        float er = length(e);
        float tw = pow(0.5f + 0.5f * sin(b * (6.0f + 8.0f * rnd) + rnd * 90.0f), 2.0f);
        float size = (1.0f - 0.35f * l) * U;
        float star = Glow(er, 2.0f * size) + (Needle(e, 6.0f * size, 0.8f * U) + Needle(e.yx, 6.0f * size, 0.8f * U)) * 0.9f;
        L += lerp(Palette((int)(rnd * 977.0f)), WHITE, 0.3f) * star * tw * (1.0f - smoothstep(8.0f * U, 15.0f * U, er)) * 1.5f;
    }
    return L * mask;
}

// 球どうしのぶつかりと着水の火花
float3 Sparks(float2 p)
{
    float3 L = 0.0f;
    [loop] for (int j = 0; j < 10; ++j) {
        float4 s = Spark[j];
        if (s.z < 0.0f || s.z > 0.4f) continue;
        float2 h = p - s.xy;
        float hd = length(h);
        float size = abs(s.w);
        if (hd > size * 6.0f + 60.0f * U) continue;
        float k = s.z / 0.4f;
        float f = (1.0f - k) * (1.0f - k);
        float ring = hd - size * (0.3f + 2.2f * EaseOut(k));
        float3 col = s.w < 0.0f ? CYAN : GOLD;
        L += WHITE * Glow(hd, size * 0.35f) * 1.8f * f * (1.0f - k);
        L += lerp(col, WHITE, 0.3f) * Star(Rot(h, j * 0.7f), size * 1.4f, 1.1f * U) * 1.3f * f
             * (1.0f - smoothstep(size * 4.0f, size * 6.0f + 60.0f * U, hd));
        L += col * (Line(ring, 2.0f * U * (1.0f - k) + U) + Glow(ring, 5.0f * U) * 0.4f) * f * 1.3f;
    }
    return L;
}

float4 main(PS_IN input) : SV_TARGET
{
    float2 p = (input.Position.xy - Viewport.xy) / Viewport.zw * Screen.xy;
    U = Screen.y / 900.0f;
    float t = Pillar.z;
    float age = Screen.z;
    float b = age - Screen.w;   // 止まりが解けてからの秒
    float seen = Center.w;

    // 弾けた直後は投げた敵の尾を弱めて、中心が潰れないようにする
    float3 L = Trails(p, t) * (b > 0.0f ? smoothstep(0.0f, 0.25f, b) * 0.6f + 0.4f : 1.0f);
    L += Sparks(p);
    float dark = 0.16f * saturate(t / 0.2f);   // 飛んでいる間は少しだけ夜に寄せる
    float flash = 0.0f;
    float away = length(p - Center.xy) / Screen.y;

    if (age >= 0.0f) {
        if (b < 0.0f) {
            if (seen > 0.5f) L += HoldFx(p, age);
            dark = 0.52f + 0.26f * smoothstep(0.05f, 0.65f, away);
            flash = 0.55f * exp(-age * 55.0f);
        } else {
            L += GroundFx(p, b);
            if (seen > 0.5f) {
                L += PillarFx(p, b);
                L += BurstFx(p, b, t);
                L += Shards(p, b);
                L += Motes(p, b);
            }
            dark = (0.34f + 0.30f * smoothstep(0.10f, 0.80f, away)) * (1.0f - smoothstep(0.25f, 1.7f, b));
            flash = 0.85f * exp(-b * 24.0f);
        }
    }

    // 強い所は白へ飛び、周りには色が残る
    L = 1.0f - exp(-L * 1.2f);

    float3 tint = float3(0.030f, 0.008f, 0.100f);
    float3 rgb = L + tint * dark;
    rgb = lerp(rgb, float3(1.0f, 0.96f, 0.97f), flash);
    return float4(rgb, lerp(dark, 1.0f, flash));
}
