#include "parry_keys.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

using namespace DirectX;

namespace {
    constexpr int MAX_NODES   = PoseParams::Parry::MAX_KEYS * 6 + 2;      // キー(止め始めと止め終わり)を3周ぶん + 前後の構え
    constexpr int KEY_FLOATS  = sizeof(ParryKey) / sizeof(float);

    float Smooth(float t) { return t * t * (3.0f - 2.0f * t); }

    struct Nodes {
        ParryKey        first, last;                                      // 構え
        int             n = 0;
        float           time[MAX_NODES];
        const ParryKey* key[MAX_NODES];
        void Add(float t, const ParryKey& k) { time[n] = t; key[n++] = &k; }
        int  Segment(float t) const { int i = 0; while (i + 2 < n && t >= time[i + 1]) ++i; return i; }
    };

    void Build(const PoseParams& p, Nodes& out)
    {
        const int count = (int)p.parry.count;
        out.first = out.last = GuardAsKey(p.guard);
        out.first.staffTop = p.parry.keys[0].staffTop;
        out.last.staffTop  = p.parry.keys[count - 1].staffTop;
        out.Add(0.0f, out.first);
        for (int i = 0; i < count; ++i) {
            const ParryKey& k = p.parry.keys[i];
            const float end = ParryKeyEnd(p, i);
            out.Add(k.frame, k);
            if (end > k.frame) out.Add(end, k);
        }
        out.Add((float)ParryFrames(p), out.last);
    }

    // 点を順に通る曲線(単調3次エルミート)。通り過ぎて戻ることがなく、折り返す点と両端では速さが0になる
    float Slope(float h0, float d0, float h1, float d1)
    {
        if (d0 * d1 <= 0.0f) return 0.0f;
        const float a = 2.0f * h1 + h0, b = h1 + 2.0f * h0;
        return (a + b) / (a / d0 + b / d1);
    }
    template <class Value>
    float Curve(const Nodes& nodes, int i, float t, const Value& value)
    {
        const float* x  = nodes.time;
        const float  y0 = value(i), y1 = value(i + 1), h = x[i + 1] - x[i], d = (y1 - y0) / h;
        if (d == 0.0f) return y0;
        const float m0 = i > 0            ? Slope(x[i] - x[i - 1], (y0 - value(i - 1)) / (x[i] - x[i - 1]), h, d) : 0.0f;
        const float m1 = i + 2 < nodes.n  ? Slope(h, d, x[i + 2] - x[i + 1], (value(i + 2) - y1) / (x[i + 2] - x[i + 1])) : 0.0f;
        const float s  = (std::clamp)((t - x[i]) / h, 0.0f, 1.0f), r = 1.0f - s;
        return y0 * (1.0f + 2.0f * s) * r * r + m0 * h * s * r * r + y1 * s * s * (3.0f - 2.0f * s) - m1 * h * s * s * r;
    }

    void CurveKey(const Nodes& nodes, int i, float t, ParryKey& out)
    {
        float* dst = &out.frame;
        for (int f = 0; f < KEY_FLOATS; ++f) dst[f] = Curve(nodes, i, t, [&](int n) { return (&nodes.key[n]->frame)[f]; });
    }

    float Wrap(float angle, float near_) { return angle - XM_2PI * roundf((angle - near_) / XM_2PI); }
}

ParryKey GuardAsKey(const PoseParams::Guard& g)
{
    ParryKey k;
    k.rHand = g.rHand;   k.lHand = g.lHand;   k.rPole  = g.rPole;  k.lPole = g.lPole;
    k.spine = g.spine;   k.spine1 = g.spine1; k.head   = g.head;   k.hipsRot = g.hipsRot;
    k.hips  = g.hips;    k.hipsSide = g.hipsSide; k.hipsFront = g.hipsFront;
    k.lUpLeg = g.lUpLeg; k.lLeg = g.lLeg;     k.rUpLeg = g.rUpLeg; k.rLeg = g.rLeg;
    k.lFoot  = g.lFoot;  k.rFoot = g.rFoot;
    return k;
}

