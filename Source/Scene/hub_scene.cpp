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
#include "aura_effect.h"

using namespace DirectX;

namespace {
    const XMFLOAT3 FORGE_POS = XMFLOAT3(-12.0f, 0.0f, 13.0f);
    const XMFLOAT3 GATE_POS  = XMFLOAT3(0.0f, 0.0f, 19.0f);   // 道の突き当たり（北端の中央）
    const float INTERACT_RADIUS = 4.0f;

    // 強化の魔方陣（工房の像の手前の地面）
    const XMFLOAT3 MAGIC_POS = XMFLOAT3(-12.0f, -1.0f, 13.0f);   // 像の台座の円盤の中心(FORGE_POSと同じ)
    const float MAGIC_RADIUS     = 2.2f;     // 魔方陣の半径
    const float ENHANCE_WALK_SPD = 0.045f;   // 歩く速さ(1フレームの移動量。ジワーっと)
    // 強化中の固定カメラ: 魔方陣の中央に立つプレイヤーを後ろから、フクロウの像に向ける
    // 低い位置から見上げ、画面中央にプレイヤー(下)と像(上)が重なる構図
    const XMFLOAT3 FORGE_CAM_EYE_OFFSET    = XMFLOAT3(0.8f, 0.7f, -4.0f);   // 魔方陣中央からの位置
    const XMFLOAT3 FORGE_CAM_TARGET_OFFSET = XMFLOAT3(0.0f, 2.6f,  2.5f);   // 魔方陣中央からの注視点(フクロウ)
    const int   ENHANCE_FLASH_FRAMES = 150;  // 到着後に光る長さ(強化項目の表示もこの間)
    const char* AB_NAME_EN[10] = {
        "Heavy Throw", "Giant Spin", "Quick Grab", "Dash Cancel", "Quick Turn",
        "Counter Shock", "Parry Extension", "Material Vacuum", "Toughness Lv1", "Toughness Lv2"
    };
    const char* AB_NAME_JA[10] = {
        "ヘビースロー", "ジャイアントスピン", "クイックグラブ", "ダッシュキャンセル", "クイックターン",
        "カウンターショック", "パリィ延長", "素材バキューム", "タフネス Lv1", "タフネス Lv2"
    };
    const char* AB_FULL_EN[10] = {
        "Heavy Throw (Faster & Further Throws)", "Giant Spin (Speed & Suction Boost)", "Quick Grab (Extended Catch Range)",
        "Dash Cancel (Cancel Recovery into Dash)", "Quick Turn (Responsive Turning)", "Counter Shock (Shockwave on Parry)",
        "Parry Extension (Longer Slow Motion)", "Material Vacuum (Wide Drop Attraction)", "Toughness Lv1 (+1 Max HP)", "Toughness Lv2 (+1 Additional Max HP)"
    };
    const char* AB_FULL_JA[10] = {
        "ヘビースロー（投げが速く遠くへ）", "ジャイアントスピン（回転と吸引が強化）", "クイックグラブ（掴める距離が延長）",
        "ダッシュキャンセル（硬直をダッシュで解除）", "クイックターン（旋回が機敏に）", "カウンターショック（パリィ時に衝撃波）",
        "パリィ延長（スローが長く続く）", "素材バキューム（素材を広く引き寄せる）", "タフネス Lv1（最大HP+1）", "タフネス Lv2（最大HP+1を追加）"
    };
    const char* AB_DESC_EN[10] = {
        "Increases thrown enemy velocity and range by 25%.", "Accelerates spin rotation and expands suction vortex.",
        "Extends grab detection distance by 25%.", "Allows immediate dash to cancel attack & spin cooldowns.",
        "Significantly boosts player turning responsiveness.", "Releases a knockback shockwave upon successful parry.",
        "Extends parry slow-motion duration by 1.5x.", "Expands material attraction radius by 2.5x.",
        "Increases maximum HP by 1 (Base 3 -> 4).", "Increases maximum HP by an additional 1 (Max 5)."
    };
    const char* AB_DESC_JA[10] = {
        "投げた敵の速度と飛距離が25%上がる。", "スピンの回転が加速し、吸引の渦が広がる。",
        "掴める距離が25%伸びる。", "ダッシュで攻撃とスピンの硬直を即座に解除できる。",
        "旋回の反応が大きく向上する。", "パリィ成功時にノックバックの衝撃波を放つ。",
        "パリィ時のスローモーションが1.5倍長くなる。", "素材を引き寄せる範囲が2.5倍に広がる。",
        "最大HPが1増える（基本3→4）。", "最大HPがさらに1増える（最大5）。"
    };
    const char* MAT_EN[6] = { "Scrap Iron", "Energy Cell", "Explosive Powder", "Lightning Core", "Titan Armor", "Titan Core" };
    const char* MAT_JA[6] = { "スクラップ", "セル", "火薬", "プラグ", "装甲", "コア" };
    // 強化の前後比較(項目名 / 現在 / 強化後)
    struct Delta { const char* labelEn; const char* labelJa; const char* beforeEn; const char* beforeJa; const char* afterEn; const char* afterJa; };
    const Delta AB_DELTA[10] = {
        { "Throw speed / range", "投げの速度・飛距離", "100%", "100%", "125%", "125%" },
        { "Spin & suction", "スピン加速・吸引範囲", "Normal", "通常", "Boosted", "強化" },
        { "Grab range", "掴める距離", "100%", "100%", "125%", "125%" },
        { "Recovery after attack/spin", "攻撃・スピン後の硬直", "Stuck", "あり", "Dash cancel", "ダッシュで解除" },
        { "Turn response", "旋回の反応", "Normal", "通常", "Improved", "向上" },
        { "Parry shockwave", "パリィ時の衝撃波", "None", "なし", "Yes", "あり" },
        { "Parry slow-motion", "パリィのスロー時間", "100%", "100%", "150%", "150%" },
        { "Material pull range", "素材を引き寄せる範囲", "100%", "100%", "250%", "250%" },
        { "Max HP", "最大HP", "3", "3", "4", "4" },
        { "Max HP", "最大HP", "4", "4", "5", "5" },
    };
    const char* AbName(int i) { return (i >= 0 && i < 10) ? Loc::Tr(AB_NAME_EN[i], AB_NAME_JA[i]) : "Ability"; }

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
    if (m_ForgeCamOn && g_Camera) {
        g_Camera->SetCutsceneMode(false);
        g_Camera->SetAngles(m_SavedCamX, m_SavedCamY);
        m_ForgeCamOn = false;
    }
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
                // いきなりUIは開かず、魔方陣の中央へ歩いてから強化項目のUIを開く
                m_EnhanceWalking = true;
                m_EnhanceTime = 0;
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
            m_EnhanceWalking = false;   // 歩行中に中断(UIは開かない)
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
    if (m_EnhanceBurst >= 0 && m_EnhanceBurst < 1000) m_EnhanceBurst++;

