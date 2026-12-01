#pragma pack_matrix(row_major)
#include "VertexFactory.hlsli"

// FLandscapeDebugConstants의 208바이트 배치. 색은 VS 출력으로 PS에 전달한다.
cbuffer LandscapeDebugObject : register(b0)
{
    matrix World;
    matrix View;
    matrix Projection;
    float4 DebugColor;
};

struct VS_OUTPUT
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR0;
};

VS_OUTPUT mainVS(FVertexFactoryInput Input)
{
    const FVFIntermediates VF = VF_GetIntermediates(Input, World, World);
    const float4 WorldPosition = float4(VF.WorldPosition, 1.0f);
    const float4 ViewPosition = mul(WorldPosition, View);
    VS_OUTPUT Output;
    Output.Position = mul(ViewPosition, Projection);
    Output.Color = DebugColor;
    return Output;
}

float4 mainPS(VS_OUTPUT Input) : SV_Target0
{
    return Input.Color;
}
