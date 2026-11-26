// barrier_ps.hlsl
// ガードのバリア専用ピクセルシェーダー（球メッシュ用）
//   ・縁ほど強く光るフレネル + 六角形ハニカム（辺が光り、セルが順に明滅）
//   ・ガード開始の衝撃波: 上から下へ走る光の輪と、広がって消える外殻（Specular.z=1）
//   ・パリィ中は色が白寄りになり、セルが強く瞬く
// パラメータはマテリアルの空きフィールドで渡す。
//   Diffuse.a=全体の濃さ / Specular.x=開始からの進行(0〜1, 1以上で無し) / Specular.y=出現フェード
//   Specular.z=0:本体 1:衝撃波の外殻 / Emission.rgb=色 / Shininess=経過秒 / RimPower=パリィ(0/1)

struct MATERIAL_BARRIER {
    float4 Ambient;
    float4 Diffuse;
    float4 Specular;
    float4 Emission;
    float  Shininess;
    bool   TextureEnable;
    float  RimPower;
    float  Dummy;
};
cbuffer MaterialBuffer : register(b3) { MATERIAL_BARRIER Material; }

cbuffer LightBuffer : register(b4) {
    int4   LightEnablePacked;
    float4 LightDirection;
    float4 LightDiffuse;
    float4 LightAmbient;
    float4 CameraPosition;
    float4 FogColor;
    float  FogStart;
    float  FogEnd;
    float2 FogDummy;
}

struct PS_INPUT {
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

static const float TWO_PI = 6.28318530718f;
static const float CELLS  = 10.0f;   // 赤道を一周する六角形の数（整数にして継ぎ目を消す）

float Hash(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

// 六角形グリッド。xy=セル中心からの位置, zw=セルID。辺からの距離は HexEdge で求める
float4 HexCoords(float2 uv)
{
    const float2 r = float2(1.0f, 1.7320508f);
    const float2 h = r * 0.5f;
    float2 a = (uv - r * floor(uv / r)) - h;   // fmodは負数で符号が反転するため floor で剰余
    float2 b = ((uv - h) - r * floor((uv - h) / r)) - h;
    float2 gv = (dot(a, a) < dot(b, b)) ? a : b;
    return float4(gv, uv - gv);
}

float HexEdge(float2 gv)   // 辺で0、中心で約0.5
{
    float2 q = abs(gv);
    return 0.5f - max(dot(q, normalize(float2(1.0f, 1.7320508f))), q.x);
}

float4 main(PS_INPUT input) : SV_TARGET
{
    float t      = Material.Shininess;
    float intro  = Material.Specular.x;
    float fade   = Material.Specular.y;
    float parry  = Material.RimPower;
    float3 col   = Material.Emission.rgb;

    float3 n = normalize(input.Normal);
    float3 v = normalize(CameraPosition.xyz - input.WorldPos);
    float  ndv = abs(dot(n, v));
    float  fres = pow(1.0f - ndv, 2.5f);

    // --- 衝撃波の外殻: 縁だけが光って広がり、消える ---
    if (Material.Specular.z > 0.5f) {
        float a = fres * 1.3f + 0.05f;
        return float4(lerp(col, 1.0f.xxx, 0.5f), saturate(a) * Material.Diffuse.a * fade);
    }

    // --- 六角形ハニカム ---
    float2 huv = float2(atan2(n.x, n.z) / TWO_PI * CELLS, asin(clamp(n.y, -1.0f, 1.0f)) / (TWO_PI / CELLS));
    float4 hc  = HexCoords(huv);
    float  edge = HexEdge(hc.xy);
    float  line1 = smoothstep(0.07f, 0.0f, edge);                // 辺の光（細い）
    float  glow  = smoothstep(0.20f, 0.0f, edge) * 0.35f;         // 辺のにじみ
    float  seed  = Hash(hc.zw);
    float  tw    = frac(seed + t * (0.25f + parry * 0.6f));       // セルごとの明滅
    float  cell  = pow(saturate(1.0f - tw * 2.2f), 2.0f) * (0.45f + 0.5f * parry);

    // --- 開始の光の輪: 上から下へ走る ---
    float ring = 0.0f;
    if (intro < 1.0f) {
        float y = n.y;
        float pos = lerp(1.2f, -1.2f, intro);
        ring = exp(-(y - pos) * (y - pos) / 0.012f) * (1.0f - intro);
    }

    float body  = line1 * 0.85f + glow + cell * 0.55f;
    float alpha = fres * 0.55f + body * (0.35f + 0.65f * fres) + 0.05f + ring * 1.2f;
    float3 rgb  = lerp(col, 1.0f.xxx, saturate(line1 * 0.35f + ring * 0.6f + parry * 0.3f + fres * 0.2f));
    rgb *= 1.0f + 0.5f * saturate(line1 + ring);
    return float4(rgb, saturate(alpha) * Material.Diffuse.a * fade);
}
