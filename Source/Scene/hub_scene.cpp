#include <algorithm>
#include <vector>
#include <fstream>
#include "hub_scene.h"
#include "localization.h"
#include "fire_effect.h"
#include "ambient_effect.h"
#include "grass_system.h"
#include "hill_terrain.h"
#include "ui_theme.h"
#include "manager.h"
#include "player.h"
#include "player_visual.h"
#include "renderer.h"
#include "enemy.h"
#include "wall.h"
#include "prop_model.h"
#include "skinned_prop.h"
#include "field.h"
#include "town_backdrop.h"
#include "collision_system.h"
#include "collision.h"
#include "progression_manager.h"
#include "save_system.h"
#include "sound_manager.h"
#include "camera.h"
#include "input.h"
#include "player_controller.h"
#include "game_constants.h"
#include "imgui/imgui.h"
#include "mesh_collider.h"

using namespace DirectX;

namespace {
    const XMFLOAT3 FORGE_POS = XMFLOAT3(-12.0f, 0.0f, 13.0f);
    const XMFLOAT3 GATE_POS  = XMFLOAT3(0.0f, 0.0f, 19.0f);   // 道の突き当たり（北端の中央）
    const float INTERACT_RADIUS = 4.0f;

    // 強化の魔方陣（工房の像の手前の地面）
    const XMFLOAT3 MAGIC_POS = XMFLOAT3(-12.0f, -1.0f, 13.0f);   // 像の台座の円盤の中心(FORGE_POSと同じ)
    const float MAGIC_RADIUS     = 2.2f;     // 魔方陣の半径
    const float ENHANCE_WALK_SPD = 0.045f;   // 歩く速さ(1フレームの移動量。ジワーっと)
    const int   ENHANCE_FLASH_FRAMES = 150;  // 到着後に光る長さ(強化項目の表示もこの間)
    const char* ENHANCE_NAMES[] = {
        "Heavy Throw", "Giant Spin", "Quick Grab", "Dash Cancel", "Quick Turn",
        "Counter Shock", "Parry Extension", "Material Vacuum", "Toughness Lv1", "Toughness Lv2"
    };

    // 台座(メッシュ当たり判定を持つ物)も含めた、その場所の床の高さ
    float FloorYAt(float x, float z)
    {
        float y = -1.0f;
        for (GameObject* obj : Manager::GetCategoryList(ObjectType::Prop)) {
            if (const MeshCollider* mesh = obj->GetMeshCollider()) y = mesh->FloorAt(x, z, y);
        }
        return y;
    }
}

HubScene::HubScene()
    : m_IsWorkshopOpen(false)
    , m_IsQuestMenuOpen(false)
    , m_NearFacility(0)
    , m_SelectedAbilityIndex(0)
    , m_SelectedQuestIndex(0)
{
}

HubScene::~HubScene()
{
}

