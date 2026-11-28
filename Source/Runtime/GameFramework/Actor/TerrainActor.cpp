#include "EnginePCH.h"
#include "TerrainActor.h"

ATerrainActor::ATerrainActor()
{
	TerrainComponent = CreateDefaultSubobject<UTerrainComponent>("TerrainComponent");
	SetRootComponent(TerrainComponent);
}
