#pragma once
#include <DirectXMath.h>
#include <string>
#include <vector>

// =================================================================
// 姿勢の調整値と、その一覧表
// =================================================================
// 値を増やすときは、PoseParams に変数を足し、pose_params.cpp の一覧表に1行足す。
// 一覧表から、JSON の読み書きとエディタの編集欄の両方を作る。

// 姿勢の調整値。角度は[rad]。
// 手と肘は胸を基準にした値(原点=両肩の中点、X=右 Y=上 Z=前、単位=肩幅≒23cm)。
struct PoseParams {
    using V3 = DirectX::XMFLOAT3;

    // クリップの再生速度と、切り替えにかける秒数
    struct Clip {
        float runSpeed  = 1.30f;    // 通常移動(下げると足の滑りが目立つ)
        float dashSpeed = 1.75f;
        float slowSpeed = 0.65f;    // 動き始め・止まりかけ
        float fullMove  = 0.10f;    // この速さ[m/フレーム]で通常の再生速度になる
        float airSpeed  = 0.30f;    // ジャンプ用クリップが無いときに流す走り
        float fadeMove  = 0.30f;    // 立ち⇔走り
        float fadeOther = 0.22f;
        float fadeGuard = 0.10f;
        float fadeCast  = 0.12f;
        float fadeJump  = 0.12f;
    } clip;

    // 姿勢が目標へ近づく速さ(1フレームで詰める割合)と、杖の持ち替えにかける秒数
    struct Ease {
        float action   = 0.26f;     // 掴み・ガード・詠唱
        float air      = 0.22f;     // 空中・着地
        float move     = 0.10f;     // 待機・走り
        float grip     = 0.12f;     // 待機の握り
        float throwArm = 0.22f;     // 掴み・投げの右腕
        float armSwing = 0.35f;     // 足の動きへの追従
        float carry    = 0.18f;     // 両手の構え⇔走りの抱え持ち
        float tilt     = 0.15f;     // 止まったときに体を起こす
        float idleYaw  = 0.12f;     // 待機の向きの補正
        float toGuard  = 0.10f;     // ここから下は秒
        float toCast   = 0.12f;
        float toHold   = 0.20f;
        float toIdle   = 0.28f;
    } ease;

    // 待機: 立てた杖の柄を右手で握る
    struct Idle {
        V3 rHand { 1.30f, -1.00f, 0.85f };      // 腰の高さの斜め前
        V3 rPole { 0.10f, -1.00f, -0.60f };     // 肘の向き(真下・後ろ)
        V3 rWrist{ -0.72f, -0.02f, 0.53f };     // 手首の回転補正。拳の握りを鉛直にする
        V3 lArm  { 0.0f, 0.0f, -0.25f };
        V3 lUpLeg{ 0.0f, 0.0f, 0.0f };          // 脚はクリップの動きに足す
        V3 lLeg  { 0.0f, 0.0f, 0.0f };
        V3 rUpLeg{ 0.0f, 0.0f, 0.0f };
        V3 rLeg  { 0.0f, 0.0f, 0.0f };
        float hips = 0.0f;                      // [m]
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        // 杖だけを手からずらす量[m]と、握りを中心に回す角度。向きは体の右・上・前(どの構えでも同じ)
        V3 staffPos{ 0.0f, 0.0f, 0.0f };
        V3 staffRot{ 0.0f, 0.0f, 0.0f };
    } idle;

    // ジャンプ・着地などで杖を両手で斜めに抱える構え
    struct Hold {
        float wHips = 0.15f, wSpine = 0.15f, wHead = 0.20f;   // クリップの効き(0=直立のまま 1=クリップ通り)
        float wShoulder = 0.25f, wUpLeg = 0.78f, wLeg = 0.90f;
        float legCut = 0.80f;                   // 空中・ガード・詠唱で脚のクリップを弱める割合
        V3 rHand{ 1.30f, -0.20f, 1.15f };       // 胸の斜め右上
        V3 lHand{ -0.55f, -1.45f, 1.15f };      // 左腰の前(杖を約45°斜めに構える)
        V3 rPole{ 0.25f, -1.00f, -0.35f };
        V3 lPole{ -0.75f, -0.60f, -0.30f };
        float staffTop = 0.78f;                 // 右手から杖の先端(宝石)までの長さ[m]
        V3 staffPos{ 0.0f, 0.0f, 0.0f };
        V3 staffRot{ 0.0f, 0.0f, 0.0f };
    } hold;

