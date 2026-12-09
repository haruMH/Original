# 引継ぎメモ (Claude Code ⇄ Antigravity 共有)

- ブランチ: `feature/skinned-player`（`dev` 未マージ / 未push）
- 最新コードコミット: `fe79c24`（更新日: 2026-12-09）
- 共通ルール: `.agents/AGENTS.md` / `CLAUDE.md`（リファクタ計画: `.agents/REFACTORING_PLAN.md`）

## 1. 直近の実装済み内容（新しい順）
- `fe79c24` 新魔女モデル(`majo_anime01.glb`)＋専用トゥーンPS(`player_ps.hlsl`)、深度ラプラシアン背景輪郭線(`postEffect_ps.hlsl`)、近距離肩越しカメラ・ジャンプY追従補正、回転中即時エイム投げ・詠唱投擲速度上限、ロード先読み最適化、`.agents/AGENTS.md` 分割軽量化
- `a011b32` / `6a540a0` 魔法詠唱・ガード・パリィモーション、バリアFPS固定、SpatialGrid/詠唱被弾バグ修正
- `062714f` / `7319071` / `af2fc72` 詠唱リズム(`casting_system.*`)、杖アタッチ・2ボーン腕IK、プロシージャルジャンプ/走行アニメ
- `04e4c8b` 並列プリロード対応 `LoadingScene`（Texture / Audio / OBJ）
- `f98bcf5` 街NPC配置（KayKit 6種 `skinned_prop.*`）、敵3軸クォータニオン回転

## 2. 未コミット（意図的な除外ファイル）
- `*.cso`（ビルド生成物）、`imgui.ini`、`Assets/model/character/witch_girl_mixamo.glb`（未使用の検証モデル）

## 3. 未完了・次の作業候補
1. 直近変更の実機確認（`majo_anime01` 見た目・背景輪郭線・近距離カメラ・即時投げの手触り）
2. `.cso` の Git 管理方針（追跡統一 or `.gitignore`）決定と未使用モデルの整理
3. `title` / `clear` / `gameover_scene` に残る旧未使用 `Build*` 関数の削除整理
4. ルートのログ類・旧Kenney素材のフォルダ整理（`CLAUDE.md` ファイル整理ステップ3）
5. `feature/skinned-player` → `dev` マージ・push（ユーザー指示待ち）

## 4. 技術・環境の重要注意点（ハマり防止）
- **文字コード**: C++(`.cpp`/`.h`)＝**UTF-8 BOM付 + CRLF** / シェーダー(`.hlsl`)＝**UTF-8 BOMなし + CRLF**（BOMがあると `X3000` エラー）。
- **シェーダー追加**: `Shaders/` に配置し、`GM31_0421.vcxproj`（出力先 `$(ProjectDir)%(Filename).cso`）と `.filters` の両方に登録。
- **HLSL周期計算**: `fmod` は負数で符号反転するため `x - r * floor(x / r)` を使用。
- **定数バッファ**: `b0` World / `b1` View / `b2` Proj / `b3` Material / `b4` Light+Fog / `b5` LightVP / `b6` Effect / `b7` PointLight / `b8` Bone。`beach.cpp` と `sand_ps`/`sea_ps` の定数は一致必須。
- **素材追加時**: CC0等の商用可素材のみ使用し、必ず `Assets/CREDITS.md` に追記。
