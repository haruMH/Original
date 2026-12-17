#define _CRT_SECURE_NO_WARNINGS
#include "player_visual.h"
#include "player.h"
#include "player_movement.h"
#include "math_helper.h"
#include "renderer.h"
#include "manager.h"
#include "camera.h"
#include "enemy.h"
#include "boss_enemy.h"
#include "game_constants.h"
#include "player_combat.h"
#include "casting_system.h"
#include "aura_effect.h"
#include "input.h"
#include "save_system.h"
#include <algorithm>
#include <cstdio>

using namespace DirectX;

// =================================================================
// Constructor / Destructor
// =================================================================
PlayerVisual::PlayerVisual(Player* owner)
    : m_Owner(owner)
{
}

PlayerVisual::~PlayerVisual()
{
}

// =================================================================
// Initialize
// =================================================================
namespace {
    const float MODEL_HEIGHT = 1.6f;            // モデルの身長[m]（立方体の高さ1mより少し高い）
    const float GRAB_HOLD_TIME = 0.3f;
    const float MODEL_MOVE_THRESHOLD = 0.02f;   // これ以上動いていたら「走り」(1フレームあたりの移動量)

    // --- ジャンプ・着地などで杖を両手で斜めに抱える構え。見た目専用でゲームバランスには影響しない ---
    const float HOLD_W_HIPS  = 0.15f;           // クリップの効き(0=直立のまま 1=クリップ通り)
    const float HOLD_W_SPINE = 0.15f;
    const float HOLD_W_HEAD  = 0.20f;
    const float HOLD_W_UPLEG = 0.78f;
    const float HOLD_W_LEG   = 0.90f;
    // 腕IKの目標（胸フレーム: 原点=両肩の中点, X=右 Y=上 Z=前, 単位=肩幅≒23cm）
    const DirectX::XMFLOAT3 HOLD_R_HAND(1.30f, -0.20f, 1.15f);   // 右手首: 胸の斜め右上（肘から下→上へ杖を掴む）
    const DirectX::XMFLOAT3 HOLD_L_HAND(-0.55f, -1.45f, 1.15f);  // 左手首: 左腰の前（杖を約45°斜めに構える）
    const DirectX::XMFLOAT3 HOLD_R_POLE(0.25f, -1.00f, -0.35f);  // 右肘の向き(真下・やや後ろ → 肩から肘へ下がる)
    const DirectX::XMFLOAT3 HOLD_L_POLE(-0.75f, -0.60f, -0.30f); // 左肘の向き
    const float HOLD_STAFF_TOP_ABOVE_GRIP = 0.78f;  // 抱え構え: 右手(上側)から杖の先端(宝石)までの長さ[m]
    const float RUN_STAFF_TOP_ABOVE_GRIP  = 1.02f;  // 走り: 右手(下側)から杖の先端までの長さ[m]

    // --- 走り(右手は腰、左手は胸の前。杖を右腰から左肩の上へ、体の前を斜めに横切らせて小走りする) ---
    const float RUN_ANIM_SPEED      = 1.30f;    // 通常移動時の run クリップ再生速度(下げると足の滑りが目立つ)
    const float RUN_ANIM_SPEED_DASH = 1.75f;    // ダッシュ時
    const float RUN_W_HIPS     = 0.20f;         // クリップの効き。前傾は浅め
    const float RUN_W_SPINE    = 0.20f;
    const float RUN_W_HEAD     = 0.10f;  // 首と頭はほぼ固定して顔の横揺れを防ぐ
    const float RUN_W_SHOULDER = 0.30f;
    const float RUN_W_UPLEG    = 0.90f;  // 太もも
    const float RUN_W_LEG      = 0.70f;  // 膝(曲げすぎるとしゃがみ歩きに見える)
    const float RUN_HIPS_LIFT  = 0.05f;  // 走り中に腰を持ち上げる量。大きすぎると足が浮く
    const float RUN_LEAN       = 0.08f;   // 背骨の前傾[rad]
    const float RUN_HEAD_PITCH = -0.24f;  // 前を見るように頭を起こす[rad]
    const float RUN_FOOT_SPREAD = 0.65f;        // 体の揺れが最大になる両足の前後差[m]
    const float RUN_TWIST      = 0.04f;  // 足に合わせた上体のひねり[rad]
    const float RUN_HIP_YAW    = -0.03f;  // 腰は上体と逆へ[rad]
    const float RUN_HEAD_YAW   = -0.05f;  // ひねりを打ち消して顔を正面に保つ[rad]
    const float RUN_THIGH_BACK = 0.24f;         // 太ももを後ろへ回す[rad]。腰の前傾を抑えた分、脚が前に出るのを戻す
    const float RUN_LEG_ADDUCT = 0.05f;         // 脚を内側へ寄せる[rad]
    const float RUN_HEEL_KICK  = 0.45f;  // 後ろ足の踵を跳ね上げる膝の曲げ足し[rad]
    const DirectX::XMFLOAT3 RUN_R_HAND(1.00f, -1.30f, 0.50f);    // 右手首: 右腰の少し前(杖の下側)
    const DirectX::XMFLOAT3 RUN_L_HAND(-0.20f, -0.30f, 1.00f);   // 左手首: 胸の左前(杖の上側)。肘が約80度曲がる距離
    const DirectX::XMFLOAT3 RUN_R_POLE(0.45f, -0.30f, -1.00f);   // 右肘は後ろへ引く
    const DirectX::XMFLOAT3 RUN_L_POLE(-0.80f, -1.00f, -0.10f);  // 左肘は下・外
    const float RUN_HAND_SWAY  = 0.03f;  // 杖ごと左右に揺れる量(肩幅単位)
    const float RUN_HAND_BOB   = 0.18f;  // 上下の弾み

    const float STAFF_SHAFT_X = 0.0124f;    // 杖モデルの柄の中心軸のX(モデル空間。原点からのずれ)

    // --- 待機(髪入りモデル): 立てた杖の柄(地面から約1.0m。頭飾りの下)を右手で握る ---
    const DirectX::XMFLOAT3 IDLE_R_HAND(1.30f, -1.00f, 0.85f);      // 右手首: 腰の高さの斜め前
    const DirectX::XMFLOAT3 IDLE_R_POLE(0.10f, -1.00f, -0.60f);     // 右肘の向き(真下・後ろ)
    const DirectX::XMFLOAT3 IDLE_R_WRIST(-0.72f, -0.02f, 0.53f);    // 手首の回転補正[rad]。拳の握りを鉛直にする

    // --- ガード(杖を体の前で斜め横に構えて魔力障壁を張る)の両手IK目標 ---
    const DirectX::XMFLOAT3 GUARD_R_HAND( 0.75f,  0.25f,  1.45f);
    const DirectX::XMFLOAT3 GUARD_L_HAND(-0.75f, -0.35f,  1.45f);
    const DirectX::XMFLOAT3 GUARD_R_POLE( 0.55f, -0.70f, -0.35f);
    const DirectX::XMFLOAT3 GUARD_L_POLE(-0.55f, -0.70f, -0.35f);

    // --- 魔法詠唱(杖を体の前でやや斜め上に両手で構えて集中)の両手IK目標 ---
    const DirectX::XMFLOAT3 CAST_R_HAND( 0.35f,  0.45f,  1.50f);
    const DirectX::XMFLOAT3 CAST_L_HAND(-0.45f, -0.25f,  1.35f);
    // タイトルの投げ: 右手を頭上へ上げる(UP) → 前へ振り出す(FRONT)
    const DirectX::XMFLOAT3 THROW_R_UP(   1.10f,  1.35f,  0.25f);
    const DirectX::XMFLOAT3 THROW_R_FRONT(0.55f,  0.15f,  1.90f);
    const DirectX::XMFLOAT3 THROW_UP_POLE(0.90f, -0.40f, -0.20f);     // 上げたときの右肘の向き(外・下)
    const float THROW_STAFF_PITCH_UP    = -0.25f;   // 杖の傾き[rad]。正で先端が前
    const float THROW_STAFF_PITCH_FRONT =  1.25f;
    const int DISPLAY_THROW_FRAMES = 44;                              // 本編の投げと同じ長さ
    const DirectX::XMFLOAT3 CAST_R_POLE( 0.65f, -0.55f, -0.25f);
    const DirectX::XMFLOAT3 CAST_L_POLE(-0.65f, -0.55f, -0.25f);
}

