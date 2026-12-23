#define _CRT_SECURE_NO_WARNINGS
#include "player_pose.h"
#include "player_hat.h"
#include "main.h"
#include "game_constants.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace DirectX;

namespace {
    const float FRAME = 1.0f / 60.0f;
    const float STAFF_HEIGHT  = 1.65f;      // 杖の長さ[m]
    const float STAFF_WIDTH   = 0.52f;      // 杖の太さの割合
    const float STAFF_SHAFT_X = 0.0124f;    // 杖モデルの柄の中心軸のX(モデル空間。原点からのずれ)

    float Clamp(float v, float lo, float hi) { return (std::max)(lo, (std::min)(hi, v)); }
    float Lerp(float a, float b, float t) { return a + (b - a) * t; }
    void  Approach(float& v, float target, float rate) { v += (target - v) * rate; }
    void  Approach(XMFLOAT3& v, const XMFLOAT3& target, float rate)
    {
        Approach(v.x, target.x, rate);
        Approach(v.y, target.y, rate);
        Approach(v.z, target.z, rate);
    }
    void AddScaled(XMFLOAT3& v, const XMFLOAT3& add, float k)
    {
        v.x += add.x * k;
        v.y += add.y * k;
        v.z += add.z * k;
    }
    // 残りフレームから 0→1→0 の山を作る
    float Hump(int timer, float frames) { return timer > 0 ? sinf(((float)timer / (std::max)(1.0f, frames)) * XM_PI) : 0.0f; }

    // 握り拳の中心(人差し指・小指の付け根と第二関節の平均)
    bool HasFist(const int (&n)[4]) { return n[0] >= 0 && n[1] >= 0 && n[2] >= 0 && n[3] >= 0; }
    XMVECTOR FistCenter(const SkinnedModel& body, const int (&nodes)[4])
    {
        XMVECTOR sum = XMVectorZero();
        for (int n : nodes) sum = XMVectorAdd(sum, body.GetNodeMatrix(n).r[3]);
        return XMVectorScale(sum, 0.25f);
    }
}

// =================================================================
// 読み込み
// =================================================================
bool PlayerPose::Load(SkinnedModel& body, SkinnedModel& staff, PlayerHat& hat)
{
    // 実行場所が違っても探せるよう、数階層上も試す
    // 髪の揺れ用ボーン入りの witch_girl_hair.glb を優先し(Constants::HairSway::USE_HAIR_MODEL)、無ければ従来の majo_anime01.glb
    const char* candidates[] = {
        "Assets/model/character/witch_girl_hair.glb", "../Assets/model/character/witch_girl_hair.glb", "../../Assets/model/character/witch_girl_hair.glb",
        "Assets/model/character/majo_anime01.glb", "../Assets/model/character/majo_anime01.glb", "../../Assets/model/character/majo_anime01.glb"
    };
    std::string dir;
    bool ok = false;
    for (int ci = 0; ci < 6; ++ci) {
        if (ci < 3 && !Constants::HairSway::USE_HAIR_MODEL) continue;
        const char* path = candidates[ci];
        FILE* f = fopen(path, "rb");
        if (!f) continue;
        fclose(f);
        if (body.Load(path)) {
            ok = true;
            dir = std::string(path).substr(0, std::string(path).find_last_of('/') + 1);
            break;
        }
    }
    if (!ok) return false;
    body.SetCustomPixelShader("player_ps.cso");

    // クリップが無い場合は既存の witch_girl.glb（同じTripoリグ）からアニメーションを足す
    if (body.GetClipCount() == 0) {
        body.LoadAnimations(dir + "witch_girl.glb");
    }
    if (body.GetClipCount() == 0) {
        const char* animFiles[] = { "anim/Rig_Medium_General.glb", "anim/Rig_Medium_MovementBasic.glb" };
        for (const char* a : animFiles) body.LoadAnimations(dir + a);
    }

    auto pick = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) { int c = body.FindClip(k); if (c >= 0) return c; }
        return -1;
    };
    m_ClipIdle = pick({ "idle_a", "idle", "stand" });
    m_ClipRun  = pick({ "run", "running_a", "jog", "walk" });
    m_ClipDash = pick({ "run", "running_b", "sprint", "dash", "roll", "dodge" });
    m_ClipHit  = pick({ "hit_b", "hit_a", "hit", "damage", "hurt" });
    m_ClipJump = pick({ "jump_idle", "jump" });
    if (m_ClipIdle < 0 && body.GetClipCount() > 0) m_ClipIdle = 0;
    if (body.HasHairSway() && body.LoadAnimations(dir + "anim/Standing_Idle.glb")) m_ClipIdleNoStaff = body.FindClip("standing_idle");   // 杖なし待機(Mixamo)
    m_ClipIdleBase = m_ClipIdle;
    if (!m_StaffVisible && m_ClipIdleNoStaff >= 0) m_ClipIdle = m_ClipIdleNoStaff;
    for (int i = 0; i < body.GetClipCount(); ++i) LOG_INFO("[PlayerPose] clip %d: %s\n", i, body.GetClipName(i).c_str());
    hat.Load(dir + "../WizardHat.glb", body);   // 静止姿勢の頭頂を測るので再生前に読む
    body.Play(m_ClipIdle, true, 0.0f);
    // マスクは witch_girl_hair.glb のUVに合わせて作ってあるので、そのモデルのときだけ使う
    if (body.HasHairSway()) body.SetHairMask((dir + "witch_girl_hair_mask.png").c_str());

    // 杖モデルの読み込みと手のボーン検索
    auto findNode = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) { int n = body.FindNode(k); if (n >= 0) return n; }
        return -1;
    };
    const std::string staffPath = dir + "witch_staff.glb";
    if (staff.Load(staffPath)) {
        m_StaffOk = true;
        m_RightHandNode = findNode({ "righthandmiddle1", "hand_r", "hand.r", "righthand", "r_hand", "rhand", "right_hand", "wrist_r", "hand" });
        m_LeftHandNode  = findNode({ "lefthandmiddle1", "hand_l", "hand.l", "lefthand", "l_hand", "lhand", "left_hand" });
        const char* fistNames[4] = { "mixamorig:RightHandIndex1", "mixamorig:RightHandIndex3",
                                     "mixamorig:RightHandPinky1", "mixamorig:RightHandPinky3" };
        const char* leftFistNames[4] = { "mixamorig:LeftHandIndex1", "mixamorig:LeftHandIndex3",
                                         "mixamorig:LeftHandPinky1", "mixamorig:LeftHandPinky3" };
        for (int i = 0; i < 4; ++i) {
            m_FistNodes[i]     = body.FindNode(fistNames[i]);
            m_LeftFistNodes[i] = body.FindNode(leftFistNames[i]);
        }
        m_FootNodes[0] = body.FindNode("mixamorig:LeftFoot");
        m_FootNodes[1] = body.FindNode("mixamorig:RightFoot");
        LOG_INFO("[PlayerPose] Staff loaded! RightHandNode=%d LeftHandNode=%d\n", m_RightHandNode, m_LeftHandNode);
    } else {
        LOG_INFO("[PlayerPose] Failed to load staff: %s\n", staffPath.c_str());
    }

    // 角度を足すボーン
    const char* names[BONE_COUNT] = {
        "mixamorig:Hips", "mixamorig:Spine", "mixamorig:Spine1", "mixamorig:Spine2", "mixamorig:Head",
        "mixamorig:LeftShoulder", "mixamorig:RightShoulder",
        "mixamorig:LeftArm", "mixamorig:LeftForeArm", "mixamorig:RightArm", "mixamorig:RightForeArm", "mixamorig:RightHand",
        "mixamorig:LeftUpLeg", "mixamorig:LeftLeg", "mixamorig:RightUpLeg", "mixamorig:RightLeg"
    };
    for (int i = 0; i < BONE_COUNT; ++i) m_Nodes[i] = body.FindNode(names[i]);
    m_LeftWristNode = body.FindNode("mixamorig:LeftHand");
    m_NeckNode = body.FindNode("mixamorig:Neck");
    body.SetIKFrame(m_Nodes[HIPS], m_Nodes[L_ARM], m_Nodes[R_ARM]);
    body.SetProceduralModelYaw(XM_PI);

    // 腰の補正yawは「腰の静止回転がY軸まわり-90度」の骨の規約用。静止回転が単位のモデル(witch_girl_hair.glb)では足さない
    const XMFLOAT4 hr = body.GetNodeRestRotation(m_Nodes[HIPS]);
    const bool restIsIdentity = (std::fabs(hr.x) + std::fabs(hr.y) + std::fabs(hr.z)) < 0.05f;
    m_HipsYawComp = restIsIdentity ? 0.0f : XM_PIDIV2;
    LOG_INFO("[PlayerPose] hips rest identity=%d, yaw comp=%.2f\n", restIsIdentity ? 1 : 0, m_HipsYawComp);
    return true;
}

