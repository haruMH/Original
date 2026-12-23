#include "editor_renderer.h"
#include "renderer.h"
#include "render_constants.h"
#include <d3dcompiler.h>
#include <wincodec.h>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;

ComPtr<ID3D11Device>            Renderer::m_Device;
ComPtr<ID3D11DeviceContext>     Renderer::m_DeviceContext;
ComPtr<ID3D11Buffer>            Renderer::m_WorldBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_ViewBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_ProjectionBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_MaterialBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_LightBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_PointLightBuffer;
ComPtr<ID3D11Buffer>            Renderer::m_ShadowVPBuffer;
ComPtr<ID3D11SamplerState>      Renderer::m_SamplerState;
ComPtr<ID3D11SamplerState>      Renderer::m_ShadowSampler;
ComPtr<ID3D11DepthStencilState> Renderer::m_DepthStateEnable;
ComPtr<ID3D11DepthStencilState> Renderer::m_DepthStateOutline;
ComPtr<ID3D11RasterizerState>   Renderer::m_RasterizerStateCullBack;
ComPtr<ID3D11RasterizerState>   Renderer::m_RasterizerStateCullFront;
ComPtr<ID3D11PixelShader>       Renderer::m_OutlinePS;

namespace {
    ComPtr<ID3D11Device>           g_Device;
    ComPtr<ID3D11DeviceContext>    g_Context;
    ComPtr<ID3D11RenderTargetView> g_Target;
    ComPtr<ID3D11DepthStencilView> g_Depth;
    UINT                           g_Width = 0, g_Height = 0;

    bool CreateCB(size_t size, ComPtr<ID3D11Buffer>& out)
    {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = (UINT)((size + 15) / 16 * 16);
        bd.Usage     = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(g_Device->CreateBuffer(&bd, nullptr, out.ReleaseAndGetAddressOf()));
    }

    void SendMatrix(ID3D11Buffer* buffer, const XMMATRIX& m)
    {
        XMFLOAT4X4 t;
        XMStoreFloat4x4(&t, XMMatrixTranspose(m));
        g_Context->UpdateSubresource(buffer, 0, nullptr, &t, 0, 0);
    }
}

// privateな変数に触れるのは Renderer の関数だけなので、ゲームと同じ名前の関数で初期化する
void Renderer::Init()
{
    m_Device        = g_Device;
    m_DeviceContext = g_Context;
    CreateCB(sizeof(XMFLOAT4X4), m_WorldBuffer);
    CreateCB(sizeof(XMFLOAT4X4), m_ViewBuffer);
    CreateCB(sizeof(XMFLOAT4X4), m_ProjectionBuffer);
    CreateCB(sizeof(XMFLOAT4X4), m_ShadowVPBuffer);
    CreateCB(sizeof(MATERIAL),   m_MaterialBuffer);
    CreateCB(sizeof(LIGHT),      m_LightBuffer);
    CreateCB(sizeof(POINTLIGHT), m_PointLightBuffer);

    // 設定はゲームの Renderer::Init と同じ
    D3D11_SAMPLER_DESC sm = {};
    sm.Filter         = D3D11_FILTER_ANISOTROPIC;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sm.MaxAnisotropy  = 16;
    sm.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
    sm.MaxLOD         = D3D11_FLOAT32_MAX;
    m_Device->CreateSamplerState(&sm, m_SamplerState.ReleaseAndGetAddressOf());
    sm = {};
    sm.Filter         = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    sm.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    m_Device->CreateSamplerState(&sm, m_ShadowSampler.ReleaseAndGetAddressOf());

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode        = D3D11_FILL_SOLID;
    rd.CullMode        = D3D11_CULL_BACK;
    rd.DepthClipEnable = TRUE;
    m_Device->CreateRasterizerState(&rd, m_RasterizerStateCullBack.ReleaseAndGetAddressOf());
    rd.CullMode             = D3D11_CULL_FRONT;
    rd.DepthBias            = RenderConstants::Outline::DEPTH_BIAS;
    rd.SlopeScaledDepthBias = RenderConstants::Outline::SLOPE_SCALED_DEPTH_BIAS;
    m_Device->CreateRasterizerState(&rd, m_RasterizerStateCullFront.ReleaseAndGetAddressOf());

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable    = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ds.DepthFunc      = D3D11_COMPARISON_LESS_EQUAL;
    m_Device->CreateDepthStencilState(&ds, m_DepthStateEnable.ReleaseAndGetAddressOf());
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    m_Device->CreateDepthStencilState(&ds, m_DepthStateOutline.ReleaseAndGetAddressOf());

    CreatePixelShader(m_OutlinePS.ReleaseAndGetAddressOf(), "outline_ps.cso");
}

