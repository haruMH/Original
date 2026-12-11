// hair_sway.h の単体テスト(ゲーム本体とは別。build_test.bat でビルドして実行)
#include "hair_sway.h"
#include <cstdlib>
#include <cstdio>
#include <algorithm>
using namespace DirectX;
static const float C_IN_LIMIT = Constants::HairSway::MAX_ANGLE_IN_DEG;

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++g_fail; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

// 合成スケルトン: 0=Hips 1=Head 2..6=髪束0(頭の後ろ, 段0..4) 7..11=髪束1(頭の右横)
struct Skel {
    std::vector<std::string> names; std::vector<int> parent;
    std::vector<XMFLOAT3> t; std::vector<XMFLOAT4> r; std::vector<XMFLOAT3> s; std::vector<int> order;
    std::vector<XMFLOAT4> pose;   // 実行時のローカル回転(髪はHairSwayの出力)
    void add(const char* n, int p, XMFLOAT3 tr) {
        names.push_back(n); parent.push_back(p); t.push_back(tr); r.push_back(XMFLOAT4(0, 0, 0, 1)); s.push_back(XMFLOAT3(1, 1, 1));
        order.push_back((int)names.size() - 1);
    }
    void globals(std::vector<XMFLOAT4X4>& out) const {
        std::vector<XMMATRIX> G(names.size());
        out.resize(names.size());
        for (int i : order) {
            XMMATRIX l = XMMatrixRotationQuaternion(XMLoadFloat4(&pose[i])) * XMMatrixTranslationFromVector(XMLoadFloat3(&t[i]));
            G[i] = parent[i] >= 0 ? l * G[parent[i]] : l;
            XMStoreFloat4x4(&out[i], G[i]);
        }
    }
};
static Skel MakeSkel() {
    Skel k;
    k.add("mixamorig:Hips", -1, XMFLOAT3(0, 1.0f, 0));
    k.add("mixamorig:Head", 0, XMFLOAT3(0, 0.6f, 0));
    const float seg = 0.06f;
    k.add("hair_00_0", 1, XMFLOAT3(0, 0.05f, -0.08f));          // 頭の後ろ(-z側)
    for (int i = 1; i < 5; ++i) { char n[32]; snprintf(n, 32, "hair_00_%d", i); k.add(n, 1 + i, XMFLOAT3(0, -seg, 0)); }
    k.add("hair_01_0", 1, XMFLOAT3(0.08f, 0.05f, 0.0f));         // 頭の右横(+x側)
    for (int i = 1; i < 5; ++i) { char n[32]; snprintf(n, 32, "hair_01_%d", i); k.add(n, 6 + i, XMFLOAT3(0, -seg, 0)); }
    k.pose.assign(k.names.size(), XMFLOAT4(0, 0, 0, 1));
    return k;
}

static float Deg(float r) { return r * 180.0f / 3.14159265f; }

// 1ステップ: 髪の物理を進めて出力回転をスケルトンへ反映
static void StepFrame(HairSway& hs, Skel& sk, const XMMATRIX& world, float dt) {
    std::vector<XMFLOAT4X4> g; sk.globals(g);
    hs.Step(dt, world, g);
    for (const auto& b : hs.Bones()) sk.pose[b.node] = b.rot;
}
static float MaxTipAngle(const HairSway& hs, int chainFirstNode) {
    float m = 0; for (const auto& b : hs.Bones()) if (b.node >= chainFirstNode && b.node < chainFirstNode + 5) m = (std::max)(m, std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]));
    return m;
}


