#include "editor_app.h"
#include "fx/effect_json.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

// ノートPCでは専用GPUを優先する
extern "C" {
    __declspec(dllexport) DWORD NvOptimusEnablement = 1;
    __declspec(dllexport) int   AmdPowerXpressRequestHighPerformance = 1;
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
    ComPtr<ID3D11Device>           g_Device;
    ComPtr<ID3D11DeviceContext>    g_Context;
    ComPtr<IDXGISwapChain>         g_SwapChain;
    ComPtr<ID3D11RenderTargetView> g_Target;
    EditorApp*                     g_App = nullptr;
    UINT                           g_NewW = 0, g_NewH = 0;

    // エフェクトの描画にかかった GPU 時間。結果は数フレーム遅れで読む
    class GpuTimer {
    public:
        bool Init(ID3D11Device* dev)
        {
            for (Slot& s : m_Slots) {
                D3D11_QUERY_DESC q = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
                if (FAILED(dev->CreateQuery(&q, &s.disjoint))) return false;
                q.Query = D3D11_QUERY_TIMESTAMP;
                if (FAILED(dev->CreateQuery(&q, &s.begin)) || FAILED(dev->CreateQuery(&q, &s.end))) return false;
            }
            return true;
        }
        void Begin(ID3D11DeviceContext* c)
        {
            Slot& s = m_Slots[m_Index];
            if (s.used) Read(c, s);
            c->Begin(s.disjoint.Get());
            c->End(s.begin.Get());
        }
        void End(ID3D11DeviceContext* c)
        {
            Slot& s = m_Slots[m_Index];
            c->End(s.end.Get());
            c->End(s.disjoint.Get());
            s.used  = true;
            m_Index = (m_Index + 1) % COUNT;
        }
        float Ms() const { return m_Ms; }

    private:
        static const int COUNT = 4;
        struct Slot { ComPtr<ID3D11Query> disjoint, begin, end; bool used = false; };
        void Read(ID3D11DeviceContext* c, Slot& s)
        {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
            UINT64 a, b;
            if (c->GetData(s.disjoint.Get(), &dj, sizeof(dj), 0) != S_OK || dj.Disjoint) return;
            if (c->GetData(s.begin.Get(), &a, sizeof(a), 0) != S_OK || c->GetData(s.end.Get(), &b, sizeof(b), 0) != S_OK) return;
            m_Ms += ((float)((double)(b - a) * 1000.0 / (double)dj.Frequency) - m_Ms) * 0.1f;   // ちらつかないようにならす
        }
        Slot  m_Slots[COUNT];
        int   m_Index = 0;
        float m_Ms = 0.0f;
    };

    bool CreateTarget()
    {
        ComPtr<ID3D11Texture2D> back;
        return SUCCEEDED(g_SwapChain->GetBuffer(0, IID_PPV_ARGS(&back)))
            && SUCCEEDED(g_Device->CreateRenderTargetView(back.Get(), nullptr, &g_Target));
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
        switch (msg) {
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) { g_NewW = LOWORD(lp); g_NewH = HIWORD(lp); }
            return 0;
        case WM_CLOSE:
            if (g_App) g_App->RequestClose(); else DestroyWindow(hwnd);   // 未保存なら確認する
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcA(hwnd, msg, wp, lp);
    }

    // exe の場所から上へたどり、プロジェクトのルートをカレントフォルダにする
    bool MoveToProjectRoot()
    {
        char path[MAX_PATH];
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::error_code ec;
        for (fs::path p = fs::path(path).parent_path(); !p.empty(); p = p.parent_path()) {
            if (fs::exists(p / "EffectLib/Shaders", ec) && fs::exists(p / "Assets", ec)) {
                fs::create_directories(p / "Assets/effect", ec);
                return SetCurrentDirectoryW(p.c_str()) != 0;
            }
            if (p == p.parent_path()) break;
        }
        return false;
    }

    // -selftest: 全 JSON の往復とシェーダー読込、同じシードで同じ結果になることを調べる。戻り値 = 失敗の数
    int SelfTest()
    {
        ComPtr<ID3D11Device> dev;
        ComPtr<ID3D11DeviceContext> ctx;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return 1;
        fx::EffectSystem system;
        if (!system.Init(dev.Get(), ctx.Get(), "")) return 1;

        int failed = 0, tested = 0;
        for (const auto& e : fs::directory_iterator("Assets/effect")) {
            if (e.path().extension() != ".json") continue;
            ++tested;
            fx::EffectDef a, b;
            if (!fx::LoadEffect(e.path().string(), a) || !fx::ParseEffect(fx::ToJson(a), b) || fx::ToJson(a) != fx::ToJson(b)) { ++failed; continue; }
            if (!system.Register(a)) ++failed;
            for (int l = 0; l < (int)a.layers.size(); ++l) {
                fx::Instance x[512], y[512];
                const fx::PlayParams p;
                const int n = fx::BuildInstances(a.layers[l], l, p, 7, 0.1f, x, 512);
                if (n != fx::BuildInstances(b.layers[l], l, p, 7, 0.1f, y, 512) || memcmp(x, y, sizeof(fx::Instance) * n) != 0) ++failed;
            }
        }
        // 全シェーダーがソースからコンパイルでき、差し替えられる。壊れたコードでは前のものが残る
        for (const auto& e : fs::directory_iterator("EffectLib/Shaders")) {
            if (e.path().extension() != ".hlsl") continue;
            const std::string name = e.path().stem().string();
            std::vector<unsigned char> code;
            std::string error;
            if (!ShaderWatcher::Compile(name, code, error) || !system.ReplaceShader(name, code)) { ++failed; continue; }
            code.resize(code.size() / 2);
            if (system.ReplaceShader(name, code)) ++failed;
            if (name != fx::EffectSystem::VERTEX_SHADER && !system.GetShaders().Find(name)->ps) ++failed;
        }
        PostPreview post;
        if (!post.Init(dev.Get()) || !post.Begin(ctx.Get(), 64.0f, 64.0f)) ++failed;
        return tested == 0 ? 1 : failed;
    }
}

