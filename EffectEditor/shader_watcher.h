#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

// =================================================================
// .hlsl の変更を見つけてコンパイルし、.cso を書き出す
// =================================================================
// EffectLib/Shaders の *_ps.hlsl と *_vs.hlsl が対象。.hlsli が変わったら全部コンパイルし直す。
// ゲームは .cso の変更を見て読み直す(起動引数 -fxlive)。
class ShaderWatcher {
public:
    struct Result {
        std::string                name;    // 拡張子なし
        std::vector<unsigned char> code;    // 空なら失敗
    };

    // 0.5秒ごとに調べ、コンパイルしたものを返す。初回は .cso より新しい .hlsl だけを対象にする
    std::vector<Result> Poll();
    bool WriteCso(const Result& result);    // プロジェクト直下と Release フォルダに書く

    void SetError(const std::string& name, const std::string& text) { m_Errors[name] = text; }
    const std::map<std::string, std::string>& Errors() const { return m_Errors; }

    // 失敗したら error に理由を入れて false
    static bool Compile(const std::string& name, std::vector<unsigned char>& out, std::string& error);

private:
    std::map<std::string, std::filesystem::file_time_type> m_Times;    // 拡張子なしの名前 → 更新日時
    std::filesystem::file_time_type    m_IncludeTime = (std::filesystem::file_time_type::min)();
    std::map<std::string, std::string> m_Errors;                        // 今コンパイルできていないもの
    unsigned long long                 m_NextPoll = 0;
};
