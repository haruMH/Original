#include "projectile_fx.h"
#include "renderer.h"

using Microsoft::WRL::ComPtr;

ComPtr<ID3D11Buffer>             ProjectileFx::m_QuadVB;
ComPtr<ID3D11VertexShader>       ProjectileFx::m_VS;
ComPtr<ID3D11PixelShader>        ProjectileFx::m_PS;
ComPtr<ID3D11InputLayout>        ProjectileFx::m_IL;
ComPtr<ID3D11DepthStencilState>  ProjectileFx::m_DepthState;

bool ProjectileFx::Init(ID3D11Device* device)
{
    if (!device) return false;

    struct VERTEX_3D_LOCAL {
        XMFLOAT3 Position;
        XMFLOAT3 Normal;
        XMFLOAT4 Diffuse;
        XMFLOAT2 TexCoord;
        XMFLOAT3 Tangent;
    };
    // XY平面のクアッド(TRIANGLESTRIP)。ワールド行列でカメラ向きにする
    const XMFLOAT3 pos[4] = { {-0.5f, 0.5f, 0.0f}, {0.5f, 0.5f, 0.0f}, {-0.5f, -0.5f, 0.0f}, {0.5f, -0.5f, 0.0f} };
    const XMFLOAT2 uv[4]  = { {0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f} };
    VERTEX_3D_LOCAL v[4];
    for (int i = 0; i < 4; ++i) {
        v[i].Position = pos[i];
        v[i].Normal   = XMFLOAT3(0.0f, 0.0f, -1.0f);
        v[i].Diffuse  = XMFLOAT4(1, 1, 1, 1);
        v[i].TexCoord = uv[i];
        v[i].Tangent  = XMFLOAT3(1, 0, 0);
    }
    D3D11_BUFFER_DESC bd = {};
    bd.Usage     = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = sizeof(v);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = v;
    if (FAILED(device->CreateBuffer(&bd, &sd, &m_QuadVB))) return false;

    Renderer::CreateVertexShader(&m_VS, &m_IL, Renderer::ResolveShaderPath("vertexShader.cso").c_str());
    Renderer::CreatePixelShader(&m_PS, Renderer::ResolveShaderPath("projectile_ps.cso").c_str());
    if (!m_VS || !m_PS || !m_IL) return false;

    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable    = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&dsd, &m_DepthState))) return false;
    return true;
}

void ProjectileFx::Uninit()
{
    m_DepthState.Reset();
    m_IL.Reset();
    m_PS.Reset();
    m_VS.Reset();
    m_QuadVB.Reset();
}

void ProjectileFx::Draw(const XMFLOAT3& pos, float size, int element, float spin01,
                        const XMFLOAT3& color, float seed)
{
    if (!m_VS || !m_PS || !m_QuadVB || !m_IL || !m_DepthState) return;
    if (Renderer::IsShadowMode() || Renderer::IsOutlineMode()) return;

    // カメラ向き: ビュー行列の回転部の転置（正規直交なので逆行列）
    XMMATRIX view = Renderer::GetViewMatrix();
    view.r[3] = XMVectorSet(0, 0, 0, 1);
    XMMATRIX billboard = XMMatrixTranspose(view);

    MATERIAL mat = {};
    mat.TextureEnable = FALSE;
    mat.Diffuse   = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    mat.Specular  = XMFLOAT4((float)element, spin01, 0.0f, 0.0f);
    mat.Emission  = XMFLOAT4(color.x, color.y, color.z, 0.0f);
    mat.Shininess = (float)(GetTickCount64() % 600000ULL) / 1000.0f;   // 経過秒(10分で巻き戻る)
    mat.RimPower  = seed;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    float bf[4] = { 0, 0, 0, 0 };
    ctx->OMSetDepthStencilState(m_DepthState.Get(), 0);
    ctx->OMSetBlendState(Renderer::GetBlendState(), bf, 0xffffffff);
    ctx->VSSetShader(m_VS.Get(), nullptr, 0);
    ctx->PSSetShader(m_PS.Get(), nullptr, 0);
    ctx->IASetInputLayout(m_IL.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

    UINT stride = 60u;
    UINT offset = 0;
    ID3D11Buffer* vb = m_QuadVB.Get();
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);

    Renderer::SetMaterial(mat);
    Renderer::SetWorldMatrix(XMMatrixScaling(size, size, 1.0f) * billboard
                           * XMMatrixTranslation(pos.x, pos.y, pos.z));
    ctx->Draw(4, 0);

    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
}