float ParryKeyEnd(const PoseParams& p, int key)
{
    const ParryKey& k = p.parry.keys[key];
    const float limit = key + 1 < (int)p.parry.count ? p.parry.keys[key + 1].frame - 1.0f : (float)PARRY_LONGEST - 5.0f;
    return (std::max)(k.frame, (std::min)(roundf(k.frame + k.hold), limit));
}

int ParryFrames(const PoseParams& p)
{
    return (std::min)(PARRY_LONGEST, (int)ceilf(ParryKeyEnd(p, (int)p.parry.count - 1) + p.parry.back));
}

float ParryHeld(const PoseParams& p, float elapsed)
{
    const float in = p.parry.keys[0].frame, out = ParryKeyEnd(p, (int)p.parry.count - 1), total = (float)ParryFrames(p);
    if (elapsed <= 0.0f || elapsed >= total) return 0.0f;
    if (elapsed < in)  return Smooth(elapsed / in);
    if (elapsed > out) return 1.0f - Smooth((elapsed - out) / (total - out));
    return 1.0f;
}

ParryKey SampleParry(const PoseParams& p, float elapsed)
{
    Nodes nodes;
    Build(p, nodes);
    const int i = nodes.Segment(elapsed);
    ParryKey out;
    CurveKey(nodes, i, elapsed, out);
    out.frame    = elapsed;
    out.hold     = 0.0f;
    out.staffRot = XMFLOAT3(0.0f, 0.0f, 0.0f);
    return out;
}

XMVECTOR XM_CALLCONV SampleParryStaff(FXMVECTOR start, FXMVECTOR end, const PoseParams& p, float elapsed)
{
    Nodes nodes;
    Build(p, nodes);
    // 最短で回すと頭の上を通って円を描くので、宝石の方角・真上からの傾き・軸まわりのひねりに分けてつなぐ。
    // 方角は -135°(左後ろ)〜225°(右後ろ)で表す。こうすると、左右の行き来は必ず体の前を通る
    float yaw[MAX_NODES], pitch[MAX_NODES], roll[MAX_NODES];
    for (int i = 0; i < nodes.n; ++i) {
        const XMFLOAT3& r = nodes.key[i]->staffRot;
        const XMVECTOR  q = i == 0 ? start : i == nodes.n - 1 ? end : XMQuaternionRotationRollPitchYaw(r.x, r.y, r.z);
        XMFLOAT3 d;
        XMStoreFloat3(&d, XMVector3Rotate(g_XMIdentityR1, q));
        pitch[i] = acosf((std::clamp)(d.y, -1.0f, 1.0f));
        yaw[i]   = atan2f(d.x, d.z);
        if (yaw[i] < -0.75f * XM_PI) yaw[i] += XM_2PI;
        if (i > 0 && pitch[i] < 0.03f) yaw[i] = yaw[i - 1];               // 縦のときは方角が決まらない
        const XMMATRIX left = XMMatrixRotationQuaternion(XMQuaternionMultiply(q, XMQuaternionConjugate(XMQuaternionRotationRollPitchYaw(pitch[i], yaw[i], 0.0f))));
        roll[i] = atan2f(-XMVectorGetZ(left.r[0]), XMVectorGetX(left.r[0]));
        if (i > 0) roll[i] = Wrap(roll[i], roll[i - 1]);
    }
    const int i = nodes.Segment(elapsed);
    const auto at = [&](const float (&v)[MAX_NODES]) { return Curve(nodes, i, elapsed, [&](int n) { return v[n]; }); };
    return XMQuaternionMultiply(XMQuaternionRotationRollPitchYaw(0.0f, at(roll), 0.0f), XMQuaternionRotationRollPitchYaw(at(pitch), at(yaw), 0.0f));
}

XMFLOAT3 XM_CALLCONV ToRollPitchYaw(FXMVECTOR rotation)
{
    XMFLOAT4X4 m;
    XMStoreFloat4x4(&m, XMMatrixRotationQuaternion(XMQuaternionNormalize(rotation)));
    const float x = asinf((std::clamp)(-m._32, -1.0f, 1.0f));
    if (fabsf(m._32) > 0.9999f) return XMFLOAT3(x, atan2f(-m._13, m._11), 0.0f);      // X が±90度だと Y と Z の区別が無い
    return XMFLOAT3(x, atan2f(m._31, m._33), atan2f(m._12, m._22));
}