void PlayerVisual::Init()
{
    // スキンモデルがあれば読む（実行場所が違っても探せるよう、数階層上も試す）
    // 髪の揺れ用ボーン入りの witch_girl_hair.glb を優先し(Constants::HairSway::USE_HAIR_MODEL)、無ければ従来の majo_anime01.glb
    const char* candidates[] = {
        "Assets/model/character/witch_girl_hair.glb", "../Assets/model/character/witch_girl_hair.glb", "../../Assets/model/character/witch_girl_hair.glb",
        "Assets/model/character/majo_anime01.glb", "../Assets/model/character/majo_anime01.glb", "../../Assets/model/character/majo_anime01.glb"
    };
    std::string dir;
    for (int ci = 0; ci < 6; ++ci) {
        if (ci < 3 && !Constants::HairSway::USE_HAIR_MODEL) continue;
        const char* path = candidates[ci];
        FILE* f = fopen(path, "rb");
        if (!f) continue;
        fclose(f);
        if (m_Model.Load(path)) {
            m_ModelOk = true;
            dir = std::string(path).substr(0, std::string(path).find_last_of('/') + 1);
            break;
        }
    }
    if (!m_ModelOk) return;
    m_Model.SetCustomPixelShader("player_ps.cso");

    // クリップが無い場合は既存の witch_girl.glb（同じTripoリグ）からアニメーションを足す
    if (m_Model.GetClipCount() == 0) {
        m_Model.LoadAnimations(dir + "witch_girl.glb");
    }
    if (m_Model.GetClipCount() == 0) {
        const char* animFiles[] = { "anim/Rig_Medium_General.glb", "anim/Rig_Medium_MovementBasic.glb" };
        for (const char* a : animFiles) m_Model.LoadAnimations(dir + a);
    }

    auto pick = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) { int c = m_Model.FindClip(k); if (c >= 0) return c; }
        return -1;
    };
    m_ClipIdle = pick({ "idle_a", "idle", "stand" });
    m_ClipRun  = pick({ "run", "running_a", "jog", "walk" });
    m_ClipDash = pick({ "run", "running_b", "sprint", "dash", "roll", "dodge" });
    m_ClipGrab = pick({ "interact", "pickup", "grab", "carry", "hold" });
    m_ClipSpin = pick({ "idle_b", "spin", "swing", "attack", "slash" });   // 回転中は仮に待機B（未決定）
    m_ClipHit  = pick({ "hit_b", "hit_a", "hit", "damage", "hurt" });
    m_ClipJumpStart = -1;   // Jump_Start は使わない(試し中)。戻すときは pick({ "jump_start" }) にする
    m_ClipJumpIdle  = pick({ "jump_idle", "jump" });
    m_ClipJumpLand  = pick({ "jump_land" });
    m_ClipThrow = pick({ "throw" });
    m_ClipCast  = pick({ "cast_a_spell", "cast", "spell" });
    if (m_ClipIdle < 0 && m_Model.GetClipCount() > 0) m_ClipIdle = 0;
    if (m_Model.HasHairSway() && m_Model.LoadAnimations(dir + "anim/Standing_Idle.glb")) m_ClipIdleNoStaff = m_Model.FindClip("standing_idle");   // 杖なし待機(Mixamo)
    m_ClipIdleBase = m_ClipIdle;
    if (!m_StaffVisible && m_ClipIdleNoStaff >= 0) m_ClipIdle = m_ClipIdleNoStaff;
    for (int i = 0; i < m_Model.GetClipCount(); ++i) LOG_INFO("[PlayerVisual] clip %d: %s\n", i, m_Model.GetClipName(i).c_str());
    m_Hat.Load(dir + "../WizardHat.glb", m_Model);   // 静止姿勢の頭頂を測るので再生前に読む
    m_Model.Play(m_ClipIdle, true, 0.0f);
    // マスクは witch_girl_hair.glb のUVに合わせて作ってあるので、そのモデルのときだけ使う
    if (m_Model.HasHairSway()) m_Model.SetHairMask((dir + "witch_girl_hair_mask.png").c_str());

    // 杖モデルの読み込みと右手ボーン検索
    std::string staffPath = dir + "witch_staff.glb";
    if (m_StaffModel.Load(staffPath.c_str())) {
        m_StaffOk = true;
        const char* handKeys[] = { "righthandmiddle1", "hand_r", "hand.r", "righthand", "r_hand", "rhand", "right_hand", "wrist_r", "hand" };
        for (const char* k : handKeys) {
            m_RightHandNode = m_Model.FindNode(k);
            if (m_RightHandNode >= 0) break;
        }
        const char* leftHandKeys[] = { "lefthandmiddle1", "hand_l", "hand.l", "lefthand", "l_hand", "lhand", "left_hand" };
        for (const char* k : leftHandKeys) {
            m_LeftHandNode = m_Model.FindNode(k);
            if (m_LeftHandNode >= 0) break;
        }
        const char* fistNames[4] = { "mixamorig:RightHandIndex1", "mixamorig:RightHandIndex3",
                                     "mixamorig:RightHandPinky1", "mixamorig:RightHandPinky3" };
        for (int i = 0; i < 4; ++i) m_FistNodes[i] = m_Model.FindNode(fistNames[i]);
        const char* leftFistNames[4] = { "mixamorig:LeftHandIndex1", "mixamorig:LeftHandIndex3",
                                         "mixamorig:LeftHandPinky1", "mixamorig:LeftHandPinky3" };
        for (int i = 0; i < 4; ++i) m_LeftFistNodes[i] = m_Model.FindNode(leftFistNames[i]);
        m_FootNodes[0] = m_Model.FindNode("mixamorig:LeftFoot");
        m_FootNodes[1] = m_Model.FindNode("mixamorig:RightFoot");
        LOG_INFO("[PlayerVisual] Staff loaded! RightHandNode=%d LeftHandNode=%d\n", m_RightHandNode, m_LeftHandNode);
    } else {
        LOG_INFO("[PlayerVisual] Failed to load staff: %s\n", staffPath.c_str());
    }

    // プロシージャルポーズ用ボーンの検索・キャッシュ
    const char* procNames[PB_COUNT] = {
        "mixamorig:Hips", "mixamorig:Spine", "mixamorig:Spine1", "mixamorig:Spine2", "mixamorig:Head",
        "mixamorig:LeftShoulder", "mixamorig:RightShoulder",
        "mixamorig:LeftArm", "mixamorig:LeftForeArm", "mixamorig:RightArm", "mixamorig:RightForeArm", "mixamorig:RightHand",
        "mixamorig:LeftUpLeg", "mixamorig:LeftLeg", "mixamorig:RightUpLeg", "mixamorig:RightLeg"
    };
    for (int i = 0; i < PB_COUNT; ++i) {
        m_ProcNodes[i] = m_Model.FindNode(procNames[i]);
    }
    m_LeftWristNode = m_Model.FindNode("mixamorig:LeftHand");
    m_NeckNode = m_Model.FindNode("mixamorig:Neck");
    m_Model.SetIKFrame(m_ProcNodes[PB_HIPS], m_ProcNodes[PB_L_ARM], m_ProcNodes[PB_R_ARM]);
    m_Model.SetProceduralModelYaw(XM_PI);

    // 腰の補正yawは「腰の静止回転がY軸まわり-90度」の骨の規約用。静止回転が単位のモデル(witch_girl_hair.glb)では足さない
    {
        const XMFLOAT4 hr = m_Model.GetNodeRestRotation(m_ProcNodes[PB_HIPS]);
        const bool restIsIdentity = (std::fabs(hr.x) + std::fabs(hr.y) + std::fabs(hr.z)) < 0.05f;
        m_HipsYawComp = restIsIdentity ? 0.0f : XM_PIDIV2;
        LOG_INFO("[PlayerVisual] hips rest identity=%d, yaw comp=%.2f\n", restIsIdentity ? 1 : 0, m_HipsYawComp);
    }
}

// =================================================================
// Update Frame
// =================================================================
DirectX::XMFLOAT3 PlayerVisual::GetDeformScale() const
{
    XMFLOAT3 s = m_Owner->GetScale();
    float h = 1.0f + m_Stretch;
    float w = 1.0f / sqrtf(h);   // 体積をおおむね保つ
    return XMFLOAT3(s.x * w, s.y * h, s.z * w);
}

DirectX::XMFLOAT3 PlayerVisual::GetDeformOffset() const
{
    // 足元が地面から浮かない/沈まないよう、伸縮した分だけ中心を上下にずらす
    return XMFLOAT3(0.0f, m_Owner->GetScale().y * m_Stretch * 0.5f, 0.0f);
}

void PlayerVisual::TriggerParryMotion()
{
    m_ParryTimer = 18;
    m_Stretch = 0.14f;
    m_StretchVel = 0.04f;
}

void PlayerVisual::StartDisplayGrab()
{
    m_DisplayGrab = true;
    m_DisplayThrowTimer = 0;
    m_StretchVel -= 0.10f;   // 本編の掴みと同じ潰れ
}

void PlayerVisual::PlayDisplayThrow()
{
    m_DisplayGrab = false;
    m_DisplayThrowTimer = DISPLAY_THROW_FRAMES;
    m_Stretch = -0.22f;
    m_StretchVel = 0.05f;
}

void PlayerVisual::TriggerCastFinishMotion()
{
    m_CastFinishTimer = 22;
    m_DisplayThrowTimer = 0;
    m_Stretch = 0.16f;
    m_StretchVel = 0.05f;
}

