#include "chara_edit_scene.h"
#include "manager.h"
#include "player.h"
#include "player_visual.h"
#include "camera.h"
#include "input.h"
#include "player_controller.h"
#include "save_system.h"
#include "sound_manager.h"
#include "option_ui.h"
#include "world_look.h"
#include "game_constants.h"
#include "imgui/imgui.h"
#include <cmath>

namespace {
    bool s_OverwriteSave = false;

    const DirectX::XMFLOAT3 WITCH_POS(0.0f, 0.5f, 0.0f);
    const float FRONT_YAW = DirectX::XM_PI + 0.35f;   // カメラ(-z側)を向く。0.35は待機姿勢の向き補正
    const float FULL_HEIGHT = 2.0f, FULL_TARGET_Y = 0.82f;   // 全身: 画面の縦に収める高さ[m]と注視点
    const float FACE_HEIGHT = 0.80f, FACE_TARGET_Y = 1.34f;  // 顔アップ
    const float SCREEN_OFFSET = 0.30f;                       // 魔女を画面の右へ寄せる量(画面半分の幅に対する比)

    PlayerVisual* Visual()
    {
        Player* player = Manager::GetGameObject<Player>();
        return player ? player->GetVisualModule() : nullptr;
    }
}

void CharaEditScene::Open(bool overwriteSave)
{
    s_OverwriteSave = overwriteSave;
    Manager::ChangeScene(Scene::CHARA_EDIT);
}

void CharaEditScene::Init()
{
    Input::SetLockAllowed(false);   // マウスで操作するのでカーソルを出す
    WorldLook::SetHold(true);
    WorldLook::SetTarget(0, true);  // 色が正しく見えるよう昼の光にする

    Player* player = Manager::AddGameObject<Player>();
    if (player) {
        player->SetPosition(WITCH_POS);
        player->SetDisplayFrozen(true);
        player->SetDamageTimer(99999);   // キー入力で動かないようにする
        if (player->GetVisualModule()) player->GetVisualModule()->SetStaffVisible(false);   // 杖は髪に重なるので隠す
    }
    m_Yaw = FRONT_YAW;
    SetHairIndex(0);
}

void CharaEditScene::Uninit()
{
    Input::SetLockAllowed(true);
    WorldLook::SetHold(false);
    if (g_Camera) g_Camera->SetCutsceneMode(false);
}

void CharaEditScene::SetHairIndex(int index)
{
    const int count = Constants::HairColor::COUNT;
    m_HairIndex = (index + count) % count;
    if (PlayerVisual* v = Visual()) v->SetHairPreview(m_HairIndex);
}

void CharaEditScene::Decide()
{
    m_Leaving = true;
    SoundManager::PlaySE(SoundID::SE_DECIDE);
    if (s_OverwriteSave) SaveSystem::ResetData();
    SaveSystem::GetData().hairColor = m_HairIndex;
    if (s_OverwriteSave) SaveSystem::Save();
    Manager::ChangeScene(Scene::TUTORIAL);
}

