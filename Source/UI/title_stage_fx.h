#pragma once

// =================================================================
// タイトル画面の2D演出（静的クラス）
// =================================================================
// 集中線 → 曲線(ベジェ)で一筆書きする星の軌跡 → ロゴ → 光の玉と粒子 の順に重ねる。
// 描画は ImGui の背景描画リストを使う（ロゴはコールバックで間に挟む）。
class TitleStageFx {
public:
    static void Start();
    static void Stop();                      // 星形ワイプ用のGPUリソースを解放（シーン終了時）
    static void Update(int selectedIndex);   // 毎フレーム。選択項目に応じて光の玉が移動する
    static void Skip();                      // 星を描き終えた状態にする
    // 決定の投げ演出用（title_throw から呼ぶ）
    static void SetRush(float k);                       // 集中線の強さ 0〜1
    static void SetVignette(float k);                   // 画面の四隅の暗さ 0〜1
    static void Impact(float nx, float ny);             // 着弾: 白い閃光・火花・衝撃リング。座標は画面の割合
    static void SetWipe(float u, float nx, float ny);   // 星形ワイプの進み 0〜1
    static void Draw();                      // ImGui のフレーム内で呼ぶ
};
