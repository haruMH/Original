#include "splash_system.h"
#include "renderer.h"
#include "beach.h"
#include <vector>
#include <cmath>
#include <algorithm>

using namespace DirectX;

namespace {
    const float DT          = 1.0f / 60.0f;
    const float GRAVITY     = 14.0f;
    const int   MAX_SPLASH  = 12;
    const int   MAX_DROPS   = 512;
    const int   MAX_PUFFS   = 96;
    const float SPLASH_LIFE = 1.8f;

    // 水柱・王冠・水の筋の分割数
    const int COL_SEG = 16, COL_RING = 28;
    const int CROWN_SEG = 36, CROWN_RING = 8;
    const int JET_SEG = 8, JET_RING = 14;

    // 水の筋の形(根元から先端までの 横の距離 / 立ち上がりの高さ)。急 / 中 / 寝た筋
    const int JET_KINDS = 3;
    const float JET_REACH[JET_KINDS] = { 0.35f, 0.75f, 1.15f };
    const float JET_RISE[JET_KINDS]  = { 1.15f, 0.80f, 0.40f };

    // splash_ps.hlsl の Shininess で渡す種類
    const float MODE_DROP = 0.0f, MODE_MIST = 1.0f, MODE_COLUMN = 2.0f, MODE_CROWN = 3.0f, MODE_JET = 4.0f;

    struct Drop  { XMFLOAT3 p{}, v{}; float size = 0, life = 0, maxLife = 1; bool active = false; };
    struct Puff  { XMFLOAT3 p{}, v{}; float size = 0, grow = 0, life = 0, maxLife = 1, seed = 0; bool active = false; };
    struct Burst { XMFLOAT3 pos{}; float age = 0, power = 1, seed = 0; bool active = false; };

    Drop  s_Drops[MAX_DROPS];
    Puff  s_Puffs[MAX_PUFFS];
    Burst s_Bursts[MAX_SPLASH];
    int   s_DropNext = 0, s_PuffNext = 0, s_BurstNext = 0;

    ID3D11Buffer*            s_QuadVB   = nullptr;
    ID3D11Buffer*            s_ColumnVB = nullptr;
    ID3D11Buffer*            s_CrownVB  = nullptr;
    ID3D11Buffer*            s_JetVB[JET_KINDS] = {};
    int                      s_ColumnCount = 0, s_CrownCount = 0, s_JetCount = 0;
    ID3D11VertexShader*      s_VS = nullptr;
    ID3D11PixelShader*       s_PS = nullptr;
    ID3D11InputLayout*       s_IL = nullptr;
    ID3D11DepthStencilState* s_Depth = nullptr;       // テストON・書き込みOFF
    ID3D11RasterizerState*   s_NoCull = nullptr;      // 水柱・王冠は裏側も見える
    bool                     s_Ready = false;

    unsigned s_Seed = 777u;
    float Rand01()
    {
        s_Seed = s_Seed * 1664525u + 1013904223u;
        return (float)((s_Seed >> 8) & 0xffff) / 65535.0f;
    }
    float RandS() { return Rand01() * 2.0f - 1.0f; }

    // 描画側で個体ごとのばらつきを決める用(同じ入力なら同じ値)
    float Hash1(float x)
    {
        const float s = sinf(x * 12.9898f) * 43758.5453f;
        return s - floorf(s);
    }

    VERTEX_3D MakeVertex(const XMFLOAT3& p, const XMFLOAT3& n, float u, float v)
    {
        VERTEX_3D vt{};
        vt.Position = p;
        vt.Normal = n;
        vt.Diffuse = XMFLOAT4(1, 1, 1, 1);
        vt.TexCoord = XMFLOAT2(u, v);
        vt.Tangent = XMFLOAT3(1, 0, 0);
        return vt;
    }

    XMFLOAT3 Norm(float x, float y, float z)
    {
        const float l = sqrtf(x * x + y * y + z * z) + 1e-6f;
        return XMFLOAT3(x / l, y / l, z / l);
    }

    ID3D11Buffer* CreateVB(ID3D11Device* dev, const std::vector<VERTEX_3D>& v)
    {
        D3D11_BUFFER_DESC bd{};
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.ByteWidth = (UINT)(sizeof(VERTEX_3D) * v.size());
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA sd{};
        sd.pSysMem = v.data();
        ID3D11Buffer* buf = nullptr;
        dev->CreateBuffer(&bd, &sd, &buf);
        return buf;
    }

