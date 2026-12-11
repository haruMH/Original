// スキンメッシュ用の頂点シェーダー。ボーン行列(最大160本)で頂点を動かす。出力は標準の vertexShader と同じなので pixelShader がそのまま使える。
// Params.x > 0 のときはアウトライン用: 法線方向に Params.x(モデル空間のm)だけ膨らませる
cbuffer WorldBuffer      : register(b0) { matrix World; }
cbuffer ViewBuffer       : register(b1) { matrix View; }
cbuffer ProjectionBuffer : register(b2) { matrix Projection; }
cbuffer ShadowVPBuffer   : register(b5) { matrix LightVP; }
cbuffer BoneBuffer       : register(b8)
{
    float4x4 Bones[160];
    float4   Params;      // x: アウトラインの太さ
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

VS_OUTPUT main(VS_INPUT input)
{
    VS_OUTPUT o;

    float4x4 skin = Bones[input.Joints.x] * input.Weights.x
                  + Bones[input.Joints.y] * input.Weights.y
                  + Bones[input.Joints.z] * input.Weights.z
                  + Bones[input.Joints.w] * input.Weights.w;

    float3 p = mul(float4(input.Position, 1.0f), skin).xyz;
    float3 n = normalize(mul(input.Normal, (float3x3)skin));

    if (Params.x > 0.0f)
    {
        p += n * Params.x;
    }

    float4 wp = mul(float4(p, 1.0f), World);
    o.WorldPos      = wp.xyz;
    o.Position      = mul(mul(wp, View), Projection);
    o.Normal        = normalize(mul(n, (float3x3)World));
    o.Diffuse       = input.Diffuse;
    o.TexCoord      = input.TexCoord;
    o.LightSpacePos = mul(wp, LightVP);
    return o;
}
