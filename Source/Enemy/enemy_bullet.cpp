#include "enemy_bullet.h"
#include "projectile_fx.h"
#include "renderer.h"
#include "resource_manager.h"
#include "player.h"
#include "manager.h"
#include "math_helper.h"
#include "collision.h"
#include "enemy.h"
#include "wall.h"
#include "camera.h"
#include "shockwave.h"
#include "boss_enemy.h"
#include "score_popup.h"
#include "game_rule.h"
#include "sound_manager.h"

// ������������������������������������������������������������������������������������������
// ������
// ������������������������������������������������������������������������������������������
void EnemyBullet::Init()
{
    m_Position = XMFLOAT3(0.0f, 0.0f, 0.0f);
    m_Rotation = XMFLOAT3(0.0f, 0.0f, 0.0f);
    m_Scale    = XMFLOAT3(0.4f, 0.4f, 0.4f); // �e�͏�����
    m_Size     = XMFLOAT3(0.4f, 0.4f, 0.4f);
    m_Life     = BULLET_LIFE;
    m_Speed    = BULLET_SPEED;
    m_Destroy  = false;
    m_IsPlayerOwned = false;
    m_EmissiveColor = XMFLOAT3(3.0f, 0.8f, 0.1f);

    // 弾丸は暗いテクスチャやアウトラインを避けるため、個別描画で純粋なネオン発光体として描画
    m_RenderComponent = RenderComponent("", MeshType::Cube, false);
}

// ─────────────────────────────────────────────
// 終了処理
// ─────────────────────────────────────────────
void EnemyBullet::Uninit()
{
}