int FindParryKey(const PoseParams& p, float elapsed)
{
    for (int i = 0; i < (int)p.parry.count; ++i) if (elapsed >= p.parry.keys[i].frame && elapsed <= ParryKeyEnd(p, i)) return i;
    return -1;
}

int InsertParryKey(PoseParams& p, const ParryKey& key)
{
    PoseParams::Parry& parry = p.parry;
    const int count = (int)parry.count, total = ParryFrames(p);
    int at = 0;
    while (at < count && parry.keys[at].frame < key.frame) ++at;
    if (at < count && parry.keys[at].frame == key.frame) { parry.keys[at] = key; return at; }
    if (count >= PoseParams::Parry::MAX_KEYS || key.frame < 1.0f || key.frame > (float)PARRY_LAST_KEY) return -1;
    for (int i = count; i > at; --i) parry.keys[i] = parry.keys[i - 1];
    parry.keys[at] = key;
    parry.count   += 1.0f;
    if (at == count) parry.back = (std::max)(1.0f, (float)total - ParryKeyEnd(p, at));      // 終わるコマは変えない
    return at;
}

bool RemoveParryKey(PoseParams& p, int key)
{
    PoseParams::Parry& parry = p.parry;
    const int count = (int)parry.count, total = ParryFrames(p);
    if (count <= 1 || key < 0 || key >= count) return false;
    for (int i = key; i + 1 < count; ++i) parry.keys[i] = parry.keys[i + 1];
    parry.keys[count - 1] = ParryKey();
    parry.count -= 1.0f;
    if (key == count - 1) parry.back = (std::clamp)((float)total - ParryKeyEnd(p, key - 1), 1.0f, 100.0f);
    return true;
}

void TidyParryArm(PoseParams& p, bool right)
{
    const float NEAR_KEYS = 6.0f;                                          // これより近いキーは、動きが急になるのでまとめる
    const PoseParams before = p;
    const float total = (float)ParryFrames(before);
    PoseParams::Parry& parry = p.parry;
    int n = 0;
    for (int i = 0; i < (int)before.parry.count; ++i) {
        const ParryKey& k = before.parry.keys[i];
        if (n > 0 && k.frame - (parry.keys[n - 1].frame + parry.keys[n - 1].hold) < NEAR_KEYS) {
            if (k.hold > parry.keys[n - 1].hold) parry.keys[n - 1] = k;    // 止めるキーを優先して残す
            continue;
        }
        parry.keys[n++] = k;
    }
    for (int i = n; i < PoseParams::Parry::MAX_KEYS; ++i) parry.keys[i] = ParryKey();
    parry.count = (float)n;
    parry.back  = (std::clamp)(total - ParryKeyEnd(p, n - 1), 1.0f, 100.0f);

    // 手は、元の動きの前後のコマと平均する
    for (int i = 0; i < n; ++i) {
        ParryKey& k = parry.keys[i];
        XMVECTOR sum = XMVectorZero();
        float weight = 0.0f;
        for (int d = -10; d <= 10; ++d) {
            const ParryKey s = SampleParry(before, (std::clamp)(k.frame + k.hold * 0.5f + d, 0.0f, total));
            const float w = expf(-d * d / 32.0f);
            sum += XMLoadFloat3(right ? &s.rHand : &s.lHand) * w;
            weight += w;
        }
        XMStoreFloat3(right ? &k.rHand : &k.lHand, sum / weight);
        // 肘の向きが腕と平行に近いと、少しの動きで肘が反対側へ飛ぶ。外と後ろへ向けておけば、腕を下げても前へ出しても安定する
        (right ? k.rPole : k.lPole) = XMFLOAT3(right ? 0.55f : -0.55f, -0.35f, -0.75f);
    }
}

void MoveParryKey(PoseParams& p, int key, int frame)
{
    const int count = (int)p.parry.count;
    const int lo = key > 0 ? (int)p.parry.keys[key - 1].frame + 1 : 1;
    const int hi = key + 1 < count ? (int)p.parry.keys[key + 1].frame - 1 : PARRY_LAST_KEY;
    p.parry.keys[key].frame = (float)(std::clamp)(frame, lo, hi);
}

