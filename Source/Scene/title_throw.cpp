#include "title_throw.h"
#include "title_stage_fx.h"
#include "splash_system.h"
#include "manager.h"
#include "enemy.h"
#include "wall.h"
#include "beach.h"
#include "renderer.h"
#include "loading_scene.h"
#include "player.h"
#include <cmath>
#include <algorithm>

using namespace DirectX;

namespace {
    const float DT           = 1.0f / 60.0f;
    const float GRAVITY      = 14.0f;
    const float WATER_Y      = -0.985f;   // 水面の高さ(beach.cpp と同じ)

    // 決定からの時間割
    const float CHARGE_TIME  = 0.9f;      // 溜め
    const float FLY_TIME     = 0.55f;     // 発射〜着弾
    const int   HITSTOP_FRAMES = 6;       // 着弾の瞬間に止める
    const float AFTER_TIME   = 0.85f;     // 着弾後、ワイプを始めるまで
    const float WIPE_TIME    = 2.0f;      // 星形ワイプの長さ(秒)。小さいほど速い。星の広がり・回転・きらめき・層のずれ全部がこの秒数に合わせて伸び縮みする
    const float RESET_TIME   = 0.8f;      // 群れと掴んだ敵が戻ってくるまで
    const float LEAVE_X      = 0.73f;     // ワイプの中心 = ロゴの星の中心(画面の割合)
    const float LEAVE_Y      = 0.34f;

    const int   HORDE_N      = 8;
    const int   BODIES       = HORDE_N + 1;   // 0=掴んだ敵, 1〜=群れ
    const int   BIT_N        = 320;           // 光の粒・水しぶきの数

    unsigned s_Seed = 20240611u;
    float Rand01()
    {
        s_Seed = s_Seed * 1664525u + 1013904223u;
        return (float)((s_Seed >> 8) & 0xffff) / 65535.0f;
    }
    float RandS() { return Rand01() * 2.0f - 1.0f; }

    XMFLOAT3 Lerp3(const XMFLOAT3& a, const XMFLOAT3& b, float t)
    {
        return XMFLOAT3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
    }

    // ---------------------------------------------------------------
    // 群れの敵: 本編の敵の見た目だけを使う。普段はその場で跳ねるだけ。
    // 着弾後は TitleThrow が位置・回転・光を直接動かす
    // ---------------------------------------------------------------
    float EaseOutBack(float u)
    {
        const float c = 1.70158f, v = u - 1.0f;
        return 1.0f + (c + 1.0f) * v * v * v + c * v * v;
    }
    const float POP_TIME = 0.4f;          // 戻ってきたときのぽんと出る時間

    class TitleHordeEnemy : public Enemy
    {
    public:
        void Setup(const XMFLOAT3& pos, float scale, float yaw, float phase)
        {
            m_Base = pos;
            m_BaseScale = scale;
            m_BaseYaw = yaw;
            m_Phase = phase;
            SetPosition(pos);
            SetScale(XMFLOAT3(scale, scale, scale));
            SetRotation(XMFLOAT3(0.0f, yaw, 0.0f));
        }
        void Update() override
        {
            if (m_Driven) return;
            m_Time += DT;
            if (m_PopT < POP_TIME) {
                m_PopT += DT;
                const float s = (m_PopT < 0.0f) ? 0.001f : m_BaseScale * EaseOutBack((std::min)(1.0f, m_PopT / POP_TIME));
                SetScale(XMFLOAT3(s, s, s));
            }
            m_Position.y = m_Base.y + 0.18f * fabsf(sinf(m_Time * 3.0f + m_Phase));   // その場で小さく跳ねる
        }
        // 吹き飛んだあと、元の位置にぽんと戻る（delay 秒後）
        void Respawn(float delay)
        {
            m_Driven = false;
            m_Glow = 0.0f;
            m_PopT = -delay;
            SetPosition(m_Base);
            SetRotation(XMFLOAT3(0.0f, m_BaseYaw, 0.0f));
            SetScale(XMFLOAT3(0.001f, 0.001f, 0.001f));
        }
        void SetDriven(bool d) { m_Driven = d; }
        void SetGlow(float g) { m_Glow = g; }
        XMFLOAT3 GetBodyRotation() const { return m_Rotation; }
        XMFLOAT3 GetBasePos() const { return m_Base; }
        float GetBaseScale() const { return m_BaseScale; }
        XMFLOAT3 GetEmissive() const override
        {
            if (m_Glow <= 0.0f) return Enemy::GetEmissive();
            const float g = m_Glow;
            return XMFLOAT3(0.05f * g + 0.25f * g * g, 0.7f * g + 0.3f * g * g, 0.85f * g + 0.35f * g * g);   // 魔力の水色
        }
    private:
        XMFLOAT3 m_Base{};
        float m_BaseScale = 1.0f;
        float m_BaseYaw = 0.0f;
        float m_Phase = 0.0f;
        float m_Time = 0.0f;
        float m_Glow = 0.0f;
        float m_PopT = POP_TIME;
        bool  m_Driven = false;
    };

