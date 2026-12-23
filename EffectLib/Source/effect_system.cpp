#include "fx/effect_system.h"
#include <cstring>

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace fx {

namespace {
    const UINT SLOT_FRAME  = 8;   // VS b8
    const UINT SLOT_PARAMS = 9;   // PS b9

    // fx_billboard_vs の cbuffer FxFrame と同じ並び
    struct FrameCB {
        XMFLOAT4X4 viewProj;
        XMFLOAT4   cameraRight;
        XMFLOAT4   cameraUp;
    };

    bool CreateDynamicBuffer(ID3D11Device* device, UINT bytes, UINT bind, ID3D11Buffer** out)
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage          = D3D11_USAGE_DYNAMIC;
        bd.ByteWidth      = bytes;
        bd.BindFlags      = bind;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(device->CreateBuffer(&bd, nullptr, out));
    }

    bool Upload(ID3D11DeviceContext* ctx, ID3D11Buffer* buffer, const void* data, size_t bytes)
    {
        D3D11_MAPPED_SUBRESOURCE map = {};
        if (FAILED(ctx->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
        memcpy(map.pData, data, bytes);
        ctx->Unmap(buffer, 0);
        return true;
    }

    // Draw で変えるステートを覚えておき、抜けるときに元へ戻す
    class StateScope {
    public:
        explicit StateScope(ID3D11DeviceContext* ctx) : m_Ctx(ctx)
        {
            ctx->OMGetBlendState(&m_Blend, m_BlendFactor, &m_SampleMask);
            ctx->OMGetDepthStencilState(&m_Depth, &m_StencilRef);
            ctx->RSGetState(&m_Raster);
            ctx->IAGetPrimitiveTopology(&m_Topology);
            ctx->IAGetInputLayout(&m_Layout);
            ctx->IAGetVertexBuffers(0, 1, &m_VB, &m_Stride, &m_Offset);
            ctx->VSGetShader(&m_VS, nullptr, nullptr);
            ctx->PSGetShader(&m_PS, nullptr, nullptr);
        }
        ~StateScope()
        {
            m_Ctx->OMSetBlendState(m_Blend.Get(), m_BlendFactor, m_SampleMask);
            m_Ctx->OMSetDepthStencilState(m_Depth.Get(), m_StencilRef);
            m_Ctx->RSSetState(m_Raster.Get());
            m_Ctx->IASetPrimitiveTopology(m_Topology);
            m_Ctx->IASetInputLayout(m_Layout.Get());
            m_Ctx->IASetVertexBuffers(0, 1, m_VB.GetAddressOf(), &m_Stride, &m_Offset);
            m_Ctx->VSSetShader(m_VS.Get(), nullptr, 0);
            m_Ctx->PSSetShader(m_PS.Get(), nullptr, 0);
        }
        StateScope(const StateScope&) = delete;
        StateScope& operator=(const StateScope&) = delete;

    private:
        ID3D11DeviceContext*            m_Ctx;
        ComPtr<ID3D11BlendState>        m_Blend;
        ComPtr<ID3D11DepthStencilState> m_Depth;
        ComPtr<ID3D11RasterizerState>   m_Raster;
        ComPtr<ID3D11InputLayout>       m_Layout;
        ComPtr<ID3D11Buffer>            m_VB;
        ComPtr<ID3D11VertexShader>      m_VS;
        ComPtr<ID3D11PixelShader>       m_PS;
        D3D11_PRIMITIVE_TOPOLOGY        m_Topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        float                           m_BlendFactor[4] = {};
        UINT                            m_SampleMask = 0xffffffff;
        UINT                            m_StencilRef = 0;
        UINT                            m_Stride = 0;
        UINT                            m_Offset = 0;
    };
}

// =================================================================
// 初期化 / 終了
// =================================================================
bool EffectSystem::Init(ID3D11Device* device, ID3D11DeviceContext* context, const std::string& shaderDir)
{
    if (!device || !context) return false;
    m_Device  = device;
    m_Context = context;
    m_Shaders.Init(device, shaderDir);

    if (!ReloadShader(VERTEX_SHADER)) return false;

    if (!CreateDynamicBuffer(device, sizeof(Instance) * MAX_INSTANCES, D3D11_BIND_VERTEX_BUFFER, &m_InstanceBuffer)) return false;
    if (!CreateDynamicBuffer(device, sizeof(FrameCB), D3D11_BIND_CONSTANT_BUFFER, &m_FrameBuffer)) return false;
    if (!CreateDynamicBuffer(device, MAX_PARAM_BYTES, D3D11_BIND_CONSTANT_BUFFER, &m_ParamBuffer)) return false;

    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable           = TRUE;
    bl.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    bl.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_ZERO;
    bl.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device->CreateBlendState(&bl, &m_BlendAlpha))) return false;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    if (FAILED(device->CreateBlendState(&bl, &m_BlendAdditive))) return false;

    D3D11_DEPTH_STENCIL_DESC ds = {};
    ds.DepthEnable    = FALSE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc      = D3D11_COMPARISON_ALWAYS;
    if (FAILED(device->CreateDepthStencilState(&ds, &m_DepthOff))) return false;
    ds.DepthEnable = TRUE;
    ds.DepthFunc   = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device->CreateDepthStencilState(&ds, &m_DepthTest))) return false;

    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode        = D3D11_FILL_SOLID;
    rd.CullMode        = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(device->CreateRasterizerState(&rd, &m_NoCull))) return false;

    m_Instances.resize(MAX_INSTANCES);
    Clear();
    return true;
}