// 左手を右肩まで引いて溜め、体の前を通って左へ薙ぎ払う
PoseParams::Parry::Parry()
{
    const Guard guard;
    ParryKey& k0 = keys[0];                      // 溜め
    k0 = GuardAsKey(guard);
    k0.frame = 13.0f; k0.hold = 3.0f; k0.staffTop = 1.42f;
    k0.rHand = V3(1.39f, -1.85f, 0.39f); k0.lHand = V3(0.5f, 0.05f, 0.85f);
    k0.rPole = V3(0.6f, -0.15f, -0.8f); k0.lPole = V3(-0.6f, -0.3f, 0.8f);
    k0.staffRot = V3(0.0f, 0.943f, -1.047f); k0.staffPos = V3(-0.409f, -0.188f, 0.111f);
    k0.spine = V3(0.14f, 0.04f, 0.0f); k0.head = V3(-0.14f, 0.02f, 0.0f);

    ParryKey& k1 = keys[1];                      // 途中
    k1 = GuardAsKey(guard);
    k1.frame = 28.0f; k1.hold = 0.0f; k1.staffTop = 1.42f;
    k1.rHand = V3(1.3f, -1.92f, -0.3f); k1.lHand = V3(-0.325f, -0.705f, 1.619f);
    k1.rPole = V3(0.55f, -0.1f, -0.85f); k1.lPole = V3(-0.571f, -0.536f, 0.122f);
    k1.staffRot = V3(0.0f, -1.018f, -1.253f); k1.staffPos = V3(0.114f, -0.134f, -0.21f);
    k1.spine = V3(0.199f, -0.062f, 0.0f); k1.head = V3(-0.14f, 0.173f, 0.0f);

    ParryKey& k2 = keys[2];                      // 振り切り
    k2 = GuardAsKey(guard);
    k2.frame = 42.0f; k2.hold = 8.0f; k2.staffTop = 1.42f;
    k2.rHand = V3(1.7f, -1.99f, -0.69f); k2.lHand = V3(-1.417f, -1.149f, 1.494f);
    k2.rPole = V3(0.5f, -0.1f, -0.85f); k2.lPole = V3(-0.55f, -0.7f, -0.35f);
    k2.staffRot = V3(0.0f, -2.383f, -1.396f); k2.staffPos = V3(0.478f, -0.096f, -0.433f);
    k2.spine = V3(0.24f, -0.133f, 0.0f); k2.head = V3(-0.14f, 0.28f, 0.0f);
    count = 3.0f;
}

// =================================================================
// パリィ以外の動きのキー
// =================================================================
TrackKind KindOf(int track)
{
    switch (track) {
    case TRACK_IDLE: case TRACK_RUN:                       return TrackKind::Loop;
    case TRACK_LAND: case TRACK_FINISH: case TRACK_THROW:  return TrackKind::Once;
    default:                                               return TrackKind::Hold;
    }
}

namespace {
    float TrackKeyEnd(const PoseParams::Track& track, int key)
    {
        const ParryKey& k = track.keys[key];
        const float end = roundf(k.frame + k.hold);
        return key + 1 < (int)track.count ? (std::max)(k.frame, (std::min)(end, track.keys[key + 1].frame - 1.0f)) : end;
    }
}

ParryKey SampleTrack(const PoseParams::Track& track, TrackKind kind, float length, float time)
{
    static const ParryKey zero = [] { ParryKey k; k.frame = k.staffTop = 0.0f; return k; }();
    if (track.count < 1.0f) return zero;
    const bool  loop  = kind == TrackKind::Loop;
    const float limit = kind == TrackKind::Hold ? 1e6f : length;           // これより後のキーは使わない
    Nodes nodes;
    if (!loop) nodes.Add(0.0f, zero);
    for (int lap = loop ? -1 : 0; lap <= (loop ? 1 : 0); ++lap) for (int i = 0; i < (int)track.count; ++i) {
        const ParryKey& k = track.keys[i];
        if (k.frame >= limit) break;
        float end = (std::min)(TrackKeyEnd(track, i), limit - 1.0f);
        if (loop) end = (std::min)(end, track.keys[0].frame + length - 1.0f);
        if (k.frame + lap * length > (nodes.n ? nodes.time[nodes.n - 1] : -1e9f)) nodes.Add(k.frame + lap * length, k);
        if (end > k.frame) nodes.Add(end + lap * length, k);
    }
    if (kind == TrackKind::Once) nodes.Add(length, zero);
    if (nodes.n < 2) return zero;
    ParryKey out;
    CurveKey(nodes, nodes.Segment(time), time, out);
    out.hold = 0.0f;
    return out;
}

