#include "casting_system.h"
#include "player_controller.h"
#include "sound_manager.h"
#include "manager.h"
#include "camera.h"
#include "imgui.h"
#include <cmath>
#include <algorithm>

using namespace DirectX;

// 静的メンバ実体定義
bool                                    CastingSystem::s_Active          = false;
bool                                    CastingSystem::s_HasResult       = false;
CastResult                              CastingSystem::s_Result          = {};
CastSpellType                           CastingSystem::s_SpellType       = CastSpellType::NONE;
int                                     CastingSystem::s_ChargeStage     = 1;
float                                   CastingSystem::s_Elapsed         = 0.0f;
int                                     CastingSystem::s_CurrentNote     = 1;
std::vector<CastingSystem::NotePoint>   CastingSystem::s_Notes;
CastJudge                               CastingSystem::s_LastJudge       = CastJudge::NONE;
float                                   CastingSystem::s_JudgePopupTimer = 0.0f;
XMFLOAT2                                CastingSystem::s_JudgePopupPos   = XMFLOAT2(0.0f, 0.0f);
int                                     CastingSystem::s_LeadBeatStep    = 0;
int                                     CastingSystem::s_SuccessCombo    = 0;
std::vector<CastingSystem::BurstRing>   CastingSystem::s_BurstRings;
std::vector<CastingSystem::InkParticle> CastingSystem::s_Particles;

namespace
{
    constexpr float BEAT_SEC           = 0.40f; // 1拍の長さ（秒）
    constexpr float NOTE_INTERVAL_SEC  = BEAT_SEC;
    constexpr float LEAD_IN_SEC        = BEAT_SEC * 2.0f; // 最初のノーツまで2拍の予兆
    constexpr float PERFECT_WINDOW_SEC = 0.08f; // PERFECT判定幅（±秒）
    constexpr float GOOD_WINDOW_SEC    = 0.16f; // GOOD判定幅（±秒）
    constexpr float DT_FIXED           = 1.0f / 60.0f;
    constexpr int   CAST_SLOW_FRAMES   = 240;   // 詠唱中のスローモーション維持フレーム
    constexpr int   CAST_FINISH_HITSTOP         = 5; // 詠唱完成時のヒットストップ(フレーム)
    constexpr int   CAST_FINISH_HITSTOP_PERFECT = 8; // 全PERFECT完成時

    constexpr float COMBO_PITCH_TABLE[4] = { 1.0f, 1.26f, 1.50f, 2.0f };

    ImVec2 ToScreen(const XMFLOAT2& norm, const ImVec2& center, float scale)
    {
        return ImVec2(center.x + norm.x * scale, center.y + norm.y * scale);
    }

    ImVec2 LerpVec2(const ImVec2& a, const ImVec2& b, float t)
    {
        return ImVec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
    }
}

void CastingSystem::Init()
{
    s_Active          = false;
    s_HasResult       = false;
    s_Result          = {};
    s_SpellType       = CastSpellType::NONE;
    s_ChargeStage     = 1;
    s_Elapsed         = 0.0f;
    s_CurrentNote     = 1;
    s_Notes.clear();
    s_LastJudge       = CastJudge::NONE;
    s_JudgePopupTimer = 0.0f;
    s_LeadBeatStep    = 0;
    s_SuccessCombo    = 0;
    s_BurstRings.clear();
    s_Particles.clear();
}

void CastingSystem::SpawnParticles(const XMFLOAT2& pos, int count, float speed, bool isGold)
{
    for (int i = 0; i < count; ++i) {
        float ang = ((float)rand() / RAND_MAX) * XM_2PI;
        float spd = speed * (0.4f + 0.8f * ((float)rand() / RAND_MAX));
        InkParticle pt;
        pt.pos     = pos;
        pt.vel     = XMFLOAT2(cosf(ang) * spd, sinf(ang) * spd);
        pt.size    = 3.0f + 5.0f * ((float)rand() / RAND_MAX);
        pt.timer   = 0.0f;
        pt.maxTime = 0.28f + 0.22f * ((float)rand() / RAND_MAX);
        pt.isGold  = isGold;
        s_Particles.push_back(pt);
    }
}