    // ---------------------------------------------------------------
    // 掴まれた敵: 杖の先の目標点へバネ(フックの法則+減衰)で引かれて揺れる
    // ---------------------------------------------------------------
    class TitleGrabbedEnemy : public Enemy
    {
    public:
        void Setup(const XMFLOAT3& anchor)
        {
            m_Anchor = anchor;
            SetPosition(XMFLOAT3(anchor.x, anchor.y - 0.5f, anchor.z));
            SetScale(XMFLOAT3(0.32f, 0.32f, 0.32f));
            SetEnemyState(EnemyState::GRABBED);   // 「掴める敵」マーカーの対象から外す
        }
        void SetDriven(bool d) { m_Driven = d; }
        void SetCharge(float c) { m_Charge = c; }   // 0〜1。溜めで光と震えが強まる
        void SetBoost(float b) { m_Boost = b; }     // 着弾後の追加の光
        XMFLOAT3 GetAnchor() const { return m_Anchor; }
        // 投げたあと、杖の先にぽんと戻る（delay 秒後）
        void Respawn(float delay)
        {
            m_Driven = false;
            m_Vel = XMFLOAT3(0.0f, 0.0f, 0.0f);
            m_Charge = 0.0f;
            m_Boost = 0.0f;
            m_PopT = -delay;
            m_Rotation = XMFLOAT3(0.0f, 0.0f, 0.0f);
            SetPosition(XMFLOAT3(m_Anchor.x, m_Anchor.y - 0.5f, m_Anchor.z));
            SetScale(XMFLOAT3(0.001f, 0.001f, 0.001f));
        }
        void Update() override
        {
            if (m_Driven) return;
            const float STIFFNESS = 38.0f, DAMPING = 2.2f;
            m_Time += DT;
            if (m_PopT < POP_TIME) {
                m_PopT += DT;
                const float s = (m_PopT < 0.0f) ? 0.001f : 0.32f * EaseOutBack((std::min)(1.0f, m_PopT / POP_TIME));
                SetScale(XMFLOAT3(s, s, s));
            }
            const XMFLOAT3 goal(m_Anchor.x + 0.12f * sinf(m_Time * 1.7f) + 0.14f * m_Charge * m_Charge * sinf(m_Time * 83.0f),
                                m_Anchor.y + 0.10f * sinf(m_Time * 2.9f) + 0.14f * m_Charge * m_Charge * cosf(m_Time * 97.0f),
                                m_Anchor.z);
            m_Vel.x += ((goal.x - m_Position.x) * STIFFNESS - m_Vel.x * DAMPING) * DT;
            m_Vel.y += ((goal.y - m_Position.y) * STIFFNESS - m_Vel.y * DAMPING) * DT;
            m_Vel.z += ((goal.z - m_Position.z) * STIFFNESS - m_Vel.z * DAMPING) * DT;
            m_Position.x += m_Vel.x * DT;
            m_Position.y += m_Vel.y * DT;
            m_Position.z += m_Vel.z * DT;
            m_Rotation.x = m_Vel.y * 0.35f;
            m_Rotation.y += 0.02f + 0.55f * m_Charge * m_Charge;
            m_Rotation.z = -m_Vel.x * 0.35f;
        }
        XMFLOAT3 GetEmissive() const override
        {
            const float k = (0.8f + 0.2f * sinf(m_Time * 6.0f)) * (1.0f + 2.6f * m_Charge) * (1.0f + 0.35f * m_Charge * sinf(m_Time * 38.0f)) + m_Boost;   // 溜まるほど明滅
            return XMFLOAT3(0.1f * k, 0.9f * k, 1.0f * k);   // 水色の魔力の光
        }
    private:
        XMFLOAT3 m_Anchor{};
        XMFLOAT3 m_Vel{};
        float m_Time = 0.0f;
        float m_Charge = 0.0f;
        float m_Boost = 0.0f;
        float m_PopT = POP_TIME;
        bool  m_Driven = false;
    };

    // ---------------------------------------------------------------
    // 光の粒(魔力の尾・水しぶき・火花に共通)。普段は地面の下に隠す
    // ---------------------------------------------------------------
    class TitleBit : public Wall
    {
    public:
        void Init() override
        {
            Wall::Init();
            m_RenderComponent.outline = false;
        }
        void Spawn(const XMFLOAT3& pos, const XMFLOAT3& vel, float size, float life,
                   const XMFLOAT3& color, float gravity, float drag, bool waterKill)
        {
            m_Vel = vel; m_Size = size; m_Life = m_MaxLife = life;
            m_Color = color; m_Gravity = gravity; m_Drag = drag; m_WaterKill = waterKill;
            m_Active = true;
            SetPosition(pos);
            SetScale(XMFLOAT3(size, size, size));
            SetEmissive(color);
        }
        void Hide()
        {
            m_Active = false;
            SetPosition(XMFLOAT3(0.0f, -50.0f, 0.0f));
        }
        void Tick()
        {
            if (!m_Active) return;
            m_Life -= DT;
            if (m_Life <= 0.0f) { Hide(); return; }
            m_Vel.y -= m_Gravity * DT;
            m_Vel.x *= m_Drag; m_Vel.y *= m_Drag; m_Vel.z *= m_Drag;
            m_Position.x += m_Vel.x * DT;
            m_Position.y += m_Vel.y * DT;
            m_Position.z += m_Vel.z * DT;
            if (m_WaterKill && m_Vel.y < 0.0f && m_Position.y < WATER_Y) { Hide(); return; }
            const float k = m_Life / m_MaxLife;
            const float s = m_Size * (0.25f + 0.75f * k);
            SetScale(XMFLOAT3(s, s, s));
            const float e = 0.4f + 0.9f * k;
            SetEmissive(XMFLOAT3(m_Color.x * e, m_Color.y * e, m_Color.z * e));
        }
    private:
        XMFLOAT3 m_Vel{};
        XMFLOAT3 m_Color{};
        float m_Size = 0.1f, m_Life = 0.0f, m_MaxLife = 1.0f, m_Gravity = 0.0f, m_Drag = 1.0f;
        bool  m_WaterKill = false;
        bool  m_Active = false;
    };