void EffectSystem::Uninit()
{
    Clear();
    m_Effects.clear();
    m_NoCull.Reset();
    m_DepthTest.Reset();
    m_DepthOff.Reset();
    m_BlendAdditive.Reset();
    m_BlendAlpha.Reset();
    m_ParamBuffer.Reset();
    m_FrameBuffer.Reset();
    m_InstanceBuffer.Reset();
    m_Layout.Reset();
    m_VS.Reset();
    m_Shaders.Uninit();
    m_Context.Reset();
    m_Device.Reset();
}

// =================================================================
// シェーダーの差し替え
// =================================================================
bool EffectSystem::SetVertexShader(const std::vector<unsigned char>& code)
{
    const D3D11_INPUT_ELEMENT_DESC desc[] = {
        { "INST_CENTER", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,  0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INST_COLOR",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
        { "INST_INFO",   0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
    };
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11InputLayout>  layout;
    if (!m_Device || code.empty()) return false;
    if (FAILED(m_Device->CreateVertexShader(code.data(), code.size(), nullptr, &vs))) return false;
    if (FAILED(m_Device->CreateInputLayout(desc, ARRAYSIZE(desc), code.data(), code.size(), &layout))) return false;
    m_VS     = vs;
    m_Layout = layout;
    return true;
}

bool EffectSystem::ReplaceShader(const std::string& name, const std::vector<unsigned char>& code)
{
    return name == VERTEX_SHADER ? SetVertexShader(code) : m_Shaders.Replace(name, code);
}

bool EffectSystem::ReloadShader(const std::string& name)
{
    std::vector<unsigned char> code;
    return m_Shaders.ReadFile(name + ".cso", code) && ReplaceShader(name, code);
}

// =================================================================
// 登録と再生
// =================================================================
bool EffectSystem::Register(const EffectDef& def)
{
    for (const LayerDef& layer : def.layers) {
        if (!m_Shaders.Load(layer.shader)) return false;
    }
    for (EffectDef& e : m_Effects) {
        if (e.name == def.name) { e = def; return true; }
    }
    m_Effects.push_back(def);
    return true;
}

const EffectDef* EffectSystem::Find(const char* name) const
{
    for (const EffectDef& e : m_Effects) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

Handle EffectSystem::Play(const char* name, const PlayParams& params)
{
    const EffectDef* def = Find(name);
    if (!def) return 0;

    // 空きが無ければ、一番長く再生しているものを上書きする
    Playback* slot = &m_Playbacks[0];
    for (Playback& p : m_Playbacks) {
        if (p.handle == 0) { slot = &p; break; }
        if (p.time > slot->time) slot = &p;
    }

    slot->handle = m_NextHandle++;
    if (m_NextHandle == 0) m_NextHandle = 1;
    slot->effect = (int)(def - m_Effects.data());
    slot->time   = 0.0f;
    slot->seed   = (params.seed ? params.seed : m_SeedCounter++) % 997;   // シェーダーの float でも誤差が出ない範囲に収める
    slot->params = params;
    return slot->handle;
}

void EffectSystem::Stop(Handle handle)
{
    if (handle == 0) return;
    for (Playback& p : m_Playbacks) {
        if (p.handle == handle) p.handle = 0;
    }
}

bool EffectSystem::IsPlaying(Handle handle) const
{
    if (handle == 0) return false;
    for (const Playback& p : m_Playbacks) {
        if (p.handle == handle) return true;
    }
    return false;
}

void EffectSystem::SetTime(Handle handle, float time)
{
    if (handle == 0) return;
    for (Playback& p : m_Playbacks) {
        if (p.handle == handle) p.time = time;
    }
}

void EffectSystem::Clear()
{
    for (Playback& p : m_Playbacks) p.handle = 0;
}

void EffectSystem::Update(float dt)
{
    for (Playback& p : m_Playbacks) {
        if (p.handle == 0) continue;
        p.time += dt;
        if (p.time >= Duration(m_Effects[p.effect], p.params.power, p.params.level)) p.handle = 0;
    }
}

// =================================================================
// 描画
// =================================================================
void EffectSystem::Draw(Stage stage, FXMMATRIX view, CXMMATRIX proj)
{
    m_Stats = DrawStats();
    if (!m_Context || !m_NoCull) return;

    const int batches = BuildBatches(stage);
    if (batches == 0) return;
    if (!Upload(m_Context.Get(), m_InstanceBuffer.Get(), m_Instances.data(), sizeof(Instance) * m_Stats.instances)) return;

    FrameCB frame;
    XMStoreFloat4x4(&frame.viewProj, XMMatrixTranspose(XMMatrixMultiply(view, proj)));
    // ビュー行列の回転部分の逆行列(=転置)から、カメラの右と上を取り出す
    XMMATRIX camera = XMMatrixInverse(nullptr, view);
    XMStoreFloat4(&frame.cameraRight, camera.r[0]);
    XMStoreFloat4(&frame.cameraUp, camera.r[1]);
    if (!Upload(m_Context.Get(), m_FrameBuffer.Get(), &frame, sizeof(frame))) return;

    DrawBatches(batches);
}

// 再生中の全エフェクトを、レイヤーごとに1つのまとまりへ集める
int EffectSystem::BuildBatches(Stage stage)
{
    int batches = 0;
    for (int e = 0; e < (int)m_Effects.size(); ++e) {
        const EffectDef& def = m_Effects[e];
        if (def.stage != stage) continue;

        for (int l = 0; l < (int)def.layers.size(); ++l) {
            const int first = m_Stats.instances;
            for (const Playback& p : m_Playbacks) {
                if (p.handle == 0 || p.effect != e) continue;
                const int room = MAX_INSTANCES - m_Stats.instances;
                if (room <= 0 || batches >= MAX_BATCHES) { ++m_Stats.dropped; continue; }
                m_Stats.instances += BuildInstances(def.layers[l], l, p.params, p.seed, p.time,
                                                    m_Instances.data() + m_Stats.instances, room);
            }
            const int count = m_Stats.instances - first;
            if (count == 0) continue;

            Batch& b = m_Batches[batches++];
            b.layer  = &def.layers[l];
            b.shader = m_Shaders.Find(def.layers[l].shader);
            b.first  = first;
            b.count  = count;
        }
    }
    return batches;
}

void EffectSystem::DrawBatches(int batchCount)
{
    ID3D11DeviceContext* ctx = m_Context.Get();
    StateScope restore(ctx);

    const UINT stride = sizeof(Instance), offset = 0;
    ctx->IASetInputLayout(m_Layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->IASetVertexBuffers(0, 1, m_InstanceBuffer.GetAddressOf(), &stride, &offset);
    ctx->VSSetShader(m_VS.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(SLOT_FRAME, 1, m_FrameBuffer.GetAddressOf());
    ctx->PSSetConstantBuffers(SLOT_PARAMS, 1, m_ParamBuffer.GetAddressOf());
    ctx->RSSetState(m_NoCull.Get());

    const float blendFactor[4] = {};
    for (int i = 0; i < batchCount; ++i) {
        const Batch& b = m_Batches[i];
        if (!b.shader) continue;
        WriteParams(b);
        ctx->PSSetShader(b.shader->ps.Get(), nullptr, 0);
        ctx->OMSetBlendState((b.layer->blend == Blend::Additive ? m_BlendAdditive : m_BlendAlpha).Get(), blendFactor, 0xffffffff);
        ctx->OMSetDepthStencilState((b.layer->depthTest ? m_DepthTest : m_DepthOff).Get(), 0);
        ctx->DrawInstanced(4, (UINT)b.count, 0, (UINT)b.first);
        ++m_Stats.drawCalls;
    }
}

// シェーダーの初期値に、レイヤーで指定された値を名前で重ねて送る
void EffectSystem::WriteParams(const Batch& batch)
{
    if (batch.shader->paramBytes == 0) return;

    unsigned char data[MAX_PARAM_BYTES] = {};
    for (const ParamInfo& info : batch.shader->params) {
        const float* value = info.defaults;
        for (const ShaderParam& p : batch.layer->params) {
            if (p.components == info.components && p.name == info.name) { value = p.value; break; }
        }
        memcpy(data + info.offset, value, sizeof(float) * info.components);
    }
    Upload(m_Context.Get(), m_ParamBuffer.Get(), data, sizeof(data));
}

} // namespace fx