void Renderer::Uninit()
{
    m_OutlinePS.Reset();
    m_RasterizerStateCullBack.Reset();
    m_RasterizerStateCullFront.Reset();
    m_DepthStateEnable.Reset();
    m_DepthStateOutline.Reset();
    m_SamplerState.Reset();
    m_ShadowSampler.Reset();
    m_WorldBuffer.Reset();
    m_ViewBuffer.Reset();
    m_ProjectionBuffer.Reset();
    m_ShadowVPBuffer.Reset();
    m_MaterialBuffer.Reset();
    m_LightBuffer.Reset();
    m_PointLightBuffer.Reset();
    m_DeviceContext.Reset();
    m_Device.Reset();
}

// ゲームが起動時に一度だけ行う設定を、エディタでは描く前に毎回行う(エフェクトや ImGui が番号を使い回すため)
void Renderer::BeginNewFrame()
{
    ID3D11DeviceContext* c = m_DeviceContext.Get();
    ID3D11Buffer* vs[] = { m_WorldBuffer.Get(), m_ViewBuffer.Get(), m_ProjectionBuffer.Get() };
    c->VSSetConstantBuffers(0, 3, vs);
    c->VSSetConstantBuffers(5, 1, m_ShadowVPBuffer.GetAddressOf());
    c->PSSetConstantBuffers(3, 1, m_MaterialBuffer.GetAddressOf());
    c->PSSetConstantBuffers(4, 1, m_LightBuffer.GetAddressOf());
    c->PSSetConstantBuffers(7, 1, m_PointLightBuffer.GetAddressOf());
    ID3D11SamplerState* samplers[] = { m_SamplerState.Get(), m_ShadowSampler.Get() };
    c->PSSetSamplers(0, 2, samplers);
    c->GSSetShader(nullptr, nullptr, 0);

    const POINTLIGHT none = {};
    c->UpdateSubresource(m_PointLightBuffer.Get(), 0, nullptr, &none, 0, 0);
}

void Renderer::SetWorldMatrix(XMMATRIX m)      { SendMatrix(m_WorldBuffer.Get(), m); }
void Renderer::SetViewMatrix(XMMATRIX m)       { SendMatrix(m_ViewBuffer.Get(), m); }
void Renderer::SetProjectionMatrix(XMMATRIX m) { SendMatrix(m_ProjectionBuffer.Get(), m); }
void Renderer::SetShadowVPMatrix(XMMATRIX m)   { SendMatrix(m_ShadowVPBuffer.Get(), m); }
void Renderer::SetMaterial(MATERIAL m)         { m_DeviceContext->UpdateSubresource(m_MaterialBuffer.Get(), 0, nullptr, &m, 0, 0); }
void Renderer::SetLight(LIGHT l)               { m_DeviceContext->UpdateSubresource(m_LightBuffer.Get(), 0, nullptr, &l, 0, 0); }
void Renderer::SetTexture(ID3D11ShaderResourceView* tex) { m_DeviceContext->PSSetShaderResources(0, 1, &tex); }

// エディタのカレントフォルダはプロジェクトのルート。ビルドした .cso はここにある
std::string Renderer::ResolveShaderPath(const std::string& fileName) { return fileName; }

void Renderer::CreatePixelShader(ID3D11PixelShader** ps, const char* name)
{
    *ps = nullptr;
    wchar_t path[MAX_PATH];
    ComPtr<ID3DBlob> code;
    if (!MultiByteToWideChar(CP_ACP, 0, name, -1, path, MAX_PATH) || FAILED(D3DReadFileToBlob(path, &code))) return;
    m_Device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, ps);
}

