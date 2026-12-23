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
    const float RAD_TO_DEG  = 57.29578f;

    enum MotionId { IDLE, RUN, DASH, JUMP, GUARD, PARRY, CAST, FINISH, THROW, MOTION_COUNT };

    struct Motion {
        const char* name;
        int         length;                 // [コマ]
        bool        steady;                 // 同じ動きが続く。ループで姿勢を戻さない
        const char* groups[5];              // この動きに関係する数値
        const char* note;
    };
    const Motion MOTIONS[MOTION_COUNT] = {
        { "待機",             240, true,  { "idle", "ease" },                  "杖を立てて握る" },
        { "走り",             240, true,  { "run", "clip", "ease" },           "通常の移動" },
        { "走り→ダッシュ",   105, false, { "run", "clip", "ease" },           "30コマ目からダッシュ" },
        { "ジャンプ→着地",   100, false, { "jump", "land", "hold", "ease" },  "10コマ目で踏み切る" },
        { "ガード",           100, false, { "guard", "ease" },                 "10〜70コマ目が構え" },
        { "パリィ",           90,  false, { "guard", "ease" },                 "30コマ目で弾き返す" },
        { "詠唱",             180, false, { "cast", "ease" },                  "40コマ目から30コマごとに成功" },
        { "詠唱→締め",       120, false, { "finish", "cast", "ease" },        "50コマ目で突き出す" },
        { "掴み→投げ",       130, false, { "throwing", "ease" },              "10コマ目で掴み、60コマ目で投げる" },
    };

    // 引っ張って動かせる体の点
    enum HandleId { R_HAND, L_HAND, R_ELBOW, L_ELBOW, R_KNEE, L_KNEE, R_FOOT, L_FOOT, WAIST,
                    R_THIGH, L_THIGH, L_ARM, SPINE, SPINE1, HEAD, HANDLE_COUNT };      // この行は回転だけ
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
    };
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
    bool Same(const PoseField& f, const PoseParams& a, const PoseParams& b) { return memcmp(f.Get(a), f.Get(b), sizeof(float) * f.Count()) == 0; }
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
};

int         PoseEditor::MotionCount()          { return MOTION_COUNT; }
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
        in.guard = f >= 10 && f < 65;
        if (f == 30) m_Pose.StartParry();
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
    case PARRY:
        if (f < 14 || f > 65) return false;
        g.arm = g.leg = "guard";
        if (f > 32 && f < 28 + (int)m_Params.guard.parryFrames) { g.rHand = "parryRHand"; g.lHand = "parryLHand"; }
        break;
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
        if (f <= 60) { g.rHand = "rHandUp"; g.rPole = "rPoleUp"; }
        else if (f < 60 + (int)m_Params.throwing.swingFrames || f > 56 + (int)m_Params.throwing.frames) return false;
        else { g.rHand = "rHandFront"; g.rPole = "rPoleFront"; }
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
        for (const PoseField& field : PoseFields()) {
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
    case WAIST:   add(leg, g.hips, 0, 0); break;
    case R_KNEE: case L_KNEE:
        if (land)      add(leg, "upLeg", 0, 0);
        else if (jump) add(leg, left ? "lUpLeg" : "rUpLeg", 0, 2);
        else {                                        // Y(ひねり)は膝の位置をほとんど変えないので触らない
            add(leg, left ? "lUpLeg" : "rUpLeg", 0, 0);
            add(leg, left ? "lUpLeg" : "rUpLeg", 2, 2);
        }
        break;
    case R_FOOT: case L_FOOT:                         // 太ももと膝の両方で足先を合わせる
        if (land)      { add(leg, "upLeg", 0, 0); add(leg, "leg", 0, 0); }
        else if (jump) { add(leg, left ? "lUpLeg" : "rUpLeg", 0, 2); add(leg, left ? "lLeg" : "rLeg", 0, 2); }
        else {
            add(leg, left ? "lUpLeg" : "rUpLeg", 0, 0);
            add(leg, left ? "lUpLeg" : "rUpLeg", 2, 2);
            add(leg, left ? "lLeg" : "rLeg", 0, 0);
        }
        break;
    }
    return n;
}