    // 魔方陣(3D・深度テストあり): 歩行中・強化UIを開いている間・強化の瞬間に出す
    {
        const bool on = m_EnhanceWalking || m_IsWorkshopOpen || m_EnhanceFlash > 0;
        m_MagicFade = on ? fminf(m_MagicFade + 1.0f / 24.0f, 1.0f) : fmaxf(m_MagicFade - 1.0f / 24.0f, 0.0f);
        AuraEffect::SetMagicCircle(XMFLOAT3(MAGIC_POS.x, -1.0f + 0.03f, MAGIC_POS.z),   // 台座の下(地面)から光を出す
                                   m_MagicFade, m_EnhanceTime, m_EnhanceBurst);
        AmbientEffect::SetSparkle(XMFLOAT3(MAGIC_POS.x, -0.9f, MAGIC_POS.z), 2.6f, m_MagicFade);   // 強化中は白い光の粒がたくさん立ちのぼる
    }

    // 強化中(歩行中〜UIを開いている間)は、フクロウの像を向いた固定カメラにする
    {
        const bool want = m_EnhanceWalking || m_IsWorkshopOpen;
        if (g_Camera) {
            if (want) {
                if (!m_ForgeCamOn) {
                    m_SavedCamX = g_Camera->GetAngleX();
                    m_SavedCamY = g_Camera->GetAngleY();
                    m_ForgeCamOn = true;
                }
                g_Camera->SetCutsceneMode(true,
                    XMFLOAT3(MAGIC_POS.x + FORGE_CAM_EYE_OFFSET.x, MAGIC_POS.y + FORGE_CAM_EYE_OFFSET.y, MAGIC_POS.z + FORGE_CAM_EYE_OFFSET.z),
                    XMFLOAT3(MAGIC_POS.x + FORGE_CAM_TARGET_OFFSET.x, MAGIC_POS.y + FORGE_CAM_TARGET_OFFSET.y, MAGIC_POS.z + FORGE_CAM_TARGET_OFFSET.z));
            } else if (m_ForgeCamOn) {
                g_Camera->SetCutsceneMode(false);
                g_Camera->SetAngles(m_SavedCamX, m_SavedCamY);   // 通常カメラを元の向きに戻す
                m_ForgeCamOn = false;
            }
        }
    }

