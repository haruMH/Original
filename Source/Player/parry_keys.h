#pragma once
#include "pose_params.h"

// =================================================================
// パリィのキーフレーム
// =================================================================
// キー(コマとポーズ)を順に通る、なめらかな動きを作る。モデルには触らない。
// elapsed は弾いてからのコマ数。0 と最後は、ガードの構え。

using ParryKey = PoseParams::Parry::Key;

constexpr int TRACK_LAST_KEY = 600;     // パリィ以外でキーを置ける最後のコマ
constexpr int PARRY_LAST_KEY = 100;     // キーを置ける最後のコマ
constexpr int PARRY_LONGEST  = 115;     // 構えに戻り終わるまでの長さの上限

ParryKey GuardAsKey(const PoseParams::Guard& guard);

float ParryKeyEnd(const PoseParams& p, int key);        // このキーの形で止まり終わるコマ
int   ParryFrames(const PoseParams& p);                 // 構えに戻り終わるまでの長さ
float ParryHeld(const PoseParams& p, float elapsed);    // 杖を左手だけで持つ割合。最初のキーで1になり、最後のキーから0へ戻る

ParryKey SampleParry(const PoseParams& p, float elapsed);                       // このコマのポーズ。staffRot は入らない
// このコマの杖の向き(体が基準)。構えの向きは手の位置で決まるので、始まりと終わりを受け取る
DirectX::XMVECTOR XM_CALLCONV SampleParryStaff(DirectX::FXMVECTOR start, DirectX::FXMVECTOR end, const PoseParams& p, float elapsed);
DirectX::XMFLOAT3 XM_CALLCONV ToRollPitchYaw(DirectX::FXMVECTOR rotation);      // XMQuaternionRotationRollPitchYaw の角度に戻す

// --- 編集 ---
int  FindParryKey(const PoseParams& p, float elapsed);      // このコマのキー(止まっている間も含む)。無ければ -1
int  InsertParryKey(PoseParams& p, const ParryKey& key);    // コマの順に入れて番号を返す。同じコマのキーは置き換える。いっぱいなら -1
bool RemoveParryKey(PoseParams& p, int key);                // 最後の1個は消せない
void TidyParryArm(PoseParams& p, bool right);             // 近すぎるキーをまとめ、片腕の動きをなめらかにする。肘は自然な向きにする
void MoveParryKey(PoseParams& p, int key, int frame);       // 前後のキーは追い越さない

// =================================================================
// パリィ以外の動きのキー
// =================================================================
enum class TrackKind {
    Loop,       // 待機・走り: 0〜length を繰り返す
    Hold,       // ガードなど: 0コマ目はずれ無しで始まり、最後のキーの形を保つ
    Once,       // 着地など: ずれ無しで始まり、length コマ目でずれ無しに戻る
};
TrackKind KindOf(int track);

ParryKey SampleTrack(const PoseParams::Track& track, TrackKind kind, float length, float time);     // このコマの、元の動きからのずれ
int  FindTrackKey(const PoseParams::Track& track, TrackKind kind, float length, float time);        // time に一番近いキー。離れていれば -1
int  InsertTrackKey(PoseParams::Track& track, const ParryKey& key);                                 // いっぱいなら -1
bool RemoveTrackKey(PoseParams::Track& track, int key);
void MoveTrackKey(PoseParams::Track& track, int key, int frame, int first, int last);               // 前後のキーは追い越さない
void TidyTrackArm(PoseParams::Track& track, TrackKind kind, float length, bool right);
