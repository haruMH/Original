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
    m_Triangles.clear();
    m_Loaded = false;
    m_NodeNames.clear();
    m_Nodes.clear(); m_Order.clear(); m_JointNode.clear(); m_InvBind.clear(); m_Clips.clear(); m_Prims.clear(); m_Bones.clear();
    m_Hair.Clear(); m_HairWorldSet = false;
    m_ProcRot.clear(); m_ProcTrans.clear(); m_ClipWeight.clear(); m_ProcModelYaw = 0.0f; m_HasProcOffsets = false;
    for (auto& ik : m_ArmIK) ik = ArmIK();
    for (auto& pin : m_LegPin) pin = LegPin();
    m_IKHips = m_IKLArm = m_IKRArm = -1;
    m_Rest = Pose();
    m_Cur = m_Prev = -1;
    m_BoneCB.Reset();
    m_HairMask.Reset(); m_HairCB.Reset();
    if (m_VS) { m_VS->Release(); m_VS = nullptr; }
    if (m_PS) { m_PS->Release(); m_PS = nullptr; }
    if (m_GhostPS) { m_GhostPS->Release(); m_GhostPS = nullptr; }
    if (m_OutlinePS) { m_OutlinePS->Release(); m_OutlinePS = nullptr; }
    m_ShaderParam = 0.0f;
    if (m_IL) { m_IL->Release(); m_IL = nullptr; }
}

