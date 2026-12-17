#include "collision.h"
#include "mesh_collider.h"
#include "wall.h"
#include "game_constants.h"
#include "field.h"
#include "enemy.h"
#include "player.h"
#include "math_helper.h"
#include <cmath>

bool Collision::CheckAABB(const GameObject* a, const GameObject* b)
{
    if (!a || !b) return false;
    return CheckAABB(a, a->GetPosition(), b);
}

bool Collision::CheckAABB(const GameObject* a, const DirectX::XMFLOAT3& nextPosA, const GameObject* b)
{
    if (!a || !b) return false;

    DirectX::XMFLOAT3 posB = b->GetPosition();
    DirectX::XMFLOAT3 sizeA = a->GetSize();
    DirectX::XMFLOAT3 scaleA = a->GetScale();
    DirectX::XMFLOAT3 sizeB = b->GetSize();
    DirectX::XMFLOAT3 scaleB = b->GetScale();

    // プレイヤーのもちもち伸縮（アニメーションスケール）が衝突判定のバウンディングボックスを
    // 変動させないよう、衝突判定時はプレイヤーのスケールを固定値 (1.0f, 1.0f, 1.0f) にリセットします。
    if (a->GetObjectType() == ObjectType::Player) {
        scaleA = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
    }
    if (b->GetObjectType() == ObjectType::Player) {
        scaleB = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
    }

    // 回転（Y軸回転）を考慮したワールド空間でのAABB半幅・半奥行きを計算
    auto CalcExtents = [](const GameObject* obj, const DirectX::XMFLOAT3& scl) -> DirectX::XMFLOAT2 {
        DirectX::XMFLOAT3 sz = obj->GetSize();
        if (sz.x <= 0.001f || sz.z <= 0.001f) return DirectX::XMFLOAT2(0.0f, 0.0f);

        float hw = sz.x * scl.x * 0.5f;
        float hd = sz.z * scl.z * 0.5f;
        float rotY = obj->GetRotation().y;
        if (std::abs(rotY) > 0.001f) {
            float cosR = std::abs(cosf(rotY));
            float sinR = std::abs(sinf(rotY));
            return DirectX::XMFLOAT2(hw * cosR + hd * sinR, hw * sinR + hd * cosR);
        }
        return DirectX::XMFLOAT2(hw, hd);
    };

    DirectX::XMFLOAT2 extA = CalcExtents(a, scaleA);
    DirectX::XMFLOAT2 extB = CalcExtents(b, scaleB);

    // どちらかの当たり判定サイズが0（装飾物など）の場合は衝突しない
    if ((extA.x <= 0.001f && extA.y <= 0.001f) || (extB.x <= 0.001f && extB.y <= 0.001f)) {
        return false;
    }

    // X, Z 各軸でお互いに重なっているかを判定
    bool collisionX = std::abs(nextPosA.x - posB.x) < (extA.x + extB.x);
    bool collisionZ = std::abs(nextPosA.z - posB.z) < (extA.y + extB.y);

    // 壁（Wall）および固定オブジェクト（Prop）との判定時は、プレイヤーがジャンプやノックバックで上空に浮いても
    // 飛び越えてめり込まないよう、地面以上の高さであればY軸は常に衝突（無限高の壁）とみなす
    bool collisionY = false;
    // 乗れる段差(Wall::SetWalkable)は高さ有限。足元が上面より上なら衝突しない(飛び乗れる)
    const Wall* stepB = (b->GetObjectType() == ObjectType::Wall && static_cast<const Wall*>(b)->IsWalkable())
                            ? static_cast<const Wall*>(b) : nullptr;
    if (stepB) {
        const float feetY = nextPosA.y - 0.5f;
        collisionY = feetY < stepB->GetWalkTop() - 0.05f;
    } else if (b->GetObjectType() == ObjectType::Wall || b->GetObjectType() == ObjectType::Prop) {
        collisionY = (nextPosA.y >= -1.5f);
    } else if (a->GetObjectType() == ObjectType::Wall || a->GetObjectType() == ObjectType::Prop) {
        collisionY = (posB.y >= -1.5f);
    } else {
        collisionY = std::abs(nextPosA.y - posB.y) < (sizeA.y * scaleA.y + sizeB.y * scaleB.y) * 0.5f;
    }

    return collisionX && collisionY && collisionZ;
}

bool Collision::CheckSphere(const GameObject* a, const GameObject* b)
{
    if (!a || !b) return false;

    // MathHelperを使用して2点間の距離の2乗を計算し、半径の合計の2乗と比較
    float distSq = MathHelper::DistanceSq(a->GetPosition(), b->GetPosition());
    float sumRad = a->GetRadius() + b->GetRadius();

    return distSq < (sumRad * sumRad);
}

