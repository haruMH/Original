// =================================================================
// spell_fx_ps.hlsl
// タイトルの詠唱演出: 魔法陣・3つの弧の軌跡・成功の弾け・発射の閃光を距離関数で描く
// 乗算済みアルファで出力し、背景を沈める(a)のと光を足す(rgb)のを1回で行う
// =================================================================
cbuffer SpellFxBuffer : register(b6)
{
    float4 Viewport;   // x, y, w, h (描画先ピクセル)
    float4 Screen;     // 画面幅, 画面高さ, 経過秒, 背景を沈める強さ
    float4 Circle;     // 中心x, 中心y, 半径, 濃さ
    float4 Anchor;     // 敵x, 敵y, 敵の輪の半径, 濃さ
    float4 Trace;      // 軌跡の進み(0-3), 完成からの秒, 発射からの秒, 照準の残り秒
    float4 Hit[3];     // x, y, 叩いてからの秒, PERFECT=1
}

#include "fx_common.hlsli"

static const float SIGIL = 0.74f;   // 図形の角の半径(spell_fx_params.h と合わせる)

// ---------------------------------------------------------------
// 魔法陣
// ---------------------------------------------------------------
// 色収差で縁がわずかに虹色になる輪
float3 Ring(float r, float radius, float w, float halo)
{
    float3 d = r - radius + float3(1.3f, 0.0f, -1.3f) * U;
    float3 o;
    o.r = Line(d.r, w) + Glow(d.r, halo) * 0.20f;
    o.g = Line(d.g, w) + Glow(d.g, halo) * 0.20f;
    o.b = Line(d.b, w) + Glow(d.b, halo) * 0.20f;
    return o;
}

// 円周を回りながら現れる
float Reveal(float at, float k) { return saturate((k * 1.04f - at) * 40.0f); }

// 輪の間を回る架空の文字
float Runes(float r, float a, float R, float t)
{
    const float N = 26.0f;
    float band = r - R * 0.908f;
    if (abs(band) > R * 0.047f) return 0.0f;

    float ra = (a - t * 0.28f) / TAU * N;
    float cell = floor(ra);
    float local = frac(ra) - 0.5f;
    float seed = cell - N * floor(cell / N);
    float2 g = float2(local * TAU / N * r, band);
    float2 size = float2(R * 0.021f, R * 0.029f);

    float d = Glyph(g, size, seed);

    float edge = length(float2((abs(local) - 0.5f) * TAU / N * r, band));   // 文字の区切りの点
    return Line(d, 1.6f * U) + Glow(d, 2.2f * U) * 0.16f + Glow(edge, 1.4f * U) * 0.6f;
}