    Player* player = Manager::GetGameObject<Player>();
    if (!player) { m_EnhanceWalking = false; return; }

    // UIを開いている間もプレイヤーの見た目を更新して、アイドル状態に戻す(移動量0 → 待機)
    if (!m_EnhanceWalking) {
        if (m_IsWorkshopOpen && player->GetVisualModule()) player->GetVisualModule()->Update();
        return;
    }

    XMFLOAT3 p = player->GetPosition();
    const float dx = MAGIC_POS.x - p.x;
    const float dz = MAGIC_POS.z - p.z;
    const float dist = sqrtf(dx * dx + dz * dz);

    if (dist <= ENHANCE_WALK_SPD) {
        // 中央に到着: ここで強化項目のUIを開く
        p.x = MAGIC_POS.x;
        p.z = MAGIC_POS.z;
        p.y = FloorYAt(p.x, p.z) + 0.5f;
        player->SetPosition(p);
        player->SetRotation(XMFLOAT3(0.0f, 0.0f, 0.0f));   // フクロウの像(+Z方向)を向く
        m_EnhanceWalking = false;
        m_IsWorkshopOpen = true;
        SoundManager::PlaySE(SoundID::SE_DECIDE);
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

// 強化名の浮かび上がり表示(魔方陣のリングは3D描画のAuraEffect::SetMagicCircleで描く。壁を貫通しない)
void HubScene::DrawMagicCircle()
{
    if (m_EnhanceFlash <= 0 || m_EnhanceWalking) return;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImGuiIO& io = ImGui::GetIO();
    const XMMATRIX vp = Renderer::GetViewMatrix() * Renderer::GetProjectionMatrix();
    const float gy = FloorYAt(MAGIC_POS.x, MAGIC_POS.z) + 0.03f;

    auto Project = [&](float x, float y, float z, ImVec2& out) -> bool {
        XMVECTOR c = XMVector4Transform(XMVectorSet(x, y, z, 1.0f), vp);
        const float w = XMVectorGetW(c);
        if (w <= 0.01f) return false;
        out.x = (XMVectorGetX(c) / w * 0.5f + 0.5f) * io.DisplaySize.x;
        out.y = (0.5f - XMVectorGetY(c) / w * 0.5f) * io.DisplaySize.y;
        return true;
    };

    const float prog = 1.0f - (float)m_EnhanceFlash / (float)ENHANCE_FLASH_FRAMES;   // 0→1
    const float appear = fminf(prog / 0.15f, 1.0f);
    const float vanish = fminf((1.0f - prog) / 0.25f, 1.0f);
    const float a = appear * vanish;
    auto Col = [&](int r, int g, int b, float al) { return IM_COL32(r, g, b, (int)(fminf(al, 1.0f) * 255.0f)); };
    const char* nm = AbName(m_EnhanceType);
    ImVec2 bp;
    if (Project(MAGIC_POS.x, gy + 3.2f + 1.6f * prog, MAGIC_POS.z, bp)) {
        ImFont* font = ImGui::GetFont();
        const float fs = 38.0f;
        const char* head = Loc::Tr("ABILITY UNLOCKED", "強化完了");
        const ImVec2 hs = font->CalcTextSizeA(fs * 0.5f, FLT_MAX, 0.0f, head);
        const ImVec2 ns = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, nm);
        dl->AddText(font, fs * 0.5f, ImVec2(bp.x - hs.x * 0.5f + 1.5f, bp.y - fs - 6.0f + 1.5f), Col(0, 0, 0, 0.8f * a), head);
        dl->AddText(font, fs * 0.5f, ImVec2(bp.x - hs.x * 0.5f, bp.y - fs - 6.0f), Col(220, 150, 255, a), head);
        dl->AddText(font, fs, ImVec2(bp.x - ns.x * 0.5f + 2.0f, bp.y + 2.0f), Col(0, 0, 0, 0.8f * a), nm);
        dl->AddText(font, fs, ImVec2(bp.x - ns.x * 0.5f, bp.y), Col(255, 245, 200, a), nm);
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
    // 画面左上に固定(加工屋風)。プレイヤーと像が映る画面中央は空ける
    ImGui::SetNextWindowPos(ImVec2(28.0f, 84.0f), ImGuiCond_Always, ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(440.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.88f);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("##WorkshopUpgrade", nullptr, flags)) {
        // 見出し帯
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            const float w = ImGui::GetWindowWidth();
            dl->AddRectFilled(ImVec2(wp.x, wp.y), ImVec2(wp.x + w, wp.y + 46.0f), IM_COL32(60, 44, 24, 245));
            dl->AddRectFilled(ImVec2(wp.x, wp.y + 44.0f), ImVec2(wp.x + w, wp.y + 48.0f), IM_COL32(235, 190, 70, 255));
            dl->AddRectFilled(ImVec2(wp.x, wp.y), ImVec2(wp.x + 8.0f, wp.y + 48.0f), IM_COL32(235, 190, 70, 255));
            ImGui::SetCursorPos(ImVec2(22.0f, 8.0f));
            ImGui::SetWindowFontScale(1.45f);
            ImGui::TextColored(ImVec4(1.0f, 0.93f, 0.7f, 1.0f), "%s", Loc::Tr("UPGRADE", "アップグレード"));
            ImGui::SetWindowFontScale(1.0f);
            ImGui::SetCursorPos(ImVec2(8.0f, 60.0f));
        }

        // アビリティ一覧リスト

        for (int i = 0; i < static_cast<int>(AbilityType::COUNT); ++i) {
            AbilityType aType = static_cast<AbilityType>(i);
            bool unlocked = ProgressionManager::IsAbilityUnlocked(aType);
            const AbilityDef& def = ProgressionData::GetAbilityDef(aType);

            const char* name = AbName(i);

            char label[64];
            if (unlocked) {
                sprintf_s(label, "%s %s", Loc::Tr("[V]", "[済]"), name);
            } else {
                sprintf_s(label, "%s %s", Loc::Tr("[ ]", "[  ]"), name);
            }

            if (ImGui::Selectable(label, m_SelectedAbilityIndex == i)) {
                m_SelectedAbilityIndex = i;
            }
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // 選択アビリティの詳細と解放ボタン
        AbilityType curType = static_cast<AbilityType>(m_SelectedAbilityIndex);
        const AbilityDef& curDef = ProgressionData::GetAbilityDef(curType);
        bool isUnlocked = ProgressionManager::IsAbilityUnlocked(curType);
        bool canUnlock = ProgressionManager::CanUnlockAbility(curType);

        const char* title = (m_SelectedAbilityIndex < 10) ? Loc::Tr(AB_FULL_EN[m_SelectedAbilityIndex], AB_FULL_JA[m_SelectedAbilityIndex]) : "Details";

        ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "%s", title);
        ImGui::Spacing();

        // 説明文
        const char* desc = (m_SelectedAbilityIndex < 10) ? Loc::Tr(AB_DESC_EN[m_SelectedAbilityIndex], AB_DESC_JA[m_SelectedAbilityIndex]) : "";
        ImGui::TextWrapped("%s", desc);
        ImGui::Spacing();
        ImGui::Separator();

        ImGui::Spacing();
        ImGui::Spacing();

        if (isUnlocked) {
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "%s", Loc::Tr("STATUS: UNLOCKED & ACTIVE", "習得済み・効果発動中"));
        } else {
            if (canUnlock) {
                UITheme::PushPrimaryButton();
                const bool unlockClicked = ImGui::Button(Loc::Tr("UNLOCK ABILITY", "強化する"), ImVec2(200.0f, 40.0f));
                UITheme::PopButton();
                if (unlockClicked) {
                    // 魔方陣の中央に立った状態で強化する(強化名の浮かび上がり演出つき)
                    if (ProgressionManager::TryUnlockAbility(curType)) {
                        m_EnhanceType = m_SelectedAbilityIndex;
                        m_EnhanceFlash = ENHANCE_FLASH_FRAMES;
                        m_EnhanceBurst = 0;
                        Manager::TriggerFlash(XMFLOAT4(0.85f, 0.55f, 1.0f, 0.55f), 0.10f);
                        SoundManager::PlaySE(SoundID::SE_DECIDE);
                    }
                }
            } else {
                ImGui::BeginDisabled();
                ImGui::Button(Loc::Tr("NOT ENOUGH MATERIALS", "素材が足りません"), ImVec2(200.0f, 40.0f));
                ImGui::EndDisabled();
            }
        }

        ImGui::Separator();

        if (ImGui::Button(Loc::Tr("Close [Esc]", "閉じる [Esc]"), ImVec2(120.0f, 28.0f))) {
            m_IsWorkshopOpen = false;
        }

        ImGui::End();
    }