// 実モデル(dump_nodes.py で書き出したノード情報)で Init と動作を確認する
static int RealMode(const char* path, float sc)
{
    FILE* f = fopen(path, "r");
    if (!f) { printf("cannot open %s\n", path); return 1; }
    int n = 0, meshNode = -1;
    fscanf(f, "%d %d", &n, &meshNode);
    std::vector<int> order(n);
    for (int& o : order) fscanf(f, "%d", &o);
    std::vector<std::string> names(n); std::vector<int> parent(n);
    std::vector<XMFLOAT3> T(n), S(n); std::vector<XMFLOAT4> R(n);
    for (int i = 0; i < n; ++i) {
        char nm[128];
        fscanf(f, "%127s %d %f %f %f %f %f %f %f %f %f %f", nm, &parent[i], &T[i].x, &T[i].y, &T[i].z, &R[i].x, &R[i].y, &R[i].z, &R[i].w, &S[i].x, &S[i].y, &S[i].z);
        names[i] = nm;
    }
    fclose(f);
    HairSway hs;
    const bool ok = hs.Init(names, parent, T, R, S, order, meshNode);
    printf("real model: nodes %d, Init %s, hair bones %d (expect 90)\n", n, ok ? "OK" : "FAILED", (int)hs.Bones().size());
    if (!ok) return 1;

    // 実行時と同じ手順でグローバル行列(メッシュ空間)を作る
    std::vector<XMFLOAT4> pose = R;
    auto globals = [&](std::vector<XMFLOAT4X4>& out) {
        std::vector<XMMATRIX> G(n); out.resize(n);
        for (int i : order) {
            XMMATRIX l = XMMatrixScalingFromVector(XMLoadFloat3(&S[i])) * XMMatrixRotationQuaternion(XMLoadFloat4(&pose[i])) * XMMatrixTranslationFromVector(XMLoadFloat3(&T[i]));
            G[i] = parent[i] >= 0 ? l * G[parent[i]] : l;
        }
        const XMMATRIX inv = XMMatrixInverse(nullptr, G[meshNode]);
        for (int i = 0; i < n; ++i) XMStoreFloat4x4(&out[i], G[i] * inv);
    };
    std::vector<XMFLOAT4X4> g; globals(g);
    // 各束の外向き軸(メッシュ空間)と根元の位置を表示。頭の後ろの束は +z(Z反転後)、左右の束は ±x を向くはず
    int printed = 0; int back = 0, backOK = 0;
    const XMFLOAT4X4& gh = g[(int)(std::find(names.begin(), names.end(), "mixamorig:Head") - names.begin())];
    for (const auto& b : hs.Bones()) {
        if (b.level != 1) continue;
        XMMATRIX Mp = XMLoadFloat4x4(&g[b.parent]); Mp.r[3] = XMVectorSet(0, 0, 0, 1);
        XMFLOAT3 r; XMStoreFloat3(&r, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&b.rAxis), Mp)));
        XMFLOAT3 d; XMStoreFloat3(&d, XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&b.dRest), Mp)));
        const XMFLOAT4X4& gn = g[b.node];
        const float dx = gn._41 - gh._41, dz = gn._43 - gh._43;
        if (printed++ < 18) printf("  %-10s pos rel head (%.1f, %.1f, %.1f)  outward(mesh) (%.2f, %.2f, %.2f)  down(mesh) (%.2f, %.2f, %.2f)\n", names[b.node].c_str(), dx, gn._42 - gh._42, dz, r.x, r.y, r.z, d.x, d.y, d.z);
        // 外向き軸は「頭→その束」の水平方向と同じ向きのはず
        const float hl = std::sqrt(dx * dx + dz * dz), dot = (r.x * dx + r.z * dz) / (std::max)(hl, 1e-6f);
        ++back; if (dot > 0.5f) ++backOK;   // 毛束が斜めなら外向き軸も毛束に直交するよう傾くので、水平方向と大きく食い違わなければよい
    }
    printf("real model: outward axis matches head->chain direction for %d / %d chains\n", backOK, back);
    if (backOK != back) { ++g_fail; printf("  FAIL: outward axes inconsistent\n"); }

    // 前進→停止の動き(ワールドスケールはモデル身長1.6mになる値: 引数2)
    const float dt = 1.0f / 60.0f;
    float z = 0, vz = 0, peak = 0, peakIn = 0;
    for (int fr = 0; fr < 240; ++fr) {
        vz += ((fr >= 30 && fr < 60) ? 3.0f : 0.0f) * dt; z += vz * dt; if (fr == 60) vz = 0;
        globals(g);
        hs.Step(dt, XMMatrixScaling(sc, sc, sc) * XMMatrixTranslation(0, 0, z), g);
        for (const auto& b : hs.Bones()) pose[b.node] = b.rot;
        for (const auto& b : hs.Bones()) { const float a = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]); peak = (std::max)(peak, a); peakIn = (std::max)(peakIn, -b.th[0]); }
    }
    float rest = 0; for (const auto& b : hs.Bones()) rest = (std::max)(rest, std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]));
    printf("real model: forward/back accel 3m/s^2: peak angle %.2f deg, peak inward %.2f deg, after 3 s %.3f deg\n", Deg(peak), Deg(peakIn), Deg(rest));
    CHECK(peak > 0.0f, "no motion on real model");
    CHECK(Deg(peakIn) <= C_IN_LIMIT + 0.05f, "inward limit exceeded on real model");
    CHECK(Deg(rest) < 1.0f, "did not settle on real model");
    return g_fail ? 1 : 0;
}