    // ---------------------------------------------------------------
    // 衝突する球(掴んだ敵と群れ)
    // ---------------------------------------------------------------
    struct Body {
        TitleHordeEnemy* horde = nullptr;   // 掴んだ敵(0番)は nullptr
        XMFLOAT3 p{}, v{}, w{}, rot{};      // 位置・速度・角速度・向き
        float baseScale = 1.0f;
        float r = 0.5f;                     // 衝突半径
        float m = 1.0f;                     // 質量
        float glow = 0.0f;
        float sink = 0.0f;                  // 海に沈み始めてからの秒数
        bool  inSea = false;
        bool  gone = false;
    };

    enum class Phase { IDLE, CHARGE, FLY, HITSTOP, AFTER, RESET };

    TitleGrabbedEnemy* s_Grabbed = nullptr;
    TitleHordeEnemy*   s_Horde[HORDE_N] = {};
    TitleBit*          s_Bits[BIT_N] = {};
    int                s_BitNext = 0;
    Body               s_Body[BODIES];

    Phase    s_Phase = Phase::IDLE;
    void   (*s_Action)() = nullptr;
    LoadingScene* s_Preload = nullptr;   // 決定した瞬間から裏で次の場面の素材を読んでおく
    const size_t  PRELOAD_UPLOADS_PER_FRAME = 3;   // 演出中のカクつきを避けるため1フレームの転送数を絞る
    float    s_T = 0.0f;          // 決定からの時間
    float    s_PhaseT = 0.0f;     // 現在の段階の経過時間
    int      s_HitStop = 0;
    float    s_Shake = 0.0f;      // カメラの揺れ(0〜1)
    float    s_Since = 0.0f;      // 着弾からの時間
    XMFLOAT3 s_P0{}, s_P1{}, s_P2{}, s_P3{};
    XMFLOAT3 s_Pos{}, s_Dir{0.0f, 0.0f, 1.0f};   // 飛んでいる敵の位置と向き
    XMFLOAT3 s_Impact{};
    XMFLOAT3 s_Cam[2];            // 滑らかに追うカメラ(eye, target)
    bool     s_CamInit = false;
    bool     s_Leaving = false;   // メニューで決定して星形ワイプ中
    float    s_LeaveT = 0.0f;
    XMFLOAT3 s_Witch{};           // 魔女の足元（クリック判定用）
    float    s_ImpactX = 0.5f, s_ImpactY = 0.5f;   // 着弾点の画面上の位置(0〜1)

    // 光の粒を1つ出す(古いものから上書きする)
    void Bit(const XMFLOAT3& p, const XMFLOAT3& v, float size, float life, const XMFLOAT3& col,
             float gravity = 0.0f, float drag = 1.0f, bool waterKill = false)
    {
        TitleBit* b = s_Bits[s_BitNext];
        s_BitNext = (s_BitNext + 1) % BIT_N;
        if (b) b->Spawn(p, v, size, life, col, gravity, drag, waterKill);
    }

    const XMFLOAT3 COL_MAGIC (0.25f, 1.2f, 1.5f);
    const XMFLOAT3 COL_WATER (0.9f, 1.3f, 1.4f);
    const XMFLOAT3 COL_SPARK (1.6f, 1.6f, 1.4f);

    // 着水: 専用の水しぶき演出(水柱・王冠・しずく・霧・波紋)を出す。重いほど大きく
    void Splash(float x, float z, float mass)
    {
        const float power = std::clamp(0.7f + 1.5f * mass, 0.8f, 2.2f);
        SplashSystem::Spawn(x, z, power);
        s_Shake = (std::max)(s_Shake, 0.10f * power);
    }

    XMFLOAT3 Bezier(float u)
    {
        const float v = 1.0f - u;
        const float b0 = v * v * v, b1 = 3.0f * v * v * u, b2 = 3.0f * v * u * u, b3 = u * u * u;
        return XMFLOAT3(b0 * s_P0.x + b1 * s_P1.x + b2 * s_P2.x + b3 * s_P3.x,
                        b0 * s_P0.y + b1 * s_P1.y + b2 * s_P2.y + b3 * s_P3.y,
                        b0 * s_P0.z + b1 * s_P1.z + b2 * s_P2.z + b3 * s_P3.z);
    }

