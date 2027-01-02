#include "editor_app.h"
#include "pose_editor.h"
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

        // 姿勢: JSON の往復で値が変わらず、全部の動きが最後まで計算できる
        static PoseParams a, b;                                     // 大きいので、スタックに置かない
        static const PoseParams initial;
        for (const PoseField& f : PoseFields()) for (int i = 0; i < f.Count(); ++i) f.Get(a)[i] = (f.min + f.max * 2.0f) / 3.0f;
        a.parry.count = (float)PoseParams::Parry::MAX_KEYS;
        for (int k = 0; k < PoseParams::Parry::MAX_KEYS; ++k) {
            a.parry.keys[k].frame = 1.0f + 6.0f * k;
            for (const PoseField& f : ParryKeyFields(k)) for (int i = 0; i < f.Count(); ++i) f.Get(a)[i] = (f.min + f.max * 2.0f) / 3.0f;
        }
        for (int n = 0; n < TRACK_COUNT; ++n) {
            a.tracks[n].count = (float)PoseParams::Parry::MAX_KEYS;
            for (int k = 0; k < PoseParams::Parry::MAX_KEYS; ++k) {
                a.tracks[n].keys[k].frame = 1.0f + 2.0f * k;
                for (const PoseField& f : TrackKeyFields(n, k)) for (int i = 0; i < f.Count(); ++i) f.Get(a)[i] = (f.min + f.max * 2.0f) / 3.0f;
            }
        }
        if (!ParsePose(PoseToJson(a), b) || memcmp(&a, &b, sizeof(a)) != 0) ++failed;
        if (ParsePose("{\"run\":{\"lean\":\"x\"}}", b) || ParsePose("{\"run\":", b) || ParsePose("{\"run\":{\"lean\":99}}", b) || memcmp(&a, &b, sizeof(a)) != 0) ++failed;
        std::error_code ec;
        if (fs::exists("Assets/anim/player_pose.json", ec) && !LoadPose("Assets/anim/player_pose.json", b)) ++failed;
        PoseEditor pose;
        if (!pose.Init(dev.Get(), ctx.Get(), 1.0f)) return failed + 1;
        pose.SetKeyMode(false);                                     // まず、動き全体の数値を調べる
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) {
            pose.SelectMotion(m);
            for (const PoseParams* p : { &initial, (const PoseParams*)&a }) {       // 初期値と、端に寄せた値
                pose.SetParams(*p);
                pose.Seek(1000);
                if (!pose.CheckPose()) ++failed;
            }
        }
        // 体の点を引っ張ると、数値の逆算で点が近づく
        int dragged = 0;
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) for (int h = 0; h < PoseEditor::HandleCount(); ++h) for (int axis : { 0, 1, 2 }) {
            if (axis == 0 && strcmp(PoseEditor::HandleName(h), "腰") != 0) continue;
            pose.SelectMotion(m);
            pose.SetParams(initial);
            pose.Seek(PoseEditor::TestFrame(m));
            const bool foot = strstr(PoseEditor::HandleName(h), "足") != nullptr;
            const int  knee = foot ? h - 2 : h;                                 // 点の並びは 右膝・左膝・右足・左足
            const DirectX::XMFLOAT3 k = pose.PointOf(knee), f = pose.PointOf(h);
            const float rest = pose.TryDrag(h, axis, 0.05f);
            if (rest < 0.0f) continue;
            ++dragged;
            if (foot) {                                                         // 足だけが動き、膝はその場に残る
                const auto far_ = [](const DirectX::XMFLOAT3& a, const DirectX::XMFLOAT3& b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
                const float slip = far_(k, pose.PointOf(knee)), moved = far_(f, pose.PointOf(h));
                if (slip > 0.003f || (axis == 2 && moved < 0.03f)) { printf("foot: motion %d %s axis %d knee %.4f foot %.4f\n", m, PoseEditor::HandleName(h), axis, slip, moved); ++failed; }
                if (axis != 0) {                                                // Shift を押したときは、膝も使って大きく動く
                    pose.SetParams(initial);
                    pose.Seek(PoseEditor::TestFrame(m));
                    pose.TryDrag(h, axis, 0.15f, true);
                    const DirectX::XMFLOAT3 to = pose.PointOf(h);
                    const float gained = axis == 1 ? to.y - f.y : to.z - f.z;
                    if (gained < 0.1f || !pose.CheckPose()) { printf("free foot: motion %d %s axis %d %.4f\n", m, PoseEditor::HandleName(h), axis, gained); ++failed; }
                }
            }
            const bool precise = strcmp(PoseEditor::HandleName(h), "右手") == 0 || strcmp(PoseEditor::HandleName(h), "杖") == 0;   // 自由に動かせる点は、ほぼ目標どおりになる
            const bool waist = strcmp(PoseEditor::HandleName(h), "腰") == 0 && axis != 1;      // 前後と左右はどの動きでも動かせる
            if (rest > (precise || waist ? 0.002f : 0.0501f) || !pose.CheckPose()) ++failed;
        }
        if (dragged == 0) ++failed;
        // 骨を輪で回すと、輪の軸のまわりに、回した角度だけ回る
        int turned = 0;
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) for (int frame : { 40, 60, 90 }) for (int h = 0; h < PoseEditor::HandleCount(); ++h) for (int axis = 0; axis < 3; ++axis) {
            pose.SelectMotion(m);
            pose.SetParams(initial);
            pose.Seek(frame);
            const float rest = pose.TryTurn(h, axis, m == 0 ? 1.0f : 0.1f);     // 待機は3軸の角度だけなので、大きく回しても範囲に収まる
            if (rest < 0.0f) continue;
            ++turned;
            if (rest > 0.02f || !pose.CheckPose()) ++failed;
        }
        if (turned == 0) ++failed;
        // 腰を動かしても足はその場に残る。脚が伸びきって届かない分だけは浮くので、腰を下げた状態で調べる
        using namespace DirectX;
        const auto handle = [](const char* name) { int h = 0; while (strcmp(PoseEditor::HandleName(h), name) != 0) ++h; return h; };
        const int waistPoint = handle("腰"), feet[2] = { handle("左足"), handle("右足") };
        const auto gap = [](const XMFLOAT3& a, const XMFLOAT3& b) { return XMVectorGetX(XMVector3Length(XMLoadFloat3(&a) - XMLoadFloat3(&b))); };
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) for (int axis = 0; axis < 6; ++axis) {      // 0〜2 = 移動、3〜5 = 回転
            pose.SelectMotion(m);
            pose.SetParams(initial);
            pose.Seek(PoseEditor::TestFrame(m));
            const XMFLOAT3 l = pose.PointOf(feet[0]), r = pose.PointOf(feet[1]);
            pose.TryDrag(waistPoint, 1, -0.06f);
            if (axis >= 3) { if (pose.TryTurn(waistPoint, axis - 3, 0.2f) < 0.0f) ++failed; }
            else if (axis != 1) pose.TryDrag(waistPoint, axis, 0.05f);
            const float slip = (std::max)(gap(l, pose.PointOf(feet[0])), gap(r, pose.PointOf(feet[1])));
            if (slip > 0.005f || !pose.CheckPose()) { printf("waist: motion %d axis %d slip %.4f\n", m, axis, slip); ++failed; }
        }
        // 杖は、どの動きでも動かせて回せる
        const int staff = PoseEditor::HandleCount() - 1;
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) {
            pose.SelectMotion(m);
            pose.SetParams(initial);
            pose.Seek(PoseEditor::TestFrame(m));
            if (pose.TryDrag(staff, 0, 0.05f) < 0.0f || pose.TryTurn(staff, 0, 0.1f) < 0.0f) ++failed;
        }
        // パリィのキー: 間のコマにキーを足しても、そのコマの形は変わらない。点を動かすとキーが増える
        int parry = 0;
        while (strcmp(PoseEditor::MotionName(parry), "パリィ") != 0) ++parry;
        for (int e : { 5, 20, 35, 60 }) {
            pose.SelectMotion(parry);
            pose.SetParams(initial);
            pose.Seek(30 + e);
            std::vector<XMFLOAT3> before;
            for (int h = 0; h < PoseEditor::HandleCount(); ++h) before.push_back(pose.PointOf(h));
            pose.AddKey();
            float moved = 0.0f;
            for (int h = 0; h < PoseEditor::HandleCount(); ++h) moved = (std::max)(moved, gap(before[h], pose.PointOf(h)));
            if (pose.Params().parry.count != 4.0f || ParryFrames(pose.Params()) != ParryFrames(initial) || moved > 0.003f) { printf("key: %d moved %.4f\n", e, moved); ++failed; }
            pose.SetParams(initial);
            pose.Seek(30 + e);
            if (pose.TryDrag(handle("右手"), 1, 0.05f) > 0.002f || pose.Params().parry.count != 4.0f || !pose.CheckPose()) { printf("key drag: %d\n", e); ++failed; }
        }
        // 他の動きのキー: キーを足しただけでは形が変わらず、点を動かすとキーが1個でき、間のコマも壊れない
        pose.SetKeyMode(true);
        for (int m = 0; m < PoseEditor::MotionCount(); ++m) {
            if (m == parry) continue;
            const int at = strcmp(PoseEditor::MotionName(m), "詠唱→締め") == 0 ? 60 : PoseEditor::TestFrame(m);     // 締めは50コマ目から
            pose.SelectMotion(m);
            pose.SetParams(initial);
            pose.Seek(at);
            const XMFLOAT3 before = pose.PointOf(handle("右手")), knee = pose.PointOf(handle("右膝"));
            pose.AddKey();
            if (pose.KeyCount() != 1 || gap(before, pose.PointOf(handle("右手"))) > 0.001f || gap(knee, pose.PointOf(handle("右膝"))) > 0.001f) { printf("track key: motion %d\n", m); ++failed; }
            pose.SetParams(initial);
            pose.Seek(at);
            const float hand = pose.TryDrag(handle("右手"), 1, 0.05f), turn = pose.TryTurn(handle("頭"), 0, 0.2f), leg = pose.TryTurn(handle("右の太もも"), 0, 0.2f), wand = pose.TryDrag(staff, 0, 0.05f);
            if (pose.KeyCount() != 1 || hand < 0.0f || hand > 0.002f || turn < 0.0f || turn > 0.02f || leg < 0.0f || leg > 0.02f || wand < 0.0f || wand > 0.002f || !pose.CheckPose()) { printf("track drag: motion %d keys %d %.4f %.4f %.4f %.4f\n", m, pose.KeyCount(), hand, turn, leg, wand); ++failed; }
            pose.Seek(1000);
            if (!pose.CheckPose()) ++failed;
        }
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
        if (strstr(cmd, "-player")) app->SetPlayerMode(true);     // プレイヤーの画面から始める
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
