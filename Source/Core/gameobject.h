#pragma once
#include "main.h"
#include "math_helper.h"
#include "render_component.h"

// =================================================================
// オブジェクトの型識別用列挙型
// =================================================================
enum class ObjectType
{
    Player,
    Enemy,
    Wall,
    Item,
    Field,
    Bullet,
    Boss,
    Skybox,
    MaterialDrop,
    Prop,
    Unknown
};

// =================================================================
// 被弾ダメージ情報構造体
// =================================================================
struct HitInfo
{
    int damage = 1;
    DirectX::XMFLOAT3 hitSourcePos = {0.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT3 knockbackVel = {0.0f, 0.0f, 0.0f};
    DirectX::XMFLOAT3 popupColor = {2.5f, 0.0f, 0.0f};
    bool setLightning = false;
    bool setExplosion = false;
};

class MeshCollider;

class GameObject
{
protected:
    XMFLOAT3 m_Position; // 位置
    XMFLOAT3 m_Rotation; // 回転
    XMFLOAT4 m_RotationQuat; // クォータニオン回転
    bool     m_UseQuaternion; // クォータニオン回転を使用中か
    XMFLOAT3 m_Scale;    // 大きさ
    XMFLOAT3 m_Size;     // 当たり判定のサイズ

    bool m_Destroy;      // trueになるとManagerによって削除される
    RenderComponent m_RenderComponent; // 描画コンポーネント

public:
    GameObject()
    {
        m_Position = XMFLOAT3(0.0f, 0.0f, 0.0f);
        m_Rotation = XMFLOAT3(0.0f, 0.0f, 0.0f);
        m_RotationQuat = MathHelper::QuatIdentity();
        m_UseQuaternion = false;
        m_Scale    = XMFLOAT3(1.0f, 1.0f, 1.0f);
        m_Size     = XMFLOAT3(1.0f, 1.0f, 1.0f); // デフォルトサイズ
        m_Destroy  = false;
    }
    virtual ~GameObject() {}

    virtual void Init() = 0;
    virtual void Uninit() = 0;
    virtual void Update() = 0;
    virtual void Draw() = 0;
    virtual void OnHit(const HitInfo& info) {} // 被弾時処理インターフェース

    RenderComponent& GetRenderComponent() { return m_RenderComponent; }
    const RenderComponent& GetRenderComponent() const { return m_RenderComponent; }
    // true の間は、キューブのインスタンシング描画(影・アウトライン含む)から外す。専用モデルで描くオブジェクト用
    virtual bool IsCubeBodyHidden() const { return false; }
    // スキンモデルの描画(0=通常 1=シャドウ 2=アウトライン)
    virtual void DrawSkinnedModel(int pass) {}
    // メッシュから作った当たり判定を持つオブジェクトだけが返す(持つ場合は m_Size の箱の代わりに使う)
    virtual const MeshCollider* GetMeshCollider() const { return nullptr; }

    // ゲッターとセッター
    XMFLOAT3 GetPosition() const { return m_Position; }
    void SetPosition(XMFLOAT3 pos) { m_Position = pos; }

	XMFLOAT3 GetRotation() const { return m_Rotation; }
    void SetRotation(XMFLOAT3 rot) { m_Rotation = rot; }

    XMMATRIX GetRotationMatrix() const
    {
        if (m_UseQuaternion) {
            return MathHelper::QuatToMatrix(m_RotationQuat);
        }
        return XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z);
    }

    void RotateByAxisAngle(const XMFLOAT3& axis, float angleRad)
    {
        if (!m_UseQuaternion) {
            m_RotationQuat = MathHelper::QuatFromEuler(m_Rotation);
            m_UseQuaternion = true;
        }
        m_RotationQuat = MathHelper::QuatRotateAxis(m_RotationQuat, axis, angleRad);
    }

    bool IsUsingQuaternion() const { return m_UseQuaternion; }
    void ClearQuaternionRotation() { m_UseQuaternion = false; m_RotationQuat = MathHelper::QuatIdentity(); }

    XMFLOAT3 GetScale() const { return m_Scale; }
    void SetScale(XMFLOAT3 scale) { m_Scale = scale; }

    XMFLOAT3 GetSize() const { return m_Size; }
    void SetSize(XMFLOAT3 size) { m_Size = size; }
    
    // 便利な関数
    XMVECTOR GetForward() const {
        return XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z));
    }

    bool IsDestroy() const { return m_Destroy; }
    void SetDestroy() { m_Destroy = true; }
    virtual float GetRadius() const { return m_Size.x * m_Scale.x; }
    virtual XMFLOAT3 GetEmissive() const { return XMFLOAT3(0.0f, 0.0f, 0.0f); }
    // 描画専用のスケール/位置オフセット（伸縮などの演出用。当たり判定には使われない）
    virtual XMFLOAT3 GetVisualScale() const { return m_Scale; }
    virtual XMFLOAT3 GetVisualOffset() const { return XMFLOAT3(0.0f, 0.0f, 0.0f); }
    virtual ObjectType GetObjectType() const { return ObjectType::Unknown; }
    virtual bool IgnoreSlowMotion() const { return false; }
};