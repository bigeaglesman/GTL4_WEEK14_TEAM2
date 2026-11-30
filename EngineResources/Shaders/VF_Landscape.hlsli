// FLandscapeVertex (12B). 격자 번호와 16bit 높이, 8bit 노멀 x·y를 로컬 위치·노멀·탄젠트·UV로 펼친다.
// 입력 레이아웃은 VertexFactory.cpp의 GLandscapeElements와 같아야 한다.
struct FVertexFactoryInput
{
    uint4  GridHeight   : POSITION; // x, y = 격자 번호, z = 하이트맵 값, w = 컴포넌트 쿼드 수
    float4 PackedNormal : NORMAL;   // xy = 노멀 x·y (snorm8), zw 미사용
};

// UE LANDSCAPE_ZSCALE과 같다. 32768이 높이 0이고 1 단위가 1/128이다.
static const float LandscapeMidValue = 32768.0f;
static const float LandscapeZScale = 1.0f / 128.0f;

FVFIntermediates VF_GetIntermediates(FVertexFactoryInput Input, float4x4 World, float4x4 NormalMatrix)
{
    const float3 Position = float3(
        (float)Input.GridHeight.x,
        (float)Input.GridHeight.y,
        ((float)Input.GridHeight.z - LandscapeMidValue) * LandscapeZScale);

    // 높이장의 노멀은 항상 위(+Z)를 향하므로 z는 양수 쪽 근으로 복원한다
    const float2 NormalXY = Input.PackedNormal.xy;
    const float3 Normal = float3(NormalXY, sqrt(saturate(1.0f - dot(NormalXY, NormalXY))));

    // +X 방향 접선 (1, 0, dz/dx). N = (-dz/dx, -dz/dy, 1)/len 이므로 dz/dx = -N.x / N.z
    const float4 Tangent = float4(normalize(float3(Normal.z, 0.0f, -Normal.x)), 1.0f);

    // 컴포넌트 하나에 텍스처 한 장. 경계에서 1 → 0으로 이어지므로 반복 샘플러에서 끊기지 않는다
    const float2 UV = float2(Input.GridHeight.xy) / max((float)Input.GridHeight.w, 1.0f);

    return VF_LocalToWorld(Position, Normal, Tangent, UV, float4(1.0f, 1.0f, 1.0f, 1.0f), World, NormalMatrix);
}