    // 3D位置を画面の割合(0〜1)にする。カメラの後ろなら中央
    void Project(const XMFLOAT3& p, float& nx, float& ny)
    {
        nx = 0.5f; ny = 0.5f;
        const XMMATRIX vp = Renderer::GetViewMatrix() * Renderer::GetProjectionMatrix();
        const XMVECTOR h = XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1.0f), vp);
        const float w = XMVectorGetW(h);
        if (w <= 0.001f) return;
        nx = std::clamp(XMVectorGetX(h) / w * 0.5f + 0.5f, 0.0f, 1.0f);
        ny = std::clamp(-XMVectorGetY(h) / w * 0.5f + 0.5f, 0.0f, 1.0f);
    }

    void TickBits()
    {
        for (TitleBit* b : s_Bits) if (b) b->Tick();
    }

    void UpdateObjects()
    {
        if (s_Grabbed) s_Grabbed->Update();
        for (TitleHordeEnemy* h : s_Horde) if (h) h->Update();
    }

    // 体の見た目を物理の結果に合わせる
    void ApplyBody(int i)
    {
        Body& b = s_Body[i];
        const float k = (std::max)(0.0f, 1.0f - b.sink / 0.5f);   // 沈みながら小さくなる
        const float s = b.baseScale * k;
        if (b.gone) return;
        if (i == 0) {
            s_Grabbed->SetPosition(b.p);
            s_Grabbed->SetRotation(b.rot);
            s_Grabbed->SetScale(XMFLOAT3(s, s, s));
            s_Grabbed->SetBoost(b.glow * 1.5f);
        } else {
            b.horde->SetPosition(b.p);
            b.horde->SetRotation(b.rot);
            b.horde->SetScale(XMFLOAT3(s, s, s));
            b.horde->SetGlow(b.glow);
        }
    }

    // 球どうしの衝突(運動量保存+反発係数)と、砂浜・海との接触
    void StepBodies(float dt)
    {
        const int SUB = 2;
        const float h = dt / (float)SUB;
        const float RESTITUTION = 0.85f;
        for (int step = 0; step < SUB; ++step) {
            for (Body& b : s_Body) {
                if (b.gone) continue;
                if (b.inSea) {
                    // 水の抵抗でゆっくり沈む
                    b.v.x *= 1.0f - 4.0f * h; b.v.z *= 1.0f - 4.0f * h;
                    b.v.y = b.v.y * (1.0f - 5.0f * h) - 1.5f * h;
                    b.sink += h;
                    if (b.sink >= 0.5f) { b.gone = true; b.p.y = -50.0f; }
                } else {
                    b.v.y -= GRAVITY * h;
                }
                b.p.x += b.v.x * h; b.p.y += b.v.y * h; b.p.z += b.v.z * h;
                b.rot.x += b.w.x * h; b.rot.y += b.w.y * h; b.rot.z += b.w.z * h;
                if (b.inSea) continue;

                if (b.p.z < Beach::ShoreZ(b.p.x)) {
                    // 砂浜: 弾んで滑る
                    const float gy = Beach::GroundY(b.p.x, b.p.z) + b.r * 0.8f;
                    if (b.p.y < gy) {
                        b.p.y = gy;
                        if (b.v.y < 0.0f) { b.v.y = -b.v.y * 0.35f; if (b.v.y < 1.0f) b.v.y = 0.0f; }
                        b.v.x *= 0.995f; b.v.z *= 0.995f;
                        b.w.x *= 0.98f; b.w.y *= 0.98f; b.w.z *= 0.98f;
                    }
                } else if (b.p.y - b.r * 0.5f < Beach::WaterHeight(b.p.x, b.p.z)) {
                    // 海: 着水
                    b.inSea = true;
                    b.glow = (std::max)(b.glow, 0.5f);
                    Splash(b.p.x, b.p.z, b.m);
                }
            }

            for (int i = 0; i < BODIES; ++i) {
                for (int j = i + 1; j < BODIES; ++j) {
                    Body& a = s_Body[i];
                    Body& c = s_Body[j];
                    if (a.gone || c.gone || a.inSea || c.inSea) continue;
                    XMFLOAT3 d(c.p.x - a.p.x, c.p.y - a.p.y, c.p.z - a.p.z);
                    float dist = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
                    const float minDist = a.r + c.r;
                    if (dist >= minDist) continue;
                    if (dist < 1e-4f) { d = XMFLOAT3(0.0f, 1.0f, 0.0f); dist = 1.0f; }
                    const XMFLOAT3 n(d.x / dist, d.y / dist, d.z / dist);
                    // めり込みを質量の逆比で押し戻す
                    const float invA = 1.0f / a.m, invC = 1.0f / c.m;
                    const float push = (minDist - dist) / (invA + invC);
                    a.p.x -= n.x * push * invA; a.p.y -= n.y * push * invA; a.p.z -= n.z * push * invA;
                    c.p.x += n.x * push * invC; c.p.y += n.y * push * invC; c.p.z += n.z * push * invC;
                    // 近づいているときだけ撃力を与える（運動量保存）
                    const float vn = (a.v.x - c.v.x) * n.x + (a.v.y - c.v.y) * n.y + (a.v.z - c.v.z) * n.z;
                    if (vn <= 0.0f) continue;
                    const float J = (1.0f + RESTITUTION) * vn / (invA + invC);
                    a.v.x -= J * invA * n.x; a.v.y -= J * invA * n.y; a.v.z -= J * invA * n.z;
                    c.v.x += J * invC * n.x; c.v.y += J * invC * n.y; c.v.z += J * invC * n.z;
                    a.w.y += RandS() * 3.0f; c.w.y += RandS() * 3.0f;
                    a.glow = 1.0f; c.glow = 1.0f;   // 魔力が伝わって光る
                    // 衝突点の火花
                    const XMFLOAT3 hit(a.p.x + n.x * a.r, a.p.y + n.y * a.r, a.p.z + n.z * a.r);
                    for (int k = 0; k < 3; ++k) {
                        Bit(hit, XMFLOAT3(RandS() * 4.0f, 1.0f + 3.0f * Rand01(), RandS() * 4.0f), 0.12f, 0.3f, COL_SPARK, 8.0f);
                    }
                }
            }
        }
        for (int i = 0; i < BODIES; ++i) {
            if (s_Body[i].glow > 0.0f && !s_Body[i].inSea) s_Body[i].glow = (std::max)(0.35f, s_Body[i].glow - dt * 0.8f);
            ApplyBody(i);
        }
    }

    // 着弾: 群れを吹き飛ばして物理に切り替える
    void DoImpact()
    {
        s_Impact = s_Pos;
        s_Phase = Phase::HITSTOP;
        s_HitStop = HITSTOP_FRAMES;
        s_Since = 0.0f;
        s_PhaseT = 0.0f;
        s_Shake = 1.0f;

        Body& g = s_Body[0];
        g = Body();
        g.p = s_Pos;
        const float hl = sqrtf(s_Dir.x * s_Dir.x + s_Dir.z * s_Dir.z);
        g.v = XMFLOAT3(s_Dir.x / hl * 11.0f, 4.5f, s_Dir.z / hl * 11.0f);   // 勢いは落とさず前へ抜ける
        g.w = XMFLOAT3(5.0f, 7.0f, 3.0f);
        g.rot = XMFLOAT3(0.0f, 0.0f, 0.0f);
        g.baseScale = 0.82f;
        g.r = 0.52f;
        g.m = 1.6f;               // 魔力をまとって重い
        g.glow = 1.0f;
        s_Grabbed->SetDriven(true);

        for (int i = 0; i < HORDE_N; ++i) {
            Body& b = s_Body[i + 1];
            b = Body();
            TitleHordeEnemy* e = s_Horde[i];
            b.horde = e;
            b.p = e->GetPosition();
            b.rot = e->GetBodyRotation();
            const float bs = e->GetBaseScale();
            b.baseScale = bs;
            b.r = bs * 0.62f;
            b.m = bs * bs * bs;
            // 着弾点からの衝撃。近いほど強く、必ず沖(+z)へ向かう
            const float dx = b.p.x - s_Impact.x, dz = b.p.z - s_Impact.z;
            const float dist = sqrtf(dx * dx + dz * dz);
            const float k = std::clamp(1.0f - dist / 4.5f, 0.15f, 1.0f);
            float ox = dx * 0.8f, oz = dz * 0.5f + 1.0f;
            const float ol = sqrtf(ox * ox + oz * oz);
            ox /= ol; oz /= ol;
            const float speed = 8.0f + 5.0f * k;
            b.v = XMFLOAT3(ox * speed, 8.0f + 4.0f * k, oz * speed);
            b.w = XMFLOAT3(RandS() * 10.0f, RandS() * 10.0f, RandS() * 10.0f);
            b.glow = 1.0f;
            e->SetDriven(true);
        }

        // 火花の放射
        for (int i = 0; i < 44; ++i) {
            const float a = XM_2PI * Rand01();
            const float e = RandS() * 0.8f;
            const float sp = 5.0f + 8.0f * Rand01();
            Bit(s_Impact, XMFLOAT3(cosf(a) * cosf(e) * sp, sinf(e) * sp + 3.0f, sinf(a) * cosf(e) * sp),
                0.12f + 0.16f * Rand01(), 0.45f + 0.25f * Rand01(), (i % 2) ? COL_SPARK : COL_MAGIC, 7.0f, 0.985f);
        }
        Project(s_Impact, s_ImpactX, s_ImpactY);
        TitleStageFx::Impact(s_ImpactX, s_ImpactY);
    }

    // 星形ワイプが終わった（またはスキップされた）: 行き先の処理を呼ぶ
    void FinishLeave()
    {
        if (s_Preload) {                    // 残りを待って渡し切る（画面は星で覆われている）
            s_Preload->FlushBackground();
            delete s_Preload;
            s_Preload = nullptr;
        }
        if (s_Action) {
            void (*a)() = s_Action;
            s_Action = nullptr;
            TitleStageFx::SetWipe(1.0f, LEAVE_X, LEAVE_Y);
            a();
        }
    }

    // 戻ってくる位置にぽんと光の粒を散らす
    void PopBurst(const XMFLOAT3& c)
    {
        for (int k = 0; k < 8; ++k) {
            const float a = XM_2PI * (float)k / 8.0f;
            Bit(c, XMFLOAT3(cosf(a) * 2.5f, 2.0f + 2.0f * Rand01(), sinf(a) * 2.5f), 0.10f, 0.35f, COL_MAGIC, 6.0f);
        }
    }

    // みんな海に沈んだら、群れと掴んだ敵を戻す
    void BeginReset()
    {
        s_Phase = Phase::RESET;
        s_PhaseT = 0.0f;
        for (int i = 0; i < HORDE_N; ++i) s_Horde[i]->Respawn(0.06f * (float)i);
        s_Grabbed->Respawn(0.35f);
        TitleStageFx::SetRush(0.0f);
        TitleStageFx::SetVignette(0.0f);
    }
}

