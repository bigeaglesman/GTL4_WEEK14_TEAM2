#pragma once

#include "GameFramework/Actor.h"
#include "Components/TerrainComponent.h"
#include "TerrainActor.generated.h"

UCLASS()
class ATerrainActor : public AActor
{
	GENERATED_BODY()

public:
	ATerrainActor();
	UTerrainComponent* GetTerrainComponent() const { return TerrainComponent; }

private:
	UTerrainComponent* TerrainComponent = nullptr;
};
