#include "mesh_collider.h"
#include "game_constants.h"
#include <algorithm>
#include <cmath>
#include <cfloat>

using namespace DirectX;

namespace {
    const float CELL = Constants::Hub::MESH_CELL_SIZE;
}

void MeshCollider::Build(const std::vector<XMFLOAT3>& triangles, float groundY, float walkableMaxHeight)
{
    m_Walkable = walkableMaxHeight > 0.0f;
    m_Ground = groundY;
    m_Blocked.clear();
    m_Floor.clear();
    if (triangles.size() < 3) return;

    float minX = FLT_MAX, minZ = FLT_MAX, maxX = -FLT_MAX, maxZ = -FLT_MAX;
    for (const XMFLOAT3& p : triangles) {
        minX = (std::min)(minX, p.x); maxX = (std::max)(maxX, p.x);
        minZ = (std::min)(minZ, p.z); maxZ = (std::max)(maxZ, p.z);
    }
    m_MinX = minX;
    m_MinZ = minZ;
    m_CountX = (int)((maxX - minX) / CELL) + 1;
    m_CountZ = (int)((maxZ - minZ) / CELL) + 1;
    m_Blocked.assign((size_t)m_CountX * m_CountZ, 0);
    m_Floor.assign((size_t)m_CountX * m_CountZ, -FLT_MAX);

    // 三角形の表面をマスより細かい間隔の点で埋めて、マス目に書き込む
    // pass 0: 従来は全部 / 面の向き判定では「ほぼ水平な面」だけ(床)。pass 1: 面の向き判定のときだけ、それ以外の面(壁・柱)
    const int passes = m_Walkable ? 2 : 1;
    std::vector<float> ref;   // pass 1 用: 各マスの周囲(約0.3m)にある床の最大高さ
    for (int pass = 0; pass < passes; ++pass) {
        if (pass == 1) {
            const int R = 6;
            std::vector<float> tmp(m_Floor.size(), -FLT_MAX);
            ref.assign(m_Floor.size(), -FLT_MAX);
            for (int iz = 0; iz < m_CountZ; ++iz)
                for (int ix = 0; ix < m_CountX; ++ix) {
                    float m = -FLT_MAX;
                    for (int k = (std::max)(0, ix - R); k <= (std::min)(m_CountX - 1, ix + R); ++k) m = (std::max)(m, m_Floor[(size_t)iz * m_CountX + k]);
                    tmp[(size_t)iz * m_CountX + ix] = m;
                }
            for (int iz = 0; iz < m_CountZ; ++iz)
                for (int ix = 0; ix < m_CountX; ++ix) {
                    float m = -FLT_MAX;
                    for (int k = (std::max)(0, iz - R); k <= (std::min)(m_CountZ - 1, iz + R); ++k) m = (std::max)(m, tmp[(size_t)k * m_CountX + ix]);
                    ref[(size_t)iz * m_CountX + ix] = m;
                }
        }
        for (size_t i = 0; i + 2 < triangles.size(); i += 3) {
            const XMVECTOR a = XMLoadFloat3(&triangles[i]);
            const XMVECTOR ab = XMVectorSubtract(XMLoadFloat3(&triangles[i + 1]), a);
            const XMVECTOR ac = XMVectorSubtract(XMLoadFloat3(&triangles[i + 2]), a);
            bool horizontal = false;
            if (m_Walkable) {
                const XMVECTOR nrm = XMVector3Normalize(XMVector3Cross(ab, ac));
                horizontal = std::fabs(XMVectorGetY(nrm)) >= 0.7f;
                if ((pass == 0) != horizontal) continue;
            }
            const float edge = (std::max)({ XMVectorGetX(XMVector3Length(ab)), XMVectorGetX(XMVector3Length(ac)),
                                            XMVectorGetX(XMVector3Length(XMVectorSubtract(ab, ac))) });
            const int n = (std::max)(1, (int)std::ceil(edge / (CELL * 0.5f)));
            for (int u = 0; u <= n; ++u) {
                for (int v = 0; v <= n - u; ++v) {
                    XMFLOAT3 p;
                    XMStoreFloat3(&p, XMVectorAdd(a, XMVectorAdd(XMVectorScale(ab, (float)u / n), XMVectorScale(ac, (float)v / n))));
                    if (!m_Walkable) { AddPoint(p.x, p.y, p.z, groundY); continue; }
                    const int ix = (std::max)(0, (std::min)(m_CountX - 1, (int)((p.x - m_MinX) / CELL)));
                    const int iz = (std::max)(0, (std::min)(m_CountZ - 1, (int)((p.z - m_MinZ) / CELL)));
                    const size_t k = (size_t)iz * m_CountX + ix;
                    if (pass == 0) {
                        if (p.y - groundY <= walkableMaxHeight) m_Floor[k] = (std::max)(m_Floor[k], p.y);
                    } else {
                        const float base = (std::max)(groundY, ref[k]);
                        if (p.y > base + Constants::Hub::MESH_STEP_HEIGHT && p.y <= base + Constants::Hub::MESH_BODY_HEIGHT) m_Blocked[k] = 1;
                    }
                }
            }
        }
    }
}