float3 MagicCircle(float2 p, float t, float done)
{
    float2 v = p - Circle.xy;
    float R = Circle.z;
    float r = length(v);
    if (Circle.w <= 0.001f || r > R * 1.8f) return 0.0f;

    float a = atan2(v.y, v.x);
    float at = frac(a / TAU + 0.25f);   // 真上が0
    float k0 = EaseOut(t / 0.50f);
    float k1 = EaseOut((t - 0.08f) / 0.50f);
    float k2 = EaseOut((t - 0.16f) / 0.50f);

    float3 iri = lerp(CYAN, VIOLET, 0.5f + 0.5f * sin(a * 2.0f + t * 1.6f));
    float3 iri2 = lerp(VIOLET, PINK, 0.5f + 0.5f * sin(a * 1.0f - t * 1.1f));
    float3 L = 0.0f;

    // 外周の二重線
    L += iri * (Ring(r, R * 1.000f, 2.4f * U, 7.0f * U) + Ring(r, R * 0.962f, 1.0f * U, 3.0f * U)) * Reveal(at, k0);
    // 文字の帯
    L += lerp(iri, WHITE, 0.35f) * Runes(r, a, R, t) * Reveal(1.0f - at, k1);
    L += iri * Ring(r, R * 0.855f, 1.0f * U, 3.0f * U) * Reveal(1.0f - at, k1);
    // 目盛り(逆回り)
    float tickA = (a + t * 0.22f) / TAU * 108.0f;
    float tick = abs(frac(tickA) - 0.5f) * TAU / 108.0f * r;
    float tickLong = step(abs(frac(floor(tickA) / 9.0f)), 0.01f);
    float inBand = saturate((r - R * lerp(0.803f, 0.790f, tickLong)) + 0.5f) * saturate((R * lerp(0.828f, 0.845f, tickLong) - r) + 0.5f);
    L += iri2 * Line(tick, 1.3f * U) * inBand * 0.75f * Reveal(at, k1);
    L += iri2 * Ring(r, R * 0.775f, 1.8f * U, 5.0f * U) * Reveal(at, k2);

    // 中の花形(6つの円の重なり)
    if (r < R * 0.775f) {
        float petals = 0.0f;
        [unroll] for (int i = 0; i < 6; ++i) {
            float2 c = Dir(t * 0.18f + TAU / 6.0f * i) * R * 0.385f;
            float d = length(v - c) - R * 0.385f;
            petals += Line(d, 1.0f * U) + Glow(d, 3.0f * U) * 0.12f;
        }
        L += VIOLET * petals * 0.30f * k2;
    }
    L += iri * (Ring(r, R * 0.205f, 1.2f * U, 3.0f * U) + Ring(r, R * 0.165f, 0.8f * U, 2.0f * U)) * 0.7f * Reveal(1.0f - at, k2);

    // 周りを回る小さな3つの陣
    [unroll] for (int i = 0; i < 3; ++i) {
        float2 c = Dir(t * 0.55f + TAU / 3.0f * i + 0.5f) * R * 1.14f;
        float d = length(v - c);
        float s = Line(d - R * 0.070f, 1.5f * U) + Glow(d - R * 0.070f, 3.0f * U) * 0.3f
                + Line(d - R * 0.042f, 1.0f * U) * 0.7f + Glow(d, 3.0f * U);
        L += iri * s * k2;
    }

    // 外へ漏れる光の筋
    float ray = pow(Noise(Dir(a) * 7.0f + t * 0.35f), 4.0f) + pow(Noise(Dir(a) * 17.0f - t * 0.5f), 6.0f);
    L += lerp(VIOLET, CYAN, 0.35f) * ray * 0.30f * smoothstep(R * 1.0f, R * 1.07f, r) * (1.0f - smoothstep(R * 1.1f, R * 1.7f, r)) * k0;

    // 現れる先端の火花
    if (k0 < 0.999f) {
        float2 head = Dir(k0 * TAU - PI * 0.5f) * R;
        L += WHITE * (Glow(length(v - head), 7.0f * U) * 1.8f + Needle(v - head, 24.0f * U, 1.2f * U));
    }

    float boost = (done >= 0.0f) ? 1.4f * exp(-done * 5.0f) : 0.0f;
    return L * (0.82f + boost) * (1.0f - smoothstep(R * 1.45f, R * 1.8f, r)) * Circle.w;
}

// ---------------------------------------------------------------
// 軌跡: 角から角へ、中心を大きく回り込む3つの弧
// ---------------------------------------------------------------
struct Arc
{
    float2 O;      // 円の中心
    float  r;
    float  mid;    // 弧の中ほどの向き
    float  half;   // 中ほどから始点までの角度(符号つき)
};

float2 VertexPos(int i, float Rv) { return Circle.xy + Dir(-PI * 0.5f + TAU / 3.0f * i) * Rv; }

Arc MakeArc(int i, float Rv)
{
    Arc arc;
    float opposite = -PI * 0.5f + TAU / 3.0f * ((i + 2) % 3);
    arc.O = Circle.xy - Dir(opposite) * 0.375f * Rv;
    arc.r = 0.875f * Rv;
    arc.mid = opposite;
    float2 e = VertexPos(i, Rv) - arc.O;
    arc.half = Wrap(atan2(e.y, e.x) - opposite);
    return arc;
}

float2 ArcPoint(Arc arc, float s) { return arc.O + Dir(arc.mid + arc.half * (1.0f - 2.0f * s)) * arc.r; }

float ArcParam(Arc arc, float2 p)
{
    float2 e = p - arc.O;
    return 0.5f - Wrap(atan2(e.y, e.x) - arc.mid) / (2.0f * arc.half);
}