    // 走り: 杖を右腰から左肩の上へ、体の前を斜めに横切らせて小走りする
    struct Run {
        float wHips = 0.20f, wSpine = 0.20f;    // クリップの効き。前傾は浅め
        float wHead = 0.10f;                    // 首と頭はほぼ固定して顔の横揺れを防ぐ
        float wShoulder = 0.30f, wUpLeg = 0.90f;
        float wLeg = 0.70f;                     // 膝(曲げすぎるとしゃがみ歩きに見える)
        float hipsLift  = 0.05f;                // 腰を持ち上げる量。大きすぎると足が浮く
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        float lean      = 0.08f;                // 背骨の前傾
        float headPitch = -0.24f;               // 前を見るように頭を起こす
        float footSpread = 0.65f;               // 体の揺れが最大になる両足の前後差[m]
        float twist     = 0.04f;                // 足に合わせた上体のひねり
        float hipYaw    = -0.03f;               // 腰は上体と逆へ
        float headYaw   = -0.05f;               // ひねりを打ち消して顔を正面に保つ
        float thighBack = 0.24f;                // 太ももを後ろへ回す(腰の前傾を抑えた分、脚が前に出るのを戻す)
        float legAdduct = 0.05f;                // 脚を内側へ寄せる
        float heelKick  = 0.45f;                // 後ろ足の踵を跳ね上げる膝の曲げ足し
        V3 rHand{ 1.00f, -1.30f, 0.50f };       // 右腰の少し前(杖の下側)
        V3 lHand{ -0.20f, -0.30f, 1.00f };      // 胸の左前(杖の上側)。肘が約80度曲がる距離
        V3 rPole{ 0.45f, -0.30f, -1.00f };      // 右肘は後ろへ引く
        V3 lPole{ -0.80f, -1.00f, -0.10f };     // 左肘は下・外
        float handSway = 0.03f;                 // 杖ごと左右に揺れる量(肩幅単位)
        float handBob  = 0.18f;                 // 上下の弾み
        float staffTop = 1.02f;                 // 右手から杖の先端までの長さ[m]
        V3 staffPos{ 0.0f, 0.0f, 0.0f };
        V3 staffRot{ 0.0f, 0.0f, 0.0f };
    } run;

    // ジャンプ: 脚の角度は x=上昇中 y=頂点 z=下降中
    struct Jump {
        float speedRange = 0.22f;               // この上下速度で上昇中・下降中の姿勢になりきる
        V3 lUpLeg{ -0.55f, -0.25f, -0.20f };
        V3 lLeg  { 0.85f, 0.50f, 0.20f };
        V3 rUpLeg{ 0.25f, -0.10f, -0.12f };
        V3 rLeg  { 0.45f, 0.35f, 0.18f };
        float legOpen  = 0.03f;                 // 脚を左右に開く
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        float handUp   = 0.18f;                 // 上昇中に手を上げる量
        float handDown = 0.10f;                 // 下降中
    } jump;

    // 着地の沈み込み
    struct Land {
        float frames = 14.0f;
        float upLeg = -0.35f, leg = 0.65f;
        float hips = -0.14f;                    // [m]
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        float hand = -0.14f;
    } land;

    // ガード(杖を体の前で斜め横に構えて魔力障壁を張る)とパリィ
    struct Guard {
        V3 spine { 0.14f, -0.22f, 0.0f };
        V3 spine1{ 0.06f, -0.10f, 0.0f };
        V3 head  { -0.14f, 0.28f, 0.0f };
        V3 lUpLeg{ -0.28f, 0.0f, 0.06f };
        V3 lLeg  { 0.42f, 0.0f, 0.0f };
        V3 rUpLeg{ 0.18f, 0.0f, -0.06f };
        V3 rLeg  { 0.32f, 0.0f, 0.0f };
        float hips = -0.09f;
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        V3 rHand{ 0.75f, 0.25f, 1.45f };
        V3 lHand{ -0.75f, -0.35f, 1.45f };
        V3 rPole{ 0.55f, -0.70f, -0.35f };
        V3 lPole{ -0.55f, -0.70f, -0.35f };
        V3 staffPos{ 0.0f, 0.0f, 0.0f };
        V3 staffRot{ 0.0f, 0.0f, 0.0f };
    } guard;

