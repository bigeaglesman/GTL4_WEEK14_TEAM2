#pragma once

#include "Core/Types.h"
#include "Math/Vector.h"

struct FHeightmapData;
struct FTerrainGeometrySettings;

// Shared CPU sampling for mesh generation and subsequent terrain queries.
class FHeightmapSampler
{
	FHeightmapSampler() = delete;

public:
	// Requires valid heightmap/settings and in-bounds integer sample coordinates.
	// Results are terrain-local: X/Y are horizontal and Z is the height axis.
	static float GetLocalHeightAtSample(const FHeightmapData& Heightmap,
	                                    const FTerrainGeometrySettings& Settings,
	                                    uint32 Column, uint32 Row);

	// Central differences inside the map; one-sided differences at its outer edges.
	// Always samples the full heightmap so duplicated chunk-border normals agree.
	static FVector GetLocalNormalAtSample(const FHeightmapData& Heightmap,
	                                      const FTerrainGeometrySettings& Settings,
	                                      uint32 Column, uint32 Row);

	// Bilinear height and blended, renormalized sample normals at local X/Y (cm).
	// Outer edges are inclusive; only round-off-sized excursions are clamped.
	// Invalid inputs/out-of-bounds queries return false without changing outputs.
	// Bilinear heights can differ from the rendered mesh's triangulated surface.
	static bool TrySampleLocal(const FHeightmapData& Heightmap,
	                           const FTerrainGeometrySettings& Settings,
	                           float LocalX, float LocalY,
	                           float& OutHeight, FVector& OutNormal);
};