    // ===== 右側パネル: 前後比較 + 必要素材 (モンハンの強化画面風) =====
    {
        const AbilityType rType = static_cast<AbilityType>(m_SelectedAbilityIndex);
        const AbilityDef& rDef = ProgressionData::GetAbilityDef(rType);
        const bool rUnlocked = ProgressionManager::IsAbilityUnlocked(rType);
        const int ai = (m_SelectedAbilityIndex >= 0 && m_SelectedAbilityIndex < 10) ? m_SelectedAbilityIndex : 0;
        const float panelW = 380.0f;

        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 28.0f, 84.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.88f);
        ImGuiWindowFlags rflags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                  ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("##WorkshopCompare", nullptr, rflags)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImVec2 wp = ImGui::GetWindowPos();
            auto Band = [&](const char* text, float y) {
                dl->AddRectFilled(ImVec2(wp.x, wp.y + y), ImVec2(wp.x + panelW, wp.y + y + 30.0f), IM_COL32(60, 44, 24, 245));
                dl->AddRectFilled(ImVec2(wp.x, wp.y + y + 28.0f), ImVec2(wp.x + panelW, wp.y + y + 31.0f), IM_COL32(235, 190, 70, 255));
                ImGui::SetCursorPos(ImVec2(14.0f, y + 5.0f));
                ImGui::TextColored(ImVec4(1.0f, 0.93f, 0.7f, 1.0f), "%s", text);
            };

