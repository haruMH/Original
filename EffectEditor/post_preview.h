#pragma once
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>

// =================================================================
// ゲームと同じポスト処理(ブルーム・トーンマップなど)をシーンにかける
// =================================================================
// ゲームの postEffect_vs/ps.cso をそのまま使う。値は Renderer::End の画質「高」と同じ。
// 深度を使うもの(SSAO・輪郭線)と、時間帯による色の調整は入れない。
class PostPreview {
public:
    bool Init(ID3D11Device* device);                 // .cso が無ければ false
    // HDR の描画先に切り替える(中身は消さない)。失敗したら false(描画先は変えない)
    bool Begin(ID3D11DeviceContext* ctx, float width, float height);
    // ポスト処理の結果を target の viewport へ描き、描画先を target に戻す
    void End(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport);

private:
    // postEffect_ps.hlsl の PostEffectBuffer と同じ並び
    struct Params {
        int               mode;
        float             threshold, blurIntensity, slowMotion;
        DirectX::XMFLOAT4 flashColor;
        float             radialBlur, chromaticAberration;
        DirectX::XMFLOAT2 radialBlurCenter;
        DirectX::XMFLOAT2 texelSize;
        DirectX::XMFLOAT2 sharpness;
        DirectX::XMFLOAT4 grade, shadowTint, highlightTint, ao;
    };
    static_assert(sizeof(Params) == 128, "PostEffectBuffer と大きさが違う");

    struct Target {
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    };
    bool CreateTarget(UINT width, UINT height, Target& out);
    bool Resize(UINT width, UINT height);
    void Pass(ID3D11DeviceContext* ctx, int mode, const Target& source, const Target* bloom, ID3D11RenderTargetView* target,
              const D3D11_VIEWPORT& viewport, UINT sourceWidth, UINT sourceHeight);

    Microsoft::WRL::ComPtr<ID3D11Device>       m_Device;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_VS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>  m_PS;
    Microsoft::WRL::ComPtr<ID3D11Buffer>       m_CB;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> m_Sampler;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthOff;
    Target m_Scene, m_Lum, m_Blur;
    UINT   m_Width = 0, m_Height = 0;
};
