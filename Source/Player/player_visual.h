#pragma once
#include <directxmath.h>
#include "skinned_model.h"
#include "player_hat.h"
#include <vector>

class Player;
class Enemy;

// =================================================================
// プレイヤー描画・エフェクト演出管理クラス (PlayerVisual)
// =================================================================
// ガイドライン（エイム）、残像（ダッシュ）、被弾時の放電、
// ガードシールド、ロックオンマーカー、およびジグザグの稲妻エフェクトの描画を担当します。
class PlayerVisual
{
private:
    Player* m_Owner = nullptr;  // 所有者であるPlayerへのポインタ

    // --- 伸縮(スクワッシュ&ストレッチ)演出: ばねで目標へ追従させる ---
    float   m_Stretch = 0.0f;       // 縦方向の伸び量(+で縦に伸び、-で潰れる)
    float   m_StretchVel = 0.0f;    // 伸縮の速度
    float   m_DeformTime = 0.0f;    // 呼吸・揺れ用の経過フレーム
    int     m_LastState = -1;       // 前フレームのプレイヤー状態（切替の瞬間に弾みを付ける）
    int     m_LastStage = 0;        // 前フレームのチャージ段階
    DirectX::XMFLOAT3 m_PrevPos = DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);
    bool    m_HasPrevPos = false;
    float   m_MoveSpeed = 0.0f;     // 水平移動速度(フレーム当たり)

    // --- スキンモデル（Assets/model/character/player.glb があるときだけ使う。無ければ従来のキューブ）---
    SkinnedModel m_Model;
    bool    m_ModelOk = false;
    SkinnedModel m_StaffModel;
    bool    m_StaffOk = false;
    PlayerHat m_Hat;
    int     m_HairPreview = -1;
    bool    m_HatVisible = true;
    bool    m_StaffVisible = true;
    int     m_ClipIdleBase = -1, m_ClipIdleNoStaff = -1;   // 杖あり/なしの待機クリップ
    int     m_RightHandNode = -1;
    int     m_LeftHandNode = -1;
    int     m_LeftWristNode = -1;       // 腕IKの終端（左手首）
    float   m_StaffRunBlend = 0.0f;
    float   m_StaffRunT = 0.0f;         // 待機⇔走りの持ち替え進行度(0〜1, SmoothStep用)
    int     m_ClipIdle = -1, m_ClipRun = -1, m_ClipDash = -1, m_ClipGrab = -1, m_ClipSpin = -1, m_ClipHit = -1, m_ClipThrow = -1, m_ClipCast = -1;
    int     m_ForcedClip = -1;          // 表示専用シーン(ゲームオーバー等)が指定したクリップ
    bool    m_ForcedLoop = true;
    bool    m_DisplayGrab = false;      // 表示専用シーン用: 掴み構えの姿勢を出す
    float   m_DisplayThrowK = 0.0f;
    float   m_DisplayArmW = 0.0f;
    int     m_DisplayThrowTimer = 0;    // 表示専用シーン用: 投げ(振り抜き)の残りフレーム
    int     m_LandTimer = 0;            // 着地のモーションを出す残りフレーム
    int     m_ParryTimer = 0;           // パリィ成功時の弾き返しモーション残りフレーム
    int     m_CastFinishTimer = 0;      // 詠唱完了時の突き出しフィニッシュ残りフレーム
    int     m_CastBeatTimer = 0;        // 詠唱リズム成功時の揺れ反応残りフレーム
    int     m_CastBeatDir = 1;          // 詠唱リズム成功時の左右振り向き符号
    int     m_LastCastCombo = 0;        // 前フレームの詠唱成功コンボ数
    float   m_CastAnimTime = 0.0f;      // 詠唱中の揺らぎ用経過時間
    bool    m_WasAirborne = false;      // 前フレームに空中だったか
    bool    m_WasGuarding = false;      // 前フレームにガード中だったか
    bool    m_JumpIntro = false;        // 跳び始め(Jump_Start)のモーション中
    int     m_ClipJumpStart = -1, m_ClipJumpIdle = -1, m_ClipJumpLand = -1;
    int     m_PrevPlayerState = -1;

    // --- プロシージャルポーズ制御（クリップ0件のモデル用） ---
    enum ProcBone {
        PB_HIPS = 0, PB_SPINE, PB_SPINE1, PB_SPINE2, PB_HEAD,
        PB_L_SHOULDER, PB_R_SHOULDER,
        PB_L_ARM, PB_L_FOREARM, PB_R_ARM, PB_R_FOREARM, PB_R_HAND,
        PB_L_UPLEG, PB_L_LEG, PB_R_UPLEG, PB_R_LEG,
        PB_COUNT
    };
    int     m_ProcNodes[PB_COUNT] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    DirectX::XMFLOAT3 m_ProcCurRot[PB_COUNT] = {};
    DirectX::XMFLOAT3 m_ProcCurHipsOffset = DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);
    float m_IdleTrim = 0.0f;   // 待機クリップ中だけ1に近づく(待機の向きの微調整を急に切り替えないため)
    int   m_FistNodes[4] = { -1, -1, -1, -1 };   // 右手の握り中心を求める指ボーン
    float m_IdleGrip = 0.0f;  // 待機で杖の柄を握る右腕IKの効き(0〜1)
    float m_TiltScale = 1.0f; // 移動の体の傾きを見た目に反映する割合(立ち止まると0へ)
    int   m_NeckNode = -1;
    int   m_FootNodes[2] = { -1, -1 };   // 左足・右足(走りの位相を取る)
    int   m_LeftFistNodes[4] = { -1, -1, -1, -1 };   // 左手の握り中心を求める指ボーン
    float m_RunCarry = 0.0f;  // 両手の構え方: 0=ジャンプ等の構え 1=走りの抱え持ち
    float m_ArmSwing = 0.0f;  // 走りの位相(-1〜1。+は右足が前)
    float m_HipsYawComp = DirectX::XM_PIDIV2;  // 走り・杖構え時に腰へ足すyaw補正。腰の静止回転が-90度の骨(witch_girl.glb系)用。静止回転が単位のモデルは0
    float   m_ProcAnimTime = 0.0f;

