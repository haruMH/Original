#pragma once
#include "main.h"

class Input
{
private:
    static BYTE m_OldKeyState[256];
    static BYTE m_KeyState[256];

    // 追加：マウスの移動量
    static long m_MouseMoveX;
    static long m_MouseMoveY;

    // 追加：マウスがロックされているかフラグ
    static bool m_MouseLocked;
    static bool m_LockAllowed;   // falseの間はロックしない(タイトルなど。クリックでも再ロックされない)

    // ゲームパッド(XInput)。右スティックは -1〜1(デッドゾーン処理済み)
    static float m_PadRightX;
    static float m_PadRightY;
    static bool  m_PadConnected;
    static bool m_PadVertical; // 今フレーム、パッドの上下入力(左スティック/十字キー)があるか
    static WORD m_PadButtons;
    static WORD m_PadButtonsOld;
    static void UpdatePad();

public:
    static bool IsPadVertical() { return m_PadVertical; }
    // パッドのボタン(XINPUT_GAMEPAD_* のマスク)が今フレーム押されたか
    static bool GetPadTrigger(WORD mask) { return (m_PadButtons & mask) && !(m_PadButtonsOld & mask); }
    static float GetPadRightX() { return m_PadRightX; }
    static float GetPadRightY() { return m_PadRightY; }
    static bool  IsPadConnected() { return m_PadConnected; }

    static void Init();
    static void Uninit();
    static void Update();

    static bool GetKeyPress(int vKey);
    static bool GetKeyTrigger(int vKey);

    // 追加：マウス移動量取得用ゲッター
    static long GetMouseMoveX() { return m_MouseMoveX; }
    static long GetMouseMoveY() { return m_MouseMoveY; }

    // 追加：マウスロック状態制御用
    static bool IsMouseLocked() { return m_MouseLocked; }
    static void SetMouseLocked(bool lock) { m_MouseLocked = lock; }
    static void SetLockAllowed(bool allowed) { m_LockAllowed = allowed; if (!allowed) m_MouseLocked = false; }
};