#define _CRT_SECURE_NO_WARNINGS
#include "skinned_model.h"
#include "renderer.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>

#define CGLTF_IMPLEMENTATION
#include "../ThirdParty/cgltf/cgltf.h"

using namespace DirectX;
using Microsoft::WRL::ComPtr;

namespace {
    // 頂点: 標準の VERTEX_3D と同じ並びに、ジョイント番号(4つ)と重み(4つ)を足したもの
    struct SkinVertex {
        VERTEX_3D v;
        unsigned char joints[4];
        float weights[4];
    };

    // 右手系(glTF) → 左手系(エンジン)。Z を反転する
    XMMATRIX FlipZ() { return XMMatrixScaling(1.0f, 1.0f, -1.0f); }

    XMMATRIX ToMatrix(const float* m16)
    {
        XMFLOAT4X4 f;
        memcpy(&f, m16, sizeof(float) * 16);   // glTFは列優先。そのまま読むと行ベクトル用の行列になる
        return XMLoadFloat4x4(&f);
    }

    std::string DirOf(const std::string& path)
    {
        size_t p = path.find_last_of("/\\");
        return (p == std::string::npos) ? std::string() : path.substr(0, p + 1);
    }

    bool ReadFile(const std::string& path, std::vector<unsigned char>& out)
    {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        if (sz <= 0) { fclose(f); return false; }
        out.resize((size_t)sz);
        size_t rd = fread(out.data(), 1, (size_t)sz, f);
        fclose(f);
        return rd == (size_t)sz;
    }

    // PNG/JPEG などのバイト列を WIC で読んで、ミップ付きの SRV にする
    ComPtr<ID3D11ShaderResourceView> CreateSrvFromMemory(const unsigned char* data, size_t size)
    {
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<IWICImagingFactory> fc;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fc)))) return srv;
        ComPtr<IWICStream> stream;
        if (FAILED(fc->CreateStream(&stream))) return srv;
        if (FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)size))) return srv;
        ComPtr<IWICBitmapDecoder> dec;
        if (FAILED(fc->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return srv;
        ComPtr<IWICBitmapFrameDecode> fr;
        if (FAILED(dec->GetFrame(0, &fr))) return srv;
        ComPtr<IWICFormatConverter> cnv;
        if (FAILED(fc->CreateFormatConverter(&cnv))) return srv;
        if (FAILED(cnv->Initialize(fr.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return srv;
        UINT w = 0, h = 0;
        cnv->GetSize(&w, &h);
        if (w == 0 || h == 0) return srv;
        std::vector<BYTE> px((size_t)w * h * 4);
        if (FAILED(cnv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) return srv;

        ID3D11Device* dev = Renderer::GetDevice();
        ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w; td.Height = h; td.MipLevels = 0; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) return srv;
        ctx->UpdateSubresource(tex.Get(), 0, nullptr, px.data(), w * 4, 0);
        if (FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &srv))) return srv;
        ctx->GenerateMips(srv.Get());
        return srv;
    }

    ComPtr<ID3D11ShaderResourceView> LoadImageSrv(const cgltf_image* img, const std::string& baseDir)
    {
        if (!img) return nullptr;
        if (img->buffer_view && img->buffer_view->buffer && img->buffer_view->buffer->data) {
            const unsigned char* p = static_cast<const unsigned char*>(img->buffer_view->buffer->data) + img->buffer_view->offset;
            return CreateSrvFromMemory(p, img->buffer_view->size);
        }
        if (img->uri && strncmp(img->uri, "data:", 5) != 0) {
            std::string uri = img->uri;
            std::vector<char> tmp(uri.begin(), uri.end());
            tmp.push_back('\0');
            cgltf_decode_uri(tmp.data());
            std::vector<unsigned char> bytes;
            if (ReadFile(baseDir + tmp.data(), bytes)) return CreateSrvFromMemory(bytes.data(), bytes.size());
        }
        return nullptr;
    }

    bool ContainsNoCase(const std::string& s, const char* key)
    {
        std::string a = s, b = key;
        std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return (char)tolower(c); });
        std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return (char)tolower(c); });
        return a.find(b) != std::string::npos;
    }
}