void PlayerVisual::Update()
{
    m_Hat.Update(m_Owner->GetPosition());

    // --- 伸縮演出（見た目のみ。当たり判定・威力には影響しない） ---
    {
        XMFLOAT3 pos = m_Owner->GetPosition();
        if (m_HasPrevPos) {
            float dx = pos.x - m_PrevPos.x;
            float dz = pos.z - m_PrevPos.z;
            m_MoveSpeed = sqrtf(dx * dx + dz * dz);
        }
        m_PrevPos = pos;
        m_HasPrevPos = true;
        m_DeformTime += 1.0f;

        int state = (int)m_Owner->GetState();
        int stage = m_Owner->GetCombatModule() ? m_Owner->GetCombatModule()->GetChargeStage() : 0;

        // 状態切替の瞬間: 掴み=ぐっと潰れる / 回転開始=縮む / 投げ・解除=反動で一気に伸びる
        if (m_LastState != -1 && state != m_LastState) {
            if (state == (int)PlayerState::GRABBED)       m_StretchVel -= 0.10f;
            else if (state == (int)PlayerState::SPINNING) m_StretchVel -= 0.06f;
            else if (m_LastState == (int)PlayerState::SPINNING || m_LastState == (int)PlayerState::GRABBED) {
                m_Stretch = -0.22f;      // 溜めた分だけ潰してから
                m_StretchVel = 0.05f;    // 反動で伸びる
            }
        }
        // 段階が上がるたびに弾む
        if (stage > m_LastStage && state == (int)PlayerState::SPINNING) m_StretchVel += 0.07f + 0.02f * stage;
        m_LastState = state;
        m_LastStage = stage;

        // 目標値: 呼吸 + 走りの上下動 + 回転中は遠心力で潰れ気味に小刻みに揺れる
        float speedF = (std::min)(m_MoveSpeed / 0.25f, 1.0f);
        float target = sinf(m_DeformTime * 0.06f) * 0.025f
                     + sinf(m_DeformTime * 0.45f) * 0.035f * speedF;
        if (state == (int)PlayerState::SPINNING) {
            float r = stage / 4.0f;
            target += -0.10f * r + sinf(m_DeformTime * 1.1f) * 0.02f * r;
        }

        // ばね・ダンパー（フレーム単位）
        m_StretchVel += (target - m_Stretch) * 0.20f;
        m_StretchVel *= 0.78f;
        m_Stretch += m_StretchVel;
        m_Stretch = (std::max)(-0.40f, (std::min)(0.40f, m_Stretch));
    }

    // --- スキンモデルのアニメーション: 状態に合わせてクリップを切り替える ---
    if (m_ModelOk) {
        const PlayerState st = m_Owner->GetState();
        const int stage = m_Owner->GetCombatModule() ? m_Owner->GetCombatModule()->GetChargeStage() : 0;
        int clip = -1;
        bool loop = true;
        float speed = 1.0f;
        float hold = -1.0f;
        if (m_ForcedClip >= 0) {
            clip = m_ForcedClip; loop = m_ForcedLoop;
        } else {
            // ジャンプ: 走りアニメーションをベースにプロシージャル制御で跳躍・着地を表現
            PlayerMovement* mv = m_Owner->GetMovementModule();
            const bool airborne = mv && mv->IsJumping();
            if (airborne && !m_WasAirborne) {
                m_JumpIntro = false;
                m_LandTimer = 0;
                m_StretchVel += 0.08f;   // 離陸時の縦伸び
            }
            if (!airborne && m_WasAirborne) {
                m_LandTimer = 14;        // 着地沈み込み（約0.23秒）
                m_Stretch = -0.07f;      // 着地スカッシュ＆バウンド(強すぎると着地でがくつく)
                m_StretchVel = 0.03f;
            }
            m_WasAirborne = airborne;

            // 掴み・回転をやめた瞬間は、タイトルと同じ投げのモーションを出す
            const bool wasHolding = m_PrevPlayerState == (int)PlayerState::SPINNING || m_PrevPlayerState == (int)PlayerState::GRABBED;
            if (wasHolding && st == PlayerState::IDLE) m_DisplayThrowTimer = DISPLAY_THROW_FRAMES;
            m_PrevPlayerState = (int)st;
            if (m_DisplayThrowTimer > 0) m_DisplayThrowTimer--;
            // 掴み直し・詠唱・ガード・被弾では投げの残りを打ち切る
            const bool hurt = m_Owner->GetDamageTimer() > 0 && !m_Owner->IsDisplayFrozen();
            if (st != PlayerState::IDLE || m_Owner->IsGuardActive() || hurt) m_DisplayThrowTimer = 0;
            if (m_LandTimer > 0) m_LandTimer--;
            if (m_ParryTimer > 0) m_ParryTimer--;
            if (m_CastFinishTimer > 0) m_CastFinishTimer--;
            if (m_CastBeatTimer > 0) m_CastBeatTimer--;

            if (st == PlayerState::CASTING) {
                m_CastAnimTime += 1.0f / 60.0f;
                int combo = CastingSystem::GetSuccessCombo();
                if (combo > m_LastCastCombo) {
                    m_CastBeatTimer = 12;
                    m_CastBeatDir = -m_CastBeatDir;
                    m_StretchVel += 0.05f;
                    m_LastCastCombo = combo;
                }
            } else {
                m_LastCastCombo = 0;
                m_CastAnimTime = 0.0f;
            }

            const bool guarding = m_Owner->IsGuardActive() && st == PlayerState::IDLE;
            if (guarding && !m_WasGuarding) m_StretchVel -= 0.07f;
            m_WasGuarding = guarding;

            if (m_Owner->GetDamageTimer() > 0 && !m_Owner->IsDisplayFrozen()) { clip = m_ClipHit; loop = false; }
            else if (st == PlayerState::CASTING || m_CastFinishTimer > 0) { clip = m_ClipIdle; loop = true; }
            else if (guarding || m_ParryTimer > 0) { clip = m_ClipIdle; loop = true; }
            else if (airborne && m_ClipJumpIdle >= 0) {
                clip = m_ClipJumpIdle; loop = true;
            }
            else if (airborne && m_ClipRun >= 0) {
                clip = m_ClipRun; loop = true; speed = 0.30f;   // 走りクリップを低速で流し、脚・体幹はプロシージャルで上書き
            }
            else if (m_Owner->IsDashing())        { clip = (m_ClipDash >= 0) ? m_ClipDash : m_ClipRun; speed = RUN_ANIM_SPEED_DASH; }
            else if (m_MoveSpeed > MODEL_MOVE_THRESHOLD) {
                clip = m_ClipRun;
                // 動き始め・止まりかけは速度に合わせてゆったり再生し、加速とともに通常テンポへ
                const float moveRatio = (std::max)(0.0f, (std::min)(1.0f, m_MoveSpeed / 0.10f));
                speed = 0.65f + (RUN_ANIM_SPEED - 0.65f) * moveRatio;
            }
        }
        if (clip < 0) clip = m_ClipIdle;
        float startTime = 0.0f, fade = (clip == m_ClipIdle || clip == m_ClipRun) ? 0.30f : 0.22f;   // 立ち⇔走りはゆったりつなぐ
        if ((m_Owner->IsGuardActive() && st == PlayerState::IDLE) || m_ParryTimer > 0) fade = 0.10f;
        else if (st == PlayerState::CASTING || m_CastFinishTimer > 0) fade = 0.12f;
        else if (m_Owner->GetMovementModule() && m_Owner->GetMovementModule()->IsJumping()) fade = 0.12f;
        m_Model.SetHoldTime(hold);
        m_Model.Play(clip, loop, fade, speed, startTime);
        m_IdleTrim += (((clip == m_ClipIdle) ? 1.0f : 0.0f) - m_IdleTrim) * 0.12f;
        // 移動で付いた体の傾きは移動側のばねだと戻るのに数秒かかるので、立ち止まったら見た目だけ早く起こす
        const bool standing = st == PlayerState::IDLE && m_ForcedClip < 0 && m_MoveSpeed <= MODEL_MOVE_THRESHOLD && !m_Owner->IsDashing()
                              && !(m_Owner->GetMovementModule() && m_Owner->GetMovementModule()->IsJumping());
        m_TiltScale += ((standing ? 0.0f : 1.0f) - m_TiltScale) * 0.15f;

        // クリップが無いモデル（witch_girl.glb 等）はプロシージャルにポーズ・アニメを付ける
        if (m_Model.GetClipCount() == 0) {
            m_ProcAnimTime += 1.0f / 60.0f;
            XMFLOAT3 targetRot[PB_COUNT] = {};
            XMFLOAT3 targetHips(0.0f, 0.0f, 0.0f);

            PlayerMovement* mv = m_Owner->GetMovementModule();
            const bool airborne = mv && mv->IsJumping();
            const bool moving = (m_MoveSpeed > MODEL_MOVE_THRESHOLD) || m_Owner->IsDashing();

            if (st == PlayerState::CASTING) {
                // 詠唱ポーズ: 胸を張り左へひねり、右腕で杖を高く斜め前上方へ掲げる
                float pulse = sinf(m_ProcAnimTime * 6.0f);
                targetRot[PB_SPINE]     = XMFLOAT3(-0.06f, -0.20f, 0.0f);
                targetRot[PB_SPINE1]    = XMFLOAT3(-0.05f, -0.12f, 0.0f);
                targetRot[PB_SPINE2]    = XMFLOAT3(-0.04f, -0.08f, 0.0f);
                targetRot[PB_HEAD]      = XMFLOAT3(-0.05f,  0.20f, 0.0f);
                targetRot[PB_R_ARM]     = XMFLOAT3(-1.35f + pulse * 0.04f, -0.15f,  0.35f);
                targetRot[PB_R_FOREARM] = XMFLOAT3(-0.35f,  0.0f,   0.0f);
                targetRot[PB_R_HAND]    = XMFLOAT3(-0.15f,  0.0f,   0.0f);
                targetRot[PB_L_ARM]     = XMFLOAT3( 0.15f,  0.15f,  0.25f);
                targetRot[PB_L_FOREARM] = XMFLOAT3(-0.40f,  0.0f,   0.0f);
                targetRot[PB_L_UPLEG]   = XMFLOAT3(-0.10f,  0.0f,   0.04f);
                targetRot[PB_L_LEG]     = XMFLOAT3( 0.15f,  0.0f,   0.0f);
                targetRot[PB_R_UPLEG]   = XMFLOAT3( 0.12f,  0.0f,  -0.04f);
                targetRot[PB_R_LEG]     = XMFLOAT3( 0.10f,  0.0f,   0.0f);
                targetHips.y = pulse * 0.012f;
            }
            else if (st == PlayerState::SPINNING || st == PlayerState::GRABBED) {
                // 回転・掴みポーズ: 前傾＋杖を前に構える
                targetRot[PB_SPINE]     = XMFLOAT3( 0.22f, -0.20f, 0.0f);
                targetRot[PB_SPINE1]    = XMFLOAT3( 0.12f, -0.15f, 0.0f);
                targetRot[PB_HEAD]      = XMFLOAT3(-0.20f,  0.20f, 0.0f);
                targetRot[PB_R_ARM]     = XMFLOAT3(-0.55f,  0.25f, -0.40f);
                targetRot[PB_R_FOREARM] = XMFLOAT3(-0.75f, -0.15f,  0.0f);
                targetRot[PB_L_ARM]     = XMFLOAT3( 0.20f,  0.0f,   0.35f);
                targetRot[PB_L_FOREARM] = XMFLOAT3(-0.55f,  0.0f,   0.0f);
                targetRot[PB_L_UPLEG]   = XMFLOAT3(-0.25f,  0.0f,   0.06f);
                targetRot[PB_L_LEG]     = XMFLOAT3( 0.35f,  0.0f,   0.0f);
                targetRot[PB_R_UPLEG]   = XMFLOAT3( 0.20f,  0.0f,  -0.06f);
                targetRot[PB_R_LEG]     = XMFLOAT3( 0.25f,  0.0f,   0.0f);
                targetHips.y = -0.04f;
            }
            else if (airborne) {
                // ジャンプポーズ: 両膝を軽く曲げ、両腕を広げて杖を掲げる
                targetRot[PB_SPINE]     = XMFLOAT3( 0.10f, 0.0f, 0.0f);
                targetRot[PB_R_ARM]     = XMFLOAT3(-0.55f, 0.0f, -0.25f);
                targetRot[PB_R_FOREARM] = XMFLOAT3(-0.45f, 0.0f,  0.0f);
                targetRot[PB_L_ARM]     = XMFLOAT3(-0.25f, 0.0f,  0.25f);
                targetRot[PB_L_FOREARM] = XMFLOAT3(-0.40f, 0.0f,  0.0f);
                targetRot[PB_L_UPLEG]   = XMFLOAT3(-0.35f, 0.0f,  0.04f);
                targetRot[PB_L_LEG]     = XMFLOAT3( 0.65f, 0.0f,  0.0f);
                targetRot[PB_R_UPLEG]   = XMFLOAT3(-0.15f, 0.0f, -0.04f);
                targetRot[PB_R_LEG]     = XMFLOAT3( 0.45f, 0.0f,  0.0f);
            }
            else if (moving) {
                // 走り・ダッシュ: 進行方向(+Z)へ前傾し、脚と腕を前後に振る
                float freq = m_Owner->IsDashing() ? 14.0f : 10.5f;
                float ph = m_ProcAnimTime * freq;
                float s = sinf(ph);
                float c = cosf(ph);
                float legAmp = m_Owner->IsDashing() ? 0.40f : 0.32f;
                targetRot[PB_SPINE]     = XMFLOAT3(m_Owner->IsDashing() ? 0.24f : 0.15f, s * 0.06f, 0.0f);
                targetRot[PB_SPINE2]    = XMFLOAT3(0.05f, -s * 0.06f, 0.0f);
                targetRot[PB_HEAD]      = XMFLOAT3(-0.10f, 0.0f, 0.0f);
                targetRot[PB_L_ARM]     = XMFLOAT3( s * 0.55f, 0.0f,  0.55f);
                targetRot[PB_L_FOREARM] = XMFLOAT3(-0.55f,     0.0f,  0.0f);
                targetRot[PB_R_ARM]     = XMFLOAT3(-0.25f - s * 0.15f, 0.0f, -0.45f);
                targetRot[PB_R_FOREARM] = XMFLOAT3(-0.70f,    -0.15f, 0.0f);
                targetRot[PB_L_UPLEG]   = XMFLOAT3(-s * legAmp, 0.0f,  0.02f);
                targetRot[PB_L_LEG]     = XMFLOAT3((std::max)(0.05f,  c * 0.50f + 0.25f), 0.0f, 0.0f);
                targetRot[PB_R_UPLEG]   = XMFLOAT3( s * legAmp, 0.0f, -0.02f);
                targetRot[PB_R_LEG]     = XMFLOAT3((std::max)(0.05f, -c * 0.50f + 0.25f), 0.0f, 0.0f);
                targetHips.y = fabsf(c) * 0.025f - 0.015f;
            }
            else {
                // 待機ポーズ: Aポーズを解消し腕を下ろして杖を前に構え、呼吸で揺れる
                float breath = sinf(m_ProcAnimTime * 2.2f);
                targetRot[PB_SPINE1]    = XMFLOAT3(breath * 0.02f, 0.0f, 0.0f);
                targetRot[PB_SPINE2]    = XMFLOAT3(breath * 0.02f, 0.0f, 0.0f);
                targetRot[PB_L_ARM]     = XMFLOAT3( 0.05f,  0.0f,  0.55f);
                targetRot[PB_L_FOREARM] = XMFLOAT3(-0.25f,  0.0f,  0.10f);
                targetRot[PB_R_ARM]     = XMFLOAT3(-0.20f + breath * 0.02f, 0.0f, -0.50f);
                targetRot[PB_R_FOREARM] = XMFLOAT3(-0.60f, -0.20f, 0.0f);
                targetRot[PB_L_UPLEG]   = XMFLOAT3(0.0f,   0.0f,  0.02f);
                targetRot[PB_R_UPLEG]   = XMFLOAT3(0.0f,   0.0f, -0.02f);
                targetHips.y = breath * 0.008f;
            }

            const float blend = 0.18f;
            for (int i = 0; i < PB_COUNT; ++i) {
                m_ProcCurRot[i].x += (targetRot[i].x - m_ProcCurRot[i].x) * blend;
                m_ProcCurRot[i].y += (targetRot[i].y - m_ProcCurRot[i].y) * blend;
                m_ProcCurRot[i].z += (targetRot[i].z - m_ProcCurRot[i].z) * blend;
                m_Model.SetNodeRotationOffset(m_ProcNodes[i], m_ProcCurRot[i]);
            }
            m_ProcCurHipsOffset.x += (targetHips.x - m_ProcCurHipsOffset.x) * blend;
            m_ProcCurHipsOffset.y += (targetHips.y - m_ProcCurHipsOffset.y) * blend;
            m_ProcCurHipsOffset.z += (targetHips.z - m_ProcCurHipsOffset.z) * blend;
            m_Model.SetNodeTranslationOffset(m_ProcNodes[PB_HIPS], m_ProcCurHipsOffset);
        } else {
            // クリップあり時: 待機中のみ右腕を外へ伸ばし、走行・ジャンプ・着地・ガードは両手IKで杖を構えつつプロシージャルに躍動感を出す
            XMFLOAT3 targetRot[PB_COUNT] = {};
            XMFLOAT3 targetHips(0.0f, 0.0f, 0.0f);
            bool idleGrip = false;
            PlayerMovement* mv = m_Owner->GetMovementModule();
            const bool airborne = mv && mv->IsJumping();
            const float vy = mv ? mv->GetVelocityY() : 0.0f;
            const bool guarding = m_Owner->IsGuardActive() && st == PlayerState::IDLE;
            const bool parrying = m_ParryTimer > 0;
            const bool casting = (st == PlayerState::CASTING);
            const bool castFinishing = (m_CastFinishTimer > 0 && st == PlayerState::IDLE);
            const bool isRunning = !airborne && !guarding && !parrying && !casting && !castFinishing && st == PlayerState::IDLE && (m_MoveSpeed > MODEL_MOVE_THRESHOLD || m_Owner->IsDashing());
            // 掴み・投げ(タイトルと本編で共通。モデルに専用クリップが無いので姿勢を作る)
            const bool grabbing = m_DisplayGrab || st == PlayerState::GRABBED || st == PlayerState::SPINNING;
            const bool displayAct = grabbing || m_DisplayThrowTimer > 0;
            if (grabbing) m_DisplayThrowK = 0.0f;   // 0=右手を上げる 1=前へ振り出す
            if (m_DisplayThrowTimer > 0) {
                const float t = (std::min)(1.0f, (float)(DISPLAY_THROW_FRAMES - m_DisplayThrowTimer) / 8.0f);
                m_DisplayThrowK = t * t * (3.0f - 2.0f * t);
            }
            m_DisplayArmW += ((displayAct ? 1.0f : 0.0f) - m_DisplayArmW) * 0.22f;
            const bool holdStaffRun = !displayAct && (casting || castFinishing || ((st == PlayerState::IDLE) && (guarding || parrying || airborne || m_LandTimer > 0 || isRunning)));
            const float step = (1.0f / 60.0f) / ((guarding || parrying) ? 0.10f : ((casting || castFinishing) ? 0.12f : (holdStaffRun ? 0.20f : 0.28f)));
            // 走りの右手提げと両手構えの切替。待機から入るときは即座に決め、待機へ戻る間は直前の持ち方を保つ
            if (holdStaffRun) {
                const float carryTarget = isRunning ? 1.0f : 0.0f;
                m_RunCarry = (m_StaffRunT <= 0.0f) ? carryTarget : m_RunCarry + (carryTarget - m_RunCarry) * 0.18f;
            }
            const float carry = m_RunCarry;
            m_StaffRunT = holdStaffRun ? (std::min)(1.0f, m_StaffRunT + step) : (std::max)(0.0f, m_StaffRunT - step);
            m_StaffRunBlend = m_StaffRunT * m_StaffRunT * (3.0f - 2.0f * m_StaffRunT); // SmoothStepで持ち替えを優雅に
            const float rb = m_StaffRunBlend;

            float up = 0.0f;
            float down = 0.0f;
            float landCurve = 0.0f;
            float thrust = 0.0f;
            float castSway = 0.0f;
            float castBob = 0.0f;
            float castBeat = 0.0f;
            float castFin = 0.0f;

            if (displayAct) {
                // 右腕と胴だけを動かす(脚は再生中のクリップのまま)。腕は下のIK
                idleGrip = true;
                const float twist = -0.18f + 0.40f * m_DisplayThrowK;
                targetRot[PB_R_HAND] = IDLE_R_WRIST;
                targetRot[PB_L_ARM]  = XMFLOAT3(0.0f, 0.0f, -0.25f);
                targetRot[PB_SPINE]  = XMFLOAT3(-0.06f + 0.20f * m_DisplayThrowK, twist, 0.0f);
                targetRot[PB_HEAD]   = XMFLOAT3(0.0f, -0.6f * twist, 0.0f);
            } else if (casting) {
                castSway = sinf(m_CastAnimTime * 4.5f);
                castBob  = sinf(m_CastAnimTime * 9.0f);
                castBeat = (m_CastBeatTimer > 0) ? sinf(((float)m_CastBeatTimer / 12.0f) * XM_PI) : 0.0f;
                targetRot[PB_SPINE]   = XMFLOAT3( 0.08f + 0.03f * castBob, 0.08f * castSway + 0.12f * castBeat * m_CastBeatDir, 0.0f);
                targetRot[PB_SPINE1]  = XMFLOAT3( 0.04f, 0.05f * castSway, 0.0f);
                targetRot[PB_HEAD]    = XMFLOAT3(-0.08f, -0.06f * castSway, 0.0f);
                targetRot[PB_L_UPLEG] = XMFLOAT3(-0.22f,  0.0f,  0.05f);
                targetRot[PB_L_LEG]   = XMFLOAT3( 0.36f,  0.0f,  0.0f);
                targetRot[PB_R_UPLEG] = XMFLOAT3( 0.14f,  0.0f, -0.05f);
                targetRot[PB_R_LEG]   = XMFLOAT3( 0.28f,  0.0f,  0.0f);
                targetHips.y = -0.07f + 0.015f * castBob + 0.03f * castBeat;
            } else if (castFinishing) {
                castFin = sinf(((float)m_CastFinishTimer / 22.0f) * XM_PI);
                targetRot[PB_SPINE]   = XMFLOAT3( 0.24f * castFin, 0.22f * castFin, 0.0f);
                targetRot[PB_SPINE1]  = XMFLOAT3( 0.08f * castFin, 0.10f * castFin, 0.0f);
                targetRot[PB_HEAD]    = XMFLOAT3(-0.16f * castFin, -0.18f * castFin, 0.0f);
                targetRot[PB_L_UPLEG] = XMFLOAT3(-0.42f * castFin, 0.0f,  0.05f);
                targetRot[PB_L_LEG]   = XMFLOAT3( 0.55f * castFin, 0.0f,  0.0f);
                targetRot[PB_R_UPLEG] = XMFLOAT3( 0.26f * castFin, 0.0f, -0.05f);
                targetRot[PB_R_LEG]   = XMFLOAT3( 0.30f * castFin, 0.0f,  0.0f);
                targetHips.y = -0.10f * castFin;
            } else if ((guarding || parrying) && st == PlayerState::IDLE) {
                targetRot[PB_SPINE]   = XMFLOAT3( 0.14f, -0.22f,  0.0f);
                targetRot[PB_SPINE1]  = XMFLOAT3( 0.06f, -0.10f,  0.0f);
                targetRot[PB_HEAD]    = XMFLOAT3(-0.14f,  0.28f,  0.0f);
                targetRot[PB_L_UPLEG] = XMFLOAT3(-0.28f,  0.0f,   0.06f);
                targetRot[PB_L_LEG]   = XMFLOAT3( 0.42f,  0.0f,   0.0f);
                targetRot[PB_R_UPLEG] = XMFLOAT3( 0.18f,  0.0f,  -0.06f);
                targetRot[PB_R_LEG]   = XMFLOAT3( 0.32f,  0.0f,   0.0f);
                targetHips.y = -0.09f;
                if (parrying) {
                    thrust = sinf(((float)m_ParryTimer / 18.0f) * XM_PI);
                    targetRot[PB_SPINE].x += 0.10f * thrust;
                    targetRot[PB_SPINE].y += 0.30f * thrust;
                }
            } else if (airborne && st == PlayerState::IDLE) {
                const float jumpT = (std::max)(-1.0f, (std::min)(1.0f, vy / 0.22f));
                up = (std::max)(0.0f, jumpT);
                down = (std::max)(0.0f, -jumpT);
                const float apex = 1.0f - fabsf(jumpT);

                // 上半身・頭は前後に振らない(上昇で反り→下降で前のめりになると、うなずいて見える)
                targetRot[PB_SPINE]   = XMFLOAT3(0.0f, 0.0f, 0.0f);
                targetRot[PB_HEAD]    = XMFLOAT3(0.0f, 0.0f, 0.0f);
                targetRot[PB_L_UPLEG] = XMFLOAT3(-0.55f * up - 0.25f * apex - 0.20f * down, 0.0f,  0.03f);
                targetRot[PB_L_LEG]   = XMFLOAT3( 0.85f * up + 0.50f * apex + 0.20f * down, 0.0f,  0.0f);
                targetRot[PB_R_UPLEG] = XMFLOAT3( 0.25f * up - 0.10f * apex - 0.12f * down, 0.0f, -0.03f);
                targetRot[PB_R_LEG]   = XMFLOAT3( 0.45f * up + 0.35f * apex + 0.18f * down, 0.0f,  0.0f);
            } else if (!airborne && m_LandTimer > 0 && st == PlayerState::IDLE) {
                const float landRatio = (float)m_LandTimer / 14.0f;
                landCurve = sinf(landRatio * XM_PI);
                targetRot[PB_L_UPLEG].x += -0.35f * landCurve;
                targetRot[PB_L_LEG].x   +=  0.65f * landCurve;
                targetRot[PB_R_UPLEG].x += -0.35f * landCurve;
                targetRot[PB_R_LEG].x   +=  0.65f * landCurve;
                targetHips.y = -0.14f * landCurve;
            } else if (clip == m_ClipIdle && st == PlayerState::IDLE) {
                if (m_Model.HasHairSway()) {
                    if (m_StaffVisible) {
                        idleGrip = true;                // 右腕は下のIKで柄を握る
                        targetRot[PB_R_HAND] = IDLE_R_WRIST;
                    }
                } else {
                    targetRot[PB_R_ARM]     = XMFLOAT3(-0.22f, 0.0f,  0.38f);
                    targetRot[PB_R_FOREARM] = XMFLOAT3(-0.45f, 0.0f, -0.25f);
                }
                if (m_StaffVisible) targetRot[PB_L_ARM] = XMFLOAT3( 0.0f,  0.0f, -0.25f);   // 杖なし(待機クリップのまま)では補正しない
            } else if (isRunning) {
                targetRot[PB_SPINE] = XMFLOAT3( RUN_LEAN, 0.0f, 0.0f);
                targetRot[PB_HEAD]  = XMFLOAT3( RUN_HEAD_PITCH, 0.0f, 0.0f);
            }
            if (isRunning) {                                      // 着地中の走り出しでも内股を保つ
                targetRot[PB_L_UPLEG].x += RUN_THIGH_BACK;
                targetRot[PB_R_UPLEG].x += RUN_THIGH_BACK;
                targetRot[PB_L_UPLEG].z += RUN_LEG_ADDUCT;
                targetRot[PB_R_UPLEG].z -= RUN_LEG_ADDUCT;
                targetHips.y += RUN_HIPS_LIFT;
            }

            // クリップの効き具合（走行時は歩幅・上半身の揺れを上品に抑え、空中・ガード時は脚をプロシージャルポーズへ譲る）
            auto lerpW = [&](float holdW, float runW) { return 1.0f + (holdW + (runW - holdW) * carry - 1.0f) * rb; };
            const bool overrideLegs = casting ||castFinishing || ((guarding || parrying || airborne) && st == PlayerState::IDLE);
            // 着地後はクリップの効きを一気に戻さず、着地タイマーに合わせて徐々に戻す(戻る瞬間のがくつき防止)
            float legOv = overrideLegs ? 1.0f : 0.0f;
            if (!overrideLegs && m_LandTimer > 0 && st == PlayerState::IDLE) legOv = (float)m_LandTimer / 14.0f;
            const float upLegHoldW = HOLD_W_UPLEG * (1.0f - 0.80f * legOv);
            const float legHoldW   = HOLD_W_LEG   * (1.0f - 0.80f * legOv);
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_HIPS],       lerpW(HOLD_W_HIPS,  RUN_W_HIPS));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_SPINE],      lerpW(HOLD_W_SPINE, RUN_W_SPINE));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_SPINE1],     lerpW(HOLD_W_SPINE, RUN_W_SPINE));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_SPINE2],     lerpW(HOLD_W_SPINE, RUN_W_SPINE));
            // 空中・着地中はジャンプクリップの首/頭の動き(うなずき)を使わない
            const bool noHeadClip = (airborne || m_LandTimer > 0) && st == PlayerState::IDLE;
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_HEAD],       noHeadClip ? 0.0f : lerpW(HOLD_W_HEAD,  RUN_W_HEAD));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_L_SHOULDER], lerpW(0.25f, RUN_W_SHOULDER));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_SHOULDER], lerpW(0.25f, RUN_W_SHOULDER));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_L_ARM],      lerpW(0.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_L_FOREARM],  lerpW(0.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_ARM],      lerpW(0.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_FOREARM],  lerpW(0.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_HAND],     lerpW(1.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_L_UPLEG],    lerpW(upLegHoldW, RUN_W_UPLEG));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_UPLEG],    lerpW(upLegHoldW, RUN_W_UPLEG));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_L_LEG],      lerpW(legHoldW,   RUN_W_LEG));
            m_Model.SetNodeClipWeight(m_ProcNodes[PB_R_LEG],      lerpW(legHoldW,   RUN_W_LEG));

            m_Model.SetNodeClipWeight(m_LeftWristNode,            lerpW(1.0f, 0.0f));
            m_Model.SetNodeClipWeight(m_NeckNode,                 noHeadClip ? 0.0f : lerpW(1.0f, 0.0f));   // 走りクリップの首は左右に大きく振れる

            // 脚の前後差から走りの位相を取る(右足が前=+1)
            float swingTarget = 0.0f;
            if (isRunning && m_FootNodes[0] >= 0 && m_FootNodes[1] >= 0) {
                const XMMATRIX world = ComputeModelWorld();
                const XMVECTOR d = XMVectorSubtract((m_Model.GetNodeMatrix(m_FootNodes[1]) * world).r[3],
                                                    (m_Model.GetNodeMatrix(m_FootNodes[0]) * world).r[3]);
                const float yaw = m_Owner->GetRotation().y;
                const float ahead = XMVectorGetX(d) * sinf(yaw) + XMVectorGetZ(d) * cosf(yaw);
                swingTarget = (std::max)(-1.0f, (std::min)(1.0f, ahead / RUN_FOOT_SPREAD));
            }
            m_ArmSwing += (swingTarget - m_ArmSwing) * 0.35f;

            // 走行・ジャンプ・ガード・詠唱時の両腕2ボーンIK
            XMFLOAT3 rHand = HOLD_R_HAND;
            XMFLOAT3 lHand = HOLD_L_HAND;
            XMFLOAT3 rPole = HOLD_R_POLE;
            XMFLOAT3 lPole = HOLD_L_POLE;
            if (casting || castFinishing) {
                rHand = CAST_R_HAND;
                lHand = CAST_L_HAND;
                rPole = CAST_R_POLE;
                lPole = CAST_L_POLE;
                if (casting) {
                    const float beatX = 0.14f * castBeat * (float)m_CastBeatDir;
                    const float beatY = 0.12f * castBeat;
                    rHand.x += 0.08f * castSway + beatX;
                    rHand.y += 0.06f * castBob + beatY;
                    lHand.x += 0.05f * castSway + beatX * 0.6f;
                    lHand.y += 0.04f * castBob + beatY * 0.6f;
                } else {
                    rHand.z += 0.85f * castFin;
                    rHand.y += 0.15f * castFin;
                    lHand.z += 0.70f * castFin;
                    lHand.y += 0.05f * castFin;
                }
            } else if (guarding || parrying) {
                rHand = GUARD_R_HAND;
                lHand = GUARD_L_HAND;
                rPole = GUARD_R_POLE;
                lPole = GUARD_L_POLE;
                rHand.z += 0.65f * thrust;
                rHand.y += 0.20f * thrust;
                lHand.z += 0.65f * thrust;
                lHand.y += 0.10f * thrust;
            } else {
                const float handOffsetY = 0.18f * up + 0.10f * down - 0.14f * landCurve;
                rHand.y += handOffsetY;
                lHand.y += handOffsetY;
                // 走りの両手抱えへ。足に合わせて両手(と杖)がまとめて左右に揺れる
                const XMVECTOR sway = XMVectorSet(RUN_HAND_SWAY * m_ArmSwing, RUN_HAND_BOB * (fabsf(m_ArmSwing) - 0.5f), 0.0f, 0.0f);
                auto toRun = [&](XMFLOAT3& v, const XMFLOAT3& base, FXMVECTOR move) {
                    XMStoreFloat3(&v, XMVectorLerp(XMLoadFloat3(&v), XMVectorAdd(XMLoadFloat3(&base), move), carry));
                };
                toRun(rHand, RUN_R_HAND, sway);
                toRun(lHand, RUN_L_HAND, sway);
                toRun(rPole, RUN_R_POLE, XMVectorZero());
                toRun(lPole, RUN_L_POLE, XMVectorZero());
            }
            // 右腕は待機の握りと走り等の構えを rb で受け渡す
            m_IdleGrip += ((idleGrip ? 1.0f : 0.0f) - m_IdleGrip) * 0.12f;
            const float rWeight = rb + (1.0f - rb) * m_IdleGrip;
            const float runRate = (rWeight > 0.001f) ? rb / rWeight : 1.0f;
            XMStoreFloat3(&rHand, XMVectorLerp(XMLoadFloat3(&IDLE_R_HAND), XMLoadFloat3(&rHand), runRate));
            XMStoreFloat3(&rPole, XMVectorLerp(XMLoadFloat3(&IDLE_R_POLE), XMLoadFloat3(&rPole), runRate));
            if (m_DisplayArmW > 0.001f) {
                const XMVECTOR hand = XMVectorLerp(XMLoadFloat3(&THROW_R_UP), XMLoadFloat3(&THROW_R_FRONT), m_DisplayThrowK);
                const XMVECTOR pole = XMVectorLerp(XMLoadFloat3(&THROW_UP_POLE), XMLoadFloat3(&CAST_R_POLE), m_DisplayThrowK);
                XMStoreFloat3(&rHand, XMVectorLerp(XMLoadFloat3(&rHand), hand, m_DisplayArmW));
                XMStoreFloat3(&rPole, XMVectorLerp(XMLoadFloat3(&rPole), pole, m_DisplayArmW));
            }
            m_Model.SetArmIK(0, m_ProcNodes[PB_R_ARM], m_ProcNodes[PB_R_FOREARM], m_ProcNodes[PB_R_HAND],
                             rHand, rPole, rWeight);
            m_Model.SetArmIK(1, m_ProcNodes[PB_L_ARM], m_ProcNodes[PB_L_FOREARM], m_LeftWristNode,
                             lHand, lPole, rb);
            // 走りでは両拳の指の並びを杖の軸に沿わせる(持ち替え途中は両手が交差するので効かせない)
            m_Model.SetGripAlign(m_FistNodes, m_LeftFistNodes, (std::max)(0.0f, (carry - 0.6f) / 0.4f) * rb);

            const float blend = (displayAct || guarding || parrying || casting || castFinishing) ? 0.26f : ((airborne || m_LandTimer > 0) ? 0.22f : 0.10f);
            for (int i = 0; i < PB_COUNT; ++i) {
                m_ProcCurRot[i].x += (targetRot[i].x - m_ProcCurRot[i].x) * blend;
                m_ProcCurRot[i].y += (targetRot[i].y - m_ProcCurRot[i].y) * blend;
                m_ProcCurRot[i].z += (targetRot[i].z - m_ProcCurRot[i].z) * blend;
                XMFLOAT3 rotOut = m_ProcCurRot[i];
                // 足に合わせて周期的に動く分は、なまらせずにそのまま足す
                const float gait = m_ArmSwing * carry * rb;
                if (i == PB_HIPS)  rotOut.y += RUN_HIP_YAW * gait;
                if (i == PB_SPINE) rotOut.y += RUN_TWIST * gait;
                if (i == PB_HEAD)  rotOut.y += RUN_HEAD_YAW * gait;
                if (i == PB_L_LEG) rotOut.x += RUN_HEEL_KICK * (std::max)(0.0f,  gait);
                if (i == PB_R_LEG) rotOut.x += RUN_HEEL_KICK * (std::max)(0.0f, -gait);
                if (i == PB_HIPS) rotOut.y += m_HipsYawComp * (1.0f - (HOLD_W_HIPS + (RUN_W_HIPS - HOLD_W_HIPS) * carry)) * rb;
                m_Model.SetNodeRotationOffset(m_ProcNodes[i], rotOut);
            }
            m_ProcCurHipsOffset.x += (targetHips.x - m_ProcCurHipsOffset.x) * blend;
            m_ProcCurHipsOffset.y += (targetHips.y - m_ProcCurHipsOffset.y) * blend;
            m_ProcCurHipsOffset.z += (targetHips.z - m_ProcCurHipsOffset.z) * blend;
            m_Model.SetNodeTranslationOffset(m_ProcNodes[PB_HIPS], m_ProcCurHipsOffset);
        }

        m_Model.SetHairWorld(ComputeModelWorld());   // 髪の揺れ(体の加速度を求めるため)
        m_Model.Update(1.0f / 60.0f);
    }

    // Update lightning effects timers
    auto& effects = m_Owner->GetLightningEffects();
    for (auto it = effects.begin(); it != effects.end(); ) {
        it->Timer--;
        if (it->Timer <= 0) {
            it = effects.erase(it);
        } else {
            it++;
        }
    }
}