    // パリィの弾き返し。構えから始まり、キー(コマとポーズ)を順に通って、構えに戻る。計算は parry_keys
    struct Parry {
        static constexpr int MAX_KEYS = 16;
        struct Key {
            float frame = 1.0f;                 // 弾いてからのコマ数(整数)
            float hold  = 0.0f;                 // この形で止めておく長さ
            V3 rHand{}, lHand{}, rPole{}, lPole{};
            float staffTop = 1.42f;             // 弾く間は杖を左手だけで持つ。左手から杖の先端までの長さ[m]
            V3 staffPos{}, staffRot{};          // 左手からのずらしと、杖の向き(体に対して決める。0 = 縦)
            V3 spine{}, spine1{}, head{}, hipsRot{};
            float hips = 0.0f, hipsSide = 0.0f, hipsFront = 0.0f;
            V3 lUpLeg{}, lLeg{}, rUpLeg{}, rLeg{}, lFoot{}, rFoot{};
            V3 lArm{}, rWrist{};                // パリィ以外で使う。腕の角度で動く左腕(待機・掴み・投げ)と、右手首
        };
        Key   keys[MAX_KEYS];                   // コマの順。使わない分は Key() のまま
        float count = 0.0f;                     // 使っているキーの数。1 以上
        float back  = 28.0f;                    // 最後のキーから構えに戻るまでの長さ
        Parry();                                // 初期のキー(溜め・途中・振り切り)を入れる
    } parry;

    // 詠唱(杖を体の前でやや斜め上に両手で構えて集中)
    struct Cast {
        V3 spine { 0.08f, 0.0f, 0.0f };
        V3 spine1{ 0.04f, 0.0f, 0.0f };
        V3 head  { -0.08f, 0.0f, 0.0f };
        V3 lUpLeg{ -0.22f, 0.0f, 0.05f };
        V3 lLeg  { 0.36f, 0.0f, 0.0f };
        V3 rUpLeg{ 0.14f, 0.0f, -0.05f };
        V3 rLeg  { 0.28f, 0.0f, 0.0f };
        float hips = -0.07f;
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        V3 rHand{ 0.35f, 0.45f, 1.50f };
        V3 lHand{ -0.45f, -0.25f, 1.35f };
        V3 rPole{ 0.65f, -0.55f, -0.25f };
        V3 lPole{ -0.65f, -0.55f, -0.25f };
        float swayRate = 4.5f, bobRate = 9.0f;  // 左右・上下の揺れの速さ[rad/秒]
        float spineBob = 0.03f, spineSway = 0.08f, spine1Sway = 0.05f, headSway = -0.06f, hipsBob = 0.015f;
        float rHandSway = 0.08f, rHandBob = 0.06f, lHandSway = 0.05f, lHandBob = 0.04f;
        float beatFrames = 12.0f;               // 成功したときの反応
        float beatTwist = 0.12f, beatHips = 0.03f, beatHandX = 0.14f, beatHandY = 0.12f;
        float beatLeft  = 0.6f;                 // 左手の反応(右手に対する割合)
        V3 staffPos{ 0.0f, 0.0f, 0.0f };
        V3 staffRot{ 0.0f, 0.0f, 0.0f };
    } cast;

    // 詠唱の締め(突き出し)。z(左右の開き)以外は突き出しの勢いに合わせて出入りする
    struct Finish {
        float frames = 22.0f;
        V3 spine { 0.24f, 0.22f, 0.0f };
        V3 spine1{ 0.08f, 0.10f, 0.0f };
        V3 head  { -0.16f, -0.18f, 0.0f };
        V3 lUpLeg{ -0.42f, 0.0f, 0.05f };
        V3 lLeg  { 0.55f, 0.0f, 0.0f };
        V3 rUpLeg{ 0.26f, 0.0f, -0.05f };
        V3 rLeg  { 0.30f, 0.0f, 0.0f };
        float hips = -0.10f;
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        V3 rHand{ 0.0f, 0.15f, 0.85f };         // 詠唱の構えから手を突き出す量
        V3 lHand{ 0.0f, 0.05f, 0.70f };
    } finish;