// =================================================================
// 構築
// =================================================================
void TitleThrow::Build(const XMFLOAT3& anchor, const XMFLOAT3& witchPos)
{
    s_Phase = Phase::IDLE;
    s_Leaving = false;
    s_LeaveT = 0.0f;
    s_Witch = witchPos;
    SplashSystem::Init();
    SplashSystem::Clear();
    s_Action = nullptr;
    delete s_Preload;
    s_Preload = nullptr;
    s_BitNext = 0;
    s_Shake = 0.0f;

    s_Grabbed = Manager::AddGameObject<TitleGrabbedEnemy>();
    s_Grabbed->Setup(anchor);

    // x, z, 大きさ
    const float horde[HORDE_N][3] = {
        { -2.6f,  8.6f, 0.8f }, { -1.4f,  9.6f, 0.7f }, { -0.4f,  8.2f, 0.9f }, {  0.6f,  9.9f, 0.7f },
        {  1.5f,  8.7f, 0.8f }, {  2.6f,  9.4f, 0.9f }, {  3.6f,  8.4f, 0.7f }, {  0.2f, 10.8f, 0.8f },
    };
    for (int i = 0; i < HORDE_N; ++i) {
        const float* e = horde[i];
        const float y = Beach::GroundY(e[0], e[1]) + e[2] * 0.5f;
        s_Horde[i] = Manager::AddGameObject<TitleHordeEnemy>();
        s_Horde[i]->Setup(XMFLOAT3(e[0], y, e[1]), e[2], XM_PI + 0.1f * (float)(i % 3 - 1), 0.8f * (float)i);
    }

    for (int i = 0; i < BIT_N; ++i) {
        TitleBit* b = Manager::AddGameObject<TitleBit>();
        b->SetTexture("wall_comic_cyan.png");
        b->Hide();
        s_Bits[i] = b;
    }
    for (Body& b : s_Body) b = Body();
}

