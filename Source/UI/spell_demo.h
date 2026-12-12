#pragma once

// =================================================================
// タイトル画面の詠唱の見本（静的クラス）
// =================================================================
// 掴んだ敵を投げる前に、3つの弧を一筆で描くリズム入力を見せる。
// 叩けば判定し、叩かなくても自動で成功する。本編の CastingSystem とは独立。
// 描画は専用シェーダー(spell_fx_ps)を ImGui の描画の途中で呼ぶ。
class SpellDemo {
public:
    static void Start();
    static void Update(bool hit);               // 溜めと飛行の間、毎フレーム
    static void Cast();                         // 敵を発射した瞬間(閃光を出して終わる)
    static void Stop();                         // すぐに消す
    static void SetAnchor(float nx, float ny);  // 掴んだ敵の画面上の位置(0〜1)
    static void Draw();                         // ImGui のフレーム中に呼ぶ
    static void Release();                      // D3Dリソース解放(タイトル終了時)
    static float NoteTime(int index);           // index番目の角に着く時刻(秒)
};
