# 引継ぎ資料 (Claude Code → Antigravity)

プロジェクト: `C:\Users\HARU17\Desktop\GM31\DX11_Original` (DX11 / 遠心力3Dアクション「掴む→回す→投げる」)
現在ブランチ: `feature/skinned-player` (最新 ba7614c。push・dev へのマージは未実施)
更新: 2026-11-26

## 1. 現在の状態

直近のコミット(新しい順)
- ba7614c ガードのバリアを六角形シールドに / 回転の地面エフェクトを六角形ハニカムに / タイトル中カーソル常時表示 / vcxproj.filters整理
- 6dd3004 掴み・回転中は掴みの0.3秒の姿勢で固定 / 投げは頭0.3秒を省略し最後まで再生 / 確認用キー削除
- 0f5b4f1 スキンメッシュ(glTF/骨アニメ)対応、KayKit Barbarian差し替え、状態別アニメ、回避の残像
- 7fdf2c1 以前: 拠点の松明、リザルト演出(ResultBanner)、タイトルの砂浜と海、ショートモード など

未コミット: ビルドで更新される `.cso` のみ(下記「.cso の扱い」参照)。ソースは全てコミット済み。

## 2. 今回までに入れたもの(概要)

- **タイトルのモード**: ストーリー(続き/最初から) / ショートモード(チュートリアル→雑魚→ボス→タイトルへ。拠点なし、セーブ書き込みなし = `SaveSystem::SetShortMode`)。
- **背景**: 自作の砂浜と海(`Source/Stage/beach.*`, `Shaders/sea_ps/sea_vs.hlsl`)。クリア/ゲームオーバーも砂浜(時間帯違い)。拠点は `TownBackdrop`。
- **リザルト**: `Source/UI/result_banner.*` (見出しの1文字ずつ演出)。
- **プレイヤー**: キューブ → KayKit Barbarian のスキンメッシュ。
  - `Source/Graphics/skinned_model.*` (cgltf で GLB 読み込み、骨行列 b8、アニメ補間・フェード)
  - `Source/Player/player_visual.cpp` が状態→クリップ選択。`Assets/model/character/player.glb` + `anim/*.glb`
  - 回避の残像もモデル(`DrawGhost`)
- **掴み/回転**: 掴む(Interact)を0.3秒で停止し、回転中も同じ姿勢(`GRAB_HOLD_TIME`、`SkinnedModel::SetHoldTime`)。
- **ジャンプ**: Jump_Start は無効化(`m_ClipJumpStart` は pick しているが使わない/要確認)。空中は Jump_Idle を非ループで保持、着地の約12フレーム前に Jump_Land。
- **投げ**: Throw を 1.5倍速、開始 0.3秒、表示44フレーム。
- **バリア**: `Source/Effect/barrier_effect.*` + `Shaders/barrier_ps.hlsl`。六角形ハニカム球、ガード開始で光の輪+外殻、パリィで白寄り。旧火花は削除。
- **回転の地面エフェクト**: `Shaders/aura_ring_ps.hlsl` の地面クアッド部を六角形ハニカムに変更(光の壁/光柱の円筒部はそのまま)。
- **タイトルのカーソル**: `Input::SetLockAllowed(false)`(`input.cpp/.h`, `title_scene.cpp`)。

## 3. 未決定・未確認(次の候補)

1. 回転中(SPINNING)の専用アニメ: 現在は掴み姿勢の固定で代用。傾きなどの手続き的演出を足す案あり(未決)。
2. 今回の見た目は**全て未確認**(ユーザーが手触り確認する運用): 六角形バリア(fmod→floor 修正済み)、回転の地面ハニカム、タイトルのカーソル、投げの再生長さ。
3. 拠点の松明(ゲート柱に取り付け)の見た目は未確認。
4. `.cso` の追跡方針が未定(下記)。
5. title/clear/gameover_scene の旧 `Build*` 関数(未使用)が残っている。整理候補。
6. `feature/skinned-player` の dev へのマージ・push はユーザー指示待ち。
7. `Assets/CREDITS.md` に KayKit(CC0) は追記済み。素材追加時は必ず追記。

## 4. 開発ルール(ユーザーの方針。必ず守る)

- 日本語で応答。出力は最小(挨拶・前置き・長い解説なし)。報告は「変更ファイル名と要点1〜2行」。区切りで「/clear 推奨」。
- 変更は差分のみ。既存の定数・バランス値は変更しない(`game_constants.h` は新規追加のみ)。
- 3ファイル以上を変更する前は、3行以内の計画を出して承認を待つ。
- **コミット/push はユーザーが指示したときだけ**。ファイル削除・上書きも事前確認。
- プレイ検証・スクリーンショット・ブラウザ操作は AI はしない(確認はユーザー)。
- 素材のダウンロードは事前確認。ユーザーが Downloads に置く運用。使うのは CC0 など商用可のみ。取り込んだら `Assets/CREDITS.md`。
- 新しい作業は `feature/xxx` ブランチを切る(前の作業が未コミットなら先に扱いを確認)。
- 威力の源はスピン量(チャージ)。回転せず強くなる抜け道を作らない(詳細はルートの `CLAUDE.md`)。