bool TitleThrow::IsOverTarget(float mx, float my)
{
    if (!s_Grabbed) return false;
    const float sw = (float)Renderer::GetScreenWidth(), sh = (float)Renderer::GetScreenHeight();
    float wx, wy, ex, ey;
    Project(XMFLOAT3(s_Witch.x, s_Witch.y + 0.9f, s_Witch.z), wx, wy);   // 魔女の胸のあたり
    Project(s_Grabbed->GetPosition(), ex, ey);
    auto isNear = [&](float px, float py, float radius) {
        const float dx = (mx - px) * sw, dy = (my - py) * sh;
        return dx * dx + dy * dy <= radius * radius;
    };
    return isNear(wx, wy, 0.22f * sh) || isNear(ex, ey, 0.14f * sh);
}

bool TitleThrow::TryThrow(float mx, float my)
{
    if (s_Phase != Phase::IDLE || s_Leaving || !s_Grabbed) return false;
    if (!IsOverTarget(mx, my)) return false;
    s_Phase = Phase::CHARGE;
    s_T = 0.0f;
    s_PhaseT = 0.0f;
    s_Shake = 0.0f;
    s_CamInit = false;
    if (Player* witch = Manager::GetGameObject<Player>()) witch->StartDisplayGrab();
    return true;
}

bool TitleThrow::GetHint(float& nx, float& ny)
{
    if (!s_Grabbed || s_Phase != Phase::IDLE || s_Leaving) return false;
    Project(s_Grabbed->GetPosition(), nx, ny);
    return true;
}

void TitleThrow::Leave(void (*action)())
{
    if (s_Leaving) return;
    s_Action = action;
    s_Leaving = true;
    s_LeaveT = 0.0f;
    if (!s_Preload) {
        s_Preload = new LoadingScene(Scene::HUB);   // 行き先に関わらず共通の素材を読むので、行き先は何でもよい
        s_Preload->StartBackground();
    }
}

bool TitleThrow::IsActive()
{
    return s_Phase != Phase::IDLE || s_Leaving;
}