SkinnedModel::~SkinnedModel() { Release(); }

void SkinnedModel::Release()
{
    m_Loaded = false;
    m_NodeNames.clear();
    m_Nodes.clear(); m_Order.clear(); m_JointNode.clear(); m_InvBind.clear(); m_Clips.clear(); m_Prims.clear(); m_Bones.clear();
    m_Rest = Pose();
    m_Cur = m_Prev = -1;
    m_BoneCB.Reset();
    if (m_VS) { m_VS->Release(); m_VS = nullptr; }
    if (m_PS) { m_PS->Release(); m_PS = nullptr; }
    if (m_GhostPS) { m_GhostPS->Release(); m_GhostPS = nullptr; }
    if (m_IL) { m_IL->Release(); m_IL = nullptr; }
}

bool SkinnedModel::Load(const std::string& path)
{
    Release();

    cgltf_options opt = {};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success || !data) return false;
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success || data->skins_count == 0) {
        cgltf_free(data);
        return false;
    }
    const std::string baseDir = DirOf(path);
    const cgltf_skin* skin = &data->skins[0];

    // --- ノード（親子と静止姿勢。左手系へ変換）---
    const int nodeCount = (int)data->nodes_count;
    m_Nodes.resize(nodeCount);
    m_NodeNames.assign(nodeCount, std::string());
    m_Rest.t.resize(nodeCount); m_Rest.r.resize(nodeCount); m_Rest.s.resize(nodeCount);
    for (int i = 0; i < nodeCount; ++i) {
        const cgltf_node* n = &data->nodes[i];
        m_Nodes[i].parent = n->parent ? (int)(n->parent - data->nodes) : -1;
        m_NodeNames[i] = n->name ? n->name : "";
        XMFLOAT3 t(0, 0, 0), s(1, 1, 1);
        XMFLOAT4 r(0, 0, 0, 1);
        if (n->has_matrix) {
            XMMATRIX m = FlipZ() * ToMatrix(n->matrix) * FlipZ();
            XMVECTOR sc, rq, tr;
            XMMatrixDecompose(&sc, &rq, &tr, m);
            XMStoreFloat3(&s, sc); XMStoreFloat4(&r, rq); XMStoreFloat3(&t, tr);
        } else {
            if (n->has_translation) t = XMFLOAT3(n->translation[0], n->translation[1], -n->translation[2]);
            if (n->has_rotation)    r = XMFLOAT4(-n->rotation[0], -n->rotation[1], n->rotation[2], n->rotation[3]);
            if (n->has_scale)       s = XMFLOAT3(n->scale[0], n->scale[1], n->scale[2]);
        }
        m_Rest.t[i] = t; m_Rest.r[i] = r; m_Rest.s[i] = s;
    }
    // 親が先に来る並び(親が子より後ろにあるファイルにも備える)
    {
        std::vector<char> done(nodeCount, 0);
        m_Order.reserve(nodeCount);
        for (int pass = 0; pass < nodeCount && (int)m_Order.size() < nodeCount; ++pass) {
            for (int i = 0; i < nodeCount; ++i) {
                if (done[i]) continue;
                const int p = m_Nodes[i].parent;
                if (p < 0 || done[p]) { done[i] = 1; m_Order.push_back(i); }
            }
        }
    }

    // --- スキン（ジョイントと逆バインド行列）---
    const int jointCount = (int)(std::min)((cgltf_size)MAX_BONES, skin->joints_count);
    m_JointNode.resize(jointCount);
    m_InvBind.resize(jointCount);
    for (int j = 0; j < jointCount; ++j) {
        m_JointNode[j] = (int)(skin->joints[j] - data->nodes);
        XMMATRIX ib = XMMatrixIdentity();
        if (skin->inverse_bind_matrices) {
            float f[16];
            cgltf_accessor_read_float(skin->inverse_bind_matrices, j, f, 16);
            ib = FlipZ() * ToMatrix(f) * FlipZ();
        }
        XMStoreFloat4x4(&m_InvBind[j], ib);
    }
    for (int i = 0; i < nodeCount; ++i) {
        if (data->nodes[i].mesh && data->nodes[i].skin == skin) { m_MeshNode = i; break; }
    }

    // --- メッシュ（スキン付きのプリミティブだけ）---
    m_MinY = 1e9f; m_MaxY = -1e9f;
    ID3D11Device* dev = Renderer::GetDevice();
    for (int ni = 0; ni < nodeCount; ++ni) {
        const cgltf_node* n = &data->nodes[ni];
        if (!n->mesh || n->skin != skin) continue;
        for (cgltf_size pi = 0; pi < n->mesh->primitives_count; ++pi) {
            const cgltf_primitive* prim = &n->mesh->primitives[pi];
            if (prim->type != cgltf_primitive_type_triangles) continue;
            const cgltf_accessor *aPos = nullptr, *aNor = nullptr, *aUv = nullptr, *aJoint = nullptr, *aWeight = nullptr;
            for (cgltf_size ai = 0; ai < prim->attributes_count; ++ai) {
                const cgltf_attribute* at = &prim->attributes[ai];
                if (at->type == cgltf_attribute_type_position) aPos = at->data;
                else if (at->type == cgltf_attribute_type_normal) aNor = at->data;
                else if (at->type == cgltf_attribute_type_texcoord && at->index == 0) aUv = at->data;
                else if (at->type == cgltf_attribute_type_joints && at->index == 0) aJoint = at->data;
                else if (at->type == cgltf_attribute_type_weights && at->index == 0) aWeight = at->data;
            }
            if (!aPos || !aJoint || !aWeight) continue;

            XMFLOAT4 color(1, 1, 1, 1);
            ComPtr<ID3D11ShaderResourceView> tex;
            if (prim->material && prim->material->has_pbr_metallic_roughness) {
                const float* c = prim->material->pbr_metallic_roughness.base_color_factor;
                color = XMFLOAT4(c[0], c[1], c[2], 1.0f);
                if (c[0] + c[1] + c[2] < 0.001f) color = XMFLOAT4(1, 1, 1, 1);   // 基本色の指定が無い素材(テクスチャで色を決める)
                const cgltf_texture* ct = prim->material->pbr_metallic_roughness.base_color_texture.texture;
                if (ct) tex = LoadImageSrv(ct->image, baseDir);
            }

            const cgltf_size vc = aPos->count;
            std::vector<SkinVertex> verts(vc);
            for (cgltf_size v = 0; v < vc; ++v) {
                SkinVertex& sv = verts[v];
                float p[3] = {0, 0, 0}, nr[3] = {0, 1, 0}, uv[2] = {0, 0}, w[4] = {1, 0, 0, 0};
                cgltf_uint jn[4] = {0, 0, 0, 0};
                cgltf_accessor_read_float(aPos, v, p, 3);
                if (aNor) cgltf_accessor_read_float(aNor, v, nr, 3);
                if (aUv) cgltf_accessor_read_float(aUv, v, uv, 2);
                cgltf_accessor_read_uint(aJoint, v, jn, 4);
                cgltf_accessor_read_float(aWeight, v, w, 4);
                sv.v.Position = XMFLOAT3(p[0], p[1], -p[2]);
                sv.v.Normal   = XMFLOAT3(nr[0], nr[1], -nr[2]);
                sv.v.Diffuse  = color;
                sv.v.TexCoord = XMFLOAT2(uv[0], uv[1]);
                sv.v.Tangent  = XMFLOAT3(1, 0, 0);
                float wsum = w[0] + w[1] + w[2] + w[3];
                for (int k = 0; k < 4; ++k) {
                    sv.joints[k] = (unsigned char)((jn[k] < (cgltf_uint)jointCount) ? jn[k] : 0);
                    sv.weights[k] = (wsum > 0.0001f) ? w[k] / wsum : (k == 0 ? 1.0f : 0.0f);
                }
                m_MinY = (std::min)(m_MinY, p[1]);
                m_MaxY = (std::max)(m_MaxY, p[1]);
            }

            std::vector<unsigned int> idx;
            if (prim->indices) {
                idx.resize(prim->indices->count);
                for (cgltf_size k = 0; k < idx.size(); ++k) idx[k] = (unsigned int)cgltf_accessor_read_index(prim->indices, k);
            } else {
                idx.resize(vc);
                for (cgltf_size k = 0; k < vc; ++k) idx[k] = (unsigned int)k;
            }
            for (size_t k = 0; k + 2 < idx.size(); k += 3) std::swap(idx[k + 1], idx[k + 2]);   // Z反転で巻き順が逆になる分を戻す

            Prim out;
            D3D11_BUFFER_DESC bd{};
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.ByteWidth = (UINT)(sizeof(SkinVertex) * verts.size());
            D3D11_SUBRESOURCE_DATA sd{};
            sd.pSysMem = verts.data();
            if (FAILED(dev->CreateBuffer(&bd, &sd, &out.vb))) continue;
            bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
            bd.ByteWidth = (UINT)(sizeof(unsigned int) * idx.size());
            sd.pSysMem = idx.data();
            if (FAILED(dev->CreateBuffer(&bd, &sd, &out.ib))) continue;
            out.indexCount = (UINT)idx.size();
            out.tex = tex;
            m_Prims.push_back(std::move(out));
        }
    }
    if (m_Prims.empty()) { cgltf_free(data); Release(); return false; }
    if (m_MaxY <= m_MinY) { m_MinY = 0.0f; m_MaxY = 1.0f; }

    // --- アニメーション（このファイルに入っているもの）---
    AppendClips(data, false);

    cgltf_free(data);

    // --- GPU（シェーダー・入力レイアウト・ボーン用の定数バッファ）---
    {
        const std::string vsPath = Renderer::ResolveShaderPath("skinned_vs.cso");
        std::vector<unsigned char> code;
        if (!ReadFile(vsPath, code)) { Release(); return false; }
        if (FAILED(dev->CreateVertexShader(code.data(), code.size(), nullptr, &m_VS))) { Release(); return false; }
        const D3D11_INPUT_ELEMENT_DESC il[] = {
            {"POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR",        0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TANGENT",      0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT,      0, 60, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 64, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (FAILED(dev->CreateInputLayout(il, 7, code.data(), code.size(), &m_IL))) { Release(); return false; }
        Renderer::CreatePixelShader(&m_PS, Renderer::ResolveShaderPath("pixelShader.cso").c_str());
        Renderer::CreatePixelShader(&m_GhostPS, Renderer::ResolveShaderPath("skinned_ghost_ps.cso").c_str());

        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = sizeof(float) * 16 * MAX_BONES + sizeof(float) * 4;
        cbd.Usage = D3D11_USAGE_DEFAULT;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, &m_BoneCB))) { Release(); return false; }
    }

    m_Bones.resize(MAX_BONES);
    for (auto& b : m_Bones) XMStoreFloat4x4(&b, XMMatrixIdentity());
    m_Loaded = true;
    BuildBones(m_Rest);
    return true;
}

