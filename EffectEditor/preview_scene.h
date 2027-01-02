#pragma once
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>

// =================================================================
// エディタの何もないシーン(床と空、マウスで回すカメラ)
// =================================================================
class PreviewScene {
public:
    bool Init(ID3D11Device* device);
    void DrawBackdrop(ID3D11DeviceContext* ctx, float aspect);   // 画面全体を塗る

    // 床と空の配色。光るもの・煙・暗いものなど、見たいエフェクトに合わせて選ぶ
    static const int LOOK_COUNT = 4;
    static const char* LookName(int look);
    int look = 1;

    void Orbit(float dx, float dy);
    void Pan(float dx, float dy);
    void Zoom(float wheel);
    void ResetCamera();
    void Frame(const DirectX::XMFLOAT3& center, float radius);   // 向きは変えず、球が収まる距離にする

    void SetAngle(float yaw, float pitch) { m_Yaw = yaw; m_Pitch = pitch; }

    DirectX::XMFLOAT3 follow = { 0.0f, 0.0f, 0.0f };          // カメラがこの分だけ平行移動する(動く相手を追う)
    DirectX::XMFLOAT4 shadow = { 0.0f, 0.0f, 0.0f, 0.0f };    // 床の丸い影。中心のxとz、半径、濃さ(0で無し)

    DirectX::XMFLOAT3 EyePosition() const;
    DirectX::XMMATRIX View() const;
    DirectX::XMMATRIX Projection(float aspect) const;

private:
    DirectX::XMVECTOR Target() const;
    DirectX::XMVECTOR Eye() const;

    float             m_Yaw = 0.35f, m_Pitch = 0.25f, m_Distance = 14.0f;
    DirectX::XMFLOAT3 m_Target = { 0.0f, 1.5f, 0.0f };

    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_CB;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>      m_VS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>       m_PS;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_Depth;
};
