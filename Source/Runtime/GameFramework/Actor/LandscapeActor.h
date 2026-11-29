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

	// 씬 저장/불러오기. 높이는 각 ULandscapeComponent가 저장하고, 여기서는 구조 정보만 저장한다.
	using Super::Serialize;
	virtual void Serialize(FStructuredArchive::FRecord Record) override;

void Import(const TArray<uint16>& Heights, int32 SectionSizeQuads, int32 SectionsPerComponent,int32 InCountX, int32 InCountY);

private:
	//UDecalComponent* DecalComponent = nullptr;
	int32 ComponentSizeQuads = 0; 
	int32 ComponentCountX = 0;
	int32 ComponentCountY = 0;
	TArray<ULandscapeComponent*> LandscapeComponents;
	UMaterial* LandscapeMaterial = nullptr;

};