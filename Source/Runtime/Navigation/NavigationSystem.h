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
//
// Like Unreal, these are NOT linked to the character movement settings (C's UCharacterMovementComponent):
// each side keeps its own value and they are kept consistent by hand. The rule is
// "NavMesh <= physics", so every surface on the NavMesh is one the character can actually walk:
//   MaxSlopeDegrees <= movement walkable floor angle (Unreal: AgentMaxSlope 44 <= WalkableFloorAngle 44.765)
//   StepHeight      <= movement MaxStepHeight        (Unreal: AgentMaxStepHeight 35 <= MaxStepHeight 45)
// Note: with CellHeight 10 the ledge filter makes the real slope limit atan(30 / (2 * CellSize)) = 38.3 deg,
// below MaxSlopeDegrees. That still keeps the rule (the NavMesh only gets stricter).
struct FNavAgentConfig
{
	FName Name = "Default";        // e.g. "Human", "Giant"
	float AgentRadius = 34.0f;
	float AgentHeight = 144.0f;
	float MaxSlopeDegrees = 44.0f; // Keep <= the movement walkable floor angle (see above)
	float StepHeight = 35.0f;      // Keep <= the movement MaxStepHeight (C: 45)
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

// D -> B: Return status for FindPath. Handling policy per result is defined by D (Step 7).
//
// Rule of thumb: move only if OutWaypoints is not empty (exactly Success and PartialPath).
//
//  Result          Movement                           Feedback / retry
//  --------------  ---------------------------------  ---------------------------------------------------
//  Success         Follow the waypoints to the end    Arrived when the last waypoint is reached.
//  PartialPath     Follow them to the last waypoint   Goal marker in a different color ("can only get this
//                  (closest reachable point)           close"). At the last waypoint, ask FindPath once more
//                                                      from there to the same goal: if the new last waypoint
//                                                      is within AgentRadius of the actor, stop (an island:
//                                                      repeating gives the same point); otherwise keep going
//                                                      (the 256-polygon/corner limit cut a long path short).
//  NoPath          Do not move                        "Can't go there" feedback, like InvalidEnd. Should not
//                                                      happen with a built NavMesh (Detour internal failure).
//  InvalidEnd      Do not move                        "Can't go there". The goal is off the NavMesh. If C
//                                                      projects the click first (ProjectPointToNavigation ==
//                                                      false -> no FindPath call), this does not happen.
//  InvalidStart    Do not move, keep the goal         The actor is off the NavMesh (falling, knocked away,
//                                                      spawned off it). Retry FindPath each frame while the
//                                                      goal is pending: it succeeds once the actor lands within
//                                                      QueryExtent. Give up after ~2 s with "can't go there".
//  NotInitialized  Do not move, drop the goal         Warning log once per request, not per frame. The level
//                                                      has no saved NavMesh (never built, or its .navdata is
//                                                      missing/old: see the load log); also a stale AgentIndex.
//
// Path following (B) on top of the waypoints:
//  - Start from waypoint [1]: [0] is the projected Start (up to QueryExtent away), moving to it first can
//    step backwards. A single waypoint means Start and End are the same point: already arrived.
//  - Reached = horizontal (XY) distance only. Waypoints sit on the NavMesh surface (~10 cm above flat ground),
//    not at the capsule center; let C's character movement handle Z.
//  - Stuck while moving (B detects; suggested: < 10 cm progress toward the current waypoint in 1 s):
//    FindPath again from the current position to the original goal (not to a PartialPath end) and apply the
//    table above. After 3 re-paths in a row without reaching a waypoint, stop with "can't go there".
//    Reaching a waypoint resets the count.
//  - A new goal cancels the current path. A level transition (OpenLevel) creates a new world: drop every path
//    and call FindBestAgentIndex again in its BeginPlay: cached waypoints and agent indices belong to the old level.
enum class ENavPathResult : uint8
{
	Success,
	PartialPath,   // Destination unreachable; OutWaypoints is filled up to the closest reachable point
	NoPath,        // No valid path exists; OutWaypoints is empty
	InvalidStart,  // Start position is not on/near the NavMesh (outside QueryExtent)
	InvalidEnd,    // End position is not on/near the NavMesh (outside QueryExtent)
	NotInitialized // NavMesh has not been built yet, or AgentIndex is invalid
};

// "Success", "PartialPath", ... for logs and debug UI ("Unknown" for an out-of-range value).
const char* NavPathResultToString(ENavPathResult Result);

// D -> B: Debug overlay mesh data (semi-transparent green polygons + boundary lines)
struct FNavDebugMesh
{
	TArray<FVector> Vertices;
	TArray<uint32> TriangleIndices;
	TArray<uint32> EdgeIndices;
};

// Step 9-1: outcome of restoring a baked NavMesh (.navdata) without running Recast.
// Every value other than Success leaves the system unloaded (IsBuilt() == false).
enum class ENavDataLoadResult : uint8
{
	Success,
	FileNotFound,    // No .navdata next to the scene (never built, or not saved yet)
	BadFormat,       // Wrong magic, truncated, or a size/count out of range (corrupt file)
	VersionMismatch, // Our file format version or Detour's DT_NAVMESH_VERSION changed: rebuild in the editor
	InitFailed       // Detour rejected a tile (dtNavMesh::init/addTile) or out of memory
};

const char* NavDataLoadResultToString(ENavDataLoadResult Result);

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
	// Editor only (Step 9-1): Build > Build Paths / NAV BUILD call it through NavWorldSource::BuildForWorld.
	// Game worlds (level load, PIE, OpenLevel) restore the saved result with LoadNavData / CopyFrom instead.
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