// ������������������������������������������������������������������������������������������
// �X�V����
// ������������������������������������������������������������������������������������������
void EnemyBullet::Update()
{
    // �����ړ�
    m_Position.x += m_Direction.x * m_Speed;
    m_Position.y += m_Direction.y * m_Speed;
    m_Position.z += m_Direction.z * m_Speed;

    Player* player = Manager::GetGameObject<Player>();

    // ������ �@ �v���C���[���ˏ�ԁi�����e�j���ǂ����̕��� ������
    if (!m_IsPlayerOwned)
    {
        // === �G�̒e�F�v���C���[�Ƃ̏Փ˔��� ===
        if (player)
        {
            XMFLOAT3 diff = m_Position - player->GetPosition();
            float dist = MathHelper::Length(diff);
            float limitDist = GetRadius() + player->GetRadius() * 0.7f;

            if (dist < limitDist)
            {
                if (player->IsParryActive())
                {
                    player->ExecuteParryCounter(m_Position);
                    SetDestroy();
                    return;
                }
                else if (player->IsJustDodgeActive())
                {
                    m_IsPlayerOwned = true;
                    m_Speed *= 1.2f;
                    SetDamage(2);
                    m_EmissiveColor = XMFLOAT3(0.0f, 1.8f, 2.5f);
                    m_Direction = player->GetForwardVector();
                    m_Life = BULLET_LIFE;

                    // ジャスト回避成功音（SE_PerfectDodge）を再生
                    SoundManager::PlaySE(SoundID::SE_DODGE, 1.4f);

                    Manager::StartSlowMotion(180);

                    Manager::AddHitStop(12);
                    if (g_Camera)
                    {
                        g_Camera->Shake(0.3f, 15);
                    }

                    ShockwaveSystem::AddShockwave(player->GetPosition(), 10.0f, 0.0f, 3.5f, 5.0f, 30, 0.0f, 0);

                    player->ResetDashCooldown();
                    player->SetCanWarpSlash(true);
                    // �W���X�g��𐬌����Ƀ^�b�N����L�����i���u�e�E�{�X�e��킸�j
                    player->EnableTackle(90);

                    GameRule::AddScore(150);
                    ScorePopupSystem::AddPopup(player->GetPosition().x, player->GetPosition().y + 1.0f, player->GetPosition().z, 150, 0.0f, 0.8f, 1.5f);

                    return;
                }
                else if (player->IsDashing())
                {
                    if (m_IsBossBullet)
                    {
                        // �{�X�̒e��_�b�V�����F�^�b�N���U����L����
                        player->EnableTackle(90); // 1.5�b�ԃ^�b�N���L��
                        ShockwaveSystem::AddShockwave(player->GetPosition(), 5.0f, 0.0f, 2.0f, 3.0f, 20, 0.0f, 0);
                        if (g_Camera) g_Camera->Shake(0.2f, 8);
                    }
                    // �ʏ�G�̒e�͂��̂܂܂��蔲���i�^�b�N�������j
                    return;
                }
                else if (player->IsGuardActive())
                {
                    if (m_IsBossBullet)
                    {
                        // �{�X�̒e��ʏ�K�[�h�Ŏ󂯂��獂�_���[�W�Ŕ��˔���
                        m_IsPlayerOwned = true;
                        m_Speed *= 1.5f;
                        SetDamage(4); // �W���X�g�h�b�W��2��荂��4�_���[�W
                        m_EmissiveColor = XMFLOAT3(1.5f, 0.0f, 2.5f); // ���F�Ŕ��˒e����ʂ��₷��
                        m_Direction = player->GetForwardVector();
                        m_Life = BULLET_LIFE;

                        Manager::AddHitStop(3);
                        if (g_Camera) g_Camera->Shake(0.2f, 8);
                        ShockwaveSystem::AddShockwave(player->GetPosition(), 6.0f, 0.0f, 2.5f, 4.0f, 20, 0.0f, 0);
                        return;
                    }
                    else
                    {
                        // �ʏ�K�[�h�F�_���[�W�����A�e����
                        Manager::AddHitStop(2);
                        SetDestroy();
                        return;
                    }
                }
                else
                {
                    // ������ ��e�i�ʏ�_���[�W�j ������
                    HitInfo hitInfo;
                    hitInfo.damage = 1;
                    hitInfo.hitSourcePos = m_Position;
                    player->OnHit(hitInfo);
                    SetDestroy();
                    return;
                }
            }
        }
    }
    else
    {
        // === ���˂��ꂽ�����̒e�F�G�l�~�[�iEnemy�j�Ƃ̏Փ˔��� ===
        for (GameObject* obj : Manager::GetGameObjectList())
        {
            if (!obj || obj->IsDestroy() || obj == this || obj == player) continue;
            if (obj->GetObjectType() != ObjectType::Enemy && obj->GetObjectType() != ObjectType::Boss) continue;

            Enemy* enemy = static_cast<Enemy*>(obj);

            // ���łɓ|����Ă���G�l�~�[�͑ΏۊO
            EnemyState eState = enemy->GetEnemyState();
            if (eState == EnemyState::DEFEATED || eState == EnemyState::BLOWN_AWAY || eState == EnemyState::VACUUMED) continue;

            // �e�ƓG�̋�������
            XMFLOAT3 diff = m_Position - enemy->GetPosition();
            float dist = MathHelper::Length(diff);
            float limitDist = GetRadius() + enemy->GetRadius();

            if (dist < limitDist)
            {
                HitInfo hitInfo;
                hitInfo.hitSourcePos = m_Position;
                if (enemy->GetObjectType() == ObjectType::Boss)
                {
                    hitInfo.damage = GetDamage();
                    enemy->OnHit(hitInfo);
                }
                else
                {
                    float force = 0.35f;
                    XMFLOAT3 pushVel = XMFLOAT3(m_Direction.x * force, 0.18f, m_Direction.z * force);
                    hitInfo.damage = 1;
                    hitInfo.knockbackVel = pushVel;
                    enemy->OnHit(hitInfo);
                }

                // �e�͏���
                SetDestroy();
                return;
            }
        }
    }

    // ǂƂ̏Փ˔iǂɓŁBełlj
    for (GameObject* obj : Manager::GetGameObjectList())
    {
        if (!obj || obj->IsDestroy() || obj == this || obj == player) continue;
        
        // 敵、ボス、地面、弾丸、スカイドーム、システムオブジェクトは除外（壁などの障害物のみと衝突消滅）
        ObjectType type = obj->GetObjectType();
        if (type == ObjectType::Enemy || 
            type == ObjectType::Boss || 
            type == ObjectType::Field || 
            type == ObjectType::Bullet ||
            type == ObjectType::Skybox ||
            type == ObjectType::Unknown) 
        {
            continue;
        }

        if (Collision::CheckAABB(this, obj))
        {
            SetDestroy();
            return;
        }
    }

    // �����̃J�E���g�_�E��
    m_Life--;
    if (m_Life <= 0)
    {
        SetDestroy();
    }
}