void PlayerPose::SetStaffVisible(bool visible)
{
    m_StaffVisible = visible;
    if (m_ClipIdleBase >= 0) m_ClipIdle = (visible || m_ClipIdleNoStaff < 0) ? m_ClipIdleBase : m_ClipIdleNoStaff;
}

// =================================================================
// 更新
// =================================================================
PoseEvents PlayerPose::Update(SkinnedModel& body, const PoseInput& in, const PosePlacement& place)
{
    PoseEvents ev;
    SelectClip(body, in, ev);
    if (body.GetClipCount() == 0) PoseWithoutClips(body, in);
    else                          PoseWithClips(body, in, place);
    body.SetHairWorld(BodyWorld(body, place));   // 髪の揺れ(体の加速度を求めるため)
    body.Update(FRAME);
    return ev;
}

// 状態に合わせてクリップを選んで再生する
void PlayerPose::SelectClip(SkinnedModel& body, const PoseInput& in, PoseEvents& ev)
{
    const PoseParams::Clip& c = params.clip;
    const PoseState st = in.state;
    int clip = -1;
    bool loop = true;
    float speed = 1.0f;
    if (m_ForcedClip >= 0) {
        clip = m_ForcedClip; loop = m_ForcedLoop;
    } else {
        // ジャンプ: 走りアニメーションをベースにプロシージャル制御で跳躍・着地を表現
        if (in.airborne && !m_WasAirborne) {
            m_LandTimer = 0;
            ev.tookOff = true;
        }
        if (!in.airborne && m_WasAirborne) {
            m_LandTimer = (int)params.land.frames;
            ev.landed = true;
        }
        m_WasAirborne = in.airborne;

        // 掴み・回転をやめた瞬間は、タイトルと同じ投げのモーションを出す
        const bool wasHolding = m_PrevState == PoseState::Spinning || m_PrevState == PoseState::Grabbed;
        if (wasHolding && st == PoseState::Idle) m_ThrowTimer = (int)params.throwing.frames;
        m_PrevState = st;
        if (m_ThrowTimer > 0) m_ThrowTimer--;
        // 掴み直し・詠唱・ガード・被弾では投げの残りを打ち切る
        if (st != PoseState::Idle || in.guard || in.hurt) m_ThrowTimer = 0;
        if (m_LandTimer > 0) m_LandTimer--;
        if (m_ParryTimer > 0) m_ParryTimer--;
        if (m_CastFinishTimer > 0) m_CastFinishTimer--;
        if (m_CastBeatTimer > 0) m_CastBeatTimer--;

        if (st == PoseState::Casting) {
            m_CastAnimTime += FRAME;
            if (in.castCombo > m_LastCastCombo) {
                m_CastBeatTimer = (int)params.cast.beatFrames;
                m_CastBeatDir = -m_CastBeatDir;
                ev.castBeat = true;
                m_LastCastCombo = in.castCombo;
            }
        } else {
            m_LastCastCombo = 0;
            m_CastAnimTime = 0.0f;
        }

        const bool guarding = in.guard && st == PoseState::Idle;
        ev.guardStarted = guarding && !m_WasGuarding;
        m_WasGuarding = guarding;

        if (in.hurt) { clip = m_ClipHit; loop = false; }
        else if (st == PoseState::Casting || m_CastFinishTimer > 0) clip = m_ClipIdle;
        else if (guarding || m_ParryTimer > 0) clip = m_ClipIdle;
        else if (in.airborne && m_ClipJump >= 0) clip = m_ClipJump;
        else if (in.airborne && m_ClipRun >= 0) {
            clip = m_ClipRun; speed = c.airSpeed;   // 走りクリップを低速で流し、脚・体幹はプロシージャルで上書き
        }
        else if (in.dashing) { clip = (m_ClipDash >= 0) ? m_ClipDash : m_ClipRun; speed = c.dashSpeed; }
        else if (in.moveSpeed > MOVE_THRESHOLD) {
            clip = m_ClipRun;
            // 動き始め・止まりかけは速度に合わせてゆったり再生し、加速とともに通常テンポへ
            speed = Lerp(c.slowSpeed, c.runSpeed, Clamp(in.moveSpeed / (std::max)(0.001f, c.fullMove), 0.0f, 1.0f));
        }
    }
    if (clip < 0) clip = m_ClipIdle;

    float fade = (clip == m_ClipIdle || clip == m_ClipRun) ? c.fadeMove : c.fadeOther;   // 立ち⇔走りはゆったりつなぐ
    if ((in.guard && st == PoseState::Idle) || m_ParryTimer > 0) fade = c.fadeGuard;
    else if (st == PoseState::Casting || m_CastFinishTimer > 0)  fade = c.fadeCast;
    else if (in.airborne)                                        fade = c.fadeJump;
    body.SetHoldTime(-1.0f);
    body.Play(clip, loop, fade, speed);
    m_Clip = clip;

    Approach(m_IdleTrim, (clip == m_ClipIdle) ? 1.0f : 0.0f, params.ease.idleYaw);
    // 移動で付いた体の傾きは移動側のばねだと戻るのに数秒かかるので、立ち止まったら見た目だけ早く起こす
    const bool standing = st == PoseState::Idle && m_ForcedClip < 0 && in.moveSpeed <= MOVE_THRESHOLD && !in.dashing && !in.airborne;
    Approach(m_TiltScale, standing ? 0.0f : 1.0f, params.ease.tilt);
}