// =================================================================
// 更新
// =================================================================
void TitleThrow::Update(bool skip)
{
    if (!s_Grabbed) return;
    SplashSystem::Update();

    // メニューで決定して出ていくとき: 星形ワイプ（演出が動いていても、そのまま重ねる）
    if (s_Leaving) {
        s_LeaveT += DT;
        if (s_Preload) s_Preload->PumpBackground(PRELOAD_UPLOADS_PER_FRAME);
        const float u = std::clamp(s_LeaveT / WIPE_TIME, 0.0f, 1.0f);
        TitleStageFx::SetWipe(u, LEAVE_X, LEAVE_Y);
        if ((skip && s_LeaveT > 0.15f) || u >= 1.0f) FinishLeave();
    }

    if (s_Phase == Phase::IDLE) {
        UpdateObjects();
        TickBits();
        return;
    }

    s_T += DT;
    s_PhaseT += DT;
    s_Shake *= 0.90f;

    switch (s_Phase) {
    case Phase::CHARGE: {
        const float u = std::clamp(s_PhaseT / CHARGE_TIME, 0.0f, 1.0f);
        s_Grabbed->SetCharge(u);
        // 溜めの節目(3回)で脈打つ
        const float BEATS[3] = { 0.30f, 0.62f, 0.90f };
        const float prevU = (s_PhaseT - DT) / CHARGE_TIME;
        float pop = 0.0f;
        int beat = -1;
        for (int i = 0; i < 3; ++i) {
            if (u >= BEATS[i]) pop = (std::max)(0.0f, 1.0f - (u - BEATS[i]) * CHARGE_TIME / 0.16f) * (0.06f + 0.02f * (float)i);
            if (prevU < BEATS[i] && u >= BEATS[i]) beat = i;
        }
        const float sc = 0.32f + 0.20f * u + pop;
        s_Grabbed->SetScale(XMFLOAT3(sc, sc, sc));
        UpdateObjects();

        // 魔法陣のように回るリングと、集まってくる光
        const XMFLOAT3 gp = s_Grabbed->GetPosition();
        for (int i = 0; i < 3; ++i) {
            const float a = s_T * 14.0f + 2.094f * (float)i;
            const float r = 0.75f * (1.0f - 0.45f * u);
            Bit(XMFLOAT3(gp.x + cosf(a) * r, gp.y + sinf(a) * r, gp.z - 0.05f), XMFLOAT3(0, 0, 0), 0.07f, 0.14f, COL_MAGIC);
        }
        // 逆回りの傾いた外輪
        for (int i = 0; i < 3; ++i) {
            const float a = -s_T * 9.0f + 2.094f * (float)i;
            const float r = 1.15f * (1.0f - 0.40f * u);
            Bit(XMFLOAT3(gp.x + cosf(a) * r, gp.y + sinf(a) * r * 0.35f, gp.z + sinf(a) * r * 0.8f),
                XMFLOAT3(0, 0, 0), 0.05f + 0.05f * u, 0.18f, COL_SPARK);
        }
        // 集まってくる光(溜まるほど増える)
        const int inflow = 2 + (int)(4.0f * u);
        for (int i = 0; i < inflow; ++i) {
            XMFLOAT3 d(RandS(), RandS(), RandS());
            const float l = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z) + 0.001f;
            d = XMFLOAT3(d.x / l, d.y / l, d.z / l);
            Bit(XMFLOAT3(gp.x + d.x * 2.0f, gp.y + d.y * 2.0f, gp.z + d.z * 2.0f),
                XMFLOAT3(-d.x * 7.1f, -d.y * 7.1f, -d.z * 7.1f), 0.08f, 0.28f, COL_MAGIC);
        }
        // 後半は稲妻がほとばしる(外へ伸びる折れ線)
        if (u > 0.4f && ((int)(s_PhaseT / DT) % 4) == 0) {
            const float a = XM_PI * RandS();
            XMFLOAT3 p = gp;
            for (int k = 0; k < 6; ++k) {
                p.x += cosf(a) * 0.16f + 0.09f * RandS();
                p.y += sinf(a) * 0.16f + 0.09f * RandS();
                Bit(p, XMFLOAT3(0, 0, 0), 0.08f - 0.008f * (float)k, 0.09f, COL_SPARK);
            }
        }
        // 節目で光の輪が弾ける
        if (beat >= 0) {
            const float spd = 3.0f + 1.2f * (float)beat;
            for (int i = 0; i < 24; ++i) {
                const float a = XM_2PI * (float)i / 24.0f;
                Bit(gp, XMFLOAT3(cosf(a) * spd, sinf(a) * spd, 0.0f), 0.11f + 0.02f * (float)beat, 0.30f,
                    (beat == 2) ? COL_SPARK : COL_MAGIC, 0.0f, 0.93f);
            }
            s_Shake = (std::max)(s_Shake, 0.25f + 0.15f * (float)beat);
        }
        s_Shake = (std::max)(s_Shake, 0.22f * u * u);
        TitleStageFx::SetVignette(u * 0.85f);
        TitleStageFx::SetRush(0.0f);

        if (s_PhaseT >= CHARGE_TIME) {
            s_Phase = Phase::FLY;
            s_PhaseT = 0.0f;
            s_P0 = gp;
            const float ty = Beach::GroundY(0.6f, 9.0f) + 0.45f;
            s_P3 = XMFLOAT3(0.6f, ty, 9.0f);                                  // 群れの中心
            s_P1 = XMFLOAT3(gp.x - 0.5f, gp.y + 1.2f, gp.z + 1.5f);
            s_P2 = XMFLOAT3(0.8f, 3.2f, 5.0f);
            s_Pos = gp;
            s_Grabbed->SetDriven(true);
            PopBurst(gp);   // 発射の閃光
            s_Shake = (std::max)(s_Shake, 0.7f);
            if (Player* witch = Manager::GetGameObject<Player>()) witch->PlayDisplayThrow();
        }
        break;
    }
    case Phase::FLY: {
        const float u = std::clamp(s_PhaseT / FLY_TIME, 0.0f, 1.0f);
        const XMFLOAT3 prev = s_Pos;
        s_Pos = Bezier(u);
        XMFLOAT3 vel((s_Pos.x - prev.x) / DT, (s_Pos.y - prev.y) / DT, (s_Pos.z - prev.z) / DT);
        const float vl = sqrtf(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        if (vl > 0.01f) s_Dir = XMFLOAT3(vel.x / vl, vel.y / vl, vel.z / vl);

        const float sc = 0.44f + 0.38f * u;   // 向かうほど大きく見せる
        s_Grabbed->SetPosition(s_Pos);
        s_Grabbed->SetScale(XMFLOAT3(sc, sc, sc));
        s_Grabbed->SetRotation(XMFLOAT3(s_T * 9.0f, s_T * 6.0f, 0.0f));
        s_Grabbed->SetCharge(1.0f);
        for (TitleHordeEnemy* h : s_Horde) h->Update();

        // 光の尾と残像
        for (int i = 0; i < 3; ++i) {
            Bit(XMFLOAT3(s_Pos.x + 0.15f * RandS(), s_Pos.y + 0.15f * RandS(), s_Pos.z + 0.15f * RandS()),
                XMFLOAT3(RandS() * 0.8f, RandS() * 0.8f, RandS() * 0.8f), 0.2f * sc / 0.5f, 0.35f, COL_MAGIC);
        }
        if (((int)(s_PhaseT / DT) & 1) == 0) {
            Bit(s_Pos, XMFLOAT3(0, 0, 0), sc, 0.16f, XMFLOAT3(0.1f, 0.7f, 0.9f));
        }
        TitleStageFx::SetRush((std::min)(1.0f, u * 4.0f));
        TitleStageFx::SetVignette(0.8f - 0.3f * u);
        TickBits();

        if (u >= 1.0f) DoImpact();
        break;
    }
    case Phase::HITSTOP: {
        // 全体を止める（揺れと光だけが動く）
        if (--s_HitStop <= 0) {
            s_Phase = Phase::AFTER;
            s_PhaseT = 0.0f;
        }
        TitleStageFx::SetRush(1.0f);
        break;
    }
    case Phase::AFTER: {
        s_Since += DT;
        StepBodies(DT);
        TickBits();
        bool allGone = true;
        for (const Body& cb : s_Body) {
            if (cb.gone) continue;
            allGone = false;
        }
        for (Body& b : s_Body) {
            if (b.gone) continue;
            if (s_Since > 1.6f && !b.inSea) {
                b.inSea = true;   // 砂浜に残ったものも沈めて片付ける
            } else if (!b.inSea && s_Since <= 1.0f) {
                Bit(b.p, XMFLOAT3(RandS() * 0.5f, RandS() * 0.5f, RandS() * 0.5f), 0.14f, 0.25f, COL_MAGIC);   // 魔力の尾
            }
        }
        TitleStageFx::SetRush((std::max)(0.0f, 0.8f * (1.0f - s_Since / 0.4f)));
        TitleStageFx::SetVignette((std::max)(0.0f, 0.5f - s_Since));

        if (allGone && s_Since > 0.5f) BeginReset();
        break;
    }
    case Phase::RESET: {
        // 群れが順にぽんと戻り、最後に掴んだ敵が杖の先へ
        UpdateObjects();
        TickBits();
        for (int i = 0; i < HORDE_N; ++i) {
            const float d = 0.06f * (float)i;
            if (s_PhaseT - DT < d && s_PhaseT >= d) PopBurst(s_Horde[i]->GetBasePos());
        }
        if (s_PhaseT - DT < 0.35f && s_PhaseT >= 0.35f) PopBurst(s_Grabbed->GetAnchor());
        if (s_PhaseT >= RESET_TIME) s_Phase = Phase::IDLE;
        break;
    }
    default: break;
    }
}

