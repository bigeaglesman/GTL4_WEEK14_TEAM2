#pragma once
#include "GameFramework/Actor.h"

#include "LandscapeActor.generated.h" 

class ULandscapeComponent;
class UMaterial;

UCLASS()
class ALandscape : public AActor
{
	GENERATED_BODY()
public:
	ALandscape();
	//UDecalComponent* GetDecalComponent() const { return DecalComponent; }

void Import(const TArray<uint16>& Heights, int32 SectionSizeQuads, int32 SectionsPerComponent,int32 InCountX, int32 InCountY);

	float GetLOD0ScreenSize() const { return LOD0ScreenSize; }
	void PostEditChangeProperty(const FProperty& Property) override;

	// 컴포넌트의 화면 크기(바운드 반지름 × 투영 배율 / 거리)가 이 값 이상이면 LOD 0으로 그린다.
	// 화면 크기가 절반이 될 때마다 LOD가 하나씩 올라간다. UE의 ALandscapeProxy::LOD0ScreenSize와 같은 자리다.
	UPROPERTY(EditAnywhere, meta=(ClampMin=0.01, ClampMax=10, Delta=0.01))
	float LOD0ScreenSize = 0.5f;

private:
	//UDecalComponent* DecalComponent = nullptr;
	int32 ComponentSizeQuads = 0; 
	int32 ComponentCountX = 0;
	int32 ComponentCountY = 0;
	TArray<ULandscapeComponent*> LandscapeComponents;
	UMaterial* LandscapeMaterial = nullptr;

};