public:
    // 描画専用の変形スケール/オフセット（当たり判定には影響しない）
    DirectX::XMFLOAT3 GetDeformScale() const;
    DirectX::XMFLOAT3 GetDeformOffset() const;

    bool HasModel() const { return m_ModelOk; }
    // 残像用: いまのボーン行列とモデルのワールド行列を控える。モデルが無ければ false
    bool CaptureGhost(std::vector<DirectX::XMFLOAT4X4>& bones, DirectX::XMFLOAT4X4& world) const;
    // 表示専用シーン用: クリップを名前(の一部)で固定する。見つからなければ何もしない。keyword=nullptr で解除
    void SetDisplayClip(const char* keyword, bool loop);
    // 髪の色選択の試し塗り(Constants::HairColor の番号)。-1 でセーブの色に戻す
    void SetHairPreview(int index) { m_HairPreview = index; }
    // 表示専用シーン用: 帽子の表示切り替え
    void SetHatVisible(bool visible) { m_HatVisible = visible; }
    // 表示専用シーン用: 杖の表示切り替え(隠すと握る姿勢もやめる)
    void SetStaffVisible(bool visible) { m_StaffVisible = visible; if (m_ClipIdleBase >= 0) m_ClipIdle = (visible || m_ClipIdleNoStaff < 0) ? m_ClipIdleBase : m_ClipIdleNoStaff; }
    // 表示専用シーン用: 本編と同じ掴み構え → 投げのモーションを出す
    void StartDisplayGrab();
    void PlayDisplayThrow();
    DirectX::XMMATRIX ComputeModelWorld() const;
    // スキンモデルの描画。pass: 0=通常 1=シャドウ 2=アウトライン（Manager が各パスから呼ぶ）
    void DrawModel(int pass);

    PlayerVisual(Player* owner);
    ~PlayerVisual();


    void Init();
    
    // エフェクトの更新（寿命タイマー管理など）
    void Update();

    // パリィ成功時の弾き返しモーションを発動する
    void TriggerParryMotion();

    // 詠唱完了時の突き出しフィニッシュモーションを発動する
    void TriggerCastFinishMotion();

    // エフェクトの描画（通常パス時のみ実行）
    void Draw();

private:
    // 正面方向を明示するフェイス（両目）パーツの描画
    void DrawEyes();

    // ロックオン対象の敵に専用ターゲットサイト（枠・ポインター・エイムライン）を描画
    void DrawLockOnReticle(Enemy* target);

public:

    // 2点間にジグザグの稲妻を描画する（静的共通エフェクト関数）
    static void DrawLightningBolt(const DirectX::XMFLOAT3& start, const DirectX::XMFLOAT3& end, float thickness, const DirectX::XMFLOAT4& color);

    // 稲妻描画の実体（静的共通エフェクト関数）
    static void DrawLightningBoltInternal(const DirectX::XMFLOAT3& start, const DirectX::XMFLOAT3& end, float thickness, const DirectX::XMFLOAT4& color, bool drawBranches, int seedOffset = 0);
};
