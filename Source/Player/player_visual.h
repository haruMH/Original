#pragma once
#include <directxmath.h>
#include "skinned_model.h"
#include "player_hat.h"
#include "player_pose.h"
#include <filesystem>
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
    PlayerHat m_Hat;
    int     m_HairPreview = -1;
    bool    m_HatVisible = true;
    PlayerPose m_Pose;              // 姿勢の計算と調整値(エディタと共用)

    // 姿勢の調整値(Assets/anim/player_pose.json)
    std::filesystem::file_time_type m_PoseFileTime{};   // 読み込めたファイルの更新日時
    unsigned long long m_NextPosePoll = 0;
    void LoadPoseIfChanged();       // 前に読んだときから変わっていれば読む
    void PollPoseFile();            // エディタで保存した内容を、起動中でも反映する

    PoseInput     MakePoseInput() const;
    PosePlacement MakePlacement() const;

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
    void SetStaffVisible(bool visible) { m_Pose.SetStaffVisible(visible); }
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
