#include "player_combat.h"
#include "casting_system.h"
#include "player_visual.h"
#include "event_system.h"
#include "event_types.h"
#include "player.h"
#include "player_movement.h"
#include "math_helper.h"
#include "player_controller.h"
#include "collision.h"
#include "manager.h"
#include "camera.h"
#include "game_constants.h"
#include "enemy.h"
#include "boss_enemy.h"
#include "enemy_bullet.h"
#include "shockwave.h"
#include "sound_manager.h"
#include "progression_manager.h"
#include "main.h"
#include <algorithm>

using namespace DirectX;

// =================================================================
// Constructor / Destructor
// =================================================================
PlayerCombat::PlayerCombat(Player* owner)
    : m_Owner(owner)
{
}

PlayerCombat::~PlayerCombat()
{
}

// =================================================================
// Initialize
// =================================================================
void PlayerCombat::Init()
{
}

// =================================================================
// Update Frame
// =================================================================
int PlayerCombat::CalcChargeStage(float spinSpeed)
{
    float ratio = spinSpeed / Constants::Player::MAX_SPIN_SPEED;
    int stage = 0;
    for (int i = 0; i < 4; ++i) {
        if (ratio >= Constants::Player::SPIN_STAGE_THRESHOLD[i]) stage = i + 1;
    }
    return stage;
}

int PlayerCombat::GetChargeStage() const
{
    if (m_Owner->GetState() != PlayerState::SPINNING) return 0;
    return CalcChargeStage(m_Owner->GetCurrentSpinSpeed());
}

void PlayerCombat::Update()
{
    if (m_NonSpinThrowCooldown > 0) m_NonSpinThrowCooldown--;
    if (m_Owner->GetState() != PlayerState::SPINNING) { m_LastChargeStage = 0; DisarmRelease(); }

    // Update guard status
    if (m_Owner->GetDamageTimer() <= 0 && m_Owner->GetState() == PlayerState::IDLE && !m_Owner->GetGrabbedEnemy()) {
        if (PlayerController::IsGuardAction()) {
            m_Owner->IncrementGuardTimer();
        } else {
            m_Owner->SetGuardTimer(0);
        }
    } else {
        m_Owner->SetGuardTimer(0);
    }

    // カットシーン中はロックオンおよび戦闘ロジックの実行を抑止
    if (Manager::IsCutsceneActive()) {
        m_Owner->SetLockOnTarget(nullptr);
        m_Owner->SetLockOnFrame(0);
        return;
    }

    // Update Lockon: ジャスト回避（Warp Slash突撃可能）またはタックル突撃有効時のみロックオンを探索・維持
    bool canWarpSlash = Manager::IsSlowMotionActive() && m_Owner->CanWarpSlash() && m_Owner->GetWarpSlashCount() < 3;
    bool canTackle    = m_Owner->GetTackleTimer() > 0;

    if (canWarpSlash || canTackle) {
        FindLockOnTarget();
    } else {
        if (m_Owner->GetWarpSlashCount() > 0) {
            LOG_INFO("[PlayerCombat] SlowMotion 終了: WarpSlashCount(%d) をリセット\n", m_Owner->GetWarpSlashCount());
        }
        m_Owner->SetLockOnTarget(nullptr);
        m_Owner->SetLockOnFrame(0);
        if (!Manager::IsSlowMotionActive()) {
            m_Owner->SetWarpSlashCount(0);
            m_Owner->SetCanWarpSlash(true);
        }
    }

    m_Owner->IncrementMarkerTimer();

    // Check states if not stunned
    if (m_Owner->GetDamageTimer() <= 0) {
        switch (m_Owner->GetState()) {
        case PlayerState::IDLE:
            UpdateIdle();
            break;
        case PlayerState::GRABBED:
            UpdateGrabbed();
            break;
        case PlayerState::SPINNING:
            UpdateSpinning();
            break;
        case PlayerState::CASTING:
            UpdateCasting();
            break;
        }
    }
}

