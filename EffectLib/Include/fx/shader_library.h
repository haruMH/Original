#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <memory>
#include <string>
#include <vector>

// =================================================================
// 部品シェーダー(.cso)の読込と、cbuffer FxParams の中身の調査
// =================================================================
namespace fx {

constexpr UINT MAX_PARAM_BYTES = 256;   // cbuffer FxParams の上限

// cbuffer FxParams の変数1つ
struct ParamInfo {
    std::string name;
    UINT        offset     = 0;         // バイト
    int         components = 1;         // float1〜4
    float       defaults[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
};

struct ElementShader {
    std::string                               name;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
    UINT                                      paramBytes = 0;   // 0 = 固有の値を持たない
    std::vector<ParamInfo>                    params;
};

class ShaderLibrary {
public:
    // shaderDir: .cso のあるフォルダ("" または "Assets/shader/" のように / で終わる)
    void Init(ID3D11Device* device, const std::string& shaderDir);
    void Uninit();

    // 未読込なら読み込む。失敗したら nullptr。返したポインタは Uninit まで有効
    const ElementShader* Load(const std::string& name);
    // 読込済みのものだけを探す
    const ElementShader* Find(const std::string& name) const;

    // 中身を差し替える(無ければ追加する)。失敗したら false を返し、前のシェーダーをそのまま残す。
    // すでに渡したポインタは有効なままで、新しい中身を指す
    bool Replace(const std::string& name, const std::vector<unsigned char>& code);

    // 読込済みのシェーダー
    const std::vector<std::unique_ptr<ElementShader>>& All() const { return m_Shaders; }

    bool ReadFile(const std::string& fileName, std::vector<unsigned char>& out) const;

private:
    Microsoft::WRL::ComPtr<ID3D11Device>        m_Device;
    std::string                                 m_ShaderDir;
    std::vector<std::unique_ptr<ElementShader>> m_Shaders;
};

} // namespace fx
