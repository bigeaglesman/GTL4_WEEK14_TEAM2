#pragma once
#include "GameFramework/Actor.h"

#include "Landscape.generated.h"

UCLASS()
class ALandscape : public AActor
{
	GENERATED_BODY()
public:
	ALandscape();
	//UDecalComponent* GetDecalComponent() const { return DecalComponent; }

private:
	//UDecalComponent* DecalComponent = nullptr;


};