// =================================================================
// IDLE State Combat Update
// =================================================================
void PlayerCombat::UpdateIdle()
{
    // ─────────────────────────────────────────────────────────────
    // 1. Warp Slash Counter (during Witch Time / Slow Motion with LockOn)
    // ※ ジャスト回避時に TackleTimer が付与されるため、Tackle Warp よりも
    //    Warp Slash を優先して評価する必要がある。
    // ─────────────────────────────────────────────────────────────
    if (Manager::IsSlowMotionActive() && m_Owner->CanWarpSlash() && m_Owner->GetLockOnTarget() && m_Owner->GetWarpSlashCount() < 3) {
        if (PlayerController::IsGrabOrThrowAction()) {
            LOG_INFO("[PlayerCombat] Action Check: SlowMotion=1, CanWarp=%d, LockOn=%p, Count=%d\n",
                     m_Owner->CanWarpSlash() ? 1 : 0, m_Owner->GetLockOnTarget(), m_Owner->GetWarpSlashCount());

            bool hasGrabTarget = false;
            float grabRange = Constants::Player::GRAB_RANGE;
            if (ProgressionManager::HasQuickGrab()) grabRange *= 1.25f;
            for (GameObject* obj : Manager::GetGameObjectList()) {
                if (!obj || obj == m_Owner || obj->IsDestroy()) continue;
                if (obj->GetObjectType() != ObjectType::Enemy) continue;
                Enemy* e = static_cast<Enemy*>(obj);
                if (e->GetEnemyState() != EnemyState::NORMAL) continue;

                float dist = MathHelper::Length(e->GetPosition() - m_Owner->GetPosition());
                if (dist < grabRange) {
                    hasGrabTarget = true;
                    break;
                }
            }

            if (!hasGrabTarget) {
                LOG_INFO("[PlayerCombat] ★★★ Warp Slash Counter 実行開始! target=%p ★★★\n", m_Owner->GetLockOnTarget());
                m_Owner->IncrementWarpSlashCount();
                m_Owner->SetWarpSlashSuccess(true);
                m_Owner->SetTackleTimer(0); // タックルタイマーも消費

                Enemy* target = m_Owner->GetLockOnTarget();
                XMFLOAT3 targetPos = target->GetPosition();
                XMFLOAT3 startPos = m_Owner->GetPosition();
            
                XMVECTOR vStart = XMLoadFloat3(&startPos);
                XMVECTOR vTarget = XMLoadFloat3(&targetPos);
                XMVECTOR vDiff = vTarget - vStart;
                vDiff = XMVectorSetY(vDiff, 0.0f);
                float dist = XMVectorGetX(XMVector3Length(vDiff));
                
                XMVECTOR vDir = (dist > 0.001f) ? (vDiff / dist) : XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
                
                float halfWidth = target->GetSize().x * target->GetScale().x * 0.5f;
                float warpDistance = halfWidth + 1.0f;
                
                XMVECTOR vWarpPos = vTarget - vDir * warpDistance;
                XMFLOAT3 warpPos;
                XMStoreFloat3(&warpPos, vWarpPos);
                warpPos.y = m_Owner->GetPosition().y;
                
                m_Owner->SetPosition(warpPos);
                m_Owner->SetScale(XMFLOAT3(1.8f, 0.4f, 1.8f));
                
                XMFLOAT3 dir;
                XMStoreFloat3(&dir, vDir);
                
                XMFLOAT3 rot = m_Owner->GetRotation();
                rot.y = atan2f(dir.x, dir.z);
                m_Owner->SetRotation(rot);
                
                XMFLOAT3 boltStart = startPos;
                XMFLOAT3 boltEnd = targetPos;
                boltStart.y += 0.3f;
                boltEnd.y += 0.3f;
                m_Owner->AddLightningEffect(boltStart, boltEnd);
                m_Owner->AddLightningEffect(XMFLOAT3(boltStart.x + 0.1f, boltStart.y, boltStart.z), XMFLOAT3(boltEnd.x + 0.1f, boltEnd.y, boltEnd.z));
                m_Owner->AddLightningEffect(XMFLOAT3(boltStart.x - 0.1f, boltStart.y, boltStart.z), XMFLOAT3(boltEnd.x - 0.1f, boltEnd.y, boltEnd.z));
                
                ShockwaveSystem::AddShockwave(warpPos, 4.0f, 0.0f, 2.5f, 4.0f, 20, 1.5f, 0);
                
                // ジャスト回避後の突進スラッシュ攻撃音を再生
                SoundManager::PlaySE(SoundID::SE_SLASH, 1.5f);
                
                if (target->GetObjectType() == ObjectType::Boss) {
                    BossEnemy* boss = static_cast<BossEnemy*>(target);
                    HitInfo hitInfo;
                    hitInfo.damage = 4;
                    hitInfo.hitSourcePos = m_Owner->GetPosition();
                    boss->OnHit(hitInfo);
                } else {
                    XMFLOAT3 pushVel = XMFLOAT3(dir.x * 1.6f, 0.6f, dir.z * 1.6f);
                    target->SetVelocity(pushVel);
                    target->SetEnemyState(EnemyState::BLOWN_AWAY);
                    target->SetLightning(true);
                    target->Defeat(0.0f, 2.0f, 3.0f);
                }
                
                Manager::AddHitStop(15);
                if (g_Camera) {
                    g_Camera->Shake(0.45f, 15);
                }
                
                // ワープスラッシュ命中時の衝撃演出（強ラジアルブラー＆色収差）
                Manager::TriggerRadialBlur(0.70f);
                Manager::TriggerChromaticAberration(0.50f);

                Manager::StartSlowMotion(90);
                LOG_INFO("[PlayerCombat] ★★★ Warp Slash Counter 完了 (Count=%d, Success=%d) ★★★\n",
                         m_Owner->GetWarpSlashCount(), m_Owner->GetWarpSlashSuccess() ? 1 : 0);
                return;
            } else {
                LOG_INFO("[PlayerCombat] Warp Slash blocked by nearby grab target (dist < grabRange)\n");
            }
        }
    }

    // ─────────────────────────────────────────────────────────────
    // 2. Tackle Warp Attack
    // ─────────────────────────────────────────────────────────────
    if (m_Owner->GetTackleTimer() > 0 && PlayerController::IsGrabOrThrowAction()) {
        Enemy* target = nullptr;
        
        if (m_Owner->GetLockOnTarget() && !m_Owner->GetLockOnTarget()->IsDestroy()) {
            target = m_Owner->GetLockOnTarget();
        } else {
            float nearestDist = 15.0f;
            for (GameObject* obj : Manager::GetGameObjectList()) {
                if (!obj || obj == m_Owner || obj->IsDestroy()) continue;
                if (obj->GetObjectType() != ObjectType::Enemy && obj->GetObjectType() != ObjectType::Boss) continue;
                Enemy* e = static_cast<Enemy*>(obj);
                if (e->GetEnemyState() == EnemyState::DEFEATED) continue;
                
                float dist = MathHelper::Length(e->GetPosition() - m_Owner->GetPosition());
                if (dist < nearestDist) {
                    nearestDist = dist;
                    target = e;
                }
            }
        }
        
        if (target) {
            LOG_INFO("[PlayerCombat] Tackle Warp Attack 実行 (TackleTimer=%d, target=%p)\n",
                     m_Owner->GetTackleTimer(), target);
            XMFLOAT3 targetPos = target->GetPosition();
            XMFLOAT3 startPos = m_Owner->GetPosition();
            
            XMVECTOR vStart = XMLoadFloat3(&startPos);
            XMVECTOR vTarget = XMLoadFloat3(&targetPos);
            XMVECTOR vDiff = vTarget - vStart;
            vDiff = XMVectorSetY(vDiff, 0.0f);
            float dist = XMVectorGetX(XMVector3Length(vDiff));
            
            XMVECTOR vDir = (dist > 0.001f) ? (vDiff / dist) : XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
            
            float targetRadius = target->GetRadius();
            float warpDistance = targetRadius + 0.8f;
            
            XMVECTOR vWarpPos = vTarget - vDir * warpDistance;
            XMFLOAT3 warpPos;
            XMStoreFloat3(&warpPos, vWarpPos);
            warpPos.y = m_Owner->GetPosition().y;
            
            m_Owner->SetPosition(warpPos);
            XMFLOAT3 dir;
            XMStoreFloat3(&dir, vDir);
            
            XMFLOAT3 rot = m_Owner->GetRotation();
            rot.y = atan2f(dir.x, dir.z);
            m_Owner->SetRotation(rot);
            
            m_Owner->SetScale(XMFLOAT3(1.8f, 0.4f, 1.8f));
            if (m_Owner->GetMovementModule()) {
                m_Owner->GetMovementModule()->SetScaleVelocity(0.08f, -0.1f, 0.08f);
            }
            
            ShockwaveSystem::AddShockwave(warpPos, 5.0f, 0.0f, 2.5f, 4.0f, 20, 1.5f, 0);
            
            // ジャスト回避後の突進タックル攻撃音を再生
            SoundManager::PlaySE(SoundID::SE_SLASH, 1.5f);
            
            if (target->GetObjectType() == ObjectType::Boss) {
                BossEnemy* boss = static_cast<BossEnemy*>(target);
                HitInfo hitInfo;
                hitInfo.damage = 3;
                hitInfo.hitSourcePos = m_Owner->GetPosition();
                boss->OnHit(hitInfo);
            } else {
                XMFLOAT3 pushVel = XMFLOAT3(dir.x * 1.8f, 0.6f, dir.z * 1.8f);
                target->SetVelocity(pushVel);
                target->SetEnemyState(EnemyState::BLOWN_AWAY);
                target->Defeat(0.0f, 1.0f, 2.0f);
            }
            
            Manager::AddHitStop(12);
            if (g_Camera) {
                g_Camera->Shake(0.35f, 12);
            }
            
            m_Owner->SetTackleTimer(0);
            return;
        }
    }

    // Try grabbing a nearby enemy
    if (PlayerController::IsGrabOrThrowAction()) {
        float grabRange = Constants::Player::GRAB_RANGE;
        if (ProgressionManager::HasQuickGrab()) grabRange *= 1.25f;
        Enemy* nearest  = nullptr;
        float  nearestDist = grabRange;

        for (GameObject* obj : Manager::GetGameObjectList()) {
            if (!obj || obj == m_Owner || obj->IsDestroy()) continue;
            if (obj->GetObjectType() != ObjectType::Enemy) continue;
            Enemy* e = static_cast<Enemy*>(obj);
            if (e->GetEnemyState() != EnemyState::NORMAL) continue;

            XMFLOAT3 toEnemy = e->GetPosition() - m_Owner->GetPosition();
            float dist = MathHelper::Length(toEnemy);
            if (dist < nearestDist) {
                nearestDist = dist;
                nearest = e;
            }
        }

        if (nearest) {
            m_Owner->SetGrabbedEnemy(nearest);
            SoundManager::PlaySE(SoundID::SE_GRAB);
        }
    }
}

