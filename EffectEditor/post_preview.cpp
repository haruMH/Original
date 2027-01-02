#include "post_preview.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <vector>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {
    // ゲーム側と同じ値(Renderer::End、RenderConstants::PostProcess)
    const float BLOOM_THRESHOLD = 0.95f;
    const float BLOOM_INTENSITY = 0.28f;
    const float SHARPNESS       = 0.60f;
    const UINT  DOWNSAMPLE      = 4;

    std::vector<char> ReadFile(const char* path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }
}

bool PostPreview::Init(ID3D11Device* device)
{
    const std::vector<char> vs = ReadFile("postEffect_vs.cso"), ps = ReadFile("postEffect_ps.cso");
    if (vs.empty() || ps.empty()) return false;
    if (FAILED(device->CreateVertexShader(vs.data(), vs.size(), nullptr, &m_VS))) return false;
    if (FAILED(device->CreatePixelShader(ps.data(), ps.size(), nullptr, &m_PS))) return false;

    D3D11_BUFFER_DESC bd = {};
    bd.Usage     = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = sizeof(Params);
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device->CreateBuffer(&bd, nullptr, &m_CB))) return false;

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD   = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&sd, &m_Sampler))) return false;

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&ds, &m_DepthOff))) return false;

    m_Device = device;
    return true;
}

bool PostPreview::CreateTarget(UINT width, UINT height, Target& out)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width            = width;
    td.Height           = height;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_R11G11B10_FLOAT;   // ゲームのシーンと同じ
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> tex;
    return SUCCEEDED(m_Device->CreateTexture2D(&td, nullptr, &tex))
        && SUCCEEDED(m_Device->CreateRenderTargetView(tex.Get(), nullptr, out.rtv.ReleaseAndGetAddressOf()))
        && SUCCEEDED(m_Device->CreateShaderResourceView(tex.Get(), nullptr, out.srv.ReleaseAndGetAddressOf()));
}

bool PostPreview::Resize(UINT width, UINT height)
{
    if (width == m_Width && height == m_Height) return true;
    m_Width = m_Height = 0;
    const UINT w = (std::max)(1u, width / DOWNSAMPLE), h = (std::max)(1u, height / DOWNSAMPLE);
    if (!CreateTarget(width, height, m_Scene) || !CreateTarget(w, h, m_Lum) || !CreateTarget(w, h, m_Blur)) return false;
    m_Width  = width;
    m_Height = height;
    return true;
}

bool PostPreview::Begin(ID3D11DeviceContext* ctx, float width, float height)
{
    if (!m_Device || !Resize((UINT)width, (UINT)height)) return false;
    const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)m_Width, (float)m_Height, 0.0f, 1.0f };
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetRenderTargets(1, m_Scene.rtv.GetAddressOf(), nullptr);
    return true;
}

void PostPreview::Pass(ID3D11DeviceContext* ctx, int mode, const Target& source, const Target* bloom, ID3D11RenderTargetView* target,
                       const D3D11_VIEWPORT& viewport, UINT sourceWidth, UINT sourceHeight)
{
    Params p = {};
    p.mode             = mode;
    p.threshold        = BLOOM_THRESHOLD;
    p.blurIntensity    = BLOOM_INTENSITY;
    p.radialBlurCenter = { 0.5f, 0.5f };
    p.texelSize        = { 1.0f / (float)sourceWidth, 1.0f / (float)sourceHeight };
    p.sharpness        = { SHARPNESS, 0.0f };
    p.grade            = { 1.0f, 1.0f, 0.0f, 0.0f };
    p.shadowTint       = { 1.0f, 1.0f, 1.0f, 0.0f };
    p.highlightTint    = { 1.0f, 1.0f, 1.0f, 0.0f };
    ctx->UpdateSubresource(m_CB.Get(), 0, nullptr, &p, 0, 0);

    // 前のパスの描画先を読むので、先に両方外してから設定する
    ID3D11ShaderResourceView* none[2] = {};
    ctx->PSSetShaderResources(0, 2, none);
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->RSSetViewports(1, &viewport);
    ID3D11ShaderResourceView* srvs[2] = { source.srv.Get(), bloom ? bloom->srv.Get() : nullptr };
    ctx->PSSetShaderResources(0, 2, srvs);
    ctx->Draw(3, 0);
}

void PostPreview::End(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport)
{
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->VSSetShader(m_VS.Get(), nullptr, 0);
    ctx->PSSetShader(m_PS.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, m_CB.GetAddressOf());
    ctx->PSSetSamplers(0, 1, m_Sampler.GetAddressOf());
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(m_DepthOff.Get(), 0);
    ctx->RSSetState(nullptr);

    const UINT w = (std::max)(1u, m_Width / DOWNSAMPLE), h = (std::max)(1u, m_Height / DOWNSAMPLE);
    const D3D11_VIEWPORT reduced = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
    Pass(ctx, 0, m_Scene, nullptr, m_Lum.rtv.Get(),  reduced, w, h);               // 明るい所を取り出す
    Pass(ctx, 1, m_Lum,   nullptr, m_Blur.rtv.Get(), reduced, w, h);               // 横ぼかし
    Pass(ctx, 2, m_Blur,  nullptr, m_Lum.rtv.Get(),  reduced, w, h);               // 縦ぼかし
    Pass(ctx, 3, m_Scene, &m_Lum,  target, viewport, m_Width, m_Height);         // 合成

    ID3D11ShaderResourceView* none[2] = {};
    ctx->PSSetShaderResources(0, 2, none);
}
