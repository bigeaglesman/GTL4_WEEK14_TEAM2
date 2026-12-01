#pragma once
#include "PrimitiveComponent.h"
#include "Render/Buffer.h"
#include "Render/VertexFactory.h"
#include "LandscapeComponent.generated.h"

class UMaterial;
class FLandscapeMaterialResources;

// 랜드스케이프의 한 조각. 자기 영역의 높이값을 갖고, 이것으로 12B 압축 정점 버퍼를 만든다.
// 렌더링은 FLandscapeSceneProxy가 FLandscapeVertexFactory로 하고, 셰이더(VF_Landscape.hlsli)가 정점을 펼친다.
UCLASS()
class ULandscapeComponent : public UPrimitiveComponent
{
	GENERATED_BODY()
public:
	ULandscapeComponent();
	virtual ~ULandscapeComponent() override;

	// 전체 지형 높이 배열에서 이 조각 영역 (Q+1)^2 개를 복사하고 GPU 버퍼를 만든다.
	// 노멀은 이웃 조각의 높이까지 보고 중앙차분으로 구하므로, 경계에서 조명이 끊기지 않는다.
	// InSectionBaseX/Y: 전체 격자에서 이 조각이 시작하는 정점 위치.
	void InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
	                 const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY);
	bool SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset);
	FLandscapeUVParams BuildUVParams() const;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBox CalcLocalBounds() const override { return LocalBounds; }
	// 에디터 클릭 피킹. 정점 버퍼는 GPU에만 있으므로 CPU의 높이값으로 삼각형을 다시 만들어 검사한다.
	virtual bool LineTraceComponentLocal(const FRay& LocalRay, float& OutT) override;

	const FVertexFactory* GetVertexFactory() const { return VertexFactory.IsValid() ? &VertexFactory : nullptr; }
	// 지정하지 않으면 DefaultMaterial
	UMaterial* GetLandscapeMaterial() const;
	void SetLandscapeMaterial(UMaterial* InMaterial);
	void SetLandscapeResources(const TSharedPtr<const FLandscapeMaterialResources>& InResources);
	const TSharedPtr<const FLandscapeMaterialResources>& GetLandscapeResources() const { return LandscapeResources; }

	int32 GetSectionBaseX() const { return SectionBaseX; }
	int32 GetSectionBaseY() const { return SectionBaseY; }
	int32 GetComponentSizeQuads() const { return ComponentSizeQuads; }
	// 거리 기반 LOD가 들어오면 실제 선택값을 반환한다. 현재는 원본 해상도만 사용한다.
	int32 GetLODLevel() const { return 0; }
	const TArray<uint16>& GetHeights() const { return Heights; }

private:
	void BuildRenderData(const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY);
	FVector GetLocalPosition(int32 LocalX, int32 LocalY) const;

	int32 SectionBaseX = 0;
	int32 SectionBaseY = 0;
	int32 ComponentSizeQuads = 0;
	int32 GlobalResolutionX = 0;
	int32 GlobalResolutionY = 0;
	FVector2 TileWorldSize = FVector2(1000.0f, 1000.0f);
	FVector2 TilingOffset;
	TArray<uint16> Heights;
	FBox LocalBounds{FVector(), FVector()};

	// GPU 자원은 이 조각만 쓰므로 소유한다
	TUniquePtr<FVertexBuffer> VertexBuffer;
	TUniquePtr<FIndexBuffer> IndexBuffer;
	FLandscapeVertexFactory VertexFactory;

	// 에셋이므로 참조만 한다
	UMaterial* LandscapeMaterial = nullptr;
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;
};
