# GM31 DX11_Original 専用ルール（グローバル規約に追加）

共通ルール参照: @.agents/AGENTS.md
（作業引継ぎメモ: `HANDOVER.md` / リファクタリング計画書: `.agents/REFACTORING_PLAN.md`）

## ゲーム概要
遠心力テーマの3Dアクション。核ループ＝「掴む → 回す(スピン) → 投げる」。ボス戦・ハブ・進行/セーブ・アイテムあり。

## 設計方針（最重要）
- 威力の源は**スピン量(チャージ)**。回転せずに強くなる抜け道を作らない。
- 新要素(アイテム/ボス/演出)は核ループを強化するものに限る。単なる数値アップは避ける。
- 回転せず投げる＝ダメージ無し・ノックバックのみ(脱出手段、クールダウンあり)。

## ディレクトリ地図（ここから探索を始める）
- Core: manager(シーン/オブジェクト/演出), game_constants.h(定数), progression/save
- Player: player.h(PlayerState), player_combat(掴み/スピン/投げ), player_movement, player_visual
- Enemy: enemy(EnemyState: FLYING等), boss_enemy, boss_phase_attack, enemy_affix(爆発/雷)
- Stage: collision_system(衝突・スピンなぎ払い), field/wall/prop
- Graphics: render_system(インスタンス描画), renderer / UI: score_hud(HUD全般)

## 既知の落とし穴
- `Player::GetAngularVelocity()` は回転角の差分から毎フレーム算出(player_movement.cpp)。投擲威力の根拠に使うとスピン無しでも威力が乗る。威力は `m_CurrentSpinSpeed` を根拠にする。
- 投擲ダメージは `Enemy::GetThrowSpinRatio()`(0〜1)を collision_system.cpp が参照。
- ボスは `Manager::GetGameObject<BossEnemy>()` でキャッシュ返却(全探索しない)。

## バランス変更ルール
- `game_constants.h` の既存値は変更しない。新規は追加のみ。変更が必要なら事前確認。

## クォータ節約ルール（本プロジェクト）
- 探索は上の地図を起点に、関数単位(offset/limit)で読む。プロジェクト全体Grep・Explore/Planサブエージェントは使わない。
- 大きな.cpp(collision_system, score_hud, boss_enemy, gameplay_scene等)は全体Read禁止。Grepで行番号特定→該当範囲のみ。
- 【必須】エラー検出のビルドは必ず **Release|x64** で行う(`-p:Configuration=Release -p:Platform=x64`。Debugは使わない。グローバル規約のDebug指定よりこちらを優先)。
- ビルドは各Step完了時に1回。報告は「エラー有無」のみ。エラー時は該当行だけ抽出して修正(同一エラーは最大2回)。警告・ログ全文は出さない。
- プレイ検証・スクリーンショット・ブラウザ操作はしない(手触り確認はユーザーが行う)。
- 変更はEditの差分のみ。コード再掲・長い解説なし。報告は変更ファイル名＋要点1〜2行。
- 区切りごとに「/clear 推奨」を添える。再開に必要な情報は下の「現在の作業」に更新する。
- 3ファイル以上の変更は着手前に3行以内の計画を提示。

