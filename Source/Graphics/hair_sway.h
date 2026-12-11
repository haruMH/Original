#pragma once
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "game_constants.h"

// =================================================================
// 髪の揺れ(スプリングボーン)の物理計算
// =================================================================
// 名前が "hair_<束番号>_<段番号>" のノードを髪ボーンとして扱う(段0=根元は回さず、先端ほど大きく曲がる)。
// 各ボーンを「根元を支点とする振り子」とみなし、支点の加速度と重力で外向き・横向きの2つの角度を動かす。
// 角度の上限は game_constants.h の Constants::HairSway(外向きは広く、体側は狭く)。
// DirectX の描画には依存せず DirectXMath だけで動くので、tools/hair_rig/hair_sway_test.cpp で単体テストできる。
class HairSway
{
public:
    struct Bone {
        int   node = -1;                 // ノード番号
        int   parent = -1;               // 親ノード番号
        int   level = 0;                 // 根元=0
        float ratio = 0.0f;              // 角度上限の割合(Constants::HairSway::LEVEL_RATIO)
        float len = 0.0f;                // この骨から次の骨までの長さ[モデル空間](最後の骨は1つ手前と同じ)
        DirectX::XMFLOAT3 dRest = DirectX::XMFLOAT3(0, -1, 0);   // 静止時の毛先の向き(この骨のローカル)
        DirectX::XMFLOAT3 rAxis = DirectX::XMFLOAT3(0, 0, 1);    // 外向き(頭の中心から離れる向き。ローカル)
        DirectX::XMFLOAT3 tAxis = DirectX::XMFLOAT3(1, 0, 0);    // 横向き(ローカル)
        float gBase[2] = { 0.0f, 0.0f }; // 静止姿勢で垂直に立っているときの重力トルク成分[m/s^2](これを引いて、元のポーズを釣り合い位置にする)
        float th[2] = { 0.0f, 0.0f };    // 角度[rad]: 外向き, 横向き
        float w[2]  = { 0.0f, 0.0f };    // 角速度[rad/s]
        DirectX::XMFLOAT3 p1 = DirectX::XMFLOAT3(0, 0, 0), p2 = DirectX::XMFLOAT3(0, 0, 0);   // 過去2フレームの支点のワールド位置
        int   hist = 0;
        DirectX::XMFLOAT4 rot = DirectX::XMFLOAT4(0, 0, 0, 1);   // 出力: このフレームのローカル回転(静止回転は単位クォータニオン前提)
    };

    bool Empty() const { return m_Bones.empty(); }
    const std::vector<Bone>& Bones() const { return m_Bones; }
    void Clear() { m_Bones.clear(); }
    void Reset()
    {
        for (Bone& b : m_Bones) { b.th[0] = b.th[1] = b.w[0] = b.w[1] = 0.0f; b.hist = 0; b.rot = DirectX::XMFLOAT4(0, 0, 0, 1); }
    }

    // "hair_<束>_<段>" を読む(sscanf は警告がエラーになるので自前で)
    static bool ParseHairName(const std::string& nm, int& sector, int& level)
    {
        if (nm.compare(0, 5, "hair_") != 0) return false;
        size_t i = 5;
        int v[2] = { 0, 0 };
        for (int part = 0; part < 2; ++part) {
            const size_t st = i;
            while (i < nm.size() && nm[i] >= '0' && nm[i] <= '9') { v[part] = v[part] * 10 + (nm[i] - '0'); ++i; }
            if (i == st) return false;
            if (part == 0) { if (i >= nm.size() || nm[i] != '_') return false; ++i; }
        }
        if (i != nm.size()) return false;
        sector = v[0]; level = v[1];
        return true;
    }

    // 角度の上限[rad]: 外向き(thR>0)と体側(thR<0)と横(thT)で違う楕円。(thR, thT) の向きでの上限(先端ボーン基準)
    static float AllowedAngle(float thR, float thT)
    {
        namespace C = Constants::HairSway;
        const float deg = 3.14159265f / 180.0f;
        const float n = std::sqrt(thR * thR + thT * thT);
        const float c = (n > 1e-9f) ? thR / n : 1.0f;
        const float s = (n > 1e-9f) ? thT / n : 0.0f;
        const float a = (std::max)(c, 0.0f) / (C::MAX_ANGLE_OUT_DEG * deg);
        const float b = (std::max)(-c, 0.0f) / (C::MAX_ANGLE_IN_DEG * deg);
        const float d = s / (C::MAX_ANGLE_SIDE_DEG * deg);
        return 1.0f / std::sqrt(a * a + b * b + d * d);
    }

