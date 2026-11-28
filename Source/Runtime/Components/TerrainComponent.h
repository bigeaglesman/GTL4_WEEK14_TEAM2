#pragma once

#include "SceneComponent.h"
#include "Terrain/TerrainMeshBuilder.h"
#include "TerrainComponent.generated.h"

class UTerrainChunkComponent;
class UMaterial;

UCLASS()
class UTerrainComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UTerrainComponent();
	~UTerrainComponent() override;

	// Main thread only. Failed rebuilds preserve the currently rendered terrain.
	bool RebuildTerrain(FString& OutError);
	void ClearTerrain();
	const FHeightmapData& GetHeightmapData() const { return Heightmap; }
	const FTerrainGeometrySettings& GetBuiltGeometrySettings() const { return BuiltGeometry; }
	// Uses the geometry settings of the last successful build, not editable inputs.
	bool TryGetLocalHeightAndNormal(float LocalX, float LocalY, float& OutHeight, FVector& OutNormal) const;
	// World-XY height query: supports upright terrain, yaw and positive scales.
	// Tilted/noninvertible transforms or failed queries leave both outputs unchanged.
	bool TryGetHeightAndNormal(float WorldX, float WorldY, float& OutWorldHeight, FVector& OutWorldNormal) const;
	int32 GetChunkCount() const { return ChunkComponents.Num(); }
	uint64 GetVertexCount() const { return VertexCount; }
	uint64 GetTriangleCount() const { return TriangleCount; }
	const TArray<UTerrainChunkComponent*>& GetChunkComponents() const { return ChunkComponents; }
	const FString& GetLastBuildError() const { return LastBuildError; }
	FBox CalcLocalBounds() const override { return LocalBounds; }
	void PostEditChangeProperty(const FProperty& Property) override;
	using Super::Serialize;
	void Serialize(FStructuredArchive::FRecord Record) override;

	UPROPERTY(EditAnywhere)
	FString HeightmapPath;
	UPROPERTY(EditAnywhere)
	float CellSizeX = 100.0f;
	UPROPERTY(EditAnywhere)
	float CellSizeY = 100.0f;
	UPROPERTY(EditAnywhere)
	float HeightRange = 1000.0f;
	UPROPERTY(EditAnywhere)
	float HeightOffset = 0.0f;
	UPROPERTY(EditAnywhere)
	uint32 RawWidth = 0;
	UPROPERTY(EditAnywhere)
	uint32 RawHeight = 0;
	UPROPERTY(EditAnywhere)
	bool bRawBigEndian = false;
	UPROPERTY(EditAnywhere)
	bool bFlipRows = false;
	UPROPERTY(EditAnywhere)
	FString MaterialPath = "DefaultMaterial";
	UPROPERTY(EditAnywhere, Type = LinearColor)
	FVector4 TerrainColor = FVector4(0.35f, 0.55f, 0.25f, 1.0f);
	// Unlit gives a visible solid-color preview even before scene lights are placed.
	UPROPERTY(EditAnywhere)
	bool bUnlit = true;
	UPROPERTY(EditAnywhere)
	bool bAutoRebuild = false;

protected:
	void OnRegister() override;
	void OnUnregister() override;

private:
	void RebuildOrLog();
	void UpdateAppearance();
	void DestroyChunks(TArray<UTerrainChunkComponent*>& Chunks);
	FHeightmapData Heightmap;
	FTerrainGeometrySettings BuiltGeometry;
	// Actor owns the components; each chunk owns its generated UStaticMesh.
	TArray<UTerrainChunkComponent*> ChunkComponents;
	TUniquePtr<UMaterial> GeneratedMaterial;
	uint64 VertexCount = 0;
	uint64 TriangleCount = 0;
	FBox LocalBounds = {FVector::ZeroVector, FVector::ZeroVector};
	FString LastBuildError;

};