void CastingSystem::BuildPattern(int chargeStage)
{
    s_Notes.clear();
    int stage = (std::max)(1, (std::min)(4, chargeStage));
    s_ChargeStage = stage;

    auto addPt = [](float x, float y, float t) {
        NotePoint np;
        np.pos     = XMFLOAT2(x, y);
        np.hitTime = t;
        np.judge   = CastJudge::NONE;
        s_Notes.push_back(np);
    };

    switch (stage) {
    case 1:
        // Lv1: V字（2ノーツ）→ 強化投擲
        s_SpellType = CastSpellType::POWER_THROW;
        addPt(-0.75f, -0.55f, 0.0f);
        addPt( 0.00f,  0.65f, LEAD_IN_SEC);
        addPt( 0.75f, -0.55f, LEAD_IN_SEC + NOTE_INTERVAL_SEC);
        break;
    case 2:
        // Lv2: S字（3ノーツ）→ 電撃連鎖投げ
        s_SpellType = CastSpellType::CHAIN_LIGHTNING;
        addPt( 0.65f, -0.70f, 0.0f);
        addPt(-0.65f, -0.20f, LEAD_IN_SEC);
        addPt( 0.65f,  0.25f, LEAD_IN_SEC + NOTE_INTERVAL_SEC);
        addPt(-0.65f,  0.75f, LEAD_IN_SEC + NOTE_INTERVAL_SEC * 2.0f);
        break;
    case 3:
        // Lv3: △（3ノーツ）→ 大爆発投げ
        s_SpellType = CastSpellType::MEGA_EXPLOSION;
        addPt( 0.00f, -0.75f, 0.0f);
        addPt( 0.75f,  0.55f, LEAD_IN_SEC);
        addPt(-0.75f,  0.55f, LEAD_IN_SEC + NOTE_INTERVAL_SEC);
        addPt( 0.00f, -0.75f, LEAD_IN_SEC + NOTE_INTERVAL_SEC * 2.0f);
        break;
    case 4:
    default:
        // Lv4: 星・魔方陣（4ノーツ）→ 極大複合投げ
        s_SpellType = CastSpellType::ULTIMATE_COMBO;
        addPt( 0.00f, -0.80f, 0.0f);
        addPt( 0.55f,  0.70f, LEAD_IN_SEC);
        addPt(-0.78f, -0.22f, LEAD_IN_SEC + NOTE_INTERVAL_SEC);
        addPt( 0.78f, -0.22f, LEAD_IN_SEC + NOTE_INTERVAL_SEC * 2.0f);
        addPt(-0.55f,  0.70f, LEAD_IN_SEC + NOTE_INTERVAL_SEC * 3.0f);
        break;
    }
}

void CastingSystem::Start(int chargeStage)
{
    BuildPattern(chargeStage);
    s_Active          = true;
    s_HasResult       = false;
    s_Result          = {};
    s_Elapsed         = 0.0f;
    s_CurrentNote     = 1;
    s_LastJudge       = CastJudge::NONE;
    s_JudgePopupTimer = 0.0f;
    s_LeadBeatStep    = 1;
    s_SuccessCombo    = 0;
    s_BurstRings.clear();
    s_Particles.clear();

    Manager::StartSlowMotion(CAST_SLOW_FRAMES);
    if (g_Camera) g_Camera->SetCastCamera(true, 0.0f);
    SoundManager::PlaySE(SoundID::SE_DECIDE, 0.5f, 0.85f); // 予兆1拍目
}

void CastingSystem::Cancel()
{
    if (!s_Active) return;
    Finish(false);
}

