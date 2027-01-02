#include "fx/effect_json.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <stdexcept>

using Json = nlohmann::ordered_json;   // 書いた順のまま保存する(差分を読みやすくするため)

namespace fx {

namespace {
    const int FORMAT_VERSION = 1;

    // ---- 書き出し ----

    // float をそのまま double にすると 0.15 が 0.15000000596 になるので、最短の10進表記を経由する
    double Num(float v)
    {
        char buf[32];
        auto end = std::to_chars(buf, buf + sizeof(buf), v).ptr;
        double d = 0.0;
        std::from_chars(buf, end, d);
        return d;
    }

    Json Write(const Scalar& s)
    {
        return Json{ { "base", Num(s.base) }, { "byPower", Num(s.byPower) }, { "byLevel", Num(s.byLevel) } };
    }

    Json Write(const Range& r) { return Json::array({ Num(r.min), Num(r.max) }); }

    Json WriteArray(const float* v, int n)
    {
        Json a = Json::array();
        for (int i = 0; i < n; ++i) a.push_back(Num(v[i]));
        return a;
    }

    const char* Name(Ease e)  { return e == Ease::In ? "in" : (e == Ease::Out ? "out" : "linear"); }
    const char* Name(Blend b) { return b == Blend::Additive ? "additive" : "alpha"; }
    const char* Name(Shape s) { return s == Shape::Box ? "box" : (s == Shape::Ring ? "ring" : "point"); }
    const char* Name(Stage s) { return s == Stage::BeforePost ? "beforePost" : "afterPost"; }

    Json Write(const Curve& c)
    {
        Json a = Json::array();
        for (int i = 0; i < c.count; ++i) {
            const CurveKey& k = c.keys[i];
            Json j{ { "time", Num(k.time) }, { "value", Num(k.value) } };
            if (i > 0 && k.ease != Ease::Linear) {
                j["ease"]  = Name(k.ease);
                j["power"] = Num(k.power);
            }
            a.push_back(j);
        }
        return a;
    }

    Json Write(const LayerDef& l)
    {
        Json j;
        j["name"]       = l.name;
        j["shader"]     = l.shader;
        j["visible"]    = l.visible;
        j["depthTest"]  = l.depthTest;
        j["blend"]      = Name(l.blend);
        j["minLevel"]   = l.minLevel;
        j["delay"]      = Num(l.delay);
        j["life"]       = Write(l.life);
        j["lifeRandom"] = Write(l.lifeRandom);
        j["count"]      = Write(l.count);
        j["sizeStart"]  = Write(l.sizeStart);
        j["sizeEnd"]    = Write(l.sizeEnd);
        j["sizeCurve"]  = Write(l.sizeCurve);
        j["sizeRandom"] = Write(l.sizeRandom);
        j["lift"]       = Num(l.lift);
        j["alphaCurve"] = Write(l.alphaCurve);
        j["color"]      = WriteArray(l.color, 4);
        j["emit"]       = Json{
            { "shape", Name(l.emit.shape) }, { "radius", Write(l.emit.radius) },
            { "angleRandom", Num(l.emit.angleRandom) }, { "dirOffset", Num(l.emit.dirOffset) } };
        j["motion"]     = Json{
            { "speed", Write(l.motion.speed) }, { "speedRandom", Write(l.motion.speedRandom) },
            { "dirBias", Num(l.motion.dirBias) }, { "upBias", Num(l.motion.upBias) },
            { "drag", Num(l.motion.drag) }, { "gravity", Num(l.motion.gravity) },
            { "normalize", l.motion.normalize }, { "flat", l.motion.flat },
            { "damping", Num(l.motion.damping) }, { "rise", Num(l.motion.rise) } };
        j["trail"]      = Json{
            { "count", l.trail.count }, { "interval", Num(l.trail.interval) },
            { "size", WriteArray(l.trail.size, MAX_TRAIL) }, { "alpha", WriteArray(l.trail.alpha, MAX_TRAIL) } };

        Json params = Json::object();
        for (const ShaderParam& p : l.params) {
            params[p.name] = (p.components == 1) ? Json(Num(p.value[0])) : WriteArray(p.value, p.components);
        }
        j["params"] = params;
        return j;
    }

    // ---- 読み込み(型が違うときは例外を投げ、ParseEffect でまとめて受ける) ----

    template <class T>
    void Read(const Json& j, const char* key, T& out)
    {
        if (j.contains(key)) out = j.at(key).get<T>();
    }

    void Read(const Json& j, const char* key, Scalar& out)
    {
        if (!j.contains(key)) return;
        const Json& s = j.at(key);
        out = Scalar();
        if (s.is_number()) { out.base = s.get<float>(); return; }   // 固定値は数字だけでも書ける
        Read(s, "base", out.base);
        Read(s, "byPower", out.byPower);
        Read(s, "byLevel", out.byLevel);
    }

    void Read(const Json& j, const char* key, Range& out)
    {
        if (!j.contains(key)) return;
        out.min = j.at(key).at(0).get<float>();
        out.max = j.at(key).at(1).get<float>();
    }

    void ReadArray(const Json& j, const char* key, float* out, int n)
    {
        if (!j.contains(key)) return;
        const Json& a = j.at(key);
        if (!a.is_array()) throw std::runtime_error(std::string(key) + " must be an array");
        for (int i = 0; i < n && i < (int)a.size(); ++i) out[i] = a[i].get<float>();
    }