void MeshCollider::AddPoint(float x, float y, float z, float groundY)
{
    const int ix = (std::max)(0, (std::min)(m_CountX - 1, (int)((x - m_MinX) / CELL)));
    const int iz = (std::max)(0, (std::min)(m_CountZ - 1, (int)((z - m_MinZ) / CELL)));
    const size_t k = (size_t)iz * m_CountX + ix;
    const float height = y - groundY;
    if (height <= Constants::Hub::MESH_STEP_HEIGHT) {
        m_Floor[k] = (std::max)(m_Floor[k], y);
    } else if (height <= Constants::Hub::MESH_BODY_HEIGHT) {
        m_Blocked[k] = 1;
    }
}

int MeshCollider::CountBlocked(float x, float z, float radius) const
{
    const int x0 = (std::max)(0, (int)std::floor((x - radius - m_MinX) / CELL));
    const int z0 = (std::max)(0, (int)std::floor((z - radius - m_MinZ) / CELL));
    const int x1 = (std::min)(m_CountX - 1, (int)std::floor((x + radius - m_MinX) / CELL));
    const int z1 = (std::min)(m_CountZ - 1, (int)std::floor((z + radius - m_MinZ) / CELL));
    int count = 0;
    for (int iz = z0; iz <= z1; ++iz) {
        for (int ix = x0; ix <= x1; ++ix) {
            if (!m_Blocked[(size_t)iz * m_CountX + ix]) continue;
            const float dx = m_MinX + (ix + 0.5f) * CELL - x;
            const float dz = m_MinZ + (iz + 0.5f) * CELL - z;
            if (dx * dx + dz * dz < radius * radius) ++count;
        }
    }
    return count;
}

bool MeshCollider::Blocks(const XMFLOAT3& current, const XMFLOAT3& next, float radius) const
{
    if (IsEmpty()) return false;
    // 段差を超える高さの壁(台座の側面など)は、床があっても乗り越えられない
    if (m_Walkable && FloorAt(next.x, next.z, m_Ground) - FloorAt(current.x, current.z, m_Ground) > Constants::Hub::MESH_WALK_STEP_UP) return true;
    const int count = CountBlocked(next.x, next.z, radius);
    return count > 0 && count > CountBlocked(current.x, current.z, radius);
}

float MeshCollider::FloorAt(float x, float z, float baseY) const
{
    if (IsEmpty()) return baseY;
    const int ix = (int)std::floor((x - m_MinX) / CELL);
    const int iz = (int)std::floor((z - m_MinZ) / CELL);
    if (ix < 0 || iz < 0 || ix >= m_CountX || iz >= m_CountZ) return baseY;
    return (std::max)(baseY, m_Floor[(size_t)iz * m_CountX + ix]);
}