// 
// `揈iVhE/AEgCpXpj
// 
void EnemyBullet::Draw()
{
    // シャドウマップやアウトラインでは弾を描画しない（黒潰れ防止）
    if (Renderer::IsShadowMode() || Renderer::IsOutlineMode()) return;

    // 専用シェーダー(projectile_ps)で描く。ProjectileFx が未初期化のときだけ従来のキューブ描画へ
    if (ProjectileFx::IsReady())
    {
        float seed = fmodf(m_Position.x * 0.31f + m_Position.z * 0.17f, 1.0f);
        ProjectileFx::Draw(m_Position, 1.5f + (m_IsBossBullet ? 0.5f : 0.0f), ProjectileFx::ENEMY_BOLT, m_IsPlayerOwned ? 1.0f : 0.0f, m_EmissiveColor, seed);
        return;
    }

    XMMATRIX worldMatrix =
        XMMatrixScaling(m_Scale.x, m_Scale.y, m_Scale.z) *
        XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z) *
        XMMatrixTranslation(m_Position.x, m_Position.y, m_Position.z);
    Renderer::SetWorldMatrix(worldMatrix);

    // 鮮やかな自発光（エミッシブ）マテリアルを設定
    MATERIAL bulletMat;
    ZeroMemory(&bulletMat, sizeof(bulletMat));
    bulletMat.Diffuse       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    bulletMat.Ambient       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    bulletMat.Specular      = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    bulletMat.Emission      = XMFLOAT4(m_EmissiveColor.x, m_EmissiveColor.y, m_EmissiveColor.z, 1.0f);
    bulletMat.Shininess     = 0.0f;
    bulletMat.TextureEnable = FALSE; // テクスチャなしの純粋なネオン発光体
    bulletMat.RimPower      = 0.0f;
    Renderer::SetMaterial(bulletMat);

    Renderer::SetupCubeDraw();
    Renderer::GetDeviceContext()->Draw(36, 0);
}

// ─────────────────────────────────────────────
// メモリプール管理の実装
// ─────────────────────────────────────────────
void* EnemyBullet::m_PoolMemory = nullptr;
bool* EnemyBullet::m_UsedList = nullptr;

void EnemyBullet::InitPool()
{
    if (m_PoolMemory) return; // 二重初期化防止
    m_PoolMemory = ::operator new(sizeof(EnemyBullet) * POOL_SIZE);
    m_UsedList = new bool[POOL_SIZE];
    for (size_t i = 0; i < POOL_SIZE; ++i) {
        m_UsedList[i] = false;
    }
}

void EnemyBullet::UninitPool()
{
    if (m_PoolMemory) {
        ::operator delete(m_PoolMemory);
        m_PoolMemory = nullptr;
    }
    if (m_UsedList) {
        delete[] m_UsedList;
        m_UsedList = nullptr;
    }
}

void* EnemyBullet::operator new(size_t size)
{
    if (!m_PoolMemory) {
        InitPool();
    }

    if (size != sizeof(EnemyBullet)) {
        return ::operator new(size);
    }

    for (size_t i = 0; i < POOL_SIZE; ++i) {
        if (!m_UsedList[i]) {
            m_UsedList[i] = true;
            return static_cast<char*>(m_PoolMemory) + (i * sizeof(EnemyBullet));
        }
    }

    return ::operator new(size);
}

void EnemyBullet::operator delete(void* p)
{
    if (!p) return;

    if (m_PoolMemory) {
        ptrdiff_t offset = static_cast<char*>(p) - static_cast<char*>(m_PoolMemory);
        ptrdiff_t index = offset / sizeof(EnemyBullet);

        if (index >= 0 && index < static_cast<ptrdiff_t>(POOL_SIZE) && (offset % sizeof(EnemyBullet) == 0)) {
            m_UsedList[index] = false;
            return;
        }
    }

    ::operator delete(p);
}
