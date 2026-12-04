#include "barrier_effect.h"
#include "renderer.h"
#include "manager.h"
#include "player.h"
#include <cmath>
#include <algorithm>
#include <vector>

using Microsoft::WRL::ComPtr;

ComPtr<ID3D11Buffer>             BarrierEffect::m_SphereVB;
ComPtr<ID3D11VertexShader>       BarrierEffect::m_VS;
ComPtr<ID3D11PixelShader>        BarrierEffect::m_PS;
ComPtr<ID3D11InputLayout>        BarrierEffect::m_IL;
ComPtr<ID3D11DepthStencilState>  BarrierEffect::m_DepthState;
UINT                             BarrierEffect::m_VertexCount = 0;
int                              BarrierEffect::m_Time = 0;
int                              BarrierEffect::m_Intro = 9999;
float                            BarrierEffect::m_Fade = 0.0f;
bool                             BarrierEffect::m_WasGuard = false;

namespace {
    const int   INTRO_FRAMES    = 24;     // 開始の光の輪・外殻が出ているフレーム
    const float FADE_IN_FRAMES  = 6.0f;
    const float FADE_OUT_FRAMES = 8.0f;
    const float BARRIER_RADIUS  = 1.0f;   // 旧バリア(火花)の半径に合わせる
}

bool BarrierEffect::Init(ID3D11Device* device)
{
    if (!device) return false;

    struct V {
        XMFLOAT3 Position;
        XMFLOAT3 Normal;
        XMFLOAT4 Diffuse;
        XMFLOAT2 TexCoord;
        XMFLOAT3 Tangent;
    };
    // 半径1の球。裏表どちらからも見えるよう両巻きで持つ
    const int LON = 40, LAT = 24;
    std::vector<V> v;
    v.reserve(LON * LAT * 12);
    auto mk = [](int i, int j) {
        float a = XM_2PI * i / LON;
        float b = XM_PI * j / LAT - XM_PIDIV2;
        V p;
        p.Normal   = XMFLOAT3(cosf(b) * sinf(a), sinf(b), cosf(b) * cosf(a));
        p.Position = p.Normal;
        p.Diffuse  = XMFLOAT4(1, 1, 1, 1);
        p.TexCoord = XMFLOAT2((float)i / LON, (float)j / LAT);
        p.Tangent  = XMFLOAT3(1, 0, 0);
        return p;
    };
    for (int j = 0; j < LAT; ++j) {
        for (int i = 0; i < LON; ++i) {
            V p00 = mk(i, j), p10 = mk(i + 1, j), p01 = mk(i, j + 1), p11 = mk(i + 1, j + 1);
            const V q[12] = { p00, p01, p10, p10, p01, p11, p00, p10, p01, p10, p11, p01 };
            v.insert(v.end(), q, q + 12);
        }
    }
    D3D11_BUFFER_DESC bd = {};
    bd.Usage     = D3D11_USAGE_IMMUTABLE;
    bd.ByteWidth = (UINT)(v.size() * sizeof(V));
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = v.data();
    if (FAILED(device->CreateBuffer(&bd, &sd, &m_SphereVB))) return false;
    m_VertexCount = (UINT)v.size();

    Renderer::CreateVertexShader(&m_VS, &m_IL, Renderer::ResolveShaderPath("vertexShader.cso").c_str());
    Renderer::CreatePixelShader(&m_PS, Renderer::ResolveShaderPath("barrier_ps.cso").c_str());
    if (!m_VS || !m_PS || !m_IL) return false;

    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable    = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&dsd, &m_DepthState))) return false;
    return true;
}

void BarrierEffect::Uninit()
{
    m_DepthState.Reset();
    m_IL.Reset();
    m_PS.Reset();
    m_VS.Reset();
    m_SphereVB.Reset();
}

void BarrierEffect::Update()
{
    Player* player = Manager::GetGameObject<Player>();
    const bool guard = player && !player->IsDestroy() && player->IsGuardActive();
    if (guard) {
        if (!m_WasGuard) m_Intro = 0;
        m_Fade = (std::min)(1.0f, m_Fade + 1.0f / FADE_IN_FRAMES);
    } else {
        m_Fade = (std::max)(0.0f, m_Fade - 1.0f / FADE_OUT_FRAMES);
    }
    m_WasGuard = guard;
    if (m_Fade <= 0.0f || !player) return;

    m_Time++;
    if (m_Intro < 9999) m_Intro++;
}

void BarrierEffect::Draw()
{
    if (!m_VS || !m_PS || !m_SphereVB || !m_IL || !m_DepthState) return;
    if (m_Fade <= 0.0f) return;

    Player* player = Manager::GetGameObject<Player>();
    if (!player || player->IsDestroy()) return;
    const bool  parry = player->IsParryActive();
    const float intro = (m_Intro < INTRO_FRAMES) ? (float)m_Intro / INTRO_FRAMES : 1.0f;

    XMFLOAT3 pos = player->GetPosition();
    pos.y += 0.3f;
    const float breathe = 1.0f + 0.02f * sinf(m_Time * 0.12f);
    const float radius  = BARRIER_RADIUS * breathe;

    MATERIAL mat = {};
    mat.TextureEnable = FALSE;
    mat.Diffuse   = XMFLOAT4(1.0f, 1.0f, 1.0f, parry ? 1.0f : 0.8f);
    mat.Specular  = XMFLOAT4(intro, m_Fade, 0.0f, 0.0f);
    mat.Emission  = parry ? XMFLOAT4(0.55f, 0.9f, 1.0f, 0.0f) : XMFLOAT4(0.2f, 0.75f, 1.0f, 0.0f);
    mat.Shininess = m_Time / 60.0f;
    mat.RimPower  = parry ? 1.0f : 0.0f;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    float bf[4] = { 0, 0, 0, 0 };
    ctx->OMSetDepthStencilState(m_DepthState.Get(), 0);
    ctx->OMSetBlendState(Renderer::GetBlendState(), bf, 0xffffffff);
    ctx->VSSetShader(m_VS.Get(), nullptr, 0);
    ctx->PSSetShader(m_PS.Get(), nullptr, 0);
    ctx->IASetInputLayout(m_IL.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride = 60u, offset = 0;
    ctx->IASetVertexBuffers(0, 1, m_SphereVB.GetAddressOf(), &stride, &offset);

    // 本体
    Renderer::SetMaterial(mat);
    Renderer::SetWorldMatrix(XMMatrixScaling(radius, radius, radius) * XMMatrixTranslation(pos.x, pos.y, pos.z));
    ctx->Draw(m_VertexCount, 0);

    // ガード開始の衝撃波: 広がりながら消える外殻
    if (intro < 1.0f) {
        const float e  = 1.0f - (1.0f - intro) * (1.0f - intro);
        const float rs = radius * (1.0f + 0.9f * e);
        mat.Specular = XMFLOAT4(intro, 1.0f, 1.0f, 0.0f);
        mat.Diffuse.w = 1.0f - intro;
        Renderer::SetMaterial(mat);
        Renderer::SetWorldMatrix(XMMatrixScaling(rs, rs, rs) * XMMatrixTranslation(pos.x, pos.y, pos.z));
        ctx->Draw(m_VertexCount, 0);
    }

    ctx->OMSetBlendState(Renderer::GetBlendState(), bf, 0xffffffff);
    ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
}