int main(int argc, char** argv)
{
    if (argc > 1) { printf("== hair_sway real-model test ==\n"); int r = RealMode(argv[1], argc > 2 ? (float)atof(argv[2]) : 0.016f); printf(r ? "== FAILED ==\n" : "== PASSED ==\n"); return r; }
    namespace C = Constants::HairSway;
    const float dt = 1.0f / 60.0f;
    printf("== hair_sway test ==\n");

    // --- 構成 ---
    Skel sk = MakeSkel();
    HairSway hs;
    bool ok = hs.Init(sk.names, sk.parent, sk.t, sk.r, sk.s, sk.order, -1);
    CHECK(ok, "Init failed");
    CHECK(hs.Bones().size() == 10, "bones %d (want 10)", (int)hs.Bones().size());
    const auto& b0 = hs.Bones()[1];   // 束0の段1
    CHECK(b0.rAxis.z < -0.9f, "chain0 outward axis should be -z (back of head), got (%.2f,%.2f,%.2f)", b0.rAxis.x, b0.rAxis.y, b0.rAxis.z);
    const auto& b1 = hs.Bones()[6];   // 束1の段1
    CHECK(b1.rAxis.x > 0.9f, "chain1 outward axis should be +x, got (%.2f,%.2f,%.2f)", b1.rAxis.x, b1.rAxis.y, b1.rAxis.z);
    CHECK(hs.Bones()[0].ratio == 0.0f, "root ratio must be 0");
    printf("1) init: %d bones, axes OK\n", (int)hs.Bones().size());

    // --- 静止: 動かさなければ角度は0のまま ---
    XMMATRIX W = XMMatrixScaling(0.016f, 0.016f, 0.016f) * XMMatrixIdentity();   // モデル空間→ワールド(スケール込み)
    W = XMMatrixScaling(1, 1, 1);
    for (int i = 0; i < 300; ++i) StepFrame(hs, sk, W, dt);
    CHECK(MaxTipAngle(hs, 2) < 1e-4f, "rest drift %.6f", MaxTipAngle(hs, 2));
    printf("2) rest: max angle %.5f deg\n", Deg(MaxTipAngle(hs, 2)));

    // --- 体が後ろ(+z)へ加速 → 髪は遅れて外向き(-z)へ。向き(符号)と上限を確認 ---
    hs.Reset(); sk.pose.assign(sk.names.size(), XMFLOAT4(0, 0, 0, 1));
    float z = 0, vz = 0, peakOut = 0;
    for (int f = 0; f < 600; ++f) {
        const float a = (f >= 30 && f < 60) ? 1.0f : 0.0f;   // 0.5秒間 1m/s^2
        vz += a * dt; z += vz * dt; if (f == 60) vz = 0;
        StepFrame(hs, sk, XMMatrixTranslation(0, 0, z), dt);
        peakOut = (std::max)(peakOut, hs.Bones()[4].th[0]);
    }
    printf("3) accel +z 1m/s^2: peak tip outward angle %.2f deg (limit %.1f)\n", Deg(peakOut), C::MAX_ANGLE_OUT_DEG);
    CHECK(peakOut > 0.5f * 3.14159f / 180.0f, "hair should lag outward (peak %.3f deg)", Deg(peakOut));
    CHECK(Deg(peakOut) <= C::MAX_ANGLE_OUT_DEG + 0.05f, "out limit exceeded: %.2f", Deg(peakOut));

    // --- 止まったら元へ戻る ---
    for (int f = 0; f < 600; ++f) StepFrame(hs, sk, XMMatrixTranslation(0, 0, z), dt);
    CHECK(MaxTipAngle(hs, 2) < 0.2f * 3.14159f / 180.0f, "did not settle: %.3f deg", Deg(MaxTipAngle(hs, 2)));
    printf("4) settle after stop: %.3f deg\n", Deg(MaxTipAngle(hs, 2)));

    // --- 体が前(-z)へ強く加速 → 髪は体側(内向き)へ押されるが上限で止まる ---
    hs.Reset(); sk.pose.assign(sk.names.size(), XMFLOAT4(0, 0, 0, 1));
    z = 0; vz = 0; float peakIn = 0;
    for (int f = 0; f < 300; ++f) {
        const float a = (f >= 30 && f < 90) ? -20.0f : 0.0f;
        vz += a * dt; z += vz * dt; if (f == 90) vz = 0;
        StepFrame(hs, sk, XMMatrixTranslation(0, 0, z), dt);
        peakIn = (std::max)(peakIn, -hs.Bones()[4].th[0]);
    }
    printf("5) accel -z 20m/s^2: peak tip inward angle %.2f deg (limit %.1f)\n", Deg(peakIn), C::MAX_ANGLE_IN_DEG);
    CHECK(Deg(peakIn) <= C::MAX_ANGLE_IN_DEG + 0.05f, "in limit exceeded: %.2f", Deg(peakIn));
    CHECK(Deg(peakIn) > 0.5f * C::MAX_ANGLE_IN_DEG, "inward push should reach the limit (%.2f)", Deg(peakIn));

    // --- 極端な入力(ランダムな位置ワープ・回転・スケール変動)で破綻しない・上限を超えない ---
    hs.Reset(); sk.pose.assign(sk.names.size(), XMFLOAT4(0, 0, 0, 1));
    srand(7);
    float worstOver = 0, worstQ = 0; bool bad = false;
    for (int f = 0; f < 60000; ++f) {
        const float rx = (rand() / (float)RAND_MAX - 0.5f) * 20.0f, rz = (rand() / (float)RAND_MAX - 0.5f) * 20.0f;
        const float yaw = (rand() / (float)RAND_MAX) * 6.28f, pitch = (rand() / (float)RAND_MAX - 0.5f) * 1.5f;
        const float sc = 0.5f + (rand() / (float)RAND_MAX) * 1.5f;
        XMMATRIX w = XMMatrixScaling(sc, sc, sc) * XMMatrixRotationRollPitchYaw(pitch, yaw, 0) * XMMatrixTranslation(rx, 0, rz);
        StepFrame(hs, sk, w, (f % 7 == 0) ? 0.2f : dt);   // たまに大きなdt(フレーム落ち)
        for (const auto& b : hs.Bones()) {
            const float n = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]);
            const float lim = b.ratio * HairSway::AllowedAngle(b.th[0], b.th[1]);
            worstOver = (std::max)(worstOver, n - lim);
            const float ql = std::sqrt(b.rot.x * b.rot.x + b.rot.y * b.rot.y + b.rot.z * b.rot.z + b.rot.w * b.rot.w);
            worstQ = (std::max)(worstQ, std::fabs(ql - 1.0f));
            if (!std::isfinite(n) || !std::isfinite(ql)) bad = true;
        }
    }
    printf("6) 60000 random extreme frames: NaN=%s, worst angle over limit %.2e rad, worst |q|-1 %.2e\n", bad ? "YES" : "no", worstOver, worstQ);
    CHECK(!bad, "NaN/Inf detected");
    CHECK(worstOver < 1e-4f, "limit exceeded by %.6f rad", worstOver);
    CHECK(worstQ < 1e-3f, "quaternion not normalized");

    // --- 出力クォータニオンが dRest を目標方向へ回すか(符号・向きの確認) ---
    hs.Reset(); sk.pose.assign(sk.names.size(), XMFLOAT4(0, 0, 0, 1));
    z = 0; vz = 0;
    for (int f = 0; f < 45; ++f) { vz += ((f >= 20) ? 1.0f : 0.0f) * dt; z += vz * dt; StepFrame(hs, sk, XMMatrixTranslation(0, 0, z), dt); }
    float worstDir = 0;
    for (const auto& b : hs.Bones()) {
        if (b.ratio <= 0) continue;
        const float al = std::sqrt(b.th[0] * b.th[0] + b.th[1] * b.th[1]);
        if (al < 1e-5f) continue;
        XMVECTOR m = XMVectorScale(XMVectorAdd(XMVectorScale(XMLoadFloat3(&b.rAxis), b.th[0]), XMVectorScale(XMLoadFloat3(&b.tAxis), b.th[1])), 1.0f / al);
        XMVECTOR want = XMVectorAdd(XMVectorScale(XMLoadFloat3(&b.dRest), std::cos(al)), XMVectorScale(m, std::sin(al)));
        XMVECTOR got = XMVector3TransformNormal(XMLoadFloat3(&b.dRest), XMMatrixRotationQuaternion(XMLoadFloat4(&b.rot)));
        worstDir = (std::max)(worstDir, XMVectorGetX(XMVector3Length(XMVectorSubtract(want, got))));
    }
    printf("7) quaternion maps rest direction to target: max error %.2e\n", worstDir);
    CHECK(worstDir < 1e-4f, "quaternion direction mismatch %.6f", worstDir);

    // --- 横向き: 束1(右横=+x)は体が+x方向へ動くと内向き、-x方向へ動くと外向き ---
    hs.Reset(); sk.pose.assign(sk.names.size(), XMFLOAT4(0, 0, 0, 1));
    float x = 0, vx = 0, pk = 0;
    for (int f = 0; f < 120; ++f) { vx += ((f >= 20 && f < 40) ? -2.0f : 0.0f) * dt; x += vx * dt; StepFrame(hs, sk, XMMatrixTranslation(x, 0, 0), dt); pk = (std::max)(pk, hs.Bones()[9].th[0]); }
    printf("8) chain1 (+x side) body moves -x: peak outward %.2f deg\n", Deg(pk));
    CHECK(pk > 0.3f * 3.14159f / 180.0f, "side chain should swing outward");

    printf(g_fail ? "== FAILED (%d) ==\n" : "== ALL PASSED ==\n", g_fail);
    return g_fail ? 1 : 0;
}
