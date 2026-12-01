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
	// 새 액터에 검증된 데이터 묶음을 이동하고 기존 청크 생성 경로를 호출한다.
	bool ImportSampleData(FLandscapeSampleData&& Data, int32 SectionSizeQuads, int32 SectionsPerComponent,
	                      int32 InCountX, int32 InCountY);
	const FLandscapeSampleData& GetSampleData() const { return SampleData; }
	void SetLandscapeMaterial(UMaterial* InMaterial);
	// GPU 상수를 갱신하므로 메인 스레드에서 호출한다. 잘못된 입력은 기존 설정을 유지한다.
	bool SetUVSettings(const FVector2& InTileWorldSize, const FVector2& InTilingOffset);
	const FVector2& GetTileWorldSize() const { return TileWorldSize; }
	const FVector2& GetTilingOffset() const { return TilingOffset; }

private:
	FLandscapeSampleData SampleData;
	TSharedPtr<const FLandscapeMaterialResources> LandscapeResources;
	FVector2 TileWorldSize = FVector2(1000.0f, 1000.0f);
	FVector2 TilingOffset;
	int32 ComponentSizeQuads = 0; 
	int32 ComponentCountX = 0;
	int32 ComponentCountY = 0;
	TArray<ULandscapeComponent*> LandscapeComponents;
	UMaterial* LandscapeMaterial = nullptr;

};