// =================================================================
// Draw Elements
// =================================================================
// チャージ段階ごとの発光色（0=通常スピンのゴールド）
static XMFLOAT3 ChargeStageColor(int stage)
{
    return AuraEffect::StageColor(stage);
}

void PlayerVisual::Draw()
{
    if (Renderer::IsShadowMode() || Renderer::IsOutlineMode()) return;

    // Draw dash ghosts
    if (m_Owner->GetMovementModule()) {
        const auto& ghosts = m_Owner->GetMovementModule()->GetDashGhosts();
        if (!ghosts.empty()) {
            Renderer::SetupCubeDraw();

            bool drewModelGhost = false;
            for (const auto& ghost : ghosts) {
                if (m_ModelOk && ghost.HasModel) {
                    // スキンモデルの残像: 回避した瞬間の姿勢を、青い発光の半透明で描く
                    m_Model.DrawGhost(XMLoadFloat4x4(&ghost.ModelWorld), ghost.Bones,
                                      XMFLOAT3(0.0f, 0.6f * ghost.Alpha, 1.5f * ghost.Alpha), ghost.Alpha * 0.7f);
                    drewModelGhost = true;
                    continue;
                }
                XMMATRIX world = XMMatrixScaling(ghost.Scale.x, ghost.Scale.y, ghost.Scale.z) * 
                                 XMMatrixRotationRollPitchYaw(ghost.Rotation.x, ghost.Rotation.y, ghost.Rotation.z) * 
                                 XMMatrixTranslation(ghost.Position.x, ghost.Position.y, ghost.Position.z);
                Renderer::SetWorldMatrix(world);

                MATERIAL ghostMat;
                ZeroMemory(&ghostMat, sizeof(ghostMat));
                ghostMat.Diffuse        = XMFLOAT4(0.0f, 0.5f, 1.0f, ghost.Alpha);
                ghostMat.Ambient        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
                ghostMat.Specular       = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
                ghostMat.Emission       = XMFLOAT4(0.0f, 0.6f * ghost.Alpha, 1.5f * ghost.Alpha, 1.0f);
                ghostMat.Shininess      = 0.0f;
                ghostMat.TextureEnable  = FALSE;
                ghostMat.RimPower       = 0.0f;
                Renderer::SetMaterial(ghostMat);

                Renderer::GetDeviceContext()->Draw(36, 0);
            }
            if (drewModelGhost) Renderer::SetupCubeDraw();   // 以降のキューブ系エフェクトのため、描画設定を戻す
        }
    }

    // Draw stun discharge effects
    if (m_Owner->GetDamageTimer() > 0 && !m_Owner->IsDisplayFrozen()) {
        XMFLOAT3 start = m_Owner->GetPosition();
        start.y += 0.3f;

        int sparks = 2 + (rand() % 2); 
        for (int i = 0; i < sparks; i++) {
            float angle = ((float)rand() / RAND_MAX) * XM_2PI;
            float pitch = (((float)rand() / RAND_MAX) * 2.0f - 1.0f) * XM_PIDIV4;
            float dist = 0.8f + ((float)rand() / RAND_MAX) * 1.2f;

            XMFLOAT3 end = XMFLOAT3(
                start.x + sinf(angle) * cosf(pitch) * dist,
                start.y + sinf(pitch) * dist,
                start.z + cosf(angle) * cosf(pitch) * dist
            );

            DrawLightningBolt(start, end, 0.02f, XMFLOAT4(2.8f, 0.0f, 2.0f, 1.0f));
        }
    }

    // Draw aim guide laser when grabbing an enemy
    if (m_Owner->GetGrabbedEnemy()) {
        float camYaw = g_Camera ? g_Camera->GetAngleY() : 0.0f;
        XMFLOAT3 curPos = m_Owner->GetPosition();

        XMMATRIX guideWorld = XMMatrixScaling(0.04f, 0.04f, 8.0f) * 
                              XMMatrixTranslation(0.0f, 0.0f, 4.0f) * 
                              XMMatrixRotationRollPitchYaw(0.0f, camYaw, 0.0f) *
                              XMMatrixTranslation(curPos.x, curPos.y + 0.3f, curPos.z);

        Renderer::SetWorldMatrix(guideWorld);

        MATERIAL guideMaterial;
        ZeroMemory(&guideMaterial, sizeof(guideMaterial));
        guideMaterial.Diffuse        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
        guideMaterial.Ambient        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
        guideMaterial.Specular       = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        guideMaterial.Emission       = XMFLOAT4(0.0f, 1.8f, 0.5f, 1.0f);
        guideMaterial.Shininess      = 0.0f;
        guideMaterial.TextureEnable  = FALSE;
        guideMaterial.RimPower       = 0.0f;
        Renderer::SetMaterial(guideMaterial);

        Renderer::SetupCubeDraw();
        Renderer::GetDeviceContext()->Draw(36, 0);
    }

    // Draw indicator marker on nearest enemy
    if (m_Owner->GetState() == PlayerState::IDLE) {
        float grabRange = Constants::Player::GRAB_RANGE;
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
            XMFLOAT3 enemyPos = nearest->GetPosition();
            float radius = nearest->GetRadius();
            
            float hoverY = enemyPos.y + radius + 0.3f;
            hoverY += sinf((float)m_Owner->GetMarkerTimer() * 0.1f) * 0.08f;

            XMMATRIX markerWorld = XMMatrixScaling(0.12f, 0.12f, 0.12f) * 
                                   XMMatrixRotationRollPitchYaw((float)m_Owner->GetMarkerTimer() * 0.05f, (float)m_Owner->GetMarkerTimer() * 0.05f, 0.0f) * 
                                   XMMatrixTranslation(enemyPos.x, hoverY, enemyPos.z);

            Renderer::SetWorldMatrix(markerWorld);

            MATERIAL markerMaterial;
            ZeroMemory(&markerMaterial, sizeof(markerMaterial));
            markerMaterial.Diffuse        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
            markerMaterial.Ambient        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
            markerMaterial.Specular       = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
            markerMaterial.Emission       = XMFLOAT4(0.0f, 2.5f, 2.5f, 1.0f);
            markerMaterial.Shininess      = 0.0f;
            markerMaterial.TextureEnable  = FALSE;
            markerMaterial.RimPower       = 0.0f;
            Renderer::SetMaterial(markerMaterial);

            Renderer::SetupCubeDraw();
            Renderer::GetDeviceContext()->Draw(36, 0);
        }
    }

    // Draw active lightning effects
    const auto& effects = m_Owner->GetLightningEffects();
    if (!effects.empty()) {
        for (const auto& effect : effects) {
            for (const auto& segment : effect.Segments) {
                DrawLightningBolt(segment.Start, segment.End, 0.03f, XMFLOAT4(0.0f, 2.2f, 3.0f, 1.0f));
            }
        }
    }

    // カットシーン中でなく、かつジャスト回避（Warp Slash突撃可能）中、またはタックル有効時のみロックオンサイトを描画
    if (!Manager::IsCutsceneActive()) {
        bool canWarpSlash = Manager::IsSlowMotionActive() && m_Owner->CanWarpSlash() && m_Owner->GetWarpSlashCount() < 3;
        bool canTackle    = m_Owner->GetTackleTimer() > 0;
        if ((canWarpSlash || canTackle) && m_Owner->GetLockOnTarget()) {
            DrawLockOnReticle(m_Owner->GetLockOnTarget());
        }
    }

    // 正面方向を明示するフェイスパーツ（両目）を描画
    if (!m_ModelOk) DrawEyes();   // 目はキューブ用の飾り。スキンモデルでは描かない
}

