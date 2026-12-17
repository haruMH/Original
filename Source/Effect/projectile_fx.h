#pragma once
#include "main.h"
#include <wrl/client.h>

// =================================================================
// 弾の専用描画（projectile_ps）
// =================================================================
// カメラ向きの板1枚に、弾の見た目をシェーダーでプロシージャルに描く。
// 敵の弾(プラズマ球)と、プレイヤーが回転して投げた投擲物(炎/水)で同じシェーダーを使う。
class ProjectileFx {
public:
    enum Element { ENEMY_BOLT = 0, FIRE = 1, WATER = 2 };

    static bool Init(ID3D11Device* device);
    static void Uninit();
    static bool IsReady() { return m_PS && m_VS && m_QuadVB && m_IL && m_DepthState; }

    // 通常パス(シーン描画中)から呼ぶ。シャドウ/アウトライン中は何もしない。
    // size: 板の一辺(m) / spin01: スピン強度(0〜1) / color: ENEMY_BOLT のみ使用 / seed: 個体差(0〜1)
    static void Draw(const XMFLOAT3& pos, float size, int element, float spin01,
                     const XMFLOAT3& color, float seed);

private:
    static Microsoft::WRL::ComPtr<ID3D11Buffer>             m_QuadVB;
    static Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_VS;
    static Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_PS;     // projectile_ps.cso
    static Microsoft::WRL::ComPtr<ID3D11InputLayout>        m_IL;
    static Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_DepthState; // テストON / 書き込みOFF
};