## 5. ビルドと環境の注意

- ビルド: `bash C:/Users/HARU17/.claude/scripts/msb.sh GM31_0421.sln -p:Configuration=Debug -p:Platform=x64 2>&1 | grep -iE "error" | head`  (Visual Studio の MSBuild。エラー行だけ見る)
- **文字コード**: 既存の C++/ヘッダーは UTF-8 **BOM 付き + CRLF**(MBCS 前提のプロジェクト)。新規 C++ も BOM+CRLF にする。エディタが改行を LF に変えないか確認。
- **HLSL(.hlsl)は BOM なし**(BOM があると `X3000 Illegal character`)。改行は CRLF のまま問題なし。
- `.hlsl` は `Shaders/` に置き、vcxproj に `FXCompile` で登録(出力 `$(ProjectDir)%(Filename).cso` = ルート直下)。Solution Explorer のフォルダ分けは `GM31_0421.vcxproj.filters` に追記が必要(新規ファイルを足したら両方更新)。
- `char`/`std::string`/A系API。`TCHAR`/W系は新規導入しない。ComPtr管理、HRESULT検査。毎フレームの動的確保・ファイルI/O禁止。
- `fopen` 等は `_CRT_SECURE_NO_WARNINGS` が必要な箇所あり。
- HLSL の `fmod` は負数で符号が反転する。周期計算は `x - r*floor(x/r)` を使う(バリアのバグ原因だった)。
- 性能調査は最適化前に「どのGPUか」を確認(以前、内蔵GPUで動いて遅かった。`main.cpp` に専用GPU要求あり)。

## 6. 描画まわりの構造(次に触る人向け)

- 固定60Hz更新 + 描画補間。UI は ImGui。
- 定数バッファ: b0 world / b1 view / b2 proj / b3 material / b4 light+fog+CameraPosition / b5 LightVP / b6 per-effect / b7 点光源 / b8 ボーン。
- 頂点レイアウト VERTEX_3D: 位置, 法線, 色, UV, 接線(60バイト)。
- インスタンス描画(`RenderSystem`)はキューブ用。描画リストが空だと状態を設定せず戻るので、スキン描画は自分で RS/深度ステートを設定している(`SkinnedModel::Draw`)。
- エフェクトの共通パターン: `AuraEffect` / `BarrierEffect` と同様に、専用PS + `vertexShader.cso` + 深度テストON・書き込みOFF。パラメータは `MATERIAL` の空きフィールド(Specular/Emission/Shininess/RimPower/Dummy)に載せる。
- `AuraEffect` はポスト合成後に描画、`BarrierEffect` は `Manager::Draw` 内(`FireEffect::Draw` の後)。
- 砂・海のシェーダーと `beach.cpp` は定数を一致させる必要あり(`SHORE_Z=12`, `SEA_SLOPE=0.16`, `WATER_Y=-0.985`)。
- スキンモデル: 右手系→左手系は Z 反転で変換(位置・法線・接線、クォータニオン(-x,-y,z,w)、逆バインド行列、三角形の巻き順入れ替え)。ボーン行列 = invBind · global · inverse(meshNodeGlobal)、転置して送る。アニメは別GLBからノード名で結合。
- タイトル/クリア/ゲームオーバーは Player を Update しないので `Player::UpdateVisualOnly()` でアニメを進める。

## 7. .cso の扱い(要判断)

- 追跡済み: `foliage_ps.cso`, `grass_vs.cso`, `outline_instanced_vs.cso`, `outline_vs.cso`, `aura_ring_ps.cso` など(ビルドのたびに差分が出る)。
- 未追跡: `barrier_ps.cso`, `sea_ps.cso`, `sea_vs.cso`, `skinned_vs.cso`, `skinned_ghost_ps.cso`。
- 意図的に毎回コミットから外している。方針(全て追跡する / `.gitignore` する)はユーザーに確認してから決める。

## 8. 参照

- プロジェクトルール: ルートの `CLAUDE.md`
- Claude 側のメモ: `C:\Users\HARU17\.claude\projects\C--Users-HARU17-Desktop-GM31-DX11-Original\memory\` (`title-beach-sea.md`, `skinned-player.md` ほか。`skinned-player.md` は「素材未選定」と書かれていて古い。実際は Barbarian 導入済み)
- 素材ライセンス: `Assets/CREDITS.md`, `Assets/model/character/LICENSE_KayKit.txt`
- キャラ素材: KayKit Adventurers / Rig_Medium (CC0)