// =================================================================
// 正面方向を明示するフェイスパーツ（両目）の描画
// =================================================================
void PlayerVisual::SetDisplayClip(const char* keyword, bool loop)
{
    if (!m_ModelOk) return;
    m_Model.SetCustomPixelShader("player_ps.cso");
    if (!keyword) { m_ForcedClip = -1; return; }
    const int c = m_Model.FindClip(keyword);
    if (c < 0) return;
    m_ForcedClip = c;
    m_ForcedLoop = loop;
    m_Model.Play(c, loop, 0.0f);
}

XMMATRIX PlayerVisual::ComputeModelWorld() const
{
    const XMFLOAT3 pos  = m_Owner->GetPosition();
    const XMFLOAT3 base = m_Owner->GetScale();

    const float sc = MODEL_HEIGHT / (std::max)(m_Model.GetBindHeight(), 1.0f);
    const float footY = pos.y - 0.5f * base.y;            // キューブの足元 = 地面
    const bool isFootOrigin = (m_Model.GetBindHeight() < 0.5f);
    const float modelCenterY = isFootOrigin ? 0.0f : -m_Model.GetBindCenterY();
    const float worldY = isFootOrigin ? footY : (footY + MODEL_HEIGHT * 0.5f);
    const XMFLOAT3 rot = m_Owner->GetRotation();

    return XMMatrixTranslation(0.0f, modelCenterY, 0.0f)        // 体の中心（または足元）を原点へ
         * XMMatrixScaling(sc, sc, sc)
         * XMMatrixRotationY(XM_PI)
         * XMMatrixRotationY(XMConvertToRadians(Constants::HairSway::IDLE_YAW_TRIM_DEG) * (m_Model.HasHairSway() ? m_IdleTrim : 0.0f))
         * XMMatrixRotationRollPitchYaw(rot.x * m_TiltScale, rot.y, rot.z * m_TiltScale)
         * XMMatrixTranslation(pos.x, worldY, pos.z);
}

