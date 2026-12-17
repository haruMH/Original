#include "camera.h"
#include "renderer.h"
#include "manager.h"
#include "gameobject.h"
#include "player.h"
#include "player_movement.h"
#include <math.h>
#include <algorithm>
#include "input.h"
#include <DirectXCollision.h>

void Camera::Init()
{
    m_Position = XMFLOAT3(0.0f, 1.5f, -3.0f);  // 壁（Z=5）が見えるよう、前方に位置
    m_Target = XMFLOAT3(0.0f, 0.0f, 5.0f);      // 壁の方向を初期注視点に設定
    m_Up = XMFLOAT3(0.0f, 1.0f, 0.0f);

    m_AngleY = Constants::Camera::DEFAULT_ANGLE_Y;    // 左右回転初期値（正面向き）
    m_AngleX = Constants::Camera::DEFAULT_ANGLE_X;    // 少し下向き（壁全体が見えるように）
    m_Distance = Constants::Camera::DEFAULT_DISTANCE; // プレイヤーとの距離

    m_ShakeIntensity = 0.0f;
    m_ShakeTimer = 0;

    m_PrevPosition = m_Position;
    m_PrevTarget   = m_Target;

    // プロジェクション行列の設定
    XMMATRIX proj = XMMatrixPerspectiveFovLH(
        Constants::Camera::FOV,
        (float)SCREEN_WIDTH / (float)SCREEN_HEIGHT,
        Constants::Camera::NEAR_CLIP,
        Constants::Camera::FAR_CLIP);
    Renderer::SetProjectionMatrix(proj);
}

float Camera::m_Sensitivity = Constants::Camera::DEFAULT_SENSITIVITY;
bool  Camera::m_InvertY = false;

void Camera::Uninit() {}