void HubScene::Init()
{
    m_IsWorkshopOpen = false;
    m_IsQuestMenuOpen = false;
    m_NearFacility = 0;
    m_EnhanceWalking = false;
    m_EnhanceFlash = 0;
    m_EnhanceTime = 0;
    m_SelectedAbilityIndex = 0;
    m_SelectedQuestIndex = 0;

    // 拠点キャンプ到達時にチュートリアル完了を記録・保存
    SaveSystem::SetTutorialCompleted(true);
    SaveSystem::Save();

    // 1. 地面と空
    TownBackdrop::Build(true);   // 床・道・空・家・自然物・草・丘（他のシーンと共用）

    // 2. プレイヤー（広場南側からキャンプ全体を見渡せる位置にスポーン）
    Player* player = Manager::AddGameObject<Player>();
    player->SetPosition(XMFLOAT3(0.0f, -0.5f, -6.0f));
    player->SetRotation(XMFLOAT3(0.0f, 0.0f, 0.0f));

    if (g_Camera) {
        g_Camera->SetAngles(0.28f, 0.0f);
    }
    
    // 3. 拠点の外周壁 (44m x 44m) - プレイヤーの落下防止境界（広大な開放感）
    Wall::CreateBoundaryWalls(22.0f, 4.0f, 1.5f, 1.0f, false);   // 当たり判定のみ（見た目は柵と遠景の山）

    // プロップ配置ヘルパー（collSizeが(0,0,0)の場合は当たり判定なし）

    // =================================================================
    // 4. キャラバン・ベースキャンプ 広々プロップ配置（44m x 44m空間）
    // =================================================================

    // --- (A) 広場中央：憩いの焚き火エリア ---


    // --- (C) 北西エリア：工房・鍛冶屋エリア ---
    SkinnedProp* buffStatue = Manager::AddGameObject<SkinnedProp>();
    if (buffStatue) {
        buffStatue->KeepTriangles();
        buffStatue->SetStatueFigureScale(Constants::Hub::FORGE_FIGURE_SCALE);
    }
    if (buffStatue && buffStatue->LoadModel("Assets/model/BuffStatue.glb", 0.0f, Constants::Hub::FORGE_STATUE_HEIGHT)) {
        buffStatue->SetPosition(XMFLOAT3(FORGE_POS.x, -1.0f, FORGE_POS.z));
        buffStatue->SetRotation(XMFLOAT3(0.0f, XMConvertToRadians(Constants::Hub::FORGE_STATUE_YAW_DEG), 0.0f));
        buffStatue->UseStatueShader();
        buffStatue->BuildMeshCollision(-1.0f);   // 台座に乗れて、石柱とフクロウは形どおりに止まる
    }

    // --- (D) 北東エリア：出撃ゲート・クエスト掲示板エリア ---

    // 出撃ゲート（Quest Gate）柱オブジェクト
    Wall* gateL = Manager::AddGameObject<Wall>();
    // 道(幅6m)の両端に太い柱を立て、上に梁を渡す大きな門。柱の内側の通り幅は4.8m
    gateL->SetPosition(XMFLOAT3(GATE_POS.x - 3.0f, 2.25f, GATE_POS.z));
    gateL->SetScale(XMFLOAT3(1.2f, 6.5f, 1.2f));

    Wall* gateR = Manager::AddGameObject<Wall>();
    gateR->SetPosition(XMFLOAT3(GATE_POS.x + 3.0f, 2.25f, GATE_POS.z));
    gateR->SetScale(XMFLOAT3(1.2f, 6.5f, 1.2f));

    Wall* gateTop = Manager::AddGameObject<Wall>();
    gateTop->SetPosition(XMFLOAT3(GATE_POS.x, 5.0f, GATE_POS.z));
    gateTop->SetScale(XMFLOAT3(7.2f, 1.0f, 1.3f));
    gateL->SetOutline(false);   // 門はアウトラインなし
    gateR->SetOutline(false);
    gateTop->SetOutline(false);

    // --- 松明（夜は橙色の点光源になる）。モデルは使わず、ゲートの柱の手前に腕木と火皿を付けて炎を灯す ---
    for (int side = -1; side <= 1; side += 2) {
        const float tx = GATE_POS.x + 3.0f * (float)side;
        const float tz = GATE_POS.z - 0.6f;                    // 柱の手前の面
        Wall* arm = Manager::AddGameObject<Wall>();            // 柱から突き出す腕木
        arm->SetPosition(XMFLOAT3(tx, 2.15f, tz - 0.25f));
        arm->SetScale(XMFLOAT3(0.16f, 0.16f, 0.55f));
        arm->SetOutline(false);
        Wall* bowl = Manager::AddGameObject<Wall>();           // 炎をのせる火皿
        bowl->SetPosition(XMFLOAT3(tx, 2.3f, tz - 0.6f));
        bowl->SetScale(XMFLOAT3(0.5f, 0.14f, 0.5f));
        bowl->SetOutline(false);
        FireEffect::AddTorch(XMFLOAT3(tx, 2.4f, tz - 0.6f));
    }

    // --- (E) 北中央：修練エリア（試し振りサンドバッグ） ---
    Enemy* dummy = Manager::AddGameObject<Enemy>();
    dummy->SetPosition(XMFLOAT3(13.0f, -0.5f, 14.0f));
    dummy->SetSandbag(true, 999999);
    dummy->SetNoDrop(true);
}

void HubScene::Uninit()
{
    Input::SetMouseLocked(false);
}