            // --- 前後比較 ---
            Band(Loc::Tr("EFFECT", "強化内容"), 0.0f);
            ImGui::SetCursorPos(ImVec2(14.0f, 44.0f));
            ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "%s", Loc::Tr(AB_DELTA[ai].labelEn, AB_DELTA[ai].labelJa));
            ImGui::Spacing();

            const float colW = (panelW - 28.0f - 40.0f) * 0.5f;
            const ImVec2 base = ImGui::GetCursorScreenPos();
            const float bx = base.x + 4.0f;
            const float by = base.y + 6.0f;
            // 現在
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + colW, by + 74.0f), IM_COL32(40, 46, 66, 255), 4.0f);
            dl->AddText(ImVec2(bx + 10.0f, by + 6.0f), IM_COL32(170, 180, 205, 255), Loc::Tr("Now", "現在"));
            // 強化後(緑枠)
            const float ax = bx + colW + 40.0f;
            dl->AddRectFilled(ImVec2(ax, by), ImVec2(ax + colW, by + 74.0f), IM_COL32(28, 70, 44, 255), 4.0f);
            dl->AddRect(ImVec2(ax, by), ImVec2(ax + colW, by + 74.0f), IM_COL32(90, 220, 120, 255), 4.0f, 0, 2.0f);
            dl->AddText(ImVec2(ax + 10.0f, by + 6.0f), IM_COL32(150, 235, 170, 255), Loc::Tr("After", "強化後"));
            // 矢印
            const float my = by + 40.0f;
            dl->AddTriangleFilled(ImVec2(bx + colW + 8.0f, my - 9.0f), ImVec2(bx + colW + 8.0f, my + 9.0f), ImVec2(bx + colW + 32.0f, my), IM_COL32(235, 190, 70, 255));
            // 値(大きく)
            ImFont* font = ImGui::GetFont();
            const char* bTxt = Loc::Tr(AB_DELTA[ai].beforeEn, AB_DELTA[ai].beforeJa);
            const char* aTxt = Loc::Tr(AB_DELTA[ai].afterEn, AB_DELTA[ai].afterJa);
            dl->AddText(font, 28.0f, ImVec2(bx + 10.0f, by + 30.0f), IM_COL32(235, 240, 255, 255), bTxt);
            dl->AddText(font, 28.0f, ImVec2(ax + 10.0f, by + 30.0f), IM_COL32(190, 255, 205, 255), aTxt);
            ImGui::Dummy(ImVec2(panelW - 28.0f, 88.0f));

            if (rUnlocked) {
                ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.3f, 1.0f), "%s", Loc::Tr("Already acquired", "習得済み"));
            } else {
                ImGui::TextDisabled("%s", Loc::Tr("Not acquired yet", "未習得"));
            }
            ImGui::Spacing();
            ImGui::Spacing();

            // --- 必要素材 ---
            const float matBandY = ImGui::GetCursorPosY();
            Band(Loc::Tr("MATERIALS", "必要素材"), matBandY);
            ImGui::SetCursorPos(ImVec2(14.0f, matBandY + 40.0f));
            for (const auto& cost : rDef.costs) {
                const int have = SaveSystem::GetMaterialCount(cost.type);
                const bool ok = have >= cost.amount;
                const int mIdx = static_cast<int>(cost.type);
                const char* mName = (mIdx >= 0 && mIdx < 6) ? Loc::Tr(MAT_EN[mIdx], MAT_JA[mIdx]) : "Material";

                const ImVec2 r0 = ImGui::GetCursorScreenPos();
                const float rowW = panelW - 28.0f;
                dl->AddRectFilled(r0, ImVec2(r0.x + rowW, r0.y + 34.0f), ok ? IM_COL32(34, 40, 58, 255) : IM_COL32(74, 30, 34, 255), 4.0f);
                if (!ok) dl->AddRect(r0, ImVec2(r0.x + rowW, r0.y + 34.0f), IM_COL32(255, 90, 90, 255), 4.0f, 0, 1.5f);
                dl->AddText(ImVec2(r0.x + 12.0f, r0.y + 8.0f), IM_COL32(235, 240, 255, 255), mName);
                char num[48];
                sprintf_s(num, "%d / %d", have, cost.amount);
                const ImVec2 ns = font->CalcTextSizeA(22.0f, FLT_MAX, 0.0f, num);
                dl->AddText(font, 22.0f, ImVec2(r0.x + rowW - ns.x - 12.0f, r0.y + 5.0f), ok ? IM_COL32(120, 255, 140, 255) : IM_COL32(255, 120, 120, 255), num);
                ImGui::Dummy(ImVec2(rowW, 38.0f));
            }
            ImGui::Spacing();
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
