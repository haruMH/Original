#include "pose_editor.h"
#include "editor_renderer.h"
#include "game_constants.h"
#include "ui_parts.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>

using namespace DirectX;
namespace fs = std::filesystem;
namespace PC = Constants::Player;

namespace {
    const char* POSE_DIR    = "Assets/anim/";
    const char* RELEASE_DIR = "x64/Release/Assets/anim/";    // Release のゲームが読む場所
    const char* POSE_FILE   = "player_pose.json";
    const float FPS         = 60.0f;
    const int   WARM_UP     = 60;                            // 動きの前に、立った姿勢へ落ち着かせるコマ数
    const int   PARRY_AT    = 30;                            // パリィで弾くコマ。キーのコマはここから数える
    const int   KEY_END     = PoseParams::Parry::MAX_KEYS;   // m_KeyDrag: 構えに戻り終わる印
    const float RAD_TO_DEG  = 57.29578f;

    enum MotionId { IDLE, RUN, DASH, JUMP, GUARD, PARRY, CAST, FINISH, THROW, MOTION_COUNT };

    struct Motion {
        const char* name;
        int         length;                 // [コマ]
        bool        steady;                 // 同じ動きが続く。ループで姿勢を戻さない
        const char* groups[5];              // この動きに関係する数値
        const char* note;
        int         tracks[2];              // キーを置ける列
    };
    const Motion MOTIONS[MOTION_COUNT] = {
        { "待機",             240, true,  { "idle", "ease" },                  "杖を立てて握る", { TRACK_IDLE, TRACK_NONE } },
        { "走り",             240, true,  { "run", "clip", "ease" },           "通常の移動", { TRACK_RUN, TRACK_NONE } },
        { "走り→ダッシュ",   105, false, { "run", "clip", "ease" },           "30コマ目からダッシュ", { TRACK_DASH, TRACK_NONE } },
        { "ジャンプ→着地",   100, false, { "jump", "land", "hold", "ease" },  "10コマ目で踏み切る", { TRACK_JUMP, TRACK_LAND } },
        { "ガード",           100, false, { "guard", "ease" },                 "10〜70コマ目が構え", { TRACK_GUARD, TRACK_NONE } },
        { "パリィ",           180, false, { "parry", "guard", "ease" },        "30コマ目で弾く。◆ = ポーズを決めたコマ。間は自動でつながる", { TRACK_PARRY, TRACK_NONE } },
        { "詠唱",             180, false, { "cast", "ease" },                  "40コマ目から30コマごとに成功", { TRACK_CAST, TRACK_NONE } },
        { "詠唱→締め",       120, false, { "finish", "cast", "ease" },        "50コマ目で突き出す", { TRACK_FINISH, TRACK_NONE } },
        { "掴み→投げ",       130, false, { "throwing", "ease" },              "10コマ目で掴み、60コマ目で投げる", { TRACK_GRAB, TRACK_THROW } },
    };

    // 引っ張って動かせる体の点
    enum HandleId { R_HAND, L_HAND, R_ELBOW, L_ELBOW, R_KNEE, L_KNEE, R_FOOT, L_FOOT, WAIST,
                    R_THIGH, L_THIGH, L_ARM, SPINE, SPINE1, HEAD,      // この行は回転だけ
                    STAFF, HANDLE_COUNT };
    struct Handle { const char* label; const char* node; int side; };      // side: 1 = 右、-1 = 左
    const Handle HANDLES[HANDLE_COUNT] = {
        { "右手", "mixamorig:RightHand", 1 },    { "左手", "mixamorig:LeftHand", -1 },
        { "右肘", "mixamorig:RightForeArm", 1 }, { "左肘", "mixamorig:LeftForeArm", -1 },
        { "右膝", "mixamorig:RightLeg", 1 },     { "左膝", "mixamorig:LeftLeg", -1 },
        { "右足", "mixamorig:RightFoot", 1 },    { "左足", "mixamorig:LeftFoot", -1 },
        { "腰",   "mixamorig:Hips", 0 },
        { "右の太もも", "mixamorig:RightUpLeg", 1 }, { "左の太もも", "mixamorig:LeftUpLeg", -1 },
        { "左腕",       "mixamorig:LeftArm", -1 },
        { "背骨(下)",   "mixamorig:Spine", 0 },      { "背骨(中)", "mixamorig:Spine1", 0 },
        { "頭",         "mixamorig:Head", 0 },
        { "杖",         nullptr, 0 },                                          // 骨ではない
    };
    const float STAFF_POINT = 0.38f;                             // 杖の点の高さ。中心から先端の宝石のあたりまで(全長に対する割合)
    const ImU32 AXIS_COLORS[3] = { IM_COL32(240, 80, 70, 255), IM_COL32(110, 220, 80, 255), IM_COL32(80, 140, 255, 255) };
    const ImU32 HOT_COLOR      = IM_COL32(255, 230, 80, 255);

    // 回転行列を XMMatrixRotationRollPitchYaw の角度に戻す。同じ姿勢になる角度は複数あるので、近いものを選ぶ
    void ToEuler(const XMMATRIX& rotation, const float near3[3], float out[3])
    {
        XMFLOAT4X4 m;
        XMStoreFloat4x4(&m, rotation);
        const auto closest = [](float a, float base) { return a - XM_2PI * roundf((a - base) / XM_2PI); };
        const float x = asinf((std::clamp)(-m._32, -1.0f, 1.0f));
        if (fabsf(m._32) > 0.9999f) {                            // X が±90度だと Y と Z の区別が無くなるので、Z を保つ
            const float a = atan2f(-m._13, m._11);
            out[0] = closest(x, near3[0]);
            out[1] = closest(x > 0.0f ? a + near3[2] : a - near3[2], near3[1]);
            out[2] = near3[2];
            return;
        }
        const float y = atan2f(m._31, m._33), z = atan2f(m._12, m._22);
        const float a[2][3] = { { x, y, z }, { XM_PI - x, y + XM_PI, z + XM_PI } };
        float best = 1e9f;
        for (const float* e : a) {
            float c[3], d = 0.0f;
            for (int i = 0; i < 3; ++i) { c[i] = closest(e[i], near3[i]); d += fabsf(c[i] - near3[i]); }
            if (d < best) { best = d; for (int i = 0; i < 3; ++i) out[i] = c[i]; }
        }
    }

    // from から to への回転を「軸 × 角度」で返す
    XMVECTOR TurnBetween(const XMMATRIX& from, const XMMATRIX& to)
    {
        XMVECTOR q = XMQuaternionNormalize(XMQuaternionRotationMatrix(XMMatrixTranspose(from) * to));
        if (XMVectorGetW(q) < 0.0f) q = -q;
        const float s = XMVectorGetX(XMVector3Length(q));
        return s < 1e-7f ? XMVectorZero() : XMVectorSetW(q * (2.0f * atan2f(s, XMVectorGetW(q)) / s), 0.0f);
    }

    bool Same(const PoseParams& a, const PoseParams& b) { return memcmp(&a, &b, sizeof(PoseParams)) == 0; }
}

// ワールドの点を画面の位置に直す
struct PoseEditor::Screen {
    XMMATRIX       toClip;
    D3D11_VIEWPORT view;
    XMFLOAT3       eye;
    float          focal;                                        // 1m 先の 1m が何ピクセルか
    bool operator()(FXMVECTOR world, ImVec2& out, float* perMeter = nullptr) const
    {
        const XMVECTOR p = XMVector4Transform(XMVectorSetW(world, 1.0f), toClip);
        const float w = XMVectorGetW(p);
        if (w < 0.05f) return false;
        out = ImVec2(view.TopLeftX + (XMVectorGetX(p) / w * 0.5f + 0.5f) * view.Width, view.TopLeftY + (0.5f - XMVectorGetY(p) / w * 0.5f) * view.Height);
        if (perMeter) *perMeter = focal / w;
        return true;
    }
};

struct PoseEditor::Groups {
    const char *arm = nullptr, *leg = nullptr;
    const char *handGroup = nullptr;                             // 手だけ別のグループのとき
    const char *rHand = "rHand", *lHand = "lHand", *rPole = "rPole", *lPole = "lPole", *hips = "hips";
    const char *staffPos = "staffPos", *staffRot = "staffRot";   // arm のグループの中
    int track = TRACK_NONE, key = -1;                            // key が 0以上なら、この番号のキーの項目を使う
    const std::vector<PoseField>& Fields() const { return key >= 0 ? TrackKeyFields(track, key) : PoseFields(); }
};

int         PoseEditor::MotionCount()          { return MOTION_COUNT; }
int         PoseEditor::TestFrame(int motion)
{
    const PoseParams p;
    return motion == PARRY ? PARRY_AT + (int)p.parry.keys[(int)p.parry.count - 1].frame : 40;      // 振り切った形
}
const char* PoseEditor::MotionName(int motion) { return MOTIONS[motion].name; }

bool PoseEditor::Init(ID3D11Device* device, ID3D11DeviceContext* ctx, float uiScale)
{
    m_Scale = uiScale;
    if (!EditorRenderer::Init(device, ctx) || !m_Pose.Load(m_Body, m_Staff, m_Hat)) return false;
    m_Loaded = m_Pose;

    std::string error;
    std::error_code ec;
    const std::string path = std::string(POSE_DIR) + POSE_FILE;
    if (!fs::exists(path, ec))                    m_Status = "まだ保存していません";
    else if (!LoadPose(path, m_Params, &error))   m_Status = "読めないので初期値を使います: " + error;
    m_Saved   = m_Params;
    m_History = { m_Params };
    m_Ready   = true;
    Restart();
    return true;
}

PoseEditor::~PoseEditor()
{
    m_Body.Release();
    m_Staff.Release();
    EditorRenderer::Uninit();
}

// =================================================================
// 動きの再生
// =================================================================
void PoseEditor::ShowParams() { m_Pose.params = m_ShowSaved ? m_Saved : m_Params; }