// =================================================================
// GRABBED State Update
// =================================================================
void PlayerCombat::UpdateGrabbed()
{
    if (m_Owner->GetGrabbedEnemy() && PlayerController::IsSpinToggleAction()) {
        m_Owner->SetState(PlayerState::SPINNING);
        m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);
        m_Owner->SetSpinOrbitYaw(m_Owner->GetRotation().y);
    }

    if (m_Owner->GetGrabbedEnemy() && PlayerController::IsGrabOrThrowAction()) {
        Throw();
        return;
    }

    if (!m_Owner->GetGrabbedEnemy()) {
        m_Owner->SetState(PlayerState::IDLE);
    }
}

// =================================================================
namespace {
    // 角度を -π〜π に正規化する
    float WrapPi(float a)
    {
        while (a > XM_PI)  a -= XM_2PI;
        while (a < -XM_PI) a += XM_2PI;
        return a;
    }
}

// 狙いの向き: カメラ正面を基準に、近くの敵・ボスがいれば角度を吸い付かせる
float PlayerCombat::ComputeAimYaw() const
{
    float baseYaw = m_Owner->GetRotation().y;
    XMFLOAT3 pPos = m_Owner->GetPosition();

    float bestDiff = 0.0f;
    float bestAbs  = Constants::Player::AIM_ASSIST_ANGLE;   // 有効角内で最も正面に近い対象を選ぶ
    bool  found    = false;

    auto consider = [&](GameObject* obj) {
        if (!obj || obj->IsDestroy() || obj == m_Owner || obj == m_Owner->GetGrabbedEnemy()) return;
        XMFLOAT3 p = obj->GetPosition();
        float dx = p.x - pPos.x;
        float dz = p.z - pPos.z;
        float distSq = dx * dx + dz * dz;
        float range = Constants::Player::AIM_ASSIST_RANGE;
        if (distSq < 0.25f || distSq > range * range) return;
        float diff = WrapPi(atan2f(dx, dz) - baseYaw);
        float ad = fabsf(diff);
        if (ad < bestAbs) { bestAbs = ad; bestDiff = diff; found = true; }
    };

    for (GameObject* obj : Manager::GetCategoryList(ObjectType::Enemy)) {
        Enemy* e = static_cast<Enemy*>(obj);
        if (!e) continue;
        EnemyState st = e->GetEnemyState();
        if (st == EnemyState::DEFEATED || st == EnemyState::BLOWN_AWAY || st == EnemyState::FLYING) continue;
        consider(obj);
    }
    BossEnemy* boss = Manager::GetGameObject<BossEnemy>();
    if (boss && boss->GetEnemyState() != EnemyState::DEFEATED) consider(boss);

    if (!found) return baseYaw;
    return baseYaw + bestDiff * Constants::Player::AIM_ASSIST_STRENGTH;
}

