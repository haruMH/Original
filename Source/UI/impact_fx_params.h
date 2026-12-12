#pragma once
#include <DirectXMath.h>
#include <cmath>

// =================================================================
// タイトルの着弾演出: シェーダー(impact_fx_ps)へ渡す値の計算
// エンジンに依存しない(見た目の確認用に単体でも描けるようにするため)
// =================================================================

constexpr int IMPACT_BODIES = 9;    // 軌跡を引く球の数(0=投げた敵)
constexpr int IMPACT_POINTS = 7;    // 軌跡1本の点の数(先頭が今の位置)
constexpr int IMPACT_SPARKS = 10;   // 同時に出せる小さな火花の数

// シェーダーの cbuffer(b6) と同じ並び
struct ImpactFxCB
{
    float viewport[4];  // 描画先ピクセル: x, y, 幅, 高さ
    float screen[4];    // 画面幅, 画面高さ, 着弾からの秒(<0=未着弾), 着弾で止まる長さ(秒)
    float center[4];    // 着弾点の画面 x, y, その奥行きでの1mのピクセル数, 画面の前にある=1
    float pillar[4];    // 光の柱の上端 x, y, 発射からの秒, 軌跡の濃さ
    float eye[4];       // 視点, 着弾点の地面の高さ
    float right[4];     // カメラの右, tan(横の半画角)
    float up[4];        // カメラの上, tan(縦の半画角)
    float front[4];     // カメラの前, 地面の傾き(z方向)
    float hit[4];       // 着弾点(ワールド)
    float trail[IMPACT_BODIES * IMPACT_POINTS][4];  // x, y, 太さ(px), 濃さ
    float box[IMPACT_BODIES][4];                    // 軌跡を囲む範囲(左, 上, 右, 下)
    float spark[IMPACT_SPARKS][4];                  // x, y, 経過秒(<0=なし), 大きさ(px。負=水)
};

struct ImpactTrail
{
    DirectX::XMFLOAT3 point[IMPACT_POINTS];  // 0 が今の位置
    float strength;                          // 0=出していない
    float radius;                            // 見た目の半径(m)
    int   frame;
};

struct ImpactSpark
{
    DirectX::XMFLOAT3 pos;
    float age;      // <0 = 空き
    float size;     // 大きさ(m)
    bool  water;
};

struct ImpactFxState
{
    float time;                 // 発射からの秒
    float age;                  // 着弾からの秒(<0=未着弾)
    float hold;                 // 着弾で止まる長さ(秒)
    DirectX::XMFLOAT3 impact;
    float groundY, groundSlope; // 着弾点の地面の高さと z 方向の傾き
    ImpactTrail trail[IMPACT_BODIES];
    ImpactSpark spark[IMPACT_SPARKS];
};

namespace ImpactFxMath
{
    constexpr float LIFE = 2.5f;          // 止まりが解けてから消えきるまで(秒)
    constexpr float PILLAR_HEIGHT = 7.0f; // 光の柱の高さ(m)

    inline void Clear(ImpactFxState& s)
    {
        s = ImpactFxState();
        s.age = -1.0f;
        for (ImpactSpark& k : s.spark) k.age = -1.0f;
    }

    // 球の今の位置を渡す。3回に1回、過去の位置として残す。消えた球は尾が縮んで薄れる
    inline void Track(ImpactTrail& t, const DirectX::XMFLOAT3& pos, float radius, bool alive)
    {
        if (alive && t.strength <= 0.0f) {
            for (DirectX::XMFLOAT3& p : t.point) p = pos;
            t.strength = 1.0f;
            t.frame = 0;
        }
        if (t.strength <= 0.0f) return;
        t.radius = radius;
        const bool shift = !alive || t.frame % 3 == 0;
        if (shift) for (int i = IMPACT_POINTS - 1; i > 1; --i) t.point[i] = t.point[i - 1];
        if (shift) t.point[1] = t.point[0];
        if (alive) t.point[0] = pos;
        else       t.strength -= 0.07f;
        ++t.frame;
    }

    // 着弾。hold は画面が止まっている長さ(秒)
    inline void Impact(ImpactFxState& s, const DirectX::XMFLOAT3& pos, float hold, float groundY, float groundSlope)
    {
        s.age = 0.0f;
        s.hold = hold;
        s.impact = pos;
        s.groundY = groundY;
        s.groundSlope = groundSlope;
    }

    inline void AddSpark(ImpactFxState& s, const DirectX::XMFLOAT3& pos, float size, bool water)
    {
        ImpactSpark* slot = &s.spark[0];
        for (ImpactSpark& k : s.spark) {
            if (k.age < 0.0f) { slot = &k; break; }
            if (k.age > slot->age) slot = &k;   // 空きがなければ一番古いものを使う
        }
        slot->pos = pos;
        slot->age = 0.0f;
        slot->size = size;
        slot->water = water;
    }

