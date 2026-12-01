#pragma pack_matrix(row_major)
#include "VertexFactory.hlsli"

cbuffer NavMeshOverlayObject : register(b0)
{
    matrix World;
    matrix View;
    matrix Projection;
    float4 OverlayColor;
};

struct VS_OUTPUT
{
    float4 Position : SV_POSITION;
    float4 Color : COLOR0;
};

VS_OUTPUT mainVS(FVertexFactoryInput Input)
{
    FVFIntermediates VF = VF_GetIntermediates(Input, World, World);
    VS_OUTPUT Output;
    Output.Position = mul(mul(float4(VF.WorldPosition, 1.0f), View), Projection);
    Output.Color = OverlayColor;
    return Output;
}

float4 mainPS(VS_OUTPUT Input) : SV_Target0
{
    return Input.Color;
}