void PlayerCombat::DisarmRelease()
{
    m_ReleaseArmed = false;
    m_ReleaseTimer = 0;
}

void PlayerCombat::UpdateSpinning()
{
    float targetSpinSpeed = Constants::Player::MAX_SPIN_SPEED;
    float accel = Constants::Player::SPIN_ACCELERATION;
    if (ProgressionManager::HasGiantSpin()) {
        targetSpinSpeed *= 1.30f;
        accel *= 1.40f;
    }
    float currentSpeed = m_Owner->GetCurrentSpinSpeed();
    currentSpeed += (targetSpinSpeed - currentSpeed) * accel;
    m_Owner->SetCurrentSpinSpeed(currentSpeed);

    // チャージ段階到達の瞬間にSEと軽いヒットストップ
    int chargeStage = CalcChargeStage(currentSpeed);
    if (chargeStage > m_LastChargeStage) {
        SoundManager::PlaySE(SoundID::SE_PARRY);
        Manager::AddHitStop(3);
    }
    m_LastChargeStage = chargeStage;

    float orbitYaw = m_Owner->GetSpinOrbitYaw() + currentSpeed;
    if (orbitYaw > XM_2PI) orbitYaw -= XM_2PI;
    m_Owner->SetSpinOrbitYaw(orbitYaw);

    if (g_Camera) {
        float dynamicShake = 0.01f + currentSpeed * 0.15f;
        g_Camera->Shake(dynamicShake, 2);
    }

    // スピン加速に応じたスピードブラー
    float spinRatio = currentSpeed / Constants::Player::MAX_SPIN_SPEED;
    if (spinRatio > 0.4f) {
        Manager::TriggerRadialBlur(spinRatio * 0.25f);
    }

    // Vacuum absorption effect
    if (m_Owner->HasVacuumItem()) {
        float vacuumRadius = 8.0f;
        float vacuumForce = 0.03f;

        for (GameObject* obj : Manager::GetGameObjectList()) {
            if (!obj || obj == m_Owner || obj == m_Owner->GetGrabbedEnemy()) continue;

            if (obj->GetObjectType() == ObjectType::Enemy) {
                Enemy* enemy = static_cast<Enemy*>(obj);
                if (enemy->GetEnemyState() == EnemyState::NORMAL || enemy->GetEnemyState() == EnemyState::CHASING) {
                    XMFLOAT3 enemyPos = enemy->GetPosition();
                    XMFLOAT3 diff = m_Owner->GetPosition() - enemyPos;
                    float distSq = MathHelper::LengthSq(diff);

                    if (distSq < vacuumRadius * vacuumRadius && distSq > 0.01f) {
                        float dist = sqrtf(distSq);
                        XMFLOAT3 dir = diff / dist;

                        float spinDirSign = (m_Owner->GetAngularVelocity() >= 0.0f) ? 1.0f : -1.0f;
                        XMFLOAT3 tangent = XMFLOAT3(-dir.z, 0.0f, dir.x) * spinDirSign * 0.3f;
                        XMFLOAT3 force = (dir + tangent) * vacuumForce;

                        XMFLOAT3 vel = enemy->GetVelocity();
                        vel.x += force.x;
                        vel.z += force.z;
                        enemy->SetVelocity(vel);

                        enemy->SetEnemyState(EnemyState::VACUUMED);
                    }
                }
            }
        }
    }

    // --- 詠唱モードへ移行: 回転中かつチャージLv1以上で E キー ---
    if (PlayerController::IsCastStartAction() && chargeStage >= 1 && m_Owner->GetGrabbedEnemy()) {
        DisarmRelease();
        CastingSystem::Start(chargeStage);
        m_Owner->SetState(PlayerState::CASTING);
        return;
    }

    // --- リリース予約: ボタンを押すと、敵が狙いの方向を通過する瞬間に放つ ---
    // 回転が遅くて回転と呼べない間(非回転投げ扱い)は従来どおり即座に投げる
    if (PlayerController::IsGrabOrThrowAction()) {
        if (currentSpeed < Constants::Player::SPIN_THROW_MIN_SPEED || m_ReleaseArmed) {
            // 非回転投げ、または予約中の再押し: 今の狙いで即座に放つ
            m_ThrowYaw = ComputeAimYaw();
            m_UseThrowYaw = true;
            DisarmRelease();
            Throw();
            m_UseThrowYaw = false;
            return;
        }
        m_ReleaseArmed = true;
        m_ReleaseTimer = 0;
        SoundManager::PlaySE(SoundID::SE_GRAB);
    }

    if (m_ReleaseArmed) {
        m_ReleaseTimer++;
        float aimYaw = ComputeAimYaw();
        float cur  = WrapPi(m_Owner->GetSpinOrbitYaw() - aimYaw);   // 敵の向き - 狙い（0を負から正へ跨ぐ瞬間に放つ）
        float prev = WrapPi(cur - currentSpeed);
        bool crossed = (prev <= 0.0f && cur >= 0.0f && (cur - prev) < XM_PI);

        float revFrames = (currentSpeed > 0.001f) ? (XM_2PI / currentSpeed) + 3.0f : (float)Constants::Player::RELEASE_MAX_WAIT_FRAMES;
        float maxWait = (std::min)(revFrames, (float)Constants::Player::RELEASE_MAX_WAIT_FRAMES);
        bool timedOut = ((float)m_ReleaseTimer > maxWait);

        if (crossed || timedOut) {
            m_ThrowYaw = crossed ? aimYaw : m_Owner->GetRotation().y;
            m_UseThrowYaw = true;
            DisarmRelease();
            Throw();
            m_UseThrowYaw = false;
            return;
        }
    }

    if (PlayerController::IsSpinToggleAction()) {
        DisarmRelease();
        m_Owner->SetState(PlayerState::GRABBED);
        m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);
    }

    if (!m_Owner->GetGrabbedEnemy()) {
        m_Owner->SetState(PlayerState::IDLE);
        m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);
    }
}

