#pragma once
#include "fx/effect_types.h"

// =================================================================
// エフェクトの JSON 保存・読込
// =================================================================
// 書かれていない項目は EffectDef の初期値になる。
namespace fx {

// 失敗したら false を返し、error に理由(英語)を入れる。out は変更しない
bool LoadEffect(const std::string& path, EffectDef& out, std::string* error = nullptr);
bool SaveEffect(const std::string& path, const EffectDef& def, std::string* error = nullptr);

bool        ParseEffect(const std::string& text, EffectDef& out, std::string* error = nullptr);
std::string ToJson(const EffectDef& def);

} // namespace fx
