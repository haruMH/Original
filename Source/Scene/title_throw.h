#pragma once
#include <DirectXMath.h>

// =================================================================
// タイトル画面の「掴んで投げる」決定演出（静的クラス）
// =================================================================
// タイトルを「敵を投げて遊べる場所」にする。魔女や掴んだ敵をクリックすると
//   溜め(魔力が集まる) → 発射(曲線で飛ぶ・光の尾) → 着弾(ヒットストップ・群れが衝突で吹き飛ぶ)
//   → 海へ落ちて水柱と波紋 → 群れと掴んだ敵が戻ってくる
// を繰り返せる。メニューで決定したときだけ星形ワイプで画面が切り替わる。
class TitleThrow {
public:
    // 掴んだ敵・群れ・粒を作る。anchor=掴んだ敵が浮かぶ杖の先の位置、witchPos=魔女の足元
    static void Build(const DirectX::XMFLOAT3& anchor, const DirectX::XMFLOAT3& witchPos);

    // 魔女か掴んだ敵の上(画面の割合 0〜1)をクリックしたとき、溜めて投げる演出を始める。何度でも遊べる
    static bool TryThrow(float mx, float my);
    static bool IsOverTarget(float mx, float my);   // その位置が魔女か掴んだ敵の上か

    // 「クリックで投げる」の案内を出す位置(画面の割合)。投げられる状態のときだけ true
    static bool GetHint(float& nx, float& ny);

    // メニューで決定したとき。星形ワイプで画面を覆い、終わったら action を呼ぶ
    static void Leave(void (*action)());

    // 毎フレーム。skip=決定がもう一度押された(ワイプ中なら省略して action を呼ぶ)
    static void Update(bool skip);

    static bool IsActive();

    // 演出中のカメラ。eye/target は通常のカメラ位置を渡し、演出中は書き換えて true を返す
    static bool ApplyCamera(DirectX::XMFLOAT3& eye, DirectX::XMFLOAT3& target);
};
