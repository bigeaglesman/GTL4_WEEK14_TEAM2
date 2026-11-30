#pragma once

#include "Containers/Array.h"
#include "Core/Types.h"
#include "Math/Vector.h"

class UWorld;
class FLineBatcher;

// D: temporary wireframe view of GetNavMeshDebugData, toggled by the "NAV SHOW" console command.
// Lets D check the NavMesh in the editor (Step 4) before B's filled overlay exists.
// B's overlay (semi-transparent fill + depth bias) replaces this; it is not part of the B/C contract.
namespace NavDebugDraw
{
	extern bool bShow;       // NAV SHOW 0|1
	extern int32 AgentIndex; // NAV SHOW 1 <AgentIndex>

	// FLineBatcher holds 65536 vertices (32768 lines) per frame for all debug drawing and silently
	// drops the rest. The NavMesh uses at most this many, leaving room for collision shapes etc.
	constexpr int32 MaxLines = 24000;
	// When the whole NavMesh does not fit: detail triangles only within this distance of the camera.
	constexpr float NearTriangleRadius = 5000.0f; // cm

	// Last "NAV PATH" result (Step 6), drawn as a polyline whether or not NAV SHOW is on:
	// yellow for Success, orange for PartialPath. Empty = nothing drawn (NAV PATH CLEAR).
	extern TArray<FVector> PathWaypoints;
	extern bool bPathPartial;

	// Boundary edges (bright) first, then detail triangle edges (dim): all of them if they fit in
	// MaxLines, otherwise the triangles nearest ViewLocation. Logs one warning when lines are dropped.
	void Draw(const UWorld* World, FLineBatcher* Lines, const FVector& ViewLocation);
}