int FindTrackKey(const PoseParams::Track& track, TrackKind kind, float length, float time)
{
    int   found = -1;
    float nearest = 0.76f;                                                 // 再生の速さが1倍でないと、コマの間に来ることがある
    for (int i = 0; i < (int)track.count; ++i) {
        const float a = track.keys[i].frame, b = TrackKeyEnd(track, i);
        float d = (std::max)(0.0f, (std::max)(a - time, time - b));
        if (kind == TrackKind::Loop) d = (std::min)(d, fabsf(a + length - time));
        if (d < nearest) { nearest = d; found = i; }
    }
    return found;
}

int InsertTrackKey(PoseParams::Track& track, const ParryKey& key)
{
    const int count = (int)track.count;
    int at = 0;
    while (at < count && track.keys[at].frame < key.frame) ++at;
    if (at < count && track.keys[at].frame == key.frame) { track.keys[at] = key; return at; }
    if (count >= PoseParams::Parry::MAX_KEYS || key.frame < 0.0f || key.frame > (float)TRACK_LAST_KEY) return -1;
    for (int i = count; i > at; --i) track.keys[i] = track.keys[i - 1];
    track.keys[at] = key;
    track.count += 1.0f;
    return at;
}

bool RemoveTrackKey(PoseParams::Track& track, int key)
{
    const int count = (int)track.count;
    if (key < 0 || key >= count) return false;
    for (int i = key; i + 1 < count; ++i) track.keys[i] = track.keys[i + 1];
    track.keys[count - 1] = ParryKey();
    track.count -= 1.0f;
    return true;
}

void MoveTrackKey(PoseParams::Track& track, int key, int frame, int first, int last)
{
    const int lo = key > 0 ? (std::max)(first, (int)track.keys[key - 1].frame + 1) : first;
    const int hi = key + 1 < (int)track.count ? (std::min)(last, (int)track.keys[key + 1].frame - 1) : last;
    if (lo <= hi) track.keys[key].frame = (float)(std::clamp)(frame, lo, hi);
}

void TidyTrackArm(PoseParams::Track& track, TrackKind kind, float length, bool right)
{
    const PoseParams::Track before = track;
    for (int i = 1; i < (int)track.count;) {                               // 近すぎるキーは、止める長さが長いほうを残す
        if (track.keys[i].frame - (track.keys[i - 1].frame + track.keys[i - 1].hold) >= 6.0f) { ++i; continue; }
        RemoveTrackKey(track, track.keys[i].hold > track.keys[i - 1].hold ? i - 1 : i);
    }
    for (int i = 0; i < (int)track.count; ++i) {
        ParryKey& k = track.keys[i];
        XMVECTOR hand = XMVectorZero(), pole = XMVectorZero(), arm = XMVectorZero();
        float weight = 0.0f;
        for (int d = -10; d <= 10; ++d) {
            float t = k.frame + k.hold * 0.5f + d;
            if (kind == TrackKind::Loop)      t = fmodf(t + length * 2.0f, length);
            else if (kind == TrackKind::Once) t = (std::clamp)(t, 0.0f, length);
            else                              t = (std::max)(t, 0.0f);
            const ParryKey s = SampleTrack(before, kind, length, t);
            const float w = expf(-d * d / 32.0f);
            hand += XMLoadFloat3(right ? &s.rHand : &s.lHand) * w;
            pole += XMLoadFloat3(right ? &s.rPole : &s.lPole) * w;
            arm  += XMLoadFloat3(&s.lArm) * w;
            weight += w;
        }
        XMStoreFloat3(right ? &k.rHand : &k.lHand, hand / weight);
        XMStoreFloat3(right ? &k.rPole : &k.lPole, pole / weight);
        if (!right) XMStoreFloat3(&k.lArm, arm / weight);
    }
}
