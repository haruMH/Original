#include "player_hat.h"
#include "game_constants.h"
#include "main.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;
namespace Hat = Constants::Hat;

namespace {
    const float HAT_MODEL_WIDTH = 1.0f;    // WizardHat.glb の幅
    const float HAT_BASE_Y      = 0.17f;   // 帽子のうち、頭頂に合わせる高さ(モデル座標)
}

void PlayerHat::Load(const std::string& path, const SkinnedModel& body)
{
    m_HeadNode = body.FindNode("mixamorig:Head");
    const int top = body.FindNode("mixamorig:HeadTop_End");
    if (m_HeadNode < 0 || top < 0 || !m_Model.Load(path)) {
        LOG_INFO("[PlayerHat] not attached: %s\n", path.c_str());
        return;
    }
    XMStoreFloat3(&m_HeadTop, body.GetNodeMatrix(top).r[3]);
    m_Model.SetCustomVertexShader("hat_vs.cso");
    m_Ok = true;
}

void PlayerHat::Update(const XMFLOAT3& playerPos)
{
    if (!m_Ok) return;
    XMVECTOR move = XMVectorZero();
    if (m_HasPrevPos) move = XMVectorSubtract(XMLoadFloat3(&playerPos), XMLoadFloat3(&m_PrevPos));
    m_PrevPos = playerPos;
    m_HasPrevPos = true;
    if (XMVectorGetX(XMVector3Length(move)) > 1.0f) move = XMVectorZero();   // 瞬間移動は無視
    m_Time += 1.0f / 60.0f;

    // 目標: 移動と逆向き。走っている間は細かくはためき、止まっていてもわずかに揺れる
    const float speed = XMVectorGetX(XMVector3Length(move));
    XMVECTOR target = XMVectorScale(move, -Hat::BEND_PER_SPEED);
    const float flutter = Hat::FLUTTER * (std::min)(speed / 0.15f, 1.0f);
    target = XMVectorAdd(target, XMVectorSet(sinf(m_Time * 17.0f) * flutter + sinf(m_Time * 1.7f) * 0.006f,
                                             sinf(m_Time * 23.0f) * flutter * 0.5f,
                                             cosf(m_Time * 19.0f) * flutter + cosf(m_Time * 1.3f) * 0.006f, 0.0f));
    const float len = XMVectorGetX(XMVector3Length(target));
    if (len > Hat::BEND_MAX) target = XMVectorScale(target, Hat::BEND_MAX / len);

    // ばねで追わせる(止まると少し揺り戻して落ち着く)
    XMVECTOR bend = XMLoadFloat3(&m_Bend);
    XMVECTOR vel = XMLoadFloat3(&m_BendVelocity);
    vel = XMVectorScale(XMVectorAdd(vel, XMVectorScale(XMVectorSubtract(target, bend), Hat::SPRING)), Hat::DAMPING);
    XMStoreFloat3(&m_BendVelocity, vel);
    XMStoreFloat3(&m_Bend, XMVectorAdd(bend, vel));
}

void PlayerHat::Draw(const SkinnedModel& body, const XMMATRIX& bodyWorld, float bodyScale, int pass)
{
    if (!m_Ok) return;
    const float toModel = 1.0f / (std::max)(bodyScale, 0.0001f);       // [m] → プレイヤーのモデル座標
    const float hatScale = Hat::WIDTH / HAT_MODEL_WIDTH * toModel;

    // 静止姿勢の頭に合わせて置き、頭の骨の動きをそのまま掛ける。背中側はモデル座標の +z
    const XMMATRIX world =
          XMMatrixTranslation(0.0f, -HAT_BASE_Y, 0.0f)
        * XMMatrixScaling(hatScale, hatScale, hatScale)
        * XMMatrixRotationY(XMConvertToRadians(Hat::YAW_DEG))
        * XMMatrixRotationX(XMConvertToRadians(Hat::TILT_BACK_DEG))
        * XMMatrixTranslation(m_HeadTop.x - Hat::OFFSET_SIDE * toModel, m_HeadTop.y + Hat::OFFSET_Y * toModel, m_HeadTop.z + Hat::OFFSET_BACK * toModel)
        * body.GetSkinMatrix(m_HeadNode)
        * bodyWorld;

    XMFLOAT3 bend;
    XMStoreFloat3(&bend, XMVector3TransformNormal(XMLoadFloat3(&m_Bend), XMMatrixInverse(nullptr, world)));
    m_Model.SetBend(bend);
    m_Model.Draw(world, pass, 0.004f / (Hat::WIDTH / HAT_MODEL_WIDTH));
}
