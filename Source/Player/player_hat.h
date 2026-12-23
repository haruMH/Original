#pragma once
#include <DirectXMath.h>
#include <string>
#include "skinned_model.h"

// =================================================================
// プレイヤーの帽子。頭の骨に付けて、移動と逆向きになびかせる
// =================================================================
class PlayerHat
{
public:
    // body はプレイヤーのモデル。読み込み直後(アニメ再生前)に呼ぶ
    void Load(const std::string& path, const SkinnedModel& body);
    // 毎フレーム、プレイヤーの位置を渡す(移動の速さからなびきを計算する)
    void Update(const DirectX::XMFLOAT3& playerPos);
    void Reset() { m_HasPrevPos = false; m_Bend = m_BendVelocity = {}; m_Time = 0.0f; }
    // bodyScale はプレイヤーモデルの拡大率(モデル座標 → ワールド[m])
    void Draw(const SkinnedModel& body, const DirectX::XMMATRIX& bodyWorld, float bodyScale, int pass);

private:
    SkinnedModel      m_Model;
    bool              m_Ok = false;
    int               m_HeadNode = -1;
    DirectX::XMFLOAT3 m_HeadTop{};          // 頭頂(プレイヤーのモデル座標、静止姿勢)
    DirectX::XMFLOAT3 m_PrevPos{};
    bool              m_HasPrevPos = false;
    DirectX::XMFLOAT3 m_Bend{};             // 先端のずれ(ワールド[m])
    DirectX::XMFLOAT3 m_BendVelocity{};
    float             m_Time = 0.0f;
};