bool Collision::CheckAABBCollision(const GameObject* self, const DirectX::XMFLOAT3& nextPos, const std::vector<GameObject*>& objList, GameObject** ignoreObj)
{
    if (!self) return false;

    // プレイヤーが現在掴んでいる敵は、自身との衝突判定から自動的に除外する（移動時のガクガク引っかかるバグを防ぐ）
    const Enemy* grabbedEnemy = nullptr;
    if (self->GetObjectType() == ObjectType::Player) {
        const Player* player = static_cast<const Player*>(self);
        grabbedEnemy = player->GetGrabbedEnemy();
    }

    DirectX::XMFLOAT3 curPos = self->GetPosition();

    for (GameObject* obj : objList) {
        if (obj == self) continue;
        if (ignoreObj && obj == *ignoreObj) continue;       // 既に掴んでいる敵は衝突除外
        if (grabbedEnemy && obj == grabbedEnemy) continue;  // 掴んでいる敵との衝突を自動除外
        ObjectType objType = obj->GetObjectType();
        // 地面・スカイドーム・システム・アイテム・素材キューブ・弾は移動をブロックしない
        if (objType == ObjectType::Field || objType == ObjectType::Skybox || objType == ObjectType::Unknown ||
            objType == ObjectType::Item || objType == ObjectType::MaterialDrop || objType == ObjectType::Bullet) continue;
        if (obj->IsDestroy()) continue;

        // 撃破演出中・吹き飛び中・飛行投擲中の敵はプレイヤーの移動を妨げない（巨大エネミーによるスタック防止）
        if (objType == ObjectType::Enemy) {
            const Enemy* e = static_cast<const Enemy*>(obj);
            EnemyState eState = e->GetEnemyState();
            if (eState == EnemyState::DEFEATED || eState == EnemyState::BLOWN_AWAY || eState == EnemyState::FLYING) {
                continue;
            }
        }

        // メッシュの当たり判定を持つものは、箱ではなく形で判定する
        if (const MeshCollider* mesh = obj->GetMeshCollider()) {
            const float radius = (self->GetObjectType() == ObjectType::Player)
                ? Constants::Hub::MESH_PLAYER_RADIUS : self->GetSize().x * self->GetScale().x * 0.5f;
            if (mesh->Blocks(curPos, nextPos, radius)) return true;
            continue;
        }

        if (CheckAABB(self, nextPos, obj)) {
            // 壁や固定プロップは静的障害物のため、すり抜け・貫通を絶対に許さない
            if (objType != ObjectType::Wall && objType != ObjectType::Prop) {
                // 既に相手（動的エネミー等）のバウンディングボックス内にめり込んでいる場合のみ、
                // 相手の中心から離れる方向への移動であれば脱出を許可する
                if (CheckAABB(self, curPos, obj)) {
                    DirectX::XMFLOAT3 objPos = obj->GetPosition();
                    float curDistSq  = MathHelper::DistanceSq(curPos, objPos);
                    float nextDistSq = MathHelper::DistanceSq(nextPos, objPos);
                    if (nextDistSq > curDistSq) {
                        continue; // 離脱移動のため衝突とみなさない
                    }
                }
            }

            // 掴み対象のセットは「まだ何も掴んでいない（*ignoreObj == nullptr）」
            // かつ「NORMAL状態の敵」のときのみ行う
            if (ignoreObj && !(*ignoreObj)) {
                if (objType == ObjectType::Enemy) {
                    Enemy* e = static_cast<Enemy*>(obj);
                    if (e->GetEnemyState() == EnemyState::NORMAL) {
                        *ignoreObj = obj;
                    }
                }
            }

            if (self->GetObjectType() == ObjectType::Player) {
                LOG_INFO("[CollisionBlocked] Player blocked by ObjType=%d Pos=(%.2f, %.2f, %.2f) Scale=(%.2f, %.2f, %.2f)\n",
                    (int)objType, obj->GetPosition().x, obj->GetPosition().y, obj->GetPosition().z,
                    obj->GetScale().x, obj->GetScale().y, obj->GetScale().z);
            }
            return true;
        }
    }
    return false;
}

