#define _CRT_SECURE_NO_WARNINGS
#include "skinned_prop.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace DirectX;

void SkinnedProp::Init()
{
}

void SkinnedProp::Uninit()
{
    m_Model.Release();
    m_Loaded = false;
}

void SkinnedProp::Update()
{
    if (m_Loaded) {
        m_Model.Update(1.0f / 60.0f);
        if (m_AnimatedShader) {
            m_ShaderTime += 1.0f / 60.0f;
            m_Model.SetShaderParam(m_ShaderTime);
        }
    }
}

void SkinnedProp::Draw()
{
}

bool SkinnedProp::LoadModel(const std::string& filename, float startTime, float targetHeight)
{
    m_TargetHeight = targetHeight;
    m_Model.Release();
    m_Loaded = false;

    const std::string prefixes[] = {
        "",
        "Assets/model/character/",
        "../Assets/model/character/",
        "../../Assets/model/character/"
    };

    std::string dir;
    for (const std::string& prefix : prefixes) {
        const std::string path = prefix + filename;
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) continue;
        fclose(f);
        if (m_Model.Load(path)) {
            m_Loaded = true;
            dir = prefix;
            break;
        }
    }
    if (!m_Loaded) return false;

    const char* animFiles[] = { "anim/Rig_Medium_General.glb", "anim/Rig_Medium_MovementBasic.glb" };
    for (const char* anim : animFiles) {
        m_Model.LoadAnimations(dir + anim);
    }

    int clip = -1;
    const char* keys[] = { "idle_a", "idle", "stand" };
    for (const char* k : keys) {
        clip = m_Model.FindClip(k);
        if (clip >= 0) break;
    }
    if (clip < 0 && m_Model.GetClipCount() > 0) clip = 0;

    if (clip >= 0) {
        m_Model.Play(clip, true, 0.0f, 1.0f, startTime);
    }
    return true;
}

void SkinnedProp::SetStatueFigureScale(float scale)
{
    // 下の値は BuffStatue.glb を実測した「モデルの高さに対する比率」
    m_Model.SetVertexEdit([scale](XMFLOAT3& p, float minY, float height) {
        const float x = p.x / height, z = p.z / height, y = (p.y - minY) / height;
        // 台座の上面より高い所はすべて像。石柱の足元は、台座の縁を巻き込まない範囲で少し低い所から含める
        const bool footprint = std::fabs(x) < 0.212f && z > 0.094f && x * x + z * z < 0.35f * 0.35f;
        if (!(y > 0.027f || (footprint && y > 0.015f))) return;

        // 石柱の背面の下端を基準にして、台座の外へはみ出さないようにする
        const float pivotY = minY + 0.0192f * height;
        const float pivotZ = 0.398f * height;
        p.x *= scale;
        p.y = pivotY + (p.y - pivotY) * scale;
        p.z = pivotZ + (p.z - pivotZ) * scale;
    });
}

void SkinnedProp::UseStatueShader()
{
    m_AnimatedShader = m_Model.SetCustomPixelShader("statue_ps.cso");
    if (m_Model.SetCustomOutlineShader("statue_outline_ps.cso")) m_OutlineWidth = 0.007f;
}

XMMATRIX SkinnedProp::WorldMatrix() const
{
    const float sc = m_TargetHeight / (std::max)(m_Model.GetBindHeight(), 0.01f);
    const float centerY = m_Position.y + m_TargetHeight * 0.5f;

    return XMMatrixTranslation(0.0f, -m_Model.GetBindCenterY(), 0.0f)
         * XMMatrixScaling(sc, sc, sc)
         * XMMatrixRotationY(XM_PI)
         * XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z)
         * XMMatrixTranslation(m_Position.x, centerY, m_Position.z);
}

void SkinnedProp::BuildMeshCollision(float groundY, float walkableMaxHeight)
{
    const XMMATRIX world = WorldMatrix();
    std::vector<XMFLOAT3> triangles = m_Model.GetTriangles();
    for (XMFLOAT3& p : triangles) XMStoreFloat3(&p, XMVector3TransformCoord(XMLoadFloat3(&p), world));
    m_Collider.Build(triangles, groundY, walkableMaxHeight);
    // 箱の判定は使わない(押し出し処理などが初期値の1m箱を拾わないようにする)
    if (!m_Collider.IsEmpty()) SetSize(XMFLOAT3(0.0f, 0.0f, 0.0f));
}

void SkinnedProp::DrawSkinnedModel(int pass)
{
    if (!m_Loaded || !m_RenderComponent.visible) return;

    const float sc = m_TargetHeight / (std::max)(m_Model.GetBindHeight(), 0.01f);

    m_Model.Draw(WorldMatrix(), pass, m_OutlineWidth / (std::max)(sc, 0.0001f));
}
