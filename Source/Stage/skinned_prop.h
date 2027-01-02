#pragma once
#include "gameobject.h"
#include "skinned_model.h"
#include "mesh_collider.h"
#include <string>

// =================================================================
// スキンモデル配置用ゲームオブジェクト
// =================================================================
class SkinnedProp : public GameObject
{
public:
    SkinnedProp() = default;
    virtual ~SkinnedProp() = default;

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;

    void KeepTriangles() { m_Model.KeepTriangles(); }   // BuildMeshCollision を使うなら LoadModel の前に呼ぶ
    bool LoadModel(const std::string& filename, float startTime = 0.0f, float targetHeight = 1.6f);

    ObjectType GetObjectType() const override { return ObjectType::Prop; }
    bool IsCubeBodyHidden() const override { return true; }
    void DrawSkinnedModel(int pass) override;
    // 鍛冶場の像用の描画にする。LoadModel の後に呼ぶ
    void UseStatueShader();
    // 鍛冶場の像専用: 台座はそのままで、石柱とフクロウだけを伸縮する。LoadModel の前に呼ぶ
    void SetStatueFigureScale(float scale);
    // 見た目の形から当たり判定を作る。LoadModel と位置・向きの設定の後に呼ぶ
    // walkableMaxHeight > 0 なら階段・坂・台座の上を歩ける判定(MeshCollider::Build 参照)
    void BuildMeshCollision(float groundY, float walkableMaxHeight = 0.0f);
    const MeshCollider* GetMeshCollider() const override { return m_Collider.IsEmpty() ? nullptr : &m_Collider; }

private:
    DirectX::XMMATRIX WorldMatrix() const;

    SkinnedModel m_Model;
    MeshCollider m_Collider;
    bool         m_Loaded = false;
    float        m_TargetHeight = 1.6f;
    float        m_OutlineWidth = 0.02f;   // 輪郭線の太さ[m]
    float        m_ShaderTime = 0.0f;
    bool         m_AnimatedShader = false;
};