// =================================================================
// CASTING State Update
// =================================================================
void PlayerCombat::UpdateCasting()
{
    if (!m_Owner->GetGrabbedEnemy()) {
        CastingSystem::Cancel();
        m_Owner->SetState(PlayerState::IDLE);
        m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);
        return;
    }

    CastingSystem::Update();

    if (!CastingSystem::IsActive() && CastingSystem::HasPendingResult()) {
        CastResult res = CastingSystem::ConsumeResult();
        ExecuteCastThrow(res);
    }
}

void PlayerCombat::ExecuteCastThrow(const CastResult& result)
{
    Enemy* grabbed = m_Owner->GetGrabbedEnemy();
    if (!grabbed) {
        m_Owner->SetState(PlayerState::IDLE);
        return;
    }

    // 投擲前に一時的に SPINNING 状態として通常の Throw() を流用し、狙い方向へ発射
    m_Owner->SetState(PlayerState::SPINNING);
    m_ThrowYaw    = ComputeAimYaw();
    m_UseThrowYaw = true;
    Throw();
    m_UseThrowYaw = false;

    if (!result.completed) {
        return;
    }

    if (PlayerVisual* vis = m_Owner->GetVisualModule()) {
        vis->TriggerCastFinishMotion();
    }

    // 詠唱結果に応じた速度ブーストと魔法効果の付与
    XMFLOAT3 vel = grabbed->GetVelocity();
    vel.x *= result.powerMultiplier;
    vel.z *= result.powerMultiplier;
    grabbed->SetVelocity(vel);

    float ratio = (std::min)(1.0f, grabbed->GetThrowSpinRatio() * result.powerMultiplier);
    grabbed->SetThrowSpinRatio(ratio);

    switch (result.spellType) {
    case CastSpellType::POWER_THROW:
        ShockwaveSystem::AddShockwave(m_Owner->GetPosition(), 4.5f, 0.2f, 2.0f, 2.5f, 18, 1.2f, 0);
        break;
    case CastSpellType::CHAIN_LIGHTNING:
        grabbed->SetLightning(true);
        Manager::TriggerFlash(XMFLOAT4(0.3f, 0.85f, 1.0f, 0.30f), 0.05f);
        break;
    case CastSpellType::MEGA_EXPLOSION:
        grabbed->SetExplosive(true);
        Manager::TriggerFlash(XMFLOAT4(1.0f, 0.6f, 0.15f, 0.35f), 0.05f);
        break;
    case CastSpellType::ULTIMATE_COMBO:
        grabbed->SetExplosive(true);
        grabbed->SetLightning(true);
        ShockwaveSystem::AddShockwave(m_Owner->GetPosition(), 6.0f, 2.5f, 1.8f, 0.3f, 24, 1.5f, 0);
        Manager::TriggerFlash(XMFLOAT4(1.0f, 0.92f, 0.45f, 0.45f), 0.04f);
        Manager::AddHitStop(8);
        break;
    default:
        break;
    }

    Manager::TriggerRadialBlur(0.45f);
    if (g_Camera) g_Camera->Shake(0.25f, 10);
}