// クリップがあるモデル: 待機中のみ右腕を外へ伸ばし、走行・ジャンプ・着地・ガードは両手IKで杖を構えつつ動きを足す
void PlayerPose::PoseWithClips(SkinnedModel& body, const PoseInput& in, const PosePlacement& place)
{
    const PoseParams& p = params;
    const bool idleState = in.state == PoseState::Idle;
    XMFLOAT3 rot[BONE_COUNT] = {};
    XMFLOAT3 hips(0.0f, 0.0f, 0.0f);
    bool idleGrip = false;

    const bool guarding      = in.guard && idleState;
    const bool parrying      = m_ParryTimer > 0;
    const bool casting       = in.state == PoseState::Casting;
    const bool castFinishing = m_CastFinishTimer > 0 && idleState;
    const bool landing       = m_LandTimer > 0;
    const bool running       = !in.airborne && !guarding && !parrying && !casting && !castFinishing && idleState
                               && (in.moveSpeed > MOVE_THRESHOLD || in.dashing);
    const float landRatio    = (float)m_LandTimer / (std::max)(1.0f, p.land.frames);

    // 掴み・投げ(タイトルと本編で共通。モデルに専用クリップが無いので姿勢を作る)
    const bool grabbing = m_DisplayGrab || in.state == PoseState::Grabbed || in.state == PoseState::Spinning;
    const bool throwAct = grabbing || m_ThrowTimer > 0;
    if (grabbing) m_ThrowK = 0.0f;
    if (m_ThrowTimer > 0) {
        const float t = (std::min)(1.0f, (float)((int)p.throwing.frames - m_ThrowTimer) / (std::max)(1.0f, p.throwing.swingFrames));
        m_ThrowK = t * t * (3.0f - 2.0f * t);
    }
    Approach(m_ThrowArmW, throwAct ? 1.0f : 0.0f, p.ease.throwArm);

    // 両手持ちの進み具合。走りの抱え持ちと両手構えは、待機から入るときは即座に決め、待機へ戻る間は直前の持ち方を保つ
    const bool twoHands = !throwAct && (casting || castFinishing || (idleState && (guarding || parrying || in.airborne || landing || running)));
    const float seconds = (guarding || parrying) ? p.ease.toGuard : ((casting || castFinishing) ? p.ease.toCast : (twoHands ? p.ease.toHold : p.ease.toIdle));
    const float step = FRAME / (std::max)(0.001f, seconds);
    if (twoHands) {
        const float carryTarget = running ? 1.0f : 0.0f;
        m_RunCarry = (m_StaffT <= 0.0f) ? carryTarget : m_RunCarry + (carryTarget - m_RunCarry) * p.ease.carry;
    }
    const float carry = m_RunCarry;
    m_StaffT = twoHands ? (std::min)(1.0f, m_StaffT + step) : (std::max)(0.0f, m_StaffT - step);
    m_StaffBlend = m_StaffT * m_StaffT * (3.0f - 2.0f * m_StaffT);
    const float rb = m_StaffBlend;

    float up = 0.0f, down = 0.0f, landCurve = 0.0f, thrust = 0.0f;
    float castSway = 0.0f, castBob = 0.0f, castBeat = 0.0f, castFin = 0.0f;

    // --- 体と脚の角度 ---
    if (throwAct) {
        // 右腕と胴を動かす。脚は再生中のクリップに足すだけ。腕は下のIK
        idleGrip = true;
        const float twist = Lerp(p.throwing.twistUp, p.throwing.twistFront, m_ThrowK);
        rot[R_HAND] = p.idle.rWrist;
        rot[L_ARM]  = p.throwing.lArm;
        rot[SPINE]  = XMFLOAT3(Lerp(p.throwing.leanUp, p.throwing.leanFront, m_ThrowK), twist, 0.0f);
        rot[HEAD]   = XMFLOAT3(0.0f, p.throwing.headFollow * twist, 0.0f);
        if (m_Clip == m_ClipIdle) {
            rot[L_UPLEG] = p.throwing.lUpLeg;
            rot[L_LEG  ] = p.throwing.lLeg;
            rot[R_UPLEG] = p.throwing.rUpLeg;
            rot[R_LEG  ] = p.throwing.rLeg;
            hips.y = p.throwing.hips;
        }
    } else if (casting) {
        const PoseParams::Cast& c = p.cast;
        castSway = sinf(m_CastAnimTime * c.swayRate);
        castBob  = sinf(m_CastAnimTime * c.bobRate);
        castBeat = Hump(m_CastBeatTimer, c.beatFrames);
        rot[SPINE]   = c.spine;
        rot[SPINE1]  = c.spine1;
        rot[HEAD]    = c.head;
        rot[L_UPLEG] = c.lUpLeg;
        rot[L_LEG]   = c.lLeg;
        rot[R_UPLEG] = c.rUpLeg;
        rot[R_LEG]   = c.rLeg;
        rot[SPINE].x  += c.spineBob * castBob;
        rot[SPINE].y  += c.spineSway * castSway + c.beatTwist * castBeat * m_CastBeatDir;
        rot[SPINE1].y += c.spine1Sway * castSway;
        rot[HEAD].y   += c.headSway * castSway;
        hips.y = c.hips + c.hipsBob * castBob + c.beatHips * castBeat;
    } else if (castFinishing) {
        castFin = Hump(m_CastFinishTimer, p.finish.frames);
        auto swing = [&](const XMFLOAT3& v) { return XMFLOAT3(v.x * castFin, v.y * castFin, v.z); };
        rot[SPINE]   = swing(p.finish.spine);
        rot[SPINE1]  = swing(p.finish.spine1);
        rot[HEAD]    = swing(p.finish.head);
        rot[L_UPLEG] = swing(p.finish.lUpLeg);
        rot[L_LEG]   = swing(p.finish.lLeg);
        rot[R_UPLEG] = swing(p.finish.rUpLeg);
        rot[R_LEG]   = swing(p.finish.rLeg);
        hips.y = p.finish.hips * castFin;
    } else if ((guarding || parrying) && idleState) {
        rot[SPINE]   = p.guard.spine;
        rot[SPINE1]  = p.guard.spine1;
        rot[HEAD]    = p.guard.head;
        rot[L_UPLEG] = p.guard.lUpLeg;
        rot[L_LEG]   = p.guard.lLeg;
        rot[R_UPLEG] = p.guard.rUpLeg;
        rot[R_LEG]   = p.guard.rLeg;
        hips.y = p.guard.hips;
        if (parrying) {
            thrust = Hump(m_ParryTimer, p.guard.parryFrames);
            rot[SPINE].x += p.guard.parryLean * thrust;
            rot[SPINE].y += p.guard.parryTwist * thrust;
        }
    } else if (in.airborne && idleState) {
        // 上半身・頭は前後に振らない(上昇で反り→下降で前のめりになると、うなずいて見える)
        const float jumpT = Clamp(in.velocityY / (std::max)(0.001f, p.jump.speedRange), -1.0f, 1.0f);
        up   = (std::max)(0.0f, jumpT);
        down = (std::max)(0.0f, -jumpT);
        const float apex = 1.0f - fabsf(jumpT);
        auto phase = [&](const XMFLOAT3& v) { return v.x * up + v.y * apex + v.z * down; };
        rot[L_UPLEG] = XMFLOAT3(phase(p.jump.lUpLeg), 0.0f,  p.jump.legOpen);
        rot[L_LEG]   = XMFLOAT3(phase(p.jump.lLeg),   0.0f,  0.0f);
        rot[R_UPLEG] = XMFLOAT3(phase(p.jump.rUpLeg), 0.0f, -p.jump.legOpen);
        rot[R_LEG]   = XMFLOAT3(phase(p.jump.rLeg),   0.0f,  0.0f);
    } else if (!in.airborne && landing && idleState) {
        landCurve = sinf(landRatio * XM_PI);
        rot[L_UPLEG].x += p.land.upLeg * landCurve;
        rot[L_LEG].x   += p.land.leg * landCurve;
        rot[R_UPLEG].x += p.land.upLeg * landCurve;
        rot[R_LEG].x   += p.land.leg * landCurve;
        hips.y = p.land.hips * landCurve;
    } else if (m_Clip == m_ClipIdle && idleState) {
        if (body.HasHairSway()) {
            if (m_StaffVisible) {
                idleGrip = true;                // 右腕は下のIKで柄を握る
                rot[R_HAND] = p.idle.rWrist;
            }
        } else {
            rot[R_ARM]     = XMFLOAT3(-0.22f, 0.0f,  0.38f);
            rot[R_FOREARM] = XMFLOAT3(-0.45f, 0.0f, -0.25f);
        }
        if (m_StaffVisible) {                           // 杖なし(待機クリップのまま)では補正しない
            rot[L_ARM] = p.idle.lArm;
            rot[L_UPLEG] = p.idle.lUpLeg;
            rot[L_LEG  ] = p.idle.lLeg;
            rot[R_UPLEG] = p.idle.rUpLeg;
            rot[R_LEG  ] = p.idle.rLeg;
            hips.y = p.idle.hips;
        }
    } else if (running) {
        rot[SPINE] = XMFLOAT3(p.run.lean, 0.0f, 0.0f);
        rot[HEAD]  = XMFLOAT3(p.run.headPitch, 0.0f, 0.0f);
    }
    if (running) {                                      // 着地中の走り出しでも内股を保つ
        rot[L_UPLEG].x += p.run.thighBack;
        rot[R_UPLEG].x += p.run.thighBack;
        rot[L_UPLEG].z += p.run.legAdduct;
        rot[R_UPLEG].z -= p.run.legAdduct;
        hips.y += p.run.hipsLift;
    }

    // --- クリップの効き具合（走行時は歩幅・上半身の揺れを上品に抑え、空中・ガード時は脚をプロシージャルポーズへ譲る）---
    auto weight = [&](Bone b, float holdW, float runW) {
        body.SetNodeClipWeight(m_Nodes[b], 1.0f + (holdW + (runW - holdW) * carry - 1.0f) * rb);
    };
    const bool overrideLegs = casting || castFinishing || ((guarding || parrying || in.airborne) && idleState);
    // 着地後はクリップの効きを一気に戻さず、着地タイマーに合わせて徐々に戻す(戻る瞬間のがくつき防止)
    float legOv = overrideLegs ? 1.0f : 0.0f;
    if (!overrideLegs && landing && idleState) legOv = landRatio;
    const float upLegHoldW = p.hold.wUpLeg * (1.0f - p.hold.legCut * legOv);
    const float legHoldW   = p.hold.wLeg   * (1.0f - p.hold.legCut * legOv);
    weight(HIPS,       p.hold.wHips,     p.run.wHips);
    weight(SPINE,      p.hold.wSpine,    p.run.wSpine);
    weight(SPINE1,     p.hold.wSpine,    p.run.wSpine);
    weight(SPINE2,     p.hold.wSpine,    p.run.wSpine);
    weight(HEAD,       p.hold.wHead,     p.run.wHead);
    weight(L_SHOULDER, p.hold.wShoulder, p.run.wShoulder);
    weight(R_SHOULDER, p.hold.wShoulder, p.run.wShoulder);
    weight(L_ARM,      0.0f, 0.0f);
    weight(L_FOREARM,  0.0f, 0.0f);
    weight(R_ARM,      0.0f, 0.0f);
    weight(R_FOREARM,  0.0f, 0.0f);
    weight(R_HAND,     1.0f, 0.0f);
    weight(L_UPLEG,    upLegHoldW, p.run.wUpLeg);
    weight(R_UPLEG,    upLegHoldW, p.run.wUpLeg);
    weight(L_LEG,      legHoldW,   p.run.wLeg);
    weight(R_LEG,      legHoldW,   p.run.wLeg);
    const float handW = 1.0f + (1.0f + (0.0f - 1.0f) * carry - 1.0f) * rb;
    body.SetNodeClipWeight(m_LeftWristNode, handW);
    body.SetNodeClipWeight(m_NeckNode, handW);                 // 走りクリップの首は左右に大きく振れる
    if ((in.airborne || landing) && idleState) {               // 空中・着地中はジャンプクリップの首/頭の動き(うなずき)を使わない
        body.SetNodeClipWeight(m_Nodes[HEAD], 0.0f);
        body.SetNodeClipWeight(m_NeckNode, 0.0f);
    }

    // 脚の前後差から走りの位相を取る(右足が前=+1)
    float swingTarget = 0.0f;
    if (running && m_FootNodes[0] >= 0 && m_FootNodes[1] >= 0) {
        const XMMATRIX world = BodyWorld(body, place);
        const XMVECTOR d = XMVectorSubtract((body.GetNodeMatrix(m_FootNodes[1]) * world).r[3],
                                            (body.GetNodeMatrix(m_FootNodes[0]) * world).r[3]);
        const float yaw = place.rotation.y;
        const float ahead = XMVectorGetX(d) * sinf(yaw) + XMVectorGetZ(d) * cosf(yaw);
        swingTarget = Clamp(ahead / (std::max)(0.001f, p.run.footSpread), -1.0f, 1.0f);
    }
    Approach(m_ArmSwing, swingTarget, p.ease.armSwing);

    // --- 走行・ジャンプ・ガード・詠唱時の両腕2ボーンIK ---
    XMFLOAT3 rHand = p.hold.rHand, lHand = p.hold.lHand, rPole = p.hold.rPole, lPole = p.hold.lPole;
    if (casting || castFinishing) {
        const PoseParams::Cast& c = p.cast;
        rHand = c.rHand; lHand = c.lHand; rPole = c.rPole; lPole = c.lPole;
        if (casting) {
            const float beatX = c.beatHandX * castBeat * (float)m_CastBeatDir;
            const float beatY = c.beatHandY * castBeat;
            rHand.x += c.rHandSway * castSway + beatX;
            rHand.y += c.rHandBob * castBob + beatY;
            lHand.x += c.lHandSway * castSway + beatX * c.beatLeft;
            lHand.y += c.lHandBob * castBob + beatY * c.beatLeft;
        } else {
            AddScaled(rHand, p.finish.rHand, castFin);
            AddScaled(lHand, p.finish.lHand, castFin);
        }
    } else if (guarding || parrying) {
        rHand = p.guard.rHand; lHand = p.guard.lHand; rPole = p.guard.rPole; lPole = p.guard.lPole;
        AddScaled(rHand, p.guard.parryRHand, thrust);
        AddScaled(lHand, p.guard.parryLHand, thrust);
    } else {
        const float handOffsetY = p.jump.handUp * up + p.jump.handDown * down + p.land.hand * landCurve;
        rHand.y += handOffsetY;
        lHand.y += handOffsetY;
        // 走りの両手抱えへ。足に合わせて両手(と杖)がまとめて左右に揺れる
        const XMVECTOR sway = XMVectorSet(p.run.handSway * m_ArmSwing, p.run.handBob * (fabsf(m_ArmSwing) - 0.5f), 0.0f, 0.0f);
        auto toRun = [&](XMFLOAT3& v, const XMFLOAT3& base, FXMVECTOR move) {
            XMStoreFloat3(&v, XMVectorLerp(XMLoadFloat3(&v), XMVectorAdd(XMLoadFloat3(&base), move), carry));
        };
        toRun(rHand, p.run.rHand, sway);
        toRun(lHand, p.run.lHand, sway);
        toRun(rPole, p.run.rPole, XMVectorZero());
        toRun(lPole, p.run.lPole, XMVectorZero());
    }
    // 右腕は待機の握りと走り等の構えを rb で受け渡す
    Approach(m_IdleGrip, idleGrip ? 1.0f : 0.0f, p.ease.grip);
    const float rWeight = rb + (1.0f - rb) * m_IdleGrip;
    const float runRate = (rWeight > 0.001f) ? rb / rWeight : 1.0f;
    XMStoreFloat3(&rHand, XMVectorLerp(XMLoadFloat3(&p.idle.rHand), XMLoadFloat3(&rHand), runRate));
    XMStoreFloat3(&rPole, XMVectorLerp(XMLoadFloat3(&p.idle.rPole), XMLoadFloat3(&rPole), runRate));
    if (m_ThrowArmW > 0.001f) {
        const XMVECTOR hand = XMVectorLerp(XMLoadFloat3(&p.throwing.rHandUp), XMLoadFloat3(&p.throwing.rHandFront), m_ThrowK);
        const XMVECTOR pole = XMVectorLerp(XMLoadFloat3(&p.throwing.rPoleUp), XMLoadFloat3(&p.throwing.rPoleFront), m_ThrowK);
        XMStoreFloat3(&rHand, XMVectorLerp(XMLoadFloat3(&rHand), hand, m_ThrowArmW));
        XMStoreFloat3(&rPole, XMVectorLerp(XMLoadFloat3(&rPole), pole, m_ThrowArmW));
    }
    body.SetArmIK(0, m_Nodes[R_ARM], m_Nodes[R_FOREARM], m_Nodes[R_HAND], rHand, rPole, rWeight);
    body.SetArmIK(1, m_Nodes[L_ARM], m_Nodes[L_FOREARM], m_LeftWristNode, lHand, lPole, rb);
    // 走りでは両拳の指の並びを杖の軸に沿わせる(持ち替え途中は両手が交差するので効かせない)
    body.SetGripAlign(m_FistNodes, m_LeftFistNodes, (std::max)(0.0f, (carry - 0.6f) / 0.4f) * rb);

    // --- 骨へ渡す ---
    const float blend = (throwAct || guarding || parrying || casting || castFinishing) ? p.ease.action : ((in.airborne || landing) ? p.ease.air : p.ease.move);
    const float gait = m_ArmSwing * carry * rb;                // 足に合わせて周期的に動く分は、なまらせずにそのまま足す
    for (int i = 0; i < BONE_COUNT; ++i) {
        Approach(m_CurRot[i], rot[i], blend);
        XMFLOAT3 out = m_CurRot[i];
        if (i == HIPS)  out.y += p.run.hipYaw * gait;
        if (i == SPINE) out.y += p.run.twist * gait;
        if (i == HEAD)  out.y += p.run.headYaw * gait;
        if (i == L_LEG) out.x += p.run.heelKick * (std::max)(0.0f,  gait);
        if (i == R_LEG) out.x += p.run.heelKick * (std::max)(0.0f, -gait);
        if (i == HIPS)  out.y += m_HipsYawComp * (1.0f - Lerp(p.hold.wHips, p.run.wHips, carry)) * rb;
        body.SetNodeRotationOffset(m_Nodes[i], out);
    }
    Approach(m_CurHips, hips, blend);
    body.SetNodeTranslationOffset(m_Nodes[HIPS], m_CurHips);
}