bool PlayerVisual::CaptureGhost(std::vector<XMFLOAT4X4>& bones, XMFLOAT4X4& world) const
{
    if (!m_ModelOk || !m_Owner) return false;
    m_Model.CaptureBones(bones);
    XMStoreFloat4x4(&world, ComputeModelWorld());
    return true;
}

void PlayerVisual::DrawModel(int pass)
{
    if (!m_ModelOk || !m_Owner) return;
    if (!m_Owner->GetRenderComponent().visible) return;   // 無敵中の点滅

    const XMFLOAT3 base = m_Owner->GetScale();
    const float sc = MODEL_HEIGHT / (std::max)(m_Model.GetBindHeight(), 1.0f);
    (void)base;
    XMMATRIX modelWorld = ComputeModelWorld();
    {
        using namespace Constants::HairColor;
        int hc = (m_HairPreview >= 0) ? m_HairPreview : SaveSystem::GetData().hairColor;
        if (hc < 0 || hc >= COUNT) hc = 0;
        m_Model.SetHairColor(XMFLOAT4(RGB[hc][0], RGB[hc][1], RGB[hc][2], hc > 0 ? 1.0f : 0.0f));
    }
    // 輪郭線は太さがワールド固定なので、カメラが寄ると画面上で太くなりすぎる。近いときだけ細くする
    float outlineScale = 1.0f;
    if (g_Camera) {
        const XMFLOAT3 eye = g_Camera->GetPosition();
        const XMFLOAT3 at = m_Owner->GetPosition();
        const float dist = XMVectorGetX(XMVector3Length(XMVectorSubtract(XMLoadFloat3(&eye), XMLoadFloat3(&at))));
        outlineScale = (std::max)(0.25f, (std::min)(1.0f, dist / 3.5f));
    }
    m_Model.Draw(modelWorld, pass, 0.005f * outlineScale / (std::max)(sc, 0.0001f)); // アウトラインの太さ(モデル空間)。ワールドで最大約5mm
    if (m_HatVisible) m_Hat.Draw(m_Model, modelWorld, sc, pass);

    // 右手ボーンへ杖をアタッチして描画（ボーン未検出時は右手概算位置へフォールバック）
    if (m_StaffOk && m_StaffVisible) {
        const float staffHeight = 1.65f;
        const float staffWorldSc = staffHeight / (std::max)(m_StaffModel.GetBindHeight(), 0.01f);
        XMMATRIX handMat = (m_RightHandNode >= 0)
            ? m_Model.GetNodeMatrix(m_RightHandNode)
            : XMMatrixTranslation(0.45f / (std::max)(sc, 0.0001f), -0.05f / (std::max)(sc, 0.0001f), 0.08f / (std::max)(sc, 0.0001f));
        // 髪入りモデルは、握り拳の中心(人差し指・小指の付け根と第二関節の平均)を杖の軸が通る点にする
        if (m_Model.HasHairSway() && m_FistNodes[0] >= 0 && m_FistNodes[1] >= 0 && m_FistNodes[2] >= 0 && m_FistNodes[3] >= 0) {
            XMVECTOR sum = XMVectorZero();
            for (int node : m_FistNodes) sum = XMVectorAdd(sum, m_Model.GetNodeMatrix(node).r[3]);
            handMat.r[3] = XMVectorScale(sum, 0.25f);
        }
        XMVECTOR rPos = (handMat * modelWorld).r[3];
        const XMFLOAT3 rot = m_Owner->GetRotation();

        // 待機時（縦持ち）の目標姿勢
        XMVECTOR idleQuat = XMQuaternionRotationRollPitchYaw(0.0f, rot.y, 0.0f);
        XMVECTOR idlePos  = XMVectorAdd(rPos, XMVectorSet(0.0f, -staffHeight * 0.12f, 0.0f, 0.0f));
        // 待機で手が高い位置にあるモデル(腕を上げて杖を立てて持つ待機アニメ)は、杖の石突きを地面につけ、手の位置を握りにする
        {
            const float footY = m_Owner->GetPosition().y - 0.5f * base.y;
            if (XMVectorGetY(rPos) - footY > staffHeight * 0.55f) {
                idlePos = XMVectorSet(XMVectorGetX(rPos), footY + staffHeight * 0.5f, XMVectorGetZ(rPos), 0.0f);
            }
        }

        // 持って動くときの姿勢(両手持ち。杖の+Y=宝石側は、抱え構えでは左手→右手、走りでは右手→左手)
        XMVECTOR holdQuat = idleQuat;
        if (m_LeftHandNode >= 0 && m_StaffRunBlend > 0.001f) {
            XMVECTOR lPos = (m_Model.GetNodeMatrix(m_LeftHandNode) * modelWorld).r[3];
            // 走りでは左手も握り拳の中心を通す
            if (m_LeftFistNodes[0] >= 0 && m_LeftFistNodes[1] >= 0 && m_LeftFistNodes[2] >= 0 && m_LeftFistNodes[3] >= 0) {
                XMVECTOR sum = XMVectorZero();
                for (int node : m_LeftFistNodes) sum = XMVectorAdd(sum, m_Model.GetNodeMatrix(node).r[3]);
                lPos = XMVectorLerp(lPos, XMVector3TransformCoord(XMVectorScale(sum, 0.25f), modelWorld), m_RunCarry);
            }
            XMVECTOR diff = XMVectorSubtract(rPos, lPos);
            if (XMVectorGetX(XMVector3LengthSq(diff)) > 1e-5f) {
                XMVECTOR fwdRef   = XMVectorSet(sinf(rot.y), 0.0f, cosf(rot.y), 0.0f);
                // 抱え構えと走りで上下の手が入れ替わる。切替の途中は手の位置から向きが決まらないので、目標ポーズの向きでつなぐ
                const XMVECTOR sideRef = XMVectorSet(cosf(rot.y), 0.0f, -sinf(rot.y), 0.0f);
                auto nominalDir = [&](const XMFLOAT3& from, const XMFLOAT3& to) {
                    XMVECTOR v = XMVectorScale(sideRef, to.x - from.x);
                    v = XMVectorAdd(v, XMVectorSet(0.0f, to.y - from.y, 0.0f, 0.0f));
                    return XMVector3Normalize(XMVectorAdd(v, XMVectorScale(fwdRef, to.z - from.z)));
                };
                const XMVECTOR handDir = XMVector3Normalize(diff);   // 左手→右手
                const float holdW = (std::max)(0.0f, (0.4f - m_RunCarry) / 0.4f);
                const float runW  = (std::max)(0.0f, (m_RunCarry - 0.6f) / 0.4f) * m_StaffRunBlend;
                const XMVECTOR holdDir = XMVector3Normalize(XMVectorLerp(nominalDir(HOLD_L_HAND, HOLD_R_HAND), handDir, holdW));
                const XMVECTOR runDir  = XMVector3Normalize(XMVectorLerp(nominalDir(RUN_R_HAND, RUN_L_HAND), XMVectorNegate(handDir), runW));
                XMVECTOR upDir    = XMVector3Normalize(XMVectorLerp(holdDir, runDir, m_RunCarry));
                XMVECTOR rightDir = XMVector3Normalize(XMVector3Cross(upDir, fwdRef));
                XMVECTOR fwdDir   = XMVector3Normalize(XMVector3Cross(rightDir, upDir));
                XMMATRIX basis(
                    XMVectorSetW(rightDir, 0.0f),
                    XMVectorSetW(upDir,    0.0f),
                    XMVectorSetW(fwdDir,   0.0f),
                    XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f));
                holdQuat = XMQuaternionRotationMatrix(basis);
            }
        }

        // 切替の途中も柄が手から離れないよう、「握り点から杖の中心までの距離」を軸方向に補間する
        const float idleOffset = XMVectorGetY(idlePos) - XMVectorGetY(rPos);
        const float topAboveGrip = HOLD_STAFF_TOP_ABOVE_GRIP + (RUN_STAFF_TOP_ABOVE_GRIP - HOLD_STAFF_TOP_ABOVE_GRIP) * m_RunCarry;
        const float offset = idleOffset + (topAboveGrip - staffHeight * 0.5f - idleOffset) * m_StaffRunBlend;
        XMVECTOR q   = XMQuaternionSlerp(idleQuat, holdQuat, m_StaffRunBlend);
        // 掴み・投げ中は杖を地面に立てず、右手に握ったまま傾ける
        float gripOffset = offset;
        if (m_DisplayArmW > 0.001f) {
            const float pitch = THROW_STAFF_PITCH_UP + (THROW_STAFF_PITCH_FRONT - THROW_STAFF_PITCH_UP) * m_DisplayThrowK;
            q = XMQuaternionSlerp(q, XMQuaternionRotationRollPitchYaw(pitch, rot.y, 0.0f), m_DisplayArmW);
            gripOffset += (HOLD_STAFF_TOP_ABOVE_GRIP - staffHeight * 0.5f - offset) * m_DisplayArmW;
        }
        XMVECTOR pos = XMVectorAdd(rPos, XMVectorScale(XMVector3Rotate(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), q), gripOffset));
        XMMATRIX staffWorld = XMMatrixTranslation(-STAFF_SHAFT_X, -m_StaffModel.GetBindCenterY(), 0.0f)
                            * XMMatrixScaling(staffWorldSc * 0.52f, staffWorldSc, staffWorldSc * 0.52f)
                            * XMMatrixRotationQuaternion(q)
                            * XMMatrixTranslationFromVector(pos);
        m_StaffModel.Draw(staffWorld, pass, 0.004f * outlineScale / (std::max)(staffWorldSc, 0.0001f));
    }
}

