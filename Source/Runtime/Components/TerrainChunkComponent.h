#pragma once

#include "Components/StaticMeshComponent.h"
#include "Terrain/TerrainMeshBuilder.h"
#include "TerrainChunkComponent.generated.h"

UCLASS()
class UTerrainChunkComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	UTerrainChunkComponent();
	~UTerrainChunkComponent() override;
	bool InitializeChunk(FTerrainChunkData&& Data, UMaterial* Material, FString& OutError);
	const FTerrainChunkDesc& GetChunkDesc() const { return Desc; }
	void SubmitToRenderQueue(FRenderQueue& RenderQueue, const FViewContext& ViewContext) override;
	UBodySetup* GetBodySetup() const override { return nullptr; }

protected:
	bool ShouldCreatePhysicsState() const override { return false; }

private:
	FTerrainChunkDesc Desc;
	TUniquePtr<UStaticMesh> GeneratedMesh;
};
