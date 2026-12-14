#define _CRT_SECURE_NO_WARNINGS
#include "skinned_prop.h"
#include <algorithm>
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

void SkinnedProp::DrawSkinnedModel(int pass)
{
    if (!m_Loaded || !m_RenderComponent.visible) return;

    const float sc = m_TargetHeight / (std::max)(m_Model.GetBindHeight(), 0.01f);
    const float centerY = m_Position.y + m_TargetHeight * 0.5f;

    const XMMATRIX world = XMMatrixTranslation(0.0f, -m_Model.GetBindCenterY(), 0.0f)
                         * XMMatrixScaling(sc, sc, sc)
                         * XMMatrixRotationY(XM_PI)
                         * XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z)
                         * XMMatrixTranslation(m_Position.x, centerY, m_Position.z);

    m_Model.Draw(world, pass, 0.02f / (std::max)(sc, 0.0001f));
}