    // 縦(ring)×横(seg)の筒状メッシュ。radius(v), height(v) は高さ0〜1の関数
    template <typename FR, typename FY, typename FN>
    std::vector<VERTEX_3D> BuildTube(int seg, int ring, FR radius, FY height, FN normalY)
    {
        std::vector<VERTEX_3D> out;
        out.reserve((size_t)seg * ring * 6);
        auto vert = [&](int si, int ri) {
            const float u = (float)si / (float)seg, v = (float)ri / (float)ring;
            const float a = XM_2PI * u;
            const float r = radius(v);
            const float ny = normalY(v);
            return MakeVertex(XMFLOAT3(cosf(a) * r, height(v), sinf(a) * r), Norm(cosf(a), ny, sinf(a)), u, v);
        };
        for (int ri = 0; ri < ring; ++ri) {
            for (int si = 0; si < seg; ++si) {
                const VERTEX_3D a = vert(si, ri), b = vert(si + 1, ri), c = vert(si, ri + 1), d = vert(si + 1, ri + 1);
                out.push_back(a); out.push_back(c); out.push_back(b);
                out.push_back(b); out.push_back(c); out.push_back(d);
            }
        }
        return out;
    }

    // 水柱の半径(0〜0.5): 根元で裾野のように広がり、細い首を経て、先端近くで丸く膨らんで閉じる
    float ColumnRadius(float v)
    {
        const float bx = (v - 0.74f) / 0.14f;
        float r = 0.28f + 0.90f * expf(-7.0f * v) + 0.22f * expf(-bx * bx);
        if (v > 0.88f) {
            const float k = (v - 0.88f) / 0.12f;
            r *= sqrtf((std::max)(0.0f, 1.0f - k * k));
        }
        return 0.5f * r / 1.18f;
    }

    // 水の筋: XY 平面で +x 方向へ弧を描いて伸びる、先が尖った管。根元(v=0)から先端(v=1)
    std::vector<VERTEX_3D> BuildJet(float reach, float rise)
    {
        std::vector<VERTEX_3D> out;
        out.reserve((size_t)JET_SEG * JET_RING * 6);
        auto vert = [&](int si, int ri) {
            const float u = (float)si / (float)JET_SEG, v = (float)ri / (float)JET_RING;
            const float a = XM_2PI * u;
            const float px = reach * v, py = rise * v * (2.3f - 1.3f * v);
            const float tx = reach, ty = rise * (2.3f - 2.6f * v);
            const float tl = sqrtf(tx * tx + ty * ty) + 1e-6f;
            const float r = 0.085f * powf((std::max)(0.0f, 1.0f - v), 0.65f);
            const float nx = -(ty / tl) * cosf(a), ny = (tx / tl) * cosf(a), nz = sinf(a);
            return MakeVertex(XMFLOAT3(px + nx * r, py + ny * r, nz * r), Norm(nx, ny, nz), u, v);
        };
        for (int ri = 0; ri < JET_RING; ++ri) {
            for (int si = 0; si < JET_SEG; ++si) {
                const VERTEX_3D a = vert(si, ri), b = vert(si + 1, ri), c = vert(si, ri + 1), d = vert(si + 1, ri + 1);
                out.push_back(a); out.push_back(c); out.push_back(b);
                out.push_back(b); out.push_back(c); out.push_back(d);
            }
        }
        return out;
    }

    void SetMat(float mode, float alpha, float progress, float seed, const XMFLOAT3& tint, float extra = 0.0f)
    {
        MATERIAL m;
        ZeroMemory(&m, sizeof(m));
        m.Diffuse = XMFLOAT4(tint.x, tint.y, tint.z, alpha);
        m.Specular = XMFLOAT4(progress, seed, extra, 0.0f);
        m.Shininess = mode;
        m.TextureEnable = FALSE;
        Renderer::SetMaterial(m);
    }

    void AddDrop(const XMFLOAT3& p, const XMFLOAT3& v, float size, float life)
    {
        Drop& d = s_Drops[s_DropNext];
        s_DropNext = (s_DropNext + 1) % MAX_DROPS;
        d.p = p; d.v = v; d.size = size; d.life = d.maxLife = life; d.active = true;
    }