    // 時間を進める。消えきったら false
    inline bool Step(ImpactFxState& s, float dt)
    {
        s.time += dt;
        if (s.age >= 0.0f) s.age += dt;
        for (ImpactSpark& k : s.spark) {
            if (k.age < 0.0f) continue;
            k.age += dt;
            if (k.age > 0.4f) k.age = -1.0f;
        }
        return s.age < s.hold + LIFE;
    }

    struct Projected { float x, y, ppm; bool ok; };

    inline Projected Project(const DirectX::XMFLOAT3& p, DirectX::FXMMATRIX vp, float proj22, float sw, float sh)
    {
        using namespace DirectX;
        const XMVECTOR h = XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1.0f), vp);
        const float w = XMVectorGetW(h);
        Projected r = { 0.0f, 0.0f, 0.0f, w > 0.3f };
        if (!r.ok) return r;
        r.x = (XMVectorGetX(h) / w * 0.5f + 0.5f) * sw;
        r.y = (-XMVectorGetY(h) / w * 0.5f + 0.5f) * sh;
        r.ppm = proj22 * sh * 0.5f / w;
        return r;
    }

    inline ImpactFxCB Build(const ImpactFxState& s, DirectX::FXMMATRIX view, DirectX::CXMMATRIX proj, float sw, float sh)
    {
        using namespace DirectX;
        ImpactFxCB cb = {};
        const XMMATRIX vp = view * proj;
        XMFLOAT4X4 p, inv;
        XMStoreFloat4x4(&p, proj);
        XMStoreFloat4x4(&inv, XMMatrixInverse(nullptr, view));
        const float unit = sh / 900.0f;

        cb.screen[0] = sw; cb.screen[1] = sh; cb.screen[2] = s.age; cb.screen[3] = s.hold;

        const Projected c = Project(s.impact, vp, p._22, sw, sh);
        cb.center[0] = c.x; cb.center[1] = c.y; cb.center[2] = c.ppm; cb.center[3] = c.ok ? 1.0f : 0.0f;
        const XMFLOAT3 top(s.impact.x, s.impact.y + PILLAR_HEIGHT, s.impact.z);
        const Projected t = Project(top, vp, p._22, sw, sh);
        cb.pillar[0] = t.ok ? t.x : c.x;
        cb.pillar[1] = t.ok ? t.y : c.y - sh * 1.5f;
        cb.pillar[2] = s.time;
        cb.pillar[3] = 1.0f;

        cb.eye[0] = inv._41; cb.eye[1] = inv._42; cb.eye[2] = inv._43; cb.eye[3] = s.groundY;
        cb.right[0] = inv._11; cb.right[1] = inv._12; cb.right[2] = inv._13; cb.right[3] = 1.0f / p._11;
        cb.up[0] = inv._21; cb.up[1] = inv._22; cb.up[2] = inv._23; cb.up[3] = 1.0f / p._22;
        cb.front[0] = inv._31; cb.front[1] = inv._32; cb.front[2] = inv._33; cb.front[3] = s.groundSlope;
        cb.hit[0] = s.impact.x; cb.hit[1] = s.impact.y; cb.hit[2] = s.impact.z;

        for (int i = 0; i < IMPACT_BODIES; ++i) {
            const ImpactTrail& tr = s.trail[i];
            float lo[2] = { 1.0e6f, 1.0e6f }, hi[2] = { -1.0e6f, -1.0e6f }, wide = 0.0f;
            for (int j = 0; j < IMPACT_POINTS; ++j) {
                float* o = cb.trail[i * IMPACT_POINTS + j];
                if (tr.strength <= 0.0f) continue;
                const Projected q = Project(tr.point[j], vp, p._22, sw, sh);
                if (!q.ok) continue;
                o[0] = q.x; o[1] = q.y;
                o[2] = tr.radius * q.ppm;
                if (o[2] > 70.0f * unit) o[2] = 70.0f * unit;   // 目の前を通るときに太くなりすぎない
                o[3] = tr.strength;
                if (q.x < lo[0]) lo[0] = q.x;
                if (q.y < lo[1]) lo[1] = q.y;
                if (q.x > hi[0]) hi[0] = q.x;
                if (q.y > hi[1]) hi[1] = q.y;
                if (o[2] > wide) wide = o[2];
            }
            const float margin = wide * 3.0f + 60.0f * unit;
            cb.box[i][0] = lo[0] - margin; cb.box[i][1] = lo[1] - margin;
            cb.box[i][2] = hi[0] + margin; cb.box[i][3] = hi[1] + margin;
        }

        for (int j = 0; j < IMPACT_SPARKS; ++j) {
            const ImpactSpark& k = s.spark[j];
            cb.spark[j][2] = -1.0f;
            if (k.age < 0.0f) continue;
            const Projected q = Project(k.pos, vp, p._22, sw, sh);
            if (!q.ok) continue;
            cb.spark[j][0] = q.x; cb.spark[j][1] = q.y; cb.spark[j][2] = k.age;
            cb.spark[j][3] = (k.water ? -1.0f : 1.0f) * k.size * q.ppm;
        }
        return cb;
    }
}