void HubScene::Update()
{
    UpdateFacilities();
    UpdateEnhanceWalk();

    // 修練サンドバッグが壊れたら少し待って同じ場所に復活させる（無限に練習できる）
    // 落下・場外・長時間飛びっぱなしなど戻れない状態なら強制的に消して復活させる
    Enemy* cur = Manager::GetGameObject<Enemy>();
    if (cur) {
        Player* pl = Manager::GetGameObject<Player>();
        XMFLOAT3 p = cur->GetPosition();
        float dx = p.x - 13.0f, dz = p.z - 14.0f;
        bool lost = (p.y < -5.0f) || (dx * dx + dz * dz > 60.0f * 60.0f);
        const bool grabbed = (pl && pl->GetGrabbedEnemy() == cur);
        if (cur->GetEnemyState() == EnemyState::NORMAL || grabbed) {
            m_SandbagStuckTimer = 0;
        } else if (++m_SandbagStuckTimer > 600) {
            lost = true; // 10秒以上NORMALに戻らない
        }
        // プレイヤーが行けない場所(外周壁の外・屋根の上など)に静止していたら1.5秒で復活
        const float LIMIT = 23.0f;      // 外周壁(±22m)の外
        const float ROOF_Y = 4.0f;      // 屋根など高所
        bool unreachable = !grabbed && (p.x > LIMIT || p.x < -LIMIT || p.z > LIMIT || p.z < -LIMIT || p.y < -2.0f ||
                                        (p.y > ROOF_Y && cur->GetEnemyState() == EnemyState::NORMAL));
        m_SandbagUnreachTimer = unreachable ? m_SandbagUnreachTimer + 1 : 0;
        if (m_SandbagUnreachTimer > 90) lost = true;
        if (lost) {
            cur->SetDestroy();
            cur = nullptr;
            m_SandbagStuckTimer = 0;
            m_SandbagUnreachTimer = 0;
            m_SandbagRespawnTimer = 90;
        }
    }
    if (!cur) {
        if (++m_SandbagRespawnTimer >= 90) {
            m_SandbagRespawnTimer = 0;
            Enemy* dummy = Manager::AddGameObject<Enemy>();
            dummy->SetPosition(XMFLOAT3(13.0f, -0.5f, 14.0f));
            dummy->SetSandbag(true, 999999);
            dummy->SetNoDrop(true);
        }
    } else {
        m_SandbagRespawnTimer = 0;
    }

    // UIオープン時はマウスロック解除
    bool isAnyUIOpen = m_IsWorkshopOpen || m_IsQuestMenuOpen;
    Input::SetMouseLocked(!isAnyUIOpen);

    // オブジェクトリストの更新
    Player* player = Manager::GetGameObject<Player>();
    for (size_t i = 0; i < Manager::GetUpdateObjectList().size(); i++) {
        GameObject* obj = Manager::GetUpdateObjectList()[i];
        if (!obj) continue;

        // UIが開いている間はプレイヤー移動を静止
        if ((isAnyUIOpen || m_EnhanceWalking) && obj->GetObjectType() == ObjectType::Player) {
            continue;
        }

        obj->Update();
    }

    // 掴み物理
    if (player && (player->GetState() == PlayerState::GRABBED || player->GetState() == PlayerState::SPINNING || player->GetState() == PlayerState::CASTING)) {
        Enemy* grabbed = player->GetGrabbedEnemy();
        if (grabbed) {
            if (player->GetState() == PlayerState::SPINNING) {
                float orbitYaw = player->GetSpinOrbitYaw();
                Collision::ResolveGrabPhysics(player, grabbed, 0.8f, &orbitYaw);
            } else {
                Collision::ResolveGrabPhysics(player, grabbed, 0.8f);
            }
        }
    }

    // 衝突判定
    CollisionSystem::Update();
}