void SkinnedModel::AppendClips(const cgltf_data* data, bool byName)
{
    for (cgltf_size ai = 0; ai < data->animations_count; ++ai) {
        const cgltf_animation* an = &data->animations[ai];
        Clip clip;
        clip.name = an->name ? an->name : ("clip" + std::to_string(ai));
        for (cgltf_size ci = 0; ci < an->channels_count; ++ci) {
            const cgltf_animation_channel* ch = &an->channels[ci];
            if (!ch->target_node || !ch->sampler) continue;
            Channel c;
            if (byName) {
                c.node = -1;
                for (size_t q = 0; q < m_NodeNames.size(); ++q) {
                    if (ch->target_node->name && m_NodeNames[q] == ch->target_node->name) { c.node = (int)q; break; }
                }
                if (c.node < 0) continue;     // この骨は読み込み済みのモデルに無い
            } else {
                c.node = (int)(ch->target_node - data->nodes);
            }
            if (ch->target_path == cgltf_animation_path_type_translation) { c.path = 0; c.comps = 3; }
            else if (ch->target_path == cgltf_animation_path_type_rotation) { c.path = 1; c.comps = 4; }
            else if (ch->target_path == cgltf_animation_path_type_scale) { c.path = 2; c.comps = 3; }
            else continue;
            const cgltf_animation_sampler* sm = ch->sampler;
            c.step = (sm->interpolation == cgltf_interpolation_type_step);
            const bool cubic = (sm->interpolation == cgltf_interpolation_type_cubic_spline);
            const cgltf_size kc = sm->input->count;
            c.times.resize(kc);
            c.values.resize(kc * c.comps);
            for (cgltf_size k = 0; k < kc; ++k) {
                cgltf_accessor_read_float(sm->input, k, &c.times[k], 1);
                float v[4] = {0, 0, 0, 1};
                cgltf_accessor_read_float(sm->output, cubic ? (3 * k + 1) : k, v, c.comps);
                if (c.path == 0) v[2] = -v[2];
                else if (c.path == 1) { v[0] = -v[0]; v[1] = -v[1]; }
                for (int q = 0; q < c.comps; ++q) c.values[k * c.comps + q] = v[q];
                clip.duration = (std::max)(clip.duration, c.times[k]);
            }
            clip.channels.push_back(std::move(c));
        }
        m_Clips.push_back(std::move(clip));
    }

}