    void AddPuff(const XMFLOAT3& p, const XMFLOAT3& v, float size, float grow, float life)
    {
        Puff& f = s_Puffs[s_PuffNext];
        s_PuffNext = (s_PuffNext + 1) % MAX_PUFFS;
        f.p = p; f.v = v; f.size = size; f.grow = grow; f.life = f.maxLife = life; f.seed = Rand01(); f.active = true;
    }

    float EaseOut3(float t) { const float u = 1.0f - std::clamp(t, 0.0f, 1.0f); return 1.0f - u * u * u; }
}

// =================================================================
// 初期化 / 終了
// =================================================================
bool SplashSystem::Init()
{
    if (s_Ready) return true;
    ID3D11Device* dev = Renderer::GetDevice();
    if (!dev) return false;

    // 板(しずく・霧): XY平面、中心原点。uv は左上(0,0)
    {
        std::vector<VERTEX_3D> q = {
            MakeVertex(XMFLOAT3(-0.5f,  0.5f, 0.0f), XMFLOAT3(0, 0, -1), 0.0f, 0.0f),
            MakeVertex(XMFLOAT3( 0.5f, -0.5f, 0.0f), XMFLOAT3(0, 0, -1), 1.0f, 1.0f),
            MakeVertex(XMFLOAT3(-0.5f, -0.5f, 0.0f), XMFLOAT3(0, 0, -1), 0.0f, 1.0f),
            MakeVertex(XMFLOAT3(-0.5f,  0.5f, 0.0f), XMFLOAT3(0, 0, -1), 0.0f, 0.0f),
            MakeVertex(XMFLOAT3( 0.5f,  0.5f, 0.0f), XMFLOAT3(0, 0, -1), 1.0f, 0.0f),
            MakeVertex(XMFLOAT3( 0.5f, -0.5f, 0.0f), XMFLOAT3(0, 0, -1), 1.0f, 1.0f),
        };
        s_QuadVB = CreateVB(dev, q);
    }

    // 水柱: 根元は裾野のように広く、首が細く、先端近くで丸く膨らむ（直径1・高さ1。描くときに伸ばす）
    {
        auto verts = BuildTube(COL_SEG, COL_RING,
            [](float v) { return ColumnRadius(v); },
            [](float v) { return v; },
            [](float v) {
                const float e = 0.01f;
                const float d = (ColumnRadius(v + e) - ColumnRadius(v - e)) / (2.0f * e);
                return std::clamp(-d * 0.45f, -3.0f, 3.0f);    // 横:縦のスケール比(おおよそ 0.45)ぶん傾ける
            });
        s_ColumnCount = (int)verts.size();
        s_ColumnVB = CreateVB(dev, verts);
    }

    // 王冠: 外へ反って広がる薄い環（外側の半径1・高さ約0.5。縁のギザギザはピクセルシェーダーで切り抜く）
    {
        auto verts = BuildTube(CROWN_SEG, CROWN_RING,
            [](float v) { return 0.55f + 0.45f * v; },
            [](float v) { return 0.9f * v * (1.0f - 0.45f * v); },
            [](float) { return 0.9f; });
        s_CrownCount = (int)verts.size();
        s_CrownVB = CreateVB(dev, verts);
    }

    // 水の筋 3種(急 / 中 / 寝た)
    for (int k = 0; k < JET_KINDS; ++k) {
        auto verts = BuildJet(JET_REACH[k], JET_RISE[k]);
        s_JetCount = (int)verts.size();
        s_JetVB[k] = CreateVB(dev, verts);
    }

    Renderer::CreateVertexShader(&s_VS, &s_IL, Renderer::ResolveShaderPath("vertexShader.cso").c_str());
    Renderer::CreatePixelShader(&s_PS, Renderer::ResolveShaderPath("splash_ps.cso").c_str());

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    dev->CreateDepthStencilState(&dsd, &s_Depth);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    dev->CreateRasterizerState(&rd, &s_NoCull);

    s_Ready = s_QuadVB && s_ColumnVB && s_CrownVB && s_JetVB[0] && s_JetVB[1] && s_JetVB[2]
              && s_VS && s_PS && s_IL && s_Depth && s_NoCull;
    Clear();
    return s_Ready;
}