void HubScene::UpdateFacilities()
{
    Player* player = Manager::GetGameObject<Player>();
    if (!player) return;

    XMFLOAT3 pPos = player->GetPosition();

    // 工房との距離
    float dxF = pPos.x - FORGE_POS.x;
    float dzF = pPos.z - FORGE_POS.z;
    float distSqForge = dxF * dxF + dzF * dzF;

    // ゲートとの距離
    float dxG = pPos.x - GATE_POS.x;
    float dzG = pPos.z - GATE_POS.z;
    float distSqGate = dxG * dxG + dzG * dzG;

    float rSq = INTERACT_RADIUS * INTERACT_RADIUS;

    // 工房は像の台座の上だけで反応する(像の大きさに追従)
    const float forgeRadius = Constants::Hub::FORGE_STATUE_HEIGHT * Constants::Hub::FORGE_INTERACT_RADIUS_RATIO;

    if (distSqForge < forgeRadius * forgeRadius) {
        m_NearFacility = 1;
    } else if (distSqGate < rSq) {
        m_NearFacility = 2;
    } else {
        m_NearFacility = 0;
    }

    // UI開閉入力検知
    if (Input::GetKeyTrigger('E') || PlayerController::IsGrabOrThrowAction()) {
        if (!m_IsWorkshopOpen && !m_IsQuestMenuOpen && !m_EnhanceWalking) {
            if (m_NearFacility == 1) {
                m_IsWorkshopOpen = true;
                SoundManager::PlaySE(SoundID::SE_DECIDE);
            } else if (m_NearFacility == 2) {
                m_IsQuestMenuOpen = true;
                SoundManager::PlaySE(SoundID::SE_DECIDE);
            }
        }
    }

    // Escキーで閉じる
    if (Input::GetKeyTrigger(VK_ESCAPE)) {
        if (m_EnhanceWalking) {
            m_EnhanceWalking = false;   // 歩行中に中断(強化は適用しない)
        }
        if (m_IsWorkshopOpen) {
            m_IsWorkshopOpen = false;
        }
        if (m_IsQuestMenuOpen) {
            m_IsQuestMenuOpen = false;
        }
    }
}

void HubScene::Draw()
{
    DrawMagicCircle();
    DrawFacilityHUD();


    if (m_IsWorkshopOpen) {
        DrawWorkshopUI();
    }
    if (m_IsQuestMenuOpen) {
        DrawQuestUI();
    }
}

void HubScene::UpdateEnhanceWalk()
{
    m_EnhanceTime++;
    if (m_EnhanceFlash > 0) m_EnhanceFlash--;
    if (!m_EnhanceWalking) return;

    Player* player = Manager::GetGameObject<Player>();
    if (!player) { m_EnhanceWalking = false; return; }

    XMFLOAT3 p = player->GetPosition();
    const float dx = MAGIC_POS.x - p.x;
    const float dz = MAGIC_POS.z - p.z;
    const float dist = sqrtf(dx * dx + dz * dz);

    if (dist <= ENHANCE_WALK_SPD) {
        // 中央に到着: ここで初めて強化を適用する
        p.x = MAGIC_POS.x;
        p.z = MAGIC_POS.z;
        p.y = FloorYAt(p.x, p.z) + 0.5f;
        player->SetPosition(p);
        m_EnhanceWalking = false;
        const AbilityType type = static_cast<AbilityType>(m_EnhanceType);
        if (ProgressionManager::TryUnlockAbility(type)) {
            m_EnhanceFlash = ENHANCE_FLASH_FRAMES;
            SoundManager::PlaySE(SoundID::SE_DECIDE);
        }
    } else {
        p.x += dx / dist * ENHANCE_WALK_SPD;
        p.z += dz / dist * ENHANCE_WALK_SPD;
        p.y = FloorYAt(p.x, p.z) + 0.5f;   // Player::Updateを止めている間も台座の高さに合わせる
        player->SetPosition(p);
        player->SetRotation(XMFLOAT3(0.0f, atan2f(dx, dz), 0.0f));
    }

    // Player::Update を止めている間も、移動量から歩きアニメが進むよう見た目だけ更新する
    if (player->GetVisualModule()) player->GetVisualModule()->Update();
}

