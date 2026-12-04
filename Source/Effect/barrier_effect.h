#pragma once
#include "main.h"
#include <wrl/client.h>

// =================================================================
// ガードのバリア（静的クラス）
// =================================================================
// ガード中、プレイヤーを包む六角形ハニカムの半透明の球を専用シェーダー(barrier_ps)で描く。
// ガード開始時は光の輪が上から下へ走り、広がって消える外殻を出す。パリィ中は白く強く瞬く。
class BarrierEffect {
private:
    static Microsoft::WRL::ComPtr<ID3D11Buffer>             m_SphereVB;
    static Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_VS;
    static Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_PS;
    static Microsoft::WRL::ComPtr<ID3D11InputLayout>        m_IL;
    static Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_DepthState;   // テストON / 書き込みOFF
    static UINT                                             m_VertexCount;
    static int                                              m_Time;
    static int                                              m_Intro;        // ガード開始からの経過フレーム
    static float                                            m_Fade;         // 出現/消滅フェード(0〜1)
    static bool                                             m_WasGuard;

public:
    static bool Init(ID3D11Device* device);
    static void Uninit();
    static void Update();
    static void Draw();
};
