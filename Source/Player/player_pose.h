#pragma once
#include <DirectXMath.h>
#include <string>
#include "skinned_model.h"
#include "pose_params.h"

class PlayerHat;

// =================================================================
// プレイヤーの姿勢の計算 (PlayerPose)
// =================================================================
// 状態に合わせてクリップを選び、骨の角度・腕の目標位置・杖の位置を決める。
// ゲームとエディタの両方から使うので、Player や Manager は参照しない(必要な値は PoseInput で受け取る)。

enum class PoseState { Idle, Grabbed, Spinning, Casting };

// 1フレーム分の入力
struct PoseInput {
    PoseState state      = PoseState::Idle;
    bool      hurt       = false;   // 被弾中
    bool      guard      = false;   // ガード中
    bool      dashing    = false;
    bool      airborne   = false;   // ジャンプ中
    float     velocityY  = 0.0f;    // 上下の速度[m/フレーム]
    float     moveSpeed  = 0.0f;    // 水平移動の速さ[m/フレーム]
    int       castCombo  = 0;       // 詠唱の成功数
};

// 置く場所と向き
struct PosePlacement {
    DirectX::XMFLOAT3 position{ 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 rotation{ 0.0f, 0.0f, 0.0f };
    float             bodyHeight = 1.0f;   // 当たり判定の高さ。position からこの半分だけ下が足元
};

// このフレームに起きたこと(体の伸縮など、姿勢以外の演出のきっかけ)
struct PoseEvents {
    bool tookOff = false, landed = false, castBeat = false, guardStarted = false;
};

class PlayerPose
{
public:
    static constexpr float MODEL_HEIGHT   = 1.6f;    // モデルの身長[m](立方体の高さ1mより少し高い)
    static constexpr float MOVE_THRESHOLD = 0.02f;   // これ以上動いていたら「走り」[m/フレーム]

    PoseParams params;

    // 体・杖・帽子のモデルを読み、使う骨とクリップを探す。体が読めなければ false
    bool Load(SkinnedModel& body, SkinnedModel& staff, PlayerHat& hat);
    bool HasStaff() const { return m_StaffOk; }

    // 1フレーム(1/60秒)進める
    PoseEvents Update(SkinnedModel& body, const PoseInput& in, const PosePlacement& place);

    DirectX::XMMATRIX BodyWorld(const SkinnedModel& body, const PosePlacement& place) const;
    DirectX::XMMATRIX StaffWorld(const SkinnedModel& body, const SkinnedModel& staff, const PosePlacement& place) const;
    static float BodyScale(const SkinnedModel& body);
    static float StaffScale(const SkinnedModel& staff);

    void StartParry()      { m_ParryTimer = (int)params.guard.parryFrames; }
    void StartCastFinish() { m_CastFinishTimer = (int)params.finish.frames; m_ThrowTimer = 0; }
    // 表示専用シーン用
    void StartDisplayGrab() { m_DisplayGrab = true; m_ThrowTimer = 0; }
    void PlayDisplayThrow() { m_DisplayGrab = false; m_ThrowTimer = (int)params.throwing.frames; }
    void SetForcedClip(int clip, bool loop) { m_ForcedClip = clip; m_ForcedLoop = loop; }   // -1 で解除
    void SetStaffVisible(bool visible);
    bool IsStaffVisible() const { return m_StaffVisible; }

private:
    enum Bone {
        HIPS = 0, SPINE, SPINE1, SPINE2, HEAD,
        L_SHOULDER, R_SHOULDER,
        L_ARM, L_FOREARM, R_ARM, R_FOREARM, R_HAND,
        L_UPLEG, L_LEG, R_UPLEG, R_LEG,
        BONE_COUNT
    };

    void SelectClip(SkinnedModel& body, const PoseInput& in, PoseEvents& ev);
    void PoseWithoutClips(SkinnedModel& body, const PoseInput& in);
    void PoseWithClips(SkinnedModel& body, const PoseInput& in, const PosePlacement& place);

    bool  m_StaffOk = false;
    bool  m_StaffVisible = true;

    // クリップ
    int   m_ClipIdle = -1, m_ClipRun = -1, m_ClipDash = -1, m_ClipHit = -1, m_ClipJump = -1;
    int   m_ClipIdleBase = -1, m_ClipIdleNoStaff = -1;   // 杖あり/なしの待機クリップ
    int   m_ForcedClip = -1;                             // 表示専用シーン(ゲームオーバー等)が指定したクリップ
    bool  m_ForcedLoop = true;
    int   m_Clip = -1;                                   // このフレームに選んだクリップ

    // 骨
    int   m_Nodes[BONE_COUNT] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int   m_RightHandNode = -1, m_LeftHandNode = -1;
    int   m_LeftWristNode = -1;                          // 腕IKの終端(左手首)
    int   m_NeckNode = -1;
    int   m_FootNodes[2] = { -1, -1 };                   // 左足・右足(走りの位相を取る)
    int   m_FistNodes[4] = { -1, -1, -1, -1 };           // 右手の握り中心を求める指ボーン
    int   m_LeftFistNodes[4] = { -1, -1, -1, -1 };
    float m_HipsYawComp = DirectX::XM_PIDIV2;            // 走り・杖構え時に腰へ足すyaw補正。腰の静止回転が-90度の骨用。単位のモデルは0

    // 動きの残りフレームと、切り替わりの検出
    PoseState m_PrevState = PoseState::Idle;
    bool  m_WasAirborne = false, m_WasGuarding = false;
    int   m_LandTimer = 0, m_ParryTimer = 0, m_CastFinishTimer = 0, m_CastBeatTimer = 0, m_ThrowTimer = 0;
    int   m_CastBeatDir = 1;                             // 左右の振り向き
    int   m_LastCastCombo = 0;
    float m_CastAnimTime = 0.0f;
    bool  m_DisplayGrab = false;

    // 少しずつ目標へ近づける値
    DirectX::XMFLOAT3 m_CurRot[BONE_COUNT] = {};
    DirectX::XMFLOAT3 m_CurHips{ 0.0f, 0.0f, 0.0f };
    float m_IdleTrim = 0.0f;                             // 待機クリップ中だけ1に近づく
    float m_TiltScale = 1.0f;                            // 移動の体の傾きを見た目に反映する割合
    float m_IdleGrip = 0.0f;                             // 待機で杖の柄を握る右腕IKの効き
    float m_StaffT = 0.0f, m_StaffBlend = 0.0f;          // 待機⇔両手持ちの進行度
    float m_RunCarry = 0.0f;                             // 0=ジャンプ等の構え 1=走りの抱え持ち
    float m_ArmSwing = 0.0f;                             // 走りの位相(-1〜1。+は右足が前)
    float m_ThrowK = 0.0f;                               // 0=右手を上げる 1=前へ振り出す
    float m_ThrowArmW = 0.0f;
    float m_ProcAnimTime = 0.0f;
};
