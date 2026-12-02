#pragma once
#include "GameFramework/Actor.h"
#include "Landscape/LandscapeSampleData.h"
#include "Math/Vector2.h"

#include "LandscapeActor.generated.h" 

class ULandscapeComponent;
class UMaterial;
class FLandscapeMaterialResources;

UCLASS()
class ALandscape : public AActor
{
	GENERATED_BODY()
public:
	ALandscape();

	void Import(const TArray<uint16>& Heights, int32 SectionSizeQuads, int32 SectionsPerComponent, int32 InCountX, int32 InCountY);
	// 새 액터에 원본 데이터를 보관하고, 높이를 청크 구성에 맞게 가장자리 확장·잘라내기하여 생성한다.
	bool ImportSampleData(FLandscapeSampleData&& Data, int32 SectionSizeQuads, int32 SectionsPerComponent,
	                      int32 InCountX, int32 InCountY);
	const FLandscapeSampleData& GetSampleData() const { return SampleData; }
	void SetLandscapeMaterial(UMaterial* InMaterial);
	// GPU 상수를 갱신하므로 메인 스레드에서 호출한다. 잘못된 입력은 기존 설정을 유지한다.
	bool SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset);
	const FVector2& GetTileWorldSize() const { return TileWorldSize; }
	const FVector2& GetTilingOffset() const { return TilingOffset; }

	float GetLOD0ScreenSize() const { return LOD0ScreenSize; }
	void PostEditChangeProperty(const FProperty& Property) override;

	// 씬 저장·로드: 공유 레이어 텍스처 경로·색상·노멀 설정과 타일링 설정을 저장한다.
	// 로드 시 부모(AActor)가 읽은 청크 높이를 모으고 재질 GPU 자원과 렌더 데이터를 다시 만든다.
	using Super::Serialize;
	virtual void Serialize(FStructuredArchive::FRecord Record) override;
	// PIE·액터 복제: 모든 객체를 다 읽은 뒤 불리므로 여기서 다시 만든다
	virtual void PostDuplicate(bool bDuplicateForPIE) override;

	// 컴포넌트의 화면 크기(바운드 반지름 × 투영 배율 / 거리)가 이 값 이상이면 LOD 0으로 그린다.
	// 화면 크기가 절반이 될 때마다 LOD가 하나씩 올라간다. UE의 ALandscapeProxy::LOD0ScreenSize와 같은 자리다.
	UPROPERTY(EditAnywhere, meta=(ClampMin=0.01, ClampMax=10, Delta=0.01))
	float LOD0ScreenSize = 0.5f;

private:
	FLandscapeSampleData SampleData;
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;
	FVector2 TileWorldSize = FVector2(1000.0f, 1000.0f);
	FVector2 TilingOffset;
	// 컴포넌트들의 높이를 전체 격자로 모아 공유 재질 리소스와 각 청크의 정점(경계 노멀 포함)을 다시 만든다.
	// UE에서 로드 후 컴포넌트가 하이트맵 텍스처로 렌더 데이터를 다시 만드는 자리(ULandscapeComponent::PostLoad)다
	void RebuildFromComponents();

	//UDecalComponent* DecalComponent = nullptr;
	// 전체 격자 크기를 다시 계산하는 데 필요하므로 저장한다. UE의 ALandscapeProxy::ComponentSizeQuads
	UPROPERTY()
	int32 ComponentSizeQuads = 0;
	UPROPERTY()
	int32 ComponentCountX = 0;
	UPROPERTY()
	int32 ComponentCountY = 0;
	// Components의 부분 집합을 가리키기만 한다. 저장하지 않고 로드·복제 뒤 RebuildFromComponents가 다시 채운다
	TArray<ULandscapeComponent*> LandscapeComponents;
	UMaterial* LandscapeMaterial = nullptr;

};
