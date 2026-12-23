#include "pose_params.h"
#include "../../external/nlohmann/json.hpp"
#include <charconv>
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
        FIELD(run, thighBack, "太ももを後ろへ", U::Angle, -1.0f, 1.0f, ""),
        FIELD(run, legAdduct, "脚を内側へ",   U::Angle, -0.5f, 0.5f, ""),
        FIELD(run, heelKick,  "かかとの跳ね上げ", U::Angle, 0.0f, 1.5f, "後ろ足の膝を曲げ足す量"),
        FIELD(run, handSway,  "手の左右の揺れ", U::Number, -0.5f, 0.5f, "1 = 肩幅"),
        FIELD(run, handBob,   "手の上下の弾み", U::Number, -0.5f, 0.5f, "1 = 肩幅"),
        FIELD(run, footSpread, "歩幅の基準",  U::Meters, 0.1f, 2.0f, "足の前後差がこの長さのとき、体の揺れが最大になる"),
        FIELD(run, staffTop,  "杖の持つ位置", U::Meters, 0.0f, 1.65f, "右手から杖の先端までの長さ"),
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
        FIELD(jump, handUp,   "上昇中の手",   U::Number, -1.0f, 1.0f, "手を上げる量。1 = 肩幅"),
        FIELD(jump, handDown, "下降中の手",   U::Number, -1.0f, 1.0f, "手を上げる量。1 = 肩幅"),
        FIELD(jump, speedRange, "切り替わる速さ", U::Number, 0.02f, 1.0f, "上下の速さがこの値[m/フレーム]で、上昇中・下降中の姿勢になりきる"),

        // 着地
        FIELD(land, frames, "長さ",       U::Frames, 1.0f, 60.0f, ""),
        FIELD(land, upLeg,  "太もも",     U::Angle, -2.0f, 2.0f, ""),
        FIELD(land, leg,    "膝",         U::Angle, -2.0f, 2.0f, ""),
        FIELD(land, hips,   "腰の沈み",   U::Meters, -0.6f, 0.3f, "小さいほど深く沈む"),
        FIELD(land, hand,   "手の沈み",   U::Number, -1.0f, 1.0f, "1 = 肩幅"),

        // 両手の構え
        HAND (hold, rHand, "右手の位置"),
        HAND (hold, lHand, "左手の位置"),
        ELBOW(hold, rPole, "右肘の向き"),
        ELBOW(hold, lPole, "左肘の向き"),
        FIELD(hold, staffTop, "杖の持つ位置", U::Meters, 0.0f, 1.65f, "右手から杖の先端までの長さ"),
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
        FIELD(guard, parryFrames, "パリィの長さ",   U::Frames, 1.0f, 60.0f, ""),
        FIELD(guard, parryLean,   "パリィの前傾",   U::Angle, -1.5f, 1.5f, ""),
        FIELD(guard, parryTwist,  "パリィのひねり", U::Angle, -1.5f, 1.5f, ""),
        FIELD(guard, parryRHand,  "右手の突き出し", U::Hand, -4.0f, 4.0f, "パリィで構えから動かす量。1 = 肩幅"),
        FIELD(guard, parryLHand,  "左手の突き出し", U::Hand, -4.0f, 4.0f, "パリィで構えから動かす量。1 = 肩幅"),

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

        // 掴み・投げ
        HAND (throwing, rHandUp,    "上げた右手"),
        HAND (throwing, rHandFront, "振った右手"),
        ELBOW(throwing, rPoleUp,    "上げた右肘"),
        ELBOW(throwing, rPoleFront, "振った右肘"),
        FIELD(throwing, staffPitchUp,    "上げた杖の傾き", U::Angle, -3.2f, 3.2f, "大きいほど先端が前"),
        FIELD(throwing, staffPitchFront, "振った杖の傾き", U::Angle, -3.2f, 3.2f, "大きいほど先端が前"),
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

    struct GroupLabel { const char* key; const char* label; };
    const GroupLabel GROUPS[] = {
        { "idle", "待機の構え" }, { "run", "走りの構え" }, { "jump", "ジャンプ" }, { "land", "着地" },
        { "hold", "両手の構え(ジャンプ・着地)" }, { "guard", "ガード・パリィ" }, { "cast", "詠唱" }, { "finish", "詠唱の締め" },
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
        const float* v = f.Get(params);
        Json& slot = root[f.group][f.key];
        if (f.Count() == 1) slot = Shortest(v[0]);
        else                slot = { Shortest(v[0]), Shortest(v[1]), Shortest(v[2]) };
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
        const std::string name = std::string(f.group) + "." + f.key;
        if (!group->is_object()) { SetError(error, std::string(f.group) + ": { } で囲んでください"); return false; }
        const auto value = group->find(f.key);
        if (value == group->end()) continue;

        const int n = f.Count();
        if (n == 3 && (!value->is_array() || value->size() != 3)) { SetError(error, name + ": 数値を3つ並べてください"); return false; }
        float* dst = f.Get(result);
        for (int i = 0; i < n; ++i) {
            const Json& v = (n == 3) ? (*value)[i] : *value;
            if (!v.is_number()) { SetError(error, name + ": 数値ではありません"); return false; }
            const float x = v.get<float>();
            if (!(x >= f.min - 1e-4f && x <= f.max + 1e-4f)) { SetError(error, name + ": 範囲外の値です"); return false; }
            dst[i] = x;
        }
    }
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