void HubScene::DrawMagicCircle()
{
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const XMMATRIX vp = Renderer::GetViewMatrix() * Renderer::GetProjectionMatrix();

    auto Project = [&](float x, float y, float z, ImVec2& out) -> bool {
        XMVECTOR c = XMVector4Transform(XMVectorSet(x, y, z, 1.0f), vp);
        const float w = XMVectorGetW(c);
        if (w <= 0.01f) return false;
        out.x = (XMVectorGetX(c) / w * 0.5f + 0.5f) * io.DisplaySize.x;
        out.y = (0.5f - XMVectorGetY(c) / w * 0.5f) * io.DisplaySize.y;
        return true;
    };

    // 歩行中・光っている間は明るく、普段は淡く光らせる
    float power = 0.35f;
    if (m_EnhanceWalking) power = 1.0f;
    if (m_EnhanceFlash > 0) power = 1.0f + 1.5f * (float)m_EnhanceFlash / (float)ENHANCE_FLASH_FRAMES;
    const float t = (float)m_EnhanceTime;
    const float gy = FloorYAt(MAGIC_POS.x, MAGIC_POS.z) + 0.03f;
    auto Col = [&](int r, int g, int b, float a) {
        a *= power; if (a > 1.0f) a = 1.0f;
        return IM_COL32(r, g, b, (int)(a * 255.0f));
    };

    // 円周上の点を投影して線で結ぶ
    auto Ring = [&](float radius, float rot, int seg, int step, ImU32 col, float th) {
        ImVec2 prev; bool hasPrev = false;
        for (int i = 0; i <= seg; i += step) {
            const float a = rot + XM_2PI * (float)i / (float)seg;
            ImVec2 q;
            const bool ok = Project(MAGIC_POS.x + cosf(a) * radius, gy, MAGIC_POS.z + sinf(a) * radius, q);
            if (ok && hasPrev) dl->AddLine(prev, q, col, th);
            prev = q; hasPrev = ok;
        }
    };

    const float spin = t * 0.012f;
    Ring(MAGIC_RADIUS,        0.0f,  64, 1, Col(150, 120, 255, 0.85f), 2.5f);
    Ring(MAGIC_RADIUS * 0.92f, 0.0f, 64, 1, Col(110, 200, 255, 0.55f), 1.2f);
    Ring(MAGIC_RADIUS * 0.60f, -spin, 48, 1, Col(200, 170, 255, 0.70f), 1.8f);
    // 回る点線リング
    Ring(MAGIC_RADIUS * 0.78f, spin * 1.6f, 48, 2, Col(120, 220, 255, 0.80f), 2.0f);

    // 六芒星（二つの三角形）
    for (int k = 0; k < 2; ++k) {
        ImVec2 pts[3]; bool ok = true;
        for (int i = 0; i < 3; ++i) {
            const float a = spin + XM_PI * (float)k / 3.0f + XM_2PI * (float)i / 3.0f;
            ok = Project(MAGIC_POS.x + cosf(a) * MAGIC_RADIUS * 0.60f, gy, MAGIC_POS.z + sinf(a) * MAGIC_RADIUS * 0.60f, pts[i]) && ok;
        }
        if (ok) dl->AddTriangle(pts[0], pts[1], pts[2], Col(190, 150, 255, 0.75f), 1.6f);
    }

    // 立ちのぼる光の粒（歩行中と到着後だけ。魔方陣の縁から中央上空へ）
    if (m_EnhanceWalking || m_EnhanceFlash > 0) {
        const int N = 28;
        for (int i = 0; i < N; ++i) {
            const float seed = (float)i * 12.9898f;
            const float life = fmodf(t * 0.012f + (float)i / (float)N, 1.0f);
            const float a = seed + t * 0.01f;
            const float r = MAGIC_RADIUS * (0.95f - 0.6f * life) * (0.55f + 0.45f * fabsf(sinf(seed * 3.1f)));
            ImVec2 q;
            if (!Project(MAGIC_POS.x + cosf(a) * r, gy + 0.2f + life * 3.2f, MAGIC_POS.z + sinf(a) * r, q)) continue;
            const float fade = sinf(life * XM_PI);
            dl->AddCircleFilled(q, 2.0f + 2.5f * fade, Col(170, 200, 255, 0.9f * fade), 8);
            dl->AddCircleFilled(q, 5.0f + 4.0f * fade, Col(140, 120, 255, 0.25f * fade), 10);
        }
        // 強化項目の表示: 到着後、魔方陣の中央から強化名が浮かび上がる
        if (m_EnhanceFlash > 0 && !m_EnhanceWalking) {
            const float prog = 1.0f - (float)m_EnhanceFlash / (float)ENHANCE_FLASH_FRAMES;   // 0→1
            const float appear = fminf(prog / 0.15f, 1.0f);
            const float vanish = fminf((1.0f - prog) / 0.25f, 1.0f);
            const float a = appear * vanish;
            const char* nm = (m_EnhanceType >= 0 && m_EnhanceType < 10) ? ENHANCE_NAMES[m_EnhanceType] : "Ability";
            ImVec2 bp;
            if (Project(MAGIC_POS.x, gy + 1.6f + 1.6f * prog, MAGIC_POS.z, bp)) {
                ImFont* font = ImGui::GetFont();
                const float fs = 34.0f;
                const char* head = "ABILITY UNLOCKED";
                const ImVec2 hs = font->CalcTextSizeA(fs * 0.5f, FLT_MAX, 0.0f, head);
                const ImVec2 ns = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, nm);
                dl->AddText(font, fs * 0.5f, ImVec2(bp.x - hs.x * 0.5f + 1.5f, bp.y - fs - 6.0f + 1.5f), Col(0, 0, 0, 0.8f * a), head);
                dl->AddText(font, fs * 0.5f, ImVec2(bp.x - hs.x * 0.5f, bp.y - fs - 6.0f), Col(190, 170, 255, 1.0f * a), head);
                dl->AddText(font, fs, ImVec2(bp.x - ns.x * 0.5f + 2.0f, bp.y + 2.0f), Col(0, 0, 0, 0.8f * a), nm);
                dl->AddText(font, fs, ImVec2(bp.x - ns.x * 0.5f, bp.y), Col(255, 245, 200, 1.0f * a), nm);
            }
        }
        // 中央から立つ光柱
        ImVec2 base, top;
        if (Project(MAGIC_POS.x, gy, MAGIC_POS.z, base) && Project(MAGIC_POS.x, gy + 4.0f, MAGIC_POS.z, top)) {
            dl->AddRectFilledMultiColor(ImVec2(base.x - 10.0f, top.y), ImVec2(base.x + 10.0f, base.y),
                Col(160, 140, 255, 0.0f), Col(160, 140, 255, 0.0f), Col(160, 140, 255, 0.35f), Col(160, 140, 255, 0.35f));
        }
    }
}

