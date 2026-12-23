#include "editor_app.h"
#include "fx/effect_json.h"
#include "imgui.h"
#include "ui_parts.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>

namespace fs = std::filesystem;

namespace {
    const char* EFFECT_DIR  = "Assets/effect/";
    const char* RELEASE_DIR = "x64/Release/Assets/effect/";   // Release のゲームが読む場所
    const char* SHADER_DIR  = "EffectLib/Shaders/";
    const char* PREVIEW     = "__preview";
    const size_t MAX_HISTORY = 200;

    bool IsValidName(const char* s)
    {
        if (!*s) return false;
        for (; *s; ++s) {
            const char c = *s;
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
        }
        return true;
    }

    fx::Curve Line(float from, float to)
    {
        fx::Curve c;
        c.count = 2;
        c.keys[0].value = from;
        c.keys[1].time  = 1.0f;
        c.keys[1].value = to;
        return c;
    }

    fx::LayerDef DefaultLayer()
    {
        fx::LayerDef l;
        l.name       = "flash";
        l.shader     = "fx_flash_ps";
        l.sizeStart  = { 1.0f, 0.0f, 0.0f };
        l.sizeEnd    = { 3.0f, 0.0f, 0.0f };
        l.sizeCurve  = Line(0.0f, 1.0f);
        l.alphaCurve = Line(1.0f, 0.0f);
        return l;
    }

    // ---- 値の編集部品。左に名前、右に入力欄 ----

