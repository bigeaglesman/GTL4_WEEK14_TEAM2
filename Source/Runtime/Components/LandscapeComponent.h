#pragma once
#include "PrimitiveComponent.h"
#include "Render/Vertex.h"
#include "Landscape/LandscapeUVParams.h"
#include "LandscapeComponent.generated.h"

class UMaterial;
class UBodySetup;
class FPhysScene;
class FLandscapeMaterialResources;
namespace physx { class PxHeightField; }

// 랜드스케이프의 한 조각. 자기 영역의 높이값과, 이것으로 만든 12B 압축 정점(CPU 사본)을 갖는다.
// UE처럼 GPU 자원은 갖지 않는다. FLandscapeSceneProxy가 이 정점으로 정점 버퍼를 만들고,
// FLandscapeSharedBuffers의 LOD 인덱스 버퍼와 묶어 그린다. 셰이더(VF_Landscape.hlsli)가 정점을 펼친다.
UCLASS()
class ULandscapeComponent : public UPrimitiveComponent
{
	GENERATED_BODY()
public:
	ULandscapeComponent();
	virtual ~ULandscapeComponent() override;

	// 전체 지형 높이 배열에서 이 조각 영역 (Q+1)^2 개를 복사하고 렌더용 정점을 만든다.
	// 노멀은 이웃 조각의 높이까지 보고 중앙차분으로 구하므로, 경계에서 조명이 끊기지 않는다.
	// InSectionBaseX/Y: 전체 격자에서 이 조각이 시작하는 정점 위치.
	void InitHeights(int32 InSectionBaseX, int32 InSectionBaseY, int32 InComponentSizeQuads,
	                 const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY);
	bool SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset);
	// SplatMap의 0~1이 대응하는 원본 하이트맵 해상도. 텍스처 자체의 픽셀 크기와는 다르다.
	void SetSplatReferenceResolution(int32 InResolutionX, int32 InResolutionY);
	FLandscapeUVParams BuildUVParams() const;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBox CalcLocalBounds() const override { return LocalBounds; }
	// 에디터 클릭 피킹. 정점 버퍼는 GPU에만 있으므로 CPU의 높이값으로 삼각형을 다시 만들어 검사한다.
	virtual bool LineTraceComponentLocal(const FRay& LocalRay, float& OutT) override;

	// 프록시가 정점 버퍼를 만들 원본. 버전이 바뀌면 프록시가 다시 올린다
	const TArray<FLandscapeVertex>& GetRenderVertices() const { return RenderVertices; }
	uint32 GetRenderDataVersion() const { return RenderDataVersion; }
	// 지정하지 않으면 DefaultMaterial
	UMaterial* GetLandscapeMaterial() const;
	void SetLandscapeMaterial(UMaterial* InMaterial);
	void SetLandscapeResources(const TSharedPtr<const FLandscapeMaterialResources>& InResources);
	const TSharedPtr<const FLandscapeMaterialResources>& GetLandscapeResources() const { return LandscapeResources; }

	int32 GetSectionBaseX() const { return SectionBaseX; }
	int32 GetSectionBaseY() const { return SectionBaseY; }
	int32 GetComponentSizeQuads() const { return ComponentSizeQuads; }
	const TArray<uint16>& GetHeights() const { return Heights; }

	// A -> D (Navigation): LOD 0 triangles in component local space. Same positions and winding
	// as rendering/picking (Cross(B - A, C - A) points +Z). Transform with GetWorldMatrix().
	void GetLOD0Mesh(TArray<FVector>& OutVertices, TArray<uint32>& OutIndices) const;

	// 저장·로드·복제 모두 이 함수를 지난다. 배치 정보(SectionBase, Q)는 리플렉션이, 높이와 머티리얼은 여기서 직접 쓴다.
	// 로드한 뒤에는 높이만 있고 정점(RenderVertices)은 비어 있다. 경계 노멀에 이웃 높이가 필요하므로,
	// 정점은 모든 컴포넌트가 다 읽힌 뒤 ALandscape::RebuildFromComponents가 다시 만든다.
	using Super::Serialize;
	virtual void Serialize(FStructuredArchive::FRecord Record) override;

	// 물리: 조각마다 자기 높이로 PxHeightField를 만들어 정적 바디 하나를 갖는다 (UE ULandscapeHeightfieldCollisionComponent와 같은 구조).
	virtual UBodySetup* GetBodySetup() const override;
	virtual bool ShouldCreatePhysicsState() const override;
	virtual bool OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;

private:
	// Heights를 PxHeightField로 쿠킹하고 BodySetup에 형상으로 등록한다
	bool BuildPhysicsHeightField(FPhysScene& Scene);
	void ReleasePhysicsHeightField();

	void BuildRenderData(const TArray<uint16>& GlobalHeights, int32 InGlobalResolutionX, int32 InGlobalResolutionY);
	FVector GetLocalPosition(int32 LocalX, int32 LocalY) const;

	// 전체 격자에서 이 조각이 시작하는 정점 위치와 한 변의 쿼드 수. UE의 ULandscapeComponent::SectionBaseX/Y, ComponentSizeQuads
	UPROPERTY()
	int32 SectionBaseX = 0;
	UPROPERTY()
	int32 SectionBaseY = 0;
	UPROPERTY()
	int32 ComponentSizeQuads = 0;
	int32 GlobalResolutionX = 0;
	int32 GlobalResolutionY = 0;
	// 0이면 기존 지형과 같이 전체 격자 해상도를 기준으로 사용한다.
	int32 SplatReferenceResolutionX = 0;
	int32 SplatReferenceResolutionY = 0;
	FVector2 TileWorldSize = FVector2(1000.0f, 1000.0f);
	FVector2 TilingOffset;
	// (Q+1)^2 개 원본 높이. 수천~수만 개라 리플렉션(JSON 숫자 배열) 대신 Serialize에서 base64 한 덩어리로 쓴다
	TArray<uint16> Heights;
	FBox LocalBounds{FVector(), FVector()};

	// 정점 버퍼의 CPU 원본. 노멀은 이웃 조각 높이까지 봐야 하므로 전체 높이를 아는 여기서 만든다
	TArray<FLandscapeVertex> RenderVertices;
	// BuildRenderData마다 1씩 오른다. 0은 아직 만든 적 없음
	uint32 RenderDataVersion = 0;

	// 에셋이므로 참조만 한다
	UMaterial* LandscapeMaterial = nullptr;
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;

	// 충돌 형상 설명. 높이필드 하나만 담는다.
	mutable UBodySetup* LandscapeBodySetup = nullptr;
	// 쿠킹한 높이필드. 이 컴포넌트가 소유하고, 바디의 Shape는 참조 카운트로 따로 붙잡는다.
	physx::PxHeightField* PhysicsHeightField = nullptr;
};