// =================================================================
// Throw Object
// =================================================================
void PlayerCombat::Throw()
{
    if (m_Owner->GetGrabbedEnemy()) {
        // 威力の根拠はSPINNING中のスピン値のみ（回転角差分による抜け道を防ぐ）
        float spinSpeed = (m_Owner->GetState() == PlayerState::SPINNING) ? m_Owner->GetCurrentSpinSpeed() : 0.0f;
        bool  isNonSpinThrow = (spinSpeed < Constants::Player::SPIN_THROW_MIN_SPEED);

        // 非回転投げはクールダウン中は不可
        if (isNonSpinThrow && m_NonSpinThrowCooldown > 0) return;

        float throwYaw = m_UseThrowYaw ? m_ThrowYaw : m_Owner->GetRotation().y;

        XMFLOAT3 rot = m_Owner->GetRotation();
        rot.y = throwYaw;
        m_Owner->SetRotation(rot);

        XMFLOAT3 fwdF = XMFLOAT3(sinf(rot.y), 0.0f, cosf(rot.y));

        // 非回転投げ: ダメージ無しのノックバックのみ（距離を稼ぐ脱出手段）
        if (isNonSpinThrow) {
            Enemy* grabbed = m_Owner->GetGrabbedEnemy();
            grabbed->SetVelocity(fwdF * Constants::Player::NONSPIN_THROW_SPEED);
            grabbed->SetEnemyState(EnemyState::FLYING);
            grabbed->SetThrownByPlayer(false);
            grabbed->SetThrowSpinRatio(0.0f);

            SoundManager::PlaySE(SoundID::SE_HIT_ENEMY);
            m_NonSpinThrowCooldown = Constants::Player::NONSPIN_THROW_COOLDOWN;

            m_Owner->SetGrabbedEnemy(nullptr);
            m_Owner->SetState(PlayerState::IDLE);
            m_Owner->SetAutoSpinning(false);
            m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);
            m_Owner->SetScale(XMFLOAT3(1.6f, 0.5f, 1.6f));
            if (g_Camera) g_Camera->Shake(0.05f, 6);
            return;
        }

        float baseThrowSpeed = Constants::Player::THROW_FORCE;
        if (ProgressionManager::HasHeavyThrow()) baseThrowSpeed *= 1.25f;
        float speedBoost = spinSpeed * 6.0f;
        float totalSpeed = baseThrowSpeed + speedBoost;

        // スピン回転速度比率（0.0f〜1.0f）を算出
        float spinRatio = 0.0f;
        if (Constants::Player::MAX_SPIN_SPEED > 0.0f) {
            spinRatio = spinSpeed / Constants::Player::MAX_SPIN_SPEED;
            if (spinRatio < 0.0f) spinRatio = 0.0f;
            if (spinRatio > 1.0f) spinRatio = 1.0f;
        }

        // 段階に応じた威力: 各段階の値から次段階の値へ、段階内の到達度で補間する（段階4は一定）
        int chargeStage = CalcChargeStage(spinSpeed);
        if (chargeStage > 0) {
            const float* g = Constants::Player::SPIN_STAGE_GUARANTEE;
            const float* th = Constants::Player::SPIN_STAGE_THRESHOLD;
            float lo = th[chargeStage - 1];
            float hi = (chargeStage < 4) ? th[chargeStage] : 1.0f;
            float p = (hi > lo) ? (spinRatio - lo) / (hi - lo) : 0.0f;
            if (p < 0.0f) p = 0.0f;
            if (p > 1.0f) p = 1.0f;
            float next = (chargeStage < 4) ? g[chargeStage + 1] : g[4];
            spinRatio = g[chargeStage] + (next - g[chargeStage]) * p;
        }

        XMFLOAT3 throwVelocity = fwdF * totalSpeed;

        if (m_Owner->HasGigantItem()) {
            throwVelocity.y = -0.3f - speedBoost * 0.6f;
        }

        m_Owner->GetGrabbedEnemy()->SetVelocity(throwVelocity);
        m_Owner->GetGrabbedEnemy()->SetEnemyState(EnemyState::FLYING);
        m_Owner->GetGrabbedEnemy()->SetThrownByPlayer(true);
        m_Owner->GetGrabbedEnemy()->SetThrowSpinRatio(spinRatio);

        // 最大チャージ(4段階)のボーナス: 着弾時に爆発
        if (chargeStage >= 4) {
            m_Owner->GetGrabbedEnemy()->SetExplosive(true);
        }

        SoundManager::PlaySE(SoundID::SE_THROW);

        if (m_Owner->HasVacuumItem()) {
            m_Owner->GetGrabbedEnemy()->SetExplosive(true);
        }
        if (m_Owner->HasLightningItem()) {
            m_Owner->GetGrabbedEnemy()->SetLightning(true);
        }

        // Throw vacuumed enemies as well
        for (GameObject* obj : Manager::GetGameObjectList()) {
            if (!obj) continue;
            if (obj->GetObjectType() != ObjectType::Enemy) continue;
            Enemy* enemy = static_cast<Enemy*>(obj);
            if (enemy->GetEnemyState() == EnemyState::VACUUMED) {
                float finalSpeed = totalSpeed * 0.9f;
                XMFLOAT3 vacuumThrowVel = fwdF * finalSpeed;

                enemy->SetVelocity(vacuumThrowVel);
                enemy->SetEnemyState(EnemyState::FLYING);
                enemy->SetThrownByPlayer(true);
                enemy->SetThrowSpinRatio(spinRatio * 0.9f);
                enemy->SetExplosive(true);
            }
        }

        m_Owner->SetHasVacuumItem(false);
        m_Owner->SetHasGigantItem(false);
        m_Owner->SetHasLightningItem(false);

        m_Owner->SetGrabbedEnemy(nullptr);
        m_Owner->SetState(PlayerState::IDLE);
        m_Owner->SetAutoSpinning(false);
        m_Owner->SetCurrentSpinSpeed(Constants::Player::MIN_SPIN_SPEED);

        m_Owner->SetScale(XMFLOAT3(1.6f, 0.5f, 1.6f));

        float throwShake = 0.08f + spinSpeed * 1.8f;
        if (throwShake > 0.40f) throwShake = 0.40f;
        g_Camera->Shake(throwShake, 12);

        // 投擲リリースの瞬間的ブラートリガー
        float throwBlur = 0.35f + (throwShake * 0.6f);
        Manager::TriggerRadialBlur(throwBlur);
        Manager::TriggerChromaticAberration(0.25f);
    }
}

