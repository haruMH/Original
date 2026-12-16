// 帽子用の頂点シェーダー。skinned_vs.hlsl と同じ出力で、走る向きと逆に先端と飾りをなびかせる。
// Params.x > 0 はアウトラインの太さ、Params.yzw は先端のずれ(帽子のモデル座標)
cbuffer WorldBuffer      : register(b0) { matrix World; }
cbuffer ViewBuffer       : register(b1) { matrix View; }
cbuffer ProjectionBuffer : register(b2) { matrix Projection; }
cbuffer ShadowVPBuffer   : register(b5) { matrix LightVP; }
cbuffer BoneBuffer       : register(b8)
{
    float4x4 Bones[160];
    float4   Params;
}

struct VS_INPUT
{
    float3 Position : POSITION;
    float3 Normal   : NORMAL;
    float4 Diffuse  : COLOR;
    float2 TexCoord : TEXCOORD;
    float3 Tangent  : TANGENT;
    uint4  Joints   : BLENDINDICES;
    float4 Weights  : BLENDWEIGHT;
};

struct VS_OUTPUT
{
    float4 Position      : SV_POSITION;
    float3 Normal        : NORMAL;
    float4 Diffuse       : COLOR;
    float2 TexCoord      : TEXCOORD0;
    float3 WorldPos      : TEXCOORD1;
    float4 LightSpacePos : TEXCOORD2;
};

// 右後ろのつばの縮め具合(1で縮めない。小さいほど右後ろのつばが短くなる)。調整はここ
#define BRIM_TRIM_BACK_RIGHT 0.72f

// 以下の範囲は WizardHat.glb の形に合わせた値(高さ0.68、幅1.0。先端は +x 側)
VS_OUTPUT main(VS_INPUT input)
{
    VS_OUTPUT o;
    float3 p = input.Position;
    float3 n = normalize(input.Normal);

    // 上ほど大きく曲げる。先端から下がる飾りは先端と一緒に動かす
    float t = saturate((p.y - 0.36f) / 0.28f);   // 赤い帯より上の太い部分は動かさず、折れた先端だけ曲げる
    float tip = max(t * t, smoothstep(0.14f, 0.24f, p.x) * smoothstep(0.30f, 0.36f, p.y));
    // つばの外周はわずかに波打たせる
    float brim = smoothstep(0.25f, 0.50f, length(p.xz)) * (1.0f - smoothstep(0.14f, 0.22f, p.y));

    // 右後ろ(モデル座標の +x=後ろ, +z=キャラクターの右)のつばだけ縮める
    float trim = smoothstep(0.05f, 0.30f, p.x) * smoothstep(0.0f, 0.25f, p.z)
               * smoothstep(0.22f, 0.40f, length(p.xz)) * (1.0f - smoothstep(0.14f, 0.22f, p.y));
    p.xz *= lerp(1.0f, BRIM_TRIM_BACK_RIGHT, trim);

    float3 bend = Params.yzw;
    p += bend * tip;
    p.y -= dot(bend.xz, bend.xz) * tip;          // 曲がった分だけ先端を下げる
    p.y += dot(bend.xz, p.xz) * brim * 0.6f;     // 風下側が持ち上がる

    if (Params.x > 0.0f)
        p += n * Params.x;

    float4 wp = mul(float4(p, 1.0f), World);
    o.WorldPos      = wp.xyz;
    o.Position      = mul(mul(wp, View), Projection);
    o.Normal        = normalize(mul(n, (float3x3)World));
    o.Diffuse       = input.Diffuse;
    o.TexCoord      = input.TexCoord;
    o.LightSpacePos = mul(wp, LightVP);
    return o;
}
