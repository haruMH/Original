#pragma once
#include "main.h"

// =================================================================
// 水しぶき演出（静的クラス）
// =================================================================
// 水面に何かが落ちたときの水しぶき。1回の着水で次をまとめて出す:
//   先細りの水柱（立体メッシュ）/ 外へ反る王冠 / 丸いしずく(ハイライト付きの板) / 霧状のしぶき / 水面の波紋(Beach)
// 描画は depth テストのみ・書き込みなしの半透明。シェーダーは splash_ps.hlsl。
// タイトル画面用: 更新と描画は TitleThrow / TitleScene から呼ぶ。
class SplashSystem {
public:
    static bool Init();      // GPU リソースを作る（何度呼んでもよい）
    static void Uninit();
    static void Clear();     // 出ているしぶきを全部消す

    // 水面の (x,z) に着水。power=大きさ(0.5〜2.2くらい。重いほど大きい)
    static void Spawn(float x, float z, float power);

    static void Update();    // 毎フレーム（1/60秒刻み）
    static void Draw();      // 3D 描画パスの中で呼ぶ
};