// =================================================================
// カメラ
// =================================================================
bool TitleThrow::ApplyCamera(XMFLOAT3& eye, XMFLOAT3& target)
{
    if (s_Phase == Phase::IDLE) return false;

    XMFLOAT3 dEye = eye, dTarget = target;
    float rate = 1.0f;
    switch (s_Phase) {
    case Phase::CHARGE: {
        // 少し前へ寄る
        const float u = std::clamp(s_PhaseT / CHARGE_TIME, 0.0f, 1.0f);
        const float k = u * u * (3.0f - 2.0f * u);
        XMFLOAT3 f(target.x - eye.x, target.y - eye.y, target.z - eye.z);
        const float l = sqrtf(f.x * f.x + f.y * f.y + f.z * f.z);
        dEye = XMFLOAT3(eye.x + f.x / l * 0.9f * k, eye.y + f.y / l * 0.9f * k, eye.z + f.z / l * 0.9f * k);
        break;
    }
    case Phase::FLY:
        // 飛ぶ敵の後ろから追う
        dEye = XMFLOAT3(s_Pos.x - s_Dir.x * 3.5f, s_Pos.y * 0.6f + 1.2f, s_Pos.z - s_Dir.z * 3.5f);
        dTarget = XMFLOAT3(s_Pos.x + s_Dir.x * 6.0f, s_Pos.y * 0.5f + s_Dir.y * 2.0f, s_Pos.z + s_Dir.z * 6.0f);
        rate = 0.16f;
        break;
    case Phase::RESET:
        rate = 0.12f;   // 通常のカメラへ戻る
        break;
    default:
        // 着弾後は群れと海を見渡す位置へ、ゆっくり引く
        dEye = XMFLOAT3(s_Impact.x - 1.0f, 2.4f, s_Impact.z - 5.2f - 0.6f * s_Since);
        dTarget = XMFLOAT3(1.0f, 0.6f, 13.0f);
        rate = 0.08f;
        break;
    }

    if (!s_CamInit) {
        s_Cam[0] = dEye; s_Cam[1] = dTarget;
        s_CamInit = true;
    } else {
        s_Cam[0] = Lerp3(s_Cam[0], dEye, rate);
        s_Cam[1] = Lerp3(s_Cam[1], dTarget, rate);
    }
    const float sh = 0.18f * s_Shake;
    eye = XMFLOAT3(s_Cam[0].x + RandS() * sh, s_Cam[0].y + RandS() * sh * 0.6f, s_Cam[0].z + RandS() * sh);
    target = XMFLOAT3(s_Cam[1].x + RandS() * sh, s_Cam[1].y + RandS() * sh * 0.6f, s_Cam[1].z);
    return true;
}
