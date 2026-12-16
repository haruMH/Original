#include "input.h"
#include "manager.h"
#include "imgui/imgui.h"
#include <Xinput.h>
#pragma comment(lib, "xinput.lib")

BYTE Input::m_OldKeyState[256];
BYTE Input::m_KeyState[256];
long Input::m_MouseMoveX = 0;
long Input::m_MouseMoveY = 0;
bool Input::m_MouseLocked = true; // デフォルトはロック状態
bool Input::m_LockAllowed = true;

// カーソルの表示状態を安全に切り替えるヘルパー
static void SetCursorVisibility(bool visible) {
    static bool g_CursorVisible = true; // 初期状態は表示
    if (g_CursorVisible == visible) return;
    g_CursorVisible = visible;
    ShowCursor(visible ? TRUE : FALSE);
}

float Input::m_PadRightX = 0.0f;
float Input::m_PadRightY = 0.0f;
bool  Input::m_PadConnected = false;
bool  Input::m_PadVertical = false;
WORD  Input::m_PadButtons = 0;
WORD  Input::m_PadButtonsOld = 0;

// スティック値(-32768〜32767)をデッドゾーン付きで -1〜1 に変換
static float PadAxis(SHORT v, SHORT dead) {
    if (v > -dead && v < dead) return 0.0f;
    float f = (v > 0 ? (float)(v - dead) : (float)(v + dead)) / (32767.0f - dead);
    return f > 1.0f ? 1.0f : (f < -1.0f ? -1.0f : f);
}