void CastingSystem::Finish(bool completed)
{
    s_Active = false;

    int perfect = 0;
    int good    = 0;
    int miss    = 0;
    for (size_t i = 1; i < s_Notes.size(); ++i) {
        if (s_Notes[i].judge == CastJudge::PERFECT)      perfect++;
        else if (s_Notes[i].judge == CastJudge::GOOD)    good++;
        else                                             miss++;
    }

    int totalNotes = (int)s_Notes.size() - 1;
    float mult = 1.0f;
    if (completed && totalNotes > 0) {
        if (perfect == totalNotes) {
            mult = 1.50f;
        } else if (miss == 0) {
            mult = 1.25f;
        } else {
            mult = 1.10f;
        }
    }

    s_Result.spellType       = completed ? s_SpellType : CastSpellType::NONE;
    s_Result.chargeStage     = s_ChargeStage;
    s_Result.perfectCount    = perfect;
    s_Result.goodCount       = good;
    s_Result.missCount       = miss;
    s_Result.powerMultiplier = mult;
    s_Result.completed       = completed;
    s_HasResult              = true;

    // スローモーション・詠唱カメラを解除
    Manager::SetSlowMotionTimer(0);
    if (g_Camera) g_Camera->SetCastCamera(false, 0.0f);

    // 詠唱完成の爽快感演出（ヒットストップ・カメラ・SE）。失敗/キャンセル時は出さない
    if (completed && totalNotes > 0 && miss < totalNotes) {
        const bool allPerfect = (perfect == totalNotes);
        Manager::AddHitStop(allPerfect ? CAST_FINISH_HITSTOP_PERFECT : CAST_FINISH_HITSTOP);
        Manager::TriggerFlash(XMFLOAT4(1.0f, 0.92f, 0.55f, allPerfect ? 0.40f : 0.28f), 0.14f);
        Manager::TriggerRadialBlur(allPerfect ? 0.45f : 0.30f);
        if (g_Camera) g_Camera->Shake(allPerfect ? 0.22f : 0.15f, allPerfect ? 9 : 6);
        SoundManager::PlaySE(SoundID::SE_PARRY, 1.3f, allPerfect ? 2.0f : 1.5f);
    }
}

CastResult CastingSystem::ConsumeResult()
{
    s_HasResult = false;
    return s_Result;
}

