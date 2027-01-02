#pragma once
#include <d3d11.h>
#include <DirectXMath.h>

// =================================================================
// ゲームのモデル(SkinnedModel / PlayerHat)をエディタで描くための Renderer
// =================================================================
// ゲームの renderer.h の宣言をそのまま使い、モデルの描画に要る関数だけを editor_renderer.cpp で実装する。
// ゲームのコードを書き換えずに、同じモデルの描画コードを両方で使える。
namespace EditorRenderer {
    bool Init(ID3D11Device* device, ID3D11DeviceContext* ctx);
    void Uninit();
    // モデルを描く前に毎フレーム呼ぶ。今の描画先と同じ大きさの深度を用意し、カメラと光を設定する
    bool Begin(const DirectX::XMMATRIX& view, const DirectX::XMMATRIX& projection, const DirectX::XMFLOAT3& eye);
    void End();                  // 深度を外す
}
