#pragma once
#include <DirectXMath.h>
#include <string>
#include <vector>

// =================================================================
// EffectLib のデータ形式
// =================================================================
// エフェクト(EffectDef) = 部品(LayerDef)の並び。
// 位置・大きさ・濃さは「経過時間とシード」だけから求まるので、好きな時刻をそのまま描ける。
// 長さはメートル、時間は秒。
namespace fx {

constexpr int MAX_CURVE_KEYS = 4;
constexpr int MAX_TRAIL      = 4;
constexpr int MAX_PARTICLES  = 256;   // 1レイヤーが1回の再生で出せる粒の上限

enum class Stage { BeforePost, AfterPost };   // ポスト処理(ブルームなど)の前に描くか、後に描くか
enum class Blend { Alpha, Additive };
enum class Ease  { Linear, In, Out };
enum class Shape { Point, Box, Ring };        // 粒の出る場所。Box と Ring は水平面の上

// 威力(0〜1)と段階(0〜4)で変わる値
struct Scalar {
    float base    = 0.0f;
    float byPower = 0.0f;
    float byLevel = 0.0f;

    float Eval(float power, int level) const { return base + byPower * power + byLevel * (float)level; }
};

// 粒ごとにばらつかせる範囲
struct Range {
    float min = 1.0f;
    float max = 1.0f;
};

// ease と power は「1つ前の点からこの点まで」の変わり方。In: t^power / Out: 1-(1-t)^power
struct CurveKey {
    float time  = 0.0f;
    float value = 0.0f;
    Ease  ease  = Ease::Linear;
    float power = 2.0f;
};

struct Curve {
    int      count = 0;
    CurveKey keys[MAX_CURVE_KEYS];

    float Eval(float t) const;
};

// 粒の出る場所
struct Emit {
    Shape shape       = Shape::Point;
    Range radius      = { 0.0f, 0.0f };   // Ring: 中心からの距離 / Box: max が一辺の半分(m)
    float angleRandom = 0.0f;             // Ring: 等間隔からのずれの上限(ラジアン)
    float dirOffset   = 0.0f;             // 再生時の向きへずらす距離(m)。負なら反対側
};

// 粒の飛び方。speed が 0 なら動かない。
// 向き = 元の向き(Ring は外向き、それ以外はでたらめ) + 再生時の向き*dirBias + 上*upBias
struct Motion {
    Scalar speed;                 // 初速(m/s)。speedRandom を掛ける
    Range  speedRandom;
    float  dirBias = 0.0f;        // 再生時の向きへの寄せ方。負なら反対側へ飛ぶ
    float  upBias  = 0.0f;        // 上への寄せ方
    float  drag    = 0.0f;        // 寿命の終わりまでに進む距離が減る割合(0〜1)
    float  gravity = 0.0f;        // m/s^2
    bool   normalize = true;      // 向きの長さを揃える。false なら長い向きほど速い
    bool   flat      = false;     // 元の向きを水平にする
    float  damping   = 0.0f;      // 速さの減り方(1/秒)。1秒で e^-damping 倍になる。重力と rise には効かない
    float  rise      = 0.0f;      // 一定の速さで昇る(m/s)
};

// 粒の少し前の位置に重ねて描き、速さを出す
struct Trail {
    int   count    = 1;           // 1 = 尾なし
    float interval = 0.0f;        // 1枚ごとの時間差(秒)
    float size[MAX_TRAIL]  = { 1.0f, 1.0f, 1.0f, 1.0f };
    float alpha[MAX_TRAIL] = { 1.0f, 1.0f, 1.0f, 1.0f };
};

// シェーダー固有の値。名前は cbuffer FxParams の変数名
struct ShaderParam {
    std::string name;
    float       value[4]   = { 0.0f, 0.0f, 0.0f, 0.0f };
    int         components = 1;
};

struct LayerDef {
    std::string name;
    std::string shader;           // 例: "fx_ring_ps"
    bool        visible   = true;
    bool        depthTest = false;
    Blend       blend     = Blend::Alpha;
    int         minLevel  = 0;    // この段階以上のときだけ出す

    float  delay = 0.0f;
    Scalar life  = { 0.5f, 0.0f, 0.0f };
    Range  lifeRandom;            // 粒ごとに寿命へ掛ける
    Scalar count = { 1.0f, 0.0f, 0.0f };   // 小数点以下は切り捨て

    // 大きさ = lerp(sizeStart, sizeEnd, sizeCurve(進行度)) * sizeRandom
    Scalar sizeStart = { 1.0f, 0.0f, 0.0f };
    Scalar sizeEnd   = { 1.0f, 0.0f, 0.0f };
    Curve  sizeCurve;             // 点が無ければ 0→1 の直線
    Range  sizeRandom;
    float  lift = 0.0f;           // 大きさ×この値だけ上げる。0.5 なら板の下端が発生位置に付く

    Curve  alphaCurve;            // 点が無ければ常に 1
    float  color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };   // 再生時の色に掛ける

    Emit   emit;
    Motion motion;
    Trail  trail;
    std::vector<ShaderParam> params;
};

struct EffectDef {
    std::string           name;
    Stage                 stage = Stage::AfterPost;
    std::vector<LayerDef> layers;
};

// 再生するときに渡す値
struct PlayParams {
    DirectX::XMFLOAT3 pos   = { 0.0f, 0.0f, 0.0f };
    DirectX::XMFLOAT3 dir   = { 0.0f, 0.0f, 0.0f };
    float             power = 1.0f;
    int               level = 0;
    DirectX::XMFLOAT3 color = { 1.0f, 1.0f, 1.0f };
    unsigned          seed  = 0;   // 0 = 再生ごとに変える。それ以外は毎回同じ散り方になる
};

// 頂点シェーダーへ渡す1枚分(fx_billboard_vs の INSTANCE と同じ並び)
struct Instance {
    DirectX::XMFLOAT3 center;
    float             size;
    DirectX::XMFLOAT4 color;
    float             progress;
    float             power;
    float             level;
    float             seed;
};
static_assert(sizeof(Instance) == 48, "fx_billboard_vs の INSTANCE と大きさが違う");

// ---- 時刻 time の状態を計算する(GPU を使わない) ----

// レイヤー1つ分の板を out に書き、枚数を返す
int BuildInstances(const LayerDef& layer, int layerIndex, const PlayParams& play,
                   unsigned seed, float time, Instance* out, int maxOut);

// 全レイヤーが消えるまでの秒数
float Duration(const EffectDef& def, float power, int level);

} // namespace fx
