#pragma once
#include <DirectXMath.h>
#include <vector>

// =================================================================
// メッシュから一度だけ作る当たり判定（上から見たマス目）
// 体の高さにある形は「通れないマス」、低い面は「床の高さ」になる
// =================================================================
class MeshCollider
{
public:
    // triangles はワールド座標の頂点3つ組。groundY は周囲の地面の高さ
    void Build(const std::vector<DirectX::XMFLOAT3>& triangles, float groundY);
    bool IsEmpty() const { return m_Blocked.empty(); }

    // current から next へ動くと、半径 radius の円がより深く食い込むなら true
    bool Blocks(const DirectX::XMFLOAT3& current, const DirectX::XMFLOAT3& next, float radius) const;
    // (x, z) の床の高さ。床が無ければ baseY
    float FloorAt(float x, float z, float baseY) const;

private:
    int  CountBlocked(float x, float z, float radius) const;
    void AddPoint(float x, float y, float z, float groundY);

    float m_MinX = 0.0f;
    float m_MinZ = 0.0f;
    int   m_CountX = 0;
    int   m_CountZ = 0;
    std::vector<char>  m_Blocked;
    std::vector<float> m_Floor;
};
