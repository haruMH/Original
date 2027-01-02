#include "pose_params.h"
#include "parry_keys.h"
#include "../../external/nlohmann/json.hpp"
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <type_traits>

using Json = nlohmann::ordered_json;

static_assert(std::is_standard_layout<PoseParams>::value, "offsetof を使うため");
static_assert(sizeof(PoseParams) % sizeof(float) == 0, "float だけで作る");

namespace {
    using U = PoseUnit;
    #define FIELD(group, key, label, unit, lo, hi, help) { #group, #key, label, unit, offsetof(PoseParams, group.key), lo, hi, help }
    #define HAND(group, key, label)  FIELD(group, key, label, U::Hand, -4.0f, 4.0f, "胸の中心から見た位置。1 = 肩幅(約23cm)")
    #define ELBOW(group, key, label) FIELD(group, key, label, U::Hand, -4.0f, 4.0f, "肘を張り出す向き。長さは影響しない")
    #define ROT(group, key, label)   FIELD(group, key, label, U::Rotation, -3.2f, 3.2f, "")
    #define STAFF(group, pos, rot, posLabel, rotLabel) \
        FIELD(group, pos, posLabel, U::Offset, -1.5f, 1.5f, "杖だけを手からずらす量。手は動かない"), \
        FIELD(group, rot, rotLabel, U::Rotation, -3.2f, 3.2f, "右手の握りを中心に、杖だけを回す")
    #define WAIST(group) \
        FIELD(group, hipsSide,  "腰の左右", U::Meters, -0.5f, 0.5f, "右が正。足はその場に残る"), \
        FIELD(group, hipsFront, "腰の前後", U::Meters, -0.5f, 0.5f, "前が正。足はその場に残る"), \
        FIELD(group, hipsRot,   "腰の回転", U::Rotation, -3.2f, 3.2f, "上半身も一緒に回る。足はその場に残る"), \
        FIELD(group, lFoot,     "左の足首", U::Rotation, -3.2f, 3.2f, "元の動きに足す量"), \
        FIELD(group, rFoot,     "右の足首", U::Rotation, -3.2f, 3.2f, "元の動きに足す量")
    #define WEIGHT(group, key, label) FIELD(group, key, label, U::Ratio, 0.0f, 1.0f, "元のアニメの動きをどれだけ使うか。0 = 使わない")

