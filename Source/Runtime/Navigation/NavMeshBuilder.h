#pragma once

#include "Navigation/NavigationSystem.h"

#include <memory>

struct rcConfig;
struct rcPolyMesh;
struct rcPolyMeshDetail;
struct FNavRecastGeometry;
class dtNavMesh;
class dtNavMeshQuery;

// Internal to the Navigation module.
// Step 2: runs the Recast pipeline for one agent
//         (voxelize -> filter -> compact/erode -> regions -> contours -> poly mesh -> detail mesh).
// Step 3: turns that result into a single-tile Detour NavMesh + query object.

// Detour polygon flags. Query filters (Step 5/6) include Walk; other bits are free for later
// (e.g. Swim, Door). Recast leaves flags at 0, which a default dtQueryFilter would never match.
namespace NavPolyFlags
{
	constexpr unsigned short Walk = 0x01;
}

// Search node pool size of each dtNavMeshQuery (A* open/closed list). Same value as the Recast demo.
// A path that needs more nodes comes back as a partial result (DT_OUT_OF_NODES).
constexpr int32 NavMaxQueryNodes = 2048;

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

	// Step 3: Recast poly mesh + detail mesh -> one Detour tile -> dtNavMesh, plus a dtNavMeshQuery
	// bound to it. Writes the Walk flag into Recast.PolyMesh first. The tile data is copied, so
	// Recast can be freed afterwards. On success the caller owns both objects (dtFreeNavMeshQuery,
	// then dtFreeNavMesh). On failure logs the stage, frees everything and leaves both null.
	bool CreateDetourNavMesh(FNavRecastBuildResult& Recast, dtNavMesh*& OutNavMesh, dtNavMeshQuery*& OutQuery);
}