void CastingSystem::Update()
{
    if (!s_Active) return;

    // 詠唱中はスローモーションを維持
    if (Manager::GetSlowMotionTimer() < 15) {
        Manager::StartSlowMotion(60);
    }

    s_Elapsed += DT_FIXED;
    if (s_JudgePopupTimer > 0.0f) {
        s_JudgePopupTimer = (std::max)(0.0f, s_JudgePopupTimer - DT_FIXED);
    }

    // 破裂リングの更新
    for (auto it = s_BurstRings.begin(); it != s_BurstRings.end();) {
        it->timer += DT_FIXED;
        if (it->timer >= it->maxTime) {
            it = s_BurstRings.erase(it);
        } else {
            ++it;
        }
    }

    // インク飛沫パーティクルの更新
    for (auto it = s_Particles.begin(); it != s_Particles.end();) {
        it->timer += DT_FIXED;
        if (it->timer >= it->maxTime) {
            it = s_Particles.erase(it);
        } else {
            it->pos.x += it->vel.x * DT_FIXED;
            it->pos.y += it->vel.y * DT_FIXED;
            it->vel.x *= 0.92f;
            it->vel.y *= 0.92f;
            ++it;
        }
    }

    // ノーツ進行中の先端からインク飛沫を発生
    if (s_CurrentNote < (int)s_Notes.size()) {
        const NotePoint& prev = s_Notes[s_CurrentNote - 1];
        const NotePoint& curr = s_Notes[s_CurrentNote];
        float segDur = curr.hitTime - prev.hitTime;
        float t = (segDur > 0.001f) ? (s_Elapsed - prev.hitTime) / segDur : 1.0f;
        if (t >= 0.0f && t <= 1.0f) {
            XMFLOAT2 head(
                prev.pos.x + (curr.pos.x - prev.pos.x) * t,
                prev.pos.y + (curr.pos.y - prev.pos.y) * t
            );
            SpawnParticles(head, 1, 0.45f, false);
        }
    }

    // 予兆2拍目のガイドビート
    if (s_LeadBeatStep == 1 && s_Elapsed >= BEAT_SEC) {
        s_LeadBeatStep = 2;
        SoundManager::PlaySE(SoundID::SE_DECIDE, 0.5f, 1.0f);
    }

    // キャンセル入力
    if (PlayerController::IsCastCancelAction()) {
        Cancel();
        return;
    }

    if (s_CurrentNote >= (int)s_Notes.size()) {
        Finish(true);
        return;
    }

    NotePoint& target = s_Notes[s_CurrentNote];
    float diff = s_Elapsed - target.hitTime;

    // タイミング入力チェック
    if (PlayerController::IsCastNoteAction()) {
        float absDiff = fabsf(diff);
        if (absDiff <= PERFECT_WINDOW_SEC) {
            target.judge = CastJudge::PERFECT;
            int idx = (std::min)(3, s_SuccessCombo);
            SoundManager::PlaySE(SoundID::SE_PARRY, 1.15f, COMBO_PITCH_TABLE[idx]);
            s_SuccessCombo++;
            Manager::TriggerFlash(XMFLOAT4(1.0f, 0.90f, 0.45f, 0.22f), 0.08f);
            Manager::TriggerRadialBlur(0.28f);
            if (g_Camera) {
                g_Camera->Shake(0.12f, 5);
                g_Camera->SetCastCamera(true, s_SuccessCombo * 0.25f);
            }
            s_BurstRings.push_back({ target.pos, 0.0f, 0.30f, true });
            SpawnParticles(target.pos, 22, 1.4f, true);
        } else if (absDiff <= GOOD_WINDOW_SEC) {
            target.judge = CastJudge::GOOD;
            int idx = (std::min)(3, s_SuccessCombo);
            SoundManager::PlaySE(SoundID::SE_DECIDE, 0.9f, COMBO_PITCH_TABLE[idx]);
            s_SuccessCombo++;
            if (g_Camera) g_Camera->SetCastCamera(true, s_SuccessCombo * 0.25f);
            s_BurstRings.push_back({ target.pos, 0.0f, 0.25f, false });
            SpawnParticles(target.pos, 14, 1.0f, false);
        } else {
            target.judge = CastJudge::MISS;
            s_SuccessCombo = 0;
            SoundManager::PlaySE(SoundID::SE_HIT_ENEMY, 0.7f, 0.75f);
        }
        s_LastJudge       = target.judge;
        s_JudgePopupTimer = 0.45f;
        s_JudgePopupPos   = target.pos;
        s_CurrentNote++;

        if (s_CurrentNote >= (int)s_Notes.size()) {
            Finish(true);
        }
        return;
    }

    // 判定幅を過ぎたら自動MISS
    if (diff > GOOD_WINDOW_SEC) {
        target.judge      = CastJudge::MISS;
        s_LastJudge       = CastJudge::MISS;
        s_JudgePopupTimer = 0.45f;
        s_JudgePopupPos   = target.pos;
        SoundManager::PlaySE(SoundID::SE_HIT_ENEMY, 0.7f);
        s_CurrentNote++;

        if (s_CurrentNote >= (int)s_Notes.size()) {
            Finish(true);
        }
    }
}

