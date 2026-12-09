#include "title_stage_fx.h"
#include "title_logo.h"
#include "renderer.h"
#include "imgui/imgui.h"
#include <cmath>
#include <algorithm>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace {
    const int   EDGES          = 10;      // 星の辺の数
    const int   SEG            = 12;      // 1辺の分割数
    const int   MAX_PARTICLES  = 96;
    const float DRAW_TIME      = 1.6f;    // 星を一筆で描く秒数
    const float DT             = 1.0f / 60.0f;

    const ImU32 COL_INK    = IM_COL32(21, 16, 31, 235);
    const ImU32 COL_CYAN   = IM_COL32(53, 230, 242, 255);
    const ImU32 COL_YELLOW = IM_COL32(255, 226, 61, 255);

    struct Particle { float x, y, vx, vy, life, maxLife; };

    float    s_Time = 0.0f;
    float    s_Rush = 0.0f;               // 集中線の強さ
    float    s_Vignette = 0.0f;           // 四隅の暗さ
    float    s_ImpactT = -1.0f;           // 着弾からの経過秒（負=なし）
    float    s_ImpactX = 0.5f, s_ImpactY = 0.5f;
    float    s_Wipe = 0.0f;               // 星形ワイプの進み
    float    s_WipeX = 0.5f, s_WipeY = 0.5f;
    float    s_Orb  = 0.0f;               // 星の周上の位置（辺単位 0〜EDGES）
    Particle s_Particles[MAX_PARTICLES] = {};
    int      s_Next = 0;
    unsigned s_Seed = 1;

    float Rand01()
    {
        s_Seed = s_Seed * 1103515245u + 12345u;
        return (float)((s_Seed >> 16) & 0x7fff) / 32767.0f;
    }

    // 星の頂点（偶数=外側, 奇数=内側）
    ImVec2 Vertex(int i, float sw, float sh)
    {
        i %= EDGES;
        const float r = sh * ((i % 2 == 0) ? 0.32f : 0.19f);
        const float a = -1.5708f + 6.2832f * (float)i / (float)EDGES + 0.06f * sinf((float)i * 2.7f);
        return ImVec2(sw * 0.73f + cosf(a) * r * 1.12f, sh * 0.34f + sinf(a) * r);
    }

    // 星の周上の点。各辺は2次ベジェ曲線（t は辺単位）
    ImVec2 PathPoint(float t, float sw, float sh)
    {
        const int   e = (int)t;
        const float u = t - (float)e;
        const ImVec2 a = Vertex(e, sw, sh);
        const ImVec2 b = Vertex(e + 1, sw, sh);
        const float bend = (e % 2 == 0) ? 0.10f : -0.10f;
        const ImVec2 c((a.x + b.x) * 0.5f - (b.y - a.y) * bend, (a.y + b.y) * 0.5f + (b.x - a.x) * bend);
        const float v = 1.0f - u;
        return ImVec2(v * v * a.x + 2.0f * v * u * c.x + u * u * b.x,
                      v * v * a.y + 2.0f * v * u * c.y + u * u * b.y);
    }

    // ---- 星形ワイプ（Shaders/title_wipe_ps.hlsl で描く）----
    // 星が画面の隅まで覆う大きさの計算に使う「星の内接円 / 外半径」。シェーダーの STAR_INNER=0.5, STAR_ROUND=0.05 と対応
    const float WIPE_INRADIUS = 0.4705f;
    const float WIPE_MARGIN   = 1.05f;    // 画面を覆い切る余裕
    // 3枚の星が出るタイミングのずれ（ワイプ全体を1としたときの割合。大きいほど星が間延びして見える）
    // ワイプ全体の速さは title_throw.cpp の WIPE_TIME(秒)で変える
    const float WIPE_STAGGER  = 0.12f;
    const float WIPE_SPAN     = 1.0f - 2.0f * WIPE_STAGGER;   // 1枚の星が広がり切るまで

    struct WipeCB {
        float p0[4];   // 水色/黄/濃紺の星の外半径(px), ワイプの進み
        float p1[4];   // 中心 x, y (px), 画面倍率, -
        float p2[4];   // 各星の回転(rad)
    };
    WipeCB s_WipeCB = {};

    ComPtr<ID3D11VertexShader>      s_WipeVS;
    ComPtr<ID3D11PixelShader>       s_WipePS;
    ComPtr<ID3D11Buffer>            s_WipeConst;
    ComPtr<ID3D11DepthStencilState> s_WipeDepthOff;

    void CreateWipeResources()
    {
        ID3D11Device* device = Renderer::GetDevice();
        if (!device) return;
        Renderer::CreateVertexShader(s_WipeVS.ReleaseAndGetAddressOf(), nullptr, Renderer::ResolveShaderPath("postEffect_vs.cso").c_str());
        Renderer::CreatePixelShader(s_WipePS.ReleaseAndGetAddressOf(), Renderer::ResolveShaderPath("title_wipe_ps.cso").c_str());

        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = sizeof(WipeCB);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device->CreateBuffer(&bd, nullptr, s_WipeConst.ReleaseAndGetAddressOf());

        D3D11_DEPTH_STENCIL_DESC dsd = {};
        dsd.DepthEnable = FALSE;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        device->CreateDepthStencilState(&dsd, s_WipeDepthOff.ReleaseAndGetAddressOf());
    }

    // ImGui の描画の途中で星形ワイプを描く（全画面の三角形 1 枚）
    void WipeCallback(const ImDrawList*, const ImDrawCmd*)
    {
        if (!s_WipeVS || !s_WipePS || !s_WipeConst) return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        D3D11_RECT full = { 0, 0, (LONG)Renderer::GetScreenWidth(), (LONG)Renderer::GetScreenHeight() };
        ctx->RSSetScissorRects(1, &full);
        ctx->UpdateSubresource(s_WipeConst.Get(), 0, nullptr, &s_WipeCB, 0, 0);

        float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(Renderer::GetBlendState(), bf, 0xffffffff);
        ctx->OMSetDepthStencilState(s_WipeDepthOff.Get(), 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->VSSetShader(s_WipeVS.Get(), nullptr, 0);
        ctx->PSSetShader(s_WipePS.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(6, 1, s_WipeConst.GetAddressOf());
        ctx->Draw(3, 0);
        ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
    }

    // ImGui の描画の途中でロゴを描く（ロゴを星より手前にするため）
    void LogoCallback(const ImDrawList*, const ImDrawCmd*)
    {
        D3D11_RECT full = { 0, 0, (LONG)Renderer::GetScreenWidth(), (LONG)Renderer::GetScreenHeight() };
        Renderer::GetDeviceContext()->RSSetScissorRects(1, &full);
        TitleLogo::Draw();
    }

    void DrawSpeedLines(ImDrawList* dl, float sw, float sh)
    {
        const int   count = 56 + (int)(44.0f * s_Rush);
        const float cx = sw * 0.5f, cy = sh * 0.5f;
        const float reach = sqrtf(cx * cx + cy * cy);
        const int   step = (int)((std::max)(0.0f, s_Time) * (12.0f + 24.0f * s_Rush));   // コマ送り風にちらつかせる
        // 起動直後はわずかに強く、その後は控えめにする（起動直後の強さは最大の2割）
        const float boost = (std::max)(0.2f * (1.0f - std::clamp((s_Time - 0.6f) / 1.4f, 0.0f, 1.0f)), s_Rush);
        for (int i = 0; i < count; ++i) {
            const float h = sinf((float)(i * 127 + step * 31) * 12.9898f) * 43758.5453f;
            const float r = h - floorf(h);
            const float a = 6.2832f * ((float)i + r * 0.8f) / (float)count;
            const float inner = reach * (0.80f + 0.20f * r - 0.30f * boost);
            const float half = 0.004f + 0.006f * r;
            const int   alpha = (int)(60.0f + 130.0f * boost);
            dl->AddTriangleFilled(
                ImVec2(cx + cosf(a) * inner, cy + sinf(a) * inner),
                ImVec2(cx + cosf(a - half) * reach * 1.1f, cy + sinf(a - half) * reach * 1.1f),
                ImVec2(cx + cosf(a + half) * reach * 1.1f, cy + sinf(a + half) * reach * 1.1f),
                IM_COL32(255, 255, 255, alpha));
        }
    }
}

void TitleStageFx::Start()
{
    s_Time = -0.5f;
    s_Rush = 0.0f; s_Vignette = 0.0f; s_ImpactT = -1.0f; s_Wipe = 0.0f;
    s_Orb  = 0.0f;
    s_Next = 0;
    for (Particle& p : s_Particles) p.life = 0.0f;
    CreateWipeResources();
}

void TitleStageFx::Stop()
{
    s_WipeVS.Reset();
    s_WipePS.Reset();
    s_WipeConst.Reset();
    s_WipeDepthOff.Reset();
}

void TitleStageFx::SetRush(float k) { s_Rush = k; }
void TitleStageFx::SetVignette(float k) { s_Vignette = k; }
void TitleStageFx::Impact(float nx, float ny) { s_ImpactT = 0.0f; s_ImpactX = nx; s_ImpactY = ny; }
void TitleStageFx::SetWipe(float u, float nx, float ny) { s_Wipe = u; s_WipeX = nx; s_WipeY = ny; }

void TitleStageFx::Skip()
{
    if (s_Time < DRAW_TIME) s_Time = DRAW_TIME;
}

void TitleStageFx::Update(int selectedIndex)
{
    s_Time += DT;
    if (s_ImpactT >= 0.0f) s_ImpactT += DT;
    const float sw = (float)Renderer::GetScreenWidth();
    const float sh = (float)Renderer::GetScreenHeight();

    if (s_Time < DRAW_TIME) {
        const float u = std::clamp(s_Time / DRAW_TIME, 0.0f, 1.0f);
        s_Orb = (float)EDGES * u;
    } else {
        // 選択項目ごとの外側の頂点へ、近い向きに回り込む
        const float target = (float)(2 + selectedIndex * 2);
        float diff = target - s_Orb;
        diff -= (float)EDGES * floorf(diff / (float)EDGES + 0.5f);
        s_Orb += diff * 0.14f;
        s_Orb -= (float)EDGES * floorf(s_Orb / (float)EDGES);
    }

    for (Particle& p : s_Particles) {
        if (p.life <= 0.0f) continue;
        p.life -= DT;
        p.x += p.vx * DT;
        p.y += p.vy * DT;
        p.vy += sh * 0.12f * DT;
    }

    if (s_Time > 0.0f) {
        const ImVec2 o = PathPoint(fmodf(s_Orb, (float)EDGES), sw, sh);
        const float life = 0.4f + 0.5f * Rand01();
        Particle& p = s_Particles[s_Next];
        s_Next = (s_Next + 1) % MAX_PARTICLES;
        p.x = o.x; p.y = o.y;
        p.vx = (Rand01() - 0.5f) * sh * 0.16f;
        p.vy = (Rand01() - 0.7f) * sh * 0.16f;
        p.life = p.maxLife = life;
    }
}

void TitleStageFx::Draw()
{
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float sw = ImGui::GetIO().DisplaySize.x;
    const float sh = ImGui::GetIO().DisplaySize.y;
    const float unit = sh / 900.0f;

    DrawSpeedLines(dl, sw, sh);

    ImDrawList* fg = ImGui::GetForegroundDrawList();

    // 画面の四隅を暗くする（溜めの緊張感）
    if (s_Vignette > 0.01f) {
        const int a = (int)(170.0f * std::clamp(s_Vignette, 0.0f, 1.0f));
        const ImU32 dark = IM_COL32(10, 6, 20, a), clear = IM_COL32(10, 6, 20, 0);
        const float bw = sw * 0.20f, bh = sh * 0.26f;
        fg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(bw, sh), dark, clear, clear, dark);
        fg->AddRectFilledMultiColor(ImVec2(sw - bw, 0.0f), ImVec2(sw, sh), clear, dark, dark, clear);
        fg->AddRectFilledMultiColor(ImVec2(0.0f, 0.0f), ImVec2(sw, bh), dark, dark, clear, clear);
        fg->AddRectFilledMultiColor(ImVec2(0.0f, sh - bh), ImVec2(sw, sh), clear, clear, dark, dark);
    }

    // 着弾: 白い閃光 → とげとげの火花 → 広がる衝撃リング
    if (s_ImpactT >= 0.0f) {
        const float t = s_ImpactT;
        const ImVec2 c(s_ImpactX * sw, s_ImpactY * sh);
        if (t < 0.22f) {
            const float f = 1.0f - t / 0.22f;
            fg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(sw, sh), IM_COL32(255, 255, 255, (int)(255.0f * f * f)));
        }
        if (t < 0.34f) {
            const float k = std::clamp(t / 0.06f, 0.0f, 1.0f);
            const float fade = 1.0f - std::clamp((t - 0.12f) / 0.22f, 0.0f, 1.0f);
            const int spikes = 14;
            for (int i = 0; i < spikes; ++i) {
                const float a = 6.2832f * (float)i / (float)spikes + 0.2f;
                const float len = sh * ((i % 2) ? 0.15f : 0.32f) * k;
                const float w = 0.11f;
                const ImVec2 tip(c.x + cosf(a) * len, c.y + sinf(a) * len);
                const ImVec2 l(c.x + cosf(a - w) * len * 0.16f, c.y + sinf(a - w) * len * 0.16f);
                const ImVec2 r(c.x + cosf(a + w) * len * 0.16f, c.y + sinf(a + w) * len * 0.16f);
                const ImVec2 tip2(c.x + cosf(a) * len * 1.12f, c.y + sinf(a) * len * 1.12f);
                fg->AddTriangleFilled(tip2, ImVec2(l.x - 3.0f * unit, l.y), ImVec2(r.x + 3.0f * unit, r.y), IM_COL32(21, 16, 31, (int)(235.0f * fade)));
                fg->AddTriangleFilled(tip, l, r, IM_COL32(255, 255, 255, (int)(255.0f * fade)));
            }
        }
        if (t < 0.5f) {
            const float p = t / 0.5f;
            const float e = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);
            const float radius = sh * (0.04f + 0.55f * e);
            const float thick = (26.0f * (1.0f - p) + 2.0f) * unit;
            const int a = (int)(255.0f * (1.0f - p));
            fg->AddCircle(c, radius, IM_COL32(255, 255, 255, a), 48, thick);
            fg->AddCircle(c, radius * 0.82f, IM_COL32(53, 230, 242, a), 48, thick * 0.5f);
        }
    }

    // ---- 星の軌跡（黒の太線 → 色線）----
    const float drawn = (float)EDGES * std::clamp(s_Time / DRAW_TIME, 0.0f, 1.0f);
    if (drawn > 0.0f) {
        ImVec2 pts[EDGES * SEG + 1];
        const int n = (std::min)((int)(drawn * SEG), EDGES * SEG);
        for (int i = 0; i <= n; ++i) {
            const float t = (std::min)((float)i / (float)SEG, (float)EDGES - 0.0001f);
            pts[i] = PathPoint(t, sw, sh);
        }
        dl->AddPolyline(pts, n + 1, COL_INK, 0, 20.0f * unit);
        // 辺ごとに水色と黄色を交互に
        for (int e = 0; e * SEG < n; ++e) {
            const int len = (std::min)(SEG, n - e * SEG) + 1;
            dl->AddPolyline(pts + e * SEG, len, (e % 4 < 2) ? COL_CYAN : COL_YELLOW, 0, 9.0f * unit);
        }
    }

    // ---- ロゴ ----
    dl->AddCallback(LogoCallback, nullptr);
    dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);

    // ---- 光の粒子 ----
    int index = 0;
    for (const Particle& p : s_Particles) {
        ++index;
        if (p.life <= 0.0f) continue;
        const float k = p.life / p.maxLife;
        const float r = (2.0f + 5.0f * k) * unit;
        const ImU32 col = (index % 2) ? IM_COL32(255, 240, 150, (int)(255 * k)) : IM_COL32(160, 245, 255, (int)(255 * k));
        dl->AddQuadFilled(ImVec2(p.x, p.y - r), ImVec2(p.x + r * 0.55f, p.y),
                          ImVec2(p.x, p.y + r), ImVec2(p.x - r * 0.55f, p.y), col);
    }

    // ---- 光の玉と、拍に合わせて広がるリング ----
    if (s_Time > 0.0f) {
        const ImVec2 o = PathPoint(fmodf(s_Orb, (float)EDGES), sw, sh);
        const float beat = fmodf(s_Time, 0.6f) / 0.6f;
        dl->AddCircle(o, (14.0f + 30.0f * beat) * unit, IM_COL32(255, 255, 255, (int)(220 * (1.0f - beat))), 32, 3.0f * unit);
        dl->AddCircleFilled(o, 20.0f * unit, IM_COL32(255, 226, 61, 90), 24);
        dl->AddCircleFilled(o, 11.0f * unit, IM_COL32(255, 255, 255, 255), 24);
    }

    // ---- 星形ワイプ（水色 → 黄色 → 濃紺の順に広がって画面を覆う。描画はシェーダー）----
    if (s_Wipe > 0.001f) {
        if (s_WipeVS && s_WipePS && s_WipeConst) {
            const float cx = s_WipeX * sw, cy = s_WipeY * sh;
            const float dx = (std::max)(cx, sw - cx), dy = (std::max)(cy, sh - cy);
            const float need = sqrtf(dx * dx + dy * dy) / WIPE_INRADIUS * WIPE_MARGIN;   // 星の内接円が画面の隅に届く大きさ
            for (int layer = 0; layer < 3; ++layer) {
                const float p = std::clamp((s_Wipe - WIPE_STAGGER * (float)layer) / WIPE_SPAN, 0.0f, 1.0f);
                const float e = 1.0f - (1.0f - p) * (1.0f - p);          // 出だしは勢いよく、だんだんゆっくり
                s_WipeCB.p0[layer] = (p > 0.001f) ? need * e : 0.0f;
                s_WipeCB.p2[layer] = 1.2f * (1.0f - e) + 0.3f * (float)layer - 1.5708f;
            }
            s_WipeCB.p0[3] = s_Wipe;
            s_WipeCB.p1[0] = cx; s_WipeCB.p1[1] = cy; s_WipeCB.p1[2] = unit;
            fg->AddCallback(WipeCallback, nullptr);
            fg->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        } else {
            // シェーダーが使えない時の代わり: 濃紺で画面を覆うだけ（場面転換が止まらないように）
            fg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(sw, sh), IM_COL32(21, 16, 31, (int)(255.0f * std::clamp(s_Wipe * 1.5f, 0.0f, 1.0f))));
        }
    }
}
