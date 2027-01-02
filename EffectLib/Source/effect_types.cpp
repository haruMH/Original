#include "fx/effect_types.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace fx {

namespace {
    // 決定的な擬似乱数(0〜1)。同じシードなら必ず同じ値になる
    float Rnd(unsigned s, unsigned k)
    {
        unsigned x = s * 747796405u + k * 2891336453u;
        x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
        x = (x >> 22u) ^ x;
        return (float)(x & 0xFFFFFFu) / (float)0x1000000;
    }

    float Lerp(float a, float b, float t) { return a + (b - a) * t; }

    float ApplyEase(const CurveKey& k, float t)
    {
        switch (k.ease) {
        case Ease::In:  return powf(t, k.power);
        case Ease::Out: return 1.0f - powf(1.0f - t, k.power);
        default:        return t;
        }
    }

    const unsigned RND_PER_PARTICLE = 5;   // 1粒が使う乱数の数

    // 寿命と発生位置の乱数は別の系列から取る(上の並びを変えると、既存エフェクトの散り方が変わるため)
    const unsigned RND_EXTRA_SEED = 0x5bd1e995u;
    const unsigned RND_EXTRA      = 4;

    // 発生位置のずれを返す。Ring のときは外向きの向きも dir に入れる
    XMFLOAT3 EmitOffset(const Emit& e, const XMFLOAT3& playDir, int index, int count, unsigned rs, unsigned k, XMVECTOR& dir)
    {
        XMFLOAT3 o(playDir.x * e.dirOffset, playDir.y * e.dirOffset, playDir.z * e.dirOffset);
        if (e.shape == Shape::Box) {
            o.x += (Rnd(rs, k + 0) * 2.0f - 1.0f) * e.radius.max;
            o.z += (Rnd(rs, k + 1) * 2.0f - 1.0f) * e.radius.max;
        } else if (e.shape == Shape::Ring) {
            const float angle = XM_2PI * (float)index / (float)count + (Rnd(rs, k + 0) * 2.0f - 1.0f) * e.angleRandom;
            const float r     = Lerp(e.radius.min, e.radius.max, Rnd(rs, k + 1));
            dir  = XMVectorSet(cosf(angle), 0.0f, sinf(angle), 0.0f);
            o.x += cosf(angle) * r;
            o.z += sinf(angle) * r;
        }
        return o;
    }
}

float Curve::Eval(float t) const
{
    if (count <= 0) return 0.0f;
    if (t <= keys[0].time) return keys[0].value;
    for (int i = 1; i < count; ++i) {
        const CurveKey& a = keys[i - 1];
        const CurveKey& b = keys[i];
        if (t > b.time) continue;
        float span = b.time - a.time;
        if (span <= 0.0f) return b.value;
        return Lerp(a.value, b.value, ApplyEase(b, (t - a.time) / span));
    }
    return keys[count - 1].value;
}

int BuildInstances(const LayerDef& layer, int layerIndex, const PlayParams& play,
                   unsigned seed, float time, Instance* out, int maxOut)
{
    if (!layer.visible || play.level < layer.minLevel) return 0;

    const float age  = time - layer.delay;
    const float baseLife = layer.life.Eval(play.power, play.level);
    if (age < 0.0f || baseLife <= 0.0f) return 0;

    const int   particles = (std::min)((int)floorf(layer.count.Eval(play.power, play.level) + 1e-4f), MAX_PARTICLES);
    const float sizeStart = layer.sizeStart.Eval(play.power, play.level);
    const float sizeEnd   = layer.sizeEnd.Eval(play.power, play.level);
    const float speed     = layer.motion.speed.Eval(play.power, play.level);
    const int   trails    = (std::max)(1, (std::min)(layer.trail.count, MAX_TRAIL));
    const unsigned rs     = seed + 1u + (unsigned)layerIndex * 7919u;

    int written = 0;
    for (int i = 0; i < particles; ++i) {
        const unsigned k  = (unsigned)i * RND_PER_PARTICLE;
        const unsigned kx = (unsigned)i * RND_EXTRA;
        const unsigned rx = rs ^ RND_EXTRA_SEED;
        const Motion&  m  = layer.motion;

        const float life = baseLife * Lerp(layer.lifeRandom.min, layer.lifeRandom.max, Rnd(rx, kx + 2));
        if (life <= 0.0f) continue;

        XMVECTOR v = XMVectorSet(Rnd(rs, k + 0) * 2.0f - 1.0f, Rnd(rs, k + 1) * 2.0f - 1.0f, Rnd(rs, k + 2) * 2.0f - 1.0f, 0.0f);
        const XMFLOAT3 offset = EmitOffset(layer.emit, play.dir, i, particles, rx, kx, v);
        XMFLOAT3 vel(0.0f, 0.0f, 0.0f);
        if (speed != 0.0f) {
            if (m.flat) v = XMVectorSetY(v, 0.0f);
            v = XMVectorAdd(v, XMVectorSet(play.dir.x * m.dirBias, play.dir.y * m.dirBias, play.dir.z * m.dirBias, 0.0f));
            v = XMVectorAdd(v, XMVectorSet(0.0f, m.upBias, 0.0f, 0.0f));
            if (m.normalize) v = XMVector3Normalize(v);
            v = XMVectorScale(v, speed * Lerp(m.speedRandom.min, m.speedRandom.max, Rnd(rs, k + 3)));
            XMStoreFloat3(&vel, v);
        }
        const float sizeMul = Lerp(layer.sizeRandom.min, layer.sizeRandom.max, Rnd(rs, k + 4));

        for (int n = 0; n < trails; ++n) {
            const float a = age - layer.trail.interval * (float)n;
            if (a < 0.0f) break;                 // これより後ろの尾はまだ出ていない
            const float t = a / life;
            if (t >= 1.0f) continue;

            float alpha = (layer.alphaCurve.count > 0 ? layer.alphaCurve.Eval(t) : 1.0f)
                        * layer.color[3] * layer.trail.alpha[n];
            float grow  = layer.sizeCurve.count > 0 ? layer.sizeCurve.Eval(t) : t;
            float size  = Lerp(sizeStart, sizeEnd, grow) * sizeMul * layer.trail.size[n];
            if (alpha <= 0.001f || size <= 0.001f) continue;
            if (written >= maxOut) return written;

            const float moved  = m.damping > 1e-4f ? (1.0f - expf(-m.damping * a)) / m.damping : a;
            const float travel = moved * (1.0f - m.drag * t);
            Instance& o = out[written++];
            o.center.x = play.pos.x + offset.x + vel.x * travel;
            o.center.y = play.pos.y + offset.y + vel.y * travel - 0.5f * m.gravity * a * a + m.rise * a + size * layer.lift;
            o.center.z = play.pos.z + offset.z + vel.z * travel;
            o.size     = size;
            o.color    = XMFLOAT4(play.color.x * layer.color[0], play.color.y * layer.color[1],
                                  play.color.z * layer.color[2], alpha);
            o.progress = t;
            o.power    = play.power;
            o.level    = (float)play.level;
            o.seed     = (float)seed;
        }
    }
    return written;
}

float Duration(const EffectDef& def, float power, int level)
{
    float end = 0.0f;
    for (const LayerDef& layer : def.layers) {
        if (level < layer.minLevel) continue;
        const int trails = (std::max)(1, (std::min)(layer.trail.count, MAX_TRAIL));
        end = (std::max)(end, layer.delay + layer.life.Eval(power, level) * layer.lifeRandom.max + layer.trail.interval * (float)(trails - 1));
    }
    return end;
}

} // namespace fx
