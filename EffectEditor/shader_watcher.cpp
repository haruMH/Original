#include "shader_watcher.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <fstream>
#include <regex>

#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
    const char*              SHADER_DIR     = "EffectLib/Shaders/";
    const char*              RELEASE_DIR    = "x64/Release/Assets/shader/";   // Release のゲームが読む場所
    const unsigned long long POLL_MS        = 500;

    bool EndsWith(const std::string& s, const char* tail)
    {
        const size_t n = strlen(tail);
        return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
    }

    bool WriteFile(const std::string& path, const std::vector<unsigned char>& data)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write((const char*)data.data(), (std::streamsize)data.size());
        file.flush();
        return (bool)file;
    }
}

bool ShaderWatcher::Compile(const std::string& name, std::vector<unsigned char>& out, std::string& error)
{
    const fs::path path = SHADER_DIR + name + ".hlsl";
    ComPtr<ID3DBlob> code, message;
    const HRESULT hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, "main",
                                          EndsWith(name, "_vs") ? "vs_5_0" : "ps_5_0",
                                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &message);
    if (FAILED(hr)) {
        error = message ? std::string((const char*)message->GetBufferPointer()) : "cannot read " + name + ".hlsl";
        // 行頭のフォルダ名を除き「fx_ring_ps.hlsl(12,5): error ...」の形にする
        error = std::regex_replace(error, std::regex(R"([^\r\n]*[\\/]([^\\/\r\n]+\.hlsli?\())"), "$1");
        while (!error.empty() && (error.back() == '\n' || error.back() == '\r' || error.back() == '\0')) error.pop_back();
        return false;
    }
    const unsigned char* p = (const unsigned char*)code->GetBufferPointer();
    out.assign(p, p + code->GetBufferSize());
    return true;
}

std::vector<ShaderWatcher::Result> ShaderWatcher::Poll()
{
    std::vector<Result> results;
    const unsigned long long now = GetTickCount64();
    if (now < m_NextPoll) return results;
    m_NextPoll = now + POLL_MS;

    // 更新日時を集める
    std::map<std::string, fs::file_time_type> times;
    fs::file_time_type includeTime = (fs::file_time_type::min)();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(SHADER_DIR, ec)) {
        std::error_code timeError;
        const auto t = e.last_write_time(timeError);
        if (timeError) continue;
        const std::string name = e.path().stem().string(), ext = e.path().extension().string();
        if (ext == ".hlsli") includeTime = (std::max)(includeTime, t);
        else if (ext == ".hlsl" && (EndsWith(name, "_ps") || EndsWith(name, "_vs"))) times[name] = t;
    }
    if (ec) return results;

    const bool includeChanged = includeTime != m_IncludeTime;
    for (const auto& [name, t] : times) {
        const auto old = m_Times.find(name);
        bool changed;
        if (old != m_Times.end()) {
            changed = includeChanged || old->second != t;
        } else {
            // 初めて見るもの。エディタを閉じている間に変更されていれば .cso のほうが古い
            std::error_code csoError;
            const auto cso = fs::last_write_time(name + ".cso", csoError);
            changed = csoError || cso < (std::max)(t, includeTime);
        }
        if (!changed) continue;

        Result r;
        r.name = name;
        std::string error;
        if (Compile(name, r.code, error)) m_Errors.erase(name);
        else                              m_Errors[name] = error;
        OutputDebugStringA(("[EffectEditor] " + name + (r.code.empty() ? ": " + error : " compiled") + "\n").c_str());
        results.push_back(std::move(r));
    }
    // 消された .hlsl のエラーは残さない
    for (auto it = m_Errors.begin(); it != m_Errors.end();) {
        if (times.count(it->first)) ++it; else it = m_Errors.erase(it);
    }
    m_Times       = std::move(times);
    m_IncludeTime = includeTime;
    return results;
}

bool ShaderWatcher::WriteCso(const Result& result)
{
    std::error_code ec;
    bool ok = WriteFile(result.name + ".cso", result.code);
    if (fs::exists(RELEASE_DIR, ec)) ok = WriteFile(RELEASE_DIR + result.name + ".cso", result.code) && ok;
    return ok;
}
