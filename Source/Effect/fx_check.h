#pragma once
#include "hit_impact_effect.h"
#include "game_fx.h"
#include "game_constants.h"
#include "renderer.h"
#include "imgui.h"
#include <dxgi.h>
#include <cstdio>

// =================================================================
// 【確認用。新旧の見た目を確認したら、旧実装と一緒に削除する】
// 命中エフェクトと砂埃の新(EffectLib)旧の切替と計測
//   F7: カメラの前に命中エフェクトを出す(押すたびに段階0〜4)
//   F8: 新旧を続けて計測し、fx_bench.txt に書く(約12秒)
//   F9: 新旧の切替(砂埃も一緒に切り替わる。計測は命中エフェクトだけ)
// =================================================================
namespace FxCheck {

inline bool g_UseNew = true;
inline int  g_OldDraws = 0;       // 旧実装が今フレームに呼んだ Draw の回数

inline bool UseNew()    { return g_UseNew; }
inline void CountDraw() { ++g_OldDraws; }

struct State {
    bool   shown = false;
    int    level = 4;
    bool   keyOld[3] = {};
    // 計測
    int    phase = -1;            // -1=計測していない 0=旧 1=新
    int    burst = 0;             // 0=何も出さない(GPUの基準値) 1〜5=8個同時
    int    frame = 0;
    double burstStart = 0.0;
    double drawStart  = 0.0;
    bool   userMode   = true;
    double cpu[2] = {}, gpu[2] = {}, gpuIdle[2] = {}, draws[2] = {};
    int    samples[2] = {}, idleSamples[2] = {};
};
inline State g;

inline double NowMs()
{
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

inline bool Trigger(int index, int vKey)
{
    const bool now = (GetAsyncKeyState(vKey) & 0x8000) != 0 && GetForegroundWindow() == GetWindow();
    const bool hit = now && !g.keyOld[index];
    g.keyOld[index] = now;
    return hit;
}

// カメラの前方 dist、右 side の位置に出す
inline void SpawnAhead(float dist, float side, int level)
{
    XMMATRIX cam = XMMatrixInverse(nullptr, Renderer::GetViewMatrix());
    XMFLOAT3 pos, dir;
    XMStoreFloat3(&pos, cam.r[3] + cam.r[2] * dist + cam.r[0] * side);
    XMStoreFloat3(&dir, XMVector3Normalize(cam.r[2]));
    HitImpactEffect::Spawn(pos, dir, level >= 4 ? 1.0f : Constants::Player::SPIN_STAGE_GUARANTEE[level]);
}

inline void WriteResult()
{
    char adapter[128] = "?";
    Microsoft::WRL::ComPtr<IDXGIDevice>  device;
    Microsoft::WRL::ComPtr<IDXGIAdapter> dxgiAdapter;
    DXGI_ADAPTER_DESC desc = {};
    if (SUCCEEDED(Renderer::GetDevice()->QueryInterface(IID_PPV_ARGS(&device))) &&
        SUCCEEDED(device->GetAdapter(&dxgiAdapter)) && SUCCEEDED(dxgiAdapter->GetDesc(&desc))) {
        WideCharToMultiByte(CP_ACP, 0, desc.Description, -1, adapter, sizeof(adapter), nullptr, nullptr);
    }
    FILE* f = nullptr;
    if (fopen_s(&f, "fx_bench.txt", "a") != 0 || !f) return;
    fprintf(f, "GPU: %s  scene %ux%u  8 hits (level 4)\n", adapter, Renderer::GetSceneWidth(), Renderer::GetSceneHeight());
    for (int i = 0; i < 2; ++i) {
        const double n = g.samples[i] ? g.samples[i] : 1, m = g.idleSamples[i] ? g.idleSamples[i] : 1;
        fprintf(f, "  %s: draw calls %.0f  CPU %.3f ms  GPU %.3f ms (idle %.3f ms)  samples %d\n",
                i ? "new" : "old", g.draws[i] / n, g.cpu[i] / n, g.gpu[i] / n, g.gpuIdle[i] / m, g.samples[i]);
    }
    fclose(f);
}

inline void UpdateBench(double cpuMs)
{
    const int    p   = g.phase;
    const double now = NowMs();
    const float  gpu = Renderer::GetGpuSegmentMs(11);   // 合成の後(命中エフェクト・フェード・ImGui)

    // 出してすぐは数が増えている途中で、GPU時間は2フレーム遅れるので、5〜24フレーム目だけを使う
    if (g.frame >= 5 && g.frame < 25) {
        if (g.burst == 0) { g.gpuIdle[p] += gpu; ++g.idleSamples[p]; }
        else {
            g.cpu[p]   += cpuMs;
            g.gpu[p]   += gpu;
            g.draws[p] += p == 1 ? GameFx::GetStats().drawCalls : g_OldDraws;
            ++g.samples[p];
        }
    }
    ++g.frame;
    if (now - g.burstStart < 1000.0) return;   // 前の回が消えるまで待つ

    g.frame = 0;
    g.burstStart = now;
    if (++g.burst > 5) {
        g.burst = 0;
        if (++g.phase > 1) {
            g.phase  = -1;
            g_UseNew = g.userMode;
            WriteResult();
            return;
        }
        g_UseNew = true;
        return;
    }
    for (int i = 0; i < 8; ++i) SpawnAhead(10.0f, (float)i - 3.5f, 4);
}

// 命中エフェクトの描画の前後で呼ぶ
inline void BeginDraw()
{
    g_OldDraws  = 0;
    g.drawStart = NowMs();
}

inline void EndDraw()
{
    const double cpuMs = NowMs() - g.drawStart;
    if (g.phase >= 0) UpdateBench(cpuMs);

    const bool f7 = Trigger(0, VK_F7), f8 = Trigger(1, VK_F8), f9 = Trigger(2, VK_F9);
    if (f7 || f8 || f9) g.shown = true;
    if (g.phase < 0) {
        if (f9) g_UseNew = !g_UseNew;
        if (f7) { g.level = (g.level + 1) % 5; SpawnAhead(8.0f, 0.0f, g.level); }
        if (f8) {
            const bool mode = g_UseNew;
            const int  level = g.level;
            g = State();
            g.shown = true;
            g.level = level;
            g.userMode = mode;
            g.phase = 0;
            g.burstStart = NowMs();
            g_UseNew = false;
        }
    }
    if (!g.shown) return;
    char text[128];
    sprintf_s(text, "HitImpact/Dust: %s   F7 spawn (level %d)   F8 bench%s   F9 switch",
              g_UseNew ? "NEW" : "OLD", g.level, g.phase >= 0 ? " [running]" : "");
    ImGui::GetForegroundDrawList()->AddText(ImVec2(20.0f, 20.0f), IM_COL32(255, 255, 0, 255), text);
}

} // namespace FxCheck
