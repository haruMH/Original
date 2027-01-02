#include "fx/shader_library.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxguid.lib")

using Microsoft::WRL::ComPtr;

namespace fx {

namespace {
    // cbuffer FxParams の変数名・位置・初期値を読む。FxParams が無いシェーダーは空のまま成功にする
    bool ReflectParams(const void* code, size_t size, ElementShader& out)
    {
        ComPtr<ID3D11ShaderReflection> refl;
        if (FAILED(D3DReflect(code, size, IID_PPV_ARGS(&refl)))) return false;

        ID3D11ShaderReflectionConstantBuffer* cb = refl->GetConstantBufferByName("FxParams");
        D3D11_SHADER_BUFFER_DESC cbDesc = {};
        if (!cb || FAILED(cb->GetDesc(&cbDesc))) return true;
        if (cbDesc.Size > MAX_PARAM_BYTES) return false;

        out.paramBytes = cbDesc.Size;
        for (UINT i = 0; i < cbDesc.Variables; ++i) {
            ID3D11ShaderReflectionVariable* var = cb->GetVariableByIndex(i);
            D3D11_SHADER_VARIABLE_DESC vd = {};
            D3D11_SHADER_TYPE_DESC     td = {};
            if (FAILED(var->GetDesc(&vd)) || FAILED(var->GetType()->GetDesc(&td))) return false;
            // 扱うのは float〜float4 だけ
            if (td.Type != D3D_SVT_FLOAT || td.Elements != 0 || td.Rows != 1) continue;

            ParamInfo info;
            info.name       = vd.Name;
            info.offset     = vd.StartOffset;
            info.components = (int)td.Columns;
            if (vd.DefaultValue) memcpy(info.defaults, vd.DefaultValue, sizeof(float) * td.Columns);
            out.params.push_back(info);
        }
        return true;
    }
}

void ShaderLibrary::Init(ID3D11Device* device, const std::string& shaderDir)
{
    m_Device    = device;
    m_ShaderDir = shaderDir;
}

void ShaderLibrary::Uninit()
{
    m_Shaders.clear();
    m_Device.Reset();
}

bool ShaderLibrary::ReadFile(const std::string& fileName, std::vector<unsigned char>& out) const
{
    FILE* f = nullptr;
    if (fopen_s(&f, (m_ShaderDir + fileName).c_str(), "rb") != 0 || !f) return false;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(size > 0 ? (size_t)size : 0);
    size_t read = out.empty() ? 0 : fread(out.data(), 1, out.size(), f);
    fclose(f);
    return !out.empty() && read == out.size();
}

const ElementShader* ShaderLibrary::Find(const std::string& name) const
{
    for (const auto& s : m_Shaders) {
        if (s->name == name) return s.get();
    }
    return nullptr;
}

const ElementShader* ShaderLibrary::Load(const std::string& name)
{
    if (const ElementShader* found = Find(name)) return found;

    std::vector<unsigned char> code;
    if (!ReadFile(name + ".cso", code) || !Replace(name, code)) return nullptr;
    return Find(name);
}

bool ShaderLibrary::Replace(const std::string& name, const std::vector<unsigned char>& code)
{
    if (!m_Device || code.empty()) return false;

    ElementShader shader;      // 全部成功してから入れ替える
    shader.name = name;
    if (FAILED(m_Device->CreatePixelShader(code.data(), code.size(), nullptr, &shader.ps))) return false;
    if (!ReflectParams(code.data(), code.size(), shader)) return false;

    for (auto& s : m_Shaders) {
        if (s->name == name) { *s = std::move(shader); return true; }
    }
    m_Shaders.push_back(std::make_unique<ElementShader>(std::move(shader)));
    return true;
}

} // namespace fx
