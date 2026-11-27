#pragma once
#include "gameobject.h"
#include "skinned_model.h"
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

    bool LoadModel(const std::string& filename, float startTime = 0.0f, float targetHeight = 1.6f);

    ObjectType GetObjectType() const override { return ObjectType::Prop; }
    bool IsCubeBodyHidden() const override { return true; }
    void DrawSkinnedModel(int pass) override;

private:
    SkinnedModel m_Model;
    bool         m_Loaded = false;
    float        m_TargetHeight = 1.6f;
};
