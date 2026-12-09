#pragma once

// 拠点と同じ街並みの背景(床・道・家・自然物・草・丘)
namespace TownBackdrop
{
    // campfire: 中央に焚き火を灯す
    void Build(bool campfire);

    // 家を1軒建てる。nx,nz=壁モジュール数(幅2m)、deco=煙突などの飾りフラグ(town_backdrop.cpp 参照)
    void House(float cx, float cz, float baseY, bool brick, float rot, int nx, int nz, int deco, int floors = 1);
}