void HubScene::DrawFacilityHUD()
{
    ImGuiIO& io = ImGui::GetIO();

    // 画面上部：所持素材サマリーバー
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 15.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.78f);
    ImGuiWindowFlags hudFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;

    // 上部バーは丸いピル形にして、拠点名タグと素材チップを並べる
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 24.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 8.0f));
    const bool hudOpen = ImGui::Begin("##HubMaterialBar", nullptr, hudFlags);
    ImGui::PopStyleVar(2);
    if (hudOpen) {
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // 拠点名タグ（橙の塗りつぶし）
        {
            const char* tag = Loc::Tr("BASE CAMP", "ベースキャンプ");
            ImVec2 ts = ImGui::CalcTextSize(tag);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float h = ts.y + 10.0f, w = ts.x + 26.0f;
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 143, 46, 255), h * 0.5f);
            dl->AddText(ImVec2(p.x + 13.0f, p.y + 5.0f), IM_COL32(36, 20, 8, 255), tag);
            ImGui::Dummy(ImVec2(w, h));
            ImGui::SameLine(0.0f, 10.0f);
        }

        // 素材チップ（色の点＋名前＋数）
        auto Chip = [&](const char* label, const char* value, ImU32 dotCol) {
            ImVec2 ls = ImGui::CalcTextSize(label);
            ImVec2 vs = ImGui::CalcTextSize(value);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float h = ls.y + 10.0f;
            float w = 14.0f + 12.0f + ls.x + 8.0f + vs.x + 14.0f;
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(12, 20, 48, 215), h * 0.5f);
            dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(230, 140, 66, 70), h * 0.5f, 0, 1.0f);
            dl->AddCircleFilled(ImVec2(p.x + 17.0f, p.y + h * 0.5f), 5.0f, dotCol);
            dl->AddText(ImVec2(p.x + 30.0f, p.y + 5.0f), IM_COL32(150, 165, 200, 255), label);
            dl->AddText(ImVec2(p.x + 30.0f + ls.x + 8.0f, p.y + 5.0f), IM_COL32(240, 244, 255, 255), value);
            ImGui::Dummy(ImVec2(w, h));
        };

        for (int i = 0; i < static_cast<int>(MaterialType::COUNT); ++i) {
            MaterialType mType = static_cast<MaterialType>(i);
            int count = SaveSystem::GetMaterialCount(mType);
            XMFLOAT3 col = ProgressionData::GetMaterialColor(mType);

            // ワイド文字列から簡易UTF-8名取得
            const char* namesEn[] = { "Scrap", "Cell", "Powder", "Plug", "Armor", "Core" };
            const char* namesJa[] = { "スクラップ", "セル", "火薬", "プラグ", "装甲", "コア" };
            const char* name = (i < 6) ? Loc::Tr(namesEn[i], namesJa[i]) : "Mat";

            char valueBuf[16];
            snprintf(valueBuf, sizeof(valueBuf), "%d", count);
            Chip(name, valueBuf, IM_COL32((int)(col.x * 255), (int)(col.y * 255), (int)(col.z * 255), 255));
            ImGui::SameLine(0.0f, 6.0f);
        }

        // 操作ヒント（目立たない小さな表示）
        {
            const char* hint = Loc::Tr("Tab: Menu", "Tab: メニュー");
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImVec2 hs = ImGui::CalcTextSize(hint);
            dl->AddText(ImVec2(p.x + 6.0f, p.y + 5.0f), IM_COL32(150, 165, 200, 255), hint);
            ImGui::Dummy(ImVec2(hs.x + 12.0f, hs.y + 10.0f));
        }

        ImGui::End();
    }

    // 施設近接時のインタラクトガイド
    if (!m_IsWorkshopOpen && !m_IsQuestMenuOpen && m_NearFacility > 0) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - 80.0f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowBgAlpha(0.85f);
        if (ImGui::Begin("##InteractGuide", nullptr, hudFlags)) {
            if (m_NearFacility == 1) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "[E] Open Workshop (Ability Upgrade)");
            } else if (m_NearFacility == 2) {
                ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "[E] Quest Gate (Depart to Battle)");
            }
            ImGui::End();
        }
    }
}