    // 名前から列挙値へ。知らない名前は誤字に気づけるようエラーにする
    template <class E>
    void ReadEnum(const Json& j, const char* key, E& out, std::initializer_list<E> all)
    {
        if (!j.contains(key)) return;
        const std::string s = j.at(key).get<std::string>();
        for (E e : all) {
            if (s == Name(e)) { out = e; return; }
        }
        throw std::runtime_error("unknown " + std::string(key) + ": " + s);
    }

    void Read(const Json& j, const char* key, Curve& out)
    {
        if (!j.contains(key)) return;
        const Json& a = j.at(key);
        if (a.size() > (size_t)MAX_CURVE_KEYS) throw std::runtime_error(std::string(key) + " has too many keys");
        out = Curve();
        for (const Json& e : a) {
            CurveKey& k = out.keys[out.count++];
            Read(e, "time", k.time);
            Read(e, "value", k.value);
            ReadEnum(e, "ease", k.ease, { Ease::Linear, Ease::In, Ease::Out });
            Read(e, "power", k.power);
        }
    }

    LayerDef ReadLayer(const Json& j)
    {
        LayerDef l;
        Read(j, "name", l.name);
        l.shader = j.at("shader").get<std::string>();
        Read(j, "visible", l.visible);
        Read(j, "depthTest", l.depthTest);
        ReadEnum(j, "blend", l.blend, { Blend::Alpha, Blend::Additive });
        Read(j, "minLevel", l.minLevel);
        Read(j, "delay", l.delay);
        Read(j, "life", l.life);
        Read(j, "lifeRandom", l.lifeRandom);
        Read(j, "count", l.count);
        Read(j, "sizeStart", l.sizeStart);
        Read(j, "sizeEnd", l.sizeEnd);
        Read(j, "sizeCurve", l.sizeCurve);
        Read(j, "sizeRandom", l.sizeRandom);
        Read(j, "lift", l.lift);
        Read(j, "alphaCurve", l.alphaCurve);
        ReadArray(j, "color", l.color, 4);

        if (j.contains("emit")) {
            const Json& e = j.at("emit");
            ReadEnum(e, "shape", l.emit.shape, { Shape::Point, Shape::Box, Shape::Ring });
            Read(e, "radius", l.emit.radius);
            Read(e, "angleRandom", l.emit.angleRandom);
            Read(e, "dirOffset", l.emit.dirOffset);
        }
        if (j.contains("motion")) {
            const Json& m = j.at("motion");
            Read(m, "speed", l.motion.speed);
            Read(m, "speedRandom", l.motion.speedRandom);
            Read(m, "dirBias", l.motion.dirBias);
            Read(m, "upBias", l.motion.upBias);
            Read(m, "drag", l.motion.drag);
            Read(m, "gravity", l.motion.gravity);
            Read(m, "normalize", l.motion.normalize);
            Read(m, "flat", l.motion.flat);
            Read(m, "damping", l.motion.damping);
            Read(m, "rise", l.motion.rise);
        }
        if (j.contains("trail")) {
            const Json& t = j.at("trail");
            Read(t, "count", l.trail.count);
            l.trail.count = (std::max)(1, (std::min)(l.trail.count, MAX_TRAIL));
            Read(t, "interval", l.trail.interval);
            ReadArray(t, "size", l.trail.size, MAX_TRAIL);
            ReadArray(t, "alpha", l.trail.alpha, MAX_TRAIL);
        }
        if (j.contains("params")) {
            for (const auto& item : j.at("params").items()) {
                ShaderParam p;
                p.name = item.key();
                if (item.value().is_array()) {
                    p.components = (int)item.value().size();
                    if (p.components < 1 || p.components > 4) throw std::runtime_error("bad size: " + p.name);
                    for (int i = 0; i < p.components; ++i) p.value[i] = item.value()[i].get<float>();
                } else {
                    p.value[0] = item.value().get<float>();
                }
                l.params.push_back(p);
            }
        }
        return l;
    }

    bool Fail(std::string* error, const std::string& message)
    {
        if (error) *error = message;
        return false;
    }
}

std::string ToJson(const EffectDef& def)
{
    Json j;
    j["version"] = FORMAT_VERSION;
    j["name"]    = def.name;
    j["stage"]   = Name(def.stage);
    j["layers"]  = Json::array();
    for (const LayerDef& l : def.layers) j["layers"].push_back(Write(l));
    return j.dump(2) + "\n";
}

bool ParseEffect(const std::string& text, EffectDef& out, std::string* error)
{
    try {
        const Json j = Json::parse(text);
        const int version = j.at("version").get<int>();
        if (version != FORMAT_VERSION) return Fail(error, "unsupported version: " + std::to_string(version));

        EffectDef def;
        def.name = j.at("name").get<std::string>();
        ReadEnum(j, "stage", def.stage, { Stage::BeforePost, Stage::AfterPost });
        for (const Json& l : j.at("layers")) def.layers.push_back(ReadLayer(l));
        out = std::move(def);
        return true;
    }
    catch (const std::exception& e) {
        return Fail(error, e.what());
    }
}

bool LoadEffect(const std::string& path, EffectDef& out, std::string* error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return Fail(error, "cannot open " + path);
    std::stringstream text;
    text << file.rdbuf();
    return ParseEffect(text.str(), out, error);
}

bool SaveEffect(const std::string& path, const EffectDef& def, std::string* error)
{
    const std::string text = ToJson(def);   // 途中で失敗しても元のファイルを壊さないよう、先に全部作る
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return Fail(error, "cannot write " + path);
    file << text;
    file.flush();
    return file ? true : Fail(error, "write failed: " + path);
}

} // namespace fx