int APIENTRY WinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE, _In_ LPSTR cmd, _In_ int)
{
    if (!MoveToProjectRoot()) {
        if (!strstr(cmd, "-selftest")) MessageBoxA(nullptr, "Project folder (EffectLib/Shaders) not found.", "EffectEditor", MB_ICONERROR);
        return 1;
    }
    if (strstr(cmd, "-selftest")) return SelfTest();

    ImGui_ImplWin32_EnableDpiAwareness();
    WNDCLASSEXA wc = { sizeof(wc) };
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "EffectEditor";
    RegisterClassExA(&wc);

    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    RECT work;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
    const int w = (std::min)((int)(1600 * scale), (int)(work.right - work.left)), h = (std::min)((int)(900 * scale), (int)(work.bottom - work.top));
    HWND hwnd = CreateWindowExA(0, wc.lpszClassName, "Effect Editor", WS_OVERLAPPEDWINDOW,
                                work.left + (work.right - work.left - w) / 2, work.top + (work.bottom - work.top - h) / 2, w, h,
                                nullptr, nullptr, inst, nullptr);
    if (!hwnd) return 1;

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount       = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow      = hwnd;
    sd.SampleDesc.Count  = 1;
    sd.Windowed          = TRUE;
    sd.SwapEffect        = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                             &sd, &g_SwapChain, &g_Device, nullptr, &g_Context)) || !CreateTarget()) return 1;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;      // 配置は固定なので保存しない(ゲームの imgui.ini を上書きしないため)
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().WindowRounding = 0.0f;
    ImGui::GetStyle().FrameRounding  = 3.0f;
    for (const char* font : { "C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\meiryo.ttc" }) {
        std::error_code ec;
        if (fs::exists(font, ec) && io.Fonts->AddFontFromFileTTF(font, 16.0f * scale, nullptr, io.Fonts->GetGlyphRangesJapanese())) break;
    }
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_Device.Get(), g_Context.Get());

    auto app = std::make_unique<EditorApp>();
    GpuTimer timer;
    int result = 0;
    if (app->Init(g_Device.Get(), g_Context.Get(), scale) && timer.Init(g_Device.Get())) {
        g_App = app.get();
        ShowWindow(hwnd, SW_SHOWDEFAULT);

        auto last = std::chrono::steady_clock::now();
        for (bool run = true; run;) {
            MSG msg;
            while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
                if (msg.message == WM_QUIT) run = false;
            }
            if (!run || app->ShouldClose()) break;
            app->PollShaders();
            if (IsIconic(hwnd)) { Sleep(30); last = std::chrono::steady_clock::now(); continue; }
            if (g_NewW && g_NewH) {
                g_Target.Reset();
                if (FAILED(g_SwapChain->ResizeBuffers(0, g_NewW, g_NewH, DXGI_FORMAT_UNKNOWN, 0)) || !CreateTarget()) { result = 1; break; }
                g_NewW = g_NewH = 0;
            }
            const auto now = std::chrono::steady_clock::now();
            const float dt = (std::min)(std::chrono::duration<float>(now - last).count(), 0.1f);
            last = now;

            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();
            app->SetGpuMs(timer.Ms());
            app->Update(dt);
            const D3D11_VIEWPORT vp = app->SceneViewport();
            ImGui::Render();

            g_Context->RSSetViewports(1, &vp);
            g_Context->OMSetRenderTargets(1, g_Target.GetAddressOf(), nullptr);
            const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            g_Context->ClearRenderTargetView(g_Target.Get(), black);
            app->BeginScene(g_Target.Get(), vp);
            timer.Begin(g_Context.Get());
            app->DrawEffect();
            timer.End(g_Context.Get());
            app->EndScene();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            g_SwapChain->Present(1, 0);
        }
    } else {
        MessageBoxA(hwnd, "Init failed. Build the solution first (fx_*.cso are required).", "EffectEditor", MB_ICONERROR);
        result = 1;
    }

    g_App = nullptr;
    app.reset();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    DestroyWindow(hwnd);
    return result;
}