bool SkinnedModel::Load(const std::string& path)
{
    Release();

    cgltf_options opt = {};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success || !data) return false;
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        cgltf_free(data);
        return false;
    }
    const std::string baseDir = DirOf(path);
    const cgltf_skin* skin = (data->skins_count > 0) ? &data->skins[0] : nullptr;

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
    const int jointCount = skin ? (int)(std::min)((cgltf_size)MAX_BONES, skin->joints_count) : 0;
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
    if (skin) {
        for (int i = 0; i < nodeCount; ++i) {
            if (data->nodes[i].mesh && data->nodes[i].skin == skin) { m_MeshNode = i; break; }
        }
    }

    // --- メッシュ（スキン付き、またはスキン無しのプリミティブ）---
    m_MinY = 1e9f; m_MaxY = -1e9f;
    ID3D11Device* dev = Renderer::GetDevice();
    for (int ni = 0; ni < nodeCount; ++ni) {
        const cgltf_node* n = &data->nodes[ni];
        if (!n->mesh || (skin && n->skin != skin)) continue;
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
            if (!aPos || (skin && (!aJoint || !aWeight))) continue;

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
                if (aJoint) cgltf_accessor_read_uint(aJoint, v, jn, 4);
                if (aWeight) cgltf_accessor_read_float(aWeight, v, w, 4);
                sv.v.Position = XMFLOAT3(p[0], p[1], -p[2]);
                sv.v.Normal   = XMFLOAT3(nr[0], nr[1], -nr[2]);
                sv.v.Diffuse  = color;
                sv.v.TexCoord = XMFLOAT2(uv[0], uv[1]);
                sv.v.Tangent  = XMFLOAT3(1, 0, 0);
                float wsum = w[0] + w[1] + w[2] + w[3];
                for (int k = 0; k < 4; ++k) {
                    sv.joints[k] = (unsigned char)((jointCount > 0 && jn[k] < (cgltf_uint)jointCount) ? jn[k] : 0);
                    sv.weights[k] = (wsum > 0.0001f) ? w[k] / wsum : (k == 0 ? 1.0f : 0.0f);
                }
                m_MinY = (std::min)(m_MinY, p[1]);
                m_MaxY = (std::max)(m_MaxY, p[1]);
                if (m_VertexEdit && aPos->has_min && aPos->has_max)
                    m_VertexEdit(sv.v.Position, aPos->min[1], aPos->max[1] - aPos->min[1]);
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
            if (m_KeepTriangles) {
                for (unsigned int i : idx) m_Triangles.push_back(verts[i].v.Position);
            }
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
    m_ProcRot.assign(m_Nodes.size(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    m_ProcTrans.assign(m_Nodes.size(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    m_ClipWeight.assign(m_Nodes.size(), 1.0f);
    m_HasProcOffsets = false;
    m_Loaded = true;
    BuildBones(m_Rest);

    // 髪の揺れ: "hair_<束>_<段>" のノードがあれば有効にする(無いモデルでは何も起きない)
    {
        std::vector<int> parents(m_Nodes.size());
        for (size_t i = 0; i < m_Nodes.size(); ++i) parents[i] = m_Nodes[i].parent;
        if (m_Hair.Init(m_NodeNames, parents, m_Rest.t, m_Rest.r, m_Rest.s, m_Order, m_MeshNode)) {
            LOG_INFO("[SkinnedModel] hair sway: %d bones\n", (int)m_Hair.Bones().size());
        }
    }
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
        if (!clip.channels.empty()) m_Clips.push_back(std::move(clip));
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
    if (clip == m_Cur) { m_Speed = speed; m_Loop = loop; return; }
    m_FadeFromPose = m_FadeLeft > 0.0f && m_LastPose.r.size() == m_Rest.r.size();
    if (m_FadeFromPose) m_FadeFrom = m_LastPose;
    m_PrevSpeed = m_Speed;
    m_Speed = speed;
    m_Prev = m_Cur;
    m_PrevTime = m_Time;
    m_Cur = clip;
    m_Time = startTime;
    m_Loop = loop;
    m_FadeTotal = m_FadeLeft = (m_Prev >= 0) ? (std::max)(0.0f, fadeSec) : 0.0f;
}

void SkinnedModel::ResetPlayback()
{
    m_Cur = m_Prev = -1;
    m_Time = m_PrevTime = 0.0f;
    m_Speed = m_PrevSpeed = 1.0f;
    m_Loop = true;
    m_HoldTime = -1.0f;
    m_FadeLeft = m_FadeTotal = 0.0f;
    m_FadeFromPose = false;
    m_LastPose = Pose();
    std::fill(m_ProcRot.begin(), m_ProcRot.end(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    std::fill(m_ProcTrans.begin(), m_ProcTrans.end(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    std::fill(m_ClipWeight.begin(), m_ClipWeight.end(), 1.0f);
    m_ArmIK[0].weight = m_ArmIK[1].weight = 0.0f;
    for (auto& pin : m_LegPin) pin = LegPin();
    m_GripWeight = 0.0f;
    m_Hair.Reset();
    m_HairWorldSet = false;
    if (m_Loaded) BuildBones(m_Rest);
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
            if (c.path == 0) {
                if (!m_JointNode.empty() && c.node == m_JointNode[0]) {
                    v.x = m_Rest.t[c.node].x;
                    v.z = m_Rest.t[c.node].z;
                }
                out.t[c.node] = v;
            } else {
                out.s[c.node] = v;
            }
        }
    }
}

void SkinnedModel::BuildBones(const Pose& pose)
{
    const int n = (int)m_Nodes.size();
    std::vector<XMMATRIX> global(n, XMMatrixIdentity());
    XMMATRIX toChar = XMMatrixRotationY(m_ProcModelYaw);
    XMMATRIX fromChar = XMMatrixRotationY(-m_ProcModelYaw);
    if (m_HasProcOffsets && m_MeshNode >= 0) {
        XMMATRIX meshG = XMMatrixIdentity();
        for (int cur = m_MeshNode; cur >= 0; cur = m_Nodes[cur].parent) {
            XMMATRIX loc = XMMatrixScalingFromVector(XMLoadFloat3(&pose.s[cur]))
                         * XMMatrixRotationQuaternion(XMLoadFloat4(&pose.r[cur]))
                         * XMMatrixTranslationFromVector(XMLoadFloat3(&pose.t[cur]));
            meshG = meshG * loc;
        }
        toChar = XMMatrixInverse(nullptr, meshG) * XMMatrixRotationY(m_ProcModelYaw);
        toChar.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
        fromChar = XMMatrixInverse(nullptr, toChar);
    }
    for (int i : m_Order) {
        XMMATRIX local = XMMatrixScalingFromVector(XMLoadFloat3(&pose.s[i]))
                       * XMMatrixRotationQuaternion(XMLoadFloat4(&pose.r[i]))
                       * XMMatrixTranslationFromVector(XMLoadFloat3(&pose.t[i]));
        const int p = m_Nodes[i].parent;
        global[i] = (p >= 0) ? local * global[p] : local;

        if (m_HasProcOffsets) {
            if (i < (int)m_ProcRot.size()) {
                const XMFLOAT3& r = m_ProcRot[i];
                if (r.x != 0.0f || r.y != 0.0f || r.z != 0.0f) {
                    XMMATRIX rChar  = XMMatrixRotationRollPitchYaw(r.x, r.y, r.z);
                    XMMATRIX rModel = toChar * rChar * fromChar;
                    XMVECTOR pivot  = global[i].r[3];
                    global[i] = global[i]
                              * XMMatrixTranslationFromVector(XMVectorNegate(pivot))
                              * rModel
                              * XMMatrixTranslationFromVector(pivot);
                }
            }
            if (i < (int)m_ProcTrans.size()) {
                const XMFLOAT3& t = m_ProcTrans[i];
                if (t.x != 0.0f || t.y != 0.0f || t.z != 0.0f) {
                    XMVECTOR dt = XMVector3TransformNormal(XMLoadFloat3(&t), fromChar);
                    global[i].r[3] = XMVectorSetW(XMVectorAdd(global[i].r[3], dt), 1.0f);
                }
            }
        }
    }
    ApplyLegPin(global, pose, toChar, fromChar);
    ApplyArmIK(global);
    XMMATRIX invMesh = XMMatrixIdentity();
    if (m_MeshNode >= 0) invMesh = XMMatrixInverse(nullptr, global[m_MeshNode]);
    m_NodeGlobals.resize(n);
    for (int i = 0; i < n; ++i) {
        XMStoreFloat4x4(&m_NodeGlobals[i], global[i] * invMesh);
    }
    for (size_t j = 0; j < m_JointNode.size(); ++j) {
        XMMATRIX ib = XMLoadFloat4x4(&m_InvBind[j]);
        XMMATRIX bone = ib * global[m_JointNode[j]] * invMesh;
        XMStoreFloat4x4(&m_Bones[j], XMMatrixTranspose(bone));   // HLSL は列優先で読むため転置して渡す
    }
}

int SkinnedModel::FindNode(const char* keyword) const
{
    // 完全一致を優先し、無ければ部分一致（"Spine" が "Spine2"、"Head" が "HeadTop_End" に誤マッチしないように）
    if (!keyword || !*keyword) return -1;
    std::string kw = keyword;
    for (char& c : kw) c = (char)tolower((unsigned char)c);
    int containHit = -1;
    for (size_t i = 0; i < m_NodeNames.size(); ++i) {
        std::string name = m_NodeNames[i];
        for (char& c : name) c = (char)tolower((unsigned char)c);
        if (name == kw) return (int)i;
        if (containHit < 0 && name.find(kw) != std::string::npos) containHit = (int)i;
    }
    return containHit;
}

XMMATRIX SkinnedModel::GetSkinMatrix(int nodeIdx) const
{
    for (size_t j = 0; j < m_JointNode.size() && j < m_Bones.size(); ++j) {
        if (m_JointNode[j] == nodeIdx) return XMMatrixTranspose(XMLoadFloat4x4(&m_Bones[j]));   // m_Bones は転置して持っている
    }
    return XMMatrixIdentity();
}

bool SkinnedModel::SetCustomVertexShader(const char* csoFilename)
{
    if (!csoFilename) return false;
    std::vector<unsigned char> code;
    if (!ReadFile(Renderer::ResolveShaderPath(csoFilename), code)) return false;
    ID3D11VertexShader* vs = nullptr;
    if (FAILED(Renderer::GetDevice()->CreateVertexShader(code.data(), code.size(), nullptr, &vs))) return false;
    if (m_VS) m_VS->Release();
    m_VS = vs;
    return true;
}

XMMATRIX SkinnedModel::GetNodeMatrix(int nodeIdx) const
{
    if (nodeIdx < 0 || nodeIdx >= (int)m_NodeGlobals.size()) return XMMatrixIdentity();
    return XMLoadFloat4x4(&m_NodeGlobals[nodeIdx]);
}

void SkinnedModel::ClearProceduralOffsets()
{
    std::fill(m_ProcRot.begin(), m_ProcRot.end(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    std::fill(m_ProcTrans.begin(), m_ProcTrans.end(), XMFLOAT3(0.0f, 0.0f, 0.0f));
    std::fill(m_ClipWeight.begin(), m_ClipWeight.end(), 1.0f);
    for (auto& ik : m_ArmIK) ik.weight = 0.0f;
    for (auto& pin : m_LegPin) pin = LegPin();
    m_GripWeight = 0.0f;
    m_HasProcOffsets = false;
}

void SkinnedModel::SetNodeRotationOffset(int nodeIdx, const DirectX::XMFLOAT3& eulerRad)
{
    if (nodeIdx < 0 || nodeIdx >= (int)m_ProcRot.size()) return;
    m_ProcRot[nodeIdx] = eulerRad;
    m_HasProcOffsets = true;
}

void SkinnedModel::SetNodeTranslationOffset(int nodeIdx, const DirectX::XMFLOAT3& offset)
{
    if (nodeIdx < 0 || nodeIdx >= (int)m_ProcTrans.size()) return;
    m_ProcTrans[nodeIdx] = offset;
    m_HasProcOffsets = true;
}

void SkinnedModel::SetNodeOverrideClip(int nodeIdx, bool enable)
{
    SetNodeClipWeight(nodeIdx, enable ? 0.0f : 1.0f);
}

void SkinnedModel::SetNodeClipWeight(int nodeIdx, float weight)
{
    if (nodeIdx < 0 || nodeIdx >= (int)m_ClipWeight.size()) return;
    m_ClipWeight[nodeIdx] = (std::max)(0.0f, (std::min)(1.0f, weight));
}

void SkinnedModel::SetIKFrame(int hipsNode, int leftArmNode, int rightArmNode)
{
    m_IKHips = hipsNode; m_IKLArm = leftArmNode; m_IKRArm = rightArmNode;
}

void SkinnedModel::SetArmIK(int slot, int upperNode, int lowerNode, int endNode,
                            const XMFLOAT3& target, const XMFLOAT3& poleDir, float weight)
{
    if (slot < 0 || slot >= 2) return;
    ArmIK& ik = m_ArmIK[slot];
    ik.upper = upperNode; ik.lower = lowerNode; ik.end = endNode;
    ik.target = target; ik.pole = poleDir;
    ik.weight = (std::max)(0.0f, (std::min)(1.0f, weight));
}

void SkinnedModel::SetLegPin(int slot, int upperNode, int lowerNode, int footNode, const XMFLOAT3& shift, const XMFLOAT4& undoTurn)
{
    if (slot < 0 || slot >= 2) return;
    LegPin& pin = m_LegPin[slot];
    pin.upper = upperNode; pin.lower = lowerNode; pin.foot = footNode;
    pin.shift = shift;
    pin.undoTurn = undoTurn;
}

void SkinnedModel::ApplyLegPin(std::vector<XMMATRIX>& g, const Pose& pose, CXMMATRIX toChar, CXMMATRIX fromChar) const
{
    const int n = (int)g.size();
    if (m_IKHips < 0 || m_IKHips >= n) return;
    const XMVECTOR hips = g[m_IKHips].r[3];
    for (const LegPin& pin : m_LegPin) {
        if (pin.upper < 0 || pin.lower < 0 || pin.foot < 0 || pin.upper >= n || pin.lower >= n || pin.foot >= n) continue;
        const XMVECTOR shift = XMVector3TransformNormal(XMLoadFloat3(&pin.shift), fromChar);
        const bool turned = XMVectorGetX(XMVector3LengthSq(XMLoadFloat4(&pin.undoTurn))) > 1e-10f;
        if (!turned && XMVectorGetX(XMVector3LengthSq(shift)) < 1e-10f) continue;
        const XMMATRIX undo = turned ? toChar * XMMatrixRotationQuaternion(XMLoadFloat4(&pin.undoTurn)) * fromChar : XMMatrixIdentity();
        const XMVECTOR A = g[pin.upper].r[3], B = g[pin.lower].r[3], C = g[pin.foot].r[3];
        const float a = XMVectorGetX(XMVector3Length(B - A)), b = XMVectorGetX(XMVector3Length(C - B));
        // 腰を動かさなかったときの脚。骨に足す角度は体の向きが基準なので、今の脚を回し戻すだけでは求められない
        XMMATRIX ref = g[m_IKHips] * XMMatrixTranslationFromVector(-hips) * undo * XMMatrixTranslationFromVector(hips - shift);
        XMVECTOR refHip = ref.r[3], refKnee = ref.r[3];
        int path[8], count = 0;
        for (int i = pin.foot; i >= 0 && i != m_IKHips && count < 8; i = m_Nodes[i].parent) path[count++] = i;
        while (count > 0) {
            const int i = path[--count];
            const XMFLOAT3& e = m_ProcRot[i];
            ref = XMMatrixScalingFromVector(XMLoadFloat3(&pose.s[i])) * XMMatrixRotationQuaternion(XMLoadFloat4(&pose.r[i]))
                * XMMatrixTranslationFromVector(XMLoadFloat3(&pose.t[i])) * ref;
            const XMVECTOR at = ref.r[3];
            ref = ref * (toChar * XMMatrixRotationRollPitchYaw(e.x, e.y, e.z) * fromChar);
            ref.r[3] = at;
            if (i == pin.upper) refHip  = at;
            if (i == pin.lower) refKnee = at;
        }
        const XMVECTOR at = ref.r[3] - A;
        const float dRaw = XMVectorGetX(XMVector3Length(at));
        if (a < 1e-6f || b < 1e-6f || dRaw < 1e-6f) continue;
        const XMVECTOR dir = at / dRaw;
        const float d = (std::max)(fabsf(a - b) + 1e-4f, (std::min)(a + b - 1e-4f, dRaw));   // 脚が届かないときは伸ばしきる

        // 膝は今の姿勢と同じ側へ曲げる。ほぼ伸びきった脚では向きが決まらないので前へ
        const XMVECTOR old = XMVector3Normalize(C - A);
        XMVECTOR pole = (B - A) - old * XMVector3Dot(B - A, old);
        if (XMVectorGetX(XMVector3Length(pole)) < a * 0.01f) pole = XMVector3TransformNormal(g_XMIdentityR2, fromChar);
        if (turned) {                                            // 膝は、腰に付いていく向きと元の向きの中間へ
            const XMVECTOR line = XMVector3Normalize(ref.r[3] - refHip);
            const XMVECTOR side = (refKnee - refHip) - line * XMVector3Dot(refKnee - refHip, line);
            if (XMVectorGetX(XMVector3Length(side)) > a * 0.01f) pole = XMVector3Normalize(pole) + XMVector3Normalize(side);
        }
        pole = XMVector3Normalize(pole - dir * XMVector3Dot(pole, dir));
        const float cosA = (std::max)(-1.0f, (std::min)(1.0f, (a * a + d * d - b * b) / (2.0f * a * d)));
        const XMVECTOR knee = A + dir * (a * cosA) + pole * (a * sqrtf((std::max)(0.0f, 1.0f - cosA * cosA)));

        const std::vector<XMMATRIX> before = g;
        RotateSubtree(g, pin.upper, A, B - A, knee - A, 1.0f);
        RotateSubtree(g, pin.lower, g[pin.lower].r[3], g[pin.foot].r[3] - g[pin.lower].r[3], A + dir * d - knee, 1.0f);

        // 足首から先は元の向きのまま運ぶ(足の裏が傾かない)
        const XMVECTOR ankle = g[pin.foot].r[3];
        XMMATRIX carry = XMMatrixInverse(nullptr, before[pin.foot]) * ref;
        carry.r[3] = XMVectorSetW(ankle - XMVector3TransformNormal(C, carry), 1.0f);
        std::vector<char> inFoot(g.size(), 0);
        inFoot[pin.foot] = 1;
        for (int i : m_Order) {
            const int p = m_Nodes[i].parent;
            if (p >= 0 && inFoot[p]) inFoot[i] = 1;
            if (inFoot[i]) g[i] = before[i] * carry;
        }
    }
}

void SkinnedModel::SetGripAlign(const int (&rightFingers)[4], const int (&leftFingers)[4], float weight)
{
    for (int i = 0; i < 4; ++i) {
        m_GripNodes[0][i] = rightFingers[i];
        m_GripNodes[1][i] = leftFingers[i];
    }
    m_GripWeight = (std::max)(0.0f, (std::min)(1.0f, weight));
}

void SkinnedModel::ApplyGripAlign(std::vector<XMMATRIX>& g) const
{
    if (m_GripWeight <= 0.001f) return;
    const int n = (int)g.size();
    for (int s = 0; s < 2; ++s) {
        const ArmIK& ik = m_ArmIK[s];
        if (ik.lower < 0 || ik.lower >= n || ik.end < 0 || ik.end >= n) return;
        for (int node : m_GripNodes[s]) if (node < 0 || node >= n) return;
    }
    auto fist = [&](int s) {
        XMVECTOR sum = XMVectorZero();
        for (int node : m_GripNodes[s]) sum = XMVectorAdd(sum, g[node].r[3]);
        return XMVectorScale(sum, 0.25f);
    };
    auto knuckle = [&](int s) { return XMVectorSubtract(g[m_GripNodes[s][0]].r[3], g[m_GripNodes[s][2]].r[3]); };

    // 手首を回すと拳の中心が少し動くので、2回かけて軸を合わせ直す
    for (int pass = 0; pass < 2; ++pass) {
        const XMVECTOR axis = XMVector3Normalize(XMVectorSubtract(fist(1), fist(0)));
        for (int s = 0; s < 2; ++s) {
            const ArmIK& ik = m_ArmIK[s];
            if (pass == 0) {
                // ひねりの半分は前腕で受けて、手首がねじ切れて見えないようにする
                const XMVECTOR elbow = g[ik.lower].r[3];
                const XMVECTOR fa = XMVector3Normalize(XMVectorSubtract(g[ik.end].r[3], elbow));
                auto perp = [&](FXMVECTOR v) { return XMVectorSubtract(v, XMVectorScale(fa, XMVectorGetX(XMVector3Dot(v, fa)))); };
                RotateSubtree(g, ik.lower, elbow, perp(knuckle(s)), perp(axis), m_GripWeight * 0.5f);
            }
            RotateSubtree(g, ik.end, g[ik.end].r[3], knuckle(s), axis, m_GripWeight);
        }
    }
}

// root 以下のノードを、pivot を中心に from 方向が to 方向へ向くよう回転させる（global は IK 用の作業行列）
void SkinnedModel::RotateSubtree(std::vector<XMMATRIX>& global, int root, FXMVECTOR pivot, FXMVECTOR from, FXMVECTOR to, float weight) const
{
    if (weight <= 1e-5f) return;
    const float lf = XMVectorGetX(XMVector3Length(from));
    const float lt = XMVectorGetX(XMVector3Length(to));
    if (lf < 1e-6f || lt < 1e-6f) return;
    XMVECTOR f = XMVectorScale(from, 1.0f / lf);
    XMVECTOR t = XMVectorScale(to, 1.0f / lt);
    const float c = (std::max)(-1.0f, (std::min)(1.0f, XMVectorGetX(XMVector3Dot(f, t))));
    if (c > 0.99999f) return;
    XMVECTOR axis = XMVector3Cross(f, t);
    if (XMVectorGetX(XMVector3LengthSq(axis)) < 1e-10f) {
        axis = XMVector3Cross(f, (fabsf(XMVectorGetX(f)) < 0.9f) ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0));
    }
    axis = XMVector3Normalize(axis);
    const XMMATRIX m = XMMatrixTranslationFromVector(XMVectorNegate(pivot))
                     * XMMatrixRotationAxis(axis, acosf(c) * weight)
                     * XMMatrixTranslationFromVector(pivot);

    // 親が先に並ぶ m_Order を使って root の子孫に印を付ける
    std::vector<char> inTree(global.size(), 0);
    inTree[root] = 1;
    for (int i : m_Order) {
        const int p = m_Nodes[i].parent;
        if (p >= 0 && inTree[p]) inTree[i] = 1;
    }
    for (size_t i = 0; i < global.size(); ++i) {
        if (inTree[i]) global[i] = global[i] * m;
    }
}

bool SkinnedModel::GetArmTarget(int slot, XMFLOAT3& hand) const
{
    if (slot < 0 || slot > 1 || m_IKHips < 0 || m_IKLArm < 0 || m_IKRArm < 0) return false;
    const ArmIK& ik = m_ArmIK[slot];
    if (ik.weight <= 0.05f || ik.lower < 0) return false;
    // 胸フレームは ApplyArmIK と同じ(両肩と腰は IK で動かない)
    const XMVECTOR pl = GetNodeMatrix(m_IKLArm).r[3], pr = GetNodeMatrix(m_IKRArm).r[3];
    const float unit = XMVectorGetX(XMVector3Length(XMVectorSubtract(pr, pl)));
    if (unit < 1e-6f) return false;
    const XMVECTOR xr  = XMVectorScale(XMVectorSubtract(pr, pl), 1.0f / unit);
    const XMVECTOR mid = XMVectorScale(XMVectorAdd(pl, pr), 0.5f);
    XMVECTOR up = XMVectorSubtract(mid, GetNodeMatrix(m_IKHips).r[3]);
    up = XMVector3Normalize(XMVectorSubtract(up, XMVectorScale(xr, XMVectorGetX(XMVector3Dot(up, xr)))));
    const XMVECTOR fw = XMVector3Normalize(XMVector3Cross(xr, up));
    auto dir = [&](const XMFLOAT3& v) {
        return XMVectorAdd(XMVectorAdd(XMVectorScale(xr, v.x), XMVectorScale(up, v.y)), XMVectorScale(fw, v.z));
    };
    XMStoreFloat3(&hand, XMVectorAdd(mid, XMVectorScale(dir(ik.target), unit)));
    return true;
}

void SkinnedModel::ApplyArmIK(std::vector<XMMATRIX>& g) const
{
    const int n = (int)g.size();
    if (m_IKHips < 0 || m_IKLArm < 0 || m_IKRArm < 0 || m_IKHips >= n || m_IKLArm >= n || m_IKRArm >= n) return;
    if (m_ArmIK[0].weight <= 0.001f && m_ArmIK[1].weight <= 0.001f) return;

    // 胸フレーム: 原点=両肩の中点, X=右, Y=上(腰→肩), Z=前。単位は肩幅
    const XMVECTOR pl = g[m_IKLArm].r[3], pr = g[m_IKRArm].r[3], ph = g[m_IKHips].r[3];
    XMVECTOR xr = XMVectorSubtract(pr, pl);
    const float unit = XMVectorGetX(XMVector3Length(xr));
    if (unit < 1e-6f) return;
    xr = XMVectorScale(xr, 1.0f / unit);
    const XMVECTOR mid = XMVectorScale(XMVectorAdd(pl, pr), 0.5f);
    XMVECTOR up = XMVectorSubtract(mid, ph);
    up = XMVector3Normalize(XMVectorSubtract(up, XMVectorScale(xr, XMVectorGetX(XMVector3Dot(up, xr)))));
    const XMVECTOR fw = XMVector3Normalize(XMVector3Cross(xr, up));
    auto toGlobalDir = [&](const XMFLOAT3& v) {
        return XMVectorAdd(XMVectorAdd(XMVectorScale(xr, v.x), XMVectorScale(up, v.y)), XMVectorScale(fw, v.z));
    };

    for (const ArmIK& ik : m_ArmIK) {
        if (ik.weight <= 0.001f || ik.upper < 0 || ik.lower < 0 || ik.end < 0) continue;
        if (ik.upper >= n || ik.lower >= n || ik.end >= n) continue;
        const XMVECTOR A = g[ik.upper].r[3], B = g[ik.lower].r[3], C = g[ik.end].r[3];
        const float a = XMVectorGetX(XMVector3Length(XMVectorSubtract(B, A)));
        const float b = XMVectorGetX(XMVector3Length(XMVectorSubtract(C, B)));
        if (a < 1e-6f || b < 1e-6f) continue;

        const XMVECTOR T = XMVectorAdd(mid, XMVectorScale(toGlobalDir(ik.target), unit));
        const XMVECTOR at = XMVectorSubtract(T, A);
        const float dRaw = XMVectorGetX(XMVector3Length(at));
        if (dRaw < 1e-6f) continue;
        const XMVECTOR dir = XMVectorScale(at, 1.0f / dRaw);
        const float d = (std::max)(fabsf(a - b) + 1e-4f, (std::min)(a + b - 1e-4f, dRaw));

        // 肘の向き: pole 方向を dir に直交化した面に肘を置く
        XMVECTOR pole = toGlobalDir(ik.pole);
        pole = XMVectorSubtract(pole, XMVectorScale(dir, XMVectorGetX(XMVector3Dot(pole, dir))));
        if (XMVectorGetX(XMVector3LengthSq(pole)) < 1e-10f) pole = XMVectorNegate(up);
        pole = XMVector3Normalize(pole);

        const float cosA = (std::max)(-1.0f, (std::min)(1.0f, (a * a + d * d - b * b) / (2.0f * a * d)));
        const float sinA = sqrtf((std::max)(0.0f, 1.0f - cosA * cosA));
        const XMVECTOR elbow = XMVectorAdd(A, XMVectorAdd(XMVectorScale(dir, a * cosA), XMVectorScale(pole, a * sinA)));

        // weight が 0 に近づくほど回転角そのものを 0 に落とし、肘の pole 引っ張りが残らないようにする
        RotateSubtree(g, ik.upper, A, XMVectorSubtract(B, A), XMVectorSubtract(elbow, A), ik.weight);
        const XMVECTOR b1 = g[ik.lower].r[3];
        const XMVECTOR c1 = g[ik.end].r[3];
        const XMVECTOR goal = XMVectorAdd(A, XMVectorScale(dir, d));
        RotateSubtree(g, ik.lower, b1, XMVectorSubtract(c1, b1), XMVectorSubtract(goal, elbow), ik.weight);
    }
    ApplyGripAlign(g);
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
        m_PrevTime += dt * m_PrevSpeed;
        if (dur > 1e-4f) m_PrevTime = fmodf(m_PrevTime, dur);
        m_FadeLeft -= dt;
        float f = 1.0f - (std::max)(0.0f, m_FadeLeft) / (std::max)(m_FadeTotal, 1e-4f);
        f = f * f * (3.0f - 2.0f * f);   // 開始と終わりを緩やかに
        Pose prev;
        if (m_FadeFromPose) prev = m_FadeFrom;
        else SamplePose(m_Prev, m_PrevTime, prev);
        for (size_t i = 0; i < cur.t.size(); ++i) {
            XMStoreFloat3(&cur.t[i], XMVectorLerp(XMLoadFloat3(&prev.t[i]), XMLoadFloat3(&cur.t[i]), f));
            XMStoreFloat3(&cur.s[i], XMVectorLerp(XMLoadFloat3(&prev.s[i]), XMLoadFloat3(&cur.s[i]), f));
            XMStoreFloat4(&cur.r[i], XMQuaternionSlerp(XMLoadFloat4(&prev.r[i]), XMLoadFloat4(&cur.r[i]), f));
        }
    }
    m_LastPose = cur;
    // ノードごとのクリップの効き具合（1未満ならバインド姿勢へ寄せる）
    const size_t cnt = (std::min)(cur.r.size(), m_ClipWeight.size());
    for (size_t i = 0; i < cnt; ++i) {
        const float w = m_ClipWeight[i];
        if (w < 0.999f) {
            XMStoreFloat4(&cur.r[i], XMQuaternionSlerp(XMLoadFloat4(&m_Rest.r[i]), XMLoadFloat4(&cur.r[i]), w));
        }
    }
    // 髪の揺れ(前フレームのボーン位置から物理を進め、髪ボーンのローカル回転を上書きする)
    if (!m_Hair.Empty()) {
        const XMMATRIX w = m_HairWorldSet ? XMLoadFloat4x4(&m_HairWorld) : XMMatrixIdentity();
        m_Hair.Step(dt, w, m_NodeGlobals);
        for (const HairSway::Bone& b : m_Hair.Bones()) cur.r[b.node] = b.rot;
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

bool SkinnedModel::SetCustomPixelShader(const char* csoFilename)
{
    if (!csoFilename) return false;
    ID3D11PixelShader* ps = nullptr;
    Renderer::CreatePixelShader(&ps, Renderer::ResolveShaderPath(csoFilename).c_str());
    if (!ps) return false;
    if (m_PS) m_PS->Release();
    m_PS = ps;
    return true;
}

bool SkinnedModel::SetHairMask(const char* maskPath)
{
    if (!m_Loaded) return false;
    Renderer::CreateTexture(maskPath, m_HairMask.ReleaseAndGetAddressOf());
    if (!m_HairMask) return false;
    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(XMFLOAT4);
    cbd.Usage = D3D11_USAGE_DEFAULT;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(Renderer::GetDevice()->CreateBuffer(&cbd, nullptr, m_HairCB.ReleaseAndGetAddressOf()))
        || !SetCustomPixelShader("hair_ps.cso")) {
        m_HairMask.Reset();
        return false;
    }
    return true;
}

bool SkinnedModel::SetCustomOutlineShader(const char* csoFilename)
{
    if (!csoFilename) return false;
    ID3D11PixelShader* ps = nullptr;
    Renderer::CreatePixelShader(&ps, Renderer::ResolveShaderPath(csoFilename).c_str());
    if (!ps) return false;
    if (m_OutlinePS) m_OutlinePS->Release();
    m_OutlinePS = ps;
    return true;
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
        buf[16 * MAX_BONES + 1] = m_Bend.x;
        buf[16 * MAX_BONES + 2] = m_Bend.y;
        buf[16 * MAX_BONES + 3] = m_Bend.z;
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
        ctx->PSSetShader(m_OutlinePS ? m_OutlinePS : Renderer::GetOutlinePixelShader(), nullptr, 0);
        ctx->RSSetState(Renderer::GetRasterizerStateCullFront());      // 裏面を描く
        ctx->OMSetDepthStencilState(Renderer::GetDepthStateOutline(), 0);
    }

    if (pass == 0 && m_HairMask) {
        ctx->UpdateSubresource(m_HairCB.Get(), 0, nullptr, &m_HairColor, 0, 0);
        ctx->PSSetConstantBuffers(9, 1, m_HairCB.GetAddressOf());
        ctx->PSSetShaderResources(3, 1, m_HairMask.GetAddressOf());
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
            m.Dummy = m_ShaderParam;
            Renderer::SetMaterial(m);
            Renderer::SetTexture(p.tex.Get());
        }
        ctx->IASetVertexBuffers(0, 1, p.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(p.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->DrawIndexed(p.indexCount, 0, 0);
    }
}