void PoseEditor::Restart()
{
    m_Body.ResetPlayback();
    m_Hat.Reset();
    m_Pose = m_Loaded;
    ShowParams();
    m_Place = PosePlacement();
    m_Place.position.y = 0.5f;
    m_VelocityY = m_Pitch = m_PitchVelocity = m_JumpY = 0.0f;
    m_Airborne  = false;
    m_Combo     = 0;
    m_Frame     = 0;
    m_Rest      = 0.0f;
    // 待機と走りは続いている途中から見せる。他は立った状態から始める
    PoseInput in;
    const float speed = (m_Motion == RUN) ? PC::MOVE_SPEED : 0.0f;
    for (int i = 0; i < WARM_UP; ++i) Simulate(in, speed);
}

void PoseEditor::Simulate(const PoseInput& input, float speed)
{
    PoseInput in = input;

    // 前へ進む速さに合わせた体の傾き(ゲームの PlayerMovement と同じ式。歩行の細かい上下動は省く)
    const float target = (std::min)(1.2f, speed / (PC::MOVE_SPEED + 0.001f)) * PC::MOVE_TILT_PITCH;
    m_PitchVelocity = (m_PitchVelocity + (target - m_Pitch) * PC::MOVE_TILT_SPRING_K) * PC::MOVE_TILT_DAMPING;
    m_Pitch        += m_PitchVelocity;

    if (m_Airborne) {
        m_VelocityY -= PC::GRAVITY;
        m_JumpY     += m_VelocityY;
        if (m_JumpY <= 0.0f) { m_JumpY = m_VelocityY = 0.0f; m_Airborne = false; }
    }
    m_Place.position.z += speed;
    m_Place.position.y  = 0.5f * (cosf(m_Pitch) + fabsf(sinf(m_Pitch))) + m_JumpY;   // 傾いた立方体の底が床に触れる高さ
    m_Place.rotation.x  = m_Pitch;

    in.moveSpeed = speed;
    in.airborne  = m_Airborne;
    in.velocityY = m_VelocityY;
    in.castCombo = m_Combo;
    m_Hat.Update(m_Place.position);
    m_Pose.Update(m_Body, in, m_Place);
}

void PoseEditor::Tick()
{
    PoseInput in;
    float     speed = 0.0f;
    const int f = m_Frame;
    switch (m_Motion) {
    case RUN:
        speed = PC::MOVE_SPEED;
        break;
    case DASH:
        in.dashing = f >= 30 && f < 30 + PC::DASH_DURATION;
        speed = in.dashing ? PC::DASH_SPEED : (f < 85 ? PC::MOVE_SPEED : 0.0f);
        break;
    case JUMP:
        if (f == 10) { m_Airborne = true; m_VelocityY = PC::JUMP_VELOCITY; }
        break;
    case GUARD:
        in.guard = f >= 10 && f < 70;
        break;
    case PARRY:
        in.guard = f >= 10 && f < 150;
        if (f == PARRY_AT) m_Pose.StartParry();
        break;
    case CAST:
        if (f >= 10 && f < 160) in.state = PoseState::Casting;
        if (f >= 40 && f < 160 && (f - 40) % 30 == 0) ++m_Combo;
        break;
    case FINISH:
        if (f >= 5 && f < 50) in.state = PoseState::Casting;
        if (f == 50) m_Pose.StartCastFinish();
        break;
    case THROW:
        if (f >= 10 && f < 60) in.state = PoseState::Grabbed;
        break;
    default:
        break;
    }
    Simulate(in, speed);
    ++m_Frame;
}

