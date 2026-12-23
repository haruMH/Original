#include "game_fx.h"
#include "fx/effect_json.h"
#include "renderer.h"
#include "imgui.h"
#include <cstring>
#include <filesystem>
#include <map>

namespace {
    const char*     EFFECT_DIR  = "Assets/effect";
    const ULONGLONG POLL_MS     = 500;
    const ULONGLONG MESSAGE_MS  = 3000;

    fx::EffectSystem g_System;
    bool             g_Ready = false;

    // 自動再読込
    using FileTimes = std::map<std::string, std::filesystem::file_time_type>;
    FileTimes   g_Loaded;                // 読み込めた JSON の更新日時
    FileTimes   g_ShaderTimes;           // 読み込めたシェーダーの更新日時
    std::string g_ShaderDir;
    bool        g_Live         = false;
    ULONGLONG   g_NextPoll     = 0;
    std::string g_Message;               // 画面左下に出す結果
    ULONGLONG   g_MessageUntil = 0;

    void Log(const std::string& message)
    {
        OutputDebugStringA(("[GameFx] " + message + "\n").c_str());
    }

    using GameFx::Report;

    bool IsLiveRequested()
    {
#ifdef _DEBUG
        return true;
#else
        return strstr(GetCommandLineA(), "-fxlive") != nullptr;
#endif
    }

    // 前に読んだときから更新日時が変わったファイルだけを読む(初回は全部)。
    // 1つ壊れていても、残りのエフェクトは使えるようにする
    void LoadChanged()
    {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(EFFECT_DIR, ec)) {
            if (entry.path().extension() != ".json") continue;
            const std::string path = entry.path().string();

            // 読む前の日時を控える。読んでいる間に書き換わっても、次の確認で読み直せる
            std::error_code timeError;
            const auto stamp = entry.last_write_time(timeError);
            if (timeError) continue;
            const auto it = g_Loaded.find(path);
            if (it != g_Loaded.end() && it->second == stamp) continue;

            fx::EffectDef def;
            std::string   error;
            // 書き込みの途中で読むと失敗するので、失敗したファイルは日時を記録せず次も試す。
            // その間は前の内容で再生を続ける
            if (!fx::LoadEffect(path, def, &error)) { Report(path + ": " + error);          continue; }
            if (!g_System.Register(def))            { Report(path + ": shader not found"); continue; }
            g_Loaded[path] = stamp;
            Report("reloaded " + def.name);
        }
        if (ec) Log(std::string(EFFECT_DIR) + ": " + ec.message());
    }

    // エディタが書き出した .cso を読み直す。失敗したら前のシェーダーを使い続け、次も試す
    void ReloadShaderIfChanged(const std::string& name)
    {
        std::error_code ec;
        const auto stamp = std::filesystem::last_write_time(g_ShaderDir + name + ".cso", ec);
        if (ec) return;
        const auto it = g_ShaderTimes.find(name);
        if (it == g_ShaderTimes.end()) { g_ShaderTimes[name] = stamp; return; }   // 読み込んだばかり
        if (it->second == stamp) return;
        if (!g_System.ReloadShader(name)) { Report(name + ".cso: cannot load"); return; }
        it->second = stamp;
        Report("reloaded " + name);
    }

    void ReloadShaders()
    {
        ReloadShaderIfChanged(fx::EffectSystem::VERTEX_SHADER);
        for (const auto& s : g_System.GetShaders().All()) ReloadShaderIfChanged(s->name);
    }
}

bool GameFx::IsLive() { return g_Live; }

void GameFx::Report(const std::string& message)
{
    const ULONGLONG now = GetTickCount64();
    if (message != g_Message || now >= g_MessageUntil) Log(message);
    g_Message      = message;
    g_MessageUntil = now + MESSAGE_MS;
}

bool GameFx::Init()
{
    g_ShaderDir = Renderer::ResolveShaderPath("");
    g_Ready = g_System.Init(Renderer::GetDevice(), Renderer::GetDeviceContext(), g_ShaderDir);
    if (!g_Ready) { Log("init failed"); return false; }
    LoadChanged();
    g_Live         = IsLiveRequested();
    if (g_Live) ReloadShaders();         // 今の更新日時を控える
    g_MessageUntil = 0;                  // 起動時の読込は画面に出さない
    return true;
}

void GameFx::Uninit()
{
    g_System.Uninit();
    g_Loaded.clear();
    g_ShaderTimes.clear();
    g_Ready = false;
}

void GameFx::PollReload()
{
    if (!g_Ready || !g_Live) return;
    const ULONGLONG now = GetTickCount64();
    if (now < g_NextPoll) return;
    g_NextPoll = now + POLL_MS;
    LoadChanged();
    ReloadShaders();
}

void GameFx::Clear()  { g_System.Clear(); }
void GameFx::Update() { g_System.Update(1.0f / 60.0f); }

void GameFx::Draw(fx::Stage stage)
{
    if (!g_Ready) return;
    g_System.Draw(stage, Renderer::GetViewMatrix(), Renderer::GetProjectionMatrix());

    if (g_Live && stage == fx::Stage::AfterPost && GetTickCount64() < g_MessageUntil) {
        ImGui::GetForegroundDrawList()->AddText(ImVec2(20.0f, ImGui::GetIO().DisplaySize.y - 40.0f),
                                                IM_COL32(255, 255, 0, 255), g_Message.c_str());
    }
}

fx::Handle GameFx::Play(const char* name, const fx::PlayParams& params)
{
    return g_System.Play(name, params);
}

const fx::DrawStats& GameFx::GetStats() { return g_System.GetStats(); }