float3 Sigil(float2 p, float t, float done)
{
    float R = Circle.z;
    float Rv = R * SIGIL;
    if (Circle.w <= 0.001f || length(p - Circle.xy) > R * 1.6f) return 0.0f;

    float open = saturate((t - 0.15f) / 0.40f);
    float ignite = (done >= 0.0f) ? saturate(done / 0.14f) : 0.0f;
    float3 L = 0.0f;
    float inside = 0.0f;

    [unroll] for (int i = 0; i < 3; ++i) {
        Arc arc = MakeArc(i, Rv);
        float raw = ArcParam(arc, p);
        float u = saturate(Trace.x - i);
        inside += saturate((arc.r - length(p - arc.O)) * 0.5f);

        // まだ描いていない所は流れる点線の下書き
        if (u < 1.0f) {
            float sf = clamp(raw, u, 1.0f);
            float df = length(p - ArcPoint(arc, sf));
            float dash = smoothstep(0.20f, 0.34f, abs(frac(sf * 16.0f - t * 1.5f) - 0.5f));
            L += lerp(VIOLET, WHITE, 0.25f) * (Line(df, 2.0f * U) + Glow(df, 5.0f * U) * 0.22f) * dash * 0.55f * open;
        }
        if (u <= 0.0f) continue;

        float s = clamp(raw, 0.0f, u);
        float dist = length(p - ArcPoint(arc, s));
        float startDist = length(p - ArcPoint(arc, 0.0f));   // 円周をまたぐ側は始点の方が近いことがある
        if (startDist < dist) { dist = startDist; s = 0.0f; }

        float pos = i + s;                                    // 全体を通した位置
        float behind = max(0.0f, Trace.x - pos);
        float fresh = exp(-behind * 2.8f);                    // 描きたてほど強い
        float taper = 0.42f + 0.58f * sin(PI * clamp(s, 0.07f, 0.93f));   // 筆のような太さ

        float3 col = lerp(CYAN, VIOLET, saturate(0.5f + 0.6f * sin(pos * 2.3f - t * 2.6f)));
        col = lerp(col, PINK, 0.45f * (0.5f + 0.5f * sin(pos * 3.9f + t * 2.1f)));
        col = lerp(col, GOLD, ignite);
        float flow = 0.65f + 0.70f * Noise(float2(pos * 17.0f - t * 10.0f, pos * 5.0f + 7.0f));

        // 芯(白) → 色の光 → 遠くに残る淡い光
        L += WHITE * Line(dist, 4.0f * U * taper * (1.0f + 0.5f * ignite)) * (1.0f + 0.8f * fresh);
        L += col * Glow(dist, 6.0f * U * taper) * (0.85f + 0.70f * fresh) * flow;
        L += col * exp(-dist / (32.0f * U)) * (0.11f + 0.20f * fresh);

        if (raw > 0.0f && raw < u) {
            float radial = length(p - arc.O) - arc.r;
            if (abs(radial) < 42.0f * U) {
                float ends = sin(PI * s);
                // 液体の光のように流れる帯
                float width = (8.0f + 16.0f * ends) * U;
                float band = 1.0f - smoothstep(width * 0.35f, width, abs(radial));
                float flowA = Noise(float2(pos * 26.0f - t * 11.0f, radial / (5.0f * U) + pos * 9.0f));
                float flowB = Noise(float2(pos * 61.0f - t * 19.0f, radial / (2.6f * U) - t * 2.0f));
                L += col * band * (pow(flowA, 2.0f) * 0.75f + pow(flowB, 5.0f) * 1.3f) * (0.55f + 0.75f * fresh);

                // 2本の細い糸がらせん状に絡む
                float amp = 21.0f * U * ends * (0.75f + 0.40f * fresh) * (1.0f - 0.8f * ignite);
                float ph = pos * 15.0f - t * 8.0f;
                float f1 = radial - sin(ph) * amp;
                float f2 = radial - sin(ph + 2.5f) * amp * 0.80f;
                float3 thread1 = lerp(lerp(CYAN, WHITE, 0.35f), GOLD, ignite);
                float3 thread2 = lerp(lerp(PINK, WHITE, 0.20f), GOLD, ignite);
                L += thread1 * (Line(f1, 1.6f * U) + Glow(f1, 2.6f * U) * 0.35f) * (0.75f + 0.35f * cos(ph)) * ends;
                L += thread2 * (Line(f2, 1.4f * U) + Glow(f2, 2.4f * U) * 0.35f) * (0.75f - 0.35f * cos(ph)) * ends;
            }
        }

        // こぼれる星屑
        if (dist < 30.0f * U) {
            float cell = 17.0f * U;
            float2 id = floor(p / cell);
            float h = Hash21(id + i * 17.0f);
            if (h > 0.72f) {
                float2 e = p - (id + 0.3f + 0.4f * float2(Hash21(id + 3.1f), Hash21(id + 8.7f))) * cell;
                float er = length(e);
                float tw = pow(0.5f + 0.5f * sin(t * 12.0f + h * 90.0f), 4.0f);
                float star = Glow(er, 1.2f * U) + Needle(e, 3.0f * U, 0.6f * U) + Needle(e.yx, 3.0f * U, 0.6f * U);
                L += lerp(col, WHITE, 0.5f) * star * (1.0f - smoothstep(3.0f * U, 5.0f * U, er))
                     * tw * (0.4f + 1.0f * fresh) * (1.0f - smoothstep(8.0f * U, 30.0f * U, dist));
            }
        }
    }

    // 完成すると花びらの内側が淡く灯る
    if (ignite > 0.0f) {
        float petal = saturate(inside - 1.0f);
        float core = saturate(inside - 2.0f);
        L += lerp(GOLD, PINK, 0.25f) * (petal * 0.16f + core * 0.14f) * ignite * (0.35f + 0.65f * exp(-done * 3.0f));
    }

    // 角の印
    [unroll] for (int i = 0; i < 3; ++i) {
        float2 e = p - VertexPos(i, Rv);
        float before = Hit[(i + 2) % 3].z;               // この角に届く直前の成功
        float lit = (i == 0) ? 1.0f : step(0.0f, before);   // 0番は書き始めの点
        float diamond = abs(e.x) + abs(e.y);
        float er = length(e);
        float3 c = lerp(lerp(VIOLET, WHITE, 0.3f), GOLD, lit);
        L += c * (Line(diamond - 12.0f * U, 2.2f * U) + Glow(diamond - 12.0f * U, 3.0f * U) * 0.30f) * open;
        L += c * Line(er - 20.0f * U, 1.2f * U) * 0.8f * open;
        L += (GOLD * Glow(er, 9.0f * U) * 0.8f + WHITE * Line(diamond - 2.0f * U, 7.0f * U)) * lit * open;
    }

    // 次の角の照準: 輪と矢じりが収束して重なる
    int next = (Hit[0].z >= 0.0f ? 1 : 0) + (Hit[1].z >= 0.0f ? 1 : 0) + (Hit[2].z >= 0.0f ? 1 : 0);
    if (Trace.w >= 0.0f && next < 3) {
        float2 e = p - VertexPos((next + 1) % 3, Rv);
        float er = length(e);
        float closeness = 1.0f - saturate(Trace.w / 0.45f);
        float rr = (22.0f + Trace.w * 140.0f) * U;
        L += GOLD * (Line(er - rr, 1.8f * U) + Glow(er - rr, 4.0f * U) * 0.3f) * (0.45f + 0.8f * closeness) * open;
        [unroll] for (int k = 0; k < 3; ++k) {
            float2 q = Rot(e, -(t * 3.2f + TAU / 3.0f * k));
            float2 tip = float2(rr + 2.0f * U, 0.0f);
            float d = min(Segment(q, tip, float2(rr + 17.0f * U, 10.0f * U)),
                          Segment(q, tip, float2(rr + 17.0f * U, -10.0f * U)));
            L += lerp(GOLD, WHITE, closeness) * (Line(d, 2.6f * U) + Glow(d, 4.0f * U) * 0.3f) * open;
        }
    }

    // 先端の彗星
    if (Trace.x < 3.0f) {
        int seg = min(2, (int)Trace.x);
        Arc arc = MakeArc(seg, Rv);
        float2 h = p - ArcPoint(arc, Trace.x - seg);
        float hd = length(h);
        float flick = 0.88f + 0.12f * sin(t * 37.0f);
        L += WHITE * Glow(hd, 7.0f * U) * 2.0f * open;
        L += CYAN * Glow(hd, 24.0f * U) * 0.50f * open;
        float2 q = Rot(h, 0.22f * sin(t * 3.0f));
        L += float3(0.75f, 0.92f, 1.0f) * (Needle(q, 52.0f * U * flick, 1.3f * U) + Needle(q.yx, 30.0f * U * flick, 1.3f * U)) * 1.7f * open;
        q = Rot(h, t * 2.5f);
        L += PINK * (Needle(q, 20.0f * U, 1.0f * U) + Needle(q.yx, 20.0f * U, 1.0f * U)) * open;
    }

    return L * Circle.w;
}