XMVECTOR PoseEditor::HandlePoint(int handle) const
{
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
                    || m_Selected == R_ELBOW || m_Selected == L_ELBOW || m_Selected == R_KNEE || m_Selected == L_KNEE;
    if (!joint || m_DragAxis < 0 || m_DragAxis > 2) return XMVectorSplatOne();
    // 膝を上げるときは、横に開くより前へ出るほうが自然
    const bool knee = m_Selected == R_KNEE || m_Selected == L_KNEE;
    return XMVectorSetByIndex(XMVectorSet(knee ? 0.6f : 0.1f, 0.1f, 0.1f, 1.0f), 1.0f, m_DragAxis);
}

// 数値を少しずつ動かして点がどちらへ動くかを調べ(ヤコビ行列 J)、
// ずれ e を減らす変化量 dp = J^T (J J^T + λ^2 I)^-1 e を足す(減衰付き最小二乗法)。
// 骨の付き方や動きのなめらかさを式にしなくても、どの点でも同じやり方で逆算できる
bool PoseEditor::SolveDrag()
{
    Slot slots[6];
    const int n = FindSlots(m_Selected, slots);
    // 肘と膝は骨の長さで動ける場所が決まり、矢印のとおりに真っすぐは動けない。
    // 矢印の向きのずれを優先し、他の向きへ曲がって逃げるのを許す
    const XMVECTOR care = DragWeight();
    const XMVECTOR target = XMLoadFloat3(&m_DragTarget), now = HandlePoint(m_Selected);
    const XMVECTOR e = (target - now) * care;
    const float error = XMVectorGetX(XMVector3Length(e));
    if (n == 0 || error < 0.0005f) return false;

    const PoseParams before = m_Params;
    XMVECTOR column[6];
    XMMATRIX a = XMMatrixScaling(1e-4f, 1e-4f, 1e-4f);        // λ^2。大きいほど安定するが遅い
    for (int i = 0; i < n; ++i) {
        float& v = slots[i].field->Get(m_Params)[slots[i].axis];
        const float h = v + 0.02f > slots[i].field->max ? -0.02f : 0.02f;
        v += h;
        Seek(m_Frame);
        column[i] = XMVectorSetW((HandlePoint(m_Selected) - now) * care / h, 0.0f);
        m_Params = before;
        for (int r = 0; r < 3; ++r) a.r[r] += column[i] * XMVectorGetByIndex(column[i], r);
    }
    a.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
    const XMVECTOR y = XMVector3TransformNormal(e, XMMatrixInverse(nullptr, a));

    float step[6], largest = 0.0f;
    for (int i = 0; i < n; ++i) {
        step[i] = XMVectorGetX(XMVector3Dot(column[i], y));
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
        if (XMVectorGetX(XMVector3Length((target - HandlePoint(m_Selected)) * care)) < error - 1e-5f) return true;
        m_Params = before;
    }
    Seek(m_Frame);
    return false;
}

float PoseEditor::TryDrag(int handle, int axis, float distance)
{
    Slot slots[6];
    if (FindSlots(handle, slots) == 0) return -1.0f;
    m_Selected = handle;
    m_DragAxis = axis;
    XMStoreFloat3(&m_DragTarget, HandlePoint(handle) + XMVectorSetByIndex(XMVectorZero(), distance, axis));
    for (int i = 0; i < 12 && SolveDrag(); ++i) {}
    const float rest = XMVectorGetX(XMVector3Length((XMLoadFloat3(&m_DragTarget) - HandlePoint(handle)) * DragWeight()));
    m_Selected = m_DragAxis = -1;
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

    const auto find = [](const char* group, const char* key) -> const PoseField* {
        for (const PoseField& f : PoseFields()) if (strcmp(f.group, group) == 0 && strcmp(f.key, key) == 0) return &f;
        return nullptr;
    };
    // 3軸の角度の項目は輪を3つ、1つの角度だけの項目は対応する軸の輪を1つ出す
    const auto all = [&](const char* key) {
        const PoseField* f = find(g.leg, key);
        if (f && f->unit == PoseUnit::Rotation) for (int i = 0; i < 3; ++i) { out[i].count = 1; out[i].euler = true; out[i].slots[0] = { f, i }; }
    };
    const auto one = [&](int axis, const char* key) {
        const PoseField* f = find(g.leg, key);
        for (int i = 0; f && i < f->Count(); ++i) out[axis].slots[out[axis].count++] = { f, i };
    };
    const bool left = handle == L_THIGH || handle == L_KNEE;
    switch (handle) {
    case R_THIGH: case L_THIGH:
        if (m_Motion == RUN || m_Motion == DASH) { one(0, "thighBack"); one(2, "legAdduct"); }
        else if (strcmp(g.leg, "land") == 0)     one(0, "upLeg");
        else if (strcmp(g.leg, "jump") == 0)     { one(0, left ? "lUpLeg" : "rUpLeg"); one(2, "legOpen"); }
        else                                     all(left ? "lUpLeg" : "rUpLeg");
        break;
    case R_KNEE: case L_KNEE:
        if (m_Motion == RUN || m_Motion == DASH) one(0, "heelKick");
        else if (strcmp(g.leg, "land") == 0)     one(0, "leg");
        else if (strcmp(g.leg, "jump") == 0)     one(0, left ? "lLeg" : "rLeg");
        else                                     all(left ? "lLeg" : "rLeg");
        break;
    case SPINE:
        if (m_Motion == RUN || m_Motion == DASH) one(0, "lean");
        else if (m_Motion == THROW)              { one(0, m_Frame <= 60 ? "leanUp" : "leanFront"); one(1, m_Frame <= 60 ? "twistUp" : "twistFront"); }
        else                                     all("spine");
        break;
    case HEAD:
        if (m_Motion == RUN || m_Motion == DASH) one(0, "headPitch");
        else                                     all("head");
        break;
    case SPINE1: all("spine1"); break;
    case L_ARM:  all("lArm");   break;
    case R_HAND: all("rWrist"); break;                          // 待機だけ。投げでも同じ値を使うので、投げには出さない
    default: break;
    }
}