void HubScene::DrawWorkshopUI()
{
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(620.0f, 480.0f), ImGuiCond_Appearing);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin("WORKSHOP - Ability Upgrade", &m_IsWorkshopOpen, flags)) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Enhance your combat techniques using collected materials.");
        ImGui::Separator();

        // 左右2カラム分割
        ImGui::Columns(2, "WorkshopCols", true);
        ImGui::SetColumnWidth(0, 260.0f);

        // 左カラム：アビリティ一覧リスト
        ImGui::Text("Abilities");
        ImGui::Spacing();

        for (int i = 0; i < static_cast<int>(AbilityType::COUNT); ++i) {
            AbilityType aType = static_cast<AbilityType>(i);
            bool unlocked = ProgressionManager::IsAbilityUnlocked(aType);
            const AbilityDef& def = ProgressionData::GetAbilityDef(aType);

            const char* aNames[] = {
                "Heavy Throw", "Giant Spin", "Quick Grab",
                "Dash Cancel", "Quick Turn", "Counter Shock",
                "Parry Extension", "Material Vacuum",
                "Toughness Lv1", "Toughness Lv2"
            };
            const char* name = (i < 10) ? aNames[i] : "Ability";

            char label[64];
            if (unlocked) {
                sprintf_s(label, "[V] %s", name);
            } else {
                sprintf_s(label, "[ ] %s", name);
            }

            if (ImGui::Selectable(label, m_SelectedAbilityIndex == i)) {
                m_SelectedAbilityIndex = i;
            }
        }

        ImGui::NextColumn();

        // 右カラム：選択アビリティの詳細と解放ボタン
        AbilityType curType = static_cast<AbilityType>(m_SelectedAbilityIndex);
        const AbilityDef& curDef = ProgressionData::GetAbilityDef(curType);
        bool isUnlocked = ProgressionManager::IsAbilityUnlocked(curType);
        bool canUnlock = ProgressionManager::CanUnlockAbility(curType);

        const char* fullNames[] = {
            "Heavy Throw (Faster & Further Throws)",
            "Giant Spin (Speed & Suction Boost)",
            "Quick Grab (Extended Catch Range)",
            "Dash Cancel (Cancel Recovery into Dash)",
            "Quick Turn (Responsive Turning)",
            "Counter Shock (Shockwave on Parry)",
            "Parry Extension (Longer Slow Motion)",
            "Material Vacuum (Wide Drop Attraction)",
            "Toughness Lv1 (+1 Max HP)",
            "Toughness Lv2 (+1 Additional Max HP)"
        };
        const char* title = (m_SelectedAbilityIndex < 10) ? fullNames[m_SelectedAbilityIndex] : "Details";

        ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "%s", title);
        ImGui::Spacing();

        // 説明文
        const char* descList[] = {
            "Increases thrown enemy velocity and range by 25%.",
            "Accelerates spin rotation and expands suction vortex.",
            "Extends grab detection distance by 25%.",
            "Allows immediate dash to cancel attack & spin cooldowns.",
            "Significantly boosts player turning responsiveness.",
            "Releases a knockback shockwave upon successful parry.",
            "Extends parry slow-motion duration by 1.5x.",
            "Expands material attraction radius by 2.5x.",
            "Increases maximum HP by 1 (Base 3 -> 4).",
            "Increases maximum HP by an additional 1 (Max 5)."
        };
        const char* desc = (m_SelectedAbilityIndex < 10) ? descList[m_SelectedAbilityIndex] : "";
        ImGui::TextWrapped("%s", desc);
        ImGui::Spacing();
        ImGui::Separator();

        // 必要素材
        ImGui::Text("Required Materials:");
        for (const auto& cost : curDef.costs) {
            int have = SaveSystem::GetMaterialCount(cost.type);
            bool ok = have >= cost.amount;

            const char* mNames[] = { "Scrap Iron", "Energy Cell", "Explosive Powder", "Lightning Core", "Titan Armor", "Titan Core" };
            int mIdx = static_cast<int>(cost.type);
            const char* mName = (mIdx < 6) ? mNames[mIdx] : "Material";

            ImVec4 txtCol = ok ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(1.0f, 0.4f, 0.4f, 1.0f);
            ImGui::TextColored(txtCol, " - %s: %d / %d", mName, have, cost.amount);
        }

        ImGui::Spacing();
        ImGui::Spacing();

        if (isUnlocked) {
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "STATUS: UNLOCKED & ACTIVE");
        } else {
            if (canUnlock) {
                UITheme::PushPrimaryButton();
                const bool unlockClicked = ImGui::Button("UNLOCK ABILITY", ImVec2(200.0f, 40.0f));
                UITheme::PopButton();
                if (unlockClicked) {
                    // 即時には強化せず、魔方陣の中央へ歩いてから適用する
                    m_EnhanceType = m_SelectedAbilityIndex;
                    m_EnhanceWalking = true;
                    m_EnhanceTime = 0;
                    m_IsWorkshopOpen = false;
                    SoundManager::PlaySE(SoundID::SE_DECIDE);
                }
            } else {
                ImGui::BeginDisabled();
                ImGui::Button("NOT ENOUGH MATERIALS", ImVec2(200.0f, 40.0f));
                ImGui::EndDisabled();
            }
        }

        ImGui::Columns(1);
        ImGui::Separator();

        if (ImGui::Button("Close [Esc]", ImVec2(100.0f, 28.0f))) {
            m_IsWorkshopOpen = false;
        }

        ImGui::End();
    }
}