// =================================================================
// Apply Damage
// =================================================================
void PlayerCombat::OnHit(const HitInfo& info)
{
    if (Constants::Debug::INVINCIBLE_PLAYER || m_Owner->GetInvincibleTimer() > 0 || m_Owner->GetHP() <= 0) return;

    m_Owner->SetHP(m_Owner->GetHP() - info.damage);
    if (m_Owner->GetHP() < 0) m_Owner->SetHP(0);

    m_Owner->SetScale(XMFLOAT3(1.7f, 0.5f, 1.7f));

    m_Owner->SetDamageTimer(Constants::Player::DAMAGE_STUN_DURATION * 2);
    m_Owner->SetInvincibleTimer(Constants::Player::INVINCIBLE_DURATION * 3);

    if (m_Owner->GetGrabbedEnemy()) {
        m_Owner->GetGrabbedEnemy()->SetEnemyState(EnemyState::NORMAL);
        m_Owner->GetGrabbedEnemy()->SetVelocity(XMFLOAT3(0.0f, 0.0f, 0.0f));
        m_Owner->SetGrabbedEnemy(nullptr);
    }
    if (CastingSystem::IsActive()) {
        CastingSystem::Cancel();
    }
    m_Owner->SetState(PlayerState::IDLE);

    DirectX::XMFLOAT3 diff = m_Owner->GetPosition() - info.hitSourcePos;
    diff.y = 0.0f;
    float dist = MathHelper::Length(diff);
    if (dist > 0.001f) {
        diff.x /= dist;
        diff.z /= dist;
    } else {
        diff = DirectX::XMFLOAT3(0.0f, 0.0f, -1.0f);
    }

    XMFLOAT3 knockback = DirectX::XMFLOAT3(diff.x * 0.35f, 0.0f, diff.z * 0.35f);
    if (m_Owner->GetMovementModule()) {
        m_Owner->GetMovementModule()->ApplyKnockback(knockback);
    }

    PlayerHitEvent hitEvent;
    hitEvent.damage = info.damage;
    hitEvent.hitSourcePos = info.hitSourcePos;
    EventSystem::Publish<PlayerHitEvent>(hitEvent);

    SoundManager::PlaySE(SoundID::SE_PLAYER_HIT, 1.0f);
}

