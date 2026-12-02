// FLandscapeVertex (12B). 격자 번호와 16bit 높이, 8bit 노멀 x·y를 로컬 위치·노멀·탄젠트·UV로 펼친다.
// 입력 레이아웃은 VertexFactory.cpp의 GLandscapeElements와 같아야 한다.
struct FVertexFactoryInput
{
    uint4  GridHeight   : POSITION; // x, y = 격자 번호, z = 하이트맵 값, w = 컴포넌트 쿼드 수
    float4 PackedNormal : NORMAL;   // xy = 노멀 x·y (snorm8), zw 미사용
};

// FLandscapeUVParams와 동일한 32바이트 배치. 청크를 그릴 때 VertexFactory가 바인딩한다.
cbuffer LandscapeUVParams : register(b4)
{
    float4 LandscapeSplatUVScaleBias;  // xy: 원본 하이트맵 구간 수의 역수, zw: 청크 시작점의 Splat UV
    float4 LandscapeTilingUVScaleBias; // xy: 월드 타일 크기의 역수, zw: UV 오프셋
};

// UE LANDSCAPE_ZSCALE과 같다. 32768이 높이 0이고 1 단위가 1/128이다.
static const float LandscapeMidValue = 32768.0f;
static const float LandscapeZScale = 1.0f / 128.0f;

// ── Geomorphing (UE Landscape 방식) ─────────────────────────────────────────
// 프록시가 뷰마다 채운다 (FLandscapeMorphParams). 연속 LOD의 정수부는 CPU가 인덱스 버퍼 선택에 쓰고,
// 셰이더는 소수부만큼 정점을 "다음 LOD 메시에서의 높이" 쪽으로 옮긴다.
cbuffer LandscapeMorphParams : register(b6)
{
    float  LandscapeSectionLOD;     // 이 섹션의 연속 LOD (예: 2.3)
    float  LandscapeMaxLOD;         // 가장 거친 LOD 번호
    float2 LandscapeMorphPadding;
    float4 LandscapeEdgeLOD;        // 경계 정점의 연속 LOD = max(나, 이웃). x = -X, y = +X, z = -Y, w = +Y
};

// 이 컴포넌트의 (Q+1)^2 개 높이 원본 값. 다음 LOD 높이를 계산할 때 이웃 정점 높이를 읽는다
StructuredBuffer<uint> LandscapeHeights : register(t16);

float LandscapeHeightAt(int2 P, int Verts)
{
    return (float)LandscapeHeights[P.y * Verts + P.x];
}

// LOD 메시(2^LOD 칸 간격)가 격자점 P에서 갖는 높이.
// P가 그 LOD의 정점이면 자기 높이, 아니면 P를 덮는 그 LOD 삼각형의 높이를 보간한다.
// 삼각형 분할은 FLandscapeSharedBuffers와 같다: (V00, V10, V11), (V00, V11, V01) → 대각선 V00–V11.
float LandscapeLODSurfaceHeight(int2 P, int LOD, int Q)
{
    const int Verts = Q + 1;
    if (LOD <= 0)
        return LandscapeHeightAt(P, Verts);

    const int Step = 1 << LOD;
    // Step이 2의 거듭제곱이므로 (P / Step) * Step을 시프트로 한다 (정수 나눗셈은 GPU에서 느리다).
    // P가 오른쪽·위쪽 경계(Q)에 있으면 바깥 칸이 아니라 마지막 칸에 넣는다
    const int2 Cell = min((P >> LOD) << LOD, int2(Q - Step, Q - Step));
    const float2 T = float2(P - Cell) / (float)Step;

    const float H00 = LandscapeHeightAt(Cell, Verts);
    const float H10 = LandscapeHeightAt(Cell + int2(Step, 0), Verts);
    const float H01 = LandscapeHeightAt(Cell + int2(0, Step), Verts);
    const float H11 = LandscapeHeightAt(Cell + int2(Step, Step), Verts);

    // 경계 위의 점은 그 경계의 두 끝점만으로 계산되도록 식을 썼다 (나머지 항의 계수가 정확히 0).
    // 그래서 이웃 청크가 같은 경계점을 계산해도 같은 float가 나온다.
    if (T.x >= T.y)
        return H00 + T.x * (H10 - H00) + T.y * (H11 - H10);
    return H00 + T.y * (H01 - H00) + T.x * (H11 - H01);
}

