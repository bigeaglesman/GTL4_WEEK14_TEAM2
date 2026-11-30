#pragma once

#include "PrimitiveSceneProxy.h"
#include "Render/Buffer.h"
#include "Render/VertexFactory.h"

class ULandscapeComponent;
class FLandscapeSharedBuffers;

// 랜드스케이프 컴포넌트의 렌더 대리자.
// UStaticMesh가 없으므로 렌더러는 동적 경로(GetDynamicMeshElements)로 이 프록시를 그리고,
// 패킷에 FLandscapeVertexFactory를 실어 셰이더가 VF_LANDSCAPE 변형을 쓰게 한다.
// UE처럼 GPU 자원은 프록시가 갖고, 컴포넌트는 원본 데이터(높이·CPU 정점)만 갖는다.
class FLandscapeSceneProxy : public FPrimitiveSceneProxy
{
public:
	explicit FLandscapeSceneProxy(ULandscapeComponent* InComponent);
	~FLandscapeSceneProxy() override;

	void UpdateRenderState() override;
	bool HasDynamicMeshElements() const override { return true; }
	void GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View) override;

	// FreezeRendering 콘솔 명령이 켜고 끈다. 켜져 있으면 LOD를 새로 고르지 않고 마지막 LOD를 유지한다.
	// 그래서 카메라를 먼 청크 가까이로 옮겨도, 고정한 순간의 카메라 기준 LOD를 그대로 볼 수 있다 (UE의 FreezeRendering).
	static inline bool bFreezeLOD = false;

private:
	// 컴포넌트의 CPU 정점이 바뀌었을 때만 정점 버퍼를 다시 만든다
	void RebuildVertexBuffer(const ULandscapeComponent& Landscape);
	// 이 뷰에서 컴포넌트가 화면에 차지하는 크기로 LOD를 고른다 (UE의 ComputeBoundsScreenSize 방식)
	int32 ComputeLOD(const FViewContext& View);

	// Q = 512(256쿼드 × 섹션 2)면 LOD 0..9의 10단계이므로 여유 있게 잡는다
	static constexpr int32 MaxLODs = 16;

	// 같은 Q의 다른 프록시와 공유 소유한다. 마지막 프록시가 사라지면 인덱스 버퍼가 해제된다
	TSharedPtr<FLandscapeSharedBuffers> SharedBuffers;

	// 높이가 들어 있어 이 조각만 쓰므로 독점 소유한다
	TUniquePtr<FVertexBuffer> VertexBuffer;
	// [LOD]. 자기 정점 버퍼 + 그 LOD의 공유 인덱스 버퍼를 미리 묶어 둔다.
	// 팩토리 하나를 매번 다시 묶으면, 한 프레임에 뷰포트마다 LOD가 다를 때 패킷들이 마지막에 묶인 인덱스 버퍼를 같이 가리키게 된다.
	FLandscapeVertexFactory VertexFactories[MaxLODs];
	int32 NumLODs = 0;

	// ALandscape::LOD0ScreenSize의 사본. UpdateRenderState에서 갱신한다
	float LOD0ScreenSize = 0.5f;
	// 카메라 정보가 있는 뷰에서 마지막으로 고른 LOD. 그림자 패스처럼 카메라 없이 불릴 때 이 값을 쓴다
	int32 LastLOD = 0;
	// 마지막으로 정점 버퍼를 만든 컴포넌트 데이터 버전. 0은 아직 만든 적 없음
	uint32 BuiltRenderDataVersion = 0;
};
