#pragma once
#include "imgui.h"
#include <algorithm>

// エディタの画面で共通に使う部品

const ImGuiWindowFlags PANEL = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;

inline bool BeginPanel(const char* title, float x, float y, float w, float h)
{
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2((std::max)(w, 50.0f), (std::max)(h, 50.0f)));
    return ImGui::Begin(title, nullptr, PANEL);
}

// 左に名前を書き、続く入力欄を右に置く
inline void Label(const char* text, const char* help = nullptr)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
    if (help && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
    ImGui::SameLine(ImGui::GetFontSize() * 6.5f);
    ImGui::SetNextItemWidth(-1.0f);
}