// ---------------------------------------------------------------
// 周りを昇る光の粒
// ---------------------------------------------------------------
float3 Dust(float2 p, float t)
{
    float R = Circle.z;
    float dist = length(p - Circle.xy);
    if (Circle.w <= 0.001f || dist > R * 1.75f) return 0.0f;

    float cell = 38.0f * U;
    float2 q = p + float2(0.0f, t * 36.0f * U);
    float2 id = floor(q / cell);
    float h = Hash21(id);
    if (h < 0.76f) return 0.0f;
    float2 e = q - (id + 0.3f + 0.4f * float2(Hash21(id + 7.7f), Hash21(id + 3.3f))) * cell;
    float er = length(e);
    float tw = pow(0.5f + 0.5f * sin(t * 5.0f + h * 70.0f), 2.0f);
    float star = Glow(er, 1.4f * U) + (Needle(e, 4.0f * U, 0.6f * U) + Needle(e.yx, 4.0f * U, 0.6f * U)) * 0.8f;
    star *= 1.0f - smoothstep(6.0f * U, 11.0f * U, er);
    float3 col = lerp(CYAN, GOLD, step(0.55f, Hash21(id + 1.1f)));
    return col * star * tw * (1.0f - smoothstep(R * 0.9f, R * 1.75f, dist)) * saturate(t / 0.4f) * Circle.w;
}