// クリップが0件のモデル（witch_girl.glb 等）はプロシージャルにポーズ・アニメを付ける。今のモデルでは通らない
void PlayerPose::PoseWithoutClips(SkinnedModel& body, const PoseInput& in)
{
    m_ProcAnimTime += FRAME;
    XMFLOAT3 targetRot[BONE_COUNT] = {};
    XMFLOAT3 targetHips(0.0f, 0.0f, 0.0f);
    const bool moving = (in.moveSpeed > MOVE_THRESHOLD) || in.dashing;

    if (in.state == PoseState::Casting) {
        // 詠唱ポーズ: 胸を張り左へひねり、右腕で杖を高く斜め前上方へ掲げる
        float pulse = sinf(m_ProcAnimTime * 6.0f);
        targetRot[SPINE]     = XMFLOAT3(-0.06f, -0.20f, 0.0f);
        targetRot[SPINE1]    = XMFLOAT3(-0.05f, -0.12f, 0.0f);
        targetRot[SPINE2]    = XMFLOAT3(-0.04f, -0.08f, 0.0f);
        targetRot[HEAD]      = XMFLOAT3(-0.05f,  0.20f, 0.0f);
        targetRot[R_ARM]     = XMFLOAT3(-1.35f + pulse * 0.04f, -0.15f,  0.35f);
        targetRot[R_FOREARM] = XMFLOAT3(-0.35f,  0.0f,   0.0f);
        targetRot[R_HAND]    = XMFLOAT3(-0.15f,  0.0f,   0.0f);
        targetRot[L_ARM]     = XMFLOAT3( 0.15f,  0.15f,  0.25f);
        targetRot[L_FOREARM] = XMFLOAT3(-0.40f,  0.0f,   0.0f);
        targetRot[L_UPLEG]   = XMFLOAT3(-0.10f,  0.0f,   0.04f);
        targetRot[L_LEG]     = XMFLOAT3( 0.15f,  0.0f,   0.0f);
        targetRot[R_UPLEG]   = XMFLOAT3( 0.12f,  0.0f,  -0.04f);
        targetRot[R_LEG]     = XMFLOAT3( 0.10f,  0.0f,   0.0f);
        targetHips.y = pulse * 0.012f;
    }
    else if (in.state == PoseState::Spinning || in.state == PoseState::Grabbed) {
        // 回転・掴みポーズ: 前傾＋杖を前に構える
        targetRot[SPINE]     = XMFLOAT3( 0.22f, -0.20f, 0.0f);
        targetRot[SPINE1]    = XMFLOAT3( 0.12f, -0.15f, 0.0f);
        targetRot[HEAD]      = XMFLOAT3(-0.20f,  0.20f, 0.0f);
        targetRot[R_ARM]     = XMFLOAT3(-0.55f,  0.25f, -0.40f);
        targetRot[R_FOREARM] = XMFLOAT3(-0.75f, -0.15f,  0.0f);
        targetRot[L_ARM]     = XMFLOAT3( 0.20f,  0.0f,   0.35f);
        targetRot[L_FOREARM] = XMFLOAT3(-0.55f,  0.0f,   0.0f);
        targetRot[L_UPLEG]   = XMFLOAT3(-0.25f,  0.0f,   0.06f);
        targetRot[L_LEG]     = XMFLOAT3( 0.35f,  0.0f,   0.0f);
        targetRot[R_UPLEG]   = XMFLOAT3( 0.20f,  0.0f,  -0.06f);
        targetRot[R_LEG]     = XMFLOAT3( 0.25f,  0.0f,   0.0f);
        targetHips.y = -0.04f;
    }
    else if (in.airborne) {
        // ジャンプポーズ: 両膝を軽く曲げ、両腕を広げて杖を掲げる
        targetRot[SPINE]     = XMFLOAT3( 0.10f, 0.0f, 0.0f);
        targetRot[R_ARM]     = XMFLOAT3(-0.55f, 0.0f, -0.25f);
        targetRot[R_FOREARM] = XMFLOAT3(-0.45f, 0.0f,  0.0f);
        targetRot[L_ARM]     = XMFLOAT3(-0.25f, 0.0f,  0.25f);
        targetRot[L_FOREARM] = XMFLOAT3(-0.40f, 0.0f,  0.0f);
        targetRot[L_UPLEG]   = XMFLOAT3(-0.35f, 0.0f,  0.04f);
        targetRot[L_LEG]     = XMFLOAT3( 0.65f, 0.0f,  0.0f);
        targetRot[R_UPLEG]   = XMFLOAT3(-0.15f, 0.0f, -0.04f);
        targetRot[R_LEG]     = XMFLOAT3( 0.45f, 0.0f,  0.0f);
    }
    else if (moving) {
        // 走り・ダッシュ: 進行方向(+Z)へ前傾し、脚と腕を前後に振る
        float freq = in.dashing ? 14.0f : 10.5f;
        float ph = m_ProcAnimTime * freq;
        float s = sinf(ph);
        float c = cosf(ph);
        float legAmp = in.dashing ? 0.40f : 0.32f;
        targetRot[SPINE]     = XMFLOAT3(in.dashing ? 0.24f : 0.15f, s * 0.06f, 0.0f);
        targetRot[SPINE2]    = XMFLOAT3(0.05f, -s * 0.06f, 0.0f);
        targetRot[HEAD]      = XMFLOAT3(-0.10f, 0.0f, 0.0f);
        targetRot[L_ARM]     = XMFLOAT3( s * 0.55f, 0.0f,  0.55f);
        targetRot[L_FOREARM] = XMFLOAT3(-0.55f,     0.0f,  0.0f);
        targetRot[R_ARM]     = XMFLOAT3(-0.25f - s * 0.15f, 0.0f, -0.45f);
        targetRot[R_FOREARM] = XMFLOAT3(-0.70f,    -0.15f, 0.0f);
        targetRot[L_UPLEG]   = XMFLOAT3(-s * legAmp, 0.0f,  0.02f);
        targetRot[L_LEG]     = XMFLOAT3((std::max)(0.05f,  c * 0.50f + 0.25f), 0.0f, 0.0f);
        targetRot[R_UPLEG]   = XMFLOAT3( s * legAmp, 0.0f, -0.02f);
        targetRot[R_LEG]     = XMFLOAT3((std::max)(0.05f, -c * 0.50f + 0.25f), 0.0f, 0.0f);
        targetHips.y = fabsf(c) * 0.025f - 0.015f;
    }
    else {
        // 待機ポーズ: Aポーズを解消し腕を下ろして杖を前に構え、呼吸で揺れる
        float breath = sinf(m_ProcAnimTime * 2.2f);
        targetRot[SPINE1]    = XMFLOAT3(breath * 0.02f, 0.0f, 0.0f);
        targetRot[SPINE2]    = XMFLOAT3(breath * 0.02f, 0.0f, 0.0f);
        targetRot[L_ARM]     = XMFLOAT3( 0.05f,  0.0f,  0.55f);
        targetRot[L_FOREARM] = XMFLOAT3(-0.25f,  0.0f,  0.10f);
        targetRot[R_ARM]     = XMFLOAT3(-0.20f + breath * 0.02f, 0.0f, -0.50f);
        targetRot[R_FOREARM] = XMFLOAT3(-0.60f, -0.20f, 0.0f);
        targetRot[L_UPLEG]   = XMFLOAT3(0.0f,   0.0f,  0.02f);
        targetRot[R_UPLEG]   = XMFLOAT3(0.0f,   0.0f, -0.02f);
        targetHips.y = breath * 0.008f;
    }

    const float blend = 0.18f;
    for (int i = 0; i < BONE_COUNT; ++i) {
        m_CurRot[i].x += (targetRot[i].x - m_CurRot[i].x) * blend;
        m_CurRot[i].y += (targetRot[i].y - m_CurRot[i].y) * blend;
        m_CurRot[i].z += (targetRot[i].z - m_CurRot[i].z) * blend;
        body.SetNodeRotationOffset(m_Nodes[i], m_CurRot[i]);
    }
    m_CurHips.x += (targetHips.x - m_CurHips.x) * blend;
    m_CurHips.y += (targetHips.y - m_CurHips.y) * blend;
    m_CurHips.z += (targetHips.z - m_CurHips.z) * blend;
    body.SetNodeTranslationOffset(m_Nodes[HIPS], m_CurHips);
}