bool SkinnedModel::LoadAnimations(const std::string& path)
{
    if (!m_Loaded) return false;
    cgltf_options opt = {};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success || !data) return false;
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) { cgltf_free(data); return false; }
    const size_t before = m_Clips.size();
    AppendClips(data, true);
    cgltf_free(data);
    return m_Clips.size() > before;
}

int SkinnedModel::FindClip(const char* keyword) const
{
    // 名前が完全一致 → 前方一致 → 部分一致 の順で探す（"idle" が "Jump_Idle" より "Idle_A" に当たるように）
    std::string key = keyword;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return (char)tolower(c); });
    int prefixHit = -1, containHit = -1;
    for (int i = 0; i < (int)m_Clips.size(); ++i) {
        std::string n = m_Clips[i].name;
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)tolower(c); });
        if (n == key) return i;
        if (prefixHit < 0 && n.compare(0, key.size(), key) == 0) prefixHit = i;
        if (containHit < 0 && n.find(key) != std::string::npos) containHit = i;
    }
    return (prefixHit >= 0) ? prefixHit : containHit;
}

void SkinnedModel::Play(int clip, bool loop, float fadeSec, float speed, float startTime)
{
    if (!m_Loaded || clip < 0 || clip >= (int)m_Clips.size()) return;
    m_Speed = speed;
    if (clip == m_Cur) { m_Loop = loop; return; }
    m_Prev = m_Cur;
    m_PrevTime = m_Time;
    m_Cur = clip;
    m_Time = startTime;
    m_Loop = loop;
    m_FadeTotal = m_FadeLeft = (m_Prev >= 0) ? (std::max)(0.0f, fadeSec) : 0.0f;
}

