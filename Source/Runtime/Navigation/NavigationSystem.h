#pragma once

#include "Containers/Array.h"
#include "Core/NameTypes.h"
#include "Core/Types.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

struct FStaticMeshData;
class dtNavMesh;
class dtNavMeshQuery;

// ---------------------------------------------------------------------------
// Conventions
//  - All values are in engine world space: Z-up, centimeters.
//  - Recast/Detour is Y-up. FNavigationSystem converts internally
//    ((x,y,z) -> (x,z,y)) and flips triangle winding (i0,i2,i1) to keep
//    normals pointing up. Callers never deal with Recast coordinates.
//  - Not thread-safe (dtNavMeshQuery has internal node pool). Call from the
//    game thread only.
//  - One NavMesh is built per agent config ("body type"), not per actor.
//    Actors pick the best-fitting agent once (FindBestAgentIndex) and cache it.
//  - Role tags follow the Walk This Way doc: "X -> Y" means X provides, Y uses.
//    A: Terrain LOD/Culling, B: Material/Debug View/Path Following,
//    C: Physics/Character/Level Transition, D: Navigation
// ---------------------------------------------------------------------------

// A -> D: Terrain LOD 0 geometry from A's GetLOD0Mesh(), owned by value.
// Terrain has no FStaticMeshData in memory; it generates positions from the heightmap.
struct FNavSourceMesh
{
	TArray<FVector> Vertices;
	TArray<uint32> Indices; // Triangle list (3 indices per triangle)
	FMatrix WorldTransform = FMatrix::Identity;
};

// Zero-copy reference to an existing static mesh + its component world matrix.
// Only FVertex::Position is read. MeshData must stay valid until BuildNavigation returns.
// Include only static, nav-relevant meshes (exclude Foliage and movable actors).
struct FNavStaticMeshInstance
{
	const FStaticMeshData* MeshData = nullptr;
	FMatrix WorldTransform = FMatrix::Identity;
};

// One "body type" the NavMesh is baked for (centimeters / degrees).
// Recast rcConfig parameters. Defaults match Unreal's ARecastNavMesh defaults.
struct FNavAgentConfig
{
	FName Name = "Default";        // e.g. "Human", "Giant"
	float AgentRadius = 34.0f;
	float AgentHeight = 144.0f;
	float MaxSlopeDegrees = 44.0f; // Must match the physics walkable slope (C)
	float StepHeight = 35.0f;
	float CellSize = 19.0f;
	float CellHeight = 10.0f;

	// Half extents used to find the nearest polygon for Start/End/Project queries
	FVector QueryExtent = FVector(50.0f, 50.0f, 250.0f);
};

// The actor's own body size, used to pick a NavMesh (Unreal: FNavAgentProperties).
// Usually filled from the capsule (Radius, HalfHeight * 2).
struct FNavAgentProperties
{
	float Radius = 34.0f;
	float Height = 144.0f;
};

// D -> B: Return status for FindPath. Handling policy per result is defined by D.
enum class ENavPathResult : uint8
{
	Success,
	PartialPath,   // Destination unreachable; OutWaypoints is filled up to the closest reachable point
	NoPath,        // No valid path exists; OutWaypoints is empty
	InvalidStart,  // Start position is not on/near the NavMesh (outside QueryExtent)
	InvalidEnd,    // End position is not on/near the NavMesh (outside QueryExtent)
	NotInitialized // NavMesh has not been built yet, or AgentIndex is invalid
};

// D -> B: Debug overlay mesh data (semi-transparent green polygons + boundary lines)
struct FNavDebugMesh
{
	TArray<FVector> Vertices;
	TArray<uint32> TriangleIndices;
	TArray<uint32> EdgeIndices;
};

// Per-agent NavMesh (Unreal: one ARecastNavMesh actor per supported agent)
struct FNavMeshData
{
	FNavAgentConfig Config;
	dtNavMesh* NavMesh = nullptr;
	dtNavMeshQuery* NavQuery = nullptr;
};

class FNavigationSystem
{
public:
	FNavigationSystem() = default;
	~FNavigationSystem();

	// Owns raw Detour pointers: copying would double-free
	FNavigationSystem(const FNavigationSystem&) = delete;
	FNavigationSystem& operator=(const FNavigationSystem&) = delete;

	// D: Build one NavMesh per agent from Terrain LOD 0 + placed static meshes (synchronous).
	// D -> C: C calls this again after a level transition, once the new terrain is ready (Load).
	// Geometry is converted to Recast space once and shared; rasterization runs per agent.
	// Register agents from smallest to largest (FindBestAgentIndex falls back to the last one).
	bool BuildNavigation(
	    const FNavSourceMesh& TerrainLOD0,
	    const TArray<FNavStaticMeshInstance>& StaticMeshes,
	    const TArray<FNavAgentConfig>& Agents);

	// Single-agent convenience overload
	bool BuildNavigation(
	    const FNavSourceMesh& TerrainLOD0,
	    const TArray<FNavStaticMeshInstance>& StaticMeshes,
	    const FNavAgentConfig& Agent);

	// D -> B: Smallest agent that fits Props; falls back to the largest (last) agent.
	// Call once (e.g. movement component BeginPlay) and cache the result.
	// Returns INDEX_NONE if nothing is built.
	int32 FindBestAgentIndex(const FNavAgentProperties& Props) const;

	// D -> B: Compute waypoints from Start to End.
	// On Success/PartialPath, OutWaypoints[0] is the projected Start and the last is the (reached) end.
	ENavPathResult FindPath(
	    const FVector& Start,
	    const FVector& End,
	    TArray<FVector>& OutWaypoints,
	    int32 AgentIndex = 0) const;

	// D -> C: Snap C's terrain pick result onto the NavMesh before handing the goal to B.
	// Returns false if no polygon is within the agent's QueryExtent (OutProjected is then left unchanged).
	// On true, OutProjected is the closest point on the NavMesh surface and lies within QueryExtent of
	// Point on every axis. That surface floats ~1 CellHeight (10 cm) above flat ground, like the
	// FindPath waypoints; use a physics trace if the exact ground height is needed.
	bool ProjectPointToNavigation(const FVector& Point, FVector& OutProjected, int32 AgentIndex = 0) const;

	// D -> B: Extract polygon triangles & edges for debug overlay rendering
	void GetNavMeshDebugData(FNavDebugMesh& OutDebugMesh, int32 AgentIndex = 0) const;

	// D -> C: C calls this to release all NavMesh resources on level transition
	void Unload();

	bool IsBuilt() const { return bIsBuilt; }
	int32 GetNumAgents() const { return NavMeshes.Num(); }
	const FNavAgentConfig* GetAgentConfig(int32 AgentIndex) const;

private:
	const FNavMeshData* GetNavMeshData(int32 AgentIndex) const;

	TArray<FNavMeshData> NavMeshes;
	bool bIsBuilt = false;
};
