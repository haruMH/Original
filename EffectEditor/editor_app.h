#pragma once
#include "fx/effect_system.h"
#include "pose_editor.h"
#include "post_preview.h"
#include "preview_scene.h"
#include "shader_watcher.h"
#include <map>
#include <string>
#include <vector>

// =================================================================
// エフェクトエディタ本体(編集中のデータ・再生・画面)
// =================================================================
class EditorApp {
public:
    // カレントフォルダはプロジェクトのルートにしておくこと
    bool Init(ID3D11Device* device, ID3D11DeviceContext* ctx, float uiScale);

    void PollShaders();                          // .hlsl の変更を反映する。最小化中も呼ぶ
    void Update(float dt);                       // ImGui の画面を作り、再生を進める
    // シーンの描画。GPU 時間をエフェクトだけで測れるよう、3つに分けて順に呼ぶ
    void BeginScene(ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport);
    void DrawEffect();
    void EndScene();
    D3D11_VIEWPORT SceneViewport() const;        // パネルに囲まれた中央の領域
    void SetGpuMs(float ms) { m_GpuMs = ms; }

    void SetPlayerMode(bool player);             // true = プレイヤーの姿勢、false = エフェクト

    void RequestClose();                         // 未保存なら確認を出す
    bool ShouldClose() const { return m_Close; }

private:
    struct ParamRange { float min, max; };
    enum class Pending { None, Open, New, Close };

    // ファイル
    void RefreshFiles();
    void AddShaderName(const std::string& name);
    void Open(const std::string& name);
    void CreateNew(const std::string& name);
    bool Save();
    void Request(Pending action, const std::string& arg = "");
    void RunPending();

    // 元に戻す
    void ResetHistory();
    void CommitHistory();                        // 変更があれば履歴に積む
    void StepHistory(int step);
    bool IsDirty() const { return m_History[m_HistoryPos] != m_SavedText; }

    // 画面
    void DrawMenu();
    void DrawFileAndLayers();
    void DrawProperties();
    void DrawShaderParams(fx::LayerDef& layer);
    void DrawTimeline();
    void DrawPopups();
    void DrawShaderErrors();
    void DrawViewBar();                          // シーンの左下: 背景の切替と全体表示
    void FrameEffect();                          // エフェクト全体が収まるようにカメラを寄せる
    void FrameAll();                             // 今の画面で見ているもの全体を映す
    void ResetCamera();
    void SaveCurrent();                          // 今の画面で編集しているものを保存する
    void StepCurrent(int step);
    void HandleViewport();
    void HandleShortcuts();

    const std::map<std::string, ParamRange>& Ranges(const std::string& shader);
    float Length() const;
    void  Restart();

    ID3D11DeviceContext* m_Ctx = nullptr;
    fx::EffectSystem     m_System;
    PreviewScene         m_Scene;
    PostPreview          m_Post;
    PoseEditor           m_Pose;                   // プレイヤーの姿勢の編集
    PreviewScene         m_OtherScene;             // 表示していないほうの画面のカメラと背景
    bool                 m_PoseReady  = false;
    bool                 m_PlayerMode = false;
    bool                 m_AskPose    = false;
    bool                 m_PostReady = false;      // シェーダーを読み込めた
    bool                 m_UsePost   = true;
    bool                 m_PostOpen  = false;      // このフレームで、まだポスト処理をかけていない
    ID3D11RenderTargetView* m_Target = nullptr;
    D3D11_VIEWPORT       m_Viewport = {};
    ShaderWatcher        m_Watcher;
    float                m_Scale = 1.0f;

    fx::EffectDef            m_Def;
    int                      m_Layer = 0;
    std::vector<std::string> m_Files;            // Assets/effect の名前(拡張子なし)
    std::vector<std::string> m_ShaderNames;
    std::map<std::string, std::map<std::string, ParamRange>> m_Ranges;

    std::vector<std::string> m_History;          // JSON を丸ごと積む
    int                      m_HistoryPos = 0;
    std::string              m_SavedText;

    Pending     m_Pending = Pending::None;
    std::string m_PendingArg;
    bool        m_AskSave = false, m_AskNew = false, m_Close = false;
    char        m_NewName[64] = "";
    std::string m_Status;

    // 再生
    fx::PlayParams m_Play;
    float m_Time = 0.0f, m_Speed = 1.0f;
    bool  m_Playing = true, m_Loop = true, m_FixedSeed = false;
    int   m_Seed = 1;
    float m_Color[3] = { 1.0f, 1.0f, 1.0f };
    float m_GpuMs = 0.0f;
    fx::DrawStats m_Stats;
};