void SkinnedModel::SamplePose(int clip, float time, Pose& out) const
{
    out = m_Rest;
    if (clip < 0 || clip >= (int)m_Clips.size()) return;
    for (const Channel& c : m_Clips[clip].channels) {
        if (c.times.empty()) continue;
        const size_t last = c.times.size() - 1;
        size_t i0 = 0, i1 = 0;
        float f = 0.0f;
        if (time >= c.times[last]) { i0 = i1 = last; }
        else if (time > c.times[0]) {
            i1 = (size_t)(std::upper_bound(c.times.begin(), c.times.end(), time) - c.times.begin());
            i0 = i1 - 1;
            const float span = c.times[i1] - c.times[i0];
            f = (span > 1e-6f) ? (time - c.times[i0]) / span : 0.0f;
        }
        if (c.step) f = 0.0f;
        const float* a = &c.values[i0 * c.comps];
        const float* b = &c.values[i1 * c.comps];
        if (c.path == 1) {
            XMVECTOR q = XMQuaternionSlerp(XMVectorSet(a[0], a[1], a[2], a[3]), XMVectorSet(b[0], b[1], b[2], b[3]), f);
            XMStoreFloat4(&out.r[c.node], XMQuaternionNormalize(q));
        } else {
            XMFLOAT3 v(a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f);
            if (c.path == 0) out.t[c.node] = v; else out.s[c.node] = v;
        }
    }
}