// ---------------------------------------------------------------
// 掴んだ敵の小さな陣と、大きな陣へ流れる魔力
// ---------------------------------------------------------------
float3 AnchorFx(float2 p, float t)
{
    if (Anchor.w <= 0.001f) return 0.0f;
    float2 h = p - Anchor.xy;
    float hr = length(h);
    float Ar = Anchor.z;
    if (hr > Ar * 3.2f) return 0.0f;

    float a = atan2(h.y, h.x);
    float grow = saturate(t / 0.45f);
    float3 L = 0.0f;
    float d1 = hr - Ar * (0.6f + 0.4f * EaseOut(t / 0.45f));
    float d2 = hr - Ar * 1.34f;
    float dash1 = smoothstep(0.05f, 0.10f, abs(frac(a / TAU * 3.0f - t * 0.9f) - 0.5f));
    float dash2 = smoothstep(0.20f, 0.26f, abs(frac(a / TAU * 4.0f + t * 0.6f) - 0.5f));
    L += CYAN * (Line(d1, 1.8f * U) + Glow(d1, 5.0f * U) * 0.3f) * dash1;
    L += VIOLET * (Line(d2, 1.4f * U) + Glow(d2, 4.0f * U) * 0.3f) * dash2;
    float tick = abs(frac(a / TAU * 36.0f + t * 0.4f) - 0.5f) * TAU / 36.0f * hr;
    L += CYAN * Line(tick, 1.2f * U) * saturate(4.0f * U - abs(hr - Ar * 1.18f)) * 0.8f;

    // 渦を巻いて吸い込まれる光
    [unroll] for (int k = 0; k < 14; ++k) {
        float ph = frac(t * (0.9f + 0.5f * Hash11(k + 1.0f)) + Hash11(k * 3.0f + 2.0f));
        float ang = Hash11(k * 7.0f + 3.0f) * TAU + ph * 4.0f;
        float2 c = Dir(ang) * Ar * 2.8f * (1.0f - ph);
        float2 e = Rot(h - c, -(ang + PI * 0.62f));
        L += lerp(CYAN, PINK, Hash11(k + 0.5f)) * (Glow(length(e), 2.2f * U) + Needle(e, 11.0f * U, 1.0f * U) * 0.7f) * ph * 1.2f;
    }
    L += CYAN * Glow(hr, Ar * 0.45f) * 0.18f;
    return L * grow * Anchor.w * (1.0f - smoothstep(Ar * 2.2f, Ar * 3.2f, hr));
}