// =================================================================
// 体と杖を置く場所
// =================================================================
float PlayerPose::BodyScale(const SkinnedModel& body)   { return MODEL_HEIGHT / (std::max)(body.GetBindHeight(), 1.0f); }
float PlayerPose::StaffScale(const SkinnedModel& staff) { return STAFF_HEIGHT / (std::max)(staff.GetBindHeight(), 0.01f); }

XMMATRIX PlayerPose::BodyWorld(const SkinnedModel& body, const PosePlacement& place) const
{
    const float sc = BodyScale(body);
    const float footY = place.position.y - 0.5f * place.bodyHeight;   // キューブの足元 = 地面
    const bool isFootOrigin = (body.GetBindHeight() < 0.5f);
    const float modelCenterY = isFootOrigin ? 0.0f : -body.GetBindCenterY();
    const float worldY = isFootOrigin ? footY : (footY + MODEL_HEIGHT * 0.5f);
    const XMFLOAT3 rot = place.rotation;

    return XMMatrixTranslation(0.0f, modelCenterY, 0.0f)        // 体の中心（または足元）を原点へ
         * XMMatrixScaling(sc, sc, sc)
         * XMMatrixRotationY(XM_PI)
         * XMMatrixRotationY(XMConvertToRadians(Constants::HairSway::IDLE_YAW_TRIM_DEG) * (body.HasHairSway() ? m_IdleTrim : 0.0f))
         * XMMatrixRotationRollPitchYaw(rot.x * m_TiltScale, rot.y, rot.z * m_TiltScale)
         * XMMatrixTranslation(place.position.x, worldY, place.position.z);
}