void PlayerVisual::DrawEyes()
{
    if (!m_Owner || !m_Owner->GetRenderComponent().visible) return;

    XMFLOAT3 pPos = m_Owner->GetPosition();
    XMFLOAT3 pRot = m_Owner->GetRotation();
    XMFLOAT3 pScale = GetDeformScale();         // 伸縮演出後のスケール（目・クレストも一緒に伸縮）
    XMFLOAT3 pOff   = GetDeformOffset();

    // プレイヤーの本体姿勢マトリクス
    XMMATRIX parentMatrix = XMMatrixScaling(pScale.x, pScale.y, pScale.z) *
                            XMMatrixRotationRollPitchYaw(pRot.x, pRot.y, pRot.z) *
                            XMMatrixTranslation(pPos.x + pOff.x, pPos.y + pOff.y, pPos.z + pOff.z);

    Renderer::SetupCubeDraw();

    // 目の外枠マテリアル
    MATERIAL eyeBaseMat;
    ZeroMemory(&eyeBaseMat, sizeof(eyeBaseMat));
    eyeBaseMat.Diffuse       = XMFLOAT4(0.05f, 0.05f, 0.08f, 1.0f);
    eyeBaseMat.Ambient       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    eyeBaseMat.Specular      = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    eyeBaseMat.Emission      = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    eyeBaseMat.Shininess     = 0.0f;
    eyeBaseMat.TextureEnable = FALSE;
    eyeBaseMat.RimPower      = 0.0f;

    // 光る瞳マテリアル
    MATERIAL pupilMat;
    ZeroMemory(&pupilMat, sizeof(pupilMat));
    pupilMat.Diffuse       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    pupilMat.Ambient       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    pupilMat.Specular      = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    pupilMat.Shininess     = 0.0f;
    pupilMat.TextureEnable = FALSE;
    pupilMat.RimPower      = 0.0f;

    if (m_Owner->GetDamageTimer() > 0 && !m_Owner->IsDisplayFrozen()) {
        // 被弾時：赤く点滅発光
        pupilMat.Emission = XMFLOAT4(2.5f, 0.3f, 0.3f, 1.0f);
    } else if (m_Owner->GetState() == PlayerState::SPINNING) {
        // スピン時：ゴールド発光
        XMFLOAT3 sc = ChargeStageColor(m_Owner->GetCombatModule() ? m_Owner->GetCombatModule()->GetChargeStage() : 0);
        pupilMat.Emission = XMFLOAT4(sc.x, sc.y, sc.z, 1.0f);
    } else {
        // 通常時：鮮やかなネオンシアン発光（正面方向が遠目からでも明瞭に視認可能）
        pupilMat.Emission = XMFLOAT4(0.4f, 2.0f, 2.5f, 1.0f);
    }

    // 1. 目の外枠
    XMMATRIX leftEyeLocal = XMMatrixScaling(0.12f, 0.22f, 0.05f) * XMMatrixTranslation(-0.20f, 0.12f, 0.51f);
    Renderer::SetWorldMatrix(leftEyeLocal * parentMatrix);
    Renderer::SetMaterial(eyeBaseMat);
    Renderer::GetDeviceContext()->Draw(36, 0);

    XMMATRIX rightEyeLocal = XMMatrixScaling(0.12f, 0.22f, 0.05f) * XMMatrixTranslation(0.20f, 0.12f, 0.51f);
    Renderer::SetWorldMatrix(rightEyeLocal * parentMatrix);
    Renderer::GetDeviceContext()->Draw(36, 0);

    // 2. 光る瞳
    XMMATRIX leftPupilLocal = XMMatrixScaling(0.08f, 0.14f, 0.06f) * XMMatrixTranslation(-0.20f, 0.14f, 0.52f);
    Renderer::SetWorldMatrix(leftPupilLocal * parentMatrix);
    Renderer::SetMaterial(pupilMat);
    Renderer::GetDeviceContext()->Draw(36, 0);

    XMMATRIX rightPupilLocal = XMMatrixScaling(0.08f, 0.14f, 0.06f) * XMMatrixTranslation(0.20f, 0.14f, 0.52f);
    Renderer::SetWorldMatrix(rightPupilLocal * parentMatrix);
    Renderer::GetDeviceContext()->Draw(36, 0);

    // 3. 頭頂部の前方インジケーター（見下ろし・斜め後方カメラからでも前方向が一目で視認できるサイバークレスト）
    XMMATRIX crestCenter = XMMatrixScaling(0.08f, 0.04f, 0.36f) * XMMatrixTranslation(0.0f, 0.51f, 0.22f);
    Renderer::SetWorldMatrix(crestCenter * parentMatrix);
    Renderer::SetMaterial(pupilMat);
    Renderer::GetDeviceContext()->Draw(36, 0);

    // 前方を強調するシェブロン翼（左・右）
    XMMATRIX crestLeft = XMMatrixScaling(0.06f, 0.04f, 0.16f) * 
                         XMMatrixRotationY(XM_PIDIV4) * 
                         XMMatrixTranslation(-0.08f, 0.51f, 0.30f);
    Renderer::SetWorldMatrix(crestLeft * parentMatrix);
    Renderer::GetDeviceContext()->Draw(36, 0);

    XMMATRIX crestRight = XMMatrixScaling(0.06f, 0.04f, 0.16f) * 
                          XMMatrixRotationY(-XM_PIDIV4) * 
                          XMMatrixTranslation(0.08f, 0.51f, 0.30f);
    Renderer::SetWorldMatrix(crestRight * parentMatrix);
    Renderer::GetDeviceContext()->Draw(36, 0);
}

