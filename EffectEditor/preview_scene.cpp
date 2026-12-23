#include "preview_scene.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {
    // エディタ専用の小さなシェーダーなので、起動時にコンパイルする。
    // 画面全体に1枚描き、画素ごとに視線と床(y=0)の交点を求める。
    // 市松模様は画素の大きさでならすので、遠くや低い視点でもちらつかない
    const char* BACKDROP_HLSL = R"(
cbuffer CB : register(b0)
{
    matrix InvViewProj;
    float4 Eye;
    float4 SkyTop, SkyHorizon, GroundA, GroundB, Line;
    float4 Shadow;
};
struct VO { float4 pos : SV_POSITION; float2 ndc : TEXCOORD; };
VO vs(uint id : SV_VertexID)
{
    VO o;
    o.ndc = float2((id << 1) & 2, id & 2) * 2.0f - 1.0f;
    o.ndc.y = -o.ndc.y;
    o.pos = float4(o.ndc, 0, 1);
    return o;
}
float LineMask(float x, float w, float halfWidth) { return saturate((halfWidth - x) / w + 0.5f); }
float4 ps(VO i) : SV_TARGET
{
    float4 far = mul(float4(i.ndc, 1, 1), InvViewProj);
    float3 dir = normalize(far.xyz / far.w - Eye.xyz);
    float3 sky = lerp(SkyHorizon.rgb, SkyTop.rgb, pow(saturate(abs(dir.y)), 0.5f));

    float  t = -Eye.y / (abs(dir.y) < 1e-5f ? 1e-5f : dir.y);
    float2 p = Eye.xz + dir.xz * t;
    float2 w = max(fwidth(p), 1e-4f);
    if (t <= 0.0f) return float4(sky, 1);

    float2 k = 2.0f * (abs(frac((p - 0.5f * w) * 0.5f) - 0.5f) - abs(frac((p + 0.5f * w) * 0.5f) - 0.5f)) / w;   // 1マス = 1m
    float3 c = lerp(GroundA.rgb, GroundB.rgb, 0.5f - 0.5f * k.x * k.y);

    float2 five  = abs(frac(p / 5.0f + 0.5f) - 0.5f) * 5.0f;
    float2 lines = float2(LineMask(five.x, w.x, 0.012f), LineMask(five.y, w.y, 0.012f));
    c = lerp(c, Line.rgb, max(lines.x, lines.y));
    c = lerp(c, float3(0.75f, 0.22f, 0.20f), LineMask(abs(p.y), w.y, 0.018f));    // X軸 = 赤
    c = lerp(c, float3(0.20f, 0.38f, 0.85f), LineMask(abs(p.x), w.x, 0.018f));    // Z軸 = 青

    c *= 1.0f - Shadow.w * smoothstep(1.0f, 0.25f, length(p - Shadow.xy) / max(Shadow.z, 1e-3f));

    return float4(lerp(c, SkyHorizon.rgb, smoothstep(15.0f, 90.0f, length(p - Eye.xz))), 1);
}
)";

    struct BackdropCB {
        XMFLOAT4X4 invViewProj;
        XMFLOAT4   eye;
        XMFLOAT4   skyTop, skyHorizon, groundA, groundB, line;
        XMFLOAT4   shadow;
    };

    // どれも 0.95 未満にして、背景そのものがブルームで光らないようにする
    struct Colors { const char* name; XMFLOAT4 skyTop, skyHorizon, groundA, groundB, line; };
    const Colors LOOKS[PreviewScene::LOOK_COUNT] = {
        { "暗い",     { 0.030f, 0.035f, 0.050f, 1 }, { 0.075f, 0.085f, 0.105f, 1 }, { 0.070f, 0.075f, 0.090f, 1 }, { 0.095f, 0.100f, 0.115f, 1 }, { 0.19f, 0.20f, 0.23f, 1 } },
        { "中間",     { 0.140f, 0.150f, 0.170f, 1 }, { 0.230f, 0.240f, 0.260f, 1 }, { 0.165f, 0.170f, 0.180f, 1 }, { 0.205f, 0.210f, 0.220f, 1 }, { 0.10f, 0.10f, 0.11f, 1 } },
        { "明るい",   { 0.520f, 0.580f, 0.660f, 1 }, { 0.760f, 0.790f, 0.820f, 1 }, { 0.560f, 0.570f, 0.580f, 1 }, { 0.660f, 0.670f, 0.680f, 1 }, { 0.36f, 0.37f, 0.39f, 1 } },
        { "昼の草原", { 0.160f, 0.340f, 0.620f, 1 }, { 0.560f, 0.680f, 0.760f, 1 }, { 0.130f, 0.230f, 0.070f, 1 }, { 0.165f, 0.280f, 0.090f, 1 }, { 0.09f, 0.16f, 0.05f, 1 } },
    };

    const float FOV_Y = XMConvertToRadians(45.0f);

    ComPtr<ID3DBlob> Compile(const char* entry, const char* target)
    {
        ComPtr<ID3DBlob> code, errors;
        if (FAILED(D3DCompile(BACKDROP_HLSL, strlen(BACKDROP_HLSL), nullptr, nullptr, nullptr, entry, target, 0, 0, &code, &errors))) {
            if (errors) OutputDebugStringA((const char*)errors->GetBufferPointer());
            return nullptr;
        }
        return code;
    }
}

