#pragma once

#include "Navigation/NavigationSystem.h"

// Internal to the Navigation module (not part of the B/C contract in NavigationSystem.h).
//
// All input triangles merged into one array in Recast space, built once per BuildNavigation
// and shared by every agent's Recast build (rasterization only reads it).
//
// Recast space: Y-up, centimeters (no unit scaling; rcConfig cs/ch are given in cm too).
// Triangles keep an upward (+Y) normal for walkable floors: see NavGeometry::Gather.
// Triangles [FirstTriangle, FirstTriangle + NumTriangles) of one static mesh instance.
// Static meshes are treated as closed solids (see NavMeshBuilder: spans inside them are removed);
// the terrain is an open surface and gets no range.
struct FNavSolidRange
{
	int32 FirstTriangle = 0;
	int32 NumTriangles = 0;
};

struct FNavRecastGeometry
{
	TArray<float> Vertices; // x, y, z per vertex
	TArray<int32> Indices;  // 3 per triangle (int: Recast's rcRasterizeTriangles takes const int*)
	TArray<FNavSolidRange> Solids; // One per static mesh instance that added triangles
	float BoundsMin[3] = {0.0f, 0.0f, 0.0f};
	float BoundsMax[3] = {0.0f, 0.0f, 0.0f};

	int32 GetNumVertices() const { return Vertices.Num() / 3; }
	int32 GetNumTriangles() const { return Indices.Num() / 3; }
	void Reset();
};

namespace NavGeometry
{
	// Engine (Z-up) <-> Recast (Y-up): swap Y and Z. The swap is its own inverse.
	inline void ToRecast(const FVector& V, float* Out)
	{
		Out[0] = V.X;
		Out[1] = V.Z;
		Out[2] = V.Y;
	}

	inline FVector FromRecast(const float* V)
	{
		return FVector(V[0], V[2], V[1]);
	}

	// Transforms the terrain and every static mesh instance to world space, converts to Recast
	// space and appends them into OutGeometry (reset first). Computes the bounds (rcCalcBounds).
	// Returns false if there is no valid triangle at all.
	bool Gather(
	    const FNavSourceMesh& TerrainLOD0,
	    const TArray<FNavStaticMeshInstance>& StaticMeshes,
	    FNavRecastGeometry& OutGeometry);
}
