#pragma once
#include "fx/effect_system.h"
#include <string>

// =================================================================
// ゲームから EffectLib を使うための窓口
// =================================================================
// Assets/effect/*.json を起動時に全部読み込み、名前で再生する。
// エディタで保存した内容は起動中でも反映する(Debug は常時、Release は起動引数 -fxlive のときだけ)。
// ゲーム固有の計算(威力から段階、段階の色など)は呼び出し側で行い、結果だけを渡す。
namespace GameFx {

bool Init();
void Uninit();
void Clear();                 // 再生中のものを全部消す(シーン切替用)
void Update();                // 固定ステップ(1/60秒)で呼ぶ
void PollReload();            // 保存された JSON とシェーダー(.cso)を読み直す。ポーズ中も効くよう、更新の停止とは別に呼ぶ
bool IsLive();                // 起動中の反映が有効か
void Report(const std::string& message);   // 反映の結果をログと画面左下に出す
void Draw(fx::Stage stage);   // BeforePost: シーン描画の最後 / AfterPost: ポスト合成の後

fx::Handle Play(const char* name, const fx::PlayParams& params);
const fx::DrawStats& GetStats();

} // namespace GameFx