void PoseEditor::Seek(int frame)
{
    const auto start = std::chrono::steady_clock::now();
    Restart();
    frame = (std::clamp)(frame, 0, MOTIONS[m_Motion].length);
    while (m_Frame < frame) Tick();
    m_SeekMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void PoseEditor::SelectMotion(int motion)
{
    m_Motion   = motion;
    m_Selected = -1;
    Restart();
}

bool PoseEditor::CheckPose() const
{
    std::vector<XMFLOAT4X4> bones;
    m_Body.CaptureBones(bones);
    if (bones.empty()) return false;
    for (const XMFLOAT4X4& b : bones) for (int i = 0; i < 16; ++i) if (!std::isfinite((&b.m[0][0])[i])) return false;
    return true;
}

// =================================================================
// 保存と履歴
// =================================================================
bool PoseEditor::IsDirty() const { return !Same(m_Params, m_Saved); }

bool PoseEditor::Save()
{
    std::error_code ec;
    std::string error;
    fs::create_directories(POSE_DIR, ec);
    if (!SavePose(std::string(POSE_DIR) + POSE_FILE, m_Params, &error)) { m_Status = "保存できません: " + error; return false; }
    m_Saved  = m_Params;
    m_Status = std::string(POSE_FILE) + " を保存しました";
    if (fs::exists("x64/Release/Assets", ec)) {
        fs::create_directories(RELEASE_DIR, ec);
        if (!SavePose(std::string(RELEASE_DIR) + POSE_FILE, m_Params, &error)) m_Status += "(Release フォルダへの書き込みは失敗)";
    }
    return true;
}

void PoseEditor::StepHistory(int step)
{
    if (!CanStep(step) || IsDragging()) return;
    m_HistoryPos += step;
    m_Params = m_History[m_HistoryPos];
}

// =================================================================
// 描画
// =================================================================
void PoseEditor::ResetCamera(PreviewScene& scene)
{
    scene.ResetCamera();
    scene.SetAngle(XM_PI - 0.6f, 0.12f);                     // プレイヤーは奥(+Z)を向くので、斜め前から見る
    scene.Frame(XMFLOAT3(0.0f, 0.95f, 0.0f), 1.05f);
}

void PoseEditor::Draw(const PreviewScene& scene, float aspect)
{
    const XMFLOAT3 eye = scene.EyePosition();
    if (!m_Ready || !EditorRenderer::Begin(scene.View(), scene.Projection(aspect), eye)) return;

    const float    bodyScale = PlayerPose::BodyScale(m_Body);
    const XMMATRIX body      = m_Pose.BodyWorld(m_Body, m_Place);
    const XMMATRIX staff     = m_Pose.StaffWorld(m_Body, m_Staff, m_Place);
    const float    dist      = XMVectorGetX(XMVector3Length(XMLoadFloat3(&eye) - XMLoadFloat3(&m_Place.position)));
    const float    outline   = (std::clamp)(dist / 3.5f, 0.25f, 1.0f);      // 近いときは輪郭線を細くする(ゲームと同じ)
    for (int pass : { 0, 2 }) {                                             // 0 = 本体、2 = 輪郭線
        m_Body.Draw(body, pass, 0.005f * outline / (std::max)(bodyScale, 0.0001f));
        m_Hat.Draw(m_Body, body, bodyScale, pass);
        if (m_Pose.HasStaff()) m_Staff.Draw(staff, pass, 0.004f * outline / (std::max)(PlayerPose::StaffScale(m_Staff), 0.0001f));
    }
    EditorRenderer::End();
}

// =================================================================
// 体の点を矢印で動かす
// =================================================================
int         PoseEditor::HandleCount()          { return HANDLE_COUNT; }
const char* PoseEditor::HandleName(int handle) { return HANDLES[handle].label; }

bool PoseEditor::FindGroups(Groups& g) const
{
    const int f = m_Frame;
    if (Editing()) {
        const int track = CurrentTrack();
        if (track != TRACK_NONE) {
            // キーの無いコマでは、触ったときに EnsureKey で作る。それまでは、作られる番号を入れておく
            g.arm = g.leg = "key";
            g.track = track;
            g.key   = CurrentKey();
            if (g.key < 0) {
                if (!CanAddKey()) return false;
                g.key = 0;
                while (g.key < Count(track) && Keys(track)[g.key].frame < CurrentTime()) ++g.key;
            }
            if (track == TRACK_IDLE || track == TRACK_GRAB || track == TRACK_THROW) { g.lHand = "lArm"; g.lPole = nullptr; }
            return true;
        }
        if (m_Motion != PARRY) return false;
    }
    switch (m_Motion) {
    case IDLE: g.arm = g.leg = "idle"; g.lHand = "lArm"; g.lPole = nullptr; break;
    case DASH: if (f >= 85) return false;                 // 止まりかけ
    case RUN:  g.arm = g.leg = "run"; g.hips = "hipsLift"; break;
    case JUMP:
        if (f < 18) return false;
        if (m_Airborne)                                       { g.arm = "hold"; g.leg = "jump"; g.hips = nullptr; }
        else if (f < 56 + (int)m_Params.land.frames - 3)      { g.arm = "hold"; g.leg = "land"; }
        else return false;
        break;
    case GUARD: if (f < 14 || f > 70) return false; g.arm = g.leg = "guard"; break;
    case PARRY: {
        if (f < 14 || f > 150) return false;
        g.arm = g.leg = "guard";
        break;
    }
    case CAST: if (f < 14 || f > 160) return false; g.arm = g.leg = "cast"; break;
    case FINISH:
        if (f < 9) return false;
        g.arm = g.leg = "cast";
        if (f > 50) {
            if (f < 53 || f > 47 + (int)m_Params.finish.frames) return false;
            g.handGroup = g.leg = "finish";
        }
        break;
    case THROW:
        if (f < 14) return false;
        g.arm = g.leg = "throwing"; g.lHand = "lArm"; g.lPole = nullptr;
        if (f <= 60) { g.rHand = "rHandUp"; g.rPole = "rPoleUp"; g.staffPos = "staffPosUp"; g.staffRot = "staffRotUp"; }
        else if (f < 60 + (int)m_Params.throwing.swingFrames || f > 56 + (int)m_Params.throwing.frames) return false;
        else { g.rHand = "rHandFront"; g.rPole = "rPoleFront"; g.staffPos = "staffPosFront"; g.staffRot = "staffRotFront"; }
        break;
    }
    return true;
}

int PoseEditor::FindSlots(int handle, Slot out[6]) const
{
    Groups g;
    if (!FindGroups(g)) return 0;
    const char *arm = g.arm, *leg = g.leg;

    int n = 0;
    const auto add = [&](const char* group, const char* key, int first, int last) {
        if (!group || !key) return;
        for (const PoseField& field : g.Fields()) {
            if (strcmp(field.group, group) != 0 || strcmp(field.key, key) != 0) continue;
            for (int i = first; i <= (std::min)(last, field.Count() - 1); ++i) out[n++] = { &field, i };
        }
    };
    const bool jump = leg && strcmp(leg, "jump") == 0, land = leg && strcmp(leg, "land") == 0;
    const bool left = handle == L_KNEE || handle == L_FOOT;
    switch (handle) {
    case R_HAND:  add(g.handGroup ? g.handGroup : arm, g.rHand, 0, 2); break;
    case L_HAND:  add(g.handGroup ? g.handGroup : arm, g.lHand, 0, 2); break;
    case R_ELBOW: add(arm, g.rPole, 0, 2); break;
    case L_ELBOW: add(arm, g.lPole, 0, 2); break;
    case WAIST:   add(leg, g.hips, 0, 0); add(leg, "hipsSide", 0, 0); add(leg, "hipsFront", 0, 0); break;
    case STAFF:   if (m_Pose.HasStaff()) add(arm, g.staffPos, 0, 2); break;
    case R_KNEE: case L_KNEE:
        if (land)      add(leg, "upLeg", 0, 0);
        else if (jump) add(leg, left ? "lUpLeg" : "rUpLeg", 0, 2);
        else {                                        // Y(ひねり)は膝の位置をほとんど変えないので触らない
            add(leg, left ? "lUpLeg" : "rUpLeg", 0, 0);
            add(leg, left ? "lUpLeg" : "rUpLeg", 2, 2);
        }
        break;
    case R_FOOT: case L_FOOT:                         // 膝を止めたまま、膝から下を振る。腰を動かした姿勢では脚が自動で曲がり直すので、太ももも合わせる
        if (land)      { add(leg, "upLeg", 0, 0); add(leg, "leg", 0, 0); }
        else if (jump) { add(leg, left ? "lUpLeg" : "rUpLeg", 0, 2); add(leg, left ? "lLeg" : "rLeg", 0, 2); }
        else {
            add(leg, left ? "lUpLeg" : "rUpLeg", 0, 0);
            add(leg, left ? "lUpLeg" : "rUpLeg", 2, 2);
            add(leg, left ? "lLeg" : "rLeg", 0, 0);
            add(leg, left ? "lLeg" : "rLeg", 2, 2);
        }
        break;
    }
    return n;
}

XMVECTOR PoseEditor::HandlePoint(int handle) const
{
    if (handle == STAFF) return XMVector3TransformCoord(XMVectorSet(0.0f, m_Staff.GetBindCenterY() + m_Staff.GetBindHeight() * STAFF_POINT, 0.0f, 1.0f), m_Pose.StaffWorld(m_Body, m_Staff, m_Place));
    const XMMATRIX body = m_Pose.BodyWorld(m_Body, m_Place);
    XMFLOAT3 hand;
    // 手は、腕が届かないときも動かせるよう目標のほうを使う
    if (!m_Rotate && (handle == R_HAND || handle == L_HAND) && m_Body.GetArmTarget(handle == R_HAND ? 0 : 1, hand)) return XMVector3TransformCoord(XMLoadFloat3(&hand), body);
    return (m_Body.GetNodeMatrix(m_Body.FindNode(HANDLES[handle].node)) * body).r[3];
}

XMVECTOR PoseEditor::DragWeight() const
{
    XMFLOAT3 hand;
    const bool joint = (m_Selected == L_HAND && !m_Body.GetArmTarget(1, hand))      // 待機と投げの左手は、腕の角度で動く
                    || m_Selected == R_ELBOW || m_Selected == L_ELBOW || m_Selected == R_KNEE || m_Selected == L_KNEE
                    || HeldKnee() >= 0;
    if (!joint || m_DragAxis < 0 || m_DragAxis > 2) return XMVectorSplatOne();
    // 膝を上げるときは、横に開くより前へ出るほうが自然
    const bool knee = m_Selected == R_KNEE || m_Selected == L_KNEE;
    return XMVectorSetByIndex(XMVectorSet(knee ? 0.6f : 0.1f, 0.1f, 0.1f, 1.0f), 1.0f, m_DragAxis);
}

// 足を動かす間、その場に止めておく膝。他の点と、Shift で脚ごと動かす間は -1
int PoseEditor::HeldKnee() const { return m_FreeKnee ? -1 : m_Selected == R_FOOT ? R_KNEE : m_Selected == L_FOOT ? L_KNEE : -1; }

void PoseEditor::HoldKnee()
{
    if (HeldKnee() >= 0) XMStoreFloat3(&m_KneeHold, HandlePoint(HeldKnee()));
}

// 目標とのずれ。前の3つが選んだ点、後ろの3つが止めておく膝。大きさを返す
float PoseEditor::DragError(float out[6]) const
{
    const float KNEE_WEIGHT = 10.0f;                             // 足が届かなくても、膝が引っ張られない強さ
    XMVECTOR e = (XMLoadFloat3(&m_DragTarget) - HandlePoint(m_Selected)) * DragWeight();
    XMVECTOR k = HeldKnee() >= 0 ? (XMLoadFloat3(&m_KneeHold) - HandlePoint(HeldKnee())) * KNEE_WEIGHT : XMVectorZero();
    float sum = 0.0f;
    for (int i = 0; i < 6; ++i) {
        out[i] = XMVectorGetByIndex(i < 3 ? e : k, i % 3);
        sum += out[i] * out[i];
    }
    return sqrtf(sum);
}

// 数値を少しずつ動かして、ずれ e がどれだけ減るかを調べ(ヤコビ行列 J)、
// ずれを減らす変化量 dp = (J^T J + λ^2 I)^-1 J^T e を足す(減衰付き最小二乗法)。
// 骨の付き方や動きのなめらかさを式にしなくても、どの点でも同じやり方で逆算できる
bool PoseEditor::SolveDrag()
{
    Slot slots[6];
    const int n = FindSlots(m_Selected, slots);
    // 肘・膝・足は骨の長さで動ける場所が決まり、矢印のとおりに真っすぐは動けない。
    // 矢印の向きのずれを優先し、他の向きへ曲がって逃げるのを許す(DragWeight)
    float e[6];
    const float error = DragError(e);
    if (n == 0 || error < 0.0005f) return false;

    const PoseParams before = m_Params;
    float column[6][6];
    for (int i = 0; i < n; ++i) {
        float& v = slots[i].field->Get(m_Params)[slots[i].axis];
        const float h = v + 0.02f > slots[i].field->max ? -0.02f : 0.02f;
        v += h;
        Seek(m_Frame);
        float moved[6];
        DragError(moved);
        for (int r = 0; r < 6; ++r) column[i][r] = (e[r] - moved[r]) / h;
        m_Params = before;
    }

    // 連立方程式を掃き出し法で解く。a は正定値なので、行の入れ替えは要らない
    float a[6][7];
    for (int i = 0; i < n; ++i) for (int j = 0; j <= n; ++j) {
        a[i][j] = i == j ? 1e-4f : 0.0f;                         // λ^2。大きいほど安定するが遅い
        for (int r = 0; r < 6; ++r) a[i][j] += column[i][r] * (j < n ? column[j][r] : e[r]);
    }
    for (int i = 0; i < n; ++i) for (int k = i + 1; k < n; ++k) {
        const float f = a[k][i] / a[i][i];
        for (int j = i; j <= n; ++j) a[k][j] -= f * a[i][j];
    }
    float step[6], largest = 0.0f;
    for (int i = n - 1; i >= 0; --i) {
        step[i] = a[i][n];
        for (int j = i + 1; j < n; ++j) step[i] -= a[i][j] * step[j];
        step[i] /= a[i][i];
        largest = (std::max)(largest, fabsf(step[i]));
    }
    // 1回で動かしすぎない。近づかなければ小さくして試し、それでも駄目なら届かない場所なので変えない
    float rate = largest > 0.5f ? 0.5f / largest : 1.0f;
    for (int attempt = 0; attempt < 2; ++attempt, rate *= 0.25f) {
        for (int i = 0; i < n; ++i) {
            const PoseField& field = *slots[i].field;
            float& v = field.Get(m_Params)[slots[i].axis];
            v = (std::clamp)(v + step[i] * rate, field.min, field.max);
        }
        Seek(m_Frame);
        float next[6];
        if (DragError(next) < error - 1e-5f) return true;
        m_Params = before;
    }
    Seek(m_Frame);
    return false;
}

float PoseEditor::TryDrag(int handle, int axis, float distance, bool freeKnee)
{
    Slot slots[6];
    if (FindSlots(handle, slots) == 0) return -1.0f;
    if (!EnsureKey()) return -1.0f;
    m_Selected = handle;
    m_DragAxis = axis;
    m_FreeKnee = freeKnee;
    XMStoreFloat3(&m_DragTarget, HandlePoint(handle) + XMVectorSetByIndex(XMVectorZero(), distance, axis));
    HoldKnee();
    for (int i = 0; i < 12 && SolveDrag(); ++i) {}
    const float rest = XMVectorGetX(XMVector3Length((XMLoadFloat3(&m_DragTarget) - HandlePoint(handle)) * DragWeight()));
    m_Selected = m_DragAxis = -1;
    m_FreeKnee = false;
    return rest;
}

// =================================================================
// 骨を輪で回す
// =================================================================
void PoseEditor::FindRings(int handle, Ring out[3]) const
{
    for (int i = 0; i < 3; ++i) out[i] = Ring();
    Groups g;
    if (!FindGroups(g) || !g.leg) return;

    const auto find = [&](const char* group, const char* key) -> const PoseField* {
        for (const PoseField& f : g.Fields()) if (strcmp(f.group, group) == 0 && strcmp(f.key, key) == 0) return &f;
        return nullptr;
    };
    // 3軸の角度の項目は輪を3つ、1つの角度だけの項目は対応する軸の輪を1つ出す
    const auto all = [&](const char* key, const char* group = nullptr) {
        const PoseField* f = find(group ? group : g.leg, key);
        if (f && f->unit == PoseUnit::Rotation) for (int i = 0; i < 3; ++i) { out[i].count = 1; out[i].euler = true; out[i].slots[0] = { f, i }; }
    };
    const auto one = [&](int axis, const char* key) {
        const PoseField* f = find(g.leg, key);
        for (int i = 0; f && i < f->Count(); ++i) out[axis].slots[out[axis].count++] = { f, i };
    };
    const bool left = handle == L_THIGH || handle == L_KNEE || handle == L_FOOT;
    const bool run = g.key < 0 && (m_Motion == RUN || m_Motion == DASH);
    switch (handle) {
    case R_THIGH: case L_THIGH:
        if (run) { one(0, "thighBack"); one(2, "legAdduct"); }
        else if (strcmp(g.leg, "land") == 0)     one(0, "upLeg");
        else if (strcmp(g.leg, "jump") == 0)     { one(0, left ? "lUpLeg" : "rUpLeg"); one(2, "legOpen"); }
        else                                     all(left ? "lUpLeg" : "rUpLeg");
        break;
    case R_KNEE: case L_KNEE:
        if (run) one(0, "heelKick");
        else if (strcmp(g.leg, "land") == 0)     one(0, "leg");
        else if (strcmp(g.leg, "jump") == 0)     one(0, left ? "lLeg" : "rLeg");
        else                                     all(left ? "lLeg" : "rLeg");
        break;
    case SPINE:
        if (run) one(0, "lean");
        else if (m_Motion == THROW && g.key < 0)             { one(0, m_Frame <= 60 ? "leanUp" : "leanFront"); one(1, m_Frame <= 60 ? "twistUp" : "twistFront"); }
        else                                     all("spine");
        break;
    case HEAD:
        if (run) one(0, "headPitch");
        else                                     all("head");
        break;
    case SPINE1: all("spine1"); break;
    case L_ARM:  if (g.key < 0 || strcmp(g.lHand, "lArm") == 0) all("lArm");   break;
    case R_HAND: all("rWrist"); break;                          // 待機だけ。投げでも同じ値を使うので、投げには出さない
    case R_FOOT: case L_FOOT: all(left ? "lFoot" : "rFoot"); break;
    case WAIST:  all("hipsRot"); break;
    case STAFF:  if (m_Pose.HasStaff() && g.staffRot) all(g.staffRot, g.arm); break;
    default: break;
    }
}

XMVECTOR PoseEditor::RingCenter() const { return m_Selected == STAFF ? m_Pose.StaffGrip(m_Body, m_Place) : HandlePoint(m_Selected); }

XMMATRIX PoseEditor::HandleRotation(int handle) const
{
    XMMATRIX m = handle == STAFF ? m_Pose.StaffWorld(m_Body, m_Staff, m_Place) : m_Body.GetNodeMatrix(m_Body.FindNode(HANDLES[handle].node)) * m_Pose.BodyWorld(m_Body, m_Place);
    for (int i = 0; i < 3; ++i) m.r[i] = XMVector3Normalize(XMVectorSetW(m.r[i], 0.0f));
    m.r[3] = g_XMIdentityR3;
    return m;
}

// 骨は、動きのなめらかさや山なりの動きのぶん、数値どおりには回らないことがある。
// 実際に少し動かして、回る向きと量を調べる
void PoseEditor::MeasureRings()
{
    if (m_RingHandle == m_Selected && m_RingMotion == m_Motion && m_RingFrame == m_Frame && Same(m_RingParams, m_Params)) return;   // 前に調べたまま変わっていない
    const float H = 0.05f;
    const PoseParams original = m_Params;
    EnsureKey();                                                 // キーの無いコマでは、仮に作って調べる
    const PoseParams work = m_Params;
    FindRings(m_Selected, m_Rings);
    m_RingHandle = m_Selected;
    m_RingMotion = m_Motion;
    m_RingFrame  = m_Frame;
    m_RingParams = original;
    m_DragParams = work;
    Seek(m_Frame);
    const XMMATRIX base = HandleRotation(m_Selected);
    for (int axis = 0; axis < 3; ++axis) {
        Ring& ring = m_Rings[axis];
        XMVECTOR dir = XMVectorZero();
        float total = 0.0f;
        for (int i = 0; i < ring.count; ++i) {
            float h = H;
            if (ring.euler) {
                ring.gain[0] = 1.0f;
                Turn(axis, H);                                   // 中で Seek する
            } else {
                float& v = ring.slots[i].field->Get(m_Params)[ring.slots[i].axis];
                if (v + H > ring.slots[i].field->max) h = -H;
                v += h;
                Seek(m_Frame);
            }
            const XMVECTOR turned = TurnBetween(base, HandleRotation(m_Selected)) / h;
            const float amount = XMVectorGetX(XMVector3Length(turned));
            ring.gain[i] = amount;
            total += amount * amount;
            dir   += turned;                                     // 1つの輪の数値は、どれも同じ軸で回る
            m_Params = work;
        }
        if (total < 0.3f * 0.3f) { ring.count = 0; continue; }   // このコマではほとんど効かない
        XMStoreFloat3(&ring.dir, XMVector3Normalize(dir));
    }
    m_Params = original;
    Seek(m_Frame);
}

void PoseEditor::Turn(int axis, float angle)
{
    const Ring& ring = m_Rings[axis];
    PoseParams next = m_DragParams;
    if (ring.euler) {
        const PoseField& f = *ring.slots[0].field;
        const float* v = f.Get(m_DragParams);
        const XMVECTOR AXES[3] = { g_XMIdentityR0, g_XMIdentityR1, g_XMIdentityR2 };
        const XMMATRIX turned = XMMatrixRotationRollPitchYaw(v[0], v[1], v[2]) * XMMatrixRotationAxis(AXES[axis], angle / ring.gain[0]);
        float* out = f.Get(next);
        ToEuler(turned, f.Get(m_Params), out);
        for (int i = 0; i < 3; ++i) {
            if (out[i] > f.max) out[i] -= XM_2PI;
            if (out[i] < f.min) out[i] += XM_2PI;
        }
    } else {
        float total = 0.0f;
        for (int i = 0; i < ring.count; ++i) total += ring.gain[i] * ring.gain[i];
        for (int i = 0; i < ring.count; ++i) {                   // よく効いている数値ほど大きく動かす
            const PoseField& f = *ring.slots[i].field;
            float& v = f.Get(next)[ring.slots[i].axis];
            v = (std::clamp)(v + angle * ring.gain[i] / total, f.min, f.max);
        }
    }
    if (Same(next, m_Params)) return;
    m_Params = next;
    Seek(m_Frame);
}

float PoseEditor::TryTurn(int handle, int axis, float angle)
{
    m_Selected = handle;
    MeasureRings();
    m_Selected = -1;
    if (m_Rings[axis].count == 0 || !EnsureKey()) return -1.0f;
    m_DragParams = m_Params;
    const XMMATRIX before = HandleRotation(handle);
    Turn(axis, angle);
    return XMVectorGetX(XMVector3Length(TurnBetween(before, HandleRotation(handle)) - XMLoadFloat3(&m_Rings[axis].dir) * angle));
}

int PoseEditor::UpdateRings(const Screen& screen, bool canPick, bool& onRing)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (IsDragging() && !m_DragMoved) {
        // まだ触っただけ
    } else if (IsDragging()) {
        const float move = (io.MousePos.x - m_DragMouse[0]) * m_DragTangent[0] + (io.MousePos.y - m_DragMouse[1]) * m_DragTangent[1];
        m_TurnAngle = move / (75.0f * m_Scale);                  // 輪の上を動かした長さ = 半径 × 角度
        Turn(m_DragAxis, m_TurnAngle);
    } else {
        MeasureRings();
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const XMVECTOR center = RingCenter();
    ImVec2 origin;
    float  perMeter = 1.0f;
    if (!screen(center, origin, &perMeter)) return -1;
    const float    radius = 75.0f * m_Scale / perMeter;
    const XMVECTOR toEye  = XMVector3Normalize(XMLoadFloat3(&screen.eye) - center);

    const int N = 64;
    ImVec2 at[3][N + 1];
    bool   front[3][N + 1] = {};
    float  nearest = 7.0f * m_Scale;
    int    hot = -1;
    float  tangent[2] = {};
    for (int axis = 0; axis < 3; ++axis) {
        if (m_Rings[axis].count == 0) continue;
        const XMVECTOR dir = XMLoadFloat3(&m_Rings[axis].dir);
        const XMVECTOR u = XMVector3Normalize(XMVector3Cross(dir, fabsf(XMVectorGetY(dir)) < 0.9f ? g_XMIdentityR1 : g_XMIdentityR0));
        const XMVECTOR v = XMVector3Cross(dir, u);
        for (int i = 0; i <= N; ++i) {
            const float a = XM_2PI * i / N;
            const XMVECTOR r = u * cosf(a) + v * sinf(a);
            screen(center + r * radius, at[axis][i]);
            front[axis][i] = XMVectorGetX(XMVector3Dot(r, toEye)) > -0.05f;
            if (!canPick || !front[axis][i]) continue;           // 体の奥を通る側はつかめない
            const float d = hypotf(io.MousePos.x - at[axis][i].x, io.MousePos.y - at[axis][i].y);
            ImVec2 tip;
            if (d >= nearest || !screen(center + (r + XMVector3Cross(dir, r) * 0.1f) * radius, tip)) continue;
            const float x = tip.x - at[axis][i].x, y = tip.y - at[axis][i].y, len = hypotf(x, y);
            if (len < 2.5f * m_Scale) continue;                  // 画面の奥行き方向に回る所は、動かす向きが決まらない
            nearest = d;
            hot = axis;
            tangent[0] = x / len;
            tangent[1] = y / len;
        }
    }
    onRing = hot >= 0;
    if (hot >= 0) { m_DragTangent[0] = tangent[0]; m_DragTangent[1] = tangent[1]; }

    for (int axis = 0; axis < 3; ++axis) {
        if (m_Rings[axis].count == 0 || (IsDragging() && m_DragAxis != axis)) continue;   // 回している間は、その輪だけ見せる
        const bool active = m_DragAxis == axis || hot == axis;
        for (int i = 0; i < N; ++i) {
            const ImU32 color = active ? HOT_COLOR : AXIS_COLORS[axis];
            const bool  near_ = front[axis][i] && front[axis][i + 1];
            dl->AddLine(at[axis][i], at[axis][i + 1], near_ ? color : (color & ~IM_COL32_A_MASK) | (70u << IM_COL32_A_SHIFT), (near_ ? (active ? 4.0f : 3.0f) : 1.5f) * m_Scale);
        }
    }
    if (IsDragging()) {
        char text[64];
        snprintf(text, sizeof(text), "%s  %+.1f°", HANDLES[m_Selected].label, m_TurnAngle * RAD_TO_DEG);
        const ImVec2 p(origin.x + 88.0f * m_Scale, origin.y - 88.0f * m_Scale), size = ImGui::CalcTextSize(text);
        dl->AddRectFilled(ImVec2(p.x - 6.0f, p.y - 4.0f), ImVec2(p.x + size.x + 6.0f, p.y + size.y + 4.0f), IM_COL32(0, 0, 0, 170), 4.0f);
        dl->AddText(p, HOT_COLOR, text);
    }
    return hot;
}

void PoseEditor::UpdateHandles(const PreviewScene& scene, const D3D11_VIEWPORT& view)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsMouseDown(0) || m_ShowSaved) m_DragAxis = -1;
    if (!m_ShowHandles) { m_Selected = m_DragAxis = -1; return; }
    if (m_FreeKnee && !io.KeyShift) { m_FreeKnee = false; HoldKnee(); }          // 途中で離したら、今の膝の位置で止める
    m_FreeKnee = io.KeyShift;

    const XMMATRIX camera = scene.View(), projection = scene.Projection(view.Width / view.Height);
    const Screen   project{ camera * projection, view, scene.EyePosition(), XMVectorGetY(projection.r[1]) * view.Height * 0.5f };
    const XMVECTOR AXES[3] = { g_XMIdentityR0, g_XMIdentityR1, g_XMIdentityR2 };  // プレイヤーは +Z を向くので、X=右 Y=上 Z=前

    if (IsDragging() && !m_DragMoved && hypotf(io.MousePos.x - m_DragMouse[0], io.MousePos.y - m_DragMouse[1]) > 2.0f) {
        m_DragMoved = true;
        if (!EnsureKey()) m_DragAxis = -1;                                       // キーの無いコマなら、ここで作る
        m_DragParams = m_Params;
    }
    // 動かしている間: マウスの動きを目標の位置に直して、数値を逆算する
    if (IsDragging() && m_DragMoved && !m_Rotate) {
        const XMVECTOR start = XMLoadFloat3(&m_DragStart);
        const float dx = io.MousePos.x - m_DragMouse[0], dy = io.MousePos.y - m_DragMouse[1];
        ImVec2 origin, tip;
        float  perMeter = 1.0f;
        if (project(start, origin, &perMeter)) {
            if (m_DragAxis == 3) {
                const XMMATRIX inv = XMMatrixInverse(nullptr, camera);            // 行 = カメラの右・上の向き
                XMStoreFloat3(&m_DragTarget, start + (inv.r[0] * dx - inv.r[1] * dy) / perMeter);
            } else if (project(start + AXES[m_DragAxis] * 0.1f, tip)) {
                const float ax = (tip.x - origin.x) * 10.0f, ay = (tip.y - origin.y) * 10.0f;   // 1m 動かしたときの画面上の動き
                const float t  = (dx * ax + dy * ay) / (std::max)(1.0f, ax * ax + ay * ay);
                XMStoreFloat3(&m_DragTarget, start + AXES[m_DragAxis] * (std::clamp)(t, -1.0f, 1.0f));
            }
            SolveDrag();
        }
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(ImVec2(view.TopLeftX, view.TopLeftY), ImVec2(view.TopLeftX + view.Width, view.TopLeftY + view.Height));
    const bool canPick = !io.WantCaptureMouse && !IsDragging() && !m_ShowSaved;
    int   hotHandle = -1, hotAxis = -1;
    Slot  slots[6];

    // 点
    float nearest = 11.0f * m_Scale;
    ImVec2 points[HANDLE_COUNT];
    bool   shown[HANDLE_COUNT];
    for (int h = 0; h < HANDLE_COUNT; ++h) {
        bool usable = false;
        if (m_Rotate) {
            Ring rings[3];
            FindRings(h, rings);
            for (const Ring& r : rings) usable = usable || r.count > 0;
        } else {
            usable = FindSlots(h, slots) > 0;
        }
        shown[h] = usable && project(HandlePoint(h), points[h]);
        const float d = shown[h] ? hypotf(io.MousePos.x - points[h].x, io.MousePos.y - points[h].y) : 1e9f;
        if (canPick && d < nearest) { nearest = d; hotHandle = h; }
    }

    // 選んだ点の輪か矢印。止めているときだけ出す
    const bool gizmo = m_Selected >= 0 && shown[m_Selected] && !m_Playing;
    if (gizmo && m_Rotate && !m_ShowSaved) {
        bool onRing = false;
        hotAxis = UpdateRings(project, canPick && !(hotHandle >= 0 && nearest < 7.0f * m_Scale), onRing);
        if (onRing) hotHandle = -1;
    } else if (gizmo && !m_Rotate) {
        const char* NAMES[3]  = { "右", "上", "前" };
        const XMVECTOR at = HandlePoint(m_Selected);
        ImVec2 origin, tip;
        float  perMeter = 1.0f;
        project(at, origin, &perMeter);
        for (int i = 0; i < 3; ++i) {
            if (m_Selected == WAIST && i == 1 && FindSlots(WAIST, slots) < 3) continue;   // 空中では高さの項目が無い
            if (!project(at + AXES[i] * (85.0f * m_Scale / perMeter), tip)) continue;
            const float x = tip.x - origin.x, y = tip.y - origin.y, len = hypotf(x, y);
            if (len < 14.0f * m_Scale) continue;                                 // ほぼ正面から見ている向きは動かせない
            const float ux = x / len, uy = y / len;
            const float along  = (io.MousePos.x - origin.x) * ux + (io.MousePos.y - origin.y) * uy;
            const float across = fabsf((io.MousePos.x - origin.x) * uy - (io.MousePos.y - origin.y) * ux);
            // 別の点と重なったら、点を選べるようにする
            const bool onPoint = hotHandle >= 0 && nearest < 7.0f * m_Scale;
            if (canPick && !onPoint && along > 11.0f * m_Scale && along < len + 12.0f * m_Scale && across < 7.0f * m_Scale) { hotAxis = i; hotHandle = -1; }
            const bool  hot   = m_DragAxis == i || hotAxis == i;
            const ImU32 color = hot ? HOT_COLOR : AXIS_COLORS[i];
            const float s = 7.0f * m_Scale;
            dl->AddLine(ImVec2(origin.x + ux * 9.0f * m_Scale, origin.y + uy * 9.0f * m_Scale), tip, color, (hot ? 4.0f : 3.0f) * m_Scale);
            dl->AddTriangleFilled(ImVec2(tip.x + ux * s * 1.8f, tip.y + uy * s * 1.8f), ImVec2(tip.x - uy * s, tip.y + ux * s), ImVec2(tip.x + uy * s, tip.y - ux * s), color);
            dl->AddText(ImVec2(tip.x + ux * 22.0f * m_Scale - 7.0f * m_Scale, tip.y + uy * 22.0f * m_Scale - 8.0f * m_Scale), color, NAMES[i]);
        }
        if (m_Selected == R_FOOT || m_Selected == L_FOOT) {
            const char* text = m_FreeKnee ? "膝も動く" : "膝は固定(Shift を押しながら = 膝も動く)";
            dl->AddText(ImVec2(origin.x + 14.0f * m_Scale, origin.y + 14.0f * m_Scale), m_FreeKnee ? HOT_COLOR : IM_COL32(230, 230, 230, 255), text);
        }
    }
    for (int h = 0; h < HANDLE_COUNT; ++h) {
        if (!shown[h] || (m_Rotate && IsDragging() && h != m_Selected)) continue;
        const bool  active = h == m_Selected, hot = h == hotHandle;
        const bool  staff  = h == STAFF;                                         // 宝石や飾りに紛れるので、目立つ色と大きさにして名前も出しておく
        const ImU32 color  = active || hot ? IM_COL32(255, 230, 80, 255) : staff ? IM_COL32(255, 90, 230, 255) : HANDLES[h].side > 0 ? IM_COL32(255, 140, 60, 255) : HANDLES[h].side < 0 ? IM_COL32(70, 170, 255, 255) : IM_COL32(230, 230, 230, 255);
        const float r      = (staff ? 9.0f : active || hot ? 7.0f : 5.0f) * m_Scale;
        dl->AddCircleFilled(points[h], r, IM_COL32(0, 0, 0, 120));
        dl->AddCircle(points[h], r, color, 0, 2.0f * m_Scale);
        if (hot || staff) dl->AddText(ImVec2(points[h].x + 11.0f * m_Scale, points[h].y - 20.0f * m_Scale), color, HANDLES[h].label);
    }
    dl->PopClipRect();

    if (canPick && ImGui::IsMouseClicked(0) && (hotAxis >= 0 || hotHandle >= 0)) {
        if (hotHandle >= 0) m_Selected = hotHandle;
        if (m_Playing) { m_Playing = false; Seek(m_Frame); }                     // 動いている途中でつかんだら止める
        m_DragAxis = hotAxis >= 0 ? hotAxis : m_Rotate ? -1 : 3;                 // 回転では、点は選ぶだけ
        m_DragParams = m_Params;
        m_DragMoved  = false;
        m_TurnAngle  = 0.0f;
        XMStoreFloat3(&m_DragStart, HandlePoint(m_Selected));
        m_DragTarget   = m_DragStart;
        HoldKnee();
        m_DragMouse[0] = io.MousePos.x;
        m_DragMouse[1] = io.MousePos.y;
    }
}

