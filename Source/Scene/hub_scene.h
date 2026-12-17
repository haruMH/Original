#pragma once
#include "scene_interface.h"
#include <DirectXMath.h>

// =================================================================
// 3D Hub Scene (Base Camp / Workshop / Quest Gate)
// =================================================================
class HubScene : public IScene
{
private:
    bool m_IsWorkshopOpen;
    bool m_IsQuestMenuOpen;
    int  m_NearFacility; // 0: None, 1: Workshop (Forge), 2: Quest Gate
    int  m_SelectedAbilityIndex;
    int  m_SelectedQuestIndex;
    int  m_SandbagRespawnTimer = 0; // 修練サンドバッグの再出現待ちフレーム
    int  m_SandbagStuckTimer = 0;   // 修練サンドバッグがNORMALに戻らない継続フレーム
    int  m_SandbagUnreachTimer = 0; // 修練サンドバッグがプレイヤーの行けない場所にいる継続フレーム

    // 強化演出: ボタン→魔方陣の中央へ歩く→到着で強化を適用
    bool m_EnhanceWalking = false;   // 魔方陣へ歩行中
    int  m_EnhanceType = 0;          // 強化予約中のアビリティ(AbilityType)
    int  m_EnhanceFlash = 0;         // 到着後の光の残りフレーム
    bool  m_ForgeCamOn = false;      // 強化中の固定カメラ使用中
    float m_SavedCamX = 0.0f;        // 固定カメラに入る前の通常カメラの角度
    float m_SavedCamY = 0.0f;
    float m_MagicFade = 0.0f;        // 魔方陣の出現フェード(0〜1)
    int  m_EnhanceBurst = -1;        // 強化の瞬間からの経過フレーム(なければ-1)
    int  m_EnhanceTime = 0;          // 演出用の経過フレーム

    void UpdateFacilities();
    void UpdateEnhanceWalk();
    void DrawMagicCircle();
    void DrawWorkshopUI();
    void DrawQuestUI();
    void DrawFacilityHUD();

public:
    HubScene();
    ~HubScene() override;

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
};
