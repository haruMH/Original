#pragma once
#include <cmath>

// =================================================================
// タイトルの詠唱演出: シェーダー(spell_fx_ps)へ渡す値の計算
// エンジンに依存しない(見た目の確認用に単体でも描けるようにするため)
// =================================================================

// シェーダーの cbuffer(b6) と同じ並び
struct SpellFxCB
{
    float viewport[4];  // 描画先ピクセル: x, y, 幅, 高さ
    float screen[4];    // 画面幅, 画面高さ, 経過秒, 背景を沈める強さ
    float circle[4];    // 中心x, 中心y, 半径, 魔法陣の濃さ
    float anchor[4];    // 敵x, 敵y, 敵の輪の半径, 敵の輪の濃さ
    float trace[4];     // 軌跡の進み(0-3), 完成からの秒(<0=未完成), 発射からの秒(<0=未発射), 照準の残り秒(<0=なし)
    float hit[3][4];    // x, y, 叩いてからの秒(<0=未), PERFECT=1
};

struct SpellFxState
{
    float time;              // 詠唱開始からの秒
    int   next;              // 次に叩く角(0-2)。3=完成
    float noteTime[3];       // 角に着く時刻
    float judgedAt[3];       // 叩いた時刻(<0=未)
    bool  perfect[3];
    float releaseAt;         // 発射した時刻(<0=未)
    float anchorX, anchorY;  // 掴んだ敵の画面上の位置(0-1)
};

namespace SpellFx
{
    constexpr float CENTER_X = 0.60f, CENTER_Y = 0.47f;    // 魔法陣の中心(画面の割合)
    constexpr float RADIUS = 0.31f;                        // 画面の短辺に対する半径
    constexpr float SIGIL = 0.74f;                         // 図形の角の半径(魔法陣に対して。シェーダーと合わせる)
    constexpr float COLLAPSE_DELAY = 0.22f;                // 完成してから敵へ吸い込まれ始めるまで
    constexpr float COLLAPSE_TIME = 0.32f;
    constexpr float RELEASE_TIME = 0.4f;                   // 発射の閃光の長さ

    inline float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

    // 角の画面位置。0=上, 1=右下, 2=左下
    inline void Vertex(float cx, float cy, float r, int i, float& x, float& y)
    {
        const float a = -1.5707963f + 2.0943951f * (float)i;
        x = cx + cosf(a) * r;
        y = cy + sinf(a) * r;
    }

    inline SpellFxCB Build(const SpellFxState& s, float sw, float sh)
    {
        SpellFxCB cb = {};
        const float t = s.time;
        const float cx = sw * CENTER_X, cy = sh * CENTER_Y;
        const float R = (sw < sh ? sw : sh) * RADIUS;
        const float ax = sw * s.anchorX, ay = sh * s.anchorY;
        const float done = (s.next >= 3) ? t - s.judgedAt[2] : -1.0f;
        const float rel = (s.releaseAt >= 0.0f) ? t - s.releaseAt : -1.0f;

        // 完成を見せてから、加速しながら敵へ吸い込まれる
        const float c = Saturate((done - COLLAPSE_DELAY) / COLLAPSE_TIME);
        const float k = c * c;

        cb.screen[0] = sw; cb.screen[1] = sh; cb.screen[2] = t;
        cb.screen[3] = (rel >= 0.0f) ? 1.0f - Saturate(rel / 0.3f) : 1.0f;

        cb.circle[0] = cx + (ax - cx) * k;
        cb.circle[1] = cy + (ay - cy) * k;
        cb.circle[2] = R * (1.0f - 0.92f * k);
        cb.circle[3] = (rel >= 0.0f) ? 0.0f : 1.0f - c * c * c * c;

        cb.anchor[0] = ax; cb.anchor[1] = ay; cb.anchor[2] = R * 0.27f;
        cb.anchor[3] = (rel >= 0.0f) ? 0.0f : 1.0f;

        float progress = 3.0f, remain = -1.0f;
        if (s.next < 3) {
            const float from = (s.next == 0) ? 0.0f : s.noteTime[s.next - 1];
            progress = (float)s.next + Saturate((t - from) / (s.noteTime[s.next] - from));
            remain = (s.noteTime[s.next] > t) ? s.noteTime[s.next] - t : 0.0f;
        }
        cb.trace[0] = progress; cb.trace[1] = done; cb.trace[2] = rel; cb.trace[3] = remain;

        for (int j = 0; j < 3; ++j) {
            Vertex(cx, cy, R * SIGIL, (j + 1) % 3, cb.hit[j][0], cb.hit[j][1]);
            cb.hit[j][2] = (s.judgedAt[j] >= 0.0f) ? t - s.judgedAt[j] : -1.0f;
            cb.hit[j][3] = s.perfect[j] ? 1.0f : 0.0f;
        }
        return cb;
    }
}
