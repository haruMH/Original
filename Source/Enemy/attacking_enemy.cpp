#include "attacking_enemy.h"
#include "player.h"
#include "manager.h"
#include "enemy_bullet.h"
#include "math_helper.h"
#include "collision.h"
#include "spatial_grid.h"
#include <cmath>

// ─────────────────────────────────────────────
// 初期化
// ─────────────────────────────────────────────
void AttackingEnemy::Init()
{
    // 親クラスの初期化
    Enemy::Init();

    // 攻撃する敵は難易度が高いのでスコアを200点に設定
    SetScoreValue(200);

    // 射撃クールダウンタイマーをバラつかせる（初期ディレイ）
    m_ShootCooldown = (BASE_COOLDOWN / 2) + rand() % BASE_COOLDOWN;
}

// ─────────────────────────────────────────────
// 更新処理
// ─────────────────────────────────────────────
void AttackingEnemy::Update()
{
    EnemyState state = GetEnemyState();

    // 通常状態のときのみ、プレイヤーの追尾と射撃を行う
    if (state == EnemyState::NORMAL || state == EnemyState::CHASING)
    {
        Player* player = Manager::GetGameObject<Player>();
        if (player)
        {
            XMFLOAT3 playerPos = player->GetPosition();
            XMFLOAT3 toPlayer  = playerPos - m_Position;
            toPlayer.y = 0.0f; // 高さの差は追尾物理において無視

            float dist = MathHelper::Length(toPlayer);
            if (dist > 0.001f)
            {
                toPlayer.x /= dist;
                toPlayer.z /= dist;
            }

            // プレイヤーの方向を向く
            float faceAngle = atan2f(toPlayer.x, toPlayer.z);
            m_Rotation.y = faceAngle;

            // 固定砲台モード（チュートリアル等用）：移動せずその場にとどまり、距離に関係なく射撃
            if (m_IsTurretMode)
            {
                float baseOffset = (m_Size.y * m_Scale.y - 1.0f) * 0.5f;
                m_Position.y = -0.5f + baseOffset;
                SetVelocity(XMFLOAT3(0.0f, 0.0f, 0.0f));

                if (m_ShootCooldown > 0)
                {
                    m_ShootCooldown--;
                }
                else
                {
                    m_ShootCooldown = BASE_COOLDOWN; // 一定周期（120フレーム/2秒）で連射

                    EnemyBullet* bullet = Manager::AddGameObject<EnemyBullet>();
                    if (bullet)
                    {
                        XMFLOAT3 spawnPos = m_Position;
                        spawnPos.x += toPlayer.x * 0.8f;
                        spawnPos.z += toPlayer.z * 0.8f;
                        spawnPos.y += 0.2f;

                        bullet->SetPosition(spawnPos);
                        bullet->SetDirection(toPlayer);
                    }
                }
                return;
            }

            // ─── ① 周囲の敵を迂回するための反発ベクトル（Steering Avoidance）の計算 ───
            XMFLOAT3 steer = toPlayer; // 基本はプレイヤーへの方向

            // SpatialGrid で AVOID_RADIUS 以内の敵のみを取得（O(n)全査少）
            std::vector<Enemy*> nearbyEnemies;
            SpatialGrid::GetInstance().FindNearbyEnemies(m_Position, AVOID_RADIUS, nearbyEnemies);

            for (Enemy* other : nearbyEnemies)
            {
                if (!other || other == this || other->IsDestroy()) continue;

                XMFLOAT3 otherPos = other->GetPosition();
                XMFLOAT3 diff = m_Position - otherPos;
                diff.y = 0.0f; // 水平面のみ考慮

                float d = MathHelper::Length(diff);
                if (d < AVOID_RADIUS && d > 0.001f)
                {
                    // 距離が近いほど、強い反発力を進行方向にブレンドする
                    float strength = (AVOID_RADIUS - d) / AVOID_RADIUS;
                    steer.x += (diff.x / d) * strength * AVOID_FORCE;
                    steer.z += (diff.z / d) * strength * AVOID_FORCE;
                }
            }

            // 回避ベクトルを正規化
            float steerLen = MathHelper::Length(steer);
            if (steerLen > 0.001f)
            {
                steer.x /= steerLen;
                steer.z /= steerLen;
            }

            // 移動方向（調整後の進行方向）を向かせる
            float angle = atan2f(steer.x, steer.z);
            m_Rotation.y = angle;

            // ─── ② Y軸ジャンプと重力の物理計算 ───
            XMFLOAT3 vel = GetVelocity();
            float speed = ATTACK_SPEED;
            vel.x = steer.x * speed;
            vel.z = steer.z * speed;

            // 接地チェックと重力適用
            float baseOffset = (m_Size.y * m_Scale.y - 1.0f) * 0.5f;
            float floorY = -0.5f + baseOffset;
            bool isGrounded = (m_Position.y <= floorY + 0.001f);

            if (!isGrounded)
            {
                // 空中なら重力を適用
                vel.y -= GRAVITY;
            }
            else
            {
                m_Position.y = floorY;
                vel.y = 0.0f;
            }

            // 移動先座標を計算（X, Z成分のみ）
            XMFLOAT3 nextPos = m_Position;
            nextPos.x += vel.x;
            nextPos.z += vel.z;

            // XZ軸の移動先で衝突判定
            bool hasCollision = Collision::CheckAABBCollision(this, nextPos, Manager::GetGameObjectList());

            // 斜め移動が壁・段差に塞がれたら、壁に沿って滑る(X軸だけ・Z軸だけの移動を試す)。引っかかって動けなくなるのを防ぐ
            if (hasCollision)
            {
                XMFLOAT3 slideX = m_Position;
                slideX.x += vel.x;
                XMFLOAT3 slideZ = m_Position;
                slideZ.z += vel.z;
                const bool canX = std::fabs(vel.x) > 0.0001f && !Collision::CheckAABBCollision(this, slideX, Manager::GetGameObjectList());
                const bool canZ = std::fabs(vel.z) > 0.0001f && !Collision::CheckAABBCollision(this, slideZ, Manager::GetGameObjectList());
                if (canX || canZ)
                {
                    nextPos = canX ? slideX : slideZ;
                    if (canX && canZ && std::fabs(vel.z) > std::fabs(vel.x)) nextPos = slideZ;   // 速い成分の軸を優先
                    hasCollision = false;
                }
            }

            if (!hasCollision)
            {
                m_Position.x = nextPos.x;
                m_Position.z = nextPos.z;
                SetEnemyState(EnemyState::CHASING);
            }
            else
            {
                // 進行方向のX, Z軸移動で衝突した場合
                // 衝突した相手が敵であるかチェックし、敵ならジャンプする
                if (isGrounded)
                {
                    // SpatialGrid で近傍の敵のみを検索してAABB判定
                    std::vector<Enemy*> nearbyForJump;
                    SpatialGrid::GetInstance().FindNearbyEnemies(m_Position, AVOID_RADIUS * 2.0f, nearbyForJump);

                    for (Enemy* other : nearbyForJump)
                    {
                        if (!other || other == this || other->IsDestroy()) continue;

                        // AABB判定
                        if (Collision::CheckAABB(this, nextPos, other))
                        {
                            // 敵と衝突しているなら、ジャンプ初速を付与！
                            vel.y = JUMP_FORCE;
                            isGrounded = false;
                            break;
                        }
                    }
                }

                // 壁などの他の障害物でジャンプもできない（または敵以外の衝突）場合
                if (isGrounded)
                {
                    vel.x = 0.0f;
                    vel.z = 0.0f;
                    SetEnemyState(EnemyState::NORMAL);
                }
            }

            // Y軸の移動を反映
            m_Position.y += vel.y;
            if (m_Position.y < floorY)
            {
                m_Position.y = floorY;
                vel.y = 0.0f;
            }

            // 物理速度を保存
            SetVelocity(vel);

            // プレイヤーとの距離が一定（SHOOT_RANGE）以内なら射撃する
            if (dist < SHOOT_RANGE)
            {
                if (m_ShootCooldown > 0)
                {
                    m_ShootCooldown--;
                }
                else
                {
                    // クールダウンリセット
                    m_ShootCooldown = BASE_COOLDOWN + rand() % (BASE_COOLDOWN / 2);

                    // 弾オブジェクトの生成と設定
                    EnemyBullet* bullet = Manager::AddGameObject<EnemyBullet>();
                    if (bullet)
                    {
                        // 敵の少し前方かつ、胸の高さ付近から発射
                        XMFLOAT3 spawnPos = m_Position;
                        spawnPos.x += toPlayer.x * 0.8f;
                        spawnPos.z += toPlayer.z * 0.8f;
                        spawnPos.y += 0.2f;

                        bullet->SetPosition(spawnPos);
                        bullet->SetDirection(toPlayer);
                    }
                }
            }
        }
    }
    else
    {
        // 投げ、吸い込み、吹き飛びなどの状態は、親クラス Enemy の高度な物理に任せる
        Enemy::Update();
    }
}