// 연속 LOD에서의 정점 높이 = 정수 LOD 메시 높이와 그 다음 LOD 메시 높이 사이를 소수부로 보간한 값.
// 이 LOD에서 사라지지 않는 정점은 두 높이가 같아서 움직이지 않는다.
float LandscapeMorphedHeight(int2 P, int Q)
{
    float LODValue = LandscapeSectionLOD;
    // 경계 정점은 이웃과 같은 값을 써야 양쪽 경계가 같은 선이 된다. 모서리 정점은 모든 LOD에 남아 어느 값이든 같다
    if (P.x == 0)
        LODValue = LandscapeEdgeLOD.x;
    else if (P.x == Q)
        LODValue = LandscapeEdgeLOD.y;
    if (P.y == 0)
        LODValue = LandscapeEdgeLOD.z;
    else if (P.y == Q)
        LODValue = LandscapeEdgeLOD.w;

    LODValue = clamp(LODValue, 0.0f, LandscapeMaxLOD);
    const int LOD = (int)floor(LODValue);
    const float Alpha = LODValue - (float)LOD;

    const float Height = LandscapeLODSurfaceHeight(P, LOD, Q);
    if (Alpha <= 0.0f || LOD >= (int)LandscapeMaxLOD)
        return Height;
    return lerp(Height, LandscapeLODSurfaceHeight(P, LOD + 1, Q), Alpha);
}

FVFIntermediates VF_GetIntermediates(FVertexFactoryInput Input, float4x4 World, float4x4 NormalMatrix)
{
    const int2 Grid = int2(Input.GridHeight.xy);
    const int Q = max((int)Input.GridHeight.w, 1);
    const float Height = LandscapeMorphedHeight(Grid, Q);

    const float3 Position = float3(
        (float)Grid.x,
        (float)Grid.y,
        (Height - LandscapeMidValue) * LandscapeZScale);

    // 높이장의 노멀은 항상 위(+Z)를 향하므로 z는 양수 쪽 근으로 복원한다.
    // 모핑 중에도 LOD 0 노멀을 그대로 쓴다. 거친 메시에도 원래 지형의 조명이 남는다
    const float2 NormalXY = Input.PackedNormal.xy;
    const float3 Normal = float3(NormalXY, sqrt(saturate(1.0f - dot(NormalXY, NormalXY))));

    // +X 방향 접선 (1, 0, dz/dx). N = (-dz/dx, -dz/dy, 1)/len 이므로 dz/dx = -N.x / N.z
    const float4 Tangent = float4(normalize(float3(Normal.z, 0.0f, -Normal.x)), 1.0f);

    FVFIntermediates Result = VF_LocalToWorld(Position, Normal, Tangent, float2(0.0f, 0.0f),
        float4(1.0f, 1.0f, 1.0f, 1.0f), World, NormalMatrix);
    // frac를 적용하지 않는다. 반복은 Wrap 샘플러가 처리해야 밉 선택용 미분이 경계에서 끊기지 않는다.
    Result.UV = Result.WorldPosition.xy * LandscapeTilingUVScaleBias.xy + LandscapeTilingUVScaleBias.zw;
    // 원본 하이트맵 범위가 0~1이다. 지형 확장 영역은 Clamp로 끝값을 읽고, 축소 시 같은 영역만 읽는다.
    Result.SplatUV = float2(Input.GridHeight.xy) * LandscapeSplatUVScaleBias.xy + LandscapeSplatUVScaleBias.zw;
    return Result;
}