void CastingSystem::Draw()
{
    if (!s_Active || s_Notes.size() < 2) return;

    ImGuiIO& io = ImGui::GetIO();
    ImVec2 display = io.DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) return;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 center(display.x * 0.5f, display.y * 0.48f);
    float  scale = (std::min)(display.x, display.y) * 0.28f;

    // スロー中の薄い暗幕ビネット＋シネマティック・レターボックス
    dl->AddRectFilled(ImVec2(0.0f, 0.0f), display, IM_COL32(8, 12, 24, 95));
    float barH = display.y * 0.06f;
    dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(display.x, barH), IM_COL32(0, 0, 0, 210));
    dl->AddRectFilled(ImVec2(0.0f, display.y - barH), display, IM_COL32(0, 0, 0, 210));

    // 属性カラー（グロー色）
    ImU32 glowCol = IM_COL32(80, 220, 255, 220);
    const char* spellLabel = "POWER THROW";
    switch (s_SpellType) {
    case CastSpellType::POWER_THROW:
        glowCol    = IM_COL32(100, 235, 255, 220);
        spellLabel = "LV.1  V-SLASH THROW";
        break;
    case CastSpellType::CHAIN_LIGHTNING:
        glowCol    = IM_COL32(80, 200, 255, 230);
        spellLabel = "LV.2  CHAIN LIGHTNING";
        break;
    case CastSpellType::MEGA_EXPLOSION:
        glowCol    = IM_COL32(255, 160, 50, 230);
        spellLabel = "LV.3  MEGA EXPLOSION";
        break;
    case CastSpellType::ULTIMATE_COMBO:
        glowCol    = IM_COL32(255, 220, 90, 240);
        spellLabel = "LV.4  STARBURST CAST";
        break;
    default:
        break;
    }

    // 1. 全体の薄いガイドライン
    for (size_t i = 0; i + 1 < s_Notes.size(); ++i) {
        ImVec2 p0 = ToScreen(s_Notes[i].pos, center, scale);
        ImVec2 p1 = ToScreen(s_Notes[i + 1].pos, center, scale);
        dl->AddLine(p0, p1, IM_COL32(255, 255, 255, 65), 4.0f);
    }

    // 2. 描き終わったセグメント＋進行中セグメントの「黒インク＋多重発光エッジ」筆跡
    auto drawInkStroke = [&](const ImVec2& a, const ImVec2& b, ImU32 edgeCol) {
        ImU32 wideGlow = (edgeCol & 0x00FFFFFF) | IM_COL32(0, 0, 0, 55);
        dl->AddLine(a, b, wideGlow, 26.0f);                 // 外側淡い広域グロー
        dl->AddLine(a, b, edgeCol, 15.0f);                  // 属性発光エッジ
        dl->AddLine(a, b, IM_COL32(10, 8, 16, 250), 8.0f);  // 鋭い黒インク芯
        dl->AddLine(a, b, IM_COL32(255, 255, 255, 190), 2.0f);
    };

    for (int i = 0; i < s_CurrentNote - 1 && i + 1 < (int)s_Notes.size(); ++i) {
        ImVec2 p0 = ToScreen(s_Notes[i].pos, center, scale);
        ImVec2 p1 = ToScreen(s_Notes[i + 1].pos, center, scale);
        ImU32 edge = (s_Notes[i + 1].judge == CastJudge::PERFECT)
            ? IM_COL32(255, 220, 80, 235)
            : glowCol;
        drawInkStroke(p0, p1, edge);
    }

    // 現在進行中のノーツ位置を補間して描画
    if (s_CurrentNote < (int)s_Notes.size()) {
        const NotePoint& prev = s_Notes[s_CurrentNote - 1];
        const NotePoint& curr = s_Notes[s_CurrentNote];
        float segDur = curr.hitTime - prev.hitTime;
        float t = (segDur > 0.001f) ? (s_Elapsed - prev.hitTime) / segDur : 1.0f;
        float tClamped = (std::max)(0.0f, (std::min)(1.0f, t));

        ImVec2 p0 = ToScreen(prev.pos, center, scale);
        ImVec2 p1 = ToScreen(curr.pos, center, scale);
        ImVec2 head = LerpVec2(p0, p1, tClamped);

        drawInkStroke(p0, head, glowCol);

        // 先端の光点（杖先の軌跡イメージ）
        dl->AddCircleFilled(head, 10.0f, glowCol, 20);
        dl->AddCircleFilled(head, 5.0f, IM_COL32(255, 255, 255, 255), 16);

        // ターゲット頂点の収束タイミングリング
        float remain = curr.hitTime - s_Elapsed;
        float ringScale = 1.0f + (std::max)(0.0f, remain / NOTE_INTERVAL_SEC) * 2.2f;
        float baseR = 20.0f;
        dl->AddCircle(p1, baseR, IM_COL32(255, 255, 255, 220), 32, 3.0f);
        dl->AddCircle(p1, baseR * ringScale, glowCol, 32, 3.5f);
    }

    // 3. 各頂点ノードの描画
    for (size_t i = 0; i < s_Notes.size(); ++i) {
        ImVec2 p = ToScreen(s_Notes[i].pos, center, scale);
        ImU32 nodeCol = IM_COL32(200, 210, 230, 180);
        if (i == 0) {
            nodeCol = glowCol;
        } else if (s_Notes[i].judge == CastJudge::PERFECT) {
            nodeCol = IM_COL32(255, 225, 80, 255);
        } else if (s_Notes[i].judge == CastJudge::GOOD) {
            nodeCol = IM_COL32(100, 240, 255, 255);
        } else if (s_Notes[i].judge == CastJudge::MISS) {
            nodeCol = IM_COL32(255, 80, 90, 220);
        }
        dl->AddCircleFilled(p, 7.0f, nodeCol, 16);
    }

    // 3.5. 破裂リング＆インク飛沫パーティクルの描画
    for (const auto& ring : s_BurstRings) {
        float t = ring.timer / ring.maxTime;
        float r = 20.0f + t * (ring.isPerfect ? 75.0f : 50.0f);
        int alpha = (int)((1.0f - t) * 230.0f);
        ImU32 ringCol = ring.isPerfect
            ? IM_COL32(255, 225, 80, alpha)
            : IM_COL32(100, 240, 255, alpha);
        dl->AddCircle(ToScreen(ring.pos, center, scale), r, ringCol, 32, ring.isPerfect ? 4.5f : 3.0f);
    }
    for (const auto& pt : s_Particles) {
        float t = pt.timer / pt.maxTime;
        int alpha = (int)((1.0f - t) * 220.0f);
        ImU32 pCol = pt.isGold ? IM_COL32(255, 230, 90, alpha) : ((glowCol & 0x00FFFFFF) | (alpha << 24));
        ImVec2 pPos = ToScreen(pt.pos, center, scale);
        dl->AddCircleFilled(pPos, pt.size * (1.0f - t * 0.5f), pCol, 10);
    }

    // 4. 判定ポップアップテキスト
    if (s_JudgePopupTimer > 0.0f && s_LastJudge != CastJudge::NONE) {
        const char* txt = "";
        ImU32 col = IM_COL32(255, 255, 255, 255);
        if (s_LastJudge == CastJudge::PERFECT) {
            txt = "PERFECT!";
            col = IM_COL32(255, 230, 80, 255);
        } else if (s_LastJudge == CastJudge::GOOD) {
            txt = "GOOD";
            col = IM_COL32(100, 240, 255, 255);
        } else {
            txt = "MISS";
            col = IM_COL32(255, 90, 100, 255);
        }
        ImVec2 pos = ToScreen(s_JudgePopupPos, center, scale);
        pos.y -= 38.0f + (0.45f - s_JudgePopupTimer) * 40.0f;
        ImVec2 sz = ImGui::CalcTextSize(txt);
        dl->AddText(ImVec2(pos.x - sz.x * 0.5f, pos.y), col, txt);
    }

    // 5. 上部スペル名・予兆カウント・下部操作ガイド
    const char* headerText = spellLabel;
    if (s_Elapsed < LEAD_IN_SEC) {
        headerText = (s_Elapsed < BEAT_SEC) ? "READY... 2" : "READY... 1";
    }
    ImVec2 titleSz = ImGui::CalcTextSize(headerText);
    dl->AddText(ImVec2(center.x - titleSz.x * 0.5f, center.y - scale - 46.0f), glowCol, headerText);

    const char* hint = "[LMB] RHYTHM HIT    [RMB] CANCEL";
    ImVec2 hintSz = ImGui::CalcTextSize(hint);
    dl->AddText(ImVec2(center.x - hintSz.x * 0.5f, center.y + scale + 32.0f), IM_COL32(230, 235, 245, 210), hint);
}
