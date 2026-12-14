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
    // 見た目の形から当たり判定を作る。LoadModel と位置・向きの設定の後に呼ぶ
    void BuildMeshCollision(float groundY);
    const MeshCollider* GetMeshCollider() const override { return m_Collider.IsEmpty() ? nullptr : &m_Collider; }

private:
    DirectX::XMMATRIX WorldMatrix() const;

    SkinnedModel m_Model;
    MeshCollider m_Collider;
    bool         m_Loaded = false;
    float        m_TargetHeight = 1.6f;
};