// =================================================================
// 画面
// =================================================================
void PoseEditor::Update(float dt, PreviewScene& scene, const D3D11_VIEWPORT& view)
{
    if (!m_Ready) return;
    DrawMotions(view);
    DrawFields(view);
    DrawTimeline(view);

    // 1回の操作(ドラッグ)が終わったら履歴に積む
    if (!ImGui::IsAnyItemActive() && !IsDragging() && !Same(m_Params, m_History[m_HistoryPos])) {
        m_History.resize(m_HistoryPos + 1);
        m_History.push_back(m_Params);
        if (m_History.size() > 200) m_History.erase(m_History.begin());
        m_HistoryPos = (int)m_History.size() - 1;
    }

    const PoseParams& shown = m_ShowSaved ? m_Saved : m_Params;
    if (!Same(m_Pose.params, shown)) {
        if (m_Playing) ShowParams();
        else           Seek(m_Frame);
    }
    if (m_Playing) {
        const Motion& motion = MOTIONS[m_Motion];
        for (m_Rest += dt * FPS * m_Speed; m_Rest >= 1.0f; m_Rest -= 1.0f) {
            if (m_Frame >= motion.length) {
                if (!m_Loop) { m_Playing = false; m_Rest = 0.0f; break; }
                if (motion.steady) m_Frame = 0;
                else               Restart();
            }
            Tick();
        }
    }

    // カメラと影はプレイヤーについていく
    const XMFLOAT3& p = m_Place.position;
    scene.follow = XMFLOAT3(p.x, m_JumpY * 0.75f, p.z);        // 高さは少し遅らせて、跳んだことが分かるようにする
    scene.shadow = XMFLOAT4(p.x, p.z, 0.55f, 0.5f / (1.0f + m_JumpY));
    UpdateHandles(scene, view);
}