    const std::vector<PoseField> FIELDS = {
        // 待機
        HAND (idle, rHand,  "右手の位置"),
        ELBOW(idle, rPole,  "右肘の向き"),
        ROT  (idle, rWrist, "右手首"),
        ROT  (idle, lArm,   "左腕"),
        FIELD(idle, lUpLeg, "左の太もも", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量"),
        FIELD(idle, lLeg,   "左の膝", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量"),
        FIELD(idle, rUpLeg, "右の太もも", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量"),
        FIELD(idle, rLeg,   "右の膝", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量"),
        FIELD(idle, hips,   "腰の高さ", U::Meters, -0.6f, 0.3f, "元のアニメの動きに足す量"),
        WAIST(idle),
        STAFF(idle, staffPos, staffRot, "杖の位置", "杖の回転"),

        // 走り
        HAND (run, rHand, "右手の位置"),
        HAND (run, lHand, "左手の位置"),
        ELBOW(run, rPole, "右肘の向き"),
        ELBOW(run, lPole, "左肘の向き"),
        FIELD(run, lean,      "上体の前傾",   U::Angle, -1.0f, 1.0f, "大きいほど前に倒れる"),
        FIELD(run, headPitch, "頭の上下",     U::Angle, -1.0f, 1.0f, "小さいほど顔を上げる"),
        FIELD(run, twist,     "上体のひねり", U::Angle, -0.8f, 0.8f, "足に合わせて左右にひねる量"),
        FIELD(run, hipYaw,    "腰のひねり",   U::Angle, -0.8f, 0.8f, "上体と逆向きにすると自然に見える"),
        FIELD(run, headYaw,   "頭のひねり",   U::Angle, -0.8f, 0.8f, "上体のひねりを打ち消して顔を正面に保つ"),
        FIELD(run, hipsLift,  "腰の高さ",     U::Meters, -0.3f, 0.3f, "大きすぎると足が浮く"),
        WAIST(run),
        FIELD(run, thighBack, "太ももを後ろへ", U::Angle, -1.0f, 1.0f, ""),
        FIELD(run, legAdduct, "脚を内側へ",   U::Angle, -0.5f, 0.5f, ""),
        FIELD(run, heelKick,  "かかとの跳ね上げ", U::Angle, 0.0f, 1.5f, "後ろ足の膝を曲げ足す量"),
        FIELD(run, handSway,  "手の左右の揺れ", U::Number, -0.5f, 0.5f, "1 = 肩幅"),
        FIELD(run, handBob,   "手の上下の弾み", U::Number, -0.5f, 0.5f, "1 = 肩幅"),
        FIELD(run, footSpread, "歩幅の基準",  U::Meters, 0.1f, 2.0f, "足の前後差がこの長さのとき、体の揺れが最大になる"),
        FIELD(run, staffTop,  "杖の持つ位置", U::Meters, 0.0f, 1.65f, "右手から杖の先端までの長さ"),
        STAFF(run, staffPos, staffRot, "杖の位置", "杖の回転"),
        WEIGHT(run, wHips,     "腰の効き"),
        WEIGHT(run, wSpine,    "背骨の効き"),
        WEIGHT(run, wHead,     "頭の効き"),
        WEIGHT(run, wShoulder, "肩の効き"),
        WEIGHT(run, wUpLeg,    "太ももの効き"),
        WEIGHT(run, wLeg,      "膝の効き"),

        // ジャンプ
        FIELD(jump, lUpLeg, "左の太もも", U::Phase, -2.0f, 2.0f, ""),
        FIELD(jump, lLeg,   "左の膝",     U::Phase, -2.0f, 2.0f, ""),
        FIELD(jump, rUpLeg, "右の太もも", U::Phase, -2.0f, 2.0f, ""),
        FIELD(jump, rLeg,   "右の膝",     U::Phase, -2.0f, 2.0f, ""),
        FIELD(jump, legOpen,  "脚の開き",     U::Angle, -0.5f, 0.5f, ""),
        WAIST(jump),
        FIELD(jump, handUp,   "上昇中の手",   U::Number, -1.0f, 1.0f, "手を上げる量。1 = 肩幅"),
        FIELD(jump, handDown, "下降中の手",   U::Number, -1.0f, 1.0f, "手を上げる量。1 = 肩幅"),
        FIELD(jump, speedRange, "切り替わる速さ", U::Number, 0.02f, 1.0f, "上下の速さがこの値[m/フレーム]で、上昇中・下降中の姿勢になりきる"),

        // 着地
        FIELD(land, frames, "長さ",       U::Frames, 1.0f, 60.0f, ""),
        FIELD(land, upLeg,  "太もも",     U::Angle, -2.0f, 2.0f, ""),
        FIELD(land, leg,    "膝",         U::Angle, -2.0f, 2.0f, ""),
        FIELD(land, hips,   "腰の沈み",   U::Meters, -0.6f, 0.3f, "小さいほど深く沈む"),
        WAIST(land),
        FIELD(land, hand,   "手の沈み",   U::Number, -1.0f, 1.0f, "1 = 肩幅"),

        // 両手の構え
        HAND (hold, rHand, "右手の位置"),
        HAND (hold, lHand, "左手の位置"),
        ELBOW(hold, rPole, "右肘の向き"),
        ELBOW(hold, lPole, "左肘の向き"),
        FIELD(hold, staffTop, "杖の持つ位置", U::Meters, 0.0f, 1.65f, "右手から杖の先端までの長さ"),
        STAFF(hold, staffPos, staffRot, "杖の位置", "杖の回転"),
        WEIGHT(hold, wHips,     "腰の効き"),
        WEIGHT(hold, wSpine,    "背骨の効き"),
        WEIGHT(hold, wHead,     "頭の効き"),
        WEIGHT(hold, wShoulder, "肩の効き"),
        WEIGHT(hold, wUpLeg,    "太ももの効き"),
        WEIGHT(hold, wLeg,      "膝の効き"),
        FIELD(hold, legCut, "脚を弱める", U::Ratio, 0.0f, 1.0f, "空中・ガード・詠唱で、脚の元のアニメを弱める割合"),

        // ガード・パリィ
        HAND (guard, rHand,  "右手の位置"),
        HAND (guard, lHand,  "左手の位置"),
        ELBOW(guard, rPole,  "右肘の向き"),
        ELBOW(guard, lPole,  "左肘の向き"),
        ROT  (guard, spine,  "背骨(下)"),
        ROT  (guard, spine1, "背骨(中)"),
        ROT  (guard, head,   "頭"),
        ROT  (guard, lUpLeg, "左の太もも"),
        ROT  (guard, lLeg,   "左の膝"),
        ROT  (guard, rUpLeg, "右の太もも"),
        ROT  (guard, rLeg,   "右の膝"),
        FIELD(guard, hips,   "腰の高さ", U::Meters, -0.6f, 0.3f, ""),
        WAIST(guard),
        STAFF(guard, staffPos, staffRot, "杖の位置", "杖の回転"),

        FIELD(parry, back, "構えに戻る長さ", U::Frames, 1.0f, 100.0f, "最後のキーから、構えに戻るまでの長さ"),

        // 詠唱
        HAND (cast, rHand,  "右手の位置"),
        HAND (cast, lHand,  "左手の位置"),
        ELBOW(cast, rPole,  "右肘の向き"),
        ELBOW(cast, lPole,  "左肘の向き"),
        ROT  (cast, spine,  "背骨(下)"),
        ROT  (cast, spine1, "背骨(中)"),
        ROT  (cast, head,   "頭"),
        ROT  (cast, lUpLeg, "左の太もも"),
        ROT  (cast, lLeg,   "左の膝"),
        ROT  (cast, rUpLeg, "右の太もも"),
        ROT  (cast, rLeg,   "右の膝"),
        FIELD(cast, hips,       "腰の高さ",       U::Meters, -0.6f, 0.3f, ""),
        WAIST(cast),
        STAFF(cast, staffPos, staffRot, "杖の位置", "杖の回転"),
        FIELD(cast, swayRate,   "左右の揺れの速さ", U::Number, 0.0f, 30.0f, ""),
        FIELD(cast, bobRate,    "上下の揺れの速さ", U::Number, 0.0f, 30.0f, ""),
        FIELD(cast, spineSway,  "背骨(下)の左右", U::Angle, -0.5f, 0.5f, ""),
        FIELD(cast, spine1Sway, "背骨(中)の左右", U::Angle, -0.5f, 0.5f, ""),
        FIELD(cast, spineBob,   "背骨の前後",     U::Angle, -0.5f, 0.5f, ""),
        FIELD(cast, headSway,   "頭の左右",       U::Angle, -0.5f, 0.5f, ""),
        FIELD(cast, hipsBob,    "腰の上下",       U::Meters, -0.2f, 0.2f, ""),
        FIELD(cast, rHandSway,  "右手の左右",     U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, rHandBob,   "右手の上下",     U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, lHandSway,  "左手の左右",     U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, lHandBob,   "左手の上下",     U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, beatFrames, "成功時の長さ",   U::Frames, 1.0f, 60.0f, "リズムに成功したときの反応"),
        FIELD(cast, beatTwist,  "成功時のひねり", U::Angle, -1.0f, 1.0f, ""),
        FIELD(cast, beatHips,   "成功時の腰",     U::Meters, -0.3f, 0.3f, ""),
        FIELD(cast, beatHandX,  "成功時の手の左右", U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, beatHandY,  "成功時の手の上下", U::Number, -1.0f, 1.0f, "1 = 肩幅"),
        FIELD(cast, beatLeft,   "左手の割合",     U::Number, -2.0f, 2.0f, "成功時の動き。1 = 右手と同じ"),

        // 詠唱の締め
        FIELD(finish, frames, "長さ", U::Frames, 1.0f, 120.0f, "見た目だけの長さ。魔法が出る瞬間は変わらない"),
        FIELD(finish, rHand,  "右手の突き出し", U::Hand, -4.0f, 4.0f, "詠唱の構えから動かす量。1 = 肩幅"),
        FIELD(finish, lHand,  "左手の突き出し", U::Hand, -4.0f, 4.0f, "詠唱の構えから動かす量。1 = 肩幅"),
        ROT  (finish, spine,  "背骨(下)"),
        ROT  (finish, spine1, "背骨(中)"),
        ROT  (finish, head,   "頭"),
        ROT  (finish, lUpLeg, "左の太もも"),
        ROT  (finish, lLeg,   "左の膝"),
        ROT  (finish, rUpLeg, "右の太もも"),
        ROT  (finish, rLeg,   "右の膝"),
        FIELD(finish, hips,   "腰の高さ", U::Meters, -0.6f, 0.3f, ""),
        WAIST(finish),

        // 掴み・投げ
        HAND (throwing, rHandUp,    "上げた右手"),
        HAND (throwing, rHandFront, "振った右手"),
        ELBOW(throwing, rPoleUp,    "上げた右肘"),
        ELBOW(throwing, rPoleFront, "振った右肘"),
        FIELD(throwing, staffPitchUp,    "上げた杖の傾き", U::Angle, -3.2f, 3.2f, "大きいほど先端が前"),
        FIELD(throwing, staffPitchFront, "振った杖の傾き", U::Angle, -3.2f, 3.2f, "大きいほど先端が前"),
        STAFF(throwing, staffPosUp,    staffRotUp,    "上げた杖の位置", "上げた杖の回転"),
        STAFF(throwing, staffPosFront, staffRotFront, "振った杖の位置", "振った杖の回転"),
        FIELD(throwing, leanUp,     "上げた前傾",   U::Angle, -1.5f, 1.5f, ""),
        FIELD(throwing, leanFront,  "振った前傾",   U::Angle, -1.5f, 1.5f, ""),
        FIELD(throwing, twistUp,    "上げたひねり", U::Angle, -1.5f, 1.5f, ""),
        FIELD(throwing, twistFront, "振ったひねり", U::Angle, -1.5f, 1.5f, ""),
        FIELD(throwing, headFollow, "頭のひねり",   U::Number, -2.0f, 2.0f, "上体のひねりに対する割合。-1 で顔が正面のまま"),
        ROT  (throwing, lArm,       "左腕"),
        FIELD(throwing, lUpLeg, "左の太もも", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量。歩きながらのときは効かない"),
        FIELD(throwing, lLeg,   "左の膝", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量。歩きながらのときは効かない"),
        FIELD(throwing, rUpLeg, "右の太もも", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量。歩きながらのときは効かない"),
        FIELD(throwing, rLeg,   "右の膝", U::Rotation, -3.2f, 3.2f, "元のアニメの動きに足す量。歩きながらのときは効かない"),
        FIELD(throwing, hips,   "腰の高さ", U::Meters, -0.6f, 0.3f, "元のアニメの動きに足す量。歩きながらのときは効かない"),
        WAIST(throwing),
        FIELD(throwing, swingFrames, "振る時間",    U::Frames, 1.0f, 60.0f, "見た目だけの長さ。実際に投げる瞬間は変わらない"),
        FIELD(throwing, frames,      "全体の長さ",  U::Frames, 1.0f, 180.0f, "見た目だけの長さ。実際に投げる瞬間は変わらない"),

        // クリップ
        FIELD(clip, runSpeed,  "走りの速さ",     U::Number, 0.1f, 4.0f, "アニメの再生速度。移動の速さは変わらない。合わないと足が滑って見える"),
        FIELD(clip, dashSpeed, "ダッシュの速さ", U::Number, 0.1f, 4.0f, "アニメの再生速度。移動の速さは変わらない"),
        FIELD(clip, slowSpeed, "動き始めの速さ", U::Number, 0.1f, 4.0f, "動き始めと止まりかけの再生速度"),
        FIELD(clip, fullMove,  "通常になる移動", U::Number, 0.01f, 1.0f, "この移動の速さ[m/フレーム]で、走りの速さになりきる"),
        FIELD(clip, airSpeed,  "空中の走り",     U::Number, 0.0f, 4.0f, "ジャンプ用のアニメが無いモデルだけで使う"),
        FIELD(clip, fadeMove,  "つなぎ: 移動",   U::Seconds, 0.0f, 1.0f, "立ちと走りの切り替え"),
        FIELD(clip, fadeJump,  "つなぎ: ジャンプ", U::Seconds, 0.0f, 1.0f, ""),
        FIELD(clip, fadeGuard, "つなぎ: ガード", U::Seconds, 0.0f, 1.0f, ""),
        FIELD(clip, fadeCast,  "つなぎ: 詠唱",   U::Seconds, 0.0f, 1.0f, ""),
        FIELD(clip, fadeOther, "つなぎ: その他", U::Seconds, 0.0f, 1.0f, ""),

        // 動きのなめらかさ
        #define EASE(key, label, help) FIELD(ease, key, label, U::Ratio, 0.01f, 1.0f, help)
        EASE(action,   "掴み・構え・詠唱", "1フレームで目標へ近づく割合。大きいほどきびきび動く"),
        EASE(air,      "空中・着地",       "大きいほどきびきび動く"),
        EASE(move,     "待機・走り",       "大きいほどきびきび動く"),
        EASE(grip,     "待機の握り",       "大きいほど早く握る"),
        EASE(throwArm, "投げの右腕",       "大きいほど早く上がる"),
        EASE(armSwing, "足への追従",       "走りで、体の揺れが足に付いてくる速さ"),
        EASE(carry,    "走りへの持ち替え", ""),
        EASE(tilt,     "体を起こす",       "止まったときに体の傾きが戻る速さ"),
        EASE(idleYaw,  "待機の向き",       "待機で体の向きを直す速さ"),
        FIELD(ease, toGuard, "ガードの構え",   U::Seconds, 0.01f, 1.0f, "構えるまでの時間"),
        FIELD(ease, toCast,  "詠唱の構え",     U::Seconds, 0.01f, 1.0f, "構えるまでの時間"),
        FIELD(ease, toHold,  "両手持ち",       U::Seconds, 0.01f, 1.0f, "待機から両手で持つまでの時間"),
        FIELD(ease, toIdle,  "待機に戻る",     U::Seconds, 0.01f, 1.0f, ""),
        #undef EASE
    };

    // パリィのキー1個の項目。offset は Key の先頭から
    #define KEY(key, label, unit, lo, hi, help) { "key", #key, label, unit, offsetof(ParryKey, key), lo, hi, help }
    #define KEY_HAND(key, label)  KEY(key, label, U::Hand, -4.0f, 4.0f, "胸の中心から見た位置。1 = 肩幅(約23cm)")
    #define KEY_ELBOW(key, label) KEY(key, label, U::Hand, -4.0f, 4.0f, "肘を張り出す向き。長さは影響しない")
    #define KEY_ROT(key, label)   KEY(key, label, U::Rotation, -3.2f, 3.2f, "")
    const PoseField KEY_FIELDS[] = {
        KEY(hold, "止める長さ", U::Frames, 0.0f, 60.0f, "この形のまま止まっている長さ"),
        KEY_HAND (rHand,  "右手の位置"),
        KEY_HAND (lHand,  "左手の位置"),
        KEY_ELBOW(rPole,  "右肘の向き"),
        KEY_ELBOW(lPole,  "左肘の向き"),
        KEY(staffRot, "杖の回転",     U::Rotation, -3.2f, 3.2f, "杖の向き。0 = 縦。左手を中心に回る"),
        KEY(staffPos, "杖の位置",     U::Offset, -1.5f, 1.5f, "杖を左手からずらす量"),
        KEY(staffTop, "杖の持つ位置", U::Meters, 0.0f, 1.65f, "左手から杖の先端までの長さ"),
        KEY_ROT  (spine,  "背骨(下)"),
        KEY_ROT  (spine1, "背骨(中)"),
        KEY_ROT  (head,   "頭"),
        KEY(hips,      "腰の高さ", U::Meters, -0.6f, 0.3f, ""),
        KEY(hipsSide,  "腰の左右", U::Meters, -0.5f, 0.5f, "右が正。足はその場に残る"),
        KEY(hipsFront, "腰の前後", U::Meters, -0.5f, 0.5f, "前が正。足はその場に残る"),
        KEY_ROT  (hipsRot, "腰の回転"),
        KEY_ROT  (lUpLeg, "左の太もも"),
        KEY_ROT  (lLeg,   "左の膝"),
        KEY_ROT  (rUpLeg, "右の太もも"),
        KEY_ROT  (rLeg,   "右の膝"),
        KEY_ROT  (lFoot,  "左の足首"),
        KEY_ROT  (rFoot,  "右の足首"),
    };
    // パリィ以外のキーだけの項目
    const PoseField TRACK_FIELDS[] = {
        KEY_ROT  (lArm,   "左腕"),
        KEY_ROT  (rWrist, "右手首"),
    };
    struct TrackName { const char* key; const char* label; };
    const TrackName TRACKS[TRACK_COUNT + 1] = {
        { "idle", "待機" }, { "run", "走り" }, { "dash", "ダッシュ" }, { "jump", "ジャンプ" }, { "land", "着地" }, { "guard", "ガード" },
        { "cast", "詠唱" }, { "finish", "締め" }, { "grab", "掴み" }, { "throw", "投げ" }, { "parry", "パリィ" },
    };
    static_assert(sizeof(PoseParams::tracks) / sizeof(PoseParams::Track) == TRACK_COUNT, "tracks の数を PoseTrack に合わせる");

    struct GroupLabel { const char* key; const char* label; };
    const GroupLabel GROUPS[] = {
        { "idle", "待機の構え" }, { "run", "走りの構え" }, { "jump", "ジャンプ" }, { "land", "着地" },
        { "hold", "両手の構え(ジャンプ・着地)" }, { "guard", "ガードの構え" }, { "parry", "パリィ" }, { "key", "キー" }, { "cast", "詠唱" }, { "finish", "詠唱の締め" },
        { "throwing", "掴み・投げ" }, { "clip", "アニメの再生速度とつなぎ" }, { "ease", "動きのなめらかさ" },
    };

    // 0.08f を 0.07999999821 と書かないよう、同じ値に戻る一番短い表記にする
    double Shortest(float v)
    {
        char buf[32];
        const std::to_chars_result r = std::to_chars(buf, buf + sizeof(buf) - 1, v);
        *r.ptr = '\0';
        return strtod(buf, nullptr);
    }

    void SetError(std::string* error, const std::string& text) { if (error) *error = text; }

    void Write(Json& object, const PoseField& f, const PoseParams& params)
    {
        const float* v = f.Get(params);
        if (f.Count() == 1) object[f.key] = Shortest(v[0]);
        else                object[f.key] = { Shortest(v[0]), Shortest(v[1]), Shortest(v[2]) };
    }

    // 書かれていない項目は、元の値のまま残す
    bool Read(const Json& object, const PoseField& f, const std::string& group, PoseParams& params, std::string* error)
    {
        const auto value = object.find(f.key);
        if (value == object.end()) return true;
        const std::string name = group + "." + f.key;
        const int n = f.Count();
        if (n == 3 && (!value->is_array() || value->size() != 3)) { SetError(error, name + ": 数値を3つ並べてください"); return false; }
        float* dst = f.Get(params);
        for (int i = 0; i < n; ++i) {
            const Json& v = (n == 3) ? (*value)[i] : *value;
            if (!v.is_number()) { SetError(error, name + ": 数値ではありません"); return false; }
            const float x = v.get<float>();
            if (!(x >= f.min - 1e-4f && x <= f.max + 1e-4f)) { SetError(error, name + ": 範囲外の値です"); return false; }
            dst[i] = x;
        }
        return true;
    }

    // "parry": { "keys": [ { "frame": 13, ... }, ... ] }。無ければ初期のキーのまま
    bool ReadKeys(const Json& root, PoseParams& params, std::string* error)
    {
        const auto group = root.find("parry");
        if (group == root.end() || !group->contains("keys")) return true;
        const Json& keys = (*group)["keys"];
        if (!keys.is_array() || keys.empty() || (int)keys.size() > PoseParams::Parry::MAX_KEYS) { SetError(error, "parry.keys: キーを1個から16個まで並べてください"); return false; }
        for (ParryKey& k : params.parry.keys) k = ParryKey();
        params.parry.count = (float)keys.size();
        for (int i = 0; i < (int)keys.size(); ++i) {
            const std::string name = "parry.keys[" + std::to_string(i) + "]";
            if (!keys[i].is_object() || !keys[i].contains("frame") || !keys[i]["frame"].is_number()) { SetError(error, name + ": frame がありません"); return false; }
            ParryKey& k = params.parry.keys[i];
            k = GuardAsKey(params.guard);
            k.frame = roundf(keys[i]["frame"].get<float>());
            if (k.frame < 1.0f || k.frame > (float)PARRY_LAST_KEY || (i > 0 && k.frame <= params.parry.keys[i - 1].frame)) { SetError(error, name + ": frame はコマの順に、1から100までで書いてください"); return false; }
            for (const PoseField& f : ParryKeyFields(i)) if (!Read(keys[i], f, name, params, error)) return false;
        }
        return true;
    }

    // "keys": { "run": [ { "frame": 4, ... } ] }。0 の項目は省いてある
    bool ReadTracks(const Json& root, PoseParams& params, std::string* error)
    {
        const auto all = root.find("keys");
        if (all == root.end()) return true;
        if (!all->is_object()) { SetError(error, "keys: { } で囲んでください"); return false; }
        for (int t = 0; t < TRACK_COUNT; ++t) {
            const auto keys = all->find(TRACKS[t].key);
            if (keys == all->end()) continue;
            const std::string group = std::string("keys.") + TRACKS[t].key;
            if (!keys->is_array() || (int)keys->size() > PoseParams::Parry::MAX_KEYS) { SetError(error, group + ": キーを16個まで並べてください"); return false; }
            PoseParams::Track& track = params.tracks[t];
            track.count = (float)keys->size();
            for (int i = 0; i < (int)keys->size(); ++i) {
                const Json& from = (*keys)[i];
                const std::string name = group + "[" + std::to_string(i) + "]";
                if (!from.is_object() || !from.contains("frame") || !from["frame"].is_number()) { SetError(error, name + ": frame がありません"); return false; }
                const float frame = roundf(from["frame"].get<float>());
                if (!(frame >= 0.0f && frame <= (float)TRACK_LAST_KEY) || (i > 0 && frame <= track.keys[i - 1].frame)) { SetError(error, name + ": frame はコマの順に書いてください"); return false; }
                track.keys[i].frame = frame;
                for (const PoseField& f : TrackKeyFields(t, i)) if (!Read(from, f, name, params, error)) return false;
            }
        }
        return true;
    }
}

const char* TrackLabel(int track) { return track >= 0 ? TRACKS[track].label : ""; }

const std::vector<PoseField>& TrackKeyFields(int track, int key)
{
    if (track == TRACK_PARRY) return ParryKeyFields(key);
    static const std::vector<std::vector<PoseField>> fields = [] {
        std::vector<std::vector<PoseField>> all(TRACK_COUNT * PoseParams::Parry::MAX_KEYS);
        for (int i = 0; i < (int)all.size(); ++i) {
            const size_t offset = offsetof(PoseParams, tracks) + sizeof(PoseParams::Track) * (i / PoseParams::Parry::MAX_KEYS) + sizeof(ParryKey) * (i % PoseParams::Parry::MAX_KEYS);
            const auto add = [&](PoseField f) { f.offset += offset; all[i].push_back(f); };
            for (const PoseField& f : KEY_FIELDS) if (strcmp(f.key, "staffTop") != 0) add(f);
            for (const PoseField& f : TRACK_FIELDS) add(f);
        }
        return all;
    }();
    return fields[track * PoseParams::Parry::MAX_KEYS + key];
}

const std::vector<PoseField>& ParryKeyFields(int key)
{
    static const std::vector<std::vector<PoseField>> fields = [] {
        std::vector<std::vector<PoseField>> all(PoseParams::Parry::MAX_KEYS);
        for (int i = 0; i < (int)all.size(); ++i) for (PoseField f : KEY_FIELDS) {
            f.offset += offsetof(PoseParams, parry) + offsetof(PoseParams::Parry, keys) + sizeof(ParryKey) * i;
            all[i].push_back(f);
        }
        return all;
    }();
    return fields[key];
}

const std::vector<PoseField>& PoseFields() { return FIELDS; }

const char* PoseGroupLabel(const char* group)
{
    for (const GroupLabel& g : GROUPS) if (strcmp(g.key, group) == 0) return g.label;
    return group;
}

std::string PoseToJson(const PoseParams& params)
{
    Json root = Json::object();
    for (const PoseField& f : FIELDS) {
        if (!root.contains(f.group)) root[f.group] = Json::object();
        Write(root[f.group], f, params);
    }
    Json keys = Json::array();
    for (int i = 0; i < (int)params.parry.count; ++i) {
        Json k = Json::object();
        k["frame"] = (int)params.parry.keys[i].frame;
        for (const PoseField& f : ParryKeyFields(i)) Write(k, f, params);
        keys.push_back(k);
    }
    root["parry"]["keys"] = keys;
    for (int t = 0; t < TRACK_COUNT; ++t) for (int i = 0; i < (int)params.tracks[t].count; ++i) {
        Json k = Json::object();
        k["frame"] = (int)params.tracks[t].keys[i].frame;
        for (const PoseField& f : TrackKeyFields(t, i)) {
            const float* v = f.Get(params);
            if (v[0] != 0.0f || (f.Count() == 3 && (v[1] != 0.0f || v[2] != 0.0f))) Write(k, f, params);
        }
        root["keys"][TRACKS[t].key].push_back(k);
    }
    return root.dump(2);
}

bool ParsePose(const std::string& text, PoseParams& out, std::string* error)
{
    const Json root = Json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) { SetError(error, "JSON の書き方が正しくありません"); return false; }

    PoseParams result;
    for (const PoseField& f : FIELDS) {
        const auto group = root.find(f.group);
        if (group == root.end()) continue;
        if (!group->is_object()) { SetError(error, std::string(f.group) + ": { } で囲んでください"); return false; }
        if (!Read(*group, f, f.group, result, error)) return false;
    }
    if (!ReadKeys(root, result, error) || !ReadTracks(root, result, error)) return false;
    out = result;
    return true;
}

bool LoadPose(const std::string& path, PoseParams& out, std::string* error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) { SetError(error, "開けません"); return false; }
    std::stringstream ss;
    ss << in.rdbuf();
    return ParsePose(ss.str(), out, error);
}

bool SavePose(const std::string& path, const PoseParams& params, std::string* error)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << PoseToJson(params) << "\n";
    file.close();
    if (!file) { SetError(error, "書き込めません"); return false; }
    return true;
}
