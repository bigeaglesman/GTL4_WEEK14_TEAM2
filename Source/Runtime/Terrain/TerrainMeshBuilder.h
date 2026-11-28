#pragma once
#include "Core/Types.h"
#include "Render/StaticMeshData.h"
#include "HeightmapLoader.h"

struct FTerrainGeometrySettings
{
	// Terrain-local X/Y sample spacing and Z height conversion, in centimeters.
	float CellSizeX = 0;
	float CellSizeY = 0;
	float HeightRange = 0;
	float HeightOffset = 0;
};

struct FTerrainChunkDesc
{
	uint32 ChunkX = 0;
	uint32 ChunkY = 0;
	uint32 StartColumn = 0;
	uint32 StartRow = 0;
	uint32 QuadsX = 0;
	uint32 QuadsY = 0;
};

struct FTerrainChunkData
{
	FTerrainChunkDesc Desc;
	// Positions and AABB use terrain-local coordinates, including the chunk offset.
	FStaticMeshData MeshData;
};

class FTerrainMeshBuilder
{
public:
	static constexpr uint32 QuadsPerChunk = 64;

	FTerrainMeshBuilder() = default;
	~FTerrainMeshBuilder() = default;

	// On failure, the output is unchanged. On success, OutError is cleared.
	bool BuildChunks(const FHeightmapData& Heightmap, const FTerrainGeometrySettings& Settings,
	                 TArray<FTerrainChunkData>& OutChunks, FString& OutError);

	// Also supports partial chunks with 1..QuadsPerChunk quads on each axis.
	bool BuildChunk(const FHeightmapData& Heightmap, const FTerrainGeometrySettings& Settings,
	                const FTerrainChunkDesc& ChunkDesc, FTerrainChunkData& OutChunk, FString& OutError);
};