void PoseEditor::HandleShortcuts()
{
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        m_Playing = !m_Playing;
        if (m_Playing && m_Frame >= MOTIONS[m_Motion].length) Restart();
    }
    if (!IsDragging() && ImGui::IsKeyPressed(ImGuiKey_W, false)) m_Rotate = false;
    if (!IsDragging() && ImGui::IsKeyPressed(ImGuiKey_E, false)) m_Rotate = true;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  { m_Playing = false; Seek(m_Frame - 1); }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) { m_Playing = false; Seek(m_Frame + 1); }
    if (Editing() && !IsDragging()) {
        if (ImGui::IsKeyPressed(ImGuiKey_K, false))      AddKey();
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) DeleteKey();
    }
}

void PoseEditor::DrawMotions(const D3D11_VIEWPORT& view)
{
    if (BeginPanel("動き", 0.0f, view.TopLeftY, view.TopLeftX, view.Height)) {
        for (int i = 0; i < MOTION_COUNT; ++i) {
            if (ImGui::Selectable(MOTIONS[i].name, i == m_Motion)) { SelectMotion(i); m_Playing = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", MOTIONS[i].note);
        }
        ImGui::Separator();
        ImGui::Checkbox("動かせる点を表示", &m_ShowHandles);
        ImGui::BeginDisabled(!m_ShowHandles);
        if (ImGui::RadioButton("移動 (W)", !m_Rotate)) m_Rotate = false;
        ImGui::SameLine();
        if (ImGui::RadioButton("回転 (E)", m_Rotate)) m_Rotate = true;
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::TextUnformatted("動かしたときの保存先");
        ImGui::BeginDisabled(m_Motion == PARRY);
        if (ImGui::RadioButton("今のコマ(◆)", m_KeyMode || m_Motion == PARRY)) m_KeyMode = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("止めたコマに◆を作り、元の動きからのずれを入れる");
        if (ImGui::RadioButton("動き全体", !m_KeyMode && m_Motion != PARRY)) m_KeyMode = false;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("元の動きの数値を変える。すべてのコマに効く");
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::TextDisabled("%s", m_Rotate ? "点をクリックすると輪が出る\n輪 = その向きに骨を回す\n赤 = 前後に倒す\n緑 = 左右にひねる\n青 = 横に傾ける"
                                           : "点をクリックすると矢印が出る\n矢印 = その向きだけに動かす\n点   = 画面に沿って動かす\nオレンジ = 右 / 青 = 左\nピンク = 杖(先端の宝石)\n足は Shift を押しながらで膝も動く");
        ImGui::Separator();
        ImGui::BeginDisabled(!IsDirty());
        if (ImGui::Button("保存", ImVec2(-1.0f, 0.0f))) Save();
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void PoseEditor::DrawFields(const D3D11_VIEWPORT& view)
{
    const float x = view.TopLeftX + view.Width;
    if (BeginPanel("数値", x, view.TopLeftY, ImGui::GetIO().DisplaySize.x - x, view.Height)) {
        ImGui::Checkbox("すべての項目を表示", &m_ShowAll);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("左右にドラッグで変更、ダブルクリックで直接入力\nAlt を押しながらだと細かく動く\n黄色 = 保存済みの値から変えた項目\n名前を右クリックすると元の値に戻せる");
        ImGui::BeginChild("fields");
        // 選んだ動きに関係するグループを、書いた順に出す
        std::vector<const char*> groups;
        if (m_ShowAll) {
            for (const PoseField& f : PoseFields()) if (groups.empty() || strcmp(groups.back(), f.group) != 0) groups.push_back(f.group);
        } else {
            for (const char* g : MOTIONS[m_Motion].groups) if (g) groups.push_back(g);
        }
        const bool keys = Editing() && m_Motion != PARRY;
        if (keys && ImGui::CollapsingHeader("このコマのキー(元の動きからのずれ)", ImGuiTreeNodeFlags_DefaultOpen)) DrawKeyFields();
        for (const char* group : groups) {
            ImGui::PushID(group);
            const bool main = group == groups.front() && !keys;
            if (ImGui::CollapsingHeader(PoseGroupLabel(group), main && !m_ShowAll ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                static const PoseParams defaults;
                for (const PoseField& f : PoseFields()) if (strcmp(f.group, group) == 0) DrawField(f, f.Get(m_Saved), f.Get(defaults), "最初の値に戻す");
                if (strcmp(group, "parry") == 0 && m_Motion == PARRY) DrawKeyFields();
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void PoseEditor::DrawField(const PoseField& f, const float* saved, const float* initial, const char* initialLabel)
{
    const bool  degree = f.unit == PoseUnit::Angle || f.unit == PoseUnit::Rotation || f.unit == PoseUnit::Phase;
    const float k      = degree ? RAD_TO_DEG : 1.0f;           // 角度は度で見せる
    const float step   = degree ? 0.5f : f.unit == PoseUnit::Frames ? 0.2f : 0.005f;
    const char* format[3] = { "%.3f", nullptr, nullptr };
    switch (f.unit) {
    case PoseUnit::Hand:     format[0] = "右 %.2f";   format[1] = "上 %.2f";   format[2] = "前 %.2f";   break;
    case PoseUnit::Offset:   format[0] = "右 %.3f";   format[1] = "上 %.3f";   format[2] = "前 %.3f";   break;
    case PoseUnit::Rotation: format[0] = "X %.1f°";   format[1] = "Y %.1f°";   format[2] = "Z %.1f°";   break;
    case PoseUnit::Phase:    format[0] = "昇 %.0f°";  format[1] = "頂 %.0f°";  format[2] = "降 %.0f°";  break;
    case PoseUnit::Angle:    format[0] = "%.1f°";     break;
    case PoseUnit::Frames:   format[0] = "%.0f コマ"; break;
    case PoseUnit::Seconds:  format[0] = "%.2f 秒";   break;
    case PoseUnit::Meters:   format[0] = "%.3f m";    break;
    default: break;
    }

    ImGui::PushID(f.key);
    float* value = f.Get(m_Params);
    const auto same = [&](const float* other) { return other && memcmp(value, other, sizeof(float) * f.Count()) == 0; };
    const bool changed = !same(saved);
    if (changed) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 210, 70, 255));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(f.label);
    if (changed) ImGui::PopStyleColor();
    if (f.help[0] && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", f.help);

    if (ImGui::BeginPopupContextItem("reset")) {
        if (ImGui::MenuItem("保存済みの値に戻す", nullptr, false, changed && saved)) memcpy(value, saved, sizeof(float) * f.Count());
        if (initial && ImGui::MenuItem(initialLabel, nullptr, false, !same(initial))) memcpy(value, initial, sizeof(float) * f.Count());
        ImGui::EndPopup();
    }

    ImGui::SameLine(ImGui::GetFontSize() * 7.6f);
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const int   n   = f.Count();
    const float w   = (ImGui::GetContentRegionAvail().x - gap * (n - 1)) / n;
    for (int i = 0; i < n; ++i) {
        ImGui::PushID(i);
        if (i) ImGui::SameLine(0.0f, gap);
        ImGui::SetNextItemWidth(w);
        float v = value[i] * k;
        if (ImGui::DragFloat("##v", &v, step, f.min * k, f.max * k, format[i], ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoRoundToFormat)) value[i] = (std::clamp)(v / k, f.min, f.max);
        ImGui::PopID();
    }
    ImGui::PopID();
}

void PoseEditor::DrawTimeline(const D3D11_VIEWPORT& view)
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float  y = view.TopLeftY + view.Height;
    const Motion& motion = MOTIONS[m_Motion];
    if (BeginPanel("再生", 0.0f, y, d.x, d.y - y)) {
        if (ImGui::Button(m_Playing ? "停止" : "再生")) {
            m_Playing = !m_Playing;
            if (m_Playing && m_Frame >= motion.length) Restart();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("スペースキー");
        ImGui::SameLine(); if (ImGui::Button("最初から")) { Restart(); m_Playing = true; }
        ImGui::SameLine(); if (ImGui::Button("1コマ戻る")) { m_Playing = false; Seek(m_Frame - 1); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("← キー");
        ImGui::SameLine(); if (ImGui::Button("1コマ進む")) { m_Playing = false; Seek(m_Frame + 1); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("→ キー");
        ImGui::SameLine(); ImGui::Checkbox("ループ", &m_Loop);
        ImGui::SameLine(); ImGui::SetNextItemWidth(120.0f * m_Scale); ImGui::SliderFloat("速度", &m_Speed, 0.05f, 2.0f, "%.2fx");
        ImGui::SameLine(); ImGui::BeginDisabled(!IsDirty());
        ImGui::Button("押している間 保存済みを表示");
        m_ShowSaved = IsDirty() && (ImGui::IsItemActive() || (ImGui::IsKeyDown(ImGuiKey_B) && !ImGui::GetIO().WantTextInput));
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("変更前と見比べる(B キー)");
        ImGui::SameLine(); ImGui::TextDisabled("%s", motion.note);
        if (!m_Playing && m_SeekMs > 0.0f) { ImGui::SameLine(); ImGui::TextDisabled("/ 計算し直し %.1fms", m_SeekMs); }

        if (Editing()) DrawKeyButtons();
        int frame = m_Frame;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##frame", &frame, 0, motion.length, "%d コマ", ImGuiSliderFlags_AlwaysClamp)) { m_Playing = false; Seek(frame); }
        if (Editing()) DrawKeys(ImGui::GetItemRectMin().x, ImGui::GetItemRectSize().x);
    }
    ImGui::End();
}

// =================================================================
// キー
// =================================================================
bool  PoseEditor::Editing() const { return m_KeyMode || m_Motion == PARRY; }
float PoseEditor::TimelineHeight() const { return Editing() ? 162.0f : 104.0f; }
bool  PoseEditor::UsesTrack(int track) const { return track != TRACK_NONE && (MOTIONS[m_Motion].tracks[0] == track || MOTIONS[m_Motion].tracks[1] == track); }

int PoseEditor::CurrentTrack() const
{
    if (!Editing()) return TRACK_NONE;
    if (m_Motion == PARRY) {
        const int e = m_Frame - PARRY_AT;
        return e >= 1 && e < ParryFrames(m_Params) ? TRACK_PARRY : TRACK_NONE;
    }
    return UsesTrack(m_Pose.Track()) ? m_Pose.Track() : TRACK_NONE;
}

float PoseEditor::CurrentTime() const { return m_Motion == PARRY ? (float)(m_Frame - PARRY_AT) : m_Pose.TrackTime(); }

const ParryKey* PoseEditor::Keys(int track) const { return track == TRACK_PARRY ? m_Params.parry.keys : m_Params.tracks[track].keys; }
int   PoseEditor::Count(int track) const { return (int)(track == TRACK_PARRY ? m_Params.parry.count : m_Params.tracks[track].count); }

int PoseEditor::KeyCount() const
{
    int n = 0;
    for (int t : MOTIONS[m_Motion].tracks) if (t != TRACK_NONE) n += Count(t);
    return n;
}

float PoseEditor::KeyEnd(int track, int key) const
{
    if (track == TRACK_PARRY) return ParryKeyEnd(m_Params, key);
    const ParryKey& k = Keys(track)[key];
    const float end = k.frame + k.hold;
    return key + 1 < Count(track) ? (std::max)(k.frame, (std::min)(end, Keys(track)[key + 1].frame - 1.0f)) : end;
}

int PoseEditor::PutKey(int track, const ParryKey& key) { return track == TRACK_PARRY ? InsertParryKey(m_Params, key) : InsertTrackKey(m_Params.tracks[track], key); }

int PoseEditor::CurrentKey() const
{
    const int track = CurrentTrack();
    if (track == TRACK_NONE)  return -1;
    if (track == TRACK_PARRY) return FindParryKey(m_Params, CurrentTime());
    return FindTrackKey(m_Params.tracks[track], KindOf(track), KeyLength(track), CurrentTime());
}

bool PoseEditor::CanAddKey() const
{
    const int track = CurrentTrack();
    if (track == TRACK_NONE || CurrentKey() >= 0 || Count(track) >= PoseParams::Parry::MAX_KEYS) return false;
    return CurrentTime() <= (track == TRACK_PARRY ? PARRY_LAST_KEY : TRACK_LAST_KEY);
}

void PoseEditor::FindSegments()
{
    const float lengths[3] = { m_Params.land.frames, m_Params.finish.frames, m_Params.throwing.frames };
    if (m_Motion == PARRY) {
        m_Segments.assign(1, { TRACK_PARRY, PARRY_AT, PARRY_AT + ParryFrames(m_Params), 0.0f, 1.0f });
        m_SegmentMotion = PARRY;
        return;
    }
    if (m_SegmentMotion == m_Motion && memcmp(&m_SegmentClip, &m_Params.clip, sizeof(m_SegmentClip)) == 0 && memcmp(m_SegmentLengths, lengths, sizeof(lengths)) == 0) return;
    m_SegmentMotion = m_Motion;
    m_SegmentClip   = m_Params.clip;
    memcpy(m_SegmentLengths, lengths, sizeof(lengths));
    m_Segments.clear();

    const int now = m_Frame;
    int   track = TRACK_NONE;
    float last  = 0.0f;
    for (Restart();; Tick()) {
        const int   t    = UsesTrack(m_Pose.Track()) ? m_Pose.Track() : TRACK_NONE;
        const float time = m_Pose.TrackTime();
        if (t != TRACK_NONE) {
            if (t != track || time < last) m_Segments.push_back({ t, m_Frame, m_Frame, time, 1.0f });
            Segment& s = m_Segments.back();
            s.end = m_Frame;
            if (s.end > s.start && time > s.first) s.rate = (time - s.first) / (s.end - s.start);
        }
        track = t;
        last  = time;
        if (m_Frame >= MOTIONS[m_Motion].length) break;
    }
    Seek(now);
}

bool PoseEditor::EnsureKey()
{
    Groups g;
    if (!FindGroups(g)) return false;
    if (g.key < 0 || CurrentKey() >= 0) return true;             // 動き全体を変えるときか、もうキーがある
    if (!Same(m_Pose.params, m_Params)) Seek(m_Frame);
    ParryKey key;
    if (g.track == TRACK_PARRY) {
        if (!m_Pose.ParryKeyNow(m_Body, m_Place, key)) return false;
    } else {
        const float length = KeyLength(g.track), time = CurrentTime();
        key = SampleTrack(m_Params.tracks[g.track], KindOf(g.track), length, time);
        key.staffTop = ParryKey().staffTop;                      // 使わない項目
        key.frame    = roundf(time);
        if (KindOf(g.track) == TrackKind::Loop && key.frame >= length) key.frame = 0.0f;
    }
    if (PutKey(g.track, key) < 0) return false;
    Seek(m_Frame);
    return true;
}

void PoseEditor::AddKey()
{
    if (!CanAddKey()) return;
    m_Playing = false;
    EnsureKey();
}

void PoseEditor::JumpKey(int step)
{
    int next = -1, wrap = -1;                                    // 端まで行ったら反対側へ
    for (const Segment& s : m_Segments) for (int i = 0; i < Count(s.track); ++i) {
        const int f = (int)roundf(s.ToFrame(Keys(s.track)[i].frame));
        if (f < s.start || f > s.end) continue;
        if ((f - m_Frame) * step > 0 && (next < 0 || (next - f) * step > 0)) next = f;
        if (wrap < 0 || (wrap - f) * step > 0) wrap = f;
    }
    if (next < 0) next = wrap;
    if (next < 0) return;
    m_Playing = false;
    Seek(next);
}

void PoseEditor::DeleteKey()
{
    const int track = CurrentTrack(), key = CurrentKey();
    if (m_Playing || key < 0) return;
    if (track == TRACK_PARRY ? RemoveParryKey(m_Params, key) : RemoveTrackKey(m_Params.tracks[track], key)) Seek(m_Frame);
}

void PoseEditor::CopyKey()
{
    const int track = CurrentTrack(), key = CurrentKey();
    if (track == TRACK_NONE) return;
    if (key >= 0)                  m_KeyCopy = Keys(track)[key];         // キーの無いコマでは、間の形を写す
    else if (track != TRACK_PARRY) m_KeyCopy = SampleTrack(m_Params.tracks[track], KindOf(track), KeyLength(track), CurrentTime());
    else if (!m_Pose.ParryKeyNow(m_Body, m_Place, m_KeyCopy)) return;
    m_CopyTrack = track;
    m_HasCopy   = true;
}

void PoseEditor::PasteKey()
{
    // キーが無ければ先に作り、ポーズだけを入れ替える
    if (!EnsureKey()) return;
    const int track = CurrentTrack(), at = CurrentKey();
    if (at < 0) return;
    ParryKey key = m_KeyCopy;
    key.frame = Keys(track)[at].frame;
    key.hold  = Keys(track)[at].hold;
    if (track != TRACK_PARRY) key.staffTop = ParryKey().staffTop;
    PutKey(track, key);
    m_Playing = false;
    Seek(m_Frame);
}

void PoseEditor::DrawKeyFields()
{
    if (!m_Playing) { m_KeyShown = CurrentKey(); m_KeyShownTrack = CurrentTrack(); }     // 再生中は、止めていたときのキーを出したままにする
    const int key = m_KeyShown, track = m_KeyShownTrack;
    if (m_Motion == PARRY) ImGui::Separator();
    if (key < 0 || !UsesTrack(track) || key >= Count(track)) {
        ImGui::TextWrapped(m_Playing ? "止めると、そのコマのキーの数値が出る" : CanAddKey() ? "このコマにキーは無い。体の点を動かすか「キーを追加」で作られる" : "◆のコマへ移ると、そのキーの数値が出る");
        return;
    }
    const ParryKey& now = Keys(track)[key];
    ImGui::Text("%s キー %d / %d (%d コマ目)", TrackLabel(track), key + 1, Count(track), (int)now.frame);

    int old = -1;                                                // 保存済みの中で、同じコマにあるキー
    const int saved = (int)(track == TRACK_PARRY ? m_Saved.parry.count : m_Saved.tracks[track].count);
    for (int i = 0; i < saved; ++i) if ((track == TRACK_PARRY ? m_Saved.parry.keys : m_Saved.tracks[track].keys)[i].frame == now.frame) old = i;
    static PoseParams base;
    if (track == TRACK_PARRY) base.parry.keys[key] = GuardAsKey(m_Params.guard);
    const float hold = now.hold;
    ImGui::PushID("key");
    const std::vector<PoseField>& fields = TrackKeyFields(track, key);
    for (size_t i = 0; i < fields.size(); ++i) {
        const PoseField& f = fields[i];
        const bool none = f.unit == PoseUnit::Frames || (track == TRACK_PARRY && strncmp(f.key, "staff", 5) == 0);     // 戻す先の値が無い
        DrawField(f, old >= 0 ? TrackKeyFields(track, old)[i].Get(m_Saved) : nullptr, none ? nullptr : f.Get(base), track == TRACK_PARRY ? "構えと同じ値にする" : "元の動きに戻す(0)");
    }
    ImGui::PopID();
    if (now.hold != hold && !m_Playing) {                        // 縮めたときに、今のコマがキーから外れないようにする
        for (const Segment& s : m_Segments) if (s.track == track && m_Frame >= s.start && m_Frame <= s.end) { Seek((int)roundf(s.ToFrame(now.frame))); break; }
    }
}

void PoseEditor::DrawKeyButtons()
{
    FindSegments();
    const int  key  = CurrentKey(), track = CurrentTrack();
    const bool can  = CanAddKey();
    const bool last = track == TRACK_PARRY && Count(track) <= 1;                 // パリィは1個は残す
    const auto button = [&](const char* label, bool enabled, const char* tip) {
        ImGui::BeginDisabled(!enabled);
        const bool clicked = ImGui::Button(label);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
        ImGui::SameLine();
        return clicked;
    };
    if (button("前のキー", KeyCount() > 0, "前の◆のコマへ移る")) JumpKey(-1);
    if (button("次のキー", KeyCount() > 0, "次の◆のコマへ移る")) JumpKey(1);
    if (button("キーを追加", can, "今の形のまま、このコマに◆を作る(K キー)")) AddKey();
    if (button("キーを削除", key >= 0 && !m_Playing && !last, "このコマの◆を消す(Delete キー)")) DeleteKey();
    if (button("ポーズをコピー", !m_Playing && (key >= 0 || can), "このコマのポーズを覚える")) CopyKey();
    if (button("ここに貼り付け", m_HasCopy && (track == TRACK_PARRY) == (m_CopyTrack == TRACK_PARRY) && !m_Playing && (key >= 0 || can), "覚えたポーズを、このコマに入れる。◆があれば置き換える\nパリィと他の動きの間では使えない")) PasteKey();
    const auto tidy = [&](bool right) {
        if (m_Motion == PARRY) TidyParryArm(m_Params, right);
        else for (int t : MOTIONS[m_Motion].tracks) if (t != TRACK_NONE) TidyTrackArm(m_Params.tracks[t], KindOf(t), KeyLength(t), right);
        m_Playing = false; Seek(m_Frame); };
    const char* tip = "手がガクガクするときに押す。近すぎる◆をまとめ、手と肘の動きをならす\nCtrl+Z で元に戻せる";
    if (button("右手をならす", KeyCount() > 0, tip)) tidy(true);
    if (button("左手をならす", KeyCount() > 0, tip)) tidy(false);
    if (key >= 0)                  ImGui::TextColored(ImVec4(1.0f, 0.9f, 0.3f, 1.0f), "%s キー %d / %d", TrackLabel(track), key + 1, Count(track));
    else if (can)                  ImGui::TextDisabled("ここにキーは無い。体の点を動かすと自動で作られる");
    else if (track != TRACK_NONE && Count(track) >= PoseParams::Parry::MAX_KEYS) ImGui::TextDisabled("キーは%d個まで", PoseParams::Parry::MAX_KEYS);
    else                           ImGui::TextDisabled("青い線のある所にキーを置ける");
}

void PoseEditor::DrawKeys(float left, float width)
{
    const ImGuiIO& io = ImGui::GetIO();
    const float length = (float)MOTIONS[m_Motion].length;
    const float grab   = (std::max)((width - 4.0f) / (length + 1.0f), ImGui::GetStyle().GrabMinSize);      // スライダーのつまみの中心と同じ位置に描く
    const float start  = left + 2.0f + grab * 0.5f, usable = (std::max)(1.0f, width - 4.0f - grab);
    const auto  toX    = [&](float frame) { return start + frame / length * usable; };

    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float  h  = ImGui::GetFrameHeight(), mid = at.y + h * 0.5f, r = 7.0f * m_Scale;
    ImGui::InvisibleButton("keys", ImVec2(width, h));
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const bool parry   = m_Motion == PARRY;

    int   hot = -1, hotSegment = -1;
    float nearest = 10.0f * m_Scale;
    const auto pick = [&](float frame, int key, int segment) {
        const float d = fabsf(io.MousePos.x - toX(frame));
        if (hovered && !active && d < nearest) { nearest = d; hot = key; hotSegment = segment; }
    };
    const auto visible = [](const Segment& s, float frame) { return frame > s.start - 0.6f && frame < s.end + 0.6f; };
    for (int n = 0; n < (int)m_Segments.size(); ++n) for (int i = 0; i < Count(m_Segments[n].track); ++i) {
        const float f = m_Segments[n].ToFrame(Keys(m_Segments[n].track)[i].frame);
        if (visible(m_Segments[n], f)) pick(f, i, n);
    }
    if (parry) pick((float)(PARRY_AT + ParryFrames(m_Params)), KEY_END, 0);

    if (ImGui::IsItemActivated()) {
        m_Playing = false;
        m_KeyDrag = hot;
        m_KeyDragSegment = hotSegment;
        if (hot >= 0 && hot < KEY_END) Seek((int)roundf(m_Segments[hotSegment].ToFrame(Keys(m_Segments[hotSegment].track)[hot].frame)));
    }
    if (!active) {
        m_KeyDrag = m_KeyDragSegment = -1;
    } else {
        hot = m_KeyDrag;
        hotSegment = m_KeyDragSegment;
        const int frame = (std::clamp)((int)roundf((io.MousePos.x - start) / usable * length), 0, (int)length);
        if (hot < 0) {
            if (frame != m_Frame) Seek(frame);                                                             // ◆の無い所は、スライダーと同じ
        } else if (hotSegment < (int)m_Segments.size() && ImGui::IsMouseDragging(0, 3.0f)) {
            const Segment& s = m_Segments[hotSegment];
            if (hot == KEY_END) {
                const float last = ParryKeyEnd(m_Params, Count(TRACK_PARRY) - 1);
                m_Params.parry.back = (std::clamp)((float)(frame - PARRY_AT) - last, 1.0f, (std::min)(100.0f, PARRY_LONGEST - last));
            } else if (hot < Count(s.track)) {
                const float before = Keys(s.track)[hot].frame;
                if (parry) {
                    MoveParryKey(m_Params, hot, frame - PARRY_AT);
                } else {
                    const TrackKind kind = KindOf(s.track);
                    const int first = kind == TrackKind::Loop ? 0 : 1, end = kind == TrackKind::Hold ? TRACK_LAST_KEY : (int)KeyLength(s.track) - 1;
                    MoveTrackKey(m_Params.tracks[s.track], hot, (int)roundf(s.ToKey((float)(std::clamp)(frame, s.start, s.end))), first, end);
                }
                if (Keys(s.track)[hot].frame != before) Seek((int)roundf(s.ToFrame(Keys(s.track)[hot].frame)));
            }
        }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(ImVec2(left, at.y - 2.0f), ImVec2(left + width, at.y + h + 2.0f), true);
    dl->AddRectFilled(ImVec2(left, at.y), ImVec2(left + width, at.y + h), IM_COL32(255, 255, 255, 12), 3.0f);
    const auto mark = [&](float x, bool on) { dl->AddLine(ImVec2(x, mid - r), ImVec2(x, mid + r), on ? HOT_COLOR : IM_COL32(150, 180, 230, 255), 3.0f * m_Scale); };
    const int current = CurrentKey(), currentTrack = CurrentTrack();
    for (int n = 0; n < (int)m_Segments.size(); ++n) {
        Segment s = m_Segments[n];
        if (parry) s.end = PARRY_AT + ParryFrames(m_Params);
        dl->AddRectFilled(ImVec2(toX((float)s.start), mid - 2.0f * m_Scale), ImVec2(toX((float)s.end), mid + 2.0f * m_Scale), IM_COL32(120, 150, 200, 160));
        mark(toX((float)s.start), false);
        mark(toX((float)s.end), hot == KEY_END);
        if (MOTIONS[m_Motion].tracks[1] != TRACK_NONE) dl->AddText(ImVec2(toX((float)s.start) + 5.0f * m_Scale, at.y), IM_COL32(150, 180, 230, 160), TrackLabel(s.track));
    }
    dl->AddLine(ImVec2(toX((float)m_Frame), at.y), ImVec2(toX((float)m_Frame), at.y + h), IM_COL32(255, 255, 255, 170), 1.5f * m_Scale);
    for (int n = 0; n < (int)m_Segments.size(); ++n) for (int i = 0; i < Count(m_Segments[n].track); ++i) {
        const Segment& s = m_Segments[n];
        const float f = s.ToFrame(Keys(s.track)[i].frame);
        if (!visible(s, f)) continue;
        const float x = toX(f), end = toX((std::min)((float)s.end, s.ToFrame(KeyEnd(s.track, i))));
        const ImU32 color = s.track == currentTrack && i == current ? HOT_COLOR : (i == hot && n == hotSegment) ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 160, 70, 255);
        if (end > x) dl->AddRectFilled(ImVec2(x, mid - 4.0f * m_Scale), ImVec2(end, mid + 4.0f * m_Scale), (color & ~IM_COL32_A_MASK) | (140u << IM_COL32_A_SHIFT));       // 止めている間
        dl->AddQuadFilled(ImVec2(x, mid - r), ImVec2(x + r, mid), ImVec2(x, mid + r), ImVec2(x - r, mid), color);
        dl->AddQuad(ImVec2(x, mid - r), ImVec2(x + r, mid), ImVec2(x, mid + r), ImVec2(x - r, mid), IM_COL32(0, 0, 0, 200));
    }
    dl->PopClipRect();
    if (hot == KEY_END)      ImGui::SetTooltip("構えに戻り終わる: %d コマ目\n左右に動かすと、戻りの長さが変わる", ParryFrames(m_Params));
    else if (hot >= 0 && hotSegment < (int)m_Segments.size() && hot < Count(m_Segments[hotSegment].track))
        ImGui::SetTooltip("%s キー %d: %d コマ目\n左右に動かすと、タイミングが変わる", TrackLabel(m_Segments[hotSegment].track), hot + 1, (int)Keys(m_Segments[hotSegment].track)[hot].frame);
}