// 右手ボーンへ杖を付ける（ボーン未検出時は右手概算位置へフォールバック）
XMMATRIX PlayerPose::StaffWorld(const SkinnedModel& body, const SkinnedModel& staff, const PosePlacement& place) const
{
    const PoseParams& p = params;
    const XMMATRIX bodyWorld = BodyWorld(body, place);
    const float sc = (std::max)(BodyScale(body), 0.0001f);
    XMMATRIX handMat = (m_RightHandNode >= 0) ? body.GetNodeMatrix(m_RightHandNode)
                                              : XMMatrixTranslation(0.45f / sc, -0.05f / sc, 0.08f / sc);
    // 髪入りモデルは、握り拳の中心を杖の軸が通る点にする
    if (body.HasHairSway() && HasFist(m_FistNodes)) handMat.r[3] = FistCenter(body, m_FistNodes);
    const XMVECTOR rPos = (handMat * bodyWorld).r[3];
    const XMFLOAT3 rot = place.rotation;

    // 待機時（縦持ち）の目標姿勢
    const XMVECTOR idleQuat = XMQuaternionRotationRollPitchYaw(0.0f, rot.y, 0.0f);
    XMVECTOR idlePos = XMVectorAdd(rPos, XMVectorSet(0.0f, -STAFF_HEIGHT * 0.12f, 0.0f, 0.0f));
    // 待機で手が高い位置にあるモデル(腕を上げて杖を立てて持つ待機アニメ)は、杖の石突きを地面につけ、手の位置を握りにする
    const float footY = place.position.y - 0.5f * place.bodyHeight;
    if (XMVectorGetY(rPos) - footY > STAFF_HEIGHT * 0.55f) {
        idlePos = XMVectorSet(XMVectorGetX(rPos), footY + STAFF_HEIGHT * 0.5f, XMVectorGetZ(rPos), 0.0f);
    }

    // 持って動くときの姿勢(両手持ち。杖の+Y=宝石側は、抱え構えでは左手→右手、走りでは右手→左手)
    XMVECTOR holdQuat = idleQuat;
    if (m_LeftHandNode >= 0 && m_StaffBlend > 0.001f) {
        XMVECTOR lPos = (body.GetNodeMatrix(m_LeftHandNode) * bodyWorld).r[3];
        // 走りでは左手も握り拳の中心を通す
        if (HasFist(m_LeftFistNodes)) {
            lPos = XMVectorLerp(lPos, XMVector3TransformCoord(FistCenter(body, m_LeftFistNodes), bodyWorld), m_RunCarry);
        }
        const XMVECTOR diff = XMVectorSubtract(rPos, lPos);
        if (XMVectorGetX(XMVector3LengthSq(diff)) > 1e-5f) {
            const XMVECTOR fwdRef  = XMVectorSet(sinf(rot.y), 0.0f, cosf(rot.y), 0.0f);
            // 抱え構えと走りで上下の手が入れ替わる。切替の途中は手の位置から向きが決まらないので、目標ポーズの向きでつなぐ
            const XMVECTOR sideRef = XMVectorSet(cosf(rot.y), 0.0f, -sinf(rot.y), 0.0f);
            auto nominalDir = [&](const XMFLOAT3& from, const XMFLOAT3& to) {
                XMVECTOR v = XMVectorScale(sideRef, to.x - from.x);
                v = XMVectorAdd(v, XMVectorSet(0.0f, to.y - from.y, 0.0f, 0.0f));
                return XMVector3Normalize(XMVectorAdd(v, XMVectorScale(fwdRef, to.z - from.z)));
            };
            const XMVECTOR handDir = XMVector3Normalize(diff);   // 左手→右手
            const float holdW = (std::max)(0.0f, (0.4f - m_RunCarry) / 0.4f);
            const float runW  = (std::max)(0.0f, (m_RunCarry - 0.6f) / 0.4f) * m_StaffBlend;
            const XMVECTOR holdDir = XMVector3Normalize(XMVectorLerp(nominalDir(p.hold.lHand, p.hold.rHand), handDir, holdW));
            const XMVECTOR runDir  = XMVector3Normalize(XMVectorLerp(nominalDir(p.run.rHand, p.run.lHand), XMVectorNegate(handDir), runW));
            const XMVECTOR upDir    = XMVector3Normalize(XMVectorLerp(holdDir, runDir, m_RunCarry));
            const XMVECTOR rightDir = XMVector3Normalize(XMVector3Cross(upDir, fwdRef));
            const XMVECTOR fwdDir   = XMVector3Normalize(XMVector3Cross(rightDir, upDir));
            holdQuat = XMQuaternionRotationMatrix(XMMATRIX(
                XMVectorSetW(rightDir, 0.0f),
                XMVectorSetW(upDir,    0.0f),
                XMVectorSetW(fwdDir,   0.0f),
                XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f)));
        }
    }

    // 切替の途中も柄が手から離れないよう、「握り点から杖の中心までの距離」を軸方向に補間する
    const float idleOffset = XMVectorGetY(idlePos) - XMVectorGetY(rPos);
    const float topAboveGrip = Lerp(p.hold.staffTop, p.run.staffTop, m_RunCarry);
    const float offset = idleOffset + (topAboveGrip - STAFF_HEIGHT * 0.5f - idleOffset) * m_StaffBlend;
    XMVECTOR q = XMQuaternionSlerp(idleQuat, holdQuat, m_StaffBlend);
    // 掴み・投げ中は杖を地面に立てず、右手に握ったまま傾ける
    float gripOffset = offset;
    if (m_ThrowArmW > 0.001f) {
        const float pitch = Lerp(p.throwing.staffPitchUp, p.throwing.staffPitchFront, m_ThrowK);
        q = XMQuaternionSlerp(q, XMQuaternionRotationRollPitchYaw(pitch, rot.y, 0.0f), m_ThrowArmW);
        gripOffset += (p.hold.staffTop - STAFF_HEIGHT * 0.5f - offset) * m_ThrowArmW;
    }
    const XMVECTOR pos = XMVectorAdd(rPos, XMVectorScale(XMVector3Rotate(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), q), gripOffset));
    const float staffSc = StaffScale(staff);
    return XMMatrixTranslation(-STAFF_SHAFT_X, -staff.GetBindCenterY(), 0.0f)
         * XMMatrixScaling(staffSc * STAFF_WIDTH, staffSc, staffSc * STAFF_WIDTH)
         * XMMatrixRotationQuaternion(q)
         * XMMatrixTranslationFromVector(pos);
}