void CharaEditScene::Update()
{
    WorldLook::Update();

    if (!m_Leaving && !OptionUI::IsOpen()) {
        // パッドの上下は画面のカーソル移動用(色の変更はカーソルを合わせてAで決定)
        if (!Input::IsPadVertical()) {
            if (Input::GetKeyTrigger('W') || Input::GetKeyTrigger(VK_UP))   SetHairIndex(m_HairIndex - 1);
            if (Input::GetKeyTrigger('S') || Input::GetKeyTrigger(VK_DOWN)) SetHairIndex(m_HairIndex + 1);
        }
        if (Input::GetKeyPress('A')) m_Yaw += 0.04f;
        if (Input::GetKeyPress('D')) m_Yaw -= 0.04f;
        if (Input::GetKeyTrigger('F')) m_Face = !m_Face;
        if (Input::GetKeyTrigger('H')) m_ShowHat = !m_ShowHat;

        if (Input::GetKeyTrigger(VK_ESCAPE) || PlayerController::IsGuardAction()) {
            m_Leaving = true;
            Manager::ChangeScene(Scene::TITLE);
        } else if ((Input::GetKeyTrigger(VK_RETURN) || Input::GetKeyTrigger(VK_SPACE))
                   && !Input::GetPadTrigger(0x1000 | 0x0010)) { // パッドのA/Startは画面のボタン操作用(「この色で始める」を選んで押す)
            Decide();
        }
        m_Yaw -= Input::GetPadRightX() * 0.04f; // 右スティックで回転
    }

    if (Player* player = Manager::GetGameObject<Player>()) {
        player->SetPosition(WITCH_POS);
        player->SetRotation(DirectX::XMFLOAT3(0.0f, m_Yaw, 0.0f));
        player->SetDamageTimer(99999);
        if (player->GetVisualModule()) player->GetVisualModule()->SetHatVisible(m_ShowHat);
        player->UpdateVisualOnly();
    }

    // 全身と顔アップを滑らかに行き来する
    m_Zoom += ((m_Face ? 1.0f : 0.0f) - m_Zoom) * 0.15f;
    if (g_Camera) {
        const float height  = FULL_HEIGHT + (FACE_HEIGHT - FULL_HEIGHT) * m_Zoom;
        const float targetY = FULL_TARGET_Y + (FACE_TARGET_Y - FULL_TARGET_Y) * m_Zoom;
        const float halfTan = tanf(Constants::Camera::FOV * 0.5f);
        const float dist    = height * 0.5f / halfTan;
        const float shift   = SCREEN_OFFSET * dist * halfTan * (float)SCREEN_WIDTH / (float)SCREEN_HEIGHT;
        g_Camera->SetCutsceneMode(true, DirectX::XMFLOAT3(-shift, targetY, -dist), DirectX::XMFLOAT3(-shift, targetY, 0.0f));
    }
}

void CharaEditScene::Draw()
{
    ImGuiIO& io = ImGui::GetIO();

    // UIの外をドラッグで回転、ホイールで全身⇔顔アップ
    if (!io.WantCaptureMouse && !OptionUI::IsOpen()) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_Yaw -= io.MouseDelta.x * 0.01f;
        if (io.MouseWheel > 0.0f) m_Face = true;
        if (io.MouseWheel < 0.0f) m_Face = false;
    }

    static const char* const NAMES[Constants::HairColor::COUNT] = {
        (const char*)u8"銀 (元の色)", (const char*)u8"赤", (const char*)u8"青",
        (const char*)u8"金", (const char*)u8"桃", (const char*)u8"黒"
    };
    const float s = (std::max)(0.6f, (std::min)(1.0f, io.DisplaySize.y / 900.0f));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.05f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.0f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(420.0f * s, 0.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove
                                 | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("CharaEditMenu", nullptr, flags)) {
        ImGui::SetWindowFontScale((std::max)(0.8f, s));
        ImGui::Text((const char*)u8"キャラクター作成");
        ImGui::Separator();
        ImGui::Text((const char*)u8"髪の色");

        const float row = 40.0f * s;
        for (int i = 0; i < Constants::HairColor::COUNT; ++i) {
            const float* c = Constants::HairColor::RGB[i];
            ImGui::PushID(i);
            if (ImGui::ColorButton("##color", ImVec4(c[0], c[1], c[2], 1.0f), ImGuiColorEditFlags_NoTooltip, ImVec2(row, row)))
                SetHairIndex(i);
            ImGui::SameLine();
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.05f, 0.5f));
            // 選択中の色は背景ハイライトではなく「●」で示す(パッドのカーソル枠と見分けるため)
            const std::string label = std::string(i == m_HairIndex ? (const char*)u8"● " : (const char*)u8"　 ") + NAMES[i];
            if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0.0f, row)))
                SetHairIndex(i);
            ImGui::PopStyleVar();
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::Checkbox((const char*)u8"帽子を表示 (H)", &m_ShowHat);
        ImGui::Checkbox((const char*)u8"顔アップ (F)", &m_Face);
        ImGui::Spacing();

        if (ImGui::Button((const char*)u8"この色で始める", ImVec2(-1.0f, 46.0f * s)) && !m_Leaving) Decide();
        if (ImGui::Button((const char*)u8"タイトルへ戻る", ImVec2(-1.0f, 38.0f * s)) && !m_Leaving) {
            m_Leaving = true;
            Manager::ChangeScene(Scene::TITLE);
        }

        ImGui::Spacing();
        ImGui::TextWrapped((const char*)u8"ドラッグ / A・D: 回転  ホイール: 拡大  W・S: 色  Space/Enter: 決定  Esc: 戻る");
    }
    ImGui::End();
}