void Camera::Update()
{
    // 前回の位置と注視点を退避（描画補間用）
    m_PrevPosition = m_Position;
    m_PrevTarget   = m_Target;

    // 1. プレイヤーを取得
    GameObject* player = Manager::GetGameObject<Player>();

    // --- 回転速度の設定 ---
    float keyRotationSpeed = Constants::Camera::KEY_ROTATION_SPEED; // キーボードでの回転速度
    float sensitivity = m_Sensitivity; // 設定されたマウス感度

    // カットシーン中はプレイヤーによるカメラ操作を無効化する
    if (!m_IsCutsceneMode)
    {
        // 2. 左右回転 (AngleY)
        // マウス
        m_AngleY += (float)Input::GetMouseMoveX() * sensitivity;
        // 矢印キー（左 / 右）
        if (Input::GetKeyPress(VK_LEFT))  m_AngleY -= keyRotationSpeed;
        if (Input::GetKeyPress(VK_RIGHT)) m_AngleY += keyRotationSpeed;

        // ゲームパッド右スティック(左右)
        m_AngleY += Input::GetPadRightX() * keyRotationSpeed;

        // 3. 上下回転 (AngleX)
        // マウス（上下反転設定を反映）
        float mouseMoveY = (float)Input::GetMouseMoveY();
        if (m_InvertY) mouseMoveY = -mouseMoveY;
        m_AngleX += mouseMoveY * sensitivity;

        // 矢印キー（上 / 下）
        if (Input::GetKeyPress(VK_UP))   m_AngleX -= keyRotationSpeed; // 上を向く
        if (Input::GetKeyPress(VK_DOWN)) m_AngleX += keyRotationSpeed; // 下を向く
        // ゲームパッド右スティック(上=上を向く。上下反転設定を反映)
        m_AngleX += (m_InvertY ? Input::GetPadRightY() : -Input::GetPadRightY()) * keyRotationSpeed;
    }

    if (!player)
    {
        // === プレイヤーがいない場合：フリーカメラモード ===
        m_PosYValid = false;
        // 上下回転の制限（フリーカメラ時はほぼ真上・真下まで向けるように緩和）
        if (m_AngleX > Constants::Camera::FREE_CAM_ANGLE_X_MAX) m_AngleX = Constants::Camera::FREE_CAM_ANGLE_X_MAX;
        if (m_AngleX < Constants::Camera::FREE_CAM_ANGLE_X_MIN) m_AngleX = Constants::Camera::FREE_CAM_ANGLE_X_MIN;

        // カメラの向きベクトルを計算
        float cosPitch = cosf(m_AngleX);
        float sinPitch = sinf(m_AngleX);
        float cosYaw = cosf(m_AngleY);
        float sinYaw = sinf(m_AngleY);

        // 前方ベクトル
        XMVECTOR fwd = XMVectorSet(sinYaw * cosPitch, sinPitch, cosYaw * cosPitch, 0.0f);
        fwd = XMVector3Normalize(fwd);
        // 上方向と右方向ベクトル
        XMVECTOR upVec = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        XMVECTOR rightVec = XMVector3Cross(upVec, fwd);
        rightVec = XMVector3Normalize(rightVec);

        // キー入力による座標更新 (W/S/A/D/R/F)
        float moveSpeed = Constants::Camera::FREE_CAM_MOVE_SPEED;
        XMVECTOR pos = XMLoadFloat3(&m_Position);
        if (Input::GetKeyPress('W')) pos += fwd * moveSpeed;
        if (Input::GetKeyPress('S')) pos -= fwd * moveSpeed;
        if (Input::GetKeyPress('D')) pos += rightVec * moveSpeed;
        if (Input::GetKeyPress('A')) pos -= rightVec * moveSpeed;
        if (Input::GetKeyPress('R')) pos += upVec * moveSpeed;
        if (Input::GetKeyPress('F')) pos -= upVec * moveSpeed;
        XMStoreFloat3(&m_Position, pos);

        // 注視点の設定 (カメラの少し先)
        XMVECTOR target = pos + fwd * Constants::Camera::FREE_CAM_TARGET_DIST;
        XMStoreFloat3(&m_Target, target);
    }
    else
    {
        // === プレイヤーがいる場合：追従カメラモード ===
        // 上下回転の制限（反転防止）
        if (m_AngleX > Constants::Camera::ANGLE_X_LIMIT_MAX) m_AngleX = Constants::Camera::ANGLE_X_LIMIT_MAX;
        if (m_AngleX < Constants::Camera::ANGLE_X_LIMIT_MIN) m_AngleX = Constants::Camera::ANGLE_X_LIMIT_MIN;

        XMFLOAT3 playerPos = player->GetPosition();

        float horizontalDistance = m_Distance * cosf(m_AngleX);
        float verticalDistance = m_Distance * sinf(m_AngleX);

        float rightX = cosf(m_AngleY);
        float rightZ = -sinf(m_AngleY);
        float shoulder = Constants::Camera::SHOULDER_OFFSET_RIGHT;

        XMFLOAT3 desiredPos;
        desiredPos.x = playerPos.x - horizontalDistance * sinf(m_AngleY) + rightX * shoulder;
        desiredPos.y = playerPos.y + verticalDistance + Constants::Camera::HEIGHT_OFFSET;
        desiredPos.z = playerPos.z - horizontalDistance * cosf(m_AngleY) + rightZ * shoulder;

        XMFLOAT3 desiredTarget = playerPos;
        desiredTarget.x += rightX * shoulder;
        desiredTarget.y += Constants::Camera::TARGET_HEIGHT_OFFSET; // プレイヤーの胸元あたりを注視する
        desiredTarget.z += rightZ * shoulder;

        // 水平方向はダイレクト追従し、垂直方向（Y）は普段は滑らかに、ジャンプ等の大きな移動時は素早く追従して画面外飛び出しを防ぐ
        m_Position.x = desiredPos.x;
        m_Position.z = desiredPos.z;
        m_Target.x = desiredTarget.x;
        m_Target.z = desiredTarget.z;

        // ジャンプ中は遅れを付けず高さをほぼ完全に追従する(完全一致だと着地で急停止してがくつくため、わずかになめらかにする)
        // 高さの追従は壁衝突などで書き換わった m_Position ではなく専用の状態から続ける(衝突の入り切りで高さがガクッと跳ぶのを防ぐ)
        if (!m_PosYValid) { m_PosYState = m_Position.y; m_PosYValid = true; }
        m_Position.y = m_PosYState;
        PlayerMovement* jumpMv = static_cast<Player*>(player)->GetMovementModule();
        if (jumpMv && jumpMv->IsJumping()) {
            const float jumpSmooth = 0.40f;
            m_Position.y += (desiredPos.y - m_Position.y) * jumpSmooth;
            m_Target.y   += (desiredTarget.y - m_Target.y) * jumpSmooth;
        } else {
        float diffTgtY = fabsf(desiredTarget.y - m_Target.y);
        float dynamicSmooth = (std::min)(0.55f, Constants::Camera::VERTICAL_SMOOTH + diffTgtY * 0.1f);
        m_Position.y += (desiredPos.y - m_Position.y) * dynamicSmooth;
        m_Target.y   += (desiredTarget.y - m_Target.y) * dynamicSmooth;

        const float maxVerticalLag = 1.5f;
        float remainDiff = desiredTarget.y - m_Target.y;
        if (remainDiff > maxVerticalLag) {
            float push = remainDiff - maxVerticalLag;
            m_Target.y   += push;
            m_Position.y += push;
        } else if (remainDiff < -maxVerticalLag) {
            float push = remainDiff + maxVerticalLag;
            m_Target.y   += push;
            m_Position.y += push;
        }
        }
        m_PosYState = m_Position.y;

        // --- 壁との衝突によるカメラの押し戻し処理 ---
        using namespace DirectX;
        XMVECTOR vTarget = XMLoadFloat3(&m_Target);
        XMVECTOR vCamPos = XMLoadFloat3(&m_Position);
        XMVECTOR vToCam = vCamPos - vTarget;
        float currentDist = XMVectorGetX(XMVector3Length(vToCam));

        if (currentDist > 0.001f) {
            XMVECTOR vRayDir = XMVector3Normalize(vToCam);
            float nearestDist = currentDist;
            bool hit = false;

            for (GameObject* obj : Manager::GetGameObjectList()) {
                if (!obj || obj->IsDestroy()) continue;
                if (obj->GetObjectType() == ObjectType::Wall) {
                    XMFLOAT3 wPos = obj->GetPosition();
                    XMFLOAT3 wScale = obj->GetScale();
                    XMFLOAT3 wSize = obj->GetSize();
                    
                    BoundingBox box(wPos, XMFLOAT3(wSize.x * wScale.x * 0.5f, wSize.y * wScale.y * 0.5f, wSize.z * wScale.z * 0.5f));
                    
                    float dist = 0.0f;
                    if (box.Intersects(vTarget, vRayDir, dist)) {
                        if (dist < nearestDist) {
                            nearestDist = dist;
                            hit = true;
                        }
                    }
                }
            }
            // 壁に衝突している場合、衝突位置より少し手前（マージン）にカメラを配置する
            float finalDist = nearestDist - Constants::Camera::COLLISION_MARGIN;
            if (finalDist < Constants::Camera::MIN_DISTANCE) finalDist = Constants::Camera::MIN_DISTANCE; // 最低距離制限
            
            XMVECTOR vNewCamPos = vTarget + vRayDir * finalDist;
            XMStoreFloat3(&m_Position, vNewCamPos);
        }
    }

    // --- 詠唱カメラ補間の更新（寄り＆斜めアングル） ---
    if (m_IsCastCamActive) {
        m_CastCamFactor += (1.0f - m_CastCamFactor) * 0.14f;
    } else {
        m_CastCamFactor += (0.0f - m_CastCamFactor) * 0.12f;
    }

    if (m_CastCamFactor > 0.001f) {
        Player* p = Manager::GetGameObject<Player>();
        if (p) {
            XMFLOAT3 pPos = p->GetPosition();
            float dist     = (std::max)(1.65f, 2.05f - m_CastCamZoomBonus * 0.12f);
            float shoulder = Constants::Camera::SHOULDER_OFFSET_RIGHT + 0.18f;

            float rightX = cosf(m_AngleY);
            float rightZ = -sinf(m_AngleY);
            float fwdX   = sinf(m_AngleY);
            float fwdZ   = cosf(m_AngleY);

            XMFLOAT3 castEye(
                pPos.x - fwdX * dist + rightX * shoulder,
                pPos.y + Constants::Camera::HEIGHT_OFFSET + m_Distance * sinf(m_AngleX),
                pPos.z - fwdZ * dist + rightZ * shoulder
            );
            // 注視点をプレイヤーより右前方・上寄りに置き、キャラを画面左に配置して中央に魔法図形スペースを作る
            XMFLOAT3 castTarget(
                pPos.x + rightX * shoulder + fwdX * 1.0f,
                pPos.y + Constants::Camera::TARGET_HEIGHT_OFFSET,
                pPos.z + rightZ * shoulder + fwdZ * 1.0f
            );

            XMVECTOR vCurPos    = XMLoadFloat3(&m_Position);
            XMVECTOR vCurTarget = XMLoadFloat3(&m_Target);
            XMVECTOR vCastPos   = XMLoadFloat3(&castEye);
            XMVECTOR vCastTgt   = XMLoadFloat3(&castTarget);

            XMStoreFloat3(&m_Position, XMVectorLerp(vCurPos, vCastPos, m_CastCamFactor));
            XMStoreFloat3(&m_Target,   XMVectorLerp(vCurTarget, vCastTgt, m_CastCamFactor));
        }

        // 詠唱中はさらに広角（64度）へスムーズに補間して迫力を出す
        float fov = Constants::Camera::FOV + (XMConvertToRadians(64.0f) - Constants::Camera::FOV) * m_CastCamFactor;
        XMMATRIX proj = XMMatrixPerspectiveFovLH(
            fov,
            (float)SCREEN_WIDTH / (float)SCREEN_HEIGHT,
            Constants::Camera::NEAR_CLIP,
            Constants::Camera::FAR_CLIP);
        Renderer::SetProjectionMatrix(proj);
    } else {
        XMMATRIX proj = XMMatrixPerspectiveFovLH(
            Constants::Camera::FOV,
            (float)SCREEN_WIDTH / (float)SCREEN_HEIGHT,
            Constants::Camera::NEAR_CLIP,
            Constants::Camera::FAR_CLIP);
        Renderer::SetProjectionMatrix(proj);
    }

    // --- カットシーン補間の更新 ---
    if (m_IsCutsceneMode) {
        m_InterpolationFactor += (1.0f - m_InterpolationFactor) * Constants::Camera::CUTSCENE_LERP_SPEED; // 滑らかに 1.0 へ
    } else {
        m_InterpolationFactor += (0.0f - m_InterpolationFactor) * Constants::Camera::CUTSCENE_LERP_SPEED; // 滑らかに 0.0 へ
    }

    if (m_InterpolationFactor > 0.001f) {
        XMVECTOR vNormalPos = XMLoadFloat3(&m_Position);
        XMVECTOR vNormalTarget = XMLoadFloat3(&m_Target);
        XMVECTOR vCutscenePos = XMLoadFloat3(&m_CutsceneEye);
        XMVECTOR vCutsceneTarget = XMLoadFloat3(&m_CutsceneTarget);

        XMVECTOR vBlendedPos = XMVectorLerp(vNormalPos, vCutscenePos, m_InterpolationFactor);
        XMVECTOR vBlendedTarget = XMVectorLerp(vNormalTarget, vCutsceneTarget, m_InterpolationFactor);

        XMStoreFloat3(&m_Position, vBlendedPos);
        XMStoreFloat3(&m_Target, vBlendedTarget);
    }

    // --- カメラシェイク（振動）の適用 ---
    XMFLOAT3 finalPosition = m_Position;
    XMFLOAT3 finalTarget = m_Target;
    if (m_ShakeTimer > 0) {
        float rx = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        float ry = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        float rz = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        
        finalPosition.x += rx;
        finalPosition.y += ry;
        finalPosition.z += rz;

        finalTarget.x += rx;
        finalTarget.y += ry;
        finalTarget.z += rz;

        m_ShakeTimer--;
        m_ShakeIntensity *= Constants::Camera::SHAKE_DAMPING; // 徐々に減衰
    }

    // 行列設定（デフォルト: alpha=1.0 として即時反映）
    ApplyViewMatrix(1.0f);
}