// 髪の色分けに使う画像(PNG)を読む
void Renderer::CreateTexture(const char* name, ID3D11ShaderResourceView** tex, bool)
{
    *tex = nullptr;
    wchar_t path[MAX_PATH];
    if (!MultiByteToWideChar(CP_ACP, 0, name, -1, path, MAX_PATH)) return;
    ComPtr<IWICImagingFactory>    factory;
    ComPtr<IWICBitmapDecoder>     decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter>   converter;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))
        || FAILED(factory->CreateDecoderFromFilename(path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))
        || FAILED(decoder->GetFrame(0, &frame))
        || FAILED(factory->CreateFormatConverter(&converter))
        || FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return;
    UINT w = 0, h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) return;
    std::vector<BYTE> pixels((size_t)w * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data()))) return;

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format    = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.Usage     = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data = { pixels.data(), w * 4, 0 };
    ComPtr<ID3D11Texture2D> texture;
    if (SUCCEEDED(m_Device->CreateTexture2D(&td, &data, &texture))) m_Device->CreateShaderResourceView(texture.Get(), nullptr, tex);
}

// =================================================================
bool EditorRenderer::Init(ID3D11Device* device, ID3D11DeviceContext* ctx)
{
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);      // PNG の読み込みに使う
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return false;
    g_Device  = device;
    g_Context = ctx;
    Renderer::Init();
    return true;
}

void EditorRenderer::Uninit()
{
    Renderer::Uninit();
    g_Target.Reset();
    g_Depth.Reset();
    g_Width = g_Height = 0;
    g_Context.Reset();
    g_Device.Reset();
}

bool EditorRenderer::Begin(const XMMATRIX& view, const XMMATRIX& projection, const XMFLOAT3& eye)
{
    g_Context->OMGetRenderTargets(1, g_Target.ReleaseAndGetAddressOf(), nullptr);
    if (!g_Target) return false;
    ComPtr<ID3D11Resource>  resource;
    ComPtr<ID3D11Texture2D> texture;
    g_Target->GetResource(&resource);
    if (FAILED(resource.As(&texture))) return false;
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    if (!g_Depth || desc.Width != g_Width || desc.Height != g_Height) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width     = desc.Width;
        td.Height    = desc.Height;
        td.MipLevels = td.ArraySize = 1;
        td.SampleDesc = desc.SampleDesc;
        td.Format    = DXGI_FORMAT_D24_UNORM_S8_UINT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> depth;
        g_Depth.Reset();
        if (FAILED(g_Device->CreateTexture2D(&td, nullptr, &depth)) || FAILED(g_Device->CreateDepthStencilView(depth.Get(), nullptr, &g_Depth))) return false;
        g_Width  = desc.Width;
        g_Height = desc.Height;
    }
    g_Context->ClearDepthStencilView(g_Depth.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    g_Context->OMSetRenderTargets(1, g_Target.GetAddressOf(), g_Depth.Get());
    g_Context->OMSetBlendState(nullptr, nullptr, 0xffffffff);

    Renderer::BeginNewFrame();
    Renderer::SetViewMatrix(view);
    Renderer::SetProjectionMatrix(projection);
    // 影の絵は作らないので、影の範囲の外を指して「影なし」にする(床の影は PreviewScene が描く)
    Renderer::SetShadowVPMatrix(XMMatrixTranslation(0.0f, 0.0f, 1.0e6f));

    LIGHT light = {};
    light.Enable = TRUE;
    XMStoreFloat4(&light.Direction, XMVector3Normalize(XMVectorSet(0.35f, -0.80f, 0.55f, 0.0f)));
    light.Diffuse        = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
    light.Ambient        = XMFLOAT4(0.4f, 0.4f, 0.4f, 1.0f);
    light.CameraPosition = XMFLOAT4(eye.x, eye.y, eye.z, 1.0f);
    light.FogStart       = 1.0e5f;      // 霧なし
    light.FogEnd         = 2.0e5f;
    Renderer::SetLight(light);
    return true;
}

void EditorRenderer::End()
{
    // エフェクトや背景は、初期状態のままのところがある前提で描くので戻す
    g_Context->OMSetRenderTargets(1, g_Target.GetAddressOf(), nullptr);
    g_Context->OMSetDepthStencilState(nullptr, 0);
    g_Context->RSSetState(nullptr);
    g_Target.Reset();
}