// =================================================================
// Draw Lightning Bolt
// =================================================================
void PlayerVisual::DrawLightningBolt(const DirectX::XMFLOAT3& start, const DirectX::XMFLOAT3& end, float thickness, const DirectX::XMFLOAT4& color)
{
    if (Renderer::IsShadowMode() || Renderer::IsOutlineMode()) return;

    DrawLightningBoltInternal(start, end, 0.02f, XMFLOAT4(0.0f, 1.0f, 2.5f, 1.0f), true, 0);
    DrawLightningBoltInternal(start, end, 0.022f, XMFLOAT4(0.5f, 1.8f, 2.5f, 1.0f), true, 1);
    DrawLightningBoltInternal(start, end, 0.015f, XMFLOAT4(1.8f, 2.2f, 2.5f, 1.0f), false, 2);
}

void PlayerVisual::DrawLightningBoltInternal(const DirectX::XMFLOAT3& start, const DirectX::XMFLOAT3& end, float thickness, const DirectX::XMFLOAT4& color, bool drawBranches, int seedOffset)
{
    XMVECTOR pA = XMLoadFloat3(&start);
    XMVECTOR pB = XMLoadFloat3(&end);
    XMVECTOR dir = pB - pA;
    float len = XMVectorGetX(XMVector3Length(dir));
    if (len < 0.01f) return;

    const int segmentsCount = 5;
    std::vector<XMVECTOR> points;
    points.push_back(pA);

    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMVECTOR tangentX = XMVector3Cross(XMVector3Normalize(dir), up);
    if (XMVectorGetX(XMVector3Length(tangentX)) < 0.01f) {
        tangentX = XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f);
    }
    tangentX = XMVector3Normalize(tangentX);
    XMVECTOR tangentY = XMVector3Normalize(XMVector3Cross(XMVector3Normalize(dir), tangentX));

    for (int i = 1; i < segmentsCount; i++) {
        float ratio = (float)i / segmentsCount;
        XMVECTOR pt = pA + dir * ratio;

        float noiseScale = len * 0.07f;
        if (noiseScale > 0.35f) noiseScale = 0.35f;

        for (int k = 0; k < seedOffset; k++) {
            rand();
        }

        float offsetX = (((float)rand() / RAND_MAX) * 2.0f - 1.0f) * noiseScale;
        float offsetY = (((float)rand() / RAND_MAX) * 2.0f - 1.0f) * noiseScale;

        pt += tangentX * offsetX + tangentY * offsetY;
        points.push_back(pt);
    }
    points.push_back(pB);

    for (size_t i = 0; i < points.size() - 1; i++) {
        XMVECTOR segmentDir = points[i+1] - points[i];
        float segmentLen = XMVectorGetX(XMVector3Length(segmentDir));
        if (segmentLen > 0.001f) {
            XMVECTOR midPoint = (points[i] + points[i+1]) * 0.5f;

            XMVECTOR zAxis = XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f);
            XMVECTOR targetDir = XMVector3Normalize(segmentDir);
            XMVECTOR rotAxis = XMVector3Cross(zAxis, targetDir);
            float rotAxisLen = XMVectorGetX(XMVector3Length(rotAxis));

            XMMATRIX rotation;
            if (rotAxisLen < 0.001f) {
                float dot = XMVectorGetX(XMVector3Dot(zAxis, targetDir));
                if (dot < 0.0f) {
                    rotation = XMMatrixRotationY(XM_PI);
                } else {
                    rotation = XMMatrixIdentity();
                }
            } else {
                float dot = XMVectorGetX(XMVector3Dot(zAxis, targetDir));
                float angle = acosf(dot);
                rotation = XMMatrixRotationAxis(rotAxis, angle);
            }

            float flicker = 0.8f + ((float)rand() / RAND_MAX) * 0.4f; 
            XMMATRIX scale = XMMatrixScaling(thickness * flicker, thickness * flicker, segmentLen);
            XMMATRIX translation = XMMatrixTranslationFromVector(midPoint);
            XMMATRIX world = scale * rotation * translation;

            Renderer::SetWorldMatrix(world);

            MATERIAL segmentMaterial;
            ZeroMemory(&segmentMaterial, sizeof(segmentMaterial));
            segmentMaterial.Diffuse        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
            segmentMaterial.Ambient        = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
            segmentMaterial.Specular       = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
            segmentMaterial.Emission       = color;
            segmentMaterial.Shininess      = 0.0f;
            segmentMaterial.TextureEnable  = FALSE;
            segmentMaterial.RimPower       = 0.0f;
            Renderer::SetMaterial(segmentMaterial);

            Renderer::SetupCubeDraw();
            Renderer::GetDeviceContext()->Draw(36, 0);
        }
    }
}

// =================================================================
// ロックオン対象専用のターゲットサイト（枠・ポインター・エイムライン）描画
// =================================================================
void PlayerVisual::DrawLockOnReticle(Enemy* target)
{
    if (Manager::IsCutsceneActive() || !target || target->IsDestroy() || target->GetEnemyState() == EnemyState::DEFEATED) {
        m_Owner->SetLockOnTarget(nullptr);
        return;
    }

    bool isBoss = (target->GetObjectType() == ObjectType::Boss);
    XMFLOAT3 tPos = target->GetPosition();
    float radius = target->GetRadius();

    // ターゲットの中心高さ
    float tCenterY = tPos.y + (isBoss ? radius * 0.8f : radius * 0.5f);
    XMFLOAT3 tCenter = XMFLOAT3(tPos.x, tCenterY, tPos.z);

    // 発光カラー（通常敵: 高輝度シアン、ボス: 黄金アンバー）
    XMFLOAT4 reticleColor = isBoss ? XMFLOAT4(3.8f, 2.6f, 0.3f, 1.0f) : XMFLOAT4(0.0f, 3.4f, 3.8f, 1.0f);

    // マテリアル設定（高輝度エミッション）
    MATERIAL mat;
    ZeroMemory(&mat, sizeof(mat));
    mat.Diffuse       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    mat.Ambient       = XMFLOAT4(0.0f, 0.0f, 0.0f, 1.0f);
    mat.Specular      = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
    mat.Emission      = reticleColor;
    mat.Shininess     = 0.0f;
    mat.TextureEnable = FALSE;
    mat.RimPower      = 0.0f;
    Renderer::SetMaterial(mat);
    Renderer::SetupCubeDraw();

    // カメラの姿勢に合わせてビルボード化
    float camPitch = g_Camera ? g_Camera->GetAngleX() : 0.0f;
    float camYaw   = g_Camera ? g_Camera->GetAngleY() : 0.0f;
    XMMATRIX billboardRot = XMMatrixRotationRollPitchYaw(camPitch, camYaw, 0.0f);
    XMMATRIX targetTrans  = XMMatrixTranslation(tCenter.x, tCenter.y, tCenter.z);

    // パルスによる枠サイズの拡縮
    int timer = m_Owner->GetMarkerTimer();
    float pulse = sinf((float)timer * 0.2f) * 0.04f;
    float boxHalf = radius * (1.30f + pulse);
    float thickness = 0.065f; // 見失わないように太さを大幅アップ

    // ヘルパー: ビルボード基準で四角形パーツを描画
    auto DrawPart = [&](float localX, float localY, float scaleX, float scaleY) {
        XMMATRIX partWorld = XMMatrixScaling(scaleX, scaleY, thickness) *
                             XMMatrixTranslation(localX, localY, 0.0f) *
                             billboardRot *
                             targetTrans;
        Renderer::SetWorldMatrix(partWorld);
        Renderer::GetDeviceContext()->Draw(36, 0);
    };

    // --- 1. 完全な外枠メインフレーム（4辺全体を結ぶ太い四角形） ---
    // 上辺
    DrawPart(0.0f, boxHalf, boxHalf * 2.0f + thickness, thickness);
    // 下辺
    DrawPart(0.0f, -boxHalf, boxHalf * 2.0f + thickness, thickness);
    // 左辺
    DrawPart(-boxHalf, 0.0f, thickness, boxHalf * 2.0f);
    // 右辺
    DrawPart(boxHalf, 0.0f, thickness, boxHalf * 2.0f);

    // --- 2. 4隅の強化HUDブラケット（立体アクセント） ---
    float bracketThick = thickness * 1.5f;
    float armLen = boxHalf * 0.38f;

    // 右上
    DrawPart(boxHalf - armLen * 0.5f, boxHalf, armLen, bracketThick);
    DrawPart(boxHalf, boxHalf - armLen * 0.5f, bracketThick, armLen);
    // 左上
    DrawPart(-boxHalf + armLen * 0.5f, boxHalf, armLen, bracketThick);
    DrawPart(-boxHalf, boxHalf - armLen * 0.5f, bracketThick, armLen);
    // 右下
    DrawPart(boxHalf - armLen * 0.5f, -boxHalf, armLen, bracketThick);
    DrawPart(boxHalf, -boxHalf + armLen * 0.5f, bracketThick, armLen);
    // 左下
    DrawPart(-boxHalf + armLen * 0.5f, -boxHalf, armLen, bracketThick);
    DrawPart(-boxHalf, -boxHalf + armLen * 0.5f, bracketThick, armLen);

    // --- 3. 中央の回転クロスヘア（エイム十字） ---
    float crossAngle = (float)timer * 0.06f;
    float crossArm = boxHalf * 0.26f;
    XMMATRIX crossRot = XMMatrixRotationZ(crossAngle);

    XMMATRIX crossHWorld = XMMatrixScaling(crossArm * 2.0f, thickness * 0.85f, thickness * 0.85f) *
                           crossRot * billboardRot * targetTrans;
    Renderer::SetWorldMatrix(crossHWorld);
    Renderer::GetDeviceContext()->Draw(36, 0);

    XMMATRIX crossVWorld = XMMatrixScaling(thickness * 0.85f, crossArm * 2.0f, thickness * 0.85f) *
                           crossRot * billboardRot * targetTrans;
    Renderer::SetWorldMatrix(crossVWorld);
    Renderer::GetDeviceContext()->Draw(36, 0);

    // --- 4. 頭上の▼ターゲットポインター ---
    float headHoverY = tPos.y + radius * 2.0f + 0.40f + sinf((float)timer * 0.15f) * 0.08f;
    XMMATRIX pointerWorld = XMMatrixScaling(0.18f, 0.26f, 0.18f) *
                           XMMatrixRotationRollPitchYaw(XM_PI, (float)timer * 0.08f, 0.0f) *
                           XMMatrixTranslation(tPos.x, headHoverY, tPos.z);
    Renderer::SetWorldMatrix(pointerWorld);
    Renderer::GetDeviceContext()->Draw(36, 0);
}