void Collision::ResolveGrabPhysics(GameObject* parent, GameObject* child, float offset, const float* overrideYaw)
{
    if (!parent || !child) return;

    DirectX::XMFLOAT3 parentPos = parent->GetPosition();
    DirectX::XMFLOAT3 parentRot = parent->GetRotation();

    // お互いの AABB のサイズとスケールを取得
    DirectX::XMFLOAT3 sizeP = parent->GetSize();
    DirectX::XMFLOAT3 scaleP = parent->GetScale();
    DirectX::XMFLOAT3 sizeC = child->GetSize();
    DirectX::XMFLOAT3 scaleC = child->GetScale();

    // parent の正面方向（Z軸方向）の半径と、child の背面方向（Z軸方向）の半径を計算
    // ※プレイヤーのアニメーション用伸縮（もちもち変形）による振動を防ぐため、プレイヤーのスケールは(1.0f,1.0f,1.0f)に固定して計算します。
    if (parent->GetObjectType() == ObjectType::Player) {
        scaleP = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
    }
    float parentRadiusZ = (sizeP.z * scaleP.z) * 0.5f;
    float childRadiusZ = (sizeC.z * scaleC.z) * 0.5f;

    // 2つの箱がピッタリ接触する理想の距離 ＋ 微調整用のオフセット
    float finalDistance = parentRadiusZ + childRadiusZ + offset;

    // 前方ベクトルを計算
    float yaw = overrideYaw ? *overrideYaw : parentRot.y;
    DirectX::XMFLOAT3 fwdF = DirectX::XMFLOAT3(std::sinf(yaw), 0.0f, std::cosf(yaw));

    // 算出した理想の距離で座標を設定
    DirectX::XMFLOAT3 grabbedPos;
    grabbedPos.x = parentPos.x + fwdF.x * finalDistance;
    // 掴んでいる敵の大きさに応じて、プレイヤーの高さを基準に設定してめり込みを防ぐ
    grabbedPos.y = parentPos.y + (sizeC.y * scaleC.y) * 0.5f;
    grabbedPos.z = parentPos.z + fwdF.z * finalDistance;

    child->SetPosition(grabbedPos);
}

void Collision::ResolveAABBCollision(GameObject* self, const std::vector<GameObject*>& objList)
{
    if (!self || self->IsDestroy()) return;

    DirectX::XMFLOAT3 posA = self->GetPosition();
    DirectX::XMFLOAT3 scaleA = self->GetScale();
    if (self->GetObjectType() == ObjectType::Player) {
        scaleA = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
    }

    auto CalcExtents = [](const GameObject* obj, const DirectX::XMFLOAT3& scl) -> DirectX::XMFLOAT2 {
        DirectX::XMFLOAT3 sz = obj->GetSize();
        if (sz.x <= 0.001f || sz.z <= 0.001f) return DirectX::XMFLOAT2(0.0f, 0.0f);

        float hw = sz.x * scl.x * 0.5f;
        float hd = sz.z * scl.z * 0.5f;
        float rotY = obj->GetRotation().y;
        if (std::abs(rotY) > 0.001f) {
            float cosR = std::abs(cosf(rotY));
            float sinR = std::abs(sinf(rotY));
            return DirectX::XMFLOAT2(hw * cosR + hd * sinR, hw * sinR + hd * cosR);
        }
        return DirectX::XMFLOAT2(hw, hd);
    };

    DirectX::XMFLOAT2 extA = CalcExtents(self, scaleA);
    if (extA.x <= 0.001f && extA.y <= 0.001f) return;

    for (GameObject* obj : objList) {
        if (!obj || obj == self || obj->IsDestroy()) continue;
        ObjectType objType = obj->GetObjectType();
        if (objType == ObjectType::Field || objType == ObjectType::Skybox || objType == ObjectType::Unknown ||
            objType == ObjectType::Item || objType == ObjectType::MaterialDrop || objType == ObjectType::Bullet) continue;

        if (objType == ObjectType::Enemy) {
            Enemy* enemy = static_cast<Enemy*>(obj);
            EnemyState eState = enemy->GetEnemyState();
            if (eState == EnemyState::GRABBED || eState == EnemyState::DEFEATED || eState == EnemyState::BLOWN_AWAY || eState == EnemyState::FLYING) continue;
        }

        DirectX::XMFLOAT3 scaleB = obj->GetScale();
        if (obj->GetObjectType() == ObjectType::Player) {
            scaleB = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
        }

        DirectX::XMFLOAT2 extB = CalcExtents(obj, scaleB);
        if (extB.x <= 0.001f && extB.y <= 0.001f) continue;

        if (CheckAABB(self, posA, obj)) {
            DirectX::XMFLOAT3 posB = obj->GetPosition();

            float overlapX = (extA.x + extB.x) - std::abs(posA.x - posB.x);
            float overlapZ = (extA.y + extB.y) - std::abs(posA.z - posB.z);

            if (overlapX > 0.0f && overlapZ > 0.0f) {
                if (overlapX < overlapZ) {
                    if (posA.x > posB.x) {
                        posA.x += overlapX;
                    } else {
                        posA.x -= overlapX;
                    }
                } else {
                    if (posA.z > posB.z) {
                        posA.z += overlapZ;
                    } else {
                        posA.z -= overlapZ;
                    }
                }
                self->SetPosition(posA);
            }
        }
    }
}