void Input::UpdatePad() {
    m_PadRightX = m_PadRightY = 0.0f;
    m_PadButtonsOld = m_PadButtons;
    m_PadButtons = 0;
    m_PadVertical = false;
    XINPUT_STATE st;
    ZeroMemory(&st, sizeof(st));
    m_PadConnected = (XInputGetState(0, &st) == ERROR_SUCCESS);
    if (!m_PadConnected || GetForegroundWindow() != GetWindow()) return;
    m_PadButtons = st.Gamepad.wButtons;

    const XINPUT_GAMEPAD& g = st.Gamepad;
    const WORD b = g.wButtons;
    auto press = [&](int vk) { m_KeyState[vk] = 0x80; };

    // 移動: 左スティック / 十字キー → WASD
    const float lx = PadAxis(g.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    const float ly = PadAxis(g.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    m_PadVertical = (ly > 0.3f || ly < -0.3f || (b & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN)));
    if (ly > 0.3f  || (b & XINPUT_GAMEPAD_DPAD_UP))    press('W');
    if (ly < -0.3f || (b & XINPUT_GAMEPAD_DPAD_DOWN))  press('S');
    if (lx < -0.3f || (b & XINPUT_GAMEPAD_DPAD_LEFT))  press('A');
    if (lx > 0.3f  || (b & XINPUT_GAMEPAD_DPAD_RIGHT)) press('D');

    // 掴む/投げる/リズム: RT・A → 左クリック、ガード/回転: LT・B → 右クリック
    if (g.bRightTrigger > 128 || (b & XINPUT_GAMEPAD_A)) press(VK_LBUTTON);
    if (g.bLeftTrigger > 128  || (b & XINPUT_GAMEPAD_B)) press(VK_RBUTTON);
    // 詠唱開始: X → E、ダッシュ: LB/RB → Shift
    if (b & XINPUT_GAMEPAD_X) press('E');
    if (b & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER)) press(VK_SHIFT);
    // メニュー決定: A → Enter(Startでも可)、オプション開閉: Back(Select) → Tab
    if (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START)) press(VK_RETURN);
    if (b & XINPUT_GAMEPAD_BACK) press(VK_TAB);

    // カメラ: 右スティック(上=上を向く)
    m_PadRightX = PadAxis(g.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    m_PadRightY = PadAxis(g.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
}

void Input::Init() {
    ZeroMemory(m_OldKeyState, 256);
    ZeroMemory(m_KeyState, 256);
    m_MouseLocked = true;
}

void Input::Uninit() {}

void Input::Update() {
    // --- キーボード状態の更新 ---
    memcpy(m_OldKeyState, m_KeyState, 256);
    GetKeyboardState(m_KeyState);

    // マウスの左右クリック状態を GetAsyncKeyState で確実に取得して上書き
    m_KeyState[VK_LBUTTON] = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 0x80 : 0x00;
    m_KeyState[VK_RBUTTON] = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 0x80 : 0x00;

    // ゲームパッドの入力を仮想キーへ合成(ウィンドウ非アクティブ時は無視)
    UpdatePad();

    // アプリケーションウィンドウがアクティブかどうかを取得
    bool isWindowActive = (GetForegroundWindow() == GetWindow());

    // --- マウスロック制御の更新 ---
    // ウィンドウがアクティブな場合のみ、Escキーや左クリックによるロック切り替えを処理する
    if (!m_LockAllowed) m_MouseLocked = false;
    if (isWindowActive && m_LockAllowed) {
        // Escキーが押されたらロック解除
        if (GetKeyTrigger(VK_ESCAPE)) {
            m_MouseLocked = false;
        }

        // 左クリックされたらロック状態に戻す（ただし、ImGui操作中を除く）
        if (!m_MouseLocked && GetKeyTrigger(VK_LBUTTON)) {
            if (ImGui::GetCurrentContext() == nullptr || !ImGui::GetIO().WantCaptureMouse) {
                // クリック位置がウィンドウのクライアント領域内にあるかチェック
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(GetWindow(), &pt);
                RECT rect;
                GetClientRect(GetWindow(), &rect);
                if (PtInRect(&rect, pt)) {
                    m_MouseLocked = true;
                }
            }
        }
    }

    // --- マウス位置の更新 ---
    POINT point;
    GetCursorPos(&point); // スクリーン座標でのマウス位置取得

    // ロックが必要か判定（ウィンドウがアクティブで、かつm_MouseLockedがtrueの場合のみロック）
    bool shouldLock = isWindowActive && m_MouseLocked;
    static bool s_WasLocked = false;   // 前フレームでロック（カーソル中央固定）していたか
    struct WasLockedUpdater { bool& f; bool v; ~WasLockedUpdater() { f = v; } } wasLockedUpdater{ s_WasLocked, shouldLock };

    if (!shouldLock) {
        m_MouseMoveX = 0;
        m_MouseMoveY = 0;
        // カーソルを表示する
        SetCursorVisibility(true);
    }
    else {
        // カーソルを非表示にする
        SetCursorVisibility(false);

        // 自ウィンドウのクライアント領域の中心（スクリーン座標）を計算
        // これによりマルチディスプレイ環境やウィンドウモードで移動した場合でも正しく動作します
        RECT rect;
        GetClientRect(GetWindow(), &rect);
        POINT center = { (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2 };
        ClientToScreen(GetWindow(), &center);

        // 中央位置からの差分を移動量とする
        m_MouseMoveX = point.x - center.x;
        m_MouseMoveY = point.y - center.y;
        // ロックし始めた最初の1フレームは、カーソルが中央から離れた位置にあるだけなので視点を動かさない
        // （タイトルでボタンを押した位置の差分が、次の場面の最初の視点移動になってしまうため）
        if (!s_WasLocked) { m_MouseMoveX = 0; m_MouseMoveY = 0; }

        // マウスカーソルを中央に戻す（これによって無限に回転できるようにする）
        SetCursorPos(center.x, center.y);
    }
}

bool Input::GetKeyPress(int k) { return (m_KeyState[k] & 0x80) != 0; }
bool Input::GetKeyTrigger(int k) { return ((m_KeyState[k] & 0x80) != 0) && ((m_OldKeyState[k] & 0x80) == 0); }