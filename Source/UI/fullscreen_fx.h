#pragma once
#include "renderer.h"
#include "imgui.h"

// =================================================================
// 全画面の三角形1枚を乗算済みアルファで描く(タイトルの詠唱・着弾演出で共有)
// ImGui の描画の途中(AddCallback)から呼ぶ
// =================================================================
class FullscreenFx {
public:
    // cb の先頭4つは描画先の範囲(x, y, 幅, 高さ)。ここで書き込んでから b6 へ渡す
    void Draw(const char* psFile, void* cb, UINT bytes)
    {
        Create(psFile, bytes);
        if (!m_VS || !m_PS || !m_CB || !m_Blend) return;
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

        UINT count = 1;
        D3D11_VIEWPORT vp = {};
        ctx->RSGetViewports(&count, &vp);
        D3D11_RECT full = { 0, 0, (LONG)(vp.TopLeftX + vp.Width), (LONG)(vp.TopLeftY + vp.Height) };
        ctx->RSSetScissorRects(1, &full);

        float* rect = static_cast<float*>(cb);
        rect[0] = vp.TopLeftX;
        rect[1] = vp.TopLeftY;
        rect[2] = vp.Width;
        rect[3] = vp.Height;
        ctx->UpdateSubresource(m_CB.Get(), 0, nullptr, cb, 0, 0);

        const float bf[4] = { 0, 0, 0, 0 };
        ctx->OMSetBlendState(m_Blend.Get(), bf, 0xffffffff);
        ctx->OMSetDepthStencilState(m_DepthOff.Get(), 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        ctx->VSSetShader(m_VS.Get(), nullptr, 0);
        ctx->PSSetShader(m_PS.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(6, 1, m_CB.GetAddressOf());
        ctx->Draw(3, 0);
        ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
    }

    void Release()
    {
        m_VS.Reset();
        m_PS.Reset();
        m_CB.Reset();
        m_Blend.Reset();
        m_DepthOff.Reset();
    }

private:
    void Create(const char* psFile, UINT bytes)
    {
        ID3D11Device* device = Renderer::GetDevice();
        if (!device || m_PS) return;

        Renderer::CreateVertexShader(m_VS.ReleaseAndGetAddressOf(), nullptr, Renderer::ResolveShaderPath("postEffect_vs.cso").c_str());
        Renderer::CreatePixelShader(m_PS.ReleaseAndGetAddressOf(), Renderer::ResolveShaderPath(psFile).c_str());

        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = bytes;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device->CreateBuffer(&bd, nullptr, m_CB.ReleaseAndGetAddressOf());

        // 乗算済みアルファ: 背景を沈めつつ光を足せる
        D3D11_BLEND_DESC bl = {};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = bl.RenderTarget[0];
        rt.BlendEnable = TRUE;
        rt.SrcBlend = D3D11_BLEND_ONE;
        rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOp = D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        device->CreateBlendState(&bl, m_Blend.ReleaseAndGetAddressOf());

        D3D11_DEPTH_STENCIL_DESC dsd = {};
        dsd.DepthEnable = FALSE;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        device->CreateDepthStencilState(&dsd, m_DepthOff.ReleaseAndGetAddressOf());
    }

    Microsoft::WRL::ComPtr<ID3D11VertexShader>      m_VS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>       m_PS;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_CB;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_Blend;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthOff;
};