void Camera::ApplyViewMatrix(float alpha)
{
    // プレイヤーとカメラの同期を保ち相対ブレ・ジッターを防ぐため、実座標を即時使用
    (void)alpha;
    XMFLOAT3 finalPosition = m_Position;
    XMFLOAT3 finalTarget = m_Target;

    if (m_ShakeTimer > 0) {
        float rx = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        float ry = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        float rz = ((float)rand() / RAND_MAX * 2.0f - 1.0f) * m_ShakeIntensity;
        
        finalPosition.x += rx;
        finalPosition.y += ry;
        finalPosition.z += rz;

        finalTarget.x += rx;
        finalTarget.y += ry;
        finalTarget.z += rz;
    }

    XMVECTOR eye = XMLoadFloat3(&finalPosition);
    XMVECTOR at  = XMLoadFloat3(&finalTarget);
    XMVECTOR up  = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    XMMATRIX view = XMMatrixLookAtLH(eye, at, up);

    Renderer::SetViewMatrix(view);
    Renderer::SetCameraPosition(finalPosition);
}

void Camera::Draw() {}

XMFLOAT3 Camera::GetForward() const
{
    XMFLOAT3 fwd(0.0f, 0.0f, 1.0f);
    XMVECTOR dir = XMLoadFloat3(&m_Target) - XMLoadFloat3(&m_Position);
    dir = XMVector3Normalize(dir);
    XMStoreFloat3(&fwd, dir);
    return fwd;
}
