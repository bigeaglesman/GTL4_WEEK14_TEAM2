#ifndef LANDSCAPE_LAYERS_HLSLI
#define LANDSCAPE_LAYERS_HLSLI

// UberLit.hlsl의 VS_OUT, 샘플러, DecodeMapNormal 선언 뒤에서 지형 변형에만 포함한다.
Texture2D<float4> LandscapeAlbedos[4] : register(t0);
Texture2D<float4> LandscapeNormals[4] : register(t4);
Texture2D<float4> LandscapeSplatMap : register(t16);

cbuffer LandscapeLayerParams : register(b5)
{
    float4 LandscapeAlbedoNeedsSRGBDecode;
    float4 LandscapeNormalEncoding;
    float4 LandscapeFlipNormalY;
    float4 LandscapeBaseColors[4];
};

// 레이어 데이터가 없는 기존 지형은 종전의 t0=색상, t1=노멀 슬롯을 그대로 사용한다.
#define ColorTexture LandscapeAlbedos[0]
#define NormalTexture LandscapeAlbedos[1]

struct FLandscapeSurface
{
    float3 AlbedoLinear;
    float3 WorldNormal;
};

bool HasLandscapeLayers()
{
    return any(LandscapeNormalEncoding > 0.5f);
}

float3 LandscapeSafeNormalize(float3 Value, float3 Fallback)
{
    const float LengthSquared = dot(Value, Value);
    return LengthSquared > 1e-20f && isfinite(LengthSquared) ? Value * rsqrt(LengthSquared) : Fallback;
}

float3 LandscapeSRGBToLinear(float3 Color)
{
    Color = max(Color, 0.0f);
    const float3 Low = Color / 12.92f;
    const float3 High = pow((Color + 0.055f) / 1.055f, 2.4f);
    return lerp(Low, High, step(0.04045f, Color));
}

float4 ReadLandscapeWeights(float2 UV)
{
    const float4 Weights = saturate(LandscapeSplatMap.Sample(LandscapeSplatSampler, UV));
    const float Sum = dot(Weights, float4(1, 1, 1, 1));
    return Sum > 1e-5f ? Weights / Sum : float4(1, 0, 0, 0);
}

bool BuildLandscapeTBN(float3 WorldPosition, float2 UV, float3 N, out float3 T, out float3 B)
{
    // clip과 픽셀별 분기 전에 실제 Tiling UV에서 접선을 복원한다.
    const float3 DPX = ddx(WorldPosition);
    const float3 DPY = ddy(WorldPosition);
    const float2 DUX = ddx(UV);
    const float2 DUY = ddy(UV);
    const float Det = DUX.x * DUY.y - DUX.y * DUY.x;
    const float UVScale = max(dot(DUX, DUX) * dot(DUY, DUY), 1e-30f);
    T = float3(0, 0, 0);
    B = float3(0, 0, 0);
    // 상대적인 퇴화 판정으로 먼 거리의 작은 UV 미분도 유효하게 처리한다.
    if (!isfinite(Det) || Det * Det <= UVScale * 1e-8f)
        return false;

    // 1/Det의 크기는 정규화로 사라진다. 부호만 적용해 작은 Det의 오버플로를 피한다.
    const float Orientation = Det < 0.0f ? -1.0f : 1.0f;
    float3 RawT = (DPX * DUY.y - DPY * DUX.y) * Orientation;
    const float3 RawB = (DPY * DUX.x - DPX * DUY.x) * Orientation;
    RawT -= N * dot(N, RawT);
    const float LengthSquared = dot(RawT, RawT);
    if (LengthSquared <= 1e-30f || !isfinite(LengthSquared) || !all(isfinite(RawB)))
        return false;
    T = RawT * rsqrt(LengthSquared);
    const float Handedness = dot(cross(N, T), RawB) < 0.0f ? -1.0f : 1.0f;
    B = cross(N, T) * Handedness;
    return true;
}

void AccumulateLandscapeLayer(float3 ColorSample, float3 NormalSample, int Layer, float Weight,
    inout float3 ColorSum, inout float3 NormalSum)
{
    if (LandscapeAlbedoNeedsSRGBDecode[Layer] > 0.5f)
        ColorSample = LandscapeSRGBToLinear(ColorSample);
    float3 Normal = DecodeMapNormal(NormalSample, LandscapeNormalEncoding[Layer]);
    if (LandscapeFlipNormalY[Layer] > 0.5f)
        Normal.y = -Normal.y;
    Normal = LandscapeSafeNormalize(Normal, float3(0, 0, 1));
    ColorSum += ColorSample * LandscapeBaseColors[Layer].rgb * Weight;
    NormalSum += Normal * Weight;
}

FLandscapeSurface EvaluateLandscapeSurface(VS_OUT Input)
{
    const float3 N = LandscapeSafeNormalize(Input.WorldNormal, float3(0, 0, 1));
    float3 T, B;
    const bool bHasTBN = BuildLandscapeTBN(Input.WorldPosition, Input.UV, N, T, B);
    const float4 W = ReadLandscapeWeights(Input.SplatUV);
    float3 ColorSum = float3(0, 0, 0);
    float3 NormalSum = float3(0, 0, 0);

    // SM5 리소스 배열 인덱스는 상수로 고정한다. 모든 레이어를 분기 없이 샘플링한다.
    AccumulateLandscapeLayer(LandscapeAlbedos[0].Sample(ColorSampler, Input.UV).rgb,
        LandscapeNormals[0].Sample(ColorSampler, Input.UV).xyz, 0, W.r, ColorSum, NormalSum);
    AccumulateLandscapeLayer(LandscapeAlbedos[1].Sample(ColorSampler, Input.UV).rgb,
        LandscapeNormals[1].Sample(ColorSampler, Input.UV).xyz, 1, W.g, ColorSum, NormalSum);
    AccumulateLandscapeLayer(LandscapeAlbedos[2].Sample(ColorSampler, Input.UV).rgb,
        LandscapeNormals[2].Sample(ColorSampler, Input.UV).xyz, 2, W.b, ColorSum, NormalSum);
    AccumulateLandscapeLayer(LandscapeAlbedos[3].Sample(ColorSampler, Input.UV).rgb,
        LandscapeNormals[3].Sample(ColorSampler, Input.UV).xyz, 3, W.a, ColorSum, NormalSum);

    const float3 NormalTS = LandscapeSafeNormalize(NormalSum, float3(0, 0, 1));
    FLandscapeSurface Result;
    Result.AlbedoLinear = ColorSum;
    Result.WorldNormal = bHasTBN ? LandscapeSafeNormalize(T * NormalTS.x + B * NormalTS.y + N * NormalTS.z, N) : N;
    return Result;
}

#endif
