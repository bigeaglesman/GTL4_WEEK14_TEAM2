#pragma once

#include "PrimitiveSceneProxy.h"
#include "Render/Buffer.h"
#include "Render/VertexFactory.h"

class ULandscapeComponent;
class FLandscapeMaterialResources;
class FLandscapeSharedBuffers;
class FLandscapeRenderSystem;

// VF_Landscape.hlsli의 cbuffer LandscapeMorphParams (b6)와 같은 배치
struct FLandscapeMorphParams
{
	float SectionLODValue = 0.0f; // 이 섹션의 연속 LOD (정수부 = 그릴 인덱스 버퍼, 소수부 = 모핑 정도)
	float MaxLOD = 0.0f;          // 가장 거친 LOD 번호
	float Padding[2] = {};
	// 경계 정점이 쓰는 연속 LOD = max(나, 그 쪽 이웃). 순서: -X, +X, -Y, +Y
	float EdgeLODValues[4] = {};
};
static_assert(sizeof(FLandscapeMorphParams) == 32);

// 랜드스케이프 컴포넌트의 렌더 대리자.
// UStaticMesh가 없으므로 렌더러는 동적 경로(GetDynamicMeshElements)로 이 프록시를 그리고,
// 패킷에 FLandscapeVertexFactory를 실어 셰이더가 VF_LANDSCAPE 변형을 쓰게 한다.
// UE처럼 GPU 자원은 프록시가 갖고, 컴포넌트는 원본 데이터(높이·CPU 정점)만 갖는다.
//
// LOD는 UE처럼 Geomorphing으로 잇는다. 화면 크기로 연속 LOD(예: 2.3)를 구해 정수부로 인덱스 버퍼를 고르고,
// 셰이더가 소수부만큼 정점을 다음 LOD의 높이 쪽으로 옮긴다. 경계 정점은 이웃과 같은 연속 LOD(둘 중 큰 값)를 써서
// 양쪽 경계가 같은 선이 되므로, 스티칭용 인덱스 변형이나 이웃 LOD 1단계 제한 없이 크랙과 Popping이 함께 사라진다.
class FLandscapeSceneProxy : public FPrimitiveSceneProxy
{
public:
	explicit FLandscapeSceneProxy(ULandscapeComponent* InComponent);
	~FLandscapeSceneProxy() override;

	void UpdateRenderState() override;
	bool HasDynamicMeshElements() const override { return true; }
	bool IsLandscape() const override { return true; }
	void GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View) override;

	// FreezeRendering 콘솔 명령이 켜고 끈다. 켜는 순간의 카메라를 저장해 두고, 꺼질 때까지 모든 섹션이 그 카메라로 LOD를 고른다.
	// 그래서 카메라를 먼 청크 가까이로 옮겨도 고정한 순간의 LOD와 모핑 상태를 그대로 볼 수 있다 (UE의 FreezeRendering).
	static inline bool bFreezeLOD = false;

	// 마지막 GetDynamicMeshElements에서 그린 정수 LOD. stat landscape가 LOD별 섹션 수를 셀 때 읽는다
	int32 GetLastRenderedLOD() const { return LastRenderedLOD; }

private:
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;

	// LOD를 고를 때 필요한 카메라 정보만 따로 둔다. 그림자 패스나 FreezeRendering 중에는 저장해 둔 값을 쓴다
	struct FLODView
	{
		FVector CameraPosition = FVector::ZeroVector;
		float ProjectionScaleSquared = 0.0f;
		bool bOrthographic = false;
		bool bValid = false;
	};
	static const FLODView& ResolveLODView(const FViewContext& View);
	static inline FLODView LiveLODView;   // 카메라가 있는 뷰에서 마지막으로 받은 값
	static inline FLODView FrozenLODView; // FreezeRendering을 켠 순간의 값

	// 이 섹션의 연속 LOD [0, NumLODs - 1]. 화면 크기 S = P * R / D (UE의 ComputeBoundsScreenSize)로 구한다.
	// 입력이 바운드와 카메라뿐인 순수 함수라, 이웃 프록시가 나 대신 불러도 내가 부른 것과 같은 값이 나온다
	float ComputeLODValue(const FLODView& LODView) const;
	FLandscapeMorphParams BuildMorphParams(const FLODView& LODView) const;
	void UploadMorphParams(const FLandscapeMorphParams& Params);

	// 컴포넌트의 CPU 정점·높이가 바뀌었을 때만 정점 버퍼와 높이 버퍼를 다시 만든다
	void RebuildVertexBuffer(const ULandscapeComponent& Landscape);
	void RegisterSection(const ULandscapeComponent& Landscape);
	void UnregisterSection();

	// Q = 512(256쿼드 × 섹션 2)면 LOD 0..9의 10단계이므로 여유 있게 잡는다
	static constexpr int32 MaxLODs = 16;

	// 같은 Q의 다른 프록시와 공유 소유한다. 마지막 프록시가 사라지면 인덱스 버퍼가 해제된다
	TSharedPtr<FLandscapeSharedBuffers> SharedBuffers;
	// 같은 랜드스케이프의 다른 프록시와 공유 소유한다. 이웃 섹션을 찾는 데 쓴다
	TSharedPtr<FLandscapeRenderSystem> RenderSystem;
	int32 SectionX = 0;
	int32 SectionY = 0;
	bool bSectionRegistered = false;

	// 높이가 들어 있어 이 조각만 쓰므로 독점 소유한다
	TUniquePtr<FVertexBuffer> VertexBuffer;
	// (Q+1)^2 개 높이. 셰이더가 "다음 LOD에서의 높이"를 계산할 때 이웃 정점 높이를 읽는다 (UE는 하이트맵 텍스처를 읽는다)
	TUniquePtr<FStructuredBuffer> HeightBuffer;
	// FLandscapeMorphParams. 뷰마다 값이 달라지므로 GetDynamicMeshElements에서 갱신한다
	TUniquePtr<FConstantBuffer> MorphParamsBuffer;
	FLandscapeMorphParams UploadedMorphParams;
	bool bMorphParamsUploaded = false;

	// [LOD]. 자기 정점 버퍼 + 그 LOD의 공유 인덱스 버퍼를 미리 묶어 둔다.
	// 팩토리 하나를 매번 다시 묶으면, 한 프레임에 뷰포트마다 LOD가 다를 때 패킷들이 마지막에 묶인 인덱스 버퍼를 같이 가리키게 된다.
	FLandscapeVertexFactory VertexFactories[MaxLODs];
	int32 NumLODs = 0;
	int32 LastRenderedLOD = 0;

	// ALandscape::LOD0ScreenSize의 사본. UpdateRenderState에서 갱신한다
	float LOD0ScreenSize = 0.5f;
	// 마지막으로 정점 버퍼를 만든 컴포넌트 데이터 버전. 0은 아직 만든 적 없음
	uint32 BuiltRenderDataVersion = 0;
};
