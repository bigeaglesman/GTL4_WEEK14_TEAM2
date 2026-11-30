#pragma once

#include "Navigation/NavigationSystem.h"

#include <memory>

struct rcConfig;
struct rcPolyMesh;
struct rcPolyMeshDetail;
struct FNavRecastGeometry;

// Internal to the Navigation module. Step 2: runs the Recast pipeline for one agent
// (voxelize -> filter -> compact/erode -> regions -> contours -> poly mesh -> detail mesh).
// Step 3 turns the result into a Detour NavMesh.

struct FRecastPolyMeshDeleter
{
	void operator()(rcPolyMesh* Mesh) const;
};

struct FRecastPolyMeshDetailDeleter
{
	void operator()(rcPolyMeshDetail* Mesh) const;
};

struct FNavRecastBuildResult
{
	FNavAgentConfig Agent;
	std::unique_ptr<rcPolyMesh, FRecastPolyMeshDeleter> PolyMesh;               // Polygons + adjacency (cell units)
	std::unique_ptr<rcPolyMeshDetail, FRecastPolyMeshDetailDeleter> DetailMesh; // Height detail triangles (cm)

	int32 GetNumPolygons() const;
};

namespace NavMeshBuilder
{
	// FNavAgentConfig (cm, degrees) -> rcConfig (cells), plus grid size from the geometry bounds.
	void MakeConfig(const FNavAgentConfig& Agent, const FNavRecastGeometry& Geometry, rcConfig& OutConfig);

	// Builds the poly mesh + detail mesh for one agent. Geometry is only read, so the same
	// FNavRecastGeometry is shared by every agent. On failure logs the failing stage and returns
	// false with OutResult empty. Intermediate Recast objects are freed as soon as a stage is done.
	bool Build(const FNavRecastGeometry& Geometry, const FNavAgentConfig& Agent, FNavRecastBuildResult& OutResult);
}
