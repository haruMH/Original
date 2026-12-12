#include "spell_demo.h"
#include "spell_fx_params.h"
#include "fullscreen_fx.h"
#include "sound_manager.h"
#include <cmath>
#include <algorithm>

namespace {
    const float DT          = 1.0f / 60.0f;
    const float NOTE_TIME[3] = { 1.0f, 1.5f, 2.0f };   // 角に着く時刻(秒)
    const float PERFECT_SEC = 0.08f;
    const float GOOD_SEC    = 0.16f;
    const float AUTO_SEC    = 0.03f;                   // 叩かれないときに自動で成功する遅れ
    const float PITCH[3]    = { 1.0f, 1.26f, 1.50f };

    bool         g_Active = false;
    SpellFxState g_State  = {};
    SpellFxCB    g_Params = {};

    FullscreenFx g_Fx;

    // ImGui の描画の途中で全画面の三角形を描く
    void FxCallback(const ImDrawList*, const ImDrawCmd*)
    {
        g_Fx.Draw("spell_fx_ps.cso", &g_Params, sizeof(g_Params));
    }

    // 中央ぞろえの文字(影つき)
    void Caption(ImDrawList* dl, const char* text, float x, float y, float size, ImU32 color, float alpha)
    {
        ImFont* font = ImGui::GetFont();
        const ImVec2 sz = font->CalcTextSizeA(size, 10000.0f, 0.0f, text);
        const ImVec2 p(x - sz.x * 0.5f, y - sz.y * 0.5f);
        const ImU32 shadow = IM_COL32(14, 8, 34, (int)(200.0f * alpha));
        for (int i = 0; i < 8; ++i) {
            const float a = 0.785398f * (float)i;
            dl->AddText(font, size, ImVec2(p.x + cosf(a) * size * 0.07f, p.y + sinf(a) * size * 0.07f), shadow, text);
        }
        dl->AddText(font, size, p, (color & 0x00FFFFFF) | ((ImU32)(255.0f * alpha) << IM_COL32_A_SHIFT), text);
    }
}

void SpellDemo::Start()
{
    g_State = SpellFxState();
    for (int i = 0; i < 3; ++i) {
        g_State.noteTime[i] = NOTE_TIME[i];
        g_State.judgedAt[i] = -1.0f;
    }
    g_State.releaseAt = -1.0f;
    g_State.anchorX = 0.3f;
    g_State.anchorY = 0.5f;
    g_Active = true;
}

void SpellDemo::Update(bool hit)
{
    if (!g_Active) return;
    g_State.time += DT;

    if (g_State.releaseAt >= 0.0f) {
        if (g_State.time - g_State.releaseAt > SpellFx::RELEASE_TIME) g_Active = false;
        return;
    }
    const int next = g_State.next;
    if (next >= 3) return;

    const float diff = g_State.time - NOTE_TIME[next];
    if (!(hit && diff >= -GOOD_SEC) && diff < AUTO_SEC) return;   // 早すぎる入力は無視

    const bool perfect = !hit || fabsf(diff) <= PERFECT_SEC;
    g_State.judgedAt[next] = g_State.time;
    g_State.perfect[next] = perfect;
    g_State.next = next + 1;
    SoundManager::PlaySE(perfect ? SoundID::SE_PARRY : SoundID::SE_DECIDE, 1.0f, PITCH[next]);
}

void SpellDemo::Cast()
{
    if (g_Active && g_State.releaseAt < 0.0f) g_State.releaseAt = g_State.time;
}

void SpellDemo::Stop()
{
    g_Active = false;
}

void SpellDemo::SetAnchor(float nx, float ny)
{
    g_State.anchorX = nx;
    g_State.anchorY = ny;
}

float SpellDemo::NoteTime(int index)
{
    return NOTE_TIME[(std::max)(0, (std::min)(2, index))];
}

void SpellDemo::Draw()
{
    if (!g_Active) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) return;

    g_Params = SpellFx::Build(g_State, display.x, display.y);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddCallback(FxCallback, nullptr);
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);

    if (g_State.releaseAt >= 0.0f) return;
    const float unit = display.y / 900.0f;
    const float fs = ImGui::GetFontSize();

    // 直近の判定
    const int last = g_State.next - 1;
    if (last >= 0) {
        const float age = g_State.time - g_State.judgedAt[last];
        if (age < 0.45f) {
            const bool perfect = g_State.perfect[last];
            const float alpha = (age < 0.32f) ? 1.0f : 1.0f - (age - 0.32f) / 0.13f;
            const float size = fs * 1.7f * (1.0f + (std::max)(0.0f, 0.10f - age) * 3.0f);
            const float x = g_Params.hit[last][0];
            const float y = g_Params.hit[last][1] - (56.0f + age * 60.0f) * unit;
            Caption(dl, perfect ? "P E R F E C T" : "G O O D", x, y, size,
                    perfect ? IM_COL32(255, 224, 130, 255) : IM_COL32(140, 235, 255, 255), alpha);
        }
    }
    Caption(dl, (const char*)u8"輪が重なる瞬間にクリック", display.x * SpellFx::CENTER_X, display.y * 0.91f,
            fs * 1.15f, IM_COL32(255, 255, 255, 255), SpellFx::Saturate(g_State.time / 0.4f));
}

void SpellDemo::Release()
{
    g_Active = false;
    g_Fx.Release();
}
