#pragma once
#include "PrimitiveComponent.h"
#include "Render/Buffer.h"
#include "Render/VertexFactory.h"
#include "LandscapeComponent.generated.h"

class UMaterial;
class UBodySetup;
class FPhysScene;
namespace physx { class PxHeightField; }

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
	                 const TArray<uint16>& GlobalHeights, int32 GlobalResolutionX, int32 GlobalResolutionY);

	// 씬 저장/불러오기. 높이를 그대로 저장한다 (언리얼이 컴포넌트 높이를 레벨에 저장하는 것과 같은 방식).
	// 법선 계산용 경계 한 줄(PaddedHeights)까지 같이 저장해서, 불러올 때 이웃 조각 없이 메시를 다시 만든다.
	using Super::Serialize;
	virtual void Serialize(FStructuredArchive::FRecord Record) override;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBox CalcLocalBounds() const override { return LocalBounds; }
	// 에디터 클릭 피킹. 정점 버퍼는 GPU에만 있으므로 CPU의 높이값으로 삼각형을 다시 만들어 검사한다.
	virtual bool LineTraceComponentLocal(const FRay& LocalRay, float& OutT) override;

	const FVertexFactory* GetVertexFactory() const { return VertexFactory.IsValid() ? &VertexFactory : nullptr; }
	// 지정하지 않으면 DefaultMaterial
	UMaterial* GetLandscapeMaterial() const;
	void SetLandscapeMaterial(UMaterial* InMaterial);

	int32 GetSectionBaseX() const { return SectionBaseX; }
	int32 GetSectionBaseY() const { return SectionBaseY; }
	int32 GetComponentSizeQuads() const { return ComponentSizeQuads; }
	const TArray<uint16>& GetHeights() const { return Heights; }

	// 물리: 조각마다 자기 높이로 PxHeightField를 만들어 정적 바디 하나를 갖는다 (UE ULandscapeHeightfieldCollisionComponent와 같은 구조).
	virtual UBodySetup* GetBodySetup() const override;
	virtual bool ShouldCreatePhysicsState() const override;
	virtual bool OnCreatePhysicsState() override;
	virtual void OnDestroyPhysicsState() override;

private:
	// PaddedHeights로 법선을 구하고 GPU 버퍼를 만든다
	void BuildRenderData();
	// Heights를 PxHeightField로 쿠킹하고 BodySetup에 형상으로 등록한다
	bool BuildPhysicsHeightField(FPhysScene& Scene);
	void ReleasePhysicsHeightField();
	FVector GetLocalPosition(int32 LocalX, int32 LocalY) const;

	int32 SectionBaseX = 0;
	int32 SectionBaseY = 0;
	int32 ComponentSizeQuads = 0;
	// 자기 영역 (Q+1)^2 개. 피킹과 렌더링이 쓴다
	TArray<uint16> Heights;
	// (Q+3)^2 개: Heights 둘레에 한 줄씩 더한 것. 이웃 조각의 높이이고, 지형 바깥은 선형 외삽한 값이다.
	// 이것만 저장하면 Heights와 법선을 모두 복원할 수 있다.
	TArray<uint16> PaddedHeights;
	FBox LocalBounds{FVector(), FVector()};

	// GPU 자원은 이 조각만 쓰므로 소유한다
	TUniquePtr<FVertexBuffer> VertexBuffer;
	TUniquePtr<FIndexBuffer> IndexBuffer;
	FLandscapeVertexFactory VertexFactory;

	// 에셋이므로 참조만 한다
	UMaterial* LandscapeMaterial = nullptr;

	// 충돌 형상 설명. 높이필드 하나만 담는다.
	mutable UBodySetup* LandscapeBodySetup = nullptr;
	// 쿠킹한 높이필드. 이 컴포넌트가 소유하고, 바디의 Shape는 참조 카운트로 따로 붙잡는다.
	physx::PxHeightField* PhysicsHeightField = nullptr;
};