XMMATRIX PoseEditor::HandleRotation(int handle) const
{
    XMMATRIX m = m_Body.GetNodeMatrix(m_Body.FindNode(HANDLES[handle].node)) * m_Pose.BodyWorld(m_Body, m_Place);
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
    FindRings(m_Selected, m_Rings);
    m_RingHandle = m_Selected;
    m_RingMotion = m_Motion;
    m_RingFrame  = m_Frame;
    m_RingParams = m_DragParams = m_Params;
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
            m_Params = m_RingParams;
        }
        if (total < 0.3f * 0.3f) { ring.count = 0; continue; }   // このコマではほとんど効かない
        XMStoreFloat3(&ring.dir, XMVector3Normalize(dir));
    }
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
    m_DragParams = m_Params;
    if (m_Rings[axis].count == 0) return -1.0f;
    const XMMATRIX before = HandleRotation(handle);
    Turn(axis, angle);
    return XMVectorGetX(XMVector3Length(TurnBetween(before, HandleRotation(handle)) - XMLoadFloat3(&m_Rings[axis].dir) * angle));
}

int PoseEditor::UpdateRings(const Screen& screen, bool canPick, bool& onRing)
{
    const ImGuiIO& io = ImGui::GetIO();
    if (IsDragging()) {
        const float move = (io.MousePos.x - m_DragMouse[0]) * m_DragTangent[0] + (io.MousePos.y - m_DragMouse[1]) * m_DragTangent[1];
        m_TurnAngle = move / (75.0f * m_Scale);                  // 輪の上を動かした長さ = 半径 × 角度
        Turn(m_DragAxis, m_TurnAngle);
    } else {
        MeasureRings();
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const XMVECTOR center = HandlePoint(m_Selected);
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

    const XMMATRIX camera = scene.View(), projection = scene.Projection(view.Width / view.Height);
    const Screen   project{ camera * projection, view, scene.EyePosition(), XMVectorGetY(projection.r[1]) * view.Height * 0.5f };
    const XMVECTOR AXES[3] = { g_XMIdentityR0, g_XMIdentityR1, g_XMIdentityR2 };  // プレイヤーは +Z を向くので、X=右 Y=上 Z=前

    // 動かしている間: マウスの動きを目標の位置に直して、数値を逆算する
    if (IsDragging() && !m_Rotate) {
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
            if (m_Selected == WAIST && i != 1) continue;                         // 腰の項目は高さだけ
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
    }
    for (int h = 0; h < HANDLE_COUNT; ++h) {
        if (!shown[h] || (m_Rotate && IsDragging() && h != m_Selected)) continue;
        const bool  active = h == m_Selected, hot = h == hotHandle;
        const ImU32 color  = active || hot ? IM_COL32(255, 230, 80, 255) : HANDLES[h].side > 0 ? IM_COL32(255, 140, 60, 255) : HANDLES[h].side < 0 ? IM_COL32(70, 170, 255, 255) : IM_COL32(230, 230, 230, 255);
        const float r      = (active || hot ? 7.0f : 5.0f) * m_Scale;
        dl->AddCircleFilled(points[h], r, IM_COL32(0, 0, 0, 120));
        dl->AddCircle(points[h], r, color, 0, 2.0f * m_Scale);
        if (hot) dl->AddText(ImVec2(points[h].x + 11.0f * m_Scale, points[h].y - 20.0f * m_Scale), color, HANDLES[h].label);
    }
    dl->PopClipRect();

    if (canPick && ImGui::IsMouseClicked(0) && (hotAxis >= 0 || hotHandle >= 0)) {
        if (hotHandle >= 0) m_Selected = hotHandle;
        if (m_Playing) { m_Playing = false; Seek(m_Frame); }                     // 動いている途中でつかんだら止める
        m_DragAxis = hotAxis >= 0 ? hotAxis : m_Rotate ? -1 : 3;                 // 回転では、点は選ぶだけ
        m_DragParams = m_Params;
        m_TurnAngle  = 0.0f;
        XMStoreFloat3(&m_DragStart, HandlePoint(m_Selected));
        m_DragTarget   = m_DragStart;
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
        ImGui::TextDisabled("%s", m_Rotate ? "点をクリックすると輪が出る\n輪 = その向きに骨を回す\n赤 = 前後に倒す\n緑 = 左右にひねる\n青 = 横に傾ける"
                                           : "点をクリックすると矢印が出る\n矢印 = その向きだけに動かす\n点   = 画面に沿って動かす\nオレンジ = 右 / 青 = 左");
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
        for (const char* group : groups) {
            ImGui::PushID(group);
            const bool main = group == groups.front();
            if (ImGui::CollapsingHeader(PoseGroupLabel(group), main && !m_ShowAll ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                for (const PoseField& f : PoseFields()) if (strcmp(f.group, group) == 0) DrawField(f);
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void PoseEditor::DrawField(const PoseField& f)
{
    const bool  degree = f.unit == PoseUnit::Angle || f.unit == PoseUnit::Rotation || f.unit == PoseUnit::Phase;
    const float k      = degree ? RAD_TO_DEG : 1.0f;           // 角度は度で見せる
    const float step   = degree ? 0.5f : f.unit == PoseUnit::Frames ? 0.2f : 0.005f;
    const char* format[3] = { "%.3f", nullptr, nullptr };
    switch (f.unit) {
    case PoseUnit::Hand:     format[0] = "右 %.2f";   format[1] = "上 %.2f";   format[2] = "前 %.2f";   break;
    case PoseUnit::Rotation: format[0] = "X %.1f°";   format[1] = "Y %.1f°";   format[2] = "Z %.1f°";   break;
    case PoseUnit::Phase:    format[0] = "昇 %.0f°";  format[1] = "頂 %.0f°";  format[2] = "降 %.0f°";  break;
    case PoseUnit::Angle:    format[0] = "%.1f°";     break;
    case PoseUnit::Frames:   format[0] = "%.0f コマ"; break;
    case PoseUnit::Seconds:  format[0] = "%.2f 秒";   break;
    case PoseUnit::Meters:   format[0] = "%.3f m";    break;
    default: break;
    }

    ImGui::PushID(f.key);
    const bool changed = !Same(f, m_Params, m_Saved);
    if (changed) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 210, 70, 255));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(f.label);
    if (changed) ImGui::PopStyleColor();
    if (f.help[0] && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", f.help);

    float* value = f.Get(m_Params);
    if (ImGui::BeginPopupContextItem("reset")) {
        static const PoseParams defaults;
        if (ImGui::MenuItem("保存済みの値に戻す", nullptr, false, changed)) memcpy(value, f.Get(m_Saved), sizeof(float) * f.Count());
        if (ImGui::MenuItem("最初の値に戻す", nullptr, false, !Same(f, m_Params, defaults))) memcpy(value, f.Get(defaults), sizeof(float) * f.Count());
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

        int frame = m_Frame;
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderInt("##frame", &frame, 0, motion.length, "%d コマ", ImGuiSliderFlags_AlwaysClamp)) { m_Playing = false; Seek(frame); }
    }
    ImGui::End();
}