## モデル使い分け（Notion「開発タスク」の「モデル」「エフォート」列）
- 普段は Sonnet / medium。1タスク=1会話(/clear 直後に依頼)。
- 「〇〇のタスクをやって」と言われたら、該当タスクを読み、2列の値が今の設定と違うときだけ `set_session_model` / `set_session_effort`(self) で切り替えてから着手する。
- 【必須】作業着手前に必ず切り替え確認を行う。ミスの経緯と手順: Notion「AI作業ルール: モデル・エフォート切り替えの確認漏れ（反省と今後の対策）」(https://app.notion.com/p/4331cef1e6cf8131b650d63c4e6dccb8?pvs=204)。
- タスク追加時は2列を下の表で機械的に決め、メモに対象ファイルと完了条件を書く。空のタスクは着手時に記入する。作業中に追加する場合は切り替えない。
- 2回失敗したら止めて報告し、右端の設定への切り替えを提案する(了承後に切り替え)。Opus は Sonnet / high の昇格先のみ。Fable・xhigh・max は使わない。
- 完了時に Sonnet / medium 以外のままなら一言知らせる。
- モデルID: Haiku=claude-haiku-5-5、Sonnet=claude-sonnet-5-5、Opus=claude-opus-5-5。

| 対象 | モデル / エフォート | 2回失敗したら |
|---|---|---|
| コードを触らない(タスク追加・メモ整理) | Haiku / low | 報告のみ |
| 直す場所が分かる小修正 | Haiku / medium | Sonnet / medium |
| 仕様が決まった機能追加 | Sonnet / medium | Sonnet / high |
| 原因不明のバグ・シェーダー・設計 | Sonnet / high | Opus / medium |

## ブランチ運用ルール
- 新しい作業(機能追加・調整・修正)を始めるときは、着手前に新ブランチ(feature/xxx)を切る。現在ブランチが別作業のままなら、切るかどうかをユーザーに確認する。
- 前の作業が未コミットなら、先にコミット/退避の扱いを確認してからブランチを切る。

## 後回しメモ（実装後に遊んでから再検討。完了したら削除）
- 発射方向: 実装済み(feature/tangent-throw)。回転中に放すボタンを押すと「リリース予約」になり、敵が狙い(カメラ正面+近くの対象への吸い付き)を通過する瞬間に放つ。値は game_constants.h の AIM_ASSIST_* / RELEASE_MAX_WAIT_FRAMES。手触り確認待ち。
- 回転が速いほど接線ブレを小さく(高威力=狙いやすい)。ただし回転中のリスクは高く。
- 難易度は最高速度ではなく「チャージ到達時間」「エイム補助強度」「リスクの重さ」で調整。
- 回転中のなぎ払い(HandleSpinSweep)を消すかはStep3後に再判断(現状は維持)。

## 現在の作業
回転必須化: Step1 非回転投げ(ノックバックのみ+クールダウン)+抜け道封じ → Step2 4段階チャージ(30/60/90/100%保証、4段階目に爆発等) → Step3 チャージ演出+回転中リスク → Step4 クールダウン/段階UI(score_hud)。
詳細プラン: C:\Users\HARU17\.claude\plans\reply-4-tidy-allen.md
進捗: Step0〜4すべて完了(ビルド成功・手触り確認待ち)。チャージ演出は放電→オーラ(Source/Effect/aura_effect、Manager::Drawから描画)に変更。UIは score_hud の DrawChargeGauge(右下: 4分割チャージ+クールダウンバー)。次: 遊んで調整、後回しメモ(接線発射/難易度)の再検討。

### 拠点の見栄え強化(feature/field-visual。進行中)
- 実装済み: ブルーム強化(HDR R11G11B10)、SSAO半解像度、夜の蛍(ambient_effect)、焚き火/かがり火の点光源(最大4灯, b7)、草(grass_system, カメラ中心2層)、丘と木と芝敷物(Stage/hill_terrain)、空の山(sky_ps)、外周は見えない壁+柵。
- 素材: Assets/model/nature(Quaternius Stylized Nature MegaKit, CC0)。ライセンス記録は Assets/CREDITS.md(素材追加時に必ず追記)。ObjModelは複数テクスチャ+アルファテスト対応、/nature/ は foliage_ps(軽量PS)で描画。PropModelは同一OBJを共有キャッシュ。
- 未コミット: GPU/CPU計測(Renderer::GpuMark、Manager::s_DbgCpu*)、拠点の確認用オーバーレイとF5/F6/F7切替(hub_scene.cpp の「確認用」。確認後に削除)、草の2層化、foliage_ps、自然物の本配置。
- FPS問題(フルスクリーン36〜42): CPUは update0.1ms/draw-submit0.3ms で問題なし。GPUの重さは **標準 pixelShader.hlsl** に集中(地面 ground 3〜10ms、物体 objects 5〜16ms。影16タップPCF+床ノイズ+点光源4灯ループ)。草・丘・自然物を個別にOFFしても各+3FPSのみ。次の手: pixelShader の影を8タップ化/距離で省略、床ノイズの簡略化、点光源ループの条件省略、必要なら内部解像度スケール。
- FPS対策(未コミット・手触り確認待ち): pixelShader の影を4点下見→半影のみ16点、床ノイズをFogEnd付近で省略、点光源の半径外スキップ。renderScale を実装(設定の「レンダリング解像度」50〜100%。Renderer::ApplyRenderScaleIfChanged、シーン/深度/ポストを縮小し合成で拡大+CAS。scale<1のみ合成結果をシーン解像度のLDR一時画像へ出し、オーラ等もそこへ描いてから upscale_ps で画面へ拡大。深度コピー方式はimgui区間+3.4msで廃止)。HUD(ScoreHUD)はシーンRT内なので縮小時はやや柔らかい。計測: Wallpaper Engine 稼働中は約10fps低下(38→46〜50)。post(合成)4.4msは中身の割に重く待ち時間混入の疑い。
- テクスチャのBC7化: 大きい14枚(nature 2048px×5+1024×2、壁1024×7)を AssetConverter で .dds 化し同フォルダへ配置(pngは残す)。Renderer::CreateTexture が同名 .dds を優先(BC1/3/7、sRGB指定はUNORMとして扱う。変換時に sRGB出力だと色が変わるため注意)。効果は未測定。
- 最大の原因: ゲームが内蔵GPU(Intel UHD)で動いていた(D3D11CreateDeviceのアダプタ未指定)。main.cpp に NvOptimusEnablement/AmdPowerXpressRequestHighPerformance を追加して専用GPUへ。以降のFPS/GPU計測はこれ以前の値と比較不可(再測定すること)。
- 中世の村(Medieval Village MegaKit Standard, CC0): Assets/model/medieval/ に必要な部品のみ取り込み(mtlのmap_Kdは textures/ 相対に書き換え済み。元は Downloads に残存)。hub_scene.cpp の自然物ブロック内 `house()` で、壁2mモジュールを組んだ家(6x8m, 等倍)を拠点の四隅に4軒+荷車/木箱(奥)。屋根の原点=家の中心に当たり判定(中には入れない)。向き・高さ・ドア位置は確認済み(壁の外向き=ローカル+z、屋根原点y=2.6、三角壁y=3.12、ドア板は-0.51ずらす)。
- 中世の家の法線マップ: obj_model が /medieval/ のモデルだけ map_Bump を読みスロット1へ、Shaders/medieval_ps.hlsl(pixelShader+法線マップ。接線はddx/ddy)で描く。調整は medieval_ps.hlsl 先頭の NORMAL_STRENGTH(凹凸の強さ)と NORMAL_FLIP_Y(凹凸が逆に見えたら0にする)。取り込みスクリプトは medieval の mtl を書き換える(map_Kd/map_Bump は textures/ 相対)。
- ファイル整理: ステップ1(素材取り込み)完了。ステップ2完了(.hlsl21個を Shaders/ へ移動。vcxprojのInclude修正のみで、.cso出力先は$(ProjectDir)直下のまま=実行時パス不変。fade_systemの.hlsl予備パスも修正。新規シェーダーは Shaders/ に置く)。確認用オーバーレイ(F5〜F7)は削除済み。未着手のステップ3: ルートのログ類を logs/ へ、Assets/model の Kenney素材を survival_kit/ に整理(コード内パス文字列も修正)。各段階でビルド+起動確認してコミット。
- 注意: Releaseは x64\Release で実行され Assets のコピーが漏れることがある。ObjModel は ../ ../../ を探すフォールバックあり。drive-download(63モデル)とMedieval Village MegaKit(Standard)は Downloads 内に未取り込み(使う時は CREDITS.md に追記)。
- 拠点の更新: 床を自作の石畳(Assets/texture/cobble*.png、Field::SetFloorTexture で hub のみ。medieval_ps で法線マップ)に変更。旧Kenney系プロップ(柵/木箱/樽/テント等)は hub_scene から全削除(炎と松明の光・ゲート柱・サンドバッグは残置)。中世の家は house(...,nx,nz,deco) で4種(6x8/8x8/4x6/6x10)＋煙突/雨戸/丸ドア。中世テクスチャ12枚はBC7 .dds化(ロード短縮。obj_modelは法線も.dds優先)。草は3層(近/遠/超遠 66mまで)で、遠景層は内縁から徐々に大きくなる(grass_vs の ramp)。未確認: 煙突の位置、4m幅の屋根の高さ、草の境目。
- 拠点レイアウト変更: 中央に幅6mの道(Field::SetRoad, road*.png)を南北に通し、左右に6棟(塔3階/二階建て含む)を道向きに配置。ゲートは北端(0,19)の大きな門(アウトラインなし: RenderComponent::outline)。鍛冶台(-12,13)・サンドバッグ(13,14)に移動。アウトラインは非一様スケールを補正。丘の遠景は針葉樹のみ(hill_terrain CONIFER_RATIO)。foliage_ps は FACET_SMOOTH で法線を上向きに寄せる。
- 床に視差オクルージョンマッピング: Shaders/floor_ps.hlsl(POM_SCALE/POM_DIST)。法線マップのアルファ=高さ(cobble_normal/road_normal)。Field が床と道に使う。

### 読み込みの高速化(feature/hybrid-cpu。コミット済み)
- 起動ロード約2.2→0.55秒: OBJテクスチャをモデル間で共有＋OBJ解析を from_chars 化(obj_model.cpp、頂点データは100モデルで一致確認)＋読み込みスレッド上限4→8(loading_scene.cpp)。
- BGM(mp3)はストリーミング再生化(sound_manager の StreamBGM、未コミット・音の確認待ち)で起動時の全展開を廃止。ロード画面の下限は MIN_DISPLAY_SECONDS 0.35秒。短縮効果は未測定。Pコア/Eコアの指定(QoS)は未導入。

### タイトル画面の演出(feature/title-throw-anim。コミット済み)
- タイトルは昼固定(WorldLook::SetHold)で、6〜9キーで時間を切り替える(夜は蛍)。2026-12-12 に学内コンテスト提出用フォルダを Desktop\TH_AT13C_10_OnoHaru に作成。
- 詠唱の見本(Source/UI/spell_demo, Shaders/spell_fx_ps)と着弾演出(Source/UI/impact_fx, Shaders/impact_fx_ps)。色と図形は Shaders/fx_common.hlsli、全画面描画は Source/UI/fullscreen_fx.h を共有。値の計算は *_fx_params.h(エンジン非依存)。
- ゲーム名は SPELL BEAT(リズム+魔法の3Dアクション。回転は入れない方針)。タイトル曲 BGM_Title_UltraRacing.mp3。
- 未確認: ゲーム内の着弾の見た目と GPU 負荷。音符と曲の拍は未同期。本編の詠唱は旧い見た目のまま。

### 投げアニメの本編適用(feature/ingame-throw-anim。コミット済み・手触り確認待ち)
- 掴み/回転中は右手を上げ、放すと前へ振り出す(タイトルと同じ姿勢。player_visual.cpp の DISPLAY_THROW_FRAMES=44)。脚は移動クリップのまま。

### エフェクトエディタ(feature/effect-lib。進行中)
- 計画: C:\Users\HARU17\.claude\plans\valiant-painting-gosling.md（部品の組み合わせ方式。Step 0〜6）
- 進捗: Step 1(EffectLib の土台)と Step 2(命中エフェクトの移行と JSON 読込)を実装済み。ビルド成功、旧実装との画素比較は一致。**ゲーム内の見た目と計測はユーザーの確認待ち**。
- 構成: EffectLib/(静的lib。Renderer を知らない) / Source/Effect/game_fx(ゲーム側の窓口) / Assets/effect/*.json / external/nlohmann/json.hpp。部品シェーダーは EffectLib/Shaders/fx_*_ps.hlsl で、調整値は cbuffer FxParams(b9) に初期値付きで書く。
- 確認用キー(Source/Effect/fx_check.h): F7=命中エフェクトを出す(段階0〜4) / F8=新旧の計測(約12秒。exe と同じフォルダの fx_bench.txt) / F9=新旧切替。
- Step 3 実装済み: EffectEditor/(x64\Release\EffectEditor.exe。空のシーンで作成・編集・保存。`-selftest` で自動チェック)。シェーダー項目の自動生成と @range、保存時の Release への書き込み(Step 4・5 の一部)も入れた。
- Step 4 実装済み: GameFx::PollReload が 0.5秒ごとに Assets/effect/*.json の更新日時を見て読み直す(Debug は常時、Release は起動引数 `-fxlive`)。壊れた JSON は前の内容で継続し、画面左下に理由を出す。
- Step 5 実装済み: エディタの shader_watcher が EffectLib/Shaders の .hlsl/.hlsli を監視してコンパイルし、.cso をプロジェクト直下と Release に書く。ゲームは PollReload で .cso も読み直す。失敗時は前のシェーダーで継続。新しい *_ps.hlsl は自動で一覧に出るが、ビルド対象にするには EffectLib.vcxproj への追加が必要。
- Step 6 の砂埃とブルームを実装済み: dust_run/land/dash.json(fx_puff_ps。旧 DustSystem と分布・画素で一致を確認)。形式に emit(箱・輪)、lifeRandom、lift、motion の flat/normalize/damping/rise を追加。エディタの post_preview がゲームの postEffect の .cso でブルーム等をかける(SSAO・輪郭線・時間帯の色は無し)。砂埃も F9 で新旧が切り替わる。
- エディタの表示: 床は1m市松、背景4種(1〜4キー: 暗い/中間/明るい/昼の草原)、F キーでエフェクト全体を映す(preview_scene)。
- 残り: エディタだけで作った新エフェクト1個をゲームへ入れる、計測表の作成(Step 6)。
- 次: 新旧の見比べが済んだら fx_check.h と hit_impact_effect.cpp の旧実装(g_Impacts、Draw、hit_impact_ps.hlsl)、dust_system.cpp の旧実装を削除。

### プレイヤーのポーズ調整エディタ(feature/player-pose-editor。進行中)
- 目的: ポーズの数値をエディタで見ながら調整し、保存したらゲームに反映する。計画: C:\Users\HARU17\.claude\plans\player-pose-editor.md(Step 1〜5)。feature/effect-lib から分岐。
- Step 1 実装済み: 姿勢の計算と調整値を Source/Player/player_pose.h/.cpp(PlayerPose / PoseParams)へ移した。Player や Manager を参照せず、PoseInput で受け取る(エディタと共用するため)。PlayerVisual は状態を渡して呼ぶだけ。旧実装と全モーション 5692 フレームで骨・杖の行列が完全一致。
- 姿勢の数値はエディタで変える(旧 HOLD_* / RUN_* / GUARD_* / CAST_* / THROW_* は廃止)。
- エディタのプレイヤー画面を実装済み: EffectEditor のメニュー左端「プレイヤー」、または起動引数 `-player`。pose_editor(動きの一覧・数値・再生・履歴・見比べ)と editor_renderer(ゲームの renderer.h の宣言のうち、モデル描画に要る関数だけをエディタ用に実装。skinned_model.cpp 等はゲームと同じファイルをビルド)。
- 項目を増やすとき: pose_params.h の PoseParams に変数、pose_params.cpp の一覧表に1行。JSON とエディタの欄は自動で増える。
- Step 2・3 実装済み: 値は Assets/anim/player_pose.json(無ければ PoseParams の初期値)。PlayerVisual が 0.5秒ごとに見て読み直す(Debug は常時、Release は `-fxlive`)。保存→起動中のゲームへの反映を確認済み。**JSON がある間は、初期値を変えても効かない**。
- 体の点を矢印で動かす操作を実装済み(pose_editor の FindSlots / SolveDrag / UpdateHandles)。手・肘・膝・足・腰を引っ張ると、対応する数値を逆算する(数値を少し動かして点の動きを調べる減衰付き最小二乗法)。どの点がどの項目を動かすかは FindSlots に書く。走りの膝・足は項目が無いので対象外。待機と投げに脚・腰の項目を追加(初期値0)。
- 回転モードを実装済み(W=移動 / E=回転。pose_editor の FindRings / MeasureRings / Turn / UpdateRings)。骨の点を選ぶと輪が出て、回した分だけ角度の項目を直す。どの骨がどの項目かは FindRings に書く。走りの太もも・膝は左右共通の項目なので両脚に効く。投げの右手首は待機と同じ値を使うため輪を出さない。
- 杖と腰を実装済み: 杖だけの移動・回転は各グループの staffPos / staffRot(投げは Up / Front の2組。詠唱の締めは cast を使う)。計算は PlayerPose::StaffAdjust、回転の中心は右手の握り(StaffGrip)。手は付いてこない。腰の左右・前後・回転は hipsSide / hipsFront / hipsRot(足はその場に残る。SkinnedModel::SetLegPin が膝の曲がりで合わせる。高さは初期値から変えた分だけ足に伝えない)。足首の回転は各グループの lFoot / rFoot。足の移動は膝をその場に止める(pose_editor の HeldKnee / DragError)。Shift を押す間は膝も動く(m_FreeKnee)。パリィはキーフレーム方式(下の項目)。
- パリィのキーフレームを実装済み: 弾いてからのコマ+ポーズ一式を1個のキーとして最大16個(PoseParams::Parry、JSON の parry.keys)。計算は Source/Player/parry_keys(単調3次補間。杖の向きは方角・傾き・ひねりに分け、方角を -135〜225度で表して必ず体の前を通す)。始まりと終わりは guard の構え。最初のキー〜最後のキーの間は杖を左手だけで持つ。キーは構えからの差ではなく絶対値。エディタでは、止めて点を動かすと、そのコマにキーが自動でできる(pose_editor の EnsureKey)。◆の列は DrawKeys、キーの項目は pose_params.cpp の KEY_FIELDS。「右手/左手をならす」= TidyParryArm(6コマより近いキーをまとめ、手を前後と平均し、肘を外・後ろ向きにする。肘の向きが腕と平行に近いと反転してガクつく)。他の動きは次の項目。
- 全動作のキーを実装済み: パリィ以外は PoseParams::tracks[PoseTrack](JSON の keys.run など。0の項目は省略)。値は**元の動きからのずれ**で、キーが無ければ元のまま。PlayerPose::SelectTrack / UpdateTrack が列とコマを決め、m_KeyNow を PoseWithClips と StaffAdjust の最後に足す。種類は KindOf: Loop(待機・走り。クリップの位置に同期) / Hold(ダッシュ・ジャンプ・ガード・詠唱・掴み。最後のキーを保つ) / Once(着地・締め・投げ。最後はずれ0に戻る)。エディタは左の「動かしたときの保存先」で「今のコマ(◆)」と「動き全体」(従来の数値)を切替。◆の位置は FindSegments が動きを1回流して求める。
- 残り(余力): 動きに合わせてエフェクトを出す。操作感と各ポーズの見た目はユーザーの確認待ち。