float3 Stream(float2 p, float t)
{
    if (Anchor.w <= 0.001f || Circle.w <= 0.001f) return 0.0f;
    float2 A = Anchor.xy;
    float2 B = Circle.xy + normalize(A - Circle.xy) * Circle.z;
    float2 M = (A + B) * 0.5f + float2(0.0f, -Circle.z * 0.50f);
    float2 lo = min(min(A, M), B) - 30.0f * U, hi = max(max(A, M), B) + 30.0f * U;
    if (any(p < lo) || any(p > hi)) return 0.0f;

    float dmin = 100000.0f, um = 0.0f;
    float2 prev = A;
    [unroll] for (int k = 1; k <= 16; ++k) {
        float u = k / 16.0f;
        float2 cur = lerp(lerp(A, M, u), lerp(M, B, u), u);
        float2 pa = p - prev, ba = cur - prev;
        float h = saturate(dot(pa, ba) / max(dot(ba, ba), 0.001f));
        float d = length(pa - ba * h);
        if (d < dmin) { dmin = d; um = (k - 1 + h) / 16.0f; }
        prev = cur;
    }
    float pulse = pow(saturate(0.5f + 0.5f * sin((um * 2.5f - t * 2.4f) * TAU)), 6.0f);
    float3 c = CYAN * Glow(dmin, 3.0f * U) * (0.22f + 1.1f * pulse) + WHITE * Line(dmin, 1.2f * U) * (0.20f + 0.8f * pulse);
    return c * (0.25f + 0.75f * sin(PI * um)) * saturate((t - 0.25f) / 0.4f) * (1.0f - smoothstep(18.0f * U, 28.0f * U, dmin)) * Circle.w;
}

// ---------------------------------------------------------------
// 角を叩いた弾け
// ---------------------------------------------------------------
float3 Burst(float2 p, float4 hit, float seed)
{
    float age = hit.z;
    if (age < 0.0f || age > 0.5f) return 0.0f;
    float2 h = p - hit.xy;
    float hd = length(h);
    if (hd > 520.0f * U) return 0.0f;

    float k = age / 0.5f;
    float fade = (1.0f - k) * (1.0f - k);
    float e = EaseOut(k);
    float3 hc = hit.w > 0.5f ? GOLD : CYAN;

    float3 L = WHITE * Glow(hd, 18.0f * U) * 2.4f * exp(-age * 13.0f);
    L += lerp(hc, WHITE, 0.4f) * (Needle(h, 160.0f * U, 1.5f * U) + Needle(h.yx, 90.0f * U, 1.5f * U)) * 2.0f * fade;
    float2 q = Rot(h, PI * 0.25f);
    L += hc * (Needle(q, 48.0f * U, 1.1f * U) + Needle(q.yx, 48.0f * U, 1.1f * U)) * 1.2f * fade;

    float ring = hd - (14.0f + 112.0f * e) * U;
    L += hc * (Line(ring, (2.6f * (1.0f - k) + 0.8f) * U) + Glow(ring, 7.0f * U) * 0.45f) * fade * 1.5f;
    ring = hd - (8.0f + 70.0f * e) * U;
    L += CYAN * Glow(ring, 2.4f * U) * fade;

    // 飛び散る光の筋
    float ha = (atan2(h.y, h.x) + PI) / TAU * 30.0f;
    float rnd = Hash11(floor(ha) + seed * 37.0f);
    float tang = abs(frac(ha) - 0.5f) * TAU / 30.0f * hd;
    float mid = (22.0f + 180.0f * e * (0.35f + 0.75f * rnd)) * U;
    float len = (16.0f + 55.0f * rnd) * (1.0f - k) * U;
    L += lerp(hc, WHITE, 0.45f) * Line(tang, 1.8f * U) * saturate(1.0f - abs(hd - mid) / len) * fade * 1.8f;

    return L * (1.0f - smoothstep(300.0f * U, 520.0f * U, hd));
}

