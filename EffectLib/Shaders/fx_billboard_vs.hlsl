// fx_billboard_vs.hlsl
// カメラに正対する板を、インスタンス1件につき1枚描く。
// 板の頂点は SV_VertexID から作るので、頂点バッファはインスタンス用の1本だけ。
#include "fx_element.hlsli"

cbuffer FxFrame : register(b8)
{
    matrix ViewProj;
    float4 CameraRight;
    float4 CameraUp;
};

struct INSTANCE
{
    float4 CenterSize : INST_CENTER;   // xyz = 中心 / w = 板の一辺(m)
    float4 Color      : INST_COLOR;
    float4 Info       : INST_INFO;
    uint   VertexId   : SV_VertexID;
};

FX_INPUT main(INSTANCE input)
{
    // 三角形ストリップ: 0=左上 1=右上 2=左下 3=右下
    float2 local = float2((input.VertexId & 1) ? 1.0f : -1.0f,
                          (input.VertexId & 2) ? 1.0f : -1.0f);
    float halfSize = input.CenterSize.w * 0.5f;
    float3 pos = input.CenterSize.xyz
               + CameraRight.xyz * (local.x * halfSize)
               - CameraUp.xyz    * (local.y * halfSize);

    FX_INPUT output;
    output.Position = mul(float4(pos, 1.0f), ViewProj);
    output.Local    = local;
    output.Color    = input.Color;
    output.Info     = input.Info;
    return output;
}