    void Drag(const char* label, float& v, float speed, float lo, float hi, const char* help = nullptr)
    {
        ImGui::PushID(label);
        Label(label, help);
        ImGui::DragFloat("##v", &v, speed, lo, hi, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopID();
    }

    void EditScalar(const char* label, fx::Scalar& s, float speed)
    {
        ImGui::PushID(label);
        Label(label, "左から: 基本の値 / 威力(0〜1)で増える量 / 段階が1上がるごとに増える量");
        ImGui::DragFloat3("##v", &s.base, speed, 0.0f, 0.0f, "%.3f");
        ImGui::PopID();
    }

    void EditRange(const char* label, fx::Range& r, float speed)
    {
        ImGui::PushID(label);
        Label(label, "粒ごとに、この範囲の値を掛ける");
        ImGui::DragFloat2("##v", &r.min, speed, 0.0f, 0.0f, "%.3f");
        ImGui::PopID();
    }

    void EditCurve(const char* label, fx::Curve& c)
    {
        ImGui::PushID(label);
        if (ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen)) {
            float plot[64], top = 1.0f;
            for (int i = 0; i < 64; ++i) { plot[i] = c.Eval(i / 63.0f); top = (std::max)(top, plot[i]); }
            ImGui::PlotLines("##plot", plot, 64, 0, nullptr, 0.0f, top * 1.05f, ImVec2(-1.0f, ImGui::GetFontSize() * 3.2f));

            int remove = -1;
            for (int i = 0; i < c.count; ++i) {
                fx::CurveKey& k = c.keys[i];
                ImGui::PushID(i);
                const float lo = i > 0 ? c.keys[i - 1].time : 0.0f;
                const float hi = i + 1 < c.count ? c.keys[i + 1].time : 1.0f;
                const float w  = ImGui::GetFontSize() * 3.6f;
                ImGui::SetNextItemWidth(w);
                ImGui::DragFloat("##t", &k.time, 0.005f, lo, hi, "t %.2f", ImGuiSliderFlags_AlwaysClamp);
                ImGui::SameLine(); ImGui::SetNextItemWidth(w);
                ImGui::DragFloat("##v", &k.value, 0.005f, 0.0f, 0.0f, "%.2f");
                if (i > 0) {
                    int e = (int)k.ease;
                    ImGui::SameLine(); ImGui::SetNextItemWidth(w * 1.15f);
                    if (ImGui::Combo("##e", &e, "直線\0In\0Out\0")) k.ease = (fx::Ease)e;
                    if (k.ease != fx::Ease::Linear) {
                        ImGui::SameLine(); ImGui::SetNextItemWidth(w * 0.8f);
                        ImGui::DragFloat("##p", &k.power, 0.02f, 0.1f, 10.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
                    }
                }
                if (c.count > 1) { ImGui::SameLine(); if (ImGui::SmallButton("x")) remove = i; }
                ImGui::PopID();
            }
            if (remove >= 0) {
                for (int i = remove; i + 1 < c.count; ++i) c.keys[i] = c.keys[i + 1];
                --c.count;
            }
            if (c.count < fx::MAX_CURVE_KEYS && ImGui::SmallButton("点を追加")) {
                fx::CurveKey k;
                if (c.count > 0) {
                    k = c.keys[c.count - 1];
                    if (k.time >= 1.0f && c.count > 1) {
                        // 最後の点の手前に入れる
                        const float t = (c.keys[c.count - 2].time + 1.0f) * 0.5f;
                        k.value = c.Eval(t);
                        k.time  = t;
                        c.keys[c.count] = c.keys[c.count - 1];
                        c.keys[c.count - 1] = k;
                        ++c.count;
                    } else {
                        k.time = 1.0f;
                        c.keys[c.count++] = k;
                    }
                } else {
                    k.value = 1.0f;
                    c.keys[c.count++] = k;
                }
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

// =================================================================
// 初期化とファイル
// =================================================================
bool EditorApp::Init(ID3D11Device* device, ID3D11DeviceContext* ctx, float uiScale)
{
    m_Ctx   = ctx;
    m_Scale = uiScale;
    if (!m_System.Init(device, ctx, "") || !m_Scene.Init(device)) return false;
    m_PoseReady = m_Pose.Init(device, ctx, uiScale);     // モデルか .cso が無ければ、プレイヤーの画面だけ使えない
    m_OtherScene = m_Scene;
    m_Pose.ResetCamera(m_OtherScene);
    m_PostReady = m_Post.Init(device);     // ゲームを一度もビルドしていなければ false。ポスト処理なしで続ける

    PollShaders();     // 閉じている間に変更された .hlsl を先に反映する
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(SHADER_DIR, ec)) {
        const std::string name = e.path().stem().string();
        if (e.path().extension() != ".hlsl" || name.size() < 3 || name.compare(name.size() - 3, 3, "_ps") != 0) continue;
        if (m_System.GetShaders().Load(name)) AddShaderName(name);
    }
    if (m_ShaderNames.empty()) return false;

    m_Play.pos   = { 0.0f, 1.5f, 0.0f };
    m_Play.dir   = { 0.0f, 0.0f, 1.0f };
    m_Play.level = 4;
    RefreshFiles();
    if (m_Files.empty()) CreateNew("new_effect");
    else                 Open(m_Files[0]);
    return true;
}

void EditorApp::AddShaderName(const std::string& name)
{
    const auto it = std::lower_bound(m_ShaderNames.begin(), m_ShaderNames.end(), name);
    if (it == m_ShaderNames.end() || *it != name) m_ShaderNames.insert(it, name);
}

void EditorApp::PollShaders()
{
    for (const ShaderWatcher::Result& r : m_Watcher.Poll()) {
        if (r.code.empty()) continue;      // エラーは DrawShaderErrors が出す。前のシェーダーで描き続ける
        if (!m_System.ReplaceShader(r.name, r.code)) {
            m_Watcher.SetError(r.name, r.name + ": 使えない形式です(FxParams は 256 バイトまで)");
            continue;
        }
        if (r.name != fx::EffectSystem::VERTEX_SHADER) AddShaderName(r.name);
        m_Ranges.erase(r.name);            // @range も読み直す
        m_Status = r.name + (m_Watcher.WriteCso(r) ? " を反映しました" : " を反映しました(.cso の書き込みは失敗)");
    }
}

void EditorApp::RefreshFiles()
{
    m_Files.clear();
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(EFFECT_DIR, ec)) {
        if (e.path().extension() == ".json") m_Files.push_back(e.path().stem().string());
    }
    std::sort(m_Files.begin(), m_Files.end());
}

void EditorApp::Open(const std::string& name)
{
    fx::EffectDef def;
    std::string   error;
    if (!fx::LoadEffect(EFFECT_DIR + name + ".json", def, &error)) {
        m_Status = "開けません: " + error;
        if (m_History.empty()) CreateNew("new_effect");
        return;
    }
    def.name = name;      // ファイル名と中の名前をずらさない
    m_Def    = def;
    ResetHistory();
    m_SavedText = m_History[0];
    m_Status    = name + " を開きました";
    FrameEffect();
}

void EditorApp::CreateNew(const std::string& name)
{
    m_Def = fx::EffectDef();
    m_Def.name = name;
    m_Def.layers.push_back(DefaultLayer());
    ResetHistory();
    m_SavedText.clear();
    m_Status = name + " を作成しました(未保存)";
}

bool EditorApp::Save()
{
    CommitHistory();
    std::string error;
    if (!fx::SaveEffect(EFFECT_DIR + m_Def.name + ".json", m_Def, &error)) {
        m_Status = "保存できません: " + error;
        return false;
    }
    m_SavedText = m_History[m_HistoryPos];
    m_Status    = m_Def.name + ".json を保存しました";
    std::error_code ec;
    if (fs::exists(RELEASE_DIR, ec) && !fx::SaveEffect(RELEASE_DIR + m_Def.name + ".json", m_Def, &error)) {
        m_Status += "(Release フォルダへの書き込みは失敗)";
    }
    RefreshFiles();
    return true;
}

void EditorApp::Request(Pending action, const std::string& arg)
{
    CommitHistory();
    m_Pending    = action;
    m_PendingArg = arg;
    if (IsDirty()) m_AskSave = true;
    else           RunPending();
}

void EditorApp::RunPending()
{
    const Pending action = m_Pending;
    m_Pending = Pending::None;
    if (action == Pending::Open)  Open(m_PendingArg);
    if (action == Pending::New)   { m_NewName[0] = '\0'; m_AskNew = true; }
    if (action == Pending::Close) {
        if (m_PoseReady && m_Pose.IsDirty()) m_AskPose = true;      // プレイヤー側の未保存も確かめる
        else                                 m_Close = true;
    }
}

void EditorApp::RequestClose() { if (m_Pending == Pending::None) Request(Pending::Close); }

// =================================================================
// 元に戻す / やり直し
// =================================================================
void EditorApp::ResetHistory()
{
    m_History.assign(1, fx::ToJson(m_Def));
    m_HistoryPos = 0;
    m_Layer      = 0;
    m_System.Clear();
    Restart();
}

void EditorApp::CommitHistory()
{
    std::string now = fx::ToJson(m_Def);
    if (now == m_History[m_HistoryPos]) return;
    m_History.resize(m_HistoryPos + 1);
    m_History.push_back(std::move(now));
    if (m_History.size() > MAX_HISTORY) m_History.erase(m_History.begin());
    m_HistoryPos = (int)m_History.size() - 1;
}

void EditorApp::StepHistory(int step)
{
    const int pos = m_HistoryPos + step;
    if (pos < 0 || pos >= (int)m_History.size()) return;
    m_HistoryPos = pos;
    fx::ParseEffect(m_History[pos], m_Def);
}

// =================================================================
// 再生
// =================================================================
float EditorApp::Length() const { return (std::max)(0.05f, fx::Duration(m_Def, m_Play.power, m_Play.level)); }

void EditorApp::Restart()
{
    m_Time = 0.0f;
    if (!m_FixedSeed) m_Seed = m_Seed % 996 + 1;
}

void EditorApp::SetPlayerMode(bool player)
{
    if (player == m_PlayerMode || (player && !m_PoseReady)) return;
    m_PlayerMode = player;
    std::swap(m_Scene, m_OtherScene);       // カメラと背景は画面ごとに覚えておく
}

void EditorApp::Update(float dt)
{
    if (m_PlayerMode) {
        HandleShortcuts();
        DrawMenu();
        m_Pose.Update(dt, m_Scene, SceneViewport());
        DrawViewBar();
        DrawPopups();
        HandleViewport();
        return;
    }
    HandleShortcuts();
    if (m_Playing) {
        m_Time += dt * m_Speed;
        if (m_Time > Length() + 0.25f) {       // 繰り返しの間に少し間を空ける
            if (m_Loop) Restart();
            else { m_Time = Length(); m_Playing = false; }
        }
    }

    DrawMenu();
    DrawFileAndLayers();
    DrawProperties();
    DrawTimeline();
    DrawViewBar();
    DrawShaderErrors();
    DrawPopups();
    HandleViewport();

    // 値をドラッグしている間は積まず、離したときに1回分としてまとめる
    if (!ImGui::IsAnyItemActive()) CommitHistory();
}

void EditorApp::BeginScene(ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport)
{
    m_Target   = target;
    m_Viewport = viewport;
    m_PostOpen = m_PostReady && m_UsePost && m_Post.Begin(m_Ctx, viewport.Width, viewport.Height);
    m_Scene.DrawBackdrop(m_Ctx, viewport.Width / viewport.Height);
    if (m_PlayerMode) return;
    if (m_Def.stage == fx::Stage::AfterPost) EndScene();   // ポスト処理の後に描くエフェクトは、影響を受けない
}

void EditorApp::EndScene()
{
    if (m_PostOpen) m_Post.End(m_Ctx, m_Target, m_Viewport);
    m_PostOpen = false;
}

void EditorApp::DrawEffect()
{
    const float aspect = m_Viewport.Width / m_Viewport.Height;
    if (m_PlayerMode) { m_Pose.Draw(m_Scene, aspect); return; }
    fx::EffectDef preview = m_Def;
    preview.name = PREVIEW;
    m_System.Clear();
    m_Stats = fx::DrawStats();
    if (!m_System.Register(preview)) return;

    fx::PlayParams p = m_Play;
    p.color = { m_Color[0], m_Color[1], m_Color[2] };
    p.seed  = (unsigned)m_Seed;
    m_System.SetTime(m_System.Play(PREVIEW, p), m_Time);
    m_System.Draw(m_Def.stage, m_Scene.View(), m_Scene.Projection(aspect));
    m_Stats = m_System.GetStats();
}

// =================================================================
// 画面
// =================================================================
D3D11_VIEWPORT EditorApp::SceneViewport() const
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float top = ImGui::GetFrameHeight(), left = 250.0f * m_Scale;
    return { left, top, (std::max)(1.0f, d.x - left - 370.0f * m_Scale), (std::max)(1.0f, d.y - top - (m_PlayerMode ? PoseEditor::TIMELINE_HEIGHT : 210.0f) * m_Scale), 0.0f, 1.0f };
}

void EditorApp::DrawViewBar()
{
    const D3D11_VIEWPORT vp = SceneViewport();
    ImGui::SetNextWindowPos(ImVec2(vp.TopLeftX + 8.0f * m_Scale, vp.TopLeftY + vp.Height - 8.0f * m_Scale), 0, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    if (ImGui::Begin("viewbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("背景");
        for (int i = 0; i < PreviewScene::LOOK_COUNT; ++i) {
            ImGui::SameLine();
            if (ImGui::RadioButton(PreviewScene::LookName(i), m_Scene.look == i)) m_Scene.look = i;
        }
        ImGui::SameLine();
        if (ImGui::Button("全体を映す")) FrameAll();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("全体が収まる距離にする(F)");
        ImGui::SameLine();
        ImGui::TextDisabled("1マス = 1m");
    }
    ImGui::End();
}

void EditorApp::FrameAll()
{
    if (m_PlayerMode) m_Pose.ResetCamera(m_Scene);
    else              FrameEffect();
}

// 再生中に粒が通る範囲を調べる。ほとんど見えない粒は数えない
void EditorApp::FrameEffect()
{
    using namespace DirectX;
    XMVECTOR lo = XMVectorReplicate(1e9f), hi = XMVectorReplicate(-1e9f);
    const float length = Length();
    fx::Instance buf[fx::MAX_PARTICLES];
    for (int step = 0; step <= 16; ++step) {
        for (int l = 0; l < (int)m_Def.layers.size(); ++l) {
            const int n = fx::BuildInstances(m_Def.layers[l], l, m_Play, (unsigned)m_Seed, length * step / 16.0f, buf, fx::MAX_PARTICLES);
            for (int i = 0; i < n; ++i) {
                if (buf[i].color.w < 0.1f) continue;
                const XMVECTOR c = XMLoadFloat3(&buf[i].center), r = XMVectorReplicate(buf[i].size * 0.5f);
                lo = XMVectorMin(lo, c - r);
                hi = XMVectorMax(hi, c + r);
            }
        }
    }
    if (XMVectorGetX(lo) > XMVectorGetX(hi)) return;      // 何も見えない
    const XMVECTOR half = (hi - lo) * 0.5f;
    XMFLOAT3 center, h;
    XMStoreFloat3(&center, (lo + hi) * 0.5f);
    XMStoreFloat3(&h, half);
    m_Scene.Frame(center, (std::max)(h.x, (std::max)(h.y, h.z)));   // 板は常にこちらを向くので、対角までは要らない
}

// コンパイルできないシェーダーがある間、シーンの上端に理由を出す
void EditorApp::DrawShaderErrors()
{
    if (m_Watcher.Errors().empty()) return;
    const D3D11_VIEWPORT vp = SceneViewport();
    ImGui::SetNextWindowPos(ImVec2(vp.TopLeftX, vp.TopLeftY));
    ImGui::SetNextWindowSize(ImVec2(vp.Width, (std::min)(vp.Height * 0.5f, ImGui::GetTextLineHeight() * 9.0f)));
    if (ImGui::Begin("シェーダーのエラー(前のシェーダーで表示中)", nullptr, PANEL)) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
        for (const auto& e : m_Watcher.Errors()) ImGui::TextWrapped("%s", e.second.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

void EditorApp::DrawMenu()
{
    if (!ImGui::BeginMainMenuBar()) return;
    // 画面の切り替え
    if (ImGui::RadioButton("エフェクト", !m_PlayerMode)) SetPlayerMode(false);
    ImGui::BeginDisabled(!m_PoseReady);
    if (ImGui::RadioButton("プレイヤー", m_PlayerMode)) SetPlayerMode(true);
    ImGui::EndDisabled();
    ImGui::Separator();
    if (ImGui::BeginMenu("ファイル")) {
        if (ImGui::MenuItem("新規...", "Ctrl+N", false, !m_PlayerMode)) Request(Pending::New);
        if (ImGui::MenuItem("保存", "Ctrl+S"))    SaveCurrent();
        ImGui::Separator();
        if (ImGui::MenuItem("終了"))              Request(Pending::Close);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("編集")) {
        if (ImGui::MenuItem("元に戻す", "Ctrl+Z", false, m_PlayerMode ? m_Pose.CanStep(-1) : m_HistoryPos > 0)) StepCurrent(-1);
        if (ImGui::MenuItem("やり直し", "Ctrl+Y", false, m_PlayerMode ? m_Pose.CanStep(1) : m_HistoryPos + 1 < (int)m_History.size())) StepCurrent(1);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("表示")) {
        if (ImGui::MenuItem("全体を映す", "F")) FrameAll();
        if (ImGui::MenuItem("カメラを戻す", "Home")) ResetCamera();
        ImGui::MenuItem("ゲームと同じポスト処理", nullptr, &m_UsePost, m_PostReady);
        ImGui::Separator();
        for (int i = 0; i < PreviewScene::LOOK_COUNT; ++i) {
            const char key[2] = { (char)('1' + i), '\0' };
            if (ImGui::MenuItem((std::string("背景: ") + PreviewScene::LookName(i)).c_str(), key, m_Scene.look == i)) m_Scene.look = i;
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    const bool dirty = m_PlayerMode ? m_Pose.IsDirty() : IsDirty();
    ImGui::Text("%s%s", m_PlayerMode ? "プレイヤーの姿勢" : m_Def.name.c_str(), dirty ? " *未保存" : "");
    ImGui::Separator();
    ImGui::TextDisabled("%s", (m_PlayerMode ? m_Pose.Status() : m_Status).c_str());
    ImGui::EndMainMenuBar();
}

void EditorApp::SaveCurrent()          { if (m_PlayerMode) m_Pose.Save(); else Save(); }
void EditorApp::StepCurrent(int step)  { if (m_PlayerMode) m_Pose.StepHistory(step); else StepHistory(step); }
void EditorApp::ResetCamera()          { if (m_PlayerMode) m_Pose.ResetCamera(m_Scene); else m_Scene.ResetCamera(); }

void EditorApp::DrawFileAndLayers()
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float top = ImGui::GetFrameHeight(), w = 250.0f * m_Scale, bottom = 210.0f * m_Scale;
    const float fileH = (d.y - top - bottom) * 0.38f;

    if (BeginPanel("エフェクト", 0, top, w, fileH)) {
        if (ImGui::Button("新規")) Request(Pending::New);
        ImGui::SameLine();
        if (ImGui::Button("保存")) Save();
        ImGui::BeginChild("files", ImVec2(0, 0), true);
        std::string open;
        for (const std::string& f : m_Files) {
            if (ImGui::Selectable(f.c_str(), f == m_Def.name) && f != m_Def.name) open = f;
        }
        ImGui::EndChild();
        if (!open.empty()) Request(Pending::Open, open);
    }
    ImGui::End();

    if (BeginPanel("レイヤー", 0, top + fileH, w, d.y - top - bottom - fileH)) {
        std::vector<fx::LayerDef>& ls = m_Def.layers;
        m_Layer = (std::max)(0, (std::min)(m_Layer, (int)ls.size() - 1));
        const bool has = !ls.empty();

        if (ImGui::Button("追加")) {
            ls.insert(ls.begin() + (has ? m_Layer + 1 : 0), DefaultLayer());
            if (has) ++m_Layer;
        }
        ImGui::BeginDisabled(!has);
        ImGui::SameLine();
        if (ImGui::Button("複製") && has) { const fx::LayerDef copy = ls[m_Layer]; ls.insert(ls.begin() + m_Layer + 1, copy); ++m_Layer; }
        ImGui::SameLine();
        if (ImGui::Button("削除") && has) { ls.erase(ls.begin() + m_Layer); m_Layer = (std::max)(0, m_Layer - 1); }
        ImGui::SameLine();
        if (ImGui::ArrowButton("up", ImGuiDir_Up) && m_Layer > 0) { std::swap(ls[m_Layer], ls[m_Layer - 1]); --m_Layer; }
        ImGui::SameLine();
        if (ImGui::ArrowButton("down", ImGuiDir_Down) && m_Layer + 1 < (int)ls.size()) { std::swap(ls[m_Layer], ls[m_Layer + 1]); ++m_Layer; }
        ImGui::EndDisabled();

        ImGui::BeginChild("layers", ImVec2(0, 0), true);
        for (int i = 0; i < (int)ls.size(); ++i) {
            ImGui::PushID(i);
            ImGui::Checkbox("##visible", &ls[i].visible);
            ImGui::SameLine();
            if (ImGui::Selectable(ls[i].name.empty() ? "(名前なし)" : ls[i].name.c_str(), i == m_Layer)) m_Layer = i;
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void EditorApp::DrawProperties()
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float top = ImGui::GetFrameHeight(), w = 370.0f * m_Scale, bottom = 210.0f * m_Scale;
    if (BeginPanel("設定", d.x - w, top, w, d.y - top - bottom)) {
        if (ImGui::CollapsingHeader("エフェクト全体")) {
            int stage = (int)m_Def.stage;
            Label("描く順番", "ポスト処理の前に描くと、ブルームなどの影響を受ける");
            if (ImGui::Combo("##stage", &stage, "ポスト処理の前\0ポスト処理の後\0")) m_Def.stage = (fx::Stage)stage;
        }
        if (m_Def.layers.empty()) {
            ImGui::TextDisabled("レイヤーがありません");
        } else {
            m_Layer = (std::max)(0, (std::min)(m_Layer, (int)m_Def.layers.size() - 1));
            fx::LayerDef& l = m_Def.layers[m_Layer];
            ImGui::PushID(m_Layer);

            if (ImGui::CollapsingHeader("基本", ImGuiTreeNodeFlags_DefaultOpen)) {
                char name[64];
                strncpy_s(name, l.name.c_str(), _TRUNCATE);
                Label("名前");
                if (ImGui::InputText("##name", name, sizeof(name))) l.name = name;
                Label("シェーダー");
                if (ImGui::BeginCombo("##shader", l.shader.c_str())) {
                    for (const std::string& s : m_ShaderNames) {
                        if (ImGui::Selectable(s.c_str(), s == l.shader) && s != l.shader) { l.shader = s; l.params.clear(); }
                    }
                    ImGui::EndCombo();
                }
                int blend = (int)l.blend;
                Label("合成");
                if (ImGui::Combo("##blend", &blend, "通常(アルファ)\0加算\0")) l.blend = (fx::Blend)blend;
                Label("出す段階", "この段階以上のときだけ出す");
                ImGui::SliderInt("##min", &l.minLevel, 0, 4);
                Label("物に隠れる", "ゲーム内で、手前の物体に隠れるようにする");
                ImGui::Checkbox("##depth", &l.depthTest);
                Drag("開始(秒)", l.delay, 0.005f, 0.0f, 10.0f);
                EditScalar("寿命(秒)", l.life, 0.005f);
                EditRange("寿命の幅", l.lifeRandom, 0.01f);
                EditScalar("個数", l.count, 0.1f);
                Label("色", "再生時の色に掛ける。ポスト処理の前に描くとき、1 より大きくすると光がにじむ(fx_puff_ps。他の部品は明るさを 1 に揃えている)");
                ImGui::ColorEdit4("##color", l.color, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR);
            }
            if (ImGui::CollapsingHeader("見た目(シェーダー)", ImGuiTreeNodeFlags_DefaultOpen)) DrawShaderParams(l);
            if (ImGui::CollapsingHeader("大きさ", ImGuiTreeNodeFlags_DefaultOpen)) {
                EditScalar("始め(m)", l.sizeStart, 0.02f);
                EditScalar("終わり(m)", l.sizeEnd, 0.02f);
                EditRange("ばらつき", l.sizeRandom, 0.01f);
                Drag("持ち上げ", l.lift, 0.01f, -1.0f, 1.0f, "大きさ×この値だけ上げる。0.5 で板の下端が発生位置に付く");
                EditCurve("大きさの変化", l.sizeCurve);
            }
            if (ImGui::CollapsingHeader("濃さ", ImGuiTreeNodeFlags_DefaultOpen)) EditCurve("濃さの変化", l.alphaCurve);
            if (ImGui::CollapsingHeader("出る場所")) {
                int shape = (int)l.emit.shape;
                Label("形", "箱と輪は水平面の上");
                if (ImGui::Combo("##shape", &shape, "点\0箱\0輪\0")) l.emit.shape = (fx::Shape)shape;
                if (l.emit.shape == fx::Shape::Box) Drag("広さ(m)", l.emit.radius.max, 0.01f, 0.0f, 20.0f, "一辺の半分");
                if (l.emit.shape == fx::Shape::Ring) {
                    Label("距離(m)", "中心からの距離の範囲");
                    ImGui::DragFloat2("##radius", &l.emit.radius.min, 0.01f, 0.0f, 20.0f, "%.3f");
                    Drag("角度のずれ", l.emit.angleRandom, 0.01f, 0.0f, 3.142f, "等間隔からのずれの上限(ラジアン)");
                }
                Drag("向きへずらす", l.emit.dirOffset, 0.01f, -20.0f, 20.0f, "マイナスなら反対側から出る");
            }
            if (ImGui::CollapsingHeader("動き")) {
                EditScalar("速さ(m/s)", l.motion.speed, 0.02f);
                EditRange("ばらつき", l.motion.speedRandom, 0.05f);
                Drag("向きへ寄せる", l.motion.dirBias, 0.01f, -10.0f, 10.0f, "マイナスなら反対側へ飛ぶ");
                Drag("上へ寄せる", l.motion.upBias, 0.01f, -10.0f, 10.0f);
                Label("水平に出す");
                ImGui::Checkbox("##flat", &l.motion.flat);
                Label("速さを揃える", "外すと、向きを強く寄せた粒ほど速くなる");
                ImGui::Checkbox("##normalize", &l.motion.normalize);
                Drag("減速", l.motion.drag, 0.005f, 0.0f, 1.0f, "寿命の終わりまでに進む距離が減る割合");
                Drag("急な減速", l.motion.damping, 0.05f, 0.0f, 50.0f, "大きいほど、勢いよく出てすぐ止まる(砂埃など)");
                Drag("重力", l.motion.gravity, 0.1f, -100.0f, 100.0f);
                Drag("上昇(m/s)", l.motion.rise, 0.01f, -20.0f, 20.0f, "一定の速さで昇る");
            }
            if (ImGui::CollapsingHeader("尾")) {
                Label("枚数", "1 = 尾なし");
                ImGui::SliderInt("##trail", &l.trail.count, 1, fx::MAX_TRAIL);
                Drag("間隔(秒)", l.trail.interval, 0.001f, 0.0f, 1.0f);
                Label("大きさ");
                ImGui::DragFloat4("##ts", l.trail.size, 0.01f, 0.0f, 4.0f, "%.2f");
                Label("濃さ");
                ImGui::DragFloat4("##ta", l.trail.alpha, 0.01f, 0.0f, 4.0f, "%.2f");
            }
            ImGui::PopID();
        }
    }
    ImGui::End();
}

// シェーダーの変数から項目を自動で並べる
void EditorApp::DrawShaderParams(fx::LayerDef& l)
{
    const fx::ElementShader* shader = m_System.GetShaders().Find(l.shader);
    if (!shader) { ImGui::TextDisabled("シェーダーが見つかりません"); return; }
    const auto& ranges = Ranges(l.shader);

    for (const fx::ParamInfo& info : shader->params) {
        auto it = std::find_if(l.params.begin(), l.params.end(), [&](const fx::ShaderParam& p) { return p.name == info.name && p.components == info.components; });
        const bool changed = it != l.params.end();
        float v[4];
        memcpy(v, changed ? it->value : info.defaults, sizeof(v));

        ImGui::PushID(info.name.c_str());
        if (ImGui::SmallButton(changed ? "戻" : "  ") && changed) { l.params.erase(it); ImGui::PopID(); continue; }
        if (changed && ImGui::IsItemHovered()) ImGui::SetTooltip("初期値に戻す");
        ImGui::SameLine();
        const auto r = ranges.find(info.name);
        const float lo = r != ranges.end() ? r->second.min : 0.0f, hi = r != ranges.end() ? r->second.max : 0.0f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.52f);
        const bool edited = hi > lo ? ImGui::SliderScalarN("##v", ImGuiDataType_Float, v, info.components, &lo, &hi, "%.3f")
                                    : ImGui::DragScalarN("##v", ImGuiDataType_Float, v, info.components, 0.01f, nullptr, nullptr, "%.3f");
        ImGui::SameLine();
        ImGui::TextUnformatted(info.name.c_str());
        ImGui::PopID();
        if (!edited) continue;

        if (!changed) {
            // シェーダー側で float の数を変えたときの、古い値を捨てる
            l.params.erase(std::remove_if(l.params.begin(), l.params.end(), [&](const fx::ShaderParam& p) { return p.name == info.name; }), l.params.end());
            fx::ShaderParam p;
            p.name       = info.name;
            p.components = info.components;
            l.params.push_back(p);
            it = l.params.end() - 1;
        }
        memcpy(it->value, v, sizeof(v));
    }
}

// .hlsl の「float Name = ...; // @range(最小, 最大)」を読む
const std::map<std::string, EditorApp::ParamRange>& EditorApp::Ranges(const std::string& shader)
{
    const auto found = m_Ranges.find(shader);
    if (found != m_Ranges.end()) return found->second;

    auto& out = m_Ranges[shader];
    std::ifstream file(SHADER_DIR + shader + ".hlsl");
    const std::regex re(R"(float\d?\s+(\w+)[^;]*;\s*//\s*@range\(\s*([-\d.]+)\s*,\s*([-\d.]+)\s*\))");
    for (std::string line; std::getline(file, line);) {
        std::smatch m;
        if (std::regex_search(line, m, re)) out[m[1]] = { (float)atof(m[2].str().c_str()), (float)atof(m[3].str().c_str()) };
    }
    return out;
}

void EditorApp::DrawTimeline()
{
    const ImVec2 d = ImGui::GetIO().DisplaySize;
    const float h = 210.0f * m_Scale;
    if (BeginPanel("タイムライン", 0, d.y - h, d.x, h)) {
        if (ImGui::Button(m_Playing ? "停止" : "再生")) {
            m_Playing = !m_Playing;
            if (m_Playing && m_Time >= Length()) Restart();
        }
        ImGui::SameLine(); if (ImGui::Button("最初から")) { Restart(); m_Playing = true; }
        ImGui::SameLine(); ImGui::Checkbox("ループ", &m_Loop);
        ImGui::SameLine(); ImGui::Checkbox("散り方を固定", &m_FixedSeed);
        const float w = 90.0f * m_Scale;
        ImGui::SameLine(); ImGui::SetNextItemWidth(w); ImGui::SliderFloat("速度", &m_Speed, 0.05f, 2.0f, "%.2fx");
        ImGui::SameLine(); ImGui::SetNextItemWidth(w); ImGui::SliderFloat("威力", &m_Play.power, 0.0f, 1.0f, "%.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(w); ImGui::SliderInt("段階", &m_Play.level, 0, 4);
        ImGui::SameLine(); ImGui::ColorEdit3("色", m_Color, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine(); ImGui::SetNextItemWidth(w * 1.8f); ImGui::DragFloat3("向き", &m_Play.dir.x, 0.01f, -1.0f, 1.0f, "%.2f");
        ImGui::SameLine(); ImGui::SetNextItemWidth(w * 0.7f); ImGui::DragFloat("高さ", &m_Play.pos.y, 0.02f, 0.0f, 20.0f, "%.2f");
        ImGui::SameLine();
        ImGui::TextDisabled("描画 %d回 / 板 %d枚 / GPU %.2fms", m_Stats.drawCalls, m_Stats.instances, m_GpuMs);

        ImGui::BeginChild("tracks", ImVec2(0, 0), true);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float  nameW = 130.0f * m_Scale, rowH = ImGui::GetFrameHeight();
        const float  width = (std::max)(50.0f, ImGui::GetContentRegionAvail().x - nameW);
        const float  span  = Length() * 1.1f;
        const float  px    = width / span;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float  x0 = origin.x + nameW;

        // 目盛り。ここを押すとその時刻へ移る
        ImGui::SetCursorScreenPos(ImVec2(x0, origin.y));
        ImGui::InvisibleButton("ruler", ImVec2(width, rowH));
        if (ImGui::IsItemActive()) {
            m_Time    = (std::max)(0.0f, (std::min)((ImGui::GetIO().MousePos.x - x0) / px, Length()));
            m_Playing = false;
        }
        dl->AddRectFilled(ImVec2(x0, origin.y), ImVec2(x0 + width, origin.y + rowH), IM_COL32(40, 43, 52, 255));
        const float step = span > 4.0f ? 1.0f : (span > 1.5f ? 0.5f : 0.1f);
        for (int i = 0; i * step <= span; ++i) {
            char t[16];
            sprintf_s(t, "%.1f", i * step);
            const float x = x0 + i * step * px;
            dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + rowH), IM_COL32(100, 105, 120, 255));
            dl->AddText(ImVec2(x + 3, origin.y + 2), IM_COL32(170, 175, 190, 255), t);
        }

        // レイヤーごとの帯。左右に動かすと開始時刻が変わる
        for (int i = 0; i < (int)m_Def.layers.size(); ++i) {
            fx::LayerDef& l = m_Def.layers[i];
            const float y = origin.y + (i + 1) * (rowH + 3.0f);
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(ImVec2(origin.x, y));
            if (ImGui::Selectable(l.name.empty() ? "(名前なし)" : l.name.c_str(), i == m_Layer, 0, ImVec2(nameW - 8.0f, rowH - 4.0f))) m_Layer = i;

            const float x1 = x0 + l.delay * px;
            const float len = (std::max)(4.0f, l.life.Eval(m_Play.power, m_Play.level) * px);
            ImGui::SetCursorScreenPos(ImVec2(x1, y));
            ImGui::InvisibleButton("bar", ImVec2(len, rowH));
            if (ImGui::IsItemActivated()) m_Layer = i;
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 2.0f)) l.delay = (std::max)(0.0f, l.delay + ImGui::GetIO().MouseDelta.x / px);
            const bool shown = l.visible && m_Play.level >= l.minLevel;
            const ImU32 col = !shown ? IM_COL32(65, 68, 78, 255) : (i == m_Layer ? IM_COL32(245, 150, 60, 255) : IM_COL32(75, 125, 200, 255));
            dl->AddRectFilled(ImVec2(x1, y), ImVec2(x1 + len, y + rowH), col, 4.0f);
            ImGui::PopID();
        }
        const float tx = x0 + (std::min)(m_Time, span) * px;
        dl->AddLine(ImVec2(tx, origin.y), ImVec2(tx, origin.y + (m_Def.layers.size() + 1) * (rowH + 3.0f)), IM_COL32(255, 80, 80, 255), 2.0f);
        ImGui::EndChild();
    }
    ImGui::End();
}

void EditorApp::DrawPopups()
{
    if (m_AskSave) { ImGui::OpenPopup("保存の確認"); m_AskSave = false; }
    if (ImGui::BeginPopupModal("保存の確認", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s は保存されていません。", m_Def.name.c_str());
        if (ImGui::Button("保存する"))     { ImGui::CloseCurrentPopup(); if (Save()) RunPending(); else m_Pending = Pending::None; }
        ImGui::SameLine();
        if (ImGui::Button("保存しない"))   { ImGui::CloseCurrentPopup(); RunPending(); }
        ImGui::SameLine();
        if (ImGui::Button("キャンセル"))   { ImGui::CloseCurrentPopup(); m_Pending = Pending::None; }
        ImGui::EndPopup();
    }

    if (m_AskPose) { ImGui::OpenPopup("姿勢の保存の確認"); m_AskPose = false; }
    if (ImGui::BeginPopupModal("姿勢の保存の確認", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("プレイヤーの姿勢は保存されていません。");
        if (ImGui::Button("保存する"))   { ImGui::CloseCurrentPopup(); m_Close = m_Pose.Save(); }
        ImGui::SameLine();
        if (ImGui::Button("保存しない")) { ImGui::CloseCurrentPopup(); m_Close = true; }
        ImGui::SameLine();
        if (ImGui::Button("キャンセル")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (m_AskNew) { ImGui::OpenPopup("新しいエフェクト"); m_AskNew = false; }
    if (ImGui::BeginPopupModal("新しいエフェクト", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("名前(英数字と _)", m_NewName, sizeof(m_NewName));
        const bool exists = std::find_if(m_Files.begin(), m_Files.end(), [&](const std::string& f) { return _stricmp(f.c_str(), m_NewName) == 0; }) != m_Files.end();
        if (exists) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "同じ名前があります");
        ImGui::BeginDisabled(exists || !IsValidName(m_NewName));
        if (ImGui::Button("作成")) { CreateNew(m_NewName); ImGui::CloseCurrentPopup(); }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("キャンセル")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void EditorApp::HandleViewport()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantCaptureMouse || (m_PlayerMode && m_Pose.IsDragging())) return;
    if (ImGui::IsMouseDown(0) || ImGui::IsMouseDown(1)) m_Scene.Orbit(io.MouseDelta.x, io.MouseDelta.y);
    if (ImGui::IsMouseDown(2)) m_Scene.Pan(io.MouseDelta.x, io.MouseDelta.y);
    if (io.MouseWheel != 0.0f) m_Scene.Zoom(io.MouseWheel);
}

void EditorApp::HandleShortcuts()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    if (io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_S, false)) SaveCurrent();
        if (ImGui::IsKeyPressed(ImGuiKey_N, false) && !m_PlayerMode) Request(Pending::New);
        if (ImGui::IsKeyPressed(ImGuiKey_Z)) StepCurrent(-1);
        if (ImGui::IsKeyPressed(ImGuiKey_Y)) StepCurrent(1);
        return;
    }
    if (m_PlayerMode) m_Pose.HandleShortcuts();
    else if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        m_Playing = !m_Playing;
        if (m_Playing && m_Time >= Length()) Restart();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) ResetCamera();
    if (ImGui::IsKeyPressed(ImGuiKey_F, false))    FrameAll();
    for (int i = 0; i < PreviewScene::LOOK_COUNT; ++i) {
        if (ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_1 + i), false)) m_Scene.look = i;
    }
}