void SkinnedModel::BuildBones(const Pose& pose)
{
    const int n = (int)m_Nodes.size();
    std::vector<XMMATRIX> global(n, XMMatrixIdentity());
    for (int i : m_Order) {
        XMMATRIX local = XMMatrixScalingFromVector(XMLoadFloat3(&pose.s[i]))
                       * XMMatrixRotationQuaternion(XMLoadFloat4(&pose.r[i]))
                       * XMMatrixTranslationFromVector(XMLoadFloat3(&pose.t[i]));
        const int p = m_Nodes[i].parent;
        global[i] = (p >= 0) ? local * global[p] : local;
    }
    XMMATRIX invMesh = XMMatrixIdentity();
    if (m_MeshNode >= 0) invMesh = XMMatrixInverse(nullptr, global[m_MeshNode]);
    for (size_t j = 0; j < m_JointNode.size(); ++j) {
        XMMATRIX ib = XMLoadFloat4x4(&m_InvBind[j]);
        XMMATRIX bone = ib * global[m_JointNode[j]] * invMesh;
        XMStoreFloat4x4(&m_Bones[j], XMMatrixTranspose(bone));   // HLSL は列優先で読むため転置して渡す
    }
}

void SkinnedModel::Update(float dt)
{
    if (!m_Loaded) return;
    Pose cur;
    if (m_Cur >= 0) {
        const float dur = m_Clips[m_Cur].duration;
        m_Time += dt * m_Speed;
        if (m_Loop && dur > 1e-4f) m_Time = fmodf(m_Time, dur);
        else if (m_Time > dur) m_Time = dur;
        if (m_HoldTime >= 0.0f && m_Time > m_HoldTime) m_Time = m_HoldTime;
        SamplePose(m_Cur, m_Time, cur);
    } else {
        cur = m_Rest;
    }

    if (m_FadeLeft > 0.0f && m_Prev >= 0) {
        const float dur = m_Clips[m_Prev].duration;
        m_PrevTime += dt * m_Speed;
        if (dur > 1e-4f) m_PrevTime = fmodf(m_PrevTime, dur);
        m_FadeLeft -= dt;
        const float f = 1.0f - (std::max)(0.0f, m_FadeLeft) / (std::max)(m_FadeTotal, 1e-4f);
        Pose prev;
        SamplePose(m_Prev, m_PrevTime, prev);
        for (size_t i = 0; i < cur.t.size(); ++i) {
            XMStoreFloat3(&cur.t[i], XMVectorLerp(XMLoadFloat3(&prev.t[i]), XMLoadFloat3(&cur.t[i]), f));
            XMStoreFloat3(&cur.s[i], XMVectorLerp(XMLoadFloat3(&prev.s[i]), XMLoadFloat3(&cur.s[i]), f));
            XMStoreFloat4(&cur.r[i], XMQuaternionSlerp(XMLoadFloat4(&prev.r[i]), XMLoadFloat4(&cur.r[i]), f));
        }
    }
    BuildBones(cur);
}