    // 掴み(右手を頭上へ上げる)→ 投げ(前へ振り出す)。Up=上げたとき Front=振り出したとき
    struct Throw {
        float frames      = 44.0f;              // 振り出してから戻るまで
        float swingFrames = 8.0f;               // 振り出しにかける時間
        V3 rHandUp   { 1.10f, 1.35f, 0.25f };
        V3 rHandFront{ 0.55f, 0.15f, 1.90f };
        V3 rPoleUp   { 0.90f, -0.40f, -0.20f }; // 肘の向き(外・下)
        V3 rPoleFront{ 0.65f, -0.55f, -0.25f };
        V3 lArm      { 0.0f, 0.0f, -0.25f };
        V3 lUpLeg{ 0.0f, 0.0f, 0.0f };          // 脚はクリップの動きに足す(立ち止まっているときだけ)
        V3 lLeg  { 0.0f, 0.0f, 0.0f };
        V3 rUpLeg{ 0.0f, 0.0f, 0.0f };
        V3 rLeg  { 0.0f, 0.0f, 0.0f };
        float hips = 0.0f;                      // [m]
        float hipsSide = 0.0f, hipsFront = 0.0f;   // 腰の左右(右が正)・前後(前が正) [m]
        V3 hipsRot{ 0.0f, 0.0f, 0.0f }, lFoot{ 0.0f, 0.0f, 0.0f }, rFoot{ 0.0f, 0.0f, 0.0f };   // 腰と足首の回転
        float leanUp  = -0.06f, leanFront  = 0.14f;
        float twistUp = -0.18f, twistFront = 0.22f;
        float headFollow = -0.6f;               // 上体のひねりに対する頭の割合
        float staffPitchUp = -0.25f, staffPitchFront = 1.25f;   // 杖の傾き。正で先端が前
        V3 staffPosUp{ 0.0f, 0.0f, 0.0f };
        V3 staffRotUp{ 0.0f, 0.0f, 0.0f };
        V3 staffPosFront{ 0.0f, 0.0f, 0.0f };
        V3 staffRotFront{ 0.0f, 0.0f, 0.0f };
    } throwing;

    // パリィ以外の動きのキー。番号は PoseTrack
    struct Track {
        Parry::Key keys[Parry::MAX_KEYS];       // コマの順。使わない分は Key() のまま
        float count = 0.0f;
    } tracks[10];
};

// 値の種類(エディタでの見せ方)
enum class PoseUnit {
    Number,      // そのまま
    Ratio,       // 0〜1 の割合
    Angle,       // [rad]。エディタでは度で見せる
    Rotation,    // 3軸の角度 [rad]
    Hand,        // 手の位置・肘の向き(肩幅単位。右・上・前)
    Phase,       // ジャンプの上昇中・頂点・下降中の角度 [rad]
    Frames,      // [フレーム]
    Seconds,
    Meters,
    Offset,      // ずらす量 [m](右・上・前)
};

struct PoseField {
    const char* group;      // JSON のキー。グループは PoseParams の構造体と同じ名前
    const char* key;
    const char* label;      // エディタに出す名前
    PoseUnit    unit;
    size_t      offset;     // PoseParams の先頭からの位置
    float       min, max;   // 入力できる範囲(角度も[rad])
    const char* help;

    int Count() const { return (unit == PoseUnit::Rotation || unit == PoseUnit::Hand || unit == PoseUnit::Phase || unit == PoseUnit::Offset) ? 3 : 1; }
    float*       Get(PoseParams& p) const       { return reinterpret_cast<float*>(reinterpret_cast<char*>(&p) + offset); }
    const float* Get(const PoseParams& p) const { return reinterpret_cast<const float*>(reinterpret_cast<const char*>(&p) + offset); }
};

const std::vector<PoseField>& PoseFields();
// パリィ以外の動きに置くキー。値は「元の動きからのずれ」で、0 なら元の動きのまま。計算は parry_keys の SampleTrack
enum PoseTrack {
    TRACK_NONE = -1,
    TRACK_IDLE, TRACK_RUN, TRACK_DASH, TRACK_JUMP, TRACK_LAND, TRACK_GUARD, TRACK_CAST, TRACK_FINISH, TRACK_GRAB, TRACK_THROW,
    TRACK_COUNT,
    TRACK_PARRY = TRACK_COUNT,                  // PoseParams::parry のこと
};
const char* TrackLabel(int track);
const std::vector<PoseField>& TrackKeyFields(int track, int key);   // track の key 番目のキーの項目。TRACK_PARRY も可
const std::vector<PoseField>& ParryKeyFields(int key);          // パリィの key 番目のキーの項目。グループ名は "key"
const char* PoseGroupLabel(const char* group);

// JSON。読めなければ false で、out は変えない。書かれていない項目は初期値になる
std::string PoseToJson(const PoseParams& params);
bool ParsePose(const std::string& text, PoseParams& out, std::string* error = nullptr);
bool LoadPose(const std::string& path, PoseParams& out, std::string* error = nullptr);
bool SavePose(const std::string& path, const PoseParams& params, std::string* error = nullptr);