	// D -> B: Compute waypoints from Start to End (Detour findPath + findStraightPath).
	// On Success/PartialPath, OutWaypoints[0] is the projected Start and the last is the (reached) end;
	// in between are only the corners where the direction changes. Points lie on the NavMesh surface
	// (~10 cm above flat ground, like ProjectPointToNavigation). A path inside one polygon can be a single point.
	// Start/End use the same QueryExtent rule as ProjectPointToNavigation (outside -> InvalidStart/InvalidEnd).
	// PartialPath: End is unreachable (e.g. an island) or the path exceeds 256 polygons/corners; the last
	// waypoint is then the closest reachable point. Every other result leaves OutWaypoints empty.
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

	// Releases all NavMesh resources. UWorld::ClearWorld calls it; a level transition destroys the old world
	// (and its NavMesh) anyway, and the new world loads its own .navdata.
	void Unload();

	bool IsBuilt() const { return bIsBuilt; }
	// Changes whenever the NavMesh does (build, load, PIE copy, unload). Unique across every
	// FNavigationSystem in the process, so caches of NavMesh-derived data (the NAV SHOW debug mesh)
	// can key on it alone. Unreal: ARecastNavMesh::RequestDrawingUpdate rebuilds its scene proxy.
	uint64 GetDataVersion() const { return DataVersion; }
	int32 GetNumAgents() const { return NavMeshes.Num(); }
	const FNavAgentConfig* GetAgentConfig(int32 AgentIndex) const;

	// ---- Step 9-1: baked NavMesh (Unreal: ARecastNavMesh serializes its tiles into the level) ----
	// The NavMesh is built in the editor and saved next to the scene as <Scene>.navdata. Loading a level,
	// PIE and OpenLevel restore it from these bytes; Recast never runs in a game world.

	// Hash of everything BuildNavigation reads (terrain, static mesh vertices + world matrices, agent
	// configs). Matrices and positions are quantized first, so a scene save/load round trip that changes
	// a float in the last bit does not change it. 0 = nothing built.
	static uint64 ComputeInputHash(
	    const FNavSourceMesh& TerrainLOD0,
	    const TArray<FNavStaticMeshInstance>& StaticMeshes,
	    const TArray<FNavAgentConfig>& Agents);

	// Set by BuildNavigation (ComputeInputHash of its inputs) and by LoadNavData (from the file header).
	uint64 GetInputHash() const { return InputHash; }

	// Writes the built NavMesh as a .navdata file image: header (magic "KNAV", versions, input hash),
	// then per agent its FNavAgentConfig, dtNavMeshParams and every tile blob as Detour created it.
	// Returns false (OutBytes empty) if nothing is built.
	bool SaveNavData(TArray<uint8>& OutBytes) const;

	// Restores what SaveNavData wrote: dtNavMesh::init(params) + addTile per tile, then a query object.
	// Unloads first. On any failure everything is freed and the system stays unloaded.
	ENavDataLoadResult LoadNavData(const TArray<uint8>& Bytes);

	// File wrappers (UTF-8 path). SaveNavDataFile returns false if nothing is built or the write fails.
	bool SaveNavDataFile(const FString& Path) const;
	ENavDataLoadResult LoadNavDataFile(const FString& Path);

	// PIE: deep copy of Source's NavMesh through the same byte image (no Recast, no file).
	// Source not built -> this is unloaded and the call returns true.
	bool CopyFrom(const FNavigationSystem& Source);

private:
	const FNavMeshData* GetNavMeshData(int32 AgentIndex) const;
	void MarkDataChanged();

	TArray<FNavMeshData> NavMeshes;
	bool bIsBuilt = false;
	uint64 InputHash = 0;
	uint64 DataVersion = 0;
};