void HubScene::DrawQuestUI()
{
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(500.0f, 320.0f), ImGuiCond_Appearing);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (ImGui::Begin("QUEST GATE - Select Mission", &m_IsQuestMenuOpen, flags)) {
        ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "Select your destination to collect materials.");
        ImGui::Separator();

        // クエスト1: 通常ウェーブ演習
        if (ImGui::Selectable("[Quest 1] Tactical Arena (Standard Wave -> Boss)", m_SelectedQuestIndex == 0)) {
            m_SelectedQuestIndex = 0;
        }
        ImGui::TextDisabled("  Enemies: Mobs, Explosive, Lightning, Shooters. Good for basic materials.");
        ImGui::Spacing();

        // クエスト2: 重装タイタン直行戦
        if (ImGui::Selectable("[Quest 2] Boss Titan Confrontation (Boss Direct)", m_SelectedQuestIndex == 1)) {
            m_SelectedQuestIndex = 1;
        }
        ImGui::TextDisabled("  Direct battle against Titan Boss. Rewards Rare Titan Armor & Core.");
        ImGui::Spacing();
        ImGui::Separator();

        UITheme::PushPrimaryButton();
        const bool departClicked = ImGui::Button("DEPART ON QUEST", ImVec2(200.0f, 42.0f));
        UITheme::PopButton();
        if (departClicked) {
            SoundManager::PlaySE(SoundID::SE_DECIDE);
            m_IsQuestMenuOpen = false;

            Manager::SetStartFromBoss(m_SelectedQuestIndex == 1);
            Manager::ChangeScene(Scene::GAMEPLAY);
        }

        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 42.0f))) {
            m_IsQuestMenuOpen = false;
        }

        ImGui::End();
    }
}