void SkinnedModel::DrawGhost(const XMMATRIX& world, const std::vector<XMFLOAT4X4>& bones, const XMFLOAT3& emission, float alpha)
{
    if (!m_Loaded || m_Prims.empty() || !m_GhostPS || bones.size() < (size_t)MAX_BONES) return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    std::vector<float> buf(16 * MAX_BONES + 4, 0.0f);
    memcpy(buf.data(), bones.data(), sizeof(float) * 16 * MAX_BONES);
    ctx->UpdateSubresource(m_BoneCB.Get(), 0, nullptr, buf.data(), 0, 0);
    ctx->VSSetConstantBuffers(8, 1, m_BoneCB.GetAddressOf());

    Renderer::SetWorldMatrix(world);
    ctx->IASetInputLayout(m_IL);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_VS, nullptr, 0);
    ctx->PSSetShader(m_GhostPS, nullptr, 0);
    ctx->RSSetState(Renderer::GetRasterizerStateCullBack());
    ctx->OMSetDepthStencilState(Renderer::GetDepthStateOutline(), 0);   // 深度は見るだけ(残像同士で欠けない)

    MATERIAL m{};
    m.Diffuse = XMFLOAT4(0, 0, 0, alpha);
    m.Emission = XMFLOAT4(emission.x, emission.y, emission.z, 1.0f);
    m.TextureEnable = FALSE;
    Renderer::SetMaterial(m);

    const UINT stride = sizeof(SkinVertex), offset = 0;
    for (const Prim& p : m_Prims) {
        ctx->IASetVertexBuffers(0, 1, p.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(p.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(p.indexCount, 0, 0);
    }
    ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
}

void SkinnedModel::Draw(const XMMATRIX& world, int pass, float outlineWidth)
{
    if (!m_Loaded || m_Prims.empty()) return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    // ボーン行列と、アウトラインの太さ
    {
        std::vector<float> buf(16 * MAX_BONES + 4, 0.0f);
        memcpy(buf.data(), m_Bones.data(), sizeof(float) * 16 * MAX_BONES);
        buf[16 * MAX_BONES] = (pass == 2) ? outlineWidth : 0.0f;
        ctx->UpdateSubresource(m_BoneCB.Get(), 0, nullptr, buf.data(), 0, 0);
        ctx->VSSetConstantBuffers(8, 1, m_BoneCB.GetAddressOf());
    }

    Renderer::SetWorldMatrix(world);
    ctx->IASetInputLayout(m_IL);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_VS, nullptr, 0);
    if (pass == 0) {
        ctx->PSSetShader(m_PS, nullptr, 0);
        ctx->RSSetState(Renderer::GetRasterizerStateCullBack());       // 表面を描く
        ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);   // 深度を書く(アウトラインが内側を塗りつぶさないように)
    } else if (pass == 1) {
        ctx->PSSetShader(nullptr, nullptr, 0);
    } else {
        ctx->PSSetShader(Renderer::GetOutlinePixelShader(), nullptr, 0);
        ctx->RSSetState(Renderer::GetRasterizerStateCullFront());      // 裏面を描く
        ctx->OMSetDepthStencilState(Renderer::GetDepthStateOutline(), 0);
    }

    const UINT stride = sizeof(SkinVertex), offset = 0;
    for (const Prim& p : m_Prims) {
        if (pass == 0) {
            MATERIAL m{};
            m.Diffuse = XMFLOAT4(1, 1, 1, 1);
            m.Ambient = XMFLOAT4(1, 1, 1, 1);
            m.Specular = XMFLOAT4(0.15f, 0.15f, 0.15f, 1.0f);
            m.Shininess = 16.0f;
            m.TextureEnable = p.tex ? TRUE : FALSE;
            Renderer::SetMaterial(m);
            Renderer::SetTexture(p.tex.Get());
        }
        ctx->IASetVertexBuffers(0, 1, p.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(p.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(p.indexCount, 0, 0);
    }
}