// =================================================================
// Parry Counter
// =================================================================
void PlayerCombat::ExecuteParryCounter(DirectX::XMFLOAT3 bulletPos)
{
    SoundManager::PlaySE(SoundID::SE_PARRY, 1.4f);

    Enemy* sandbag = Manager::AddGameObject<Enemy>();
    if (sandbag) {
        XMFLOAT3 spawnPos = bulletPos;
        spawnPos.y = -0.5f;
        sandbag->SetPosition(spawnPos);
        sandbag->SetScale(XMFLOAT3(1.2f, 1.2f, 1.2f));
        sandbag->SetSandbag(true);
    }

    m_Owner->SetScale(XMFLOAT3(0.8f, 1.3f, 0.8f));
    if (m_Owner->GetMovementModule()) {
        m_Owner->GetMovementModule()->SetScaleVelocity(-0.04f, 0.08f, -0.04f);
    }

    XMFLOAT3 boltStart = m_Owner->GetPosition();
    boltStart.y += 0.3f;
    XMFLOAT3 boltEnd = bulletPos;
    boltEnd.y += 0.3f;
    m_Owner->AddLightningEffect(boltStart, boltEnd);

    XMFLOAT3 shockPos = bulletPos;
    shockPos.y = -0.95f;
    ShockwaveSystem::AddShockwave(shockPos, 3.0f, 1.5f, 0.8f, 0.0f, 16, 0.0f, 0);

    PlayerParriedEvent parriedEvent;
    parriedEvent.position = bulletPos;
    EventSystem::Publish<PlayerParriedEvent>(parriedEvent);

    Manager::StartSlowMotion(90);
    m_Owner->DisableWarpSlash();
}

// =================================================================
// Find Lockon Target
// =================================================================
void PlayerCombat::FindLockOnTarget()
{
    if (!g_Camera) return;

    XMFLOAT3 camPos = g_Camera->GetPosition();
    XMFLOAT3 camFwd = g_Camera->GetForward();

    XMVECTOR vCamFwd = XMVector3Normalize(XMLoadFloat3(&camFwd));
    XMVECTOR vCamPos = XMLoadFloat3(&camPos);

    Enemy* bestTarget = nullptr;
    float maxCos = -1.0f;
    float maxDistance = 30.0f;
    float minCos = 0.7071f;

    for (GameObject* obj : Manager::GetGameObjectList()) {
        if (!obj || obj == m_Owner || obj->IsDestroy()) continue;
        ObjectType type = obj->GetObjectType();
        if (type != ObjectType::Enemy && type != ObjectType::Boss) continue;

        Enemy* enemy = static_cast<Enemy*>(obj);
        EnemyState state = enemy->GetEnemyState();
        if (state == EnemyState::DEFEATED || state == EnemyState::GRABBED || state == EnemyState::VACUUMED) continue;
        if (enemy == m_Owner->GetGrabbedEnemy()) continue;

        XMFLOAT3 enemyPos = enemy->GetPosition();
        XMVECTOR vEnemyPos = XMLoadFloat3(&enemyPos);

        float dist = MathHelper::Length(enemyPos - m_Owner->GetPosition());
        if (dist > maxDistance) continue;

        XMVECTOR vToEnemy = XMVector3Normalize(vEnemyPos - vCamPos);
        float cosAngle = XMVectorGetX(XMVector3Dot(vToEnemy, vCamFwd));

        if (cosAngle >= minCos) {
            if (cosAngle > maxCos) {
                maxCos = cosAngle;
                bestTarget = enemy;
            }
        }
    }

    // カメラ正面視野内に敵がいない場合は、プレイヤーから最も近い敵（20m以内）を自動選択
    if (!bestTarget) {
        float nearestDist = 20.0f;
        for (GameObject* obj : Manager::GetGameObjectList()) {
            if (!obj || obj == m_Owner || obj->IsDestroy()) continue;
            ObjectType type = obj->GetObjectType();
            if (type != ObjectType::Enemy && type != ObjectType::Boss) continue;

            Enemy* enemy = static_cast<Enemy*>(obj);
            EnemyState state = enemy->GetEnemyState();
            if (state == EnemyState::DEFEATED || state == EnemyState::GRABBED || state == EnemyState::VACUUMED) continue;
            if (enemy == m_Owner->GetGrabbedEnemy()) continue;

            float dist = MathHelper::Length(enemy->GetPosition() - m_Owner->GetPosition());
            if (dist < nearestDist) {
                nearestDist = dist;
                bestTarget = enemy;
            }
        }
    }

    if (bestTarget != m_Owner->GetLockOnTarget()) {
        m_Owner->SetLockOnTarget(bestTarget);
        m_Owner->SetLockOnFrame(0);
    } else if (m_Owner->GetLockOnTarget() != nullptr) {
        m_Owner->IncrementLockOnFrame();
    }
}