void SplashSystem::Uninit()
{
    auto rel = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    rel(s_QuadVB); rel(s_ColumnVB); rel(s_CrownVB);
    for (int k = 0; k < JET_KINDS; ++k) rel(s_JetVB[k]);
    rel(s_VS); rel(s_PS); rel(s_IL);
    rel(s_Depth); rel(s_NoCull);
    s_Ready = false;
}

void SplashSystem::Clear()
{
    for (Drop& d : s_Drops) d.active = false;
    for (Puff& f : s_Puffs) f.active = false;
    for (Burst& b : s_Bursts) b.active = false;
}

// =================================================================
// 着水
// =================================================================
void SplashSystem::Spawn(float x, float z, float power)
{
    const float waterY = Beach::WaterHeight(x, z);
    Beach::AddRipple(x, z);

    Burst& b = s_Bursts[s_BurstNext];
    s_BurstNext = (s_BurstNext + 1) % MAX_SPLASH;
    b.pos = XMFLOAT3(x, waterY, z);
    b.age = 0.0f;
    b.power = power;
    b.seed = Rand01() * 10.0f;
    b.active = true;

    // しずく: 水柱から上へ飛ぶもの / 王冠から外へ飛ぶもの / 大粒(ゆっくり弧を描く)
    const int n = (int)(36.0f + 22.0f * power);
    for (int i = 0; i < n; ++i) {
        const int kind = i % 6;
        if (kind < 3) {
            const XMFLOAT3 p(x + 0.25f * RandS(), waterY + 0.1f, z + 0.25f * RandS());
            const XMFLOAT3 v(RandS() * 1.8f, (5.0f + 4.5f * Rand01()) * (0.7f + 0.3f * power), RandS() * 1.8f);
            AddDrop(p, v, (0.10f + 0.12f * Rand01()) * (0.8f + 0.3f * power), 1.4f);
        } else if (kind < 5) {
            const float a = XM_2PI * Rand01();
            const float sp = (2.5f + 2.2f * Rand01()) * sqrtf(power);
            AddDrop(XMFLOAT3(x, waterY + 0.1f, z), XMFLOAT3(cosf(a) * sp, 3.0f + 2.5f * Rand01(), sinf(a) * sp),
                    (0.09f + 0.10f * Rand01()) * (0.8f + 0.3f * power), 1.2f);
        } else {
            const float a = XM_2PI * Rand01();
            const float sp = (1.6f + 1.6f * Rand01()) * sqrtf(power);
            AddDrop(XMFLOAT3(x + 0.2f * RandS(), waterY + 0.15f, z + 0.2f * RandS()),
                    XMFLOAT3(cosf(a) * sp, 4.2f + 3.0f * Rand01(), sinf(a) * sp),
                    (0.24f + 0.18f * Rand01()) * (0.8f + 0.3f * power), 1.5f);
        }
    }

    // 霧状のしぶき: 柱の上に5つ + 水面を這って広がる輪(7つ)
    for (int i = 0; i < 5; ++i) {
        AddPuff(XMFLOAT3(x + 0.4f * RandS(), waterY + 0.3f, z + 0.4f * RandS()),
                XMFLOAT3(RandS() * 0.8f, 0.8f + 0.8f * Rand01(), RandS() * 0.8f),
                0.7f * (0.8f + 0.3f * power), 1.4f * power, 0.9f + 0.4f * Rand01());
    }
    for (int i = 0; i < 7; ++i) {
        const float a = XM_2PI * ((float)i + Rand01()) / 7.0f;
        const float sp = (1.3f + 0.9f * Rand01()) * (0.7f + 0.4f * power);
        AddPuff(XMFLOAT3(x + cosf(a) * 0.3f, waterY + 0.2f, z + sinf(a) * 0.3f),
                XMFLOAT3(cosf(a) * sp, 0.3f + 0.3f * Rand01(), sinf(a) * sp),
                0.9f * (0.8f + 0.3f * power), 1.5f * power, 1.0f + 0.4f * Rand01());
    }
}

