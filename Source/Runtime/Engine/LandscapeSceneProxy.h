#pragma once

#include "PrimitiveSceneProxy.h"

class ULandscapeComponent;
class FLandscapeMaterialResources;

// 랜드스케이프 컴포넌트의 렌더 대리자.
// UStaticMesh가 없으므로 렌더러는 동적 경로(GetDynamicMeshElements)로 이 프록시를 그리고,
// 패킷에 FLandscapeVertexFactory를 실어 셰이더가 VF_LANDSCAPE 변형을 쓰게 한다.
class FLandscapeSceneProxy : public FPrimitiveSceneProxy
{
public:
	explicit FLandscapeSceneProxy(ULandscapeComponent* InComponent);

	void UpdateRenderState() override;
	bool HasDynamicMeshElements() const override { return true; }
	bool IsLandscape() const override { return true; }
	void GetDynamicMeshElements(FRenderQueue& Queue, const FViewContext& View) override;

private:
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;
};
