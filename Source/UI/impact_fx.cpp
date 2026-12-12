#include "impact_fx.h"
#include "impact_fx_params.h"
#include "fullscreen_fx.h"

using namespace DirectX;

namespace {
    const float DT = 1.0f / 60.0f;

    bool          g_Active = false;
    ImpactFxState g_State  = {};
    ImpactFxCB    g_Params = {};
    FullscreenFx  g_Fx;

    void FxCallback(const ImDrawList*, const ImDrawCmd*)
    {
        g_Fx.Draw("impact_fx_ps.cso", &g_Params, sizeof(g_Params));
    }
}

void ImpactFx::Reset()
{
    g_Active = false;
}

void ImpactFx::Launch()
{
    ImpactFxMath::Clear(g_State);
    g_Active = true;
}

void ImpactFx::Update()
{
    if (g_Active && !ImpactFxMath::Step(g_State, DT)) g_Active = false;
}

void ImpactFx::Track(int index, const XMFLOAT3& pos, float radius, bool alive)
{
    if (!g_Active || index < 0 || index >= IMPACT_BODIES) return;
    ImpactFxMath::Track(g_State.trail[index], pos, radius, alive);
}

void ImpactFx::Impact(const XMFLOAT3& pos, float holdSeconds, float groundY, float groundSlope)
{
    if (g_Active) ImpactFxMath::Impact(g_State, pos, holdSeconds, groundY, groundSlope);
}

void ImpactFx::Spark(const XMFLOAT3& pos, float size, bool water)
{
    if (g_Active) ImpactFxMath::AddSpark(g_State, pos, size, water);
}

void ImpactFx::Draw()
{
    if (!g_Active) return;
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    if (display.x <= 1.0f || display.y <= 1.0f) return;

    g_Params = ImpactFxMath::Build(g_State, Renderer::GetViewMatrix(), Renderer::GetProjectionMatrix(), display.x, display.y);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();   // ロゴや文字より奥に描く
    dl->AddCallback(FxCallback, nullptr);
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

void ImpactFx::Release()
{
    g_Active = false;
    g_Fx.Release();
}