    // 静止姿勢から髪ボーンの構成を作る。髪ボーンや頭・腰が無ければ false。
    // names/parent/restT/restR/restS: ノードごと(左手系変換済み)。order: 親が先の並び。meshNode: スキンのメッシュノード(無ければ -1)
    bool Init(const std::vector<std::string>& names, const std::vector<int>& parent,
              const std::vector<DirectX::XMFLOAT3>& restT, const std::vector<DirectX::XMFLOAT4>& restR,
              const std::vector<DirectX::XMFLOAT3>& restS, const std::vector<int>& order, int meshNode)
    {
        using namespace DirectX;
        m_Bones.clear();
        const int n = (int)names.size();
        auto lower = [](std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; };
        int head = -1, hips = -1;
        std::map<int, std::map<int, int>> chains;            // 束番号 → (段番号 → ノード)
        for (int i = 0; i < n; ++i) {
            const std::string nm = lower(names[i]);
            if (nm == "mixamorig:head" || nm == "head") head = i;
            else if (nm == "mixamorig:hips" || nm == "hips") hips = i;
            int s = 0, k = 0;
            if (ParseHairName(nm, s, k)) chains[s][k] = i;
        }
        if (chains.empty() || head < 0 || hips < 0) return false;

        // 静止姿勢のグローバル行列(メッシュ空間。実行時の m_NodeGlobals と同じ空間)
        std::vector<XMMATRIX> G(n, XMMatrixIdentity());
        for (int i : order) {
            XMMATRIX local = XMMatrixScalingFromVector(XMLoadFloat3(&restS[i])) * XMMatrixRotationQuaternion(XMLoadFloat4(&restR[i]))
                           * XMMatrixTranslationFromVector(XMLoadFloat3(&restT[i]));
            G[i] = (parent[i] >= 0) ? local * G[parent[i]] : local;
        }
        if (meshNode >= 0) {
            const XMMATRIX inv = XMMatrixInverse(nullptr, G[meshNode]);
            for (int i = 0; i < n; ++i) G[i] = G[i] * inv;
        }
        // 上方向: このエンジンのスキンモデルはメッシュ空間が Y 上(重力もワールドの -Y)。腰と頭が同じ位置なら異常として扱わない
        if (XMVectorGetX(XMVector3Length(XMVectorSubtract(G[head].r[3], G[hips].r[3]))) < 1e-6f) return false;
        const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

        for (auto& ch : chains) {
            const std::map<int, int>& lv = ch.second;
            const int K = (int)lv.size();
            bool ok = (K >= 2);
            for (int k = 0; k < K && ok; ++k) {
                auto it = lv.find(k);
                if (it == lv.end()) { ok = false; break; }
                const int nd = it->second;
                const int want = (k == 0) ? head : lv.at(k - 1);
                const XMFLOAT4& q = restR[nd];
                if (parent[nd] != want || std::fabs(q.x) + std::fabs(q.y) + std::fabs(q.z) > 1e-4f) ok = false;   // 静止回転が単位でない骨は扱わない
            }
            if (!ok) continue;

            // 外向き: 頭の位置から髪の中ほどへ向かう水平方向
            XMVECTOR mid = XMVectorZero();
            for (int k = 1; k < K; ++k) mid = XMVectorAdd(mid, G[lv.at(k)].r[3]);
            mid = XMVectorScale(mid, 1.0f / (float)(K - 1));
            XMVECTOR rM = XMVectorSubtract(mid, G[head].r[3]);
            rM = XMVectorSetW(rM, 0.0f);
            rM = XMVectorSubtract(rM, XMVectorScale(up, XMVectorGetX(XMVector3Dot(rM, up))));
            if (XMVectorGetX(XMVector3Length(rM)) < 1e-6f) continue;
            rM = XMVector3Normalize(rM);

            std::vector<Bone> bones(K);
            for (int k = 0; k < K; ++k) {
                Bone& b = bones[k];
                b.node = lv.at(k); b.parent = parent[b.node]; b.level = k;
                const int cidx = (k + 1 < K) ? k + 1 : k;                     // 最後の骨は1つ手前の区間と同じ向き・長さ
                XMVECTOR t = XMLoadFloat3(&restT[lv.at(cidx)]);
                b.len = XMVectorGetX(XMVector3Length(t));
                if (b.len < 1e-6f) { ok = false; break; }
                XMVECTOR d = XMVector3Normalize(t);
                XMStoreFloat3(&b.dRest, d);
                XMMATRIX Rp = G[b.parent]; Rp.r[3] = XMVectorSet(0, 0, 0, 1);
                XMVECTOR r = XMVector3Normalize(XMVector3TransformNormal(rM, XMMatrixInverse(nullptr, Rp)));
                r = XMVectorSubtract(r, XMVectorScale(d, XMVectorGetX(XMVector3Dot(r, d))));
                if (XMVectorGetX(XMVector3Length(r)) < 1e-6f) { ok = false; break; }
                r = XMVector3Normalize(r);
                XMStoreFloat3(&b.rAxis, r);
                XMStoreFloat3(&b.tAxis, XMVector3Normalize(XMVector3Cross(d, r)));
                {   // 起立姿勢(メッシュ空間で上が up)での重力トルク。毛束が斜めに作られていても、その形を静止の釣り合いとして扱うため
                    namespace Cg = Constants::HairSway;
                    const XMVECTOR dM = XMVector3Normalize(XMVector3TransformNormal(d, Rp));
                    const XMVECTOR rMv = XMVector3Normalize(XMVector3TransformNormal(r, Rp));
                    const XMVECTOR tMv = XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&b.tAxis), Rp));
                    const XMVECTOR gv = XMVectorScale(up, -Cg::GRAVITY);
                    const XMVECTOR pp = XMVectorSubtract(gv, XMVectorScale(dM, XMVectorGetX(XMVector3Dot(gv, dM))));
                    b.gBase[0] = XMVectorGetX(XMVector3Dot(pp, rMv));
                    b.gBase[1] = XMVectorGetX(XMVector3Dot(pp, tMv));
                }
                namespace C = Constants::HairSway;
                b.ratio = (k == 0) ? 0.0f : C::LEVEL_RATIO[(std::min)(k, C::CHAIN_BONES - 1)];
            }
            if (!ok) continue;
            for (const Bone& b : bones) m_Bones.push_back(b);
        }
        return !m_Bones.empty();
    }

    // 1フレーム進める。globals: 前フレームのノードのグローバル行列(メッシュ空間)。world: モデル空間→ワールド。
    void Step(float dt, DirectX::FXMMATRIX world, const std::vector<DirectX::XMFLOAT4X4>& globals)
    {
        using namespace DirectX;
        namespace C = Constants::HairSway;
        if (m_Bones.empty() || dt <= 0.0f) return;
        dt = (std::min)(dt, 1.0f / 30.0f);
        const float scale = XMVectorGetX(XMVector3Length(XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), world)));
        if (scale < 1e-6f) return;
        const float omega = 2.0f * 3.14159265f * C::STIFFNESS_HZ;
        const int sub = 2;
        const float h = dt / (float)sub;

        for (Bone& b : m_Bones) {
            if (b.node >= (int)globals.size() || b.parent >= (int)globals.size()) continue;
            if (b.ratio <= 0.0f) { b.rot = XMFLOAT4(0, 0, 0, 1); continue; }
            const XMMATRIX M = XMLoadFloat4x4(&globals[b.parent]) * world;
            const XMVECTOR rW = XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&b.rAxis), M));
            const XMVECTOR tW = XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&b.tAxis), M));
            const float Lw = b.len * scale;

            // 支点(この骨の原点)のワールド加速度
            XMFLOAT4X4 gn = globals[b.node];
            const XMVECTOR Pw = XMVector3TransformCoord(XMVectorSet(gn._41, gn._42, gn._43, 1.0f), world);
            if (b.hist == 0) { XMStoreFloat3(&b.p1, Pw); b.p2 = b.p1; b.hist = 1; }
            XMVECTOR a = XMVectorScale(XMVectorAdd(XMVectorSubtract(Pw, XMVectorScale(XMLoadFloat3(&b.p1), 2.0f)), XMLoadFloat3(&b.p2)), 1.0f / (dt * dt));
            const float am = XMVectorGetX(XMVector3Length(a));
            if (am > C::MAX_ACCEL) a = XMVectorScale(a, C::MAX_ACCEL / am);
            b.p2 = b.p1; XMStoreFloat3(&b.p1, Pw);
            const XMVECTOR gEff = XMVectorSubtract(XMVectorSet(0.0f, -C::GRAVITY, 0.0f, 0.0f), a);

            const XMVECTOR dRest = XMLoadFloat3(&b.dRest);
            const XMVECTOR rA = XMLoadFloat3(&b.rAxis), tA = XMLoadFloat3(&b.tAxis);
            for (int s = 0; s < sub; ++s) {
                const float al = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]);
                XMVECTOR dLoc = dRest;
                if (al > 1e-6f) {
                    const XMVECTOR m = XMVectorScale(XMVectorAdd(XMVectorScale(rA, b.th[0]), XMVectorScale(tA, b.th[1])), 1.0f / al);
                    dLoc = XMVectorAdd(XMVectorScale(dRest, std::cos(al)), XMVectorScale(m, std::sin(al)));
                }
                const XMVECTOR dW = XMVector3Normalize(XMVector3TransformNormal(dLoc, M));
                const XMVECTOR perp = XMVectorSubtract(gEff, XMVectorScale(dW, XMVectorGetX(XMVector3Dot(gEff, dW))));
                const float acc[2] = { (XMVectorGetX(XMVector3Dot(perp, rW)) - b.gBase[0]) / Lw, (XMVectorGetX(XMVector3Dot(perp, tW)) - b.gBase[1]) / Lw };
                for (int k = 0; k < 2; ++k) {
                    float ak = acc[k] - omega * omega * b.th[k] - 2.0f * C::DAMPING_RATIO * omega * b.w[k];
                    ak = (std::max)(-3000.0f, (std::min)(3000.0f, ak));
                    b.w[k] += ak * h;
                    b.th[k] += b.w[k] * h;
                }
                // 角度の上限(外向き/横/体側で違う)。超えたら上限に止め、さらに外へ向かう速度を消す
                const float n = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]);
                const float lim = b.ratio * AllowedAngle(b.th[0], b.th[1]);
                if (n > lim && n > 1e-9f) {
                    const float k = lim / n;
                    b.th[0] *= k; b.th[1] *= k;
                    const float vn = (b.w[0] * b.th[0] + b.w[1] * b.th[1]) / (std::max)(lim * lim, 1e-12f);   // 外向き速度の割合
                    if (vn > 0.0f) { b.w[0] -= vn * b.th[0]; b.w[1] -= vn * b.th[1]; }
                }
            }
            // 出力: dRest → 現在の向き への回転
            const float al = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]);
            if (al > 1e-6f) {
                const XMVECTOR m = XMVectorScale(XMVectorAdd(XMVectorScale(rA, b.th[0]), XMVectorScale(tA, b.th[1])), 1.0f / al);
                const XMVECTOR dLoc = XMVectorAdd(XMVectorScale(dRest, std::cos(al)), XMVectorScale(m, std::sin(al)));
                const XMVECTOR axis = XMVector3Cross(dRest, dLoc);
                if (XMVectorGetX(XMVector3Length(axis)) > 1e-9f) {
                    XMStoreFloat4(&b.rot, XMQuaternionRotationAxis(XMVector3Normalize(axis), al));
                } else {
                    b.rot = XMFLOAT4(0, 0, 0, 1);
                }
            } else {
                b.rot = XMFLOAT4(0, 0, 0, 1);
            }
        }
    }

private:
    std::vector<Bone> m_Bones;
};