// =================================================================
// 更新
// =================================================================
void SplashSystem::Update()
{
    for (Burst& b : s_Bursts) {
        if (!b.active) continue;
        b.age += DT;
        if (b.age > SPLASH_LIFE) b.active = false;
    }
    for (Drop& d : s_Drops) {
        if (!d.active) continue;
        d.life -= DT;
        d.v.y -= GRAVITY * DT;
        d.p.x += d.v.x * DT; d.p.y += d.v.y * DT; d.p.z += d.v.z * DT;
        if (d.life <= 0.0f || (d.v.y < 0.0f && d.p.y < Beach::WaterHeight(d.p.x, d.p.z))) d.active = false;
    }
    for (Puff& f : s_Puffs) {
        if (!f.active) continue;
        f.life -= DT;
        f.p.x += f.v.x * DT; f.p.y += f.v.y * DT; f.p.z += f.v.z * DT;
        f.v.x *= 0.95f; f.v.y *= 0.95f; f.v.z *= 0.95f;
        f.size += f.grow * DT;
        if (f.life <= 0.0f) f.active = false;
    }
}

// =================================================================
// 描画
// =================================================================
void SplashSystem::Draw()
{
    if (!s_Ready) return;
    bool any = false;
    for (const Burst& b : s_Bursts) any = any || b.active;
    for (const Drop& d : s_Drops) any = any || d.active;
    for (const Puff& f : s_Puffs) any = any || f.active;
    if (!any) return;

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

    // ビルボード用: カメラの向きの逆回転(右=_11,_21,_31 / 上=_12,_22,_32)
    XMFLOAT4X4 vf;
    XMStoreFloat4x4(&vf, Renderer::GetViewMatrix());
    const XMFLOAT3 right(vf._11, vf._21, vf._31), up(vf._12, vf._22, vf._32);
    const XMMATRIX billboard = XMMatrixSet(
        vf._11, vf._21, vf._31, 0.0f,
        vf._12, vf._22, vf._32, 0.0f,
        vf._13, vf._23, vf._33, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f);

    ctx->IASetInputLayout(s_IL);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(s_VS, nullptr, 0);
    ctx->PSSetShader(s_PS, nullptr, 0);
    ctx->OMSetDepthStencilState(s_Depth, 0);
    ID3D11RasterizerState* oldRS = nullptr;
    ctx->RSGetState(&oldRS);
    ctx->RSSetState(s_NoCull);

    const UINT stride = sizeof(VERTEX_3D), offset = 0;

    // 1. 霧（奥のやわらかい白）
    ctx->IASetVertexBuffers(0, 1, &s_QuadVB, &stride, &offset);
    for (const Puff& f : s_Puffs) {
        if (!f.active) continue;
        const float prog = 1.0f - f.life / f.maxLife;
        const float a = 0.30f * powf(1.0f - prog, 1.5f) * std::clamp(prog / 0.15f, 0.0f, 1.0f);
        if (a <= 0.003f) continue;
        Renderer::SetWorldMatrix(XMMatrixScaling(f.size, f.size, f.size) * billboard * XMMatrixTranslation(f.p.x, f.p.y, f.p.z));
        SetMat(MODE_MIST, a, prog, f.seed, XMFLOAT3(1, 1, 1));
        ctx->Draw(6, 0);
    }

    // 2. 水の筋・水柱・王冠
    for (const Burst& b : s_Bursts) {
        if (!b.active) continue;
        const float a = b.age;
        const float P = b.power;

        // 水の筋: 水面から放射状に弧を描いて伸び、根元から消えて先端だけが飛んでいく
        {
            const int nj = 8 + (int)(3.0f * P);
            for (int i = 0; i < nj; ++i) {
                const float r1 = Hash1(b.seed * 7.1f + (float)i * 3.7f);
                const float r2 = Hash1(b.seed * 3.3f + (float)i * 5.9f + 11.0f);
                const float r3 = Hash1(b.seed * 5.7f + (float)i * 2.3f + 29.0f);
                const float t = a - 0.06f * r2;
                if (t <= 0.0f || t > 1.35f) continue;
                const float yaw = XM_2PI * ((float)i + 0.8f * (r1 - 0.5f)) / (float)nj;
                const float s = (1.1f + 1.0f * r3) * (0.65f + 0.45f * P) * EaseOut3(t / 0.30f);
                const float tail = std::clamp((t - 0.28f) / 0.70f, 0.0f, 1.0f);
                const float alpha = std::clamp((1.35f - t) / 0.45f, 0.0f, 1.0f);
                if (s < 0.02f || alpha < 0.01f) continue;
                const int kind = i % JET_KINDS;
                ctx->IASetVertexBuffers(0, 1, &s_JetVB[kind], &stride, &offset);
                Renderer::SetWorldMatrix(XMMatrixScaling(s, s, s) * XMMatrixTranslation(0.30f, 0.0f, 0.0f) * XMMatrixRotationY(yaw)
                                         * XMMatrixTranslation(b.pos.x, b.pos.y + 0.05f, b.pos.z));
                SetMat(MODE_JET, alpha, t, b.seed + (float)i, XMFLOAT3(1, 1, 1), tail);
                ctx->Draw(s_JetCount, 0);
            }
        }

        // 水柱: 勢いよく伸びてから、縮みながら広がって消える
        {
            const float rise = EaseOut3(a / 0.22f);
            const float fall = std::clamp((a - 0.30f) / 0.65f, 0.0f, 1.0f);
            const float H = 3.0f * (0.55f + 0.45f * P) * rise * (1.0f - fall * fall);
            const float W = (0.70f + 0.40f * P) * (0.75f + 0.35f * rise + 0.35f * fall);
            const float alpha = std::clamp(1.0f - (a - 0.45f) / 0.55f, 0.0f, 1.0f);
            if (H > 0.02f && alpha > 0.01f) {
                ctx->IASetVertexBuffers(0, 1, &s_ColumnVB, &stride, &offset);
                Renderer::SetWorldMatrix(XMMatrixScaling(W, H, W) * XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z));
                SetMat(MODE_COLUMN, alpha, a / SPLASH_LIFE, b.seed, XMFLOAT3(1, 1, 1));
                ctx->Draw(s_ColumnCount, 0);
            }
        }
        // 王冠: 根元から外へ反って広がる
        {
            const float u = std::clamp((a - 0.03f) / 0.8f, 0.0f, 1.0f);
            if (u > 0.0f && u < 1.0f) {
                const float R = (0.45f + 2.0f * sqrtf(u)) * (0.7f + 0.3f * P);
                const float Hc = 1.6f * (0.6f + 0.4f * P) * powf(1.0f - u, 0.7f);
                const float alpha = powf(1.0f - u, 1.0f);
                ctx->IASetVertexBuffers(0, 1, &s_CrownVB, &stride, &offset);
                Renderer::SetWorldMatrix(XMMatrixScaling(R, Hc, R) * XMMatrixTranslation(b.pos.x, b.pos.y, b.pos.z));
                SetMat(MODE_CROWN, alpha, u, b.seed + 3.0f, XMFLOAT3(1, 1, 1));
                ctx->Draw(s_CrownCount, 0);
            }
        }
    }

    // 3. しずく（涙形。進行方向へ引き伸ばす）
    ctx->IASetVertexBuffers(0, 1, &s_QuadVB, &stride, &offset);
    for (const Drop& d : s_Drops) {
        if (!d.active) continue;
        const float vx = d.v.x * right.x + d.v.y * right.y + d.v.z * right.z;
        const float vy = d.v.x * up.x + d.v.y * up.y + d.v.z * up.z;
        const float speed = sqrtf(d.v.x * d.v.x + d.v.y * d.v.y + d.v.z * d.v.z);
        const float stretch = std::clamp(speed * 0.11f, 0.0f, 1.8f);
        const float angle = atan2f(vy, vx);    // 板の横=進行方向(頭は +x 側)
        const float a = std::clamp(d.life / 0.25f, 0.0f, 1.0f);
        Renderer::SetWorldMatrix(XMMatrixScaling(d.size * (1.0f + stretch), d.size * (1.0f - 0.12f * stretch), d.size) * XMMatrixRotationZ(angle) * billboard
                                 * XMMatrixTranslation(d.p.x, d.p.y, d.p.z));
        SetMat(MODE_DROP, a, 0.0f, 0.0f, XMFLOAT3(0.50f, 0.86f, 1.0f));
        ctx->Draw(6, 0);
    }

    ctx->RSSetState(oldRS);
    if (oldRS) oldRS->Release();
    ctx->OMSetDepthStencilState(Renderer::GetDepthStateEnable(), 0);
}