// ---------------------------------------------------------------
// 完成と発射
// ---------------------------------------------------------------
float3 Finale(float2 p, float done)
{
    if (done < 0.0f || done > 0.6f) return 0.0f;
    float2 v = p - Circle.xy;
    float r = length(v);
    float R = Circle.z;
    float k = saturate(done / 0.45f);
    float a = atan2(v.y, v.x);

    float wave = r - R * (0.2f + 1.7f * EaseOut(k));
    float3 L = GOLD * Glow(wave, (3.0f + 20.0f * k) * U) * 1.4f * (1.0f - k) * (1.0f - k);
    L += WHITE * Line(wave, 3.0f * U * (1.0f - k)) * (1.0f - k);
    float ray = pow(Noise(Dir(a) * 13.0f + 4.2f), 5.0f);
    L += float3(1.0f, 0.80f, 0.45f) * ray * exp(-done * 6.0f) * 2.0f * (1.0f - smoothstep(R * 0.9f, R * 1.9f, r));
    L += float3(1.0f, 0.84f, 0.58f) * Glow(r, R * 0.28f) * exp(-done * 9.0f) * 0.8f;
    return L;
}

float3 ReleaseFx(float2 p, float rel)
{
    if (rel < 0.0f || rel > 0.4f) return 0.0f;
    float k = rel / 0.4f;
    float f = (1.0f - k) * (1.0f - k);
    float e = EaseOut(k);
    float2 h = p - Anchor.xy;
    float hr = length(h);

    float3 L = WHITE * Glow(hr, 46.0f * U) * 3.0f * f * (1.0f - k);
    L += CYAN * Glow(hr - (20.0f + 380.0f * e) * U, (5.0f + 14.0f * k) * U) * 1.7f * f;
    L += VIOLET * Glow(hr - (10.0f + 240.0f * e) * U, 4.0f * U) * 1.6f * f;
    L += float3(0.70f, 0.90f, 1.0f) * (Needle(h, 500.0f * U, 2.2f * U) * 2.4f + Needle(h.yx, 140.0f * U, 2.0f * U) * 1.4f) * f;
    float ray = pow(Noise(Dir(atan2(h.y, h.x)) * 22.0f + 1.3f), 6.0f);
    L += WHITE * ray * f * 2.2f * smoothstep(40.0f * U, 120.0f * U, hr) * (1.0f - smoothstep(200.0f * U, 560.0f * U, hr));
    return L;
}

float4 main(PS_IN input) : SV_TARGET
{
    float2 p = (input.Position.xy - Viewport.xy) / Viewport.zw * Screen.xy;
    U = Screen.y / 900.0f;
    float t = Screen.z;
    float done = Trace.y;

    float3 L = MagicCircle(p, t, done);
    L += Sigil(p, t, done);
    L += Dust(p, t);
    L += Stream(p, t);
    L += AnchorFx(p, t);
    [unroll] for (int j = 0; j < 3; ++j) L += Burst(p, Hit[j], j + 1.0f);
    L += Finale(p, done);
    L += ReleaseFx(p, Trace.z);

    // 強い所は白へ飛び、周りには色が残る
    L = 1.0f - exp(-L * 1.2f);

    // 魔法の後ろほど背景を夜の色へ沈める
    float R = Circle.z;
    float dist = length(p - Circle.xy);
    float dark = (0.34f + 0.40f * (1.0f - smoothstep(R * 0.5f, R * 1.9f, dist))) * saturate(t / 0.35f) * Screen.w;
    float3 tint = float3(0.030f, 0.008f, 0.100f);
    return float4(L + tint * dark, dark);
}