const char* PreviewScene::LookName(int look) { return LOOKS[look].name; }

bool PreviewScene::Init(ID3D11Device* device)
{
    D3D11_BUFFER_DESC bd = {};
    bd.Usage     = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = sizeof(BackdropCB);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &m_CB))) return false;

    ComPtr<ID3DBlob> vs = Compile("vs", "vs_5_0"), ps = Compile("ps", "ps_5_0");
    if (!vs || !ps) return false;
    if (FAILED(device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_VS))) return false;
    if (FAILED(device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_PS))) return false;

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    return SUCCEEDED(device->CreateDepthStencilState(&ds, &m_Depth));
}

void PreviewScene::DrawBackdrop(ID3D11DeviceContext* ctx, float aspect)
{
    const Colors& l = LOOKS[look];
    BackdropCB cb = { {}, {}, l.skyTop, l.skyHorizon, l.groundA, l.groundB, l.line, shadow };
    XMStoreFloat4x4(&cb.invViewProj, XMMatrixTranspose(XMMatrixInverse(nullptr, View() * Projection(aspect))));
    XMStoreFloat4(&cb.eye, Eye());
    ctx->UpdateSubresource(m_CB.Get(), 0, nullptr, &cb, 0, 0);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->RSSetState(nullptr);
    ctx->VSSetShader(m_VS.Get(), nullptr, 0);
    ctx->PSSetShader(m_PS.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, m_CB.GetAddressOf());
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(m_Depth.Get(), 0);
    ctx->Draw(3, 0);
}

void PreviewScene::Frame(const XMFLOAT3& center, float radius)
{
    m_Target   = center;
    m_Distance = (std::max)(2.5f, (std::min)(radius * 1.15f / sinf(FOV_Y * 0.5f), 60.0f));
}

XMVECTOR PreviewScene::Target() const { return XMLoadFloat3(&m_Target) + XMLoadFloat3(&follow); }

XMFLOAT3 PreviewScene::EyePosition() const
{
    XMFLOAT3 e;
    XMStoreFloat3(&e, Eye());
    return e;
}

XMVECTOR PreviewScene::Eye() const
{
    const float c = cosf(m_Pitch);
    return Target()
         + XMVectorSet(-sinf(m_Yaw) * c, sinf(m_Pitch), -cosf(m_Yaw) * c, 0.0f) * m_Distance;
}

XMMATRIX PreviewScene::View() const
{
    return XMMatrixLookAtLH(Eye(), Target(), XMVectorSet(0, 1, 0, 0));
}

XMMATRIX PreviewScene::Projection(float aspect) const
{
    return XMMatrixPerspectiveFovLH(FOV_Y, aspect, 0.1f, 500.0f);
}

void PreviewScene::Orbit(float dx, float dy)
{
    m_Yaw  += dx * 0.008f;
    m_Pitch = (std::max)(-1.5f, (std::min)(m_Pitch + dy * 0.008f, 1.5f));
}

void PreviewScene::Pan(float dx, float dy)
{
    const XMMATRIX cam = XMMatrixInverse(nullptr, View());
    const float s = m_Distance * 0.0015f;
    XMStoreFloat3(&m_Target, XMLoadFloat3(&m_Target) - cam.r[0] * (dx * s) + cam.r[1] * (dy * s));
}

void PreviewScene::Zoom(float wheel)
{
    m_Distance = (std::max)(1.0f, (std::min)(m_Distance * powf(0.88f, wheel), 100.0f));
}

void PreviewScene::ResetCamera()
{
    m_Yaw = 0.35f; m_Pitch = 0.25f; m_Distance = 14.0f;
    m_Target = { 0.0f, 1.5f, 0.0f };
}
