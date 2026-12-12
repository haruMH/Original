#pragma once
#include <DirectXMath.h>

// =================================================================
// タイトル画面の着弾演出（静的クラス）
// =================================================================
// 投げた敵と吹き飛ぶ群れの位置を受け取り、彗星の尾・着弾の魔法陣・衝撃波などを
// 専用シェーダー(impact_fx_ps)で重ねて描く。Launch から LIFE 秒ほどで自然に消える。
class ImpactFx {
public:
    static void Reset();    // すぐに消す
    static void Launch();   // 敵を発射した瞬間
    static void Update();   // 毎フレーム
    static void Track(int index, const DirectX::XMFLOAT3& pos, float radius, bool alive);  // 0=投げた敵, 1〜8=群れ
    static void Impact(const DirectX::XMFLOAT3& pos, float holdSeconds, float groundY, float groundSlope);
    static void Spark(const DirectX::XMFLOAT3& pos, float size, bool water);   // ぶつかり・着水
    static void Draw();     // ImGui のフレーム中に呼ぶ
    static void Release();  // D3Dリソース解放(タイトル終了時)
};
